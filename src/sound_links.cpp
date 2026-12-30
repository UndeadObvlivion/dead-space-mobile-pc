#include "sound_links.h"

#include <cstring>
#include <string>

#include "log.h"

namespace sound_links {

namespace {

// name, next (u32 length with the closing zero, text), type, mode, nearest, farthest, u32 count, files
struct Sound {
    std::string name, next;
    uint32_t type = 0, mode = 0, near_m = 0, far_m = 0;
    std::vector<std::string> files;
};
constexpr size_t kGameRoom = 460;  // SoundsBase::Init makes this many entries

struct Link {
    const char *from, *to, *file;  // file: `to` is not in the list either, and plays this
};
const Link kLinks[] = {
    {"deadspace/sabotage/start_1", "deadspace/sabotage/hell_is_that", nullptr},
    {"deadspace/vandal/dem_09", "deadspace/vandal/dem_09a", nullptr},
    {"deadspace/vandal/dem_06", "deadspace/vandal/dem_06a", "../sfx/vo/tyler/Dem_18.sps"},
    {"deadspace/vandal/dem_07", "deadspace/vandal/dem_07a", "../sfx/vo/tyler/Dem_16.sps"},
};

struct Reader {
    const std::vector<uint8_t>& d;
    size_t at = 0;
    bool ok = true;
    uint32_t u32() {
        uint32_t v = 0;
        if (!ok || d.size() - at < 4) return ok = false, 0;
        std::memcpy(&v, &d[at], 4);
        at += 4;
        return v;
    }
    std::string text() {
        const uint32_t n = u32();
        if (!ok || n == 0 || n > d.size() - at || d[at + n - 1] != 0) return ok = false, "";
        std::string s(reinterpret_cast<const char*>(&d[at]), n - 1);
        at += n;
        return s;
    }
};
void put(std::vector<uint8_t>& o, uint32_t v) {
    for (int i = 0; i < 4; i++) o.push_back(uint8_t(v >> (8 * i)));
}
void put(std::vector<uint8_t>& o, const std::string& s) {
    put(o, uint32_t(s.size() + 1));
    o.insert(o.end(), s.begin(), s.end());
    o.push_back(0);
}

}  // namespace

std::vector<uint8_t> repair(const std::vector<uint8_t>& file) {
    std::vector<Sound> all;
    Reader r{file};
    while (r.ok && r.at < file.size()) {
        Sound s;
        s.name = r.text(), s.next = r.text();
        s.type = r.u32(), s.mode = r.u32(), s.near_m = r.u32(), s.far_m = r.u32();
        const uint32_t n = r.u32();
        for (uint32_t i = 0; i < n && r.ok; i++) s.files.push_back(r.text());
        if (r.ok) all.push_back(std::move(s));
    }
    if (!r.ok) return {};
    auto find = [&](const char* name) -> Sound* {
        for (auto& s : all)
            if (s.name == name) return &s;
        return nullptr;
    };
    int done = 0;
    for (auto& l : kLinks) {
        Sound* from = find(l.from);
        if (!from || !from->next.empty()) continue;
        if (!find(l.to)) {
            if (!l.file || all.size() >= kGameRoom) continue;
            Sound s = *from;
            s.name = l.to;
            s.files = {l.file};
            all.push_back(std::move(s));  // (at the end: the game knows some sounds by their place)
        }
        find(l.from)->next = l.to;
        done++;
    }
    if (!done) return {};
    std::vector<uint8_t> out;
    out.reserve(file.size() + 512);
    for (auto& s : all) {
        put(out, s.name), put(out, s.next);
        for (uint32_t v : {s.type, s.mode, s.near_m, s.far_m, uint32_t(s.files.size())}) put(out, v);
        for (auto& f : s.files) put(out, f);
    }
    LOGI("sounds: %d missing links between lines of dialogue put in", done);
    return out;
}

}  // namespace sound_links
