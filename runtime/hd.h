/* The remastered picture: what it is made from and how it is to look.
 *
 * hires.c decides which moment is drawn and keeps the notes; hd_mesh.c rebuilds the scene from them, hd_scene.c follows its camera and
 * decides about a sun, hd_tex.c finds the textures, and hd_gl.c draws it all on the graphics chip. */
#ifndef HD_H
#define HD_H
#include "dsr.h"

/* what a DS pixel shows besides the 3D layer */
typedef struct {
    u16 c1, c2;                 /* the front-most 2D layer and the one behind it, 15-bit */
    u8 id1, id2;                /* 0-3 a background, 4 a sprite, 5 the backdrop */
    u8 pos3d;                   /* how many of the two are in front of the 3D layer; 3: no 3D here */
    u8 fl;
} HdRec;
/* HdRec.fl; bits 4-7 are a bitmap sprite's own alpha, less one */
enum { HD_FX = 1, HD_SOLID3D = 2, HD_SEMI = 4, HD_OBJALPHA = 8 };

typedef struct {
    u16 bldcnt, hofs;           /* BLDCNT; BG0HOFS, which moves the 3D layer */
    u8 is3d, effect, eva, evb, ey, mb, mf;      /* mb, mf: master brightness, mode and factor */
    u8 screen;                  /* 0 top, 1 bottom */
    u8 blind;                   /* the DS's own 3D layer was not drawn: HD_SOLID3D is a guess */
    u8 unnoted;                 /* nothing wants this line's pixels: its HdRecs are not filled in */
} HdLine;

enum { HD_TEX_ORIGINAL, HD_TEX_SMOOTH, HD_TEX_PAINTED };
typedef struct {
    int scale;                  /* 1 to 4: 0.7, 1, 1.5 or 2 times the screen's own resolution */
    int percent;                /* or this much of it, when not 0: a step below what `scale` asks for */
    int textures;               /* HD_TEX_* */
    int smooth2d;               /* round off the steps in sprites, backgrounds and text */
    int shading;                /* contact shading and a light edge */
    int shadows;                /* cast by a sun */
    int round;                  /* curved models */
    int wide;                   /* the picture fills a screen wider than the DS's: with 3D, or where there is none a soft copy of itself */
    /* what a game's profile sets (hd_profile) */
    float sun[3];               /* towards the sun, as the camera sees it: right, up, towards the viewer */
    float crease;               /* the cosine of the sharpest bend that is still smoothed */
    float strength;             /* of the shadows, 0..1 */
    int blobs;                  /* the game's own shadows are white textures in a dark colour: left out under a sun */
    float roll[3];              /* the ground is wrapped round a cylinder: roughly its axis (height, towards the viewer) and its radius as the camera sees them; radius 0: it is flat */
    float tile[2];              /* the size of the ground's blocks, across and along: where one is tells how far the camera has moved */
    int indoors;                /* a black background means indoors: no sun there */
} HdSettings;

/* Settings with a game's own (by the first three letters of its code) filled in: the rest is as it was. */
void hd_profile(const char *code, HdSettings *set);
/* Where textures are kept as PNG, and the player's own are looked for; before the first picture. */
void hd_set_dir(const char *dir);
u32 hd_textures(void);                  /* how many were remastered so far */
void hd_stop(void);                     /* waits until those still being written are on disk */
#endif
