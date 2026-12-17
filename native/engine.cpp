#include "engine.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace sb {
namespace {

const float kPi = 3.14159265358979f, kTwoPi = 6.28318530718f;

// tone, decay, level
const float kDefaults[kTracks][kParams] = {
    {0.50f, 0.40f, 0.90f}, {0.50f, 0.40f, 0.70f}, {0.50f, 0.20f, 0.45f}, {0.40f, 0.35f, 0.55f},
    {0.45f, 0.30f, 0.80f}, {0.55f, 0.40f, 0.50f}, {0.40f, 0.40f, 0.45f}, {0.50f, 0.50f, 0.50f},
    {0.50f, 0.35f, 0.65f}, {0.50f, 0.45f, 0.45f}, {0.50f, 0.40f, 0.45f}, {0.50f, 0.45f, 0.50f},
};
const float kSend[kTracks] = {0, 0.04f, 0.03f, 0.12f, 0, 0.30f, 0.35f, 0.22f,
                              0.10f, 0.05f, 0.03f, 0.12f};
const float kHatRatio[6] = {205.3f, 304.4f, 369.6f, 522.7f, 540.f, 800.f};

inline float midiHz(float n) { return 440.f * std::pow(2.f, (n - 69.f) / 12.f); }

inline float blep(float t, float dt) {
    if (t < dt) { t /= dt; return t + t - t * t - 1.f; }
    if (t > 1.f - dt) { t = (t - 1.f) / dt; return t * t + t + t + 1.f; }
    return 0.f;
}
inline float saw(float& ph, float dt) {
    ph += dt;
    if (ph >= 1.f) ph -= 1.f;
    return 2.f * ph - 1.f - blep(ph, dt);
}
inline void wrap(float& ph) { ph -= (float)(int)ph; }

// Triad on the white-key scale (C major / A minor); black keys get major.
inline void triad(int key, int& third, int& fifth) {
    int s = ((key % 12) + 12) % 12;
    third = (s == 2 || s == 4 || s == 9 || s == 11) ? 3 : 4;
    fifth = (s == 11) ? 6 : 7;
}

}  // namespace

void Svf::set(float fc, float sr, float damping) {
    fc = std::min(std::max(fc, 20.f), sr * 0.45f);
    g = std::tan(kPi * fc / sr);
    k = damping;
    a1 = 1.f / (1.f + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
}

void Svf::tick(float x) {
    float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
    ic1 = 2.f * v1 - ic1;
    ic2 = 2.f * v2 - ic2;
    lp = v2;
    bp = v1;
    hp = x - k * v1 - v2;
}

Engine::Engine() {
    resetDefaults();
    for (int t = 0; t < kTracks; t++) skip_[t] = -1;
}

void Engine::resetDefaults() {
    for (int p = 0; p < kPatterns; p++)
        for (int t = 0; t < kTracks; t++)
            for (int s = 0; s < kSteps; s++) steps[p][t][s].store(0);
    for (int t = 0; t < kTracks; t++) {
        for (int p = 0; p < kParams; p++) params[t][p].store(kDefaults[t][p]);
        mute[t].store(false);
        lastKey[t].store(12);
    }
    for (int i = 0; i < kFx; i++) fx[i].store(false);
    bpm.store(112.f);
    swing.store(50.f);
    pattern.store(0);
    chain.store(false);
    bari.store(false);
    selTrack.store(kBass);

    writeStarter(0);
}

// The starter beat, into pattern p (other steps of p are cleared).
void Engine::writeStarter(int p) {
    for (int t = 0; t < kTracks; t++)
        for (int s = 0; s < kSteps; s++) steps[p][t][s].store(0);
    auto put = [&](int t, std::initializer_list<int> pairs) {
        for (auto it = pairs.begin(); it != pairs.end(); it += 2) steps[p][t][*it].store((uint8_t)(*(it + 1) + 1));
    };
    put(kKick, {0, 12, 4, 12, 8, 12, 10, 12, 12, 12});
    put(kSnare, {4, 12, 12, 12});
    put(kHat, {2, 12, 6, 12, 10, 12, 14, 12, 15, 17});
    put(kPerc, {3, 12, 7, 19, 11, 12});
    put(kBass, {0, 9, 3, 9, 6, 9, 8, 5, 11, 5, 14, 7});
    put(kLead, {0, 16, 2, 12, 4, 9, 7, 12, 8, 14, 10, 12, 12, 11, 14, 7});
    put(kArp, {0, 9, 2, 9, 4, 9, 6, 9, 8, 5, 10, 5, 12, 7, 14, 7});
    put(kChord, {0, 9, 8, 5, 12, 7});
}

void Engine::loadStarter(int p) {
    if (p < 0 || p >= kPatterns) return;
    snapshot();
    writeStarter(p);
}

void Engine::resetSounds() {
    for (int t = 0; t < kTracks; t++)
        for (int p = 0; p < kParams; p++) params[t][p].store(kDefaults[t][p]);
}

void Engine::prepare(float sr, bool fresh) {
    if (fresh || sr != sr_ || n_ <= 0) {
        if (sr_ > 0 && sr != sr_) {  // keep the play position in time
            stepPhase_ *= sr / sr_;
            sinceFire_ *= sr / sr_;
        }
        sr_ = sr;
        n_ = (int)(sr * 2.f);
        dL_.assign(n_, 0.f);
        dR_.assign(n_, 0.f);
        recL_.assign(n_, 0.f);
        recR_.assign(n_, 0.f);
        dw_ = rw_ = 0;
        dampL_ = dampR_ = 0;
        repOn_ = false;
        fxCut_ = 20000.f;
        fxL_ = Svf();
        fxR_ = Svf();
        fxL_.set(18000.f, sr, 0.6f);
        fxR_.set(18000.f, sr, 0.6f);
        crushN_ = 0;
        for (auto& v : v_) v = Voice();
        arpPending_ = 0;
    }
    if (fresh) {
        evR_ = evW_.load(std::memory_order_acquire);
        evRead_.store(evR_, std::memory_order_release);
        offPending_.store(0);
        for (int t = 0; t < kTracks; t++) skip_[t] = -1;
        for (auto& v : v_) v = Voice();  // nothing carries over from before the stop
    }
}

bool Engine::push(uint32_t e) {
    uint32_t w = evW_.load(std::memory_order_relaxed);
    if (w - evRead_.load(std::memory_order_acquire) >= kEv) return false;  // full
    ev_[w % kEv] = e;
    evW_.store(w + 1, std::memory_order_release);
    return true;
}

void Engine::noteOn(int track, int key, bool record) {
    if (track < 0 || track >= kTracks || key < 0 || key >= kKeys) return;
    lastKey[track].store(key);
    push((record ? 2u : 1u) << 24 | (uint32_t)track << 8 | (uint32_t)key);
}

void Engine::noteOff(int track) {
    if (track < 0 || track >= kTracks) return;
    // a release must never get lost, or the note sticks
    if (!push((uint32_t)track << 8)) offPending_.fetch_or(1u << track, std::memory_order_release);
}

void Engine::allNotesOff() {
    if (!push(3u << 24)) offPending_.fetch_or((1u << kTracks) - 1u, std::memory_order_release);
}

// ---- edits, UI thread ----

static float clampf(float v, float lo, float hi, float def) {
    if (!std::isfinite(v)) return def;
    return std::min(std::max(v, lo), hi);
}

void Engine::setBpm(float v) { bpm.store(clampf(v, kBpmMin, kBpmMax, 112.f)); }
void Engine::setSwing(float v) { swing.store(clampf(v, kSwingMin, kSwingMax, 50.f)); }

void Engine::setParam(int t, int p, float v) {
    if (t >= 0 && t < kTracks && p >= 0 && p < kParams) params[t][p].store(clampf(v, 0.f, 1.f, kDefaults[t][p]));
}

float Engine::defaultParam(int t, int p) { return kDefaults[t][p]; }

void Engine::setStep(int t, int s, int v) { setStepIn(pattern.load(), t, s, v); }

void Engine::setStepIn(int p, int t, int s, int v) {
    if (p >= 0 && p < kPatterns && t >= 0 && t < kTracks && s >= 0 && s < kSteps && v >= 0 && v <= kKeys)
        steps[p][t][s].store((uint8_t)v);
}

int Engine::getStep(int t, int s) const {
    return t >= 0 && t < kTracks && s >= 0 && s < kSteps ? steps[pattern.load()][t][s].load() : 0;
}

void Engine::toggleStep(int t, int s, int key) { toggleStepIn(pattern.load(), t, s, key); }

void Engine::toggleStepIn(int p, int t, int s, int key) {
    if (p < 0 || p >= kPatterns || t < 0 || t >= kTracks || s < 0 || s >= kSteps || key < 0 || key >= kKeys) return;
    snapshot();
    setStepIn(p, t, s, steps[p][t][s].load() ? 0 : key + 1);
}

void Engine::clearTrack(int t) {
    if (t < 0 || t >= kTracks) return;
    const int p = pattern.load();  // read once: a chain can move on at any time
    bool any = false;
    for (int s = 0; s < kSteps; s++) any |= steps[p][t][s].load() != 0;
    if (!any) return;
    snapshot();
    for (int s = 0; s < kSteps; s++) setStepIn(p, t, s, 0);
}

void Engine::copyPattern(int from, int to) {
    if (from < 0 || from >= kPatterns || to < 0 || to >= kPatterns || to == from) return;
    snapshot();
    for (int t = 0; t < kTracks; t++)
        for (int s = 0; s < kSteps; s++) steps[to][t][s].store(steps[from][t][s].load());
}

void Engine::setPattern(int p) {
    if (p >= 0 && p < kPatterns) pattern.store(p);
}

bool Engine::patternEmpty(int p) const {
    if (p < 0 || p >= kPatterns) return true;
    for (int t = 0; t < kTracks; t++)
        for (int s = 0; s < kSteps; s++)
            if (steps[p][t][s].load()) return false;
    return true;
}

int Engine::chainNext(int p) const {
    int last = kPatterns - 1;
    while (last > 0 && patternEmpty(last)) last--;
    return p >= last ? 0 : p + 1;
}

void Engine::snapshot() {
    Snap n;
    int i = 0;
    for (int p = 0; p < kPatterns; p++)
        for (int t = 0; t < kTracks; t++)
            for (int s = 0; s < kSteps; s++) n[i++] = steps[p][t][s].load();
    if (!undo_.empty() && undo_.back() == n) return;
    if (undo_.size() >= 32) undo_.erase(undo_.begin());
    undo_.push_back(n);
}

bool Engine::undo() {
    if (undo_.empty()) return false;
    const Snap& n = undo_.back();
    int i = 0;
    for (int p = 0; p < kPatterns; p++)
        for (int t = 0; t < kTracks; t++)
            for (int s = 0; s < kSteps; s++) steps[p][t][s].store(n[i++]);
    undo_.pop_back();
    return true;
}

int Engine::heldVoices() const { return held_.load(std::memory_order_relaxed); }

float Engine::noise() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return (float)(int32_t)rng_ * (1.f / 2147483648.f);
}

void Engine::trigger(int t, int key, int gate) {
    Voice& v = v_[t];
    float tone = params[t][kTone].load(), dec = params[t][kDecay].load();
    float pm = std::pow(2.f, (key - 12) / 12.f);
    auto coef = [&](float tau) { return std::exp(-1.f / (tau * sr_)); };
    trigN_[t]++;
    trigAt_[t] = clock_;
    v.active = true;
    v.gate = true;
    v.gateLeft = gate;
    v.age = 0;
    switch (t) {
    case kKick:
        v.freq = 50.f * pm;
        v.pamt = 60.f + tone * 420.f;
        v.ph[0] = 0;
        v.aenv = v.penv = 1;
        v.acoef = coef(0.06f + dec * 0.5f);
        v.pcoef = coef(0.03f);
        break;
    case kSnare:
        v.freq = 185.f * pm;
        v.ph[0] = 0;
        v.aenv = v.penv = v.nenv = 1;
        v.acoef = coef(0.07f);
        v.pcoef = coef(0.02f);
        v.ncoef = coef(0.04f + dec * 0.3f);
        v.svf.set(900.f + tone * 4500.f, sr_, 1.2f);
        break;
    case kHat:
        v.freq = pm;
        v.aenv = 1;
        v.acoef = coef(0.015f + dec * dec * 0.6f);
        v.svf.set(5500.f + tone * 5000.f, sr_, 0.9f);
        v_[kOpen].acoef = std::min(v_[kOpen].acoef, coef(0.004f));  // a closed hat cuts the open one
        break;
    case kOpen:
        v.freq = pm;
        v.aenv = 1;
        v.acoef = coef(0.06f + dec * 0.6f);
        v.svf.set(5000.f + tone * 5000.f, sr_, 0.9f);
        break;
    case kClap:
        v.ph[0] = 0;  // bursts so far
        v.nenv = 1;
        v.ncoef = coef(0.005f);
        v.rcoef = coef(0.03f + dec * 0.3f);  // the last burst's tail
        v.svf.set((700.f + tone * 1400.f) * std::sqrt(pm), sr_, 0.7f);
        break;
    case kRide:
        v.freq = pm;
        v.ph[4] = v.ph[5] = 0;
        v.aenv = v.penv = v.nenv = 1;
        v.acoef = coef(0.2f + dec * 0.9f);
        v.pcoef = coef(0.10f + dec * 0.35f);  // the bell
        v.ncoef = coef(0.006f);               // the stick
        v.svf.set(4500.f + tone * 4000.f, sr_, 1.1f);
        break;
    case kCrash:
        v.freq = pm;
        v.aenv = v.nenv = 1;
        v.acoef = coef(0.25f + dec * 1.1f);
        v.ncoef = coef(0.07f);
        v.svf.set(2200.f + tone * 4500.f, sr_, 1.1f);
        break;
    case kPerc:
        v.freq = 262.f * pm;
        v.ph[0] = v.ph[1] = 0;
        v.aenv = v.penv = 1;
        v.pamt = tone * 5.f;
        v.acoef = coef(0.03f + dec * 0.5f);
        v.pcoef = coef(0.035f);
        break;
    case kBass:
        v.freq = midiHz(36.f + key);
        v.fenv = 1;
        v.fcoef = coef(0.11f);
        v.att = 1.f - coef(0.002f);
        v.rcoef = coef(0.015f + dec * 0.5f);
        v.bari = bari.load();
        if (v.bari) {
            v.nenv = 1;
            v.ncoef = coef(0.05f);  // breath at the start of the note
            v.fcoef = coef(0.18f);
            v.att = 1.f - coef(0.012f);
            v.rcoef = coef(0.03f + dec * 0.35f);
        }
        break;
    case kLead:
        v.freq = midiHz(60.f + key);
        v.fenv = 1;
        v.fcoef = coef(0.2f);
        v.att = 1.f - coef(0.004f);
        v.rcoef = coef(0.03f + dec * 0.7f);
        break;
    case kArp:
        v.freq = midiHz(60.f + key);
        v.ph[0] = v.ph[1] = 0;
        v.aenv = v.penv = 1;
        v.pamt = 0.5f + tone * 5.f;
        v.acoef = coef(0.06f + dec * 0.5f);
        v.pcoef = coef(0.07f);
        break;
    case kChord: {
        int third, fifth;
        triad(key, third, fifth);
        v.f3[0] = midiHz(48.f + key);
        v.f3[1] = midiHz(48.f + key + third);
        v.f3[2] = midiHz(48.f + key + fifth);
        v.fenv = 1;
        v.fcoef = coef(0.4f);
        v.att = 1.f - coef(0.012f);
        v.rcoef = coef(0.06f + dec * 1.2f);
        break;
    }
    }
}

void Engine::arpNote() {
    int third, fifth;
    triad(arpRoot_, third, fifth);
    const int tones[4] = {0, third, fifth, 12};
    trigger(kArp, arpRoot_ + tones[arpIdx_++ & 3], 0);
}

// Odd steps sound late by (swing - 50) / 50 of a step.
float Engine::swingDelay(int s, float sps) const {
    if (!(s & 1)) return 0.f;
    return (std::min(std::max(swing.load(std::memory_order_relaxed), kSwingMin), kSwingMax) - 50.f) / 50.f * sps;
}

// len: samples until the next step sounds, which swing makes uneven.
void Engine::seqTrigger(int t, int key, int len, int s, float sps) {
    switch (t) {
    case kBass: trigger(t, key, std::max(1, (int)(len * (bari.load() ? 0.8f : 0.55f)))); break;
    case kLead: trigger(t, key, std::max(1, (int)(len * 0.8f))); break;
    case kChord: {
        int n = 1, p = pattern.load(std::memory_order_relaxed);  // hold until the next chord on this track
        while (n < kSteps && steps[p][t][(s + n) % kSteps].load(std::memory_order_relaxed) == 0) n++;
        float until = n * sps + swingDelay((s + n) % kSteps, sps) - swingDelay(s, sps);
        trigger(t, key, std::max(1, (int)(until * 0.92f)));
        break;
    }
    case kArp:
        if (key != arpRoot_) arpIdx_ = 0;
        arpRoot_ = key;
        arpNote();
        arpPending_ = std::max(1, (int)(len * 0.5f));
        break;
    default: trigger(t, key, 0); break;
    }
}

void Engine::fire(int s, float sps) {
    lastFired_ = s;
    sinceFire_ = 0;
    curStep.store(s, std::memory_order_relaxed);
    const int p = pattern.load(std::memory_order_relaxed);
    if (p != lastPat_) {  // notes held over from the old pattern stop at the switch
        for (auto& v : v_)
            if (v.gateLeft > 1) v.gateLeft = 1;
        arpPending_ = 0;
        lastPat_ = p;
    }
    const int len = (int)(sps + swingDelay((s + 1) % kSteps, sps) - swingDelay(s, sps));
    for (int t = 0; t < kTracks; t++) {
        const bool played = skip_[t] == s;  // already sounded live by REC
        skip_[t] = -1;
        if (mute[t].load(std::memory_order_relaxed)) {
            if (v_[t].gateLeft > 1) v_[t].gateLeft = 1;
            continue;
        }
        int v = steps[p][t][s].load(std::memory_order_relaxed);
        if (v && !played) seqTrigger(t, v - 1, len, s, sps);
    }
}

// Live REC: the note goes to whichever step sounds closest to now. If that is
// the step still to come, its trigger is skipped so the note doesn't sound twice.
void Engine::recordAt(int t, int key, float sps) {
    const int next = fired_ ? (step_ + 1) % kSteps : step_;
    const float untilNext = fired_ ? (sps - stepPhase_) + swingDelay(next, sps) : swingDelay(step_, sps) - stepPhase_;
    const bool back = lastFired_ >= 0 && sinceFire_ <= untilNext;
    const int s = back ? lastFired_ : next;
    int p = pattern.load(std::memory_order_relaxed);
    if (!back && s == 0 && lastFired_ >= 0 && chain.load()) p = chainNext(p);  // early for the next bar
    steps[p][t][s].store((uint8_t)(key + 1));
    if (!back) skip_[t] = s;
}

void Engine::gateEnv(Voice& v) {
    if (v.gateLeft > 0 && --v.gateLeft == 0) v.gate = false;
    if (v.gate) {
        v.amp += (1.f - v.amp) * v.att;
    } else {
        v.amp *= v.rcoef;
        if (v.amp < 1e-4f) v.active = false;
    }
    v.fenv *= v.fcoef;
}

float Engine::voice(int t) {
    Voice& v = v_[t];
    const float inv = 1.f / sr_, tone = tone_[t];
    float o = 0;
    v.age += inv;
    switch (t) {
    case kKick:
        v.ph[0] += (v.freq + v.pamt * v.penv) * inv;
        wrap(v.ph[0]);
        o = std::tanh(std::sin(kTwoPi * v.ph[0]) * v.aenv * 1.8f);
        v.penv *= v.pcoef;
        v.aenv *= v.acoef;
        if (v.aenv < 1e-4f) v.active = false;
        break;
    case kSnare:
        v.ph[0] += v.freq * (1.f + 0.5f * v.penv) * inv;
        wrap(v.ph[0]);
        v.svf.tick(noise());
        o = std::sin(kTwoPi * v.ph[0]) * v.aenv * 0.6f + v.svf.hp * v.nenv * 0.5f;
        v.penv *= v.pcoef;
        v.aenv *= v.acoef;
        v.nenv *= v.ncoef;
        if (v.aenv < 1e-4f && v.nenv < 1e-4f) v.active = false;
        break;
    case kHat:
    case kOpen: {
        float s = 0;
        for (int i = 0; i < 6; i++) {
            v.ph[i] += kHatRatio[i] * v.freq * 1.9f * inv;
            wrap(v.ph[i]);
            s += v.ph[i] < 0.5f ? 1.f : -1.f;
        }
        v.svf.tick(s * (0.7f / 6.f) + noise() * 0.5f);
        o = v.svf.hp * v.aenv * 0.8f;
        v.aenv *= v.acoef;
        if (v.aenv < 1e-4f) v.active = false;
        break;
    }
    case kClap: {  // three quick bursts, then the tail
        if (v.ph[0] < 3.f && v.age >= 0.011f * (v.ph[0] + 1.f)) {
            v.ph[0] += 1.f;
            v.nenv = 1;
            if (v.ph[0] >= 3.f) v.ncoef = v.rcoef;
        }
        float n = noise();
        v.svf.tick(n);
        o = (v.svf.bp * 1.5f + n * 0.08f) * v.nenv;
        v.nenv *= v.ncoef;
        if (v.nenv < 1e-4f && v.ph[0] >= 3.f) v.active = false;
        break;
    }
    case kRide: {
        float s = 0;
        for (int i = 0; i < 4; i++) {
            v.ph[i] += kHatRatio[i + 2] * v.freq * 2.7f * inv;
            wrap(v.ph[i]);
            s += v.ph[i] < 0.5f ? 1.f : -1.f;
        }
        v.ph[4] += 1130.f * v.freq * inv;
        wrap(v.ph[4]);
        v.ph[5] += 2790.f * v.freq * inv;
        wrap(v.ph[5]);
        float bell = std::sin(kTwoPi * v.ph[4] + 1.6f * v.penv * std::sin(kTwoPi * v.ph[5]));
        v.svf.tick(s * 0.14f + noise() * (0.14f + 0.5f * v.nenv));
        o = v.svf.hp * v.aenv * 0.75f + bell * v.penv * (0.30f - 0.16f * tone);
        v.aenv *= v.acoef;
        v.penv *= v.pcoef;
        v.nenv *= v.ncoef;
        if (v.aenv < 1e-4f && v.penv < 1e-4f) v.active = false;
        break;
    }
    case kCrash: {
        float s = 0;
        for (int i = 0; i < 6; i++) {
            v.ph[i] += kHatRatio[i] * v.freq * (1.63f + 0.21f * i) * inv;
            wrap(v.ph[i]);
            s += v.ph[i] < 0.5f ? 1.f : -1.f;
        }
        v.svf.tick(s * 0.07f + noise() * 0.6f);
        o = v.svf.hp * v.aenv * (0.7f + 0.5f * v.nenv);
        v.aenv *= v.acoef;
        v.nenv *= v.ncoef;
        if (v.aenv < 1e-4f) v.active = false;
        break;
    }
    case kPerc:
    case kArp: {
        float ratio = t == kPerc ? 1.47f : 2.f;
        v.ph[0] += v.freq * inv;
        wrap(v.ph[0]);
        v.ph[1] += v.freq * ratio * inv;
        wrap(v.ph[1]);
        o = std::sin(kTwoPi * v.ph[0] + v.pamt * v.penv * std::sin(kTwoPi * v.ph[1])) * v.aenv;
        v.penv *= v.pcoef;
        v.aenv *= v.acoef;
        if (v.aenv < 1e-4f) v.active = false;
        break;
    }
    case kBass: {
        gateEnv(v);
        if (v.bari) {
            // A reed into a resonant body: the pitch scoops up into the note, vibrato comes in
            // late, and a fast wobble on the level gives the growl.
            float vib = std::min(1.f, std::max(0.f, v.age - 0.25f) * 3.f);
            float bend = 1.f - 0.045f * std::exp(-v.age * 28.f) + 0.006f * vib * std::sin(kTwoPi * lfo_);
            float dt = v.freq * bend * inv;
            float s = saw(v.ph[0], dt);
            v.ph[1] += dt;
            wrap(v.ph[1]);
            s = s * 0.7f - (v.ph[1] < 0.22f ? 0.55f : -0.155f);  // narrow pulse: the reed closing
            v.ph[2] += 31.f * inv;
            wrap(v.ph[2]);
            s *= 1.f + (0.10f + 0.30f * tone) * std::sin(kTwoPi * v.ph[2]);
            s = std::tanh(s * (1.2f + 1.6f * tone) + 0.15f) - 0.149f;
            s += noise() * (0.03f + 0.35f * v.nenv);
            v.nenv *= v.ncoef;
            v.svf.set(700.f + tone * 2600.f + v.fenv * 900.f, sr_, 0.8f);
            v.svf.tick(s);
            v.svf2.set(560.f + 200.f * tone, sr_, 0.5f);  // body
            v.svf2.tick(s);
            o = std::tanh(v.svf.lp * 0.7f + v.svf2.bp * 1.2f) * v.amp;
            break;
        }
        float dt = v.freq * inv;
        float s = saw(v.ph[0], dt);
        v.ph[1] += dt * 0.5f;
        wrap(v.ph[1]);
        s += (v.ph[1] < 0.5f ? 0.5f : -0.5f);
        v.svf.set(60.f + tone * tone * 3000.f + v.fenv * (400.f + tone * 3000.f), sr_, 0.45f);
        v.svf.tick(s);
        o = std::tanh(v.svf.lp * 1.2f) * v.amp;
        break;
    }
    case kLead: {
        gateEnv(v);
        float dt = v.freq * (1.f + 0.004f * std::sin(kTwoPi * lfo_)) * inv;
        float s = (saw(v.ph[0], dt * 1.004f) + saw(v.ph[1], dt * 0.996f)) * 0.5f;
        v.svf.set(400.f + tone * tone * 8000.f + v.fenv * 1500.f, sr_, 0.9f);
        v.svf.tick(s);
        o = v.svf.lp * v.amp;
        break;
    }
    case kChord: {
        gateEnv(v);
        float s = 0;
        for (int i = 0; i < 3; i++) {
            float dt = v.f3[i] * inv;
            s += saw(v.ph[i * 2], dt * 1.003f) + saw(v.ph[i * 2 + 1], dt * 0.997f);
        }
        v.svf.set(250.f + tone * tone * 5000.f + v.fenv * 800.f, sr_, 1.2f);
        v.svf.tick(s * (1.f / 6.f));
        o = v.svf.lp * v.amp * 0.9f;
        break;
    }
    }
    return o;
}

void Engine::render(float* out, int frames) {
    if (sr_ <= 0 || n_ <= 0) {
        std::fill(out, out + frames * 2, 0.f);
        return;
    }

    const bool play = playing.load();
    const float sps = sr_ * 60.f / std::min(std::max(bpm.load(), kBpmMin), kBpmMax) / 4.f;
    started_ = play && !wasPlaying_;
    if (started_) {
        step_ = -1;
        fired_ = true;
        stepPhase_ = sps;
        sinceFire_ = 0;
        lastFired_ = -1;
        if (chain.load()) pattern.store(0);  // a chain starts from A
        lastPat_ = pattern.load();
        arpIdx_ = 0;
        for (int t = 0; t < kTracks; t++) skip_[t] = -1;
    }
    if (!play && wasPlaying_) {
        for (auto& v : v_)
            if (v.gateLeft >= 0) v.gate = false;
        arpPending_ = 0;
        lastFired_ = -1;
        curStep.store(-1);
    }
    wasPlaying_ = play;

    uint32_t w = evW_.load(std::memory_order_acquire);
    while (evR_ != w) {
        uint32_t e = ev_[evR_++ % kEv];
        int type = e >> 24, t = (e >> 8) & 255, key = e & 255;
        if (type == 3) {
            for (auto& v : v_)
                if (v.gateLeft < 0) { v.gate = false; v.gateLeft = 0; }
            continue;
        }
        if (t >= kTracks) continue;
        if (type == 1 || type == 2) {
            if (t == kArp) arpPending_ = 0;
            trigger(t, key, -1);
            if (type == 2 && play) recordAt(t, key, sps);
        } else if (v_[t].gateLeft < 0) {
            v_[t].gate = false;
            v_[t].gateLeft = 0;
        }
    }
    evRead_.store(evR_, std::memory_order_release);
    if (uint32_t off = offPending_.exchange(0, std::memory_order_acquire)) {
        for (int t = 0; t < kTracks; t++)
            if ((off >> t & 1) && v_[t].gateLeft < 0) { v_[t].gate = false; v_[t].gateLeft = 0; }
    }

    float level[kTracks];
    for (int t = 0; t < kTracks; t++) {
        level[t] = params[t][kLevel].load();
        tone_[t] = params[t][kTone].load();
    }
    const bool fFilter = fx[kFilter].load(), fRepeat = fx[kRepeat].load(), fCrush = fx[kCrush].load();
    const int dl = std::min(n_ - 1, std::max(1, (int)(sps * 3.f)));
    const int dr = std::min(n_ - 1, std::max(1, (int)(sps * 4.f)));
    const float cutMul = std::exp((fFilter ? -1.f : 1.f) * 4.2f / (0.35f * sr_));
    const float lfoInc = 5.5f / sr_;

    for (int i = 0; i < frames; i++) {
        if (play) {
            if (stepPhase_ >= sps) {
                if (!fired_) fire(step_, sps);  // tempo jumped past a late step
                stepPhase_ -= sps;
                if (stepPhase_ >= sps) stepPhase_ = 0;
                step_ = (step_ + 1) % kSteps;
                fired_ = false;
                if (step_ == 0 && lastFired_ >= 0 && chain.load(std::memory_order_relaxed)) {
                    int p = pattern.load();
                    pattern.compare_exchange_strong(p, chainNext(p));  // a tap on a letter wins
                }
            }
            if (!fired_ && stepPhase_ >= swingDelay(step_, sps)) {
                fire(step_, sps);
                fired_ = true;
            }
            stepPhase_ += 1.f;
            sinceFire_ += 1.f;
        }
        clock_++;
        if (arpPending_ > 0 && --arpPending_ == 0) arpNote();
        lfo_ += lfoInc;
        if (lfo_ >= 1.f) lfo_ -= 1.f;

        float dry = 0, send = 0;
        for (int t = 0; t < kTracks; t++) {
            if (!v_[t].active) continue;
            float s = voice(t) * level[t];
            dry += s;
            send += s * kSend[t];
        }

        int rl = dw_ - dl, rr = dw_ - dr;
        if (rl < 0) rl += n_;
        if (rr < 0) rr += n_;
        const float wl = dL_[rl], wr = dR_[rr];
        dampL_ += 0.35f * (wl - dampL_);
        dampR_ += 0.35f * (wr - dampR_);
        dL_[dw_] = send + dampR_ * 0.42f;
        dR_[dw_] = send + dampL_ * 0.42f;
        if (++dw_ >= n_) dw_ = 0;

        float L = (dry + wl) * 0.45f, R = (dry + wr) * 0.45f;

        if (fRepeat && !repOn_) {
            repOn_ = true;
            repLen_ = std::min(n_ / 2, std::max(64, (int)(sps * 2.f)));
            repStart_ = rw_ - repLen_;
            if (repStart_ < 0) repStart_ += n_;
            repPos_ = 0;
        } else if (!fRepeat) {
            repOn_ = false;
        }
        if (repOn_) {
            int p = repStart_ + repPos_;
            if (p >= n_) p -= n_;
            float gn = std::min(1.f, (float)std::min(repPos_, repLen_ - repPos_) * (1.f / 48.f));
            L = recL_[p] * gn;
            R = recR_[p] * gn;
            if (++repPos_ >= repLen_) repPos_ = 0;
        } else {
            recL_[rw_] = L;
            recR_[rw_] = R;
            if (++rw_ >= n_) rw_ = 0;
        }

        fxCut_ = std::min(20000.f, std::max(300.f, fxCut_ * cutMul));
        if (fxCut_ < 18000.f) {
            if ((i & 15) == 0) {
                fxL_.set(fxCut_, sr_, 0.6f);
                fxR_.set(fxCut_, sr_, 0.6f);
            }
            fxL_.tick(L);
            fxR_.tick(R);
            L = fxL_.lp;
            R = fxR_.lp;
        }

        if (fCrush) {
            if (--crushN_ <= 0) {
                crushN_ = std::max(1, (int)(sr_ / 6000.f));
                crL_ = std::round(L * 12.f) / 12.f;
                crR_ = std::round(R * 12.f) / 12.f;
            }
            L = crL_;
            R = crR_;
        }

        out[i * 2] = std::tanh(L);
        out[i * 2 + 1] = std::tanh(R);
    }

    int held = 0;
    for (auto& v : v_) held += v.active && v.gate && v.gateLeft < 0;
    held_.store(held, std::memory_order_relaxed);
}

}  // namespace sb
