/* RecompDS: the high resolution picture (hires.h).
 *
 * The pixel rules (depth tests, polygon modes, translucency by polygon ID, shadows, fog, edge marking) are
 * gpu3d_render.c's; what differs is that vertices keep their fractions, that rows and columns are finer,
 * and that attributes are interpolated in floating point. There is no anti-aliasing step: more pixels do that.
 *
 * In-between frames. A game sends the same model coordinates each frame and changes the matrices, so a
 * polygon is recognised in the next frame by its model coordinates; among equal ones (trees, sprites) the
 * nearest is taken. Its clip-space corners are then moved along a straight line. Polygons without a match,
 * and scenes that change altogether, stay as the game drew them until its next frame. For the remastered picture the
 * 2D layers move as well: see moves.h. */
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include "nds.h"
#include "hires.h"
#define Geo HdGeo              /* the scene as hd_mesh.c takes it; the lists here have it by polygon */
#include "hd_int.h"
#include "hd_hud.h"
#include "learnt.h"
#undef Geo

extern u8 *vram_texslot[4], *vram_texpal[8];

#include "hires_gl.h"
#define W SCREEN_W
#define H SCREEN_H
#define NSHOT 10
#define NGEO 10
#define HPOLYS 6144
#define TEXSZ 0x80000u
#define PALSZ 0x20000u
#define PAGE 1024u
#define TEXPG (TEXSZ / PAGE)
#define PALPG (PALSZ / PAGE)

typedef struct { u32 attr, tex, pltt, view, id; u16 mtx; u8 n, shown, away, proj; HiVertex v[4]; } HPoly;      /* mtx, proj: which of the list's matrices, NOPROJ when there were too many */
#define NOPROJ 255
typedef struct {
    u32 seq;            /* 0: never filled */
    u32 first;          /* the frame that showed it first */
    u32 swap, n;
    HPoly p[HPOLYS];
    u32 nproj, nmtx; int world;         /* world: 0 nobody has looked, 1 no, 2 most of it is seen with a view */
    s32 proj[GEO_PROJ][16], mtx[GEO_MTX][16];
} Geo;

typedef struct {
    u32 frame;          /* 0: empty */
    u32 loads;          /* learnt_: since which load */
    s64 time;
    u32 geo;            /* the 3D layer's polygon list */
    int has3d;
    u8 roomy; u32 filled;       /* Cpu.roomy then, and the frame a whole map was last written in */
    u16 disp3d;
    u8 regs[0x100];
    u8 lines[H], screen[H], mbm[H], mbf[H];
    u16 hofs[H];
    u16 without[W * H], other[W * H];
    u8 kind[W * H], ea[W * H], eb[W * H];
    u32 fb[2][W * H];
    u32 texver[TEXPG], palver[PALPG];
    u8 tex[TEXSZ + 4], pal[PALSZ + 4];
    /* for the remastered picture, instead of what lines[] is about */
    int bare;                       /* fb is without the 3D layer */
    int hd, turns, side;            /* turns: see HdSnap; side: the screen with the 3D */
    int cut;                        /* from this line on the engines show on the other screen than above it; 0: they do not change, -1: more than once */
    HdRec rec[2][H][W]; HdLine line[2][H]; HdSide beside[2][H]; HdHud hud; u16 taken[H][W];
    HdTex *hdt[HPOLYS];             /* by the list's polygons */
} Shot;

/* one engine's 2D on its way between two steps of the game */
typedef struct {
    u32 at, made, after;        /* the frame it is shown instead of (0: it is not done), the one it was made in, and how much later that was */
    int lines;
    HdRec rec[H][W]; HdLine line[H]; HdSide beside[H]; u32 fb[W * H]; HdHud hud;
} Way;
#define NMID 5

typedef struct { u32 key[3]; u32 sum, psum, span; u32 *px; u32 bytes, used, place, sheet; int sw, sh, stale; } Tex;     /* sw, sh: log2 of the stored size */
#define NTEX 1024
#define TEX_BUDGET (96u << 20)

/* a polygon ready to draw: corners on the enlarged screen, attributes over w */
typedef struct { float x, y, z, iw, r, g, b, s, t; } RV;
typedef struct {
    u32 attr, id, alpha;
    int mode, mask, wire, wbuf, edge, persp;
    const u32 *tex; int shift; s32 ms, mt; int cs, ct;      /* mask, or clamp to it */
    int n, y0, y1;
    RV v[10];
    u32 rtex, rpltt, box[2];                        /* as sent, for the graphics chip */
} RP;

typedef struct { pthread_mutex_t mu; pthread_cond_t wake, done; void (*fn)(void *, int); void *arg; int jobs, next, pending, threads; } Pool;

struct Hires {
    u32 filled;                 /* the frame a level's map was last written in as a whole, as wide as the picture */
    pthread_mutex_t mu;             /* the rings and what follows up to here */
    Shot *shot[NSHOT]; Geo *geo[NGEO];
    u32 frame, seq;                 /* the last published frame and list */
    u32 ahead;                      /* the frame being made, once its 3D state is noted; 0: none */
    const Way *rd_mid[2];
    u32 rd_frame, rd_geo;           /* what hires_draw reads now: that frame, and lists from rd_geo to rd_geo + 1; 0: nothing */
    /* the machine's thread only */
    Shot *cur; Geo *build;
    u32 cur_frame, build_seq, ver, loads, before, held;     /* loads: as learnt_ had it; before: lists up to here are of the time before a state was loaded, held: frames kept back since */
    int building;
    s64 due;
    u32 texver[TEXPG], palver[PALPG];
    u8 *tex, *pal;
    int last_screen; u32 flips;
    int hd_want, sides[8], bare, needs, spare, left, all;       /* left: some of it was not drawn; spare: nobody looks at this frame's own pixels; all: they are asked for */
    Moves moves[2]; Way *mid[2][NMID], *mid_now[2], *mid_line; int mid_n[2];     /* mid_line: while a line of it is drawn */
    /* the drawing thread only */
    Pool pool;
    Tex t[NTEX]; u32 tex_bytes, tick;
    u32 sheet; int loose;                /* the chip's texture sheet the places are on; one has none */
    RP *rp; u32 nrp, crp; u64 *order; u32 corder;
    u32 *color, *pattr; float *depth;
    u32 *out[2], *soft[2], *half;
    s16 match[HPOLYS]; u32 ma, mb; int msum, mall, mevery;
    /* the camera's way between the two lists, when it is known (turned). stays: 1 stands still in the world, 2 is not in the later list, and goes that way; ref: a matrix of
     * each list that places something still; seen_by: the projections of what does; knew: of the later list, 1 stood still, 2 moved */
    u8 stays[HPOLYS], knew[HPOLYS]; float turn[3][4]; int turned, ref[2]; u32 seen_by, knew_of;
    double clock; s64 clock_at; int clock_on;
    /* what color, pattr and depth hold: nothing (geo 0), or this list drawn with this state at this size */
    Gl *gl; int gpu;                /* 0: not tried, 1: works, -1: does not */
    GlVertex *gv; u32 cgv;
    struct { u32 geo; int n, gpu, textures; u16 disp3d; u8 regs[0x100]; u32 texver[TEXPG], palver[PALPG]; } have;
    u32 last_frame, last_geo, last_mid[2]; float last_t; int last_cut; HiresOptions last_o; HiresImage last_img[2]; int fresh;
    atomic_int fps3d, pct;
    atomic_int wide;                /* half of how wide the remastered picture is, in DS pixels: over 128, what is beside the screen is noted */
    atomic_int range;               /* HdSettings.range; the rest is this thread's: how much of it is held back, for how many frames more, and what tells so */
    int back, hold; u32 lists, idle, given; float rate, best, rest;
    atomic_int wider;               /* bit by screen: which of them */
    atomic_int moving;              /* pictures between the game's own are wanted */
    atomic_int hud;                 /* a HUD goes to the display's edges */
    HudGo go[HUD_GOES]; int told, told_out; HudTouch finger;    /* mu: the pieces of the lower screen in the last picture, and how far out they are; where a finger came down */
    atomic_int across[2];           /* hires_across, in thousandths */
    atomic_int plain;               /* bit by screen: shown as the DS has it, when it has no 3D */
    atomic_int hd;                  /* the remastered picture: 0 not tried, 1 works, -1 does not */
    HdGeo *hg; u32 hg_list, hg_frame; double hd_at, hd_next; int hd_side, hd_there[2]; double hd_ms;     /* the scene put together last; when it was; the screen it was on */
};

/* ---- what was learnt, and save states (learnt.h) ----------------------------------------------- */
#define LEARNT_VERSION 1u               /* raise it when something in it changes its meaning but not its size */
typedef struct { char magic[8]; u32 version, layout, len, sum, machine; } LearntHead;    /* machine: how much of it is the machine's thread's */
/* mu: held while a picture is made. drawn: the last picture's frame; loads: how many states were loaded; got: the drawing thread's part of the last one, until the first picture after it */
static struct { pthread_mutex_t mu; u32 drawn, loads, size[2], layout; u8 *got, *last; int fresh, waits, had; } learnt_ = {.mu = PTHREAD_MUTEX_INITIALIZER, .fresh = 1};
static void learnt_all(Learnt *L, int part) { if (!part) { hud_learnt(L); gpu2d_learnt(L); } else { side_learnt(L); hdgl_learnt(L); mesh_learnt(L); scene_learnt(L); } }
u32 learnt_size(void) {
    if (!learnt_.size[0]) { learnt_.layout = 2166136261u; for (int k = 0; k < 2; k++) { Learnt L = {.layout = learnt_.layout, .way = LEARNT_COUNT}; learnt_all(&L, k); learnt_.size[k] = L.n; learnt_.layout = L.layout; } }
    return (u32)sizeof(LearntHead) + learnt_.size[0] + learnt_.size[1];
}
static u32 sum_of(const u8 *p, u32 n) { u32 h = 2166136261u; for (; n >= 4; n -= 4, p += 4) { u32 v; memcpy(&v, p, 4); h = (h ^ v) * 16777619u; h ^= h >> 15; } while (n--) h = (h ^ *p++) * 16777619u; return h; }
void learnt_write(Nds *s, u8 *out, int wait) {
    const u32 all = learnt_size(), a = learnt_.size[0], b = learnt_.size[1];
    LearntHead Z = {"TwinSeen", LEARNT_VERSION, learnt_.layout, a + b, 0, a};
    u8 *p = out + sizeof Z;
    Learnt L = {.at = p, .now = s->frame, .way = LEARNT_WRITE}; learnt_all(&L, 0);
    if (wait) pthread_mutex_lock(&learnt_.mu);
    if (wait || !pthread_mutex_trylock(&learnt_.mu)) {
        if (learnt_.fresh && learnt_.got) memcpy(p + a, learnt_.got, b);        /* loaded, and nothing drawn since */
        else if (learnt_.fresh) memset(p + a, 0, b), Z.len = 0;
        else { L = (Learnt){.at = p + a, .now = learnt_.drawn, .way = LEARNT_WRITE}; learnt_all(&L, 1); }
        if (!wait && (learnt_.last || (learnt_.last = malloc(b)))) memcpy(learnt_.last, p + a, b), learnt_.had = Z.len != 0;
        pthread_mutex_unlock(&learnt_.mu);
    } else if (learnt_.last && learnt_.had) memcpy(p + a, learnt_.last, b);
    else memset(p + a, 0, b), Z.len = 0;
    Z.sum = sum_of(p, a + b);
    memcpy(out, &Z, sizeof Z); (void)all;
}
void learnt_read(Nds *s, const u8 *in, u32 len) {
    LearntHead Z; const u32 all = learnt_size(), a = learnt_.size[0], b = learnt_.size[1]; int ok = 0;
    if (in && len == all) {
        memcpy(&Z, in, sizeof Z); in += sizeof Z;
        ok = !memcmp(Z.magic, "TwinSeen", 8) && Z.version == LEARNT_VERSION && Z.layout == learnt_.layout && Z.machine == a && (Z.len == a + b || !Z.len) && Z.sum == sum_of(in, a + b);
    }
    Learnt L = {.at = (u8 *)in, .now = s->frame, .way = ok ? LEARNT_READ : LEARNT_FORGET}; learnt_all(&L, 0);
    pthread_mutex_lock(&learnt_.mu);
    free(learnt_.got); learnt_.got = 0;
    if (ok && Z.len && (learnt_.got = malloc(b))) memcpy(learnt_.got, in + a, b);
    learnt_.fresh = 1; learnt_.loads++; learnt_.had = 0;
    pthread_mutex_unlock(&learnt_.mu);
}
/* the first picture of a frame that came after the state */
static void learnt_take(u32 frame) {
    Learnt L = {.at = learnt_.got, .now = frame - 1, .way = learnt_.got ? LEARNT_READ : LEARNT_FORGET}; learnt_all(&L, 1);
    free(learnt_.got); learnt_.got = 0; learnt_.fresh = 0;
}

/* ---- the machine's side ---------------------------------------------------------------------- */
Hires *hires_create(int threads) {
    Hires *h = calloc(1, sizeof *h);
    if (!h) return 0;
    int ok = 1;
    for (int i = 0; i < NSHOT; i++) ok &= (h->shot[i] = calloc(1, sizeof(Shot))) != 0;
    for (int i = 0; i < NGEO; i++) ok &= (h->geo[i] = calloc(1, sizeof(Geo))) != 0;
    size_t big = (size_t)W * H * HIRES_MAX * HIRES_MAX;
    ok &= (h->tex = calloc(1, TEXSZ)) != 0; ok &= (h->pal = calloc(1, PALSZ)) != 0;
    ok &= (h->color = malloc(big * 4)) != 0; ok &= (h->pattr = malloc(big * 4)) != 0; ok &= (h->depth = malloc(big * 4)) != 0;
    for (int i = 0; i < 2; i++) { ok &= (h->out[i] = calloc(big, 4)) != 0; ok &= (h->soft[i] = malloc((size_t)W * H * 16 * 4)) != 0; }
    ok &= (h->half = malloc((size_t)W * H * 4 * 4)) != 0;
    h->hd_side = 0;
    if (!ok) return 0;              /* the process is short of memory: what was taken stays taken, and the picture stays native */
    pthread_mutex_init(&h->mu, 0);
    pthread_mutex_init(&h->pool.mu, 0); pthread_cond_init(&h->pool.wake, 0); pthread_cond_init(&h->pool.done, 0);
    h->pool.threads = threads < 1 ? 1 : threads > 8 ? 8 : threads;
    h->last_screen = -1;
    return h;
}

void hires_attach(Nds *s, Hires *h) {
    if (s->hi && s->hi != h) { s->hi->cur = 0; s->hi->building = 0; }
    s->hi = h;
    if (!h) s->arm9.beside = s->arm9.roomy = 0;
}
void hires_time(Hires *h, s64 t) { h->due = t; }
void hires_remaster(Nds *s, int on) { if (s->hi) s->hi->hd_want = on && atomic_load(&s->hi->hd) >= 0; }
int hires_bare(Hires *h) { return h->bare; }
int hires_whole;                        /* for the tools: every frame is drawn in full */
void hires_all(Hires *h) { h->all = 1; }
int hires_no_need(Hires *h) {     /* nobody looks at the DS's own 3D picture; who wants one asks (hires_all) */
    int needs = h->needs;
    h->needs = 0;
    return h->hd_want && atomic_load(&h->hd) > 0 && !needs && !hires_whole && !h->all;
}
int hires_unseen(Hires *h) { h->left |= h->spare; return h->spare; }
s64 hires_began(Hires *h) { return atomic_load(&h->hd) > 0 ? hdgl_began() : 0; }
float hires_across(Hires *h, int i) { int k = atomic_load(&h->across[i & 1]); return k > 1000 ? (float)k / 1000 : 1; }
int hires_remastered(Hires *h) { return atomic_load(&h->hd); }

void hires_polygon(Hires *h, const HiVertex *v, int n, u32 id, u32 attr, u32 tex, u32 pltt, u32 view, int shown, const s32 *proj, const s32 *pos) {
    Geo *g = h->build;
    if (!h->building || g->n >= HPOLYS) return;
    HPoly *p = &g->p[g->n++];
    p->attr = attr; p->tex = tex; p->pltt = pltt; p->view = view; p->id = id; p->n = (u8)n; p->shown = shown == 1; p->away = shown == 2; p->proj = NOPROJ; p->mtx = 0;
    if (h->hd_want) {
        u32 k = g->nproj, m = g->nmtx, near = m > 32 ? m - 32 : 0;
        while (k && memcmp(g->proj[k - 1], proj, sizeof g->proj[0])) k--;
        if (k) k--; else if (g->nproj == GEO_PROJ) k = NOPROJ; else { k = g->nproj++; memcpy(g->proj[k], proj, sizeof g->proj[0]); }
        while (m > near && memcmp(g->mtx[m - 1], pos, sizeof g->mtx[0])) m--;
        if (m > near) m--; else { m = g->nmtx < GEO_MTX ? g->nmtx++ : GEO_MTX - 1; memcpy(g->mtx[m], pos, sizeof g->mtx[0]); }
        p->proj = (u8)k; p->mtx = (u16)m;
    }
    memcpy(p->v, v, sizeof *v * (size_t)n);
}

void hires_swap(Nds *s, u32 bits) {
    Hires *h = s->hi;
    pthread_mutex_lock(&h->mu);
    if (h->building) { h->build->swap = bits; h->build->first = 0; h->build->seq = h->build_seq; h->seq = h->build_seq; }
    u32 next = ++h->build_seq;
    Geo *g = h->geo[next % NGEO];
    /* a slow reader may still have the oldest list: this one is then not noted */
    h->building = !(h->rd_geo && (g->seq == h->rd_geo || g->seq == h->rd_geo + 1));
    if (h->building) { g->seq = 0; g->n = g->nproj = g->nmtx = 0; g->world = 0; h->build = g; }
    pthread_mutex_unlock(&h->mu);
}

static void pages(u8 *mine, u32 *ver, u32 *v, const u8 *src, u32 off, u32 len) {
    static const u8 zero[PAGE];
    for (u32 o = 0; o < len; o += PAGE) {
        const u8 *p = src ? src + o : zero;
        if (memcmp(mine + off + o, p, PAGE)) { memcpy(mine + off + o, p, PAGE); ver[(off + o) / PAGE] = ++*v; }
    }
}

void hires_shown(Nds *s) {
    Hires *h = s->hi;
    Shot *c = h->cur;
    h->bare = h->left; h->left = 0;
    if (c && c->hd) for (int y = 0; y < H; y++) { h->bare |= c->line[0][y].blind == 1; h->needs |= c->line[0][y].blind == 2; }
    if (c) {
        c->bare = h->bare;
        memcpy(c->fb, s->fb, sizeof c->fb);
        c->time = h->due;
        /* a game with 3D on both screens draws them in turn and shows a copy on the other: sharpening every
         * second frame would flicker, so such frames stay as they are */
        int scr = -1;
        if (c->hd) {
            int n3 = 0, *side = h->sides;       /* which screen had the 3D lately, 1 or 2 */
            c->cut = 0;
            for (int y = 1; y < H; y++) if (c->line[0][y].screen != c->line[0][y - 1].screen) c->cut = c->cut ? -1 : y;
            for (int y = 0; y < H; y++) if (c->line[0][y].is3d) { n3++; if (scr < 0) scr = c->line[0][y].screen; }
            if (scr >= 0 && c->cut) scr = atomic_load(&h->wider) == 2;         /* on both: one scene does for them, the wider one */
            for (int i = 7; i; i--) side[i] = side[i - 1];
            side[0] = c->geo && n3 > H / 2 ? 1 + (c->cut ? scr : c->line[0][H / 2].screen) : 0;
            int turned = 0;             /* now and then a game takes a frame longer, and one screen has two of them: that is no end of it */
            for (int i = 0; i < 7; i++) turned += side[i] && side[i + 1] && side[i] != side[i + 1];
            c->turns = turned >= 3;
            c->side = scr;
        }
        for (int y = 0; y < H && scr < 0; y++) if (c->lines[y]) scr = c->screen[y];
        h->flips = h->flips << 1 | (scr >= 0 && h->last_screen >= 0 && scr != h->last_screen);
        if (scr >= 0) h->last_screen = scr;
        c->has3d = scr >= 0 && c->geo;
        if (!c->hd && __builtin_popcount(h->flips & 0xFF) >= 2) { memset(c->lines, 0, sizeof c->lines); c->has3d = 0; }
    }
    /* just after a state was loaded there is no 3D until the game has made its next scene: for so long the last picture stays */
    if (c && c->hd && c->side >= 0 && h->loads && h->held < 8) { if (c->geo) h->held = 8; else h->held++, c = 0; }
    if (h->cur && h->cur->hd && atomic_load(&h->moving)) for (int e = 0; e < 2; e++) moves_end(&h->moves[e]);
    pthread_mutex_lock(&h->mu);
    h->ahead = 0; h->cur = 0;
    for (int e = 0; e < 2; e++) if (h->mid_now[e]) { if (c && h->mid_now[e]->lines == H) h->mid_now[e]->at = h->cur_frame - h->mid_now[e]->after; h->mid_now[e] = 0; }
    if (c) { c->frame = h->cur_frame; h->frame = h->cur_frame; }
    pthread_mutex_unlock(&h->mu);
}

/* Load range: how far each of the limits known in a game's code (aot/widen.c) lies out, once a frame. More to draw is more work for the game's processor too, and a DS game that has none
 * to spare makes fewer pictures then: when it never waits any more and its pictures get fewer than they were a little while ago, or a list gets nearly as long as can be, one step
 * less is asked for, and after half a minute it is tried again. */
static void range_step(Nds *s, Hires *h) {
    Cpu *c = &s->arm9; const u32 lists = h->build_seq - h->lists, idle = c->idle - h->idle, given = c->given - h->given;
    h->lists = h->build_seq; h->idle = c->idle; h->given = c->given;
    h->rate += ((lists > 2 ? 2 : (float)lists) - h->rate) / 24; h->rest += ((given ? (float)idle / (float)given : 0) - h->rest) / 24;
    h->best = h->rate > h->best ? h->rate : h->best * .9995f;
    const Geo *g = h->seq ? h->geo[h->seq % NGEO] : 0;
    if (h->hold > 0) { if (!--h->hold && h->back) { h->back--; h->hold = -96; } }
    else if (h->hold < 0) h->hold++;                    /* what it does now is not known yet */
    else if (hires_range(h) > 0 && ((h->rate < h->best * .85f && h->best > .1f && h->rest < .03f) || (g && g->n > HPOLYS * 7 / 8))) { h->back++; h->hold = 1800; h->best = h->rate; }
    const int r = hires_range(h), wide = hires_reach(h) > 128, k = r < 0 ? 0 : r + wide;         /* a picture as wide as the DS's gets a step less, and with Normal nothing */
    static const u32 part[4] = {0, SIDE, 72, 96};
    c->reach = part[k]; c->steps = (u32)k; c->out_x = k ? part[k] * 3 - 96 : 0; c->out_y = k ? part[k] * 2 - 96 : 0;
}

void hires_frame(Nds *s, int drawn) {
    Hires *h = s->hi;
    Gpu3d *G = &s->g3d;
    if (h->loads != learnt_.loads) { h->loads = learnt_.loads; h->before = h->build_seq; h->held = 0; }        /* the list being made now is half the old game's, or lacks what was sent before */
    pthread_mutex_lock(&h->mu);
    u32 next = ++h->cur_frame;
    Shot *n = h->shot[next % NSHOT];
    s->arm9.beside = hires_reach(h) > 128 ? SIDE : 0;       /* sprites the game would leave out are wanted beside the screen */
    if (s->frame < 2) s->arm9.roomy = 1; else if (!s->arm9.beside && s->arm9.rows) s->arm9.roomy = 0; else if (s->arm9.rows > 24 * 40) s->arm9.roomy = 2;         /* 2: a whole map was written, all with the wide rows; 0: some of it with the DS's */
    if (s->arm9.beside && s->arm9.rows > 24 * 40) h->filled = next;
    s->arm9.rows = 0;
    range_step(s, h);
    aspect_planes(s, hires_reach(h), hires_range(h));
    h->spare = h->hd_want && atomic_load(&h->hd) > 0 && !hires_whole && !h->all; h->all = 0;
    h->cur = s->skip_next || (h->rd_frame && n->frame == h->rd_frame) ? 0 : n;
    if (h->cur) n->frame = 0;
    n = h->cur; if (n) n->roomy = (u8)s->arm9.roomy, n->filled = h->filled;
    if (n) {
        n->geo = drawn && h->seq > h->before ? h->seq : 0; n->loads = h->loads;
        if (n->geo && h->geo[n->geo % NGEO]->seq == n->geo && !h->geo[n->geo % NGEO]->first) h->geo[n->geo % NGEO]->first = next;
    }
    pthread_mutex_unlock(&h->mu);
    if (!n) return;
    memset(n->lines, 0, sizeof n->lines);
    n->hd = h->hd_want; n->turns = 0; n->side = -1;
    if (n->hd) { memset(n->line, 0, sizeof n->line); memset(n->hud.on, 0, sizeof n->hud.on); n->hud.goes = 0; }
    if (!drawn) return;
    if (!n->hd) {
    for (u32 i = 0; i < 4; i++) pages(h->tex, h->texver, &h->ver, vram_texslot[i], i * 0x20000, 0x20000);
    for (u32 i = 0; i < 8; i++) pages(h->pal, h->palver, &h->ver, vram_texpal[i], i * 0x4000, 0x4000);
    memcpy(n->tex, h->tex, TEXSZ); memcpy(n->pal, h->pal, PALSZ);
    memcpy(n->texver, h->texver, sizeof n->texver); memcpy(n->palver, h->palver, sizeof n->palver);
    } else if (G->disp3dcnt & 0x4000)          /* the remastered picture has its textures by hd_tex_find; only a rear plane's bitmap is read from here */
        for (u32 i = 2; i < 4; i++) if (vram_texslot[i]) memcpy(n->tex + i * 0x20000, vram_texslot[i], 0x20000); else memset(n->tex + i * 0x20000, 0, 0x20000);
    memcpy(n->regs, G->regs, sizeof n->regs);
    n->disp3d = G->disp3dcnt;
    if (n->hd && n->geo) {
        const Geo *g = h->geo[n->geo % NGEO];
        for (u32 i = 0; i < g->n; i++) n->hdt[i] = (G->disp3dcnt & 1) ? hd_tex_find(g->p[i].tex, g->p[i].pltt, next) : 0;
        u32 oldest = next;              /* no texture may go that a frame still kept here has */
        for (int i = 0; i < NSHOT; i++) if (h->shot[i]->frame && h->shot[i]->hd && h->shot[i]->frame < oldest) oldest = h->shot[i]->frame;
        if (h->hg_frame && h->hg_frame < oldest) oldest = h->hg_frame;
        hd_tex_trim(oldest);
    }
    pthread_mutex_lock(&h->mu);
    h->ahead = n->geo ? next : 0;
    pthread_mutex_unlock(&h->mu);
}

void hires_moves(Hires *h, int e, int y, const u8 *io, const u8 *oam, int screen, int not) {
    if (!h->cur || !h->cur->hd || !atomic_load(&h->moving)) { h->moves[e].part = 0; return; }
    moves_line(&h->moves[e], h->cur_frame, y, io, oam, screen, not);
}
const Moves *hires_part(Hires *h, int e, int y) {
    const Moves *m = &h->moves[e];
    if (!m->part) return 0;
    if (!y) {
        pthread_mutex_lock(&h->mu);
        Way **p = &h->mid[e][++h->mid_n[e] % NMID];
        if (*p && *p == h->rd_mid[e]) p = &h->mid[e][++h->mid_n[e] % NMID];
        if (*p) (*p)->at = 0;
        pthread_mutex_unlock(&h->mu);
        if (!*p && !(*p = calloc(1, sizeof **p))) return 0;
        h->mid_now[e] = *p;
        (*p)->lines = 0; (*p)->made = h->cur_frame; (*p)->after = (u32)m->frames; memset((*p)->hud.on, 0, sizeof (*p)->hud.on);
    }
    h->mid_line = h->mid_now[e];
    return h->mid_line ? m : 0;
}
void hires_no_part(Hires *h, int e) { h->moves[e].part = 0; h->mid_now[e] = h->mid_line = 0; }
u32 *hires_part_px(Hires *h, int e, int y) { (void)e; return h->mid_line->fb + y * W; }
/* That line is as the game has it. px: its own colours */
void hires_part_same(Hires *h, int e, int y, const u32 *px) {
    Way *w = h->mid_line; const Shot *c = h->cur;
    w->line[y] = c->line[e][y];
    if (c->line[e][y].unnoted) memcpy(w->fb + y * W, px, W * sizeof *px); else memcpy(w->rec[y], c->rec[e][y], sizeof w->rec[y]);
    if (hires_side(h, e, y)) w->beside[y] = c->beside[e][y];
    if (c->hud.on[y] == e + 1) { w->hud.on[y] = c->hud.on[y]; w->hud.over[y] = c->hud.over[y]; memcpy(w->hud.px[y], c->hud.px[y], sizeof w->hud.px[y]); }
    hires_parted(h);
}
void hires_parted(Hires *h) { h->mid_line->lines++; h->mid_line = 0; }

HdLine *hires_hd_line(Hires *h, int e, int y, HdRec **rec) {
    if (h->mid_line) { *rec = h->mid_line->rec[y]; return &h->mid_line->line[y]; }
    Shot *c = h->cur;
    if (!c || !c->hd) return 0;
    *rec = c->rec[e][y];
    return &c->line[e][y];
}
void hires_taken(Hires *h, int y, const u16 *px) { Shot *c = h->cur; if (c && c->hd) memcpy(c->taken[y], px, sizeof c->taken[y]); }
HdSide *hires_side(Hires *h, int e, int y) { Shot *c = h->cur; return c && c->hd && atomic_load(&h->wider) >> c->line[e][y].screen & 1 ? h->mid_line ? &h->mid_line->beside[y] : &c->beside[e][y] : 0; }        /* its line's screen is set before */
int hires_hud_screen(Hires *h) { return atomic_load(&h->wider) == 2; }           /* one of the two: the upper one, unless only the other's display is wider */
HdHud *hires_hud(Hires *h, int e, int y, int *world) {
    Shot *c = h->cur; const int screen = hires_hud_screen(h);
    if (!c || !c->hd || c->line[e][y].screen != screen || !atomic_load(&h->hud) || !(atomic_load(&h->wider) >> screen & 1)) return 0;
    if (world) {
        Geo *g = c->geo ? h->geo[c->geo % NGEO] : 0;
        if (g && !g->world) {
            u32 far = 0;
            for (u32 i = 0; i < g->n && far < 40; i++) far += g->p[i].proj != NOPROJ && g->proj[g->p[i].proj][11] != 0;
            g->world = 1 + (far >= 40);
        }
        *world = g && g->world == 2;
    }
    return h->mid_line ? &h->mid_line->hud : &c->hud;
}
void hires_touch(Hires *h, int down, int *x, int *y) { pthread_mutex_lock(&h->mu); hud_touch(&h->finger, h->go, h->told, h->told_out, down, x, y); pthread_mutex_unlock(&h->mu); }
int hires_range(Hires *h) { return h->hd_want ? atomic_load(&h->range) - (h->back < atomic_load(&h->range) ? h->back : atomic_load(&h->range) > 0 ? atomic_load(&h->range) : 0) : -1; }
int hires_reach(Hires *h) { int w = h->hd_want ? atomic_load(&h->wide) : 0; return w > 128 ? w : 128; }
int hires_hd_plain(Hires *h, int screen) { return atomic_load(&h->plain) >> screen & 1; }
const HdRec *hires_last(Hires *h, int e, int y, HdLine *l) { const Shot *c = h->shot[h->frame % NSHOT]; if (!c->hd) return 0; *l = c->line[e][y]; return c->rec[e][y]; }      /* for the tools */
u32 hires_last_list(Hires *h) { const Shot *c = h->shot[h->frame % NSHOT]; return c->has3d ? c->geo : 0; }
const HdGeo *hires_last_geo(Hires *h) { return h->hg; }
const HdSide *hires_last_side(Hires *h, int e, int y) { const Shot *c = h->shot[h->frame % NSHOT]; return c->hd && atomic_load(&h->wide) > 128 ? &c->beside[e][y] : 0; }
int hires_line(Hires *h, int y, HiLine *l) {
    Shot *c = h->cur;
    if (!c || !c->geo || c->hd) return 0;
    l->without = c->without + y * W; l->other = c->other + y * W; l->kind = c->kind + y * W; l->ea = c->ea + y * W; l->eb = c->eb + y * W;
    return 1;
}
void hires_line_done(Hires *h, int y, int screen, u32 hofs, u32 mm, u32 mf) {
    Shot *c = h->cur;
    if (!c || !c->geo || c->hd) return;
    c->lines[y] = 1; c->screen[y] = (u8)screen; c->hofs[y] = (u16)hofs; c->mbm[y] = (u8)mm; c->mbf[y] = (u8)mf;
}

/* ---- threads --------------------------------------------------------------------------------- */
static void *pool_main(void *a) {
    Pool *p = a;
    pthread_mutex_lock(&p->mu);
    for (;;) {
        while (p->next >= p->jobs) pthread_cond_wait(&p->wake, &p->mu);
        int j = p->next++;
        pthread_mutex_unlock(&p->mu); p->fn(p->arg, j); pthread_mutex_lock(&p->mu);
        if (!--p->pending) pthread_cond_signal(&p->done);
    }
    return 0;
}
static void pool_run(Pool *p, int jobs, void (*fn)(void *, int), void *arg) {
    static int started;             /* there is one Hires in a process that draws */
    while (started < p->threads - 1) {
        pthread_t t;
        if (pthread_create(&t, 0, pool_main, p)) break;
        pthread_detach(t); started++;
    }
    pthread_mutex_lock(&p->mu);
    p->fn = fn; p->arg = arg; p->next = 0; p->pending = p->jobs = jobs;
    pthread_cond_broadcast(&p->wake);
    while (p->next < p->jobs) { int j = p->next++; pthread_mutex_unlock(&p->mu); fn(arg, j); pthread_mutex_lock(&p->mu); p->pending--; }
    while (p->pending) pthread_cond_wait(&p->done, &p->mu);
    p->jobs = p->next = 0;
    pthread_mutex_unlock(&p->mu);
}

/* ---- textures, decoded once and kept while their memory does not change ------------------------ */
#define PIX(r, g, b, a) ((u32)(r) | (u32)(g) << 6 | (u32)(b) << 12 | (u32)(a) << 18)
static inline u32 x6(u32 c) { return c ? c * 2 + 1 : 0; }
static inline u32 rgb6(u32 c) { return PIX(x6(c & 31), x6(c >> 5 & 31), x6(c >> 10 & 31), 0); }
static inline u16 rd16r(const u8 *p) { u16 v; memcpy(&v, p, 2); return v; }
static inline u32 rd32r(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static inline u32 depth24(u32 d) { d &= 0x7FFF; return d * 0x200 + ((d + 1) / 0x8000) * 0x1FF; }
static u32 mix15(u32 a, u32 b, u32 wa, u32 wb, u32 div) { u32 o = 0; for (int k = 0; k < 15; k += 5) o |= (((a >> k & 31) * wa + (b >> k & 31) * wb) / div) << k; return o; }

#define T8(a) (s->tex[(a) & (TEXSZ - 1)])
#define P16(a) rd16r(s->pal + ((a) & (PALSZ - 2)))
#define OPQ (31u << 18)
static u32 texel(const Shot *s, u32 fmt, u32 base, u32 pb, u32 sw, u32 x, u32 y, int trans0) {
    u32 i = y * sw + x, v;
    switch (fmt) {
    case 1: v = T8(base + i); return rgb6(P16(pb + (v & 31) * 2)) | ((v >> 5) * 4 + (v >> 6)) << 18;
    case 2: v = T8(base + (i >> 2)) >> ((i & 3) * 2) & 3; return !v && trans0 ? 0 : rgb6(P16(pb + v * 2)) | OPQ;
    case 3: v = T8(base + (i >> 1)) >> ((i & 1) * 4) & 15; return !v && trans0 ? 0 : rgb6(P16(pb + v * 2)) | OPQ;
    case 4: v = T8(base + i); return !v && trans0 ? 0 : rgb6(P16(pb + v * 2)) | OPQ;
    case 5: {
        u32 blk = (y >> 2) * (sw >> 2) + (x >> 2), tv = T8(base + blk * 4 + (y & 3)) >> ((x & 3) * 2) & 3, slot = base >> 17 & 3;
        u32 pi = 0x20000 + (slot & 2 ? 0x10000 : 0) + ((base & 0x1FFFF) >> 1) + blk * 2;
        pi = T8(pi) | (u32)T8(pi + 1) << 8;
        u32 pa = pb + (pi & 0x3FFF) * 4, mode = pi >> 14;
        if (mode & 1) {
            u32 c0 = P16(pa), c1 = P16(pa + 2);
            if (tv < 2) return rgb6(tv ? c1 : c0) | OPQ;
            if (mode == 1) return tv == 3 ? 0 : rgb6(mix15(c0, c1, 1, 1, 2)) | OPQ;
            return rgb6(tv == 2 ? mix15(c0, c1, 5, 3, 8) : mix15(c0, c1, 3, 5, 8)) | OPQ;
        }
        return !mode && tv == 3 ? 0 : rgb6(P16(pa + tv * 2)) | OPQ;
    }
    case 6: v = T8(base + i); return rgb6(P16(pb + (v & 7) * 2)) | (v >> 3) << 18;
    default: v = T8(base + i * 2) | (u32)T8(base + i * 2 + 1) << 8; return rgb6(v) | (v & 0x8000 ? OPQ : 0);
    }
}

static u32 sum_pages(const u32 *ver, u32 n, u32 off, u32 len, u32 h) {
    if (!len) return h;
    for (u32 p = off / PAGE, e = (off + len - 1) / PAGE; p <= e; p++) h = (h ^ ver[p % n]) * 16777619u;
    return h;
}

static const Tex *texture(Hires *h, const Shot *s, u32 tex, u32 pltt) {
    u32 fmt = tex >> 26 & 7, lw = 3 + (tex >> 20 & 7), lh = 3 + (tex >> 23 & 7), sw = 1u << lw, sh = 1u << lh, base = (tex & 0xFFFF) * 8;
    u32 pb = pltt * (fmt == 2 ? 8 : 16);
    static const u8 bpp[8] = {0, 8, 2, 4, 8, 2, 8, 16};
    static const u16 pn[8] = {0, 64, 8, 32, 512, 0, 16, 0};
    int fx = (tex >> 16 & 1) && (tex >> 18 & 1), fy = (tex >> 17 & 1) && (tex >> 19 & 1);
    u32 key[3] = {(tex & 0x3FF0FFFF) | (u32)fx << 30 | (u32)fy << 31, pltt, 1};
    u32 len = sw * sh * bpp[fmt] / 8, sum = sum_pages(s->texver, TEXPG, base, len, 2166136261u), psum;
    u32 list = 0x20000 + (base >> 18 & 1 ? 0x10000 : 0) + ((base & 0x1FFFF) >> 1), span = pn[fmt];       /* list: a compressed texture's palette for each 4x4 block */
    if (fmt == 5) sum = sum_pages(s->texver, TEXPG, list, len / 2, sum);
    u32 at = (key[0] * 2654435761u ^ key[1] * 40503u) >> 22;
    Tex *t = 0, *old = 0;
    for (u32 i = 0; i < 8; i++) {
        Tex *k = &h->t[(at + i) % NTEX];
        if (k->px && !memcmp(k->key, key, sizeof key)) { t = k; break; }
        if (!old || !k->px || (old->px && k->used < old->used)) old = k;
    }
    if (t && t->sum == sum && t->psum == sum_pages(s->palver, PALPG, pb, t->span, 1)) { t->used = h->tick; return t; }
    if (fmt == 5) for (u32 k = 0; k < len / 2; k += 2) { u32 end = ((T8(list + k) | (u32)T8(list + k + 1) << 8) & 0x3FFF) * 4 + 8; if (end > span) span = end; }      /* only what it uses: others' colours move */
    psum = sum_pages(s->palver, PALPG, pb, span < PALSZ ? span : PALSZ, 1);
    if (!t) t = old;
    if (t->px && t->used == h->tick && memcmp(t->key, key, sizeof key)) return 0;       /* eight textures of one frame in one spot: this one goes without */
    u32 dw = sw << fx, dh = sh << fy, bytes = dw * dh * 4;
    if (t->bytes != bytes) {
        free(t->px); h->tex_bytes -= t->bytes; t->bytes = 0;
        t->px = malloc(bytes);
        if (!t->px) return 0;
        t->bytes = bytes; h->tex_bytes += bytes;
    }
    if (memcmp(t->key, key, sizeof key)) t->place = 0;
    memcpy(t->key, key, sizeof key);
    t->stale = 1; t->psum = psum; t->span = span < PALSZ ? span : PALSZ; t->sum = sum; t->used = h->tick; t->sw = (int)lw + fx; t->sh = (int)lh + fy;
    int tr = tex >> 29 & 1;
    for (u32 y = 0; y < sh; y++) {
        u32 *d = t->px + y * dw;
        for (u32 x = 0; x < sw; x++) d[x] = texel(s, fmt, base, pb, sw, x, y, tr);
        if (fx) for (u32 x = 0; x < sw; x++) d[sw + x] = d[sw - 1 - x];
        if (fy) memcpy(t->px + (dh - 1 - y) * dw, d, dw * 4);
    }
    return t;
}
/* the texture's place on the graphics chip's sheet, for a vertex; mirroring is left to the shader */
static u32 placed(Hires *h, const Shot *s, u32 tex, u32 pltt) {
    Tex *t = (Tex *)texture(h, s, tex & ~0xF0000u, pltt);
    if (!t) { h->loose = 1; return 0; }
    if (t->sheet != h->sheet) { t->place = 0; t->sheet = h->sheet; }
    if (!t->place || t->stale) { t->place = gl_texture(h->gl, t->px, 1 << t->sw, 1 << t->sh, t->place); t->stale = 0; }
    if (!t->place) h->loose = 1;
    return t->place;
}
static void trim(Hires *h) {
    if (h->tex_bytes <= TEX_BUDGET) return;
    for (int i = 0; i < NTEX; i++) if (h->t[i].px && h->t[i].used + 30 < h->tick) { free(h->t[i].px); h->tex_bytes -= h->t[i].bytes; memset(&h->t[i], 0, sizeof h->t[i]); }
}

/* ---- following polygons from one list to the next ---------------------------------------------- */
typedef struct { float x, y, w; } Mid;
static Mid middle(const HPoly *p) { Mid m = {0, 0, 0}; for (int i = 0; i < p->n; i++) { m.x += (float)p->v[i].x; m.y += (float)p->v[i].y; m.w += (float)p->v[i].w; } float k = 1.0f / p->n; m.x *= k; m.y *= k; m.w *= k; return m; }

#define STILL 0.012f            /* off its place by so much of its distance at most: it stands still in the world */
/* The camera's way from list a to list b, as what it does to x, y and w: the turn and the move that most of what is seen agrees on, by its size on the screen. From the pairs
 * there are: some may be wrong, and people walk, so what is far off it counts for less with each round. A turn and a move only: anything freer would have a row of posts lean
 * rather than go on by one. 0: nothing agrees. */
static Mid on_way(const float (*m)[4], const Mid *p) { return (Mid){p->x * m[0][0] + p->y * m[0][1] + p->w * m[0][2] + m[0][3], p->x * m[1][0] + p->y * m[1][1] + p->w * m[1][2] + m[1][3], p->x * m[2][0] + p->y * m[2][1] + p->w * m[2][2] + m[2][3]}; }
static float apart_by(const Mid *a, const Mid *b) { return (fabsf(a->x - b->x) + fabsf(a->y - b->y) + fabsf(a->w - b->w)) / ((fabsf(a->w) + fabsf(b->w)) * 0.5f + 1.0f); }
static float stretch(const s32 *P, int c) {     /* how much larger a projection makes x or y than w */
    double cc = 0, cw = 0, ww = 0; for (int i = 0; i < 3; i++) { const double u = P[i * 4 + c], w = P[i * 4 + 3]; cc += u * u; cw += u * w; ww += w * w; }
    return ww > 1 && cc > cw * cw / ww ? (float)sqrt((cc - cw * cw / ww) / ww) : 0;
}
static int camera_way(Hires *h, const Geo *a, const Mid *from, const Mid *to) {
    static struct { Mid p, q; float big; } s[HPOLYS]; u32 n = 0; double all = 0, unit = 0, in = 0, by[GEO_PROJ + 1] = {0}; u32 view = GEO_PROJ;
#define PROJ_OF(p) ((p)->proj == NOPROJ ? GEO_PROJ : (u32)(p)->proj)
    static float bigs[HPOLYS];
    for (u32 i = 0; i < a->n; i++) if (h->match[i] >= 0 && from[i].w > 64) {
        const HPoly *p = &a->p[i]; float big = 0;
        for (int k = 0; k < p->n; k++) big += (fabsf((float)p->v[k].x - from[i].x) + fabsf((float)p->v[k].y - from[i].y)) / from[i].w;
        by[PROJ_OF(p)] += bigs[i] = big > p->n ? 1 : big / p->n;
    }
    for (u32 k = 0; k <= GEO_PROJ; k++) if (by[k] > by[view]) view = k;
    float px = 1.3f, py = 1.7f;             /* when nobody has noted it: as most games have it. It matters only when the camera turns */
    if (view < GEO_PROJ) { px = stretch(a->proj[view], 0); py = stretch(a->proj[view], 1); }
    if (px < 1e-3f || py < 1e-3f) return 0;         /* no view: a flat picture */
    for (u32 i = 0; i < a->n; i++) if (h->match[i] >= 0 && from[i].w > 64 && PROJ_OF(&a->p[i]) == view) {
        const Mid *q = &to[h->match[i]];
        s[n].p = (Mid){from[i].x / px, from[i].y / py, from[i].w}; s[n].q = (Mid){q->x / px, q->y / py, q->w}; s[n].big = bigs[i]; all += bigs[i]; unit += from[i].w; n++;
    }
    if (n < 24 || all <= 0) return 0;
    unit /= n;
    /* Twice: from all of them, and from the plain move of one of the largest that the most agree with, as many may agree on what is wrong. */
    float best[3][4] = {{0}}, move[3] = {0, 0, 0}; double agree = -1;
    for (int from_one = 0; from_one < 2; from_one++) {
        if (from_one) {
            if (in > all * .95) break;           /* nearly all agree already */
            static u8 tried[HPOLYS], agrees[HPOLYS]; memset(tried, 0, n);
            for (u32 nt = 0; nt < 24 && nt < n; nt++) {
                float w = -1; u32 at = 0; double sum = 0;
                for (u32 i = 0; i < n; i++) if (s[i].big > w && !tried[i]) { w = s[i].big; at = i; }
                tried[at] = 1; const float d[3] = {s[at].q.x - s[at].p.x, s[at].q.y - s[at].p.y, s[at].q.w - s[at].p.w};
                for (u32 i = 0; i < n; i++) { const Mid u = {s[i].p.x + d[0], s[i].p.y + d[1], s[i].p.w + d[2]}; agrees[i] = apart_by(&u, &s[i].q) < .03f; }        /* apart from the sum, so that the processor takes several at a time */
                for (u32 i = 0; i < n; i++) if (agrees[i]) sum += s[i].big;
                if (sum > agree) { agree = sum; memcpy(move, d, sizeof move); }
            }
        }
        float m[3][4] = {{1, 0, 0, from_one ? move[0] : 0}, {0, 1, 0, from_one ? move[1] : 0}, {0, 0, 1, from_one ? move[2] : 0}};
        static const float tol[12] = {1, .4f, .2f, .1f, .07f, .05f, .03f, .02f, .012f, .008f, .006f, .006f};
        for (int turn = from_one ? 5 : 0; turn < 12; turn++) {
            double e[6][7] = {{0}};             /* three for a small turn about the camera, three for a move */
            for (u32 i = 0; i < n; i++) {
                const Mid u = on_way((const float (*)[4])m, &s[i].p); float d = apart_by(&u, &s[i].q) / tol[turn]; d = turn ? 1 + d * d : 1;
                const double w = s[i].big / (d * d) / ((double)s[i].p.w * s[i].p.w), x = u.x, y = u.y, z = u.w, U = unit;
                /* its three rows, {0, z, -y, U, 0, 0, dx}, {-z, 0, x, 0, U, 0, dy} and {y, -x, 0, 0, 0, U, dw}: each times itself, written out, as this is most of the work */
                const double dx = s[i].q.x - x, dy = s[i].q.y - y, dw = s[i].q.w - z, wx = w * x, wy = w * y, wz = w * z, wU = w * U;
                e[0][0] += wz * z; e[0][0] += wy * y; e[0][1] -= wy * x; e[0][2] -= wz * x; e[0][4] -= wz * U; e[0][5] += wy * U; e[0][6] -= wz * dy; e[0][6] += wy * dw;
                e[1][1] += wz * z; e[1][1] += wx * x; e[1][2] -= wz * y; e[1][3] += wz * U; e[1][5] -= wx * U; e[1][6] += wz * dx; e[1][6] -= wx * dw;
                e[2][2] += wy * y; e[2][2] += wx * x; e[2][3] -= wy * U; e[2][4] += wx * U; e[2][6] -= wy * dx; e[2][6] += wx * dy;
                e[3][3] += wU * U; e[3][6] += wU * dx; e[4][6] += wU * dy; e[5][6] += wU * dw;
            }
            e[4][4] = e[5][5] = e[3][3];
            double least = 0; for (int r = 0; r < 6; r++) { least += e[r][r]; for (int c = 0; c < r; c++) e[r][c] = e[c][r]; }
            for (int r = 0; r < 6; r++) e[r][r] += least * 1e-6;
            for (int r = 0; r < 6; r++) for (int q = 0; q < 6; q++) if (q != r) { const double f = e[q][r] / e[r][r]; for (int c = r; c < 7; c++) e[q][c] -= f * e[r][c]; }
            double v[6]; for (int r = 0; r < 6; r++) v[r] = e[r][6] / e[r][r];
            const double t = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]), c = cos(t), k = t > 1e-9 ? sin(t) / t : 1, l = t > 1e-9 ? (1 - c) / (t * t) : .5;
            const double rot[3][3] = {{c + l * v[0] * v[0], l * v[0] * v[1] - k * v[2], l * v[0] * v[2] + k * v[1]}, {l * v[0] * v[1] + k * v[2], c + l * v[1] * v[1], l * v[1] * v[2] - k * v[0]}, {l * v[0] * v[2] - k * v[1], l * v[1] * v[2] + k * v[0], c + l * v[2] * v[2]}};
            float o[3][4]; for (int r = 0; r < 3; r++) for (int j = 0; j < 4; j++) o[r][j] = (float)(rot[r][0] * m[0][j] + rot[r][1] * m[1][j] + rot[r][2] * m[2][j] + (j == 3 ? v[3 + r] * unit : 0));
            memcpy(m, o, sizeof m);
        }
        double sum = 0; for (u32 i = 0; i < n; i++) { const Mid u = on_way((const float (*)[4])m, &s[i].p); if (apart_by(&u, &s[i].q) < STILL) sum += s[i].big; }
        if (sum > in) { in = sum; memcpy(best, m, sizeof best); }
    }
    const float size[4] = {px, py, 1, 1}; for (int r = 0; r < 3; r++) for (int j = 0; j < 4; j++) h->turn[r][j] = best[r][j] * size[r] / size[j];
    return in > all * .4;
}
/* Equal polygons near each other, a flower's petals say, are not told apart by which is nearest once the camera turns by more than lies between them.
 * As many of them in both lists were most likely drawn in the same order: if that has them move more alike by far than the nearest do, it is right. */
static void in_order(Hires *h, const Geo *a, const Geo *b, const s16 *ha, const s16 *na, const s16 *hb, const s16 *nb, const Mid *mb, int every) {
    static u8 seen[HPOLYS]; static Mid ma[HPOLYS]; memset(seen, 0, a->n);
    for (u32 i = 0; i < a->n; i++) {
        const HPoly *p = &a->p[i]; s16 x[160], y[160]; int n = 0, m = 0, far_ = 0, gone = 0;
        if (seen[i]) continue;
        for (int j = ha[p->id >> 20]; j >= 0; j = na[j]) if (a->p[j].id == p->id && a->p[j].n == p->n && a->p[j].view == p->view) { seen[j] = 1; if (n < 160) x[n] = (s16)j; n++; }
        if (n < 2 || n > 160) continue;
        for (int j = hb[p->id >> 20]; j >= 0 && m <= n; j = nb[j]) if (b->p[j].id == p->id && b->p[j].n == p->n && b->p[j].view == p->view) { if (m < 160) y[m] = (s16)j; m++; }
        if (m != n) continue;
        for (int k = 0; k < n; k++) gone |= h->stays[x[k]] && h->match[x[k]] != y[k];
        if (gone) continue;             /* where some of them stand is known, and it is not that order: as many, but one has gone and another come */
        float apart[2] = {0, 0};
        for (int k = 0; k < n; k++) ma[x[k]] = middle(&a->p[x[k]]);
        for (int way = 0; way < 2; way++) {
            float s[3] = {0, 0, 0}, d[160][3]; int c = 0;
            for (int k = 0; k < n; k++) {
                if (!a->p[x[k]].shown && !every) continue;
                int j = way ? y[k] : h->match[x[k]]; if (j < 0) { apart[way] += 0.5f; continue; }
                const Mid *u = &ma[x[k]], *v = &mb[j]; float w = (fabsf(u->w) + fabsf(v->w)) * 0.5f + 1.0f;
                d[c][0] = (v->x - u->x) / w; d[c][1] = (v->y - u->y) / w; d[c][2] = (v->w - u->w) / w;
                if (way && fabsf(d[c][0]) + fabsf(d[c][1]) + fabsf(d[c][2]) >= 0.5f) far_ = 1;
                for (int q = 0; q < 3; q++) s[q] += d[c][q]; c++;
            }
            for (int k = 0; k < c; k++) for (int q = 0; q < 3; q++) apart[way] += fabsf(d[k][q] - s[q] / (float)c);
        }
        if (far_ || apart[1] * 2 > apart[0]) continue;
        for (int k = 0; k < n; k++) if (a->p[x[k]].shown || every) { h->msum += a->p[x[k]].shown && h->match[x[k]] < 0; h->match[x[k]] = y[k]; }
    }
}
/* What one matrix places goes together: ground just before the camera goes further in a step than counts as movement, and stood still beside the rest,
 * with a gap between them. */
static void with_rest(Hires *h, const Geo *a, const Geo *b, const s16 *hb, const s16 *nb, const Mid *ma, const Mid *mb, u8 *taken, int every) {
    static struct { s16 to; s16 n, still; } m[GEO_MTX]; memset(m, 0, a->nmtx * sizeof *m);
    for (u32 i = 0; i < a->n; i++) if (h->match[i] >= 0) {
        const s16 to = (s16)b->p[h->match[i]].mtx; const u32 k = a->p[i].mtx;
        if (!m[k].n) m[k].to = to;
        m[k].n += m[k].to == to ? 1 : -1; m[k].still += h->stays[i] ? 1 : -1;
    }
    for (u32 i = 0; i < a->n; i++) {
        const HPoly *p = &a->p[i];
        if (h->match[i] >= 0 || m[p->mtx].n < 1 || (!p->shown && !every)) continue;
        const int still = h->turned && m[p->mtx].still > 0; const Mid u = still ? on_way((const float (*)[4])h->turn, &ma[i]) : ma[i]; float best = 1e30f; int bi = -1;
        for (int j = hb[p->id >> 20]; j >= 0; j = nb[j]) {
            const HPoly *q = &b->p[j]; if (taken[j] || q->id != p->id || q->n != p->n || q->view != p->view || q->mtx != m[p->mtx].to) continue;
            const float d = fabsf(u.x - mb[j].x) + fabsf(u.y - mb[j].y) + fabsf(u.w - mb[j].w);
            if (d < best && !(still && d > 0.1f * (fabsf(u.w) + 4096))) { best = d; bi = j; }
        }
        if (bi >= 0) { taken[bi] = 1; h->match[i] = (s16)bi; h->msum += p->shown; h->stays[i] = (u8)still; }
    }
}
static void match(Hires *h, const Geo *a, const Geo *b, int every) {      /* every: also polygons that are not drawn: a remastered scene has a use for them */
    if (h->ma == a->seq && h->mb == b->seq && h->mevery >= every) return;
    h->ma = a->seq; h->mb = b->seq; h->mevery = every; h->msum = h->mall = 0;
    static s16 head[4096], next[HPOLYS], from[4096], then[HPOLYS];      /* the drawing thread only */
    static Mid mid[HPOLYS], was[HPOLYS];
    static u8 taken[HPOLYS]; static u32 still_id[4096];
    static u8 knew[HPOLYS]; const int known = h->knew_of == a->seq; if (known) memcpy(knew, h->knew, a->n);
    memset(head, -1, sizeof head); memset(taken, 0, b->n); memset(h->stays, 0, a->n); h->turned = 0; h->seen_by = 0;
    for (int i = (int)b->n - 1; i >= 0; i--) { u32 k = b->p[i].id >> 20; next[i] = head[k]; head[k] = (s16)i; mid[i] = middle(&b->p[i]); }
    memset(from, -1, sizeof from);
    for (int i = (int)a->n - 1; i >= 0; i--) { u32 k = a->p[i].id >> 20; then[i] = from[k]; from[k] = (s16)i; was[i] = middle(&a->p[i]); }
    /* The nearest of its kind first. When that tells how the camera went, what stands still is known by where it must be now: a bush is not taken for the next one because the
     * one before it has just left the list. Then the rest once more, among what is left. */
    for (int turn = 0; turn < 2; turn++) {
        if (turn) {
            if (!(h->turned = camera_way(h, a, was, mid))) break;
            memset(taken, 0, b->n); memset(still_id, 0, sizeof still_id); h->msum = 0;
        }
        for (int still = turn; still >= 0; still--) for (u32 i = 0; i < a->n; i++) {
            const HPoly *p = &a->p[i];
            if (still || !turn) h->match[i] = -1; else if (h->match[i] >= 0) continue;
            if (!p->shown && !every) continue;
            h->mall += p->shown && !turn;
            const Mid m = still ? on_way((const float (*)[4])h->turn, &was[i]) : was[i];
            float best = still ? STILL : 0.5f; int bi = -1, tried = 0;      /* half the way from the middle to the edge of the screen is no movement but another thing */
            if (turn && !still && still_id[p->id >> 20] == p->id) best = 0.12f;                /* ... and less than that where others of its kind stand still */
            for (int j = head[p->id >> 20]; j >= 0 && tried < 160; j = next[j]) {
                const HPoly *q = &b->p[j];
                if (taken[j] || q->id != p->id || q->n != p->n || q->view != p->view) continue;
                tried++;
                float d = apart_by(&m, &mid[j]);
                if (q->tex != p->tex || q->pltt != p->pltt) d += still ? STILL * .1f : 0.05f;
                if (d < best) { best = d; bi = j; if (d < 1e-4f) break; }
            }
            if (bi >= 0) { taken[bi] = 1; h->match[i] = (s16)bi; h->msum += p->shown; if (still) { h->stays[i] = 1; still_id[p->id >> 20] = p->id; } }
        }
        in_order(h, a, b, from, then, head, next, mid, every);
    }
    if (h->msum * 5 < h->mall * 2) { for (u32 i = 0; i < a->n; i++) h->match[i] = -1; h->turned = 0; }     /* another scene */
    else {
        memset(taken, 0, b->n); for (u32 i = 0; i < a->n; i++) if (h->match[i] >= 0) taken[h->match[i]] = 1;
        with_rest(h, a, b, head, next, was, mid, taken, every);
    }
    h->knew_of = 0;
    if (h->turned) {
        static u16 many[GEO_MTX]; u32 most = 0; memset(many, 0, a->nmtx * sizeof *many); memset(h->knew, 0, b->n); h->knew_of = b->seq;
        for (u32 i = 0; i < a->n; i++) if (h->match[i] >= 0) {
            const HPoly *p = &a->p[i]; h->knew[h->match[i]] = h->stays[i] ? 1 : 2;
            if (!h->stays[i]) continue;
            if (p->proj < 32) h->seen_by |= 1u << p->proj;
            if (p->proj != NOPROJ && ++many[p->mtx] > most) { most = many[p->mtx]; h->ref[0] = p->mtx; h->ref[1] = b->p[h->match[i]].mtx; }
        } else if (!known || knew[i] != 2) h->stays[i] = 2;
    }
    atomic_store(&h->pct, h->mall ? h->msum * 100 / h->mall : 0);
}

/* ---- polygons to the enlarged screen ------------------------------------------------------------ */
typedef struct { float x, y, z, w, s, t, r, g, b; } CV;
static CV mixv(const CV *a, const CV *b, float f) {
    const float *p = (const float *)a, *q = (const float *)b; CV o; float *d = (float *)&o;
    for (int i = 0; i < 9; i++) d[i] = p[i] + (q[i] - p[i]) * f;
    return o;
}
static int clip(CV *v, int n) {
    CV o[48];
    for (int k = 0; k < 6 && n; k++) {
        int m = 0;
        float sg = k & 1 ? -1.0f : 1.0f;
        for (int i = 0; i < n; i++) {
            const CV *a = &v[i], *b = &v[(i + 1) % n];
            float ca = k < 2 ? a->x : k < 4 ? a->y : a->z, cb = k < 2 ? b->x : k < 4 ? b->y : b->z;
            float da = a->w - sg * ca, db = b->w - sg * cb;
            if (da >= 0) o[m++] = *a;
            if ((da >= 0) != (db >= 0)) o[m++] = mixv(a, b, da / (da - db));
        }
        memcpy(v, o, sizeof *v * (size_t)m); n = m;
    }
    return n;
}

static RP *new_rp(Hires *h) {
    if (h->nrp == h->crp) {
        u32 c = h->crp ? h->crp * 2 : 4096;
        RP *p = realloc(h->rp, sizeof *p * c);
        if (!p) return 0;
        h->rp = p; h->crp = c;
    }
    return &h->rp[h->nrp++];
}
static void rows_of(RP *p) {
    float lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < p->n; i++) { if (p->v[i].y < lo) lo = p->v[i].y; if (p->v[i].y > hi) hi = p->v[i].y; }
    p->y0 = (int)ceilf(lo - 0.5f); p->y1 = (int)ceilf(hi - 0.5f);
}
/* a line as thick as a DS pixel */
static void thick(RP *p, RV a, RV b, float n) {
    RV c = b, d = a;
    if (fabsf(a.x - b.x) >= fabsf(a.y - b.y)) { if (fabsf(a.x - b.x) < n) { if (a.x < b.x) b.x = c.x = a.x + n; else a.x = d.x = b.x + n; } c.y += n; d.y += n; }
    else { if (fabsf(a.y - b.y) < n) { if (a.y < b.y) b.y = c.y = a.y + n; else a.y = d.y = b.y + n; } c.x += n; d.x += n; }
    p->v[0] = a; p->v[1] = b; p->v[2] = c; p->v[3] = d; p->n = 4;
    rows_of(p);
}

/* The DS shows in a pixel what its upper left corner has (gpu3d_render.c's Cross). Drawing goes by the middles of pixels, so in the DS's own size what the
 * corners hold is moved by half a pixel, but no more than it varies, for a polygon thin as a hair. In a larger picture the middles are right, as they never
 * leave the polygon; but a picture that runs backwards over an upright rectangle has a texel less to show than it covers, since games go by the DS. That is
 * made up for, or it would end in a part of the next picture. Last the 256th of a texel for what rounding takes. */
static void from_corners(RP *p, int n) {
    enum { N = sizeof(RV) / 4, S = 7 };
    float *v[10], most = 0; int a = 1, upright = p->n == 4;
    for (int k = 0; k < p->n; k++) v[k] = (float *)&p->v[k];
    for (int k = 1; k + 1 < p->n; k++) { const float q = fabsf((v[k][0] - v[0][0]) * (v[k + 1][1] - v[0][1]) - (v[k + 1][0] - v[0][0]) * (v[k][1] - v[0][1])); if (q > most) { most = q; a = k; } }
    if (most < 1e-3f || (n > 1 && !upright)) return;
    const float x1 = v[a][0] - v[0][0], y1 = v[a][1] - v[0][1], x2 = v[a + 1][0] - v[0][0], y2 = v[a + 1][1] - v[0][1], d = 1 / (x1 * y2 - x2 * y1);
    for (int k = 0; k < p->n && upright; k++) { const float *q = v[(k + 1) % p->n]; upright = fabsf(v[k][0] - q[0]) < .01f || fabsf(v[k][1] - q[1]) < .01f; }
    for (int j = 2; j < N; j++) {
        const float g1 = v[a][j] - v[0][j], g2 = v[a + 1][j] - v[0][j], gx = (g1 * y2 - g2 * y1) * d, gy = (g2 * x1 - g1 * x2) * d;
        float lo = v[0][j], hi = lo, by = n == 1 ? (gx + gy) * -.5f : 0;
        for (int k = 1; k < p->n; k++) { if (v[k][j] < lo) lo = v[k][j]; if (v[k][j] > hi) hi = v[k][j]; }
        by = by < lo - hi ? lo - hi : by > hi - lo ? hi - lo : by;
        if (n > 1 && j >= S && upright && !p->persp) by += (fmaxf(0, -gx) + fmaxf(0, -gy)) * (float)n;
        for (int k = 0; k < p->n; k++) v[k][j] += by;
    }
    for (int k = 0; k < p->n; k++) { p->v[k].s += p->v[k].iw / 256; p->v[k].t += p->v[k].iw / 256; }
}

static int late(u32 attr, u32 tex, u32 disp) {      /* gpu3d_render.c's late_pass */
    u32 a = attr >> 16 & 31, mode = attr >> 4 & 3, fmt = tex >> 26 & 7;
    if (a && a < 31) return 1;
    if (!(disp & 1) || (fmt != 1 && fmt != 6)) return 0;
    return mode != 1 && !(mode == 3 && !(attr >> 24 & 63));
}
static int cmp_u64(const void *a, const void *b) { u64 x = *(const u64 *)a, y = *(const u64 *)b; return (x > y) - (x < y); }

/* Many small pictures often share a texture, and smoothing must not mix in the one beside. An upright rectangle of a texture is
 * taken for such a picture and keeps to its own texels, except where it ends with the texture and that repeats: a tile. */
static void box(const HPoly *p, u32 *o) {
    o[0] = o[1] = 0x7FFF8000u;
    s32 lo[2] = {1 << 30, 1 << 30}, hi[2] = {-(1 << 30), -(1 << 30)};
    for (int k = 0; k < p->n; k++) for (int a = 0; a < 2; a++) { s32 c = a ? p->v[k].t : p->v[k].s; if (c < lo[a]) lo[a] = c; if (c > hi[a]) hi[a] = c; }
    for (int k = 0; k < p->n; k++) if ((p->v[k].s != lo[0] && p->v[k].s != hi[0]) || (p->v[k].t != lo[1] && p->v[k].t != hi[1])) return;
    for (int a = 0; a < 2; a++) {
        s32 size = 128 << (p->tex >> (a ? 23 : 20) & 7), first = lo[a] >> 4, last = ((hi[a] + 15) >> 4) - 1; int repeats = p->tex >> (16 + a) & 1;
        if (repeats && !(lo[a] & (size - 1))) first = -32768;
        if (repeats && !(hi[a] & (size - 1))) last = 32767;
        if (last < first) last = first;
        o[a] = ((u32)first & 0xFFFF) | (u32)last << 16;
    }
}

static void prepare(Hires *h, const Shot *s, const Geo *a, const Geo *b, float t, int n, int gpu) {
    h->nrp = 0;
    if (gpu) { h->sheet = gl_sheet(h->gl); h->loose = 0; }
    u32 no = 0;
    int wbuf = a->swap >> 1 & 1;
    for (u32 i = 0; i < a->n; i++) {
        const HPoly *p = &a->p[i];
        if (!p->shown) continue;
        const HPoly *q = b && h->match[i] >= 0 ? &b->p[h->match[i]] : 0;
        CV v[48];
        int m = p->n;
        for (int k = 0; k < m; k++) {
            const HiVertex *c = &p->v[k];
            v[k] = (CV){(float)c->x, (float)c->y, (float)c->z, (float)c->w, (float)c->s, (float)c->t, c->r, c->g, c->b};
            if (!q && b && h->turned && h->stays[i] == 2 && c->w > 0) {      /* gone_on */
                const Mid was = {v[k].x, v[k].y, v[k].w}, to = on_way((const float (*)[4])h->turn, &was);
                v[k].x += (to.x - was.x) * t; v[k].y += (to.y - was.y) * t; v[k].w += (to.w - was.w) * t; v[k].z *= v[k].w / was.w;
            }
            if (!q) continue;
            const HiVertex *d = &q->v[k];
            CV e = {(float)d->x, (float)d->y, (float)d->z, (float)d->w, (float)d->s, (float)d->t, d->r, d->g, d->b};
            if (abs(d->s - c->s) > 128 || abs(d->t - c->t) > 128) { e.s = v[k].s; e.t = v[k].t; }     /* a scroll that wrapped, not a movement */
            v[k] = mixv(&v[k], &e, t);
        }
        m = clip(v, m);
        if (!m || m > 10) continue;
        RP r;
        memset(&r, 0, sizeof r);
        u32 attr = p->attr;
        r.attr = attr; r.alpha = attr >> 16 & 31; r.id = attr >> 24 & 63; r.mode = attr >> 4 & 3; r.wire = !r.alpha;
        r.mask = r.mode == 3 && !r.id; r.wbuf = wbuf;
        r.edge = (s->disp3d >> 5 & 1) && (r.alpha == 31 || r.wire);
        if ((s->disp3d & 1) && (p->tex >> 26 & 7) && gpu) { static const u32 some; r.tex = &some; r.rtex = p->tex; r.rpltt = (p->pltt & 0x1FFF) | placed(h, s, p->tex, p->pltt) << 13; box(p, r.box); }
        else if ((s->disp3d & 1) && (p->tex >> 26 & 7)) {
            const Tex *x = texture(h, s, p->tex, p->pltt);
            if (!x) continue;
            r.tex = x->px; r.shift = x->sw; r.ms = (1 << x->sw) - 1; r.mt = (1 << x->sh) - 1;
            r.cs = !(p->tex >> 16 & 1); r.ct = !(p->tex >> 17 & 1);
        }
        float x1 = (float)(p->view & 255), y1 = (float)(p->view >> 8 & 255), vw = (float)((p->view >> 16 & 255) + 1) - x1, vh = (float)((p->view >> 24) + 1) - y1;
        float lo = 1e9f, hi = -1e9f, area = 0, len = 0, w0 = v[0].w;
        for (int k = 0; k < m; k++) {
            const CV *c = &v[k];
            float w = c->w > 1 ? c->w : 1, iw = 1.0f / w;
            RV *o = &r.v[k];
            o->x = ((c->x * iw + 1) * 0.5f * vw + x1) * (float)n;
            float y = 192 - ((c->y * iw + 1) * 0.5f * vh + y1);
            o->y = y * (float)n;
            if (y < lo) lo = y;
            if (y > hi) hi = y;
            float z = (c->z * iw * 16384 + 16383) * 512;
            o->z = z < 0 ? 0 : z > 16777215.0f ? 16777215.0f : z;
            if (fabsf(w - w0) > w0 * 1e-5f) r.persp = 1;
            o->iw = iw; o->r = c->r * iw; o->g = c->g * iw; o->b = c->b * iw; o->s = c->s * iw * 0.0625f; o->t = c->t * iw * 0.0625f;
        }
        r.n = m;
        int fa = 0, fb = 0;
        for (int k = 0; k < m; k++) {
            const RV *c = &r.v[k], *d = &r.v[(k + 1) % m];
            area += c->x * d->y - d->x * c->y;
            for (int j = k + 1; j < m; j++) { float l = fabsf(c->x - r.v[j].x) + fabsf(c->y - r.v[j].y); if (l > len) { len = l; fa = k; fb = j; } }
        }
        u32 first = h->nrp;
        if (r.wire) {
            for (int k = 0; k < m; k++) { RP *o = new_rp(h); if (!o) return; *o = r; thick(o, r.v[k], r.v[(k + 1) % m], (float)n); }
        } else {
            RP *o = new_rp(h);
            if (!o) return;
            *o = r;
            if (fabsf(area) < 0.02f * (len + 0.01f)) thick(o, r.v[fa], r.v[fb], (float)n); else { from_corners(o, n); rows_of(o); }     /* no area: a line or a dot, drawn all the same */
        }
        int l = late(attr, p->tex, s->disp3d);
        s32 top = (s32)floorf(lo), bot = (s32)floorf(hi);
        for (u32 k = first; k < h->nrp; k++) {
            if (no == h->corder) { u32 c = h->corder ? h->corder * 2 : 4096; u64 *x = realloc(h->order, c * sizeof *x); if (!x) return; h->order = x; h->corder = c; }
            h->order[no++] = k | (l ? (u64)1 << 63 | (a->swap & 1 ? 0 : (u64)(bot + 512) << 40 | (u64)(top + 512) << 24) : 0);
        }
    }
    qsort(h->order, no, sizeof *h->order, cmp_u64);
    h->nrp = no;
}

/* ---- drawing -------------------------------------------------------------------------------------- */
enum { A_TRANS = 1 << 12, A_FOG = 1 << 13, A_EDGE = 1 << 14, A_STENCIL = 1 << 15 };

typedef struct {
    Hires *h; const Shot *s; int n, w, hh; u32 toon[32]; int bands;
    int m, soften;              /* the picture's scale, a multiple of n */
    int gpu, textures;
} Job;

static inline u32 sample(const RP *P, float s, float t) {
    s32 x = (s32)floorf(s), y = (s32)floorf(t);
    if (P->cs) x = x < 0 ? 0 : x > P->ms ? P->ms : x; else x &= P->ms;
    if (P->ct) y = y < 0 ? 0 : y > P->mt ? P->mt : y; else y &= P->mt;
    return P->tex[(y << P->shift) | x];
}
static inline u32 modulate(u32 t, u32 r, u32 g, u32 b) {
    return PIX((((t & 63) + 1) * (r + 1) - 1) >> 6, (((t >> 6 & 63) + 1) * (g + 1) - 1) >> 6, (((t >> 12 & 63) + 1) * (b + 1) - 1) >> 6, 0);
}

/* any polygon: gpu3d_render.c's fragment, shade and translucent */
static void slow_pixel(const Job *J, const RP *P, u32 i, float d, u32 r, u32 g, u32 b, float s, float t) {
    Hires *h = J->h;
    const Shot *S = J->s;
    u32 disp = S->disp3d, pa = h->pattr[i];
    if (P->mask) { h->pattr[i] = pa | A_STENCIL; return; }
    u32 a = P->wire ? 31 : P->alpha;
    if (P->mode == 2) { u32 c = J->toon[r >> 1]; r = c & 63; g = c >> 6 & 63; b = c >> 12 & 63; }
    if (P->tex) {
        u32 T = sample(P, s, t), ta = T >> 18 & 31, tr = T & 63, tg = T >> 6 & 63, tb = T >> 12 & 63;
        if (!ta && P->mode != 1) return;
        if (P->mode == 1) {
            u32 a6 = x6(ta);
            if (ta == 31) { r = tr; g = tg; b = tb; }
            else if (ta) { r = (tr * a6 + r * (63 - a6)) / 64; g = (tg * a6 + g * (63 - a6)) / 64; b = (tb * a6 + b * (63 - a6)) / 64; }
        } else {
            u32 c = modulate(T, r, g, b), nr = c & 63, ng = c >> 6 & 63, nb = c >> 12 & 63;
            if (P->mode == 2 && (disp & 2)) { nr = nr + r > 63 ? 63 : nr + r; ng = ng + g > 63 ? 63 : ng + g; nb = nb + b > 63 ? 63 : nb + b; }
            r = nr; g = ng; b = nb;
            a = (((x6(ta) + 1) * (x6(a) + 1) - 1) / 64) >> 1;
        }
    }
    if ((disp & 4) ? a <= (u32)(S->regs[0x40] & 31) : !a) return;
    if (P->mode == 3 && P->id) {
        if (pa & A_STENCIL) { h->pattr[i] = pa & ~(u32)A_STENCIL; return; }
        if ((pa & 63) == P->id) return;
    }
    if (a < 31) {
        if ((pa & A_TRANS) && (pa >> 6 & 63) == P->id) return;
        u32 old = h->color[i], oa = old >> 18 & 31;
        if ((disp & 8) && oa) {
            r = (r * (a + 1) + (old & 63) * (31 - a)) >> 5; g = (g * (a + 1) + (old >> 6 & 63) * (31 - a)) >> 5; b = (b * (a + 1) + (old >> 12 & 63) * (31 - a)) >> 5;
            if (oa > a) a = oa;
        }
        h->color[i] = PIX(r, g, b, a);
        if (P->attr & (1u << 11)) h->depth[i] = d;
        u32 na = (pa & (63 | A_EDGE | A_STENCIL)) | P->id << 6 | A_TRANS;
        if ((pa & A_FOG) && (P->attr & (1u << 15))) na |= A_FOG;
        h->pattr[i] = na;
        return;
    }
    h->color[i] = PIX(r, g, b, 31); h->depth[i] = d;
    h->pattr[i] = (pa & A_STENCIL) | P->id | (P->attr & (1u << 15) ? A_FOG : 0) | (P->edge ? A_EDGE : 0);
}

static void polygon_rows(const Job *J, const RP *P, int ylo, int yhi) {
    Hires *h = J->h;
    const Shot *S = J->s;
    int y0 = P->y0 < ylo ? ylo : P->y0, y1 = P->y1 > yhi ? yhi : P->y1, equal = P->attr >> 14 & 1;
    /* most of a scene: opaque or cut-out, plainly lit */
    int plain = P->mode == 0 && P->alpha == 31 && !equal;
    u32 ref = S->disp3d & 4 ? S->regs[0x40] & 31 : 0, na = P->id | (P->attr & (1u << 15) ? A_FOG : 0) | (P->edge ? A_EDGE : 0);
    for (int y = y0; y < y1; y++) {
        float yc = (float)y + 0.5f;
        RV l = {0}, r = {0};
        int k = 0;
        for (int i = 0; i < P->n; i++) {
            const RV *a = &P->v[i], *b = &P->v[i + 1 == P->n ? 0 : i + 1];
            if (a->y > b->y) { const RV *x = a; a = b; b = x; }
            if (!(a->y <= yc && yc < b->y)) continue;
            float f = (yc - a->y) / (b->y - a->y);
            RV c;
            const float *p = (const float *)a, *q = (const float *)b; float *o = (float *)&c;
            for (int j = 0; j < 9; j++) o[j] = p[j] + (q[j] - p[j]) * f;
            if (!k++) l = r = c; else if (c.x < l.x) l = c; else if (c.x > r.x) r = c;
        }
        if (k < 2) continue;
        int x0 = (int)ceilf(l.x - 0.5f), x1 = (int)ceilf(r.x - 0.5f);
        if (x0 < 0) x0 = 0;
        if (x1 > J->w) x1 = J->w;
        if (x0 >= x1) continue;
        float inv = 1.0f / (r.x - l.x), f0 = ((float)x0 + 0.5f - l.x) * inv;
        float dz = (r.z - l.z) * inv, z = l.z + (r.z - l.z) * f0, dq = (r.iw - l.iw) * inv, q = l.iw + (r.iw - l.iw) * f0;
        float dr = (r.r - l.r) * inv, cr = l.r + (r.r - l.r) * f0, dg = (r.g - l.g) * inv, cg = l.g + (r.g - l.g) * f0, db = (r.b - l.b) * inv, cb = l.b + (r.b - l.b) * f0;
        float ds = (r.s - l.s) * inv, cs = l.s + (r.s - l.s) * f0, dt = (r.t - l.t) * inv, ct = l.t + (r.t - l.t) * f0;
        float w = 1.0f / q;
        u32 row = (u32)(y * J->w);
        float *depth = h->depth + row;
        for (int x = x0; x < x1; x++, z += dz, q += dq, cr += dr, cg += dg, cb += db, cs += ds, ct += dt) {
            if (P->persp) w = 1.0f / q;
            float d = P->wbuf ? w : z, old = depth[x];
            if (equal ? !(d + 512.0f >= old && d <= old + 512.0f) : !(d < old)) continue;
            u32 vr = (u32)(cr * w + 0.004f), vg = (u32)(cg * w + 0.004f), vb = (u32)(cb * w + 0.004f);     /* a corner's whole colour must not fall short by rounding */
            vr = vr > 63 ? 63 : vr; vg = vg > 63 ? 63 : vg; vb = vb > 63 ? 63 : vb;
            u32 i = row + (u32)x;
            if (plain) {
                u32 c = PIX(vr, vg, vb, 0);
                if (P->tex) {
                    u32 T = sample(P, cs * w, ct * w), ta = T >> 18;
                    if (!ta) continue;
                    if (ta < 31) { slow_pixel(J, P, i, d, vr, vg, vb, cs * w, ct * w); continue; }
                    c = modulate(T, vr, vg, vb);
                }
                if ((S->disp3d & 4) && ref >= 31) continue;
                h->color[i] = c | OPQ; depth[x] = d; h->pattr[i] = (h->pattr[i] & A_STENCIL) | na;
            } else {
                slow_pixel(J, P, i, d, vr, vg, vb, cs * w, ct * w);
            }
        }
    }
}

static void rear(const Job *J, int y0, int y1) {
    Hires *h = J->h;
    const Shot *S = J->s;
    u32 cc = rd32r(S->regs + 0x50), id = cc >> 24 & 63;
    if (S->disp3d & 0x4000) {
        u32 off = rd16r(S->regs + 0x56), xo = off & 255, yo = off >> 8 & 255;
        for (int y = y0; y < y1; y++)
            for (int x = 0; x < J->w; x++) {
                u32 a = ((((u32)(y / J->n) + yo) & 255) * 256 + (((u32)(x / J->n) + xo) & 255)) * 2, i = (u32)(y * J->w + x);
                u32 c = rd16r(S->tex + 0x40000 + a), d = rd16r(S->tex + 0x60000 + a);
                h->color[i] = rgb6(c) | (c & 0x8000 ? OPQ : 0); h->depth[i] = (float)depth24(d); h->pattr[i] = id | (d & 0x8000 ? A_FOG : 0);
            }
        return;
    }
    u32 c = rgb6(cc) | (cc >> 16 & 31) << 18, pa = id | (cc & 0x8000 ? A_FOG : 0);
    float d = (float)depth24(rd16r(S->regs + 0x54));
    for (int i = y0 * J->w; i < y1 * J->w; i++) { h->color[i] = c; h->depth[i] = d; h->pattr[i] = pa; }
}

#define BANDS 24
static void band_draw(void *a, int k) {
    const Job *J = a;
    Hires *h = J->h;
    int y0 = J->hh * k / BANDS, y1 = J->hh * (k + 1) / BANDS;
    rear(J, y0, y1);
    for (u32 i = 0; i < h->nrp; i++) {
        const RP *P = &h->rp[h->order[i] & 0xFFFFFF];
        if (P->y1 > y0 && P->y0 < y1) polygon_rows(J, P, y0, y1);
    }
}

/* edge marking and fog, on one row: they change only colours, and read nothing but depths and IDs of others */
static void finish_row(const Job *J, int y) {
    Hires *h = J->h;
    const Shot *S = J->s;
    const u8 *RG = S->regs;
    if (S->disp3d & 0x20) {
        u32 rid = rd32r(RG + 0x50) >> 24 & 63, ea = S->disp3d & 0x10 ? 16 : 31;
        float rd = (float)depth24(rd16r(RG + 0x54));
        int e = (J->n + 1) / 2;         /* half the DS's line on each picture, so lines get finer but not too thin */
        for (int x = 0; x < J->w; x++) {
            u32 i = (u32)(y * J->w + x), pa = h->pattr[i];
            if (!(pa & A_EDGE)) continue;
            u32 id = pa & 63; float d = h->depth[i]; int mark = 0;
            for (int k = 0; k < 4 && !mark; k++) {
                int nx = x + (k == 0 ? e : k == 1 ? -e : 0), ny = y + (k == 2 ? e : k == 3 ? -e : 0);
                if (nx < 0 || nx >= J->w || ny < 0 || ny >= J->hh) mark = rid != id && d < rd;
                else { u32 j = (u32)(ny * J->w + nx); mark = (h->pattr[j] & 63) != id && d < h->depth[j]; }
            }
            if (mark) h->color[i] = rgb6(rd16r(RG + 0x30 + 2 * (id >> 3))) | ea << 18;
        }
    }
    if (S->disp3d & 0x80) {
        u32 fc = rd32r(RG + 0x58), off = rd16r(RG + 0x5C) & 0x7FFF, step = 0x400 >> (S->disp3d >> 8 & 15), col = rgb6(fc), fa = fc >> 16 & 31;
        for (int x = 0; x < J->w; x++) {
            u32 i = (u32)(y * J->w + x);
            if (!(h->pattr[i] & A_FOG)) continue;
            float df = h->depth[i];
            u32 d = (u32)(df > 16777215.0f ? 16777215.0f : df) >> 9, dens, first = off + step;
            if (d < first) dens = RG[0x60] & 127;
            else if (d >= off + step * 32 || !step) dens = RG[0x7F] & 127;
            else { u32 n = (d - off) / step - 1, f = (d - off) % step; dens = ((RG[0x60 + n] & 127) * (step - f) + (RG[0x61 + n] & 127) * f) / step; }
            if (dens >= 127) dens = 128;
            u32 c = h->color[i], a = ((d < first ? 31 : fa) * dens + (c >> 18 & 31) * (128 - dens)) / 128, o = 128 - dens;
            if (!(S->disp3d & 0x40)) c = PIX(((col & 63) * dens + (c & 63) * o) / 128, ((col >> 6 & 63) * dens + (c >> 6 & 63) * o) / 128, ((col >> 12 & 63) * dens + (c >> 12 & 63) * o) / 128, 0);
            h->color[i] = (c & 0x3FFFF) | a << 18;
        }
    }
}

/* ---- the picture ------------------------------------------------------------------------------------ */
static inline u32 rgb888(u32 c) { u32 r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31; return 0xFF000000u | (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2); }
static inline u32 from6(u32 c) { u32 r = c & 63, g = c >> 6 & 63, b = c >> 12 & 63; return 0xFF000000u | (r << 2 | r >> 4) << 16 | (g << 2 | g >> 4) << 8 | (b << 2 | b >> 4); }
static inline u32 bright(u32 c, u32 mode, u32 f) {
    if (mode != 1 && mode != 2) return c;
    u32 o = 0xFF000000u;
    for (int k = 0; k < 24; k += 8) { u32 v = c >> k & 255; v = mode == 1 ? v + ((255 - v) * f >> 4) : v - (v * f >> 4); o |= v << k; }
    return o;
}
static inline u32 blend(u32 a, u32 b, u32 ea, u32 eb) {
    u32 o = 0xFF000000u;
    for (int k = 0; k < 24; k += 8) { u32 v = ((a >> k & 255) * ea + (b >> k & 255) * eb) >> 4; o |= (v > 255 ? 255 : v) << k; }
    return o;
}
static inline u32 with3d(u32 p, u32 kind, u32 other, u32 ea, u32 eb) {
    u32 c = from6(p), a = p >> 18 & 31;
    switch (kind) {
    case HK_ALPHA: return a < 31 ? blend(c, other, a / 2, 16 - a / 2) : c;
    case HK_UP: case HK_DOWN: return eb && a < 31 ? blend(c, other, a / 2, 16 - a / 2) : bright(c, kind == HK_UP ? 1 : 2, ea);
    case HK_BEHIND: return blend(other, c, ea, eb);
    case HK_OVER: return other;
    default: return c;
    }
}

typedef struct { const Job *J; int screen; int three; } Screen;

static void band_finish(void *a, int k) {
    const Job *J = a;
    for (int y = J->hh * k / BANDS; y < J->hh * (k + 1) / BANDS; y++) finish_row(J, y);
}
static void band_compose(void *a, int k) {
    const Screen *C = a;
    const Job *J = C->J;
    Hires *h = J->h;
    const Shot *S = J->s;
    int n = J->n, m = J->m, q = m / n, i0 = C->screen;
    for (int y = H * k / BANDS; y < H * (k + 1) / BANDS; y++) {
        int hi = S->lines[y] && S->screen[y] == i0;
        u32 base[W];
        for (int x = 0; x < W; x++) base[x] = hi ? bright(rgb888(S->without[y * W + x]), S->mbm[y], S->mbf[y]) : S->fb[i0][y * W + x];
        for (int j = 0; j < m; j++) {
            u32 *d = h->out[i0] + (size_t)(y * m + j) * (size_t)(W * m);
            if (J->soften) { const u32 *so = h->soft[i0] + (y * m + j) * 4 / m * (W * 4); for (int x = 0; x < W * m; x++) d[x] = so[x * 4 / m]; }
            else if (j) { memcpy(d, d - W * m, (size_t)(W * m) * 4); }
            else for (int x = 0; x < W; x++) for (int i = 0; i < m; i++) d[x * m + i] = base[x];
        }
        if (!hi) continue;
        for (int j = 0; j < m; j++) {
            u32 *d = h->out[i0] + (size_t)(y * m + j) * (size_t)(W * m);
            const u32 *c = h->color + (size_t)(y * n + j / q) * (size_t)(W * n);
            for (int x = 0; x < W; x++) {
                u32 at = (u32)(y * W + x), kind = S->kind[at], sx = ((u32)x + S->hofs[y]) & 511;
                if (kind == HK_FINAL || sx >= W) continue;
                u32 other = rgb888(S->other[at]);
                for (int i = 0; i < m; i++) {
                    u32 p = c[sx * (u32)n + (u32)(i / q)];
                    if (p >> 18 & 31) d[x * m + i] = bright(with3d(p, kind, other, S->ea[at], S->eb[at]), S->mbm[y], S->mbf[y]);
                }
            }
        }
    }
}

/* Scale2x: a corner takes its neighbours' colour where two of them agree */
static void scale2x(const u32 *s, int w, int hh, u32 *d) {
    for (int y = 0; y < hh; y++) {
        const u32 *c = s + y * w, *u = y ? c - w : c, *b = y + 1 < hh ? c + w : c;
        u32 *o = d + y * 2 * (w * 2), *o2 = o + w * 2;
        for (int x = 0; x < w; x++) {
            u32 E = c[x], B = u[x], Hh = b[x], D = x ? c[x - 1] : E, F = x + 1 < w ? c[x + 1] : E;
            int on = B != Hh && D != F;
            o[2 * x] = on && D == B ? D : E; o[2 * x + 1] = on && B == F ? F : E;
            o2[2 * x] = on && D == Hh ? D : E; o2[2 * x + 1] = on && Hh == F ? F : E;
        }
    }
}
static void soften(Hires *h, const Shot *S, int i) {
    static u32 base[W * H];
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        u32 at = (u32)(y * W + x);
        base[at] = S->lines[y] && S->screen[y] == i ? bright(rgb888(S->without[at]), S->mbm[y], S->mbf[y]) : S->fb[i][at];
    }
    scale2x(base, W, H, h->half);
    scale2x(h->half, W * 2, H * 2, h->soft[i]);
}

/* ---- for the graphics chip ---- */
static GlVertex *room(Hires *h, u32 n) {        /* for n in all */
    if (n > h->cgv) { u32 c = n + n / 2 + 4096; GlVertex *p = realloc(h->gv, c * sizeof *p); if (!p) return 0; h->gv = p; h->cgv = c; }
    return h->gv;
}
static void values(const RV *c, float *o) { o[0] = c->z; o[1] = c->iw; o[2] = c->r; o[3] = c->g; o[4] = c->b; o[5] = c->s; o[6] = c->t; o[7] = c->x; }
/* Do the corners' values lie in one plane over the screen? Then triangles give what rows would. */
static int flat(const RP *P) {
    const RV *v = P->v;
    int i = 1, j = 2; float best = 0;
    for (int p = 1; p < P->n; p++) for (int q = p + 1; q < P->n; q++) {
        float d = fabsf((v[p].x - v[0].x) * (v[q].y - v[0].y) - (v[q].x - v[0].x) * (v[p].y - v[0].y));
        if (d > best) { best = d; i = p; j = q; }
    }
    if (best < 1e-3f) return 1;
    float e1x = v[i].x - v[0].x, e1y = v[i].y - v[0].y, e2x = v[j].x - v[0].x, e2y = v[j].y - v[0].y, inv = 1.0f / (e1x * e2y - e2x * e1y), a[8], b[8], c[8], d[8];
    values(&v[0], a); values(&v[i], b); values(&v[j], c);
    for (int k = 1; k < P->n; k++) {
        if (k == i || k == j) continue;
        float x = v[k].x - v[0].x, y = v[k].y - v[0].y, f = (x * e2y - e2x * y) * inv, g = (e1x * y - x * e1y) * inv;
        values(&v[k], d);
        for (int m = 0; m < 7; m++) { float want = a[m] + (b[m] - a[m]) * f + (c[m] - a[m]) * g, big = fabsf(a[m]) + fabsf(b[m]) + fabsf(c[m]) + fabsf(d[m]); if (fabsf(d[m] - want) > big * 0.0008f) return 0; }
    }
    return 1;
}
static u32 rows(const RP *P, GlVertex base, GlVertex *o) {
    float y[10]; int n = P->n; u32 m = 0;
    for (int i = 0; i < n; i++) { int k = i; float c = P->v[i].y; while (k && y[k - 1] > c) { y[k] = y[k - 1]; k--; } y[k] = c; }
    for (int i = 0; i + 1 < n; i++) {
        float a = y[i], b = y[i + 1], mid = (a + b) * 0.5f, side[2][2][8]; int found = 0;       /* side: left, right; at a, at b */
        if (!(b > a)) continue;
        for (int k = 0; k < n && found < 2; k++) {
            const RV *p = &P->v[k], *q = &P->v[k + 1 == n ? 0 : k + 1];
            if (p->y > q->y) { const RV *t = p; p = q; q = t; }
            if (!(p->y <= mid && mid < q->y)) continue;
            float u[8], v[8]; values(p, u); values(q, v);
            for (int e = 0; e < 2; e++) { float f = ((e ? b : a) - p->y) / (q->y - p->y); for (int j = 0; j < 8; j++) side[found][e][j] = u[j] + (v[j] - u[j]) * f; }
            found++;
        }
        if (found < 2) continue;
        int l = side[0][0][7] + side[0][1][7] > side[1][0][7] + side[1][1][7];
        static const u8 corner[6][2] = {{0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1}};      /* right?, lower? */
        for (int k = 0; k < 6; k++) {
            int e = corner[k][1];
            GlVertex g = base;
            memcpy(g.l, side[l][e], sizeof g.l); memcpy(g.r, side[!l][e], sizeof g.r);
            g.x = corner[k][0] ? g.r[7] : g.l[7]; g.y = e ? b : a;
            o[m++] = g;
        }
    }
    return m;
}
/* the prepared polygons as triangles, the rear plane first */
static int chip(Hires *h, const Job *J, const Shot *S) {
    u32 n = 0;
    if (!room(h, 3)) return 0;
    for (int k = 0; k < 3; k++) h->gv[n++] = (GlVertex){.x = k == 1 ? 2.0f * (float)J->w : 0, .y = k == 2 ? 2.0f * (float)J->hh : 0, .flags = GF_REAR};
    for (u32 i = 0; i < h->nrp; i++) {
        const RP *P = &h->rp[h->order[i] & 0xFFFFFF];
        if (!room(h, n + 60)) return 0;
        GlVertex b = {.attr = P->attr, .tex = P->rtex, .pltt = P->rpltt,
                      .box = {P->box[0], P->box[1]}, .flags = (P->wire ? GF_WIRE : 0) | (P->mask ? GF_MASK : 0) | (P->wbuf ? GF_WBUF : 0) | (P->edge ? GF_EDGE : 0) | (P->tex ? GF_TEX : 0)};
        if (P->n > 3 && !flat(P)) { n += rows(P, b, h->gv + n); continue; }
        for (int k = 1; k + 1 < P->n; k++)
            for (int j = 0; j < 3; j++) { const RV *c = &P->v[j ? k + j - 1 : 0]; b.x = c->x; b.y = c->y; values(c, b.l); memcpy(b.r, b.l, sizeof b.r); b.r[7] = b.l[7] = 0; h->gv[n++] = b; }
    }
    GlState s = {J->n, J->textures, h->loose, S->disp3d, S->regs, S->tex, S->pal, S->texver, S->palver};
    return gl_layer(h->gl, &s, h->gv, n);
}
static int chip_there(Hires *h) {
    if (!h->gpu) {
        char why[500];
        h->gl = gl_create(why, sizeof why);
        h->gpu = h->gl ? 1 : -1;
        fprintf(stderr, "graphics chip: %s\n", h->gl ? gl_name(h->gl) : why);
    }
    return h->gpu > 0;
}

/* The 3D layer, unless it is there from the last time: a game that makes 20 or 30 of them a second shows each for a few frames. */
static int layer(Hires *h, Job *J, const Shot *S, const Geo *a, const Geo *b, float t) {
    int n = J->n;
    if (!b && h->have.geo == a->seq && h->have.n == n && h->have.gpu == J->gpu && h->have.textures == J->textures && h->have.disp3d == S->disp3d && !memcmp(h->have.regs, S->regs, sizeof h->have.regs) &&
        !memcmp(h->have.texver, S->texver, sizeof h->have.texver) && !memcmp(h->have.palver, S->palver, sizeof h->have.palver)) return 0;
    for (int i = 0; i < 32; i++) J->toon[i] = rgb6(rd16r(S->regs + 0x80 + 2 * i));
    if (b) match(h, a, b, 0);
    prepare(h, S, a, b, t, n, J->gpu);
    if (J->gpu && !chip(h, J, S)) {
        fprintf(stderr, "graphics chip: given up, the processor draws\n");
        h->gpu = -1; J->gpu = 0;
        prepare(h, S, a, b, t, n, 0);
    }
    if (!J->gpu) {
        pool_run(&h->pool, BANDS, band_draw, J);
        if (S->disp3d & 0xA0) pool_run(&h->pool, BANDS, band_finish, J);
    }
    trim(h);
    h->have.geo = b ? 0 : a->seq; h->have.n = n; h->have.gpu = J->gpu; h->have.textures = J->textures; h->have.disp3d = S->disp3d;
    memcpy(h->have.regs, S->regs, sizeof h->have.regs); memcpy(h->have.texver, S->texver, sizeof h->have.texver); memcpy(h->have.palver, S->palver, sizeof h->have.palver);
    return 1;
}

/* ---- the remastered picture (hd.h) ---- */
static int hd_works(Hires *h) {
    int is = atomic_load(&h->hd);
    if (is) return is > 0;
    void *d, *c, *x;
    int ok = chip_there(h) && (h->hg = calloc(1, sizeof *h->hg));
    if (ok) { gl_native(h->gl, &d, &c, &x); ok = !hdgl_open(d, c, x); gl_current(h->gl); }
    atomic_store(&h->hd, ok ? 1 : -1);
    return ok;
}
void hires_warm(Hires *h) { hd_works(h); }
static s32 between(s32 a, s32 b, double t) { return (s32)lrint((double)a + ((double)b - (double)a) * t); }

/* What the list after this one no longer has: a game stops sending what it thinks nobody sees. It stood still in the world, so it goes with the rest of that until then: else it,
 * and its shadow, would go with the camera for these pictures and jump back. */
static void gone_on(const Hires *h, const Geo *a, float t, const HPoly *p, HiVertex *v) {
    const s32 *P = a->proj[p->proj]; const float (*m)[4] = (const float (*)[4])h->turn; float al = 0, s = 0;
    for (int i = 0; i < 3; i++) { al += (float)P[i * 4 + 2] * (float)P[i * 4 + 3]; s += (float)P[i * 4 + 3] * (float)P[i * 4 + 3]; }
    const Mid c = {(float)v->x, (float)v->y, (float)v->w}, n = on_way(m, &c);
    v->x += (s32)((n.x - c.x) * t); v->y += (s32)((n.y - c.y) * t); v->w += (s32)((n.w - c.w) * t); if (s > 0) v->z += (s32)((n.w - c.w) * t * al / s);
}
/* ... and the matrix of such a thing */
static int turned_by(const Hires *h, const Geo *a, const Geo *b, float t, const s32 *from, s32 *to) {
    double m[2][16], inv[12]; const s32 *r[2] = {a->mtx[h->ref[0]], b->mtx[h->ref[1]]};
    for (int k = 0; k < 2; k++) for (int i = 0; i < 16; i++) m[k][i] = r[k][i] / 4096.0;
    const double *q = m[0], c0 = q[5] * q[10] - q[6] * q[9], c1 = q[6] * q[8] - q[4] * q[10], c2 = q[4] * q[9] - q[5] * q[8], det = q[0] * c0 + q[1] * c1 + q[2] * c2;
    if (fabs(det) < 1e-6) return 0;
    const double g[9] = {c0, q[2] * q[9] - q[1] * q[10], q[1] * q[6] - q[2] * q[5], c1, q[0] * q[10] - q[2] * q[8], q[2] * q[4] - q[0] * q[6], c2, q[1] * q[8] - q[0] * q[9], q[0] * q[5] - q[1] * q[4]};
    for (int i = 0; i < 3; i++) for (int k = 0; k < 3; k++) inv[i * 3 + k] = g[i * 3 + k] / det;
    memcpy(to, from, 16 * sizeof *to);
    for (int i = 0; i < 4; i++) {           /* each row back to where the still thing has it, and from there into the later list */
        double p[3], l[3]; for (int k = 0; k < 3; k++) p[k] = from[i * 4 + k] / 4096.0 - (i == 3 ? q[12 + k] : 0);
        for (int k = 0; k < 3; k++) l[k] = p[0] * inv[k] + p[1] * inv[3 + k] + p[2] * inv[6 + k];
        for (int k = 0; k < 3; k++) to[i * 4 + k] = between(from[i * 4 + k], (s32)lrint((l[0] * m[1][k] + l[1] * m[1][4 + k] + l[2] * m[1][8 + k] + (i == 3 ? m[1][12 + k] : 0)) * 4096), t);
    }
    return 1;
}

/* A list as a scene. Between two of them corners go a straight way in clip space, and so do the matrices: hd_scene.c tells by those how the
 * camera moves. Corners that were one place in both lists come out as one again, so models stay closed. */
static void scene_of(Hires *h, const Shot *S, const Geo *a, const Geo *b, float t) {
    HdGeo *o = h->hg;
    static u8 done[GEO_MTX], pdone[GEO_PROJ];
    o->npoly = o->nvtx = 0; o->nproj = a->nproj; o->nmtx = a->nmtx; o->swap = a->swap;
    memcpy(o->proj, a->proj, a->nproj * sizeof *a->proj); memcpy(o->mtx, a->mtx, a->nmtx * sizeof *a->mtx);
    if (b) { match(h, a, b, 1); memset(done, 0, a->nmtx); memset(pdone, 0, sizeof pdone); }
    if (b && h->turned) for (u32 i = 0; i < a->n; i++) if (h->match[i] >= 0) done[a->p[i].mtx] = 2;       /* the match itself has the word */
    for (u32 i = 0; i < a->n; i++) {
        const HPoly *p = &a->p[i];
        if (p->proj == NOPROJ) continue;
        const HPoly *q = b && h->match[i] >= 0 ? &b->p[h->match[i]] : 0;
        if (q && q->proj == NOPROJ) q = 0;
        const int left = b && !q && h->turned && h->stays[i] == 2 && p->proj < 32 && h->seen_by >> p->proj & 1;
        if (left && !done[p->mtx]) { done[p->mtx] = 1; turned_by(h, a, b, t, a->mtx[p->mtx], o->mtx[p->mtx]); }
        if (q && done[p->mtx] != 1) { done[p->mtx] = 1; for (int k = 0; k < 16; k++) o->mtx[p->mtx][k] = between(a->mtx[p->mtx][k], b->mtx[q->mtx][k], t); }
        if (q && !pdone[p->proj]) { pdone[p->proj] = 1; for (int k = 0; k < 16; k++) o->proj[p->proj][k] = between(a->proj[p->proj][k], b->proj[q->proj][k], t); }
        o->tex[o->npoly] = S->hdt[i];
        o->poly[o->npoly++] = (GeoPoly){p->attr, p->tex, p->pltt, p->view, (u16)o->nvtx, p->mtx, p->n, p->proj, p->away, 0};
        for (int k = 0; k < p->n; k++) {
            HiVertex v = p->v[k];
            if (q) {
                const HiVertex *w = &q->v[k];
                if (abs(w->s - v.s) <= 128 && abs(w->t - v.t) <= 128) { v.s = between(v.s, w->s, t); v.t = between(v.t, w->t, t); }       /* else a scroll that wrapped */
                v.x = between(v.x, w->x, t); v.y = between(v.y, w->y, t); v.z = between(v.z, w->z, t); v.w = between(v.w, w->w, t);
                v.r = (u8)between(v.r, w->r, t); v.g = (u8)between(v.g, w->g, t); v.b = (u8)between(v.b, w->b, t);
            } else if (left) gone_on(h, a, t, p, &v);
            o->vtx[o->nvtx++] = (GeoVtx){v.x, v.y, v.z, v.w, v.s, v.t, v.r, v.g, v.b, 0};
        }
    }
    h->hg_list = b ? 0 : a->seq;
}
static HdSnap snap_of(Hires *h, const Shot *S, const Way *const mid[2], const Geo *a, const Geo *b, float t) {
    pthread_mutex_lock(&h->mu); h->hg_frame = S->frame ? S->frame : h->rd_frame; pthread_mutex_unlock(&h->mu);      /* a frame drawn ahead has no number yet */
    if (a) { scene_of(h, S, a, b, t); scene_sheets(h->hg, (float)atomic_load(&h->wide)); } else h->hg->npoly = h->hg->nvtx = h->hg->nproj = h->hg->nmtx = 0;
    double at = (double)h->rd_frame;
    if (a && b) at = (double)a->first + (double)t * (double)(b->first - a->first);
    double step = at - h->hd_at;
    h->hd_next = at;
    HdSnap n = {h->rd_frame, h->hg, a ? h->hg_list : 0, step < 0 || step > 4 ? 1 : (float)step, S->regs, S->disp3d, S->tex + 0x40000, S->has3d && a, {S->rec[0], S->rec[1]}, {S->line[0], S->line[1]}, {S->beside[0], S->beside[1]}, &S->hud, S->turns, 0, S->taken};
    n.roomy = S->roomy; n.filled = S->filled;
    for (int e = 0; e < 2 && mid; e++) if (mid[e]) {
        n.rec[e] = mid[e]->rec; n.line[e] = mid[e]->line; n.beside[e] = mid[e]->beside; n.mid = n.mid * 31 + mid[e]->made;
        if (mid[e]->line[0].screen == hires_hud_screen(h)) n.hud = &mid[e]->hud;
    }
    return n;
}
/* ---- the engines change their screens in the middle of a picture ----
 * A page that slides from one screen to the other is drawn so: above a line the engines show on one screen each, below it on the other, and that line moves, and what the page's engine draws
 * with it. The two screens together are 384 lines of which the page takes 192, and its engine draws all of them in every step, first those at the bottom end: a step's lines a little
 * further on, round and round, are the page a little further on. */
typedef struct { int cut, above; u8 from[2][H]; int own[2]; } Wipe;      /* from: which line of the engine is shown on each; own: it is the step's own, not one on its way */
typedef struct { HdRec rec[2][H][W]; HdLine line[2][H]; HdSide beside[2][H]; HdHud hud; } Page;
static const void *wipe_row(const Shot *s, int e, int y) { return s->line[e][y].unnoted ? (const void *)(s->fb[s->line[e][y].screen] + y * W) : (const void *)s->rec[e][y]; }
static int wipe_like(const Shot *a, const Shot *b, int e, int by) {     /* how many of 48 lines of a are in b, so much further down */
    int c = 0;
    for (int y = 0; y < H; y += 4) { const int z = (y + by + H) % H, u = a->line[e][y].unnoted; c += u == b->line[e][z].unnoted && !memcmp(wipe_row(a, e, y), wipe_row(b, e, z), W * (u ? sizeof(u32) : sizeof(HdRec))); }
    return c;
}
/* Where the line is at the moment v. mu is held. 1: S is to be shown by w */
static int wipe_at(Hires *h, const Shot *S, double v, int period, int smooth, Wipe *w) {
    const Shot *N = 0; int first = 0, a = S->cut, b, by = 0;
    if (!S->hd || S->cut < 0) { w->cut = -1; return S->hd && S->cut < 0; }
    w->cut = a; w->above = S->line[0][0].screen; w->own[0] = w->own[1] = 1;
    for (int e = 0; e < 2; e++) for (int y = 0; y < H; y++) w->from[e][y] = (u8)y;
    for (u32 f = S->frame + 1; smooth && !N && f <= S->frame + 4; f++) {
        const Shot *s = h->shot[f % NSHOT];
        if (s->frame != f || !s->hd || s->cut < 0) break;
        if (s->cut != a || s->line[0][0].screen != w->above) N = s;
    }
    if (!N) return a != 0;
    b = N->cut;
    if (!a && b) { if (N->line[0][0].screen != w->above) { a = 0; w->above ^= 1; } else a = H; }       /* it begins at the top, or at the bottom */
    else if (a && !b) b = N->line[0][0].screen == w->above ? H : 0;
    else if (!a || N->line[0][0].screen != w->above) return a != 0;
    if (abs(b - a) >= 4 * MOVE_FAR) return S->cut != 0;
    while (first < (period > 1 ? period : 1) - 1) { const Shot *s = h->shot[(S->frame - (u32)first - 1) % NSHOT]; if (s->frame != S->frame - (u32)first - 1 || !s->hd || s->cut != S->cut || s->line[0][0].screen != S->line[0][0].screen) break; first++; }
    double from = (double)S->frame - first;
    if (period && (double)N->frame - from > period) from = (double)N->frame - period;            /* it rested before */
    const double t = (v - from) / ((double)N->frame - from);
    by = (int)lrint((t < 0 ? 0 : t > 1 ? 1 : t) * (b - a));
    if (!by) return S->cut != 0;
    int goes[2];
    for (int e = 0; e < 2; e++) {
        const int stays = e ? 0 : S->line[0][H / 2].is3d;
        goes[e] = !stays && wipe_like(S, N, e, b - a) >= 24;
        if (!goes[e] && !stays && wipe_like(S, N, e, 0) < 24) { if (S->cut && N->cut) return 1; goes[e] = 1; }       /* it does something else; or the page was changed a little as it set out or came to rest */
    }
    if (!goes[0] && !goes[1]) return S->cut != 0;
    w->cut = a + by;
    for (int e = 0; e < 2; e++) if (goes[e]) { w->own[e] = 0; for (int y = 0; y < H; y++) w->from[e][y] = (u8)((y - by + H) % H); }
    return 1;
}
/* n as one screen shows it: the lines it has of the other engine are put in the place of its own */
static HdSnap wipe_screen(const Shot *S, const HdSnap *n, const Wipe *w, int screen, Page *P) {
    HdSnap o = *n; u8 shows[H];
    for (int y = 0; y < H; y++) shows[y] = (u8)(w->cut < 0 ? S->line[0][y].screen != screen : (y < w->cut ? w->above : !w->above) != screen);         /* the engine of each line */
    const int e = shows[H / 2];
    memset(P->hud.on, 0, sizeof P->hud.on); P->hud.goes = n->hud ? n->hud->goes : 0; if (n->hud) memcpy(P->hud.go, n->hud->go, sizeof P->hud.go);
    for (int y = 0; y < H; y++) for (int k = 0; k < 2; k++) {
        const int q = shows[y] ^ (k != 0), to = k ? !e : e, z = w->cut < 0 ? y : w->from[q][y], own = w->cut < 0 || w->own[q];       /* k 1: what the other screen shows */
        const HdLine *l = own ? &n->line[q][z] : &S->line[q][z];
        P->line[to][y] = *l; P->line[to][y].screen = (u8)(k ? !screen : screen);
        if (k) continue;
        P->beside[to][y] = own ? n->beside[q][z] : S->beside[q][z];
        if (l->unnoted) {
            const u32 *f = S->fb[S->line[q][z].screen] + z * W;
            for (int x = 0; x < W; x++) P->rec[to][y][x] = (HdRec){(u16)((f[x] >> 19 & 31) | (f[x] >> 11 & 31) << 5 | (f[x] >> 3 & 31) << 10), 0, 5, 5, 3, 0};
            P->line[to][y] = (HdLine){.screen = (u8)screen}; P->beside[to][y].on = 2;
        } else memcpy(P->rec[to][y], own ? n->rec[q][z] : S->rec[q][z], sizeof P->rec[to][y]);
        const HdHud *u = own ? n->hud : &S->hud;
        if (u && u->on[z] == q + 1) { P->hud.on[y] = (u8)(to + 1); P->hud.over[y] = u->over[z]; memcpy(P->hud.px[y], u->px[z], sizeof P->hud.px[y]); }
    }
    for (int k = 0; k < 2; k++) { o.rec[k] = P->rec[k]; o.line[k] = P->line[k]; o.beside[k] = P->beside[k]; }
    o.hud = &P->hud; o.split = 1; o.mid = n->mid * 31 + 2 + (u32)(w->cut + 1);
    return o;
}
static int hd_layer(Hires *h, HdSnap *n, const HiresOptions *o, int screen, int ahead) {
    if (screen < 0 || o->view[screen][0] < 1 || o->view[screen][1] < 1) return 0;
    int drew = hdgl_layer(n, &o->hd, screen, o->view[screen][0], o->view[screen][1], ahead);
    if (drew > 0) h->hd_at = h->hd_next;
    return drew;
}
static void hd_failed(Hires *h) { fprintf(stderr, "remastered picture: given up\n"); atomic_store(&h->hd, -1); }

/* what is to be noted beside the screens, from the next frame on. Which of them are wider */
static int shape(Hires *h, const HiresOptions *o) {
    int reach = 128, wider = 0;
    for (int i = 0; i < 2 && o->hd.wide; i++) {
        int x = o->view[i][1] > 0 ? 96 * o->view[i][0] / o->view[i][1] + 1 : 0;
        if (x > 130) wider |= 1 << i;
        if (x > reach) reach = x;
    }
    atomic_store(&h->wider, wider); atomic_store(&h->hud, o->hd.hud); atomic_store(&h->range, o->hd.range);
    atomic_store(&h->wide, reach > 220 ? 220 : reach < 131 ? 128 : reach);
    return wider;
}
static int remastered(Hires *h, const Shot *S, const Way *const mid[2], const Wipe *wipe, const Geo *a, const Geo *b, float t, const HiresOptions *o, HiresImage out[2]) {
    const int wider = shape(h, o);
    HdSnap n = snap_of(h, S, mid, a, b, t);
    pthread_mutex_lock(&learnt_.mu);
    if (learnt_.fresh && S->loads == learnt_.loads) learnt_take(n.frame);
    int ok = !n.has3d || hd_layer(h, &n, o, wipe ? wider == 2 : S->side, 0) >= 0;
    for (int i = 0; ok && i < 2; i++) {
        int mine = (n.has3d && S->side == i) || wipe, w = o->view[i][0], hh = o->view[i][1];
        if (S->turns && !mine && h->hd_there[i]) { out[i] = (HiresImage){0, 4, 2, hdgl_made(i)}; continue; }     /* its own turn comes next: until then it keeps its last picture */
        int more = o->hd.smooth2d || (o->hd.wide && w * 3 > hh * 4 + 12);
        if (more) atomic_fetch_and(&h->plain, ~(1 << i)); else atomic_fetch_or(&h->plain, 1 << i);
        if (!mine) for (int e = 0; e < 2; e++) more &= n.line[e][H / 2].screen != i || !n.line[e][H / 2].unnoted;
        if ((mine || more) && w > 0 && hh > 0) {
            static Page *page;
            if (wipe && !page) page = calloc(1, sizeof *page);
            HdSnap m; if (wipe && page) m = wipe_screen(S, &n, wipe, i, page);
            ok = hdgl_screen(wipe && page ? &m : &n, &o->hd, i, w, hh);
            atomic_store(&h->across[i], (int)(hdgl_across(i) * 1000));
            h->hd_there[i] = ok;
            out[i] = (HiresImage){0, 4, 2, hdgl_made(i)};
        } else { const u32 *fb = S->fb[i]; for (int e = 0; e < 2; e++) if (mid[e] && mid[e]->line[H / 2].screen == i && mid[e]->line[H / 2].unnoted) fb = mid[e]->fb; memcpy(h->out[i], fb, sizeof S->fb[i]); out[i] = (HiresImage){h->out[i], 1, 0}; h->hd_there[i] = 0; atomic_store(&h->across[i], 1000); }
    }
    learnt_.drawn = n.frame;
    pthread_mutex_unlock(&learnt_.mu);
    if (S->side >= 0) h->hd_side = S->side;
    pthread_mutex_lock(&h->mu);
    h->told_out = wider == 2 ? hdgl_hud_out(1) : 0; h->told = S->hud.goes; memcpy(h->go, S->hud.go, (size_t)S->hud.goes * sizeof *h->go);
    pthread_mutex_unlock(&h->mu);
    gl_current(h->gl);
    if (!ok) hd_failed(h);
    return ok;
}

static void picture(Hires *h, const Shot *S, const Way *const mid[2], const Wipe *wipe, const Geo *a, const Geo *b, float t, const HiresOptions *o, HiresImage out[2]) {
    if ((o->remaster || S->bare) && S->hd && hd_works(h) && remastered(h, S, mid, wipe, a, b, t, o, out)) return;
    int n = o->scale < 1 ? 1 : o->scale > HIRES_MAX ? HIRES_MAX : o->scale;
    Job J = {.h = h, .s = S, .n = n, .w = W * n, .hh = H * n, .soften = o->soften, .textures = o->textures};
    J.m = !o->soften || n >= 4 ? n : n == 3 ? 6 : 4;
    h->tick++;
    int three = S->has3d && a && !S->hd, sent = 0;       /* a frame noted for the remastered picture has nothing for this one: it shows as the DS has it */
    J.gpu = three && o->gpu && chip_there(h) && gl_layers(h->gl);
    if (three) layer(h, &J, S, a, b, t);
    for (int i = 0; i < 2; i++) {
        int mine = 0;
        for (int y = 0; y < H; y++) mine |= S->lines[y] && S->screen[y] == i;
        if (o->soften) soften(h, S, i);
        if (three && mine && J.gpu) {
            if (!sent++) {
                GlFrame f = {S->without, S->other, S->kind, S->ea, S->eb, S->lines, S->screen, S->mbm, S->mbf, S->hofs, {S->fb[0], S->fb[1]}, {0, 0}, J.m};
                if (o->soften) { if (i == 0) soften(h, S, 1); f.soft[0] = h->soft[0]; f.soft[1] = h->soft[1]; }
                gl_frame(h->gl, &f);
            }
            out[i] = (HiresImage){0, J.m, 1};
        } else if (three && mine) {
            Screen C = {&J, i, 1};
            pool_run(&h->pool, BANDS, band_compose, &C);
            out[i] = (HiresImage){h->out[i], J.m, 0};
        } else if (o->soften) out[i] = (HiresImage){h->soft[i], 4, 0};
        else { memcpy(h->out[i], S->fb[i], sizeof S->fb[i]); out[i] = (HiresImage){h->out[i], 1, 0}; }
    }
}

/* ---- which moment -------------------------------------------------------------------------------------- */
#define FRAME_NS 16715114.0

int hires_draw(Hires *h, s64 now, const HiresOptions *o, HiresImage out[2]) {
    atomic_store(&h->moving, o->smooth && o->remaster);
    if (o->remaster && atomic_load(&h->hd) >= 0) shape(h, o);           /* before the first picture, which is to have its sides */
    pthread_mutex_lock(&h->mu);
    u32 last = h->frame;
    const Shot *L = 0;
    for (int i = 0; i < NSHOT; i++) { const Shot *s = h->shot[i]; if (s->frame && s->frame <= last && (!L || s->frame > L->frame)) L = s; }
    if (!L) { pthread_mutex_unlock(&h->mu); return 0; }
    /* how many frames the game takes for one of its 3D frames: the longest of the last few */
    int period = 0, count = 0, span = 0; u32 prev = 0;
    for (u32 i = 0; i < 6 && i < h->seq; i++) {
        const Geo *g = h->geo[(h->seq - i) % NGEO];
        if (g->seq != h->seq - i || !g->first) continue;
        if (prev) { int d = (int)(prev - g->first); if (d >= 1 && d <= 4) { if (d > period) period = d; span += d; count++; } }
        prev = g->first;
    }
    atomic_store(&h->fps3d, L->has3d && count ? (60 * count + span / 2) / span : 0);
    /* 60 pictures a second add nothing to a game that makes 60 itself */
    if (L->turns && L->side == h->hd_side) {        /* never only the frames of one of two screens */
        for (int i = 0; i < NSHOT; i++) { const Shot *s = h->shot[i]; if (s->frame && s->frame == last - 1 && s->frame > h->last_frame && s->hd && s->side != L->side) { L = s; break; } }
    }
    /* where the 3D ends, what was still to be seen of it is seen, and only then comes what follows */
    int still = L->has3d;
    if (!still && o->remaster) for (int i = 0; i < NSHOT; i++) { const Shot *s = h->shot[i]; still |= s->frame > h->last_frame && s->frame < L->frame && s->has3d && s->hd; }
    int smooth = o->smooth && still && !L->turns && period && !(period == 1 && o->smooth <= 60);
    const Shot *S = L;
    double v = (double)L->frame;
    if (o->smooth) {
        /* frames are finished unevenly but due evenly: the clock follows when they were due */
        double target = (double)L->frame + (double)(now - L->time) / FRAME_NS;
        if (target > (double)L->frame + 1.5) target = (double)L->frame + 1.5;
        if (h->clock_on) h->clock += (double)(now - h->clock_at) / FRAME_NS;
        if (!h->clock_on || fabs(target - h->clock) > 3) h->clock = target; else h->clock += (target - h->clock) * 0.05;
        h->clock_on = 1; h->clock_at = now;
    } else h->clock_on = 0;
    if (smooth) {
        v = h->clock - period - 0.25;
        if (v > (double)L->frame) v = (double)L->frame;
        u32 want = v < 1 ? 1 : (u32)v;
        const Shot *B = 0;
        for (int i = 0; i < NSHOT; i++) { const Shot *s = h->shot[i]; if (s->frame && s->frame <= want && (!B || s->frame > B->frame)) B = s; }
        if (B) S = B;
    }
    /* a picture that the game took a copy of is not left out: the copy is known by it when it is shown (hd_gl.c, keep) */
    for (int i = 0; i < NSHOT && o->remaster && h->last_frame; i++) {
        const Shot *s = h->shot[i], *q = h->shot[(s->frame - 1) % NSHOT];
        if (s->frame > h->last_frame && s->frame < S->frame && s->hd && s->has3d && s->line[0][96].taken && !(q->frame == s->frame - 1 && q->line[0][96].taken)) S = s;
    }
    const Way *mid[2] = {0, 0};
    if (smooth && o->remaster && S->hd) {
        int near = 0; const u32 want = (u32)v;
        for (int e = 0; e < 2; e++) for (int i = 0; i < NMID; i++) { const Way *m = h->mid[e][i]; if (!m || !m->at) continue; if (m->at == want) mid[e] = m; near |= !e && m->at + 4 > want && m->at < want + 4; }
        if (near && o->smooth <= 60) v = want;        /* what is written on a figure goes with it: the 3D takes the same moments */
    }
    const Geo *a = S->has3d ? h->geo[S->geo % NGEO] : 0, *b = 0;
    float t = 0;
    if (a && (a->seq != S->geo || !a->first)) a = 0;
    if (a && smooth) {
        const Geo *g = h->geo[(S->geo + 1) % NGEO];
        if (g->seq == S->geo + 1 && g->first > a->first && g->first - a->first <= 4) {
            t = (float)((v - (double)a->first) / (double)(g->first - a->first));
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            if (t > 0) b = g;
        }
    }
    static Wipe wipe; const int wiped = o->remaster && wipe_at(h, S, v, period, smooth, &wipe), cut = wiped ? wipe.cut + 1 : 0;
    int same = h->fresh && h->last_cut == cut && h->last_frame == S->frame && h->last_geo == S->geo && h->last_t == t && h->last_mid[0] == (mid[0] ? mid[0]->made : 0) && h->last_mid[1] == (mid[1] ? mid[1]->made : 0) && !memcmp(&h->last_o, o, sizeof *o);
    if (same) { pthread_mutex_unlock(&h->mu); memcpy(out, h->last_img, sizeof h->last_img); return 0; }
    h->rd_frame = S->frame; h->rd_geo = a ? a->seq : 0; h->rd_mid[0] = mid[0]; h->rd_mid[1] = mid[1];
    for (int e = 0; e < 2; e++) h->last_mid[e] = mid[e] ? mid[e]->made : 0;
    pthread_mutex_unlock(&h->mu);
    picture(h, S, mid, wiped ? &wipe : 0, a, b, t, o, out);
    pthread_mutex_lock(&h->mu);
    h->rd_frame = h->rd_geo = 0; h->rd_mid[0] = h->rd_mid[1] = 0;
    const Shot *N = 0;                  /* the newest scene, which is shown some pictures from now */
    if (smooth && o->remaster && atomic_load(&h->hd) > 0) {
        for (int i = 0; i < NSHOT; i++) { const Shot *s = h->shot[i]; if (s->frame > S->frame && s->hd && s->geo > S->geo && h->geo[s->geo % NGEO]->seq == s->geo && (!N || s->frame > N->frame)) N = s; }
        if (N) { h->rd_frame = N->frame; h->rd_geo = N->geo; }
    }
    pthread_mutex_unlock(&h->mu);
    if (N) {
        const Geo *g = h->geo[N->geo % NGEO];
        hdgl_textures(N->hdt, g->n, &o->hd, g->first ? (int)(((double)g->first - v) * o->smooth / 60) : 1);
        gl_current(h->gl);
        pthread_mutex_lock(&h->mu); h->rd_frame = h->rd_geo = 0; pthread_mutex_unlock(&h->mu);
    }
    h->last_frame = S->frame; h->last_geo = S->geo; h->last_t = t; h->last_cut = cut; h->last_o = *o; h->fresh = 1;
    memcpy(h->last_img, out, sizeof h->last_img);
    return 1;
}

int hires_ahead(Hires *h, const HiresOptions *o) {
    if (o->smooth) return 0;
    pthread_mutex_lock(&h->mu);
    const Shot *S = h->ahead ? h->shot[h->ahead % NSHOT] : 0;
    const Geo *a = S ? h->geo[S->geo % NGEO] : 0;
    if (!a || a->seq != S->geo || !a->first) { pthread_mutex_unlock(&h->mu); return 0; }
    h->rd_frame = h->ahead; h->rd_geo = a->seq;
    pthread_mutex_unlock(&h->mu);
    if (S->hd) {
        int drew = 0;
        if (o->remaster && hd_works(h)) {
            HdSnap m = snap_of(h, S, 0, a, 0, 0);
            m.has3d = 1;
            m.turns = h->shot[(h->rd_frame - 1) % NSHOT]->turns;
            pthread_mutex_lock(&learnt_.mu);
            if (learnt_.fresh && S->loads == learnt_.loads) learnt_take(m.frame);
            drew = m.turns ? 0 : hd_layer(h, &m, o, h->hd_side, 1);
            pthread_mutex_unlock(&learnt_.mu);
            gl_current(h->gl);
            if (drew < 0) hd_failed(h);
        }
        pthread_mutex_lock(&h->mu);
        h->rd_frame = h->rd_geo = 0;
        pthread_mutex_unlock(&h->mu);
        return drew > 0;
    }
    int n = o->scale < 1 ? 1 : o->scale > HIRES_MAX ? HIRES_MAX : o->scale;
    Job J = {.h = h, .s = S, .n = n, .w = W * n, .hh = H * n, .gpu = o->gpu && chip_there(h) && gl_layers(h->gl), .textures = o->textures};
    h->tick++;
    int drew = layer(h, &J, S, a, 0, 0);
    pthread_mutex_lock(&h->mu);
    h->rd_frame = h->rd_geo = 0;
    pthread_mutex_unlock(&h->mu);
    return drew;
}
int hires_paint(Hires *h, const HiresPaint *p) {
    if (!chip_there(h)) return 0;
    if (!p->remastered) return gl_paint(h->gl, p);
    HdPicture pic = hdgl_picture(p->screen);
    HiresPaint q = *p;
    q.px = 0; q.tex = pic.tex; q.tw = pic.w; q.th = pic.h; q.fit = 1;
    return pic.tex && gl_paint(h->gl, &q);
}
void hires_own_effect(Hires *h, const char *source) { if (chip_there(h)) gl_own_effect(h->gl, source); }
int hires_effect(Hires *h, int k) { return chip_there(h) && gl_effect(h->gl, k); }
const char *hires_effect_error(Hires *h) { return h->gpu < 0 ? "the graphics chip can't be used here" : h->gl ? gl_effect_error(h->gl) : ""; }
void hires_rest(Hires *h) { if (h->gl) gl_rest(h->gl); }
int hires_straight(Hires *h) { return h->gl && gl_straight(h->gl); }
int hires_gpu(Hires *h, double *ms, const char **name) {
    if (atomic_load(&h->hd) > 0) { double t = hdgl_spent(); if (t > 0) h->hd_ms = h->hd_ms ? h->hd_ms + (t - h->hd_ms) * 0.1 : t; }
    *ms = h->gpu > 0 ? gl_ms(h->gl) + h->hd_ms : 0; *name = h->gpu > 0 ? gl_name(h->gl) : "";
    return h->gpu;
}
void hires_info(Hires *h, int *fps, int *pct) { *fps = atomic_load(&h->fps3d); *pct = atomic_load(&h->pct); }
