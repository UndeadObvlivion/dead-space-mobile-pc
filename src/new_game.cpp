#include "new_game.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <vector>
#include <utility>

#include "config.h"
#include "cpu.h"
#include "elf_loader.h"
#include "guest_util.h"
#include "hle/hle.h"
#include "input.h"
#include "log.h"
#include "menu_nav.h"
#include "menu_screens.h"

namespace new_game {
namespace chapters {
void prepare();                              // Chapter Select is about to open
void made(int chapter, u32 button);          // its button exists: text and state
void show();                                 // all there: marks the choice
bool pressed(const std::string& button);     // true if that was all
bool start_wanted();                         // ... and it asks for the chapter to start
bool start_picked();                         // the menu is done, the game would start
}  // namespace chapters
namespace {
using menu_screens::kChapters;
bool chapter_screen() { return menu_screens::current() == menu_screens::CHAPTERS; }

enum Difficulty { NORMAL, HARD, EASY, NIGHTMARE };
// LayerMainMenu's states
enum State { UNLOCKED_HARD = 5, UNLOCKED_PLUS = 6, PROFILES = 8, DIFFICULTY = 0xa, START_NEW = 0xf, START_PLUS = 0x10 };
constexpr u32 kMenuState = 0x4c, kLayerDifficultyState = 0x44;

u32 fn_settings, fn_profile, fn_get_difficulty, fn_set_save_difficulty, fn_menu_set, fn_menu_transition, fn_layer_set, fn_layer_transition, fn_select;
u32 g_from_menu = 0, g_from_layer = 0;  // where the two difficulty screens ask whether Hard is unlocked
u32 g_menu_init = 0;                    // where the menu's difficulty screen sets its first choice

u32 save_game() {
    const u32 shared = cpu::call(fn_profile, {cpu::call(fn_settings)});
    return shared < 0x10000 ? 0 : mem::r32(shared);
}
int difficulty() {
    const u32 s = save_game();
    return s ? int(cpu::call(fn_get_difficulty, {s})) : NORMAL;
}
std::string text_at(u32 ws) {
    std::string s;
    if (ws < 0x10000) return s;
    for (u32 p = mem::r32(ws), e = mem::r32(ws + 4); p > 0x10000 && p < e && s.size() < 64; p += 2) s += char(mem::r16(p));
    return s;
}

// ---- Hard and Nightmare: the game has a difficulty screen with all four and shows the one with two

void on_unlocked_hard(cpu::Ctx& c) {
    if (c.lr() == g_from_menu || c.lr() == g_from_layer) cpu::skip_function(c, !chapter_screen());  // (no: UI_DIFFICULTY2)
}
// "You have unlocked Hard difficulty": no news any more
void on_notified_hard(cpu::Ctx& c) { cpu::skip_function(c, 1); }

// LayoutWidget::getLayoutWidget(out, layout, entity) makes the button for each part of a layout, by name. It has no
// case for Nightmare's: it gets what Hard gets, under its own name and with its own text. Chapter Select's buttons
// are made the same way.
u32 fn_make = 0, fn_id, fn_assign, fn_texts, fn_get_string, fn_set_text, fn_free;
void on_make_widget(cpu::Ctx& c) {
    const u32 out = c.reg(0), layout = c.reg(1), entity = c.reg(2);
    const u32 id = cpu::call(fn_id, {mem::r32(entity)});
    const std::string screen = text_at(mem::r32(layout) + 0x10), name = text_at(id);
    const int chapter = screen == "UI_DIFFICULTY2" && name.rfind("BTN_CHAPTER_", 0) == 0 ? std::atoi(name.c_str() + 12) : 0;
    if (!chapter && (screen != "UI_DIFFICULTY" || name != "BTN_NIGHTMARE")) return;
    static const u32 hard = guest::wstring("BTN_HARD"), normal = guest::wstring("BTN_NORMAL"), text_id = guest::wstring("DIFF_NIGHT");
    const u32 like = chapter ? normal : hard;
    const u32 begin = mem::r32(id), end = mem::r32(id + 4);
    mem::w32(id, mem::r32(like));
    mem::w32(id + 4, mem::r32(like + 4));
    cpu::call(fn_make, {out, layout, entity});
    mem::w32(id, begin);
    mem::w32(id + 4, end);
    if (const u32 button = mem::r32(out)) {
        cpu::call(fn_assign, {button + 0x10, begin, end});
        if (chapter) return chapters::made(chapter, button), cpu::skip_function(c, out);
        static const u32 text = mem::heap_alloc(32, 8);
        cpu::call(fn_get_string, {text, cpu::call(fn_texts), text_id});
        cpu::call(fn_set_text, {button, text});
        cpu::call(fn_free, {text});
    }
    cpu::skip_function(c, out);
}

// The screen's animation (DifficultyUIAnimator) fades its buttons in and out by name: Nightmare's joins them, at the
// end of the constructor (r4 = the animator, +0x3c = its fader)
u32 fn_add_fade = 0;
void on_animator_done(cpu::Ctx& c) {
    static const u32 name = guest::wstring("BTN_NIGHTMARE");
    cpu::call(fn_add_fade, {mem::r32(c.reg(4) + 0x3c), name});  // (nothing happens on a layout without it)
    if (!chapter_screen()) return;
    for (int i = 1; i <= kChapters; i++) {
        static u32 names[kChapters + 1];
        if (!names[i]) names[i] = guest::wstring("BTN_CHAPTER_" + std::to_string(i));
        cpu::call(fn_add_fade, {mem::r32(c.reg(4) + 0x3c), names[i]});
    }
    static const u32 note = guest::wstring("TEXT_CHAPTER");
    cpu::call(fn_add_fade, {mem::r32(c.reg(4) + 0x3c), note});
}

// Chapters on the Select Profile screen rises with the buttons beside it, or fades when it is in the top corner
u32 fn_add_rise = 0;
void on_profile_animator_done(cpu::Ctx& c) {
    static const u32 name = guest::wstring("BTN_CHAPTERS");
    const bool corner = menu_nav::chapters_offset(float(g_config.screen_w) * 320.0f / float(std::max(1, g_config.screen_h))).y < 0;
    if (corner) cpu::call(fn_add_fade, {mem::r32(c.reg(4) + 0x3c), name});
    else cpu::call(fn_add_rise, {c.reg(4), name});
}

// The main menu's screen does not know its Nightmare button (the other screen, LayerDifficulty, does)
void on_menu_event(cpu::Ctx& c) {
    const u32 menu = c.reg(0);
    const std::string button = text_at(c.reg(1) + 8);
    if (menu_screens::on_event(button)) return cpu::skip_function(c, 1);
    if (mem::r32(menu + kMenuState) != DIFFICULTY) return;
    if (chapter_screen()) {
        if (!chapters::pressed(button)) return;
        if (chapters::start_wanted()) cpu::call(fn_menu_transition, {menu, START_NEW});
        return cpu::skip_function(c, 1);
    }
    if (button != "BTN_NIGHTMARE") return;
    if (difficulty() == NIGHTMARE) cpu::call(fn_menu_transition, {menu, START_NEW});  // pressed again: the same as OK, as for the others
    else cpu::call(fn_menu_set, {menu, NIGHTMARE});
    cpu::skip_function(c, 1);
}

// ---- New Game+: goes by way of the difficulty screen, which starts with the difficulty of the finished game

bool g_plus = false;
std::atomic<u32> g_state{0};
int g_plus_from = NORMAL;

void on_menu_transition(cpu::Ctx& c) {
    const u32 from = mem::r32(c.reg(0) + kMenuState);
    u32 to = c.reg(1);
    menu_screens::on_transition(c.reg(0), from, to);
    c.set_reg(1, to);
    LOGD("menu %08x state %u -> %u%s", c.reg(0), from, to, g_plus ? " (New Game+)" : "");
    if (chapter_screen()) {
        if (to == DIFFICULTY) chapters::prepare();
    } else if (to == START_PLUS) {
        g_plus = true;
        g_plus_from = difficulty();
        c.set_reg(1, DIFFICULTY);
    } else if (from == DIFFICULTY && g_plus) {
        g_plus = false;
        if (to == START_NEW) c.set_reg(1, START_PLUS);
        else if (u32 s = save_game()) cpu::call(fn_set_save_difficulty, {s, u32(g_plus_from)});  // Back: nothing has changed
    }
    g_state = c.reg(1);
}
// Application::startNewGame(plus): the menu is through, the camera has flown in
void on_start_new_game(cpu::Ctx& c) {
    if (chapter_screen() && chapters::start_picked()) cpu::skip_function(c, 0);
}
void on_menu_set(cpu::Ctx& c) {
    if (chapter_screen()) return chapters::show(), cpu::skip_function(c, 0);  // (it would change the save's difficulty)
    if (g_plus && c.lr() == g_menu_init) c.set_reg(1, u32(g_plus_from));
}

}  // namespace

bool message_waiting() { return g_state == UNLOCKED_HARD || g_state == UNLOCKED_PLUS; }

void frame() {
    static u32 was = 0;
    static bool was_lit = false;
    if (!fn_select || input::controls_active()) return;
    u32 now = 0;
    for (auto& b : menu_nav::buttons())
        if (b.name == "BTN_NIGHTMARE") now = b.obj;
    if (now) {
        const bool lit = difficulty() == NIGHTMARE;
        if (now != was || lit != was_lit) cpu::call(fn_select, {now, lit});
        was_lit = lit;
    }
    was = now;
}

// ---------------------------------------------------------------- Chapter Select
namespace chapters {
namespace {

// The levels in order. The tram rides belong to the chapter before them.
struct Level {
    const char* id;
    int chapter;
};
const Level kLevels[] = {{"01_gov_01", 1}, {"01_gov_02", 2}, {"01_gov_03", 3}, {"01_gov_04", 3}, {"02_mines_01", 4}, {"02_mines_02", 5},
                         {"02_mines_03", 5}, {"03_water_01", 6}, {"03_water_02", 7}, {"03_water_03", 7}, {"04_food_01", 8}, {"04_food_02", 9},
                         {"04_food_03", 9}, {"05_tube_01", 10}, {"05_tube_03", 10}, {"06_titan_01", 11}, {"06_titan_reactor_01", 12}};
const char* const kTitles[] = {"Honorable Intentions", "Exit Wounds", "Willing Accomplice", "Identity Crisis", "Leaving Traces", "Lumbering Beast",
                               "Bounds and Leaps", "Encroachment", "Trading Up", "Reversal", "Acute Psychosis", "Yesterday's Problem"};
u32 fn_app, fn_index, fn_active, fn_level_id, fn_completed, fn_plus, fn_load_level_save, fn_load_checkpoint, fn_mark_start, fn_load_level;

int g_reached = 0;  // chapters that can be played; 0 = the slot is empty
int g_slot = 0, g_pick = 1;
bool g_start = false;
u32 g_buttons[kChapters] = {}, fn_enable = 0;

// Saves while a chapter is replayed: the game reads and writes copies, the story's files are left alone
std::atomic<bool> g_playing{false};
bool is_save(const std::string& name) { return name.ends_with("_CheckpointSave.sb") || name.ends_with("_LevelSave.sb"); }
std::string save_dir() { return hle::host_path("/data/data/com.ea.deadspace/files/var"); }

int reached() {
    if (!(cpu::call(fn_active, {cpu::call(fn_settings), u32(g_slot)}) & 0xff)) return 0;
    const u32 s = save_game();
    if (!s) return 0;
    if ((cpu::call(fn_completed, {s}) & 0xff) || (cpu::call(fn_plus, {s}) & 0xff)) return kChapters;
    static u32 out = mem::heap_alloc(32, 8);
    cpu::call(fn_level_id, {out, s});
    const std::string id = text_at(out);
    cpu::call(fn_free, {out});
    for (auto& l : kLevels)
        if (id == l.id) return l.chapter;
    return 1;
}

void start(int chapter) {
    namespace fs = std::filesystem;
    const u32 s = save_game();
    if (!s || chapter > g_reached) return;
    std::string id;
    for (auto& l : kLevels)
        if (l.chapter == chapter && id.empty()) id = l.id;
    std::error_code ec;
    fs::remove_all(save_dir() + "/chapter", ec);
    fs::create_directories(save_dir() + "/chapter", ec);
    if (ec) return LOGE("chapter select: no folder for the copies: %s", ec.message().c_str());
    // the hero as last saved, then a fresh chapter (as New Game+ does): this save already goes to the copies
    cpu::call(fn_load_level_save, {s});
    cpu::call(fn_load_checkpoint, {s});
    g_playing = true;
    const u32 level = guest::wstring(id);
    cpu::call(fn_mark_start, {s, level, 1});
    mem::w8(cpu::call(fn_settings) + 0xac, 0);  // (as every other way to start a game does)
    LOGI("chapter select: chapter %d, %s", chapter, id.c_str());
    cpu::call(fn_load_level, {cpu::call(fn_app), level, 0});
}

// Back on the main menu, whichever way: the story's own saves count again
void on_main_menu(cpu::Ctx&) {
    if (g_playing.exchange(false)) LOGI("chapter select: back to the story's saves");
}

}  // namespace

std::string redirect(const std::string& path) {
    if (!g_playing) return path;
    const size_t cut = path.rfind('/');
    if (cut == std::string::npos || !is_save(path.substr(cut + 1))) return path;
    return path.substr(0, cut) + "/chapter" + path.substr(cut);
}

void prepare() {
    g_slot = int(cpu::call(fn_index, {cpu::call(fn_settings)}));
    g_reached = g_slot < 0 || !fn_load_level ? 0 : reached();
    g_pick = std::max(1, g_reached);
    std::fill(std::begin(g_buttons), std::end(g_buttons), 0);
}

void made(int chapter, u32 button) {
    if (chapter < 1 || chapter > kChapters) return;
    static u32 texts[kChapters + 1];
    if (!texts[chapter]) texts[chapter] = guest::wstring("Chapter " + std::to_string(chapter));
    g_buttons[chapter - 1] = button;
    cpu::call(fn_set_text, {button, texts[chapter]});
    if (chapter > g_reached) cpu::call(fn_enable, {button, 0});
}

void show() {
    for (int i = 0; i < g_reached; i++)
        if (g_buttons[i]) cpu::call(fn_select, {g_buttons[i], i + 1 == g_pick});
    menu_screens::set_text("TEXT_CHAPTER", g_reached ? std::string(kTitles[g_pick - 1]) + "\r\nYou keep this slot's gear. Its story save stays as it is."
                                                     : "This slot has no saved game yet.\r\nStart the story first.");
}

bool pressed(const std::string& button) {
    if (button == "BTN_OK") return !g_reached;
    if (button.rfind("BTN_CHAPTER_", 0) != 0) return false;
    const int n = std::atoi(button.c_str() + 12);
    if (n < 1 || n > g_reached) return true;
    if (n == g_pick) return g_start = true;  // pressed again: the same as OK, as for the difficulties
    g_pick = n;
    show();
    return true;
}

bool start_wanted() { return std::exchange(g_start, false); }

bool start_picked() {
    menu_screens::close();
    if (!g_reached) return false;
    start(g_pick);
    return true;
}

}  // namespace chapters

std::string describe() {
    using namespace chapters;
    const u32 s = save_game();
    if (!s || !fn_load_level) return "no save";
    static u32 out = mem::heap_alloc(32, 8);
    cpu::call(fn_level_id, {out, s});
    char line[200];
    std::snprintf(line, sizeof line, "save %08x: slot %d, level %s, difficulty %d, completed %d, plus %d, chapter copies %d", s,
                  int(cpu::call(fn_index, {cpu::call(fn_settings)})), text_at(out).c_str(), difficulty(), int(cpu::call(fn_completed, {s}) & 0xff),
                  int(cpu::call(fn_plus, {s}) & 0xff), int(g_playing));
    cpu::call(fn_free, {out});
    return line;
}

void install() {
    auto find = [](const char* s) {
        const u32 f = elf::find(s);
        if (!f) LOGW("new game: %s not found", s);
        return f;
    };
    fn_settings = find("_ZN8Settings11getInstanceEv");
    fn_profile = find("_ZNK8Settings17getCurrentProfileEv");
    fn_get_difficulty = find("_ZNK8SaveGame13getDifficultyEv");
    fn_set_save_difficulty = find("_ZN8SaveGame13setDifficultyENS_10DifficultyE");
    fn_menu_set = find("_ZN13LayerMainMenu13setDifficultyEN8SaveGame10DifficultyE");
    fn_menu_transition = find("_ZN13LayerMainMenu15stateTransitionENS_5StateE");
    fn_layer_transition = find("_ZN15LayerDifficulty15stateTransitionENS_5StateE");
    const u32 select = find("_ZN12LayoutButton11setSelectedEa"), event = find("_ZN13LayerMainMenu15onStringIdEventERK13StringIdEvent"),
              unlocked = find("_ZNK8Settings12unlockedHardEv"), notified = find("_ZNK8Settings20notifiedUnlockedHardEv"),
              init = find("_ZN13LayerMainMenu17initLayoutWidgetsEv");
    if (!fn_settings || !fn_profile || !fn_get_difficulty || !fn_set_save_difficulty || !fn_menu_set || !fn_menu_transition || !fn_layer_transition ||
        !select || !event || !unlocked || !notified || !init)
        return;
    g_from_menu = fn_menu_transition + 0xa10;
    g_from_layer = fn_layer_transition + 0x24;
    g_menu_init = init + 0x53c;
    fn_make = find("_ZN12LayoutWidget15getLayoutWidgetERKN5eastl10shared_ptrIN2im6layout6LayoutENS0_9allocatorENS0_17smart_ptr_deleterIS4_EEEERNS1_INS3_6EntityES5_NS6_ISB_EEEE");
    fn_id = find("_ZN2im6layout6Entity5getIdEv");
    fn_assign = find("_ZN5eastl12basic_stringIwN2im20StringEASTLAllocatorEE6assignEPKwS5_");
    fn_texts = find("_ZN2im11TextManager11getInstanceEv");
    fn_get_string = find("_ZN2im11TextManager9getStringEN5eastl12basic_stringIwNS_20StringEASTLAllocatorEEE");
    fn_set_text = find("_ZN13StretchButton7setTextERKN5eastl12basic_stringIwN2im20StringEASTLAllocatorEEE");
    fn_free = find("_ZN5eastl12basic_stringIwN2im20StringEASTLAllocatorEE14DeallocateSelfEv");
    if (fn_make && fn_id && fn_assign && fn_texts && fn_get_string && fn_set_text && fn_free && cpu::hook_entry(fn_make, "LayoutWidget::getLayoutWidget", on_make_widget) &&
        cpu::hook_entry(event, "LayerMainMenu::onStringIdEvent", on_menu_event) && cpu::hook_entry(unlocked, "Settings::unlockedHard", on_unlocked_hard)) {
        fn_select = select;
        fn_add_fade = find("_ZN14FadeUIAnimator10addElementERKN5eastl12basic_stringIwN2im20StringEASTLAllocatorEEE");
        const u32 anim = find("_ZN20DifficultyUIAnimatorC1EN5eastl10shared_ptrIN2im6layout6LayoutENS0_9allocatorENS0_17smart_ptr_deleterIS4_EEEEi");
        if (fn_add_fade && anim && mem::r32(anim + 0x22c) == 0xe1a00004)
            cpu::hook_entry(anim + 0x22c, "DifficultyUIAnimator::DifficultyUIAnimator (end)", on_animator_done);
        // The same for the port's own buttons. On the main menu they take the places of the game's hidden links to
        // its store pages in the list, so nothing else changes its timing.
        auto rename = [](u32 at, const char* name) {  // "ldr r1, [pc, #x]; ..; add r1, pc, r1": another text
            const u32 ldr = mem::r32(mem::ELF_BASE + at), add = mem::ELF_BASE + at + 12;
            if ((ldr & 0xfffff000) != 0xe59f1000 || mem::r32(add) != 0xe08f1001) return LOGW("menu animation: %s: unexpected code", name);
            const u32 len = u32(std::strlen(name)), text = mem::heap_alloc(2 * len + 2);
            for (u32 i = 0; i <= len; i++) mem::w16(text + 2 * i, u16(name[i]));
            mem::w32(mem::ELF_BASE + at + 8 + (ldr & 0xfff), text - (add + 8));
        };
        rename(0x1e9df0, "BTN_CHANGELOG");
        rename(0x1e9e30, "BTN_QUITGAME");
        fn_add_rise = find("_ZN22OpenFadeRiseUIAnimator14addRiseElementERKN5eastl12basic_stringIwN2im20StringEASTLAllocatorEEE");
        if (fn_add_rise && mem::r32(mem::ELF_BASE + 0x1e9370) == 0xe1a0500d)
            cpu::hook_entry(mem::ELF_BASE + 0x1e9370, "ProfileUIAnimator::ProfileUIAnimator (end)", on_profile_animator_done);
        // LayerMainMenu::setLayout hides the Nightmare row and spreads the other three, unless this switch is on
        const u32 set_layout = elf::find("_ZN13LayerMainMenu9setLayoutEN5eastl10shared_ptrIN2im6layout6LayoutENS0_9allocatorENS0_17smart_ptr_deleterIS4_EEEE") + 0x2d0;
        if (mem::r32(set_layout) == 0xe59f3114) mem::w8(set_layout + 12 + mem::r32(set_layout + 8 + 0x114), 1);
        else LOGW("new game: the main menu's Nightmare switch is not where it was");
        cpu::hook_entry(notified, "Settings::notifiedUnlockedHard", on_notified_hard);
        if (const u32 begin = find("_ZN11Application12startNewGameEa")) cpu::hook_entry(begin, "Application::startNewGame", on_start_new_game);
        if (cpu::hook_entry(fn_menu_transition, "LayerMainMenu::stateTransition", on_menu_transition))
            cpu::hook_entry(fn_menu_set, "LayerMainMenu::setDifficulty", on_menu_set);
    }

    using namespace chapters;
    fn_app = find("_ZN11Application11getInstanceEv");
    fn_enable = find("_ZN12LayoutButton10setEnabledEa");
    fn_index = find("_ZNK8Settings15getProfileIndexEv");
    fn_active = find("_ZN8Settings15isProfileActiveEi");
    fn_level_id = find("_ZN8SaveGame17getCurrentLevelIdEv");
    fn_completed = find("_ZNK8SaveGame20hasGameBeenCompletedEv");
    fn_plus = find("_ZNK8SaveGame10isPlusGameEv");
    fn_load_level_save = find("_ZN8SaveGame13loadLevelSaveEv");
    fn_load_checkpoint = find("_ZN8SaveGame18loadCheckpointSaveEv");
    fn_mark_start = find("_ZN8SaveGame13markGameStartERKN5eastl12basic_stringIwN2im20StringEASTLAllocatorEEEa");
    const u32 load = find("_ZN11Application9loadLevelERKN5eastl12basic_stringIwN2im20StringEASTLAllocatorEEEi"), menu = find("_ZN13LayerMainMenuC1ENS_5StateE");
    if (fn_app && fn_index && fn_active && fn_level_id && fn_completed && fn_plus && fn_load_level_save && fn_load_checkpoint && fn_mark_start && fn_free &&
        load && menu && cpu::hook_entry(menu, "LayerMainMenu::LayerMainMenu", on_main_menu))
        fn_load_level = load;
}

}  // namespace new_game
