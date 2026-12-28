# ClueFinders 5th Grade Adventures: decompilation notes

> The log of the decompile, kept while it was done. In this repository `scripts\` is `decompile/ghidra-scripts/`,
> `tools\` is `decompile/tools/` and `notes\` is `decompile/notes/`. `bin\`, `extracted\`, `ghidra\` and `output\`
> hold the game's files or what was made from them, so they aren't included. Nor is the script API reference, which
> quotes the game's scripts. `cf3` and `cf4` are the same work on the 3rd and 4th Grade games.

The disc files in `..\` are left untouched. Everything here is derived from them. The tools are copies of the
3rd Grade (`cf3\_decomp`) and 4th Grade (`cf4\decomp`) ones, changed where 5th Grade differs; nothing in
`cf3`/`cf4` was changed except the shared animation viewer (see below).

## What the disc is (2001 TLC re-release)

| Piece | Location | Notes |
|---|---|---|
| Main game | `HD\Win\5THAD32.EXE` (copy in `bin\`) | **MSVC 6.0** (linker 6.0, built 2001-05-17), **not Borland** like 3rd/4th. No RTTI, so no class names in the file. Incremental-link jump stubs (`thunk_…`) at the start of `.text`. Imports DDRAW, WINMM, smackw32. |
| Video | `SMACKW32.DLL` + `RSC\MV*.smk`, `TLCLauncher\*.bik` | Smacker 640×480 8 fps for the game; Bink for the TLC Launcher. This SMACKW32.DLL is a different build from the 3rd Grade one. |
| Scripts | `scripts\*.mps`, `HD\LAUNCHER\mps\start.mps` | Same "trinkets" format, version byte `02` = little-endian, written by the Windows compiler (4th Grade files are `01`, big-endian, Mac). `*dat.txt` are plain-text data. |
| Assets | `RSC\*.RSC` (`HD\RSC` holds byte-identical copies of 3) | Win16 NE resource DLLs, same as 4th Grade. Scene palettes are in the `*PRE` archives (HUBPRE 9000, IBAPRE 10000 …), the shared one is COM 4122. |
| Launcher | `HD\LAUNCHER\win\TLCLauncher.exe` + DLLs | TLC Launcher shell, not the game (copied to `bin\`; see "Launcher binaries"). |

## Layout

```
bin\        work copies of the executables/DLLs
extracted\rsc\<archive>\<TYPE>\<id>.<ext>   + manifest.csv per archive (120 archives)
extracted\mps\    decompiled scripts (*.src.mps) and listings (*.asm)
extracted\aseq\   animations as PNG cels + sequence.txt, index.js for the viewer
extracted\fonts\  NFNT specimens, atlases, metrics
extracted\video\  movies as MP4 + video.csv
ghidra\     Ghidra project CF5.gpr (ghidra_backup_* = snapshots before each naming step)
output\5THAD32.EXE\  whole game as C, function list, strings, audit, auto_names.tsv (pass1\ = plain Ghidra pass)
notes\      script registration tables and the naming plan
scripts\    Ghidra scripts (from 3rd Grade) + ApplyScriptNames.java (new)
tools\      PowerShell/C# tools (from 4th Grade) + Plan-ScriptNames.ps1 (new)
```

## Results (2026-12-18)

### Assets
* **Archives**: 120 extracted: WAVE 1,384, ASEQ 1,114, LIPS 824, LIP3 155, LIP2 73, RRGB 63, LIP4 31, NFNT 15.
* **Animations**: all 1,114 to PNG, 6,663 cels, 0 errors (`tools\Convert-Aseq.ps1`, palette rule extended to `*PRE` archives and `COM`).
* **Fonts**: all 15 decoded (`tools\Convert-Nfnt.ps1`).
* **Movies**: all 47 to MP4 (41 Smacker in `RSC`, 6 Bink in `TLCLauncher`), 27.4 minutes (`tools\Convert-Smk.ps1`, now also takes `.bik`).

### Scripts — 23/23 round-trip
All 23 scripts decompile with 0 unstructured blocks and recompile to the same script (`tools\Test-MpsRoundTrip.ps1 -Scripts ..\scripts`, and `-Scripts ..\HD\LAUNCHER\mps`). The 4th Grade scripts still pass 43/43 with the changed tools. 5th Grade additions to the format:

| Source form | Meaning in the compiled file | Changed in |
|---|---|---|
| `x=RWorldPort !` | object creation: a lone `!` symbol after the class (4th Grade repeats the class name) | `MpsCompiler.cs` |
| `joni=&character.1` | target symbol gets field F3 = 1 (14 lines, character variables) | `MpsTool.cs`, compiler already had it |
| `kCharEntryID.ICLUE1=[15011 …` | array with a named index: kind-2 parent; each element is a kind-2 path symbol followed by a kind-0 symbol of the same name holding the value | both |
| tokens over 127 characters | allowed (`start.mps` has a 160-character string expression) | `MpsCompiler.cs` |

### Game code (`5THAD32.EXE`)
* **Coverage**: every byte of `.text` is accounted for: 72.68% in functions, 3,544 bytes data, 219,141 bytes padding, 0 loose instructions, 0 unknown bytes. Functions went from 4,166 (Ghidra alone) to 7,766 with the 3rd Grade recovery passes (`scripts\full-pipeline.ps1 5THAD32.EXE`).
* **C export**: `output\5THAD32.EXE\5THAD32.EXE.c`, 7,478 functions decompiled, 0 warnings, 1 failure: `uses_fload_withFB` at `004a4b82`, a C-runtime x87 helper ("overlapping input varnodes", a Ghidra limitation; not game code).
* **No address-only names left.** 593 functions have names from the script engine's own registration calls (below); the other 4,187 got evidence-based names from `NameAuto.java` (shape 394, api 105, string 205, global 11, call graph 2,846, body description 626). These are not the developers' names; each function's plate comment gives its evidence, and `output\5THAD32.EXE\auto_names.tsv` lists every rename.

### Script engine names (`tools\Plan-ScriptNames.ps1` → `scripts\ApplyScriptNames.java`)
MSVC leaves no RTTI, so names come from how the engine registers its script classes and members:

| Helper | Call | Count |
|---|---|---|
| `FUN_004828c0` | `(&classDesc, "RClass", factory)` | 33 classes |
| `FUN_00483650` | `(this, "member", setterRecord, getterRecord)` | 228 properties |
| `FUN_004837f0` | `(this, "member", methodRecord)` | 143 `play` methods |
| `FUN_004839c0` | `(this, "member")` | 29 flags (no handler) |

* Handler records come in three layouts: `{vtbl, 0, handler}`, `{vtbl, 0, this, handler, 0}` and `{vtbl, 0, this, 0, handler}`; some are built by a helper (`thunk_FUN_0040edd0(&rec, this, handler, 0)`). 399 of 400 handlers were resolved.
* Each member-registration function first calls its base class's one, which gives the class tree, e.g. `OMMultiTrinket` → `OMAnimation` → `RAnimation` / `RPButton`, and the action base `Class_004ca9a4` → `Class_004ca9d4` → `RCompositeAction` / `RQueue` / `RRandomAction`.
* Which class a registration function belongs to uses two independent clues:
  1. its full (inherited) member list against the 4th Grade script API (`cf4\decomp\notes\script_api.json`), one class per function, best match first;
  2. string placement: MSVC keeps a source file's strings together, so the class-name string sits just below that class's member strings.
  
  3. (strongest, added with the class structures) vtable slot 3 is the class's own `registerScriptMembers`; the vtable's class comes from factory → constructor → vtable store.
  
  Slot 3 confirms 31 classes and disagrees with none, but it corrected one: `00459080` (members `actionCount`, `isActive`) is not `RCompositeAction` but the unregistered base that `RCompositeAction`, `RQueue` and `RRandomAction` share (`Class_004ca9d4`). The four unregistered bases that own script members are named after their vtables: `Class_004c819c` (answer base: `attribute`, `homeX/Y`, `snapSound` …), `Class_004c8308` (container base: `answerCount`, `isFull`, `isSolved` …), `Class_004ca9a4` (action base: `isInterruptible`, `start`, `pause`, `resume`) and `Class_004ca9d4` (action list: `actionCount`, `isActive`). Neither the exe nor 4th Grade's API has real names for them. Evidence per function: `notes\script_member_owners.tsv`.
* Names: `Class::factory`, `Class::registerScriptMembers`, `Class::get_<prop>` / `set_<prop>`, `Class::play_<method>` (unowned: `script_…`). Two handlers are shared by `OMAnimation` and `RText` (`play_stamp_and_1_more`, `play_unstamp_and_1_more`).
* All 593 planned names were applied (0 duplicates, 0 failures). Tables: `notes\script_registrations.tsv`, plan: `notes\script_names.plan.tsv`.

### Class structures (`scripts\MsvcClasses.java` → `RecoverStructsMsvc.java` → `ApplyFieldNames.java`)
No RTTI, so classes come from code alone (`notes\classes\`):

* **Classes** (`MsvcClasses.java`, `classes.tsv`, `vtables.txt`): 171 vtables found from `MOV [reg], vtable` stores in 341 constructors/destructors. 89 have a base class, found in three ways: a call to another class's constructor or destructor on the same object (75); an inlined base where the other vtable still has `_purecall` slots (11); or destructor order, own vtable first (3). 85 sizes come from `operator_new(n)` followed by the constructor (314 sites). All 33 script classes are named from their factories. The other classes are named `Class_<vtable>`.
  * Check: for all 18 classes where both trees exist, the base chain agrees with the `registerScriptMembers` chain. There were 0 mismatches.
  * Names given: labels `vtable_<Class>`, constructors/destructors `Class::ctor_or_dtor`, and virtual functions `Class::vf<slot>` (the first class that has them in that slot). Only functions with automatic names were renamed. 38 bodies shared by unrelated vtables were left alone. `call_amsg_exit` (`004a2b6a`, `_amsg_exit(0x19)`) is MSVC's `_purecall`.
* **Layouts** (`RecoverStructsMsvc.java`, `structs.txt`): the 3rd Grade method, which votes on `FillOutStructureHelper` accesses over 1,204 methods and pushes base-class offsets down into the bases. Result: 1,332 fields in 163 of 171 structures (`/classes/<Class>`) and 82 `<Class>_vtbl` structures with 518 typed slots. 86 sizes are measured from the furthest access. Each class namespace became a Ghidra class, so `__thiscall` methods get a typed `this` automatically. In total 1,099 methods have a typed `this` (666 of them `__thiscall`), with 0 failures.
* **Field names** (`tools\Plan-FieldNames.ps1`, `field_names.plan.tsv`): a script getter that reads exactly one field, or a setter that stores exactly one, names that field after the property. This gave 133 fields in 32 structures, e.g. `this->answerAnchorPointX = iVar1;`. 43 handlers touch several fields and are listed in `field_names.skipped.txt`.
  * Pass 2 follows the accessor helpers (`v = convert(this, param_1); helper(this, v);`, and getters that call `helper(this)`) through ILT thunks. 26 handlers resolve this way, but they reach fields that pass 1 had already named, so only 1 field is new (`RSelList.deletedEntry`, 134 in total). The other 30 helpers act on a *child* object; see the next bullet. `field_names.skipped.txt` lists them.
* **Child objects** (`tools\Plan-ChildNames.ps1` → `scripts\ApplyMethodNames.java` + `ApplyFieldNames.java`; plans `child_methods.plan.tsv`, `child_fields.plan.tsv`):
  * `OMMultiTrinket` (the base of the `*Answer` trinkets and `RCharacter`) keeps its children in a list at `+0x100` (`children`). `OMMultiTrinket::getChildById(this, id)` (`00421a70`) returns one. Each list entry is a `Class_004c8e70` with `childId` (+0xc), `resourceId` (+0x10, loaded on first use) and `object` (+0x14).
  * Text children (ids 3 and 4 in `RDoubleGraphicTextAnswer`, 2 in `RGraphicTextAnswer`) are `RText`. The helpers call the same functions as `RText`'s own `set_center`/`set_colorIndex`. This names `RText::getColorIndex/getCenter/getWrap/getText/getFont` and `setColorIndex/setCenter/setWrap`, plus the fields `RText.wrap` (+0xdc), `text` (+0xe0) and `font` (+0xe8).
  * Graphic children (ids 1 and 2) are `OMAnimation`; `set_graphicID` builds them. `OMAnimation::get_frame` and `set_frame` use the same calls as `graphicFrameNumber`, which names `OMAnimation::getFrame` (`0048b4d0`) and `setFrame` (virtual slot 88, `+0x160`). Ghidra shows that slot as `vtable[0x16]` because the vtable entries are 16 bytes.
  * The 30 container helpers are named after the script property they serve, e.g. `RDoubleGraphicTextAnswer::setText1Wrap`, `RGraphicAnswer::getGraphicFrameNumber`, `OMAnimation::setSoundOn`.
  * `ApplyMethodNames.java` renames only functions whose names are still automatic, moves them into the class (so `this` is typed), and turns one-parameter `__fastcall` leaves into `__thiscall` (16), dropping the old ECX parameter. Measured on the export before and after: named field accesses 1,307 → 1,380, `field_0x` accesses 9,405 → 8,920, automatic function names 2,775 → 2,735, `RText *` 55 → 189, `OMAnimation *` 170 → 202. The decompiler now types each child from the method called on it.
  * 3rd Grade's `NameFields.java` (accessor / Windows-API argument / API result / pointer-type rules) was tried read-only. It found only 10 names, some of them conflicting, so it was not applied.
* **Objects the program creates** (`scripts\TypeNewObjects.java`, `new_objects.txt`): in the 776 functions that call `operator_new`, the decompiler's pcode is followed from each constructor call on a new object (341) to where the pointer is stored. A function that returns such an object (47 of them) counts as a source for its callers. 13 fields and 13 globals get the class pointer type and a name, e.g. `g_worldPort`, `g_dialog`, `g_smackerMovie`, `g_animation`, `RVMASimulator.animation`, `RPuzzle.obj_004c8a58`. A slot that receives several classes gets their common base (`RSelList.obj_004cb484`). Only `field_0x…` / `DAT_…` names are replaced. As a result, typed virtual calls rose from 21 to 63, untyped ones fell from 2,073 to 2,032, and there are 421 typed uses of the `g_…` globals.

| C export | before | after |
|---|---|---|
| raw `*(T *)(this/param_1 + n)` casts | 2,583 | 1,679 |
| all raw `*(T *)(x + n)` casts | 5,819 | 4,906 |
| `->field_0x…` / `.field_0x…` accesses | 0 | 6,939 |
| `this->` accesses to named fields | 0 | 1,052 |
| untyped virtual calls `(**(code **)(*x + n))` | 2,390 | 2,073 |
| `void *this` | 3,863 | 2,713 |

Coverage and the export are unchanged (72.680% of `.text` in functions, 7,478 decompiled, 1 CRT x87 failure, 0 warnings). Most virtual calls still untyped are in functions outside any class, where the object's type isn't known.

### Calling conventions (`scripts\CallConvSurvey.java` → `CallConvFix.java`)
Ghidra had labelled 1,232 functions `__fastcall`, almost all of them taking only ECX. MSVC 6 C++ code passes `this` in ECX, so these are really `__thiscall`. Other labels disagreed with the code in both directions. For example, `RScenePort::set_backgroundMusicID` never touches ECX but was given a `this`, and the argument converter at `004a2a53` used by hundreds of script setters was typed `__thiscall`, so every setter showed `call_…(this, param_1)`.

`CallConvFix.java` decides each function from what it actually does:
* **Is ECX live on entry?** That is, is it read on some path from the entry before being written. A call or tail jump passes ECX on only if the callee takes ECX itself, so the test is repeated until it settles (6 rounds).
  * `push ecx` as the first instruction, or right after `push ebp; mov ebp,esp`, reserves a local and doesn't count as a read. So don't `xor`/`sub`/`sbb ecx,ecx`, `or ecx,-1` and `and ecx,0`.
  * `CALL EBX` (an import kept in a register) does not pass ECX on.
* **`RET n`** gives the bytes of stack arguments.

The rules:
* ECX live → `__thiscall` with n/4 stack arguments.
* ECX not live with `RET n` → `__stdcall`.
* ECX not live with `RET 0` → `__cdecl` (Ghidra's stack parameters kept).
* A parameterless `__stdcall` stays as it is.
* Left alone:
  * names starting with `_` (37);
  * ECX+EDX register helpers (6);
  * C-runtime functions (from `004a296e`) with ECX live or `__fastcall`: x87 helpers with register conventions (58);
  * `RET 0` with ECX live and stack reads (20, mostly CRT).

1,324 functions changed (`notes\callconv_fix.tsv`):

| change | functions |
|---|---|
| `__fastcall` → `__thiscall` | 1,210 (9 also gain the stack argument `RET 4` shows) |
| `__thiscall` → `__cdecl` (no `this`) | 62 |
| `__stdcall` → `__thiscall` | 9 |
| argument count raised to match `RET n` | 28 `__stdcall` + 15 `__thiscall` (e.g. `RAttributeContainer::ctor_or_dtor` 1 → 6) |

| C export | before | after |
|---|---|---|
| `__fastcall` | 1,983 | 22 (CRT, left alone) |
| `call_…(this, param_1)` with a fake `this` in setters | 334 | 0 |
| `extraout_…` | 1,160 | 908 |
| `in_ECX` / `in_stack_…` | 11 / 393 | 9 / 388 |
| `__thiscall`/`__stdcall` whose stack arguments ≠ `RET n` | 53 | 1 (`helper_local_unwind2_global_unwind2`, SEH) |

A few functions got new decompiler artifacts:
* switch-case fragments that Ghidra split into separate functions (`caseD_…`) and their two parent functions;
* `OMAnimation::vf97`, where `MOV DX,…; PUSH EDX` shows up as `in_EDX`;
* CRT functions whose `push ecx` local slot is filled byte by byte; before, `this` hid this.

The export is unchanged: 7,478 decompiled, 1 CRT x87 failure, 0 warnings. `scripts\DumpAsm.java <addr>…` prints a function's instructions, which is how these cases were checked.

### Bare script commands (`tools\Plan-CommandNames.ps1` → `ApplyMethodNames.java` + `ApplyGlobalNames.java`)
Commands that scripts call without an object (`cmd [w…] PlaySound 4555`) are registered as `functor = {vtable_Class_004c82f0, 0, handler}; Script::registerCommand("Name", &functor)`.

The planner finds every call of the registrar in the C export (21 commands, plus their thunk copies). It takes the handler stored into the functor just before each call, and reads the name from the executable, because Ghidra cuts `s_…` labels short. The handlers go into the namespace `Command`:

| registered in | commands |
|---|---|
| `Script::registerGeneralCommands` (`0044cfb0`) | CloseFile, EndTransition, IntersectTest, MessageBox, OpenFile, RandomNumber, RestorePalette, SetCorralTrinketNormalization, SetDoubleClicksEnabled, SetUseEmbeddedAnimationCoordinates, StartTransition, SubstituteFont, WriteToFile |
| `Script::registerSoundCommands` (`0044e070`) | KillSound, PauseSound, PlaySound, ResumeSound |
| `Script::registerAnswerSoundCommands` (`00408dd0`) | SetAnswerGoHomeSound, SetAnswerPickUpSound, SetAnswerSnapSound |
| the startup function `str_InstallCursors` (`0044be20`) | InstallCursors |

The game's scripts call 18 of them; RestorePalette, SetCorralTrinketNormalization and SetUseEmbeddedAnimationCoordinates are registered but unused. The other 15 bare commands in the scripts (`activateDLLs`, `getUserPath`, `lookForFile`, `webLink` …) occur only in the launcher's `start.asm`, and their names are not in `5THAD32.EXE`. They belong to the launcher (next step 3).

Also named:
* `Script::nextArg` (`00482210`, pops the next argument string, `""` when none are left; 590 uses);
* `Script::registerCommand` (`00490c30`);
* the C runtime's `atoi`/`atol` (`004a2a53`/`004a29c8`, 910 uses of `atoi`);
* six globals (`notes\command_globals.plan.tsv`): `g_answerGoHomeSound`, `g_answerPickUpSound`, `g_answerSnapSound`, `g_corralTrinketNormalization` and `g_useEmbeddedAnimationCoordinates`, which a command only stores (`g_x = atoi(nextArg())`), and `g_scriptFile`, the `FILE *` shared by OpenFile/WriteToFile/CloseFile.

`ApplyMethodNames.java` now accepts class `-` for a plain global function. `ApplyGlobalNames.java` replaces only `DAT_…` labels. The export is unchanged: 7,478 decompiled, 1 CRT x87 failure, 0 warnings.

## Script API reference
`api-reference.html` is the 5th Grade counterpart of `cf4\decomp\api-reference.html`. Open it straight from disk; it reads `notes\script_api.js`. It lists:
* **Classes:** the 33 classes registered in `5THAD32.EXE` and the 9 launcher-only classes from `start.mps` (`RStartup`, `RSignin`, `RToon`, `RXMLFile` …).
* **Members:** each member's `set`/`get`/`play` use, with argument counts and real examples from the 22 game scripts and `start.mps`.
* **Commands:** the 36 bare commands, with the `Command::…` handler for the 21 in the game.

Unlike 4th Grade, the member lists come from the registrations themselves, not from name blocks in the executable. Each member shows the C++ setter, getter or method by its current Ghidra name, and inherited members say which base registers them.

`tools\Build-ScriptApi.ps1` writes `notes\script_api.json` and `.js`. It combines:
* **Script usage:** each variable's class is traced from its constructor.
* **The registrations:**
  * `script_registrations.tsv` with the owners in `script_member_owners.tsv`;
  * a second mechanism, member objects built in place (`Class_004cb5c0` property, `Class_004cb588` event, `Class_004cb5d4` method). The trinket base `Class_004cb6b4` registers `x`, `y`, `z`, `visible`, `touchy`, `movable`, `width`, `height`, `mouseDown` … this way in its slot-3 function `00485fb0`. The names are read through the `PTR_` in the executable.
* **C++ class data:** bases, sizes and vtables from `classes.tsv`.
* **Command handlers.**
* **Handler names** from the C export.

Two registration functions have no C++ class (`newGame`, `autoLevel` …; `playersName`, `addGlobalIntProperty` …). They are shown in the classes whose script objects use them: `RWorldPort`, and `RScenePort` + `RWorldPort`.

Coverage: of the 416 members the game scripts use on traced classes,
* 322 are registered;
* 52 are script-defined (made with `add…Property`, or computed names like `IMASlotNumber"+i`);
* 42 were not explained at first. 16 turned out to be registered with names Ghidra had left as raw data (`add`, `halt`, `text`, `font` …; see "Round two"). 14 exist without any registration (see "Fields and vtable entries" below): `F6`–`F12` are key events named by the key-code-to-name table, and `currentLevel`, `IMASolved` … are created at run time by C++ code. 12 are left: `RWorldPort` `currentLocation`/`visitedCount`/`levelColor`/…, `RText.color`, `RHotSpot.hit`, `RKbdInp` `checkCD`/`closeKey`, `RScenePort.tremorTimerEvent`, and two constants (`kBubblesZ`, `kSimulatorZ`) that are probably variables the tracer took for members.

## Launcher binaries
`tools\Get-PeInfo.ps1 <file>` (read-only) prints a binary's build date, linker, sections, version strings, imports and exports.

| Binary | What it is | Done |
|---|---|---|
| `TLCLauncher.exe` | TLC Learning Launcher 1.011 (2002, MSVC 6). Runs `start.mps`; registers 12 classes and 18 commands. | Decompiled; script handlers named |
| `TLCLLShelldll.dll` | The launcher's object library (`RText`, `RAnimation`, `RXMLFile`, `RBinkMovie`, actions …). 930 exports. | Decompiled; already has its real names |
| `TLCLLTrinketcore.dll` | The trinket engine (`OMTrinket`, `OMAnimation`, `OMScriptableObject`, `YThread`, `YVariable` …). 814 exports. | Decompiled; already has its real names |
| `ompp32x.tlc` (`HD\LAUNCHER\win`, copied to `bin\`) | The `OM` platform library (`OMApp`, `OMBitmap`, `OMFile`, `OMIStream` …), over Miles `mss32.dll`. 1,298 exports. | Decompiled; already has its real names |
| `binkw32.dll`, `Mss32.dll`, `SMACKW32.DLL` | RAD Bink 1.0w, Miles 6.0i, Smacker 3.2k. | Third-party; not decompiled |
| `LAUNCH32.DLL` | America Online launcher 4.00 (1996): `AOLLaunch`, `AOLIsOnline` …. | Third-party; not decompiled |
| `Wlbrw32.dll` | Riverdeep "Web Link DLL" (`WLBrowserLaunch`, `WLGetUserId` …), on top of `LAUNCH32.DLL`. | Not decompiled (small; no script role) |
| `Play.exe` | Riverdeep autorun (`SETUP.EXE`). | Not decompiled |

Each decompiled binary has its own Ghidra project in `ghidra_launcher\<name>`, so the game project is untouched. It also has an export in `output\<name>\`. The runs (`scripts\full-pipeline.ps1 <name> -ProjectDir ghidra_launcher\<name> -Project <name>`, logs in `logs\`) gave:

| Binary | Functions | Decompiled | `.text` in functions |
|---|---|---|---|
| `TLCLauncher.exe` | 2,318 | 1,868 | 65.9% (the rest is padding) |
| `TLCLLShelldll.dll` | 2,452 | 2,031 | 93.0% |
| `TLCLLTrinketcore.dll` | 1,273 | 1,099 | 92.5% |
| `ompp32x.tlc` | 2,565 | 2,261 | 90.5% |

All four runs had 0 failures and 0 warnings. One `FixFillers` step in the launcher run stopped with "Body may not be set on external function"; the later steps ran.

**The engine's real names.** The DLL exports give the names that the game's static copy of the engine lost:
* `OMSR::OMSR(record, "RClass", factory)` registers a class.
* `OMScriptableObject::sobAddMethodProperty` / `sobAddDataProperty` / `sobAddEventProperty` register members. The game equivalents are this project's method, property and flag registrations.
* `YExtend("name", link)` registers a bare command. It is the real name of `Script::registerCommand`.
* `OMLinkToFct` is the plain-function link, the game's `vtable_Class_004c82f0`.
* In the shell DLL, each class registers its members in `Class::sobAssignProperties`, and its factory is `Class::sobAdapter`.

`tools\Plan-LauncherNames.ps1 <binary>` parses those calls in a binary's C export. It follows each link back to the function stored in it, including links made by a helper call. It writes:
* `notes\launcher\<binary>.registrations.tsv`: all 214 registrations in `TLCLauncher.exe` and 183 in the shell DLL.
* `notes\launcher\<binary>.names.plan.tsv`.

For `TLCLauncher.exe`, `ApplyMethodNames.java` applied 198 names:
* 12 `R…::factory` functions and 12 `R…::registerScriptMembers` functions;
* `play_`/`set_`/`get_` handlers;
* 17 `Command::…` handlers (`Scene`, `Launch`, `lookForFile`, `webLink`, `yHangup` …);
* three shared empty functions, named `R…::doNothing`.

A registration function's class is the factory just before it in the binary. The one exception is `004124a0`, which `start.mps` shows belongs to `RSelList`, not the nearer `RKbdInp`. The plan rows record how many members `start.mps` uses on that class. `deActivateDLLs` is the shell DLL's imported `RResourcePort::shutdown`. `ApplyMethodNames.java` may now revise a name it gave earlier, and it skips rows already named. The backup before these names is `ghidra_launcher\TLCLauncher_backup_before_names`.

The API page now shows:
* all 14 launcher-only classes with their factory and handlers: 76 of the 79 members `start.mps` uses have a launcher registration;
* each launcher command's handler;
* for classes the game shares with the shell DLL, the DLL's handlers next to the game's.

The shell DLL registers 9 of the 42 game members that this project could not place yet: `RText` `text`/`font`/`color`, `RAnimation.play`, `RCompositeAction.add`, `RHotSpot.hit`, and `RKbdInp` `key`/`closeKey`/`checkCD`. The game must register them too, by a path not found yet.

## Engine names from the DLLs (`scripts\FuncFingerprints.java` → `tools\Match-EngineNames.ps1` → `Match-EngineClasses.ps1` → `Plan-EngineNames.ps1` → `scripts\ApplyEngineNames.java`)
`5THAD32.EXE` links the trinket engine and the `OM` library in statically. The launcher's `TLCLLTrinketcore.dll`, `TLCLLShelldll.dll` and `ompp32x.tlc` are a 2002 build of the same sources that export the real C++ names.

1. **`FuncFingerprints.java`** (read-only) writes `notes\engine_match\<binary>.fp.tsv` for the game and for each DLL. Each function gets:
   * a hash of its instructions, with branch targets, referenced addresses and constants ≥ 0x10000 masked;
   * a mnemonic-only hash;
   * its callees in order (internal through thunks; imports by IAT name);
   * the strings it references.
2. **`Match-EngineNames.ps1`** pairs functions only while both are the last ones left with a key, in rounds until nothing changes:
   * **exact:** same masked code, ≥ 6 instructions;
   * **strings:** same strings;
   * **shape:** same mnemonics, ≥ 12 instructions;
   * **calls:** the callees of a matched pair, position by position (an imported callee such as `X:OMScriptableObject::sobAddDataProperty` gives the name directly);
   * **callers:** a function whose only callers are matched and call it from the same place.

   A game script handler (`get_x`/`set_x`) is never paired with a DLL handler for a different member (`sobGetY`). This rule removed all 13 class disagreements in the first run, which were look-alike getters.

   Result (`matches.tsv`): 855 of the game's 4,883 functions, 685 of them to a real exported name. By tier: exact 502, calls 149, shape 128, strings 60, callers 16. By DLL: ompp32x 391, TLCLLTrinketcore 280, TLCLLShelldll 184. Of the 56 matched functions whose game class was already known, every one agrees. The one exception is `Script::nextArg`, which is really `OMScriptableObject::nextParameter`.
3. **`Match-EngineClasses.ps1`** compares virtual-function tables. The DLLs export theirs as `??_7Class@@6B@`, and the script counts the slots where both tables hold matched functions. A derived class that overrides nothing has the same slots as its base, so a DLL class goes to the base-most game candidate (by `classes.tsv` base chains). A class with no vtable evidence can still be named by its constructor or destructor. This mapped 29 classes (`classes.tsv`). 25 `Class_…` names were renamed: `Class_004cb6b4` = `OMTrinket`, `Class_004cb5b0` = `OMScriptableObject`, `Class_004cb288` = `OMApp`, `Class_004cb0e4` = `OMTask`, `Class_004cb51c` = `OMNListBox`, `Class_004ca9a4` = `Action`, `Class_004c82f0` = `OMLinkToFct` …. The other four already had the right names (`OMAnimation`, `RQueue`, `RRandomAction`, `RCompositeAction`).
4. **`Plan-EngineNames.ps1` and `ApplyEngineNames.java`**:
   * The class namespaces and their structure types were renamed.
   * 656 functions with automatic names were renamed and moved into the real class, e.g. `OMWindow::keyDown`, `OMTrinket::trUnstamp`, `YVariable::operator_int`, `OMTrinket::sobAssignProperties`, `OMScriptableObject::sobAddDataProperty`.
   * 29 functions named from script evidence keep their names and get the engine name in the plate comment ("Engine name: … in <dll> @ … (matched by …); <signature>").
   * The game's `RSmackerMovie` is the launcher's `RBinkMovie` (Bink replaced Smacker). It keeps its name, and its matched helpers are named `RSmackerMovie::…`.

In the export, `OM…::`/`Y…::` calls went from 614 to 3,787 and NameAuto names went from 13,803 to 10,575. The export is still 7,478 decompiled, 1 CRT failure, 0 warnings.

Two corrections to earlier readings:
* `Class_004cb5c0::ctor_or_dtor` is `OMScriptableObject::sobAddDataProperty` (it makes the property object), not the property's constructor.
* The trinket base's slot-3 function `00485fb0` is `OMTrinket::sobAssignProperties`, with handlers `sobSetX`, `sobPlace` ….

`Build-ScriptApi.ps1` accepts the new call forms (links built in place as `local.field_0x10 = handler`, `&this->super_…`). It reads `classes.plan.tsv` to apply the renames to `classes.tsv`. The API page now shows chains like `RText : OMTrinket : OMScriptableObject`. Its counts are unchanged except for the `born` event, which the `OMScriptableObject` constructor registers for every scriptable class.

The backup before this step is `ghidra_backup_before_enginenames`.

### Round two: fuzzy matching (backup `ghidra_backup_before_enginenames2`)
* **Tokens:** `FuncFingerprints.java` now also writes a token per instruction, with register names abstracted so a different register allocation still compares equal.
* **Fuzzy tier** (`Match-EngineNames.ps1`, a small C# helper): the share of instruction 3-grams two functions have in common. A pair counts only when each is the other's best, the score is ≥ 0.35, the runner-up is at least 0.04 lower, and the sizes are within 40%.
  * `-Evaluate` tests the rule on the pairs the other tiers found whose code differs. At every setting from 0.55 down to 0.20 it accepted 86–195 of them and got none wrong.
  * A fuzzy pair must also agree with a game class that is already named (the same class or one of its bases).
  * The handler rule now covers method handlers (`play_x` vs `sobX`, where one name must contain the other).
* **Aligned callees:** the call-graph tier aligns two callee lists of different length on the positions already explained, then pairs equally long gaps.
* **Result:** 1,030 game functions matched (822 with a real name): exact 503, calls 192, shape 128, fuzzy 124, strings 60, callers 23. No earlier pair was lost or changed partner. 131 more functions renamed, 35 annotated.
* **Classes:** `Match-EngineClasses.ps1` found 5 more: `AOBackground`, `OMCanvas`, `OMSound`, `OMIStreamDLL16`, `OMIStreamFile` (30 in all). It now refuses a tie between sibling classes; about 20 `Action` subclasses look equally like `VerbAction`. `ApplyEngineNames.java` merges a class into a namespace an earlier run already made.
* **Leftover old names:** `RenameClassArtifacts.java` renames what `RecoverStructsMsvc` derived from old class names: 125 types (`Class_X_vtbl` …), 53 fields (`super_Class_X`) and 30 `vtable_` labels. Old names now survive only in comments.
* **API page:** `Build-ScriptApi.ps1` has a third pass that reads every `sobAdd…Property` call in the export, including names Ghidra left as data (`&DAT_004d0e5c` = "add"). It added 25 members, which cut the game's unexplained used members from 42 to 26.


### Fields and vtable entries from the engine names (backup `ghidra_backup_before_vtslots`)
* **Accessor fields:** `tools\Plan-EngineFieldNames.ps1` names a field when an engine accessor touches exactly one field of `this`. A setter must use `param_1` in that statement; a getter must return it. It named 5, applied with `ApplyFieldNames.java` (`notes\classes\engine_fields.plan.tsv`): `OMTrinket.rect`, `OMApp.rect`, `OMWndCanvas.cursor`, `Action.isActive`, `Action.finishedLink`. That gave 57 uses. There are few because most of the engine's accessors were inline in its headers.
* **Vtable entries:** `scripts\SyncVtableSlotNames.java` renames each `<Class>_vtbl` entry after the function now in that slot. 96 entries in 82 tables changed.
* **Indexed virtual calls:** 428 calls read like `this->super_OMScriptableObject.vtable[2].do_nothing_10(…)`, because every struct embedded its base and the vtable pointer had the root class's type. Fixed by flattening; see the next section.
* **Members without a registration:** `Build-ScriptApi.ps1` now recognises two kinds, and the page shows them:
  * 27 key names, read from the function that turns key codes into names (`str_Backspace` @ `0049b1a0`, e.g. `case 0xe814` → "F6");
  * 26 properties that C++ code creates at run time (`OMScriptableObject::sobSet(g_worldPort, "currentLevel", …)`, `Class_004ca8bc`'s constructor for `IMASolved` …).
### Flat class structs (backup `ghidra_backup_before_flatten`)
`scripts\FlattenClassStructs.java` replaced the `super_<Base>` member at offset 0 of 86 class structs with the base's own fields, bases first, and gave each of them a vtable pointer of its own `<Class>_vtbl` type (86 tables, 2,932 typed slots, named after the current function names). Each struct's description records the base chain (`Flattened: fields of OMTrinket : OMScriptableObject …`); `classes.tsv` and the API page still show it too.

| In the export | before | after |
|---|---|---|
| `super_` paths | 3,751 | 224 |
| indexed virtual calls `vtable[n].x` | 428 | 14 |
| named virtual calls `vtable->x` | 99 | 636 |
| calls through placeholder slots (`do_nothing`, purecall, `vfN`) | 479 | 131 |
| `(Base *)this` casts | 3,602 | 4,174 |

The extra casts are the price: a base-class method called on a derived object now needs one. The 224 `super_` paths left are classes whose base is not at offset 0 or was not recovered as a struct (for example `OMTBackground`). Because base fields are now copies, `ApplyFieldNames.java` also names the copy in every class whose chain lists the base, while the copy still has its recovered name (`inheritedCopies` in its output).
### Virtual method names from the DLL tables (backup `ghidra_backup_before_dllslots`)
The DLLs export both their vtables (`??_7Class@@6B@`) and the functions in them (`?method@Class@@…`). So a DLL slot has a method name even when its body is a shared empty function, which is what the game's placeholder entries (`do_nothing_10`, `call_amsg_exit` …) are. `tools\Plan-VtableSlotNames.ps1` names the entries of each game `<Class>_vtbl` from the nearest class in its base chain that was matched to a DLL class. `scripts\ApplyVtableSlotNames.java` applies them (`notes\engine_match\vslots.plan.tsv`; `-Dump "bin|Class"` prints a DLL table with its export names).
* **The tables are aligned, not compared by position.** The game's engine is older than the DLLs and its tables differ: the DLL's `OMTrinket` slot 9 (`trSetSpotCursor`) is the game's slot 8. Naming by position gave 50 conflicts with functions that were already matched exactly. Now a slot holding a matched function pins the offset between the two tables. A slot is named only at a pin, between two pins with the same offset, or before a first pin at offset 0. 205 slots between disagreeing pins are left.
* **Result:** 2,264 slots in 75 tables planned (44 at a shifted position), 1,190 entries renamed. 1,205 slots whose function already had a real name agree.
* **One wrong fuzzy match found and fixed:** the game's `OMAnimation` slot 69 had been fuzzy-matched to `getPixel`, which is not virtual in the DLL; the aligned slot says `visiblePixel`. The apply script renames a function whose name came from the fuzzy tier when the aligned slot disagrees, and notes it on the function. This is the first error found in the 124 fuzzy names.
* **In the export:** virtual calls through automatically named entries went from 339 to 128. `OMTrinket::trSetX` now reads `(*this->vtable->trTouch)(this,0,param_1,0)`.
* **Re-running:** run this step after the engine-name and flattening steps, because the plan reads the pins from `matches.tsv`.
### Engine prototypes (backup `ghidra_backup_before_signatures`)
The DLL exports are C++-mangled, so each engine-name plate keeps the full prototype, for example `public: virtual int __thiscall OMTrinket::overlaps(class OMRegion const &)const`. `scripts\ApplyEngineSignatures.java` applies these to the game functions, and `[dry]` only reports.
* **Types:** `class X *` and `class X &` become a pointer to the struct `X`; primitive types map directly; function pointers become `void *`. A function is skipped when it takes or returns a class by value, takes varargs, or uses an unknown type.
* **Constructors** return a pointer to their class. MSVC returns `this` in EAX and callers use it; giving them `void` at first raised `extraout_` by 183.
* **Guards:** for `__thiscall` and `__stdcall`, the parameter sizes must equal the function's own `ret N`. This caught 7 functions whose prototype changed between the game's engine and the DLLs, e.g. `RCharacter::setSettlePoseID` pops 4 bytes where the DLL's takes `(short,int)`. A fuzzy-matched function is applied only when this check can be made, so 22 were skipped.
* **Result:** 735 prototypes applied. After that, every `<Class>_vtbl` entry is re-typed from the function in its slot (1,350 entries).
* **Slots that subclasses add:** typed returns such as `getChildById` → `OMTrinket *` exposed calls to virtuals that only subclasses have. Those printed as indexes past the end of the base table (`vtable[1].overlaps_16`, 14 → 120). `scripts\PadVtablesForSubclasses.java` extends 7 base tables with the slots their subclasses add: 140 named where every subclass agrees (e.g. `suspend`), 99 as `derived_slot_<n>` (thiscall varargs). It can be re-run, and it first removes what it added.

| In the export | before | after |
|---|---|---|
| raw virtual calls `(**(code **)(*p + 0x..))` | 1,772 | 1,477 |
| indexed virtual calls | 14 | 12 |
| named virtual calls `->vtable->x` | 636 | 920 |
| class-typed variables | 2,397 | 2,928 |
| `extraout_` | 818 | 708 |
| `unaff_` | 542 | 532 |

`RCharacter::play_pause` now reads `(*pOVar2->vtable->suspend)(pOVar2)` for each child. Most of the 1,477 raw calls left are on objects that only the game's own code knows the type of (for example the `OMCanvas` field at `0x70`); the DLLs say nothing about those.
### 100% decompiled (backups `ghidra_backup_before_fpufix`, `_before_switches`, `_before_allocaprobe`; launcher `TLCLauncher_backup_before_jumptable`, `TLCLLTrinketcore_backup_before_switches`)
Every function with code in all five binaries decompiles, and every instruction in their `.text` is inside a function:

| Binary | functions with code | decompiled | of which thunk stubs | imports | loose code in .text |
|---|---|---|---|---|---|
| 5THAD32.EXE | 7,478 | 7,478 | 2,595 | 288 | 0 |
| TLCLauncher.exe | 1,868 | 1,868 | 1,046 | 450 | 0 |
| TLCLLShelldll.dll | 2,031 | 2,031 | 232 | 421 | 0 |
| TLCLLTrinketcore.dll | 1,095 | 1,095 | 62 | 174 | 0 |
| ompp32x.tlc | 2,261 | 2,261 | 316 | 304 | 0 |

What was missing, and the fixes:
* **The export's counts were wrong.** `functions=` includes imports, which the loop never visits, so `externals=0` was false, and `decompiled=` also counted failures. `ExportDecomp.java` now reports `externals`, `withCode`, `decompiled` (successes only) and the thunk stubs.
* **One function failed: the C runtime's x87 log helper @ `004a4b82`** ("Overlapping input varnodes"). It reads overlapping pieces of its stack, so any fixed stack parameters break the decompiler. `FixFpuHelperPrototype.java` gives it no formal parameters and a `float10` return pinned to ST0 with custom storage; without that, Ghidra invents a hidden `__return_storage_ptr__` for 10-byte returns. `TryDecompileFixes.java` tests candidate prototypes in a rolled-back transaction.
* **7 switch statements printed without their cases** (1 in the game, 1 in TLCLauncher, 5 in TLCLLTrinketcore). The decompiler said "Too many branches" and treated the jump as a call. `ClassifyIndirectJumps.java` separates them from the indirect tail calls, which make up all the other warnings of that kind and are correctly shown as calls: `JMP [import]`, `JMP [reg+N]`, `JMP reg`. `FixJumpTable.java <jmp>` reads the case count from the bound check (or the table), types the table, adds the case references, regrows the body, and writes a decompiler jump-table override.
  * The launcher's switch table had never been recovered, so 846 bytes of its cases were outside any function.
  * Four of the TLCLLTrinketcore switches sat in "functions" that nothing references: loop bodies split off their parent. `MergeFragments.java` merges such a piece back, refusing if anything references it. `AddUnreachableToBody.java` adds the 8 dead bytes at each piece's start, which the parent's `JMP` skips, to the parent with a note.
* **Thunks are exported as stubs.** This Ghidra decompiles a thunk as a full copy of its target, so 1,818 game functions appeared twice and so did their warnings. A thunk now prints as `/* thunk: jumps to X @ addr */` plus its prototype, and the game's export dropped from 7.0 MB to 5.5 MB. Other tools already skipped thunk entries; the API data is unchanged.
* **`_alloca_probe` @ `004a3810` had no call fixup**, so the decompiler did not know it moves ESP down by EAX. `SetCallFixup.java <addr|find> alloca_probe _alloca_probe [dry]` attaches the compiler spec's `alloca_probe` fixup. Its 11 callers in the game gained 278 lines that had been silently missing; TLCLauncher's one caller gained 5. The DLLs have no probe.
* **What the remaining warnings mean** (`CheckUnreachableBlocks.java` explains each "Removing unreachable block"):
  * 35 in the game: 9 are real dead code, a null check on a constant function pointer in `OMBkgdLoadedFile`; the rest are `__except` resume points in C-runtime functions, where the handler zeroes the buffer, so from there the code always takes the exit. The main functions contain that code (checked for `LCMapStringW`).
  * "Could not recover jumptable … Too many branches": all indirect tail calls.
  * "Exceeded maximum restarts" (1 launcher, 2 shell DLL), "Type propagation not settling" (2): the code is shown, only the types may be rough.
### Classes for untyped methods, and object-pointer fields (backup `ghidra_backup_before_methodclasses`)
**Progress before this step** (game, without thunks):

| Measure | Done | % |
|---|---|---|
| decompiled | 7,478 / 7,478 | 100% |
| functions with a real name | 1,552 / 4,883 | 32% |
| classes with a real name | 63 / 171 | 37% |
| virtual calls by name | 696 / 1,820 | 38% |
| field accesses with a real name | 2,180 / 7,820 | 28% |

The real names are engine 822, script/registration 627, library 103; the rest of the functions have automatic names.

* **`tools\Plan-MethodClasses.ps1`** finds the class of functions that take `this` but belong to no class (`void *this`; 1,361 of them).
  * **Evidence:** a call that passes the callee an object of a known class: `callee(this, …)` from a method of S; `callee(p, …)` where `p` is declared `S *`; or `p` / `&local_N` that the same function casts to S for an S method, or declares as `S local_N`.
  * **The class:** the closest common base of all such objects, and votes with no common base leave the function alone.
  * **Propagation:** a function given a class counts as evidence for its own callees, repeated until nothing changes.
* **`scripts\ApplyMethodClasses.java`** moves each function into the class with `__thiscall`, and refuses the change when `this` would not get the `/classes` struct.
* **`tools\Plan-FieldTypes.ps1`** + **`scripts\ApplyFieldTypes.java`** type fields and globals that hold objects.
  * **Evidence:** they are passed as `this` to a method with a cast, or a variable of a class type is stored in them.
  * **The type:** for stores, the closest common base of what is stored, and a cast to a more derived class counts as a conflict.
  * **Guard:** only untyped fields are changed, never a field that already has a class type, together with their flattened copies in subclasses.
* **Run:** the three were run in a loop with the export, 3 rounds until nothing changed. 175 functions were moved into classes, and 4 fields (+29 subclass copies) and 3 globals were typed. Only about 30 stores of class pointers into fields exist in the export, so field typing stays small.

| In the export | before | after |
|---|---|---|
| functions with `void *this` | 1,361 | 1,186 |
| raw `(int)this + N` accesses | 4,099 | 3,189 |
| field accesses with a real name | 2,180 | 2,503 |
| virtual calls by name | 696 | 821 |
| raw virtual calls | 1,124 | 1,019 |
| class-typed variables | 854 | 1,006 |
| `unaff_` / `extraout_` | 493 / 592 | 494 / 594 |

The remaining 1,186 untyped methods are called only with untyped values (an `int` local, a pointer read from a raw offset), so there is nothing to vote with.
### Parameter types from call sites (backup `ghidra_backup_before_paramtypes`)
`tools\Plan-ParamTypes.ps1` + `scripts\ApplyParamTypes.java` type a parameter that is still untyped when every call site passes an object of a known class in that position: `this` in a method of S, a variable declared `S *`, or `&local_N` declared `S local_N`. A call site with an untyped value blocks the parameter, so a generic helper is not typed from the one call that happens to be known. A non-zero number or a string disqualifies the parameter. The type is the closest common base of the votes. Only the code after the signature is scanned, with comments removed; at first, signatures and plates counted as call sites that never vote, and nothing passed.

Run in a loop with the method-class and field-type passes until nothing changed (3 rounds): 62 parameters typed (class-typed parameters 118 → 180). The knock-on effect was small: 4 more virtual calls and 4 more field accesses by name, with no regressions. **The typing that the export's own evidence supports is now exhausted:** what is left untyped is reached only through untyped values.
### Class names from game strings and 4th Grade RTTI (backup `ghidra_backup_before_classnames2`)
21 unnamed classes now have names, so 84 of 171 classes are named (49%, up from 37%). Each name has evidence in `notes\classes\class_names.extra.tsv`. `tools\Plan-EngineNames.ps1` appends that file to `notes\engine_match\classes.plan.tsv`, so a re-run keeps the names.
* **17 `Action` subclasses from the game's own strings.** Each action type is registered with `Action::registerAction("MoveXYAction", create)`. `scripts\ShowActionRecords.java` (read-only) follows each create function and its callees. The create function stores the `OMScriptableObject` vtable, then `Action`'s, then the class's own vtable. The 7 action classes that already had names all agree with their strings. Output: `notes\ref_cf4\action_records.txt`.
* **`OMWaveSound`:** its `isA()` (vtable slot 1) returns "OMWaveSound".
* **`RAnswer`, `OMFont`, `RContainer` from 4th Grade's Borland RTTI**, copied read-only to `notes\ref_cf4\cf4_rtti_classes.txt`. `tools\Plan-ClassNamesFromCf4.ps1` takes a name when every named subclass of the unnamed class has the same direct base in 4th Grade, that base is unused here, and the vtable slot counts agree. The 53 classes both games name have identical slot counts.
  * **Kept as a hint, not applied:** `MapButton`, the only `RPButton` subclass in 4th Grade. 5th Grade could have a different one.
  * **Object sizes are not used:** they differ between the games (`CharacterSpeechAction` is 44 bytes here, 40 in 4th Grade).
* **Constructors and destructors:** `scripts\ApplyCtorDtorNames.java` names 46 `ctor_or_dtor` functions (35 constructors, 11 destructors) from `notes\classes\ctor_dtor.plan.tsv`.
  * A function becomes `X::X` when it calls the base constructor, or calls a method on `this` before storing X's vtable (MSVC runs the base constructor first).
  * A function becomes `X::~X` when it calls the base destructor.

| In the export | before | after |
|---|---|---|
| `Class_` mentions | 2,812 | 2,090 |
| functions in a `Class_` namespace | 586 | 375 |
| `ctor_or_dtor` functions | 289 | 243 |
### Callback links `OMLinkToObj<T>` (backup `ghidra_backup_before_linkclasses`)
63 of the unnamed classes have 5 vtable slots, the same as `OMLinkToFct`. They are template callback links: an object, a member function and an argument. They have `execute(void *)`, `execute()`, `copy()`, `setObject` and `getObject`, and they are used mostly by the `registerScriptMembers` methods to bind script properties to getters and setters. 4th Grade's RTTI names this template `OMLinkToObj<T>` (base `OMLink`), with one instantiation per class T. The 5th Grade engine DLLs have only `OMLink` and `OMLinkToFct`, because the templates are compiled into the game.

**`tools\Plan-LinkClasses.ps1`** names a 5-slot class `OMLinkToObj<T>` when all of these hold:
* **Copy:** one of its methods allocates a copy and stores its own vtable in it.
* **Execute:** vtable slot 0 or 1 calls through a stored function pointer. The slots are read from the exe, because identical template code is shared between instantiations.
* **One object class:** every construction, by a constructor call or built in place (`local.vtable = …; local.field_0x8 = this`), stores an object of one class T.
* **Unique:** a T found for more than one link class names none of them. `OMTrinket` (3) and `OMAnimation` (2) stay unnamed, because some may be built for a subclass in an inherited method.

16 classes were named (`OMLinkToObj<RText>`, `<RPuzzle>`, `<RSelList>`, `<RLapTrap>`…). They are added to `notes\classes\class_names.extra.tsv`. **Classes named: 100 of 171 (58%).** `Class_` mentions dropped from 2,118 to 1,825, and functions in a `Class_` namespace from 375 to 303. All 7,478 functions still decompile, with no change in warnings. The fields are left as `field_0x…` because no names for them exist in either game.
### Player, Property, IWS2MapAction, more links, and five wrong engine names (backup `ghidra_backup_before_classnames3`)
**Classes named: 122 of 171 (71%).** `Class_` mentions dropped from 1,825 to 1,535, and the export has 1,313 `OMLinkToObj<` mentions. All 7,478 functions still decompile, with no warnings, and `unaff_`/`extraout_` are unchanged (494/594).
* **`IWS2MapAction` (`Class_004cad2c`).** `ShowActionRecords.java` had missed this action because its pattern allowed no digit in the name; with that fixed it finds the name, and its create function writes vtable 004cad2c last. `Plan-ClassNamesFromCf4.ps1` rule B gave `MapAction` for a different class (`Class_004ca95c`, which `ActionContainer::sobAdd` builds around an object). 4th Grade's `MapAction` is this game's `IWS2MapAction`, so rule B's results stay hints and are never applied.
* **`Player` (`Class_004ca914`, the 1,600-byte game state).** 4th Grade's RTTI class `Player` also has one vtable slot. Both register the same game-specific script properties: 15 are shared, e.g. `playerName`, `seenLapTrapInPractice`, `wsTotalCorrectGuessCount`, `isAutoLevelingEnabled`.
* **`Property`, `IntProperty`, `StringProperty` (`Class_004ca8a8`, `_8bc`, `_8e8`).**
  * In 4th Grade: `Property` is 0x14 bytes with 4 slots, and has two 0x18 subclasses. This game's three classes have the same sizes, slot counts and hierarchy.
  * `IntProperty`: `Player` builds it as `(name, 1, 2)` for `seenChooseActivity` and `isBackgroundMusicOff`, exactly as 4th Grade's `IntProperty::IntProperty` is called.
  * `StringProperty`: its value setter frees the old string and stores a copy.
* **17 more `OMLinkToObj<T>`** (`<RContainer>`, `<RDatasetBank>`, `<RPButton>`, `<YThread>`…; `notes\classes\link_classes2.plan.tsv`).
  * `Plan-LinkClasses.ps1` now also reads links built in separate stack variables (`local_14 = &vtable_X; local_c = this;`, the object 8 bytes above the vtable). It also takes the type of a typed local.
  * Two cases name nothing: a `void *this`, and a T that already has a named link class.
  * Not named: `Class_004ca918` (21× `Player` but 6× untyped `this`), and the `IntProperty`/`StringProperty` links (half their objects are untyped).
* **Five engine names the game contradicts**, fixed by `scripts\ApplyMethodFixes.java` from `notes\classes\method_names.fix.tsv`. That file has the address, the expected current name, the new class and name, and the evidence. `Plan-EngineNames.ps1` keeps these rows as notes, so a re-run doesn't undo them.
  * `RCC::RCC` → `EmptyAction::EmptyAction`, because it stores `vtable_EmptyAction` after `Action::Action`.
  * `SpeechAction::SpeechAction` → `SoundAction::SoundAction`.
  * `SpeechAction::creator` → `SoundAction::creator`: "SoundAction" is registered with this function.
  * `SoundAction::creator` → `MovieAction::creator`: "MovieAction" is registered with this function.
  * `OMNControl::~OMNControl` → `OMNListBox::~OMNListBox`: it stores `vtable_OMNListBox` first, which is what an MSVC destructor does with its own vtable. The DLL's `OMNControl` destructor body is inlined in it.
  * How they were found: a scan for constructors and destructors whose vtable store disagrees with their class, plus the registration strings. The fuzzy or short exact matches had picked a look-alike. The now-empty `RCC` and `SpeechAction` namespaces were removed.
### 4th Grade game classes by constructor, methods by vtable (backup `ghidra_backup_before_classnames4`)
**Classes named: 137 of 171 (80%).** `Class_` mentions dropped from 1,535 to 1,243, and 325 untyped methods moved into their classes. Virtual calls by name went from 825 to 874, and `unaff_` from 494 to 490. All 7,478 functions still decompile, with no warnings.
* **Six classes matched to 4th Grade classes by their constructors.** In each case the code is the same statement for statement. The 4th Grade constructors are in its export, which was read only.
  * **`BigOleButton`:** the frame formula `a*16 + (b-1)*4 + 1 + (flag ? 2 : 0)` and the copied click link.
  * **`BigOleButtonGroup`:** it reads `currentLevel` and builds `BigOleButton` parts.
  * **`AutoLevelCheckBox`:** it reads `isAutoLevelingEnabled`; checked shows frame 1, unchecked frame 2.
  * **`MapButton`:** an `RPButton` base, a link, and a state frame chosen by comparing an argument with a global. Its state rule differs in detail.
  * **`OMTCursor` and `OMAnimCursor`:** they have the same constructors (`OMTrinket` plus an `OMCursor` member; and `cursors.rsc` through `OMIStreamDLL16`). The DLL-matched `OMTCursor::set`, `vActivate` and `vShow` sit in that class's vtables. `OMTCursor`'s primary vtable is 004cbeac, which is still listed as `Class_004cbeac`.
  * The size each subclass adds to its base also agrees between the games, except `BigOleButtonGroup` (+0xc in 4th Grade, +0x10 here).
* **`ApplyEngineNames.java` now renames constructors named after the old class.** For example, `X::Class_004cbe90` becomes `X::X`. Three were fixed by hand through `method_names.fix.tsv`.
* **`tools\Plan-LinkOwnerMethods.ps1`** gives an untyped `this` (`void *this`) the class of the callback links it builds around it.
  * Votes: a named `OMLinkToObj<T>` votes T, and so does a member function of class T, if T has no subclasses.
  * The nearest assignment is used, because the stack locals are reused.
  * 14 functions moved (13 `RLapTrap`, 1 `Player`); output in `notes\classes\link_methods.plan.tsv`.
* **`tools\Plan-VtableOwnerMethods.ps1`** gives an untyped method the class whose vtable is the only one that holds it (slots read from the exe, thunks followed). 317 functions were moved, in three rounds (`vtable_methods*.plan.tsv`).
  * Not moved: 59 functions held by several vtables, 57 held only by unnamed classes' vtables, and 6 whose class has no `/classes` struct (`AOBackground`, `VerbAction`).
* **9 more `OMLinkToObj<T>`** (`notes\classes\link_classes3.plan.tsv`): `<Player>` (27 constructions), plus one per action class: `DelayAction`, `RandomDelayAction`, `IWS2MapAction`, `MoveX/Y/XYAction`, `MovieAction`, `SndWaveAction`.
  * `Class_004ca98c` is probably `OMLinkToObj<Action>`. Its objects are `Action` or `Action` subclasses (the `finished` link), so it isn't named by the one-class rule. (Named in the next round by rule 2.)

### Engine families, the last links, and what has no evidence (backup `ghidra_backup_before_classnames5`)
**Classes named: 164 of 171 (96%).** `Class_` mentions dropped from 1,243 to 880, 44 more methods moved into their classes, and virtual calls by name went from 874 to 912 (`unaff_` 490 → 487). All 7,478 functions still decompile, with no warnings.
* **Rule 2 in `Plan-LinkClasses.ps1`.** Untyped objects are ignored. Every typed object must be T or a subclass of T, at least two must be exactly T, and 4th Grade must have `OMLinkToObj<T>`. The planner now also reads `xStack_NN` locals. 8 links (`link_classes4.plan.tsv`): `<Action>`, `<ActionContainer>`, `<BigOleButtonGroup>`, `<IntProperty>`, `<StringProperty>`, `<EffectsWindow>`, `<SoundAction>`, `<OMIStreamDLL16>`.
* **Engine class families, matched by 4th Grade RTTI shape plus code.**
  * **`OMScriptableObjectProperty`:** abstract (slot 0 is the pure-call stub), slot 2 is the DLL's `get`. Its subclasses are told apart by who allocates them:
    * `OMSDataProperty`: 0x14 bytes, built by `sobAddDataProperty`.
    * `OMSEventProperty`: 0x14 bytes, built by `sobAddEventProperty`.
    * `OMSMethodProperty`: 0x10 bytes, built by `sobAddMethodProperty`.
  * **`OMResMgrFile`:** 4 slots, and the global file list. Its subclasses are told apart by size and what they own:
    * `OMResMgrFileDLL16`: 0x10 bytes; it frees the library.
    * `OMResMgrFileRes`: 0x14 bytes; it owns an `OMResFile`.
  * **`OMTrinketWindow` (004cb61c) and its subclass `EffectsWindow` (004c8d90):** both vtables hold the DLL-matched `tw*` methods. The subclass's slot 16 is `EffectsWindow::service`.
  * **`OMTCursor`:** its primary vtable 004cbeac was merged in. The labels are now `vtable_OMTCursor_OMCursor` (004cbe90) and `vtable_OMAnimCursor_OMCursor` (004cbfd4), through the new `scripts\RenameLabels.java` and `notes\classes\labels.fix.tsv`.
* **More links, each built only around one class:**
  * `<RDialog>`, `<OMAnimation>`, `<OMTrinket>`, `<OMPopUpMenu>`, `<AnimAction>`.
  * `<OMAnimation>`: read from the instructions with the new `scripts\DumpInstructions.java`, because the decompiler hides the stack object.
  * `<OMTCursor>`: built in `OMTCursor::set`.
  * `<OMTrinketWindow>`: built in its constructor.
  * `<OMScriptableObject>`: binds `sobPass`.
  * `<eventRecord>`: sits directly before `OMLinkToObj<YThread>`, as in 4th Grade. Its object is the record made in `YThread::step` right after `eventRecord::remove`.
* **Two misfiled methods** were moved through `method_names.fix.tsv`:
  * 00430eb0 → `RDialog`.
  * 0043f2a0 → `Class_004ca56c`.
* **Still unnamed: 7, for lack of evidence.** None has a class-name string in the exe or a 4th Grade counterpart:
  * `Class_004ca56c`: the 316-byte `OMMultiTrinket` toggle that `RLapTrap` builds for the music/animation settings. Every 4th Grade `OMMultiTrinket` subclass with 67 slots is already taken.
  * `Class_004ca6b0`: its `OMLinkToObj<…>`.
  * `Class_004ca95c`: an `Action` that finds another action by heap name and forwards start/stop to it.
  * `Class_004c96b4` / `Class_004c96a4`: the `lineFilter %d %s` / `parse` reader, which is not in 4th Grade.
  * `Class_004c8a58`, `Class_004c8e70`: 1-slot records. (Both named in the next round.)

### DataSet, TrinketRecord, constructors and destructors, link slots (backup `ghidra_backup_before_classnames6`)
**Classes named: 166 of 171 (97%).** Functions with a non-automatic name went from 1,692 to 2,198 of 4,883 (34.7% → 45.0%). All 7,478 functions still decompile, with no warnings.
* **`DataSet` (`Class_004c8a58`):**
  * `RPuzzle`'s constructor allocates 0x24 bytes for it, as 4th Grade's does.
  * Its constructor sets up one list (depth -1 at +0x1c, count 0 at +0x20), and its destructor deletes the entries through their vtables. Both follow 4th Grade's `DataSet` statement for statement.
* **`TrinketRecord` (`Class_004c8e70`):**
  * `OMMultiTrinket::addTrinket` is an exact 206/206-instruction match to the shell DLL's, which allocates a 0x18-byte `TrinketRecord`. The name comes from DLL exports such as `coversTrinket(class TrinketRecord const *)`.
* **`RDatasetBank::play_load` (004327f0):** registered as the script method `load`. It had been taken for a constructor of `Class_004c96b4`, because it stores that vtable into the line-filter objects it creates.
* **`operator_delete` (004a29bd, was `helper_DeleteMenu_str_CURSOR`):** a cdecl function that only calls the heap free, with 1,111 callers.
* **`scripts\PlanCtorDtorNames.java`** (read only; writes `notes\classes\ctor_dtor.plan.tsv` for `ApplyMethodFixes.java`) named 211 `ctor_or_dtor` functions by MSVC 6 rules:
  * 69 scalar deleting destructors: they call one function on `this`, then `operator delete` when bit 0 of their flag is set. That one function is the destructor (69 `~C`).
  * 73 constructors: they return `this` and are no vtable slot.
  * Overloads get `_2`, `_3` and so on.
  * 40 are left. Most are 2-argument link and property methods, and the planner skips anything its rules don't decide.
* **`scripts\ApplyLinkSlotNames.java`** named the five slots of 59 `OMLinkToObj<T>` vtables (294 functions): `invokeWithArg`, `invoke`, `clone`, `setTarget`, `getTarget`.
  * These are **role names** read from the instructions. For example, slot 0 ends `RET 0x4` and passes the caller's argument to the function at +0x10. The DLLs export no OMLink method names.
  * A slot is renamed only while its name is automatic and its instructions have the expected shape. One slot (`OMLinkToObj<OMTCursor>` slot 0) didn't match and was left alone.
* **`Class_004ca95c` matches a DLL class statement for statement.** The DLL's `ActionContainer::sobAdd` builds the same object around an existing script object, but the DLL doesn't export that class's name either. Still unnamed: `Class_004ca56c` and its link `Class_004ca6b0`, `Class_004ca95c`, and `Class_004c96b4`/`Class_004c96a4` (`RDatasetBank`'s line filters, which 4th Grade doesn't have).
### Overrides, more deleting destructors, accessors (backup `ghidra_backup_before_overrides`)
Functions with a non-automatic name went from 2,198 to 2,300 of 4,883 (45.0% → 47.1%). All 7,478 functions still decompile, with no warnings. Named virtual calls went from 919 to 912; the cause of that small drop wasn't traced.
* **`tools\Plan-OverrideNames.ps1`** (writes `notes\classes\override_names.plan.tsv`) names overrides: if class C's slot s has an automatic name, and the nearest base with slot s holds a different, named function there, C's function takes that name.
  * A function in several vtables is named only when all its bases agree. 13 were skipped because they don't.
  * 71 named in two passes, mostly `Action` `start`/`halt`, plus `covers`, `trStamp`, `trInvalidate`, `mouseDown/Up/Move` and slot-0 `scalar_deleting_destructor`s.
* **`scripts\PlanDeletingDtors.java`** (read only; writes `deleting_dtors.plan.tsv`) found 25 more scalar deleting destructors. Each wraps a destructor that already had a name (`~X`), such as `RScenePort`, `RWorldPort`, `ActionContainer` and `RDatasetBank`.
* **6 accessors** whose field already has a name became `setField_<field>`/`getField_<field>` (`RAnswer` extra margins and `value`, `RAnimation` `frameNotification`). The plain `set_<field>` names were already taken by the script-property handlers.
  * The other 136 `get_field_`/`set_field_` functions have an untyped `this`, so there's no field name to borrow.
* `PlanCtorDtorNames.java` finds nothing more: 37 `ctor_or_dtor` are left.
* **For later:** several base-class vtable entries are still automatic names and are called often, e.g. `leaf_compute` (108 calls) and `uses_api_DeleteObject_CreateEllipticRgn_5` (51). Naming those base functions would name the calls.
### Functions named from the DLL slot alignment, abstract slots, one wrong name (backup `ghidra_backup_before_slotfunctions`)
Functions with a non-automatic name went from 2,300 to 2,409 of 4,883 (47.1% → 49.3%). **Virtual calls through a real name: 890 of 938 (94.9%).** All 7,478 functions still decompile, with no warnings.
* **`tools\Plan-SlotFunctionNames.ps1`** (writes `notes\classes\slot_function_names.plan.tsv`) gives a function the name of its vtable slot, when that slot is in `vslots.plan.tsv` (aligned with the DLL's exported vtables) and the function still has an automatic name.
  * Example: `leaf_compute` (`return this+0x48`) is slot 17 of `OMTrinket`, the DLL's `OMTrinket::box`, and its 112 virtual calls now read `box`. Tiny functions like this are too common for fingerprints to place.
  * Before, these slot names reached only the vtable entries, and `SyncVtableSlotNames` set them back to the automatic function names.
  * A function in several slots is named only when all the names agree. It goes into the planned class that is a base of the others.
  * 105 functions, e.g. `OMTrinket::trGetX/trGetZ/trGetVisible/trMakeAllDirty/trCheckCursor`, the `OMMultiTrinket` overrides, the `Action` `pause`/`resume`/`copy`/`isInterruptible`, and `OMFont`, `OMWindow` and `OMAnimation` slots. Then `Plan-OverrideNames.ps1` added 4 `OMAnimCursor` overrides.
* **`_purecall` (004a2b6a, was `call_amsg_exit`):** the CRT pure-virtual stub. It only calls `_amsg_exit(0x19)` (`_RT_PUREVIRT`).
  * **`tools\Plan-AbstractSlotNames.ps1`** (writes `notes\engine_match\abstract_slots.plan.tsv` for `ApplyVtableSlotNames.java`) names each `_purecall` slot after its subclasses' overrides, when they all agree. Destructor names don't count as override names.
  * 24 slots named: `OMCanvas` `getHeight/getWidth/setupToDraw/…`, `OMFont` `getAscent/…`, `OMIStream` `getData/reset`, `ActionContainer::actionFinished`, `OMTrinket::trDraw` and others.
  * `SyncVtableSlotNames.java` now leaves `_purecall` slots alone. Before, it gave them the numbered names `call_amsg_exit_1`, `_2` and so on.
* **One wrong engine name undone:** 0046fcd0 was a fuzzy match to `RResourcePort::~RResourcePort` (83 vs 70 instructions).
  * The real destructor is 00440000, which `RResourcePort`'s scalar deleting destructor calls. 0046fcd0 is slot 10 of `OMWaveSound` and calls `waveOutPause`, and an MSVC vtable never holds a destructor directly.
  * It is back to `OMWaveSound::uses_waveOutPause_2`. No other `~X` sits in a vtable.
  * The game's `OMWaveSound` table (16 slots) is ordered differently from the DLL's (`pause` is DLL slot 7), so no names were taken from it.
* New read-only helper: `scripts\ListAutoVslots.java <name,name,…|*>` lists vtable entries with automatic names, with the slot and the function there.
### Engine matcher with seeds (backup `ghidra_backup_before_seeds`)
Functions with a non-automatic name went from 2,409 to 2,419 of 4,883 (49.5%), and virtual calls through a real name from 890 to 891 of 938. All 7,478 functions still decompile, with no warnings.
* **`tools\Match-EngineNames.ps1` has a seed tier.** A game function whose current name is a DLL export name found only once across the three DLLs is paired with that DLL function before the other tiers run, if the sizes are within 50%. Those names come from slot alignment, overrides and script evidence.
  * 725–735 seeds. Matched pairs went from 1,030 to 1,162, but most new pairs are seeds that already had the right name.
  * The fix-file functions (`method_names.fix.tsv`) are now never paired by fuzzy, so the wrong `~RResourcePort`, `SoundAction::creator` and `SpeechAction::creator` matches don't come back.
  * `game.fp.tsv` was regenerated with current names. The previous files are kept as `game.fp.before-seeds.tsv` and `matches.before-seeds.tsv`.
* **26 matches were new, and I reviewed each by hand.** 12 were applied through a filtered plan (`notes\engine_match\names_seeded.plan.tsv` for `ApplyEngineNames.java`):
  * `OMMultiTrinket::freezeTrinket/hideTrinket/showTrinket/stampTrinket/thawTrinket/unstampTrinket`: the first callee of `trFreeze`, `trHide` and so on, 8/8 instructions.
  * `RAnimation::mouseUp`: same strings.
  * `RCompositeAction::pauseAction/resumeAction`: the callee of `pause`/`resume`.
  * `OMNListBox::lostFocus/receivedFocus`: an exact match to `OMNControl`'s.
  * `OMMenu::initMenu`: exact, and it is slot 0 of the DLL's `OMMenu` table.
  * Rejected: `EmptyAction::start` ⇒ `YHeap::reset` (a 7-instruction coincidence; the slot says `start`) and `get_field_0x4_2` ⇒ `OMXMLTree::selectNode` (2 instructions, 1 caller). The rest point at DLL functions without exported names.
  * The full `Plan-EngineNames.ps1` output was not applied wholesale. `classes.plan.tsv` came out identical, and `names.plan.tsv` was restored.
* **Fixed in `Plan-OverrideNames.ps1`:** it counted a base class's `_purecall` as a name to inherit, and planned 66 such rows. They were caught before applying.
* **What is left:** a second pass found no new matches. The unmatched functions are mostly game code that the DLLs don't contain. On the engine side, 369/1,037, 296/1,799 and 497/1,945 DLL functions are matched. `RContainer` slots 71–75 (and 18 other abstract slots) have no named override yet.
### Container answer slots, wrong padded vtable names fixed, vtable destructors and clones (backups `ghidra_backup_before_containers`, `_before_vtrim`)
Functions with a non-automatic name went from 2,419 to 2,456 of 4,883 (**50.3%**). **Virtual calls through a correct real name: 896 of 940 (95.3%).** All 7,478 functions still decompile, with no warnings.
* **`RContainer` slots 67–75, from 5th Grade code** (`notes\classes\container_slots.plan.tsv`, 23 functions). Role names are marked as such in the plate comments.
  * `isFull` (72) and `isSolved` (73): the getters of the script properties `isFull`/`isSolved` return these slots.
  * `disableAnswers`/`enableAnswers` (69/70): `set_enabled` calls one or the other.
  * `acceptsAnswer` (71): called with (answer, point) by the drop checks.
  * `placeAnswer`/`unplaceAnswer` (74/75): called by `addAnswer`/`removeAnswer`, the base functions that keep the answer list and fire `answerPlaced`/`answerRemoved`.
  * `onAnswerFlyOff`/`onAnswerFlyOn` (67/68): they only fire those events.
  * 4th Grade's `RContainer` has the same methods one slot later, because its `AddAnswer` was virtual. The base slots 71–75 (`_purecall`) then took the names via `Plan-AbstractSlotNames.ps1`.
* **`Action::pause`/`resume`** (004598b0/004598d0, were `do_nothing_17/18`): the empty defaults in slots 7/8, which only the `Action` family holds. The script methods `pause`/`resume` call these slots (`action_slots.plan.tsv`).
* **Bug fixed: padded vtable entries had names from the wrong class.**
  * `PadVtablesForSubclasses.java` grows a base's `_vtbl` struct with its subclasses' slots. `SyncVtableSlotNames.java` then renamed those entries from the bytes after the real table, i.e. the next class's table, and overwrote their "added for subclasses" comments.
  * 182 entries were wrong, in `OMScriptableObject` (slots 4–101), `OMTrinket` (67–101) and 5 other tables, prototypes included. Example: a call to `RAnimation::setRepeat` through an `OMTrinket*` read `trGetXY_96`.
  * New `scripts\CheckVtableExtents.java` (read-only) finds each table's real end: the next `vtable_` label, or the first entry that is not a function.
  * New `scripts\TrimVtableStructs.java` cuts structs back to that length. `PadVtablesForSubclasses.java` then re-adds the padding from the subclasses: 98 named, 47 `derived_slot_<k>`. New `scripts\ExtendVtableStructs.java` grows a struct that is shorter than its table (`OMTCursor`, 5 slots).
  * `SyncVtableSlotNames.java` now leaves entries past the real end alone. The padding script never removes entries inside a real table.
  * 17 functions read differently now, e.g. `box` instead of `bkGetCanvas`, and `trGetY/trGetX` instead of `invokeWithArg/bkRestore`. 10 calls that had wrong names now show honest `derived_slot_<k>` names, so the earlier "virtual calls by real name" counts were about 10 too high. This probably explains the unexplained 919 → 912 drop in an earlier round. `derived_slot_` now counts as automatic in the metric.
* **12 vtable functions that were `ctor_or_dtor`** (`vtable_dtors_clones.plan.tsv`):
  * 8 `scalar_deleting_destructor`s with the destructor inlined: `OMSDataProperty`, `OMSEventProperty`, `OMSMethodProperty`, `OMScriptableObjectProperty`, `OMFont`, `OMIStream`, `OMSound` and `Class_004c96b4`. Each is called as `vtable->slot(obj, 1)` for `delete obj`.
  * 4 `clone`s (role name): each allocates an object of the same size and copies the fields into it. They are slot 0 of the three property classes, and slot 2 of the LapTrap link `Class_004ca6b0`.
  * 25 `ctor_or_dtor` are left.
### Function names from 4th Grade by strings and calls (backup `ghidra_backup_before_cf4strings`)
Functions with a non-automatic name went from 2,456 to 2,475 of 4,883 (**50.7%**). Virtual calls are unchanged (896 of 940). All 7,478 functions still decompile, with no warnings. 4th Grade (`cf4\decomp\notes\coverage\4THADV32.EXE.c`) is only read: its export names 4,959 of 5,208 functions. 4th Grade was compiled by Borland and 5th Grade by MSVC, so their code can't be compared directly. These two tools use evidence that survives a change of compiler:
* **`tools\Match-Cf4Strings.ps1`** (writes `notes\ref_cf4\string_matches.tsv`) pairs functions whose set of referenced strings is the same and found only once in each game. 30 pairs; the already-named ones agree in meaning (`compile` ~ `mps_CompileSource`, `doClause` ~ `mpsc_CompileStatement`).
  * 12 applied (`notes\ref_cf4\string_names.plan.tsv`), each read in 5th Grade's code first. Examples:
    * `MovieAction_StaticInit`, `EmptyAction_StaticInit` and `SoundAction_StaticInit` register an action class by name.
    * `ddraw_LoadLibrary`, `app_GetVersionInfo`, `cfg_GetCDDrive`, `ui_LoadTextResource`, `mps_AppendDebugTxt`, `laptrap_ShowCurrentLevel`, `startup_CheckSystemAndDisplay`.
  * Only 136 4th Grade functions show string labels, which limits this tool.
* **`tools\Match-Cf4Calls.ps1`** (writes `call_matches.tsv`) carries names through the call graph.
  * Its anchors are about 400 functions with the same unique name in both games, plus the string pairs. It aligns each pair's callee lists on callees that are already paired, and pairs callees in gaps of equal length.
  * 11 proposed; 7 applied after reading the code (`call_names.plan.tsv`): `cfg_GetDataDir`, `ui_ErrorBox`, `location_NameFromId`, `attrContainer_GetHeldAttribute`, `verb_AddVerb`, `rsc_BuildTypeTables`, `animCursor_Create`.
  * 4 rejected, all paired with no anchored neighbour: `~OMTTFont`'s callee deletes a file, not an array; 00481d70 is a string routine, not `menu_InitFromHMENU`; `OMList_Clear_…` is too generic; `anim_RefreshHover` is not supported by the code. The tool now requires at least one anchor, and it converges with 0 new pairs.
  * Thunks are skipped when the tool resolves call names. Every MSVC function has an incremental-link thunk with the same name, which at first hid almost every callee.
* These names keep 4th Grade's style (`area_Verb`). Each plate comment says it is a 4th Grade name and gives the address there.
* `ApplyMethodFixes.java` now accepts class `Global` to keep a function global. It no longer tries to convert the global namespace into a class.

### C runtime, atexit pairs and static initializers (backup `ghidra_backup_before_crt`)
Functions with a non-automatic name went from 2,475 to 3,241 of 4,883 (**66.4%**). Virtual calls are unchanged (896 of 940). All 7,478 functions still decompile, with no warnings.
* **C runtime (MSVC 6, from 004a2000 on).** 382 functions there had automatic names; 74 remain.
  * `scripts\ListFidMatches.java [threshold]` (read-only) asks Ghidra's Function ID databases. The results are in `notes\classes\fid_matches.txt` (threshold 14.6) and `fid_matches_low.txt` (9). Matches inside game code (MFC `COleControl`, the ambiguous `__Stof`) are rejected.
  * The rest were recognized by hand against the MSVC 6 CRT source, one by one. Each name's evidence gives the constants it was checked on: lock numbers (`_HEAP_LOCK` 9, `_SETLOCALE_LOCK` 0x13), `_flag` bits, errno values, table sizes, and which already-named functions it calls.
  * Plans: `crt_names.plan.tsv` (32) and `crt_names2`–`7` (20, 65, 57, 49, 78, 39). Batches 3–7 come from `crt_namesN.src.tsv` (current name, new name, evidence), turned into plans by address.
  * The 74 left are mostly x87 helpers (`_ceil`/`_floor`-like pairs, `_powhlp`, transcendental dispatch) and exception-frame funclets. Their code fits more than one CRT function, so they are left unnamed.
* **atexit pairs.** 160 functions are named `atexit_register_<obj>` / `atexit_destroy_<obj>` (`notes\classes\atexit_names.plan.tsv`). `<obj>` is `<DtorClass>_<addr>`, or `static_<addr>` when the destructor has no class.
* **Static initializers.** `tools\Plan-StaticInitNames.ps1` writes `notes\classes\static_init_names.plan.tsv`. Applied in two passes (186, then 179); a re-run plans 0.
  * `Action::registerAction("X", creator)` bodies become `X_StaticInit`, and their creators become `X::creator`.
  * `OMSR::OMSR(&DAT, "X", X::factory)` bodies become `X_StaticInit`, and the `OMSR_<addr>` statics become `X_OMSR`.
  * Other `ctor(); registrar();` bodies become `static_init_<obj>` or `static_ctor_<obj>`.

### Virtual slots from 4th Grade's vtables, and event firers
Functions with a non-automatic name went from 3,241 to 3,424 of 4,883 (**70.1%**). Virtual calls with a real name went from 896 of 940 to 932 of 949 (**98.2%**); the total grew because vf entries became named calls. All 7,478 functions still decompile, with no warnings.
* **`tools\Match-Cf4Vtables.ps1`** reads 4th Grade's vtables straight from `cf4\decomp\bin\4THADV32.EXE`, using the addresses in `cf4\decomp\notes\classes.txt`. It does not open the cf4 Ghidra project, and nothing in cf4 is changed. It compares them with `notes\ref_cf4\cf5_vtables.txt`, written by `scripts\DumpVtables.java` (read-only).
  * 125 classes exist in both games, and almost all have tables of exactly the same length (67, 71, 76, 102 slots). Both compilers lay out virtual functions in declaration order, so the same index is the same virtual function. On `OMTrinket` the 5th Grade engine names and 4th Grade's names agree slot by slot (`trSetX`=SetX, `trGetVisible`=IsVisible).
  * `vtable_same_index.tsv` lists the pairs for equal-length tables. `vtable_matches.tsv` lists the alignment for the others.
* **Name choice.** If 5th Grade already has a real name for that slot in the same family, that name is used, so overrides stay consistent. Examples:
  * `mouseDown`/`mouseUp`/`mouseMove`/`mouseDblClick`/`keyDown` from `OMMultiTrinket`;
  * `pause`/`resume`/`copy` from `Action`;
  * `actionAdded`/`actionRemoved`/`actionFinished`;
  * `unInstall`/`vActivate`/`vShow` from `OMTCursor`;
  * `bkSetRes`/`bkPushStampRect` from `AOBackground`;
  * `deactivatePalette` from `OMWndCanvas`.

  Otherwise 4th Grade's name is used, spelled as 4th Grade spells it (`SetDefaultCursor`, `ReturnHome`, `SnapIntoPlace`, `Play`/`Stop`/`SetVolume`, `PresentBackBuffer`). Each body was read first. `OMResMgrFile*` slots 2/3 only forward to `enumResTypes`/`enumResIDs`, so they got those role names instead of 4th Grade's LookupById/LookupByName.
* **A wrong engine name fixed.** `OMTrinket` slot 44 was `trFlyOn` from the DLL alignment. `OMMultiTrinket`'s slots 43/44 are `trFlyOn`/`trFlyOff`, and 4th Grade's are FlyOn/FlyOff, so slot 44 is now `trFlyOff` and slot 43 is `trFlyOn`. Every link field in that group sits 0xc further than in 4th Grade.
* Plans: `notes\ref_cf4\vtable_names.plan.tsv` (118), `vtable_names2` (10, `OMTrinketWindow`; slots 0–30 match, and 30–31 are left unnamed because their bodies differ), `vtable_names3` (21). After them, `Plan-OverrideNames.ps1` found 26 more overrides (`override_names.round2.plan.tsv`) and then converged.
* `OMTrinket` 64–66 (`trDisplay`, `trNormalize`, `trRestoreCursor`) disagree with 4th Grade's Tick/Clone/Draw. The bodies support the engine names, so those were kept.
* **Event firers** (`notes\classes\event_firers.plan.tsv`, 10): `str_dropped`/`str_pickedUp` have the same bodies as 4th Grade's `answer_FireDropped`/`answer_FirePickedUp`. The others got `fire<Event>` role names; `RHotSpot`'s was later renamed `mouseUp`, the slot it fills.
* **Field accessors**: 124 of the 132 `get_field_`/`set_field_` functions have no reference at all, because incremental linking keeps unused code (`scripts\ListAccessorRefs.java`, `notes\classes\accessor_refs.txt`). The referenced ones point at fields that have no name yet. None were renamed.

### OMList template copies, sound hooks, constructors (backup `ghidra_backup_before_omlist`)
Functions with a non-automatic name went from 3,424 to 3,802 of 4,883 (**77.9%**). Virtual calls are at 936 of 952 (98.3%). All 7,478 functions still decompile, with no warnings.
* **Vtable slots as call-graph anchors.** `Match-Cf4Vtables.ps1` also writes `notes\ref_cf4\vtable_pairs_all.tsv`: every same-index pair of equal-length tables that has one partner on each side (751 pairs). `Match-Cf4Calls.ps1` loads them as anchors.
  * With `-VtableShort`, a slot pair whose two call lists have the same length (at most 3) may pair its callees even when none of them is paired yet.
  * Results are in `notes\ref_cf4\call_names2.plan.tsv` (10) and `call_names3` (1, `answer_GetDropRect`). Each pair was checked against both bodies.
  * Rejected: the `RContainer` slot pairs (`unplaceAnswer`~RemoveAnswer, `isFull`~AcceptsAnswer), whose bodies differ, and `pbutton_Release`/`sound_GetWaveLoader`/`OMSEventProperty`, whose bodies do not match.
* **Body shapes.** `tools\Group-BodyShapes.ps1` (read-only) groups automatic-named functions whose bodies are the same once names are replaced by placeholders, and writes `notes\classes\body_shapes.tsv` (45 groups of 3 or more, 558 functions). Offsets and constants are kept, so a group is the same code.
* **OMList<T>** (`notes\classes\omlist_templates.plan.tsv`, 318). MSVC emits one copy of each list operation per element type. The layout is the one 4th Grade documents in `cf4\decomp\notes\template_groups.tsv`:
  * list {+4 head, +8 tail, +0xc iteration stack, +0x18 depth, +0x1c count}, node {data, prev, next}, iterator {node, list}.
  * The copies are named `OMList_<op>_<address>`, as in 4th Grade: Append 79, IterInsertAfter 67, AddFirst 36, Prepend 28, IterRemove 23, IterInsert 18, ForEach 12, Clear 11, IterFind 8, IterInit 8. IterNext 18 and IterPrev 10 are role names (4th Grade inlines them).
  * Left out: two-word copy bodies (`*this = *p; this[1] = p[1]`), because any 8-byte struct has them, and 4th Grade's `IterAssign`, whose body is really a post-increment.
* **Globals.** `tools\Match-Cf4Globals.ps1` pairs DAT globals by position in the bodies of paired functions (62 pairs, every vote agreeing; `notes\ref_cf4\global_pairs.tsv`). It then proposes 4th Grade names for one-line getters and setters. A re-run proposes 0.
* **Sound hooks** (`notes\ref_cf4\sound_hooks.plan.tsv`, 21):
  * cf5's `app_InstallSoundHooks` installs `sfx_Play`/`sfx_Kill` into the play and stop hooks of RAnswer, RBackPack, RContainer and RLapTrap, as 4th Grade's does. Each hook's class comes from the methods that call it.
  * The setters, getters and `sfx_*` get 4th Grade's names. RBackPack's, the getters and `sfx_PlayOnce` (RPButton's click hook) are role names.
  * The hook at 0043f780 is left unnamed, because its class is not known.
  * `sfx_names.plan.tsv` (3): `sound_SetLoopCount`, `sfx_OnFinished`, `sfx_FreeRecord`, taken from the same positions in the two `sfx_Play` bodies.
* **Constructors** (`notes\classes\ctor_names.plan.tsv`, 25): the 25 remaining `ctor_or_dtor` functions are constructors. Each takes arguments, or zeroes its fields, and sets its own vtable without calling a base. They are now `OMLinkToObj` (22: the (object, method) and (object, method, arg) overloads), `TrinketRecord` (2) and `DataSet`.

### Script callbacks, event broadcasters, the save file
Functions with a non-automatic name went from 3,802 to 3,851 of 4,883 (**78.9%**). All 7,478 functions still decompile, with no warnings.
* **Inline-built script links.** `tools\Plan-InlineLinkNames.ps1` reads `registerScriptMembers`/`sobAssignProperties`. It handles links built in place (`local.field_0x10 = fn`, or `OMLinkToObj<T>(&local, this, fn)`) and maps each `sobAddDataProperty(this, name, setter, getter)` or `sobAddMethodProperty(this, name, fn)`. Names that are `&DAT_`/`PTR_DAT_` are read from the EXE. Plan: `notes\classes\inline_link_names.plan.tsv` (21).
  * Results include `RText::set_wrap`/`get_text`, `RSmackerMovie::get_rate`, `RSndWave::play_idle`, `RVMASimulator::play_halt`.
  * OMTrinket's getters are `sobGetX`/`sobGetY`/`sobGetZ`/`sobGetVisible`/`sobGetMovable`/`sobGetTouchy`, following the engine's own `sobGetTag`.
* **Helpers** (`notes\classes\helpers1.plan.tsv`, 7; role names):
  * `areaIdFromName`: the table at 004d05b0 maps IWS1, HUB, ICLUE1, SIGNIN, END… to area numbers; it was read from the EXE.
  * `buf_ReadValue` (copies with optional byte swap), `sobRef_Get`/`sobRef10_Get` ({handle, cached object} → `YHeap::getSob`).
  * The `OMRect` copy constructor.
  * Two `scalar_deleting_destructor_adjustor` thunks (OMTCursor, OMAnimCursor).
* **Event broadcasters** (`notes\classes\event_firers2.plan.tsv`, 10, role names): `fireEffectFinished`, `fireExittingGame`, `fireBackgroundClicked`, `firePaused`, `fireResumed`, `fireSpacebarOrReturnPressed`. Each passes its event to every object in the listener list at 004d5c4c. Also `fireDLLCached`/`fireResourceCached` (list 004d5b84), `fireKeyPressed` and `playBackpackAddItem`.
* **Save file and INI** (`notes\ref_cf4\save_names.plan.tsv`, 11). These carry 4th Grade's `save_*`/`cfg_*` names, and the pairs were checked by call order:
  * `cfg_GetUserIniPath`, `cfg_ReadIni` ("Fifth Grade Adventures - CD") and `save_GetDataFilePath`;
  * `save_ReadPlayerRecord`/`save_WritePlayerRecord` (the same binary sections, in the same order);
  * `save_ReadLine`/`save_WriteLine`, `save_WriteAll` and `save_SetPlayerProperty`.
  * Role names: `save_LoadAll` (4th Grade's LoadGlobalSettings and LoadPlayers in one function) and `property_NameEquals`.
  * 004545d0 (reads the player records again for one `Player`) was left unnamed here; the next round names it `save_ReloadPlayerRecord`.

### Player properties, the puzzle engine, handler pairing with 4th Grade
Functions with a non-automatic name went from 3,851 to 3,975 of 4,883 (**81.4%**). All 7,478 functions still decompile, with no warnings. Every name was checked by reading the cf5 body next to the cf4 one.
* **Player script properties** (`tools\Plan-PropertyNames.ps1` → `notes\classes\property_names.plan.tsv`, 22). `Player` registers its properties with `Property::Property(p, name, setterLink, getterLink, 1)` and builds both links inline. cf4 passes 0 as the setter of its read-only properties, which shows the argument order. Results: `Player::get_/set_playerName`, `currentLocation`, `currentDataset`, `currentLevel`, `levelColor`, `visitedCount`, `isAutoLevelingEnabled`, the three `ws*` counters, plus the registering function `registerProperties` (role name).
* **Player records, global settings, warning dialog** (`notes\ref_cf4\player_names.plan.tsv`, 17). cf4 names with the same bodies:
  * `worldport_InitPlayerRecord`, `worldport_SelectOrCreatePlayer` (cf5 folds in cf4's `play_activatePlayer` switch), `worldport_DeletePlayer`, `worldport_AddProperty`, `worldport_AddPropertyClone_cb`, `player_NameEquals`;
  * `worldport_SaveAndClose`, `worldport_SetSaveFileName`, `worldport_InvokeGlobalProperty`, `worldport_ResetProperty`;
  * `ui_WarningDialog`, `ui_WarningDialogProc`.
  * Role names: `ui_WarningDialogRes`, `save_ReloadPlayerRecord`, `player_SetName`/`player_GetName`, `Player::clearProperties`.
* **RPuzzle** (`notes\ref_cf4\puzzle_names.plan.tsv` + `puzzle_names2`, 34). The script handlers have the same names in both games, and each cf5 handler calls one unnamed function where cf4's calls a named one:
  * `PutAnswerInContainer`, `AreAllAnswersUsed`/`AreAllContainersFull`/`AreAllContainersSolved`, `puzzle_RemoveAndDeleteAnswer`, `puzzle_UnlistContainer`, `container_RemoveIfHolding`;
  * `puzzle_GetDatasetEntry`, the five `dsEntry_Add*`, `puzzle_SetFontById`/`SetFontTT`, `puzzle_OffsetPlacedAnswers`/`OffsetContainers`.
  * Their list predicates and callbacks: `answer_IsInContainer(_fwd)`, `container_IsNotFull`/`IsNotSolved`, `answer_OffsetIfPlaced_cb`, `trinket_OffsetBy_cb2`.
  * The answer links: `puzzle_OnAnswerDropped`, `puzzle_FindBestContainer`, `puzzle_DetachAnswer`, `answer_SetDropLink`, `answer_SetLink114` (kept cf4's name; in cf5 the link is at +0x15c).
  * cf5's container vtable slots sit 4 bytes lower than cf4's (IsFull 0x120, IsSolved 0x124, AcceptsAnswer 0x11c).
  * Role names: `puzzle_LinkAnswer` and `container_CopyPuzzleOptions` (cf5 inlines the list insert of cf4's `puzzle_AddAnswer`/`AddContainer`, so these are the remaining halves), `answer_RefIs`/`container_RefIs`, and `sobRef_GetAnswer`/`sobRef_GetContainer`.
* **`tools\Match-Cf4Handlers.ps1`** (new, read-only) automates that pairing. For every function with the same name and class in both games (script handlers by default, any name with `-AnyName`):
  * it lines up the cf5 callees that still have automatic names with the cf4 callees whose real names cf5 does not use yet;
  * it pairs them in order only when the two lists are the same length;
  * output: `notes\ref_cf4\handler_pairs.tsv`.
  * Applied after reading: `handler_names.plan.tsv` (20, e.g. `dgtAnswer_PlayGraphics`/`PauseGraphics`/`SetText1Offset`, `stack_SumValues`, `char_Speak`, `char_RemoveFidgetGroup`, `dialog_AddButton`/`AddAnim`, `scene_EnableMusic`/`StartMusic`/`FadeOutMusic`, `anim_ReplaceColorAll`, `text_SetString`).
  * Also `handler_names2`/`handler_names3` (11): `anim_RefreshHover`, `memcanvas_CreateSurface`, `snd_ProbeDevice`/`OpenDevice`/`ScheduleStart`/`PumpTask`/`OnBufferDone`, `wave_ReleaseIfIdle`, `wave_Close`, `rsc_BuildTypeTables(_fwd)`.
  * **Rejected after reading** (cf5 inlines code, which shifts the lists): `preload_ResumePump`, `cursor_HideSystem`, `OMTask_2`, `rect_Equals`, `rect_Intersect`, `objNotify_Remove_fwd`, `save_LoadPlayers`, `action_FireFinished`, `snd_UnmixSound`, `menu_InitFromHMENU`, `anim_ConstructOMAnimation`, and `resModule_Construct` (that one is `rsc_BuildTypeTables`).
* **A mistake, repaired.** A variable clash in my plan-building command (PowerShell names ignore case, so `$p` and `$P` were one variable) wrote `handler_names2.plan.tsv` with an empty name on 7 rows. Ghidra reset those functions to `FUN_` names and added a blank "Name fixed" line.
  * `scripts\StripCommentLines.java` removed the 7 bad lines.
  * `handler_names3.plan.tsv` gave the functions their proper names, with the old automatic names in the evidence.
  * `ApplyMethodFixes.java` now skips a row with an empty name.
* **RLapTrap** (`notes\ref_cf4\laptrap_names.plan.tsv`, 16): `laptrap_StopSound`, `laptrap_PlaySoundThen`, `laptrap_PlaySound`, `laptrap_CreateAnimPart`, `laptrap_SetPartCursor` (cf4 bodies), `laptrap_SetGlobalLink_4d58c0` (in cf4's naming style), and nine role names `laptrap_State<n>` for the screens that set state +0x144 to n. Also `snd_ResetDevice`.
* **RBackPack** (`notes\ref_cf4\backpack_names.plan.tsv`, 4): `backpack_SetItemsTouchy` and `backpack_AddItem` (cf4 names), plus the role names `backpack_Close` and `backpack_HideOpenAnim`.
### Handler helpers, cursor and loader hooks, rsc_Init (82.9%)

Six plans added 79 names, and every apply gave a clean export (7,478 of 7,478 decompiled, no warnings):

- `notes\classes\handler_helper_names.plan.tsv`, from `tools\Plan-HandlerHelperNames.ps1`: when an automatic-named function's only caller is a short script handler (`set_X`, `get_X`, `play_X`), it gets `<class prefix>_SetX`/`_GetX`/`_X` as a role name. The bodies were read: the margin setters on the graphic-text answers, the frame getters, `vContainer_SetDeltaZ`, `vContainer_SetPartFrame` (the same body as 4th Grade's `container_SetPartFrame`), `vContainer_RestackAnswers` and `dialog_SetButtonCursor`. A second run with a 20-statement limit gave `answer_Disable_cb2`/`answer_Enable_cb2` (4th Grade names; anchor/unanchorAnswers) and `puzzle_ResetAnswer_cb`. The proposal for `RVMASimulator` 00446f70 was left out because the body is too large to rest on its caller alone.
- `notes\classes\hook_setter_names.plan.tsv` and `hook_setter_names2.plan.tsv`: `Command::InstallCursors` makes the same calls in the same order as 4th Grade's cursor block in `app_CreateMainWindows`, with cursor ids 0xfdd–0xfe1 where 4th Grade has 0x19–0x1d. That gives `cursor_LoadAnimated` and the setters `answer_SetDefaultAOCursor`/`CursorBC`, `char_SetPartCursor2`, `backpack_SetCursorLoaderHook` and `trinket_SetHoverHook`. The rest are role names: the anim, char and dialog cursor hooks, each with its getter.
- The resource loaders take their names from the type string each passes to `getResourceStream`, read from the EXE: `rsc_LoadASEQ`, `CHOR`, `NFNT`, `RRGB`, `WAVE` and `rsc_LoadByType`. 4th Grade uses the same names. Each `leaf_set_globals_N` that the startup code gives a loader is named after the code that reads its global. Getters that only return that global were named with it.
- `notes\ref_cf4\rsc_init_names.plan.tsv`: 0044be20 is 4th Grade's `rsc_Init`. It makes the same sequence of calls, which gives `searchPath_SetSearchAll`, `searchPath_Add` and `rsc_LoadResourceMap`.

Left unnamed for now: the CHOR loader's hook (`leaf_set_globals_26`; its global has a getter but no named reader), the two cue-wave hooks (`uses_FUN_00442c10_2`/`_3`, which look an id up in two lists), and the font hooks 004d9214–004d9220.
### Speech links, puzzle font hooks, static initializers (84.1%)

Two plans added 61 names and corrected one. Both applies gave a clean export.

- `notes\ref_cf4\link_hook_names.plan.tsv` (38 rows):
  - rsc_Init installs two speech-start links where 4th Grade calls `char_SetSpeechStartLink`/`2`, so those two setters get the 4th Grade names, and their getters get role names.
  - The two functions linked into them are 4th Grade's `rsc_RemoveCueId` and `rsc_AddCueId`. **Correction:** 0044c640 had been named `YExtend` by a fuzzy DLL match (168/206 instructions). That was wrong: it adds an id to the cue list. (The real `YExtend` is `Script::registerCommand`.)
  - `rsc_LoadCueWave` (stored right after the ASEQ loader, as in 4th Grade) and `rsc_LoadCueWave2` (the same body, stored in a second global).
  - `puzzle_SetFontByName` (4th Grade name; it sits next to `puzzle_SetFontById`/`TT` and has the same shape), plus the four puzzle font hooks (by name, by id, TrueType, release) with their getters.
  - LapTrap link and cursor getters, `char_SetFlag_4cfae8`/`Get` (the form of 4th Grade's `char_SetFlag_4b2fa0`), the IWS2Map default cursor, `scene_IsMusicEnabled` and two loader getters.
  - Ten cursor initializers. Their stubs are in the C runtime initializer table at file offset 0xce108–0xce35c. Each copies the default cursor into a class's cursor global.
- `notes\classes\static_init_names.plan.tsv` (23 rows), from the rest of that table:
  - Eight `static_init_term_*` functions add a shutdown function (FreeLibrary, sndPlaySound, wave_Close, OMIStreamDLL16::term, flushInfoCache and others) to the list DAT_004d87a8.
  - One static with constructor/atexit pairs (`static_init_static_004d9020` and its parts).
  - Three palette-table fills (the same fill `aoBackground_LoadPalette` does).
  - Plain global initializers named `static_init_<address>`.

Left unnamed: `Class_004ca56c` (a multi-trinket that plays a sound; it may be the RTrigger counterpart, but there is no string to confirm it) and the getters and setters of its two cursor globals.
### Script members with unlabeled names (84.5%)

Some `registerScriptMembers` functions pass the member name as an unlabeled `DAT_` address. Ghidra labels only longer strings, so the earlier planners missed these. I read each name from the EXE and paired it with the handler assigned just before the `sobAdd*Property` call. That handler is the getter or setter: in data properties, argument 3 is the setter and argument 4 the getter.

- `notes\classes\member_handler_names.plan.tsv` and `member_handler_names2.plan.tsv` (12 handlers):
  - `OMMultiTrinket::set_x`/`set_y`, `RDatasetBank::get_data`, `RBackPack::play_open`, `RScenePort::play_iris`/`play_wipe`, `Action::play_halt`, `RAnimation::play_play`, and `play_stop` on `RSmackerMovie` and `RSndWave`.
  - `RKbdInp::get_key`: its property name is `key`, and it has the same key-code switch as 4th Grade's.
  - `save_LoadGlobalSettings`: 4th Grade name, from a looser string-set match (similarity 0.86, no close second).
- `notes\ref_cf4\handler_names4.plan.tsv`: `effects_StartWipe`/`effects_StartIris` (role names), plus `rsc_IdEquals` and `searchPath_InitEntry` (4th Grade names).
- `notes\classes\bigole_names.plan.tsv`: `BigOleButtonGroup::bigOle_OnLevelButton` and `bigOle_OnLevelDialogDone` (role names).
- Rejected after reading the bodies: the handler matcher's `laptrap_SetGlobalLink_4bf184` for 00430590, `z_Clamp` for 00484a90, and `rsc_LoadResourceIfPresent` for 0044c400 (which is `rsc_IdEquals`).
- Field accessors were not renamed. As found before, almost all are never called, and the fields the others touch have no names.
### Sound engine and app window, subsystem by subsystem (85.1%)

Seven plans added 30 names. Every apply gave a clean export.

- **Call matcher** (`notes\ref_cf4\call_names5.plan.tsv`): `ui_FatalStartupMessage` (identical body), `snd_PrefetchNext` and `snd_FillNextBuffer`, plus the role name `cursor_IdEquals_cb`.
- **Mixer** (`mixer_names.plan.tsv`, `mixer_names2.plan.tsv`): 4th Grade's `snd_FillNextBuffer` calls a set of helpers, and 5th Grade's calls a matching set. Each body was checked against the 4th Grade description: `snd_NextChunk`, `snd_Rewind`, `snd_ClampToU8`, `snd_CopySamples`, `snd_MixAdd` and `snd_MixAddScaled`. `snd_UnmixSound` is a role name: it does the same job, but rebuilds each slot from the remaining sound instead of subtracting.
- **Subsystem sweep:** for each 4th Grade prefix (`snd_`, `app_`, `scene_` and others), I listed the 4th Grade names that 5th Grade does not have yet next to the unnamed 5th Grade functions near that subsystem's named ones, then compared bodies.
  - `sound_names.plan.tsv`: `snd_PauseAll`, `wave_Pause`/`wave_Resume`, `snd_PauseAllSounds` (slot 0x24 on the playing and queued lists), `snd_StopAll` (slot 0x0c), `snd_ResumeAllSounds` (slot 0x28 on the paused list), `snd_Shutdown`, `snd_InitMixer`, `snd_MixAddClamp8` and its scaled form.
  - `app_names.plan.tsv` and `app_names2.plan.tsv`: `app_CreateMainWindows` (OMApp 640×480, EffectsWindow, then the same links as 4th Grade), `app_ShowPauseDialog`, `app_OnPauseDialogClosed`, `app_PauseSoundOnDeactivate` (identical body), `kbd_SetMainWindow` and `scene_SetMainWindow`. The role names `app_ResumeSoundOnActivate` and `app_OnKeyDown` come from the link each is installed with.
- Not taken: `snd_ResumeAllSounds_fwd` for 0046fca0 (that is `snd_ResumeAllSounds` itself), the `OMList_FindIf` pairings (the bodies are only the comparison test), and an `OMList` insert inside `snd_FillNextBuffer` (00472870), which has no unique partner.
### Font module, answer fonts, global timers (85.9%)

Five plans added 39 names and replaced one role name. Every apply gave a clean export.

- **Font module** (`notes\ref_cf4\font_names.plan.tsv`, `font_names2.plan.tsv`, 31 rows). It matches 4th Grade's font file function for function:
  - Entry freers: `font_FreeCacheEntry`, `font_FreeAliasEntry`, `font_Release` and `font_FreeAll`.
  - Tests: `font_EntryIsFont`/`NFNT`/`TrueType` and `font_SpecIsSystem`/`NFNT`/`TrueType`.
  - Getters, matched by which tests each one uses: `font_GetSystem`, `font_GetNFNT` (it replaces my earlier role name `font_GetById`), `font_GetTrueType` and `font_GetFromSpec`.
  - The nine `font_Alias<From>To<To>` functions. Each one's source and target types can be read from the alias record it writes.
  - `RText::text_SetFontNFNT`/`text_SetFontTrueType`, plus the two `_fwd` hooks rsc_Init installs for them.
- **Answer fonts** (`notes\classes\answer_font_names.plan.tsv`): `dgtAnswer_SetFontNFNT`/`TrueType` and `gtAnswer_SetFontNFNT`/`TrueType` (role names). The answers' `set_font` setters call them.
- **Global timers** (`notes\classes\global_timer_names.plan.tsv`, role names):
  - `globalTimer_Disable_cb`/`Enable_cb` and `globalTimer_DisableAll`/`EnableAll`. The pause dialog disables mask 4 and its close handler enables it again.
  - `globalTimer_NameEquals`, `globalTimer_Tick_cb`/`TickAll`, `scene_OnWindowEvent`, and `scene_PassEvent_cb` (the `sobPass` that every scene broadcast uses).
### Answer and container callbacks, action links, character speech (86.2%)

Four plans added 15 names. Every apply gave a clean export.

- `notes\ref_cf4\answer_cb_names.plan.tsv`:
  - 4th Grade names: `answer_ClearLinks` (the same body), `answer_Disable_cb`/`answer_Enable_cb` (the callbacks of `RContainer::disableAnswers`/`enableAnswers`), `trinket_OffsetBy_cb` (`trOffset`) and `container_RemoveAnswer_cb`.
  - Role name: `container_AnswerRefIs`.
- `notes\classes\action_cb_names.plan.tsv`: `iws2MapAction_`, `movieAction_`, `soundAction_` and `sndWaveAction_HaltAndFinish` (role names). Each one is the link its action's `start` installs: halt (slot 0x10, the slot `Action::play_halt` calls), then `Action::finished`. The same body at 00459b50 has no visible reference, so it was left unnamed.
- `notes\ref_cf4\char_names.plan.tsv` and `char_names2.plan.tsv`:
  - 4th Grade names: `char_AddGlobalSpeechEntry` (the same record layout; called by `readSpeechMap`), `char_ShortEquals` and `char_RunDueFidget` (the fidget task).
  - Role names: `char_PlaySpeechSound` and `char_OnSpeechFinished`.
- Left unnamed: 0042a1d0, a constructor whose class is not certain, and the backpack helpers (still unclear).
### Answer text, save properties, startup and shutdown (86.6%)

Three plans added 21 names. Every apply gave a clean export.

- `notes\ref_cf4\answer_text_names.plan.tsv`:
  - 4th Grade names: `dgtAnswer_GetText1`/`GetText2` and `gtAnswer_SetText` (the same part numbers and calls).
  - Role names: `dgtAnswer_GetFont` and `dgtAnswer_GetLayer1Dz`/`Layer2Dz`.
- `notes\ref_cf4\save_backpack_names.plan.tsv`:
  - 4th Grade names: `save_WriteGlobalSetting` (the same body) and `RBackPack::backpack_OnObjectDropped`.
  - Role names: `save_AddGlobalProperty_cb`, `save_RemoveGlobalProperty_cb` and `sfx_EntryEquals`. 4th Grade calls the remove callback `save_WriteProperty_cb`, but that name does not fit its body, so it was not reused.
- `notes\ref_cf4\startup_names.plan.tsv`:
  - 4th Grade names: `startup_Main` (0044b930; the same call sequence as 4th Grade's), `sfx_KillAll`, `rsc_Shutdown` and `app_ShutdownGlobals`. The last three free the same things as 4th Grade's.
  - Role names: `scene_Shutdown`, `globalTimer_Free_cb`, `globalTimer_InstallTask`, `app_RunAndPlayExitMovie`, `app_InstallPaletteFilter` and `sfx_DeleteThread`.
- Left unnamed:
  - 0041eb30, a loop that calls a function N times (possibly the C runtime's vector constructor iterator; not checked in the assembly).
  - The RText anchor setter 004972c0.
  - The three `helper_str_CharacterSpeechAction_*` getters, which have no visible callers.
### LapTrap, RGraph, iterator copies (87.0%)

Three plans added 21 names. Every apply gave a clean export.

- `notes\ref_cf4\laptrap_multi_names.plan.tsv`:
  - 4th Grade names: `RLapTrap::laptrap_PickIdle` (the same body), `laptrap_AddButtonAt` and `multi_GetPartDzByTrinket`.
  - Role names: `laptrap_PlayMovie`/`laptrap_OnMovieDone` and `app_RestoreDefaultCursor`/`app_SetCursorUnderMouse`.
- `notes\classes\rgraph_names.plan.tsv` (role names; RGraph has no 4th Grade counterpart):
  - `graph_GetPoint`/`GetPoints`, `graph_SetPoint`/`SetPoints`, each with a series-1 wrapper.
  - `graph_SetNoDisplayedPoints` and `graph_FreeSeries_cb`.
  - Each one is named from the script member that calls it (`get_point`, `set_point`, `play_setPoints`, `set_noDisplayedPoints`) or from `~RGraph`.
- `notes\classes\iter_names.plan.tsv`:
  - `OMList_IterAssign_0042f9a0`/`0042fa20`/`004373e0`. Every call site of these three is the postfix `it++` pattern.
  - `OMList_IterNext_00430590`, which has the same body as the other `OMList_IterNext` copies but was typed as `OMApp`; it was moved to the global namespace.
  - The other two-word copy helpers are also used where no iterator is involved, so they keep their automatic names.
- A new scratch matcher compared the body shapes of automatic-named functions with groups of named functions that share one base name. It found nothing new: the earlier shape pass had already named every exact copy.
### Cel blitter and animation start (87.3%)

Three plans added 13 names. Every apply gave a clean export.

- `notes\ref_cf4\blit_names.plan.tsv`: 5th Grade's cel blitter has the same set of functions as 4th Grade's:
  - `canvas_RowPointer`: for 8-bit canvases it installs the run callbacks, otherwise it calls `pixel_SelectWriter`.
  - `pixel_SelectWriter`: picks `pixel_Write16`/`24`/`32` from the bytes per pixel.
  - `rle_FillRun`/`rle_CopyRun`, which write through `pixel_FillRun`.
  - Role names: `rle_CopyRun8` and `rle_FillRun8` are the 8-bit callbacks. 4th Grade installs memcpy/memset there; 5th Grade's versions can also remap colours through shade tables.
- `notes\ref_cf4\anim_names.plan.tsv` and `anim_names2.plan.tsv`:
  - `anim_InitFromASEQ` and `anim_StartSequence` follow 4th Grade's steps one for one. 5th Grade's `anim_StartSequence` takes an extra (x, y) position, where 0x2b67 means the default.
  - `palette_GetCurrent`, called at the same place in `anim_StartSequence`.
### DLL resource cache, background files, RPreData files (87.6%)

Two plans added 13 role names. Every apply gave a clean export.

- `notes\classes\dll16_names.plan.tsv`:
  - `dll16_FindCachedInfo`, used by `OMIStreamDLL16::isInfoCached`, `openDLL` and `uncacheInfo`.
  - `dll16_FindResType`: walks the NE resource table, matching a type by name or by id | 0x8000.
  - `bkgdFile_Find`, `bkgdFile_Create` and `bkgdFile_Create2`, for `OMBkgdLoadedFile`.
- `notes\classes\predata_names.plan.tsv`:
  - `cfg_GetUserPath`: the user path every RPreData file helper builds on.
  - `preData_Open`: mode 0 loads, mode 1 opens for writing.
  - `preData_Load` (reads with "rt"), `preData_OpenForWrite` ("wt") and `preData_WriteEntry` (writes "%d %d" lines).
  - `preData_FileExists`, `preData_Delete` and `preData_GetAreaLevel` (the value the script getter `get_areaLevel` returns).
  - The fopen mode strings were read from the EXE.
- Several 4th Grade animation helpers have no counterpart among the automatic names, because 5th Grade already names or inlines them: `anim_IsPausedAndIdle`, `anim_SoundIdEquals`, `anim_SeekTableEnd` and `aseq_SkipHeader`.
### Background loader thread and file I/O, `_fstat` (87.9%)

Two plans added 16 names. Every apply gave a clean export.

- `notes\classes\loader_names.plan.tsv` (role names):
  - `loader_StartThread`: creates the events and starts `loader_ReadThreadProc`, or `loader_CopyThreadProc` in copy mode.
  - `loader_Wait`, `loader_PollReadState` and `loader_PollCopyState`.
  - The file wrappers `loader_OpenFile` (open flags 0x8301 = binary, create, truncate, write-only), `loader_CloseFile`, `loader_ReadFile`, `loader_WriteFile` and `loader_FileSize`.
  - Four `_fwd` forwarders to `OMIStreamDLL16`/`OMIStreamRes` `enumResIDs`/`enumResTypes`.
- `notes\classes\crt_names.plan.tsv`: `_fstat`, the MSVC C runtime routine. Its body is recognisable: it validates the handle, sets errno 9 (EBADF) on a bad one, takes `__lock_fhandle`, calls `GetFileType` and fills the remaining fields with `GetFileInformationByHandle`.
- Left unnamed: the remaining automatic names in the C runtime area are mostly fragments that hold `__except` filters and handlers (their bodies read the parent's frame), so they cannot be given a whole routine's name.
### Toggle group, window and menu helpers by API set (88.6%)

Four plans added 32 names. Every apply gave a clean export.

- `notes\classes\toggle_group_names.plan.tsv` (12 role names, prefix `toggleGroup_`):
  - Methods of Class_004ca56c, a two-state toggle group used on the LapTrap settings screen: button add/down/drag/up, click sound and the script factory.
  - Its two cursor globals and its click-sound hook, each with a getter and setter.
  - The class itself keeps its address name, because nothing names it.
- `notes\ref_cf4\window_names.plan.tsv` (4th Grade names; the bodies match):
  - `window_FindOwnedChild`, `win_RestackAll`, `app_SetupSystemMenu` and `app_FindRunningInstance`.
  - `snd_PlaySystemSound`, `snd_PlaySystemSoundResource` (and `_fwd`) and `snd_StopSystemSound`.
- `notes\ref_cf4\api_set_names.plan.tsv`: from a new scratch matcher (`Match-ApiSets.ps1`, scratchpad). It pairs an automatic-named function with a 4th Grade named function that calls exactly the same set of imported APIs, unique on both sides; each pair was then compared by hand.
  - Pairs: `win_ClipToScreen` (plus the `rect_ClipBlit` it calls), `win_DispatchMouse`, `win_ControlSubclassProc`, `popupMenu_Track`, `control_IsEnabled`, `menuBar_Construct` and `res_Lock`.
- `notes\ref_cf4\menu_dir_names.plan.tsv`:
  - 4th Grade names: `popupMenu_Construct`, `popupMenu_InsertItem` and `dir_ListFiles`. `dir_ListFiles` sits in the same module next to `searchPath_InitEntry`, as in 4th Grade.
  - Role name: `popupMenu_ConstructFromHMENU`.
### Puzzle, effects, iterator and link-setter families (90.1%)

Nine plans added 75 names. Every apply gave a clean export.

- `notes\ref_cf4\answer_text_names2.plan.tsv`:
  - 4th Grade names: `dgtAnswer_SetText1`/`SetText2` and `gtAnswer_GetText`.
  - Role names: the font get/set calls on the text parts, and the three point getters `dgtAnswer_GetText1Offset`, `GetText2Offset` and `gtAnswer_GetTextOffset`. Each copies `text*OffsetX/Y` into a function-static point.
  - The point getters' `_atexit` destructors.
- `notes\classes\static_destroy_names.plan.tsv` and `static_destroy_names2.plan.tsv`:
  - The empty `_atexit` destructors of the static rect in `answer_GetDropRect`, the static rect in `OMAnimation::trUpdate` and the static colour record in `OMTBackground::bkRestore`.
  - `anim_OnSyncSoundStart` (role name), the beginning link `trUpdate` installs on a synced cue sound.
- `notes\ref_cf4\effects_names.plan.tsv`:
  - The tick each transition starter passes to `EffectsWindow::startTransition`: `effects_DissolveTick` (role name), and `effects_IrisTick` and `effects_WipeTick` (4th Grade).
  - Role names: `effects_EndTransition` and `effects_GoToBlack` (the call `play_goToBlack` makes), plus `effects_OnShakeDone`.
  - `effects_Finish` (4th Grade, likely).
- `notes\ref_cf4\puzzle_list_names.plan.tsv`:
  - 4th Grade `RPuzzle` names: `~RPuzzle`, `puzzle_AddAnswer`, `puzzle_AddContainer`, `puzzle_RandomDatasetEntry`, `puzzle_RandomIndexExcept` and `puzzle_ShuffleArray`.
  - 17 template copies of 4th Grade's `OMList_InsertSorted`. Each walks the nodes with the comparator in `this[0]` and appends at the end; one of them is the copy `startTransition` uses on the app task list.
  - `OMList_ScalarDelete_00419610` (role name).
- `notes\classes\iter_names2.plan.tsv`:
  - Six more `OMList_IterAssign_*` (the same body as the three already named, with a self check).
  - Ten `OMList_IterCopy_*` (role name, no self check).
  - At every call site the iterator is copied just before the node pointer is stepped (`node[2]` forward, `node[1]` back).
- `notes\classes\setlink_names.plan.tsv`:
  - Engine export names whose bodies are identical, placed by the event method next to each one that fires the same field: `OMWindow::activatedSetLink`, `OMSound::pausedSetLink`/`resumedSetLink` and `OMMenu::initMenuSetLink`.
  - 4th Grade `property_SetLinkC`/`property_SetLink10`.
  - Two compiler vcall thunks, `vcall_8` and `vcall_0xc`.
  - Four role-named `multi_ForwardChildLink_*` handlers that `OMMultiTrinket` installs on its child trinkets.
### Accessors, engine export order, resources and the animation cache (93.7%)

Sixteen plans added 175 names. Every apply gave a clean export.

- `notes\classes\accessor_names.plan.tsv` (75 names):
  - 40 field accessors with no callers, out-of-line copies of inline getters and setters. Each sits between two methods of one class, and that class already names the field at its offset, e.g. `RDoubleGraphicTextAnswer::getText1MarginBottom` and `RPuzzle::setRejectIncorrectAnswers`.
  - 35 engine `xGetLink` getters (`OMWindow`, `OMApp`, `OMSound`, `OMTask`, `OMMenu`). Each sits right after the `xSetLink` that stores the same field, and each `Class::xGetLink` is in the ompp32x.tlc export list.
- `notes\classes\answer_accessor_names.plan.tsv` (15 names): `RAnswer` accessors named from the field names of the Ghidra `RAnswer` structure. A new read-only script, `scripts\DumpStructs.java`, dumps a structure's named fields.
- `notes\classes\export_order_names.plan.tsv` (30 names): engine names placed by export order. Where 5th Grade has exactly one automatic name between two engine-matched functions, and the DLL has one unmatched export between the same two, the signatures were compared by hand.
  - Examples: `EffectsWindow::getSceneFlag`/`setIgnoreDoubleClicks`, `RResourcePort::useDLL`/`uncacheAllDLLs`/`getDLLCount`, `ActionContainer::add`, `AnimAction::animDone`, `OMRegion::operator+ - * ^`, `OMWindow::getTitle`, `OMTrinketWindow::twClearDirtyRects`, `RPButton::playClickSound` and `OMAnimation`'s copy constructor.
  - `OMAnimation::loadPalette` is one of two overloads.
- `notes\classes\cachedfile_names.plan.tsv`: the `OMCachedFile` statics (`cache_2`, `cacheInBkgd`, `cacheInBkgd_2`, `find`), placed by export order and exact argument lists, plus `resMgr_Find` (role name).
- 4th Grade names:
  - `notes\ref_cf4\res_names.plan.tsv`: `res_TypeNameToId`/`TypeIdToName`, `resEnum_AddId_cb`/`AddName_cb` and `res_FreeStatics`, in the same order as 4th Grade.
  - `notes\ref_cf4\ne_names.plan.tsv`: the NE (16-bit DLL) reader `ne_*`/`neFile_*`, mostly marked likely. 5th Grade moves the two raw table reads into helpers of their own (role names `ne_ReadResourceTable` and `ne_ReadNameTable`).
  - `notes\ref_cf4\action_blit_names.plan.tsv`: `delay_OnTick`, `randomDelay_OnTick`, `moveX/Y/XY_Step` and three `canvas_Blit_*` copies.
- Role names:
  - `notes\classes\anim_cache_names.plan.tsv`: the animation cache (`animCache_Find`/`Touch`/`InitEntry`), the 125 ms frame clock links (`anim_TickFrameClock`/`ClearFrameDue`) and a static buffer initialiser pair.
  - `notes\classes\sndwave_names.plan.tsv`: RSndWave playback (`sndWave_LoadAndPlay`, `OnFinished`, `SetPaused`), `preData_Close`, and the animation loader hook getters.
  - `notes\classes\misc_list_names.plan.tsv`: `OMList_Remove_0041f4a0`, `rsc_SetDLLDir`, the IWS2Map finish link and `iws2map_AddAnimation`, and the XML and container free callbacks.
### Threads, LapTrap pages, window procedures, prototypes, the script compiler and resources (95.5%)

Seventeen plans added 87 names. Every apply gave a clean export.

- `notes\classes\ythread_names.plan.tsv`: engine names placed by export order (`YThread::call`/`relay`, two `YThread` constructors, `OMTrinketWindow::twSetBlitOffsets`) and `yThread_ServiceAll` (role name).
- `notes\classes\laptrap_state_names.plan.tsv`: the LapTrap page builders join the existing `laptrap_StateN` series by the state each one stores at +0x144 (0, 1, 3, 4, 5, 6, 9), plus 4th Grade `laptrap_SetMusicOption` (likely), which also sets `areBackgroundAnimationsOff` in 5th Grade.
- `notes\classes\backpack_char_names.plan.tsv`: `~RBackPack`, `backpack_BuildParts` and its three part links (role names), `char_GetPartCursor1`, and the get/set pair of a static only they use.
- 4th Grade names:
  - `notes\ref_cf4\app_cfg_names.plan.tsv`: `cfg_GetUserIniPath_fwd`, `backpack_ItemResourceId` (likely: a 7-entry table here), plus `app_OnCloseRequest` and `sfx_SetVolume` (role names).
  - `notes\ref_cf4\wndproc_names.plan.tsv`: `app_WndProc`, `app_TranslateKey`, `win_WndProc` and `task_Reprioritize`, with the same prototypes as in 4th Grade, plus `ddraw_FreeLibrary` (role name).
  - `notes\ref_cf4\proto_names.plan.tsv` and `proto_names2.plan.tsv`: prototypes unique in both games, checked against the bodies: `rgb_ToHSV`, `canvas_BlitRaw`, `ne_FindNameInfo`, `anim_EncodeRLERow`, `palette_DiffersFrom`, `math_RoundNearest`, `mpsc_SplitOperators` (likely). The CRT `_floor` and `_ceil` follow from the order in which `math_RoundNearest` calls them (4th Grade: `rtl_floor`, then `rtl_ceil`).
  - `notes\ref_cf4\rsc_open_names.plan.tsv`: the eight `rsc_OpenFile{DLL16,Res}[FromStream|ById|FromMemory]` openers and `palette_FadeStep`. A callee-set match proposed the wrong variant order, because 5th Grade numbers its constructors differently, so these were placed by prototype and body: the `param_2[4] < 0x10000` check means FromStream, `short *` means ById, and four arguments mean FromMemory.
  - `notes\ref_cf4\mpsc_names.plan.tsv`: the expression compiler `mpsc_SkipBlanks` and `mpsc_ExprTier1Segment`/`Tier2Segment`/`ExprLeaf`, which call each other in the same chain as in 4th Grade. Also two more OMList iterator copies and `yThread_ClearWaitFlag` (role name).
  - `notes\ref_cf4\yscript_names.plan.tsv`: `eventRecord::eventRecord` and `eventRecord::clone` (engine export order and signatures), `mpsc_PopInclude` (likely), `mpsc_Init`, and role names for the schedule list (`schedule_RunNext`, `schedule_Write`, `schedule_Read`) and `mpsc_FreeStatics`.
  - `notes\ref_cf4\rsc_menu_font_names.plan.tsv`: `rsc_FindResource`, `rsc_FindTypeTable`, `menu_MarkMnemonic` and `ttfont_EnumProc`.
- Role names:
  - `notes\classes\movie_text_names.plan.tsv`: `OMWindow::getCanvas` (an engine name; +0x60 is the window's `OMWndCanvas`, whose palette `app_WndProc` selects), plus `movie_GetWindow`, `movie_ApplyPalette`, `canvas_BltRect`, `button_SetClickSoundId`, `text_Draw`, `text_SkipToChar`/`SkipChar`, `sndWave_Draw`, `preData_WriteEntry_fwd`, `int_LessEqual_cb` and `vcall_0xf8`.
  - `notes\classes\list_cache_names.plan.tsv`: two OMList iterator copies, `vcall_0x100`/`vcall_0x40`, `animCache_Release`, `customKeyword_Find` and `palette_EntryToHSV`.
### Window gaps, resource entries, TrinketRecord, OMRect and the C runtime (97.3%)

Fifteen plans added 89 names. Every apply gave a clean export.

- `notes\classes\gap_window_names.plan.tsv`:
  - `OMSysIsColor`, placed by export order with a matching 2-instruction body.
  - 4th Grade `task_ComparePriority`.
  - The `getFrameMetrics` switch tails (likely).
  - `trNormalize_Axis`, `sob_ReadIntArgs2`, `trinket_CompareZ_cb`, a DirectDraw enumeration callback and two `vcall_*` thunks.
- `notes\ref_cf4\rsc_entry_names.plan.tsv`: `str_ToLower`, and `rsc_ArchiveNameEquals`/`UnpinEntry`/`UnloadEntry`/`ReleaseEntry` (likely: same shapes as 4th Grade, on the engine's `OMResMgr`/`OMCachedFile` calls). Also role names for the resource-entry predicate and free functions.
  - `str_ToLower` keeps its 4th Grade name, although the automatic-name count regex treats its `str_` prefix as automatic.
- `notes\ref_cf4\worldport_math_names.plan.tsv`: `worldport_RandomIndexExcept`, `worldport_ShuffleArray` and `hsv_ToRGB`, placed next to `rgb_ToHSV` as in 4th Grade. Also `palette_HSVToEntry`, `random_Below`, `startup_OpenScriptStream_cb`, an iterator and two event-property forwarders.
- `notes\classes\property_lap_names.plan.tsv`:
  - Property getters for the name (+8) and the two links (+0xc, +0x10) that 4th Grade `property_SetLinkC`/`SetLink10` replace.
  - 4th Grade `laptrap_AddButton`.
  - `text_CopyLine` and `vcall_0x30`.
- `notes\classes\action_answer_names.plan.tsv`:
  - `Action_DestructorStub`: an unmarked stub whose decompiled body equals `~Action` line for line.
  - `answer_SetAttribute`.
  - `OMPoint::operator=` (likely).
- `notes\classes\rect_record_names.plan.tsv`:
  - `OMRect::getLeft`/`getRight`/`getTop`/`getBottom`/`height` (likely), called on `box()` results, with the DLL's instruction counts.
  - A second `OMPoint::operator=`.
  - `TrinketRecord::getChildId`, `getDeltaZ`/`setDeltaZ`, `getUpdated`/`setUpdated` and `hasObject`.
- C runtime (MSVC 6 source knowledge plus the evidence in each row):
  - `notes\classes\crt_fp_names.plan.tsv` (17 names):
    - `_sptype`, `_decomp`, `_set_exp`/`_add_exp`, `_errcode`, `_handle_qnan1`/`2`, `_except1`/`2` and `_fpclass`, from their bodies.
    - `ldexp`, `_logb` and `_nextafter`, from the `_FpCode*` opcode each passes (25, 37, 38).
    - `_ctrlfp`, `_scalb` and `_powhlp` (likely); `_d_inttype`.
  - `notes\classes\crt_fragment_names.plan.tsv`: SEH pieces of `___crtLCMapStringA`, `___crtGetStringTypeA`, `___crtGetLocaleInfoA`/`W` and `___crtCompareStringA` that Ghidra split off (`*_part2`/`_part3`), and the a_cmp.c copy of `strncnt`.
  - `notes\classes\crt_misc_names.plan.tsv`, `crt_misc_names2.plan.tsv`, `crt_misc_names3.plan.tsv`:
    - `fmod`/`_CIfmod` (likely): `hsv_ToRGB` calls `_CIfmod` exactly where 4th Grade calls `rtl_fmod`.
    - The startup and `__threadstart` `__except` handlers.
    - `__commit`, `_fix_grouping`, `___dtold`, `_strcspn`, `___STRINGTOLD`.
    - `__get_lc_lconv`, `___init_collate`, `___init_dummy`, `__statfp`/`__clrfp`/`__set_statfp` (likely).
### Body matches, lists, answer points, grid pieces and containers (97.9%)

Seven plans added 31 names. Every apply gave a clean export.

- `notes\classes\body_match_names.plan.tsv`: a new scratch matcher compares every automatic name's normalised body (names, variables and constants blanked) with the named bodies.
  - It found `OMList_IterFind_0041f830` and `OMList_IterInit_0041f800`.
  - It found the `RText` link pair `text_SetLinkD0`/`text_GetLinkD0` (the `answer_SetLink114` convention).
  - It found two `backpack_ForwardAnimLink_*` handlers and `vContainer_EntryNameEquals`.
- `notes\classes\list_point_names.plan.tsv`: `OMList_FindIf` (the 4th Grade template name) and a reverse copy, three more `OMList_IterInsertAfter_*`, `OMList_Clear_0046a020`, `OMList_Contains`/`DeleteAll` (role names), and `OMPoint::set` (likely).
- `notes\classes\answer_point_names.plan.tsv`: `answer_GetHomePoint`/`SetHomePoint`/`SetHotPoint`/`GetHotPointOnScreen`, placed by the `RAnswer` structure's `homeX`/`homeY` (+0x12c) and `hotPointX` (+0x160) fields.
- `notes\classes\grid_piece_names.plan.tsv`: the grid puzzle's piece functions, which parse each answer's `attribute` as `"%d %d %d %d %s"` (width, height, anchor, shape): `grid_StampPiece`, `grid_PieceFits`, `grid_ClearPiece` and `grid_GetCells`.
- `notes\classes\container_names.plan.tsv`: `vContainer_BuildAttributeString`, `grid_AddMatchString`/`vContainer_AddMatchString` and `answer_CompareDropTop_cb`.
- `notes\classes\dataset_names.plan.tsv`: `tokenizer_CountWords`/`GetWord` (the text splitter class next to `RDatasetBank`) and `datasetBank_FreeTables`.

What is left (about 100):
- Accessors of fields that no structure or caller names: `RContainer` +0x12c/+0x130, `RAnswer` +0x158/+0x15c, `EffectsWindow` +0x144 and others.
- Single-`RET` and `return 0/1` stubs with no callers.
- The `RBackPack` open-animation helpers.
- Unidentified x87 pieces, SEH fragments with no clear parent, and the C runtime's `_CI*` dispatch tails.
### Script registry, music fade, palettes, RText, containers and OMAnimCursor (98.6%)

Twelve plans added 38 names. Every apply gave a clean export.

- Matched to 4th Grade, in `notes\classes\list_dialog_names.plan.tsv`:
  - `scene_MusicFadeTick`: the same interpolation and stop logic, installed as a task by `scene_StartMusic`.
  - `mps_FindClassFactory`: registry lookup, then a dynamic-load retry.
  - `worldport_GetPropertyValue`: two property lists, then the empty string.
  - The same plan adds `OMList_Init`/`ClearNested`, `grid_ClearList1b0`, `matchString_Equals_cb` (`~` is the wildcard), `dialog_SetScreenCursor`, `vmaSim_RandomNeighbor` and two trinket helpers.
- Engine names by position and instruction count in the DLL fingerprints:
  - `OMTrinketWindow::twSetPalette`: 82 = 82 instructions, after `~OMTrinketWindow` in both (`notes\classes\palette_engine_names.plan.tsv`).
  - `OMAnimCursor::trSetCorralNormalization`/`trGetCorralNormalization`: 4 and 3 instructions, after `trMakeAllDirty` in both (`notes\classes\animcursor_names.plan.tsv`).
  - `RText::updateBox` (likely; after `trUnstamp` in both) and `RText::setFont`/`setPoint`/`getPoint` (likely) (`notes\classes\rtext_names*.plan.tsv`).
  - A new scratch matcher, `Match-NeighborSeq.ps1`, lists every automatic name whose named predecessor is also in a DLL and shows what follows it there.
- Role names, from the body and the callers:
  - In `palette_engine_names`: `smacker_ConvertPalette`, `anim_BuildWatermarkTables`/`FreeColorTables`, `animCache_InitPaletteEntry`, `canvas_GetSurfaceRGBMasks` (`IDirectDrawSurface::GetPixelFormat`, slot 21), `task_RunIfNotSuspended` and a vector deleting destructor.
  - The `RContainer` lock / reject / enabled accessors and `container_AddAnswer` (`notes\classes\container_field_names.plan.tsv`).
  - `sobHandle_Copy`, `property_IsSaved` and `trinket_GetWindowField10c`.

What is left (68):
- About 35 accessors and stubs whose fields no structure, script member or caller names.
- The `RBackPack` open-animation helpers.
- About 30 C runtime x87 pieces (the `87disp` return stubs, the `_ctrandisp`/`_cintrindisp` exit code, the `fload`/`frnd` fragments). Ghidra's decompilation can't tell these variants apart.
- Three SEH fragments with no clear parent.
### The last names: backpack, FDIV/FPREM workarounds, x87 stubs, hooks and dead code (100%)

Fourteen plans named the last 67 functions. Every apply gave a clean export.

- `notes\classes\backpack_anim_names.plan.tsv`: `backpack_ShowLevelAnims`, `FinishAnim`, `OnOpened`, `StopCurrentAnim`, `SetItemCount` and `RefreshItemCounts`.
- Pairs of existing setters and structure fields:
  - `attrContainer_Get/SetAnswerAnchorPoint`: the `answerAnchorPointX` field.
  - `answer_GetDropLink`/`GetLink114`.
  - `EffectsWindow::isIgnoringDoubleClicks`: 2 instructions here and in TLCLLShelldll.dll.
- `OMTrinketWindow::twBlt` (likely): the DLL's order is `twSetPalette`, `twBlt`, `blit`, and here it is `twSetPalette`, this function, `PresentBackBuffer`.
- `notes\classes\misc_final_names.plan.tsv`, `final_cb_names.plan.tsv`:
  - `laptrap_OnSoundDone_cb`, `RCharacter_CopyConstruct`, `save_RemoveAllGlobalProperties` and the `OMMultiTrinket::region` static's atexit handler.
  - The search-path shutdown functions, the DirectDraw `EnumAttachedSurfaces` callback, `stampRecord_Init` and no-op callbacks.
- C runtime, from disassembly (`scripts\DumpAsm.java`, `ShowRange.java`) because Ghidra's C output hides the x87 stack:
  - `notes\classes\crt_x87_names.plan.tsv`, Pentium FDIV/FPREM workarounds: `__adj_fprem` (its worker loops on `FPREM`) and `__adj_fprem1` (`FPREM1`), with workers `fprem_common`/`fprem1_common` and `fdiv_main_routine` (likely). They test `_adjust_fdiv` and the risky-divisor tables.
  - The same plan, 87disp stubs (likely): `__rtzeronpop`, `__rtonenpop`, `__rtindfnpop`, `__nosnan2`.
  - The same plan: `__CIpow` (likely), with role names for the pow, exp and 2^x pieces.
  - `notes\classes\crt_last_names*.plan.tsv`:
    - `__lockerr_exit` (`FatalAppExitA` then `ExitProcess(255)`, the last function of mlock.c).
    - `__matherr` (the default, called by `__umatherr` and `__87except`).
    - `___crtGetStringTypeW` and its two split-off pieces.
    - `__fpclear` (likely): the empty `_FPmtinit`/`_FPmtterm` target that `__threadstart` and `__endthread` call.
- `notes\classes\last_hooks_names.plan.tsv`:
  - Three empty placeholder hooks named after where `rsc_Init` and `startup_Main` call them, two default vtable slots of the tokenizer class, and `WinMain_GetOne`.
  - Seven functions labelled `unreferenced_*`: nothing references them except their own unreferenced ILT thunk. These are dead out-of-line copies, so the label says only that.

Every function now has a name. The only name the automatic-name pattern still matches is `str_ToLower`, which is the real 4th Grade name.

How much of this is certain:
- 98 functions carry the `unreferenced_` dead-code label with a description of their shape.
- 118 lines in the export say `[likely]`.
- Many game names are role names; the evidence in each plan row says which kind each one is.
## Animation viewer
`..\..\cf3\animation-viewer.html` now has a **5th Grade** tab next to 3rd and 4th Grade (1,114 animations in 118 groups, with sound cues). It reads `extracted\aseq\index.js` here. Start it with `cf3\Start-AnimationViewer.ps1`; links look like `#cf5/HUB/9000/0`. The version before this change is `cf3\animation-viewer.before-cf5.html`.

## Re-running

```powershell
.\tools\Extract-NeResources.ps1 -InputPath ..\RSC -OutDir .\extracted\rsc
.\tools\Disassemble-Mps.ps1 -InputPath ..\scripts,..\HD\LAUNCHER\mps -OutDir .\extracted\mps
.\tools\Test-MpsRoundTrip.ps1 -Scripts ..\scripts
.\tools\Convert-Aseq.ps1; .\tools\Build-AseqViewerIndex.ps1; .\tools\Convert-Nfnt.ps1; .\tools\Convert-Smk.ps1
.\scripts\full-pipeline.ps1 5THAD32.EXE                 # Ghidra import + recovery + export (Ghidra from cf4, run only)
.\tools\Plan-ScriptNames.ps1                            # reads output\...\prenames (export before names); MsvcClasses output adds slot-3 evidence
#   Ghidra: ApplyScriptNames.java notes\script_names.plan.tsv [redo]  then  MsvcClasses.java notes\classes apply
#   then RecoverStructsMsvc.java notes\classes\classes.tsv notes\classes  and  ExportDecomp.java
.\tools\Plan-FieldNames.ps1                             # keeps earlier rows; then ApplyFieldNames.java notes\classes\field_names.plan.tsv
#   then TypeNewObjects.java notes\classes [dry]  and  ExportDecomp.java
.\tools\Plan-ChildNames.ps1                             # then ApplyMethodNames.java notes\classes\child_methods.plan.tsv [dry]
#   and ApplyFieldNames.java notes\classes\child_fields.plan.tsv  and  ExportDecomp.java
#   Ghidra: CallConvSurvey.java notes\callconv_survey.tsv  (read-only)  then  CallConvFix.java notes\callconv_fix.tsv [dry]  and  ExportDecomp.java
.\tools\Build-ScriptApi.ps1                             # api-reference.html data: notes\script_api.json / .js
.\tools\Plan-CommandNames.ps1                           # then ApplyMethodNames.java notes\command_names.plan.tsv [dry]
#   and ApplyGlobalNames.java notes\command_globals.plan.tsv [dry]  and  ExportDecomp.java
.\scripts\full-pipeline.ps1 TLCLauncher.exe -ProjectDir .\ghidra_launcher\TLCLauncher -Project TLCLauncher   # likewise the 2 DLLs, ompp32x.tlc
.\tools\Plan-LauncherNames.ps1 TLCLauncher.exe          # then ApplyMethodNames.java notes\launcher\TLCLauncher.exe.names.plan.tsv in that project
.\tools\Plan-LauncherNames.ps1 TLCLLShelldll.dll        # registrations only (the DLL has its names); then Build-ScriptApi.ps1 again
#   Ghidra (each project, -readOnly): FuncFingerprints.java notes\engine_match\<game|binary>.fp.tsv
.\tools\Match-EngineNames.ps1; .\tools\Match-EngineClasses.ps1; .\tools\Plan-EngineNames.ps1
#   (Match-EngineNames.ps1 -Evaluate [-MinScore 350 -Margin 40] tests the fuzzy rule on known pairs)
#   Ghidra (game): ApplyEngineNames.java notes\engine_match\classes.plan.tsv notes\engine_match\names.plan.tsv [dry]
#   then RenameClassArtifacts.java notes\engine_match\classes.plan.tsv  and  ExportDecomp.java
.\tools\Plan-EngineFieldNames.ps1                       # then ApplyFieldNames.java notes\classes\engine_fields.plan.tsv
#   and SyncVtableSlotNames.java [dry]  and  ExportDecomp.java
# FlattenClassStructs.java [dry]  then ExportDecomp.java      (once; run SurveyClassStructs.java to see the nesting)
.\tools\Plan-VtableSlotNames.ps1                        # then ApplyVtableSlotNames.java notes\engine_match\vslots.plan.tsv [dry]  and  ExportDecomp.java
#   Ghidra: ApplyMethodFixes.java notes\classes\method_names.fix.tsv [dry]   (names the game contradicts; after ApplyEngineNames)
#   Ghidra: RenameLabels.java notes\classes\labels.fix.tsv [dry]  (and labels2.fix.tsv)   DumpInstructions.java <addr> <count> [here]  (read-only)
#   Ghidra: PlanCtorDtorNames.java notes\classes\ctor_dtor.plan.tsv 004a29bd (-readOnly)  then ApplyMethodFixes.java on it
#   Ghidra: ApplyLinkSlotNames.java [dry]  then SyncVtableSlotNames.java  and  ExportDecomp.java
#   Ghidra: CheckVtableExtents.java [quiet] (-readOnly); after any struct change: TrimVtableStructs.java, ExtendVtableStructs.java, PadVtablesForSubclasses.java, SyncVtableSlotNames.java
.\tools\Match-Cf4Strings.ps1; .\tools\Match-Cf4Calls.ps1  # 4th Grade pairs (read-only); review each in the code, then ApplyMethodFixes.java on a plan like notes\ref_cf4\call_names.plan.tsv
#   Ghidra: ListFidMatches.java [threshold] (-readOnly)  (Function ID candidates; vet each, then ApplyMethodFixes.java on notes\classes\crt_names*.plan.tsv)
#   Ghidra: DumpVtables.java (-readOnly) -> notes\ref_cf4\cf5_vtables.txt;  ListAccessorRefs.java (-readOnly)
.\tools\Match-Cf4Vtables.ps1                            # 4th Grade vtables (read from cf4's EXE file); review, then ApplyMethodFixes.java on a plan like notes\ref_cf4\vtable_names.plan.tsv, SyncVtableSlotNames.java, Plan-OverrideNames.ps1
.\tools\Match-Cf4Calls.ps1 -VtableShort                  # after Match-Cf4Vtables: slot pairs as anchors (vtable_pairs_all.tsv); review each
.\tools\Group-BodyShapes.ps1; .\tools\Match-Cf4Globals.ps1 # template copies by body shape; 4th Grade names for global getters/setters (read-only)
.\tools\Plan-InlineLinkNames.ps1                        # script members whose links are built inline; fill expect/class from the export, then ApplyMethodFixes.java
.\tools\Plan-PropertyNames.ps1                          # Property::Property(p, name, setter, getter) with inline links; fill expect, then ApplyMethodFixes.java
.\tools\Match-Cf4Handlers.ps1 [-AnyName]                # same-named functions in both games: unnamed callees vs 4th Grade names (read-only); read each pair
#   Ghidra: StripCommentLines.java <address/prefix tsv>   removes plate-comment lines that start with a prefix
.\tools\Plan-StaticInitNames.ps1                        # then ApplyMethodFixes.java notes\classes\static_init_names.plan.tsv; repeat until 0
.\tools\Plan-SlotFunctionNames.ps1                      # then ApplyMethodFixes.java notes\classes\slot_function_names.plan.tsv  (after Plan-VtableSlotNames)
.\tools\Plan-OverrideNames.ps1                          # then ApplyMethodFixes.java notes\classes\override_names.plan.tsv; repeat until 0
.\tools\Plan-AbstractSlotNames.ps1                      # then ApplyVtableSlotNames.java notes\engine_match\abstract_slots.plan.tsv, SyncVtableSlotNames.java
#   Ghidra: PlanDeletingDtors.java notes\classes\deleting_dtors.plan.tsv 004a29bd (-readOnly)  then ApplyMethodFixes.java on it (and accessor_names.plan.tsv)
.\tools\Plan-LinkClasses.ps1                            # OMLinkToObj<T>; add new rows to notes\classes\class_names.extra.tsv
.\tools\Plan-LinkOwnerMethods.ps1; .\tools\Plan-VtableOwnerMethods.ps1   # then ApplyMethodClasses.java on link_methods / vtable_methods .plan.tsv; repeat with Plan-LinkClasses until nothing changes
```
Ghidra backups, oldest first: `ghidra_backup_after_import`, `_before_scriptnames`, `_before_autonames`, `_before_classes`, `_before_structs`, `_before_fieldnames`, `_before_newobjects`, `_before_childnames`, `_before_callconv`, `_before_commands`, `_before_enginenames`, `_before_enginenames2`, `_before_vtslots`, `_before_flatten`, `_before_dllslots`, `_before_signatures`, `_before_fpufix`, `_before_switches`, `_before_allocaprobe`, `_before_methodclasses`, `_before_paramtypes`, `_before_classnames2`, `_before_linkclasses`, `_before_classnames3`, `_before_classnames4`, `_before_classnames5`, `_before_classnames6`, `_before_overrides`, `_before_slotfunctions`, `_before_seeds`, `_before_containers`, `_before_vtrim`, `_before_cf4strings`, `_before_crt`.

## Next steps
1. More field names: the 43 handlers that touch several fields; `RText` +0xd0/+0xd8 and child-list entry +0x8; `OMMultiTrinket` +0x118 (tested before the child list is walked); what `RCharacter`'s child 1 is (`setSettlePoseID` calls its slot 30). `Class_004cb0e4` is created in 8 places (it holds a `timeGetTime` field) and deserves a real name. Also the 42 script-used members `api-reference.html` cannot place yet (e.g. `RText` `text`/`font`/`color`, `RQueue` `add`/`halt`).
2. More engine matches. 3,853 game functions are unmatched, but most are game code (puzzles, scenes) that the DLLs do not contain. On the DLL side, 708 of TLCLLTrinketcore's 1,037 are unmatched. Lowering the fuzzy threshold is the obvious lever, but check it with `-Evaluate` and the class check, because the test pairs are easier than what is left. (Every `Action` subclass except `Class_004ca95c` is named now.) Every function has a name (the automatic-name pattern only matches `str_ToLower`, a real 4th Grade name); 98 dead functions are labelled `unreferenced_*`; none is `ctor_or_dtor` any more. The next body-shape groups in `notes\classes\body_shapes.tsv` are one-line global getters and setters (102) whose globals have no 4th Grade partner yet. The 12 unexplained script members are listed in the API section.
3. `RBinkMovie` `finished`/`touchy`/`z` have no launcher registration yet. They are probably registered by engine base classes in `TLCLLTrinketcore.dll` (`OMTrinket`, `OMAnimation`). Chaining the shell classes to those bases would place them.