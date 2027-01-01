# Changelog

Versions before 0.1.5 are described with their
[releases](https://github.com/annejan/tanmatsu-bytetactics/releases).

## 0.1.5 (2027-01-01)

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

In a saved battle that a script played on the badge at both sizes, 800x480 showed 10
pictures a second with 209 units and 18 with 150. At 640x480 it was 11 with 206 units and
25 with 155. The match kept its speed at both. By hand there was only a very short look
around at 800x480, without a battle. Most of the other tests ran on a PC.
