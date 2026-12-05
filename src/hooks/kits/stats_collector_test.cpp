// The stats collector (stats_collector.hpp) driven with made-up samples, the file read back through the launcher's reader (src/launcher/stats.hpp): a plain visit,
// a Retry, a pause, a counter reset in the middle, a cheat switched on, a checkpoint then a close, a shutdown with a visit open, the visits that are not visits
// (shell, load, replay, two players, the demo), a short visit, and the same play sampled at 30, 60 and 120 polls a second. S4's motion; S5's trick stack (a landed
// line, a bailed one, a gap, a switch trick, a stack seen at every second poll, a line begun in the landing frame, the best combo, the landings, career cash).
// S11's bailed lines (a line of three, a landing and a bail at one poll, gaps by their brackets, a special), S12's career goals and the special meter, S13's ride
// cells (the same at 30 and 60 polls a second, a teleport, the 500 bail spots, an hour on one level and the file's size).
#include "stats_collector.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace sc = opentony::kitdll::statscol;
namespace st = opentony::stats;

namespace {

int g_failures = 0;
#define CHECK(condition)                                                                       \
    do {                                                                                       \
        if (!(condition)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #condition); \
            ++g_failures;                                                                      \
        }                                                                                      \
    } while (0)

constexpr std::time_t kStart = 1764180200;

bool near(std::int64_t a, std::int64_t b, std::int64_t within) { return a >= b - within && a <= b + within; }

// The trick stack as the game would hold it: entries stay in memory after the count goes to 0, until a push overwrites them
struct FakeStack final : sc::StackReader {
    std::array<sc::StackEntry, sc::kStackMax> entries{};
    std::map<std::uint32_t, std::string> names;   // pointer -> text
    char combo[sc::kComboTextMax] = {};
    mutable int name_reads = 0;
    sc::StackEntry entry(std::uint32_t index) const override { return entries.at(index); }
    void name(std::uint32_t ptr, char* out, std::size_t size) const override {
        ++name_reads;
        const auto found = names.find(ptr);
        const std::string text = found == names.end() ? std::string() : found->second.substr(0, size - 1);
        std::memcpy(out, text.c_str(), text.size() + 1);
    }
    void best_combo_text(char* out, std::size_t size) const override { std::memcpy(out, combo, size); }
    std::map<int, std::string> goals;   // goal number -> its words (S12)
    void goal_text(std::int32_t, int goal, char* out, std::size_t size) const override {
        const auto found = goals.find(goal);
        const std::string text = found == goals.end() ? std::string() : found->second.substr(0, size - 1);
        std::memcpy(out, text.c_str(), text.size() + 1);
    }
    std::uint32_t pointer(const std::string& text) {   // one pointer a spelling, as the game's strings
        for (const auto& [ptr, name] : names) {
            if (name == text) {
                return ptr;
            }
        }
        const std::uint32_t ptr = 0x00530000u + static_cast<std::uint32_t>(names.size()) * 0x40;
        names[ptr] = text;
        return ptr;
    }
};

struct Rig {
    fs::path file;
    FakeStack stack;
    std::vector<std::string> logs;
    sc::Collector collector;
    std::uint32_t time = 0;   // the game's clock, 1/60 s ticks
    std::uint32_t acc = 0;
    sc::Sample s;
    std::time_t wall = kStart + 30;
    double pos[3] = {0.0, 0.0, 0.0};   // world units (written to the sample as Q12)
    double ups[3] = {0.0, 0.0, 0.0};   // the skater's velocity in units a second

    explicit Rig(const std::string& name)
        : file(fs::temp_directory_path() / ("ot_stats_collector_" + name + ".tsv")),
          collector((fs::remove(file), file), [this](const std::string& line) { logs.push_back(line); }, kStart) {
        s.players = 1;
        s.mode = 2;
        s.level = 0;
        s.skater = 1;
        s.have_player = true;
        s.player = 0x054c9530;
        s.stack = &stack;
    }
    ~Rig() { fs::remove(file); }

    void poll() { collector.poll(s, wall); }
    // `ticks` of game time at `rate` polls a second, in play (the clock runs, the status is 0)
    // (the clock is whole ticks: at 120 polls a second it steps 0, 1, 0, 1 ...)
    // the skater moves at `ups` a frame of 1/rate s (a frame moves the skater even when the whole-tick clock does not step, as at 120 fps)
    void play(std::uint32_t ticks, int rate = 30) {
        const std::uint32_t target = time + ticks;
        while (time < target) {
            acc += 60;
            time += acc / static_cast<std::uint32_t>(rate);
            acc %= static_cast<std::uint32_t>(rate);
            s.game_time = time;
            for (int k = 0; k < 3; ++k) {
                pos[k] += ups[k] / rate;
                s.pos[k] = static_cast<std::int32_t>(pos[k] * 4096.0);
                s.vel[k] = static_cast<std::int32_t>(ups[k] / 30.0 * 4096.0);
            }
            poll();
        }
    }
    void doing(std::uint32_t state, std::uint32_t manual = 0, std::uint32_t bailing = 0) {
        s.state = state;
        s.manual = manual;
        s.bailing = bailing;
    }
    void moving(double x, double y, double z) {
        ups[0] = x;
        ups[1] = y;
        ups[2] = z;
    }
    void to_shell() {
        s.loop_exit = 7;
        poll();
    }
    void level_start() {   // a load (exit 7), then the loop with the clock at 0 and the skater's counters at 0
        s.loop_exit = 7;
        poll();
        poll();
        s.loop_exit = 0;
        s.status = 0;
        s.paused = 0;
        s.pause2 = 0;
        s.landed = 0;
        s.bailed = 0;
        time = 0;
        s.game_time = 0;
        poll();
    }
    void pause(std::uint32_t ticks) {   // the pause menu: status 1 and the pause word, the clock stands still, polls go on at 30 a second
        s.status = 1;
        s.paused = 1;
        for (std::uint32_t k = 0; k < ticks; k += 2) {
            poll();
        }
        s.status = 0;
        s.paused = 0;
    }
    st::File read() const { return st::load(file); }
    // the trick stack: a push (no poll), a landing (the count to 0, the landed counter up by the line), a bail
    void push(const std::string& name, std::int32_t kind = 0, bool switched = false) {
        stack.entries.at(s.stack_count) = sc::StackEntry{stack.pointer(name), kind, switched};
        ++s.stack_count;
    }
    void land() {
        s.landed += s.stack_count;
        s.stack_count = 0;
    }
    void bail() {
        s.bailed += 1;
        s.stack_count = 0;
    }
};

const st::Record* record_line(const st::Visit& v, const std::string& key, const std::string& text = "") {
    for (const st::Record& r : v.records) {
        if (r.key == key && (text.empty() || r.text == text)) {
            return &r;
        }
    }
    return nullptr;
}
const st::Trick* trick(const st::Visit& v, const std::string& name) {
    for (const st::Trick& t : v.tricks) {
        if (t.name == st::trick_case(name)) {   // the file's names come back in one case
            return &t;
        }
    }
    return nullptr;
}

void test_a_plain_visit() {
    Rig r("plain");
    r.level_start();
    r.play(60 * 20);
    r.s.landed = 3;
    r.s.score = 500;
    r.play(60 * 10);
    r.s.bailed = 2;
    r.s.score = 1200;
    r.play(16);
    r.s.score = 200;   // the score went back (a new run): what it gains from there counts too
    r.play(14);
    r.to_shell();
    const st::File f = r.read();
    CHECK(f.visits.size() == 1);
    CHECK(f.visits.at(0).counter("points") == 1200 + 200);
    CHECK(f.bad_lines == 0);
    const st::Visit& v = f.visits.at(0);
    CHECK(v.mode == "free");
    CHECK(v.level == 0 && v.level_name == "Hangar");
    CHECK(v.skater == 1 && v.skater_name == "Bob Burnquist");
    CHECK(!v.cheat);
    CHECK(v.date == sc::local_date(kStart + 30));
    CHECK(v.millis == 30500);   // 20 + 10 + 0.5 seconds skated; the first poll starts the clock
    CHECK(v.counter("tricks") == 3);
    CHECK(v.counter("bails") == 2);
    CHECK(v.counter(st::kSessionKey) == kStart);
    CHECK(v.id == static_cast<std::int64_t>(kStart) * sc::kIdSpan);
}

void test_modes_and_levels() {
    Rig r("modes");
    r.s.mode = 1;
    r.s.level = 4;
    r.s.skater = 0;
    r.level_start();
    r.play(600);
    r.to_shell();
    r.s.mode = 3;
    r.s.level = 13;   // the custom park
    r.level_start();
    r.play(600);
    r.to_shell();
    const st::File f = r.read();
    CHECK(f.visits.size() == 2);
    CHECK(f.visits.at(0).mode == "career" && f.visits.at(0).level == 4 && f.visits.at(0).skater_name == "Tony Hawk");
    CHECK(f.visits.at(1).mode == "single" && f.visits.at(1).level == 13);
    CHECK(f.visits.at(0).id != f.visits.at(1).id);
}

void test_retry_is_two_visits() {
    Rig r("retry");
    r.level_start();
    r.play(600);
    r.s.landed = 4;
    r.play(60);
    r.level_start();   // Retry: the load (exit 7) between, the clock back at 0, the counters at 0
    r.play(900);
    r.to_shell();
    const st::File f = r.read();
    CHECK(f.visits.size() == 2);
    CHECK(f.visits.at(0).millis == 11000);
    CHECK(f.visits.at(0).counter("tricks") == 4);
    CHECK(f.visits.at(1).counter("tricks") == 0);
    CHECK(f.visits.at(1).millis == 15000);
}

void test_retry_in_one_loop() {
    // a clock that goes back with no poll between (the loop's own restart): a new visit, not a negative step
    Rig r("restart");
    r.level_start();
    r.play(1200);
    r.time = 0;
    r.s.game_time = 0;
    r.s.landed = 0;
    r.poll();
    r.play(600);
    r.to_shell();
    const st::File f = r.read();
    CHECK(f.visits.size() == 2);
    CHECK(f.visits.at(0).millis == 20000);
    CHECK(f.visits.at(1).millis == 10000);
}

void test_pause_is_not_time() {
    Rig r("pause");
    r.level_start();
    r.play(600);
    r.pause(600);   // ten seconds in the menu
    r.play(600);
    r.to_shell();
    const st::File f = r.read();
    CHECK(f.visits.size() == 1);
    CHECK(near(f.visits.at(0).millis, 20000, 70));   // the step into the pause and the step out of it are not counted: a frame lost at most
}

void test_end_screens_are_not_time() {
    Rig r("end");
    r.level_start();
    r.play(600);
    r.s.status = 14;   // End Run: the end screens, the pause word 1, the clock still
    r.s.paused = 1;
    for (int k = 0; k < 100; ++k) {
        r.poll();
    }
    r.s.landed = 1;   // a trick scored on the way out still counts
    r.poll();
    r.to_shell();
    const st::File f = r.read();
    CHECK(f.visits.size() == 1 && f.visits.at(0).millis == 10000 && f.visits.at(0).counter("tricks") == 1);
}

void test_counter_reset_in_the_middle() {
    Rig r("reset");
    r.level_start();
    r.play(600);
    r.s.landed = 5;
    r.s.bailed = 1;
    r.play(60);
    r.s.landed = 2;   // down: reset, and 2 landed since
    r.s.bailed = 0;
    r.play(60);
    r.s.landed = 3;
    r.play(60);
    r.to_shell();
    const st::File f = r.read();
    CHECK(f.visits.size() == 1);
    CHECK(f.visits.at(0).counter("tricks") == 5 + 2 + 1);
    CHECK(f.visits.at(0).counter("bails") == 1);
}

void test_a_cheat_marks_the_visit() {
    Rig r("cheat");
    r.level_start();
    r.play(600);
    r.s.cheat = true;
    r.pause(10);
    r.s.cheat = false;   // switched off again: the visit stays marked
    r.play(600);
    r.to_shell();
    r.level_start();
    r.play(600);
    r.to_shell();
    const st::File f = r.read();
    CHECK(f.visits.size() == 2);
    CHECK(f.visits.at(0).cheat);
    CHECK(!f.visits.at(1).cheat);
    CHECK(st::lifetime(f.visits).marked_visits == 1);
}

void test_checkpoints_then_a_close() {
    Rig r("checkpoint");
    r.level_start();
    r.s.landed = 1;
    r.play(60 * 59);
    CHECK(!fs::exists(r.file));   // under a minute: nothing on disk
    r.play(60 * 2);
    {
        const st::File f = r.read();   // the first checkpoint, at 60 s
        CHECK(f.visits.size() == 1);
        CHECK(f.visits.at(0).millis == 60000);
        CHECK(f.visits.at(0).counter("tricks") == 1);
    }
    r.play(60 * 60);   // a second one at 120 s
    r.s.landed = 4;
    r.play(60 * 30);
    r.to_shell();
    const st::File f = r.read();
    CHECK(f.visits.size() == 1);   // the last line of the id wins
    CHECK(f.visits.at(0).millis == 151000);
    CHECK(f.visits.at(0).counter("tricks") == 4);
    CHECK(f.bad_lines == 0);
    CHECK(r.collector.visits_written() == 3);
}

void test_a_crash_keeps_the_checkpoint() {
    Rig r("crash");
    r.level_start();
    r.play(60 * 90);   // one checkpoint at 60 s, then the process dies: no close
    const st::File f = r.read();
    CHECK(f.visits.size() == 1 && f.visits.at(0).millis == 60000);
}

void test_shutdown_with_a_visit_open() {
    Rig r("shutdown");
    r.level_start();
    r.s.bailed = 1;
    r.play(60 * 12);
    r.collector.shutdown();
    r.collector.shutdown();   // twice: nothing more
    const st::File f = r.read();
    CHECK(f.visits.size() == 1 && f.visits.at(0).millis == 12000 && f.visits.at(0).counter("bails") == 1);
    CHECK(r.collector.visits_written() == 1);
}

void test_what_is_not_a_visit() {
    {
        Rig r("shell");   // the menus: the loop's exit code is not 0, or there is no player
        r.s.loop_exit = 7;
        r.play(1200);
        r.s.loop_exit = 0;
        r.s.player = 0;
        r.s.have_player = false;
        r.play(1200);
        r.collector.shutdown();
        CHECK(!fs::exists(r.file));
    }
    auto none = [](const char* name, auto change) {
        Rig r(name);
        r.level_start();
        change(r.s);
        r.play(1200);
        r.to_shell();
        CHECK(!fs::exists(r.file));
    };
    none("replay", [](sc::Sample& s) { s.replay = 2; });
    none("two", [](sc::Sample& s) { s.players = 2; });
    none("demo", [](sc::Sample& s) { s.demo = 1; });
    none("net", [](sc::Sample& s) { s.net = 1; });
    none("horse", [](sc::Sample& s) { s.mode = 7; });
    none("mode10", [](sc::Sample& s) { s.mode = 10; });
}

void test_a_replay_ends_the_visit() {
    Rig r("replayend");
    r.level_start();
    r.play(900);
    r.s.loop_exit = 7;   // "play replay": its own level loop
    r.poll();
    r.s.loop_exit = 0;
    r.s.replay = 2;
    r.time = 0;
    r.s.game_time = 0;
    r.play(1800);
    r.to_shell();
    const st::File f = r.read();
    CHECK(f.visits.size() == 1 && f.visits.at(0).millis == 15000);
}

void test_short_visits() {
    Rig r("short");
    r.level_start();
    r.play(60 * 3);
    r.to_shell();   // 3 s, nothing done: not written
    CHECK(!fs::exists(r.file));
    r.level_start();
    r.play(60 * 3);
    r.s.landed = 1;
    r.play(30);
    r.to_shell();   // under 5 s with a trick: written
    r.level_start();
    r.play(60 * 3);
    r.s.bailed = 1;
    r.play(30);
    r.to_shell();   // a bail is something done too
    r.level_start();
    r.play(60 * 6);
    r.to_shell();   // 6 s: written
    const st::File f = r.read();
    CHECK(f.visits.size() == 3);
}

void test_the_same_play_at_every_rate() {
    std::int64_t millis[3] = {};
    std::int64_t paused[3] = {};
    std::int64_t tricks[3] = {};
    const int rates[3] = {30, 60, 120};
    for (int k = 0; k < 3; ++k) {
        {
            Rig r("rate" + std::to_string(rates[k]));
            r.level_start();
            r.play(600, rates[k]);
            r.s.landed = 2;
            r.play(60, rates[k]);
            r.to_shell();
            const st::File f = r.read();
            CHECK(f.visits.size() == 1);
            millis[k] = f.visits.at(0).millis;
            tricks[k] = f.visits.at(0).counter("tricks");
        }
        {
            Rig r("ratepause" + std::to_string(rates[k]));
            r.level_start();
            r.play(600, rates[k]);
            r.pause(300);
            r.play(1200, rates[k]);
            r.to_shell();
            const st::File f = r.read();
            CHECK(f.visits.size() == 1);
            paused[k] = f.visits.at(0).millis;
        }
    }
    CHECK(millis[0] == 11000 && millis[1] == 11000 && millis[2] == 11000);   // exactly the same seconds at 30, 60 and 120 polls a second
    CHECK(tricks[0] == 2 && tricks[1] == 2 && tricks[2] == 2);
    CHECK(near(paused[0], 30000, 70) && near(paused[1], 30000, 70) && near(paused[2], 30000, 70));   // a pause costs the step on each side of it, at most
}

void test_a_step_that_is_a_stall() {
    Rig r("stall");
    r.level_start();
    r.play(600);
    r.time += 60 * 60;   // an hour of clock in one step (a debugger, a suspended machine): not skating
    r.s.game_time = r.time;
    r.poll();
    r.play(600);
    r.to_shell();
    const st::File f = r.read();
    CHECK(f.visits.size() == 1 && f.visits.at(0).millis == 20000);
}

void test_a_write_error_logs_once() {
    Rig r("error");
    const fs::path blocked = fs::temp_directory_path() / "ot_stats_collector_no_such_dir" / "nested" / "stats.tsv";
    sc::Collector collector(blocked, [&r](const std::string& line) { r.logs.push_back(line); }, kStart);
    r.s.game_time = 0;
    collector.poll(r.s, r.wall);
    for (std::uint32_t t = 2; t < 60 * 130; t += 2) {
        r.s.game_time = t;
        collector.poll(r.s, r.wall);
    }
    collector.shutdown();
    CHECK(r.logs.size() == 1);
    CHECK(!r.logs.empty() && r.logs[0].rfind("stats: ", 0) == 0);
    CHECK(collector.visits_written() == 0);
}

void test_a_file_with_a_hand_edit() {
    Rig r("handedit");
    r.level_start();
    r.play(600);
    r.to_shell();
    CHECK(r.read().visits.size() == 1);
    {   // an editor dropped the last line end
        std::ifstream in(r.file, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        CHECK(!text.empty() && text.back() == '\n');
        text.pop_back();
        std::ofstream out(r.file, std::ios::binary | std::ios::trunc);
        out << text;
    }
    r.level_start();
    r.play(600);
    r.to_shell();
    const st::File f = r.read();
    CHECK(f.visits.size() == 2 && f.bad_lines == 0);
}

std::int64_t record(const st::Visit& v, const std::string& key) {
    for (const st::Record& r : v.records) {
        if (r.key == key) {
            return r.value;
        }
    }
    return 0;
}

// A ride: 2 s rolling at 2,000 units/s, a 3 s grind at 1,500 (and dropping at 300), 0.5 s in the air off the rail, 1 s of a manual, 2 s on a wall, 1 s on a lip,
// back to the ground. Each step goes to what the skater was doing at its first poll, so a part is within one poll of its length.
st::Visit ride(const std::string& name, int rate) {
    Rig r(name);
    r.level_start();
    r.doing(0);
    r.moving(2000, 0, 0);
    r.play(120, rate);
    r.doing(4);
    r.moving(0, 300, 1500);
    r.play(180, rate);
    r.doing(1);
    r.moving(1000, 0, 0);
    r.play(30, rate);
    r.doing(0, 2);
    r.moving(1000, 0, 0);
    r.play(60, rate);
    r.doing(5);
    r.play(120, rate);
    r.doing(8);
    r.moving(0, 0, 0);
    r.play(60, rate);
    r.doing(7);
    r.play(60, rate);
    r.to_shell();
    const st::File f = r.read();
    CHECK(f.visits.size() == 1);
    return f.visits.empty() ? st::Visit{} : f.visits.at(0);
}

void test_motion_parts_of_a_ride() {
    const st::Visit v = ride("ride", 30);
    const std::int64_t poll = 34;   // a poll at 30 a second, in milliseconds
    CHECK(v.millis == 10500);
    CHECK(near(v.counter("grind_ms"), 3000, poll));
    CHECK(near(v.counter("air_ms"), 500, poll));
    CHECK(near(v.counter("manual_ms"), 1000, poll));
    CHECK(near(v.counter("wall_ms"), 2000, poll));
    CHECK(near(v.counter("lip_ms"), 1000, poll));
    // flat distance: 4,000 rolling, 4,500 along the rail, 500 in the air, 1,000 of manual, 2,000 on the wall; a rail's length has its drop in it as well
    CHECK(near(v.counter("dist"), 4000 + 4500 + 500 + 1000 + 2000, 80));
    CHECK(near(v.counter("grind_dist"), 4589, 80));   // 3 s at sqrt(1500^2 + 300^2) = 1,530 units/s
    CHECK(near(record(v, "longest_grind_ms"), 3000, poll));
    CHECK(near(record(v, "longest_grind_dist"), 4589, 80));
    CHECK(near(record(v, "longest_manual_ms"), 1000, poll));
    CHECK(near(record(v, "longest_manual_dist"), 1000, 80));   // 1 s of manual at 1,000 units/s
    CHECK(near(record(v, "longest_air_ms"), 500, poll));
    CHECK(near(record(v, "top_speed"), 2000, 1));
    CHECK(record(v, "longest_clean_ms") == 10500);   // no bail: the whole visit
    CHECK(record(v, "highest_air") == 0);            // the air went sideways
}

void test_motion_at_every_rate() {
    const st::Visit a = ride("ride30", 30), b = ride("ride60", 60), c = ride("ride120", 120);
    for (const char* key : {"grind_ms", "air_ms", "manual_ms", "wall_ms", "lip_ms"}) {
        CHECK(near(a.counter(key), b.counter(key), 34) && near(a.counter(key), c.counter(key), 34));
    }
    for (const char* key : {"dist", "grind_dist"}) {
        CHECK(near(a.counter(key), b.counter(key), 80) && near(a.counter(key), c.counter(key), 80));
    }
    for (const char* key : {"longest_grind_ms", "longest_manual_ms", "longest_air_ms"}) {
        CHECK(near(record(a, key), record(b, key), 34) && near(record(a, key), record(c, key), 34));
    }
    CHECK(near(record(b, "top_speed"), 2000, 1) && near(record(c, "top_speed"), 2000, 1));
}

void test_a_gap_between_two_rails() {   // a grind, a hop through the air, a longer grind: two streaks, one total
    Rig r("rails");
    r.level_start();
    r.s.landed = 1;   // under 5 s: a trick keeps the visit
    r.moving(1500, 0, 0);
    r.doing(4);
    r.play(60);
    r.doing(1);
    r.play(18);
    r.doing(4);
    r.play(120);
    r.doing(0);
    r.play(30);
    r.to_shell();
    const st::Visit v = r.read().visits.at(0);
    CHECK(near(v.counter("grind_ms"), 3000, 34));
    CHECK(near(record(v, "longest_grind_ms"), 2000, 34));
    CHECK(near(record(v, "longest_grind_dist"), 3000, 60));
}

void test_a_teleport_is_no_distance() {
    Rig r("teleport");
    r.level_start();
    r.s.landed = 1;   // under 5 s: a trick keeps the visit
    r.moving(1000, 0, 0);
    r.play(120);
    r.pos[0] += 100000;   // put back at the start point
    r.play(120);
    r.to_shell();
    const st::Visit v = r.read().visits.at(0);
    CHECK(near(v.counter("dist"), 4000, 60));
}

void test_a_spike_is_no_top_speed() {   // one poll of a collision's velocity, and a burst too short to hold
    Rig r("spike");
    r.level_start();
    r.moving(1000, 0, 0);
    r.play(120);
    r.moving(9000, 0, 0);
    r.play(2);
    r.moving(1000, 0, 0);
    r.play(120);
    r.moving(3000, 0, 0);
    r.play(10);   // a sixth of a second
    r.moving(1000, 0, 0);
    r.play(60);
    r.to_shell();
    const st::Visit v = r.read().visits.at(0);
    CHECK(near(record(v, "top_speed"), 1000, 1));
}

void test_the_highest_air() {   // up 700 units from the lip and back down below it (y points down)
    Rig r("vert");
    r.level_start();
    r.s.landed = 1;   // under 5 s: a trick keeps the visit
    r.moving(0, 0, 1000);
    r.play(60);
    r.doing(2);
    r.moving(0, -1400, 0);
    r.play(30);
    r.moving(0, 1400, 0);
    r.play(36);
    r.doing(0);
    r.moving(0, 0, 1000);
    r.play(30);
    r.to_shell();
    const st::Visit v = r.read().visits.at(0);
    CHECK(near(record(v, "highest_air"), 700, 25));
    CHECK(near(record(v, "longest_air_ms"), 1100, 34));
}

void test_the_biggest_drop() {   // up 150 from a roof, then 1,300 down to the ground below it: a drop of 1,300 from the top (y points down)
    Rig r("drop");
    r.level_start();
    r.s.landed = 1;
    r.moving(1000, 0, 0);
    r.play(60);
    r.doing(2);
    r.moving(1000, -600, 0);
    r.play(15);   // up 150
    r.moving(1000, 1300, 0);
    r.play(60);   // down 1,300: 1,150 below the take-off
    r.doing(0);
    r.moving(1000, 0, 0);
    r.play(60);   // landed clean
    // a bigger one bailed at the landing counts for nothing
    r.doing(2);
    r.moving(1000, 4000, 0);
    r.play(60);   // down 4,000
    r.doing(0, 0, 1);
    r.moving(0, 0, 0);
    r.play(60);
    r.doing(0);
    r.play(30);
    r.to_shell();
    const st::Visit v = r.read().visits.at(0);
    CHECK(near(record(v, "biggest_drop"), 1300, 25));
    CHECK(near(record(v, "highest_air"), 150, 25));
    CHECK(record(v, "top_speed") > 1000);   // still recorded (the falls are faster than the roll)
}

void test_a_drop_bailed_after_landing_does_not_count() {   // lands, then bails within half a second
    Rig r("dropbail");
    r.level_start();
    r.s.landed = 1;
    r.moving(1000, 0, 0);
    r.play(60);
    r.doing(2);
    r.moving(1000, 1000, 0);
    r.play(60);   // down 1,000
    r.doing(0);
    r.moving(1000, 0, 0);
    r.play(6);
    r.doing(0, 0, 1);   // the bail comes a fifth of a second after touching down
    r.moving(0, 0, 0);
    r.play(60);
    r.doing(0);
    r.play(30);
    r.to_shell();
    const st::Visit v = r.read().visits.at(0);
    CHECK(record(v, "biggest_drop") == 0);
}

void test_a_bail_is_not_air_and_breaks_the_clean_run() {
    Rig r("bail");
    r.level_start();
    r.moving(1000, 0, 0);
    r.play(600);   // 10 s clean
    r.doing(1, 0, 1);
    r.moving(5000, -2000, 0);   // thrown
    r.play(60);
    r.doing(0, 0, 1);   // on the ground, getting up
    r.moving(0, 0, 0);
    r.play(60);
    r.doing(0);
    r.moving(1000, 0, 0);
    r.play(300);   // 5 s clean
    r.doing(1, 0, 1);
    r.play(30);
    r.doing(0);
    r.play(120);
    r.to_shell();
    const st::Visit v = r.read().visits.at(0);
    CHECK(v.counter("air_ms") == 0);
    CHECK(near(v.counter("dist"), 10000 + 5000 + 2000, 80));   // the bails' throws are not skated
    CHECK(near(record(v, "longest_clean_ms"), 10000, 34));
    CHECK(near(record(v, "top_speed"), 1000, 1));
}

void test_a_pause_does_not_break_a_grind() {
    Rig r("pausegrind");
    r.level_start();
    r.s.landed = 1;   // under 5 s: a trick keeps the visit
    r.moving(1500, 0, 0);
    r.doing(4);
    r.play(90);
    r.pause(600);
    r.play(90);
    r.doing(0);
    r.play(30);
    r.to_shell();
    const st::Visit v = r.read().visits.at(0);
    CHECK(near(record(v, "longest_grind_ms"), 3000, 70));   // the pause adds nothing; the step on each side of it is lost
    CHECK(near(v.counter("grind_ms"), 3000, 70));
}

void test_a_checkpoint_has_the_motion_so_far() {
    Rig r("motioncheck");
    r.level_start();
    r.moving(1000, 0, 0);
    r.doing(4);
    r.play(60 * 61);
    const st::File f = r.read();   // the checkpoint at 60 s: the grind so far
    CHECK(f.visits.size() == 1 && near(record(f.visits.at(0), "longest_grind_ms"), 60000, 34) && near(f.visits.at(0).counter("grind_dist"), 60000, 60));
}


void test_a_landed_line_and_a_bailed_one() {
    Rig r("lines");
    r.level_start();
    r.play(30);
    r.push("kickflip");
    r.play(10);
    r.push("BS Boardslide", 1);
    r.play(60);
    r.push("manual", 1);
    r.play(30);
    r.land();
    r.play(30);
    r.push("heelflip");   // a bailed line: its tricks are tries (S11), the last one the trick bailed on
    r.play(10);
    r.push("50-50", 1);
    r.play(10);
    r.bail();
    r.play(60);
    r.to_shell();
    const st::Visit v = r.read().visits.at(0);
    CHECK(v.tricks.size() == 5 && v.tricks[0].name == "Kickflip" && v.tricks[1].name == "BS Boardslide" && v.tricks[2].name == "Manual");
    CHECK(v.tricks[0].landed == 1 && v.tricks[0].switched == 0 && v.tricks[0].bailed == 0);
    CHECK(trick(v, "Heelflip") != nullptr && trick(v, "Heelflip")->landed == 0 && trick(v, "Heelflip")->bailed == 1 && trick(v, "Heelflip")->bailed_on == 0 &&
          trick(v, "50-50") != nullptr && trick(v, "50-50")->bailed == 1 && trick(v, "50-50")->bailed_on == 1);
    CHECK(v.counter("lines_landed") == 1 && v.counter("tricks") == 3 && v.counter("bails") == 1 && v.counter("gaps") == 0 && v.counter("switch") == 0);
    const st::Record* longest = record_line(v, "longest_line");
    CHECK(longest != nullptr && longest->value == 3 && longest->text == "Kickflip + BS Boardslide + Manual");
    CHECK(v.counters.count("cash") == 0);   // free skate: no cash
}

void test_a_gap_a_switch_trick_and_case() {
    Rig r("gaps");
    r.level_start();
    r.play(30);
    r.push("kickflip", 0, true);
    r.play(10);
    r.push("Kicker Gap", 2);
    r.play(10);
    r.land();
    r.play(30);
    r.push("KICKFLIP");
    r.play(10);
    r.push("50-50", 1);
    r.play(10);
    r.push("50-50", 1);
    r.play(10);
    r.push("KICKER GAP", 2);
    r.push("Over the Pipe", 2);
    r.play(10);
    r.land();
    r.play(30);
    r.to_shell();
    const st::Visit v = r.read().visits.at(0);
    const st::Trick* kickflip = trick(v, "Kickflip");   // the file's names come back in one case (stats::trick_case)
    CHECK(kickflip != nullptr && kickflip->landed == 2 && kickflip->switched == 1);   // KICKFLIP and kickflip are one entry
    CHECK(trick(v, "50-50") != nullptr && trick(v, "50-50")->landed == 2 && trick(v, "Kicker Gap") == nullptr);
    CHECK(v.counter("gaps") == 3 && v.counter("switch") == 1 && v.counter("lines_landed") == 2 && v.counter("tricks") == 7);
    const st::Record* kicker = record_line(v, "gap", "Kicker Gap");
    const st::Record* pipe = record_line(v, "gap", "Over the Pipe");
    CHECK(kicker != nullptr && kicker->value == 2 && pipe != nullptr && pipe->value == 1 && record_line(v, "gap", "KICKER GAP") == nullptr);
    CHECK(record_line(v, "longest_line") != nullptr && record_line(v, "longest_line")->value == 3 && record_line(v, "longest_line")->text == "Kickflip + 50-50 + 50-50");
    const auto gaps = st::gaps_found({v});
    CHECK(gaps.size() == 2 && st::best_records({v}).count("gap") == 0);
}

void test_a_stack_seen_at_every_second_poll() {
    Rig r("sparse");
    r.level_start();
    r.play(30);
    r.push("ollie");
    r.push("kickflip");   // two pushes between two polls
    r.play(2);
    r.push("nosegrind", 1);
    r.push("Kicker Gap", 2);   // pushed in the landing frame: no poll saw it, the memory still has it
    r.land();
    r.play(30);
    r.to_shell();
    const st::Visit v = r.read().visits.at(0);
    CHECK(trick(v, "ollie") != nullptr && trick(v, "kickflip") != nullptr && trick(v, "nosegrind") != nullptr && v.counter("gaps") == 1);
    CHECK(record_line(v, "longest_line") != nullptr && record_line(v, "longest_line")->value == 3 && v.counter("lines_landed") == 1);
}

void test_a_line_begun_in_the_landing_frame() {
    Rig r("overwrite");
    r.level_start();
    r.play(30);
    r.push("heelflip");
    r.play(4);
    r.push("manual", 1);
    r.play(4);
    r.land();
    r.push("kickflip");   // the same frame: entry 0 is the new line's
    r.play(4);
    r.push("crooked grind", 1);
    r.play(4);
    r.land();
    r.play(30);
    r.to_shell();
    const st::Visit v = r.read().visits.at(0);
    CHECK(v.tricks.size() == 4 && trick(v, "heelflip") != nullptr && trick(v, "manual") != nullptr && trick(v, "kickflip") != nullptr && trick(v, "crooked grind") != nullptr);
    CHECK(v.counter("lines_landed") == 2 && v.counter("tricks") == 4);
}

void test_names_are_read_once() {
    Rig r("namereads");
    r.level_start();
    r.push("kickflip");
    r.push("50-50", 1);
    r.play(60 * 5);   // 150 polls with the same two entries
    r.land();
    r.play(30);
    CHECK(r.stack.name_reads == 2);
    r.to_shell();
}

void test_landings_and_the_best_combo() {
    Rig r("combo");
    r.level_start();
    r.play(30);
    r.s.perfect = 1;   // one poll each, and one held for two polls counts once
    r.play(1);
    r.s.perfect = 0;
    r.play(10);
    r.s.sloppy = 1;
    r.play(4);   // two polls
    r.s.sloppy = 0;
    r.play(10);
    r.s.perfect = 1;
    r.play(1);
    r.s.perfect = 0;
    const char* const lines[3] = {"", "fs shove it +", "~Perfect!] nose manual + VARIAL KICKFLIP"};
    for (int k = 0; k < 3; ++k) {
        std::strncpy(r.stack.combo + k * 0x64, lines[k], 0x63);
    }
    r.s.best_combo = 1500;
    r.s.best_combo_tricks = 3;
    r.play(10);
    std::memset(r.stack.combo, 0, sizeof r.stack.combo);   // a smaller line later does not replace it (the game would not change it either)
    r.s.best_combo = 900;
    r.play(60 * 5);   // a visit with no trick counted is kept only past 5 s
    r.to_shell();
    const st::Visit v = r.read().visits.at(0);
    CHECK(v.counter("perfect") == 2 && v.counter("sloppy") == 1);
    const st::Record* combo = record_line(v, "best_combo");
    CHECK(combo != nullptr && combo->value == 1500 && combo->text == "3 tricks: fs shove it + nose manual + VARIAL KICKFLIP");
    CHECK(sc::combo_text("|Sloppy] ollie", 14) == "" && sc::combo_text("", 0).empty());
    char one[0x64 * 3] = {};
    std::strcpy(one + 0xc8, "|Sloppy] kickflip");
    CHECK(sc::combo_text(one, sizeof one) == "kickflip");
}

void test_a_retry_keeps_the_best_combo() {
    Rig r("comboretry");
    r.level_start();
    r.play(30);
    std::strcpy(r.stack.combo + 0xc8, "kickflip + 50-50");
    r.s.best_combo = 400;
    r.s.best_combo_tricks = 2;
    r.play(60 * 6);
    r.s.best_combo = 0;   // the Retry rebuilds the skater
    r.s.best_combo_tricks = 0;
    r.level_start();
    r.play(60 * 6);
    r.to_shell();
    const st::File f = r.read();
    CHECK(f.visits.size() == 2 && record_line(f.visits[0], "best_combo") != nullptr && record_line(f.visits[0], "best_combo")->text == "2 tricks: kickflip + 50-50" &&
          record_line(f.visits[1], "best_combo") == nullptr);
}

// The combo board's line: one call when a visit closes with a combo, the best of the visit, none for a checkpoint, a visit without a combo or one with a cheat
void test_the_combo_sink() {
    struct Combo {
        std::int32_t level, skater;
        std::int64_t points;
        std::uint32_t tricks;
    };
    Rig r("combosink");
    std::vector<Combo> got;
    r.collector.set_combo_sink([&](std::int32_t level, std::int32_t skater, std::int64_t points, std::uint32_t tricks) { got.push_back({level, skater, points, tricks}); });
    r.s.level = 12;
    r.level_start();
    r.play(30);
    r.s.best_combo = 800;
    r.s.best_combo_tricks = 2;
    r.play(30);
    r.s.best_combo = 2400;
    r.s.best_combo_tricks = 5;
    r.play(60 * 70);   // past a checkpoint: no call yet
    CHECK(got.empty());
    r.to_shell();
    CHECK(got.size() == 1 && got[0].level == 12 && got[0].skater == 1 && got[0].points == 2400 && got[0].tricks == 5);
    r.s.best_combo = 0;   // a new level loop: a new skater
    r.s.best_combo_tricks = 0;
    r.level_start();
    r.play(60 * 6);   // no combo landed
    r.to_shell();
    CHECK(got.size() == 1);
    r.level_start();
    r.play(30);
    r.s.cheat = true;
    r.s.best_combo = 99999;
    r.s.best_combo_tricks = 40;
    r.play(30);
    r.s.cheat = false;
    r.play(60 * 6);
    r.to_shell();
    CHECK(got.size() == 1);   // a cheat at any poll of the visit
    r.s.best_combo = 0;
    r.s.best_combo_tricks = 0;
    r.level_start();
    r.play(30);
    r.s.best_combo = 600;
    r.s.best_combo_tricks = 3;
    r.s.landed = 3;   // the tricks landed with it: a short visit is kept
    r.play(30);
    r.collector.shutdown();   // the program ends with the visit open
    CHECK(got.size() == 2 && got[1].points == 600 && got[1].tricks == 3);
}

void test_career_cash() {
    Rig r("cash");
    r.s.mode = 1;
    r.s.cash = 2500;   // what the character had earned before
    r.level_start();
    r.play(60 * 3);
    r.s.cash = 2750;   // a cash icon
    r.play(60 * 3);
    r.s.cash = 3750;   // a goal's reward
    r.play(60);
    r.to_shell();
    const st::Visit v = r.read().visits.at(0);
    CHECK(v.mode == "career" && v.counter("cash") == 1250);
}

// S11: a bailed line of three (a gap in it is no trick), a trick both landed and bailed, a line landed and a bail at one poll, a bracketed gap and a special
void test_bailed_lines() {
    Rig r("bailed");
    r.level_start();
    r.play(30);
    r.push("kickflip");
    r.play(4);
    r.push("[KICKER GAP]");   // a gap that comes as an ordinary entry
    r.play(4);
    r.push("BS Boardslide", 1);
    r.play(4);
    r.push("nose manual", 1);
    r.play(4);
    r.bail();   // the line of the poll before: kickflip, the gap, the boardslide, the manual
    r.play(60);
    r.push("kickflip");
    r.play(4);
    r.push("{layback grind}", 1);   // a special
    r.play(4);
    r.push("[TABLE TRANSFER]");
    r.play(4);
    r.land();
    r.play(30);
    r.push("heelflip");
    r.play(4);
    r.land();
    r.push("50-50", 1);   // the same frame: the line landed and a bail of the next
    r.bail();
    r.play(30);
    r.to_shell();
    const st::Visit v = r.read().visits.at(0);
    const st::Trick* kf = trick(v, "kickflip");
    CHECK(kf != nullptr && kf->landed == 1 && kf->bailed == 1 && kf->bailed_on == 0);
    CHECK(trick(v, "BS Boardslide") != nullptr && trick(v, "BS Boardslide")->bailed == 1 && trick(v, "BS Boardslide")->bailed_on == 0 &&
          trick(v, "nose manual") != nullptr && trick(v, "nose manual")->bailed_on == 1 && trick(v, "nose manual")->landed == 0);
    CHECK(trick(v, "[KICKER GAP]") == nullptr && trick(v, "[TABLE TRANSFER]") == nullptr && record_line(v, "gap", "[TABLE TRANSFER]") != nullptr &&
          record_line(v, "gap", "[KICKER GAP]") == nullptr);   // a gap of a bailed line is not landed
    CHECK(trick(v, "{layback grind}") != nullptr && trick(v, "{layback grind}")->landed == 1 && v.counter("specials") == 1 && v.counter("gaps") == 1);
    CHECK(trick(v, "heelflip") != nullptr && trick(v, "heelflip")->landed == 1 && trick(v, "heelflip")->bailed == 0 && trick(v, "50-50") == nullptr);
    CHECK(v.counter("bails") == 2 && v.counter("lines_landed") == 2 && v.counter("tricks") == 4);
    // the launcher reads it: the kryptonite needs five
    CHECK(!st::kryptonite({v}).any && st::has_bailed_tricks({v}) && st::most_attempted({v}).name == "Kickflip");
}

// S12: career goals got in the visit (one already on at the start is not this visit's), their time into it and words; time with the special meter full
void test_career_goals_and_the_special_meter() {
    Rig r("goals");
    r.s.mode = 1;
    r.stack.goals = {{0, "High Score - 10,000"}, {3, "Collect S-K-A-T-E"}};
    r.s.goals = 1u << 7;   // on when the visit opens: not this visit's (the game clears the word at the level's start: never seen there)
    r.level_start();
    r.play(1);
    r.play(60 * 10);
    r.s.goals |= 1u << 3;   // 10 s in
    r.play(60 * 5);
    r.s.special = true;   // the meter full for 4 s
    r.play(60 * 4);
    r.s.special = false;
    r.s.goals |= 1u << 0;
    r.s.goals |= 1u << 5;   // a goal with no words
    r.play(60 * 2);
    r.to_shell();
    const st::Visit v = r.read().visits.at(0);
    const st::Record* skate = record_line(v, "goal", "3. Collect S-K-A-T-E");
    const st::Record* score = record_line(v, "goal", "0. High Score - 10,000");
    CHECK(skate != nullptr && near(skate->value, 10033, 50) && score != nullptr && near(score->value, 19033, 50) && record_line(v, "goal", "5. Goal 6") != nullptr);   // play(1) is two ticks
    CHECK(record_line(v, "goal", "7. Goal 8") == nullptr && v.counter("goals") == 3);
    CHECK(near(v.counter("special_ms"), 4000, 34) && st::best_records({v}).count("goal") == 0);
    const auto goals = st::goal_times({v});
    CHECK(goals.size() == 3 && goals[0].number == 0 && goals[1].number == 3 && goals[1].words == "Collect S-K-A-T-E" && near(goals[1].best, 10033, 50));
    // free skate: no goals counted (the word is career's)
    Rig f("goalsfree");
    f.level_start();
    f.s.goals = 1;
    f.play(60 * 6);
    f.to_shell();
    const st::Visit fv = f.read().visits.at(0);
    CHECK(fv.counters.count("goals") == 0 && record_line(fv, "goal") == nullptr);
}

// S13: the time in each ride cell is the same at 30 and 60 polls a second; a bail's spot; a teleport paints no cells on its way; 500 spots at most; the places
// are written at the close and every fifth checkpoint, and an hour on one level stays small
void test_where_you_ride_and_bail() {
    std::map<std::pair<int, int>, std::int64_t> by_rate[2];
    for (int k = 0; k < 2; ++k) {
        Rig r(k == 0 ? "cells30" : "cells60");
        const int rate = k == 0 ? 30 : 60;
        r.level_start();
        r.moving(1164.0, 0.0, 0.0);   // two cells a second along x
        r.play(60 * 3, rate);
        r.moving(0.0, 0.0, -582.0);   // one cell a second towards -z
        r.play(60 * 2, rate);
        r.doing(1, 0, 1);   // a bail
        r.play(60, rate);
        r.doing(0);
        r.moving(0.0, 0.0, 0.0);
        r.play(60 * 2, rate);
        r.to_shell();
        const st::Visit v = r.read().visits.at(0);
        CHECK(v.cell_size == 582 && v.bail_spots.size() == 1 && v.bail_spots[0].doing == 'g');
        for (const st::Cell& c : v.cells) {
            by_rate[k][{c.cx, c.cz}] = c.millis;
        }
        CHECK(near(v.bail_spots[0].x, 3492, 30) && near(v.bail_spots[0].z, -1164, 30));
    }
    CHECK(by_rate[0].size() == by_rate[1].size() && by_rate[0].size() >= 8);
    for (const auto& [cell, ms] : by_rate[0]) {
        CHECK(by_rate[1].count(cell) != 0 && near(by_rate[1][cell], ms, 40));
    }
    // a teleport: the skater is put back to the start: no cell between is painted
    {
        Rig r("teleport");
        r.level_start();
        r.play(60 * 3);
        r.pos[0] = 100000.0;   // 170 cells away in one poll
        r.play(60 * 3);
        r.to_shell();
        const st::Visit v = r.read().visits.at(0);
        CHECK(v.cells.size() == 2 && v.cells[0].millis + v.cells[1].millis >= 5900);
    }
    // 500 bail spots at most
    {
        Rig r("spots");
        r.level_start();
        for (int k = 0; k < 520; ++k) {
            r.doing(1, 0, 1);
            r.play(2);
            r.doing(0);
            r.play(2);
        }
        r.to_shell();
        CHECK(r.read().visits.at(0).bail_spots.size() == sc::kBailSpotsMax);
    }
    // an hour on one level, riding over 900 cells: places at every fifth checkpoint only; the file stays small
    {
        Rig r("hour");
        r.level_start();
        for (int minute = 0; minute < 60; ++minute) {
            r.moving(minute % 2 == 0 ? 1164.0 : -1164.0, 0.0, 0.0);
            for (int part = 0; part < 6; ++part) {
                r.play(60 * 10);
                r.pos[2] += 582.0 * (part % 2 == 0 ? 1 : -1) * 0.2;
            }
            r.pos[2] = 582.0 * (minute % 30);
        }
        r.to_shell();
        std::ifstream in(r.file, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::size_t cells_lines = 0;
        for (std::size_t at = text.find("\ncells\t"); at != std::string::npos; at = text.find("\ncells\t", at + 1)) {
            ++cells_lines;
        }
        const st::Visit v = r.read().visits.at(0);
        CHECK(cells_lines == 13 && v.cells.size() > 500 && text.size() < 400000);   // 12 of the 60 checkpoints and the close
        std::printf("stats collector: an hour over %zu cells: %zu bytes, %zu cells lines\n", v.cells.size(), text.size(), cells_lines);
    }
}

}  // namespace

int main() {
    test_a_plain_visit();
    test_modes_and_levels();
    test_retry_is_two_visits();
    test_retry_in_one_loop();
    test_pause_is_not_time();
    test_end_screens_are_not_time();
    test_counter_reset_in_the_middle();
    test_a_cheat_marks_the_visit();
    test_checkpoints_then_a_close();
    test_a_crash_keeps_the_checkpoint();
    test_shutdown_with_a_visit_open();
    test_what_is_not_a_visit();
    test_a_replay_ends_the_visit();
    test_short_visits();
    test_the_same_play_at_every_rate();
    test_a_step_that_is_a_stall();
    test_a_write_error_logs_once();
    test_a_file_with_a_hand_edit();
    test_motion_parts_of_a_ride();
    test_motion_at_every_rate();
    test_a_gap_between_two_rails();
    test_a_teleport_is_no_distance();
    test_a_spike_is_no_top_speed();
    test_the_highest_air();
    test_the_biggest_drop();
    test_a_drop_bailed_after_landing_does_not_count();
    test_a_bail_is_not_air_and_breaks_the_clean_run();
    test_a_pause_does_not_break_a_grind();
    test_a_checkpoint_has_the_motion_so_far();
    test_a_landed_line_and_a_bailed_one();
    test_a_gap_a_switch_trick_and_case();
    test_a_stack_seen_at_every_second_poll();
    test_a_line_begun_in_the_landing_frame();
    test_names_are_read_once();
    test_landings_and_the_best_combo();
    test_a_retry_keeps_the_best_combo();
    test_the_combo_sink();
    test_career_cash();
    test_bailed_lines();
    test_career_goals_and_the_special_meter();
    test_where_you_ride_and_bail();
    if (g_failures == 0) {
        std::printf("stats collector: all checks passed\n");
    }
    return g_failures == 0 ? 0 : 1;
}
