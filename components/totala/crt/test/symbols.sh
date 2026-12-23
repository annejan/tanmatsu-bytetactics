#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Writes components/totala/crt/test/symbols.txt: every link name that the
# game's C headers can produce. Three kinds:
#   tacrt   a tacrt_ name, defined in components/totala/crt/src
#   libc    a plain name that links to the platform's C library
#   setjmp  the platform's setjmp, called directly
# and checks that every tacrt_ name is defined by the native objects in
# host/build/crt-scratch/obj (run.sh builds them). Returns 1 if not.
set -eu
root="$(cd "$(dirname "$0")/../../../.." && pwd)"
crt="$root/components/totala/crt"
out="$root/host/build/crt-scratch"
list="$crt/test/symbols.txt"

headers=$(find "$crt/include" -name '*.h' | sort)
{
    echo "# SPDX-License-Identifier: MIT"
    echo "# Link names behind components/totala/crt/include. Written by symbols.sh."
    echo "# kind name"
    # shellcheck disable=SC2086
    grep -vh "define _TACRT" $headers | grep -oE '_TACRT\([A-Za-z0-9_]+\)' | sed -E 's/_TACRT\((.*)\)/tacrt tacrt_\1/' | sort -u
    for name in memcpy memmove memset memcmp memchr strlen strcpy strncpy strcat strncat \
                strcmp strncmp strchr strrchr strstr strcspn strspn strpbrk abs labs; do
        echo "libc $name"
    done
    echo "setjmp _setjmp (x86) or setjmp (other CPUs)"
} > "$list"

defined=$(nm "$out"/obj/*.o | awk '$2 == "T" {print $3}' | sort -u)
missing=0
for name in $(awk '$1 == "tacrt" {print $2}' "$list"); do
    if ! grep -qx "$name" <<< "$defined"; then
        echo "symbols: $name is declared in a header and not defined"
        missing=1
    fi
done
echo "symbols: $(grep -c '^tacrt ' "$list") tacrt names, $(grep -c '^libc ' "$list") libc names, written to ${list#"$root"/}"
exit $missing
