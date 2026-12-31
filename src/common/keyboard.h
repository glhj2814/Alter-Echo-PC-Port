// The host's side of the first controller: a real pad through its bindings, the keyboard and mouse on top of it.
#pragma once
#include <cstdint>
#include <string>

namespace input {
struct Pad;
}

namespace keyboard {

enum Control { Up, Down, Left, Right, Start, Back, LThumb, RThumb, A, B, X, Y, Black, White, LTrig, RTrig,
               LeftUp, LeftDown, LeftLeft, LeftRight, RightUp, RightDown, RightLeft, RightRight, kCount };
constexpr int kPadControls = RTrig + 1;  // the buttons and triggers a controller's own can be bound to

struct Info {
    const char* name;   // in the settings file
    const char* label;  // on screen, in the menu font's characters; a button's is PadName's
    int key;            // the default, a virtual key
};
extern const Info kControls[kCount];

// GameInfo::pad: the keyboard as the first controller, on top of a real one, while the game window is in front.
// ALTERECHO_INPUT="5.0 start;6.5 a;8 up" also presses each named control for 150 ms at that many seconds after the
// first poll, for repeatable tests ("8 up 1.5" holds it). Those are the controller's own buttons, before the bindings;
// "8 key:w" holds a key or mouse button by its settings name, "8 lx:0.3 1" a stick (lx ly rx ry), "8 mx:400 1" moves
// the mouse that many counts a second (mx my). True when the keyboard itself was used; ALTERECHO_INPUT_KEYS=1 counts
// the scripted controller too.
bool Poll(int port, input::Pad& pad);

int Key(int control);     // the virtual key bound to a control
int Source(int control);  // the controller's own control that drives it
// both give the control that held it and now has the old one, -1 for none
int BindKey(int control, int key);
int BindPad(int control, int source);
void ResetKeys();
void ResetPad();
void Load(const void* table);  // [keyboard] and [controller] of the settings file's toml::table
void Save(void* table);

std::wstring NameOfKey(int key);
std::wstring KeyName(int control);  // of the key on it
bool PlayStation();                 // the set of names and pictures to show: "Button pictures", else the controller in use
std::wstring PadName(int control);  // of a controller's own control, in that set
std::wstring ControlName(int control);  // what a control is called on screen: a button by the set, else its label
bool IsMenuKey(int key);            // arrows, Enter, Esc, Backspace: these always work in the PC pages

// A PC page is up: the controller's own layout and the fixed menu keys, so no binding can lock the player out
void Menu(bool open);
// no input for the game while a binding is being read, and after Hold until everything has been let go
void Capture(bool on);
void GunForm();  // the gun node's aim is up this frame

// The Modern controls: what each of the pad's controls does in the sword and stealth forms, in the gun form and in a gun
// node. In Time Dilation and in every menu each does what the game gave it.
enum class Layout { Plain, Form, Gun, Node };
Layout CurrentLayout();
int ControlFor(int control, Layout layout);  // the control to press for one of the game's, as the prompts call it
const char* Does(int control);               // in play, in a few words; null for a stick

// How far the player looked round since the last call: the right stick with its curve, -1 to 1 right and up, and the
// mouse in counts, inversion included. Asked for by the Modern camera while it is in charge; the mouse then no longer
// moves the stick.
struct Look {
    double x = 0, y = 0, mouse_x = 0, mouse_y = 0;
};
Look TakeLook();
void Hold();
bool Released();  // nothing is down
int NewKey();     // a key or mouse button pressed since the last call, 0 for none. Esc too
int NewPad();     // a controller's own button or trigger, -1 for none
bool StickMoved();
bool KeyDown(int key);     // a key or mouse button is down, Esc too
bool PadDown(int source);  // a controller's own button or trigger

// window thread
void Window(void* hwnd);
bool Message(void* hwnd, uint32_t msg, uintptr_t wp, intptr_t lp, intptr_t* result);

}  // namespace keyboard
