// Looks for a newer release on GitHub when the game starts, and installs it when the player says yes.
//
//   check     a background thread asks GitHub for the latest release; without internet nothing happens
//   prompt    on the main menu (menu_screens.cpp)
//   download  the release's installer, checked against the size and SHA-256 that GitHub publishes for it
//   install   the saves are copied to userdata_backup, the game closes, and the installer (/update) swaps the
//             program and starts it again. Saves, settings, game data and mods are not touched.
#pragma once
#include <string>

namespace updater {

struct Options {
    std::string dir;       // the install folder
    std::string data;      // the saves
    std::string test_url;  // dev: ask this address instead of GitHub
};
void start(const Options& o);
std::string prompt();   // what to ask or tell the player now, or nothing
void answer(bool yes);  // OK or Back was pressed
bool frame();           // once per frame. True: close the game now

}  // namespace updater
