# MagicAmp 0.1

A classic-style skinnable music player in C for Linux and RISC OS. Main window,
10-band equalizer and playlist, and it loads classic `.wsz` skins.

Plays MP3, Ogg Vorbis, FLAC, WAV and AIFF. Reads M3U/M3U8 and PLS playlists.

## Linux

    sudo dnf install gcc make libX11-devel libXext-devel alsa-lib-devel    # Fedora
    sudo pacman -S gcc make libx11 libxext alsa-lib                        # Arch
    make
    ./magicamp ~/Music
    sudo make install        # optional

Sound goes through ALSA's default device, which PipeWire provides on Fedora.
Open/save dialogs use kdialog or zenity. On Wayland it runs under XWayland.

## Skins

Drop a `.wsz` on any window, start with `magicamp skin.wsz`, or put skins in
`~/.local/share/magicamp/skins` and pick one from the menu (right-click, Skins).
Audacious and XMMS skin folders are searched too. Unpacked skin folders work.

`tools/makeskin.py` draws the built-in skin; edit it and run `make skin` to
change the default look. `skins/MagicAmp-Default.wsz` is a complete template.
Modern Winamp 3/5 `.wal` skins are a different format and do not load.

## Keys

| Key | Does | Key | Does |
|---|---|---|---|
| Z X C V B | previous, play, pause, stop, next | S / R | shuffle / repeat |
| Left / Right | seek 5 seconds | L | open files |
| Up / Down | volume | Ctrl+D | double size |
| Alt+G / Alt+E | equalizer / playlist window | Alt+S | skins |
| Delete, Enter, Ctrl+A | in the playlist | Ctrl+T | elapsed / remaining |

Click the visualiser to change it. Double-click a title bar to roll a window up.

About MagicAmp in the menu opens a 3D room with a cube and fire that follow the
music. Drag it anywhere; Esc closes it.
AUTO on the equalizer remembers EQ settings for each song.

## RISC OS

Needs RISC OS 5 with a VFP unit: any Raspberry Pi. Unpack
[`MagicAmp-RISCOS.zip`](downloads/MagicAmp-RISCOS.zip)
on the RISC OS machine (so the filetypes survive) and double-click `!MagicAmp`.
Click its icon bar icon to bring the windows up, and drag music, folders,
playlists or skins in from the Filer. Menu opens the menu.

To build it, with GCCSDK (github.com/riscos-dot-info/gccsdk) on your PATH:

    make -f Makefile.riscos

Add `MODULES=folder` to bundle `SharedULib,ffa` and `DRenderer,ffa`. Without
them the target needs SharedUnixLibrary and DRenderer in `!System`, which
PackMan installs.

**Status:** the compiled program has been run on an emulated ARM processor with
the real modules and a simulated desktop (`tests/riscos-emu`), but not yet on a
real RISC OS machine.

Known limits there: windows are always rectangular, and there is no audio
thread, so a program that hogs the desktop for over 0.3 s interrupts the sound
(raise `LEAD_CS` in `src/plat_riscos.c`, up to about 35 with the current buffer).

## Not done yet

Internet radio, AAC/Opus/tracker files, gapless playback, plugins, media keys.

## Code

`src/engine.c` decoding and DSP, `src/ui.c` windows and input, `src/skin.c` skin
loader, `src/playlist.c`, `src/plat_x11.c` and `src/plat_riscos.c` front ends.

MagicAmp is MIT licensed, by Kevin LeBlanc (eggplant48). Third-party code: dr_libs and stb_vorbis (public
domain or MIT), miniz (MIT), DejaVu font (see `third_party/`). Not affiliated
with Winamp.
