#pragma once
#include <cstdint>

namespace input {

// the console controller's report, analog buttons are 0-255
struct Pad {
    bool connected = false;
    uint16_t buttons = 0;  // dpad up/down/left/right, start, back, left thumb, right thumb
    uint8_t analog[8] = {};  // A B X Y black white left trigger right trigger
    int16_t lx = 0, ly = 0, rx = 0, ry = 0;
};

void Init();  // window thread, before boot; the game code window starts it earlier
bool AnyController();  // one is connected
// the controller last used, or the one just plugged in, is a PlayStation one. ALTERECHO_PRETEND_PAD=playstation or xbox
// says so whatever is connected, "xbox;45 playstation" changes it that many seconds after the first call
bool PlayStationController();
uint16_t HeldOnAnyController();  // face buttons as XINPUT_GAMEPAD_A/B/X/Y masks, GameInfo::pad left out
// the controller on that port, then GameInfo::pad
Pad Poll(int port);
void Rumble(int port, uint16_t left, uint16_t right);
bool Rumbling();  // the title has a motor on
// Stops the motors while the title cannot, as its threads wait; then they go on as it left them
void HoldRumble(bool hold);
// Both motors of every controller for ms, not the title's order; its own orders wait until then. Returns at once.
void TestRumble(uint16_t strength, uint32_t ms);
void StopTestRumble();
// before the program ends: a motor would go on for up to a minute otherwise. Nothing starts them again
void StopMotors();

}  // namespace input
