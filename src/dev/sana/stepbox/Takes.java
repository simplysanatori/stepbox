package dev.sana.stepbox;

import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Intent;
import android.content.SharedPreferences;
import android.database.Cursor;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.media.MediaMetadataRetriever;
import android.media.MediaPlayer;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.provider.MediaStore;
import android.widget.Toast;

import java.io.File;
import java.text.SimpleDateFormat;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Date;
import java.util.List;
import java.util.Locale;

/**
 * Audio recordings: arming, the take in app storage, writing it to Music/Stepbox
 * (M4A or WAV, through MediaStore with IS_PENDING), the list, and playback.
 * Capture and encoding run in native code; this only moves files through the platform.
 */
final class Takes implements AudioManager.OnAudioFocusChangeListener {
    static final String FORMAT = "recFormat", PENDING = "recPendingUri";
    static final String FOLDER = "Music/Stepbox";

    static final class Rec {
        Uri uri;
        String name, mime;
        long durationMs, date;
    }

    private final Main main;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final File dir;
    private final ArrayDeque<File> queue = new ArrayDeque<>();
    private File exporting;
    private Uri exportUri;
    private int exportFormat;
    private boolean fellBack;
    private String endNote;  // why the take ended, if not a plain STOP
    private boolean ticking;
    private String pendingTitle, pendingMessage;
    private Uri pendingListen;
    private MediaPlayer player;
    private Uri playing;
    private final AudioFocusRequest focus;

    Takes(Main main) {
        this.main = main;
        dir = new File(main.getFilesDir(), "takes");
        focus = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
                        .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
                .setOnAudioFocusChangeListener(this, handler).build();
    }

    private SharedPreferences prefs() { return main.getPreferences(Main.MODE_PRIVATE); }

    int format() { return prefs().getInt(FORMAT, Engine.FORMAT_M4A) == Engine.FORMAT_WAV ? Engine.FORMAT_WAV : Engine.FORMAT_M4A; }
    void setFormat(int f) { prefs().edit().putInt(FORMAT, f).apply(); }

    int state() { return Engine.recState(); }
    boolean saving() { return exporting != null || !queue.isEmpty(); }
    /** Recording, armed, or still saving: the updater waits. */
    boolean busy() { return state() != Engine.REC_IDLE || saving(); }
    float exportProgress() { return Engine.exportProgress(); }

    // ---- recording ----

    void arm() {
        if (state() != Engine.REC_IDLE) return;
        if (!dir.isDirectory() && !dir.mkdirs()) {
            toast("Couldn't start recording.");
            return;
        }
        File f = new File(dir, "take-" + System.currentTimeMillis() + ".wav");
        if (!Engine.recArm(f.getPath())) {
            toast("Couldn't start recording.");
            return;
        }
        if (Engine.isPlaying()) toast("Recording starts the next time you press PLAY.");
        tick();
    }

    /** Disarms, or ends a take now and keeps it. */
    void stop() {
        Engine.recStop();
        tick();
    }

    /** Called often while anything is going on; updates the indicator and moves finished takes along. */
    void tick() {
        long[] r = Engine.recCollect();
        if (r != null) took(r);
        if (exporting != null) {
            int res = Engine.exportResult();
            if (res >= 0) exported(res);
        }
        main.showRecording();
        if (state() != Engine.REC_IDLE || saving()) {
            if (!ticking) {
                ticking = true;
                handler.postDelayed(this::tickLater, 200);
            }
        }
    }

    private void tickLater() {
        ticking = false;
        tick();
        if (!busy()) main.idleChanged();
    }

    private File lastTake() {
        File[] fs = dir.listFiles((d, n) -> n.endsWith(".wav"));
        File best = null;
        if (fs != null) for (File f : fs) if (best == null || f.getName().compareTo(best.getName()) > 0) best = f;
        return best;
    }

    private void took(long[] r) {
        int end = (int) r[0];
        long frames = r[1];
        File f = lastTake();
        if (f == null) return;
        if (frames <= 0) {
            f.delete();
            if (end == Engine.END_DISK_FULL) say("Recording stopped", "The phone is out of space.");
            return;
        }
        endNote = end == Engine.END_OVERRUN ? "It stopped early because the phone fell behind. Everything before that is kept."
                : end == Engine.END_CAP ? "Recordings stop at 10 minutes."
                : end == Engine.END_DISK_FULL ? "The phone ran out of space, so it stopped. What fit is kept."
                : end == Engine.END_INTERRUPTED ? "It ended when the sound stopped (Stepbox was left or the output changed). What was captured is kept."
                : null;
        queue.add(f);
        next();
    }

    // ---- writing to Music/Stepbox ----

    /** Takes left in app storage by a crash: fix their headers and save them. Once per process. */
    void recover() {
        String pend = prefs().getString(PENDING, null);
        if (pend != null) {
            try {
                main.getContentResolver().delete(Uri.parse(pend), null, null);
            } catch (Exception ignored) {
            }
            prefs().edit().remove(PENDING).apply();
        }
        File[] fs = dir.listFiles((d, n) -> n.endsWith(".wav"));
        if (fs == null) return;
        java.util.Arrays.sort(fs);
        for (File f : fs) {
            if (Engine.wavRepair(f.getPath()) > 0) queue.add(f);
            else f.delete();
        }
        if (!queue.isEmpty()) {
            endNote = "This recording was recovered after Stepbox closed unexpectedly.";
            next();
        }
    }

    private void next() {
        if (exporting != null || queue.isEmpty()) {
            tick();
            return;
        }
        exporting = queue.poll();
        fellBack = false;
        begin(format());
    }

    private void begin(int fmt) {
        exportFormat = fmt;
        exportUri = null;
        ContentResolver cr = main.getContentResolver();
        try {
            String stamp = exporting.getName().replaceAll("[^0-9]", "");
            long when = stamp.isEmpty() ? System.currentTimeMillis() : Long.parseLong(stamp);
            String name = "Stepbox " + new SimpleDateFormat("yyyy-MM-dd HH.mm.ss", Locale.ROOT).format(new Date(when));
            ContentValues v = new ContentValues();
            v.put(MediaStore.MediaColumns.DISPLAY_NAME, name + (fmt == Engine.FORMAT_WAV ? ".wav" : ".m4a"));
            v.put(MediaStore.MediaColumns.MIME_TYPE, fmt == Engine.FORMAT_WAV ? "audio/x-wav" : "audio/mp4");
            v.put(MediaStore.MediaColumns.RELATIVE_PATH, FOLDER);
            v.put(MediaStore.MediaColumns.IS_PENDING, 1);
            exportUri = cr.insert(MediaStore.Audio.Media.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY), v);
            if (exportUri == null) throw new IllegalStateException("insert");
            prefs().edit().putString(PENDING, exportUri.toString()).commit();
            ParcelFileDescriptor pfd = cr.openFileDescriptor(exportUri, "rw");
            if (pfd == null) throw new IllegalStateException("open");
            if (!Engine.exportStart(exporting.getPath(), pfd.detachFd(), fmt)) throw new IllegalStateException("busy");
        } catch (Exception e) {
            android.util.Log.w("stepbox", "export start failed", e);
            exported(Engine.EXPORT_NO_SPACE);
            return;
        }
        tick();
    }

    private void exported(int res) {
        ContentResolver cr = main.getContentResolver();
        File f = exporting;
        Uri uri = exportUri;
        if (res == Engine.EXPORT_OK && uri != null) {
            try {
                ContentValues v = new ContentValues();
                v.put(MediaStore.MediaColumns.IS_PENDING, 0);
                cr.update(uri, v, null, null);
            } catch (Exception e) {
                res = Engine.EXPORT_NO_SPACE;
            }
        }
        if (res == Engine.EXPORT_OK) {
            f.delete();  // only now: the public file is finished and checked
            prefs().edit().remove(PENDING).apply();
            exporting = null;
            StringBuilder m = new StringBuilder("Saved to " + FOLDER + " as " + (exportFormat == Engine.FORMAT_WAV ? "WAV" : "M4A") + ".");
            if (fellBack) m.append(" M4A encoding didn't work, so it's saved as WAV.");
            if (endNote != null) m.append("\n\n").append(endNote);
            endNote = null;
            pendingListen = uri;
            say("Recording saved", m.toString());
            main.songs.refresh();
            next();
            return;
        }
        if (uri != null) {
            try {
                cr.delete(uri, null, null);
            } catch (Exception ignored) {
            }
        }
        prefs().edit().remove(PENDING).apply();
        if (exportFormat == Engine.FORMAT_M4A && res != Engine.EXPORT_NO_SPACE) {
            fellBack = true;  // keep the take: save it as WAV instead
            begin(Engine.FORMAT_WAV);
            return;
        }
        exporting = null;
        pendingListen = null;
        say("Recording not saved", res == Engine.EXPORT_NO_SPACE
                ? "There isn't enough space in Music. The recording is kept in Stepbox and saved the next time it opens."
                : "Something went wrong writing the file. The recording is kept in Stepbox and saved the next time it opens.");
        queue.clear();  // the rest wait for the next start too
        tick();
    }

    private void say(String title, String message) {
        pendingTitle = title;
        pendingMessage = message;
        if (main.isResumedNow()) showPending();
    }

    /** Shows the last result once Stepbox is in front. */
    void showPending() {
        if (pendingMessage == null) return;
        String t = pendingTitle, m = pendingMessage;
        Uri listen = pendingListen;
        pendingMessage = null;
        pendingListen = null;
        android.app.AlertDialog.Builder b = main.settings.dialog().setTitle(t).setMessage(m);
        if (listen != null) {
            b.setPositiveButton("Listen", (d, w) -> {
                main.openPage(Settings.SONGS);
                play(listen);
            });
            b.setNegativeButton("OK", null);
        } else {
            b.setPositiveButton("OK", null);
        }
        b.show();
    }

    // ---- the list ----

    List<Rec> list() {
        List<Rec> out = new ArrayList<>();
        String[] cols = {MediaStore.MediaColumns._ID, MediaStore.MediaColumns.DISPLAY_NAME, MediaStore.MediaColumns.DURATION,
                MediaStore.MediaColumns.DATE_ADDED, MediaStore.MediaColumns.MIME_TYPE};
        Uri base = MediaStore.Audio.Media.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY);
        try (Cursor c = main.getContentResolver().query(base, cols, MediaStore.MediaColumns.RELATIVE_PATH + " LIKE ?",
                new String[]{FOLDER + "%"}, MediaStore.MediaColumns.DATE_ADDED + " DESC")) {
            while (c != null && c.moveToNext()) {
                Rec r = new Rec();
                r.uri = Uri.withAppendedPath(base, String.valueOf(c.getLong(0)));
                r.name = c.getString(1);
                r.durationMs = c.getLong(2);
                r.date = c.getLong(3) * 1000;
                r.mime = c.getString(4);
                if (r.durationMs <= 0) r.durationMs = probe(r.uri);
                out.add(r);
            }
        } catch (Exception e) {
            android.util.Log.w("stepbox", "recordings query failed", e);
        }
        return out;
    }

    private long probe(Uri u) {
        MediaMetadataRetriever m = new MediaMetadataRetriever();
        try {
            m.setDataSource(main, u);
            String d = m.extractMetadata(MediaMetadataRetriever.METADATA_KEY_DURATION);
            return d != null ? Long.parseLong(d) : 0;
        } catch (Exception e) {
            return 0;
        } finally {
            try {
                m.release();
            } catch (Exception ignored) {
            }
        }
    }

    boolean rename(Rec r, String name) {
        String ext = r.name != null && r.name.lastIndexOf('.') > 0 ? r.name.substring(r.name.lastIndexOf('.')) : "";
        ContentValues v = new ContentValues();
        v.put(MediaStore.MediaColumns.DISPLAY_NAME, name + ext);
        try {
            return main.getContentResolver().update(r.uri, v, null, null) > 0;
        } catch (Exception e) {
            return false;
        }
    }

    boolean delete(Rec r) {
        if (r.uri.equals(playing)) stopPlayback();
        try {
            return main.getContentResolver().delete(r.uri, null, null) > 0;
        } catch (Exception e) {
            return false;
        }
    }

    void share(Rec r) {
        Intent send = new Intent(Intent.ACTION_SEND).setType(r.mime != null ? r.mime : "audio/*")
                .putExtra(Intent.EXTRA_STREAM, r.uri).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        main.startExternal(Intent.createChooser(send, null));
    }

    // ---- playback ----

    Uri playing() { return playing; }

    void play(Uri u) {
        if (u.equals(playing)) {
            stopPlayback();
            return;
        }
        stopPlayback();
        main.setPlaying(false);  // the loop stops first
        AudioManager am = main.getSystemService(AudioManager.class);
        if (am.requestAudioFocus(focus) != AudioManager.AUDIOFOCUS_REQUEST_GRANTED) return;
        try {
            MediaPlayer p = new MediaPlayer();
            p.setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
                    .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build());
            p.setDataSource(main, u);
            p.setOnCompletionListener(mp -> stopPlayback());
            p.setOnErrorListener((mp, what, extra) -> {
                stopPlayback();
                toast("Can't play this recording.");
                return true;
            });
            p.prepare();
            p.start();
            player = p;
            playing = u;
        } catch (Exception e) {
            am.abandonAudioFocusRequest(focus);
            toast("Can't play this recording.");
        }
        main.songs.refresh();
    }

    void stopPlayback() {
        if (player != null) {
            try {
                player.stop();
            } catch (Exception ignored) {
            }
            player.release();
            player = null;
            main.getSystemService(AudioManager.class).abandonAudioFocusRequest(focus);
        }
        if (playing != null) {
            playing = null;
            main.songs.refresh();
        }
    }

    @Override public void onAudioFocusChange(int change) {
        if (change == AudioManager.AUDIOFOCUS_LOSS || change == AudioManager.AUDIOFOCUS_LOSS_TRANSIENT) stopPlayback();
    }

    private void toast(String s) { Toast.makeText(main, s, Toast.LENGTH_LONG).show(); }
}
