// Audio capture to a 16-bit stereo WAV file.
// The audio thread only copies finished output into a preallocated ring (process()).
// A writer thread converts and writes it. Capture starts on the block where the
// transport starts after arming, and ends on stop plus a tail for the echo.
#pragma once
#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

namespace sb {

class Recorder {
public:
    enum State { kIdle, kArmed, kRecording, kTail, kEnded };
    enum End { kStopped, kOverrun, kCap, kDiskFull, kInterrupted, kCancelled };
    struct Result {
        int end = kCancelled;
        int64_t frames = 0;    // frames in the file
        int sampleRate = 0;
        std::string path;
    };

    explicit Recorder(int ringFrames = 1 << 18, float maxSeconds = 600.f, float tailSeconds = 2.f);
    ~Recorder();

    // UI thread. Calls are serialised by the caller.
    bool arm(const std::string& path);  // false if busy or the file can't be made
    void requestStop();  // while process() runs: ends (or disarms) at its next block
    void endNow();       // only while process() can't run, for example with the stream closed
    State state() const { return (State)phase_.load(std::memory_order_acquire); }
    bool busy() const { return writer_.joinable(); }
    int64_t captured() const { return captured_.load(std::memory_order_relaxed); }
    int sampleRate() const { return sr_.load(std::memory_order_relaxed); }
    bool collect(Result& r);  // true once the file is finished; joins the writer and goes idle

    // Audio thread. started: the transport started at the top of this block.
    void process(const float* out, int frames, bool playing, bool started, int sampleRate);

    std::atomic<bool> holdWriter{false};  // tests: stall the writer to force an overrun

    // Fixes the sizes in a WAV header from the file length (a take cut off by a crash).
    // Returns the frame count, or -1 if it isn't one of ours.
    static int64_t repair(const std::string& path, int* sampleRate);
    static void header(uint8_t* h, int sampleRate, int64_t frames);

private:
    void writer();
    void finish(int end);

    const int ringFrames_;
    const float maxSeconds_, tailSeconds_;
    std::vector<float> ring_;
    std::atomic<uint64_t> w_{0}, r_{0};
    std::atomic<int> phase_{kIdle}, end_{kCancelled}, sr_{0};
    std::atomic<bool> stopReq_{false}, diskFull_{false}, done_{false};
    std::atomic<int64_t> captured_{0}, written_{0};
    int64_t tailLeft_ = 0;  // audio thread
    int fd_ = -1;
    std::string path_;
    std::thread writer_;
};

}  // namespace sb
