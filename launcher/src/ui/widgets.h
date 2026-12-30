#pragma once
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

#include <imgui.h>

namespace ae::ui {

// one of the game's menu pictures, or a button in the font texture; no width: not there
struct Art {
    ImTextureID id = {};
    float w = 0, h = 0;
    ImVec2 uv0{0, 0}, uv1{1, 1};
};
// the buttons the footer names, in the order of kHintArt in widgets.cpp
enum class Hint { XboxA, XboxB, XboxLB, XboxRB, Cross, Circle, L1, R1, Dpad, Arrows, Enter, Esc, Ctrl, PageUp, PageDown, Count };

struct Theme {
    float scale = 1.0f;  // of the screen the window is on
    ImFont* body = nullptr;
    ImFont* title = nullptr;
    ImFont* small_ = nullptr;
    ImFont* menu = nullptr;     // the sidebar, the names of settings and the main buttons
    ImFont* control = nullptr;  // what settings are set to, buttons and hints
    // from the player's copy of the game, empty until it is found
    Art back, flames, name, streak, outline, bar, knob;
    Art hints[size_t(Hint::Count)];
    bool playstation = false;  // the controller used is one
    bool moving = false;       // the background moves and the selected row pulses, as in the game
    void (*sound)(bool choose) = nullptr;  // the menu's: another row, or a choice
};
Theme& GetTheme();

// the title menu's fire, with the purple of its sliders and of the game's levels on what can be changed
namespace color {
inline constexpr ImVec4 kBack{0.110f, 0.035f, 0.020f, 1.0f};
inline constexpr ImVec4 kSide{0.050f, 0.015f, 0.030f, 0.42f};   // over the fire
inline constexpr ImVec4 kPanel{0.050f, 0.015f, 0.030f, 0.66f};  // the same under long texts
inline constexpr ImVec4 kField{0.265f, 0.150f, 0.400f, 0.85f};
inline constexpr ImVec4 kFieldHover{0.380f, 0.225f, 0.560f, 0.95f};
inline constexpr ImVec4 kLine{0.560f, 0.360f, 0.740f, 0.90f};
inline constexpr ImVec4 kText{1.0f, 0.965f, 0.925f, 1.0f};
inline constexpr ImVec4 kMuted{0.880f, 0.775f, 0.700f, 1.0f};
inline constexpr ImVec4 kIdle{1.0f, 0.640f, 0.520f, 1.0f};    // a row of the menu
inline constexpr ImVec4 kBright{1.0f, 0.900f, 0.960f, 1.0f};  // the selected one
inline constexpr ImVec4 kName{1.0f, 0.985f, 0.780f, 1.0f};
inline constexpr ImVec4 kAccent{1.0f, 0.660f, 0.200f, 1.0f};
inline constexpr ImVec4 kAccentHover{1.0f, 0.780f, 0.380f, 1.0f};
inline constexpr ImVec4 kInk{0.170f, 0.050f, 0.030f, 1.0f};  // on the accent
inline constexpr ImVec4 kGood{0.620f, 0.900f, 0.560f, 1.0f};
inline constexpr ImVec4 kBad{1.0f, 0.560f, 0.480f, 1.0f};
}  // namespace color

void ApplyStyle(float scale);
float Px(float at96);  // to this screen's pixels
float HintShape(Hint h);                               // its width by its height
std::vector<uint32_t> HintPicture(Hint h, int width, int height);  // R G B A bytes

// the whole window's background and, at the top, the game's name as the title menu has it
void Backdrop(ImVec2 at, ImVec2 size, float banner);
void ShadowText(ImDrawList* list, ImVec2 at, const ImVec4& color, const char* text);  // the game's texts have a shadow
ImVec4 Pulse();                                        // the colour of the selected row now
void Chosen();                                         // plays the menu's sound for a choice
void DrawHint(std::initializer_list<Hint> buttons, const char* text);

// The first control drawn after AskFocus takes the keyboard and controller focus. Each control below ends with it;
// call it after one drawn by hand
void AskFocus();
bool FocusAsked();
void TakeFocus();

void Title(const char* text);
void Heading(const char* text);
void Body(const std::string& text, const ImVec4& color = color::kText);
void Muted(const std::string& text);
void Gap(float at96);

bool Button(const char* label, bool enabled = true);
bool PrimaryButton(const char* label, bool enabled = true);

// a setting: label and help on the left, the control on the right. The control's own label is hidden
void BeginRow(const char* label);
void EndRow(const char* help);
// an entry of an open list; the chosen one has the focus when the list opens
bool ListItem(const char* label, bool chosen, bool enabled = true);
bool ToggleRow(const char* label, const char* help, bool& on);
// a slider with the game's bar and knob, on the row BeginRow began
bool Slider(int& value, int least, int most, float width);
void Bar(float fraction, const std::string& text);  // below 0: unknown

}  // namespace ae::ui
