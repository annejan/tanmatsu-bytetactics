// SPDX-License-Identifier: MIT
//
// The movie decoder's functions, with no decoder behind them.
//
// The game links to 15 functions of a Smacker video library
// (src/graphics/movies.cpp). The port has no decoder yet: the path layer
// hides the movie files, so the game never opens one (it checks the file's
// length first) and none of these runs. They exist so that the program
// links. Compiled on the game side: the names carry the argument sizes.

extern "C" {

int __stdcall SmackSoundEnable(void*) { return 0; }
int __stdcall SmackSoundUseDirectSound(void*) { return 0; }
void* __stdcall SmackOpen(char*, unsigned int, int) { return nullptr; }
unsigned int __stdcall SmackSoundOnOff(void*, unsigned int) { return 0; }
void __stdcall SmackGoto(void*, unsigned int) {}
void __stdcall SmackDoFrame(void*) {}
void __stdcall SmackNextFrame(void*) {}
void __stdcall SmackToBuffer(void*, unsigned int, unsigned int, unsigned int, unsigned int, unsigned int, void*) {}
int __stdcall SmackToBufferRect(void*, int) { return 0; }
unsigned int __stdcall SmackWait(void*) { return 0; }
void __stdcall SmackClose(void*) {}
void __stdcall SmackSummary(void*, void*) {}
void* __stdcall SmackBufferOpen(void*, void*, int, int, int, int) { return nullptr; }
void __stdcall SmackBufferNewPalette(void*, unsigned char*, unsigned short) {}
void __stdcall SmackColorRemap(void*, unsigned long*, unsigned long, unsigned long) {}

}
