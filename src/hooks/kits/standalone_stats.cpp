// The stats file (docs/LAUNCHER.md, "Stats"; the Stats plan, S3): with OT_STATS_FILE set, each visit to a level is appended to it. The rules are
// stats_collector.hpp's; this file only reads the game's words into a Sample at every input poll. It never writes a game word and never calls a game function.
// Unset, nothing is installed and nothing is read.
#include "standalone_stats.hpp"

#include "standalone_scores.hpp"   // scores_combo: a visit's biggest combo goes on the score file's combo board
#include "stats_collector.hpp"

#include "guest_arena.hpp"

#ifdef _WIN32
#include <windows.h>
#else
#include "win32_posix.h"
#endif

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <memory>
#include <string>

namespace opentony::kitdll {

namespace {

template <typename T>
T retail(std::uint32_t address) {
    return *arena::host<volatile T>(address);
}

constexpr std::uint32_t kLoopExit = 0x0056a8d0;        // the level loop's exit code: 0 while it runs, 7 while a level loads
constexpr std::uint32_t kPlayerOne = 0x0056a858;       // the players' objects (stale in the shell and during a load)
constexpr std::uint32_t kPlayers = 0x00533f3c;
constexpr std::uint32_t kMode = 0x00533f38;
constexpr std::uint32_t kDemo = 0x00561990;            // byte
constexpr std::uint32_t kReplay = 0x0056e5d8;
constexpr std::uint32_t kNet = 0x006a3b21;             // byte
constexpr std::uint32_t kStatus = 0x00561bfc;
constexpr std::uint32_t kPaused = 0x00561c04;
constexpr std::uint32_t kPause2 = 0x0056a8e0;
constexpr std::uint32_t kSimulationTime = 0x0056e320;
constexpr std::uint32_t kLevel = 0x0056a898;
constexpr std::uint32_t kCustomPark = 0x005614c4;      // byte
constexpr std::uint32_t kCheats = 0x0056a374;          // 17 entries of 4 bytes

constexpr std::uint32_t kSkaterCharacter = 0x2cc0;
constexpr std::uint32_t kSkaterLanded = 0x172;
constexpr std::uint32_t kSkaterBailed = 0x174;
constexpr std::uint32_t kSkaterPosition = 0x08;      // three dwords, Q12 world units, y down
constexpr std::uint32_t kSkaterVelocity = 0x4c;      // three dwords, Q12 units per 30 Hz frame
constexpr std::uint32_t kSkaterManual = 0x2dd4;      // 1 manual, 2 nose manual
constexpr std::uint32_t kSkaterBailing = 0x2f64;     // not 0 from a bail until the skater is up
constexpr std::uint32_t kSkaterState = 0x30b8;       // the physics state (the plan's S1 table)
constexpr std::uint32_t kSkaterStackCount = 0x2858;  // the trick stack's entries (S5; the HUD panel's count, mirrored)
constexpr std::uint32_t kSkaterStack = 0x918;        // the panel (+0x168) + 0x7b0: entries of 0x28 bytes
constexpr std::uint32_t kStackEntrySize = 0x28;
constexpr std::uint32_t kEntryKind = 0x10;
constexpr std::uint32_t kEntrySwitch = 0x1c;
constexpr std::uint32_t kSkaterBestComboTricks = 0x176;   // u16
constexpr std::uint32_t kSkaterBestCombo = 0x178;
constexpr std::uint32_t kSkaterScore = 0x16c;             // the run's score
constexpr std::uint32_t kSkaterBestComboText = 0x17c;     // three 0x64-byte lines
constexpr std::uint32_t kSkaterPerfect = 0x3078;
constexpr std::uint32_t kSkaterSloppy = 0x307c;
constexpr std::uint32_t kCareerRecords = 0x00568a6c;      // a character's career record, 0x104 bytes: +0x04 all cash earned
constexpr std::uint32_t kCareerRecordSize = 0x104;
constexpr std::uint32_t kSkaterSpecial = 0x2f70;      // the special meter while it is full (S12): its bits above the low 12
constexpr std::uint32_t kGoalsGot = 0x0055fd7c;       // career: a bit per goal got this level (Career::count_things clears it at the level's start)
constexpr std::uint32_t kLevelTable = 0x0053c1f8;     // the static level table: 0x1ac a level, ten goal rows of 0x18 from +0xb8, +0x10 the goal's text
constexpr std::uint32_t kLevelStride = 0x1ac;
constexpr std::uint32_t kGoalRows = 0xb8;
constexpr std::uint32_t kGoalStride = 0x18;
constexpr std::uint32_t kGoalText = 0x10;
constexpr std::uint32_t kSkaterReach = 0x3300;         // the skater object is read up to here

bool g_checked = false;
std::unique_ptr<statscol::Collector> g_collector;

void log_line(const std::string& line) {
    std::printf("%s\n", line.c_str());
    std::fflush(stdout);
}

std::wstring environment_wide(const wchar_t* name) {
    const DWORD length = GetEnvironmentVariableW(name, nullptr, 0);
    if (length <= 1) {
        return {};
    }
    std::wstring value(length, L'\0');
    const DWORD got = GetEnvironmentVariableW(name, value.data(), length);
    value.resize(got < length ? got : 0);
    return value;
}

void install() {
    g_checked = true;
    const std::wstring file = environment_wide(L"OT_STATS_FILE");
    if (file.empty()) {
        return;
    }
    g_collector = std::make_unique<statscol::Collector>(std::filesystem::path(file), log_line, std::time(nullptr));
    g_collector->set_combo_sink([](std::int32_t level, std::int32_t skater, std::int64_t points, std::uint32_t tricks) {
        scores_combo(level, skater, points, static_cast<int>(tricks));
    });
    std::atexit([] { stats_shutdown(); });   // ExitProcess runs the DLL's exit list: a visit still open is written
    log_line("options: stats: " + std::string(reinterpret_cast<const char*>(std::filesystem::path(file).u8string().c_str())) + " (visits to a level are appended)");
}

bool cheat_on_now() {
    std::uint8_t table[4 * scores::kCheatCount];
    for (std::uint32_t k = 0; k < sizeof table; ++k) {
        table[k] = retail<std::uint8_t>(kCheats + k);
    }
    return scores::cheat_on(table);
}

// the player's address is trusted only inside the game's image and heap, with the whole object before the arena's top
bool plausible_object(std::uint32_t address) { return address >= 0x00400000u && address < 0x7ff00000u - kSkaterReach; }

// The trick stack and the best combo's text of the player at one poll (S5). Reads only.
class GuestStack final : public statscol::StackReader {
public:
    explicit GuestStack(std::uint32_t player) : player_(player) {}
    statscol::StackEntry entry(std::uint32_t index) const override {
        const std::uint32_t at = player_ + kSkaterStack + index * kStackEntrySize;
        statscol::StackEntry e;
        e.name_ptr = retail<std::uint32_t>(at);
        e.kind = retail<std::int32_t>(at + kEntryKind);
        e.switched = retail<std::uint32_t>(at + kEntrySwitch) != 0;
        return e;
    }
    void name(std::uint32_t name_ptr, char* out, std::size_t size) const override {
        // a name in the image (0x0532cd24 "BS Boardslide") or the heap (the trick set's strings); anything else is not followed
        std::size_t n = 0;
        if (name_ptr >= 0x00400000u && name_ptr < 0x7ff00000u - size) {
            for (; n + 1 < size; ++n) {
                const char c = static_cast<char>(retail<std::uint8_t>(name_ptr + static_cast<std::uint32_t>(n)));
                if (c == 0) {
                    break;
                }
                out[n] = static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
            }
        }
        out[n] = 0;
    }
    void best_combo_text(char* out, std::size_t size) const override {
        for (std::size_t k = 0; k < size; ++k) {
            out[k] = static_cast<char>(retail<std::uint8_t>(player_ + kSkaterBestComboText + static_cast<std::uint32_t>(k)));
        }
    }
    void goal_text(std::int32_t level, int goal, char* out, std::size_t size) const override {
        out[0] = 0;
        if (level < 0 || level > 12 || goal < 0 || goal > 9) {
            return;
        }
        const std::uint32_t row = kLevelTable + static_cast<std::uint32_t>(level) * kLevelStride + kGoalRows + static_cast<std::uint32_t>(goal) * kGoalStride;
        name(retail<std::uint32_t>(row + kGoalText), out, size);   // a string of the image, read as a trick's name is
    }

private:
    std::uint32_t player_;
};

}  // namespace

void stats_each_poll() {
    if (!g_checked) {
        install();
    }
    if (!g_collector) {
        return;
    }
    statscol::Sample s;
    s.loop_exit = retail<std::uint32_t>(kLoopExit);
    s.player = retail<std::uint32_t>(kPlayerOne);
    s.players = retail<std::uint32_t>(kPlayers);
    s.mode = retail<std::uint32_t>(kMode);
    s.demo = retail<std::uint8_t>(kDemo);
    s.replay = retail<std::uint32_t>(kReplay);
    s.net = retail<std::uint8_t>(kNet);
    s.status = retail<std::uint32_t>(kStatus);
    s.paused = retail<std::uint32_t>(kPaused);
    s.pause2 = retail<std::uint32_t>(kPause2);
    s.game_time = retail<std::uint32_t>(kSimulationTime);
    s.level = retail<std::uint8_t>(kCustomPark) != 0 ? 13 : static_cast<std::int32_t>(retail<std::uint32_t>(kLevel));
    s.cheat = cheat_on_now();
    if (statscol::in_level_loop(s) && plausible_object(s.player)) {   // the player is followed only while the loop runs
        s.have_player = true;
        s.skater = static_cast<std::int32_t>(retail<std::uint32_t>(s.player + kSkaterCharacter));
        s.landed = retail<std::uint16_t>(s.player + kSkaterLanded);
        s.bailed = retail<std::uint16_t>(s.player + kSkaterBailed);
        s.state = retail<std::uint32_t>(s.player + kSkaterState);
        s.manual = retail<std::uint32_t>(s.player + kSkaterManual);
        s.bailing = retail<std::uint32_t>(s.player + kSkaterBailing);
        for (std::uint32_t k = 0; k < 3; ++k) {
            s.pos[k] = retail<std::int32_t>(s.player + kSkaterPosition + 4 * k);
            s.vel[k] = retail<std::int32_t>(s.player + kSkaterVelocity + 4 * k);
        }
        s.stack_count = retail<std::uint32_t>(s.player + kSkaterStackCount);
        s.perfect = retail<std::uint32_t>(s.player + kSkaterPerfect);
        s.sloppy = retail<std::uint32_t>(s.player + kSkaterSloppy);
        s.best_combo = retail<std::int32_t>(s.player + kSkaterBestCombo);
        s.best_combo_tricks = retail<std::uint16_t>(s.player + kSkaterBestComboTricks);
        s.score = retail<std::uint32_t>(s.player + kSkaterScore);
        if (s.mode == 1 && s.skater >= 0 && s.skater < static_cast<std::int32_t>(opentony::scores::kSkaterNames.size())) {
            s.cash = retail<std::uint32_t>(kCareerRecords + static_cast<std::uint32_t>(s.skater) * kCareerRecordSize + 4);
        }
        if (s.mode == 1) {
            s.goals = retail<std::uint32_t>(kGoalsGot) & 0x3ffu;
        }
        s.special = (retail<std::uint32_t>(s.player + kSkaterSpecial) & 0xfffff000u) != 0;
    }
    const GuestStack stack(s.player);
    if (s.have_player) {
        s.stack = &stack;
    }
    g_collector->poll(s, std::time(nullptr));
}

void stats_shutdown() {
    if (g_collector) {
        g_collector->shutdown();
    }
}

}  // namespace opentony::kitdll

// The diagnostics (OT_DIAG, standalone_diag.cpp in the video DLL, which has no view of the guest memory): the words that say what scene a frame is in, read at each
// present. Ten words in diag_frames.hpp's SceneWords order (loop exit, player, level, mode, players, demo, replay, status, paused, pause2). Reads only.
extern "C" __declspec(dllexport) void __cdecl ot_standalone_scene_words(std::uint32_t* words) {
    using namespace opentony::kitdll;
    words[0] = retail<std::uint32_t>(kLoopExit);
    words[1] = retail<std::uint32_t>(kPlayerOne);
    words[2] = retail<std::uint8_t>(kCustomPark) != 0 ? 13u : retail<std::uint32_t>(kLevel);
    words[3] = retail<std::uint32_t>(kMode);
    words[4] = retail<std::uint32_t>(kPlayers);
    words[5] = retail<std::uint8_t>(kDemo);
    words[6] = retail<std::uint32_t>(kReplay);
    words[7] = retail<std::uint32_t>(kStatus);
    words[8] = retail<std::uint32_t>(kPaused);
    words[9] = retail<std::uint32_t>(kPause2);
}
