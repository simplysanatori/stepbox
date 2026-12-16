#include "songs.h"

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace sb {
namespace songs {
namespace {

const char kMagic[] = "stepbox song 1\n";

bool validId(const std::string& id) {
    if (id.empty() || id.size() > 40) return false;
    for (char c : id)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '-')) return false;
    return true;
}

std::string pathOf(const std::string& dir, const std::string& id, const char* ext) { return dir + "/" + id + ext; }

bool slurp(const std::string& path, std::string& out) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    out.clear();
    char b[4096];
    ssize_t n;
    while ((n = ::read(fd, b, sizeof b)) > 0 || (n < 0 && errno == EINTR))
        if (n > 0) {
            out.append(b, (size_t)n);
            if (out.size() > (1 << 20)) break;  // no song is this big
        }
    ::close(fd);
    return n == 0;
}

bool parse(const std::string& text, std::string& name, int64_t& saved, std::string& state) {
    if (text.compare(0, sizeof kMagic - 1, kMagic) != 0) return false;
    size_t p = sizeof kMagic - 1, e = text.find('\n', p);
    if (e == std::string::npos || text.compare(p, 5, "name ") != 0) return false;
    name = text.substr(p + 5, e - p - 5);
    p = e + 1;
    e = text.find('\n', p);
    if (e == std::string::npos || text.compare(p, 6, "saved ") != 0) return false;
    saved = std::strtoll(text.c_str() + p + 6, nullptr, 10);
    state = text.substr(e + 1);
    return !name.empty() && state.compare(0, 8, "stepbox ") == 0;
}

// UTF-8 sequence length from its lead byte, 0 if it isn't one.
int seqLen(unsigned char c) {
    return c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
}

}  // namespace

std::string cleanName(const std::string& in) {
    std::string out;
    int chars = 0;
    for (size_t i = 0; i < in.size() && chars < 60;) {
        const unsigned char c = (unsigned char)in[i];
        int n = seqLen(c);
        if (n == 0 || i + n > in.size()) { i++; continue; }  // broken UTF-8: drop the byte
        bool ok = true;
        for (int k = 1; k < n; k++) ok = ok && ((unsigned char)in[i + k] >> 6) == 2;
        if (!ok) { i++; continue; }
        if (n == 1 && (c < 0x20 || c == 0x7f)) out += ' ';
        else out.append(in, i, (size_t)n);
        i += (size_t)n;
        chars++;
    }
    size_t a = out.find_first_not_of(' '), b = out.find_last_not_of(' ');
    return a == std::string::npos ? std::string() : out.substr(a, b - a + 1);
}

std::vector<Info> list(const std::string& dir) {
    std::vector<Info> out;
    DIR* d = ::opendir(dir.c_str());
    if (!d) return out;
    while (dirent* e = ::readdir(d)) {
        std::string f = e->d_name;
        if (f.size() > 4 && f.compare(f.size() - 4, 4, ".tmp") == 0) {
            ::unlink((dir + "/" + f).c_str());  // a save that never finished
            continue;
        }
        if (f.size() <= 5 || f.compare(f.size() - 5, 5, ".song") != 0) continue;
        Info i;
        i.id = f.substr(0, f.size() - 5);
        if (!validId(i.id)) continue;
        std::string text, state;
        i.ok = slurp(dir + "/" + f, text) && parse(text, i.name, i.saved, state);
        if (!i.ok) i.name.clear();
        out.push_back(i);
    }
    ::closedir(d);
    std::sort(out.begin(), out.end(), [](const Info& a, const Info& b) {
        return a.saved != b.saved ? a.saved > b.saved : a.id > b.id;
    });
    return out;
}

std::string newId(const std::string& dir, int64_t now) {
    for (int k = 0;; k++) {
        std::string id = std::to_string(now) + (k ? "-" + std::to_string(k) : "");
        if (::access(pathOf(dir, id, ".song").c_str(), F_OK) != 0) return id;
    }
}

bool write(const std::string& dir, const std::string& id, const std::string& name, int64_t saved,
           const std::string& state) {
    const std::string clean = cleanName(name);
    if (!validId(id) || clean.empty()) return false;
    std::string text = kMagic;
    text += "name " + clean + "\nsaved " + std::to_string(saved) + "\n" + state;
    const std::string tmp = pathOf(dir, id, ".tmp"), dst = pathOf(dir, id, ".song");
    int fd = ::open(tmp.c_str(), O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    const char* p = text.data();
    size_t n = text.size();
    bool ok = true;
    while (n > 0 && ok) {
        ssize_t k = ::write(fd, p, n);
        if (k < 0 && errno == EINTR) continue;
        ok = k > 0;
        if (ok) { p += k; n -= (size_t)k; }
    }
    ok = ok && ::fsync(fd) == 0;
    ok = ::close(fd) == 0 && ok;
    if (ok) ok = ::rename(tmp.c_str(), dst.c_str()) == 0;
    if (!ok) {
        ::unlink(tmp.c_str());
        return false;
    }
    int dfd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dfd >= 0) {
        ::fsync(dfd);
        ::close(dfd);
    }
    return true;
}

bool read(const std::string& dir, const std::string& id, std::string& name, int64_t& saved, std::string& state) {
    std::string text;
    return validId(id) && slurp(pathOf(dir, id, ".song"), text) && parse(text, name, saved, state);
}

bool rename(const std::string& dir, const std::string& id, const std::string& name) {
    std::string old, state;
    int64_t saved;
    return read(dir, id, old, saved, state) && write(dir, id, name, saved, state);
}

bool remove(const std::string& dir, const std::string& id) {
    return validId(id) && ::unlink(pathOf(dir, id, ".song").c_str()) == 0;
}

}  // namespace songs
}  // namespace sb
