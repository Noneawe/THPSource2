// The diagnostics of opentony_spike_video.dll (OT_DIAG=1: the launcher's Debug mode sets it through opentony.exe; docs/LAUNCHER.md, "Diagnostics"), and the
// sampling profiler (OT_PROFILE=<file>, or the light one OT_DIAG starts). standalone_video.cpp times each frame and hands it here at the end of its present; the
// rules (scenes, slow frames, the summary's numbers) are diag_frames.hpp's. Everything goes to run.txt as `diag:` and `profile:` lines; the light profile's stacks
// go to profile.txt beside run.txt (OPENTONY_LOG_DIR). Unset, nothing is started and the frame is not timed for it.
#pragma once

#ifdef _WIN32
#include <windows.h>
#else
#include "win32_posix.h"   // HMODULE
#endif

#include <cstdint>

namespace opentony::kitdll::diag {

// the backend call that took longest in a frame (the slow-frame line names it)
enum Call : std::uint8_t {
    kCallNone, kCallBeginFrame, kCallClear, kCallViewport, kCallScissor, kCallDraw, kCallSprite, kCallTextureCreate, kCallTextureUpdate, kCallTextureDestroy,
    kCallPaletteUpdate, kCallCount
};
const char* call_name(Call call);

struct Frame {
    double ms = 0.0;            // from the end of the last present to the end of this one
    double update_ms = 0.0;     // the game's update, less the backend's calls in it (the frame limiter's wait included)
    double wait_ms = 0.0;       // of it, the frame limiter's wait
    double drawing_ms = 0.0;    // the game's drawing, less the backend's calls in it
    double video_ms = 0.0;      // the backend's calls (the present excluded)
    double texture_ms = 0.0;    // of them, the texture and palette calls
    double present_ms = 0.0;    // the present, the swap included
    double longest_call_ms = 0.0;
    Call longest_call = kCallNone;
    std::uint32_t draws = 0, texture_creates = 0, texture_updates = 0;
};

bool start(HMODULE kits);            // reads OT_DIAG; true when the diagnostics are on (the caller then times every frame and calls frame())
bool on();
void frame(const Frame& f);          // at the end of every present
const char* scene();                 // the current scene's label for the FPS log's line ("" before the first frame or with the diagnostics off)
void profile_raw(const char* path);  // OT_PROFILE=<file>: every sample's whole stack, about 1 ms apart, written to <file> at exit (scripts/play/perf/profile.py)
void profile_present();             // at the end of every present: with OT_PROFILE, where the next frame's samples start (`# frame N` lines: profile.py --frames)

}  // namespace opentony::kitdll::diag
