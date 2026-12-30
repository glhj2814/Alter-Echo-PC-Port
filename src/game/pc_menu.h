// "PC Settings" inside the game's own Options and pause menus: pages of rows drawn with the game's text, pictures and
// sounds. pc_menu.cpp draws and steps them, pc_pages.cpp says what they hold.
#pragma once
#include <cstdint>
#include <span>
#include <string>

namespace input {
struct Pad;
}

namespace pcmenu {

// Text may only use what the menu font has: A-Z a-z 0-9 space ! $ % ( ) , - . / : ?   Help lines take any plain ASCII.
enum class Kind : uint8_t {
    Header,  // no selection
    Action,  // confirm runs step(0)
    Choice,  // value(), left and right step it
    Toggle,  // on(), drawn as On and Off
    Slider,  // get() and set(), 0 to 1; left and right step it
    Bind,    // a control's key or controller button; confirm reads a new one
};
struct Row {
    Kind kind;
    const char* label;
    std::string (*help)() = nullptr;     // the line under the rows
    void (*step)(int) = nullptr;         // -1 or 1, 0 for confirm on an Action
    std::string (*value)() = nullptr;
    bool (*on)() = nullptr;
    float (*get)() = nullptr;
    void (*set)(float) = nullptr;
    bool (*enabled)() = nullptr;         // null: always; false is drawn dimmed and does nothing
    void (*confirm)() = nullptr;         // A on a Choice, null steps it instead
    const char* (*verb)() = nullptr;     // what the hint calls A, null for Select or Change
    int control = 0;                     // Bind: a keyboard::Control
    bool pad = false;                    // Bind: the controller's, not the keyboard's
};
struct Page {
    const char* title;
    std::span<const Row> rows;
    void (*closed)() = nullptr;
};

// from a row's functions
void Open(const Page& page);
// a Yes / No box over the page. seconds > 0 counts down to No, and text's %d is the seconds left
void Ask(const char* text, void (*yes)(), void (*no)(), int seconds = 0);

// hooks for GameInfo
void Start();  // init: --reset-pc-settings, Shift
bool Message(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result);
enum class Device : uint8_t { Pad, Keys, Mouse };
void Used(Device device);  // for the button hints
Device CurrentDevice();

// set while our own text is drawn: its pictures already mean what they show (pc_prompts.cpp)
inline thread_local bool g_own_text = false;

// pc_pages.cpp
extern const Page kMain;
void RestoreEverything();

}  // namespace pcmenu
