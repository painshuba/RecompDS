package dev.recompds;

import android.graphics.Bitmap;
import android.graphics.drawable.GradientDrawable;
import android.widget.FrameLayout;
import android.widget.ImageView;
import java.io.File;

/** What lies behind a page: a game's picture far out of focus, and from one game to the next a soft change. */
final class Ambient extends FrameLayout {
    private final ImageView[] v = new ImageView[2];
    private int front;
    private String now = "";

    Ambient(Look look) {
        super(look.c);
        for (int i = 0; i < 2; i++) { v[i] = new ImageView(look.c); v[i].setScaleType(ImageView.ScaleType.CENTER_CROP); v[i].setAlpha(0f); addView(v[i], new LayoutParams(-1, -1)); }
        int b = look.back & 0xFFFFFF;
        setBackgroundColor(look.back);
        // the page's colour over it, more of it further down, so that words are easy to read on any picture
        setForeground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM, look.dark ? new int[]{0x90000000 | b, 0xC8000000 | b, 0xF4000000 | b} : new int[]{0xA8000000 | b, 0xD8000000 | b, 0xF8000000 | b}));
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);
    }

    /** art: may be null; then it is only the colour. */
    void to(File art, int colour) {
        String key = art != null ? art.getPath() + art.lastModified() : "" + colour;
        if (key.equals(now)) return;
        now = key;
        if (art == null) { change(Bitmap.createBitmap(new int[]{colour}, 1, 1, Bitmap.Config.ARGB_8888)); return; }
        Covers.soft(art, b -> { if (key.equals(now)) change(b); });
    }
    private void change(Bitmap b) {
        ImageView in = v[1 - front], out = v[front];
        front = 1 - front;
        in.animate().cancel(); out.animate().cancel();
        in.setImageBitmap(b);
        in.bringToFront();
        in.setAlpha(0f);
        in.animate().alpha(1).setDuration(500).withEndAction(() -> out.setAlpha(0f));
    }
}
