// published/sounds/soundBase.sb is the game's list of sounds. A sound can name the one to play after it, which
// is how longer conversations are put together. Four of those links are missing in every edition, so the answer
// was never heard (chapters 1, 8 and 11), though the recordings are there.
#pragma once
#include <cstdint>
#include <vector>

namespace sound_links {

std::vector<uint8_t> repair(const std::vector<uint8_t>& file);  // empty: nothing to repair, or not such a list

}  // namespace sound_links
