# CF5 engine. In Linux or WSL:
#   make windows    build/CF5.exe, for 64-bit Windows 7 to 11 (mingw-w64: apt install gcc-mingw-w64-x86-64)
#   make headless   build/cf5-headless, the test build: virtual clock, scripted input, pictures as BMP, no window
#   make tools      build/mpsrun, build/smkcheck, build/aseqdump
#   make all        all of these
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

clean:
	rm -rf build out

.PHONY: all windows headless tools clean
