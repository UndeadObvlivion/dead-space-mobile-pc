// Keyboard navigation for the game's touch menus: W/A/S/D (and arrow keys) move a highlight
// between the buttons on screen, Space / Enter press the highlighted one.
#pragma once
#include <SDL.h>

#include <functional>
#include <string>
#include <vector>

#include "memory.h"

namespace menu_nav {

void install();
// How to press a button: a tap at game screen pixels (x, y).
void set_tap(std::function<void(float, float)> tap);
// Main thread. Returns true if the event was used for menu navigation. Only acts while
// gameplay controls are not active (menus, pause, RIG...).
bool event(const SDL_Event& e, bool gameplay_active);
// Mouse wheel over a list or a text (x, y in game pixels); true if something could scroll.
bool wheel(float notches, float x, float y);
// Main thread, after the game's frame: forgets buttons that stopped updating, draws the highlight.
void frame(bool gameplay_active);
// Hides the highlight until a navigation key is pressed again (e.g. the menu is closing).
void hide();

struct Button {
    u32 obj;
    std::string name;
    int x, y, w, h;  // game screen pixels
    bool in_window = false;  // inside a scrolling window (an options row)
    bool item = false;       // an entry of the bench's or the store's list (not a LayoutButton)
    bool virt = false;       // drawn by a layout but no widget of the game's (the main menu's Quit and Changelog, the profile screen's Chapters): obj is not an address
};
// A tap at (x, y), game screen pixels, on a button of the port's own: true if it was one (and has been acted on)
bool click(float x, float y);
void set_quit(std::function<void()> ask_to_quit);  // what the main menu's Quit button does
void set_changelog(std::function<void()> show);    // ... and its Changelog button
void set_chapters(std::function<void()> show);     // ... and the profile screen's Chapters button
// Where Changelog sits, seen from Quit, in layout units: to its left, or under it on narrow (4:3, 5:4)
// screens, where it would cover the title. width: the screen's, in layout units (its height is 320).
struct Offset {
    float x, y;
};
inline Offset changelog_offset(float width) { return width < 505 ? Offset{0, 38} : Offset{-112, 0}; }
// Where Chapters sits on the Select Profile screen, seen from Quit on the main menu: beside Delete, or in the
// top corner on narrow screens.
inline Offset chapters_offset(float width) { return width < 564 ? Offset{0, -36} : Offset{-90, 244}; }
std::vector<Button> usable_buttons();  // the ones the player can use right now
bool press(const std::string& name);   // taps the button of this name, if it can be used now
std::string focused();                 // name of the highlighted one ("" = no highlight)
std::vector<Button> buttons();  // buttons updated during the last game frame (debug)

}  // namespace menu_nav
