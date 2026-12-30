#include "ui/gamepad.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <iterator>

namespace ae::ui {

bool Gamepads::Start() {
    // the game's own choices (sdk/runtime/core/input.cpp); there is no SDL window, so SDL cannot know the focus
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_WGI, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "0");
    SDL_SetHint(SDL_HINT_XINPUT_ENABLED, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, "0");
    started_ = SDL_Init(SDL_INIT_GAMEPAD);
    return started_;
}

Gamepads::~Gamepads() {
    for (SDL_Gamepad* p : pads_)
        if (p) SDL_CloseGamepad(p);
    if (started_) SDL_Quit();
}

bool Gamepads::Any() const {
    return std::any_of(std::begin(pads_), std::end(pads_), [](SDL_Gamepad* p) { return p != nullptr; });
}

bool Gamepads::PlayStation() const {
    if (!last_) return false;
    SDL_GamepadType type = SDL_GetGamepadType(last_);
    return type == SDL_GAMEPAD_TYPE_PS3 || type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5;
}

void Gamepads::Update(bool listening) {
    if (!started_) return;
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_EVENT_GAMEPAD_ADDED) {
            auto known = [&](SDL_Gamepad* p) { return p && SDL_GetGamepadID(p) == e.gdevice.which; };
            auto slot = std::find(std::begin(pads_), std::end(pads_), nullptr);
            if (std::none_of(std::begin(pads_), std::end(pads_), known) && slot != std::end(pads_)) *slot = SDL_OpenGamepad(e.gdevice.which);
        } else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) {
            for (SDL_Gamepad*& p : pads_)
                if (p && SDL_GetGamepadID(p) == e.gdevice.which) {
                    if (last_ == p) last_ = nullptr;
                    SDL_CloseGamepad(p);
                    p = nullptr;
                }
        }
    }
    ImGuiIO& io = ImGui::GetIO();
    io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
    if (Any()) io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    auto button = [&](ImGuiKey key, SDL_GamepadButton b) {
        bool down = false;
        for (SDL_Gamepad* p : pads_)
            if (listening && p && SDL_GetGamepadButton(p, b)) down = true, last_ = p;
        io.AddKeyEvent(key, down);
    };
    button(ImGuiKey_GamepadFaceDown, SDL_GAMEPAD_BUTTON_SOUTH);
    button(ImGuiKey_GamepadFaceRight, SDL_GAMEPAD_BUTTON_EAST);
    button(ImGuiKey_GamepadL1, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
    button(ImGuiKey_GamepadR1, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    // the left stick moves the focus as the D-pad does
    auto direction = [&](ImGuiKey key, SDL_GamepadButton b, SDL_GamepadAxis axis, int sign) {
        bool down = false;
        for (SDL_Gamepad* p : pads_)
            if (listening && p && (SDL_GetGamepadButton(p, b) || SDL_GetGamepadAxis(p, axis) * sign > 16000)) down = true, last_ = p;
        io.AddKeyEvent(key, down);
    };
    direction(ImGuiKey_GamepadDpadUp, SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_AXIS_LEFTY, -1);
    direction(ImGuiKey_GamepadDpadDown, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_AXIS_LEFTY, 1);
    direction(ImGuiKey_GamepadDpadLeft, SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_AXIS_LEFTX, -1);
    direction(ImGuiKey_GamepadDpadRight, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_AXIS_LEFTX, 1);
}

}  // namespace ae::ui
