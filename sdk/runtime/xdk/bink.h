#pragma once
#include <cstdint>

// the port's timing of Bink movies (bink.cpp)
namespace bink {

// The title goes to frames itself with BinkGoto: none of this movie's are held back. BinkGoto decodes its way to the
// frame through BinkDoFrame and BinkNextFrame, and with frames held would spin until each was due.
void SetStepped(uint32_t bink, bool stepped);

}  // namespace bink
