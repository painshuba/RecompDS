/* RecompDS: a second, better picture beside the DS's own.
 *
 * The machine draws its 256x192 screens as ever, and nothing here feeds back into it. While this is on,
 * the geometry engine also notes each polygon as the game sent it (clip space, before it is clipped and
 * rounded to whole pixels), and the 2D engine notes what lies before and behind the 3D layer at each
 * pixel. From that another thread draws the 3D layer again at 1 to 8 times the size and puts the 2D
 * layers around it, and can also draw moments between two of the game's frames (hires_draw).
 *
 * There are two ways to draw: as the DS does, only finer (here and in hires_gl.c), and remastered, with a sun, rounder models and a wider
 * view (hd.h). Both draw the same moments and pass through the same effects on their way to the display. */
#ifndef HIRES_H
#define HIRES_H
#include "dsr.h"
#include "hd.h"
#include "moves.h"

struct Nds;
typedef struct Hires Hires;

#define HIRES_MAX 8

typedef struct { const u32 *px; int scale, gpu; u32 made; } HiresImage;  /* made: another number for each new picture of this screen, 0: not known; 0xAARRGGBB, 256 * scale by 192 * scale; gpu: px is NULL and hires_paint finishes it; 2: a remastered one */

typedef struct {
    int scale;          /* the 3D layer: 1 to HIRES_MAX */
    int smooth;         /* draw moments between the game's 3D frames; the picture is then later by one 3D frame */
    int soften;         /* round off the 2D layers' stairs (Scale2x, twice) */
    int gpu;            /* have the graphics chip draw, where it can */
    int textures;       /* 1, 2: smoothed (TX_* in hires_gl.h), by the graphics chip only */
    int remaster;           /* where the graphics chip can: with these settings, for screens of these sizes (0: not shown) */
    HdSettings hd;
    int view[2][2];
} HiresOptions;

/* Both NULL when there is no memory. The machine's thread: */
Hires *hires_create(int threads);
void hires_attach(struct Nds *s, Hires *h);     /* from the next frame on; NULL stops it */
/* Whether the frame to come can go without the DS's own 3D layer; and whether the last one did, so that nds->fb has none. */
int hires_no_need(Hires *h);
int hires_unseen(Hires *h);                 /* the same for a line of 2D, which is then left out: hires_bare */
int hires_bare(Hires *h);
void hires_all(Hires *h);                   /* ... the next frame is to have all of it */
void hires_remaster(struct Nds *s, int on);     /* between frames: take the notes a remastered picture needs, from the next frame on */
void hires_time(Hires *h, s64 frame_end_ns);    /* before the lines of a picture: when it is due */

/* One other thread. Draws the picture for the moment `now` (without smooth: the latest frame) for the top and
 * bottom screen; the pixels stay valid until the next call. 0 when it would be the last one again. */
int hires_draw(Hires *h, s64 now_ns, const HiresOptions *o, HiresImage out[2]);
/* The same thread, after hires_draw: the 3D layer of the frame the machine is making now is known already, so it is drawn
 * while there is time, and that frame's hires_draw finds it done. 1 when it drew something. Nothing to do with smooth. */
int hires_ahead(Hires *h, const HiresOptions *o);
/* The same thread, any time before the first remastered picture: makes the chip ready for them, which takes longer than a frame. */
void hires_warm(Hires *h);
/* Finishing a picture on the graphics chip. */
typedef struct {
    int screen;
    const u32 *px; int scale;           /* the picture when it is not one of the chip's own (gpu set): 0xAARRGGBB, 256 * scale by 192 * scale */
    int remastered;                     /* the last remastered one of this screen instead */
    int fit;                            /* w by h is more than the picture: it goes in the middle, black around it */
    u32 tex; int tw, th;                /* hires_paint's own */
    int size, filter, colours;          /* pixels a DS pixel (a multiple of the scale) and host.c's filter: without an effect */
    int effect; float strength, time;   /* EF_* in hires_gl.h; 0 to 1; seconds, for a player's own */
    int w, h;                           /* with an effect or fit: the target's size, best the display's own */
    void *hardware; int *fence;         /* an AHardwareBuffer, and a fence to wait for (-1: none); or, when NULL: */
    u32 *out; int stride;
} HiresPaint;
int hires_paint(Hires *h, const HiresPaint *p);     /* 0 when it failed, or there is no chip for it */
/* The source of the player's own effect; NULL for none. What is wrong with it goes to `why` when it is first used. */
void hires_own_effect(Hires *h, const char *source);
int hires_effect(Hires *h, int effect);             /* can it be used? Made ready on the first call */
const char *hires_effect_error(Hires *h);           /* "" when all is well */
void hires_rest(Hires *h);           /* nothing was painted for a while: keep no hardware buffers */
int hires_straight(Hires *h);        /* `hardware` works */
/* -1: the graphics chip was asked for and can't; 0: not used; 1: used. ms: its time for a picture, 0 when not known. The drawing thread only. */
int hires_gpu(Hires *h, double *ms, const char **name);
s64 hires_began(Hires *h);               /* the drawing thread: when the chip got the first of a remastered picture's work, since the last call; 0: none */
float hires_across(Hires *h, int screen);  /* how much wider than high a DS pixel is on the display, in widescreen. Any thread */
int hires_remastered(Hires *h);          /* -1: not on this device; 0: not tried yet; 1: it works. Any thread */
/* For the display: 3D frames a second the game makes (0: no 3D), and what share of its polygons were followed. */
void hires_info(Hires *h, int *fps3d, int *matched_pct);

/* ---- the machine's side ---- */
typedef struct { s32 x, y, z, w, s, t; u8 r, g, b; } HiVertex;
void hires_polygon(Hires *h, const HiVertex *v, int n, u32 id, u32 attr, u32 tex, u32 pltt, u32 viewport, int shown, const s32 *proj, const s32 *pos);     /* shown: 2: it faces away; its matrices */
void hires_swap(struct Nds *s, u32 swap_bits);  /* the list goes to the renderer */
void hires_shown(struct Nds *s);                /* line 191: the picture is complete */
void hires_frame(struct Nds *s, int drawn);     /* line 262: the next one's 3D state is known */
/* What the 2D engine found for a line with the 3D layer: per pixel */
enum { HK_FINAL, HK_FRONT, HK_ALPHA, HK_UP, HK_DOWN, HK_BEHIND, HK_OVER };
typedef struct {
    u16 *without;       /* the colour with no 3D pixel there */
    u16 *other;         /* the layer see-through 3D blends with (HK_ALPHA; HK_UP and HK_DOWN: when eb is set), or (HK_OVER) the colour with a 3D pixel behind */
    u8 *kind, *ea, *eb;
} HiLine;
HdLine *hires_hd_line(Hires *h, int engine, int line, HdRec **rec);      /* for the remastered picture; NULL: not wanted */
void hires_taken(Hires *h, int line, const u16 *px);         /* what the game takes a copy of on that line, for the remastered picture to know it by */
HdSide *hires_side(Hires *h, int engine, int line);        /* where what is beside the screen goes; NULL: not wanted */
/* What moves in the 2D layers, for moments between the game's own steps (moves.h). not: the display does not show this engine's layers. */
void hires_moves(Hires *h, int engine, int line, const u8 *io, const u8 *oam, int screen, int not);
const Moves *hires_part(Hires *h, int engine, int line);       /* the line is wanted once more, on its way: until hires_parted, hires_hd_line, hires_side and hires_hud give where that goes */
void hires_no_part(Hires *h, int engine);                       /* ... it cannot be had in this frame */
u32 *hires_part_px(Hires *h, int engine, int line);             /* for a screen that is shown as the DS has it */
void hires_part_same(Hires *h, int engine, int line, const u32 *px);       /* or: nothing moves in this line, whose own colours are px */
void hires_parted(Hires *h);
HdHud *hires_hud(Hires *h, int engine, int line, int *world);      /* where the HUD's pieces of that line go; NULL: they stay. world (or NULL): the 3D of this frame is a place, seen with a view */
int hires_range(Hires *h);                /* Load range as it is now: -1 to 2 (HdSettings.range), less while a game would get slower by it */
int hires_reach(Hires *h);                /* half the width of the view that is shown, in DS pixels: 128, or more in widescreen */
int hires_hud_screen(Hires *h);          /* whose HUD goes out to the display's edges */
void hires_touch(Hires *h, int down, int *x, int *y);     /* a touch of the lower screen, in DS pixels, x also beside it: so that what is seen there is hit. One thread */
int hires_sides(int screen, char *out, size_t size);      /* in widescreen: is what is beside that screen plain, and why. Any thread, for display */
int hires_hd_plain(Hires *h, int screen);       /* only what has 3D is remastered there */
int hires_line(Hires *h, int line, HiLine *l);  /* 0: not wanted */
void hires_line_done(Hires *h, int line, int screen, u32 hofs, u32 master_mode, u32 master_factor);
#endif
