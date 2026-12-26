/* What is shown beside the DS's own columns (hd_side.c): layers of each kind, made up line by line, and what is to come of them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../runtime/hd_int.h"
static int bad;
#define CHECK(c, ...) do { if (!(c)) { printf("FAILED: " __VA_ARGS__); printf("\n"); bad = 1; } } while (0)
static HdRec rec[2][SCREEN_H][SCREEN_W]; static HdLine line[2][SCREEN_H]; static HdSide side[2][SCREEN_H];
static HdRec out[SCREEN_H][2 * SIDE];
static u32 now = 100;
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
#define AT(x) d[b]((x) + at & m, y)
            D->kind[bg] = 1; D->cnt[bg] = (u16)(b | (wide[b] ? 0x4000 : 0)); D->round[bg] = !wide[b]; D->at[bg] = (s16)(at & 511);
            for (int x = 0; x < SIDE; x++) { D->bg[bg][0][x] = AT(x - SIDE); D->bg[bg][1][x] = AT(256 + x); }
            for (int x = 0; x < SIDE_IN; x++) { D->in[bg][0][x] = AT(x); D->in[bg][1][x] = AT(256 - SIDE_IN + x); }
            int same = 1; for (int x = 1; x < 256; x++) same &= AT(x) == AT(0);
            if (same) D->again[bg] = 0x80; else for (int k = 0; k < 5; k++) { int n = 0; for (int x = 0; x + (8 << k) < 256; x++) n += AT(x) != AT(x + (8 << k)); D->again[bg] |= (u8)((n <= 3) << k); }
            for (int x = 0; x < SCREEN_W; x++) if (AT(x)) rec[0][y][x] = (HdRec){(u16)(AT(x) & 0x7FFF), 0, (u8)bg, 5, (u8)(three ? 1 : 3), rec[0][y][x].fl};
        }
        if (three) { D->is3d = 1; }
        if (front) { D->id[D->nseq] = 1; D->pr[D->nseq++] = 0; }
        if (three) { D->id[D->nseq] = 0; D->pr[D->nseq++] = 1; }
        if (back) { D->id[D->nseq] = 2; D->pr[D->nseq++] = 2; }
    }
    HdSnap n = {.frame = now, .has3d = three, .rec = (const void *)rec, .line = (const void *)line, .beside = (const void *)side};
    return side_read(&n, 0, 0, three * 3, out);
}
static void scene(void) { now += 100; for (int i = 0; i < 1; i++) show(0, 0, 0, 0, 0, 0); now += 100; }       /* something else in between */
static u16 dots(int x, int y) { int u = x % 32 - 16, v = y % 32 - 16; return u * u + v * v < 90 ? 0xFFFF : 0x9ABC; }
static u16 panel(int x, int y) { return x > 10 && x < 246 && y > 10 && y < 182 ? (u16)(0x8000 | (x * 7 + y * 13) % 900) : 0; }
static u16 screenful(int x, int y) { return (u16)(0x8000 | ((x / 9 * 37 + y / 7 * 11) % 31) * 0x421); }
static u16 level(int x, int y) { int h = 120 + (x / 40 * 29) % 50; return y > h ? (u16)(0x8200 + x / 8 % 4) : 0; }
static u16 sky(int x, int y) { (void)x; return (u16)(0x8000 | (y / 12) << 10 | 0x100); }
static u16 half(int x, int y) { return x < 264 ? (y > 130 ? 0x8210 + (x * 5 + y * 3) % 7 : 0) : 0; }
static u16 box(int x, int y) { return y > 140 && y < 180 ? ((x > 60 && x < 90) ? 0xFFFF : 0x8421) : 0; }
static u16 clouds(int x, int y) { int u = (x + y / 40 * 90) % 256; return u < 60 && y % 40 < 14 ? 0xFFFF : 0; }
static int count(u8 id) { int c = 0; for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) c += out[y][x].id1 == id; return c; }
int main(void) {
    const int all = SCREEN_H * 2 * SIDE;
    scene(); CHECK(show(panel, dots, 0, 0, 0, 0) == 0 && count(2) == all, "a menu on a pattern: the pattern goes on, %d of %d", count(2), all);
    int off = 0; for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < SIDE; x++) off += (out[y][x].c1 | 0x8000) != dots((x - SIDE) & 255, y);
    CHECK(!off, "%d pixels of the pattern are out of step", off);
    scene(); CHECK(show(screenful, 0, 0, 0, 0, 0) == 1, "a full picture with nothing beside it is to fill the display");
    scene(); CHECK(show(level, sky, 1, 1, 40, 0) == 0 && count(2) > 0 && count(1) > all / 8, "a level goes on at the sides");
    scene(); CHECK(show(half, sky, 1, 1, 0, 0) == 1, "a level whose next tiles are missing is to fill the display");
    scene(); for (int i = 0; i < 300; i++) { float f = show(level, sky, 1, 1, i, 0); CHECK(f == 0, "a level that scrolls changes its shape at %d", i); if (f) break; }
    scene(); show(box, sky, 0, 1, 0, 0);
    int text = 0; for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) text += out[y][x].c1 == 0x7FFF;
    CHECK(!text && count(1) > 3000, "a box's bar goes on, its text does not: %d, %d", text, count(1));
    scene(); show(clouds, sky, 0, 1, 0, 0); for (int i = 0; i < 90; i++) show(clouds, sky, 0, 1, i / 4, 0);
    CHECK(count(1) > 500, "clouds that drift come round: %d", count(1));
    scene(); CHECK(show(panel, 0, 0, 0, 0, 1) == 0 && !count(1), "a panel over 3D that goes on: the 3D beside it");
    scene(); CHECK(show(screenful, 0, 0, 0, 0, 1) == 1, "a full picture over 3D is to fill the display");
    /* a pattern that scrolls fast is no new scene each time, and one full screen after another changes at once */
    scene(); show(0, dots, 0, 0, 0, 0); int turns = 0; for (int i = 0; i < 100; i++) turns += show(0, dots, 0, 0, i * 5, 0) != 0; CHECK(!turns, "a pattern that scrolls changes its shape %d times", turns);
    if (!bad) printf("ok: what goes on beside the screen does, and what does not is not made up\n");
    return bad;
}
