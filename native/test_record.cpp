// Desktop check for audio capture and saved songs.
// Recorder: start on PLAY, stop plus tail, sample-exact match with render output, WAV header,
// arming while playing, cancel, end on stream loss, overrun, the length cap, a full disk, repair.
// Songs: save, list, rename, delete, emoji and long names, damaged files, leftover temp files.
// Usage: test_record <scratch dir>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "engine.h"
#include "recorder.h"
#include "songs.h"

static const int kSr = 48000, kBlock = 192;
static int g_fail = 0;

static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_fail++;
}

static bool readFile(const std::string& p, std::vector<uint8_t>& out) {
    FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return false;
    out.clear();
    uint8_t b[65536];
    size_t n;
    while ((n = std::fread(b, 1, sizeof b, f)) > 0) out.insert(out.end(), b, b + n);
    std::fclose(f);
    return true;
}

static uint32_t u32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static sb::Recorder::Result waitDone(sb::Recorder& r) {
    sb::Recorder::Result res;
    for (int i = 0; i < 2000 && !r.collect(res); i++) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    return res;
}

// Renders blocks, feeds the recorder like the audio callback does, keeps the output.
static void run(sb::Engine& e, sb::Recorder& r, int blocks, std::vector<float>& out) {
    std::vector<float> b(kBlock * 2);
    for (int i = 0; i < blocks; i++) {
        e.render(b.data(), kBlock);
        r.process(b.data(), kBlock, e.blockPlaying(), e.blockStarted(), kSr);
        out.insert(out.end(), b.begin(), b.end());
    }
}

static int16_t pcm(float x) {
    x = x > 1.f ? 1.f : x < -1.f ? -1.f : x;
    return (int16_t)std::lrint(x * 32767.f);
}

static void recorderChecks(const std::string& dir) {
    const std::string path = dir + "/take.wav";
    {
        sb::Engine e;
        e.prepare((float)kSr, true);
        sb::Recorder r;
        std::vector<float> out;
        check(r.arm(path), "rec: arm makes the file");
        run(e, r, 50, out);  // stopped: nothing yet
        check(r.state() == sb::Recorder::kArmed && r.captured() == 0, "rec: armed, waits for PLAY");
        const size_t startFrame = out.size() / 2;
        e.playing.store(true);
        run(e, r, 1000, out);  // 4 s
        check(r.state() == sb::Recorder::kRecording, "rec: recording after PLAY");
        e.playing.store(false);
        const size_t stopFrame = out.size() / 2;
        run(e, r, 600, out);  // more than the 2 s tail
        check(r.state() == sb::Recorder::kEnded, "rec: ends after the tail");
        auto res = waitDone(r);
        const int64_t want = (int64_t)(stopFrame - startFrame) + 2 * kSr;
        check(res.end == sb::Recorder::kStopped && res.frames == want && res.sampleRate == kSr,
              "rec: length is PLAY to STOP plus 2 s, at the stream rate");
        std::vector<uint8_t> f;
        bool ok = readFile(path, f) && f.size() == 44 + (size_t)want * 4 && !std::memcmp(f.data(), "RIFF", 4) &&
                  u32(&f[4]) == 36 + want * 4 && !std::memcmp(&f[8], "WAVEfmt ", 8) && u32(&f[16]) == 16 &&
                  f[20] == 1 && f[22] == 2 && u32(&f[24]) == kSr && u32(&f[28]) == kSr * 4 && f[32] == 4 &&
                  f[34] == 16 && !std::memcmp(&f[36], "data", 4) && u32(&f[40]) == want * 4;
        check(ok, "rec: WAV header: 16-bit stereo PCM, sizes match");
        bool exact = ok;
        double sum = 0;
        for (int64_t i = 0; exact && i < want * 2; i++) {
            int16_t v;
            std::memcpy(&v, &f[44 + i * 2], 2);
            exact = v == pcm(out[startFrame * 2 + i]);
            sum += (double)v * v;
        }
        check(exact, "rec: file matches the rendered output sample for sample, from the PLAY block");
        check(std::sqrt(sum / (want * 2)) > 300, "rec: not silent");
    }
    {  // armed while playing: waits for the next PLAY
        sb::Engine e;
        e.prepare((float)kSr, true);
        e.playing.store(true);
        std::vector<float> out;
        sb::Recorder r;
        run(e, r, 10, out);
        r.arm(path);
        run(e, r, 200, out);
        check(r.captured() == 0, "rec: armed while playing doesn't start mid-loop");
        e.playing.store(false);
        run(e, r, 10, out);
        e.playing.store(true);
        run(e, r, 10, out);
        check(r.captured() == 10 * kBlock, "rec: starts on the next PLAY");
        r.requestStop();
        run(e, r, 1, out);
        auto res = waitDone(r);
        check(res.end == sb::Recorder::kStopped && res.frames == 10 * kBlock, "rec: stop request keeps the take");
    }
    {  // cancel before PLAY
        sb::Engine e;
        e.prepare((float)kSr, true);
        sb::Recorder r;
        std::vector<float> out;
        r.arm(path);
        run(e, r, 5, out);
        r.requestStop();
        run(e, r, 1, out);
        auto res = waitDone(r);
        check(res.end == sb::Recorder::kCancelled && res.frames == 0, "rec: cancel before PLAY leaves no audio");
        check(r.arm(path), "rec: can arm again after collect");
        r.endNow();  // no stream
        res = waitDone(r);
        check(res.end == sb::Recorder::kCancelled, "rec: disarm with the stream closed");
    }
    {  // the stream goes away mid-take
        sb::Engine e;
        e.prepare((float)kSr, true);
        sb::Recorder r;
        std::vector<float> out;
        r.arm(path);
        e.playing.store(true);
        run(e, r, 300, out);
        r.endNow();
        auto res = waitDone(r);
        int sr = 0;
        check(res.end == sb::Recorder::kInterrupted && res.frames == 300 * kBlock &&
                  sb::Recorder::repair(path, &sr) == 300 * kBlock && sr == kSr,
              "rec: stream loss finishes the file with what was captured");
    }
    {  // overrun: the writer stalls, the take ends cleanly
        sb::Engine e;
        e.prepare((float)kSr, true);
        sb::Recorder r(4096);
        std::vector<float> out;
        r.holdWriter.store(true);
        r.arm(path);
        e.playing.store(true);
        run(e, r, 100, out);
        check(r.state() == sb::Recorder::kEnded, "rec: overrun ends the take");
        r.holdWriter.store(false);
        auto res = waitDone(r);
        check(res.end == sb::Recorder::kOverrun && res.frames > 0 && res.frames <= 4096,
              "rec: overrun is reported and the file holds only whole, captured audio");
    }
    {  // the length cap
        sb::Engine e;
        e.prepare((float)kSr, true);
        sb::Recorder r(1 << 18, 1.f);
        std::vector<float> out;
        r.arm(path);
        e.playing.store(true);
        run(e, r, 400, out);
        auto res = waitDone(r);
        check(res.end == sb::Recorder::kCap && res.frames == kSr, "rec: stops at the cap, exactly");
    }
    if (access("/dev/full", W_OK) == 0) {  // a full disk
        sb::Engine e;
        e.prepare((float)kSr, true);
        sb::Recorder r;
        std::vector<float> out;
        r.arm("/dev/full");
        e.playing.store(true);
        for (int i = 0; i < 400 && r.state() != sb::Recorder::kEnded; i++) {
            run(e, r, 10, out);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        auto res = waitDone(r);
        check(res.end == sb::Recorder::kDiskFull && res.frames == 0, "rec: full disk is reported, recording stops");
    }
    {  // repair a take cut off by a crash: header sizes still 0
        uint8_t h[44];
        sb::Recorder::header(h, 44100, 0);
        FILE* f = std::fopen(path.c_str(), "wb");
        std::fwrite(h, 1, 44, f);
        std::vector<int16_t> pcmData(1000 * 2 + 1, 1000);  // plus a half frame
        std::fwrite(pcmData.data(), 2, pcmData.size(), f);
        std::fclose(f);
        int sr = 0;
        std::vector<uint8_t> b;
        check(sb::Recorder::repair(path, &sr) == 1000 && sr == 44100 && readFile(path, b) && b.size() == 44 + 4000 &&
                  u32(&b[40]) == 4000 && u32(&b[4]) == 4036,
              "rec: repair fixes the header of a cut-off take");
        f = std::fopen(path.c_str(), "wb");
        std::fputs("not a wav", f);
        std::fclose(f);
        check(sb::Recorder::repair(path, &sr) == -1, "rec: repair refuses other files");
    }
}

static void songChecks(const std::string& base) {
    const std::string dir = base + "/songs";
    mkdir(dir.c_str(), 0700);
    for (auto& i : sb::songs::list(dir)) sb::songs::remove(dir, i.id);
    sb::Engine e;
    e.setBpm(133.f);
    e.toggleStep(sb::kKick, 3, 12);
    const std::string state = e.saveState();
    std::string id1 = sb::songs::newId(dir, 1000);
    check(sb::songs::write(dir, id1, "First", 1000, state), "songs: save");
    std::string id2 = sb::songs::newId(dir, 1000);
    check(id2 != id1, "songs: ids unique within one millisecond");
    const std::string emoji = "Beat \xF0\x9F\xA5\x81 caf\xC3\xA9";  // drum emoji, e-acute
    check(sb::songs::write(dir, id2, emoji, 2000, state), "songs: emoji name saves");
    check(!sb::songs::write(dir, sb::songs::newId(dir, 3), "   \n\t ", 3, state), "songs: empty name refused");
    std::string longName(200, 'x');
    longName += "\xF0\x9F\xA5\x81";
    check(sb::songs::cleanName(longName).size() == 60, "songs: long names cut to 60 characters");
    std::string cut = sb::songs::cleanName(std::string(59, 'y') + "\xF0\x9F\xA5\x81" + "zz");
    check(cut.size() == 63 && cut.compare(59, 4, "\xF0\x9F\xA5\x81") == 0, "songs: cut keeps a whole emoji");
    check(sb::songs::cleanName("a\nb\tc") == "a b c", "songs: control characters become spaces");
    check(sb::songs::cleanName("ok\xC3") == "ok", "songs: broken UTF-8 dropped");
    // damaged and leftover files
    FILE* f = std::fopen((dir + "/123.song").c_str(), "wb");
    std::fputs("garbage", f);
    std::fclose(f);
    f = std::fopen((dir + "/456.tmp").c_str(), "wb");
    std::fputs("half", f);
    std::fclose(f);
    auto l = sb::songs::list(dir);
    check(l.size() == 3 && l[0].name == emoji && l[1].name == "First" && !l[2].ok,
          "songs: list newest first, damaged entry marked");
    check(access((dir + "/456.tmp").c_str(), F_OK) != 0, "songs: leftover temp file removed");
    std::string name, st;
    int64_t saved;
    check(sb::songs::read(dir, id1, name, saved, st) && st == state && saved == 1000, "songs: read back exactly");
    sb::Engine e2;
    check(e2.loadState(st) && e2.digest() == e.digest() && e2.digest() != sb::Engine::defaultDigest(),
          "songs: loads to the same content");
    check(sb::songs::rename(dir, id1, "Renamed") && sb::songs::read(dir, id1, name, saved, st) && name == "Renamed" &&
              st == state,
          "songs: rename keeps the song");
    check(sb::songs::write(dir, id1, "Renamed", 5000, sb::Engine().saveState()) &&
              sb::songs::read(dir, id1, name, saved, st) && saved == 5000,
          "songs: overwrite in place");
    check(sb::songs::remove(dir, "123") && sb::songs::list(dir).size() == 2, "songs: delete");
    check(!sb::songs::remove(dir, "../x") && !sb::songs::read(dir, "../../etc/passwd", name, saved, st),
          "songs: ids can't leave the folder");
    sb::Engine fresh;
    check(fresh.digest() == sb::Engine::defaultDigest(), "songs: an untouched song matches the default digest");
    fresh.setParam(0, 0, 0.1f);
    check(fresh.digest() != sb::Engine::defaultDigest(), "songs: a sound change counts as unsaved");
}

int main(int argc, char** argv) {
    std::string dir = argc > 1 ? argv[1] : ".";
    recorderChecks(dir);
    songChecks(dir);
    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
