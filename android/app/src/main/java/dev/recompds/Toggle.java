package dev.recompds;

import android.animation.ArgbEvaluator;
import android.animation.ValueAnimator;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.View;

/** A switch. It only shows: the row it is in is what one presses. */
final class Toggle extends View {
    private final Look look;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final ArgbEvaluator mix = new ArgbEvaluator();
    private float at;
    private ValueAnimator run;

    Toggle(Look look, boolean on) { super(look.c); this.look = look; at = on ? 1 : 0; }

    void set(boolean on) {
        if (run != null) run.cancel();
        run = ValueAnimator.ofFloat(at, on ? 1 : 0).setDuration(180);
        run.setInterpolator(Look.OUT);
        run.addUpdateListener(a -> { at = (Float) a.getAnimatedValue(); invalidate(); });
        run.start();
    }

    @Override protected void onMeasure(int w, int h) { setMeasuredDimension(look.dp(44), look.dp(26)); }
    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight(), r = h / 2, k = r - look.dp(4);
        paint.setColor((Integer) mix.evaluate(at, look.raised, look.accent));
        c.drawRoundRect(0, 0, w, h, r, r, paint);
        paint.setColor((Integer) mix.evaluate(at, look.quiet, look.onAccent));
        float x = r + (w - h) * at;
        c.drawCircle(x, r, k, paint);
    }
}
