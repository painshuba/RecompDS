/* A game that leaves out by itself what is outside its view asks its camera how wide that is: a number, 4/3, that lies somewhere in the camera's own memory
 * and that the same camera makes its projection from. For a wide display the first is to be wider and the second is not, since the picture is widened when
 * it is drawn, and places on the screen that the game works out with its projection stay right.
 *
 * Every DS game divides by that number, on the divider at 4000290h, when it makes a projection (the SDK's MTX_Perspective does). When it is seen there,
 * the camera is looked for: the calls that led here are on the stack, the code before each says at which offset it took numbers from memory, and
 * the stack and the registers have the addresses it took them from. Where such a place holds 4/3 it is made wide, and stays so for all others who read it; the divider
 * takes it for 4/3 again. With widescreen off it goes back the same way. */
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "nds.h"

#define LOW 0x1540u             /* 4/3 is 1555h, and some games are a little off it */
#define HIGH 0x1560u
#define WIDE 0xF70u             /* added to it: 2.3, which is 16:9 and a quarter more: things are to be there before they come into the picture */
#define WIDER 0x170Bu           /* 2.77: 2.22 and a quarter more */
static u32 narrow(u32 v) {                      /* what it is without that; 0: no such number. A state may be from a version that added something else */
    const u32 was[] = {0, WIDE, WIDER, 0x830, 0xE40};
    for (int i = 0; i < 5; i++) if (v - was[i] >= LOW && v - was[i] <= HIGH) return v - was[i];
    return 0;
}

static u8 *at(Nds *s, u32 a) {                  /* memory without side effects */
    u8 *p = a < 0x10000000u ? s->arm9.rp[a >> PAGE_SHIFT] : 0;
    return p ? p + (a & 0xFFC) : a >> 24 == 2 ? s->ram + (a & 0x3FFFFC) : 0;
}
static u32 any32(Nds *s, u32 a) { const u8 *p = at(s, a); u32 v = 0; if (p) memcpy(&v, p, 4); return v; }
static u32 any16(Nds *s, u32 a) { return any32(s, a & ~3u) >> (a & 2) * 8 & 0xFFFF; }

typedef struct { u32 off[24], lit[16]; int noff, nlit; } Site;
static void add(u32 *l, int *n, int max, u32 v) { for (int i = 0; i < *n; i++) if (l[i] == v) return; if (*n < max) l[(*n)++] = v; }
/* what the code before a call takes from memory. ret: where the call returns to; 0 when there is no call */
static int site(Nds *s, u32 ret, Site *o) {
    if (ret & 1) {
        u32 a = (ret & ~1u) - 4;
        if ((any16(s, a) & 0xF800) != 0xF000 || (any16(s, a + 2) & 0xE800) != 0xE800) { a += 2; if ((any16(s, a) & 0xFF80) != 0x4780) return 0; }
        for (int i = 0; i < 40; i++) {
            u32 w = any16(s, a -= 2);
            if (w >> 11 == 13) add(o->off, &o->noff, 24, (w >> 6 & 31) * 4);
            else if (w >> 11 == 9) add(o->lit, &o->nlit, 16, any32(s, ((a + 4) & ~3u) + (w & 255) * 4));
            else if ((w & 0xFF00) == 0xB500 || (w & 0xFF00) == 0xBD00) break;             /* another function */
        }
    } else {
        u32 a = ret - 4, w = any32(s, a);
        if ((ret & 2) || (w >> 25 != 0x7D && (w >> 24 & 15) != 11 && (w & 0x0FFFFFD0) != 0x012FFF10)) return 0;
        for (int i = 0; i < 40; i++) {
            w = any32(s, a -= 4);
            if ((w & 0x0F700000) == 0x05100000) {               /* LDR, an offset before */
                u32 k = w & 0xFFF, up = w >> 23 & 1;
                if ((w >> 16 & 15) == 15) add(o->lit, &o->nlit, 16, any32(s, up ? a + 8 + k : a + 8 - k)); else if (up) add(o->off, &o->noff, 24, k);
            } else if ((w & 0x0FFF4000) == 0x092D4000 || (w & 0x0FFFFFFF) == 0x012FFF1E) break;
        }
    }
    return 1;
}

int aspect_log;
/* the divider got v to divide by; reach: half of how wide the picture is, in DS pixels. What it is to divide by */
u32 aspect_seen(Nds *s, u32 v, int reach) {
    const u32 own = narrow(v), want = own + (reach <= 130 ? 0 : reach <= 177 ? WIDE : WIDER);
    if (!own) return v;
    if (v == want) return own;                  /* as it is every time but the first */
    Cpu *c = &s->arm9;
    u32 from[96]; int n = 0, calls = 0, hits = 0;
    Site t = {.noff = 0};
    for (int i = 0; i < 13; i++) if (c->r[i] >> 24 == 2) add(from, &n, 96, c->r[i]);
    for (u32 a = (c->r[13] & ~3u) - 96, i = 0; i < 136 && calls < 10; i++, a += 4) {        /* recompiled code may not have written its last push down yet */
        u32 w = any32(s, a);
        if (w >> 24 != 2 && w >> 20 != 0x01F && w >> 20 != 0x1FF) continue;
        if (site(s, w, &t)) calls++; else if (!(w & 3)) add(from, &n, 96, w);
    }
    for (int i = 0; i < t.nlit; i++) if (t.lit[i] >> 24 == 2) {         /* a camera at a fixed place, or a pointer to one there */
        add(from, &n, 96, t.lit[i]);
        for (int k = 0; k < t.noff; k++) { u32 p = any32(s, t.lit[i] + t.off[k]); if (p >> 24 == 2 && !(p & 3)) add(from, &n, 96, p); }
    }
    for (int i = 0; i < n; i++) for (int k = 0; k < t.noff; k++) {
        const u32 a = from[i] + t.off[k];
        if (!(a & 3) && a >> 24 == 2 && any32(s, a) == v) { memcpy(at(s, a), &want, 4); hits++; if (aspect_log) fprintf(stderr, "aspect: %08x (%08x+%x) %x to %x\n", a, from[i], t.off[k], v, want); }
    }
    if (aspect_log) { static int told; if (told++ < 200) fprintf(stderr, "aspect: %x seen, %d calls, %d offsets, %d addresses, %d changed; pc %08x lr %08x sp %08x\n", v, calls, t.noff, n, hits, c->r[15], c->r[14], c->r[13]); }
    return own;
}
