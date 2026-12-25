package dev.recompds;

import android.app.Dialog;
import android.view.Gravity;
import android.view.View;
import android.view.Window;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import java.util.function.IntConsumer;

/** A panel that comes in from the side (from below on a narrow display) with things to do, or a list to choose from. */
final class Sheet {
    private final Look look;
    private final Dialog dialog;
    private final LinearLayout list, panel;
    private View first;

    /** art: beside the title, or null. */
    Sheet(Look look, String title, String more, View art) {
        this.look = look;
        dialog = new Dialog(look.c, R.style.Sheet);
        panel = look.column();
        panel.setBackground(look.shape(look.dark ? 0xFF171C24 : 0xFFFFFFFF, 24));
        panel.setClipToOutline(true);
        LinearLayout head = look.row();
        head.setPadding(look.dp(20), look.dp(18), look.dp(20), look.dp(12));
        if (art != null) { LinearLayout.LayoutParams p = look.square(52, 0); p.rightMargin = look.dp(14); head.addView(art, p); }
        LinearLayout words = look.column();
        android.widget.TextView t = look.title(title, 18);
        t.setMaxLines(2); t.setEllipsize(android.text.TextUtils.TruncateAt.END);
        words.addView(t);
        if (more != null && !more.isEmpty()) words.addView(look.text(more, 13, look.quiet, false), look.below(5));
        head.addView(words, Look.share());
        panel.addView(head);
        list = look.column();
        list.setPadding(look.dp(8), 0, look.dp(8), look.dp(12));
        ScrollView s = Look.still(new ScrollView(look.c));
        s.setVerticalScrollBarEnabled(false);
        s.setVerticalFadingEdgeEnabled(true); s.setFadingEdgeLength(look.dp(24));
        s.addView(list);
        panel.addView(s, new LinearLayout.LayoutParams(-1, -2, 1));
    }
    private boolean broad() { return look.c.getResources().getConfiguration().screenWidthDp >= 560; }

    Sheet item(int icon, String name, String note, Runnable run) { return add(look.item(icon, name, note, look.text, null, () -> { dialog.dismiss(); run.run(); })); }
    /** For what cannot be undone. */
    Sheet danger(int icon, String name, String note, Runnable run) { return add(look.item(icon, name, note, look.dark ? Look.RED : 0xFFC0392F, null, () -> { dialog.dismiss(); run.run(); })); }
    private Sheet add(View v) { list.addView(v, look.below(list.getChildCount() == 0 ? 0 : 2)); return this; }

    /** One of several; now: the one that is on, or -1. */
    Sheet choice(String[] names, int now, IntConsumer pick) {
        for (int i = 0; i < names.length; i++) {
            int n = i;
            View on = i == now ? look.icon(R.drawable.ic_check, look.accent) : null;
            if (on != null) on.setLayoutParams(look.square(20, 10));
            View v = look.item(0, names[i], null, i == now ? look.accent : look.text, on, () -> { dialog.dismiss(); pick.accept(n); });
            if (i == now) first = v;
            add(v);
        }
        return this;
    }

    void show() {
        android.widget.FrameLayout room = new android.widget.FrameLayout(look.c);
        int m = look.dp(12);
        room.setPadding(broad() ? 0 : m, m, m, m);
        room.addView(panel, new android.widget.FrameLayout.LayoutParams(-1, -2, Gravity.CENTER));       // as high as it needs, up to all there is
        panel.setClickable(true); panel.setFocusable(false);
        room.setOnClickListener(v -> dialog.dismiss());
        room.setFocusable(false);
        dialog.setContentView(room);
        dialog.setCanceledOnTouchOutside(true);
        dialog.setOnKeyListener((d, code, e) -> { int k = Look.plain(code); return k != code && ((Dialog) d).dispatchKeyEvent(Look.as(k, e)); });
        Window w = dialog.getWindow();
        w.setGravity(broad() ? Gravity.END : Gravity.BOTTOM);
        w.setWindowAnimations(broad() ? R.style.SheetSide : R.style.SheetBelow);
        w.setLayout(broad() ? look.dp(348) : -1, broad() ? -1 : -2);
        dialog.show();
        look.bare(w);
        for (int i = 0; i < list.getChildCount(); i++) { View v = list.getChildAt(i); v.setAlpha(0); v.setTranslationX(look.dp(24)); v.animate().alpha(1).translationX(0).setStartDelay(60 + Math.min(i, 12) * 18L).setDuration(260).setInterpolator(Look.OUT); }
        if (!Look.focus(first)) Look.first(list);
    }
}
