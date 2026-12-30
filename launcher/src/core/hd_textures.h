#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/components.h"
#include "core/game_look.h"
#include "core/game_source.h"

// The optional HD textures: the game's own textures, read from the player's copy and enlarged on the player's PC with
// Real-ESRGAN, four times for a 1440p picture and up to eight times for a 4K one. The results are still the game's art, so none may go in the repository or a release.
// docs/hd_textures.md describes the files read here.
namespace ae::hd {

using look::Picture;

inline constexpr int kScale = 4;  // what the upscaler does in one go

// which picture the set is made for
enum class Detail { Lines1440, Lines2160 };

// one texture as the game hands it to the console
struct Texture {
    std::string name;
    uint32_t format = 0;  // kP8 and so on, hd_textures.cpp
    int width = 0, height = 0;
    bool level = false;             // on models and levels, not an effect or menu picture
    std::string data;               // level 0 in the console's order
    std::vector<uint32_t> palette;  // 256 colours, B G R A bytes, for the 8 bit format
};
// the name the game knows a texture by, gpu::texturedumper::Key
uint64_t Key(const Texture& t);
Picture Decode(const Texture& t);
std::string FileName(const Texture& t);  // of its replacement
int Factor(const Texture& t, Detail detail);  // how many times larger that is: 4 or 8

using Textures = std::map<uint64_t, Texture>;
// the textures in one of the game's files; whatever is broken is passed over, never read past its end
void Find(const std::string& file, Textures& out);
void AddTga(const std::string& name, const std::string& file, Textures& out);
void AddFont(const std::string& name, const std::string& file, Textures& out);
bool ReadGame(const source::Check& good, Textures& out, Work& work, std::string& error);

// false for a texture that enlarging does no good: one colour, tiny, or so soft that it holds no detail
bool Worth(const Picture& p);
// What the upscaler gets: the colours and the alpha as grey, each with a border so that repeating textures stay
// seamless. An empty picture is one colour and needs no upscaling.
struct Input {
    Picture colour, alpha;
};
Input Prepare(const Picture& p);
// Corrects the upscaled parts, scale times as large as in, against in: what the upscaler got, or for the second pass the
// corrected result of the first. False when they cannot be this texture's
bool Correct(const Texture& t, const Picture& original, const Input& in, Input& made, int scale, bool again = false);
// what the upscaler gets the second time, from parts corrected at kScale
Input Again(const Input& made);
// keeps alpha at 0 wherever the original has none around, whatever the passes did: scale as for Join
void KeepEmpty(const Input& original, Input& made, int scale);
Input Shrink(const Input& made, int by);
Picture Join(const Picture& original, const Input& made, int scale);  // without the borders
// a DDS file, BC7 with its mipmaps, at most so many levels. Sides are multiples of four
std::string Dds(const Picture& p, uint32_t most = 99);
void EncodeBlock(const uint32_t px[16], uint8_t out[16]);  // R G B A bytes to one BC7 block

bool SavePng(const fs::path& path, const Picture& p);  // without alpha. Both need COM on their thread
bool LoadPng(const fs::path& path, Picture& p);

// Enlarges each .png in one folder into the same name in another; done gets the number finished so far
using Upscaler = std::function<bool(const fs::path& in, const fs::path& out, Work& work, const std::function<void(size_t)>& done, std::string& error)>;
using Reader = std::function<bool(Textures& out, Work& work, std::string& error)>;

class HdTextures : public Component {
public:
    struct Tool {
        std::string url, sha256;
        uint64_t bytes = 0;
    };
    static Tool Official();
    // the tests bring their own tool, or an upscaler and a game in its place
    explicit HdTextures(fs::path exe_dir, Tool tool = Official(), Upscaler upscaler = {}, Reader reader = {});

    std::string Name() const override { return "HD textures"; }
    std::string Description() const override;
    uint64_t DiskBytes() const override;
    std::vector<Size> Sizes() const override;
    int Picked() const override { return int(detail_); }
    void Pick(int size) override;
    int Suits(uint64_t memory, uint32_t lines) const override;
    void Suggest(int size) override;
    bool Installed() override;
    std::string Update() override;
    std::string Blocker() override;
    bool Install(Work& work, std::string& error) override;
    bool Remove(Work& work, std::string& error) override;

    fs::path Folder() const;    // the finished textures
    fs::path WorkFolder() const;  // everything unfinished, gone after Install

private:
    bool Make(Work& work, std::string& error);
    bool GetTool(Work& work, std::string& error);
    fs::path OldFolder() const;  // the set before, while a new one takes its place
    void EndSwap();
    // deletes what the list in a folder names, as long as it is as it was made
    static bool RemoveFiles(const fs::path& folder, Work& work, std::string& error);

    fs::path exe_dir_;
    Detail detail_ = Detail::Lines2160;
    bool picked_ = false;                // by the player, or it is what is installed
    std::optional<Detail> installed_;    // as Installed last saw it
    Tool tool_;
    Upscaler upscaler_;
    Reader reader_;
    uint64_t checked_ = 0;  // when Blocker last looked
    std::string blocker_;
};

}  // namespace ae::hd
