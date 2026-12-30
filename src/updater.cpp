#include "updater.h"

#include "log.h"
#include "settings.h"
#include "version.h"

#ifndef _WIN32

namespace updater {
void start(const Options&) {}
std::string prompt() { return {}; }
void answer(bool) {}
bool frame() { return false; }
}  // namespace updater

#else

#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <vector>
#include <thread>

namespace fs = std::filesystem;

namespace updater {

namespace {

const char* kLatest = "https://api.github.com/repos/UndeadObvlivion/dead-space-mobile-pc/releases/latest";
const char* kDownloads = "https://github.com/UndeadObvlivion/dead-space-mobile-pc/releases/download/";  // nothing else is run
const char* kAsset = "DeadSpaceMobilePCPort-Setup.exe";
constexpr unsigned long long kMaxSetup = 300ull << 20;

enum State { IDLE, AVAILABLE, DOWNLOADING, READY, FAILED, DISMISSED };
std::atomic<int> g_state{IDLE};
std::atomic<unsigned long long> g_done{0};
std::atomic<bool> g_cancel{false};

struct Release {
    std::string version, url, sha256;
    unsigned long long size = 0;
} g_release;          // written before g_state becomes AVAILABLE
std::string g_error;  // written before g_state becomes FAILED
fs::path g_setup;     // written before g_state becomes READY
Options g_opt;

std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

// ---- web
struct Handle {
    HINTERNET h;
    ~Handle() {
        if (h) WinHttpCloseHandle(h);
    }
    operator HINTERNET() const { return h; }
};
// GET; the body goes to `sink` piece by piece (false stops). Redirects are followed, but never from https to http.
bool get(const std::string& url, const std::function<bool(const char*, DWORD)>& sink) {
    const std::wstring u = wide(url);
    wchar_t host[256], path[2048];
    URL_COMPONENTS c{};
    c.dwStructSize = sizeof c;
    c.lpszHostName = host, c.dwHostNameLength = 256;
    c.lpszUrlPath = path, c.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(u.c_str(), 0, 0, &c)) return false;
    Handle session{WinHttpOpen(L"DeadSpaceMobilePC-updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session) return false;
    WinHttpSetTimeouts(session, 8000, 8000, 8000, 15000);
    Handle con{WinHttpConnect(session, host, c.nPort, 0)};
    if (!con) return false;
    Handle req{WinHttpOpenRequest(con, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                  c.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)};
    if (!req || !WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(req, nullptr))
        return false;
    DWORD code = 0, len = sizeof code;
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &len, WINHTTP_NO_HEADER_INDEX);
    if (code != 200) {
        LOGI("update: the server answered %lu", code);
        return false;
    }
    std::vector<char> buf(64 << 10);
    for (;;) {
        DWORD n = 0;
        if (!WinHttpReadData(req, buf.data(), DWORD(buf.size()), &n)) return false;
        if (!n) return true;
        if (!sink(buf.data(), n)) return false;
    }
}

// ---- JSON: calls `value(path, text)` for every string and number, `end(path)` after every object; a path is
// like "assets[].name". False when the text is not well formed.
struct Json {
    const std::string& s;
    std::function<void(const std::string&, const std::string&)> value;
    std::function<void(const std::string&)> end;
    size_t p = 0;

    void space() { while (p < s.size() && std::isspace(static_cast<unsigned char>(s[p]))) p++; }
    bool take(char c) { return space(), p < s.size() && s[p] == c && ++p; }
    bool string(std::string& out) {
        if (!take('"')) return false;
        for (out.clear(); p < s.size(); p++) {
            if (s[p] == '"') return ++p, true;
            if (s[p] == '\\' && ++p < s.size()) {
                if (s[p] == 'u') p += 4, out += '?';  // (nothing read here has one)
                else out += s[p] == 'n' ? '\n' : s[p];
            } else out += s[p];
        }
        return false;
    }
    bool parse(const std::string& path, int depth = 0) {
        if (depth > 32) return false;
        space();
        std::string t;
        if (p < s.size() && s[p] == '"') return string(t) && (value(path, t), true);
        if (take('{')) {
            if (!take('}')) do {
                if (!string(t) || !take(':') || !parse(path.empty() ? t : path + "." + t, depth + 1)) return false;
            } while (take(','));
            else return true;
            return take('}') && (end(path), true);
        }
        if (take('[')) {
            if (take(']')) return true;
            do {
                if (!parse(path + "[]", depth + 1)) return false;
            } while (take(','));
            return take(']');
        }
        while (p < s.size() && !std::strchr(",]} \r\n\t", s[p])) t += s[p++];
        return !t.empty() && (value(path, t), true);
    }
};

// "v1.2.3" -> three numbers; false when it is something else
bool version(const std::string& s, int v[3]) {
    char extra;
    v[0] = v[1] = v[2] = 0;
    return std::sscanf(s.c_str() + (s[0] == 'v'), "%d.%d.%d%c", &v[0], &v[1], &v[2], &extra) == 3 ||
           std::sscanf(s.c_str() + (s[0] == 'v'), "%d.%d%c", &v[0], &v[1], &extra) == 2;
}

void check() {
    const bool test = !g_opt.test_url.empty();
    std::string body;
    if (!get(test ? g_opt.test_url : kLatest, [&](const char* d, DWORD n) { return body.append(d, n), body.size() < (4u << 20); })) {
        LOGI("update: could not ask for the latest release");
        return;
    }
    Release r, a;
    std::string name, digest;
    Json j{body,
           [&](const std::string& k, const std::string& v) {
               if (k == "tag_name") r.version = v;
               else if (k == "assets[].name") name = v;
               else if (k == "assets[].browser_download_url") a.url = v;
               else if (k == "assets[].size") a.size = std::strtoull(v.c_str(), nullptr, 10);
               else if (k == "assets[].digest") digest = v;
           },
           [&](const std::string& k) {
               if (k != "assets[]") return;
               if (name == kAsset) r.url = a.url, r.size = a.size, r.sha256 = digest.rfind("sha256:", 0) == 0 ? digest.substr(7) : "";
               name.clear(), digest.clear(), a = {};
           }};
    int now[3], latest[3];
    if (!j.parse("") || !version(r.version, latest) || !version(PORT_VERSION, now)) return LOGW("update: no usable answer about the latest release");
    LOGI("update: this is version %s, the latest release is %s", PORT_VERSION, r.version.c_str());
    if (!std::lexicographical_compare(now, now + 3, latest, latest + 3)) return;
    const std::string from = test ? g_opt.test_url.substr(0, g_opt.test_url.rfind('/') + 1) : kDownloads;
    if (r.url.rfind(from, 0) != 0 || r.sha256.size() != 64 || !r.size || r.size > kMaxSetup)
        return LOGW("update: the release has no installer this version can check and use");
    if (r.version[0] == 'v') r.version.erase(0, 1);
    g_release = r;
    g_state = AVAILABLE;
}

// ---- download
struct Sha256 {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok;
    Sha256() { ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 && BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) >= 0; }
    ~Sha256() {
        if (hash) BCryptDestroyHash(hash);
        if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    }
    void add(const char* d, DWORD n) { ok = ok && BCryptHashData(hash, PUCHAR(d), n, 0) >= 0; }
    std::string hex() {
        unsigned char d[32];
        if (!ok || BCryptFinishHash(hash, d, sizeof d, 0) < 0) return "";
        char t[65];
        for (int i = 0; i < 32; i++) std::snprintf(t + 2 * i, 3, "%02x", d[i]);
        return t;
    }
};

fs::path temp_folder() { return fs::temp_directory_path() / L"DeadSpaceMobilePC-update"; }

void fail(const std::string& why) {
    LOGW("update: %s", why.c_str());
    g_error = why;
    g_state = g_cancel ? DISMISSED : FAILED;
}

void download() {
    std::error_code ec;
    const fs::path dir = temp_folder(), file = dir / wide(kAsset);
    fs::create_directories(dir, ec);
    std::FILE* f = _wfopen(file.c_str(), L"wb");
    if (!f) return fail("The download could not be saved.");
    Sha256 sha;
    const bool got = get(g_release.url, [&](const char* d, DWORD n) {
        sha.add(d, n);
        g_done += n;
        return !g_cancel && g_done <= g_release.size && std::fwrite(d, 1, n, f) == n;
    });
    const bool written = std::fclose(f) == 0;
    std::string want = g_release.sha256;
    for (char& c : want) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (!got || !written || g_done != g_release.size) {
        fs::remove(file, ec);
        return fail("The download did not finish.");
    }
    if (sha.hex() != want) {
        fs::remove(file, ec);
        return fail("The download was damaged and has been deleted.");
    }
    LOGI("update: downloaded and checked %llu bytes", g_release.size);
    // the saves, as they are now (the update does not touch them; this is for safety)
    const fs::path backup = fs::path(wide(g_opt.dir)) / L"userdata_backup" / wide("before-" + g_release.version);
    fs::create_directories(backup, ec);
    fs::copy(fs::path(wide(g_opt.data)), backup, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    if (ec) return fail("Your saved games could not be backed up, so nothing was changed.");
    g_setup = file;
    g_state = READY;
}

// One argument, quoted so that CommandLineToArgvW gives it back unchanged.
std::wstring quoted(const std::wstring& a) {
    std::wstring o = L"\"";
    size_t slashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') slashes++;
        else {
            if (c == L'"') o.append(slashes + 1, L'\\');
            slashes = 0;
        }
        o += c;
    }
    return o.append(slashes, L'\\') + L"\"";
}

// Setup.exe /update PID FOLDER [ARGS...]: waits for this process to end, swaps the program, starts it again.
bool launch_setup() {
    std::string dir = g_opt.dir;
    while (dir.size() > 3 && (dir.back() == '\\' || dir.back() == '/')) dir.pop_back();
    std::wstring cmd = quoted(g_setup.wstring()) + L" /update " + std::to_wstring(GetCurrentProcessId()) + L" " + quoted(wide(dir));
    int argc = 0;  // the options this run was started with, for the restart
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; argv && i < argc; i++) cmd += L" " + quoted(argv[i]);
    LocalFree(argv);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(g_setup.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, temp_folder().c_str(), &si, &pi)) {
        fail("The installer could not be started (error " + std::to_string(GetLastError()) + "). Antivirus software may have blocked it.");
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    LOGI("update: installing %s", g_release.version.c_str());
    return true;
}

}  // namespace

void start(const Options& o) {
    g_opt = o;
    std::error_code ec;
    fs::remove(temp_folder() / wide(kAsset), ec);  // (the installer of the last update)
    fs::remove(temp_folder(), ec);
    std::thread(check).detach();
}

void answer(bool yes) {
    const int s = g_state;
    if (s == AVAILABLE && yes) {
        g_done = 0;
        g_state = DOWNLOADING;
        std::thread(download).detach();
    } else if (s == AVAILABLE || s == FAILED) {
        g_state = DISMISSED;
    } else if (s == DOWNLOADING && !yes) {
        g_cancel = true;
    }
}

std::string prompt() {
    char t[200];
    switch (g_state) {
    case AVAILABLE:
        return "Version " + g_release.version + " is out (you have " PORT_VERSION ").\r\nUpdate now? The game restarts and\r\nyour saved games are kept.";
    case DOWNLOADING: case READY:
        std::snprintf(t, sizeof t, "Downloading version %s\r\n%d%%", g_release.version.c_str(), int(100 * std::min(1.0, double(g_done) / double(std::max(1ull, g_release.size)))));
        return t;
    case FAILED: return "The update failed.\r\n" + g_error;
    default: return {};
    }
}

bool frame() { return g_state == READY && launch_setup(); }

}  // namespace updater

#endif
