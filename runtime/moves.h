/* 2D that moves, for the pictures between a game's own (the smooth setting).
 *
 * A game that makes 20 or 30 pictures a second scrolls its layers and moves its windows and sprites in steps, and shows each step for two or
 * three frames of the DS. The last of those frames are drawn a second time for the display, from the same maps and tiles, with the registers and
 * the sprites a part of the way from the step before: what a DS game that moves in every frame would show. Which steps are moves is decided here,
 * from the registers alone and for all lines of a frame together; anything that is not surely one makes no picture. */
#ifndef MOVES_H
#define MOVES_H
#include "dsr.h"

#define MOVE_FAR 24             /* a layer or a window goes less far than this in a frame of the DS; a sprite on its own, in a whole step */
typedef struct { u32 cnt; u8 r[0x50]; } MvLine;         /* what an engine drew a line with: DISPCNT, and its registers 08h to 57h */
typedef struct {
    u32 frame;                  /* the first that showed it; 0: there is none */
    int screen;
    MvLine line[192];
    u8 oam[0x400];
    s16 step[128][2]; u8 knows[128];    /* how far each sprite had come from the step before, and whether it was there */
} MvStep;
typedef struct {
    MvStep st[4]; int at;       /* the step being noted; the three before it are at + 1, + 2, + 3 */
    u32 frame; int fine;        /* the frame being noted; it can be used so far */
    /* the move there is now, from the step before the last one to the last one */
    int frames;                 /* how many of the DS's it lasts: 2 to 4; 0: none */
    u8 layer;                   /* bit by background: it moves; bits 4, 5: windows 0 and 1 */
    s16 edge[2][2];             /* how far each window's upper and lower edge goes; one that goes along with a layer may be cut short by the screen's */
    u8 gone;                    /* 1 + the window that is no longer there after this step: it has opened as far as the screen goes */
    u32 sprite[4];              /* a bit each: these move */
    int part;                   /* the frame being noted is this one of them: 1 to frames - 1, or 0 */
    u8 oam[0x400];              /* with the sprites on their way */
} Moves;

/* An engine's line is about to be drawn, in frame `frame`; the lines come in order. not: the display does not show the layers. io: its registers. */
void moves_line(Moves *m, u32 frame, int y, const u8 *io, const u8 *oam, int screen, int not);
/* The registers of that line with what moves on its way: io is a copy of them. Only while m->part. */
void moves_mix(const Moves *m, int y, u8 *io);
/* After the last line. 1: a new step has come, and m->frames says whether it is a move. */
int moves_end(Moves *m);
#endif
