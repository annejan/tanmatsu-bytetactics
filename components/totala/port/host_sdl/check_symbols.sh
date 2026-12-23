#!/bin/sh
# SPDX-License-Identifier: MIT
#
# Checks which host_ functions the presentation layer defines: each of its 77
# exactly once, and none that belongs to another writer.
#
#   check_symbols.sh <object files>
#
# Exit status 0 when the list is exact.

if [ $# -eq 0 ]; then
    echo "usage: $0 <object files>" >&2
    exit 2
fi

want=$(mktemp) || exit 2
have=$(mktemp) || exit 2
trap 'rm -f "$want" "$have"' EXIT

cat <<'EOF' | sort >"$want"
host_alert
host_cursor_get
host_cursor_set
host_display_close
host_display_has_back_buffer
host_display_is_open
host_display_mode_list
host_display_mode_set
host_display_screen_size
host_event_next
host_frame_fill
host_frame_is_lost
host_frame_lock
host_frame_pixel_format
host_frame_present
host_frame_present_rect
host_frame_read
host_frame_restore
host_frame_text
host_frame_unlock
host_inject_event
host_key_state
host_media_version_get
host_message
host_mixer_cd_device
host_mixer_get
host_mixer_set
host_mixer_wave_count
host_music_close
host_music_close_cd_player
host_music_current_track
host_music_disc_serial
host_music_find_cd_player
host_music_open
host_music_pause
host_music_play_range
host_music_play_tracks
host_music_playing
host_music_position
host_music_stop
host_music_track_count
host_music_track_is_audio
host_music_track_length
host_music_track_start
host_palette_apply
host_palette_create
host_palette_get
host_palette_set
host_palette_system
host_post_quit
host_pump_events
host_sound_buffer_create
host_sound_buffer_duplicate
host_sound_buffer_free
host_sound_buffer_lock
host_sound_buffer_place
host_sound_buffer_play
host_sound_buffer_position
host_sound_buffer_set_position
host_sound_buffer_set_volume
host_sound_buffer_status
host_sound_buffer_stop
host_sound_buffer_unlock
host_sound_close
host_sound_native
host_sound_open
host_sound_wav_play
host_sound_wav_stop
host_window_client_origin
host_window_close
host_window_has_focus
host_window_open
host_window_place
host_window_post
host_window_raise
host_window_resize
host_window_set_topmost
EOF

# Defined global functions, one name a line, with repeats kept.
nm --defined-only -g "$@" 2>/dev/null | awk '$2 == "T" && $3 ~ /^host_/ { print $3 }' | sort >"$have"

status=0
wanted=$(wc -l <"$want")
defined=$(sort -u "$have" | wc -l)

twice=$(uniq -d "$have")
if [ -n "$twice" ]; then
    echo "defined more than once:"
    echo "$twice" | sed 's/^/    /'
    status=1
fi
missing=$(sort -u "$have" | comm -23 "$want" -)
if [ -n "$missing" ]; then
    echo "missing:"
    echo "$missing" | sed 's/^/    /'
    status=1
fi
extra=$(sort -u "$have" | comm -13 "$want" -)
if [ -n "$extra" ]; then
    echo "not the presentation layer's (another writer's, or not in the list):"
    echo "$extra" | sed 's/^/    /'
    status=1
fi

# What the objects need from the others: host_ functions used but not defined here.
needed=$(nm -u "$@" 2>/dev/null | awk '$1 == "U" && $2 ~ /^(host_|ta_|tacrt_)/ { print $2 }' | sort -u)
mine=$(nm --defined-only -g "$@" 2>/dev/null | awk '$2 ~ /^[TDBR]$/ { print $3 }' | sort -u)
outside=$(echo "$needed" | while read -r name; do
    [ -n "$name" ] && ! echo "$mine" | grep -qx "$name" && echo "$name"
done)

echo "host_ functions: $wanted wanted, $defined defined"
echo "needed from the other writers: $(echo $outside)"
if [ $status -eq 0 ]; then
    echo "symbol check: OK"
else
    echo "symbol check: FAILED"
fi
exit $status
