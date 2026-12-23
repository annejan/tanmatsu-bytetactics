// SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
//
// Checks a match before it starts, so that a map that is too large for the
// memory of the device brings the player back to a menu. Without the check
// the loading thread can only end the program.
//
// Every match for one player starts in MenuFrame() (game/main_loop.cpp), with
// the map known and nothing loaded yet: a skirmish, a mission, a saved game
// and a restart. ta_match_may_start() is asked there. The skirmish menu and
// the briefing of a mission ask before that, and keep their screen open.
// The edits are in tools/host/overlay.py (MATCH).
//
// Compiled on the game side.

#include <string.h>

#include "files/files_api.h"
#pragma pack(push, 1)
#include "game/game.h"
#pragma pack(pop)
#include "../interfaces/seams.h"
#include "../link/globals.h"
#include "gui/dialogs.h"

void __cdecl operator delete(void* p);
void __cdecl ReturnToMainMenuFrame();
void __stdcall SetCursorMode(int mode);
int __cdecl ta_map_fits_units(const char* path, unsigned int units);
extern "C" void __cdecl host_log(const char* text);

namespace {

char s_tooLarge[] = "This map is too large for this device. Please choose another map or mission.";

// Room for what both sides build in a mission, on top of the units that it
// starts with.
const unsigned int kUnitsToBuild = 100;

bool s_refused;

}

// 1 when the block of memory has room for the chosen mission.
int __cdecl ta_mission_fits(void)
{
    return ta_map_fits_units(g_seams.mission->GetNameSlot(1), g_seams.mission->CountMissionUnits() + kUnitsToBuild);
}

void __cdecl ta_match_too_large(void)
{
    OpenMessageBox(&g_game->gui, s_tooLarge, 0x1e0, 1, 1);
}

// Returns 1 when the match that is about to load may do so. Otherwise it
// drops the match, and the main menu opens in the next frame.
int __cdecl ta_match_may_start(void)
{
    int fits;
    HapiBank* save = (HapiBank*)g_game->pendingSaveStore;
    if (g_seams.mission->GetGameType() == 1) {
        fits = ta_mission_fits();
    } else {
        // The units of a saved game keep their numbers, and those depend on
        // the unit limit of the game that saved it. The original reads that
        // limit only after it has made room for the units.
        if (save != nullptr) {
            save->OpenAccount("summary");
            int limit = save->HasItem("maxunits") ? save->GetIntegerItem("maxunits", 0) : 0;
            if (limit >= 20 && limit <= 500)
                g_game->maxUnits_37eec = (unsigned short)limit;
        }
        fits = ta_map_fits_units(g_seams.mission->GetNameSlot(1),
                                 (unsigned int)g_game->maxUnits_37eec * g_game->numPlayers);
    }
    if (fits)
        return 1;
    host_log("match: the map is too large for the memory, back to the main menu\n");
    if (save != nullptr) {
        save->CloseBank();
        operator delete(save);
        g_game->pendingSaveStore = 0;
    }
    ReturnToMainMenuFrame();
    s_refused = true;
    return 0;
}

// The main menu is open: says why, once.
void __cdecl ta_match_say_refused(void)
{
    if (!s_refused)
        return;
    s_refused = false;
    SetCursorMode(0x13); // the arrow in place of the hourglass
    ta_match_too_large();
}
