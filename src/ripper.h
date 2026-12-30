// The Ripper: its fire mode switch and the blade it holds out (hooks, game thread).
#pragma once
#include "memory.h"

namespace ripper {

bool switching(u32 weapon);  // a Ripper in the middle of changing its fire mode
void install();

}  // namespace ripper
