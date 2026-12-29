# CF5 engine. In Linux or WSL, or on a Mac:
#   make windows    build/CF5.exe, for 64-bit Windows 7 to 11 (mingw-w64: apt install gcc-mingw-w64-x86-64)
#   make mac        build/mac/CF5.app, for macOS 10.13 and later, Intel and Apple silicon (on a Mac: xcode-select --install)
#   make mac-package GAME=<folder>   an app with the game's files and icon inside, and a .zip of it
#   make headless   build/cf5-headless, the test build: virtual clock, scripted input, pictures as BMP, no window
#   make tools      build/mpsrun, build/smkcheck, build/aseqdump
#   make all        windows, headless and tools
#   make clean
CORE = src/game.c src/save.c src/script/natives.c src/script/vm.c src/script/mps.c \
       src/engine/trinket.c src/engine/anim.c src/engine/bake.c src/engine/nfnt.c src/engine/mixer.c \
       src/engine/movie.c src/engine/soundbank.c \
       src/rsc/files.c src/rsc/ne.c src/rsc/aseq.c src/rsc/wave.c src/rsc/smk.c
HEADERS = $(wildcard src/*.h src/*/*.h tests/*.h)
WARN = -std=gnu99 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers

CC = gcc
# the test builds check memory use and undefined behaviour as they run; for speed: make headless CHECK=
CHECK = -fsanitize=address,undefined
CFLAGS = $(WARN) -O1 -g $(CHECK)

WIN_CC = x86_64-w64-mingw32-gcc
WIN_RC = x86_64-w64-mingw32-windres
WIN_CFLAGS = $(WARN) -O2 -s
WIN_LIBS = -mwindows -static -lgdi32 -lwinmm -lole32 -lshell32 -luser32

all: windows headless tools
windows: build/CF5.exe
headless: build/cf5-headless
tools: build/mpsrun build/smkcheck build/aseqdump

build/cf5_res.o: src/platform/win32/cf5.rc src/platform/win32/cf5.manifest
	@mkdir -p build
	$(WIN_RC) -O coff -i $< -o $@

build/CF5.exe: $(CORE) src/platform/win32/plat_win.c build/cf5_res.o $(HEADERS)
	$(WIN_CC) $(WIN_CFLAGS) -o $@ $(CORE) src/platform/win32/plat_win.c build/cf5_res.o $(WIN_LIBS)

build/cf5-headless: $(CORE) src/platform/host/plat_host.c tests/hostrun.c tests/overlap.c $(HEADERS)
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ $(CORE) src/platform/host/plat_host.c tests/hostrun.c tests/overlap.c -lm

build/mpsrun: tests/mpsrun.c src/script/vm.c src/script/mps.c $(HEADERS)
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ tests/mpsrun.c src/script/vm.c src/script/mps.c

build/smkcheck: tests/smkcheck.c src/rsc/smk.c src/rsc/files.c src/platform/host/plat_host.c $(HEADERS)
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ tests/smkcheck.c src/rsc/smk.c src/rsc/files.c src/platform/host/plat_host.c

build/aseqdump: tests/aseqdump.c src/rsc/ne.c src/rsc/aseq.c src/rsc/files.c $(HEADERS)
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ tests/aseqdump.c src/rsc/ne.c src/rsc/aseq.c src/rsc/files.c

# Hardened runtime with no audio-input entitlement: the game only plays sound, but on some Macs, with a device that is
# both an input and an output, opening the sound system makes macOS ask for the microphone.
MAC_CC = clang
MAC_ARCHS = -arch x86_64 -arch arm64
MAC_CFLAGS = $(WARN) -O2 -mmacosx-version-min=10.13 $(MAC_ARCHS)
MAC_LIBS = -framework Cocoa -framework QuartzCore -framework AudioToolbox
MAC_SIGN = codesign --force --options runtime --sign -
MAC_OBJS = $(CORE:src/%.c=build/mac/obj/%.o) build/mac/obj/platform/macos/plat_mac.o
MAC_HEADERS = $(HEADERS) src/platform/macos/pe_icon.h

mac: build/mac/CF5.app/Contents/MacOS/CF5

build/mac/obj/%.o: src/%.c $(MAC_HEADERS)
	@mkdir -p $(@D)
	$(MAC_CC) $(MAC_CFLAGS) -c -o $@ $<

build/mac/obj/%.o: src/%.m $(MAC_HEADERS)
	@mkdir -p $(@D)
	$(MAC_CC) $(MAC_CFLAGS) -fobjc-arc -c -o $@ $<

build/mac/CF5.app/Contents/MacOS/CF5: $(MAC_OBJS) src/platform/macos/Info.plist
	@mkdir -p $(@D)
	$(MAC_CC) $(MAC_CFLAGS) -fobjc-arc -o $@ $(MAC_OBJS) $(MAC_LIBS)
	cp src/platform/macos/Info.plist build/mac/CF5.app/Contents/Info.plist
	$(MAC_SIGN) build/mac/CF5.app

# GAME is a copy of the CD with its HD folder. The app holds the game's files: for your own Macs, don't publish it.
PKG_NAME = ClueFinders 5th Grade Adventures
PKG = build/mac/$(PKG_NAME).app
PKG_RES = $(PKG)/Contents/Resources

mac-package: mac
	@test -f "$(GAME)/scripts/ICLUE1.mps" && test -f "$(GAME)/RSC/COMPRE.RSC" && test -f "$(GAME)/HD/Win/5THAD32.EXE" || \
	  { echo 'usage: make mac-package GAME="/path/to/a copy of the CD, with its RSC, scripts and HD folders"'; exit 1; }
	rm -rf "$(PKG)" "$(PKG).zip" build/mac/icon.iconset
	ditto build/mac/CF5.app "$(PKG)"
	mkdir -p "$(PKG_RES)"
	ditto --norsrc --noextattr --noacl "$(GAME)/RSC" "$(PKG_RES)/RSC"
	ditto --norsrc --noextattr --noacl "$(GAME)/scripts" "$(PKG_RES)/scripts"
	chmod -R u+w,go+rX "$(PKG)"
	$(MAC_CC) -fobjc-arc -O1 -o build/mac/mkicon tools/mkicon.m -framework Cocoa
	build/mac/mkicon "$(GAME)/HD/Win/5THAD32.EXE" build/mac/icon.iconset
	iconutil -c icns -o "$(PKG_RES)/AppIcon.icns" build/mac/icon.iconset
	plutil -insert CFBundleIconFile -string AppIcon "$(PKG)/Contents/Info.plist"
	plutil -insert CFBundleDisplayName -string "$(PKG_NAME)" "$(PKG)/Contents/Info.plist"
	plutil -replace CFBundleName -string "ClueFinders 5" "$(PKG)/Contents/Info.plist"
	$(MAC_SIGN) "$(PKG)"
	ditto -c -k --norsrc --keepParent "$(PKG)" "$(PKG).zip"

clean:
	rm -rf build out

.PHONY: all windows mac mac-package headless tools clean
