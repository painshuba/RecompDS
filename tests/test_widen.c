/* The places where a game asks whether a sprite is on the screen (aot/widen.c), in the ways compilers write them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../aot/aot.h"
static int bad;
#define CHECK(c, ...) do { if (!(c)) { printf("FAILED: " __VA_ARGS__); printf("\n"); bad = 1; } } while (0)
static Rom look(const u32 *w, int n) {
    static u8 mark[4096]; static Seg s; Rom r = {0};
    memset(mark, 0, sizeof mark); for (int i = 0; i < n; i++) mark[i * 2] = M_VISIT_A;
    s = (Seg){.cpu = 9, .addr = 0x02000000, .len = (u32)n * 4, .data = (void *)(size_t)w, .mark = mark};
    r.seg = &s; r.nseg = 1; widen(&r, 9); return r;
}
static int has(const Rom *r, int i, int side) { for (int k = 0; k < r->nsite; k++) if (r->site[k].key == 0x02000000u + (u32)i * 4 && r->site[k].side == side && !r->site[k].shift) return 1; return 0; }
int main(void) {
    /* adds r1, r5, r9; bmi back; cmp r5, #256; bgt back; the same for y: each way out goes back to the caller */
    u32 back[] = {0xE0951009, 0x48BD47F0, 0x412FFF1E, 0xE3550C01, 0xC8BD47F0, 0xC12FFF1E, 0xE0940000, 0x48BD47F0, 0x412FFF1E, 0xE35400C0, 0xC8BD47F0, 0xC12FFF1E, 0xE1A03B85, 0xE12FFF1E};
    Rom r = look(back, 14);
    CHECK(r.nsite == 2 && has(&r, 0, 1) && has(&r, 3, -1), "ways out that go back: %d places", r.nsite);
    back[12] = 0xE1A00000; r = look(back, 14);                          /* its x is not cut to nine bits: it is not about a sprite */
    CHECK(!r.nsite, "a question about something else was changed");
    /* adds r0, r6, r8; bmi 1f; cmp r6, #256; ble 2f; 1: b away; 2: the same for y */
    u32 own[] = {0xE0960008, 0x4A000001, 0xE3560C01, 0xDA000000, 0xEA000005, 0xE0950004, 0x4A000001, 0xE35500C0, 0xDA000000, 0xEA000000, 0xE1A03B86, 0xE12FFF1E};
    r = look(own, 12);
    CHECK(r.nsite == 2 && has(&r, 0, 1) && has(&r, 2, -1), "a way out for each direction: %d places", r.nsite);
    own[7] = 0xE3550064; r = look(own, 12);                             /* 100 and not 192 */
    CHECK(!r.nsite, "a compare with 256 alone was changed");
    /* mvn r0, #15; cmp r5, r0; ble out; cmp r5, #272; bge out; cmp r4, r0; ble out; cmp r4, #208; bge out; then a call that draws it */
    u32 room[] = {0xE3E0000F, 0xE1550000, 0xDA000007, 0xE3550E11, 0xAA000005, 0xE1540000, 0xDA000003, 0xE35400D0, 0xAA000001, 0xE3A0009F, 0xEB000100, 0xE12FFF1E};
    r = look(room, 12);
    CHECK(r.nsite == 2 && has(&r, 1, 1) && has(&r, 3, -1), "the same room on all sides: %d places", r.nsite);
    room[7] = 0xE35400C8; r = look(room, 12);                           /* 200: less room below than at the right */
    CHECK(!r.nsite, "a compare with another box was changed");
    /* a model on the ground of a world, about the point the camera looks at: d = |x - view.x|; d > r7: out; z > r8: out; z < -r9: out */
    u32 box[] = {0xE59F2048, 0xE590105C, 0xE5923000, 0xE0414003, 0xE3540000, 0xB2644000, 0xE5901064, 0xE5923008, 0xE0416003, 0xE1540007, 0xCA000004, 0xE1560008, 0xCA000002, 0xE2699000, 0xE1560009, 0xAA000001, 0xE3A00001, 0xE12FFF1E, 0xE3A00000, 0xE12FFF1E, 0x021C309C};
    #define BOX() (r = look(box, 20), r.seg->len = sizeof box, widen(&r, 9), r.nsite)
    CHECK(BOX() == 3 && r.site[0].key == 0x02000024 && r.site[0].side == 3 && r.site[0].shift == 7 && r.site[1].key == 0x0200002C && r.site[1].shift == 8 && r.site[2].key == 0x02000038, "a box on the ground about the view: %d places", r.nsite);
    const u32 z = box[12]; box[12] = 0xB2666000; CHECK(!BOX(), "a box about a person was made wide");       /* z made positive, too */
    box[12] = z; box[14] = 0xE1A00000; CHECK(!BOX(), "a box with no near side was made wide");
    /* a world drawn square by square: from 4 squares before the view to 14 behind it, and in each row from 9 at the right to 9 at the left; asked inside: is it farther than 14 and a bit? */
    u16 rows[] = {0x4810, 0x1809, 0x2004, 0x6178, 0x480F, 0x1812, 0x2009, 0x6138, 0x68FA, 0x490E, 0x428A, 0xDD00, 0x46C0, 0x480D, 0x1A09, 0x6938, 0x1E40, 0x6138, 0x2008, 0x43C1, 0x6938, 0x4288, 0xDAF0,
        0x4808, 0x1A09, 0x6978, 0x1E40, 0x6178, 0x200D, 0x43C1, 0x6978, 0x4288, 0xDAE2, 0x4770, 0x8000, 0, 0x2000, 1, 0x3E00, 0xFFFE, 0x2000, 0};
    #define ROWS() (memset(mark, 0, sizeof mark), memset(mark, M_VISIT_T, 34), s = (Seg){.cpu = 9, .addr = 0x02000000, .len = sizeof rows, .data = (void *)rows, .mark = mark}, r = (Rom){.seg = &s, .nseg = 1}, widen(&r, 9), r.nsite)
    static u8 mark[256]; static Seg s; int n = ROWS();
    #define AT(i, d, by) ({ int f_ = 0; for (int k = 0; k < r.nsite; k++) f_ |= r.site[k].key == (0x02000001u + 2 * (i)) && r.site[k].side == (d) && r.site[k].shift == (by); f_; })
    CHECK(n == 5 && AT(5, 4, 5 * 0x2000) && AT(6, 4, 5) && AT(21, 5, 5) && AT(31, 5, 4) && AT(10, 5, 4 * 0x2000), "a world drawn square by square: %d places", n);
    rows[6] = 0x2008; CHECK(!ROWS(), "loops that do not begin where their place does were changed");
    /* the four edges of a box about the camera, from numbers: x - 16, x + 16, z - 26, z + 10 (ldr r2, [r5]; ldr r1, =..; subs; adds; ldr r1, [r5, #8]; ...) */
    u16 four[] = {0xB500, 0x682A, 0x4905, 0x1A50, 0x1850, 0x68A9, 0x4804, 0x1A08, 0x4804, 0x180E, 0x4770, 0x46C0, 0x46C0, 0x46C0, 0, 1, 0xA000, 1, 0xA000, 0};
    #define FOUR() (memset(mark, 0, sizeof mark), memset(mark, M_VISIT_T, 14), s = (Seg){.cpu = 9, .addr = 0x02000000, .len = sizeof four, .data = (void *)four, .mark = mark}, r = (Rom){.seg = &s, .nseg = 1}, widen(&r, 9), r.nsite)
    n = FOUR(); CHECK(n == 4 && AT(3, 6, 7) && AT(4, 6, 7) && AT(7, 6, 8) && AT(9, 6, 8), "four edges of a box about the camera: %d places", n);
    four[16] = 0x6000; four[17] = 0; CHECK(!FOUR(), "a box that reaches no farther away than near was made wide");
    /* ldr r2, [r4, #0xbc] after a call; cmp r1, #0; lslne r2, r2, #1; cmp r0, r2; ble: how far away a thing is drawn */
    u32 glass[] = {0xEB000100, 0xE59F1020, 0xE59420BC, 0xE5D11000, 0xE3510000, 0x11A02082, 0xE1500002, 0xDA000001, 0xE3A00000, 0xE12FFF1E, 0xE3A00001, 0xE12FFF1E};
    r = look(glass, 12); CHECK(r.nsite == 1 && r.site[0].key == 0x02000018 && r.site[0].side == 3 && r.site[0].shift == 7, "a distance that a glass doubles: %d places", r.nsite);
    glass[5] = 0xE1A02082; r = look(glass, 12); CHECK(!r.nsite, "a distance that is always doubled was changed");
    /* the screen's four corners, each handed to one routine that takes it back into the world: r0, r1; the 0 of y is copied from x once */
    u32 seen_[] = {0xE92D4010, 0xE3A00000, 0xE1A01000, 0xEB000040, 0xE3A000FF, 0xE3A01000, 0xEB00003D, 0xE3A00000, 0xE3A010BF, 0xEB00003A, 0xE3A000FF, 0xE3A010BF, 0xEB000037, 0xE8BD8010};
    r = look(seen_, 14); int all = r.nsite == 4; for (int k = 0; k < r.nsite; k++) all &= r.site[k].side == 7 && r.site[k].shift == k && r.site[k].key == 0x0200000Cu + 12 * (u32)k;
    CHECK(all, "the screen's corners: %d places", r.nsite);
    seen_[12] = 0xEB000038; r = look(seen_, 14); CHECK(!r.nsite, "corners handed to different routines were moved");
    /* a level written into its map as the camera goes: column(view + 288), column(view - 32), row(view - 32), and in row a loop of (256 + 64) / 8 tiles */
    u32 fill[] = {0xE92D4010, 0xE1D407F6, 0xE2800E12, 0xEB00000A, 0xE1D407F6, 0xE2400020, 0xEB000007, 0xE1D407F6, 0xE2400020, 0xEB000009, 0xE8BD8010, 0, 0, 0, 0,
        0xE92D4010, 0xE2800406, 0xE1C010B0, 0xE8BD8010, 0, 0xE92D4010, 0xE2800406, 0xE1C010B0, 0xE3530028, 0xBAFFFFFC, 0xE8BD8010};
    r = look(fill, 26); int kinds = 0; for (int k = 0; k < r.nsite; k++) { const u32 i = (r.site[k].key - 0x02000000u) / 4; kinds += (i == 2 && r.site[k].side == 10 && r.site[k].shift == 24) || (i == 5 && r.site[k].side == 10) || (i == 8 && r.site[k].side == 8) || (i == 23 && r.site[k].side == 9 && r.site[k].shift == 6); }
    CHECK(r.nsite == 4 && kinds == 4, "a level written into its map: %d places, %d right", r.nsite, kinds);
    fill[16] = 0xE1A00000; r = look(fill, 26); CHECK(!r.nsite, "a routine that knows no map in video memory was changed");
    /* the four sides of a view worked out from one number and kept: both calls that divide it by 4/3 */
    #define DATA(a, code) (memset(mark, 0, sizeof mark), ({ for (int k_ = 0; k_ < (code); k_++) mark[k_ * 2] = M_VISIT_A; }), s = (Seg){.cpu = 9, .addr = 0x02000000, .len = sizeof a, .data = (void *)a, .mark = mark}, r = (Rom){.seg = &s, .nseg = 1}, widen(&r, 9), r.nsite)
    u32 view[] = {0xE92D4000, 0xE59000F0, 0xE59F2050, 0xE59F1050, 0xE5820000, 0xEB000040, 0xE59F2048, 0xE59F103C, 0xE5820000, 0xE5910000, 0xE59F1034, 0xEB00003A, 0xE59F1028, 0xE59F2030, 0xE59F4034, 0xE591C000, 0xE260E000, 0xE59F0024, 0xE26C3000, 0xE582E000, 0xE5803000, 0xE584C000, 0xE8BD4000, 0xE12FFF1E, 0x02000400, 0x00001555, 0x02000404, 0x02000408, 0x0200040C, 0x02000410};
    n = DATA(view, 24); CHECK(n == 2 && r.site[0].side == 11 && r.site[1].side == 11 && r.site[0].key + r.site[1].key == 0x04000000 + 4 * 16, "the sides of a view: %d places", n);
    view[25] = 0x1000; CHECK(!DATA(view, 24), "a division by something else was changed");
    /* the rectangle about an opening's corners: least and most of x, then of y */
    u32 door[] = {0xE92D4010, 0xE3A00601, 0xE3A03703, 0xE5941000, 0xE1510005, 0xB1A05001, 0xE1510000, 0xC58D100C, 0xE5941004, 0xE59D0010, 0xE1510000, 0xE59D0014, 0xC58D1010, 0xE1510000, 0xB58D1014, 0xE8BD8010};
    r = look(door, 16); CHECK(r.nsite == 2 && r.site[0].key == 0x02000010 && r.site[0].side == 12 && r.site[0].shift == 1 && r.site[1].key == 0x02000018 && r.site[1].side == 13, "an opening that is looked through: %d places", r.nsite);
    door[2] = 0xE3A03702; r = look(door, 16); CHECK(!r.nsite, "a rectangle about something else was changed");
    /* four planes turned with the camera, one after the other */
    u32 four_[] = {0xE92D4010, 0xE59F003C, 0xE59F203C, 0xE28D1000, 0xEB0000FA, 0xE59F0034, 0xE59F2034, 0xE28D1000, 0xEB0000F6, 0xE59F002C, 0xE59F202C, 0xE28D1000, 0xEB0000F2, 0xE59F0024, 0xE59F2024, 0xE28D1000, 0xEB0000EE, 0xE8BD8010, 0x02000800, 0x02000900, 0x0200080C, 0x0200090C, 0x02000818, 0x02000918, 0x02000824, 0x02000924};
    n = DATA(four_, 18); CHECK(n == 1 && r.site[0].side == 14 && r.site[0].key == 0x02000800, "four planes of a view: %d places", n);
    four_[24]++; CHECK(!DATA(four_, 18), "four things that do not lie side by side were taken for planes");
    if (!bad) printf("ok: sprites that a game leaves out beside the screen are found\n");
    return bad;
}
