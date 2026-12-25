package dev.recompds;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.View;

/** Something is going on, for as long as it takes. */
final class LoadingBar extends View {
    private final Look look;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final long start = android.os.SystemClock.uptimeMillis();
    LoadingBar(Look look) { super(look.c); this.look = look; }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight(), r = h / 2, t = (android.os.SystemClock.uptimeMillis() - start) % 1300 / 1300f, e = t * t * (3 - 2 * t);
        paint.setColor(0x26FFFFFF);
        c.drawRoundRect(0, 0, w, h, r, r, paint);
        float a = Math.max(0, w * (e * 1.4f - .4f)), b = Math.min(w, w * e * 1.4f);
        paint.setColor(0xFF5FDDBE);
        if (b > a) c.drawRoundRect(a, 0, Math.max(b, a + h), h, r, r, paint);
        postInvalidateOnAnimation();
    }
}
