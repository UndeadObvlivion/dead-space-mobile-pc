// Starting a game: every difficulty is there from the start (the game hid Hard until it was finished once, and
// Nightmare altogether), New Game+ asks for one, and Chapter Select replays a reached chapter on the side.
#pragma once
#include <string>

namespace new_game {

void install();
std::string describe();  // debug: the current slot's save, in one line
// Main thread, once per frame: keeps the Nightmare button lit while it is the choice
// The main menu shows "You have unlocked.." and waits for a tap anywhere.
bool message_waiting();
void frame();

namespace chapters {
// The file the game should use for one of its files: while a chapter is replayed, copies stand in for the saves
std::string redirect(const std::string& host_path);
}  // namespace chapters

}  // namespace new_game
