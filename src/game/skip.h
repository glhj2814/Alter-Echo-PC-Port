// Skipping the story scenes and films: any button shows "Skip" with its picture, holding it for half a second skips.
#pragma once

struct X86Context;

namespace skip {

// title's thread, after the frame's length has been measured: true while a scene runs on fast, and the step it gets then
bool FrameBegun(float& step);
// a loading screen is about to be drawn: it must be seen
void Loading();
// over a film's frame
void DrawOverFilm(X86Context& ctx);
// any thread: the sound and the motors stay off while a scene runs on fast and a moment longer
bool Silent();

}  // namespace skip
