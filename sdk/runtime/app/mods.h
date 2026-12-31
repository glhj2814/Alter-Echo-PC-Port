#pragma once
#include <filesystem>
#include <vector>

// Mods beside the exe, a folder each: mods\<name>\files as the game's disc has them, mods\<name>\textures and
// mods\<name>\sounds as the replacement folders have them. Of two for one thing the first by name counts, and the
// player's own replacement folders come before all. A name that starts with _ is left out
namespace app::mods {

// the mods' folders of that kind that are there, in order; none with the mods setting off at the start. Any thread
std::vector<std::filesystem::path> Folders(const char* kind);

}  // namespace app::mods
