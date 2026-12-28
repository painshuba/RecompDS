/* Shared by hires.c and the hd_*.c files. */
#ifndef HD_INT_H
#define HD_INT_H
#include <stdlib.h>
#include "nds.h"
#include "hd.h"

/* A texture of the game and its remastered versions, R G B A bytes. The machine's thread makes the entry and `raw`;
 * the drawing thread makes and uses the rest. */
#define HD_LEVELS 5
typedef struct HdTex {
    u64 key;                    /* what it looks like: the same in every run, so it names the PNG */
    u32 w, h, wrap;             /* wrap: bit 0 its left edge continues its right one, bit 1 its top its bottom */
    int holes;                  /* some of it is clear */
    int white;                  /* every colour in it is white: only its alpha matters */
    int cutout;                 /* texels are there or not, nothing between */
    u32 *raw;
    u32 last;                   /* the frame it was last used in */
    volatile u32 keep;          /* the last frame in which a shadow of something not sent needed it; the drawing thread's */
    u32 bytes;
    struct HdTex *next;
    int built, saved;           /* built: 1 + the filter it was made with */
    u32 gl;                     /* its name there, 0 when not made; gl_built: 1 + the filter it was made with */
    int gl_built, gl_bytes, gl_wrap;
    u32 counted;                /* hdgl_textures: in which round */
    int kshift;                 /* level 0 is 1 << kshift times the original's size */
    int rows;                   /* each line of it has one colour only: 1 yes, 2 no, 0 nobody has looked */
    u32 *lv[HD_LEVELS];         /* each half the one before, down to half the original's size; 0 beyond */
} HdTex;

/* the 3D scene as the game sent it (graphics chip only) */
#define GEO_POLYS 6144
#define GEO_VERTS (GEO_POLYS * 4)
#define GEO_PROJ 32
#define GEO_MTX 2048
typedef struct { s32 x, y, z, w, s, t; u8 r, g, b, pad; } GeoVtx;       /* clip space, before anything is cut off */
typedef struct { u32 attr, tex, pltt, viewport; u16 first, mtx; u8 n, proj, hidden, wide; } GeoPoly;       /* wide: scene_sheets took it to the edges of the display; 2: a plain piece beside a picture */
typedef struct {
    u32 npoly, nvtx, nproj, nmtx, swap;
    GeoPoly poly[GEO_POLYS];
    GeoVtx vtx[GEO_VERTS];
    s32 proj[GEO_PROJ][16];
    s32 mtx[GEO_MTX][16];       /* what placed each polygon: the position matrix at its last vertex; the last entry when there are too many */
    HdTex *tex[GEO_POLYS];
} Geo;

/* a moment to draw, put together by hires.c: nothing in it belongs to hd_gl.c */
typedef struct {
    u32 frame;
    Geo *geo;
    u32 list;                   /* its number, or 0 when it is a moment between two lists */
    float step;                 /* how long since the last scene, in frames of the DS */
    const u8 *regs;
    u16 disp3dcnt;
    const u8 *rear;             /* the rear plane bitmap: 65536 colours, then as many depths, 16 bits each */
    int has3d;
    const HdRec (*rec[2])[SCREEN_W];            /* by engine, then by line */
    const HdLine *line[2];
    const HdSide *beside[2];
    const HdHud *hud;           /* or NULL */
    int turns;                  /* the 3D is on one screen and the other in turn, frame by frame, and the other shows a small copy of its last one */
    u32 mid;                    /* 0, or which 2D between two steps of the game this is, for the same frame */
    const u16 (*taken)[SCREEN_W];               /* the DS's picture as the game took a copy of it, on lines with HdLine.taken */
    int split;                  /* a page slides from one screen to the other, and 3D the other way: this screen has a part of each */
    int roomy; u32 filled;      /* 2: the game fills its levels' maps for as wide a picture as this (aot/widen.c); and the frame it last did so with a whole one */
} HdSnap;

/* hd_tex.c */
HdTex *hd_tex_find(u32 tex, u32 pltt, u32 frame);       /* machine's thread, for a polygon of `frame` */
void hd_tex_trim(u32 oldest);                           /* machine's thread: forgets textures not used since long; none used in `oldest` or later */
void hd_tex_custom(HdTex *const *list, u32 count, int filter);           /* drawing thread: loads the player's own; the graphics chip makes the others, and all are kept as PNG */
void hd_tex_bleed(u32 *px, u32 w, u32 h);
int hd_tex_grow(const HdTex *t, int filter);                             /* 0..2: how many times it is doubled */
void hd_tex_dir(const char *dir);
void hd_tex_shutdown(void);
extern u32 hd_tex_made;

/* hd_mesh.c: the scene as triangles in view space, sorted into runs that are drawn alike */
#define NO_LIMIT 255
typedef struct { float p[3], uv[2]; s16 n[4]; u8 c[4], lim[4]; } MeshVtx;
/* lim: the part of the texture used, left, right, top, bottom, in steps of 8 texels, NO_LIMIT where it may go on */
typedef struct { u32 attr, viewport; HdTex *tex; u8 proj, hidden, late, flat, wrap, seam, floor, dark, young; u32 first, count; } MeshRun;
/* young: 0, or 1 to 24 for how far the shadow of something that has just come has come in. flat: bit 0: drawn without a view: no light on it; bit 1: lines. wrap: TEXIMAGE_PARAM bits 16-19. hidden: faces away, and only casts a shadow; these
 * come after all that is solid.
 * seam: 1 strips along the joints of the ground, the vertex colours' 4th byte their strength; 2 the ground they go on. dark: every colour in it nearly black. floor: 1 ground that things lie on: drawn as if a little further off, and
 * without a shadow of its own; 2 someone who moves about; 3 a painted sky, which casts no shadow */
/* a run is `count` of idx from `first` on, three to a triangle */
typedef struct { float p[3], uv[2]; } KeepVtx;
typedef struct { HdTex *tex; u32 first, count, wrap; } KeepRun;           /* three of them to a triangle, from first on */
typedef struct { MeshVtx *v; const float (*f)[3]; u32 nv; const u32 *idx; u32 ni; MeshRun *run; u32 nrun; float proj[GEO_PROJ][16]; int main_proj; float light; float roll[3], at[2];
    float sun[3], up[3], home[3], fade, closed, body, sky, walls, wide_, high_;
    const KeepVtx *kv; const KeepRun *kr; u32 nkv, nkr, frame, nyoung; } Mesh;       /* kv, kr: what casts a shadow though it was not sent, as f; the line before from hd_scene.c, all in front of the camera: towards the sun, up, a fixed place of the world,
                                                                 * how much of the sun there is to be (0: none), how much of the ground it would not reach,
                                                                 * how large a body is at most that does not shade itself, and how near the sky comes (0: none) */
/* f: the places as if the ground were flat, or 0 when it is
 * roll: as in HdSettings when this scene is wrapped like that, or 0; at: where one of its blocks is, unrolled */
void mesh_unroll(const float *roll, const float *p, float *flat);         /* a place, as if the ground were flat */
void scene_sheets(Geo *g, float ext);                   /* hd_scene.c: a tint or a blind over the whole screen covers the whole display. ext: half its width in DS pixels */
void scene_covers(const Geo *g, float ext, u8 on[2][SCREEN_H]);       /* which lines have a sheet of 3D as far as the display's edges */
int scene_camera(const s32 *raw, float *P, float *view);                /* hd_scene.c: a projection taken apart; 1 if it has no eye */
void scene_read(const Geo *g, const float (*pos)[3], const float *views, u8 *use, const HdSettings *set, Mesh *m);
const u8 *keep_read(const Geo *g, const float (*at)[3], const u8 *how, const u32 *id, const float *age, const float *size, const float *cam, const float *back, int fresh, float step, int which, Mesh *m);     /* hd_keep.c */
extern float keep_drift[3];
void keep_forget(int which);
const u8 *scene_young(void);
void scene_forget(void);
void scene_step(float frames);                           /* how much time the next picture is after the last one */
void scene_view(int which);                              /* the view of the next picture, 0 or 1, each followed by itself */
void mesh_build(const Geo *g, u32 disp3dcnt, const HdSettings *set, Mesh *m);

/* hd_side.c: what a screen shows beside the DS's own columns. three: whether its 3D goes on there, bit 0 as it has been, bit 1 in this picture. Fills the notes for them (left, right), and
 * gives how far they are plain, for want of anything to show there: 0 not at all, 1 up to the DS's screen. */
extern u8 side_home[2];                 /* by screen: its sides are plain, and the HUD stays where the DS has it */
extern u8 side_sheet[2][2][SCREEN_H];       /* by screen, side and line: where a picture made of polygons, without a view, reaches the screen's edge */
extern int side_ends[2][2];                      /* by screen and side: after how many columns beside it a flat place put together from polygons ends */
/* A copy that a game took of its picture and shows as a bitmap has nothing beside it; the wide picture it was taken of had. side_copy: which layer of the engine shows the copy that side_took was
 * told of last, or 0. What is drawn there comes from the picture that was kept (hd_gl.c), beside the screen too */
void side_took(const HdSnap *n);
int side_copy(const HdSnap *n, int engine);
extern float hd_side_to[2]; extern u8 hd_side_why[2], hd_three_why[2]; extern u32 hd_cuts[2];       /* for tools */
int side_layer(int engine, int bg, char *out, size_t size);
float side_read(const HdSnap *n, int engine, int screen, int three, HdRec out[SCREEN_H][2 * SIDE]);

/* hd_gl.c: everything on the drawing thread, in a context of its own that shares its textures with hires_gl.c's. Each call that draws leaves
 * its own context current. */
int hdgl_open(void *display, void *config, void *share);        /* 0 when it works */
/* The 3D of a moment for a screen of w x h, unless it is there from the last time. ahead: its 2D is not known yet. 1 when it drew, -1 when it failed. */
int hdgl_layer(HdSnap *n, const HdSettings *set, int screen, int w, int h, int ahead);
/* A screen's picture, w x h at most, with that layer in it. */
typedef struct { u32 tex; int w, h; } HdPicture;                    /* its first row is the top one */
int hdgl_screen(const HdSnap *n, const HdSettings *set, int screen, int w, int h);      /* 0 when it failed */
void hdgl_textures(HdTex *const *list, u32 n, const HdSettings *set, int pictures);      /* makes those of a scene that is shown in so many pictures: a share of them now */
HdPicture hdgl_picture(int screen); u32 hdgl_made(int screen);
int hdgl_hud_out(int screen);                           /* how many DS pixels further out its HUD is shown */
float hdgl_across(int screen);                           /* how much wider than high a DS pixel is in it: 1, or more where it is stretched over the display */
double hdgl_spent(void);                                /* the chip's time since the last call, in ms */
s64 hdgl_began(void);                                   /* when the chip was given the first of what was drawn since the last call; 0: nothing */
const Mesh *hdgl_mesh(void);                            /* for the tools: the last scene */
void gl_forget(u32 name);                               /* a texture's name to delete; any thread */

extern u32 hd_moved[8];                                 /* for the tools: what about the light has changed at once, how often: 0 the map's size across, 1 along, 2 up, 3 the camera lost, 4 closed or open, 5 bodies, 6 a new sun, 7 the camera not agreed on */

/* gpu3d_render.c */
void gpu3d_decode_texture(u32 tex, u32 pltt, u32 *out);

#endif
