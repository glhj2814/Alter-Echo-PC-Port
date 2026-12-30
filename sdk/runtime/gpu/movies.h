#pragma once
#include <cstdint>
#include <memory>
#include <vector>

// HD movies: a replacement MP4 is decoded beside the movie the game plays, and its picture is drawn in place of the
// frame the game copied to guest memory. The game's own player stays in charge of time, sound and skipping; frames are
// matched by number. One that is missing, broken or not decoded yet leaves the game's own picture.
// The files, in folders beside the exe with a manifest.txt: docs/hd_media.md.
namespace gpu::movies {

// BGRA, rows of w * 4 bytes
struct Picture {
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> px;
};

// The title's thread. player: any number naming the open movie.
bool HaveFiles();  // a manifest names movies, read once; any thread
bool Installed();  // and the setting is on
// key: MovieKey of the movie's first bytes. looped: after the last frame the title goes on at loop_to (from 0)
void Opened(uint32_t player, uint64_t key, uint32_t w, uint32_t h, uint32_t frames, bool looped, uint32_t loop_to);
void Closed(uint32_t player);
// frame, from 0, was just written to guest memory at data, bytes long, from its first pixel on
void Copied(uint32_t player, uint32_t frame, uint32_t data, uint32_t bytes);

// The render thread.
bool Playing();  // cheap: false until an HD movie has opened
// the picture for what lies at data now, a linear w x h texture's memory; null: draw the title's own.
// wait: it is still being decoded, worth asking again at the next draw
std::shared_ptr<const Picture> Find(uint32_t data, uint32_t w, uint32_t h, bool& wait);

}  // namespace gpu::movies
