#pragma once

// Screens wider than 16:9 (docs/ultrawide.md)
namespace ultrawide {

bool Wanted();     // the setting is on and the screen is wider than 16:9
void SceneDone();  // the 3D picture is whole; the display, texts and menus follow
void FrameBegun();  // between two frames: paused, the picture behind the menu is a copy of the level's last

}  // namespace ultrawide
