// The stats collector's rules (the Stats plan, S3; docs/LAUNCHER.md, "Stats"): what a visit to a level is, when it opens and closes, what it counts and when it is
// written. Portable, no game memory and no Windows calls: standalone_stats.cpp reads the game's words into a Sample at every input poll and feeds it in,
// opentony_stats_collector_test drives it with made-up values and reads the file back through the launcher's reader (src/launcher/stats.hpp).
//
// The facts it stands on are the plan's Standing facts (S1, read from the source and checked with a probe at 30, 60 and 120 fps):
//  - a level loop is running when the loop's exit code (0x0056a8d0) is 0 and the player word (0x0056a858) is not 0; the player pointer is stale in the shell and
//    during a load (the exit code is 7), so a player field is read only when both hold (`Sample::have_player`);
//  - the kind of visit: one player, mode 1 (career), 2 (free skate) or 3 (single session), no demo, no replay playing (state 2), no net game;
//  - skating now: status 0 and both pause words 0. Time is the game's own (0x0056e320, 1/60 s ticks), which stands still in the pause menu and the end screens and
//    gives the same seconds at 30, 60 and 120 fps. Never a count of polls;
//  - game time is 0 at every level start (a level, a Retry, a replay), so a clock that goes back is a new start;
//  - the skater object is rebuilt at every level loop: the landed (+0x172) and bailed (+0x174) counters are 0 at a start.
//
// A visit opens at the first poll that passes the kind test after not having passed it (the shell, a load, a replay) or after the clock went back (a Retry from the
// level's own loop), and closes when the test fails, when the clock goes back, when the level, mode or skater change, or when the program ends. It is written when it
// closes and, while it is open, every 60 seconds of skating (a checkpoint: the file only ever has lines appended and the last line of an id wins, so a crash loses at
// most a minute). A visit under 5 seconds with no trick landed and no bail is not written.
#pragma once

#include "../../launcher/stats.hpp"
#include "score_recorder.hpp"   // cheat_on: the same rule as the score file's (docs/LAUNCHER.md, "Scores")

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>

namespace opentony::kitdll::statscol {

constexpr std::uint32_t kTicksPerSecond = 60;          // the game's clock: SimulationTime (0x0056e320)
constexpr std::int64_t kCheckpointTicks = 60 * 60;     // a checkpoint after each 60 seconds of skating
constexpr std::int64_t kShortVisitTicks = 5 * 60;      // a visit shorter than this with nothing done is not written
constexpr std::int64_t kLongestStepTicks = 10 * 60;    // a step longer than this between two polls is not time skated (a stall, not play)
constexpr std::int64_t kIdSpan = 10000;                // visits of one game start: id = start * kIdSpan + the visit's number

// What one poll read. The player's fields are only filled (`have_player`) when the loop is running and the player word is not 0.
struct Sample {
    std::uint32_t loop_exit = 0;      // 0x0056a8d0
    std::uint32_t player = 0;         // 0x0056a858
    std::uint32_t players = 0;        // 0x00533f3c
    std::uint32_t mode = 0;           // 0x00533f38
    std::uint32_t demo = 0;           // 0x00561990 (byte)
    std::uint32_t replay = 0;         // 0x0056e5d8
    std::uint32_t net = 0;            // 0x006a3b21 (byte)
    std::uint32_t status = 0;         // 0x00561bfc
    std::uint32_t paused = 0;         // 0x00561c04
    std::uint32_t pause2 = 0;         // 0x0056a8e0
    std::uint32_t game_time = 0;      // 0x0056e320
    std::int32_t level = 0;           // 0x0056a898, or 13 in the custom park (0x005614c4 not 0)
    bool cheat = false;               // the cheat list (0x0056a374) has one on
    bool have_player = false;
    std::int32_t skater = -1;         // player +0x2cc0
    std::uint32_t landed = 0;         // player +0x172 (u16): tricks landed this level loop
    std::uint32_t bailed = 0;         // player +0x174 (u16)
};

inline bool in_level_loop(const Sample& s) { return s.loop_exit == 0 && s.player != 0; }

// One player, career, free skate or single session, not the demo, not a replay, not a net game
inline bool is_a_visit(const Sample& s) {
    return in_level_loop(s) && s.players == 1 && s.mode >= 1 && s.mode <= 3 && s.demo == 0 && s.replay != 2 && s.net == 0 && s.have_player;
}

inline bool is_skating(const Sample& s) { return s.status == 0 && s.paused == 0 && s.pause2 == 0; }

inline const char* mode_name(std::uint32_t mode) { return mode == 1 ? "career" : mode == 2 ? "free" : "single"; }

// "2026-11-26 21:04:33" in local time
inline std::string local_date(std::time_t when) {
    std::tm parts{};
#ifdef _WIN32
    localtime_s(&parts, &when);
#else
    localtime_r(&when, &parts);
#endif
    char text[32];
    std::strftime(text, sizeof text, "%Y-%m-%d %H:%M:%S", &parts);
    return text;
}

class Collector {
public:
    using Log = std::function<void(const std::string&)>;

    // `session` is the game start in unix time (the visits of one start share it)
    Collector(std::filesystem::path file, Log log, std::time_t session) : file_(std::move(file)), log_(std::move(log)), session_(session) {}

    // Every input poll. `now` is the wall clock in unix time (the visit's date and the id come from it).
    void poll(const Sample& s, std::time_t now) {
        const bool visit_now = is_a_visit(s);
        if (open_) {
            if (!visit_now || s.game_time < last_time_ || s.level != level_ || s.mode != mode_ || s.skater != skater_) {
                close();
            }
        }
        if (!visit_now) {
            prev_skating_ = false;
            return;
        }
        if (!open_) {
            begin(s, now);
        }
        step(s);
    }

    // The program ends: an open visit is written
    void shutdown() { close(); }

    bool open() const { return open_; }
    std::int64_t visits_written() const { return written_; }
    std::int64_t ticks() const { return ticks_; }

private:
    void begin(const Sample& s, std::time_t now) {
        open_ = true;
        visit_ = stats::Visit{};
        visit_.id = static_cast<std::int64_t>(session_) * kIdSpan + (counter_ % kIdSpan);
        ++counter_;
        visit_.date = local_date(now);
        visit_.mode = mode_name(s.mode);
        visit_.level = s.level;
        visit_.level_name = opentony::scores::level_name(s.level);
        visit_.skater = s.skater;
        visit_.skater_name = opentony::scores::skater_name(s.skater);
        mode_ = s.mode;
        level_ = s.level;
        skater_ = s.skater;
        last_time_ = s.game_time;
        prev_skating_ = false;
        ticks_ = 0;
        checkpoint_ticks_ = 0;
        landed_ = s.landed;   // the counters are 0 at a level start; what is there now is not this visit's to claim
        bailed_ = s.bailed;
        tricks_ = 0;
        bails_ = 0;
        wrote_ = false;
    }

    void step(const Sample& s) {
        visit_.cheat = visit_.cheat || s.cheat;   // the pause menu is where a cheat is typed: every poll of the visit looks
        const bool skating = is_skating(s);
        if (skating && prev_skating_) {
            const std::int64_t delta = static_cast<std::int64_t>(s.game_time) - static_cast<std::int64_t>(last_time_);
            if (delta > 0 && delta <= kLongestStepTicks) {
                ticks_ += delta;
            }
        }
        prev_skating_ = skating;
        last_time_ = s.game_time;
        // growth of a counter; a counter that went down was reset (and has grown from 0 since)
        tricks_ += s.landed >= landed_ ? s.landed - landed_ : s.landed;
        bails_ += s.bailed >= bailed_ ? s.bailed - bailed_ : s.bailed;
        landed_ = s.landed;
        bailed_ = s.bailed;
        if (ticks_ - checkpoint_ticks_ >= kCheckpointTicks) {
            checkpoint_ticks_ = ticks_;
            write();
        }
    }

    void close() {
        if (!open_) {
            return;
        }
        open_ = false;
        prev_skating_ = false;
        if (!wrote_ && ticks_ < kShortVisitTicks && tricks_ == 0 && bails_ == 0) {
            return;   // opened and left again: nothing to keep
        }
        write();
    }

    void write() {
        visit_.millis = (ticks_ * 1000 + kTicksPerSecond / 2) / kTicksPerSecond;
        visit_.counters["tricks"] = tricks_;
        visit_.counters["bails"] = bails_;
        visit_.counters[stats::kSessionKey] = static_cast<std::int64_t>(session_);
        std::string error;
        if (stats::append(file_, visit_, &error)) {
            wrote_ = true;
            ++written_;
        } else if (!error_logged_) {
            error_logged_ = true;   // one line, then the game carries on
            log_("stats: " + file_.string() + ": " + error + " (no more lines are written until it can be)");
        }
    }

    std::filesystem::path file_;
    Log log_;
    std::time_t session_;
    std::int64_t counter_ = 0;
    std::int64_t written_ = 0;
    bool error_logged_ = false;

    bool open_ = false;
    bool prev_skating_ = false;
    bool wrote_ = false;
    stats::Visit visit_;
    std::uint32_t mode_ = 0;
    std::int32_t level_ = 0;
    std::int32_t skater_ = -1;
    std::uint32_t last_time_ = 0;
    std::int64_t ticks_ = 0;
    std::int64_t checkpoint_ticks_ = 0;
    std::uint32_t landed_ = 0;
    std::uint32_t bailed_ = 0;
    std::int64_t tricks_ = 0;
    std::int64_t bails_ = 0;
};

}  // namespace opentony::kitdll::statscol
