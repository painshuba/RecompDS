/* The Android side of the machine: the frame loop, sound, the two screens and input, behind
 * dev.recompds.Native. One game per process (the dispatcher's caches are static): GameActivity has a
 * process of its own and ends it when the game is closed.
 *
 * Threads: `machine` runs the DS and paces it to 59.83 Hz; `present` puts frames on the two windows (its
 * own, larger or in-between ones when asked: runtime/hires.c), so a slow display never holds up the
 * machine; AAudio's callback takes sound from a ring. */
#include <aaudio/AAudio.h>
#include <android/choreographer.h>
#include <android/log.h>
#include <android/looper.h>
#include <android/native_window_jni.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/sync_file.h>
#include <sys/ioctl.h>
#include <math.h>
#include <jni.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#include <zlib.h>
#include "../../../../../aot/aot.h"
#include "../../../../../runtime/nds.h"
#include "../../../../../runtime/state.h"
#include "../../../../../runtime/cheat.h"
#include "../../../../../runtime/hires_gl.h"

#define TAG "RecompDS"
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define FRAME_NS 16715114LL             /* 263 lines of 2130 cycles at 33.513982 MHz */

/* ---- files ---- */
static size_t mapped(size_t n) { size_t p = (size_t)sysconf(_SC_PAGESIZE); return (n + p - 1) / p * p + p; }
/* read-only, with a zero page after the end */
static u8 *map_file(const char *path, u32 *len) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0) return 0;
    u8 *b = MAP_FAILED;
    if (!fstat(fd, &st) && st.st_size > 0 && st.st_size <= 0x20000000) {
        size_t n = (size_t)st.st_size;
        b = mmap(0, mapped(n), PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (b != MAP_FAILED && mmap(b, n, PROT_READ, MAP_PRIVATE | MAP_FIXED, fd, 0) == MAP_FAILED) { munmap(b, mapped(n)); b = MAP_FAILED; }
        *len = (u32)n;
    }
    close(fd);
    return b == MAP_FAILED ? 0 : b;
}

/* ---- the game ---- */
static Nds *g;
static Pack pack;
static char learned_path[512];
static pthread_t machine_th, present_th;
static atomic_int running, paused, parked, fast, volume_off;
static atomic_uint in_tap, in_press;         /* a touch and buttons that came since the last frame, even when they are gone again */
static atomic_uint in_keys, in_touch;       /* touch: bit 31 down, x in 8-15, y in 0-7 */
static atomic_int ff_speed = 400, ff_mute;    /* percent, 0: as fast as it goes */
static atomic_int volume = 256, delay = 1640;   /* of 256; sound frames to keep waiting */
static atomic_int rewinding, rewind_secs;
static long clock_shift;                    /* seconds the game's clock is ahead of the device's */
static u8 *boot; static u32 boot_len;       /* the machine as the game first starts: for a reset */
static Cheats cheats;                       /* changed while the machine stands still */
static atomic_int pace_ppm;                 /* how much slower than a DS the machine runs, in millionths, to go with the display */
static atomic_llong turn_at, turn_len, made_at;      /* for smooth motion: the last refresh a picture was begun with, and how far apart they are; when the machine's last picture was there */
static atomic_int fps10, load10, interp_ps;            /* frames per second and share of the frame time used, times 10 */

/* ---- sound: a ring from the machine to AAudio, 32768 Hz to 48000 Hz ---- */
#define RING 8192u
static s16 ring[RING][2];
static _Atomic u32 ring_w, ring_r;
static AAudioStream *stream;
static double rpos;                         /* the callback's place between two ring frames */
static s16 last[2];

static void ring_push(const s16 *f, u32 n) {
    u32 w = atomic_load_explicit(&ring_w, memory_order_relaxed), room = RING - (w - atomic_load_explicit(&ring_r, memory_order_acquire));
    if (n > room) n = room;
    for (u32 i = 0; i < n; i++) { ring[(w + i) % RING][0] = f[2 * i]; ring[(w + i) % RING][1] = f[2 * i + 1]; }
    atomic_store_explicit(&ring_w, w + n, memory_order_release);
}

/* Fast forward's sound: from the many frames of one picture's time a piece is chosen that goes on well from the last
 * one, and faded into it. The pitch stays, and there are no cuts. */
#define PIECE 548u                          /* what is heard in one picture's time */
#define FADE 180u
#define SEEK 320u
static struct { s16 in[32768][2], tail[FADE][2]; u32 n; int on; } fsnd;
static void fast_sound_add(const s16 *f, u32 n) {
    u32 cap = sizeof fsnd.in / sizeof *fsnd.in;
    if (n > cap) return;
    if (fsnd.n + n > cap) { u32 cut = fsnd.n + n - cap; memmove(fsnd.in, fsnd.in + cut, (size_t)(fsnd.n - cut) * 4); fsnd.n -= cut; }
    memcpy(fsnd.in + fsnd.n, f, (size_t)n * 4);
    fsnd.n += n;
}
static void fast_sound_out(void) {
    static s16 out[PIECE][2];
    if (fsnd.n < PIECE + FADE) return;
    u32 most = fsnd.n - PIECE - FADE, at = 0;
    if (most > SEEK) most = SEEK;
    if (fsnd.on) {
        float best = -1e30f;
        for (u32 p = 0; p <= most; p += 2) {
            float c = 0, e = 1;
            for (u32 i = 0; i < FADE; i += 4) { float a = (float)(fsnd.tail[i][0] + fsnd.tail[i][1]), b = (float)(fsnd.in[p + i][0] + fsnd.in[p + i][1]); c += a * b; e += b * b; }
            c = c < 0 ? -c * c / e : c * c / e;
            if (c > best) { best = c; at = p; }
        }
    }
    for (u32 i = 0; i < PIECE; i++) for (int c = 0; c < 2; c++) {
        int v = fsnd.in[at + i][c];
        out[i][c] = (s16)(fsnd.on && i < FADE ? (fsnd.tail[i][c] * (int)(FADE - i) + v * (int)i) / (int)FADE : v);
    }
    memcpy(fsnd.tail, fsnd.in + at + PIECE, sizeof fsnd.tail);
    fsnd.on = 1;
    ring_push(out[0], PIECE);
    u32 keep = FADE + 20;                   /* a piece is found next time even when only one frame came */
    if (fsnd.n > keep) { memmove(fsnd.in, fsnd.in + fsnd.n - keep, keep * 4); fsnd.n = keep; }
}

static aaudio_data_callback_result_t audio_cb(AAudioStream *st, void *user, void *out, int32_t n) {
    s16 *o = out;
    u32 r = atomic_load_explicit(&ring_r, memory_order_relaxed), have = atomic_load_explicit(&ring_w, memory_order_acquire) - r;
    /* the display and sound clocks drift apart: play up to 0.5% faster or slower to keep `delay` waiting */
    double wait = atomic_load(&delay), drift = ((double)have - wait) / wait * 0.005;
    drift = drift > 0.005 ? 0.005 : drift < -0.005 ? -0.005 : drift;
    double step = 32768.0 / AAudioStream_getSampleRate(st) * (1.0 + drift) * (1.0 - atomic_load(&pace_ppm) * 1e-6);
    int vol = atomic_load(&volume_off) || atomic_load(&rewinding) || (atomic_load(&fast) && atomic_load(&ff_mute)) ? 0 : atomic_load(&volume);
    for (int32_t i = 0; i < n; i++) {
        for (rpos += step; rpos >= 1.0 && have; rpos -= 1.0, have--, r++) { last[0] = ring[r % RING][0]; last[1] = ring[r % RING][1]; }
        if (rpos >= 1.0) rpos -= (double)(int)rpos;         /* nothing left: hold, fading out */
        const s16 *nx = have ? ring[r % RING] : last;
        for (int c = 0; c < 2; c++) o[2 * i + c] = (s16)((last[c] + (nx[c] - last[c]) * rpos) * vol / 256);
        if (!have) { last[0] = (s16)(last[0] * 63 / 64); last[1] = (s16)(last[1] * 63 / 64); }
    }
    atomic_store_explicit(&ring_r, r, memory_order_release);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

static atomic_int audio_lost;
static void audio_err(AAudioStream *st, void *user, aaudio_result_t e) { atomic_store(&audio_lost, 1); }     /* headphones in or out: reopened by the machine thread */

static void audio_close(void) { if (stream) { AAudioStream_requestStop(stream); AAudioStream_close(stream); stream = 0; } }
static void audio_open(void) {
    AAudioStreamBuilder *b;
    audio_close();
    atomic_store(&audio_lost, 0);
    if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return;
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setChannelCount(b, 2);
    AAudioStreamBuilder_setSampleRate(b, 48000);
    AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_GAME);
    AAudioStreamBuilder_setDataCallback(b, audio_cb, 0);
    AAudioStreamBuilder_setErrorCallback(b, audio_err, 0);
    aaudio_result_t e = AAudioStreamBuilder_openStream(b, &stream);
    AAudioStreamBuilder_delete(b);
    if (e != AAUDIO_OK) { stream = 0; LOG("no sound: %s", AAudio_convertResultToText(e)); return; }
    AAudioStream_setBufferSizeInFrames(stream, AAudioStream_getFramesPerBurst(stream) * 3);
    AAudioStream_requestStart(stream);
}

static s64 now_ns(void);
#include "direct.h"
#include "fit.h"

/* ---- the screens ---- */
/* Pictures are enlarged by whole pixels to at least 4 times the DS's before the display's own smooth
 * scaling: sharp pixels at any size. */
static int enlarged(int scale) { int s = scale; while (s < 4) s += scale; return s; }
static pthread_mutex_t win_mu = PTHREAD_MUTEX_INITIALIZER, frame_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t frame_cv = PTHREAD_COND_INITIALIZER;
static struct { ANativeWindow *w; Direct *d; int size, hz, rate, dirty, vw, vh; u32 made; s64 posted; } win[2];      /* made: the picture it shows or waits for (HiresImage); vw, vh: its size when it came; size: enlargement its buffers have, -1: they are as large as it; hz: the most its display can show */
static u32 shown[2][SCREEN_W * SCREEN_H];
static u32 whole[2][SCREEN_W * SCREEN_H];    /* the last one with the DS's own 3D in it: most frames go without under a remastered picture */
static int bare;
static u32 frame_no, ahead_no;              /* the next picture's 3D layer is known, its 2D not yet */
static int wake_fd = -1; static atomic_int wake_wanted;     /* the drawing thread waits for the display, but has a screen that needs not */
static s64 frame_born;                      /* when the buttons and the touch were read for the frame in `shown` */
static atomic_int opt_direct = 1;

/* the picture options, and the machinery behind them once it was first wanted */
static atomic_int opt_gpu = 1, gpu_on, gpu_us;       /* the graphics chip is wanted; it draws (1) or cannot (-1); its time for a picture */
static atomic_int opt_textures, opt_effect, opt_strength = 100, opt_where;      /* where: 0 both screens, 1 the top one, 2 the bottom one */
static char *own_effect; static atomic_int own_new; /* the player's own (frame_mu), and that it changed */
static char effect_fault[200];                       /* frame_mu */
static int chip_painted;                            /* the drawing thread's: the graphics chip made a picture */
static s64 now_ns(void);
static atomic_int opt_adapt = 1, now_scale = 1;     /* a smaller picture when the wanted one takes too long; the size in use */
static atomic_int opt_scale = 1, opt_smooth, opt_soften;
static _Atomic(Hires *) hires;
static atomic_int hires_on, pic_ms10, pic_fps10;
static atomic_int opt_remaster, opt_fit;            /* the remastered picture is wanted; a screen's space may be wider than its picture, which then goes in the middle */
static HdSettings opt_hd = {.scale = 2, .textures = HD_TEX_PAINTED, .shading = 1, .shadows = 1, .round = 1, .wide = 1, .range = 1, .hud = 1};      /* frame_mu */
static atomic_int present_tid;
static int want_remaster(void) { Hires *h = atomic_load(&hires); return atomic_load(&opt_remaster) && h && hires_remastered(h) >= 0; }
static int want_hires(void) { return (want_remaster() || atomic_load(&opt_scale) > 1 || atomic_load(&opt_smooth) || atomic_load(&opt_soften)) && atomic_load(&hires); }

enum { SHARP, SMOOTH, GRID, LINES };
static atomic_int opt_filter, opt_colours, repaint;

#define RGBX(p) (0xFF000000u | ((p) & 0xFF) << 16 | ((p) & 0xFF00) | ((p) >> 16 & 0xFF))      /* ARGB word to R, G, B, X bytes */
/* The DS's panels show paler, softer colours than a phone's: each colour takes in some of the others. */
static u32 panel(u32 p) {
    u32 r = p >> 16 & 0xFF, g = p >> 8 & 0xFF, b = p & 0xFF;
    return (r * 208 + g * 40 + b * 8) >> 8 << 16 | (r * 20 + g * 204 + b * 32) >> 8 << 8 | (r * 24 + g * 36 + b * 180) >> 8;
}
static u32 dim(u32 q, u32 of4) { return 0xFF000000u | ((q & 0xFF00FF) * of4 >> 2 & 0xFF00FF) | ((q & 0xFF00) * of4 >> 2 & 0xFF00); }

static void paint(u32 *bits, int stride, const u32 *src, int scale, int size, int filter, int colours) {
    /* the rows are made in ordinary memory: a display's is quick to write but can be very slow to read */
    static u32 row[SCREEN_W * HIRES_MAX], line[SCREEN_W * HIRES_MAX * 4], gap[SCREEN_W * HIRES_MAX * 4];
    int k = size / scale, sw = SCREEN_W * scale;
    for (int y = 0; y < SCREEN_H * scale; y++) {
        u32 *to = bits + (size_t)(y * k) * (size_t)stride, *d = line;
        const u32 *p = src + y * sw;
        if (colours) { for (int x = 0; x < sw; x++) row[x] = panel(p[x]); p = row; }
        if (k == 1) for (int x = 0; x < sw; x++) d[x] = RGBX(p[x]);
        else for (int x = 0; x < sw; x++) { u32 q = RGBX(p[x]); for (int j = 0; j < k; j++) d[x * k + j] = q; }
        if (filter == GRID) for (int x = size - 1; x < sw * k; x += size) d[x] = dim(d[x], 3);       /* a gap after each of the DS's own pixels */
        int last = filter >= GRID && (y * k + k) % size == 0;
        for (int j = 0; j < k - last; j++) memcpy(to + (size_t)j * (size_t)stride, d, (size_t)(sw * k) * 4);
        if (last) {
            for (int x = 0; x < sw * k; x++) gap[x] = dim(d[x], filter == GRID ? 3 : 2);
            memcpy(to + (size_t)(k - 1) * (size_t)stride, gap, (size_t)(sw * k) * 4);
        }
    }
}

/* what to finish a picture with: an effect at the display's own size, or the plain enlargement */
static HiresPaint how(int i, HiresImage img, int size, int fx, int fit, int w, int h) {
    return (HiresPaint){.screen = i, .fit = fit, .remastered = img.gpu == 2, .px = img.gpu ? 0 : img.px, .scale = img.scale, .size = size, .filter = atomic_load(&opt_filter), .colours = atomic_load(&opt_colours),
                        .effect = fx, .strength = (float)atomic_load(&opt_strength) / 100.0f, .time = (float)(now_ns() / 1000000 % 3600000) * 0.001f, .w = w, .h = h};
}
/* the picture into plain memory, by whoever has it */
static void fill(int i, HiresImage img, u32 *px, int stride, int size, int fx, int fit, int w, int h) {
    if (img.gpu || fx || fit) { HiresPaint p = how(i, img, size, fx, fit, w, h); p.out = px; p.stride = stride; chip_painted = 1; hires_paint(atomic_load(&hires), &p); }
    else paint(px, stride, img.px, img.scale, size, atomic_load(&opt_filter), atomic_load(&opt_colours));
}
/* 0 when no picture was free: the next one goes instead */
/* Moments between the game's frames are only smooth when they are shown as evenly as they were made. A remastered one takes much of the time between
 * two, now a little more and now less, and would come one refresh late now and then. So each goes out when the next one is begun: they are all
 * equally late. The drawing thread only. */
static int evenly;
/* How long the graphics chip really takes for a remastered picture. Its own timer leaves much out on a chip that works in tiles: at the highest
 * detail it said 7 ms while pictures piled up. So the fence of each picture tells when it was done. The drawing thread only. */
static struct { struct { int fd; s64 began, turn; } wait[8]; int n, fd, late; s64 last; double ns; } chip = {.fd = -1};     /* fd: this round's; turn: the refresh it was begun with; ns: on average; late: how many were done too late for the display */
static s64 fence_done(int fd) {             /* 0: not yet */
    struct pollfd p = {fd, POLLIN, 0};
    if (poll(&p, 1, 0) == 0) return 0;
    struct sync_fence_info f[8];
    struct sync_file_info i = {.num_fences = 8, .sync_fence_info = (__u64)(uintptr_t)f};
    s64 t = 0;
    if (!ioctl(fd, SYNC_IOC_FILE_INFO, &i)) for (u32 k = 0; k < i.num_fences && k < 8; k++) if ((s64)f[k].timestamp_ns > t) t = (s64)f[k].timestamp_ns;
    return t ? t : now_ns();
}
static void chip_drop(void) { close(chip.wait[0].fd); chip.n--; memmove(chip.wait, chip.wait + 1, (size_t)chip.n * sizeof *chip.wait); }
static void chip_read(void) {
    while (chip.n) {
        s64 t = fence_done(chip.wait[0].fd), from = chip.wait[0].began > chip.last ? chip.wait[0].began : chip.last;
        if (!t) break;
        if (t > from && t - from < 500000000) {
            double v = (double)(t - from);
            if (chip.ns && v > chip.ns * 2) v = chip.ns * 2;       /* one that made a place's textures is not what the others take; if they all do, it is soon there */
            chip.ns = chip.ns ? chip.ns + (v - chip.ns) * 0.12 : v;
        }
        /* it goes out with the next refresh and is on the display with the one after, which looks a little earlier */
        if (chip.wait[0].turn && t - chip.wait[0].turn > 2 * (s64)atomic_load(&turn_ns) - 3000000) chip.late++;
        chip.last = t;
        chip_drop();
    }
}
static void chip_watch(s64 began, s64 turn) {         /* this round's picture is on its way */
    if (chip.fd < 0) return;
    if (!began) { close(chip.fd); chip.fd = -1; return; }
    if (chip.n == 8) chip_drop();
    chip.wait[chip.n].fd = chip.fd; chip.wait[chip.n].turn = turn; chip.wait[chip.n++].began = began; chip.fd = -1;
}
/* how many pictures came late since the last call: the display's own word, or the chip's where the display says nothing */
static int came_late(void) {
    static u32 late, seen; static int silent;
    const u32 l = atomic_load(&turns_late), s = atomic_load(&turns_seen); const int by_chip = chip.late; int n = (int)(l - late);
    silent = s == seen ? silent + 1 : 0;
    if (silent > 30) n = by_chip;
    late = l; seen = s; chip.late = 0;
    return n;
}
/* How many a second are really drawn. Those that can't be made in time in most cases are worse than fewer that can: 92 a second on a display of 120
 * stutter, 60 don't. After a while the higher number is tried again. */
static struct { int hz, asked, n, late, calm, wait; } even = {.wait = 1200};
static atomic_int even_hz;
static int rate_of(int asked, int remaster) {
    if (!remaster) even.asked = 0;
    if (even.asked != asked) { even.asked = even.hz = asked; even.n = even.late = even.calm = 0; even.wait = 1200; }
    atomic_store(&even_hz, even.hz);
    return even.hz;
}
static void rate_seen(double took, double due, double chip) {        /* ns: since the picture before; what it should be; the graphics chip's time for one */
    even.n++; even.calm++;
    if (took > due * 1.4 || chip > due) even.late++;
    if (even.n < 60) return;
    if (even.late > 6 && even.hz > 60) { even.hz = 60; even.calm = 0; even.wait = even.wait < 20000 ? even.wait * 2 : even.wait; fprintf(stderr, "picture: %d of 60 were late, now 60 a second\n", even.late); }
    else if (even.hz < even.asked && even.calm > even.wait && even.late < 2 && chip < due * 0.4) { even.hz = even.asked; even.calm = 0; }
    even.n = even.late = 0;
}

/* a screen's space; win_mu held */
static void space(int i, int *w, int *h) {
    *w = *h = 0;
    if (!win[i].w) return;
    if (win[i].d) { *w = ANativeWindow_getWidth(win[i].w); *h = ANativeWindow_getHeight(win[i].w); } else { *w = win[i].vw; *h = win[i].vh; }
    if (*w < 1 || *h < 1 || *w > 4096 || *h > 4096) *w = *h = 0;
}
static int blit(int i, HiresImage img, float rate, s64 born, int prompt) {
    ANativeWindow *w = win[i].w;
    Hires *hi = atomic_load(&hires);
    int fx = atomic_load(&opt_effect), where = atomic_load(&opt_where), vw, vh;
    space(i, &vw, &vh);
    if (fx && (!hi || (where && where != i + 1) || !hires_effect(hi, fx))) fx = 0;
    int other = atomic_load(&opt_fit) && vw && abs(vw * 3 - vh * 4) > 12;            /* not the shape of a DS screen */
    int fit = other && hi && hires_effect(hi, EF_FIT), full = vw && (fx || fit || img.gpu == 2);         /* full: the chip fills the whole space, at its own resolution */
    int size = atomic_load(&opt_filter) == SMOOTH && !fx ? img.scale : enlarged(img.scale);     /* smooth: the display does all of the enlarging */
    int pw = full ? vw : SCREEN_W * size, ph = full ? vh : SCREEN_H * size;
    if (win[i].d) {
        ARect to = {0, 0, vw, vh};
        if (other && !full) { int tw = vw * 3 > vh * 4 ? vh * 4 / 3 : vw, th = tw * 3 / 4; to = (ARect){(vw - tw) / 2, (vh - th) / 2, (vw + tw) / 2, (vh + th) / 2}; }
        win[i].d->prompt = prompt;
        u32 *px; int stride, fence = -1, k;
        if ((img.gpu || full) && hires_straight(hi)) {        /* the chip draws into the display's own picture */
            k = direct_begin(win[i].d, pw, ph, 1, 0, 0);
            if (k == -1) return 0;
            if (k >= 0) {
                HiresPaint p = how(i, img, size, fx, fit, pw, ph);
                p.hardware = win[i].d->buf[k].b; p.fence = &fence;
                chip_painted = 1;
                if (hires_paint(hi, &p)) {
                    if (img.gpu == 2 && fence >= 0) { if (chip.fd >= 0) close(chip.fd); chip.fd = fcntl(fence, F_DUPFD_CLOEXEC, 0); }
                    direct_end(win[i].d, k, to, rate, born, fence, evenly && !prompt);
                    return 1;
                }
                if (fence >= 0) close(fence);
                direct_cancel(win[i].d, k);
                fprintf(stderr, "screen %d: the graphics chip's picture is copied\n", i);
            }
        }
        k = direct_begin(win[i].d, pw, ph, 0, &px, &stride);
        if (k == -1) return 0;
        if (k >= 0) {
            fill(i, img, px, stride, size, fx, fit, pw, ph);
            direct_end(win[i].d, k, to, rate, born, -1, evenly && !prompt);
            return 1;
        }
        fprintf(stderr, "screen %d: no direct pictures here\n", i);
        direct_close(win[i].d); win[i].d = 0;
    }
    if (win[i].size != (full ? -1 : size)) { ANativeWindow_setBuffersGeometry(w, pw, ph, WINDOW_FORMAT_RGBX_8888); ANativeWindow_setFrameRate(w, rate, ANATIVEWINDOW_FRAME_RATE_COMPATIBILITY_DEFAULT); win[i].size = full ? -1 : size; }
    ANativeWindow_Buffer b;
    if (ANativeWindow_lock(w, &b, 0)) return 1;
    if (b.width >= pw && b.height >= ph) fill(i, img, b.bits, b.stride, size, fx, fit, pw, ph);
    ANativeWindow_unlockAndPost(w);
    return 1;
}
/* the drawing thread: takes over a new effect of the player's, and notes what is wrong with the one in use */
static void effects(void) {
    static int said = -1;
    Hires *h = atomic_load(&hires);
    int fx = atomic_load(&opt_effect), fresh = atomic_exchange(&own_new, 0);
    if (!h || (!fresh && fx == said)) return;
    if (fresh) {
        pthread_mutex_lock(&frame_mu); char *src = own_effect ? strdup(own_effect) : 0; pthread_mutex_unlock(&frame_mu);
        hires_own_effect(h, src); free(src);
    }
    said = fx;
    int ok = !fx || hires_effect(h, fx);
    pthread_mutex_lock(&frame_mu); snprintf(effect_fault, sizeof effect_fault, "%s", ok ? "" : hires_effect_error(h)); pthread_mutex_unlock(&frame_mu);
}
/* win_mu held */
static void put(int i, HiresImage img, int smooth_hz, s64 now, s64 born) {
    if (!win[i].w) return;
    int rate = smooth_hz ? smooth_hz < win[i].hz ? smooth_hz : win[i].hz : 60;
    if (win[i].rate != rate) { if (win[i].rate) win[i].size = 0; win[i].rate = rate; }
    /* the lower screen refreshes less often than the upper one: more than it shows would only wait in line */
    if (!win[i].dirty || (smooth_hz && now - win[i].posted < 1000000000LL / win[i].hz - 3000000)) return;
    if (win[i].d) win[i].d->turn = smooth_hz && evenly ? now : 0;
    if (!blit(i, img, rate == 60 ? 59.8261f : (float)rate, born, !smooth_hz)) return;
    win[i].dirty = 0; win[i].posted = now;
}

/* how old the buttons are when the display takes the picture made from them */
static void delays(char *out, size_t n) {
    out[0] = 0;
    if (pthread_mutex_trylock(&win_mu)) return;         /* being drawn to: not worth waiting for */
    int a = win[0].d ? atomic_load(&win[0].d->delay10) : 0, b = win[1].d ? atomic_load(&win[1].d->delay10) : 0;
    pthread_mutex_unlock(&win_mu);
    if (a || b) snprintf(out, n, "delay: top %.0f ms, bottom %.0f ms", a / 10.0, b / 10.0);
}
static s64 now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }

static s64 vsync_at;
static int vsync_asked;
static void on_vsync(int64_t t, void *arg) { vsync_at = t; vsync_asked = 0; }
#define WOKEN 7
/* the next refresh of the display, or a while without one; 0 when the machine made a picture before that, and that may be told: only once
 * a refresh, or a device that is slow to draw would never come to anything else */
static s64 next_vsync(AChoreographer *c, int tell) {
    if (c) {
        if (!vsync_asked) { vsync_at = 0; vsync_asked = 1; AChoreographer_postFrameCallback64(c, on_vsync, 0); }
        for (int k = 0; k < 6 && !vsync_at; k++) if (ALooper_pollOnce(25, 0, 0, 0) == WOKEN) {
            uint64_t n;
            if (read(wake_fd, &n, sizeof n) == sizeof n && !vsync_at && tell) return 0;
        }
        if (!vsync_at) vsync_asked = 0;
    } else usleep(8000);
    return vsync_at ? vsync_at : now_ns();
}

static int percent(int size);
static HiresOptions options(int remaster, int size, int hz) {
    HiresOptions o = {.scale = atomic_load(&opt_scale), .smooth = hz, .soften = atomic_load(&opt_soften), .gpu = atomic_load(&opt_gpu), .textures = atomic_load(&opt_textures), .remaster = remaster};
    if (!remaster) { o.scale = size; return o; }
    pthread_mutex_lock(&frame_mu); o.hd = opt_hd; pthread_mutex_unlock(&frame_mu);
    o.hd.percent = percent(size);
    pthread_mutex_lock(&win_mu); for (int i = 0; i < 2; i++) space(i, &o.view[i][0], &o.view[i][1]); pthread_mutex_unlock(&win_mu);
    return o;
}
/* The size a picture is drawn at: 1 to 8 times the DS's; or for a remastered one a step, of which each detail has some, the highest being all of it. In percent
 * of the display's resolution: up to 100 with smoothed edges, and so is all of `high`. */
static const int steps[5][6] = {{0}, {1, 70}, {3, 70, 85, 100}, {5, 70, 85, 100, 125, 150}, {5, 70, 100, 140, 170, 200}};     /* how many; then they */
static int detail(void) { pthread_mutex_lock(&frame_mu); int d = opt_hd.scale; pthread_mutex_unlock(&frame_mu); return d < 1 || d > 4 ? 2 : d; }
static int percent(int size) { const int *t = steps[detail()]; return t[size < 1 ? 1 : size > t[0] ? t[0] : size]; }
static int wanted(int remaster) { return remaster ? steps[detail()][0] : atomic_load(&opt_scale); }
static int softened(int remaster) { if (!remaster) return atomic_load(&opt_soften); pthread_mutex_lock(&frame_mu); int d = opt_hd.smooth2d; pthread_mutex_unlock(&frame_mu); return d; }
static const double *areas(int remaster) {         /* how much there is to draw at each size */
    static double a[9]; for (int i = 1; i < 9; i++) { const double k = remaster ? percent(i) / 100.0 : i; a[i] = k * k; }
    return a;
}
/* The size that held in this game, for each detail, in percent of the display's resolution: the next start begins with it, and not with one too large. */
static atomic_int held[5]; static char held_path[540];
static void held_read(void) {
    snprintf(held_path, sizeof held_path, "%s", learned_path);
    char *dir = strrchr(held_path, '/'); snprintf(dir ? dir + 1 : held_path, 16, "size.txt");
    FILE *f = fopen(held_path, "r"); if (!f) return;
    int v[4]; if (fscanf(f, "%d %d %d %d", v, v + 1, v + 2, v + 3) == 4) for (int i = 0; i < 4; i++) atomic_store(&held[i + 1], v[i]);
    fclose(f);
}
static void held_write(void) {              /* the machine's thread, when it stands still */
    static int was[5]; int now[5] = {0}; for (int i = 1; i < 5; i++) now[i] = atomic_load(&held[i]);
    if (!memcmp(was, now, sizeof was)) return;
    FILE *f = fopen(held_path, "w"); if (!f) return;
    fprintf(f, "%d %d %d %d\n", now[1], now[2], now[3], now[4]); fclose(f); memcpy(was, now, sizeof was);
}
static int first_size(int remaster, int want) {     /* where nothing is known: the display's own resolution */
    if (!remaster || !atomic_load(&opt_adapt)) return want;
    const int pct = atomic_load(&held[detail()]); int k = 1;
    while (k < want && percent(k + 1) <= (pct ? pct : 100)) k++;
    return k;
}
static atomic_int too_hot;                  /* the system slows the device down already: nothing larger is tried (AThermalStatus, from "severe" on) */
static void heat(void *data, int status) { atomic_store(&too_hot, status >= 3); }
static void heat_watch(void) {              /* since Android 11 */
    void *h = dlopen("libandroid.so", RTLD_NOW); if (!h) return;
    void *(*get)(void) = (void *(*)(void))dlsym(h, "AThermal_acquireManager");
    int (*tell)(void *, void (*)(void *, int), void *) = (int (*)(void *, void (*)(void *, int), void *))dlsym(h, "AThermal_registerThermalStatusListener");
    void *m = get && tell ? get() : 0; if (m) tell(m, heat, 0);
}
static Fit fit_seen; static int late_seen;  /* frame_mu: for the numbers over the picture; late pictures in the last second */
/* the size and why it isn't larger, in one line */
static long sys_number(const char *path) { long v = 0; FILE *f = fopen(path, "r"); if (f) { if (fscanf(f, "%ld", &v) != 1) v = 0; fclose(f); } return v; }
static void size_told(char *out, size_t n) {
    pthread_mutex_lock(&frame_mu); const Fit f = fit_seen; const int late = late_seen; pthread_mutex_unlock(&frame_mu);
    if (!f.size) return;
    char tried[60] = "", why[110] = "", clock[50] = "";
    if (f.said) snprintf(tried, sizeof tried, "; %d%% failed: %d late, %.1f ms", percent(f.said), f.said_late, f.said_cost * 1e-6);
    if (!atomic_load(&opt_adapt)) snprintf(why, sizeof why, ", fixed");
    else if (f.why == FIT_BUSY) snprintf(why, sizeof why, ", no time left%s", tried);
    else if (f.why == FIT_RESTS) snprintf(why, sizeof why, "%s, again in %.0f s", tried, f.rest[f.size + 1] * f.due * 1e-9);
    else if (f.why == FIT_WARM) snprintf(why, sizeof why, ", too hot for more%s", tried);
    else if (f.why == FIT_SOONER) snprintf(why, sizeof why, ", %d%% soon%s", percent(f.size + 1), tried);
    const long now = sys_number("/sys/class/kgsl/kgsl-3d0/gpuclk") / 1000000, top = sys_number("/sys/class/kgsl/kgsl-3d0/max_gpuclk") / 1000000;     /* many devices don't let an app read it */
    if (now > 0) snprintf(clock, sizeof clock, "; GPU at %ld of %ld MHz", now, top);
    snprintf(out, n, "\nsize %d%% of %d%s; %d late%s", percent(f.size), percent(wanted(1)), why, late, clock);
}
/* the screens that are the DS's own picture, ahead of everything that takes longer */
static void flats(u32 mine[2][SCREEN_W * SCREEN_H], const int *flat, s64 now, s64 born) {
    if (!flat[0] && !flat[1]) return;
    pthread_mutex_lock(&win_mu);
    for (int i = 0; i < 2; i++) if (flat[i]) { win[i].dirty = 1; put(i, (HiresImage){mine[i], 1, 0}, 0, now, born); }
    pthread_mutex_unlock(&win_mu);
}

/* Android 13's performance hints: the system raises the clocks as soon as frames take too long, not when it
 * notices by itself. Looked up at run time, as the app also runs on Android 11 and 12. One for each thread that has a time to keep. */
typedef struct { void *session; int tried; s64 due; int (*target)(void *, int64_t); int (*report)(void *, int64_t);
    int (*report2)(void *, void *); void *work; void (*begin)(void *, int64_t), (*total)(void *, int64_t), (*cpu)(void *, int64_t), (*gpu)(void *, int64_t); } Hint;     /* since Android 15: with the graphics chip's part, so that its clock is kept up too */
static Hint machine_hint, draw_hint;
static void hint_work(Hint *t, s64 due, s64 took, s64 chip_took) {     /* on the thread itself: what a piece of work may take, and took; the graphics chip's part of it, or 0 */
    if (!t->tried) {
        t->tried = 1;
        void *h = dlopen("libandroid.so", RTLD_NOW);
        if (!h) return;
        void *(*get)(void) = (void *(*)(void))dlsym(h, "APerformanceHint_getManager");
        void *(*create)(void *, const int32_t *, size_t, int64_t) = (void *(*)(void *, const int32_t *, size_t, int64_t))dlsym(h, "APerformanceHint_createSession");
        t->target = (int (*)(void *, int64_t))dlsym(h, "APerformanceHint_updateTargetWorkDuration");
        t->report = (int (*)(void *, int64_t))dlsym(h, "APerformanceHint_reportActualWorkDuration");
        void *m = get && create && t->target && t->report ? get() : 0;
        int32_t tid = (int32_t)gettid();
        t->session = m ? create(m, &tid, 1, due) : 0;
        t->due = due;
        void *(*work)(void) = (void *(*)(void))dlsym(h, "AWorkDuration_create");
        t->report2 = (int (*)(void *, void *))dlsym(h, "APerformanceHint_reportActualWorkDuration2");
        t->begin = (void (*)(void *, int64_t))dlsym(h, "AWorkDuration_setWorkPeriodStartTimestampNanos"); t->total = (void (*)(void *, int64_t))dlsym(h, "AWorkDuration_setActualTotalDurationNanos");
        t->cpu = (void (*)(void *, int64_t))dlsym(h, "AWorkDuration_setActualCpuDurationNanos"); t->gpu = (void (*)(void *, int64_t))dlsym(h, "AWorkDuration_setActualGpuDurationNanos");
        if (t->session && work && t->report2 && t->begin && t->total && t->cpu && t->gpu) t->work = work();
        fprintf(stderr, "performance hints for the %s: %s%s\n", t == &draw_hint ? "picture" : "machine", t->session ? "on" : "not on this device", t->work ? ", with the graphics chip's time" : "");
    }
    if (!t->session || took <= 0) return;
    if (t->due != due) { t->target(t->session, due); t->due = due; }
    if (chip_took > 0 && t->work) {         /* the two work side by side */
        t->begin(t->work, now_ns() - took); t->total(t->work, took > chip_took ? took : chip_took); t->cpu(t->work, took); t->gpu(t->work, chip_took);
        t->report2(t->session, t->work);
    } else t->report(t->session, took);
}

/* the pictures held back until now */
static void go_now(void) {
    if (!evenly) return;
    pthread_mutex_lock(&win_mu);
    for (int i = 0; i < 2; i++) if (win[i].d) direct_go(win[i].d);
    pthread_mutex_unlock(&win_mu);
}

static void *present(void *arg) {
    static u32 mine[2][SCREEN_W * SCREEN_H];
    static HiresImage img[2];
    u32 seen = 0, seen_ahead = 0; s64 born = 0, early = 0; int told = 0;       /* early: the processor's time for a layer drawn ahead */
    int flat[2] = {0, 0};                   /* no 3D on this screen in the last picture: it needs nothing drawn anew and need not wait */
    Fit now_fit = {0};
    int late_now = 0, late_half = 0;        /* late pictures in this half second, and in the one before */
    double tick = 1e9 / 60; s64 last_tick = 0;      /* what the upper display really refreshes at, whatever was asked of it */
    int unused = 0;                         /* rounds without a picture from the graphics chip */
    int was = 0, pics = 0; s64 drawn = 0, mark = now_ns(), busy = 0;
    ALooper *looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
    if (wake_fd >= 0) ALooper_addFd(looper, wake_fd, WOKEN, ALOOPER_EVENT_INPUT, 0, 0);
    AChoreographer *cho = AChoreographer_getInstance();
    setpriority(PRIO_PROCESS, 0, -8);
    atomic_store(&present_tid, (int)gettid());
    for (;;) {
        int remaster = want_remaster();
        if (remaster && !hires_remastered(atomic_load(&hires))) hires_warm(atomic_load(&hires));       /* while the game is still loading, or its opening shows */
        int hz = atomic_load(&fast) ? 0 : rate_of(atomic_load(&opt_smooth), remaster), on = atomic_load(&hires_on), idle = 0;
        int calm = on && !softened(remaster);     /* a screen without 3D is the DS's own picture */
        s64 now;
        atomic_store(&wake_wanted, calm && hz && (flat[0] || flat[1]));
        double since = 0;
        if (on && hz && !atomic_load(&paused)) {
            now = next_vsync(cho, !told);
            told = !now;
            if (!now) {                     /* the touch screen, mostly: at once, not with the upper display's next refresh */
                pthread_mutex_lock(&frame_mu);
                int came = frame_no != seen;
                seen = frame_no; born = frame_born;
                if (came) memcpy(mine, shown, sizeof mine);
                pthread_mutex_unlock(&frame_mu);
                if (came && calm) flats(mine, flat, now_ns(), born);
                continue;
            }
            if (now - last_tick > 4000000 && now - last_tick < 40000000) tick += ((double)(now - last_tick) - tick) * 0.05;
            last_tick = now;
            if (now - drawn < 1000000000LL / hz - 3000000) continue;        /* the display is faster than asked for */
            since = drawn ? (double)(now - drawn) : 0;
            drawn = now;
            atomic_store(&turn_len, (s64)(tick * (tick < 12e6 && hz < 75 ? 2 : 1))); atomic_store(&turn_at, now);       /* 60 on a display of 120: every other one */
            if (remaster) chip_read();
            go_now();
            evenly = remaster;
        } else {
            go_now();
            evenly = 0; atomic_store(&turn_at, 0);
            struct timespec until;
            clock_gettime(CLOCK_REALTIME, &until);
            until.tv_nsec += 100000000; if (until.tv_nsec >= 1000000000) { until.tv_nsec -= 1000000000; until.tv_sec++; }
            pthread_mutex_lock(&frame_mu);
            while (atomic_load(&running) && frame_no == seen && ahead_no == seen_ahead && !idle) idle = pthread_cond_timedwait(&frame_cv, &frame_mu, &until) == ETIMEDOUT;
            int only = frame_no == seen && ahead_no != seen_ahead;
            seen_ahead = ahead_no;
            pthread_mutex_unlock(&frame_mu);
            now = now_ns();
            drawn = 0;
            if (only && atomic_load(&running)) {        /* the picture's 3D, while the machine makes the rest of it */
                if (on && now_fit.size) { HiresOptions o = options(remaster, now_fit.size, hz); if (hires_ahead(atomic_load(&hires), &o)) early = now_ns() - now; }
                continue;
            }
        }
        if (!atomic_load(&running)) return 0;
        pthread_mutex_lock(&frame_mu);
        int came = frame_no != seen;
        seen = frame_no; born = frame_born;
        if (came || !on) memcpy(mine, !on && bare ? whole : shown, sizeof mine);
        pthread_mutex_unlock(&frame_mu);
        int fresh = !idle || on != was, again = atomic_exchange(&repaint, 0);
        effects();
        s64 t0 = now_ns();
        int plain = on && !softened(remaster);
        if (plain && came) flats(mine, flat, now, born);
        if (on) {
            int want = wanted(remaster), key = remaster ? 100 + detail() : want;
            if (key != now_fit.asked || !atomic_load(&opt_adapt)) now_fit = fit_new(first_size(remaster, want), key);
            atomic_store(&now_scale, remaster ? percent(now_fit.size) : now_fit.size);
            HiresOptions o = options(remaster, now_fit.size, hz);
            fresh = hires_draw(atomic_load(&hires), now, &o, img) || !was;
            if (!img[0].px && !img[0].gpu) continue;
        } else for (int i = 0; i < 2; i++) img[i] = (HiresImage){mine[i], 1, 0};
        fresh |= again;
        was = on;
        pthread_mutex_lock(&win_mu);
        for (int k = 0, first = img[0].scale > img[1].scale; k < 2; k++) {      /* the quick one first */
            int i = k ^ first, was_flat = flat[i];
            flat[i] = plain && img[i].scale == 1;
            if (again) win[i].dirty = 1;
            if (flat[i] && was_flat) put(i, (HiresImage){mine[i], 1, 0}, 0, now, born);        /* gone already, unless no picture was free */
            else {              /* a screen where nothing has changed is left as it is; only an effect of the player's own may move by itself */
                if (fresh && (!img[i].made || img[i].made != win[i].made || atomic_load(&opt_effect) == EF_OWN)) win[i].dirty = 1;
                put(i, img[i], on ? hz : 0, now, born);
            }
            win[i].made = img[i].made;
        }
        pthread_mutex_unlock(&win_mu);
        s64 t1 = now_ns();
        if (fresh) { pics++; busy += t1 - t0 + early; }
        int drew = hz || early;
        double chip_ms = 0; const char *chip_name;
        int has = on ? hires_gpu(atomic_load(&hires), &chip_ms, &chip_name) : 0, by_chip = on && (img[0].gpu || img[1].gpu);
        if (chip_painted) unused = chip_painted = 0; else if (atomic_load(&hires) && ++unused == 20) hires_rest(atomic_load(&hires));
        if (remaster) {
            chip_watch(hires_began(atomic_load(&hires)), hz ? drawn : 0); chip_read();
            if (chip.ns > chip_ms * 1e6) chip_ms = chip.ns * 1e-6;
        }
        atomic_store(&gpu_on, has < 0 ? -1 : by_chip); atomic_store(&gpu_us, (int)(chip_ms * 1000));
        if ((by_chip ? fresh && chip_ms > 0 : drew) && on && img[0].scale + img[1].scale > 2 && now_fit.asked > 1) {
            double due = 1e9 / (hz ? hz : 60), t = by_chip ? chip_ms * 1e6 : (double)(t1 - t0 + early);
            if (hz && tick > due) due = tick;
            atomic_store(&turn_ns, (int)due);
            const int before = now_fit.size, late = remaster ? came_late() : t > due;
            if (remaster) late_now += late;
            fit_step(&now_fit, remaster ? 1 : 2, wanted(remaster), t, due, late > 0, atomic_load(&too_hot), areas(remaster));
            if (now_fit.size != before) {
                chip.ns = 0;                /* what the other size took says nothing about this one */
                if (now_fit.size > before) fprintf(stderr, "picture: size %d%%, from %d%%\n", percent(now_fit.size), percent(before));
                else fprintf(stderr, "picture: size %d%%: at %d%% %d were late, %.1f of %.1f ms each\n", percent(now_fit.size), percent(before), now_fit.said_late, now_fit.said_cost * 1e-6, due * 1e-6);
            } else if (remaster && now_fit.count == FIT_HELD) atomic_store(&held[now_fit.asked - 100], percent(now_fit.size));
        }
        if (since > 0 && remaster) { int top = win[0].w ? win[0].hz : 60; rate_seen(since, 1e9 / (hz < top ? hz : top), chip_ms * 1e6); }
        if (hz) hint_work(&draw_hint, 1000000000LL / hz, t1 - t0, by_chip ? (s64)(chip_ms * 1e6) : 0);
        early = 0;
        if (t1 - mark > 500000000LL) {
            atomic_store(&pic_fps10, (int)(pics * 10000000000LL / (t1 - mark)));
            atomic_store(&pic_ms10, pics ? (int)(busy / pics / 100000) : 0);
            pthread_mutex_lock(&frame_mu); fit_seen = remaster ? now_fit : (Fit){0}; late_seen = late_now + late_half; pthread_mutex_unlock(&frame_mu);
            late_half = late_now; late_now = 0;
            mark = t1; pics = 0; busy = 0;
        }
    }
}

/* ---- the machine ---- */
static void sleep_until(s64 t) { struct timespec s = {t / 1000000000LL, t % 1000000000LL}; while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &s, 0) == EINTR) {} }

static void learn(Cpu *c, u32 pc, u32 thumb) {      /* code discovery missed: the next build compiles it */
    FILE *f = fopen(learned_path, "a");
    if (f) { fprintf(f, "%d %08x %s\n", c->arch == 5 ? 9 : 7, pc, thumb ? "t" : "a"); fclose(f); }
}

/* ---- the right cores ----
 * On the AYN Thor, Android keeps a game on the three small cores whenever another window counts as the top app,
 * and a busy game then misses frames (measured by the Peanuts Native project). So the machine's thread asks for
 * the larger ones itself: when it is out of the top-app group, or needs most of the frame time. When neither holds
 * it gives them back, which saves battery. */
static int out_of_top_app(void) {
    char b[512] = "";
    int fd = open("/proc/self/cgroup", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t n = read(fd, b, sizeof b - 1);
    close(fd);
    b[n > 0 ? n : 0] = 0;
    return strstr(b, ":cpu:/") != 0 && !strstr(b, "top-app");
}
static void place(int load_pct) {
    static cpu_set_t large, all;
    static int state;                       /* 0 not looked, 1 free, 2 on the large cores, -1 the cores don't differ or can't be read */
    if (!state) {
        int n = (int)sysconf(_SC_NPROCESSORS_CONF);
        long khz[64] = {0}, top = 0;
        CPU_ZERO(&large); CPU_ZERO(&all);
        for (int c = 0; c < n && c < 64; c++) {
            char path[80];
            snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", c);
            FILE *f = fopen(path, "r");
            if (f) { if (fscanf(f, "%ld", &khz[c]) != 1) khz[c] = 0; fclose(f); }
            if (khz[c] > top) top = khz[c];
            CPU_SET(c, &all);
        }
        for (int c = 0; c < n && c < 64; c++) if (top && khz[c] * 4 >= top * 3) CPU_SET(c, &large);
        state = !CPU_COUNT(&large) || CPU_EQUAL(&large, &all) ? -1 : 1;
        fprintf(stderr, "cores: %d of %d are large ones, up to %ld MHz\n", CPU_COUNT(&large), n, top / 1000);
    }
    if (state < 0) return;
    int away = out_of_top_app(), want = away || load_pct > 60 || (state == 2 && load_pct > 35);
    /* asked again while it holds: Android resets it when the app changes group, and a parked core refuses */
    /* a remastered scene is put together by the drawing thread: it goes where the machine goes */
    int tid = atomic_load(&present_tid);
    static int drawer;                      /* it is on them */
    int draw = want_remaster();
    if (tid && draw != drawer && !sched_setaffinity(tid, sizeof large, draw ? &large : &all)) { drawer = draw; fprintf(stderr, "cores: the picture is drawn on %s\n", draw ? "the large ones" : "any"); }
    else if (tid && draw) sched_setaffinity(tid, sizeof large, &large);
    if (want) { if (!sched_setaffinity(0, sizeof large, &large) && state != 2) { state = 2; fprintf(stderr, "cores: on the large ones (%d%% of a frame%s)\n", load_pct, away ? ", not the top app" : ""); } }
    else if (state == 2 && !sched_setaffinity(0, sizeof all, &all)) { state = 1; fprintf(stderr, "cores: free again\n"); }
}

/* ---- when it crashes ----
 * The log gets the place in the game, which a system crash report cannot name. Then the usual handling goes on. */
static const int crash_sig[5] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};
static struct sigaction crash_old[5];
static int crash_fd = 2;
static void crash(int sig, siginfo_t *si, void *uc) {
    static atomic_int once;
    int k = 0;
    while (k < 4 && crash_sig[k] != sig) k++;
    if (!atomic_exchange(&once, 1)) {
        char m[900];
        uintptr_t pc = 0;
#if defined(__aarch64__)
        pc = (uintptr_t)((ucontext_t *)uc)->uc_mcontext.pc;
#endif
        u32 key = 0; int cpu = 0, n;
        n = snprintf(m, sizeof m, "\nCRASH: signal %d, address %p, host pc %p (library at %p)\n", sig, si ? si->si_addr : 0, (void *)pc, (void *)(uintptr_t)crash);
        if (pack_where(&pack, (void *)pc, &key, &cpu)) n += snprintf(m + n, sizeof m - (size_t)n, "in compiled ARM%d code, block %08x (%s)\n", cpu, key & ~1u, key & 1 ? "Thumb" : "ARM");
        for (int i = 0; g && i < 2; i++) {
            const Cpu *c = i ? &g->arm7 : &g->arm9;
            n += snprintf(m + n, sizeof m - (size_t)n, "ARM%d:", i ? 7 : 9);
            for (int r = 0; r < 16; r++) n += snprintf(m + n, sizeof m - (size_t)n, " %08x", c->r[r]);
            n += snprintf(m + n, sizeof m - (size_t)n, " t%u mode %x\n", c->t, c->mode);
        }
        if (write(crash_fd, m, (size_t)n) < 0) {}
    }
    sigaction(sig, &crash_old[k], 0);       /* returning runs the instruction again: now the system's handler gets it */
    if (!si || si->si_code <= 0) raise(sig);
}
static void crash_watch(void) {
    struct sigaction a;
    memset(&a, 0, sizeof a);
    a.sa_sigaction = crash;
    a.sa_flags = SA_SIGINFO | SA_ONSTACK;
    crash_fd = fileno(stderr);
    for (int i = 0; i < 5; i++) sigaction(crash_sig[i], &a, &crash_old[i]);
}

static s64 read_at;
static void show(void) {
    pthread_mutex_lock(&frame_mu);
    memcpy(shown, g->fb, sizeof shown);
    bare = atomic_load(&hires_on) && hires_bare(atomic_load(&hires));
    if (!bare) memcpy(whole, shown, sizeof whole);
    frame_born = read_at;
    frame_no++; atomic_store(&made_at, now_ns());
    pthread_cond_signal(&frame_cv);
    pthread_mutex_unlock(&frame_mu);
    uint64_t one = 1;
    if (atomic_load(&wake_wanted) && write(wake_fd, &one, sizeof one) < 0) {}
}

/* A round of the machine. Games read the buttons and the touch screen when the DS has shown a picture (line 192), and change the next one
 * by them. So a round begins there, right after the player's input was taken, and ends when that next picture is complete:
 * it is on its way to the display as soon as it exists, and is the first one that input can have changed. */
#define REST 192
static void go_round(int hi) {
    if (g->vcount + 1 != 263) nds_run_to(g, 0);         /* not from a state that an earlier version saved at line 0 */
    if (hi && !g->skip) { pthread_mutex_lock(&frame_mu); ahead_no++; pthread_cond_signal(&frame_cv); pthread_mutex_unlock(&frame_mu); }
    nds_run_to(g, REST);
}

/* Going with the display. It refreshes 60 times a second and a DS makes 59.83 pictures, so by itself the time a finished picture waits
 * for the next refresh goes up and down between nothing and a whole one, every six seconds, and at the turn one is shown twice.
 * Instead the machine is held to finish just before the display takes a picture: at most 0.7% faster or slower than a DS, 0.3%
 * once it is there. The sound follows (pace_ppm), and so does the game's clock (rtc_hold). Returns what to add to a round's time. */
#define REFRESH 16667.0
static struct { u32 seen[2]; int missing, rounds, off; double sum, dev, extra; s64 owed; } lock;
static s64 pace(void) {
    u32 n[2] = {atomic_load(&ready[0].n), atomic_load(&ready[1].n)};
    int came[2] = {n[0] != lock.seen[0], n[1] != lock.seen[1]};
    lock.seen[0] = n[0]; lock.seen[1] = n[1];
    lock.missing = came[1] ? 0 : lock.missing + 1;
    int i = came[1] ? 1 : came[0] && lock.missing > 30 ? 0 : -1;        /* the touch screen counts, if there is one */
    if (lock.off) { lock.off--; return 0; }
    double add = lock.sum, slack = 0, every = REFRESH;
    /* With smooth motion pictures are begun at the refresh and take what the machine has by then, so that is what it goes with. The touch screen's
     * say nothing: one that stands still sends none, and the machine would run free. */
    const s64 turn = atomic_load(&turn_at), len = atomic_load(&turn_len), made = atomic_load(&made_at);
    if (turn && made - turn < 100000000 && ((len > 16500000 && len < 16834000) || (len > 8250000 && len < 8417000))) { i = 2; every = (double)len * 1e-3; slack = (double)(len - ((made - turn) % len + len) % len) * 1e-3; }
    if (i >= 0) {
        /* the other screen's takes longer: if it is little, wait for it, so that it makes the same refresh */
        double more = i == 1 && came[0] ? atomic_load(&ready[0].age) - atomic_load(&ready[1].age) : 0;
        lock.extra += ((more > 0 && more < 5000 ? more : 0) - lock.extra) * 0.05;
        double want = 1500 + 2 * lock.dev;
        want = (want > 4000 ? 4000 : want) + (i == 2 ? 1500 : lock.extra);      /* a picture that takes a little longer still makes its refresh */
        double e = fmod((i == 2 ? slack : atomic_load(&ready[i].slack)) - want, every);
        if (e > every / 2) e -= every; else if (e < -every / 2) e += every;
        lock.dev += (fabs(e) - lock.dev) * 0.03;
        add = lock.sum + e * 0.04;
        if (fabs(add) < 118) lock.sum += e * 0.0005;
        if (++lock.rounds > 1800 && lock.dev > 4000) {      /* a display that refreshes at some other rate: nothing to go with */
            fprintf(stderr, "pace: no steady refresh to go with\n");
            memset(&lock, 0, sizeof lock); lock.off = 7200;
            atomic_store(&pace_ppm, 0);
            return 0;
        }
    }
    add = add > 118 ? 118 : add < -118 ? -118 : add;
    atomic_store(&pace_ppm, (int)(add * 1e9 / FRAME_NS));
    lock.owed -= (s64)(add * 1000);                         /* the game's time that went by too early */
    if ((lock.owed > 20000000 || lock.owed < -20000000) && rtc_hold(g, lock.owed * 33513982 / 1000000000)) lock.owed = 0;
    return (s64)(add * 1000);
}

/* Fast forward runs a number of the game's frames in the time of one picture, and draws only the last. The number is
 * what the device manages, measured, up to the speed asked for, and changes rarely: each picture is then as far
 * from the one before it as the next, which is what makes it look smooth. */
static struct { int k, i, calm; double seen, unseen; } fwd;     /* frames a picture, which one it is, pictures without a change; ns of a frame with and without drawing */
static void fwd_measure(int drawn, s64 ns) { double *t = drawn ? &fwd.seen : &fwd.unseen; *t = *t ? *t + ((double)ns - *t) * 0.08 : (double)ns; }
static void fwd_choose(int most) {
    if (fwd.k < 1) { fwd.k = most < 2 ? most : 2; fwd.calm = 0; return; }
    double room = FRAME_NS * 0.9, un = fwd.unseen ? fwd.unseen : fwd.seen;
    int can = un > 0 ? 1 + (int)((room - fwd.seen) / un) : 1;
    can = can < 1 || room < fwd.seen ? 1 : can > most ? most : can;
    fwd.calm++;
    if (fwd.k > most) fwd.k = most;
    else if (can < fwd.k && fwd.calm > 4) { fwd.k--; fwd.calm = 0; }
    else if (can > fwd.k && fwd.calm > (fwd.unseen ? 20 : 4)) { fwd.k++; fwd.calm = 0; }
}

static void *machine(void *arg) {
    setpriority(PRIO_PROCESS, 0, -8);
    audio_open();
    s64 next = now_ns(), mark = next, busy = 0, worst = 0, late = 0, logged = next;
    int frames = 0, was_fast = 0, skip = 0;
    if (g->vcount + 1 == 263) nds_run_to(g, REST);
    Rewind *back = 0; int back_secs = 0;
    u32 tap = 0; int tap_left = 0, asked = 0;
    for (u32 n = 1; atomic_load(&running); n++) {
        if (!atomic_load(&paused)) asked = 0;
        else if (bare && !asked && atomic_load(&hires)) { hires_all(atomic_load(&hires)); asked = 1; }     /* one round more, for the picture of the save */
        else {
            asked = 0;
            save_flush(g); held_write();
            if (stream) AAudioStream_requestPause(stream);
            atomic_store(&parked, 1);
            while (atomic_load(&running) && atomic_load(&paused)) usleep(10000);
            atomic_store(&parked, 0);
            if (stream) AAudioStream_requestStart(stream);
            next = mark = now_ns(); busy = 0; frames = 0;
            continue;
        }
        if (atomic_load(&audio_lost)) audio_open();
        int secs = atomic_load(&rewind_secs);
        if (secs != back_secs) { rewind_free(back); back = secs ? rewind_create((size_t)160 << 20, (u32)secs * 2) : 0; back_secs = secs; }
        if (back && atomic_load(&rewinding)) {      /* steps of half a second, 12 a second; at the oldest one the picture stands still */
            s16 none[1024 * 2];
            if (rewind_pop(back, g)) {
                g->keys = 0; g->touch_down = 0; g->skip = g->skip_next = skip = 0;
                go_round(0);
                while (nds_audio_take(g, none, 1024) == 1024) {}
                show();
            }
            next = now_ns() + 5 * FRAME_NS;
            sleep_until(next);
            mark = now_ns(); busy = 0; frames = 0;
            continue;
        }
        if (back && n % 30 == 0) rewind_push(back, g);
        s64 t0 = now_ns();
        if (!skip) read_at = t0;
        u32 t = atomic_load(&in_touch), in = atomic_load(&in_keys) | atomic_exchange(&in_press, 0), fresh_tap = atomic_exchange(&in_tap, 0);
        /* games look at the touch screen a few times before they believe it: a tap lasts three frames at least */
        if (fresh_tap) { tap = fresh_tap; tap_left = 3; }
        if (tap_left > 0) { tap_left--; if (!(t >> 31)) t = tap; }
        g->keys = (u16)(in & 0xFFF);
        g->blow = in >> 12 & 1;
        if (g->lid != (int)(in >> 13 & 1)) nds_lid(g, in >> 13 & 1);
        g->touch_down = t >> 31;
        if (t >> 31) { g->touch_x = t >> 8 & 0xFF; g->touch_y = t & 0xFF; }
        int hi = want_hires();
        if (hi != atomic_load(&hires_on)) { hires_attach(g, hi ? atomic_load(&hires) : 0); atomic_store(&hires_on, hi); }
        if (hi) hires_remaster(g, want_remaster());
        if (hi) hires_time(atomic_load(&hires), next + FRAME_NS);
        if (cheats.n) cheat_run(&cheats, g);
        int ff = atomic_load(&fast), speed = atomic_load(&ff_speed);
        if (ff && !was_fast) { memset(&fwd, 0, sizeof fwd); fsnd.n = 0; fsnd.on = 0; }
        g->skip = g->skip_next = skip;      /* its 2D and its 3D layer: both are drawn in this round */
        if (ff && !skip) { fwd_choose(speed ? speed / 100 : 16); fwd.i = 0; }
        skip = ff && ++fwd.i < fwd.k;
        go_round(hi && !atomic_load(&opt_smooth));
        s16 snd[1024 * 2];
        for (u32 k; (k = nds_audio_take(g, snd, 1024)) != 0;) { if (ff || fsnd.on) fast_sound_add(snd, k); else ring_push(snd, k); if (k < 1024) break; }
        if (!g->skip) {
            if (ff || fsnd.on) fast_sound_out();
            if (!ff) fsnd.on = 0;
            if (!ff) show();
        }
        if (n % 120 == 0) save_flush(g);        /* does nothing unless the game wrote to its chip */
        s64 t1 = now_ns();
        busy += t1 - t0; frames++;
        if (ff) fwd_measure(!g->skip, t1 - t0);
        if (t1 - t0 > worst) worst = t1 - t0;
        if (t1 - t0 > FRAME_NS) late++;
        hint_work(&machine_hint, ff ? FRAME_NS / (speed ? speed / 100 : 8) : FRAME_NS, t1 - t0, 0);
        was_fast = ff;
        if (t1 - mark > 500000000LL) {
            atomic_store(&fps10, (int)(frames * 10000000000LL / (t1 - mark)));
            atomic_store(&load10, (int)(busy * 1000 / (frames * FRAME_NS)));
            { static u64 was, half; const u64 all = g->arm9.interp_insns + g->arm7.interp_insns, now = all > was ? all - was : 0; atomic_store(&interp_ps, (int)(now + half > 1000000000 ? 1000000000 : now + half)); half = now; was = all; }
            place(ff ? 100 : atomic_load(&load10) / 10);
            if (t1 - logged > 10000000000LL) {      /* what a slow game's log needs */
                if (hi) {
                    int f3, pct;
                    hires_info(atomic_load(&hires), &f3, &pct);
                    fprintf(stderr, "picture: %s%d of %d, chip %d (%.1f ms), smooth %d, soften %d: %.1f pictures a second, %.1f ms each; the game's 3D %d a second, %d%% followed\n", want_remaster() ? "remastered, " : "", atomic_load(&now_scale), want_remaster() ? steps[detail()][steps[detail()][0]] : atomic_load(&opt_scale), atomic_load(&gpu_on), atomic_load(&gpu_us) / 1000.0, atomic_load(&opt_smooth),
                            atomic_load(&opt_soften), atomic_load(&pic_fps10) / 10.0, atomic_load(&pic_ms10) / 10.0, f3, pct);
                }
                fprintf(stderr, "frame %u: %.1f fps, %.0f%% of a frame, worst %.1f ms, %lld late, interpreted %llu + %llu\n", n, atomic_load(&fps10) / 10.0, atomic_load(&load10) / 10.0,
                        (double)worst * 1e-6, (long long)late, (unsigned long long)g->arm9.interp_insns, (unsigned long long)g->arm7.interp_insns);
                char lag[80];
                delays(lag, sizeof lag);
                if (lag[0]) fprintf(stderr, "%s\n", lag);
                logged = t1; worst = 0; late = 0;
            }
            mark = t1; busy = 0; frames = 0;
        }
        if (g->arm9.stop && g->arm7.stop) break;
        if (g->skip) continue;              /* the frames of one picture run in one go */
        next += FRAME_NS;
        if (!ff) next += pace(); else atomic_store(&pace_ppm, 0);
        if (now_ns() > next + 3 * FRAME_NS) next = now_ns();        /* far behind: don't rush to catch up */
        else sleep_until(next);
        if (ff) show();                     /* at even times, however long its frames took */
    }
    audio_close();
    rewind_free(back);
    nds_shutdown(g);
    return 0;
}

/* ---- dev.recompds.Native ---- */
#define FN(ret, name) JNIEXPORT ret JNICALL Java_dev_recompds_Native_##name
static void copy(JNIEnv *e, jstring s, char *out, size_t n) {
    out[0] = 0;
    const char *c = s ? (*e)->GetStringUTFChars(e, s, 0) : 0;
    if (c) { snprintf(out, n, "%s", c); (*e)->ReleaseStringUTFChars(e, s, c); }
}

/* Compiles a ROM. A line about the result, or "!" and what went wrong. */
FN(jstring, build)(JNIEnv *e, jclass k, jstring jrom, jstring jpack, jstring jlearned) {
    char rom[512], out[512], lrn[512], msg[300], err[200];
    copy(e, jrom, rom, sizeof rom); copy(e, jpack, out, sizeof out); copy(e, jlearned, lrn, sizeof lrn);
    u32 n = 0;
    u8 *d = map_file(rom, &n);
    if (!d) return (*e)->NewStringUTF(e, "!the ROM cannot be opened");
    PackStats st;
    s64 t = now_ns();
    if (pack_build(d, n, out, lrn, &st, err, sizeof err)) snprintf(msg, sizeof msg, "!%s", err);
    else snprintf(msg, sizeof msg, "%u instructions compiled in %.1f s", st.native + st.stepped, (double)(now_ns() - t) * 1e-9);
    munmap(d, mapped(n));
    LOG("%s: %s", rom, msg);
    return (*e)->NewStringUTF(e, msg);
}

/* The DS's owner, for the next start: colour, language, month and day of birth. */
static struct { int set, nl, ml, v[4]; u16 name[10], msg[26]; } owner;
FN(void, owner)(JNIEnv *e, jclass k, jstring name, jstring message, jint colour, jint language, jint month, jint day) {
    owner.nl = (*e)->GetStringLength(e, name); if (owner.nl > 10) owner.nl = 10;
    owner.ml = (*e)->GetStringLength(e, message); if (owner.ml > 26) owner.ml = 26;
    (*e)->GetStringRegion(e, name, 0, owner.nl, (jchar *)owner.name);
    (*e)->GetStringRegion(e, message, 0, owner.ml, (jchar *)owner.msg);
    owner.v[0] = colour; owner.v[1] = language; owner.v[2] = month; owner.v[3] = day; owner.set = 1;
}

/* Starts the game; null, or what went wrong. saveType may be empty. */
FN(jstring, start)(JNIEnv *e, jclass k, jstring jrom, jstring jpack, jstring jsave, jstring jtype, jstring jlearned, jstring jlog, jstring jabout) {
    char rom[512], path[512], save[512], type[32], log[512], err[200];
    if (g) return (*e)->NewStringUTF(e, "a game is already running");
    copy(e, jrom, rom, sizeof rom); copy(e, jpack, path, sizeof path); copy(e, jsave, save, sizeof save); copy(e, jtype, type, sizeof type);
    copy(e, jlearned, learned_path, sizeof learned_path); copy(e, jlog, log, sizeof log);
    if (log[0] && freopen(log, "w", stderr)) setvbuf(stderr, 0, _IOLBF, 0);
    char about[300];
    copy(e, jabout, about, sizeof about);
    fprintf(stderr, "%s\n", about);
    held_read(); heat_watch();
    u32 n = 0;
    u8 *d = map_file(rom, &n);
    if (!d) return (*e)->NewStringUTF(e, "the ROM cannot be opened");
    if (pack_load(&pack, path, d, n, err, sizeof err)) { munmap(d, mapped(n)); return (*e)->NewStringUTF(e, err); }
    g = nds_create(d, n);
    nds_option(g, "--save", save);
    if (type[0]) nds_option(g, "--save-type", type);
    pack_attach(&pack, &g->arm9, &g->arm7);
    g->arm9.log_miss = g->arm7.log_miss = learn;
    crash_watch();
    if (owner.set) firmware_owner(g, owner.name, owner.nl, owner.msg, owner.ml, owner.v[0], owner.v[1], owner.v[2], owner.v[3]);
    rtc_sync(g, clock_shift);
    nds_direct_boot(g, pack.arm9, pack.arm9_len);
    boot = malloc(state_size(g));
    boot_len = boot ? state_write(g, boot) : 0;
    wake_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    atomic_store(&running, 1);
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 4 << 20);
    int bad = pthread_create(&machine_th, &at, machine, 0) || pthread_create(&present_th, 0, present, 0);
    pthread_attr_destroy(&at);
    return bad ? (*e)->NewStringUTF(e, "no thread for the game") : 0;
}

/* screen 0 is the top one, 1 the bottom; surface may be null; hz: the fastest refresh its display has */
FN(void, setSurface)(JNIEnv *e, jclass k, jint i, jobject surface, jint hz) {
    ANativeWindow *w = surface ? ANativeWindow_fromSurface(e, surface) : 0;
    i &= 1;
    pthread_mutex_lock(&win_mu);            /* waits for a frame being drawn: the old surface may go after this returns */
    if (win[i].d) direct_close(win[i].d);
    if (win[i].w) ANativeWindow_release(win[i].w);
    win[i].d = w && atomic_load(&opt_direct) ? direct_open(w, i) : 0;
    win[i].w = w; win[i].size = 0; win[i].vw = w ? ANativeWindow_getWidth(w) : 0; win[i].vh = w ? ANativeWindow_getHeight(w) : 0; win[i].rate = 0; win[i].hz = hz < 60 ? 60 : hz; win[i].dirty = 1; win[i].posted = 0;
    pthread_mutex_unlock(&win_mu);
    pthread_mutex_lock(&frame_mu); frame_no++; pthread_cond_signal(&frame_cv); pthread_mutex_unlock(&frame_mu);
}
static void have_hires(void) {
    if (atomic_load(&hires)) return;
    long n = sysconf(_SC_NPROCESSORS_CONF);
    Hires *h = hires_create(n >= 8 ? 5 : n >= 6 ? 4 : n > 2 ? 2 : 1);
    if (!h) fprintf(stderr, "picture: no memory for it\n");
    atomic_store(&hires, h);
}
/* An effect over the finished pictures (EF_* in hires_gl.h), how much of it in percent, and on which screens; the source of the player's own, or null. */
FN(void, effect)(JNIEnv *e, jclass k, jint which, jint strength, jint where, jstring own) {
    const char *c = own ? (*e)->GetStringUTFChars(e, own, 0) : 0;
    pthread_mutex_lock(&frame_mu);
    if ((c != 0) != (own_effect != 0) || (c && strcmp(c, own_effect))) { free(own_effect); own_effect = c ? strdup(c) : 0; atomic_store(&own_new, 1); }
    pthread_mutex_unlock(&frame_mu);
    if (c) (*e)->ReleaseStringUTFChars(e, own, c);
    if (which) have_hires();
    atomic_store(&opt_effect, which); atomic_store(&opt_strength, strength); atomic_store(&opt_where, where); atomic_store(&repaint, 1);
    pthread_mutex_lock(&frame_mu); frame_no++; pthread_cond_signal(&frame_cv); pthread_mutex_unlock(&frame_mu);
}
/* The picture: the 3D layer's size (1 to 8 times), pictures a second (0: the game's own), softened 2D. */
FN(void, picture)(JNIEnv *e, jclass k, jint scale, jint smooth, jboolean soften, jint filter, jboolean colours, jboolean adapt, jboolean gpu, jint textures) {
    if (scale > 1 || smooth || soften) have_hires();
    atomic_store(&opt_textures, textures);
    atomic_store(&opt_scale, scale < 1 ? 1 : scale > HIRES_MAX ? HIRES_MAX : scale);
    atomic_store(&opt_smooth, smooth); atomic_store(&opt_soften, soften);
    atomic_store(&opt_filter, filter); atomic_store(&opt_colours, colours); atomic_store(&opt_adapt, adapt); atomic_store(&opt_gpu, gpu); atomic_store(&repaint, 1);
    pthread_mutex_lock(&frame_mu); frame_no++; pthread_cond_signal(&frame_cv); pthread_mutex_unlock(&frame_mu);
}
/* The remastered picture: detail 1 to 4 (0.7, 1, 1.5, 2 times the display's resolution); textures 0 original, 1 smooth, 2 painted; what: 1 contact shading,
 * 2 shadows, 4 rounder models, 8 a wider view, 16 rounded text and sprites, 32 a HUD at the edges of the wider view, 64 times 0 to 2 the Load range. The game's code brings its profile; dark (percent, below 0: the profile's) and sun ("right,up,towards", or empty) change it. */
FN(void, remaster)(JNIEnv *e, jclass k, jboolean on, jint detail, jint textures, jint what, jint dark, jstring jsun, jstring jcode) {
    char code[8], sun[64]; float v[3];
    copy(e, jcode, code, sizeof code); copy(e, jsun, sun, sizeof sun);
    HdSettings s = {.scale = detail < 1 ? 1 : detail > 4 ? 4 : detail, .textures = textures < 0 || textures > 2 ? 2 : textures, .shading = what & 1, .shadows = what >> 1 & 1, .round = what >> 2 & 1, .wide = what >> 3 & 1, .smooth2d = what >> 4 & 1, .hud = what >> 5 & 1, .range = (what >> 6 & 3) > 2 ? 2 : what >> 6 & 3};
    hd_profile(code, &s);
    if (dark >= 0) s.strength = (float)(dark > 100 ? 100 : dark) / 100.0f;
    if (sscanf(sun, "%f,%f,%f", &v[0], &v[1], &v[2]) == 3 && v[0] * v[0] + v[1] * v[1] + v[2] * v[2] > 1e-4f && fabsf(v[0]) + fabsf(v[1]) + fabsf(v[2]) < 1e4f) memcpy(s.sun, v, sizeof v);
    if (on) have_hires();
    pthread_mutex_lock(&frame_mu); opt_hd = s; pthread_mutex_unlock(&frame_mu);
    atomic_store(&opt_remaster, on); atomic_store(&repaint, 1);
    pthread_mutex_lock(&frame_mu); frame_no++; pthread_cond_signal(&frame_cv); pthread_mutex_unlock(&frame_mu);
}
/* The folder the remastered textures are kept in; before start. */
FN(void, textureDir)(JNIEnv *e, jclass k, jstring jdir) { char dir[480]; copy(e, jdir, dir, sizeof dir); hd_set_dir(dir); }
/* The screens' spaces may be wider than 4:3: their pictures go in the middle, and 3D may go on at the sides. */
FN(void, wide)(JNIEnv *e, jclass k, jboolean on) { atomic_store(&opt_fit, on); if (on) have_hires(); }
FN(void, keys)(JNIEnv *e, jclass k, jint mask) {
    u32 was = atomic_exchange(&in_keys, (u32)mask);
    atomic_fetch_or(&in_press, (u32)mask & ~was & 0xFFF);
}
/* For screens from the next setSurface on: pictures straight to the display (direct.h). */
FN(void, direct)(JNIEnv *e, jclass k, jboolean on) { atomic_store(&opt_direct, on); }
FN(void, touch)(JNIEnv *e, jclass k, jboolean down, jint x, jint y) {
    Hires *hi = atomic_load(&hires);
    float across = hi && atomic_load(&opt_fit) ? hires_across(hi, 1) : 1;      /* where the picture is stretched over the display, so are its places */
    if (across > 1) x = (jint)floorf(((float)x - 127.5f) / across + 128);
    y = y < 0 ? 0 : y > 191 ? 191 : y;
    if (hi && atomic_load(&opt_fit) && want_remaster()) { int at[2] = {x, y}; hires_touch(hi, down, &at[0], &at[1]); x = at[0]; y = at[1]; }      /* pieces of the HUD are shown elsewhere than the game has them */
    x = x < 0 ? 0 : x > 255 ? 255 : x;
    u32 now = (down ? 1u << 31 : 0) | (u32)x << 8 | (u32)y, was = atomic_exchange(&in_touch, now);
    if (down && !(was >> 31)) atomic_store(&in_tap, now);
}
FN(void, fastForward)(JNIEnv *e, jclass k, jboolean on) { atomic_store(&fast, on); }
FN(void, mute)(JNIEnv *e, jclass k, jboolean on) { atomic_store(&volume_off, on); }
/* Fast forward's speed in percent (0: no limit) and whether it is silent; volume in percent; how much sound waits, in
 * ms; how far back one can go, in seconds (0: not at all); how far the game's clock is ahead of the device's, in seconds. */
FN(void, play)(JNIEnv *e, jclass k, jint speed, jboolean silent, jint percent, jint ms, jint back, jint shift) {
    atomic_store(&ff_speed, speed < 0 ? 0 : speed); atomic_store(&ff_mute, silent);
    atomic_store(&volume, (percent < 0 ? 0 : percent > 100 ? 100 : percent) * 256 / 100);
    atomic_store(&delay, (ms < 20 ? 20 : ms > 200 ? 200 : ms) * 32768 / 1000);
    atomic_store(&rewind_secs, back < 0 ? 0 : back > 600 ? 600 : back);
    clock_shift = shift;
}
FN(void, rewind)(JNIEnv *e, jclass k, jboolean on) { atomic_store(&rewinding, on); }

/* ---- with the machine standing still ----
 * All called from the app's main thread, as is pause. */
static int hold(void) {
    int was = atomic_exchange(&paused, 1);
    if (!was) for (int i = 0; i < 200 && atomic_load(&parked); i++) usleep(1000);        /* still leaving the last pause */
    for (int i = 0; i < 400 && atomic_load(&running) && !atomic_load(&parked); i++) usleep(5000);
    return was;
}
static void let_go(int was) { atomic_store(&paused, was); }
static int still(void) { return g && atomic_load(&running) && atomic_load(&parked); }

static const char *state_store(const char *path) {
    char tmp[540];
    u32 n = state_size(g); uLongf zn = compressBound(n);
    u8 *raw = malloc(n), *z = malloc(zn + 8);
    const char *bad = "there is not enough memory";
    if (raw && z) {
        state_write(g, raw);
        memcpy(z, "TWS1", 4); memcpy(z + 4, &n, 4);
        snprintf(tmp, sizeof tmp, "%s.tmp", path);
        FILE *f = compress2(z + 8, &zn, raw, n, 1) == Z_OK ? fopen(tmp, "wb") : 0;
        int ok = f && fwrite(z, 1, zn + 8, f) == zn + 8;
        if (f && fclose(f)) ok = 0;
        if (ok && !rename(tmp, path)) bad = 0;
        else { remove(tmp); bad = "the file cannot be written"; }
    }
    free(raw); free(z);
    return bad;
}
static const char *state_fetch(const char *path) {
    u32 len = 0, n;
    u8 *f = map_file(path, &len), *raw = 0;
    if (!f) return "there is nothing saved here";
    const char *bad = "the file is damaged";
    if (len > 8 && !memcmp(f, "TWS1", 4)) {
        memcpy(&n, f + 4, 4);
        uLongf got = n;
        if (n < 64u << 20 && (raw = malloc(n)) && uncompress(raw, &got, f + 8, len - 8) == Z_OK && got == n) {
            int r = state_read(g, raw, n, 0);
            bad = !r ? 0 : r == -2 ? "it belongs to another game" : "it was made by another version of RecompDS";
        }
    }
    free(raw);
    munmap(f, mapped(len));
    return bad;
}
/* what: 0 writes a save state, 1 goes back to one, 2 starts the game again (its save stays), 3 sets the game's clock
 * by the device's. Null, or what went wrong. */
FN(jstring, state)(JNIEnv *e, jclass k, jint what, jstring jpath) {
    char path[512];
    copy(e, jpath, path, sizeof path);
    int was = hold();
    const char *bad = "the game is not running";
    if (still()) bad = what == 0 ? state_store(path) : what == 1 ? state_fetch(path) : what == 2 ? (boot && !state_read(g, boot, boot_len, 1) ? 0 : "there was no memory for it") : 0;
    if (still() && !bad && what >= 2) rtc_sync(g, clock_shift);
    if (still()) save_flush(g);
    let_go(was);
    return bad ? (*e)->NewStringUTF(e, bad) : 0;
}
/* The codes that are on from now, one text each; how many could not be read. */
FN(jint, cheats)(JNIEnv *e, jclass k, jobjectArray codes) {
    int was = hold(), bad = 0, n = (*e)->GetArrayLength(e, codes);
    if (!g || still()) {
        cheat_clear(&cheats);
        for (int i = 0; i < n; i++) {
            jstring s = (*e)->GetObjectArrayElement(e, codes, i);
            const char *c = (*e)->GetStringUTFChars(e, s, 0);
            if (c) { bad += cheat_add(&cheats, c) < 0; (*e)->ReleaseStringUTFChars(e, s, c); }
            (*e)->DeleteLocalRef(e, s);
        }
    }
    let_go(was);
    return bad;
}
/* Both screens as the DS has them, the top one first: 256 by 384 pixels, ARGB. */
FN(void, shot)(JNIEnv *e, jclass k, jintArray out) {
    pthread_mutex_lock(&frame_mu);
    if ((*e)->GetArrayLength(e, out) >= 2 * SCREEN_W * SCREEN_H) (*e)->SetIntArrayRegion(e, out, 0, 2 * SCREEN_W * SCREEN_H, (const jint *)whole);
    pthread_mutex_unlock(&frame_mu);
}
/* Pausing waits until the machine stands still and the save is on disk (at most a second). */
FN(void, pause)(JNIEnv *e, jclass k, jboolean on) { if (on) hold(); else let_go(0); }
FN(void, stop)(JNIEnv *e, jclass k) {
    if (!atomic_exchange(&running, 0)) return;
    pthread_mutex_lock(&frame_mu); pthread_cond_signal(&frame_cv); pthread_mutex_unlock(&frame_mu);
    pthread_join(machine_th, 0);
    pthread_join(present_th, 0);
    hd_stop();
}
/* widescreen is on, and a display shows no more than the DS did: why, so that a picture of it says so */
static void sides_told(char *out, size_t size) {
    static const char *const name[2] = {"top", "bottom"};
    size_t n = 0; int w[2], h[2];
    if (pthread_mutex_trylock(&win_mu)) return;
    for (int i = 0; i < 2; i++) space(i, &w[i], &h[i]);
    pthread_mutex_unlock(&win_mu);
    pthread_mutex_lock(&frame_mu); const int on = opt_hd.wide; pthread_mutex_unlock(&frame_mu);
    for (int i = 0; i < 2 && n < size; i++) {
        char why[90];
        if (!w[i] || (on && w[i] * 3 <= h[i] * 4 + 12)) continue;           /* a display of the DS's own shape has none */
        if (!on) snprintf(why, sizeof why, "not asked for"); else if (!hires_sides(i, why, sizeof why)) continue;
        n += (size_t)snprintf(out + n, size - n, "%s%s plain (%s)", n ? "; " : "\nsides: ", name[i], why);
    }
    if (!n && w[0] * 3 <= h[0] * 4 + 12 && w[1] * 3 <= h[1] * 4 + 12) snprintf(out, size, "\nsides: none, the screens' spaces are %dx%d and %dx%d", w[0], h[0], w[1], h[1]);
}
/* frames per second, percent of the frame time used, instructions interpreted in the last second; or "!" when the game crashed */
FN(jstring, stats)(JNIEnv *e, jclass k) {
    char m[1000];
    if (!g) return 0;
    if (g->arm9.stop || g->arm7.stop) snprintf(m, sizeof m, "!the game stopped at %08x (ARM%d)", g->arm9.stop ? g->arm9.r[15] : g->arm7.r[15], g->arm9.stop ? 9 : 7);
    else {
        int n = snprintf(m, sizeof m, "%.1f fps, %.0f%% of a frame, %d a second interpreted", atomic_load(&fps10) / 10.0, atomic_load(&load10) / 10.0, atomic_load(&interp_ps));
        if (atomic_load(&hires_on)) {
            int f3, pct;
            hires_info(atomic_load(&hires), &f3, &pct);
            char by[40] = "CPU";
            if (atomic_load(&gpu_on) > 0) snprintf(by, sizeof by, "GPU %.1f ms", atomic_load(&gpu_us) / 1000.0);
            else if (atomic_load(&opt_gpu)) snprintf(by, sizeof by, "%s", atomic_load(&gpu_on) < 0 ? "CPU, the GPU can't" : "2D");
            char what[110];
            static const char *const names[5] = {"", "low", "normal", "high", "highest"};
            if (want_remaster()) snprintf(what, sizeof what, "remaster, %s detail, %u textures", names[detail()], hd_textures());
            else snprintf(what, sizeof what, "picture %dx%s", atomic_load(&now_scale), atomic_load(&opt_remaster) ? " (the GPU can't remaster)" : "");
            char of[40] = "";
            if (atomic_load(&opt_smooth)) snprintf(of, sizeof of, atomic_load(&even_hz) < atomic_load(&opt_smooth) ? " (held at %d, %d is too much)" : " of %d", atomic_load(&even_hz), atomic_load(&opt_smooth));
            n += snprintf(m + n, sizeof m - (size_t)n, "\n%s (%s), %.0f fps%s, %.1f ms each; the game draws 3D at %d fps", what, by, atomic_load(&pic_fps10) / 10.0, of, atomic_load(&pic_ms10) / 10.0, f3);
            if (want_remaster()) size_told(m + n, sizeof m - (size_t)n);
            n = (int)strlen(m);
            if (want_remaster() && atomic_load(&opt_fit)) sides_told(m + n, sizeof m - (size_t)n);
        }
    }
    if (m[0] != '!') {
        char fault[200];
        pthread_mutex_lock(&frame_mu); memcpy(fault, effect_fault, sizeof fault); pthread_mutex_unlock(&frame_mu);
        for (char *c = fault; *c; c++) if (*c == '\n') { *c = 0; break; }
        if (fault[0]) { size_t n = strlen(m); snprintf(m + n, sizeof m - n, "\nshader: %s", fault); }
        char late[80] = "";
        delays(late, sizeof late);
        size_t n = strlen(m);
        if (late[0]) snprintf(m + n, sizeof m - n, "\n%s", late);
    }
    return (*e)->NewStringUTF(e, m);
}
