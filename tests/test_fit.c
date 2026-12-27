/* The step that eases the picture's size (fit.h): against a made-up graphics chip it settles, on the largest size that fits, and one slow picture does not move it. */
#include <stdio.h>
#include "../android/app/src/main/cpp/fit.h"
static const double pct[6] = {0, 70, 100, 140, 170, 200};
static double area[6];
static int changes, low, turns, up, last_at, at;     /* turns: up again after going down, or the other way */
static Fit f;
/* n pictures of a scene that takes ms at full size, `still` of it at any; a slow one every `each`; swing: how much heavier and lighter it gets as one walks about */
static void walk(int n, double ms, double still, int each, double slow, double swing) {
    static unsigned r = 1; const double due = 16.7; int was = f.size;
    for (int i = 0; i < n; i++, at++) {
        double k = pct[f.size] / 200; r = r * 1103515245u + 12345u;
        const int p = i % 600; const double s = 1 + swing * (p < 300 ? p / 150.0 - 1 : 3 - p / 150.0);
        double t = (still + (ms - still) * k * k) * s * (.94 + .12 * (r >> 16 & 1023) / 1023); if (each && i % each == each - 1) t += slow;
        fit_step(&f, 1, 5, 45, t, due, t > due ? .5 : 0, area);
        if (f.size != was) { changes++; const int d = f.size > was ? 1 : -1; turns += up && d != up; up = d; was = f.size; last_at = at; }
        if (f.size < low) low = f.size;
    }
}
static void play(int n, double ms, int each, double slow) { walk(n, ms, 2, each, slow, 0); }
static int bad;
static void is(const char *what, int ok) { printf("fit: %s: %s (%d changes, %d turns, the last after %d; size %d, least %d)\n", what, ok ? "ok" : "WRONG", changes, turns, last_at, f.size, low); bad += !ok; }
static void anew(int size) { f = (Fit){.size = size, .asked = 104, .wait = FIT_WAIT}; changes = turns = up = last_at = at = 0; low = size; }
int main(void) {
    for (int i = 1; i < 6; i++) area[i] = pct[i] * pct[i] / 1e4;
    anew(5); play(20000, 10, 0, 0); is("room enough", !changes);
    anew(5); play(20000, 12, 400, 120); is("slow ones now and then", !changes);
    anew(5); play(400, 30, 0, 0); is("far too slow", f.size < 5 && f.size > 1);
    anew(5); play(216000, 17.5, 0, 0); is("an hour at the limit", changes < 24);
    anew(5); play(3000, 40, 0, 0); play(4000, 5, 0, 0); is("back up when a heavy place is left", f.size == 5);
    /* what the AYN Thor measured in Zelda: 6.2 ms at 70, 8.8 at 100: 3.7 are there at any size, and 140 takes 13.9 */
    anew(1); walk(3600, 24.1, 3.7, 0, 0, 0); is("up to the largest that fits", f.size == 3 && last_at < 600 && turns <= 0);
    anew(5); walk(3600, 24.1, 3.7, 0, 0, 0); is("and down to it", f.size == 3 && last_at < 600 && turns <= 1);
    anew(5); play(200, 60, 0, 0); walk(3600, 24.1, 3.7, 0, 0, 0); is("up again after a slow start", f.size == 3 && last_at < 1000 && turns <= 1);
    anew(5); walk(36000, 24.1, 3.7, 0, 0, .12); is("ten minutes of walking about there", changes < 14);
    for (double ms = 8; ms < 40; ms += .7) for (double still = 1; still < 7; still += 1.5) {       /* any scene: the largest that fits, or the one below when that is close */
        anew(1); walk(7200, ms, still, 0, 0, 0); int best = 1; for (int i = 2; i < 6; i++) if (still + (ms - still) * area[i] / 4 < 16.7 * .8) best = i;
        const double now = still + (ms - still) * area[f.size] / 4;
        if (f.size < best || (now > 16.7 * .9 && f.size > 1) || turns > 6) { printf("%.1f ms, %.1f of it still, best %d ", ms, still, best); is("any scene", 0); }
    }
    return bad != 0;
}
