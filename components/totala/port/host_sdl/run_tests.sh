#!/bin/sh
# SPDX-License-Identifier: MIT
#
# Builds the presentation layer and its tests for the PC and runs them
# without a screen or a sound card (SDL dummy drivers).
#
#   run_tests.sh            build, symbol check, all tests
#   run_tests.sh real       also two short runs on the real screen and sound card
#
# Everything is written to host/build/pres-scratch/.

here=$(cd "$(dirname "$0")" && pwd)
port=$(cd "$here/.." && pwd)
root=$(cd "$port/../../.." && pwd)
out="$root/host/build/pres-scratch"
mkdir -p "$out" || exit 1

cc="gcc -m32 -std=gnu11 -O2 -mstackrealign -Wall -Wextra -Werror -I/usr/include/SDL2 -D_REENTRANT"
# No 32-bit libSDL2.so link name on this machine: name the library file.
sdl="-L/usr/lib -l:libSDL2-2.0.so.0"

audio="ta_mixer ta_host_sound ta_music ta_mp3"
pres="ta_events ta_frames ta_service sdl_video sdl_input sdl_audio"
objects=""
for name in $audio; do
    $cc -c "$port/host_audio/$name.c" -o "$out/$name.o" || exit 1
    objects="$objects $out/$name.o"
done
for name in $pres; do
    $cc -c "$port/host_sdl/$name.c" -o "$out/$name.o" || exit 1
    objects="$objects $out/$name.o"
done
# test_mixer.c wants the answers without a disc.
$cc -DTA_NO_MUSIC -c "$port/host_audio/ta_music_none.c" -o "$out/ta_music_none.o" || exit 1
echo "built: $audio $pres (no warnings)"

failed=0
"$here/check_symbols.sh" $objects || failed=1

# port/host_audio must stand without SDL, for the badge.
if nm -u "$out/ta_mixer.o" "$out/ta_host_sound.o" "$out/ta_music.o" "$out/ta_mp3.o" "$out/ta_music_none.o" | grep -q "SDL_"; then
    echo "port/host_audio uses SDL: FAILED"
    failed=1
fi
if nm -u "$out/ta_events.o" "$out/ta_frames.o" "$out/ta_service.o" | grep -q "SDL_"; then
    echo "an SDL-free file of port/host_sdl uses SDL: FAILED"
    failed=1
fi

$cc -o "$out/test_mixer" "$here/test/test_mixer.c" "$out/ta_mixer.o" "$out/ta_host_sound.o" "$out/ta_music_none.o" -lpthread -lm || exit 1
$cc -c "$here/test/stand_ins.c" -o "$out/stand_ins.o" || exit 1
$cc -o "$out/test_pres" "$here/test/test_pres.c" "$out/stand_ins.o" $objects $sdl -lpthread -lm || exit 1
$cc -o "$out/test_sdl" "$here/test/test_sdl.c" "$out/stand_ins.o" $objects $sdl -lpthread -lm || exit 1

# ta_frames.c as the badge has it, with four threads. The thread checker has no 32-bit version.
frames="-std=gnu11 -O2 -g -Wall -Wextra -Werror -D_GNU_SOURCE -DESP_PLATFORM $here/test/test_frames.c $here/ta_frames.c -lpthread"
gcc -fsanitize=thread -o "$out/test_frames_thread" $frames || exit 1
gcc -fsanitize=address,undefined -o "$out/test_frames_address" $frames || exit 1

run() {
    # run <name> <longest time in ms> <command...>
    name=$1
    limit=$2
    shift 2
    start=$(date +%s%N)
    "$@" >"$out/$name.out" 2>"$out/$name.log"
    status=$?
    took=$(( ($(date +%s%N) - start) / 1000000 ))
    tail -n 1 "$out/$name.out"
    if [ $status -ne 0 ] || [ $took -gt "$limit" ]; then
        echo "$name: FAILED (exit $status after $took ms, limit $limit ms); see $out/$name.out and .log"
        grep FAIL "$out/$name.out"
        failed=1
    else
        echo "$name: OK ($took ms)"
    fi
}

export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy
unset TA_SCALE TA_FULLSCREEN TA_GRAB TA_KEEP_FOCUS TA_NO_DIALOG TA_SCRIPT TA_SHOT_DIR TA_SHOT_EVERY_MS TA_EXIT_AFTER_MS TA_STATS_EVERY_MS

run frames_thread 60000 "$out/test_frames_thread"
run frames_address 60000 "$out/test_frames_address"
run test_mixer 60000 "$out/test_mixer"
run test_pres_main 20000 timeout 60 "$out/test_pres" main "$out/run-main"
run test_sdl 20000 timeout 60 "$out/test_sdl" "$out"
run test_sdl_fullscreen 20000 timeout 60 "$out/test_sdl" "$out" fullscreen
# A game that quits when asked ends at once; one that does not is ended 3000 ms later;
# one whose main thread hangs, 500 ms after that.
run exit_normal 1500 timeout 20 "$out/test_pres" exit-normal
run exit_ignore 4000 timeout 20 "$out/test_pres" exit-ignore
run exit_blocked 4500 timeout 20 "$out/test_pres" exit-blocked

# Real X11 keys and pointer, in an X server of our own.
"$here/test/xvfb_input.sh" "$out/test_pres" "$out"
status=$?
if [ $status -ne 0 ] && [ $status -ne 77 ]; then
    failed=1
fi
export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy

if [ "$1" = "real" ]; then
    unset SDL_VIDEODRIVER SDL_AUDIODRIVER
    if [ -n "$DISPLAY$WAYLAND_DISPLAY" ]; then
        # A window for two seconds; no sound.
        SDL_AUDIODRIVER=dummy run show_real 6000 timeout 20 "$out/test_pres" show
        grep "presents/s" "$out/show_real.log" | tail -n 2
        # The picture in a real window, read back from SDL's software renderer
        # (after a present, a GPU renderer has nothing defined to read back).
        SDL_AUDIODRIVER=dummy SDL_RENDER_DRIVER=software run scanout_real 20000 timeout 30 "$out/test_sdl" "$out" noinput
        cat "$out/scanout_real.out" | head -n 4
    else
        echo "no DISPLAY or WAYLAND_DISPLAY: real screen not tested"
    fi
    # The sound card for 2.6 seconds with the output volume at 0.
    SDL_VIDEODRIVER=dummy run audio_real 6000 timeout 20 "$out/test_pres" audio
    grep "sound" "$out/audio_real.log" "$out/audio_real.out"
fi

if [ $failed -eq 0 ]; then
    echo "ALL OK"
else
    echo "SOME FAILED"
fi
exit $failed
