// SPDX-License-Identifier: MIT
//
// The call from the port's main() into the game. Compiled on the game side,
// so the game's own declaration gives the name and the calling convention.

#include "game/main.h"

extern "C" int __cdecl ta_game_entry(char* commandLine)
{
    // 1 is "show the window normally", the last argument of WinMain.
    return GameEntry(nullptr, nullptr, commandLine, 1);
}
