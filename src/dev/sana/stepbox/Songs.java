package dev.sana.stepbox;

import android.app.AlertDialog;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.graphics.drawable.RippleDrawable;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageButton;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.text.DateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.List;

/** The Songs page: saved songs (native files) and audio recordings. Built like the Settings pages. */
final class Songs {
    static final String CUR_ID = "songId", CUR_NAME = "songName", CUR_BASE = "songBase";

    static final class Entry {
        String id, name;
        long saved;
        boolean ok;
    }

    private final Main main;
    private final File dir;
    private LinearLayout content;
    private TextView recStatus, saveStatus;

    Songs(Main main) {
        this.main = main;
        dir = new File(main.getFilesDir(), "songs");
        dir.mkdirs();
    }

    private Settings ui() { return main.settings; }
    private SharedPreferences prefs() { return main.getPreferences(Main.MODE_PRIVATE); }

    // ---- the song on screen ----

    String currentName() { return prefs().getString(CUR_NAME, null); }

    boolean unsaved() {
        long base = prefs().contains(CUR_BASE) ? prefs().getLong(CUR_BASE, 0) : Engine.defaultDigest();
        return Engine.songDigest() != base;
    }

    private void setCurrent(String id, String name) {
        prefs().edit().putString(CUR_ID, id).putString(CUR_NAME, name).putLong(CUR_BASE, Engine.songDigest()).apply();
    }

    List<Entry> list() {
        List<Entry> out = new ArrayList<>();
        String all = new String(Engine.songList(dir.getPath()), StandardCharsets.UTF_8);
        for (String line : all.split("\n")) {
            String[] f = line.split("\t", 3);
            if (f.length < 3) continue;
            Entry e = new Entry();
            e.id = f[0];
            e.saved = Long.parseLong(f[1]);
            e.name = f[2];
            e.ok = !e.name.isEmpty();
            out.add(e);
        }
        return out;
    }

    static String clean(String s) {
        return new String(Engine.songClean(s.getBytes(StandardCharsets.UTF_8)), StandardCharsets.UTF_8);
    }

    private Entry byName(String name) {
        for (Entry e : list()) if (e.ok && e.name.equalsIgnoreCase(name)) return e;
        return null;
    }

    // ---- page ----

    View build() {
        content = ui().column();
        fill();
        return ui().page("Songs", content);
    }

    /** Lists changed: build the rows again. The scroll position stays. */
    void refresh() {
        if (content == null) return;
        content.removeAllViews();
        fill();
    }

    private void fill() {
        Settings s = ui();
        content.addView(s.header("Songs"));
        LinearLayout g = s.group();
        View save = s.row("Save this song", saveText(), false, v -> saveDialog(null));
        saveStatus = support(save);
        g.addView(save);
        List<Entry> songs = list();
        for (Entry e : songs) {
            String when = DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT).format(new Date(e.saved));
            if (e.ok) g.addView(more(s.row(e.name, when, false, v -> openAsk(e)), e.name, () -> songMenu(e)));
            else g.addView(s.row("Unreadable song", "This file is damaged and can't be opened", false, v -> songMenu(e)));
        }
        content.addView(g);
        if (songs.isEmpty()) content.addView(note("No saved songs yet. Tap Save this song to keep what you made."));

        content.addView(s.header("Recordings"));
        g = s.group();
        View rec = s.row("Make a recording", "", false, v -> recordTapped());
        recStatus = support(rec);
        g.addView(rec);
        g.addView(s.row("Format", formatText(), false, v -> formatDialog()));
        List<Takes.Rec> recs = main.takes.list();
        for (Takes.Rec r : recs) g.addView(recRow(r));
        content.addView(g);
        if (recs.isEmpty()) content.addView(note("No recordings yet. They go to Music/Stepbox."));
        else content.addView(note("Saved in Music/Stepbox."));
        update();
    }

    private TextView support(View row) {
        LinearLayout tx = (LinearLayout) ((LinearLayout) row).getChildAt(0);
        return tx.getChildCount() > 1 ? (TextView) tx.getChildAt(1) : null;
    }

    private TextView note(String text) {
        TextView t = ui().text(text, 14, ui().variant);
        t.setPadding(ui().px(16), ui().px(8), ui().px(16), 0);
        return t;
    }

    private String saveText() {
        String n = currentName();
        if (n == null) return unsaved() ? "This song isn't saved yet" : "Saves patterns A to D, tempo, swing and sounds";
        return unsaved() ? "“" + n + "” has unsaved changes" : "“" + n + "” is saved";
    }

    private String formatText() {
        return main.takes.format() == Engine.FORMAT_WAV ? "WAV: full quality, large" : "M4A: small, good for sharing";
    }

    /** Live status of Make a recording; called from the recording tick. */
    void update() {
        if (recStatus == null) return;
        int st = main.takes.state();
        String t;
        if (st == Engine.REC_ARMED) t = "Armed: starts when you press PLAY. Tap to cancel.";
        else if (st == Engine.REC_RECORDING || st == Engine.REC_TAIL) t = "Recording " + time(Engine.recSeconds()) + ". Tap to stop.";
        else if (main.takes.saving()) t = "Saving the recording… " + Math.round(main.takes.exportProgress() * 100) + "%";
        else t = "Records from PLAY to STOP";
        if (!t.contentEquals(recStatus.getText())) recStatus.setText(t);
        if (saveStatus != null) {
            String s = saveText();
            if (!s.contentEquals(saveStatus.getText())) saveStatus.setText(s);
        }
    }

    static String time(double seconds) {
        long s = Math.max(0, (long) seconds);
        return s / 60 + ":" + (s % 60 < 10 ? "0" : "") + s % 60;
    }

    private View recRow(Takes.Rec r) {
        boolean on = r.uri.equals(main.takes.playing());
        String full = r.name != null ? r.name : "Recording";
        int dot = full.lastIndexOf('.');
        String name = dot > 0 ? full.substring(0, dot) : full, kind = dot > 0 ? full.substring(dot + 1).toUpperCase(java.util.Locale.ROOT) : "";
        String when = DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT).format(new Date(r.date));
        String sub = (on ? "Playing. Tap to stop · " : "") + (r.durationMs > 0 ? time(r.durationMs / 1000.0) + " · " : "")
                + (kind.isEmpty() ? "" : kind + " · ") + when;
        return more(ui().row(name, sub, false, v -> main.takes.play(r.uri)), name, () -> recMenu(r));
    }

    // A row's tap does the main thing (open a song, play a recording); the ⋮ button holds the rest.
    private View more(View v, String name, Runnable menu) {
        LinearLayout row = (LinearLayout) v;
        ImageButton more = new ImageButton(main);
        more.setImageResource(R.drawable.ic_more);
        more.setImageTintList(ColorStateList.valueOf(ui().variant));
        RippleDrawable rd = new RippleDrawable(ColorStateList.valueOf(ui().ripple), null, null);
        rd.setRadius(ui().px(24));
        more.setBackground(rd);
        more.setContentDescription("More options for " + name);
        more.setOnClickListener(x -> menu.run());
        row.addView(more, new LinearLayout.LayoutParams(ui().px(48), ui().px(48)));
        return row;
    }

    // ---- recordings ----

    private static String display(Takes.Rec r) {
        String n = r.name != null ? r.name : "Recording";
        return n.lastIndexOf('.') > 0 ? n.substring(0, n.lastIndexOf('.')) : n;
    }

    private void recordTapped() {
        int st = main.takes.state();
        if (st == Engine.REC_ARMED) {
            main.takes.stop();
        } else if (st == Engine.REC_RECORDING || st == Engine.REC_TAIL) {
            main.takes.stop();
        } else if (main.takes.saving()) {
            Toast.makeText(main, "Wait until the last recording is saved.", Toast.LENGTH_SHORT).show();
        } else {
            main.takes.stopPlayback();
            main.takes.arm();
            if (main.takes.state() == Engine.REC_ARMED) main.goBack();  // back to the pad, armed
        }
        update();
    }

    private void formatDialog() {
        String[] items = {"M4A: small, good for sharing", "WAV: full quality, large"};
        ui().dialog().setTitle("Recording format")
                .setSingleChoiceItems(items, main.takes.format(), (d, w) -> {
                    main.takes.setFormat(w);
                    d.dismiss();
                    refresh();
                })
                .setNegativeButton("Cancel", null).show();
    }

    private void recMenu(Takes.Rec r) {
        String[] items = {"Rename", "Share", "Delete"};
        ui().dialog().setTitle(display(r)).setItems(items, (d, w) -> {
            if (w == 0) {
                String base = r.name != null && r.name.lastIndexOf('.') > 0 ? r.name.substring(0, r.name.lastIndexOf('.')) : r.name;
                nameDialog("Rename recording", base, "Rename", n -> {
                    if (!main.takes.rename(r, n)) Toast.makeText(main, "Couldn't rename it.", Toast.LENGTH_SHORT).show();
                    refresh();
                });
            } else if (w == 1) {
                main.takes.share(r);
            } else {
                ui().confirm("Delete “" + display(r) + "”?", "The recording is deleted from Music/Stepbox. This can't be undone.",
                        "Delete", () -> {
                            main.takes.delete(r);
                            refresh();
                        });
            }
        }).show();
    }

    // ---- songs ----

    interface Named { void name(String n); }

    private void nameDialog(String title, String initial, String ok, Named done) {
        EditText in = new EditText(main);
        in.setSingleLine(true);
        in.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES);
        in.setText(initial != null ? initial : "");
        in.setSelectAllOnFocus(true);
        in.setTextColor(ui().onSurface);
        FrameLayout box = new FrameLayout(main);
        box.setPadding(ui().px(20), ui().px(8), ui().px(20), 0);
        box.addView(in, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        AlertDialog d = ui().dialog().setTitle(title).setView(box)
                .setPositiveButton(ok, (dd, w) -> done.name(clean(in.getText().toString())))
                .setNegativeButton("Cancel", null).create();
        d.setOnShowListener(x -> {
            Button b = d.getButton(AlertDialog.BUTTON_POSITIVE);
            b.setEnabled(!clean(in.getText().toString()).isEmpty());
            in.addTextChangedListener(new TextWatcher() {
                @Override public void beforeTextChanged(CharSequence c, int a, int b2, int e) {}
                @Override public void onTextChanged(CharSequence c, int a, int b2, int e) {}
                @Override public void afterTextChanged(Editable e) { b.setEnabled(!clean(e.toString()).isEmpty()); }
            });
            in.requestFocus();
        });
        d.getWindow().setSoftInputMode(android.view.WindowManager.LayoutParams.SOFT_INPUT_STATE_VISIBLE);
        d.show();
    }

    /** Save this song; then runs after, if given. */
    void saveDialog(Runnable after) {
        String initial = currentName();
        if (initial == null) initial = "Song " + (list().size() + 1);
        nameDialog("Save this song", initial, "Save", name -> {
            Entry same = byName(name);
            if (same != null) {
                ui().confirm("Replace “" + same.name + "”?", "A saved song already has this name. Saving replaces it.",
                        "Replace", () -> save(same.id, name, after));
            } else {
                save(null, name, after);
            }
        });
    }

    private void save(String id, String name, Runnable after) {
        String got = Engine.songSave(dir.getPath(), id, name.getBytes(StandardCharsets.UTF_8), System.currentTimeMillis());
        if (got == null) {
            Toast.makeText(main, "Couldn't save the song. The phone may be out of space.", Toast.LENGTH_LONG).show();
            return;
        }
        setCurrent(got, name);
        Toast.makeText(main, "Saved “" + name + "”", Toast.LENGTH_SHORT).show();
        refresh();
        if (after != null) after.run();
    }

    private void songMenu(Entry e) {
        if (!e.ok) {
            ui().confirm("Delete unreadable song?", "This saved song is damaged and can't be opened. This can't be undone.", "Delete", () -> {
                Engine.songDelete(dir.getPath(), e.id);
                refresh();
            });
            return;
        }
        String[] items = {"Rename", "Delete"};
        ui().dialog().setTitle(e.name).setItems(items, (d, w) -> {
            if (w == 0) rename(e);
            else ui().confirm("Delete “" + e.name + "”?", "The saved song is deleted. This can't be undone.", "Delete", () -> {
                Engine.songDelete(dir.getPath(), e.id);
                if (e.id.equals(prefs().getString(CUR_ID, null))) prefs().edit().remove(CUR_ID).remove(CUR_NAME).remove(CUR_BASE).apply();
                refresh();
            });
        }).show();
    }

    private void rename(Entry e) {
        nameDialog("Rename song", e.name, "Rename", name -> {
            Entry same = byName(name);
            if (same != null && !same.id.equals(e.id)) {
                Toast.makeText(main, "There's already a song called “" + same.name + "”.", Toast.LENGTH_LONG).show();
                return;
            }
            if (!Engine.songRename(dir.getPath(), e.id, name.getBytes(StandardCharsets.UTF_8))) {
                Toast.makeText(main, "Couldn't rename it.", Toast.LENGTH_LONG).show();
                return;
            }
            if (e.id.equals(prefs().getString(CUR_ID, null))) prefs().edit().putString(CUR_NAME, name).apply();
            refresh();
        });
    }

    private void openAsk(Entry e) {
        if (unsaved()) {
            ui().dialog().setTitle("Save the current song first?")
                    .setMessage("Opening “" + e.name + "” replaces the song on screen, and its changes aren't saved.")
                    .setPositiveButton("Save first", (d, w) -> saveDialog(() -> open(e)))
                    .setNeutralButton("Cancel", null)
                    .setNegativeButton("Don't save", (d, w) -> open(e))
                    .show();
        } else {
            ui().confirm("Open “" + e.name + "”?", "It replaces the song on screen.", "Open", () -> open(e));
        }
    }

    private void open(Entry e) {
        main.setPlaying(false);
        main.releaseAll();
        if (!Engine.songOpen(dir.getPath(), e.id)) {
            Toast.makeText(main, "This song can't be opened. The file may be damaged.", Toast.LENGTH_LONG).show();
            return;
        }
        setCurrent(e.id, e.name);
        main.songLoaded();
        Toast.makeText(main, "Opened “" + e.name + "”", Toast.LENGTH_SHORT).show();
        refresh();
    }
}
