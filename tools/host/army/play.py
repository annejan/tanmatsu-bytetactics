#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Write an input script (TA_SCRIPT) that plays a skirmish with two big armies.

  tools/host/army/play.py <units per side> [seconds of battle] > script.txt

The script starts a skirmish from the main menu with the settings that are
there, types the name of a unit as a cheat code for each unit to make, and moves the pointer first, so that they stand apart. Unlike the
test mode this draws pictures and plays sounds, so it shows the real heap.
"""
import sys

from army import ARM, CORE


def main() -> None:
    units = int(sys.argv[1])
    battle = int(sys.argv[2]) if len(sys.argv) > 2 else 60
    ms = 14000
    print("2000 click 190 406\n4000 click 507 187\n6000 click 550 445")

    def say(text: str) -> None:
        nonlocal ms
        print(f"{ms} key 0d\n{ms + 60} text {text}\n{ms + 120} key 0d")
        ms += 200

    for n in range(2 * units):
        side = n & 1
        types = (ARM, CORE)[side]
        i = n >> 1
        print(f"{ms} move {160 + (i % 14) * 32} {60 + (i // 14 % 4) * 40 + side * 190}")
        say(f"+{types[i % len(types)]} {side}")
        if n % 40 == 39:
            print(f"{ms} shot")
    for i in range(battle // 5):
        ms += 5000
        print(f"{ms} shot")
    print(f"{ms + 500} quit")


if __name__ == "__main__":
    main()
