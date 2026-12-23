/* SPDX-License-Identifier: MIT */
/*
 * Stands in for the game's library (make build STUB=1): checks that the
 * files, the memory block and the clock work, and ends.
 */
#include <stddef.h>

#include "host.h"
#include "ta_port.h"

void (*const ta_game_init_table[])(void) = {NULL};

int ta_game_entry(char *command_line);
int ta_game_entry(char *command_line)
{
    void *file = host_file_open_read("C:\\TA\\totala1.hpi");
    char magic[5] = "";
    void *block = host_mem_reserve(1u << 20);

    ta_log("stub: command line \"%s\", block %p", command_line, block);
    if (file != NULL) {
        host_file_read(file, magic, 4);
        ta_log("stub: totala1.hpi has %d bytes and starts with %s", host_file_size(file), magic);
        host_file_close(file);
    }
    host_mem_release(block);
    host_sleep_ms(3000);
    return 0;
}
