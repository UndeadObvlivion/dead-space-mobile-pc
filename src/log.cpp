#include "log.h"

#include <chrono>
#include <cstdarg>
#include <cstdlib>
#include <mutex>
#include <string>

namespace logging {

bool g_verbose = false;
static std::FILE* g_file = nullptr;
static std::mutex g_lock;

void open_file(const char* path) { g_file = std::fopen(path, "w"); }

// Players post their logs: the home folder in a path (with the account's name in it) becomes "~".
static void hide_home(char* text) {
    static const std::string home = [] {
#ifdef _WIN32
        const char* h = std::getenv("USERPROFILE");
#else
        const char* h = std::getenv("HOME");
#endif
        std::string s = h ? h : "";
        while (!s.empty() && (s.back() == '/' || s.back() == '\\')) s.pop_back();
        return s.size() > 3 ? s : std::string();
    }();
    if (home.empty()) return;
    auto same = [](char a, char b) {
        auto norm = [](char c) { return c == '\\' ? '/' : c >= 'A' && c <= 'Z' ? char(c + 32) : c; };
        return norm(a) == norm(b);
    };
    char* out = text;
    for (const char* p = text; *p;) {
        size_t n = 0;
        while (n < home.size() && p[n] && same(p[n], home[n])) n++;
        if (n == home.size() && (p[n] == '/' || p[n] == '\\' || !p[n])) *out++ = '~', p += n;
        else *out++ = *p++;
    }
    *out = 0;
}

void write(char level, const char* fmt, ...) {
    using namespace std::chrono;
    static const auto t0 = steady_clock::now();
    double t = duration<double>(steady_clock::now() - t0).count();
    char buf[4096];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    hide_home(buf);
    std::lock_guard lk(g_lock);
    std::fprintf(stdout, "%9.3f %c %s\n", t, level, buf);
    if (level == 'E') std::fflush(stdout);
    if (g_file) {
        std::fprintf(g_file, "%9.3f %c %s\n", t, level, buf);
        std::fflush(g_file);
    }
}

}  // namespace logging
