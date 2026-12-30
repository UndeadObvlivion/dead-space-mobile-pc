#pragma once
#include <string>

namespace apk {
// Extracts the game's assets/ folder and its 32-bit ARM libDeadSpace.so from an Android APK
// into dest_dir (dest_dir/assets/..., dest_dir/libDeadSpace.so). Returns false on failure.
bool import(const std::string& apk_path, const std::string& dest_dir);
// The folders of assets_dir/published that are missing or empty ("fonts, models"), when the game cannot run
// like that; "" = it can. The Play Store APK, for one, comes without the game data: it was a separate download.
std::string missing_data(const std::string& assets_dir);
}
