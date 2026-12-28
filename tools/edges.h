/* edges: what comes into the picture, or goes out of it, all at once, anywhere in it. `audit` sees that near the DS's old borders alone; here it is asked of
 * every shape, small ones far off too, and of the shadow of what stands outside. Part of play.c.
 *
 * The shapes of two pictures of the game's 3D are painted into a small depth buffer, each pixel with the shape that is seen there, and each shape is looked
 * for in the other picture, where it was or near it, outside the display too. Those that are not found are new (or gone), and what counts is how many
 * pixels show them: what comes in at the display's edge as the camera turns is found in the picture before, beside the display, and what comes behind
 * a house shows no pixel.
 * Shadows: from a pixel towards the sun, does it meet a shape whose shadow has only just begun (MeshRun.young) and none that was there? */
enum { EW = 320, EH = 180, EP = GEO_POLYS };
typedef struct { const void *tex; float x, y, r, u, d; u8 ok, in; } Shape_;            /* place and half its size in DS pixels, how far away */
typedef struct { Shape_ s[EP]; u16 top[EW * EH]; float z[EW * EH]; u32 n; } Seen_;    /* top: which shape a pixel shows, 0xFFFF none */
typedef struct { float x, y, z, w, s, t; } Pt_;
static void raster(Seen_ *S, u32 id, const Pt_ *p, int n, const HdTex *t, u32 wrap, float ext, int solid) {
    for (int k = 1; k + 1 < n; k++) {
        const Pt_ *q[3] = {&p[0], &p[k], &p[k + 1]}; float X[3], Y[3], Z[3], W[3];
        for (int i = 0; i < 3; i++) { W[i] = 1 / q[i]->w; X[i] = (128 * q[i]->x * W[i] + ext) * EW / (2 * ext); Y[i] = (96 - 96 * q[i]->y * W[i]) * EH / 192; Z[i] = q[i]->z * W[i]; }
        const float area = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
        if (fabsf(area) < 1e-6f) continue;
        int x0 = (int)fmaxf(0, floorf(fminf(X[0], fminf(X[1], X[2])))), x1 = (int)fminf(EW - 1, fmaxf(X[0], fmaxf(X[1], X[2]))), y0 = (int)fmaxf(0, floorf(fminf(Y[0], fminf(Y[1], Y[2])))), y1 = (int)fminf(EH - 1, fmaxf(Y[0], fmaxf(Y[1], Y[2])));
        for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
            const float px_ = (float)x + .5f, py = (float)y + .5f;
            const float b = ((px_ - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (py - Y[0])) / area, c = ((X[1] - X[0]) * (py - Y[0]) - (px_ - X[0]) * (Y[1] - Y[0])) / area, a = 1 - b - c;
            if (a < 0 || b < 0 || c < 0) continue;
            const float z = a * Z[0] + b * Z[1] + c * Z[2]; const int i = y * EW + x;
            if (z >= S->z[i] || z < -1.01f) continue;
            if (t && t->raw && t->holes) {
                const float w = a * W[0] + b * W[1] + c * W[2]; int u = (int)floorf((a * q[0]->s * W[0] + b * q[1]->s * W[1] + c * q[2]->s * W[2]) / w / 16), v = (int)floorf((a * q[0]->t * W[0] + b * q[1]->t * W[1] + c * q[2]->t * W[2]) / w / 16);
                const int tw = (int)t->w, th = (int)t->h;
                if (wrap & 1) { if ((wrap & 4) && (u & tw)) u = ~u; u &= tw - 1; } else u = u < 0 ? 0 : u >= tw ? tw - 1 : u;
                if (wrap & 2) { if ((wrap & 8) && (v & th)) v = ~v; v &= th - 1; } else v = v < 0 ? 0 : v >= th ? th - 1 : v;
                if (!(t->raw[v * tw + u] >> 24)) continue;
            }
            if (solid) S->z[i] = z;
            S->top[i] = (u16)id;
        }
    }
}
static void seen_read(Seen_ *S, const Geo *g, float ext) {
    S->n = g->npoly;
    for (int i = 0; i < EW * EH; i++) { S->top[i] = 0xFFFF; S->z[i] = 1.01f; }
    for (int pass = 0; pass < 2; pass++) for (u32 i = 0; i < g->npoly; i++) {
        const GeoPoly *p = &g->poly[i]; const u32 alpha = p->attr >> 16 & 31, fmt = p->tex >> 26 & 7;
        const int solid = alpha == 31 && fmt != 1 && fmt != 6; Shape_ *o = &S->s[i];
        if (solid != !pass) continue;
        Pt_ in[8], out[10]; int n = 0; float a = 1e9f, b = -1e9f, c = 1e9f, d = -1e9f, far = 0;
        for (int v = 0; v < p->n; v++) { const GeoVtx *q = &g->vtx[p->first + v]; in[v] = (Pt_){(float)q->x, (float)q->y, (float)q->z, (float)q->w, (float)q->s, (float)q->t}; far += (float)q->w / p->n; }
        for (int v = 0; v < p->n; v++) {            /* what is before the camera */
            const Pt_ *q = &in[v], *r = &in[(v + 1) % p->n]; const float near_w = 40;
            if (q->w >= near_w) out[n++] = *q;
            if ((q->w >= near_w) != (r->w >= near_w)) { const float f = (near_w - q->w) / (r->w - q->w); Pt_ m; for (int k = 0; k < 6; k++) ((float *)&m)[k] = ((const float *)q)[k] + f * (((const float *)r)[k] - ((const float *)q)[k]); out[n++] = m; }
        }
        for (int v = 0; v < n; v++) { const float x = 128 + 128 * out[v].x / out[v].w, y = 96 - 96 * out[v].y / out[v].w; a = fminf(a, x); b = fmaxf(b, x); c = fminf(c, y); d = fmaxf(d, y); }
        *o = (Shape_){g->tex[i], (a + b) / 2, (c + d) / 2, (b - a) / 2, (d - c) / 2, far, 0, n > 2 && !p->hidden && (alpha || !p->n) && (p->attr >> 4 & 3) != 3};
        if (o->in) raster(S, i, out, n, g->tex[i], p->tex >> 16 & 15, ext, solid);
    }
}
/* marks what of a is in b too. One that was behind the camera or turned away there is somewhere: hidden ones count as being there */
static void find_all(Seen_ *a, const Seen_ *b, float move) {
    for (u32 i = 0; i < a->n; i++) {
        Shape_ *p = &a->s[i]; p->ok = 0;
        if (!p->in) continue;
        for (u32 k = 0; k < b->n && !p->ok; k++) {
            const Shape_ *q = &b->s[(i + k) % b->n]; if (q->r < 0 && q->tex == p->tex) { p->ok = 1; break; }
            const float dx = fabsf(q->x - p->x), dy = fabsf(q->y - p->y);
            if (q->tex == p->tex && p->r + p->u > 150 && q->r + q->u > 60) p->ok = 1;               /* ground under the camera: how much of it is before it changes quickly */
            else if (q->tex == p->tex) { p->ok = dx < move + (p->r + p->u) / 2 && dy < move + (p->r + p->u) / 2; continue; }
            if (p->ok) continue;
            /* water and faces that move have another picture each time: the same size at the same place */
            const float size = p->r + p->u, near_ = q->d > 0 && p->d > 0 ? fmaxf(q->d / p->d, p->d / q->d) : 9;
            p->ok = near_ < 1.3f && dx < 5 + size / 12 && dy < 5 + size / 12 && fabsf(q->r - p->r) < 3 + size / 12 && fabsf(q->u - p->u) < 3 + size / 12;
        }
        /* a flat figure that shows another picture of itself: it stands on the same line at the same place, about as large, and the one it was is not there any more */
        for (u32 k = 0; k < b->n && !p->ok; k++) {
            const Shape_ *q = &b->s[k]; int still = 0;
            if (q->r <= 0 || p->r > 60 || fabsf(q->y + q->u - p->y - p->u) > 5 || fabsf(q->x - p->x) > (p->r + q->r) / 2 + 3 || fmaxf(q->u / p->u, p->u / q->u) > 1.4f) continue;
            for (u32 j = 0; j < a->n && !still; j++) still = a->s[j].tex == q->tex && fabsf(a->s[j].x - q->x) < move && fabsf(a->s[j].y - q->y) < move;
            p->ok = !still;
        }
    }
}
typedef struct { int px, x0, y0, x1, y1; float d; u32 shapes; } Pop_;       /* where, in pixels of the display 640 wide, and how far away: per cent of the farthest */
static Pop_ popped(const Seen_ *a) {
    Pop_ o = {0, EW, EH, -1, -1, 0, 0}; static float all[EW * EH]; int n = 0; double far = 0; static u8 is[EP]; memset(is, 0, sizeof is);
    for (int i = 0; i < EW * EH; i++) if (a->top[i] != 0xFFFF) {
        const Shape_ *s_ = &a->s[a->top[i]]; all[n++] = s_->d;
        if (s_->ok) continue;
        const int x = i % EW, y = i / EW; o.px++; far += s_->d; o.shapes += !is[a->top[i]]; is[a->top[i]] = 1;
        if (x < o.x0) o.x0 = x; if (x > o.x1) o.x1 = x; if (y < o.y0) o.y0 = y; if (y > o.y1) o.y1 = y;
    }
    if (!o.px) return o;
    qsort(all, (size_t)n, sizeof *all, less);
    o.d = (float)(far / o.px) * 100 / (all[n * 97 / 100] + 1); o.px *= 4; o.x0 *= 2; o.y0 *= 2; o.x1 = o.x1 * 2 + 1; o.y1 = o.y1 * 2 + 1;
    return o;
}
/* the pixels, of a display 640 wide, that only the shadow of something just come lies on; out: 1 when most of what throws it is outside the display */
static int late_shade(float ext, int *outside, Pop_ *box) {
    const Mesh *m = hdgl_mesh(); enum { GW = 128, GH = 72 }; static float z[GW * GH], at[GW * GH][3]; static u8 on[GW * GH];
    typedef struct { float a[3], e[3], f[3]; u8 is; } Tri_; static Tri_ tri[60000]; int n = 0, fresh = 0, in = 0, out = 0;
    *box = (Pop_){0, GW, GH, -1, -1, 0, 0};
    if (m->fade <= .05f) return 0;
    for (int i = 0; i < GW * GH; i++) z[i] = 1e30f;
    for (u32 r = 0; r < m->nrun; r++) {
        const MeshRun *run = &m->run[r]; const float *P = m->proj[run->proj];
        if ((run->attr >> 4 & 3) == 3) continue;
        const int cast = !run->late && !run->flat && run->seam != 1 && run->floor != 1 && run->floor != 3;
        for (u32 k = run->first; k + 2 < run->first + run->count; k += 3) {
            const float *w[3]; float X[3], Y[3], W[3]; int ok = 1;
            for (int v = 0; v < 3; v++) { const u32 id = m->idx[k + v]; const float *p = m->v[id].p; w[v] = m->f ? m->f[id] : p;
                const float cw = p[0] * P[3] + p[1] * P[7] + p[2] * P[11] + P[15]; if (cw <= 1e-3f) { ok = 0; W[v] = 0; continue; } W[v] = 1 / cw;
                X[v] = (128 * (p[0] * P[0] + p[1] * P[4] + p[2] * P[8] + P[12]) * W[v] + ext) * GW / (2 * ext); Y[v] = (.5f - .5f * (p[0] * P[1] + p[1] * P[5] + p[2] * P[9] + P[13]) * W[v]) * GH; }
            if (cast && n < 60000) { Tri_ *t = &tri[n++]; t->is = run->young && run->young <= 4; for (int c = 0; c < 3; c++) { t->a[c] = w[0][c]; t->e[c] = w[1][c] - w[0][c]; t->f[c] = w[2][c] - w[0][c]; }
                if (t->is) { fresh++; const float cx = ok ? (X[0] + X[1] + X[2]) / 3 : -1; if (cx >= 0 && cx < GW) in++; else out++; } }
            if (!ok || run->hidden || run->late || run->flat) continue;
            const float area = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]); if (fabsf(area) < 1e-6f) continue;
            const int x0 = (int)fmaxf(0, fminf(X[0], fminf(X[1], X[2]))), x1 = (int)fminf(GW - 1, fmaxf(X[0], fmaxf(X[1], X[2]))), y0 = (int)fmaxf(0, fminf(Y[0], fminf(Y[1], Y[2]))), y1 = (int)fminf(GH - 1, fmaxf(Y[0], fmaxf(Y[1], Y[2])));
            for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
                const float b = (((float)x + .5f - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * ((float)y + .5f - Y[0])) / area, c = ((X[1] - X[0]) * ((float)y + .5f - Y[0]) - ((float)x + .5f - X[0]) * (Y[1] - Y[0])) / area, a = 1 - b - c;
                if (a < 0 || b < 0 || c < 0) continue;
                const float q = a * W[0] + b * W[1] + c * W[2]; const int i = y * GW + x;
                if (1 / q >= z[i]) continue;
                z[i] = 1 / q; on[i] = run->floor != 3; for (int j = 0; j < 3; j++) at[i][j] = (a * w[0][j] * W[0] + b * w[1][j] * W[1] + c * w[2][j] * W[2]) / q;
            }
        }
    }
    *outside = out > in;
    if (!fresh) return 0;
    for (u32 k = 0; k + 2 < m->nkv && n < 60000; k += 3) { Tri_ *t = &tri[n++]; t->is = 0; for (int c = 0; c < 3; c++) { t->a[c] = m->kv[k].p[c]; t->e[c] = m->kv[k + 1].p[c] - t->a[c]; t->f[c] = m->kv[k + 2].p[c] - t->a[c]; } }
    int count = 0;
    for (int i = 0; i < GW * GH; i++) if (z[i] < 1e29f && on[i]) {
        int is = 0; const float *d = m->sun, eps = m->body * .02f;
        for (int j = 0; j < 2 * n; j++) {         /* first what has just come, then all the rest */
            const Tri_ *t = &tri[j % n]; if (t->is == (j >= n)) continue;
            if (j >= n && !is) break;
            const float hx = d[1] * t->f[2] - d[2] * t->f[1], hy = d[2] * t->f[0] - d[0] * t->f[2], hz = d[0] * t->f[1] - d[1] * t->f[0], det = t->e[0] * hx + t->e[1] * hy + t->e[2] * hz; if (fabsf(det) < 1e-12f) continue;
            const float sx = at[i][0] - t->a[0], sy = at[i][1] - t->a[1], sz = at[i][2] - t->a[2], u = (sx * hx + sy * hy + sz * hz) / det; if (u < 0 || u > 1) continue;
            const float qx = sy * t->e[2] - sz * t->e[1], qy = sz * t->e[0] - sx * t->e[2], qz = sx * t->e[1] - sy * t->e[0], v = (d[0] * qx + d[1] * qy + d[2] * qz) / det; if (v < 0 || u + v > 1) continue;
            if ((t->f[0] * qx + t->f[1] * qy + t->f[2] * qz) / det <= eps) continue;
            if (j < n) { is = 1; j = n - 1; } else { is = 2; break; }
        }
        if (is == 1) { count++; const int x = i % GW, y = i / GW; if (x < box->x0) box->x0 = x; if (x > box->x1) box->x1 = x; if (y < box->y0) box->y0 = y; if (y > box->y1) box->y1 = y; }
    }
    box->x0 *= 5; box->y0 *= 5; box->x1 = box->x1 * 5 + 4; box->y1 = box->y1 * 5 + 4; box->px = count * 25; box->shapes = (u32)fresh;
    return box->px;
}
enum { E_BORN, E_GONE, E_SHADE, E_N };
/* the same, by where it is in the picture: an eighth of its width at each side, whose uppermost and lowest quarters are the corners, the uppermost eighth between them, and the rest */
enum { P_LEFT, P_RIGHT, P_UP, P_LOW, P_TOP, P_IN, P_N };
static int place(int x, int y) { return x < EW / 8 || x >= EW - EW / 8 ? y < EH / 4 ? P_UP : y >= EH - EH / 4 ? P_LOW : x < EW / 2 ? P_LEFT : P_RIGHT : y < EH / 8 ? P_TOP : P_IN; }
static void by_place(const Seen_ *a, int to[P_N]) { memset(to, 0, P_N * sizeof *to); for (int i = 0; i < EW * EH; i++) if (a->top[i] != 0xFFFF && !a->s[a->top[i]].ok) to[place(i % EW, i / EW)] += 4; }
/* sprites beside the DS's screen or over its left or right edge that come or go though none was near there before (or is after): how many pixels, on the left and on the right */
typedef struct { int n; struct { s16 x, y, w, h; u16 tile; } s[128]; } Row_;
static void row_read(Row_ *r, int e, float ext) {
    static const u8 ow[3][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}}, oh[3][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}};
    r->n = 0; if (!(s->io[0][e * 0x1000 + 1] >> 4 & 1)) return;
    for (int i = 0; i < 128; i++) {
        u16 q[3]; memcpy(q, s->oam + e * 0x400 + i * 8, 6); if ((q[0] & 0x300) == 0x200 || q[0] >> 14 == 3) continue;
        const int big = (q[0] & 0x300) == 0x300, w = ow[q[0] >> 14][q[1] >> 14] << big, hh = oh[q[0] >> 14][q[1] >> 14] << big; int x = q[1] & 511, y = q[0] & 255; if (x >= 304) x -= 512; if (y >= 192) y -= 256;
        if (y + hh <= 0 || (float)(x + w) <= 128 - ext || (float)x >= 128 + ext) continue;
        r->s[r->n].x = (s16)x; r->s[r->n].y = (s16)y; r->s[r->n].w = (s16)w; r->s[r->n].tile = q[2] & 1023; r->s[r->n++].h = (s16)hh;
    }
}
static void row_new(const Row_ *a, const Row_ *b, int to[2], float ext, const char *what) {
    for (int i = 0; i < a->n; i++) {
        const int x = a->s[i].x, y = a->s[i].y, w = a->s[i].w, hh = a->s[i].h; int ok = x >= 0 && x + w <= 256;
        for (int k = 0; k < b->n && !ok; k++) ok = abs(b->s[k].x + b->s[k].w / 2 - x - w / 2) <= 20 && abs(b->s[k].y + b->s[k].h / 2 - y - hh / 2) <= 20;
        const float l = fmaxf((float)x, 128 - ext), r = fminf((float)(x + w), 128 + ext);
        if (ok || r - l <= 3) continue;                                    /* one that shows a few columns has only just come in, as it should */
        to[x > 128] += (int)(r - l) * hh; printf("  @%u sprite %s at %d,%d, %d x %d, tile %x\n", s->frame, what, x, y, w, hh, a->s[i].tile);
    }
}
static int sum_place[E_N][P_N], sum_row[2][2], sum_pics;
static void edges(int frames, const char *prefix, int least) {
    static Seen_ S[2]; static const char *const name[E_N] = {"born", "gone", "shade"}; static u32 *old; static struct { int v, at; Pop_ p; u32 *a, *b; } top[E_N][3];
    int n = 0, cur = 0, count[E_N] = {0}, pics = 0, cuts = 0; double sum[E_N] = {0}; u32 list = hires_last_list(h);
    const int k0 = side(), w = o.view[k0][0], hh = o.view[k0][1]; const float ext = 96.f * w / hh;
    if (!old) old = malloc(sizeof px / 4);
    for (int e = 0; e < E_N; e++) for (int q = 0; q < 3; q++) top[e][q].v = 0;
    for (int f = 0; f < frames; f++) {
        step(); const u32 now = hires_last_list(h);
        static Row_ rows_[2][2]; static int turn, last; turn = !turn;
        for (int k = 0; k < 2; k++) if (o.view[k][0] * 3 > o.view[k][1] * 4 && hd_side_to[k] == 0) { const int e = (s->powcnt1 >> 15 & 1) == (unsigned)k; const float x = 96.f * o.view[k][0] / o.view[k][1]; row_read(&rows_[turn][k], e, x); if (last && f) { row_new(&rows_[turn][k], &rows_[!turn][k], sum_row[0], x, "comes"); row_new(&rows_[!turn][k], &rows_[turn][k], sum_row[1], x, "goes"); } } else rows_[turn][k].n = 0;
        last = 1;
        if (!now) { draw(due); sum_pics++; pics++; }          /* a game in 2D: the sprites alone */
        if (!now || now == list) continue;
        list = now; draw(due); const int k = side(); if (k != k0) continue;
        paint(k); pics++;
        const Geo *g = hires_last_geo(h); Seen_ *A = &S[cur], *B = &S[!cur];
        seen_read(A, g, ext);
        if (n) {
            Pop_ p[E_N]; int out = 0, miss = 0, v[E_N];
            find_all(A, B, 14); find_all(B, A, 14); p[0] = popped(A); p[1] = popped(B); late_shade(ext, &out, &p[2]);
            for (u32 i = 0; i < A->n; i++) miss += A->s[i].in && !A->s[i].ok;
            for (int e = 0; e < E_N; e++) v[e] = p[e].px;
            if (miss * 2 > (int)A->n || v[0] > w * hh / 2) { cuts++; v[0] = v[1] = v[2] = 0; }        /* another place */
            sum_pics++;
            for (int e = 0; e < E_N; e++) if (v[e] >= least) {
                if (e < 2) { int to[P_N]; by_place(e ? B : A, to); for (int j = 0; j < P_N; j++) sum_place[e][j] += to[j]; } else sum_place[e][place((p[e].x0 + p[e].x1) / 4, (p[e].y0 + p[e].y1) / 4)] += v[e];
                count[e]++; sum[e] += v[e];
                printf("  @%u %s %d px at %d,%d to %d,%d, %s%.0f%%, %u shapes\n", s->frame, name[e], v[e], p[e].x0, p[e].y0, p[e].x1, p[e].y1, e == 2 ? out ? "from outside " : "from inside " : "far ", p[e].d, p[e].shapes);
                int at = 0; for (int q = 1; q < 3; q++) if (top[e][q].v < top[e][at].v) at = q;
                if (v[e] <= top[e][at].v) continue;
                top[e][at].v = v[e]; top[e][at].at = (int)s->frame; top[e][at].p = p[e]; if (!top[e][at].a) { top[e][at].a = malloc(sizeof px / 4); top[e][at].b = malloc(sizeof px / 4); }
                memcpy(top[e][at].a, old, (size_t)(w * hh) * 4); memcpy(top[e][at].b, px, (size_t)(w * hh) * 4);
            }
        }
        memcpy(old, px, (size_t)(w * hh) * 4); n++; cur = !cur;
    }
    printf("edges %s: %d pictures to @%u, %d cuts;", prefix, pics, s->frame, cuts);
    for (int e = 0; e < E_N; e++) printf(" %s %d (%.0f px)", name[e], count[e], sum[e]);
    printf("\n");
    for (int e = 0; e < E_N; e++) for (int q = 0; q < 3; q++) if (top[e][q].v) {         /* the picture before, and this one, one above the other, with a frame round it */
        char f[600]; static u32 two[1024 * 2048]; Pop_ *p = &top[e][q].p; if (w * hh * 2 > 1024 * 2048) break;
        for (int y = p->y0 - 3; y <= p->y1 + 3; y++) for (int x = p->x0 - 3; x <= p->x1 + 3; x++) if (x >= 0 && y >= 0 && x < w && y < hh && (y == p->y0 - 3 || y == p->y1 + 3 || x == p->x0 - 3 || x == p->x1 + 3)) top[e][q].a[y * w + x] = top[e][q].b[y * w + x] = 0xFF0000FFu;
        memcpy(two, top[e][q].a, (size_t)(w * hh) * 4); memcpy(two + w * hh, top[e][q].b, (size_t)(w * hh) * 4);
        snprintf(f, sizeof f, "%s_%s%d.png", prefix, name[e], q); png_write(f, two, (u32)w, (u32)hh * 2); printf("  %s %d @%d: %s\n", name[e], top[e][q].v, top[e][q].at, f);
    }
}
