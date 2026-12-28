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
    u8 taken;                   /* the game takes a copy of its picture for itself on this line (a capture): 1 with its 2D layers, 2 the 3D alone */
    u8 unnoted;                 /* nothing wants this line's pixels: its HdRecs are not filled in */
} HdLine;

/* What the 2D layers have beside the screen: as many columns more on each side, as the DS would show them if it were wider. */
#define SIDE 48
#define SIDE_HID 2              /* a window that leaves out no more columns than this at an edge of the screen is meant to reach it: a DS's frame covers them */
#define SIDE_IN 16              /* and as many inside it, next to the edge, to see whether it goes on */
typedef struct {
    u8 on, is3d, nseq;          /* on: 1 there are layers here, 2 a plain picture, 0 it was not noted */
    u8 won, wi[2], wm[2];       /* windows 0 and 1: bit k: on this line; which layers show inside each, and beside them at the left and the right edge */
    s16 wx[2][2];               /* and from where to where each reaches, as the game says it */
    u8 id[8], pr[8];            /* the layers, front to back */
    u8 kind[4];                 /* of a background: 0 not shown, 1 text, 2 affine or a bitmap */
    u8 round[4];                /* its map is as wide as the screen: what is beside it is its other edge again */
    s8 sway[4];                 /* a frame before the 3D whose map is as wide as the screen has swayed so far to the left (or, below nothing, to the right): as many columns of it came round, and belong here */
    u8 again[4];                /* bit k: this line repeats every 8 << k pixels; bit 7: it has one colour only */
    u16 cnt[4]; s16 at[4], down[4];     /* BGxCNT, and how far it is scrolled */
    u8 grain[2];                /* how many pixels across and down show one, in layers that dissolve (a mosaic, BGxCNT bit 6) */
    s32 lies[2][6];             /* how layers 2 and 3 lie when they are of kind 2: BGxPA to PD, X and Y */
    u8 alone[4];                /* line 0 only. Bit k: a game that writes its place into the map as it goes leaves out what lies beyond side k of the screen: old things are there */
    u16 backdrop;
    u16 bg[4][2][SIDE], in[4][2][SIDE_IN];      /* left, right, each from left to right; colour | 0x8000 */
    u16 obj[2][SIDE]; u8 oprio[2][SIDE], osemi[2][SIDE], oeva[2][SIDE];
} HdSide;

/* The pieces of the upper screen's picture, or of the lower one's where only that one's display is wider, that belong at the edges of a wider display (hd_hud.c): left out of its HdRecs, and kept here by where the DS has them. */
#define HUD_WIDE 128            /* no piece that goes lies further inside than the middle */
typedef struct { s16 x, y, w, h; s8 to; } HudGo;        /* one of them as the DS has it; to: -1 it is shown further left, 1 further right */
#define HUD_GOES 48
typedef struct {
    int goes; HudGo go[HUD_GOES];
    u8 on[192];                 /* 0: none on this line; else 1 + the engine */
    u8 over[192];               /* bit by background: it lies before them, and covers them where they are shown as well */
    HdRec px[192][2][HUD_WIDE]; /* the outermost columns at the left and at the right, from left to right. pos3d: how many layers of it are there: 0, 1 or 2; fl without HD_SOLID3D */
} HdHud;

enum { HD_TEX_ORIGINAL, HD_TEX_SMOOTH, HD_TEX_PAINTED };
typedef struct {
    int scale;                  /* 1 to 4: 0.7, 1, 1.5 or 2 times the screen's own resolution */
    int percent;                /* or this much of it, when not 0: a step below what `scale` asks for */
    int textures;               /* HD_TEX_* */
    int smooth2d;               /* round off the steps in sprites, backgrounds and text */
    int shading;                /* contact shading and a light edge */
    int shadows;                /* cast by a sun */
    int round;                  /* curved models */
    int range;                  /* Load range: how much of the world a game is asked for: -1 what a DS's is, 0 what the picture shows and a little more, 1 far beyond that, 2 as far as goes */
    int wide;                   /* the picture fills a screen wider than the DS's: with 3D, or where there is none a soft copy of itself */
    int hud;                    /* there, counters and the like go from the DS's edges to the display's (the upper screen) */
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
