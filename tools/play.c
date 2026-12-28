/* Plays a game without a screen from a script, and draws the remastered picture of it: for finding what is wrong with one, and how long it takes.
 *   play game.nds game.twp < script
 *   run N | keys abxylrseUDWE or - | press KEYS [frames] | touch X Y | finger X Y (as the app does it: X may lie beside the DS's screen, and pieces of the HUD are hit where they are seen) | up | tap X Y | mash N | store FILE | load FILE
 *   ds FILE            both screens as the DS has them, PNG; under a remastered picture only with `set whole 1` before the last frame
 *   hd FILE [screen]   the remastered one of the screen with the 3D
 *   set NAME VALUE     range (-1 to 2) w h scale percent tex shading shadows round wide hud soft smooth remaster size phase (microseconds from a frame to its picture)
 *   clock TIME         the machine's clock: YYYY-MM-DDTHH:MM:SS
 *   moves N, regs N E  N frames: how the 2D layers, windows and sprites are placed in each, of both engines or in full of engine E
 *   seq N PREFIX K [screen]  N frames, every K-th picture kept as PREFIX000.png...; K 0: none
 *   flick N PREFIX     N frames: where a picture's pixels change and change back at once though the DS's do not; the worst three kept as PREFIX_k_0..2.png,
 *                      with what the sun does
 *   audit N PREFIX     N frames with the keys as they are: what looks wrong in either screen, by six measures; the worst of each kept as PREFIX_NAMEk.png (the
 *                      picture before it, this one, the DS's own) with PREFIX_NAMEk.state, from up to 80 frames before it
 *   steady N PREFIX    N frames with the keys as they are: areas that change and change back once the camera's movement is taken away, light and bodies
 *                      apart; the eight worst places, five pictures each, as PREFIX_k.png (PREFIX -: none); and what changes at once and stays, PREFIX_oncek.png. For a walk, best with `set smooth 60`
 *   edges N PREFIX [P] N frames: 3D shapes that come or go at once anywhere in the picture, far away too, and shadows that come late, with P pixels of 640 x 360 or
 *                      more (60); the worst three of each kept as PREFIX_born0.png... (tools/edges.h)
 *   gaps N PREFIX [P]  the same for a camera that turns: what one picture lacks though the next (or the one before) has it and it would have been seen (tools/gaps.h)
 *   places             what all the `edges` before found, by its place: pictures | come: left right upper-corners lower-corners top inside | gone | shade | sprites: come left right, gone left right
 *   look FILE          both screens in one picture
 *   hud                the pieces of the upper screen that may be a HUD, and where each goes
 *   hudlog N           N frames: when one of them changes its place
 *   seen N FILE        N frames: how many shapes each new 3D list has, and how many of them the display shows
 *   views              the viewports of the last scene
 *   runs               what the last scene is made of
 *   time N             N frames: how long the machine, the notes, the scene and the drawing take
 *   even N             N frames: this thread's own processor time for each, the worst ones and what they had to make
 *   map E N FILE       all of the map of engine E's text layer N, what lies outside the screen too, and a frame where the screen is
 *   sides N            N frames: each time the sides turn plain or open, why (hd_side_why), and maps found to be old there (HdSide.alone)
 *   go KEYS N PREFIX K [T]  N frames with these keys (- none): each time the sides turn plain or open, and where they change at once though the middle does not (T: percent
 *                      of a side, 12), with the picture before and after as PREFIX_eFRAME.png; both screens every K pictures as PREFIX000.png... (0: none)
 *   minds N            N frames: each time the sides turn plain or open, or the HUD or a piece of it goes to another place, with the frame counted from here; cuts are marked
 *   keep N E FILE      N frames, every E-th picture of both screens into a file; `like N E FILE`: how much of each is otherwise now, in percent of the middle and of the sides
 *   flats              the 3D shapes that are drawn without a view: a tint, a wipe, a HUD
 *   layers2            what the sides know of each 2D layer
 *   chip N [1]         N frames: what a picture asks of the graphics chip, with the stand-in for one (tools/nullgl.c); 1: each pass as well
 *   warm               the chip is made ready now, as the app does it, not with the first picture
 * What it writes holds the game's art: not for passing on. */
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "../runtime/nds.h"
#include "../runtime/hires_gl.h"
#include "../runtime/hd_png.h"
#include "../runtime/hd_int.h"
#include "../runtime/hd_hud.h"
#include "../runtime/state.h"
#include "../aot/aot.h"
static u8 *slurp(const char *p, u32 *n) { FILE *f = fopen(p, "rb"); if (!f) return 0; fseek(f, 0, SEEK_END); *n = (u32)ftell(f); rewind(f); u8 *b = calloc(1, *n + 4096); if (fread(b, 1, *n, f) != *n) exit(1); fclose(f); return b; }
extern const Geo *hires_last_geo(Hires *); extern u32 hires_last_list(Hires *);
static u16 keys_of(const char *t) { static const char k[] = "abesEWUDrlxy"; u16 v = 0; for (; *t; t++) { const char *p = strchr(k, *t); if (p) v |= (u16)(1 << (p - k)); } return v; }
extern u32 mesh_flips; extern int hires_whole;
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec * 1e-6; }
static double cpu_ms(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec * 1e3 + t.tv_nsec * 1e-6; }
static int less(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }
#define FR 16715114LL
static Nds *s; static Hires *h; static s64 due = 1000000000;
static HiresOptions o = {.scale = 1, .gpu = 1, .remaster = 1, .view = {{960, 540}, {620, 540}}};
static HiresImage im[2]; static int which = -1;
static u32 px[4096 * 2160];
static void step(void) { due += FR; hires_time(h, due); hires_remaster(s, o.remaster); nds_run_to(s, 192); s16 b[2048]; while (nds_audio_take(s, b, 1024) == 1024) {} }
static int phase;               /* how long after a frame its picture is made, in microseconds */
static void draw(s64 at) { hires_draw(h, at + phase * 1000LL, &o, im); if (im[0].gpu != im[1].gpu) which = im[1].gpu > im[0].gpu; }
static void ds(const char *f) { static u32 q[2 * SCREEN_W * SCREEN_H]; for (int i = 0; i < 2 * SCREEN_W * SCREEN_H; i++) { u32 c = s->fb[i / (SCREEN_W * SCREEN_H)][i % (SCREEN_W * SCREEN_H)]; q[i] = 0xFF000000u | (c & 0xFF00) | (c & 255) << 16 | (c >> 16 & 255); } png_write(f, q, SCREEN_W, SCREEN_H * 2); }
static int side(void) { return s->powcnt1 >> 15 & 1 ? 0 : 1; }
static int paint(int k) { HiresPaint p = {.screen = k, .remastered = im[k].gpu == 2, .px = im[k].px, .scale = im[k].scale, .size = im[k].scale, .fit = 1, .strength = 1, .w = o.view[k][0], .h = o.view[k][1], .out = px, .stride = o.view[k][0]}; return hires_paint(h, &p); }
static void hd(const char *f, int k) { if (k < 0) k = side(); if (paint(k)) png_write(f, px, (u32)o.view[k][0], (u32)o.view[k][1]); else printf("no picture\n"); }
static int apart(u32 a, u32 b) { int d = 0; for (int c = 0; c < 24; c += 8) { int q = abs((int)(a >> c & 255) - (int)(b >> c & 255)); if (q > d) d = q; } return d; }
/* pixels that go and come back; `mask` marks them (a picture of the DS's size) */
static void blinks(const u32 *a, const u32 *b, const u32 *c, int w, int hh, int t, u8 *mask, int mw, int mh) {
    static u16 many[SCREEN_W * SCREEN_H]; memset(many, 0, sizeof many);        /* only where most of a DS pixel does: finer lines than that shimmer in any picture */
    for (int y = 0; y < hh; y++) for (int x = 0; x < w; x++) { int i = y * w + x; if (apart(a[i], b[i]) > t && apart(b[i], c[i]) > t && apart(a[i], c[i]) < t / 3) many[y * mh / hh * mw + x * mw / w]++; }
    for (int i = 0; i < mw * mh; i++) mask[i] = many[i] * 5 > (w * hh) / (mw * mh) * 3;
}
/* play on for a while, and tell what the sides do: `go` */
static void go(int frames, const char *prefix, int every, int least) {
    static u32 *was[2]; int have[2] = {0, 0}, kept = 0; static float to[2] = {-1, -1};
    for (int k = 0; k < 2; k++) if (!was[k]) was[k] = malloc(sizeof px / 4);
    for (int i = 0; i < frames; i++) {
        step(); draw(due);
        for (int k = 0; k < 2; k++) {
            const int w = o.view[k][0], hh = o.view[k][1], cw = hh * 4 / 3, x0 = (w - cw) / 2, edge = w / 64; int side[2] = {0, 0}, near_[2] = {0, 0}, mid = 0;
            if (hd_side_to[k] != to[k] && (to[k] < 0 || hd_side_to[k] == 0 || hd_side_to[k] == 1)) printf("  @%u %s %s why %d\n", s->frame, k ? "lower" : "upper", hd_side_to[k] == 1 ? "PLAIN" : hd_side_to[k] == 0 ? "open" : "between", hd_side_why[k]);
            to[k] = hd_side_to[k];
            if (!paint(k) || x0 < 8) { have[k] = 0; continue; }
            if (have[k]) for (int y = 0; y < hh; y++) for (int x = 0; x < w; x++) if (apart(was[k][y * w + x], px[y * w + x]) > 48) {
                if (x < x0 - edge) side[0]++; else if (x >= x0 + cw + edge) side[1]++; else if (x > x0 + edge && x < x0 + cw - edge) { mid++; near_[0] += x < x0 + edge + x0; near_[1] += x >= x0 + cw - edge - x0; }
            }
            const int all = (x0 - edge) * hh;
            for (int e = 0; e < 2 && have[k]; e++) if (side[e] * 100 > all * least && near_[e] * 3 < side[e]) {
                printf("  @%u %s: side %d changes by %d%%, the middle beside it %d%%, all of it %d%%\n", s->frame, k ? "lower" : "upper", e, side[e] * 100 / all, near_[e] * 100 / (x0 * hh), mid * 100 / ((cw - 2 * edge) * hh));
                if (kept++ < 12) { static u32 two[1024 * 2048]; char f[600]; snprintf(f, sizeof f, "%s_e%u%c.png", prefix, s->frame, k ? 'l' : 'u'); if (w <= 1024 && hh <= 1024) { memcpy(two, was[k], (size_t)(w * hh) * 4); memcpy(two + w * hh, px, (size_t)(w * hh) * 4); png_write(f, two, (u32)w, (u32)hh * 2); } }
                break;
            }
            memcpy(was[k], px, (size_t)(w * hh) * 4); have[k] = 1;
        }
        if (every && i % every == 0) { static u32 two[2 * 1024 * 1024]; const int w = o.view[0][0], w1 = o.view[1][0], hh = o.view[0][1]; char f[600];
            for (int k = 0; k < 2; k++) { paint(k); for (int y = 0; y < hh && y < o.view[k][1]; y++) memcpy(two + y * (w + w1) + k * w, px + y * o.view[k][0], (size_t)o.view[k][0] * 4); }
            snprintf(f, sizeof f, "%s%03d.png", prefix, i / every); png_write(f, two, (u32)(w + w1), (u32)hh); }
    }
}
/* what changes its mind while nothing else happens: `minds` */
static void minds(int frames) {
    static HudPiece old[HUD_PIECES]; int nold = 0, home[2] = {-1, -1}, open_[2] = {-1, -1}; u32 cuts[2] = {hd_cuts[0], hd_cuts[1]}; const int lower = o.view[1][0] * 3 > o.view[1][1] * 4 + 12 && o.view[0][0] * 3 <= o.view[0][1] * 4 + 12;
    for (int i = 0; i < frames; i++) {
        step(); draw(due);
        for (int k = 0; k < 2; k++) {
            if (o.view[k][0] * 3 <= o.view[k][1] * 4 + 12 || im[k].gpu != 2) continue;
            const char c = k ? 'l' : 'u'; const int now = hd_side_to[k] >= .5f;
            if (hd_cuts[k] != cuts[k]) printf("  %d%c cut\n", i, c);
            cuts[k] = hd_cuts[k];
            if (now != open_[k]) printf("  %d%c %s why %d,%d\n", i, c, now ? "PLAIN" : "open", hd_side_why[k], hd_three_why[k]);
            if (side_home[k] != home[k]) printf("  %d%c hud %s\n", i, c, side_home[k] ? "HOME" : "out");
            open_[k] = now; home[k] = side_home[k];
        }
        int went = 0;
        for (int a = 0; a < hud_count; a++) for (int b = 0; b < nold; b++) if (hud_last[a].x == old[b].x && hud_last[a].y == old[b].y && hud_last[a].kind == old[b].kind && hud_last[a].x < 256 && hud_last[a].x + hud_last[a].w > 0) { went += hud_last[a].to != old[b].to; break; }
        if (went && !hud_scene.dark && !side_home[lower]) printf("  %d%c %d pieces go elsewhere\n", i, lower ? 'l' : 'u', went);
        nold = hud_count; if (nold) memcpy(old, hud_last, (size_t)nold * sizeof *old);
    }
}
/* the same frames twice, played on and from a state: `keep`, `like` */
static void again(int frames, int every, const char *file, int like) {
    static u32 was[1024 * 1024]; FILE *f = fopen(file, like ? "rb" : "wb"); if (!f) return;
    for (int i = 0; i < frames; i++) {
        step(); draw(due); if (i % every) continue;
        for (int k = 0; k < 2; k++) {
            const int w = o.view[k][0], hh = o.view[k][1], x0 = (w - hh * 4 / 3) / 2; int off[2] = {0, 0}, all[2] = {0, 0};
            if (im[k].gpu != 2 || !paint(k)) memset(px, 0, (size_t)(w * hh) * 4);
            if (!like) { fwrite(px, 4, (size_t)(w * hh), f); continue; }
            if (fread(was, 4, (size_t)(w * hh), f) != (size_t)(w * hh)) { fclose(f); return; }
            for (int y = 0; y < hh; y++) for (int x = 0; x < w; x++) { const int s = x < x0 || x >= w - x0; all[s]++; off[s] += apart(was[y * w + x], px[y * w + x]) > 24; }
            if (off[0] || off[1]) printf("  %d%c middle %.2f%% sides %.2f%%\n", i, k ? 'l' : 'u', off[0] * 100. / all[0], all[1] ? off[1] * 100. / all[1] : 0);
        }
    }
    fclose(f);
}
/* the remastered picture at the DS's size */
static void shrink(const u32 *a, int w, int hh, u32 *out) {
    for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < SCREEN_W; x++) {
        u32 c[3] = {0}, n = 0;
        for (int v = y * hh / SCREEN_H; v < (y + 1) * hh / SCREEN_H; v++) for (int u = x * w / SCREEN_W; u < (x + 1) * w / SCREEN_W; u++, n++) for (int i = 0; i < 3; i++) c[i] += a[v * w + u] >> (i * 8) & 255;
        out[y * SCREEN_W + x] = n ? c[0] / n | c[1] / n << 8 | c[2] / n << 16 : 0;
    }
}
/* where the remaster changes at once though nothing near that place does on the DS */
static int jumps(const u32 *a, const u32 *b, const u32 *da, const u32 *db, u32 *map) {
    static u8 near_[SCREEN_W * SCREEN_H]; memset(near_, 0, sizeof near_); int n = 0;
    for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < SCREEN_W; x++) if (apart(da[y * SCREEN_W + x], db[y * SCREEN_W + x]) > 8)
        for (int v = y - 2; v <= y + 2; v++) for (int u = x - 2; u <= x + 2; u++) if (u >= 0 && v >= 0 && u < SCREEN_W && v < SCREEN_H) near_[v * SCREEN_W + u] = 1;
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) { int j = !near_[i] && apart(a[i], b[i]) > 18; n += j; if (map) map[i] = j ? 0xFF0000FF : 0xFF000000 | (b[i] >> 1 & 0x7F7F7F); }
    return n;
}
static void flick(int frames, const char *prefix) {
    static u32 tiny[2][SCREEN_W * SCREEN_H]; int jump_all = 0, jump_bad = 0, jump_most = 0, jump_at = 0;
    enum { DW = SCREEN_W, DH = SCREEN_H };
    static u32 *big[3], small[3][DW * DH]; static struct { int score, at; u32 *p[3]; } top[3];
    static u32 *lit[3]; int shadow = 0, shadow_bad = 0, only = -1; float was = -1; int fades_n = 0;
    int w0 = 0, h0 = 0, n = 0, total = 0, bad = 0; float sun[3] = {0}, turned = 0; double fades = 0; int out = 0, frames3 = 0;
    hires_whole = 1; step(); mesh_flips = 0; memset(hd_moved, 0, sizeof hd_moved);
    for (int k = 0; k < 3; k++) { if (!big[k]) { big[k] = malloc(sizeof px / 4); lit[k] = malloc(sizeof px / 4); } top[k].score = 0; }
    for (int i = 0; i < frames; i++) {
        step(); draw(due);
        int k = side(), w = o.view[k][0], hh = o.view[k][1];
        if (only < 0) only = k; else if (k != only) continue;           /* 3D on both screens in turn: one of them is enough */
        if (im[k].gpu != 2 || !paint(k)) { n = 0; continue; }
        if (w != w0 || hh != h0) { n = 0; w0 = w; h0 = hh; }
        if (n && !memcmp(big[(n - 1) % 3], px, (size_t)(w * hh) * 4)) continue;       /* the game made no new one */
        memcpy(big[n % 3], px, (size_t)(w * hh) * 4); memcpy(small[n % 3], s->fb[k], sizeof small[0]);
        const Mesh *m = hdgl_mesh();
        frames3++; fades += m->fade; out += m->fade < .02f;
        if (was >= 0 && fabsf(m->fade - was) > .01f) fades_n++;
        was = m->fade;
        if (o.hd.shadows && m->fade > 0) {      /* the same without them: where it is darker with them, one lies */
            o.hd.shadows = 0; draw(due); paint(k); o.hd.shadows = 1;
            for (int j = 0; j < w * hh; j++) { u32 p = big[n % 3][j], q = px[j]; int d = (int)((q & 255) + (q >> 8 & 255) + (q >> 16 & 255)) - (int)((p & 255) + (p >> 8 & 255) + (p >> 16 & 255)); lit[n % 3][j] = d > 24 ? 0 : ~0u; }
            draw(due); paint(k);
        } else memset(lit[n % 3], 255, (size_t)(w * hh) * 4);
        {
            const u32 *b = big[n % 3]; int cw = hh * 4 / 3 < w ? hh * 4 / 3 : w, x0 = (w - cw) / 2; static u32 mid[1024 * 1024], map[SCREEN_W * SCREEN_H];
            for (int y = 0; y < hh; y++) memcpy(mid + y * cw, b + y * w + x0, (size_t)cw * 4);
            shrink(mid, cw, hh, tiny[n & 1]);
            if (n) {
                int j = jumps(tiny[~n & 1], tiny[n & 1], small[(n - 1) % 3], small[n % 3], 0);
                jump_all += j; jump_bad += j > 200;
                if (j > jump_most && j > 60) {
                    jump_most = j; jump_at = (int)s->frame; char f[600];
                    jumps(tiny[~n & 1], tiny[n & 1], small[(n - 1) % 3], small[n % 3], map);
                    snprintf(f, sizeof f, "%s_jump_map.png", prefix); png_write(f, map, SCREEN_W, SCREEN_H);
                    snprintf(f, sizeof f, "%s_jump_0.png", prefix); png_write(f, big[(n - 1) % 3], (u32)w, (u32)hh);
                    snprintf(f, sizeof f, "%s_jump_1.png", prefix); png_write(f, b, (u32)w, (u32)hh);
                }
            }
        }
        n++;
        if (n < 3) continue;
        static u8 mask[DW * DH], ds_mask[DW * DH];
        memset(mask, 0, sizeof mask); memset(ds_mask, 0, sizeof ds_mask);
        const u32 *a = big[(n - 3) % 3], *b = big[(n - 2) % 3], *c = big[(n - 1) % 3];
        /* the middle of a wide picture is the DS's screen */
        int cw = hh * 4 / 3 < w ? hh * 4 / 3 : w, x0 = (w - cw) / 2; static u32 cut[3][1024 * 1024];
        for (int y = 0; y < hh; y++) { memcpy(cut[0] + y * cw, a + y * w + x0, (size_t)cw * 4); memcpy(cut[1] + y * cw, b + y * w + x0, (size_t)cw * 4); memcpy(cut[2] + y * cw, c + y * w + x0, (size_t)cw * 4); }
        blinks(cut[0], cut[1], cut[2], cw, hh, 36, mask, DW, DH);
        blinks(small[(n - 3) % 3], small[(n - 2) % 3], small[(n - 1) % 3], DW, DH, 18, ds_mask, DW, DH);
        int score = 0;
        for (int y = 1; y < DH - 1; y++) for (int x = 1; x < DW - 1; x++) if (mask[y * DW + x]) { int own = 0; for (int q = -1; q < 2; q++) for (int r = -1; r < 2; r++) own |= ds_mask[(y + q) * DW + x + r]; score += !own; }
        {   /* shadows alone */
            const u32 *q[3] = {lit[(n - 3) % 3], lit[(n - 2) % 3], lit[(n - 1) % 3]};
            for (int y = 0; y < hh; y++) for (int e = 0; e < 3; e++) memcpy(cut[e] + y * cw, q[e] + y * w + x0, (size_t)cw * 4);
            static u8 sm[DW * DH]; int z = 0; blinks(cut[0], cut[1], cut[2], cw, hh, 100, sm, DW, DH); for (int i2 = 0; i2 < DW * DH; i2++) z += sm[i2];
            shadow += z; shadow_bad += z > 100;
            static int most; if (n == 3) most = 0;
            if (z > most && z > 60) { most = z; for (int e = 0; e < 3; e++) { char f[600]; snprintf(f, sizeof f, "%s_shadow_%d.png", prefix, e); png_write(f, cut[e], (u32)cw, (u32)hh); const u32 *v = big[(n - 3 + e) % 3]; static u32 c2[1024 * 1024]; for (int y = 0; y < hh; y++) memcpy(c2 + y * cw, v + y * w + x0, (size_t)cw * 4); snprintf(f, sizeof f, "%s_seen_%d.png", prefix, e); png_write(f, c2, (u32)cw, (u32)hh); } }
        }
        total += score; bad += score > 250;
        int at = -1; for (int q = 0; q < 3; q++) if (score > top[q].score && (at < 0 || top[q].score < top[at].score)) at = q;
        for (int q = 0; q < 3; q++) if (top[q].score && abs(top[q].at - (int)s->frame) < 12) at = score > top[q].score ? q : -1;
        if (at >= 0) { top[at].score = score; top[at].at = (int)s->frame; const u32 *src[3] = {a, b, c}; for (int q = 0; q < 3; q++) { if (!top[at].p[q]) top[at].p[q] = malloc(sizeof px / 4); memcpy(top[at].p[q], src[q], (size_t)(w * hh) * 4); } }
        (void)sun; (void)turned;
    }
    printf("%s: %d pictures, %.0f DS pixels blink in each, %d bad ones; sun %.2f, out in %d, changing in %d; shadows alone %d, %d bad; worst", prefix, frames3, frames3 ? (double)total / frames3 : 0, bad, frames3 ? fades / frames3 : 0, out, fades_n, frames3 ? shadow / frames3 : 0, shadow_bad);
    for (int q = 0; q < 3; q++) if (top[q].score) { printf(" %d@%d", top[q].score, top[q].at); for (int k = 0; k < 3; k++) { char f[600]; snprintf(f, sizeof f, "%s_%d_%d.png", prefix, q, k); png_write(f, top[q].p[k], (u32)w0, (u32)h0); } }
    printf("; jumps %d, %d bad, worst %d@%d", frames3 ? jump_all / frames3 : 0, jump_bad, jump_most, jump_at);
    printf("; faces to flat %u; light changed: size %u %u up %u lost %u closed %u bodies %u sun %u unsure %u\n", mesh_flips, hd_moved[0], hd_moved[1], hd_moved[2], hd_moved[3], hd_moved[4], hd_moved[5], hd_moved[6], hd_moved[7]);
}
/* ---- steady: areas that change and change back, once the camera's own movement is taken away ----
 * From the best places of blocks one picture on, the way that most of the picture goes is found; one, two and three pictures before and after are laid over this one by it. What
 * differs from both the same way, while those two agree, was here for a moment only: a shape or a shadow that jumped. A person who walks does a little of that all the time: the
 * worst pictures tell. Light: only darker or brighter, as shadows are; the rest are bodies. */
enum { ST_N = 7, ST_B = 16, ST_R = 5 };
static int solve(double *a, int n) {    /* n rows of n + 1; the answer in the last column */
    for (int i = 0; i < n; i++) {
        int k = i; for (int j = i + 1; j < n; j++) if (fabs(a[j * (n + 1) + i]) > fabs(a[k * (n + 1) + i])) k = j;
        if (fabs(a[k * (n + 1) + i]) < 1e-12) return 1;
        for (int c = 0; c <= n; c++) { const double t = a[i * (n + 1) + c]; a[i * (n + 1) + c] = a[k * (n + 1) + c]; a[k * (n + 1) + c] = t; }
        for (int j = 0; j < n; j++) if (j != i) { const double f = a[j * (n + 1) + i] / a[i * (n + 1) + i]; if (f != 0) for (int c = i; c <= n; c++) a[j * (n + 1) + c] -= f * a[i * (n + 1) + c]; }
    }
    for (int i = 0; i < n; i++) a[i * (n + 1) + n] /= a[i * (n + 1) + i];
    return 0;
}
static void apply(const double *m, double x, double y, double *u, double *v) { const double w = m[6] * x + m[7] * y + m[8]; *u = (m[0] * x + m[1] * y + m[2]) / w; *v = (m[3] * x + m[4] * y + m[5]) / w; }
static void times(const double *a, const double *b, double *o) { double r[9]; for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) r[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j]; memcpy(o, r, sizeof r); }
static int sad(const u8 *a, const u8 *b, int w, int x, int y, int u, int v) { int s = 0; for (int j = 0; j < ST_B; j++) for (int i = 0; i < ST_B; i++) s += abs(a[(y + j) * w + x + i] - b[(v + j) * w + u + i]); return s; }
/* where a place of picture a is in b, both as lightness; m is the first guess. The share of the blocks that go that way */
static double way(const u8 *a, const u8 *b, int w, int hh, double *m) {
    static double p[6000][5]; int n = 0; const double k = w / 2.0;
    /* the picture as a whole first, then block by block near that */
    int best = INT32_MAX, bx = 0, by = 0;
    for (int dy = -20; dy <= 20; dy += 2) for (int dx = -28; dx <= 28; dx += 2) { int s = 0; for (int y = 40; y < hh - 40; y += 9) for (int x = 40; x < w - 40; x += 7) s += abs(a[y * w + x] - b[(y + dy) * w + x + dx]); s += (abs(dx) + abs(dy)) * 8; if (s < best) { best = s; bx = dx; by = dy; } }
    for (int y = 2; y + ST_B + 2 < hh; y += ST_B) for (int x = 2; x + ST_B + 2 < w && n < 6000; x += ST_B) {
        int lo = 255, hi = 0; for (int j = 0; j < ST_B; j += 2) for (int i = 0; i < ST_B; i += 2) { const int q = a[(y + j) * w + x + i]; if (q < lo) lo = q; if (q > hi) hi = q; }
        if (hi - lo < 12) continue;
        int s[2 * ST_R + 3][2 * ST_R + 3], at = INT32_MAX, u = 0, v = 0;
        for (int j = 0; j < 2 * ST_R + 3; j++) for (int i = 0; i < 2 * ST_R + 3; i++) { const int X = x + bx + i - ST_R - 1, Y = y + by + j - ST_R - 1; s[j][i] = X < 0 || Y < 0 || X + ST_B > w || Y + ST_B > hh ? INT32_MAX / 4 : sad(a, b, w, x, y, X, Y); if (s[j][i] < at) { at = s[j][i]; u = i; v = j; } }
        if (!u || !v || u == 2 * ST_R + 2 || v == 2 * ST_R + 2 || at > ST_B * ST_B * 14) continue;
        const double cx = s[v][u - 1] + s[v][u + 1] - 2.0 * at, cy = s[v - 1][u] + s[v + 1][u] - 2.0 * at; if (cx < 1 || cy < 1) continue;
        p[n][0] = (x + ST_B / 2 - k) / k; p[n][1] = (y + ST_B / 2 - k) / k;
        p[n][2] = p[n][0] + (bx + u - ST_R - 1 + (s[v][u - 1] - s[v][u + 1]) / (2 * cx)) / k; p[n][3] = p[n][1] + (by + v - ST_R - 1 + (s[v - 1][u] - s[v + 1][u]) / (2 * cy)) / k; p[n++][4] = 1;
    }
    double r[9] = {1, 0, bx / k, 0, 1, by / k, 0, 0, 1}; int in = 0;
    for (int turn = 0; turn < 14 && n > 20; turn++) {
        double e[72] = {0}; const double tol = (turn < 3 ? 4 : turn < 6 ? 2 : .7) / k; in = 0;
        for (int i = 0; i < n; i++) { double u, v; apply(r, p[i][0], p[i][1], &u, &v); const double d = hypot(u - p[i][2], v - p[i][3]) / tol; p[i][4] = 1 / ((1 + d * d) * (1 + d * d)); in += d < 1; }
        for (int i = 0; i < n; i++) for (int c = 0; c < 2; c++) {
            const double x = p[i][0], y = p[i][1], t = p[i][2 + c], q[9] = {c ? 0 : x, c ? 0 : y, !c, c ? x : 0, c ? y : 0, c, -x * t, -y * t, t};
            for (int j = 0; j < 8; j++) for (int l = 0; l < 9; l++) e[j * 9 + l] += p[i][4] * q[j] * q[l];
        }
        for (int j = 6; j < 8; j++) e[j * 9 + j] += n * 1e-3;
        if (solve(e, 8)) break;
        for (int j = 0; j < 8; j++) r[j] = e[j * 9 + 8];
        r[8] = 1;
    }
    const double S[9] = {k, 0, k, 0, k, k, 0, 0, 1}, U[9] = {1 / k, 0, -1, 0, 1 / k, -1, 0, 0, 1}; times(S, r, m); times(m, U, m);
    return n > 20 ? (double)in / n : 0;
}
static u32 blend4(const u32 *a, int w, int hh, double x, double y) {
    const int i = (int)floor(x), j = (int)floor(y); if (i < 0 || j < 0 || i + 1 >= w || j + 1 >= hh) return 0;
    const int f = (int)((x - i) * 256), g = (int)((y - j) * 256); u32 o = 0xFF000000u; const u32 *p = a + j * w + i;
    for (int c = 0; c < 24; c += 8) o |= (u32)((((int)(p[0] >> c & 255) * (256 - f) + (int)(p[1] >> c & 255) * f) * (256 - g) + ((int)(p[w] >> c & 255) * (256 - f) + (int)(p[w + 1] >> c & 255) * f) * g) >> 16) << c;
    return o;
}
static int same_hue(u32 a, u32 b) {     /* the same colour in another light */
    int A = 0, B = 0, off = 0; for (int q = 0; q < 24; q += 8) { A += a >> q & 255; B += b >> q & 255; }
    for (int q = 0; q < 24; q += 8) off += abs((int)(a >> q & 255) * B - (int)(b >> q & 255) * A) / (A + B + 1);
    return off < 14;
}
typedef struct { int area, at, kind, x, y; } Area;      /* kind: 1 a body */
/* whole areas of marked pixels, 1 light and 2 bodies, of at least `least`; the marks go. sum: how much there is of each, in pixels of the picture */
static void areas(u8 *mark, int *stack, int w, int hh, double least, double sum[2], Area *worst) {
    for (int y = 1; y < hh - 1; y++) for (int x = 1; x < w - 1; x++) if (mark[y * w + x]) {
        int sp = 0, area = 0, light = mark[y * w + x] == 1; long X = 0, Y = 0; stack[sp++] = y * w + x; mark[y * w + x] = 0;
        while (sp) {
            const int j = stack[--sp]; area++; X += j % w; Y += j / w;
            for (int q = 0; q < 4; q++) { const int z = j + (q == 0 ? 1 : q == 1 ? -1 : q == 2 ? w : -w); if (mark[z]) { light += mark[z] == 1; mark[z] = 0; stack[sp++] = z; } }
        }
        if (area < least) continue;
        const int body = light * 2 < area; sum[body] += area;
        if (area > worst->area) *worst = (Area){area, 0, body, (int)(X / area), (int)(Y / area)};
    }
}
static void keep5(u32 **to, u32 **pic, int n, int w, int hh, int x, int y) {     /* the last five pictures there */
    if (!*to) *to = malloc(5 * 200 * 160 * 4);
    const int X0 = x < 100 ? 0 : x + 100 > w ? w - 200 : x - 100, Y0 = y < 80 ? 0 : y + 80 > hh ? hh - 160 : y - 80;
    for (int e = 0; e < 5; e++) for (int v = 0; v < 160; v++) memcpy(*to + (v * 5 + e) * 200, pic[(n - 5 + e + ST_N * 4) % ST_N] + (Y0 + v) * w + X0, 800);
}
static void steady(int frames, const char *prefix) {
    static u32 *pic[ST_N], *lay[2]; static u8 *grey[ST_N], *mark, *hit_; static int *stack;
    double m[ST_N][9]; int n = 0, only = -1, w0 = 0, bad = 0, lost = 0, pics = 0; double all[2] = {0, 0}, sq[2] = {0, 0};
    Area top[8] = {{0}}, pop[3] = {{0}}; int once = 0; static u32 *kept[11];
    if (!mark) { for (int i = 0; i < ST_N; i++) { pic[i] = malloc(sizeof px / 4); grey[i] = malloc(sizeof px / 16); } for (int i = 0; i < 2; i++) lay[i] = malloc(sizeof px / 4); mark = malloc(sizeof px / 16); hit_ = malloc(sizeof px / 16); stack = malloc(sizeof px / 4); }
    for (int i = 0; i < frames; i++) {
        step(); draw(due); const int k = side(), w = o.view[k][0], hh = o.view[k][1]; if (only < 0) only = k; if (k != only || !paint(k)) continue;
        if (w != w0) { n = 0; w0 = w; }
        if (n && !memcmp(pic[(n - 1) % ST_N], px, (size_t)(w * hh) * 4)) continue;
        u32 *p = pic[n % ST_N]; u8 *g = grey[n % ST_N]; memcpy(p, px, (size_t)(w * hh) * 4);
        for (int j = 0; j < w * hh; j++) g[j] = (u8)(((p[j] & 255) + 2 * (p[j] >> 8 & 255) + (p[j] >> 16 & 255)) >> 2);
        const double share = n ? way(g, grey[(n - 1) % ST_N], w, hh, m[n % ST_N]) : 1;         /* this one's places in the one before it */
        n++; pics++;
        if (share < .4) { n = 1; lost++; continue; }           /* another place, or nothing to go by */
        Area worst = {0}; double sum[2] = {0, 0}, square = w * hh / (256.0 * 192);
        memset(hit_, 0, (size_t)(w * hh));
        for (int d = 1; d <= 3 && n > 2 * d; d++) {
            const int c = (n - 1) % ST_N, b = (n - 1 - d) % ST_N, a = (n - 1 - 2 * d) % ST_N; double back[9], on[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}, inv[9];
            memcpy(back, on, sizeof on); for (int j = 0; j < d; j++) { times(m[(n - 1 - d - j) % ST_N], back, back); times(m[(n - 1 - j) % ST_N], on, on); }
            { const double *q = on; inv[0] = q[4] * q[8] - q[5] * q[7]; inv[1] = q[2] * q[7] - q[1] * q[8]; inv[2] = q[1] * q[5] - q[2] * q[4]; inv[3] = q[5] * q[6] - q[3] * q[8]; inv[4] = q[0] * q[8] - q[2] * q[6]; inv[5] = q[2] * q[3] - q[0] * q[5]; inv[6] = q[3] * q[7] - q[4] * q[6]; inv[7] = q[1] * q[6] - q[0] * q[7]; inv[8] = q[0] * q[4] - q[1] * q[3]; }
            for (int y = 0; y < hh; y++) for (int x = 0; x < w; x++) { double u, v; apply(back, x, y, &u, &v); lay[0][y * w + x] = blend4(pic[a], w, hh, u, v); apply(inv, x, y, &u, &v); lay[1][y * w + x] = blend4(pic[c], w, hh, u, v); }
            memset(mark, 0, (size_t)(w * hh));
            for (int y = 1; y < hh - 1; y++) for (int x = 1; x < w - 1; x++) {
                const int j = y * w + x; const u32 A = lay[0][j], B = pic[b][j], C_ = lay[1][j]; if (!A || !C_) continue;
                const int ab = apart(A, B), cb = apart(C_, B), t = ab < cb ? ab : cb; if (t < 26 || apart(A, C_) * 3 > t) continue;
                mark[j] = same_hue(A, B) ? 1 : 2;
            }
            areas(mark, stack, w, hh, 24 * square, sum, &worst);
        }
        if (n > 1) {            /* what changes at once and stays: a shadow that is there from one picture to the next */
            const int c = (n - 1) % ST_N, b = (n - 2) % ST_N; double u, v, none[2] = {0, 0}; Area most = {0}; memset(mark, 0, (size_t)(w * hh)); memset(hit_, 0, (size_t)(w * hh));
            for (int y = 2; y < hh - 2; y++) for (int x = 2; x < w - 2; x++) { apply(m[c], x, y, &u, &v); const u32 A = blend4(pic[b], w, hh, u, v), B = pic[c][y * w + x]; if (A && apart(A, B) > 30) hit_[y * w + x] = same_hue(A, B) ? 1 : 2; }
            for (int y = 2; y < hh - 2; y++) for (int x = 2; x < w - 2; x++) { const int j = y * w + x; mark[j] = hit_[j - 1] && hit_[j + 1] && hit_[j - w] && hit_[j + w] ? hit_[j] : 0; }       /* edges on their way are thin */
            areas(mark, stack, w, hh, 60 * square, none, &most); once += none[0] + none[1] > 0;
            int at = 0; for (int q = 1; q < 3; q++) if (pop[q].area < pop[at].area) at = q;
            for (int q = 0; q < 3; q++) if (pop[q].area && pop[q].at > (int)s->frame - 4) at = q;
            if (most.area / square > pop[at].area) { pop[at] = most; pop[at].area = (int)(most.area / square); pop[at].at = (int)s->frame; keep5(&kept[8 + at], pic, n, w, hh, most.x, most.y); }
        }
        for (int q = 0; q < 2; q++) { sum[q] /= square; all[q] += sum[q]; sq[q] += sum[q] > 150; }
        bad += sum[0] + sum[1] > 150; worst.area = (int)(worst.area / square); worst.at = (int)s->frame;
        int at = -1; for (int q = 0; q < 8; q++) if (top[q].area && abs(top[q].at - (int)s->frame) < 8) at = q;
        if (at < 0) { at = 0; for (int q = 1; q < 8; q++) if (top[q].area < top[at].area) at = q; }
        if (worst.area > top[at].area) {
            top[at] = worst; const int wx = worst.x, wy = worst.y;
            keep5(&kept[at], pic, n, w, hh, wx, wy);
        }
    }
    printf("steady %s: %d pictures, %d without a common way; go and come back in each: light %.0f, bodies %.0f DS pixels; over 150 in %d (light %.0f, bodies %.0f); worst", prefix, pics, lost, all[0] / (pics + !pics), all[1] / (pics + !pics), bad, sq[0], sq[1]);
    for (int e = 0; e < 8; e++) { int at = 0; for (int q = 1; q < 8; q++) if (top[q].area > top[at].area) at = q; if (!top[at].area) break;
        printf(" %d@%d %s %d,%d", top[at].area, top[at].at, top[at].kind ? "body" : "light", top[at].x, top[at].y); if (*prefix != '-') { char f[600]; snprintf(f, sizeof f, "%s_%d.png", prefix, e); png_write(f, kept[at], 1000, 160); } top[at].area = 0; }
    printf("; change at once and stay in %d, worst", once); for (int q = 0; q < 3; q++) if (pop[q].area) { if (*prefix != '-') { char f[600]; snprintf(f, sizeof f, "%s_once%d.png", prefix, q); png_write(f, kept[8 + q], 1000, 160); } printf(" %d@%d %s %d,%d", pop[q].area, pop[q].at, pop[q].kind ? "body" : "light", pop[q].x, pop[q].y); }
    printf("\n");
}
/* ---- audit: looks at every picture of both screens for what should not be, against the DS's own and against the one before ----
 * miss: places (of 8 x 8 DS pixels, of 768) whose colour is not the DS's, whatever the light: something is missing, garbled or not where it belongs
 * line: how many rows have a seam at the old border; again: per cent of what is drawn beside the screen that is the opposite side of the screen once more
 * pop: how much changes at once beside the screen while next to it, inside, little does; shape: the picture is stretched otherwise than before
 * born, gone: a thing that comes or goes at once beside the screen or next to its border, and not over the display's own edge: shapes of 3D, or 12 for a sprite
 * jerk: places that change at once and back though the DS's do not (shadows and light that tremble) */
extern float hd_side_to[2] __attribute__((weak));
enum { A_MISS, A_LINE, A_AGAIN, A_POP, A_SHAPE, A_JERK, A_BORN, A_GONE, A_N };
static const char *const a_name[A_N] = {"miss", "line", "again", "pop", "shape", "jerk", "born", "gone"};
static const int a_least[A_N] = {4, 40, 60, 60, 1, 60, 4, 4};
typedef struct { int v, screen, frame; u8 *state; u32 len; u32 *pic[2], *own; } Worst;
static void cells(const u32 *p, float (*o)[3]) {
    for (int c = 0; c < 768; c++) { float m[3] = {0}; for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) { u32 q = p[(c / 32 * 8 + y) * 256 + c % 32 * 8 + x]; for (int i = 0; i < 3; i++) m[i] += (float)(q >> i * 8 & 255) / 64; } memcpy(o[c], m, sizeof m); }
}
/* the things of a picture, by where they are: 3D shapes by their texture, sprites by nothing but their size */
typedef struct { const void *what; float x, y, r, u; } Thing_;        /* r, u: half of its width and height */
static int things(Thing_ *o, int max, int k) {
    int n = 0;
    if (k == side()) { const Geo *g = hires_last_geo(h);
        for (u32 i = 0; i < g->npoly && n < max; i++) {
            const GeoPoly *p = &g->poly[i]; float a = 1e9f, b = -1e9f, c = 1e9f, d = -1e9f; int in = 1;
            if (p->hidden || !(p->attr >> 16 & 31)) continue;
            for (int v = 0; v < p->n; v++) { const GeoVtx *q = &g->vtx[p->first + v]; if (q->w <= 64) { in = 0; break; } const float x = 128 + 128.f * q->x / q->w, y = 96 - 96.f * q->y / q->w; a = fminf(a, x); b = fmaxf(b, x); c = fminf(c, y); d = fmaxf(d, y); }
            if (!in || (b - a) * (d - c) < 24) continue;
            o[n++] = (Thing_){g->tex[i] ? (const void *)g->tex[i] : (const void *)(size_t)(p->attr | 1), (a + b) / 2, (c + d) / 2, (b - a) / 2, (d - c) / 2};
        }
    }
    const int e = (s->powcnt1 >> 15 & 1) == (k == 0) ? 0 : 1; const u8 *m = s->oam + e * 0x400;
    if (s->io[0][e * 0x1000 + 1] >> 4 & 1) for (int i = 0; i < 128 && n < max; i++) {
        u16 a0, a1; memcpy(&a0, m + i * 8, 2); memcpy(&a1, m + i * 8 + 2, 2);
        static const u8 W[4][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}, {8, 8, 8, 8}}, H_[4][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}, {8, 8, 8, 8}};
        if ((a0 >> 8 & 3) == 2) continue;
        int x = a1 & 511, y = a0 & 255, w = W[a0 >> 14][a1 >> 14], hh = H_[a0 >> 14][a1 >> 14]; if ((a0 >> 8 & 3) == 3) w *= 2, hh *= 2;
        if (x > 400) x -= 512;
        if (y > 191 || w < 16) continue;
        o[n++] = (Thing_){0, (float)x + w / 2.f, (float)y + hh / 2.f, w / 2.f, hh / 2.f};
    }
    return n;
}
/* how many of a that b has not, where a wide picture is made: what reaches out over the old border and well into the display, its corners too. What the game
 * brings while it is still outside comes unseen */
static int lacks(const Thing_ *a, int n, const Thing_ *b, int m, float reach) {
    int c = 0;
    for (int i = 0; i < n; i++) {
        const float off = fabsf(a[i].x - 128), far = 26 + (a[i].r + a[i].u) / 3; int ok = 0;
        if (off + a[i].r < 134 || off - a[i].r > reach - 5 || a[i].y + a[i].u < 5 || a[i].y - a[i].u > 187) continue;
        for (int j = 0; j < m && !ok; j++) ok = b[j].what == a[i].what && fabsf(b[j].x - a[i].x) < far && fabsf(b[j].y - a[i].y) < far;
        c += ok ? 0 : a[i].what ? 1 : 12;
    }
    return c;
}
static void audit(int frames, const char *prefix) {
    static Thing_ was[2][8192], are[8192]; int nw[2] = {-1, -1};
    static Worst top[A_N][2]; static u32 *last[2], *pre[2]; static u32 small[2][3][256 * 192], tiny[2][3][256 * 192]; static float own[2][3][768][3];
    int n[2] = {0, 0}, seen[A_N] = {0}, most[A_N] = {0}; float shape[2] = {-1, -1};
    const int sz = 1024 * 1024;
    for (int k = 0; k < 2; k++) if (!last[k]) { last[k] = malloc(sz * 4); pre[k] = malloc(sz * 4); }
    for (int m = 0; m < A_N; m++) for (int q = 0; q < 2; q++) top[m][q].v = 0;
    u8 *st[3] = {0}; u32 sl[3] = {0}; hires_whole = 1;           /* a state a little before each, to see it come */
    for (int i = 0; i < frames; i++) {
        if (i % 40 == 0) { free(st[0]); st[0] = st[1]; sl[0] = sl[1]; st[1] = malloc(state_size(s)); sl[1] = state_write(s, st[1]); }
        step(); draw(due);
        for (int k = 0; k < 2; k++) {
            const int w = o.view[k][0], hh = o.view[k][1], cw = hh * 4 / 3, x0 = (w - cw) / 2, t = n[k] % 3;
            if (w * hh > sz || cw > w) { printf("audit: too large\n"); return; }
            for (int j = 0; j < 256 * 192; j++) { u32 c = s->fb[k][j]; small[k][t][j] = (c & 0xFF00) | (c & 255) << 16 | (c >> 16 & 255); }
            cells(small[k][t], own[k][t]);
            if (!paint(k)) { n[k] = 0; continue; }
            int v[A_N] = {0}; const float to = &hd_side_to[0] ? hd_side_to[k] : 0;
            static u32 mid[1024 * 1024]; static float mine[768][3];
            for (int y = 0; y < hh; y++) memcpy(mid + y * cw, px + y * w + x0, (size_t)cw * 4);
            shrink(mid, cw, hh, tiny[k][t]); cells(tiny[k][t], mine);
            if (n[k] > 2 && to == 0) {
                for (int c = 0; c < 768; c++) {
                    float best = 999;
                    for (int f = 0; f < 3 && best > 26; f++) {
                        const float *d = own[k][f][c], *r = mine[c]; float dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] + 1, g = (d[0] * r[0] + d[1] * r[1] + d[2] * r[2]) / dd, e = 0;
                        g = g < .5f ? .5f : g > 1.5f ? 1.5f : g;
                        for (int j = 0; j < 3; j++) e = fmaxf(e, fabsf(r[j] - g * d[j]));
                        best = fminf(best, e);
                    }
                    v[A_MISS] += best > 26;
                }
                const int P_ = x0, Q = x0 + cw;
                for (int e = 0; e < 2; e++) { int rows = 0; for (int y = 0; y < hh; y++) { const u32 *p = px + y * w; int most_ = 0; for (int c = (e ? Q : P_) - 1; c <= (e ? Q : P_) + 1; c++) if (apart(p[c], p[c - 1]) > 20 && apart(p[c - 2], p[c - 3]) < 8 && apart(p[c + 2], p[c + 1]) < 8) most_ = 1; rows += most_; } rows = rows * 192 / hh; if (rows > v[A_LINE]) v[A_LINE] = rows; }
                for (int e = 0; e < 2 && P_ > 8; e++) {            /* the wing against the inside of the opposite edge */
                    int all = 0, like = 0; const int by = e ? -cw : cw, a = e ? Q + 1 : 1, b = e ? w - 1 : P_ - 1;
                    for (int y = 0; y < hh; y += 2) for (int x = a + 1; x < b; x++) { const u32 *p = px + y * w; if (apart(p[x], p[x - 1]) <= 14) continue; all++; like += apart(p[x], p[x + by]) < 14; }
                    if (all > 300 && like * 100 / all > v[A_AGAIN]) v[A_AGAIN] = like * 100 / all;
                }
                long wing = 0, in = 0; int wn = 0, inn = 0;
                for (int y = 0; y < hh; y++) for (int x = 0; x < w; x++) { const int o_ = x < P_ - 1 || x > Q, i_ = (x > P_ + 2 && x < P_ + 60) || (x < Q - 3 && x > Q - 60); if (!o_ && !i_) continue; const int c = apart(px[y * w + x], last[k][y * w + x]) > 36; if (o_) wing += c, wn++; else in += c, inn++; }
                if (wn && inn) { const double p = 2000.0 * ((double)wing / wn - 1.5 * (double)in / inn); v[A_POP] = p > 0 ? (int)p : 0; }
                { const int a = (t + 1) % 3, b = (t + 2) % 3; int c = 0;
                  for (int j = 0; j < 256 * 192; j++) c += apart(tiny[k][a][j], tiny[k][b][j]) > 24 && apart(tiny[k][b][j], tiny[k][t][j]) > 24 && apart(tiny[k][a][j], tiny[k][t][j]) < 10 && apart(small[k][a][j], small[k][b][j]) < 10 && apart(small[k][b][j], small[k][t][j]) < 10;
                  v[A_JERK] = c; }
            }
            const int na = things(are, 8192, k);
            {   /* a cut to another place makes all new */
                int cut = 0; for (int c = 0; c < 768 && n[k]; c++) { const float *p = own[k][t][c], *q = own[k][(t + 2) % 3][c]; cut += fabsf(p[0] - q[0]) + fabsf(p[1] - q[1]) + fabsf(p[2] - q[2]) > 60; }
                if (n[k] > 2 && nw[k] >= 0 && to == 0 && cut < 250) { const float reach = 96.f * w / hh; v[A_BORN] = lacks(are, na, was[k], nw[k], reach); v[A_GONE] = lacks(was[k], nw[k], are, na, reach); }
            }
            if (shape[k] >= 0 && to != shape[k] && (shape[k] == 0 || shape[k] == 1)) v[A_SHAPE] = 1;
            shape[k] = to;
            for (int m = 0; m < A_N; m++) if (v[m] >= a_least[m]) {
                seen[m]++; if (v[m] > most[m]) most[m] = v[m];
                int at = -1; for (int q = 0; q < 2; q++) if (top[m][q].v && abs(top[m][q].frame - (int)s->frame) < 30) at = q;
                if (at >= 0) { if (v[m] <= top[m][at].v) continue; } else { at = top[m][0].v <= top[m][1].v ? 0 : 1; if (v[m] <= top[m][at].v) continue; }
                Worst *W = &top[m][at]; W->v = v[m]; W->screen = k; W->frame = (int)s->frame;
                for (int q = 0; q < 2; q++) { if (!W->pic[q]) W->pic[q] = malloc(sz * 4); memcpy(W->pic[q], q ? px : last[k], (size_t)(w * hh) * 4); }
                if (!W->own) W->own = malloc(256 * 192 * 4); for (int j = 0; j < 256 * 192; j++) W->own[j] = small[k][t][j] | 0xFF000000u;
                const int e = st[0] ? 0 : 1; free(W->state); W->state = malloc(sl[e]); W->len = sl[e]; memcpy(W->state, st[e], sl[e]);
            }
            memcpy(last[k], px, (size_t)(w * hh) * 4); n[k]++; memcpy(was[k], are, (size_t)na * sizeof *are); nw[k] = na;
        }
    }
    printf("audit %s: %d frames to @%u;", prefix, frames, s->frame);
    for (int m = 0; m < A_N; m++) printf(" %s %d (most %d)", a_name[m], seen[m], most[m]);
    printf("\n");
    for (int m = 0; m < A_N; m++) for (int q = 0; q < 2; q++) if (top[m][q].v) {        /* the one before, this one, the DS's own; and the state */
        const Worst *W = &top[m][q]; const int w = o.view[W->screen][0], hh = o.view[W->screen][1], g = 4; char f[700];
        static u32 sheet[3000 * 1100]; const int sw = w * 2 + 256 + 2 * g; memset(sheet, 0, (size_t)(sw * hh) * 4);
        for (int y = 0; y < hh; y++) { memcpy(sheet + y * sw, W->pic[0] + y * w, (size_t)w * 4); memcpy(sheet + y * sw + w + g, W->pic[1] + y * w, (size_t)w * 4); if (y < 192) memcpy(sheet + y * sw + 2 * (w + g), W->own + y * 256, 1024); }
        snprintf(f, sizeof f, "%s_%s%d.png", prefix, a_name[m], q); png_write(f, sheet, (u32)sw, (u32)hh);
        printf("  %s %d screen %d @%d: %s\n", a_name[m], W->v, W->screen, W->frame, f);
        snprintf(f, sizeof f, "%s_%s%d.state", prefix, a_name[m], q); FILE *z = fopen(f, "wb"); if (z) { fwrite(W->state, 1, W->len, z); fclose(z); }
    }
    for (int k = 0; k < 2; k++) free(st[k]);
}
#include "edges.h"
#include "gaps.h"
int main(int argc, char **argv) {
    u32 n; static Pack pack; char err[200], l[700], a[500], b[500]; int x, y;
    u8 *rom = slurp(argv[1], &n);
    if (!rom || pack_load(&pack, argv[2], rom, n, err, sizeof err)) { fprintf(stderr, "no pack\n"); return 1; }
    s = nds_create(rom, n);
    char sav[600]; snprintf(sav, sizeof sav, "%s.sav", argv[1]);
    nds_option(s, "--save", sav);
    pack_attach(&pack, &s->arm9, &s->arm7);
#ifndef __aarch64__
    s->arm9.table_len = s->arm7.table_len = 0;          /* compiled code is for the device: here all is interpreted, with the same result */
#endif
    nds_direct_boot(s, pack.arm9, pack.arm9_len);
    h = hires_create(2); hires_attach(s, h);
    char code[5] = ""; memcpy(code, rom + 12, 4);
    o.hd = (HdSettings){.scale = 2, .textures = HD_TEX_PAINTED, .shading = 1, .shadows = 1, .round = 1, .wide = 1, .hud = 1}; hd_profile(code, &o.hd);
    while (fgets(l, sizeof l, stdin)) {
        double t0 = ms();
        if (l[0] == '#' || l[0] == '\n') continue;
        if (sscanf(l, "run %d", &x) == 1) while (x--) step();
        else if (sscanf(l, "keys %499s", a) == 1) s->keys = keys_of(a);
        else if (sscanf(l, "press %499s", a) == 1) { x = 6; sscanf(l, "press %*s %d", &x); s->keys = keys_of(a); while (x--) step(); s->keys = 0; for (x = 0; x < 10; x++) step(); }
        else if (sscanf(l, "touch %d %d", &x, &y) == 2) { s->touch_down = 1; s->touch_x = x; s->touch_y = y; }
        else if (sscanf(l, "finger %d", &n) == 1) { int m = 0; sscanf(l, "finger %*d %d", &m); int x = n, y = m; hires_touch(h, 0, &x, &y); hires_touch(h, 1, &x, &y); s->touch_down = 1; s->touch_x = (u16)(x < 0 ? 0 : x > 255 ? 255 : x); s->touch_y = (u16)y; printf("finger %d,%d is %d,%d for the game\n", n, m, s->touch_x, s->touch_y); }
        else if (!strncmp(l, "up", 2)) s->touch_down = 0;
        else if (sscanf(l, "tap %d %d", &x, &y) == 2) { s->touch_down = 1; s->touch_x = x; s->touch_y = y; for (x = 0; x < 8; x++) step(); s->touch_down = 0; for (x = 0; x < 12; x++) step(); }
        else if (sscanf(l, "mash %d", &x) == 1) while (x--) { s->keys = 1; for (y = 0; y < 5; y++) step(); s->keys = 0; for (y = 0; y < 13; y++) step(); }
        else if (sscanf(l, "store %499s", a) == 1) { u8 *q = malloc(state_size(s)); u32 z = state_write(s, q); FILE *f = fopen(a, "wb"); fwrite(q, 1, z, f); fclose(f); free(q); }
        else if (sscanf(l, "load %499s", a) == 1) { u32 z; u8 *q = slurp(a, &z); int r = q ? state_read(s, q, z, 0) : -9; if (r) printf("state: %d\n", r); free(q); }
        else if (sscanf(l, "ds %499s", a) == 1) ds(a);
        else if (sscanf(l, "oam %d", &x) == 1) {            /* the sprites of an engine: place, size, tile */
            static const u8 ow[3][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}};
            for (int i = 0; i < 128; i++) { u16 q[3]; memcpy(q, s->oam + x * 0x400 + i * 8, 6); if ((q[0] & 0x300) == 0x200 || q[0] >> 14 == 3) continue; int X = q[1] & 511; printf("  %d: %d %d, %d, tile %x mode %d prio %d\n", i, X >= 304 ? X - 512 : X, q[0] & 255, ow[q[0] >> 14][q[1] >> 14], q[2] & 1023, q[0] >> 10 & 3, q[2] >> 10 & 3); }
        }
        else if (sscanf(l, "hudlog %d", &x) == 1) {         /* N frames: each time a piece that can be seen changes its place, and how many go */
            static HudPiece old[HUD_PIECES]; int n0 = 0, most = 0, jumps = 0, go = -1, home = -1;
            for (int f = 0; f < x; f++) {
                step(); draw(due);
                int now = 0, twice = 0;
                for (int i = 0; i < hud_count; i++) { const HudPiece *p = &hud_last[i]; now += p->to != 0;
                    for (int k = 0; k < n0; k++) if (old[k].kind == p->kind && abs(old[k].x - p->x) < 9 && abs(old[k].y - p->y) < 9) { if (old[k].to == p->to) { twice = 0; break; } twice = 1 + i; }
                    if (twice) { printf("  @%u JUMP %d %d, %d x %d, %08x: %d, dark %d closed %d\n", s->frame, p->x, p->y, p->w, p->h, p->kind, p->to, hud_scene.dark, hud_scene.closed); jumps++; twice = 0; } }
                if (now && go > 0 && home >= 0 && side_home[0] != home) { printf("  @%u JUMP of all: the sides are %s\n", s->frame, side_home[0] ? "plain" : "open"); jumps++; }
                home = side_home[0];
                if (now != go) { printf("  @%u %d of %d go, dark %d world %d closed %d\n", s->frame, now, hud_count, hud_scene.dark, hud_scene.world, hud_scene.closed); go = now; }
                memcpy(old, hud_last, (size_t)(n0 = hud_count) * sizeof *old); if (now > most) most = now;
            }
            printf("  hudlog: %d jumps, at most %d go\n", jumps, most);
        }
        else if (!strncmp(l, "hud", 3)) {                   /* the upper screen's pieces and where each goes */
            printf("  hud: @%u dark %d world %d moves %d closed %d%s\n", hud_scene.frame, hud_scene.dark, hud_scene.world, hud_scene.moves, hud_scene.closed, side_home[0] ? ": all stay, the sides are plain" : "");
            for (int i = 0; i < hud_count; i++) printf("  %d %d, %d x %d, %08x: %s\n", hud_last[i].x, hud_last[i].y, hud_last[i].w, hud_last[i].h, hud_last[i].kind, hud_last[i].to < 0 ? "left" : hud_last[i].to ? "right" : "stays");
        }
        else if (sscanf(l, "polys %d", &x) == 1) {          /* 3D shapes that lie to the right or left of the DS's screen, or just inside, by where they are in its pixels */
            const Geo *g = hires_last_geo(h);
            for (u32 i = 0; g && i < g->npoly; i++) { const GeoPoly *p = &g->poly[i]; float a = 1e9f, b = -1e9f, c = 1e9f; for (int k = 0; k < p->n; k++) { const GeoVtx *v = &g->vtx[p->first + k]; float w = v->w ? (float)v->w : 4096, X = 128 + (float)v->x / w * 128, Y = 96 - (float)v->y / w * 96; if (X < a) a = X; if (X > b) b = X; if (Y < c) c = Y; } if (b > x || a < 256 - x) printf("  poly %u: x %.0f to %.0f, y %.0f, tex %x\n", i, a, b, c, p->tex); }
        }
        else if (sscanf(l, "beside %499s", a) == 1) {       /* both screens as the DS has them, and what the 2D layers have beside them, one below the other */
            extern const HdSide *hires_last_side(Hires *, int, int); extern const HdRec *hires_last(Hires *, int, int, HdLine *);
            enum { WW = SCREEN_W + 2 * SIDE }; static u32 z[WW * 400]; memset(z, 0, sizeof z);
            for (int e = 0; e < 2; e++) for (y = 0; y < 192; y++) {
                HdLine H; hires_last(h, e, y, &H); const HdSide *d = hires_last_side(h, e, y);
                u32 *q = z + (H.screen * 200 + y) * WW;
                for (x = 0; x < 256; x++) q[SIDE + x] = s->fb[H.screen][y * 256 + x];
                if (d && d->on) for (int k = 0; k < 2; k++) for (x = 0; x < SIDE; x++) {
                    u16 c = d->backdrop; int three = 0;
                    for (int i = 0; i < d->nseq; i++) {
                        int id = d->id[i]; if (!(d->wm[k] >> id & 1)) continue;
                        if (id == 0 && d->is3d) { three = 1; continue; }
                        u16 v = id == 4 ? (d->oprio[k][x] == d->pr[i] ? d->obj[k][x] : 0) : d->bg[id][k][x];
                        if (v & 0x8000) { c = v; three = 0; break; }
                    }
                    u32 r = (c & 31) * 255 / 31, g = (c >> 5 & 31) * 255 / 31, bl = (c >> 10 & 31) * 255 / 31;
                    q[k ? SIDE + 256 + x : x] = three ? 0xFFFF00FF : 0xFF000000 | r << 16 | g << 8 | bl;
                }
            }
            png_write(a, z, WW, 392);
        }
        else if (sscanf(l, "hd %499s", a) == 1) { x = -1; sscanf(l, "hd %*s %d", &x); for (y = 0; y < 3; y++) { step(); draw(due); } hd(a, x); }
        else if (sscanf(l, "set %499s %d", a, &x) == 2) {
#define S(name, where) if (!strcmp(a, name)) where = x;
            S("w", o.view[0][0]) S("h", o.view[0][1]) S("w1", o.view[1][0]) S("h1", o.view[1][1]) S("scale", o.hd.scale) S("percent", o.hd.percent) S("tex", o.hd.textures) S("shading", o.hd.shading) S("shadows", o.hd.shadows) S("round", o.hd.round) S("wide", o.hd.wide) S("hud", o.hd.hud) S("range", o.hd.range) S("soft", o.hd.smooth2d) S("smooth", o.smooth) S("remaster", o.remaster) S("size", o.scale) S("phase", phase) S("whole", hires_whole) S("alog", aspect_log)
            { extern float gl_noise; if (!strcmp(a, "noise")) gl_noise = (float)x / 1000; }
        }
        else if (sscanf(l, "seq %d %499s %d", &x, b, &y) == 3) { int k = -1; sscanf(l, "seq %*d %*s %*d %d", &k); for (int i = 0; i < x; i++) { step(); draw(due); if (y && i % y == 0) { snprintf(a, sizeof a, "%s%03d.png", b, i); hd(a, k); } } }
        else if (sscanf(l, "go %499s %d %499s %d", a, &x, b, &y) == 4) { int t = 12; sscanf(l, "go %*s %*d %*s %*d %d", &t); s->keys = keys_of(a); go(x, b, y, t); s->keys = 0; }
        else if (sscanf(l, "flick %d %499s", &x, b) == 2) flick(x, b);
        else if (sscanf(l, "keep %d %d %499s", &x, &y, a) == 3) again(x, y, a, 0);
        else if (sscanf(l, "like %d %d %499s", &x, &y, a) == 3) again(x, y, a, 1);
        else if (!strncmp(l, "layers2", 7)) { for (int e = 0; e < 2; e++) for (int b = 0; b < 4; b++) if (side_layer(e, b, a, sizeof a)) printf("  %s\n", a); }
        else if (!strncmp(l, "flats", 5)) {
            const Geo *g = hires_last_geo(h);
            for (u32 i = 0; g && i < g->npoly; i++) { const GeoPoly *p = &g->poly[i]; const s32 *P = g->proj[p->proj]; if (abs(P[3]) + abs(P[7]) + abs(P[11]) > 2) continue;
                printf("  flat %u: tex %x attr %08x hidden %d wide %d:", i, p->tex, p->attr, p->hidden, p->wide); for (int k = 0; k < p->n; k++) { const GeoVtx *v = &g->vtx[p->first + k]; printf(" %d,%d/%d,%d/%02x%02x%02x", (int)(128 + (s64)v->x * 128 / (v->w ? v->w : 4096)), (int)(96 - (s64)v->y * 96 / (v->w ? v->w : 4096)), v->s / 16, v->t / 16, v->r, v->g, v->b); } printf("\n"); }
        }
        else if (sscanf(l, "minds %d", &x) == 1) minds(x);
        else if (sscanf(l, "steady %d %499s", &x, b) == 2) steady(x, b);
        else if (sscanf(l, "audit %d %499s", &x, b) == 2) audit(x, b);
        else if (sscanf(l, "gaps %d %499s", &x, b) == 2) { y = 60; sscanf(l, "gaps %*d %*s %d", &y); gaps(x, b, y); }
        else if (sscanf(l, "edges %d %499s", &x, b) == 2) { y = 60; sscanf(l, "edges %*d %*s %d", &y); edges(x, b, y); }
        else if (!strncmp(l, "places", 6)) {                /* what all the `edges` before found, by its place in the picture */
            printf("places %s: %d", argv[1], sum_pics); for (int e = 0; e < E_N; e++) { printf(" |"); for (x = 0; x < P_N; x++) printf(" %d", sum_place[e][x]); } printf(" | %d %d %d %d\n", sum_row[0][0], sum_row[0][1], sum_row[1][0], sum_row[1][1]);
        }
        else if (sscanf(l, "look %499s", a) == 1) {             /* both screens in one picture, the upper one left; "look FILE" advances nothing */
            static u32 two[2 * 1024 * 1024]; const int w = o.view[0][0], w1 = o.view[1][0], hh = o.view[0][1] > o.view[1][1] ? o.view[0][1] : o.view[1][1]; draw(due); memset(two, 0, sizeof two);
            if ((w + w1 + 4) * hh <= 2 * 1024 * 1024) { for (int k = 0; k < 2; k++) if (paint(k)) for (int j = 0; j < o.view[k][1]; j++) memcpy(two + j * (w + w1 + 4) + (k ? w + 4 : 0), px + j * o.view[k][0], (size_t)o.view[k][0] * 4); png_write(a, two, (u32)(w + w1 + 4), (u32)hh); }
        }
        else if (sscanf(l, "film %d %499s", &x, b) == 2) {     /* every picture of both screens one after the other in a file, as raw colours; and how each is stretched */
            extern float hd_side_to[2]; FILE *f = fopen(b, "ab"); snprintf(a, sizeof a, "%s.txt", b); FILE *g = fopen(a, "a");
            for (int i = 0; f && g && i < x; i++) {
                step(); draw(due);
                for (int k = 0; k < 2; k++) { if (paint(k)) fwrite(px, 4, (size_t)(o.view[k][0] * o.view[k][1]), f); else { memset(px, 0, (size_t)(o.view[k][0] * o.view[k][1]) * 4); fwrite(px, 4, (size_t)(o.view[k][0] * o.view[k][1]), f); } }
                fprintf(g, "%u %d %.2f %.2f\n", s->frame, side(), hd_side_to[0], hd_side_to[1]);
            }
            if (f) fclose(f);
            if (g) fclose(g);
        }
        else if (sscanf(l, "rec %d %d %d", &x, &y, &(int){0}) >= 2) {       /* rec X Y: the notes of engine A's pixel */
            extern const HdRec *hires_last(Hires *, int, int, HdLine *); HdLine H; const HdRec *r = hires_last(h, 0, y, &H);
            if (r) printf("  %d,%d: c1 %04x id %u, c2 %04x id %u, pos3d %u fl %x; line 3d %u effect %u bldcnt %04x mb %u %u blind %u\n", x, y, r[x].c1, r[x].id1, r[x].c2, r[x].id2, r[x].pos3d, r[x].fl, H.is3d, H.effect, H.bldcnt, H.mb, H.mf, H.blind);
        }
        else if (sscanf(l, "ram %499s", a) == 1) { FILE *f = fopen(a, "wb"); fwrite(s->ram, 1, 0x400000, f); fclose(f); }       /* the main memory, for a disassembler */
        else if (sscanf(l, "layers %d", &x) == 1) {         /* what engine X's lines hold: which layers, how they are scrolled, windows, how they are mixed; one line for all that are alike */
            extern const HdRec *hires_last(Hires *, int, int, HdLine *); extern const HdSide *hires_last_side(Hires *, int, int); char was[400] = "", is[400];
            for (y = 0; y < 192; y++) { HdLine H; const HdRec *r = hires_last(h, x, y, &H); const HdSide *d = hires_last_side(h, x, y); int c = 0; if (!r || !d) break;
                c += snprintf(is + c, 200, "on %d 3d %d won %d in %x %x out %x %x bld %04x %u %u ey %u:", d->on, d->is3d, d->won, d->wi[0], d->wi[1], d->wm[0], d->wm[1], H.bldcnt, H.eva, H.evb, H.ey);
                for (int i = 0; i < d->nseq; i++) { int b = d->id[i]; c += snprintf(is + c, 60, b < 4 ? " %d(%04x at %d,%d r%d)" : " %d", b, d->cnt[b & 3], d->at[b & 3], d->down[b & 3], d->round[b & 3]); }
                c += snprintf(is + c, 60, " | %d %04x .. %d %04x fl %x", r[0].id1, r[0].c1, r[255].id1, r[255].c1, r[0].fl);
                if (strcmp(is, was)) printf("  %d: %s\n", y, is); strcpy(was, is); }
        }
        else if (sscanf(l, "moves %d", &x) == 1) {          /* N frames: how the 2D layers of both engines are scrolled and where window 0 reaches, in the lines 30, 96 and 170; sprites by a sum of their places */
            extern const HdSide *hires_last_side(Hires *, int, int); extern const HdRec *hires_last(Hires *, int, int, HdLine *);
            for (int i = 0; i < x; i++) { step(); draw(due); extern u32 hires_last_list(Hires *);
                printf("%u list %u", s->frame, hires_last_list(h));
                for (int e = 0; e < 2; e++) { printf(" |%c", 'A' + e); u32 sum = 0; const u8 *oam = s->oam + e * 0x400; int n = 0;
                    for (int k = 0; k < 1024; k++) if (k % 8 < 6) sum = sum * 31 + oam[k];
                    for (int k = 0; k < 128; k++) n += (oam[k * 8 + 1] & 3) != 2;
                    for (int k = 0; k < 3; k++) { static const int at[3] = {30, 96, 170}; HdLine H; const HdRec *r = hires_last(h, e, at[k], &H); const HdSide *d = hires_last_side(h, e, at[k]); if (!r || !d) break;
                        if (!k) printf(" 3d%d", H.is3d);
                        printf(" [");
                        for (int b = 0; b < 4; b++) if (d->kind[b]) printf("%d:%d,%d ", b, d->at[b], d->down[b]);
                        for (int w = 0; w < 2; w++) if (d->won >> w & 1) printf("w%d %d-%d", w, d->wx[w][0], d->wx[w][1]);
                        printf("]"); }
                    printf(" obj %d %04x", n, sum & 0xFFFF); }
                printf("\n"); }
        }
        else if (sscanf(l, "regs %d %d", &x, &y) == 2) for (int i = 0; i < x; i++) {      /* N frames: engine X's display registers after each, and its sprites that show */
            step(); draw(due); const u8 *io = s->io[0] + (y ? 0x1000 : 0), *q = s->oam + y * 0x400;
            printf("%u cnt %08x bg", s->frame, *(const u32 *)(const void *)io); for (int k = 8; k < 0x56; k += 2) if (k < 0x20 || k >= 0x40) printf("%s%04x", k == 0x10 || k == 0x40 || k == 0x48 || k == 0x50 ? " | " : " ", *(const u16 *)(const void *)(io + k));
            printf("\n    "); for (int k = 0; k < 128; k++) { const u16 *a = (const u16 *)(const void *)(q + k * 8); if ((a[0] & 0x300) != 0x200 && (a[0] & 255) != 192) printf(" %d:%d,%d t%x", k, a[1] & 511, a[0] & 255, a[2]); }
            printf("\n");
        }
        else if (sscanf(l, "sides %d", &x) == 1) {
            extern const HdSide *hires_last_side(Hires *, int, int); float to[2] = {-1, -1}; int why[2] = {-1, -1}; u8 was[2][4] = {{0}};
            for (int i = 0; i < x; i++) {
                step(); draw(due);
                for (int k = 0; k < 2; k++) if (hd_side_to[k] != to[k] && (to[k] < 0 || (to[k] == 0) != (hd_side_to[k] == 0) || hd_side_to[k] == 1)) printf("  @%u screen %d plain %.1f\n", s->frame, k, hd_side_to[k]);
                for (int k = 0; k < 2; k++) if (hd_side_why[k] != why[k]) printf("  @%u screen %d why %d\n", s->frame, k, why[k] = hd_side_why[k]);
                for (int e = 0; e < 2; e++) { const HdSide *d = hires_last_side(h, e, 0); for (int b = 0; d && d->on == 1 && b < 4; b++) if (d->kind[b] && d->alone[b] != was[e][b]) printf("  @%u %c layer %d at %d,%d old beside %x\n", s->frame, 'A' + e, b, d->at[b], d->down[b], was[e][b] = d->alone[b]); }
                to[0] = hd_side_to[0]; to[1] = hd_side_to[1];
            }
        }
        else if (sscanf(l, "map %d %d %499s", &x, &y, a) == 3) {
            static u32 z[512 * 512]; const u8 *io = s->io[0] + (x ? 0x1000 : 0); const u32 cnt = io[8 + 2 * y] | io[9 + 2 * y] << 8, dc = *(const u32 *)(const void *)io, gx = x ? 0 : (dc >> 24 & 7) << 16, gm = x ? 0 : (dc >> 27 & 7) << 16;
            const int W = cnt >> 14 & 1 ? 512 : 256, H_ = cnt >> 15 & 1 ? 512 : 256; const int hx = *(const u16 *)(const void *)(s->io[0] + (x ? 0x1000 : 0) + 0x10 + 4 * y) & (W - 1), vy = *(const u16 *)(const void *)(io + 0x12 + 4 * y) & (H_ - 1);
            for (int v = 0; v < H_; v++) for (int u = 0; u < W; u++) {
                const u32 at = gm + (cnt >> 8 & 31) * 0x800 + (u32)(((u >> 8) + (v >> 8) * (W >> 8)) * 0x800 + ((v & 255) >> 3) * 64 + ((u & 255) >> 3) * 2); u16 t; memcpy(&t, vram_engine_ptr(s, x, 0, at), 2);
                const int i = t >> 10 & 1 ? 7 - (u & 7) : u & 7, j = t >> 11 & 1 ? 7 - (v & 7) : v & 7; const u32 to = gx + (cnt >> 2 & 15) * 0x4000 + (t & 1023) * (cnt & 128 ? 64 : 32) + (u32)(cnt & 128 ? j * 8 + i : j * 4 + i / 2);
                u32 p = *vram_engine_ptr(s, x, 0, to); if (!(cnt & 128)) { p = i & 1 ? p >> 4 : p & 15; if (p) p += (t >> 12) * 16; }
                u16 c; memcpy(&c, s->pal + x * 0x400 + p * 2, 2); const int e = ((u - hx) & (W - 1)) == 0 || ((u - hx) & (W - 1)) == 255, q = ((v - vy) & (H_ - 1)) < 192;
                z[v * W + u] = e && q ? 0xFF00FFFF : p ? 0xFF000000 | (c & 31) << 3 | (c >> 5 & 31) << 11 | (c >> 10 & 31) << 19 : 0xFFFF00FF;
            }
            png_write(a, z, (u32)W, (u32)H_);
        }
        else if (sscanf(l, "clock %499s", a) == 1) { if (!rtc_option(s, "--rtc", a)) printf("clock YYYY-MM-DDTHH:MM:SS\n"); }       /* the machine's own; a game may read it only now and then */
        else if (!strncmp(l, "light", 5)) { const Mesh *m = hdgl_mesh(); printf("light: kept %u young %u ", m->nkv / 3, m->nyoung); printf("light: sun %.2f walls %.2f closed %.2f sky %.1f body %.2f, %u runs, up %.2f %.2f %.2f\n", m->fade, m->walls, m->closed, m->sky, m->body, m->nrun, m->up[0], m->up[1], m->up[2]); }
        else if (!strncmp(l, "why", 3)) {          /* what keeps runs from being one draw call */
            const Mesh *m = hdgl_mesh(); u32 c[12] = {0}, one[12] = {0}, big = 0, tris = m->ni / 3;
            for (u32 i = 1; i < m->nrun; i++) { const MeshRun *a = &m->run[i - 1], *b = &m->run[i];
                int d[10] = {a->tex != b->tex, a->attr >> 24 != b->attr >> 24, (a->attr & 0xFFFFFF) != (b->attr & 0xFFFFFF), 0, a->floor != b->floor, a->wrap != b->wrap, a->seam != b->seam, a->hidden != b->hidden, a->late != b->late || a->flat != b->flat, a->proj != b->proj || a->viewport != b->viewport}, n = 0;
                for (int k = 0; k < 10; k++) n += d[k]; for (int k = 0; k < 10; k++) { c[k] += d[k]; one[k] += d[k] && n == 1; } }
            static const char *const nm[10] = {"tex", "id", "attr", "lim", "floor", "wrap", "seam", "hidden", "late", "view"};
            printf("%u runs, %u triangles, %u corners:", m->nrun, tris, m->nv); for (int k = 0; k < 10; k++) printf(" %s %u (%u alone)", nm[k], c[k], one[k]); printf("\n"); (void)big;
        }
        else if (sscanf(l, "both %499s", a) == 1) for (x = 0; x < 2; x++) { snprintf(b, sizeof b, "%s_%d.png", a, x); hd(b, x); }       /* the pictures there are, both screens */
        else if (sscanf(l, "roam %d %d", &x, &y) == 2) {       /* N frames of random play, from the seed Y: how often something about the light or a shape changes at once */
            static const char *const mv[] = {"U", "U", "UE", "UW", "E", "W", "D", "Ua", "Ub", "a", "b", "r", "l", "Uy", "Ux", ""};
            srand((unsigned)y); memset(hd_moved, 0, sizeof hd_moved); mesh_flips = 0; u32 was[8] = {0}; float fade = 0; int swings = 0;
            for (int i = 0, k = 0; i < x; i++) {
                if (!k--) { s->keys = keys_of(mv[rand() % 16]); k = 5 + rand() % 50; }
                step(); draw(due);
                const Mesh *m = hdgl_mesh();
                if ((m->fade > 0) != (fade > 0) && i > 5) swings++;
                fade = m->fade;
                if (memcmp(was, hd_moved, sizeof was)) { if (i > 40) printf("  @%u: size %u %u up %u lost %u closed %u bodies %u sun %u unsure %u, fade %.2f, closed %.2f, sky %.0f\n", s->frame, hd_moved[0], hd_moved[1], hd_moved[2], hd_moved[3], hd_moved[4], hd_moved[5], hd_moved[6], hd_moved[7], m->fade, m->closed, m->sky); memcpy(was, hd_moved, sizeof was); }
            }
            s->keys = 0;
            printf("  roam: sun on or off %d times; faces to flat %u\n", swings, mesh_flips);
        }
        else if (!strncmp(l, "views", 5)) {        /* the viewports of the last list, and how many shapes each has */
            const Geo *g = hires_last_geo(h); u32 v[64]; int n[64], c = 0;
            for (u32 i = 0; i < g->npoly; i++) { int k = 0; while (k < c && v[k] != g->poly[i].viewport) k++; if (k == c) { if (c == 64) continue; v[c] = g->poly[i].viewport; n[c++] = 0; } n[k]++; }
            for (int k = 0; k < c; k++) printf("  %u,%u to %u,%u: %d\n", v[k] & 255, v[k] >> 8 & 255, v[k] >> 16 & 255, v[k] >> 24, n[k]); }
        else if (!strncmp(l, "runs", 4)) {
            const Mesh *m = hdgl_mesh();
            for (u32 i = 0; i < m->nrun; i++) { const MeshRun *q = &m->run[i]; const float *p = m->v[m->idx[q->first]].p; printf("  %u: mode %u alpha %u id %u attr %x%s%s floor %d flat %d seam %d tex %s %ux%u holes %d cut %d white %d, %u triangles at %.2f %.2f %.2f\n", i, q->attr >> 4 & 3, q->attr >> 16 & 31, q->attr >> 24 & 63, q->attr & 0xFFFF, q->late ? " late" : "", q->hidden ? " hidden" : "", q->floor, q->flat, q->seam, q->tex ? "yes" : "no", q->tex ? q->tex->w : 0, q->tex ? q->tex->h : 0, q->tex ? q->tex->holes : 0, q->tex ? q->tex->cutout : 0, q->tex ? q->tex->white : 0, q->count / 3, p[0], p[1], p[2]); }
        }
        else if (sscanf(l, "time %d", &x) == 1) {
            double m = 0, d = 0; const u32 idle = s->arm9.idle, given = s->arm9.given;
            for (int i = 0; i < x; i++) { double p = ms(); step(); double q = ms(); draw(due); double r = ms(); m += q - p; d += r - q; }
            int fps, pct; hires_info(h, &fps, &pct);
            printf("a frame of the machine %.2f ms, a picture %.2f ms; the game's 3D %d a second, %d%% followed; the game waits %.1f%% of its time, Load range %d\n", m / x, d / x, fps, pct, (s->arm9.idle - idle) * 100.0 / (s->arm9.given - given), hires_range(h));
        }
        else if (sscanf(l, "even %d", &x) == 1) {          /* N frames: the processor's time of this thread for the machine and for the picture, whose worst frames say how even it is, and what those had to make */
            extern u32 hd_tex_made; static float m[20000], d[20000]; double ma = 0, da = 0; if (x > 20000) x = 20000;
            struct { float v; u32 at, tex, runs, tri; } top[4] = {{0}}; struct { float v; u32 at; } slow[6] = {{0}};
            for (int i = 0; i < x; i++) {
                u32 was = hd_tex_made; double p = cpu_ms(); step(); double q = cpu_ms(); draw(due); double r = cpu_ms(); const Mesh *g = hdgl_mesh();
                m[i] = (float)(q - p); d[i] = (float)(r - q); ma += q - p; da += r - q;
                for (int k = 0; k < 6; k++) if (m[i] > slow[k].v) { memmove(slow + k + 1, slow + k, (size_t)(5 - k) * sizeof *slow); slow[k].v = m[i]; slow[k].at = s->frame; break; }
                for (int k = 0; k < 4; k++) if (d[i] > top[k].v) { memmove(top + k + 1, top + k, (size_t)(3 - k) * sizeof *top); top[k].v = d[i]; top[k].at = s->frame; top[k].tex = hd_tex_made - was; top[k].runs = g->nrun; top[k].tri = g->ni / 3; break; }
            }
            qsort(m, (size_t)x, 4, less); qsort(d, (size_t)x, 4, less);
            printf("machine %.2f ms, 9 of 10 below %.2f, 99 of 100 %.2f, worst %.2f; picture %.2f, %.2f, %.2f, %.2f; the machine's slowest", ma / x, m[x * 9 / 10], m[x * 99 / 100], m[x - 1], da / x, d[x * 9 / 10], d[x * 99 / 100], d[x - 1]);
            for (int k = 0; k < 6; k++) printf(" @%u %.1f", slow[k].at, slow[k].v); printf(";");
            for (int k = 0; k < 4; k++) printf(" @%u %.1f (%u textures, %u runs, %u triangles)", top[k].at, top[k].v, top[k].tex, top[k].runs, top[k].tri); printf("\n");
        }
        else if (sscanf(l, "seen %d %499s", &x, a) == 2) {     /* N frames: of each new 3D list how many shapes there are and how many of them the display shows, one line each in a file; and how many lists came */
            FILE *f = fopen(a, "w"); double t = 0, np = 0, nv = 0; int lists = 0; u32 last = 0; const double reach = 96.0 * o.view[0][0] / o.view[0][1];
            for (int i = 0; f && i < x; i++) {
                double p0 = cpu_ms(); step(); t += cpu_ms() - p0; draw(due); const Geo *g = hires_last_geo(h); u32 sum = 0, vis = 0; if (!g || !g->npoly) continue;
                for (u32 k = 0; k < g->nvtx; k++) sum = sum * 31 + (u32)g->vtx[k].x * 7 + (u32)g->vtx[k].y;
                if (sum == last) continue; last = sum; lists++;
                for (u32 k = 0; k < g->npoly; k++) { const GeoPoly *p = &g->poly[k]; double a_ = 1e9, b_ = -1e9, c_ = 1e9, d_ = -1e9; for (int v = 0; v < p->n; v++) { const GeoVtx *q = &g->vtx[p->first + v]; if (q->w <= 0) { a_ = 1e9; b_ = -1e9; break; } double X = 128.0 * q->x / q->w, Y = 96.0 * q->y / q->w; a_ = fmin(a_, X); b_ = fmax(b_, X); c_ = fmin(c_, Y); d_ = fmax(d_, Y); } vis += b_ > -reach && a_ < reach && d_ > -96 && c_ < 96; }
                np += g->npoly; nv += vis; fprintf(f, "%u %u %u\n", s->frame, g->npoly, vis);
            }
            if (f) fclose(f);
            printf("%d lists, %.0f shapes, %.0f seen, machine %.2f ms\n", lists, np / (lists ? lists : 1), nv / (lists ? lists : 1), t / x);
        }
        else if (sscanf(l, "chip %d", &x) == 1) {
            void (*say)(int) = (void (*)(int))dlsym(RTLD_DEFAULT, "nullgl_say"); int *each = (int *)dlsym(RTLD_DEFAULT, "nullgl_log"); y = 0; sscanf(l, "chip %*d %d", &y);
            if (!say || !each) printf("chip: only with the stand-in, LD_LIBRARY_PATH=build/nullgl\n");
            else { say(0); *each = y; for (int i = 0; i < x; i++) { step(); draw(due); for (int k = 0; k < 2; k++) { static u32 was[2]; if (!im[k].made || im[k].made != was[k]) paint(k); was[k] = im[k].made; } } say(x); *each = 0; }
        }
        else if (!strncmp(l, "warm", 4)) { double p = cpu_ms(); hires_warm(h); printf("the chip is ready after %.1f ms\n", cpu_ms() - p); }
        else if (!strncmp(l, "quit", 4)) break;
        printf("%s @%u (%.0f ms)\n", strtok(l, "\n"), s->frame, ms() - t0); fflush(stdout);
    }
    nds_shutdown(s); hd_stop();
    return 0;
}
