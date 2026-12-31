# The game's Options and pause menus

How Alter Echo builds the two menus, and where to add "PC Settings". Addresses are guest virtual addresses.
[R] = confirmed at run time on 2026-12-23 (screenshots, or guest memory from an F3 capture). [S] = read from the code only.

## Summary
- Both menus are **code in default.xbe**. They are not data files or scripts: `pgs\*.pgs` are developer asset tables, and scripts only
  add or remove tutorial entries in the pause list. [S]
- Title Options is **state 0x10**. The pause menu is **state 0x15**. States 0x09, 0x20 and 0x22 are not involved. State 0x1F is the
  developers' level select. [R for 0x10 and 0x15: state block contents; 0x1E7BF0 read 0x15 while paused]
- There is no widget system. A page is a list of item numbers, a draw function with one branch per number, and an input function
  with one branch per number. Everything is redrawn every frame.
- So a new page is our own draw and input code that calls the game's text, picture and sound functions.

## Frame and states
- Main loop 17C20: read pads, 2D710 (menu direction flags), 176F0 (state change), then the state's update function.
- State manager object 0x1E7B20: current state at +0xD0 (0x1E7BF0), previous at +0xCC. 17850(this, state) requests a change.
- 17420(this = [0x1E7BD0], state) returns the state's data block. The pointers are at [0x1E7BD0] + 0x1718 + state * 4. The blocks are
  packed inside one 0x17B8-byte object built once by 17430, so **a block cannot grow**.
- Time step: float 0x1E7BE0. Frame counter for blinking: word 0x1E7BE6. Pad connected: byte 0x1E7BE4 (0 = missing).

| | Title Options | Pause |
|---|---|---|
| State | 0x10 | 0x15 |
| Update / enter / exit | B4410 / B4540 / B46E0 | 1D110 / 1D230 / 1D160 |
| Draw page | B3E40 | 1C4D0 |
| Draw hints | B3CD0 | 1C340 |
| Input | B41E0 | 1CD10 |
| Build list (once, at start-up) | B4050 | 1A440 |
| Title text, y | 0x51F5 "Options", 0.25 | 0x53B0 "Paused", 0.15 |
| Row y | 0.40 + 0.065 n | 0.25 + 0.065 n |
| Behind the text | 3D title scene | frozen game picture, darkened by 1A630 |
| Leaves to | 0x0C main menu | 0x19 game |

Pause is requested from the game update on START (2CD9B) or when the pad is unplugged (2CED0). [S]

## State blocks
Both start the same way: +0 selected row, +4 number of rows, +8 item number per row.

**0x10, size 0xCC** [R]
- +8: **six slots, all used**. +0x20 is the next field, so a seventh item overwrites the saved vibration flag.
- +0x20 / +0x21 vibration and pitch axis on entry; +0x24 / +0x28 / +0x2C effects, music, voice volume on entry (what Cancel restores).
- +0x34 / +0x38 / +0x3C current volumes. +0x30 vibration handle.
- +0x40 the 3D object 0x36FD whose animation is the page transition. +0x44 phase: 0 opening, 1 active, 2 closing.
  +0x48 closing time left (0.8333 s). +0x4C state to go to.
- +0x50 / +0x5C / +0x68 pictures: slider bar, slider knob, `shift_bg_blue_01.tga` (use not found); each is followed by its width and height factors.
- +0x74 and +0xA0: ten preview sound handles each.

**0x15, size 0xE4** [R]
- +8: 13 slots. The full list seen in L02_A1 has 10 rows: 0 1 2 3 4 5 6 0xC 0xB 8.
- +0x3C / +0x3D flags and +0x40..0x48 volumes on entry; +0x4C..0x54 current volumes. +0x58 vibration handle.
- +0x64 mode: 0 list, 1 quit question, 2 a second question, 3 and 5 pictures, 6 quitting. +0x8C answer in a question.
- +0x68 / +0x74 / +0x80 pictures as above. +0x90, +0xB8, +0xBC preview sound handles.

## Items
| Item | Kind | Title draw / input | Pause draw / input | Text |
|---|---|---|---|---|
| 0 | action | B2CF0 / in B41E0 | 1A790 / in 1CD10 | Main Menu 0x53CD, Resume Game 0x539A |
| 1 | slider | B2E40 / B2990 | 1A8E0 / 1C900 | Effects Volume 0x539C |
| 2 | slider | B3130 / B2AC0 | 1ABD0 / 1CA30 | Music Volume |
| 3 | slider | B3420 / B2B70 | 1AEC0 / 1CAE0 | Voice Volume |
| 4 | two-choice | B3710 / B40D0 | 1B1B0 / 1CC00 | Vibration 0x53A0, On 0x53AC, Off 0x53AE |
| 5 | two-choice | B39F0 / B2C90 | 1B480 / B2C90 | Pitch Axis 0xACAF, Normal 0xACB1, Inverted 0xACB5 |
| 6 | action | | 1B750 | View Moves 0x6004: 140FB0, then state 0x16 |
| 7 | action | | 1B8A0 | Show Controller Diagram 0x9D65 (never listed) |
| 8 | action | | 1B9F0 | Quit 0x53A6: mode 1 |
| 9, 0xA | action | | 1BC90, 1BB40 | 0xB101, 0xA13C (never listed) |
| 0xB, 0xC | action | | 1BDE0, 1BF30 | the two tutorials 0xCCC3, 0xCCC5: movie, state 0x25 |

- Title draw functions are cdecl (float y, float fade, bool selected). Pause ones are cdecl (float y, bool selected).
- There is no item record. Name, value and range are constants in the functions. Sliders go 0 to 1 in steps of 0.05.
- 1A1B0(this = block, item) appends to a list if missing; 1A1E0(this, item) removes. Quit is kept last by removing and adding it
  again in 18820, 18930, 189D0 and the script functions 15D970 and 15D9C0. An item added once would drift within the list.

## Opening and closing pages
- No page stack. A full page is a state: write the target into the block, start the animation with B6550(object), set phase 2; the
  update counts down and calls 17850. A sub-page in pause is only a different mode at +0x64.
- 1D230 resets the selection and mode only when it comes from state 0x19, so a sub-state returns to the same row. [S]
- Text fades with the animation: opacity = clamp(5 * [block of state 0] + 4)^2. That float runs 0 to 0.4 and back.

## Input
- Pad object [0x1E94C4] (0x18130F0 in the captures). Menu directions are bytes, true for one frame per step: +0x2C4 up, +0x2C5 down, +0x2C6 left,
  +0x2C7 right. Set by 2D710 from actions 0 to 3 and the left stick: one step at once, then after 0.5 s six steps a second. [R]
- 2D4C0(this, action) = just pressed. 2D450 = held. 2D2B0(this, action, out) = full record. Actions: 7 is A, 4 is B, 0xC START, 0xD BACK.
- 2DD00 = A or START. 2DDA0 = B or BACK.
- Title Options: START, or A on Main Menu, keeps the changes; B or BACK restores the entry values. [R for BACK and START]
- Pause: START, or A on Resume, keeps; B or BACK restores the entry values **and resumes the game**. [R for B]
- 1A230(this = block) next row, 1A270 previous row. Both wrap and play the move sound. No row can be skipped or greyed out.
- The main menu starts the attract sequence after 30 s idle. Title Options has no such timer. [S]

## Text
The text object is 0x880 bytes, on the guest stack in every caller. Functions are thiscall and pop their arguments.

| Function | Use |
|---|---|
| E47E0() | reset the object, call first |
| E3430(font) | font handle |
| E3470(x, y) | position |
| E34F0(w, h) | wrap box |
| E35F0(cx, cy) | centre on x, on y |
| E35A0(on) | drop shadow, 2 pixels |
| E5030(scale) | size |
| E4FA0(r, g, b, a) | one colour, floats 0 to 1 |
| E4E90(c0, c1, c2, c3) | colour per corner, pointers to four floats |
| E52E0(id) | text from the game's string table |
| E3040(char*) | own text, plain ASCII only (bytes are sign-extended) |
| E30B0(wchar16*) | own text, 16-bit; needed for button pictures and accents |
| E3180(wchar16*), E4E30(id) | puts a text behind the one it has; the hints during play are made this way |
| E5F20(this = 0x46A858, object) | draw now |

- At most 300 characters and 16 lines.
- After drawing, the object holds its box at +0x870 left, +0x874 right, +0x878 top, +0x87C bottom. [S] Use E5600 to measure first.
- Coordinates are 0 to 1 inside the safe area: pixel x = 30 + 579 x, pixel y = 16 + 447 y in the 640x480 picture. [R: slider bars
  span 319 to 580 for x 0.5 to 0.95; "Paused" is centred on 0.5, 0.15]
- String table: [0x46BDBC], [0x46BDB8] = 616 pairs (id, 16-bit text), sorted by id, found by binary search E4720. It is loaded with
  the preload file. Do not add to it; pass our own text to E30B0.

### Fonts [R]
| Handle at | File | Line | Used for | Characters |
|---|---|---|---|---|
| 0x46BD5C | axaxax30pt_italics.off | 40 | menu rows at 0.5, titles | A-Z a-z 0-9 space `! $ % ( ) , - . / : ?` |
| 0x46BD58 | arial11pt_bold.off | 16 | hint lines | all printable ASCII |
| 0x46BD54 | arial15pt.off | 23 | messages | ASCII without `# & * < > @ \ ^ { } ~`, backquote and bar |

- All three also have the accented letters of French, German, Spanish and Italian. None has Greek, Cyrillic or Japanese.
- **The menu font has no** `' " & + = _ # * ; < > [ ]`. Avoid them in rows, or draw that value with 0x46BD58.
- A missing character becomes glyph 0. What glyph 0 looks like was not checked.

### Colours
| | r g b a |
|---|---|
| Not selected, or the choice that is off | 1.0 0.5 0.5 0.5 |
| Selected or chosen, end 1 | 1.0 0.8 1.0 1.0 |
| Selected, end 2 | 1.0 1.0 1.0 0.5 |

B64A0(end1, end2, out) blends the two selected colours by the absolute cosine of (frame counter * 4). Selected text is drawn at size 0.55, other rows at 0.5.
That blink and growth is the whole highlight; there is no cursor picture. There is no greyed-out style: our own suggestion is about 0.5 0.4 0.4 0.3.

### Columns
Label x 0.10. Slider 0.50 to 0.95. Vibration choices at 0.60 and 0.70; pitch axis at 0.50 and 0.70.

## Slider pictures
- Load on enter with 9A2B0(name, 0, 0xFF, 0, 0, 0); release with 97ED0(handle). Bar `ui_border_straight_horiz_blue.tga`, knob
  `ui_vert_slider_blue.tga`. Both blocks already hold handles while their state is active.
- Draw with the renderer [0x265360]: method +0xB4 (5), method +0xBC (3, 0), then +0x110 (picture, x0, x1, y0, y1, 0, 0, 1, 1, colours, 0).
  The bar goes from 0.50 to 0.95, the knob is centred on 0.50 + 0.45 * value. Both are tinted with the row colour, one per corner.

## Sounds
Play with 70CD0(6D590(n), 1.0, 0, 0, 0); 705F0(handle) stops, 6E260(handle) tests.

| n | Use |
|---|---|
| 0x42 | move to another row |
| 0x43 | confirm, change a two-choice item, close a sub-page |
| 0x35 | page transition (played by B6550) |
| 0x3B, 0x3C, 0x3D | preview for effects, music (pause only), voice |

Voice and pause-music rows temporarily set the effects volume so that the preview is heard at the chosen level. Leaving the row puts it back. Code that
takes over while such a row is selected must do the same: 6D480(block + 0x34 title, + 0x4C pause).

## Scrolling
Neither menu scrolls. The level select 198C0 is the only example: ten rows and the text "More..." above and below. Long PC pages need
our own window of rows; "More..." can be drawn in the menu font.

## Button hints
- Font 0x46BD58, centred, white, x 0.5. Title: y 0.80 "A Select" (only on row 0), 0.85 "B Cancel", 0.90 "START button: Done".
  Pause: 0.85 Select/Cancel, 0.90 "START button: Resume Game". The words are fixed strings.
- Characters 0xAF to 0xBA draw pictures in any font: AF B, B0 X, B1 Y, B2 A, B3 L, B4 white, B5 R, B6 second R picture, B7 black,
  B8 second L picture (used for the thumbstick), BA a ship piece. Loaded by E4990. [R for A and B]
- The port shows none of them: `src/game/pc_prompts.cpp` turns them, and the buttons a text calls by name, into private
  characters 0xE000 to 0xE23F, and `src/game/button_pictures.cpp` draws those from `src/common/button_art.cpp` at the
  screen's size. What one shows (Xbox, PlayStation, keys) is decided each time a text is drawn, so a swap changes texts
  already up. `ALTERECHO_PRETEND_PAD=playstation` or `"xbox;45 playstation"` pretends a controller for tests.
- The Modern controls move buttons round (every form: RB and LB morph, RT is X, LT is the console's white button; the gun form's
  D-pad left and right are its black one), so `ControlChar` shows the control to press now
  (`keyboard::ControlFor`). The move list is read in any form: texts about the gun form are known by their English words and use `GunChar`.
- Our own texts use `buttons::PadChar` and `KeyChar`; `ControlChar` follows the bindings and the device.
- `TD_TUTOR.BIK` and `SYNCHN.BIK` have the first Xbox's controller in the film. `src/game/movie_buttons.cpp` draws a new
  one over it, by a table of frames.

## Stored values
| Value | Address | Default | Set with |
|---|---|---|---|
| Effects volume | float 0x1DAE74 | 1.0 | 6D480 |
| Music volume | float 0x1DAE78 | 0.4 | 6D4E0 |
| Voice volume | float 0x1DAE7C | 0.8 | 6D530 |
| Vibration on | byte 0x1CA654 | 1 | |
| Pitch inverted | byte 0x42C2F8 | 0 | |

They are saved **only in a saved game** (record + 0xD4, 0xD8, 0xDC, 0xE8, 0xE9, written by 145720 and 18820, read by 189D0). There is no
separate settings file, so title changes are lost on exit, and loading a game replaces them. [S] PC settings must live outside these
variables and outside the save record. If PC Settings also offers volumes, decide which side wins after 189D0.

## Recommended hooks
All are ordinary recompiled functions and can be replaced with `X86_FUNC(sub_XXXXXXXX)`.

Keep one host-side page stack ("PC menu") with `Draw(fade)` and `Input()`, shared by both menus. Do not add state numbers: the state
tables have exactly 40 entries.

**Title Options**
1. sub_000B3E40 (draw): if a PC page is open, draw it with the same fade and return. Otherwise draw the native page with seven rows.
   Write this function again in C++ and call the six row functions with new y values: 0.36 + 0.06 n puts the last row at 0.72, clear of the hints.
2. sub_000B41E0 (input): if a PC page is open, handle it and return. Otherwise keep a host-side "PC Settings is selected" flag for the seventh row.
   Handle moves between row 5, our row and row 0 ourselves, call the original for the rest. While our row is
   selected, pass on only B, BACK and START.
3. **Never set the row count to 7** and never write a seventh item: see the block layout.
4. sub_000B3CD0 (hints): show "A Select" on our row too, and our own hints on PC pages.
5. sub_000B4540 and sub_000B46E0 (enter, exit): close the PC menu, clear the flag.

**Pause**
1. sub_0001D230 (enter): after the original, insert item 0x40 before Quit. There is room (11 of 13 slots). Rebuild the order each time.
   Remove it in sub_0001D160 (exit), so no other code sees an unknown item.
2. sub_0001C4D0 (draw): the original skips an unknown item but leaves its row empty, so draw the row after it, at the same y. With 11 rows the last y is 0.90, on
   top of the hints; the game's own 10 rows already nearly touch them. Rewrite the loop with a step of 0.055 when there are more than 9 rows.
   If a PC page is open, draw only that page: the original always draws "Paused".
3. sub_0001CD10 (input): if a PC page is open, handle it and return. If A is pressed on item 0x40, play 0x43 and open. Otherwise call the original.
4. sub_0001C340 (hints): shows Select only for items it knows; handle 0x40.

**Both**
- Keep the test for 0x1E7BE4 and call 19EC0 (the "reconnect the controller" message) when it is 0.
- B on a PC page must go back one page. It must not reach the original input function, which would undo volumes and, in pause, resume the game.
- Before opening a page, call B2910 (title) or 1A580 (pause) and restore the effects volume, as the game does when leaving a row.
- For rebinding, take keys and buttons in the host input layer (`src/common/keyboard.cpp`) and send the game an empty pad until every
  button is released. Waiting for release matters: the game reads START and B as "just pressed" on the next frame.
- Mouse: convert the pointer to the 640x480 picture, then to 0..1 with the formula above. Row y is the vertical centre of the text.

## Risks
- The text object needs 0x880 bytes of guest memory. Use the guest stack with esp restored, or one fixed block; not a new allocation each frame.
- Draw and input run once per game frame. A slow setting change (new resolution, new renderer) should be queued for the end of the frame.
- The preload file and fonts are ready before either menu opens; do not draw before that.
- With `-16x9` or a wide window, check that the 0..1 to pixel conversion still matches the picture on screen.

## Not known
- What glyph 0 looks like, and the exact look of the second L and R pictures.
- Whether the other language versions use the same fonts. This disc has one English table, and two Japanese fonts that are not loaded.
- Saving and loading option values was read from the code only, not run. View Moves, both tutorials and Quit > Yes were not run.
- No hook above has been built or tried.

## Quit to Desktop and the title's main menu (2026-12-25)
- Title main menu is state 0x0C: draw B53F0, input B5750. Block: +0 selected, +4 count, +8 up to 14 item numbers, +0x48 phase. Rows are at
  y 0.5 + 0.06 n, aligned by their top. Its idle timer (block 0 + 0x110C) starts the demo film. [R]
- Our item 0x41 "Quit to Desktop" is the last row there and in the pause menu. It asks first, with No selected, and closes the window. [R]
- The game's Pitch Axis (byte 0x42C2F8) is read in C9D90 only, so on the console it turns the gun form's aim and nothing else. The port uses it
  for the camera in play too, as it does its own "Invert camera Y". [R]
