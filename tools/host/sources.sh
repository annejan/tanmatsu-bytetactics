#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Print the game sources of the port, one per line, relative to the fork's
# checkout, in the fork's link order (its tools/sources.py --link-order).
# Left out: the Windows host layer (the port has its own) but for guids.cpp,
# which only defines constants that the menus compare; the WebAssembly
# module runtime (the game runs with -modules=native), and fixed_trig.cpp
# (replaced by lib/bitexact, as in the fork's default build), and blit.cpp
# (x86 assembly, replaced by port/render).
# With TA_HARNESS=0 the test harness is left out too (replaced by
# port/rt/game_badge/ta_harness_stub.cpp).
# Added at the end: link/data.cpp, the definitions of the game's globals.

set -eu
root="$(cd "$(dirname "$0")/../.." && pwd)"
drop='^src/host/win32/([^g]|g[^u])|^src/wasm/|^src/util/fixed_trig\.cpp$|^src/graphics/blit\.cpp$'
[ "${TA_HARNESS:-1}" = 0 ] && drop="$drop|^src/harness/"
bt="${BT_DIR:-$root/components/totala/btm}"
python3 -I "$bt/tools/sources.py" --link-order |
    sed "s|^$bt/||" |
    grep -v -E "$drop"
echo link/data.cpp
