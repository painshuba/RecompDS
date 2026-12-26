package dev.recompds;

import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Shader;
import android.view.MotionEvent;
import android.view.View;

/**
 * What the app opens with: a closed handheld opens, a stylus taps an app on its lower screen, and all of it, which is this app's mark, flies
 * to its place at the top of the library, which comes up behind. The app's name comes up under it and goes along. All of it is drawn; the size of things is in halves of the handheld's width.
 */
final class Intro extends View {
    // when things happen, in ms
    private static final int OPEN = 220, OPENED = 900, LIT = 760, PEN = 890, TAP = 1820, LIFT = 1845, NAME = 2350, MERGE = 3750, FLY = 4210, LAND = 5410, SHUT = 4120, END = 5440;
    /** When the library behind may come in. */
    static final int PAGE = 4360;

    private static final int LID = 0xFF8F66DE, LID_DARK = 0xFF5C3FA0, BASE = 0xFF222127, BASE_DARK = 0xFF38363F, RIM = 0xFF55525F, KEYS = 0xFFC9C6D4, STICK = 0xFF1B1A20, EDGE = 0xFFE6E3EF, INK = 0xFF0B0B0F, WHITE = 0xFFF4FBF8;
    private static final float HIGH = 1.1f, GAP = .03f, THICK = .09f, FAR = 7;          // a half's height, half the slit between them, how thick each is, the viewer's distance
    private static final float SX = .52f, S0 = .14f, S1 = .92f;                          // a screen: half its width, and where it is from the hinge on
    private static final float LONG = 1, WIDE = .064f;                                  // the stylus: a real one is half as long as the handheld is wide
    private static final float TIP_X = -.07f, TIP_Y = -.67f;
    private static final float LEAN = .9f;     // how the closed one is seen in its place
    /** Sky, far hills, near hills, sun: of two of the games. */
    private static final int[][] ART = {{0xFF7A4BB0, 0xFF54307F, 0xFF371D58, 0xFFF08CD8}, {0xFF3E9A62, 0xFF297048, 0xFF184B2F, 0xFFE4F08A}};
    /** The time on the upper screen: 3 by 5 points a sign, from the top left. */
    private static final String SIGNS = "123:";
    private static final int[] POINTS = {0b010110010010111, 0b111001111100111, 0b111001111001111, 0b000010000010000};
    /** The letters on the bag as outlines of Rubik's letters, in thousandths of its size: they turn with the lid, which text does not. */
    private static final int[][] RECOMP = outline("95,0 88,1 82,3 77,8 73,13 71,19 70,25 70,675 71,682 73,688 77,693 82,697 88,699 95,700 367,700 447,693 515,674 571,640 612,595 637,539 645,472 641,427 630,387 611,352 586,322 556,297 521,278 658,32 660,28 661,24 661,21 660,16 658,11 654,6 650,3 645,1 640,0 507,0 495,1 486,4 479,10 474,16 469,22 466,27 352,247 250,247 250,25 249,19 247,13 242,8 237,3 231,1 224,0;250,389 365,389 394,392 417,399 436,412 449,429 456,450 459,474 456,498 449,519 436,537 419,550 395,558 365,561 250,561"),
        DS = outline("95,0 88,1 82,3 77,8 73,13 71,19 70,25 70,675 71,682 73,688 77,693 82,697 88,699 95,700 355,700 417,697 473,686 522,668 564,644 600,614 628,576 649,533 662,483 668,427 669,399 669,373 669,350 669,327 669,302 668,274 662,216 649,164 628,120 601,83 567,53 526,30 477,13 422,3 360,0;250,144 355,144 382,146 406,150 426,158 444,168 458,182 470,200 478,221 483,247 485,276 486,295 487,312 488,328 488,343 488,359 488,374 487,390 486,407 485,425 480,466 468,499 450,524 424,542 390,552 350,556 250,556;1047,-10 984,-7 929,3 881,18 841,39 807,64 781,93 762,124 750,157 745,191 746,196 748,201 752,206 756,209 761,211 767,212 893,212 902,211 909,210 914,207 919,203 924,199 928,194 934,184 942,174 950,165 961,156 974,149 989,142 1006,138 1025,135 1047,134 1082,136 1112,142 1134,152 1151,165 1161,182 1164,201 1162,215 1157,228 1148,238 1135,247 1118,256 1096,264 1070,271 1039,279 1002,287 954,299 911,313 872,328 840,347 812,370 791,396 775,425 766,460 763,499 767,538 778,575 798,608 824,638 856,663 894,683 938,698 987,707 1041,710 1085,708 1126,702 1162,692 1196,679 1225,663 1251,644 1273,624 1291,602 1306,580 1316,558 1322,536 1325,515 1324,510 1323,505 1320,500 1315,497 1310,495 1304,494 1172,494 1165,494 1159,496 1153,498 1148,501 1143,506 1139,511 1133,525 1122,538 1108,550 1089,559 1067,564 1041,566 1014,564 991,559 972,550 959,538 951,522 948,503 950,490 954,479 962,468 972,458 988,450 1006,442 1030,435 1059,427 1093,419 1150,407 1199,393 1240,376 1274,358 1302,336 1322,310 1337,281 1346,247 1349,209 1345,166 1332,127 1310,92 1281,62 1245,37 1204,16 1156,2 1104,-7 1047,-10");
    private static int[][] outline(String s) {
        String[] parts = s.split(";");
        int[][] o = new int[parts.length][];
        for (int i = 0; i < o.length; i++) { String[] n = parts[i].split("[ ,]"); o[i] = new int[n.length]; for (int k = 0; k < n.length; k++) o[i][k] = Integer.parseInt(n[k]); }
        return o;
    }

    private final int back;
    private final View[] target;            // where the mark and the two parts of the name go; the library may build its page again meanwhile
    private final Runnable page, done;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path path = new Path();
    private final float[] pt = new float[2];
    private final float full, small;        // px for half the handheld's width, open and closed
    private long began;
    private boolean paged, over, ended;     // ended: not skipped
    private android.media.SoundPool sounds;     // the tap's, or null
    private int tap, hello;
    private final Paint letters = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG | Paint.LINEAR_TEXT_FLAG);
    private final int[] ink;
    private final float dp;
    private static final String[] NAMES = {"Recomp", "DS"};
    private final float loud;

    // the view on the handheld at this moment
    private float mx, my, ex, ey;           // the middle of the mark now, and in its place
    private float s, cx, cy, up, tiltS, tiltC, foldS, foldC;

    /** loud: 0 to 1, how loud the tap is. */
    Intro(Look look, float loud, View[] target, Runnable page, Runnable done) {
        super(look.c);
        this.loud = loud;
        try { String[] q = new String(java.nio.file.Files.readAllBytes(new java.io.File(look.c.getFilesDir(), "hold.txt").toPath())).trim().split(" "); hold = Float.parseFloat(q[0]); leave = Integer.parseInt(q[1]); } catch (Exception e) { }
        if (loud > 0) {
            sounds = new android.media.SoundPool.Builder().setMaxStreams(2).setAudioAttributes(new android.media.AudioAttributes.Builder().setUsage(android.media.AudioAttributes.USAGE_GAME).setContentType(android.media.AudioAttributes.CONTENT_TYPE_SONIFICATION).build()).build();
            tap = load(Tune.TAP, R.raw.tap);
            hello = load(Tune.HELLO, R.raw.hello);
        }
        back = look.back; ink = new int[]{look.text, look.violet}; dp = look.dp(100) / 100f;
        letters.setTypeface(look.font(2)); letters.setLetterSpacing(-.01f); letters.setTextSize(38 * dp);
        this.target = target; this.page = page; this.done = done;
        small = look.dp(150) / 2f; full = look.dp(210) / 2f;
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);
    }

    /** The player's own sound, or the app's. */
    private int load(String name, int res) { java.io.File own = Tune.file(getContext(), name); return own.isFile() ? sounds.load(own.getPath(), 1) : sounds.load(getContext(), res, 1); }

    /** Whoever is in a hurry touches the screen or presses a button. */
    void skip() {
        if (over) return;
        over = true;
        if (!paged) { paged = true; page.run(); }
        done.run();
    }
    @Override protected void onDetachedFromWindow() {
        super.onDetachedFromWindow();
        android.media.SoundPool p = sounds;
        sounds = null;
        if (p != null && ended) new android.os.Handler(android.os.Looper.getMainLooper()).postDelayed(p::release, 4000);        // a long one may sound on
        else if (p != null) p.release();
    }
    @Override public boolean onTouchEvent(MotionEvent e) { skip(); return true; }

    @Override protected void onDraw(Canvas c) {
        if (over) return;
        long now = getDrawingTime();            // of the display, evenly spaced; the clock at this moment is not
        if (began == 0) began = now;            // from the first picture on: starting the app takes its own time
        float t = now - began; if (hold >= 0) t = hold;
        if (t >= TAP - 30 && tap != 0 && sounds != null) { if (t < TAP + 200) sounds.play(tap, loud, loud, 1, 0, 1); tap = 0; }      // a little early: sound takes longer to come out
        if (t >= NAME - 30 && hello != 0 && sounds != null) { if (t < NAME + 200) sounds.play(hello, loud, loud, 1, 0, 1); hello = 0; }
        if (t >= PAGE && !paged) { paged = true; post(page); }
        if (t >= END) { ended = true; post(this::skip); t = END; }
        draw(c, t, getWidth(), getHeight());
        postInvalidateOnAnimation();
    }

    // ---- small helpers ----

    private static float part(float t, float from, float to) { return Math.max(0, Math.min(1, (t - from) / (to - from))); }
    private static float soft(float x) { return x * x * x * (x * (6 * x - 15) + 10); }
    /** Starts and stops without a jerk, and is never fast in between. */
    private static float gentle(float x) { return .5f - .5f * (float) Math.cos(Math.PI * x); }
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
    // Wide open and seen from the front, nothing is slanted: then the parts are the plain shapes that a GPU draws many of at once, not a path each.
    private boolean flat;
    private float hold = -1; private int leave;     // TEMPORARY, to find what an emulator cannot draw
    private float px(float x) { return cx + x * s; }
    private float py(float y) { return cy - (y + up) * s; }

    private void box(Canvas c, boolean lid, float x, float y, float w, float h) {
        if (flat) { c.drawRect(px(x), py(y + h), px(x + w), py(y), paint); return; }
        path.rewind();
        spot(lid, x, y); path.moveTo(pt[0], pt[1]); spot(lid, x + w, y); path.lineTo(pt[0], pt[1]); spot(lid, x + w, y + h); path.lineTo(pt[0], pt[1]); spot(lid, x, y + h); path.lineTo(pt[0], pt[1]);
        path.close();
        c.drawPath(path, paint);
    }
    private void disc(Canvas c, boolean lid, float x, float y, float r) {
        if (flat) { c.drawCircle(px(x), py(y), r * s, paint); return; }
        path.rewind();
        for (int i = 0; i < 28; i++) { double a = Math.PI * i / 14; spot(lid, x + r * (float) Math.cos(a), y + r * (float) Math.sin(a)); if (i == 0) path.moveTo(pt[0], pt[1]); else path.lineTo(pt[0], pt[1]); }
        path.close();
        c.drawPath(path, paint);
    }

    private static final float TILE = .22f;
    private void round(Canvas c, boolean lid, float x, float y, float w, float h, float r) {
        if (flat) { c.drawRoundRect(px(x), py(y + h), px(x + w), py(y), r * s, r * s, paint); return; }
        plate(lid, x, lid ? y : -y - h, x + w, lid ? y + h : -y, 0, r, r); c.drawPath(path, paint);
    }
    private void oval(Canvas c, boolean lid, float x, float y, float rx, float ry) {
        if (flat) { c.drawOval(px(x - rx), py(y + ry), px(x + rx), py(y - ry), paint); return; }
        path.rewind();
        for (int i = 0; i < 24; i++) { double a = Math.PI * i / 12; spot(lid, x + rx * (float) Math.cos(a), y + ry * (float) Math.sin(a)); if (i == 0) path.moveTo(pt[0], pt[1]); else path.lineTo(pt[0], pt[1]); }
        path.close();
        c.drawPath(path, paint);
    }
    /** Words in points of size p; y: their upper edge. */
    private void write(Canvas c, boolean lid, String what, float x, float y, float p) {
        path.rewind();
        for (int n = 0; n < what.length(); n++, x += 4 * p) {
            int rows = POINTS[SIGNS.indexOf(what.charAt(n))];
            for (int i = 0; i < 15; i++) if ((rows >> 14 - i & 1) != 0) {
                float u = x + i % 3 * p, v = y - (i / 3 + 1) * p, e = p * 1.02f;
                spot(lid, u, v); path.moveTo(pt[0], pt[1]); spot(lid, u + e, v); path.lineTo(pt[0], pt[1]); spot(lid, u + e, v + e); path.lineTo(pt[0], pt[1]); spot(lid, u, v + e); path.lineTo(pt[0], pt[1]);
                path.close();
            }
        }
        c.drawPath(path, paint);
    }
    /** What stands for a game on its tile, h wide and high. */
    private void sign(Canvas c, boolean lid, float x, float y, float h, int which, float a) {
        switch (which) {
            case 0: colour(0xFFC4C8D4, a); round(c, lid, x, y, h, h, h * .2f); colour(0xFFDDE0E8, a); round(c, lid, x + h * .07f, y + h * .07f, h * .86f, h * .86f, h * .15f); break;
            case 1: colour(0xFF2A2F63, a); round(c, lid, x, y, h, h, h * .12f); colour(0xFFF2A65A, a); disc(c, lid, x + h / 2, y + h / 2, h * .28f); colour(0xFFFFFFFF, a); oval(c, lid, x + h / 2, y + h / 2, h * .43f, h * .05f); break;
            case 2: colour(0xFFE85D75, a); round(c, lid, x, y, h, h, h * .12f); colour(0xFFFFFFFF, a); lozenge(c, lid, x + h / 2, y + h / 2, h * .36f); colour(0xFFFFC2CC, a); lozenge(c, lid, x + h / 2, y + h / 2, h * .2f); break;
            case 3: colour(0xFFF7F7FA, a); box(c, lid, x, y, h, h); colour(0xFF3A3F4D, a); for (int i = 0; i < 16; i++) if ((i + i / 4) % 2 == 0) box(c, lid, x + i % 4 * h / 4, y + i / 4 * h / 4, h / 4, h / 4); break;
            case 4: colour(0xFF1DB39D, a); round(c, lid, x, y, h, h, h * .12f); bag(c, lid, x + h * .5f, y + h * .5f, h * .54f, false, a); break;
            case 5: { colour(0xFFFFE3EA, a); round(c, lid, x, y, h, h, h * .12f); colour(0xFFE23B5A, a); int[] rows = {0b0110110, 0b1111111, 0b1111111, 0b0111110, 0b0011100, 0b0001000}; float p = h * .11f;
                for (int r = 0; r < 6; r++) for (int i = 0; i < 7; i++) if ((rows[r] >> i & 1) != 0) box(c, lid, x + h * .115f + i * p, y + h * .74f - r * p, p * 1.03f, p * 1.03f); break; }
            default: art(c, lid, x, y, h, h, ART[which == 6 ? 1 : 0], a);
        }
    }
    /** A shopping bag, w wide, its middle at x and y; the letters only where they can be read. */
    private void bag(Canvas c, boolean lid, float x, float y, float w, boolean letters, float a) {
        float low = y - w * .67f, tall = w * .94f, top = low + tall, r = w * .23f, k = w * .085f, up = top + w * .15f;
        colour(0xFFFFFFFF, a);
        path.rewind();
        for (int i = 0; i <= 25; i++) {     // the handle: out over the top and back inside it
            boolean in = i > 12; double g = Math.PI * (in ? 25 - i : i) / 12; float q = in ? r - k : r;
            if (i == 0) { spot(lid, x + r, top - k); path.moveTo(pt[0], pt[1]); }
            spot(lid, x + q * (float) Math.cos(g), up + q * (float) Math.sin(g)); path.lineTo(pt[0], pt[1]);
            if (i == 12) { spot(lid, x - r, top - k); path.lineTo(pt[0], pt[1]); spot(lid, x - r + k, top - k); path.lineTo(pt[0], pt[1]); }
            if (i == 25) { spot(lid, x + r - k, top - k); path.lineTo(pt[0], pt[1]); }
        }
        path.close();
        c.drawPath(path, paint);
        round(c, lid, x - w * .5f, low, w, tall, w * .13f);
        if (!letters) return;
        colour(0xFF23222B, a); word(c, lid, RECOMP, x - w * .398f, low + w * .32f, w * .385f);
        colour(0xFF7B4FD6, a); word(c, lid, DS, x - w * .398f + w * .385f * 0.691f, low + w * .32f, w * .385f);
    }
    private void word(Canvas c, boolean lid, int[][] what, float x, float y, float size) {
        path.rewind();
        for (int[] o : what) {
            for (int i = 0; i < o.length; i += 2) { spot(lid, x + o[i] * size / 1000, y + o[i + 1] * size / 1000); if (i == 0) path.moveTo(pt[0], pt[1]); else path.lineTo(pt[0], pt[1]); }
            path.close();
        }
        c.drawPath(path, paint);
    }
    private void lozenge(Canvas c, boolean lid, float x, float y, float r) {
        path.rewind();
        spot(lid, x, y - r); path.moveTo(pt[0], pt[1]); spot(lid, x + r, y); path.lineTo(pt[0], pt[1]); spot(lid, x, y + r); path.lineTo(pt[0], pt[1]); spot(lid, x - r, y); path.lineTo(pt[0], pt[1]);
        path.close();
        c.drawPath(path, paint);
    }

    // ---- the picture ----

    void draw(Canvas c, float t, float w, float h) {
        colour(back, 1 - soft(part(t, PAGE, PAGE + 750)));
        c.drawRect(0, 0, w, h, paint);
        float open = soft(part(t, OPEN, OPENED)), merge = gentle(part(t, MERGE, FLY + 260));
        pose(open, (float) Math.sin(Math.PI * part(t, OPEN - 60, OPENED + 40)));
        s = mix(small, Math.min(full, h * .4f), open);
        cx = w / 2; cy = h / 2 - 26 * dp * open; up = (GAP + HIGH / 2) * (1 - open);
        if (merge > 0) { mark(c, t, merge, w, h); return; }
        body(c, t, open);
        stylus(c, t, 1);
        mx = cx; my = cy;
        name(c, t, cy + s * (GAP + HIGH) + 46 * dp, w);
    }

    /** open: 0 to 1; lean: how far one looks at it from above. */
    private void pose(float open, float lean) {
        double fold = Math.PI * open, tilt = Math.toRadians(30) * lean;
        foldS = (float) Math.sin(fold); foldC = (float) Math.cos(fold); tiltS = (float) Math.sin(tilt); tiltC = (float) Math.cos(tilt);
        flat = Math.abs(foldS) < 1e-4f && Math.abs(tiltS) < 1e-4f && foldC < 0;
    }
    private void body(Canvas c, float t, float open) {

        // the lower half
        if (!flat) for (int i = 0; i < 6; i++) { colour(BASE_DARK, 1); plate(false, -1, GAP, 1, GAP + HIGH, -THICK * (1 - i / 6f), .05f, .17f); c.drawPath(path, paint); }
        base(c);
        if (open > 0 && (leave & 1) == 0) lower(c, t, 1);

        // the lid: which side of it is seen?
        boolean inside = foldS * tiltS - foldC * tiltC > .02f;
        if (!inside && open > .02f) hinge(c, 1);
        if (!flat) for (int i = 0; i <= 6; i++) { colour(LID_DARK, 1); plate(true, -1, GAP, 1, GAP + HIGH, inside ? -THICK * (1 - i / 6f) : -THICK * i / 6f, .05f, .17f); c.drawPath(path, paint); }
        float light = Math.abs(foldS * tiltS - foldC * tiltC);           // seen from its edge it is darker
        colour(blend(LID_DARK, LID, .35f + .65f * light), 1);
        plate(true, -1, GAP, 1, GAP + HIGH, inside ? 0 : -THICK, .05f, .17f); c.drawPath(path, paint);
        if (inside) { if ((leave & 2) == 0) upper(c, t, 1); }
        else {          // the mark on the closed lid
            colour(0xFFC9B2FF, 1);
            float m = GAP + HIGH / 2;
            plate(c, true, -.13f, m - .13f, .13f, m - .015f, -THICK, .03f); plate(c, true, -.13f, m + .015f, .13f, m + .13f, -THICK, .03f);
        }
        if (inside) hinge(c, 1);
    }

    /** The app's name, letter after letter; base: what it stands on until it goes to its place. */
    private void name(Canvas c, float t, float base, float w) {
        if (t < NAME) return;
        // on the way it goes from under the mark to beside it: first across, then up, so that it never runs into it
        float fly = part(t, FLY, LAND), k = gentle(fly), kx = gentle(part(fly, 0, .62f)), ky = gentle(part(fly, .4f, 1)), size = letters.getTextSize(), left = (w - letters.measureText(NAMES[0]) - letters.measureText(NAMES[1])) / 2;
        float next = 0, was = 0;                // where the first part ends, and where its place is
        int nth = 0;
        for (int i = 0; i < 2; i++) {
            float x = left - cx, y = base - cy, scale = 1;
            left += letters.measureText(NAMES[i]);
            if (target[1 + i] instanceof android.widget.TextView && target[1 + i].getWidth() > 0) {
                android.widget.TextView v = (android.widget.TextView) target[1 + i];
                int[] a = new int[2], b = new int[2];
                v.getLocationInWindow(a); getLocationInWindow(b);
                float to = a[0] - b[0] - ex, end = v.getTextSize() / size;
                x = i == 0 ? mix(x, to, kx) : next + (to - was) * k;         // the second part stays at the first one's end
                was = to + letters.measureText(NAMES[i]) * end; y = mix(y, a[1] - b[1] + v.getBaseline() - ey, ky); scale = mix(1, v.getTextSize() / size, k);
            }
            next = x + letters.measureText(NAMES[i]) * scale;
            int id = c.save();
            c.translate(mx + x, my + y); c.scale(scale, scale);
            for (int n = 0; n < NAMES[i].length(); n++, nth++) {
                float in = part(t, NAME + 45 * nth, NAME + 45 * nth + 420);
                letters.setColor(Math.round(255 * in) << 24 | ink[i] & 0xFFFFFF);
                c.drawText(NAMES[i].substring(n, n + 1), letters.measureText(NAMES[i].substring(0, n)), 14 * dp * (1 - out(in)), letters);
            }
            c.restoreToCount(id);
        }
    }

    private void hinge(Canvas c, float alpha) {
        colour(blend(LID_DARK, INK, .35f), alpha);
        path.rewind();
        at(false, -.62f, .045f, .02f); path.moveTo(pt[0], pt[1]); at(false, .62f, .045f, .02f); path.lineTo(pt[0], pt[1]); at(false, .62f, -.045f, .02f); path.lineTo(pt[0], pt[1]); at(false, -.62f, -.045f, .02f); path.lineTo(pt[0], pt[1]);
        path.close();
        c.drawPath(path, paint);
    }
    /** The lower half's front: black, with a rim so that it stands out from a dark page. */
    private void base(Canvas c) {
        colour(RIM, 1); plate(false, -1, GAP, 1, GAP + HIGH, 0, .05f, .17f); c.drawPath(path, paint);
        colour(BASE, 1); plate(false, -.98f, GAP + .02f, .98f, GAP + HIGH - .02f, 0, .035f, .15f); c.drawPath(path, paint);
    }
    private void upper(Canvas c, float t, float alpha) {
        colour(INK, alpha); plate(c, true, -SX - .05f, S0 - .05f, SX + .05f, S1 + .05f, 0, .05f);
        for (int side = -1; side <= 1; side += 2) for (int i = 0; i < 6; i++) { colour(LID_DARK, alpha); disc(c, true, side * (.74f + .1f * (i % 2)), .43f + .1f * (i / 2), .022f); }
        float lit = part(t, LIT, LIT + 200) * alpha, change = part(t, TAP + 70, TAP + 290) * lit;
        if (lit <= 0) return;
        // the menu's own picture: pale, with a pattern, and a few of the games' signs passing by
        if (change < lit) {
            colour(0xFFE9EAF0, lit); box(c, true, -SX, S0, 2 * SX, S1 - S0);
            colour(0xFFDDDFE7, lit); for (int i = 0; i < 15; i++) round(c, true, -.5f + i % 5 * .204f, .16f + i / 5 * .222f, .184f, .2f, .05f);
            for (int i = 0; i < 4; i++) { float x = -.40f + i * .215f, y = .46f + .014f * (float) Math.sin(t / 260 + i); colour(0xFFFFFFFF, lit); round(c, true, x - .012f, y - .012f, .154f, .154f, .035f); sign(c, true, x, y, .13f, i + 1, lit); }
        }
        if (change > 0) {       // the app's
            at(true, 0, S1, 0); float y0 = pt[1]; at(true, 0, S0, 0);
            paint.setShader(new LinearGradient(0, y0, 0, pt[1], new int[]{0xFF22BFA6, 0xFF149482}, new float[]{0, 1}, Shader.TileMode.CLAMP)); paint.setAlpha(Math.round(255 * change));
            box(c, true, -SX, S0, 2 * SX, S1 - S0);
            paint.setShader(null);
            // its sign, a bag, jumps up a little too large and settles
            float u = part(t, TAP + 90, TAP + 560), v = u - 1, size = u <= 0 ? 0 : 1 + 2.4f * v * v * v + 1.4f * v * v;
            if (size > 0) bag(c, true, 0, .478f + .006f * (float) Math.sin(t / 330), .44f * size, true, change);
        }
        // the line on top: how strong the signal is, the time, the battery
        colour(blend(0xFFF7F8FB, 0xFF47CDB8, change / lit), .9f * lit); box(c, true, -SX, .845f, 2 * SX, S1 - .845f);
        int dark = blend(0xFF5D6272, 0xFFFFFFFF, change / lit);
        colour(0xFF35A7E8, lit); for (int i = 0; i < 4; i++) box(c, true, -.495f + i * .02f, .858f, .013f, .014f + i * .011f);
        round(c, true, -.40f, .858f, .19f, .045f, .012f);
        colour(dark, lit); write(c, true, "12:31", .22f, .904f, .0085f);
        round(c, true, .405f, .86f, .085f, .042f, .008f); box(c, true, .49f, .872f, .01f, .018f);
        colour(0xFF43C6F0, lit); box(c, true, .413f, .868f, .055f, .026f);
    }

    private void lower(Canvas c, float t, float alpha) {
        colour(INK, alpha); plate(c, false, -SX - .05f, S0 - .05f, SX + .05f, S1 + .05f, 0, .05f);
        colour(KEYS, alpha);
        plate(c, false, -.86f, .50f, -.68f, .56f, 0, .015f); plate(c, false, -.80f, .44f, -.74f, .62f, 0, .015f);
        for (int i = 0; i < 4; i++) disc(c, false, .77f + (i == 0 ? -.085f : i == 1 ? .085f : 0), -.53f + (i == 2 ? -.085f : i == 3 ? .085f : 0), .04f);
        float lit = part(t, LIT + 60, LIT + 260) * alpha;
        if (lit <= 0) return;
        float tapped = part(t, TAP, TAP + 150), a = lit;
        colour(blend(0xFFD9DCE5, 0xFFC4D9F3, tapped), a); box(c, false, -SX, -S1, 2 * SX, S1 - S0);
        colour(blend(0xFFF3F4F8, 0xFF9CC6EF, tapped), a); box(c, false, -SX, -.245f, 2 * SX, .105f);
        int[] small = {0xFF8C93A6, 0xFFF0B429, 0xFFEE7A2E, 0xFF27B08B, 0xFF3C7FDB, 0xFF6CBF45};
        for (int i = 0; i < 6; i++) { colour(0xFFFFFFFF, a); round(c, false, -.485f + i * .15f, -.232f, .08f, .08f, .025f); colour(small[i], a); round(c, false, -.472f + i * .15f, -.219f, .054f, .054f, i % 2 == 0 ? .027f : .012f); }
        colour(0xFF8C93A6, a); for (int i = 0; i < 4; i++) box(c, false, .435f + i % 2 * .028f, -.21f + i / 2 * .028f, .02f, .02f);
        colour(blend(0xFFEEF0F5, 0xFFE4EEFA, tapped), a); round(c, false, -.5f, -.785f, 1.02f, .525f, .03f);
        int[] games = {0, 1, 2, 3, 5, 4, 6, 7};
        for (int i = 0; i < 8; i++) {
            float x = -.465f + i % 4 * .275f, y = i < 4 ? -.51f : -.76f, w = Math.min(TILE, SX - x);
            colour(0xFFB6BBC9, a); round(c, false, x, y - .012f, w, TILE, .045f);
            colour(0xFFFFFFFF, a); round(c, false, x, y, w, TILE, .045f);
            if (w == TILE) sign(c, false, x + .033f, y + .033f, TILE - .066f, games[i], a);
            else { colour(games[i] == 3 ? 0xFF3A3F4D : 0xFF7A4BB0, a); box(c, false, x + .033f, y + .033f, w - .033f, TILE - .066f); }
        }
        // what is chosen: at first an empty place, then the one that was tapped
        float cx0 = tapped == 0 ? -.465f : -.19f, cy0 = tapped == 0 ? -.51f : -.76f, off = tapped == 0 ? .016f + .005f * (float) Math.sin(t / 130) : .016f + .03f * (1 - out(part(t, TAP, TAP + 260)));
        colour(tapped == 0 ? 0xFF2CC79C : 0xFFF5C518, a);
        for (int i = 0; i < 4; i++) {
            boolean right = i % 2 == 1, top = i / 2 == 1;
            float x = right ? cx0 + TILE + off : cx0 - off, y = top ? cy0 + TILE + off : cy0 - off;
            box(c, false, right ? x - .06f : x, top ? y - .02f : y, .06f, .02f); box(c, false, right ? x - .02f : x, top ? y - .06f : y, .02f, .06f);
        }
        colour(blend(0xFFC5CAD6, 0xFF2F78D6, tapped), a); box(c, false, -SX, -S1, 2 * SX, .115f);
        colour(blend(0xFFDFE2EA, 0xFF5E9BE8, tapped), a); box(c, false, -SX, -S1 + .107f, 2 * SX, .008f);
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

    private void stylus(Canvas c, float t, float shown) {
        float come = out(part(t, PEN, PEN + 300)), raise = gentle(part(t, TAP - 300, TAP - 80)), down = part(t, TAP - 80, TAP);
        // it draws back a little, strikes, springs off at once and goes back to where it was
        float lift = out(part(t, LIFT, LIFT + 420));          // one movement, fastest as it leaves the screen
        float alpha = part(t, PEN, PEN + 160) * shown;
        if (alpha <= 0 || (leave & 4) != 0) return;
        float high = (.2f + .05f * raise) * (1 - down * down) + .5f * (1 - come) + .2f * lift + .25f * gentle(part(t, MERGE, SHUT));         // over the screen, and away from it before the lid shuts
        at(false, TIP_X, TIP_Y, 0);
        float x = pt[0], y = pt[1];
        for (int k = 0; k < 2; k++) {           // its shadow, then itself
            int id = c.save();
            if (k == 0) c.translate(x + s * (.02f + high * .75f), y + s * (.02f + high * .1f)); else c.translate(x + s * high * .55f, y - s * high * .75f);
            c.rotate(k == 0 ? 40 : 32);
            float l = LONG * s, r = WIDE * s / 2;
            if (k == 0) { colour(0xFF000000, .28f * alpha * (1 - Math.min(1, high))); shaft(c, l, r, 0); }
            else {
                if ((leave & 8) != 0) { colour(EDGE, alpha); paint.setStyle(Paint.Style.STROKE); paint.setStrokeWidth(s * .022f); shaft(c, l, r, 0); paint.setStyle(Paint.Style.FILL); } else if ((leave & 16) != 0) {
                paint.setShader(new LinearGradient(-r, 0, r, 0, new int[]{0xFF2B2A32, 0xFF5B5966, STICK, 0xFF0C0B0E}, new float[]{0, .3f, .6f, 1}, Shader.TileMode.CLAMP));
                paint.setAlpha(Math.round(255 * alpha)); shaft(c, l, r, 0);
                paint.setShader(null);
                } else {
                colour(EDGE, alpha); shaft(c, l, r, s * .011f);         // its bright edge: the same shape, a little larger
                colour(STICK, alpha); shaft(c, l, r, 0);
                for (int i = 0; i < SHEEN.length; i++) { colour(SHEEN[i], alpha); c.drawRect(r * (i * 2f / SHEEN.length - 1), -l * .984f, r, -l * .16f, paint); }     // the light along it
                colour(SHEEN[3], alpha);                                 // and on the cone
                path.rewind(); path.moveTo(-r * .55f, -l * .161f); path.lineTo(-r * .15f, -l * .161f); path.lineTo(-r * .08f, -l * .038f); path.lineTo(-r * .28f, -l * .038f); path.close(); c.drawPath(path, paint);
                }
                colour(EDGE, alpha); quad(c, -r * 1.15f, -l * .965f, -r * .75f, -l * .875f);        // the slit beside the clip
            }
            c.restoreToCount(id);
        }
    }
    /** Upright, its tip at 0, 0: a small nub, a cone, the shaft, and a head that is wider on one side, where the clip is. */
    private void shaft(Canvas c, float l, float r, float e) {       // e: larger by this all around
        float w = r + e;
        path.rewind();
        path.moveTo(-r * .3f - e, -l * .008f + e * .5f); path.lineTo(-r * .12f - e * .6f, e); path.lineTo(r * .12f + e * .6f, e); path.lineTo(r * .3f + e, -l * .008f + e * .5f); path.lineTo(r * .3f + e, -l * .032f); path.lineTo(r * .52f + e, -l * .036f); path.lineTo(w, -l * .16f); path.lineTo(w, -l * .985f - e * .5f); path.lineTo(r * .75f + e * .5f, -l - e);
        path.lineTo(-r * .9f, -l - e);
        for (int i = 1; i <= 6; i++) { double a = Math.PI / 12 * i; path.lineTo(-r * .9f - (1.7f * r + e) * (float) Math.sin(a), -l * .945f - (.055f * l + e) * (float) Math.cos(a)); }
        path.lineTo(-r * 2.6f - e, -l * .868f + e * .6f); path.lineTo(-r * 2.4f - e * .4f, -l * .86f + e); path.lineTo(-w, -l * .86f + e); path.lineTo(-w, -l * .16f); path.lineTo(-r * .52f - e, -l * .036f); path.lineTo(-r * .3f - e, -l * .032f);
        path.close();
        c.drawPath(path, paint);
    }
    /** From the left edge of the shaft to the right one. */
    private static final int[] SHEEN = {0xFF2F2E37, 0xFF3E3C47, 0xFF4E4C58, 0xFF595764, 0xFF464450, 0xFF312F39, 0xFF1F1E25, 0xFF17161B, 0xFF121116, 0xFF0D0C10};
    private void quad(Canvas c, float a, float b, float x, float y) { path.rewind(); path.moveTo(a, b); path.lineTo(x, b); path.lineTo(x, y); path.lineTo(a, y); path.close(); c.drawPath(path, paint); }

    /** The handheld becomes small, flies to its place, and on the way turns into the mark (res/drawable/mark.xml): the same shape, 32 wide, drawn for that size. */
    private void mark(Canvas c, float t, float merge, float w, float h) {
        float fly = part(t, FLY, LAND), side = .85f * s, x = cx, y = cy, big = s, under = mix(cy + s * (GAP + HIGH) + 46 * dp, cy + side * .48f + 46 * dp, merge);
        View v = target[0];
        if (v != null && v.getWidth() > 0) {
            int[] a = new int[2], b = new int[2];
            v.getLocationInWindow(a); getLocationInWindow(b);
            float k = gentle(fly);
            ex = a[0] - b[0] + v.getWidth() / 2f; ey = a[1] - b[1] + v.getHeight() / 2f;
            x = mix(x, ex, k); y = mix(y, ey, gentle((float) Math.pow(fly, .88)));        // up a little sooner than across: a curve
            side = mix(side, Math.min(v.getWidth(), v.getHeight()), k);
        }
        mx = x; my = y;
        name(c, t, under, w);
        cx = x; cy = y; s = mix(big, side * 13.6f / 32, merge);
        // the lid shuts on the way, seen a little from above, and the stylus is gone before: res/drawable/mark.xml is this, from the same numbers
        float open = 1 - gentle(part(t, SHUT, SHUT + 760)), swing = (float) Math.sin(Math.PI * open);
        pose(open, swing + LEAN * (1 - open) * (1 - swing));
        up = (GAP + HIGH / 2) * (1 - open);
        body(c, t, open);
        stylus(c, t, 1 - part(t, MERGE + 60, SHUT));
    }
}
