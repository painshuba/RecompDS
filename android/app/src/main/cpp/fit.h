/* The size a picture is drawn at, in steps: one less when the graphics chip can't keep up, and back up when there is room. It is seen when it changes, so it
 * is to settle: one slow picture (a new place, whose textures are made in it) is no reason, and a size that has failed is tried again after
 * a time that grows each time, unless there is far more room than it needs. Plain numbers only: tests/test_fit.c plays it through. */
#ifndef FIT_H
#define FIT_H
typedef struct { int size, asked, count, wait, hot; double cost; } Fit;      /* the size in use, the one it follows, pictures since the last change, how long before trying a larger one, late ones in a row, what one takes */
#define FIT_WAIT 120
#define FIT_LONG 28800                  /* 8 minutes at 60 a second */
#define FIT_HOT 12
/* ns: what a picture took; due: what it may; behind: the share that was not done when the next was begun; more: how much more there is to draw one size up */
static void fit_step(Fit *f, int remaster, int want, int patience, double ns, double due, double behind, double more) {
    if (ns > due * 2) ns = due * 2;     /* how much too slow says nothing more */
    f->cost = f->count++ ? f->cost + (ns - f->cost) * 0.1 : ns;
    const int late = f->cost > due * (remaster ? 0.88 : 0.95) || (remaster && behind > 0.3);
    f->hot = late ? f->hot + 1 : 0;
    if (f->count > patience && f->hot > FIT_HOT && f->size > (remaster ? 1 : 2)) { f->size--; f->count = f->hot = 0; f->wait = f->wait < FIT_LONG ? f->wait * 2 : f->wait; }
    else if (!late && behind < 0.1 && f->size < want && ((f->count > f->wait && f->cost * more < due * 0.75) || (f->count > 1800 && f->cost * more < due * 0.5))) { f->size++; f->count = f->hot = 0; }
}
#endif
