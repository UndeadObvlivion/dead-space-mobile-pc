// Controller buttons as pictures inside the game's text (Kenney's Input Prompts, CC0). Each picture is a
// character of its own, in Unicode's private range: whatever text it stands in, the game's font code asks
// for its size and has it drawn like a letter.
#pragma once
#include <string>
#include <vector>

#include "memory.h"

namespace pad_icons {

enum Family { XBOX, XBOX360, PS3, PS4, PS5, SWITCH, STEAM, FAMILIES };
// Buttons: SDL_GameControllerButton for 0..14, then these.
enum Extra { LEFT_TRIGGER = 15, RIGHT_TRIGGER, LEFT_STICK, RIGHT_STICK, DPAD, RIGHT_GRIP, LEFT_GRIP, BUTTONS };

bool ready();  // the pictures can be used (after install)
// The character for a button, as UTF-8 text; empty if there is no picture of it.
std::string text(Family family, int button);
// Its opacity picture, `height` pixels high (one byte per pixel; `width` as it comes out). False if `ch` is no icon.
bool picture(unsigned ch, int height, int& width, std::vector<u8>& alpha);
// The game keeps its letters in a small square page of opacities (`page` = its pixels, bottom row first) and
// stretches it over the screen. For a page with icons on it: how many times larger it is to be uploaded so that
// they are sharp (1 = as it is), and rows [y0, y1) of it at that size, the letters as before.
int page_scale(u32 page, int size);
std::vector<u8> sharp_rows(u32 page, int size, int scale, int y0, int y1);
void install();  // hooks (before the game runs)

}  // namespace pad_icons
