// Thread check for the engine: an audio thread renders while a UI-like thread
// plays notes, records, edits, switches patterns, undoes and saves.
// Build with -fsanitize=thread. Usage: test_threads
#include <atomic>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>

#include "engine.h"
#include "recorder.h"

int main(int argc, char** argv) {
    const std::string take = std::string(argc > 1 ? argv[1] : ".") + "/thread-take.wav";
    sb::Recorder rec(1 << 15);
    sb::Engine e;
    e.prepare(48000.f, true);
    e.playing.store(true);
    std::atomic<bool> run{true}, finite{true};

    std::thread audio([&] {
        float buf[192 * 2];
        while (run.load()) {
            e.render(buf, 192);
            rec.process(buf, 192, e.blockPlaying(), e.blockStarted(), 48000);
            for (float x : buf)
                if (!std::isfinite(x)) finite.store(false);
        }
    });

    int takes = 0;
    unsigned r = 1;
    auto rnd = [&](int n) { r = r * 1103515245u + 12345u; return (int)((r >> 8) % (unsigned)n); };
    for (int i = 0; i < 200000; i++) {
        int t = rnd(sb::kTracks);
        switch (rnd(12)) {
        case 0: e.noteOn(t, rnd(sb::kKeys), rnd(2)); break;
        case 1: e.noteOff(t); break;
        case 2: e.toggleStep(t, rnd(sb::kSteps), rnd(sb::kKeys)); break;
        case 3: e.setPattern(rnd(sb::kPatterns)); break;
        case 4: e.copyPattern(rnd(sb::kPatterns), rnd(sb::kPatterns)); e.chain.store(rnd(2)); e.bari.store(rnd(2)); break;
        case 5: e.undo(); break;
        case 6: e.setParam(t, rnd(sb::kParams), rnd(100) / 99.f); break;
        case 7: e.setSwing(50.f + rnd(26)); e.setBpm(60.f + rnd(141)); break;
        case 8: e.fx[rnd(sb::kFx)].store(rnd(2)); break;
        case 9: e.mute[t].store(rnd(2)); break;
        case 10: if (rnd(50) == 0) e.loadState(e.saveState()); break;
        case 11: e.allNotesOff(); if (rnd(20) == 0) e.playing.store(!e.playing.load()); break;
        }
        if ((i & 4095) == 0) {  // the recorder's UI side: arm, stop, collect
            sb::Recorder::Result res;
            if (rec.collect(res)) takes++;
            else if (!rec.busy()) rec.arm(take);
            else if (rnd(3) == 0) rec.requestStop();
        }
        if ((i & 255) == 0) std::this_thread::yield();
    }
    for (int i = 0; i < sb::kFx; i++) e.fx[i].store(false);
    e.allNotesOff();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    run.store(false);
    audio.join();
    rec.endNow();  // the audio thread is gone, like a closed stream
    sb::Recorder::Result res;
    while (rec.busy() && !rec.collect(res)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    std::printf("%s  threads: recorder armed, stopped and collected %d takes alongside\n", takes > 0 ? "ok  " : "FAIL", takes);
    if (takes == 0) return 1;
    bool ok = finite.load() && e.heldVoices() == 0;
    std::printf("%s  threads: finite output, nothing held after all-notes-off\n", ok ? "ok  " : "FAIL");
    return ok ? 0 : 1;
}
