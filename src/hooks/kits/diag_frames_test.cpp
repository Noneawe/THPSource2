// The diagnostics' rules (diag_frames.hpp) with made-up words and frame times: the scene of each kind of frame, a pause that is not a new scene, the slow-frame
// threshold at 120 fps and in the menus, the recent frames' order, and a scene's percentiles and counts.
#include "hooks/kits/diag_frames.hpp"

#include <cstdio>
#include <string>

namespace dg = opentony::kitdll::diag;

namespace {

int g_failures = 0;
#define CHECK(condition)                                                                       \
    do {                                                                                       \
        if (!(condition)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #condition); \
            ++g_failures;                                                                      \
        }                                                                                      \
    } while (0)

dg::SceneWords level(std::int32_t level, std::uint32_t mode) {
    dg::SceneWords w;
    w.loop_exit = 0;
    w.player = 0x01234560;
    w.level = level;
    w.mode = mode;
    w.players = 1;
    return w;
}

void scenes() {
    dg::SceneWords menu;
    menu.loop_exit = 3;
    menu.player = 0x01234560;   // stale in the shell
    CHECK(dg::scene_of(menu).kind == dg::SceneKind::kMenu && dg::scene_of(menu).label == "menu");
    dg::SceneWords no_player;
    CHECK(dg::scene_of(no_player).label == "menu");
    dg::SceneWords loading = level(1, 3);
    loading.loop_exit = 7;
    CHECK(dg::scene_of(loading).kind == dg::SceneKind::kLoading && dg::scene_of(loading).label == "loading");
    CHECK(dg::scene_of(level(1, 3)).label == "School II single");
    CHECK(dg::scene_of(level(0, 1)).label == "Hangar career");
    CHECK(dg::scene_of(level(3, 2)).label == "New York City free skate");
    CHECK(dg::scene_of(level(13, 2)).label == "Custom park free skate");
    CHECK(dg::scene_of(level(12, 7)).label == "Warehouse mode 7");
    dg::SceneWords demo = level(2, 1);
    demo.demo = 1;
    CHECK(dg::scene_of(demo).label == "Marseille demo");
    dg::SceneWords replay = level(2, 3);
    replay.replay = 2;
    CHECK(dg::scene_of(replay).label == "Marseille replay");
    dg::SceneWords two = level(4, 2);
    two.players = 2;
    CHECK(dg::scene_of(two).label == "Venice Beach free skate (2 players)");
    // a pause is the same scene, not played
    dg::SceneWords paused = level(1, 3);
    paused.paused = 1;
    CHECK(dg::scene_of(paused) == dg::scene_of(level(1, 3)));
    CHECK(!dg::playing(paused) && dg::playing(level(1, 3)));
    dg::SceneWords end_screen = level(1, 3);
    end_screen.status = 4;
    CHECK(!dg::playing(end_screen));
}

void slow_rule() {
    CHECK(dg::slow_threshold(0.0, 0) == dg::kSlowFloorMs);
    CHECK(dg::slow_threshold(30.0, 3) == dg::kSlowFloorMs);   // too few frames known: the floor only
    CHECK(dg::slow_threshold(1000.0 / 120.0, 64) == dg::kSlowFloorMs);   // 2 x 8.33 is the floor
    CHECK(dg::slow_threshold(1000.0 / 30.0, 64) > 66.0 && dg::slow_threshold(1000.0 / 30.0, 64) < 67.0);   // the menus: 67 ms
    CHECK(dg::slow_threshold(4.0, 64) == dg::kSlowFloorMs);
    dg::RecentFrames recent;
    CHECK(recent.median() == 0.0 && recent.last(5).empty());
    for (int k = 1; k <= 5; ++k) {
        recent.add(k);
    }
    CHECK(recent.median() == 3.0);
    CHECK((recent.last(3) == std::vector<double>{3.0, 4.0, 5.0}));
    CHECK((recent.last(10) == std::vector<double>{1.0, 2.0, 3.0, 4.0, 5.0}));
    for (int k = 6; k <= 70; ++k) {   // wraps: 7..70 are kept
        recent.add(k);
    }
    CHECK(recent.size() == dg::RecentFrames::kWindow);
    CHECK((recent.last(3) == std::vector<double>{68.0, 69.0, 70.0}));
    CHECK(recent.last(64).front() == 7.0 && recent.last(64).back() == 70.0);
    CHECK(recent.median() == 39.0);   // 7..70: the upper middle of 64
}

void scene_frames() {
    dg::SceneFrames f;
    CHECK(f.percentile(50.0) == 0.0);
    for (int k = 0; k < 98; ++k) {
        f.add(8.33, true);
    }
    f.add(20.0, true);
    f.add(71.4, true);
    f.add(33.3, false);   // paused: time, not a played frame
    CHECK(f.frames() == 101 && f.played() == 100);
    CHECK(f.percentile(50.0) == 8.33 && f.percentile(99.0) == 20.0 && f.percentile(100.0) == 71.4);
    CHECK(f.over_8() == 2 && f.over_16() == 2 && f.over_33() == 1 && f.longest() == 71.4);
    CHECK(f.paused_seconds() > 0.0332 && f.paused_seconds() < 0.0334);
    const std::string text = dg::frames_text(f);
    CHECK(text.find("frames 101") == 0);
    CHECK(text.find("median 8.33, p95 8.33, p99 20.00, longest 71.40 ms") != std::string::npos);
    CHECK(text.find("over 16.7 ms 2, over 33 ms 1") != std::string::npos);
    // 8.8 ms: a 120 fps frame and its jitter is not over
    dg::SceneFrames jitter;
    jitter.add(8.7, true);
    jitter.add(8.9, true);
    CHECK(jitter.over_8() == 1);
}

}  // namespace

int main() {
    scenes();
    slow_rule();
    scene_frames();
    if (g_failures != 0) {
        std::fprintf(stderr, "%d checks failed\n", g_failures);
        return 1;
    }
    std::printf("diag_frames: all checks passed\n");
    return 0;
}
