# Total Annihilation on the Tanmatsu: notes

Private port. Nothing is pushed or published until the human says so.

## The human's answers

- 2026-12-23: asked whether TA3D or TA-Reborn would work. Both need a GPU:
  no. Route that fits: Byte Tactics, the matching decompilation of
  `TotalA.exe` 3.1.
- 2026-12-23: TA is installed from Steam:
  `~/.local/share/Steam/steamapps/common/Total Annihilation`. The human also
  owns the Commander Pack and Kingdoms on GOG (not installed, not needed).
- 2026-12-23: "let me know if you need to copy to SD later on". The human
  copies game data to the card when asked. Not asked yet.
- The human gave no explicit "yes" to the engine. They installed the game
  after the proposal. Treated as a yes for a private build.
- Publishing: not decided. The game code has no licence (see Decisions).

## Decisions

- **Engine:** HectorBailey/byte-tactics at `fc62db2` (2026-12-17), submodule
  `components/totala/byte-tactics`, never edited. 3,267 of 3,267 game
  functions match the Steam `TotalA.exe` (sha256
  `3b9c0fad...84995e`, md5 `8e74a1df...5b20cd`); the installed exe has that
  hash. Every byte of the exe is built from the repository
  (`docs/linking.md`, "The placement link").
- **Licence:** `LICENSE` is MIT for `tools/` only. `src/` "is derived from
  Total Annihilation ... and is not offered under this or any other
  licence". A badge binary contains Cavedog's code. No app repository entry
  under an open licence is possible. The human decides on any publication.
- **Order:** stage A, a Linux host build (`-m32`) with our own Win32 shim;
  stage B, the x86 assembly rewritten in C and proved against the original
  on the host; stage C, the badge.
- **Rejected:** TA3D (`da96975`: OpenGL only, 99 GL functions, GLSL, Qt5).
  TA-Reborn (`51439b0`: Rust, wgpu on DX12, Vulkan or Metal, no software
  path). Robot War Engine (OpenGL with GLSL). OpenKingdoms is for Kingdoms,
  GPL-3.0 C on SDL2's GPU renderer; memory not measured; a second project.
- **Data on disk:** 856 MB in `.hpi`, `.ccx`, `.gp3` and `.ufo` files,
  81 MB of MP3 music in `music/` (the Steam build plays these in place of
  CD audio), 105 MB of Smacker movies in `Data/*.zrb`.

## Measured so far (host, 2026-12-23)

- Source: 170,826 lines in `src/` and `include/`, 277 `.cpp` files.
- Exe sections: `.text` 1,026,346 bytes; `.data` to `.tls` spans 176 KB.
- Imports: 236 names. The game source calls 167 of them at 740 sites, in
  63 of 277 files. By folder: debug 278, graphics 136, frontend 79, game
  78, sound 59, network 32, gui 32, util 32, units 5, ingame 4, orders 2,
  map 2. By DLL: KERNEL32 68 functions, USER32 62, GDI32 16, ADVAPI32 10,
  WINMM 9 (imported as `WIN32.dll`), DSOUND 1, SHELL32 1; plus smackw32
  (15) and DPLAYX (3, by ordinal).
- DirectDraw: about 45 method call sites (`Lock`, `Unlock`, `Flip`,
  `SetPalette`, `Blt`).
- Hand-written x86: 29 regions, 25,223 bytes; the largest is the surface
  drawing code at 0x4cbbe0 (7,622 bytes, `src/graphics/blit.cpp`).
- GCC 16.2.1 `-m32 -std=gnu++98 -fpermissive -fsyntax-only`, no shim: of
  151 files that include no Windows header, 82 pass. The others fail on:
  CRT names (`_strcmpi`, `_hypot`, `_alloca`), Visual C++ 5.0 STL internals
  (`vector<T>::iterator` is `T*`; `_Ufill`, `_Ucopy`), `__asm` blocks,
  missing headers (`yvals.h`, `xutility`, `io.h`, `minmax.h`).

## The badge protocol

Not used yet. Before the first badgelink command: `badge_claim` with
`sd_folders`, install with `appfs_install`, release after.

## Build list

None yet.

## Lessons for the skill

- A matching decompilation can be a port source: its Win32 surface is
  measured exactly by matching the exe's import names (`objdump -p`)
  against the source. Source: this file, "Measured so far". Badge: no.
  Belongs: choosing.md.
