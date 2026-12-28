/* The remastered picture's 3D scene for the graphics chip: polygons back from clip space to the space in front of the camera (which
 * lighting and shadows need), normals for them, and curves in place of the flat faces of round models.
 *
 * Curves: a face becomes a curved patch (PN triangles, Vlachos et al. 2001) that bends along the normals of its corners. An edge bends only
 * when exactly two faces meet there at less than the crease angle, and both sides then use the same normals and so the same curve; any
 * other edge stays straight. So no gap opens between two faces, corners of the model stay where they were, and a box stays a box. */
#include <math.h>
#include "hd_int.h"
#include "learnt.h"

#define MAX_TRI (GEO_POLYS * 2)
#define MAX_OUT 200000u

typedef struct { float x, y, z; } V3;
static inline V3 sub3(V3 a, V3 b) { return (V3){a.x - b.x, a.y - b.y, a.z - b.z}; }
static inline V3 add3(V3 a, V3 b) { return (V3){a.x + b.x, a.y + b.y, a.z + b.z}; }
static inline V3 mul3(V3 a, float k) { return (V3){a.x * k, a.y * k, a.z * k}; }
static inline float dot3(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 cross3(V3 a, V3 b) { return (V3){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static inline V3 unit3(V3 a) { float l = sqrtf(dot3(a, a)); return l > 1e-12f ? mul3(a, 1 / l) : (V3){0, 0, 1}; }

static int invert(const float *m, float *out) {         /* Gauss-Jordan, 4x4 */
    double a[4][8];
    for (int r = 0; r < 4; r++) for (int c = 0; c < 8; c++) a[r][c] = c < 4 ? m[r * 4 + c] : c - 4 == r;
    for (int i = 0; i < 4; i++) {
        int p = i;
        for (int r = i + 1; r < 4; r++) if (fabs(a[r][i]) > fabs(a[p][i])) p = r;
        if (fabs(a[p][i]) < 1e-9) return 1;
        for (int c = 0; c < 8; c++) { double t = a[i][c]; a[i][c] = a[p][c]; a[p][c] = t; }
        double d = 1 / a[i][i];
        for (int c = 0; c < 8; c++) a[i][c] *= d;
        for (int r = 0; r < 4; r++) if (r != i) { double f = a[r][i]; for (int c = 0; c < 8; c++) a[r][c] -= f * a[i][c]; }
    }
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) out[r * 4 + c] = (float)a[r][c + 4];
    return 0;
}

typedef struct { u32 v[3], at[3]; V3 n; u32 poly; s32 dup; u8 soft; } Tri;     /* v: vertex, at: welded place; soft: bit i: the edge from corner i to the next bends */
typedef struct { u32 a, b, tri[2]; u8 side[2], n, bad; } Edge;

static V3 pos[GEO_VERTS];
static u32 weld[GEO_VERTS], weld_tab[65536];
static Tri tri[MAX_TRI];
static Edge edge[MAX_TRI * 3];
static u32 edge_tab[65536], edge_next[MAX_TRI * 3], tri_tab[32768], tri_next[MAX_TRI];
static u32 root_[MAX_TRI * 3];
static V3 corner_n[MAX_TRI * 3];
static u32 first_tri[GEO_POLYS + 1];
static MeshVtx out[MAX_OUT];
static float unrolled[MAX_OUT][3];
static u8 lim_now[4];               /* of the polygon in work */
static float back_now[2];           /* and how far its texture is moved, in sixteenths of a texel (backwards) */
static MeshRun runs[GEO_POLYS + 1];
static u32 idx[MAX_OUT];           /* the triangles, by corner: a curved face shares its own */
static u32 nout, nidx;

static u32 find_root(u32 i) { while (root_[i] != i) i = root_[i] = root_[root_[i]]; return i; }
static u32 h32(u32 a, u32 b, u32 c, u32 d) { u32 h = a * 0x9E3779B1u; h = (h ^ h >> 15 ^ b) * 0x85EBCA77u; h = (h ^ h >> 13 ^ c) * 0xC2B2AE3Du; h = (h ^ h >> 16 ^ d) * 0x27D4EB2Fu; return h ^ h >> 15; }

static u8 ground[GEO_POLYS];            /* polygons with a joint: 1 */

static inline void pack_n(MeshVtx *o, V3 n) { o->n[0] = (s16)(n.x * 32767); o->n[1] = (s16)(n.y * 32767); o->n[2] = (s16)(n.z * 32767); o->n[3] = 0; }
/* The DS looks a pixel's texel up at its upper left corner. An upright rectangle over which the texture runs backwards, as a mirrored figure's, thus shows
 * texel 255 where 255 to 254 would be: games count on it, and give such pieces coordinates that are a texel less. By how much: what a pixel's step takes
 * away. 0 when it is no such rectangle, as the faces of a model. */
static int backwards(const Geo *g, const GeoPoly *p, float by[2]) {
    const GeoVtx *v = &g->vtx[p->first]; const u32 vp = p->viewport;
    const float half[2] = {(float)((vp >> 16 & 255) + 1 - (vp & 255)) / 2, -(float)((vp >> 24) + 1 - (vp >> 8 & 255)) / 2};
    float at[4][2];
    if (p->n != 4) return 0;
    for (int i = 0; i < 4; i++) { if (v[i].w <= 0) return 0; at[i][0] = (float)v[i].x / (float)v[i].w * half[0]; at[i][1] = (float)v[i].y / (float)v[i].w * half[1]; }
    const int a = fabsf(at[1][1] - at[0][1]) < .01f ? 0 : 1, b = !a;         /* the first side lies along this axis, the second along the other */
    if (fabsf(at[1][b] - at[0][b]) > .01f || fabsf(at[2][a] - at[1][a]) > .01f || fabsf(at[3][b] - at[2][b]) > .01f || fabsf(at[0][a] - at[3][a]) > .01f) return 0;
    const float one = at[1][a] - at[0][a], two = at[2][b] - at[1][b];
    if (fabsf(one) < .5f || fabsf(two) < .5f || v[0].s + v[2].s != v[1].s + v[3].s || v[0].t + v[2].t != v[1].t + v[3].t) return 0;
    by[0] = fmaxf(0, -(float)(v[1].s - v[0].s) / one) + fmaxf(0, -(float)(v[2].s - v[1].s) / two);
    by[1] = fmaxf(0, -(float)(v[1].t - v[0].t) / one) + fmaxf(0, -(float)(v[2].t - v[1].t) / two);
    return 1;
}
static u8 colour_[64];                   /* 6 bits as 8 */
static void emit(const Geo *g, V3 p, V3 n, u32 v, float iw, float ih) {
    if (nout >= MAX_OUT || nidx >= MAX_OUT) return;
    MeshVtx *o = &out[nout];
    const GeoVtx *q = &g->vtx[v];
    idx[nidx++] = nout++;
    o->p[0] = p.x; o->p[1] = p.y; o->p[2] = p.z; pack_n(o, n);
    o->uv[0] = ((float)q->s + back_now[0]) * iw / 16; o->uv[1] = ((float)q->t + back_now[1]) * ih / 16;
    o->c[0] = colour_[q->r & 63]; o->c[1] = colour_[q->g & 63]; o->c[2] = colour_[q->b & 63]; o->c[3] = 255;
    memcpy(o->lim, lim_now, 4);
}

/* A curved patch's points lie at the same shares of its corners in every patch: what those give, worked out once. The loops over the points have a
 * fixed length, so that the compiler can do four at once. */
#define PTS 12                          /* 10 at most, and up to a multiple of four */
typedef struct { int n, ni; u8 idx[27]; float w[3][PTS], by[10][PTS]; } Grid;        /* w: of corners 0, 1, 2; by: of the corners, the edges' points in order, and the middle */
static Grid grids[2];                   /* level 2 and 3 */
static void make_grids(void) {
    for (int c = 0; c < 64; c++) colour_[c] = (u8)((float)c * (255.0f / 63) + .5f);
    for (int level = 2; level <= 3; level++) {
        Grid *G = &grids[level - 2];
        int at[5][5], k = 0, m = 0;
        for (int i = 0; i <= level; i++) for (int j = 0; i + j <= level; j++, k++) {
            float u = (float)i / (float)level, v = (float)j / (float)level, w = 1 - u - v;
            if (i + j == level) w = 0;
            const float by[10] = {w * w * w, u * u * u, v * v * v, 3 * w * w * u, 3 * w * u * u, 3 * u * u * v, 3 * u * v * v, 3 * v * v * w, 3 * v * w * w, 6 * u * v * w};
            for (int c = 0; c < 10; c++) G->by[c][k] = by[c];
            G->w[0][k] = w; G->w[1][k] = u; G->w[2][k] = v;
            at[i][j] = k;
        }
        for (int i = 0; i < level; i++) for (int j = 0; i + j < level; j++) {
            G->idx[m++] = (u8)at[i][j]; G->idx[m++] = (u8)at[i + 1][j]; G->idx[m++] = (u8)at[i][j + 1];
            if (i + j + 1 < level) { G->idx[m++] = (u8)at[i + 1][j]; G->idx[m++] = (u8)at[i + 1][j + 1]; G->idx[m++] = (u8)at[i][j + 1]; }
        }
        G->n = k; G->ni = m;
    }
}

static V3 edge_point(V3 a, V3 b, V3 na) {       /* a third of the way from a to b, pulled into the plane at a */
    V3 d = sub3(b, a);
    float off = dot3(d, na), most = .3f * sqrtf(dot3(d, d));
    off = off > 0 ? 0 : off < -most ? -most : off;       /* outwards only: bent inwards, the foot of a tree would sink into the ground */
    return mul3(sub3(add3(mul3(a, 2), b), mul3(na, off)), 1 / 3.0f);
}

/* Between a and b lies less than one of the DS's pixels: the bend of such an edge is a small part of one, and nobody sees it. Both triangles at the edge
 * find the same, so no gap opens. M: the view they are drawn with. */
static int short_edge(V3 a, V3 b, const float *M) {
    const V3 d = sub3(b, a); const float u = a.x * M[3] + a.y * M[7] + a.z * M[11] + M[15], v = b.x * M[3] + b.y * M[7] + b.z * M[11] + M[15], w = u < v ? u : v;
    return w > 0 && dot3(d, d) * M[5] * M[5] * (96 * 96) < w * w;
}
static void patch(const Geo *g, const Tri *T, u32 ti, int level, float iw, float ih, const float *M) {
    V3 P[3], N[3];
    int soft = T->soft;
    for (int i = 0; i < 3; i++) { P[i] = pos[T->v[i]]; N[i] = corner_n[find_root(ti * 3 + (u32)i)]; }
    if (soft && level > 1) for (int i = 0; i < 3; i++) if (soft >> i & 1 && short_edge(P[i], P[(i + 1) % 3], M)) soft &= ~(1 << i);
    if (!soft || level < 2) { for (int i = 0; i < 3; i++) emit(g, P[i], N[i], T->v[i], iw, ih); return; }
    const Grid *G = &grids[level - 2];
    if (nout + PTS > MAX_OUT || nidx + (u32)G->ni > MAX_OUT) return;
    V3 K[10];                                   /* what the points are mixed from: the corners; on the edge from i to i + 1 near i, near i + 1; the middle */
    for (int i = 0; i < 3; i++) {
        int j = (i + 1) % 3;
        V3 *e = &K[3 + 2 * i];
        K[i] = P[i];
        if (soft >> i & 1) { e[0] = edge_point(P[i], P[j], N[i]); e[1] = edge_point(P[j], P[i], N[j]); }
        else { e[0] = mul3(add3(mul3(P[i], 2), P[j]), 1 / 3.0f); e[1] = mul3(add3(mul3(P[j], 2), P[i]), 1 / 3.0f); }
    }
    V3 E = {0, 0, 0};
    for (int i = 0; i < 3; i++) E = add3(E, add3(K[3 + 2 * i], K[4 + 2 * i]));
    E = mul3(E, 1 / 6.0f);
    K[9] = add3(E, mul3(sub3(E, mul3(add3(add3(P[0], P[1]), P[2]), 1 / 3.0f)), .5f));
    const GeoVtx *q[3] = {&g->vtx[T->v[0]], &g->vtx[T->v[1]], &g->vtx[T->v[2]]};
    float at[3][PTS], n[3][PTS], l[PTS], uv[2][PTS], col[3][PTS];
    for (int x = 0; x < 3; x++) {
        const float *k = &K[0].x + x, *m = &N[0].x + x;         /* one after the other, three apart */
        for (int i = 0; i < PTS; i++)
            at[x][i] = k[0] * G->by[0][i] + k[3] * G->by[1][i] + k[6] * G->by[2][i] + (k[9] * G->by[3][i] + k[12] * G->by[4][i]) + (k[15] * G->by[5][i] + k[18] * G->by[6][i])
                + (k[21] * G->by[7][i] + k[24] * G->by[8][i]) + k[27] * G->by[9][i];
        for (int i = 0; i < PTS; i++) n[x][i] = m[0] * G->w[0][i] + m[3] * G->w[1][i] + m[6] * G->w[2][i];
        const float c[3] = {x ? x == 1 ? q[0]->g : q[0]->b : q[0]->r, x ? x == 1 ? q[1]->g : q[1]->b : q[1]->r, x ? x == 1 ? q[2]->g : q[2]->b : q[2]->r};
        for (int i = 0; i < PTS; i++) col[x][i] = (c[0] * G->w[0][i] + c[1] * G->w[1][i] + c[2] * G->w[2][i]) * (255.0f / 63) + .5f;
    }
    for (int x = 0; x < 2; x++) {
        const float c[3] = {x ? (float)q[0]->t : (float)q[0]->s, x ? (float)q[1]->t : (float)q[1]->s, x ? (float)q[2]->t : (float)q[2]->s}, k = x ? ih : iw;
        for (int i = 0; i < PTS; i++) uv[x][i] = (c[0] * G->w[0][i] + c[1] * G->w[1][i] + c[2] * G->w[2][i]) * k / 16;
    }
    for (int i = 0; i < PTS; i++) l[i] = n[0][i] * n[0][i] + n[1][i] * n[1][i] + n[2][i] * n[2][i];
    MeshVtx *o = &out[nout];
    for (int i = 0; i < G->n; i++, o++) {
        o->p[0] = at[0][i]; o->p[1] = at[1][i]; o->p[2] = at[2][i];
        float r = sqrtf(l[i]);
        if (r > 1e-12f) { r = 1 / r; pack_n(o, (V3){n[0][i] * r, n[1][i] * r, n[2][i] * r}); } else pack_n(o, (V3){0, 0, 1});
        o->uv[0] = uv[0][i]; o->uv[1] = uv[1][i];
        o->c[0] = (u8)col[0][i]; o->c[1] = (u8)col[1][i]; o->c[2] = (u8)col[2][i]; o->c[3] = 255;
        memcpy(o->lim, lim_now, 4);
    }
    for (int i = 0; i < G->ni; i++) idx[nidx + (u32)i] = nout + G->idx[i];
    nout += (u32)G->n; nidx += (u32)G->ni;
}

/* ---- joints of the ground ----
 * The game's ground is made of tiles whose pictures do not quite go on into each other. The DS's coarse pixels hide it; drawn sharply it is a
 * line. Along such an edge each tile's picture is drawn a little way onto the other, fading out from a half: together a soft change. */
/* ---- layers ----
 * Eyes are often faces of their own, a hair's breadth in front of the head. Were the head's face to curve outwards, it would come through them. So a
 * face with another lying close over it, or that lies so itself, keeps its flat shape; it is still shaded as part of a curve. */
#define BINS_X 48
#define BINS_Y 36
static u8 layered[MAX_TRI];
static struct { u32 tri, next; } bin_item[MAX_TRI * 6];
static u32 bin_at[BINS_Y][BINS_X];
/* Whether a face lies in a layer comes out differently as things turn and move, and its shape would jump back and forth. So one that was in
 * a layer once stays flat, for as long as the like of it is seen. */
static u32 was_layer[32768]; static u32 picture_no;       /* by what the face looks like: its last picture so, with 12 bits of the look itself */
static u32 was_checked[32768];          /* the same, for when it was last looked into: each picture anew only what is new, the rest by turns */
static u32 look_of(const Geo *g, const Tri *T) {
    const GeoPoly *p = &g->poly[T->poly];
    const GeoVtx *a = &g->vtx[T->v[0]], *b = &g->vtx[T->v[1]], *c = &g->vtx[T->v[2]];
    return h32(p->tex, (u32)a->s << 16 ^ (u32)a->t ^ p->n, (u32)b->s << 16 ^ (u32)b->t, (u32)c->s << 16 ^ (u32)c->t);
}
u32 mesh_flips;                         /* for the tools: faces whose shape changed */
static void find_layers(const Geo *g, u32 nt, u32 ne, const int *flat, const Mesh *m) {
    static float s[MAX_TRI][3][3];              /* on the picture: x, y, and one over the distance */
    static u8 in[MAX_TRI];
    u32 ni = 0;
    picture_no = (picture_no + 1) & 0xFFFFF;
    static u8 look_now[MAX_TRI];
    for (u32 t = 0; t < nt; t++) {
        u32 l = look_of(g, &tri[t]), o = was_layer[l & 32767], *k = &was_checked[l & 32767];
        layered[t] = o && !((o ^ l) >> 20) && ((picture_no - (o & 0xFFFFF)) & 0xFFFFF) < 1200 ? 2 : 0;
        look_now[t] = !*k || ((*k ^ l) >> 20) || ((picture_no - (*k & 0xFFFFF)) & 0xFFFFF) > 7 + (l >> 15 & 7);
        if (look_now[t]) *k = (l & 0xFFF00000u) | picture_no;
        else if (*k && (*k & 0xFFFFF) == picture_no) look_now[t] = 1;        /* another one just like it */
    }
    memset(bin_at, 0xFF, sizeof bin_at);
    for (u32 t = 0; t < nt; t++) {
        const Tri *T = &tri[t];
        const GeoPoly *p = &g->poly[T->poly];
        const float *P = m->proj[p->proj];
        in[t] = 0;
        if (T->dup != -1 || p->hidden || flat[p->proj] || (p->attr >> 4 & 3) == 3) continue;
        float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
        int c = 0;
        for (; c < 3; c++) {
            V3 a = pos[T->v[c]];
            if (a.z > -1e-3f) break;
            s[t][c][2] = -1 / a.z;
            s[t][c][0] = (a.x * P[0] * s[t][c][2] / (P[11] != 0 ? fabsf(P[11]) : 1) + 1.3f) * (BINS_X / 2.6f); s[t][c][1] = (a.y * P[5] * s[t][c][2] / (P[11] != 0 ? fabsf(P[11]) : 1) + 1.3f) * (BINS_Y / 2.6f);
            for (int k = 0; k < 2; k++) { if (s[t][c][k] < lo[k]) lo[k] = s[t][c][k]; if (s[t][c][k] > hi[k]) hi[k] = s[t][c][k]; }
        }
        if (c < 3 || hi[0] < 0 || hi[1] < 0 || lo[0] >= BINS_X || lo[1] >= BINS_Y) continue;
        int x0 = lo[0] < 0 ? 0 : (int)lo[0], x1 = hi[0] >= BINS_X ? BINS_X - 1 : (int)hi[0], y0 = lo[1] < 0 ? 0 : (int)lo[1], y1 = hi[1] >= BINS_Y ? BINS_Y - 1 : (int)hi[1];
        if ((x1 - x0 + 1) * (y1 - y0 + 1) > 60) continue;       /* large and near: a floor or a wall */
        in[t] = 1;
        for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) if (ni < MAX_TRI * 6) { bin_item[ni].tri = t; bin_item[ni].next = bin_at[y][x]; bin_at[y][x] = ni++; }
    }
    static const float spot[7][3] = {{.34f, .33f, .33f}, {.9f, .05f, .05f}, {.05f, .9f, .05f}, {.05f, .05f, .9f}, {.48f, .48f, .04f}, {.04f, .48f, .48f}, {.48f, .04f, .48f}};
    for (u32 t = 0; t < nt; t++) if (in[t] && look_now[t]) {
        const Tri *T = &tri[t];
        for (int k = 0; k < 7; k++) {
            float q[3] = {0, 0, 0};
            for (int c = 0; c < 3; c++) for (int a = 0; a < 3; a++) q[a] += spot[k][c] * s[t][c][a];
            if (q[0] < 0 || q[1] < 0 || q[0] >= BINS_X || q[1] >= BINS_Y) continue;
            for (u32 i = bin_at[(int)q[1]][(int)q[0]]; i != ~0u; i = bin_item[i].next) {
                u32 o = bin_item[i].tri;
                const Tri *O = &tri[o];
                if (o == t || (!T->soft && !O->soft) || (layered[t] == 1 && layered[o] == 1) || dot3(T->n, O->n) < .9f) continue;
                const float (*z)[3] = (const float (*)[3])s[o];
                float den = (z[1][0] - z[0][0]) * (z[2][1] - z[0][1]) - (z[2][0] - z[0][0]) * (z[1][1] - z[0][1]);
                if (fabsf(den) < 1e-9f) continue;
                float X = q[0] - z[0][0], Y = q[1] - z[0][1], b = (X * (z[2][1] - z[0][1]) - (z[2][0] - z[0][0]) * Y) / den, c = ((z[1][0] - z[0][0]) * Y - X * (z[1][1] - z[0][1])) / den;
                if (b < 0 || c < 0 || b + c > 1) continue;
                float w = 1 / (z[0][2] + b * (z[1][2] - z[0][2]) + c * (z[2][2] - z[0][2])) - 1 / q[2], big = 0;        /* how much further off the other one is there */
                const Tri *S[2] = {T, O};
                for (int a = 0; a < 2; a++) for (int e = 0; e < 3; e++) { V3 d = sub3(pos[S[a]->v[e]], pos[S[a]->v[(e + 1) % 3]]); float l = dot3(d, d); if (l > big) big = l; }
                if (fabsf(w) < .1f * sqrtf(big)) layered[t] = layered[o] = 1;
            }
        }
    }
    for (u32 t = 0; t < nt; t++) if (layered[t] == 1) { u32 l = look_of(g, &tri[t]), *o = &was_layer[l & 32767]; mesh_flips += !*o || ((*o ^ l) >> 20); *o = (l & 0xFFF00000u) | picture_no; }
    for (u32 e = 0; e < ne; e++) {
        const Edge *E = &edge[e];
        if (E->n != 2 || E->bad || (!layered[E->tri[0]] && !layered[E->tri[1]])) continue;
        tri[E->tri[0]].soft &= (u8)~(1 << E->side[0]); tri[E->tri[1]].soft &= (u8)~(1 << E->side[1]);
    }
}

typedef struct { u32 a, b; u8 side; } Joint;            /* triangle a's picture onto triangle b, over b's edge `side` */
static Joint joint[MAX_TRI];
static u32 njoint;

static void uv_of(const Geo *g, const Tri *T, V3 p, float *s, float *t) {       /* a triangle's texture coordinates, in texels, at any point of its plane */
    V3 o = pos[T->v[0]], e = sub3(pos[T->v[1]], o), f = sub3(pos[T->v[2]], o), d = sub3(p, o);
    float ee = dot3(e, e), ef = dot3(e, f), ff = dot3(f, f), de = dot3(d, e), df = dot3(d, f), k = ee * ff - ef * ef;
    k = fabsf(k) > 1e-12f ? 1 / k : 0;
    float u = (ff * de - ef * df) * k, v = (ee * df - ef * de) * k;
    const GeoVtx *a = &g->vtx[T->v[0]], *b = &g->vtx[T->v[1]], *c = &g->vtx[T->v[2]];
    *s = ((float)a->s + u * (float)(b->s - a->s) + v * (float)(c->s - a->s)) / 16;
    *t = ((float)a->t + u * (float)(b->t - a->t) + v * (float)(c->t - a->t)) / 16;
}
static float off_by(float a, float b, float n) { float d = fabsf(a - b); d -= n * floorf(d / n); return d < n - d ? d : n - d; }

/* Rows of the ground are placed by matrices of their own, so their edges meet only nearly: edges with one face each are paired up when both
 * ends are within a hundredth of their length of each other. */
static float edge_x[MAX_TRI * 3];
static int by_x(const void *a, const void *b) { float x = edge_x[*(const u32 *)a], y = edge_x[*(const u32 *)b]; return (x > y) - (x < y); }
static float gap(V3 a, V3 b) { V3 d = sub3(a, b); return dot3(d, d); }
static void pair_up(const Geo *g, u32 ne) {
    static u32 list[4096];
    u32 n = 0;
    for (u32 e = 0; e < ne && n < 4096; e++) {
        const Edge *E = &edge[e];
        if (E->n != 1 || E->bad) continue;
        const Tri *T = &tri[E->tri[0]];
        const GeoPoly *p = &g->poly[T->poly];
        if (p->hidden || (p->attr >> 4 & 3) || (p->attr >> 16 & 31) != 31 || !g->tex[T->poly] || !g->tex[T->poly]->cutout) continue;
        edge_x[e] = pos[E->a].x + pos[E->b].x;
        list[n++] = e;
    }
    qsort(list, n, sizeof *list, by_x);
    for (u32 i = 0; i < n; i++) {
        Edge *E = &edge[list[i]];
        if (E->n != 1) continue;
        float len = gap(pos[E->a], pos[E->b]), near2 = len * 1e-4f, reach = sqrtf(near2) * 2;
        for (u32 k = i + 1; k < n && edge_x[list[k]] - edge_x[list[i]] <= reach; k++) {
            Edge *F = &edge[list[k]];
            if (F->n != 1 || dot3(tri[E->tri[0]].n, tri[F->tri[0]].n) < .94f) continue;
            if ((gap(pos[E->a], pos[F->a]) < near2 && gap(pos[E->b], pos[F->b]) < near2) || (gap(pos[E->a], pos[F->b]) < near2 && gap(pos[E->b], pos[F->a]) < near2)) {
                E->tri[1] = F->tri[0]; E->side[1] = F->side[0]; E->n = 2; F->n = 3;
                break;
            }
        }
    }
}

static void find_joints(const Geo *g, u32 ne) {
    njoint = 0;
    memset(ground, 0, g->npoly);
    pair_up(g, ne);
    for (u32 e = 0; e < ne; e++) {
        const Edge *E = &edge[e];
        if (E->n != 2 || E->bad) continue;
        const Tri *T[2] = {&tri[E->tri[0]], &tri[E->tri[1]]};
        const GeoPoly *p[2] = {&g->poly[T[0]->poly], &g->poly[T[1]->poly]};
        if (T[0]->poly == T[1]->poly || p[0]->hidden || p[1]->hidden || T[0]->soft || T[1]->soft || dot3(T[0]->n, T[1]->n) < .94f) continue;
        if (((p[0]->attr | p[1]->attr) >> 4 & 3) || (p[0]->attr >> 16 & 31) != 31 || (p[1]->attr >> 16 & 31) != 31 || p[0]->proj != p[1]->proj) continue;
        const HdTex *x = g->tex[T[0]->poly], *y = g->tex[T[1]->poly];
        if (!x || !y || !x->cutout || !y->cutout) continue;
        if (x == y) {                   /* the same picture going on is no joint */
            float worst = 0;
            u32 f = p[0]->tex >> 18;
            for (int k = 0; k < 2; k++) {
                V3 at = pos[T[0]->v[(E->side[0] + k) % 3]];
                float s0, t0, s1, t1;
                uv_of(g, T[0], at, &s0, &t0); uv_of(g, T[1], at, &s1, &t1);
                float a = off_by(s0, s1, (float)(x->w << (f & 1))), b = off_by(t0, t1, (float)(x->h << (f >> 1 & 1)));
                if (a > worst) worst = a;
                if (b > worst) worst = b;
            }
            if (worst < .75f) continue;
        }
        for (u8 k = 0; k < 2 && njoint + 2 < MAX_TRI; k++) { joint[njoint++] = (Joint){E->tri[k], E->tri[1 - k], E->side[1 - k]}; ground[T[k]->poly] = 1; }
    }
}
static int by_texture(const void *a, const void *b) { u32 x = tri[((const Joint *)a)->a].poly, y = tri[((const Joint *)b)->a].poly; return (x > y) - (x < y); }

static void draw_joint(const Geo *g, const Joint *J) {
    const Tri *A = &tri[J->a], *B = &tri[J->b];
    const HdTex *x = g->tex[A->poly];
    u32 i0 = B->v[J->side], i1 = B->v[(J->side + 1) % 3], i2 = B->v[(J->side + 2) % 3];
    V3 p0 = pos[i0], p1 = pos[i1], c = pos[i2], mid = mul3(add3(p0, p1), .5f);
    float s0, t0, s1, t1;
    uv_of(g, A, mid, &s0, &t0); uv_of(g, A, c, &s1, &t1);
    float d = sqrtf((s1 - s0) * (s1 - s0) + (t1 - t0) * (t1 - t0)), k = d > 0 ? 7 / d : 0;      /* seven texels wide */
    if (k <= 0) return;
    if (k > .5f) k = .5f;
    V3 q[4] = {p0, p1, add3(p1, mul3(sub3(c, p1), k)), add3(p0, mul3(sub3(c, p0), k))};
    /* A picture that ends at its edge does not come round behind it (a shore: sand on one side, the sea on the other): its last texels go on */
    u8 lim[4] = {NO_LIMIT, NO_LIMIT, NO_LIMIT, NO_LIMIT}; float shift[2] = {0, 0};
    for (int a = 0; a < 2; a++) {
        const u32 bit = (g->poly[A->poly].tex >> 16) >> a; const s32 size = (s32)(a ? x->h : x->w) * 16;
        if (x->wrap >> a & 1 || size > 254 * 128) continue;
        s32 lo = 1 << 30, hi = -(1 << 30);
        for (int v = 0; v < 3; v++) { const GeoVtx *q = &g->vtx[A->v[v]]; const s32 at = a ? q->t : q->s; if (at < lo) lo = at; if (at > hi) hi = at; }
        const s32 n = (s32)floorf((float)(lo + hi) / 2 / (float)size);
        if (lo < n * size - 8 || hi > (n + 1) * size + 8 || (n && (bit & 4 || !(bit & 1)))) continue;       /* more than one of it, or one that is turned over */
        shift[a] = (float)n; lim[a * 2] = 0; lim[a * 2 + 1] = (u8)(size / 128);
    }
    static const u8 order[6] = {0, 1, 2, 0, 2, 3};
    if (nout + 6 > MAX_OUT || nidx + 6 > MAX_OUT) return;
    for (int n = 0; n < 6; n++) {
        int m = order[n];
        const GeoVtx *a = &g->vtx[m == 0 || m == 3 ? i0 : i1], *z = &g->vtx[i2];
        float f = m > 1 ? k : 0;
        idx[nidx++] = nout;
        MeshVtx *o = &out[nout++];
        V3 N = corner_n[find_root(J->b * 3 + (u32)((J->side + (m == 0 || m == 3 ? 0 : 1)) % 3))];
        o->p[0] = q[m].x; o->p[1] = q[m].y; o->p[2] = q[m].z; pack_n(o, N); memcpy(o->lim, lim, 4);
        uv_of(g, A, q[m], &s0, &t0);
        o->uv[0] = s0 / (float)x->w - shift[0]; o->uv[1] = t0 / (float)x->h - shift[1];
        o->c[0] = (u8)(((float)a->r * (1 - f) + (float)z->r * f) * 255 / 63); o->c[1] = (u8)(((float)a->g * (1 - f) + (float)z->g * f) * 255 / 63); o->c[2] = (u8)(((float)a->b * (1 - f) + (float)z->b * f) * 255 / 63);
        o->c[3] = m > 1 ? 0 : 128;
    }
}

void mesh_unroll(const float *roll, const float *p, float *f) {
    if (roll[2] <= 0) { memcpy(f, p, 3 * sizeof *f); return; }
    float y = p[1] - roll[0], z = p[2] - roll[1];
    f[0] = p[0]; f[1] = sqrtf(y * y + z * z) - roll[2]; f[2] = roll[2] * atan2f(z, y);
}
static int is_late(const GeoPoly *P, u32 disp) {        /* gpu3d_render.c's late_pass */
    u32 alpha = (P->attr >> 16) & 31, mode = (P->attr >> 4) & 3, fmt = (P->tex >> 26) & 7;
    if (alpha && alpha < 31) return 1;
    if (!(disp & 1) || (fmt != 1 && fmt != 6)) return 0;
    return mode != 1 && !(mode == 3 && !((P->attr >> 24) & 63));
}
/* Which polygons are ground of a scene wrapped round a cylinder, if it is such a scene (rooms are not). The game turns whole blocks of ground
 * about the cylinder's axis, so a block's matrix tells exactly where that is and how far it has turned; anything less exact makes shadows tremble. */
static u8 level_[GEO_POLYS], kind_of[GEO_MTX];
static void find_floor(const Geo *g, const HdSettings *set, Mesh *m) {
    static u16 uses[GEO_MTX];
    const float *C = set->roll;
    u32 best = 0;
    memset(level_, 0, g->npoly);
    if (C[2] <= 0) return;
    memset(uses, 0, g->nmtx * sizeof *uses);
    for (u32 i = 0; i < g->npoly; i++) if (!g->poly[i].hidden && g->poly[i].proj == m->main_proj) uses[g->poly[i].mtx]++;
    for (u32 k = 0; k < g->nmtx; k++) {
        const s32 *M = g->mtx[k];
        if (fabsf((float)M[13] / 4096 - C[0]) < 1 && fabsf((float)M[14] / 4096 - C[1]) < 1 && abs(M[1]) + abs(M[2]) + abs(M[4]) + abs(M[8]) < 64 && uses[k] > uses[best]) best = k;
        else if (k == best) uses[k] = 0;
    }
    if (!g->nmtx || uses[best] < 8) return;
    /* What moves about is built from parts of its own size, or turned about more than the ground's axis; trees, houses and fences are neither.
     * Only the blocks of ground are enlarged: the top of a head, or a roof, is level too and yet no ground. */
    for (u32 k = 0; k < g->nmtx; k++) {
        const s32 *A = g->mtx[k];
        float size = sqrtf((float)A[4] * (float)A[4] + (float)A[5] * (float)A[5] + (float)A[6] * (float)A[6]) / 4096;
        kind_of[k] = size > 1.5f ? 2 : size < .97f || abs(A[1]) + abs(A[2]) + abs(A[4]) + abs(A[8]) > 256;
    }
    const s32 *M = g->mtx[best];
    m->roll[0] = (float)M[13] / 4096; m->roll[1] = (float)M[14] / 4096; m->roll[2] = C[2];
    m->at[0] = (float)M[12] / 4096; m->at[1] = C[2] * atan2f((float)M[6], (float)M[5]);
    for (u32 i = 0; i < g->npoly; i++) {
        const GeoPoly *p = &g->poly[i];
        if (kind_of[p->mtx] != 2) { if (kind_of[p->mtx]) level_[i] = 2; continue; }
        /* beyond the horizon it faces away, and is ground all the same: hd_keep.c would remember it as a thing that stands there, whose shadow lies on the ground it is */
        if ((p->attr >> 4 & 3) == 3 || (p->attr >> 16 & 31) != 31 || p->proj != m->main_proj || (g->tex[i] && (g->tex[i]->holes || !g->tex[i]->cutout))) continue;
        level_[i] = first_tri[i] < first_tri[i + 1];
        for (u32 t = first_tri[i]; t < first_tri[i + 1]; t++) {
            const Tri *T = &tri[t];
            V3 a = pos[T->v[0]], b = pos[T->v[1]], d = pos[T->v[2]];
            float y = (a.y + b.y + d.y) / 3 - m->roll[0], z = (a.z + b.z + d.z) / 3 - m->roll[1];
            if (T->dup == -2 || T->n.y * y + T->n.z * z < .95f * sqrtf(y * y + z * z)) level_[i] = 0;
        }
    }
}

/* Ground keeps the game's own shape: whoever walks there, and the shadow under him, is placed by it. Faces that look up and hang together are ground when
 * they reach far, or simply end; the top of a tree goes on down its side. */
static u32 lies[MAX_TRI];
static u32 lying(u32 t) { while (lies[t] != t) t = lies[t] = lies[lies[t]]; return t; }
static void keep_ground(const Geo *g, const u8 *use, u32 nt, u32 ne, const Mesh *m) {      /* use: 1 what stands still; 0 when the ground is wrapped round a cylinder */
    static struct { float lo[3], hi[3]; int ends, on; } part[MAX_TRI];
    const V3 up = {m->up[0], m->up[1], m->up[2]};
    for (u32 t = 0; t < nt; t++) {
        const GeoPoly *p = &g->poly[tri[t].poly]; const V3 a = pos[tri[t].v[0]];
        lies[t] = (use ? use[tri[t].poly] == 1 : kind_of[p->mtx] == 2 && p->proj == m->main_proj) && dot3(tri[t].n, use ? up : unit3((V3){0, a.y - m->roll[0], a.z - m->roll[1]})) > .5f ? t : ~0u;
    }
    for (u32 e = 0; e < ne; e++) { const Edge *E = &edge[e]; if (E->n == 2 && lies[E->tri[0]] != ~0u && lies[E->tri[1]] != ~0u) lies[lying(E->tri[0])] = lying(E->tri[1]); }
    for (u32 t = 0; t < nt; t++) if (lies[t] == t) { for (int k = 0; k < 3; k++) { part[t].lo[k] = 1e30f; part[t].hi[k] = -1e30f; } part[t].ends = part[t].on = 0; }
    for (u32 t = 0; t < nt; t++) if (lies[t] != ~0u) {
        u32 r = lying(t);
        for (int c = 0; c < 3; c++) {
            V3 p = pos[tri[t].v[c]]; p = sub3(p, mul3(up, dot3(p, up)));
            const float at[3] = {p.x, p.y, p.z};
            for (int k = 0; k < 3; k++) { part[r].lo[k] = fminf(part[r].lo[k], at[k]); part[r].hi[k] = fmaxf(part[r].hi[k], at[k]); }
        }
    }
    for (u32 e = 0; e < ne; e++) {
        const Edge *E = &edge[e]; const u32 a = lies[E->tri[0]], b = E->n == 2 ? lies[E->tri[1]] : ~0u;
        if (E->n == 1 && a != ~0u) part[lying(E->tri[0])].ends++;
        else if ((a == ~0u) != (b == ~0u) && E->n == 2) part[lying(E->tri[a == ~0u])].on++;
    }
    for (u32 e = 0; e < ne; e++) {
        Edge *E = &edge[e]; if (E->n != 2 || lies[E->tri[0]] == ~0u || lies[E->tri[1]] == ~0u) continue;
        const u32 r = lying(E->tri[0]); float x = part[r].hi[0] - part[r].lo[0], y = part[r].hi[1] - part[r].lo[1], z = part[r].hi[2] - part[r].lo[2];
        if (x * x + y * y + z * z < 16 * m->body * m->body && part[r].ends <= part[r].on) continue;
        for (int k = 0; k < 2; k++) tri[E->tri[k]].soft &= (u8)~(1 << E->side[k]);
    }
}
static int casts_holes(const HdTex *t) { return t->cutout && (t->holes || t->lv[0]); }
static int by_key(const void *a, const void *b) { u64 x = *(const u64 *)a, y = *(const u64 *)b; return (x > y) - (x < y); }

/* the same as scene_read's last part for a ground wrapped round a cylinder: laid flat, only the camera's place changes */
static float gone_[2], last_[2], calm_; static u32 frame_;             /* rolled: how far the camera has gone, where a block was, and since when it is followed */
void mesh_learnt(Learnt *L) {
    learnt(L, gone_, sizeof gone_); learnt(L, last_, sizeof last_); learnt(L, &calm_, sizeof calm_); learnt_frame(L, &frame_);
    if (L->way == LEARNT_READ && (!learnt_ok(gone_, 2, 1e7f) || !learnt_ok(last_, 2, 1e7f) || !learnt_ok(&calm_, 1, 1e9f))) gone_[0] = gone_[1] = last_[0] = last_[1] = calm_ = 0, frame_ = L->now - 100000;
}
static const u8 *rolled(const Geo *g, u32 disp, const int *flat, const HdSettings *set, Mesh *m) {
    static float laid[GEO_VERTS][3], age[GEO_POLYS], size[GEO_POLYS]; static u8 how[GEO_POLYS];
    float *const gone = gone_, *const last = last_;
    int fresh = m->frame - frame_ > 40 || m->frame < frame_;
    for (int k = 0; k < 2; k++) { float d = m->at[k] - last[k], T = set->tile[k]; d -= T * roundf(d / T); fresh |= fabsf(d) > T * .2f; gone[k] += d; last[k] = m->at[k]; }
    calm_ = fresh ? 0 : calm_ + 1; frame_ = m->frame;
    if (fresh) gone[0] = gone[1] = 0;
    for (u32 i = 0; i < g->npoly; i++) {
        const GeoPoly *p = &g->poly[i];
        how[i] = !flat[p->proj] && p->proj == m->main_proj && !level_[i] && !is_late(p, disp) && (p->attr >> 4 & 3) != 3 && (p->attr >> 16 & 31) == 31 ? 3 : 0;
        age[i] = 99; size[i] = m->body * 2;
        if (how[i]) for (u32 v = p->first; v < p->first + (u32)p->n; v++) mesh_unroll(m->roll, &pos[v].x, laid[v]);
    }
    const float cam[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, gone[0], 0, gone[1]}, back[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, -gone[0], 0, -gone[1]};
    const float *P = m->proj[m->main_proj];
    m->wide_ = P[0] > 1e-6f ? -P[11] / P[0] : 1; m->high_ = P[5] > 1e-6f ? -P[11] / P[5] : 1;
    const u8 *y = keep_read(g, (const float (*)[3])laid, how, 0, age, size, cam, back, calm_ < 8, 1, 0, m);
    gone[0] += keep_drift[0]; gone[1] += keep_drift[2];         /* the cylinder is not quite that round */
    return y;
}
void mesh_build(const Geo *g, u32 disp, const HdSettings *set, Mesh *m) {
    static float inv[GEO_PROJ][16], view[GEO_PROJ][12];
    int flat[GEO_PROJ];
    u32 use[GEO_PROJ] = {0};
    const u8 *young = 0;
    { u32 f = m->frame; memset(m, 0, sizeof *m); m->frame = f; }
    for (u32 k = 0; k < g->nproj; k++) {
        float *P = m->proj[k];
        for (int i = 0; i < 16; i++) P[i] = (float)g->proj[k][i] / 4096.0f;
flat[k] = fabsf(P[3]) + fabsf(P[7]) + fabsf(P[11]) < 1e-6f ? 1 : scene_camera(g->proj[k], P, view[k]) ? 3 : 0;
        if (flat[k] && invert(P, inv[k])) { flat[k] = 2; for (int i = 0; i < 16; i++) P[i] = inv[k][i] = i % 5 == 0; }
    }
    /* places: vertices with the same clip coordinates are one */
    memset(weld_tab, 0xFF, sizeof weld_tab);
    for (u32 i = 0; i < g->npoly; i++) {
        const GeoPoly *p = &g->poly[i];
        const float *I = inv[p->proj];
        if (!p->hidden) use[p->proj] += p->n;
        for (u32 v = p->first; v < p->first + (u32)p->n; v++) {
            const GeoVtx *q = &g->vtx[v];
            float x = (float)q->x / 4096, y = (float)q->y / 4096, z = (float)q->z / 4096, w = (float)q->w / 4096;
            float vw = x * I[3] + y * I[7] + z * I[11] + w * I[15];
            vw = fabsf(vw) > 1e-9f ? 1 / vw : 1;
            if (flat[p->proj] == 2) vw = 1;
            const float *P = m->proj[p->proj];
            if (!flat[p->proj]) {
                /* w is the distance. The way round by z takes the difference of two nearly equal, rounded numbers times eight, and everything trembles
                 * by a third of a hundredth from picture to picture. */
                float d = w / P[11];
                pos[v] = (V3){(x - d * P[8]) / P[0], (y - d * P[9]) / P[5], d};
            } else
            pos[v] = (V3){(x * I[0] + y * I[4] + z * I[8] + w * I[12]) * vw, (x * I[1] + y * I[5] + z * I[9] + w * I[13]) * vw, (x * I[2] + y * I[6] + z * I[10] + w * I[14]) * vw};
            u32 h = h32((u32)q->x, (u32)q->y, (u32)q->z, (u32)q->w) & 65535;
            for (;; h = (h + 1) & 65535) {
                u32 o = weld_tab[h];
                if (o == ~0u) { weld_tab[h] = v; weld[v] = v; break; }
                const GeoVtx *r = &g->vtx[o];
                if (r->x == q->x && r->y == q->y && r->z == q->z && r->w == q->w) { weld[v] = o; break; }
            }
        }
    }
    for (u32 k = 1; k < g->nproj; k++) if ((flat[k] ? 0 : use[k] + 1) > (flat[m->main_proj] ? 0 : use[m->main_proj] + 1)) m->main_proj = (int)k;
    /* triangles, their normals (outwards: a face that is hidden points away from the viewer) */
    u32 nt = 0, ne = 0;
    double lum = 0; u32 lumn = 0;
    memset(tri_tab, 0xFF, sizeof tri_tab); memset(edge_tab, 0xFF, sizeof edge_tab);
    for (u32 i = 0; i < g->npoly; i++) {
        const GeoPoly *p = &g->poly[i];
        first_tri[i] = nt;
        for (u32 k = 0; k + 2 < p->n; k++) {
            Tri *T = &tri[nt];
            T->v[0] = p->first; T->v[1] = p->first + k + 1; T->v[2] = p->first + k + 2;
            for (int c = 0; c < 3; c++) { T->at[c] = weld[T->v[c]]; root_[nt * 3 + (u32)c] = nt * 3 + (u32)c; }
            V3 N = cross3(sub3(pos[T->v[1]], pos[T->v[0]]), sub3(pos[T->v[2]], pos[T->v[0]]));
            if ((dot3(N, pos[T->v[0]]) > 0) != (p->hidden != 0)) N = mul3(N, -1);
            T->n = unit3(N); T->poly = i; T->soft = 0; T->dup = -1;
            if (T->at[0] == T->at[1] || T->at[1] == T->at[2] || T->at[0] == T->at[2] || flat[p->proj]) { T->dup = -2; nt++; continue; }
            u32 lo = T->at[0], hi = lo, sum = T->at[0] + T->at[1] + T->at[2];
            for (int c = 1; c < 3; c++) { if (T->at[c] < lo) lo = T->at[c]; if (T->at[c] > hi) hi = T->at[c]; }
            u32 h = h32(lo, hi, sum, 0) & 32767;
            for (u32 o = tri_tab[h]; o != ~0u; o = tri_next[o]) {
                const Tri *Q = &tri[o];
                u32 l2 = Q->at[0], h2 = l2;
                for (int c = 1; c < 3; c++) { if (Q->at[c] < l2) l2 = Q->at[c]; if (Q->at[c] > h2) h2 = Q->at[c]; }
                if (l2 == lo && h2 == hi && Q->at[0] + Q->at[1] + Q->at[2] == sum) { T->dup = (s32)o; break; }
            }
            if (T->dup < 0) {           /* a second layer on the same place (a face on a head) shares the first one's shape */
                tri_next[nt] = tri_tab[h]; tri_tab[h] = nt;
                for (u8 c = 0; c < 3; c++) {
                    u32 a = T->at[c], b = T->at[(c + 1) % 3];
                    if (a > b) { u32 t = a; a = b; b = t; }
                    u32 eh = h32(a, b, 1, 2) & 65535, e = edge_tab[eh];
                    while (e != ~0u && (edge[e].a != a || edge[e].b != b)) e = edge_next[e];
                    if (e == ~0u) { e = ne++; edge[e] = (Edge){a, b, {nt, 0}, {c, 0}, 1, 0}; edge_next[e] = edge_tab[eh]; edge_tab[eh] = e; }
                    else if (edge[e].n == 1) { edge[e].tri[1] = nt; edge[e].side[1] = c; edge[e].n = 2; }
                    else edge[e].bad = 1;
                }
            }
            nt++;
        }
        if (!p->hidden && !flat[p->proj]) for (u32 v = p->first; v < p->first + (u32)p->n; v++) { lum += .3 * g->vtx[v].r + .59 * g->vtx[v].g + .11 * g->vtx[v].b; lumn++; }
    }
    first_tri[g->npoly] = nt;
    m->light = lumn ? (float)(lum / lumn / 63) : 1;
    /* edges that bend join their faces' corners: a corner's normal is the average over the faces joined with it */
    for (u32 e = 0; e < ne; e++) {
        Edge *E = &edge[e];
        if (E->n != 2 || E->bad) continue;
        Tri *A = &tri[E->tri[0]], *B = &tri[E->tri[1]];
        if (dot3(A->n, B->n) < set->crease) continue;
        /* nearly flat (12 degrees): lit as one surface, but left where it is, since things lie exactly on the ground */
        if (dot3(A->n, B->n) < .978f) { A->soft |= (u8)(1 << E->side[0]); B->soft |= (u8)(1 << E->side[1]); }
        for (int k = 0; k < 2; k++) {
            u32 a = E->side[0] + (u32)k, b = E->side[1] + (u32)k;
            a = E->tri[0] * 3 + a % 3; b = E->tri[1] * 3 + b % 3;
            if (tri[a / 3].at[a % 3] != tri[b / 3].at[b % 3]) b = E->tri[1] * 3 + (E->side[1] + 1u - (u32)k) % 3;
            root_[find_root(a)] = find_root(b);
        }
    }
    if (set->round) find_layers(g, nt, ne, flat, m);
    find_joints(g, ne);
    find_floor(g, set, m);
    if (m->roll[2] <= 0) {
        static u8 use[GEO_POLYS];
        for (u32 i = 0; i < g->npoly; i++) use[i] = !flat[g->poly[i].proj] && (g->poly[i].attr >> 4 & 3) != 3 && !is_late(&g->poly[i], disp) && (g->poly[i].attr >> 16 & 31) == 31;
        const float *P = m->proj[m->main_proj];
        m->wide_ = m->high_ = 1;
        if (!flat[m->main_proj] && P[0] > 1e-6f && P[5] > 1e-6f) { m->wide_ = -P[11] / P[0]; m->high_ = -P[11] / P[5]; }
        scene_read(g, (const float (*)[3])pos, view[0], use, set, m);
        young = scene_young();
        if (set->round) keep_ground(g, use, nt, ne, m);
        for (u32 i = 0; i < g->npoly; i++) if (use[i] > 1) level_[i] = use[i] == 2 ? 3 : 2;
        /* clouds and the sun's glare hang in the sky */
        if (m->sky > 0) for (u32 i = 0; i < g->npoly; i++) if (!use[i] && !flat[g->poly[i].proj]) {
            const GeoPoly *p = &g->poly[i];
            float least = 1e30f;
            for (u32 v = p->first; v < p->first + (u32)p->n; v++) { float l = dot3(pos[v], pos[v]); if (l < least) least = l; }
            if (least > m->sky * m->sky * .5f) level_[i] = 3;
        }
    } else {
        m->fade = 1; m->body = 2.2f; m->up[1] = 1;
        if (set->round) keep_ground(g, 0, nt, ne, m);
        young = set->shadows ? rolled(g, disp, flat, set, m) : 0;
    }
    memset(corner_n, 0, nt * 3 * sizeof *corner_n);
    for (u32 t = 0; t < nt; t++) {
        const Tri *T = &tri[t];
        if (T->dup >= 0) { for (u32 c = 0; c < 3; c++) for (u32 k = 0; k < 3; k++) if (tri[T->dup].at[k] == T->at[c]) root_[t * 3 + c] = find_root((u32)T->dup * 3 + k); continue; }
        V3 along[3]; int none[3];       /* from each corner to the next; b is the one that leads here, the other way round */
        for (u32 c = 0; c < 3; c++) { V3 d = sub3(pos[T->v[(c + 1) % 3]], pos[T->v[c]]); none[c] = !(sqrtf(dot3(d, d)) > 1e-12f); along[c] = unit3(d); }
        for (u32 c = 0; c < 3; c++) {
            const u32 z = (c + 2) % 3;
            V3 a = along[c], b = none[z] ? along[z] : mul3(along[z], -1);
            float d = dot3(a, b), w = acosf(d < -1 ? -1 : d > 1 ? 1 : d);
            u32 r = find_root(t * 3 + c);
            corner_n[r] = add3(corner_n[r], mul3(T->n, w));
        }
    }
    for (u32 i = 0; i < nt * 3; i++) if (root_[i] == i) corner_n[i] = unit3(corner_n[i]);
    for (u32 t = 0; t < nt; t++) if (tri[t].dup >= 0) {      /* the first layer's bends, in this one's order of corners */
        Tri *T = &tri[t]; const Tri *Q = &tri[T->dup];
        for (int c = 0; c < 3; c++) for (int k = 0; k < 3; k++) {
            u32 a = T->at[c], b = T->at[(c + 1) % 3], x = Q->at[k], y = Q->at[(k + 1) % 3];
            if ((Q->soft >> k & 1) && ((a == x && b == y) || (a == y && b == x))) T->soft |= (u8)(1 << c);
        }
    }
    /* the order of drawing: solid ones as sent, then the see-through ones from the top down unless the game sorts them itself */
    static u64 order[GEO_POLYS], later[GEO_POLYS];
    u32 solid = 0, nlater = 0;
    for (u32 i = 0; i < g->npoly; i++) {
        const GeoPoly *p = &g->poly[i];
        u64 key = 0;
        if (is_late(p, disp)) {
            int lo = 192, hi = 0;
            for (u32 v = p->first; v < p->first + (u32)p->n; v++) {
                const GeoVtx *q = &g->vtx[v];
                int y = q->w > 0 ? 96 - (int)((s64)q->y * 96 / q->w) : 192;
                y = y < 0 ? 0 : y > 192 ? 192 : y;
                if (y < lo) lo = y;
                if (y > hi) hi = y;
            }
            key = 1ull << 50 | (g->swap & 1 ? 0 : (u64)hi << 34 | (u64)lo << 18);
        } else if (p->hidden)           /* nobody sees in which order these come: with their own kind they are few draws */
            key = 1ull << 49 | (g->tex[i] && casts_holes(g->tex[i]) ? 1ull << 48 | (g->tex[i]->key & 0x3FFFFFFF) << 18 : 0);
        /* the solid ones are in order as they are */
        if (key) later[nlater++] = key | i; else order[solid++] = i;
    }
    qsort(later, nlater, sizeof *later, by_key);
    memcpy(order + solid, later, nlater * sizeof *later);
    nout = nidx = 0;
    if (!grids[0].n) make_grids();
    static int fine = 1;                /* with a gap between the two, or shapes would change back and forth in a scene near the limit */
    if (nt > 7000) fine = 0; else if (nt < 5500) fine = 1;
    int level = !set->round ? 1 : fine ? 3 : 2;
    MeshRun *cur = 0;
    int joints = set->textures != HD_TEX_ORIGINAL && njoint;
    for (u32 o = 0; o < g->npoly; o++) {
        u32 i = (u32)order[o] & 0x3FFFF;
        const GeoPoly *p = &g->poly[i];
        u8 late = (u8)(order[o] >> 50 & 1);
        if (joints && (late || o + 1 == g->npoly)) {        /* after the solid ones, before the see-through ones */
            joints = 0; cur = 0;
            qsort(joint, njoint, sizeof *joint, by_texture);
            for (u32 k = 0; k < njoint && m->nrun < GEO_POLYS; k++) {
                const GeoPoly *q = &g->poly[tri[joint[k].a].poly];
                HdTex *t = g->tex[tri[joint[k].a].poly];
                MeshRun *last = m->nrun ? &runs[m->nrun - 1] : 0;
                if (!last || last->seam != 1 || last->tex != t || last->proj != q->proj || last->floor != level_[tri[joint[k].a].poly] || last->viewport != q->viewport || last->wrap != (q->tex >> 16 & 15)) {
                    last = &runs[m->nrun++];
                    *last = (MeshRun){q->attr & 0x3F1FF8F0u & ~(1u << 14), q->viewport, t, q->proj, 0, 0, 0, (u8)(q->tex >> 16 & 15), 1, level_[tri[joint[k].a].poly], 0, 0, nidx, 0};
                }
                draw_joint(g, &joint[k]);
                last->count = nidx - last->first;
            }
            if (!late) { o--; continue; }       /* the last one is still to come */
        }
        if (p->hidden && late) continue;
        if (m->nrun == GEO_POLYS) break;
        if (late && set->shadows && set->blobs && g->tex[i] && g->tex[i]->white) {
            const GeoVtx *q = &g->vtx[p->first];
            if (q->r <= 52 && q->g <= 52 && q->b <= 52 && q->b >= q->r) continue;
        }
        int line = !((p->attr >> 16) & 31);     /* a wire frame, or a polygon without an area: seen as a line */
        if (!line && !p->hidden) {
            line = 1;
            for (u32 t = first_tri[i]; t < first_tri[i + 1]; t++) line &= tri[t].at[0] == tri[t].at[1] || tri[t].at[1] == tri[t].at[2] || tri[t].at[0] == tri[t].at[2];
        }
        if (line && p->hidden) continue;
        HdTex *tex = g->tex[i];
        u32 attr = p->attr & 0x3F1FF8F0u;
        u8 fl = (u8)((flat[p->proj] != 0) | (line ? 2 : 0));
        u8 wrap = (u8)(p->tex >> 16 & 15), seam = ground[i] ? 2 : 0, lim[4] = {NO_LIMIT, NO_LIMIT, NO_LIMIT, NO_LIMIT};
        back_now[0] = back_now[1] = 0;
        const int sheet = tex && flat[p->proj] && !line && backwards(g, p, back_now);
        if (tex) {
            /* Where a polygon ends just at the texture's edge, or at a border between two pictures that share one (in eighths of the texture's own
             * grid, for cut-out ones and upright flat pieces), what lies beyond must not be mixed in. */
            s32 lo[2] = {1 << 30, 1 << 30}, hi[2] = {-(1 << 30), -(1 << 30)};
            for (u32 v = p->first; v < p->first + (u32)p->n; v++) {
                const GeoVtx *q = &g->vtx[v];
                const s32 at[2] = {q->s + (s32)(back_now[0] + .5f), q->t + (s32)(back_now[1] + .5f)};
                for (int k = 0; k < 2; k++) { if (at[k] < lo[k]) lo[k] = at[k]; if (at[k] > hi[k]) hi[k] = at[k]; }
            }
            for (int k = 0; k < 2; k++) {
                s32 size = (s32)(k ? tex->h : tex->w) * 16;
                int whole = !(tex->wrap >> k & 1);              /* the picture does not go on past its edge */
                for (int e = 0; e < 2; e++) {
                    s32 v = e ? hi[k] : lo[k], r = (v + 64) & ~127;     /* the nearest eighth texel */
                    if (r < 0 || r > size || v - r > 8 || r - v > 8 || (e ? r == 0 : r == size)) continue;
                    if (r == 0 || r == size ? whole : tex->holes && (tex->cutout || sheet)) lim[k * 2 + e] = (u8)(r / 128);
                }
            }
        }
        memcpy(lim_now, lim, 4);
        if (p->hidden) {                /* only its shadow counts */
            attr &= 3u << 4; seam = 0;
            if (!tex || !casts_holes(tex)) { tex = 0; wrap = 0; }
        }
        if (!cur || cur->wrap != wrap || (cur->seam != seam && (cur->seam == 1 || !tex)) || cur->floor != level_[i] || cur->attr != attr || cur->tex != tex || cur->viewport != p->viewport || cur->proj != p->proj || cur->hidden != p->hidden || cur->late != late || cur->flat != fl || cur->young != (young && !late ? young[i] : 0)) {
            cur = &runs[m->nrun++];
            *cur = (MeshRun){attr, p->viewport, tex, p->proj, p->hidden, late, fl, wrap, seam, level_[i], 0, young && !late ? young[i] : 0, nidx, 0};
        }
        cur->seam |= seam;              /* a like piece of ground between two with joints is no reason to begin anew */
        if (!cur->count) cur->dark = 1;
        for (u32 v = p->first; v < p->first + (u32)p->n; v++) cur->dark &= g->vtx[v].r < 12 && g->vtx[v].g < 12 && g->vtx[v].b < 12;
        float iw = tex ? 1.0f / (float)tex->w : 0, ih = tex ? 1.0f / (float)tex->h : 0;
        if (line) {
            const u32 n = p->n;
            for (u32 k = 0; k < n; k++) {
                u32 a = p->first + k, b = p->first + (k + 1) % n;
                if (weld[a] == weld[b]) continue;
                emit(g, pos[a], (V3){0, 0, 1}, a, iw, ih); emit(g, pos[b], (V3){0, 0, 1}, b, iw, ih);
            }
        } else for (u32 t = first_tri[i]; t < first_tri[i + 1]; t++) patch(g, &tri[t], t, level, iw, ih, m->proj[p->proj]);
        cur->count = nidx - cur->first;
    }
    if (m->roll[2] > 0) { for (u32 i = 0; i < nout; i++) mesh_unroll(m->roll, out[i].p, unrolled[i]); m->f = (const float (*)[3])unrolled; }        /* not on the chip, whose arc tangent is too coarse */
    m->v = out; m->nv = nout; m->idx = idx; m->ni = nidx; m->run = runs;
}
