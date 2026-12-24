# Campaign tests

Input scripts (`TA_SCRIPT`) that play campaign missions through the menus, on
the PC with the badge's sizes and memory, or on the badge.

```
tools/host/army/build.sh                                  # once: the badge's heap
TA_BADGE=1 TA_OUT=$PWD/host/build/campaign tools/host/gen_build.py
ninja -C host/build/campaign

c=tools/host/campaign; r=host/build/runs/campaign; mkdir -p $r
$c/campaign.py "mission arm 0 0;start;play 60;save first;quit" > $r/one.txt
$c/run.sh $r/one $r/one.txt                               # 16,496 KB of heap
$c/sheet.sh $r/one                                        # one.../sheet.png: look at it
$c/campaign.py "menuload;pause;play 30;quit" > $r/two.txt
HOME_FROM=$r/one $c/run.sh $r/two $r/two.txt              # with the saves of the first run
```

- `campaign.py`: writes a script from steps; its first lines list them all.
- `run.sh`: plays one script. It prints the exit code, the least free heap and
  the failed allocations, and the log lines about memory. `heap.txt` has a line
  a second.
- `sheet.sh`: the screenshots of a run in one picture.
- `sweep.sh`: starts each of the 175 missions, plays 14 s and saves, 35 s each.
  One line for each in `result.txt`, and a `sheet.png`.

An exit code of 0 does not say that the script did what you meant: look at the
sheet. The cheat codes for a won or lost mission need the two settings that
`run.sh` writes.

## On the badge

`badge_play_save.txt`: the first Arm mission, a minute of play, a save with the
name `campone`, the end (201 s). `badge_load_play.txt`: loads the newest save,
presses Pause and plays another minute (161 s). Copy both to `/sd/totala` and
start the app twice, with these lines in `ta.cfg`:

```
TA_SCRIPT=/sd/totala/badge_play_save.txt
TA_SHOT_DIR=/sd/totala/shots
TA_SHOT_EVERY_MS=1000000
```

- Do not set `TA_HOME`: up to build 3 the loading then took minutes instead of
  seconds, and build 4 is not measured yet.
- The list of saves has the newest file first, by the time on the card. With a
  wrong clock another save can be first. The picture at 29 s shows the choice.
- The scripts were made with `campaign.py --badge`; the first line of each has
  its steps. Make them again after a change of the times.
