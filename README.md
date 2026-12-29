# ClueFinders 5th Grade Adventures: macOS Port

![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)
![Platform: macOS 10.13+](https://img.shields.io/badge/macOS-10.13%2B-lightgrey.svg)

A native macOS app that plays **The ClueFinders 5th Grade Adventures: The Secret of the Living Volcano** (The Learning Company, 1999) from your own copy of the game CD. There is no Windows emulator, virtual machine or original program involved.

This is the Mac port of the [ClueFinders 5th Grade Adventures Engine Rebuild](https://github.com/ironsniper1/ClueFinders-5th-Grade-Adventures-Engine-Rebuild), a from-scratch engine in plain C, written from a full decompilation of the original `5THAD32.EXE`. The engine loads the game's own files unchanged: scripts, art, animations, lip-sync lists, sounds, fonts and movies. This repository adds the Mac window, input, sound, saving and app packaging. The Windows version and the engine's tests and reverse-engineering tools are here too.

- **Universal:** one app for Intel Macs (macOS 10.13 or later) and Apple silicon Macs (macOS 11 or later).
- **Sharp picture:** clean pixels on Retina screens, in a resizable window or full screen, always 4:3.
- **The whole game:** story and practice mode, all ten activities, movies, speech with lip sync, music and saved players.
- **Nothing to install:** the app is under 1 MB and uses only the frameworks that come with macOS.
- **Self-contained if you like:** one command makes an app with your game files and the game's icon inside.

> **You need the original game.** This repository holds source code only. It has none of the game's scripts, art, sound, movies or programs, and it does nothing useful without them.

---

## Contents

1. [Quick start](#quick-start)
2. [Getting the files off the CD](#getting-the-files-off-the-cd)
3. [Playing](#playing)
4. [Making a self-contained app](#making-a-self-contained-app)
5. [Saved players, settings and log](#saved-players-settings-and-log)
6. [Command-line options](#command-line-options)
7. [Troubleshooting](#troubleshooting)
8. [What works, and what hasn't been tested](#what-works-and-what-hasnt-been-tested)
9. [Building in detail](#building-in-detail)
10. [How it works](#how-it-works)
11. [Source guide](#source-guide)
12. [Scenes and activities](#scenes-and-activities)
13. [Testing with the headless build](#testing-with-the-headless-build)
14. [Differences from the original](#differences-from-the-original)
15. [Reverse-engineering tools](#reverse-engineering-tools)
16. [Contributing](#contributing)
17. [License](#license)
18. [Legal](#legal)

---

## Quick start

You need a Mac, about 1 GB of free space, and your own copy of the game CD or an image of it.

1. **Install Apple's command line tools**, if you don't have them. The full Xcode isn't needed.

   ```bash
   xcode-select --install
   ```

2. **Download this repository** with the green **Code** button on GitHub, or by cloning it. In Terminal, go to its `engine` folder:

   ```bash
   cd /path/to/ClueFinders-5th-Grade-Adventures-MacOs-Port/engine
   ```

3. **Build the app.** It takes a few seconds.

   ```bash
   make -j8 mac
   ```

4. **Copy the `RSC` and `scripts` folders** from your CD to a folder on your Mac, such as `ClueFinders5` in your home folder. If the CD or its image won't open, see [the next section](#getting-the-files-off-the-cd).

5. **Open the app**, and pick that folder when it asks. It remembers your choice.

   ```bash
   open build/mac/CF5.app
   ```

You can move `CF5.app` to your Applications folder afterwards.

---

## Getting the files off the CD

The game's folder should end up like this. Other files from the CD can be there too.

```
ClueFinders5/
├── RSC/              art, sound, fonts, palettes (.RSC) and movies (.SMK)
├── scripts/          compiled game scripts (.mps) and puzzle data (.txt)
└── HD/               optional: the game's icon is taken from HD/Win/5THAD32.EXE
```

`RSC` and `scripts` take about 330 MB, and `HD` another 32 MB.

### If a disc image won't open

The CD is an Apple / Windows hybrid. Since macOS 10.15 its Apple half (HFS) can't be read, so opening an image of it can fail with **"no mountable file systems"**. The Windows half, which holds the game, is still readable. There are two ways to copy it.

**The short way: unpack the image with `tar`.** It comes with macOS and reads disc images.

```bash
mkdir -p ~/ClueFinders5 && cd ~/ClueFinders5
tar -xf "/path/to/disc.iso" RSC scripts HD
```

With the 2001 edition of the CD, every file unpacked this way was compared with the disc and is the same. (The *4th* Grade disc is different: there, `tar` leaves out a file that the ending needs.) If you have another edition, or something seems to be missing, use the long way.

**The long way: mount the Windows half.**

1. Attach the image without mounting it:

   ```bash
   hdiutil attach -readonly -nomount "/path/to/disc.iso"
   ```

   The first line it prints starts with the name of the whole disc, such as `/dev/disk4`. Use your own name below.

2. Mount it, and copy what the game needs:

   ```bash
   mkdir -p ~/cf5cd ~/ClueFinders5
   mount -t cd9660 -o rdonly /dev/disk4 ~/cf5cd
   cp -R ~/cf5cd/RSC ~/cf5cd/scripts ~/cf5cd/HD ~/ClueFinders5/
   ```

3. Put the disc away:

   ```bash
   umount ~/cf5cd && hdiutil detach /dev/disk4
   ```

### Where the app looks

The first folder that holds the game wins:

1. the folder given with `--data`;
2. inside the app itself, if it is [self-contained](#making-a-self-contained-app);
3. the folder the app is in, then up to three folders above it;
4. the folder you picked last time;
5. the top level of every local volume, read-only ones (such as CDs) first;
6. a folder you pick in a dialog.

A folder counts if it has `RSC/COMPRE.RSC`, `scripts/STARTUP.MPS` and `scripts/ICLUE1.mps`. The 4th Grade CD has folders of the same names, but isn't mistaken for this game.

---

## Playing

| Input | What it does |
|---|---|
| Mouse or trackpad | everything: click, and drag puzzle pieces and backpack items |
| Keyboard | type a player's name on the sign-in screen |
| Delete | erase while typing a name |
| Up, Down, Page Up, Page Down | move through the list of players |
| Return | start the game on the sign-in screen; skip a speech or a movie elsewhere |
| Space | skip a speech or a movie |
| Esc | ask to leave the game, also during a movie |
| Ctrl+R | delete the selected player on the sign-in screen (it asks first) |
| Ctrl+Cmd+F, Option+Return, F11 or the green button | full screen on or off (macOS may keep F11 for itself) |
| Shift+Esc | leave full screen |
| Cmd+Q, Cmd+W or the red button | leave; players are saved first |

In the scenes, click **LapTrap** (the yellow flying robot) for the menu, the **backpack** to open it, and the red **radio** for help. When the game closes it plays its short exit movie, as the original does. A click or a key ends that movie.

### Getting around

You start on the beach. Move the pointer over the picture: it becomes a green arrow wherever you can go.

| From | You can go to |
|---|---|
| the beach (`HUB`) | the boat on the left, for Shark Crossing and the places under water; the island on the right, for Sulfur River and the places on the island |
| the island | Poison Garden, CrypTile Stories, and Faces within the Face |
| under water | Tube Cavern, In the Minisub, and Fish within the Fish |
| Faces within the Face and Fish within the Fish | the Spelling Catwalks, then the Biosphere Chambers |

### If clicking an exit does nothing

Wait a moment and click again. The game's scripts mark some animations as "may not be interrupted", and until one has finished, every exit is ignored, although the pointer still shows the green arrow. The one you'll meet first is the **flower on the beach**, at the bottom right: each time you arrive, the characters talk, the flower pops up, and only when it is gone can you go to the boat or the island. If you don't click, that takes about 12 seconds on a return visit.

This follows the original game's scripts, so it is kept on purpose.

---

## Making a self-contained app

This makes an app that carries the game's files and icon, so it runs on your other Macs without any setup. Give it a folder with `RSC`, `scripts` and `HD` in it:

```bash
make -j8 mac-package GAME="$HOME/ClueFinders5"
```

The results are in `build/mac`: `ClueFinders 5th Grade Adventures.app` (about 335 MB) and a `.zip` of it (about 275 MB).

> **Keep it to yourself.** That app and its zip contain the copyrighted game. Don't publish them, or attach them to a GitHub release. The plain `CF5.app` holds no game files.

### Opening it on another Mac

The app is signed for local use only (ad hoc), not notarized by Apple. If it was downloaded or sent by AirDrop, macOS may block it the first time. Try to open it once, then go to **System Settings > Privacy & Security** and click **Open Anyway**. On older versions of macOS, right-click the app and choose **Open**.

---

## Saved players, settings and log

Everything is in `~/Library/Application Support/CF5`:

| File | What it holds |
|---|---|
| `cf5-players-1.sav`, `cf5-players-2.sav` | the players: names, progress, levels, puzzles, backpack |
| `cf5.ini` | the game folder you picked, if you used the dialog |
| `cf5.log` | the last run: folders in use, scenes, movies, speed, errors; it starts afresh each time |
| `cf5.lock` | keeps a second copy of the game from starting |

To open that folder:

```bash
open ~/Library/Application\ Support/CF5
```

Players are saved at every change of scene and when the game closes, as in the original. The two save files take turns, and each has a number and a checksum, so if a write is cut short the one before it is still good.

- **To back up or move your players,** quit the game and copy both `.sav` files.
- **To make the app forget the folder you picked,** delete `cf5.ini`.

The save files are this engine's own format, the same on Windows and macOS. They can't be exchanged with the original program.

---

## Command-line options

| Option | What it does |
|---|---|
| `--data <folder>` | the folder that holds `RSC` and `scripts` |
| `--fullscreen` | start in full screen |
| `--script <NAME.mps>` | for development: start in one [scene](#scenes-and-activities), for example `--script IBA.mps` |
| `--trace` | for development: write every script event to `cf5.log` |

With `open`, options go after `--args`:

```bash
open build/mac/CF5.app --args --data "$HOME/ClueFinders5" --fullscreen
```

---

## Troubleshooting

| Problem | What to try |
|---|---|
| Clicking the boat, or another exit, does nothing | Let the animation finish, then click again. See [If clicking an exit does nothing](#if-clicking-an-exit-does-nothing). |
| "The game's files weren't found" | Check that `RSC` and `scripts` are together in one folder, then open the app again and pick that folder. |
| "That folder doesn't hold the game" | Pick the folder that *contains* `RSC` and `scripts`, not one of those two. |
| "No mountable file systems" | See [If a disc image won't open](#if-a-disc-image-wont-open). |
| macOS won't open the app | See [Opening it on another Mac](#opening-it-on-another-mac). |
| macOS asks to use a folder or a removable volume | That is where your game files are. The app only reads them; choose **Allow**. |
| The window is small | It opens at the largest whole multiple of 640×480 that fits. Drag its edge, or use full screen. |
| The Mac pointer shows over the picture | Click the game's window. The app only hides the pointer while it is in front. |
| No sound | Check the output device in **System Settings > Sound**, then restart the game. `cf5.log` says if none could be opened. |
| "Progress is not saved" at the bottom of the picture | The save files can't be read or written. The first line of `cf5.log` says which folder is used. |
| Nothing happens when it is started a second time | Only one copy runs at a time; the running one comes to the front. |
| `xcrun: error: invalid active developer path` when building | Install the command line tools: `xcode-select --install`. |
| Something looks or acts wrong | Run with `--trace`, repeat it, and look at `cf5.log` before you start the game again. |

---

## What works, and what hasn't been tested

Every script class the scenes use is implemented, and all 22 scene scripts run without script errors.

| Area | State |
|---|---|
| Opening movies, title, sign-in screen, new / returning / deleted players | done |
| The beach, the island and underwater scenes, characters, fidgets, hot spots, travel | done |
| Speech with lip sync, music, ambient sounds, the tremors of the story | done |
| All ten activities, with their levels and automatic leveling | done |
| The backpack: pouches, tabs, items, dragging things out of it | done |
| LapTrap: menu, settings, map, levels and progress, ClueFinders Club, credits, choose an activity | done |
| Movies (Smacker video and sound), skipping them, the quit dialog over them, the exit movie | done |
| Saving and loading players | done |
| The Mac app: window, full screen, mouse, keyboard, sound, packaging | done, and new |

### Checked on a Mac

On an Intel Mac with macOS 13, with the files of the 2001 CD:

| Check | Result |
|---|---|
| Every scene in the test build, in practice and story mode (`tests/all_scenes.sh`) | **44 of 44** runs with 0 script errors |
| Clang's AddressSanitizer and UndefinedBehaviorSanitizer in those runs | **0** reports |
| Every exit of the nine story scenes, clicked in the test build | all lead to the right place |
| The sign-in picture in the app compared with the test build | the same, pixel for pixel |
| Speed | 60 pictures a second, in a window and in full screen |

In the app itself, these were tried with scripted input: the opening movies, signing in, saving and loading, dragging a puzzle piece, resizing, full screen, skipping movies and quitting. It has also been played by hand for a short while.

### Checked by the engine project

| Check | Result |
|---|---|
| Smacker movies compared with the game's own `SMACKW32.DLL`: pixels and palette | **9,033 of 9,033** frames of 41 movies the same |
| Movie sound compared with FFmpeg | the same in all 40 movies that have sound |
| Animation steps timed over the scenes and activities | **100,195** steps, none early, out of order or out of place |
| Colour correction compared with the original's formula | the same for all 2<sup>24</sup> colours |

Puzzles were solved with scripted input in the test build, among them Sulfur River and Shark Crossing at all four levels in both modes, CrypTile Stories at all four levels, and puzzles of the other activities.

### Not tested yet

- **Apple silicon.** That half of the app is built, but hasn't been run.
- **Other versions of macOS** than 13.
- **The whole story in one go.** Nobody has played it from start to end on a Mac.
- **Playing with no sound device,** or unplugging it during the game. The code for it is there.
- **A physical CD in a drive.** Only an image of one was used.
- **Other editions of the CD** than the 2001 re-release.
- **The Windows version, built from this repository.** The changes to the shared code are small, but were only compiled on a Mac.

---

## Building in detail

Run these in the `engine` folder. The engine is plain C (`-std=gnu99`) with no third-party libraries.

| Target | Result |
|---|---|
| `make mac` | `build/mac/CF5.app`, universal and ad hoc signed |
| `make mac-package GAME=<folder>` | a self-contained app, and a `.zip` of it, in `build/mac` |
| `make headless` | `build/cf5-headless`, the [test build](#testing-with-the-headless-build), with memory and undefined-behaviour checks |
| `make tools` | `build/mpsrun`, `build/smkcheck`, `build/aseqdump` |
| `make windows` | `build/CF5.exe`, for 64-bit Windows 7 to 11 (needs mingw-w64) |
| `make all` | the Windows program, the test build and the tools; not the Mac app |
| `make clean` | deletes `build/` and `out/`, the self-contained app included |

- **Faster:** add `-j8` to `make mac` to compile several files at once.
- **One architecture:** `make mac MAC_ARCHS="-arch arm64"` (or `x86_64`). Run `make clean` first when you change it.
- **Signing:** the app is signed with the hardened runtime and no entitlements, so macOS refuses it the microphone without asking. (On some Macs, opening the sound system would otherwise make macOS ask, though the game never records.) To sign with your own certificate, set `MAC_SIGN='codesign --force --options runtime --sign "Developer ID Application: ..."'`.
- **Test build without the checks:** `make headless CHECK=` is faster. Run `make clean` first.

### The Windows version

`CF5.exe` is cross-compiled with mingw-w64 GCC. On Debian or Ubuntu, or in WSL on Windows:

```bash
sudo apt install make gcc gcc-mingw-w64-x86-64
make windows
```

The [engine project's README](https://github.com/ironsniper1/ClueFinders-5th-Grade-Adventures-Engine-Rebuild) covers playing on Windows.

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

### The macOS layer

`plat_mac.m` is the only Mac-specific source file of the engine, about 700 lines of Objective-C on Cocoa, Core Animation and Audio Toolbox. It implements `platform.h`, as the Windows layer does.

- **Picture:** each 640×480 8-bit frame is turned into colours with the game's palette and becomes the contents of a Core Animation layer with nearest-neighbour scaling. It is laid out in the display's own pixels, so it is sharp on Retina screens.
- **Sound:** 16-bit stereo at 22,050 Hz. The game loop fills a ring, and an Audio Queue empties it from its own thread, with 186 ms in all, as on Windows. The queue plays silence when the ring is empty, so it never has to be restarted. If the sound device disappears, the sound goes on "playing" in silence at the right speed, because the scripts wait for sounds to end.
- **Events:** the engine keeps its own main loop and takes Cocoa events from it, waiting in the event queue between frames. A frame ends at a mouse press or release, so quick clicks aren't lost.
- **Time:** the game's clock stands still while a menu is open or the window is being resized.
- **Cursor:** the game draws its own. The Mac pointer is hidden over the picture and also made transparent every frame, because macOS can show a hidden pointer again.
- **No App Nap:** it would slow the clock and the sound when the window is covered.
- **Quitting:** Cmd+Q ends the game loop, which saves the players and plays the exit movie. When you log out or shut down, they are saved at once.
- **Icon:** `pe_icon.h` takes it out of the original `5THAD32.EXE`, from your own copy.
- **Paths:** the shared code used 260 to 300 bytes for a file's path. Paths on a Mac can be longer, so it is now 1024.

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

`engine/tools/mkicon.m` makes the self-contained app's icon, and `engine/tests/` has the [tests](#testing-with-the-headless-build).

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

The scripts have short names, handy with [`--script`](#command-line-options). "Leads to" is where the exits of a scene go.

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

| Script | Scene | Leads to |
|---|---|---|
| `STARTUP` | the opening movies | `SIGNIN` |
| `SIGNIN` | the sign-in screen | `HUB`, or practice mode |
| `HUB` | the beach where the story starts | `IBA`, `WBA` |
| `ICLUE1` | the island | `IBA`, `ICLUE2`, `IWS2` |
| `ICLUE2` | the island | `ICLUE1`, `ICLUE5`, `IWS1` |
| `ICLUE4` | the island | `ICLUE5`, `IWS2` |
| `ICLUE5` | the island, at the stone face | `ICLUE2`, `ICLUE4`, `IMA` |
| `WCLUE1` | under water | `WBA`, `WCLUE2`, `WWS2` |
| `WCLUE2` | under water | `WCLUE1`, `WCLUE5`, `WWS1` |
| `WCLUE4` | under water | `WCLUE5`, `WWS2` |
| `WCLUE5` | under water | `WCLUE2`, `WCLUE4`, `WMA` |
| `End` | the ending | |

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
| `CF5_PC=1` | behave as the Mac and Windows programs: no on-screen keyboard and no self-test clicks |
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

Kept on purpose, because the original does the same: scene changes cut to black without a fade, music doesn't fade, exits are ignored while an animation that may not be interrupted plays (such as the flower on the beach), and in Poison Garden a click that skips the line being drawn can leave Joni behind the map until she next moves.

---

## Reverse-engineering tools

`decompile/` holds what was used to take the original program apart with [Ghidra](https://ghidra-sre.org/) 12.2 (headless). Every byte of the program's code section is accounted for, and every function has a name with a note of the evidence for it. These tools come from the engine project and were made on Windows; they aren't needed to build or play the game.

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

## Contributing

Bug reports are most useful with the scene, what you did, what the original game does there, and `cf5.log` from a run with `--trace`. The log shows folder paths from your Mac, which include your user name, so check it before posting.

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
