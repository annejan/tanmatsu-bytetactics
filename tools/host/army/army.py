#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Write a scenario for the game's test mode in which two big armies fight.

  tools/host/army/army.py <map> <units per side> <ticks> [x z [spread]] > s.scn

A scenario takes 256 "spawn" lines and 256 "console" lines; a console line with
the name of a unit makes one at the point 640,260 of the map. Each army has
every type of its side in turn, so that all models and scripts are loaded.
Both sides are computer players: they also build and send their squads.
"""
import sys

# Land and air units and some buildings. Ships only where there is water.
ARM = ("ARMZEUS ARMPW ARMROCK ARMHAM ARMWAR ARMJETH ARMFIDO ARMSNIPE ARMMAV ARMSPID ARMFARK ARMFLEA ARMSTUMP ARMFLASH "
       "ARMSAM ARMBULL ARMMART ARMMERL ARMYORK ARMPEEP ARMFIG ARMHAWK ARMTHUND ARMPNIX ARMBRAWL ARMATLAS ARMLLT ARMHLT "
       "ARMRL ARMGUARD ARMLAB ARMVP ARMAP ARMSOLAR ARMFUS ARMRAD ARMAMPH ARMCROC ARMSCAB ARMBRTHA ARMALAB ARMAVP ARMCK ARMCV").split()
CORE = ("CORCAN CORAK CORSTORM CORTHUD CORPYRO CORCRASH CORMORT CORHRK CORSUMO CORROACH CORNECRO CORVOYR CORRAID CORGATOR "
        "CORMIST CORREAP CORGOL CORMART CORVROC CORFINK CORVENG CORVAMP CORSHAD CORHURC CORAPE CORVALK CORLLT CORHLT "
        "CORRL CORPUN CORLAB CORVP CORAP CORSOLAR CORFUS CORRAD CORAMPH CORSEAL CORKROG CORINT CORALAB CORAVP CORCK CORCV").split()


def main() -> None:
    name, units, ticks = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    x0, z0 = (int(sys.argv[4]), int(sys.argv[5])) if len(sys.argv) > 5 else (900, 900)
    step = int(sys.argv[6]) if len(sys.argv) > 6 else 48
    print(f"map {name}\nticks {ticks}\nmapping 0\nline_of_sight 1\ncommander_death 0\ngame_seed 5\ndifficulty 2")
    for p in (0, 1):
        print(f"player{p}.controller ai\nplayer{p}.metal 10000\nplayer{p}.energy 10000")
    console = ["now Film Chris Include Reload Assert"]
    for n in range(2 * units):
        side = n & 1
        types = (ARM, CORE)[side]
        unit = types[(n >> 1) % len(types)]
        tick = 5 + n
        if n < 256:
            column, row = (n >> 1) % 16, (n >> 1) // 16
            print(f"spawn {tick} {side} {unit} {x0 + column * step} {z0 + row * step + side * 9 * step}")
        else:
            console.append(f"{unit} {side}")
    for i, text in enumerate(console[:256]):
        print(f"console {1 + i if i == 0 else 300 + i} +{text}")


if __name__ == "__main__":
    main()
