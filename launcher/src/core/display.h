#pragma once
#include <cstdint>
#include <string>
#include <vector>

// The screens of this PC, asked the way the game asks (settings.cpp, panel.cpp, backend_common.cpp)
namespace ae::display {

struct Mode {
    uint32_t width = 0, height = 0;
    bool operator==(const Mode&) const = default;
};
struct Monitor {
    std::string device;  // \\.\DISPLAY1
    int number = 1;
    Mode desktop;
    uint32_t hz = 0;  // the desktop's refresh rate, 0 when unknown
    bool primary = false;
    bool hdr = false;  // Windows HDR is on
};
std::vector<Monitor> Monitors();
std::vector<Mode> Modes(const std::string& device);  // smallest first

}  // namespace ae::display
