#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds and runs the tests of this folder on the PC, with the address and undefined behaviour checks.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
flags="-std=gnu11 -O2 -g -Wall -Wextra -fsanitize=address,undefined"
${CC:-cc} $flags -o "$out/test_tan" "$here/test_tan.c"
"$out/test_tan"

# The part of the PPA's driver that takes and ends jobs, as it is. Without the address check: it does not know swapcontext().
sed -n '/^bool ppa_recycle_transaction/,/^esp_err_t ppa_set_rgb2gray_formula/p' \
    "$here/../../../../esp_driver_ppa/src/ppa_core.c" | sed '$d' >"$out/ppa_jobs.inc"
${CC:-cc} $flags -fno-sanitize=address -Wno-unused-parameter -I"$out" -o "$out/test_ppa" "$here/test_ppa.c"
"$out/test_ppa"

# tan_video.c, tan_ppa.c and tan_bench.c with a stand-in for the badge: all its headers are badge/badge.h.
for name in bsp/display.h driver/ppa.h esp_async_memcpy.h esp_attr.h esp_cache.h esp_heap_caps.h esp_lcd_mipi_dsi.h esp_timer.h \
    freertos/FreeRTOS.h freertos/semphr.h freertos/task.h pax_fonts.h pax_gfx.h pax_text.h \
    sdkconfig.h tpk_panel_refresh.h tpk_sdlog.h; do
    mkdir -p "$out/include/$(dirname "$name")"
    echo '#include "badge/badge.h"' >"$out/include/$name"
done
# The strips that the failing PPA may still read are left alone on purpose.
export ASAN_OPTIONS=detect_leaks=0
${CC:-cc} $flags -DESP_PLATFORM -DUNCACHED=0 -I"$here" -I"$out/include" -iquote "$here/../../../btm/interfaces" \
    -o "$out/test_video" "$here/test_video.c" "$here/../tan_bench.c" "$here/../tan_ppa.c" \
    "$here/../../host_sdl/ta_frames.c" -lpthread
"$out/test_video"
