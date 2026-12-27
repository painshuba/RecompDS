/* What the renderer has learnt by watching a game: which layers go on beside the screen, which pieces are a HUD's, where the camera and the sun are. Nothing of it is the machine's,
 * and the machine never reads it. It goes with a save state all the same, at its end, so that the first picture after one is loaded is as the last one before it was.
 *
 * Each file that remembers something has one function that goes through it, for all four: to count it, to write it down, to take it back and to forget it. What comes back is brought
 * into its bounds there: it may be damaged. Frames are kept as so many before the last one, since they are counted anew in each run. */
#ifndef LEARNT_H
#define LEARNT_H
#include <math.h>
#include <string.h>
#include "dsr.h"

struct Nds;
typedef struct { u8 *at; u32 n, layout, now; enum { LEARNT_COUNT, LEARNT_WRITE, LEARNT_READ, LEARNT_FORGET } way; } Learnt;       /* n: so far; layout: a hash of the pieces' sizes; now: the frame of the last picture */
static inline void learnt(Learnt *L, void *p, size_t n) {
    if (L->way == LEARNT_WRITE) memcpy(L->at + L->n, p, n); else if (L->way == LEARNT_READ) memcpy(p, L->at + L->n, n); else if (L->way == LEARNT_FORGET) memset(p, 0, n);
    L->n += (u32)n; L->layout = (L->layout ^ (u32)n) * 16777619u;
}
static inline void learnt_frame(Learnt *L, u32 *f) { u32 v = *f - L->now; learnt(L, &v, sizeof v); if (L->way == LEARNT_READ) *f = v + L->now; else if (L->way == LEARNT_FORGET) *f = L->now - 100000; }
static inline int learnt_ok(const float *f, int n, float most) { for (int i = 0; i < n; i++) if (!(fabsf(f[i]) <= most)) return 0; return 1; }      /* no number that is none, and none too large */

/* the machine's thread; these are for the machine's own frame numbers */
void hud_learnt(Learnt *L);             /* hd_hud.c */
void gpu2d_learnt(Learnt *L);           /* gpu2d.c */
/* the drawing thread's, by its own numbers */
void side_learnt(Learnt *L);            /* hd_side.c */
void hdgl_learnt(Learnt *L);            /* hd_gl.c */
void scene_learnt(Learnt *L);           /* hd_scene.c */
void mesh_learnt(Learnt *L);            /* hd_mesh.c */
void keep_learnt(Learnt *L, int which); /* hd_keep.c */

/* All of it, for state.c. wait: 0 when a picture that is being drawn is not to hold the machine up: then the drawing thread's part may be the one written last. */
u32 learnt_size(void);
void learnt_write(struct Nds *s, u8 *out, int wait);
/* When the machine was put to another moment. NULL, or something that is not whole: nothing is known about it, and the renderer begins anew. */
void learnt_read(struct Nds *s, const u8 *in, u32 len);
#endif
