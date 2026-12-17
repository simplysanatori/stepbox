package dev.sana.stepbox;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.os.Build;
import android.util.SparseArray;
import android.view.Choreographer;
import android.view.DisplayCutout;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;

import java.util.Arrays;

/**
 * The whole screen: transport, patterns, effects, tracks, 16 steps, sliders and keys.
 * Landscape puts each group on one row; portrait wraps them and stacks the two octaves.
 */
final class PadView extends View {
    interface Host {
        void setPlaying(boolean p);
        void placeButtons(RectF gear, RectF songs, float textSize);  // real views over this one, for TalkBack
    }

    private static final String[] TRACK = {"KICK", "SNARE", "HAT", "PERC", "BASS", "LEAD", "ARP", "CHORD",
            "CLAP", "RIDE", "OPEN", "CRASH"};  // the engine's order
    private static final int BASS = 4;
    // where the tracks sit: drums, hats and cymbals, then the note tracks
    private static final int[] ORDER = {0, 1, 8, 3, 2, 10, 9, 11, 4, 5, 6, 7};
    private static boolean melodic(int t) { return t >= BASS && t < BASS + 4; }
    private static final int[] COL = {0xFFE4572E, 0xFFF2A541, 0xFFF6D55C, 0xFF9BC53D, 0xFF3CAEA3, 0xFF20A4F3, 0xFF8E7CC3, 0xFFE56399,
            0xFFFF8A80, 0xFF86D6A5, 0xFFD3C16B, 0xFF7CC7D8};
    private static final String[] BTN = {"PLAY", "REC", "UNDO", "CLEAR", "MUTE", "COPY"};
    private static final int B_PLAY = 0, B_REC = 1, B_UNDO = 2, B_CLEAR = 3, B_MUTE = 4, B_COPY = 5;
    private static final String[] FXN = {"FILTER", "REPEAT", "CRUSH"};
    private static final String[] SLIDER = {"TEMPO", "SWING", "TONE", "DECAY", "LEVEL"};
    private static final String[] NOTE = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    private static final int R_BTN = 100, R_PAT = 200, R_FX = 300, R_TRACK = 400, R_STEP = 500, R_SLIDER = 600, R_KEY = 700,
            R_CHAIN = 800;
    private static final int BARS = 4;  // patterns the strip shows at once
    private static final int BG = 0xFF101216, CELL = 0xFF1B1E25, CELL_BEAT = 0xFF272B35, TEXT = 0xFFE8E6E1, DIM = 0xFF7A808C,
            STEP_BEAT = 0xFF313643, MUTED = 0xFF8C929E;  // muted names: 4.5:1 on CELL
    private static final int MAX_KEYS = 32;

    private final Host host;
    private final RectF[] btnR = rects(BTN.length), patR = rects(Engine.PATTERNS), fxR = rects(Engine.FX),
            trackR = rects(Engine.TRACKS), stepR = rects(Engine.STEPS), sliderR = rects(SLIDER.length),
            keyR = rects(MAX_KEYS);
    private final RectF gearR = new RectF(), songsR = new RectF(), chainR = new RectF();
    private final RectF[] barR = rects(BARS);  // the strip's four places; patR slides through them
    private final RectF strip = new RectF();
    private final int[] sliderHeld = new int[5];  // fingers on each slider
    boolean haptics;
    private final int[] keyNote = new int[MAX_KEYS];
    private final boolean[] keyBlack = new boolean[MAX_KEYS];
    private int keyCount;
    private final RectF keyArea = new RectF();
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), stroke = new Paint(Paint.ANTI_ALIAS_FLAG),
            text = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final float dp;
    private float round, gap;
    // one text size per row of a group, set in layout()
    private final float[] btnTS = new float[BTN.length], patTS = new float[Engine.PATTERNS], fxTS = new float[Engine.FX],
            trackTS = new float[Engine.TRACKS], sliderTS = new float[SLIDER.length];
    private float stepTS, capTS, chainTS;
    private float scroll;          // patterns slid past the left edge, 0 to PATTERNS - BARS
    private int page;              // where it rests: 0 is A to D, 1 is E to H
    private int dragId = -1;       // the finger on the strip
    private float dragX, dragFrom;
    private boolean dragging;
    private int shownPat = -1, copyFrom;
    private long slideAt;          // last animation frame, 0 when still
    private int insL, insT, insR, insB, rotation = -1;
    private boolean portrait;

    /** One finger on the screen and what it is doing. */
    private static final class Ptr {
        final int role;
        int track = -1, key = -1, step = -1, pattern = -1;
        long seq;
        boolean used;  // a held step got a note from a key
        Ptr(int role) { this.role = role; }
    }

    private final SparseArray<Ptr> ptrs = new SparseArray<>();
    private final int[] sounding = new int[Engine.TRACKS];  // pointer id playing each track, or -1
    private final int[] fxCount = new int[Engine.FX];
    private long seq;
    private int heldPointer = -1;  // the step being held, keys write into it
    private boolean rec, recSnapped, copyArmed;

    private boolean ticking;
    private int drawnStep = -2;
    private boolean drawnPlaying;
    private final Choreographer.FrameCallback tick = new Choreographer.FrameCallback() {
        @Override public void doFrame(long t) {
            boolean p = Engine.isPlaying();
            if (p != drawnPlaying || Engine.curStep() != drawnStep) invalidate();
            if (p && isAttachedToWindow()) Choreographer.getInstance().postFrameCallback(this);
            else ticking = false;
        }
    };

    PadView(Context c, Host host) {
        super(c);
        this.host = host;
        dp = getResources().getDisplayMetrics().density;
        Arrays.fill(sounding, -1);
        stroke.setStyle(Paint.Style.STROKE);
        text.setTextAlign(Paint.Align.CENTER);
        text.setTypeface(Typeface.DEFAULT_BOLD);
        setContentDescription("Stepbox groovebox: twelve tracks, sixteen steps, eight patterns, a two octave keyboard. "
                + "Touch controls only, no screen reader support yet.");
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);
    }

    private static RectF[] rects(int n) {
        RectF[] r = new RectF[n];
        for (int i = 0; i < n; i++) r[i] = new RectF();
        return r;
    }

    // ---- layout ----

    @Override public WindowInsets onApplyWindowInsets(WindowInsets in) {
        int l, t, r, b;
        if (Build.VERSION.SDK_INT >= 30) {
            // Ignoring visibility: a swipe that shows the bars for a moment must not move the controls.
            android.graphics.Insets nav = in.getInsetsIgnoringVisibility(WindowInsets.Type.navigationBars());
            android.graphics.Insets cut = in.getInsets(WindowInsets.Type.displayCutout());
            l = Math.max(nav.left, cut.left);
            t = Math.max(nav.top, cut.top);
            r = Math.max(nav.right, cut.right);
            b = Math.max(nav.bottom, cut.bottom);
        } else {
            DisplayCutout cut = in.getDisplayCutout();
            @SuppressWarnings("deprecation") int sl = in.getStableInsetLeft(), sr = in.getStableInsetRight(),
                    sb = in.getStableInsetBottom();
            l = Math.max(sl, cut != null ? cut.getSafeInsetLeft() : 0);
            t = cut != null ? cut.getSafeInsetTop() : 0;
            r = Math.max(sr, cut != null ? cut.getSafeInsetRight() : 0);
            b = Math.max(sb, cut != null ? cut.getSafeInsetBottom() : 0);
        }
        if (l != insL || t != insT || r != insR || b != insB) {
            insL = l;
            insT = t;
            insR = r;
            insB = b;
            layout(getWidth(), getHeight());
            invalidate();
        }
        checkRotation();
        return in;
    }

    @Override protected void onSizeChanged(int w, int h, int ow, int oh) {
        if (ow != 0 && oh != 0) releaseAll();  // controls move under the fingers
        layout(w, h);
        checkRotation();
    }

    /** Called on configuration and display changes, which include 180 degree flips. */
    void displayChanged() {
        checkRotation();
        requestApplyInsets();
    }

    private void checkRotation() {
        int rot = getDisplay() != null ? getDisplay().getRotation() : 0;
        if (rot != rotation) {
            if (rotation >= 0) releaseAll();
            rotation = rot;
        }
    }

    private void layout(int w, int h) {
        if (w <= 0 || h <= 0) return;
        gap = Math.max(3 * dp, Math.min(w, h) * 0.008f);
        float x0 = insL + gap, x1 = w - insR - gap, y = insT + gap, y1 = h - insB - gap, hh = y1 - y;
        portrait = h > w;
        round = Math.min(8 * dp, Math.min(w, h) * 0.014f);
        if (portrait) {
            y = cells(x0, x1, y, hh * 0.062f, btnR[0], btnR[1], btnR[2], btnR[3], btnR[4], btnR[5], songsR, gearR);
            y = cells(x0, x1, y, hh * 0.078f, barR[0], barR[1], barR[2], barR[3], chainR, null, fxR[0], fxR[1], fxR[2]);
            for (int i = 0; i < Engine.TRACKS; i += 4)
                y = cells(x0, x1, y, hh * 0.058f, trackR[ORDER[i]], trackR[ORDER[i + 1]], trackR[ORDER[i + 2]], trackR[ORDER[i + 3]]);
            y = cells(x0, x1, y, hh * 0.09f, stepR[0], stepR[1], stepR[2], stepR[3], stepR[4], stepR[5], stepR[6], stepR[7]);
            y = cells(x0, x1, y, hh * 0.09f, stepR[8], stepR[9], stepR[10], stepR[11], stepR[12], stepR[13], stepR[14], stepR[15]);
            y = cells(x0, x1, y, hh * 0.052f, sliderR[0], sliderR[1]);
            y = cells(x0, x1, y, hh * 0.052f, sliderR[2], sliderR[3], sliderR[4]);
            float mid = (y + y1) / 2;
            keyCount = 0;
            keys(12, 24, x0, x1, y, mid - gap / 2);  // upper octave on top, like a second manual
            keys(0, 12, x0, x1, mid + gap / 2, y1);
        } else {
            y = cells(x0, x1, y, hh * 0.125f, btnR[0], btnR[1], btnR[2], btnR[3], btnR[4], btnR[5], null,
                    barR[0], barR[1], barR[2], barR[3], chainR, null, fxR[0], fxR[1], fxR[2], null, songsR, gearR);
            RectF[] row = new RectF[Engine.TRACKS];
            for (int i = 0; i < row.length; i++) row[i] = trackR[ORDER[i]];
            y = cells(x0, x1, y, hh * 0.115f, row);
            y = cells(x0, x1, y, hh * 0.15f, stepR);
            y = cells(x0, x1, y, hh * 0.105f, sliderR);
            keyCount = 0;
            keys(0, 24, x0, x1, y, y1);
        }
        keyArea.set(x0, keyR[0].top, x1, y1);
        strip.set(barR[0].left, barR[0].top, barR[BARS - 1].right, barR[0].bottom);
        placePatterns();
        textSizes();
        host.placeButtons(gearR, songsR, btnTS[0]);
        // keep the edge-swipe back gesture off the keyboard and the pattern strip
        setSystemGestureExclusionRects(Arrays.asList(
                new Rect((int) keyArea.left - (int) gap - insL, (int) keyArea.top, w, h),
                new Rect(0, (int) strip.top, w, (int) strip.bottom)));
    }

    /** Slides the pattern letters to the scroll position. The bottom edge is left for the page marks. */
    private void placePatterns() {
        float pitch = barR[0].width() + gap, b = strip.bottom - markH() - gap * 0.6f;
        for (int p = 0; p < Engine.PATTERNS; p++) {
            float l = strip.left + (p - scroll) * pitch;
            patR[p].set(l, strip.top, l + barR[0].width(), b);
        }
    }

    private float markH() { return 3 * dp; }

    private static final int MAX_SCROLL = Engine.PATTERNS - BARS;

    /** Glides the strip to the half it rests on. Runs from onDraw, at most once a frame. */
    private void slide() {
        float to = page * BARS;
        if (dragging || scroll == to) { slideAt = 0; return; }
        long now = android.os.SystemClock.uptimeMillis();
        float dt = slideAt == 0 ? 16 : Math.min(50, now - slideAt);
        slideAt = now;
        scroll += (to - scroll) * (1 - (float) Math.exp(-dt / 55f));
        if (Math.abs(to - scroll) < 0.01f) scroll = to;
        placePatterns();
        postInvalidateOnAnimation();
    }

    /** Spreads the cells evenly over one row; a null leaves a half-cell gap between groups. */
    private float cells(float x0, float x1, float y, float h, RectF... r) {
        float units = 0;
        for (RectF c : r) units += c == null ? 0.35f : 1f;
        float cw = (x1 - x0 + gap) / units, x = x0;
        for (RectF c : r) {
            if (c == null) { x += cw * 0.35f; continue; }
            c.set(x, y, x + cw - gap, y + h);
            x += cw;
        }
        return y + h + gap;
    }

    private void keys(int lo, int hi, float x0, float x1, float y0, float y1) {
        int whites = 0;
        for (int k = lo; k <= hi; k++) if (!isBlack(k)) whites++;
        float ww = (x1 - x0) / whites;
        int i = 0, first = keyCount;
        for (int k = lo; k <= hi; k++) {
            if (isBlack(k)) continue;
            keyR[keyCount].set(x0 + i * ww + gap / 4, y0, x0 + (i + 1) * ww - gap / 4, y1);
            keyNote[keyCount] = k;
            keyBlack[keyCount++] = false;
            i++;
        }
        for (int k = lo; k <= hi; k++) {
            if (!isBlack(k)) continue;
            float cx = 0;  // right edge of the white key below
            for (int j = first; j < first + whites; j++) if (keyNote[j] == k - 1) cx = keyR[j].right + gap / 4;
            keyR[keyCount].set(cx - ww * 0.3f, y0, cx + ww * 0.3f, y0 + (y1 - y0) * 0.55f);
            keyNote[keyCount] = k;
            keyBlack[keyCount++] = true;
        }
    }

    /** Largest size at which every candidate label fits the cell. */
    private float fit(RectF r, float frac, String... labels) {
        float size = Math.min(r.height() * frac, 20 * dp);
        text.setTextSize(size);
        for (String l : labels) {
            float w = text.measureText(l), max = r.width() * 0.84f;
            if (w > max) {
                size *= max / w;
                text.setTextSize(size);
            }
        }
        return size;
    }

    /** Cells of one group on the same row share the smallest size. */
    private static void shareRows(RectF[] r, float[] size) {
        for (int i = 0; i < r.length; i++) {
            float m = size[i];
            for (int j = 0; j < r.length; j++) if (r[j].top == r[i].top) m = Math.min(m, size[j]);
            size[i] = m;
        }
    }

    private void textSizes() {
        for (int i = 0; i < BTN.length; i++)
            btnTS[i] = i == B_PLAY ? fit(btnR[i], 0.32f, "PLAY", "STOP") : i == B_COPY ? fit(btnR[i], 0.32f, "COPY", "TO...") : fit(btnR[i], 0.32f, BTN[i]);
        for (int i = 0; i < Engine.PATTERNS; i++) patTS[i] = fit(patR[i], 0.46f, "D", "G");
        chainTS = fit(chainR, 0.26f, "CHAIN");
        // effects keep room for the HOLD caption
        for (int i = 0; i < Engine.FX; i++) fxTS[i] = fit(fxR[i], 0.26f, FXN[i]);
        for (int t = 0; t < Engine.TRACKS; t++) trackTS[t] = fit(trackR[t], 0.30f, TRACK[t]);
        for (int i = 0; i < SLIDER.length; i++)
            sliderTS[i] = fit(sliderR[i], 0.36f, i == 0 ? "TEMPO 200" : i == 1 ? "SWING 75%" : SLIDER[i] + " 100%");
        // the whole top row, SONGS included, shares one size
        float top = fit(songsR, 0.32f, "SONGS", "ARMED", "SAVING", "\u25CF 9:59");
        for (float v : btnTS) top = Math.min(top, v);
        Arrays.fill(btnTS, top);
        shareRows(patR, patTS);
        for (float v : fxTS) chainTS = Math.min(chainTS, v);
        Arrays.fill(fxTS, chainTS);  // CHAIN and the effects sit side by side
        shareRows(trackR, trackTS);
        shareRows(sliderR, sliderTS);
        stepTS = fit(stepR[0], 0.28f, "C#'", "13");
        capTS = Math.max(9 * dp, Math.min(fxTS[0] * 0.62f, 11 * dp));
    }

    private static boolean isBlack(int k) {
        int s = k % 12;
        return s == 1 || s == 3 || s == 6 || s == 8 || s == 10;
    }

    // ---- drawing ----

    @Override protected void onDraw(Canvas c) {
        c.drawColor(BG);
        final boolean playing = Engine.isPlaying();
        final int cur = Engine.curStep(), sel = Engine.getTrack(), pat = Engine.getPattern(), col = COL[sel];
        drawnStep = cur;
        drawnPlaying = playing;
        if (pat != shownPat) {  // a chain moved on, or a song opened: bring its letter into view
            if (dragId < 0 && !copyArmed) page = pat / BARS;
            shownPat = pat;
        }
        slide();

        for (int i = 0; i < BTN.length; i++) {
            boolean on = i == B_PLAY ? playing : i == B_REC ? rec : i == B_MUTE ? Engine.getMute(sel) : i == B_COPY && copyArmed;
            boolean dim = i == B_UNDO && !Engine.canUndo();
            int bg = !on ? CELL_BEAT : i == B_PLAY ? 0xFF3DDC84 : i == B_REC ? 0xFFE5484D : i == B_MUTE ? 0xFFF2A541 : TEXT;
            box(c, btnR[i], bg);
            String s = i == B_PLAY && playing ? "STOP" : i == B_COPY && copyArmed ? "TO..." : BTN[i];
            label(c, btnR[i], s, on ? BG : dim ? DIM : TEXT, btnTS[i]);
        }

        c.save();
        c.clipRect(strip);
        for (int p = 0; p < Engine.PATTERNS; p++) {
            RectF r = patR[p];
            if (r.right < strip.left || r.left > strip.right) continue;
            box(c, r, p == pat ? TEXT : CELL_BEAT);
            label(c, r, String.valueOf((char) ('A' + p)), p == pat ? BG : TEXT, patTS[p]);
            if (p != pat && !Engine.patternEmpty(p)) {  // a dot: something is in there
                fill.setColor(DIM);
                c.drawCircle(r.right - r.height() * 0.16f, r.top + r.height() * 0.16f, r.height() * 0.06f, fill);
            }
            if (copyArmed && p != copyFrom) {
                stroke.setColor(TEXT);
                stroke.setStrokeWidth(2 * dp);
                c.drawRoundRect(r, round, round, stroke);
            }
        }
        c.restore();
        for (int h = 0; h < 2; h++) {  // one mark per half: bright for the one in view, a dot if the other has steps
            float w = (strip.width() - gap) / 2, l = strip.left + h * (w + gap), t = strip.bottom - markH();
            boolean here = h == page, used = false;
            for (int p = h * BARS; p < (h + 1) * BARS; p++) used |= !Engine.patternEmpty(p);
            fill.setColor(here ? TEXT : STEP_BEAT);
            c.drawRoundRect(l, t, l + w, strip.bottom, markH() / 2, markH() / 2, fill);
            if (!here && used) {
                fill.setColor(TEXT);
                c.drawCircle(l + w / 2, t + markH() / 2, markH(), fill);
            }
        }
        boolean chained = Engine.getChain();
        box(c, chainR, chained ? 0xFF3DDC84 : CELL_BEAT);
        label(c, chainR, "CHAIN", chained ? BG : TEXT, chainTS);

        for (int i = 0; i < Engine.FX; i++) {
            boolean on = Engine.getFx(i);
            // hold controls: outlined, with a HOLD caption, filled only while held
            RectF r = fxR[i];
            box(c, r, on ? TEXT : BG);
            if (!on) {
                stroke.setColor(DIM);
                stroke.setStrokeWidth(1.5f * dp);
                c.drawRoundRect(r.left + dp, r.top + dp, r.right - dp, r.bottom - dp, round, round, stroke);
            }
            float capH = capTS * 1.1f, cy = r.centerY() - capH * 0.45f;
            labelAt(c, r, FXN[i], on ? BG : TEXT, fxTS[i], cy);
            labelAt(c, r, "HOLD", on ? BG : DIM, capTS, cy + (fxTS[i] + capH) * 0.6f);
        }

        for (int t = 0; t < Engine.TRACKS; t++) {
            boolean muted = Engine.getMute(t);
            boolean hit = cur >= 0 && !muted && Engine.getStep(t, cur) != 0;
            // flash: light text on a darkened track colour, at least 4.5:1 for all of them
            box(c, trackR[t], t == sel ? COL[t] : hit ? blend(CELL, COL[t], 0.35f) : CELL);
            int ink = t == sel ? BG : muted ? MUTED : hit ? TEXT : COL[t];
            if (t == BASS) {  // two sounds: tap BASS again to change
                RectF r = trackR[t];
                float cap = Math.max(8 * dp, trackTS[t] * 0.6f), cy = r.centerY() - cap * 0.55f;
                labelAt(c, r, TRACK[t], ink, trackTS[t], cy);
                labelAt(c, r, Engine.getBari() ? "BARI" : "SYNTH", t == sel ? BG : DIM, cap, cy + (trackTS[t] + cap) * 0.58f);
            } else {
                label(c, trackR[t], TRACK[t], ink, trackTS[t]);
            }
            if (muted) {
                fill.setColor(t == sel ? BG : DIM);
                RectF r = trackR[t];
                c.drawRect(r.left + r.width() * 0.2f, r.bottom - r.height() * 0.1f - dp,
                        r.right - r.width() * 0.2f, r.bottom - r.height() * 0.1f + dp, fill);
            }
        }

        Ptr held = heldPointer >= 0 ? ptrs.get(heldPointer) : null;
        int heldStep = held != null && held.track == sel && held.pattern == pat ? held.step : -1;
        for (int s = 0; s < Engine.STEPS; s++) {
            int v = Engine.getStep(sel, s);
            boolean beat = s % 4 == 0;
            box(c, stepR[s], v != 0 ? col : beat ? STEP_BEAT : CELL);
            if (v != 0 && melodic(sel)) label(c, stepR[s], NOTE[(v - 1) % 12] + (v > 12 ? "'" : ""), BG, stepTS);
            if (v == 0 && beat) {  // beat numbers 1, 5, 9, 13 on off steps
                RectF r = stepR[s];
                text.setColor(MUTED);
                text.setTextSize(Math.min(stepTS * 0.7f, 13 * dp));
                text.setTextAlign(Paint.Align.LEFT);
                c.drawText(String.valueOf(s + 1), r.left + round * 0.8f, r.top - text.ascent() + round * 0.5f, text);
                text.setTextAlign(Paint.Align.CENTER);
            }
            if (s == cur || s == heldStep) {
                stroke.setColor(TEXT);
                stroke.setStrokeWidth(Math.max(2 * dp, round * 0.4f));
                c.drawRoundRect(stepR[s], round, round, stroke);
            }
        }

        for (int i = 0; i < SLIDER.length; i++) {
            RectF r = sliderR[i];
            box(c, r, CELL);
            fill.setColor(i < 2 ? DIM : blend(CELL, col, 0.75f));
            c.save();
            c.clipRect(r.left, r.top, r.left + r.width() * sliderValue(i, sel), r.bottom);
            c.drawRoundRect(r, round, round, fill);
            c.restore();
            String s = i == 0 ? "TEMPO " + Math.round(Engine.getBpm()) : i == 1 ? "SWING " + Math.round(Engine.getSwing()) + "%"
                    : sliderHeld[i] > 0 ? SLIDER[i] + " " + Math.round(Engine.getParam(sel, i - 2) * 100) + "%" : SLIDER[i];
            label(c, r, s, TEXT, sliderTS[i]);
        }

        int last = Engine.lastKey(sel);
        for (int pass = 0; pass < 2; pass++) {
            for (int k = 0; k < keyCount; k++) {
                if (keyBlack[k] != (pass == 1)) continue;
                RectF r = keyR[k];
                boolean down = isDown(keyNote[k]);
                fill.setColor(down ? col : keyBlack[k] ? 0xFF15171B : TEXT);
                c.drawRoundRect(r, round * 0.6f, round * 0.6f, fill);
                if (!keyBlack[k] && keyNote[k] % 12 == 0) {
                    text.setColor(down ? BG : DIM);
                    text.setTextSize(Math.min(r.width() * 0.4f, 14 * dp));
                    c.drawText(keyNote[k] == 0 ? "C" : keyNote[k] == 12 ? "C'" : "C''", r.centerX(), r.top + text.getTextSize() * 1.4f, text);
                }
                if (keyNote[k] == last && !down) {
                    fill.setColor(col);
                    float rr = Math.min(r.width() * 0.14f, 6 * dp);
                    c.drawCircle(r.centerX(), r.bottom - rr * 2.4f, rr, fill);
                }
            }
        }
    }

    private boolean isDown(int note) {
        for (int i = 0; i < ptrs.size(); i++) {
            Ptr p = ptrs.valueAt(i);
            if (p.role == R_KEY && p.key == note) return true;
        }
        return false;
    }

    private void box(Canvas c, RectF r, int color) {
        fill.setColor(color);
        c.drawRoundRect(r, round, round, fill);
    }

    private void label(Canvas c, RectF r, String s, int color, float size) {
        labelAt(c, r, s, color, size, r.centerY());
    }

    private void labelAt(Canvas c, RectF r, String s, int color, float size, float cy) {
        text.setColor(color);
        text.setTextSize(size);
        c.drawText(s, r.centerX(), cy - (text.ascent() + text.descent()) / 2, text);
    }

    private static int blend(int a, int b, float t) {
        int r = (int) (((a >> 16) & 255) + (((b >> 16) & 255) - ((a >> 16) & 255)) * t);
        int g = (int) (((a >> 8) & 255) + (((b >> 8) & 255) - ((a >> 8) & 255)) * t);
        int bl = (int) ((a & 255) + ((b & 255) - (a & 255)) * t);
        return 0xFF000000 | r << 16 | g << 8 | bl;
    }

    private static float sliderValue(int i, int sel) {
        if (i == 0) return (Engine.getBpm() - Engine.BPM_MIN) / (Engine.BPM_MAX - Engine.BPM_MIN);
        if (i == 1) return (Engine.getSwing() - Engine.SWING_MIN) / (Engine.SWING_MAX - Engine.SWING_MIN);
        return Engine.getParam(sel, i - 2);
    }

    /** Redraw now, and keep redrawing on step changes while playing. */
    void refresh() {
        invalidate();
        if (!ticking && Engine.isPlaying()) {
            ticking = true;
            Choreographer.getInstance().postFrameCallback(tick);
        }
    }

    // ---- touch ----

    private int hit(float x, float y) {
        int k = hitKey(x, y);
        if (k >= 0) return R_KEY + k;  // at most MAX_KEYS, so below R_CHAIN
        for (int i = 0; i < btnR.length; i++) if (btnR[i].contains(x, y)) return R_BTN + i;
        if (strip.contains(x, y)) {
            int i = Math.round((x - strip.left) / (barR[0].width() + gap) - 0.5f + scroll);
            return R_PAT + Math.max(0, Math.min(Engine.PATTERNS - 1, i));
        }
        if (chainR.contains(x, y)) return R_CHAIN;
        for (int i = 0; i < fxR.length; i++) if (fxR[i].contains(x, y)) return R_FX + i;
        for (int i = 0; i < trackR.length; i++) if (trackR[i].contains(x, y)) return R_TRACK + i;
        for (int i = 0; i < stepR.length; i++) if (stepR[i].contains(x, y)) return R_STEP + i;
        for (int i = 0; i < sliderR.length; i++) if (sliderR[i].contains(x, y)) return R_SLIDER + i;
        return -1;
    }

    private int hitKey(float x, float y) {
        for (int k = 0; k < keyCount; k++) if (keyBlack[k] && keyR[k].contains(x, y)) return k;
        for (int k = 0; k < keyCount; k++) if (!keyBlack[k] && keyR[k].contains(x, y)) return k;
        return -1;
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        int a = e.getActionMasked(), idx = e.getActionIndex();
        switch (a) {
            case MotionEvent.ACTION_DOWN:
                if (ptrs.size() > 0) releaseAll();  // a new gesture: nothing from an old one may linger
                // fall through
            case MotionEvent.ACTION_POINTER_DOWN: {
                int id = e.getPointerId(idx), r = hit(e.getX(idx), e.getY(idx));
                Ptr p = new Ptr(r < 0 ? -1 : r - r % 100);
                ptrs.put(id, p);
                if (haptics && r >= 0 && (r < R_SLIDER || r >= R_KEY)) performHapticFeedback(android.view.HapticFeedbackConstants.KEYBOARD_TAP);
                press(p, id, r, e.getX(idx));
                break;
            }
            case MotionEvent.ACTION_MOVE:
                for (int i = 0; i < e.getPointerCount(); i++) {
                    int id = e.getPointerId(i);
                    Ptr p = ptrs.get(id);
                    if (p == null) continue;  // started before a rotation; ignored until lifted
                    if (p.role == R_KEY) {
                        int k = hitKey(e.getX(i), e.getY(i));
                        if (k >= 0 && keyNote[k] != p.key) keyOn(p, id, keyNote[k]);  // glide
                    } else if (id == dragId) {
                        dragStrip(e.getX(i));
                    } else if (p.role == R_SLIDER) {
                        setSlider(p.step, e.getX(i));
                    }
                }
                break;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP: {
                int id = e.getPointerId(idx);
                Ptr p = ptrs.get(id);
                if (p != null) {
                    release(p, id);
                    ptrs.remove(id);
                }
                break;
            }
            case MotionEvent.ACTION_CANCEL:
                releaseAll();
                break;
        }
        refresh();
        return true;
    }

    private void press(Ptr p, int id, int r, float x) {
        final int sel = Engine.getTrack();
        if (r == R_CHAIN) {
            Engine.setChain(!Engine.getChain());
        } else if (r >= R_KEY) {
            p.track = sel;
            keyOn(p, id, keyNote[r - R_KEY]);
        } else if (r >= R_SLIDER) {
            p.step = r - R_SLIDER;
            sliderHeld[p.step]++;
            setSlider(p.step, x);
        } else if (r >= R_STEP) {
            p.step = r - R_STEP;
            p.track = sel;
            p.pattern = Engine.getPattern();
            heldPointer = id;
        } else if (r >= R_TRACK) {
            int t = r - R_TRACK;
            if (t == sel && t == BASS) Engine.setBari(!Engine.getBari());
            Engine.setTrack(t);  // a held step stays with its old track and is dropped
        } else if (r >= R_FX) {
            int i = r - R_FX;
            p.step = i;
            fxCount[i]++;
            Engine.setFx(i, true);
        } else if (r >= R_PAT) {
            p.pattern = r - R_PAT;  // chosen on release, so a swipe doesn't switch
            if (dragId < 0) {
                dragId = id;
                dragX = x;
                dragFrom = scroll;
                dragging = false;
            }
        } else if (r >= R_BTN) {
            switch (r - R_BTN) {
                case B_PLAY: host.setPlaying(!Engine.isPlaying()); recSnapped = false; break;
                case B_REC: rec = !rec; recSnapped = false; break;
                case B_UNDO: Engine.undo(); recSnapped = false; break;
                case B_CLEAR: Engine.clearTrack(sel); recSnapped = false; break;
                case B_MUTE: Engine.setMute(sel, !Engine.getMute(sel)); break;
                case B_COPY: copyArmed = !copyArmed; copyFrom = Engine.getPattern(); break;
            }
        }
    }

    private void dragStrip(float x) {
        float d = x - dragX;
        if (!dragging && Math.abs(d) > android.view.ViewConfiguration.get(getContext()).getScaledTouchSlop()) {
            dragging = true;
            dragX = x;  // no jump
            d = 0;
        }
        if (!dragging) return;
        scroll = Math.max(0, Math.min(MAX_SCROLL, dragFrom - d / (barR[0].width() + gap)));
        placePatterns();
    }

    private void releaseStrip(Ptr p, int id) {
        if (id == dragId) {
            dragId = -1;
            if (dragging) {  // a fifth of a letter is enough to flip
                dragging = false;
                float moved = scroll - dragFrom;
                page = Math.abs(moved) < 0.2f ? Math.round(dragFrom / BARS) : moved > 0 ? 1 : 0;
                return;
            }
        }
        if (copyArmed) {
            Engine.copyPattern(copyFrom, p.pattern);
            copyArmed = false;
        } else {
            Engine.setPattern(p.pattern);
        }
        recSnapped = false;
    }

    /** True while an edit that started on pattern p may still land: the same pattern, or a chain that moved on. */
    private static boolean editable(int p) { return p == Engine.getPattern() || Engine.getChain(); }

    /** A key goes down, or a finger glides onto a new key. Plays on the track the finger started on. */
    private void keyOn(Ptr p, int id, int key) {
        final int t = p.track;
        p.key = key;
        p.seq = ++seq;
        Ptr h = heldPointer >= 0 ? ptrs.get(heldPointer) : null;
        if (h != null && h.track == t && editable(h.pattern)) {
            if (!h.used) Engine.snapshot();  // hold step + key: one undo per hold
            h.used = true;
            recSnapped = false;
            Engine.setStepIn(h.pattern, t, h.step, key + 1);
            Engine.noteOn(t, key, false);
        } else if (rec && Engine.isPlaying()) {
            if (!recSnapped) Engine.snapshot();  // one undo per take
            recSnapped = true;
            Engine.noteOn(t, key, true);
        } else {
            Engine.noteOn(t, key, false);
        }
        sounding[t] = id;
    }

    /** A key finger lifts. With another finger still down on that track, its key sounds again. */
    private void keyOff(Ptr p, int id) {
        final int t = p.track;
        if (t < 0 || sounding[t] != id) return;
        int bestId = -1;
        Ptr best = null;
        for (int i = 0; i < ptrs.size(); i++) {
            Ptr q = ptrs.valueAt(i);
            if (ptrs.keyAt(i) != id && q.role == R_KEY && q.track == t && (best == null || q.seq > best.seq)) {
                best = q;
                bestId = ptrs.keyAt(i);
            }
        }
        if (best != null) {
            sounding[t] = bestId;
            if (melodic(t)) Engine.noteOn(t, best.key, false);  // melodic tracks fall back; drums just stop
        } else {
            sounding[t] = -1;
            Engine.noteOff(t);
        }
    }

    private void release(Ptr p, int id) {
        if (p.role == R_KEY) {
            keyOff(p, id);
        } else if (p.role == R_PAT) {
            releaseStrip(p, id);
        } else if (p.role == R_STEP) {
            if (id == heldPointer) heldPointer = -1;
            // a plain tap toggles; a hold that got a key already wrote it; a track or pattern change drops it
            if (!p.used && p.track == Engine.getTrack() && editable(p.pattern)) {
                Engine.toggleStepIn(p.pattern, p.track, p.step, Engine.lastKey(p.track));
                recSnapped = false;  // the next recorded note starts a new undo point
            }
        } else if (p.role == R_SLIDER) {
            sliderHeld[p.step] = Math.max(0, sliderHeld[p.step] - 1);
        } else if (p.role == R_FX) {
            if (--fxCount[p.step] <= 0) {
                fxCount[p.step] = 0;
                Engine.setFx(p.step, false);
            }
        }
    }

    /** Lets go of everything: rotation, cancel, focus loss, pause. Nothing may stay stuck. */
    void releaseAll() {
        ptrs.clear();
        heldPointer = -1;
        dragId = -1;
        dragging = false;  // slide() settles it on the half it was on
        Arrays.fill(sliderHeld, 0);
        for (int t = 0; t < Engine.TRACKS; t++) {
            if (sounding[t] >= 0) Engine.noteOff(t);
            sounding[t] = -1;
        }
        for (int i = 0; i < Engine.FX; i++) {
            fxCount[i] = 0;
            Engine.setFx(i, false);
        }
        Engine.allNotesOff();
        invalidate();
    }

    private void setSlider(int i, float x) {
        RectF r = sliderR[i];
        float v = Math.max(0f, Math.min(1f, (x - r.left) / r.width()));
        if (i == 0) Engine.setBpm(Engine.BPM_MIN + v * (Engine.BPM_MAX - Engine.BPM_MIN));
        else if (i == 1) Engine.setSwing(Engine.SWING_MIN + v * (Engine.SWING_MAX - Engine.SWING_MIN));
        else Engine.setParam(Engine.getTrack(), i - 2, v);
    }

    /** A saved song was opened: start fresh. */
    void songLoaded() {
        releaseAll();
        recSnapped = false;
        copyArmed = false;
        page = Engine.getPattern() / BARS;
        refresh();
    }

    String debugState() {
        return "view=" + getWidth() + "x" + getHeight() + " rot=" + rotation + " portrait=" + portrait
                + " insets=" + insL + "," + insT + "," + insR + "," + insB + " touches=" + ptrs.size()
                + " track=" + Engine.getTrack() + " rec=" + rec + " keyTop=" + (int) keyArea.top
                + " keyW=" + (keyCount > 0 ? (int) (keyR[0].width() / dp) : 0) + "dp"
                + " stepH=" + (int) (stepR[0].height() / dp) + "dp btnH=" + (int) (btnR[0].height() / dp) + "dp"
                + " btnW=" + (int) (btnR[0].width() / dp) + "dp sliders=" + sliderHeld[2] + sliderHeld[3] + sliderHeld[4]
                + " strip=" + page + "/" + scroll + " patW=" + (int) (patR[0].width() / dp) + "dp trackW=" + (int) (trackR[0].width() / dp) + "dp";
    }
}

/** The settings button in the top row. A real view, so TalkBack finds it and reads "Settings". */
final class GearButton extends View {
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final float dp;

    GearButton(Context c) {
        super(c);
        dp = getResources().getDisplayMetrics().density;
        setContentDescription("Settings");
        setClickable(true);
        setFocusable(true);
        setMinimumWidth(Math.round(48 * dp));
        setMinimumHeight(Math.round(48 * dp));
    }

    @Override protected void drawableStateChanged() {
        super.drawableStateChanged();
        invalidate();
    }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight(), round = Math.min(8 * dp, Math.min(w, h) * 0.2f);
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(isPressed() ? 0xFF3A3F4B : 0xFF272B35);
        c.drawRoundRect(0, 0, w, h, round, round, paint);
        float cx = w / 2, cy = h / 2, r = Math.min(Math.min(w, h) * 0.24f, 14 * dp);
        paint.setColor(0xFFE8E6E1);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(r * 0.42f);
        paint.setStrokeCap(Paint.Cap.BUTT);
        for (int i = 0; i < 8; i++) {  // teeth
            double a = i * Math.PI / 4;
            c.drawLine(cx + (float) Math.cos(a) * r * 0.6f, cy + (float) Math.sin(a) * r * 0.6f,
                    cx + (float) Math.cos(a) * r * 1.12f, cy + (float) Math.sin(a) * r * 1.12f, paint);
        }
        paint.setStyle(Paint.Style.FILL);
        c.drawCircle(cx, cy, r * 0.8f, paint);
        paint.setColor(isPressed() ? 0xFF3A3F4B : 0xFF272B35);
        c.drawCircle(cx, cy, r * 0.34f, paint);
    }
}

/** SONGS in the top row. Also the audio recording indicator: red outline while armed, red while recording. */
final class SongsButton extends View {
    static final int IDLE = 0, ARMED = 1, RECORDING = 2, SAVING = 3;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final float dp;
    private int mode;
    private String label = "SONGS";
    private float textSize;

    SongsButton(Context c) {
        super(c);
        dp = getResources().getDisplayMetrics().density;
        setClickable(true);
        setFocusable(true);
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTypeface(Typeface.DEFAULT_BOLD);
        show(IDLE, null);
    }

    void setTextSize(float px) {
        textSize = px;
        invalidate();
    }

    /** text: the time while recording, the percentage while saving. */
    void show(int m, String text) {
        mode = m;
        label = m == ARMED ? "ARMED" : m == RECORDING ? "\u25CF " + text : m == SAVING ? text : "SONGS";
        setContentDescription(m == ARMED ? "Songs. Audio recording armed, starts with PLAY"
                : m == RECORDING ? "Songs. Recording audio, " + text : m == SAVING ? "Songs. Saving recording" : "Songs");
        invalidate();
    }

    @Override protected void drawableStateChanged() {
        super.drawableStateChanged();
        invalidate();
    }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight(), round = Math.min(8 * dp, Math.min(w, h) * 0.2f);
        final int red = 0xFFE5484D, cell = isPressed() ? 0xFF3A3F4B : 0xFF272B35;
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(mode == RECORDING ? red : cell);
        c.drawRoundRect(0, 0, w, h, round, round, paint);
        if (mode == ARMED || mode == SAVING) {
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(2 * dp);
            paint.setColor(mode == ARMED ? red : 0xFF7A808C);
            c.drawRoundRect(dp, dp, w - dp, h - dp, round, round, paint);
            paint.setStyle(Paint.Style.FILL);
        }
        paint.setColor(mode == RECORDING ? 0xFF101216 : mode == ARMED ? 0xFFFF8A8E : 0xFFE8E6E1);
        paint.setTextSize(textSize > 0 ? textSize : 14 * dp);
        c.drawText(label, w / 2, h / 2 - (paint.ascent() + paint.descent()) / 2, paint);
    }
}
