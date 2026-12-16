// Saved songs: one file per song in a folder, each written to a temporary file and
// renamed over the old one, so a crash mid-save can't damage any other song.
// File: "stepbox song 1", "name <utf-8>", "saved <unix ms>", then the engine state text.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace sb {
namespace songs {

struct Info {
    std::string id;    // file name without ".song"
    std::string name;  // empty if the file is unreadable
    int64_t saved = 0;
    bool ok = false;
};

std::string cleanName(const std::string& name);  // no control characters, trimmed, at most 60 characters
std::vector<Info> list(const std::string& dir);   // newest first; removes stale temporary files
std::string newId(const std::string& dir, int64_t now);
bool write(const std::string& dir, const std::string& id, const std::string& name, int64_t saved,
           const std::string& state);
bool read(const std::string& dir, const std::string& id, std::string& name, int64_t& saved, std::string& state);
bool rename(const std::string& dir, const std::string& id, const std::string& name);
bool remove(const std::string& dir, const std::string& id);

}  // namespace songs
}  // namespace sb
