#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
"""Copy the fork's sources to a build folder and apply the port's edits.

  tools/host/overlay.py <out folder>

The fork (components/totala/btm) is a pinned submodule and is never edited.
TA_BADGE=1 in the environment adds the edits that fit the game into the
badge's memory (LOW_MEMORY_EDITS). TA_CHECK_POSE=1 makes a build that compares
each answer of ta_sweet_spot.cpp with the original's, and ends at a difference.

Each edit replaces one text that must occur exactly once in its file, so a
new version of the fork that moves it stops the build here. Files that did
not change keep their time, so ninja rebuilds only what an edit touches.
"""

from __future__ import annotations

import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FORK = ROOT / "components/totala/btm"
FOLDERS = ("src", "include", "link", "lib", "interfaces", "cmake", "third_party/wasmtime/include")

MODELS = "models load at first use (port/rt/game/ta_model_share.cpp)"
SCRIPTS = "unit scripts load at first use (port/rt/game/ta_script_late.cpp)"
SOUNDS = "sounds load at first play (port/rt/game/ta_sound_late.cpp)"
POOL = "a path search pool of 16,384 nodes instead of 65,536"
HALF = "half of the sine table (tools/host/halve_sincos.py)"
BADGE = "x86 assembly only on x86; a log line or a trap on the badge"
BREAKPOINT = "#ifdef __i386__\n            __asm int 3\n#else\n            __builtin_trap();\n#endif\n"
MAP_PARTS = "the map file without its tile pictures (port/rt/game/ta_map_load.cpp)"
FEATURE_FILES = "feature definitions stay on the card (port/rt/game/ta_feature_tdf.cpp)"
MATCH = "the start of a match (port/rt/game/ta_match_start.cpp)"
LOW_MEMORY = "sizes for the badge's memory"
KEEP_FRAME = "a match gets the memory of its frame before it loads (port/rt/game/ta_screen.cpp)"
WIDE = "a match fills the badge's panel, 800x480, unless the settings have a size"
FRAMES = "pictures change hands by pointer (port/host_sdl/ta_frames.c)"
WALK = "only the units that exist are looked at (port/rt/ta_walk.h)"
INLINE = "the block's start without a call"
NO_HARNESS = "no replay harness, no modules (TA_NO_HARNESS)"
SPEED = "the same result with fewer steps"
CALL = "an argument in the way that its function reads it on RISC-V (elf_link.py, signature())"
MAP_LIST = "the list of maps is kept, without those that cannot fit (port/rt/game/ta_map_list.cpp)"
SAVE = "a match is saved one account at a time (port/rt/ta_save_bank.h)"
ROOM = "no unit and no wreck when memory runs low (port/rt/game/ta_room.cpp)"
UNIT_MODEL = "LoadNative((unsigned)((void **)g_game->types.get())[{}->unitDefIndex])"
USE_MODEL = "ta_model_use(((void **)g_game->types.get())[{}->unitDefIndex])"
DECLARE = "void* __cdecl ta_model_get(const char*);\nvoid* __cdecl ta_model_use(void*);\nvoid __cdecl ta_model_put(void*);\n"
DECLARE_SCRIPTS = ("void* __cdecl ta_script_get(void*, const char*);\nvoid* __cdecl ta_script_use(void*);\n"
                   "void __cdecl ta_script_put(void*);\n")
DECLARE_SOUNDS = ("void* __cdecl ta_sound_get(const char*);\nvoid** __cdecl ta_sound_use(void*);\n"
                  "void __cdecl ta_sound_put(void*);\n")

DECLARE_MAPS = ("void* __cdecl ta_map_load(const char*);\nvoid* __cdecl ta_map_tiles(void);\n"
                "int __cdecl ta_skirmish_fits(const char*);\n")
DECLARE_MAP_LIST = ("void __cdecl ta_maps_begin(void);\nvoid __cdecl ta_maps_name(const char*);\n"
                    "void __cdecl ta_maps_open(void);\nint __cdecl ta_maps_has(const char*, const char*);\n"
                    "void __cdecl ta_maps_end(int);\n")
DECLARE_MATCH = ("int __cdecl ta_mission_fits(void);\nvoid __cdecl ta_match_too_large(void);\n"
                 "int __cdecl ta_match_may_start(void);\nvoid __cdecl ta_match_say_refused(void);\n")
DECLARE_FRAMES = ("struct host_frame;\nextern \"C\" {\nint __cdecl ta_frame_next(struct host_frame*);\n"
                  "void __cdecl ta_frame_show(void);\n"
                  "void __cdecl ta_frame_front_put(const unsigned char*, int, int, int, int, int);\n"
                  "void __cdecl ta_frame_front_wait(void);\nint __cdecl ta_frame_front_free(void);\n}\n")
DECLARE_FEATURES = ("class TdfFile;\nvoid __cdecl ta_feature_file(const char*);\n"
                    "TdfFile* __cdecl ta_feature_find(const char*);\nvoid __cdecl ta_feature_files_free(void);\n")

# (file, reason, old text, new text)
EDITS = (
    ("src/map/features.cpp", MODELS, "LoadAddress(LoadObject3d(file))", "ta_model_get(file)"),
    ("src/map/features.cpp", MODELS, "GameFreeThunk(LoadNative((unsigned)t->object));", "ta_model_put(t->object);"),
    ("src/map/features.cpp", MODELS, "LoadNativeModel((unsigned)f->object)", "ta_model_use(f->object)"),
    ("src/map/features.cpp", MODELS, "void FreeFeaturePool()\n{", DECLARE + "void FreeFeaturePool()\n{"),
    ("src/scripts/scripts_apply.cpp", MODELS, "LoadNativeModel((unsigned)g_game->features[p->feature].object)",
     "ta_model_use(g_game->features[p->feature].object)"),
    # The unit's height comes from the model, so each is read once and freed.
    ("src/units/unit_types.cpp", MODELS,
     "        MirrorObject(model);\n        BindModelTextures(model, namebuf);\n", ""),
    ("src/units/unit_types.cpp", MODELS, "[u] = (void*)LoadAddress(model);", "[u] = ta_model_get(namebuf);"),
    ("src/units/unit_types.cpp", MODELS, "        type->modelSizeY = type->modelMaxY - type->modelMinY;\n",
     "        type->modelSizeY = type->modelMaxY - type->modelMinY;\n"
     "        LoadDataUnregister(model);\n        GameFreeThunk(model);\n"),
    ("src/units/unit_types.cpp", MODELS, "GameFreeThunk(LoadNative(model));", "ta_model_put((void*)model);"),
    ("src/units/units.cpp", MODELS, UNIT_MODEL.format("self"), USE_MODEL.format("self")),
    ("src/units/unit_targets.cpp", MODELS, UNIT_MODEL.format("u"), USE_MODEL.format("u")),
    ("src/ingame/info_panel.cpp", MODELS, UNIT_MODEL.format("unit"), USE_MODEL.format("unit")),
    ("src/ingame/selection.cpp", MODELS, "LoadNative((unsigned)models[(unsigned short)obj->unitDefIndex])", "ta_model_use(models[(unsigned short)obj->unitDefIndex])"),
    ("src/scripts/unit_script_alloc.cpp", SCRIPTS,
     "    if (type->data != nullptr && !LoadDataIsOwn((unsigned)type->data))\n"
     "        FreeCobScript((CobScriptHeader*)LoadNative((unsigned)type->data));\n", ""),
    ("src/scripts/unit_script_alloc.cpp", SCRIPTS, "CobScriptHeader* script = LoadCobScript((char*)name);",
     "void* script = ta_script_get(type->data, name);"),
    ("src/scripts/unit_script_alloc.cpp", SCRIPTS, "(void*)LoadAddress(script)", "script"),
    ("src/units/unit_types.cpp", SCRIPTS, "FreeCobScript((CobScriptHeader*)LoadNative((unsigned)type->data));",
     "ta_script_put(type->data);"),
    # Loads here, so a file that cannot be read still gives a unit without a script.
    ("src/units/units.cpp", SCRIPTS, "if (self->def->data) {", "if (ta_script_use(self->def->data)) {"),
    ("src/scripts/cob.cpp", SCRIPTS, "LoadNative((unsigned)type->data)", "ta_script_use(type->data)"),
    ("src/scripts/object_state.cpp", SCRIPTS, "LoadNative((unsigned)type->data)", "ta_script_use(type->data)"),
    ("src/sound/sound.cpp", SOUNDS, "return ((Sound *)g_game->sound)->LoadSample(path);", "return ta_sound_get(path);"),
    ("src/sound/sound.cpp", SOUNDS, "((Sound *)g_game->sound)->ReleaseSampleSet(set);", "ta_sound_put(set);"),
    ("src/sound/sound.cpp", SOUNDS, "PlayLooping((void**)sound, -585)", "PlayLooping(ta_sound_use(sound), -585)"),
    ("src/sound/sound.cpp", SOUNDS, "PlaySampleSet((void**)sound, -585, nullptr)",
     "PlaySampleSet(ta_sound_use(sound), -585, nullptr)"),
    ("src/sound/sound.cpp", SOUNDS, "PlaySampleSet(sound, -585, &p)", "PlaySampleSet(ta_sound_use(sound), -585, &p)"),
    ("src/sound/sound.cpp", SOUNDS, "PlaySampleSet(sound, -1585, 0)", "PlaySampleSet(ta_sound_use(sound), -1585, 0)"),
    ("src/sound/sound.cpp", SOUNDS, "PlaySampleSet(sound, -585, nullptr)",
     "PlaySampleSet(ta_sound_use(sound), -585, nullptr)"),
    # Refilled every tick. A skirmish used 71 KB; what does not fit is left
    # out of the radar for that tick (SimCaptureAlloc counts it).
    ("src/state/sim_radar.h", "a radar buffer of 512 KB instead of 2 MB", "SIM_RADAR_ARENA_BYTES = 2u << 20",
     "SIM_RADAR_ARENA_BYTES = 512u << 10"),
    # 28 bytes a node; a node is held only while it is on the open frontier.
    # Long routes on Yerrot Mountains used about 1,100.
    ("src/ai/pathfind.cpp", POOL, "if (l.nodeLimit > 0x10000)", "if (l.nodeLimit > 16384)"),
    ("src/ai/pathfind.cpp", POOL, "l.nodeLimit = 0x10000;", "l.nodeLimit = 16384;"),
    ("lib/bitexact/bx_tables.h", HALF, "bx_sincos_table[65536 * 5]", "bx_sincos_table[32769 * 5]"),
    ("lib/bitexact/fixed_trig.c", HALF, "    e = bx_sincos_table + 5 * (bx_u32)(bx_u16)angle;\n",
     "    bx_u32 mirrored = (bx_u16)angle > 32768 ? 0x8000u : 0;\n"
     "    e = bx_sincos_table + 5 * (mirrored ? 65536u - (bx_u16)angle : (bx_u32)(bx_u16)angle);\n"),
    ("lib/bitexact/fixed_trig.c", HALF, "    xs = bx_mul_ext(x, e[0], e[1], e[4] >> 16);\n",
     "    xs = bx_mul_ext(x, e[0], e[1], (e[4] >> 16) ^ mirrored);\n"),
    ("lib/bitexact/fixed_trig.c", HALF, "    ys = bx_mul_ext(y, e[0], e[1], e[4] >> 16);\n",
     "    ys = bx_mul_ext(y, e[0], e[1], (e[4] >> 16) ^ mirrored);\n"),
    ("src/map/line_of_sight.cpp", MAP_PARTS, "tnt = (int*)LoadFileWithProgress(g_seams.mission->GetNameSlot(1));",
     "tnt = (int*)ta_map_load(g_seams.mission->GetNameSlot(1));"),
    ("src/map/line_of_sight.cpp", MAP_PARTS,
     "(unsigned int*)GameAllocIgnoreTag(\"TILE SET\", info.tile_set_count * 0x400 + 8);",
     "(unsigned int*)ta_map_tiles();"),
    ("src/map/line_of_sight.cpp", MAP_PARTS,
     "    memcpy(mapSettings->iconSet->data, info.tile_set_src, info.tile_set_count * 0x400);\n", ""),
    ("src/map/features.cpp", FEATURE_FILES,
     "        TdfFile* obj = new TdfFile;\n        if (obj->LoadFile(it->name.data)) {\n"
     "            s_featureTdfParsers->push_back(obj);\n        } else {\n            delete obj;\n        }\n",
     "        ta_feature_file(it->name.data);\n"),
    ("src/map/features.cpp", FEATURE_FILES, "    delete s_featureTdfParsers;\n",
     "    delete s_featureTdfParsers;\n    ta_feature_files_free();\n"),
    ("src/map/features.cpp", FEATURE_FILES, "TdfFile* __stdcall FindFeatureFile(const char* name)\n{\n",
     "TdfFile* __stdcall FindFeatureFile(const char* name)\n{\n    return ta_feature_find(name);\n"),
    # 136 bytes an entry, 15 inboxes. Battles with up to 250 units had at
    # most 9 waiting. A full inbox delivers at once, as with 1,024.
    ("src/game/scheduler.cpp", "inboxes of 64 events instead of 1,024", "kInboxCapacity = 1024;", "kInboxCapacity = 64;"),
    # --- Badge build: x86 assembly outside x86 (begin) ---
    ("src/game/main.cpp", BADGE, "    int zero = 0;\n    __try {\n        __asm {\n",
     "#ifndef __i386__\n    host_log(message);\n    host_log(\"\\n\");\n#else\n"
     "    int zero = 0;\n    __try {\n        __asm {\n"),
    ("src/game/main.cpp", BADGE, "message), EXCEPTION_EXECUTE_HANDLER) {\n    }\n}\n\n// FUNCTION: 0x49e6f0",
     "message), EXCEPTION_EXECUTE_HANDLER) {\n    }\n#endif\n}\n\n// FUNCTION: 0x49e6f0"),
    ("src/debug/debug_lib.cpp", BADGE, "if (*p != fill)\n            __asm int 3\n",
     "if (*p != fill)\n" + BREAKPOINT),
    ("src/debug/debug_lib.cpp", BADGE, "if (*bytes != *pattern)\n            __asm int 3\n",
     "if (*bytes != *pattern)\n" + BREAKPOINT),
    # --- Badge build (end) ---
    # --- The start of a match (begin) ---
    # The original clears the pause only for a network game. It starts the
    # next match paused after "Exit to Menu" in the paused in-game menu, and
    # after the list of saved games was opened. A saved game starts paused.
    ("src/game/game_load.cpp", MATCH, "    g_game->ticks = 0;\n\n    const PlayerInfo* hostInfo = nullptr;\n",
     "    g_game->ticks = 0;\n    if (g_game->pendingSaveStore == 0)\n        g_game->otherFlags &= 0xfffe;\n\n"
     "    const PlayerInfo* hostInfo = nullptr;\n"),
    ("src/game/main_loop.cpp", MATCH, "    if (g_game->bits_2a44.bit2 && g_seams.mission->GetGameType() == 1) {\n",
     "    if (g_game->bits_2a44.bit2 && (g_seams.mission->GetGameType() == 1 || g_seams.mission->GetGameType() == 2)\n"
     "        && !ta_match_may_start())\n        return;\n"
     "    if (g_game->bits_2a44.bit2 && g_seams.mission->GetGameType() == 1) {\n"),
    ("src/frontend/frontend.cpp", MATCH, "            OpenMainMenu();\n", "            OpenMainMenu();\n            ta_match_say_refused();\n"),
    ("src/frontend/campaign_menu.cpp", MATCH,
     "        PlaySoundByName(\"BigButton\", 0);\n        RegisterDataArchives();\n        SetCursorMode(0x14);\n",
     "        PlaySoundByName(\"BigButton\", 0);\n        RegisterDataArchives();\n"
     "        if (!ta_mission_fits()) {\n            ta_match_too_large();\n            ClearSelectedGadget(menu);\n"
     "            return;\n        }\n        SetCursorMode(0x14);\n"),
    # --- The start of a match (end) ---
    # --- The hand-over of pictures (begin) ---
    # FlipScreen() writes the whole frame, so any frame will do. The cursor
    # thread waits for the scan-out before it takes the game's lock.
    ("src/graphics/surface.cpp", FRAMES, "int lr = host_frame_lock(HOST_FRAME_FRONT, &frame);",
     "int lr = ta_frame_next(&frame);"),
    ("src/graphics/surface.cpp", FRAMES,
     "            host_frame_unlock(HOST_FRAME_FRONT);\n        } else if (lr == HOST_FRAME_LOST) {",
     "            ta_frame_show();\n        } else if (lr == HOST_FRAME_LOST) {"),
    ("src/gui/mouse.cpp", FRAMES,
     "    BlitSurface(&info, app->saveMouse1, app->x, app->y);\n    BlitSurface(&info, app->saveMouse3, x, y);\n",
     "    if (app->windowed == 0) {\n"
     "        Surface* old = app->saveMouse1;\n        Surface* now = app->saveMouse3;\n"
     "        ta_frame_front_put(old->pixels, old->pitch, old->width, old->height, app->x, app->y);\n"
     "        ta_frame_front_put(now->pixels, now->pitch, now->width, now->height, x, y);\n"
     "    } else {\n"
     "        BlitSurface(&info, app->saveMouse1, app->x, app->y);\n        BlitSurface(&info, app->saveMouse3, x, y);\n"
     "    }\n"),
    ("src/gui/mouse.cpp", FRAMES,
     "        LONG held = LockMouse();\n        if (o->cursorSprite != 0 && !HarnessTestMode())\n",
     "        ta_frame_front_wait();\n        LONG held = LockMouse();\n"
     "        if (o->cursorSprite != 0 && !HarnessTestMode() && ta_frame_front_free())\n"),
    # --- The hand-over of pictures (end) ---
    # --- Game time (begin) ---
    # All of these give the same results bit for bit (tools/host/sim_test.sh).
    # A slot's use begins and ends in units.cpp only.
    ("src/units/units.cpp", WALK, "    g_game->units = (Unit*)pool;\n",
     "    g_game->units = (Unit*)pool;\n    memset(ta_units_used, 0, sizeof ta_units_used);\n"),
    ("src/units/units.cpp", WALK, "    unit->unitDefIndex = (short)unitType;\n",
     "    unit->unitDefIndex = (short)unitType;\n    TA_UNIT_MARK(unit, (short)unitType != 0);\n"),
    ("src/units/units.cpp", WALK, "    unit->unitDefIndex = unitType;\n",
     "    unit->unitDefIndex = unitType;\n    TA_UNIT_MARK(unit, unitType != 0);\n"),
    ("src/units/units.cpp", WALK, "    unit->unitDefIndex = 0;\n    unit->flags &= ~0x10000000;\n",
     "    unit->unitDefIndex = 0;\n    TA_UNIT_MARK(unit, 0);\n    unit->flags &= ~0x10000000;\n"),
    ("src/map/radar_capture.cpp", WALK,
     "    for (Unit* u = g_game->units; u != nullptr && u <= g_game->unitsEnd; u = (Unit*)((char*)u + 0x118)) {\n"
     "        if (u->unitDefIndex != 0 && RadarUnitShown(u, enabled))\n            unitCount++;\n",
     "    Unit* const last = g_game->unitsEnd;\n"
     "    for (Unit* u = TA_UNIT_FROM(g_game->units.get(), last); u != nullptr && u <= last; u = TA_UNIT_FROM(u + 1, last)) {\n"
     "        if (u->unitDefIndex != 0 && RadarUnitShown(u, enabled))\n            unitCount++;\n"),
    ("src/map/radar_capture.cpp", WALK,
     "    for (Unit* u = g_game->units; u != nullptr && u <= g_game->unitsEnd; u = (Unit*)((char*)u + 0x118)) {\n"
     "        if (u->unitDefIndex != 0 && RadarUnitShown(u, enabled))\n            CaptureUnit(",
     "    for (Unit* u = TA_UNIT_FROM(g_game->units.get(), last); u != nullptr && u <= last; u = TA_UNIT_FROM(u + 1, last)) {\n"
     "        if (u->unitDefIndex != 0 && RadarUnitShown(u, enabled))\n            CaptureUnit("),
    ("src/ingame/selection.cpp", WALK,
     "    for (Unit* u = g_game->units; u <= g_game->unitsEnd; u++) {\n        if (u->unitDefIndex != 0) {\n"
     "            UnitDef* def = u->def;\n            int ux",
     "    Unit* const lastUnit = g_game->unitsEnd;\n"
     "    for (Unit* u = TA_UNIT_FROM(g_game->units.get(), lastUnit); u <= lastUnit; u = TA_UNIT_FROM(u + 1, lastUnit)) {\n"
     "        if (u->unitDefIndex != 0) {\n            UnitDef* def = u->def;\n            int ux"),
    ("src/ingame/selection.cpp", WALK,
     "    vec.clear();\n\n    Player* player = &g_game->players[g_game->localPlayer];\n"
     "    for (Unit* u = player->unitsBegin; u <= player->unitsEnd; u++) {\n        if (u->selected)\n            vec.push_back(u);\n",
     "    vec.clear();\n\n    Player* player = &g_game->players[g_game->localPlayer];\n"
     "    Unit* const lastUnit = player->unitsEnd;\n"
     "    for (Unit* u = TA_UNIT_FROM(player->unitsBegin.get(), lastUnit); u <= lastUnit; u = TA_UNIT_FROM(u + 1, lastUnit)) {\n"
     "        if (u->selected)\n            vec.push_back(u);\n"),
    ("src/ingame/info_panel.cpp", WALK, "    for (a = first; a <= last; a++) {\n",
     "    for (a = TA_UNIT_FROM(first, last); a <= last; a = TA_UNIT_FROM(a + 1, last)) {\n"),
    ("src/ingame/info_panel.cpp", WALK,
     "    for (u = pl->unitsBegin; u <= pl->unitsEnd; u++) {\n        if ((u->flags & 0x10000000) && !(u->flags & 0x4000)",
     "    Unit* const lastOwn = pl->unitsEnd;\n"
     "    for (u = TA_UNIT_FROM(pl->unitsBegin.get(), lastOwn); u <= lastOwn; u = TA_UNIT_FROM(u + 1, lastOwn)) {\n"
     "        if ((u->flags & 0x10000000) && !(u->flags & 0x4000)"),
    ("src/ingame/info_panel.cpp", WALK, "    for (u = first; u <= last; u++) {\n        unsigned char ff;\n",
     "    for (u = TA_UNIT_FROM(first, last); u <= last; u = TA_UNIT_FROM(u + 1, last)) {\n        unsigned char ff;\n"),
    ("src/ingame/info_panel.cpp", WALK,
     "    for (u = first; u <= last; u++) {\n        if ((u->flags & 0x10000000) && u->player->active != 0) {\n",
     "    for (u = TA_UNIT_FROM(first, last); u <= last; u = TA_UNIT_FROM(u + 1, last)) {\n"
     "        if ((u->flags & 0x10000000) && u->player->active != 0) {\n"),
    ("src/ingame/info_panel.cpp", WALK, "    for (u = first; u <= last; u++) {\n        unsigned int f = u->flags;\n",
     "    for (u = TA_UNIT_FROM(first, last); u <= last; u = TA_UNIT_FROM(u + 1, last)) {\n        unsigned int f = u->flags;\n"),
    ("src/map/pass_map.cpp", WALK,
     "        for (UnitPassMapRecordView* r = &((UnitPassMapRecordView *)g_game->units.get())[1]; "
     "r <= (UnitPassMapRecordView *)g_game->unitsEnd.get(); r++) {\n",
     "        UnitPassMapRecordView* const last = (UnitPassMapRecordView *)g_game->unitsEnd.get();\n"
     "        for (UnitPassMapRecordView* r = TA_UNIT_FROM((UnitPassMapRecordView *)g_game->units.get() + 1, last); "
     "r <= last; r = TA_UNIT_FROM(r + 1, last)) {\n"),
    ("src/units/factory_index.cpp", WALK,
     "    for (Unit* u = g_game->units + 1; u != nullptr && u <= g_game->unitsEnd; ++u) {\n",
     "    Unit* const last = g_game->unitsEnd;\n"
     "    for (Unit* u = TA_UNIT_FROM(g_game->units + 1, last); u != nullptr && u <= last; u = TA_UNIT_FROM(u + 1, last)) {\n"),
    ("src/map/line_of_sight_index.cpp", WALK,
     "    for (Unit* u = g_game->units + 1; u != nullptr && u <= g_game->unitsEnd; ++u) {\n",
     "    Unit* const last = g_game->unitsEnd;\n"
     "    for (Unit* u = TA_UNIT_FROM(g_game->units + 1, last); u != nullptr && u <= last; u = TA_UNIT_FROM(u + 1, last)) {\n"),
    ("src/ai/player_ai.cpp", WALK, "    for(Unit* u=g_game->units+1;u<=g_game->unitsEnd;++u) {\n",
     "    Unit* const last=g_game->unitsEnd;\n"
     "    for(Unit* u=TA_UNIT_FROM(g_game->units+1,last);u<=last;u=TA_UNIT_FROM(u+1,last)) {\n"),
    ("src/ai/ai_player.cpp", WALK, "            Unit* last=p->unitsEnd;\n            for(;u<=last;++u) {\n",
     "            Unit* last=p->unitsEnd;\n            for(u=TA_UNIT_FROM(u,last);u<=last;u=TA_UNIT_FROM(u+1,last)) {\n"),
    ("src/seams/economy_world.cpp", WALK, "    return Ref<Unit>(UnitOf(unit) + 1).offset;\n",
     "    return Ref<Unit>(TA_UNIT_FROM(UnitOf(unit) + 1, g_game->unitsEnd.get())).offset;\n"),
    ("src/game/scheduler.cpp", WALK, "            Unit* u = p->unitsBegin;\n",
     "            Unit* u = TA_UNIT_FROM(p->unitsBegin.get(), last);\n"),
    ("src/game/scheduler.cpp", WALK, "                    u = (Unit*)((char*)u + 0x118);\n",
     "                    u = TA_UNIT_FROM(u + 1, last);\n"),
    ("src/game/scheduler.cpp", WALK,
     "                for (Unit* u = first; u <= owner->unitsEnd; u++) {\n",
     "                Unit* const last = owner->unitsEnd;\n"
     "                for (Unit* u = TA_UNIT_FROM(first, last); u <= last; u = TA_UNIT_FROM(u + 1, last)) {\n"),
    ("src/map/features.cpp", WALK, "    def->animating = entry->current->GetFieldInt(\"animating\", 0);\n",
     "    def->animating = entry->current->GetFieldInt(\"animating\", 0);\n"
     "    ta_feature_moves_put(g_game->featureCount, def->animating);\n"),
    ("src/game/scheduler.cpp", WALK, "        g_seams.features->AnimateFeatureType(k);\n",
     "        if (ta_feature_moves(k))\n            g_seams.features->AnimateFeatureType(k);\n"),
    # The radar is drawn anew each tick, and only the last one before a picture
    # is seen. The fog under the units is that of the tick before.
    ("src/ingame/game_dialogs.cpp", WALK, "    while (n--) {\n        g_game->ticks++;\n",
     "    while (n--) {\n        ta_steps_left = n;\n        g_game->ticks++;\n"),
    ("src/game/scheduler.cpp", WALK, "            g_seams.los_radar->RecordRadarUnits();\n",
     "            if (ta_steps_left == 0)\n                g_seams.los_radar->RecordRadarUnits();\n"),
    ("src/game/scheduler.cpp", WALK, "            g_seams.los_radar->RecordRadarMapped();\n",
     "            if (ta_steps_left <= 1)\n                g_seams.los_radar->RecordRadarMapped();\n"),
    # An event went past all 187 routes.
    ("src/game/scheduler.cpp", SPEED, "static int s_publishDepth = 0;\n",
     "static int s_publishDepth = 0;\n\n"
     "// The routes of an event by a hash of its sender and kind, each list in the order of the table.\n"
     "static unsigned char s_routeFirst[64];\nstatic unsigned char s_routeNext[255];\n\n"
     "static inline unsigned int RouteHash(int outbox, int kind)\n{\n    return (unsigned int)(outbox * 11 + kind) % 64;\n}\n\n"
     "static void RouteLists(const SchedRoute* routes, int count)\n{\n"
     "    if (count > 254)\n        FatalError((char*)\"too many routes\");\n"
     "    memset(s_routeFirst, 255, sizeof(s_routeFirst));\n"
     "    for (int i = count - 1; i >= 0; i--) {\n"
     "        unsigned char* first = &s_routeFirst[RouteHash(routes[i].outbox, routes[i].kind)];\n"
     "        s_routeNext[i] = *first;\n        *first = (unsigned char)i;\n    }\n}\n"),
    ("src/game/scheduler.cpp", SPEED, "    for (int i = 0; i < count; i++) {\n        const SchedRoute* route = &routes[i];\n",
     "    static int listed;\n    if (!listed) {\n        RouteLists(routes, count);\n        listed = 1;\n    }\n"
     "    for (unsigned int i = s_routeFirst[RouteHash(outbox, kind)]; i != 255; i = s_routeNext[i]) {\n"
     "        const SchedRoute* route = &routes[i];\n"),
    # Two divisions for each pixel of the radar.
    ("src/ingame/radar.cpp", SPEED,
     "        int mapY = i * halfHeight;\n        int mapX = 0;\n        int j = 0;\n        while (j < g_game->width_142eb) {\n"
     "            int index = (mapY / g_game->screen_h) * halfWidth + mapX / g_game->width_142eb;\n",
     "        int width = g_game->width_142eb;\n        int index = (i * halfHeight / g_game->screen_h) * halfWidth;\n"
     "        int step = width > 0 ? halfWidth / width : 0;\n        int part = width > 0 ? halfWidth % width : 0;\n"
     "        int rest = 0;\n        int j = 0;\n        while (j < width) {\n"),
    ("src/ingame/radar.cpp", SPEED, "            mapX += halfWidth;\n",
     "            index += step;\n            rest += part;\n            if (rest >= width) {\n"
     "                rest -= width;\n                index++;\n            }\n"),
    ("src/graphics/gaf.cpp", SPEED,
     "    unsigned char* p = image->pixelsOrLayers;\n    while (count--) {\n        if (*p != image->transparency) {\n            *p = 0;\n",
     "    unsigned char* p = image->pixelsOrLayers;\n    const unsigned char clear = image->transparency;\n"
     "    if (clear == 0) {\n        memset(p, 0, count);\n        return;\n    }\n"
     "    for (; count > 0 && ((unsigned int)p & 3) != 0; count--, p++)\n        if (*p != clear)\n            *p = 0;\n"
     "    // Four pixels at a time: 0x80 in each byte that differs from the clear colour.\n"
     "    for (; count >= 4; count -= 4, p += 4) {\n        unsigned int four = *(unsigned int*)p;\n"
     "        unsigned int other = four ^ clear * 0x01010101u;\n"
     "        other = (((other & 0x7f7f7f7fu) + 0x7f7f7f7fu) | other) & 0x80808080u;\n"
     "        *(unsigned int*)p = four & ~((other >> 7) * 255u);\n    }\n"
     "    while (count--) {\n        if (*p != image->transparency) {\n            *p = 0;\n"),
    # A Ref is an offset from the block's start: every use called a function.
    ("src/state/block.cpp", INLINE, "char* g_base;\nunsigned int g_failSize;\n",
     "}\n\nchar* g_simBlockBase;\n#define g_base g_simBlockBase\n\nnamespace {\n\nunsigned int g_failSize;\n"),
    ("interfaces/ref.h", INLINE, "// Reports a pointer outside the state block named",
     "extern char* g_simBlockBase;\n\n// Reports a pointer outside the state block named"),
    ("interfaces/ref.h", INLINE, "(unsigned int)((const char*)p - (const char*)SimBlockBase());",
     "(unsigned int)((const char*)p - g_simBlockBase);"),
    ("interfaces/ref.h", INLINE, "(T*)((char*)SimBlockBase() + offset)", "(T*)(g_simBlockBase + offset)"),
    # Nothing is recorded or replayed without the harness.
    ("interfaces/ref.h", NO_HARNESS, "        if (p != 0 && !SimOwns(p) && HarnessTestMode())\n            RefOutsideBlock(REF_SIGNATURE);\n",
     "#ifndef TA_NO_HARNESS\n        if (p != 0 && !SimOwns(p) && HarnessTestMode())\n            RefOutsideBlock(REF_SIGNATURE);\n#endif\n"),
    ("src/harness/replay.h", NO_HARNESS,
     "    explicit ReplayImport(int id) : id(id), active(ReplayOwned()), answering(ReplayAnswerHook() != nullptr && !ReplayAnswerBusy()), nested(false), count(0)\n    {\n",
     "#ifdef TA_NO_HARNESS\n    __forceinline explicit ReplayImport(int id) : id(id), active(false), answering(false), nested(false), count(0)\n    {\n#else\n"
     "    explicit ReplayImport(int id) : id(id), active(ReplayOwned()), answering(ReplayAnswerHook() != nullptr && !ReplayAnswerBusy()), nested(false), count(0)\n    {\n#endif\n"),
    ("src/harness/replay.h", NO_HARNESS, "    ~ReplayImport()\n    {\n",
     "#ifdef TA_NO_HARNESS\n    __forceinline\n#endif\n    ~ReplayImport()\n    {\n"),
    # The load data has no region of its own without the modules: an address is a pointer.
    ("src/state/load_data.h", NO_HARNESS, "int __stdcall LoadStepGafSequence(void* cursor);\n",
     "int __stdcall LoadStepGafSequence(void* cursor);\n\n#if defined(TA_NO_HARNESS) && !defined(TA_LOAD_DATA_SELF)\n"
     "#define LoadNative(address) ((void*)(address))\n#define LoadNativeOrOwn(address) ((void*)(address))\n#endif\n"),
    ("src/state/load_data.cpp", NO_HARNESS, "#include \"load_data.h\"\n", "#define TA_LOAD_DATA_SELF\n#include \"load_data.h\"\n"),
    # The bit-exact maths. The badge calculates doubles in software: a rotation
    # took 1,100 instructions. tools/host/maths_test.sh compares each with the
    # fork's own code, which stays as the _slow twin.
    ("lib/bitexact/fixed_trig.c", SPEED, "#include \"bx_tables.h\"\n", "#include \"bx_tables.h\"\n#include \"ta_fast.h\"\n"),
    ("lib/bitexact/fixed_trig.c", SPEED, "    x = xz[0];\n    y = xz[1];\n",
     "    x = xz[0];\n    y = xz[1];\n"
     "    if (ta_rotate(x, y, e, (e[4] >> 16) ^ mirrored, xz))\n        return;\n"),
    # The pieces of the models: 63% of the samples in a battle of 230 to 270 units on the badge (build 2).
    # All points of a piece have the same angles, so the table is read once for them.
    ("lib/bitexact/fixed_trig.c", SPEED, "/* FUNCTION: 0x4b71a7 */\n",
     "void ta_turn_piece(const bx_i16 *angles, bx_i32 *offset, bx_i32 *points, int count, const bx_i32 *delta)\n{\n"
     "    ta_turn turn[3];\n\n"
     "    ta_turn_set(&turn[0], angles[0], bx_sincos_table);\n    ta_turn_set(&turn[1], angles[1], bx_sincos_table);\n"
     "    ta_turn_set(&turn[2], angles[2], bx_sincos_table);\n"
     "    ta_turn_points(turn, offset, 1, delta, bx_RotatePoint2D);\n"
     "    ta_turn_points(turn, points, count, delta, bx_RotatePoint2D);\n}\n\n"
     "/* The box around 0 and all points after `depth` turns. */\n"
     "void ta_turn_box(const bx_i16 *angles, const bx_i32 *deltas, int depth, const bx_i32 *points, int count, bx_i32 *box)\n{\n"
     "    ta_turn_box_with(angles, deltas, depth, points, count, box, bx_sincos_table, bx_RotatePoint2D);\n}\n\n"
     "/* FUNCTION: 0x4b71a7 */\n"),
    ("src/scripts/object_state.cpp", SPEED,
     "            RotateByAngles(offset, offset, (short*)angles);\n            int count = PIECE_OBJECT(piece)->vertexCount;\n"
     "            for (int i = count - 1; i >= 0; i--)\n"
     "                RotateByAngles(&piece->points[i], &piece->points[i], (short*)angles);\n"
     "            offset->x += delta->x;\n            offset->y += delta->y;\n            offset->z += delta->z;\n"
     "            count = PIECE_OBJECT(piece)->vertexCount;\n            for (int j = count - 1; j >= 0; j--) {\n"
     "                Vec3* p = &piece->points[j];\n                p->x += delta->x;\n                p->y += delta->y;\n"
     "                p->z += delta->z;\n            }\n",
     "            ta_turn_piece((const short*)angles, (int*)offset, (int*)piece->points.get(), PIECE_OBJECT(piece)->vertexCount,\n"
     "                          (const int*)delta);\n"),
    ("src/scripts/object_state.cpp", SPEED, "// FUNCTION: 0x45b150\nvoid __fastcall TransformPieces(",
     "extern \"C\" void __cdecl ta_turn_piece(const short* angles, int* offset, int* points, int count, const int* delta);\n"
     "// FUNCTION: 0x45b150\nvoid __fastcall TransformPieces("),
    # Where a weapon aims: only the pieces that carry the one asked for are turned, and the model is posed
    # when somebody reads its points (port/rt/game/ta_sweet_spot.cpp, also for the meaning of animDirty).
    ("src/scripts/piece_queries.cpp", SPEED, "    if (!g_quirks.renderPoseReads)\n        PoseUnitModel((Unit*)obj);\n",
     "    if (!g_quirks.renderPoseReads) {\n        Vec3 middle;\n"
     "        if (ta_sweet_spot((UnitDrawView*)obj, value, &middle)) {\n"
     "            *(Vec3*)out = ((PieceCenterObjectView*)obj)->pos + middle;\n            return;\n        }\n"
     "        PoseUnitModel((Unit*)obj);\n    }\n"),
    ("src/scripts/object_state.cpp", SPEED, "    if (unit->state->animDirty != 0) {\n",
     "    if (unit->state->animDirty == 1 || unit->state->animDirty == 2) {\n"),
    ("src/scripts/object_state.cpp", SPEED,
     "        PoseModel(unit->state, unit->state->root, 0);\n        unit->state->animDirty = 0;\n",
     "        PoseModel(unit->state, unit->state->root, 0);\n"
     "#ifdef TA_CHECK_POSE\n        if (unit->state->animDirty == 2)\n            ta_pose_check(unit);\n#endif\n"
     "        unit->state->animDirty = unit->state->animDirty == 2 ? 3 : 0;\n"),
    ("lib/bitexact/fixed_trig.c", SPEED, "    if (x == 0 && z == 0)\n        return 0;\n",
     "    if (x == 0 && z == 0)\n        return 0;\n    if (ta_angle(x, z, &k))\n        return k;\n"),
    ("lib/bitexact/ext.c", SPEED, "bx_ext bx_ext_div(bx_ext a, bx_ext b)\n{\n",
     "#include \"ta_fast.h\"\n\nbx_ext bx_ext_div(bx_ext a, bx_ext b)\n{\n"
     "    if (a.m != 0) {\n        bx_ext quick;\n        quick.m = ta_ext_div(a.m, b.m, &quick.e);\n"
     "        quick.e += a.e - b.e;\n        return quick;\n    }\n"),
    ("lib/bitexact/ext.c", SPEED, "bx_ext bx_ext_sqrt(bx_ext a)\n{\n",
     "bx_ext bx_ext_sqrt(bx_ext a)\n{\n"
     "    if (a.m != 0) {\n        bx_ext quick;\n        quick.m = ta_ext_sqrt(a.m, a.e & 1, &quick.e);\n"
     "        quick.e += (a.e - ((a.e & 1) ? 65 : 66)) / 2 + 1;\n        return quick;\n    }\n"),
    ("lib/bitexact/sqrt.c", SPEED, "#include \"internal.h\"\n", "#include \"internal.h\"\n#include \"ta_fast.h\"\n"),
    ("lib/bitexact/sqrt.c", SPEED, "    m = bits & BX_MANTISSA;\n    if (e == 0) {\n",
     "    if (e != 0)\n        return bx_from_bits(ta_sqrt_bits(bits));\n    m = bits & BX_MANTISSA;\n    if (e == 0) {\n"),
    # A gun that aims high asks for two of these: 80,000 instructions each.
    ("lib/bitexact/acos.c", SPEED, "#include \"internal.h\"\n", "#include \"internal.h\"\n#include \"ta_fast.h\"\n"),
    ("lib/bitexact/acos.c", SPEED, "    s = bx_sqrt((1.0 + x) * (1.0 - x));\n",
     "    s = bx_sqrt((1.0 + x) * (1.0 - x));\n    bx_u64 quick;\n"
     "    if (ta_acos(bx_bits_of(x), bx_bits_of(s), &quick))\n        return bx_from_bits(quick);\n"),
    # A script has 8 threads of 164 bytes, most of them unused. The walk ends
    # after the last one in use, which the script's own count tells. The count
    # can be too low after a thread that another one stopped goes on: then
    # (ta_threads_miscounted) all are looked at, as in the original.
    ("src/scripts/cob.cpp", SPEED, "// FUNCTION: 0x4b0610\nCobScript::CobScript()\n",
     "static int ta_threads_miscounted;\n"
     "#define TA_THREAD_RUNS(c) do { if ((c)->state == 0) ta_threads_miscounted = 1; } while (0)\n"
     "#define TA_RUN_THREADS(elapsed) do { \\\n"
     "        int below = 0; \\\n"
     "        for (int j = 0; j < 8; j++) { \\\n"
     "            if (channels[j].state != 0) { \\\n"
     "                RunThread(j, (elapsed)); \\\n"
     "                below = 0; \\\n"
     "                for (int k = 0; k <= j; k++) \\\n"
     "                    below += channels[k].state != 0; \\\n"
     "            } \\\n"
     "            if (below == activeCount && !ta_threads_miscounted) \\\n"
     "                break; \\\n"
     "        } \\\n"
     "    } while (0)\n\n"
     "// Wake(), but only as far as there are threads in use.\n"
     "#define TA_WAKE(index) do { \\\n"
     "        const unsigned ended = (index); \\\n"
     "        int left = activeCount; \\\n"
     "        for (int n = 0; n < 8 && (left > 0 || ta_threads_miscounted); n++) { \\\n"
     "            if ((channels[n].state & 0xfff00000) == 0x2800000 && channels[n].waiting == ended) \\\n"
     "                channels[n].state = 0x1000000; \\\n"
     "            left -= channels[n].state != 0; \\\n"
     "        } \\\n"
     "    } while (0)\n\n"
     "// FUNCTION: 0x4b0610\nCobScript::CobScript()\n"),
    ("src/scripts/cob.cpp", SPEED, "        for (int j = 0; j < 8; j++)\n            RunThread(j, elapsed);\n",
     "        TA_RUN_THREADS(elapsed);\n"),
    ("src/scripts/cob.cpp", SPEED, "                c->state = 0x2100000;\n",
     "                TA_THREAD_RUNS(c);\n                c->state = 0x2100000;\n"),
    ("src/scripts/cob.cpp", SPEED, "                c->state = 0x2200000;\n",
     "                TA_THREAD_RUNS(c);\n                c->state = 0x2200000;\n"),
    ("src/scripts/cob.cpp", SPEED, "                c->state = 0x2400000;\n",
     "                TA_THREAD_RUNS(c);\n                c->state = 0x2400000;\n"),
    ("src/scripts/cob.cpp", SPEED, "                c->state = 0x2800000;\n",
     "                TA_THREAD_RUNS(c);\n                c->state = 0x2800000;\n"),
    ("src/scripts/cob.cpp", SPEED, "                c->state = 0;\n                activeCount--;\n                Wake(channel);\n",
     "                TA_THREAD_RUNS(c);\n                c->state = 0;\n                activeCount--;\n                TA_WAKE(channel);\n"),
    ("src/scripts/cob.cpp", SPEED, "                        Wake(i);\n", "                        TA_WAKE(i);\n"),
    ("src/scripts/cob.cpp", SPEED, "                c->state = 0;\n                running = 0;\n                activeCount--;\n",
     "                TA_THREAD_RUNS(c);\n                c->state = 0;\n                running = 0;\n                activeCount--;\n"),
    ("src/scripts/cob.cpp", SPEED, "    activeCount = big.activeCount;\n",
     "    activeCount = big.activeCount;\n    int inUse = 0;\n    for (int n = 0; n < 8; n++)\n"
     "        inUse += channels[n].state != 0;\n    if (inUse != activeCount)\n        ta_threads_miscounted = 1;\n"),
    ("src/map/pass_map.cpp", SPEED, "    if (left < right && top < bottom) {\n        for (int y = top; y < bottom; y++) {\n",
     "    if (left < right && top < bottom && !ta_pass_cells(this, left, top, right, bottom)) {\n"
     "        for (int y = top; y < bottom; y++) {\n"),
    ("src/map/los_lines.h", SPEED, "    void GetLosLineStep(short index, unsigned short* out1, unsigned short* out2);\n",
     "    void GetLosLineStep(short index, unsigned short* out1, unsigned short* out2)\n    {\n"
     "        const LosStep& step = (*this)[index];\n        *out1 = step.a;\n        *out2 = step.b;\n    }\n"),
    ("src/map/los_tables.cpp", SPEED,
     "void LosLine::GetLosLineStep(short index, unsigned short* out1, unsigned short* out2)\n{\n"
     "    const LosStep& step = (*this)[index];\n    *out1 = step.a;\n    *out2 = step.b;\n}\n", ""),
    ("lib/bitexact/hypot.c", SPEED, "#include \"internal.h\"\n", "#include \"internal.h\"\n#include \"ta_fast.h\"\n\n"
     "/* With the library's functions: a copy of them here would take 2.5 KB of internal RAM. */\n"
     "static bx_u64 ta_divided(bx_u64 a, bx_u64 b, int *e)\n{\n"
     "    bx_ext x, y;\n    x.m = a;\n    y.m = b;\n    x.e = y.e = 0;\n    x = bx_ext_div(x, y);\n    *e = x.e;\n    return x.m;\n}\n\n"
     "static bx_u64 ta_rooted(bx_u64 m, int odd, int *e)\n{\n"
     "    bx_ext x;\n    x.m = m;\n    x.e = odd;\n    x = bx_ext_sqrt(x);\n    *e = 0;\n    return x.m;\n}\n"),
    ("lib/bitexact/hypot.c", SPEED, "    big = xb > yb ? a : b;\n",
     "    {\n        bx_u64 quick = ta_hypot_bits(xb, yb, ta_divided, ta_rooted);\n        if (quick != 0)\n            return bx_from_bits(quick);\n    }\n"
     "    big = xb > yb ? a : b;\n"),
    # Declarations that differ from the definition. On x86 the bytes on the stack are the same.
    # The least angle of a ballistic weapon: the bits of a float, declared as an int.
    ("src/weapons/weapons.cpp", CALL, "short __stdcall SolveLaunchAngle(int dx, int dy, int dz, int a, int b);\n",
     "static inline short SolveLaunchAngle(int dx, int dy, int dz, int speed, int angleBits)\n{\n"
     "    float angle;\n    memcpy(&angle, &angleBits, sizeof angle);\n"
     "    return SolveLaunchAngle(dx, dy, dz, speed, angle);\n}\n"),
    # Where the computer player's squads look for an enemy: three ints, declared as a structure. Not inline:
    # a squad without units asks with a place that was never set, and clang would then drop its test for that.
    ("src/ai/ai_player.cpp", CALL, "// FUNCTION: 0x4071f0\nUnit* SquadManager::FindNearestEnemyUnit(int x,int y,int z)\n",
     "__declspec(noinline) Unit* SquadManager::FindNearestEnemyUnit(Vec3 pos)\n{\n"
     "    return FindNearestEnemyUnit(pos.x, pos.y, pos.z);\n}\n\n"
     "// FUNCTION: 0x4071f0\nUnit* SquadManager::FindNearestEnemyUnit(int x,int y,int z)\n"),
    ("src/debug/debug_lib.cpp", CALL,
     "    BlockMapIter* InsertHinted(BlockMapIter* out, BlockMapNode* x, BlockMapNode* y, const BlockInfo* v);\n",
     "    BlockMapIter* InsertHinted(BlockMapIter* out, BlockMapNode* x, BlockMapNode* y, const BlockInfo* v)\n    {\n"
     "        *out = InsertHinted(x, y, *v);\n        return out;\n    }\n"),
    # The harness in the badge's library, for tools/host/rvrun (TA_HARNESS=1).
    # Its block scan, which needs SSE2 and thread storage, does not work there.
    ("src/harness/block_scan.cpp", BADGE,
     "__declspec(thread) unsigned g_depth;\n__declspec(thread) unsigned g_curSite;\n__declspec(thread) const char* g_curTag;\n",
     "#ifndef __i386__\n#define __builtin_ia32_movmskps(lanes) 0xf\n#define thread_word\n#else\n"
     "#define thread_word __declspec(thread)\n#endif\n"
     "thread_word unsigned g_depth;\nthread_word unsigned g_curSite;\nthread_word const char* g_curTag;\n"),
    # The colouring of a unit that is being built.
    ("src/graphics/model_render.cpp", SPEED,
     '    for (int i = 0; i < img->width * img->height; i++) {\n'
     '        unsigned char* p = &img->pixelsOrLayers[i];\n'
     '        if (img->pixelsOrLayers[i] != img->transparency) {\n'
     '            int c;\n'
     '            if (img->scratch[i] < low)\n'
     '                c = below;\n'
     '            else if (img->scratch[i] >= level)\n'
     '                c = above;\n'
     '            else\n'
     '                c = between;\n'
     '            switch (c) {\n'
     '            case -2:\n'
     '                *p = img->transparency;\n'
     '                break;\n'
     '            case -1:\n'
     '                break;\n'
     '            default:\n'
     '                *p = c;\n'
     '            }\n'
     '        }\n'
     '    }\n',
     '    // Every value once, and four clear pixels at a time.\n'
     '    unsigned char* p = img->pixelsOrLayers;\n'
     '    const unsigned char* shade = img->scratch;\n'
     '    const unsigned char clear = img->transparency;\n'
     '    const unsigned int clear4 = clear * 0x01010101u;\n'
     '    if (above == -2) above = clear;\n'
     '    if (below == -2) below = clear;\n'
     '    if (between == -2) between = clear;\n'
     '    for (int left = img->width * img->height; left > 0; left--, p++, shade++) {\n'
     '        while (left >= 4 && ((unsigned int)p & 3) == 0 && *(unsigned int*)p == clear4) {\n'
     '            p += 4;\n'
     '            shade += 4;\n'
     '            left -= 4;\n'
     '        }\n'
     '        if (left == 0)\n'
     '            break;\n'
     '        if (*p == clear)\n'
     '            continue;\n'
     '        int c = *shade < low ? below : *shade >= level ? above : between;\n'
     '        if (c != -1)\n'
     '            *p = (unsigned char)c;\n'
     '    }\n'),
    # The game's marks between its parts also feed ta_times.cpp: a line in the
    # log every 10 seconds.
    ("src/ingame/info_panel.cpp", SPEED,
     "void FrameTimers::AccumulateProfileTime(int param_1)\n{\n    unsigned int result = GetMilliseconds();\n",
     "void FrameTimers::AccumulateProfileTime(int param_1)\n{\n    unsigned int result = GetMilliseconds();\n"
     "#ifdef TA_NO_HARNESS\n    ta_time_mark(param_1, result);\n#endif\n"),
    ("src/ingame/info_panel.cpp", SPEED,
     "    if (param_1 != 0 && param_2 != 0)\n        FlipScreen();\n    g_game->timers.AccumulateProfileTime(3);\n",
     "    g_game->timers.AccumulateProfileTime(3);\n    if (param_1 != 0 && param_2 != 0)\n        FlipScreen();\n"
     "#ifdef TA_NO_HARNESS\n    ta_time_mark(9, GetMilliseconds());\n#endif\n    g_game->timers.AccumulateProfileTime(3);\n"),
    ("src/ingame/info_panel.cpp", SPEED,
     "// FUNCTION: 0x468cf0\nvoid __stdcall DrawBattleFrame(int param_1, int param_2)\n",
     "extern \"C\" void __cdecl ta_time_mark(int part, unsigned int now);\n"
     "// FUNCTION: 0x468cf0\nvoid __stdcall DrawBattleFrame(int param_1, int param_2)\n"),
    ("src/ingame/game_dialogs.cpp", SPEED,
     "    ExpireOldestMessage();\n    AccumulateProfileTime(&g_game->timers, 8);\n",
     "    ExpireOldestMessage();\n    AccumulateProfileTime(&g_game->timers, 8);\n"
     "#ifdef TA_NO_HARNESS\n    int units = 0;\n    for (int i = 0; i < 10; i++)\n"
     "        units += g_game->players[i].unitCount;\n    ta_time_report(g_game->ticks, units);\n#endif\n"),
    ("src/ingame/game_dialogs.cpp", SPEED,
     "static inline void AccumulateProfileTime(FrameTimers* timers, int i)\n{\n    unsigned int t = GetMilliseconds();\n",
     "extern \"C\" void __cdecl ta_time_mark(int part, unsigned int now);\n"
     "static inline void AccumulateProfileTime(FrameTimers* timers, int i)\n{\n    unsigned int t = GetMilliseconds();\n"
     "#ifdef TA_NO_HARNESS\n    ta_time_mark(i, t);\n#endif\n"),
    ("src/ingame/game_dialogs.cpp", SPEED,
     "void __stdcall RunGameSteps(int showStats)\n{\n",
     "extern \"C\" void __cdecl ta_time_report(int ticks, int units);\n"
     "void __stdcall RunGameSteps(int showStats)\n{\n"),
    # --- Game time (end) ---
)

# Only with TA_BADGE=1.
LOW_MEMORY_EDITS = (
    # A full block or heap ends the program, so the game asks before it grows.
    ("src/state/block.cpp", ROOM, "void* __cdecl SimBlockBase()\n{",
     "void __cdecl SimBlockRoom(unsigned int* inUse, unsigned int* largest)\n{\n"
     "    Guard guard;\n    unsigned int most = 0;\n"
     "    for (unsigned int off = Head()->freeHead; off != 0; off = At(off)->aux) {\n"
     "        unsigned int size = At(off)->size & ~kFreeBit;\n        if (size > most)\n            most = size;\n    }\n"
     "    *inUse = Head()->inUse;\n    *largest = most;\n}\n\nvoid* __cdecl SimBlockBase()\n{"),
    ("src/units/units.cpp", ROOM, "found:\n", "found:\n    if (!ta_room_for_unit(typeId))\n        return 0;\n"),
    ("src/map/features.cpp", ROOM,
     "        return 0;\n    for (int z = 0; z < f->footprint.y; z++) {\n        Cell* c = &cell[z * g_game->width];\n"
     "        for (int x = 0; x < f->footprint.x; x++, c++) {\n            if (c->feature != 0xffff && !RemoveFeature(c, 0))",
     "        return 0;\n    if (!f->noobject && !ta_room_for_wreck(f->object))\n        return 0;\n"
     "    for (int z = 0; z < f->footprint.y; z++) {\n        Cell* c = &cell[z * g_game->width];\n"
     "        for (int x = 0; x < f->footprint.x; x++, c++) {\n            if (c->feature != 0xffff && !RemoveFeature(c, 0))"),
    ("src/game/savegame.cpp", ROOM, "        save.games = (int)FindGadgetChecked(entries, \"GAMES\");\n        BuildDataPath(",
     "        if (!ta_room_for_save()) {\n            EnableKeyCommands(gadget);\n            ClearSelectedGadget(gadget);\n            return;\n        }\n"
     "        save.games = (int)FindGadgetChecked(entries, \"GAMES\");\n        BuildDataPath("),
    ("src/frontend/options.cpp", ROOM, "        PlaySoundByName(\"Options\", 0);\n        ShowSaveGameScreen();\n",
     "        PlaySoundByName(\"Options\", 0);\n        if (!ta_room_for_save_screen()) {\n"
     "            ClearSelectedGadget(gui);\n            return;\n        }\n        ShowSaveGameScreen();\n"),
    ("src/frontend/options.cpp", ROOM, "    Layer* layer = LoadGuiLayer(&g_game->gui, \"ARMOPT.GUI\", 0x800);\n",
     "    if (!ta_room_for_menu()) {\n        g_game->ordersPanelFlags_37ebe.b0 = 0;\n        return;\n    }\n"
     "    Layer* layer = LoadGuiLayer(&g_game->gui, \"ARMOPT.GUI\", 0x800);\n"),
    # The dialogs that a key opens: the text line, what a unit is, and the one of TAB.
    ("src/ingame/game_dialogs.cpp", ROOM,
     "    int multi = (g_game->lobbyUiDirtyFlags & 0x100)\n",
     "    if (!ta_room_for_menu())\n        return;\n    int multi = (g_game->lobbyUiDirtyFlags & 0x100)\n"),
    ("src/ingame/game_dialogs.cpp", ROOM,
     "    Layer* layer = LoadGuiLayer(&g_game->gui, \"UNITINFOx.GUI\", 0x1000);\n",
     "    if (!ta_room_for_menu())\n        return;\n    Layer* layer = LoadGuiLayer(&g_game->gui, \"UNITINFOx.GUI\", 0x1000);\n"),
    ("src/ingame/game_dialogs.cpp", ROOM,
     "    g_game->lobbyUiDirtyFlags = (f & 0xff3f) | 0x20;\n",
     "    if (!ta_room_for_menu())\n        return;\n    g_game->lobbyUiDirtyFlags = (f & 0xff3f) | 0x20;\n"),
    # The mark "the menu is open" before the call, as the TAB menu has it: a refusal takes it away.
    ("src/ingame/keys.cpp", ROOM,
     "                OpenInGameOptions();\n                g_game->ordersPanelFlags_37ebe.b0 = 1;\n",
     "                g_game->ordersPanelFlags_37ebe.b0 = 1;\n                OpenInGameOptions();\n"),
    ("src/frontend/options.cpp", ROOM,
     "    if (IsCurrentGadgetNamed(gui, \"LOADGAME\")) {\n        PlaySoundByName(\"Options\", 0);\n        ShowLoadGameScreen();\n",
     "    if ((IsCurrentGadgetNamed(gui, \"LOADGAME\") || IsCurrentGadgetNamed(gui, \"PREFS\")\n"
     "         || IsCurrentGadgetNamed(gui, \"HELP\") || IsCurrentGadgetNamed(gui, \"MISSION\")) && !ta_room_for_screen()) {\n"
     "        ClearSelectedGadget(gui);\n        return;\n    }\n"
     "    if (IsCurrentGadgetNamed(gui, \"LOADGAME\")) {\n        PlaySoundByName(\"Options\", 0);\n        ShowLoadGameScreen();\n"),
    # Orders that the player adds with Shift, and builds that a factory gets.
    ("src/orders/order_list.cpp", ROOM, "    AddOrder(MissionType(kind), remove, owner, (Unit*)id, (Vec3*)pos, param_6, param_7);\n",
     "    if (remove && !ta_room_for_order())\n        return;\n"
     "    AddOrder(MissionType(kind), remove, owner, (Unit*)id, (Vec3*)pos, param_6, param_7);\n"),
    ("src/orders/order_list.cpp", ROOM, "        AddOrder(MissionType((unsigned char)kind), 1, owner, 0, 0, id, amount);\n",
     "        if (ta_room_for_order())\n"
     "            AddOrder(MissionType((unsigned char)kind), 1, owner, 0, 0, id, amount);\n"),
    ("src/frontend/frontend.cpp", ROOM, "            surface = LoadBitmapByName(name, (int)buf);\n",
     "            surface = ta_room_for_picture() ? LoadBitmapByName(name, (int)buf) : 0;\n"),
    # The list of skirmish maps.
    ("src/files/hpi.cpp", MAP_LIST, "static void FreeArchiveRecord(OPENHAPIFILE* p)\n{\n",
     "// A number that differs when an archive comes, goes or gets another size.\n"
     "unsigned int __cdecl ta_archives_key(void)\n{\n    Display* display = GetDisplay();\n"
     "    unsigned int key = 2166136261u;\n    for (int i = 0; i < display->count; i++) {\n"
     "        for (const char* p = display->files[i]->name; *p != 0; p++)\n"
     "            key = (key ^ (unsigned char)*p) * 16777619u;\n"
     "        // Most archives are closed until a file in them is read.\n"
     "        void* file = display->files[i]->fp != 0 ? display->files[i]->fp : host_file_open_read(display->files[i]->name);\n"
     "        key = (key ^ (file != 0 ? host_file_size(file) : 0)) * 16777619u;\n"
     "        if (file != 0 && file != display->files[i]->fp)\n            host_file_close(file);\n"
     "    }\n    return key;\n}\n\n"
     "static void FreeArchiveRecord(OPENHAPIFILE* p)\n{\n"),
    # The game added ten .hpi files at a time: at the first start the list missed the maps in the others.
    ("src/game/cd_check.cpp", MAP_LIST, "left = 10;", "left = 1000;"),
    ("src/frontend/map_enum.cpp", MAP_LIST, "    s.count = files.size();\n",
     "    s.count = files.size();\n    ta_maps_begin();\n    for (s.i = 0; s.i < s.count; s.i++)\n"
     "        ta_maps_name(files[s.i].data);\n    ta_maps_open();\n"),
    ("src/frontend/map_enum.cpp", MAP_LIST,
     "        TdfFile parser;\n        if (parser.LoadFile(a.path) != 0\n"
     "            && g_seams.mission->SelectSchema(3, &parser, 0) != 0) {\n",
     "        if (ta_maps_has(files[s.i].data, a.path)) {\n"),
    ("src/frontend/map_enum.cpp", MAP_LIST, "    SetCursorMode(0x13);\n",
     "    ta_maps_end(s.i >= s.count);\n    SetCursorMode(0x13);\n"),
    # A saved game.
    ("src/files/hapi_bank.cpp", SAVE, "#include \"hapi_bank.h\"\n",
     "#include \"hapi_bank.h\"\n#include \"ta_save_bank.h\"\n#define host_file_write SaveWrite\n"),
    ("src/files/hapi_bank.cpp", SAVE,
     "    h.size = host_file_seek(file, 0, HOST_SEEK_CUR) - off;\n",
     "    h.size = host_file_seek(file, 0, HOST_SEEK_CUR) - off;\n    AccountWritten(this, slot, buf);\n"),
    ("src/files/hapi_bank.cpp", SAVE,
     "int AccountBank::OpenAccount(const char* name)\n{\n    for (int i = 0; i < bank->count; i++) {\n",
     "int AccountBank::OpenAccount(const char* name)\n{\n    for (int i = FirstAccount(this, name); i < bank->count; i++) {\n"),
    ("src/game/settings_campaign.cpp", SAVE, "    file.NewBank();\n    (&file)->OpenAccount(g_summaryAccountName);\n\n    sprintf(",
     "    file.NewBank();\n    if (!ta_save_begin(&file, path, g_saveBankName)) {\n        file.CloseBank();\n"
     "        return 0;\n    }\n"
     "    (&file)->OpenAccount(g_summaryAccountName);\n\n    sprintf("),
    ("src/game/settings_campaign.cpp", SAVE, "    int result = file.SaveBank(path, g_saveBankName, 1, 0);\n",
     "    int result = ta_save_end(&file, path);\n"),
    ("src/map/plot_map.cpp", SAVE,
     "    int size = g_game->width * g_game->height;\n    unsigned char* buf = new unsigned char[size];\n"
     "    Cell* cells = g_game->cells;\n    for (int i = 0; i < size; i++) {\n        buf[i] = cells[i].metal;\n    }\n"
     "    file->OpenNamedBox(\"Plotmap\");\n    file->WriteBox(buf, size);\n    delete[] buf;\n",
     "    int size = g_game->width * g_game->height;\n    file->OpenNamedBox(\"Plotmap\");\n"
     "    unsigned char* buf = ta_save_box(file, size);\n"
     "    Cell* cells = g_game->cells;\n    for (int i = 0; i < size; i++) {\n        buf[i] = cells[i].metal;\n    }\n"),
    ("src/map/plot_map.cpp", SAVE,
     "    unsigned char* buf = new unsigned char[size];\n    if (buf) {\n        for (int i = 0; i < size; i++) {\n"
     "            buf[i] = (cells",
     "    file->OpenNamedBox(\"Plotmap\");\n    unsigned char* buf = ta_save_box(file, size);\n"
     "    if (buf) {\n        for (int i = 0; i < size; i++) {\n            buf[i] = (cells"),
    ("src/map/plot_map.cpp", SAVE,
     "        }\n        file->OpenNamedBox(\"Plotmap\");\n        file->WriteBox(buf, size);\n        delete[] buf;\n", "        }\n"),
    ("src/game/savegame.cpp", SAVE, "        SaveGameFile(g_game->saveName_38c6b, text, host_wall_seconds());\n",
     "        if (!SaveGameFile(g_game->saveName_38c6b, text, host_wall_seconds())) {\n"
     "            // Enter and Escape must close the message.\n            EnableKeyCommands(gadget);\n"
     "            ta_save_failed();\n            ClearSelectedGadget(gadget);\n            return;\n        }\n"),
    # The badge has no address space to reserve: the block has one size.
    # A match takes 2.4 MB, 22.5 bytes per map cell, 1 KB per tile picture
    # and 5 KB per unit of it (ta_map_load.cpp).
    ("src/state/block.h", LOW_MEMORY, "kSimBlockBytes = 32u << 20;", "kSimBlockBytes = 14u << 20;"),
    ("src/state/block.h", LOW_MEMORY, "kSimBlockCeilingBytes = 256u << 20;", "kSimBlockCeilingBytes = kSimBlockBytes;"),
    ("src/game/match_setup.cpp", LOW_MEMORY, "must be at least 33554432", "must be at least 14680064"),
    ("src/game/match_setup.cpp", LOW_MEMORY, "must be at most 268435456", "must be at most 14680064"),
    # Every tick a byte for each 4 map cells, 48 bytes a unit, 12 a shot.
    # The largest map that fits needs 140 KB.
    ("src/state/sim_radar.h", LOW_MEMORY, "SIM_RADAR_ARENA_BYTES = 512u << 10", "SIM_RADAR_ARENA_BYTES = 192u << 10"),
    # Units per player at most. A skirmish gets what its map leaves room for,
    # 100 or more (ta_skirmish_fits() in ta_map_load.cpp).
    ("src/game/game_state.cpp", LOW_MEMORY, "GetPreferenceInt((char *)g_unitLimitKey, 0xfa)",
     "GetPreferenceInt((char *)g_unitLimitKey, 200)"),
    # A saved game puts its own limit in the same field later.
    ("src/game/game_state.cpp", LOW_MEMORY, "    g_game->maxUnits_37eec = (unsigned short)(limit);\n",
     "    g_game->maxUnits_37eec = (unsigned short)(limit);\n    ta_unit_limit_wanted(limit);\n"),
    # The game draws a building at twice its size in this buffer and halves
    # it (Anti-Alias), so its pictures are at most 300x300. Without that step
    # the buffer takes 260 KB instead of 720 KB.
    ("src/graphics/model_render.cpp", LOW_MEMORY,
     "AllocDepthFrame(\"CompositeBuffer\", 600, 600)", "AllocDepthFrame(\"CompositeBuffer\", 360, 360)"),
    ("src/graphics/model_render.cpp", LOW_MEMORY,
     "    if ((*(Flags_37f06*)&g_game->flags_37f06).bits.antiAlias) {\n        if ((list->OwnerView()",
     "    if (false && (*(Flags_37f06*)&g_game->flags_37f06).bits.antiAlias) {\n        if ((list->OwnerView()"),
    ("src/graphics/model_render.cpp", LOW_MEMORY,
     "    if (((Flags_37f06*)&g_game->flags_37f06)->bits.antiAlias) {\n        if ((list->OwnerView()",
     "    if (false && ((Flags_37f06*)&g_game->flags_37f06)->bits.antiAlias) {\n        if ((list->OwnerView()"),
    # The backgrounds of the menus, 300 KB each, before the match loads.
    ("src/game/game_load.cpp", LOW_MEMORY, "        LoadPictureCached(\"loadgame2bg\", 0, 0, 0);\n",
     "        FreePictureCache();\n        LoadPictureCached(\"loadgame2bg\", 0, 0, 0);\n"),
    ("src/frontend/skirmish_menu.cpp", LOW_MEMORY,
     "        int n2 = g_game->playerCount;\n        int c2 = 0;\n",
     "        if (!ta_skirmish_fits(g_seams.mission->GetNameSlot(1))) {\n"
     "            OpenMessageBox(&g_game->gui, \"This map is too large for this device. Please choose a smaller map.\",\n"
     "                         0x1e0, 1, 1);\n"
     "            ClearSelectedGadget(menu);\n"
     "            return;\n"
     "        }\n\n"
     "        int n2 = g_game->playerCount;\n        int c2 = 0;\n"),
    # The game's frame keeps its memory when the size changes (port/rt/game/ta_screen.cpp).
    ("src/game/game_state.cpp", KEEP_FRAME,
     "    g_game->screen = (void*)AllocSurface(g_offscreenSurfaceName, g_game->width_37e1f,\n"
     "                                      g_game->screenHeight);\n",
     "    g_game->screen = ta_screen_make(g_game->width_37e1f, g_game->screenHeight);\n"),
    ("src/game/game_state.cpp", KEEP_FRAME, "        GameFreeThunk((int*)g_game->screen);\n", ""),
    ("src/game/game_state.cpp", KEEP_FRAME,
     "        g_game->screen = (void*)AllocSurface(g_offscreenSurfaceName, g_game->width_37e1f, g_game->screenHeight);\n",
     "        g_game->screen = ta_screen_make(g_game->width_37e1f, g_game->screenHeight);\n"),
    ("src/game/game_load.cpp", KEEP_FRAME,
     "            GameFreeThunk((void*)g_game->screen);\n            g_game->screen = 0;\n            SetRestoreSurface(0);\n"
     "            RestoreScreen();\n            host_window_place(0, 0, 0x280, 0x1e0);\n            SetResolution(0x280, 0x1e0);\n"
     "            g_game->screen = (void*)AllocSurface(\"OFFSCREEN\", g_game->width_37e1f, g_game->screenHeight);\n",
     "            g_game->screen = 0;\n            SetRestoreSurface(0);\n"
     "            RestoreScreen();\n            host_window_place(0, 0, 0x280, 0x1e0);\n            SetResolution(0x280, 0x1e0);\n"
     "            g_game->screen = ta_screen_make(g_game->width_37e1f, g_game->screenHeight);\n"),
    ("src/game/game_load.cpp", KEEP_FRAME,
     "        BuildDataPath(aux, \"palettes\", \"guipal\", \"PAL\");\n        surfaceHandle",
     "        ta_screen_reserve();\n"
     "        BuildDataPath(aux, \"palettes\", \"guipal\", \"PAL\");\n        surfaceHandle"),
    ("src/game/game_load.cpp", KEEP_FRAME,
     "            GameFreeThunk((void*)g_game->screen);\n            g_game->screen = 0;\n            SetRestoreSurface(0);\n"
     "            RestoreScreen();\n            host_window_place(0, 0, g_game->width_37f1b, g_game->height_37f1f);\n"
     "            SetResolution(g_game->width_37f1b, g_game->height_37f1f);\n"
     "            g_game->screen = (void*)AllocSurface(\"OFFSCREEN\", g_game->width_37e1f, g_game->screenHeight);\n",
     "            g_game->screen = 0;\n            SetRestoreSurface(0);\n"
     "            RestoreScreen();\n            host_window_place(0, 0, g_game->width_37f1b, g_game->height_37f1f);\n"
     "            SetResolution(g_game->width_37f1b, g_game->height_37f1f);\n"
     "            g_game->screen = ta_screen_make(g_game->width_37e1f, g_game->screenHeight);\n"),
    # The default, and the two places that put the defaults back: for all options and for the visual ones.
    ("src/game/settings.cpp", WIDE, "&Game::width_37f1b, 0x280, value);", "&Game::width_37f1b, 800, value);"),
    ("src/frontend/options.cpp", WIDE,
     "    if (!g_game->bits_2a44_1.bit2) {\n        g_game->width_37f1b = 640;\n",
     "    if (!g_game->bits_2a44_1.bit2) {\n        g_game->width_37f1b = 800;\n"),
    ("src/frontend/options.cpp", WIDE,
     ".flag.flag) {\n            g_game->width_37f1b = 640;\n", ".flag.flag) {\n            g_game->width_37f1b = 800;\n"),
)

# (declarations, files that need them at their top)
DECLARING = (
    ('#include "ta_walk.h"\n', ("src/units/units.cpp", "src/map/radar_capture.cpp", "src/ingame/selection.cpp",
                                "src/ingame/info_panel.cpp", "src/map/pass_map.cpp", "src/units/factory_index.cpp",
                                "src/map/line_of_sight_index.cpp", "src/ai/player_ai.cpp", "src/ai/ai_player.cpp",
                                "src/seams/economy_world.cpp", "src/game/scheduler.cpp", "src/map/features.cpp",
                                "src/ingame/game_dialogs.cpp")),
    ("int __cdecl ta_room_for_unit(unsigned short);\nint __cdecl ta_room_for_wreck(void*);\n",
     ("src/units/units.cpp", "src/map/features.cpp")),
    ("int __cdecl ta_room_for_save(void);\nvoid __cdecl ta_save_failed(void);\n", ("src/game/savegame.cpp",)),
    ("int __cdecl ta_save_begin(void*, const char*, const char*);\nint __cdecl ta_save_end(void*, const char*);\n",
     ("src/game/settings_campaign.cpp",)),
    ("unsigned char* __cdecl ta_save_box(void*, int);\n", ("src/map/plot_map.cpp",)),
    (DECLARE_MAP_LIST, ("src/frontend/map_enum.cpp",)),
    ("int __cdecl ta_room_for_picture(void);\n", ("src/frontend/frontend.cpp",)),
    ("int __cdecl ta_room_for_save_screen(void);\nint __cdecl ta_room_for_menu(void);\nint __cdecl ta_room_for_screen(void);\n", ("src/frontend/options.cpp",)),
    ("int __cdecl ta_room_for_menu(void);\n", ("src/ingame/game_dialogs.cpp",)),
    ("int __cdecl ta_room_for_order(void);\n", ("src/orders/order_list.cpp",)),
    ("void __cdecl ta_unit_limit_wanted(int);\n", ("src/game/game_state.cpp",)),
    (DECLARE, ("src/scripts/scripts_apply.cpp", "src/units/unit_types.cpp", "src/units/units.cpp",
               "src/units/unit_targets.cpp", "src/ingame/info_panel.cpp", "src/ingame/selection.cpp")),
    (DECLARE_SCRIPTS, ("src/scripts/unit_script_alloc.cpp", "src/scripts/cob.cpp", "src/scripts/object_state.cpp",
                       "src/units/unit_types.cpp", "src/units/units.cpp")),
    (DECLARE_SOUNDS, ("src/sound/sound.cpp",)),
    ("struct UnitDrawView;\nstruct Vec3;\nint __stdcall ta_sweet_spot(UnitDrawView*, int, Vec3*);\n", ("src/scripts/piece_queries.cpp",)),
    ("class PassMap;\nint ta_pass_cells(PassMap*, int, int, int, int);\n", ("src/map/pass_map.cpp",)),
    ("void* __cdecl ta_screen_make(int, int);\nvoid __cdecl ta_screen_reserve(void);\n",
     ("src/game/game_state.cpp", "src/game/game_load.cpp")),
    (DECLARE_FRAMES, ("src/graphics/surface.cpp", "src/gui/mouse.cpp")),
    (DECLARE_FEATURES, ("src/map/features.cpp",)),
    (DECLARE_MATCH, ("src/game/main_loop.cpp", "src/frontend/frontend.cpp", "src/frontend/campaign_menu.cpp")),
    (DECLARE_MAPS, ("src/map/line_of_sight.cpp", "src/frontend/skirmish_menu.cpp")),
)


def main() -> None:
    out = Path(sys.argv[1])
    edited: dict[str, str] = {}
    edits = EDITS + (LOW_MEMORY_EDITS if os.environ.get("TA_BADGE") == "1" else ())
    for file, reason, old, new in edits:
        text = edited.get(file) or (FORK / file).read_bytes().decode("latin-1").replace("\r\n", "\n")
        if text.count(old) != 1:
            raise SystemExit(f"overlay: {file}: {text.count(old)} places for the edit \"{reason}\"")
        edited[file] = text.replace(old, new)
    if os.environ.get("TA_CHECK_POSE") == "1":
        edited["src/scripts/object_state.h"] = (
            "#define TA_CHECK_POSE\nstruct UnitDrawView;\nvoid __cdecl ta_pose_check(UnitDrawView*);\n"
            + (FORK / "src/scripts/object_state.h").read_text())
    for declarations, files in DECLARING:
        for file in files:
            if file in edited:
                edited[file] = declarations + edited[file]
    wanted = set()
    written = 0
    for folder in FOLDERS:
        for path in sorted((FORK / folder).rglob("*")):
            if not path.is_file():
                continue
            rel = path.relative_to(FORK).as_posix()
            wanted.add(rel)
            data = edited[rel].encode("latin-1") if rel in edited else path.read_bytes()
            target = out / rel
            if target.is_file() and target.read_bytes() == data:
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
            written += 1
    for path in out.rglob("*"):
        if path.is_file() and path.relative_to(out).as_posix() not in wanted:
            path.unlink()
    print(f"overlay: {len(wanted)} files, {written} written, {len(edits)} edits in {len(edited)} files")


if __name__ == "__main__":
    main()
