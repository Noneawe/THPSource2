// The atmosphere: a time of day (and, from W5, a weather) drawn over the level, host-side (docs/plans weather.md, W2). The game's memory is read, never written: the world's
// vertex colours reach the video as the light (before the fog), and the video grades them per pixel with the look this file works out from the clock. The default is off:
// every draw is retail's.
#pragma once

#include "../hal/video.h"

#include <cstdint>
#include <vector>

namespace opentony::runtime::atmosphere {

// The five the launcher offers; none of them contradicts the hour: overcast, rain and snow only grey and darken the clock's light, and Sunny's warmer, deeper light goes
// with the daylight (full by day, fading through the sunset, none at night: a sunny night is a clear one)
enum Weather : int { kClear = 0, kOvercast, kRain, kSnow, kSunny, kWeatherCount };

// The state every milestone shares (the mod menu will drive it): one struct, changeable any frame. Nothing derived is cached across a change.
struct State {
    bool on = false;          // OT_ATMOSPHERE was given: the draws of a level carry the atmosphere's class and light
    float hour = -1.0f;       // 0..24; negative: the level's own hour (the picture as the art shows it, graded by nothing)
    int weather = kClear;     // W5: overcast changes the light, rain and snow do too and fall
    float intensity = 0.5f;   // 0..1: how hard it rains or snows (W5)
    float wind = 0.0f;        // (W5)
    float wet_ground = 1.0f;  // W6: how strongly rain wets the open ground, 0..1 (0: W5's picture)
    float snow_cover = 1.0f;  // W6: how strongly snow settles on the open ground, 0..1 (0: W5's picture)
    bool moon_full = false;   // W3: the moon is always full; otherwise it has the real date's phase (OT_ATMOSPHERE moon=full|real)
    bool rare = true;         // W3: a shooting star at night (OT_ATMOSPHERE rare=off is the plain sky)
    float sound = 1.0f;       // W7: the weather's sound, 0..1 under the game's effects level (OT_ATMOSPHERE sound=; 0: none)
    bool crickets = true;     // W7: crickets on a clear night in an open level (OT_ATMOSPHERE crickets=off)
    bool passing = false;     // Day to Night: the hour passes from morning to night over the run (OT_ATMOSPHERE pass=day; day_progress, pass_hour)
    float day_seconds = 600.0f;   // its morning to night where the run has no clock that counts down (free skate, a speed run): OT_ATMOSPHERE day=<seconds>
    float hour_offset = 0.0f; // the hour keys' nudge while it passes (step_hour), kept over the run's own hour
    std::uint32_t revision = 0;   // incremented by every change: a look is worked out again when it differs
};

[[nodiscard]] State& state();

// OT_ATMOSPHERE=hour=19.5,weather=rain,intensity=0.6,wind=0.2,wet=1.0,cover=1.0,sound=0.8,crickets=off (hour=own: the level's own). False when the text names nothing it understands; the state is then left off.
bool parse(const char* text, State& out);

// The setters the live hour keys and the mod menu call. They clamp, and bump the revision.
void set_hour(float hour);          // wraps into 0..24; a negative value is "the level's own"
void step_hour(float delta);        // from the level's own hour, steps from the clock's noon
void set_weather(int weather);

// ---- Day to Night: the hour that passes ------------------------------------------------------------------------------------------------------------------------------
// A run that counts down (a single session's two minutes, the competition's heats) goes from the morning stop to the night stop over its clock; a run without one (free
// skate, a speed run's clock that counts up) takes `day_seconds` of the game's time (a pause holds it) and goes on round through the small hours to the morning at that pace.
constexpr float kDayStart = 7.0f;    // Morning (the launcher's stop)
constexpr float kDayEnd = 23.5f;     // Night
struct DayRun {
    bool counts_down = false;   // the run has a time limit the HUD counts down
    std::int32_t remaining = 0; // its time left, 60 a second (the skater's +0x2cc8 less the animation clock)
    int heat = 0;               // the competition: which heat of `heats` (one run elsewhere)
    int heats = 1;
};
struct DayClock {
    double seconds = 0.0;       // the game's time since the run began (a run without a time limit)
    std::int32_t span = 0;      // the most time left seen in this heat: its length
    int heat = -1;
};
// 0 at the morning, 1 at night (a timed run stops there; past it the hour goes round). `step` is the game's seconds since the last scene, `fresh` a new run or level.
[[nodiscard]] float day_progress(const DayRun& run, DayClock& clock, float step, bool fresh, float day_seconds);
[[nodiscard]] float passing_hour(float progress);   // 0..24
// The scene's hour from a progress, with the hour keys' nudge; the revision moves only when the hour does. Nothing when the state is not passing.
void pass_hour(float progress);

[[nodiscard]] const char* weather_name(int weather);

// What the level itself is, as far as the grade needs (W1's table of the thirteen levels)
struct LevelInfo {
    float own_hour;        // the hour the art shows
    bool indoor;           // a covered or enclosed level: a weaker curve, no sky or fog replacement, no haze
    float sky_replace;     // 0..1: how far a chosen hour replaces the level's sky and fog colours with the clock's (W10: whatever the level's own hour)
    bool sky_band;         // its no-fog draws are only its sky models (no distant scenery, W1): at a chosen hour they are left out and the program's sky drawn instead (W10)
    float paint[3];        // W10: the gain that brings the level's textures to the levels' mean at a chosen hour (measured: weather.md, W10), so an hour looks alike everywhere
};
[[nodiscard]] LevelInfo level_info(int level);

// The grade for a scene: `look` for the video, the clear colour (0x00RRGGBB, the level's sky word graded) and the fog colour (graded, in `look.fog`). The colours go in as
// the game has them after its colour levels. `level` is the game's number (0 Hangar .. 12 Warehouse); the state's hour negative gives the identity. `fog_scale` is the video's
// `distance` (the fog's own scale). A fog colour of 0x80000000 is the game's "fog off": it gets no haze.
// W10: the program's clouds, drawn over the program's sky where a level's own sky models are left out: `cover` 0..1 of the sky, `lit` the colour where the light falls on them,
// `shade` their undersides, `glow` how much brighter they are toward the sun (0 at night)
struct Clouds {
    float cover = 0.0f;
    float lit[3] = {0.0f, 0.0f, 0.0f};
    float shade[3] = {0.0f, 0.0f, 0.0f};
    float glow = 0.0f;
    float sun[3] = {0.0f, -1.0f, 0.0f};   // the sun's direction (world axes, up is -Y)
};
struct Scene {
    OtHalAtmosphere look;
    std::uint32_t clear;
    bool own_sky_hidden = false;   // W10: the level's sky models are not drawn (a chosen hour on a level whose sky class is only them): the program's sky and clouds stand in
    Clouds clouds;
};
[[nodiscard]] Scene evaluate(const State& state, int level, std::uint32_t clear_colour, std::uint32_t fog_colour, float fog_scale);

// ---- W5: the weather's light ------------------------------------------------------------------------------------------------------------------------------------------
// What the weather does to the picture, from the state alone: how much of the sky the clouds hide (0..1: the sun, moon and stars fade with it), how much darker and greyer the
// light is, how much nearer and paler the fog, and what falls (0 nothing, 1 rain, 2 snow). `evaluate` applies it over the clock's picture (the level's own picture too); indoor
// levels take none of it.
struct WeatherLook {
    float cloud = 0.0f;
    float darken = 0.0f;
    float desat = 0.0f;
    float haze = 0.0f;
    float lighten = 0.0f;
    float sun = 0.0f;      // 0..1: Sunny's warm, saturated, clearer day (evaluate scales it by the level's daylight at the hour)
    float nearer = 1.0f;   // how many times nearer than the far plane the haze is at full strength
    int precipitation = 0;
};
[[nodiscard]] WeatherLook weather_look(const State& state);
// How bright the day is in a level at the state's hour (the level's own when none), 0..1: the colour of the drops follows it
[[nodiscard]] float daylight(const State& state, int level);

// ---- W6: wet ground and settled snow ---------------------------------------------------------------------------------------------------------------------------------
// How wet the open ground is and how much snow lies on it, 0..1 each, stepped once a scene on the game's own time. Rain wets the ground within half a minute and it drains over
// a minute after; snow builds from patches toward a blanket over two minutes and melts over two after. A level is entered already wet (it has been raining) and with patches of
// snow (`fresh`). The targets follow the intensity and the player's strengths; an indoor level has none.
struct Surface {
    float wet = 0.0f;
    float snow = 0.0f;
};
[[nodiscard]] Surface surface_target(const State& state, int level);
[[nodiscard]] Surface surface_step(const State& state, int level, Surface now, float seconds, bool fresh);

// ---- W4: night lights ------------------------------------------------------------------------------------------------------------------------------------------------
// How far the lights of a place are on at an hour, 0..1: off by day, coming on from 17.5 h to 20.5 h, off again from 5 h to 7 h
[[nodiscard]] float lights_on(float hour);
// The camera of a scene as the video needs it to give a pixel its place in the world: the position (world units), the view matrix (nine numbers, row major, the shorts at view
// +0x74 over 4096) and the projection (focal, cx, cy). Fills look.view_pos / view_inv (the matrix's inverse) / projection. False when the matrix cannot be inverted.
bool fill_view(OtHalAtmosphere& look, const float position[3], const float rot[9], float focal, float cx, float cy);

// ---- W3 follow-up: the sky behind the sky models --------------------------------------------------------------------------------------------------------------------
// The colour of the sky at an elevation (radians, up positive): look.sky_horizon at the horizon and below, look.sky_zenith overhead, smoothstep over 0..40 degrees. The video's
// program computes the same per pixel (sdl_video_gl.cpp), so the band's edges fade into exactly what is drawn behind them.
void backdrop_colour(const OtHalAtmosphere& look, float elevation, float out[3]);
// The gradient drawn after the clear: a grid of opaque triangles over the picture, each corner's colour that of its view ray (look.view_inv, look.projection). Empty when the look
// has no view (the level's own hour, an indoor level). Appends to `out`.
void build_backdrop(const OtHalAtmosphere& look, float width, float height, std::vector<OtHalVertex>& out);

// ---- W3: the sky (sun, moon, stars, the glow of the horizon) --------------------------------------------------------------------------------------------------------
// The directions are in the game's world axes (up is -Y). The sky is placed with the camera's rotation only: a direction goes to the screen through the view matrix and the
// projection words, so everything in it stays put as the camera turns and moves.
struct SkyView {
    float rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};   // the view matrix (nine shorts at view +0x74) over 4096, row major: view = rot x world
    float focal = 384.0f;                          // the projection: x = cx + focal X / Z, y = cy + focal Y / Z
    float cx = 320.0f;
    float cy = 240.0f;
    float width = 640.0f;                          // the picture, in the game's pixels: what is wholly outside it is not built
    float height = 480.0f;
};

struct SkyBodies {
    float sun[3];             // unit direction of the sun
    float moon[3];            // unit direction of the moon
    float sun_elevation;      // degrees, negative below the horizon
    float moon_elevation;
    float night;              // 0..1: how dark the sky is (stars, moon)
};
// Where the sun and the moon are at an hour in a level (the sun rises, crosses and sets in 14 hours, and sets on the side the level's own light comes from)
[[nodiscard]] SkyBodies sky_bodies(float hour, int level);
// The moon's phase in 0..1 (0 new, 0.5 full) at a Unix time
[[nodiscard]] float moon_phase(double unix_seconds);
// How strong the skater's shadow is, 0..1: 1 at noon and anywhere the clock is off, gone at night (an indoor level keeps it)
[[nodiscard]] float shadow_strength(const State& state, int level);
// The sky's draw: one additive triangle list (the vertices' colours are the light to add, alpha 255), empty when there is no sky to show (the level's own hour, an indoor level).
// `seconds` is the game's own time with a pause held (a shooting star runs on it); `now` the real date for the moon's phase. Appends to `out`.
void build_sky(const State& state, int level, const SkyView& view, double seconds, double now, std::vector<OtHalVertex>& out);
// W10: the clouds, one alpha-blended triangle list over the picture (a grid of the camera's view rays, each corner's cloud from a noise on a plane high above, drifting on the
// game's own time), drawn after the sky's list so they hide the sun, the moon and the stars. Empty with no cover or no view. Appends to `out`.
void build_clouds(const Clouds& clouds, const SkyView& view, double seconds, float wind, std::vector<OtHalVertex>& out);

}  // namespace opentony::runtime::atmosphere
