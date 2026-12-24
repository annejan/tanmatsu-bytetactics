// SPDX-License-Identifier: MIT
//
// The fork's test harness (src/harness), for a build without it.
//
// The game calls the harness at many places: to record what it draws, to
// write a hash of its state, to replay a match. Outside the fork's test mode
// those calls do nothing or give the live value back. This file gives the
// same answers and no more. Built with TA_HARNESS=0 (tools/host/gen_build.py)
// in place of src/harness, whose static data is 109 MB. The game's test mode
// (-testmode), -record, -blockscan and -quirks do not exist in such a build.
// Compiled on the game side.

#include "win_types.h"

#include "../../interfaces/host.h"
#include "../../interfaces/seams.h"
#include "harness/display_game.h"
#include "harness/harness.h"
#include "harness/purecall.h"
#include "harness/replay.h"
#include "quirks/quirks.h"
#include "state/sim_globals.h"
#include "util/engine_services.h"
#include "wasm/modules.h"

// port/rt: logs the call and ends the program.
extern "C" void __cdecl PurecallAmsgExit(int);

// Start and end of the program

// The random numbers of the presentation (particles, menus), which are kept
// apart from the simulation's.
static unsigned s_viewState = 1;

void __stdcall HarnessInit(char* cmdLine)
{
    InstallNativeSeams();
    ModulesHideSwitch(cmdLine);
    s_viewState = host_wall_seconds();
    Quirks set;
    char error[200];
    // As version 3.1c, with one exception: when the computer player's scouts find
    // no enemy unit, the original reads through a null pointer, and that ends the
    // game. The quirk only skips that. It changes nothing in any other case.
    if (!QuirksParse("3.1c +ai.patrol-null-enemy-skip", &set, error, sizeof error))
        QuirksParse("3.1c", &set, error, sizeof error);
    g_quirks = set;
}

void __stdcall HarnessExit() {}

extern "C" int __cdecl _purecall(void)
{
    PurecallAmsgExit(25);
    return 0;
}

// Values the game asks for: the live one comes back

unsigned __stdcall HarnessGameSeed(unsigned live) { return live; }
unsigned __stdcall HarnessCrtSeed(unsigned live) { return live; }
unsigned int __stdcall HarnessMenuTicks(unsigned int live) { return live; }
unsigned int __stdcall HarnessEndGameTicks(unsigned int live) { return live; }
unsigned int __stdcall HarnessPanelMilliseconds(unsigned int live) { return live; }
unsigned __stdcall HarnessStepsPerFrame() { return 1; }
unsigned int HarnessFrameClockElapsedMs() { return 0; }

int __stdcall HarnessViewRand()
{
    s_viewState = s_viewState * 214013 + 2531011;
    return (s_viewState >> 16) & 0x7fff;
}

// Steps of a match

void __stdcall HarnessStartSkirmish() {}
void __stdcall HarnessLoadBegins() {}
void __stdcall HarnessLoadEnded() {}
int __stdcall HarnessLoadRadarBegin() { return 0; }
void __stdcall HarnessLoadRadarEnd() {}
int __stdcall HarnessAwaitLoadAndEndFrame() { return 0; }
void __stdcall HarnessBeforeStep() {}
void __stdcall HarnessAfterStep() {}
void __stdcall HarnessPhase(int) {}
void __stdcall HarnessRecordPhase(int) {}
int __stdcall HarnessSharing() { return 0; }
void __stdcall HarnessSharePacket(const void*, int) {}
void __stdcall HarnessFrameDrawn(const unsigned char*, int, int, int, const tagPALETTEENTRY*) {}
void HarnessNoteModel(const char*, const void*) {}

// Logs of events, sounds and the interface

bool HarnessEventLogOpen() { return false; }
void HarnessEventText(const char*) {}
void __stdcall HarnessSimEventSlot(unsigned) {}
const char* HarnessSimEventPhase(unsigned) { return "outside"; }
int HarnessSimEventOtherThread(unsigned) { return 0; }
void HarnessViewEvent(unsigned, unsigned, unsigned, const unsigned*, unsigned) {}
void HarnessViewRadar(unsigned, unsigned, const unsigned char*, unsigned) {}
void __stdcall HarnessSoundEvent(const char*, int, const char*, const int*, const int*) {}
void __stdcall HarnessUiGroup(const char*, int) {}
void __stdcall HarnessUiSpeed(int) {}
void ReplayFail(const char*) {}

void __stdcall HarnessPathEvent(const PathfindingEventHeader*, unsigned int, const PathPoint*, int) {}
void __stdcall HarnessEconomyEvent(const EconomyEventHeader*, unsigned int, int) {}
void __stdcall HarnessFeaturesEvent(const FeaturesEventHeader*, unsigned int, int) {}
void __stdcall HarnessTargetingEvent(const TargetingEventHeader*, unsigned int, int) {}
void __stdcall HarnessLosRadarEvent(const LosRadarEventHeader*, unsigned int, int) {}
void __stdcall HarnessMapEvent(const MapEventHeader*, unsigned int, int) {}
void __stdcall HarnessPlayersEvent(const PlayersEventHeader*, unsigned int, int) {}
void __stdcall HarnessAiEvent(const AiEventHeader*, unsigned int, int) {}
void __stdcall HarnessWeaponsEvent(const WeaponsEventHeader*, unsigned int, int) {}
void __stdcall HarnessOrdersEvent(const OrdersEventHeader*, unsigned int, int) {}
void __stdcall HarnessMovementEvent(const MovementEventHeader*, unsigned int, int) {}
void __stdcall HarnessUnitsEvent(const UnitsEventHeader*, unsigned int, int) {}
void __stdcall HarnessScriptsEvent(const ScriptsEventHeader*, unsigned int, int) {}
void __stdcall HarnessWindMeteorsEvent(const void*, unsigned int) {}
void __stdcall HarnessCommandEvent(const void*, unsigned int) {}

// The log of what is drawn

int DlWants() { return 0; }
int DlIsOn() { return 0; }
void DlEnter() {}
void DlLeave() {}
void DlFree(const void*) {}
void DisplayLogSprite(int, Surface*, GafFrame*, int, int, int) {}
void DisplayLogQuad(void*, GafFrame*, Point*, Point*) {}
void DisplayLogBlit(Surface*, Surface*, int, int) {}
void DisplayLogCopy(Surface*, Surface*, Rect*, Point*) {}
void DisplayLogClear(Surface*, int) {}
void DisplayLogClearFrame(GafFrame*, int) {}
void DisplayLogLine(Surface*, int, int, int, int, int) {}
void DisplayLogPixel(Surface*, int, int, int) {}
void DisplayLogFade(Surface*, Rect*, int) {}
void DisplayLogFill(Surface*, Rect*, int) {}
void DisplayLogOutline(Surface*, const int*, int, int) {}
void DisplayLogGray(Surface*, Rect*) {}
void DisplayLogDither(Surface*, Rect*, int) {}
void DisplayLogCircle(Surface*, int, int, int, int) {}
void DisplayLogDashed(Surface*, int, int, int, int, int, int) {}
void DisplayLogPolygon(Surface*, Point*, int, int) {}
void DisplayLogText(Surface*, const unsigned char*, int, int, int) {}
void DisplayLogTerrain(void*) {}
void DisplayLogModel(void*, ModelState*) {}
void DisplayLogProjectile(void*, Vec3*, const void*, const short*) {}
void DisplayLogDebris(void*, const void*, int, int, int, int, const short*) {}
void DisplayLogShard(void*, Vec3*, DebrisPiece*, const short*) {}
void DisplayLogNoAngles() {}
void DisplayLogAllocSurface(Surface*, const char*) {}
void DisplayLogWritten(Surface*) {}
void DisplayLogCursorDrawing() {}
void DisplayLogCursorRestored(const unsigned char*, int, int, int, int) {}
void DisplayLogAllocFrame(GafFrame*, const char*) {}
void DisplayLogGaf(const char*, void*) {}
void DisplayLogOwnData() {}
void DisplayLog3do(const char*, Object3do*) {}
void DisplayLogFont(Font*, const char*) {}
void DisplayLogFeatureType(const char*, int) {}
void DisplayLogFrameEnd(Display*) {}
