# Mods

A mod is a folder in `mods` beside `AlterEcho.exe`. Nothing of the game is changed: take the folder out and the original is back.

| Folder in the mod | Replaces |
|---|---|
| `files` | the game's own files, with the folders and names they have on the disc |
| `textures` | textures, as in `textures\replacement`: `.png` or `.dds` with the name texture dumping gives them |
| `sounds` | sounds, as in `sounds\replacement`: `.wav` |

- When two mods replace the same thing, the first by name counts, so `01_mine` comes before `02_other`. The player's own
  `textures\replacement` and `sounds\replacement` come before all mods.
- A folder whose name starts with `_` is left out.
- Mods are looked up when the game starts. `mods = false` in `settings.toml`, or Use mods in the launcher, leaves them all out.
- The log names each mod it found.
- Only publish what you made yourself, never files of the game.
