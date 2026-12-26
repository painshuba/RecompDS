/* The columns beside the DS's screen, for a display that is wider.
 *
 * A 2D layer is a window on a map that often is larger than the screen, or repeats: what the DS would show if it were wider is known (gpu2d.c, HdSide).
 * But not all of it is meant to be seen: a logo, a dialogue or a menu on a map as wide as the screen would come back at the other edge, and the
 * second half of a larger one may hold another page. So each layer is judged by what it is like: does the drawing go on across the edge, does it
 * repeat like a pattern, has it been scrolled? Where too little of the sides can be told, the picture is stretched over the display: nothing is made up,
 * and there are no bars. */
#include <string.h>
#include "hd_int.h"

typedef struct {
    u16 cnt; s16 at, down; u8 seen, moved, still, slid, ok[2], turn[2];     /* ok: it goes on at that side; turn: for how many pictures it has looked otherwise */
} Lay;
static struct { u32 frame; int known, stretched, turn, engine, young, busy; float to; u16 small[24][32]; } mem[2];
static u32 drifts[16]; static int ndrifts;      /* layers that were seen drifting: engine, number and BGxCNT; they are known when they come again */
static Lay lays[2][4];          /* by engine: a game that swaps its screens takes its layers along */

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
/* the line is plain near that edge */
static int plain(const u16 *in, int k) {
    const u16 *p = k ? in + SIDE_IN - 4 : in;
    if (!(p[0] & 0x8000)) return 0;
    for (int i = 1; i < 4; i++) if (p[i] != p[0]) return 0;
    return 1;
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

float side_read(const HdSnap *n, int e, int screen, int three, HdRec out[SCREEN_H][2 * SIDE]) {
    const HdSide *S = n->beside[e];
    const HdRec (*rec)[SCREEN_W] = n->rec[e];
    static u16 flat[4][2][SCREEN_H];            /* lines of a layer that does not go on, but is plain at the edge: that colour does */
    if (!S[0].on || !S[SCREEN_H - 1].on) { mem[screen].known = 0; memset(out, 0, sizeof(HdRec) * SCREEN_H * 2 * SIDE); return 0; }
    int cut = 0, fresh = !mem[screen].known || mem[screen].engine != e || n->frame - mem[screen].frame > 30;
    for (int y = 0; y < 24; y++) for (int x = 0; x < 32; x++) {
        const HdRec *r = &rec[y * 8 + 4][x * 8 + 4];
        u16 v = r->pos3d ? r->c1 : 0x8000;
        cut += mem[screen].small[y][x] != v; mem[screen].small[y][x] = v;
    }
    fresh |= cut > 460 && mem[screen].busy < 230;               /* more than half of it is new, and it was not so all the time: a pattern that scrolls is no cut */
    mem[screen].busy = (mem[screen].busy * 3 + cut) / 4;
    if (fresh) for (int bg = 0; bg < 4; bg++) lays[e][bg].slid = 0;
    if (fresh) mem[screen].young = 20;          /* a new scene comes together over some pictures */
    else if (mem[screen].young) { mem[screen].young--; fresh = 1; }
    memset(flat, 0, sizeof flat);
    for (int bg = 0; bg < 4; bg++) {
        Lay *L = &lays[e][bg];
        const HdSide *D = &S[96];
        if (D->on != 1 || !D->kind[bg]) { L->seen = 0; continue; }
        const u32 name = 1u << 31 | (u32)e << 20 | (u32)bg << 16 | D->cnt[bg];
        if (L->cnt != D->cnt[bg]) { *L = (Lay){.cnt = D->cnt[bg], .at = D->at[bg], .down = D->down[bg]}; for (int i = 0; i < 16; i++) if (drifts[i] == name) L->moved = 100; }
        int by = abs((s16)((D->at[bg] - L->at) << 7) >> 7), dy = abs((s16)((D->down[bg] - L->down) << 7) >> 7);
        if (dy > by) by = dy;
        if (by) {
            if (by < 3 && L->still > 1) { if (L->moved < 100 && ++L->moved == 3) drifts[ndrifts++ & 15] = name; }      /* slowly: a sky, not a box that comes in */
            else if (L->moved < 100) L->moved = 0;
            L->still = 0; L->slid |= by < 24 && !fresh;
        } else if (L->still < 250) L->still++;
        L->at = D->at[bg]; L->down = D->down[bg];
        int moved = L->moved > 2, slid = L->slid, lines = 0, again[5] = {0}, pattern = 0;
        for (int y = 0; y < SCREEN_H; y++) if (S[y].on == 1 && S[y].kind[bg] && !(S[y].again[bg] >> 7)) { lines++; for (int k = 0; k < 5; k++) again[k] += S[y].again[bg] >> k & 1; }
        for (int k = 0; k < 5; k++) pattern |= lines > 7 && again[k] * 10 >= lines * 9;
        for (int k = 0; k < 2; k++) {
            int clash, go = goes_on(S, bg, k, &clash), ok;
            if (D->round[bg]) ok = pattern || (moved && go);
            /* a larger map: what has been scrolled is a place, and goes on. What has not may be another page, or not filled in there. That an object begins or
             * ends just at the edge says nothing. */
            else if (slid) ok = 1;
            else ok = go < 0 ? !anything(S, bg, k) : clash < 20 && !ends(S, bg, k);
            if (!L->seen || fresh) L->ok[k] = (u8)ok, L->turn[k] = 0;
            else if (ok == L->ok[k]) L->turn[k] = 0;
            else if (++L->turn[k] > 8) L->ok[k] = (u8)ok, L->turn[k] = 0;
            if (L->ok[k]) continue;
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
        L->seen = 1;
    }
    three = fresh ? three >> 1 : three & 1;
    /* a sheet of sprites over everything */
    int sheet[2] = {0, 0};
    for (int y = 0; y < SCREEN_H; y++) for (int k = 0; k < 2; k++) {
        const HdRec *r = &rec[y][k ? 255 : 0], *q = &rec[y][k ? 247 : 8];
        sheet[k] += r->id1 == 4 && q->id1 == 4 && r->c1 == q->c1 && r->fl == q->fl;
    }
    int over = sheet[0] > 170 && sheet[1] > 170;
    int bad[2] = {0, 0}, framed = 0; const int all = 2 * SCREEN_H;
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
            const int m = D->wm[k];
            framed += edge->pos3d && edge->id1 < 4 && !lays[e][edge->id1].ok[k] && !flat[edge->id1][k][y];
            int hole = 0;
            for (int x = 0; x < SIDE; x++) {
                u16 c[2] = {D->backdrop, D->backdrop}; u8 id[2] = {5, 5}; int f = 0, ps = 16; u8 fl = (u8)(m >> 5 & 1);
                if (over) { c[0] = edge->c1; id[0] = 4; f = 1; fl = (u8)((fl & 1) | (edge->fl & ~3)); }
                for (int i = 0; i < D->nseq; i++) {
                    const int b = D->id[i];
                    if (!(m >> b & 1)) continue;
                    if (b == 0 && D->is3d) { if (ps == 16) ps = f; fl |= HD_SOLID3D; continue; }
                    if (f == 2) continue;
                    u16 v;
                    if (b == 4) {
                        if (D->oprio[k][x] != D->pr[i]) continue;
                        v = D->obj[k][x];
                        if ((v & 0x8000) && !f && D->osemi[k][x]) fl |= (u8)(D->osemi[k][x] == 2 ? HD_OBJALPHA | (D->oeva[k][x] - 1) << 4 : HD_SEMI);
                    } else if (lays[e][b].ok[k]) {
                        v = D->bg[b][k][x];
                        /* a line that is plain at the edge of a pattern as wide as the screen */
                    } else v = flat[b][k][y];
                    if (v & 0x8000) { c[f] = v & 0x7FFF; id[f++] = (u8)b; }
                }
                o[x] = (HdRec){c[0], c[1], id[0], id[1], (u8)(ps > 1 ? (ps == 16 ? 3 : 2) : ps), fl};
                if (ps > 1) o[x].pos3d = 3;
                /* nothing but the backdrop there, though the edge shows something */
                hole += id[0] == 5 && !(ps <= 1 && three) && !((edge->id1 == 4 ? edge->id2 : edge->id1) == 5 && !(edge->pos3d == 0 && !three && (edge->fl & HD_SOLID3D)));
            }
            const int b = edge->id1;             /* a level that ends at the edge for want of its next tiles */
            bad[k] += hole * 2 > SIDE || ((edge->pos3d || !(three && (edge->fl & HD_SOLID3D))) && b < 4 && !lays[e][b].ok[k] && !flat[b][k][y] && !D->round[b]);
        }
    }
    const int worst = bad[0] > bad[1] ? bad[0] : bad[1], stays = !fresh && mem[screen].stretched;       /* it changes its mind for good reasons only */
    const int now = stays ? worst * 12 > SCREEN_H || framed * 3 > all : worst * 4 > SCREEN_H || framed * 5 > all * 3;        /* framed: a picture as large as the screen lies before it all */
    if (fresh) { mem[screen].stretched = now; mem[screen].to = (float)now; mem[screen].turn = 0; }
    else {
        if (now == mem[screen].stretched) mem[screen].turn = 0;
        else if (++mem[screen].turn > 10) { mem[screen].stretched = now; mem[screen].turn = 0; }
        float to = (float)mem[screen].stretched, step = .1f;
        mem[screen].to = mem[screen].to < to ? (mem[screen].to + step > to ? to : mem[screen].to + step) : (mem[screen].to - step < to ? to : mem[screen].to - step);
    }
    mem[screen].known = 1; mem[screen].frame = n->frame; mem[screen].engine = e;
    float x = mem[screen].to;
    return x * x * (3 - 2 * x);
}
