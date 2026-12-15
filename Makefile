# GooberEngine build
#
# The GooberBASIC language (lexer, compiler, VM, core natives) is compiled
# straight from the sibling gooberbasic checkout. Its SDL layer (gfx.c) and
# command-line main.c are NOT used: src/api.c provides the console API instead.
#
#   make              the engine, for this machine (uses the system SDL2)
#   make test         the test suite
#   make runtimes     the player runtimes that EXPORT packs games into:
#                       runtimes/player-linux-x86_64        (SDL2 linked in)
#                       runtimes/player-windows-x86_64.exe  (mingw-w64, SDL2 linked in)
#                       runtimes/web/{index.html,player.js,player.wasm}  (Emscripten)
#   make player       only the Linux player for this machine: on a Raspberry Pi
#                     (64-bit Raspberry Pi OS) that is runtimes/player-linux-arm64
#   make arm64        the Raspberry Pi player and release zip, cross-built on an x86_64
#                     PC in a Debian 12 container (needs Docker; see tools/docker/arm64)
#   make web          the whole engine for the browser, in build/web (web-build is the same)
#
# ARCH is the Linux architecture the player and the Linux release are for: this
# machine's unless given. With CROSS=aarch64-linux-gnu- and ARCH=arm64 they are
# cross-compiled (make arm64 does that inside its container).
GB      ?= ../gooberbasic
ARCH    ?= $(patsubst aarch64,arm64,$(shell uname -m))
CROSS   ?=
LINUX_CC = $(if $(CROSS),$(CROSS)gcc,$(CC))
# what the Linux release zip waits for before copying runtimes/ in
RUNTIMES_DEP ?= runtimes
CC      ?= cc
CFLAGS  ?= -O2 -g
WARN    := -std=c11 -D_DEFAULT_SOURCE -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation
CFLAGS  += $(WARN)
# GB_FIXED: GooberBASIC fractions are fixed (32.32 fixed point), the same bits on every
# machine, instead of the float / double that goober on its own uses
CPPFLAGS += -I$(GB)/src -Isrc -DGB_FIXED
SDL_CFLAGS := $(shell pkg-config --cflags sdl2 2>/dev/null)
SDL_LIBS   := $(shell pkg-config --libs sdl2 2>/dev/null)
LDLIBS  += $(SDL_LIBS) -lm

GB_SRC := lexer.c compiler.c vm.c objects.c builtins.c net.c
GB_OBJ := $(GB_SRC:%.c=build/gb/%.o)
GE_SRC := $(wildcard src/*.c)
GE_OBJ := $(GE_SRC:src/%.c=build/%.o)
HDRS   := $(wildcard src/*.h) $(wildcard $(GB)/src/*.h)

all: gooberengine

gooberengine: $(GE_OBJ) $(GB_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

build/%.o: src/%.c $(HDRS) | build
	$(CC) $(CFLAGS) $(CPPFLAGS) $(SDL_CFLAGS) -c $< -o $@

build/gb/%.o: $(GB)/src/%.c $(HDRS) | build
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

# the version is the compile date: redo it whenever anything else is recompiled
build/version.o: $(filter-out build/version.o,$(GE_OBJ)) $(GB_OBJ)

build:
	mkdir -p build/gb

# the in-console manual (F1): help.txt's pages as C strings, so every build
# (the web and Windows ones too) has them without reading a file. The result
# is kept in the repository, so building doesn't need this rule to run.
src/help_pages.c: src/help.txt
	{ echo '/* made from help.txt by make: edit that, not this */'; \
	  echo 'typedef struct { const char *names, *title, *body; } HelpPage;'; \
	  echo 'const HelpPage help_pages[] = {'; \
	  sed -e '/^;/d' -e 's/\\/\\\\/g' -e 's/"/\\"/g' \
	      -e 's/^@ *\([^|]*[^| ]\) *| *\(.*\)$$/}, {"\1", "\2", ""/' \
	      -e '/^}, {"/!s/.*/    "&\\n"/' $< | sed -e '1s/^}, //'; \
	  echo '}};'; \
	  echo 'const int help_npages = sizeof help_pages / sizeof help_pages[0];'; } > $@

# the window icon (media/icon-64.png) as C bytes, so every build has it without
# reading a file; kept in the repository like help_pages.c. Windows also gets it
# as an .ico resource in the .exe (media/icon.rc), so Explorer shows it.
src/icon.c: media/icon-64.png
	{ echo '/* made from media/icon-64.png by make: edit that, not this */'; \
	  echo '#include <stddef.h>'; \
	  echo 'const unsigned char icon_png[] = {'; xxd -i < $<; echo '};'; \
	  echo 'const size_t icon_png_len = sizeof icon_png;'; } > $@

# the built-in fonts (media/fonts/*.png) as C bytes, the same way: font_init
# (font.c) decodes them at startup. Edit a PNG and `make` builds it in. Each is
# the 70 glyphs in EXPORT FONT's layout: 16 to a row, lit pixels white.
FONT_PNGS := system tiny small large huge
src/font_pngs.c: $(FONT_PNGS:%=media/fonts/%.png)
	{ echo '/* made from the PNGs in media/fonts by make: edit those, not this */'; \
	  echo '#include <stddef.h>'; \
	  for f in $(FONT_PNGS); do \
	    echo "const unsigned char font_png_$$f[] = {"; xxd -i < media/fonts/$$f.png; echo '};'; \
	    echo "const size_t font_png_$${f}_len = sizeof font_png_$$f;"; \
	  done; } > $@

media/icon.ico: media/icon-64.png tools/png2ico.py
	python3 tools/png2ico.py $< $@

build/icon-win.o: media/icon.rc media/icon.ico | build
	$(MINGW)-windres $< -O coff -o $@

# every cart must compile; then boot the shell and each cart headless for a few frames
test: gooberengine
	./tests/run_tests.sh

# GooberBASIC's VS Code extension, with the console API highlighted too
vscode:
	python3 $(GB)/editors/vscode/generate.py --with src/api.c

# ---------------------------------------------------------------------------
# SDL2 for the runtimes, built from source (third_party/SDL2-2.32.10.zip), so
# the games don't need SDL installed: on Linux its video and sound back ends
# (X11, Wayland, PulseAudio, PipeWire, ALSA) are loaded when the game starts,
# whichever the player's machine has; on Windows everything is in the .exe.
SDL_ZIP   ?= third_party/SDL2-2.32.10.zip
SDL_SRC   := build/sdl-src/SDL-release-2.32.10
SDL_LINUX := build/sdl-linux-$(ARCH)/install
SDL_WIN   := build/sdl-win64/install
SDL_CMAKE := -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF -DSDL_STATIC_PIC=ON \
             -DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=ON
MINGW     ?= x86_64-w64-mingw32
JOBS      ?= $(shell nproc 2>/dev/null || echo 4)

$(SDL_SRC)/CMakeLists.txt: $(SDL_ZIP)
	rm -rf build/sdl-src && mkdir -p build/sdl-src
	cd build/sdl-src && unzip -q ../../$(SDL_ZIP)
	touch $@

# cross-compiling: CMake is told the target (pkg-config's search path is the caller's job)
SDL_CROSS := $(if $(CROSS),-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=$(patsubst arm64,aarch64,$(ARCH)) \
             -DCMAKE_C_COMPILER=$(CROSS)gcc -DCMAKE_CXX_COMPILER=$(CROSS)g++)

$(SDL_LINUX)/lib/libSDL2.a: $(SDL_SRC)/CMakeLists.txt
	cmake -S $(SDL_SRC) -B build/sdl-linux-$(ARCH)/obj $(SDL_CMAKE) $(SDL_CROSS) -DSDL_LIBSAMPLERATE=OFF \
	      -DCMAKE_INSTALL_PREFIX=$(abspath $(SDL_LINUX)) > build/sdl-linux-$(ARCH).log
	cmake --build build/sdl-linux-$(ARCH)/obj -j$(JOBS) >> build/sdl-linux-$(ARCH).log
	cmake --install build/sdl-linux-$(ARCH)/obj >> build/sdl-linux-$(ARCH).log

$(SDL_WIN)/lib/libSDL2.a: $(SDL_SRC)/CMakeLists.txt
	@command -v $(MINGW)-gcc >/dev/null || { echo "need mingw-w64: sudo apt install mingw-w64"; exit 1; }
	cmake -S $(SDL_SRC) -B build/sdl-win64/obj $(SDL_CMAKE) -DCMAKE_SYSTEM_NAME=Windows \
	      -DCMAKE_C_COMPILER=$(MINGW)-gcc -DCMAKE_CXX_COMPILER=$(MINGW)-g++ -DCMAKE_RC_COMPILER=$(MINGW)-windres \
	      -DCMAKE_INSTALL_PREFIX=$(abspath $(SDL_WIN)) > build/sdl-win64.log
	cmake --build build/sdl-win64/obj -j$(JOBS) >> build/sdl-win64.log
	cmake --install build/sdl-win64/obj >> build/sdl-win64.log

ALL_SRC := $(GE_SRC) $(GB_SRC:%=$(GB)/src/%)
PLAYER_FLAGS := -O2 $(WARN) -DGE_PLAYER $(CPPFLAGS)

runtimes/player-linux-$(ARCH): $(ALL_SRC) $(HDRS) $(SDL_LINUX)/lib/libSDL2.a
	mkdir -p runtimes
	$(LINUX_CC) $(PLAYER_FLAGS) -I$(SDL_LINUX)/include -D_REENTRANT -o $@ $(ALL_SRC) \
	      $(SDL_LINUX)/lib/libSDL2.a -lm -ldl -lpthread -lrt -static-libgcc -s

runtimes/player-windows-x86_64.exe: $(ALL_SRC) $(HDRS) $(SDL_WIN)/lib/libSDL2.a build/icon-win.o
	mkdir -p runtimes
	$(MINGW)-gcc $(PLAYER_FLAGS) -I$(SDL_WIN)/include -o $@ $(ALL_SRC) build/icon-win.o \
	      -static -L$(SDL_WIN)/lib -lmingw32 -lSDL2main -lSDL2 -mwindows \
	      -lm -ldinput8 -ldxguid -ldxerr8 -luser32 -lgdi32 -lwinmm -limm32 -lole32 -loleaut32 \
	      -lshell32 -lsetupapi -lversion -luuid -lcfgmgr32 -lws2_32 -lpthread -s

# ---------------------------------------------------------------------------
# The browser. Emscripten comes from the emsdk in tools/emsdk
# (https://emscripten.org); pass EMSDK=/path/to/emsdk to use another one.
# ASYNCIFY lets the engine's frame loop hand control back to the browser every
# frame without restructuring it.
EMSDK  ?= $(abspath tools/emsdk)
EMCC   ?= EM_CONFIG=$(EMSDK)/.emscripten $(EMSDK)/upstream/emscripten/emcc
WEB_FLAGS := -O2 $(WARN) $(CPPFLAGS) -sUSE_SDL=2 -sASYNCIFY -sASYNCIFY_STACK_SIZE=131072 \
             -sSTACK_SIZE=4MB -sINITIAL_MEMORY=128MB -lidbfs.js \
             -sEXPORTED_RUNTIME_METHODS=FS,addRunDependency,removeRunDependency,callMain \
             -sENVIRONMENT=web

runtimes/web/player.js: $(ALL_SRC) $(HDRS) web/player.html
	@test -x $(EMSDK)/upstream/emscripten/emcc || { echo "need Emscripten: install emsdk and set EMSDK=/path/to/emsdk"; exit 1; }
	mkdir -p runtimes/web
	$(EMCC) $(WEB_FLAGS) -DGE_PLAYER -o $@ $(ALL_SRC)
	cp web/player.html runtimes/web/index.html

runtimes: runtimes/player-linux-$(ARCH) runtimes/player-windows-x86_64.exe runtimes/web/player.js

player: runtimes/player-linux-$(ARCH)

# ---------------------------------------------------------------------------
# The Raspberry Pi (64-bit Raspberry Pi OS, or any arm64 Linux) from an x86_64 PC:
# a Debian 12 container with Debian's arm64 cross compiler, so no emulation and
# full speed. Raspberry Pi OS Bookworm is Debian 12, so the result needs only the
# Pi's own glibc (2.36). Writes runtimes/player-linux-arm64 and
# dist/gooberengine-linux-arm64.zip. The container gets its own build/ (build/docker-arm64),
# so it never reuses objects or an SDL2 built outside it against another glibc.
DOCKER    ?= docker
ARM64_IMG := gooberengine-arm64-build
arm64:
	@command -v $(DOCKER) >/dev/null || { echo "need Docker (sudo apt install docker.io), or build on the Pi: make player"; exit 1; }
	$(DOCKER) build -q -t $(ARM64_IMG) tools/docker/arm64
	mkdir -p build/docker-arm64
	$(DOCKER) run --rm -u $$(id -u):$$(id -g) -v $(abspath .):/ge -v $(abspath build/docker-arm64):/ge/build \
	      -v $(abspath $(GB)):/gb -w /ge $(ARM64_IMG) \
	      make ARCH=arm64 CROSS=aarch64-linux-gnu- GB=/gb JOBS=$(JOBS) runtimes/player-linux-arm64 dist-linux

CARTS := $(shell find carts -type f -not -name '*.unsaved' -not -name '*.saving' 2>/dev/null)

build/web/index.html: $(ALL_SRC) $(HDRS) web/engine.html $(CARTS)
	@test -x $(EMSDK)/upstream/emscripten/emcc || { echo "need Emscripten: install emsdk and set EMSDK=/path/to/emsdk"; exit 1; }
	mkdir -p build/web
	$(EMCC) $(WEB_FLAGS) --shell-file web/engine.html --preload-file carts@/bundled-carts \
	      -o $@ $(ALL_SRC)

# the web engine exports games too: it fetches runtimes.zip (runtimes/, zipped) from its server
# $(1) = the zip to write
runtimes_zip = rm -rf $(dir $(1))runtimes $(1) && (cd runtimes && zip -qr9 $(abspath $(1)) .)

web: build/web/index.html
	@if [ -d runtimes ]; then $(call runtimes_zip,build/web/runtimes.zip); \
	 else echo "(no runtimes/ yet: EXPORT in the web engine needs: make runtimes)"; fi

web-build: web

# ---------------------------------------------------------------------------
# Release zips (for itch.io and the like), in dist/:
#   gooberengine-linux-x86_64.zip    the engine, SDL2 linked in, + carts/ + runtimes/
#   gooberengine-linux-arm64.zip     the same for the Raspberry Pi (make arm64, or make dist-linux on a Pi)
#   gooberengine-windows-x86_64.zip  the same for Windows
#   gooberengine-web.zip             the browser engine: index.html at the top, as itch wants
# The desktop engines find carts/ and runtimes/ beside themselves (cart.c, export.c).
DIST_LINUX := build/dist/linux-$(ARCH)/gooberengine
DIST_WIN   := build/dist/windows/gooberengine
# Only these folders of carts/ ship; anything else in carts/ (your own games, test carts)
# stays out of the release. Add a folder here to ship it: make dist DIST_SHIP="examples hello mygame"
DIST_SHIP  ?= examples hello
DIST_CARTS := $(filter-out %.unsaved %.saving %.old,$(filter $(DIST_SHIP:%=carts/%/%),$(CARTS)))

$(DIST_LINUX)/gooberengine: $(ALL_SRC) $(HDRS) $(SDL_LINUX)/lib/libSDL2.a
	mkdir -p $(@D)
	$(LINUX_CC) -O2 $(WARN) $(CPPFLAGS) -I$(SDL_LINUX)/include -D_REENTRANT -o $@ $(ALL_SRC) \
	      $(SDL_LINUX)/lib/libSDL2.a -lm -ldl -lpthread -lrt -static-libgcc -s

$(DIST_WIN)/gooberengine.exe: $(ALL_SRC) $(HDRS) $(SDL_WIN)/lib/libSDL2.a build/icon-win.o
	mkdir -p $(@D)
	$(MINGW)-gcc -O2 $(WARN) $(CPPFLAGS) -I$(SDL_WIN)/include -o $@ $(ALL_SRC) build/icon-win.o \
	      -static -L$(SDL_WIN)/lib -lmingw32 -lSDL2main -lSDL2 -mwindows \
	      -lm -ldinput8 -ldxguid -ldxerr8 -luser32 -lgdi32 -lwinmm -limm32 -lole32 -loleaut32 \
	      -lshell32 -lsetupapi -lversion -luuid -lcfgmgr32 -lws2_32 -lpthread -s

# the carts that ship, copied once into build/dist/carts
build/dist/carts.stamp: $(DIST_CARTS)
	rm -rf build/dist/carts && mkdir -p build/dist/carts
	cd carts && cp --parents $(DIST_CARTS:carts/%=%) ../build/dist/carts/
	touch $@

# $(1) = the folder that becomes the top of the zip, $(2) = the zip
define dist_zip
	rm -rf $(1)/carts $(1)/runtimes
	mkdir -p dist
	cp -r build/dist/carts $(1)/carts
	cp -r runtimes $(1)/runtimes
	cp README.md $(1)/
	rm -f $(2) && cd $(dir $(1)) && zip -qr9 $(abspath $(2)) $(notdir $(1))
endef

dist/gooberengine-linux-$(ARCH).zip: $(DIST_LINUX)/gooberengine $(RUNTIMES_DEP) build/dist/carts.stamp README.md
	$(call dist_zip,$(DIST_LINUX),$@)

dist/gooberengine-windows-x86_64.zip: $(DIST_WIN)/gooberengine.exe runtimes build/dist/carts.stamp README.md
	$(call dist_zip,$(DIST_WIN),$@)

# its own web build, so only the shipped carts are preloaded (make web keeps them all)
build/dist/web/index.html: $(ALL_SRC) $(HDRS) web/engine.html build/dist/carts.stamp
	@test -x $(EMSDK)/upstream/emscripten/emcc || { echo "need Emscripten: install emsdk and set EMSDK=/path/to/emsdk"; exit 1; }
	mkdir -p build/dist/web
	$(EMCC) $(WEB_FLAGS) --shell-file web/engine.html --preload-file build/dist/carts@/bundled-carts \
	      -o $@ $(ALL_SRC)

dist/gooberengine-web.zip: build/dist/web/index.html runtimes
	$(call runtimes_zip,build/dist/web/runtimes.zip)
	mkdir -p dist && rm -f $@
	cd build/dist/web && zip -q9 $(abspath $@) index.html index.js index.wasm index.data runtimes.zip

dist: dist/gooberengine-linux-$(ARCH).zip dist/gooberengine-windows-x86_64.zip dist/gooberengine-web.zip
	@ls -l dist

# only the Linux release for ARCH (what make arm64 runs in its container): it ships
# whatever runtimes/ already holds, building only this ARCH's player, not the others
dist-linux:
	$(MAKE) dist/gooberengine-linux-$(ARCH).zip RUNTIMES_DEP=runtimes/player-linux-$(ARCH)

clean:
	rm -rf build gooberengine

# also forget the built runtimes and release zips
distclean: clean
	rm -rf runtimes exports dist

.PHONY: all test clean distclean vscode runtimes player arm64 web web-build dist dist-linux
