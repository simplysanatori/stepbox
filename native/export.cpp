// Writes a finished take (16-bit stereo WAV in app storage) to its public file:
// a straight copy for WAV, or AAC-LC in MP4 through the NDK media APIs for M4A.
// Runs on its own thread; never on the audio or UI thread.
#include "export.h"

#include <fcntl.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaExtractor.h>
#include <media/NdkMediaFormat.h>
#include <media/NdkMediaMuxer.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <vector>

namespace sb {
namespace {

constexpr const char* kAac = "audio/mp4a-latm";

uint32_t get32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

struct Wav {
    int fd = -1, sr = 0;
    int64_t frames = 0;
    bool open(const char* path) {
        fd = ::open(path, O_RDONLY | O_CLOEXEC);
        uint8_t h[44];
        if (fd < 0 || ::pread(fd, h, 44, 0) != 44 || std::memcmp(h, "RIFF", 4) || std::memcmp(h + 36, "data", 4)) return false;
        sr = (int)get32(h + 24);
        frames = get32(h + 40) / 4;
        return sr > 0 && frames > 0;
    }
    // Reads frames [at, at + n) as interleaved int16.
    bool frame(int64_t at, int n, int16_t* out) {
        size_t want = (size_t)n * 4;
        ssize_t got = ::pread(fd, out, want, 44 + at * 4);
        if (got < 0) return false;
        if ((size_t)got < want) std::memset((char*)out + got, 0, want - (size_t)got);
        return true;
    }
    ~Wav() { if (fd >= 0) ::close(fd); }
};

bool writeAll(int fd, const void* d, size_t n) {
    const char* p = (const char*)d;
    while (n) {
        ssize_t k = ::write(fd, p, n);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return false;
        p += k;
        n -= (size_t)k;
    }
    return true;
}

int copyWav(const char* path, int out, std::atomic<float>& progress, const std::atomic<bool>& cancel) {
    int in = ::open(path, O_RDONLY | O_CLOEXEC);
    if (in < 0) return kExportReadError;
    struct stat st;
    fstat(in, &st);
    std::vector<char> b(1 << 16);
    int64_t done = 0;
    int res = kExportOk;
    if (ftruncate(out, 0) != 0) {}
    lseek(out, 0, SEEK_SET);
    for (;;) {
        if (cancel.load()) { res = kExportCancelled; break; }
        ssize_t n = ::read(in, b.data(), b.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { res = kExportReadError; break; }
        if (n == 0) break;
        if (!writeAll(out, b.data(), (size_t)n)) { res = kExportNoSpace; break; }
        done += n;
        progress.store(st.st_size ? (float)done / st.st_size : 1.f);
    }
    ::close(in);
    if (res == kExportOk && fsync(out) != 0) res = kExportNoSpace;
    if (res == kExportOk) {
        struct stat o;
        if (fstat(out, &o) != 0 || o.st_size != st.st_size) res = kExportNoSpace;
    }
    return res;
}

AMediaCodec* makeEncoder(int rate) {
    AMediaCodec* c = AMediaCodec_createEncoderByType(kAac);
    if (!c) return nullptr;
    AMediaFormat* f = AMediaFormat_new();
    AMediaFormat_setString(f, AMEDIAFORMAT_KEY_MIME, kAac);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_SAMPLE_RATE, rate);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_CHANNEL_COUNT, 2);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_BIT_RATE, 192000);
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_AAC_PROFILE, 2);  // AAC-LC
    AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_MAX_INPUT_SIZE, 1 << 16);
    media_status_t s = AMediaCodec_configure(c, f, nullptr, nullptr, AMEDIACODEC_CONFIGURE_FLAG_ENCODE);
    AMediaFormat_delete(f);
    if (s != AMEDIA_OK || AMediaCodec_start(c) != AMEDIA_OK) {
        AMediaCodec_delete(c);
        return nullptr;
    }
    return c;
}

int encodeM4a(const char* path, int out, std::atomic<float>& progress, const std::atomic<bool>& cancel) {
    Wav w;
    if (!w.open(path)) return kExportReadError;
    // The stream's own rate first; resample only if the encoder refuses it.
    int rate = w.sr;
    AMediaCodec* c = makeEncoder(rate);
    for (int r : {48000, 44100}) {
        if (c) break;
        rate = r;
        c = makeEncoder(rate);
    }
    if (!c) return kExportEncoderError;
    if (ftruncate(out, 0) != 0) {}
    AMediaMuxer* mux = AMediaMuxer_new(out, AMEDIAMUXER_OUTPUT_FORMAT_MPEG_4);
    if (!mux) {
        AMediaCodec_stop(c);
        AMediaCodec_delete(c);
        return kExportEncoderError;
    }
    const int64_t outFrames = rate == w.sr ? w.frames : (int64_t)((double)w.frames * rate / w.sr);
    const double step = (double)w.sr / rate;  // input frames per output frame
    std::vector<int16_t> in(4096 * 2 + 4);
    int64_t fed = 0;
    bool inDone = false, started = false, failed = false;
    ssize_t track = -1;
    int res = kExportOk;
    while (!failed) {
        if (cancel.load()) { res = kExportCancelled; break; }
        if (!inDone) {
            ssize_t i = AMediaCodec_dequeueInputBuffer(c, 10000);
            if (i >= 0) {
                size_t cap = 0;
                uint8_t* buf = AMediaCodec_getInputBuffer(c, (size_t)i, &cap);
                int n = (int)std::min<int64_t>((int64_t)(cap / 4), std::min<int64_t>(4096, outFrames - fed));
                const uint64_t pts = (uint64_t)(fed * 1000000 / rate);
                if (!buf || n <= 0) {
                    AMediaCodec_queueInputBuffer(c, (size_t)i, 0, 0, pts, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
                    inDone = true;
                } else {
                    int16_t* o = reinterpret_cast<int16_t*>(buf);
                    if (rate == w.sr) {
                        if (!w.frame(fed, n, o)) { res = kExportReadError; failed = true; break; }
                    } else {  // linear interpolation
                        const int64_t a = (int64_t)(fed * step);
                        const int span = (int)((fed + n) * step - a) + 2;
                        if (span > (int)in.size() / 2) in.resize((size_t)span * 2);
                        if (!w.frame(a, span, in.data())) { res = kExportReadError; failed = true; break; }
                        for (int k = 0; k < n; k++) {
                            const double pos = (fed + k) * step - a;
                            const int j = (int)pos;
                            const double f = pos - j;
                            for (int ch = 0; ch < 2; ch++)
                                o[k * 2 + ch] = (int16_t)std::lrint(in[j * 2 + ch] * (1 - f) + in[(j + 1) * 2 + ch] * f);
                        }
                    }
                    AMediaCodec_queueInputBuffer(c, (size_t)i, 0, (size_t)n * 4, pts, 0);
                    fed += n;
                    progress.store((float)fed / outFrames * 0.98f);
                }
            }
        }
        AMediaCodecBufferInfo info;
        ssize_t o = AMediaCodec_dequeueOutputBuffer(c, &info, inDone ? 10000 : 0);
        if (o == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
            AMediaFormat* f = AMediaCodec_getOutputFormat(c);
            track = AMediaMuxer_addTrack(mux, f);
            AMediaFormat_delete(f);
            if (track < 0 || AMediaMuxer_start(mux) != AMEDIA_OK) { res = kExportEncoderError; break; }
            started = true;
        } else if (o >= 0) {
            size_t sz = 0;
            uint8_t* buf = AMediaCodec_getOutputBuffer(c, (size_t)o, &sz);
            const bool eos = info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM;
            if (buf && info.size > 0 && !(info.flags & AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG)) {
                if (!started || AMediaMuxer_writeSampleData(mux, (size_t)track, buf, &info) != AMEDIA_OK) {
                    res = kExportNoSpace;
                    failed = true;
                }
            }
            AMediaCodec_releaseOutputBuffer(c, (size_t)o, false);
            if (eos) break;
        } else if (o != AMEDIACODEC_INFO_TRY_AGAIN_LATER && o != AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
            res = kExportEncoderError;
            break;
        }
    }
    AMediaCodec_stop(c);
    AMediaCodec_delete(c);
    if (started && AMediaMuxer_stop(mux) != AMEDIA_OK && res == kExportOk) res = kExportNoSpace;
    AMediaMuxer_delete(mux);
    if (res == kExportOk && !started) res = kExportEncoderError;
    if (res == kExportOk && fsync(out) != 0) res = kExportNoSpace;
    if (res == kExportOk) {
        // check it: one AAC stereo track about as long as the take
        AMediaExtractor* x = AMediaExtractor_new();
        struct stat st;
        int64_t dur = -1;
        int32_t ch = 0;
        const char* mime = nullptr;
        if (fstat(out, &st) == 0 && AMediaExtractor_setDataSourceFd(x, out, 0, st.st_size) == AMEDIA_OK &&
            AMediaExtractor_getTrackCount(x) == 1) {
            AMediaFormat* f = AMediaExtractor_getTrackFormat(x, 0);
            AMediaFormat_getString(f, AMEDIAFORMAT_KEY_MIME, &mime);
            AMediaFormat_getInt64(f, AMEDIAFORMAT_KEY_DURATION, &dur);
            AMediaFormat_getInt32(f, AMEDIAFORMAT_KEY_CHANNEL_COUNT, &ch);
            const bool mimeOk = mime && !std::strcmp(mime, kAac);
            AMediaFormat_delete(f);
            const int64_t want = w.frames * 1000000 / w.sr, slack = (int64_t)4096 * 1000000 / rate;
            if (!mimeOk || ch != 2 || dur < 0 || std::llabs(dur - want) > slack) res = kExportCheckFailed;
        } else {
            res = kExportCheckFailed;
        }
        AMediaExtractor_delete(x);
    }
    if (res == kExportOk) progress.store(1.f);
    return res;
}

}  // namespace

int exportTake(const std::string& wavPath, int outFd, int format, std::atomic<float>& progress,
               const std::atomic<bool>& cancel) {
    progress.store(0.f);
    return format == kFormatM4a ? encodeM4a(wavPath.c_str(), outFd, progress, cancel)
                                : copyWav(wavPath.c_str(), outFd, progress, cancel);
}

}  // namespace sb
