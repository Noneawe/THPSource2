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
//
// Motion (S4), from the skater's physics state (+0x30b8), manual word (+0x2dd4), bail word (+0x2f64), position (+0x08) and velocity (+0x4c), at the skating polls:
//  - a step of game time between two skating polls belongs to what the skater was doing at the first of them (`Doing`): the air (states 1, 2, 3, 6), a grind (4),
//    a wall ride (5), a lip (8), a manual (0 with the manual word 1 or 2) or the ground (0, 7). A bailing poll is none of them: a bail puts the skater in state 1
//    and throws them, which is not air time, distance or speed. Counters `air_ms`, `grind_ms`, `manual_ms`, `wall_ms`, `lip_ms` (milliseconds);
//  - distance: the horizontal length (x and z: y points down) between two skating polls that are not bailing, `dist`; on a rail the whole length, `grind_dist`. A step
//    longer than kMaxUnitsPerSecond allows is a restart or a reset to a start point and is left out. In the game's units (the page shows metres at 291 a metre);
//  - a streak is one unbroken stay in one of those (a pause does not break it, it only adds no time). Records `longest_grind_ms`, `longest_grind_dist`,
//    `longest_manual_ms`, `longest_manual_dist` (the whole length of one manual, as a grind's), `longest_air_ms`. Hopping from one rail to the next goes through the air, so each rail is its own grind;
//  - `highest_air`: the most an air streak rose above where it left the ground (the position at the poll before it), in units;
//  - `biggest_drop`: the most an air streak fell from its highest point (the take-off counts) to where it landed (the first poll of a streak that is not the
//    air and not a bail), in units. It counts once the landing has gone kDropSettleTicks without a bail: a bail at the landing, or before it, counts for nothing.
//    A landing step faster than kMaxUnitsPerSecond (a reset to a start point while in the air) is no landing;
//  - `top_speed`: the length of the velocity (Q12 units per 30 Hz frame at every frame rate, so units a second = |v| x 30 / 4096) held for at least a quarter of a
//    second of game time: the lowest speed of the last 15 ticks, so a one-poll spike (a collision) never wins. In units a second;
//  - `longest_clean_ms`: the most skating time between two bails (or the visit's start or end and a bail).
//
// Tricks (S5), from the trick stack in the skater's HUD panel (count +0x2858, entries of 0x28 bytes from +0x918, at most 200: +0x00 the name, +0x10 the kind,
// +0x1c switch), read through a StackReader at the polls of the visit:
//  - while the count is above 0 the collector keeps a copy of the entries (a name's text is read again only when its pointer changes). A landing commits the line:
//    at the next poll the count is 0 and the landed counter (+0x172) has grown by the line's length. Both ways the entries stay in memory after the count goes to 0
//    until the next push, so at a landing poll with the count at 0 the line is read from memory (it holds an entry pushed in the landing frame itself, which no poll
//    saw); with a new line already begun (count above 0) the copy is used. A bail (+0x174 moved) drops the copy: a bailed line counts for nothing but `bails`;
//  - a landed line adds one to `lines_landed` and to each of its tricks (kind 0 an air trick, 1 a grind, manual or wall ride: `trick` lines, names merged without
//    case, the first spelling kept), and to `switch` for each done switch. Kind 2 is a gap: `gaps`, and a `record` line `gap` per gap name (value the times,
//    text the name; stats::gaps_found). A spin is not an entry (the HUD puts "180" before the name): not counted;
//  - `longest_line`: the most tricks (gaps left out) in one landed line, its text the first three names;
//  - `perfect`, `sloppy`: the landing flags (+0x3078, +0x307c), 1 for exactly one poll of a landing: counted when they come on;
//  - `best_combo`: the skater's best line of the level loop (+0x178 points, +0x176 tricks, +0x17c three 0x64-byte lines of the HUD's text, filled from the last),
//    taken when the points change (the skater is rebuilt at a Retry: the visit has it by then); the text with the Perfect / Sloppy markup ("~Perfect!]") cut out;
//  - `cash` (career only): the growth of the character's all-cash-earned word (career record 0x00568a6c + character x 0x104, +0x04).
//
// Bailed lines (S11): at a poll where the bailed counter (+0x174) moved and the landed one did not, the copy of the stack is the line that was bailed. Each of its
// tricks adds one to its `bailed` count (the trick line's sixth column) and its last trick one to `bailed_on` (the seventh): the trick the skater was doing.
// When both counters move at one poll (seen once at 120 fps: a line landed and the next bailed in one frame), the landed line is counted and the bailed one is
// not known: the bail counts in `bails` only. An entry named in square brackets is a gap however its kind reads ("[TABLE TRANSFER]" came as kind 0), so it
// counts in `gaps` and its gap record, not as a trick; a name in braces is a special ("{layback grind}"), counted in `specials` as well as a trick.
//
// Career goals and the special meter (S12): in career, the bits of the goals-got word (0x0055fd7c: cleared at each level start by Career::count_things, set by
// Career::give_goal for a goal the career record does not hold yet) that come on during the visit, each a `goal` record: value the milliseconds of skating
// into the visit, text "N. " and the goal's words from the level table (0x0053c1f8 + level x 0x1ac + 0xb8 + goal x 0x18, +0x10 the text). `goals` counts them.
// `special_ms` is the skating time with the special meter full (the skater's +0x2f70 above its low 12 bits: the trick recogniser allows a special only then).
//
// Where (S13): the skating time goes to the ride cell (kCellUnits square over x and z) of the position at the step's first poll, in a table of kCellCapacity
// cells (no allocation in play; once full, time in new cells is not kept); a bail (+0x2f64 coming on) adds a spot at the position of the poll before, with what
// the skater was doing, up to kBailSpotsMax. They are written at the close and at every kPlacesEvery-th checkpoint (they are long), as `cells` and `bails`.
//
// The combo board (docs/LAUNCHER.md, "Scores"): when a visit closes with a best combo and no cheat on at any of its polls, the combo sink (set_combo_sink) gets it
// once: the score file's `combo` line. A checkpoint never calls it, so a visit gives one line however long it is.
#pragma once

#include "../../launcher/stats.hpp"
#include "score_recorder.hpp"   // cheat_on: the same rule as the score file's (docs/LAUNCHER.md, "Scores")

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace opentony::kitdll::statscol {

constexpr std::uint32_t kTicksPerSecond = 60;          // the game's clock: SimulationTime (0x0056e320)
constexpr std::int64_t kCheckpointTicks = 60 * 60;     // a checkpoint after each 60 seconds of skating
constexpr std::int64_t kShortVisitTicks = 5 * 60;      // a visit shorter than this with nothing done is not written
constexpr std::int64_t kLongestStepTicks = 10 * 60;    // a step longer than this between two polls is not time skated (a stall, not play)
constexpr std::int64_t kIdSpan = 10000;                // visits of one game start: id = start * kIdSpan + the visit's number
constexpr double kMaxUnitsPerSecond = 6000.0;          // faster than this between two polls is a teleport (top speed ~2,100 units/s; a bail's throw ~3,600)
constexpr std::uint32_t kSpeedHoldTicks = 15;          // a top speed counts when held for a quarter of a second
constexpr std::uint32_t kDropSettleTicks = 30;         // a drop counts when half a second after its landing has gone without a bail
constexpr double kQ12 = 4096.0;
constexpr std::uint32_t kStackMax = 200;               // the trick stack's entries (Panel, hud_panel.hpp)
constexpr std::size_t kNameMax = 64;                   // a trick's or a gap's name is read up to this many bytes
constexpr std::size_t kComboTextMax = 3 * 0x64;        // the best combo's three lines
constexpr std::int32_t kCellUnits = 582;               // a ride cell: about 2 m at 291 units a metre (S13)
constexpr std::size_t kCellCapacity = 4096;            // cells a visit keeps (the Hangar is about 43 x 28 of them)
constexpr std::size_t kBailSpotsMax = 500;             // bail spots a visit keeps
constexpr std::int64_t kPlacesEvery = 5;               // the places are written at every 5th checkpoint (5 minutes of skating) and at the close
constexpr int kGoalCount = 10;                         // goals a level has (career.hpp: ten rows)

// One entry of the trick stack as read from the game
struct StackEntry {
    std::uint32_t name_ptr = 0;   // +0x00
    std::int32_t kind = 0;        // +0x10: 0 an air trick, 1 a trick that ends a chain (grind, manual, wall ride), 2 a gap
    bool switched = false;        // +0x1c
};

// What the memory layer gives the collector to read the trick stack and the best combo's text on demand (a test gives made-up ones). Called only for a poll
// whose Sample has the player.
class StackReader {
public:
    virtual ~StackReader() = default;
    virtual StackEntry entry(std::uint32_t index) const = 0;
    // the text at `name_ptr`, at most `size - 1` bytes, ends in a 0; empty when it cannot be read
    virtual void name(std::uint32_t name_ptr, char* out, std::size_t size) const = 0;
    // the best combo's three lines (+0x17c), each 0x64 bytes
    virtual void best_combo_text(char* out, std::size_t size) const = 0;
    // a career goal's words (the level table's row `goal` of `level`), at most `size - 1` bytes, ends in a 0 (S12); empty when it cannot be read
    virtual void goal_text(std::int32_t /*level*/, int /*goal*/, char* out, std::size_t size) const {
        if (size > 0) {
            out[0] = 0;
        }
    }
};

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
    std::uint32_t state = 0;          // player +0x30b8: the physics state
    std::uint32_t manual = 0;         // player +0x2dd4: 1 manual, 2 nose manual
    std::uint32_t bailing = 0;        // player +0x2f64: not 0 from a bail until the skater is up
    std::array<std::int32_t, 3> pos{};   // player +0x08: Q12 world units, y down
    std::array<std::int32_t, 3> vel{};   // player +0x4c: Q12 units per 30 Hz frame
    // tricks (S5)
    std::uint32_t stack_count = 0;    // player +0x2858: entries in the trick stack (more than kStackMax: not read)
    std::uint32_t perfect = 0;        // player +0x3078
    std::uint32_t sloppy = 0;         // player +0x307c
    std::int32_t best_combo = 0;      // player +0x178: the best line's points this level loop
    std::uint32_t best_combo_tricks = 0;   // player +0x176 (u16)
    std::uint32_t score = 0;          // player +0x16c: the run's score (0 again at a Retry or a new run)
    std::uint32_t cash = 0;           // career only: the character's all cash earned (0x00568a6c + character x 0x104 + 4)
    // goals and the special meter (S12)
    std::uint32_t goals = 0;          // career only: 0x0055fd7c, a bit per goal got this level
    bool special = false;             // player +0x2f70 & 0xfffff000: the special meter is full
    const StackReader* stack = nullptr;
};

// The best combo's text (three 0x64-byte lines, the HUD's, filled from the last; a line that overflowed ends in " +") as one line, the Perfect / Sloppy markup
// ("~Perfect!]", "|Sloppy]") cut out and the spaces tidied
inline std::string combo_text(const char* lines, std::size_t size) {
    std::string joined;
    for (std::size_t at = 0; at + 0x64 <= size; at += 0x64) {
        std::size_t n = 0;
        while (n < 0x64 && lines[at + n] != 0) {
            ++n;
        }
        joined += std::string(lines + at, n) + " ";
    }
    std::string out;
    bool marked = false;
    for (const char c : joined) {
        if (c == '~' || c == '|') {
            marked = true;
        } else if (c == ']' && marked) {
            marked = false;
        } else if (!marked && static_cast<unsigned char>(c) >= 0x20) {
            if (c == ' ' && (out.empty() || out.back() == ' ')) {
                continue;
            }
            out += c;
        }
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

// What the skater is doing at a poll, for the time, the distance and the streaks
enum class Doing : int { none = 0, ground, manual, air, grind, wall, lip, count };

inline Doing doing(const Sample& s) {
    if (s.bailing != 0) {
        return Doing::none;
    }
    switch (s.state) {
        case 0: return s.manual == 1 || s.manual == 2 ? Doing::manual : Doing::ground;
        case 7: return Doing::ground;   // stopped
        case 1: case 2: case 3: case 6: return Doing::air;
        case 4: return Doing::grind;
        case 5: return Doing::wall;
        case 8: return Doing::lip;
        default: return Doing::none;
    }
}

inline std::int64_t ticks_to_millis(std::int64_t ticks) { return (ticks * 1000 + kTicksPerSecond / 2) / kTicksPerSecond; }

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
    // a visit's biggest combo, when the visit closes: its level, skater, points and tricks
    using ComboSink = std::function<void(std::int32_t level, std::int32_t skater, std::int64_t points, std::uint32_t tricks)>;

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

    void set_combo_sink(ComboSink sink) { combo_sink_ = std::move(sink); }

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
        doing_ticks_.fill(0);
        best_streak_.fill(0);
        dist_ = 0.0;
        grind_dist_ = 0.0;
        prev_doing_ = Doing::none;
        prev_bailing_ = false;
        streak_ = Doing::none;
        streak_ticks_ = 0;
        streak_grind_ = 0.0;
        best_grind_dist_ = 0.0;
        streak_manual_ = 0.0;
        best_manual_dist_ = 0.0;
        takeoff_y_ = 0;
        highest_air_ = 0.0;
        peak_y_ = 0;
        drop_pending_ = 0.0;
        drop_since_ = 0;
        biggest_drop_ = 0.0;
        speeds_ = 0;
        top_speed_ = 0.0;
        clean_ticks_ = 0;
        best_clean_ = 0;
        held_count_ = 0;
        for (Held& h : held_) {
            h.name_ptr = 0;   // a heap name's pointer may mean another string in the next level loop
            h.name[0] = 0;
        }
        tricks_seen_.clear();
        trick_at_.clear();
        gaps_seen_.clear();
        gap_at_.clear();
        lines_landed_ = 0;
        gaps_ = 0;
        switched_ = 0;
        perfect_ = 0;
        sloppy_ = 0;
        prev_perfect_ = s.perfect != 0;
        prev_sloppy_ = s.sloppy != 0;
        longest_line_ = 0;
        longest_line_text_.clear();
        combo_seen_ = s.best_combo;   // the skater is new at a level start (0); what is there now is not this visit's to claim
        score_seen_ = s.score;        // likewise the score
        points_ = 0;
        best_combo_ = 0;
        best_combo_tricks_ = 0;
        best_combo_text_.clear();
        cash_seen_ = s.cash;
        cash_ = 0;
        bailed_lines_ = 0;
        specials_ = 0;
        goals_seen_ = s.goals;   // 0 at a level start; what is there now is not this visit's to claim
        goals_.clear();
        special_ticks_ = 0;
        prev_special_ = false;
        for (CellSlot& c : cells_) {
            c.used = false;
        }
        cells_used_ = 0;
        spots_used_ = 0;
        checkpoints_ = 0;
    }

    void step(const Sample& s) {
        visit_.cheat = visit_.cheat || s.cheat;   // the pause menu is where a cheat is typed: every poll of the visit looks
        const bool skating = is_skating(s);
        if (skating) {
            motion(s);
        } else {
            speeds_ = 0;   // a top speed is held in play: the pause and the end screens break it
        }
        prev_skating_ = skating;
        last_time_ = s.game_time;
        // growth of a counter; a counter that went down was reset (and has grown from 0 since)
        const std::uint32_t landed_growth = s.landed >= landed_ ? s.landed - landed_ : s.landed;
        const std::uint32_t bailed_growth = s.bailed >= bailed_ ? s.bailed - bailed_ : s.bailed;
        tricks_ += landed_growth;
        bails_ += bailed_growth;
        trick_lines(s, landed_growth, bailed_growth);
        landed_ = s.landed;
        bailed_ = s.bailed;
        goals(s);
        if (ticks_ - checkpoint_ticks_ >= kCheckpointTicks) {
            checkpoint_ticks_ = ticks_;
            ++checkpoints_;
            write(checkpoints_ % kPlacesEvery == 0);
        }
    }

    // Career goals that came on at this poll (S12): the time into the visit and the goal's words
    void goals(const Sample& s) {
        if (mode_ != 1) {
            return;
        }
        const std::uint32_t fresh = s.goals & ~goals_seen_;
        goals_seen_ |= s.goals;
        for (int goal = 0; goal < kGoalCount && fresh != 0; ++goal) {
            if ((fresh & (1u << goal)) == 0) {
                continue;
            }
            char words[kNameMax] = {};
            if (s.stack != nullptr) {
                s.stack->goal_text(level_, goal, words, sizeof words);
                words[sizeof words - 1] = 0;
            }
            const std::string text = stats::detail::clean(words);
            goals_.push_back(stats::Record{stats::kGoalKey, ticks_to_millis(ticks_), std::to_string(goal) + ". " + (text.empty() ? "Goal " + std::to_string(goal + 1) : text)});
        }
    }

    // A skating poll: the step since the last one goes to what the skater was doing then; then the streak, the height, the speed and the bail-free time
    void motion(const Sample& s) {
        const Doing now = doing(s);
        const bool bailing = s.bailing != 0;
        std::int64_t delta = 0;
        if (prev_skating_) {
            const std::int64_t d = static_cast<std::int64_t>(s.game_time) - static_cast<std::int64_t>(last_time_);
            if (d > 0 && d <= kLongestStepTicks) {
                delta = d;
            }
        }
        ticks_ += delta;
        doing_ticks_[static_cast<int>(prev_doing_)] += delta;
        if (prev_special_) {
            special_ticks_ += delta;
        }
        if (delta > 0 && prev_doing_ != Doing::none) {
            ride(prev_pos_, delta);   // the step's time where the skater was at its start
        }
        if (prev_doing_ == streak_ && streak_ != Doing::none) {
            streak_ticks_ += delta;
            best_streak_[static_cast<int>(streak_)] = (std::max)(best_streak_[static_cast<int>(streak_)], streak_ticks_);
        }
        if (!prev_bailing_) {
            clean_ticks_ += delta;
            best_clean_ = (std::max)(best_clean_, clean_ticks_);
        }
        // distance: two skating polls, neither bailing, and no faster than anyone skates (at 120 polls a second the clock may not move between two: one tick of slack)
        if (prev_skating_ && prev_doing_ != Doing::none && !bailing && delta <= kLongestStepTicks) {
            const double dx = static_cast<double>(s.pos[0]) - prev_pos_[0];
            const double dy = static_cast<double>(s.pos[1]) - prev_pos_[1];
            const double dz = static_cast<double>(s.pos[2]) - prev_pos_[2];
            const double limit = kMaxUnitsPerSecond * kQ12 * static_cast<double>((std::max)(delta, std::int64_t{1})) / kTicksPerSecond;
            const double flat = std::sqrt(dx * dx + dz * dz);
            const double whole = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (whole <= limit) {
                dist_ += flat / kQ12;
                if (prev_doing_ == Doing::grind) {
                    grind_dist_ += whole / kQ12;
                    if (streak_ == Doing::grind) {
                        streak_grind_ += whole / kQ12;
                        best_grind_dist_ = (std::max)(best_grind_dist_, streak_grind_);
                    }
                } else if (prev_doing_ == Doing::manual && streak_ == Doing::manual) {
                    streak_manual_ += whole / kQ12;
                    best_manual_dist_ = (std::max)(best_manual_dist_, streak_manual_);
                }
            }
        }
        // a drop waiting on its landing: a bail drops it; half a second clean keeps it
        if (drop_pending_ > 0.0) {
            if (bailing) {
                drop_pending_ = 0.0;
            } else if (static_cast<std::int64_t>(s.game_time) - static_cast<std::int64_t>(drop_since_) >= kDropSettleTicks) {
                biggest_drop_ = (std::max)(biggest_drop_, drop_pending_);
                drop_pending_ = 0.0;
            }
        }
        if (now != streak_) {   // a new streak; the air's take-off is where the skater was at the poll before
            if (streak_ == Doing::air && now != Doing::none && prev_skating_ && prev_doing_ == Doing::air && delta <= kLongestStepTicks) {   // a landing
                const double dx = static_cast<double>(s.pos[0]) - prev_pos_[0];
                const double dy = static_cast<double>(s.pos[1]) - prev_pos_[1];
                const double dz = static_cast<double>(s.pos[2]) - prev_pos_[2];
                const double limit = kMaxUnitsPerSecond * kQ12 * static_cast<double>((std::max)(delta, std::int64_t{1})) / kTicksPerSecond;
                const double fell = (static_cast<double>(s.pos[1]) - peak_y_) / kQ12;   // y points down
                if (std::sqrt(dx * dx + dy * dy + dz * dz) <= limit && fell > 0.0) {
                    biggest_drop_ = (std::max)(biggest_drop_, drop_pending_);   // one still waiting was not bailed: it reached this next landing
                    drop_pending_ = fell;
                    drop_since_ = s.game_time;
                }
            }
            streak_ = now;
            streak_ticks_ = 0;
            streak_grind_ = 0.0;
            streak_manual_ = 0.0;
            takeoff_y_ = prev_skating_ ? prev_pos_[1] : s.pos[1];
            peak_y_ = (std::min)(takeoff_y_, s.pos[1]);
        }
        if (now == Doing::air) {
            peak_y_ = (std::min)(peak_y_, s.pos[1]);
            highest_air_ = (std::max)(highest_air_, (static_cast<double>(takeoff_y_) - s.pos[1]) / kQ12);   // y points down
        }
        // the top speed: the lowest of the last quarter second's speeds, once a quarter second of them is there
        if (now == Doing::none) {
            speeds_ = 0;
        } else {
            const double vx = s.vel[0], vy = s.vel[1], vz = s.vel[2];
            const double speed = std::sqrt(vx * vx + vy * vy + vz * vz) * 30.0 / kQ12;
            speed_ring_[speed_next_] = {s.game_time, speed};
            speed_next_ = (speed_next_ + 1) % speed_ring_.size();
            speeds_ = (std::min)(speeds_ + 1, speed_ring_.size());
            double held = speed;
            bool covered = false;   // back to the newest poll at least a quarter second old: it starts the span
            for (std::size_t k = 1; k <= speeds_; ++k) {
                const SpeedAt& at = speed_ring_[(speed_next_ + speed_ring_.size() - k) % speed_ring_.size()];
                held = (std::min)(held, at.speed);
                if (static_cast<std::int64_t>(s.game_time) - static_cast<std::int64_t>(at.time) >= kSpeedHoldTicks) {
                    covered = true;
                    break;
                }
            }
            if (covered) {
                top_speed_ = (std::max)(top_speed_, held);
            }
        }
        if (bailing && !prev_bailing_) {
            clean_ticks_ = 0;
            // where: the poll before (the bail's own poll has the skater thrown), and what they were doing then
            const std::array<std::int32_t, 3>& at = prev_skating_ ? prev_pos_ : s.pos;
            if (spots_used_ < kBailSpotsMax) {
                spots_[spots_used_++] = stats::Spot{at[0] >> 12, at[2] >> 12, doing_letter(prev_skating_ ? prev_doing_ : Doing::none)};
            }
        }
        prev_doing_ = now;
        prev_bailing_ = bailing;
        prev_special_ = s.special;
        prev_pos_ = s.pos;
    }

    static char doing_letter(Doing d) {
        switch (d) {
            case Doing::ground: return 'g';
            case Doing::manual: return 'm';
            case Doing::air: return 'a';
            case Doing::grind: return 'r';
            case Doing::wall: return 'w';
            case Doing::lip: return 'l';
            default: return '-';
        }
    }

    // `ticks` of skating at a Q12 position into its ride cell: a fixed table, open addressing; a new cell once the table is full is not kept
    void ride(const std::array<std::int32_t, 3>& pos, std::int64_t ticks) {
        const std::int32_t cx = stats::cell_of(pos[0] >> 12, kCellUnits), cz = stats::cell_of(pos[2] >> 12, kCellUnits);
        std::size_t at = (static_cast<std::uint32_t>(cx) * 73856093u ^ static_cast<std::uint32_t>(cz) * 19349663u) % kCellCapacity;
        for (std::size_t probe = 0; probe < kCellCapacity; ++probe, at = (at + 1) % kCellCapacity) {
            CellSlot& c = cells_[at];
            if (c.used && c.cx == cx && c.cz == cz) {
                c.ticks += ticks;
                return;
            }
            if (!c.used) {
                if (cells_used_ * 10 >= kCellCapacity * 9) {
                    return;   // nine tenths full: keep the probes short, and the cells already there
                }
                c = CellSlot{cx, cz, ticks, true};
                ++cells_used_;
                return;
            }
        }
    }

    // The trick stack at a poll: a landed line is counted, then the copy is brought up to date (S5)
    void trick_lines(const Sample& s, std::uint32_t landed_growth, std::uint32_t bailed_growth) {
        const std::uint32_t count = s.stack_count <= kStackMax ? s.stack_count : 0;
        if (bailed_growth > 0 && landed_growth == 0) {
            bail_line(held_count_);   // the copy of the poll before is the line that was bailed (S11)
        }
        if (landed_growth > 0 && s.stack != nullptr) {
            std::uint32_t n = (std::min)(landed_growth, kStackMax);
            if (count == 0 && bailed_growth == 0) {
                for (std::uint32_t k = 0; k < n; ++k) {   // the line is still in memory: read it whole, an entry of the landing frame too
                    refresh(*s.stack, k);
                }
            } else {
                n = (std::min)(n, held_count_);   // a new line has begun over entry 0 (and, with a bail at the same poll, ended): the copy of the last poll
            }
            land(n);
        }
        if (s.stack != nullptr) {
            for (std::uint32_t k = 0; k < count; ++k) {
                refresh(*s.stack, k);
            }
        }
        held_count_ = count;
        if (s.perfect != 0 && !prev_perfect_) {
            ++perfect_;
        }
        if (s.sloppy != 0 && !prev_sloppy_) {
            ++sloppy_;
        }
        prev_perfect_ = s.perfect != 0;
        prev_sloppy_ = s.sloppy != 0;
        if (s.best_combo != combo_seen_) {
            combo_seen_ = s.best_combo;
            if (s.best_combo > best_combo_ && s.stack != nullptr) {
                best_combo_ = s.best_combo;
                best_combo_tricks_ = s.best_combo_tricks;
                char text[kComboTextMax] = {};
                s.stack->best_combo_text(text, sizeof text);
                const std::string names = combo_text(text, sizeof text);
                best_combo_text_ = std::to_string(s.best_combo_tricks) + (s.best_combo_tricks == 1 ? " trick" : " tricks") + (names.empty() ? "" : ": " + names);
            }
        }
        // `points`: every point the score gained in the visit (a score that went down was a new run: its points count from there)
        points_ += s.score >= score_seen_ ? s.score - score_seen_ : s.score;   // (a run's score starts at 0)
        score_seen_ = s.score;
        if (mode_ == 1 && s.cash > cash_seen_) {
            cash_ += s.cash - cash_seen_;
        }
        cash_seen_ = s.cash;
    }

    // entry `k` of the stack into the copy: its name read again only when the pointer changed
    void refresh(const StackReader& stack, std::uint32_t k) {
        const StackEntry e = stack.entry(k);
        Held& h = held_[k];
        if (e.name_ptr != h.name_ptr || h.name[0] == 0) {
            h.name_ptr = e.name_ptr;
            h.name[0] = 0;
            if (e.name_ptr != 0) {
                stack.name(e.name_ptr, h.name.data(), h.name.size());
                h.name.back() = 0;
            }
        }
        h.kind = e.kind;
        h.switched = e.switched;
    }

    // a landed line of the copy's first `n` entries
    void land(std::uint32_t n) {
        if (n == 0) {
            return;
        }
        ++lines_landed_;
        std::int64_t tricks = 0;
        std::string first_names;
        for (std::uint32_t k = 0; k < n; ++k) {
            const Held& h = held_[k];
            const std::string name = stats::detail::clean(h.name.data());
            if (is_gap(h.kind, name)) {
                ++gaps_;
                if (!name.empty()) {
                    count_name(gaps_seen_, gap_at_, name, false);
                }
                continue;
            }
            ++tricks;
            switched_ += h.switched ? 1 : 0;
            specials_ += stats::is_special_name(name) ? 1 : 0;
            if (!name.empty()) {
                count_name(tricks_seen_, trick_at_, name, h.switched);
            }
            if (tricks <= 3) {
                first_names += (tricks == 1 ? "" : " + ") + (name.empty() ? std::string("?") : name);
            } else if (tricks == 4) {
                first_names += " + ...";
            }
        }
        if (tricks > longest_line_) {
            longest_line_ = tricks;
            longest_line_text_ = first_names;
        }
    }

    // a gap: kind 2, or a name in square brackets (some gaps come as an ordinary entry)
    static bool is_gap(std::int32_t kind, const std::string& name) { return kind == 2 || stats::is_gap_name(name); }

    static stats::Trick& named(std::vector<stats::Trick>& seen, std::map<std::string, std::size_t>& at, const std::string& name) {
        const std::string key = stats::detail::lower(name);
        auto found = at.find(key);
        if (found == at.end()) {
            found = at.emplace(key, seen.size()).first;
            seen.push_back(stats::Trick{name, 0, 0, 0, 0});
        }
        return seen[found->second];
    }

    static void count_name(std::vector<stats::Trick>& seen, std::map<std::string, std::size_t>& at, const std::string& name, bool switched) {
        stats::Trick& t = named(seen, at, name);
        ++t.landed;
        t.switched += switched ? 1 : 0;
    }

    // a bailed line of the copy's first `n` entries (S11): each trick one try, the last one the trick bailed on; gaps are not tricks
    void bail_line(std::uint32_t n) {
        int last = -1;
        for (std::uint32_t k = 0; k < n; ++k) {
            const std::string name = stats::detail::clean(held_[k].name.data());
            if (!name.empty() && !is_gap(held_[k].kind, name)) {
                last = static_cast<int>(k);
            }
        }
        if (last < 0) {
            return;
        }
        ++bailed_lines_;
        for (std::uint32_t k = 0; k <= static_cast<std::uint32_t>(last); ++k) {
            const std::string name = stats::detail::clean(held_[k].name.data());
            if (name.empty() || is_gap(held_[k].kind, name)) {
                continue;
            }
            stats::Trick& t = named(tricks_seen_, trick_at_, name);
            ++t.bailed;
            t.bailed_on += static_cast<int>(k) == last ? 1 : 0;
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
        write(true);
        if (best_combo_ > 0 && !visit_.cheat && combo_sink_) {
            combo_sink_(level_, skater_, best_combo_, best_combo_tricks_);
        }
    }

    std::int64_t doing_millis(Doing d) const { return ticks_to_millis(doing_ticks_[static_cast<int>(d)]); }
    std::int64_t best_millis(Doing d) const { return ticks_to_millis(best_streak_[static_cast<int>(d)]); }

    // `places`: the ride cells and the bail spots too (the close, and every kPlacesEvery-th checkpoint)
    void write(bool places) {
        visit_.millis = ticks_to_millis(ticks_);
        visit_.counters["tricks"] = tricks_;
        visit_.counters["bails"] = bails_;
        visit_.counters[stats::kSessionKey] = static_cast<std::int64_t>(session_);
        visit_.counters["air_ms"] = doing_millis(Doing::air);
        visit_.counters["grind_ms"] = doing_millis(Doing::grind);
        visit_.counters["manual_ms"] = doing_millis(Doing::manual);
        visit_.counters["wall_ms"] = doing_millis(Doing::wall);
        visit_.counters["lip_ms"] = doing_millis(Doing::lip);
        visit_.counters["dist"] = static_cast<std::int64_t>(dist_);
        visit_.counters["grind_dist"] = static_cast<std::int64_t>(grind_dist_);
        visit_.counters["lines_landed"] = lines_landed_;
        visit_.counters["points"] = points_;
        visit_.counters["gaps"] = gaps_;
        visit_.counters["switch"] = switched_;
        visit_.counters["perfect"] = perfect_;
        visit_.counters["sloppy"] = sloppy_;
        visit_.counters["specials"] = specials_;
        visit_.counters["special_ms"] = ticks_to_millis(special_ticks_);
        if (mode_ == 1) {
            visit_.counters["cash"] = cash_;
            visit_.counters["goals"] = static_cast<std::int64_t>(goals_.size());
        }
        visit_.tricks = tricks_seen_;
        visit_.records.clear();
        const std::pair<const char*, std::int64_t> records[] = {
            {"longest_grind_ms", best_millis(Doing::grind)},
            {"longest_grind_dist", static_cast<std::int64_t>(best_grind_dist_)},
            {"longest_manual_ms", best_millis(Doing::manual)},
            {"longest_manual_dist", static_cast<std::int64_t>(best_manual_dist_)},
            {"longest_air_ms", best_millis(Doing::air)},
            {"highest_air", static_cast<std::int64_t>(highest_air_)},
            {"top_speed", static_cast<std::int64_t>(top_speed_)},   // kept in the file; the Stats pages no longer show it (2026-12-03)
            {"biggest_drop", static_cast<std::int64_t>(biggest_drop_)},
            {"longest_clean_ms", ticks_to_millis(best_clean_)},
        };
        for (const auto& [key, value] : records) {
            if (value > 0) {
                visit_.records.push_back(stats::Record{key, value, std::string()});
            }
        }
        if (longest_line_ > 0) {
            visit_.records.push_back(stats::Record{"longest_line", longest_line_, longest_line_text_});
        }
        if (best_combo_ > 0) {
            visit_.records.push_back(stats::Record{"best_combo", best_combo_, best_combo_text_});
        }
        for (const stats::Trick& g : gaps_seen_) {
            visit_.records.push_back(stats::Record{stats::kGapKey, g.landed, g.name});
        }
        for (const stats::Record& g : goals_) {
            visit_.records.push_back(g);
        }
        visit_.cell_size = 0;
        visit_.cells.clear();
        visit_.bail_spots.clear();
        if (places) {
            visit_.cell_size = kCellUnits;
            for (const CellSlot& c : cells_) {
                const std::int64_t ms = c.used ? ticks_to_millis(c.ticks) : 0;
                if (ms > 0) {
                    visit_.cells.push_back(stats::Cell{c.cx, c.cz, ms});
                }
            }
            std::sort(visit_.cells.begin(), visit_.cells.end(), [](const stats::Cell& a, const stats::Cell& b) { return a.cz != b.cz ? a.cz < b.cz : a.cx < b.cx; });
            visit_.bail_spots.assign(spots_.begin(), spots_.begin() + static_cast<std::ptrdiff_t>(spots_used_));
        }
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

    // motion (S4)
    struct SpeedAt {
        std::uint32_t time = 0;
        double speed = 0.0;
    };
    std::array<std::int64_t, static_cast<int>(Doing::count)> doing_ticks_{};
    std::array<std::int64_t, static_cast<int>(Doing::count)> best_streak_{};
    double dist_ = 0.0;
    double grind_dist_ = 0.0;
    Doing prev_doing_ = Doing::none;
    bool prev_bailing_ = false;
    std::array<std::int32_t, 3> prev_pos_{};
    Doing streak_ = Doing::none;
    std::int64_t streak_ticks_ = 0;
    double streak_grind_ = 0.0;
    double best_grind_dist_ = 0.0;
    double streak_manual_ = 0.0;
    double best_manual_dist_ = 0.0;
    std::int32_t takeoff_y_ = 0;
    double highest_air_ = 0.0;
    std::int32_t peak_y_ = 0;          // the air streak's highest point (the least y), Q12
    double drop_pending_ = 0.0;        // a landed drop waiting out kDropSettleTicks, units
    std::uint32_t drop_since_ = 0;     // its landing's game time
    double biggest_drop_ = 0.0;
    std::array<SpeedAt, 256> speed_ring_{};   // a quarter second at up to 1,000 polls a second
    std::size_t speed_next_ = 0;
    std::size_t speeds_ = 0;
    double top_speed_ = 0.0;
    std::int64_t clean_ticks_ = 0;
    std::int64_t best_clean_ = 0;

    // tricks (S5)
    struct Held {
        std::uint32_t name_ptr = 0;
        std::int32_t kind = 0;
        bool switched = false;
        std::array<char, kNameMax> name{};
    };
    std::array<Held, kStackMax> held_{};   // the copy of the stack
    std::uint32_t held_count_ = 0;
    std::vector<stats::Trick> tricks_seen_;   // the visit's landed tricks, in the order first landed
    std::map<std::string, std::size_t> trick_at_;
    std::vector<stats::Trick> gaps_seen_;     // the gaps landed (`landed` the times)
    std::map<std::string, std::size_t> gap_at_;
    std::int64_t lines_landed_ = 0;
    std::int64_t gaps_ = 0;
    std::int64_t switched_ = 0;
    std::int64_t perfect_ = 0;
    std::int64_t sloppy_ = 0;
    bool prev_perfect_ = false;
    bool prev_sloppy_ = false;
    std::int64_t longest_line_ = 0;
    std::string longest_line_text_;
    std::int32_t combo_seen_ = 0;
    std::int32_t best_combo_ = 0;
    std::uint32_t best_combo_tricks_ = 0;
    std::string best_combo_text_;
    ComboSink combo_sink_;
    std::uint32_t cash_seen_ = 0;
    std::int64_t cash_ = 0;

    // bailed lines, specials, goals (S11, S12)
    std::int64_t bailed_lines_ = 0;
    std::int64_t specials_ = 0;
    std::uint32_t goals_seen_ = 0;
    std::vector<stats::Record> goals_;
    std::int64_t special_ticks_ = 0;
    bool prev_special_ = false;

    // where (S13)
    struct CellSlot {
        std::int32_t cx = 0;
        std::int32_t cz = 0;
        std::int64_t ticks = 0;
        bool used = false;
    };
    std::array<CellSlot, kCellCapacity> cells_{};
    std::size_t cells_used_ = 0;
    std::array<stats::Spot, kBailSpotsMax> spots_{};
    std::size_t spots_used_ = 0;
    std::int64_t checkpoints_ = 0;
    std::uint32_t score_seen_ = 0;
    std::int64_t points_ = 0;

public:
    // for the test: the cells in use and the spots kept
    std::size_t cells_used() const { return cells_used_; }
    std::size_t spots_used() const { return spots_used_; }
};

}  // namespace opentony::kitdll::statscol
