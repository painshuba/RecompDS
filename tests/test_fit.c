/* The step that eases the picture's size (fit.h): against a made-up graphics chip it settles, and one slow picture does not move it. */
#include <stdio.h>
#include "../android/app/src/main/cpp/fit.h"
static const double pct[6] = {0, 70, 100, 140, 170, 200};
static int changes, low;
static Fit f;
/* n pictures of a scene that takes ms at full size; a slow one every `each` */
static void play(int n, double ms, int each, double slow) {
    static unsigned r = 1; const double due = 16.7; int was = f.size;
    for (int i = 0; i < n; i++) {
        double k = pct[f.size] / 200; r = r * 1103515245u + 12345u;
        double t = (2 + (ms - 2) * k * k) * (.94 + .12 * (r >> 16 & 1023) / 1023); if (each && i % each == each - 1) t += slow;
        double up = f.size < 5 ? pct[f.size + 1] / pct[f.size] : 1;
        fit_step(&f, 1, 5, 45, t, due, t > due ? .5 : 0, up * up);
        if (f.size != was) { changes++; was = f.size; }
        if (f.size < low) low = f.size;
    }
}
static int bad;
static void is(const char *what, int ok) { printf("fit: %s: %s (%d changes, size %d, least %d)\n", what, ok ? "ok" : "WRONG", changes, f.size, low); bad += !ok; }
static void anew(void) { f = (Fit){.size = 5, .asked = 104, .wait = FIT_WAIT}; changes = 0; low = 5; }
int main(void) {
    anew(); play(20000, 10, 0, 0); is("room enough", !changes);
    anew(); play(20000, 12, 400, 120); is("slow ones now and then", !changes);
    anew(); play(400, 30, 0, 0); is("far too slow", f.size < 5 && f.size > 1);
    anew(); play(216000, 17.5, 0, 0); is("an hour at the limit", changes < 24);
    anew(); play(3000, 40, 0, 0); play(4000, 5, 0, 0); is("back up when a heavy place is left", f.size == 5);
    return bad != 0;
}
