/* The remastered picture as hires.c makes it, on a scene with every kind of thing in it: textured, translucent and cut-out polygons, and 2D text and
 * windows over and under them. Against the DS's own picture; in a wide space; between two of the game's scenes; drawn ahead; under a screen
 * shader; with a texture of the player's; and with everything changing while the game runs on another thread.
 *   test_hd [folder for pictures] */
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
#include "../runtime/nds.h"
#include "../runtime/hires_gl.h"
#include "../runtime/hd_png.h"

static Nds *s;
static int bad;
extern int hires_whole;
#define CHECK(c, ...) do { if (!(c)) { printf("FAILED: " __VA_ARGS__); printf("\n"); bad = 1; } } while (0)
static void gx(u32 cmd, u32 v) { gpu3d_io_write(s, 0, 0x400 + 4 * cmd, 4, v); }
static void io16(u32 a, u16 v) { memcpy(&s->io[0][a], &v, 2); }
static void io32(u32 a, u32 v) { memcpy(&s->io[0][a], &v, 4); }
static u16 rgb(int r, int g, int b) { return (u16)(r | g << 5 | b << 10); }
static u32 rnd(void) { static u32 v = 12345; v = v * 1103515245 + 12345; return v >> 16; }
static s32 fx(double v) { return (s32)lrint(v * 4096); }
static void load(const double *m) { for (int i = 0; i < 16; i++) gx(0x16, (u32)fx(m[i])); }
static void vtx(double x, double y, double z) { gx(0x23, (u32)(u16)fx(x) | (u32)(u16)fx(y) << 16); gx(0x23, (u16)fx(z)); }
static void uv(double u, double v) { gx(0x22, (u32)(u16)(s16)lrint(u * 16) | (u32)(u16)(s16)lrint(v * 16) << 16); }
static void quad(const double p[4][3], const double t[4][2]) { for (int i = 0; i < 4; i++) { uv(t[i][0], t[i][1]); vtx(p[i][0], p[i][1], p[i][2]); } }

/* 64x64, 16 colours, at texture address n * 2048; its palette at n * 32 */
static u8 *texmem, *palmem;
static u32 texparam(int n, int clear, int rep) { return (u32)(n * 2048 / 8) | (rep ? 3u << 16 : 0) | 3u << 20 | 3u << 23 | 3u << 26 | (u32)clear << 29; }
static void put(int n, int x, int y, int c) { u8 *p = texmem + n * 2048 + (y * 64 + x) / 2; *p = (u8)(x & 1 ? (*p & 15) | c << 4 : (*p & 240) | c); }
static void pal(int n, int i, u16 c) { memcpy(palmem + n * 32 + i * 2, &c, 2); }

static void textures(void) {
    for (int i = 0; i < 16; i++) { pal(0, i, rgb(4 + i / 2, 12 + i, 3 + i / 4)); pal(1, i, rgb(8 + i, 7 + i, 6 + i * 3 / 4)); pal(3, i, rgb(3 + i / 3, 10 + i, 24 + i / 3)); }
    for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) {
        put(0, x, y, (int)((rnd() & 7) + (((x * 5 + y * 3) & 15) < 3 ? 6 : 1)));                      /* grass */
        int row = y / 16, bx = (x + (row & 1) * 16) & 31, edge = y % 16 < 2 || bx < 2;
        put(1, x, y, edge ? 1 : 8 + (int)(rnd() & 3) + (y % 16 < 4 || bx < 4 ? 3 : 0));                   /* bricks */
        put(3, x, y, 6 + (int)(4 * sin(x * .39) * cos(y * .39)) + (int)(rnd() & 1));                      /* water */
        double dx = x - 31.5, dy = y - 31.5, r = sqrt(dx * dx + dy * dy);                                   /* a face, clear around */
        int c = r > 29 ? 0 : r > 26 ? 1 : 2 + (dx - dy > 18);
        for (int e = -1; e < 2; e += 2) { double ex = dx - e * 10, ey = dy + 6; if (ex * ex / 25 + ey * ey / 64 < 1) c = 4; if (ex * ex / 6 + ey * ey / 30 < 1) c = 5; }
        if (fabs(dy - 12 + dx * dx / 40) < 1.6 && fabs(dx) < 14) c = 1;
        put(2, x, y, c);
    }
    static const u16 f[6] = {0, 0x1064, 0x229F, 0x15D8, 0x7FFF, 0x2800};
    for (int i = 0; i < 6; i++) pal(2, i, f[i]);
}

static int wiping;     /* a wipe over it, as games draw one: a disc that is hardly seen, a black sheet further off that goes round it by its number, and a red one where that one is */
static void wipe(void) {
    static const double one[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -.2, 0, 0, 0, -.5, 1};
    gx(0x10, 0); load(one); gx(0x10, 2); gx(0x15, 0); gx(0x2A, 0);
    for (int i = 0; i < 3; i++) {
        const double r = i ? 1 : .5, z = i ? -1 : 0, p[4][3] = {{-r, r, z}, {-r, -r, z}, {r, -r, z}, {r, r, z}}, t[4][2] = {{0, 0}, {0, 0}, {0, 0}, {0, 0}};
        static const u32 a[3] = {1u << 16 | 63u << 24, 30u << 16 | 63u << 24 | 0x800, 30u << 16 | 62u << 24 | 0x4000};
        gx(0x20, i == 2 ? 31 : 0); gx(0x29, a[i] | 0xC0); gx(0x40, 1); quad(p, t);
    }
}
static void scene(double turn) {
    double f = 1 / tan(.5), n = .25, z = 24, a = 4.0 / 3;
    const double proj[16] = {f / a, 0, 0, 0, 0, f, 0, 0, 0, 0, (n + z) / (n - z), -1, 0, 0, 2 * n * z / (n - z), 0};
    double c = cos(turn), q = sin(turn), tilt = .42, ct = cos(tilt), st = sin(tilt);
    const double view[16] = {c, st * q, -ct * q, 0, 0, ct, st, 0, q, -st * c, ct * c, 0, 0, -.3, -7, 1};
    gx(0x10, 0); load(proj); gx(0x10, 2); load(view); gx(0x60, 0xBFFF0000);
    gx(0x20, 0x7FFF);
    gx(0x29, 0x1F0000 | 0xC0 | 1u << 24);
    gx(0x2A, texparam(0, 0, 1)); gx(0x2B, 0); gx(0x40, 1);
    for (int x = -4; x < 4; x += 2) for (int y = -4; y < 4; y += 2) {
        const double p[4][3] = {{x, 0, y}, {x, 0, y + 2}, {x + 2, 0, y + 2}, {x + 2, 0, y}}, t[4][2] = {{0, 0}, {0, 64}, {64, 64}, {64, 0}};
        quad(p, t);
    }
    gx(0x29, 0x1F0000 | 0xC0 | 2u << 24); gx(0x2A, texparam(1, 0, 1)); gx(0x2B, 2);
    static const int side[5][4] = {{0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}, {4, 5, 6, 7}};
    for (int i = 0; i < 5; i++) {
        double p[4][3];
        const double t[4][2] = {{0, 64}, {64, 64}, {64, 0}, {0, 0}};
        for (int k = 0; k < 4; k++) { int v = side[i][k]; p[k][0] = (((v & 3) == 1 || (v & 3) == 2) ? 1 : -1) - 1.9; p[k][1] = v > 3 ? 2 : 0; p[k][2] = (v & 2 ? -1 : 1) - .6; }
        static const u16 shade[5] = {0x6F7B, 0x4A52, 0x3DEF, 0x5AD6, 0x7FFF};
        gx(0x20, shade[i]); quad(p, t);
    }
    gx(0x20, 0x7FFF);
    gx(0x29, 0x1F0000 | 0xC0 | 3u << 24); gx(0x2A, texparam(2, 1, 0)); gx(0x2B, 4);
    { const double p[4][3] = {{.4, 0, 1.4}, {2.8, 0, 1.4}, {2.8, 2.4, 1.4}, {.4, 2.4, 1.4}}, t[4][2] = {{0, 64}, {64, 64}, {64, 0}, {0, 0}}; quad(p, t); }
    gx(0x29, 0x120000 | 0xC0 | 4u << 24); gx(0x2A, texparam(3, 0, 1)); gx(0x2B, 6);
    { const double p[4][3] = {{-4, .35, 2}, {-4, .35, 4}, {4, .35, 4}, {4, .35, 2}}, t[4][2] = {{0, 0}, {0, 64}, {256, 64}, {256, 0}}; quad(p, t); }
    if (wiping) wipe();
    gx(0x41, 0); gx(0x50, 0);
}

/* text over the 3D (BG1), a sky behind it (BG2), and the same tiles on the lower screen */
static void layers(void) {
    static const char *glyph[8] = {"..####..", ".##..##.", "##....##", "##....##", "########", "##....##", "##....##", "........"};
    for (int e = 0; e < 2; e++) {
        u8 *bank = s->vram + (e ? 0x40000 : 0x80000);
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
            if (glyph[y][x] == '#') bank[32 + y * 4 + x / 2] |= (u8)(x & 1 ? 0x10 : 1);
            bank[64 + y * 4 + x / 2] |= (u8)((x ^ y) & 4 ? (x & 1 ? 0x20 : 2) : (x & 1 ? 0x30 : 3));
        }
        for (int i = 0; i < 1024; i++) {
            u16 text = (i / 32 == 1 || i / 32 == 20) && i % 32 > 1 && i % 32 < 12 ? 1 : 0, sky = 0x1002;
            memcpy(bank + 0x800 + i * 2, &text, 2); memcpy(bank + 0x1000 + i * 2, &sky, 2);
        }
        u16 *p = (u16 *)(s->pal + e * 0x400);
        p[0] = rgb(2, 3, 8); p[1] = rgb(31, 31, 20); p[18] = rgb(14, 20, 30); p[19] = rgb(17, 23, 31);
        u32 b = e ? 0x1000u : 0;
        io16(b + 0x0A, 1 << 8); io16(b + 0x0C, 2 << 8 | 3); io16(b + 8, 1);
        io32(b, e ? 0x10600 : 0x10708);
    }
}


static Hires *h;
static s64 due = 1000000000;
#define FR 16715114LL
static const char *dir;
static void frame(double turn) { if (turn > -100) scene(turn); due += FR; hires_time(h, due); nds_run_frame(s); }
static u64 fb_hash(void) { u64 x = 1; for (int i = 0; i < 2 * SCREEN_W * SCREEN_H; i++) x = (x ^ s->fb[i >= SCREEN_W * SCREEN_H][i % (SCREEN_W * SCREEN_H)]) * 0x100000001B3ull; return x; }
static u32 px[1920 * 1080], other[1920 * 1080];
static int paint(int k, HiresImage im, int w, int hh, int effect, u32 *to) {
    HiresPaint p = {.screen = k, .remastered = im.gpu == 2, .px = im.px, .scale = im.scale, .size = im.scale, .fit = 1, .effect = effect, .strength = 1, .w = w, .h = hh, .out = to, .stride = w};
    return hires_paint(h, &p);
}
static void keep(const char *name, const u32 *p, int w, int hh) { char f[300]; if (!dir) return; snprintf(f, sizeof f, "%s/%s.png", dir, name); png_write(f, p, (u32)w, (u32)hh); }
/* the picture of 1024 x 768 against the DS's: the mean difference and the biggest */
static double off_by(int k, int *worst) {
    double sum = 0; *worst = 0;
    for (int y = 0; y < 192; y++) for (int x = 0; x < 256; x++) for (int c = 0; c < 3; c++) {
        int a = 0, d = (int)(s->fb[k][y * 256 + x] >> (16 - 8 * c) & 255);
        for (int j = 0; j < 16; j++) a += (int)(px[(y * 4 + j / 4) * 1024 + x * 4 + j % 4] >> 8 * c & 255);
        d = abs(d - a / 16);
        if (d > *worst) *worst = d;
        sum += d;
    }
    return sum / (256 * 192 * 3);
}
static double apart(const u32 *a, const u32 *b, int n) { double d = 0; for (int i = 0; i < n; i++) for (int c = 0; c < 24; c += 8) d += abs((int)(a[i] >> c & 255) - (int)(b[i] >> c & 255)); return d / n / 3; }
static _Atomic int playing;
/* until enough pictures were drawn, however slow the chip is */
static void *play(void *n) { for (int i = 0; playing; i++) { for (int k = 0; k < 4; k++) pal(k, 3 + i % 8, (u16)(rnd() & 0x7FFF)); hires_remaster(s, i % 50 < 40); frame(i % 2 ? -1000 : i * .02); usleep(300); } return n; }

int main(int argc, char **argv) {
    static u8 rom[0x200] = "HDTEST";
    s = nds_create(rom, sizeof rom);
    s->arm9.stop = s->arm7.stop = 1;
    /* bank A texture, E texture palette, F and C backgrounds of A and B */
    s->powcnt1 = 0x820F;
    s->vramcnt[0] = 0x83; s->vramcnt[4] = 0x83; s->vramcnt[2] = 0x84; s->vramcnt[3] = 0; s->vramcnt[5] = 0x81;
    nds_remap(s);
    texmem = s->vram; palmem = s->vram + 0x80000;
    { extern u8 *vram_texslot[4], *vram_texpal[8]; texmem = vram_texslot[0]; palmem = vram_texpal[0]; }
    CHECK(texmem && palmem, "texture memory is not mapped");
    if (bad) return 1;
    textures();
    { extern u8 *const *vram_engine_table(int, int, u32 *); u32 m; u8 *a = vram_engine_table(0, 0, &m)[0], *b = vram_engine_table(1, 0, &m)[0];
      CHECK(a && b, "background memory is not mapped"); if (bad) return 1;
      layers();
      /* layers() wrote to plain offsets: move its work to where the banks are */
      memmove(a, s->vram + 0x80000, 0); if (a != s->vram + 0x80000) { u8 t[0x1800]; memcpy(t, s->vram + 0x40000, sizeof t); memcpy(a, t, sizeof t); if (b != s->vram + 0x40000) memcpy(b, t, sizeof t); }
      textures(); }
    gpu3d_io_write(s, 0, 0x60, 2, 1 | 8 | 0x10);
    { u32 v = 0x3F000000; gpu3d_io_write(s, 0, 0x350, 4, v); gpu3d_io_write(s, 0, 0x354, 2, 0x7FFF); }

    dir = argc > 1 ? argv[1] : 0;
    hires_whole = 1;                /* the DS's own picture is looked at, too */
    u64 plain[4];
    h = hires_create(2);
    frame(.7);                      /* a scene shows in the frame after the one it is sent in: go round once first */
    for (int i = 0; i < 4; i++) { frame(.4 + i * .1); plain[i] = fb_hash(); }
    mkdir("build/hd_tex", 0755);
    if (system("rm -f build/hd_tex/*")) {}
    hd_set_dir("build/hd_tex");
    HiresOptions o = {.scale = 1, .gpu = 1, .remaster = 1, .view = {{1024, 768}, {1024, 768}}};
    hd_profile("", &o.hd);
    o.hd.scale = 2; o.hd.textures = HD_TEX_ORIGINAL;
    HiresImage im[2];
    hires_attach(s, h); hires_remaster(s, 1);
    int worst;
    for (int i = 0; i < 3; i++) frame(.4);
    hires_draw(h, due, &o, im);
    if (hires_remastered(h) < 0) { printf("no OpenGL ES 3 here: the remastered picture is not tested\n"); return bad; }

    /* mostly nobody looks at the DS's own, and it is not made; asked for, it is there in the next frame */
    hires_whole = 0; frame(.7); frame(.5); CHECK(hires_bare(h) && fb_hash() != plain[1], "the DS's own picture is made for nobody");
    hires_all(h); frame(.5); CHECK(!hires_bare(h) && fb_hash() == plain[1], "the DS's own picture was asked for and is not there");
    hires_whole = 1;
    /* against the DS's own */
    for (int k = 0; k < 2; k++) {
        if (k) { o.hd.textures = HD_TEX_PAINTED; o.hd.smooth2d = o.hd.shading = o.hd.shadows = o.hd.round = o.hd.wide = 1; o.hd.scale = 4; }
        frame(.7);
        for (int i = 0; i < 4; i++) { frame(.4 + i * .1); CHECK(fb_hash() == plain[i], "the DS's own picture changed (frame %d)", i); hires_draw(h, due, &o, im); }
        CHECK(im[0].gpu == 2 && im[1].gpu == (k ? 2 : 0), "the picture is not a remastered one (%d %d)", im[0].gpu, im[1].gpu);
        CHECK(paint(0, im[0], 1024, 768, 0, px), "no picture of the 3D screen");
        double mean = off_by(0, &worst);
        CHECK(mean < (k ? 25 : 9), "the 3D screen is off by %.1f on average", mean);
        printf("%s: 3D screen off by %.2f on average", k ? "everything on" : "nothing added", mean);
        keep(k ? "hd_all" : "hd_plain", px, 1024, 768);
        CHECK(paint(1, im[1], 1024, 768, 0, px), "no picture of the 2D screen");
        mean = off_by(1, &worst);
        CHECK(k ? mean < 6 : worst <= 1, "the 2D screen differs by %d", worst);
        printf(", 2D screen by %d at most\n", worst);
    }
    /* in a wide space: more of the scene at the sides, the middle as it was; the 2D screen has black there, whoever painted it */
    CHECK(paint(0, im[0], 1024, 768, 0, other), "no picture");
    for (int i = 0; i < 2; i++) { o.view[i][0] = 1360; o.view[i][1] = 768; }
    for (int i = 0; i < 60; i++) frame(.7);
    hires_draw(h, due, &o, im); paint(0, im[0], 1360, 768, 0, px);
    { double side = 0; gpu3d_io_write(s, 0, 0x350, 4, 0x3F1F0000 | 0x4210);       /* solid behind everything: no flat picture reaches the edge */
      for (int i = 0; i < 60; i++) { frame(.7); hires_draw(h, due, &o, im); }
      paint(0, im[0], 1360, 768, 0, px); for (int y = 100; y < 700; y++) for (int x = 0; x < 100; x++) side += (px[y * 1360 + x] & 0xFFFFFF) != 0; int wide = side > 100 * 600 * .9; CHECK(wide, "in a wide space the 3D does not go on at the sides"); if (wide) printf("in a wide space the 3D goes on at the sides\n"); keep("hd_wide", px, 1360, 768); }
    for (int k = 0; k < 2; k++) {       /* the 2D screen's pattern goes on at the sides, or it is black there when that is off */
        o.hd.wide = !k; hires_draw(h, due, &o, im);
        CHECK(paint(1, im[1], 1360, 768, 0, px), "no 2D screen in a wide space");
        int side = 0, lit = 0;
        for (int y = 0; y < 768; y++) for (int x = 0; x < 1360; x++) { int on = (px[y * 1360 + x] & 0xFFFFFF) != 0; if (x < 166 || x > 1193) side += on; else lit += on; }
        CHECK((k ? !side : side > 166 * 2 * 768 * .98) && lit > 500000, "the 2D screen in a wide space: %d at the sides, %d in the middle", side, lit);
        keep(k ? "hd_2d_off" : "hd_2d_wide", px, 1360, 768);
    }
    o.hd.wide = 1;
    /* a menu opens over the 3D (BG2 before it, over the whole screen), and then the 3D goes: the picture keeps its shape, and the menu's pattern fills the sides */
    { u16 bg2; memcpy(&bg2, &s->io[0][0x0C], 2);
      for (int i = 0; i < 90; i++) {
        if (i == 10) io16(0x0C, (u16)(bg2 & ~3)), io16(0x08, 1);          /* the menu */
        if (i == 40) io32(0, 0x10600);                                    /* no 3D behind it any more */
        if (i == 70) { io32(0, 0x10708); io16(0x0C, bg2); }
        frame(.7); hires_draw(h, due, &o, im); paint(0, im[0], 1360, 768, 0, px);
        CHECK(im[0].gpu == 2 && hires_across(h, 0) == 1, "picture %d is not a wide one", i);
        if (i == 30 || i == 65) { u64 a = 0, b = 0; for (int y = 200; y < 600; y++) for (int x = 0; x < 160; x++) { a += px[y * 1360 + x] & 255; b += px[y * 1360 + 600 + x] & 255; }
          CHECK(a * 10 > b * 9 && b * 10 > a * 9, "the menu does not go on at the sides (%.0f, %.0f)", (double)a / 64000, (double)b / 64000); }
      } }
    /* a game asks whether a box is in view: one beside the DS's screen is, in a wide picture */
    { const double one[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; int seen[2][3];
      for (int k = 0; k < 2; k++) {
        o.hd.wide = !k; frame(.7); hires_draw(h, due, &o, im); frame(.7);
        gx(0x10, 0); load(one); gx(0x10, 2); load(one);
        static const double at[3] = {.5, 1.15, 1.9};
        for (int i = 0; i < 3; i++) { gx(0x70, (u32)(u16)fx(at[i]) | (u32)(u16)fx(-.05) << 16); gx(0x70, (u32)(u16)fx(-.05) | (u32)(u16)fx(.1) << 16); gx(0x70, (u32)(u16)fx(.1) | (u32)(u16)fx(.1) << 16); s->time += 100000; u32 v = 0; gpu3d_io_read(s, 0, 0x600, 4, &v); seen[k][i] = (int)(v >> 1 & 1); }
      }
      CHECK(seen[0][0] && seen[0][1] && !seen[0][2] && seen[1][0] && !seen[1][1] && !seen[1][2], "boxes in view: %d %d %d wide, %d %d %d as the DS", seen[0][0], seen[0][1], seen[0][2], seen[1][0], seen[1][1], seen[1][2]);
      o.hd.wide = 1; }
    for (int i = 0; i < 20; i++) { frame(.7); hires_draw(h, due, &o, im); }
    /* the filters and every shader over it */
    paint(0, im[0], 1360, 768, 0, other);
    for (int e = 1; e < EF_OWN; e++) { CHECK(paint(0, im[0], 1360, 768, e, px) && apart(px, other, 1360 * 768) > .5, "shader %d does nothing: %s", e, hires_effect_error(h)); char nm[40]; snprintf(nm, sizeof nm, "hd_shader%d", e); keep(nm, px, 1360, 768); }
    hires_own_effect(h, "vec3 effect(vec2 uv) { return at(uv).bgr; }");
    CHECK(paint(0, im[0], 1360, 768, EF_OWN, px) && apart(px, other, 1360 * 768) > .5, "the player's own shader does nothing: %s", hires_effect_error(h));

    /* a scene every second frame: moments between them, evenly on the way */
    o.view[0][0] = o.view[1][0] = 1024; o.hd.wide = 0; o.hd.smooth2d = 0; o.hd.scale = 2; o.smooth = 120;
    int news = 0, still = 0; double most = 0, all = 0;
    for (int i = 0; i < 40; i++) {
        frame(i % 2 ? -1000 : .4 + i * .01);
        for (int k = 0; k < 2; k++) {
            int fresh = hires_draw(h, due + k * FR / 2, &o, im);
            CHECK(im[0].gpu == 2, "a moment is not remastered");
            paint(0, im[0], 1024, 768, 0, px);
            if (i > 20) { double d = apart(px, other, 1024 * 768); if (fresh) { news++; all += d; if (d > most) most = d; if (d < .02) still++; } }
            memcpy(other, px, 1024 * 768 * 4);
        }
    }
    int fps, pct; hires_info(h, &fps, &pct);
    CHECK(news >= 34 && !still && most < all / news * 2.2 && fps == 30 && pct > 90, "in-between frames: %d new, %d still, %.2f each and %.2f at most, %d fps, %d%% followed", news, still, all / news, most, fps, pct);
    printf("in-between frames: %d pictures from 9 scenes, each differs from the last by %.2f, at most %.2f; %d%% followed\n", news, all / news, most, pct);
    o.smooth = 0;

    /* drawn ahead, and kept: the same picture as one drawn afresh */
    { int ahead = 0; double worst2 = 0; o.hd.shadows = 0;
      for (int i = 0; i < 24; i++) {
        frame(i % 3 ? -1000 : .4 + i * .02);
        hires_draw(h, due, &o, im); paint(0, im[0], 1024, 768, 0, px);
        if (i > 3) {
            HiresOptions p = o; p.hd.scale = 3; hires_draw(h, due, &p, im); hires_draw(h, due, &o, im); paint(0, im[0], 1024, 768, 0, other);
            double d = apart(px, other, 1024 * 768); if (d > worst2) worst2 = d;
        }
        ahead += hires_ahead(h, &o);
      }
      CHECK(ahead >= 6 && ahead <= 10 && worst2 == 0, "drawn ahead %d times, off by %.3f", ahead, worst2);
      printf("the 3D is drawn ahead %d times in 24 frames, and is always the right one\n", ahead); }

    /* changing to the DS's way and back while the game goes on */
    for (int i = 0; i < 24; i++) { int on = i / 6 & 1; o.remaster = on; o.scale = 2; hires_remaster(s, on); frame(.4 + i * .01); hires_draw(h, due, &o, im); if (i % 6 > 2) CHECK(on ? im[0].gpu == 2 : im[0].scale == 2 && im[0].gpu != 2, "frame %d after a change: scale %d, chip %d", i, im[0].scale, im[0].gpu); }
    o.remaster = 1; o.scale = 1; hires_remaster(s, 1);

    /* a long strip with all steps of a walk, 32 x 512: every part of it is there when it is painted, the last ones too */
    for (int far = 0; far < 2; far++) { const double one[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, z = far; int off = 0;        /* far: just on the last plane, where films are shown */
      for (int i = 0; i < 8192; i++) texmem[0x4000 + i] = i < 4096 ? 0x11 : 0x22;
      pal(8, 1, rgb(31, 0, 0)); pal(8, 2, rgb(0, 31, 0));
      o.hd.textures = HD_TEX_PAINTED; o.hd.shading = o.hd.shadows = 0;
      for (int f = 0; f < 3; f++) {
        gx(0x10, 0); load(one); gx(0x10, 2); load(one); gx(0x60, 0xBFFF0000); gx(0x20, 0x7FFF); gx(0x29, 0x1F0000 | 0xC0 | 5u << 24);
        gx(0x2A, 0x4000 / 8 | 2u << 20 | 6u << 23 | 3u << 26); gx(0x2B, 16); gx(0x40, 1);
        const double p[4][3] = {{-1, -1, z}, {1, -1, z}, {1, 1, z}, {-1, 1, z}}, t[4][2] = {{0, 510}, {32, 510}, {32, 260}, {0, 260}}; quad(p, t);
        gx(0x41, 0); gx(0x50, 0); frame(-1000); hires_draw(h, due, &o, im);
      }
      paint(0, im[0], 1024, 768, 0, px);
      for (int y = 300; y < 600; y++) for (int x = 600; x < 1000; x++) off += (px[y * 1024 + x] & 255) > 40 || (px[y * 1024 + x] >> 8 & 255) < 200;
      CHECK(off < 1200, "%s (%d of 120000 pixels are wrong)", far ? "what lies on the last plane is left out" : "a long texture is not painted to its end", off);
      printf("a long texture: %d of 120000 pixels wrong\n", off); }

    /* a texture painted over by hand: the bricks in one colour. The folder is read when it is set */
    { extern u64 hd_tex_key(u32 tex, u32 pltt);
      static u32 red[128 * 128];
      char name[100];
      for (int i = 0; i < 128 * 128; i++) red[i] = 0xFF0000FFu;
      snprintf(name, sizeof name, "build/hd_tex/%016llx.png", (unsigned long long)hd_tex_key(texparam(1, 0, 1), 2));
      png_write(name, red, 128, 128);
      hd_set_dir("build/hd_tex");
      o.hd.textures = HD_TEX_SMOOTH;
      for (int i = 0; i < 4; i++) { frame(.7); hires_draw(h, due, &o, im); }
      paint(0, im[0], 1024, 768, 0, px);
      int n = 0;
      for (int i = 0; i < 1024 * 768; i++) n += (px[i] & 0xFFFF00) == 0 && (px[i] & 255) > 60;
      CHECK(n > 50000, "the texture painted by hand is not used (%d red pixels)", n); }

    /* a wipe made of sheets: "equal" depth is that to both sides, so that it is not inside out */
    { static u32 was[1024 * 768]; const int in[2] = {384 * 1024 + 512, 300 * 1024 + 400}, out_ = 30 * 1024 + 30;
      o.view[0][0] = 1024; o.view[0][1] = 768; o.hd.wide = 0;
      for (int i = 0; i < 3; i++) frame(.4);
      hires_draw(h, due, &o, im); paint(0, im[0], 1024, 768, 0, was);
      wiping = 1; for (int i = 0; i < 3; i++) frame(.4);
      hires_draw(h, due, &o, im); paint(0, im[0], 1024, 768, 0, px); keep("hd_wipe", px, 1024, 768);
      for (int i = 0; i < 2; i++) CHECK(apart(&px[in[i]], &was[in[i]], 1) < 30, "a wipe hides what is inside it: %06x, not %06x", px[in[i]] & 0xFFFFFF, was[in[i]] & 0xFFFFFF);
      CHECK((px[out_] & 255) > 200 && (px[out_] >> 8 & 255) < 40, "a wipe does not have its colour outside: %06x", px[out_] & 0xFFFFFF);
      wiping = 0; for (int i = 0; i < 3; i++) frame(.4); }

    /* the machine and the picture on threads of their own, everything changing */
    { int pics = 0; pthread_t th; playing = 1; pthread_create(&th, 0, play, 0);
      for (int i = 0; i < 400 && pics < 40; i++) {
        o.hd.scale = 1 + i / 5 % 4; o.hd.textures = i / 7 % 3; o.hd.smooth2d = i & 1; o.hd.shading = i >> 1 & 1; o.hd.shadows = i >> 2 & 1; o.hd.round = i >> 3 & 1; o.hd.wide = i >> 4 & 1; o.smooth = i / 20 % 3 * 60; o.remaster = i % 23 != 0;
        o.view[0][0] = 480 + i % 5 * 60; o.view[0][1] = o.view[1][1] = 300; o.view[1][0] = i % 3 ? 400 : 0;
        s64 now = 1000000000 + (s64)i * FR;
        pics += hires_draw(h, now, &o, im); hires_ahead(h, &o);
        for (int k = 0; k < 2; k++) if (im[k].px || im[k].gpu) paint(k, im[k], 600, 300, i % 8, px);
      }
      playing = 0; pthread_join(th, 0);
      CHECK(pics >= 40 && hires_remastered(h) > 0, "%d pictures from a running game", pics);
      printf("%d pictures while the game ran on another thread\n", pics); }
    hd_stop();
    FILE *l = popen("ls build/hd_tex/*-painted.png", "r");
    char path[256], one[256] = "";
    int files = 0; u32 w = 0, hh = 0;
    while (l && fgets(path, sizeof path, l)) { path[strcspn(path, "\n")] = 0; strcpy(one, path); files++; }
    if (l) pclose(l);
    u32 *p = png_read(one, &w, &hh, 4096);
    CHECK(files >= 4 && p && w == 256 && hh == 256, "%d texture files, the last %ux%u", files, w, hh);
    if (!bad) printf("ok: the remastered picture agrees with the DS's own, which it leaves as it was\n");
    return bad;
}
