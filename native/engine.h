// Stepbox engine: 12 synthesized tracks, 8 patterns of 16 steps, chain, swing, punch-in effects.
// Portable C++. The audio thread calls render(). The UI thread uses the atomics,
// the note events and the edit functions marked "UI thread".
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace sb {

constexpr int kTracks = 12, kSteps = 16, kPatterns = 8, kParams = 3, kFx = 3, kKeys = 25;
constexpr float kBpmMin = 60.f, kBpmMax = 200.f, kSwingMin = 50.f, kSwingMax = 75.f;
enum Param { kTone, kDecay, kLevel };
enum Fx { kFilter, kRepeat, kCrush };
// Saved songs store tracks in this order: add new ones at the end.
enum Track { kKick, kSnare, kHat, kPerc, kBass, kLead, kArp, kChord, kClap, kRide, kOpen, kCrash };

struct Svf {
    float ic1 = 0, ic2 = 0, lp = 0, bp = 0, hp = 0;
    float g = 0, k = 1, a1 = 0, a2 = 0, a3 = 0;
    void set(float fc, float sr, float damping);
    void tick(float x);
};

struct Voice {
    bool active = false, gate = false;
    int gateLeft = 0;  // samples until release; <0 = held by a finger
    float freq = 0, pamt = 0, f3[3] = {0, 0, 0};
    float ph[6] = {0, 0, 0, 0, 0, 0};
    float amp = 0, aenv = 0, penv = 0, nenv = 0, fenv = 0;
    float att = 0, acoef = 0, pcoef = 0, ncoef = 0, fcoef = 0, rcoef = 0;
    Svf svf, svf2;
    bool bari = false;  // bass: which sound this note started with
    float age = 0;      // seconds since the trigger
};

class Engine {
public:
    // step value: 0 = off, else key + 1 (key 0..24, two octaves)
    std::atomic<uint8_t> steps[kPatterns][kTracks][kSteps];
    std::atomic<float> params[kTracks][kParams];
    std::atomic<bool> mute[kTracks];
    std::atomic<bool> fx[kFx];
    std::atomic<bool> playing{false};
    std::atomic<float> bpm{112.f};
    std::atomic<float> swing{50.f};    // percent, 50 = straight
    std::atomic<int> pattern{0};       // the one playing and shown
    std::atomic<bool> chain{false};    // play A to the last pattern with steps, then start over
    std::atomic<bool> bari{false};     // the bass track's second sound
    std::atomic<int> curStep{-1};      // last step that sounded, -1 when stopped
    // remembered UI state, saved with the song
    std::atomic<int> selTrack{kBass};
    std::atomic<int> lastKey[kTracks];

    Engine();                        // defaults and a starter pattern in A
    // Before a stream starts, never while render() runs. fresh = after a stop:
    // drops queued events and lets go of finger-held notes. A reopen after a
    // device change keeps them, and the play position survives both.
    void prepare(float sr, bool fresh);
    void render(float* out, int frames);  // interleaved stereo

    // UI thread: note events, read by the audio thread in order.
    void noteOn(int track, int key, bool record = false);  // record: write to the nearest step if playing
    void noteOff(int track);
    void allNotesOff();  // releases every finger-held note

    // UI thread: clamped setters and edits. Edits marked * save an undo point first.
    void setBpm(float v);
    void setSwing(float v);
    void setParam(int t, int p, float v);
    void setStep(int t, int s, int v);  // in the current pattern
    int getStep(int t, int s) const;
    void toggleStep(int t, int s, int key);  // *
    void clearTrack(int t);                  // *
    void setStepIn(int p, int t, int s, int v);
    void toggleStepIn(int p, int t, int s, int key);  // *
    void copyPattern(int from, int to);      // *
    void setPattern(int p);
    void loadStarter(int p);  // * the starter beat into pattern p
    void resetSounds();   // tone, decay and level back to defaults on every track
    bool patternEmpty(int p) const;
    int chainNext(int p) const;  // the pattern after p when chained
    static float defaultParam(int t, int p);
    void snapshot();  // undo point for an edit made of several steps
    bool undo();
    bool canUndo() const { return !undo_.empty(); }

    std::string saveState() const;
    bool loadState(const std::string& s);  // new or 0.1 format; false leaves defaults

    uint64_t digest() const;  // the song's content (steps, tempo, swing, sounds, mutes), to spot unsaved changes
    static uint64_t defaultDigest();

    // Audio thread, after render(): the transport state of the block just rendered.
    bool blockPlaying() const { return wasPlaying_; }
    bool blockStarted() const { return started_; }

    int heldVoices() const;  // finger-held notes still gated (for checks)
    // Test hooks, read on the render thread: triggers per track and the sample of the last one.
    int triggers(int t) const { return trigN_[t]; }
    uint64_t lastTrigger(int t) const { return trigAt_[t]; }
    uint64_t clock() const { return clock_; }

private:
    void trigger(int t, int key, int gate);
    void fire(int s, float sps);
    void seqTrigger(int t, int key, int len, int s, float sps);
    void recordAt(int t, int key, float sps);
    void arpNote();
    float voice(int t);
    void gateEnv(Voice& v);
    float noise();
    float swingDelay(int s, float sps) const;
    void resetDefaults();
    void writeStarter(int p);

    float sr_ = 0;
    int n_ = 0;  // delay / repeat buffer length
    Voice v_[kTracks];
    float tone_[kTracks] = {};
    uint32_t rng_ = 0x1234567u;
    uint64_t clock_ = 0, trigAt_[kTracks] = {};
    int trigN_[kTracks] = {};
    float lfo_ = 0;

    // transport, audio thread only
    bool wasPlaying_ = false, started_ = false;
    int step_ = -1;           // grid step the playhead is in
    bool fired_ = false;      // step_ has sounded (odd steps wait for swing)
    float stepPhase_ = 0;     // samples into step_
    float sinceFire_ = 0;     // samples since the last step sounded
    int lastFired_ = -1, lastPat_ = 0;
    int skip_[kTracks];       // step whose trigger was already played live
    int arpRoot_ = -1, arpIdx_ = 0, arpPending_ = 0;

    std::vector<float> dL_, dR_, recL_, recR_;
    int dw_ = 0, rw_ = 0;
    float dampL_ = 0, dampR_ = 0;
    bool repOn_ = false;
    int repStart_ = 0, repLen_ = 1, repPos_ = 0;
    float fxCut_ = 20000.f;
    Svf fxL_, fxR_;
    int crushN_ = 0;
    float crL_ = 0, crR_ = 0;

    static constexpr uint32_t kEv = 256;
    std::atomic<uint32_t> evW_{0}, evRead_{0};
    uint32_t evR_ = 0;
    std::atomic<int> held_{0};
    uint32_t ev_[kEv] = {};
    std::atomic<uint32_t> offPending_{0};  // releases that didn't fit in the queue
    bool push(uint32_t e);

    using Snap = std::array<uint8_t, kPatterns * kTracks * kSteps>;
    std::vector<Snap> undo_;  // UI thread only
};

}  // namespace sb
