/* The columns beside the DS's screen, for a display that is wider.
 *
 * A 2D layer is a window on a map that often is larger than the screen, or repeats: what the DS would show if it were wider is known (gpu2d.c, HdSide).
 * But not all of it is meant to be seen: a logo, a dialogue or a menu on a map as wide as the screen would come back at the other edge, and the
 * second half of a larger one may hold another page. So each layer is judged by what it is like: does the drawing go on across the edge, does it
 * repeat like a pattern, has it been scrolled? Where too little of the sides can be told, they are plain: the picture's own colours at its edge
 * where they are even there, line by line, and black elsewhere. Nothing is made up, and the picture keeps its shape: it is never stretched. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "hd_int.h"
#include "learnt.h"

typedef struct {
    u16 cnt; s16 at, down, way; u8 seen, moved, still, slid /* 1, and 3 when sideways */, glide, brim, slant, goes, fills, last, ok[2], turn[2], calm[2], period, old, begins; s32 pos, start;     /* glide: for how many pictures on end it went sideways a little; goes: 1 a layer of that kind went on and on, 3 this one does; fills: how often its next column was seen being written, last: which; brim: 1 and 2 a side, 4 a map that comes round goes on there; ok: it goes on at that side; turn: for how many pictures it has looked otherwise; calm: for how many it has been so; period: a strip of it repeats after so many columns; begins: the scene began at the left end of its map, at column start, and has not been further left; old: what lies beyond that side was not written with the rest */
} Lay;
static struct { u32 frame; int known, shut, turn, engine, young, busy, uneven, old, box, page, calm, homeless, deep /* how often two layers went the same way at different speeds: a view with depth, and no list or page */; float to; u16 paint[2]; u8 pturn[2]; u16 small[24][32]; u8 over[24][32]; } mem[2];
static u32 drifts[16]; static int ndrifts;      /* layers that were seen drifting: engine, number and BGxCNT; they are known when they come again */
#define GOES (1u << 30)         /* on and on, so that it must fit itself where its map begins again */
u8 side_sheet[2][2][SCREEN_H];
int side_ends[2][2] = {{SIDE, SIDE}, {SIDE, SIDE}};   /* how many columns of a flat place there are beside each screen (hd_gl.c, flat_end) */
u8 side_home[2];                                /* the HUD is left where the DS has it: beside it is nothing but black or a colour */
float hd_side_to[2];                             /* how far each screen's sides are plain, 0 to 1, for tools */
u8 hd_side_why[2];                              /* and what speaks for it: 1 old things in the map, 2 lines that do not go on, 4 nothing there, 8 a frame before the 3D; 16: a world in 3D is seen at both edges; 32: no 3D beside it; 64: a layer is a box */
u32 hd_cuts[2];                                 /* how many cuts each screen had, for tools */
u8 hd_three_why[2];                             /* why the 3D does not go on: 1 there is none, 2 it does not reach the edges, 4 a sheet lies over it, 8 its shapes end at both edges */
static Lay lays[2][4];          /* by engine: a game that swaps its screens takes its layers along */

/* in a few words why a screen's sides are plain, for the line of numbers over the picture; 0 when they are not */
int hires_sides(int screen, char *out, size_t size) {
    static const char *const by[8] = {"old map", "2D ends", "nothing there", "2D frame", 0, 0, "box"}, *const three[4] = {0, "3D ends short", "3D sheet", "3D cut at the edges"};
    size_t n = 0; out[0] = 0;
    if (hd_side_to[screen] <= 0) return 0;
    const int why = hd_side_why[screen], own = why & 32 ? hd_three_why[screen] : 0;
    for (int i = 0; i < 12; i++) {
        const char *w = i < 8 ? why >> i & 1 ? by[i] : 0 : own >> (i - 8) & 1 ? three[i - 8] : 0;
        if (w && n < size) n += (size_t)snprintf(out + n, size - n, "%s%s", n ? ", " : "", w);
    }
    if (!n) snprintf(out, size, "%s", "from before");
    return 1;
}

static int apart(u16 a, u16 b) {                /* 0 alike to 93; one there and the other clear: 40 */
    if (!((a | b) & 0x8000)) return 0;
    if ((a ^ b) & 0x8000) return 40;
    return abs((a & 31) - (b & 31)) + abs((a >> 5 & 31) - (b >> 5 & 31)) + abs((a >> 10 & 31) - (b >> 10 & 31));
}
/* does the drawing go on across the edge? 1 yes, 0 no, -1 there is nothing at it. clash: lines where one drawing meets another */
static int goes_on(const HdSide *S, int bg, int k, int *clash) {
    int seam = 0, near = 0, rows = 0, hard = 0;
    *clash = 0;
    for (int y = 0; y < SCREEN_H; y++) {
        const HdSide *D = &S[y];
        if (D->on != 1 || !D->kind[bg]) continue;
        const u16 *in = D->in[bg][k], *o = D->bg[bg][k];
        u16 a = k ? in[SIDE_IN - 1] : in[0], b = k ? o[0] : o[SIDE - 1];
        if (!((a | b) & 0x8000)) continue;
        rows++;
        int d = apart(a, b), e = 0;
        for (int i = 0; i < 7; i++) {           /* how much it changes from pixel to pixel nearby */
            e += k ? apart(in[SIDE_IN - 1 - i], in[SIDE_IN - 2 - i]) + apart(o[i], o[i + 1]) : apart(in[i], in[i + 1]) + apart(o[SIDE - 1 - i], o[SIDE - 2 - i]);
        }
        seam += d * 14; near += e; hard += d > 12; *clash += d > 12 && (a & b & 0x8000) && d * 14 > e * 2;
    }
    if (rows < 6) return -1;
    return seam <= near * 2 + rows * 14 * 2 || hard * 12 <= rows;
}
/* A drawing that lies across the seam of a map as wide as the screen, as a cloud does on a sky that comes round: a part of it at each edge of the screen, which fit
 * line by line, with a slanting outline there, and nothing round it. A bar from edge to edge has a straight one. */
static int across_seam(const HdSide *S, int bg) {
    int rows = 0, not = 0, clear = 0, slant[2] = {0, 0};
    for (int y = 0; y < SCREEN_H; y++) {
        const HdSide *D = &S[y]; if (D->on != 1 || !D->kind[bg]) continue;
        const u16 *l = D->in[bg][0], *r = D->in[bg][1] + SIDE_IN - 1; const int a = l[0] >> 15, b = r[0] >> 15;
        clear += !a && !b; rows += a && b; not += a != b || (a && apart(l[0], r[0]) > 12);
        for (int k = 0; k < 2; k++) { int c = 0; for (int i = 0; i < SIDE_IN; i++) c += (k ? r[-i] : l[i]) >> 15; slant[k] += c && c < SIDE_IN; }
    }
    return rows >= 4 && clear > 90 && not * 4 <= rows && slant[0] > 2 && slant[1] > 2;
}
/* A sky laid over a curve: a map as wide as the screen that is scrolled further from line to line, always the same way. Where it comes round lies at another place
 * in every line, on the screen for some, so it was drawn to come round. */
static int curved(const HdSide *S, int bg) {
    int lines = 0, way = 0, off = 0;
    for (int y = 1; y < SCREEN_H; y++) if (S[y].on == 1 && S[y - 1].on == 1 && S[y].kind[bg] && S[y - 1].kind[bg]) {
        const int d = (s8)(S[y].at[bg] - S[y - 1].at[bg]); lines++;
        if (abs(d) > 4) off++; else way += d;
    }
    if (lines < 150 || off > 2 || abs(way) < 40) return 0;
    for (int y = 1; y < SCREEN_H; y++) { const int d = (s8)(S[y].at[bg] - S[y - 1].at[bg]); off += abs(d) <= 4 && d * way < 0; }
    return off <= 2;
}
/* A box on a map as wide as the screen: line after line of it lies across the middle of the screen and ends short of both edges, about as far from the one as from the other, or at the same column
 * all the way down. A box never comes round, and what the layer did before, or another one that had its place, says nothing about it: it may slide in as slowly as a sky does. */
static int boxed(const HdSide *S, const HdRec (*rec)[SCREEN_W], int bg) {
    int even = 0, rows = 0, edge = 0, straight = 0, run[2] = {0, 0}, was[2] = {-1, -1};
    for (int y = 0; y < SCREEN_H; y++) {
        const HdSide *D = &S[y]; int at[2] = {0, 0}, across = 0;
        if (D->on != 1 || !D->kind[bg]) continue;
        if ((D->in[bg][0][0] | D->in[bg][1][SIDE_IN - 1]) & 0x8000) { edge++; continue; }
        for (int x = 48; x < SCREEN_W - 32; x += 40) across += rec[y][x].id1 == bg || rec[y][x].id2 == bg;       /* there may be text on it */
        while (at[0] < SIDE && !(D->bg[bg][1][at[0]] & 0x8000)) at[0]++;           /* beyond an edge is the other one again */
        while (at[1] < SIDE && !(D->bg[bg][0][SIDE - 1 - at[1]] & 0x8000)) at[1]++;
        for (int k = 0; k < 2; k++) { run[k] = across > 2 && at[k] < SIDE && at[k] == was[k] ? run[k] + 1 : 0; was[k] = at[k]; if (run[k] > straight) straight = run[k]; }
        rows += at[0] < SIDE || at[1] < SIDE;
        even += across > 3 && at[0] < SIDE && at[1] < SIDE && abs(at[0] - at[1]) < 16;
    }
    return edge < 3 && (even > 15 || (even > 5 && even * 4 >= rows * 3) || straight > 19);
}
/* the line is plain near that edge */
static int plain(const u16 *in, int k) {
    const u16 *p = k ? in + SIDE_IN - 4 : in;
    if (!(p[0] & 0x8000)) return 0;
    for (int i = 1; i < 4; i++) if (p[i] != p[0]) return 0;
    return 1;
}
/* A soft light over everything: at that edge there is nothing in it that has an outline, from the first line to the last. Its colours at the edge go on, line by line */
static int glow(const HdSide *S, int bg, int k) {
    for (int y = 0; y < SCREEN_H; y++) {
        if (S[y].on != 1 || !S[y].kind[bg]) return 0;
        const u16 *p = S[y].in[bg][k], *up = S[y ? y - 1 : 0].in[bg][k];
        for (int x = 0; x < SIDE_IN; x++) if (!(p[x] & 0x8000) || apart(p[x], p[x ? x - 1 : 0]) > 3 || apart(p[x], up[x]) > 3) return 0;
    }
    return 1;
}
/* A strip across the screen (chequers, a border) whose pattern does not fit the map's width: after p columns the line looks the same, wherever nothing lies on it */
static int repeats(const HdRec *r, int bg, int p) {
    int n = 0, not = 0;
    for (int x = 0; x + p < SCREEN_W; x++) if (r[x].id1 == bg && r[x + p].id1 == bg) { n++; if (r[x].c1 != r[x + p].c1 && ++not > 3) return 0; }
    return n > 96;
}
static int strip_row(const HdSide *D, const HdRec *r, int bg) { return D->on == 1 && D->kind[bg] && !(D->again[bg] >> 7) && r[4].id1 == bg && r[SCREEN_W - 5].id1 == bg && (D->in[bg][0][0] & D->in[bg][1][SIDE_IN - 1] & 0x8000); }
/* the lines of it that are such a strip, six and more together */
static int strips(const HdSide *S, const HdRec (*rec)[SCREEN_W], int bg, Lay *L, int fresh, u32 frame, u8 *rows) {
    int n = 0, tried = 0;
    memset(rows, 0, SCREEN_H);
    for (int i = 0; i < SCREEN_H; i += 4) {     /* some lines in each picture, until it is known */
        const int y = (i + (int)(frame % SCREEN_H * 37)) % SCREEN_H;        /* and from another one on in each */
        if (!strip_row(&S[y], rec[y], bg)) continue;
        if (L->period && repeats(rec[y], bg, L->period)) { n = 1; break; }
        if (tried++ >= (fresh ? 24 : 3)) continue;
        int p = 5; while (p <= 64 && !repeats(rec[y], bg, p)) p++;
        if (p <= 64) { L->period = (u8)p; n = 1; break; }
    }
    if (!n) return 0;
    n = 0;
    for (int y = 0, from = 0; y <= SCREEN_H; y++) {
        if (y < SCREEN_H && strip_row(&S[y], rec[y], bg) && repeats(rec[y], bg, L->period)) continue;
        if (y - from >= 6) { memset(rows + from, 1, (size_t)(y - from)); n += y - from; }
        from = y + 1;
    }
    return n;
}
/* Where a level's ground stops beside the screen: its pattern goes on just as it is up to one column, and from there on is nothing. A pit has a drawn edge; this is where
 * the level's map ends, as far as anyone was to see it. The lines of it, and the first empty column counted from the screen, or -1 */
static int torn(const HdSide *S, const HdRec (*rec)[SCREEN_W], int bg, int k, Lay *L, int fresh, u32 frame, u8 *rows) {
    static u8 now[SCREEN_H]; int n = 0, at = -1;
    for (int y = 0; y < SCREEN_H; y++) n += S[y].on == 1 && S[y].kind[bg] && !(S[y].bg[bg][k][k ? SIDE - 1 : 0] & 0x8000) && S[y].in[bg][k][k ? SIDE_IN - 1 : 0] & 0x8000;
    if (n < 6 || n > 120 || !strips(S, rec, bg, L, fresh, frame, now)) return -1;       /* a wall all the way down is the end of a tower, not a cut */
    for (int pass = 0, votes = 0; pass < 2; pass++) for (int y = 0; y < SCREEN_H; y++) if (now[y]) {
        const u16 *o = S[y].bg[bg][k]; int c = 0, x = SIDE;
        while (c < SIDE && o[k ? c : SIDE - 1 - c] & 0x8000) c++;
        while (x > c && !(o[k ? x - 1 : SIDE - x] & 0x8000)) x--;
        for (int i = L->period; i < c; i++) if (o[k ? i : SIDE - 1 - i] != o[k ? i - L->period : SIDE - 1 - i + L->period]) x = SIDE;
        for (int i = 0; i < L->period && i < c; i++) { const int in = k ? SCREEN_W + i - L->period : L->period - 1 - i; if (rec[y][in].id1 == bg && (rec[y][in].c1 | 0x8000) != o[k ? i : SIDE - 1 - i]) x = SIDE; }
        if (!pass) { if (x != c || c == SIDE) continue; if (!votes) at = c; votes += c == at ? 1 : -1; }
        else rows[y] = x == c && c == at && c < SIDE;
    } else if (pass) rows[y] = 0;
    n = 0; for (int y = 0; at >= 0 && y < SCREEN_H; y++) n += rows[y];
    if (n < 6 || !rows[SCREEN_H - 2]) return -1;        /* the ground reaches down to the screen's lower edge; a ledge in a wall does not */
    for (int y = SCREEN_H - 2; y >= 0; y--) if (rows[y + 1] && !rows[y] && S[y].on == 1 && S[y].kind[bg]) {        /* and the grass on it, which has gaps */
        const u16 *o = S[y].bg[bg][k]; int there = 0, off = 0;
        for (int i = at; i < SIDE; i++) off += (o[k ? i : SIDE - 1 - i] >> 15) * 99;
        for (int x = 0; x + L->period < SCREEN_W; x++) { const HdRec *p = &rec[y][x], *q = p + L->period; const int a = p->id1 == bg, b = q->id1 == bg; there += a && b; off += a != b || (a && p->c1 != q->c1); }
        if (there > 16 && off < 32) rows[y] = 2;
    }
    return at;
}
/* a map that was filled for the screen alone: all there is ends at one column beside it */
static int ends(const HdSide *S, int bg, int k) {
    int there = 0, past[SIDE / 8 + 1] = {0};
    for (int y = 0; y < SCREEN_H; y++) {
        if (S[y].on != 1 || !S[y].kind[bg]) continue;
        const u16 *o = S[y].bg[bg][k];
        there += (k ? S[y].in[bg][k][SIDE_IN - 1] : S[y].in[bg][k][0]) >> 15;
        for (int i = 0; i < SIDE; i++) if (o[k ? i : SIDE - 1 - i] & 0x8000) past[i / 8]++;
    }
    int i = SIDE / 8;
    while (i && !past[i - 1]) i--;
    return there >= 24 && i * 8 < SIDE - 8 && (i == 0 || past[i - 1] >= there * 2);
}
static int anything(const HdSide *S, int bg, int k) {
    int c = 0;
    for (int y = 0; y < SCREEN_H; y += 2) if (S[y].on == 1 && S[y].kind[bg]) for (int x = 0; x < SIDE; x += 3) c += S[y].bg[bg][k][x] >> 15;
    return c;
}
/* there is more of the map beside the other edge, which fits: it is one filled for more than the screen, and where nothing lies there is nothing */
static int filled(const HdSide *S, int bg, int k) { int clash; return goes_on(S, bg, k, &clash) > 0 && clash < 4 && !ends(S, bg, k) && anything(S, bg, k) > 99; }
/* a map that is shown larger or smaller than it is, or turned: it is looked at as a whole, and where it ends it ends */
static int sized(const HdSide *D, int bg) { const s32 *A = D->lies[bg > 2]; return D->kind[bg] == 2 && (A[0] != 256 || A[1] || A[2]); }
/* A frame before the 3D (a helmet, a cockpit) that sways with the player is drawn a little wider than the screen, and its map ends there at one column:
 * how many columns are there beside the screen, or -1 when it does not end like that. The last of them goes on. */
static int brim(const HdSide *S, int bg, int k, int was) {
    int rows = 0, there = 0, e = 0;
    for (int y = 0; y < SCREEN_H; y++) if (S[y].on == 1 && S[y].kind[bg]) {     /* from outside in, and never again where one line has something already */
        const u16 *o = S[y].bg[bg][k]; int i = SIDE;
        while (i > e && !(o[k ? i - 1 : SIDE - i] & 0x8000)) i--;
        if (i > e) { e = i; rows = 1; } else if (e && o[k ? e - 1 : SIDE - e] & 0x8000) rows++;
        if (e == SIDE) return -1;
    }
    if (!e && !was) return -1;
    for (int y = 0; y < SCREEN_H; y++) if (S[y].on == 1 && S[y].kind[bg]) there += S[y].in[bg][k][k ? SIDE_IN - 1 : 0] >> 15;
    return there >= 24 && (!e || rows * 3 >= there * 2) ? e : -1;
}
/* a map as wide as the screen whose other half is nothing but upright stripes there: that side by side with itself brings no thing back */
static int stripes(const HdSide *S, int bg, int k) {
    const u16 *a = S[0].bg[bg][k]; int unlike = 0;
    for (int x = 0; x < SIDE; x++) if (!(a[x] & 0x8000)) return 0;
    for (int y = 0; y < SCREEN_H; y++) if (S[y].on != 1 || !S[y].kind[bg] || (memcmp(S[y].bg[bg][k], a, sizeof S[y].bg[bg][k]) && ++unlike > 2)) return 0;
    return 1;
}
/* A game with a level larger than its map writes the next column of tiles into it just before that comes into sight, and a wider display sees it happen, with what
 * is left of another place beyond. What a tile's line looked like is kept by its place in the map: a column beside the screen that is another at once, where
 * all nearer ones are as before, was written there. Twice, at two places, and the layer does not go on. */
static struct { u16 v[64][64]; u32 at[64]; } tiles[2][4];
static u32 fills[16]; static int nfills;        /* layers that did: like drifts */
static struct { s32 to[2]; int cols; } reach_[2][4];     /* how far to the left and to the right a level has been seen in this scene, and how many columns came into sight beyond that and were there already: a map may be filled wider than it was, or
                                                 * another level's is (widen.c makes the game write further out, where it can) */
static int written(const HdSide *S, int e, int bg, u32 frame) {        /* the column of the map, or -1 */
    int col = -1;
    for (int k = 0; k < 2; k++) {
        const int at = S[96].at[bg], first = 8 - (at & 7) & 7;
        int n = 0, clean = 1, got = -1;
        for (int i = -2; i < 5; i++) {          /* from the last one that is all inside to the outermost that the display shows */
            const int sx = k ? SCREEN_W + first + 8 * i : first - 8 * (i + 1), c = (sx + at) >> 3 & 63;
            const int in = sx >= 0 && sx + 8 <= SCREEN_W, o = in ? (k ? sx - SCREEN_W + SIDE_IN : sx) : k ? sx - SCREEN_W : sx + SIDE;
            if (o < 0 || o + 8 > (in ? SIDE_IN : SIDE) || (!in && (k ? sx < SCREEN_W : sx + 8 > 0))) continue;
            const int known = frame - tiles[e][bg].at[c] < 5; int off = 0;
            for (int y = (3 - S[96].down[bg]) & 7; y < SCREEN_H; y += 8) {
                if (S[y].on != 1 || S[y].kind[bg] != 1 || S[y].at[bg] != at || S[y].down[bg] != S[96].down[bg]) continue;
                const u16 *p = (in ? S[y].in[bg][k] : S[y].bg[bg][k]) + o; u32 h = 0;
                for (int j = 0; j < 8; j++) h = h * 31 + p[j];
                u16 *v = &tiles[e][bg].v[c][(y + S[y].down[bg]) >> 3 & 63], now = (u16)(h ^ h >> 16);
                off += known && *v != now; *v = now;
            }
            tiles[e][bg].at[c] = frame; n++;
            if (off > 4 && clean && n > 1 && got < 0) got = c;
            if (off) clean = 0;
        }
        if (got >= 0) col = got;
    }
    return col;
}
/* the outermost column of tiles there is one tile over and over, with a drawing in it, and the screen's own edge is not: a part of the map that was never filled */
static int unfilled(const HdSide *S, int bg, int k) {
    const HdSide *D = &S[96]; if (D->kind[bg] != 1 || D->round[bg]) return 0;
    const int x0 = k ? (SIDE - 8) - ((D->at[bg] + SCREEN_W + SIDE - 8) & 7) : (8 - ((D->at[bg] - SIDE) & 7)) & 7, first = (8 - (D->down[bg] & 7)) & 7;
    int drawn = 0, own = 0;
    for (int y = first; y < SCREEN_H; y++) {
        if (S[y].on != 1 || S[y].kind[bg] != 1 || S[y].at[bg] != D->at[bg] || S[y].down[bg] != D->down[bg]) return 0;
        const u16 *p = S[y].bg[bg][k] + x0, *q = S[first + (y - first) % 8].bg[bg][k] + x0;
        if (memcmp(p, q, 16)) return 0;
        for (int x = 0; x < 8; x++) drawn |= p[x] != S[first].bg[bg][k][x0];
        own += y >= first + 8 && memcmp(S[y].in[bg][k], S[y - 8].in[bg][k], sizeof S[y].in[bg][k]) != 0;
    }
    return drawn && own > 60;
}
/* how far a layer went, when a pattern is put back by a tile of 64 now and then */
static int short_way(int d) { return abs(d) > 60 && abs(d) < 68 ? d - (d < 0 ? -64 : 64) : d; }

/* The windows' edges beside the screen. A game moves them to wipe one scene over another, or draws a circle that closes; it stops at the DS's edge, and so
 * an edge that is there may be anywhere beyond. Where it is told by the lines above and below it, by the circle they make, and by how fast it went. */
#define FAR 600
typedef struct { u32 frame; int known, round; float x[2][SCREEN_H], v[2], cx, cy, r, dr; } Win;
static Win wins[2][2];
static int less(const void *a, const void *b) { return (*(const float *)a > *(const float *)b) - (*(const float *)a < *(const float *)b); }
static int held(float x) { return x <= SIDE_HID ? -1 : x >= SCREEN_W - SIDE_HID ? 1 : 0; }
/* how much further towards side a each line is than the next one, from line y on; 0 where the edge does not run out of the screen there */
static float slope(const float *x, const s8 *at, int y, int by, int a) {
    int n = 0;
    while (n < 7 && y + (n + 1) * by >= 0 && y + (n + 1) * by < SCREEN_H && !at[y + n * by] && !at[y + (n + 1) * by] && (x[y + n * by] - x[y + (n + 1) * by]) * (float)a >= 0) n++;
    if (y < 0 || y >= SCREEN_H || !n) return 0;
    float s = (x[y] - x[y + n * by]) * (float)a / (float)n;
    return s > 0 && (float)a * (x[y] - 128) + 2 * s + 1 >= 128 - SIDE_HID ? s : 0;
}
static void edges(const HdSide *S, u32 frame, int w, Win *W) {
    static float x[2][SCREEN_H]; static s8 at[2][SCREEN_H];             /* at: held at the left (-1) or the right (1), inside (0), or no window on the line (2) */
    const u32 since = frame - W->frame;
    const int goes = W->known && since >= 1 && since <= 4;
    int inside = 0;
    for (int y = 0; y < SCREEN_H; y++) for (int i = 0; i < 2; i++) {
        const HdSide *D = &S[y];
        if (D->on != 1 || !(D->won >> w & 1)) { at[i][y] = 2; x[i][y] = FAR; continue; }
        int a = held(D->wx[w][i]);
        at[i][y] = (s8)a; x[i][y] = a ? (float)a * FAR : D->wx[w][i]; inside += !a;
    }
    /* a circle? half its width h on line y: h*h + y*y goes up evenly with y */
    float cx = W->cx; int both = 0, round = 0; float mid = 0;
    for (int y = 0; y < SCREEN_H; y++) if (!at[0][y] && !at[1][y]) { mid += (x[0][y] + x[1][y]) / 2; both++; }
    if (both) cx = mid / (float)both;
    if (both || (goes && W->round)) {
        double n = 0, sy = 0, sz = 0, syy = 0, syz = 0;
        for (int y = 0; y < SCREEN_H; y++) for (int i = 0; i < 2; i++) if (!at[i][y]) {
            double h = x[i][y] - cx, z = h * h + (double)y * y;
            n++; sy += y; sz += z; syy += (double)y * y; syz += y * z;
        }
        double det = n * syy - sy * sy;
        if (n >= 8 && det > 1) {
            double b = (n * syz - sy * sz) / det, c = (sz - b * sy) / n, cy = b / 2, rr = c + cy * cy, off = 0;
            for (int y = 0; y < SCREEN_H; y++) for (int i = 0; i < 2; i++) if (!at[i][y]) {
                double q = rr - (y - cy) * (y - cy), h = q > 0 ? sqrt(q) : 0;
                off += fabs(h - fabs((double)x[i][y] - cx));
            }
            if (rr > 16 && off / n < 1.6 && cy > -64 && cy < 256) {
                round = 1;
                float r = (float)sqrt(rr);
                W->dr = goes && W->round ? (r - W->r) / (float)since : 0;
                W->r = r; W->cx = cx; W->cy = (float)cy;
            }
        }
    }
    if (!round && !inside && goes && W->round && W->dr > 0 && W->r < 230) { round = 1; W->r += W->dr * (float)since; }          /* grown over the whole screen, and not yet over the display */
    W->round = round;
    if (round) {
        for (int y = 0; y < SCREEN_H; y++) {
            float q = W->r * W->r - ((float)y - W->cy) * ((float)y - W->cy), h = q > 0 ? sqrtf(q) : 0;
            if (at[0][y] == -1) x[0][y] = fminf(SIDE_HID, W->cx - h);
            if (at[1][y] == 1) x[1][y] = fmaxf(SCREEN_W - SIDE_HID, W->cx + h);
        }
    } else for (int i = 0; i < 2; i++) {
        /* how fast it goes: what most lines do that were inside before and still are */
        static float d[SCREEN_H]; int n = 0;
        for (int y = 0; y < SCREEN_H; y++) if (goes && !at[i][y] && W->x[i][y] > -FAR && W->x[i][y] < FAR) d[n++] = (x[i][y] - W->x[i][y]) / (float)since;
        if (n > 7) { qsort(d, (size_t)n, sizeof *d, less); W->v[i] = d[n / 2]; }
        else if (!goes) W->v[i] = 0;
        for (int y = 0; y < SCREEN_H; y++) {
            if (at[i][y] != 1 && at[i][y] != -1) continue;
            const int a = at[i][y]; int z = y;
            while (z + 1 < SCREEN_H && at[i][z + 1] == a) z++;
            /* lines y to z are held. The slope that led there goes on, from above and from below */
            float up = 0, down = 0; int u = 0, o = 0;
            up = slope(x[i], at[i], y - 1, -1, a); u = up > 0;
            down = slope(x[i], at[i], z + 1, 1, a); o = down > 0;
            for (int l = y; l <= z; l++) {
                float to = FAR;
                if (u) to = fminf(to, (float)a * x[i][y - 1] + up * (float)(l - y + 1));
                if (o) to = fminf(to, (float)a * x[i][z + 1] + down * (float)(z + 1 - l));
                const float was = W->x[i][l];
                if (!u && !o && goes && was > -FAR && was < FAR && W->v[i] * (float)a > 0) to = (was + W->v[i] * (float)since) * (float)a;       /* it went out here: on it goes */
                const float least = a > 0 ? SCREEN_W - SIDE_HID : -SIDE_HID;
                if (to < least) to = least;
                x[i][l] = to >= 400 ? (float)a * FAR : to * (float)a;
            }
            y = z;
        }
    }
    memcpy(W->x, x, sizeof x);
    W->known = 1; W->frame = frame;
}

/* the colour that most of the picture's edge has, or else black; the same for a while, whatever moves there */
static u16 most_there(const HdRec (*rec)[SCREEN_W], int screen, int k, int fresh) {
    int c = 0, votes = 0; u16 most = 0, *p = &mem[screen].paint[k]; u8 *t = &mem[screen].pturn[k];
    for (int y = 0; y < SCREEN_H; y++) { const u16 v = rec[y][k ? 251 : 4].c1; if (!c) most = v; c += v == most ? 1 : -1; }
    for (int y = 0; y < SCREEN_H; y++) votes += rec[y][k ? 251 : 4].c1 == most;
    if (votes * 5 < SCREEN_H * 3) most = 0;
    if (fresh || *t == 255 || most == *p) *p = most, *t = 0; else if (++*t > 8) *p = most, *t = 0;
    return *p;
}
/* The plain sides: they close from the display's edges inwards, and open the same way. */
static void plain_sides(const HdSnap *n, const HdRec (*rec)[SCREEN_W], int screen, int fresh, HdRec out[SCREEN_H][2 * SIDE]) {
    const int wide = (int)(mem[screen].to * SIDE + .5f);
    static HdRec own[2][SCREEN_H]; int even = 1;
    if (!wide) { mem[screen].uneven = -1; return; }
    for (int k = 0; k < 2; k++) {
        int rows = 0, steps = 0, last = -1;
        for (int y = 0; y < SCREEN_H; y++) {
            const HdRec *r = &rec[y][k ? SCREEN_W - 12 : 4]; int same = r->pos3d || !n->has3d || !(r->fl & HD_SOLID3D);
            for (int x = 1; x < 8 && same; x++) same = !memcmp(&r[x], r, sizeof *r);
            if (!same) continue;
            own[k][y] = *r; own[k][y].pos3d = 3;
            if (last >= 0) steps += apart(own[k][last].c1 | 0x8000, r->c1 | 0x8000) > 9;
            for (int i = last + 1; i < y; i++) own[k][i] = own[k][last < 0 ? y : last];         /* something small that touches the edge */
            last = y; rows++;
        }
        for (int i = last + 1; i < SCREEN_H && last >= 0; i++) own[k][i] = own[k][last];
        even &= rows >= SCREEN_H - 12 && steps <= 14;
    }
    /* once black, black for as long as the scene is there */
    if (fresh || mem[screen].uneven < 0) mem[screen].uneven = even ? 0 : 10; else if (mem[screen].uneven < 10) mem[screen].uneven = even ? 0 : mem[screen].uneven + 1;
    const int black = mem[screen].uneven >= 10 || mem[screen].old;
    u16 one[2] = {most_there(rec, screen, 0, fresh), most_there(rec, screen, 1, fresh)};
    if (one[0] != one[1] || mem[screen].old) one[0] = one[1] = 0;          /* two sides of different colours are no frame; and what a place has at its edge changes as it scrolls */
    for (int y = 0; y < SCREEN_H; y++) for (int k = 0; k < 2; k++) {
        const HdRec v = black || (!even && !own[k][y].pos3d) ? (HdRec){one[k], 0, 5, 5, 3, 0} : own[k][y];
        HdRec *o = out[y] + (k ? 2 * SIDE - wide : 0);
        for (int x = 0; x < wide; x++) o[x] = v;
    }
}

static u16 took[SCREEN_H][SCREEN_W]; static int copy[2];         /* copy: by engine, as side_copy found it */
void side_took(const HdSnap *n) { memcpy(took, n->taken, sizeof took); }
int side_copy(const HdSnap *n, int e) {              /* n NULL: none is kept */
    if (!n) return copy[e] = 0;
    const HdSide *S = n->beside[e]; int bg = 2, all = 0, off = 0, plain_ = 0;
    while (bg < 4 && (S[96].on != 1 || S[96].kind[bg] != 2 || S[96].round[bg])) bg++;
    for (int y = 0; bg < 4 && y < SCREEN_H; y += 3) {
        if (S[y].on != 1 || S[y].kind[bg] != 2) return copy[e] = 0;
        const int mos = S[y].cnt[bg] >> 6 & 1, gx = mos ? S[y].grain[0] : 1, gy = mos ? S[y].grain[1] : 1; const s32 *A = S[y].lies[bg > 2];
        for (int x = y & 3; x < SCREEN_W; x += 4) {
            const int u = x - x % gx, v = y - y % gy, tx = (A[4] + A[0] * u + A[1] * v) >> 8, ty = (A[5] + A[2] * u + A[3] * v) >> 8;
            if (tx < 0 || ty < 0 || tx >= SCREEN_W || ty >= SCREEN_H) continue;
            const u16 was = took[ty][tx];
            const HdRec *r = &n->rec[e][y][x]; const int two = r->id1 != bg; if (two && r->id2 != bg) continue;
            all++; off += ((two ? r->c2 : r->c1) ^ was) & 0x7FFF ? 1 : 0; plain_ += !((was ^ took[96][128]) & 0x7FFF);
        }
    }
    return copy[e] = bg < 4 && all > 400 && off * 50 <= all && plain_ * 10 < all * 9 ? bg : 0;
}

/* the colour a note is seen in, white or black where the light is all the way up or down */
static u16 looks(const HdSnap *n, int e, int y, const HdRec *r) {
    const HdLine *H = &n->line[e][y]; const int by = (r->fl & 1) && H->bldcnt >> r->id1 & 1 && H->ey > 15 ? H->effect : 0;
    if (by > 1 || (H->mf > 15 && H->mb)) return (H->mf > 15 && H->mb ? H->mb == 1 : by == 2) ? 0x7FFF : 0;
    return r->c1;
}
/* the same layers as before, which have moved a little, if at all: a map drawn finely (roofs seen from above) is new nearly everywhere then, and is no other scene */
static int scrolls(const HdSide *D, const Lay *l) {
    int moved = 0;
    for (int bg = 0; bg < 4 && D->on == 1; bg++) if (D->kind[bg]) {
        const int ax = abs((s16)((D->at[bg] - l[bg].at) << 7) >> 7), ay = abs((s16)((D->down[bg] - l[bg].down) << 7) >> 7);
        if (!l[bg].seen || l[bg].cnt != D->cnt[bg] || ax > 23 || ay > 23) return 0;
        moved |= ax | ay;
    }
    return moved != 0;
}
/* for tools: what is known of an engine's layer, in one line; 0 when it is not shown */
int side_layer(int e, int bg, char *out, size_t size) {
    const Lay *L = &lays[e][bg]; if (!L->seen) return 0;
    snprintf(out, size, "%c%d %04x at %d,%d ok %d%d slid %d moved %d goes %d fills %d old %d still %d calm %d,%d begins %d", 'A' + e, bg, L->cnt, L->at, L->down, L->ok[0], L->ok[1], L->slid, L->moved, L->goes, L->fills, L->old, L->still, L->calm[0], L->calm[1], L->begins);
    return 1;
}
static u8 begin[2][4][SCREEN_H], crossed[2][2][SCREEN_H + 1]; static int left[2][2];

void side_learnt(Learnt *L) {
    const int back = L->way >= LEARNT_READ;
    if (L->way != LEARNT_FORGET) { learnt(L, drifts, sizeof drifts); learnt(L, &ndrifts, sizeof ndrifts); learnt(L, fills, sizeof fills); learnt(L, &nfills, sizeof nfills); }          /* these hold for the whole game */
    learnt(L, lays, sizeof lays); learnt(L, begin, sizeof begin); learnt(L, crossed, sizeof crossed); learnt(L, left, sizeof left);
    learnt(L, side_home, sizeof side_home); learnt(L, hd_side_to, sizeof hd_side_to);
    for (int k = 0; k < 2; k++) {
        learnt_frame(L, &mem[k].frame); u32 f = mem[k].frame; learnt(L, &mem[k], sizeof mem[k]);
        if (back) { mem[k].frame = f; mem[k].engine &= 1; if (!(mem[k].to >= 0 && mem[k].to <= 1)) mem[k].to = 0; if (!(hd_side_to[k] >= 0 && hd_side_to[k] <= 1)) hd_side_to[k] = 0; side_home[k] = side_home[k] != 0;
            int *const small[] = {&mem[k].turn, &mem[k].young, &mem[k].busy, &mem[k].uneven, &mem[k].calm, &mem[k].homeless, &mem[k].deep}; for (int i = 0; i < 7; i++) if (*small[i] < 0 || *small[i] > 9999) *small[i] = 0; }
        for (int bg = 0; bg < 4; bg++) {
            learnt(L, tiles[k][bg].v, sizeof tiles[k][bg].v); for (int c = 0; c < 64; c++) learnt_frame(L, &tiles[k][bg].at[c]);
            if (back && (abs(lays[k][bg].pos) > 1 << 24 || abs(lays[k][bg].start) > 1 << 24)) lays[k][bg].pos = lays[k][bg].start = 0;
            if (back && (lays[k][bg].period < 5 || lays[k][bg].period > 64)) lays[k][bg].period = 0;
        }
        for (int w = 0; w < 2; w++) {
            Win *W = &wins[k][w]; learnt_frame(L, &W->frame); f = W->frame; learnt(L, W, sizeof *W);
            if (back) { W->frame = f; if (!learnt_ok(W->x[0], 2 * SCREEN_H, FAR) || !learnt_ok(W->v, 2, 1e4f) || !learnt_ok(&W->cx, 4, 1e4f)) W->known = 0, W->cx = 128; }
        }
        if (back) for (int i = 0; i < 2; i++) if (left[k][i] < 0 || left[k][i] > SIDE + 4) left[k][i] = 0;
    }
}
float side_read(const HdSnap *n, int e, int screen, int three, HdRec out[SCREEN_H][2 * SIDE]) {
    const HdSide *S = n->beside[e];
    const HdRec (*rec)[SCREEN_W] = n->rec[e];
    static u16 flat[4][2][SCREEN_H];            /* lines of a layer that does not go on, but is plain at the edge: that colour does */
    for (int w = 0; w < 2; w++) edges(S, n->frame, w, &wins[e][w]);
    if (!S[0].on || !S[SCREEN_H - 1].on) {           /* not noted, as in the first picture of all: that says nothing about the scene */
        memset(out, 0, sizeof(HdRec) * SCREEN_H * 2 * SIDE); return 0; }
    int cut = 0, one = 1, fresh = !mem[screen].known || mem[screen].engine != e || n->frame - mem[screen].frame > 30;
    for (int y = 0; y < 24; y++) for (int x = 0; x < 32; x++) {
        const HdRec *r = &rec[y * 8 + 4][x * 8 + 4];
        u16 v = r->pos3d || !three ? r->c1 : 0x8000;             /* a 3D layer with nothing in it counts for nothing */
        one &= looks(n, e, y * 8 + 4, r) == looks(n, e, 4, &rec[4][4]);
        const u16 was = mem[screen].over[y][x] || !three ? mem[screen].small[y][x] : 0x8000;           /* the picture before, seen the same way: that the 3D goes or comes is no cut by itself */
        cut += was != v; mem[screen].small[y][x] = r->c1; mem[screen].over[y][x] = r->pos3d != 0;
    }
    fresh |= cut > 460 && mem[screen].busy < 230 && !scrolls(&S[96], lays[e]);               /* more than half of it is new, and it was not so all the time: a pattern that scrolls is no cut */
    mem[screen].busy = (mem[screen].busy * 3 + cut) / 4;
    const int cut_ = fresh; hd_cuts[screen] += (u32)cut_;
    if (fresh) for (int bg = 0; bg < 4; bg++) lays[e][bg].slid = 0;
    if (cut_) mem[screen].deep = 0;
    if (fresh) mem[screen].young = 20;          /* a new scene comes together over some pictures */
    else if (mem[screen].young) { mem[screen].young--; fresh = 1; }
    { static int roomy; if (n->roomy > 1 && roomy < 2) { memset(fills, 0, sizeof fills); for (int i = 0; i < 8; i++) lays[i >> 2][i & 3].fills = 0; } roomy = n->roomy; }          /* what was seen of its maps before holds no more */
    const int place = n->filled && n->frame - n->filled < 90;         /* a level whose map has just been written, sides and all: no need to wait until it scrolls */
    memset(flat, 0, sizeof flat);
    static u8 strip[4][SCREEN_H]; memset(strip, 0, sizeof strip);
    /* begin: by engine: lines of a level's ground at its beginning; they stay when a gap comes into sight at the other side */
    static struct { s16 col; u8 on[SCREEN_H]; } stop[2][4][2];       /* where its ground stops, as a column of the map, and the lines of it */
    int rim[4][2]; memset(rim, -1, sizeof rim);
    int written_now = 0, page = 0;
    int went = 0, apart_from = 0;               /* how far down the layers went that did, and whether they did not go together */
    int boxes = 0, before = 0;                  /* the layers in front of the 3D */
    if (three && S[96].on == 1 && S[96].is3d) for (int i = 0; i < S[96].nseq && S[96].id[i]; i++) before |= 1 << S[96].id[i];
    int paged = S[96].on == 1;                  /* every layer lies just at a page of its map: a place that is played in does not for long */
    for (int bg = 0; paged && bg < 4; bg++) paged = !S[96].kind[bg] || !(S[96].at[bg] & 255);
    for (int bg = 0; bg < 4; bg++) {
        Lay *L = &lays[e][bg];
        const HdSide *D = &S[96];
        if (D->on != 1 || !D->kind[bg]) { L->seen = 0; continue; }
        const u32 name = 1u << 31 | (u32)e << 20 | (u32)bg << 16 | D->cnt[bg];
        if (L->cnt != D->cnt[bg]) { *L = (Lay){.cnt = D->cnt[bg], .at = D->at[bg], .down = D->down[bg]}; for (int i = 0; i < 16; i++) if ((drifts[i] & ~GOES) == name) { if (drifts[i] == name) L->moved = 99; else L->goes = 1; } }
        int wrote = 0;
        if (!D->round[bg] && D->kind[bg] == 1) {
            if (L->fills < 2) for (int i = 0; i < 16; i++) if (fills[i] == name) L->fills = 2;
            const int c = written(S, e, bg, n->frame);
            if (c >= 0 && L->fills < 2 && c != L->last && L->slid) { L->last = (u8)c; if (++L->fills == 2) fills[nfills++ & 15] = name; }
            wrote = c >= 0;
        }
        const int box = D->round[bg] && boxed(S, rec, bg);
        if (box) { L->moved = L->goes = 0; boxes = 1; for (int i = 0; i < 16; i++) if ((drifts[i] & ~GOES) == name) drifts[i] = 0; }
        if (!L->seen) L->goes &= 1;                 /* another one may have that place now: it is to move first */
        const int ax = (s16)((D->at[bg] - L->at) << 7) >> 7, ay = (s16)((D->down[bg] - L->down) << 7) >> 7, dy = abs(ay); int by = abs(ax);
        if (dy > by) by = dy;
        if (ay && dy < 24 && L->seen) { apart_from |= went && ay != went && ay * went > 0; went = ay; }
        /* slowly and on and on, aslant for a while or once all the way round: no box comes in like that */
        const int sx = short_way(ax), sy = short_way(ay), way = sx * L->way >= 0 ? abs(L->way) + abs(sx) : 0;
        if (by && abs(sx) < 3 && abs(sy) < 3) {
            L->slant = sx && sy && sx * L->way >= 0 ? (u8)(L->slant + (L->slant < 99)) : sx || sy ? 0 : L->slant;
            L->way = (s16)(sx < 0 || (!sx && L->way < 0) ? -way : way);
            if (L->goes && L->seen) L->goes = 3;
        } else if (by || L->still > 8) L->way = L->slant = 0;
        if (by && (abs(sx) > 8 || abs(sy) > 8)) L->goes &= 1;
        if (L->still > 120) L->goes = 0;
        if (!L->goes && !box && L->seen && (L->slant > 6 || way > 256)) { L->goes = 3; drifts[ndrifts++ & 15] = name | GOES; }
        if (by && L->moved == 99) L->moved = 100;           /* 99: known from before, and not seen to move since; 100: it stays so */
        if (by) {
            if (by < 3 && L->still > 1 && !box) { if (L->moved < 98 && ++L->moved == 3) drifts[ndrifts++ & 15] = name; }      /* slowly: a sky, not a box that comes in */
            else if (L->moved < 100) L->moved = 0;
            L->still = 0; L->glide = ax && abs(ax) < 12 ? (u8)(L->glide + (L->glide < 99)) : 0; if (by < 24 && (!fresh || L->glide > 3)) L->slid |= ax ? 3 : 1;
        } else { L->glide = 0; if (L->still < 250) L->still++; }
        L->at = D->at[bg]; L->down = D->down[bg];
        /* A level begins some way inside its map, and what lies before that no one was to see: often its ground does not reach there */
        if (!L->seen || fresh) L->pos = L->start = D->at[bg]; else L->pos += ax;
        if (L->pos < L->start) L->start = L->pos;           /* the furthest left it has been: the view may come from the right, and come back later */
        s32 *seen = reach_[e][bg].to;
        if (!L->seen || fresh) seen[0] = seen[1] = L->pos, reach_[e][bg].cols = 0;
        if (wrote) reach_[e][bg].cols = 0;
        for (int k = 0; k < 2; k++) if (k ? L->pos > seen[1] : L->pos < seen[0]) { reach_[e][bg].cols += wrote ? 0 : abs((L->pos >> 3) - (seen[k] >> 3)); seen[k] = L->pos; }
        if (reach_[e][bg].cols > 7 && L->fills) { L->fills = 0; for (int i = 0; i < 16; i++) if (fills[i] == name) fills[i] = 0; }
        L->begins = !D->round[bg] && L->start > 0 && L->start <= 64 && L->pos < L->start + SIDE;
        if (place && !D->round[bg] && D->kind[bg] == 1 && !L->slid) L->slid = 1;
        int moved = L->moved > 2, slid = L->slid, lines = 0, again[5] = {0}, pattern = 0, clear = 0;
        for (int y = 0; y < SCREEN_H; y++) if (S[y].on == 1 && S[y].kind[bg] && !(S[y].again[bg] >> 7)) { lines++; for (int k = 0; k < 5; k++) again[k] += S[y].again[bg] >> k & 1; }
        /* two or four alike with nothing round them are a menu's buttons, not a pattern */
        for (int y = 0; y < SCREEN_H; y++) if (S[y].on == 1 && S[y].kind[bg]) clear += !(S[y].in[bg][0][0] & 0x8000) || !(S[y].in[bg][1][SIDE_IN - 1] & 0x8000);
        for (int k = 0; k < (clear > 8 ? 3 : 5); k++) pattern |= lines > 7 && again[k] * 10 >= lines * 9;
        if (before >> bg & 1 && !D->round[bg]) for (int k = 0; k < 2; k++) { rim[bg][k] = brim(S, bg, k, L->brim >> k & 1); if (rim[bg][k] > 0) L->brim |= (u8)(1 << k); }
        const int seam = D->round[bg] && !pattern && !box && (across_seam(S, bg) || curved(S, bg));
        /* a sky whose clouds were seen to go on across the seam stays one when it is moved up or down at once and shows fewer of them there */
        if (cut_ || box) L->brim &= 3; else if (seam) L->brim |= 4;
        const int old_there = L->old = before >> bg & 1 ? 0 : (S[0].alone[bg] & (u8)((anything(S, bg, 0) != 0) | (anything(S, bg, 1) != 0) << 1)) | unfilled(S, bg, 0) | unfilled(S, bg, 1) << 1;
        for (int k = 0; k < 2; k++) {
            int clash, go = goes_on(S, bg, k, &clash), ok;
            if (D->round[bg]) ok = pattern || seam || (L->brim & 4 && go) || L->goes > 1 || (moved && (go > 0 || (go < 0 && L->moved != 99))) || (go > 0 && stripes(S, bg, k));
            /* a larger map: what has been scrolled is a place, and goes on. What has not may be another page, or not filled in there. That an object begins or
             * ends just at the edge says nothing. */
            else if (L->fills > 1) { ok = 0; written_now = 1; }
            else if (old_there >> k & 1) ok = 0;            /* the game leaves out what is there */
            else if (slid) ok = 1;
            else {
                /* pages side by side in a map: one that does not go on in the next, or that has its edge just there. What other layers have there belongs to the next page, too */
                const int apart_ = !go && paged && (clash > 7 || anything(S, bg, k) > 40);
                page |= apart_; ok = go < 0 || (paged && mem[screen].page) ? !anything(S, bg, k) : !apart_ && clash < 20 && (sized(D, bg) || !ends(S, bg, k) || filled(S, bg, !k));
            }
            const int kept = bg && copy[e] == bg;
            if (kept) ok = 1;
            if (cut_ || !L->seen) L->calm[k] = 0; else if (ok == L->ok[k]) L->calm[k] += L->calm[k] < 99;
            /* while a scene comes together it may change at once, but what held for some pictures is not turned by a single one */
            if (fresh && L->seen && ok != L->ok[k] && L->calm[k] > 3 && !(ok && D->round[bg]) && !(box || kept || L->fills > 1 || old_there >> k & 1)) { if (++L->turn[k] > 2) L->ok[k] = (u8)ok, L->turn[k] = L->calm[k] = 0; }
            else if (!L->seen || fresh || box || kept || L->fills > 1 || old_there >> k & 1) L->ok[k] = (u8)ok, L->turn[k] = 0;
            else if (ok == L->ok[k]) L->turn[k] = 0;
            else if (++L->turn[k] > 8) L->ok[k] = (u8)ok, L->turn[k] = 0;
            if (L->ok[k] || old_there >> k & 1) continue;
            if (go > 0 && !clash && glow(S, bg, k)) { for (int y = 0; y < SCREEN_H; y++) flat[bg][k][y] = S[y].in[bg][k][k ? SIDE_IN - 1 : 0]; continue; }
            int some = 0, even = 0, steps = 0, bands = 0; static u8 whole[SCREEN_H];  /* a bar or a box; a drawing would leave stripes */
            for (int y = 0; y < SCREEN_H; y++) if (S[y].on == 1 && S[y].kind[bg] && (whole[y] = 0, S[y].in[bg][k][k ? SIDE_IN - 1 : 0] & 0x8000)) { some++; even += plain(S[y].in[bg][k], k);
                int all = 1; for (int x = 1; x < SIDE_IN; x++) all &= S[y].in[bg][k][x] == S[y].in[bg][k][0];
                whole[y] = (u8)all;
                steps += y && !all && apart(S[y].in[bg][k][k ? SIDE_IN - 1 : 0], S[y - 1].in[bg][k][k ? SIDE_IN - 1 : 0]) > 9; }
            if (even * 8 < some * 7 || steps > 14) continue;
            u16 most = 0; int c = 0, votes = 0;  /* a tint over everything, with something drawn on it here and there, goes on as the tint */
            for (int y = 0; y < SCREEN_H; y++) if (S[y].on == 1 && S[y].kind[bg]) { u16 v = S[y].in[bg][k][k ? SIDE_IN - 1 : 0]; if (!c) most = v; c += v == most ? 1 : -1; }
            for (int y = 0; y < SCREEN_H; y++) votes += S[y].on == 1 && S[y].kind[bg] && S[y].in[bg][k][k ? SIDE_IN - 1 : 0] == most;
            for (int y = 0; y < SCREEN_H; y++) bands += S[y].on == 1 && S[y].kind[bg] && whole[y] && S[y].in[bg][k][0] != most && (S[y].in[bg][k][0] & 0x8000);
            if ((most & 0x8000) && votes > 110 && bands < 12) { for (int y = 0; y < SCREEN_H; y++) flat[bg][k][y] = most; continue; }
            for (int y = 0, from = 0; y <= SCREEN_H; y++) {
                if (y < SCREEN_H && S[y].on == 1 && S[y].kind[bg] && plain(S[y].in[bg][k], k) && (!three || rec[y][128].id1 == bg || rec[y][128].id2 == bg)) continue;        /* before 3D: a bar all across, not the corner of a frame */
                if (y - from >= 6) for (int i = from; i < y; i++) flat[bg][k][i] = S[i].in[bg][k][k ? SIDE_IN - 1 : 0];
                from = y + 1;
            }
        }
        if (!L->begins || !L->ok[0] || fresh || dy > 23) memset(begin[e][bg], 0, sizeof begin[e][bg]);
        else if (ay) { static u8 went_[SCREEN_H]; memcpy(went_, begin[e][bg], sizeof went_); for (int y = 0; y < SCREEN_H; y++) begin[e][bg][y] = y + ay >= 0 && y + ay < SCREEN_H && went_[y + ay]; }        /* they go with the ground */
        if (L->begins && L->ok[0]) {
            static u8 now_[SCREEN_H]; int lone = 1; strips(S, rec, bg, L, fresh, n->frame, now_); for (int y = 0; y < SCREEN_H; y++) begin[e][bg][y] |= now_[y];
            for (int y = SCREEN_H - 8; y < SCREEN_H; y++) lone &= !begin[e][bg][y] && S[y].in[bg][0][0] >> 15;        /* a path alone, with nothing of the ground under it, is not to stand out over the end */
            if (lone) memset(begin[e][bg], 0, sizeof begin[e][bg]);
        }
        for (int k = 0; k < 2; k++) {
            static u8 now_[SCREEN_H]; const int c = !sized(D, bg) && !D->round[bg] && L->ok[k] && L->slid ? torn(S, rec, bg, k, L, fresh, n->frame, now_) : -1;
            const int col = (k ? D->at[bg] + SCREEN_W + c : D->at[bg] - 1 - c) & 511, was = (k ? stop[e][bg][k].col - D->at[bg] - SCREEN_W : D->at[bg] - 1 - stop[e][bg][k].col) & 511;
            if (fresh || ay || !L->ok[k] || !L->slid || was >= SIDE || (c >= 0 && col != stop[e][bg][k].col)) memset(&stop[e][bg][k], 0, sizeof stop[e][bg][k]);
            if (c >= 0) { stop[e][bg][k].col = (s16)col; for (int y = 0; y < SCREEN_H; y++) if (now_[y]) stop[e][bg][k].on[y] = now_[y]; }
        }
        if (D->kind[bg] == 1 && (!L->ok[0] || !L->ok[1]) && !L->slid && L->fills < 2) strips(S, rec, bg, L, fresh, n->frame, strip[bg]);
        L->seen = 1;
    }
    mem[screen].page = page; mem[screen].deep += apart_from && mem[screen].deep < 99;
    three = fresh ? three >> 1 : three & 1;
    /* a sheet of sprites over everything */
    int sheet[2] = {0, 0};
    for (int y = 0; y < SCREEN_H; y++) for (int k = 0; k < 2; k++) {
        const HdRec *r = &rec[y][k ? 255 : 0], *q = &rec[y][k ? 247 : 8];
        sheet[k] += r->id1 == 4 && q->id1 == 4 && r->c1 == q->c1 && r->fl == q->fl;
    }
    int over = sheet[0] > 170 && sheet[1] > 170;
    /* or one with every other line left out, which is how some make a tint */
    static u8 lined[SCREEN_H]; HdRec tint = {0}; int comb = 0;
    #define TINT(x) (r[x].id1 == 4 && r[x].c1 == tint.c1 && r[x].fl == tint.fl)
    if (!over && sheet[0] > 32 && sheet[1] > 32) {
        int votes = 0, by[2] = {0, 0}, bare = 0;
        for (int y = 0; y < SCREEN_H; y++) { const HdRec *r = rec[y]; if (!votes) tint = r[0]; votes += TINT(0) && TINT(8) && TINT(247) && TINT(255) ? 1 : votes && r[0].id1 == 4 ? -1 : 0; }
        for (int y = 0; y < SCREEN_H; y++) { const HdRec *r = rec[y]; lined[y] = (TINT(0) || TINT(8)) && (TINT(247) || TINT(255)); by[y & 1] += lined[y]; }
        const int odd = by[1] > by[0];
        /* something may lie on it, or slide out over the edge: there is no line where the edge shows what lies behind */
        for (int y = odd; y < SCREEN_H; y += 2) if (!lined[y]) { const HdRec *r = rec[y]; bare += (r[0].id1 != 4 && r[8].id1 != 4) || (r[247].id1 != 4 && r[255].id1 != 4); lined[y] = 1; }
        comb = by[odd] >= 40 && by[!odd] < 3 && bare < 4;
        if (comb) for (int y = !odd; y < SCREEN_H; y += 2) lined[y] = 0;
    }
    /* where a sprite lay across the edge before the tint (crossed): what is left of it beside the screen lies before it, too. Games stop it there, just out of sight: it goes on, left columns further by now */
    if (!comb) memset(crossed[screen], 0, sizeof crossed[screen]), left[screen][0] = left[screen][1] = 0;
    else for (int k = 0; k < 2; k++) {
        int now = 0, was = 0;
        for (int y = 0; y < SCREEN_H; y++) if (lined[y]) { const HdRec *r = rec[y] + (k ? 255 : 0); was |= crossed[screen][k][y]; if (r->id1 == 4 && (r->c1 != tint.c1 || r->fl != tint.fl)) now = crossed[screen][k][y] = crossed[screen][k][y + 1] = 1; }
        for (int d = 1; (was || now) && d > -2; d -= 2) for (int y = d > 0 ? 1 : SCREEN_H - 2; y >= 0 && y < SCREEN_H; y += d) if (!crossed[screen][k][y] && crossed[screen][k][y - d]) {        /* and all of it: its corners may not reach the edge */
            int any = 0; for (int x = 0; x < SIDE; x++) any |= S[y].obj[k][x]; crossed[screen][k][y] = any >> 15 & 1;
        }
        left[screen][k] = now ? 0 : was && left[screen][k] < SIDE ? left[screen][k] + 5 : left[screen][k];
    }
    #undef TINT
    /* a picture put together from sprites, from edge to edge: like any other picture as large as the screen */
    int tiled = 0;
    for (int y = 0; y < SCREEN_H; y++) { const HdRec *r = rec[y]; tiled += r[2].id1 == 4 && r[64].id1 == 4 && r[128].id1 == 4 && r[192].id1 == 4 && r[253].id1 == 4; }
    const int mosaic = tiled > 150 && !over && !comb;
    /* bars of sprites from edge to edge */
    static u8 bar[SCREEN_H]; memset(bar, 0, sizeof bar);
    if (!over && !comb) for (int y = 0, from = 0; y <= SCREEN_H; y++) {
        const HdRec *r = rec[y < SCREEN_H ? y : 0]; int like = 0;
        #define LIKE(x) (r[x].id1 == 4 && r[x].c1 == r[0].c1 && r[x].fl == r[0].fl)
        if (y < SCREEN_H && LIKE(0) && LIKE(4) && LIKE(8) && LIKE(247) && LIKE(251) && LIKE(255)) for (int x = 12; x < 244; x += 4) like += LIKE(x);
        #undef LIKE
        if (like > 28) continue;                /* half of it: there may be text on it */
        if (y - from >= 6 || (!from && y)) memset(bar + from, 1, (size_t)(y - from));
        from = y + 1;
    }
    /* what a panel that ends at the edge hides there on every line is not to come out beside it */
    int shut[2] = {0, 0};
    #define ENDS(r, k, y) ((r)->id1 < 4 && !lays[e][(r)->id1].ok[k] && !flat[(r)->id1][k][y] && rim[(r)->id1][k] < 0 && ((r)->pos3d || !three))
    for (int bg = 0; bg < 4; bg++) for (int k = 0; k < 2; k++) {
        int hid = 0, shown = 0;
        for (int y = 0; y < SCREEN_H && !shown; y++) if (S[y].on == 1 && S[y].kind[bg] && S[y].in[bg][k][k ? SIDE_IN - 5 : 4] & 0x8000) {
            const HdRec *r = &rec[y][k ? 251 : 4];
            if (ENDS(r, k, y) && r->id1 != bg && !(r->id2 == bg && (r->fl & 1) && (n->line[e][y].bldcnt >> 6 & 3) == 1 && n->line[e][y].bldcnt >> r->id1 & 1)) hid++; else shown = 1;
        }
        if (hid && !shown) shut[k] |= 1 << bg;
    }
    int bad[2] = {0, 0}, old[2] = {0, 0}, framed = 0; static u8 open_[SCREEN_H][2 * SIDE]; memset(open_, 0, sizeof open_);         /* open_: nothing goes on there, and no window hides it */ const int all = 2 * SCREEN_H;
    for (int y = 0; y < SCREEN_H; y++) {
        const HdSide *D = &S[y];
        for (int k = 0; k < 2; k++) {
            HdRec *o = out[y] + k * SIDE;
            const HdRec *edge = &rec[y][k ? 255 : 0];
            if (edge->id1 == 5 && edge->pos3d == 3) edge = &rec[y][k ? 251 : 4];        /* some games hide the outermost columns */
            if (D->on != 1) {                       /* a picture, not layers: black goes on */
                for (int x = 0; x < SIDE; x++) o[x] = (HdRec){edge->c1, 0, 5, 5, 3, 0};
                bad[k] += edge->c1 != 0 || rec[y][k ? 247 : 8].c1 != 0;
                continue;
            }
            framed += edge->pos3d && edge->id1 < 4 && !lays[e][edge->id1].ok[k] && !flat[edge->id1][k][y] && !strip[edge->id1][y];
            int hole = 0;
            /* from where to where on this side each window is, so that the mask is one for a stretch of columns; in it a layer is known to count or not */
            int in[2][2] = {{0, 0}, {0, 0}};
            for (int w = 0; w < 2; w++) if (D->won >> w & 1) {
                const float *lo = &wins[e][w].x[0][y], *hi = &wins[e][w].x[1][y]; const float at = (float)(k ? SCREEN_W : -SIDE) + .5f;
                int x0 = 0, x1;
                while (x0 < SIDE && !((float)x0 + at >= *lo)) x0++;
                for (x1 = x0; x1 < SIDE && (float)x1 + at < *hi;) x1++;
                in[w][0] = x0; in[w][1] = x1;
            }
            /* a figure turning before a painted page: where the page shows at the edge and does not go on, there is nothing beside it but the backdrop. Told as a scene begins, not while a game is being played */
            const int bare = (fresh || mem[screen].shut) && three && !edge->pos3d && edge->id1 < 4 && edge->id1 && !(edge->fl & HD_SOLID3D) && !lays[e][edge->id1].ok[k];
            const int blank = (mosaic && edge->id1 == 4) || !((edge->id1 == 4 ? edge->id2 : edge->id1) == 5 && !(edge->pos3d == 0 && !three && (edge->fl & HD_SOLID3D)));
            int panel = 99; if (ENDS(edge, k, y)) for (int i = 0; i < D->nseq; i++) if (D->id[i] == edge->id1) panel = i;        /* sprites behind it stay there, too */
            for (int from = 0, to; from < SIDE; from = to) {
                int m = D->wm[k];
                to = SIDE;
                for (int w = 1; w >= 0; w--) if (in[w][1] > in[w][0]) {
                    if (from >= in[w][0] && from < in[w][1]) m = D->wi[w];
                    for (int c = 0; c < 2; c++) if (in[w][c] > from && in[w][c] < to) to = in[w][c];
                }
                const u16 *px[8]; u16 one[8]; u8 what[8], num[8], pr[8]; int ns = 0;      /* what: 0 the 3D, 1 columns, 2 one colour, 3 sprites */
                for (int i = 0; i < D->nseq; i++) {
                    const int b = D->id[i];
                    if (!(m >> b & 1) || shut[k] >> b & 1 || (b == 4 && i > panel)) continue;
                    num[ns] = (u8)b; pr[ns] = D->pr[i]; px[ns] = 0; one[ns] = 0;
                    if (b == 0 && D->is3d) what[ns] = 0;
                    else if (b == 4) { what[ns] = 3; px[ns] = D->obj[k]; }
                    else if (D->sway[b]) {              /* what came round, and nothing more */
                        static u16 came[4][SIDE]; const int far = k ? -D->sway[b] : D->sway[b];
                        for (int x = 0; x < SIDE; x++) came[b][x] = (k ? x : SIDE - 1 - x) < far ? D->bg[b][k][x] : 0;
                        what[ns] = 1; px[ns] = came[b];
                    } else if (rim[b][k] >= 0) {          /* as far as it goes, and its last column from there on */
                        static u16 brim_[4][SIDE]; const u16 *own = D->bg[b][k]; const int far = rim[b][k];
                        const u16 last = far ? own[k ? far - 1 : SIDE - far] : D->in[b][k][k ? SIDE_IN - 1 : 0];
                        for (int x = 0; x < SIDE; x++) brim_[b][x] = (k ? x : SIDE - 1 - x) < far ? own[x] : last;
                        what[ns] = 1; px[ns] = brim_[b];
                    } else if (!lays[e][b].ok[k] && strip[b][y]) {
                        static u16 on_[4][SIDE]; const int by = lays[e][b].period;
                        for (int x = 0; x < SIDE; x++) { int at = k ? SCREEN_W + x : x - SIDE; do at += k ? -by : by; while (at < 0 || at >= SCREEN_W); for (int j = 0; j < 4 && rec[y][at].id1 != b; j++) { const int a2 = at + (k ? -by : by); if (a2 < 0 || a2 >= SCREEN_W) break; at = a2; } on_[b][x] = rec[y][at].c1 | 0x8000; }
                        what[ns] = 1; px[ns] = on_[b];
                    } else if (!k && begin[e][b][y] && lays[e][b].period) {
                        static u16 first[4][SIDE]; const int by = lays[e][b].period;
                        for (int x = SIDE - 1; x >= 0; x--) {
                            first[b][x] = D->bg[b][0][x]; if (first[b][x] & 0x8000 || D->at[b] + x - SIDE >= lays[e][b].start) continue;
                            int at = x - SIDE; while (at < 0) at += by; for (int j = 0; j < 4 && at + by < SCREEN_W && rec[y][at].id1 != b; j++) at += by;
                            first[b][x] = rec[y][at].c1 | 0x8000;
                        }
                        what[ns] = 1; px[ns] = first[b];
                    } else if (stop[e][b][k].on[y] && lays[e][b].period && lays[e][b].ok[k]) {
                        static u16 past[4][SIDE]; const int by = lays[e][b].period;
                        for (int i = 0; i < SIDE; i++) {
                            const int x = k ? i : SIDE - 1 - i; past[b][x] = D->bg[b][k][x]; if (past[b][x] & 0x8000) continue;
                            int at = k ? SCREEN_W + x : x - SIDE; do at += k ? -by : by; while (at < 0 || at >= SCREEN_W);
                            for (int j = 0; j < 4 && rec[y][at].id1 != b && (k ? at >= by : at + by < SCREEN_W); j++) at += k ? -by : by;
                            if (rec[y][at].id1 == b || stop[e][b][k].on[y] == 1) past[b][x] = rec[y][at].c1 | 0x8000;
                        }
                        what[ns] = 1; px[ns] = past[b];
                    } else if (b && copy[e] == b) { what[ns] = 2; one[ns] = 0x8000; }              /* its colours come from what was kept */
                    else if (lays[e][b].ok[k]) { what[ns] = 1; px[ns] = D->bg[b][k]; }
                    else { one[ns] = flat[b][k][y]; if (!(one[ns] & 0x8000)) continue; what[ns] = 2; }
                    ns++;
                }
                for (int x = from; x < to; x++) {
                    const int ox = !crossed[screen][k][y] ? x : k ? x - left[screen][k] : x + left[screen][k];
                    u16 c[2] = {D->backdrop, D->backdrop}; u8 id[2] = {5, 5}; int f = 0, ps = 16; u8 fl = (u8)(m >> 5 & 1);
                    if (over || bar[y] || (comb && lined[y] && !(crossed[screen][k][y] && ox >= 0 && ox < SIDE && D->obj[k][ox] & 0x8000 && D->oprio[k][ox] < 4))) { const HdRec *v = comb && lined[y] ? &tint : edge; c[0] = v->c1; id[0] = 4; f = 1; fl = (u8)((fl & 1) | (v->fl & ~3)); }
                    for (int i = 0; i < ns; i++) {
                        u16 v;
                        if (!what[i] && (k ? x : SIDE - 1 - x) >= side_ends[screen][k]) continue;
                        if (!what[i]) { if (ps == 16) ps = f; fl |= HD_SOLID3D; continue; }
                        if (f == 2) continue;
                        if (what[i] == 1) v = px[i][x];
                        else if (what[i] == 2) v = one[i];
                        else {
                            if (ox < 0 || ox >= SIDE || D->oprio[k][ox] != pr[i]) continue;
                            v = px[i][ox];
                            if ((v & 0x8000) && !f && D->osemi[k][ox]) fl |= (u8)(D->osemi[k][ox] == 2 ? HD_OBJALPHA | (D->oeva[k][ox] - 1) << 4 : HD_SEMI);
                        }
                        if (v & 0x8000) { c[f] = v & 0x7FFF; id[f++] = num[i]; }
                    }
                    o[x] = (HdRec){c[0], c[1], id[0], id[1], (u8)(ps > 1 ? 3 : ps), fl};
                    /* nothing but the backdrop there, though the edge shows something and no window hides it */
                    const int none = id[0] == 5 && (!(ps <= 1 && three) || bare) && blank;
                    hole += none; open_[y][k * SIDE + x] = (u8)(none && edge->id1 < 5 && (m >> edge->id1 & 1));
                }
            }
            const int b = edge->id1;             /* a level that ends at the edge for want of its next tiles */
            const int film = !three && D->is3d && !edge->pos3d && (edge->fl & HD_SOLID3D) && side_sheet[screen][k][y];           /* a film, or a picture, that the 3D shows */
            const int late = b < 4 && (edge->pos3d || !(three && (edge->fl & HD_SOLID3D))) && !lays[e][b].ok[k] && rim[b][k] < 0 && !flat[b][k][y] && !strip[b][y] && !D->round[b];
            old[k] += late && (lays[e][b].fills > 1 || lays[e][b].old >> k & 1);
            bad[k] += film || late || (hole * 2 > SIDE && (written_now || bare || (mosaic && edge->id1 == 4)));
        }
    }
    #undef ENDS
    /* a picture as large as the screen before the 3D: that is not to look out at its sides. And where one side has nothing to show, the other does not either */
    int none[2] = {0, 0};
    for (int y = 0; y < SCREEN_H; y++) for (int k = 0; k < 2; k++) none[k] += open_[y][k * SIDE + SIDE / 4] && open_[y][k * SIDE + SIDE * 3 / 4];
    /* A world in 3D that is seen at both edges, with at most something small before it: what is beside it is known, whatever was there before. A picture that ended, a page
     * that was shut or old maps leave nothing behind, and no cut is needed to tell: one scene may come out of another bit by bit */
    int world = three != 0;
    for (int k = 0; k < 2 && world; k++) {
        int seen = 0;
        for (int y = 0; y < SCREEN_H; y++) {
            const HdRec *r = &rec[y][k ? 251 : 4];
            seen += S[y].on == 1 && S[y].is3d && (r->id1 == 5 ? r->pos3d < 3 : !r->pos3d && (r->fl & HD_SOLID3D || (r->id1 < 4 && (lays[e][r->id1].ok[k] || flat[r->id1][k][y]))));
        }
        world = seen * 4 >= SCREEN_H * 3;
    }
    const int stays = !fresh && mem[screen].shut && !world;       /* it changes its mind for good reasons only */
    const int worst = bad[0] > bad[1] ? bad[0] : bad[1], bare_ = (none[0] > none[1] ? none[0] : none[1]) * (stays ? 3 : 2) > SCREEN_H;
    /* A place whose map holds old things there, or was never written, over a good part of an edge that shows nothing but that place: the sides stay plain for as long as the scene is there */
    if (cut_ || world) mem[screen].old = 0;
    for (int k = 0; k < 2; k++) {
        int place = 0, under = 0;
        for (int y = 0; y < SCREEN_H; y++) { const HdRec *r = &rec[y][k ? 251 : 4]; under += r->id1 == 5; place += r->id1 < 4 && S[y].on == 1 && S[y].kind[r->id1] == 1 && !S[y].round[r->id1] && lays[e][r->id1].ok[k]; }
        if (!world && (old[k] * 4 > SCREEN_H * 3 || (fresh && place * 4 > SCREEN_H * 3 && !under && none[k] >= 40))) mem[screen].old = 1;
    }
    const int now = mem[screen].old || (stays ? worst * 12 > SCREEN_H : worst * 4 > SCREEN_H) || (!written_now && (bare_ || (three && (stays ? framed * 3 > all : framed * 5 > all * 3))));
    hd_side_why[screen] = (u8)(mem[screen].old | (worst * 12 > SCREEN_H) << 1 | bare_ << 2 | (framed * 3 > all) << 3 | world << 4 | !three << 5 | boxes << 6);
    if (cut_) mem[screen].calm = 0; else if (now == mem[screen].shut) mem[screen].calm += mem[screen].calm < 99;
    if (fresh && now != mem[screen].shut && mem[screen].calm > 3 && !written_now && !mem[screen].old && ++mem[screen].turn < 3) {}         /* a single picture that looks otherwise */
    else if (fresh) { if (now != mem[screen].shut) mem[screen].calm = 0; mem[screen].shut = now; mem[screen].to = (float)now; mem[screen].turn = 0; }
    else {
        if (now != mem[screen].shut && (written_now || mem[screen].old)) mem[screen].turn = 10;         /* no waiting with a hole there */
        /* a page or a menu keeps its plain sides for as long as it is there, whatever comes and goes on it. Where a game is played (3D, or a level that has been scrolled sideways, or has depth) they open again */
        int played = three || mem[screen].deep > 5; for (int bg = 0; bg < 4; bg++) played |= S[96].on == 1 && S[96].kind[bg] && !S[96].round[bg] && lays[e][bg].slid > 1;
        if (now == mem[screen].shut || (!now && !played)) mem[screen].turn = 0;
        else if ((mem[screen].turn += world && !now ? 3 : 1) > 10) { mem[screen].shut = now; mem[screen].turn = 0; }
        float to = (float)mem[screen].shut, step = .1f;
        mem[screen].to = mem[screen].to < to ? (mem[screen].to + step > to ? to : mem[screen].to + step) : (mem[screen].to - step < to ? to : mem[screen].to - step);
    }
    /* the sides are open, and a part of them has nothing to show: that part is plain */
    if (!now && !mem[screen].shut) for (int k = 0; k < 2; k++) {
        int any = 0, votes = 0;
        for (int y = 0; y < SCREEN_H; y++) { any |= memchr(open_[y] + k * SIDE, 1, SIDE) != 0; votes += rec[y][k ? 251 : 4].id1 == 5; }
        if (!any || votes > SCREEN_H / 8) { if (!any) mem[screen].pturn[k] = 255; continue; }       /* the backdrop is seen there anyhow: a sky, with a cloud at the edge */
        const u16 c = most_there(rec, screen, k, fresh);
        for (int y = 0; y < SCREEN_H; y++) {
            const HdRec *edge = &rec[y][k ? 251 : 4]; HdRec *o = out[y] + k * SIDE;
            for (int x = 0; x < SIDE; x++) if (open_[y][k * SIDE + x]) o[x] = (HdRec){c, 0, edge->id1, 5, 3, (u8)(edge->fl & 1)};
        }
    }
    /* until they are plain there is nothing to show there but the backdrop, and no one was meant to see that: often a glaring colour. The edge's own goes on */
    if (now && mem[screen].to < 1) for (int k = 0; k < 2; k++) if (bad[k] * 4 > SCREEN_H) for (int y = 0; y < SCREEN_H; y++) {
        const HdRec *edge = &rec[y][k ? 251 : 4]; HdRec *o = out[y] + k * SIDE;
        if (edge->id1 < 5) for (int x = 0; x < SIDE; x++) if (o[x].id1 == 5) { o[x].c1 = edge->c1; o[x].id1 = edge->id1; }
    }
    plain_sides(n, rec, screen, fresh, out);
    /* nothing but one colour, between two scenes: so are the sides */
    if (one && !(n->has3d && n->geo && n->geo->npoly)) for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < 2 * SIDE; x++) out[y][x] = rec[y][x < SIDE ? 4 : 251];
    /* plain sides are no place for a HUD: it stays at the DS's own corners. That is settled while none of it can be seen, or with a cut to another scene, and then holds */
    int there = 0, box = 0; const int three_ = n->has3d && n->geo && n->geo->npoly;
    for (u32 i = 0; three_ && i < n->geo->npoly; i++) box |= n->geo->poly[i].wide == 2 && !n->geo->poly[i].hidden;           /* a frame in 3D that has such sides: it comes and goes with a cut */
    for (int y = 0; n->hud && y < SCREEN_H; y++) there |= n->hud->on[y] == e + 1;
    /* ... or where the sides have been otherwise for two seconds: one step then, and not at the wrong place for a whole level */
    if (side_home[screen] == (mem[screen].shut || box)) mem[screen].homeless = 0; else mem[screen].homeless++;
    if (!there || cut_ || box != mem[screen].box || (one && !three_) || mem[screen].homeless > 120) side_home[screen] = (u8)(mem[screen].shut || box);
    mem[screen].box = box;
    mem[screen].known = 1; mem[screen].frame = n->frame; mem[screen].engine = e;
    return hd_side_to[screen] = mem[screen].to;
}
