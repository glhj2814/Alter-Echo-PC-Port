# Screens wider than 16:9

- The setting is `ultrawide` (on by default, `src/game/ultrawide.cpp`). It acts between 1.85:1 and 3.6:1: 21:9, 24:10 and 32:9.
- Play and story scenes fill the screen. The game has a 16:9 view of its own; the projection and the two frustums that leave out
  what is not in view are widened from there, as high as before, so more of the level shows at the sides.
- The display, texts, radio pictures and markers stay in the 16:9 middle. The renderer narrows what is drawn after the 3D picture
  (`gpu::kWideFrame`), which keeps a marker on the thing it marks.
- Films, the title screen and the menus outside a level are 16:9 with black at the sides.
