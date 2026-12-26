package dev.recompds;

import android.content.Context;
import android.media.AudioFormat;
import android.media.MediaCodec;
import android.media.MediaExtractor;
import android.media.MediaFormat;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileDescriptor;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.ShortBuffer;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;

/** The player's own sounds for the opening animation: taken from any audio file, without the silence before it, and kept on this device as a short .wav. */
final class Tune {
    private Tune() {}
    private static final int MOST = 880000;         // bytes: a SoundPool takes a megabyte

    static final String HELLO = "opening", TAP = "tap";
    static File file(Context c, String name) { return new File(c.getFilesDir(), name + ".wav"); }

    static void keep(FileDescriptor from, File to) throws IOException {
        MediaExtractor x = new MediaExtractor();
        MediaCodec d = null;
        try {
            x.setDataSource(from);
            MediaFormat f = null;
            for (int i = 0; i < x.getTrackCount() && f == null; i++) if (String.valueOf(x.getTrackFormat(i).getString(MediaFormat.KEY_MIME)).startsWith("audio/")) { f = x.getTrackFormat(i); x.selectTrack(i); }
            if (f == null) throw new IOException("there is no sound in this file");
            d = MediaCodec.createDecoderByType(f.getString(MediaFormat.KEY_MIME));
            d.configure(f, null, null, 0);
            d.start();
            write(to, pcm(x, d, f), f);
        } catch (IllegalArgumentException | IllegalStateException e) { throw new IOException("this sound cannot be read"); }
        finally { if (d != null) d.release(); x.release(); }
    }

    /** f is changed to what came out. */
    private static short[] pcm(MediaExtractor x, MediaCodec d, MediaFormat f) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        MediaCodec.BufferInfo b = new MediaCodec.BufferInfo();
        boolean fed = false, heard = false, small = false;      // small: floats
        for (int idle = 0; idle < 500; ) {
            if (!fed) {
                int i = d.dequeueInputBuffer(10000);
                if (i >= 0) {
                    int n = x.readSampleData(d.getInputBuffer(i), 0);
                    fed = n < 0;
                    d.queueInputBuffer(i, 0, Math.max(0, n), fed ? 0 : x.getSampleTime(), fed ? MediaCodec.BUFFER_FLAG_END_OF_STREAM : 0);
                    if (!fed) x.advance();
                }
            }
            int o = d.dequeueOutputBuffer(b, 10000);
            if (o == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                MediaFormat now = d.getOutputFormat();
                f.setInteger(MediaFormat.KEY_SAMPLE_RATE, now.getInteger(MediaFormat.KEY_SAMPLE_RATE)); f.setInteger(MediaFormat.KEY_CHANNEL_COUNT, now.getInteger(MediaFormat.KEY_CHANNEL_COUNT));
                small = now.containsKey(MediaFormat.KEY_PCM_ENCODING) && now.getInteger(MediaFormat.KEY_PCM_ENCODING) == AudioFormat.ENCODING_PCM_FLOAT;
            }
            if (o < 0) { idle++; continue; }
            idle = 0;
            ByteBuffer p = d.getOutputBuffer(o);
            p.position(b.offset).limit(b.offset + b.size);
            p.order(ByteOrder.nativeOrder());
            int n = b.size / (small ? 4 : 2), wide = Math.max(1, f.getInteger(MediaFormat.KEY_CHANNEL_COUNT)), from = 0;
            short[] s = new short[n];
            for (int i = 0; i < n; i++) s[i] = small ? (short) Math.max(-32768, Math.min(32767, p.getFloat() * 32767)) : p.getShort();
            while (!heard && from < n) if (Math.abs(s[from]) > 500) heard = true; else from++;      // the silence before it
            from -= from % wide;
            for (int i = from; heard && i < n; i++) { out.write(s[i]); out.write(s[i] >> 8); }
            boolean end = (b.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0;
            d.releaseOutputBuffer(o, false);
            if (end || out.size() >= MOST) break;
        }
        if (out.size() == 0) throw new IOException("this file is silent");
        int wide = Math.max(1, f.getInteger(MediaFormat.KEY_CHANNEL_COUNT));
        ShortBuffer all = ByteBuffer.wrap(out.toByteArray()).order(ByteOrder.LITTLE_ENDIAN).asShortBuffer();
        short[] s = new short[Math.min(MOST / 2, all.remaining()) / wide * wide];
        all.get(s);
        int fade = Math.min(s.length, f.getInteger(MediaFormat.KEY_SAMPLE_RATE) * wide / 5);         // it may have been cut
        for (int i = 0; i < fade; i++) s[s.length - 1 - i] = (short) (s[s.length - 1 - i] * (i / wide * wide) / (float) fade);
        return s;
    }

    private static void write(File to, short[] s, MediaFormat f) throws IOException {
        int rate = f.getInteger(MediaFormat.KEY_SAMPLE_RATE), wide = f.getInteger(MediaFormat.KEY_CHANNEL_COUNT);
        ByteBuffer b = ByteBuffer.allocate(44 + 2 * s.length).order(ByteOrder.LITTLE_ENDIAN);
        b.put("RIFF".getBytes()).putInt(36 + 2 * s.length).put("WAVEfmt ".getBytes()).putInt(16).putShort((short) 1).putShort((short) wide).putInt(rate).putInt(rate * wide * 2).putShort((short) (wide * 2)).putShort((short) 16).put("data".getBytes()).putInt(2 * s.length);
        for (short v : s) b.putShort(v);
        File tmp = new File(to.getPath() + ".tmp");
        Files.write(tmp.toPath(), b.array());
        Files.move(tmp.toPath(), to.toPath(), StandardCopyOption.REPLACE_EXISTING);
    }

    /** For tests/app_smoke.sh: a file in, the .wav out. */
    public static void main(String[] a) throws IOException { try (FileInputStream in = new FileInputStream(a[0])) { keep(in.getFD(), new File(a[1])); } System.out.println("kept"); System.exit(0); }
}
