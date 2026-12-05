// Split screen SS1 probe (plans/Splitscreen.md): NOT in the tree. Copy to src/hooks/kits/, `git apply scripts/play/ss1/probe.patch`, build
// (`ninja -C build/hooks/kits opentony_standalone`), run a quick start with OT_SS1 set. `git checkout` the patched files and delete the header after.
//
// OT_SS1=LAYOUT[,P2SKATER]      the quick start becomes a two-player Free Skate (front mode 4, the two-player byte, the second slot chosen) and the draw keeps
//                               viewport layout LAYOUT (0..4) instead of its per-frame reset to 0
// OT_SS1_MODE=N                 another front mode (5 Trick Attack, 7 Horse, 8 Graffiti, 9 Tag)
// OT_SS1_P2=POLL:MASK:HOLD,...  port 1's action mask (hex) from that poll for HOLD polls, written after the bindings; pad 2's type byte copies pad 1's
// Prints "ss1:" lines (run.txt) whenever a watched word changes.
#pragma once

#include "../../runtime/host_options.hpp"
#include "guest_arena.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace opentony::kitdll::ss1probe {

template <typename T>
T rd(std::uint32_t address) {
    return *arena::host<volatile T>(address);
}
template <typename T>
void wr(std::uint32_t address, T value) {
    *arena::host<volatile T>(address) = value;
}

struct Event {
    unsigned poll, mask, hold;
};

struct State {
    bool read = false;
    int layout = -1;
    int p2_skater = 1;
    unsigned mode = 4;
    int two_players = 1;   // OT_SS1_TWOP=0: leave the shell's two-player byte clear (modes 5, 8, 9 divert to the network form with it set)
    std::vector<Event> p2;
    unsigned polls = 0;
    std::uint32_t last[24] = {};
    bool first = true;
};

inline State& st() {
    static State s;
    return s;
}

inline void init() {
    State& s = st();
    if (s.read) return;
    s.read = true;
    if (const char* v = std::getenv("OT_SS1"); v != nullptr && *v != '\0') {
        int layout = 1, skater = 1;
        std::sscanf(v, "%d,%d", &layout, &skater);
        s.layout = layout;
        s.p2_skater = skater;
        runtime::host_options().ss1_layout = layout;
    }
    if (const char* v = std::getenv("OT_SS1_MODE"); v != nullptr && *v != '\0') {
        s.mode = static_cast<unsigned>(std::atoi(v));
    }
    if (const char* v = std::getenv("OT_SS1_TWOP"); v != nullptr && *v != '\0') {
        s.two_players = std::atoi(v);
    }
    if (const char* v = std::getenv("OT_SS1_P2"); v != nullptr) {
        const char* p = v;
        while (*p != '\0') {
            Event e{};
            if (std::sscanf(p, "%u:%x:%u", &e.poll, &e.mask, &e.hold) == 3) s.p2.push_back(e);
            const char* comma = std::strchr(p, ',');
            if (comma == nullptr) break;
            p = comma + 1;
        }
    }
    std::printf("ss1: probe layout %d p2 skater %d mode %u, %zu p2 events\n", s.layout, s.p2_skater, s.mode, s.p2.size());
    std::fflush(stdout);
}

inline bool active() {
    init();
    return st().layout >= 0;
}

// the quick start's level select: a two-player game instead (front_main.cpp's demo branch: the two-player byte, both slots, the mode)
template <class Select>
void level_select(Select select) {
    if (!active()) return;
    wr<std::uint32_t>(0x00561c74, st().mode);
    wr<std::uint8_t>(0x00561c70, static_cast<std::uint8_t>(st().two_players));
    select(static_cast<std::uint32_t>(st().p2_skater), 1u);
    std::printf("ss1: two-player launch: mode %u, slot 1 skater %d\n", st().mode, st().p2_skater);
    std::fflush(stdout);
}

inline void main_menu_answer() {
    if (!active()) return;
    wr<std::uint32_t>(0x00561c74, st().mode);
    wr<std::uint8_t>(0x00561c70, static_cast<std::uint8_t>(st().two_players));
}

inline void after_bindings() {
    if (!active()) return;
    State& s = st();
    ++s.polls;
    for (const Event& e : s.p2) {
        if (s.polls >= e.poll && s.polls < e.poll + e.hold) {
            wr<std::uint16_t>(0x006a3f1c + 2, static_cast<std::uint16_t>(e.mask));
            const std::uint8_t type0 = rd<std::uint8_t>(0x0054ace4);
            wr<std::uint8_t>(0x0054ace4 + 1, type0 != 0 ? type0 : 4);
        }
    }
}

inline void poll() {
    if (!active()) return;
    State& s = st();
    const std::uint32_t p0 = rd<std::uint32_t>(0x0056a858);
    const std::uint32_t p1 = rd<std::uint32_t>(0x0056a85c);
    static unsigned trace_from = 0, trace_to = 0;
    if (static bool read = false; !read) {
        read = true;
        if (const char* v = std::getenv("OT_SS1_TRACE")) std::sscanf(v, "%u:%u", &trace_from, &trace_to);
    }
    if (s.polls >= trace_from && s.polls < trace_to && p0 != 0 && p1 != 0) {   // OT_SS1_TRACE=A:B: both skaters and the Rnd state every poll
        std::printf("ss1t: poll %u p0 %x %x %x p1 %x %x %x rnd %x %x\n", s.polls, rd<std::uint32_t>(p0 + 8), rd<std::uint32_t>(p0 + 0xc), rd<std::uint32_t>(p0 + 0x10),
                    rd<std::uint32_t>(p1 + 8), rd<std::uint32_t>(p1 + 0xc), rd<std::uint32_t>(p1 + 0x10), rd<std::uint32_t>(0x0056e2ac), rd<std::uint32_t>(0x0056e28c));
    }
    const std::uint32_t now[24] = {
        rd<std::uint32_t>(0x00533f38),  // game mode
        rd<std::uint32_t>(0x00533f3c),  // players
        rd<std::uint32_t>(0x0056a928),  // viewport layout
        rd<std::uint32_t>(0x0056a8d0),  // game status
        p0, p1,
        rd<std::uint32_t>(0x0054ace4),  // pad types source
        rd<std::uint32_t>(0x0056b2b0),  // pad 2 type
        rd<std::uint8_t>(0x00561c70),   // two-player byte
        rd<std::uint32_t>(0x00561c74),  // front mode
        rd<std::uint32_t>(0x006a3d14),  // single view's player
        rd<std::uint32_t>(0x0056a888),  // kPlayerPort / active player
        rd<std::uint32_t>(0x006a3d28),  // kPortSelect
        rd<std::uint32_t>(0x0056a2f0),  // handicap 1
        rd<std::uint32_t>(0x0056a2f4),  // handicap 2
        rd<std::uint32_t>(0x0056db5c),  // tag "it"
        rd<std::uint32_t>(0x0056a860),  // camera position
        rd<std::uint32_t>(0x00561bfc),  // GStatus: the front end's screen in a level
        rd<std::uint32_t>(0x0056a898),  // current level
        rd<std::uint32_t>(0x006a3f1c),  // both action masks
        p0 != 0 ? rd<std::uint32_t>(p0 + 0x08) : 0u,  // each skater x, z: "it moves"
        p0 != 0 ? rd<std::uint32_t>(p0 + 0x10) : 0u,
        p1 != 0 ? rd<std::uint32_t>(p1 + 0x08) : 0u,
        p1 != 0 ? rd<std::uint32_t>(p1 + 0x10) : 0u,
    };
    static const char* const kNames[24] = {"mode", "players", "layout", "status", "p0", "p1", "padtypes", "pad2type", "twop", "frontmode", "view", "activeplayer",
                                           "portselect", "hcap1", "hcap2", "it", "camera", "gstatus", "level", "masks", "p0x", "p0z", "p1x", "p1z"};
    bool changed = s.first;
    for (int k = 0; k < 19 && !changed; ++k) changed = now[k] != s.last[k];
    const bool sample = (s.polls % 120) == 0;
    if (changed || sample) {
        std::printf("ss1: poll %u%s", s.polls, changed ? "" : " (sample)");
        for (int k = 0; k < 24; ++k) std::printf(" %s=%x", kNames[k], static_cast<unsigned>(now[k]));
        std::printf("\n");
        std::fflush(stdout);
    }
    std::memcpy(s.last, now, sizeof now);
    s.first = false;
}

}  // namespace opentony::kitdll::ss1probe
