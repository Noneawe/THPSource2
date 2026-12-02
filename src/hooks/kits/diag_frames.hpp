// The diagnostics' rules (OT_DIAG, set by the launcher's Debug mode through opentony.exe; docs/LAUNCHER.md, "Diagnostics"): what scene a frame belongs to, when a
// frame is slow, and what a scene's summary says. Portable, no game memory and no Windows calls: standalone_diag.cpp reads the game's words (through the standalone
// DLL's ot_standalone_scene) and the frame's times into these, opentony_diag_frames_test drives them with made-up values.
//
// A scene is what the frame rate is judged against: the front end's menus (30 fps by design: their two-tick limiters), a level load, a level being played (its name,
// the mode), the demo, a replay. Pausing does not change the scene (a pause would cut a level's summary in two); a paused frame is counted apart instead, since the
// pause menu runs at the menus' 30 fps.
#pragma once

#include "../../launcher/scores.hpp"   // level_name

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace opentony::kitdll::diag {

// The game's words for one frame (the same addresses as the stats collector's: standalone_stats.cpp, stats_collector.hpp's Standing facts)
struct SceneWords {
    std::uint32_t loop_exit = 0;   // 0x0056a8d0: 0 while a level loop runs, 7 while a level loads
    std::uint32_t player = 0;      // 0x0056a858: stale in the shell and during a load
    std::int32_t level = 0;        // 0x0056a898, or 13 in the custom park
    std::uint32_t mode = 0;        // 0x00533f38: 1 career, 2 free skate, 3 single session
    std::uint32_t players = 0;     // 0x00533f3c
    std::uint32_t demo = 0;        // 0x00561990 (byte)
    std::uint32_t replay = 0;      // 0x0056e5d8: 2 while a replay plays
    std::uint32_t status = 0;      // 0x00561bfc
    std::uint32_t paused = 0;      // 0x00561c04
    std::uint32_t pause2 = 0;      // 0x0056a8e0
};

enum class SceneKind { kNone, kMenu, kLoading, kLevel };

struct Scene {
    SceneKind kind = SceneKind::kNone;
    std::string label;   // "menu", "loading", "School II single", "Hangar career (2 players)", "Warehouse demo", "Marseille replay"
    bool operator==(const Scene& other) const { return kind == other.kind && label == other.label; }
    bool operator!=(const Scene& other) const { return !(*this == other); }
};

inline const char* mode_text(std::uint32_t mode) { return mode == 1 ? "career" : mode == 2 ? "free skate" : mode == 3 ? "single" : nullptr; }

inline Scene scene_of(const SceneWords& w) {
    Scene s;
    if (w.loop_exit == 7) {
        s.kind = SceneKind::kLoading;
        s.label = "loading";
        return s;
    }
    if (w.loop_exit != 0 || w.player == 0) {
        s.kind = SceneKind::kMenu;
        s.label = "menu";
        return s;
    }
    s.kind = SceneKind::kLevel;
    s.label = opentony::scores::level_name(w.level);
    if (w.demo != 0) {
        s.label += " demo";
    } else if (w.replay == 2) {
        s.label += " replay";
    } else if (const char* mode = mode_text(w.mode)) {
        s.label += std::string(" ") + mode;
    } else {
        s.label += " mode " + std::to_string(w.mode);
    }
    if (w.players > 1) {
        s.label += " (" + std::to_string(w.players) + " players)";
    }
    return s;
}

// a frame of a level counts as played when nothing holds the game: not the pause menu, not an end screen (stats_collector.hpp is_skating)
inline bool playing(const SceneWords& w) { return w.status == 0 && w.paused == 0 && w.pause2 == 0; }

// The median of the last kWindow frames: what "normal" is now (8.3 ms at 120 fps in a level, 33 ms in the menus)
class RecentFrames {
public:
    static constexpr std::size_t kWindow = 64;
    void add(double ms) {
        if (ring_.size() < kWindow) {
            ring_.push_back(ms);
        } else {
            ring_[next_] = ms;
        }
        next_ = (next_ + 1) % kWindow;
    }
    double median() const {
        if (ring_.empty()) {
            return 0.0;
        }
        std::vector<double> sorted = ring_;
        std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2), sorted.end());
        return sorted[sorted.size() / 2];
    }
    std::size_t size() const { return ring_.size(); }
    // the last `count` frames, oldest first
    std::vector<double> last(std::size_t count) const {
        std::vector<double> out;
        const std::size_t have = ring_.size();
        count = (std::min)(count, have);
        for (std::size_t k = 0; k < count; ++k) {
            out.push_back(ring_[(next_ + have - count + k) % have]);   // not full yet: next_ is `have`; full: the oldest is at next_
        }
        return out;
    }
    void clear() {
        ring_.clear();
        next_ = 0;
    }

private:
    std::vector<double> ring_;
    std::size_t next_ = 0;
};

// A frame is slow when it took at least twice the recent median and at least 16.7 ms (a 60 Hz display's frame): at 120 fps that is 16.7 ms, in the menus 67 ms.
// Until 8 frames are known the median says nothing, and only the 16.7 ms floor counts.
constexpr double kSlowFloorMs = 1000.0 / 60.0;
inline double slow_threshold(double median, std::size_t known) { return known < 8 ? kSlowFloorMs : (std::max)(kSlowFloorMs, 2.0 * median); }

// The frames of one scene: their times (played frames apart from paused ones), for the percentiles of the summary
class SceneFrames {
public:
    static constexpr std::size_t kKeep = 1u << 20;   // about 2.4 hours at 120 fps; later frames still count, they are not sorted
    void add(double ms, bool played) {
        ++frames_;
        seconds_ += ms / 1000.0;
        if (!played) {
            paused_seconds_ += ms / 1000.0;
            return;
        }
        ++played_;
        if (times_.size() < kKeep) {
            times_.push_back(ms);
        }
        over_8_ += ms > 1000.0 / 120.0 + 0.5 ? 1 : 0;   // a 120 fps frame and a little: the limiter's own jitter is not a miss
        over_16_ += ms > kSlowFloorMs ? 1 : 0;
        over_33_ += ms > 1000.0 / 30.0 ? 1 : 0;
        longest_ = (std::max)(longest_, ms);
    }
    // the p-th percentile (0..100) of the played frames, nearest rank
    double percentile(double p) const {
        if (times_.empty()) {
            return 0.0;
        }
        std::vector<double> sorted = times_;
        std::sort(sorted.begin(), sorted.end());
        const auto rank = static_cast<std::size_t>(p / 100.0 * static_cast<double>(sorted.size()) + 0.999999);
        return sorted[(std::min)(rank == 0 ? 0 : rank - 1, sorted.size() - 1)];
    }
    std::uint64_t frames() const { return frames_; }
    std::uint64_t played() const { return played_; }
    double seconds() const { return seconds_; }
    double paused_seconds() const { return paused_seconds_; }
    std::uint64_t over_8() const { return over_8_; }
    std::uint64_t over_16() const { return over_16_; }
    std::uint64_t over_33() const { return over_33_; }
    double longest() const { return longest_; }

private:
    std::vector<double> times_;
    std::uint64_t frames_ = 0, played_ = 0, over_8_ = 0, over_16_ = 0, over_33_ = 0;
    double seconds_ = 0.0, paused_seconds_ = 0.0, longest_ = 0.0;
};

// "frames 3120 in 26.4 s (played 24.1 s, paused 2.3 s) | played frames: median 8.33, p95 8.61, p99 9.40, longest 71.40 ms; over 8.8 ms 12, over 16.7 ms 2, over 33 ms 1"
inline std::string frames_text(const SceneFrames& f) {
    char text[384];
    std::snprintf(text, sizeof text, "frames %llu in %.1f s (played %.1f s, paused %.1f s) | played frames: median %.2f, p95 %.2f, p99 %.2f, longest %.2f ms; over 8.8 ms %llu, over 16.7 ms %llu, over 33 ms %llu",
                  static_cast<unsigned long long>(f.frames()), f.seconds(), f.seconds() - f.paused_seconds(), f.paused_seconds(), f.percentile(50.0), f.percentile(95.0),
                  f.percentile(99.0), f.longest(), static_cast<unsigned long long>(f.over_8()), static_cast<unsigned long long>(f.over_16()),
                  static_cast<unsigned long long>(f.over_33()));
    return text;
}

}  // namespace opentony::kitdll::diag
