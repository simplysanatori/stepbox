#include "recorder.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace sb {
namespace {

void put32(uint8_t* p, uint32_t v) {
    p[0] = v & 255; p[1] = v >> 8 & 255; p[2] = v >> 16 & 255; p[3] = v >> 24 & 255;
}
void put16(uint8_t* p, uint16_t v) { p[0] = v & 255; p[1] = v >> 8; }
uint32_t get32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

bool writeAll(int fd, const void* data, size_t n) {
    const char* p = static_cast<const char*>(data);
    while (n > 0) {
        ssize_t k = ::write(fd, p, n);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return false;
        p += k;
        n -= (size_t)k;
    }
    return true;
}

}  // namespace

void Recorder::header(uint8_t* h, int sr, int64_t frames) {
    const uint32_t data = (uint32_t)std::min<int64_t>(frames * 4, 0xFFFFFFFFll - 36);
    std::memcpy(h, "RIFF", 4);
    put32(h + 4, 36 + data);
    std::memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16);
    put16(h + 20, 1);  // PCM
    put16(h + 22, 2);
    put32(h + 24, (uint32_t)sr);
    put32(h + 28, (uint32_t)sr * 4);
    put16(h + 32, 4);
    put16(h + 34, 16);
    std::memcpy(h + 36, "data", 4);
    put32(h + 40, data);
}

Recorder::Recorder(int ringFrames, float maxSeconds, float tailSeconds)
    : ringFrames_(ringFrames), maxSeconds_(maxSeconds), tailSeconds_(tailSeconds), ring_((size_t)ringFrames * 2) {}

Recorder::~Recorder() {
    if (writer_.joinable()) {
        if (phase_.load() != kEnded) finish(kInterrupted);
        writer_.join();
    }
    if (fd_ >= 0) ::close(fd_);
}

bool Recorder::arm(const std::string& path) {
    if (writer_.joinable()) return false;
    int fd = ::open(path.c_str(), O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    fd_ = fd;
    path_ = path;
    w_.store(0);
    r_.store(0);
    captured_.store(0);
    written_.store(0);
    sr_.store(0);
    end_.store(kCancelled);
    stopReq_.store(false);
    diskFull_.store(false);
    done_.store(false);
    phase_.store(kArmed, std::memory_order_release);
    writer_ = std::thread(&Recorder::writer, this);
    return true;
}

void Recorder::requestStop() { stopReq_.store(true, std::memory_order_release); }

void Recorder::endNow() {
    int ph = phase_.load(std::memory_order_acquire);
    if (ph == kArmed) finish(kCancelled);
    else if (ph == kRecording || ph == kTail) finish(stopReq_.load() ? kStopped : kInterrupted);
}

void Recorder::finish(int end) {
    end_.store(end, std::memory_order_relaxed);
    phase_.store(kEnded, std::memory_order_release);
}

void Recorder::process(const float* out, int frames, bool playing, bool started, int sampleRate) {
    int ph = phase_.load(std::memory_order_acquire);
    if (ph == kIdle || ph == kEnded) return;
    if (stopReq_.load(std::memory_order_acquire)) {
        finish(ph == kArmed ? kCancelled : kStopped);
        return;
    }
    if (diskFull_.load(std::memory_order_acquire)) {
        finish(kDiskFull);
        return;
    }
    if (ph == kArmed) {
        if (!started) return;
        sr_.store(sampleRate, std::memory_order_release);
        ph = kRecording;
        phase_.store(ph, std::memory_order_release);
    }
    int n = frames;
    if (ph == kRecording && !playing) {
        ph = kTail;
        tailLeft_ = (int64_t)std::lround(tailSeconds_ * sampleRate);
        phase_.store(ph, std::memory_order_release);
    }
    if (ph == kTail) n = (int)std::min<int64_t>(n, tailLeft_);
    const int64_t got = captured_.load(std::memory_order_relaxed);
    const int64_t room = (int64_t)std::lround(maxSeconds_ * sampleRate) - got;
    bool capped = false;
    if (n >= room) {
        n = (int)std::max<int64_t>(room, 0);
        capped = true;
    }
    const uint64_t w = w_.load(std::memory_order_relaxed);
    const uint64_t free = (uint64_t)ringFrames_ - (w - r_.load(std::memory_order_acquire));
    if ((uint64_t)n > free) {  // the writer fell behind: end cleanly rather than leave a gap
        finish(kOverrun);
        return;
    }
    const int at = (int)(w % (uint64_t)ringFrames_);
    const int first = std::min(n, ringFrames_ - at);
    std::memcpy(&ring_[(size_t)at * 2], out, sizeof(float) * 2 * first);
    if (n > first) std::memcpy(&ring_[0], out + first * 2, sizeof(float) * 2 * (n - first));
    w_.store(w + n, std::memory_order_release);
    captured_.store(got + n, std::memory_order_relaxed);
    if (ph == kTail) tailLeft_ -= n;
    if (capped) finish(kCap);
    else if (ph == kTail && tailLeft_ <= 0) finish(kStopped);
}

void Recorder::writer() {
    using namespace std::chrono_literals;
    // wait for the first block, or a cancel
    while (sr_.load(std::memory_order_acquire) == 0 && phase_.load(std::memory_order_acquire) != kEnded)
        std::this_thread::sleep_for(5ms);
    int sr = sr_.load(std::memory_order_acquire);
    uint8_t h[44];
    header(h, sr, 0);
    bool ok = sr > 0 && writeAll(fd_, h, sizeof h);
    if (sr > 0 && !ok) diskFull_.store(true, std::memory_order_release);
    std::vector<int16_t> buf(4096 * 2);
    uint64_t r = r_.load(std::memory_order_relaxed);
    int64_t written = 0;
    for (;;) {
        if (holdWriter.load(std::memory_order_relaxed)) {
            std::this_thread::sleep_for(1ms);
            continue;
        }
        const bool ended = phase_.load(std::memory_order_acquire) == kEnded;
        const uint64_t w = w_.load(std::memory_order_acquire);
        if (w == r) {
            if (ended) break;
            std::this_thread::sleep_for(5ms);
            continue;
        }
        const int n = (int)std::min<uint64_t>(w - r, 4096);
        for (int i = 0; i < n; i++) {
            const size_t at = (size_t)((r + i) % (uint64_t)ringFrames_) * 2;
            for (int c = 0; c < 2; c++) {
                float x = ring_[at + c];
                x = x > 1.f ? 1.f : x < -1.f ? -1.f : x;
                buf[(size_t)i * 2 + c] = (int16_t)std::lrint(x * 32767.f);
            }
        }
        r += n;
        r_.store(r, std::memory_order_release);
        if (ok && writeAll(fd_, buf.data(), sizeof(int16_t) * 2 * n)) {
            written += n;
            written_.store(written, std::memory_order_relaxed);
        } else if (ok) {
            ok = false;  // full disk: keep draining so the audio side can end, keep what fit
            diskFull_.store(true, std::memory_order_release);
        }
    }
    if (sr > 0) {
        if (ftruncate(fd_, 44 + written * 4) != 0) {}
        header(h, sr, written);
        if (pwrite(fd_, h, sizeof h, 0) != (ssize_t)sizeof h) {}
        fsync(fd_);
    }
    ::close(fd_);
    fd_ = -1;
    done_.store(true, std::memory_order_release);
}

bool Recorder::collect(Result& res) {
    if (!writer_.joinable() || !done_.load(std::memory_order_acquire)) return false;
    writer_.join();
    res.end = diskFull_.load() && end_.load() != kOverrun ? kDiskFull : end_.load();
    res.frames = written_.load();
    res.sampleRate = sr_.load();
    res.path = path_;
    phase_.store(kIdle, std::memory_order_release);
    return true;
}

int64_t Recorder::repair(const std::string& path, int* sampleRate) {
    int fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    uint8_t h[44];
    struct stat st;
    int64_t frames = -1;
    if (::pread(fd, h, sizeof h, 0) == (ssize_t)sizeof h && fstat(fd, &st) == 0 && !std::memcmp(h, "RIFF", 4) &&
        !std::memcmp(h + 8, "WAVEfmt ", 8) && !std::memcmp(h + 36, "data", 4)) {
        const int sr = (int)get32(h + 24);
        frames = (st.st_size - 44) / 4;
        if (sr <= 0 || frames < 0) {
            frames = -1;
        } else {
            if (ftruncate(fd, 44 + frames * 4) != 0) {}
            header(h, sr, frames);
            if (pwrite(fd, h, sizeof h, 0) != (ssize_t)sizeof h) frames = -1;
            fsync(fd);
            if (sampleRate) *sampleRate = sr;
        }
    }
    ::close(fd);
    return frames;
}

}  // namespace sb
