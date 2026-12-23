#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds and runs test_tan.c on the PC, with the address and undefined behaviour checks.
set -e
here=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
${CC:-cc} -std=gnu11 -O2 -g -Wall -Wextra -fsanitize=address,undefined -o "$out/test_tan" "$here/test_tan.c"
"$out/test_tan"
