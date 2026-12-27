/* What is shown beside the DS's own columns (hd_side.c): layers of each kind, made up line by line, and what is to come of them. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../runtime/hd_int.h"
#include "../runtime/nds.h"
#include "../runtime/learnt.h"
#include "../runtime/hd_hud.h"
static int bad;
#define CHECK(c, ...) do { if (!(c)) { printf("FAILED: " __VA_ARGS__); printf("\n"); bad = 1; } } while (0)
static HdRec rec[2][SCREEN_H][SCREEN_W]; static HdLine line[2][SCREEN_H]; static HdSide side[2][SCREEN_H];
static HdRec out[SCREEN_H][2 * SIDE];
static u32 now = 100; static int fell;        /* how far the maps are scrolled down */
static u8 old_; static u16 other_; static s8 sway_;             /* HdSide.alone of the front layer; and a bit that makes the layers others than before */
typedef u16 (*Draw)(int x, int y);          /* a map: its colour | 0x8000 at a place, or 0 */
/* one picture of two layers, front and back, scrolled by at; wide: the maps are 512 and not 256 pixels across */
static float show(Draw front, Draw back, int fwide, int bwide, int at, int three) {
    now++;
    Draw d[2] = {front, back}; int wide[2] = {fwide, bwide};
    for (int y = 0; y < SCREEN_H; y++) {
        HdSide *D = &side[0][y]; memset(D, 0, sizeof *D);
        D->on = 1; D->wm[0] = D->wm[1] = 0x3F; D->backdrop = 0x1111; D->nseq = 0;
        for (int x = 0; x < SCREEN_W; x++) rec[0][y][x] = (HdRec){0x1111, 0, 5, 5, (u8)(three ? 0 : 3), (u8)(three ? HD_SOLID3D : 0)};
        for (int b = 1; b >= 0; b--) {
            if (!d[b]) continue;
            const int m = wide[b] ? 511 : 255; int bg = b + 1;
#define AT(x) d[b]((x) + at & m, y + fell & 255)
            if (!b) D->alone[1] = old_, D->sway[1] = sway_;
            D->kind[bg] = 1; D->cnt[bg] = (u16)(b | other_ | (wide[b] ? 0x4000 : 0)); D->round[bg] = !wide[b]; D->at[bg] = (s16)(at & 511); D->down[bg] = (s16)(fell & 511);
            for (int x = 0; x < SIDE; x++) { D->bg[bg][0][x] = AT(x - SIDE); D->bg[bg][1][x] = AT(256 + x); }
            for (int x = 0; x < SIDE_IN; x++) { D->in[bg][0][x] = AT(x); D->in[bg][1][x] = AT(256 - SIDE_IN + x); }
            int same = 1; for (int x = 1; x < 256; x++) same &= AT(x) == AT(0);
            if (same) D->again[bg] = 0x80; else for (int k = 0; k < 5; k++) { int n = 0; for (int x = 0; x + (8 << k) < 256; x++) n += AT(x) != AT(x + (8 << k)); D->again[bg] |= (u8)((n <= 3) << k); }
            for (int x = 0; x < SCREEN_W; x++) if (AT(x)) rec[0][y][x] = (HdRec){(u16)(AT(x) & 0x7FFF), 0, (u8)bg, 5, (u8)(three ? !b : 3), rec[0][y][x].fl};
        }
        if (three) { D->is3d = 1; }
        if (front) { D->id[D->nseq] = 1; D->pr[D->nseq++] = 0; }
        if (three) { D->id[D->nseq] = 0; D->pr[D->nseq++] = 1; }
        if (back) { D->id[D->nseq] = 2; D->pr[D->nseq++] = 2; }
    }
    HdSnap n = {.frame = now, .has3d = three, .rec = {rec[0], rec[1]}, .line = {line[0], line[1]}, .beside = {side[0], side[1]}};
    return side_read(&n, 0, 0, three * 3, out);
}
static void scene(void) { now += 100; for (int i = 0; i < 1; i++) show(0, 0, 0, 0, 0, 0); now += 100; }       /* something else in between */
static u16 dots(int x, int y) { int u = x % 32 - 16, v = y % 32 - 16; return u * u + v * v < 90 ? 0xFFFF : 0x9ABC; }
static u16 panel(int x, int y) { return x > 10 && x < 246 && y > 10 && y < 182 ? (u16)(0x8000 | (x * 7 + y * 13) % 900) : 0; }
static u16 screenful(int x, int y) { return (u16)(0x8000 | ((x / 9 * 37 + y / 7 * 11) % 31) * 0x421); }
static u16 level(int x, int y) { int h = 120 + (x / 40 * 29) % 50; return y > h ? (u16)(0x8200 + x / 8 % 4) : 0; }
static u16 sky(int x, int y) { (void)x; return (u16)(0x8000 | (y / 12) << 10 | 0x100); }
static u16 half(int x, int y) { return x < 264 ? (y > 130 ? 0x8210 + (x * x / 13 + y * 3) % 7 : 0) : 0; }
static u16 box(int x, int y) { return y > 140 && y < 180 ? ((x > 60 && x < 90) ? 0xFFFF : 0x8421) : 0; }
static u16 talk(int x, int y) { int v = y - 150, in = 10 + v * v / 60; return y > 118 && y < 186 && x > in && x < 255 - in ? (u16)(0xFFDF - (x < in + 5 || x > 250 - in ? 0x3C1F : 0)) : 0; }
static u16 oneway(int x, int y) { return x < 256 || x > 440 ? screenful(x < 256 ? x : x - 512, y) : 0; }
static u16 clouds(int x, int y) { int u = (x + y / 40 * 90) % 256; return u < 60 && y % 40 < 14 ? 0xFFFF : 0; }
static u16 seam(int x, int y) { int u = (x + 10 + 128) % 256 - 128, v = (y - 60) * 3; return u * u + v * v < 1600 ? 0xFFFF : 0; }
static u16 helmet(int x, int y) { return y > 140 && ((x >= 117 && x < 160) || (x >= 350 && x < 395)) ? (u16)(0x8000 | (y / 9 * 0x421)) : 0; }      /* seen from 128 on: 11 columns more on each side than the screen */
static u16 visor(int x, int y) { return y >= 60 && y < 120 && ((x >= 1 && x < 4) || (x >= 244 && x < 247)) ? 0x83E0 : 0; }
static int filled; static u16 tape[512];
static u16 stream(int x, int y) { return y > 90 + (tape[x & 511] * 7 & 31) ? (u16)(0x8000 | tape[x & 511] * 29 + y / 8 * 3) : 0; }       /* a level of any length on a map of 512 columns */
static void fill(int to) { for (; filled < to; filled++) tape[filled & 511] = (u16)(filled % 97); }
static u16 upright(int x, int y) { (void)y; return (u16)(0x9000 | (abs(x - 128) / 6 & 15)); }
static u16 stars(int x, int y) { int u = (x + y / 64 * 37) % 85 - 20, v = y % 64 - 20; return u * u + v * v < 200 ? (u16)(0xFFFF - (x / 85 + y / 64) * 3) : 0; }
static u16 chequers(int x, int y) { return y > 160 && y < 178 ? (x % 17 < 9) ^ (y < 169) ? 0xFE26 : 0xF826 : 0; }
static u16 pages(int x, int y) { return y >= 100 ? 0xB18C : y >= 60 && y < 72 ? (x & 511) < 256 ? 0xFC00 : 0x83E0 : y >= 20 && y < 50 && (x & 511) > 255 ? 0x83E0 : 0; }        /* two pages of a menu in one map: a bar is alike, the rest is not */
static u16 theatre(int x, int y) { return (x &= 511) < 292 && x > 8 ? screenful(x, y) : (x & 7) < 2 ? 0xFFFF : 0x8421; }       /* what lies beyond was never filled: tile 0 */
static int first_ = 32; static u16 ground(int x, int y) { return y >= 172 && x >= first_ && x < 500 ? (u16)(0x8200 + (x % 32) * (x % 32) / 9 + (y & 3) * 64) : 0; }
static u16 buttons(int x, int y) { return x % 128 > 3 && x % 128 < 125 && y > 20 && y < 90 ? (u16)(0x8000 | (x % 128 / 9 * 3 + y) % 31) : 0; }
/* what goes with a save state: all of it, forgotten and taken back, is as if nothing had been; and damaged, whatever it says, it does no harm */
static void parts(Learnt *L) { side_learnt(L); hdgl_learnt(L); mesh_learnt(L); scene_learnt(L); hud_learnt(L); gpu2d_learnt(L); }
static void memory(void) {
    static HdRec was[SCREEN_H][2 * SIDE]; Learnt L = {.now = now, .way = LEARNT_COUNT}; parts(&L);
    const u32 size = L.n; u8 *keep = calloc(1, size), *two = calloc(1, size);
    scene(); for (int i = 0; i < 80; i++) show(level, sky, 1, 0, 88 + i, 0);
    for (int i = 0; i < 30; i++) show(level, sky, 1, 0, 168, 0);
    const float to = show(level, sky, 1, 0, 168, 0); memcpy(was, out, sizeof was);
    CHECK(to == 0, "a level that was scrolled has open sides: %.1f", (double)to);
    L = (Learnt){.at = keep, .now = now, .way = LEARNT_WRITE}; parts(&L); CHECK(L.n == size, "what was learnt is as long as was counted: %u, %u", L.n, size);
    now = 5000000; L = (Learnt){.now = now, .way = LEARNT_FORGET}; parts(&L); CHECK(!side_layer(0, 1, (char[200]){0}, 200), "what was learnt is forgotten");
    now = 700; L = (Learnt){.at = keep, .now = now, .way = LEARNT_READ}; parts(&L);
    L = (Learnt){.at = two, .now = now, .way = LEARNT_WRITE}; parts(&L);
    { const u32 cuts = hd_cuts[0]; const float f = show(level, sky, 1, 0, 168, 0); CHECK(f == to && hd_cuts[0] == cuts && !memcmp(was, out, sizeof was), "the picture after a state is the one before it: plain by %.1f, %u cuts", (double)f, hd_cuts[0] - cuts); }
    u32 r = 7;
    for (int t = 0; t < 60; t++) {
        for (u32 i = 0; i < size; i++) { r = r * 1664525 + 1013904223; two[i] = t < 20 || r >> 29 == 0 ? (u8)(r >> 21) : keep[i]; }
        L = (Learnt){.at = two, .now = now, .way = LEARNT_READ}; parts(&L);
        for (int i = 0; i < 6; i++) { show(i & 1 ? chequers : ground, i & 2 ? sky : stars, 1, 0, 32 + i, t & 1); const float f = hd_side_to[0]; CHECK(f >= 0 && f <= 1, "damaged memory: the sides are plain by %f", (double)f); }
        HudPiece p[3] = {{10, 4, 16, 16, 5}, {200, 4, 16, 16, 6}, {100, 90, 16, 16, 7}}; HudScene c = {.frame = now, .world = 1}; hud_decide(p, 3, &c);
    }
    L = (Learnt){.now = now, .way = LEARNT_FORGET}; parts(&L);
    free(keep); free(two);
}
/* a window that shows the front layer from x1(y) to x2(y), and nothing of it elsewhere. miss: columns beside the screen that show other than what a wider DS would, let being how far off its edge may lie */
static float mid, wide_;
static float ring(int y, int k) { float q = wide_ * wide_ - ((float)y - 100) * ((float)y - 100); return 128 + (k ? 1.f : -1.f) * (q > 0 ? sqrtf(q) : 0); }
static float teeth(int y, int k) { int t = (y + 11) % 48; return k ? 2000 : mid + (float)(t < 24 ? t : 48 - t); }
static int wipe(float (*edge)(int, int), int let) {
    now++;
    int miss = 0;
    for (int y = 0; y < SCREEN_H; y++) {
        HdSide *D = &side[0][y];
        float a = edge(y, 0), b = edge(y, 1);
        a = a < 0 ? 0 : a > 255 ? 255 : a; b = b < 0 ? 0 : b > 255 ? 255 : b;
        D->won = 1; D->wi[0] = 0x3F; D->wm[0] = D->wm[1] = 0x3D; D->wx[0][0] = (s16)a; D->wx[0][1] = (s16)b;
    }
    HdSnap n = {.frame = now, .rec = {rec[0], rec[1]}, .line = {line[0], line[1]}, .beside = {side[0], side[1]}};
    side_read(&n, 0, 0, 0, out);
    for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) {
        float at = (float)(x < SIDE ? x - SIDE : 256 + x - SIDE) + .5f, a = edge(y, 0), b = edge(y, 1);
        if (fabsf(at - a) <= (float)let || fabsf(at - b) <= (float)let || a >= b) continue;
        miss += (out[y][x].id1 == 1) != (at >= a && at < b);
    }
    return miss;
}
static int count(u8 id) { int c = 0; for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) c += out[y][x].id1 == id; return c; }
static int plain_sides(void) { for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) if (out[y][x].c1 != out[0][x / SIDE * SIDE].c1) return 0; return 1; }
static u16 edged(int x, int y) { return y > 20 && y < 188 ? (x < 3 || x > 252 ? 0x9234 + (y & 3) * 9 : 0x8421) : 0; }
static u16 ribbon(int x, int y) { (void)x; return y > 90 && y < 120 ? 0xA222 : 0; }
static u16 marks(int x, int y) { return y > 90 && y < 120 ? (x % 32 < 12 ? 0xFFFF : 0xA222) : 0; }
/* a sheet of 3D from edge to edge, blue above and light below; tex: its texture's word, s: how many texels of it lie across the screen. How far it reaches to the right, in DS pixels, and the texel there */
/* a wipe's mask, black with a clear hole in the middle, whose own edges are so many times the DS's half width from the middle: how far black goes on */
static float masked(float at, int drawn) {
    static Geo g; static HdTex t; static u32 raw[64 * 64]; GeoVtx *vtx = g.vtx; memset(&g, 0, sizeof g); float most = 0;
    for (int i = 0; i < 64 * 64; i++) { const int x = i % 64 - 32, y = i / 64 - 32; raw[i] = x * x + y * y < 700 ? 0 : drawn ? 0xFF000000 | (u32)(i / 64 * 9 & 255) : 0xFF000000; }
    t = (HdTex){.raw = raw, .w = 64, .h = 64, .holes = 1}; g.tex[0] = &t;
    for (int k = 0; k < 4; k++) { int r = k == 1 || k == 2, d = k > 1; vtx[k] = (GeoVtx){(s32)(4096 * (r ? at : -at)), d ? -5400 : 5400, 0, 4096, r ? 1024 : 0, d ? 1024 : 0, 63, 63, 63, 0}; }
    g.poly[0] = (GeoPoly){.attr = 31u << 16, .tex = 1u << 30, .viewport = 0xBFFF0000u, .n = 4}; g.npoly = 1; g.nvtx = 4; g.nproj = 1;
    scene_sheets(&g, 171);
    for (u32 i = 0; i < g.nvtx; i++) most = fmaxf(most, (float)vtx[i].x / 32);
    return most;
}
/* a tint in one colour that ends so many times the DS's half width from the middle, on the left and on the right: how far it goes now */
static float tinted(float left, float right) {
    static Geo g; GeoVtx *vtx = g.vtx;
    for (int k = 0; k < 4; k++) { int r = k == 1 || k == 2, d = k > 1; vtx[k] = (GeoVtx){(s32)(4096 * (r ? right : -left)), d ? -4096 : 4096, 0, 4096, 0, 0, 0, 0, 0, 0}; }
    g.poly[0] = (GeoPoly){.attr = 12u << 16, .viewport = 0xBFFF0000u, .n = 4}; g.npoly = 1; g.nvtx = 4; g.nproj = 1;
    scene_sheets(&g, 171);
    return (float)vtx[1].x / 32;
}
static float sheet(u32 tex, int s, int light, float *at) {
    static Geo g; static HdTex t; GeoVtx *vtx = g.vtx; static u32 raw[64 * 64];
    for (int i = 0; i < 64 * 64; i++) raw[i] = (u32)i * 77;
    t = (HdTex){.raw = raw, .w = 64, .h = 64}; g.tex[0] = tex ? &t : 0;
    for (int k = 0; k < 4; k++) { int r = k == 1 || k == 2, d = k > 1; vtx[k] = (GeoVtx){r ? 4096 : -4096, d ? -4096 : 4096, 0, 4096, r ? s * 16 : 0, d ? s * 12 : 0, (u8)(d ? 200 : 20), (u8)(r ? light : 40), 200, 0}; }
    g.poly[0] = (GeoPoly){.attr = 31u << 16, .tex = tex, .viewport = 0xBFFF0000u, .n = 4};
    g.npoly = 1; g.nvtx = 4; g.nproj = 1;
    scene_sheets(&g, 171);
    *at = (float)vtx[1].s / 16; return (float)vtx[1].x / 32;
}
/* a sky of 3 x 2 pieces in perspective that ends 10 DS pixels beside the screen; more: how far it goes on at the right, as a second thing of the same kind. Where its left border is then, and the texel there */
static float hung(int repeat, int one, float *at) {
    static Geo g; GeoVtx *v = g.vtx; memset(g.poly, 0, sizeof g.poly);
    const float X[4] = {-1.08f, -.4f, .4f, one ? 1.6f : 1.08f}, Y[3] = {1.1f, 0, -1.1f};
    for (int i = 0; i < 6; i++) { for (int k = 0; k < 4; k++) { int c = i % 3 + (k == 1 || k == 2), r = i / 3 + (k > 1), w = 90000 + r * 9000; v[i * 4 + k] = (GeoVtx){(s32)(X[c] * (float)w), (s32)(Y[r] * (float)w), w, w, c * 512, r * 1024, 255, 255, 255, 0}; }
        g.poly[i] = (GeoPoly){.attr = 31u << 16, .tex = 3u << 26 | (repeat ? 3u << 16 : 0), .viewport = 0xBFFF0000u, .first = (u16)(i * 4), .n = 4}; }
    g.proj[0][11] = -4096; g.npoly = 6; g.nvtx = 24; g.nproj = 1;
    scene_sheets(&g, 171);
    *at = (float)v[0].s / 16; return 128 + 128 * (float)v[0].x / (float)v[0].w;
}
/* a picture with a drawing in it before a view that goes on: 0 when it keeps its shape, with two pieces right after it in the colours of its edges */
static int framed(void) {
    static Geo g; static HdTex t; static u32 raw[64 * 64]; memset(&g, 0, sizeof g);
    for (int i = 0; i < 64 * 64; i++) raw[i] = (u32)i * 77;
    t = (HdTex){.raw = raw, .w = 64, .h = 64};
    for (int i = 0; i < 9; i++) if (i != 1) { g.poly[i] = (GeoPoly){.attr = 31u << 16, .viewport = 0xBFFF0000u, .first = (u16)(i * 4), .n = 4, .proj = 1}; for (int k = 0; k < 4; k++) g.vtx[i * 4 + k] = (GeoVtx){k == 1 || k == 2 ? 9000 : -9000, k > 1 ? -4000 : 4000, 4096, 4096, 0, 0, (u8)k, 0, 0, 0}; }
    g.poly[1] = (GeoPoly){.attr = 31u << 16, .tex = 3u << 26, .viewport = 0xBFFF0000u, .first = 4, .n = 4}; g.tex[1] = &t; g.poly[2].mtx = 7;
    for (int k = 0; k < 4; k++) { int r = k == 1 || k == 2, d = k > 1; g.vtx[4 + k] = (GeoVtx){r ? 4096 : -4096, d ? -4096 : 4096, 0, 4096, r * 1024, d * 1024, 255, 255, 255, 0}; }
    g.proj[1][11] = -4096; g.npoly = 9; g.nvtx = 36; g.nproj = 2;
    scene_sheets(&g, 171);
    int bad_ = g.npoly != 11 || g.nvtx != 44 || g.poly[4].mtx != 7 || g.vtx[5].x != 4096 || g.tex[3] != &t;
    for (int i = 2; i < 4 && !bad_; i++) { const GeoVtx *v = &g.vtx[g.poly[i].first]; float far = 0; for (int k = 0; k < 4; k++) { bad_ |= v[k].s != v[0].s || v[k].s < 8 || v[k].s > 1016; far = fmaxf(far, fabsf((float)v[k].x)); } bad_ |= far < 4096 * 1.33f; }
    return bad_;
}
/* the same with streaks down its right edge, or with lines there that go on: whether the two pieces beside it have a colour of its texture, and the same all over */
static int framed_edge(int streaks, int *one) {
    static Geo g; static HdTex t; static u32 raw[64 * 64]; memset(&g, 0, sizeof g);
    for (int i = 0; i < 64 * 64; i++) raw[i] = i % 64 > 40 && (streaks ? i / 64 & 1 : i / 64 > 50) ? 0xFFFFFFFF : 0xFF202020;
    t = (HdTex){.raw = raw, .w = 64, .h = 64};
    for (int i = 0; i < 9; i++) if (i != 1) { g.poly[i] = (GeoPoly){.attr = 31u << 16, .viewport = 0xBFFF0000u, .first = (u16)(i * 4), .n = 4, .proj = 1}; for (int k = 0; k < 4; k++) g.vtx[i * 4 + k] = (GeoVtx){k == 1 || k == 2 ? 9000 : -9000, k > 1 ? -4000 : 4000, 4096, 4096, 0, 0, (u8)k, 0, 0, 0}; }
    g.poly[1] = (GeoPoly){.attr = 31u << 16, .tex = 3u << 26, .viewport = 0xBFFF0000u, .first = 4, .n = 4}; g.tex[1] = &t;
    for (int k = 0; k < 4; k++) { int r = k == 1 || k == 2, d = k > 1; g.vtx[4 + k] = (GeoVtx){r ? 4096 : -4096, d ? -4096 : 4096, 0, 4096, r * 1024, d * 1024, 63, 63, 63, 0}; }
    g.proj[1][11] = -4096; g.npoly = 9; g.nvtx = 36; g.nproj = 2;
    scene_sheets(&g, 171);
    const GeoVtx *v = &g.vtx[g.poly[3].first]; *one = 1;
    for (int k = 1; k < 4; k++) *one &= v[k].t == v[0].t;
    return g.npoly == 11 && g.tex[2] && g.tex[3] && g.poly[2].wide == 2 && g.poly[3].wide == 2;
}
/* a disc of strips before everything, r of the screen's half width: does any of it reach further than it did? */
/* a black sheet with a hole in it, over the DS's screen alone or far beyond: is it there at the display's edges? The lines of both sides on which it is */
static int covers(int far) {
    static Geo g; static u8 on[2][SCREEN_H]; memset(&g, 0, sizeof g);
    const int r = far ? 99 * 4096 : 4096, h = 1500, q[4][4] = {{-r, -r, r, -h}, {-r, h, r, r}, {-r, -h, -h, h}, {h, -h, r, h}};       /* above, below, left and right of the hole */
    for (int i = 0; i < 4; i++) { for (int k = 0; k < 4; k++) g.vtx[i * 4 + k] = (GeoVtx){q[i][k == 1 || k == 2 ? 2 : 0], q[i][k > 1 ? 3 : 1], 0, 4096, 0, 0, 0, 0, 0, 0}; g.poly[i] = (GeoPoly){.attr = 31u << 16, .viewport = 0xBFFF0000u, .first = (u16)(i * 4), .n = 4}; }
    g.npoly = 4; g.nvtx = 16; g.nproj = 1;
    scene_covers(&g, 171, on); int c = 0; for (int k = 0; k < 2; k++) for (int y = 0; y < SCREEN_H; y++) c += on[k][y]; return c;
}
static int disc_grows(float r) {
    static Geo g; memset(&g, 0, sizeof g);
    for (int i = 0; i < 31; i++) {
        g.poly[i] = (GeoPoly){.attr = 1u << 16 | 63u << 24, .viewport = 0xBFFF0000u, .first = (u16)(i * 4), .n = 4};
        for (int k = 0; k < 4; k++) { float y = (float)(i + (k > 1)) / 15.5f - 1, h = sqrtf(fmaxf(0, 1 - y * y)) * r; g.vtx[i * 4 + k] = (GeoVtx){(s32)((k == 1 || k == 2 ? h : -h) * 4096), (s32)(-y * r * 5461), 0, 4096, 0, 0, 0, 0, 0, 0}; }
    }
    g.npoly = 31; g.nvtx = 124; g.nproj = 1; static GeoVtx was[124]; memcpy(was, g.vtx, sizeof was);
    scene_sheets(&g, 171);
    return memcmp(was, g.vtx, sizeof was) != 0;
}
static u16 black(int x, int y) { (void)x; (void)y; return 0x8000; }
static float film(void) {
    show(0, black, 0, 0, 0, 0); now++;
    for (int y = 0; y < SCREEN_H; y++) { side[0][y].is3d = 1; for (int x = 0; x < SCREEN_W; x++) { rec[0][y][x].pos3d = 0; if (y > 20 && y < 170) rec[0][y][x].fl |= HD_SOLID3D; } }
    HdSnap n = {.frame = now, .has3d = 1, .rec = {rec[0], rec[1]}, .line = {line[0], line[1]}, .beside = {side[0], side[1]}}; return side_read(&n, 0, 0, 0, out);
}
static u16 place(int x, int y) { return (u16)(0x8200 + (x / 24 * (x / 24) + y / 40 * 3) % 11); }
static u16 street(int x, int y) { return x < 126 && y > 60 && y < 120 ? 0 : place(x, y); }          /* seen from 128 on: nothing was written beside it for a while */
/* a place of any height in a map of 64 x 32 that is written as the camera goes down, a row at a time: all of the row, or what the screen shows and a column more. What gpu2d.c makes of it */
static int left_out(int whole, int first) {
    static u8 rom[0x8000]; static Nds *s; if (!s) { s = nds_create(rom, sizeof rom); s->vramcnt[0] = 0x81; nds_remap(s); }
    const int hofs = 128, from = whole == 1 ? 0 : 15, to = whole == 1 ? 64 : 50; int r = 0;       /* whole 2: the place is no wider than that, and nothing lies beside it */
    #define PUT(x, y) do { u16 e_ = (u16)(1 + ((x) * 7 + (y) * 13) % 900); memcpy(vram_engine_ptr(s, 0, 0, (u32)(((x) >> 5 & 1) * 0x800 + ((y) & 31) * 64 + ((x) & 31) * 2)), &e_, 2); } while (0)
    for (int x = 0; x < 64; x++) for (int y = 0; y < 32; y++) if (whole < 2) PUT(x + 5, y + 77); else memset(vram_engine_ptr(s, 0, 0, (u32)((x >> 5) * 0x800 + y * 64 + (x & 31) * 2)), 0, 2);          /* another place */
    gpu2d_left_out(s, 0, 0, 1, 0x4000, (u32)hofs, 0);
    for (int y = 0; y < 26; y++) for (int x = from; x < to; x++) PUT(x, y + 200);
    r = gpu2d_left_out(s, 0, 0, 1, 0x4000, (u32)hofs, 0);
    if (first) return r;
    for (int v = 0; v < 100; v++) { if (v % 8 == 0) for (int x = from; x < to; x++) PUT(x, 26 + v / 8); r = gpu2d_left_out(s, 0, 0, 1, 0x4000, (u32)hofs, (u32)v); }
    return r;
}
/* A world in 3D with nothing before it at the edges always gets its sides, whatever was there before: scenes of every kind, for as long as chance has it, cut or running into each other */
static u16 tab(int x, int y) { return x < 54 && y > 162 ? (u16)(0x8200 + x % 7) : 0; }         /* a small thing in a corner */
static void histories(int runs) {
    static const struct { Draw front, back; int fwide, bwide; } kind[] = {{0, 0}, {black, 0}, {panel, dots}, {edged, ribbon}, {screenful, 0}, {level, sky, 1, 1}, {half, sky, 1, 1}, {place, 0, 1}, {street, 0, 1}, {oneway, 0, 1}, {helmet, 0, 1}, {stream, sky, 1, 1}, {box, sky, 0, 1}, {0, screenful}, {0, place, 0, 1}, {buttons, dots}, {tab, screenful, 1}};
    srand(5); int stuck = 0, first = -1;
    for (int r = 0; r < runs; r++) {
        for (int k = rand() % 6; k >= 0; k--) {
            const int w = rand() % (int)(sizeof kind / sizeof *kind), three = rand() % 3 == 0, step = rand() % 3 ? 0 : rand() % 5, long_ = rand() % 3 ? 1 + rand() % 4 : rand() % 60; int at = rand() % 200;
            other_ = (u16)(rand() % 3 << 8); if (rand() % 6 == 0) now += (u32)(rand() % 60); if (rand() % 4 == 0) memset(tape, rand(), sizeof tape), filled = 0;
            for (int i = 0; i < long_; i++, at += step) { old_ = w == 8 || rand() % 9 == 0 ? 2 : 0; if (rand() % 3) fill(at + 280 & ~7); show(kind[w].front, kind[w].back, kind[w].fwide, kind[w].bwide, at, three); }
        }
        old_ = 0; other_ = (u16)(rand() % 3 << 8); const int with = rand() % 3, long_ = rand() % 5; float f = 1; int i = 0, back = 0;
        for (; i < 60; i++) { const float g = show(with ? tab : 0, with > 1 ? sky : 0, 1, 1, 0, 1); if (g > f) { back = 1; if(getenv("V")) printf("  %d at %d: %.1f %.1f why %d\n", r, i, (double)f, (double)g, hd_side_why[0]); } f = g; if (f == 0 && i > 20 + long_) break; }
        if (f || back) { stuck++; if (first < 0) first = r; if(getenv("V")) printf("%d: with %d f %.1f back %d i %d why %d\n", r, with, (double)f, back, i, hd_side_why[0]); }
    }
    CHECK(!stuck, "a plain world in 3D is left without its sides after %d of %d histories, the first is %d", stuck, runs, first);
    other_ = 0;
}
/* a picture that the game took a copy of and shows as a bitmap: larger by `zoom` in 256, or another one. Is it known, and what is beside it? */
static int copied(int zoom, int other, int *beside) {
    static u16 px[SCREEN_H][SCREEN_W];
    for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < SCREEN_W; x++) px[y][x] = (u16)(0x8000 | (x * 7 + y * 131 + x * y / 9) % 0x7000);
    now++;
    for (int y = 0; y < SCREEN_H; y++) {
        HdSide *D = &side[0][y]; memset(D, 0, sizeof *D); D->on = 1; D->wm[0] = D->wm[1] = 0x3F; D->kind[2] = 2; D->cnt[2] = 0x4085; D->nseq = 1; D->id[0] = 2; D->grain[0] = D->grain[1] = 1;
        const s32 A[6] = {zoom, 0, 0, zoom, (256 - zoom) * 128, (256 - zoom) * 96}; memcpy(D->lies[0], A, sizeof A);
        for (int x = 0; x < SCREEN_W; x++) { const u16 v = px[(A[5] + zoom * y) >> 8][(A[4] + zoom * x) >> 8] ^ (other && y > 90 ? 9 : 0); rec[0][y][x] = (HdRec){v & 0x7FFF, 0, 2, 5, 3, 0};
            if (x < SIDE_IN) D->in[2][0][x] = v; if (x >= SCREEN_W - SIDE_IN) D->in[2][1][x - SCREEN_W + SIDE_IN] = v; }
    }
    HdSnap n = {.frame = now, .rec = {rec[0], rec[1]}, .line = {line[0], line[1]}, .beside = {side[0], side[1]}, .taken = px};
    side_took(&n); const int bg = side_copy(&n, 0); side_read(&n, 0, 0, 0, out); *beside = count(2); side_copy(0, 0); return bg;
}
int main(void) {
    const int all = SCREEN_H * 2 * SIDE;
    histories(120);
    { int b; scene(); CHECK(copied(256, 0, &b) == 2 && b == all, "a copy of the picture has its sides: %d", b); CHECK(copied(200, 0, &b) == 2 && b == all, "and as it comes nearer: %d", b);
      scene(); CHECK(!copied(256, 1, &b), "a bitmap that is no copy is taken for one"); }
    scene(); CHECK(show(panel, dots, 0, 0, 0, 0) == 0 && count(2) == all, "a menu on a pattern: the pattern goes on, %d of %d", count(2), all);
    int off = 0; for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < SIDE; x++) off += (out[y][x].c1 | 0x8000) != dots((x - SIDE) & 255, y);
    CHECK(!off, "%d pixels of the pattern are out of step", off);
    /* a panel as wide as the screen on a pattern, and a bar behind it that it hides at the edges: the pattern goes on, the bar does not come out beside it */
    scene(); { float f = show(edged, dots, 0, 0, 0, 0); CHECK(f == 0 && count(2) == all, "a panel from edge to edge on a pattern: stretched by %.1f, the pattern on %d of %d, %d %d", (double)f, count(2), all, count(1), out[50][5].c1); }
    scene(); show(edged, ribbon, 0, 0, 0, 0); { int out_ = 0; for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) out_ += out[y][x].c1 == 0x2222; CHECK(!out_, "a bar behind a panel comes out beside it: %d", out_); }
    scene(); show(edged, marks, 0, 0, 0, 0); CHECK(!count(2), "a pattern on a bar behind a panel comes out beside it: %d", count(2));
    scene(); CHECK(show(screenful, 0, 0, 0, 0, 0) == 1, "a full picture with nothing beside it is to have plain sides");
    { int lit = 0; for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) lit += out[y][x].c1 != 0; CHECK(!lit, "sides of a picture that is not even at its edge are to be black: %d are not", lit); }
    scene(); CHECK(show(level, sky, 1, 1, 40, 0) == 0 && count(2) > 0 && count(1) > all / 8, "a level goes on at the sides");
        scene(); show(half, 0, 1, 0, 0, 0); { int o = 0; for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) o += out[y][x].id1 != 5 && !(out[y][x].c1 & 0x200); CHECK(!o, "a thing at the edge before a sky that is the backdrop leaves a bar beside it: %d", o); }
    scene(); show(oneway, 0, 1, 0, 0, 0); CHECK(plain_sides(), "a picture that goes on at one side only has one side plain and the other not");
    scene(); for (int i = 0; i < 300; i++) { float f = show(level, sky, 1, 1, i, 0); CHECK(f == 0, "a level that scrolls changes its shape at %d", i); if (f) break; }
    scene(); show(box, sky, 0, 1, 0, 0);
    int text = 0; for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) text += out[y][x].c1 == 0x7FFF;
    CHECK(!text && count(1) > 3000, "a box's bar goes on, its text does not: %d, %d", text, count(1));
    scene(); CHECK(show(buttons, dots, 0, 0, 0, 0) == 0 && !count(1), "two buttons side by side come again: %d", count(1));
    scene(); show(chequers, sky, 0, 1, 0, 0);
    { int off = 0; for (int y = 161; y < 178; y++) for (int x = 0; x < 2 * SIDE; x++) off += out[y][x].c1 != (chequers((x < SIDE ? x - SIDE : 256 + x - SIDE) + 17 * 4, y) & 0x7FFF); CHECK(!off, "a strip of chequers 17 columns apart goes on: %d are other", off); }
    scene(); show(clouds, sky, 0, 1, 0, 0); for (int i = 0; i < 90; i++) show(clouds, sky, 0, 1, i / 4, 0);
    CHECK(count(1) > 500, "clouds that drift come round: %d", count(1));
    /* a box that comes in as slowly as a sky, on a layer where a sky was, over black and over 3D */
    for (int three = 0; three < 2; three++) {
        scene(); for (int i = 0; i < 90; i++) show(clouds, 0, 0, 0, i / 4, three);
        int again = 0; for (int i = 0; i < 90; i++) { fell = i < 90 ? 196 + i * 2 / 3 : 0; show(talk, 0, 0, 0, 0, three); again += count(1) != 0; }
        CHECK(!again, "a box that slides in on a sky's layer %s comes again in %d pictures", three ? "over 3D" : "over black", again); fell = 0;
        show(clouds, 0, 0, 0, 0, three); for (int i = 0; i < 90; i++) show(clouds, 0, 0, 0, i / 4, three); CHECK(count(1) > 500, "and then the clouds do not: %d", count(1));
    }
    scene(); show(seam, sky, 0, 1, 0, 0); CHECK(count(1) > 300, "a cloud across the map's seam is cut at the screen's edge: %d", count(1));
    /* clouds on a map that is scrolled further with every line, and a letter that waves */
    for (int wave = 0; wave < 2; wave++) {
        scene(); show(wave ? box : clouds, sky, 0, 1, 0, 0);
        for (int y = 0; y < SCREEN_H; y++) side[0][y].at[1] = (s16)(wave ? 8 + 8 * sin(y / 9.) : 98 - y / 3);
        now += 100; HdSnap n = {.frame = now, .rec = {rec[0], rec[1]}, .line = {line[0], line[1]}, .beside = {side[0], side[1]}}; side_read(&n, 0, 0, 0, out);
        text = 0; for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) text += out[y][x].c1 == 0x7FFF && out[y][x].id1 == 1;
        CHECK((text > 500) == !wave, "%s: %d", wave ? "what waves comes again" : "a sky laid over a curve is cut at the screen's edges", text);
    }
    scene(); CHECK(show(panel, upright, 0, 0, 0, 0) == 0 && count(2) == all, "upright stripes behind a menu go on: %d of %d", count(2), all);
    scene(); show(stars, upright, 0, 0, 0, 0); CHECK(!count(1), "stars that may be anything come again: %d", count(1));
    for (int i = 0; i < 40; i++) { fell = -i / 3; show(stars, upright, 0, 0, -i / 3, 0); } CHECK(count(1) > 1500, "stars that drift aslant go on: %d", count(1));
    fell = -20 + 64; show(stars, upright, 0, 0, -20, 0); CHECK(count(1) > 1500, "and when they are put back by a tile: %d", count(1)); fell = 0;
    scene(); show(box, upright, 0, 0, 0, 0); for (int i = 0; i < 40; i++) { fell = i < 20 ? 20 - i : 0; show(box, upright, 0, 0, 0, 0); } text = 0; for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) text += out[y][x].c1 == 0x7FFF; CHECK(!text, "a box that comes in slowly is no pattern: %d", text); fell = 0;
    /* a level whose next column is written into the map just before it comes into sight, and one that is far ahead */
    scene(); for (int i = 0; i < 40; i++) show(ground, sky, 1, 1, 48, 0);
    CHECK(count(1) == 20 * 2 * SIDE, "the ground before a level's beginning goes on: %d", count(1));
    { int ok = 1; for (int i = 0; i < 30; i++) { show(ground, sky, 1, 1, 48 + i * 2, 0); ok &= count(1) == 20 * 2 * SIDE; } CHECK(ok, "and as the player walks off"); }
    { int gap = 0; first_ = 180; scene(); for (int i = 0; i < 40; i++) show(ground, sky, 1, 1, 200, 0); for (int y = 172; y < SCREEN_H; y++) gap += out[y][0].id1 != 1; CHECK(gap == 20, "a gap further on in a level is filled: %d", gap); first_ = 32; }
    scene(); filled = 0; fill(376); { float f = 0; for (int i = 0; i < 200; i++) { fill((i * 2 + 256 + 120) & ~7); f = show(stream, sky, 1, 1, i * 2, 0); } CHECK(f == 0 && count(1), "a level that is written far ahead does not go on"); }
    scene(); show(0, 0, 0, 0, 0, 0); filled = 0; memset(tape, 0, sizeof tape); fill(280); { float f = 0; for (int i = 0; i < 100; i++) { fill((i * 2 + 256 + 24) & ~7); f = show(stream, sky, 1, 1, i * 2, 0); } CHECK(f == 1, "a level that is written beside the screen is shown as it is written"); }
    scene(); CHECK(show(panel, 0, 0, 0, 0, 1) == 0 && !count(1), "a panel over 3D that goes on: the 3D beside it");
    scene(); CHECK(show(screenful, 0, 0, 0, 0, 1) == 1 && plain_sides() && !(out[90][3].fl & HD_SOLID3D), "a full picture over 3D keeps its shape, and the 3D does not look out beside it");
    scene(); CHECK(show(helmet, 0, 1, 0, 128, 1) == 0, "a helmet's corners before 3D change the picture's shape");
    int gap = 0; for (int y = 141; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) gap += out[y][x].id1 != 1; CHECK(!gap && count(1) == 51 * 2 * SIDE, "a helmet's corners go on to the display's edge: %d are missing, %d", gap, count(1));
    for (int i = 0; i < 24; i++) { show(helmet, 0, 1, 0, 128 + (i % 12 < 6 ? i % 6 : 6 - i % 6), 1); CHECK(count(1) == 51 * 2 * SIDE, "a helmet that sways: %d", count(1)); }
    /* a visor on a map as wide as the screen, 8 columns further left: they are at the other edge of the map, and belong at the left */
    sway_ = 8; scene(); show(visor, 0, 0, 0, 8, 1); sway_ = 0; CHECK(count(1) == 60 * 3 && out[90][SIDE - 7].id1 == 1 && out[90][SIDE + 1].id1 != 1, "a visor that sways: %d", count(1));
    /* a picture comes up where only black was, on a screen whose 3D layer is on with nothing in it: its sides are plain from the first */
    scene(); for (int i = 0; i < 30; i++) show(0, 0, 0, 0, 0, 0); show(screenful, 0, 0, 0, 0, 0); for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < SCREEN_W; x++) rec[0][y][x].pos3d = 0, rec[0][y][x].fl |= HD_FX; now++;
    { HdSnap n = {.frame = now, .rec = {rec[0], rec[1]}, .line = {line[0], line[1]}, .beside = {side[0], side[1]}}; float f = side_read(&n, 0, 0, 0, out); CHECK(f == 1 && plain_sides(), "a picture that comes up changes its shape: %.2f", (double)f); }
    other_ = 0x700; scene(); for (int i = 0; i < 40; i++) show(pages, 0, 1, 0, 0, 0);
    { int next = 0; for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) next += out[y][x].c1 == 0x3E0; CHECK(!next, "the next page of a menu is seen beside this one: %d", next); }
    other_ = 0x900; scene(); { float f = 0; for (int i = 0; i < 120; i++) f = show(theatre, 0, 1, 0, 30 - i / 12, 0); CHECK(f == 1 && plain_sides(), "a part of a map that was never filled is shown: %.2f", (double)f); } other_ = 0;
    /* a film shown by the 3D as one polygon before a black layer */
    scene(); memset(side_sheet, 0, sizeof side_sheet); CHECK(show(0, black, 0, 0, 0, 0) == 0, "black alone changes the picture's shape");
    scene(); memset(side_sheet[0], 1, sizeof side_sheet[0]); { float f = film(); CHECK(f == 1, "a film in the 3D layer is to have plain sides: %.2f", (double)f); } memset(side_sheet, 0, sizeof side_sheet);
    /* sprites over everything on every other line: a tint, which goes on in the same way */
    scene(); show(0, 0, 0, 0, 0, 1); now++;
    for (int y = 0; y < SCREEN_H; y += 2) for (int x = 0; x < SCREEN_W; x++) rec[0][y][x] = (HdRec){0x443, 0, 4, 5, 1, HD_SOLID3D};
    { HdSnap n = {.frame = now, .has3d = 1, .rec = {rec[0], rec[1]}, .line = {line[0], line[1]}, .beside = {side[0], side[1]}}; side_read(&n, 0, 0, 3, out); }
    CHECK(count(4) == all / 2 && out[0][0].id1 == 4 && out[1][0].id1 != 4, "a tint of every other line: %d of %d", count(4), all / 2);
    /* and with a sign on it that lies across the right edge: it is no end of the tint; and gone from the edge it goes on out */
    for (int i = 0; i < 40; i++) {
        now++; for (int y = 60; y < 90; y++) { for (int x = 200; x < SCREEN_W; x++) rec[0][y][x] = i < 4 ? (HdRec){0x1F, 0, 4, 5, 1, HD_SOLID3D} : rec[0][y & 1][x]; for (int x = 0; x < SIDE; x++) side[0][y].obj[1][x] = x < 20 ? 0x801F : 0, side[0][y].oprio[1][x] = x < 20 ? 0 : 4; }
        for (int y = 0; y < SCREEN_H; y++) side[0][y].on = 1, side[0][y].nseq = 2, side[0][y].id[0] = 4, side[0][y].pr[0] = 0, side[0][y].id[1] = 0, side[0][y].pr[1] = 1, side[0][y].wm[1] = 63;
        HdSnap n = {.frame = now, .has3d = 1, .rec = {rec[0], rec[1]}, .line = {line[0], line[1]}, .beside = {side[0], side[1]}}; side_read(&n, 0, 0, 3, out);
        int tint = 0, sign = 0; for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) tint += out[y][x].id1 == 4 && out[y][x].c1 == 0x443, sign += out[y][x].id1 == 4 && out[y][x].c1 == 0x1F;
        if (i < 4) CHECK(sign == 30 * 20 && tint == all / 2 - 15 * 20, "a sign across the edge of a tint: %d of it, %d of the tint", sign, tint);
        if (i > 20) CHECK(!sign && tint == all / 2, "a sign that is gone: %d of it are left beside the screen, %d", sign, tint);
    }
    /* a picture made of sprites that cover the screen, and a few large ones that do not */
    for (int few = 0; few < 2; few++) {
        scene(); show(0, 0, 0, 0, 0, 0); now++;
        for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < SCREEN_W; x++) if (!few || x > 180) rec[0][y][x] = (HdRec){screenful(x, y) & 0x7FFF, 0, 4, 5, 3, 0};
        HdSnap n = {.frame = now, .rec = {rec[0], rec[1]}, .line = {line[0], line[1]}, .beside = {side[0], side[1]}}; float f = side_read(&n, 0, 0, 0, out);
        CHECK(f == !few, "%s: %.1f", few ? "a large sprite at the edge changes the picture's shape" : "a picture made of sprites is to have plain sides", (double)f);
    }
    /* one whose edge is even: its colours go on, line by line */
    scene(); show(0, 0, 0, 0, 0, 0); now++;
    for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < SCREEN_W; x++) rec[0][y][x] = (HdRec){x > 20 && x < 230 ? screenful(x, y) & 0x7FFF : y < 40 ? 0x7C1F : 0x1234, 0, 4, 5, 3, 0};
    { HdSnap n = {.frame = now, .rec = {rec[0], rec[1]}, .line = {line[0], line[1]}, .beside = {side[0], side[1]}}; side_read(&n, 0, 0, 0, out); }
    int off_ = 0; for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) off_ += out[y][x].c1 != (y < 40 ? 0x7C1F : 0x1234); CHECK(!off_, "the even edge of a picture goes on: %d are other", off_);
    /* one colour everywhere, with the 3D on and nothing in it, after a page with black sides: between two scenes the sides have that colour, too */
    scene(); show(screenful, 0, 0, 0, 0, 0); show(0, 0, 0, 0, 0, 1); { int c = 0; for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) c += out[y][x].c1 != 0x1111; CHECK(!c, "a picture of one colour has other sides: %d", c); }
    /* a HUD before a page with plain sides: it stays where the DS has it, and does not jump when the sides open while it is there */
    { static HdHud u; const int cut[3] = {1, 0, 0}; int is[3];
      for (int i = 0; i < 3; i++) {
          if (cut[i]) { scene(); show(0, 0, 0, 0, 0, 0); now += 100; }
          for (int f = 0; f < 60; f++) { show(i ? 0 : screenful, i ? dots : 0, 0, 0, i ? f : 0, 0); memset(u.on, i < 2, sizeof u.on); now++; HdSnap n = {.frame = now, .rec = {rec[0], rec[1]}, .line = {line[0], line[1]}, .beside = {side[0], side[1]}, .hud = &u}; side_read(&n, 0, 0, 0, out); }
          is[i] = side_home[0];
      }
      CHECK(is[0] && !is[2], "a HUD before plain sides, open ones, and open ones after it was away: %d %d %d", is[0], is[1], is[2]); }
    /* bars above and below made of sprites */
    scene(); show(0, dots, 0, 0, 0, 0); now++;
    for (int y = 0; y < SCREEN_H; y++) if (y < 16 || y > 175) for (int x = 0; x < SCREEN_W; x++) rec[0][y][x] = (HdRec){y > 4 && y < 12 && x > 60 && x < 190 && x % 7 < 4 ? 0x7FFF : 0, 0, 4, 5, 3, 0};
    { HdSnap n = {.frame = now, .rec = {rec[0], rec[1]}, .line = {line[0], line[1]}, .beside = {side[0], side[1]}}; side_read(&n, 0, 0, 0, out); }
    int lit = 0; for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) lit += out[y][x].id1 == 4 && out[y][x].c1;
    CHECK(count(4) == 32 * 2 * SIDE && !lit, "bars of sprites go on, the text on them does not: %d, %d", count(4), lit);
    /* a pattern that scrolls fast is no new scene each time, and one full screen after another changes at once */
    scene(); show(0, dots, 0, 0, 0, 0); int turns = 0; for (int i = 0; i < 100; i++) turns += show(0, dots, 0, 0, i * 5, 0) != 0; CHECK(!turns, "a pattern that scrolls changes its shape %d times", turns);
    /* a figure turning in 3D before a painted page that ends at the edges: its sides are plain, with nothing of the backdrop there */
    scene(); show(0, screenful, 0, 0, 0, 1); now += 100;
    for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < SCREEN_W; x++) rec[0][y][x] = (HdRec){screenful(x, y) & 0x7FFF, 0, side[0][y].id[1], 5, 0, 0};
    { HdSnap n = {.frame = now, .has3d = 1, .rec = {rec[0], rec[1]}, .line = {line[0], line[1]}, .beside = {side[0], side[1]}}; float to = side_read(&n, 0, 0, 3, out); CHECK(to == 1, "a page behind 3D that ends at the edges has sides plain by %.2f", (double)to); }
    CHECK(!left_out(2, 0) && !left_out(2, 1), "a map that ends beside the screen counts as one whose sides were left out");
    /* a place that is written for the screen alone: old things lie beside it. Plain, and for as long as the scene is there */
    for (int first = 0; first < 2; first++) CHECK(!left_out(1, first) && left_out(0, first) == 3, "a map written as a whole, and for the screen alone: %d, %d", left_out(1, first), left_out(0, first));
    other_ = 16; scene(); show(place, 0, 1, 0, 128, 0); for (int i = 0; i < 40; i++) { fell = i / 2; show(place, 0, 1, 0, 128, 0); }
    { float f = show(place, 0, 1, 0, 128, 0); CHECK(f == 0 && count(1), "a place that scrolls has plain sides: %.1f", (double)f); }
    old_ = 1; for (int i = 0; i < 12; i++) show(place, 0, 1, 0, 128, 0);
    old_ = 0; { float least = 1; for (int i = 0; i < 80; i++) { fell = 20 + i / 2; least = fminf(least, show(place, 0, 1, 0, 128 + i / 4, 0)); } CHECK(least == 1 && plain_sides() && !out[0][0].c1, "old pieces of map beside a place come and go: %.1f", (double)least); } fell = 0;
    scene(); { float f = show(street, 0, 1, 0, 128, 0); CHECK(f == 1 && plain_sides(), "a place with a hole in its map right beside the screen has sides plain by %.1f", (double)f); } other_ = 0;
    /* a circle that closes and opens, and a wipe with teeth: they go on beside the screen as if it were wider */
    scene(); show(dots, 0, 0, 0, 0, 0);
    for (wide_ = 155; wide_ > 20; wide_ -= 6) { int m = wipe(ring, 3); CHECK(m < 60, "a circle of %.0f that closes: %d columns are wrong", (double)wide_, m); }
    for (; wide_ < 215; wide_ += 6) { int m = wipe(ring, 4); CHECK(m < 60, "a circle of %.0f that opens: %d columns are wrong", (double)wide_, m); }
    now += 100; show(dots, 0, 0, 0, 0, 0);
    for (mid = 238; mid > -90; mid -= 13) { int m = wipe(teeth, 4); CHECK(m < 200, "teeth at %.0f that come in: %d columns are wrong", (double)mid, m); }
    { float t, a = hung(1, 0, &t); CHECK(a < -42 && t < -10, "a sky hung up just beyond the screen's edges ends at %.0f, texel %.0f", (double)a, (double)t); a = hung(0, 0, &t); CHECK(a > -12, "one whose picture does not repeat is drawn out to %.0f", (double)a); a = hung(1, 1, &t); CHECK(a > -12, "one that ends on one side alone is drawn out to %.0f", (double)a); }
    CHECK(!framed(), "a picture before a view does not keep its shape, or its edges do not go on");
    { int one; CHECK(framed_edge(0, &one) && !one, "a frame's even edge does not go on line by line"); CHECK(!framed_edge(1, &one), "a frame's streaked edge is smeared outwards"); }
    CHECK(!disc_grows(1) && !disc_grows(1.004f) && !disc_grows(1.015f) && !disc_grows(.99f), "a wipe's circle as wide as the screen gets bars at its sides");
    CHECK(covers(1) == 2 * SCREEN_H && !covers(0), "a wipe far larger than the screen covers %d lines at its sides, one of the screen's size %d", covers(1), covers(0));
    float tx; float x = sheet(0, 0, 40, &tx); CHECK(x > 171, "a sheet that gets lighter downwards ends at %.0f", (double)x);
    x = sheet(1u << 30 | 3u << 16, 256, 40, &tx); CHECK(x > 171 && fabsf(tx - (128 + x)) < 1, "a pattern goes on to %.0f, with the texel %.0f", (double)x, (double)tx);
    x = sheet(1u << 30, 256, 40, &tx); CHECK(x < 129, "a picture that does not come round was made wider: %.0f", (double)x);
    x = sheet(1u << 30 | 3u << 16, 60, 40, &tx); CHECK(x < 129, "a picture that is there once was made wider: %.0f", (double)x);
    x = masked(1.1f, 0); CHECK(x > 171, "a wipe's mask leaves the display open from %.0f on", (double)x);
    x = masked(1.1f, 1); CHECK(x < 142, "a picture with a hole was taken for a wipe's mask: %.0f", (double)x);
    x = tinted(1.06f, 1.06f); CHECK(x > 171, "a tint a little larger than the DS's screen ends at %.0f", (double)x);
    x = tinted(.4f, 1.06f); CHECK(x < 137, "a thing that leaves the screen on one side was made wider: %.0f", (double)x);
    x = sheet(0, 0, 90, &tx); CHECK(x < 129, "a sheet with other colours at its right was made wider: %.0f", (double)x);
    memory();
    if (!bad) printf("ok: what goes on beside the screen does, and what does not is not made up\n");
    return bad;
}
