// Desktop check for the engine: renders audio offline, fails on silence, NaN or heavy clipping,
// and checks the sequencer, live recording, held notes, undo and saved state.
// Usage: test_render [out.wav]
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "engine.h"

static const int kSr = 48000, kBlock = 192;
static int g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_fail++;
}

struct Stats { double rms; float peak; bool finite; double hot; };

static Stats render(sb::Engine& e, double seconds, std::vector<float>* keep = nullptr) {
    int frames = (int)(seconds * kSr);
    std::vector<float> buf(kBlock * 2);
    double sum = 0;
    float peak = 0;
    bool finite = true;
    long hot = 0, n = 0;
    for (int done = 0; done < frames; done += kBlock) {
        e.render(buf.data(), kBlock);
        for (float x : buf) {
            if (!std::isfinite(x)) finite = false;
            sum += (double)x * x;
            peak = std::fmax(peak, std::fabs(x));
            if (std::fabs(x) > 0.95f) hot++;
            n++;
        }
        if (keep) keep->insert(keep->end(), buf.begin(), buf.end());
    }
    return {std::sqrt(sum / n), peak, finite, (double)hot / n};
}

static void writeWav(const char* path, const std::vector<float>& x) {
    FILE* f = std::fopen(path, "wb");
    if (!f) return;
    uint32_t bytes = (uint32_t)x.size() * 2, v32;
    uint16_t v16;
    std::fwrite("RIFF", 1, 4, f); v32 = 36 + bytes; std::fwrite(&v32, 4, 1, f);
    std::fwrite("WAVEfmt ", 1, 8, f); v32 = 16; std::fwrite(&v32, 4, 1, f);
    v16 = 1; std::fwrite(&v16, 2, 1, f); v16 = 2; std::fwrite(&v16, 2, 1, f);
    v32 = kSr; std::fwrite(&v32, 4, 1, f); v32 = kSr * 4; std::fwrite(&v32, 4, 1, f);
    v16 = 4; std::fwrite(&v16, 2, 1, f); v16 = 16; std::fwrite(&v16, 2, 1, f);
    std::fwrite("data", 1, 4, f); std::fwrite(&bytes, 4, 1, f);
    for (float s : x) { int16_t i = (int16_t)std::lrint(std::fmax(-1.f, std::fmin(1.f, s)) * 32767.f); std::fwrite(&i, 2, 1, f); }
    std::fclose(f);
}


// One frame at a time, so trigger times are exact.
static void frames(sb::Engine& e, int n) {
    float buf[2];
    for (int i = 0; i < n; i++) e.render(buf, 1);
}

static std::unique_ptr<sb::Engine> blank(float bpm) {
    auto e = std::make_unique<sb::Engine>();
    e->prepare(kSr, true);
    for (int p = 0; p < sb::kPatterns; p++) {
        e->setPattern(p);
        for (int t = 0; t < sb::kTracks; t++) for (int s = 0; s < sb::kSteps; s++) e->setStep(t, s, 0);
    }
    e->setPattern(0);
    e->setBpm(bpm);
    return e;
}

// Sample times of the next n triggers on track t.
static std::vector<long> onsets(sb::Engine& e, int t, int n, int limit) {
    std::vector<long> at;
    int seen = e.triggers(t);
    for (int i = 0; i < limit && (int)at.size() < n; i++) {
        frames(e, 1);
        if (e.triggers(t) != seen) { seen = e.triggers(t); at.push_back((long)e.lastTrigger(t)); }
    }
    return at;
}

static void sequencerChecks() {
    char msg[200];
    // 120 bpm at 48 kHz: a step is 6000 samples
    for (float sw : {50.f, 200.f / 3.f, 75.f}) {
        auto e = blank(120.f);
        for (int s = 0; s < sb::kSteps; s++) e->setStep(sb::kKick, s, 13);
        e->setSwing(sw);
        e->playing.store(true);
        auto at = onsets(*e, sb::kKick, 9, kSr * 4);
        long d = std::lround((sw - 50.f) / 50.f * 6000.f);
        bool ok = at.size() == 9;
        for (size_t i = 1; ok && i < at.size(); i++) {
            long want = (i % 2 == 1) ? 6000 + d : 6000 - d;  // step 0 -> 1 is long, 1 -> 2 short
            if (std::labs(at[i] - at[i - 1] - want) > 1) ok = false;
        }
        std::snprintf(msg, sizeof msg, "swing %.1f%%: odd steps %ld samples late (got %ld, %ld)", sw, d,
                      at.size() > 2 ? at[1] - at[0] : -1, at.size() > 2 ? at[2] - at[1] : -1);
        check(ok, msg);
    }

    {   // pattern switch: takes effect at the next step, position keeps going
        auto e = blank(120.f);
        for (int s = 0; s < sb::kSteps; s++) e->setStep(sb::kKick, s, 13);
        e->setPattern(1);
        for (int s = 0; s < sb::kSteps; s++) e->setStep(sb::kSnare, s, 13);
        e->setPattern(0);
        e->playing.store(true);
        frames(*e, 6000 * 5 + 3000);  // middle of step 5
        int step = e->curStep.load(), k = e->triggers(sb::kKick), sn = e->triggers(sb::kSnare);
        e->setPattern(1);
        frames(*e, 3001);  // step 6 sounds from B
        bool ok = e->curStep.load() == step + 1 && e->triggers(sb::kSnare) == sn + 1 && e->triggers(sb::kKick) == k;
        frames(*e, 6000 * 4);
        ok = ok && e->triggers(sb::kKick) == k && e->triggers(sb::kSnare) == sn + 5 && step == 5;
        check(ok, "pattern switch: next step plays the new pattern, playhead continues");
    }

    {   // a long chord from A is let go when B (no chord) takes over
        Stats late[2];
        for (int sw = 0; sw < 2; sw++) {
            auto e = blank(120.f);
            e->setStep(sb::kChord, 0, 10);  // held for the whole bar
            for (int t = 0; t < sb::kTracks; t++) e->mute[t].store(t != sb::kChord);
            e->playing.store(true);
            render(*e, 0.5);
            if (sw) e->setPattern(1);
            render(*e, 1.0);
            late[sw] = render(*e, 0.2);
        }
        std::snprintf(msg, sizeof msg, "chord from the old pattern is released at a switch (%.4f vs %.4f held)", late[1].rms, late[0].rms);
        check(late[0].rms > 0.02 && late[1].rms < late[0].rms * 0.4, msg);
    }

    {   // live REC rounds to the nearest step; a forward round doesn't sound twice
        auto e = blank(120.f);
        e->playing.store(true);
        frames(*e, 6000 * 4 + 1800);  // 30% into step 4
        e->noteOn(sb::kBass, 5, true);
        frames(*e, 1);
        e->noteOff(sb::kBass);
        bool back = e->getStep(sb::kBass, 4) == 6 && e->getStep(sb::kBass, 5) == 0;
        frames(*e, 6000 * 2 + 2400);  // now 70% into step 6
        int n = e->triggers(sb::kBass);
        e->noteOn(sb::kBass, 7, true);
        frames(*e, 1);
        e->noteOff(sb::kBass);
        bool fwd = e->getStep(sb::kBass, 7) == 8 && e->getStep(sb::kBass, 6) == 0;
        frames(*e, 6000);  // step 7 has sounded
        bool once = e->triggers(sb::kBass) == n + 1;
        frames(*e, 6000 * 16);  // next bar: both steps play from the pattern
        bool loop = e->triggers(sb::kBass) == n + 3;
        std::snprintf(msg, sizeof msg, "live REC: back %d, forward %d, sounds once %d, loops %d", back, fwd, once, loop);
        check(back && fwd && once && loop, msg);
    }

    {   // same with swing: the late odd step counts from when it sounds
        auto e = blank(120.f);
        e->setSwing(75.f);  // odd steps 3000 late
        e->playing.store(true);
        frames(*e, 6000 * 1 + 1000);  // step 1 grid start + 1000: step 0 sounded 7000 ago, step 1 due in 2000
        e->noteOn(sb::kLead, 3, true);
        frames(*e, 1);
        e->noteOff(sb::kLead);
        int n = e->triggers(sb::kLead);
        frames(*e, 2500);
        check(e->getStep(sb::kLead, 1) == 4 && e->getStep(sb::kLead, 0) == 0 && e->triggers(sb::kLead) == n,
              "live REC with swing: rounds to the late odd step, no double");
    }

    {   // held notes: released by note off, by all-notes-off, and not replayed after a stop
        auto e = blank(120.f);
        bool ok = true;
        for (int t = 0; t < sb::kTracks; t++) {
            e->noteOn(t, 12);
            render(*e, 0.1);
            if (e->heldVoices() != 1) ok = false;
            e->allNotesOff();
            render(*e, 4.0);
            Stats end = render(*e, 0.2);
            if (e->heldVoices() != 0 || end.rms > 0.002) {
                ok = false;
                std::printf("      track %d held %d end %.5f\n", t, e->heldVoices(), end.rms);
            }
        }
        check(ok, "all-notes-off releases a held note on every track");

        e->noteOn(sb::kLead, 0);
        e->noteOn(sb::kBass, 0);
        e->noteOn(sb::kLead, 5);  // second finger, same track
        render(*e, 0.1);
        e->noteOff(sb::kLead);
        render(*e, 0.1);
        ok = e->heldVoices() == 1;  // bass still held
        e->noteOff(sb::kBass);
        render(*e, 0.1);
        check(ok && e->heldVoices() == 0, "note off releases only its own track");

        // stream closed (app in the background): events pile up, then a fresh start
        for (int i = 0; i < 300; i++) e->noteOn(sb::kLead, i % 25);
        e->prepare(kSr, true);
        Stats s = render(*e, 0.5);
        check(e->heldVoices() == 0 && s.rms < 0.001, "events queued while stopped are dropped on start");

        // a finger note held over a sequencer retrigger is still released by its note off
        auto f = blank(120.f);
        f->setStep(sb::kLead, 1, 13);
        f->playing.store(true);
        f->noteOn(sb::kLead, 12);
        render(*f, 0.4);
        f->noteOff(sb::kLead);
        render(*f, 0.1);
        check(f->heldVoices() == 0, "held note stolen by the sequencer leaves nothing stuck");
    }

    {   // reopening the stream keeps the play position
        auto e = blank(120.f);
        e->playing.store(true);
        frames(*e, 6000 * 6 + 100);
        int before = e->curStep.load();
        e->prepare(kSr, false);
        frames(*e, 6000);
        int same = e->curStep.load();
        e->prepare(44100.f, false);  // new device at another rate
        frames(*e, 5600);
        int other = e->curStep.load();
        std::snprintf(msg, sizeof msg, "stream reopen keeps position: %d -> %d -> %d", before, same, other);
        check(before == 6 && same == 7 && other == 8, msg);
    }

    {   // undo of step edits, clear and copy
        auto e = blank(120.f);
        e->toggleStep(sb::kKick, 3, 12);
        e->toggleStep(sb::kKick, 5, 12);
        e->clearTrack(sb::kKick);
        bool ok = e->getStep(sb::kKick, 3) == 0;
        e->copyPattern(2);  // empty over C
        e->undo();          // copy
        e->undo();          // clear
        ok = ok && e->getStep(sb::kKick, 3) == 13 && e->getStep(sb::kKick, 5) == 13;
        e->undo();
        ok = ok && e->getStep(sb::kKick, 5) == 0 && e->getStep(sb::kKick, 3) == 13;
        e->copyPattern(1);
        e->setPattern(1);
        ok = ok && e->getStep(sb::kKick, 3) == 13;
        e->undo();
        ok = ok && e->getStep(sb::kKick, 3) == 0 && e->canUndo();
        e->undo();
        e->setPattern(0);
        ok = ok && e->getStep(sb::kKick, 3) == 0 && !e->canUndo() && !e->undo();
        check(ok, "undo: toggles, clear, copy, in order");
    }

    {   // starter pattern into the current pattern, undoable; reset sounds
        auto e = blank(120.f);
        e->setPattern(2);
        e->setStep(sb::kLead, 1, 5);
        e->setParam(sb::kKick, sb::kDecay, 0.9f);
        e->loadStarter();
        sb::Engine ref;
        bool ok = e->getStep(sb::kLead, 1) == 0 && e->getStep(sb::kKick, 0) == ref.getStep(sb::kKick, 0) &&
                  e->patternEmpty(0) && e->patternEmpty(1);
        e->undo();
        ok = ok && e->getStep(sb::kLead, 1) == 5 && e->getStep(sb::kKick, 0) == 0;
        e->resetSounds();
        ok = ok && e->params[sb::kKick][sb::kDecay].load() == ref.params[sb::kKick][sb::kDecay].load();
        check(ok, "starter pattern loads into the current pattern and undoes; reset sounds");
    }

    {   // clamping of what the UI and old saves can send
        auto e = blank(120.f);
        e->setParam(0, 0, NAN);
        e->setBpm(NAN);
        e->setSwing(99.f);
        e->setStep(0, 0, 99);
        e->setPattern(7);
        bool ok = std::isfinite(e->params[0][0].load()) && e->bpm.load() == 112.f && e->swing.load() == 75.f &&
                  e->getStep(0, 0) == 0 && e->pattern.load() == 0;
        e->playing.store(true);
        Stats s = render(*e, 1.0);
        check(ok && s.finite, "NaN and out of range values are clamped");
    }
}

static void stateChecks() {
    // round trip
    auto a = blank(97.f);
    a->setSwing(62.5f);
    a->setPattern(2);
    a->setStep(sb::kArp, 9, 25);
    a->setStep(sb::kKick, 0, 1);
    a->setPattern(3);
    a->mute[5].store(true);
    a->selTrack.store(6);
    a->lastKey[6].store(19);
    a->setParam(3, 1, 0.123f);
    std::string text = a->saveState();
    auto b = std::make_unique<sb::Engine>();
    bool ok = b->loadState(text) && b->saveState() == text && b->pattern.load() == 3 && b->selTrack.load() == 6 &&
              b->lastKey[6].load() == 19 && b->mute[5].load() && b->bpm.load() == 97.f;
    b->setPattern(2);
    ok = ok && b->getStep(sb::kArp, 9) == 25 && b->getStep(sb::kKick, 0) == 1;
    check(ok, "save and load round trip");

    // a 0.1 save (one comma list, Java float format) lands in pattern A
    std::string v1 = "128.0";
    for (int t = 0; t < sb::kTracks; t++) {
        v1 += t == 2 ? ",1" : ",0";
        v1 += t == 1 ? ",NaN,0.25,1.0E-4" : ",0.5,0.25,0.75";
        for (int s = 0; s < sb::kSteps; s++) v1 += s == t ? ",7" : ",0";
    }
    auto c = std::make_unique<sb::Engine>();
    ok = c->loadState(v1) && c->bpm.load() == 128.f && c->mute[2].load() && !c->mute[1].load() &&
         c->getStep(3, 3) == 7 && c->getStep(3, 4) == 0 && c->pattern.load() == 0 && c->patternEmpty(1) &&
         std::fabs(c->params[1][0].load() - 0.5f) < 1e-6f /* NaN -> default */ && std::fabs(c->params[1][2].load() - 1e-4f) < 1e-6f;
    check(ok, "0.1 save migrates into pattern A");

    // damaged saves: wrong field count or garbage leave the defaults; bad values are clamped
    auto d = std::make_unique<sb::Engine>();
    std::string before = d->saveState();
    ok = !d->loadState("1,2,3") && !d->loadState("") && !d->loadState("hello") && d->saveState() == before;
    std::string bad = v1;
    bad.replace(0, 5, "9999");
    ok = ok && d->loadState(bad) && d->bpm.load() == sb::kBpmMax;
    ok = ok && d->loadState("stepbox 2\nbpm nan\nswing 10\npattern 9\ntrack -1\ntone 5 -1 x\nA zz!@\n") &&
         d->bpm.load() == 112.f && d->swing.load() == 50.f && d->pattern.load() == 0 && d->selTrack.load() == sb::kBass &&
         d->params[0][0].load() == 1.f && d->params[1][0].load() == 0.f && d->getStep(0, 0) == 0;
    check(ok, "damaged saves are rejected or clamped, never NaN");
}

int main(int argc, char** argv) {
    static const char* names[sb::kTracks] = {"kick", "snare", "hat", "perc", "bass", "lead", "arp", "chord"};
    const double bar = 60.0 / 112.0 * 4.0;
    char msg[160];

    // each track alone, from the sequencer
    for (int t = 0; t < sb::kTracks; t++) {
        auto e = std::make_unique<sb::Engine>();
        e->prepare(kSr, true);
        for (int o = 0; o < sb::kTracks; o++) e->mute[o].store(o != t);
        e->playing.store(true);
        Stats s = render(*e, bar * 2);
        std::snprintf(msg, sizeof msg, "solo %-5s rms %.4f peak %.3f", names[t], s.rms, s.peak);
        check(s.finite && s.rms > 0.003 && s.peak < 1.0f, msg);
    }

    // each track alone, played by hand at the lowest, middle and highest key
    for (int t = 0; t < sb::kTracks; t++) {
        auto e = std::make_unique<sb::Engine>();
        e->prepare(kSr, true);
        bool ok = true;
        for (int key : {0, 12, 24}) {
            e->noteOn(t, key);
            Stats on = render(*e, 0.3);
            e->noteOff(t);
            Stats tail = render(*e, 4.0);
            Stats end = render(*e, 0.2);
            if (!on.finite || !tail.finite || on.rms < 0.002 || end.rms > 0.003) {
                ok = false;
                std::printf("      %s key %d: on %.4f end %.5f\n", names[t], key, on.rms, end.rms);
            }
        }
        std::snprintf(msg, sizeof msg, "live %-5s sounds and dies away", names[t]);
        check(ok, msg);
    }

    // full mix with the three effects, tempo changes and extreme settings
    auto e = std::make_unique<sb::Engine>();
    e->prepare(kSr, true);
    e->playing.store(true);
    std::vector<float> wav;
    Stats mix = render(*e, bar * 2, &wav);
    std::snprintf(msg, sizeof msg, "mix rms %.4f peak %.3f hot %.4f", mix.rms, mix.peak, mix.hot);
    check(mix.finite && mix.rms > 0.05 && mix.rms < 0.5 && mix.peak < 1.0f && mix.hot < 0.01, msg);
    check(e->curStep.load() >= 0, "step counter runs");

    for (int f = 0; f < sb::kFx; f++) {
        e->fx[f].store(true);
        Stats s = render(*e, bar * 0.5, &wav);
        e->fx[f].store(false);
        Stats r = render(*e, bar * 0.5, &wav);
        std::snprintf(msg, sizeof msg, "fx %d rms %.4f, after %.4f", f, s.rms, r.rms);
        check(s.finite && r.finite && s.rms > 0.01 && r.rms > 0.05 && s.peak < 1.0f, msg);
    }

    bool ok = true;
    for (float lim : {0.f, 1.f}) {
        for (int t = 0; t < sb::kTracks; t++)
            for (int p = 0; p < sb::kParams; p++) e->params[t][p].store(lim);
        for (float b : {60.f, 200.f}) {
            e->bpm.store(b);
            Stats s = render(*e, 3.0);
            if (!s.finite || s.peak >= 1.0f) ok = false;
        }
    }
    check(ok, "all sliders at both ends, 60 and 200 bpm: finite, under full scale");

    e->playing.store(false);
    render(*e, 0.1);
    check(e->curStep.load() == -1, "stop resets the step counter");

    sequencerChecks();
    stateChecks();

    if (argc > 1) { writeWav(argv[1], wav); std::printf("wrote %s\n", argv[1]); }
    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
