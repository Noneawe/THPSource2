// The atmosphere: a time of day (and, from W5, a weather) drawn over the level, host-side (docs/plans weather.md, W2). The game's memory is read, never written: the world's
// vertex colours reach the video as the light (before the fog), and the video grades them per pixel with the look this file works out from the clock. The default is off:
// every draw is retail's.
#pragma once

#include "../hal/video.h"

#include <cstdint>

namespace opentony::runtime::atmosphere {

enum Weather : int { kClear = 0, kOvercast, kMist, kRain, kStorm, kSnow, kWeatherCount };

// The state every milestone shares (the mod menu will drive it): one struct, changeable any frame. Nothing derived is cached across a change.
struct State {
    bool on = false;          // OT_ATMOSPHERE was given: the draws of a level carry the atmosphere's class and light
    float hour = -1.0f;       // 0..24; negative: the level's own hour (the picture as the art shows it, graded by nothing)
    int weather = kClear;     // W5 on; only clear changes the picture today
    float intensity = 0.6f;   // 0..1: how hard it rains or snows, how thick the mist is (W5)
    float wind = 0.0f;        // (W5)
    std::uint32_t revision = 0;   // incremented by every change: a look is worked out again when it differs
};

[[nodiscard]] State& state();

// OT_ATMOSPHERE=hour=19.5,weather=rain,intensity=0.6,wind=0.2 (hour=own: the level's own). False when the text names nothing it understands; the state is then left off.
bool parse(const char* text, State& out);

// The setters the live keys and the mod menu call. They clamp, and bump the revision.
void set_hour(float hour);          // wraps into 0..24; a negative value is "the level's own"
void step_hour(float delta);        // from the level's own hour, steps from the clock's noon
void set_weather(int weather);
void cycle_weather();

[[nodiscard]] const char* weather_name(int weather);

// What the level itself is, as far as the grade needs (W1's table of the thirteen levels)
struct LevelInfo {
    float own_hour;        // the hour the art shows
    bool indoor;           // a covered or enclosed level: a weaker curve, no sky or fog replacement, no haze
    float sky_replace;     // 0..1: how far a clock far from the level's own hour may replace the level's sky and fog colours with the clock's
};
[[nodiscard]] LevelInfo level_info(int level);

// The grade for a scene: `look` for the video, the clear colour (0x00RRGGBB, the level's sky word graded) and the fog colour (graded, in `look.fog`). The colours go in as
// the game has them after its colour levels. `level` is the game's number (0 Hangar .. 12 Warehouse); the state's hour negative gives the identity. `fog_scale` is the video's
// `distance` (the fog's own scale). A fog colour of 0x80000000 is the game's "fog off": it gets no haze.
struct Scene {
    OtHalAtmosphere look;
    std::uint32_t clear;
};
[[nodiscard]] Scene evaluate(const State& state, int level, std::uint32_t clear_colour, std::uint32_t fog_colour, float fog_scale);

}  // namespace opentony::runtime::atmosphere
