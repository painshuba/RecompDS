/* The size a picture is drawn at, in steps: the largest at which the pictures still come in time. What a graphics chip takes at one size does not tell
 * what it would take at another: one with little to do lowers its clock until the same work fills half of the time, so 8 ms may stand for 8 or for 3.
 * So a larger size is not worked out but tried: when the chip has time left, for a few seconds, and pictures that come late end it at once. Then it rests,
 * twice as long after every failure, but not when what is shown has become much lighter since; a size that has held starts anew. A size that held is left
 * only when pictures are late for a while: one jolt (a new place, whose textures are made in it) is no reason, nor are late ones that a smaller size does
 * not help. All times are in pictures. Plain numbers only: tests/test_fit.c plays it through against such a chip. */
#ifndef FIT_H
#define FIT_H
#define FIT_SIZES 9
enum { FIT_SETTLE = 20,                     /* after a change: the clock follows, and the change itself takes a picture or two */
       FIT_ROW = 30,                        /* how many are judged together */
       FIT_TRY = 180, FIT_HELD = 1800,      /* a try is over after 3 seconds at 60; it has held after 30 */
       FIT_REST = 600, FIT_LONG = 14400,    /* the first rest of a size that failed, 10 seconds; the longest, 4 minutes */
       FIT_SOON = 120, FIT_LATER = 1200 };  /* how long all must have been well before a larger one: with much time left; with little */
typedef struct {
    int size, asked, count, tried;          /* the size in use; the one it follows; pictures since the last change; it is a try: came from a smaller one */
    double cost, due;                       /* what a picture takes, on average; what it may */
    int n, late, bad, well;                 /* this row: pictures, late ones; bad rows one after the other; pictures without a bad row */
    double few;                             /* late ones over the last ten rows: a few in every row are too many as well */
    int rest[FIT_SIZES], next[FIT_SIZES];   /* for each size: how long it is not tried yet, how long after the next failure */
    double fell[FIT_SIZES];                 /* what the size below took when it failed: with much less than that all is different */
    int from, deaf, clean; double before;   /* left for late pictures alone: that size, and how many of a row were late there; how long those say nothing; rows judged since */
    int said, said_late, why; double said_cost;     /* for the numbers over the picture: the size that failed last, its late pictures, what one took there; why it isn't larger */
} Fit;
enum { FIT_FULL, FIT_BUSY, FIT_RESTS, FIT_SOONER, FIT_WARM };
static Fit fit_new(int size, int asked) { Fit f = {.size = size, .asked = asked}; for (int i = 0; i < FIT_SIZES; i++) f.next[i] = FIT_REST; return f; }
static void fit_to(Fit *f, int size) { f->tried = size > f->size; f->size = size; f->count = f->n = f->late = f->bad = f->well = f->clean = 0; f->few = 0; }
static void fit_down(Fit *f, const double *area, int least) {
    const int s = f->size, only_late = f->cost < f->due * 0.85; int to = s - 1;
    if (f->cost > f->due * 1.3) while (to > least && f->cost * (0.3 + area[to]) / (0.3 + area[s]) > f->due) to--;
    f->said = s; f->said_late = f->late; f->said_cost = f->cost;
    f->rest[s] = f->next[s]; f->next[s] = f->next[s] * 2 > FIT_LONG ? FIT_LONG : f->next[s] * 2;
    f->fell[s] = 0; f->from = only_late ? s : 0; f->before = (double)f->late / f->n;
    fit_to(f, to);
}
/* ns: what a picture took; due: what it may; late: it came to the display later than its turn; area: how much there is to draw at each size, from 1 on; warm: the device says
 * it is too hot. least: the smallest size; want: the largest */
static void fit_step(Fit *f, int least, int want, double ns, double due, int late, int warm, const double *area) {
    if (f->due && (due > f->due * 1.2 || due < f->due * 0.8)) { const Fit was = *f; *f = fit_new(was.size, was.asked); f->cost = was.cost; }      /* the display refreshes otherwise now: nothing learned holds */
    f->due = due;
    if (ns > due * 2) ns = due * 2;         /* how much too slow says nothing more */
    f->cost = f->count++ && f->cost ? f->cost + (ns - f->cost) * 0.1 : ns;
    for (int i = 1; i < FIT_SIZES; i++) if (f->rest[i]) f->rest[i]--;
    if (f->deaf) f->deaf--;
    if (f->count <= FIT_SETTLE) { f->n = f->late = 0; return; }
    if (f->size < want && !f->fell[f->size + 1]) f->fell[f->size + 1] = f->cost;
    f->n++; f->late += late && !f->deaf && f->cost > due * 0.4;        /* with a chip that has so little to do they have another reason */
    const int over = f->cost > due * 0.94, tried = f->tried && f->count <= FIT_TRY;
    if (tried && (f->late > 3 || (over && f->n > 10)) && f->size > least) { fit_down(f, area, least); return; }
    if (f->count == FIT_HELD) f->next[f->size] = FIT_REST;
    if (f->n >= FIT_ROW) {
        f->few = f->few * 0.9 + (f->late > 3 ? 3 : f->late);
        const int many = f->few > (tried ? 4 : 8), bad = over || f->late > 1 || many;
        f->bad = bad ? f->bad + 1 : 0; f->well = bad ? 0 : f->well + f->n;
        if (f->from && ++f->clean == 2) {   /* no fewer are late than at the size that was left for it: it was not to blame */
            if (bad && !over && (double)f->late / f->n > f->before * 0.6) { const int s = f->from; f->from = f->said = 0; f->rest[s] = 0; f->next[s] = FIT_REST; f->deaf = FIT_LONG; if (s <= want) { fit_to(f, s); f->tried = 0; return; } }
            f->from = 0;
        }
        if (bad && f->size > least && (tried || many || f->bad > 2 || f->cost > due * 1.3)) { fit_down(f, area, least); return; }
        f->n = f->late = 0;
    }
    const int up = f->size + 1; const double share = f->cost / due;
    if (f->size >= want) { f->why = FIT_FULL; return; }
    const double would = share * (0.5 + area[up]) / (0.5 + area[f->size]);      /* at this clock: only what no clock could make good is ruled out by it */
    if (f->rest[up] && f->cost < f->fell[up] * 0.7) f->rest[up] = 0;
    f->why = warm ? FIT_WARM : share >= 0.8 || would >= 1.6 ? FIT_BUSY : f->rest[up] ? FIT_RESTS : FIT_SOONER;
    if (f->why == FIT_SOONER && f->well >= (share < 0.62 && would < 1.1 ? FIT_SOON : FIT_LATER)) fit_to(f, up);
}
#endif
