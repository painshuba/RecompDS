/* Finds the code: walks it from the entry points, and from every word that looks like a pointer
 * to a function. A wrong guess costs a little space, never correctness; what is missed runs in the
 * interpreter, is written to the learned list, and is compiled by the next build.
 * The approach is dsnative's recomp/program.py (MIT), with simpler jump table handling. */
#include <stdlib.h>
#include "aot.h"

static u32 g32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u32 g16(const u8 *p) { return (u32)(p[0] | p[1] << 8); }
static int has(const Seg *s, u32 a, u32 n) { return a >= s->addr && a - s->addr <= s->len && s->len - (a - s->addr) >= n; }
static s32 sx(u32 v, int bits) { return (s32)(v << (32 - bits)) >> (32 - bits); }

static void arm_flow(int arch, u32 pc, u32 w, Ins *in) {
    int v5 = arch >= 5;
    u32 cc = w >> 28, top = (w >> 25) & 7;
    in->cond = cc < 14;
    if (cc == 15) {
        in->cond = 0;
        if (v5 && (w & 0x0E000000) == 0x0A000000) {
            in->flow = FLOW_CALL; in->has_target = 1; in->target_t = 1;
            in->target = pc + 8 + (u32)(sx(w & 0xFFFFFF, 24) * 4) + ((w >> 24) & 1) * 2;
        } else if (!(v5 && (w & 0x0D70F000) == 0x0550F000)) in->flow = FLOW_STOP;
        return;
    }
    switch (top) {
    case 0:
        if ((w & 0x0FFFFFF0) == 0x012FFF10) { in->flow = FLOW_RET; return; }
        if ((w & 0x0FFFFFF0) == 0x012FFF30) { in->flow = v5 ? FLOW_ICALL : FLOW_STOP; return; }
        if ((w & 0x0FFF0FF0) == 0x016F0F10 || (w & 0x0F900FF0) == 0x01000050) { if (!v5) in->flow = FLOW_STOP; return; }
        if ((w & 0x0FF000F0) == 0x01200070) { in->flow = FLOW_STOP; return; }
        if ((w & 0x0FBF0FFF) == 0x010F0000) return;
        if ((w & 0x0FB0FFF0) == 0x0120F000) { if (!(w & (1u << 22)) && (w & (1u << 16))) in->flow = FLOW_SPLIT; return; }
        if ((w & 0x0F900090) == 0x01000080) { if (!v5) in->flow = FLOW_STOP; return; }
        if ((w & 0x0FC000F0) == 0x90 || (w & 0x0F8000F0) == 0x00800090 || (w & 0x0FB00FF0) == 0x01000090) return;
        if ((w & 0x0E000090) == 0x90) {
            u32 sh = (w >> 5) & 3, rd = (w >> 12) & 15;
            if (!sh || (!(w & (1u << 20)) && sh != 1 && (!v5 || (rd & 1) || rd == 14))) { in->flow = FLOW_STOP; return; }
            if (rd == 15 && (w & (1u << 20))) in->flow = FLOW_RET;
            return;
        }
        /* fall through */
    case 1:
        if (top == 1 && (w & 0x0FB0F000) == 0x0320F000) { if (!(w & (1u << 22)) && (w & (1u << 16))) in->flow = FLOW_SPLIT; return; }
        if (((w >> 23) & 3) == 2) { if (!(w & (1u << 20))) in->flow = FLOW_STOP; return; }
        if (((w >> 12) & 15) == 15) in->flow = FLOW_RET;
        return;
    case 3: if (w & 0x10) { in->flow = FLOW_STOP; return; }     /* fall through */
    case 2: if ((w & (1u << 20)) && ((w >> 12) & 15) == 15) in->flow = FLOW_RET; return;
    case 4: if ((w & (1u << 20)) && ((w & 0x8000) || !(w & 0xFFFF))) in->flow = FLOW_RET; return;
    case 5:
        in->has_target = 1; in->target_t = 0;
        in->target = pc + 8 + (u32)(sx(w & 0xFFFFFF, 24) * 4);
        in->flow = w & (1u << 24) ? FLOW_CALL : FLOW_JUMP;
        return;
    case 6: in->flow = FLOW_STOP; return;
    default:
        if (w & (1u << 24)) { in->flow = FLOW_SPLIT; return; }
        if (!(w & 0x10) || ((w >> 8) & 15) != 15 || !v5) { in->flow = FLOW_STOP; return; }
        if (!(w & (1u << 20))) in->flow = FLOW_SPLIT;
        return;
    }
}

static void thumb_flow(int arch, u32 pc, u32 hw, u32 nx, int has_nx, Ins *in) {
    int v5 = arch >= 5;
    if ((hw >> 10) == 0x11) {
        u32 o = (hw >> 8) & 3, rd = (hw & 7) | ((hw >> 4) & 8);
        if (o == 3) {
            if (hw & 0x80) in->flow = v5 ? FLOW_ICALL : FLOW_STOP;
            else {
                in->flow = FLOW_RET;
                if (((hw >> 3) & 15) == 15) { in->flow = FLOW_JUMP; in->has_target = 1; in->target_t = 0; in->target = (pc + 4) & ~3u; }
            }
        } else if (o != 1 && rd == 15) in->flow = FLOW_RET;
        return;
    }
    if ((hw >> 12) == 0xB) {
        if ((hw >> 8) == 0xB0) return;
        if (((hw >> 9) & 3) == 2) { if ((hw & 0x900) == 0x900 || ((hw & 0x800) && !(hw & 0x1FF))) in->flow = FLOW_RET; return; }
        in->flow = FLOW_STOP;
        return;
    }
    if ((hw >> 12) == 0xC) { if ((hw & 0x800) && !(hw & 0xFF)) in->flow = FLOW_RET; return; }
    if ((hw >> 12) == 0xD) {
        u32 cc = (hw >> 8) & 15;
        if (cc == 15) in->flow = FLOW_SPLIT;
        else if (cc == 14) in->flow = FLOW_STOP;
        else { in->flow = FLOW_JUMP; in->cond = 1; in->has_target = 1; in->target_t = 1; in->target = pc + 4 + (u32)(sx(hw & 0xFF, 8) * 2); }
        return;
    }
    if ((hw >> 13) == 7) {
        u32 o = (hw >> 11) & 3;
        if (o == 0) { in->flow = FLOW_JUMP; in->has_target = 1; in->target_t = 1; in->target = pc + 4 + (u32)(sx(hw & 0x7FF, 11) * 2); return; }
        if (o == 2) {
            if (has_nx && ((nx >> 11) == 0x1F || ((nx >> 11) == 0x1D && v5))) {
                if ((nx >> 11) == 0x1D && (nx & 1)) { in->flow = FLOW_STOP; return; }
                u32 t = pc + 4 + ((u32)sx(hw & 0x7FF, 11) << 12) + ((nx & 0x7FF) << 1);
                in->pair = 1; in->w2 = nx; in->len = 4; in->flow = FLOW_CALL; in->has_target = 1;
                in->target_t = (nx >> 11) == 0x1F;
                in->target = in->target_t ? t : t & ~3u;
            }
            return;
        }
        in->flow = o == 3 || v5 ? FLOW_RET : FLOW_STOP;
    }
}

int decode_flow(const Seg *s, int arch, u32 pc, int thumb, Ins *in) {
    memset(in, 0, sizeof *in);
    if (thumb) {
        if ((pc & 1) || !has(s, pc, 2)) return 0;
        int nx = has(s, pc + 2, 2);
        in->w = g16(s->data + (pc - s->addr)); in->len = 2;
        thumb_flow(arch, pc, in->w, nx ? g16(s->data + (pc + 2 - s->addr)) : 0, nx, in);
    } else {
        if ((pc & 3) || !has(s, pc, 4)) return 0;
        in->w = g32(s->data + (pc - s->addr)); in->len = 4;
        arm_flow(arch, pc, in->w, in);
    }
    return 1;
}

/* ---- the walk ---- */
typedef struct { int seg; u32 addr; u8 thumb, sure; } Work;
typedef struct { Rom *r; int cpu, arch; Work *w; size_t n, cap; } Walk;

static void push(Walk *k, int seg, u32 a, int t, int sure) {
    if (k->n == k->cap) {
        k->cap = k->cap ? k->cap * 2 : 1024;
        k->w = realloc(k->w, k->cap * sizeof *k->w);
        if (!k->w) abort();
    }
    k->w[k->n++] = (Work){seg, a, (u8)t, (u8)sure};
}

static u8 *mark(Walk *k, int seg, u32 a) { Seg *s = &k->r->seg[seg]; return &s->mark[(a - s->addr) / 2]; }

/* Every segment an address can mean: the caller's own when it covers it (an overlay stays loaded
 * while its code runs), else all of them. Marks the label and queues the walk. */
static void go(Walk *k, int from, u32 a, int t, int sure) {
    Rom *r = k->r;
    int own = from >= 0 && has(&r->seg[from], a, 2);
    for (int i = 0; i < r->nseg; i++) {
        Seg *s = &r->seg[i];
        if (s->cpu != k->cpu || !has(s, a, t ? 2 : 4) || (own && i != from) || (!t && (a & 3))) continue;
        *mark(k, i, a) |= t ? M_LABEL_T : M_LABEL_A;
        push(k, i, a, t, sure && !(s->shared && !own));
    }
}

/* Does the code there read like the start of a function? */
static int plausible(const Seg *s, int arch, u32 a, int t) {
    if (!t && (a & 3)) return 0;
    for (int i = 0; i < 6; i++) {
        Ins in;
        if (!decode_flow(s, arch, a, t, &in) || in.flow == FLOW_STOP) return 0;
        if (!i && !t && (in.w >> 28) != 14) return 0;
        if (!i && t && in.w == 0) return 0;             /* zeros decode as lsl r0, r0, #0 */
        if ((in.flow == FLOW_RET || in.flow == FLOW_JUMP) && !in.cond) return 1;
        a += (u32)in.len;
    }
    return 1;
}

static void candidate(Walk *k, int from, u32 v) {
    u32 a = v & ~1u;
    int t = (int)(v & 1);
    if (v < 0x01000000 || v >= 0x08000000 || (!t && (v & 3))) return;
    Rom *r = k->r;
    int own = from >= 0 && has(&r->seg[from], a, 2);
    for (int i = 0; i < r->nseg; i++) {
        Seg *s = &r->seg[i];
        if (s->cpu != k->cpu || !has(s, a, 2) || (own && i != from)) continue;
        if (*mark(k, i, a) & (t ? M_LABEL_T : M_LABEL_A)) continue;
        if (!plausible(s, k->arch, a, t)) continue;
        *mark(k, i, a) |= t ? M_LABEL_T : M_LABEL_A;
        push(k, i, a, t, 0);
    }
}

/* The bound of a switch: the last `cmp rN, #imm` a few instructions back. */
static int bound(const u32 *hist, int nh, int t) {
    for (int i = nh - 1; i >= 0 && i >= nh - 10; i--) {
        if (t && (hist[i] >> 11) == 5) return (int)(hist[i] & 0xFF);
        if (!t && (hist[i] & 0x0FF0F000) == 0x03500000) { u32 rot = ((hist[i] >> 8) & 15) * 2; u32 v = ror32(hist[i] & 0xFF, rot); return v < 4096 ? (int)v : -1; }
    }
    return -1;
}

static void tables(Walk *k, int si, u32 pc, int t, const Ins *in, const u32 *hist, int nh, int sure) {
    Seg *s = &k->r->seg[si];
    if (!t && (in->w & 0x0FFFFFF0) == 0x008FF100) {     /* add pc, pc, rN, lsl #2: branches, or an unrolled loop */
        u32 a = pc + 8;
        int n = bound(hist, nh, 0), run = -1;
        for (int i = 0; i < 1024 && (n < 0 || i <= n); i++, a += 4) {
            Ins x;
            if (!decode_flow(s, k->arch, a, 0, &x) || x.flow == FLOW_STOP) break;
            int b = x.flow == FLOW_JUMP && !x.cond;
            if (run < 0) run = b;
            if (n < 0 && run && !b) break;
            go(k, si, a, 0, sure);
            if (n < 0 && !run && !x.cond && (x.flow == FLOW_JUMP || x.flow == FLOW_RET)) break;
        }
    } else if (!t && (in->w & 0x0FFFFFF0) == 0x079FF100) {      /* ldr pc, [pc, rN, lsl #2] */
        int n = bound(hist, nh, 0);
        for (int i = 0; i <= n && has(s, pc + 8 + 4 * (u32)i, 4); i++) {
            u32 v = g32(s->data + (pc + 8 + 4 * (u32)i - s->addr));
            if (has(s, v & ~1u, 4)) go(k, si, v & ~1u, (int)(v & 1) && k->arch >= 5, sure);
        }
    } else if (t && (in->w & 0xFF87) == 0x4487 && nh >= 3) {    /* CodeWarrior: add pc, rN; then 16-bit offsets */
        int asr = 0, n = bound(hist, nh, 1);
        for (int i = nh - 1; i >= 0 && i >= nh - 3; i--) if ((hist[i] >> 11) == 2) asr = 1;
        if (!asr) return;
        for (int i = 0; i <= n && has(s, pc + 2 + 2 * (u32)i, 2); i++) {
            u32 a = pc + 4 + (u32)sx(g16(s->data + (pc + 2 + 2 * (u32)i - s->addr)), 16);
            if (!(a & 1) && has(s, a, 2)) go(k, si, a, 1, sure);
        }
    }
}

/* Tables of distances, read back from the jump itself: the walk may have come in just before it. How long one is, the compare in front tells, or else
 * that it ends where the nearest of its targets begins. */
static u32 back(const Seg *s, u32 pc, u32 n) { return has(s, pc - n, 4) && pc - n < pc ? g32(s->data + (pc - n - s->addr)) : 0; }
static void distances(Walk *k, int si, u32 pc, int t, u32 w, int sure) {
    Seg *s = &k->r->seg[si];
    u32 table = 0, from = 0, size = 0, end = ~0u; int n = -1, sign = 0;
    if (t) {            /* add rN, pc; ldrh rN, [rN, #x]; lsl, asr by 16; add rN, pc; bx rN: from there, with the state in bit 0 */
        u32 h[6], rn = (w >> 3) & 15;
        if ((w & 0xFFC7) != 0x4700 || !has(s, pc - 10, 10) || pc < 10) return;
        for (u32 i = 0; i < 5; i++) h[i] = g16(s->data + (pc - 10 + 2 * i - s->addr));
        if (h[0] != (0x4478 | rn) || (h[1] & 0xF83F) != (0x8800 | rn << 3 | rn) || h[2] != (0x0400 | rn << 3 | rn) || h[3] != (0x1400 | rn << 3 | rn) || h[4] != h[0]) return;
        table = pc - 6 + (h[1] >> 6 & 31) * 2; from = pc + 2; size = 2; sign = 1;
        for (u32 i = 12; i < 28 && n < 0 && has(s, pc - i, 2); i += 2) { u32 c = g16(s->data + (pc - i - s->addr)); if ((c >> 11) == 5) n = (int)(c & 0xFF); }
    } else if ((w & 0x0FFFFFF0) == 0x008FF000) {        /* add rM, pc, rI, lsl #1; ldrh rN, [rM, #x]; add pc, pc, rN */
        u32 l = back(s, pc, 4), a = back(s, pc, 8);
        if ((l & 0x0FF000B0) != 0x01D000B0 || (l >> 12 & 15) != (w & 15) || (a & 0x0FFF0FF0) != 0x008F0080 || (a >> 12 & 15) != (l >> 16 & 15)) return;
        table = pc + ((l >> 4 & 0xF0) | (l & 15)); from = pc + 8; size = 2; sign = l >> 6 & 1;
        for (u32 i = 12; i < 44 && n < 0; i += 4) { u32 c = back(s, pc, i); if ((c & 0x0FF0FF00) == 0x03500000) n = (int)(c & 0xFF); }
    } else if ((w & 0x0FF0FFF0) == 0x0080F000) {        /* add rT, pc, #x; ldr rN, [rT, rI, lsl #2]; add pc, rN, rT: from the table on */
        u32 l = back(s, pc, 4), rt = l >> 16 & 15, rn = l >> 12 & 15, p = w >> 16 & 15, q = w & 15;
        if ((l & 0x0FF00FF0) != 0x07900100 || !((p == rt && q == rn) || (p == rn && q == rt))) return;
        for (u32 i = 8; i < 20 && !table; i += 4) {     /* or sub, and with something between the two */
            u32 a = back(s, pc, i), x = ror32(a & 0xFF, (a >> 8 & 15) * 2);
            if ((a & 0x0F3FF000) == (0x020F0000 | rt << 12) && ((a >> 22 & 3) == 2 || (a >> 22 & 3) == 1)) table = from = pc - i + 8 + (a & 1u << 23 ? x : 0u - x);
        }
        if (!table) return;
        size = 4;
    } else return;
    for (int i = 0; i < 1024 && (n < 0 || i <= n) && table + size <= end && has(s, table, size); i++, table += size) {
        u32 v = size == 4 ? g32(s->data + (table - s->addr)) : g16(s->data + (table - s->addr)), a = from + (sign ? (u32)sx(v, 16) : v);
        int th = t && (a & 1);
        a &= ~(u32)t;
        if (!has(s, a, th ? 2 : 4) || (!th && (a & 3))) break;
        if (a > table && a < end) end = a;
        go(k, si, a, th, sure);
    }
}

static void walk(Walk *k) {
    while (k->n) {
        Work w = k->w[--k->n];
        Seg *s = &k->r->seg[w.seg];
        u32 a = w.addr, hist[16];
        int nh = 0, t = w.thumb;
        u8 vis = t ? M_VISIT_T : M_VISIT_A;
        for (;;) {
            Ins in;
            if (!decode_flow(s, k->arch, a, t, &in)) break;
            u8 *m = mark(k, w.seg, a);
            if ((*m & vis) && (!w.sure || (*m & M_SURE))) break;
            *m |= vis;
            if (w.sure) { *m |= M_SURE; if (in.len == 4) m[1] |= M_SURE; }
            if (in.flow == FLOW_RET && !t && back(s, a, 4) == 0xE1A0E00F) in.flow = FLOW_ICALL;        /* mov lr, pc before it, even where the walk begins here */
            /* literals */
            u32 lit = 0;
            if (t && (in.w >> 11) == 9) lit = ((a + 4) & ~3u) + (in.w & 0xFF) * 4;
            else if (!t && (in.w & 0x0F7F0000) == 0x051F0000 && (in.w >> 28) != 15) lit = in.w & (1u << 23) ? a + 8 + (in.w & 0xFFF) : a + 8 - (in.w & 0xFFF);
            if (lit && has(s, lit, 4)) candidate(k, w.seg, g32(s->data + (lit - s->addr)));
            if (!t && (in.w & 0xFFFF0000) == 0xE28F0000) {      /* a saved resume point: OS_SaveContext */
                u32 v = a + 8 + ror32(in.w & 0xFF, ((in.w >> 8) & 15) * 2) - 4;
                if (has(s, v, 4) && !(v & 3)) go(k, w.seg, v, 0, 0);
            }
            if (!t && (in.w & 0xFFFFF000) == 0xE28FE000) go(k, w.seg, a + 8 + ror32(in.w & 0xFF, ((in.w >> 8) & 15) * 2), 0, w.sure);      /* add lr, pc: where a call comes back to */
            else if (!t && ((in.w & 0x0FFF0000) == 0x028F0000 || (in.w & 0x0FFF0000) == 0x024F0000) && (in.w >> 28) != 15) {      /* the place of something near: a table, or code that is jumped to */
                u32 x = ror32(in.w & 0xFF, ((in.w >> 8) & 15) * 2), to = in.w & (1u << 23) ? a + 8 + x : a + 8 - x;
                if (!(to & 3) && has(s, to, 4)) candidate(k, w.seg, to);
            }
            if (in.flow == FLOW_RET) { tables(k, w.seg, a, t, &in, hist, nh, w.sure); distances(k, w.seg, a, t, in.w, w.sure); }
            if (in.has_target) go(k, w.seg, in.target, in.target_t, w.sure);
            u32 next = a + (u32)in.len;
            if ((in.flow == FLOW_CALL || in.flow == FLOW_ICALL || in.flow == FLOW_SPLIT) && has(s, next, 2))
                *mark(k, w.seg, next) |= t ? M_LABEL_T : M_LABEL_A;
            if (in.flow == FLOW_STOP || (!in.cond && (in.flow == FLOW_JUMP || in.flow == FLOW_RET))) break;
            if (nh == 16) { memmove(hist, hist + 1, 15 * sizeof *hist); nh = 15; }
            hist[nh++] = in.w;
            a = next;
        }
    }
}

void discover(Rom *r, int cpu, const Extra *extra, int nextra) {
    Walk k = {r, cpu, cpu == 9 ? 5 : 4, 0, 0, 0};
    go(&k, -1, cpu == 9 ? r->entry9 : r->entry7, 0, 1);
    walk(&k);
    for (int i = 0; i < nextra; i++) go(&k, -1, extra[i].addr, extra[i].thumb, 0);
    for (int i = 0; i < r->nseg; i++) if (r->seg[i].cpu == cpu && r->seg[i].kind == SEG_STUB) go(&k, i, r->seg[i].addr, 0, 0);
    walk(&k);
    /* tables of function pointers in data: every word no certain code covers */
    for (int i = 0; i < r->nseg; i++) {
        Seg *s = &r->seg[i];
        if (s->cpu != cpu) continue;
        for (u32 o = -s->addr & 3; o + 4 <= s->len; o += 4)
            if (!((s->mark[o / 2] | s->mark[o / 2 + 1]) & M_SURE)) { candidate(&k, i, g32(s->data + o)); walk(&k); }
    }
    free(k.w);
}
