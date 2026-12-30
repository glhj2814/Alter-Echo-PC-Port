// Built into the game code DLL, not the executable: the level scripts' addresses, which script_image takes from the
// player's game. src/game/scripts.cpp reads them there.
#include "script_table.h"

#define EXPORT extern "C" __declspec(dllexport) const

EXPORT uint32_t ScriptBase = kScriptBase;
EXPORT uint32_t ScriptEnd = kScriptEnd;
EXPORT uint32_t ScriptCount = sizeof(kScripts) / sizeof(kScripts[0]);
EXPORT ScriptSlot* const Scripts = kScripts;  // by build time
