/* dsnative runtime: the two 2D engines, one scanline at a time. Text, affine and extended
 * (affine-tiled and bitmap) backgrounds, the large 512x1024 bitmap, sprites (regular, affine and
 * bitmap, 1D and 2D mapping, extended palettes), the three windows, mosaic, priorities, colour
 * effects and master brightness, the VRAM and main memory display modes, and engine A's 3D layer
 * as BG0 (gpu3d_render.c draws it). Display capture is capture.c's: engine A's line is composed
 * here, shown, and then handed to it.
 * Reference: GBATEK, DS Video. */
#include <stddef.h>
#include <stdlib.h>
#include "nds.h"
#include "hd_hud.h"
#include "learnt.h"

extern u8 *vram_extpal[4][4];

static inline u32 bgr555(u16 c) {
    u32 r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    r = (r << 3) | (r >> 2); g = (g << 3) | (g >> 2); b = (b << 3) | (b >> 2);
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static inline u32 rd32v(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static inline u16 rd16v(const u8 *p) { u16 v; memcpy(&v, p, 2); return v; }

/* a layer line: colour | 0x8000 when opaque */
typedef struct { u16 px[SCREEN_W]; } Layer;

static u16 pal16(Nds *s, int engine, u32 index) { return rd16v(&s->pal[engine * 0x400 + (index & 0x1FF) * 2]); }

/* The engines' 16 KB VRAM block tables (nds.c), taken once a line: a lookup is then a mask and a load,
 * not a call. A block no bank maps reads as zero. */
static u8 *const *vtab[2][2];
static u32 vmask[2][2];

static inline u8 *vptr(int engine, int obj, u32 off) {
    u8 *b = vtab[engine][obj][(off >> 14) & vmask[engine][obj]];
    return b ? b + (off & 0x3FFF) : 0;
}

static inline u8 vbyte(Nds *s, int engine, int obj, u32 off) {
    (void)s;
    u8 *p = vptr(engine, obj, off);
    return p ? *p : 0;
}

static inline u16 vhalf(Nds *s, int engine, int obj, u32 off) {
    (void)s;
    u8 *p = vptr(engine, obj, off);
    return p ? rd16v(p) : 0;
}

static u16 ext_color(int region, int slot, u32 index) {
    u8 *p = vram_extpal[region][slot & 3];
    return p ? rd16v(p + (index & 0xFFF) * 2) : 0;
}

/* The 3D layer as BG0: BG0HOFS scrolls a region of 512 pixels, the 256 of the 3D image then
 * 256 transparent ones; vertical scroll and mosaic have no effect. alpha is the 3D pixel's. */
static void bg0_3d(Nds *s, const u8 *io, int line, Layer *L, u8 *alpha) {
    u16 px[SCREEN_W]; u8 a[SCREEN_W];
    gpu3d_bg0_line(s, line, px, a);
    u32 hofs = rd16v(io + 0x10) & 0x1FF;
    for (u32 x = 0; x < SCREEN_W; x++) {
        u32 sx = (x + hofs) & 0x1FF;
        L->px[x] = sx < SCREEN_W ? px[sx] : 0;
        alpha[x] = sx < SCREEN_W ? a[sx] : 0;
    }
}

/* n pixels of a tile's row of 256 colours, from its pixel t0 on, hf: from right to left. pal: its 256 colours, or NULL */
static inline void row256(u16 *out, const u8 *row, u32 t0, u32 n, int hf, const u8 *pal) {
    u64 all = 0;
    if (row) memcpy(&all, row, 8);
    if (!all) { memset(out, 0, n * 2); return; }
    if (hf) all = __builtin_bswap64(all);
    all >>= t0 * 8;
    for (u32 k = 0; k < n; k++, all >>= 8) { const u32 idx = all & 255; out[k] = idx ? (pal ? rd16v(pal + idx * 2) : 0) | 0x8000 : 0; }
}
static inline const u8 *ext_pal(int region, int slot, u32 pal) { const u8 *p = vram_extpal[region][slot & 3]; return p ? p + pal * 512 : 0; }

/* One map entry and one row of the tile it names per 8 pixels, not per pixel. The row (8 bytes at 256
 * colours, 4 at 16) is aligned and so never leaves its 16 KB block. */
static void text_bg(Nds *s, int engine, const u8 *io, u32 dispcnt, int bg, int line, Layer *L, int from, u32 width) {
    u16 cnt = rd16v(io + 8 + 2 * bg);
    u32 hofs = (rd16v(io + 0x10 + 4 * bg) + (u32)from) & 0x1FF, vofs = rd16v(io + 0x12 + 4 * bg) & 0x1FF;
    u32 charbase = ((cnt >> 2) & 15) * 0x4000u, scrbase = ((cnt >> 8) & 31) * 0x800u;
    if (engine == 0) { charbase += ((dispcnt >> 24) & 7) * 0x10000u; scrbase += ((dispcnt >> 27) & 7) * 0x10000u; }
    int bpp8 = (cnt >> 7) & 1, size = cnt >> 14;
    u32 wmask = (size & 1) ? 511 : 255, hmask = (size & 2) ? 511 : 255;
    int extslot = bg < 2 && (cnt & 0x2000) ? bg + 2 : bg;
    int ext = (dispcnt >> 30) & 1;
    u32 py = ((u32)line + vofs) & hmask;
    u32 map_row = scrbase + ((py & 255) >> 3) * 64, map_blk_row = (py >> 8) * ((size & 1) ? 2 : 1);
    const u8 *palp = s->pal + engine * 0x400;
    for (u32 x = 0; x < width;) {
        u32 px = (x + hofs) & wmask;
        u32 eoff = map_row + ((px >> 8) + map_blk_row) * 0x800 + ((px & 255) >> 3) * 2;
        u16 e = vhalf(s, engine, 0, eoff);
        u32 ty = py & 7, t0 = px & 7, tile = e & 0x3FF;
        if (e & 0x800) ty = 7 - ty;
        u32 n = 8 - t0;
        if (x + n > width) n = width - x;
        int hf = (e & 0x400) != 0;
        if (bpp8) {
            const u8 *row = vptr(engine, 0, charbase + tile * 64 + ty * 8);
            row256(L->px + x, row, t0, n, hf, ext ? ext_pal(engine ? 2 : 0, extslot, e >> 12) : palp);
        } else {
            const u8 *row = vptr(engine, 0, charbase + tile * 32 + ty * 4);
            const u8 *pal = palp + (((u32)(e >> 12) * 16) & 0x1FF) * 2;
            u32 b = 0;                          /* the row's eight pixels, the leftmost lowest */
            if (row) memcpy(&b, row, 4);
            if (!b) { memset(L->px + x, 0, n * 2); x += n; continue; }
            if (hf) { b = __builtin_bswap32(b); b = (b >> 4 & 0x0F0F0F0Fu) | (b & 0x0F0F0F0Fu) << 4; }
            b >>= t0 * 4;
            for (u32 k = 0; k < n; k++, b >>= 4) {
                const u32 idx = b & 15;
                /* the palette index is (palette * 16 + idx) & 0x1FF; palette * 16 is a multiple of 16, so adding idx never carries */
                L->px[x + k] = idx ? rd16v(pal + idx * 2) | 0x8000 : 0;
            }
        }
        x += n;
    }
}

/* The internal reference points (GBATEK, "Internal Reference Point Registers"): BG2X/Y and BG3X/Y are
 * copied at VBlank, advance by PB/PD a line, and a write outside VBlank copies at once, so the line it
 * lands in starts from the new value (the next line, for a write in HBlank: the line is drawn). X and Y
 * are separate registers: a write to one copies that one and the other keeps advancing, so each axis is
 * kept as the value its own `line` started from; a later line adds PB/PD for the lines in between, so a
 * change of PB or PD in the middle of a frame is taken as if it had held from the line of the last copy. */
int gpu2d_io_write(Nds *s, int cpu, u32 off, int size, u32 v) {
    (void)v;
    if (cpu != 0 || off >= 0x2000) return 0;
    int e = off >= 0x1000;
    u32 o = off & 0xFFF;
    for (int bg = 0; bg < 2; bg++)
        for (int a = 0; a < 2; a++) {
            u32 r = (bg ? 0x38u : 0x28u) + 4u * (u32)a;
            if (o < r + 4 && o + (u32)size > r) {
                s->bgref[e][bg].pend[a] = (s32)s->vcount + ((s->dispstat[0] & 2) ? 1 : 0);
                s->bgref[e][bg].dirty[a] = 1;
            }
        }
    return 0;
}

static void ref_sync(Nds *s, int engine, int line) {
    const u8 *io = s->io[0] + (engine ? 0x1000 : 0);
    for (int bg = 0; bg < 2; bg++) {
        BgRef *r = &s->bgref[engine][bg];
        const u8 *p = io + (bg ? 0x38 : 0x28);
        for (int a = 0; a < 2; a++) {
            if (line != 0 && !r->dirty[a]) continue;
            s32 v; memcpy(&v, p + 4 * a, 4);
            r->v[a] = (v << 4) >> 4;                /* 28-bit signed */
            r->line[a] = line ? r->pend[a] : 0;
            r->dirty[a] = 0;
        }
    }
}

/* A line nobody looks at: what lasts beyond it is done, the pixels are not. */
int gpu2d_skip_line(Nds *s, int engine, int line) {
    u32 dispcnt; memcpy(&dispcnt, s->io[0], 4);
    if (engine == 0 && (capture_covers(s, line) || (dispcnt >> 16 & 3) == 3)) return 0;
    ref_sync(s, engine, line);
    return 1;
}

/* A layer that could be turned and is not, as most are: neighbours on the screen are neighbours in it. w, h: its size; what it has for the columns a to b. */
static int straight(s32 *tx, s32 *ty, int w, int h, int wrap, int width, u16 *px, int *a, int *b) {
    *a = 0; *b = width;
    if (wrap) { *ty &= h - 1; return 1; }
    if (*tx < 0) *a = -*tx < width ? -*tx : width;
    if (*tx > w - width) *b = w - *tx > *a ? w - *tx : *a;
    if (*ty < 0 || *ty >= h) *b = *a;
    memset(px, 0, (size_t)*a * 2); memset(px + *b, 0, (size_t)(width - *b) * 2);
    return *b > *a;
}
/* type: 1 affine (8-bit map entries), 2 extended (16-bit entries, or a bitmap when BGxCNT.7 is set),
 * 3 the large 512x1024 / 1024x512 bitmap of mode 6 (BG2, engine A) */
static void affine_bg(Nds *s, int engine, const u8 *io, u32 dispcnt, int bg, int line, Layer *L, int type, int from, int width) {
    u16 cnt = rd16v(io + 8 + 2 * bg);
    const u8 *p = io + (bg == 2 ? 0x20 : 0x30);
    s32 pa = (s16)rd16v(p), pb = (s16)rd16v(p + 2), pc = (s16)rd16v(p + 4), pd = (s16)rd16v(p + 6);
    const BgRef *r = &s->bgref[engine][bg - 2];
    s32 x0 = r->v[0] + pb * (line - r->line[0]), y0 = r->v[1] + pd * (line - r->line[1]);
    x0 += pa * from; y0 += pc * from;
    int size = cnt >> 14, wrap = (cnt >> 13) & 1;
    u32 charbase = ((cnt >> 2) & 15) * 0x4000u, scrbase = ((cnt >> 8) & 31) * 0x800u;
    if (engine == 0) { charbase += ((dispcnt >> 24) & 7) * 0x10000u; scrbase += ((dispcnt >> 27) & 7) * 0x10000u; }
    int ext = (dispcnt >> 30) & 1;
    if (type == 3 || (type == 2 && (cnt & 0x80))) {     /* bitmap */
        static const int bw[4] = {128, 256, 512, 512}, bh[4] = {128, 256, 256, 512};
        int w = bw[size], hgt = bh[size];
        u32 base = ((cnt >> 8) & 31) * 0x4000u;         /* 16 KB steps, without DISPCNT's 64 KB ones */
        int direct = (cnt >> 2) & 1;
        if (type == 3) { w = (size & 1) ? 1024 : 512; hgt = (size & 1) ? 512 : 1024; base = 0; direct = 0; }
        if (pa == 256 && !pc) {
            s32 tx = x0 >> 8, ty = y0 >> 8; int a, b;
            if (!straight(&tx, &ty, w, hgt, wrap, width, L->px, &a, &b)) return;
            const u8 *row = vptr(engine, 0, base + ((u32)ty * (u32)w << direct)), *pal = s->pal + engine * 0x400;       /* a row lies in one block */
            if (!row) { memset(L->px + a, 0, (size_t)(b - a) * 2); return; }
            for (int x = a; x < b;) {
                const int from_ = (tx + x) & (w - 1), n = w - from_ < b - x ? w - from_ : b - x;
                u16 *o = L->px + x;
                if (direct) for (int k = 0; k < n; k++) { const u16 c = rd16v(row + (from_ + k) * 2); o[k] = c & 0x8000 ? c : 0; }
                else for (int k = 0; k < n; k++) { const u8 idx = row[from_ + k]; o[k] = idx ? rd16v(pal + idx * 2) | 0x8000 : 0; }
                x += n;
            }
            return;
        }
        for (int x = 0; x < width; x++) {
            s32 tx = (x0 + pa * x) >> 8, ty = (y0 + pc * x) >> 8;
            if (wrap) { tx &= w - 1; ty &= hgt - 1; }
            else if (tx < 0 || ty < 0 || tx >= w || ty >= hgt) { L->px[x] = 0; continue; }
            if (direct) {
                u16 c = vhalf(s, engine, 0, base + ((u32)ty * (u32)w + (u32)tx) * 2);
                L->px[x] = (c & 0x8000) ? c : 0;
            } else {
                u8 idx = vbyte(s, engine, 0, base + (u32)ty * (u32)w + (u32)tx);
                L->px[x] = idx ? (pal16(s, engine, idx) | 0x8000) : 0;
            }
        }
        return;
    }
    int dim = 128 << size;
    if (pa == 256 && !pc) {
        s32 tx = x0 >> 8, ty = y0 >> 8; int a, b;
        if (!straight(&tx, &ty, dim, dim, wrap, width, L->px, &a, &b)) return;
        const u32 my = (u32)ty >> 3, iy = (u32)ty & 7;
        for (int x = a; x < b;) {
            const u32 t = (u32)(tx + x) & (u32)(dim - 1), mx = t >> 3, t0 = t & 7;
            u32 n = 8 - t0; if (n > (u32)(b - x)) n = (u32)(b - x);
            if (type == 2) {
                const u16 e = vhalf(s, engine, 0, scrbase + (my * (u32)(dim >> 3) + mx) * 2);
                row256(L->px + x, vptr(engine, 0, charbase + (e & 0x3FFu) * 64 + (e & 0x800 ? 7 - iy : iy) * 8), t0, n, e >> 10 & 1, ext ? ext_pal(engine ? 2 : 0, bg, e >> 12) : s->pal + engine * 0x400);
            } else row256(L->px + x, vptr(engine, 0, charbase + vbyte(s, engine, 0, scrbase + my * (u32)(dim >> 3) + mx) * 64u + iy * 8), t0, n, 0, s->pal + engine * 0x400);
            x += (int)n;
        }
        return;
    }
    for (int x = 0; x < width; x++) {
        s32 tx = (x0 + pa * x) >> 8, ty = (y0 + pc * x) >> 8;
        if (wrap) { tx &= dim - 1; ty &= dim - 1; }
        else if (tx < 0 || ty < 0 || tx >= dim || ty >= dim) { L->px[x] = 0; continue; }
        u32 mx = (u32)tx >> 3, my = (u32)ty >> 3, ix = (u32)tx & 7, iy = (u32)ty & 7;
        u16 col; u8 idx;
        if (type == 2) {                        /* 16-bit map entries, 8bpp tiles */
            u16 e = vhalf(s, engine, 0, scrbase + (my * (u32)(dim >> 3) + mx) * 2);
            if (e & 0x400) ix = 7 - ix;
            if (e & 0x800) iy = 7 - iy;
            idx = vbyte(s, engine, 0, charbase + (e & 0x3FFu) * 64 + iy * 8 + ix);
            if (!idx) { L->px[x] = 0; continue; }
            col = ext ? ext_color(engine ? 2 : 0, bg, (u32)(e >> 12) * 256 + idx) : pal16(s, engine, idx);
        } else {
            u8 tile = vbyte(s, engine, 0, scrbase + my * (u32)(dim >> 3) + mx);
            idx = vbyte(s, engine, 0, charbase + tile * 64u + iy * 8 + ix);
            if (!idx) { L->px[x] = 0; continue; }
            col = pal16(s, engine, idx);
        }
        L->px[x] = col | 0x8000;
    }
}

/* A background line. BGxCNT.6 turns the mosaic on: the layer is drawn for the first line of
 * each block of lines and the first pixel of each block of columns is repeated (MOSAIC 0-7). */
static void bg_line(Nds *s, int engine, const u8 *io, u32 dispcnt, int bg, int type, int line, Layer *L, int from, int width) {
    u16 cnt = rd16v(io + 8 + 2 * bg), mos = rd16v(io + 0x4C);
    u32 mh = (mos & 15) + 1u, mv = ((mos >> 4) & 15) + 1u;
    int mosaic = (cnt & 0x40) && (mh > 1 || mv > 1);
    if (mosaic) line -= (int)((u32)line % mv);
    if (type == 0) text_bg(s, engine, io, dispcnt, bg, line, L, from, (u32)width);
    else affine_bg(s, engine, io, dispcnt, bg, line, L, type, from, width);
    if (mosaic && mh > 1) for (u32 x = 0; x < (u32)width; x++) L->px[x] = L->px[x - x % mh];
}

static const u8 obj_w[3][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}};
static const u8 obj_h[3][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}};

typedef struct {
    u16 col[SCREEN_W];          /* colour | 0x8000 when a sprite is there */
    u8 prio[SCREEN_W];
    u8 semi[SCREEN_W];          /* 0 opaque, 1 semi-transparent (BLDALPHA), 2 bitmap sprite blending by its own alpha */
    u8 eva[SCREEN_W];           /* that alpha as a coefficient of 1..16 */
    u8 win[SCREEN_W];           /* inside the OBJ window */
    u32 prios;                  /* the priorities some pixel may have */
    int beyond;                 /* a sprite reaches out of the screen, or is just beside it */
} ObjLine;

/* a line is drawn once more, with what moves in it on its way (moves.h): with these sprites. NULL: as the game has it */
static const Moves *part;

/* Returns whether any sprite pixel is semi-transparent (blends with what is behind it). */
static int objects(Nds *s, int engine, const u8 *io, u32 dispcnt, int line, ObjLine *o, int from, int width, const u32 *pick) {      /* columns from `from` on; pick: of these sprites only, a bit each, or NULL */
    const u8 *oam = part ? part->oam : s->oam + engine * 0x400;
    int map1d = (dispcnt >> 4) & 1;
    u32 bound = 32u << ((dispcnt >> 20) & 3);
    int ext = (dispcnt >> 31) & 1;
    u16 mos = rd16v(io + 0x4C);
    u32 omh = ((mos >> 8) & 15) + 1u, omv = ((mos >> 12) & 15) + 1u;
    int any_semi = 0;
    memset(o->col, 0, sizeof o->col); memset(o->prio, 4, sizeof o->prio); memset(o->semi, 0, sizeof o->semi);
    memset(o->eva, 0, sizeof o->eva); memset(o->win, 0, sizeof o->win); o->prios = 0; o->beyond = 0;
    for (int i = 127; i >= 0; i--) {
        u16 a0 = rd16v(oam + i * 8), a1 = rd16v(oam + i * 8 + 2), a2 = rd16v(oam + i * 8 + 4);
        int affine = (a0 >> 8) & 1;
        if (!affine && (a0 & 0x200)) continue;
        int mode = (a0 >> 10) & 3;
        if (mode == 2 && !(dispcnt & 0x8000)) continue;     /* OBJ window sprites need DISPCNT.15 */
        int shape = a0 >> 14, sz = a1 >> 14;
        if (shape == 3 || (pick && !(pick[i >> 5] >> (i & 31) & 1))) continue;
        int w = obj_w[shape][sz], hh = obj_h[shape][sz];
        int bw = w, bh = hh;
        if (affine && (a0 & 0x200)) { bw *= 2; bh *= 2; }
        /* the row within the sprite's box, modulo 256: a sprite that runs off the bottom
         * shows at the top as well (GBATEK, OBJ Vertical Wrap) */
        int ly = (line - (a0 & 0xFF)) & 0xFF;
        if (ly >= bh) continue;
        int x = a1 & 0x1FF; if (x >= 256 + (from > 0 ? width : 0)) x -= 512;
        x -= from;
        o->beyond |= (x < 0 && x + bw > -SIDE) || x + bw > SCREEN_W || (x < SIDE + SCREEN_W - 512);
        if (x + bw <= 0 || x >= width) continue;
        int mosaic = (a0 & 0x1000) != 0;
        if (mosaic) { ly -= (int)((u32)line % omv); if (ly < 0) ly = 0; }
        int bpp8 = (a0 >> 13) & 1;
        u32 tile = a2 & 0x3FF, pr = (a2 >> 10) & 3, palb = a2 >> 12;
        s32 pa = 256, pb = 0, pc = 0, pd = 256;
        if (affine) {
            int g = (a1 >> 9) & 31;
            pa = (s16)rd16v(oam + g * 32 + 6); pb = (s16)rd16v(oam + g * 32 + 14);
            pc = (s16)rd16v(oam + g * 32 + 22); pd = (s16)rd16v(oam + g * 32 + 30);
        }
        if (!affine && !mosaic && mode != 3) {      /* most are: a tile's row at a time */
            const int hf = a1 >> 12 & 1, semi = mode == 1, last = bw < width - x ? bw : width - x;
            const u32 ty = (u32)(a1 & 0x2000 ? hh - 1 - ly : ly), start = map1d ? tile * bound + (ty >> 3) * (u32)(w >> 3) * (bpp8 ? 64 : 32) : tile * 32 + (ty >> 3) * 1024;
            const u8 *pal = !bpp8 ? s->pal + engine * 0x400 + 0x200 + palb * 32 : ext ? ext_pal(engine ? 3 : 1, 0, palb) : s->pal + engine * 0x400 + 0x200;
            for (int sx = x < 0 ? -x : 0; sx < last;) {
                const u32 tx = (u32)(hf ? w - 1 - sx : sx), ix = hf ? 7 - (tx & 7) : tx & 7;
                int n = 8 - (int)ix; if (n > last - sx) n = last - sx;
                const u8 *row = vptr(engine, 1, start + (tx >> 3) * (bpp8 ? 64 : 32) + (ty & 7) * (bpp8 ? 8 : 4));
                int px = x + sx; sx += n;
                u64 all = 0;                        /* the row's pixels, the leftmost lowest */
                if (row) memcpy(&all, row, bpp8 ? 8 : 4);
                if (!all) continue;
                const u32 bits = bpp8 ? 8 : 4, not = (1u << bits) - 1;
                if (hf) { if (bpp8) all = __builtin_bswap64(all); else { u32 b = __builtin_bswap32((u32)all); all = (b >> 4 & 0x0F0F0F0Fu) | (b & 0x0F0F0F0Fu) << 4; } }
                all >>= ix * bits;
                for (; n--; px++, all >>= bits) {
                    const u32 idx = all & not;
                    if (!idx) continue;
                    if (mode == 2) { o->win[px] = 1; continue; }
                    if (pr > o->prio[px]) continue;
                    o->col[px] = (pal ? rd16v(pal + idx * 2) : 0) | 0x8000; o->prio[px] = (u8)pr; o->semi[px] = (u8)semi; o->eva[px] = 0;
                    any_semi |= semi; o->prios |= 1u << pr;
                }
            }
            continue;
        }
        for (int sx = 0; sx < bw; sx++) {
            int px = x + sx;
            if (px < 0 || px >= width) continue;
            int mx = sx;
            if (mosaic) { mx -= (int)((u32)(px + from + 512) % omh); if (mx < 0) mx = 0; }    /* blocks are aligned to the screen */
            int tx, ty;
            if (affine) {
                s32 cx = mx - bw / 2, cy = ly - bh / 2;
                tx = ((pa * cx + pb * cy) >> 8) + w / 2;
                ty = ((pc * cx + pd * cy) >> 8) + hh / 2;
                if (tx < 0 || ty < 0 || tx >= w || ty >= hh) continue;
            } else {
                tx = (a1 & 0x1000) ? w - 1 - mx : mx;
                ty = (a1 & 0x2000) ? hh - 1 - ly : ly;
            }
            u16 c;
            int semi = mode == 1, eva = 0;
            if (mode == 3) {                    /* bitmap sprite: direct colour with an alpha bit; bits 12-15 of attribute 2 are its alpha */
                u32 off;
                if (dispcnt & 0x40) {           /* 1D: rows are the sprite's width apart */
                    u32 bd = (engine == 0 && (dispcnt & 0x400000)) ? 256 : 128;
                    off = tile * bd + ((u32)ty * (u32)w + (u32)tx) * 2;
                } else {                        /* 2D: a bitmap 128 or 256 pixels wide, tile numbers split into x and y */
                    u32 maskx = (dispcnt & 0x20) ? 0x1F : 0x0F, stride = (dispcnt & 0x20) ? 512 : 256;
                    off = (tile & maskx) * 16 + (tile & ~maskx) * 0x80 + (u32)ty * stride + (u32)tx * 2;
                }
                c = vhalf(s, engine, 1, off);
                if (!(c & 0x8000)) continue;
                semi = 2; eva = (int)palb + 1;
            } else {
                u32 off;
                u32 tcol = (u32)tx >> 3, trow = (u32)ty >> 3, ix = (u32)tx & 7, iy = (u32)ty & 7;
                if (map1d) off = tile * bound + (trow * (u32)(w >> 3) + tcol) * (bpp8 ? 64 : 32);
                else off = tile * 32 + trow * 1024 + tcol * (bpp8 ? 64 : 32);   /* 2D: rows of 32 tiles */
                if (bpp8) {
                    u8 idx = vbyte(s, engine, 1, off + iy * 8 + ix);
                    if (!idx) continue;
                    c = ext ? ext_color(engine ? 3 : 1, 0, palb * 256 + idx) : pal16(s, engine, 0x100 + idx);
                } else {
                    u8 b = vbyte(s, engine, 1, off + iy * 4 + ix / 2);
                    u8 idx = (ix & 1) ? b >> 4 : b & 15;
                    if (!idx) continue;
                    c = pal16(s, engine, 0x100 + palb * 16 + idx);
                }
            }
            if (mode == 2) { o->win[px] = 1; continue; }    /* its colour and priority don't matter */
            if ((int)pr <= o->prio[px]) {
                o->col[px] = c | 0x8000; o->prio[px] = (u8)pr; o->semi[px] = (u8)semi; o->eva[px] = (u8)eva;
                any_semi |= semi; o->prios |= 1u << pr;
            }
        }
    }
    return any_semi;
}

static struct { u32 frame, rolled; u16 still[128], at[128][2], hofs[4]; u32 rest[4]; } mem[2];         /* not_away: by engine */
/* A label that slides off the screen is left standing just beyond its edge, and in a wide picture it stood there cut in two. Over a view in 3D that no 2D layer goes
 * along with, what is wholly beside the screen and does not move is such a one, put away; while it moves it is shown. Which sprites are not, a bit each. */
static const u32 *not_away(Nds *s, int engine, const u8 *io, u32 dispcnt, int is3d) {
    if (mem[engine].frame == s->frame) return mem[engine].rest;
    const int next = s->frame - mem[engine].frame < 9; const u8 *oam = s->oam + engine * 0x400;
    mem[engine].frame = s->frame;
    for (int i = 1; i < 4; i++) {
        const u16 h = rd16v(io + 0x10 + 4 * i) & 0x1FF;
        if (!next) mem[engine].rolled = s->frame - 48;          /* what is put away stands still already, and is not to be seen for long */
        else if (h != mem[engine].hofs[i] && (dispcnt >> (8 + i) & 1)) mem[engine].rolled = s->frame;
        mem[engine].hofs[i] = h;
    }
    const int world = !is3d || s->frame - mem[engine].rolled < 60;
    for (int i = 0; i < 128; i++) {
        const u16 a0 = rd16v(oam + i * 8), a1 = rd16v(oam + i * 8 + 2); const int x = a1 & 511, w = obj_w[(a0 >> 14) % 3][a1 >> 14] << ((a0 & 0x300) == 0x300);
        u16 *n = &mem[engine].still[i];
        *n = next && a0 == mem[engine].at[i][0] && a1 == mem[engine].at[i][1] ? (u16)(*n + (*n < 999)) : 0;
        mem[engine].at[i][0] = a0; mem[engine].at[i][1] = a1;
        const int away = !world && *n >= 12 && x >= SCREEN_W && x + w <= 512;
        if (!(i & 31)) mem[engine].rest[i >> 5] = 0;
        mem[engine].rest[i >> 5] |= (u32)!away << (i & 31);
    }
    return mem[engine].rest;
}

static u16 blend_alpha(u16 a, u16 b, u32 eva, u32 evb) {
    u32 r = ((a & 31) * eva + (b & 31) * evb) >> 4;
    u32 g = (((a >> 5) & 31) * eva + ((b >> 5) & 31) * evb) >> 4;
    u32 bl = (((a >> 10) & 31) * eva + ((b >> 10) & 31) * evb) >> 4;
    if (r > 31) r = 31; if (g > 31) g = 31; if (bl > 31) bl = 31;
    return (u16)(r | (g << 5) | (bl << 10));
}

static u16 brighten(u16 c, u32 y, int up) {
    u32 r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    if (up) { r += ((31 - r) * y) >> 4; g += ((31 - g) * y) >> 4; b += ((31 - b) * y) >> 4; }
    else { r -= (r * y) >> 4; g -= (g * y) >> 4; b -= (b * y) >> 4; }
    return (u16)(r | (g << 5) | (b << 10));
}

/* WIN0H/WIN1H: X1 in the high byte, X2 (exclusive) in the low. X2 = 0 is 256, and so is an X2 below
 * X1; X1 = X2 = 0 is no window at all (GBATEK, DS Window Glitches). Returns [*x1, *x2). */
static void win_columns(u16 v, int *x1, int *x2) {
    *x1 = v >> 8; *x2 = v & 0xFF;
    if (!*x1 && !*x2) return;
    if (!*x2 || *x1 > *x2) *x2 = 256;
}

/* WIN0V/WIN1V: Y1 high, Y2 (exclusive) low. A Y2 over 192 or below Y1 reaches the last line. The DS
 * compares only 8 bits of its 0..262 line counter, so Y1 of 1..6 also fires in lines 257..262 and
 * the window is already on at line 0 (until Y2). */
static int win_rows(u16 v, int line) {
    int y1 = v >> 8, y2 = v & 0xFF;
    int end = y2 > 192 ? 192 : y2;
    if (line >= y1 && line < (y1 > y2 ? 192 : end)) return 1;
    return y1 >= 1 && y1 <= 6 && line < end;
}

/* One engine's composed line (BG, 3D, OBJ, windows, effects), as 15-bit colours. */
/* The two front-most 2D layers of each pixel and how many are before the 3D one, from back to front: a plain pass for each layer, which the
 * compiler turns into vectors. */
static void notes(HdRec *rec, const int *id_of, const int *pr_of, int n, const Layer *bgs, const ObjLine *obj, const u8 *wmask, u16 backdrop, int is3d, int blind, int any_semi) {
    u16 c1[SCREEN_W], c2[SCREEN_W], i1[SCREEN_W], i2[SCREEN_W], ps[SCREEN_W], fl[SCREEN_W];
    for (int x = 0; x < SCREEN_W; x++) { c1[x] = c2[x] = backdrop; i1[x] = i2[x] = 5; ps[x] = 16; fl[x] = wmask[x] >> 5 & 1; }
    for (int k = n - 1; k >= 0; k--) {
        const int id = id_of[k], pr = pr_of[k];
        u16 on[SCREEN_W];
        if (id == 0 && is3d) {
            for (int x = 0; x < SCREEN_W; x++) { ps[x] = wmask[x] & 1 ? 0 : ps[x]; fl[x] |= blind ? HD_SOLID3D : bgs[0].px[x] >> 15 << 1; }
            continue;
        }
        const u16 *px = id == 4 ? obj->col : bgs[id].px;
        for (int x = 0; x < SCREEN_W; x++) on[x] = (u16)-((px[x] >> 15) & (wmask[x] >> id));
        if (id == 4) for (int x = 0; x < SCREEN_W; x++) on[x] = obj->prio[x] == pr ? on[x] : 0;
        for (int x = 0; x < SCREEN_W; x++) {
            u16 m = on[x];
            c2[x] = (c1[x] & m) | (c2[x] & ~m); c1[x] = (px[x] & 0x7FFF & m) | (c1[x] & ~m);
            i2[x] = (i1[x] & m) | (i2[x] & ~m); i1[x] = ((u16)id & m) | (i1[x] & ~m);
            ps[x] -= m;
        }
    }
    if (any_semi) for (int x = 0; x < SCREEN_W; x++) if (i1[x] == 4 && obj->semi[x]) fl[x] |= (u16)(obj->semi[x] == 2 ? HD_OBJALPHA | (obj->eva[x] - 1) << 4 : HD_SEMI);
    u16 *o = (u16 *)(void *)rec;        /* as four halves each, which goes in vectors: c1, c2, id1 and id2, pos3d and fl */
    _Static_assert(sizeof(HdRec) == 8 && offsetof(HdRec, c2) == 2 && offsetof(HdRec, id1) == 4 && offsetof(HdRec, id2) == 5 && offsetof(HdRec, pos3d) == 6 && offsetof(HdRec, fl) == 7, "HdRec");
    for (int x = 0; x < SCREEN_W; x++) { o[x * 4] = c1[x]; o[x * 4 + 1] = c2[x]; o[x * 4 + 2] = (u16)(i1[x] | i2[x] << 8); o[x * 4 + 3] = (u16)((ps[x] > 1 ? 3 : ps[x]) | fl[x] << 8); }
}
/* whether the 3D layer has a 2D one behind it anywhere, and none before it: then it must be known where it is clear */
static int hides_2d(const int *id_of, const int *pr_of, int n, const Layer *bgs, const ObjLine *obj, const u8 *wmask) {
    int at = 0;
    u16 any = 0;
    while (at < n && id_of[at]) at++;
    for (int k = at + 1; k < n; k++) {
        const int id = id_of[k], pr = pr_of[k];
        const u16 *px = id == 4 ? obj->col : bgs[id].px;
        if (id == 4) { for (int x = 0; x < SCREEN_W; x++) any |= obj->prio[x] == pr && (wmask[x] & 17) == 17 ? px[x] : 0; }
        else for (int x = 0; x < SCREEN_W; x++) any |= (wmask[x] & wmask[x] >> id & 1) ? px[x] : 0;
    }
    return any >> 15;
}

/* ---- a HUD's pieces, which go to the edges of a wider display ----
 * Looked for as the first line is drawn, when the frame's sprites and maps are in place. */
static struct {
    int engine, any, sprites;       /* sprites: some of them go */
    u32 lines[6], mixed[6], pick[4], rest[4], show[4];       /* the lines with something of it, and those with other sprites too; which sprites go, the others, and those that go and are seen */
    int hides;                      /* what goes is not all seen: something lies before it */
    int n; struct { s16 x0, x1, y0, y1; u8 bg, hidden; } land[HUD_PIECES];        /* what goes of the backgrounds */
} hud;
typedef struct { int en[4], type[4], prio[4]; } Shown;

/* a tile without a pixel */
static int blank(int engine, u32 off, int bpp8) {
    const u8 *p = vptr(engine, 0, off); u64 v[8] = {0};
    if (p) memcpy(v, p, bpp8 ? 64 : 32);
    return !(v[0] | v[1] | v[2] | v[3] | v[4] | v[5] | v[6] | v[7]);
}
/* The islands of a text layer: tiles that touch, or have one empty one between them in a line. Returns how many pieces there are then. */
static int islands(int engine, const u8 *io, u32 dispcnt, int bg, HudPiece *p, u8 *of, int n) {
    const u16 cnt = rd16v(io + 8 + 2 * bg); const u32 h = rd16v(io + 0x10 + 4 * bg) & 0x1FF, v = rd16v(io + 0x12 + 4 * bg) & 0x1FF;
    u32 charbase = ((cnt >> 2) & 15) * 0x4000u, scrbase = ((cnt >> 8) & 31) * 0x800u;
    if (engine == 0) { charbase += ((dispcnt >> 24) & 7) * 0x10000u; scrbase += ((dispcnt >> 27) & 7) * 0x10000u; }
    const int bpp8 = cnt >> 7 & 1, size = cnt >> 14, first = n;
    u32 was = ~0u, wasnt = 0; u64 row[26];
    for (int r = 0; r < 25; r++) {
        const u32 my = (r + (v >> 3)) & (size & 2 ? 63 : 31); row[r] = 0;
        for (int c = 0; c < 33; c++) {
            const u32 mx = (c + (h >> 3)) & (size & 1 ? 63 : 31);
            const u16 e = vhalf(0, engine, 0, scrbase + ((mx >> 5) + (my >> 5) * (size & 1 ? 2 : 1)) * 0x800 + (my & 31) * 64 + (mx & 31) * 2);
            const u32 t = e & 0x3FF;
            if (t != was) { was = t; wasnt = blank(engine, charbase + t * (bpp8 ? 64 : 32), bpp8); }
            row[r] |= (u64)!wasnt << c;
        }
    }
    row[25] = 0;
    for (int r = 0; r < 25; r++) while (row[r]) {
        u64 is[25] = {0}; int y0 = r, y1 = r;
        is[r] = row[r] & -row[r];
        for (int again = 1; again;) {
            again = 0;
            for (int y = y0; y <= y1; y++) {
                u64 a = is[y] | (y ? is[y - 1] : 0) | (y < 24 ? is[y + 1] : 0);
                a = (is[y] | a | a << 1 | a >> 1 | is[y] << 2 | is[y] >> 2) & row[y];
                if (a != is[y]) { is[y] = a; again = 1; }
            }
            u64 a = is[y1] | is[y1] << 1 | is[y1] >> 1;
            if (y1 < 24 && a & row[y1 + 1]) { y1++; is[y1] = a & row[y1]; again = 1; }
            a = is[y0] | is[y0] << 1 | is[y0] >> 1;
            if (y0 && a & row[y0 - 1]) { y0--; is[y0] = a & row[y0]; again = 1; }
        }
        u64 all = 0;
        for (int y = y0; y <= y1; y++) { all |= is[y]; row[y] &= ~is[y]; }
        const int c0 = __builtin_ctzll(all), c1 = 64 - __builtin_clzll(all);
        if (n - first >= 32 || n >= HUD_PIECES) return first;          /* scattered all over: a pattern */
        of[n] = (u8)bg;
        p[n++] = (HudPiece){(s16)(c0 * 8 - (int)(h & 7)), (s16)(y0 * 8 - (int)(v & 7)), (s16)((c1 - c0) * 8), (s16)((y1 - y0 + 1) * 8), 1u << 31 | (u32)bg << 24 | ((c0 + (h >> 3)) & 63) << 8 | ((y0 + (v >> 3)) & 63), 0};
    }
    return n;
}
/* A box that opens over a piece, and stays where it is, covers it as a whole or not at all: a piece that has gone elsewhere must not be left there as rags. Marks the groups of which it
 * covers half or more. */
static void hud_covered(Nds *s, int engine, const u8 *io, u32 dispcnt, const Shown *L, const HudPiece *p, const u8 *of, const u8 *num, int n, u8 *hidden) {
    static int all[HUD_PIECES], under[HUD_PIECES]; u32 rest[4] = {0}; int any = 0;
#define PRIO(i) (of[i] < 4 ? L->prio[of[i]] : rd16v(s->oam + engine * 0x400 + num[i] * 8 + 4) >> 10 & 3)
#define BEFORE(k, i) (of[k] == 4 ? PRIO(k) < PRIO(i) || (PRIO(k) == PRIO(i) && (of[i] < 4 || num[k] < num[i])) : PRIO(k) < PRIO(i) || (of[i] < 4 && PRIO(k) == PRIO(i) && of[k] < of[i]))
    for (int i = 0; i < n; i++) { all[i] = under[i] = 0; hidden[i] = 0; if (!p[i].to && of[i] == 4) rest[num[i] >> 5] |= 1u << (num[i] & 31); }
    for (int i = 0; i < n; i++) if (p[i].to) {
        const int x0 = p[i].x < 0 ? 0 : p[i].x, x1 = p[i].x + p[i].w > SCREEN_W ? SCREEN_W : p[i].x + p[i].w, y0 = p[i].y < 0 ? 0 : p[i].y, y1 = p[i].y + p[i].h > SCREEN_H ? SCREEN_H : p[i].y + p[i].h;
        u8 by[5] = {0}; int some = 0;
        if (x1 <= x0 || y1 <= y0) continue;
        for (int k = 0; k < n; k++) if (!p[k].to && p[k].x < x1 && p[k].x + p[k].w > x0 && p[k].y < y1 && p[k].y + p[k].h > y0 && BEFORE(k, i)) by[of[k]] = 1, some = 1;
        if (some) for (int y = y0 + 1; y < y1; y += 4) {
            u8 off[SCREEN_W] = {0};
            for (int b = 0; b < 4; b++) if (by[b]) { Layer l; bg_line(s, engine, io, dispcnt, b, L->type[b], y, &l, 0, SCREEN_W); for (int x = x0; x < x1; x++) off[x] |= l.px[x] >> 15; }
            if (by[4]) { ObjLine o; objects(s, engine, io, dispcnt, y, &o, 0, SCREEN_W, rest); for (int x = x0; x < x1; x++) off[x] |= o.col[x] >> 15; }
            for (int x = x0; x < x1; x++) under[p[i].group] += off[x] * 4;
        }
        all[p[i].group] += (x1 - x0) * (y1 - y0);
        any |= under[p[i].group] != 0;
    }
    if (any) for (int i = 0; i < n; i++) hidden[i] = p[i].to && under[p[i].group] * 2 >= all[p[i].group];
#undef BEFORE
#undef PRIO
}
static struct { u16 h, v; } was[4];
static void hud_find(Nds *s, int engine, const u8 *io, u32 dispcnt, int is3d, const Shown *L) {
    static HudPiece p[HUD_PIECES]; static u8 of[HUD_PIECES], num[HUD_PIECES];
    HudScene c = {.frame = s->frame};
    int world = 0;
    hud.any = hud.n = hud.sprites = 0; hud.engine = engine;
    HdHud *const U = hires_hud(s->hi, engine, 0, &world);
    if (!U) return;
    const u16 mb = rd16v(io + 0x6C), bld = rd16v(io + 0x50), ey = rd16v(io + 0x54) & 31;
    c.dark = ((mb >> 14) == 1 || (mb >> 14) == 2) && (mb & 31) >= 13;
    c.dark |= (bld >> 6 & 3) >= 2 && ey >= 13 && (bld & 0x10) && (bld & 0xF);
    const int front = is3d ? L->prio[0] : 4;            /* behind the 3D nothing is a HUD's */
    int n = 0, wide = 0, area = 0;
    for (int i = 0; i < 4; i++) if (L->en[i] && !(is3d && i == 0) && !L->type[i]) {
        const u16 h = rd16v(io + 0x10 + 4 * i) & 0x1FF, v = rd16v(io + 0x12 + 4 * i) & 0x1FF;
        const int dx = abs((s16)((h - was[i].h) << 7) >> 7), dy = abs((s16)((v - was[i].v) << 7) >> 7);
        c.moves |= dx + dy > 0 && dx < 24 && dy < 24; was[i].h = h; was[i].v = v;
        if (rd16v(io + 8 + 2 * i) >> 14 && (h || v) && !(is3d && L->prio[i] < front)) wide = 1;        /* a map larger than the screen, seen from somewhere in it */
    }
    c.world = is3d && (world || wide);
    if (dispcnt >> 12 & 1) for (int i = 0; i < 128 && n < HUD_PIECES; i++) {
        const u16 a0 = rd16v(s->oam + engine * 0x400 + i * 8), a1 = rd16v(s->oam + engine * 0x400 + i * 8 + 2), a2 = rd16v(s->oam + engine * 0x400 + i * 8 + 4);
        const int two = (a0 & 0x300) == 0x300;
        if ((a0 & 0x300) == 0x200 || a0 >> 14 == 3 || ((a0 >> 10 & 3) == 2 ? !(dispcnt & 0x8000) : (a2 >> 10 & 3) > front)) continue;
        const int w = obj_w[a0 >> 14][a1 >> 14] << two, h = obj_h[a0 >> 14][a1 >> 14] << two;
        int x = a1 & 511, y = a0 & 255;
        if (y >= SCREEN_H) { if (y + h <= 256) continue; y -= 256; }
        if (x >= 256 + SIDE) x -= 512;
        if (x + w <= -SIDE) continue;
        of[n] = 4; num[n] = (u8)i; p[n++] = (HudPiece){(s16)x, (s16)y, (s16)w, (s16)h, 1u << 30 | (a2 & 0xF3FF) | (u32)(a0 >> 14) << 16 | (u32)(a1 >> 14) << 18 | (u32)(a0 >> 13 & 1) << 20 | (u32)((a0 >> 10 & 3) == 2) << 21, 0};
        const int x0 = x < 0 ? 0 : x, x1 = x + w > 256 ? 256 : x + w;
        if (x1 > x0 && (a0 >> 10 & 3) != 2) area += (x1 - x0) * h;
    }
    /* the layers before the 3D; where there is none, the first one, if it is mostly clear */
    int best = 4;
    for (int i = 0; i < 4; i++) if (L->en[i] && L->prio[i] < best) best = L->prio[i];
    for (int i = 0; i < 4; i++) {
        if (!L->en[i] || (is3d && i == 0)) continue;
        if (is3d ? L->prio[i] >= front : L->prio[i] != best) continue;
        /* a layer that is as it was needs no second look, but for one now and then: its tiles may be others */
        static struct { u64 key; int in, left, right, n, lit; HudPiece p[32]; } had[4];
        const u16 cnt = rd16v(io + 8 + 2 * i); u64 key = 1469598103934665603ull ^ (s->frame >> 4) ^ (u64)engine << 40 ^ (u64)is3d << 41 ^ (u64)L->type[i] << 42 ^ (u64)cnt << 44;
#define MIX(v) key = (key ^ (v)) * 0x9E3779B97F4A7C15ull, key ^= key >> 29
        MIX(dispcnt); MIX(rd32v(io + 0x10 + 4 * i));
        if (L->type[i]) for (int k = 0; k < 16; k += 4) MIX(rd32v(io + (i == 2 ? 0x20 : 0x30) + k));
        else {
            const u32 at = (cnt >> 8 & 31) * 0x800u + (engine ? 0 : (dispcnt >> 27 & 7) * 0x10000u), big = (cnt >> 14 & 1) + 1, v = rd16v(io + 0x12 + 4 * i) & 0x1FF;
            for (u32 r = 0; r < 25; r++) { const u32 my = (r + (v >> 3)) & (cnt >> 15 ? 63 : 31);
                for (u32 b = 0; b < big; b++) { const u8 *q = vptr(engine, 0, at + (b + (my >> 5) * big) * 0x800 + (my & 31) * 64); if (q) for (int k = 0; k < 64; k += 8) { u64 z; memcpy(&z, q + k, 8); MIX(z); } } }
        }
#undef MIX
        int in = had[i].in, left = had[i].left, right = had[i].right; const int stale = had[i].key != key;
        if (stale) {
        Layer l; in = left = right = 0; had[i].lit = 0;
        for (int y = 12; y < SCREEN_H; y += 24) { bg_line(s, engine, io, dispcnt, i, L->type[i], y, &l, 0, SCREEN_W); for (int x = 0; x < SCREEN_W; x += 4) in += l.px[x] >> 15, had[i].lit |= l.px[x] >> 15 && l.px[x] & 0x7FFF; left += l.px[2] >> 15; right += l.px[SCREEN_W - 3] >> 15; }
        had[i].in = in; had[i].left = left; had[i].right = right; had[i].n = 0;
        if (!L->type[i] && in * 5 < 512 * 2) {
            const int k = islands(engine, io, dispcnt, i, p, of, n);
            had[i].n = k - n; memcpy(had[i].p, p + n, (size_t)(k - n) * sizeof *p);
        }
        had[i].key = key;
        }
        const int blind = !had[i].lit && in * 5 > 512;          /* nothing but black: a wipe that opens or shuts, no page. What lies under it is there when it is gone */
        if (is3d && !blind && ((left > 2 && right > 2) || in * 5 > 512 * 2)) c.closed = 1;                /* a frame, a helmet, a page */
        if (!blind) area += in * 96;
        for (int k = 0; k < had[i].n && n < HUD_PIECES; k++) { of[n] = (u8)i; p[n++] = had[i].p[k]; if (is3d && !c.closed && had[i].p[k].w > 230) c.closed = 2; }     /* a bar from edge to edge, or the upper rim of a helmet */
        if (!is3d) break;
    }
    if (area > SCREEN_W * SCREEN_H * (c.closed == 2 ? 65 : 45) / 100) c.closed = 1;
    hud_decide(p, n, &c);
    static u8 hidden[HUD_PIECES]; hud_covered(s, engine, io, dispcnt, L, p, of, num, n, hidden);
    memset(hud.lines, 0, sizeof hud.lines); memset(hud.pick, 0, sizeof hud.pick); memset(hud.show, 0, sizeof hud.show); hud.hides = 0;
    for (int i = 0; i < n; i++) if (p[i].to) {
        hud.any = 1;
        hud.hides |= hidden[i];
        if (U->goes < HUD_GOES && !hidden[i]) U->go[U->goes++] = (HudGo){p[i].x, p[i].y, p[i].w, p[i].h, p[i].to};
        if (of[i] == 4) { hud.sprites = 1; hud.pick[num[i] >> 5] |= 1u << (num[i] & 31); if (!hidden[i]) hud.show[num[i] >> 5] |= 1u << (num[i] & 31); }
        else { hud.land[hud.n].x0 = p[i].x; hud.land[hud.n].x1 = (s16)(p[i].x + p[i].w); hud.land[hud.n].y0 = p[i].y; hud.land[hud.n].y1 = (s16)(p[i].y + p[i].h); hud.land[hud.n].hidden = hidden[i]; hud.land[hud.n++].bg = of[i]; }
        for (int y = p[i].y < 0 ? 0 : p[i].y; y < p[i].y + p[i].h && y < SCREEN_H; y++) hud.lines[y >> 5] |= 1u << (y & 31);
    }
    for (int i = 0; i < 4; i++) hud.rest[i] = ~hud.pick[i];
    memset(hud.mixed, 0, sizeof hud.mixed);
    if (hud.sprites) for (int i = 0; i < 128; i++) if (hud.rest[i >> 5] >> (i & 31) & 1) {
        const u16 a0 = rd16v(s->oam + engine * 0x400 + i * 8), a1 = rd16v(s->oam + engine * 0x400 + i * 8 + 2);
        if ((a0 & 0x300) == 0x200 || a0 >> 14 == 3) continue;
        const int h = obj_h[a0 >> 14][a1 >> 14] << ((a0 & 0x300) == 0x300), y = a0 & 255;
        if (y < SCREEN_H || y + h > 256) for (int k = 0; k < h; k++) { const int l = (y + k) & 255; if (l < SCREEN_H) hud.mixed[l >> 5] |= 1u << (l & 31); }
    }
}
/* The notes of a line without what goes, and that by itself, as far as it can be seen where the DS has it. */
static void hud_line(Nds *s, int engine, const u8 *io, u32 dispcnt, int line, HdHud *U, HdRec *rec, const int *id_of, const int *pr_of, int n, const Layer *bgs, const ObjLine *obj, int objon, const u8 *wmask, u16 backdrop, int is3d, int blind, int any_semi) {
    ObjLine rest, own; Layer left[4]; u8 land[4][SCREEN_W];
    int cut = 0;
    if (objon && hud.sprites && !part && !(hud.mixed[line >> 5] >> (line & 31) & 1)) { own = *obj; memset(&rest, 0, sizeof rest); memset(rest.prio, 4, sizeof rest.prio); }
    else if (objon && hud.sprites) { objects(s, engine, io, dispcnt, line, &rest, 0, SCREEN_W, hud.rest); objects(s, engine, io, dispcnt, line, &own, 0, SCREEN_W, hud.pick); }
    for (int i = 0; i < hud.n; i++) if (line >= hud.land[i].y0 && line < hud.land[i].y1) {
        const int b = hud.land[i].bg;
        if (!(cut >> b & 1)) { left[b] = bgs[b]; memset(land[b], 0, SCREEN_W); cut |= 1 << b; }
        for (int x = hud.land[i].x0 < 0 ? 0 : hud.land[i].x0; x < hud.land[i].x1 && x < SCREEN_W; x++) { left[b].px[x] = 0; land[b][x] = hud.land[i].hidden ? 2 : 1; }
    }
    if (cut) for (int b = 0; b < 4; b++) if (!(cut >> b & 1)) left[b] = bgs[b];
    /* a window in the shape of sprites goes with them: a box that hides the 3D behind it */
    u8 open[SCREEN_W], shut[SCREEN_W]; const u16 winout = rd16v(io + 0x4A); int holes = 0;
    const u8 in = winout >> 8 & 0x3F, out = winout & 0x3F;
    if (objon && hud.sprites && (dispcnt & 0x8000) && in != out) {
        memcpy(open, wmask, sizeof open);
        for (int x = 0; x < SCREEN_W; x++) { shut[x] = own.win[x] && !rest.win[x] && wmask[x] == in; holes |= shut[x]; if (shut[x]) open[x] = out; }
        holes &= is3d && (out & 1) && !(in & 1);
    }
    notes(rec, id_of, pr_of, n, cut ? left : bgs, objon && hud.sprites ? &rest : obj, objon && hud.sprites && (dispcnt & 0x8000) && in != out ? open : wmask, backdrop, is3d, blind, any_semi);
    U->on[line] = (u8)(1 + engine); U->over[line] = 0;
    if (hud.hides && objon && hud.sprites) { objects(s, engine, io, dispcnt, line, &own, 0, SCREEN_W, hud.show); if (holes) for (int x = 0; x < SCREEN_W; x++) shut[x] &= own.win[x]; }
    int seen = 0;               /* a background before the first of its pieces that has something here covers them, where they are and where they go */
    for (int j = 0; j < n && !seen; j++) { const int id = id_of[j]; if (id == 4) seen = objon && hud.sprites; else if (cut >> id & 1 || (id == 0 && is3d)) seen = 1; else U->over[line] |= (u8)(1 << id); }
    memset(U->px[line], 0, sizeof U->px[line]);
    for (int k = 0; k < 2; k++) for (int i = 0; i < HUD_WIDE; i++) {
        const int x = k ? SCREEN_W - HUD_WIDE + i : i;
        if (!(objon && hud.sprites && own.col[x]) && !cut && !(holes && shut[x])) continue;
        HdRec *o = &U->px[line][k][i];
        for (int j = 0; j < n && o->pos3d < 2; j++) {
            const int id = id_of[j];
            if (id == 0 && is3d) break;
            if (!(wmask[x] >> id & 1)) continue;
            u16 v;
            if (id == 4) {
                if (obj->prio[x] != pr_of[j] || !((v = obj->col[x]) & 0x8000)) continue;
                if (!hud.sprites || own.prio[x] != obj->prio[x] || own.col[x] != v) { if (hud.hides) continue; break; }
                if (!o->pos3d && obj->semi[x]) o->fl |= (u8)(obj->semi[x] == 2 ? HD_OBJALPHA | (obj->eva[x] - 1) << 4 : HD_SEMI);
            } else {
                if (!((v = bgs[id].px[x]) & 0x8000)) continue;
                if (!(cut >> id & 1) || land[id][x] != 1) { if (hud.hides || U->over[line] >> id & 1) continue; break; }
            }
            if (!o->pos3d) { o->c1 = v & 0x7FFF; o->id1 = (u8)id; o->fl |= wmask[x] >> 5 & 1; } else { o->c2 = v & 0x7FFF; o->id2 = (u8)id; }
            o->pos3d++;
        }
        if (holes && shut[x] && o->pos3d < 2) {
            if (!o->pos3d) { o->c1 = backdrop; o->id1 = 5; }
            o->c2 = backdrop; o->id2 = 5; o->pos3d = 2;
        }
    }
}

static struct { u32 name; u16 map[64 * 64]; u8 how[64]; } kept[2][4];           /* gpu2d_left_out. how: of each row: 1, 2: written as far as the screen's left, right edge, 4: and beyond */
/* A place larger than its map is written into it row by row, as a whole at first and then just before a row comes into sight. Some games write all of a row, others no more
 * of it than the screen shows, and beside that lies what was there before. Told by what has changed in the map since the picture before (HdSide.alone). */
u8 gpu2d_left_out(Nds *s, int engine, u32 dispcnt, int bg, u32 cnt, u32 hofs, u32 vofs) {
    const u32 base = (cnt >> 8 & 31) * 0x800 + (engine ? 0 : (dispcnt >> 27 & 7) << 16), W = 64, H = cnt & 0x8000 ? 64 : 32;
    const u32 name = base << 8 | 1u << 31 | (cnt >> 14 & 3); const int known = kept[engine][bg].name == name;
    for (u32 b = 0; b < H / 16; b++) if (!vram_engine_ptr(s, engine, 0, base + b * 0x800)) return 0;
    u16 *old = kept[engine][bg].map; u8 *how = kept[engine][bg].how, now[64] = {0}; int many = 0, rows[3] = {0};
    if (!known) { memset(how, 0, 64); kept[engine][bg].name = name; }
    for (u32 b = 0; b < H / 16; b++) {
        const u8 *m = vram_engine_ptr(s, engine, 0, base + b * 0x800);
        if (!known) memcpy(old + b * 1024, m, 2048);
        else if (memcmp(old + b * 1024, m, 2048)) for (u32 y = 0; y < 32; y++) if (memcmp(old + (b * 32 + y) * 32, m + y * 64, 64)) now[(b / 2) * 32 + y] = 1;
    }
    for (u32 y = 0; y < H; y++) many += now[y];
    if (many > 19) memset(how, 0, 64);          /* another place */
    for (u32 y = 0; y < H && many; y++) {
        if (!now[y]) continue;
        u8 new_[64] = {0}; u16 row[64]; int n = 0, wide = 0, any = 0;     /* by columns from the screen's left edge on; any: which sides hold more than one tile over and over */
        for (u32 x = 0; x < W; x++) {
            const u32 b = (y >> 5) * 2 + (x >> 5); const u16 v = rd16v(vram_engine_ptr(s, engine, 0, base + b * 0x800) + (y & 31) * 64 + (x & 31) * 2);
            u16 *o = &old[(b * 32 + (y & 31)) * 32 + (x & 31)]; if (v != *o) new_[(x - (hofs >> 3)) & 63] = 1; *o = v; row[(x - (hofs >> 3)) & 63] = v;
        }
        for (int i = 1; i < 14; i++) any |= (row[48 + i] != row[48]) | (row[34 + i] != row[34]) << 1;
        const u32 from = (y - (vofs >> 3)) & (H - 1);
        if (many < 20 && from > 0 && from < 23) continue;       /* in sight: something in the place itself changed */
        for (int i = 0; i < 33; i++) n += new_[i];
        for (int i = 35; i < 62; i++) wide += new_[i];
        if (wide > 1) how[y] = 4;
        else if (n > 7) { const int to = ((new_[0] + new_[1] + new_[2] + new_[3] > 1) | (new_[29] + new_[30] + new_[31] + new_[32] > 1) << 1) & any; if (to) how[y] = (u8)to; }
    }
    /* (any: a place that ends there leaves nothing out) */
    for (u32 y = 0; y < H; y++) for (int k = 0; k < 3; k++) rows[k] += how[y] >> k & 1;
    return (u8)((rows[0] > 1 && rows[0] > rows[2]) | (rows[1] > 1 && rows[1] > rows[2]) << 1);
}
void gpu2d_learnt(Learnt *L) {
    for (int e = 0; e < 2; e++) {
        learnt_frame(L, &mem[e].frame); learnt_frame(L, &mem[e].rolled); const u32 f = mem[e].frame, r = mem[e].rolled;
        learnt(L, &mem[e], sizeof mem[e]); if (L->way >= LEARNT_READ) mem[e].frame = f, mem[e].rolled = r;
    }
    learnt(L, kept, sizeof kept); learnt(L, was, sizeof was);
}
static void compose_line(Nds *s, int engine, int line, const u8 *io, u16 *line_px) {
    u32 dispcnt; memcpy(&dispcnt, io, 4);
    int bgmode = dispcnt & 7;
    Layer bgs[4];
    u8 a3d[SCREEN_W];
    int en[4] = {0, 0, 0, 0}, types[4] = {0, 0, 0, 0};
    int is3d = engine == 0 && (dispcnt & 8) && (dispcnt & 0x100);
    HdRec *rec;
    HdLine *H = s->hi ? hires_hd_line(s->hi, engine, line, &rec) : 0;
    int blind = H && is3d && gpu3d_waits() && !capture_covers(s, line), backed = blind && gpu3d_backed(s);
    for (int i = 0; i < 4; i++) {
        if (!(dispcnt & (0x100u << i))) continue;
        if (i == 0 && is3d && blind) { memset(bgs[0].px, 0, sizeof bgs[0].px); memset(a3d, 31, sizeof a3d); en[0] = 1; continue; }
        if (i == 0 && is3d) { bg0_3d(s, io, line, &bgs[0], a3d); en[0] = 1; continue; }
        int type = 0;   /* 0 text, 1 affine, 2 extended, 3 large bitmap */
        if (i == 3) type = (bgmode == 1 || bgmode == 2) ? 1 : (bgmode >= 3 && bgmode <= 5) ? 2 : 0;
        if (i == 2) type = (bgmode == 2 || bgmode == 4) ? 1 : (bgmode == 5) ? 2 : 0;
        if (bgmode == 6) { if (i != 0 && !(i == 2 && engine == 0)) continue; if (i == 2) type = 3; }
        bg_line(s, engine, io, dispcnt, i, type, line, &bgs[i], 0, SCREEN_W);
        en[i] = 1; types[i] = type;
    }
    ObjLine obj;
    int objon = (dispcnt >> 12) & 1, any_semi = 0;
    if (objon) any_semi = objects(s, engine, io, dispcnt, line, &obj, 0, SCREEN_W, 0);
    /* windows: per pixel, which layers (bits 0-3 BG, 4 OBJ) and whether effects (5) are on there */
    u8 wmask[SCREEN_W], hdmask[SCREEN_W];
    HdSide *D = H ? hires_side(s->hi, engine, line) : 0;
    if (D) { const u8 m = io[0x4C]; D->won = 0; D->grain[0] = (u8)((m & 15) + 1); D->grain[1] = (u8)((m >> 4) + 1);
        for (int k = 0; k < 2; k++) { for (int i = 0; i < 4; i++) D->lies[k][i] = (s16)rd16v(io + 0x20 + 16 * k + 2 * i); for (int i = 0; i < 2; i++) D->lies[k][4 + i] = (s32)(rd32v(io + 0x28 + 16 * k + 4 * i) << 4) >> 4; }
    }
    u32 winen = (dispcnt >> 13) & 7;
    if (!winen) { memset(wmask, 0x3F, sizeof wmask); if (D) D->wm[0] = D->wm[1] = 0x3F; }
    else {
        u16 winin = rd16v(io + 0x48), winout = rd16v(io + 0x4A);
        int in[2] = {0, 0}, c1[2] = {0, 0}, c2[2] = {0, 0};
        for (int w = 0; w < 2; w++) {
            if (!(winen & (1u << w))) continue;
            in[w] = win_rows(rd16v(io + 0x44 + 2 * w), line);
            win_columns(rd16v(io + 0x40 + 2 * w), &c1[w], &c2[w]);
        }
        memset(wmask, winout & 0x3F, sizeof wmask);
        if ((winen & 4) && objon) for (int x = 0; x < SCREEN_W; x++) wmask[x] = obj.win[x] ? winout >> 8 & 0x3F : wmask[x];
        for (int w = 1; w >= 0; w--) if (in[w] && c2[w] > c1[w]) memset(wmask + c1[w], winin >> (8 * w) & 0x3F, (size_t)(c2[w] - c1[w]));
        if (D) {        /* a window that ends at the outermost columns goes on beside the screen, and what it hides of them, which a DS's frame covers, is shown */
            for (int k = 0; k < 2; k++) D->wm[k] = ((winen & 4) && objon && obj.win[k ? SCREEN_W - 5 : 4] ? winout >> 8 : winout) & 0x3F;
            D->won = (u8)(in[0] | in[1] << 1); D->wi[0] = winin & 0x3F; D->wi[1] = winin >> 8 & 0x3F;
            memcpy(hdmask, wmask, sizeof hdmask);
            for (int w = 0; w < 2; w++) { D->wx[w][0] = (s16)c1[w]; D->wx[w][1] = (s16)c2[w]; }
            for (int k = 0; k < 2; k++) {
                u8 m = D->wm[k];
                for (int w = 1; w >= 0; w--) if (in[w] && (k ? c1[w] < SCREEN_W - SIDE_HID && c2[w] >= SCREEN_W - SIDE_HID : c1[w] <= SIDE_HID && c2[w] > SIDE_HID)) m = D->wi[w];
                memset(hdmask + (k ? SCREEN_W - SIDE_HID : 0), m, SIDE_HID);
            }
        }
    }
    int bgprio[4];
    for (int i = 0; i < 4; i++) bgprio[i] = rd16v(io + 8 + 2 * i) & 3;
    u16 bldcnt = rd16v(io + 0x50), bldalpha = rd16v(io + 0x52), bldy = rd16v(io + 0x54);
    u32 eva = bldalpha & 31, evb = (bldalpha >> 8) & 31, ey = bldy & 31;
    if (eva > 16) eva = 16; if (evb > 16) evb = 16; if (ey > 16) ey = 16;
    int effect = (bldcnt >> 6) & 3;
    u16 backdrop = pal16(s, engine, 0);
    if (D && line == 0 && H->screen == hires_hud_screen(s->hi) && !part) { Shown L; for (int i = 0; i < 4; i++) { L.en[i] = en[i]; L.type[i] = types[i]; L.prio[i] = bgprio[i]; } hud_find(s, engine, io, dispcnt, is3d, &L); }
    /* the layers front to back: for each priority the sprites, then the backgrounds by number */
    int seq_id[8], seq_pr[8], nseq = 0;        /* up to four BGs, and a sprite entry for each priority */
    for (int pr = 0; pr < 4; pr++) {
        if (objon && obj.prios >> pr & 1) { seq_id[nseq] = 4; seq_pr[nseq++] = pr; }
        for (int i = 0; i < 4; i++) if (en[i] && bgprio[i] == pr) { seq_id[nseq] = i; seq_pr[nseq++] = pr; }
    }
    static struct { int calm, some, like, out; } sways[2][4];
    if (D) {            /* what is beside the screen */
        D->on = 1; D->is3d = (u8)is3d; D->backdrop = backdrop & 0x7FFF;
        Layer far;
        for (int i = 0; i < 4; i++) {
            D->kind[i] = 0; D->alone[i] = 0; D->sway[i] = 0;
            if (!en[i] || (i == 0 && is3d)) continue;
            u16 cnt = rd16v(io + 8 + 2 * i);
            D->kind[i] = types[i] ? 2 : 1; D->cnt[i] = cnt; D->again[i] = 0;
            if (types[i]) {
                D->at[i] = (s16)(s->bgref[engine][i - 2].v[0] >> 8); D->down[i] = (s16)((s->bgref[engine][i - 2].v[1] >> 8) - s->bgref[engine][i - 2].line[1]);
                D->round[i] = (cnt & 0x2000) && (types[i] == 2 && (cnt & 0x80) ? (cnt >> 14) == 1 : (cnt >> 14) <= 1);
            } else { D->at[i] = (s16)(rd16v(io + 0x10 + 4 * i) & 0x1FF); D->down[i] = (s16)(rd16v(io + 0x12 + 4 * i) & 0x1FF); D->round[i] = !(cnt & 0x4000); if (!line && !part && cnt & 0x4000) D->alone[i] = gpu2d_left_out(s, engine, dispcnt, i, cnt, (u32)D->at[i], (u32)D->down[i]); }
            /* a visor or a cockpit that sways: its left and right edges have nothing to do with each other, and it never goes far */
            const int way = types[i] ? 99 : (s8)D->at[i];
            if (!line && !part) { sways[engine][i].calm = is3d && D->round[i] && bgprio[i] < bgprio[0] && way >= -SIDE_IN && way <= SIDE_IN ? sways[engine][i].calm + 1 : 0;
                if (sways[engine][i].calm < 30 || sways[engine][i].some > 3) sways[engine][i].out = sways[engine][i].calm >= 30 && sways[engine][i].like * 2 < sways[engine][i].some; sways[engine][i].some = sways[engine][i].like = 0; }
            D->sway[i] = sways[engine][i].out && way >= -SIDE_IN && way <= SIDE_IN ? (s8)way : 0;
            if (sways[engine][i].calm) { const u16 a = bgs[i].px[-way & 255], b = bgs[i].px[(-way - 1) & 255]; int some = 0; for (int x = 0; x < abs(way); x++) some |= bgs[i].px[way > 0 ? SCREEN_W - 1 - x : x]; sways[engine][i].some += some >> 15; sways[engine][i].like += (a & b) >> 15 && a == b; }
            int same = 1;
            for (int x = 1; x < SCREEN_W; x++) same &= bgs[i].px[x] == bgs[i].px[0];
            if (same) D->again[i] = 0x80;       /* one colour, which tells nothing */
            else if (D->round[i]) for (int k = 0; k < 5; k++) {
                const int by = 8 << k; const u16 *px = bgs[i].px; int not = 0;
                for (int x = 0; x + by < SCREEN_W && not <= 3; x += 32) { const int to = x + 32 < SCREEN_W - by ? x + 32 : SCREEN_W - by; for (int z = x; z < to; z++) not += px[z] != px[z + by]; }
                D->again[i] |= (u8)((not <= 3) << k);
            }
            for (int k = 0; k < 2; k++) { bg_line(s, engine, io, dispcnt, i, types[i], line, &far, k ? SCREEN_W : -SIDE, SIDE); memcpy(D->bg[i][k], far.px, SIDE * 2); }
            memcpy(D->in[i][0], bgs[i].px, SIDE_IN * 2); memcpy(D->in[i][1], bgs[i].px + SCREEN_W - SIDE_IN, SIDE_IN * 2);
        }
        u32 prios = 0; const u32 *rest = not_away(s, engine, io, dispcnt, is3d);
        for (int k = 0; k < 2; k++) {
            if (!objon || !obj.beyond) { memset(D->obj[k], 0, sizeof D->obj[k]); continue; }
            ObjLine o; u32 pick[4]; memcpy(pick, rest, sizeof pick);
            if (hud.sprites) for (int i = 0; i < 4; i++) pick[i] &= hud.rest[i];
            objects(s, engine, io, dispcnt, line, &o, k ? SCREEN_W : -SIDE, SIDE, pick);
            prios |= o.prios;
            memcpy(D->obj[k], o.col, SIDE * 2); memcpy(D->oprio[k], o.prio, SIDE); memcpy(D->osemi[k], o.semi, SIDE); memcpy(D->oeva[k], o.eva, SIDE);
        }
        D->nseq = 0;
        for (int pr = 0; pr < 4; pr++) {
            if (prios >> pr & 1) { D->id[D->nseq] = 4; D->pr[D->nseq++] = (u8)pr; }
            for (int i = 0; i < 4; i++) if (en[i] && bgprio[i] == pr) { D->id[D->nseq] = (u8)i; D->pr[D->nseq++] = (u8)pr; }
        }
    }
    if (H) {            /* the two front-most 2D layers of each pixel, and where the 3D layer lies among them: the remastered picture puts its own 3D in */
        H->is3d = (u8)is3d; H->effect = (u8)effect; H->eva = (u8)eva; H->evb = (u8)evb; H->ey = (u8)ey; H->bldcnt = bldcnt;
        H->hofs = rd16v(io + 0x10) & 0x1FF; H->blind = (u8)blind; H->taken = engine == 0 && capture_covers(s, line) ? (u8)capture_whole(s) : 0;
        if (blind && !backed && hides_2d(seq_id, seq_pr, nseq, bgs, &obj, wmask)) { bg0_3d(s, io, line, &bgs[0], a3d); blind = 0; H->blind = 2; }
        if (!is3d && hires_hd_plain(s->hi, H->screen)) H->unnoted = 1;
        else {
            const u8 *mask = D && winen ? hdmask : wmask;
            u16 round_[4][SIDE_IN];                     /* what came round is not shown there */
            #define CAME(i) bgs[i].px + (D->sway[i] > 0 ? SCREEN_W - D->sway[i] : 0)
            if (D) for (int i = 1; i < 4; i++) if (D->kind[i] && D->sway[i]) { const size_t n = (size_t)abs(D->sway[i]) * 2; memcpy(round_[i], CAME(i), n); memset(CAME(i), 0, n); }
            int on = D && hud.any && hud.engine == engine && (hud.lines[line >> 5] >> (line & 31) & 1);
            HdHud *U = on ? hires_hud(s->hi, engine, line, 0) : 0;
            if (U) hud_line(s, engine, io, dispcnt, line, U, rec, seq_id, seq_pr, nseq, bgs, &obj, objon, mask, backdrop & 0x7FFF, is3d, blind, any_semi);
            else notes(rec, seq_id, seq_pr, nseq, bgs, &obj, mask, backdrop & 0x7FFF, is3d, blind, any_semi);
            if (D) for (int i = 1; i < 4; i++) if (D->kind[i] && D->sway[i]) memcpy(CAME(i), round_[i], (size_t)abs(D->sway[i]) * 2);
            #undef CAME
        }
        if (part && !H->unnoted) return;
        if (blind || (!H->unnoted && !(engine == 0 && capture_covers(s, line)) && hires_unseen(s->hi))) { memset(line_px, 0, SCREEN_W * 2); return; }      /* nobody shows it */
    }
    HiLine hl;
    /* See-through 3D blends with a second target under it whatever else is asked for: no first target, another effect, a window without effects (GBATEK's note, BlocksDS, melonDS) */
    const int glass = is3d && (bldcnt >> 8 & 0x3F);
    int noted = is3d && s->hi && !H && hires_line(s->hi, line, &hl), simple = !winen && effect == 0 && !any_semi && !glass;
    if (noted && simple) {
        /* the same as below where nothing blends: a pass for each layer, back to front */
        for (int x = 0; x < SCREEN_W; x++) hl.without[x] = backdrop & 0x7FFF;
        memset(hl.kind, HK_FRONT, SCREEN_W); memset(hl.ea, 0, SCREEN_W); memset(hl.eb, 0, SCREEN_W); memset(hl.other, 0, SCREEN_W * 2);
        int at3d = 0;
        while (seq_id[at3d] != 0) at3d++;
        for (int k = nseq - 1; k >= 0; k--) {
            int id = seq_id[k];
            u8 kind = k < at3d ? HK_FINAL : HK_FRONT, pr = (u8)seq_pr[k];
            if (id == 4) { for (int x = 0; x < SCREEN_W; x++) if ((obj.col[x] & 0x8000) && obj.prio[x] == pr) { hl.without[x] = obj.col[x] & 0x7FFF; hl.kind[x] = kind; } }
            else if (id) { const u16 *px = bgs[id].px; for (int x = 0; x < SCREEN_W; x++) if (px[x] & 0x8000) { hl.without[x] = px[x] & 0x7FFF; hl.kind[x] = kind; } }
        }
    } else if (noted) {
        /* for the high resolution picture: the pixel without the 3D layer, and what a 3D pixel there does */
        for (int x = 0; x < SCREEN_W; x++) {
            u8 m = wmask[x];
            int id1 = 5, id2 = 5, found = 0, front = -1;    /* the first two layers but the 3D one; how many are before it */
            u16 c1 = backdrop, c2 = backdrop;
            for (int k = 0; k < nseq && found < 2; k++) {
                int id = seq_id[k];
                u16 col;
                if (id == 0) { if (m & 1) front = found; continue; }
                if (id == 4) { if (!((m & 0x10) && (obj.col[x] & 0x8000) && obj.prio[x] == seq_pr[k])) continue; col = obj.col[x]; }
                else { if (!((m >> id) & 1) || !(bgs[id].px[x] & 0x8000)) continue; col = bgs[id].px[x]; }
                if (!found++) { id1 = id; c1 = col; } else { id2 = id; c2 = col; }
            }
            u16 c = c1 & 0x7FFF, o = 0;
            u8 kind = HK_FINAL, ea = 0, eb = 0;
            int first = (bldcnt >> id1) & 1, behind = (bldcnt >> (8 + id2)) & 1, fx = m & 0x20;
            int semi = fx && id1 == 4 && obj.semi[x];
            if (semi && behind) c = obj.semi[x] == 2 ? blend_alpha(c1, c2, obj.eva[x], 16u - obj.eva[x]) : blend_alpha(c1, c2, eva, evb);
            else if (fx && effect == 1 && first && behind) c = blend_alpha(c1, c2, eva, evb);
            else if (fx && effect >= 2 && first) c = brighten(c, ey, effect == 2);
            if (front == 0) {
                kind = HK_FRONT;
                const int lets = (bldcnt >> (8 + id1)) & 1; o = c1 & 0x7FFF;
                if (lets) kind = HK_ALPHA;
                if (fx && (bldcnt & 1)) {
                    if (effect >= 2) { kind = effect == 2 ? HK_UP : HK_DOWN; ea = (u8)ey; eb = (u8)lets; }
                }
            } else if (front == 1) {
                int second = (bldcnt >> 8) & 1;
                o = c1 & 0x7FFF;
                if (semi && second) { kind = HK_BEHIND; ea = obj.semi[x] == 2 ? obj.eva[x] : (u8)eva; eb = obj.semi[x] == 2 ? (u8)(16 - obj.eva[x]) : (u8)evb; }
                else if (fx && effect == 1 && first && second) { kind = HK_BEHIND; ea = (u8)eva; eb = (u8)evb; }
                else {
                    if (fx && effect >= 2 && first) o = brighten(o, ey, effect == 2);
                    if (o != c) kind = HK_OVER;
                }
            }
            hl.without[x] = c; hl.other[x] = o; hl.kind[x] = kind; hl.ea[x] = ea; hl.eb[x] = eb;
        }
    }
    if (simple) {
        /* nothing but the front-most opaque layer shows: paint the layers back to front, a plain pass each */
        for (int x = 0; x < SCREEN_W; x++) line_px[x] = backdrop & 0x7FFF;
        for (int k = nseq - 1; k >= 0; k--) {
            int id = seq_id[k];
            if (id == 4) {
                u8 pr = (u8)seq_pr[k];
                for (int x = 0; x < SCREEN_W; x++) if ((obj.col[x] & 0x8000) && obj.prio[x] == pr) line_px[x] = obj.col[x] & 0x7FFF;
            } else {
                const u16 *px = bgs[id].px;
                for (int x = 0; x < SCREEN_W; x++) if (px[x] & 0x8000) line_px[x] = px[x] & 0x7FFF;
            }
        }
        return;
    }
    /* the two front-most layers of each pixel, a bit each: 0-3 BG, 4 OBJ, 5 backdrop; passes that go in vectors */
    u16 c1[SCREEN_W], c2[SCREEN_W], i1[SCREEN_W], i2[SCREEN_W], on[SCREEN_W];
    for (int x = 0; x < SCREEN_W; x++) { c1[x] = c2[x] = backdrop; i1[x] = i2[x] = 32; }
    for (int k = nseq - 1; k >= 0; k--) {
        const int id = seq_id[k], pr = seq_pr[k];
        const u16 *px = id == 4 ? obj.col : bgs[id].px, bit = (u16)(1 << id);
        for (int x = 0; x < SCREEN_W; x++) on[x] = (u16)-((px[x] >> 15) & (wmask[x] >> id));
        if (id == 4) for (int x = 0; x < SCREEN_W; x++) on[x] = obj.prio[x] == pr ? on[x] : 0;
        for (int x = 0; x < SCREEN_W; x++) {
            const u16 m = on[x];
            c2[x] = (c1[x] & m) | (c2[x] & ~m); c1[x] = (px[x] & m) | (c1[x] & ~m);
            i2[x] = (i1[x] & m) | (i2[x] & ~m); i1[x] = (bit & m) | (i1[x] & ~m);
        }
    }
    /* on: 1 blended with the layer behind, by a and b; 2 brighter or darker; 0 as it is, as everywhere that a window has no effects */
    u16 a[SCREEN_W], b[SCREEN_W]; const u16 firsts = bldcnt & 63, seconds = bldcnt >> 8 & 63;
    for (int x = 0; x < SCREEN_W; x++) {
        const u16 fx = wmask[x] >> 5 & 1, first = fx & ((i1[x] & firsts) != 0), second = (i2[x] & seconds) != 0;
        on[x] = (u16)(effect == 1 ? first & second : effect ? first << 1 : 0); a[x] = (u16)eva; b[x] = (u16)evb;
    }
    if (is3d && (glass || effect == 1)) for (int x = 0; x < SCREEN_W; x++) {       /* see-through 3D: by its own alpha, never EVA/EVB (GBATEK's guess), and also where a window has no effects; 31 is opaque */
        const u16 d3 = i1[x] == 1, h = a3d[x] >> 1, thin = d3 && a3d[x] < 31 && (i2[x] & seconds);
        a[x] = thin ? h : a[x]; b[x] = thin ? 16 - h : b[x]; on[x] = thin ? 1 : d3 && effect == 1 ? 0 : on[x];
    }
    if (any_semi) for (int x = 0; x < SCREEN_W; x++) if (i1[x] == 16 && obj.semi[x] && (i2[x] & seconds) && (wmask[x] & 0x20)) {
        on[x] = 1; a[x] = obj.semi[x] == 2 ? obj.eva[x] : (u16)eva; b[x] = obj.semi[x] == 2 ? 16 - obj.eva[x] : (u16)evb;
    }
    if (effect == 1 || any_semi || glass) for (int x = 0; x < SCREEN_W; x++) {
        const u16 p = c1[x], q = c2[x], u = a[x], v = b[x];
        u16 r = (u16)((p & 31) * u + (q & 31) * v) >> 4, g = (u16)((p >> 5 & 31) * u + (q >> 5 & 31) * v) >> 4, bl = (u16)((p >> 10 & 31) * u + (q >> 10 & 31) * v) >> 4;
        r = r > 31 ? 31 : r; g = g > 31 ? 31 : g; bl = bl > 31 ? 31 : bl;
        c1[x] = on[x] == 1 ? r | g << 5 | bl << 10 : p;
    }
    if (effect >= 2) for (int x = 0; x < SCREEN_W; x++) { const u16 c = brighten(c1[x], ey, effect == 2); c1[x] = on[x] == 2 ? c : c1[x]; }
    for (int x = 0; x < SCREEN_W; x++) line_px[x] = c1[x] & 0x7FFF;
}

/* a HUD's pieces are looked for once, where the game has them: they stay there */
static int hud_moves(const Moves *m) {
    if (!hud.any) return 0;
    u32 go = 0; for (int i = 0; i < 4 && hud.sprites; i++) go |= hud.pick[i] & m->sprite[i];
    for (int i = 0; i < hud.n; i++) go |= m->layer >> hud.land[i].bg & 1;
    return go != 0;
}
static void shown(const u16 *px, u32 mode, u32 f, u32 *out) {
    if (mode == 1 || mode == 2) for (int x = 0; x < SCREEN_W; x++) out[x] = bgr555(brighten(px[x], f, mode == 1));
    else for (int x = 0; x < SCREEN_W; x++) out[x] = bgr555(px[x]);
}
/* The lines that a sprite on its way is in, or would be in without that: a bit each. */
static void on_way(const Moves *m, const u8 *oam, u32 rows[6]) {
    memset(rows, 0, 6 * sizeof *rows);
    for (int i = 0; i < 128; i++) if (m->sprite[i >> 5] >> (i & 31) & 1) {
        const u16 a0 = rd16v(oam + i * 8);
        const int h = obj_h[a0 >> 14][rd16v(oam + i * 8 + 2) >> 14] << ((a0 & 0x300) == 0x300);
        for (int k = 0; k < h; k++) for (int w = 0; w < 2; w++) { const int y = ((w ? m->oam[i * 8] : a0) + k) & 255; if (y < SCREEN_H) rows[y >> 5] |= 1u << (y & 31); }
    }
}
/* The line between two of the game's steps, for the display only. */
static void between(Nds *s, int engine, int line, const u8 *io, const HdLine *is, const u32 *own) {
    const Moves *m = hires_part(s->hi, engine, line);
    if (!m) return;
    if (!line && hud.engine == engine && is->screen == hires_hud_screen(s->hi) && hud_moves(m)) { hires_no_part(s->hi, engine); return; }
    static u32 rows[2][6];
    if (!line) on_way(m, s->oam + engine * 0x400, rows[engine]);
    u8 mine[0x70]; u16 px[SCREEN_W]; HdRec *rec;
    memcpy(mine, io, sizeof mine); moves_mix(m, line, mine);
    if (!(rows[engine][line >> 5] >> (line & 31) & 1) && !memcmp(mine, io, sizeof mine)) { hires_part_same(s->hi, engine, line, own); return; }     /* nothing moves in it */
    HdLine *H = hires_hd_line(s->hi, engine, line, &rec);
    *H = *is; H->unnoted = 0;
    HdSide *D = hires_side(s->hi, engine, line); if (D) D->on = 2;
    part = m; compose_line(s, engine, line, mine, px); part = 0;
    if (H->unnoted) shown(px, H->mb, H->mf, hires_part_px(s->hi, engine, line));
    hires_parted(s->hi);
}

void gpu2d_render_line(Nds *s, int engine, int line, u32 *out) {
    for (int e = 0; e < 2; e++) for (int o = 0; o < 2; o++) vtab[e][o] = vram_engine_table(e, o, &vmask[e][o]);
    ref_sync(s, engine, line);
    const u8 *io = s->io[0] + (engine ? 0x1000 : 0);
    u32 dispcnt; memcpy(&dispcnt, io, 4);
    int on = (s->powcnt1 & 1) && (s->powcnt1 & (engine ? 0x200 : 0x2));
    HdRec *rec;
    HdLine *H = s->hi ? hires_hd_line(s->hi, engine, line, &rec) : 0;
    if (s->hi) hires_moves(s->hi, engine, line, io, s->oam + engine * 0x400, out >= s->fb[1], !on || (dispcnt >> 16 & (engine ? 1 : 3)) != 1 || (!engine && capture_covers(s, line)));
    if (H) { memset(H, 0, sizeof *H); H->screen = (u8)(out >= s->fb[1]); HdSide *D = hires_side(s->hi, engine, line); if (D) D->on = 2; }
    if (!on) { if (H) { H->mb = 2; H->mf = 16; memset(rec, 0, SCREEN_W * sizeof *rec); } for (int x = 0; x < SCREEN_W; x++) out[x] = 0xFF000000u; return; }
    int dmode = (dispcnt >> 16) & (engine ? 1 : 3);
    int cap = engine == 0 && capture_covers(s, line);
    u16 gfx[SCREEN_W], fifo[SCREEN_W], line_px[SCREEN_W];
    /* a capture takes the composed output whatever the display shows */
    if (dmode == 1 || (cap && capture_wants_graphics(s))) compose_line(s, engine, line, io, gfx);
    if (engine == 0 && (dmode == 3 || (cap && capture_wants_fifo(s)))) capture_fifo_take(s, fifo);
    if (dmode == 0) {
        for (int x = 0; x < SCREEN_W; x++) line_px[x] = 0x7FFF;
    } else if (dmode == 2) {
        int bank = (dispcnt >> 18) & 3;
        const u8 *v = s->vram + bank * 0x20000 + (u32)line * SCREEN_W * 2;
        for (int x = 0; x < SCREEN_W; x++) line_px[x] = rd16v(v + x * 2);
    } else if (dmode == 3) {
        memcpy(line_px, fifo, sizeof line_px);
    } else {
        memcpy(line_px, gfx, sizeof line_px);
    }
    if (cap) capture_line(s, line, gfx, fifo, dmode == 2);     /* after the display has read its VRAM line */
    u16 mb = rd16v(io + 0x6C);
    int mmode = mb >> 14; u32 mf = mb & 31; if (mf > 16) mf = 16;
    if (H) {
        H->mb = (u8)mmode; H->mf = (u8)mf;
        if (dmode != 1) {               /* a plain picture, not the layers */
            H->is3d = 0; H->effect = 0; H->taken = 0; H->unnoted = (u8)hires_hd_plain(s->hi, H->screen);
            if (!H->unnoted) for (int x = 0; x < SCREEN_W; x++) rec[x] = (HdRec){line_px[x] & 0x7FFF, 0, 5, 5, 3, 0};
        }
    } else if (engine == 0 && s->hi && dmode == 1 && (dispcnt & 0x108) == 0x108)
        hires_line_done(s->hi, line, (s->powcnt1 >> 15) & 1 ? 0 : 1, rd16v(io + 0x10) & 0x1FF, (u32)mmode, mf);
    shown(line_px, (u32)mmode, mf, out);
    if (H && dmode == 1) between(s, engine, line, io, H, out);
}
