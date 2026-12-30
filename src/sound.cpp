#include "sound.h"

#include <cstdio>
#include <vector>

#include "cpu.h"
#include "devmode.h"
#include "elf_loader.h"
#include "log.h"
#include "memory.h"

// im::SoundManager plays every sound effect in one of six slots, and loading a level sets two of those aside.
// While the other four are taken, a new sound is silently dropped. A few monsters, screens and footsteps are
// enough for that, and then weapons fire without a sound. Here all six are used, and when they are full, one
// that will end by itself is moved out: it plays on to its end in the voice it has, and is released here. The
// new sound then finds a free slot.
//
// SoundManager: +0x40 tracked position per slot, +0x64 SoundObject per slot, +0x7c voice per slot.
// The game finds its own sounds again by slot number *and* name, so a slot that changed hands is safe.
namespace sound {

namespace {

constexpr u32 kSlots = 6;
constexpr u32 kPositions = 0x40, kSounds = 0x64, kVoices = 0x7c;
constexpr size_t kMaxExtra = 8;

u32 fn_is_playing = 0, fn_release = 0, fn_stop = 0;
u32 g_manager = 0;
std::vector<u32> g_extra;  // voices moved out of their slot
unsigned g_kept = 0, g_lost = 0;

std::string name_of(u32 sound_object) {
    u32 p = mem::r32(sound_object + 0x10);
    std::string s;
    while (p && mem::is_mapped(p) && s.size() < 80)
        if (char ch = char(mem::r8(p++))) s += ch;
        else break;
    return s;
}

// The file's header says whether the sound repeats until it is stopped.
bool loops(u32 sound_object) {
    u32 files = mem::r32(sound_object + 0x28), first = files ? mem::r32(files) : 0, data = first ? mem::r32(first) : 0;
    if (!data || !mem::is_mapped(data + 8)) return true;  // (unknown: leave it alone)
    return mem::r8(data + 8) & 0x20;
}

std::string slots(u32 m) {
    std::string s;
    for (u32 i = 0; i < kSlots; i++) {
        u32 o = mem::r32(m + kSounds + 4 * i);
        s += " [" + (o ? name_of(o) + (loops(o) ? " loop" : "") + (mem::r32(m + kPositions + 4 * i) ? " tracked" : "") : "") + "]";
    }
    return s;
}

// SoundManager::playSound(name, position)
void on_play(cpu::Ctx& c) {
    const u32 m = g_manager;
    if (!m) return;
    u32 victim = kSlots;
    for (u32 i = 0; i < kSlots; i++) {
        u32 o = mem::r32(m + kSounds + 4 * i);
        if (!o) return;  // there is room
        // (a tracked sound follows its object, which asks whether it is still playing)
        if (victim == kSlots && mem::r32(m + kVoices + 4 * i) && !mem::r32(m + kPositions + 4 * i) && !loops(o)) victim = i;
    }
    if (victim == kSlots || g_extra.size() >= kMaxExtra) {
        if (g_lost++ < 200 && dev::active()) LOGI("sound: no slot for a sound:%s", slots(m).c_str());
        return;
    }
    g_kept++;
    g_extra.push_back(mem::r32(m + kVoices + 4 * victim));
    mem::w32(m + kSounds + 4 * victim, 0);
    mem::w32(m + kVoices + 4 * victim, 0);
}

// SoundManager::onUpdate(): release what has ended
void on_update(cpu::Ctx& c) {
    const u32 self = c.reg(0);
    g_manager = self;
    for (size_t i = 0; i < g_extra.size();) {
        if (cpu::call(fn_is_playing, {g_extra[i], 0x3f800000}) & 0xff) {
            i++;
            continue;
        }
        cpu::call(fn_release, {g_extra[i]});
        g_extra.erase(g_extra.begin() + long(i));
    }
    c.set_reg(0, self);
}

void stop_extra() {
    for (u32 v : g_extra) cpu::call(fn_stop, {v}), cpu::call(fn_release, {v});
    g_extra.clear();
}

// SoundManager::setCategoryPaused(category, paused): pausing stops all sound effects
void on_paused(cpu::Ctx& c) {
    const u32 a = c.reg(0), b = c.reg(1), paused = c.reg(2);
    if (paused & 0xff) stop_extra();
    c.set_reg(0, a), c.set_reg(1, b), c.set_reg(2, paused);
}

// SoundsBase::UnloadAllSFX(): the sound files go away
void on_unload(cpu::Ctx& c) {
    const u32 self = c.reg(0);
    stop_extra();
    c.set_reg(0, self);
}

}  // namespace

void install() {
    fn_is_playing = elf::find("_ZN11SoundEngine9IsPlayingEPN2EA5Audio4Core5VoiceEf");
    fn_release = elf::find("_ZN11SoundEngine12ReleaseVoiceEPN2EA5Audio4Core5VoiceE");
    fn_stop = elf::find("_ZN11SoundEngine4StopEPN2EA5Audio4Core5VoiceE");
    if (!fn_is_playing || !fn_release || !fn_stop) return LOGW("sound: engine functions not found");
    const struct {
        const char *sym, *name;
        cpu::HleFn fn;
    } hooks[] = {
        {"_ZN10SoundsBase12UnloadAllSFXEv", "SoundsBase::UnloadAllSFX", on_unload},
        {"_ZN2im12SoundManager17setCategoryPausedEPKca", "SoundManager::setCategoryPaused", on_paused},
        {"_ZN2im12SoundManager8onUpdateEv", "SoundManager::onUpdate", on_update},
        {"_ZN2im12SoundManager9playSoundERKN5eastl12basic_stringIwNS_20StringEASTLAllocatorEEERK9btVector3",
         "SoundManager::playSound", on_play},
    };
    // PreloadMusic() { reserved_slots = 2; ... }: MOV R2, #2 -> MOV R2, #0
    u32 preload = elf::find("_ZN2im12SoundManager12PreloadMusicEv");
    if (preload && mem::r32(preload + 8) == 0xE3A02002) mem::w32(preload + 8, 0xE3A02000);
    else LOGW("sound: slot reservation not found");
    for (auto& h : hooks) {
        u32 a = elf::find(h.sym);
        if (!a || !cpu::hook_entry(a, h.name, h.fn)) return LOGW("sound: cannot hook %s", h.name);
    }
}

std::string status() {
    char b[96];
    std::snprintf(b, sizeof b, "sounds kept %u, lost %u, playing outside the slots %zu;", g_kept, g_lost, g_extra.size());
    return b + (g_manager ? slots(g_manager) : std::string());
}

}  // namespace sound
