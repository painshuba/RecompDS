/* A game that leaves out by itself what is outside its view asks its camera how wide that is: a number, 4/3, that lies somewhere in the camera's own memory
 * and that the same camera makes its projection from. For a wide display the first is to be wider and the second is not, since the picture is widened when
 * it is drawn, and places on the screen that the game works out with its projection stay right.
 *
 * Every DS game divides by that number, on the divider at 4000290h, when it makes a projection (the SDK's MTX_Perspective does). When it is seen there,
 * the camera is looked for: the calls that led here are on the stack, the code before each says at which offset it took numbers from memory, and
 * the stack and the registers have the addresses it took them from. Where such a place holds 4/3 it is made wide, and stays so for all others who read it; the divider
 * takes it for 4/3 again. With widescreen off it goes back the same way.
 *
 * Some cameras work out the four sides of their view from it once, when they are made, and ask by those from then on whether a house is in view: a plane each,
 * through the eye, as a vector across it of length 1. The two upright ones have no y and are each other's mirror image, the two others have no x, and how
 * steep the ones are to the others is that same number: nothing else in a camera looks like that. The upright ones are then turned outwards. A game that makes
 * them anew for each picture, and asks by them at once, gets the wide number for that: the call after whose division they were narrow again is remembered.
 * Where a camera has such planes they are what it asks by, and its number goes back: a game that looks for the place under the stylus takes that from there, and
 * would look nearly twice as far out as the finger is. */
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
#define NCAM 4
static struct { u32 at, planes; } cams[NCAM]; static int ncam; static u32 looked, maker, last_call, no_maker; static int narrow_again;          /* where the number was found, and the first of the planes that go with it */
static double steep(s32 across, s32 z) { return (double)(z < 0 ? -z : z) / (across < 0 ? -across : across); }
/* two of them at a, `far` bytes from one to the other: k: 0 the upright ones, 1 the others. How steep they are, or 0 */
static double pair(Nds *s, u32 a, int k, u32 far) {
    const s32 p = (s32)any32(s, a + 4 * (u32)k), o = (s32)any32(s, a + 4 * (u32)!k), z = (s32)any32(s, a + 8);
    if (!p || o || !z || p > 0x1002 || p < -0x1002 || z < -0x1000 || z > 0x1000 || p != -(s32)any32(s, a + far + 4 * (u32)k) || any32(s, a + far + 4 * (u32)!k) || z != (s32)any32(s, a + far + 8)) return 0;
    const double l = (double)p * p + (double)z * z;
    return l > 0xFF0 * 0xFF0 && l < 0x1010 * 0x1010 ? steep(p, z) : 0;
}
static int open_planes(Nds *s, u32 a, u32 want) {        /* a: the upright ones. 0: they are not there */
    const u32 far = a & 1 ? 12 : 16; a &= ~3u;
    double up = pair(s, a, 0, far), side = 0;
    if (up <= 0) return 0;
    side = pair(s, a - 2 * far, 1, far); if (side <= 0) side = pair(s, a + 2 * far, 1, far);
    if (side <= 0) return 0;
    const double is = up / side * 4096, to = want; int ok = 0;
    for (int i = 0; i < 3; i++) { const double g = 0x1555 + (i ? i == 1 ? WIDE : WIDER : 0); ok |= is > g * .97 && is < g * 1.03; }
    if (!ok) return 0;
    if (is > to * .97 && is < to * 1.03) return 1;
    const double t = side * to / 4096, x = 1 / __builtin_sqrt(1 + t * t); const s32 nx = (s32)(x * 4096 + .5), nz = (s32)any32(s, a + 8) < 0 ? -(s32)(x * t * 4096 + .5) : (s32)(x * t * 4096 + .5);        /* they look outwards, or inwards */
    for (u32 k = 0; k < 2; k++) { const u32 b = a + k * far; const s32 v = (s32)any32(s, b) < 0 ? -nx : nx; memcpy(at(s, b), &v, 4); memcpy(at(s, b + 8), &nz, 4); }
    narrow_again |= to > 5800 && is < 5800;
    if (aspect_log) fprintf(stderr, "aspect: planes at %08x, %.3f to %.3f\n", a, is / 4096, to / 4096);
    return 1;
}
/* Planes that lie at a place of their own, made once for a whole race or level, and are only turned with the camera for each picture: where, the game's code tells (aot/widen.c). Once a frame */
void aspect_planes(Nds *s, int reach, int range) {
    const u32 want = 0x1555 + (reach <= 130 || range < 0 ? 0 : reach <= 177 ? WIDE : WIDER);
    for (u32 i = 0; i < s->arm9.nsites; i++) if (s->arm9.sites[i].side == 11) { narrow_again = 0; open_planes(s, s->arm9.sites[i].key | 1, want); }
}
/* the cameras known, as the number is read by one of them */
static void view_sides(Nds *s, u32 want) {
    for (int i = 0; i < ncam; i++) {
        const u32 A = cams[i].at;
        if (any32(s, A) != want && !narrow(any32(s, A))) { cams[i] = cams[--ncam]; i--; continue; }
        if (cams[i].planes && open_planes(s, cams[i].planes, want)) continue;
        cams[i].planes = 0;
        static u32 turn; if (turn++ % 5) continue;           /* not each time: most games have none */
        for (u32 d = 0; d < 0x200 && !cams[i].planes; d += 4) for (u32 k = 0; k < 2; k++) if (A + d + 48 < 0x02400000u && open_planes(s, (A + d) | k, want)) { cams[i].planes = (A + d) | k; break; }
    }
}
/* the divider got v to divide by; reach: half of how wide the picture is, in DS pixels. What it is to divide by.
 * range: Load range. Only with -1 does it matter: what a camera sees decides in some games who moves, too (Zelda's villagers), so it is asked for no more than the picture needs */
u32 aspect_seen(Nds *s, u32 v, int reach, int range) {
    const u32 own = narrow(v), want = own + (reach <= 130 || range < 0 ? 0 : reach <= 177 ? WIDE : WIDER);
    if (!own) return v;
    /* who divides: the call that led here and the one before it */
    u32 call = s->arm9.r[14];
    for (u32 a = s->arm9.r[13] & ~3u, i = 0; i < 24; i++, a += 4) { const u32 w = any32(s, a); Site z = {.noff = 0}; if ((w >> 24 == 2 || w >> 20 == 0x01F || w >> 20 == 0x1FF) && site(s, w, &z)) { call = call * 31 + w; break; } }
    const int known = cams[0].planes != 0;
    narrow_again = 0;
    view_sides(s, want);
    if (narrow_again && known) {
        if (last_call == maker) no_maker = maker, maker = 0;             /* it had the wide one, and they are narrow all the same: it makes something else with it */
        else if (last_call != no_maker) maker = last_call;
    }
    if (aspect_log > 1) fprintf(stderr, "aspect: @%u %x by %08x, maker %08x not %08x, planes %x %s\n", s->frame, v, call, maker, no_maker, cams[0].planes, narrow_again ? "narrow again" : "");
    last_call = call;
    if (maker && call == maker && want != own) {
        for (int i = 0; i < ncam; i++) if (any32(s, cams[i].at) == v && !cams[i].planes) memcpy(at(s, cams[i].at), &want, 4);
        return want;
    }
    int back = 0;
    for (int i = 0; i < ncam; i++) if (cams[i].planes) { if (any32(s, cams[i].at) != own) memcpy(at(s, cams[i].at), &own, 4); back = 1; }
    if (back && s->frame - looked < 60) return own;
    if (v == want) {                            /* as it is every time but the first */
        if (ncam || s->frame - looked < 60) return own;            /* in a state it was made wide before anyone here saw where */
    }
    looked = s->frame;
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
        int j = 0; while (j < ncam && cams[j].at != a) j++;
        if (!(a & 3) && a >> 24 == 2 && any32(s, a) == v && !(j < ncam && cams[j].planes)) {
            memcpy(at(s, a), &want, 4); hits++;
            if (j == ncam && ncam < NCAM) cams[ncam++] = (typeof(cams[0])){a, 0};
            if (aspect_log) fprintf(stderr, "aspect: %08x (%08x+%x) %x to %x\n", a, from[i], t.off[k], v, want); }
    }
    if (aspect_log) { static int told; if (told++ < 200) fprintf(stderr, "aspect: %x seen, %d calls, %d offsets, %d addresses, %d changed; pc %08x lr %08x sp %08x\n", v, calls, t.noff, n, hits, c->r[15], c->r[14], c->r[13]); }
    return own;
}
