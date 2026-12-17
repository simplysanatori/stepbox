// Android shell: AAudio output stream and the JNI surface for dev.sana.stepbox.Engine.
#include <aaudio/AAudio.h>
#include <android/log.h>
#include <jni.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <unistd.h>
#include <mutex>
#include <string>
#include <thread>

#include "engine.h"
#include "export.h"
#include "recorder.h"
#include "songs.h"

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "stepbox", __VA_ARGS__)

namespace {

sb::Engine g_eng;
sb::Recorder g_rec;         // its ring is allocated here, once
std::mutex g_mu;            // guards everything below, and the recorder's UI side
AAudioStream* g_stream = nullptr;
bool g_wanted = false;      // the app is in front and wants sound
uintptr_t g_gen = 0;        // counts opened streams; tells a stale error from a current one
int g_sr = 48000;           // rate of the current stream

void openLocked(bool fresh);

aaudio_data_callback_result_t onData(AAudioStream*, void*, void* data, int32_t frames) {
    float* out = static_cast<float*>(data);
    g_eng.render(out, frames);
    g_rec.process(out, frames, g_eng.blockPlaying(), g_eng.blockStarted(), g_sr);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

void closeLocked() {
    if (!g_stream) return;
    AAudioStream_requestStop(g_stream);
    AAudioStream_close(g_stream);
    g_stream = nullptr;
    // A take can't go on without its stream (app left, device changed): finish what was captured.
    // An armed recorder that hasn't started waits for the next stream.
    const int ph = g_rec.state();
    if (ph == sb::Recorder::kRecording || ph == sb::Recorder::kTail) g_rec.endNow();
}

// The output device went away (headphones unplugged, Bluetooth dropped). AAudio
// wants the reopen off its own thread. If the app has since stopped or opened a
// newer stream, this error is stale and must not touch it.
void onError(AAudioStream*, void* user, aaudio_result_t err) {
    const uintptr_t gen = reinterpret_cast<uintptr_t>(user);
    LOGI("stream %u error %d", (unsigned)gen, err);
    std::thread([gen] {
        std::lock_guard<std::mutex> lock(g_mu);
        if (gen != g_gen || !g_stream) return;
        closeLocked();
        if (g_wanted) openLocked(false);  // keeps held notes and the play position
    }).detach();
}

void openLocked(bool fresh) {
    AAudioStreamBuilder* b = nullptr;
    if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return;
    const uintptr_t gen = g_gen + 1;
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setChannelCount(b, 2);
    AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSharingMode(b, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_MEDIA);
    AAudioStreamBuilder_setContentType(b, AAUDIO_CONTENT_TYPE_MUSIC);
    AAudioStreamBuilder_setDataCallback(b, onData, nullptr);
    AAudioStreamBuilder_setErrorCallback(b, onError, reinterpret_cast<void*>(gen));
    aaudio_result_t r = AAudioStreamBuilder_openStream(b, &g_stream);
    AAudioStreamBuilder_delete(b);
    if (r != AAUDIO_OK || !g_stream) {
        LOGI("open failed %d", r);
        g_stream = nullptr;
        return;
    }
    if (AAudioStream_getChannelCount(g_stream) != 2 || AAudioStream_getFormat(g_stream) != AAUDIO_FORMAT_PCM_FLOAT) {
        LOGI("unexpected stream format");
        AAudioStream_close(g_stream);
        g_stream = nullptr;
        return;
    }
    g_gen = gen;
    g_sr = AAudioStream_getSampleRate(g_stream);
    g_eng.prepare((float)AAudioStream_getSampleRate(g_stream), fresh);
    AAudioStream_setBufferSizeInFrames(g_stream, AAudioStream_getFramesPerBurst(g_stream) * 2);
    r = AAudioStream_requestStart(g_stream);
    LOGI("stream %u: %d Hz burst %d start %d", (unsigned)gen, AAudioStream_getSampleRate(g_stream),
         AAudioStream_getFramesPerBurst(g_stream), r);
}

std::string fromJava(JNIEnv* env, jstring s) {
    if (!s) return {};
    const char* c = env->GetStringUTFChars(s, nullptr);
    if (!c) return {};
    std::string out(c);
    env->ReleaseStringUTFChars(s, c);
    return out;
}

inline bool okTrack(int t) { return t >= 0 && t < sb::kTracks; }

}  // namespace

#define JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_dev_sana_stepbox_Engine_##name

JNI(void, start)(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_wanted = true;
    if (!g_stream) openLocked(true);
}

JNI(void, stop)(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_wanted = false;
    closeLocked();
    g_rec.endNow();  // leaving the app also disarms
    g_eng.curStep.store(-1);  // render() no longer runs to reset it
}

JNI(void, setPlaying)(JNIEnv*, jclass, jboolean p) { g_eng.playing.store(p); }
JNI(jboolean, isPlaying)(JNIEnv*, jclass) { return g_eng.playing.load(); }
JNI(void, setBpm)(JNIEnv*, jclass, jfloat b) { g_eng.setBpm(b); }
JNI(jfloat, getBpm)(JNIEnv*, jclass) { return g_eng.bpm.load(); }
JNI(void, setSwing)(JNIEnv*, jclass, jfloat s) { g_eng.setSwing(s); }
JNI(jfloat, getSwing)(JNIEnv*, jclass) { return g_eng.swing.load(); }
JNI(jint, curStep)(JNIEnv*, jclass) { return g_eng.curStep.load(); }

JNI(jint, getStep)(JNIEnv*, jclass, jint t, jint s) { return g_eng.getStep(t, s); }
JNI(void, clearTrack)(JNIEnv*, jclass, jint t) { g_eng.clearTrack(t); }
JNI(void, setStepIn)(JNIEnv*, jclass, jint p, jint t, jint s, jint v) { g_eng.setStepIn(p, t, s, v); }
JNI(void, toggleStepIn)(JNIEnv*, jclass, jint p, jint t, jint s, jint key) { g_eng.toggleStepIn(p, t, s, key); }
JNI(void, copyPattern)(JNIEnv*, jclass, jint from, jint to) { g_eng.copyPattern(from, to); }
JNI(void, setChain)(JNIEnv*, jclass, jboolean on) { g_eng.chain.store(on); }
JNI(jboolean, getChain)(JNIEnv*, jclass) { return g_eng.chain.load(); }
JNI(void, setBari)(JNIEnv*, jclass, jboolean on) { g_eng.bari.store(on); }
JNI(jboolean, getBari)(JNIEnv*, jclass) { return g_eng.bari.load(); }
JNI(void, setPattern)(JNIEnv*, jclass, jint p) { g_eng.setPattern(p); }
JNI(jint, getPattern)(JNIEnv*, jclass) { return g_eng.pattern.load(); }
JNI(jboolean, patternEmpty)(JNIEnv*, jclass, jint p) { return g_eng.patternEmpty(p); }
JNI(void, loadStarter)(JNIEnv*, jclass, jint p) { g_eng.loadStarter(p); }
JNI(void, resetSounds)(JNIEnv*, jclass) { g_eng.resetSounds(); }
JNI(void, snapshot)(JNIEnv*, jclass) { g_eng.snapshot(); }
JNI(jboolean, undo)(JNIEnv*, jclass) { return g_eng.undo(); }
JNI(jboolean, canUndo)(JNIEnv*, jclass) { return g_eng.canUndo(); }

JNI(void, setParam)(JNIEnv*, jclass, jint t, jint i, jfloat v) { g_eng.setParam(t, i, v); }
JNI(jfloat, getParam)(JNIEnv*, jclass, jint t, jint i) {
    return okTrack(t) && i >= 0 && i < sb::kParams ? g_eng.params[t][i].load() : 0;
}
JNI(void, setMute)(JNIEnv*, jclass, jint t, jboolean m) {
    if (okTrack(t)) g_eng.mute[t].store(m);
}
JNI(jboolean, getMute)(JNIEnv*, jclass, jint t) { return okTrack(t) && g_eng.mute[t].load(); }
JNI(void, setFx)(JNIEnv*, jclass, jint i, jboolean on) {
    if (i >= 0 && i < sb::kFx) g_eng.fx[i].store(on);
}
JNI(jboolean, getFx)(JNIEnv*, jclass, jint i) { return i >= 0 && i < sb::kFx && g_eng.fx[i].load(); }
JNI(void, noteOn)(JNIEnv*, jclass, jint t, jint key, jboolean record) { g_eng.noteOn(t, key, record); }
JNI(void, noteOff)(JNIEnv*, jclass, jint t) { g_eng.noteOff(t); }
JNI(void, allNotesOff)(JNIEnv*, jclass) { g_eng.allNotesOff(); }

JNI(void, setTrack)(JNIEnv*, jclass, jint t) {
    if (okTrack(t)) g_eng.selTrack.store(t);
}
JNI(jint, getTrack)(JNIEnv*, jclass) { return g_eng.selTrack.load(); }
JNI(jint, lastKey)(JNIEnv*, jclass, jint t) { return okTrack(t) ? g_eng.lastKey[t].load() : 12; }

JNI(jstring, saveState)(JNIEnv* env, jclass) { return env->NewStringUTF(g_eng.saveState().c_str()); }
JNI(jboolean, loadState)(JNIEnv* env, jclass, jstring s) { return g_eng.loadState(fromJava(env, s)); }

// ---- audio recording ----

JNI(jboolean, recArm)(JNIEnv* env, jclass, jstring path) {
    std::lock_guard<std::mutex> lock(g_mu);
    return g_rec.arm(fromJava(env, path));
}

JNI(void, recStop)(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_stream) g_rec.requestStop();
    else g_rec.endNow();
}

JNI(jint, recState)(JNIEnv*, jclass) { return g_rec.busy() ? (jint)g_rec.state() : 0; }
JNI(jfloat, recSeconds)(JNIEnv*, jclass) {
    int sr = g_rec.sampleRate();
    return sr > 0 ? (jfloat)((double)g_rec.captured() / sr) : 0.f;
}

// {end, frames, sample rate} once the take's file is finished, else null.
JNI(jlongArray, recCollect)(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lock(g_mu);
    sb::Recorder::Result r;
    if (!g_rec.collect(r)) return nullptr;
    jlong v[3] = {r.end, r.frames, r.sampleRate};
    jlongArray a = env->NewLongArray(3);
    if (a) env->SetLongArrayRegion(a, 0, 3, v);
    return a;
}

JNI(jlong, wavRepair)(JNIEnv* env, jclass, jstring path) { return sb::Recorder::repair(fromJava(env, path), nullptr); }

// ---- exporting a take ----

namespace {
std::mutex g_exMu;
std::thread g_exThread;
std::atomic<float> g_exProgress{0};
std::atomic<bool> g_exCancel{false};
std::atomic<int> g_exResult{-1};
}  // namespace

JNI(jboolean, exportStart)(JNIEnv* env, jclass, jstring path, jint fd, jint format) {
    std::lock_guard<std::mutex> lock(g_exMu);
    if (g_exThread.joinable()) {
        ::close(fd);
        return false;
    }
    g_exCancel.store(false);
    g_exResult.store(-1);
    g_exProgress.store(0);
    g_exThread = std::thread([p = fromJava(env, path), fd, format] {
        int r = sb::exportTake(p, fd, format, g_exProgress, g_exCancel);
        ::close(fd);
        g_exResult.store(r);
    });
    return true;
}

JNI(jfloat, exportProgress)(JNIEnv*, jclass) { return g_exProgress.load(); }
JNI(void, exportCancel)(JNIEnv*, jclass) { g_exCancel.store(true); }

// -1 while running (or idle), else the result; joins the worker.
JNI(jint, exportResult)(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lock(g_exMu);
    int r = g_exResult.load();
    if (r < 0 || !g_exThread.joinable()) return -1;
    g_exThread.join();
    g_exResult.store(-1);
    return r;
}

// ---- saved songs. Names travel as UTF-8 bytes: JNI's modified UTF-8 can't carry emoji. ----

namespace {
std::string bytes(JNIEnv* env, jbyteArray a) {
    if (!a) return {};
    jsize n = env->GetArrayLength(a);
    std::string s((size_t)n, '\0');
    env->GetByteArrayRegion(a, 0, n, reinterpret_cast<jbyte*>(&s[0]));
    return s;
}
jbyteArray toBytes(JNIEnv* env, const std::string& s) {
    jbyteArray a = env->NewByteArray((jsize)s.size());
    if (a) env->SetByteArrayRegion(a, 0, (jsize)s.size(), reinterpret_cast<const jbyte*>(s.data()));
    return a;
}
}  // namespace

// One line per song: id, tab, saved ms, tab, name ("" if unreadable).
JNI(jbyteArray, songList)(JNIEnv* env, jclass, jstring dir) {
    std::string out;
    for (const auto& i : sb::songs::list(fromJava(env, dir)))
        out += i.id + "\t" + std::to_string(i.ok ? i.saved : 0) + "\t" + i.name + "\n";
    return toBytes(env, out);
}

JNI(jbyteArray, songClean)(JNIEnv* env, jclass, jbyteArray name) { return toBytes(env, sb::songs::cleanName(bytes(env, name))); }

// Saves the song on screen. id null: a new song. Returns the id, or null if it failed.
JNI(jstring, songSave)(JNIEnv* env, jclass, jstring dir, jstring id, jbyteArray name, jlong now) {
    const std::string d = fromJava(env, dir);
    std::string i = id ? fromJava(env, id) : sb::songs::newId(d, now);
    if (!sb::songs::write(d, i, bytes(env, name), now, g_eng.saveState())) return nullptr;
    return env->NewStringUTF(i.c_str());
}

// Loads a saved song over the one on screen. The caller has stopped the loop.
JNI(jboolean, songOpen)(JNIEnv* env, jclass, jstring dir, jstring id) {
    std::string name, state;
    int64_t saved;
    if (!sb::songs::read(fromJava(env, dir), fromJava(env, id), name, saved, state)) return false;
    g_eng.allNotesOff();
    for (int i = 0; i < sb::kFx; i++) g_eng.fx[i].store(false);
    return g_eng.loadState(state);  // also clears undo
}

JNI(jboolean, songRename)(JNIEnv* env, jclass, jstring dir, jstring id, jbyteArray name) {
    return sb::songs::rename(fromJava(env, dir), fromJava(env, id), bytes(env, name));
}
JNI(jboolean, songDelete)(JNIEnv* env, jclass, jstring dir, jstring id) {
    return sb::songs::remove(fromJava(env, dir), fromJava(env, id));
}
JNI(jlong, songDigest)(JNIEnv*, jclass) { return (jlong)g_eng.digest(); }
JNI(jlong, defaultDigest)(JNIEnv*, jclass) { return (jlong)sb::Engine::defaultDigest(); }

// One line for `dumpsys activity`: stream count and what is held, to check rotations.
JNI(jstring, debugState)(JNIEnv* env, jclass) {
    unsigned gen;
    bool open;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        gen = (unsigned)g_gen;
        open = g_stream != nullptr;
    }
    char b[240];
    std::snprintf(b, sizeof b, "streams=%u open=%d playing=%d step=%d pattern=%d held=%d fx=%d%d%d rec=%d recFrames=%lld chain=%d bari=%d",
                  gen, open, (int)g_eng.playing.load(), g_eng.curStep.load(), g_eng.pattern.load(), g_eng.heldVoices(),
                  (int)g_eng.fx[0].load(), (int)g_eng.fx[1].load(), (int)g_eng.fx[2].load(),
                  g_rec.busy() ? (int)g_rec.state() : 0, (long long)g_rec.captured(),
                  (int)g_eng.chain.load(), (int)g_eng.bari.load());
    return env->NewStringUTF(b);
}
