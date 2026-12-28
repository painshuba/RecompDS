/* A camera that keeps how wide it sees is found when the divider gets that number (runtime/aspect.c), is made wide, and goes back. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../runtime/nds.h"
static int bad;
#define CHECK(c, ...) do { if (!(c)) { printf("FAILED: " __VA_ARGS__); printf("\n"); bad = 1; } } while (0)
static Nds *s;
static void w32(u32 a, u32 v) { memcpy(s->ram + (a & 0x3FFFFF), &v, 4); }
static void w16(u32 a, u16 v) { memcpy(s->ram + (a & 0x3FFFFF), &v, 2); }
static u32 r32(u32 a) { u32 v; memcpy(&v, s->ram + (a & 0x3FFFFF), 4); return v; }
int main(int argc, char **argv) {
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : 0;
    static u8 rom[1 << 24]; u32 n = f ? (u32)fread(rom, 1, sizeof rom, f) : 0;
    if (!n || !(s = nds_create(rom, n))) { printf("no ROM\n"); return 1; }
    const u32 cam = 0x02200000, sp = 0x02300000;
    for (int thumb = 0; thumb < 2; thumb++) {
        const u32 code = 0x02100000 + (u32)thumb * 0x1000;
        for (u32 a = sp - 0x200; a < sp + 0x400; a += 4) w32(a, 0);
        for (u32 a = cam; a < cam + 0x100; a += 4) w32(a, 0x1555);      /* others like it are not touched: only what is taken from there */
        if (thumb) { w16(code, 0x6B6A); w16(code + 2, 0xF000); w16(code + 4, 0xF800); w32(sp + 0x14, code + 6 + 1); }     /* LDR r2, [r5, #0x34]; BL */
        else { w32(code, 0xE5952034); w32(code + 4, 0xEB000000); w32(sp + 0x14, code + 8); }
        w32(sp + 8, cam);                                               /* r5, saved by the function that divides */
        s->arm9.r[13] = sp;
        CHECK(aspect_seen(s, 0x1555, 171, 0) == 0x1555 && r32(cam + 0x34) > 0x1C71, "a camera is not made wide (%x)", r32(cam + 0x34));
        int others = 0; for (u32 a = cam; a < cam + 0x100; a += 4) others += a != cam + 0x34 && r32(a) != 0x1555;
        CHECK(!others, "%d other numbers were changed", others);
        CHECK(aspect_seen(s, r32(cam + 0x34), 171, 0) == 0x1555 && r32(cam + 0x34) > 0x1C71, "its projection is to stay as it was");
        CHECK(aspect_seen(s, r32(cam + 0x34), 128, 0) == 0x1555 && r32(cam + 0x34) == 0x1555, "without widescreen it goes back (%x)", r32(cam + 0x34));
        w32(cam + 0x34, 0x1555 + 0x830); CHECK(aspect_seen(s, 0x1555 + 0x830, 171, 0) == 0x1555 && r32(cam + 0x34) > 0x1555 + 0x830, "a state of a version that made it less wide: %x", r32(cam + 0x34));
        CHECK(aspect_seen(s, r32(cam + 0x34), 128, 0) == 0x1555, "and back");
        CHECK(aspect_seen(s, 0x1234, 171, 0) == 0x1234 && aspect_seen(s, 0x1000, 171, 0) == 0x1000, "other numbers are divided by as they are");
    }
    /* a camera with planes: they are opened with it, and closed again; made anew by the same call each time, that call gets the wide number */
    const s32 made[4][3] = {{0, -0xFF1, -0x15F}, {0, 0xFF1, -0x15F}, {0xFE5, 0, -0x1D2}, {-0xFE5, 0, -0x1D2}};
    #define PLANES() for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) w32(cam + 0x40 + (u32)(i * 16 + k * 4), k < 3 ? (u32)made[i][k] : 0)
    #define OPEN() ((double)-(s32)r32(cam + 0x68) / (s32)r32(cam + 0x60) / (0x15F / 4081.))
    w32(cam + 0x34, 0x1555); PLANES(); for (int i = 0; i < 12; i++) aspect_seen(s, r32(cam + 0x34), 171, 0);
    CHECK(OPEN() > 2.2 && OPEN() < 2.4 && r32(cam + 0x60) + r32(cam + 0x70) == 0, "the sides of its view stay narrow: %.2f", OPEN());
    CHECK(r32(cam + 0x34) == 0x1555, "a camera with sides needs no wide number: the game looks for what is under the stylus by it (%x)", r32(cam + 0x34));
    u32 got = 0; for (int i = 0; i < 6; i++) { s->arm9.r[14] = 0x100; got = aspect_seen(s, r32(cam + 0x34), 171, 0); if (got < 0x2000) PLANES(); s->arm9.r[14] = 0x200; CHECK(aspect_seen(s, r32(cam + 0x34), 171, 0) == 0x1555, "its projection is wide"); }
    CHECK(got > 0x2000, "who makes the planes is not found");
    for (int i = 0; i < 12; i++) aspect_seen(s, r32(cam + 0x34), 128, 0);
    CHECK(OPEN() > 1.3 && OPEN() < 1.36, "and back: %.2f", OPEN());
    if (!bad) printf("ok: a camera sees wider, and its projection stays\n");
    return bad;
}
