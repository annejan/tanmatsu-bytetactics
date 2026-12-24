#!/bin/bash
# SPDX-License-Identifier: MIT
#
# Put the screenshots of a run (run.sh) in one picture, to look at them.
#
#   tools/host/campaign/sheet.sh <out folder> [pictures in a row, 3] [width of each, 480]
set -eu
montage -label '%t' "$1"/shots/*.ppm -tile "${2:-3}x" -geometry "${3:-480}x+4+4" "$1/sheet.png"
echo "$1/sheet.png"
