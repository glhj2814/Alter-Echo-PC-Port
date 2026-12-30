#pragma once
#include <array>
#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "core/game_look.h"
#include "core/game_source.h"

// The desktop icon: the hero before his suit's shining emblem in a golden ring, his blade behind it, while the suit changes
// and the gun form's helmet grows over half his face. It is drawn on the player's PC from the player's copy
// (docs/desktop_icon.md) once the game has been built, and only written beside the EXE. Neither the .ico nor any picture
// of it may go in the repository or a release.
namespace ae::icon {

using look::Picture;

inline constexpr int kSizes[] = {16, 20, 24, 32, 40, 48, 64, 128, 256};
inline constexpr int kSmallUpTo = 32;  // these get a drawing of their own: the face alone, bolder

struct Vec {
    float x = 0, y = 0, z = 0;
};
// a model as the game's files hold it, checked on reading: every index below leads somewhere
struct Model {
    struct Vertex {
        Vec at[3], normal;  // at: as each of its bones sees it
        float weight[3] = {};
        uint8_t slot[3] = {};  // in the part's bones
        float u = 0, v = 0;
    };
    struct Part {
        uint32_t material = 0, first = 0, triangles = 0;
        std::vector<uint32_t> bones;
    };
    struct Bone {
        Vec at;  // from its parent, whose directions it shares while the model stands straight
        int parent = -1;
    };
    std::vector<Vertex> vertices;
    std::vector<uint16_t> indices;
    std::vector<Part> parts;
    std::vector<Bone> bones;  // empty for a model in one piece
    std::vector<std::string> materials;
    std::vector<Picture> pictures;  // of each material
};
struct Art {
    Model body, head, helmet, blade;
    Picture emblem;  // the shining sign on his suit
};

// Reads one model from one of the game's files. Nothing in the file is trusted
bool ReadModel(const std::string& file, const std::string& name, Model& out);
bool ReadArt(const source::Check& good, Art& out, std::string& error);

std::vector<Picture> Draw(const Art& art);          // one for each of kSizes
std::vector<Picture> Plain(const look::Look& look);  // the game's two small icons, when the art cannot be read
// the bytes of an .ico, which end in a mark of what made it
std::string File(const std::vector<Picture>& pictures, bool plain);
void* Handle(const std::string& ico, int size);  // an HICON, null when it cannot be made

// the icon beside the EXE is whole and drawn by this version
bool Current(const fs::path& exe_dir);
// Draws and writes it, or the plain one. Takes seconds. False: there is no icon now
bool Make(const source::Check& good, const fs::path& exe_dir, std::string& error);

// Makes it on a thread of its own, as soon as the game has been built and whenever it is missing
class Maker {
public:
    // called all the time; true when the file is there anew
    bool Poll(const source::Check& game, const fs::path& exe_dir);
    // the game has been built and its icon is there, or cannot be made: time to offer a shortcut
    bool Settled() const { return settled_; }

private:
    std::future<bool> job_;
    fs::path game_;  // the copy the icon was last made from
    uint64_t next_ = 0;
    bool settled_ = false, failed_ = false;
};

}  // namespace ae::icon
