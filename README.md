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
- A match is 800x480, the whole screen. The menus are 640x480, in the middle of
  the screen. You can go back to 640x480 for a match: see
  [Size of the picture](#size-of-the-picture).
- The same saved battle, played by a script on the badge at both sizes:

  | | 640x480 | 800x480 |
  |---|---|---|
  | about 205 units | 11 pictures a second | 10 pictures a second |
  | about 150 units | 25 pictures a second | 18 pictures a second |

  The match keeps its speed at both sizes. By hand there was only a very short
  look around at 800x480, without a battle. The other speeds in this list are
  from 640x480.
- That first skirmish ran at about 23 to 33 pictures a second.
- Not there yet: movies, network play.
- A match with 140 units runs at full speed and about 35 pictures a second. In
  a battle of about 200 units the match keeps its speed, or nearly, but there
  are only about 10 pictures a second.
- Saving and loading work, also with 143 units. A loaded game starts paused.
- The campaign works: the first Arm mission was started, played for two
  minutes, saved and loaded on the badge. The other missions were only started
  on a PC, with the badge's memory.
- Music plays without gaps in a battle, by the log. Nobody has listened to it
  yet. A screenshot stops it for a moment.
- After the last mission of the two original campaigns the main menu appears,
  because there are no movies.
- In a skirmish each player can have 100 to 200 units: as many as the map
  leaves memory for. In a very large battle the game can leave out orders that
  are queued with Shift, or, seldom, refuse to save, with a message.
- The list of skirmish maps shows only the maps that fit in the badge's memory
  with two players: 49 of the 99 in the Steam edition. With more players some of
  these are too large as well; the game says so when you press Start. The first
  time the list is made takes some seconds; then it is kept in `maplist.txt` on
  the card.
- Campaign missions that are too large are refused with a message.
  All 50 missions of the two campaigns of the original game are small enough.
  Of the 125 other missions, 8 are too large: five of The Core Contingency,
  the Krogoth Encounter, and two of Battle Tactics.
- The power button ends the app without saving the match.

## Game data

Buy Total Annihilation, for example on Steam or GOG. The Steam edition is the
tested one. Put the SD card in a card reader and copy these files from the
game's folder to the folder `/totala` on the card (856 MB for the Steam
edition):

```
*.hpi  *.ufo  *.ccx  *.gp3
```

For music, also copy the folder `music` of the Steam edition, to
`/totala/music`. The game plays the files `2.mp3` to `17.mp3` (about 80 MB).
Without them it plays no music.

The game writes its settings and saved games to the same folder.

## Size of the picture

Since version 0.1.5 a new installation plays matches at 800x480. To choose:
**Single**, **Options**, **Visuals**, then the slider **Screen Size**, and
**OK**. It has two places, 640x480 and 800x480. **Restore Default** on that
screen sets 800x480. The slider is not there while a match runs.

**An update does not change your size.** The game writes the size to
`settings.ini` at its first start, so if you played an older version you keep
640x480 until you move the slider.

A saved game does not hold the size: one that was saved at 640x480 loads at
800x480, and the other way round (tested on a PC).

The larger picture takes about 0.5 MB more memory. So in a very large battle
the game stops making new units a little sooner, and can refuse to save a
little sooner, with a message.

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
| Volume keys | volume; the app starts at the volume that is set in the launcher |
| Power button | leave the app, without saving |

The other keys are the game's own. The orders for the selected units: A
attack, B build, C capture, D D-gun, E reclaim, F fire orders, G guard, K
cloak, L load, M move, O orders, P patrol, R repair, S stop, U unload, V move
orders, X on or off. Careful: Ctrl + D is self-destruct.

A loaded game starts paused: press Pause (Fn + P).

## Build

You do not have to build it: the app is in the badge's app repository, and
the binary is with each [release](https://github.com/annejan/tanmatsu-bytetactics/releases).

You need:

- ESP-IDF v6.1.1, installed for the ESP32-P4 (this includes its RISC-V GCC)
- clang and LLVM tools with a RISC-V target (tested with 23.1.8), and ninja
- a GCC that can build 32-bit x86 programs (`-m32`), and the SDL2 headers
- Python 3 with `venv`; the steps below put `capstone` and `pefile` in
  `host/build/venv`
- about 1.5 GB for the source with its submodules

```
git clone --recursive https://github.com/annejan/tanmatsu-bytetactics
cd tanmatsu-bytetactics
python3 -m venv host/build/venv
host/build/venv/bin/pip install capstone pefile
echo /path/to/esp-idf > .IDF_PATH   # the folder that has export.sh
echo ~/.espressif > .IDF_TOOLS_PATH # the folder that has python_env/idf6.1_*
make build DEVICE=tanmatsu      # build/tanmatsu/application.bin
# Get the badgelink tool, once. Its installer needs a command "python".
PATH="$PWD/host/build/venv/bin:$PATH" make badgelink
make install DEVICE=tanmatsu    # to the badge, over badgelink (2.4 MB)
make run DEVICE=tanmatsu
```

The steps up to `make badgelink` were run in a fresh clone on 2026-12-23, on
the author's Linux machine, with ESP-IDF v6.0.2 and the original `TotalA.exe`.
Since then the build does without that file, and uses ESP-IDF v6.1.1; this was
not tried in a fresh clone. No other machine has tried any of it.

If you have `TotalA.exe` 3.1c of the Steam edition, `export TA_EXE=<its path>`
makes the build compare the start values of the variables with it. The result
is the same.

The app writes a log to `/sd/totala/log.txt`.

### On the PC

The same port also runs on Linux, for tests:

```
tools/host/gen_build.py && ninja -C host/build/pc
host/build/pc/totala
```

This needs `host/build/venv` as above, and the 32-bit SDL2 and
zlib libraries. The program looks for the game in Steam's usual folder;
`TA_DATA_DIR` names another one.

`TA_BADGE=1 TA_OUT=$PWD/host/build/badge tools/host/gen_build.py` makes a
program with the badge's memory sizes and its two picture sizes.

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

[NOTES.md](NOTES.md) has the decisions and the measurements,
[CHANGELOG.md](CHANGELOG.md) what changed in each version.

## Licence

Not open source as a whole. The game code is derived from Total Annihilation
and nobody offers a licence for it. The port's own files are MIT where they
say so, and `components/esp_driver_ppa` is Espressif's driver (Apache-2.0).
[LICENSE](LICENSE) has the details.

Total Annihilation is a trademark of its owner. This project is not connected
with or approved by the owner.

## Thanks

Cavedog Entertainment for the game, Hector Bailey for Byte Tactics, and Oscar
Bailey for byte-tactics-moddable and its bit-exact maths.
