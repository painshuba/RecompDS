/* gaps: what is missing at a moment though the camera already (or still) looks there. `edges` compares places in the picture, and takes a camera that turns fast for things that
 * come and go; here the camera's way from one picture to the next is found first, from the corners of what is in both, and each shape that only one of the two has is painted
 * into the other, where it would have stood, behind what is before it there. The pixels it would have shown are counted. Works between the game's own lists and, with
 * `set smooth 60`, from each picture shown to the next. Part of play.c, after edges.h. */
typedef struct { float e[8][3], mid[3], size, r[8]; int n, usable; u32 key; } Eye_;       /* corners as the camera sees them: across, up, far, in one unit */
/* a room behind a door has a projection for just its piece of the screen: all in the one of the picture */
static void one_view(Geo *g) {
    int most[GEO_PROJ] = {0}, top = -1; for (u32 i = 0; i < g->npoly; i++) if (g->poly[i].proj < GEO_PROJ && (g->poly[i].viewport & 0xFFFF) == 0 && g->poly[i].viewport >> 16 == 0xBFFF && (++most[g->poly[i].proj], top < 0 || most[g->poly[i].proj] > most[top])) top = g->poly[i].proj;
    if (top < 0) return;
    const s32 *M = g->proj[top];
    for (u32 i = 0; i < g->npoly; i++) { GeoPoly *p = &g->poly[i]; const s32 *Q = p->proj < GEO_PROJ ? g->proj[p->proj] : 0; if (!Q || (p->viewport & 0xFFFF) == 0 && p->viewport >> 16 == 0xBFFF || !Q[0] || !Q[5] || !Q[11]) continue;
        for (int v = 0; v < p->n; v++) { GeoVtx *c = &g->vtx[p->first + v]; const double z = (double)c->w / Q[11], x = ((double)c->x - z * Q[8]) / Q[0], y = ((double)c->y - z * Q[9]) / Q[5]; c->x = (s32)(x * M[0] + z * M[8]); c->y = (s32)(y * M[5] + z * M[9]); c->w = (s32)(z * M[11]); c->z = (s32)(z * M[10]) + M[14]; }
        p->proj = (u8)top; p->viewport = 0xBFFF0000u; }
}
static void eye_read(Eye_ *o, const Geo *g, float *za, float *zb) {
    int most[GEO_PROJ] = {0}, top = 0;
    for (u32 i = 0; i < g->npoly; i++) if (g->poly[i].proj < GEO_PROJ && ++most[g->poly[i].proj] > most[top]) top = g->poly[i].proj;
    const s32 *P = g->proj[top]; *za = P[11] ? (float)P[10] / (float)-P[11] : 0; *zb = P[11] ? (float)P[14] * 4096 / (float)-P[11] : 0;
    for (u32 i = 0; i < g->npoly; i++) {
        const GeoPoly *p = &g->poly[i]; Eye_ *q = &o[i]; q->usable = 0; q->n = p->n; if (p->proj >= GEO_PROJ || p->wide || p->n > 8) continue;
        const s32 *M = g->proj[p->proj]; if (!M[0] || !M[5] || !M[11]) continue;
        q->usable = 1; q->mid[0] = q->mid[1] = q->mid[2] = 0; u32 k = p->n * 7919u ^ (u32)((uintptr_t)g->tex[i] >> 4);
        for (int v = 0; v < p->n; v++) { const GeoVtx *c = &g->vtx[p->first + v]; q->e[v][0] = (float)c->x * 4096 / (float)M[0]; q->e[v][1] = (float)c->y * 4096 / (float)M[5]; q->e[v][2] = (float)c->w * 4096 / (float)-M[11];
            for (int j = 0; j < 3; j++) q->mid[j] += q->e[v][j] / p->n; k = k * 31 + (u32)(c->s - g->vtx[p->first].s) * 13 + (u32)(c->t - g->vtx[p->first].t); }
        q->key = k; q->size = 0; for (int v = 0; v < p->n; v++) for (int j = 0; j < 3; j++) q->size = fmaxf(q->size, fabsf(q->e[v][j] - q->mid[j]));
        for (int v = 0; v < p->n; v++) { float d = 0; for (int j = 0; j < 3; j++) d += (q->e[v][j] - q->mid[j]) * (q->e[v][j] - q->mid[j]); q->r[v] = sqrtf(d); }
    }
}
static int alike(const Eye_ *a, const Eye_ *b) { if (a->key != b->key || a->n != b->n) return 0; for (int v = 0; v < a->n; v++) if (fabsf(a->r[v] - b->r[v]) > a->size * .02f + 3) return 0; return 1; }      /* the same form, however turned */
static void to_there(const float m[3][4], const float *p, float *o) { for (int r = 0; r < 3; r++) o[r] = m[r][0] * p[0] + m[r][1] * p[1] + m[r][2] * p[2] + m[r][3]; }
/* the turn and the move most agree on: from what has only one partner; by turns, what is off counts for less */
static int camera_went(const Eye_ *a, u32 na, const Eye_ *b, u32 nb, float m[3][4], const Geo *ga, const Geo *gb) {
    static struct { const Eye_ *a, *b; float w; int ma, mb; } s_[EP]; int n = 0; static s16 head[4096], next[EP]; memset(head, -1, sizeof head);
    for (u32 i = 0; i < nb; i++) if (b[i].usable) { const u32 k = b[i].key * 2654435761u >> 20; next[i] = head[k]; head[k] = (s16)i; }
    static u8 twice_[EP]; memset(twice_, 0, sizeof twice_);
    static s16 ha[4096], xa[EP]; memset(ha, -1, sizeof ha); for (u32 i = 0; i < na; i++) if (a[i].usable) { const u32 k = a[i].key * 2654435761u >> 20; for (int j = ha[k]; j >= 0; j = xa[j]) if (alike(&a[j], &a[i])) twice_[i] = twice_[j] = 1; xa[i] = ha[k]; ha[k] = (s16)i; }
    for (u32 i = 0; i < na; i++) if (a[i].usable && !twice_[i] && a[i].size > 4) { int f = -1, many = 0; for (int j = head[a[i].key * 2654435761u >> 20]; j >= 0; j = next[j]) if (alike(&b[j], &a[i])) { f = j; many++; } if (many == 1) { s_[n].ma = ga->poly[i].mtx; s_[n].mb = gb->poly[f].mtx; s_[n].a = &a[i]; s_[n++].b = &b[f]; } }
    if (getenv("GAPS")) fprintf(stderr, "pairs %d of %u %u", n, na, nb);
    if (n < 6) return 0;
    /* the way of each matrix from one picture to the next: the one most agree with is the camera's */
    static struct { int a, b; } done[256]; int nd = 0; double top = -1;
    for (int i = 0; i < n && nd < 256; i++) {
        int k = 0; while (k < nd && (done[k].a != s_[i].ma || done[k].b != s_[i].mb)) k++;
        if (k < nd) continue;
        done[nd].a = s_[i].ma; done[nd++].b = s_[i].mb;
        const s32 *A = ga->mtx[s_[i].ma], *B = gb->mtx[s_[i].mb]; double q[12], v[9], t[3][4];
        for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) q[r * 3 + c] = A[r * 4 + c] / 4096.;
        const double c0 = q[4] * q[8] - q[5] * q[7], c1 = q[5] * q[6] - q[3] * q[8], c2 = q[3] * q[7] - q[4] * q[6], det = q[0] * c0 + q[1] * c1 + q[2] * c2; if (fabs(det) < 1e-9) continue;
        v[0] = c0 / det; v[1] = (q[2] * q[7] - q[1] * q[8]) / det; v[2] = (q[1] * q[5] - q[2] * q[4]) / det; v[3] = c1 / det; v[4] = (q[0] * q[8] - q[2] * q[6]) / det; v[5] = (q[2] * q[3] - q[0] * q[5]) / det; v[6] = c2 / det; v[7] = (q[1] * q[6] - q[0] * q[7]) / det; v[8] = (q[0] * q[4] - q[1] * q[3]) / det;
        for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) { t[c][r] = 0; for (int j = 0; j < 3; j++) t[c][r] += v[r * 3 + j] * B[j * 4 + c] / 4096.; }
        for (int c = 0; c < 3; c++) { t[c][3] = B[12 + c]; for (int r = 0; r < 3; r++) t[c][3] -= A[12 + r] * t[c][r]; }
        for (int r = 0; r < 4; r++) { t[2][r] = -t[2][r]; if (r < 3) t[r][2] = -t[r][2]; }           /* far is before the camera */
        float x[3][4]; for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++) x[r][c] = (float)t[r][c];
        double g = 0; for (int e = 0; e < n; e++) { float to[3], d = 0; to_there(x, s_[e].a->mid, to); for (int j = 0; j < 3; j++) d += fabsf(to[j] - s_[e].b->mid[j]); const float far = fabsf(s_[e].b->mid[2]) + 512; if (d < .01f * far) g += s_[e].a->size / far; }
        if (g > top) top = g, memcpy(m, x, sizeof x);
    }
    if (top < 0) return 0;
    double good = 0, all = 0; for (int i = 0; i < n; i++) { float to[3], d = 0; to_there(m, s_[i].a->mid, to); for (int j = 0; j < 3; j++) d += fabsf(to[j] - s_[i].b->mid[j]); const float far = fabsf(s_[i].b->mid[2]) + 512, is = s_[i].a->size / far; all += is; good += d < .02f * far ? is : 0; }
    if (getenv("GAPS")) fprintf(stderr, " good %.2f move %.0f %.0f %.0f turn %.3f\n", good / all, m[0][3], m[1][3], m[2][3], m[0][2]);
    return good * 4 > all;
}
/* the pixels that what only `a` has would show in b's picture. to: by place; mark: which pixels, for the report */
static int misses(const Eye_ *ea, const Seen_ *a, const Geo *ga, const Eye_ *eb, Seen_ *b, const Geo *gb, float m[3][4], float za, float zb, float ext, int to[P_N], Pop_ *box, u8 *mark) {
    static u8 used[EP], lack[EP]; static s16 head[4096], next[EP]; memset(head, -1, sizeof head); memset(used, 0, sizeof used); memset(to, 0, P_N * sizeof *to);
    #define HT_(t) ((u32)((uintptr_t)(t) >> 4) * 2654435761u >> 20)
    for (u32 i = 0; i < b->n; i++) if (eb[i].usable) { const u32 k = HT_(gb->tex[i]); next[i] = head[k]; head[k] = (s16)i; }
    static float at[EP][3];
    for (int pass = 0; pass < 2; pass++) for (u32 i = 0; i < a->n; i++) {
        if (!pass) { lack[i] = 0; if (!ea[i].usable) continue; lack[i] = 1; to_there(m, ea[i].mid, at[i]); }
        if (!lack[i]) continue;
        int f = -1; float best = 1e30f;
        for (int j = head[HT_(ga->tex[i])]; j >= 0; j = next[j]) if (gb->tex[j] == ga->tex[i] && !used[j]) {
            const float far = fabsf(at[i][2]) + 256, size = fmaxf(ea[i].size, eb[j].size); float d = 0, d2 = 0; for (int k = 0; k < 3; k++) { const float x = eb[j].mid[k]; d = fmaxf(d, fabsf(at[i][k] - x)); d2 = fmaxf(d2, fabsf(ea[i].mid[k] - x)); }
            if (pass) d = fminf(d, d2);                   /* or it goes with the camera, or walks */
            else if (eb[j].n != ea[i].n) continue;
            if (d < best && d < (pass ? .06f * far + size : .012f * far + size * .1f)) best = d, f = j;
        }
        if (f >= 0) { if (!pass) used[f] = 1; lack[i] = 0; }
    }
    #undef HT_
    static u16 keep[EW * EH]; static float z0[EW * EH]; memcpy(keep, b->top, sizeof keep); memcpy(z0, b->z, sizeof z0); memset(mark, 0, EW * EH);
    int px_ = 0; static u8 is[EP]; memset(is, 0, sizeof is); *box = (Pop_){0, EW, EH, -1, -1, 0, 0};
    for (int i = 0; i < EW * EH; i++) { const float w = zb / (b->z[i] + za); if (b->z[i] < 1) b->z[i] = zb / (w * .97f) - za; b->top[i] = 0xFFFF; }     /* in the place of what stands there it is no gap */
    for (u32 i = 0; i < a->n; i++) if (lack[i] && a->s[i].in && a->s[i].d > 0) {
        const GeoPoly *p = &ga->poly[i]; const s32 *P = gb->proj[p->proj < gb->nproj ? p->proj : 0]; Pt_ in[8], out[10]; int n = 0;
        for (int v = 0; v < p->n; v++) { float t[3]; to_there(m, ea[i].e[v], t); const GeoVtx *c = &ga->vtx[p->first + v]; in[v] = (Pt_){t[0] * (float)P[0] / 4096, t[1] * (float)P[5] / 4096, (float)P[14] - t[2] * (float)P[10] / 4096, t[2] * (float)-P[11] / 4096, (float)c->s, (float)c->t}; }
        for (int v = 0; v < p->n; v++) { const Pt_ *q = &in[v], *r = &in[(v + 1) % p->n]; if (q->w >= 40) out[n++] = *q; if ((q->w >= 40) != (r->w >= 40)) { const float f = (40 - q->w) / (r->w - q->w); Pt_ x; for (int k = 0; k < 6; k++) ((float *)&x)[k] = ((const float *)q)[k] + f * (((const float *)r)[k] - ((const float *)q)[k]); out[n++] = x; } }
        if (n > 2) raster(b, i, out, n, ga->tex[i], p->tex >> 16 & 15, ext, 1);
    }
    for (int i = 0; i < EW * EH; i++) { if (b->top[i] != 0xFFFF) { const int x = i % EW, y = i / EW; mark[i] = 1; to[place(x, y)] += 4; px_ += 4; box->shapes += !is[b->top[i]]; is[b->top[i]] = 1; box->d += a->s[b->top[i]].d;
        if (x < box->x0) box->x0 = x; if (x > box->x1) box->x1 = x; if (y < box->y0) box->y0 = y; if (y > box->y1) box->y1 = y; } }
    box->px = px_; if (px_) box->d /= (float)px_ / 4; memcpy(b->top, keep, sizeof keep); memcpy(b->z, z0, sizeof z0);
    box->x0 *= 2; box->y0 *= 2; box->x1 = box->x1 * 2 + 1; box->y1 = box->y1 * 2 + 1;
    return px_;
}
static void gaps(int frames, const char *prefix, int least) {
    static Seen_ S[2]; static Eye_ E[2][EP]; static Geo G[2]; static const char *const name[2] = {"late", "soon"}; static struct { int v, at; Pop_ p; u32 *a, *b, *c; } top[2][3]; static u32 *old;
    int n = 0, cur = 0, pics = 0, cuts = 0, count[2] = {0, 0}; double sum[2] = {0, 0}; const int k0 = side(), w = o.view[k0][0], hh = o.view[k0][1]; const float ext = 96.f * w / hh; u32 list = hires_last_list(h);
    if (!old) old = malloc(sizeof px / 4);
    for (int e = 0; e < 2; e++) for (int q = 0; q < 3; q++) top[e][q].v = 0;
    for (int f = 0; f < frames; f++) {
        step(); const u32 now = hires_last_list(h); if (!now || (now == list && !o.smooth)) continue;
        list = now; draw(due); const int k = side(); if (k != k0) continue;
        const Geo *g = hires_last_geo(h); if (!g->npoly) continue;
        paint(k); pics++; float za, zb, za0 = 0, zb0 = 0; static float lz[2][2];
        memcpy(&G[cur], g, sizeof *g); one_view(&G[cur]); g = &G[cur]; seen_read(&S[cur], g, ext); eye_read(E[cur], g, &za, &zb); lz[cur][0] = za; lz[cur][1] = zb; za0 = lz[!cur][0]; zb0 = lz[!cur][1];
        if (n) {
            float fw[3][4], bw[3][4]; Pop_ p[2]; int to[P_N], v[2] = {0, 0}, t2[2][P_N]; static u8 mark[2][EW * EH];
            if (!camera_went(E[!cur], G[!cur].npoly, E[cur], g->npoly, fw, &G[!cur], g) || !camera_went(E[cur], g->npoly, E[!cur], G[!cur].npoly, bw, g, &G[!cur])) cuts++;
            else {
                v[0] = misses(E[cur], &S[cur], g, E[!cur], &S[!cur], &G[!cur], bw, za0, zb0, ext, to, &p[0], mark[0]); memcpy(t2[0], to, sizeof to);        /* what is new now was not there in the picture before, though it would have been seen */
                v[1] = misses(E[!cur], &S[!cur], &G[!cur], E[cur], &S[cur], g, fw, za, zb, ext, to, &p[1], mark[1]); memcpy(t2[1], to, sizeof to);
                sum_pics++;
                for (int e = 0; e < 2; e++) if (v[e] >= least) {
                    for (int j = 0; j < P_N; j++) sum_place[e][j] += t2[e][j];
                    count[e]++; sum[e] += v[e];
                    printf("  @%u %s %d px at %d,%d to %d,%d, w %.0f, %u shapes, edge %d\n", s->frame, name[e], v[e], p[e].x0, p[e].y0, p[e].x1, p[e].y1, p[e].d, p[e].shapes, v[e] - t2[e][P_IN]);
                    int at = 0; for (int q = 1; q < 3; q++) if (top[e][q].v < top[e][at].v) at = q;
                    if (v[e] <= top[e][at].v || prefix[0] == '-') continue;
                    top[e][at].v = v[e]; top[e][at].at = (int)s->frame; top[e][at].p = p[e]; if (!top[e][at].a) { top[e][at].a = malloc(sizeof px / 4); top[e][at].b = malloc(sizeof px / 4); top[e][at].c = malloc(sizeof px / 4); }
                    memcpy(top[e][at].a, old, (size_t)(w * hh) * 4); memcpy(top[e][at].b, px, (size_t)(w * hh) * 4);
                    memcpy(top[e][at].c, e ? px : old, (size_t)(w * hh) * 4);
                    for (int i = 0; i < w * hh; i++) if (mark[e][(i / w) * EH / hh * EW + (i % w) * EW / w]) { top[e][at].c[i] = 0xFF0000FFu; }
                }
            }
        }
        memcpy(old, px, (size_t)(w * hh) * 4); n++; cur = !cur;
    }
    printf("gaps %s: %d pictures to @%u, %d cuts; late %d (%.0f px) soon %d (%.0f px)\n", prefix, pics, s->frame, cuts, count[0], sum[0], count[1], sum[1]);
    for (int e = 0; e < 2 && prefix[0] != '-'; e++) for (int q = 0; q < 3; q++) if (top[e][q].v) { char f[600]; static u32 two[1024 * 2048]; if (w * hh * 3 > 1024 * 2048) break;      /* the picture before and this one, and red in the one that lacks it where it should be seen */
        memcpy(two, top[e][q].a, (size_t)(w * hh) * 4); memcpy(two + w * hh, top[e][q].b, (size_t)(w * hh) * 4);
        memcpy(two + 2 * w * hh, top[e][q].c, (size_t)(w * hh) * 4); snprintf(f, sizeof f, "%s_%s%d.png", prefix, name[e], q); png_write(f, two, (u32)w, (u32)hh * 3); printf("  %s %d @%d: %s\n", name[e], top[e][q].v, top[e][q].at, f); }
}
