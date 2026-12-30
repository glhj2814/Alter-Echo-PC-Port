// The button pictures inside the game's text and films. A picture is one private character of
// a text; what it shows, a controller's button in either set or a key, is decided each time the text is drawn.
#pragma once
#include <cstdint>
#include <string>

struct X86Context;

namespace buttons {

// false while there is no room for them: the texts keep the game's own pictures
bool Ready();

// the device in use's button for a control, through its bindings
wchar_t ControlChar(int control);
wchar_t GunChar(int control);  // as the gun form has it, whatever form is up now: for the texts of the menus
enum class Group { LeftStick, RightStick, Dpad };  // a stick to move, all of the D-pad, or the keys for them
wchar_t GroupChar(Group group);
wchar_t PadChar(int source);  // a button of the controller itself
wchar_t KeyChar(int key);     // a key or mouse button

// the part of that screen something may be drawn to, up to x1 and y1
struct Clip {
    int x0, y0, x1, y1;
};
// a picture of buttonart's into a rectangle of the game's 640 x 480 screen; a negative width goes left from x
// and shows it mirrored
void Draw(X86Context& ctx, uint32_t picture, float x, float y, float w, float h, float alpha, const Clip& clip);
// drawn ahead on another thread, for the big one
void Prepare(uint32_t picture, float w, float h);

// the texts being drawn are a story scene's, over its picture instead of a black bar
inline thread_local bool g_over_picture = false;

}  // namespace buttons
