// The game's icon for the window, the taskbar and the shortcuts. It is put together on the player's PC from
// pictures in their own game data (a wallpaper from the game's extras and the title logo), so the port ships
// none of the game's art. Used by the game and the installer. Without those pictures, the port's own icon
// inside the exe (src/deadspace.ico, tools/mkicon.py) is what shows.
#pragma once
#include <string>

namespace app_icon {

// Writes gamedata/icon.ico (all sizes from 16 to 256) unless it is there already. Paths are UTF-8.
// Returns its path; "" = it could not be made.
std::string make(const std::string& gamedata, const std::string& assets);

}  // namespace app_icon
