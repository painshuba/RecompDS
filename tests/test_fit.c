/* The step that eases the picture's size (fit.h), against a made-up graphics chip as phones have them: its clock follows its load with a delay, so what a picture takes
 * says little; it gets warm and is slowed down; scenes swing, new places take long, displays show 60 or 120 a second. It must find the largest size that holds, and stay. */
#include <stdio.h>
#include <string.h>
#include "../android/app/src/main/cpp/fit.h"
static const double pct[6] = {0, 70, 100, 140, 170, 200};
static double area[6];
static Fit f; static unsigned r = 1;
static double rnd(void) { r = r * 1103515245u + 12345u; return (r >> 16 & 1023) / 1023.0; }
/* the chip: work is in ms at its highest clock */
static struct { double clock, cap, heat, busy, done; int governed, hot; } chip;
static double due = 1000 / 60.0; static int jitter;       /* jitter: one of so many comes late whatever the size: not the chip's doing */
static int changes, turns, up, shown, late_shown, low, at, last_at; static double sum;
static void anew(int size) { f = fit_new(size, 104); memset(&chip, 0, sizeof chip); chip.clock = 1; chip.cap = 1; chip.governed = 1; jitter = 0; changes = turns = up = shown = late_shown = at = last_at = 0; sum = 0; low = size; }
static void counted(void) { changes = turns = up = shown = late_shown = 0; sum = 0; low = f.size; }
/* n pictures of a scene: `still` ms of it at any size and `per` ms for each unit of area; swing: how much heavier and lighter it gets as one walks about, in 10 seconds; every `each` pictures
 * a new place, whose first three take `slow` more; cpu: what goes by before the chip begins */
static void walk(int n, double still, double per, double swing, int each, double slow, double cpu) {
    int was = f.size;
    for (int i = 0; i < n; i++, at++) {
        const int p = i % 600; const double s = 1 + swing * (p < 300 ? p / 150.0 - 1 : 3 - p / 150.0);
        double work = (still + per * area[f.size]) * s * (.95 + .1 * rnd());
        if (each && i >= each && i % each < 3) work += slow;
        const double took = work / chip.clock, beat = at * due, begin = beat + cpu > chip.done ? beat + cpu : chip.done, done = begin + took;
        chip.done = done > beat + 4 * due ? beat + 4 * due : done;
        const int late = done > beat + 2 * due - 3 || (jitter && !(at % jitter));      /* it goes out when the next is begun, and the display takes it a refresh later */
        chip.busy += ((took > due ? due : took) / due - chip.busy) * .1;
        if (chip.governed) {                /* a step up when more than two thirds busy, down when less than half; a step each 4 pictures */
            if (at % 4 == 0) { if (chip.busy > .66 || late) chip.clock *= 1.15; else if (chip.busy < .5) chip.clock *= .92; }
            if (chip.hot) { chip.heat += (chip.busy * chip.clock * chip.clock - chip.heat) / 6000; chip.cap = chip.heat > .55 ? .75 : chip.heat < .45 ? 1 : chip.cap; }
            if (chip.clock > chip.cap) chip.clock = chip.cap;
            if (chip.clock < .32) chip.clock = .32;
        }
        shown++; late_shown += late; sum += pct[f.size];
        fit_step(&f, 1, 5, took, due, late, 0, area);
        if (f.size != was) { changes++; const int d = f.size > was ? 1 : -1; turns += up && d != up; up = d; was = f.size; last_at = at; if (f.size < low) low = f.size; }
    }
}
static int bad;
static void is(const char *what, int ok) { printf("fit: %s: %s (%d changes, %d turns, the last after %d; size %d, least %d, %.0f%% on average; %d of %d late; %.1f ms at %.0f%% of the clock)\n", what, ok ? "ok" : "WRONG", changes, turns, last_at, f.size, low, sum / (shown ? shown : 1), late_shown, shown, f.cost, chip.clock * 100); bad += !ok; }
int main(void) {
    for (int i = 1; i < 6; i++) area[i] = pct[i] * pct[i] / 1e4;
    /* the owner's AYN Thor: 7.8 ms at 70% for as long as his clip lasts, 8.3 at 100%, and nothing larger was ever seen */
    anew(1); walk(1200, 1.2, 2.2, .1, 0, 0, 6.5); is("a chip that takes it easy: up within 20 seconds", f.size >= 5 && late_shown < 30);
    counted(); walk(36000, 1.2, 2.2, .1, 0, 0, 6.5); is("and stays there", changes < 3 && late_shown < 40);
    anew(1); walk(1200, 1.2, 2.2, .1, 0, 0, 6.5); walk(300, 14, 3, 0, 0, 0, 6.5); walk(1500, 1.2, 2.2, .1, 0, 0, 6.5); is("again after a heavy place", f.size == 5);
    anew(2); walk(7200, 2, 5.6, .05, 0, 0, 2); is("a chip that can do 140", f.size == 3 && late_shown < 150);
    counted(); walk(108000, 2, 5.6, .05, 0, 0, 2); is("half an hour of it", changes < 24 && late_shown < shown / 200 && sum / shown > 134);
    anew(5); walk(36000, 1.5, 2, 0, 1200, 12, 2); is("a new place now and then", changes < 3 && f.size == 5);
    anew(5); walk(400, 6, 7.5, 0, 0, 0, 2); is("far too much", f.size < 3);
    anew(5); walk(3000, 8, 8, 0, 0, 0, 2); walk(2400, 1, 1.5, 0, 0, 0, 2); is("back up when a heavy place is left", f.size == 5);
    anew(1); walk(36000, 2, 4, .25, 0, 0, 2); is("ten minutes where scenes swing", changes < 24 && late_shown < shown / 60 && f.size >= 2);
    anew(1); chip.hot = 1; walk(72000, 1.5, 2.9, .05, 0, 0, 5); is("twenty minutes, and it gets warm", changes < 30 && late_shown < shown / 100 && sum / shown > 125);
    anew(5); jitter = 12; walk(18000, 1, 1.2, 0, 0, 0, 2); is("late ones that aren't the chip's doing", sum / shown > 185 && changes < 8);
    anew(3); due = 1000 / 120.0; walk(7200, 1, 2.4, .05, 0, 0, 2); is("120 a second", f.size == 3 && late_shown < 200);
    due = 1000 / 60.0; walk(1800, 1, 2.4, .05, 0, 0, 2); is("then 60", f.size == 5);
    due = 1000 / 60.0;
    int off = 0, all = 0, much = 0;         /* any scene on any chip: the largest that fits, or the one below when that is close */
    for (int g = 0; g < 2; g++) for (double per = .5; per < 14; per *= 1.12) for (double still = .5; still < 9; still += 1.7) {
        anew(1 + all % 5); chip.governed = g; walk(7200, still, per, 0, 0, 0, 3); counted(); walk(14400, still, per, 0, 0, 0, 3);
        int best = 1; for (int i = 2; i < 6; i++) if (still + per * area[i] < due * .78) best = i;
        const double now = still + per * area[f.size]; all++;
        if (f.size < best || (now > due * .97 && f.size > 1 && f.count > FIT_TRY)) { off++; printf("  %s: %.1f + %.1f: size %d, best %d\n", g ? "governed" : "steady", still, per, f.size, best); }
        much += changes > 8;
    }
    printf("%d scenes, %d with many changes; ", all, much); is("any scene", !off && !much);
    return bad != 0;
}
