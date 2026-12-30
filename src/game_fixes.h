// Fixes for bugs of the original game's own code: single instructions changed in the loaded library,
// each only after checking that the expected one is there (they are addresses in this exact build).
#pragma once
#include "memory.h"

namespace fixes {

void install();  // once, after the library is loaded and before it runs

// Game thread, about twice a second: takes away severed limbs whose position has become garbage (they are
// drawn as streaks across the whole room). `held` = the object held with kinesis, which is left alone.
void remove_broken_limbs(u32 world, u32 held);

}  // namespace fixes
