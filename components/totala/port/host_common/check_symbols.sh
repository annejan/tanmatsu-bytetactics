#!/bin/sh
# SPDX-License-Identifier: MIT
# Checks which host functions port/host_common defines: each of its 96
# exactly once, none of the presentation layer's 77, and the functions of
# the port's own contracts (ta_port.h, ta_path.h). Run build.sh first.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
out="$root/host/build/sys-scratch"
hosth="$root/components/totala/btm/interfaces/host.h"
tmp=$(mktemp -d "$out/sym.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

# The 96 host functions of this half; the 33 network names come from host.h.
{
cat <<'LIST'
host_atomic_exchange host_command_line
host_crash_report host_crash_install host_crash_set_cleanup
host_debug_helper host_debug_break
host_dir_first host_dir_next host_dir_close host_dir_create host_dir_set_current
host_event_create host_event_set host_event_reset host_event_wait host_event_destroy
host_exit host_fatal
host_file_open_read host_file_create host_file_open_append host_file_read host_file_write
host_file_seek host_file_size host_file_truncate host_file_close host_file_exe_path
host_file_full_path host_file_config_int host_file_config_string
host_image_range host_instance_running
host_lib_open host_lib_symbol host_lib_close
host_log
host_mem_reserve host_mem_commit host_mem_decommit host_mem_reserve_at host_mem_release
host_mem_protect host_mem_alloc host_mem_free host_mem_readable
host_memory_status
host_mutex_create host_mutex_lock host_mutex_unlock host_mutex_destroy
host_setting_get host_setting_set
host_sleep_ms
host_thread_start host_thread_id host_thread_set_priority
host_time_ms host_time_counter
host_user_name host_wall_seconds host_clipboard_text_get
LIST
grep -o 'HOST_CALL host_net_[a-z0-9_]*(' "$hosth" | sed 's/HOST_CALL //; s/(//'
} | tr ' ' '\n' | grep . | sort >"$tmp/want.txt"

# The functions of the contracts.
tr ' ' '\n' <<'LIST' | grep . | sort >"$tmp/want_ta.txt"
ta_sys_init ta_log ta_data_dir ta_home_dir
ta_path_read ta_path_write ta_path_chdir ta_path_getcwd ta_path_full
ta_dir_open ta_dir_next ta_dir_close
LIST

grep -o 'HOST_CALL host_[a-z0-9_]*(' "$hosth" | sed 's/HOST_CALL //; s/(//' | sort >"$tmp/all.txt"
comm -23 "$tmp/all.txt" "$tmp/want.txt" >"$tmp/pres.txt"

objs=""
for f in "$here"/*.c; do
    objs="$objs $out/$(basename "${f%.c}").o"
done
nm --defined-only $objs | awk '$2 ~ /^[TDBRWV]$/ { print $3 }' | sort >"$tmp/defined_all.txt"
grep '^host_' "$tmp/defined_all.txt" >"$tmp/have.txt" || true

fail=0
say() { echo "$1"; fail=1; }
[ "$(wc -l <"$tmp/all.txt")" = 173 ] || say "host.h does not have 173 functions: $(wc -l <"$tmp/all.txt")"
[ "$(wc -l <"$tmp/want.txt")" = 96 ] || say "the list does not have 96 names: $(wc -l <"$tmp/want.txt")"
[ "$(sort -u "$tmp/want.txt" | wc -l)" = 96 ] || say "the list names a function twice"
[ -z "$(comm -23 "$tmp/want.txt" "$tmp/all.txt")" ] || say "not in host.h: $(comm -23 "$tmp/want.txt" "$tmp/all.txt" | tr '\n' ' ')"
missing=$(comm -23 "$tmp/want.txt" "$tmp/have.txt" | tr '\n' ' ')
[ -z "$missing" ] || say "not defined: $missing"
twice=$(uniq -d "$tmp/have.txt" | tr '\n' ' ')
[ -z "$twice" ] || say "defined more than once: $twice"
extra=$(sort -u "$tmp/have.txt" | comm -13 "$tmp/want.txt" - | tr '\n' ' ')
[ -z "$extra" ] || say "defined but not ours: $extra"
theirs=$(sort -u "$tmp/have.txt" | comm -12 "$tmp/pres.txt" - | tr '\n' ' ')
[ -z "$theirs" ] || say "the presentation layer's, defined here: $theirs"
for name in $(cat "$tmp/want_ta.txt"); do
    n=$(grep -c "^$name\$" "$tmp/defined_all.txt" || true)
    [ "$n" = 1 ] || say "$name: defined $n times"
done

echo "host.h: $(wc -l <"$tmp/all.txt") functions; ours: $(wc -l <"$tmp/want.txt"); the presentation layer's: $(wc -l <"$tmp/pres.txt")"
echo "defined here: $(wc -l <"$tmp/have.txt") host_ symbols, $(sort -u "$tmp/have.txt" | wc -l) different"
echo "contract functions (ta_port.h, ta_path.h): $(wc -l <"$tmp/want_ta.txt") checked"
echo "undefined in these files, for the other parts to give:"
nm --undefined-only $objs | awk '{ print $2 }' | sort -u | grep -E '^(host_|ta_|tacrt_)' >"$tmp/undef.txt" || true
comm -23 "$tmp/undef.txt" "$tmp/defined_all.txt" | sed 's/^/  /'
[ $fail = 0 ] && echo "SYMBOLS OK" || echo "SYMBOL CHECK FAILED"
exit $fail
