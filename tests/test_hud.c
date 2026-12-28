/* A HUD's pieces go to the edges of a wider display (hd_hud.c), and what comes of it in the notes (gpu2d.c) and the picture. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../runtime/nds.h"
#include "../runtime/hires_gl.h"
#include "../runtime/hd_int.h"
#include "../runtime/hd_hud.h"
static int bad;
#define CHECK(c, ...) do { if (!(c)) { printf("FAILED: " __VA_ARGS__); printf("\n"); bad = 1; } } while (0)
extern void hdgl_hud(const HdHud *U, int e, int out, HdRec rec[192][256], HdRec beside[192][2 * SIDE]);

static HudPiece p[HUD_PIECES]; static int n; static HudScene c;
static void put(int x, int y, int w, int h, u32 kind) { p[n++] = (HudPiece){(s16)x, (s16)y, (s16)w, (s16)h, kind, 0}; }
static void show(void) { c.frame++; hud_decide(p, n, &c); }
static void start(void) { hud_forget(); c = (HudScene){.frame = c.frame + 1000, .world = 1}; n = 0; }
/* a coin with three digits at x, y */
static void counter(int x, int y, int count) { put(x, y, 16, 16, 100); for (int i = 0; i < 3; i++) put(x + 18 + 8 * i, y, 8, 16, 200 + (u32)(count >> i & 7)); }
static int all(int from, int to, int want) { for (int i = from; i < to; i++) if (p[i].to != want) return 0; return 1; }

static void decisions(void) {
    /* a counter at the left, a clock at the right, a title in the middle, a bar all across */
    start(); for (int f = 0; f < 200; f++) { n = 0; counter(13, 2, f / 5); put(202, 2, 16, 16, 300); put(218, 2, 24, 16, 301); put(100, 60, 64, 32, 400); show(); CHECK(all(0, 4, -1) && all(4, 6, 1) && !p[6].to, "counter, clock and title in frame %d: %d %d %d", f, p[0].to, p[4].to, p[6].to); }
    /* it blinks, and is away for a second */
    for (int f = 0; f < 90; f++) { n = 0; if (f / 8 & 1) counter(13, 2, 9); show(); CHECK(all(0, n, -1), "a counter that blinks (frame %d)", f); }
    for (int f = 0; f < 70; f++) { n = 0; show(); }
    /* and slides out, and in again from the edge */
    for (int f = 0; f < 60; f++) { n = 0; counter(13 - 3 * (f < 30 ? f : 60 - f), 2, 9); show(); CHECK(all(0, n, -1), "a counter that slides (frame %d)", f); }
    /* someone walks past it, near enough to touch, and through the middle */
    for (int f = 0; f < 200; f++) { n = 0; counter(13, 2, 9); put(200 - f, 14, 16, 16, 500); show(); CHECK(all(0, 4, -1) && !p[4].to, "someone walks past a counter (frame %d: %d %d)", f, p[0].to, p[4].to); }
    /* a menu opens over it all */
    for (int f = 0; f < 60; f++) { n = 0; counter(13, 2, 9); for (int i = 0; i < 24; i++) put(64 + i % 4 * 32, 40 + i / 4 * 16, 32, 16, 600 + (u32)i); put(4, 170, 16, 16, 700); c.closed = 1; show(); CHECK(all(0, 4, -1) && all(4, n, 0), "a menu before a counter (frame %d)", f); }
    c.closed = 0;
    /* text from edge to edge, in letters with gaps; a list */
    start(); for (int f = 0; f < 40; f++) { n = 0; for (int i = 0; i < 15; i++) put(10 + 16 * i, 160, 8, 16, 800 + (u32)i); show(); CHECK(all(0, n, 0), "a line of text (frame %d)", f); }
    start(); for (int f = 0; f < 40; f++) { n = 0; for (int i = 0; i < 3; i++) for (int k = 0; k < 8; k++) put(8 + k * 32, 20 + 40 * i, 16, 16, 800 + (u32)k); show(); CHECK(all(0, n, 0), "rows of icons (frame %d)", f); }
    /* it stood where it was: no jump until it cannot be seen */
    start(); c.closed = 1; for (int f = 0; f < 60; f++) { n = 0; counter(13, 2, 9); show(); }
    c.closed = 0; for (int f = 0; f < 60; f++) { n = 0; counter(13, 2, 9); show(); CHECK(all(0, 4, 0), "a counter jumps in the middle of play (frame %d)", f); }
    c.dark = 1; n = 0; counter(13, 2, 9); show(); c.dark = 0; for (int f = 0; f < 30; f++) { n = 0; counter(13, 2, 9); show(); CHECK(all(0, 4, -1), "a counter after the dark"); }
    /* names with bars of life that the edges cut, one of them just above a bar of text: they go, and slide in from there; a wide thing in one piece does not, nor a counter */
    start(); for (int f = 0; f < 90; f++) {
        n = 0; const int in = f < 32 ? (32 - f) * 4 : 0; c.closed = 2;
        put(-4 - in, 24, 64, 32, 900); put(60 - in, 24, 64, 32, 901); put(36 - in, 39, 32, 8, 902); put(136 + in, 104, 64, 32, 903); put(200 + in, 104, 64, 32, 904); put(192 + in, 133, 32, 8, 905);
        put(-4, 144, 264, 48, 906); put(196, 60, 64, 20, 907); counter(13, 2, 9); show();
        CHECK(all(0, 3, -1) && all(3, 6, 1) && all(6, n, 0), "bars of life over a bar of text (frame %d: %d %d)", f, p[0].to, p[3].to);
    }
    c.closed = 0;
    /* 2D only: what stands still while the layers move is known the next time */
    start(); c.world = 0; for (int f = 0; f < 100; f++) { n = 0; counter(13, 2, 9); put(230 - f, 100, 16, 16, 501); c.moves = 1; show(); CHECK(all(0, 5, 0), "nothing is known yet (frame %d)", f); }
    c.moves = 0; for (int f = 0; f < 150; f++) { n = 0; show(); }
    for (int f = 0; f < 60; f++) { n = 0; counter(13, 2, 5); put(235, 100, 16, 16, 501); show(); CHECK(all(0, 4, -1) && !p[4].to, "a counter known from before (frame %d)", f); }
    printf("decisions: a counter, a clock, blinking, sliding, passers-by, menus, text, the dark\n");
}

static void moving(void) {
    static HdHud u; static HdRec rec[192][256], wing[192][2 * SIDE];
    u.on[10] = 1; u.px[10][0][20] = (HdRec){0x1234, 0, 4, 0, 1, HD_FX}; u.px[10][0][60] = (HdRec){0x1111, 0x2222, 4, 1, 2, HD_FX}; u.px[10][1][HUD_WIDE - 5] = (HdRec){0x4321, 0, 4, 0, 1, HD_FX};
    for (int x = 0; x < 256; x++) rec[10][x] = (HdRec){0x7C00, 0x001F, 2, 5, 0, HD_SOLID3D};
    for (int x = 0; x < 2 * SIDE; x++) wing[10][x] = (HdRec){0x03E0, 0, 3, 5, 1, 0};
    hdgl_hud(&u, 0, 42, rec, wing);
    const HdRec *a = &wing[10][SIDE + 20 - 42], *b = &rec[10][60 - 42], *d = &wing[10][SIDE + 251 + 42 - 256];
    CHECK(a->c1 == 0x1234 && a->c2 == 0x03E0 && a->id2 == 3 && a->pos3d == 3 && a->fl == HD_FX, "a piece beside the screen: %x %x %d %x", a->c1, a->c2, a->pos3d, a->fl);
    CHECK(b->c1 == 0x1111 && b->c2 == 0x2222 && b->pos3d == 3 && b->fl == (HD_FX | HD_SOLID3D), "a piece of two layers: %x %x %d %x", b->c1, b->c2, b->pos3d, b->fl);
    CHECK(d->c1 == 0x4321, "a piece at the right"); CHECK(rec[10][20].c1 == 0x7C00, "nothing stays where it was");
    /* a box in layer 2, before the piece, covers it where it is shown; the 3D and layer 1 do not */
    u.over[10] = 1 << 2; for (int x = 0; x < 256; x++) rec[10][x] = (HdRec){0x7C00, 0x001F, x & 1 ? 1 : 2, 5, 1, 0};
    u.px[10][0][61] = u.px[10][0][60]; hdgl_hud(&u, 0, 42, rec, wing);
    CHECK(rec[10][18].c1 == 0x7C00 && rec[10][19].c1 == 0x1111, "what a box covers: %x %x", rec[10][18].c1, rec[10][19].c1);
}

/* a machine with a map that scrolls behind a panel in a layer of its own, and a sprite on the panel */
static Nds *s; static Hires *h; static s64 due = 1000000000;
static void io16(u32 a, u16 v) { memcpy(&s->io[0][a], &v, 2); }
static void half(u8 *to, u32 at, u16 v) { memcpy(to + at, &v, 2); }
static u32 px[1366 * 768];
static HiresOptions o = {.scale = 1, .gpu = 1, .remaster = 1, .view = {{1366, 768}, {0, 0}}};
static int cover;               /* a box of two large sprites before the panel: 1 over all of it, 2 over its lower rim */
static int picture(int scroll, int shown) {
    HiresImage im[2];
    io16(0x18, (u16)scroll); io16(2, 0); { u32 d = 0x11010 | 0x400 | (shown ? 0x200 : 0); memcpy(&s->io[0][0], &d, 4); }
    half(s->oam, 0, shown ? 12 : 0x200); half(s->oam, 2, 16); half(s->oam, 4, 1);
    for (u32 k = 0; k < 2; k++) { half(s->oam, 8 * (100 + k), cover ? cover == 1 ? 0 : 22 : 0x200); half(s->oam, 8 * (100 + k) + 2, (u16)(4 + 64 * k) | 0xC000); half(s->oam, 8 * (100 + k) + 4, 64); }
    { static u8 was[16]; if (cover) { memcpy(was, s->oam, 8); half(s->oam, 0, 0x200); memcpy(s->oam + 8 * 110, was, 8); } else half(s->oam, 8 * 110, 0x200); }      /* the box is before the panel's own sprite too */
    due += 16715114; hires_time(h, due); hires_remaster(s, 1); hires_all(h); nds_run_frame(s);
    hires_draw(h, due, &o, im);
    if (im[0].gpu != 2) return 0;
    HiresPaint q = {.screen = 0, .remastered = 1, .scale = 4, .size = 4, .fit = 1, .strength = 1, .w = 1366, .h = 768, .out = px, .stride = 1366};
    return hires_paint(h, &q);
}
/* the colour at a DS pixel, by columns from the DS's own left edge: R 1, G 2, B 4 */
static int at(int x, int y) { const u32 v = px[(y * 4 + 2) * 1366 + (int)((x + 128 + 42.7) * 4 - 128 * 4) + 2]; return ((v & 255) > 128) | ((v >> 8 & 255) > 128) << 1 | ((v >> 16 & 255) > 128) << 2; }
static void machine(void) {
    static u8 rom[0x200] = "HUDTEST";
    extern u8 *const *vram_engine_table(int, int, u32 *); u32 m;
    s = nds_create(rom, sizeof rom); s->arm9.stop = s->arm7.stop = 1;
    s->powcnt1 = 0x820F; s->vramcnt[0] = 0x81; s->vramcnt[1] = 0x82; nds_remap(s);
    u8 *bg = vram_engine_table(0, 0, &m)[0], *obj = vram_engine_table(0, 1, &m)[0];
    CHECK(bg && obj, "no memory for layers"); if (bad) return;
    /* tiles at 0x4000: 1 red, 2 half blue; maps at 0x800 (the panel, 3 x 2 tiles at 1, 1) and 0x1000 (stripes, 512 across) */
    memset(bg + 0x4000 + 32, 0x11, 32); for (int i = 0; i < 8; i++) { half(bg, 0x4000 + 64 + 4 * (u32)i, 0x2222); half(bg, 0x4000 + 66 + 4 * (u32)i, 0x2222); }
    memset(bg + 0x4000 + 96, 0x33, 32);
    for (int i = 0; i < 6; i++) half(bg, 0x800 + 2 * (u32)(33 + i % 3 + i / 3 * 32), 1);
    for (int i = 0; i < 2048; i++) half(bg, 0x1000 + 2 * (u32)i, i & 1 ? 2 : 3);
    memset(obj + 32, 0x11, 32);
    half(s->pal, 2, 31); half(s->pal, 4, 31 << 10); half(s->pal, 6, 0x0C63); half(s->pal, 0x202, 31 << 5);
    io16(0x0A, 1 << 8 | 1 << 2); io16(0x0C, 0x4000 | 2 << 8 | 1 << 2 | 1);
    for (int i = 1; i < 128; i++) half(s->oam, 8 * (u32)i, 0x200);
    h = hires_create(2); hires_attach(s, h); o.hd = (HdSettings){.scale = 2, .wide = 1, .hud = 1}; hud_forget();
    for (int i = 0; i < 4; i++) picture(40, 1);
    if (hires_remastered(h) < 0) { printf("no OpenGL ES 3 here: the picture is not tested\n"); return; }
    for (int i = 0; i < 80; i++) picture(40 + i, 1);
    CHECK(at(10, 10) == 1 && at(18, 14) == 2, "the panel and its sprite are not where the DS has them: %d %d", at(10, 10), at(18, 14));
    for (int i = 0; i < 130; i++) picture(120, 0);
    const int behind = at(10, 10), beside = at(18, 14);
    for (int i = 0; i < 5; i++) CHECK(picture(120, 1), "no picture");
    CHECK(at(10 - 42, 10) == 1 && at(18 - 42, 14) == 2, "the panel and its sprite do not go to the edge: %d %d", at(10 - 42, 10), at(18 - 42, 14));
    CHECK(at(10, 10) == behind && at(18, 14) == beside, "something of it stays: %d %d, not %d %d", at(10, 10), at(18, 14), behind, beside);
    memset(obj + 64 * 32, 0x22, 0x2000); half(s->pal, 0x204, 31 << 5 | 31);
    cover = 1; for (int i = 0; i < 5; i++) picture(120, 1);
    CHECK(at(10, 10) == 3 && at(18, 14) == 3 && at(10 - 42, 10) != 1 && at(18 - 42, 14) != 2, "a box over it: %d %d, and at the edge %d %d", at(10, 10), at(18, 14), at(10 - 42, 10), at(18 - 42, 14));
    cover = 2; for (int i = 0; i < 5; i++) picture(120, 1);
    CHECK(at(10 - 42, 10) == 1 && at(18 - 42, 14) == 2 && at(10 - 42, 23) == 1, "a box over its rim: %d %d %d", at(10 - 42, 10), at(18 - 42, 14), at(10 - 42, 23));
    cover = 0; for (int i = 0; i < 5; i++) picture(120, 1);
    CHECK(at(10 - 42, 10) == 1 && at(18 - 42, 14) == 2 && at(10, 10) == behind, "the box has gone");
    CHECK((s->fb[0][10 * 256 + 10] & 0xFFFFFF) == 0xFF0000, "the DS's own picture changed: %x", s->fb[0][10 * 256 + 10]);
    o.hd.hud = 0; for (int i = 0; i < 5; i++) picture(120, 1);
    CHECK(at(10, 10) == 1 && at(18, 14) == 2 && at(10 - 42, 10) != 1, "off: it is not where the DS has it");
    printf("a panel in a layer with a sprite on it: at the edge, and where it was the map behind it\n");
}
/* The engines change their screens in the middle of the picture: a page slides from one to the other. */
static void two_screens(void) {
    static u8 rom[0x200] = "WIPETEST"; HiresImage im[2]; u32 got[2][2];
    s = nds_create(rom, sizeof rom); s->arm9.stop = s->arm7.stop = 1; hud_forget();
    hires_attach(s, h);             /* one draws in a process */
    HiresOptions v = {.scale = 1, .gpu = 1, .remaster = 1, .view = {{512, 384}, {512, 384}}, .hd = {.scale = 2, .smooth2d = 1}};
    const u32 on = 0x10000; memcpy(&s->io[0][0], &on, 4); memcpy(&s->io[0][0x1000], &on, 4); half(s->pal, 0, 31); half(s->pal, 0x400, 31 << 10);
    for (int i = 0; i < 6; i++) {
        due += 16715114; hires_time(h, due); hires_remaster(s, 1);
        s->powcnt1 = 0x820F; nds_run_to(s, 60); s->powcnt1 = 0x020F; nds_run_to(s, 0);
        hires_draw(h, due, &v, im);
    }
    if (hires_remastered(h) < 0) return;
    for (int k = 0; k < 2; k++) {
        HiresPaint q = {.screen = k, .remastered = im[k].gpu == 2, .px = im[k].px, .scale = im[k].scale, .size = im[k].scale, .fit = 1, .strength = 1, .w = 512, .h = 384, .out = px, .stride = 512};
        CHECK(hires_paint(h, &q), "no picture"); got[k][0] = px[40 * 512 + 256] & 0xFFFFFF; got[k][1] = px[300 * 512 + 256] & 0xFFFFFF;
    }
    CHECK(got[0][0] == 0x0000FF && got[0][1] == 0xFF0000 && got[1][0] == 0xFF0000 && got[1][1] == 0x0000FF, "screens that change in the middle: %06x %06x, %06x %06x", got[0][0], got[0][1], got[1][0], got[1][1]);
    printf("engines that change their screens in the middle of a picture\n");
}
/* a tab at the lower left corner and a counter at the upper right, shown 42 columns further out */
static void fingers(void) {
    static const HudGo g[2] = {{0, 170, 60, 22, -1}, {216, 4, 40, 12, 1}};
    static const struct { int x, y, tx, ty; } at[] = {{-20, 180, 22, 180}, {-42, 171, 0, 171}, {280, 8, 238, 8}, {100, 100, 100, 100}, {-30, 60, -30, 60}, {17, 191, 59, 191}, {40, 180, 40, 161}, {58, 180, 68, 180}};
    HudTouch t = {0}; int x, y;
    for (int i = 0; i < 8; i++) {
        hud_touch(&t, g, 2, 42, 0, &x, &y); x = at[i].x; y = at[i].y; hud_touch(&t, g, 2, 42, 1, &x, &y);
        CHECK(x == at[i].tx && y == at[i].ty, "a touch at %d,%d counts as one at %d,%d", at[i].x, at[i].y, x, y);
        hud_touch(&t, g, 2, 0, 0, &x, &y); x = at[i].x; y = at[i].y; hud_touch(&t, g, 2, 0, 1, &x, &y);
        CHECK(x == at[i].x && y == at[i].y, "nothing was moved, and a touch at %d,%d is one at %d,%d", at[i].x, at[i].y, x, y);
    }
    hud_touch(&t, g, 2, 42, 0, &x, &y); x = 100, y = 100; hud_touch(&t, g, 2, 42, 1, &x, &y);
    x = -20, y = 180; hud_touch(&t, g, 2, 42, 1, &x, &y); CHECK(x == -20, "a line drawn in the picture jumps where it comes under a piece: %d", x);
    hud_touch(&t, g, 2, 42, 0, &x, &y); x = -20, y = 180; hud_touch(&t, g, 2, 42, 1, &x, &y);
    x = 90, y = 100; hud_touch(&t, g, 2, 42, 1, &x, &y); CHECK(x == 90 && y == 100, "drawn off a piece it is where the finger is: %d,%d", x, y);
    printf("touches: a piece is hit where it is seen, and not where it was\n");
}
int main(void) {
    decisions();
    fingers();
    moving();
    machine();
    two_screens();
    printf(bad ? "FAILED\n" : "all right\n");
    return bad;
}
