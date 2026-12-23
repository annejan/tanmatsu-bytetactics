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

# (file, reason, old text, new text)
EDITS = (
    ("src/map/features.cpp", "one copy of a model that several features use (port/rt/game/ta_model_share.cpp)",
     "LoadAddress(LoadObject3d(file))", "LoadAddress(ta_model_get(file))"),
    ("src/map/features.cpp", "the same: free it with its last user",
     "GameFreeThunk(LoadNative((unsigned)t->object));", "ta_model_put(LoadNative((unsigned)t->object));"),
    ("src/map/features.cpp", "the two functions' declarations",
     "void FreeFeaturePool()\n{",
     "void* __cdecl ta_model_get(const char* name);\nvoid __cdecl ta_model_put(void* model);\nvoid FreeFeaturePool()\n{"),
)


def main() -> None:
    out = Path(sys.argv[1])
    edited: dict[str, str] = {}
    for file, reason, old, new in EDITS:
        text = edited.get(file) or (FORK / file).read_bytes().decode("latin-1").replace("\r\n", "\n")
        if text.count(old) != 1:
            raise SystemExit(f"overlay: {file}: {text.count(old)} places for the edit \"{reason}\"")
        edited[file] = text.replace(old, new)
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
