// Stats S1 probe (plans/stats.md): NOT in the tree. Copy to src/hooks/kits/, `git apply scripts/play/s1/probe.patch`, build, run with OT_S1_PROBE=1.
// Reads only. Prints "s1:" lines to stdout (run.txt): a line whenever a watched word changes, and a "sec" line every 60 game ticks inside a level.
#pragma once

#include "guest_arena.hpp"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace opentony::kitdll::s1probe {

template <typename T>
T rd(std::uint32_t address) {
    return *arena::host<volatile T>(address);
}

inline std::string text_at(std::uint32_t address, std::size_t limit) {
    std::string s;
    if (address < 0x00400000u || address > 0x7ff00000u) {
        return "<bad " + std::to_string(address) + ">";
    }
    for (std::size_t k = 0; k < limit; ++k) {
        const char c = static_cast<char>(rd<std::uint8_t>(address + static_cast<std::uint32_t>(k)));
        if (c == 0) break;
        s += (c >= 0x20 && c < 0x7f) ? c : '?';
    }
    return s;
}

inline double host_ms() {
    static LARGE_INTEGER f, e;
    if (f.QuadPart == 0) {
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&e);
    }
    LARGE_INTEGER n;
    QueryPerformanceCounter(&n);
    return static_cast<double>(n.QuadPart - e.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
}

struct Globals {
    std::uint32_t loop_exit, status, paused, pause2, replay, demo, mode, players, level, park, p0, p1, list;
    std::uint32_t cash, goals, gaps;
    std::uint8_t cheats[68];
    bool operator==(const Globals& o) const { return std::memcmp(this, &o, sizeof *this) == 0; }
};

struct Skater {
    std::uint32_t state, prev, manual, bailing, bails, air_changes, character;
    std::uint16_t landed, bailed, best_count;
    std::uint32_t best;
    std::int32_t stack;
    std::uint32_t perfect, sloppy;
    bool operator==(const Skater& o) const { return std::memcmp(this, &o, sizeof *this) == 0; }
};

inline void poll() {
    static const bool on = [] {
        const char* v = std::getenv("OT_S1_PROBE");
        return v != nullptr && *v != 0 && std::strcmp(v, "0") != 0;
    }();
    if (!on) return;
    static std::uint64_t polls = 0;
    ++polls;
    const std::uint32_t sim = rd<std::uint32_t>(0x0056e320);
    const std::uint32_t tick = rd<std::uint32_t>(0x0056e31c);
    const std::uint32_t f30 = rd<std::uint32_t>(0x0056a940);
    Globals g{};
    g.loop_exit = rd<std::uint32_t>(0x0056a8d0);
    g.status = rd<std::uint32_t>(0x00561bfc);
    g.paused = rd<std::uint32_t>(0x00561c04);
    g.pause2 = rd<std::uint32_t>(0x0056a8e0);
    g.replay = rd<std::uint32_t>(0x0056e5d8);
    g.demo = rd<std::uint8_t>(0x00561990);
    g.mode = rd<std::uint32_t>(0x00533f38);
    g.players = rd<std::uint32_t>(0x00533f3c);
    g.level = rd<std::uint32_t>(0x0056a898);
    g.park = rd<std::uint8_t>(0x005614c4);
    g.p0 = rd<std::uint32_t>(0x0056a858);
    g.p1 = rd<std::uint32_t>(0x0056a85c);
    g.list = rd<std::uint32_t>(0x0056a960);
    g.cash = rd<std::uint32_t>(0x0055fd2c);
    g.goals = rd<std::uint32_t>(0x0055fd7c);
    g.gaps = rd<std::uint32_t>(0x0055fdd4);
    for (std::uint32_t k = 0; k < 68; ++k) g.cheats[k] = rd<std::uint8_t>(0x0056a374 + k);

    static Globals last_g{};
    static bool first = true;
    const double ms = host_ms();
    if (first || !(g == last_g)) {
        std::printf("s1: poll %llu ms %.1f sim %u tick %u G exit %u status %u paused %u pause2 %u replay %u demo %u mode %u players %u level %u park %u p0 %08x p1 %08x list %08x cash %u goals %u gaps %u cheats",
                    static_cast<unsigned long long>(polls), ms, sim, tick, g.loop_exit, g.status, g.paused, g.pause2, g.replay, g.demo, g.mode, g.players, g.level, g.park, g.p0, g.p1,
                    g.list, g.cash, g.goals, g.gaps);
        for (std::uint32_t k = 0; k < 17; ++k) std::printf(" %02x%02x%02x%02x", g.cheats[4 * k], g.cheats[4 * k + 1], g.cheats[4 * k + 2], g.cheats[4 * k + 3]);
        std::printf("\n");
        last_g = g;
        first = false;
    }

    // per game second inside a level loop
    static std::uint32_t sec_sim = 0;
    static std::uint64_t sec_polls = 0;
    static double sec_ms = 0;
    static std::uint32_t f30_sum = 0;
    f30_sum += f30;
    const bool in_loop = g.loop_exit == 0 && g.p0 != 0;
    if (!in_loop) {
        std::fflush(stdout);
        return;
    }
    const std::uint32_t p = g.p0;
    Skater s{};
    s.state = rd<std::uint32_t>(p + 0x30b8);
    s.prev = rd<std::uint32_t>(p + 0x30c0);
    s.manual = rd<std::uint32_t>(p + 0x2dd4);
    s.bailing = rd<std::uint32_t>(p + 0x2f64);
    s.bails = rd<std::uint32_t>(p + 0x302c);
    s.air_changes = rd<std::uint32_t>(p + 0x3044);
    s.character = rd<std::uint32_t>(p + 0x2cc0);
    s.landed = rd<std::uint16_t>(p + 0x172);
    s.bailed = rd<std::uint16_t>(p + 0x174);
    s.best_count = rd<std::uint16_t>(p + 0x176);
    s.best = rd<std::uint32_t>(p + 0x178);
    s.stack = rd<std::int32_t>(p + 0x2858);
    s.perfect = rd<std::uint32_t>(p + 0x3078);
    s.sloppy = rd<std::uint32_t>(p + 0x307c);
    const std::int32_t x = rd<std::int32_t>(p + 0x08), y = rd<std::int32_t>(p + 0x0c), z = rd<std::int32_t>(p + 0x10);
    const std::int32_t vx = rd<std::int32_t>(p + 0x4c), vy = rd<std::int32_t>(p + 0x50), vz = rd<std::int32_t>(p + 0x54);
    const std::int32_t gx = rd<std::int32_t>(p + 0x2da8), gy = rd<std::int32_t>(p + 0x2dac), gz = rd<std::int32_t>(p + 0x2db0);
    const std::uint32_t timeleft = rd<std::uint32_t>(p + 0x2cc8);
    const std::uint32_t score = rd<std::uint32_t>(p + 0x16c);
    const std::uint32_t landed_value = rd<std::uint32_t>(p + 0x168 + 0x144);
    const std::uint32_t quality = rd<std::uint32_t>(p + 0x306c);
    const std::uint32_t timescale = rd<std::uint32_t>(0x0056865c);
    static Skater last_s{};
    static std::uint32_t last_p = 0;
    static std::uint32_t last_sim = 0;
    if (p != last_p || sim < last_sim) {
        std::printf("s1: poll %llu NEWSKATER p0 %08x (was %08x) sim %u (was %u)\n", static_cast<unsigned long long>(polls), p, last_p, sim, last_sim);
        last_s = Skater{};
        last_s.state = 0xffffffffu;
        sec_sim = sim;
        sec_polls = polls;
        sec_ms = ms;
        f30_sum = 0;
    }
    last_p = p;
    last_sim = sim;
    const bool changed = !(s == last_s);
    if (changed) {
        std::printf("s1: poll %llu ms %.1f sim %u S state %u prev %u manual %u bailing %u bails %u airch %u char %u landed %u bailed %u bestn %u best %u stack %d perf %u slop %u q %u lv %u score %u "
                    "pos %d %d %d vel %d %d %d grav %d %d %d tl %u ts %u f30 %u\n",
                    static_cast<unsigned long long>(polls), ms, sim, s.state, s.prev, s.manual, s.bailing, s.bails, s.air_changes, s.character, s.landed, s.bailed, s.best_count, s.best, s.stack,
                    s.perfect, s.sloppy, quality, landed_value, score, x, y, z, vx, vy, vz, gx, gy, gz, timeleft, timescale, f30);
        // the stack: every entry up to the larger of the old and new counts (a landing or bail sets the count to 0; the entries stay)
        const std::int32_t upto = s.stack > last_s.stack ? s.stack : (last_s.stack > 0 && last_s.stack < 200 ? last_s.stack : s.stack);
        if (s.stack != last_s.stack && upto > 0 && upto <= 200) {
            std::printf("s1:   stack");
            for (std::int32_t k = 0; k < upto; ++k) {
                const std::uint32_t e = p + 0x168 + 0x7b0 + static_cast<std::uint32_t>(k) * 0x28;
                const std::uint32_t name = rd<std::uint32_t>(e);
                std::printf(" [%d %08x '%s' pts %d kind %d sw %d hist %d q %d]", k, name, text_at(name, 64).c_str(), rd<std::int32_t>(e + 4), rd<std::int32_t>(e + 0x10),
                            rd<std::int32_t>(e + 0x1c), rd<std::int32_t>(e + 0x18), rd<std::int32_t>(e + 0xc));
            }
            std::printf("\n");
        }
        if (s.best != last_s.best) {
            std::printf("s1:   best '%s' | '%s' | '%s'\n", text_at(p + 0x17c, 0x64).c_str(), text_at(p + 0x17c + 0x64, 0x64).c_str(), text_at(p + 0x17c + 0xc8, 0x64).c_str());
        }
        last_s = s;
    }
    if (sim - sec_sim >= 60) {
        std::printf("s1: poll %llu SEC sim %u polls %llu host_ms %.1f f30 %u state %u pos %d %d %d vel %d %d %d paused %u status %u\n", static_cast<unsigned long long>(polls), sim,
                    static_cast<unsigned long long>(polls - sec_polls), ms - sec_ms, f30_sum, s.state, x, y, z, vx, vy, vz, g.paused, g.status);
        sec_sim += 60;
        sec_polls = polls;
        sec_ms = ms;
        f30_sum = 0;
    }
    std::fflush(stdout);
}

}  // namespace opentony::kitdll::s1probe
