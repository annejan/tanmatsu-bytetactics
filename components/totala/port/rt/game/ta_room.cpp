// SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
//
// Room for one more unit, or one more wreck, in the badge's memory.
//
// The game does not expect an allocation to fail: its handler for that shows
// a message and ends the program. On the badge both the simulation block and
// the heap have a fixed size, and a big army uses them up. So the edits in
// tools/host/overlay.py ask here first, at the two places where a match grows:
//
//   CreateUnit    no room: no unit. It is the answer the game already has for a
//                 player at the unit limit: the builder says that it cannot
//                 create any more units, waits, and tries again.
//   PlaceFeature  no room: no wreck. It is the answer for a place that is taken.
//
// The room asked for is more than one unit takes, because the orders, scripts,
// shots and pictures of the units that exist need memory too.
//
// ta_room_for_unit() also loads the model and the script of the unit's type,
// so a file that cannot be read gives no unit instead of the end of the game.
//
// A saved game that loads makes its units and wrecks in the same way. The room
// asked for is small then: a unit that is refused is missing from the match,
// and the heap gets the saved game's own memory back, 1 MB or more, at the end.
//
// ta_room_for_order() is asked before an order goes to the end of a unit's list
// (the player holds Shift). A large army with many such orders fills the block.
// No room: the order is left out. The orders that the game makes itself, and
// those that replace the list of a unit, do not ask.
//
// ta_room_for_menu() is asked before the in-game menu opens or one of the small
// dialogs of the keys (Enter, F1, TAB), and
// ta_room_for_screen() before one of its screens does, except Save Game. The
// sounds that do not play are freed first: the player must be able to open the
// menu. No room even so: a line of text, and the match goes on. The game ended
// there before.
//
// ta_room_for_save_screen() is asked before the Save Game screen opens, and
// ta_room_for_save() before the match is saved. The game builds the units of a
// saved game in the heap before it writes them, 0.7 MB for 230 units and more
// with many orders. No room: a line of text, and the match goes on. A message box needs memory itself, so it
// opens only when that is there.
//
// ta_room_for_picture() is asked before a screen of the in-game menu loads its
// background, 700 KB for a moment. No room: the screen opens without it. The
// rest of the screen takes memory too, so 1 MB must be free.
//
// Runs where the simulation runs: the loading thread, then the main thread.
// Compiled on the game side.

#include <stdio.h>
#include <string.h>

#include "../../interfaces/host.h"
#include "state/block.h"
#include "util/engine_services.h"
#pragma pack(push, 1)
#include "game/game.h"
#include "units/unit_def.h"
#include "units/unit.h"
#include "orders/order.h"
#pragma pack(pop)
#include "link/globals.h"
#include "gui/dialogs.h"

void* __cdecl ta_model_use(void*);
void* __cdecl ta_script_use(void*);
void __cdecl ta_sound_free_silent(void); // ta_sound_late.cpp
void __cdecl SimBlockRoom(unsigned int* inUse, unsigned int* largest); // state/block.cpp, added by overlay.py
void __stdcall AddMessage(char* text, unsigned char key, unsigned short value, char last); // network/net_chat.cpp
extern "C" unsigned int __cdecl tacrt_heap_free(void);
extern "C" int __cdecl tacrt_heap_has(unsigned int bytes);

namespace {

const unsigned int kBlockForUnit = 256u << 10;
const unsigned int kBlockForWreck = 128u << 10;
const unsigned int kBlockForOrder = 192u << 10;
// The heap still shrinks when no more units come: by 450 KB in a battle on Fox
// Holes. The in-game menu and one of its screens take up to 660 KB after that.
const unsigned int kHeapForUnit = 1536u << 10;
const unsigned int kHeapForWreck = 1280u << 10;
const unsigned int kBlockForLoad = 64u << 10;
const unsigned int kHeapForLoad = 384u << 10;
const unsigned int kHeapInOnePiece = 192u << 10;
const int kLogEvery = 25;

// A saved game is made one account at a time (ta_save_bank.h). It takes as much
// as its largest one: the units, a record of each with its orders and script, or
// the metal of the map, a byte a cell in one piece. The rest is for the small
// accounts, the names and what the allocator adds. Measured on the PC with the
// badge's allocator, 230 units on Brain Coral (409,600 cells): the save worked
// with 719 KB free and failed with 631 KB, where this sum says 946 KB. When all
// accounts were made first, it took 2,200 KB.
// The buffers to pack an account are not in the sum: 2.2 times its size more.
// The game does without them when they do not fit, and writes the account
// unpacked. Such saved games load well.
const unsigned int kSaveForUnit = 3u << 10;
const unsigned int kSaveForOrder = 288;
const unsigned int kSaveForRest = 256u << 10;

// A screen without its background, and a message box: pieces of 101 and 208 KB.
const unsigned int kHeapForScreen = 448u << 10;
const unsigned int kPieceForScreen = 224u << 10;

// The in-game menu took 172 KB, and its screen to leave the match opens on it.
const unsigned int kHeapForMenu = 320u << 10;
const unsigned int kPieceForMenu = 128u << 10;

const unsigned int kHeapForPicture = 1024u << 10;

char s_noSave[] = "There is not enough free memory to save this game now. Try again when there are fewer units.";
char s_noSaveLine[] = "Not enough free memory to save. Try with fewer units."; // 63 characters at most

char s_noScreenLine[] = "Not enough free memory for this. Try with fewer units.";

char s_notSaved[] = "The game could not be saved. Is the memory card full?";
char s_notSavedLine[] = "Not saved. Is the memory card full?";

// What the background of the next screen must leave free, above its own room.
unsigned int s_keep;

int s_refused;

bool Room(unsigned int block, unsigned int heap)
{
    unsigned int used, largest;
    if (g_game->pendingSaveStore != 0)
        block = kBlockForLoad, heap = kHeapForLoad;
    SimBlockRoom(&used, &largest);
    return largest >= block && tacrt_heap_free() >= heap && tacrt_heap_has(kHeapInOnePiece);
}

void Log(const char* what)
{
    unsigned int used, largest;
    int units = 0;
    char line[200];
    SimBlockRoom(&used, &largest);
    for (int i = 0; i < 10; i++)
        units += g_game->players[i].unitCount;
    sprintf(line, "room: %s: tick %d, %d units; block %u KB used, largest free part %u KB; heap %u KB free\n", what,
            (int)g_game->ticks, units, used >> 10, largest >> 10, tacrt_heap_free() >> 10);
    host_log(line);
}

// What a saved game takes in the heap while it is made.
unsigned int SaveNeeds()
{
    unsigned int cells = g_game->width * g_game->height;
    unsigned int units = 0, orders = 0;
    for (Unit* u = g_game->units; u <= g_game->unitsEnd; u++) {
        if (u->unitDefIndex == 0)
            continue;
        units++;
        for (Order* o = u->list; o != nullptr; o = o->next)
            orders++;
        for (Order* o = u->list2; o != nullptr; o = o->next)
            orders++;
    }
    units = units * kSaveForUnit + orders * kSaveForOrder;
    return (units > cells ? units : cells) + kSaveForRest;
}

// Room for a saved game and `more`. The metal of the map needs one piece.
bool SaveFits(unsigned int need, unsigned int more)
{
    unsigned int piece = g_game->width * g_game->height + (16u << 10);
    if (tacrt_heap_free() < need + more || !tacrt_heap_has(piece))
        ta_sound_free_silent();
    bool fits = tacrt_heap_free() >= need + more && tacrt_heap_has(piece);
    char line[100];
    sprintf(line, "room: %s: it needs %u KB, the heap has %u KB\n", fits ? "a save" : "no save", (need + more) >> 10,
            tacrt_heap_free() >> 10);
    host_log(line);
    return fits;
}

// Room for the menu or one of its screens. No room: the line of text.
int ScreenFits(unsigned int heap, unsigned int piece)
{
    if (tacrt_heap_free() < heap || !tacrt_heap_has(piece))
        ta_sound_free_silent();
    if (tacrt_heap_free() >= heap && tacrt_heap_has(piece))
        return 1;
    AddMessage(s_noScreenLine, 2, 0, 10);
    return 0;
}

void Refuse(const char* what)
{
    if (s_refused++ % 50 == 0)
        Log(what);
}

}

int __cdecl ta_room_for_unit(unsigned short type)
{
    static int made;
    UnitDef* def = &g_game->defs.get()[type];

    if (!Room(kBlockForUnit, kHeapForUnit)) {
        Refuse("no room for a unit");
        return 0;
    }
    if (ta_model_use(((void**)g_game->types.get())[type]) == nullptr
        || (def->data != 0 && ta_script_use(def->data) == nullptr)) {
        Refuse("a unit's files cannot be read");
        return 0;
    }
    if (made++ % kLogEvery == 0)
        Log("a unit");
    return 1;
}

// `object` is the handle of the wreck's model.
int __cdecl ta_room_for_wreck(void* object)
{
    if (Room(kBlockForWreck, kHeapForWreck) && ta_model_use(object) != nullptr)
        return 1;
    Refuse("no wreck");
    return 0;
}

// 1 when a unit may get one more order at the end of its list.
int __cdecl ta_room_for_order(void)
{
    static int refused;
    unsigned int used, largest;
    SimBlockRoom(&used, &largest);
    if (largest >= kBlockForOrder)
        return 1;
    if (refused++ % 1000 == 0)
        Log("no room for one more order");
    return 0;
}

// 1 when the in-game menu can open.
int __cdecl ta_room_for_menu(void)
{
    if (tacrt_heap_free() < 2 * kHeapForUnit)
        ta_sound_free_silent();
    Log("the menu");
    return ScreenFits(kHeapForMenu, kPieceForMenu);
}

// 1 when one of its screens can open: Load Game, Options, Help, the briefing or the settings.
int __cdecl ta_room_for_screen(void)
{
    if (g_game->mode_391f1 != 6)
        return 1;
    return ScreenFits(kHeapForScreen, kPieceForScreen);
}

// 1 when the Save Game screen can open and the match can be saved from it.
int __cdecl ta_room_for_save_screen(void)
{
    if (g_game->mode_391f1 != 6) // between two missions: no units, no map
        return 1;
    unsigned int need = SaveNeeds();
    if (SaveFits(need, kHeapForScreen) && tacrt_heap_has(kPieceForScreen)) {
        s_keep = need;
        return 1;
    }
    AddMessage(s_noSaveLine, 2, 0, 10);
    return 0;
}

// 1 when the match can be saved now.
int __cdecl ta_room_for_save(void)
{
    if (g_game->mode_391f1 != 6 || SaveFits(SaveNeeds(), 0))
        return 1;
    if (tacrt_heap_free() >= kHeapForScreen && tacrt_heap_has(kPieceForScreen))
        OpenMessageBox(&g_game->gui, s_noSave, 0x1e0, 1, 1);
    else
        AddMessage(s_noSaveLine, 2, 0, 10);
    return 0;
}

// The card did not take the saved game (ta_save_bank.h).
void __cdecl ta_save_failed(void)
{
    if (tacrt_heap_free() >= kHeapForScreen && tacrt_heap_has(kPieceForScreen))
        OpenMessageBox(&g_game->gui, s_notSaved, 0x1e0, 1, 1);
    else
        AddMessage(s_notSavedLine, 2, 0, 10);
}

// 1 when the background of a screen can be loaded now.
int __cdecl ta_room_for_picture(void)
{
    unsigned int need = kHeapForPicture + s_keep;
    s_keep = 0;
    if (g_game->mode_391f1 != 6) // only a match fills the heap
        return 1;
    if (tacrt_heap_free() < need + kHeapForPicture)
        ta_sound_free_silent();
    if (tacrt_heap_free() >= need && tacrt_heap_has(kHeapForPicture / 2))
        return 1;
    Log("no background for a screen");
    return 0;
}
