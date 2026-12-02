// The diagnostics (standalone_diag.hpp; docs/LAUNCHER.md, "Diagnostics"). With OT_DIAG=1, at the end of every present:
//  - the scene (diag_frames.hpp): a `diag: scene` line when it changes, with the first frame's time (a load ends in it), the video memory and the process's memory;
//  - a slow frame (twice the recent median, at least 16.7 ms) gets a `diag: slow frame` line: where its time went, the backend call that took longest, what the
//    backend did in it (textures made, mip chains, pack pictures, shaders, driver messages) and the frames before it. At most kSlowLines a scene; the rest are counted;
//  - the driver's debug messages (sdl_video_gl.cpp, options.diagnostics), the first of each kind, as `diag: driver message` lines;
//  - when the scene ends (and at exit), its summary: the played frames' percentiles and counts over 8.8, 16.7 and 33 ms, the mean frame split, what the backend did,
//    the memory then and now, and the light profile's share by module;
//  - the light profiler: the game's thread sampled every 10 ms (OT_DIAG_PROFILE=<ms>, 0 none), the stacks counted by scene and written to profile.txt
//    (OPENTONY_LOG_DIR) as each scene ends, with the time the sampling held the game's thread (its cost: under Wine a sample holds it about 0.3 ms, 4 ms apart
//    that was 7% of a frame; on Windows a suspend is far cheaper).
// The diagnostics read the game's words (through ot_standalone_scene_words) and never write one: the run is the same run with them on.
#include "standalone_diag.hpp"

#include "diag_frames.hpp"

#include "../../hal/sdl/sdl_video.h"

#include <psapi.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace opentony::kitdll::diag {

namespace {

constexpr int kSlowLines = 60;        // slow-frame lines a scene; later ones are counted only
constexpr std::size_t kBefore = 12;   // frames shown before a slow one

// ---- the sampling profiler --------------------------------------------------------------------------------------------------------------------------------
// A thread suspends the game's thread, reads its registers and walks up to 24 return addresses with the PE unwind tables (x86-64; the 32-bit build keeps the
// instruction pointer only), into memory made beforehand (a suspended thread may hold the heap lock). Raw (OT_PROFILE=<file>): every sample kept, about 1 ms apart,
// written at exit as `module+offset ...` lines (the leaf first). Light (OT_DIAG): every 10 ms, the same stacks counted, by scene, and written as each scene ends as
// `count module+offset ...` lines under a `# scene` line; scripts/play/perf/profile.py names both from the DLLs' symbols.
constexpr int kDepth = 24;
struct Stack {
    std::uint64_t at[kDepth];
    std::uint8_t depth;
    std::int64_t when;   // the performance counter when it was taken (the raw profile's .times file)
};

struct StackHash {
    std::size_t operator()(const std::pair<int, std::vector<std::uint64_t>>& key) const noexcept {
        std::uint64_t h = 1469598103934665603ull ^ static_cast<std::uint64_t>(key.first);
        for (const std::uint64_t a : key.second) {
            h = (h ^ a) * 1099511628211ull;
        }
        return static_cast<std::size_t>(h);
    }
};
using Counts = std::unordered_map<std::pair<int, std::vector<std::uint64_t>>, std::uint32_t, StackHash>;

struct Sampler {
    bool light = false;
    DWORD interval_ms = 1;
    HANDLE game = nullptr;
    HANDLE thread = nullptr;
    volatile bool stop = false;
    // raw
    static constexpr std::size_t kCapacity = 400000;
    std::vector<Stack> samples;
    std::size_t count = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> frame_starts;   // (sample count, the frame that starts there) at the end of each present
    std::string path;
    // light: the counts of the scene being played; a finished scene's are handed to the sampler's thread to write
    CRITICAL_SECTION lock;
    Counts counts;
    std::size_t distinct_cap = 200000;
    std::uint64_t overflow = 0;
    volatile int scene = 0;                  // the scene a sample counts for
    std::string scene_label;
    std::vector<std::pair<std::string, Counts>> to_write;   // (header, counts), written by the sampler's thread
    std::uint64_t scene_samples = 0;
    std::int64_t held_ticks = 0;             // light: the time the game's thread was held (suspended) by the scene's samples
} g_sampler;
LARGE_INTEGER g_sample_frequency = {};

bool take_sample(Stack& sample, std::int64_t* held = nullptr) {
    LARGE_INTEGER from, to;
    QueryPerformanceCounter(&from);
    sample.when = from.QuadPart;
    if (SuspendThread(g_sampler.game) == static_cast<DWORD>(-1)) {
        return false;
    }
    CONTEXT context = {};
    context.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    sample.depth = 0;
    if (GetThreadContext(g_sampler.game, &context)) {
#if defined(_WIN64)
        for (int level = 0; level < kDepth && context.Rip != 0; ++level) {
            sample.at[sample.depth++] = context.Rip;
            DWORD64 image = 0;
            const RUNTIME_FUNCTION* entry = RtlLookupFunctionEntry(context.Rip, &image, nullptr);
            if (entry == nullptr) {   // a leaf without unwind data: the return address is at the stack pointer
                context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
                context.Rsp += 8;
                continue;
            }
            void* handler_data = nullptr;
            DWORD64 frame = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, context.Rip, const_cast<RUNTIME_FUNCTION*>(entry), &context, &handler_data, &frame, nullptr);
        }
#else
        sample.at[sample.depth++] = context.Eip;
#endif
    }
    ResumeThread(g_sampler.game);
    QueryPerformanceCounter(&to);
    if (held != nullptr) {
        *held = to.QuadPart - from.QuadPart;
    }
    return sample.depth != 0;
}

// module+offset names: VirtualQuery gives the module's base, a small cache its file name
struct ModuleNames {
    std::map<std::uint64_t, std::string> by_base;
    std::string module_of(std::uint64_t address, std::uint64_t* base_out) {
        MEMORY_BASIC_INFORMATION info = {};
        std::uint64_t base = 0;
        if (VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof info) != 0) {
            base = reinterpret_cast<std::uint64_t>(info.AllocationBase);
        }
        *base_out = base;
        auto found = by_base.find(base);
        if (found != by_base.end()) {
            return found->second;
        }
        char file[MAX_PATH] = "?";
        if (base == 0 || GetModuleFileNameA(reinterpret_cast<HMODULE>(base), file, sizeof file) == 0) {
            std::strcpy(file, "?");
        }
        const char* slash = std::strrchr(file, '\\');
        return by_base[base] = slash != nullptr ? slash + 1 : file;
    }
    std::string name(std::uint64_t address) {
        std::uint64_t base = 0;
        const std::string module = module_of(address, &base);
        char text[MAX_PATH + 32];
        std::snprintf(text, sizeof text, "%s+%llx", module.c_str(), static_cast<unsigned long long>(address - base));
        return text;
    }
};
ModuleNames g_names;   // the sampler's thread's while it runs, the exit's after

std::string log_dir_file(const char* name) {
    char dir[MAX_PATH * 2] = {};
    const DWORD got = GetEnvironmentVariableA("OPENTONY_LOG_DIR", dir, sizeof dir);
    std::string path = got != 0 && got < sizeof dir ? std::string(dir) : std::string(".");
    if (!path.empty() && path.back() != '\\' && path.back() != '/') {
        path += '\\';
    }
    return path + name;
}

// one scene's counts appended to profile.txt, and a run.txt line with the leaf's share by module
void write_counts(const std::string& header, const Counts& counts) {
    static bool first = true;
    const std::string path = log_dir_file("profile.txt");
    std::FILE* out = std::fopen(path.c_str(), first ? "wb" : "ab");
    if (out == nullptr) {
        return;
    }
    if (first) {
        std::fputs("# THPSource2 light profile v1: `count module+offset ...` a distinct stack (the leaf first), under the `# scene` line it was "
                   "taken in. scripts/play/perf/profile.py profile.txt --dir <Build folder of the same build> names them\n",
                   out);
        first = false;
    }
    std::uint64_t total = 0;
    std::map<std::string, std::uint64_t> leaf_by_module;
    for (const auto& [key, count] : counts) {
        total += count;
        std::uint64_t base = 0;
        leaf_by_module[key.second.empty() ? std::string("?") : g_names.module_of(key.second[0], &base)] += count;
    }
    std::fprintf(out, "# scene %s | %llu samples\n", header.c_str(), static_cast<unsigned long long>(total));   // header: "N label | every 10 ms, ..."
    for (const auto& [key, count] : counts) {
        std::fprintf(out, "%u", static_cast<unsigned>(count));
        for (const std::uint64_t address : key.second) {
            std::fputc(' ', out);
            std::fputs(g_names.name(address).c_str(), out);
        }
        std::fputc('\n', out);
    }
    std::fclose(out);
    std::vector<std::pair<std::uint64_t, std::string>> shares;
    for (const auto& [module, count] : leaf_by_module) {
        shares.emplace_back(count, module);
    }
    std::sort(shares.rbegin(), shares.rend());
    std::string text;
    for (std::size_t k = 0; k < shares.size() && k < 6; ++k) {
        char part[160];
        std::snprintf(part, sizeof part, "%s%s %.0f%%", k == 0 ? "" : ", ", shares[k].second.c_str(),
                      total != 0 ? 100.0 * static_cast<double>(shares[k].first) / static_cast<double>(total) : 0.0);
        text += part;
    }
    std::printf("profile: %s: %llu samples in profile.txt; the leaf by module: %s\n", header.c_str(), static_cast<unsigned long long>(total), text.c_str());
    std::fflush(stdout);
}

DWORD WINAPI sampler_thread(void*) {
    Stack sample;
    while (!g_sampler.stop) {
        Sleep(g_sampler.interval_ms);
        if (!g_sampler.light) {
            if (g_sampler.count < g_sampler.samples.size() && take_sample(g_sampler.samples[g_sampler.count])) {
                ++g_sampler.count;
            }
            continue;
        }
        std::int64_t held = 0;
        if (take_sample(sample, &held)) {   // the game's thread runs again before anything is allocated
            EnterCriticalSection(&g_sampler.lock);
            g_sampler.held_ticks += held;
            std::pair<int, std::vector<std::uint64_t>> key(g_sampler.scene, std::vector<std::uint64_t>(sample.at, sample.at + sample.depth));
            auto found = g_sampler.counts.find(key);
            if (found != g_sampler.counts.end()) {
                ++found->second;
            } else if (g_sampler.counts.size() < g_sampler.distinct_cap) {
                g_sampler.counts.emplace(std::move(key), 1u);
            } else {
                ++g_sampler.overflow;
            }
            ++g_sampler.scene_samples;
            LeaveCriticalSection(&g_sampler.lock);
        }
        std::vector<std::pair<std::string, Counts>> pending;
        EnterCriticalSection(&g_sampler.lock);
        pending.swap(g_sampler.to_write);
        LeaveCriticalSection(&g_sampler.lock);
        for (const auto& [header, counts] : pending) {
            write_counts(header, counts);   // on this thread: the game's is not held up by the file
        }
    }
    return 0;
}

void raw_write() {
    g_sampler.stop = true;
    if (g_sampler.thread != nullptr) {
        WaitForSingleObject(g_sampler.thread, 2000);
    }
    std::FILE* out = std::fopen(g_sampler.path.c_str(), "wb");
    if (out == nullptr) {
        return;
    }
    std::size_t next_frame = 0;
    for (std::size_t i = 0; i < g_sampler.count; ++i) {
        while (next_frame < g_sampler.frame_starts.size() && g_sampler.frame_starts[next_frame].first <= i) {
            std::fprintf(out, "# frame %u\n", static_cast<unsigned>(g_sampler.frame_starts[next_frame].second));   // the samples below are that frame's
            ++next_frame;
        }
        const Stack& sample = g_sampler.samples[i];
        for (int k = 0; k < sample.depth; ++k) {
            std::fputs(k == 0 ? "" : " ", out);
            std::fputs(g_names.name(sample.at[k]).c_str(), out);
        }
        std::fputc('\n', out);
    }
    std::fclose(out);
    if (std::FILE* times = std::fopen((g_sampler.path + ".times").c_str(), "wb")) {   // each sample's time in microseconds, one a line, in the same order
        for (std::size_t i = 0; i < g_sampler.count; ++i) {
            std::fprintf(times, "%.1f\n", static_cast<double>(g_sampler.samples[i].when) * 1e6 / static_cast<double>(g_sample_frequency.QuadPart));
        }
        std::fclose(times);
    }
    std::printf("profile: %zu samples written to %s\n", g_sampler.count, g_sampler.path.c_str());
}

bool sampler_start(bool light) {
    g_sampler.light = light;
    QueryPerformanceFrequency(&g_sample_frequency);
    if (light) {
        const char* wanted = std::getenv("OT_DIAG_PROFILE");
        const long ms = wanted != nullptr && *wanted != '\0' ? std::strtol(wanted, nullptr, 10) : 10;
        g_sampler.interval_ms = static_cast<DWORD>(ms < 1 ? 1 : ms > 1000 ? 1000 : ms);
    } else {
        g_sampler.interval_ms = 1;
    }
    if (!light) {
        g_sampler.samples.resize(Sampler::kCapacity);
    } else {
        InitializeCriticalSection(&g_sampler.lock);
    }
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_sampler.game, THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, 0)) {
        return false;
    }
    g_sampler.thread = CreateThread(nullptr, 0, &sampler_thread, nullptr, 0, nullptr);
    return g_sampler.thread != nullptr;
}

// the scene's counts handed over (at the scene's end), and the next scene's number set; `now` writes them on this thread (the exit: the sampler's is gone)
void sampler_scene_end(const std::string& header, int next_scene, bool now, double scene_seconds) {
    if (!g_sampler.light || g_sampler.thread == nullptr) {
        return;
    }
    if (now) {
        // at exit the sampler's thread has been ended, perhaps inside the lock: then the counts are not touched
        if (!TryEnterCriticalSection(&g_sampler.lock)) {
            return;
        }
    } else {
        EnterCriticalSection(&g_sampler.lock);
    }
    Counts counts;
    counts.swap(g_sampler.counts);
    char held[96];
    std::snprintf(held, sizeof held, " | every %u ms, the game's thread held %.1f ms in all (%.2f%% of the scene)", static_cast<unsigned>(g_sampler.interval_ms),
                  static_cast<double>(g_sampler.held_ticks) * 1000.0 / static_cast<double>(g_sample_frequency.QuadPart),
                  scene_seconds > 0.0 ? static_cast<double>(g_sampler.held_ticks) * 100.0 / static_cast<double>(g_sample_frequency.QuadPart) / scene_seconds : 0.0);
    const std::string full = header + held;
    g_sampler.held_ticks = 0;
    g_sampler.scene = next_scene;
    g_sampler.scene_samples = 0;
    if (!now && !counts.empty()) {
        g_sampler.to_write.emplace_back(full, std::move(counts));
    }
    LeaveCriticalSection(&g_sampler.lock);
    if (now && !counts.empty()) {
        write_counts(full, counts);
    }
}

// ---- the frames -----------------------------------------------------------------------------------------------------------------------------------------------
bool g_on = false;
void(__cdecl* g_scene_words)(std::uint32_t*) = nullptr;
LARGE_INTEGER g_frequency = {}, g_started = {};
std::uint64_t g_frame_number = 0;

struct Memory {
    int kind = 0;
    std::int32_t total_mb = -1, free_mb = -1, evictions = -1, evicted_mb = -1;
    double private_mb = 0.0, peak_working_mb = 0.0;
    double gpu_age_s = 0.0;   // how long ago the video memory was read
};

// The video memory, read only in an ordinary frame (gpu_memory_refresh): the query waits for the driver's thread, which is 50-120 ms behind just after a load, and a scene
// changes in exactly that frame (asked there, the diagnostics made the 50-60 ms "game update" they reported after every level's load; the rig, 2026-12-01). The scene lines
// show the last reading and its age.
struct GpuMemory {
    int kind = 0;
    std::int32_t total_mb = -1, free_mb = -1, evictions = -1, evicted_mb = -1;
    double read_s = -1.0;   // when, seconds since the start; negative: never
} g_gpu_memory;
double seconds_since_start();

void gpu_memory_read() {
    GpuMemory& g = g_gpu_memory;
    g.kind = ot_hal_sdl_video_gl_memory(&g.total_mb, &g.free_mb, &g.evictions, &g.evicted_mb);
    g.read_s = seconds_since_start();
}

Memory memory_now(bool with_gpu) {
    Memory m;
    if (with_gpu && g_gpu_memory.read_s >= 0.0) {
        m.kind = g_gpu_memory.kind;
        m.total_mb = g_gpu_memory.total_mb;
        m.free_mb = g_gpu_memory.free_mb;
        m.evictions = g_gpu_memory.evictions;
        m.evicted_mb = g_gpu_memory.evicted_mb;
        m.gpu_age_s = seconds_since_start() - g_gpu_memory.read_s;
    }
    using Query = BOOL(WINAPI*)(HANDLE, PPROCESS_MEMORY_COUNTERS, DWORD);
    static const auto query = reinterpret_cast<Query>(GetProcAddress(GetModuleHandleA("kernel32.dll"), "K32GetProcessMemoryInfo"));
    PROCESS_MEMORY_COUNTERS_EX counters = {};
    counters.cb = sizeof counters;
    if (query != nullptr && query(GetCurrentProcess(), reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&counters), sizeof counters)) {
        // the commit charge: PrivateUsage, or PagefileUsage, the same number on Windows, where a system leaves the first 0 (Wine)
        m.private_mb = static_cast<double>(counters.PrivateUsage != 0 ? counters.PrivateUsage : counters.PagefileUsage) / 1048576.0;
        m.peak_working_mb = static_cast<double>(counters.PeakWorkingSetSize) / 1048576.0;
    }
    return m;
}

std::string memory_text(const Memory& m) {
    char text[256];
    if (m.kind == 1) {
        std::snprintf(text, sizeof text, "video memory %d MB free of %d (evictions %d, %d MB evicted; read %.1f s before), process %.0f MB private (peak working set %.0f MB)",
                      m.free_mb, m.total_mb, m.evictions, m.evicted_mb, m.gpu_age_s, m.private_mb, m.peak_working_mb);
    } else if (m.kind == 2) {
        std::snprintf(text, sizeof text, "video memory %d MB free (read %.1f s before), process %.0f MB private (peak working set %.0f MB)", m.free_mb, m.gpu_age_s, m.private_mb,
                      m.peak_working_mb);
    } else {
        std::snprintf(text, sizeof text, "process %.0f MB private (peak working set %.0f MB)", m.private_mb, m.peak_working_mb);
    }
    return text;
}

// the backend's counts at a moment, for what a frame or a scene did
struct Backend {
    std::uint32_t mips = 0, pack_hits = 0, shaders = 0, messages = 0, errors = 0, performance = 0, gpu_frames = 0;
    std::uint64_t mip_us = 0, pack_us = 0, shader_us = 0, swap_us = 0, gpu_us = 0;
};

Backend backend_now() {
    const OtHalVideoStats* s = ot_hal_sdl_video_stats();
    Backend b;
    b.mips = s->mip_builds;
    b.pack_hits = s->pack_hits;
    b.shaders = s->shader_compiles;
    b.messages = s->driver_messages;
    b.errors = s->driver_errors;
    b.performance = s->driver_performance;
    b.gpu_frames = s->gpu_frames;
    b.mip_us = s->mip_us;
    b.pack_us = s->pack_us;
    b.shader_us = s->shader_us;
    b.swap_us = s->swap_us;
    b.gpu_us = s->gpu_us;
    return b;
}

// b less a, each counter on its own (a backend restart, a mode change, starts its counters again: a counter that went back counts from 0)
Backend since(const Backend& a, const Backend& b) {
    const auto d32 = [](std::uint32_t from, std::uint32_t to) { return to >= from ? to - from : to; };
    const auto d64 = [](std::uint64_t from, std::uint64_t to) { return to >= from ? to - from : to; };
    Backend d;
    d.mips = d32(a.mips, b.mips);
    d.pack_hits = d32(a.pack_hits, b.pack_hits);
    d.shaders = d32(a.shaders, b.shaders);
    d.messages = d32(a.messages, b.messages);
    d.errors = d32(a.errors, b.errors);
    d.performance = d32(a.performance, b.performance);
    d.gpu_frames = d32(a.gpu_frames, b.gpu_frames);
    d.mip_us = d64(a.mip_us, b.mip_us);
    d.pack_us = d64(a.pack_us, b.pack_us);
    d.shader_us = d64(a.shader_us, b.shader_us);
    d.swap_us = d64(a.swap_us, b.swap_us);
    d.gpu_us = d64(a.gpu_us, b.gpu_us);
    return d;
}

struct SceneState {
    Scene scene;
    int number = 0;
    std::uint64_t first_frame_number = 0;
    double first_frame_ms = 0.0;
    double started_s = 0.0;
    SceneFrames frames;
    RecentFrames recent;       // the played frames, for the slow-frame rule
    int slow_shown = 0, slow_counted = 0;
    // the played frames' split, summed
    double update = 0.0, wait = 0.0, drawing = 0.0, video = 0.0, texture = 0.0, present = 0.0;
    std::uint64_t texture_creates = 0, texture_updates = 0;
    Backend backend_at_start;
    Memory memory_at_start;
} g_scene;

Backend g_backend_last;   // at the last frame's end

double seconds_since_start() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart - g_started.QuadPart) / static_cast<double>(g_frequency.QuadPart);
}

std::string scene_header(const SceneState& s) {
    char text[160];
    std::snprintf(text, sizeof text, "%d %s", s.number, s.scene.label.c_str());
    return text;
}

void end_scene(bool at_exit) {
    SceneState& s = g_scene;
    if (s.scene.kind == SceneKind::kNone) {
        return;
    }
    const Backend did = since(s.backend_at_start, backend_now());
    const Memory memory = memory_now(!at_exit);   // no GL call at exit: the context may be gone
    std::printf("diag: scene %d end: %s | %s\n", s.number, s.scene.label.c_str(), frames_text(s.frames).c_str());
    const double played = static_cast<double>(s.frames.played());
    if (s.frames.frames() < 30 && s.slow_counted == 0 && did.messages == 0) {   // a scene of a moment (the menu a quick start passes through): its line is enough
        std::fflush(stdout);
        sampler_scene_end(scene_header(s), s.number + 1, at_exit, seconds_since_start() - s.started_s);
        return;
    }
    if (played > 0.0) {
        std::printf("diag:   mean of the played frames: game update %.2f (frame limiter wait %.2f), game drawing %.2f, video calls %.2f (textures %.2f), present %.2f (swap %.2f) | GPU %.2f a frame (%u frames timed)\n",
                    (s.update - s.wait) / played, s.wait / played, s.drawing / played, s.video / played, s.texture / played, s.present / played,
                    static_cast<double>(did.swap_us) / 1000.0 / played, did.gpu_frames != 0 ? static_cast<double>(did.gpu_us) / 1000.0 / did.gpu_frames : 0.0,
                    static_cast<unsigned>(did.gpu_frames));
    }
    std::printf("diag:   in the scene: first frame %.2f ms, %d slow frames (%d shown); textures %llu made, %llu updated; mip chains %u (%.0f ms); pack pictures %u (%.0f ms); "
                "shaders %u (%.0f ms); driver messages %u (errors %u, performance %u)\n",
                s.first_frame_ms, s.slow_counted, s.slow_shown, static_cast<unsigned long long>(s.texture_creates), static_cast<unsigned long long>(s.texture_updates),
                static_cast<unsigned>(did.mips), static_cast<double>(did.mip_us) / 1000.0, static_cast<unsigned>(did.pack_hits), static_cast<double>(did.pack_us) / 1000.0,
                static_cast<unsigned>(did.shaders), static_cast<double>(did.shader_us) / 1000.0, static_cast<unsigned>(did.messages), static_cast<unsigned>(did.errors),
                static_cast<unsigned>(did.performance));
    std::printf("diag:   memory: at the start %s; now %s\n", memory_text(s.memory_at_start).c_str(), memory_text(memory).c_str());
    std::fflush(stdout);
    sampler_scene_end(scene_header(s), s.number + 1, at_exit, seconds_since_start() - s.started_s);
}

void begin_scene(const Scene& scene, const Frame& f) {
    SceneState& s = g_scene;
    const int number = s.number + 1;
    s = SceneState{};
    s.scene = scene;
    s.number = number;
    s.first_frame_number = g_frame_number;
    s.first_frame_ms = f.ms;
    s.started_s = seconds_since_start();
    s.backend_at_start = backend_now();
    s.memory_at_start = memory_now(true);
    g_sampler.scene_label = scene.label;
    std::printf("diag: scene %d: %s | frame %llu, %.1f s since the start | first frame %.2f ms | %s\n", number, scene.label.c_str(),
                static_cast<unsigned long long>(g_frame_number), s.started_s, f.ms, memory_text(s.memory_at_start).c_str());
    std::fflush(stdout);
}

void slow_frame(const Frame& f, double median, bool first) {
    SceneState& s = g_scene;
    ++s.slow_counted;
    if (s.slow_shown >= kSlowLines) {
        return;
    }
    ++s.slow_shown;
    const Backend now = backend_now();
    const Backend did = since(g_backend_last, now);
    std::string before;
    for (const double ms : s.recent.last(kBefore)) {
        char part[16];
        std::snprintf(part, sizeof part, " %.1f", ms);
        before += part;
    }
    std::printf("diag: slow frame %llu (%.1f s into scene %d, %s)%s: %.2f ms (median %.2f) | game update %.2f (frame limiter wait %.2f), game drawing %.2f | "
                "video calls %.2f (textures %.2f: %u made, %u updated; %u draws), present %.2f (swap %.2f) | longest call %s %.2f ms | mip chains %u (%.1f ms), "
                "pack pictures %u (%.1f ms), shaders %u (%.1f ms), driver messages %u | before:%s\n",
                static_cast<unsigned long long>(g_frame_number), seconds_since_start() - s.started_s, s.number, s.scene.label.c_str(), first ? " (the scene's first)" : "",
                f.ms, median, f.update_ms - f.wait_ms, f.wait_ms, f.drawing_ms, f.video_ms, f.texture_ms, static_cast<unsigned>(f.texture_creates),
                static_cast<unsigned>(f.texture_updates), static_cast<unsigned>(f.draws), f.present_ms, static_cast<double>(did.swap_us) / 1000.0,
                call_name(f.longest_call), f.longest_call_ms, static_cast<unsigned>(did.mips), static_cast<double>(did.mip_us) / 1000.0,
                static_cast<unsigned>(did.pack_hits), static_cast<double>(did.pack_us) / 1000.0, static_cast<unsigned>(did.shaders),
                static_cast<double>(did.shader_us) / 1000.0, static_cast<unsigned>(did.messages), before.empty() ? " -" : before.c_str());
    std::fflush(stdout);
}

void driver_messages() {
    char text[400];
    int shown = 0;
    while (shown < 8 && ot_hal_sdl_video_gl_driver_message(text, sizeof text) != 0) {
        std::printf("diag: driver message (frame %llu, %s): %s\n", static_cast<unsigned long long>(g_frame_number), g_scene.scene.label.c_str(), text);
        ++shown;
    }
    if (shown != 0) {
        std::fflush(stdout);
    }
}

void at_exit() {
    if (!g_on) {
        return;
    }
    g_on = false;
    g_sampler.stop = true;
    if (g_sampler.thread != nullptr) {
        WaitForSingleObject(g_sampler.thread, 1000);   // a return from main: it may be writing a scene; ExitProcess: it is gone already
    }
    end_scene(true);
}

}  // namespace

const char* call_name(Call call) {
    static const char* const kNames[kCallCount] = {"none", "begin_frame", "clear", "set_viewport", "set_scissor", "draw", "draw_sprite", "texture_create",
                                                   "texture_update", "texture_destroy", "palette_update"};
    return call < kCallCount ? kNames[call] : "?";
}

bool start(HMODULE kits) {
    const char* flag = std::getenv("OT_DIAG");
    if (flag == nullptr || *flag == '\0' || std::strcmp(flag, "0") == 0) {
        return false;
    }
    g_on = true;
    QueryPerformanceFrequency(&g_frequency);
    QueryPerformanceCounter(&g_started);
    g_scene_words = reinterpret_cast<decltype(g_scene_words)>(GetProcAddress(kits, "ot_standalone_scene_words"));
    const char* profile = std::getenv("OT_DIAG_PROFILE");   // 0: no light profile
    const bool light = g_sampler.thread == nullptr && !(profile != nullptr && std::strcmp(profile, "0") == 0);   // OT_PROFILE=<file> (raw) wins
    const bool sampling = light && sampler_start(true);
    std::printf("diag: on (OT_DIAG): scenes, slow frames, scene summaries, driver messages%s; every frame is timed, which the times include%s\n",
                sampling ? ", the light profile (profile.txt)" : "", g_scene_words == nullptr ? "; the standalone DLL has no ot_standalone_scene_words (no scenes)" : "");
    std::fflush(stdout);
    std::atexit(&at_exit);
    return true;
}

bool on() { return g_on; }

const char* scene() { return g_on ? g_scene.scene.label.c_str() : ""; }

void frame(const Frame& f) {
    if (!g_on) {
        return;
    }
    ++g_frame_number;
    if (g_frame_number == 1) {
        gpu_memory_read();   // the program's first frame: nothing loaded behind it yet
    }
    SceneWords w;
    if (g_scene_words != nullptr) {
        std::uint32_t words[10] = {};
        g_scene_words(words);
        w.loop_exit = words[0];
        w.player = words[1];
        w.level = static_cast<std::int32_t>(words[2]);
        w.mode = words[3];
        w.players = words[4];
        w.demo = words[5];
        w.replay = words[6];
        w.status = words[7];
        w.paused = words[8];
        w.pause2 = words[9];
    }
    const Scene scene = g_scene_words != nullptr ? scene_of(w) : Scene{SceneKind::kMenu, "?"};
    const bool first = scene != g_scene.scene;
    if (first) {
        end_scene(false);
        begin_scene(scene, f);
    }
    SceneState& s = g_scene;
    const bool played = scene.kind != SceneKind::kLevel || playing(w);   // the front end's frames all count; a level's only while it is played
    if (!first) {
        s.frames.add(f.ms, played);   // the first frame carries the load: it is reported on its own
    }
    if (played) {
        const double median = s.recent.median();
        if (first || f.ms > slow_threshold(median, s.recent.size())) {
            if (!first || f.ms > kSlowFloorMs) {
                slow_frame(f, median, first);
            }
        }
        if (!first) {
            s.recent.add(f.ms);
            s.update += f.update_ms;
            s.wait += f.wait_ms;
            s.drawing += f.drawing_ms;
            s.video += f.video_ms;
            s.texture += f.texture_ms;
            s.present += f.present_ms;
        }
    }
    s.texture_creates += f.texture_creates;
    s.texture_updates += f.texture_updates;
    // the video memory again every 2 s, in an ordinary frame well into a scene (not the slow frames of a load, when the query would wait for the driver)
    if (!first && g_frame_number - s.first_frame_number >= 60 && f.ms < 2.0 * s.recent.median() + 1.0 && seconds_since_start() - g_gpu_memory.read_s >= 2.0) {
        gpu_memory_read();
    }
    driver_messages();
    g_backend_last = backend_now();
}

void profile_raw(const char* path) {
    g_sampler.path = path;
    g_sampler.frame_starts.reserve(1u << 20);
    if (sampler_start(false)) {
        std::atexit(&raw_write);
    }
}

// After the diagnostics' own work at this present (frame()): the next frame, numbered as their slow-frame lines number it (the first present has no frame() call: the
// presents are counted without the diagnostics)
void profile_present() {
    static std::uint32_t presents = 0;
    ++presents;
    if (g_sampler.thread != nullptr && !g_sampler.light && g_sampler.frame_starts.size() < g_sampler.frame_starts.capacity()) {
        const auto next = static_cast<std::uint32_t>(g_on ? g_frame_number + 1 : presents + 1);
        g_sampler.frame_starts.emplace_back(static_cast<std::uint32_t>(g_sampler.count), next);   // the sampler's thread writes count; a sample in flight lands either side
    }
}

}  // namespace opentony::kitdll::diag
