// Pictures of controller buttons and keyboard keys, drawn from shapes at any size: nothing is loaded from anywhere.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace buttonart {

enum Picture : uint32_t {
    // both controllers' sets are in the same order, from the same places on the controller
    XboxUp, XboxDown, XboxLeft, XboxRight, XboxMenu, XboxView, XboxLeftClick, XboxRightClick, XboxA, XboxB, XboxX, XboxY,
    XboxRB, XboxLB, XboxLT, XboxRT,
    PsUp, PsDown, PsLeft, PsRight, PsOptions, PsCreate, PsL3, PsR3, PsCross, PsCircle, PsSquare, PsTriangle,
    PsR1, PsL1, PsL2, PsR2,
    LeftStick, RightStick, Dpad,  // to move, not to press
    // for the controller in the tutorial films
    BodyHalf, Stick, PlainDpad, SmallMenu, SmallView, SmallLine, Touchpad, Cluster, Ring, WideRing,
    kPictures,
    Lit = 0x40,  // on a face button: pressed
    Key = 0x100, // with a label: a key cap
    // mouse with a button marked
    MouseLeft = 0x200, MouseRight, MouseMiddle, MouseMove,
    Keys = 0x220,  // a key cap for each character of the label
};
// characters of a label: arrows
constexpr wchar_t kArrowUp = 1, kArrowDown = 2, kArrowLeft = 3, kArrowRight = 4;
constexpr uint32_t kSet = PsUp - XboxUp;

// width by height, as it should look on the screen
float Shape(uint32_t picture, const std::wstring& label = {});
// w x h pixels of 0xAARRGGBB, not premultiplied, whatever the shape of a pixel
std::vector<uint32_t> Draw(uint32_t picture, uint32_t w, uint32_t h, const std::wstring& label = {});

}  // namespace buttonart
