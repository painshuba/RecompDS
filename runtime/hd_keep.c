/* What stands still in the world, remembered for its shadow. A game stops sending a tree as soon as it thinks that nobody sees it, often while its
 * shadow would still lie on the picture, and sends it again all at once: the shadow would go and come with it. So each solid face that stands still is
 * kept where it stood, and goes on casting its shadow until its place is well in the picture and the game shows nothing there.
 * What has never been seen before cannot be known; its shadow comes in softly, in less than half a second. */
#include <math.h>
#include "hd_int.h"
#include "learnt.h"

#define KEEP 8192
#define FULL 24.f               /* pictures of the DS until a new shadow is all there */
typedef struct { float p[4][3], uv[4][2], c[3], r, size, age; HdTex *tex; u64 want; u32 seen, used, id; u8 n, good, gone, wrap; } Kept;        /* want: from a state, and what its texture looks like, which the scene has not shown yet: until then it casts nothing */
static struct Store { Kept k[KEEP]; u32 n, head[8192]; float cell; } store[2];
static struct { float x, y, r; u32 next; } near_[KEEP];         /* of the store at hand: what a search looks at first, close together in memory */
static u8 young_[GEO_POLYS];
static KeepVtx kv[KEEP * 6];
static KeepRun kr[KEEP];

float keep_drift[3];           /* how far, on average, what stands still was off its place in the last picture */
void keep_forget(int which) { store[which & 1].n = 0; store[which & 1].cell = 0; }

static u32 now[2], last[2];             /* scenes so far; the frame of the last one */
static struct { u64 key[32]; u32 n; } wants[2];         /* the textures that are waited for */
static int came[2];                     /* taken from a state: what stands in the picture has stood there before */
/* Only what is out of the picture goes with a state: the rest is found again at once. */
#define KEPT 1024
void keep_learnt(Learnt *L, int which) {
    struct Store *S = &store[which]; u32 n = 0; const int back = L->way >= LEARNT_READ;
    learnt(L, &now[which], sizeof now[which]); learnt_frame(L, &last[which]); learnt(L, &S->cell, sizeof S->cell);
    if (back) S->n = wants[which].n = 0;
    for (u32 i = 0; n < KEPT; n++) {
        struct { float f[4 * 3 + 4 * 2 + 3 + 3]; u64 key; u32 seen, id; u8 b[4]; u32 on; } z; memset(&z, 0, sizeof z);
        if (L->way == LEARNT_WRITE) {
            while (i < S->n && S->k[i].used == now[which]) i++;
            if (i < S->n) { const Kept *k = &S->k[i++]; memcpy(z.f, k->p, sizeof z.f); z.key = k->tex ? k->tex->key : k->want; z.seen = k->seen; z.id = k->id; memcpy(z.b, &k->n, 4); z.on = 1; }
        }
        learnt(L, &z, sizeof z);
        if (!back || z.on != 1 || z.b[0] < 3 || z.b[0] > 4 || !learnt_ok(z.f, 26, 1e7f) || !(z.f[23] >= 0)) continue;
        u32 w = 0; while (z.key && w < wants[which].n && wants[which].key[w] != z.key) w++;
        if (w == 32) continue;
        if (z.key && w == wants[which].n) wants[which].key[wants[which].n++] = z.key;
        Kept *k = &S->k[S->n++]; memset(k, 0, sizeof *k);
        memcpy(k->p, z.f, sizeof z.f); k->want = z.key; k->seen = z.seen; k->used = now[which] - 1; k->id = z.id; memcpy(&k->n, z.b, 4);
    }
    if (back) came[which] = L->way == LEARNT_READ;
    if (back && !(S->cell > 1e-6f && S->cell < 1e7f)) S->cell = 0, S->n = 0;
}

static u32 bucket(int x, int y, int z) { u32 h = (u32)x * 73856093u ^ (u32)y * 19349663u ^ (u32)z * 83492791u; return (h ^ h >> 15) & 8191; }
#define FINE (16 / S->cell)      /* faces are found by cubes far smaller than a body: with whole ones hundreds were in one, in a level full of small things */
#define CUBE(v) ((int)floorf((v) * FINE))
static void chain(struct Store *S) {
    memset(S->head, 0xFF, sizeof S->head);
    for (u32 i = 0; i < S->n; i++) { Kept *k = &S->k[i]; u32 b = bucket(CUBE(k->c[0]), CUBE(k->c[1]), CUBE(k->c[2])); near_[i].x = k->c[0]; near_[i].y = k->c[1]; near_[i].r = k->r; near_[i].next = S->head[b]; S->head[b] = i; }
}
static void put(const float *m, const float *p, float *o) { for (int i = 0; i < 3; i++) o[i] = p[0] * m[i] + p[1] * m[3 + i] + p[2] * m[6 + i] + m[9 + i]; }

/* cam: the world, in the space the sun shines in (m->f, or in front of the camera), and back: the other way. how: by polygon, 0 casts nothing, 1 moves
 * about, 2 stands still, 3 does so but pieces of it have come or gone; age: how long its part has been there; id: which part, 0 when not all of it may be sent; size: how large that is. fresh: a new place, all of whose shadows are there at once. */
const u8 *keep_read(const Geo *g, const float (*at)[3], const u8 *how, const u32 *id, const float *age, const float *size, const float *cam, const float *back, int fresh, float step, int which, Mesh *m) {
    struct Store *S = &store[which & 1];
    u32 t = ++now[which & 1];
    memset(young_, 0, g->npoly);
    double off[3] = {0}; u32 found = 0;
    if (fresh || S->cell <= 0) { S->n = 0; S->cell = m->body > 0 ? m->body : 1; }
    /* hd_tex_trim spares the textures of the last 8 frames: after a longer pause (a menu, the 3D on the other screen, a picture not drawn) one may be gone */
    const u32 idle = m->frame - last[which & 1]; last[which & 1] = m->frame;
    if (idle > 8) { u32 n = 0; for (u32 i = 0; i < S->n; i++) if (!S->k[i].tex) S->k[n++] = S->k[i]; S->n = n; }
    for (u32 i = 0; i < g->npoly && wants[which & 1].n; i++) if (g->tex[i] && (!i || g->tex[i] != g->tex[i - 1])) for (u32 w = 0; w < wants[which & 1].n; w++) if (wants[which & 1].key[w] == g->tex[i]->key) {
        for (u32 k = 0; k < S->n; k++) if (S->k[k].want == g->tex[i]->key) S->k[k].tex = g->tex[i], S->k[k].want = 0;
        wants[which & 1].key[w] = wants[which & 1].key[--wants[which & 1].n];
        break;
    }
    chain(S);
    u32 next[2] = {0, 0};               /* a game sends its faces in the order it did before: which one this may be, and where that order was left for a new one */
    for (u32 i = 0; i < g->npoly; i++) {
        if (how[i] == 1 && !fresh && age[i] < FULL) young_[i] = (u8)(1 + age[i]);
        if (how[i] < 2) continue;
        const GeoPoly *p = &g->poly[i];
        float w[4][3], c[3] = {0}, r = 0, far = 0;
        for (u32 v = 0; v < p->n; v++) { put(back, at[p->first + v], w[v]); for (int a = 0; a < 3; a++) c[a] += w[v][a] / p->n; }
        for (u32 v = 0; v < p->n; v++) { float d = 0; for (int a = 0; a < 3; a++) d += (w[v][a] - c[a]) * (w[v][a] - c[a]); if (d > r) r = d; }
        r = sqrtf(r);
        for (int a = 0; a < 3; a++) { float d = at[p->first][a]; far += d * d; }
        const float tol = sqrtf(far) * .004f + r * .01f + 1e-4f;
        /* the same face, wherever noise has put its middle */
        int lo[3], hi[3]; u32 best = ~0u; float least = tol * tol;
        for (int k = 0; k < 2; k++) if (next[k] < S->n) {       /* only what is nearer than that one need be looked for */
            const Kept *q = &S->k[next[k]]; float d = 0; for (int a = 0; a < 3; a++) d += (q->c[a] - c[a]) * (q->c[a] - c[a]);
            if (d < least && q->used != t && q->n == p->n && fabsf(q->r - r) <= tol * 2) least = d * 1.001f + 1e-12f;
        }
        const float room = least < tol * tol ? sqrtf(least) * 1.001f : tol;
        for (int a = 0; a < 3; a++) { lo[a] = CUBE(c[a] - room); hi[a] = CUBE(c[a] + room); if (hi[a] > lo[a] + 7) { lo[a] = CUBE(c[a]) - 2; hi[a] = lo[a] + 5; } }
        for (int x = lo[0]; x <= hi[0]; x++) for (int y = lo[1]; y <= hi[1]; y++) for (int z = lo[2]; z <= hi[2]; z++)
            for (u32 k = S->head[bucket(x, y, z)]; k != ~0u; k = near_[k].next) {
                const float dx = near_[k].x - c[0], dy = near_[k].y - c[1];
                if (dx * dx + dy * dy >= least || fabsf(near_[k].r - r) > tol * 2) continue;
                const Kept *q = &S->k[k];
                if (q->used == t || q->n != p->n) continue;
                float d = 0; for (int a = 0; a < 3; a++) d += (q->c[a] - c[a]) * (q->c[a] - c[a]);
                if (d < least) { least = d; best = k; }
            }
        HdTex *tex = g->tex[i] && g->tex[i]->cutout && (g->tex[i]->holes || g->tex[i]->lv[0]) ? g->tex[i] : 0;
        Kept *q;
        if (best != ~0u) {
            q = &S->k[best];
            if (q->good < 250) q->good++;
            q->age += step; found++;
            for (int a = 0; a < 3; a++) { const float d = c[a] - q->c[a]; off[a] += d; q->c[a] += d * .1f; for (u32 v = 0; v < q->n; v++) q->p[v][a] += d * .1f; }
        } else {
            if (S->n == KEEP) continue;
            q = &S->k[S->n];
            q->good = came[which & 1] ? 12 : 0; q->want = 0; q->age = fresh || came[which & 1] ? FULL : how[i] == 3 ? 0 : age[i]; q->r = r; q->n = p->n;
            memcpy(q->c, c, sizeof c);
            u32 b = bucket(CUBE(c[0]), CUBE(c[1]), CUBE(c[2]));
            near_[S->n].x = c[0]; near_[S->n].y = c[1]; near_[S->n].r = r; near_[S->n].next = S->head[b]; S->head[b] = S->n++;
        }
        if (best == ~0u || tex != q->tex || q->gone) {
            memcpy(q->p, w, sizeof w); q->tex = tex; q->want = 0; q->wrap = (u8)(p->tex >> 16 & 15);
            if (tex) for (u32 v = 0; v < p->n; v++) { const GeoVtx *x = &g->vtx[p->first + v]; q->uv[v][0] = (float)x->s / 16 / (float)tex->w; q->uv[v][1] = (float)x->t / 16 / (float)tex->h; }
        }
        const u32 here_ = (u32)(q - S->k); if (here_ != next[0] && here_ != next[1]) next[1] = next[0]; else if (here_ == next[1]) next[1] = S->n; next[0] = here_ + 1;
        q->size = size[i]; q->id = id ? id[i] : 0; q->seen = q->used = t; q->gone = 0;
        if (q->age < FULL) young_[i] = (u8)(1 + q->age);
    }
    came[which & 1] = 0;
    for (int a = 0; a < 3; a++) keep_drift[a] = found > 30 ? (float)(off[a] / found) : 0;
    /* what is not sent now, or was sent at another place: that has moved */
    static u32 here[256]; memset(here, 0, sizeof here);
    for (u32 i = 0, last = 0; id && i < g->npoly; i++) if (id[i] && id[i] != last && how[i]) { last = id[i]; here[last & 255] = last; }
    static u32 left_[256]; memset(left_, 0, sizeof left_);          /* things that are gone: with one face of a thing all of it goes, or the rest of a ring in the water would lie there for good */
    u32 n = 0, some = 0; m->nkv = m->nkr = 0;
    const float ew = 1 / sqrtf(1 + m->wide_ * m->wide_), eh = 1 / sqrtf(1 + m->high_ * m->high_);
    for (u32 i = 0; i < S->n; i++) {
        Kept *k = &S->k[i];
        if (k->used != t) {
            if (k->good < 12 || t - k->seen > 3600 || (k->id && here[k->id & 255] == k->id)) continue;
            float c[3]; put(cam, k->c, c);
            /* all of the thing it belongs to is in the picture, but the game shows none of it: it is gone */
            float big = k->size > m->body * 4 ? m->body * 4 : k->size; if (big < k->r) big = k->r;
            if (m->roll[2] > 0) { float a = c[2] / m->roll[2], y = (c[1] + m->roll[2]) * cosf(a) + m->roll[0], z = (c[1] + m->roll[2]) * sinf(a) + m->roll[1]; c[1] = y; c[2] = z; }
            if ((-c[2] * m->wide_ - fabsf(c[0])) * ew > big && (-c[2] * m->high_ - fabsf(c[1])) * eh > big && ++k->gone > 3) { if (k->id) left_[k->id & 255] = k->id, some = 1; continue; }
        }
        if (n != i) S->k[n] = *k;
        n++;
    }
    S->n = n;
    if (some) { n = 0; for (u32 i = 0; i < S->n; i++) { const Kept *k = &S->k[i]; if (k->used == t || !k->id || left_[k->id & 255] != k->id) S->k[n++] = *k; } S->n = n; }
    for (u32 i = 0; i < n; i++) {
        Kept *k = &S->k[i];
        if (k->tex) k->tex->keep = m->frame;
        if (k->used == t || k->want) continue;
        KeepRun *big = m->nkr ? &kr[m->nkr - 1] : 0;
        if (!big || big->tex != k->tex || big->wrap != k->wrap) { big = &kr[m->nkr++]; *big = (KeepRun){k->tex, m->nkv, 0, k->wrap}; }
        for (u32 v = 0; v + 2 < k->n; v++) for (u32 c = 0; c < 3; c++) {
            u32 x = c ? v + c : 0; KeepVtx *o = &kv[m->nkv++];
            put(cam, k->p[x], o->p); o->uv[0] = k->uv[x][0]; o->uv[1] = k->uv[x][1];
        }
        big->count = m->nkv - big->first;
    }
    m->kv = kv; m->kr = kr;
    for (u32 i = 0; i < g->npoly; i++) m->nyoung += young_[i] != 0;
    return young_;
}
