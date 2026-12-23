// SPDX-License-Identifier: MIT
//
// Functions that only the badge build's compiler tables name.
//
// The game's six order target classes are __declspec(novtable): their
// constructors set the table by hand, to one of src/data/vtables.cpp. clang
// has that attribute for x86 and ARM only. For RISC-V it also makes its own
// table for each class and stores it at the start of the constructor. The
// constructor's body then stores the game's table, before any call through
// it, so the compiler's tables are never used. They do name three functions
// that no source defines, because the original has none. The three here
// carry those names, and end the program if anything ever reaches them.
// Compiled on the game side. Empty on x86.

#ifndef __i386__

#include "harness/purecall.h"

extern "C" {

int __cdecl ta_no_order_fx_end() __asm__("??1OrderFx@@UAA@XZ");
int __cdecl ta_no_path_order_end() __asm__("??1PathOrder@@UAA@XZ");
int __cdecl ta_no_order_fx_save() __asm__("?SerializeToSave@OrderFx@@UAAHPAUOrder@@PAVHapiBank@@PAD@Z");

int __cdecl ta_no_order_fx_end() { return _purecall(); }
int __cdecl ta_no_path_order_end() { return _purecall(); }
int __cdecl ta_no_order_fx_save() { return _purecall(); }

}

#endif
