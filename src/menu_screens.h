// The port's own menus (Changelog, Chapter Select, the update prompt) as screens of the game's main menu: each
// borrows one the game has, so that window, font, sounds and animations are the game's own.
//
//   Changelog        the Help screen with another title and text
//   Chapter Select   UI_DIFFICULTY2, the difficulty screen with two buttons. The game showed it until Hard was
//                    unlocked, which it always is now; game_patches.cpp puts twelve chapter buttons in it
//   update prompt    the question before a profile is deleted, with another text
#pragma once
#include <string>

#include "cpu.h"

namespace menu_screens {

constexpr int kChapters = 12;
void install();
enum Screen { NONE, CHANGELOG, CHAPTERS, UPDATE };
Screen current();
bool asking();        // the question before a profile is deleted, or the update prompt, is on screen
void open(Screen s);  // from the main menu, or CHAPTERS from Select Profile (main thread)
void close();         // it has done its work and the menu goes away
void frame();         // main thread, once per frame: opens and refreshes the update prompt

// new_game.cpp hooks the menu and the text lookup is in game_patches.cpp; both ask here first.
void on_transition(u32 menu, u32 from, u32& to);
bool on_event(const std::string& button);             // a button was pressed: true if it is done with
bool text(const std::string& id, std::string& out);   // another text for a string id while a screen is open
// Changes a text of the screen that is shown (`entity`: its name in the layout)
void set_text(const char* entity, const std::string& text);

}  // namespace menu_screens
