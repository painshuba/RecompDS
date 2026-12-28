/* Which pieces belong to a HUD.
 *
 * Pieces that touch, or stand in one row close together, are one group and go together. A group may go when it is small, near the left or the right edge, and has
 * nothing in the middle. It does when a world lies behind it, before which such a piece can be nothing else; or, where only 2D layers are there, when it was
 * seen to stand still while they moved. That is remembered by what the pieces look like, so that they are known when they come again, also while they slide in.
 *
 * What was decided for a piece holds as long as it is there, and for a while after: it is decided anew only where nobody sees it, in the dark or when the piece
 * has not been shown. New digits follow the group they come to; what wanders past a group does not. */
#include <stdlib.h>
#include <string.h>
#include "nds.h"
#include "hd_hud.h"
#include "learnt.h"

enum { NEW, STAYS, GOES };
typedef struct { s16 x, y, w, h; u32 kind, last, since; u16 calm; u8 is, ran; } Seen;
static Seen seen[HUD_PIECES * 2]; static int nseen;
static u32 at, dawn;                    /* the frame decided last, and the last one of which nothing was seen */
static u32 known[256], rover[256];      /* kinds that were a HUD's, and kinds that wander about */

const HudPiece *hud_last; int hud_count; HudScene hud_scene;

static HudPiece same[HUD_PIECES]; static HudScene then; static int nsame;       /* what was asked last, and answered */

static u32 slot(u32 k) { return (k * 2654435761u) >> 24; }
static void learn(u32 *set, u32 k) { set[slot(k)] = k; }
static int in(const u32 *set, u32 k) { return k && set[slot(k)] == k; }
void hud_forget(void) { nseen = 0; nsame = -1; dawn = 0; at = 0; memset(known, 0, sizeof known); memset(rover, 0, sizeof rover); }

void hud_learnt(Learnt *L) {
    const int back = L->way >= LEARNT_READ;
    if (L->way != LEARNT_FORGET) { learnt(L, known, sizeof known); learnt(L, rover, sizeof rover); }        /* these hold for the whole game */
    learnt_frame(L, &at); learnt_frame(L, &dawn); learnt(L, &nseen, sizeof nseen);
    if (back) { nsame = -1; if (nseen < 0 || nseen > HUD_PIECES * 2) nseen = 0; }
    for (int i = 0; i < HUD_PIECES * 2; i++) {
        Seen z = L->way == LEARNT_WRITE && i >= nseen ? (Seen){.last = L->now, .since = L->now} : seen[i];         /* the same bytes for the same things */
        learnt_frame(L, &z.last); learnt_frame(L, &z.since);
        const u32 last = z.last, since = z.since; learnt(L, &z, sizeof z);
        if (back) { z.last = last; z.since = since; if (z.is > GOES) z.is = NEW; seen[i] = z; }
    }
}

/* one line of things of the same height may have wider gaps: digits, words, and a digit that blinks */
static int touch(const HudPiece *a, const HudPiece *b) {
    const int row = a->y != b->y || a->h != b->h ? 3 : a->h < 9 ? 9 : a->h > 16 ? 16 : a->h;
    return a->x <= b->x + b->w + row && b->x <= a->x + a->w + row && a->y <= b->y + b->h + 3 && b->y <= a->y + a->h + 3;
}
typedef struct { int x0, y0, x1, y1; } Box;
static void add(Box *b, const HudPiece *p) {
    if (p->x < b->x0) b->x0 = p->x; if (p->y < b->y0) b->y0 = p->y;
    if (p->x + p->w > b->x1) b->x1 = p->x + p->w; if (p->y + p->h > b->y1) b->y1 = p->y + p->h;
}
#define EMPTY (Box){999, 999, -999, -999}
/* a long flat thing that the screen's edge cuts, or that ends there, and that leaves the other half alone: a name with a bar of life. Which edge, or 0 */
static int plate(const Box *b) {
    const int w = b->x1 - b->x0;
    if (w < 80 || w > 144 || w < (b->y1 - b->y0) * 3) return 0;
    return b->x0 <= 0 && b->x1 <= SCREEN_W / 2 ? -1 : b->x1 >= SCREEN_W && b->x0 >= SCREEN_W / 2 ? 1 : 0;
}
/* small and near an edge: which, or 0 */
static int near_edge(const Box *b) {
    if (plate(b)) return plate(b);
    if (b->x1 - b->x0 > 104 || b->y1 - b->y0 > 104) return 0;
    if (b->x0 <= 32 && b->x1 <= 112) return -1;
    if (b->x1 >= SCREEN_W - 32 && b->x0 >= SCREEN_W - 112) return 1;
    return 0;
}

static int on(const HudGo *g, int n, int out, int more, int x, int y) {         /* which piece is there, or -1 */
    for (int i = 0; i < n; i++) if (x >= g[i].x + g[i].to * out - more && x < g[i].x + g[i].w + g[i].to * out + more && y >= g[i].y - more && y < g[i].y + g[i].h + more) return i;
    return -1;
}
void hud_touch(HudTouch *t, const HudGo *g, int n, int out, int down, int *x, int *y) {
    enum { PLAIN, PIECE, PLACE, NEAR = 8 /* a button is hit a little beside its picture too */ };
    if (!down) { t->down = 0; return; }
    const int px = *x, py = *y, cx = px < 0 ? 0 : px > SCREEN_W - 1 ? SCREEN_W - 1 : px;
    if (!t->down) t->how = !out ? PLAIN : on(g, n, out, 2, px, py) >= 0 ? PIECE : on(g, n, 0, NEAR, cx, py) >= 0 ? PLACE : PLAIN;       /* what a finger does is settled where it comes down */
    t->down = 1;
    if (t->how == PIECE) {
        const int i = on(g, n, out, 8, px, py);
        if (i < 0) { t->how = PLAIN; return; }                  /* it was drawn off the piece, into the picture */
        const int to = px - g[i].to * out, x0 = g[i].x, x1 = g[i].x + g[i].w - 1;
        *x = to < x0 ? x0 : to > x1 ? x1 : to;
    } else if (t->how == PLACE) {                               /* the game still has the piece there, and the picture is seen: the nearest place beside it */
        if (on(g, n, 0, NEAR, cx, py) < 0) { t->how = PLAIN; return; }
        for (int d = 1; d < 104; d++) for (int k = 0; k < 4; k++) {
            const int qx = cx + (k == 0 ? d : k == 1 ? -d : 0), qy = py + (k == 2 ? -d : k == 3 ? d : 0);
            if (qx >= 0 && qx < SCREEN_W && qy >= 0 && qy < SCREEN_H && on(g, n, 0, NEAR, qx, qy) < 0) { *x = qx; *y = qy; return; }
        }
    }
}

void hud_decide(HudPiece *p, int n, const HudScene *c) {
    static u8 was[HUD_PIECES], ran[HUD_PIECES]; static u16 calm[HUD_PIECES]; static u32 since[HUD_PIECES]; static s16 up[HUD_PIECES], from[HUD_PIECES];
    if (n > HUD_PIECES) n = HUD_PIECES;
    hud_last = p; hud_count = n; hud_scene = *c;
    const u32 gone = c->frame - at;
    if (gone > 30) nseen = 0, dawn = c->frame;          /* the game was loaded, or not looked at */
    if (c->dark) dawn = c->frame;
    const int young = c->frame - dawn < 12;             /* a new place comes together over some frames, and its light is still low */
    if (!n && !nseen) { at = c->frame; return; }
    /* nothing is new: the same again */
    if (gone == 1 && !young && n == nsame && n == nseen && (c->frame & 15) && c->world == then.world && c->closed == then.closed) {
        int i = 0;
        while (i < n && p[i].x == same[i].x && p[i].y == same[i].y && p[i].w == same[i].w && p[i].h == same[i].h && p[i].kind == same[i].kind) i++;
        if (i == n) {
            for (i = 0; i < n; i++) { p[i].to = same[i].to; p[i].group = same[i].group; seen[i].last = c->frame; seen[i].calm = (u16)(seen[i].calm + (c->moves && seen[i].calm < 999)); }
            at = c->frame;
            return;
        }
    }
    /* each piece as it was before: at the same place, or a little further */
    for (int i = 0; i < n; i++) {
        const Seen *q = 0; int best = 99;
        for (int k = 0; k < nseen; k++) {
            const Seen *z = &seen[k]; const int now = z->last == at;
            if (z->w != p[i].w || z->h != p[i].h) continue;
            const int dx = abs(z->x - p[i].x), dy = abs(z->y - p[i].y), like = z->kind == p[i].kind;
            if (dx > 24 || dy > 24 || (!like && (dx || dy || !now))) continue;
            const int d = dx + dy + !like + 40 * !now;
            if (d < best) { best = d; q = z; }
        }
        p[i].to = 0; up[i] = (s16)i;
        was[i] = q ? q->is : NEW; since[i] = q && q->x == p[i].x && q->y == p[i].y ? q->since : c->frame; ran[i] = q ? q->ran : 0; calm[i] = q ? q->calm : 0;
        from[i] = q ? (s16)(p[i].x - q->x) : 0;
        if (from[i]) { calm[i] = 0; if (ran[i] < 200) ran[i] = (u8)(ran[i] + abs(from[i])); }
        else if (c->moves && calm[i] < 999) calm[i]++;
        if (c->dark || (young && was[i] == STAYS)) was[i] = NEW;
    }
    /* groups */
#define ROOT(i) ({ int r_ = (i); while (up[r_] != r_) r_ = up[r_] = up[up[r_]]; r_; })
    for (int i = 0; i < n; i++) for (int k = i + 1; k < n; k++) if (touch(&p[i], &p[k]) && (c->closed != 2 || (p[i].w <= 230 && p[k].w <= 230))) {      /* a bar of text is one thing, and what stands on it another */
         int a = ROOT(i), b = ROOT(k); if (a < b) up[b] = (s16)a; else up[a] = (s16)b; }
    int groups = 0;
    static Box box[HUD_PIECES];
    for (int i = 0; i < n; i++) box[i] = EMPTY;
    for (int i = 0; i < n; i++) add(&box[ROOT(i)], &p[i]);
    for (int i = 0; i < n; i++) groups += up[i] == i && near_edge(&box[i]);
    for (int g = 0; g < n; g++) {
        if (up[g] != g) continue;
        int goes = 0, parts = 0, stays = 0, fresh = 0, sure = 0, roams = 0, moved = 0, quiet = 0, old = 1; Box mine = EMPTY, more = EMPTY;
        for (int i = g; i < n; i++) if (ROOT(i) == g) {
            parts++; goes += was[i] == GOES; stays += was[i] == STAYS; fresh += was[i] == NEW;
            sure += in(known, p[i].kind); roams += in(rover, p[i].kind); moved += from[i] != 0 && ran[i] > 40;
            quiet += calm[i] > 40; old &= c->frame - since[i] > 90;
            if (was[i] == GOES) add(&mine, &p[i]);
            if (was[i] != STAYS) add(&more, &p[i]);
        }
        const int edge = near_edge(&box[g]);
        int to = edge, others = 0;                      /* others: do new pieces go with it? */
        if (goes) {
            const int all = near_edge(&more);
            if (all) to = all, others = 1; else to = near_edge(&mine);
        } else if (stays || !edge || (c->closed && !(c->closed == 2 && plate(&box[g]) && parts > 2))) to = 0;
        else {
            int row = 0;                                /* a line of text or a bar in parts, across the middle */
            for (int i = 0; i < n; i++) row += ROOT(i) != g && p[i].y < box[g].y1 && p[i].y + p[i].h > box[g].y0 && p[i].x < 144 && p[i].x + p[i].w > 112;
            const int flat = plate(&box[g]) && parts > 2;
            const int cut = !flat && (box[g].x0 < 0 || box[g].x1 > SCREEN_W) && (parts < 3 || (box[g].y1 > 64 && box[g].y0 < 128));      /* on its way in: a HUD's, or someone who walks */
            const int middle = !flat && box[g].y0 > 40 && box[g].y1 < SCREEN_H - 40;      /* halfway down: more likely an entry in a list */
            if (row || ((!sure || (plate(&box[g]) && !flat)) && (roams || middle || cut || !c->world || groups > 6))) to = 0;
            others = to != 0;
        }
        for (int i = g; i < n; i++) if (ROOT(i) == g) {
            p[i].group = (s16)g;
            if (to && (was[i] == GOES || (was[i] == NEW && others))) { p[i].to = (s8)to; was[i] = GOES; }
            else was[i] = STAYS;
            if (edge && !c->closed && (quiet || (c->world && old))) learn(known, p[i].kind);
            if (moved && !edge && (box[g].x0 > 48 && box[g].x1 < SCREEN_W - 48)) learn(rover, p[i].kind);
        }
    }
    /* what is not there now is kept in mind for a while */
    static Seen next[HUD_PIECES * 2]; int m = 0;
    for (int i = 0; i < n; i++) next[m++] = (Seen){p[i].x, p[i].y, p[i].w, p[i].h, p[i].kind, c->frame, since[i], calm[i], was[i], ran[i]};
    for (int k = 0; k < nseen && m < HUD_PIECES * 2; k++) {
        if (c->dark || seen[k].last == c->frame || c->frame - seen[k].last > (seen[k].is == GOES ? 120u : 8u)) continue;
        int there = 0;
        for (int i = 0; i < n && !there; i++) there = p[i].x == seen[k].x && p[i].y == seen[k].y && p[i].w == seen[k].w;
        if (seen[k].last == at && !there) for (int i = 0; i < n && !there; i++) there = from[i] && p[i].kind == seen[k].kind;   /* it is there, a little further */
        if (!there) next[m++] = seen[k];
    }
    memcpy(same, p, (size_t)n * sizeof *p); nsame = n; then = *c;
    memcpy(seen, next, (size_t)m * sizeof *next); nseen = m;
    at = c->frame;
}
