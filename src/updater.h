// Looks for a newer release on GitHub when the game starts, and installs it when the player says yes.
//
//   check     a background thread asks GitHub for the latest release; without internet nothing happens
//   prompt    drawn over the title screen / main menu, never once the player is in the game
//   download  the release's installer, checked against the size and SHA-256 that GitHub publishes for it
//   install   the saves are copied to userdata_backup, the game closes, and the installer (/update) swaps the
//             program and starts it again. Saves, settings, game data and mods are not touched.
#pragma once
#include <SDL.h>

#include <string>

namespace updater {

struct Options {
    std::string dir;       // the install folder
    std::string data;      // the saves
    std::string test_url;  // dev: ask this address instead of GitHub
};
void start(const Options& o);
// True when the prompt took the event. gx, gy: the mouse in game screen coordinates.
bool event(const SDL_Event& e, float gx, float gy);
// Draws the prompt, once per frame. in_game: the player has control of the character. True: close the game now.
bool frame(int w, int h, bool in_game);

}  // namespace updater
