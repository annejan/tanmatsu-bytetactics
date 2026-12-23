/* SPDX-License-Identifier: MIT */
/*
 * Start of the program. On the badge host_tanmatsu/tan_main.c calls it, on
 * the thread that becomes the game's.
 *
 * The native side starts first. Then the game's own static initialisers run,
 * from the table that tools/host/elf_link.py made: only the ones the original
 * program ran, in its order. Then the game's entry.
 */
#include <stdlib.h>
#include <string.h>

#include "host.h"
#include "ta_port.h"

/* Ends with a null pointer. From ta_link_gen.S. */
extern void (*const ta_game_init_table[])(void);

/* port/rt/game/ta_entry.cpp */
int ta_game_entry(char *command_line);

#ifdef ESP_PLATFORM
int ta_main(int argc, char **argv);
int ta_main(int argc, char **argv)
#else
int main(int argc, char **argv)
#endif
{
    ta_sys_init(argc, argv);
    tacrt_init();
    ta_pres_init();

    for (int i = 0; ta_game_init_table[i] != NULL; i++)
        ta_game_init_table[i]();

    /* WinMain's command line has no program name. The game writes into it. */
    const char *whole = host_command_line();
    const char *after = *whole == '"' ? strchr(whole + 1, '"') : strchr(whole, ' ');
    char *command_line = strdup(after != NULL ? after + 1 + strspn(after + 1, " ") : "");
    ta_log("start: command line \"%s\"", command_line);
    int code = ta_game_entry(command_line);
    ta_log("the game returned %d", code);
    ta_rt_exit(code);
}
