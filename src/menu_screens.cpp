#include "menu_screens.h"

#include <atomic>
#include <bit>
#include <functional>
#include <map>
#include <sstream>
#include <vector>

#include "changelog_text.h"
#include "elf_loader.h"
#include "guest_util.h"
#include "log.h"
#include "memory.h"
#include "menu_nav.h"
#include "new_game.h"
#include "updater.h"

namespace menu_screens {
namespace {

// LayerMainMenu's states
enum State { MAIN = 7, PROFILES = 8, CONFIRM_DELETE = 9, DIFFICULTY = 0xa, HELP_AND_INFO = 0x19, HELP = 0x1a };
constexpr u32 kMenuState = 0x4c, kMenuLayout = 0x130;

std::atomic<int> g_screen{NONE};
u32 g_menu = 0, g_state = 0;
std::string g_prompt;  // the update prompt's text on screen

void go(u32 state) {
    static const u32 fn = elf::find("_ZN13LayerMainMenu15stateTransitionENS_5StateE");
    if (fn && g_menu) cpu::call(fn, {g_menu, state});
}
void leave_to_main() {
    // (as if from a screen that did not move the camera: leaving Help & Info, the game swings it back)
    mem::w32(g_menu + kMenuState, CONFIRM_DELETE);
    g_screen = NONE;
}

// ---- the Changelog's text. The Help screen's panel has one centred text in one colour; for the Changelog it is
// set to the left, broken into lines here (so that a long entry goes on beside its bullet, not under it), and the
// headings get their own colours.
enum Line { ENTRY, VERSION, GROUP };
std::vector<Line> g_lines;  // what each line of the panel is
u32 g_drawn = 0, g_drawn_end = 0, g_color = 0;  // the text being drawn: im::TextLayout::Line, 20 bytes each
constexpr u32 kPanelWindow = 0x5c, kTextAlign = 0x90, kLineSize = 20;
constexpr u32 kAppearance = 0x20, kColor = 0x3c, kColorSet = 0xc;  // SpriteGraphics: the color lies before the pointer's target

// CHANGELOG.md from its first version on. measure: a text's width; every line stays under `width`.
std::string changelog(const std::function<float(const std::string&)>& measure, float width) {
    const std::string bullet = " \xE2\x80\xA2  ";
    std::string indent = " ";
    while (measure(indent + " ") <= measure(bullet) + measure(" ") * 0.5f && indent.size() < 20) indent += ' ';
    std::string out, s;
    g_lines.clear();
    auto line = [&](Line kind, const std::string& t) {
        if (!g_lines.empty()) out += "\r\n";
        out += t;
        g_lines.push_back(kind);
    };
    std::istringstream in(kChangelogText);
    while (std::getline(in, s)) {
        while (!s.empty() && (s.back() == '\r' || s.back() == ' ')) s.pop_back();
        const bool version = s.rfind("## ", 0) == 0, group = s.rfind("### ", 0) == 0;
        if (s.empty() || (g_lines.empty() && !version)) continue;
        if (!g_lines.empty()) line(ENTRY, "");
        if (version) {
            if (!g_lines.empty()) line(ENTRY, "");
            line(VERSION, s.substr(3));
            continue;
        }
        if (group) {
            line(GROUP, s.substr(4));
            continue;
        }
        std::istringstream words(s.rfind("- ", 0) == 0 ? s.substr(2) : s);
        std::string row = bullet, word;
        bool first = true;
        while (words >> word) {
            if (!first && measure(row + " " + word) > width) line(ENTRY, row), row = indent, first = true;
            row += (first ? "" : " ") + word;
            first = false;
        }
        line(ENTRY, row);
    }
    return out;
}

u32 fn_font = 0, fn_drop_font = 0, fn_advance = 0, fn_width = 0;

// TextPanel::setText(text): Help's text, or the Changelog
void on_panel_text(cpu::Ctx& c) {
    const u32 panel = c.reg(0), label = mem::r32(panel + kPanelWindow);
    if (!label) return;
    const bool ours = g_screen == CHANGELOG;
    mem::w32(label + kTextAlign, ours ? 0 : 1);  // left, or the middle as the game has it
    if (!ours) return;
    static const u32 font = mem::heap_alloc(8, 8);
    cpu::call(fn_font, {font, label});
    std::map<unsigned, float> widths;
    auto measure = [&](const std::string& t) {
        float w = 0;
        for (size_t i = 0; i < t.size(); i++) {
            unsigned ch = u8(t[i]);
            if (ch >= 0xE0 && i + 2 < t.size()) ch = (ch & 15) << 12 | (u8(t[i + 1]) & 63) << 6 | (u8(t[i + 2]) & 63), i += 2;
            auto [it, added] = widths.try_emplace(ch, 0.0f);
            if (added) it->second = std::bit_cast<float>(u32(cpu::call(fn_advance, {mem::r32(font), ch})));
            w += it->second;
        }
        return w;
    };
    const float inside = float(s32(cpu::call(fn_width, {panel}))) - 24;  // (the text's own margins, and a little)
    static u32 text = 0;  // (always the same text: made once)
    if (!text) {
        text = guest::wstring(changelog(measure, inside));
        LOGI("changelog: %zu lines, %.0f wide", g_lines.size(), inside);
    }
    cpu::call(fn_drop_font, {font});
    c.set_reg(1, text);
}

// SpriteGraphics::drawString(text, rect, alignment) has its lines (sp + 0x10) and saves the look before it draws
// them, one LineRenderer call each
u32 g_from_draw_string = 0;
void on_push_look(cpu::Ctx& c) {
    if (g_screen != CHANGELOG || c.lr() != g_from_draw_string) return;
    const u32 from = mem::r32(c.sp() + 0x10), to = mem::r32(c.sp() + 0x14);
    if (g_lines.empty() || (to - from) / kLineSize != g_lines.size()) return void(g_drawn = 0);
    g_drawn = from, g_drawn_end = to;
    g_color = mem::r32(mem::r32(c.reg(0) + kAppearance) - kColor);
}
void on_draw_line(cpu::Ctx& c) {
    const u32 line = c.reg(1);
    if (g_screen != CHANGELOG || !g_drawn || line < g_drawn || line >= g_drawn_end) return;
    const Line kind = g_lines[(line - g_drawn) / kLineSize];
    const u32 look = mem::r32(mem::r32(c.reg(0)) + kAppearance);
    mem::w32(look - kColor, kind == ENTRY ? g_color : (g_color & 0xff000000u) | (kind == VERSION ? 0xffffffu : 0xffd04fu));
    mem::w8(look - kColorSet, 0);
}

}  // namespace

Screen current() { return Screen(int(g_screen)); }

bool asking() { return g_state == CONFIRM_DELETE; }

void open(Screen s) {
    if (g_screen != NONE || !g_menu || g_state != (s == CHAPTERS ? PROFILES : MAIN)) return;
    g_screen = s;
    go(s == CHANGELOG ? HELP : s == CHAPTERS ? DIFFICULTY : CONFIRM_DELETE);
}

void close() { g_screen = NONE; }

void on_transition(u32 menu, u32 from, u32& to) {
    g_menu = menu;
    if (g_screen == CHANGELOG && from == HELP) to = MAIN, leave_to_main();
    else if (g_screen == CHAPTERS && from == DIFFICULTY && to == PROFILES) g_screen = NONE;
    else if (g_screen == UPDATE && from == CONFIRM_DELETE) to = MAIN, g_screen = NONE;
    g_state = to;
}

bool on_event(const std::string& button) {
    if (g_screen != UPDATE || g_state != CONFIRM_DELETE) return false;
    if (button == "BTN_OK") updater::answer(true);
    else if (button == "BTN_NO" || button == "BTN_BACK") updater::answer(false);
    return true;
}

bool text(const std::string& id, std::string& out) {
    const int s = g_screen;
    if (s == NONE) return false;
    LOGD("menu screen %d asks for text %s", s, id.c_str());
    if (s == CHANGELOG && id == "UI_HELP") out = "Changelog";
    else if (s == CHANGELOG && id.rfind("help_text", 0) == 0) out = "Changelog";  // (on_panel_text)
    else if (s == CHAPTERS && id == "UI_DIFFICULTY") out = "Chapter Select";
    else if (s == UPDATE && id == "prof_delete") out = g_prompt;
    else return false;
    return true;
}

void set_text(const char* entity, const std::string& text) {
    static const u32 fn_entity = elf::find("_ZN2im6layout6Layout9getEntityEPKw"),
                     fn_cast = elf::find("_ZN2im6layout15ptr_entity_castINS0_11MutableTextEEEN5eastl10shared_ptrIT_NS3_9allocatorENS3_17smart_ptr_deleterIS5_EEEENS4_INS0_6EntityES6_NS7_ISA_EEEE"),
                     fn_set = elf::find("_ZN2im6layout11MutableText7setTextERKN5eastl12basic_stringIwNS_20StringEASTLAllocatorEEE"),
                     fn_drop_text = elf::find("_ZN5eastl10shared_ptrIN2im6layout11MutableTextENS_9allocatorENS_17smart_ptr_deleterIS3_EEED1Ev"),
                     fn_drop_entity = elf::find("_ZN5eastl10shared_ptrIN2im6layout6EntityENS_9allocatorENS_17smart_ptr_deleterIS3_EEED1Ev");
    static std::map<std::string, u32> made;
    static const u32 out = mem::heap_alloc(16, 8);
    if (!g_menu || !fn_entity || !fn_cast || !fn_set || !fn_drop_text || !fn_drop_entity) return;
    const u32 layout = mem::r32(g_menu + kMenuLayout);
    if (!layout) return;
    auto wide = [](const std::string& t) {
        u32& w = made[t];
        if (!w) w = guest::wstring(t);
        return w;
    };
    cpu::call(fn_entity, {out, layout, mem::r32(wide(entity))});
    if (!mem::r32(out)) return LOGW("menu screens: no %s here", entity);
    cpu::call(fn_cast, {out + 8, out});
    if (const u32 t = mem::r32(out + 8)) cpu::call(fn_set, {t, wide(text)});
    cpu::call(fn_drop_text, {out + 8});
    cpu::call(fn_drop_entity, {out});
}

void install() {
    fn_font = elf::find("_ZNK2im6layout12AbstractText7getFontEv");
    fn_drop_font = elf::find("_ZN5eastl10shared_ptrIN2im5IFontENS_9allocatorENS_17smart_ptr_deleterIS2_EEED1Ev");
    fn_advance = elf::find("_ZNK2im10FontUIFont18measureCharAdvanceEw");
    fn_width = elf::find("_ZN9TextPanel8getWidthEv");
    const u32 panel = elf::find("_ZN9TextPanel7setTextERKN5eastl12basic_stringIwN2im20StringEASTLAllocatorEEE"),
              lines = elf::find("_ZN2im14SpriteGraphics10drawStringERKN5eastl12basic_stringIwNS_20StringEASTLAllocatorEEERKNS_13BaseRectangleIiEERKNS_13TextAlignmentE"),
              push = elf::find("_ZN2im14SpriteGraphics14pushAppearanceEv"),
              line = elf::find("_ZN2im14SpriteGraphics12LineRendererclERKNS_10TextLayout4LineE");
    if (!fn_font || !fn_drop_font || !fn_advance || !fn_width || !panel || !lines || !push || !line) return LOGW("menu screens: no changelog text here");
    cpu::hook_entry(panel, "TextPanel::setText", on_panel_text);
    g_from_draw_string = lines + 0x128;
    cpu::hook_entry(push, "SpriteGraphics::pushAppearance", on_push_look);
    cpu::hook_entry(line, "SpriteGraphics::LineRenderer", on_draw_line);
}

void frame() {
    const std::string prompt = updater::prompt();
    if (g_screen == UPDATE && g_state == CONFIRM_DELETE) {
        if (prompt.empty()) return go(MAIN);
        if (prompt != g_prompt) set_text("TEXT_CONFIRMATION", g_prompt = prompt);
    } else if (!prompt.empty() && g_screen == NONE && g_state == MAIN) {
        for (auto& b : menu_nav::usable_buttons())
            if (b.name == "BTN_PLAY") {  // (the menu has come up)
                g_prompt = prompt;
                return open(UPDATE);
            }
    }
}

}  // namespace menu_screens
