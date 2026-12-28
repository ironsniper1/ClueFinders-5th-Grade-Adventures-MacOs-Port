# Engine notes

How the engine of ClueFinders 5th Grade works, and which behaviour of the original each part follows. Names such as `RQueue::halt` are those of the decompile (see [DECOMPILE_NOTES.md](DECOMPILE_NOTES.md)).

- [Layers](#layers)
- [Script engine](#script-engine)
- [Scenes and state](#scenes-and-state)
- [Things on the screen](#things-on-the-screen)
- [Animations](#animations)
- [Characters](#characters)
- [Actions and queues](#actions-and-queues)
- [Puzzles](#puzzles)
- [The single activities' classes](#the-single-activities-classes)
- [Backpack](#backpack)
- [LapTrap, dialogs and the sign-in screen](#laptrap-dialogs-and-the-sign-in-screen)
- [Text](#text)
- [Colours](#colours)
- [Sound](#sound)
- [Movies](#movies)
- [Saves](#saves)
- [Leaving the game](#leaving-the-game)
- [The Windows layer](#the-windows-layer)
- [Speed](#speed)
- [Not checked](#not-checked)

## Layers

| Layer | In the original | Here |
|---|---|---|
| Game content | 22 compiled scripts, 120 resource archives, 41 movies | the same files, unchanged |
| Game classes | `RPuzzle`, `RLapTrap`, `RBackPack`, `RCharacter`, `RWorldPort` ... | `script/natives.c` |
| Engine | `OMApp`, `OMTrinket`, `OMAnimation`, `OMCanvas`, `OMSound`, `YThread` / `YHeap`, `OMResMgr` | `script/vm.c`, `engine/`, `rsc/` |
| System | Win32, GDI, DirectDraw, waveOut, Smacker | `platform/platform.h` and its backends |

The decompile was the specification. None of its output is compiled here: it is some 4,900 functions of x86-shaped C with Windows calls and compiler internals.

## Script engine

`mps.c` loads a compiled script and `vm.c` runs it, after `YThread::step`: assign, call, procedure, return, if, branch, jump, for, play, set, get, command, drop, wait, yield, relay, exit.

- **Events are interrupts.** An object's event is queued and its handler runs in the next pass, with `RECEIVER` set to the object.
- **Variables** are found by name. `a.i` looks up the variable `i` for the second part. An unset variable's value is its own name, also inside expressions (`YVariable::value`), and scripts rely on it.
- **Expressions** (`YHeap::polish`) have three tiers: `+ - < > = #`, then `* / \ % @ ^`, then the unary `~ $`. Each goes from left to right. `$` evaluates text as an expression: `"5" + "+4"` gives 9. `a@b` is the position of a in b.
- **Slices:** `text|n` is the text from character n, `text|n|m` is m characters from there, `text||m` is the last m.
- **Text that starts like a number is a number** in arithmetic (`YVariable::set`).
- **Object copies:** `a=b` copies the object b holds, `a=&b` refers to it. Assigning to a variable that owns an object deletes the object.
- **`for i from to step`** keeps its own counter, limit and step, read once at its start.
- **`drop [ name`** drops every `name.x`.
- **Procedure parameters** are ordinary variables, set from the call's arguments one after another.
- **Faults in the scripts:** the original skips a `set` on something that isn't an object, and so does this engine. `script_faults` in `vm.c` lists the known places, so that they aren't counted as errors.
- **Not copied:** with the limit of a `for` on the wrong side of its start, the original runs until its 16-bit counter wraps. Here the body doesn't run.

## Scenes and state

- **`RResourcePort`** activates and drops the archives the scenes name. The cache calls do nothing, because everything loads when it is first used.
- **`RScenePort`** has a scene's palette, background and music, `goToBlack` / `displayScreen`, screen shakes and global timers.
- **`relay`** only notes the next script. After the frame's events the old scene's actions and sounds stop (not the music), its objects and variables go, and the new script runs.
- **`RWorldPort`** is what outlives a scene: places visited, and for each player and activity the level, puzzle and last 20 guesses. `autoLevel` moves the level from the last 10 guesses.
- **`RDatasetBank`** reads the puzzles' text files. `&&` ends a level, `&` ends a puzzle, `;` starts a comment. The directives `comment=`, `endOfDataset=`, `endOfLevel=`, `defaultFilter=` and `lineFilter` change this.
- **Tremors:** in the story one comes every 1482 seconds, and 10 seconds later at a time while someone speaks or the quit dialog is open.

## Things on the screen

`trinket.c` keeps a scene's things ("trinkets" in the original) in z order. The scripts use a space of 672×512, of which (16, 16) to (656, 496) is shown.

- Only changed areas are drawn again: up to 32 rectangles, merged where they overlap.
- A press goes to the topmost visible, touchable thing with an opaque pixel under the pointer. The same one gets the release.
- A press on a movable thing puts it in front of the others with the same z (`OMTrinket::trTop`).
- The cursors are pictures of the game (`ASEQ` 4061 to 4076). Things name the one shown over them and the one shown while they are held.

## Animations

`aseq.c` reads `ASEQ` data and `anim.c` plays it. An animation has sequences of steps, and a step shows a run-length-encoded picture (a cel) at an offset, or is a command:

| Step | Meaning |
|---|---|
| 0 and up | show this cel |
| -1 | hide and stop |
| -2 | go back to the start |
| -4 | pause when no repeats are left |
| -101 | play a sound |
| -500 and below | tell the script |

- **One clock:** all animations step together every 125 ms, at most one step a tick, and never catch up on lost time (`anim_TickFrameClock`). Of the 1,114 animations, 1,109 ask for 8 steps a second; the clock holds the other five to it.
- A new animation that opens with a pause shows its first frame.
- `attachSound` puts a sound step before a frame in the animation's own copy of its sequence.
- An animation keeps its own repeat count. Playing it again only takes it out of its pause.

## Characters

`RCharacter` is a set pose with other animations laid over it.

- **Speech:** the layers (lips, arms, body) follow the lists that come with each speech (`LIPS`, `LIP2` to `LIP4`), play once and hold their last picture. A second speech for someone who is busy is refused.
- **Fidgets:** one at a time for each character. In a group each has a turn before one repeats. Blinks come every 3 to 5 seconds and larger movements every 45 to 60, as the scripts say.
- **Place:** some layers stand where the set pose is and others at their own stored place (`registerSpeechToSettle` and the like).

## Actions and queues

`RQueue` runs actions one after another, `RCompositeAction` runs them together, and `RRandomAction` runs one of them. With `useAllBeforeRepeat`, each has a turn before one repeats.

- `halt` stops at the first action that may not be interrupted. The properties and methods it skips are still applied, as in the original, because the scripts depend on it.
- Each action knows whether it may be interrupted; the word that says so has another place for each kind of action (`make_action`).
- Pausing a queue pauses its sounds.

## Puzzles

`RPuzzle` holds answers (what you drag) and containers (where they go).

- Dropping an answer puts it in the container that covers most of it, or sends it home.
- After a drop come, in this order, `containersFull`, `answersUsed`, then `puzzleSolved` or `puzzleWrong`.
- A puzzle is solved when all containers of one solution list are, or simply all containers if there are no lists.

| Container | Used in | What it does |
|---|---|---|
| `RAttributeContainer` | Sulfur River, Shark Crossing, Spelling Catwalks and others | holds one answer, right if the attributes match |
| `RVerticalContainer` | CrypTile Stories | a column of strips that close up |
| `RStackingContainer` | Tube Cavern | a pile with a sum. Its `isFull` is the wrong way round in the original, and here too |
| `RGridContainer` | In the Minisub | pieces that cover cells of a grid |

## The single activities' classes

- **`RIWS2Map`** (Poison Garden) draws the way over the map up to the first wrong point, then on in the colours for right and wrong.
- **`RVMASimulator`** (Biosphere Chambers) is a 31×31 grid whose edges join, with 200 steps in 20 seconds. A predator eats a neighbouring prey or moves, breeds when old enough, and dies after 3 steps without food. Then each prey moves or breeds. The puzzle is solved if both kinds are left at the end. `RGraph` draws the numbers.
- **`RSndWave`** (In the Minisub) plays a sound and shows its samples as a moving line. The line is drawn as GDI draws a pen 2 pixels wide.

## Backpack

`RBackPack` has four pouches with tabs, items with counts, dragging an item out, and dragging the whole pack. Positions, pictures and sounds come from tables in the original program.

## LapTrap, dialogs and the sign-in screen

- **`RLapTrap`** has 16 pages, from `laptrap_State0` to `15`. What a button does waits for the next update, because it often frees the button.
- Changing the level of the activity being played asks first.
- The map lets you go only to places you have visited.
- **`RSelList`** is the players' list: up to 99 names of up to 16 letters. It finds names as you type and makes the first letter of each word a capital.
- While a dialog is open, keys don't reach the scene.

## Text

The scripts ask for TrueType fonts by name, and `STARTUP.MPS` names one of the game's own bitmap fonts (`NFNT` 4100 to 4114) for each name, style and size. This engine always uses those.

## Colours

`palette_to_screen` in `aseq.c` gives what the original shows, not what the files hold: entries 10 to 245 get 0.13 more brightness, and entries 0 to 9 and 246 to 255 are always the Windows system colours.

## Sound

The mixer (`mixer.c`) joins 8-bit sounds and the movies' sound into 16-bit stereo at 22,050 Hz. Sounds at 11,025 Hz are doubled. `soundbank.c` keeps the sounds in use and drops the one unused for longest. Music pauses during scene changes and movies.

## Movies

`smk.c` decodes Smacker 2 pictures, palettes and sound. `movie.c` plays them by the clock; if the sound falls behind, the pictures wait for it. While a movie plays, the scene's clock stands still, the cursor is hidden and other sounds wait. The next picture is prepared in small parts between two pictures.

`MVHUB1.SMK`, which the hub's script names, isn't on the disc.

## Saves

`save.c` writes when the original does (`save_WriteAll`): at every scene change and at the end, if something changed. The text (`natives_save_text`) holds each player's name, backpack, levels, puzzles, visits, guesses and every property the scripts add.

Two files take turns. Each starts with a header of 64 bytes: a number, the length, a CRC-32 and an id. The latest good one is read. Files from a later version, or with another id, aren't written over.

## Leaving the game

However the game is left, the scene ends, sound stops, the screen goes black and `MVAdExit.smk` plays (`app_RunAndPlayExitMovie`), while the players are saved.

## The Windows layer

`platform/win32/plat_win.c`:

- **Picture:** the 8-bit picture goes to the window through GDI (`StretchDIBits`, nearest neighbour). The window opens at the largest whole multiple of 640×480 that fits the desktop. The program is DPI aware, so Windows doesn't blur it.
- **Time:** `QueryPerformanceCounter`. A frame lasts 1/60 s. The clock stands still while the window is moved or resized, since Windows holds the program up then.
- **Mouse:** presses and moves are queued. A frame ends at a press or release, so that a quick click isn't lost and a press counts where it happened.
- **Keys** are passed on by the names `RKbdInp` gives them: `Backspace`, `Delete`, `Return`, `Enter` (number pad), `PageUp`, `Esc`, `Ctrl-R` ...
- **Sound:** `waveOut` with 8 buffers of 512 frames (186 ms). Without a device, the sound is thrown away at the right speed, so that movies and speech keep their time.
- **Files:** paths may have any characters on Windows 10 (1903) and later, where the manifest asks for UTF-8.

## Speed

A frame's work takes about 0.3 ms on a desktop PC, of the 16.7 available. `cf5.log` gives the figures every 5 seconds.

## Not checked

- The whole story on Windows in one go, and rounds 2 and 3 of Biosphere Chambers.
- LapTrap's map inside the volcano and its last secret page.
- The open holes in `ICLUE1` and `ICLUE2` after their animation follow the code, but weren't compared with the original running.
- Windows versions other than 10, a PC without a sound device, a real CD.
