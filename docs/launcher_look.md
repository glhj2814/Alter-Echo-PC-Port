# The launcher's look

The launcher looks like the game's title menu. Everything it shows of the game is read from the player's own copy each time it starts
(`launcher/src/core/game_look.cpp`), kept in memory only, and never part of the repository or a release.

| Part | From the player's copy |
|---|---|
| Background | `main background` and `BackgroundTileB` in `clf/menuSystem.clf`, drifting over each other |
| Name at the top | `title text`, `title blur3` and `title shadowC` in the same file |
| Titles, rows, buttons and hints | the menu font, `off/axaxax30pt_italics.off` |
| Slider | `ui_border_straight_horiz_blue` and `ui_vert_slider_blue` in `orf/preload_data_xbox.orf` |
| Sounds | `xvg/Menu_Upgrade_Selection.xvg`: the game's sounds 0x43 (confirm) and, 12 dB lower, 0x42 (another row) |

- Long texts are in Windows' Arial, a typeface the game uses too, because the menu font is hard to read in small sizes.
- Letters the menu font lacks come from Windows' font.
- The button pictures are the port's own (`src/common/button_art.cpp`), the same as in the game.
- Before the game is found, the launcher shows its colours and Windows' fonts only.
- The background stands still when Windows' animations are off, when another window is in front, or without a graphics card.
- `menu_sounds = false` in `launcher.toml`, or "Launcher sounds" on the Play page, turns the sounds off. Tests (`--offscreen`) are always silent.
