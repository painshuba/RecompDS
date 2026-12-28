/* Which pieces of a wide screen's 2D picture are a HUD's (hd_hud.c): counters, timers and maps near the DS's left and right edge go out to the display's own. */
#ifndef HD_HUD_H
#define HD_HUD_H
#include "hd.h"

#define HUD_PIECES 192
/* a sprite, or an island in a 2D layer */
typedef struct {
    s16 x, y, w, h;
    u32 kind;                   /* what it looks like, wherever it is: tile and palette; for an island its place in the map */
    s8 to;                      /* the answer: -1 it goes to the left edge, 1 to the right one, 0 it stays */
    s16 group;                  /* and the first piece of the group it is in */
} HudPiece;
typedef struct {
    u32 frame;
    int dark;                   /* nothing can be seen now: what is decided anew is no jump */
    int world;                  /* a place with a view, or a level larger than the screen, lies behind: what stands before it is no part of it */
    int moves;                  /* the layers behind moved since the last frame */
    int closed;                 /* 1: a frame, a helmet or a menu lies before it all: nothing new goes. 2: only a bar from edge to edge, as for text: plates still go */
} HudScene;
void hud_decide(HudPiece *p, int n, const HudScene *c);
void hud_forget(void);
/* A touch on a screen whose pieces are shown `out` columns further out: what is to be hit is what is seen. x may lie beside the DS's screen. */
typedef struct { int down, how; } HudTouch;
void hud_touch(HudTouch *t, const HudGo *g, int n, int out, int down, int *x, int *y);
extern const HudPiece *hud_last; extern int hud_count; extern HudScene hud_scene;       /* for the tools: what was decided last */
#endif
