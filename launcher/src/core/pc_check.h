#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "app/presets.h"
#include "core/display.h"
#include "core/renderers.h"
#include "core/util.h"

// What this PC can draw the game with, and the renderer that suits it best. Drivers are asked in processes of their own,
// so one that crashes or hangs only counts as not working. Nothing is written or sent anywhere.
namespace ae::pc {

struct Card {
    std::string name;
    uint32_t vendor = 0, device = 0;
    uint64_t memory = 0;     // its own, in bytes
    bool integrated = false;  // shares the PC's memory
    bool usual = false;       // Windows' first, which DirectX 11 falls back to
    std::string driver;
    int d3d11 = 0, d3d12 = 0;  // feature levels: 111 is 11_1; 0: none
    int shader_model = 0;      // of DirectX 12: 65 is 6.5
};
struct VulkanCard {
    std::string name;
    uint32_t vendor = 0, device = 0;
    uint32_t major = 0, minor = 0;
    bool cpu = false;
    std::string lacks;  // what the game's renderer needs and it has not, in words; empty: it runs
};
enum class Asked { Failed, Answered };  // Failed: it crashed, hung or did not start
struct Pc {
    uint32_t windows = 0, build = 0;  // 10 and 22631 for Windows 11
    bool wine = false;
    std::vector<Card> cards;  // fastest first, as the game asks for them, so it uses the first
    std::vector<VulkanCard> vulkan;
    Asked d3d11 = Asked::Failed, d3d12 = Asked::Failed, vk = Asked::Failed;
};

// runs one question, d3d11, d3d12 or vulkan, and gives its answer; false when it ended badly
using Ask = std::function<bool(const std::wstring& what, std::string& answer)>;
Ask AskWith(const fs::path& exe);     // exe --probe <what>
int Probe(const std::wstring& what);  // that process's side: main's result
Pc Check(const Ask& ask);

struct Fit {
    bool runs = false;
    std::string why_not;
};
Fit Runs(const Pc& pc, renderers::Id id);

// The rules, first match wins. docs/renderer_choice.md has the evidence for each
struct Rule {
    const char* id;
    bool (*applies)(const Pc& pc);
    renderers::Id pick;
    const char* why;  // one plain sentence for the player
};
const std::vector<Rule>& Rules();
const Rule* Recommend(const Pc& pc);  // null: none of them runs

// what the graphics presets go by, for the game shown at this size and refresh rate on the first card
app::presets::Pc ForPresets(const Pc& pc, const display::Mode& mode, uint32_t hz);

std::string Summary(const Pc& pc);  // what was found, a line each

}  // namespace ae::pc
