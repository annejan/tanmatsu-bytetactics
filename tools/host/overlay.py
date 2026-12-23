#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Copy the fork's sources to a build folder and apply the port's edits.

  tools/host/overlay.py <out folder>

The fork (components/totala/btm) is a pinned submodule and is never edited.
Each edit replaces one text that must occur exactly once in its file, so a
new version of the fork that moves it stops the build here. Files that did
not change keep their time, so ninja rebuilds only what an edit touches.
"""

from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FORK = ROOT / "components/totala/btm"
FOLDERS = ("src", "include", "link", "lib", "interfaces", "cmake", "third_party/wasmtime/include")

MODELS = "models load at first use (port/rt/game/ta_model_share.cpp)"
UNIT_MODEL = "LoadNative((unsigned)((void **)g_game->types.get())[{}->unitDefIndex])"
USE_MODEL = "ta_model_use(((void **)g_game->types.get())[{}->unitDefIndex])"
DECLARE = "void* __cdecl ta_model_get(const char*);\nvoid* __cdecl ta_model_use(void*);\nvoid __cdecl ta_model_put(void*);\n"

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
    # Refilled every tick. A skirmish used 71 KB; what does not fit is left
    # out of the radar for that tick (SimCaptureAlloc counts it).
    ("src/state/sim_radar.h", "a radar buffer of 512 KB instead of 2 MB", "SIM_RADAR_ARENA_BYTES = 2u << 20",
     "SIM_RADAR_ARENA_BYTES = 512u << 10"),
)

# Files that need the declarations at their top.
DECLARING = ("src/scripts/scripts_apply.cpp", "src/units/unit_types.cpp", "src/units/units.cpp",
             "src/units/unit_targets.cpp", "src/ingame/info_panel.cpp", "src/ingame/selection.cpp")


def main() -> None:
    out = Path(sys.argv[1])
    edited: dict[str, str] = {}
    for file, reason, old, new in EDITS:
        text = edited.get(file) or (FORK / file).read_bytes().decode("latin-1").replace("\r\n", "\n")
        if text.count(old) != 1:
            raise SystemExit(f"overlay: {file}: {text.count(old)} places for the edit \"{reason}\"")
        edited[file] = text.replace(old, new)
    for file in DECLARING:
        edited[file] = DECLARE + edited[file]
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
    print(f"overlay: {len(wanted)} files, {written} written, {len(EDITS)} edits in {len(edited)} files")


if __name__ == "__main__":
    main()
