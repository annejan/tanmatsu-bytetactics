#!/bin/sh
# SPDX-License-Identifier: MIT
#
# Real X11 keys and a real X11 pointer, in an X server of our own (Xvfb) so
# that nothing reaches the desktop of the person at this machine.
#
#   xvfb_input.sh <test_pres binary> <folder for the output>
#
# Needs Xvfb and xdotool. Exit status 0: all expected events arrived in order;
# 77: a tool is missing, nothing tested.

bin=$1
out=$2
if [ -z "$bin" ] || [ -z "$out" ]; then
    echo "usage: $0 <test_pres binary> <folder>" >&2
    exit 2
fi
command -v Xvfb >/dev/null && command -v xdotool >/dev/null || { echo "xvfb_input: Xvfb or xdotool missing, skipped"; exit 77; }

unset WAYLAND_DISPLAY
display=""
for n in 97 98 99 96; do
    [ -e "/tmp/.X11-unix/X$n" ] || { display=":$n"; break; }
done
[ -n "$display" ] || { echo "xvfb_input: no free display number"; exit 77; }

Xvfb "$display" -screen 0 1600x1200x24 -nolisten tcp >"$out/xvfb.log" 2>&1 &
xvfb=$!
trap 'kill $xvfb 2>/dev/null' EXIT
export DISPLAY="$display"
sleep 1

# TA_KEEP_FOCUS=0: the real focus events of the X server reach the game.
SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=dummy TA_KEEP_FOCUS=0 TA_SCALE=2 "$bin" listen 4500 >"$out/xvfb_input.out" 2>"$out/xvfb_input.log" &
game=$!
sleep 1
id=$(xdotool search --name "PRES test: events" | head -n 1)
if [ -z "$id" ]; then
    echo "xvfb_input: FAILED, no window"
    exit 1
fi
eval "$(xdotool getwindowgeometry --shell "$id")"   # X, Y, WIDTH, HEIGHT
xdotool windowfocus "$id"
sleep 0.2
xdotool mousemove --window "$id" 300 200;   sleep 0.1
xdotool key a;                              sleep 0.1
xdotool key Escape;                         sleep 0.1
xdotool key shift+b;                        sleep 0.1
xdotool type 'Hi 1!';                       sleep 0.1
xdotool key alt+x;                          sleep 0.1
xdotool key ctrl+c;                         sleep 0.1
xdotool key F10 Left Return BackSpace Tab;  sleep 0.1
xdotool click 1;                            sleep 0.1
xdotool click 1;                            sleep 0.7
xdotool click 3;                            sleep 0.1
xdotool mousemove --window "$id" 1279 959;  sleep 0.1
xdotool click 4;                            sleep 0.1
xdotool key w;                              sleep 0.3
eval "$(xdotool getmouselocation --shell | sed 's/^/POINTER_/')"
wait $game

failed=0
# Each pattern must follow the one before it in the output.
rest="$out/xvfb_input.rest"
cp "$out/xvfb_input.out" "$rest"
expect() {
    line=$(grep -n -m 1 -e "$1" "$rest" | cut -d: -f1)
    if [ -z "$line" ]; then
        echo "xvfb_input: missing, or out of order: $1   ($2)"
        failed=1
    else
        tail -n +"$((line + 1))" "$rest" >"$rest.next" && mv "$rest.next" "$rest"
    fi
}
expect 'event 006 a=01'                     "focus"
expect 'event 200 a=00 x=150 y=100'         "pointer at window 300,200 is frame 150,100"
expect 'event 100 a=41'                     "a down"
expect 'event 102 a=61'                     "character a"
expect 'event 101 a=41'                     "a up"
expect 'event 100 a=1b'                     "Escape down"
expect 'event 102 a=1b'                     "character 27"
expect 'event 100 a=10'                     "Shift down"
expect 'event 100 a=42'                     "b down"
expect 'event 102 a=42'                     "character B"
expect 'event 102 a=48'                     "character H"
expect 'event 102 a=69'                     "character i"
expect 'event 102 a=20'                     "space"
expect 'event 102 a=31'                     "character 1"
expect 'event 102 a=21'                     "character !"
expect 'event 104 a=12'                     "Alt is a system key"
expect 'event 104 a=58'                     "x with Alt is a system key"
expect 'event 100 a=11'                     "Ctrl down"
expect 'event 100 a=43'                     "c down"
expect 'event 102 a=03'                     "Ctrl+C is character 3"
expect 'event 104 a=79'                     "F10 is a system key"
expect 'event 100 a=25'                     "left arrow"
expect 'event 102 a=0d'                     "Enter is character 13"
expect 'event 102 a=08'                     "Backspace is character 8"
expect 'event 102 a=09'                     "Tab is character 9"
expect 'event 201 a=00 x=150 y=100 buttons=1' "left button down"
expect 'event 202 a=00 x=150 y=100 buttons=0' "left button up"
expect 'event 203 a=00 x=150 y=100 buttons=1' "second quick press is a double click"
expect 'event 204 a=00 x=150 y=100 buttons=2' "right button down"
expect 'event 205'                          "right button up"
expect 'event 200 a=00 x=639 y=479'         "pointer at the last window pixel"
expect 'event 20a a=78'                     "wheel, one notch away"
expect 'cursor set to 100,50 and read back as 100,50' "host_cursor_set then host_cursor_get"
expect 'event 002'                          "the timed quit"
rm -f "$rest"

# No character for keys with Alt, and one focus event at the start, not three.
if grep -q 'event 102 a=78' "$out/xvfb_input.out"; then
    echo "xvfb_input: Alt+X typed a character"
    failed=1
fi
if [ "$(grep -c 'event 006' "$out/xvfb_input.out")" != 1 ]; then
    echo "xvfb_input: $(grep -c 'event 006' "$out/xvfb_input.out") focus events, wanted 1"
    failed=1
fi
# host_cursor_set moved the X pointer: frame 100,50 at scale 2 is window 201,101.
want_x=$((X + 201))
want_y=$((Y + 101))
if [ "$POINTER_X" != "$want_x" ] || [ "$POINTER_Y" != "$want_y" ]; then
    echo "xvfb_input: the X pointer is at $POINTER_X,$POINTER_Y after host_cursor_set, wanted $want_x,$want_y"
    failed=1
fi

# The message box: host_message() returns when the box is answered, not before.
SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=dummy "$bin" message >"$out/xvfb_message.out" 2>"$out/xvfb_message.log" &
game=$!
sleep 1.5
xdotool key Return
wait $game
open_ms=$(sed -n 's/^message box answered after \([0-9]*\) ms$/\1/p' "$out/xvfb_message.out")
if [ -z "$open_ms" ] || [ "$open_ms" -lt 1000 ]; then
    echo "xvfb_input: the message box stayed open for '$open_ms' ms, wanted 1000 or more (until the Enter key)"
    failed=1
fi

if [ $failed -eq 0 ]; then
    echo "xvfb_input: OK (window ${WIDTH}x${HEIGHT} at $X,$Y; $(grep -c event "$out/xvfb_input.out") events; pointer moved to $POINTER_X,$POINTER_Y; message box open for $open_ms ms)"
else
    echo "xvfb_input: FAILED; see $out/xvfb_input.out"
fi
exit $failed
