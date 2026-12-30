#pragma once
#include <array>
#include <string>
#include <vector>

#include "core/util.h"

// The game draws with one of three renderers, a DLL each (sdk/runtime/gpu/renderer_module.h). renderer_store beside the
// launcher holds all of them as the release brought them; the game sees only what is copied into the renderers folder.
namespace ae::renderers {

enum class Id { D3D12, D3D11, Vulkan };  // in the order they are shown
inline constexpr size_t kCount = 3;
inline constexpr std::array<Id, kCount> kAll{Id::D3D12, Id::D3D11, Id::Vulkan};
using Set = std::array<bool, kCount>;  // by Id

const char* Key(Id id);   // the folder and the word in settings.toml: d3d12, d3d11, vulkan
const char* Name(Id id);  // for the player
bool FromKey(const std::string& key, Id& id);

enum class State { Missing, Broken, Ready };  // Broken: not the same files as the store's
struct Place {
    bool stored = false;  // the store has it
    State state = State::Missing;
};
using Places = std::array<Place, kCount>;
Places Look(const fs::path& exe_dir);   // reads every file: not for the window's thread
Set Installed(const fs::path& exe_dir);  // quick, only whether they are there

// what --reset-pc-settings and a settings.toml without a renderer get
bool First(const fs::path& exe_dir, Id& id);

// makes the installed ones exactly these, first among them, and brings damaged ones in order. What fails leaves the ones
// there were; at least one always stays
bool Apply(const fs::path& exe_dir, const Set& wanted, Id first, std::string& error);

// at the launcher's start: finishes a change that was cut off. An install from before the renderers were apart gets the one
// its settings name
void CleanUp(const fs::path& exe_dir);

}  // namespace ae::renderers
