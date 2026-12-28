/* What any game's scene is like, told from what it sends: where the camera is and how it has moved, which way is up, what is only a painted sky, and
 * whether a sun could shine in at all. hd_mesh.c has the places in front of the camera; hd_gl.c draws the shadows with the answers.
 *
 * A game never says how its camera moves, only where each thing is in front of it. But things that stand still in the world all move alike there, and
 * most of what is seen stands still: the motion that most of the scene agrees on is the camera's. With it the sun, and the grid of its shadow map, stay
 * with the world. When nothing agrees, shadows fade out rather than swing about. */
#include <math.h>
#include <stddef.h>
#include "hd_int.h"
#include "learnt.h"

static int even(HdTex *t) {
    if (!t) return 1;
    if (!t->rows) {
        t->rows = 1;
        for (u32 y = 0; y < t->h && t->rows == 1; y++) for (u32 x = 1; x < t->w; x++) if (t->raw[y * t->w + x] != t->raw[y * t->w]) { t->rows = 2; break; }
    }
    return t->rows == 1;
}
/* A sheet from edge to edge with the same colours at both, that is a pattern (its texture comes round, and more than once on the screen) or has none: the
 * same goes on beside the screen. v: its four corners */
static int goes_round(const GeoPoly *p, GeoVtx *v, HdTex *t, float ext) {
    s32 ds[4], dt[4];
    for (int k = 0; k < 4; k++) {
        if (abs(abs(v[k].x) - v[k].w) > v[k].w / 50 + 1) return 0;
        const int a = k ^ 1, b = 3 - k;         /* the corners next to it */
        const int c = (v[a].x > 0) != (v[k].x > 0) ? a : b;
        if ((v[c].x > 0) == (v[k].x > 0) || abs(v[c].y - v[k].y) > v[k].w / 100 || v[c].r != v[k].r || v[c].g != v[k].g || v[c].b != v[k].b) return 0;
        ds[k] = v[k].s - v[c].s; dt[k] = v[k].t - v[c].t;
        if (t && ((ds[k] && !(p->tex >> 16 & 1)) || (dt[k] && !(p->tex >> 17 & 1)) || (abs(ds[k]) < (s32)t->w * 24 && abs(dt[k]) < (s32)t->h * 24))) return 0;
    }
    const float by = (ext + 2) / 128, more = (by - 1) / 2;
    for (int k = 0; k < 4; k++) { v[k].x = (s32)((float)v[k].x * by); v[k].s += (s32)((float)ds[k] * more); v[k].t += (s32)((float)dt[k] * more); }
    return 1;
}
/* A sky or a wall made of a few pieces side by side, hung up so that it just fills the DS's screen: its own borders lie outside at the left and at the right, all the
 * way down, and inside the display. Its outermost pieces reach further, in their plane and with their picture going on, if that repeats. A border on one side
 * alone is where a thing ends, and stays. */
typedef struct { u16 poly; u8 a, b, side; } Border;     /* the corners at the border; the ones they are measured from are their other neighbours */
static int alike(const GeoPoly *a, const GeoPoly *b) { return a->mtx == b->mtx && a->attr == b->attr && a->proj == b->proj; }
static void hung_sheets(Geo *g, float ext) {
    enum { MANY = 64 }; static Border e[MANY]; int n = 0;
    const float far = (ext + 2) / 128;
    for (u32 i = 0; i < g->npoly; i++) {
        const GeoPoly *p = &g->poly[i]; const s32 *P = g->proj[p->proj]; const GeoVtx *v = &g->vtx[p->first];
        if (p->n != 4 || p->hidden || p->wide || (p->viewport & 0xFF) || (p->viewport >> 16 & 0xFF) != 255 || abs(P[3]) + abs(P[7]) + abs(P[11]) <= 2) continue;
        int out[2] = {0, 0}, in = 0;
        for (int k = 0; k < 4; k++) { if (v[k].w <= 64) { in = -9; break; } if (v[k].x < -v[k].w) out[0] |= 1 << k; else if (v[k].x > v[k].w) out[1] |= 1 << k; else in++; }
        if (in < 0) continue;
        for (int c = 0; c < 2; c++) for (int k = 0; k < 4; k++) {
            const int a = k, b = (k + 1) & 3, a1 = (k + 3) & 3, b1 = (k + 2) & 3;
            if (out[c] != (1 << a | 1 << b) || (c ? v[a1].x > v[a].x : v[a1].x < v[a].x)) continue;
            const float xa = fabsf((float)v[a].x / (float)v[a].w), xb = fabsf((float)v[b].x / (float)v[b].w);
            if (xa > far && xb > far) continue;
            /* there is more of the picture where it repeats, or where it is one colour that way */
            const s32 ds = v[a].s - v[a1].s, dt = v[a].t - v[a1].t;
            if ((p->tex >> 26 & 7) && ((ds && !(p->tex >> 16 & 1)) || (dt && !(p->tex >> 17 & 1)))) continue;
            if (n == MANY) return;          /* no sheet: a landscape */
            e[n++] = (Border){(u16)i, (u8)a, (u8)b, (u8)c};
        }
    }
    static u8 done[MANY]; memset(done, 0, sizeof done);
    for (int i = 0; i < n; i++) if (!done[i]) {
        const GeoPoly *of = &g->poly[e[i].poly]; float high[2] = {0, 0}, most = 0; int ends = 1;
        for (int j = i; j < n; j++) if (alike(&g->poly[e[j].poly], of)) {
            done[j] = 1;
            const GeoPoly *p = &g->poly[e[j].poly]; const GeoVtx *v = &g->vtx[p->first], *q[2] = {&v[e[j].a], &v[e[j].b]}, *r[2] = {&v[(e[j].a + 3) & 3], &v[(e[j].b + 1) & 3]};
            float y[2];
            for (int k = 0; k < 2; k++) {
                const float to = e[j].side ? far : -far, dx = (float)(q[k]->x - r[k]->x), dw = (float)(q[k]->w - r[k]->w), under = dx - to * dw;
                const float m = (to * (float)q[k]->w - (float)q[k]->x) / under;
                if (!(under * to > 0) || m > 3 || (float)q[k]->w + m * dw < 64) ends = 0;
                most = fmaxf(most, m);
                y[k] = 96 - 96.f * (float)q[k]->y / (float)q[k]->w; y[k] = fminf(192, fmaxf(0, y[k]));
            }
            high[e[j].side] += fabsf(y[1] - y[0]);
        }
        if (!ends || most <= 0 || high[0] < 180 || high[1] < 180 || high[0] > 200 || high[1] > 200) continue;
        /* does anything else of it go on there? */
        for (int j = i; j < n && ends; j++) if (alike(&g->poly[e[j].poly], of)) {
            const GeoVtx *v = &g->vtx[g->poly[e[j].poly].first], *a = &v[e[j].a], *b = &v[e[j].b];
            for (u32 k = 0; k < g->npoly && ends; k++) {
                const GeoPoly *p = &g->poly[k]; int hit = 0;
                if (k == e[j].poly || !alike(p, of) || p->hidden) continue;
                for (int c = 0; c < p->n; c++) { const GeoVtx *u = &g->vtx[p->first + c]; hit += (u->x == a->x && u->y == a->y && u->w == a->w) || (u->x == b->x && u->y == b->y && u->w == b->w); }
                ends = hit < 2;
            }
        }
        for (int j = i; j < n && ends; j++) if (alike(&g->poly[e[j].poly], of)) {
            GeoVtx *v = &g->vtx[g->poly[e[j].poly].first];
            for (int k = 0; k < 2; k++) {
                GeoVtx *q = &v[k ? e[j].b : e[j].a]; const GeoVtx *r = &v[k ? (e[j].b + 1) & 3 : (e[j].a + 3) & 3];
#define ON(c) q->c += (s32)((float)(q->c - r->c) * most)
                ON(x); ON(y); ON(z); ON(w); ON(s); ON(t);
#undef ON
            }
        }
    }
}
/* What the picture on a sheet has along its left (k 0) or right edge, or `deep` texels further in, line by line of the screen. from: where in the texture each of the 96 is. How many of them are clear */
static int along(const GeoPoly *p, const GeoVtx *v, const HdTex *t, int k, int deep, u8 out[96][3], s32 from[96][2]) {
    int clear = 0;
    for (int a = 0; a < 4; a++) {
        const int b = (a + 1) & 3; if ((v[a].x > 0) != k || (v[b].x > 0) != k) continue;
        const GeoVtx *in = &v[(a + 3) & 3];
        for (int i = 0; i < 96; i++) {
            const float f = ((float)i + .5f) / 96;
            int at[2] = {(int)((float)v[a].s + f * (float)(v[b].s - v[a].s)) + ((in->s > v[a].s) - (in->s < v[a].s)) * (8 + 16 * deep), (int)((float)v[a].t + f * (float)(v[b].t - v[a].t)) + ((in->t > v[a].t) - (in->t < v[a].t)) * (8 + 16 * deep)};
            from[i][0] = at[0]; from[i][1] = at[1];
            for (int c = 0; c < 2; c++) {
                const int size = (int)(c ? t->h : t->w), on = p->tex >> (16 + c) & 1, turn = p->tex >> (18 + c) & 1; int q = at[c] >> 4;
                if (on && turn) { q &= 2 * size - 1; if (q >= size) q = 2 * size - 1 - q; } else if (on) q &= size - 1; else q = q < 0 ? 0 : q >= size ? size - 1 : q;
                at[c] = q;
            }
            const u32 x = t->raw[at[1] * (int)t->w + at[0]]; const int by[3] = {v[a].r, v[a].g, v[a].b};
            for (int c = 0; c < 3; c++) out[i][c] = (u8)((x >> (c * 8) & 255) * (p->attr >> 4 & 1 ? 63 : by[c]) / 63);
            clear += x >> 24 < 128;
        }
        return clear;
    }
    return 96;
}
static int off(const u8 *a, const u8 *b) { return abs(a[0] - b[0]) + abs(a[1] - b[1]) + abs(a[2] - b[2]); }
/* Whether the colours at both edges of such a picture can go on beside it: not where they change all the way down, as a drawing's do that was cut off there and would leave
 * streaks. Then `one` is where in it the colour is that more than half of each edge has, if there is one */
static int edges_even(const GeoPoly *p, const GeoVtx *v, const HdTex *t, s32 one[2], int *some) {
    static u8 e[2][96][3]; static s32 from[2][96][2]; int uneven = 0, most = 0;
    *some = 0;
    for (int k = 0; k < 2; k++) {
        int steps = 0;
        if (along(p, v, t, k, 0, e[k], from[k]) > 4) return 1;          /* one that is seen through there: the view goes on behind it */
        for (int i = 1; i < 96; i++) steps += off(e[k][i], e[k][i - 1]) > 72;
        uneven |= steps > 20;
        /* ... nor where they are others a few columns further in on many lines: things are drawn there, and only their ends would go on */
        static u8 in[96][3]; static s32 there[96][2]; int others = 0;
        along(p, v, t, k, 4, in, there);
        for (int i = 0; i < 96; i++) others += off(e[k][i], in[i]) > 48;
        uneven |= others > 9;
    }
    if (!uneven) return 1;
    for (int k = 0; k < 2; k++) for (int i = 0; i < 96; i += 3) {
        int n[2] = {0, 0}; for (int j = 0; j < 192; j++) n[j / 96] += off(e[j / 96][j % 96], e[k][i]) < 40;
        if (n[0] > 48 && n[1] > 48 && n[0] + n[1] > most) { most = n[0] + n[1]; memcpy(one, from[k][i], sizeof from[k][i]); *some = 1; }
    }
    return 0;
}
/* A wipe's mask: a sheet with a hole in it, one and the same colour all along its left and its right edge, that ends beside the DS's screen but inside the display. Its game lays more of that
 * colour round it only once it is smaller than the screen */
static int mask(const GeoPoly *p, const GeoVtx *v, const HdTex *t, float ext) {
    static u8 e[2][96][3]; static s32 from[96][2]; const s32 w = v->w; int near = 0;
    if (!t || !t->holes || (p->attr >> 16 & 31) < 31) return 0;
    for (int k = 0; k < 4; k++) {
        const GeoVtx *a = &v[k], *b = &v[(k + 1) & 3];
        if (abs(a->x - b->x) > w / 128 && abs(a->y - b->y) > w / 96) return 0;         /* upright, and no other shape */
        near |= abs(a->x) > w - w / 50 && (float)abs(a->x) < (float)w * ext / 128;
    }
    if (!near || (v[0].x > 0) == (v[2].x > 0) || abs(v[0].y - v[2].y) < w * 3 / 2) return 0;
    for (int k = 0; k < 2; k++) {
        if (along(p, v, t, k, 0, e[k], from) > 24) return 0;            /* the hole may just touch it */
        for (int i = 0; i < 96; i++) if (off(e[k][i], e[0][0]) > 24) return 0;
    }
    return 1;
}
/* two pieces beside polygon i, right after it, that show nothing but the colours along its left and its right edge; solid: the one in its corner */
static int wings(Geo *g, u32 i, float ext, int solid) {
    if (g->npoly + 2 > GEO_POLYS || g->nvtx + 8 > GEO_VERTS) return 0;
    const GeoVtx *v = &g->vtx[g->poly[i].first]; GeoVtx o[8]; int n = 0;
    for (int k = 0; k < 4 && n < 8; k++) {
        const int a = k, b = (k + 1) & 3; if ((v[a].x > 0) != (v[b].x > 0)) continue;
        const int of[4] = {b, a, a, b}, from[4] = {(b + 1) & 3, (a + 3) & 3, (a + 3) & 3, (b + 1) & 3};      /* round the other way than along its edge, so that it faces the same side */
        for (int c = 0; c < 4; c++) {
            GeoVtx q = v[of[c]]; const GeoVtx *f = &v[from[c]];
            q.s += (f->s > q.s) * 8 - (f->s < q.s) * 8; q.t += (f->t > q.t) * 8 - (f->t < q.t) * 8;           /* the middle of the outermost texel */
            if (c > 1) q.x = (s32)((float)q.x * (ext + 2) / 128);
            o[n++] = q;
        }
    }
    if (n != 8) return 0;
    memmove(&g->poly[i + 3], &g->poly[i + 1], (g->npoly - i - 1) * sizeof *g->poly); memmove(&g->tex[i + 3], &g->tex[i + 1], (g->npoly - i - 1) * sizeof *g->tex);
    for (u32 k = 1; k < 3; k++) { g->poly[i + k] = g->poly[i]; g->poly[i + k].first = (u16)(g->nvtx + (k - 1) * 4); g->poly[i + k].wide = 2; g->tex[i + k] = g->tex[i]; }
    s32 one[2]; int some;
    if (solid) for (int k = 0; k < 8; k++) { const GeoVtx *c = &v[0], *f = &v[2]; o[k].s = c->s + (f->s > c->s ? 8 : -8); o[k].t = c->t + (f->t > c->t ? 8 : -8); }
    else if (g->tex[i] && !edges_even(&g->poly[i], v, g->tex[i], one, &some)) {
        for (int k = 0; k < 8; k++) { if (some) o[k].s = one[0], o[k].t = one[1]; else o[k].r = o[k].g = o[k].b = 0; }
        for (u32 k = 1; k < 3 && !some; k++) { g->poly[i + k].tex = 0; g->tex[i + k] = 0; }
    }
    memcpy(&g->vtx[g->nvtx], o, sizeof o); g->nvtx += 8; g->npoly += 2;
    return 1;
}
/* The strips of a disc: polygons one after the other that are drawn alike, one of which has a slanting end near an edge of the screen. How many from i on, or 0. A wipe's
 * circle that is just as wide as the screen is no sheet: it is as round on a wider display. */
static u32 disc(const Geo *g, u32 i) {
    u32 n = 0; int slant = 0;
    for (; i + n < g->npoly && alike(&g->poly[i + n], &g->poly[i]) && g->tex[i + n] == g->tex[i]; n++) {
        const GeoPoly *p = &g->poly[i + n]; const GeoVtx *v = &g->vtx[p->first];
        for (int k = 0; k < p->n; k++) {
            const GeoVtx *a = &v[k], *b = &v[(k + 1) % p->n]; const s32 w = a->w;
            if (w <= 0 || b->w != w || (a->x > 0) != (b->x > 0) || abs(abs(a->x) - w) > w / 50 + 1 || abs(abs(b->x) - w) > w / 50 + 1) continue;
            slant |= abs(a->x - b->x) > w / 512 + 1 && abs(a->y - b->y) > w / 128;
        }
    }
    return slant && n > 5 ? n : 0;
}
/* What a game lays flat over its whole screen to darken it, to blend from one scene to the next or as black bars above and below ends at the DS's edges.
 * Where it looks the same all along each line it goes on to the display's. A picture in one piece before a view that goes on (mist, a frame to look through)
 * keeps its shape, and the colours at its edges go on beside it. Any other picture is left alone: see sides() in hd_gl.c. */
/* The lines on which a sheet without an eye goes on to the display's own edge, ext from the middle: a wipe with a hole of any shape in it, which its game draws far larger than the
 * screen. It covers the sides itself. */
void scene_covers(const Geo *g, float ext, u8 on[2][SCREEN_H]) {
    memset(on, 0, 2 * SCREEN_H);
    for (u32 i = 0; i < g->npoly; i++) {
        const GeoPoly *p = &g->poly[i]; const s32 *P = g->proj[p->proj];
        if (p->hidden || p->n < 3 || abs(P[3]) + abs(P[7]) + abs(P[11]) > 2 || (p->attr >> 16 & 31) < 3) continue;
        for (int k = 0; k < 2; k++) {
            const float at = (k ? ext : -ext) / 128; float y0 = 1e9f, y1 = -1e9f;
            for (int c = 0; c < p->n; c++) {
                const GeoVtx *a = &g->vtx[p->first + c], *b = &g->vtx[p->first + (c + 1) % p->n]; if (a->w <= 0 || b->w <= 0) { y0 = 1e9f; y1 = -1e9f; break; }
                const float da = (float)a->x / (float)a->w - at, db = (float)b->x / (float)b->w - at; if ((da < 0) == (db < 0)) continue;
                const float ya = (float)a->y / (float)a->w, y = 96 - 96 * (ya + da / (da - db) * ((float)b->y / (float)b->w - ya)); y0 = fminf(y0, y); y1 = fmaxf(y1, y);
            }
            for (int y = y0 > 0 ? (int)ceilf(fminf(y0, SCREEN_H) - .5f) : 0; y < SCREEN_H && (float)y + .5f < y1; y++) on[k][y] = 1;
        }
    }
}
void scene_sheets(Geo *g, float ext) {
    if (ext < 131) return;
    hung_sheets(g, ext);
    int beyond[2] = {0, 0};
    for (u32 i = 0; i < g->npoly; i++) {
        const GeoPoly *p = &g->poly[i]; const s32 *P = g->proj[p->proj];
        if (p->hidden || abs(P[3]) + abs(P[7]) + abs(P[11]) <= 2) continue;
        for (int k = 0; k < p->n; k++) { const GeoVtx *v = &g->vtx[p->first + k]; if (v->w > 0 && abs(v->x) > v->w + v->w / 32) beyond[v->x > 0]++; }
    }
    const int view = beyond[0] > 12 && beyond[1] > 12;
    for (u32 i = 0, seen = 0; i < g->npoly; i++) {
        GeoPoly *p = &g->poly[i];
        GeoVtx *v = &g->vtx[p->first];
        const s32 *P = g->proj[p->proj];
        if (i >= seen && abs(P[3]) + abs(P[7]) + abs(P[11]) <= 2) {
            const u32 many = disc(g, i);
            if (many) { i += many - 1; continue; }
            for (seen = i + 1; seen < g->npoly && alike(&g->poly[seen], p) && g->tex[seen] == g->tex[i]; seen++) {}
        }
        if (p->n < 3 || p->hidden || (p->viewport & 0xFF) || (p->viewport >> 16 & 0xFF) != 255) continue;
        s32 top[2] = {INT32_MAX, INT32_MAX}, low[2] = {INT32_MIN, INT32_MIN}; int bad = 0, plain = 1;
        const s32 w = v->w;
        for (int k = 0; k < p->n && !bad; k++) {
            bad = v[k].w <= 0 || abs(v[k].w - w) > w >> 9 ;
            plain &= v[k].r == v[0].r && v[k].g == v[0].g && v[k].b == v[0].b;
            if (abs(abs(v[k].x) - w) > w / 50 + 1) continue;
            int e = v[k].x > 0;
            if (v[k].y < top[e]) top[e] = v[k].y;
            if (v[k].y > low[e]) low[e] = v[k].y;
        }
        /* a tint is often a little larger than the DS's screen, which hides that: it ends beside it all the same */
        int past = 0; for (int k = 0; k < p->n; k++) past += abs(v[k].x) >= w && (float)abs(v[k].x) < (float)w * (ext + 2) / 128;
        const int larger = !bad && p->n == 4 && past == 4 && plain && even(g->tex[i]);
        for (int k = 0; k < 4 && larger; k++) { const int e = v[k].x > 0; if (v[k].y < top[e]) top[e] = v[k].y; if (v[k].y > low[e]) low[e] = v[k].y; }
        const int l = low[0] > top[0], o = low[1] > top[1];
        if (!bad && l && o && p->n == 4 && goes_round(p, v, g->tex[i], ext)) { p->wide = 1; continue; }
        if (!bad && p->n == 4 && mask(p, v, g->tex[i], ext)) { if (wings(g, i, ext, 1)) { p->wide = 1; i += 2; } continue; }
        if (bad || !(l || o) || !((view && l && o && p->n == 4) || (plain && even(g->tex[i])))) continue;
        if (!(plain && even(g->tex[i]))) { if (wings(g, i, ext, 0)) { p->wide = 1; i += 2; } continue; }
        for (int k = 0; k < p->n; k++) if (larger) v[k].x = (s32)((float)(v[k].x > 0 ? w : -w) * (ext + 2) / 128); else if (abs(abs(v[k].x) - w) <= w / 50 + 1) v[k].x = (s32)((float)v[k].x * (ext + 2) / 128);
        p->wide = 1;
    }
}

typedef struct { float r[9], t[3]; } Pose;              /* row vectors: p' = p r + t */
static void to(const Pose *m, const float *p, float *o) { for (int i = 0; i < 3; i++) o[i] = p[0] * m->r[i] + p[1] * m->r[3 + i] + p[2] * m->r[6 + i] + m->t[i]; }
static void turn(const Pose *m, const float *p, float *o) { for (int i = 0; i < 3; i++) o[i] = p[0] * m->r[i] + p[1] * m->r[3 + i] + p[2] * m->r[6 + i]; }
static Pose then(const Pose *a, const Pose *b) {         /* a, then b */
    Pose o;
    for (int i = 0; i < 3; i++) turn(b, a->r + 3 * i, o.r + 3 * i);
    to(b, a->t, o.t);
    return o;
}
static int undo(const Pose *a, Pose *o) {
    const float *m = a->r;
    float c0 = m[4] * m[8] - m[5] * m[7], c1 = m[5] * m[6] - m[3] * m[8], c2 = m[3] * m[7] - m[4] * m[6], det = m[0] * c0 + m[1] * c1 + m[2] * c2;
    float big = 0;
    for (int i = 0; i < 9; i++) big = fmaxf(big, fabsf(m[i]));
    if (fabsf(det) < 1e-3f * big * big * big || big < 1e-3f) return 1;
    det = 1 / det;
    const float r[9] = {c0 * det, (m[2] * m[7] - m[1] * m[8]) * det, (m[1] * m[5] - m[2] * m[4]) * det, c1 * det, (m[0] * m[8] - m[2] * m[6]) * det, (m[2] * m[3] - m[0] * m[5]) * det,
                        c2 * det, (m[1] * m[6] - m[0] * m[7]) * det, (m[0] * m[4] - m[1] * m[3]) * det};
    memcpy(o->r, r, sizeof r);
    float t[3];
    o->t[0] = o->t[1] = o->t[2] = 0;
    turn(o, a->t, t);
    for (int i = 0; i < 3; i++) o->t[i] = -t[i];
    return 0;
}
static float dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static float len(const float *a) { return sqrtf(dot(a, a)); }
static void unit(float *a) { float l = len(a); if (l > 1e-12f) for (int i = 0; i < 3; i++) a[i] /= l; }
static void cross(const float *a, const float *b, float *o) { const float r[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; memcpy(o, r, sizeof r); }

/* A projection may have the camera's place in it, a scale, or a view off the middle. Taken apart: `view` puts things in front of the camera, and P becomes
 * a plain projection of that, whose w is the distance times -P[11]. 1 when it has no point it looks from. */
int scene_camera(const s32 *raw, float *P, float *view) {
    float m[16], C0[3], C1[3], C3[3], C2[3];
    for (int i = 0; i < 16; i++) m[i] = (float)raw[i] / 4096;
    for (int i = 0; i < 3; i++) { C0[i] = m[i * 4]; C1[i] = m[i * 4 + 1]; C2[i] = m[i * 4 + 2]; C3[i] = m[i * 4 + 3]; }
    float s = len(C3);
    if (s < 1e-5f) return 1;
    float kx = dot(C0, C3) / (s * s), ky = dot(C1, C3) / (s * s), al = dot(C2, C3) / (s * s);
    float R0[3], R1[3];
    for (int i = 0; i < 3; i++) { R0[i] = C0[i] - kx * C3[i]; R1[i] = C1[i] - ky * C3[i]; }
    float a = len(R0), b = len(R1);
    if (a < 1e-5f || b < 1e-5f || fabsf(dot(R0, R1)) > .1f * a * b) return 1;
    /* where x, y and w are all nothing */
    float tx = (m[12] - kx * m[15]) / a, ty = (m[13] - ky * m[15]) / b, tw = m[15] / s;
    Pose V;
    for (int i = 0; i < 3; i++) { V.r[i * 3] = R0[i] / a; V.r[i * 3 + 1] = R1[i] / b; V.r[i * 3 + 2] = -C3[i] / s; }
    V.t[0] = tx; V.t[1] = ty; V.t[2] = -tw;
    memcpy(view, &V, sizeof V);
    memset(P, 0, 16 * sizeof *P);
    P[0] = a; P[5] = b; P[8] = -kx * s; P[9] = -ky * s; P[10] = -al * s; P[11] = -s; P[14] = m[14] - al * m[15];
    return 0;
}

/* ---- following the camera ---- */
typedef struct { u32 sig, seen, poly; Pose w; u8 good, used; float age; u32 id; float size; } Thing;       /* w: where it stands in the world; good: how often it stood still there; age: since it came; id: no other has it */
#define THINGS 4096
/* One of these for each view that is followed: two when a game draws its 3D on both screens in turn. */
static struct Seen {
    Thing thing[THINGS];
    u32 nthing, lost;
    float up_age;
    Pose cam;                           /* the world, in front of the camera */
    int have_cam, have_up, closed, slow, cut; /* closed: 1 by its roof, 2 by its walls; slow: the light changes slowly; cut: the picture went to another place at once: its light is there at once, too */
    float walls;
    float up_w[3], sun_w[3], fade, dark, sum[2], body, turn_age, calm;     /* calm: how long the camera has been followed without a break */
    struct { u32 sig, seen; } sky[8];   /* parts that were it */
    int shell, first;
} seen[2], *C = &seen[0];
static u32 now_, k_; static int which_;
static const u8 *young;                 /* of the last picture, by polygon */
const u8 *scene_young(void) { return young; }
u32 hd_moved[8];
static float step_ = 1;                 /* pictures may come at 20 or at 120 a second: what fades does so by time */
void scene_step(float f) { step_ = f < .1f ? .1f : f > 4 ? 4 : f; }

void scene_forget(void) { memset(seen, 0, sizeof seen); keep_forget(0); keep_forget(1); }
static u32 used_[2], ids;
/* So many of the things in a scene go with a state, first those that the last picture had. */
#define THINGS_KEPT 768
void scene_learnt(Learnt *L) {
    if (L->way == LEARNT_FORGET) scene_forget();
    learnt(L, &now_, sizeof now_); learnt(L, &k_, sizeof k_); learnt(L, used_, sizeof used_); learnt(L, &ids, sizeof ids);
    for (int k = 0; k < 2; k++) {
        struct Seen *S = &seen[k]; static const Thing none; u32 n = 0, at = 0;
        const size_t rest = sizeof *S - offsetof(struct Seen, nthing); const u32 many = S->nthing;
        if (L->way == LEARNT_WRITE && many > THINGS_KEPT) S->nthing = THINGS_KEPT;
        learnt(L, &S->nthing, rest);
        if (L->way == LEARNT_WRITE) S->nthing = many;
        for (int old = 0; old < 2 && L->way == LEARNT_WRITE; old++) for (u32 i = 0; i < many && n < THINGS_KEPT; i++) if ((now_ != S->thing[i].seen) == old) { learnt(L, &S->thing[i], sizeof *S->thing); n++; }
        for (; n < THINGS_KEPT; n++) { if (L->way == LEARNT_WRITE) { Thing t = none; learnt(L, &t, sizeof t); } else { Thing t; learnt(L, L->way == LEARNT_COUNT ? &t : &S->thing[n], sizeof t); } }
        if (L->way != LEARNT_READ) continue;
        int ok = S->nthing <= THINGS_KEPT && learnt_ok(&S->up_age, 1, 1e6f) && learnt_ok(S->cam.r, 9, 1e3f) && learnt_ok(S->cam.t, 3, 1e7f) && learnt_ok(&S->walls, 1, 1e3f) && learnt_ok(S->up_w, 6, 2) && learnt_ok(&S->fade, 4, 1e6f) && learnt_ok(&S->body, 3, 1e9f);
        for (at = 0; ok && at < S->nthing; at++) { const Thing *t = &S->thing[at]; ok = learnt_ok(t->w.r, 9, 1e3f) && learnt_ok(t->w.t, 3, 1e7f) && learnt_ok(&t->age, 1, 1e9f) && learnt_ok(&t->size, 1, 1e7f); }
        if (!ok) memset(S, 0, sizeof *S), used_[k] = 0;
    }
    for (int k = 0; k < 2; k++) keep_learnt(L, k);
}
void scene_view(int k) {                /* one for each screen; what one had long ago is of another place */
    C = &seen[k & 1]; which_ = k & 1;
    if (now_ - used_[k & 1] > 40 || !used_[k & 1]) { memset(C, 0, sizeof *C); C->first = 1; keep_forget(k); }
    used_[k & 1] = now_;
}

typedef struct { Pose a; u32 sig, n; float size; s32 thing; u8 still, more; float age; u32 id; } Part;       /* what one matrix placed in this picture */
static Part part[GEO_MTX];
static u32 of_part[GEO_POLYS];

static float differs(const Part *p, const Thing *t, const Pose *c) {     /* how far p is from where t would be, by its distance */
    Pose e = then(&t->w, c);
    float d[3], rot = 0, sc = 0;
    for (int i = 0; i < 3; i++) d[i] = e.t[i] - p->a.t[i];
    for (int i = 0; i < 9; i++) { float q = e.r[i] - p->a.r[i]; rot += q * q; sc += p->a.r[i] * p->a.r[i]; }
    return len(d) / (len(p->a.t) + p->size + 1e-3f) + .5f * sqrtf(rot / (sc + 1e-9f));
}

static void follow(u32 np, u32 idle) {       /* idle: how many frames there was no 3D before this one */
    C->calm += step_;
anew:
    if (!C->have_cam) {
        C->cam = (Pose){{1, 0, 0, 0, 1, 0, 0, 0, 1}, {0, 0, 0}};
        C->have_cam = 1; C->nthing = 0;
    }
    Pose best = C->cam, back;
    float most = 0, all = 0; u32 count = 0, known = 0;
    if (undo(&C->cam, &back)) { C->have_cam = 0; return; }
    for (u32 i = 0; i < C->nthing; i++) C->thing[i].used = 0;
    /* each part's likeliest thing: of those that look like it, the one nearest to where it would stand if the camera had not moved */
    for (u32 i = 0; i < np; i++) {
        Part *p = &part[i];
        p->thing = -1;
        if (!p->n) continue;
        count += p->n;
        Pose w = then(&p->a, &back);
        float near = 1e30f;
        for (u32 k = 0; k < C->nthing; k++) if (C->thing[k].sig == p->sig && !C->thing[k].used) {
            const float d[3] = {C->thing[k].w.t[0] - w.t[0], C->thing[k].w.t[1] - w.t[1], C->thing[k].w.t[2] - w.t[2]};
            float l = dot(d, d);
            if (l < near) { near = l; p->thing = (s32)k; }
        }
        if (p->thing >= 0) { known += p->n; C->thing[p->thing].used = 1; all += (float)(p->n > 300 ? 300 : p->n) * (1 + (float)C->thing[p->thing].good); }
    }
    /* the camera that the most of them agree on: tried from the heaviest */
    static u32 tried[24];
    u32 nt = 0;
    for (; nt < 24; nt++) {
        float w = 0; s32 at = -1;
        for (u32 i = 0; i < np; i++) if (part[i].thing >= 0) {
            float q = (float)(part[i].n > 300 ? 300 : part[i].n) * (1 + (float)C->thing[part[i].thing].good);
            for (u32 k = 0; k < nt; k++) if (tried[k] == i) q = 0;
            if (q > w) { w = q; at = (s32)i; }
        }
        if (at < 0) break;
        tried[nt] = (u32)at;
        Pose inv, c;
        if (undo(&C->thing[part[at].thing].w, &inv)) continue;
        c = then(&inv, &part[at].a);
        float o = fabsf(dot(c.r, c.r) - 1) + fabsf(dot(c.r + 3, c.r + 3) - 1) + fabsf(dot(c.r + 6, c.r + 6) - 1) + fabsf(dot(c.r, c.r + 3)) + fabsf(dot(c.r, c.r + 6)) + fabsf(dot(c.r + 3, c.r + 6));
        if (o > .08f) continue;                 /* not a turn: something that changes its size */
        float sum = 0;
        for (u32 i = 0; i < np; i++) if (part[i].thing >= 0 && differs(&part[i], &C->thing[part[i].thing], &c) < .012f) sum += (float)(part[i].n > 300 ? 300 : part[i].n) * (1 + (float)C->thing[part[i].thing].good);
        if (sum > most) { most = sum; best = c; }
        if (most > all * .5f) break;
    }
    /* After a while without a picture most of what is there has never been seen: a new place, though the player may stand in it as he stood in the last */
    const int other = idle > 8 && known * 2 < count;
    int ok = all > 0 && most > all * .3f && !other;
    if (!ok && C->nthing) hd_moved[7]++;
    if (ok) { C->cam = best; C->lost = 0; } else if (C->nthing && (++C->lost > 3 || other || most <= all * .08f)) { hd_moved[3]++; C->have_cam = 0; C->nthing = 0; C->have_up = 0; C->lost = 0; C->fade = 0; C->dark = -1; C->cut = C->calm > 20; C->calm = 0; idle = 0; goto anew; }
    if (undo(&C->cam, &back)) { C->have_cam = 0; return; }
    /* Now that the camera is known: what stands where it stood is that thing, and only what is left is looked for elsewhere. A tree that comes in is not to take the place of its neighbour */
    if (ok) {
        for (u32 i = 0; i < C->nthing; i++) C->thing[i].used = 0;
        for (int still = 1; still >= 0; still--) for (u32 i = 0; i < np; i++) if (part[i].n && (still || part[i].thing < 0)) {
            const Pose w = then(&part[i].a, &back); float near = 1e30f;
            if (still && part[i].thing >= 0 && !C->thing[part[i].thing].used && differs(&part[i], &C->thing[part[i].thing], &C->cam) < .012f) { C->thing[part[i].thing].used = 1; continue; }
            part[i].thing = -1;
            for (u32 k = 0; k < C->nthing; k++) if (C->thing[k].sig == part[i].sig && !C->thing[k].used) {
                const float d[3] = {C->thing[k].w.t[0] - w.t[0], C->thing[k].w.t[1] - w.t[1], C->thing[k].w.t[2] - w.t[2]}, l = dot(d, d);
                if (l < near && (!still || differs(&part[i], &C->thing[k], &C->cam) < .012f)) { near = l; part[i].thing = (s32)k; }
            }
            if (part[i].thing >= 0) C->thing[part[i].thing].used = 1;
        }
    }
    for (u32 i = 0; i < np; i++) if (part[i].n) {
        Thing *t = part[i].thing >= 0 ? &C->thing[part[i].thing] : 0;
        if (t && ok) {      /* it looks like that one, but nothing goes so far at once: that one was left out, and this one is new. Else it, and its shadow with it, would be gone from there */
            const Pose w = then(&part[i].a, &back); const float d[3] = {t->w.t[0] - w.t[0], t->w.t[1] - w.t[1], t->w.t[2] - w.t[2]}, far = 2 * fmaxf(part[i].size, C->body);
            if (dot(d, d) > far * far) t = 0, part[i].thing = -1;
        }
        part[i].still = part[i].more = 0; part[i].age = 99; part[i].id = t ? t->id : ++ids;
        if (t && ok && differs(&part[i], t, &C->cam) < .012f) { if (t->good < 20) t->good++; t->seen = now_; t->age += step_; part[i].still = 1; part[i].age = t->age; part[i].more = t->poly != part[i].n && t->good >= 12; t->poly = part[i].n; continue; }
        if (ok) {           /* another picture on the same thing, a level of which other pieces are sent, or someone who walks: no newcomer */
            const Pose w = then(&part[i].a, &back);
            const int large = part[i].size > C->body; const float near = large ? fmaxf(part[i].size * .35f, C->body) : C->body; float age = 0;
            int stood = 0;          /* only of what has stood there for a while can some faces be new: a head that turns, and blinks, casts all of its shadow */
            for (u32 k = 0; k < C->nthing; k++) if (now_ - C->thing[k].seen < 3) {
                const Thing *q = &C->thing[k];
                const float d[3] = {q->w.t[0] - w.t[0], q->w.t[1] - w.t[1], q->w.t[2] - w.t[2]};
                if (fabsf(d[0]) > near || fabsf(d[1]) > near || fabsf(d[2]) > near || (large && q->size < part[i].size * .5f)) continue;       /* a tree is no newcomer for the bush beside it */
                if (q->age + step_ > age) age = q->age + step_;
                if ((part[i].still && (stood || q->good < 12)) || differs(&part[i], q, &C->cam) >= .012f) continue;
                part[i].still = 1;
                if (q->good >= 12) stood = q->poly == part[i].n ? -1 : 1;
            }
            part[i].more = stood > 0 || age <= 0;
            part[i].age = age;
        }
        if (!t) {
            if (C->nthing == THINGS || (C->nthing > 600 && !(now_ & 63) && k_ != now_)) {
                k_ = now_;             /* those not seen for longest make room */
                u32 k = 0;
                for (u32 q = 0; q < C->nthing; q++) if (now_ - C->thing[q].seen < (C->thing[q].good ? 900u : 30u)) C->thing[k++] = C->thing[q];
                C->nthing = k < THINGS ? k : 0;
            }
            t = &C->thing[C->nthing++];
        } else if (!ok) continue;
        *t = (Thing){part[i].sig, now_, part[i].n, then(&part[i].a, &back), 0, 1, part[i].age, part[i].id, part[i].size};
    }
}

/* ---- which way is up: what most of the level ground faces, not too far from the camera's own up; and straight along the level's own axes when near one ---- */
static void find_up(const Geo *g, const float (*pos)[3], const u8 *use, const Pose *biggest) {
    static float n[GEO_POLYS][4];
    u32 k = 0;
    for (u32 i = 0; i < g->npoly; i++) if (use[i] == 1) {
        const float *a = pos[g->poly[i].first], *b = a + 3, *c = a + 6;
        float e[3], f[3], x[3];
        for (int j = 0; j < 3; j++) { e[j] = b[j] - a[j]; f[j] = c[j] - a[j]; }
        cross(e, f, x);
        float l = len(x);
        if (l < 1e-9f) continue;
        if (g->poly[i].n == 4) { for (int j = 0; j < 3; j++) e[j] = c[3 + j] - a[j]; float y[3]; cross(f, e, y); l += len(y); }
        float d = len(a) + 1e-3f;
        l = l > d * d ? d * d : l;                      /* no wall right in front of the camera may outvote the rest */
        for (int j = 0; j < 3; j++) n[k][j] = x[j];
        unit(n[k]);
        if (n[k][1] < 0) for (int j = 0; j < 3; j++) n[k][j] = -n[k][j];
        n[k++][3] = l / (d * d);
    }
    if (k < 4) return;
    float best = 0, at[3] = {0, 1, 0};
    u32 step = k / 32 + 1;
    for (u32 q = 0; q < k; q += step) if (n[q][1] > .25f) {
        float s = 0;
        for (u32 i = 0; i < k; i++) if (fabsf(dot(n[i], n[q])) > .985f) s += n[i][3];
        s *= .4f + n[q][1];
        if (s > best) { best = s; memcpy(at, n[q], sizeof at); }
    }
    if (best <= 0) return;
    if (biggest) for (int a = 0; a < 3; a++) {
        float x[3] = {biggest->r[a * 3], biggest->r[a * 3 + 1], biggest->r[a * 3 + 2]};
        unit(x);
        float d = dot(x, at);
        if (fabsf(d) > .97f) { for (int j = 0; j < 3; j++) at[j] = d > 0 ? x[j] : -x[j]; break; }
    }
    Pose back;
    float w[3];
    if (undo(&C->cam, &back)) return;
    turn(&back, at, w); unit(w);
    if (C->have_up && (dot(w, C->up_w) > .9f || (C->up_age += step_ * 4) < 30)) { if (dot(w, C->up_w) > .9f) C->up_age = 0; return; }
    C->up_age = 0;
    if (C->have_up) {                   /* the sun stays, unless it would now stand too low or too high */
        float h = dot(C->sun_w, w);
        hd_moved[2]++;
        if (h < .35f || h > .97f) { C->fade = 0; C->cut = 0; }
    }
    memcpy(C->up_w, w, sizeof C->up_w);
    C->have_up = 1;
}

/* ---- is there a roof? rays from what is on the picture, spread over it: to the sun, and up. A few in each picture, all at once in a new place. ---- */
#define ROW 8                           /* so many triangles are tried at once */
static float tri3[9][GEO_POLYS * 2 + ROW]; static u32 ntri3;      /* a corner, and the ways from it to the other two */
static void solid(const Geo *g, const float (*pos)[3], const u8 *use) {
    ntri3 = 0;
    for (u32 i = 0; i < g->npoly; i++) if (use[i] == 1) for (u32 t = 0; t + 2 < g->poly[i].n && ntri3 < GEO_POLYS * 2; t++) {
        const float *a = pos[g->poly[i].first], *b = pos[g->poly[i].first + t + 1], *c = pos[g->poly[i].first + t + 2];
        for (int k = 0; k < 3; k++) { tri3[k][ntri3] = a[k]; tri3[3 + k][ntri3] = b[k] - a[k]; tri3[6 + k][ntri3] = c[k] - a[k]; }
        ntri3++;
    }
    for (int k = 0; k < 9; k++) memset(tri3[k] + ntri3, 0, ROW * sizeof **tri3);        /* what fills the last row is hit by nothing */
}
static float hit(const float *p, const float *d, float least, int any, u32 *which) {      /* how far along d, or -1 */
    float best = 1e30f;
    const float d0 = d[0], d1 = d[1], d2 = d[2], p0 = p[0], p1 = p[1], p2 = p[2];
    for (u32 i = 0; i < ntri3; i += ROW) {
        float at[ROW]; int some = 0;
        const float *a0 = tri3[0] + i, *a1 = tri3[1] + i, *a2 = tri3[2] + i, *e0 = tri3[3] + i, *e1 = tri3[4] + i, *e2 = tri3[5] + i, *f0 = tri3[6] + i, *f1 = tri3[7] + i, *f2 = tri3[8] + i;
        for (int j = 0; j < ROW; j++) {
            const float h0 = d1 * f2[j] - d2 * f1[j], h1 = d2 * f0[j] - d0 * f2[j], h2 = d0 * f1[j] - d1 * f0[j];
            const float e = e0[j] * h0 + e1[j] * h1 + e2[j] * h2, k = 1 / e;
            const float s0 = p0 - a0[j], s1 = p1 - a1[j], s2 = p2 - a2[j], u = (s0 * h0 + s1 * h1 + s2 * h2) * k;
            const float q0 = s1 * e2[j] - s2 * e1[j], q1 = s2 * e0[j] - s0 * e2[j], q2 = s0 * e1[j] - s1 * e0[j], v = (d0 * q0 + d1 * q1 + d2 * q2) * k;
            const float l = (f0[j] * q0 + f1[j] * q1 + f2[j] * q2) * k;
            const int hits = (fabsf(e) >= 1e-9f) & (u >= 0) & (u <= 1) & (v >= 0) & (u + v <= 1) & (l > least);
            at[j] = hits ? l : 1e30f; some |= hits;
        }
        if (some) for (u32 j = 0; j < ROW; j++) if (at[j] < best) { best = at[j]; if (which) *which = i + j; if (any) return best; }
    }
    return best < 1e29f ? best : -1;
}
static float bare_;             /* the share of the picture that nothing was seen in, by the last call */
/* adds up in sum[0] what is covered, of sum[1] rays; wide, high: the picture's edges at distance 1 */
static void covered(const float *sun, const float *up, float wide, float high, u32 many, float *sum) {
    static u32 turn_;
    float side[3], back[3];
    cross(up, sun, side); if (len(side) < 1e-3f) return;
    unit(side); cross(side, up, back); bare_ = 0;
    for (u32 n = 0; n < many; n++) {
        turn_++;
        float x = (float)(turn_ * 40503u & 65535) / 32768 - 1, y = (float)(turn_ * 25717u & 65535) / 32768 - 1;       /* evenly spread, however many there are */
        const float o[3] = {0, 0, 0}, d[3] = {x * wide * .95f, y * high * .95f, -1};
        u32 w = 0;
        float l = hit(o, d, 1e-4f, 0, &w);
        if (l <= 0) { bare_ += 1.f / (float)many; continue; }           /* only the sky is there */
        float p[3], nrm[3], eps = l * .004f;
        { const float e[3] = {tri3[3][w], tri3[4][w], tri3[5][w]}, f[3] = {tri3[6][w], tri3[7][w], tri3[8][w]}; cross(e, f, nrm); unit(nrm); }
        if (dot(nrm, d) > 0) for (int i = 0; i < 3; i++) nrm[i] = -nrm[i];
        for (int i = 0; i < 3; i++) p[i] = d[i] * l + nrm[i] * eps;
        if (dot(nrm, sun) > .1f) { sum[1]++; sum[0] += hit(p, sun, eps, 1, 0) > 0; }
        float c = turn_ % 5 ? .7f : 0, a = (float)(turn_ % 4), s0 = a == 0 ? 1 : a == 1 ? -1 : 0, s1 = a == 2 ? 1 : a == 3 ? -1 : 0, v[3];
        for (int i = 0; i < 3; i++) v[i] = up[i] + c * (s0 * side[i] + s1 * back[i]);
        if (dot(nrm, v) < .05f) continue;
        sum[1]++; sum[0] += hit(p, v, eps, 1, 0) > 0;
    }
}

/* ---- is it a room? a plan of the place, seen from above: the ground, and what stands up. A room's floor ends at walls, with nothing behind them, though
 * one or two are often left out so that one can look in; outside, the ground goes on behind what stands on it, or ends without a wall. The share of the
 * directions in which the floor ends at a wall. ---- */
#define PLAN 48
/* painted black by the game: the dark around a room that is cut open, or a lid on its walls, and no ground */
static int black(const Geo *g, const GeoPoly *p) {
    if (p->attr >> 4 & 3) return 0;
    for (u32 v = p->first; v < p->first + (u32)p->n; v++) if (g->vtx[v].r + g->vtx[v].g + g->vtx[v].b > 9) return 0;
    return 1;
}
static float walled(const Geo *g, const float (*pos)[3], const u8 *use, const float *up) {
    static float low[PLAN][PLAN], floor_[PLAN][PLAN], wall[PLAN][PLAN];
    float r[3], u[3], lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
    /* the floor that is looked at, by what is seen of it; what lies far below is no floor of this place, but the sea around it, or a plate under it */
    float at_ = 0, most = 0, deep;
    {
        static struct { float h, w; } fl[512]; u32 n = 0;
        for (u32 i = 0; i < g->npoly && n < 512; i++) if (use[i] == 1 && !g->poly[i].hidden && !black(g, &g->poly[i])) {
            const float *a = pos[g->poly[i].first], *b = a + 3, *c = a + 6;
            float e[3], f[3], x[3], m[3];
            for (int j = 0; j < 3; j++) { e[j] = b[j] - a[j]; f[j] = c[j] - a[j]; m[j] = (a[j] + b[j] + c[j]) / 3; }
            cross(e, f, x);
            float l = len(x), d = len(m) + 1e-3f;
            if (l < 1e-9f || fabsf(dot(x, up)) < .75f * l || m[2] > 0 || fabsf(m[0]) > -m[2] || fabsf(m[1]) > -m[2]) continue;
            fl[n].h = dot(m, up); fl[n++].w = fminf(l / (d * d), .5f);
        }
        for (u32 i = 0; i < n; i++) { float w = 0; for (u32 k = 0; k < n; k++) if (fabsf(fl[k].h - fl[i].h) < C->body * .5f) w += fl[k].w; if (w > most) { most = w; at_ = fl[i].h; } }
        deep = most > 0 ? at_ - C->body * 2 : -1e30f;
    }
    const float ahead[3] = {0, 0, -1};
    float d = dot(ahead, up);
    for (int i = 0; i < 3; i++) u[i] = ahead[i] - d * up[i];
    if (len(u) < .05f) { u[0] = 0; u[1] = 1; u[2] = 0; d = dot(u, up); for (int i = 0; i < 3; i++) u[i] -= d * up[i]; }
    unit(u); cross(u, up, r);
    for (u32 i = 0; i < g->npoly; i++) if (use[i] == 1 && !black(g, &g->poly[i]) && !(g->poly[i].n > 2 && dot(pos[g->poly[i].first], up) < deep && dot(pos[g->poly[i].first + 1], up) < deep && dot(pos[g->poly[i].first + 2], up) < deep)) for (u32 v = 0; v < g->poly[i].n; v++) {
        const float *q = pos[g->poly[i].first + v]; const float p[2] = {dot(q, r), dot(q, u)};
        for (int a = 0; a < 2; a++) { lo[a] = fminf(lo[a], p[a]); hi[a] = fmaxf(hi[a], p[a]); }
    }
    if (hi[0] <= lo[0] || hi[1] <= lo[1]) return 0;
    const float cell = fmaxf(hi[0] - lo[0], hi[1] - lo[1]) / (PLAN - 3), ox = (lo[0] + hi[0]) / 2 / cell - PLAN / 2.f, oy = (lo[1] + hi[1]) / 2 / cell - PLAN / 2.f;
    for (int y = 0; y < PLAN; y++) for (int x = 0; x < PLAN; x++) { floor_[y][x] = wall[y][x] = -1e30f; low[y][x] = 1e30f; }
    for (u32 i = 0; i < g->npoly; i++) if (use[i] == 1 && !black(g, &g->poly[i])) {
        const GeoPoly *p = &g->poly[i];
        const float *a = pos[p->first], *b = a + 3, *c = a + 6;
        float e[3], f[3], n[3];
        for (int j = 0; j < 3; j++) { e[j] = b[j] - a[j]; f[j] = c[j] - a[j]; }
        cross(e, f, n);
        if (len(n) < 1e-9f) continue;
        unit(n);
        float q[10][3], steep = fabsf(dot(n, up)), t = -1e30f, m = 1e30f;
        for (u32 v = 0; v < p->n; v++) { const float *w = pos[p->first + v]; q[v][0] = dot(w, r) / cell - ox; q[v][1] = dot(w, u) / cell - oy; q[v][2] = dot(w, up); t = fmaxf(t, q[v][2]); m = fminf(m, q[v][2]); }
        if (steep > .75f && t < deep) continue;
        if (steep > .75f) {             /* ground: the cells whose middle it covers */
            float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
            for (u32 v = 0; v < p->n; v++) { x0 = fminf(x0, q[v][0]); x1 = fmaxf(x1, q[v][0]); y0 = fminf(y0, q[v][1]); y1 = fmaxf(y1, q[v][1]); }
            for (int y = (int)fmaxf(y0, 0); y <= (int)fminf(y1, PLAN - 1); y++) for (int x = (int)fmaxf(x0, 0); x <= (int)fminf(x1, PLAN - 1); x++) {
                int s = 0, w = 1;
                for (u32 v = 0, z = p->n - 1u; v < p->n && w; z = v++) { float k = (q[v][0] - q[z][0]) * ((float)y + .5f - q[z][1]) - (q[v][1] - q[z][1]) * ((float)x + .5f - q[z][0]); if (k > .3f) { if (s < 0) w = 0; s = 1; } else if (k < -.3f) { if (s > 0) w = 0; s = -1; } }
                if (w) { floor_[y][x] = fmaxf(floor_[y][x], (t + m) / 2); low[y][x] = fminf(low[y][x], (t + m) / 2); }
            }
        } else if (steep < .35f) for (u32 v = 0, z = p->n - 1u; v < p->n; z = v++) {      /* what stands: along its edges */
            int steps = (int)(2 * fmaxf(fabsf(q[v][0] - q[z][0]), fabsf(q[v][1] - q[z][1]))) + 1;
            for (int k = 0; k <= steps; k++) {
                float l = (float)k / (float)steps; int x = (int)(q[z][0] + l * (q[v][0] - q[z][0])), y = (int)(q[z][1] + l * (q[v][1] - q[z][1]));
                if (x >= 0 && y >= 0 && x < PLAN && y < PLAN && t > wall[y][x]) wall[y][x] = t;
            }
        }
    }
    /* from the middle of the floor that is seen */
    float cx = 0, cy = 0, all = 0;
    for (int y = 0; y < PLAN; y++) for (int x = 0; x < PLAN; x++) if (low[y][x] < 1e29f) {
        float X = ((float)x + .5f + ox) * cell, Y = ((float)y + .5f + oy) * cell, e[3];
        for (int i = 0; i < 3; i++) e[i] = r[i] * X + u[i] * Y + up[i] * low[y][x];
        if (e[2] > 0 || fabsf(e[0]) > -e[2] || fabsf(e[1]) > -e[2] * .8f) continue;
        cx += (float)x; cy += (float)y; all++;
    }
    if (all < 8) return 0;
    cx = cx / all + .5f; cy = cy / all + .5f;
    int ends = 0, any = 0;
    for (int k = 0; k < 32; k++) {
        float dx = cosf((float)k * .19634954f), dy = sinf((float)k * .19634954f), at = -1e30f, last = 0;
        for (float l = 0; l < PLAN * 1.5f; l += .5f) { int x = (int)(cx + dx * l), y = (int)(cy + dy * l); if (cx + dx * l < 0 || cy + dy * l < 0 || x >= PLAN || y >= PLAN) break; if (low[y][x] < 1e29f) { last = l; at = low[y][x]; } }
        if (at < -1e29f) continue;
        any++;
        float top = -1e30f;
        for (float l = last - 2; l <= last + 2.5f; l += .5f) { int x = (int)(cx + dx * l), y = (int)(cy + dy * l); if (x >= 0 && y >= 0 && x < PLAN && y < PLAN) top = fmaxf(top, wall[y][x]); }
        ends += top > at + last * cell * .12f;
    }
    return any ? (float)ends / 32 : 0;
}

/* use: by polygon, 1 what is solid in this view; becomes 2 for the sky, 3 for small things */
void scene_read(const Geo *g, const float (*pos)[3], const float *views, u8 *use, const HdSettings *set, Mesh *m) {
    static u16 slot[GEO_MTX][4];
    u32 np = 0;
    now_++;
    m->fade = 0; young = 0;
    /* parts: what one matrix, under one projection, placed */
    memset(slot, 0xFF, g->nmtx * sizeof *slot);
    for (u32 i = 0; i < g->npoly; i++) {
        const GeoPoly *p = &g->poly[i];
        of_part[i] = ~0u;
        if (!use[i]) continue;
        u32 pr = p->proj < 4 ? p->proj : 3;
        if (slot[p->mtx][pr] == 0xFFFF) {
            if (np == GEO_MTX) continue;
            Part *q = &part[np];
            Pose M, V;
            const s32 *a = g->mtx[p->mtx];
            for (int r = 0; r < 3; r++) { for (int c = 0; c < 3; c++) M.r[r * 3 + c] = (float)a[r * 4 + c] / 4096; M.t[r] = (float)a[12 + r] / 4096; }
            memcpy(&V, views + 12 * p->proj, sizeof V);
            *q = (Part){then(&M, &V), 1469598103u, 0, 0, -1, 0, 0, 99, 0};
            slot[p->mtx][pr] = (u16)np++;
        }
        Part *q = &part[slot[p->mtx][pr]];
        of_part[i] = slot[p->mtx][pr];
        if (q->n < 24) {        /* what it looks like, without what changes: colours do, by light */
            const GeoVtx *v = &g->vtx[p->first];
            q->sig = (q->sig ^ (p->tex + p->n)) * 16777619u; q->sig = (q->sig ^ p->pltt) * 16777619u;
            q->sig = (q->sig ^ ((u32)v[1].s + (u32)v[2].t * 65537u)) * 16777619u;
        }
        q->n++;
        for (u32 v = p->first; v < p->first + (u32)p->n; v += 2) { const float d[3] = {pos[v][0] - q->a.t[0], pos[v][1] - q->a.t[1], pos[v][2] - q->a.t[2]}; float l = dot(d, d); if (l > q->size) q->size = l; }
    }
    for (u32 i = 0; i < np; i++) part[i].size = sqrtf(part[i].size);
    if (!np) { C->fade = C->fade > .1f * step_ ? C->fade - .1f * step_ : 0; return; }
    static u32 last[2]; const u32 idle = last[which_] ? m->frame - last[which_] : 0; last[which_] = m->frame;
    follow(np, idle);
    /* The sky: something all round the camera with nothing of it near. As a part of its own, or, where the whole level is one part, as a shell of
     * faces with a wide gap before it. What was the sky a moment ago needs less to stay it. */
    static struct { float near, far; u16 round; u8 lit; } ring[GEO_MTX];
    static float close_[GEO_POLYS];                 /* how near each polygon comes, by its corners */
    static u16 arc[GEO_POLYS];                      /* the directions it covers */
    float far = 0;
    for (u32 i = 0; i < np; i++) { ring[i].near = 1e30f; ring[i].far = 0; ring[i].round = 0; ring[i].lit = 0; }
    for (u32 i = 0; i < g->npoly; i++) if (of_part[i] != ~0u) {
        const GeoPoly *p = &g->poly[i];
        u32 k = of_part[i];
        int first = 0, lo = 0, hi = 0;
        close_[i] = 1e30f; arc[i] = 0;
        for (u32 v = 0; v < p->n; v++) {
            const float *q = pos[p->first + v];
            float l = len(q);
            if (l < close_[i]) close_[i] = l;
            if (l > ring[k].far) ring[k].far = l;
            if (l > far) far = l;
            const GeoVtx *c = &g->vtx[p->first + v]; ring[k].lit |= g->tex[i] || c->r > 11 || c->g > 11 || c->b > 11;
            int a = (int)floorf(atan2f(q[0], -q[2]) * 8 / 3.14159265f + 8) & 15;
            if (!v) first = a; else { int d = ((a - first + 8) & 15) - 8; if (d < lo) lo = d; if (d > hi) hi = d; }
        }
        for (int d = lo; d <= hi; d++) arc[i] |= (u16)(1u << ((first + d) & 15));
        if (close_[i] < ring[k].near) ring[k].near = close_[i];
        ring[k].round |= arc[i];
    }
    float land = 0, sky_near = 1e30f, reach = 0; int black = 0;          /* black: the sky is nothing but the dark round a room */
    static u8 dome[GEO_MTX];
    for (u32 i = 0; i < np; i++) {
        float ease = 1;
        for (u32 k = 0; k < 8; k++) if (C->sky[k].sig == part[i].sig && now_ - C->sky[k].seen < 60) ease = .5f;
        dome[i] = __builtin_popcount(ring[i].round) >= (ease < 1 ? 11 : 13) && ((ring[i].near > ring[i].far * .15f * ease && ring[i].near > far * .13f * ease && ring[i].far > far * .5f) ||
                                                              (ring[i].near > ring[i].far * .04f * ease && len(part[i].a.t) < ring[i].far * 1e-3f));        /* a dome, or one that goes with the camera */
        if (!dome[i] && ring[i].far > reach) reach = ring[i].far;
        if (dome[i] && ease < 1) dome[i] = 2;
    }
    for (u32 i = 0; i < np; i++) {
        /* the walls of a room are as far off as its floor goes: a sky is further */
        int sky = dome[i] && ring[i].far > reach * (dome[i] == 2 ? 1.1f : 1.3f);
        if (sky) {
            u32 at = 0;
            for (u32 k = 0; k < 8; k++) { if (C->sky[k].sig == part[i].sig) { at = k; break; } if (C->sky[k].seen < C->sky[at].seen) at = k; }
            C->sky[at].sig = part[i].sig; C->sky[at].seen = now_;
            part[i].thing = -2;
            if (ring[i].near < sky_near) { sky_near = ring[i].near; black = !ring[i].lit; }
        } else if (ring[i].far > land) land = ring[i].far;
    }
    if (sky_near > 1e29f && far > 0) {
        float in = 0, out = 1e30f, cut = far * .35f, most = C->shell ? .85f : .6f;
        u32 round = 0;
        for (u32 i = 0; i < g->npoly; i++) if (of_part[i] != ~0u) {
            if (close_[i] > cut) { round |= arc[i]; if (close_[i] < out) out = close_[i]; }
            else { const GeoPoly *p = &g->poly[i]; for (u32 v = 0; v < p->n; v++) { float l = len(pos[p->first + v]); if (l > in) in = l; } }
        }
        C->shell = in > 0 && in < out * most && __builtin_popcount(round) >= 13;
        if (C->shell) { land = in; sky_near = out; }
    } else C->shell = 0;
    /* the shadow map is too coarse for a small body's shadow on itself, which would change with every breath */
    if (land * .03f > C->body * 1.3f || land * .03f < C->body * .7f) hd_moved[5]++, C->body = land * .03f;
    m->body = C->body;
    for (u32 i = 0; i < g->npoly; i++) if (of_part[i] != ~0u) { const Part *q = &part[of_part[i]]; if (q->thing == -2 || (C->shell && close_[i] >= sky_near)) use[i] = 2; else if (q->size < C->body * .5f) use[i] = 3; }
    m->sky = sky_near < 1e29f ? sky_near : 0;
    /* the largest thing standing still knows the level's axes */
    const Part *big = 0;
    for (u32 i = 0; i < np; i++) if (part[i].thing >= 0 && (!big || part[i].n > big->n)) big = &part[i];
    if (C->have_cam && (!C->have_up || !(now_ & 3))) find_up(g, pos, use, big ? &big->a : 0);         /* these two change slowly */
    if (C->have_cam && C->have_up) {
        if (C->fade <= 0 && !C->lost) {               /* a new place: the sun over the viewer's shoulder, as the profile has it, at its height over this ground */
            float up[3], s[3], flat[3], h, y = set->sun[1] / len(set->sun);
            turn(&C->cam, C->up_w, up); unit(up);
            const float side[3] = {set->sun[0], 0, set->sun[2]};
            h = dot(side, up);
            for (int i = 0; i < 3; i++) flat[i] = side[i] - h * up[i];
            unit(flat);
            float c = sqrtf(1 - y * y);
            for (int i = 0; i < 3; i++) s[i] = flat[i] * c + up[i] * y;
            Pose back;
            if (!undo(&C->cam, &back)) { turn(&back, s, C->sun_w); unit(C->sun_w); hd_moved[6]++; }
        }
        turn(&C->cam, C->sun_w, m->sun); unit(m->sun);
        turn(&C->cam, C->up_w, m->up); unit(m->up);
        memcpy(m->home, C->cam.t, sizeof m->home);
        int fresh = C->dark <= 0, had = C->closed;
        if (fresh) C->sum[0] = C->sum[1] = 0;
        solid(g, pos, use);
        C->sum[0] *= .9f; C->sum[1] *= .9f;
        covered(m->sun, m->up, m->wide_, m->high_, fresh ? 96 : 6, C->sum);
        C->dark = C->sum[1] > 0 ? C->sum[0] / C->sum[1] + 1e-6f : fresh ? 1e-6f : C->dark;
        if (fresh || !(now_ & 7)) C->walls = walled(g, pos, use, m->up);
        m->closed = C->dark; m->walls = C->walls;
        /* A new place is a room or is not. Within it that hardly changes, though what the camera sees of it does: the sun is not to go out behind
         * a hill or a row of trees. Under a sky it takes a real roof; without one, walls all round are enough. A black
         * one is no sky: it is what a cave, or a room without a ceiling, has round it.
         * And where the ground fills the picture to all its edges, buildings must look much like walls: a town square is no room,
         * least of all seen from above, where no horizon could show. */
        const int sky = m->sky > 0 && !black, roof = C->dark > (fresh ? .75f : .9f), room = !sky && (black || C->walls + C->dark > (!fresh ? .85f : bare_ > .05f ? .65f : m->up[2] > m->up[1] * m->high_ ? .8f : .74f)), out = C->dark < .5f && !black && (sky || C->walls + C->dark < .4f);
        /* A roof that comes or goes is a doorway. Walls are less sure, as a painted backdrop can pass for some, or for a sky, as the camera swings: they
         * decide at the start, and later only after a long while, and then the light changes slowly. */
        if (fresh) { C->closed = roof ? 1 : room ? 2 : 0; C->turn_age = 0; C->slow = 0; }
        else if (C->closed ? out : roof || room) {
            const int sure = C->closed == 1 || roof || black;
            if ((C->turn_age += step_) > (sure ? 45 : C->calm < 30 ? 10 : 400)) { C->slow = !sure && C->calm >= 30; C->closed = C->closed ? 0 : roof ? 1 : 2; C->turn_age = 0; }
        } else C->turn_age = 0;
        if (C->closed == 2 && roof) C->closed = 1;
        hd_moved[4] += !had != !C->closed;
        float want = C->closed ? 0 : 1;
        if (C->fade <= 0) C->fade = C->cut || C->first ? want : 0;
        C->cut = 0; C->first = 0;
        const float by = (C->slow ? .008f : .07f) * step_;
        C->fade = want > C->fade ? fminf(C->fade + by, want) : fmaxf(C->fade - by, want);
        C->fade = C->fade < 1e-3f ? 1e-3f : C->fade > 1 ? 1 : C->fade;
        if (want == 0 && C->fade <= by) C->fade = 1e-3f;
    } else C->fade = 0;
    m->fade = C->fade <= 2e-3f ? 0 : C->fade;
    Pose back;
    if (m->fade > 0 && set->shadows && !undo(&C->cam, &back)) {
        static u8 how[GEO_POLYS]; static u32 id[GEO_POLYS]; static float age[GEO_POLYS], size[GEO_POLYS];
        for (u32 i = 0; i < g->npoly; i++) {
            const Part *q = of_part[i] != ~0u ? &part[of_part[i]] : 0;
            how[i] = q && use[i] != 2 ? q->still ? 2 + q->more : 1 : 0; age[i] = q ? q->age : 0; size[i] = q ? q->size : 0; id[i] = q && !q->more ? q->id : 0;
        }
        young = keep_read(g, pos, how, id, age, size, (const float *)&C->cam, (const float *)&back, C->calm < 8, step_, which_, m);
    } else keep_forget(which_);
}
