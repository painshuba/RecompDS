package dev.recompds;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.app.ApplicationExitInfo;
import android.content.Intent;
import android.content.SharedPreferences;
import android.database.Cursor;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.GradientDrawable;
import android.widget.HorizontalScrollView;
import android.net.Uri;
import android.os.Bundle;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import android.text.InputType;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsetsController;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

/** The games: what was played last, all of them as cards or a list, and what can be done with one. */
public final class LibraryActivity extends Activity {
    private static final int ADD = 1, IMPORT_SAVE = 2, EXPORT_SAVE = 3, EXPORT_LOG = 4, SETTINGS = 5, COVER = 6, EXPORT_REMASTER = 7;
    private static final String[] TYPES = {"", "eeprom512", "eeprom8k", "eeprom64k", "eeprom128k", "flash256k", "flash512k", "flash1m", "flash8m", "fram32k"};
    private static final String[] TYPE_NAMES = {"Automatic", "EEPROM 512 bytes", "EEPROM 8 KB", "EEPROM 64 KB", "EEPROM 128 KB", "Flash 256 KB", "Flash 512 KB", "Flash 1 MB", "Flash 8 MB", "FRAM 32 KB"};
    private static final String[] SORTS = {"A–Z", "Recent", "Most played"};

    private List<Game> games = new ArrayList<>();
    private Game picked;        // the game a file picker was opened for
    private Look look;
    private Settings settings;
    private SharedPreferences ui;
    private String search = "", focused;        // focused: the folder of the game the buttons are on
    private boolean favourites, busy, due, front, moving = true;        // moving: the next page that is built comes in with a motion
    private Ambient ambient;
    private ScrollView scroll;
    private HorizontalScrollView upper;      // the row of games played lately, or null
    private final Map<View, Game> cards = new LinkedHashMap<>();
    private final Set<View> recent = new HashSet<>();        // those of the cards that are in the upper row
    private boolean above;                                  // the buttons were on one of them
    private static boolean opened;                          // since the app was started
    private Intro intro;
    private final View[] mark = new View[3];          // the mark and the name on top of the page

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        if (b != null && b.getString("picked") != null) picked = new Game(new File(b.getString("picked")));
        settings = Settings.app(this);
        ui = getSharedPreferences("library", MODE_PRIVATE);
        boolean given = getIntent() != null && Intent.ACTION_VIEW.equals(getIntent().getAction());
        if (b == null) openGiven(getIntent());
        if (b == null && !given && !opened && settings.on("intro") && android.animation.ValueAnimator.areAnimatorsEnabled()) {
            look = new Look(this, settings.get("theme"));
            intro = new Intro(look, settings.on("sound") ? Integer.parseInt(settings.get("volume")) / 100f : 0, mark, this::arrive, this::arrived);
            ((ViewGroup) getWindow().getDecorView()).addView(intro, new FrameLayout.LayoutParams(-1, -1));
        }
        opened = true;
    }

    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); openGiven(i); }
    @Override protected void onResume() { super.onResume(); front = true; settings.load(); reload(); afterCrash(); }
    @Override protected void onPause() { front = false; super.onPause(); }
    @Override protected void onSaveInstanceState(Bundle b) { super.onSaveInstanceState(b); if (picked != null) b.putString("picked", picked.dir.getPath()); }
    @Override public void onConfigurationChanged(android.content.res.Configuration c) { super.onConfigurationChanged(c); build(); }

    /** The library comes in under the animation. */
    private void arrive() {
        boolean list = ui.getBoolean("list", false);
        int i = 0;
        for (View v : cards.keySet()) { if (i < 24) look.enter(list && !recent.contains(v) ? v : (View) v.getParent(), i); i++; }
    }
    private void arrived() {
        ((ViewGroup) intro.getParent()).removeView(intro);
        intro = null;
        for (View v : mark) if (v != null) v.setVisibility(View.VISIBLE);
    }

    private void say(String s) { (look != null ? look : new Look(this, settings.get("theme"))).say(s); }
    private void reload() { games = Place.reachable(this) ? Game.all(this) : new ArrayList<>(); build(); boxArt(); }

    /** Asks for the box art that is missing; the page follows at most once a second. */
    private void boxArt() {
        if (!boxes() || games.isEmpty()) return;
        String v;
        try { v = getPackageManager().getPackageInfo(getPackageName(), 0).versionName; } catch (android.content.pm.PackageManager.NameNotFoundException e) { v = "?"; }
        android.os.Handler h = new android.os.Handler(android.os.Looper.getMainLooper());
        Covers.fetch(games, v, () -> {
            if (due || isDestroyed()) return;
            due = true;
            h.postDelayed(() -> { due = false; if (!isDestroyed() && front) refresh(); }, 1000);
        });
    }
    /** Builds the page again where it was: same place, same game under the ring. */
    private void refresh() {
        Game at = cards.get(getCurrentFocus());
        if (at != null) remember(at);
        int across = upper == null ? 0 : upper.getScrollX();
        int y = scroll == null ? 0 : scroll.getScrollY();
        moving = false;
        build();
        scroll.post(() -> { scroll.scrollTo(0, y); if (upper != null) upper.scrollTo(across, 0); });
    }

    /** The status and navigation bars in the page's colour. */
    static void bars(Window w, Look look) {
        w.setStatusBarColor(0);
        w.setNavigationBarColor(0);
        w.setNavigationBarContrastEnforced(false);
        w.setDecorFitsSystemWindows(false);
        WindowInsetsController c = w.getInsetsController();
        int light = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
        if (c != null) c.setSystemBarsAppearance(look.dark ? 0 : light, light);
    }

    // ---- the page ----

    /** Builds the page again because what it lists has changed. */
    private void change() { moving = true; build(); }

    private void build() {
        boolean dark = look != null && look.dark;
        look = new Look(this, settings.get("theme"));
        cards.clear(); recent.clear(); upper = null;
        LinearLayout page = look.column();
        page.setFitsSystemWindows(true);
        getWindow().getDecorView().setBackgroundColor(look.back);
        bars(getWindow(), look);

        LinearLayout body = look.column();
        body.setClipChildren(false); body.setClipToPadding(false);
        body.setPadding(look.dp(24), look.dp(12), look.dp(24), look.dp(20));
        if (!games.isEmpty() && Place.reachable(this)) { HorizontalScrollView f = side(filters()); body.addView(f); }
        View focus = null;
        Game behind = null;
        boolean none = false;
        if (!Place.reachable(this)) { body.addView(away()); none = true; }
        else if (games.isEmpty()) { body.addView(nothing()); none = true; }
        else {
            Game last = null;
            for (Game g : games) if (g.last > 0 && (last == null || g.last > last.last)) last = g;
            behind = last != null ? last : games.get(0);
            LinearLayout row = null;
            if (last != null && search.isEmpty() && !favourites) {
                body.addView(look.title("Continue playing", 18), look.below(16));
                body.addView(upper = side(row = new LinearLayout(this)), look.below(4));
                row.setPadding(0, look.dp(8), 0, look.dp(4));       // room for the one that stands out
                List<Game> played = new ArrayList<>();
                for (Game g : games) if (g.last > 0) played.add(g);
                played.sort((a, b) -> Long.compare(b.last, a.last));
                for (int i = 0; i < Math.min(10, played.size()); i++) {
                    View v = card(played.get(i), true, cardWide());
                    LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(look.dp(cardWide()), -2);
                    if (i > 0) p.leftMargin = look.dp(GAP);
                    row.addView(v, p);
                    if (moving) look.enter(v, i);
                }
            }
            List<Game> now = chosen();
            if (now.isEmpty()) body.addView(empty(), look.below(48));
            else {
                body.addView(heading(now.size()), look.below(row == null ? 16 : 18));
                if (ui.getBoolean("list", false)) for (int i = 0; i < now.size(); i++) { View r = listRow(now.get(i)); body.addView(r, look.below(i == 0 ? 12 : 8)); if (moving) look.enter(r, i + 4); }
                else grid(body, now);
            }
        }
        scroll = Look.still(new ScrollView(this));
        scroll.setFillViewport(true);
        scroll.setClipChildren(false);
        scroll.setVerticalScrollBarEnabled(false);
        if (none) { FrameLayout middle = new FrameLayout(this); middle.addView(body, new FrameLayout.LayoutParams(-1, -2, Gravity.CENTER)); scroll.addView(middle, new FrameLayout.LayoutParams(-1, -2)); }
        else scroll.addView(body, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        page.addView(header());
        View line = new View(this);
        line.setBackgroundColor(look.line);
        page.addView(line, new LinearLayout.LayoutParams(-1, Math.max(1, look.dp(1))));
        page.addView(scroll, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        if (!games.isEmpty()) page.addView(look.hints("A", "Play", "X", "Options", "Y", "Favourite", "Start", "Settings"));

        FrameLayout root = new FrameLayout(this);
        if (ambient == null || dark != look.dark) ambient = new Ambient(look);
        if (ambient.getParent() != null) ((ViewGroup) ambient.getParent()).removeView(ambient);
        root.addView(ambient, new FrameLayout.LayoutParams(-1, -1));
        root.addView(page, new FrameLayout.LayoutParams(-1, -1));
        setContentView(root);
        if (behind != null) lit(behind);
        moving = false;
        for (Map.Entry<View, Game> e : cards.entrySet()) if (e.getValue().dir.getName().equals(focused) && (focus == null || recent.contains(e.getKey()) == above)) focus = e.getKey();
        if (focus == null && !cards.isEmpty()) focus = cards.keySet().iterator().next();
        if (!Look.focus(focus)) Look.first(scroll);
    }
    /** The game the buttons are on is what the page is lit by. */
    private void lit(Game g) { ambient.to(cover(g), tint(g)); }

    private View header() {
        LinearLayout r = look.row();
        ImageView m = new ImageView(this);           // the handheld
        m.setImageResource(R.drawable.mark);
        r.addView(m, look.square(46, 0));
        TextView name = look.title("Recomp", 23);
        r.addView(name, look.after(12));
        TextView ds = look.title("DS", 23);
        ds.setTextColor(look.violet);
        r.addView(ds);
        mark[0] = m; mark[1] = name; mark[2] = ds;
        if (intro != null) for (View v : mark) v.setVisibility(View.INVISIBLE);      // on their way here
        r.addView(new View(this), new LinearLayout.LayoutParams(0, 1, 1));
        boolean broad = getResources().getConfiguration().screenWidthDp >= 560;
        int apart = broad ? 8 : 0;
        if (!games.isEmpty()) {
            boolean list = ui.getBoolean("list", false);
            r.addView(look.sign(R.drawable.ic_search, "Search", this::search), look.square(42, 0));
            r.addView(look.sign(list ? R.drawable.ic_layout_grid : R.drawable.ic_list, list ? "Show cards" : "Show a list", () -> { ui.edit().putBoolean("list", !list).apply(); change(); }), look.square(42, apart));
            r.addView(look.sign(R.drawable.ic_plus, "Add games", this::add), look.square(42, apart));
        }
        r.addView(look.sign(R.drawable.ic_sliders_horizontal, "Settings", this::settings), look.square(42, apart));
        r.setPadding(look.dp(24), look.dp(8), look.dp(16), look.dp(8));
        return r;
    }

    /** A row that goes on past the edge of the page. */
    private HorizontalScrollView side(LinearLayout row) {
        HorizontalScrollView h = Look.still(new HorizontalScrollView(this));
        h.setHorizontalScrollBarEnabled(false);
        h.setClipChildren(false); h.setClipToPadding(false);
        row.setClipChildren(false); row.setClipToPadding(false);
        h.addView(row);
        return h;
    }

    /** "All games", how they are sorted, and how many there are. */
    private View heading(int n) {
        LinearLayout r = look.row(), sorts = look.row();
        String name = !search.isEmpty() ? "Results" : favourites ? "Favourites" : "All games";
        for (int i = 0; i < SORTS.length; i++) {
            int k = i;
            TextView p = look.pill(SORTS[i], ui.getInt("sort", 0) == i, () -> { ui.edit().putInt("sort", k).apply(); change(); });
            p.setTextSize(12.5f); p.setMinimumHeight(look.dp(32)); p.setPadding(look.dp(13), 0, look.dp(13), 0);
            sorts.addView(p, look.after(i == 0 ? 0 : 6));
        }
        TextView count = look.text(n == 1 ? "1 game" : n + " games", 13, look.quiet, false);
        r.addView(look.title(name, 18));
        if (getResources().getConfiguration().screenWidthDp >= 560) { r.addView(sorts, look.after(24)); r.addView(count, look.after(16)); return r; }
        r.addView(count, look.after(12));
        LinearLayout l = look.column();
        l.setClipChildren(false);
        l.addView(r);
        l.addView(side(sorts), look.below(10));
        return l;
    }

    private View empty() {
        LinearLayout l = look.column();
        l.setGravity(Gravity.CENTER_HORIZONTAL);
        l.addView(look.icon(favourites && search.isEmpty() ? R.drawable.ic_star : R.drawable.ic_search, look.quiet), new LinearLayout.LayoutParams(look.dp(32), look.dp(32)));
        TextView t = look.text(favourites && search.isEmpty() ? "No favourites yet. Hold a game to make it one." : "No game has “" + search + "” in its name.", 15, look.quiet, false);
        t.setGravity(Gravity.CENTER);
        l.addView(t, look.below(14));
        return l;
    }

    /** A page without games: a picture, what is the matter, and what to do about it. */
    private View blank(int icon, String title, String more, View... pills) {
        LinearLayout l = look.column();
        l.setGravity(Gravity.CENTER_HORIZONTAL);
        ImageView v = icon == 0 ? new ImageView(this) : look.icon(icon, look.quiet);
        if (icon == 0) v.setImageResource(R.drawable.logo);
        l.addView(v, new LinearLayout.LayoutParams(look.dp(icon == 0 ? 84 : 52), look.dp(icon == 0 ? 84 : 52)));
        TextView t = look.title(title, 24), m = look.text(more, 15, look.quiet, false);
        t.setGravity(Gravity.CENTER); m.setGravity(Gravity.CENTER);
        m.setLineSpacing(look.dp(4), 1);
        m.setMaxWidth(look.dp(520));
        l.addView(t, look.below(20));
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-2, -2);
        p.topMargin = look.dp(12);
        l.addView(m, p);
        LinearLayout r = look.row();
        for (int i = 0; i < pills.length; i++) r.addView(pills[i], look.after(i == 0 ? 0 : 10));
        p = new LinearLayout.LayoutParams(-2, -2);
        p.topMargin = look.dp(24);
        l.addView(r, p);
        if (moving) for (int i = 0; i < l.getChildCount(); i++) look.enter(l.getChildAt(i), i * 2);
        return l;
    }
    private View away() {
        boolean may = android.os.Environment.isExternalStorageManager();
        View again = look.pill(R.drawable.ic_rotate_ccw, "Look again", true, this::reload);
        String why = Place.now(this) + (may ? " isn't there. If it is on an SD card, put the card in." : " needs Android's “All files access”, which is off.");
        return may ? blank(R.drawable.ic_hard_drive, "The games' folder can't be reached", why, again) : blank(R.drawable.ic_hard_drive, "The games' folder can't be reached", why, again, look.pill("Allow access", false, () -> SettingsActivity.access(this)));
    }

    private View nothing() {
        return blank(0, "Add your first game", "Pick .nds files, .zip files with one, or .twinhd files, from games that you dumped from your own cartridges. RecompDS compiles each one for this device the first time you start it.",
            look.pill(R.drawable.ic_plus, "Add games", true, this::add),
            look.pill(R.drawable.ic_folder_plus, "Add a folder", false, () -> { try { startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), SETTINGS); } catch (android.content.ActivityNotFoundException e) { say("This device has no file picker."); } }));
    }

    private LinearLayout filters() {
        LinearLayout r = look.row();
        r.addView(look.filter("All", !favourites && search.isEmpty(), () -> { favourites = false; search = ""; change(); }));
        r.addView(look.filter("Favourites", favourites, () -> { favourites = true; change(); }), look.after(6));
        if (!search.isEmpty()) { TextView t = look.pill(R.drawable.ic_x, search, true, () -> { search = ""; change(); }); look.oneLine(t); t.setMaxWidth(look.dp(180)); r.addView(t, look.after(6)); }
        return r;
    }

    private List<Game> chosen() {
        List<Game> out = new ArrayList<>();
        String s = search.toLowerCase(Locale.ROOT);
        for (Game g : games) if ((!favourites || g.favourite) && (s.isEmpty() || (g.shown() + " " + g.title).toLowerCase(Locale.ROOT).contains(s))) out.add(g);
        int sort = ui.getInt("sort", 0);
        if (sort == 1) out.sort((a, b) -> Long.compare(b.last, a.last));
        if (sort == 2) out.sort((a, b) -> Long.compare(b.seconds, a.seconds));
        return out;
    }

    private boolean boxes() { return settings.get("cover").equals("box"); }
    private File cover(Game g) { return Covers.of(g, settings.get("cover")); }
    /** Height for width: a DS box is nearly square, a screen is 4:3. */
    private float tall() { return boxes() ? 680f / 768 : .75f; }

    private ImageView icon(Game g) {
        ImageView v = new ImageView(this);
        if (g.icon != null) {
            BitmapDrawable d = new BitmapDrawable(getResources(), g.icon);
            d.setFilterBitmap(false);
            v.setImageDrawable(d);
        }
        v.setScaleType(ImageView.ScaleType.FIT_CENTER);
        return v;
    }

    /** The picture of a card: the cover, or the icon on a colour of its own. */
    private FrameLayout picture(Game g, float radius, int iconSize) {
        FrameLayout f = new FrameLayout(this);
        f.setBackground(look.shape(tint(g), radius));
        f.setClipToOutline(true);
        File c = cover(g);
        if (c != null) {
            ImageView v = new ImageView(this);
            Covers.show(c, v);
            v.setScaleType(ImageView.ScaleType.CENTER_CROP);
            f.addView(v, new FrameLayout.LayoutParams(-1, -1));
        } else f.addView(icon(g), new FrameLayout.LayoutParams(look.dp(iconSize), look.dp(iconSize), Gravity.CENTER));
        return f;
    }
    /** A muted colour from the icon's strongest one. */
    private int tint(Game g) {
        if (g.icon == null) return look.raised;
        float[] hsv = new float[3];
        float x = 0, y = 0;
        for (int i = 0; i < 1024; i += 3) {
            int p = g.icon.getPixel(i % 32, i / 32);
            if (p >>> 24 == 0) continue;
            android.graphics.Color.colorToHSV(p, hsv);
            x += Math.cos(Math.toRadians(hsv[0])) * hsv[1] * hsv[2]; y += Math.sin(Math.toRadians(hsv[0])) * hsv[1] * hsv[2];
        }
        float hue = (float) (Math.toDegrees(Math.atan2(y, x)) + 360) % 360;
        return android.graphics.Color.HSVToColor(new float[]{hue, look.dark ? .45f : .28f, look.dark ? .34f : .88f});
    }

    private void onGame(View v, Game g, boolean remember) {
        v.setOnClickListener(x -> play(g));
        v.setOnLongClickListener(x -> { options(g); return true; });
        v.setContentDescription(g.shown());
        if (remember) cards.put(v, g);
    }

    private String played(Game g) { return "Played " + Look.time(g.seconds) + ", last " + Look.ago(g.last); }

    private static final int GAP = 14;
    private int columns() { return Math.max(2, (getResources().getConfiguration().screenWidthDp - 48 + GAP) / 134); }
    private float cardWide() { int n = columns(); return (getResources().getConfiguration().screenWidthDp - 48 - (float) GAP * (n - 1)) / n; }

    private void grid(LinearLayout body, List<Game> now) {
        int columns = columns();
        for (int i = 0; i < now.size(); i += columns) {
            LinearLayout r = new LinearLayout(this);
            r.setClipChildren(false);
            for (int k = i; k < i + columns; k++) {
                LinearLayout.LayoutParams p = Look.share();
                if (k > i) p.leftMargin = look.dp(GAP);
                View v = k < now.size() ? card(now.get(k), false, cardWide()) : new View(this);
                r.addView(v, p);
                if (moving && k < now.size()) look.enter(v, k + 4);
            }
            body.addView(r, look.below(i == 0 ? 12 : 16));
        }
    }

    /** The art with the game's name on it. upper: in the row of those played lately, with the day below. */
    private View card(Game g, boolean upper, float wide) {
        LinearLayout l = look.column();
        l.setClipChildren(false);
        FrameLayout f = picture(g, 12, 56);
        View shade = new View(this);            // so that the name can be read on any picture
        shade.setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM, new int[]{0x00000000, 0x66000000, 0xC4000000}));
        f.addView(shade, new FrameLayout.LayoutParams(-1, look.dp(wide * tall() * .46f), Gravity.BOTTOM));
        LinearLayout foot = look.row();
        foot.setPadding(look.dp(10), 0, look.dp(8), look.dp(8));
        TextView name = look.oneLine(look.text(g.shown(), 13, 0xFFFFFFFF, true));
        foot.addView(name, Look.share());
        ImageView go = look.icon(R.drawable.ic_play, 0xFFFFFFFF);
        go.setPadding(look.dp(7), look.dp(6), look.dp(5), look.dp(6));
        go.setBackground(look.shape(0x59FFFFFF, 12));
        foot.addView(go, look.square(24, 6));
        f.addView(foot, new FrameLayout.LayoutParams(-1, -2, Gravity.BOTTOM));
        TextView kind = look.text(g.dsi ? "DSi" : "DS", 10.5f, 0xFFFFFFFF, true);
        kind.setPadding(look.dp(6), look.dp(3), look.dp(6), look.dp(3));
        kind.setBackground(look.shape(0xB3302E38, 6));
        FrameLayout.LayoutParams k = new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.START);
        k.topMargin = k.leftMargin = look.dp(7);
        f.addView(kind, k);
        if (g.favourite) {
            ImageView s = look.icon(R.drawable.ic_star_full, Look.AMBER);
            s.setPadding(look.dp(5), look.dp(5), look.dp(5), look.dp(5));
            s.setBackground(look.shape(0xB30F0E13, 12));
            FrameLayout.LayoutParams p = new FrameLayout.LayoutParams(look.dp(24), look.dp(24), Gravity.TOP | Gravity.END);
            p.topMargin = p.rightMargin = look.dp(6);
            f.addView(s, p);
        }
        look.ring(f, 12, 1.06f, on -> { if (on) lit(g); });
        onGame(f, g, true);
        if (upper) recent.add(f);
        l.addView(f, new LinearLayout.LayoutParams(-1, look.dp(wide * tall())));
        if (upper) { TextView t = look.oneLine(look.text("Last played " + Look.ago(g.last), 12, look.quiet, false)); t.setPadding(look.dp(2), look.dp(8), 0, 0); l.addView(t); }
        return l;
    }

    private View listRow(Game g) {
        LinearLayout r = look.row();
        r.setPadding(look.dp(10), look.dp(8), look.dp(18), look.dp(8));
        r.setBackground(look.shape(look.dark ? 0xE619181F : 0xE6FFFFFF, 16));
        look.ring(r, 16, 1.008f, on -> { if (on) lit(g); });
        r.addView(picture(g, 9, 32), new LinearLayout.LayoutParams(Math.round(look.dp(46) / tall()), look.dp(46)));
        LinearLayout t = look.column();
        t.setPadding(look.dp(16), 0, look.dp(12), 0);
        t.addView(look.oneLine(look.text(g.shown(), 16, look.text, true)));
        t.addView(look.oneLine(look.text(g.last > 0 ? played(g) : g.pack().isFile() ? "Not played yet" : "Compiles on its first start", 13, look.quiet, false)), look.below(5));
        r.addView(t, Look.share());
        if (g.favourite) r.addView(look.icon(R.drawable.ic_star_full, Look.AMBER), look.square(18, 0));
        onGame(r, g, true);
        return r;
    }

    // ---- the buttons ----

    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        int code = e.getKeyCode();
        if (intro != null && code != KeyEvent.KEYCODE_VOLUME_UP && code != KeyEvent.KEYCODE_VOLUME_DOWN) { if (e.getAction() == KeyEvent.ACTION_UP) intro.skip(); return true; }
        if (code == KeyEvent.KEYCODE_BUTTON_X || code == KeyEvent.KEYCODE_BUTTON_Y || code == KeyEvent.KEYCODE_BUTTON_START || code == KeyEvent.KEYCODE_MENU) {
            if (e.getAction() == KeyEvent.ACTION_DOWN || e.isCanceled()) return true;
            if (code == KeyEvent.KEYCODE_BUTTON_START) { settings(); return true; }
            View at = getCurrentFocus();
            Game g = cards.get(at);
            if (g == null) return true;
            if (code == KeyEvent.KEYCODE_BUTTON_Y) favourite(g); else options(g);
            return true;
        }
        return super.dispatchKeyEvent(code == KeyEvent.KEYCODE_BUTTON_A ? Look.as(KeyEvent.KEYCODE_DPAD_CENTER, e) : e);
    }

    private void remember(Game g) { focused = g.dir.getName(); above = recent.contains(getCurrentFocus()); }

    private void play(Game g) { remember(g); startActivity(new Intent(this, GameActivity.class).putExtra("dir", g.dir.getPath()).putExtra("title", g.shown())); }
    private void settings() { startActivityForResult(new Intent(this, SettingsActivity.class), SETTINGS); }
    private void settings(Game g, boolean cheats) { remember(g); startActivity(new Intent(this, SettingsActivity.class).putExtra("dir", g.dir.getPath()).putExtra("title", g.shown()).putExtra("cheats", cheats)); }
    private void add() { pick(ADD, Intent.ACTION_OPEN_DOCUMENT, null); }
    private void favourite(Game g) { remember(g); g.favourite = !g.favourite; g.writeMine(); refresh(); say(g.favourite ? "Added to favourites." : "Removed from favourites."); }

    private interface Take { void text(String s); }
    private void ask(String title, String now, String ok, Take take) {
        EditText e = new EditText(this);
        e.setSingleLine(true);
        e.setInputType(InputType.TYPE_CLASS_TEXT);
        e.setText(now);
        look.dialog().setTitle(title).setView(look.field(e)).setPositiveButton(ok, (d, w) -> take.text(e.getText().toString().trim())).setNegativeButton("Cancel", null).show();
    }
    private void search() { ask("Search", search, "Search", s -> { search = s; change(); }); }

    private void options(Game g) {
        picked = g;
        remember(g);
        File own = Covers.own(g);
        Sheet s = new Sheet(look, g.shown(), g.last > 0 ? played(g) : "Not played yet", picture(g, 12, 32));
        s.item(R.drawable.ic_play, "Play", null, () -> play(g));
        s.item(g.favourite ? R.drawable.ic_star_full : R.drawable.ic_star, g.favourite ? "Remove from favourites" : "Add to favourites", null, () -> favourite(g));
        s.item(R.drawable.ic_settings, "Settings for this game", null, () -> settings(g, false));
        s.item(R.drawable.ic_zap, "Cheats", null, () -> settings(g, true));
        s.item(R.drawable.ic_save, "Save files", null, () -> saves(g));
        s.item(R.drawable.ic_pencil, "Rename", null, () -> ask("Name in the library", g.shown(), "OK", n -> { g.name = n.equals(g.title) ? "" : n; g.writeMine(); reload(); }));
        if (own.isFile()) s.item(R.drawable.ic_image_off, "Remove the cover picture", null, () -> { own.delete(); build(); });
        else s.item(R.drawable.ic_image, "Choose a cover picture", null, () -> pick(COVER, Intent.ACTION_OPEN_DOCUMENT, null));
        s.item(R.drawable.ic_package, "Create remastered file", null, () -> createRemaster(g));
        s.item(R.drawable.ic_rotate_ccw, "Compile again", null, () -> { g.pack().delete(); play(g); });
        s.item(R.drawable.ic_file_text, "Export log", null, () -> { if (g.log().isFile()) pick(EXPORT_LOG, Intent.ACTION_CREATE_DOCUMENT, fileName(g) + "-log.txt"); else say("There is no log yet: play the game first."); });
        s.danger(R.drawable.ic_trash_2, "Remove", null, () -> remove(g));
        s.show();
    }

    private void saves(Game g) {
        new Sheet(look, "Save files", g.shown(), null)
            .item(R.drawable.ic_download, "Import a save", "The one here now is kept.", () -> pick(IMPORT_SAVE, Intent.ACTION_OPEN_DOCUMENT, null))
            .item(R.drawable.ic_upload, "Export the save", null, () -> { if (g.save().isFile()) pick(EXPORT_SAVE, Intent.ACTION_CREATE_DOCUMENT, fileName(g) + ".sav"); else say("This game has no save yet."); })
            .item(R.drawable.ic_history, "Earlier saves", null, () -> earlier(g))
            .item(R.drawable.ic_microchip, "Save chip", TYPE_NAMES[chip(g)], () -> saveType(g)).show();
    }

    private void createRemaster(Game g) {
        int n = Remaster.textures(g).length;
        look.dialog().setTitle("Create remastered file").setMessage("One file with the game, its remastered textures, the picture settings and your save. It holds the game itself, so keep it to yourself.\n\n"
                + (n == 0 ? "No textures have been remastered yet. They are made as you play, so play for a while first." : n + " remastered textures so far. Only places you have visited are in it: play on and create it again to add more."))
            .setPositiveButton("Create", (d, w) -> pick(EXPORT_REMASTER, Intent.ACTION_CREATE_DOCUMENT, fileName(g) + ".twinhd")).setNegativeButton("Cancel", null).show();
    }

    private static String fileName(Game g) { return g.shown().replaceAll("[^\\p{L}\\p{N} ._-]", "").trim(); }

    private void earlier(Game g) {
        List<File> all = g.keptSaves();
        if (all.isEmpty()) { say("There are no earlier saves yet. A copy is kept each time you start the game."); return; }
        String[] names = new String[all.size()];
        for (int i = 0; i < names.length; i++) names[i] = all.get(i).getName().replace(".sav", "").replace('.', ':');
        new Sheet(look, "Go back to a save", g.shown(), null).choice(names, -1, i ->
            look.dialog().setTitle("Go back to " + names[i] + "?").setMessage("The current save is kept in this list.").setPositiveButton("Go back", (e, w) -> {
                try (InputStream in = Game.open(all.get(i))) { g.replaceSave(in); say("Done. The game starts from that save."); }
                catch (IOException x) { say("That did not work: " + x.getMessage()); }
            }).setNegativeButton("Cancel", null).show()).show();
    }

    private static int chip(Game g) { return Math.max(0, java.util.Arrays.asList(TYPES).indexOf(g.readSaveType())); }
    private void saveType(Game g) {
        new Sheet(look, "Save chip", "Automatic is right for nearly every game.", null).choice(TYPE_NAMES, chip(g), i -> {
            try {
                if (i == 0) Files.deleteIfExists(g.saveType().toPath());
                else Files.write(g.saveType().toPath(), TYPES[i].getBytes(StandardCharsets.US_ASCII));
                Files.deleteIfExists(g.state("auto").toPath());
            } catch (IOException e) { say("Could not store the setting: " + e.getMessage()); }
        }).show();
    }

    private void remove(Game g) {
        look.dialog().setTitle("Remove " + g.shown() + "?").setMessage("This deletes its save, save states and remastered textures from this device too. Export the save first if you want to keep it.")
            .setPositiveButton("Remove", (d, w) -> { g.delete(); reload(); }).setNegativeButton("Cancel", null).show();
    }

    /** Says so when the last game crashed, once, and offers its log. */
    private void afterCrash() {
        long seen = ui.getLong("exitSeen", 0);
        for (ApplicationExitInfo x : getSystemService(ActivityManager.class).getHistoricalProcessExitReasons(getPackageName(), 0, 8)) {
            if (x.getTimestamp() <= seen) break;        // newest first
            if (!String.valueOf(x.getProcessName()).endsWith(":game")) continue;
            int r = x.getReason();
            if (r != ApplicationExitInfo.REASON_CRASH && r != ApplicationExitInfo.REASON_CRASH_NATIVE && r != ApplicationExitInfo.REASON_ANR && r != ApplicationExitInfo.REASON_LOW_MEMORY) continue;
            ui.edit().putLong("exitSeen", x.getTimestamp()).apply();
            Game last = null;
            for (Game g : games) if (last == null || g.log().lastModified() > last.log().lastModified()) last = g;
            if (last == null || !last.log().isFile()) return;
            Game g = last;
            String why = r == ApplicationExitInfo.REASON_LOW_MEMORY ? "Android closed it to free memory." : r == ApplicationExitInfo.REASON_ANR ? "It stopped responding." : "It crashed.";
            look.dialog().setTitle(g.shown() + " stopped").setMessage(why + " The log says where. Your save is as the game last wrote it.")
                .setPositiveButton("Export log", (d, w) -> { picked = g; pick(EXPORT_LOG, Intent.ACTION_CREATE_DOCUMENT, fileName(g) + "-log.txt"); }).setNegativeButton("Close", null).show();
            return;
        }
    }

    // ---- files coming and going ----

    private void pick(int request, String action, String name) {
        Intent i = new Intent(action).addCategory(Intent.CATEGORY_OPENABLE).setType(request == COVER ? "image/*" : name == null ? "*/*" : "application/octet-stream");
        if (name != null) i.putExtra(Intent.EXTRA_TITLE, name);
        if (request == ADD) i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        try { startActivityForResult(i, request); } catch (android.content.ActivityNotFoundException e) { say("This device has no file picker."); }
    }

    /** A ROM another app opens this one with (a launcher for games, a file manager): added if it is new, then played. */
    private void openGiven(Intent i) {
        Uri u = i == null || !Intent.ACTION_VIEW.equals(i.getAction()) ? null : i.getData();
        if (u == null) return;
        setIntent(new Intent());
        say("Opening the game…");
        new Thread(() -> {
            try {
                String name = nameOf(u);
                Game g = null;
                if (name == null || !name.toLowerCase(Locale.ROOT).endsWith(".zip")) try (InputStream in = getContentResolver().openInputStream(u)) { g = Game.find(this, in); }
                if (g == null) try (InputStream in = getContentResolver().openInputStream(u)) { g = Game.add(this, in, name); }
                Game got = g;
                got.readBanner();
                got.readMine();
                runOnUiThread(() -> { if (!isDestroyed()) startActivity(new Intent(this, GameActivity.class).putExtra("dir", got.dir.getPath()).putExtra("title", got.shown())); });
            } catch (IOException | RuntimeException e) { runOnUiThread(() -> say("That did not work: " + e.getMessage())); }
        }).start();
    }

    private static final class Found { Uri uri; String name; long size; }

    /** Looks through a folder for games that are not here yet, says how much that is, and copies them. */
    private void addFolder(Uri tree) {
        if (busy) return;
        busy = true;
        say("Looking through the folder…");
        new Thread(() -> {
            List<Found> all = new ArrayList<>();
            String bad = null;
            int here = 0;
            try {
                ArrayDeque<String> dirs = new ArrayDeque<>();
                dirs.add(DocumentsContract.getTreeDocumentId(tree));
                for (int n = 0; !dirs.isEmpty() && n < 2000; n++) {
                    Uri in = DocumentsContract.buildChildDocumentsUriUsingTree(tree, dirs.poll());
                    try (Cursor c = getContentResolver().query(in, new String[]{DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME, DocumentsContract.Document.COLUMN_MIME_TYPE, DocumentsContract.Document.COLUMN_SIZE}, null, null, null)) {
                        while (c != null && c.moveToNext()) {
                            String name = String.valueOf(c.getString(1)), low = name.toLowerCase(Locale.ROOT);
                            if (DocumentsContract.Document.MIME_TYPE_DIR.equals(c.getString(2))) { dirs.add(c.getString(0)); continue; }
                            if (!low.endsWith(".nds") && !low.endsWith(".zip") && !low.endsWith(".twinhd")) continue;
                            Found f = new Found();
                            f.uri = DocumentsContract.buildDocumentUriUsingTree(tree, c.getString(0)); f.name = name; f.size = c.getLong(3);
                            if (low.endsWith(".nds")) try (InputStream s = getContentResolver().openInputStream(f.uri)) { if (Game.find(this, s) != null) { here++; continue; } }
                            all.add(f);
                        }
                    }
                }
            } catch (IOException | RuntimeException e) { bad = e.getMessage(); }
            String why = bad;
            int had = here;
            runOnUiThread(() -> {
                busy = false;
                if (isDestroyed()) return;
                if (all.isEmpty()) { say(why != null ? "That did not work: " + why : had > 0 ? "All its games are here already." : "There are no .nds, .zip or .twinhd files in it."); return; }
                long size = 0;
                for (Found f : all) size += f.size;
                look.dialog().setTitle(all.size() == 1 ? "Add 1 game?" : "Add " + all.size() + " games?").setMessage("Copying them takes " + (size >> 20) + " MB of storage. The files in the folder stay where they are.")
                    .setPositiveButton("Add", (d, w) -> { List<Uri> u = new ArrayList<>(); for (Found f : all) u.add(f.uri); addAll(u); }).setNegativeButton("Cancel", null).show();
            });
        }).start();
    }

    private void addAll(List<Uri> uris) {
        AlertDialog d = look.dialog().setTitle("Adding games").setMessage("1 of " + uris.size()).setCancelable(false).create();
        d.show();
        new Thread(() -> {
            int ok = 0;
            String bad = null;
            for (int i = 0; i < uris.size(); i++) {
                int n = i + 1;
                runOnUiThread(() -> d.setMessage(n + " of " + uris.size()));
                String name = null;
                try { name = nameOf(uris.get(i)); try (InputStream in = getContentResolver().openInputStream(uris.get(i))) { Game.add(this, in, name); } ok++; }
                catch (IOException | RuntimeException e) { bad = (name == null ? "A file" : name) + ": " + e.getMessage(); }
            }
            int good = ok;
            String why = bad;
            runOnUiThread(() -> {
                if (isDestroyed()) return;
                d.dismiss();
                if (why != null) look.dialog().setTitle(good + " of " + uris.size() + " added").setMessage(why).setPositiveButton("Close", null).show();
                reload();
            });
        }).start();
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == SETTINGS) { if ((result == RESULT_OK || result == SettingsActivity.RESULT_FOLDER) && data != null && data.getData() != null) addFolder(data.getData()); return; }
        if (result != RESULT_OK || data == null) return;
        List<Uri> uris = new ArrayList<>();
        if (data.getClipData() != null) for (int i = 0; i < data.getClipData().getItemCount(); i++) uris.add(data.getClipData().getItemAt(i).getUri());
        else if (data.getData() != null) uris.add(data.getData());
        if (uris.isEmpty()) return;
        if (look == null) look = new Look(this, settings.get("theme"));
        if (request == ADD) { addAll(uris); return; }
        Game g = picked;
        if (g == null) return;
        Uri u = uris.get(0);
        new Thread(() -> {
            String msg;
            try {
                if (request == IMPORT_SAVE) {
                    try (InputStream in = getContentResolver().openInputStream(u)) { g.replaceSave(in); }
                    msg = "Save imported.";
                } else if (request == EXPORT_REMASTER) {
                    try (OutputStream out = getContentResolver().openOutputStream(u, "wt")) { msg = "Done: the game and " + Remaster.pack(g, Settings.of(this, g), out) + " textures in one file."; }
                } else if (request == COVER) {
                    Bitmap b;
                    try (InputStream in = getContentResolver().openInputStream(u)) { b = BitmapFactory.decodeStream(in); }
                    if (b == null) throw new IOException("this is not a picture");
                    int w = Math.min(640, b.getWidth());
                    Game.writePicture(Covers.own(g), Bitmap.createScaledBitmap(b, w, Math.max(1, b.getHeight() * w / b.getWidth()), true));
                    msg = null;
                } else {
                    try (OutputStream out = getContentResolver().openOutputStream(u, "wt")) {
                        for (File f : request == EXPORT_LOG ? new File[]{g.log(), g.lastLog()} : new File[]{g.save()}) {
                            if (!f.isFile()) continue;
                            if (f.equals(g.lastLog())) out.write("\n\n======== the run before ========\n".getBytes(StandardCharsets.UTF_8));
                            try (InputStream in = Game.open(f)) { Game.copy(in, out); }
                        }
                    }
                    msg = "Exported.";
                }
            } catch (IOException | RuntimeException e) { msg = "That did not work: " + e.getMessage(); }
            String m = msg;
            runOnUiThread(() -> { if (m != null) say(m); if (!isDestroyed()) reload(); });
        }).start();
    }

    private String nameOf(Uri u) {
        if ("file".equals(u.getScheme())) return u.getLastPathSegment();
        try (Cursor c = getContentResolver().query(u, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            return c != null && c.moveToFirst() ? c.getString(0) : null;
        }
    }
}
