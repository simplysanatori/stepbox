// Song state as text, for the app's saved preferences.
// Version 2 (0.01) is line based. Version 1 (0.1) was one comma list with a
// single pattern; it loads into pattern A. Bad numbers fall back to defaults,
// out of range values are clamped, so one damaged field doesn't lose the song.
// 0.02 added tracks, patterns, chain and bari to version 2: 0.01 songs load with
// the new parts empty, and 0.01 ignores what it doesn't know.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "engine.h"

namespace sb {
namespace {

const char kDigits[] = "0123456789abcdefghijklmno";  // key 0..24

struct Song {
    float bpm = 112.f, swing = 50.f;
    bool chain = false, bari = false;
    int pattern = 0, track = kBass;
    bool mute[kTracks] = {};
    int key[kTracks];
    float param[kTracks][kParams];
    uint8_t steps[kPatterns][kTracks][kSteps] = {};
};

bool num(const char* s, float& out) {
    char* end = nullptr;
    float v = std::strtof(s, &end);
    if (end == s || !std::isfinite(v)) return false;
    out = v;
    return true;
}

float clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

// Splits s on any of the separator characters, in place.
int split(char* s, const char* seps, char** out, int max) {
    int n = 0;
    for (char* p = std::strtok(s, seps); p && n < max; p = std::strtok(nullptr, seps)) out[n++] = p;
    return n;
}

bool loadV1(std::string text, Song& g) {
    constexpr int kOld = 8;  // tracks in 0.1
    constexpr int kFields = 1 + kOld * (1 + kParams + kSteps);
    if (std::count(text.begin(), text.end(), ',') != kFields - 1) return false;
    char* f[kFields];
    // strtok would merge empty fields, so check the count again
    if (split(&text[0], ",", f, kFields) != kFields) return false;
    int k = 0;
    float v;
    if (num(f[k++], v)) g.bpm = v;
    for (int t = 0; t < kOld; t++) {
        g.mute[t] = std::strcmp(f[k++], "1") == 0;
        for (int p = 0; p < kParams; p++)
            if (num(f[k++], v)) g.param[t][p] = v;
        for (int s = 0; s < kSteps; s++) {
            int x = num(f[k++], v) ? (int)v : 0;
            g.steps[0][t][s] = (uint8_t)(x >= 0 && x <= kKeys ? x : 0);
        }
    }
    return true;
}

bool loadV2(std::string text, Song& g) {
    char* lines[64];
    int n = split(&text[0], "\n", lines, 64);
    if (n < 1 || std::strcmp(lines[0], "stepbox 2") != 0) return false;
    for (int i = 1; i < n; i++) {
        char* w[kTracks + 1];
        int m = split(lines[i], " ", w, kTracks + 1);
        if (m < 2) continue;
        float v;
        const char* name = w[0];
        if (!std::strcmp(name, "bpm")) {
            if (num(w[1], v)) g.bpm = v;
        } else if (!std::strcmp(name, "swing")) {
            if (num(w[1], v)) g.swing = v;
        } else if (!std::strcmp(name, "chain")) {
            g.chain = std::strcmp(w[1], "1") == 0;
        } else if (!std::strcmp(name, "bari")) {
            g.bari = std::strcmp(w[1], "1") == 0;
        } else if (!std::strcmp(name, "pattern")) {
            if (num(w[1], v) && v >= 0 && v < kPatterns) g.pattern = (int)v;
        } else if (!std::strcmp(name, "track")) {
            if (num(w[1], v) && v >= 0 && v < kTracks) g.track = (int)v;
        } else if (!std::strcmp(name, "mute") || !std::strcmp(name, "keys")) {
            for (int t = 0; t < kTracks && t + 1 < m; t++) {
                if (name[0] == 'm') g.mute[t] = std::strcmp(w[t + 1], "1") == 0;
                else if (num(w[t + 1], v) && v >= 0 && v < kKeys) g.key[t] = (int)v;
            }
        } else if (!std::strcmp(name, "tone") || !std::strcmp(name, "decay") || !std::strcmp(name, "level")) {
            int p = name[0] == 't' ? kTone : name[0] == 'd' ? kDecay : kLevel;
            for (int t = 0; t < kTracks && t + 1 < m; t++)
                if (num(w[t + 1], v)) g.param[t][p] = v;
        } else if (name[1] == 0 && name[0] >= 'A' && name[0] < 'A' + kPatterns) {
            int p = name[0] - 'A';
            for (int t = 0; t < kTracks && t + 1 < m; t++)
                for (int s = 0; s < kSteps && w[t + 1][s]; s++) {
                    const char* d = std::strchr(kDigits, w[t + 1][s]);
                    g.steps[p][t][s] = (uint8_t)(d && *d ? d - kDigits + 1 : 0);
                }
        }
    }
    return true;
}

}  // namespace

std::string Engine::saveState() const {
    std::string o = "stepbox 2\n";
    char b[96];
    std::snprintf(b, sizeof b, "bpm %.2f\nswing %.2f\npattern %d\ntrack %d\nchain %d\nbari %d\n", bpm.load(), swing.load(),
                  pattern.load(), selTrack.load(), (int)chain.load(), (int)bari.load());
    o += b;
    o += "mute";
    for (int t = 0; t < kTracks; t++) o += mute[t].load() ? " 1" : " 0";
    o += "\nkeys";
    for (int t = 0; t < kTracks; t++) o += " " + std::to_string(lastKey[t].load());
    static const char* names[kParams] = {"tone", "decay", "level"};
    for (int p = 0; p < kParams; p++) {
        o += "\n";
        o += names[p];
        for (int t = 0; t < kTracks; t++) {
            std::snprintf(b, sizeof b, " %.4f", params[t][p].load());
            o += b;
        }
    }
    for (int p = 0; p < kPatterns; p++) {
        o += "\n";
        o += (char)('A' + p);
        for (int t = 0; t < kTracks; t++) {
            o += ' ';
            for (int s = 0; s < kSteps; s++) {
                int v = steps[p][t][s].load();
                o += v ? kDigits[v - 1] : '.';
            }
        }
    }
    o += "\n";
    return o;
}

bool Engine::loadState(const std::string& text) {
    Song g;
    for (int t = 0; t < kTracks; t++) {
        g.key[t] = 12;
        for (int p = 0; p < kParams; p++) g.param[t][p] = defaultParam(t, p)  /* not the song on screen's */;
    }
    if (text.empty() || !(text.compare(0, 8, "stepbox ") == 0 ? loadV2(text, g) : loadV1(text, g))) return false;

    setBpm(g.bpm);
    setSwing(g.swing);
    pattern.store(g.pattern);
    chain.store(g.chain);
    bari.store(g.bari);
    selTrack.store(g.track);
    for (int t = 0; t < kTracks; t++) {
        mute[t].store(g.mute[t]);
        lastKey[t].store(g.key[t]);
        for (int p = 0; p < kParams; p++) setParam(t, p, clamp(g.param[t][p], 0.f, 1.f));
    }
    for (int p = 0; p < kPatterns; p++)
        for (int t = 0; t < kTracks; t++)
            for (int s = 0; s < kSteps; s++) steps[p][t][s].store(g.steps[p][t][s]);
    undo_.clear();
    return true;
}

uint64_t Engine::digest() const {
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](uint64_t v) {
        for (int i = 0; i < 8; i++) {
            h ^= (v >> (i * 8)) & 255;
            h *= 1099511628211ull;
        }
    };
    mix((uint64_t)std::lround(bpm.load() * 100));
    mix((uint64_t)std::lround(swing.load() * 100));
    // The 0.01 tracks and patterns first, then only what differs from empty, so a
    // song saved in 0.01 still counts as saved after the update.
    constexpr int kOldTracks = 8, kOldPatterns = 4;
    for (int t = 0; t < kOldTracks; t++) {
        mix(mute[t].load());
        for (int p = 0; p < kParams; p++) mix((uint64_t)std::lround(params[t][p].load() * 10000));
    }
    for (int p = 0; p < kOldPatterns; p++)
        for (int t = 0; t < kOldTracks; t++)
            for (int s = 0; s < kSteps; s++) mix(steps[p][t][s].load());
    auto extra = [&](uint64_t id, uint64_t v) { mix(id << 32 | v); };
    if (chain.load()) extra(1, 1);
    if (bari.load()) extra(2, 1);
    for (int t = kOldTracks; t < kTracks; t++) {
        if (mute[t].load()) extra(100 + t, 1);
        for (int p = 0; p < kParams; p++) {
            long v = std::lround(params[t][p].load() * 10000);
            if (v != std::lround(defaultParam(t, p) * 10000)) extra(200 + t * kParams + p, (uint64_t)v);
        }
    }
    for (int p = 0; p < kPatterns; p++)
        for (int t = 0; t < kTracks; t++)
            for (int s = 0; s < kSteps; s++)
                if (int v = p < kOldPatterns && t < kOldTracks ? 0 : steps[p][t][s].load())
                    extra(1000 + (p * kTracks + t) * kSteps + s, (uint64_t)v);
    return h;
}

uint64_t Engine::defaultDigest() {
    static const uint64_t d = Engine().digest();
    return d;
}

}  // namespace sb
