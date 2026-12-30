#include "safe_file.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#include "log.h"

namespace fs = std::filesystem;

namespace safe_file {

namespace {

fs::path bak(const std::string& path) { return fs::path(path + ".bak"); }

bool read_all(const fs::path& p, std::vector<char>& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return !f.bad();
}

// on the disk, not only in the system's memory (a power cut otherwise leaves a file of zeros)
void flush_to_disk(const fs::path& p) {
#ifdef _WIN32
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    FlushFileBuffers(h);
    CloseHandle(h);
#else
    int fd = ::open(p.c_str(), O_RDONLY);
    if (fd < 0) return;
    ::fsync(fd);
    ::close(fd);
#endif
}

bool is_save(const std::vector<char>& d) { return d.size() > 8 && std::memcmp(d.data(), "SBIN", 4) == 0; }

}  // namespace

std::string temp_name(const std::string& path) { return path + ".new"; }

bool commit(const std::string& path) {
    const fs::path to(path), from(temp_name(path));
    std::error_code ec;
    std::vector<char> was, now;
    if (!read_all(from, now)) return false;
    const bool had = read_all(to, was);
    if (had && was == now) return fs::remove(from, ec), true;
    flush_to_disk(from);
    if (had && !was.empty()) fs::copy_file(to, bak(path), fs::copy_options::overwrite_existing, ec);
    fs::rename(from, to, ec);  // (replaces the old file in one step)
    if (ec) {                  // something has the old file open: write into it, as before
        ec.clear();
        fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            LOGW("could not write %s: %s", path.c_str(), ec.message().c_str());
            return false;  // (the new text stays beside it)
        }
        fs::remove(from, ec);
    }
    return true;
}

void discard(const std::string& path) {
    std::error_code ec;
    fs::remove(temp_name(path), ec);
    LOGW("%s could not be written completely (disk full?); the one before was kept", path.c_str());
}

void remove_backup(const std::string& path) {
    std::error_code ec;
    fs::remove(bak(path), ec);
}

void recover_saves(const std::string& dir) {
    std::error_code ec;
    std::vector<std::string> saves;
    for (auto& e : fs::directory_iterator(dir, ec))
        if (e.path().extension() == ".sb") saves.push_back(e.path().string());
    for (auto& s : saves) {
        std::vector<char> d;
        if (!read_all(s, d) || is_save(d)) continue;
        if (!read_all(bak(s), d) || !is_save(d)) continue;
        fs::copy_file(bak(s), s, fs::copy_options::overwrite_existing, ec);
        LOGW("%s was damaged; the copy before it was %s", s.c_str(), ec ? "not readable" : "brought back");
    }
}

}  // namespace safe_file
