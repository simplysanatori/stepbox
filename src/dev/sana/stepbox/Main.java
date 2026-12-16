package dev.sana.stepbox;

import android.app.Activity;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.content.res.Configuration;
import android.graphics.RectF;
import android.hardware.display.DisplayManager;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.HapticFeedbackConstants;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;

import java.io.FileDescriptor;
import java.io.PrintWriter;

/** Lifecycle, audio focus and saving. The song itself lives in the native engine. */
public class Main extends Activity implements PadView.Host, AudioManager.OnAudioFocusChangeListener,
        DisplayManager.DisplayListener {
    private static final String KEY = "state2", KEY_OLD = "state1";  // state1: 0.1
    private static boolean loaded;  // the engine outlives the activity; load once per process

    private PadView pad;
    private GearButton gear;
    private SongsButton songsButton;
    private FrameLayout padFrame;
    Settings settings;
    Songs songs;
    Takes takes;
    Updater updater;
    private int page;  // 0: the instrument, else a Settings or Songs page
    private float fontScale;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private static boolean firstRun;
    private View[] pages = new View[5];
    private boolean resumed, external;  // external: we opened another app's screen; returning isn't "opening" Stepbox
    private Object backCallback;  // OnBackInvokedCallback on 33+
    private AudioManager audio;
    private AudioFocusRequest focus;
    private boolean noisyOn;

    private final BroadcastReceiver noisy = new BroadcastReceiver() {
        @Override public void onReceive(Context c, Intent i) {
            if (AudioManager.ACTION_AUDIO_BECOMING_NOISY.equals(i.getAction())) setPlaying(false);
        }
    };

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        fontScale = getResources().getConfiguration().fontScale;
        WindowManager.LayoutParams lp = getWindow().getAttributes();
        lp.layoutInDisplayCutoutMode = Build.VERSION.SDK_INT >= 30
                ? WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
                : WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        getWindow().setAttributes(lp);
        setKeepScreenOn(pref(Settings.KEEP_ON, true));
        if (Build.VERSION.SDK_INT >= 30) getWindow().setDecorFitsSystemWindows(false);
        setVolumeControlStream(AudioManager.STREAM_MUSIC);
        audio = getSystemService(AudioManager.class);
        focus = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA)
                        .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build())
                .setOnAudioFocusChangeListener(this, new Handler(Looper.getMainLooper())).build();
        settings = new Settings(this);
        songs = new Songs(this);
        takes = new Takes(this);
        updater = new Updater(this);
        boolean first = !loaded;
        if (!loaded) {
            load();
            loaded = true;
        }
        if (BuildFlags.EMU) emuIntent(getIntent());
        pad = new PadView(this, this);
        pad.haptics = pref(Settings.HAPTICS, false);
        gear = new GearButton(this);
        gear.setOnClickListener(v -> {
            haptic(v);
            openPage(Settings.SETTINGS);
        });
        padFrame = new FrameLayout(this);
        padFrame.addView(pad, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        songsButton = new SongsButton(this);
        songsButton.setOnClickListener(v -> {
            haptic(v);
            openPage(Settings.SONGS);
        });
        padFrame.addView(gear, new FrameLayout.LayoutParams(0, 0));
        padFrame.addView(songsButton, new FrameLayout.LayoutParams(0, 0));
        setContentView(padFrame);
        getSystemService(DisplayManager.class).registerDisplayListener(this, new Handler(Looper.getMainLooper()));
        if (first) {  // a new process: finish what an earlier one left behind
            takes.recover();
            updater.cleanUp();
        }
        showRecording();
    }

    @Override protected void onDestroy() {
        getSystemService(DisplayManager.class).unregisterDisplayListener(this);
        super.onDestroy();
    }

    @Override protected void onStart() {
        super.onStart();
        Engine.start();
        IntentFilter f = new IntentFilter(AudioManager.ACTION_AUDIO_BECOMING_NOISY);
        if (Build.VERSION.SDK_INT >= 33) registerReceiver(noisy, f, Context.RECEIVER_NOT_EXPORTED);
        else registerReceiver(noisy, f);
        noisyOn = true;
        bars();
        if (external) {
            external = false;  // back from the browser, share sheet, installer or a settings screen
        } else {
            ui.postDelayed(() -> updater.appOpened(), 1500);  // opened: after the screen is up, never in its way
            // (not pad.postDelayed: the pad isn't attached while a page is open, and its queue would wait)
        }
    }

    @Override protected void onResume() {
        super.onResume();
        resumed = true;
        external = false;  // a see-through screen (the share sheet) pauses us without stopping us
        bars();
        pad.refresh();
        takes.tick();
        if (firstRun) {  // the very first open: the starter beat plays straight away
            firstRun = false;
            setPlaying(true);
        }
        takes.showPending();
        updater.resumed();
        updater.maybeShow();
    }

    @Override protected void onPause() {
        resumed = false;
        pad.releaseAll();
        save();
        super.onPause();
    }

    @Override protected void onStop() {
        setPlaying(false);  // no background playback
        takes.stopPlayback();
        Engine.stop();      // also finishes a recording in progress, or disarms
        takes.tick();       // its file is written in the background
        if (noisyOn) unregisterReceiver(noisy);
        noisyOn = false;
        save();
        super.onStop();
    }

    @Override public void onWindowFocusChanged(boolean f) {
        super.onWindowFocusChanged(f);
        if (f) bars();
        else pad.releaseAll();  // a dialog or the shade took the touch stream
    }

    @Override public void onConfigurationChanged(Configuration c) {
        super.onConfigurationChanged(c);
        pad.displayChanged();
        boolean size = c.fontScale != fontScale;
        fontScale = c.fontScale;
        if (settings.colors() | size) {  // colours or text size changed: build the pages again
            pages = new View[5];
            if (page != 0) setContentView(pages[page] = settings.build(page));
            bars();
        }
    }

    // ---- Settings pages. They live inside this activity, so the music keeps going. ----

    void openPage(int p) {
        if (page == 0) {
            pad.releaseAll();
            registerBack();
        }
        page = p;
        if (pages[p] == null) pages[p] = settings.build(p);
        else if (p == Settings.SONGS) songs.refresh();
        setContentView(pages[p]);
        bars();
    }

    void goBack() {
        if (page == Settings.HELP || page == Settings.ABOUT) {
            openPage(Settings.SETTINGS);
            return;
        }
        if (page == Settings.SONGS) takes.stopPlayback();
        page = 0;
        unregisterBack();
        setContentView(padFrame);
        bars();
        pad.requestApplyInsets();
        pad.refresh();
    }

    private void registerBack() {
        if (Build.VERSION.SDK_INT < 33) return;
        OnBackInvokedCallback cb = this::goBack;
        getOnBackInvokedDispatcher().registerOnBackInvokedCallback(OnBackInvokedDispatcher.PRIORITY_DEFAULT, cb);
        backCallback = cb;
    }

    private void unregisterBack() {
        if (Build.VERSION.SDK_INT < 33 || backCallback == null) return;
        getOnBackInvokedDispatcher().unregisterOnBackInvokedCallback((OnBackInvokedCallback) backCallback);
        backCallback = null;
    }

    @SuppressWarnings("deprecation")
    @Override public void onBackPressed() {  // before Android 13
        if (page != 0) goBack();
        else super.onBackPressed();
    }

    @Override public void placeButtons(RectF g, RectF s, float textSize) {
        final RectF gr = new RectF(g), sr = new RectF(s);
        pad.post(() -> {
            place(gear, gr);
            place(songsButton, sr);
            songsButton.setTextSize(textSize);
        });
    }

    private static void place(View v, RectF r) {
        FrameLayout.LayoutParams lp = (FrameLayout.LayoutParams) v.getLayoutParams();
        int l = Math.round(r.left), t = Math.round(r.top), w = Math.round(r.width()), h = Math.round(r.height());
        if (lp.leftMargin == l && lp.topMargin == t && lp.width == w && lp.height == h) return;
        lp.leftMargin = l;
        lp.topMargin = t;
        lp.width = w;
        lp.height = h;
        v.setLayoutParams(lp);
    }

    // ---- used by Songs, Takes and Updater ----

    boolean isResumedNow() { return resumed; }

    /** Nothing playing, recording or saving: a good moment for the update dialog. */
    boolean idle() { return !Engine.isPlaying() && !takes.busy() && takes.playing() == null; }

    void idleChanged() { updater.maybeShow(); }

    void markExternal() { external = true; }

    void startExternal(Intent i) {
        try {
            external = true;
            startActivity(i);
        } catch (android.content.ActivityNotFoundException e) {
            external = false;
            throw e;
        }
    }

    void saveNow() { save(); }
    void releaseAll() { pad.releaseAll(); }
    void songLoaded() { pad.songLoaded(); }

    /** The recording indicator on SONGS, and the Songs page status. */
    void showRecording() {
        int st = takes.state();
        if (st == Engine.REC_ARMED) songsButton.show(SongsButton.ARMED, null);
        else if (st == Engine.REC_RECORDING || st == Engine.REC_TAIL) songsButton.show(SongsButton.RECORDING, Songs.time(Engine.recSeconds()));
        else if (takes.saving()) songsButton.show(SongsButton.SAVING, "SAVING");
        else songsButton.show(SongsButton.IDLE, null);
        songs.update();
    }

    @Override protected void onNewIntent(Intent i) {
        super.onNewIntent(i);
        if (Updater.ACTION_STATUS.equals(i.getAction())) updater.onStatus(i);
        else if (BuildFlags.EMU) emuIntent(i);
    }

    /** Emulator builds only: point the updater at a local test server. */
    private void emuIntent(Intent i) {
        if (BuildFlags.EMU) {
            String u = i != null ? i.getStringExtra("updateUrl") : null;
            if (u != null) updater.setOverride(u);
        }
    }

    boolean pref(String key, boolean def) { return getPreferences(MODE_PRIVATE).getBoolean(key, def); }
    void setPref(String key, boolean v) { getPreferences(MODE_PRIVATE).edit().putBoolean(key, v).apply(); }

    void setKeepScreenOn(boolean on) {
        if (on) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        else getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    void setHaptics(boolean on) { pad.haptics = on; }

    void haptic(View v) {
        if (pad.haptics) v.performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
    }

    // 90 to 270 degree flips change neither the size nor the configuration.
    @Override public void onDisplayChanged(int id) {
        if (pad != null && pad.getDisplay() != null && pad.getDisplay().getDisplayId() == id) pad.displayChanged();
    }
    @Override public void onDisplayAdded(int id) {}
    @Override public void onDisplayRemoved(int id) {}

    @Override public void setPlaying(boolean p) {
        if (p && audio.requestAudioFocus(focus) != AudioManager.AUDIOFOCUS_REQUEST_GRANTED) p = false;
        if (!p) audio.abandonAudioFocusRequest(focus);
        Engine.setPlaying(p);
        pad.refresh();
        if (p) takes.tick();  // an armed recording starts now
        else updater.maybeShow();
    }

    @Override public void onAudioFocusChange(int change) {
        // another app took the sound (call, video, music): stop, don't resume by surprise
        if (change == AudioManager.AUDIOFOCUS_LOSS || change == AudioManager.AUDIOFOCUS_LOSS_TRANSIENT) setPlaying(false);
    }

    /** The instrument runs full screen; Settings pages show the system bars. */
    @SuppressWarnings("deprecation")
    private void bars() {
        if (Build.VERSION.SDK_INT >= 30) {
            WindowInsetsController c = getWindow().getInsetsController();
            if (c == null) return;
            c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            int light = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
            if (page == 0) {
                c.hide(WindowInsets.Type.systemBars());
                c.setSystemBarsAppearance(0, light);
            } else {
                c.show(WindowInsets.Type.systemBars());
                c.setSystemBarsAppearance(settings.isNight() ? 0 : light, light);
            }
        } else {
            int f = View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION;
            if (page == 0) f |= View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION;
            else if (!settings.isNight()) f |= View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
            getWindow().getDecorView().setSystemUiVisibility(f);
        }
    }

    private void save() {
        getPreferences(MODE_PRIVATE).edit().putString(KEY, Engine.saveState()).remove(KEY_OLD).apply();
    }

    private void load() {
        SharedPreferences sp = getPreferences(MODE_PRIVATE);
        String v = sp.getString(KEY, null);
        if (v == null) v = sp.getString(KEY_OLD, null);
        firstRun = v == null;
        if (v != null && !Engine.loadState(v)) android.util.Log.w("stepbox", "saved song unreadable, starting fresh");
    }

    @Override public void dump(String prefix, FileDescriptor fd, PrintWriter w, String[] args) {
        super.dump(prefix, fd, w, args);
        w.println(prefix + "stepbox: " + Engine.debugState() + " " + pad.debugState() + " page=" + page
                + " saving=" + takes.saving() + " listening=" + (takes.playing() != null) + " unsaved=" + songs.unsaved()
                + " song=" + songs.currentName() + " update=" + (updater.busy() ? "downloading" : "idle"));
    }
}
