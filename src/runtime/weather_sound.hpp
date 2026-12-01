// The weather's sound (docs/plans weather.md, W7): rain, rain on a roof, wind and a night's crickets, made by the program (no sound files are shipped). Host-side and
// read-only like the rest of the atmosphere: the loops are synthesized once from a fixed seed (no random numbers of the game's), and the mix is a pure function of the
// atmosphere's state, the level and how much open sky is around the camera (the W5 cover map). The program plays the loops on the HAL (standalone_ambience.cpp) under the
// game's own effects level; with the option off nothing here runs.
#pragma once

#include "atmosphere.hpp"

#include <cstdint>
#include <vector>

namespace opentony::runtime::weather_sound {

// The loops. Each is interleaved stereo 16-bit PCM at kSampleRate that joins its own start exactly (made over a circle: the filters run round it twice and the drops wrap),
// so a looping voice has no seam. They are of different lengths, so the layers playing together repeat only after minutes.
enum Loop : int {
    kRainHiss = 0,   // the steady hiss of rain in the open
    kRainPatter,     // the drops landing near you
    kRainRoof,       // under a roof: a dull rumble, thumps on the roof above and a drip now and then
    kWind,           // band-passed noise whose pitch and strength move slowly (gusts)
    kCrickets,       // a couple of crickets, sparse, with rests
    kLoopCount
};
constexpr std::uint32_t kSampleRate = 32000;   // enough for the hiss's top (8.5 kHz); the five loops are 8.5 MB

[[nodiscard]] const char* loop_name(int loop);
[[nodiscard]] float loop_seconds(int loop);
// The loop's samples (interleaved left, right), at a fixed level: its loudness is the mix's business
[[nodiscard]] std::vector<std::int16_t> make_loop(int loop);

// What to play, worked out once a scene. Gains are linear amplitudes 0..1 for each loop at full effects level; the program applies the game's effects level (`effects`).
struct Mix {
    float gain[kLoopCount] = {};
    float rate[kLoopCount] = {1, 1, 1, 1, 1};   // playback rate over the loop's own (snow plays the wind slower: lower, the high end muted)
    float effects = 1.0f;                       // the game's effects level 0..1 (Options > Sound): 0 is silence
    bool in_level = false;                      // false: the menus, the loading screen: everything fades out
    bool paused = false;                        // the pause menu: every voice holds where it is
    bool audible = false;                       // the state can make a sound somewhere (a weather, or a night's crickets): the program may make its loops ahead
};

[[nodiscard]] bool audible(const atmosphere::State& state);

// `open` is how much of the sky around the camera is open (1 in the open, 0 under a roof or a bridge); `effects_level` the game's word 0..12. An indoor level hears its rain
// on the roof only; Skatepark Heaven (space) hears nothing.
[[nodiscard]] Mix mix(const atmosphere::State& state, int level, float open, int effects_level);

}  // namespace opentony::runtime::weather_sound
