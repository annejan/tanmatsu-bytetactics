# Total Annihilation for Tanmatsu

Total Annihilation (Cavedog Entertainment, 1997) on the
[Tanmatsu](https://tanmatsu.cloud) badge (ESP32-P4, no GPU). The game code
comes from the [Byte Tactics](https://github.com/HectorBailey/byte-tactics)
decompilation, through its fork
[byte-tactics-moddable](https://github.com/ozgb/byte-tactics-moddable),
compiled for the badge's RISC-V processor. It is the original game's logic,
not a new engine.

**You need your own, paid copy of the game.** This repository holds no game
data. **The game code has no open licence**: it is derived from the original
game. See [Licence](#licence).

## Status

An early version, first played on a Tanmatsu on 2026-12-23.

- The menus, a skirmish on a small map and the sound effects work.
- The picture is 640x480, in the middle of the screen. In that skirmish it
  ran at about 23 to 33 pictures a second.
- Not there yet: music, movies, network play.
- Not tested yet on the badge: the campaign, large battles, saved games.
- Maps that are too large for the badge's memory are refused in the skirmish
  menu. In the campaign such a map ends the app with a message.
- The power button ends the app without saving the match.

## Game data

Buy Total Annihilation, for example on Steam or GOG. The Steam edition is the
tested one. Put the SD card in a card reader and copy these files from the
game's folder to the folder `/totala` on the card (856 MB for the Steam
edition):

```
*.hpi  *.ufo  *.ccx  *.gp3
```

The game writes its settings and saved games to the same folder.

## Controls

A USB mouse is the best way to play. A USB keyboard works too.

| Key | In the game |
|---|---|
| Arrows | move the pointer; at the edge of the picture the map scrolls |
| Left space bar | left mouse button (hold it and move for a selection box) |
| Right space bar | right mouse button |
| Middle space bar | Space |
| Fn + arrows | the game's own arrow keys |
| F1 to F6, Fn + F1 to F6 | F1 to F6, F7 to F12 (F2: the game menu) |
| Fn + P | Pause |
| Fn + Backspace, Fn + Tab | Delete, Insert |
| Volume keys | speaker volume |
| Power button | leave the app, without saving |

The other keys are the game's own.

## Build

There is no binary to download. The build needs the original `TotalA.exe`
3.1c, from the Steam edition: it reads the places of some names from it. You
also need:

- ESP-IDF v6.0.2, with its RISC-V GCC
- clang and LLVM tools with a RISC-V target (tested with 23.1.8), and ninja
- a GCC that can build 32-bit x86 programs (`-m32`), and the SDL2 headers
- Python with `capstone` and `pefile`, in `host/build/venv`

```
git clone --recursive https://github.com/annejan/tanmatsu-bytetactics
cd tanmatsu-bytetactics
python3 -m venv host/build/venv
host/build/venv/bin/pip install capstone pefile
echo /path/to/esp-idf > .IDF_PATH
export TA_EXE="/path/to/Total Annihilation/TotalA.exe"
make build DEVICE=tanmatsu      # build/tanmatsu/application.bin
make badgelink                  # get the badgelink tool, once
make install DEVICE=tanmatsu    # to the badge, over badgelink (2.4 MB)
make run DEVICE=tanmatsu
```

These steps have only been run on the author's Linux machine so far.

The app writes a log to `/sd/totala/log.txt`.

### On the PC

The same port also runs on Linux, for tests:

```
tools/host/gen_build.py && ninja -C host/build/pc
host/build/pc/totala
```

## How it works

- The submodules stay unchanged. `tools/host/overlay.py` copies the source to
  the build folder and applies the port's edits there.
- clang compiles the game with Microsoft's C++ data layouts, which the
  decompiled code depends on. `tools/host/elf_link.py` turns the result into
  one library for the ESP-IDF build.
- `components/totala/port` has the platform layer: screen, sound, input and
  files, for the PC and for the badge.
- `components/totala/port/render` has the game's 22 drawing routines, x86
  assembly in the original, in C.
- To fit in about 28 MB of memory, models, unit scripts and sounds load from
  the card at their first use.
- `tools/host/sim_test.sh` replays five matches and compares the state of the
  game at every tick with a build that uses the original assembly.

[NOTES.md](NOTES.md) has the decisions and the measurements.

## Licence

Not open source as a whole. The game code is derived from Total Annihilation
and nobody offers a licence for it. The port's own files are MIT where they
say so. [LICENSE](LICENSE) has the details.

Total Annihilation is a trademark of its owner. This project is not connected
with or approved by the owner.

## Thanks

Cavedog Entertainment for the game, Hector Bailey for Byte Tactics, and Oscar
Bailey for byte-tactics-moddable and its bit-exact maths.
