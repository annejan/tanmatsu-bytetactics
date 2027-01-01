# Total Annihilation on the Tanmatsu: notes

The repository is public since 2026-12-23, on the human's word:
github.com/annejan/tanmatsu-bytetactics. Releases and an app repository pull
request still wait for the human's word.

## The human's answers

- **Publishing (2026-12-23), the human's decision:** goes ahead on the
  assumption "this is safe and you have to bring your own game data anyway
  and pay for it", since no comparable project received complaints. So the
  licence question no longer holds the port back. The app and the repository
  hold no game data. The README says plainly that the game code is derived
  from the original and has no licence. Each push, release and app
  repository pull request still waits for the human's word.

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

## Decisions

- **Engine:** Byte Tactics, the matching decompilation of `TotalA.exe`
  3.1. The port builds from the fork ozgb/byte-tactics-moddable, branch
  `moddable`, at `4518c29` (2026-12-23): submodule `components/totala/btm`,
  a partial clone without `reference/` and `docs/images/`, never edited.
  Upstream HectorBailey/byte-tactics at `fc62db2` stays as a second
  submodule (`components/totala/byte-tactics`) for its documents.
- **Why the fork and not upstream (2026-12-23):** upstream is not a program
  that links by its names. Its files hold private copies of globals and of
  callees so that each function matches, and `tools/link.py` repairs 4,952
  names by the addresses in the original exe (upstream `docs/linking.md`,
  "The ordinary link"). The fork consolidated that: no file-scope copy of a
  `DAT_` global is left, 7 `FUN_` and 50 `DAT_` placeholder names remain.
  It builds with clang (Microsoft mode), and it moved every Windows call
  behind `interfaces/host.h` (version 3.2, 173 functions; `src/host/win32/`,
  with a headless variant). Outside `src/host/` only
  `src/graphics/movies.cpp` includes a Windows header. It also has
  `lib/bitexact` (C code for the x87 maths) and a test harness with traces.
  The port is therefore: a C++ library of our own with Visual C++ 5.0's
  layouts, an ELF link, and one new implementation of `interfaces/host.h`.
- **Compiler:** clang, not GCC, for the game code. GCC rejects the fork's
  members with constructors inside anonymous structs (1,775 errors); clang
  takes them with `-fms-extensions -fms-compatibility`. The installed clang
  23.1.8 has a riscv32 target, so the game objects for the badge can come
  from clang and link into the ESP-IDF build. Not tried yet.
- **The exe the decompilation matches:** the Steam `TotalA.exe`, sha256
  `3b9c0fad...84995e`, md5 `8e74a1df...5b20cd`; the installed exe has that
  hash.
- **Licence:** `LICENSE` is MIT for `tools/` only. `src/` "is derived from
  Total Annihilation ... and is not offered under this or any other
  licence". A badge binary contains Cavedog's code. No app repository entry
  under an open licence is possible. The human decides on any publication.
- **Order:** stage A, a Linux host build (`-m32`) with our own C++ library
  and an SDL2 implementation of `interfaces/host.h`; stage B, the x86
  assembly rewritten in C and proved against the original on the host;
  stage C, the badge.
- **Rejected:** TA3D (`da96975`: OpenGL only, 99 GL functions, GLSL, Qt5).
  TA-Reborn (`51439b0`: Rust, wgpu on DX12, Vulkan or Metal, no software
  path). Robot War Engine (OpenGL with GLSL). OpenKingdoms is for Kingdoms,
  GPL-3.0 C on SDL2's GPU renderer; memory not measured; a second project.
- **Data on disk:** 856 MB in `.hpi`, `.ccx`, `.gp3` and `.ufo` files,
  81 MB of MP3 music in `music/` (the Steam build plays these in place of
  CD audio), 105 MB of Smacker movies in `Data/*.zrb`.

- **Target for the game code (2026-12-23):** clang with the Microsoft C++
  ABI in ELF objects: `--target=i686-pc-windows-msvc-elf -mno-sse` on the
  host and `--target=riscv32-unknown-windows-msvc-elf -march=rv32imafc
  -mabi=ilp32f -D_MSC_VER=1100` for the badge. That gives Visual C++'s
  struct, bit-field and virtual-table layouts and its mangled names, which
  the hand-written virtual tables (`src/data/vtables.cpp`) and the alias
  step need. Tested: an i686 object of this kind linked into a normal Linux
  program and ran (static initialiser, virtual call, `sizeof` of a
  bit-field struct 8, as Visual C++); the riscv32 object compiles and the
  ESP toolchain's linker takes it. `-fc++-abi=microsoft` on a Linux or
  bare riscv32 triple is refused by clang, so the triple is the way.
- **Game-side flags:** `-std=gnu++14 -fms-extensions -fms-compatibility
  -fms-compatibility-version=11.00 -fsigned-char -fshort-wchar
  -fno-strict-aliasing -fwrapv -fno-delete-null-pointer-checks -fno-rtti
  -ffp-contract=off -ffunction-sections -fdata-sections -nostdinc
  -nostdinc++`, with only the port's own system headers.
- **Two sides, one boundary:** the game side (the fork's sources, its
  bit-exact library, our C++ library headers) is built for the
  Microsoft-ABI triple. The native side (our C runtime, the host layer,
  SDL2, the C library) is built by the platform's C compiler. Calls
  between them pass only integers, pointers, `double` and variable
  arguments, never a struct by value; a shared struct has no member over
  32 bits (alignment 8 on the game side, 4 on 32-bit x86 native). The
  rules are in `components/totala/port/ta_port.h`. The x86 native side is
  built with `-mstackrealign`: game code keeps the stack aligned to 4 only.
  On x86 the game side is built with `-mrtd` (stdcall by default, the
  fork's `/Gz`), so every declaration that crosses says `__cdecl`.
- **C runtime names:** a wrapped function is declared on the game side
  with an assembler label `tacrt_<name>` and implemented natively; plain
  memory and string functions (`tools/host/libc_names.txt`) link straight
  to the platform's libc.
- **Link (2026-12-23):** `tools/host/elf_link.py` loads the fork's
  `tools/aliases.py` as a module, feeds it ELF objects through an adapter
  (`tools/host/elfobj.py`, names in COFF spelling) and writes its decisions
  with `llvm-objcopy`: renames of undefined spellings, statics made global,
  symbols for interior names and for the 23 assembly entry points (placed
  by disassembling the original exe, as the fork does; needs `capstone`
  and `pefile` in `host/build/venv`), duplicates made undefined. Static
  initialisers: all `.init_array` sections are removed; the ones the
  original ran go into `ta_game_init_table`, which `main()` runs. Dead
  code leaves through `--gc-sections`.
- **Build:** `tools/host/gen_build.py` writes `host/build/pc/build.ninja`.
- **Left out by stubs of our own:** the WebAssembly module runtime
  (`port/rt/game/ta_modules_native.cpp` answers as `-modules=native`), the
  movie decoder (`ta_smack_stub.cpp`; the path layer hides `*.zrb` unless
  `TA_MOVIES=1`, because the game plays a movie whenever the file exists).
- **Layout of the port:** `components/totala/crt/` (C headers for the game
  side and their native implementation, every non-trivial function under a
  `tacrt_` name), `components/totala/libcxx5/` (C++ library with Visual
  C++ 5.0's names and layouts), `components/totala/port/host_common/` and
  `port/host_sdl/` (`interfaces/host.h` for the PC; `port/host_tanmatsu/`
  later), `components/totala/port/rt/` and `host/` (start-up, static
  initialisers, compiler helpers, stubs, the link and the alias step).
- **Left out at first:** network play (33 `host_net_*` stubs), movies (the
  15 Smacker symbols as stubs), music (the host reported no disc; build 2 has
  a player), the WebAssembly modules (`-modules=native`).
- **Memory, open:** the fork commits a 32 MiB simulation block before the
  window opens (`host_mem_commit`), and 32 MiB is the least its code
  takes. The badge has about 28 MB of PSRAM free. Measure the block's real
  high-water mark on the host, then patch the constant at configure time.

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

- Baseline of `tools/host/syntax_probe.sh` (all files, no shim): 83 of 277
  pass; 138 stop at `windows.h`.
- Host tools: `g++ -m32` links C++; clang 23.1.8 compiles Microsoft-style
  `__asm` blocks with `-m32 -fasm-blocks -fms-extensions`, so the host
  build can keep the original assembly as the reference for the C
  rewrites. A 32-bit `libSDL2-2.0.so.0` and the SDL2 headers are installed:
  the host backend can use SDL2 for window, sound and input.
- Fork, `tools/host/syntax_probe.sh`, no stand-in headers: clang i386 in
  Microsoft mode passes 43 of 218 files; GCC passes 36. The clang failures
  are libstdc++ in Microsoft mode (`char16_t`), CRT names (`_strcmpi`,
  `_hypot`, `_itoa`, `_snprintf`, `io.h`) and one bit-field size assertion
  (`sizeof(UiOptionFlags) == 2`), not the game code.
- Scout reports (2026-12-23) are in `reports/` (git-ignored). On upstream:
  display-input, memory-files, audio, dialect-stl, game-layer, assembly. On
  the fork: fork-host, fork-build. Sibling and scaffold readers wait until
  the host build runs.
- Fork under the Microsoft-ABI ELF target, system headers only from the
  fork's own `wasm/include` (14 headers, 211 lines): 105 of 218 files pass
  for i686 and 104 for riscv32 (the two more are the x86 assembly files).
  Missing: `windows.h` (15, the host layer), `memory.h`, `<string>`,
  `float.h`, `<list>`, `<map>`, `stdarg.h`, `setjmp.h`, `time.h`, and CRT
  functions (`abs`, `strcat`, `sscanf`, `strstr`, `printf`, `strtok`, ...).
- From the fork-build report: 516 declarations of 231 names disagree with
  their definition, in 84 files; the fork's link repairs them by address.
  An ELF link needs the same for at least 181 functions, plus 54 virtual
  table placeholders, 63 interior globals, about 31 generated zero
  globals, 7 statics and 23 assembly entry points. Static initialisers
  are filtered: 9 files keep theirs, 6 functions are added, 5 files lose
  theirs, 2 run first.
- From the assembly report: hand-written x86 is two files, `blit.cpp` (28
  routines, 21 needed) and the fixed-point maths (10 routines, 5 needed).
  No self-modifying code, MMX or jump tables.
- From the audio report: the game does not mix. It needs up to 8 voices
  (cap 32) and one stream; effects are 11025 Hz 8-bit mono; music is CD
  tracks 2 to 17, as `music/N.mp3` in the Steam build.

### First play on the PC (2026-12-23)

- The PC build links and runs: main menu, skirmish setup, a skirmish on
  Canal Crossing. Checked in headless screenshots: the commander walks, a
  wind generator is built, the economy counts, fog of war follows. No human
  has played it yet, and sound was not listened to.
- ELF linkers read `@` in a symbol as a version and silently merge C++
  overloads; `elf_link.py` turns `@` into `.` in every object.
- RISC-V code, compile only, 195 of 197 files (no harness, no blit.cpp):
  1,561,918 bytes at -O2, 1,356,251 at -Os. The app limit is 3200K.
  `bx_sincos_table` adds 1,310,720 bytes of constants.
- Memory in that skirmish at 13 s: game heap about 21 MB (29.8 MB live less
  about 8 MB that only the PC build uses), of it about 13 MB files loaded
  from the archives and 3.5 MB the map. Another mapping, probably the
  simulation block, has 9.3 MB touched. With globals and framebuffers that
  is roughly 35 MB against 28 MB on the badge: 7 MB or more must go. A
  small map and few units; larger battles need more. Not yet broken down
  by file. Tool: `tools/host/memtrace/`.

- **Where the memory goes (skirmish, Canal Crossing, 2026-12-23; gdb
  dprintf on the loaders):**
  - The match start loads 553 `.3DO` models and 278 `.COB` scripts: every
    unit type and its wreck, of both sides, not only units in play. The
    heap blocks loaded this way total about 7 MB. 24 small wreck models are
    loaded 3 to 13 times each. Candidates: load a model at first use, share
    the repeats.
  - Simulation block: 12,032 KiB touched of 32,768 committed. Largest:
    "AISearch region" 6,063,496 bytes in 2 allocations, "PLOT MEMORY"
    3,688,464 (map size x 13 bytes), "SIM RADAR" 2,097,168 (a fixed 2 MiB
    arena of the fork, `sim_radar.h:6`), "UNIT MEMORY" 700,280 (250 units).
  - The map file itself: 3.5 MB, one block.

- **Edits to the fork (2026-12-23):** `tools/host/overlay.py` copies the
  fork's sources to `host/build/pc/fork` and applies exact find-and-replace
  edits; the build compiles that copy. The submodule stays untouched.
- **First saving: one copy of each feature model**
  (`port/rt/game/ta_model_share.cpp`). Model loads at match start 677 to
  553, 4,436 to 3,162 KB; live heap 29.86 to 28.60 MB. Checked: match,
  surrender, menu, second match: 379 gets, 379 frees, 379 gets.
- **Heap by kind, from the registration calls:** models 4.4 MB before
  sharing (547 distinct files, 3.1 MB, of it 1.0 MB wrecks), scripts
  1.3 MB, GAF picture files 5.8 MB in 38 blocks (largest 0.9 MB). The
  pictures are now the largest group, so load at first use matters there
  too.
- After surrendering from the paused in-game menu, the next match started with
  PAUSED on screen. Fixed for build 2 (below). By its code the original does
  this too.
- **Second saving: models load at first use** (same file, handles in the
  game's tables). Live heap 28.60 to 25.35 MB. A 55 s match loaded 6 models:
  both commanders, four buildings and wrecks (`4x4a` in the middle of the
  match). Each unit model is still read once at match start, for its height.
- **Third saving: radar buffer 2 MB to 512 KB** (`sim_radar.h`). Largest
  request seen 70,944 bytes. Not tried on the largest maps. Simulation block
  touched: 12,032 to 10,496 KiB.
- Correction: "AISearch region" is 3.0 MB, not 6: the gdb log counted it at
  two breakpoints. The same holds for "Economy" and "LosRadar region".
- **Picture cache:** the game sizes it from the memory the host reports
  (`InitUnitPictureCache`). `TA_MEM_MB=15` halves it: live heap 25.35 to
  24.50 MB. The badge build must report 15 MB; the PC default stays 32.
- **Half the sine table** (`tools/host/halve_sincos.py`): 1,310,720 to
  655,380 bytes. Rotation compared for all 65,536 angles and 8 points: same.
- **Drawing in C (`port/render`, 22 routines):** compared with the assembly
  on generated input (`port/render/test/run.sh`, 0 differences) and on 1.3
  million calls of a real session (14 of the 22 routines were called there).
  Mostly faster than the assembly on the PC; no badge measurement.
- **Simulation test:** `tools/host/sim_test.sh`, about a minute, five matches
  in the fork's test mode, a hash of the state per tick. The reference is
  the build with the original assembly and no memory edits.
- **Scripts and sounds at first use:** about 2.6 MB less heap in the
  skirmish. New risk: SD reads in the middle of a match, not timed yet.
- **Path search pool 65,536 to 16,384 nodes:** most seen about 1,100, on
  Yerrot Mountains with long routes. The simulation test cannot vouch for
  this one: it also passes with 512.
- **Estimate for the badge now, same skirmish:** heap 21.9 MB less about
  7.4 MB of the PC build only = 14.5 MB; simulation block 9.1 MB; game
  globals 2.1 MB; panel buffers 1.5 MB. About 27 MB against 28 MB. Peak
  while loading is about 5 MB higher and does not fit yet.
- **Map size limit needed:** Seven Islands fills the 32 MB simulation block
  and stops with "Out of memory!" (a deliberate division by zero), with the
  unedited build too. The badge must refuse maps that are too large.
- Next for memory: read the map file in parts (load peak), tiles from the
  card (2.9 MB), GAF pixels at first use (3.7 MB): `reports/pictures-memory.md`.
- A test script's first click can come too early on a busy machine (load 22):
  look at the last picture before believing a memory number.
- **SD card (2026-12-23):** the game archives (`*.hpi`, `*.ccx`, `*.gp3`,
  `*.ufo`) are on the human's card in `/sd/totala`, copied with a card
  reader, checksums compared. Not on it: `music/`, `Data/*.zrb`.
- `/tmp` has a user quota: test runs write to `host/build/runs`.

- **If the code is too big (the human, 2026-12-23):** "we can load .so
  files from SD if game code too big" (as tanmatsu-scummvm does with its
  engine plugins). Loaded code sits in PSRAM, which is the scarcer
  resource here, so first choice is all code in the app (flash), with the
  1.3 MB `bx_sincos_table` moved or shrunk. Plugin candidates: parts not
  needed during a battle, such as the menus.

### First whole badge build (2026-12-23), not run on a badge yet

- `make build DEVICE=tanmatsu` builds the game library (`build/ta_game`,
  clang) and the app. `application.bin` is 2,421,568 bytes of 3,276,800.
  Internal RAM: 124,876 bytes static, 316,420 left. PSRAM: 175,176 bytes
  static, and the simulation block of 13 MiB, taken at the start.
- The same library ran on the PC in a RISC-V interpreter
  (`tools/host/rvrun`), with the PC's native side and `TA_MEM_MB=15`: menus,
  Canal Crossing loaded, wind generator built, exit code 0. Most stack used
  by the game's thread: 172,016 bytes; it has 256 KB.
- The badge build always gets `TA_BADGE=1` (`gen_build.py`).
- Packed globals had an alignment of 1 and lay on odd addresses.
  `elf_link.py` raises every data section to 4, as in the original program.
- The game's lock words are in PSRAM. `host_atomic_exchange` changes them
  under a lock in internal RAM.
- Not measured on a badge: misaligned `flw` and `fsw` in packed structures.
  Misaligned integer loads and stores work (tanmatsu-dosbox).
  `tan_float.c` tests them at the start and logs the result. If the processor
  traps, a handler in front of ESP-IDF's does each one byte by byte and the
  game goes on, slower. The heartbeat line counts them.
- After two reviews (2026-12-23): closed archives stay open in `tan_file.c`
  (30 opens on the card up to a battle on the PC, a review counted 435 before);
  `settings.ini` is written 2 s after the last change and at the end, not 78
  times at the first start; with less than 1.5 MB of PSRAM free, sounds that
  are not loaded stay silent and silent ones are freed. `application.bin` is
  now 2,426,128 bytes, static internal RAM about 126.7 KB.
- Build 1: a campaign map that is too large ends the app with a message. Fixed
  for build 2 (below). The power button saves the settings, not the match.

## The badge protocol

Before the first badgelink command: `badge_claim` with
`sd_folders`, install with `appfs_install`, release after.

## Build list

1. 2026-12-23, `fbebaa09...`: first boot, a skirmish played (below).

## Lessons for the skill

- A buffer that is freed and made again after the level is loaded can find no room with
  megabytes free: the loaded level leaves the heap in pieces. Take the memory for the match's
  picture before the load and keep it. Test it with the size of the menus and of the game
  different. Look at the largest free piece, not only at the sum. Source: `ta_screen.cpp`,
  "Saves with little memory" in build 7. Badge: yes (the repaired program loads and plays at the
  larger size), no (the fault, which was made on a PC with the badge's heap). Belongs:
  port-game references, the part on memory.
- To test a save with little memory, take the memory at the moment the program creates the
  file, after its own check has passed (interpose `open`, `fopen` and `rename`), and give it back
  at the rename. Then load the result in the same run: here the save was good each time, and the
  load after it was what failed. Source: `tools/host/army/badgeheap.c`. Badge: no. Belongs:
  port-game references, the part on tests.
- ESP-IDF v6.1.1 can take about 10 KB of internal RAM before the app's own code starts, and
  FATFS's buffers need not be the reason: this port asked for them in PSRAM before and after
  (`CONFIG_FATFS_ALLOC_PREFER_EXTRAM=y`) and lost 10.4 KB all the same. Log the free and the
  least free internal RAM at the start of the app, in the menu and in play, so that two
  versions can be compared step by step, and compare runs with music only with runs with music.
  Source: "Internal RAM, step by step" in build 7. Badge: yes. Belongs: port-game
  references/scaffold/size-and-make.md.
- A program that a build asks for may not be needed at all. This port's release file
  is the same without the original exe, except for the version, the times and the
  checksums (89 bytes). Rebuild an old release and compare it before a text says that
  CI cannot build something. Source: tools/host/gen_build.py (86ed2d2). Badge: no.
  Belongs: port-game references/release.md.
- ESP-IDF v6.1.1's own PPA driver has no longer the fault by which a job that comes in
  while the interrupt ends the last one can stay in the queue: it has a `busy` flag that
  changes under the engine's lock. A project with a repaired copy of v6.0.2's
  `ppa_core.c` can drop that repair and keep only its 8-bit input. Source: v6.1.1
  components/esp_driver_ppa/src/ppa_core.c; 944363d; test_ppa.c runs it in every order
  of two cores. Badge: yes (two runs of three minutes, no stuck job), no (the old fault was
  not provoked). Belongs: port-game references/scaffold/size-and-make.md.
- A new default does not reach a player whose settings file already has the old one,
  and an engine that writes all its settings at the first start gives every player such
  a file. Say in the changelog where to change it. Source: CHANGELOG.md, 0.1.5.
  Badge: no. Belongs: port-game references/release.md.
- A wider picture costs more than its frames: this engine also sizes a cache by the
  picture. Count each allocation that depends on the size, and give the memory checks
  that were tuned at the old size the difference. Source:
  components/totala/port/rt/game/ta_map_load.cpp, LargerPicture() (61f3064). Badge: yes:
  499 KB less at the lowest point, 507 KB by arithmetic. Belongs: port-game references/storage-memory.md.
- To compare two settings by their frame rate, load one saved battle in both runs, with
  a settings folder for each run. A battle made by typed cheat codes is another one in
  each run. The two fights still drift apart, so compare lines with equal numbers of units.
  Source: build 7 below. Badge: yes. Belongs: port-game
  references/playtest.md, "Unattended runs".
- Two crashes that both read "`Illegal instruction` on core 1 in `IDLE1`" have
  different causes. That line only says that an assert fired there: look up the
  stack addresses in the ELF.
  1. Amiga, profiler run: `tlsf_free` from `prvDeleteTCB` in the idle task, so
     the heap was damaged. Same functions and stack layout as its crash on
     leaving (a notify to a freed task, fixed in tanmatsu-amiga e7470d6). It
     only seemed to come a second after the start: the last lines of the log
     had not reached the card.
  2. Heroes II, build 5's first start: `assert(0)` in
     `esp_ipc_isr_release_other_cpu` (ESP-IDF v6.0.2 `esp_ipc_isr.c:141`), from
     `do_switch` (`esp_pm/pm_impl.c`), a change of the processor's clock. Of 84
     ELFs on disk only Heroes II's fits, so it was probably its own crash and
     not another app's. The panel's lock stops these changes, so it must have
     been before the panel started. Why the counter was wrong is not known.
     Any app with `CONFIG_PM_ENABLE` and `CONFIG_PM_DFS_INIT_AUTO` runs this
     code at the start. The launcher and GraceLoader have power management off.
  Source: crash records and ELFs, read on 2026-12-23. Badge: yes (the crashes),
  no (a fix for 2). Belongs: symptoms/3-crash-at-load.md, diagnostics.md.
- `tpk_sdlog`: a task on the other core that logs or calls `tpk_sdlog_sync()`
  during `tpk_sdlog_stop()` can notify the writer after it was deleted. The
  window is small; read in the code, never seen. Suspending the writer in place
  of deleting it closes it. Badge: no. Belongs: tanmatsu-port-kit.

- A matching decompilation can be a port source: its Win32 surface is
  measured exactly by matching the exe's import names (`objdump -p`)
  against the source. Source: this file, "Measured so far". Badge: no.
  Belongs: choosing.md.

## First boot on the badge (2026-12-23)

Build 1 (SHA-256 `fbebaa09...`, 2,426,128 bytes) started at the first try. The human played a skirmish with a USB mouse: "sounds good :-) looks good", "plays good".

From the console, 78 to 119 s after the start:

- 27 to 29 pictures a second on the panel, about 52 frame calls a second, 0 sound underruns.
- Free PSRAM about 7.2 MB, least 6.98 MB. Free internal RAM 298 KB.
- Game stack: 89,932 bytes never used, of 256 KB.
- Colour conversion takes 14 to 17 ms a picture and the copy about 4 ms: the first place to look for more speed.

The whole log (301 s, left through the main menu, exit code 0): the processor does misaligned float loads and stores itself. PSRAM never below 6,634 KB free. The simulation block was written up to 11,945 of 13,312 KB, so only 1.3 MB of it is left on this small map. 17 to 23 s from the start to the first menu picture; about 15 s to load the match, with 22 MB read from the card at about 6 MB/s.

Not looked at yet: large battles, larger maps, the keyboard as a mouse.

## Build 2 (2026-12-23), not run on a badge yet

`application.bin` 2,467,568 bytes of 3,276,800 (build 1: 2,426,128), SHA-256
`bcbeab73...`; copies in `host/build/fb/b3.bin` and `b3.elf`. The first build 2,
`5b6f8b33...` (`b2.bin`), is from before the review and must not be used: see
"After the review". Everything below was measured on the PC, unless it says
otherwise. The aim: a big army must not make the game less stable.

### Memory against build 1

| | build 1 | build 2 |
|---|---|---|
| static internal RAM (code, data, bss) | 126,840 bytes | 129,352 bytes |
| static PSRAM | 175,340 bytes | 175,360 bytes |
| simulation block, taken at the start | 13 MB | 14 MB |
| taken while running, PSRAM | | profiler 128 KB, music 212 KB |
| taken while running, internal RAM | | strips 31 KB, music about 36 KB |

By that sum about 16.7 MB of PSRAM is free at the start (build 1: 17,728 KB)
and about 225 KB of internal RAM in a match (build 1: 298 KB). Check both in
the first log.

### Decisions

- **`-fcheck-new` (`gen_build.py`), the most important fix.** The game's pool
  of 1,000 effects answers 0 from `operator new` when it is full. clang had
  dropped the game's test for that and wrote through the null pointer. A battle
  of 270 units crashed that way on the PC with 1.6 MB free. The disassembly of
  `EmitWhiteSmoke` in the badge's ELF file has the test for 0 now.
- **Simulation block 14 MB, not 15.** With 15 too little heap would be left for
  menus, saves and sounds.
- **Unit limit 100 to 200 a player**, as many as the map leaves room for
  (`ta_skirmish_fits()`); 2 players on Canal Crossing: 160. `UnitLimit` in
  `totala.ini` sets the most.
- **Gates before memory runs out** (`port/rt/game/ta_room.cpp`), because the
  game ends the program when an allocation fails: no new unit below 1.5 MB of
  heap or 256 KB of block, no wreck below 1,280 KB or 128 KB, no new sound below
  1.5 MB, no order at the end of a list below 192 KB of block, no background for
  an in-game screen below 1 MB, no Save Game screen without the save's estimated
  size. While a saved game loads, units and wrecks ask for 384 KB and 64 KB only. The log lines start with `room:`.
- **Maps and missions that do not fit are refused before anything loads**
  (`ta_match_start.cpp`, `ta_map_load.cpp`): a skirmish, a mission, a saved
  game and a restart. The check has two parts, the block and the pictures of
  the map's features. City maps have up to 15 MB of those. The integration
  added the second part for missions: Black Box and Krocark Firebase Complex
  (Battle Tactics) passed the first part only. Of 175 missions 8 are refused:
  Core Contingency Arm 1, 2, 3, 12 and Core 12, the Krogoth Encounter, and
  these two. The skirmish maps refused for their pictures: Steel Jungle,
  Assault on Suburbia, Town & Country, Eastside Westside, Trout Farm.
- **A match no longer starts paused**, except a loaded game, as in the original.
  A saved game brings its unit limit before the units get their memory.
- **Pictures in strips by DMA** (`tan_video.c`): the CPU turns 16 columns into
  internal RAM and the AXI DMA writes them to the panel. PSRAM traffic for a
  whole picture 0.9 MB, was 2.4 MB (arithmetic). Estimated 7 to 10 ms a
  picture, was about 23 ms in busy scenes (build 1's log). The picture's lock
  is held longer: 7 to 10 ms, was 2 to 6. (Off in builds 3 and 4 unless
  `TA_STRIPS=1`; build 5 has no such option and uses the PPA, see there.) Not the
  PPA: two passes and 2.1 MB a picture.
- **Profiler in debug builds** (`tan_profile.c`): `/sd/totala/profile.bin` at a
  normal end, read by `tools/host/profile_report.py` with the ELF file of that
  build. Its buffer was halved to 128 KB in the integration, for the heap in a
  big battle: 41 s at 100 samples a second, then half as many, and so on.
  `TA_PROFILE=0` turns it off.
- **512 KB L2 cache: only `make build CACHE=512`.** It would leave an estimated
  10 to 20 KB of internal RAM. Do not give it to a player.
- **Music** (`port/host_audio/ta_music.c`, minimp3, CC0, pinned): plays
  `/sd/totala/music/2.mp3` to `17.mp3` as the CD tracks. Without the folder the
  game has no disc, as before, and no memory is taken. `TA_MUSIC=0` turns it
  off. The main menu is silent in the original too. Estimated 7 to 12% of
  core 1.

### Measured

- (Before the review, with the unit gate at 1 MB.) Big battles with the badge's heap (`tools/host/army`: `build.sh`, then
  `play.sh`). All ended with exit 0. The heap was 16,448 KB: 16,704 KB less
  256 KB for the profiler, which has 128 KB now. Every unit type of both sides,
  about 60 s, music on:

  | map | most units in the log | least heap free | block written |
  |---|---|---|---|
  | Canal Crossing | 308 | 1,174 KB | 13,812 of 14,336 KB |
  | Sail Away | 257 | 1,285 KB | 13,728 KB |
  | Metal Gridlock | 257 | 2,047 KB | 13,636 KB |
  | Brain Coral | 335 | 2,120 KB | 13,688 KB |
  | Canal Crossing, second match | 302 | 1,313 KB | 13,664 KB |

- Four minutes with a new wave every 4.5 s, 16,576 KB of heap: least 901 KB on
  Canal Crossing, 1,178 on Sail Away, 1,776 on Metal Gridlock. With 16,000 KB:
  units and wrecks were refused, least 740 KB, no crash.
- The PC's heap model is pessimistic: for `b.txt` it gave about 500 KB less
  than build 1's log.
- The badge's own library in `rvrun`: the skirmish with the wind generator, and
  a battle of 272 units for 70 s. Exit 0, 172,304 bytes of stack used of
  256 KB. This run has no heap limit.
- `sim_test.sh`: SIMULATION SAME (5 matches). The tests of render,
  host_common, host_sdl, host_tanmatsu and host_audio pass.

### After the review

Measured on the PC with the badge's sizes and 16,576 KB of heap. The armies come
from cheat codes that make every unit type, which takes more memory than a normal
match.

- **The Save Game screen ended the program in a big battle** on Red Triangle,
  King of the Hill and Fox Holes. The heap shrinks by up to 450 KB more after the
  unit gate closes, and the menu with its screen and a message box take the rest.
  Now the in-game menu asks for the save's room before it opens the screen. If
  there is too little, a line in the message area says so and the menu stays
  open. The message box opens only when its own memory is there. The same runs end
  with exit 0. Least free heap: 887 KB after 25 s of battle, 696 KB after three
  minutes, 676 KB with the Options, Settings, Help and Exit screens, 554 KB with
  two restarts, a save and a load (Fox Holes).
- **Orders with Shift filled the simulation block.** 130 to 165 units with 56 to
  84 orders each ended the program. Now the gate leaves out a queued order below
  192 KB. The same scripts, and one with 110 clicks, end with exit 0.
- **The estimate of a saved game counts the orders** (288 bytes each). With the
  heap cut to just above the estimate the save works, with 318 KB left (about
  3,300 orders) and 258 KB (no queued orders).
- **A saved game that loads goes through `CreateUnit()` too.** With the flat gate
  a match with 248 units came back with 193 on a 14,400 KB heap, without a
  message. Now all 248 come back, with 727 KB left at the least.
- **The unit limit of the settings** is kept when the program starts. A saved
  game loaded before the first skirmish had made its own limit the most for all
  later skirmishes (130 in place of 200).
- **The profiler** took pointers to constant data for callers: both are in the
  address range of flash. It uses the linker's symbols now.

### To look for in the first log

- `pictures go to the panel in strips, by DMA`; then in `pres: panel` the
  pictures a second and `locked`. Wrong strips, a blue flash or sound underruns:
  set `TA_NO_STRIPS=1`.
- `mem (start)` and the least free PSRAM; every `room:` line (`the menu`, `a
  save` and `no save` show the heap at that moment, `no room for one more order`
  the block); `model: cannot
  read`.
- `music: ... gaps` should stay 0.

### Open

- Nothing of build 2 has run on a badge. The speed with 200 to 300 units is
  unknown.
- Memory of a long mission with a big army, and winning a mission and going on
  to the next one.
- A crash leaves no profile.
- A save with thousands of queued orders may be slow on the badge: the game looks
  through all names for each new one. Not measured.

## Build 2 on the badge (2026-12-23)

Build `4a7375b4...` (2,461,856 bytes, power management off), a scripted skirmish
of 108 s on Canal Crossing, twice: exit code 0, the wind generator built, the
badge's own screenshot is right. One music track on the card: the log says it
played with 0 gaps; nobody has listened to it.

- **The strips by DMA bring nothing.** Same script, battle part, 10 s each:
  24.2 and 26.1 pictures/s with them, 25.0 and 29.5 without (`TA_NO_STRIPS=1`).
  A whole picture takes 20 to 28 ms in strips and 19 to 26 ms copied; the
  estimate was 7 to 10. Why is not known: it needs times of the parts (the
  conversion, the DMA, the flip with its cache write-back), measured on the badge.
- Profile of the battle (22 s, 551 samples): `memcmp` in `row_show` 10.2%,
  `memcpy` in `FlipScreen` 8.3%, `memcpy` in `screen_show` more. The picture is
  gone through three times only to hand it over: the first thing to remove.
- PSRAM free in the battle 4.6 to 4.9 MB (build 1: 7.1). The block takes 1 MB
  more, music about 0.2 MB, the profiler 128 KB. The rest was the screenshots:
  after the first one `TA_SHOT_DIR` kept 1.2 MB. Arithmetic from the logs; the
  human's session with the same build and no screenshots had 5.8 MB free.
- Human's second session with build 1 (785 s, "game felt good"): from 28
  pictures/s to 17 as the match grew, least free PSRAM 6,665 KB.

### A big battle with build 2 (2026-12-24, `log10.txt`, `p10.bin`)

Every unit type of both sides on Canal Crossing (`+ARM* 0`, `+COR* 1`), up to
272 units, no music. Exit code 0, least free PSRAM 1,409 KB, internal RAM least
free 281 KB.

- **1.1 pictures/s**, 190 ms for one step of the simulation (392 steps in 77 s,
  480 in 88 s). The game does at most 5 steps for a picture, so it also ran at
  about a sixth of its speed.
- 63% of the samples are the rotation of the models' points
  (`TransformPieces()` down to `bx_RotatePoint2D()`): doubles, in software.
- The picture path is a small part there. With few units it is the largest.

## Build 3 (2026-12-24)

`application.bin` 2,409,360 bytes of 3,276,800, SHA-256 `c0246ec8...`; copies in
`host/build/fb/b6.bin` and `b6.elf`. (`b5.bin`, `986c2c9c...`, is from before the
review: see "After the review of build 3".) Everything below was measured on the PC, unless it says otherwise.

### Decisions

- **The game hands a picture over with one copy** (`ta_frames.c`). There are
  three frames: `FlipScreen()` writes the back frame and `ta_frame_show()` swaps
  pointers. The scan-out keeps the frame that it reads, and the game does not
  wait for it. The compare ends at the first and the last row that differ. The
  last copy stays, because the game relies on the old contents of its surface.
- **The scan-out reads that frame directly.** Its own copy in PSRAM (4 to 7 ms
  a picture on the badge, 300 KB) was there to free the game's lock early, and
  the game does not need that any more. The copy is still used for the windowed
  frame, and its memory goes back when the full-screen display draws again.
  `TA_COPY=1` brings it back for all, `TA_STRIPS=1` the strips (gone in build 5).
  `TA_NO_STRIPS` does nothing now.
- **Points of a model piece are rotated in one loop, with integers**
  (`ta_turn_points()` in `port/rt/ta_fast.h`). The same results bit for bit: when
  the integers are too near to a rounding edge, the original code decides.
  Other rotations, the angle of a vector, the square root, the 80-bit division and
  the arc cosine have integer versions too. `tools/host/maths_test.sh` compares
  them with the originals.
- **Walks over the units skip empty slots** (`port/rt/ta_walk.h`). The pool has
  1,601 slots of 280 bytes, more than the L2 cache.
- **The radar is recorded only in the last step before a picture.** Checked with a
  build that records it in one of four steps: the simulation, the sounds and the
  interface calls of the five matches stay the same, only the radar events are
  fewer.
- **139 functions of the game and the drawing loops are in internal RAM**
  (`tools/host/internal_code.txt`, plus `ta_turn_piece`). `TA_NO_IRAM=1` for
  `gen_build.py` leaves the game's functions in flash.
- **A screenshot gives its memory back**, and takes 340 KB in place of 1.2 MB.
- `components/esp_driver_ppa` is Espressif's driver with a colour table for 8-bit
  pictures, from tanmatsu-redalert (Apache-2.0). Only the benchmark uses it (since
  build 5 the scan-out too).

### Memory against build 2

| | build 2 | build 3 |
|---|---|---|
| static internal RAM | 127,464 bytes | 186,464 bytes |
| taken while running, internal RAM | strips 31 KB | |
| static PSRAM | 175,360 bytes | 184,452 bytes |
| profiler, PSRAM | 128 KB | 192 KB |
| the scan-out's copy, PSRAM | 300 KB | |

By that sum about 229 KB of internal RAM is free in a match without music and
about 193 KB with it.

### Measured

- The big battle above in `rvrun` with its cache model, the badge's own library,
  one step of the simulation with its share of the pictures:

  | | instructions | cycles waited | at 360 MHz |
  |---|---|---|---|
  | build 2 | 52.5 million | 17.4 million | 194 ms (the badge: 190 ms) |
  | build 3 | 5.6 million | 6.3 million | 33 ms |

  The model fits the badge for build 2, but it leaves out the second core and
  most of the native side, and two runs do not have the same units (build 3: 245
  falling to 165 in the counted part). An earlier run with 236 to 215 units: 31 ms.
- `rvrun`, test mode, 600 ticks with 100 and with 20 units a side: trace, sound,
  events and ui files of the libraries of build 2 and 3 are equal.
- `sim_test.sh`: SIMULATION SAME (5 matches). `maths_test.sh`: SAME, 20 million
  rounds. The tests of render, host_common, host_sdl, host_tanmatsu and host_audio
  pass. One check of host_sdl has a time limit (1,050 ms) and failed once, with
  1,078 ms, while all tests ran at the same time.
- With the badge's sizes and 16,496 KB of heap, all exit 0: the scripts `b`, `w`
  and `y` (least free heap 5.7 MB), and three waves of every unit type in 80 s:

  | map | most units in the log | least heap free |
  |---|---|---|
  | Canal Crossing | 305 | 1,349 KB |
  | Sail Away | 247 | 1,087 KB |
  | Metal Gridlock | 247 | 2,197 KB |
  | Brain Coral | 332 | 2,262 KB |

  Also a save with 246 units and its load: 239 KB free at the least while saving,
  and one allocation of 669 KB failed there, but the save was whole (see below why).
  `TA_CHECK_WALK=1` found no unit that a
  walk left out.

### After the review of build 3

- **A change of the picture's size could cost 300 to 375 KB for the rest of the
  run.** `SetFullScreen()` closes the display, wakes the scan-out and sets the display
  up again. A scan-out between those calls took its copy in PSRAM and kept it. It
  concerned matches at 800x480 only, and the picture stayed right. Now there is no
  copy while no display is set up, and a copy that is not needed any more is
  given back. `test_video.c` makes the same calls in the same order: it failed
  before the change and passes after it.
- **The failed allocation in the big save is harmless.** It is the buffer with
  which `AccountBank::SaveAccount()` packs a part of the saved game (seen in gdb). The
  game turns its out-of-memory handler off there, and writes that part unpacked.
- Two functions of the badge app differ from the build before the review:
  `scan_main` and `ta_frames_screen_spare`. The game's library is the same. Run again
  after the change, all good: the test suites, `sim_test.sh`, `maths_test.sh`,
  RELEASE=1, `b` and `w` in `rvrun`, and with the badge's heap `b`, `w`, `y`, the
  big save and the waves on Canal Crossing. Not run again: the other three maps,
  and the big battle in `rvrun`.

### To measure on the badge

1. `TA_BENCH=1` in `ta.cfg`, once: 26 `bench:` lines before the game starts (at
   most 20 s), for each part of the way to the panel, alone and with core 0 busy in
   PSRAM. Look for `WRONG PICTURE`, `not done` and `left out`. If a case hangs,
   start again without it.
2. The same skirmish script with nothing set, with `TA_COPY=1` and with
   `TA_STRIPS=1`. Compare `pres: panel` and `pres: panel parts` (copy, convert,
   DMA, flip).
3. The big battle (`army5.txt`). The new line `time:` says every 10 s how many ms
   went to units, weapons, players, effects, map, things and hand-over, and how
   many steps and pictures there were.
4. `pres: game`: `wait` should be near 0, `compare` small in a battle.
5. `profile.bin` now has core 1 too, by task (`profile_report.py`).
6. `mem` and `alive`: at least 120 KB of internal RAM should stay free.

Look at the radar in a slow battle: it is recorded less often there.

### Open

- Nothing of build 3 has run on a badge. Why a whole picture takes 20 to 28 ms is
  still not known; the benchmark is there to answer that.
- By the model a battle of 230 units still needs about 33 ms a step, and the
  game wants 30 steps a second. Largest parts left: the rotations, `memcpy`,
  waits for PSRAM in the scripts (`CobScript`), `RestorePieceVertices()`. Many
  models are posed again for each question about a piece (`GetSweetSpot()`).
- `host/build/fb/play.cfg` and `auto2.cfg` still set `TA_NO_STRIPS=1`, which does
  nothing now.

## Version 0.1.0 on the badge, armies by script (2026-12-24)

Release 0.1.0 is tag `v0.1.0`; app repository pull request 352, merged. Its
binary is built on the PC: the link step needed the original `TotalA.exe`, so
GitHub Actions could not build it. (Not so any more: see build 7.)

Runs of build 2 with `+ARM* 0` and `+COR* 1` typed by a script, Canal
Crossing, no sound:

| Units | Pictures/s | Ticks/s | Least free PSRAM |
|---|---|---|---|
| 143, no fight | 21 | about 30 (full speed) | 2.6 MB before a save |
| 280 to 230, a fight | 1 | about 5 | 1.4 MB |

- The fight's profile: more than half of all samples are below
  `bx_RotatePoint2D` (the emulated 80-bit maths), called by `TransformPieces`
  through `PoseModel`, mostly for `GetSweetSpot`: where a weapon aims.
- A save of 143 units took 1,993 KB; the check had said 1,735 KB. Corrected.
- (Up to build 3.) A separate settings folder (`TA_HOME`) makes loading very slow on the badge:
  230 to 250 s in place of about 20 s. The index of file names in memory
  (`ta_path.c`) only works when the settings are in the game's folder, as they
  are for every player (build 4 changes that, see there). Time scripts for
  that, and leave 3 s between lines of typing: the game creates 5 units a
  second, and keys typed meanwhile are lost.

## Build 3 on the badge (2026-12-24, `log11.txt`, `log12.txt`, build `b5`)

The same script as the big battle with build 2 (`army5.txt`), no sound:

| | build 2 | build 3 |
|---|---|---|
| 143 units, no fight | about 21 pictures/s (another run) | 30 to 32, 30 steps/s |
| the first minute of the fight, 227 to 166 units | 1.1 pictures/s, 5 steps/s | 4 to 7 pictures/s, 17 to 23 steps/s |
| 150 to 107 units | not reached | 10 to 27 pictures/s, 25 to 30 steps/s |
| least free PSRAM | 1,409 KB | 2,386 KB |
| least free internal RAM | 281 KB | 223 KB |

- The model said 33 ms for one step of the fight. The `time:` lines say 32 to 42 ms
  for the units' part alone, so the model is too kind, by about a half.
- In the fight about 70% of the time is the units' part. `ta_turn_points` is 10%
  of all samples, `memcpy` 17%.
- A whole picture takes 17 to 20 ms on the panel; nearly all of it is the
  conversion, and the flip takes 0.3 ms.
- A saved game with 143 units (209,891 bytes) loaded with all its units, at the
  same tick. It starts paused, as the original does: Fn + P.

## Build 4 (2026-12-24)

`application.bin` 2,420,352 bytes of 3,276,800, SHA-256 `40d7528e...`; copies in
`host/build/fb/b7.bin` and `b7.elf`. Every number below is from the PC, from the
cache model (marked "model") or from the ELF file. The badge's numbers are in "Build 4
on the badge".

### Faults that only the badge had, also in 0.1.0 and 0.1.1

The fork declares some functions in another way than it defines them. On x86 all
arguments are on the stack, so that works. On RISC-V a float has its own registers,
a structure of more than 8 bytes goes by its address, and a `short` or `char` is
trusted to be extended already. `elf_link.py` joined such names without a word.

- **Ballistic weapons decided wrongly whether they can reach a target.**
  `SolveLaunchAngle()` got its least angle as an int and read a float register.
- **The computer player's squads looked for the nearest enemy from a wrong place.**
  `FindNearestEnemyUnit()` got the address of a place and read it as x, y and z.
- `BlockMap::InsertHinted()` returned a pointer that its caller read and that was
  never set. No effect of this one was seen.
- The first two change the game on the badge: battles go another way than in 0.1.1.

Now `overlay.py` corrects these three (reason `CALL`). For a `short` or `char`,
`elf_link.py` puts a few instructions between the caller and the function: 35
spellings, listed in `link/abi.txt`. Any other difference ends the link with a list.
Only names that the link has to join are checked. A call through a pointer of
another type is not.

### The badge does not play exactly as the original

- The PC build uses the x87, as the original does. That keeps more bits in the
  middle of a sum of floats. The badge does not, so the last bits of speeds, energy
  and metal differ, and after some hundred ticks the match does too.
- So `SIMULATION SAME` of `sim_test.sh` says that the PC build has not changed. It
  says nothing about the badge's library.
- **`TA_SSE=1`** (`gen_build.py`) makes a PC build that counts as the badge does.
  The badge's library must be equal to it, and `tools/host/badge_sim_test.sh` tests
  that in `rvrun` in about a minute. Run it after each change of the overlay,
  `port/rt` or `elf_link.py`. The library of 0.1.1 fails it: campaign1 from tick
  429, coast from 337, moon from 225.
- `tools/host/sim/expected_sse.txt` has the whole matches of that PC build
  (`WANT=` of `sim_test.sh`).
- The badge could not play in step with an original PC over a network. The port
  has no network play.

### Decisions

- **Where a weapon aims** (`port/rt/game/ta_sweet_spot.cpp`): only the asked piece
  and the pieces that carry it are turned, and the answer is kept until something
  changes. The model is posed when somebody reads its points. 8 KB of PSRAM.
- **Pass maps** (`ta_pass_cells.cpp`): each cell around something that moved is
  judged once for each move class.
- `hypot` and flat arc cosines with integers (`ta_fast.h`), and the scripts' `Wake()`
  stops after the last thread in use.
- **216 functions of the game are in internal RAM** (139 in build 3). The block of 75
  in `internal_code.txt` gives only about 0.25 ms a step (model): take it out first
  when internal RAM is short.
- **A separate settings folder** (`TA_HOME`) has its own list of names in
  `ta_path.c`, so names that do not exist are no longer asked of the card.
- **One quirk is on** on the badge, `ai.patrol-null-enemy-skip`. Without it the game
  ends when the computer player's scouts find no enemy unit. The PC build stays as
  version 3.1c.
- Checking builds: `TA_CHECK_POSE=1` compares each aim with the original way, and
  now moves the points of a model that is not posed far away, so that a reader that
  forgets to pose it shows. `TA_CHECK_WALK=1` also checks the pass maps.

### Campaign

`tools/host/campaign` plays missions by script (its README). With the badge's sizes
and heap on the PC, 167 of all 175 missions start, play 14 s and save. 8 are refused
as too large. No crash. Not fixed, and why:

- **The save check asks for too little** in 32 of 167 missions, by up to 803 KB. The
  missing part is the buffer that packs a piece of the saved game. Without it the
  game writes that piece unpacked, and those saves loaded. A higher number would
  refuse saves that work. The least free heap in such a save was 340 KB.
- **Eight missions are too large.** Arm's Core Contingency cannot be started at its
  first mission, and neither side's can be finished. They need more memory than there
  is. The refusal comes after Start in the briefing; a mark in the list of missions
  would be a new feature.
- **The two original campaigns end at the main menu without a picture**, because
  the port has no movies. An end screen would be a new feature too.
- A loaded game is paused with empty bars until Pause is pressed. Older PC builds of
  the port do the same. Not looked into.

### Memory against build 3

| | build 3 (`b6`) | build 4 (`b7`) |
|---|---|---|
| code in internal RAM | 133,400 bytes | 139,960 bytes |
| all static internal RAM | | 6.4 KB more |
| static PSRAM | 184,452 bytes | 192,644 bytes |

By that sum the least free internal RAM of the big battle goes from 223 to about
216 KB.

### Measured on the PC

- `sim_test.sh`: SIMULATION SAME (5 matches), the normal and the checking build.
- `badge_sim_test.sh`: BADGE SIMULATION SAME, 1,200 ticks; also once with 3,000 ticks
  (the matches end at 1,700 to 3,000 there). These matches do not save.
- 100 units a side, 600 ticks: trace, sound, events and ui of the badge's library are
  equal to the `TA_SSE=1` build.
- 7 random battles with about 150 units, 1,080 or 1,300 ticks: the PC build before
  and after these corrections and the checking build are equal, with 98 or 120
  pictures each. An eighth did not start in any of them: its map is too large for
  the test's memory. Two of the 7 were also played by the badge's library: same
  trace as `TA_SSE=1`. In one of these, 60 pictures differ by 134 points of the small
  map from the `TA_SSE=1` build. The normal PC build draws those points as the
  badge's library does. Why the third one does not was not looked into.
- A saved game that crashed in the scouts' timer plays on with the quirk.
- The badge's library as shipped, in `rvrun`: the skirmish with the wind generator,
  exit 0, pictures looked at.
- `maths_test.sh`: SAME, 20 million rounds. The tests of host_common, host_sdl, render,
  host_tanmatsu, host_audio, crt and libcxx5 pass.
- Model, 100 units a side, one step, before the corrections above:

  | | build 3 | build 4 |
  |---|---|---|
  | units | 20.2 ms | 9.9 ms |
  | where weapons aim, a part of it | 9.5 ms | 1.1 ms |
  | one picture | 16.4 ms | 16.3 ms |

  The model was too kind by about a half for build 3. The battle itself is another
  one now, so do not compare single moments with older logs.
- Failed questions to the card while a skirmish loads with two folders: 8,435 before,
  2 after (FAT is emulated in that test).

### To measure on the badge

1. `army5.txt` as for `log11.txt`: the `time:` lines. Units took 32 to 42 ms a step in
   the worst part. A guess by the profile's shares is about 24 ms.
2. `mem` and `alive`: the least free internal RAM, about 216 KB expected, also with
   music.
3. Load a match with `TA_HOME=/sd/totala/test`: about 20 s is the hope, 230 to 250 s it
   was. If it is slow, look for `path: cannot read all names`.
4. The campaign, twice, with `badge_play_save.txt` and `badge_load_play.txt`
   (`tools/host/campaign/README.md`).
5. A skirmish against the computer by a human: do artillery and tanks with ballistic
   guns fire at what is in reach, and do the computer's squads attack? The opponent
   may be harder than in 0.1.1.

## Build 4 on the badge (2026-12-24, `log13.txt`, `p13.bin`, build `b7`)

The big battle again (`army7.txt`: the same steps as `army5.txt`, 250 s earlier),
no sound, exit code 0. It is another battle than with build 3, because the weapons
and the computer player now work as they should.

| | build 3 | build 4 |
|---|---|---|
| about 140 units, no fight | 32 to 34 pictures/s | 34 to 36 |
| the fight, more than 200 units | 4 to 7 pictures/s, 17 to 23 steps/s | 7 to 9 pictures/s, 30 steps/s (25 in the 10 s in which the enemy's units were made) |
| 146 to 149 units | 10 pictures/s, 25 steps/s (151 units) | 19 to 22 pictures/s, 30 steps/s |
| about 110 units | 26 to 28 pictures/s | 28 to 31 |
| units part of a step with 206 to 239 units | 29 to 42 ms | 16 to 17 ms |
| least free PSRAM, heartbeat lines | 2,405 KB | 2,330 KB |
| least free internal RAM | 223 KB | 216 KB |

- With a separate settings folder the menu was there within 12 s and the match loaded in
  about 18 s (it took 210 to 250 s). Scripts do not need the long waits any more.
- The profile of the fight is flat now: `memcpy` 10%, nothing else above 3%.

The campaign (`log14.txt`): the first Arm mission with `badge_play_save.txt`, build `b7`.
Full speed, 38 to 53 pictures/s, least free PSRAM 6,100 KB, a save of 31,322 bytes, exit
code 0. Then `badge_load_play.txt` with the release file of 0.1.2 (`353d8754...`): the
save loads, Pause starts it and the units go on. Pictures of both were looked at.

`badge_sim_test.sh` needs an `rvrun` folder made from the library with `TA_HARNESS=1`.
With the ordinary library the game waits in its menu until the time limit, and the
test says DIFFERS with exit code 124 and no trace.

## Build 5 (2026-12-24)

`application.bin` 2,422,640 bytes of 3,276,800 (with `TA_CHECK`). This part was written
before the first run on the badge; the results are in "Build 5 on the badge".

### The benchmark on the badge (`TA_BENCH=1`, `log15-bench.txt`)

A whole picture of 800x480, median. "Busy" is while the other core copies blocks in
PSRAM. Both cores share the first data cache, so loops of the CPU get about 3 times
slower then. The PPA does not.

| | alone | busy |
|---|---|---|
| direct: `tan_convert()` into the panel's memory (builds 3 and 4) | 12.9 ms | 45.1 ms |
| the CPU turns 8-bit strips of 64 columns in internal RAM, the PPA colours them | 7.9 ms | 20.8 ms |
| the CPU turns 8-bit, PSRAM to PSRAM | 6.7 ms | 19.0 ms |
| the PPA colours that | 7.6 ms | 8.3 ms |
| 16-bit strips by DMA, 64 columns | 10.0 ms | 44.1 ms |
| 16-bit strips by DMA, 16 columns (`TA_STRIPS=1`) | 12.6 ms | 53.3 ms |

In a battle the direct way took 17 to 20 ms a picture.

### Decisions

- **The CPU turns strips, the PPA colours them** (`tan_ppa.c`): the default for pictures
  480 high. Other sizes, changes of few rows, no memory or no PPA: the direct way.
- **Strips of 32 columns, not 64**: 30 KB in place of 60. With music, 64 would leave
  about 120 KB of internal RAM, which is the limit. Only 64 was measured for the PPA.
  For the strips by DMA 32 columns in place of 64 cost 1.0 ms more alone (10,981
  against 10,022 us) and 3.5 ms more busy (47,609 against 44,132 us): 80 and 290 us for
  each of the 12 jobs more. If the PPA's jobs cost the same, a picture takes about 9 ms
  alone and 24 ms busy.
- **A repair in the PPA's driver** (`ppa_core.c`, `ppa_transaction_done_cb()`). The PPA's
  interrupt is on core 0, the game's: the panel's driver is the first to take the 2D-DMA,
  in `app_main()`. The scan task gives its jobs on core 1. In ESP-IDF v6.0.2 a job that
  came in while the interrupt ended the last one could stay in the queue, and nobody
  started it: no answer for 100 ms, or two strips in the wrong order. Now the interrupt
  frees the engine under the same lock under which it sees the empty queue. Found by
  reading, not seen on a badge.
- **The game's core gets the PPA's interrupts**: 25 for a whole picture, and each one also
  starts the next job if that waits already. The old strips had theirs on the scan task's
  core. The time is not measured, and it is not in `pres: panel parts`.
- **The PPA's table is loaded only when the palette changed.** The driver loaded it at
  every job: 512 register writes, at most 28 us on the idle badge (13 jobs took 0.33 ms
  longer than one), so at most 0.7 ms for a picture of 25 jobs. Now it loads after `ppa_blend_set_l8_clut()` only. Whether the
  table survives the engine's reset before each job is not in the register headers, so
  the driver reads four entries of each input back and loads again if they differ.
- **Parts of a picture**: columns go in fours, rows in 32s. Two rows of the panel are
  15 cache lines of 128 bytes, and jobs start on an even row, so the lines beside a
  job are not dropped.
- `TAN_FEW_ROWS` is 64, was 96. A guess: by arithmetic both ways cost the same at 70
  rows if a job costs 28 us, and at 145 to 200 if it costs as much as with the DMA.
- **The picture's lock** is released when the last strip is turned. The wait for the
  last jobs comes after it.
- **The windowed frame** goes this way too, without its copy, when it is 480 high. The
  game waits for the turn then, not for the copy.
- **When the PPA refuses a job or does not answer in 100 ms**, the log says so once, the
  part of a picture is not shown, and the CPU does everything from there on. Without
  an answer the strips and that panel buffer are left alone. One buffer is left, so
  pictures can tear.
- **Options**: `TA_DIRECT=1` is the old way, `TA_COPY=1` the copy (no PPA either).
  `TA_CHECK=1` (not in the release build) compares every 8th
  picture in the panel's memory, read without the cache, with the game's picture.
  `TA_STRIPS` is gone: slower than this in every measurement. The benchmark keeps
  those cases.

### Internal RAM against build 4

| | build 4 | build 5 |
|---|---|---|
| code in internal RAM | 139,960 bytes | 140,278 bytes |
| static data | 53,080 bytes | 54,160 bytes |
| strips, taken at the start | | 30,720 bytes |
| the PPA's driver, taken at the start | | 2 to 3 KB, estimated |

By that sum the least free internal RAM of the big battle goes from 216 to about
182 KB, and to about 146 KB with music.

### Tested on the PC

`host_tanmatsu/test/run.sh` passes: whole and partial pictures against the rule, palette
changes, ways mixed on the same buffer, a refused job, no answer and then a very late
one, no PPA, no memory. The release build has the same code; nothing in it needs
`tan_bench.c`. The repair in the PPA's driver has a test of its own, `test_ppa.c`: the real
functions, in every order that two cores can run them. The table that is loaded only once
has no test on the PC.

### Build 5 on the badge

`log16-bench.txt`, `log17.txt` (battle, no music), `log18-music.txt` (the same with music
at volume 0), all in `host/build/fb`. All runs ended with code 0.

| | build 4 | build 5 |
|---|---|---|
| benchmark, whole picture 800x480, alone / busy | 12.9 / 45.2 ms | 7.9 / 23.4 ms |
| the menu | about 15 ms a picture | about 9 ms, 58 pictures/s |
| 140 units, no fight: a large picture on the panel | 17.2 ms | 11.8 ms |
| the fight: a large picture on the panel | 19 to 21 ms | 12.5 ms |
| pictures/s with 140 units, no fight | 34 to 36 | 36 to 37 |
| pictures/s in the fight, about 200 to 240 units | 7 to 8 | 10 to 12 (195 to 215 units) |
| pictures/s in the fight, 120 to 150 units | 19 to 24 | 23 to 28 |
| least free internal RAM | 221,679 bytes | 189,227; with music 152,899 |

- The fight is not the same in each run, so the lines about it compare similar numbers of
  units, not the same moments.
- 64 columns in place of 32: 7.6 / 20.4 ms. Starting a job costs about 125 us of core 1.
- The game's core is the limit now: units, then things, map and the hand-over of the
  picture (5.6 ms a picture: a copy of 4 ms and a comparison of 1.5 to 2.5 ms).
- Music: 3.2 ms for a piece of 26 ms, on core 1. Six gaps in the run, each at one of
  the six screenshots, which keep the card busy for 1.7 s. None at other times.
- `TA_CHECK=1` in the same battle (`log19-check.txt`): 500 pictures compared pixel by
  pixel in the panel's memory, 492 by the PPA and 8 of few rows, none wrong. A
  comparison takes about 0.23 s, so the speeds of that run mean nothing. Not seen by
  it: flicker or tearing on the glass. Nobody has looked at the panel yet.
- The release file of 0.1.3 is 2,248,176 bytes, SHA-256 `02dead73...`.

## Build 6 (2026-12-25), version 0.1.4

Three changes, after the comparison with the Kingdoms port:

- **The map list** (`port/rt/game/ta_map_list.cpp`). The game unpacked and parsed all map
  files, the campaign's too, at each start. Now files without the word "network" are not
  parsed, and the result is kept in `maplist.txt` in the settings folder. Its key has the
  names of the map files, the names and sizes of the archives, and the sizes of loose map
  files. The list is not kept when a file could not be read.
- **Only maps that fit** (`ta_map_listed_fits()`): with two players and 100 units each. 49 of
  the 99 skirmish maps of the Steam edition stay. With more players a listed map can still
  be refused at Start.
- **A save in pieces** (`port/rt/ta_save_bank.h`): each account is written and freed before
  the next is made. It goes to `saving.tmp`, which gets the name of the saved game only when
  it is complete, so a failed save leaves the older one as it was.
- All `.hpi` files are now added at the first start. It was ten at a time, so the first list
  missed the maps in the other three.

On the badge, silent, by script (`log20.txt` to `log23.txt` in `host/build/fb`; all code 0).
`log20` is build `b9`, the others `b10`, which has the corrections from the review:

| | before | now |
|---|---|---|
| map list, first time | about 17 s, in each run | 4.7 to 5.4 s |
| map list, later runs | the same | 0.19 s |

- Canal Crossing: 157 to 171 units, saved, saved again over it, loaded in a new run, and
  saved under another name with 142 units. Least free PSRAM 703 KB in the first of these runs.
- A release build of the same code, before the two corrections below: a battle saved with
  220 units; the file is complete. A release build writes no `log.txt`.
- Not tried on the badge: a full card.

On the PC, with the badge's memory sizes:

- A save of a battle on Brain Coral needs 1,455 KB less at its peak. It works with about 720 KB
  free and failed at 631 KB; the old one needed about 2,200 KB.
- All 175 missions: exit code 0, the same 167 saved as before, no failed request. The least
  free heap of a mission that saves went from 643 to 1,732 KB. This sweep ran before the
  corrections from the review; the save tests and the five recorded matches ran after them.
- The five recorded matches are the same, step by step.
- A file that cannot be made, and a full card: the message appears and the older saved game
  is unchanged.

A second review, of the corrections, found two small faults, both repaired:

- A map whose header could not be read was left out of the kept list for good. Now the list
  is not kept in that case (`ta_map_listed_fits()` returns -1).
- In a match, Enter and Escape did not close the message that a game was not saved. The
  game turns those keys off before it saves; they are turned on again before the message.

The release file of 0.1.4 is 2,252,608 bytes, SHA-256 `95e472de...`, app repository pull
request 361. On the badge it loaded the battle of 220 units, played on, saved and closed.
`metadata/LICENSE` was one line behind the copy in the app repository; now they are the same.

## Build 7 (2026-12-31), version 0.1.5

Run on the badge by a script on 2027-01-01: one saved battle at both sizes, see "Build 7 on
the badge" below. By hand there was only a very short look around at 800x480, before this
version and without a battle. With the figures of the battle 800x480 stays the default.

### Decisions

- **800x480 is the default of a match** (`overlay.py`, reason `WIDE`): the first start and
  both places where Restore Default sets a size. A `settings.ini` with a size keeps it. The
  game writes that file at the first start, so players of older versions keep 640x480 until
  they move the slider (Single, Options, Visuals, Screen Size). No change behind their back:
  the port cannot see whether they chose it.
- **The menus stay at 640x480**: their pictures are that size.
- **The map check counts the larger picture**: 507 KB, by arithmetic from four frames and the
  cache of the units' pictures. The check at Start counts it: at most about 4.1 MB of pictures
  for a map, was 4.6 MB. Of all 275 maps and missions of the Steam edition ten have large
  pictures: three of 780 to 2,220 KB and seven of 9,250 KB and more. So no map or mission is
  refused that was not refused before. The list of maps does not count it, and a kept
  `maplist.txt` stays valid.
- **The other memory checks** (`ta_room.cpp`) look at the free heap at that moment, so they
  need no change: units, wrecks and saves are refused sooner.
- **The frames keep their memory** (`ta_screen.cpp`, `ta_frames_reserve()`): the game's own
  frame and the three of the display get the match's size before the match loads. See "Saves
  with little memory" below.
- **The menu in a match asks for room** (`ta_room.cpp`): 320 KB for the menu and the small
  dialogs of Enter, F1 and TAB, 448 KB for its screens. No room: a line of text.
- **ESP-IDF v6.1.1.** It was small work: a fresh copy of its PPA driver with the 8-bit input
  of this port (load the table once), and the count of the least free internal RAM. The
  repair in `ppa_core.c` of build 5 is gone, because the new driver has none of that fault.
- **Port kit v0.4.2**, and the sound starts at the launcher's volume, read in `app_main()`.
- **`TotalA.exe` is not needed for the build.** The files with labels for its addresses are
  not in the build. Without it, the source of 0.1.4 gives the released file but for 89 bytes:
  version, times, checksums. `TA_EXE` still turns on the check of the start values.

### Sizes

| release build | 0.1.4 | 0.1.5 |
|---|---|---|
| `application.bin` | 2,252,608 bytes | 2,273,840 bytes |
| code in internal RAM (`.iram0.text`) | 133,024 bytes | 134,942 bytes |
| static data in internal RAM (`.dram0`, `.dram1`) | 49,264 bytes | 49,176 bytes |
| static PSRAM | 193,000 bytes | 193,008 bytes |

Another port lost about 11 KB of internal RAM to v6.1.1 while running. With the 1.8 KB
above, the least free internal RAM should be about 176 KB in the big battle and about
140 KB with music (build 5: 189,227 and 152,899 bytes). 120 KB is the limit. By arithmetic;
the badge had 130,607 bytes with music, see "Build 7 on the badge".

### Tested on the PC

With `TA_BADGE=1`, 16,496 KB of heap and pictures looked at:

- First start without `settings.ini`: 800x480 in the file, menus at 640x480.
- The slider: 640x480 is kept after OK, Restore Default brings 800x480 back.
- A skirmish, the first Arm and the first Core mission: bars at the top and bottom to the
  right edge, side panel, minimap, build menu and a building placed, scrolling at all four
  edges.
- In a match: Save, Load, Options with its four pages, Help, Briefing, Exit and its question.
  They open whole and their buttons work. Those in the middle are 80 pixels further to the
  right, so scripts need other clicks (`campaign.py`, `--640` for the old ones).
- A mission won, the next one, a mission lost, the main menu and another mission.
- Saved and loaded at 800; saved at 640 and loaded at 800; saved at 800 and loaded at 640;
  each played on, saved and loaded again.
- The first Arm mission with the same steps: 5,608 KB least free heap at 640, 5,096 KB at
  800, so 512 KB less.
- Three waves of every unit type in 84 s, then a save and a load in the same match. All
  exit 0, all saves and loads complete:

  | map | most units in the log, 640 / 800 | least heap free, 640 | least heap free, 800 |
  |---|---|---|---|
  | Canal Crossing | 296 / 272 | 1,125 KB | 776 KB |
  | Sail Away | 250 / 247 | 762 KB | 995 KB |
  | Metal Gridlock | 250 / 248 | 2,016 KB | 1,506 KB |
  | Brain Coral | 324 / 325 | 1,281 KB | 755 KB |

  The battles differ from run to run. On Canal Crossing at 800 the game refused some units
  while there were 222 to 251, as it should. Failed allocations: one in Canal Crossing at both sizes and one in
  Sail Away at 800, 0.8 to 0.9 MB each, by their size the buffer that packs a save (see "After
  the review of build 3"); the game goes on without it.
- On the badge the least free PSRAM so far was 703 KB, during a save at 640x480 (build 6).
  The same moment at 800x480 would have about 200 KB. That case was made on the PC, see the
  next part. It was not seen on the badge.
- The recorded match `pass` gives the same trace at both sizes: the size does not
  change the simulation.
- `sim_test.sh` with the ordinary PC program: SIMULATION SAME (5 matches). The tests of
  host_common, host_sdl, render, host_tanmatsu and host_audio pass. `maths_test.sh`:
  SAME, 20 million rounds. `badge_sim_test.sh`: BADGE SIMULATION SAME, five matches of 1,200
  ticks with the badge's own library in rvrun.

Not tested: a save in a battle at 800x480 on the badge, the other 173 missions at 800x480, a full card, network
play. The PC scripts now switch on the badge's one quirk: without it a loaded match on Sail
Away ended when the scouts found no enemy, at both sizes, as version 3.1c does.

### Saves with little memory

The battle of 222 units at 800x480 on the PC with the badge's heap: saved, played on, saved
again over the same file with little memory (`BH_SAVE_KB` in `tools/host/army/badgeheap.c`
takes it), loaded in the same match, played on. Then a new start of the program loads the
file. "Least" is the lowest point while the game saved.

| memory taken after the check | least | saved game | then |
|---|---|---|---|
| none | 664 KB | 248 KB, whole | loads, plays on |
| to 980 KB at the start of the save | 318 KB | 695 KB, whole | loads, plays on |
| to 880 KB | 219 KB | 692 KB, whole | loads, plays on |
| to 780 KB | 121 KB | 695 KB, whole | loads, plays on |
| to 730 KB | 70 KB | 689 KB, whole | loads, plays on |

The larger files are not packed: the buffer to pack the units did not fit, and the game
does without it. A save took about 0.7 MB.

With 300, 200, 100 and 50 KB free before Enter in the Save screen, the check refuses each
time (it wants about 0.9 MB), the old file stays as it was and the match goes on. The same
with that memory gone before the menu opens: the menu, or a screen of it, does not open.

Two faults came out of it, both repaired:

- **The game ended when it loaded that save inside the match**: "no room for 384056 bytes",
  with 3.1 MB free. The game freed its frame of 640x480 after the load and asked for one of
  800x480, when the loaded match had left no such piece. It came once in the five runs with
  a save that was not packed. After such a load in another run the largest piece was 360 KB.
  At 640x480 the menus and the match have one size, so the frames were never freed there.
- **The menu ended the game** with 200 KB free or less, and Load Game from it with 300 KB.
  Normal play did not come near that: new units stop at 1.5 MB free, wrecks at 1.3 MB. It was
  so at 640x480 too, by the code.

After the repair all twelve cases end with exit 0, and so do two at 640x480. While a match loads,
the least free heap is 0.1 to 0.3 MB lower than before, because the frames are large already:
1.7 to 2.0 MB with this battle. The line of text of the refused menu was not looked at in a picture:
the picture for the test needs memory too. Not guarded: the build menus at the side, which
the game loads when a unit is selected.

### Build 7 on the badge

2027-01-01, test build `v0.1.4-12-g8431c16`: the saved battle of 222 units on Canal Crossing,
loaded from the menu and left alone for 78 s, once at each size. Played by a script, silent
(volume 0 in the game), music decoded. Both runs ended with code 0, the pictures are right.

| | 640x480 | 800x480 |
|---|---|---|
| pictures a second, each 10 s | 11.1, 15.4, 18.9, 21.4, 21.1, 25.0, 24.3 | 9.9, 12.8, 15.7, 17.2, 17.9, 18.2, 19.2 |
| units in the same lines | 206, 191, 179, 170, 154, 155, 144 | 209, 193, 185, 173, 167, 150, 147 |
| steps a second | 30 | 30 |
| least free PSRAM | 1,983 KB | 1,484 KB |
| least free internal RAM | 130,607 bytes | 130,607 bytes |

The size takes nothing from the internal RAM. No save was made in these runs.

### Internal RAM, step by step

The 176 KB above was for a battle without music. These runs decode music, so the figure to
compare with was 140 KB, and the badge had 9 KB less than that. Against build 5's 152,899
bytes with music it is 22.3 KB less. The steps come from a log of a test build of 0.1.3:

| internal RAM, bytes | 0.1.3 | build 7 | less |
|---|---|---|---|
| free when the game starts (`mem (start)`) | 289,611 | 276,807 | 12,804 |
| free in the menu | 196,643 | 183,139 | 13,504 |
| least, below what is free | 7,172 | 15,992 | 8,820 |

- 2.4 KB of the first line is static code and data. The other 10.4 KB are taken before the
  game starts, so by ESP-IDF v6.1.1, the board's drivers or the port kit. The map does not
  show who takes them. FATFS should not be it: it asked for PSRAM before and after.
- The last line is for a moment only. Two short allocations, 8,820 and 7,172 bytes, now come
  at the same time: once while the saved game was being opened and once at a change of the
  music track. Which code makes the first one is not known.
- Music takes 36.4 KB when the match starts, as before.
- No repair: nothing here is small and sure, and 130 KB is above the limit of 120 KB. The
  release build has 12.7 KB less static code and data in internal RAM than this test build,
  so it should have about 143 KB. By arithmetic. If it gets tight, the first thing to take out is
  the block of 75 functions in `internal_code.txt`.

Still open: the sound at the launcher's volume, by ear.
