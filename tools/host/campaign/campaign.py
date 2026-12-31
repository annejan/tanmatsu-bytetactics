#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Write an input script (TA_SCRIPT) that plays campaign missions from the menus.

  tools/host/campaign/campaign.py [--badge] [--640] <steps> > script.txt

The steps are one string, separated by ';':

  intro      the Intro button of the main menu (a movie in the original)
  mission <arm|core> <campaign> <mission>   from the main menu to the briefing;
             both numbers count from 0 in the game's own lists. Arm: 0 Arm
             Campaign, 1 its Core Contingency, 2 to 5 Battle Tactics long,
             medium, short, very short, 6 EXAMPLE, 7 Krogoth Encounter. Core: 0 to 3
             Battle Tactics, 4 Core Campaign, 5 its Core Contingency
  pages <n>  the next n pages of the briefing
  start      the Start button of the briefing, and the wait for the loading
  play <s>   play so long: units sent to other places, the map looked over
  stroll <s> the same, but the units and the view stay near where they are
  wait <s>   do nothing
  save <name>                from the menu in a match
  load, menuload             the newest saved game, from the menu in a match or
             from the main menu; the match is paused then
  objectives the briefing, looked at in a match
  type <text> a line of chat, for a cheat code
  win, lose  +IWin or +ILose, then a key on the picture, and the end screen
  next       the end screen's Start button: the briefing of the next mission
  endsave <name>   the end screen's Save Game button
  previous   the briefing's Previous button (after a message box: its OK)
  endmenu    the end screen's Main Menu button
  lastmenu   the same button when there is no next mission: it is lower then
  exit       leave the match for the main menu
  pause      the Pause key
  shot       a picture (most steps take their own)
  quit       the game's own end

--badge: the times for the badge: the first click at 20 s, 60 s for the loading
of a mission, at least 3 s between two lines of typing. Without it the PC's.
--640: for matches at 640x480. Without it they are 800x480, the badge's default,
where the screens in the middle of a match are 80 pixels further to the right.
The step "size" sets the size itself.
"""
import sys

MENU = 0x71  # F2
CHAT = 0x0D
PAUSE = 0x13
DOWN = 0x28

OUT: list[tuple[int, str]] = []
NOW = 0
BADGE = False
MIDDLE = 80  # how far right the screens of a match are, against 640x480


def at(line: str, then: int) -> None:
    """A line now; the next one comes `then` ms later."""
    global NOW
    OUT.append((NOW, line))
    NOW += then


def step(pc: int, badge: int) -> int:
    return badge if BADGE else pc


def shot(then: int = 100) -> None:
    at("shot", then)


def click(x: int, y: int, then: int) -> None:
    at(f"click {x} {y}", then)


def key(code: int, then: int) -> None:
    at(f"key {code:02x}", then)


def down(n: int) -> None:
    for _ in range(n):
        key(DOWN, step(200, 800))


def say(text: str) -> None:
    key(CHAT, step(150, 600))
    at(f"text {text}", step(150, 600))
    key(CHAT, step(400, 3000))


def mission(side: str, campaign: int, number: int) -> None:
    global NOW
    NOW = max(NOW, step(2500, 20000))
    click(190, 406, step(2000, 4000))  # Single
    click(507, 145, step(2000, 5000))  # New Campaign
    if side == "core":
        click(505, 263, step(700, 4000))
    else:
        click(260, 263, step(700, 4000))
    click(100, 321, step(400, 3000))   # the first campaign of the list
    down(campaign)
    at("move 320 200", step(300, 1000))
    if number:
        click(100, 399, step(400, 2000))
        down(number)
    shot(step(200, 1000))
    click(550, 445, step(2500, 8000))  # Start: the briefing
    shot()


def play(seconds: int, far: bool = True) -> None:
    """Sends all units somewhere else every 10 s and looks around.

    Not far: they stay in the picture and so does the view. Units that go far
    can win or lose the mission: the first Arm mission, in two minutes.
    """
    global NOW
    end = NOW + seconds * 1000
    # Points on the small map and on the picture; the units go to both in turn.
    places = [(64, 40), (400, 120), (90, 90), (560, 260), (30, 30), (400, 380)]
    if not far:
        places = [(400, 200), (300, 300), (480, 320)]
    turn = 0
    while NOW + 6000 < end:
        at("keydown 11", step(60, 300))  # Ctrl + A: all units
        key(0x41, step(80, 300))
        at("keyup 11", 300)
        click(*places[turn % len(places)], 1500)
        shot(200)
        if far:
            at(f"rclick {15 + turn * 37 % 100} {15 + turn * 53 % 100}", 1500)  # the view goes there
            shot(200)
        turn += 1
        NOW = min(end, NOW + (6000 if seconds > 30 else 1000))
    NOW = max(NOW, end)
    shot()


def menu(y: int, then: int) -> None:
    key(MENU, step(1000, 3000))
    click(60, y, then)


def main() -> None:
    global BADGE, MIDDLE, NOW
    args = sys.argv[1:]
    if args and args[0] == "--badge":
        BADGE = True
        args = args[1:]
    if args and args[0] == "--640":
        MIDDLE = 0
        args = args[1:]
    if len(args) != 1:
        raise SystemExit(__doc__)
    for words in (s.split(None, 1) for s in args[0].split(";") if s.strip()):
        what, rest = words[0], words[1].strip() if len(words) > 1 else ""
        print_note = f"# {what} {rest}".rstrip()
        OUT.append((NOW, print_note))
        if what == "mission":
            side, campaign, number = rest.split()
            mission(side, int(campaign), int(number))
        elif what == "intro":
            NOW = max(NOW, step(2500, 20000))
            click(461, 406, step(1500, 4000))
            shot()
        elif what == "pages":
            for _ in range(int(rest)):
                click(230, 445, step(700, 3000))
                shot()
        elif what == "start":
            click(550, 445, step(4000, 60000))
            shot()
        elif what == "play":
            play(int(rest))
        elif what == "stroll":
            play(int(rest), far=False)
        elif what == "wait":
            NOW += int(rest) * 1000
            shot()
        elif what == "save":
            menu(212, step(1500, 5000))
            save_screen(rest)
            click(60, 439, step(700, 2000))  # Resume
        elif what == "load":
            menu(170, step(1500, 5000))
            load_screen(MIDDLE)
        elif what == "menuload":
            NOW = max(NOW, step(2500, 20000))
            click(190, 406, step(2000, 4000))
            click(507, 270, step(2000, 5000))
            load_screen()
        elif what == "objectives":
            menu(296, step(1500, 4000))
            shot()
            click(541, 312, step(700, 2000))  # OK; Escape does nothing here
            click(60, 439, step(700, 2000))   # Resume
        elif what == "type":
            say(rest)
            shot()
        elif what in ("win", "lose"):
            say("+iwin" if what == "win" else "+ilose")
            NOW += step(2500, 12000)
            shot()
            if what == "win":  # the picture stays until a key
                key(0x20, step(2500, 6000))
            NOW += step(4000, 8000)
            shot()
        elif what == "next":
            click(517, 329, step(2500, 8000))
            shot()
        elif what == "endsave":
            click(517, 382, step(1500, 5000))
            save_screen(rest)
        elif what == "previous":
            click(540, 256, step(700, 3000))  # OK of the box; nothing without it
            click(550, 407, step(2500, 8000))
            shot()
        elif what == "endmenu":
            click(517, 409, step(2000, 6000))
            shot()
        elif what == "lastmenu":
            click(524, 427, step(2000, 6000))
            shot()
        elif what == "exit":
            menu(379, step(1000, 3000))
            click(385 + MIDDLE, 191, step(1000, 3000))  # Exit to Menu
            shot()
            click(306 + MIDDLE, 256, step(3000, 8000))  # Yes: surrender
            NOW += step(3000, 5000)
            shot()
        elif what == "pause":
            key(PAUSE, step(500, 1500))
            shot()
        elif what == "shot":
            shot()
        elif what == "quit":
            at("quit", 0)
        else:
            raise SystemExit(f"campaign.py: unknown step {what}")
    print(f"# campaign.py {'--badge ' if BADGE else ''}{'' if MIDDLE else '--640 '}\"{args[0]}\"")
    for ms, line in OUT:
        print(line if line.startswith("#") else f"{ms} {line}")


def save_screen(name: str) -> None:
    for _ in range(24):              # the field has the name of another save
        key(0x08, step(100, 150))
    at(f"text {name}", step(500, 3000))
    shot()
    key(0x0D, step(2500, 10000))
    shot()


def load_screen(right: int = 0) -> None:
    shot()
    click(485 + right, 366, step(4000, 60000))
    shot()


if __name__ == "__main__":
    main()
