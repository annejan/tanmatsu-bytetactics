#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
"""Copy the fork's sources to a build folder and apply the port's edits.

  tools/host/overlay.py <out folder>

The fork (components/totala/btm) is a pinned submodule and is never edited.
TA_BADGE=1 in the environment adds the edits that fit the game into the
badge's memory (LOW_MEMORY_EDITS).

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
DECLARE_MATCH = ("int __cdecl ta_mission_fits(void);\nvoid __cdecl ta_match_too_large(void);\n"
                 "int __cdecl ta_match_may_start(void);\nvoid __cdecl ta_match_say_refused(void);\n")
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
     "        if (!ta_room_for_save()) {\n            ClearSelectedGadget(gadget);\n            return;\n        }\n"
     "        save.games = (int)FindGadgetChecked(entries, \"GAMES\");\n        BuildDataPath("),
    ("src/frontend/options.cpp", ROOM, "        PlaySoundByName(\"Options\", 0);\n        ShowSaveGameScreen();\n",
     "        PlaySoundByName(\"Options\", 0);\n        if (!ta_room_for_save_screen()) {\n"
     "            ClearSelectedGadget(gui);\n            return;\n        }\n        ShowSaveGameScreen();\n"),
    ("src/frontend/options.cpp", ROOM, "    Layer* layer = LoadGuiLayer(&g_game->gui, \"ARMOPT.GUI\", 0x800);\n",
     "    ta_room_for_menu();\n    Layer* layer = LoadGuiLayer(&g_game->gui, \"ARMOPT.GUI\", 0x800);\n"),
    # Orders that the player adds with Shift, and builds that a factory gets.
    ("src/orders/order_list.cpp", ROOM, "    AddOrder(MissionType(kind), remove, owner, (Unit*)id, (Vec3*)pos, param_6, param_7);\n",
     "    if (remove && !ta_room_for_order())\n        return;\n"
     "    AddOrder(MissionType(kind), remove, owner, (Unit*)id, (Vec3*)pos, param_6, param_7);\n"),
    ("src/orders/order_list.cpp", ROOM, "        AddOrder(MissionType((unsigned char)kind), 1, owner, 0, 0, id, amount);\n",
     "        if (ta_room_for_order())\n"
     "            AddOrder(MissionType((unsigned char)kind), 1, owner, 0, 0, id, amount);\n"),
    ("src/frontend/frontend.cpp", ROOM, "            surface = LoadBitmapByName(name, (int)buf);\n",
     "            surface = ta_room_for_picture() ? LoadBitmapByName(name, (int)buf) : 0;\n"),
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
)

# (declarations, files that need them at their top)
DECLARING = (
    ("int __cdecl ta_room_for_unit(unsigned short);\nint __cdecl ta_room_for_wreck(void*);\n",
     ("src/units/units.cpp", "src/map/features.cpp")),
    ("int __cdecl ta_room_for_save(void);\n", ("src/game/savegame.cpp",)),
    ("int __cdecl ta_room_for_picture(void);\n", ("src/frontend/frontend.cpp",)),
    ("int __cdecl ta_room_for_save_screen(void);\nvoid __cdecl ta_room_for_menu(void);\n", ("src/frontend/options.cpp",)),
    ("int __cdecl ta_room_for_order(void);\n", ("src/orders/order_list.cpp",)),
    ("void __cdecl ta_unit_limit_wanted(int);\n", ("src/game/game_state.cpp",)),
    (DECLARE, ("src/scripts/scripts_apply.cpp", "src/units/unit_types.cpp", "src/units/units.cpp",
               "src/units/unit_targets.cpp", "src/ingame/info_panel.cpp", "src/ingame/selection.cpp")),
    (DECLARE_SCRIPTS, ("src/scripts/unit_script_alloc.cpp", "src/scripts/cob.cpp", "src/scripts/object_state.cpp",
                       "src/units/unit_types.cpp", "src/units/units.cpp")),
    (DECLARE_SOUNDS, ("src/sound/sound.cpp",)),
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
