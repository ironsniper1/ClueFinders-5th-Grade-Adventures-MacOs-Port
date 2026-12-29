# ClueFinders 5th Grade Adventures: Engine Rebuild

![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)

A from-scratch C rebuild of the engine behind **The ClueFinders 5th Grade Adventures: The Secret of the Living Volcano** (The Learning Company, 1999), so the original game runs on modern 64-bit Windows and on macOS, with no installer, no compatibility mode, no DirectDraw and no 8-bit display mode.

The engine is written fresh from a full Ghidra decompilation of the original `5THAD32.EXE`. It loads the game's own data files unchanged: compiled scripts, resource archives, animations, lip-sync lists, sounds, bitmap fonts and Smacker movies. The original program is neither used nor needed.

> **The game itself is not included.** This repository contains only the new engine, its tests and the reverse-engineering tools. You need your own copy of the original CD-ROM to play.

- One 64-bit `CF5.exe` for Windows 7 to 11, about 340 KB. No extra DLLs and no third-party libraries.
- One `CF5.app` for macOS 10.13 and later, Intel and Apple silicon, under 1 MB. System frameworks only.
- A resizable window or borderless full screen, always 4:3, with sharp pixels.
- Story mode and practice mode, all ten activities, movies, speech with lip sync, music, saved players.
- A second, headless build for Linux / WSL / macOS that plays the game from a script on a virtual clock and saves pictures, for testing.

---

## Contents

- [Status](#status)
- [Getting the game running](#getting-the-game-running)
- [Controls](#controls)
- [Command-line options](#command-line-options)
- [Saved players, settings and log](#saved-players-settings-and-log)
- [Building](#building)
- [How it works](#how-it-works)
- [Source guide](#source-guide)
- [Scenes and activities](#scenes-and-activities)
- [Testing with the headless build](#testing-with-the-headless-build)
- [Differences from the original](#differences-from-the-original)
- [Reverse-engineering tools](#reverse-engineering-tools)
- [Troubleshooting](#troubleshooting)
- [Contributing](#contributing)
- [License](#license)
- [Legal](#legal)

---

## Status

Every script class the scenes use is implemented, and all 22 scene scripts run without script errors.

| Area | State |
|---|---|
| Opening movies, title, sign-in screen, new / returning / deleted players | done |
| The hub, the island and underwater scenes, characters, fidgets, hot spots, travel | done |
| Speech with lip sync, music, ambient sounds, the tremors of the story | done |
| All ten activities, with their levels and automatic leveling | done |
| The backpack: pouches, tabs, items, dragging things out of it | done |
| LapTrap: menu, settings, map, levels and progress, ClueFinders Club, credits, choose an activity | done |
| Movies (Smacker video and sound), skipping them, the quit dialog over them, the exit movie | done |
| Saving and loading players | done |
| Windows and macOS programs: window, full screen, mouse, keyboard, sound | done, and new: see below |

### What was checked

| Check | Result |
|---|---|
| Every scene, in practice and story mode, in the test build (`tests/all_scenes.sh`) | **44 of 44** runs with 0 script errors |
| AddressSanitizer and UndefinedBehaviorSanitizer in those runs | **0** reports |
| Smacker movies compared with the game's own `SMACKW32.DLL`: pixels and palette | **9,033 of 9,033** frames of 41 movies the same |
| Movie sound compared with FFmpeg | the same in all 40 movies that have sound |
| Animation steps timed over the scenes and activities | **100,195** steps, none early, out of order or out of place |
| Colour correction compared with the original's formula | the same for all 2<sup>24</sup> colours |

Puzzles were solved with scripted input in the test build, among them Sulfur River and Shark Crossing at all four levels in both modes, CrypTile Stories at all four levels, and puzzles of the other activities.

### What to know before you play

- **The Windows layer is the newest part.** The start, sign-in, saving and loading, several scenes, clicking, dragging, window sizes, full screen, sound and leaving the game were tried on Windows 10. The rest of the engine is the same code that the test build runs, but nobody has yet played the whole story on Windows in one go.
- **The macOS layer is newer still.** On an Intel Mac with macOS 13 these were tried with scripted input: the start, sign-in, saving and loading, movies, dragging, window sizes, full screen and leaving the game. The Apple silicon half of the app is built but hasn't been run, and nobody has played the story through on a Mac.
- Sound with no sound device, other versions of Windows, and running from a real CD haven't been tried.
- It was developed with the **2001 re-release** of the CD. Other editions are untested.

---

## Getting the game running

1. [Build `CF5.exe`](#building).
2. Give it the game's files, in one of these ways:
   - **A copy of the CD (recommended):** copy the CD's `RSC` and `scripts` folders to a folder on your PC and put `CF5.exe` in the same folder.
   - **The CD or a mounted image:** put it in the drive and run `CF5.exe` from anywhere.
3. Run `CF5.exe`.

A folder set up the first way looks like this:

```
ClueFinders5\
├── CF5.exe
├── RSC\          art, sounds, fonts and palettes (.RSC), movies (.SMK)
└── scripts\      compiled game scripts (.mps) and puzzle data (.txt)
```

The two folders take about 330 MB. If you copy the CD's `HD` folder too, the window uses the original game's icon from it.

### On a Mac

1. [Build `CF5.app`](#building).
2. Copy the CD's `RSC` and `scripts` folders to a folder on your Mac and put `CF5.app` in the same folder, or start the app and pick the folder when it asks.
3. Open `CF5.app`.

The CD is a mixed Mac and Windows disc. Since macOS 10.15 the Mac half can't be opened, so an image of the CD may not mount ("no mountable file systems"). The Windows half, which has the game, can still be copied out of the image in Terminal:

```sh
mkdir -p ~/Games/ClueFinders5 && cd ~/Games/ClueFinders5
tar -xf "/path/to/the CD image.iso" RSC scripts HD
```

`HD` is only needed for the icon.

### Where it looks for the files

The first of these that holds the game wins:

1. the folder given with `--data`
2. the folder `CF5.exe` is in, then up to three folders above it
3. the folder you picked last time (kept in `cf5.ini`)
4. the top level of every local drive, CD drives first
5. a folder you pick in a dialog

On a Mac, the inside of the app comes second (see `make mac-package`), and in step 4 it looks at the top level of every local volume, read-only ones such as CDs first.

A folder counts if it has `RSC\COMPRE.RSC`, `scripts\STARTUP.MPS` and `scripts\ICLUE1.mps`. The 4th Grade CD, which has folders of the same names, is not mistaken for this game.

---

## Controls

| Input | What it does |
|---|---|
| Mouse, left button | everything: click, and drag puzzle pieces and backpack items |
| Keyboard | type a player's name on the sign-in screen |
| Backspace, Delete | erase while typing a name |
| Up, Down, Page Up, Page Down | move through the list of players |
| Enter | start the game on the sign-in screen; skip a speech or a movie elsewhere |
| Space | skip a speech or a movie |
| Esc | ask to leave the game, also during a movie |
| Ctrl+R | delete the selected player on the sign-in screen (it asks first) |
| Alt+Enter or F11 | full screen on or off |
| Shift+Esc | leave full screen |
| Alt+F4, or the window's X | leave at once; players are saved first |

On a Mac, these are different:

| Input | What it does |
|---|---|
| Ctrl+Cmd+F, Option+Return, F11, or the green button | full screen on or off |
| Cmd+Q, Cmd+W, or the red button | leave; players are saved first |

In the scenes, click **LapTrap** for the menu, and the **backpack** to open it. When the game closes it plays its short exit movie, as the original does. A click or a key ends that movie.

---

## Command-line options

| Option | What it does |
|---|---|
| `--data <folder>` | the folder that holds `RSC` and `scripts` |
| `--fullscreen` | start in full screen |
| `--script <NAME.mps>` | for development: start in one scene, for example `--script IBA.mps` |
| `--trace` | for development: write every script event to `cf5.log` |

```powershell
CF5.exe --data "D:\Games\ClueFinders5" --fullscreen
```

On a Mac, in Terminal:

```sh
CF5.app/Contents/MacOS/CF5 --data ~/Games/ClueFinders5 --fullscreen
```

---

## Saved players, settings and log

| File | What it holds |
|---|---|
| `cf5-players-1.sav`, `cf5-players-2.sav` | the players: names, progress, levels, puzzles, backpack |
| `cf5.ini` | the game folder you picked, if you used the dialog |
| `cf5.log` | the last run: folders in use, scenes, movies, speed, errors |

They go in the folder `CF5.exe` is in. If that folder can't be written to (Program Files, for example), they go in `%LOCALAPPDATA%\CF5`. On a Mac they are always in `~/Library/Application Support/CF5`.

Players are saved at every change of scene and when the game closes, as in the original. The two save files take turns, and each has a number and a checksum, so if a write is cut short the one before it is still good. **To back up or move your players, copy both files.**

The files are this engine's own format, the same on Windows and macOS. They can't be exchanged with the original program.

---

## Building

The engine is plain C (`-std=gnu99`) with no third-party libraries. `CF5.exe` is cross-compiled with mingw-w64 GCC and needs only system DLLs. The easiest way on Windows is WSL.

**On Windows, with WSL.** Install WSL once, from an administrator PowerShell, then restart if it asks you to:

```powershell
wsl --install -d Ubuntu
```

**In the Ubuntu window, or on any Debian / Ubuntu Linux:**

```sh
sudo apt update
sudo apt install make gcc gcc-mingw-w64-x86-64
cd /path/to/this/repository/engine      # under WSL, C:\ is /mnt/c
make windows
```

The result is `engine/build/CF5.exe`.

**On a Mac.** Install Apple's command line tools once with `xcode-select --install`, then:

```sh
cd /path/to/this/repository/engine
make mac
```

The result is `engine/build/mac/CF5.app`. To put the game's files and icon inside the app, so it runs on its own, give it a copy of the CD with its `RSC`, `scripts` and `HD` folders:

```sh
make mac-package GAME=~/Games/ClueFinders5
```

That makes `ClueFinders 5th Grade Adventures.app` and a `.zip` of it in `build/mac`. **It contains the game: keep it for your own Macs, and don't publish it.**

| Target | Result |
|---|---|
| `make windows` | `build/CF5.exe`, stripped and statically linked |
| `make mac` | `build/mac/CF5.app`, for Intel and Apple silicon |
| `make mac-package GAME=folder` | the same with the game inside, and a `.zip` |
| `make headless` | `build/cf5-headless`, the test build, with memory and undefined-behaviour checks |
| `make tools` | `build/mpsrun`, `build/smkcheck`, `build/aseqdump` |
| `make all` | the Windows program, the test build and the tools |
| `make clean` | deletes `build/` and `out/` |

`make headless CHECK=` builds the test program without the checks, which is faster. All targets build without warnings with the GCC versions in Ubuntu 26.04. Visual Studio isn't supported.

---

## How it works

The original is a Visual C++ 6 program. Most of the game isn't in it: rooms, dialogue and puzzle rules are in compiled scripts (`.mps`), written in the studio's own language. A script creates objects of built-in classes (a character, a puzzle, a queue of actions), sets their properties, tells them to play something, and waits for their events. The engine supplies those classes and has to behave exactly as the scripts expect.

```
        your game CD                              this project
 ┌──────────────────────┐        ┌──────────────────────────────────────────┐
 │ scripts\*.mps, *.txt │ ─────► │ script engine (vm.c, mps.c)              │
 │                      │        │   creates and drives the game's classes  │
 │                      │        │   (natives.c)                            │
 │ RSC\*.RSC            │ ─────► │ resources (ne.c): animations, palettes,  │
 │                      │        │   fonts, sounds, lip-sync lists          │
 │ RSC\*.SMK            │ ─────► │ Smacker decoder (smk.c, movie.c)         │
 └──────────────────────┘        │                                          │
                                 │ 640×480 8-bit picture + 22,050 Hz sound  │
                                 └───────────────────┬──────────────────────┘
                                                     │ platform.h
                                   ┌─────────────────┴───────────────────┐
                                   │ plat_win.c  plat_mac.m  plat_host.c │
                                   │ Windows     macOS       tests       │
                                   └─────────────────────────────────────┘
```

**Startup.** `game.c` starts `STARTUP.MPS`, which plays the logo and the opening movies and hands over to the sign-in screen. From there each script names the next (`relay`).

**One frame**, 60 times a second:

1. take the mouse and keyboard input
2. run the script until it waits, up to 20,000 instructions
3. hand clicks and keys to the object under the pointer or the open dialog
4. move on characters, actions, puzzles and animations, or the movie
5. run the scripts' event handlers
6. change scene if a script asked for it, and save the players
7. mix the sound, redraw the parts of the picture that changed, add the cursor, show it

**Animations** run on their own clock of 8 steps a second, as in the original, so a character moves at the same speed on any computer.

### The game's file types

| Type | Contents |
|---|---|
| `.mps` | a compiled script: instructions, words, a table of names |
| `.RSC` | a 16-bit Windows (NE) resource file with `ASEQ` animations, `RRGB` palettes, `WAVE` sounds, `NFNT` fonts and `LIPS` lip-sync lists |
| `.SMK` | a Smacker movie: 8-bit pictures at 8 a second, with palette changes and sound |
| `*dat.txt` | the puzzles' data as plain text |

More detail on each part, and on the original behaviour it follows, is in [`docs/ENGINE_NOTES.md`](docs/ENGINE_NOTES.md).

---

## Source guide

About 14,000 lines, in `engine/src/`. Comments name the original's classes and functions, so any behaviour can be traced back to the decompile.

| File | What it does |
|---|---|
| `game.c` | the main loop, scene changes, leaving the game |
| `save.c` | saving and loading, with two files that take turns |
| **`script/`** | |
| `mps.c` | loads compiled scripts |
| `vm.c` | the script engine: variables, expressions, procedures, events, objects |
| `natives.c` | all the classes the scripts use (see below) |
| **`engine/`** | |
| `trinket.c` | things on the screen: order, drawing, changed areas, which one is under the pointer |
| `anim.c` | playing animations |
| `bake.c` | prepares large backgrounds ahead of time |
| `nfnt.c` | the game's bitmap fonts |
| `mixer.c`, `soundbank.c` | the sound mixer; loading and keeping sounds |
| `movie.c` | playing movies in step with their sound |
| **`rsc/`** | |
| `ne.c` | reads `.RSC` files |
| `aseq.c` | animation data, drawing its pictures, palettes |
| `wave.c` | `WAVE` sounds |
| `smk.c` | the Smacker decoder |
| `files.c` | opens files whatever their upper and lower case |
| **`platform/`** | |
| `platform.h` | the only interface to the system: picture, input, time, sound, saves, files |
| `win32/plat_win.c` | Windows: window, GDI drawing, mouse and keys, waveOut sound, finding the game; the program's `main` |
| `macos/plat_mac.m` | macOS: window, Core Animation drawing, mouse and keys, Audio Queue sound, finding the game; the program's `main` |
| `macos/pe_icon.h` | takes the icon out of the original program |
| `host/plat_host.c` | the test platform: virtual clock, scripted input, pictures as BMP |

### The script classes in `natives.c`

| Group | Classes |
|---|---|
| Scenes and state | `RResourcePort`, `RScenePort`, `RWorldPort`, `RPreData` |
| On screen | `RAnimation`, `RCharacter`, `RHotSpot`, `RText`, `RPButton`, `RDialog`, `RSelList`, `RKbdInp`, `OMMultiTrinket` |
| Actions | `RQueue`, `RCompositeAction`, `RRandomAction`, and the actions they hold: delays, sounds, speech, animations, properties, movies |
| Puzzles | `RPuzzle`, `RDatasetBank`, `RGraphicAnswer`, `RGraphicTextAnswer`, `RDoubleGraphicTextAnswer`, `RAttributeContainer`, `RVerticalContainer`, `RStackingContainer`, `RGridContainer` |
| Single activities | `RIWS2Map` (the map), `RVMASimulator` and `RGraph` (predator and prey), `RSndWave` (the oscilloscope) |
| The rest | `RBackPack`, `RLapTrap`, `RSmackerMovie` |

---

## Scenes and activities

The scripts have short names, handy with `--script`:

| Script | Activity | What you do |
|---|---|---|
| `IBA` | Sulfur River | geometry and logic: bridge the river with stones whose shapes match |
| `WBA` | Shark Crossing | arithmetic and logic: bridge the water with stones that hold the right sums |
| `IMA` | Faces within the Face | math functions: send number tiles through the statues |
| `WMA` | Fish within the Fish | word transformations: build words by sending them through the fish |
| `WWS2` | Tube Cavern | fractions: fill the tubes with pieces that make a whole |
| `VBA` | Spelling Catwalks | spelling: put the letter tiles in order |
| `IWS1` | CrypTile Stories | reading: sort the strips of two mixed-up stories |
| `VMA` | Biosphere Chambers | ecology: keep predators and prey in balance |
| `WWS1` | In the Minisub | electrical circuits: complete the circuit with batteries and wires |
| `IWS2` | Poison Garden | map reading: find a way that keeps to the rules |

| Script | Scene |
|---|---|
| `STARTUP`, `SIGNIN` | the opening movies; the sign-in screen |
| `HUB` | the beach where the story starts |
| `ICLUE1`, `ICLUE2`, `ICLUE4`, `ICLUE5` | places on the island |
| `WCLUE1`, `WCLUE2`, `WCLUE4`, `WCLUE5` | places under water |
| `End` | the ending |

---

## Testing with the headless build

`cf5-headless` runs the same engine with no window. Time is virtual, so a minute of play takes a few seconds, and the same input always gives the same pictures. It needs the game's files too. It is set up with environment variables:

```sh
cd engine
make headless
CF5_DATA=/path/to/game CF5_CLICKS=2500:240:448 CF5_SHOTS=2000,4500 CF5_END=5000 build/cf5-headless SIGNIN.MPS
```

That opens the sign-in screen, clicks Practice Mode after 2.5 seconds, and writes `shot_02000.bmp` and `shot_04500.bmp` in the current folder. The log goes to the screen.

| Variable | What it does |
|---|---|
| `CF5_DATA=folder` | the game's folder (default: `data` in the current folder) |
| `CF5_END=ms` | leave the game at this time (default 30000) |
| `CF5_SHOTS=ms,ms,...` | save pictures at these times |
| `CF5_CLICKS=ms:x:y,...` | click |
| `CF5_DRAGS=ms:x1:y1:x2:y2,...` | drag from one point to another in half a second |
| `CF5_KEYS=ms:code,...` | press a key by its character code: 32 Space, 13 Enter, 8 Backspace, 27 Esc, 18 Ctrl+R |
| `CF5_PC=1` | behave as the Windows program: no on-screen keyboard and no self-test clicks |
| `CF5_SEED=n` | start the random numbers here; without it every run is the same |
| `CF5_WORLD=name:n,...` | set the game's state first: `inGame:1` (story) or `inGame:0` (practice), `visitedCount.IWS2:1`, `currentLevel.IWS2:2`, `currentDataset.IWS2:5` |
| `CF5_ITEMS=item:count,...` | put items in the backpack |
| `CF5_PLAYERS=Ann,Bob` | put players in the sign-in list |
| `CF5_SAVE_DIR=folder` | save players there; without it nothing is saved |
| `CF5_TIMERS=ms` | make the story's tremors come this often |
| `CF5_TRACE=1` | log every script event |
| `CF5_OVERLAP=1` | list pictures that cover each other |
| `CF5_DISK=n` | read movies at this many KB a second |

Without `CF5_PC=1`, a scene started by name clicks some of its own characters now and then until it gets input.

### Test programs

```sh
tests/all_scenes.sh  /path/to/game      # every scene in both modes: script errors, missing features, memory faults
tests/all_scripts.sh /path/to/game      # every script alone in the script engine, and what it asks for
build/smkcheck  /path/to/game/RSC/MVOP1.smk out.raw   # checksums of each movie frame, and the sound
build/aseqdump  /path/to/game/RSC/COMPRE.RSC 4061     # the steps of one animation
build/mpsrun    /path/to/game/scripts/ICLUE1.mps      # one script with every class stubbed
```

`all_scenes.sh` reports 5 stubbed calls in `WWS2`: its script sets a property (`kBubblesZ`) that the engine doesn't have.

To check that a change alters nothing else, save a set of pictures before it and compare them afterwards. Don't commit them: they are pictures of the game's art.

---

## Differences from the original

The goal is to match the original, odd behaviour included. These are the known exceptions:

- **Fonts.** The original asks Windows for TrueType fonts in some places. This engine always uses the bitmap fonts that come with the game.
- **Saves** are in a new format, in two files that take turns.
- **Random numbers** come from another generator, so the same start doesn't give the same puzzles as the original.
- **A sound that can't be loaded** ends its action at once, where the original could wait for ever.
- **The assessment program's levels file** (`CF5PLS.TXT`), made by a separate program, is never read.
- The four words `signal`, `addSignals`, `collecting` and `rate` of the movie class are missing. No script uses them.

Kept on purpose, because the original does the same: scene changes cut to black without a fade, music doesn't fade, and in Poison Garden a click that skips the line being drawn can leave Joni behind the map until she next moves.

---

## Reverse-engineering tools

`decompile/` holds what was used to take the original program apart with [Ghidra](https://ghidra-sre.org/) 12.2 (headless). Every byte of the program's code section is accounted for, and every function has a name with a note of the evidence for it.

| Folder | Contents |
|---|---|
| `ghidra-scripts/` | the pipeline (`full-pipeline.ps1`) and its Java scripts: function recovery, junk removal, coverage, C export; classes and structures of a Visual C++ 6 program without RTTI; calling conventions; applying names |
| `tools/` | PowerShell, C# and Java tools: unpack `.RSC` archives, convert animations, fonts and movies, decompile and recompile `.mps` scripts, match functions with the 4th Grade game and with the launcher's DLLs, plan names |
| `notes/` | the tables those scripts read: names, classes, fields and calling conventions, each with its evidence |

**The decompiled output is not included**, and neither are the game's binaries. To make it from your own copy:

1. Set `GHIDRA_HOME` to your Ghidra folder and `JAVA_HOME` to a JDK.
2. Copy `HD\Win\5THAD32.EXE` from the CD to `decompile\bin`.
3. Run the pipeline:

```powershell
decompile\ghidra-scripts\full-pipeline.ps1 5THAD32.EXE
```

The passes that name functions and types come after that. [`docs/DECOMPILE_NOTES.md`](docs/DECOMPILE_NOTES.md) lists them in order, with what each one found. The `Match-Cf4*` tools compare with a decompile of the 4th Grade game; set `CF4_DECOMP` to its folder.

---

## Troubleshooting

| Problem | What to try |
|---|---|
| "The game's files weren't found" | Check that `RSC` and `scripts` are together in one folder, then put `CF5.exe` there or use `--data`. |
| "That folder doesn't hold the game" | Pick the folder that contains `RSC` and `scripts`, not one of those two. |
| Windows warns about an unknown program | New, unsigned programs often set this off. Build it from this source yourself, so you know what is in it. |
| macOS says the app can't be opened or checked | It has no Apple developer signature. If you copied it from another Mac, right-click it and choose Open, or on newer versions allow it in System Settings, Privacy & Security. |
| The CD image won't mount on a Mac | See [On a Mac](#on-a-mac). |
| No sound | Check that the computer has a working output device, then restart the game. `cf5.log` says if none was found. |
| "Progress is not saved" at the bottom of the picture | The save files can't be read or written. The first line of `cf5.log` says which folder is used. |
| Nothing happens when it is started a second time | Only one copy runs at a time; the running one comes to the front. |
| Something looks or acts wrong | Run with `--trace`, repeat it, and look at `cf5.log`. |

---

## Contributing

Bug reports are most useful with the scene, what you did, what the original game does there, and `cf5.log` from a run with `--trace`. The log shows folder paths from your PC, which can include your Windows user name, so check it before posting.

- **Match the original.** If the original does something odd, so should this engine. Explain any deliberate difference in a comment.
- **Keep the system out of the engine.** Anything specific to Windows belongs in `plat_win.c`, and to macOS in `plat_mac.m`, behind `platform.h`. A port to another system is a new folder in `platform/`. Some comments and messages mention a PlayStation 2 and a memory card: the engine has such a layer too, which isn't part of this repository.
- **Never commit the game's files**, or anything made from them, such as pictures. `.gitignore` blocks the usual ones.

---

## License

The engine source, tests and tools in this repository are licensed under the **GNU General Public License v3.0** (see [`LICENSE`](LICENSE)). You may use, study, change and share them, as long as any distributed changes are also released under GPL-3.0 with their source.

The license covers only the code in this repository, not the original game or its files.

## Legal

This is an independent, non-commercial preservation project. It is not affiliated with or endorsed by The Learning Company or any current rights holder. "The ClueFinders" is a trademark of its respective owner.

No original game data, art, audio, video or program files are distributed here. The engine is new code that reads the original files, which you must supply from a copy you own.
