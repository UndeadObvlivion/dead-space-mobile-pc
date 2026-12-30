// More sound effects at once than the phone game allowed.
#pragma once
#include <string>

namespace sound {

float effects_volume();          // the game's Sound FX level, 0..1
void set_voice_volume(float v);  // speech: 0..1, or below 0 to follow Sound FX
void install();        // hooks (before the game runs)
std::string status();  // dev: what is playing, and how many sounds were kept or lost. Game thread.

}  // namespace sound
