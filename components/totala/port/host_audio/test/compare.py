#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare the player's output with ffmpeg's decoding of the same file.

  compare.py <output of test_music, 16-bit stereo> <file.mp3>

ffmpeg leaves out the encoder's delay when the file names it, so the shift
between the two is searched. Exit code 1 when a sample differs by more than 2.
"""
import array
import subprocess
import sys


def samples(raw: bytes) -> array.array:
    a = array.array("h")
    a.frombytes(raw[: len(raw) // 4 * 4])
    return a


ours = samples(open(sys.argv[1], "rb").read())
ref = samples(subprocess.run(["ffmpeg", "-v", "error", "-i", sys.argv[2], "-f", "s16le", "-ar", "44100", "-ac", "2", "-"],
                             check=True, capture_output=True).stdout)
# A loud piece of the reference, looked for in ours.
at = next(i for i in range(44100, len(ref), 2) if abs(ref[i]) > 1000)
piece = ref[at:at + 400]
best = min(range(-6000, 6001), key=lambda s: sum(abs(x - y) for x, y in zip(piece, ours[at + 2 * s:at + 2 * s + 400]))
           if at + 2 * s >= 0 else 1 << 60)
# The first 1024 frames have the volume coming up from nothing.
start = max(1024, 1024 - best)
end = min(len(ref) // 2, len(ours) // 2 - best)
a, b = ref[2 * start:2 * end], ours[2 * (start + best):2 * (end + best)]
worst = differ = total = 0
for x, y in zip(a, b):
    d = abs(x - y)
    if d:
        differ += 1
        total += d * d
        if d > worst:
            worst = d
print(f"{sys.argv[2]}: shift {best} frames, {end - start} of ffmpeg's {len(ref) // 2} frames compared, "
      f"{differ} of {len(a)} samples differ, by {worst} at most")
sys.exit(worst > 2 or end - start < len(ref) // 2 - 4000)
