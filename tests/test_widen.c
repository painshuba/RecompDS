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
    CHECK(BOX() == 1 && r.site[0].key == 0x02000024 && r.site[0].side == 3, "a box on the ground about the view: %d places", r.nsite);
    const u32 z = box[12]; box[12] = 0xB2666000; CHECK(!BOX(), "a box about a person was made wide");       /* z made positive, too */
    box[12] = z; box[14] = 0xE1A00000; CHECK(!BOX(), "a box with no near side was made wide");
    if (!bad) printf("ok: sprites that a game leaves out beside the screen are found\n");
    return bad;
}
