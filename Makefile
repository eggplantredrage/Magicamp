# MagicAmp for Linux. Needs: gcc make libX11-devel libXext-devel alsa-lib-devel
CC      ?= gcc
CFLAGS  ?= -O2 -g
PREFIX  ?= /usr/local
ALL     := -std=gnu99 -Wall -Wextra $(CFLAGS) $(CPPFLAGS)
CORE    := engine playlist skin text ui about plat_x11
OBJ     := $(CORE:%=build/%.o) build/decoders.o build/stb_vorbis.o build/miniz.o

magicamp: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ -lX11 -lXext -lasound -lpthread -lm
build/%.o: src/%.c src/magicamp.h | build
	$(CC) $(ALL) -c $< -o $@
build/about.o: ALL += -O3 -ffast-math
build/decoders.o: src/decoders.c | build
	$(CC) -std=gnu99 $(CFLAGS) -w -c $< -o $@
build/%.o: third_party/%.c | build
	$(CC) -std=gnu99 $(CFLAGS) -w -c $< -o $@
build:
	mkdir -p build
skin:            # rebuild the built-in skin (needs python3 + Pillow)
	python3 tools/makeskin.py skins/MagicAmp-Default.wsz src/defskin.h
install: magicamp
	install -Dm755 magicamp $(DESTDIR)$(PREFIX)/bin/magicamp
	install -Dm644 magicamp.desktop $(DESTDIR)$(PREFIX)/share/applications/magicamp.desktop
	install -Dm644 magicamp.png $(DESTDIR)$(PREFIX)/share/icons/hicolor/64x64/apps/magicamp.png
	install -Dm644 -t $(DESTDIR)$(PREFIX)/share/magicamp/skins skins/*.wsz
clean:
	rm -rf build magicamp
.PHONY: skin install clean
