#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "core/components.h"
#include "core/hd_textures.h"

// The optional HD movies: the game's Bink movies from the player's copy, enlarged with Real-ESRGAN and written as H.264
// without sound. The game itself decodes them (src/game/movie_export.cpp). The results are still the game's movies, so
// none may go in the repository or a release. docs/hd_media.md says how the game finds and times them.
namespace ae::hdmovies {

using look::Picture;

// two components, so the player can have the quick one alone
enum class Set {
    Moves,  // the 45 small ones on the View Moves screen, four times larger
    Films,  // the full-screen ones of the game itself, not those in Extras, four times larger too: a 4K picture has
            // 2160 lines, they have 480. Before 28 December 2026 they were made twice as large
};

struct Movie {
    std::string file;  // in the game's movie folder
    uint64_t key = 0;  // MovieKey, src/common/movie_key.h
    int width = 0, height = 0;
    uint32_t frames = 0;
    uint32_t rate = 0, per = 0;  // frames in so many seconds
};
Set SetOf(const Movie& m);
bool Wanted(const Movie& m);  // one the install makes
int Scale(const Movie& m);
bool ReadHeader(const std::string& file, const std::string& first_bytes, Movie& out);
std::string FileName(const Movie& m);  // of its replacement
bool ReadGame(const source::Check& good, std::vector<Movie>& out, Work& work, std::string& error);

// What Windows' Media Foundation does here. Loaded when first used: an N edition of Windows has it only after an update
class Media {
public:
    Media();  // also COM, for the thread
    ~Media();
    bool Ready() const { return ready_; }

private:
    bool com_ = false, ready_ = false;
};

// frames to an MP4 file. Frame n is at n * per / rate seconds, each is made only from those before it, and every
// kKeyFrames-th stands alone
inline constexpr uint32_t kKeyFrames = 15;
class Writer {
public:
    Writer();
    ~Writer();
    bool Open(const fs::path& mp4, int width, int height, uint32_t rate, uint32_t per, std::string& error);
    bool Add(const Picture& p, std::string& error);
    bool Finish(std::string& error);

private:
    struct State;
    std::unique_ptr<State> s_;
};
struct Clip {
    int width = 0, height = 0;
    uint32_t frames = 0;
};
bool ReadClip(const fs::path& mp4, Clip& out);  // counts the frames, without decoding them
// files of the same movie, one after the other and unchanged, as one
bool Join(const std::vector<fs::path>& parts, const fs::path& mp4, uint32_t rate, uint32_t per, std::string& error);

// writes frames first to first + count - 1 as 000000.png and so on, the number the frame's own
using Exporter = std::function<bool(const Movie& m, uint32_t first, uint32_t count, const fs::path& folder, Work& work, std::string& error)>;
// Real-ESRGAN's video model from its unpacked folder, for one scale
hd::Upscaler RealEsrgan(const fs::path& tool, int scale);

// for the tests, which bring their own game and upscaler
struct Parts {
    std::function<bool(std::vector<Movie>& out, Work& work, std::string& error)> reader;
    Exporter exporter;
    std::function<hd::Upscaler(int scale)> upscaler;
    std::function<bool(const Movie& m)> want;  // null: all of the set
    uint32_t max_frames = 0;                   // of each movie, 0: all
    uint32_t batch = 0;                        // 0: kBatch
};

class HdMovies : public Component {
public:
    HdMovies(fs::path exe_dir, Set set, Parts parts = {}, hd::HdTextures::Tool tool = hd::HdTextures::Official());

    std::string Name() const override;
    std::string Description() const override;
    uint64_t DiskBytes() const override;
    bool Installed() override;
    std::string Update() override;  // films of the smaller size are there
    std::string Blocker() override;
    // Goes on where a stopped one ended. Stopping keeps the finished pieces in WorkFolder, nothing else, and the older
    // films in Folder
    bool Install(Work& work, std::string& error) override;
    bool Remove(Work& work, std::string& error) override;

    fs::path Folder() const;      // the finished movies
    fs::path WorkFolder() const;  // gone after a finished Install

private:
    bool Make(Work& work, std::string& error);
    bool MakeMovie(const Movie& m, Work& work, std::string& error);
    bool RemoveFiles(Work& work, std::string& error);
    fs::path InTheWay() const;  // a file in Folder that no install made or that was changed since
    bool GetTool(Work& work, std::string& error);
    void CleanUp();
    void ShowProgress(const Movie& m, Work& work);

    fs::path exe_dir_;
    Set set_;
    Parts parts_;
    hd::HdTextures::Tool tool_;
    uint64_t checked_ = 0;  // when Blocker last looked
    std::string blocker_;
    bool older_ = false;  // as Installed last saw it
    // of the running Install
    uint64_t done_ = 0, total_ = 0;      // frames
    uint64_t fresh_ = 0, began_ = 0;     // frames made now, and since when
    size_t number_ = 0, count_ = 0;      // the movie at work
};

}  // namespace ae::hdmovies
