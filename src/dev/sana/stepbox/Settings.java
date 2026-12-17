package dev.sana.stepbox;

import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.content.res.Configuration;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.net.Uri;
import android.os.Build;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.ImageButton;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

/** Settings, Help and About: plain framework widgets in a Material 3 style, light or dark with the phone. */
final class Settings {
    static final int SETTINGS = 1, HELP = 2, ABOUT = 3, SONGS = 4;
    static final String KEEP_ON = "keepScreenOn", HAPTICS = "haptics", AUTO_UPDATE = "autoUpdate";

    private final Main main;
    private final float dp;
    private boolean night;
    int surface, container, onSurface, variant, accent, ripple;

    Settings(Main main) {
        this.main = main;
        dp = main.getResources().getDisplayMetrics().density;
        colors();
    }

    /** Picks the palette for the phone's light or dark setting; true if it changed. */
    boolean colors() {
        boolean n = (main.getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK)
                == Configuration.UI_MODE_NIGHT_YES;
        boolean changed = n != night || surface == 0;
        night = n;
        surface = n ? 0xFF121316 : 0xFFF8F8F6;
        container = n ? 0xFF1E2025 : 0xFFFFFFFF;
        onSurface = n ? 0xFFE4E2DE : 0xFF1B1C1F;
        variant = n ? 0xFFB0B2B9 : 0xFF54565D;
        accent = n ? 0xFF5CC8BD : 0xFF1F7A72;
        ripple = n ? 0x33FFFFFF : 0x22000000;
        return changed;
    }

    boolean isNight() { return night; }

    View build(int page) {
        switch (page) {
            case SONGS: return main.songs.build();
            case HELP: return help();
            case ABOUT: return about();
            default: return settings();
        }
    }

    // ---- pages ----

    private View settings() {
        LinearLayout c = column();
        c.addView(header("General"));
        LinearLayout g = group();
        g.addView(switchRow("Keep screen on", "The screen stays on while Stepbox is open", KEEP_ON, true,
                main::setKeepScreenOn));
        g.addView(switchRow("Haptic feedback", "A short tick on steps, buttons and keys", HAPTICS, false,
                main::setHaptics));
        c.addView(g);

        c.addView(header("Song"));
        g = group();
        g.addView(row("Load starter pattern", "Replaces the pattern you're on with the starter beat", false, v -> {
            final int p = Engine.getPattern();  // a chain may move on while the question is open
            confirm("Load starter pattern?",
                    "This replaces every track in pattern " + (char) ('A' + p) + " with the starter beat. UNDO brings it back.",
                    "Load", () -> Engine.loadStarter(p));
        }));
        g.addView(row("Reset sounds", "Tone, decay and level back to their defaults", false, v -> confirm(
                "Reset sounds?",
                "This sets tone, decay and level on all 12 tracks back to their defaults. It can't be undone.",
                "Reset", Engine::resetSounds)));
        c.addView(g);

        c.addView(header("Updates"));
        g = group();
        g.addView(switchRow("Automatic updates", "Check for a new version when Stepbox opens", AUTO_UPDATE, true, on -> {}));
        g.addView(row("Check now", "Version " + version(), false, v -> main.updater.check(true)));
        c.addView(g);

        c.addView(header("Help"));
        g = group();
        g.addView(row("How to play", null, true, v -> main.openPage(HELP)));
        g.addView(row("About", null, true, v -> main.openPage(ABOUT)));
        c.addView(g);
        return page("Settings", c);
    }

    private View help() {
        LinearLayout c = column();
        String[][] items = {
                {"Tap a step", "Pick a track, then tap a step to turn it on or off. It uses the last key you played on that track."},
                {"Hold a step and press a key", "The step gets that note. Slide along the keys to try others."},
                {"REC", "REC writes notes into the pattern. Turn it on and press PLAY: keys you play go into the selected track on the nearest step."},
                {"Patterns and COPY", "Each pattern is one bar, A to H. A letter switches on the next step; swipe the letters for E to H. Press COPY, then a letter, to copy the pattern you're on there."},
                {"CHAIN", "Plays from A to the last pattern with steps in it, then starts over. Turn it off to stay on one pattern."},
                {"BASS", "Tap BASS again to switch between SYNTH and BARI, a baritone sax."},
                {"Hold effects", "FILTER, REPEAT and CRUSH are on only while you hold them."},
                {"UNDO", "Undoes step edits, CLEAR, COPY and REC passes."},
                {"Sliders", "TEMPO and SWING always show their value. TONE, DECAY and LEVEL show theirs while you hold them."},
                {"SONGS", "Save this song keeps patterns A to H, tempo, swing and sounds. Tap a saved song to open it; its ⋮ button renames or deletes it."},
                {"Recordings", "Make a recording, on the Songs page, records from PLAY to STOP. Files go to Music/Stepbox. Tap one to listen; ⋮ renames, shares or deletes it."},
                {"Updates", "Stepbox checks GitHub for a new version when you open it, and asks before installing. Turn this off with Automatic updates."},
        };
        LinearLayout g = group();
        for (String[] it : items) {
            LinearLayout r = textBlock(it[0], it[1]);
            r.setPadding(px(16), px(14), px(16), px(14));
            r.setFocusable(true);  // TalkBack reads each item as one
            g.addView(r);
        }
        c.addView(space(8));
        c.addView(g);
        return page("How to play", c);
    }

    private View about() {
        LinearLayout c = column();
        c.setGravity(Gravity.CENTER_HORIZONTAL);
        ImageView icon = new ImageView(main);
        icon.setImageDrawable(main.getDrawable(R.mipmap.ic_launcher));
        icon.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        LinearLayout.LayoutParams ip = new LinearLayout.LayoutParams(px(96), px(96));
        ip.topMargin = px(24);
        c.addView(icon, ip);
        TextView name = text("Stepbox", 28, onSurface);
        name.setGravity(Gravity.CENTER);
        name.setPadding(0, px(12), 0, 0);
        c.addView(name, matchWrap());
        TextView ver = text("Version " + version(), 14, variant);
        ver.setGravity(Gravity.CENTER);
        c.addView(ver, matchWrap());

        TextView ded = text(main.getString(R.string.dedication), 17, onSurface);
        ded.setGravity(Gravity.CENTER);
        ded.setLineSpacing(0, 1.3f);
        ded.setPadding(px(8), px(40), px(8), px(40));
        c.addView(ded, matchWrap());

        LinearLayout g = group();
        g.addView(row("Support me on Ko-fi", "ko-fi.com/sana748653", false, v -> browse("https://ko-fi.com/sana748653")));
        g.addView(row("Source code", "github.com/simplysanatori/stepbox", false,
                v -> browse("https://github.com/simplysanatori/stepbox")));
        c.addView(g, matchWrap());
        c.addView(space(24));
        return page("About", c);
    }

    // ---- actions ----

    String version() {
        try {
            return main.getPackageManager().getPackageInfo(main.getPackageName(), 0).versionName;
        } catch (Exception e) {
            return "?";
        }
    }

    AlertDialog.Builder dialog() {
        return new AlertDialog.Builder(main, night ? android.R.style.Theme_DeviceDefault_Dialog_Alert
                : android.R.style.Theme_DeviceDefault_Light_Dialog_Alert);
    }

    void confirm(String title, String message, String ok, Runnable action) {
        dialog().setTitle(title).setMessage(message)
                .setPositiveButton(ok, (d, w) -> action.run())
                .setNegativeButton("Cancel", null)
                .show();
    }

    void browse(String url) {
        try {
            main.startExternal(new Intent(Intent.ACTION_VIEW, Uri.parse(url)).addCategory(Intent.CATEGORY_BROWSABLE));
        } catch (ActivityNotFoundException e) {
            Toast.makeText(main, "No browser found. The address is " + url, Toast.LENGTH_LONG).show();
        }
    }

    // ---- building blocks ----

    /** Top app bar with a back arrow, then the scrolling content. Insets pad the whole page. */
    View page(String title, View content) {
        LinearLayout root = new LinearLayout(main);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(surface);
        root.setOnApplyWindowInsetsListener((v, in) -> {
            if (Build.VERSION.SDK_INT >= 30) {
                android.graphics.Insets s = in.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                v.setPadding(s.left, s.top, s.right, s.bottom);
            } else {
                @SuppressWarnings("deprecation") int l = in.getSystemWindowInsetLeft(), t = in.getSystemWindowInsetTop(),
                        r = in.getSystemWindowInsetRight(), b = in.getSystemWindowInsetBottom();
                v.setPadding(l, t, r, b);
            }
            return in;
        });

        LinearLayout bar = new LinearLayout(main);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.setMinimumHeight(px(64));
        bar.setPadding(px(4), 0, px(16), 0);
        ImageButton back = new ImageButton(main);
        back.setImageResource(R.drawable.ic_back);
        back.setImageTintList(ColorStateList.valueOf(onSurface));
        RippleDrawable rd = new RippleDrawable(ColorStateList.valueOf(ripple), null, null);
        rd.setRadius(px(24));
        back.setBackground(rd);
        back.setContentDescription("Back");
        back.setOnClickListener(v -> main.goBack());
        bar.addView(back, new LinearLayout.LayoutParams(px(48), px(48)));
        TextView t = text(title, 22, onSurface);
        t.setPadding(px(12), 0, 0, 0);
        t.setAccessibilityHeading(true);
        bar.addView(t, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        root.addView(bar, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        ScrollView sv = new ScrollView(main);
        sv.setId(View.generateViewId());
        sv.setClipToPadding(false);
        sv.addView(content);
        root.addView(sv, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        return root;
    }

    LinearLayout column() {
        LinearLayout c = new LinearLayout(main);
        c.setOrientation(LinearLayout.VERTICAL);
        c.setPadding(px(16), 0, px(16), px(16));
        return c;
    }

    TextView header(String s) {
        TextView t = text(s, 14, accent);
        t.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        t.setPadding(px(16), px(24), px(16), px(8));
        t.setAccessibilityHeading(true);
        return t;
    }

    LinearLayout group() {
        LinearLayout g = new LinearLayout(main);
        g.setOrientation(LinearLayout.VERTICAL);
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(container);
        bg.setCornerRadius(px(16));
        g.setBackground(bg);
        g.setClipToOutline(true);
        return g;
    }

    LinearLayout textBlock(String title, String support) {
        LinearLayout tx = new LinearLayout(main);
        tx.setOrientation(LinearLayout.VERTICAL);
        tx.addView(text(title, 16, onSurface));
        if (support != null) tx.addView(text(support, 14, variant));
        return tx;
    }

    LinearLayout baseRow(String title, String support) {
        LinearLayout r = new LinearLayout(main);
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setMinimumHeight(px(support != null ? 72 : 56));
        r.setPadding(px(16), px(10), px(16), px(10));
        r.setForeground(new RippleDrawable(ColorStateList.valueOf(ripple), null, new ColorDrawable(0xFFFFFFFF)));
        r.setClickable(true);
        r.setFocusable(true);
        r.addView(textBlock(title, support), new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        return r;
    }

    View row(String title, String support, boolean chevron, View.OnClickListener click) {
        LinearLayout r = baseRow(title, support);
        if (chevron) {
            ImageView ch = new ImageView(main);
            ch.setImageResource(R.drawable.ic_chevron);
            ch.setImageTintList(ColorStateList.valueOf(variant));
            ch.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
            r.addView(ch, new LinearLayout.LayoutParams(px(24), px(24)));
        }
        r.setOnClickListener(v -> {
            main.haptic(v);
            click.onClick(v);
        });
        return r;
    }

    interface Toggle { void set(boolean on); }

    View switchRow(String title, String support, String key, boolean def, Toggle toggle) {
        LinearLayout r = baseRow(title, support);
        Switch sw = new Switch(main);
        sw.setChecked(main.pref(key, def));
        sw.setClickable(false);
        sw.setFocusable(false);
        sw.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        int[][] states = {{android.R.attr.state_checked}, {}};
        sw.setThumbTintList(new ColorStateList(states, new int[]{night ? 0xFF00201D : 0xFFFFFFFF, variant}));
        sw.setTrackTintList(new ColorStateList(states, new int[]{accent, night ? 0xFF3A3C42 : 0xFFDADBDF}));
        sw.setTrackTintMode(android.graphics.PorterDuff.Mode.SRC);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.leftMargin = px(16);
        r.addView(sw, lp);
        r.setOnClickListener(v -> {
            sw.setChecked(!sw.isChecked());
            main.setPref(key, sw.isChecked());
            toggle.set(sw.isChecked());
            main.haptic(v);
            v.sendAccessibilityEvent(android.view.accessibility.AccessibilityEvent.TYPE_VIEW_CLICKED);
        });
        r.setAccessibilityDelegate(new View.AccessibilityDelegate() {
            @Override public void onInitializeAccessibilityNodeInfo(View host, AccessibilityNodeInfo info) {
                super.onInitializeAccessibilityNodeInfo(host, info);
                info.setClassName(Switch.class.getName());
                info.setCheckable(true);
                info.setChecked(sw.isChecked());
            }
        });
        return r;
    }

    TextView text(String s, float sp, int color) {
        TextView t = new TextView(main);
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(color);
        t.setFontFeatureSettings("'liga' 0");  // "Ko-fi" must not become a ligature
        return t;
    }

    View space(int h) {
        View v = new View(main);
        v.setLayoutParams(new LinearLayout.LayoutParams(1, px(h)));
        return v;
    }

    static LinearLayout.LayoutParams matchWrap() {
        return new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
    }

    int px(float d) { return Math.round(d * dp); }
}
