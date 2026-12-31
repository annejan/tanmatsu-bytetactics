# Changelog

Versions before 0.1.5 are described with their
[releases](https://github.com/annejan/tanmatsu-bytetactics/releases).

## 0.1.5 (not released yet)

- **A match fills the whole screen: 800x480**, was 640x480. This is the new
  default, and what **Restore Default** in the visual options sets. The menus
  stay at 640x480.
- **If you played an older version, you keep 640x480** until you change it, because
  the game wrote that size to its settings at the first start. To change it, with
  no match running: **Single**, **Options**, **Visuals**, move the slider
  **Screen Size** to 800 X 480, then **OK**. The same slider brings 640x480 back.
- A saved game from an older version, made at 640x480, loads at 800x480.
- The larger picture takes about 0.5 MB more memory. In a very large battle the game
  stops making new units a little sooner, and can refuse a save a little sooner,
  with a message.
- Repaired: with the larger picture the game could end when you loaded a saved game
  inside a match, because the memory was in pieces. The match now gets the memory for
  its picture before it loads. Seen on a PC with the badge's amount of memory.
- With almost no memory left, the menu in a match, its screens and the text line of
  Enter ended the game. Now a line of text says that there is not enough memory, and
  the match goes on.
- The sound starts at the volume that is set in the launcher. The volume keys
  still change it in the game.
- Built with ESP-IDF v6.1.1 (was v6.0.2) and tanmatsu-port-kit v0.4.2.
- The build no longer needs the original `TotalA.exe`.

Not measured yet: the number of pictures a second at 800x480. On the badge there was
only a short look around at that size, without a battle, before this version.
Version 0.1.5 itself was tested on a PC only so far.
