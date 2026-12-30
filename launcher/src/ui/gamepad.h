#pragma once

struct SDL_Gamepad;

namespace ae::ui {

// controllers through SDL, as in the game: Xbox, PlayStation and Switch pads, plugged in at any time
class Gamepads {
public:
    bool Start();
    ~Gamepads();
    // hands the state of all pads to ImGui; listening false (the window is behind another) lets every button go
    void Update(bool listening);
    bool Any() const;
    bool PlayStation() const;  // the one used last

private:
    SDL_Gamepad* pads_[8] = {};
    bool started_ = false;
    SDL_Gamepad* last_ = nullptr;
};

}  // namespace ae::ui
