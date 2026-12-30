# Desktop icon

Drawn on the player's PC from the player's copy, never published. Code: `launcher/src/core/game_icon.*`. By hand:
`icon_run <exe dir or .iso> <folder>`.

- **Picture:** Nevin before the shining emblem of his suit in a golden ring, his blade behind it. The suit is just changing form:
  the gun form's helmet covers half his face, with a glowing edge. 16 to 32 pixels get a drawing of their own: the two halves of
  the face, larger, with a broad ring, without emblem and blade.
- **When:** once the game has been built (`launch::CodeState` is Ready) and whenever `AlterEcho.ico` beside the exe is missing,
  damaged or from another version of the drawing. Raise the number in `kMark` when the drawing changes. The launcher offers the
  desktop shortcut only after that.
- **If the art cannot be read:** the small pictures in `default.xbe`, as before; the drawing is tried again at the next start.
- **File:** 16, 20, 24, 32, 40, 48, 64, 128 as 32 bit bitmaps, 256 as PNG, then a mark with a SHA-1 of all before it.
- **Publishing:** `tools/check_no_art.ps1` makes `release.bat` stop when an icon or picture is in the zip or the sources.

## Sources
| From | What |
|---|---|
| `orf\preload_data_xbox.orf` | model `nevin.ots`; its picture `NewglowTD.tga` is the emblem, on his chest and as the disc |
| `clf\L00_Master.clf` | models `NevinHead_conversation.ots`, `Nevin_gun_form_head.ots` and `nevinSwordNormal.ots` |

The head's vertices are already where they belong on the body.

## Models (worked out from the files, little endian)
Tags are stored backwards. A model's `0KBX` or `KLBX` chunk holds `HSMX` (the mesh), more tables, then `DNBX` with its textures
(docs/hd_textures.md). Its joints stand in the `TNOJ` chunk before that.
- `HSMX`: u32 size, u32 3, name and 0, u32 materials, their names, u32 bones, u32 bone groups (each u32 kind, u32 n, n times u32
  bone), u32 parts. A part: u8 solid, u32 kind, u32 group, u32 material, u32 triangles, u32 first index, u32 lowest vertex,
  u32 vertices. Then u32 size and count of the rigid vertices, two u32, size and count of the skinned ones, the vertices, u32 size
  of the indices, u16 indices.
- Rigid vertex, 36 bytes: position, normal, color, u, v. Skinned, 80 bytes: the position as seen by each of three bones, normal,
  color, three u16 (four times the place in the bone group), u16, three weights, u, v.
- `TNOJ`: u32 size, u32 joints, then for each: position from its parent, i32 parent, u32 n, n times u32 child, u32 n, n times 24
  bytes (the vertices it moves). No joint is turned while the model stands with its arms spread.
- Some models (`Nevin Stealth Form.ots`) have something more before the indices; `ReadModel` refuses them.
