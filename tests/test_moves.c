/* What is a move between two steps of a game, and where things are on the way (runtime/moves.c). */
#include <stdio.h>
#include "../runtime/nds.h"
#include "../runtime/moves.h"
static int bad;
#define CHECK(c, ...) do { if (!(c)) { bad++; printf("test_moves: line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static Moves m; static u32 now = 1;
static u8 io[192][0x70], oam[0x400];
static void put(int y, int off, u32 v, int n) { memcpy(io[y] + off, &v, (size_t)n); }
static void all(int off, int v) { for (int y = 0; y < 192; y++) put(y, off, (u32)v, 2); }
static void spr(int i, int x, int y, int tile) { const u16 a[3] = {(u16)(y & 255), (u16)((x & 511) | 1 << 14), (u16)tile}; memcpy(oam + i * 8, a, 6); }       /* 16 x 16 */
static void begin(void) {       /* mode 0, backgrounds 0 and 1 of 256 x 256, sprites */
    memset(&m, 0, sizeof m); memset(io, 0, sizeof io); memset(oam, 0, sizeof oam);
    for (int i = 0; i < 128; i++) oam[i * 8 + 1] = 2;
    for (int y = 0; y < 192; y++) put(y, 0, 0x11300, 4);
    now += 10;
}
static u8 mine[192][0x70]; static u8 on_way[0x400];
static int frame(void) {        /* one of the DS's; which part of a move it was drawn with once more */
    int part = 0;
    for (int y = 0; y < 192; y++) { moves_line(&m, now, y, io[y], oam, 0, 0); memcpy(mine[y], io[y], 0x70); if (m.part) moves_mix(&m, y, mine[y]); }
    if (m.part) memcpy(on_way, m.oam, sizeof on_way);
    part = m.part; moves_end(&m); now++;
    return part;
}
static int step(int n) { int c = 0; for (int i = 0; i < n; i++) c += frame() > 0; return c; }        /* a step of the game: n frames, how many of them had a picture on the way */
static int reg(int y, int off) { u16 v; memcpy(&v, mine[y] + off, 2); return v; }
static int sx(int i) { u16 v; memcpy(&v, on_way + i * 8 + 2, 2); return v & 511; }
static int sy(int i) { return on_way[i * 8]; }
int main(void) {
    /* a page slides up as Animal Crossing's do, its window and the sprites on it with it: 84, 60, 36, 12 lines */
    static const int at[] = {320, 404, 464, 500, 512}, want[5][2] = {{0}, {0}, {424, 444}, {476, 488}, {504, 508}};
    begin();
    for (int y = 0; y < 192; y++) put(y, 0, 0x13300, 4);
    all(0x40, 0x00FF); all(0x48, 0x3F); all(0x4A, 0x3D);
    for (int k = 0; k < 5; k++) {
        const int top = 512 - at[k] > 0 ? 512 - at[k] : 0;
        all(0x16, at[k] & 511); all(0x44, top << 8 | 192); if (k == 4) for (int y = 0; y < 192; y++) put(y, 0, 0x11300, 4);
        spr(0, 50, 10, 1); for (int i = 0; i < 6; i++) if (top + 20 + i * 20 < 192) spr(1 + i, 30, top + 20 + i * 20, 7); else oam[(1 + i) * 8 + 1] = 2;
        CHECK(frame() == 0, "the first frame of a step");
        for (int j = 1; j < 3; j++) {
            const int part = frame();
            CHECK(part == (k > 1 ? j : 0), "step %d frame %d: part %d", k, j, part);
            if (part && k > 1) {
                const int v = want[k][j - 1];
                CHECK(reg(9, 0x16) == v && reg(180, 0x16) == v, "the page is at %d, not %d", reg(9, 0x16), v);
                CHECK(reg(9, 0x44) == ((512 - v) << 8 | 192), "its window at %04x with the page at %d", reg(9, 0x44), v);
                CHECK(sy(0) == 10 && sx(0) == 50, "what stands stays");
                for (int i = 0; i < 6; i++) if (top + 20 + i * 20 < 192) CHECK(sy(1 + i) == ((512 - v + 20 + i * 20) & 255), "sprite %d is at %d, the page at %d", i, sy(1 + i), 512 - v);
            }
        }
    }
    /* what stands costs nothing, and a game that moves in every frame has nothing in between */
    CHECK(step(9) == 0, "nothing moves");
    int c = 0; for (int k = 0; k < 20; k++) { all(0x10, k * 5); spr(0, k * 5, 40, 1); c += step(1); } CHECK(!c && !m.frames, "60 a second: %d", c);
    /* no way there: a jump, back and forth, the first step, another map, another mode, a pixel at a time */
    static const struct { int x[4], cnt[4]; u32 disp[4]; int n; const char *what; } no[] = {
        {{0, 10, 20, 30}, {0}, {0}, 2, "a steady scroll"}, {{0, 90, 180, 14}, {0}, {0}, 0, "jumps"}, {{0, 10, 0, 10}, {0}, {0}, 0, "back and forth"}, {{0, 0, 0, 10}, {0}, {0}, 0, "a first step"},
        {{0, 10, 20, 30}, {0, 0, 0, 0x100}, {0}, 0, "another map"}, {{0, 10, 20, 30}, {0}, {0, 0, 0, 0x400}, 0, "another layer comes"}, {{0, 1, 2, 3}, {0}, {0}, 0, "a pixel at a time"}, {{250, 5, 16, 27}, {0}, {0}, 2, "round the map's edge"}};
    for (u32 i = 0; i < sizeof no / sizeof *no; i++) {
        begin(); c = 0;
        for (int k = 0; k < 4; k++) { all(0x10, no[i].x[k]); all(8, no[i].cnt[k]); for (int y = 0; y < 192; y++) put(y, 0, 0x11300 | no[i].disp[k], 4); c = step(3); }
        CHECK(c == no[i].n, "%s: %d pictures on the way", no[i].what, c);
    }
    /* sprites by themselves: a walk; its tile changes; a flicker; two alike that change places in the list */
    begin(); for (int k = 0; k < 4; k++) { spr(3, 40 + k * 6, 80, 5); c = step(2); } CHECK(c == 1 && sx(3) == 55, "a walk: %d at %d", c, sx(3));
    begin(); for (int k = 0; k < 4; k++) { spr(3, 40 + k * 6, 80, 5 + k); c = step(2); } CHECK(!c, "a new picture at every step");
    begin(); for (int k = 0; k < 4; k++) { spr(3, 40 + k * 6, 80, 5); spr(4, 40 + k * 6, 96, 9 + k); c = step(2); } CHECK(c == 1 && sx(3) == 55 && sx(4) == 55, "one half of a figure has a new picture: %d, %d", sx(3), sx(4));
    begin(); for (int k = 0; k < 6; k++) { spr(3, k & 1 ? 40 : 180, 80, 5); c = step(2); CHECK(!c, "a flicker"); }
    begin(); for (int k = 0; k < 4; k++) { spr(k & 1, 40 + k * 6, 80, 5); spr(!(k & 1), 150, 80, 5); c = step(2); } CHECK(!c || (sx(0) == 150 || sx(1) == 150), "two change places");
    /* a round window that closes: the edges of all lines go, or none */
    for (int last = 0; last < 2; last++) {
        begin(); c = 0;
        for (int y = 0; y < 192; y++) put(y, 0, 0x13300, 4);
        all(0x44, 192); all(0x48, 0x3F); all(0x4A, 0x20);
        for (int k = 0; k < 3; k++) { for (int y = 0; y < 192; y++) { const int r = 90 - k * 12; put(y, 0x40, last && k == 2 && y == 100 ? 0x0A20 : (u32)((128 - r + y % 8) << 8 | (128 + r - y % 8)), 2); } c = step(3); }
        CHECK(c == (last ? 0 : 2), "a round window: %d", c);
        if (!last) for (int y = 0; y < 192; y++) CHECK(reg(y, 0x40) == ((128 - 70 + y % 8) << 8 | (128 + 70 - y % 8)), "line %d is torn: %04x", y, reg(y, 0x40));
    }
    printf(bad ? "test_moves: %d wrong\n" : "test_moves: ok\n", bad);
    return bad != 0;
}
