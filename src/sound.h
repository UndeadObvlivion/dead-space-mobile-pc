// More sound effects at once than the phone game allowed.
#pragma once
#include <string>

namespace sound {

void install();        // hooks (before the game runs)
std::string status();  // dev: what is playing, and how many sounds were kept or lost. Game thread.

}  // namespace sound
