#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "core/components.h"
#include "core/game_source.h"

// The optional HD audio: the game's 11 and 22 kHz sound effects, read from the player's copy and written again at four
// times the rate, with the high tones they lack made from the ones they have. The results are still the game's sounds,
// so none may go in the repository or a release. docs/hd_media.md describes the files read here.
namespace ae::hdaudio {

inline constexpr int kScale = 4;

struct Sound {
    std::string name;   // of its file, without .xvg
    uint32_t rate = 0;
    std::string data;   // mono Xbox ADPCM as the game plays it, whole blocks of 36 bytes for 64 samples
};
using Samples = std::vector<float>;  // full scale 1; a finished sound may go a little past it

bool ReadXvag(const std::string& name, const std::string& file, Sound& out);
// what the game's mixer finds a sound by, FindFiner in sdk/runtime/xdk/dsound.cpp
uint64_t Key(const Sound& s);
std::string FileName(const Sound& s);  // of its replacement
Samples Decode(const Sound& s);
// false for a sound that already has its high tones
bool Worth(const Sound& s);

// four times the samples of a band-limited copy: every fourth is the original's
Samples Resample(const Samples& x);
// the same with the missing high tones added
Samples Enlarge(const Samples& x, uint32_t rate);
// 16 bit, or 32 bit float when a peak is past full scale, so nothing is cut and the level stays
std::string Wav(const Samples& x, uint32_t rate);

using Sounds = std::vector<Sound>;
bool ReadGame(const source::Check& good, Sounds& out, Work& work, std::string& error);
using Reader = std::function<bool(Sounds& out, Work& work, std::string& error)>;

class HdAudio : public Component {
public:
    // the tests bring their own game
    explicit HdAudio(fs::path exe_dir, Reader reader = {});

    std::string Name() const override { return "HD audio"; }
    std::string Description() const override;
    uint64_t DiskBytes() const override { return 200ull << 20; }
    bool Installed() override;
    std::string Blocker() override;
    bool Install(Work& work, std::string& error) override;
    bool Remove(Work& work, std::string& error) override;

    fs::path Folder() const;      // the finished sounds
    fs::path WorkFolder() const;  // everything unfinished, gone after Install

private:
    bool Make(Work& work, std::string& error);

    fs::path exe_dir_;
    Reader reader_;
    uint64_t checked_ = 0;  // when Blocker last looked
    std::string blocker_;
};

}  // namespace ae::hdaudio
