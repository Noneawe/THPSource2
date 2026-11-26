// The stats collector (stats_collector.hpp) driven with made-up samples, the file read back through the launcher's reader (src/launcher/stats.hpp): a plain visit,
// a Retry, a pause, a counter reset in the middle, a cheat switched on, a checkpoint then a close, a shutdown with a visit open, the visits that are not visits
// (shell, load, replay, two players, the demo), a short visit, and the same play sampled at 30, 60 and 120 polls a second.
#include "stats_collector.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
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

struct Rig {
    fs::path file;
    std::vector<std::string> logs;
    sc::Collector collector;
    std::uint32_t time = 0;   // the game's clock, 1/60 s ticks
    std::uint32_t acc = 0;
    sc::Sample s;
    std::time_t wall = kStart + 30;

    explicit Rig(const std::string& name)
        : file(fs::temp_directory_path() / ("ot_stats_collector_" + name + ".tsv")),
          collector((fs::remove(file), file), [this](const std::string& line) { logs.push_back(line); }, kStart) {
        s.players = 1;
        s.mode = 2;
        s.level = 0;
        s.skater = 1;
        s.have_player = true;
        s.player = 0x054c9530;
    }
    ~Rig() { fs::remove(file); }

    void poll() { collector.poll(s, wall); }
    // `ticks` of game time at `rate` polls a second, in play (the clock runs, the status is 0)
    // (the clock is whole ticks: at 120 polls a second it steps 0, 1, 0, 1 ...)
    void play(std::uint32_t ticks, int rate = 30) {
        const std::uint32_t target = time + ticks;
        while (time < target) {
            acc += 60;
            time += acc / static_cast<std::uint32_t>(rate);
            acc %= static_cast<std::uint32_t>(rate);
            s.game_time = time;
            poll();
        }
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
};

void test_a_plain_visit() {
    Rig r("plain");
    r.level_start();
    r.play(60 * 20);
    r.s.landed = 3;
    r.play(60 * 10);
    r.s.bailed = 2;
    r.play(30);
    r.to_shell();
    const st::File f = r.read();
    CHECK(f.visits.size() == 1);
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
    if (g_failures == 0) {
        std::printf("stats collector: all checks passed\n");
    }
    return g_failures == 0 ? 0 : 1;
}
