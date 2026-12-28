package dev.recompds;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Presentation;
import android.content.ContentValues;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.hardware.display.DisplayManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;
import android.os.SystemClock;
import android.provider.MediaStore;
import android.view.Display;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.File;
import java.io.FileWriter;
import java.io.IOException;
import java.io.OutputStream;
import java.io.PrintWriter;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** A game: the top screen here and the bottom one on the device's second display, or both here when there is one display. */
public final class GameActivity extends Activity implements DisplayManager.DisplayListener {
    private static final int A = 1, B = 2, SELECT = 4, START = 8, RIGHT = 16, LEFT = 32, UP = 64, DOWN = 128, RIGHT_TOP = 256, L = 512, X = 1024, Y = 2048, BLOW = 1 << 12, LID = 1 << 13;
    private static final Map<String, Integer> BUTTONS = Map.ofEntries(Map.entry("a", A), Map.entry("b", B), Map.entry("select", SELECT), Map.entry("start", START), Map.entry("right", RIGHT), Map.entry("left", LEFT),
        Map.entry("up", UP), Map.entry("down", DOWN), Map.entry("r", RIGHT_TOP), Map.entry("l", L), Map.entry("x", X), Map.entry("y", Y), Map.entry("blow", BLOW));

    private final Handler ui = new Handler(Looper.getMainLooper());
    private Game game;
    private String title;
    private Look look;
    private Settings all, set;
    private DisplayManager displays;
    private FrameLayout root, over;             // over: the pages of the menu, when it is open
    private final List<View> pages = new ArrayList<>();        // those that are open, the last one in front; `over` may still have one on its way out
    private View wait;                          // before the game runs
    private LinearLayout screens;
    private TextView status;
    private ScreenView first, second;
    private Presentation other;
    private AlertDialog failed;
    private boolean started, front, swapped, upper, fast, lid;   // upper: the setting `swapped` last came from
    private int pressed, stick, held, shownOn = -1;
    private long since;                         // when this stretch of playing began; 0 while paused
    private final Map<Integer, String> keys = new HashMap<>();
    private String layout = "";                 // the settings the screens were laid out for

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        String dir = getIntent().getStringExtra("dir");
        if (dir == null) { finish(); return; }
        title = String.valueOf(getIntent().getStringExtra("title"));
        game = new Game(new File(dir));
        watchErrors();
        all = Settings.app(this);
        set = new Settings(game.settings(), all);
        look = new Look(this, all.get("theme"));
        swapped = upper = set.on("swapped");
        displays = getSystemService(DisplayManager.class);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        root = new FrameLayout(this);
        root.setBackgroundColor(Color.BLACK);
        screens = new LinearLayout(this);
        screens.setGravity(Gravity.CENTER);
        root.addView(screens, new FrameLayout.LayoutParams(-1, -1));
        status = look.text("", 13, Color.WHITE, true);
        status.setBackground(look.shape(0xA60F0E13, 14));
        status.setPadding(look.dp(12), look.dp(7), look.dp(12), look.dp(7));
        status.setVisibility(View.GONE);         // nothing over the picture that needn't be
        FrameLayout.LayoutParams sp = new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.START);
        sp.leftMargin = sp.topMargin = look.dp(10);
        root.addView(status, sp);
        over = new FrameLayout(this);
        over.setVisibility(View.GONE);
        root.addView(over, new FrameLayout.LayoutParams(-1, -1));
        wait = waitPage();
        root.addView(wait, new FrameLayout.LayoutParams(-1, -1));
        setContentView(root);
        getWindow().getDecorView().requestUnbufferedDispatch(InputDevice.SOURCE_CLASS_JOYSTICK);       // the stick and some D-pads: at once, as for touches
        root.post(this::hideBars);
        readKeys();
        new Thread(this::load).start();
    }

    /** Until the game runs: its picture and what is being done. */
    private View waitPage() {
        Look dark = new Look(this, "dark");
        Ambient page = new Ambient(dark);
        page.setClickable(true);
        game.readBanner();
        File art = Covers.of(game, all.get("cover"));
        if (art != null) page.to(art, 0);
        LinearLayout l = dark.column();
        l.setGravity(Gravity.CENTER_HORIZONTAL);
        if (art != null || game.icon != null) {
            ImageView v = new ImageView(this);
            if (art != null) { Covers.show(art, v); v.setScaleType(ImageView.ScaleType.CENTER_CROP); }
            else { android.graphics.drawable.BitmapDrawable d = new android.graphics.drawable.BitmapDrawable(getResources(), game.icon); d.setFilterBitmap(false); v.setImageDrawable(d); v.setPadding(dark.dp(22), dark.dp(22), dark.dp(22), dark.dp(22)); }
            v.setBackground(dark.shape(dark.raised, 18));
            v.setClipToOutline(true);
            v.setElevation(dark.dp(12));
            boolean box = art != null && all.get("cover").equals("box");
            l.addView(v, new LinearLayout.LayoutParams(dark.dp(art == null ? 112 : box ? 158 : 187), dark.dp(art == null ? 112 : 140)));
        }
        TextView t = dark.title(title, 22), m = dark.text(game.pack().isFile() ? "Starting" : "Compiling for this device. Only the first start takes this step.", 14, dark.quiet, false);
        t.setGravity(Gravity.CENTER); m.setGravity(Gravity.CENTER);
        l.addView(t, dark.below(22));
        l.addView(m, dark.below(8));
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(dark.dp(180), dark.dp(4));
        p.topMargin = dark.dp(24);
        l.addView(new LoadingBar(dark), p);
        FrameLayout.LayoutParams at = new FrameLayout.LayoutParams(-1, -2, Gravity.CENTER);
        at.leftMargin = at.rightMargin = dark.dp(32);
        // above the shade over the picture behind, which is a foreground
        FrameLayout both = new FrameLayout(this);
        both.addView(page, new FrameLayout.LayoutParams(-1, -1));
        both.addView(l, at);
        for (int i = 0; i < l.getChildCount(); i++) dark.enter(l.getChildAt(i), i * 2);
        return both;
    }

    private void load() {
        try { game.keepSave(); } catch (IOException e) { android.util.Log.w("RecompDS", "the save was not copied", e); }
        try { if (game.log().isFile()) Files.move(game.log().toPath(), game.lastLog().toPath(), StandardCopyOption.REPLACE_EXISTING); } catch (IOException ignored) { }
        String m = game.build(this, false);
        if (!m.startsWith("!")) {
            String e = start();
            if (e != null) {            // from another version of the app, or damaged: compile it again, once
                m = game.build(this, true);
                e = m.startsWith("!") ? m.substring(1) : start();
            }
            m = e == null ? "" : "!" + e;
        }
        String r = m;
        ui.post(() -> { if (isDestroyed()) return; if (r.startsWith("!")) fail(r.substring(1)); else ready(); });
    }

    private String start() {
        if (!game.textures().isDirectory() && !game.textures().mkdirs()) android.util.Log.w("RecompDS", "no storage for the textures");
        Native.textureDir(game.textures().getPath());
        Native.owner(set.get("name"), set.get("message"), set.number("colour"), set.number("language"), set.number("month"), set.number("day"));
        applyPlay();
        String e = Native.start(game.rom().getPath(), game.pack().getPath(), game.save().getPath(), game.readSaveType(), game.missed().getPath(), game.log().getPath(), about());
        if (e == null) Native.pause(true);
        return e;
    }

    private String about() {
        String v;
        try { v = getPackageManager().getPackageInfo(getPackageName(), 0).versionName; } catch (PackageManager.NameNotFoundException e) { v = "?"; }
        return "RecompDS " + v + ", " + Build.MANUFACTURER + " " + Build.MODEL + ", Android " + Build.VERSION.RELEASE + ", game " + game.dir.getName() + ", displays" + Displays.describe(displays);
    }

    /** An error in the app's own code also ends up in the game's log. */
    private void watchErrors() {
        Thread.UncaughtExceptionHandler before = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((t, e) -> {
            try (PrintWriter w = new PrintWriter(new FileWriter(game.log(), true))) { w.println("\nCRASH in the app:"); e.printStackTrace(w); } catch (IOException ignored) { }
            if (before != null) before.uncaughtException(t, e);
        });
    }

    private void ready() {
        started = true;
        View w = wait;
        wait = null;
        if (w != null) w.animate().alpha(0).setStartDelay(120).setDuration(320).withEndAction(() -> root.removeView(w));
        applyPicture();
        cheats();
        if (set.on("autoLoad") && game.state("auto").isFile()) {
            String e = Native.state(Native.FETCH, game.state("auto").getPath());
            if (e != null) say("The last state was not used: " + e + ".");
            else if (set.on("clockSync")) Native.state(Native.CLOCK, "");
        }
        layout();
        if (front && pages.isEmpty()) go();
        ui.postDelayed(this::tick, 1000);
    }

    private void fail(String why) {
        started = false;
        if (failed != null) return;
        failed = look.dialog().setTitle("The game cannot run").setMessage(why + "\n\nHold the game in the library to export the log.").setPositiveButton("Close", (d, w) -> finish()).setOnCancelListener(d -> finish()).show();
    }

    private void say(String s) { look.say(s); }

    private void tick() {
        if (isDestroyed() || !started) return;
        String s = Native.stats();
        if (s != null && s.startsWith("!")) { stopClock(); fail(s.substring(1)); return; }
        showStatus(s);
        ui.postDelayed(this::tick, 1000);
    }
    private void showStatus(String s) {
        int how = set.number("stats");
        String now = (fast ? "▶▶  " : "") + (lid ? "Lid closed  " : "") + (s == null || how == 0 ? "" : how == 1 && s.contains(" fps") ? s.substring(0, s.indexOf(" fps") + 4) : s);
        if (how > 1 && s != null && remastered() && !wide()) now += "\nsides: none, " + (set.on("hdWide") ? "“Whole pixels only” is on" : set.has("hdWide") ? "Widescreen is off in this game's own settings" : "Widescreen is off");
        if (!now.contentEquals(status.getText())) status.setText(now.trim());
        status.setVisibility(now.isEmpty() ? View.GONE : View.VISIBLE);
    }

    // ---- running and standing still ----

    private void go() { Native.pause(false); since = SystemClock.elapsedRealtime(); }
    private void stopClock() {
        if (since == 0) return;
        game.addPlayed((SystemClock.elapsedRealtime() - since) / 1000);
        since = 0;
    }
    private void halt() { releaseAll(); Native.pause(true); stopClock(); }

    private boolean remastered() { return set.on("remaster"); }
    /** The screens get all the room there is, for 3D that is wider than the DS's. */
    private boolean wide() { return remastered() && set.on("hdWide") && !set.get("size").equals("whole"); }
    /** Remaster on or off, for this game. */
    private void otherPicture() {
        String to = remastered() ? "0" : "1";
        set.set("remaster", to.equals(all.get("remaster")) ? null : to);
        apply();
        say(remastered() ? "Remaster on." : "Remaster off.");
    }

    private void applyPicture() {
        int what = (set.on("hdShading") ? 1 : 0) | (set.on("hdShadows") ? 2 : 0) | (set.on("hdRound") ? 4 : 0) | (set.on("hdWide") ? 8 : 0) | (set.on("hdSoften") ? 16 : 0) | (set.on("hdHud") ? 32 : 0) | set.number("hdRange") << 6;
        Native.remaster(remastered(), set.number("hdSize"), set.number("hdTextures"), what, set.number("hdDark"), set.raw("sun"), game.dir.getName().substring(0, Math.min(4, game.dir.getName().length())));
        String f = set.get("filter");
        Native.picture(set.number("scale"), set.number("smooth"), set.on("soften"), f.equals("smooth") ? 1 : f.equals("grid") ? 2 : f.equals("lines") ? 3 : 0, set.on("colours"), set.on("adapt"), set.get("renderer").equals("gpu"), set.number("textures"));
        Native.effect(set.number("effect"), set.number("strength"), set.number("effectOn"), set.number("effect") == Settings.OWN_EFFECT ? Settings.ownEffect(this) : null);
    }
    private void applyPlay() { Native.play(set.number("fast"), set.on("fastMute"), set.on("sound") ? set.number("volume") : 0, set.number("delay"), set.number("rewind"), set.number("clock")); }

    /** After a setting changed, while the menu is open. */
    private void apply() {
        applyPicture();
        applyPlay();
        readKeys();
        if (set.on("swapped") != upper) swapped = upper = set.on("swapped");
        if (!layoutKey().equals(layout)) layout();
        look = new Look(this, all.get("theme"));
        showStatus(Native.stats());
    }

    private void cheats() {
        List<String> on = new ArrayList<>();
        for (Game.Cheat c : game.cheats()) if (c.on) on.add(c.code);
        int bad = Native.cheats(on.toArray(new String[0]));
        if (bad > 0) say(bad + (bad == 1 ? " code" : " codes") + " could not be read.");
    }

    // ---- the two screens ----

    private String layoutKey() { return swapped + "" + wide() + set.get("size") + set.get("alignUpper") + set.get("alignLower") + set.get("single") + set.get("gap") + set.get("buzz") + set.get("direct"); }

    private ScreenView screen(android.content.Context c, int which) { return new ScreenView(c, which, wide() ? "wide" : set.get("size"), set.on("buzz")); }
    private int align(String key) { String v = set.get(key); return Gravity.CENTER_HORIZONTAL | (v.equals("top") ? Gravity.TOP : v.equals("bottom") ? Gravity.BOTTOM : Gravity.CENTER_VERTICAL); }

    private void layout() {
        if (!started) return;
        layout = layoutKey();
        Native.touch(false, 0, 0);
        closeOther();
        screens.removeAllViews();
        Native.direct(set.on("direct"));
        Native.wide(wide());
        Display d = Displays.second(this, displays);
        shownOn = d == null ? -1 : d.getDisplayId();
        first = screen(this, swapped ? 1 : 0);
        second = null;
        if (d != null) {
            Presentation p = new Presentation(this, d);
            second = screen(p.getContext(), swapped ? 0 : 1);
            FrameLayout f = new FrameLayout(p.getContext());
            f.setBackgroundColor(Color.BLACK);
            f.addView(second, new FrameLayout.LayoutParams(-1, -1, align("alignLower")));
            p.setContentView(f);
            p.setCancelable(false);
            if (p.getWindow() != null)      // touched, but the buttons stay with this window
                p.getWindow().addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON | WindowManager.LayoutParams.FLAG_FULLSCREEN);
            try {
                p.show();
                other = p;
                f.setSystemUiVisibility(View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
            } catch (WindowManager.InvalidDisplayException e) { p.dismiss(); second = null; }
        }
        if (other != null) { addScreen(first, 1, 0, align("alignUpper")); return; }
        String how = set.get("single");
        boolean stack = how.equals("stack");
        screens.setOrientation(stack ? LinearLayout.VERTICAL : LinearLayout.HORIZONTAL);
        int gap = look.dp(set.number("gap")), near = Gravity.CENTER;
        if (!how.equals("one")) near = stack ? Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL : Gravity.END | Gravity.CENTER_VERTICAL;      // the screens meet in the middle
        addScreen(first, how.equals("large") ? 2.4f : 1, 0, near);
        if (how.equals("one")) return;
        second = screen(this, swapped ? 0 : 1);
        addScreen(second, 1, gap, stack ? Gravity.TOP | Gravity.CENTER_HORIZONTAL : Gravity.START | Gravity.CENTER_VERTICAL);
    }

    private void addScreen(ScreenView v, float share, int gap, int where) {
        FrameLayout f = new FrameLayout(this);
        f.addView(v, new FrameLayout.LayoutParams(-1, -1, where));
        boolean stack = screens.getOrientation() == LinearLayout.VERTICAL;
        LinearLayout.LayoutParams p = stack ? new LinearLayout.LayoutParams(-1, 0, share) : new LinearLayout.LayoutParams(0, -1, share);
        if (stack) p.topMargin = gap; else p.leftMargin = gap;
        screens.addView(f, p);
    }

    private void swapScreens() {
        swapped = !swapped;
        layout = layoutKey();
        Native.touch(false, 0, 0);
        first.show(-1); if (second != null) second.show(-1);
        first.show(swapped ? 1 : 0); if (second != null) second.show(swapped ? 0 : 1);
    }

    private void closeOther() { if (other != null) { other.dismiss(); other = null; } }

    // a TV, a cast or a screen recording also comes through here: only another second screen changes the layout
    private void displaysChanged() { Display d = Displays.second(this, displays); if (started && (d == null ? -1 : d.getDisplayId()) != shownOn) layout(); }
    @Override public void onDisplayAdded(int id) { displaysChanged(); }
    @Override public void onDisplayRemoved(int id) { displaysChanged(); }
    @Override public void onDisplayChanged(int id) { displaysChanged(); }

    // ---- the buttons ----

    private void readKeys() {
        keys.clear();
        for (Settings.Item i : Settings.SECTIONS.get("Controls")) if (i.kind == Settings.KEY && set.number(i.key) != 0) keys.put(set.number(i.key), i.key.substring(4));
        if (!set.on("swapButtons")) return;
        for (Map.Entry<Integer, String> e : keys.entrySet()) { String v = e.getValue(); e.setValue(v.equals("a") ? "b" : v.equals("b") ? "a" : v.equals("x") ? "y" : v.equals("y") ? "x" : v); }
    }

    private void send() { Native.keys(pressed | stick | (lid ? LID : 0)); }

    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        int code = e.getKeyCode();
        boolean down = e.getAction() == KeyEvent.ACTION_DOWN;
        if (!pages.isEmpty()) {         // the menu's: Android moves the ring and presses
            int plain = Look.plain(code);
            if (down) held = code;
            if (plain == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_BUTTON_MODE) { if (!down && held == code && !e.isCanceled()) back(); return true; }
            return super.dispatchKeyEvent(plain == code ? e : Look.as(plain, e));
        }
        if (code == KeyEvent.KEYCODE_BACK) { if (!down && !e.isCanceled()) openMenu(); return true; }
        String what = keys.get(code);
        if (what == null) return super.dispatchKeyEvent(e);
        Integer bit = BUTTONS.get(what);
        if (bit != null) {
            pressed = down ? pressed | bit : pressed & ~bit;
            send();
            return true;
        }
        if (!started || e.getRepeatCount() > 0) return true;
        switch (what) {
            case "fast": if (!set.on("fastToggle")) setFast(down); else if (down) setFast(!fast); break;
            case "rewind":
                if (down && set.number("rewind") == 0) say("Rewind is off. Turn it on in the settings.");
                else if (set.number("rewind") != 0) { Native.rewind(down); if (!down && set.on("clockSync")) Native.state(Native.CLOCK, ""); }
                break;
            default: if (down) shortcut(what);
        }
        return true;
    }

    private void shortcut(String what) {
        switch (what) {
            case "swap": swapScreens(); break;
            case "menu": openMenu(); break;
            case "lid": lid = !lid; send(); showStatus(Native.stats()); break;
            case "shot": screenshot(); break;
            case "picture": otherPicture(); break;
            case "quickSave": store("quick"); break;
            case "quickLoad": fetch("quick"); break;
            default: break;
        }
    }

    @Override public boolean onGenericMotionEvent(MotionEvent e) {
        if (!e.isFromSource(InputDevice.SOURCE_JOYSTICK) || e.getActionMasked() != MotionEvent.ACTION_MOVE || !pages.isEmpty()) return super.onGenericMotionEvent(e);
        boolean on = set.on("stick");
        float x = on ? e.getAxisValue(MotionEvent.AXIS_X) : 0, y = on ? e.getAxisValue(MotionEvent.AXIS_Y) : 0, hx = e.getAxisValue(MotionEvent.AXIS_HAT_X), hy = e.getAxisValue(MotionEvent.AXIS_HAT_Y);
        stick = (x > .45f || hx > .5f ? RIGHT : 0) | (x < -.45f || hx < -.5f ? LEFT : 0) | (y > .45f || hy > .5f ? DOWN : 0) | (y < -.45f || hy < -.5f ? UP : 0);
        send();
        return true;
    }

    private void setFast(boolean on) { fast = on; Native.fastForward(on); if (started) showStatus(Native.stats()); }
    private void releaseAll() {
        pressed = stick = 0;
        if (fast && !set.on("fastToggle")) setFast(false);
        Native.rewind(false);
        send();
        Native.touch(false, 0, 0);
    }

    // ---- save states and pictures ----

    private Bitmap picture() {
        int[] px = new int[256 * 384];
        Native.shot(px);
        for (int i = 0; i < px.length; i++) px[i] |= 0xFF000000;
        return Bitmap.createBitmap(px, 256, 384, Bitmap.Config.ARGB_8888);
    }
    private boolean store(String slot) {
        File f = game.state(slot);
        if (!f.getParentFile().isDirectory() && !f.getParentFile().mkdirs()) { say("There is no storage for the state."); return false; }
        String e = Native.state(Native.STORE, f.getPath());
        if (e == null) Game.writePicture(game.stateShot(slot), picture());
        say(e == null ? "State saved." : "The state was not saved: " + e + ".");
        return e == null;
    }
    private boolean fetch(String slot) {
        String e = Native.state(Native.FETCH, game.state(slot).getPath());
        if (e == null && set.on("clockSync")) Native.state(Native.CLOCK, "");
        say(e == null ? "State loaded." : "The state was not loaded: " + e + ".");
        return e == null;
    }

    private void screenshot() {
        ContentValues v = new ContentValues();
        v.put(MediaStore.MediaColumns.DISPLAY_NAME, title.replaceAll("[^\\p{L}\\p{N} ._-]", "").trim() + " " + java.time.LocalDateTime.now().format(java.time.format.DateTimeFormatter.ofPattern("yyyy-MM-dd HH.mm.ss", java.util.Locale.ROOT)) + ".png");
        v.put(MediaStore.MediaColumns.MIME_TYPE, "image/png");
        v.put(MediaStore.MediaColumns.RELATIVE_PATH, Environment.DIRECTORY_PICTURES + "/RecompDS");
        try {
            Uri u = getContentResolver().insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, v);
            if (u == null) throw new IOException("no storage");
            try (OutputStream out = getContentResolver().openOutputStream(u)) { picture().compress(Bitmap.CompressFormat.PNG, 100, out); }
            say("Saved in Pictures/RecompDS.");
        } catch (IOException | RuntimeException e) { say("The screenshot was not saved: " + e.getMessage()); }
    }

    // ---- the menu, over the standing game ----

    private void open(View page) {
        View at = getCurrentFocus(), under = pages.isEmpty() ? null : pages.get(pages.size() - 1);
        if (under != null && at != null) under.setTag(at);       // to come back to
        page.setClickable(true);        // taps don't fall through
        page.setFocusable(false);       // clickable alone would let the page take the focus from what is on it
        over.addView(page, new FrameLayout.LayoutParams(-1, -1));
        pages.add(page);
        over.setVisibility(View.VISIBLE);
        page.setAlpha(0);
        page.animate().alpha(1).setDuration(200);
        if (under != null) {
            page.setTranslationX(look.dp(36));
            page.animate().translationX(0).setDuration(280).setInterpolator(Look.OUT);
            under.animate().alpha(0).setDuration(160).withEndAction(() -> { if (!pages.isEmpty() && pages.get(pages.size() - 1) != under) under.setVisibility(View.GONE); });
        }
        Look.first(page);
    }
    private void back() {
        if (pages.isEmpty()) return;
        View page = pages.remove(pages.size() - 1), under = pages.isEmpty() ? null : pages.get(pages.size() - 1);
        ((ViewGroup) page).setDescendantFocusability(ViewGroup.FOCUS_BLOCK_DESCENDANTS);
        page.clearFocus();
        page.setClickable(false);
        page.animate().alpha(0).translationX(under == null ? 0 : look.dp(36)).setInterpolator(null).setDuration(under == null ? 160 : 150).withEndAction(() -> { over.removeView(page); if (pages.isEmpty()) over.setVisibility(View.GONE); });
        if (under != null) {
            under.animate().cancel();
            under.setVisibility(View.VISIBLE);
            under.animate().alpha(1).setDuration(200).withEndAction(null);
            if (!(under.getTag() instanceof View) || !Look.focus((View) under.getTag())) Look.first(under);
            return;
        }
        View panel = page.findViewWithTag("panel");
        if (panel != null) panel.animate().translationX(-look.dp(48)).setDuration(160);
        hideBars();
        if (front && started) go();
    }
    private void closeMenu() { while (!pages.isEmpty()) back(); }

    private void openMenu() {
        if (!started) { finish(); return; }
        if (!pages.isEmpty()) return;
        halt();
        game.readMine();
        open(menuPage());
    }

    private LinearLayout sheet() { LinearLayout l = look.column(); l.setBackgroundColor(look.dark ? 0xF50F0E13 : 0xF7F4F3F7); return l; }

    /** At the side, so that the game stays in sight. */
    private View menuPage() {
        boolean broad = getResources().getConfiguration().screenWidthDp >= 560;
        FrameLayout page = new FrameLayout(this);
        page.setBackground(new android.graphics.drawable.GradientDrawable(android.graphics.drawable.GradientDrawable.Orientation.LEFT_RIGHT, new int[]{0xE6080709, 0x8C080709, 0x59080709}));
        page.setOnClickListener(v -> back());
        LinearLayout panel = look.column();
        panel.setTag("panel");
        panel.setBackground(look.shape(look.dark ? 0xF717161C : 0xFAFFFFFF, 24));
        panel.setClickable(true); panel.setFocusable(false);

        LinearLayout head = look.row();
        head.setPadding(look.dp(18), look.dp(16), look.dp(18), look.dp(10));
        File art = Covers.of(game, all.get("cover"));
        if (art != null) {
            ImageView v = new ImageView(this);
            Covers.show(art, v);
            v.setScaleType(ImageView.ScaleType.CENTER_CROP);
            v.setBackground(look.shape(look.raised, 10));
            v.setClipToOutline(true);
            LinearLayout.LayoutParams p = look.square(44, 0);
            p.rightMargin = look.dp(14);
            head.addView(v, p);
        }
        LinearLayout words = look.column();
        words.addView(look.oneLine(look.title(title, 17)));
        words.addView(look.oneLine(look.text("Paused, played " + Look.time(game.seconds), 13, look.quiet, false)), look.below(5));
        head.addView(words, Look.share());
        panel.addView(head);

        LinearLayout list = look.column();
        list.setPadding(look.dp(8), 0, look.dp(8), look.dp(10));
        List<View> lines = new ArrayList<>();
        lines.add(look.item(R.drawable.ic_play, "Resume", null, look.text, null, this::back));
        lines.add(look.item(R.drawable.ic_save, "Save state", null, look.text, null, () -> open(statesPage(true))));
        lines.add(look.item(R.drawable.ic_folder_open, "Load state", null, look.text, null, () -> open(statesPage(false))));
        Toggle on = new Toggle(look, remastered());
        View remaster = look.item(R.drawable.ic_sparkles, "Remaster", null, look.text, on, () -> { otherPicture(); on.set(remastered()); on.postDelayed(this::closeMenu, 190); });
        remaster.setContentDescription("Remaster, " + (remastered() ? "on" : "off"));
        lines.add(remaster);
        lines.add(look.item(R.drawable.ic_settings, "Settings", null, look.text, null, () -> {
            SettingsView v = new SettingsView(look, title, all, set, true, this::apply, null, this::back);
            v.setBackgroundColor(look.back);
            open(v);
        }));
        lines.add(look.item(R.drawable.ic_camera, "Screenshot", null, look.text, null, () -> { screenshot(); closeMenu(); }));
        lines.add(look.item(R.drawable.ic_log_out, "Quit", null, look.text, null, () -> { if (set.on("autoSave")) finish(); else confirm("Quit the game?", "What you did since you last saved in the game is lost.", "Quit", this::finish); }));
        for (int i = 0; i < lines.size(); i++) {
            View v = lines.get(i);
            list.addView(v, look.below(i == 0 ? 0 : 1));
            v.setAlpha(0); v.setTranslationX(-look.dp(18));
            v.animate().alpha(1).translationX(0).setStartDelay(40 + i * 22L).setDuration(260).setInterpolator(Look.OUT);
        }
        ScrollView s = Look.still(new ScrollView(this));
        s.setVerticalScrollBarEnabled(false);
        s.addView(list, new FrameLayout.LayoutParams(-1, -2));
        panel.addView(s, new LinearLayout.LayoutParams(-1, -2, 1));
        FrameLayout.LayoutParams at = new FrameLayout.LayoutParams(broad ? look.dp(312) : -1, -2, broad ? Gravity.START | Gravity.CENTER_VERTICAL : Gravity.BOTTOM);
        at.leftMargin = at.topMargin = at.bottomMargin = look.dp(14);
        if (!broad) at.rightMargin = look.dp(14);
        page.addView(panel, at);
        if (broad) {
            LinearLayout h = new Look(this, "dark").hints("A", "Choose", "B", "Back to the game");
            h.setPadding(look.dp(12), look.dp(8), look.dp(16), look.dp(8));
            h.setBackground(look.shape(0xCC0F0E13, 18));
            FrameLayout.LayoutParams hp = new FrameLayout.LayoutParams(-2, -2, Gravity.BOTTOM | Gravity.END);
            hp.rightMargin = hp.bottomMargin = look.dp(14);
            page.addView(h, hp);
        }
        panel.setTranslationX(-look.dp(64));
        panel.animate().translationX(0).setDuration(320).setInterpolator(Look.OUT);
        return page;
    }

    private void rows(LinearLayout body, List<View> views, int columns, int gap) {
        for (int i = 0; i < views.size(); i += columns) {
            LinearLayout r = new LinearLayout(this);
            r.setClipChildren(false);
            for (int k = i; k < i + columns; k++) {
                LinearLayout.LayoutParams p = k < views.size() ? Look.share() : new LinearLayout.LayoutParams(0, 1, 1);
                if (k > i) p.leftMargin = look.dp(gap);
                r.addView(k < views.size() ? views.get(k) : new View(this), p);
            }
            body.addView(r, look.below(i == 0 ? 16 : gap));
        }
    }

    private void confirm(String what, String more, String yes, Runnable then) {
        look.dialog().setTitle(what).setMessage(more).setPositiveButton(yes, (d, w) -> then.run()).setNegativeButton("Cancel", null).show();
    }

    private View statesPage(boolean save) {
        LinearLayout page = sheet(), body = look.column();
        body.setPadding(look.dp(24), look.dp(16), look.dp(24), look.dp(16));
        body.setClipChildren(false);
        LinearLayout head = look.row();
        head.addView(look.button(R.drawable.ic_arrow_left, "Back", this::back), look.square(40, 0));
        head.addView(look.title(save ? "Save state" : "Load state", 24), look.after(14));
        body.addView(head);
        List<View> cards = new ArrayList<>();
        for (int i = 1; i <= 8; i++) cards.add(slot("" + i, "Slot " + i, save));
        if (!save) { cards.add(slot("quick", "Quick state", false)); cards.add(slot("auto", "On leaving", false)); }
        rows(body, cards, getResources().getConfiguration().screenWidthDp >= 560 ? 4 : 2, 14);
        for (int i = 0; i < cards.size(); i++) look.enter(cards.get(i), i);
        page.post(() -> { for (View v : cards) if (v.isFocusable()) { Look.focus(v); break; } });       // not on the arrow
        body.addView(look.text(save ? "A state is the whole console at this moment. The game's own save is safer for the long run: states may not survive an update of RecompDS." : "Loading a state also brings back the game's save from that time.", 13, look.quiet, false), look.below(12));
        ScrollView s = Look.still(new ScrollView(this));
        s.setVerticalScrollBarEnabled(false);
        s.addView(body, new FrameLayout.LayoutParams(-1, -2));
        page.addView(s, new LinearLayout.LayoutParams(-1, 0, 1));
        page.addView(look.hints("A", save ? "Save here" : "Load", "B", "Back"));
        return page;
    }

    private View slot(String slot, String name, boolean save) {
        File f = game.state(slot);
        boolean used = f.isFile();
        LinearLayout c = look.column();
        c.setBackground(look.shape(look.card, 16));
        c.setClipToOutline(true);
        FrameLayout pic = new FrameLayout(this);
        pic.setBackgroundColor(look.raised);
        Bitmap b = used ? BitmapFactory.decodeFile(game.stateShot(slot).getPath()) : null;
        if (b != null) {
            ImageView v = new ImageView(this);
            v.setImageBitmap(b.getHeight() == 384 ? Bitmap.createBitmap(b, 0, 0, 256, 192) : b);
            v.setScaleType(ImageView.ScaleType.CENTER_CROP);
            pic.addView(v, new FrameLayout.LayoutParams(-1, -1));
        } else pic.addView(look.icon(save ? R.drawable.ic_plus : R.drawable.ic_save, look.quiet), new FrameLayout.LayoutParams(look.dp(24), look.dp(24), Gravity.CENTER));
        c.addView(pic, new LinearLayout.LayoutParams(-1, look.dp(96)));
        LinearLayout words = look.column();
        words.setPadding(look.dp(12), look.dp(10), look.dp(12), look.dp(11));
        words.addView(look.oneLine(look.text(name, 14, look.text, true)));
        words.addView(look.oneLine(look.text(used ? java.time.Instant.ofEpochMilli(f.lastModified()).atZone(java.time.ZoneId.systemDefault()).format(java.time.format.DateTimeFormatter.ofPattern("d MMM, HH:mm")) : "Empty", 12, look.quiet, false)), look.below(4));
        c.addView(words);
        look.ring(c, 16, 1.04f, null);
        if (!save && !used) { pic.setAlpha(.45f); words.setAlpha(.45f); c.setFocusable(false); }
        c.setOnClickListener(v -> {
            if (!save) { if (used && fetch(slot)) closeMenu(); }
            else if (used) confirm("Replace this state?", name + " already holds one.", "Replace", () -> { if (store(slot)) closeMenu(); });
            else if (store(slot)) closeMenu();
        });
        return c;
    }

    private void hideBars() {
        WindowInsetsController c = getWindow().getInsetsController();
        if (c == null) return;
        c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        c.hide(WindowInsets.Type.systemBars());
    }

    // ---- coming and going ----

    @Override protected void onStart() { super.onStart(); if (displays != null) displays.registerDisplayListener(this, ui); if (over != null) layout(); }
    @Override protected void onResume() {
        super.onResume();
        front = true;
        hideBars();
        if (!started) return;
        if (set.on("clockSync")) Native.state(Native.CLOCK, "");
        if (pages.isEmpty()) go();
    }
    @Override protected void onPause() {        // the save is on disk when this returns, and the library has its picture
        front = false;
        if (started) { halt(); Game.writePicture(game.shot(), picture()); }
        super.onPause();
    }
    @Override protected void onStop() {
        if (displays != null) displays.unregisterDisplayListener(this);
        if (started && set.on("autoSave")) {
            File f = game.state("auto");
            if (f.getParentFile().isDirectory() || f.getParentFile().mkdirs())
                if (Native.state(Native.STORE, f.getPath()) == null) Game.writePicture(game.stateShot("auto"), picture());
        }
        closeOther();
        super.onStop();
    }

    @Override protected void onDestroy() {
        super.onDestroy();
        if (game == null) return;
        Native.stop();
        Process.killProcess(Process.myPid());       // the machine is one per process: the next game gets a new one
    }
}
