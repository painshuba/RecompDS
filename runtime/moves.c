/* 2D that moves: see moves.h. */
#include <stdlib.h>
#include "nds.h"
#include "moves.h"
#define R(l, off) get16((l)->r + (off) - 8)
static inline u16 get16(const u8 *p) { u16 v; memcpy(&v, p, 2); return v; }
static inline void put16(u8 *p, int v) { u16 h = (u16)v; memcpy(p, &h, 2); }
static MvStep *back(Moves *m, int n) { return &m->st[(m->at + n) & 3]; }
static int part_of(int d, int part, int of) { int v = (abs(d) * part * 2 + of) / (of * 2); return d < 0 ? -v : v; }        /* the same both ways: what goes along with a layer stays on it */
static int round_(int d, int size) { d &= size - 1; return d >= size / 2 ? d - size : d; }      /* the short way round a map */
static int goes_on(int d, int before) { return !d || (d > 0 ? before > 0 : before < 0); }

/* ---- noting ---- */
void moves_line(Moves *m, u32 frame, int y, const u8 *io, const u8 *oam, int screen, int not) {
    MvStep *n = back(m, 0), *b = back(m, 1);
    if (!y) {
        if (frame != m->frame + 1) { for (int i = 0; i < 4; i++) m->st[i].frame = 0; m->frames = 0; }      /* some were left out */
        m->frame = frame; m->fine = 1;
        n->screen = screen; memcpy(n->oam, oam, sizeof n->oam);
        m->part = m->frames && frame - b->frame < (u32)m->frames ? (int)(frame - b->frame) : 0;
        if (m->part && (b->screen != screen || memcmp(b->oam, oam, sizeof b->oam))) m->part = 0;
        if (m->part) {
            memcpy(m->oam, oam, sizeof m->oam);
            for (int i = 0; i < 128; i++) if (m->sprite[i >> 5] >> (i & 31) & 1) {
                const u16 a0 = get16(oam + i * 8), a1 = get16(oam + i * 8 + 2); const int left = m->frames - m->part;
                put16(m->oam + i * 8, (a0 & 0xFF00) | ((a0 - part_of(b->step[i][1], left, m->frames)) & 0xFF));
                put16(m->oam + i * 8 + 2, (a1 & 0xFE00) | ((a1 - part_of(b->step[i][0], left, m->frames)) & 0x1FF));
            }
        }
    }
    if (not || n->screen != screen) { m->fine = 0; m->part = 0; return; }
    MvLine *l = &n->line[y];
    memcpy(&l->cnt, io, 4); memcpy(l->r, io + 8, sizeof l->r);
    if (m->part && memcmp(l, &b->line[y], sizeof *l)) m->part = 0;
}
void moves_mix(const Moves *m, int y, u8 *io) {
    const MvLine *b = &m->st[(m->at + 1) & 3].line[y], *a = &m->st[(m->at + 2) & 3].line[y];
    const int left = m->frames - m->part;
    for (int i = 0; i < 4; i++) if (m->layer >> i & 1) for (int k = 0; k < 2; k++) {
        const int off = 0x10 + 4 * i + 2 * k, size = R(b, 8 + 2 * i) >> (14 + k) & 1 ? 512 : 256;
        put16(io + off, (R(b, off) - part_of(round_(R(b, off) - R(a, off), i == 0 && b->cnt & 8 ? 512 : size), left, m->frames)) & 511);
    }
    if (m->gone) {
        const int w = m->gone - 1; u32 cnt; memcpy(&cnt, io, 4); cnt |= 0x2000u << w; memcpy(io, &cnt, 4);
        put16(io + 0x40 + 2 * w, R(a, 0x40 + 2 * w)); put16(io + 0x48, R(a, 0x48)); put16(io + 0x4A, R(a, 0x4A));
    }
    for (int w = 0; w < 2; w++) if (m->layer >> (4 + w) & 1) {
        const u16 va = R(a, 0x44 + 2 * w), vb = m->gone ? SCREEN_H : R(b, 0x44 + 2 * w), ha = R(a, 0x40 + 2 * w), hb = m->gone ? ha : R(b, 0x40 + 2 * w);
        const int in = y >= va >> 8 && y < (va & 255) && y >= vb >> 8 && y < (vb & 255);
        int v[2], x[2];
        for (int k = 0; k < 2; k++) {
            const int s = k ? 0 : 8; int p = ha >> s & 255, q = hb >> s & 255;
            v[k] = (va >> s & 255) + m->edge[w][k] - part_of(m->edge[w][k], left, m->frames);
            v[k] = v[k] < 0 ? 0 : v[k] > SCREEN_H ? SCREEN_H : v[k];
            if (k) { p = p ? p : 256; q = q ? q : 256; }
            x[k] = q - part_of(q - p, left, m->frames);
        }
        put16(io + 0x44 + 2 * w, v[0] << 8 | v[1]);
        if (in && ha != hb) put16(io + 0x40 + 2 * w, x[0] << 8 | (x[1] > 255 ? x[0] ? 0 : 255 : x[1]));       /* only a line both have the window on has two places for its edges */
    }
}

/* ---- which steps are moves ---- */
static const u8 obj_w[3][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}}, obj_h[3][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}};
typedef struct { int on, x, y, w, h; u16 a0, a1, a2; } Spr;
static Spr sprite(const u8 *oam, int i) {
    Spr s = {.a0 = get16(oam + i * 8), .a1 = get16(oam + i * 8 + 2), .a2 = get16(oam + i * 8 + 4)};
    if ((s.a0 & 0x300) == 0x200 || s.a0 >> 14 == 3) return s;
    const int two = (s.a0 & 0x300) == 0x300;
    s.w = obj_w[s.a0 >> 14][s.a1 >> 14] << two; s.h = obj_h[s.a0 >> 14][s.a1 >> 14] << two;
    s.x = round_(s.a1 & 511, 512); s.y = s.a0 & 255; if (s.y >= SCREEN_H) s.y -= 256;
    s.on = 1;
    return s;
}
static int alike(const Spr *a, const Spr *b, int tile) { return a->on && b->on && !((a->a0 ^ b->a0) & 0xFF00) && !((a->a1 ^ b->a1) & 0xFE00) && (!tile || a->a2 == b->a2); }
static int outside(int x, int y, const Spr *s) { return x + s->w <= 0 || x >= SCREEN_W || y + s->h <= 0 || y >= SCREEN_H; }
/* Where each sprite of b was in a: in the same place of the list, or, where the list was sorted anew, the only one like it that is near. */
static void follow(const MvStep *a, MvStep *b, s16 from[128]) {
    u8 used[128] = {0}; Spr was[128], is[128];
    for (int i = 0; i < 128; i++) { was[i] = sprite(a->oam, i); is[i] = sprite(b->oam, i); from[i] = -1; if (alike(&was[i], &is[i], 1)) from[i] = (s16)i, used[i] = 1; }
    for (int i = 0; i < 128; i++) {
        const Spr *q = &is[i]; int n = 0;
        if (q->on && from[i] < 0) {
            for (int j = 0; j < 128; j++) if (alike(&was[j], q, 1) && abs(was[j].x - q->x) < MOVE_FAR && abs(was[j].y - q->y) < MOVE_FAR) { n++; from[i] = (s16)j; }
            if (n != 1 || used[from[i]]) from[i] = -1;
        }
        b->knows[i] = from[i] >= 0; b->step[i][0] = b->step[i][1] = 0;
        if (b->knows[i]) { b->step[i][0] = (s16)(q->x - was[from[i]].x); b->step[i][1] = (s16)round_(q->y - was[from[i]].y, 256); }
    }
}
/* what a background is in this mode: 0 not shown, 1 text, 2 anything else, 3 the 3D layer */
static int kind(u32 cnt, int i) {
    static const u8 text[8] = {15, 7, 3, 7, 3, 3, 1, 0};
    if (!(cnt >> (8 + i) & 1)) return 0;
    return i == 0 && cnt & 8 ? 3 : text[cnt & 7] >> i & 1 ? 1 : 2;
}
static int whole(const MvStep *s, int w) {      /* a window that is over all of the screen and leaves out nothing */
    for (int y = 0; y < SCREEN_H; y++) {
        const MvLine *l = &s->line[y]; const u16 h = R(l, 0x40 + 2 * w), v = R(l, 0x44 + 2 * w);
        if ((R(l, 0x48) >> (8 * w) & 0x3F) != 0x3F || y < v >> 8 || y >= (v & 255) || h >> 8 > 2 || ((h & 255) && (h & 255) < 254) || !h) return 0;
    }
    return 1;
}
/* how far a layer came with the last step, the same in all lines; 0: no single way */
static int way(const MvStep *a, const MvStep *b, int i, int out[2]) {
    for (int y = 0; y < SCREEN_H; y++) for (int k = 0; k < 2; k++) {
        const MvLine *p = &a->line[y], *q = &b->line[y]; const int off = 0x10 + 4 * i + 2 * k;
        const int d = -round_(R(q, off) - R(p, off), R(q, 8 + 2 * i) >> (14 + k) & 1 ? 512 : 256);
        if (y && d != out[k]) return 0;
        out[k] = d;
    }
    return 1;
}
/* Is the step from a to b a move that the one before, from z to a, was the beginning of? 0: something is elsewhere at once, so there is nothing to show between them. */
static int between_(int v) { return v < 0 ? 0 : v > SCREEN_H ? SCREEN_H : v; }
static int plan(Moves *m, const MvStep *z, const MvStep *a, MvStep *b, const s16 from[128]) {
    const int far = MOVE_FAR * m->frames; int most = 0, with[4][2], n = 0;
    m->layer = m->gone = 0; memset(m->edge, 0, sizeof m->edge); memset(m->sprite, 0, sizeof m->sprite);
    if (a->screen != b->screen || z->screen != a->screen) return 0;
    int differ = 0;             /* bit by window: on in one of the two only */
    for (int y = 0; y < SCREEN_H; y++) {
        const MvLine *p = &a->line[y], *q = &b->line[y], *o = &z->line[y]; const u32 not = p->cnt ^ q->cnt;
        if (not & ~0x6000u) return 0;
        differ |= not >> 13;
        if (q->cnt >> 13 & 7 && (R(p, 0x48) != R(q, 0x48) || R(p, 0x4A) != R(q, 0x4A)) && !differ) return 0;
        for (int i = 0; i < 4; i++) {
            const int is = kind(q->cnt, i);
            if (!is) continue;
            if (R(p, 8 + 2 * i) != R(q, 8 + 2 * i)) return 0;
            if (is == 2) { if (memcmp(p->r + (i == 2 ? 0x18 : 0x28), q->r + (i == 2 ? 0x18 : 0x28), 16)) return 0; continue; }
            const int before = kind(o->cnt, i) == is && R(o, 8 + 2 * i) == R(p, 8 + 2 * i);
            for (int k = 0; k < (is == 3 ? 1 : 2); k++) {
                const int off = 0x10 + 4 * i + 2 * k, size = is == 3 || R(q, 8 + 2 * i) >> (14 + k) & 1 ? 512 : 256, d = round_(R(q, off) - R(p, off), size);
                if (!d) continue;
                if (abs(d) >= far) return 0;
                if (!before || !goes_on(d, round_(R(p, off) - R(o, off), size))) { if (abs(d) > 1) return 0; continue; }
                m->layer |= (u8)(1 << i); if (abs(d) > most) most = abs(d);
            }
        }
    }
    /* a layer goes as a whole or not at all */
    for (int i = 0; i < 4; i++) if (m->layer >> i & 1 && kind(b->line[0].cnt, i) == 1) { int w[2] = {0, 0}; if (way(a, b, i, w) && (w[0] || w[1])) { with[n][0] = w[0]; with[n++][1] = w[1]; } }
    for (int w = 0; w < 2; w++) {
        const MvLine *is = &a->line[96];
        if (differ >> w & 1 && is->cnt >> (13 + w) & 1 && !whole(a, w)) {          /* it is over at the end of a slide, when it has come to the top */
            const u16 v = R(is, 0x44 + 2 * w); int k = 0;
            if (b->line[0].cnt >> 13 & 7 || (R(is, 0x48) >> (8 * w) & 0x3F) != 0x3F || (v & 255) < SCREEN_H) return 0;
            for (int y = 0; y < SCREEN_H; y++) if (memcmp(a->line[y].r + 0x38, is->r + 0x38, 12)) return 0;
            while (k < n && (with[k][1] >= 0 || (v >> 8) + with[k][1] > 0)) k++;
            if (k == n) return 0;
            m->edge[w][0] = (s16)with[k][1]; m->gone = (u8)(1 + w); m->layer |= (u8)(16 << w);
            continue;
        }
        if (differ >> w & 1) { if (!whole(a->line[0].cnt >> (13 + w) & 1 ? a : b, w)) return 0; continue; }
        const int had = z->line[0].cnt >> (13 + w) & 1; int moves = 0;
        for (int y = 0; y < SCREEN_H; y++) {
            const MvLine *p = &a->line[y], *q = &b->line[y], *o = &z->line[y];
            if (!(q->cnt >> (13 + w) & 1)) continue;
            const u16 v[3] = {R(o, 0x44 + 2 * w), R(p, 0x44 + 2 * w), R(q, 0x44 + 2 * w)}, h[3] = {R(o, 0x40 + 2 * w), R(p, 0x40 + 2 * w), R(q, 0x40 + 2 * w)};
            if (v[1] != v[2] || m->edge[w][0] || m->edge[w][1]) for (int s = 0; s < 16; s += 8) {
                int d = (v[2] >> s & 255) - (v[1] >> s & 255), along = 0;
                for (int i = 0; i < n && d; i++) if (with[i][1] && between_((v[1] >> s & 255) + with[i][1]) == (v[2] >> s & 255)) { along = 1; d = with[i][1]; }
                if (y && d != m->edge[w][!s]) return 0;             /* the lines have one window */
                m->edge[w][!s] = (s16)d;
                if (v[1] >> 8 > (v[1] & 255) || v[2] >> 8 > (v[2] & 255) || abs(d) >= far || !(along || (had && goes_on(d, (v[1] >> s & 255) - (v[0] >> s & 255))))) return 0;
                moves |= d != 0; if (abs(d) > most) most = abs(d);
            }
            const int in = y >= v[1] >> 8 && y < (v[1] & 255) && y >= v[2] >> 8 && y < (v[2] & 255);
            if (in && h[1] != h[2]) {
                if (!h[1] || !h[2]) return 0;
                for (int s = 0; s < 16; s += 8) {
                    int e[3]; for (int k = 0; k < 3; k++) { e[k] = h[k] >> s & 255; if (!s && !e[k]) e[k] = 256; }
                    const int d = e[2] - e[1];
                    if (abs(d) >= far || !had || !goes_on(d, e[1] - e[0])) return 0;
                    moves |= d != 0; if (abs(d) > most) most = abs(d);
                }
                if (h[1] >> 8 > (h[1] & 255) && (h[1] & 255)) return 0;
                if (h[2] >> 8 > (h[2] & 255) && (h[2] & 255)) return 0;
            }
        }
        if (moves) m->layer |= (u8)(16 << w);
    }
    if (b->line[0].cnt >> 12 & 1) {
        Spr s[128], was[128]; int late[128], nlate = 0;
        for (int i = 0; i < 128; i++) was[i] = sprite(a->oam, i);
        for (int i = 0; i < 128; i++) {
            s[i] = sprite(b->oam, i);
            if (!s[i].on) continue;
            const int dx = b->step[i][0], dy = b->step[i][1], d = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
            if (from[i] >= 0 && !d) continue;
            /* along with a layer, from the same place in the list or another: many sprites of a page are alike */
            const Spr p = was[i]; const int own = from[i] >= 0 && d < MOVE_FAR; int best = -1;
            for (int k = 0; k < n && best < 0; k++) {
                const int x = s[i].x - with[k][0], y = s[i].y - with[k][1];
                if (alike(&p, &s[i], 0) && p.x == x && !round_(p.y - y, 256)) best = k;
                for (int j = 0; j < 128 && best < 0; j++) if (alike(&was[j], &s[i], 1) && was[j].x == x && !round_(was[j].y - y, 256)) best = k;
            }
            int go = best < 0 && own && a->knows[from[i]] && goes_on(dx, a->step[from[i]][0]) && goes_on(dy, a->step[from[i]][1]);
            for (int k = 0; k < n && best < 0 && !own; k++) if (outside(s[i].x - with[k][0], s[i].y - with[k][1], &s[i])) best = k;        /* it has come into view with it */
            if (best >= 0) { go = 1; b->step[i][0] = (s16)with[best][0]; b->step[i][1] = (s16)with[best][1]; b->knows[i] = 1; }
            if (!go && from[i] < 0 && alike(&p, &s[i], 0)) late[nlate++] = i;
            if (!go) continue;
            m->sprite[i >> 5] |= 1u << (i & 31);
            const int e = abs(b->step[i][0]) > abs(b->step[i][1]) ? abs(b->step[i][0]) : abs(b->step[i][1]);
            if (e > most) most = e;
        }
        /* a figure of several sprites, of which one has a new picture: it goes with the one beside it */
        for (int k = 0; k < nlate; k++) {
            const int i = late[k]; const Spr p = was[i]; const int dx = s[i].x - p.x, dy = round_(s[i].y - p.y, 256);
            for (int j = 0; j < 128; j++) if (m->sprite[j >> 5] >> (j & 31) & 1 && b->step[j][0] == dx && b->step[j][1] == dy && s[j].x <= s[i].x + s[i].w && s[i].x <= s[j].x + s[j].w && s[j].y <= s[i].y + s[i].h && s[i].y <= s[j].y + s[j].h) {
                b->step[i][0] = (s16)dx; b->step[i][1] = (s16)dy; m->sprite[i >> 5] |= 1u << (i & 31); break;
            }
        }
    }
    return most > 1;            /* a pixel at a time has nothing in between */
}
int moves_end(Moves *m) {
    MvStep *n = back(m, 0), *b = back(m, 1);
    if (!m->fine) { for (int i = 0; i < 4; i++) m->st[i].frame = 0; m->frames = 0; return 0; }
    if (b->frame && b->screen == n->screen && !memcmp(b->line, n->line, sizeof n->line) && !memcmp(b->oam, n->oam, sizeof n->oam)) return 0;
    n->frame = m->frame; m->frames = 0;
    memset(n->knows, 0, sizeof n->knows);
    const MvStep *z = back(m, 2);
    if (b->frame) {
        const u32 took = n->frame - b->frame; s16 from[128];
        if (took >= 2 && took <= 4) follow(b, n, from);         /* a game that moves in every frame needs none of this */
        if (z->frame && took >= 2 && took <= 4) { m->frames = (int)took; if (!plan(m, z, b, n, from)) m->frames = 0; }
    }
    m->at = (m->at + 3) & 3;
    return 1;
}
