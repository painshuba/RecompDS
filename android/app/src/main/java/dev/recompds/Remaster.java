package dev.recompds;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.zip.Deflater;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

/**
 * The one file that holds a remastered game, as TwinRemaster has it too: a .twinhd is a .zip with game.nds, remaster.txt (how it looks), the
 * textures as PNG and the save. A texture can be repainted in any picture editor and put back under its name.
 */
final class Remaster {
    static final String ROM = "game.nds";
    private static final String LOOK = "remaster.txt", SAVE = "game.sav", TEXTURES = "textures/";
    private static final long MOST = 4L << 30;      // unpacked: a damaged or hostile file must not fill the storage
    private static final String[] TEXTURE = {"original", "smooth", "painted"}, RANGE = {"normal", "far", "farthest"};
    private Remaster() {}

    private static String yes(boolean b) { return b ? "yes" : "no"; }

    private static String text(Settings s) {
        String more = s.raw("sun").isEmpty() ? "" : "sun=" + s.raw("sun") + "\n";
        if (s.number("hdDark") >= 0) more += "shadow=0." + s.number("hdDark") / 10 + "\n";
        return "picture=" + (s.on("remaster") ? "remastered" : "original") + "\nsize=" + s.number("hdSize") + "\ntextures=" + TEXTURE[s.number("hdTextures")] + "\nrounded2d=" + yes(s.on("hdSoften"))
            + "\nshading=" + yes(s.on("hdShading")) + "\nshadows=" + yes(s.on("hdShadows")) + "\nround=" + yes(s.on("hdRound")) + "\nwide=" + yes(s.on("hdWide")) + "\nrange=" + RANGE[s.number("hdRange")] + "\nhud=" + yes(s.on("hdHud")) + "\nswap=" + yes(s.on("swapped")) + "\n" + more;
    }

    /** What a remaster.txt says becomes the game's own settings. Anything unknown is passed over. */
    private static void read(String text, Settings s) {
        for (String l : text.split("\\R")) {
            String[] p = l.split("=", 2);
            if (p.length < 2) continue;
            String v = p[1].trim(), on = v.matches("(?i)yes|on|true|1") ? "1" : v.matches("(?i)no|off|false|0") ? "0" : null;       // null: another word, and the usual setting stays
            switch (p[0].trim()) {
                case "picture": s.set("remaster", v.equals("original") ? "0" : "1"); break;
                case "size": if (v.matches("[234]")) s.set("hdSize", v); break;
                case "textures": s.set("hdTextures", v.equals("original") ? "0" : v.equals("smooth") ? "1" : "2"); break;
                case "rounded2d": s.set("hdSoften", on); break;
                case "shading": s.set("hdShading", on); break;
                case "shadows": s.set("hdShadows", on); break;
                case "round": s.set("hdRound", on); break;
                case "wide": s.set("hdWide", on); break;
                case "range": for (int i = 0; i < 3; i++) if (v.equals(RANGE[i])) s.set("hdRange", String.valueOf(i)); break;
                case "hud": s.set("hdHud", on); break;
                case "swap": s.set("swapped", on); break;
                case "sun": if (v.matches("[-0-9., ]{5,40}")) s.set("sun", v); break;
                case "shadow":
                    try { s.set("hdDark", String.valueOf(Math.max(2, Math.min(8, Math.round(Float.parseFloat(v) * 10))) * 10)); } catch (NumberFormatException ignored) { }
                    break;
                default: break;
            }
        }
    }

    /** Writes the .twinhd; how many textures are in it. */
    static int pack(Game g, Settings s, OutputStream to) throws IOException {
        int n = 0;
        try (ZipOutputStream z = new ZipOutputStream(new java.io.BufferedOutputStream(to, 1 << 16))) {
            z.setLevel(Deflater.BEST_SPEED);
            put(z, ROM, g.rom());               // first: Game.add takes it before the rest
            z.putNextEntry(new ZipEntry(LOOK));
            z.write(text(s).getBytes(StandardCharsets.UTF_8));
            z.closeEntry();
            if (g.save().isFile()) put(z, SAVE, g.save());
            File[] all = textures(g);
            for (File f : all) { put(z, TEXTURES + f.getName(), f); n++; }
        }
        return n;
    }

    private static void put(ZipOutputStream z, String name, File f) throws IOException {
        z.putNextEntry(new ZipEntry(name));
        try (InputStream in = Game.open(f)) { Game.copy(in, z); }
        z.closeEntry();
    }

    static File[] textures(Game g) { File[] all = g.textures().listFiles((d, n) -> isTexture(n)); return all == null ? new File[0] : all; }
    private static boolean isTexture(String name) { return name.matches("[0-9a-f]{16}(-smooth|-painted)?\\.png"); }

    /** What follows the game in a .twinhd. Only names known here are written, so nothing can land outside the game's folder. */
    static void unpack(Game g, ZipInputStream z) throws IOException {
        long left = MOST;
        byte[] b = new byte[1 << 16];
        for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
            String name = e.getName();
            if (name.equals(LOOK)) {
                java.io.ByteArrayOutputStream o = new java.io.ByteArrayOutputStream();
                for (int n; (n = z.read(b)) > 0; ) if (o.size() < 1 << 16) o.write(b, 0, n);
                read(new String(o.toByteArray(), StandardCharsets.UTF_8), new Settings(g.settings(), null));
                continue;
            }
            File to = null;
            if (name.equals(SAVE) && !g.save().isFile()) to = g.save();        // a save already here stays
            else if (name.startsWith(TEXTURES) && isTexture(name.substring(TEXTURES.length()))) {
                if (!g.textures().isDirectory() && !g.textures().mkdirs()) throw new IOException("no storage for the textures");
                to = new File(g.textures(), name.substring(TEXTURES.length()));
            }
            if (to == null) continue;
            File tmp = new File(g.dir, "unpack.tmp");
            try {
                try (OutputStream o = new FileOutputStream(tmp)) {
                    for (int n; (n = z.read(b)) > 0; ) { if ((left -= n) < 0) throw new IOException("the file is too large"); o.write(b, 0, n); }
                }
                Files.move(tmp.toPath(), to.toPath(), StandardCopyOption.REPLACE_EXISTING);
            } finally { Files.deleteIfExists(tmp.toPath()); }
        }
    }
}
