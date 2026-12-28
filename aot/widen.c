/* Finds where a game asks "is this on the screen?" by itself, before it hands a sprite or a model over: in widescreen such a question is to be answered
 * for the picture that is shown. What it looks like is much the same in every game: a place is compared with 256 and another with 192 (as whole pixels or
 * with 4, 8 or 12 bits behind the point), and with nothing or the thing's own size below, and each time the same way leads past the drawing:
 *
 *     cmp x, #-w;  blt out;  cmp x, #256;  bge out;  cmp y, #-h;  blt out;  cmp y, #192;  bge out
 *
 * The compiler (a64.c) then moves x by the width of the sides, Cpu.beside, for the first two of these: 0 when the picture is as the DS has it, so nothing
 * is different then. The game's own code and memory stay as they are. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aot.h"

typedef struct { u32 a, w; int len; } I;
typedef struct { int rn, reg, known, sum; s32 v; } Cmp;       /* rn against v, or against a register that is not known; sum: not a compare but rn and reg added up, to see whether that is below nothing */

static u32 g32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u32 g16(const u8 *p) { return (u32)(p[0] | p[1] << 8); }

/* what a register holds at instruction n, if that was put there a little before */
static int constant(const Seg *s, const I *q, int n, int t, int r, s32 *v) {
    for (int i = n - 1; i >= 0 && i >= n - 14; i--) {
        u32 w = q[i].w;
        if (t) {
            if ((w >> 11) == 4 && (int)(w >> 8 & 7) == r) { *v = (s32)(w & 255); return 1; }
            if ((w >> 11) == 9 && (int)(w >> 8 & 7) == r) { u32 l = ((q[i].a + 4) & ~3u) + (w & 255) * 4 - s->addr; if (l + 4 > s->len) return 0; *v = (s32)g32(s->data + l); return 1; }
            if ((w >> 11) == 0 && (int)(w & 7) == r) { s32 u; if (!constant(s, q, i, t, (int)(w >> 3 & 7), &u)) return 0; *v = (s32)((u32)u << (w >> 6 & 31)); return 1; }
            if ((w & 0xFFC7) == (0x43C0u | (u32)r)) { s32 u; if (!constant(s, q, i, t, (int)(w >> 3 & 7), &u)) return 0; *v = ~u; return 1; }      /* mvn */
            if ((w >> 13) <= 1 && (w >> 11) != 5 && (int)((w >> 13) == 1 ? w >> 8 & 7 : w & 7) == r) return 0;
            if ((w >> 10) == 16 && (int)(w & 7) == r && (w >> 6 & 15) != 8 && (w >> 6 & 15) != 10 && (w >> 6 & 15) != 11) return 0;
            if (((w >> 12) == 5 || (w >> 13) == 3 || (w >> 12) == 8) && (w >> 11 & 1) && (int)(w & 7) == r) return 0;
            if ((w >> 12) == 9 && (w >> 11 & 1) && (int)(w >> 8 & 7) == r) return 0;
        } else {
            if ((int)(w >> 12 & 15) != r) continue;
            if ((w & 0x0FEF0000) == 0x03A00000) { *v = (s32)ror32(w & 255, (w >> 8 & 15) * 2); return 1; }
            if ((w & 0x0FEF0000) == 0x03E00000) { *v = (s32)~ror32(w & 255, (w >> 8 & 15) * 2); return 1; }
            if ((w & 0x0F7F0000) == 0x051F0000) { u32 l = q[i].a + 8 + (w & (1u << 23) ? w & 0xFFF : 0u - (w & 0xFFF)) - s->addr; if (l + 4 > s->len) return 0; *v = (s32)g32(s->data + l); return 1; }
            if (((w >> 25 & 7) <= 1 && !((w >> 23 & 3) == 2)) || ((w >> 26 & 3) == 1 && (w >> 20 & 1))) return 0;
        }
    }
    return 0;
}
static int compare(const Seg *s, const I *q, int n, int t, Cmp *c) {
    u32 w = q[n].w;
    c->reg = -1; c->known = 1; c->sum = 0;
    if (!t && (w & 0xFFF00FF0) == 0xE0900000) { c->rn = (int)(w >> 16 & 15); c->reg = (int)(w & 15); c->known = 0; c->sum = 1; return c->rn != 15 && c->reg != 15; }
    if (t) {
        if ((w >> 11) == 5) { c->rn = (int)(w >> 8 & 7); c->v = (s32)(w & 255); return 1; }
        if ((w & 0xFFC0) == 0x4280) { c->rn = (int)(w & 7); c->reg = (int)(w >> 3 & 7); }
        else if ((w & 0xFF00) == 0x4500) { c->rn = (int)((w & 7) | (w >> 4 & 8)); c->reg = (int)(w >> 3 & 15); }
        else return 0;
    } else {
        int neg = (w & 0x0FF0F000) == 0x03700000;
        if ((w & 0x0FF0F000) == 0x03500000 || neg) { c->rn = (int)(w >> 16 & 15); c->v = (s32)ror32(w & 255, (w >> 8 & 15) * 2); if (neg) c->v = -c->v; return 1; }
        if ((w & 0x0FF0F010) != 0x01500000) return 0;
        c->rn = (int)(w >> 16 & 15); c->reg = (int)(w & 15);
        if (w & 0xFE0) { c->known = 0; return 1; }              /* shifted by a constant: twice its size, say */
    }
    c->known = constant(s, q, n, t, c->reg, &c->v);
    return 1;
}
/* the branch that goes by it: its condition, where it leads; -1: none. Others that do not touch the flags may lie between. Going back to the caller is one
 * too: it leads to 1, wherever in the routine it stands. */
static int branch(const I *q, int n, int m, int t, u32 *to, u32 *next) {
    for (int i = n + 1; i < m && i <= n + (t ? 3 : 7); i++) {
        u32 w = q[i].w;
        if (t) {
            if ((w >> 12) == 13 && (w >> 8 & 15) < 14) { *to = q[i].a + 4 + (u32)((s32)(s8)(w & 255) * 2); *next = q[i].a + 2; return (int)(w >> 8 & 15); }
            if ((w >> 13) < 3 && (w >> 10) != 17 && (w >> 11) != 9 && (w >> 12) != 5) return -1;
        } else {
            if ((w >> 28) < 14 && ((w & 0x0FFFFFFF) == 0x012FFF1E || (w & 0x0FFF8000) == 0x08BD8000)) { *to = 1; *next = q[i].a + 4; return (int)(w >> 28); }
            if ((w & 0x0F000000) == 0x0A000000 && (w >> 28) < 14) { *to = q[i].a + 8 + (u32)((s32)(w << 8) >> 6); *next = q[i].a + 4; return (int)(w >> 28); }
            if ((w >> 26 & 3) == 0 && (w >> 20 & 1)) return -1;
            if ((w >> 25 & 7) >= 5) return -1;
        }
    }
    return -1;
}
/* a compare that sends what lies beyond an edge away: 1 at or over it, -1 below; out: where to */
static int sends(const Seg *s, const I *q, int n, int m, int t, Cmp *c, u32 *out) {
    u32 to, next;
    if (!compare(s, q, n, t, c)) return 0;
    int cc = branch(q, n, m, t, &to, &next);
    if (c->sum) { *out = to; return cc == 4 ? -1 : 0; }
    switch (cc) {
    case 10: case 12: *out = to; return 1;                          /* ge gt; without a sign it is about something else: a touch, a colour */
    case 11: case 13: case 4: *out = to; return -1;                 /* lt le mi */
    default: return 0;
    }
}
static int scale_of(s32 v, s32 px) { static const int k[4] = {0, 12, 8, 4}; for (int i = 0; i < 4; i++) if (v == px << k[i] || v == (px << k[i]) - 1 || v == (px - 1) << k[i]) return k[i]; return -1; }

/* Is it a sprite for the 2D engine that is asked about? Then its x is cut to nine bits soon after. The same question before something is painted into a
 * picture in memory, 256 across, must be left alone: beyond its edge lies something else. */
static int sprite(const Seg *s, const I *q, int n, int m, int t, int far) {
    for (int i = n + 1; i < m && i <= n + far; i++) {
        u32 w = q[i].w;
        if (t) {
            if ((w >> 11) == 9) { u32 l = ((q[i].a + 4) & ~3u) + (w & 255) * 4 - s->addr; if (l + 4 <= s->len && g32(s->data + l) == 0x1FF) return 1; }
            if ((w >> 11) == 0 && (w >> 6 & 31) == 23) return 1;           /* lsl #23 */
        } else {
            if ((w & 0x0F7F0000) == 0x051F0000) { u32 l = q[i].a + 8 + (w & (1u << 23) ? w & 0xFFF : 0u - (w & 0xFFF)) - s->addr; if (l + 4 <= s->len && g32(s->data + l) == 0x1FF) return 1; }
            if ((w & 0x0FEF0FF0) == 0x01A00B80) return 1;                   /* lsl #23 */
        }
        
    }
    return 0;
}

/* Some engines keep the size of the view in memory and ask once for everything: (x - view + w) > (width + 2w), without a sign. What is what cannot be told
 * from the compare, so these are known by the whole of the routine, wherever a version of a game has it. at: the compares about x, from its beginning */
typedef struct { const u32 *w; int n, at[4]; s32 more[4]; } Known;           /* more: no compare, but a number that is so much more in a wide picture */
/* New Super Mario Bros.: is an enemy or an item out of the picture? In a level, and in one that goes round */
static const u32 smb_out[] = {0xE92D40F0, 0xE24DD024, 0xE5906004, 0xE5915000, 0xE59F307C, 0xE59FE07C, 0xE0865005, 0xE5907008, 0xE5916004, 0xE59F4070, 0xE591C008, 0xE591000C, 0xE7941102, 0xE045400C, 0xE79EE102, 0xE0876006, 0xE0441001, 0xE7933102, 0xE0864000, 0xE0844003, 0xE081308C, 0xE08E108C, 0xE1530001};
static const u32 smb_round[] = {0xE92D40F0, 0xE24DD024, 0xE59F40F0, 0xE5907004, 0xE594C000, 0xE5916000, 0xE59F50E4, 0xE59F40E4, 0xE5913008, 0xE0876006, 0xE0466003, 0xE7944102, 0xE006600C, 0xE28CE001, 0xE7955102, 0xE046600E, 0xE0467005, 0xE006600C, 0xE0844083, 0xE0877083, 0xE1570004, 0xE3A07000, 0x92877001, 0xE1A03083, 0xE046C005, 0xE08CC003, 0x920770FF, 0xE15C0004, 0xE085C00E, 0x92877001, 0xE046C00C, 0xE045500E, 0x920770FF, 0xE08CC003, 0xE15C0004, 0x92877001, 0xE0465005, 0x920770FF, 0xE0853003, 0xE1530004};
/* The same game's pipes and other pieces of a level that are 3D: a row of squares of 16 from the left end of the view to the right one, for which there is room for 28: three more on each side,
 * and all of it is drawn from as much further left */
static const u32 smb_pieces[] = {0xE1A0362A, 0xE2022020, 0xE3C3300F, 0xE59F41B4, 0xE7989101, 0xE00A8004, 0xE007A004, 0xE7955101, 0xE1A04000, 0xE0866001, 0xE0891008, 0xE085000A, 0xE58D3000, 0xE21220FF, 0x0A000007, 0xE59F2188, 0xE5922000, 0xE3520000, 0x12842B01, 0x11D237B0, 0x159D2000, 0x10022003, 0x158D2000, 0xE59F2164, 0xE1A05627, 0xE0813002, 0xE0802002, 0xE3C5700F, 0xE2840D2F, 0xE3A01000, 0xE1A05823, 0xE1A0B822, 0xEB0114E4};
static const u32 smb_from[] = {0xE3A04801, 0xE2648000, 0xE7973101, 0xE59F5124, 0xE2469801, 0xE7957101, 0xE58D600C, 0xE1A05000, 0xE59F4114, 0xE59F6114, 0xE0854004, 0xE3A00030, 0xE0244091, 0xE0030008, 0xE58D3008, 0xE58D900C, 0xE0098008, 0xE269A000, 0xE58D2004, 0xE58D2014, 0xE58D0008};
static const Known known[] = {{smb_out, sizeof smb_out / 4, {22}}, {smb_round, sizeof smb_round / 4, {20, 27, 34, 39}},
    {smb_pieces, sizeof smb_pieces / 4, {2, 25}, {-48, 96 << 12}}, {smb_from, sizeof smb_from / 4, {13}, {-(48 << 12)}}};

/* The same with a way out for each direction, right behind its own two questions: adds r, x, w; bmi out; cmp x, #256; ble in; out: ... Is instruction n such
 * a compare with px? Then the sum's place, or -1. */
static int apart(const Seg *s, const I *q, int n, int m, s32 px) {
    Cmp c, z; u32 to, next, out;
    if (!compare(s, q, n, 0, &c) || c.sum || !c.known || scale_of(c.v, px) != 0) return -1;
    const int cc = branch(q, n, m, 0, &to, &next);
    if (cc != 13 && cc != 11) return -1;
    for (int b = n - 1; b >= 0 && b >= n - 4; b--) if (sends(s, q, b, m, 0, &z, &out) == -1 && z.sum && out == next && (z.rn == c.rn || z.reg == c.rn)) return b;
    return -1;
}

/* Models in a world that is seen from a fixed side are left out by a box on its ground about the point the camera looks at, kept in memory: so far to the
 * left or right, whichever, so far away and so near. In code:
 *
 *     d = x - [view]; if (d < 0) d = -d;  z = z - [view + 8];  d > a: out;  z > b: out;  z < -c: out
 *
 * A box about a thing or a person, for walking into it, is as deep before as behind, and its z is made positive, too: those are left alone. The compare
 * with a is the one to widen, and the other two by less: far away, on ground that is round, a house still stands high above the horizon when it is left
 * out. Is it instruction n? Where the other two are, then. */
static int loaded(const Seg *s, const I *q, int n, int t, int r, u32 *base, u32 *off) {        /* r was read from a fixed place in memory: base + off */
    for (int i = n - 1; i >= 0 && i >= n - 14; i--) {
        const u32 w = q[i].w; int rb; s32 v;
        if (t) {
            if ((w >> 11) == 13 && (int)(w & 7) == r) { rb = (int)(w >> 3 & 7); *off = (w >> 6 & 31) * 4; }
            else if (((w >> 11) == 9 && (int)(w >> 8 & 7) == r) || ((w >> 13) == 1 && (w >> 11) != 5 && (int)(w >> 8 & 7) == r) || ((w >> 13) == 0 && (int)(w & 7) == r) || ((w >> 10) == 16 && (int)(w & 7) == r)) return 0;
            else continue;
        } else {
            if ((int)(w >> 12 & 15) != r) continue;
            if ((w & 0x0FF00000) != 0x05900000) { if ((w >> 26 & 3) < 2) return 0; continue; }
            rb = (int)(w >> 16 & 15); *off = w & 0xFFF;
        }
        if (rb == 15 || !constant(s, q, i, t, rb, &v) || (u32)v >> 24 != 2) return 0;
        *base = (u32)v; return 1;
    }
    return 0;
}
static int minus(const Seg *s, const I *q, int n, int t, int *rd, u32 *base, u32 *off) {       /* rd = something - what is at a fixed place */
    const u32 w = q[n].w; int m;
    if (t) { if ((w >> 9) != 13) return 0; *rd = (int)(w & 7); m = (int)(w >> 6 & 7); }
    else { if ((w & 0x0FE00FF0) != 0x00400000) return 0; *rd = (int)(w >> 12 & 15); m = (int)(w & 15); }
    return loaded(s, q, n, t, m, base, off);
}
static int negated(const I *q, int n, int m, int t, int r) {              /* is r turned round within a few instructions? */
    for (int i = n + 1; i < m && i <= n + 4; i++) { const u32 w = q[i].w; if (t ? (w & 0xFFC7) == (0x4240u | (u32)r) && (int)(w >> 3 & 7) == r : (w & 0x0FE0FFFF) == (0x02600000u | (u32)r << 12) && (int)(w >> 16 & 15) == r) return 1; }
    return 0;
}
static int view_box(const Seg *s, const I *q, int n, int m, int t, int *far, int *near) {
    int rd, rz, dz = -1, cc; u32 at, off, at2, off2, out, to, next; Cmp c, z;
    if (!compare(s, q, n, t, &c) || c.sum || c.reg < 0 || ((cc = branch(q, n, m, t, &out, &next)) != 12 && cc != 10)) return 0;
    int d = n - 1;                              /* the difference in x, made positive */
    while (d >= 0 && d >= n - 24 && !(minus(s, q, d, t, &rd, &at, &off) && rd == c.rn)) d--;
    if (d < 0 || d < n - 24 || !negated(q, d, m, t, rd)) return 0;
    for (int i = d + 1; i < m && i <= n + 12 && dz < 0; i++) if (minus(s, q, i, t, &rz, &at2, &off2) && at2 == at && off2 == off + 8) dz = i;
    if (dz < 0 || negated(q, dz, m, t, rz)) return 0;
    *far = *near = 0;
    for (int i = dz + 1; i < m && i <= dz + 40; i++) if (compare(s, q, i, t, &z) && !z.sum && z.rn == rz && z.reg >= 0) {
        cc = branch(q, i, m, t, &to, &next);
        if (((cc == 12 || cc == 10) && to == out) || ((cc == 13 || cc == 11) && next == out)) *far = i;
        if (((cc == 11 || cc == 13) && to == out) || ((cc == 10 || cc == 12) && next == out)) *near = i;
    }
    return *far && *near;
}

/* A thing asked about by its middle, with the same room round the screen on all four sides: x <= -m, x >= 256 + m, y <= -m or y >= 192 + m, and it is left out. No picture in
 * memory is asked about like that, so nothing need be known of what is done with it. Is instruction n the question about the right side? Then the one about the left, or -1.
 * (With 64 or more even the largest sprite is handed over as far beside the screen as is ever shown.) The last of the four may let what follows it be done or not, instead of a branch, just before the way out. */
static int about(const Seg *s, const I *q, int n, int m, int t, int *k) {
    Cmp x, y, z, w; u32 out, to;
    if (sends(s, q, n, m, t, &x, &out) != 1 || !x.known || x.sum) return -1;
    const int from = n - 14 < 0 ? 0 : n - 14, end = n + 14 < m ? n + 14 : m;
    static const int by[4] = {0, 12, 8, 4};
    for (int i = 0; i < 4; i++) {
        const s32 room = (x.v >> by[i]) - 256;
        if (room < 4 || room >= 64 || x.v != (256 + room) << by[i]) continue;
        int left = -1, down = 0;
        for (int b = from; b < end; b++) if (b != n && compare(s, q, b, t, &y) && !y.sum) {
            const int is = sends(s, q, b, m, t, &z, &to);
            if (y.rn == x.rn) { if (is == -1 && to == out && (!y.known || y.v == -(room << by[i]) || y.v == 1 - (room << by[i]))) left = b; continue; }
            if (y.known && y.v == (192 + room) << by[i] && ((is == 1 && to == out) || (q[b].a < out && out <= q[b].a + 40)))
                for (int c = from; c < end; c++) down |= c != b && sends(s, q, c, m, t, &w, &to) == -1 && to == out && !w.sum && w.rn == y.rn && (!w.known || w.v < 0);
        }
        if (left >= 0 && down) { *k = by[i]; return left; }
    }
    return -1;
}

/* A world laid out in squares is often drawn square by square about the point the camera looks at: two loops, one in the other, that count down from n to -m
 * while a place goes down by the size of a square, from n of them beyond that point on. In code, for each of the two:
 *
 *     at = view + n * size;  i = n;   do { ... at -= size;  i -= 1; } while (i >= -m)
 *
 * The one with as many squares before as behind goes from right to left, and the other from near to far. Both are to begin or end further out: more to each
 * side for a wide picture, and a quarter more away from the camera, where trees on round ground came up as a whole when they already stood above the
 * horizon. What is asked inside about the distance of the last square goes with it.
 * Thumb code that keeps its counters in memory is all that is known to do so. */
typedef struct { int n, m, size, init, start, step, end; } Loop;
static int slot(u32 w, u32 op, int *r, u32 *where) { *r = (int)(w & 7); *where = w >> 3 & 255; return w >> 11 == op; }       /* ldr 13, str 12: which register, and base and offset together */
static int counts(const Seg *s, const I *q, int n, int m, Loop *l) {        /* does the counter of a loop go down at instruction n? */
    int r, r2; u32 at, at2; s32 v; Cmp c;
    if (n < 1 || n + 3 >= m || !slot(q[n - 1].w, 13, &r, &at) || !slot(q[n + 1].w, 12, &r2, &at2) || r2 != r || at2 != at || (q[n].w != (0x3801u | (u32)r << 8) && q[n].w != (0x1E40u | (u32)r << 3 | (u32)r))) return 0;
    l->step = n; l->end = l->init = l->start = -1; l->size = 0;
    for (int i = n + 2; i < m && i <= n + 10 && l->end < 0; i++) {
        u32 to, next; int cc;
        if (!compare(s, q, i, 1, &c) || c.sum || !c.known || c.v >= -1 || c.v < -64) continue;
        for (int k = i - 1; k > n + 1; k--) if (slot(q[k].w, 13, &r2, &at2) && r2 == c.rn && at2 == at && (cc = branch(q, i, m, 1, &to, &next)) >= 10 && cc <= 13) { l->end = i; l->m = -c.v; break; }
    }
    if (l->end < 0) return 0;
    for (int i = n - 2; i >= 0 && i >= n - 24 && !l->size; i--) if (q[i].w >> 9 == 13 && (q[i].w & 7) == (q[i].w >> 3 & 7) && constant(s, q, i, 1, (int)(q[i].w >> 6 & 7), &v) && v >= 256) l->size = v;
    if (!l->size) return 0;
    for (int i = n - 2; i >= 1 && l->init < 0; i--) if (slot(q[i].w, 12, &r, &at2) && at2 == at) {
        if (q[i - 1].w >> 8 != (0x20u | (u32)r) || (l->n = (int)(q[i - 1].w & 255)) < 2 || l->n > 64) return 0;
        l->init = i - 1;
    }
    for (int i = l->init - 1; i >= 0 && i >= l->init - 120 && l->start < 0; i--) if (q[i].w >> 9 == 12 && (q[i].w & 7) == (q[i].w >> 3 & 7) && constant(s, q, i, 1, (int)(q[i].w >> 6 & 7), &v) && v == l->n * l->size) l->start = i;
    return l->start >= 0;
}

/* How far away a thing may be and still be drawn is kept with the thing, and a game that lets the player look through a glass makes it twice as much then:
 *
 *     d = distance(camera, thing);  far = [thing + n];  if (looking) far <<= 1;  d > far: out
 *
 * So all else is ready for things farther away. Is instruction n that compare? The d is made less. */
static int twice(const I *q, int n, int m) {
    const u32 w = q[n].w; const int d = (int)(w >> 16 & 15), far = (int)(w & 15); u32 to, next;
    if (n < 4 || (w & 0xFFF0FFF0) != 0xE1500000 || q[n - 1].w != (0x11A00080u | (u32)far << 12 | (u32)far) || (q[n - 2].w & 0xFFF0FFFF) != 0xE3500000) return 0;
    const int cc = branch(q, n, m, 0, &to, &next); int own = 0;
    if (cc != 13 && cc != 12) return 0;
    for (int i = n - 3; i >= 0 && i >= n - 8; i--) {
        if ((q[i].w & 0xFFF0F000) == (0xE5900000u | (u32)far << 12) && (q[i].w >> 16 & 15) != 15) own = 1;
        else if (q[i].w >> 24 == 0xEB) return own && d == 0;
    }
    return 0;
}

static void put(WideSite **o, int *n, int *cap, WideSite s) {
    if (*n == *cap) { *cap = *cap ? *cap * 2 : 64; *o = realloc(*o, (size_t)*cap * sizeof **o); if (!*o) abort(); }
    (*o)[(*n)++] = s;
}

static void squares(const Seg *s, const I *q, int m, WideSite **o, int *n, int *cap) {
#define SITE(i, side, by) put(o, n, cap, (WideSite){q[i].a | 1, q[i].w, side, by})
    Loop in, out = {.step = -1};
    for (int i = 0; i < m; i++) {
        if (!counts(s, q, i, m, &in)) continue;
        /* the one round it comes after it */
        int found = 0;
        for (int k = i + 1; k < m && k < i + 80 && !found; k++) found = counts(s, q, k, m, &out) && out.size == in.size && out.init < in.init;
        const Loop *across = in.n == in.m ? &in : &out, *away = in.n == in.m ? &out : &in;
        if (!found || across->n != across->m || away->m <= away->n) continue;
        const int side = across->n / 2 + 1, far = (away->m + 3) / 4;
        SITE(across->start, 4, side * in.size); SITE(across->init, 4, side); SITE(across->end, 5, side); SITE(away->end, 5, far);
        for (int k = out.init; k < out.step; k++) { Cmp c; u32 to, next; int cc; if (compare(s, q, k, 1, &c) && c.known && !c.sum && c.v <= -away->m * in.size && c.v > -(away->m + 1) * in.size && (cc = branch(q, k, m, 1, &to, &next)) >= 10 && cc <= 13) SITE(k, 5, far * in.size); }
    }
#undef SITE
}

/* The same box asked about with the two places handed over by where they are in memory, and each edge of it worked out for itself:
 *
 *     x = [thing], X = [view];  x <= X - l: out;  x >= X + r: out;   z = [thing + 8], Z = [view + 8];  z <= Z - far: out;  z >= Z + near: out
 *
 * It is one about the camera and not about a thing when its four sides are numbers, as many to the left as to the right and more away than towards the player
 * (then the four edges are enough, wherever they are asked about), or when they are kept one after the other in memory. Each side is made longer where it is
 * taken from the place or added to it. The values in the registers are followed through the routine, whatever branches lie between. */
typedef struct { enum { SOME, AT, NUMBER, EDGE } is; int id, off, by, lid, loff, sign; s32 v; } Val;      /* AT: read from off behind address id; EDGE: that, and a limit (lid, loff, or v) added or taken away at instruction by */
typedef struct { Val a, e; int cc; } Asked;
static Val from(Val base, int off) { return base.is == SOME ? (Val){.is = AT, .id = base.id, .off = off} : base.is == NUMBER ? (Val){.is = AT, .id = ~base.v, .off = off} : (Val){.is = SOME}; }
static int four(const Val *e, int *across) {            /* the edges just worked out: do they make such a box? */
    s32 x[2] = {0, 0}, z[2] = {0, 0}; const int o = e[0].off < e[1].off ? e[0].off : e[1].off < e[2].off ? e[1].off : e[2].off;
    for (int k = 0; k < 4; k++) { if (e[k].id != e[0].id || e[k].v <= 0 || (e[k].off != o && e[k].off != o + 8)) return 0; (e[k].off == o ? x : z)[e[k].sign > 0] = e[k].v; }
    *across = o;
    return x[0] && x[0] == x[1] && z[1] && z[0] > z[1];
}
static void given(const Seg *s, const I *q, int m, int t, WideSite **o, int *n, int *cap) {
    Val r[16], e[4]; Asked had[4]; int ids = 1, nh = 0, ne = 0;
    for (int k = 0; k < 16; k++) r[k] = (Val){.is = SOME, .id = ids++};
    for (int i = 0; i < m; i++) {
        const u32 w = q[i].w; int rd = -1, a = -1, b = -1, sign = 0; Val v = {.is = SOME}; s32 num; Cmp c; u32 to, next;
        if (t ? (w & 0xFF00) == 0xB500 : (w & 0x0FFF4000) == 0x092D4000 || w == 0xE52DE004) { for (int k = 0; k < 16; k++) r[k] = (Val){.is = SOME, .id = ids++}; nh = ne = 0; continue; }
        if (t ? (w >> 11) == 0x1E : (w & 0x0F000000) == 0x0B000000) { for (int k = 0; k < 4; k++) r[k] = (Val){.is = SOME, .id = ids++}; continue; }
        if (t ? (w >> 11) == 0x1C : (w >> 24) == 0xEA) ne = 0;                     /* what follows is another case */
        if (compare(s, q, i, t, &c) && !c.sum && c.reg >= 0) {
            const int cc = branch(q, i, m, t, &to, &next);
            if (cc < 10 || cc > 13 || r[c.rn].is != AT || r[c.reg].is != EDGE) continue;
            if (nh == 4) { memmove(had, had + 1, sizeof *had * 3); nh--; }
            had[nh++] = (Asked){r[c.rn], r[c.reg], cc};
            int ok = nh == 4;
            for (int k = 0; k < 4 && ok; k++) ok = had[k].e.sign == (k & 1 ? 1 : -1) && (had[k].cc == 10 || had[k].cc == 12) == (k & 1) && had[k].a.id == had[0].a.id && had[k].e.id == had[0].e.id && had[k].a.off == had[0].a.off + (k > 1) * 8 && had[k].e.off == had[0].e.off + (k > 1) * 8 && had[k].e.lid && had[k].e.lid == had[0].e.lid && had[k].e.loff == had[0].e.loff + k * 4;
            if (ok && had[0].a.id != had[0].e.id) { for (int k = 0; k < 4; k++) put(o, n, cap, (WideSite){q[had[k].e.by].a | (u32)t, q[had[k].e.by].w, 6, k < 2 ? 7 : 8}); nh = 0; }
            continue;
        }
        if (t) {
            if ((w >> 11) == 13) { rd = (int)(w & 7); a = (int)(w >> 3 & 7); v = from(r[a], (int)(w >> 6 & 31) * 4); }
            else if ((w >> 11) == 9 || (w >> 11) == 4) { rd = (int)(w >> 8 & 7); if (constant(s, q, i + 1, t, rd, &num)) v = (Val){.is = NUMBER, .v = num}; }
            else if ((w >> 9) == 14 && !(w >> 6 & 7)) { rd = (int)(w & 7); v = r[w >> 3 & 7]; }
            else if ((w >> 9) == 12 || (w >> 9) == 13) { rd = (int)(w & 7); a = (int)(w >> 3 & 7); b = (int)(w >> 6 & 7); sign = (w >> 9) == 13 ? -1 : 1; }
            else if ((w >> 13) <= 1 && (w >> 11) != 5) rd = (int)((w >> 13) == 1 ? w >> 8 & 7 : w & 7);
            else if ((w >> 10) == 16) rd = (int)(w & 7);
            else if ((w >> 10) == 17 && (w >> 8 & 3) != 1 && (w >> 8 & 3) != 3) { rd = (int)((w & 7) | (w >> 4 & 8)); if ((w >> 8 & 3) == 2) v = r[w >> 3 & 15]; }
            else if (((w >> 13) == 3 || (w >> 12) == 8 || (w >> 12) == 9) && (w >> 11 & 1)) rd = (int)((w >> 12) == 9 ? w >> 8 & 7 : w & 7);
            else if ((w >> 12) == 5 && (w >> 9 & 7) >= 3) rd = (int)(w & 7);
            else if ((w >> 12) == 10) rd = (int)(w >> 8 & 7);
            else if ((w >> 11) == 0x19 || (w >> 9) == 0x5E) { for (int k = 0; k < 8; k++) if (w >> k & 1) r[k] = (Val){.is = SOME, .id = ids++}; continue; }
        } else {
            if ((w >> 28) == 15 || ((w >> 26 & 3) == 0 && (w >> 23 & 3) == 2 && !(w >> 20 & 1) && !(w >> 25 & 1))) continue;
            if ((w >> 25 & 7) == 4) { if (w >> 20 & 1) for (int k = 0; k < 16; k++) if (w >> k & 1) r[k] = (Val){.is = SOME, .id = ids++}; continue; }
            if ((w >> 25 & 7) > 3 || ((w >> 26 & 3) == 1 && !(w >> 20 & 1)) || ((w >> 26 & 3) == 0 && (w >> 23 & 3) == 2)) continue;
            rd = (int)(w >> 12 & 15); a = (int)(w >> 16 & 15);
            if ((w & 0x0FF00000) == 0x05900000 && a != 15) v = from(r[a], (int)(w & 0xFFF));
            else if (constant(s, q, i + 1, t, rd, &num) && (w >> 28) == 14) v = (Val){.is = NUMBER, .v = num};
            else if ((w & 0x0FFF0FF0) == 0x01A00000) v = r[w & 15];
            else if ((w & 0x0FE00FF0) == 0x00400000 || (w & 0x0FE00FF0) == 0x00800000) { b = (int)(w & 15); sign = (w & 0x00800000) ? 1 : -1; }
            else if ((w & 0x0FE00000) == 0x02400000 || (w & 0x0FE00000) == 0x02800000) { if (r[a].is == AT) v = (Val){.is = EDGE, .id = r[a].id, .off = r[a].off, .by = i, .v = (s32)ror32(w & 255, (w >> 8 & 15) * 2), .sign = (w & 0x00800000) ? 1 : -1}; }
            if ((w >> 28) != 14) v = (Val){.is = SOME};
        }
        if (sign && r[a].is == AT) {
            if (r[b].is == NUMBER) v = (Val){.is = EDGE, .id = r[a].id, .off = r[a].off, .by = i, .v = r[b].v, .sign = sign};
            else if (r[b].is == AT) v = (Val){.is = EDGE, .id = r[a].id, .off = r[a].off, .by = i, .lid = r[b].id, .loff = r[b].off, .sign = sign};
        }
        if (rd < 0) continue;
        if (v.is == SOME) v.id = ids++;
        if (v.is == EDGE && !v.lid) {
            if (ne == 4) { memmove(e, e + 1, sizeof *e * 3); ne--; }
            e[ne++] = v;
            int across = 0;
            if (ne == 4 && i - e[0].by < 40 && four(e, &across)) { for (int k = 0; k < 4; k++) put(o, n, cap, (WideSite){q[e[k].by].a | (u32)t, q[e[k].by].w, 6, e[k].off == across ? 7 : 8}); ne = 0; }
        }
        r[rd] = v;
    }
}

/* Which part of a world laid out in squares is in view is asked by some engines with the screen's four corners: each is taken back into the world by one and the same routine,
 *
 *     place(0, 0, depth, ...);  place(255, 0, ...);  place(0, 191, ...);  place(255, 191, ...)
 *
 * and what stands on the squares between the four places is drawn. The corners of a wider picture lie further out, and what stands just outside has a height and a shadow: they are
 * moved where they are handed over, at the call. Nothing else has all four corners of the screen in two registers side by side, for the same routine. */
static int is_edge(s32 v, s32 px) { return v == 0 ? 0 : v == px || v == px - 1 ? 1 : -1; }
static void corners(const I *q, int m, int t, const Seg *s, WideSite **o, int *n, int *cap) {
    struct { u32 to; int at, x, y, r; } had[64]; int nh = 0; u32 known = 0; s32 v[16];
    for (int i = 0; i < m; i++) {
        const u32 w = q[i].w; int rd = -1, ok = 0; s32 is = 0;
        if (t ? (w >> 8) == 0xB5 : (w & 0x0FFF4000) == 0x092D4000) { known = 0; nh = 0; continue; }
        if (t ? (w >> 11) == 0x1E : (w >> 24) == 0xEB) {
            u32 to = q[i].a + 8 + (u32)((s32)(w << 8) >> 6);
            if (t) { const u32 l = q[i].a - s->addr + 2, z = l + 2 <= s->len ? g16(s->data + l) : 0; to = q[i].a + 4 + (u32)((s32)(w << 21) >> 9) + (z & 0x7FF) * 2; if ((z >> 11) != 0x1F && (z >> 11) != 0x1D) to = 0; }
            for (int r = 0; r < 3; r++) {
                if ((known >> r & 3) != 3) continue;
                const int x = is_edge(v[r], 256), y = is_edge(v[r + 1], 192);
                if (x < 0 || y < 0) continue;
                if (nh == 64) { memmove(had, had + 1, sizeof *had * 63); nh--; }
                had[nh].to = to; had[nh].at = i; had[nh].x = x; had[nh].y = y; had[nh++].r = r;
                break;
            }
            known &= ~0x100Fu;
            int all = 0;
            for (int k = 0; k < nh; k++) if (to && had[k].to == to && had[k].r == had[nh - 1].r && i - had[k].at < 200) all |= 1 << (had[k].x + had[k].y * 2);
            if (all == 15) { for (int k = 0; k < nh; k++) if (had[k].to == to && had[k].r == had[nh - 1].r) { put(o, n, cap, (WideSite){q[had[k].at].a | (u32)t, q[had[k].at].w, 7, had[k].x + had[k].y * 2 + had[k].r * 4}); had[k].to = 0; } }
            continue;
        }
        if (t) {
            if ((w >> 11) == 4) { rd = (int)(w >> 8 & 7); is = (s32)(w & 255); ok = 1; }
            else if ((w >> 9) == 14 && !(w >> 6 & 7)) { rd = (int)(w & 7); ok = known >> (w >> 3 & 7) & 1; is = v[w >> 3 & 7]; }
            else if ((w >> 8) == 0x46) { rd = (int)((w & 7) | (w >> 4 & 8)); ok = known >> (w >> 3 & 15) & 1; is = v[w >> 3 & 15]; }
            else if ((w >> 13) <= 1 && (w >> 11) != 5) rd = (int)((w >> 13) == 1 ? w >> 8 & 7 : w & 7);
            else if ((w >> 10) == 16) rd = (int)(w & 7);
            else if ((w >> 11) == 9 || (w >> 12) == 10 || (w >> 11) == 0x13) rd = (int)(w >> 8 & 7);
            else if (((w >> 13) == 3 || (w >> 12) == 8) && (w >> 11 & 1)) rd = (int)(w & 7);
            else if ((w >> 12) == 5 && (w >> 9 & 7) >= 3) rd = (int)(w & 7);
            else if ((w >> 11) == 0x19 || (w >> 9) == 0x5E) { known &= ~(w & 0xFF); continue; }
        } else {
            if ((w >> 25 & 7) == 4) { if (w >> 20 & 1) known &= ~(w & 0xFFFF); continue; }
            if ((w >> 26 & 3) == 1 && !(w >> 20 & 1)) continue;
            if ((w >> 25 & 7) > 3 || ((w >> 26 & 3) == 0 && (w >> 23 & 3) == 2 && (w >> 20 & 1))) continue;
            rd = (int)(w >> 12 & 15);
            if ((w & 0xFFEF0000) == 0xE3A00000) { is = (s32)ror32(w & 255, (w >> 8 & 15) * 2); ok = 1; }
            else if ((w & 0xFFEF0FF0) == 0xE1A00000) { ok = known >> (w & 15) & 1; is = v[w & 15]; }
        }
        if (rd < 0) continue;
        known = ok ? known | 1u << rd : known & ~(1u << rd); v[rd] = is;
    }
}

/* A level larger than its map is written into it as the camera goes, a little before it comes into sight: a column of tiles so far to the right of the screen or as far to the left
 * of it, and rows that reach from the one to the other. In code, with M for that room (32, say):
 *
 *     column(view.x + 256 + M, ..);  column(view.x - M, ..);  row(view.x - M, ..);        row: ... n < (256 + 2 * M) / 8
 *
 * The room is made as large as the sides of a wide picture, for all callers of `row`: then its map holds what is seen there. A game reads the level itself for more columns, and writes them to the
 * map alone. The columns go with Cpu.roomy: in a map that was filled for the screen, one that is written further out leaves some before it that never are. Both routines are to know the address of a map in video memory, or it is about something else, as where enemies wake up. */
#define ROOM 55                                 /* a side (48 columns), and what a column may be late while the view goes back over the last one */
typedef struct { u32 to; int seg, run, reg, over, room, off; u32 at, w; } Told;       /* a place told to a routine: over: 256 + room beyond the view; off: where the view was read from, or -1 */
typedef struct { Told *v; int n, cap; } Tolds;
static void tells(const I *q, int m, int seg, int run, Tolds *T) {
    struct { int by, off; } r[16]; Told of[16];                                   /* by: r holds such a place; off: r holds what was read from there */
    for (int k = 0; k < 16; k++) r[k].by = 0, r[k].off = -1;
    for (int i = 0; i < m; i++) {
        const u32 w = q[i].w; const int rd = (int)(w >> 12 & 15), rn = (int)(w >> 16 & 15);
        if ((w & 0x0FFF4000) == 0x092D4000) { for (int k = 0; k < 16; k++) r[k].by = 0, r[k].off = -1; continue; }
        if ((w & 0x0F000000) == 0x0B000000) {
            for (int k = 0; k < 4; k++) { if (r[k].by) {
                if (T->n == T->cap) { T->cap = T->cap ? T->cap * 2 : 64; T->v = realloc(T->v, (size_t)T->cap * sizeof *T->v); if (!T->v) abort(); }
                Told *t = &T->v[T->n++]; *t = of[k]; t->to = q[i].a + 8 + (u32)((s32)(w << 8) >> 6); t->reg = k; t->seg = seg; t->run = run; }
                r[k].by = 0; r[k].off = -1; }
            continue;
        }
        if ((w >> 25 & 7) == 4) { if (w >> 20 & 1) for (int k = 0; k < 16; k++) if (w >> k & 1) r[k].by = 0, r[k].off = -1; continue; }
        if ((w >> 25 & 7) == 5 || (w >> 25 & 7) > 5 || ((w >> 26 & 3) == 1 && !(w >> 20 & 1))) continue;
        if ((w >> 26 & 3) == 0 && !(w >> 25 & 1) && (w & 0x90) == 0x90) {              /* the halfword loads and stores, and MUL */
            if (!(w & 0x60)) { r[rn].by = 0; r[rn].off = -1; continue; }
            if (!(w >> 20 & 1)) continue;
            r[rd].by = 0; r[rd].off = (w & 0x01400000) == 0x01400000 && rn != 13 ? (int)((w >> 4 & 0xF0) | (w & 15)) : -1; continue;
        }
        if ((w >> 26 & 3) == 0 && (w >> 23 & 3) == 2) continue;                    /* compares */
        if ((w & 0x0FF00000) == 0x05900000 && rn != 13 && rn != 15) { r[rd].by = 0; r[rd].off = (int)(w & 0xFFF); continue; }
        if ((w & 0xFFF0F000) == (0xE2400000u | (u32)rd << 12) || (w & 0xFFF0F000) == (0xE2800000u | (u32)rd << 12)) {
            const s32 v = (s32)ror32(w & 255, (w >> 8 & 15) * 2) - (w >> 23 & 1 ? 256 : 0), off = r[rn].off;
            r[rd].by = v >= 8 && v <= 40 && !(v & 7); r[rd].off = -1;
            if (r[rd].by) of[rd] = (Told){.over = (int)(w >> 23 & 1), .room = v, .off = off, .at = q[i].a, .w = w};
            continue;
        }
        if ((w & 0xFFFF0070) == 0xE1A00000 || (w & 0xFFFF0070) == 0xE1A00040) {     /* moved, or cut to a halfword on the way */
            const int a = (int)(w & 15), by = (int)(w >> 7 & 31);
            if (a != 15 && (by == 0 || by == 16)) { const int is = r[a].by; of[rd] = of[a]; r[rd] = r[a]; if (is == 1 && by == 16 && !(w & 0x40)) r[rd].by = 2; else if (by == 16) r[rd].by = is == 2 && (w & 0x40) ? 1 : 0; continue; }
        }
        r[rd].by = 0; r[rd].off = -1;
    }
}
/* does the routine at `to` know a map in video memory? The compares with `n` in it, as sites when o is given */
static int mapped(const Rom *r, int cpu, int seg, u32 to, u32 n, int *loops, int more, WideSite **o, int *no, int *cap) {
    const Seg *s = &r->seg[seg]; int video = 0;
    for (int i = 0; (to < s->addr || to >= s->addr + s->len) && i < r->nseg; i++) if (r->seg[i].cpu == cpu && r->seg[i].mark && to >= r->seg[i].addr && to < r->seg[i].addr + r->seg[i].len) s = &r->seg[i];
    if (to < s->addr || to >= s->addr + s->len || (to & 3) || (g32(s->data + (to - s->addr)) & 0xFFFF4000) != 0xE92D4000) return 0;
    *loops = 0;
    for (u32 at = to - s->addr, k = 0; at + 8 <= s->len && k < 400; at += 4, k++) {
        const u32 w = g32(s->data + at), next = g32(s->data + at + 4);
        if (k && (w & 0xFFFF4000) == 0xE92D4000) break;                            /* another one */
        if (!(s->mark[at / 2] & M_VISIT_A)) continue;
        if ((w & 0x0E000FFF) == 0x02000406) video = 1;                           /* #0x6000000 */
        if ((w & 0x0F7F0000) == 0x051F0000) { const u32 l = at + 8 + (w >> 23 & 1 ? w & 0xFFF : 0u - (w & 0xFFF)); if (l + 4 <= s->len && g32(s->data + l) >> 22 == 0x06000000u >> 22) video = 1; }
        if ((w & 0xFFF0FFFF) == (0xE3500000u | n) && next >> 24 == 0xBA) { ++*loops; if (o) put(o, no, cap, (WideSite){s->addr + at, w, 9, more}); }
    }
    return video;
}
static void rooms(const Rom *r, int cpu, const Tolds *T, WideSite **o, int *n, int *cap) {
    u32 done[16]; int nd = 0, loops;
    for (int i = 0; i < T->n; i++) {
        const Told *right = &T->v[i]; int left = 0;
        if (!right->over || right->off < 0) continue;
        #define TWIN(b) (!(b)->over && (b)->room == right->room && (b)->seg == right->seg && (b)->run == right->run && (b)->off == right->off)
        for (int k = 0; k < T->n && !left; k++) left = TWIN(&T->v[k]) && T->v[k].to == right->to && T->v[k].reg == right->reg;
        if (!left || !mapped(r, cpu, right->seg, right->to, 0xFFFF, &loops, 0, 0, 0, 0)) continue;
        const int more = (ROOM - right->room + 7) & ~7; int rows = 0;
        for (int k = 0; k < T->n; k++) if (TWIN(&T->v[k]) && T->v[k].to != right->to) {             /* the rows that go with it */
            const u32 to = T->v[k].to; int had = 0;
            if (!mapped(r, cpu, right->seg, to, (u32)(256 + 2 * right->room) / 8, &loops, 0, 0, 0, 0) || !loops) continue;
            rows = 1; for (int j = 0; j < nd; j++) had |= done[j] == to;
            if (had || nd == 16) continue;
            done[nd++] = to; mapped(r, cpu, right->seg, to, (u32)(256 + 2 * right->room) / 8, &loops, more / 4, o, n, cap);
            for (int j = 0; j < T->n; j++) if (T->v[j].to == to && T->v[j].reg == T->v[k].reg && !T->v[j].over && T->v[j].room == right->room) put(o, n, cap, (WideSite){T->v[j].at, T->v[j].w, 8, more});
        }
        if (!rows) continue;
        for (int k = 0; k < T->n; k++) if (&T->v[k] == right || (TWIN(&T->v[k]) && T->v[k].to == right->to && T->v[k].reg == right->reg)) put(o, n, cap, (WideSite){T->v[k].at, T->v[k].w, 10, more});
        #undef TWIN
    }
    for (int i = 0; i < *n; i++) for (int k = i + 1; k < *n && (*o)[i].side >= 8; k++) if ((*o)[k].key == (*o)[i].key) (*o)[k--] = (*o)[--*n];          /* one place may be told to several */
}

/* What is in view, and through a door into the next room, is asked by some engines with planes through the eye, made from the angle of the view by a routine that keeps what it
 * needs for them at fixed places:
 *
 *     c = camera.cos;  [c] = c;  [right] = c / (4/3);  [left] = -(c / (4/3));  [lower] = -c;  [upper] = c
 *
 * A projection has them from its caller or hands them over at once; here they are only written down, and no call follows. The two calls that divide are given a wider view. */
static void sides(const Seg *s, const I *q, int m, WideSite **o, int *n, int *cap) {
    for (int i = 4; i < m; i++) {
        const u32 w = q[i].w; const int num = (int)(w >> 16 & 15), less = (int)(w >> 12 & 15); s32 v, at; int calls = 0, call[2] = {0, 0}, kept = 0, minus = 0, same = 0, lost = 0; u32 fn = 0;
        if ((w & 0xFFF00FFF) != 0xE2600000 || num > 12 || less == num) continue;                    /* -c, and where c was read from */
        int from = i - 1; while (from > i - 12 && from > 0 && !((q[from].w & 0xFFF0FFFF) == (0xE5900000u | (u32)num << 12) && (q[from].w >> 16 & 15) != 15) && q[from].w >> 24 != 0xEB) from--;
        if (from <= 0 || (q[from].w & 0xFFF00000) != 0xE5900000 || !constant(s, q, from, 0, (int)(q[from].w >> 16 & 15), &at) || (u32)at >> 24 != 2) continue;
        for (int b = from; b >= 0 && b > i - 48 && (q[b].w & 0xFFFF4000) != 0xE92D4000; b--) {      /* the same one written down before, and divided twice by 4/3 */
            const u32 z = q[b].w;
            if (z >> 24 == 0xEB) {
                const u32 to = q[b].a + 8 + (u32)((s32)(z << 8) >> 6);
                lost |= calls == 2 || !constant(s, q, b, 0, 1, &v) || v < 0x1550 || v > 0x1558 || (calls && to != fn); fn = to;
                if (calls < 2) call[calls++] = b;
            } else if ((z & 0xFFF00FFF) == 0xE5800000 && constant(s, q, b, 0, (int)(z >> 16 & 15), &v) && v == at) same = 1;
        }
        for (int b = from; b < m && b < i + 14; b++) {
            const u32 z = q[b].w; const int r = (int)(z >> 12 & 15);
            if (z >> 24 == 0xEB || (z & 0x0FFFFFFF) == 0x012FFF1E) { lost |= z >> 24 == 0xEB; break; }
            if ((z & 0xFFFF0FFF) == 0xE2600000) minus |= 1 << r;                                    /* minus what the last division gave */
            if ((z & 0xFFF00FFF) == 0xE5800000 && constant(s, q, b, 0, (int)(z >> 16 & 15), &v) && (u32)v >> 24 == 2 && (r == num || r == less || minus >> r & 1)) kept++;
        }
        if (calls == 2 && same && kept == 3 && minus && !lost) for (int k = 0; k < 2; k++) put(o, n, cap, (WideSite){q[call[k]].a, q[call[k]].w, 11, 1});
    }
}

/* The room behind an opening is drawn into the rectangle about its corners, as they come to lie on the screen, by some engines: beginning with 256 and 192 as the least and nothing
 * as the most,
 *
 *     x = [corner];  if (x < left) left = x;  if (x > right) right = x;   y = [corner + 4];  if (y < top) top = y;  if (y > bottom) bottom = y
 *
 * then cut off at the screen's edges, and left out when nothing remains. One beside the screen is seen in a wide picture, and is to keep a little: the two questions about x are marked. */
static int least_most(const I *q, int i, int m, int *lo, int *hi) {        /* i: cmp x, a. Where it is asked whether x is less, and where whether it is more, each time to put it down then */
    const u32 w = q[i].w; const int x = (int)(w >> 16 & 15); int asked = i;
    *lo = *hi = -1;
    if ((w & 0xFFF0FFF0) != 0xE1500000) return 0;
    for (int b = i + 1; b < m && b < i + 8 && (*lo < 0 || *hi < 0); b++) {
        const u32 z = q[b].w, cc = z >> 28; const int kept = (z & 0x0FFF0FF0) == 0x01A00000 ? (int)(z & 15) : (z & 0x0E500000) == 0x04000000 ? (int)(z >> 12 & 15) : -1;
        if ((z & 0xFFF0FFF0) == 0xE1500000 && (int)(z >> 16 & 15) == x) asked = b;
        else if (kept == x && cc == 11 && *lo < 0) *lo = asked;
        else if (kept == x && cc == 12 && *hi < 0) *hi = asked;
        else if (cc != 14 || (z & 0x0E500000) != 0x04100000 || (int)(z >> 12 & 15) == x) return 0;       /* a load may lie between */
    }
    return *lo >= 0 && *hi >= 0 && *lo != *hi;
}
static void openings(const I *q, int m, WideSite **o, int *n, int *cap) {
    int start = 0, wide = 0, high = 0;
    for (int i = 0; i + 1 < m; i++) {
        const u32 w = q[i].w; int lo, hi, lo2, hi2;
        if ((w & 0xFFFF4000) == 0xE92D4000) { start = i; wide = high = 0; }
        if ((w & 0xFFFF0FFF) == 0xE3A00601) wide = i;           /* 256 and 192, with 12 bits behind the point */
        if ((w & 0xFFFF0FFF) == 0xE3A00703) high = i;
        if (!wide || !high || i - start > 400) continue;
        /* x and y are read from the same corner */
        const int x = (int)(w >> 12 & 15), at = (int)(w >> 16 & 15);
        if ((w & 0xFFF00FFF) != 0xE5900000) continue;
        int c = i + 1; while (c < i + 4 && c < m && (q[c].w & 0xFFF0FFF0) != 0xE1500000) c++;
        if (c >= m || (int)(q[c].w >> 16 & 15) != x || !least_most(q, c, m, &lo, &hi) || lo > hi) continue;
        for (int k = hi + 1; k < m && k < hi + 6; k++) if ((q[k].w & 0xFFF00FFF) == 0xE5900004 && (int)(q[k].w >> 16 & 15) == at) {
            int d = k + 1; while (d < k + 4 && d < m && (q[d].w & 0xFFF0FFF0) != 0xE1500000) d++;
            if (d < m && (q[d].w >> 16 & 15) == (q[k].w >> 12 & 15) && least_most(q, d, m, &lo2, &hi2)) { put(o, n, cap, (WideSite){q[c].a, q[c].w, 12, x}); put(o, n, cap, (WideSite){q[hi].a, q[hi].w, 13, x}); }
            break;
        }
    }
}

/* The four planes through the eye that hold a view in are made once by some engines, as the camera has them, and turned with it for each picture, one after the other:
 *
 *     turn(planes, matrix, turned);  turn(planes + 12, matrix, turned + 12);  turn(planes + 24, ...);  turn(planes + 36, ...)
 *
 * Where they lie is noted. Whether it is a view, and how wide, their numbers tell: see aspect.c. */
static void turned(const Seg *s, const I *q, int m, WideSite **o, int *n, int *cap) {
    u32 fn = 0; s32 a = 0, b = 0, v, u; int had = 0, last = 0;
    for (int i = 0; i < m; i++) {
        if (q[i].w >> 24 != 0xEB) continue;
        const u32 to = q[i].a + 8 + (u32)((s32)(q[i].w << 8) >> 6);
        if (!constant(s, q, i, 0, 0, &v) || !constant(s, q, i, 0, 2, &u) || (u32)v >> 24 != 2 || (u32)u >> 24 != 2) { had = 0; continue; }
        if (had && to == fn && i - last < 10 && v == a + had * 12 && u == b + had * 12) had++; else had = 1, fn = to, a = v, b = u;
        last = i;
        if (had == 4) { put(o, n, cap, (WideSite){(u32)a, 0, 14, 12}); had = 0; }
    }
}

void widen(Rom *r, int cpu) {
    int n = 0, cap = 0, runs = 0; Tolds told = {0, 0, 0};
    WideSite *o = 0;
    static I q[1 << 16];
    for (int i = 0; i < r->nseg; i++) {
        const Seg *s = &r->seg[i];
        if (s->cpu != cpu || !s->mark) continue;
        for (u32 at = 0; at + 4 <= s->len; at += 4) for (size_t k = 0; k < sizeof known / sizeof *known; k++) {
            const Known *K = &known[k];
            if (g32(s->data + at) != K->w[0] || at + (u32)K->n * 4 > s->len) continue;
            int j = 1;
            while (j < K->n && g32(s->data + at + (u32)j * 4) == K->w[j]) j++;
            for (int b = 0; j == K->n && b < 4 && K->at[b]; b++) put(&o, &n, &cap, (WideSite){s->addr + at + (u32)K->at[b] * 4, K->w[K->at[b]], K->more[b] ? 8 : 2, K->more[b] ? K->more[b] : 12});
        }
        for (u32 at = 0; at + 2 <= s->len;) {       /* a routine with the numbers it reads between its parts */
            int m = 0;
            for (u32 gap = 0; at + 2 <= s->len && gap < 256 && m < 1 << 16; at += 2) {
                if (!(s->mark[at / 2] & M_VISIT_T)) { gap += m > 0; continue; }
                q[m] = (I){s->addr + at, g16(s->data + at), 2}; gap = 0;
                if ((q[m++].w >> 11) == 0x1E) at += 2;
            }
            squares(s, q, m, &o, &n, &cap);
        }
        for (int t = 0; t < 2; t++) {
            const u8 vis = t ? M_VISIT_T : M_VISIT_A; const u32 step = t ? 2 : 4;
            for (u32 at = 0; at + step <= s->len;) {
                int m = 0;                      /* a run of code */
                while (at + step <= s->len && !(s->mark[at / 2] & vis)) at += step;
                while (at + step <= s->len && (s->mark[at / 2] & vis) && m < 1 << 16) {
                    q[m] = (I){s->addr + at, t ? g16(s->data + at) : g32(s->data + at), (int)step};
                    if (t && (q[m].w >> 11) == 0x1E && at + 4 <= s->len) { q[m].len = 4; at += 4; } else at += step;
                    m++;
                }
                given(s, q, m, t, &o, &n, &cap);
                corners(q, m, t, s, &o, &n, &cap);
                if (!t) tells(q, m, i, runs++, &told);
                if (!t) { sides(s, q, m, &o, &n, &cap); turned(s, q, m, &o, &n, &cap); openings(q, m, &o, &n, &cap); }
                for (int a = 0; a < m; a++) {
                    Cmp x, y, z; u32 go, go2;
                    const int sum = t ? -1 : apart(s, q, a, m, 256);
                    if (sum >= 0) {
                        int other = 0;
                        for (int b = a - 30 < 0 ? 0 : a - 30; b < m && b <= a + 30 && !other; b++) other = apart(s, q, b, m, 192) >= 0;
                        if (other && sprite(s, q, a, m, t, 200)) { put(&o, &n, &cap, (WideSite){q[a].a, q[a].w, -1, 0}); put(&o, &n, &cap, (WideSite){q[sum].a, q[sum].w, 1, 0}); }
                        continue;
                    }
                    if (!t && twice(q, a, m)) { put(&o, &n, &cap, (WideSite){q[a].a, q[a].w, 3, 7}); continue; }
                    int by; const int left = about(s, q, a, m, t, &by);
                    if (left >= 0) { put(&o, &n, &cap, (WideSite){q[a].a | (u32)t, q[a].w, -1, by}); put(&o, &n, &cap, (WideSite){q[left].a | (u32)t, q[left].w, 1, by}); continue; }
                    int far, near;
                    if (view_box(s, q, a, m, t, &far, &near)) {
                        put(&o, &n, &cap, (WideSite){q[a].a | (u32)t, q[a].w, 3, 7});
                        put(&o, &n, &cap, (WideSite){q[far].a | (u32)t, q[far].w, 3, 8}); if (near != far) put(&o, &n, &cap, (WideSite){q[near].a | (u32)t, q[near].w, 3, 8});
                        continue;
                    }
                    if (sends(s, q, a, m, t, &x, &go) != 1 || !x.known) continue;
                    const int k = scale_of(x.v, 256);
                    if (k < 0) continue;
                    int found = 0, low = -1;
                    for (int b = a - 30 < 0 ? 0 : a - 30; b < m && b <= a + 30 && !found; b++) found = b != a && sends(s, q, b, m, t, &y, &go2) == 1 && go2 == go && y.known && scale_of(y.v, 192) == k;
                    if (!found) continue;
                    for (int b = a - 1; b >= 0 && b >= a - 12 && low < 0; b--) if (sends(s, q, b, m, t, &z, &go2) == -1 && go2 == go && (!z.sum || z.rn == x.rn || z.reg == x.rn)) low = b;
                    for (int b = a + 1; b < m && b <= a + 10 && low < 0; b++) { int d = sends(s, q, b, m, t, &z, &go2); if (d == -1 && go2 == go) { if (z.rn == x.rn || (z.sum && z.reg == x.rn)) low = b; else break; } }
                    /* below, it is the thing's own size: with a plain nothing there it is about a point, which is painted */
                    if (low < 0 || !compare(s, q, low, t, &z) || (z.known && z.v >= 0) || !sprite(s, q, a, m, t, 80)) continue;
                    for (int k2 = 0; k2 < 2; k2++) {
                        int b = k2 ? low : a;
                        if (b < 0) continue;
                        put(&o, &n, &cap, (WideSite){q[b].a | (u32)t, q[b].w, k2 ? 1 : -1, k});
                    }
                }
            }
        }
    }
    rooms(r, cpu, &told, &o, &n, &cap); free(told.v);
    if (getenv("WIDEN")) for (int i = 0; i < n; i++) fprintf(stderr, "site %08x %08x side %d shift %d\n", o[i].key, o[i].w, o[i].side, o[i].shift);
    free(r->site);
    r->site = o; r->nsite = n;
}
