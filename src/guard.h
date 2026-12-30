// Debug: finds the first bad use of the game's memory instead of the crash it causes much later.
#pragma once
#include "memory.h"

namespace guard {

// With --guard-heap every block the game allocates gets pages of its own, ending where the block ends, and a freed
// block's pages cannot be read or written any more. (Before the game runs.)
void install();
// What is known about an address that was just used wrongly, into the log.
void explain(u32 addr);

}  // namespace guard
