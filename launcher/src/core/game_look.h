#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/game_source.h"

// The game's own title picture, icon, menu font, menu pictures and menu sound, read from the player's copy each time the launcher runs. The
// desktop icon is drawn in game_icon.h. None of it may go in the repository or a release.
namespace ae::look {

inline constexpr char kIconFile[] = "AlterEcho.ico";

struct Picture {
    int width = 0, height = 0;
    std::vector<uint32_t> px;  // R G B A bytes
};
struct Glyph {
    uint16_t code = 0;
    int before = 0, width = 0, after = 0;  // the pen moves by the sum
    int top = 0;                           // from the line's top
    int w = 0, h = 0;
    std::vector<uint8_t> alpha;
};
struct Font {
    int line = 0;
    int baseline = 0;
    std::vector<Glyph> glyphs;
};
// what the title menu is made of; a picture that is missing stays empty and the launcher does without it
struct Menu {
    Picture back, flames;           // behind everything, both repeat
    Picture name, streak, outline;  // the game's name, the light behind it and its large outlined letters
    Picture bar, knob;              // of a slider
    std::string move, choose;       // sounds, as WAV files
};
struct Look {
    Picture title, icon;
    Font font;
    Menu menu;
};

bool Read(const source::Check& good, Look& out, std::string& error);

// parts of Read, which trust nothing in the files
bool ReadXbePicture(const std::string& xbe, const char* section, Picture& out);
bool ReadFont(const std::string& file, Font& out);

Picture Resize(const Picture& p, int width, int height);

// a shortcut to the launcher in a folder, with that icon when it is there
bool MakeShortcut(const fs::path& folder, const fs::path& exe_dir, std::string& error);
fs::path DesktopFolder();

}  // namespace ae::look
