// SPDX-License-Identifier: MIT
//
// The game's module runtime for a build with native modules only.
//
// The fork can run parts of the game as WebAssembly modules (src/wasm, on
// wasmtime). The port leaves that runtime out. This file gives the rest of
// the game the functions it calls in it, with the answers of a run with
// -modules=native. Compiled on the game side.

#include <ctype.h>
#include <string.h>

#include "interfaces/host.h"
#include "state/load_data.h"
#include "wasm/modules.h"
#include "wasm/presentation_glue.h"

namespace {

// No shared module memory: base stays null, which is how callers tell.
ModuleMemory s_none;

}

const ModuleMemory* __stdcall ModulesMemory()
{
    return &s_none;
}

wl_loader* __stdcall ModulesLoader()
{
    return nullptr;
}

void __stdcall ModulesFatal(const char* text)
{
    host_log(text);
    host_log("\n");
    host_fatal(nullptr, "Total Annihilation", text);
}

void __stdcall ModulesFatalOf(const char*, const char*, const char* text)
{
    ModulesFatal(text);
}

// Blanks "-modules=<value>" out of the command line, so that the game's own
// option parser does not meet it.
void __stdcall ModulesHideSwitch(char* cmdLine)
{
    static const char name[] = "modules=";
    char* p = cmdLine;
    while (*p != '\0') {
        bool first = p == cmdLine || isspace((unsigned char)p[-1]);
        if (first && (*p == '-' || *p == '/') && _strnicmp(p + 1, name, sizeof name - 1) == 0) {
            while (*p != '\0' && !isspace((unsigned char)*p))
                *p++ = ' ';
        } else {
            p++;
        }
    }
}

void __stdcall ModulesCheckStatics(unsigned tick)
{
    LoadDataCheck(tick);
}

int __stdcall GlueDeferFatal(const char*)
{
    return 0;
}

PhFeed* PresentationModuleFeedOpen(const char*, const PhHeader*, const char** error)
{
    *error = "this build has no WebAssembly module runtime";
    return nullptr;
}
