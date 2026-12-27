package dev.recompds;

import android.app.AlertDialog;
import android.graphics.drawable.Drawable;
import android.text.InputFilter;
import android.text.InputType;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.function.Consumer;

/** The settings pages: for all games, for one game, or while a game runs: what can differ between games is then changed for this one only. */
final class SettingsView extends LinearLayout {
    private static final Map<String, Integer> SIGNS = Map.of("General", R.drawable.ic_sliders_horizontal, "Graphics", R.drawable.ic_monitor, "Remaster", R.drawable.ic_sparkles, "Sound", R.drawable.ic_volume_2,
        "Controls", R.drawable.ic_gamepad_2, "Console", R.drawable.ic_user, "Data", R.drawable.ic_hard_drive);

    private final Look look;
    private final Settings all, game;
    private final Runnable changed;
    private final Consumer<String> action;
    private final LinearLayout tabs, page;
    private final View mark;            // behind the chosen section, and moves to the next one
    private final ScrollView scroll;
    private final boolean broad;
    private final List<Row> rows = new ArrayList<>();
    View here;                          // the chosen section's tab
    private String section;
    private final boolean mine;         // only what can differ between games
    private final boolean both;

    /** game: null for the app's settings alone. both: every setting shows, and the game's own go to it. action: for the Data section; null leaves it out. leave: what the arrow does. */
    SettingsView(Look look, String title, Settings all, Settings game, boolean both, Runnable changed, Consumer<String> action, Runnable leave) {
        super(look.c);
        this.look = look; this.all = all; this.game = game; this.both = both; this.changed = changed; this.action = action;
        mine = game != null && !both;
        section = game != null ? "Graphics" : "General";
        broad = getResources().getConfiguration().screenWidthDp >= 560;
        setOrientation(broad ? HORIZONTAL : VERTICAL);

        LinearLayout side = look.column();
        side.setPadding(look.dp(20), look.dp(16), look.dp(broad ? 12 : 20), look.dp(broad ? 16 : 6));
        LinearLayout head = look.row();
        head.addView(look.button(R.drawable.ic_arrow_left, "Back", leave), look.square(40, 0));
        TextView name = look.oneLine(look.title(title, 18));
        LinearLayout.LayoutParams np = Look.share();
        np.leftMargin = look.dp(12);
        head.addView(name, np);
        side.addView(head);

        tabs = new LinearLayout(look.c);
        tabs.setOrientation(broad ? VERTICAL : HORIZONTAL);
        mark = new View(look.c);
        mark.setBackground(look.shape(look.raised, 14));
        FrameLayout stack = new FrameLayout(look.c);
        if (broad) stack.addView(mark, new FrameLayout.LayoutParams(-1, look.dp(44)));
        stack.addView(tabs, new FrameLayout.LayoutParams(-1, -2));
        ViewGroup box = Look.still(broad ? new ScrollView(look.c) : new HorizontalScrollView(look.c));
        box.setVerticalScrollBarEnabled(false); box.setHorizontalScrollBarEnabled(false);
        box.addView(stack, new FrameLayout.LayoutParams(-1, -2));
        side.addView(box, look.below(broad ? 16 : 12));
        addView(side, broad ? new LayoutParams(look.dp(212), ViewGroup.LayoutParams.MATCH_PARENT) : Look.wide());

        page = look.column();
        page.setPadding(look.dp(broad ? 8 : 20), look.dp(broad ? 16 : 8), look.dp(24), look.dp(32));
        scroll = Look.still(new ScrollView(look.c));
        scroll.setVerticalScrollBarEnabled(false);
        scroll.addView(page, new FrameLayout.LayoutParams(-1, -2));
        addView(scroll, broad ? new LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1) : new LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        fillTabs();
        fillPage();
    }

    private Settings values(Settings.Item i) { return game != null && i.perGame ? game : all; }

    private List<Game> games;           // with settings of their own
    /** On the app's page: which games have another value of their own, so that this one says nothing about them. */
    private String others(Settings.Item i) {
        if (game != null || !i.perGame) return "";
        if (games == null) { games = new ArrayList<>(); for (Game g : Game.all(look.c)) if (g.settings().isFile()) games.add(g); }
        StringBuilder names = new StringBuilder();
        int n = 0;
        for (Game g : games) {
            Settings s = new Settings(g.settings(), null);
            if (s.has(i.key) && !s.get(i.key).equals(all.get(i.key)) && n++ < 3) names.append(n > 1 ? ", " : "").append(g.shown());
        }
        return n == 0 ? "" : (i.note.isEmpty() ? "" : "\n") + "Set differently for " + names + (n > 3 ? " and " + (n - 3) + " more" : "") + ".";
    }

    private boolean shows(Settings.Item i) { return i.kind == Settings.ACTION ? action != null : !mine || i.perGame; }

    void go(String to) {
        if (to.equals(section)) return;
        section = to;
        for (int i = 0; i < tabs.getChildCount(); i++) dress((TextView) tabs.getChildAt(i));
        fillPage();
        scroll.scrollTo(0, 0);
    }

    // ---- the sections ----

    private void fillTabs() {
        for (Map.Entry<String, List<Settings.Item>> e : Settings.SECTIONS.entrySet()) {
            if (e.getValue().stream().noneMatch(this::shows)) continue;
            String name = e.getKey();
            TextView t = look.text(name, 15, look.text, true);
            t.setTag(name);
            t.setGravity(Gravity.CENTER_VERTICAL);
            t.setHeight(look.dp(44));
            t.setPadding(look.dp(14), 0, look.dp(16), 0);
            t.setCompoundDrawablePadding(look.dp(12));
            look.ring(t, 14);
            t.setOnClickListener(v -> go(name));
            LinearLayout.LayoutParams p = broad ? Look.wide() : look.after(0);
            if (!broad) p.rightMargin = look.dp(4);
            tabs.addView(t, p);
            dress(t);
        }
    }
    private void dress(TextView t) {
        boolean on = section.equals(t.getTag());
        t.setTextColor(on ? look.text : look.quiet);
        Integer sign = SIGNS.get((String) t.getTag());
        Drawable d = look.drawable(sign == null ? R.drawable.ic_settings : sign, on ? look.accent : look.quiet);
        d.setBounds(0, 0, look.dp(20), look.dp(20));
        t.setCompoundDrawablesRelative(d, null, null, null);
        if (!broad) t.setBackground(look.shape(on ? look.raised : 0, 14));
        if (!on) return;
        float to = tabs.indexOfChild(t) * look.dp(44);
        if (here == null) mark.setTranslationY(to); else mark.animate().translationY(to).setDuration(260).setInterpolator(Look.OUT);
        here = t;
    }

    // ---- the page: groups of rows, each group a card ----

    private final class Row {
        final Settings.Item i;
        final LinearLayout view = look.row();
        final TextView note, value;
        final Toggle toggle;

        Row(Settings.Item i) {
            this.i = i;
            view.setMinimumHeight(look.dp(56));
            view.setPadding(look.dp(16), look.dp(10), look.dp(16), look.dp(10));
            look.ring(view, 14);
            LinearLayout words = look.column();
            words.addView(look.text(i.title, 15, look.text, true));
            note = look.text("", 13, look.quiet, false);
            note.setLineSpacing(look.dp(2), 1);
            words.addView(note, look.below(4));
            view.addView(words, Look.share());
            value = look.oneLine(look.text("", 14, look.accent, true));
            toggle = i.kind == Settings.SWITCH ? new Toggle(look, values(i).on(i.key)) : null;
            if (toggle != null) view.addView(toggle, look.after(16));
            else {
                value.setMaxWidth(look.dp(220));
                if (i.kind != Settings.ACTION) view.addView(value, look.after(16));
                view.addView(look.icon(R.drawable.ic_chevron_right, look.quiet), look.square(18, i.kind == Settings.ACTION ? 16 : 6));
            }
            view.setOnClickListener(v -> tapped(this));
            if (i.kind != Settings.ACTION) view.setOnLongClickListener(v -> { if (!values(i).has(i.key)) return false; store(this, null); return true; });
            show();
        }

        /** Its value and what is said about it, as they are now. */
        void show() {
            Settings s = values(i);
            boolean own = s == game && s.has(i.key);
            String n = own ? "Changed for this game. Hold to go back to your usual setting." : i.key.equals("place") ? s.get("place").isEmpty() ? "Inside the app. Compiled code, saves, states and the games' copies." : s.get("place") : i.key.equals("hello") || i.key.equals("tap") ? Tune.file(look.c, i.key.equals("tap") ? Tune.TAP : Tune.HELLO).isFile() ? "Your own. It stays on this device." : i.key.equals("tap") ? "When the stylus taps: the app's pop, or a file of yours." : "With the name: the app's chime, or a file of yours." : i.note + others(i);
            note.setText(n);
            note.setTextColor(own ? look.accent : look.quiet);
            note.setVisibility(n.isEmpty() ? GONE : VISIBLE);
            value.setText(i.kind == Settings.ACTION || i.kind == Settings.SWITCH ? "" : s.shown(i));
            view.setContentDescription(i.title + (i.kind == Settings.ACTION ? "" : ", " + (i.kind == Settings.SWITCH ? s.on(i.key) ? "on" : "off" : s.shown(i))));
        }
    }

    private void fillPage() {
        page.removeAllViews();
        rows.clear();
        if (broad) { TextView t = look.title(section, 24); t.setPadding(look.dp(4), look.dp(8), 0, look.dp(4)); page.addView(t); }
        LinearLayout card = null;
        String group = null;
        int n = 0;
        for (Settings.Item i : Settings.SECTIONS.get(section)) {
            if (!shows(i)) continue;
            if (card == null || !i.group.equals(group)) {
                group = i.group;
                if (!group.isEmpty()) { TextView t = look.text(group, 13, look.quiet, true); t.setPadding(look.dp(4), look.dp(18), 0, look.dp(2)); page.addView(t); }
                card = look.column();
                card.setBackground(look.shape(look.card, 18));
                card.setPadding(look.dp(3), look.dp(3), look.dp(3), look.dp(3));
                page.addView(card, look.below(group.isEmpty() ? 14 : 8));
                if (isAttachedToWindow()) look.enter(card, n++ * 3);
            } else {
                View split = new View(look.c);
                split.setBackgroundColor(look.line);
                LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, Math.max(1, look.dp(.75f)));
                p.leftMargin = p.rightMargin = look.dp(16);
                card.addView(split, p);
            }
            Row r = new Row(i);
            rows.add(r);
            card.addView(r.view);
        }
    }

    // ---- changing one ----

    private void store(Row r, String value) {
        values(r.i).set(r.i.key, value);
        if (r.toggle != null) r.toggle.set(values(r.i).on(r.i.key));
        for (Row x : rows) x.show();        // a button that another one had is gone there
        changed.run();
    }

    private void tapped(Row r) {
        Settings.Item i = r.i;
        Settings s = values(i);
        switch (i.kind) {
            case Settings.SWITCH: store(r, s.on(i.key) ? "0" : "1"); break;
            case Settings.LIST: new Sheet(look, i.title, i.note, null).choice(i.names, java.util.Arrays.asList(i.values).indexOf(s.get(i.key)), n -> store(r, i.values[n])).show(); break;
            case Settings.TEXT: {
                EditText e = new EditText(look.c);
                e.setText(s.get(i.key));
                e.setSingleLine(true);
                e.setInputType(InputType.TYPE_CLASS_TEXT);
                e.setFilters(new InputFilter[]{new InputFilter.LengthFilter(i.max)});
                look.dialog().setTitle(i.title).setView(look.field(e)).setPositiveButton("OK", (d, w) -> store(r, e.getText().toString().trim())).setNegativeButton("Cancel", null).show();
                break; }
            case Settings.KEY: listen(r); break;
            default: action.accept(i.key);
        }
    }

    /** Waits for the button to use. Back stays free: it always opens the menu. */
    private void listen(Row r) {
        boolean[] armed = new boolean[1];       // the press that opened this must end first
        AlertDialog d = look.dialog().setTitle(r.i.title).setMessage("Press the button to use for this.").setNeutralButton("Remove", (x, w) -> store(r, "0")).setNegativeButton("Cancel", null).create();
        d.setOnKeyListener((x, code, e) -> {
            if (code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_VOLUME_UP || code == KeyEvent.KEYCODE_VOLUME_DOWN) return false;
            if (e.getAction() == KeyEvent.ACTION_DOWN) { if (e.getRepeatCount() == 0) armed[0] = true; return true; }
            if (!armed[0]) return true;
            d.dismiss();
            take(code);
            store(r, String.valueOf(code));
            return true;
        });
        d.show();
    }
    /** A button does one thing: whatever else used it loses it. */
    private void take(int code) {
        Settings s = game != null ? game : all;
        for (Settings.Item k : Settings.SECTIONS.get("Controls")) if (k.kind == Settings.KEY && s.number(k.key) == code) s.set(k.key, "0");
    }
}
