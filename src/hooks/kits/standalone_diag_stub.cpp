// The diagnostics (standalone_diag.hpp) on Linux: not there yet. standalone_diag.cpp samples the game's thread with SuspendThread/GetThreadContext and reads
// the process's memory counters through psapi; a Linux port needs a signal-driven sampler instead. Until then OT_DIAG and OT_PROFILE are reported and ignored,
// and the frame is not timed for them (start() is false, on() is false).
#include "standalone_diag.hpp"

#include <cstdio>
#include <cstdlib>

namespace opentony::kitdll::diag {

const char* call_name(Call) { return ""; }

bool start(HMODULE) {
    const char* diag = std::getenv("OT_DIAG");
    if (diag != nullptr && diag[0] != '\0' && diag[0] != '0') {
        std::printf("diag: OT_DIAG is not available on Linux yet (docs/LINUX.md); the diagnostics are off\n");
        std::fflush(stdout);
    }
    return false;
}

bool on() { return false; }

void frame(const Frame&) {}

const char* scene() { return ""; }

void profile_raw(const char* path) {
    std::printf("profile: OT_PROFILE is not available on Linux yet (docs/LINUX.md); %s is not written\n", path != nullptr ? path : "");
    std::fflush(stdout);
}

void profile_present() {}

}  // namespace opentony::kitdll::diag
