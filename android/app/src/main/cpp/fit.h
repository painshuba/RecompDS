/* The size a picture is drawn at, in steps: less when the graphics chip can't keep up, and back up when there is room. It is seen when it changes, so it
 * is to settle: one slow picture (a new place, whose textures are made in it) is no reason, and a size that has failed is tried again after
 * a time that grows each time, unless there is far more room than it needs. What a picture takes has a part that every size has (its shapes, the sun's
 * map) and one that grows with its pixels: how they are to each other is learned at each change, from the time before and after it. So the largest size
 * that fits is known, and not only that all of the time might grow. Plain numbers only: tests/test_fit.c plays it through. */
#ifndef FIT_H
#define FIT_H
typedef struct { int size, asked, count, wait, hot; double cost; /* the size in use, the one it follows, pictures since the last change, how long before trying a larger one, late ones in a row, what one takes */
    int raised, knows; double fixed, was, area, peak; } Fit;           /* whether it came to this size from a smaller one; whether `fixed` is learned: the part that stays, as so many pixels; what one took at the size before, and that size's pixels; the most one took of late: a place is heavier here than there */
#define FIT_WAIT 120
#define FIT_LONG 28800                  /* 8 minutes at 60 a second */
#define FIT_HOT 12
#define FIT_FITS 0.84                   /* of the time there is: a size that is thought to take less is good; it goes again above 0.88 */
#define FIT_GUESS 0.5                   /* the part that stays, before it is known: one try shows whether it is so */
static double fit_would(const Fit *f, const double *area, int size) { const double x = f->knows ? f->fixed : FIT_GUESS; return f->peak * (x + area[size]) / (x + area[f->size]); }
static void fit_to(Fit *f, const double *area, int size) { f->was = f->cost; f->area = area[f->size]; f->raised = size > f->size; f->size = size; f->count = f->hot = 0; }
/* ns: what a picture took; due: what it may; behind: the share that was not done when the next was begun; area: how much there is to draw at each size, from 1 on */
static void fit_step(Fit *f, int remaster, int want, int patience, double ns, double due, double behind, const double *area) {
    if (ns > due * 2) ns = due * 2;     /* how much too slow says nothing more */
    f->cost = f->count++ ? f->cost + (ns - f->cost) * 0.1 : ns;
    if (f->count <= patience || f->cost > f->peak) f->peak = f->cost; else f->peak += (f->cost - f->peak) * 0.0015;
    const int late = f->cost > due * (remaster ? 0.88 : 0.95) || (remaster && behind > 0.3), least = remaster ? 1 : 2;
    f->hot = late ? f->hot + 1 : 0;
    if (f->count == patience + 1 && f->was > 0 && f->was < due * 1.7 && f->cost < due * 1.7 && area[f->size] != f->area) {
        const double grows = (f->cost - f->was) / (area[f->size] - f->area);        /* for as many pixels as the unit of area; nothing to learn from when it went the other way: another scene */
        if (grows > 0) { double x = f->cost / grows - area[f->size]; x = x < 0 ? 0 : x > area[f->size] * 2 ? area[f->size] * 2 : x; f->fixed = f->knows ? (f->fixed + x) / 2 : x; f->knows = 1; }
        f->was = 0;
    }
    if (f->count > patience && f->hot > FIT_HOT && f->size > least) {
        int to = f->size - 1;
        if (to > least && fit_would(f, area, to) > due) to--;
        if (f->raised) f->wait = f->wait < FIT_LONG ? f->wait * 3 : f->wait;        /* a try that failed */
        fit_to(f, area, to);
    } else if (!late && behind < 0.1 && f->size < want) {
        const double next = fit_would(f, area, f->size + 1) / due;
        if ((f->count > f->wait && next < FIT_FITS) || (!f->knows && f->count > FIT_WAIT * 8 && next < 0.95) || (f->count > FIT_WAIT * 2 && next < 0.55)) fit_to(f, area, f->size + 1);
    }
}
#endif
