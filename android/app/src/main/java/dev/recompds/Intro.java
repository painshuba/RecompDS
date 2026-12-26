package dev.recompds;

import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Shader;
import android.view.MotionEvent;
import android.view.View;

/**
 * What the app opens with: a closed handheld opens, a stylus taps a game on its lower screen, the two halves become this app's mark, and that
 * flies to its place at the top of the library, which comes up behind. All of it is drawn; the size of things is in halves of the handheld's width.
 */
final class Intro extends View {
    // when things happen, in ms
    private static final int OPEN = 220, OPENED = 900, LIT = 760, PEN = 860, TAP = 1230, LIFT = 1520, MERGE = 1640, FLY = 1880, END = 2450;
    /** When the library behind may come in. */
    static final int PAGE = 1840;

    private static final int TEAL = 0xFF5FDDBE, TEAL_DARK = 0xFF2FA88C, AMBER = 0xFFF2B84B, AMBER_DARK = 0xFFBE8526, INK = 0xFF10151C, WHITE = 0xFFF4FBF8;
    private static final float HIGH = 1.1f, GAP = .03f, THICK = .09f, FAR = 7;          // a half's height, half the slit between them, how thick each is, the viewer's distance
    private static final float SX = .52f, S0 = .14f, S1 = .92f;                          // a screen: half its width, and where it is from the hinge on
    private static final float LONG = 1, WIDE = .062f;                                  // the stylus: a real one is half as long as the handheld is wide
    private static final float TIP_X = 0, TIP_Y = -.71f;
    /** Sky, far hills, near hills, sun: of the six games on the lower screen. The fifth is tapped. */
    private static final int[][] ART = {
        {0xFF2B5D8C, 0xFF1D4468, 0xFF123049, 0xFFFFB35C}, {0xFF7A4BB0, 0xFF54307F, 0xFF371D58, 0xFFF08CD8}, {0xFF3E9A62, 0xFF297048, 0xFF184B2F, 0xFFE4F08A},
        {0xFFC95B45, 0xFF963D2E, 0xFF65251C, 0xFFFFD27A}, {0xFFF0924A, 0xFFC4573E, 0xFF7E2F3C, 0xFFFFF0C2}, {0xFF3C7F96, 0xFF285B70, 0xFF183C4D, 0xFFF4FBF8}};

    private final int back;
    private final View[] target;            // [0]: where the mark goes; the library may build its page again meanwhile
    private final Runnable page, done;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path path = new Path();
    private final float[] pt = new float[2];
    private final float full, small;        // px for half the handheld's width, open and closed
    private long began;
    private boolean paged, over;

    // the view on the handheld at this moment
    private float s, cx, cy, up, tiltS, tiltC, foldS, foldC;

    Intro(Look look, View[] target, Runnable page, Runnable done) {
        super(look.c);
        back = look.back;
        this.target = target; this.page = page; this.done = done;
        small = look.dp(150) / 2f; full = look.dp(210) / 2f;
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);
    }

    /** Whoever is in a hurry touches the screen or presses a button. */
    void skip() {
        if (over) return;
        over = true;
        if (!paged) { paged = true; page.run(); }
        done.run();
    }
    @Override public boolean onTouchEvent(MotionEvent e) { skip(); return true; }

    @Override protected void onDraw(Canvas c) {
        if (over) return;
        long now = android.os.SystemClock.uptimeMillis();
        if (began == 0) began = now;            // from the first picture on: starting the app takes its own time
        float t = now - began;
        if (t >= PAGE && !paged) { paged = true; post(page); }
        if (t >= END) { post(this::skip); t = END; }
        draw(c, t, getWidth(), getHeight());
        postInvalidateOnAnimation();
    }

    // ---- small helpers ----

    private static float part(float t, float from, float to) { return Math.max(0, Math.min(1, (t - from) / (to - from))); }
    private static float soft(float x) { return x * x * x * (x * (6 * x - 15) + 10); }
    private static float out(float x) { float r = 1 - x; return 1 - r * r * r; }
    private static float mix(float a, float b, float k) { return a + (b - a) * k; }
    private static int blend(int a, int b, float k) {
        int o = 0;
        for (int i = 0; i < 32; i += 8) o |= Math.round(mix(a >>> i & 255, b >>> i & 255, k)) << i;
        return o;
    }
    private void colour(int c, float alpha) { paint.setColor(Math.round((c >>> 24) * alpha) << 24 | c & 0xFFFFFF); }

    /** Where a point of the handheld is in the picture. lid: y goes from the hinge outwards, z into the lid's inner side. */
    private void at(boolean lid, float x, float y, float z) {
        if (lid) { float a = -y * foldC - z * foldS, b = y * foldS - z * foldC; y = a; z = b; }
        float v = y * tiltC + z * tiltS, w = -y * tiltS + z * tiltC, k = FAR / (FAR - w);
        pt[0] = cx + x * k * s; pt[1] = cy - (v * k + up) * s;
    }
    /** A rectangle with round corners on a half; r0: the corners at the hinge, r1: the others. */
    private void plate(boolean lid, float x0, float y0, float x1, float y1, float z, float r0, float r1) {
        path.rewind();
        for (int k = 0; k < 4; k++) {
            boolean right = k == 1 || k == 2, end = k >= 2;
            float r = end ? r1 : r0, mx = right ? x1 - r : x0 + r, my = end ? y1 - r : y0 + r;
            for (int i = 0; i <= 8; i++) {
                double a = Math.PI / 2 * (k + 2 + i / 8.);
                float y = my + r * (float) Math.sin(a);
                at(lid, mx + r * (float) Math.cos(a), lid ? y : -y, z);
                if (k == 0 && i == 0) path.moveTo(pt[0], pt[1]); else path.lineTo(pt[0], pt[1]);
            }
        }
        path.close();
    }
    private void plate(Canvas c, boolean lid, float x0, float y0, float x1, float y1, float z, float r) { plate(lid, x0, y0, x1, y1, z, r, r); c.drawPath(path, paint); }

    /** Hills under a sun, w by h with its lower left corner at x, y on a half's screen. */
    private void art(Canvas c, boolean lid, float x, float y, float w, float h, int[] a, float alpha) {
        colour(a[0], alpha); box(c, lid, x, y, w, h);
        colour(a[3], alpha); disc(c, lid, x + w * .7f, y + h * .67f, h * .15f);
        for (int l = 0; l < 2; l++) {
            colour(a[1 + l], alpha);
            path.rewind();
            spot(lid, x, y); path.moveTo(pt[0], pt[1]);
            for (int i = 0; i <= 24; i++) {
                double p = i / 24.;
                spot(lid, x + w * (float) p, y + h * (float) (l == 0 ? .46 + .13 * Math.sin(p * 7 + 1) + .05 * Math.sin(p * 15) : .25 + .1 * Math.sin(p * 6 + 3.6) + .03 * Math.sin(p * 17)));
                path.lineTo(pt[0], pt[1]);
            }
            spot(lid, x + w, y); path.lineTo(pt[0], pt[1]);
            path.close();
            c.drawPath(path, paint);
        }
    }
    /** A point of a half's inner side, by its height in the open handheld. */
    private void spot(boolean lid, float x, float y) { at(lid, x, y, 0); }
    private void box(Canvas c, boolean lid, float x, float y, float w, float h) {
        path.rewind();
        spot(lid, x, y); path.moveTo(pt[0], pt[1]); spot(lid, x + w, y); path.lineTo(pt[0], pt[1]); spot(lid, x + w, y + h); path.lineTo(pt[0], pt[1]); spot(lid, x, y + h); path.lineTo(pt[0], pt[1]);
        path.close();
        c.drawPath(path, paint);
    }
    private void disc(Canvas c, boolean lid, float x, float y, float r) {
        path.rewind();
        for (int i = 0; i < 28; i++) { double a = Math.PI * i / 14; spot(lid, x + r * (float) Math.cos(a), y + r * (float) Math.sin(a)); if (i == 0) path.moveTo(pt[0], pt[1]); else path.lineTo(pt[0], pt[1]); }
        path.close();
        c.drawPath(path, paint);
    }

    // ---- the picture ----

    void draw(Canvas c, float t, float w, float h) {
        colour(back, 1 - soft(part(t, PAGE, PAGE + 380)));
        c.drawRect(0, 0, w, h, paint);
        float open = soft(part(t, OPEN, OPENED)), merge = soft(part(t, MERGE, FLY + 60));
        double fold = Math.PI * open, tilt = Math.toRadians(30) * Math.sin(Math.PI * part(t, OPEN - 60, OPENED + 40));
        foldS = (float) Math.sin(fold); foldC = (float) Math.cos(fold); tiltS = (float) Math.sin(tilt); tiltC = (float) Math.cos(tilt);
        s = mix(small, Math.min(full, h * .4f), open);
        cx = w / 2; cy = h / 2; up = (GAP + HIGH / 2) * (1 - open);
        if (merge > 0) { mark(c, t, merge, w, h); return; }

        // the lower half
        for (int i = 0; i < 6; i++) { colour(AMBER_DARK, 1); plate(false, -1, GAP, 1, GAP + HIGH, -THICK * (1 - i / 6f), .05f, .17f); c.drawPath(path, paint); }
        colour(AMBER, 1); plate(false, -1, GAP, 1, GAP + HIGH, 0, .05f, .17f); c.drawPath(path, paint);
        if (open > 0) lower(c, t, 1);

        // the lid: which side of it is seen?
        boolean inside = foldS * tiltS - foldC * tiltC > .02f;
        if (!inside && open > .02f) hinge(c, 1);
        for (int i = 0; i <= 6; i++) { colour(TEAL_DARK, 1); plate(true, -1, GAP, 1, GAP + HIGH, inside ? -THICK * (1 - i / 6f) : -THICK * i / 6f, .05f, .17f); c.drawPath(path, paint); }
        float light = Math.abs(foldS * tiltS - foldC * tiltC);           // seen from its edge it is darker
        colour(blend(TEAL_DARK, TEAL, .35f + .65f * light), 1);
        plate(true, -1, GAP, 1, GAP + HIGH, inside ? 0 : -THICK, .05f, .17f); c.drawPath(path, paint);
        if (inside) upper(c, t, 1);
        else {          // the mark on the closed lid
            colour(blend(TEAL_DARK, 0xFF9AF0DA, .15f), 1);
            float m = GAP + HIGH / 2;
            plate(c, true, -.13f, m - .13f, .13f, m - .015f, -THICK, .03f); plate(c, true, -.13f, m + .015f, .13f, m + .13f, -THICK, .03f);
        }
        if (inside) hinge(c, 1);
        stylus(c, t);
    }

    private void hinge(Canvas c, float alpha) {
        colour(blend(TEAL_DARK, INK, .35f), alpha);
        path.rewind();
        at(false, -.62f, .045f, .02f); path.moveTo(pt[0], pt[1]); at(false, .62f, .045f, .02f); path.lineTo(pt[0], pt[1]); at(false, .62f, -.045f, .02f); path.lineTo(pt[0], pt[1]); at(false, -.62f, -.045f, .02f); path.lineTo(pt[0], pt[1]);
        path.close();
        c.drawPath(path, paint);
    }
    private void upper(Canvas c, float t, float alpha) {
        colour(INK, alpha); plate(c, true, -SX - .05f, S0 - .05f, SX + .05f, S1 + .05f, 0, .05f);
        for (int side = -1; side <= 1; side += 2) for (int i = 0; i < 6; i++) { colour(TEAL_DARK, alpha); disc(c, true, side * (.74f + .1f * (i % 2)), .43f + .1f * (i / 2), .022f); }
        float lit = part(t, LIT, LIT + 200) * alpha, change = part(t, TAP + 60, TAP + 260);
        if (lit <= 0) return;
        int[] a = new int[4];
        for (int i = 0; i < 4; i++) a[i] = blend(new int[]{0xFF1C2836, 0xFF172130, 0xFF121A26, 0xFF5FDDBE}[i], ART[4][i], change);
        art(c, true, -SX, S0, 2 * SX, S1 - S0, a, lit);
    }

    private void lower(Canvas c, float t, float alpha) {
        colour(INK, alpha); plate(c, false, -SX - .05f, S0 - .05f, SX + .05f, S1 + .05f, 0, .05f);
        colour(0xFF5A3D10, alpha);
        plate(c, false, -.86f, .50f, -.68f, .56f, 0, .015f); plate(c, false, -.80f, .44f, -.74f, .62f, 0, .015f);
        for (int i = 0; i < 4; i++) disc(c, false, .77f + (i == 0 ? -.085f : i == 1 ? .085f : 0), -.53f + (i == 2 ? -.085f : i == 3 ? .085f : 0), .04f);
        float lit = part(t, LIT + 60, LIT + 260) * alpha;
        if (lit <= 0) return;
        colour(0xFF1A222E, lit); box(c, false, -SX, -S1, 2 * SX, S1 - S0);
        float tapped = part(t, TAP, TAP + 120) * alpha;
        for (int i = 0; i < 6; i++) {
            float x = -SX + .06f + i % 3 * .32f, y = i < 3 ? -S0 - .06f - .30f : -S1 + .06f, k = i == 4 ? .025f * tapped : 0;
            if (i == 4 && tapped > 0) { colour(WHITE, tapped); box(c, false, x - .015f - k, y - .015f - k, .28f + .03f + 2 * k, .30f + .03f + 2 * k); }
            art(c, false, x - k, y - k, .28f + 2 * k, .30f + 2 * k, ART[i], lit);
        }
        // the ring where it was tapped
        float r = part(t, TAP, TAP + 420);
        if (r > 0 && r < 1) {
            at(false, TIP_X, TIP_Y, 0);
            colour(WHITE, (1 - r) * alpha);
            paint.setStyle(Paint.Style.STROKE); paint.setStrokeWidth(s * .03f * (1 - r * .6f));
            c.drawCircle(pt[0], pt[1], s * (.03f + .27f * out(r)), paint);
            paint.setStyle(Paint.Style.FILL);
        }
    }

    private void stylus(Canvas c, float t) {
        float come = out(part(t, PEN, PEN + 300)), down = soft(part(t, TAP - 90, TAP)), lift = soft(part(t, TAP + 110, LIFT + 80));
        float alpha = part(t, PEN, PEN + 160) * (1 - part(t, LIFT - 40, LIFT + 100));
        if (alpha <= 0) return;
        float high = .12f * (1 - down) + .5f * (1 - come) + .3f * lift;         // over the screen
        at(false, TIP_X, TIP_Y, 0);
        float x = pt[0], y = pt[1];
        for (int k = 0; k < 2; k++) {           // its shadow, then itself
            int id = c.save();
            if (k == 0) c.translate(x + s * (.02f + high * .75f), y + s * (.02f + high * .1f)); else c.translate(x + s * high * .55f, y - s * high * .75f);
            c.rotate(k == 0 ? 40 : 32);
            float l = LONG * s, r = WIDE * s / 2;
            if (k == 0) { colour(0xFF000000, .28f * alpha * (1 - Math.min(1, high))); shaft(c, l, r); }
            else {
                paint.setShader(new LinearGradient(-r, 0, r, 0, new int[]{0xFFFFFFFF, WHITE, 0xFFB9CBC8}, new float[]{0, .45f, 1}, Shader.TileMode.CLAMP));
                paint.setAlpha(Math.round(255 * alpha)); shaft(c, l, r);
                paint.setShader(null);
                colour(TEAL_DARK, alpha); quad(c, -r, -l * .80f, r, -l * .775f);
                colour(0xFF7F9391, alpha); quad(c, -r * .28f, -l * .955f, r * .28f, -l * .84f);        // the notch it is pulled out by
            }
            c.restoreToCount(id);
        }
    }
    /** Upright, its tip at 0, 0. */
    private void shaft(Canvas c, float l, float r) {
        path.rewind();
        path.moveTo(-r * .22f, 0); path.lineTo(r * .22f, 0); path.lineTo(r * .42f, -l * .03f); path.lineTo(r, -l * .13f); path.lineTo(r, -l * .985f); path.lineTo(r * .7f, -l); path.lineTo(-r * .7f, -l); path.lineTo(-r, -l * .985f); path.lineTo(-r, -l * .13f); path.lineTo(-r * .42f, -l * .03f);
        path.close();
        c.drawPath(path, paint);
    }
    private void quad(Canvas c, float a, float b, float x, float y) { path.rewind(); path.moveTo(a, b); path.lineTo(x, b); path.lineTo(x, y); path.lineTo(a, y); path.close(); c.drawPath(path, paint); }

    /** The halves draw together into the mark (res/drawable/mark.xml, 28 wide), and that flies to its place. */
    private void mark(Canvas c, float t, float merge, float w, float h) {
        float fly = part(t, FLY, END), side = .85f * s, x = w / 2, y = h / 2, big = s;
        View v = target[0];
        if (v != null && v.getWidth() > 0) {
            int[] a = new int[2], b = new int[2];
            v.getLocationInWindow(a); getLocationInWindow(b);
            float k = soft(fly);
            x = mix(x, a[0] - b[0] + v.getWidth() / 2f, k); y = mix(y, a[1] - b[1] + v.getHeight() / 2f, soft(Math.min(1, fly * 1.12f)));        // up a little sooner than across: a curve
            side = mix(side, Math.min(v.getWidth(), v.getHeight()), k);
        }
        float q = side / 28;
        for (int half = 0; half < 2; half++) {
            boolean lid = half == 0;
            float dir = lid ? -1 : 1, x0 = mix(-big, -12.5f * q, merge), y0 = mix(GAP * big, q, merge), y1 = mix((GAP + HIGH) * big, 13 * q, merge), r0 = mix(.05f * big, q, merge), r1 = mix(.17f * big, 3 * q, merge);
            colour(lid ? TEAL : AMBER, 1);
            path.rewind();
            for (int k = 0; k < 4; k++) for (int i = 0; i <= 8; i++) {
                boolean right = k == 1 || k == 2, end = k >= 2;
                float r = end ? r1 : r0; double a = Math.PI / 2 * (k + 2 + i / 8.);
                float px = x + (right ? -x0 - r : x0 + r) + r * (float) Math.cos(a), py = y + dir * ((end ? y1 - r : y0 + r) + r * (float) Math.sin(a));
                if (k == 0 && i == 0) path.moveTo(px, py); else path.lineTo(px, py);
            }
            path.close();
            c.drawPath(path, paint);
        }
        float left = 1 - part(merge, 0, .55f);        // screens and buttons go as it draws together
        if (left > 0) { s = mix(s, 12.5f * q, merge); cx = x; cy = y; lower(c, t, left); upper(c, t, left); hinge(c, left); }
    }
}
