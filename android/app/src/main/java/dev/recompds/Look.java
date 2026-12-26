package dev.recompds;

import android.app.AlertDialog;
import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

/** The colours, the type, the motion and the few shapes all pages are made of. What the buttons act on has a light ring and stands out a little. */
final class Look {
    final Context c;
    final boolean dark;
    final int back, card, raised, line, text, quiet, accent, onAccent, ring, violet;      // violet: the DS in the name
    private final float density;

    Look(Context c, String theme) {
        this.c = c;
        density = c.getResources().getDisplayMetrics().density;
        dark = theme.equals("dark") || (!theme.equals("light") && (c.getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK) != Configuration.UI_MODE_NIGHT_NO);
        back = dark ? 0xFF0F0E13 : 0xFFF4F3F7; card = dark ? 0xFF19181F : 0xFFFFFFFF; raised = dark ? 0xFF292731 : 0xFFE6E4EC; line = dark ? 0x14FFFFFF : 0x14000000;
        violet = dark ? 0xFFA581F2 : 0xFF6B3FC4;
        text = dark ? 0xFFF1F0F5 : 0xFF17161B; quiet = dark ? 0xFF9694A2 : 0xFF5E5B6A; accent = dark ? 0xFF70BA4B : 0xFF3A7A1F; onAccent = dark ? 0xFF0C1A05 : 0xFFFFFFFF; ring = dark ? 0xFFF6F5FA : 0xFF1E1C24;
    }
    static final int AMBER = 0xFFF2B84B, RED = 0xFFF0716B, FILTER = 0xFFE23B30;       // FILTER: which of the games are shown

    private static Typeface plain, medium, strong;
    /** 0 for running text, 1 for names and values, 2 for titles. */
    Typeface font(int weight) {
        if (plain == null) { plain = c.getResources().getFont(R.font.rubik); medium = c.getResources().getFont(R.font.rubik_medium); strong = c.getResources().getFont(R.font.rubik_semibold); }
        return weight == 0 ? plain : weight == 1 ? medium : strong;
    }

    // ---- motion: short, and only where something changes. Android leaves it out when the player turned animations off ----

    static final android.view.animation.Interpolator OUT = new android.view.animation.PathInterpolator(.2f, .8f, .2f, 1);

    /** Comes up into its place; the later in a row, the later it starts. */
    void enter(View v, int nth) {
        v.setAlpha(0); v.setTranslationY(dp(16));
        v.animate().alpha(1).translationY(0).setStartDelay(Math.min(nth, 14) * 24L).setDuration(320).setInterpolator(OUT).withEndAction(() -> v.animate().setStartDelay(0));
    }
    private static android.animation.Animator scaled(View v, float to, float z, long ms) {
        android.animation.ObjectAnimator a = android.animation.ObjectAnimator.ofPropertyValuesHolder(v, android.animation.PropertyValuesHolder.ofFloat(View.SCALE_X, to), android.animation.PropertyValuesHolder.ofFloat(View.SCALE_Y, to), android.animation.PropertyValuesHolder.ofFloat(View.TRANSLATION_Z, z));
        a.setDuration(ms);
        a.setInterpolator(OUT);
        return a;
    }

    int dp(float v) { return Math.round(v * density); }

    GradientDrawable shape(int colour, float radius) { GradientDrawable d = new GradientDrawable(); d.setColor(colour); d.setCornerRadius(dp(radius)); return d; }

    /** The ring is drawn over a view while it has the focus. What has it keeps it when the screen is touched, so that the next press of a button counts. */
    void ring(View v, float radius) { ring(v, radius, 1, null); }
    /** lift: how much larger it is with the focus. focus: told when it comes and goes. */
    void ring(View v, float radius, float lift, java.util.function.Consumer<Boolean> focus) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(0);
        d.setCornerRadius(dp(radius));
        d.setStroke(dp(2.5f), ring);
        StateListDrawable s = new StateListDrawable();
        s.addState(new int[]{android.R.attr.state_focused}, d);
        s.setEnterFadeDuration(90); s.setExitFadeDuration(140);
        v.setForeground(s);
        android.animation.StateListAnimator m = new android.animation.StateListAnimator();
        m.addState(new int[]{android.R.attr.state_pressed}, scaled(v, .97f, 0, 90));
        m.addState(new int[]{android.R.attr.state_focused}, scaled(v, lift, lift > 1 ? dp(8) : 0, 200));
        m.addState(new int[0], scaled(v, 1, 0, 200));
        v.setStateListAnimator(m);
        v.setDefaultFocusHighlightEnabled(false);
        v.setFocusable(true);
        v.setClickable(true);
        v.setOnFocusChangeListener((x, on) -> { x.setFocusableInTouchMode(on); if (focus != null) focus.accept(on); });       // only this one: others would take a first tap for themselves
    }

    /** Puts the ring on a view, also while Android takes the player for one who touches: it would keep the first press of a button for itself. */
    static boolean focus(View v) {
        if (v == null || !v.isFocusable()) return false;
        v.setFocusableInTouchMode(true);
        if (v.requestFocus()) return true;
        v.setFocusableInTouchMode(false);
        return false;
    }
    /** The ring on the first thing of a page. Asked itself, a page that is not laid out yet gives the focus to its scroll view. */
    static boolean first(View v) {
        if (v.getVisibility() != View.VISIBLE) return false;
        if (v instanceof SettingsView && focus(((SettingsView) v).here)) return true;
        if (!(v instanceof ViewGroup)) return focus(v);
        ViewGroup g = (ViewGroup) v;
        if (!scrolls(g) && g.isClickable() && focus(g)) return true;
        for (int i = 0; i < g.getChildCount(); i++) if (first(g.getChildAt(i))) return true;
        return false;
    }
    private static boolean scrolls(View v) { return v instanceof android.widget.ScrollView || v instanceof android.widget.HorizontalScrollView; }
    /** A scroll view that never takes the ring itself. */
    static <T extends View> T still(T scroll) { scroll.setFocusable(false); return scroll; }

    TextView text(String s, float size, int colour, boolean strong) {
        TextView t = new TextView(c);
        t.setText(s);
        t.setTextSize(size);
        t.setTextColor(colour);
        t.setTypeface(font(strong ? 1 : 0));
        t.setIncludeFontPadding(false);
        return t;
    }
    TextView title(String s, float size) { TextView t = text(s, size, text, true); t.setTypeface(font(2)); t.setLetterSpacing(-.01f); return t; }
    TextView oneLine(TextView t) { t.setMaxLines(1); t.setEllipsize(TextUtils.TruncateAt.END); return t; }

    TextView pill(String s, boolean chosen, Runnable tapped) {
        TextView t = text(s, 14, chosen ? onAccent : text, true);
        t.setMaxLines(1);
        t.setGravity(Gravity.CENTER);
        t.setPadding(dp(16), 0, dp(16), 0);
        t.setMinimumHeight(dp(38));
        t.setBackground(shape(chosen ? accent : raised, 19));
        ring(t, 19);
        t.setOnClickListener(v -> tapped.run());
        return t;
    }
    /** One of those that say which games are shown. */
    TextView filter(String s, boolean chosen, Runnable tapped) { TextView t = pill(s, chosen, tapped); if (chosen) { t.setBackground(shape(FILTER, 19)); t.setTextColor(0xFFFFFFFF); } return t; }
    TextView pill(int icon, String s, boolean chosen, Runnable tapped) {
        TextView t = pill(s, chosen, tapped);
        android.graphics.drawable.Drawable d = drawable(icon, t.getCurrentTextColor());
        d.setBounds(0, 0, dp(18), dp(18));
        t.setCompoundDrawablesRelative(d, null, null, null);
        t.setCompoundDrawablePadding(dp(8));
        t.setPadding(dp(14), 0, dp(18), 0);
        return t;
    }

    android.graphics.drawable.Drawable drawable(int icon, int colour) { android.graphics.drawable.Drawable d = c.getDrawable(icon).mutate(); d.setTint(colour); return d; }
    ImageView icon(int icon, int colour) { ImageView v = new ImageView(c); v.setImageDrawable(drawable(icon, colour)); return v; }
    /** A button that is only a sign; what it does is said to who can't see it, and to who holds it. */
    ImageView button(int icon, String what, Runnable tapped) {
        ImageView v = icon(icon, text);
        v.setPadding(dp(10), dp(10), dp(10), dp(10));
        v.setBackground(shape(dark ? 0x14FFFFFF : 0x0F000000, 14));
        v.setContentDescription(what);
        v.setTooltipText(what);
        ring(v, 14);
        v.setOnClickListener(x -> tapped.run());
        return v;
    }
    /** The same without a plate, for a row of them. */
    ImageView sign(int icon, String what, Runnable tapped) { ImageView v = button(icon, what, tapped); v.setBackground(null); v.setImageDrawable(drawable(icon, dark ? 0xFFC4C2CC : quiet)); return v; }
    LinearLayout.LayoutParams square(float side, float left) { LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(dp(side), dp(side)); p.leftMargin = dp(left); return p; }

    /** One line of a menu: a sign, what it does, and maybe more about it and something at its end. */
    LinearLayout item(int icon, String name, String note, int colour, View end, Runnable run) {
        LinearLayout r = row();
        r.setMinimumHeight(dp(44));
        r.setPadding(dp(12), dp(6), dp(12), dp(6));
        ring(r, 12);
        if (icon != 0) r.addView(icon(icon, colour == text ? quiet : colour), square(20, 0));
        LinearLayout words = column();
        words.addView(text(name, 15, colour, true));
        if (note != null && !note.isEmpty()) words.addView(text(note, 12.5f, quiet, false), below(3));
        LinearLayout.LayoutParams p = share();
        p.leftMargin = icon != 0 ? dp(14) : dp(2);
        r.addView(words, p);
        if (end != null) r.addView(end);
        r.setOnClickListener(v -> run.run());
        return r;
    }

    LinearLayout row() { LinearLayout r = new LinearLayout(c); r.setGravity(Gravity.CENTER_VERTICAL); return r; }
    LinearLayout column() { LinearLayout l = new LinearLayout(c); l.setOrientation(LinearLayout.VERTICAL); return l; }
    static LinearLayout.LayoutParams wide() { return new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT); }
    static LinearLayout.LayoutParams share() { return new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1); }
    LinearLayout.LayoutParams after(float left) { LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT); p.leftMargin = dp(left); return p; }
    LinearLayout.LayoutParams below(float top) { LinearLayout.LayoutParams p = wide(); p.topMargin = dp(top); return p; }

    /** What the buttons do on this page: name, action, name, action… */
    LinearLayout hints(String... what) {
        LinearLayout r = row();
        r.setPadding(dp(24), dp(6), dp(24), dp(8));
        for (int i = 0; i < what.length; i += 2) {
            TextView b = text(what[i], 11, text, true);
            b.setGravity(Gravity.CENTER);
            b.setMinWidth(dp(20)); b.setMinHeight(dp(20));
            b.setPadding(dp(what[i].length() > 1 ? 7 : 0), 0, dp(what[i].length() > 1 ? 7 : 0), 0);
            GradientDrawable d = shape(raised, 10);
            b.setBackground(d);
            r.addView(b, after(i == 0 ? 0 : 16));
            r.addView(text(what[i + 1], 12, quiet, false), after(6));
        }
        return r;
    }

    /** A text field with the space a dialog's own text has around it. */
    View field(View v) { LinearLayout l = column(); l.setPadding(dp(20), dp(8), dp(20), 0); l.addView(v); return l; }

    AlertDialog.Builder dialog() {
        AlertDialog.Builder b = new AlertDialog.Builder(c, dark ? R.style.DialogDark : R.style.DialogLight) {
            @Override public AlertDialog create() {
                AlertDialog d = super.create();
                d.setOnShowListener(x -> { fonts(d.getWindow().getDecorView()); bare(d.getWindow()); });
                return d;
            }
        };
        return b.setOnKeyListener((d, code, e) -> { int k = plain(code); return k != code && ((AlertDialog) d).dispatchKeyEvent(as(k, e)); });
    }
    /** Android's own dialogs in this app's type. */
    private void fonts(View v) {
        if (v instanceof TextView) { TextView t = (TextView) v; if (t.getTypeface() != Typeface.MONOSPACE) t.setTypeface(font(t instanceof android.widget.Button || t.getTextSize() > dp(18) ? 1 : 0)); if (t instanceof android.widget.Button) t.setAllCaps(false); }
        if (v instanceof ViewGroup) for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) fonts(((ViewGroup) v).getChildAt(i));
    }
    /** Over a game no bars come up with a window. */
    void bare(android.view.Window w) {
        android.view.WindowInsetsController i = c instanceof GameActivity ? w.getInsetsController() : null;
        if (i != null) { i.setSystemBarsBehavior(android.view.WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE); i.hide(android.view.WindowInsets.Type.systemBars()); }
    }

    /** A short message at the bottom, in place of the one before. */
    void say(String s) {
        if (!(c instanceof android.app.Activity) || ((android.app.Activity) c).isDestroyed()) return;
        ViewGroup all = (ViewGroup) ((android.app.Activity) c).getWindow().getDecorView();
        View old = all.findViewWithTag("say");
        if (old != null) all.removeView(old);
        TextView t = text(s, 14, dark ? 0xFF17161B : 0xFFFFFFFF, true);
        t.setTag("say");
        t.setBackground(shape(dark ? 0xFFF1F0F5 : 0xFF24222B, 18));
        t.setPadding(dp(18), dp(11), dp(18), dp(11));
        t.setMaxWidth(dp(460));
        t.setElevation(dp(12));
        t.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        android.widget.FrameLayout.LayoutParams p = new android.widget.FrameLayout.LayoutParams(-2, -2, Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        p.bottomMargin = dp(40); p.leftMargin = p.rightMargin = dp(24);
        all.addView(t, p);
        t.setAlpha(0); t.setTranslationY(dp(20));
        t.animate().alpha(1).translationY(0).setDuration(240).setInterpolator(OUT);
        t.postDelayed(() -> t.animate().alpha(0).translationY(dp(10)).setDuration(180).withEndAction(() -> all.removeView(t)), 2200 + 40L * s.length());
    }

    /** A presses and B goes back. Android does that by itself only where the device's own button table says so. */
    static int plain(int code) { return code == KeyEvent.KEYCODE_BUTTON_A ? KeyEvent.KEYCODE_DPAD_CENTER : code == KeyEvent.KEYCODE_BUTTON_B ? KeyEvent.KEYCODE_BACK : code; }
    static KeyEvent as(int code, KeyEvent e) { return new KeyEvent(e.getDownTime(), e.getEventTime(), e.getAction(), code, e.getRepeatCount()); }

    static String time(long seconds) { return seconds < 60 ? "under a minute" : seconds < 3600 ? seconds / 60 + " min" : seconds / 3600 + " h " + seconds % 3600 / 60 + " min"; }
    static String ago(long then) {
        long days = java.time.temporal.ChronoUnit.DAYS.between(java.time.Instant.ofEpochMilli(then).atZone(java.time.ZoneId.systemDefault()).toLocalDate(), java.time.LocalDate.now());
        return days <= 0 ? "today" : days == 1 ? "yesterday" : days < 60 ? days + " days ago" : days / 30 + " months ago";
    }
}
