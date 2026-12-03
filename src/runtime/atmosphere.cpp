#include "atmosphere.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>

namespace opentony::runtime::atmosphere {
namespace {

// One stop of the clock. `world` and `sky` are what the vertex light of a level whose art shows this hour is multiplied by (gain), raised to (gamma) and turned toward grey by
// (saturation); `sky_colour` and `fog_colour` are the clear and fog colours the hour has in the open; `haze` is how much nearer than the level's own the fog comes.
// The values are the light of the hour for a level of mid-grey paint (the painted vertex colours of every level are: mean 111..171 of 255, W1), used as they are for the
// world; "the level's own" (no hour) is exactly retail's picture, and noon is the identity. Hand-tuned on Venice (sunny), Philadelphia (grey) and the Warehouse (indoors).
struct Key {
    float hour;
    float world[3];
    float gamma;
    float saturation;
    float sky[3];
    float sky_gamma;
    float sky_saturation;
    float sky_colour[3];
    float fog_colour[3];
    float haze;
    float zenith[3];      // the open sky's colour overhead (sky_colour is the horizon's)
    float sky_desat;      // how far the sky models' texels are turned grey before the hour's tint (a blue cloud texture takes a sunset's colour)
    float cloud[3];       // W10: the colour of the program's clouds where the light falls on them (their undersides are darker)
};

constexpr Key kKeys[] = {
    //  hour   world gain              gam  sat   sky gain               gam  sat   sky colour              fog colour               haze   zenith                  desat  cloud
    {5.5f,  {0.80f, 0.76f, 0.88f}, 1.15f, 0.90f, {0.80f, 0.68f, 0.78f}, 1.10f, 0.90f, {0.74f, 0.52f, 0.55f}, {0.72f, 0.56f, 0.60f}, 0.35f, {0.42f, 0.44f, 0.62f}, 0.50f, {0.95f, 0.72f, 0.70f}},   // dawn
    {8.5f,  {1.03f, 1.00f, 0.94f}, 1.00f, 1.00f, {1.00f, 1.00f, 1.00f}, 1.00f, 1.00f, {0.58f, 0.74f, 0.92f}, {0.70f, 0.80f, 0.88f}, 0.15f, {0.34f, 0.52f, 0.86f}, 0.00f, {0.96f, 0.95f, 0.93f}},   // morning
    {12.5f, {1.00f, 1.00f, 1.00f}, 1.00f, 1.00f, {1.00f, 1.00f, 1.00f}, 1.00f, 1.00f, {0.52f, 0.72f, 0.96f}, {0.76f, 0.85f, 0.92f}, 0.00f, {0.30f, 0.50f, 0.90f}, 0.00f, {1.00f, 1.00f, 1.00f}},   // noon
    {17.5f, {1.10f, 0.97f, 0.80f}, 1.00f, 1.10f, {0.86f, 0.74f, 0.60f}, 1.00f, 1.05f, {0.84f, 0.72f, 0.56f}, {0.88f, 0.76f, 0.60f}, 0.20f, {0.50f, 0.56f, 0.74f}, 0.70f, {1.00f, 0.88f, 0.72f}},   // golden hour
    {19.5f, {1.06f, 0.82f, 0.68f}, 1.08f, 1.05f, {0.68f, 0.47f, 0.37f}, 1.10f, 1.10f, {0.78f, 0.40f, 0.26f}, {0.74f, 0.42f, 0.32f}, 0.30f, {0.36f, 0.24f, 0.40f}, 0.90f, {0.96f, 0.60f, 0.44f}},   // sunset
    {20.7f, {0.64f, 0.56f, 0.78f}, 1.30f, 0.90f, {0.36f, 0.32f, 0.50f}, 1.25f, 0.90f, {0.20f, 0.18f, 0.36f}, {0.24f, 0.21f, 0.35f}, 0.40f, {0.09f, 0.08f, 0.22f}, 0.80f, {0.30f, 0.25f, 0.36f}},   // dusk
    {23.5f, {0.36f, 0.42f, 0.66f}, 1.50f, 0.70f, {0.14f, 0.18f, 0.34f}, 1.40f, 0.70f, {0.02f, 0.03f, 0.09f}, {0.03f, 0.04f, 0.10f}, 0.50f, {0.010f, 0.015f, 0.050f}, 0.60f, {0.060f, 0.070f, 0.110f}},   // night
    {26.0f, {0.36f, 0.42f, 0.66f}, 1.50f, 0.70f, {0.14f, 0.18f, 0.34f}, 1.40f, 0.70f, {0.02f, 0.03f, 0.09f}, {0.03f, 0.04f, 0.10f}, 0.50f, {0.010f, 0.015f, 0.050f}, 0.60f, {0.060f, 0.070f, 0.110f}},   // the small hours (2.0)
};
constexpr int kKeyCount = static_cast<int>(sizeof(kKeys) / sizeof(kKeys[0]));

float lerp(float a, float b, float t) { return a + (b - a) * t; }
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float smooth(float t) { t = clampf(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }

// The keys' values at an hour, linear between stops, the day wrapping (the last stop is 2.0 of the next day, the first 5.5)
Key at_hour(float hour) {
    hour = std::fmod(hour, 24.0f);
    if (hour < 0.0f) {
        hour += 24.0f;
    }
    if (hour < kKeys[0].hour) {
        hour += 24.0f;
    }
    // hour is now in [5.5, 29.5): after the last stop (26.0) it runs back to the first stop of the next day (5.5 + 24)
    for (int k = 0; k < kKeyCount; ++k) {
        const Key& a = kKeys[k];
        const bool last = k + 1 == kKeyCount;
        Key wrapped = kKeys[0];
        wrapped.hour += 24.0f;
        const Key& b = last ? wrapped : kKeys[k + 1];
        if (hour >= a.hour && hour <= b.hour) {
            const float t = b.hour > a.hour ? (hour - a.hour) / (b.hour - a.hour) : 0.0f;
            Key out = a;
            out.hour = hour;
            for (int c = 0; c < 3; ++c) {
                out.world[c] = lerp(a.world[c], b.world[c], t);
                out.sky[c] = lerp(a.sky[c], b.sky[c], t);
                out.sky_colour[c] = lerp(a.sky_colour[c], b.sky_colour[c], t);
                out.fog_colour[c] = lerp(a.fog_colour[c], b.fog_colour[c], t);
                out.zenith[c] = lerp(a.zenith[c], b.zenith[c], t);
                out.cloud[c] = lerp(a.cloud[c], b.cloud[c], t);
            }
            out.sky_desat = lerp(a.sky_desat, b.sky_desat, t);
            out.gamma = lerp(a.gamma, b.gamma, t);
            out.saturation = lerp(a.saturation, b.saturation, t);
            out.sky_gamma = lerp(a.sky_gamma, b.sky_gamma, t);
            out.sky_saturation = lerp(a.sky_saturation, b.sky_saturation, t);
            out.haze = lerp(a.haze, b.haze, t);
            return out;
        }
    }
    return kKeys[0];
}

void unpack(std::uint32_t colour, float out[3]) {
    out[0] = static_cast<float>((colour >> 16) & 0xff) / 255.0f;
    out[1] = static_cast<float>((colour >> 8) & 0xff) / 255.0f;
    out[2] = static_cast<float>(colour & 0xff) / 255.0f;
}

std::uint32_t pack(const float c[3]) {
    const auto byte = [](float v) { return static_cast<std::uint32_t>(clampf(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return (byte(c[0]) << 16) | (byte(c[1]) << 8) | byte(c[2]);
}

// A grade's identity
void identity(float grade[4], float tone[4]) {
    grade[0] = grade[1] = grade[2] = grade[3] = 1.0f;
    tone[0] = 1.0f;
    tone[1] = tone[2] = tone[3] = 0.0f;
}

}  // namespace

State& state() {
    static State s;
    return s;
}

const char* weather_name(int weather) {
    static const char* const names[kWeatherCount] = {"clear", "overcast", "rain", "snow", "sunny"};
    return weather >= 0 && weather < kWeatherCount ? names[weather] : "clear";
}

bool parse(const char* text, State& out) {
    if (text == nullptr || *text == '\0') {
        return false;
    }
    State s;
    bool any = false;
    std::string list = text;
    std::size_t at = 0;
    while (at <= list.size()) {
        std::size_t end = list.find(',', at);
        if (end == std::string::npos) {
            end = list.size();
        }
        const std::string item = list.substr(at, end - at);
        at = end + 1;
        const std::size_t equals = item.find('=');
        if (equals == std::string::npos) {
            continue;
        }
        const std::string key = item.substr(0, equals);
        const std::string value = item.substr(equals + 1);
        if (key == "hour") {
            if (value == "own") {
                s.hour = -1.0f;
                any = true;
            } else {
                char* stop = nullptr;
                const float hour = std::strtof(value.c_str(), &stop);
                if (stop != value.c_str() && hour == hour) {
                    s.hour = hour < 0.0f ? -1.0f : std::fmod(hour, 24.0f);
                    any = true;
                }
            }
        } else if (key == "weather") {
            for (int w = 0; w < kWeatherCount; ++w) {
                if (value == weather_name(w)) {
                    s.weather = w;
                    any = true;
                }
            }
        } else if (key == "pass") {
            if (value == "day" || value == "off") {
                s.passing = value == "day";
                any = true;
            }
        } else if (key == "day") {
            char* stop = nullptr;
            const float seconds = std::strtof(value.c_str(), &stop);
            if (stop != value.c_str() && seconds == seconds) {
                s.day_seconds = clampf(seconds, 30.0f, 7200.0f);
                any = true;
            }
        } else if (key == "moon") {
            if (value == "full" || value == "real") {
                s.moon_full = value == "full";
                any = true;
            }
        } else if (key == "rare" || key == "crickets") {
            if (value == "off" || value == "on") {
                (key == "rare" ? s.rare : s.crickets) = value == "on";
                any = true;
            }
        } else if (key == "intensity" || key == "wind" || key == "wet" || key == "cover" || key == "sound") {
            char* stop = nullptr;
            const float number = std::strtof(value.c_str(), &stop);
            if (stop != value.c_str() && number == number) {
                float& target = key == "intensity" ? s.intensity
                                : key == "wind"    ? s.wind
                                : key == "wet"     ? s.wet_ground
                                : key == "cover"   ? s.snow_cover
                                                   : s.sound;
                target = clampf(number, key == "wind" ? -1.0f : 0.0f, 1.0f);
                any = true;
            }
        }
    }
    if (!any) {
        return false;
    }
    s.on = true;
    out = s;
    return true;
}

void set_hour(float hour) {
    State& s = state();
    s.hour = hour < 0.0f ? -1.0f : std::fmod(hour, 24.0f);
    ++s.revision;
}

void step_hour(float delta) {
    State& s = state();
    if (s.passing) {
        s.hour_offset = std::fmod(s.hour_offset + delta, 24.0f);   // the next scene's pass_hour keeps it; the step shows at once too
    }
    const float from = s.hour < 0.0f ? 12.0f : s.hour;
    float hour = std::fmod(from + delta, 24.0f);
    if (hour < 0.0f) {
        hour += 24.0f;
    }
    set_hour(hour);
}

float day_progress(const DayRun& run, DayClock& clock, float step, bool fresh, float day_seconds) {
    if (fresh) {
        clock = DayClock{};
    }
    if (run.counts_down) {
        const int heats = run.heats > 0 ? run.heats : 1;
        const int heat = run.heat < 0 ? 0 : (run.heat >= heats ? heats - 1 : run.heat);
        if (heat != clock.heat) {
            clock.heat = heat;
            clock.span = 0;
        }
        clock.span = run.remaining > clock.span ? run.remaining : clock.span;   // first seen at the run's start, so the longest time left is its length
        const float left = clock.span > 0 ? clampf(static_cast<float>(run.remaining) / static_cast<float>(clock.span), 0.0f, 1.0f) : 1.0f;
        return (static_cast<float>(heat) + 1.0f - left) / static_cast<float>(heats);
    }
    clock.seconds += step > 0.0f ? step : 0.0f;
    return static_cast<float>(clock.seconds / static_cast<double>(day_seconds > 1.0f ? day_seconds : 1.0f));
}

float passing_hour(float progress) {
    float hour = std::fmod(kDayStart + (kDayEnd - kDayStart) * (progress > 0.0f ? progress : 0.0f), 24.0f);
    return hour < 0.0f ? hour + 24.0f : hour;
}

void pass_hour(float progress) {
    State& s = state();
    if (!s.passing) {
        return;
    }
    float hour = std::fmod(passing_hour(progress) + s.hour_offset, 24.0f);
    hour = hour < 0.0f ? hour + 24.0f : hour;
    if (hour != s.hour) {
        s.hour = hour;
        ++s.revision;
    }
}

void set_weather(int weather) {
    State& s = state();
    s.weather = weather >= 0 && weather < kWeatherCount ? weather : kClear;
    ++s.revision;
}

LevelInfo level_info(int level) {
    //                          own    indoor  replace  sky band (the no-fog draws are only sky models: W1's table, distant scenery in Philadelphia and Chopper Drop)  paint (W10: scripts/play/w10/paint.py)
    static const LevelInfo table[] = {
        {12.5f, true, 0.0f, false, {1.23f, 1.25f, 1.20f}},    // 0 Hangar
        {12.5f, false, 1.0f, true, {0.83f, 0.81f, 0.81f}},    // 1 School II
        {19.0f, false, 1.0f, true, {1.15f, 1.15f, 1.05f}},    // 2 Marseille: sunset
        {23.0f, false, 1.0f, true, {1.34f, 1.36f, 1.32f}},    // 3 New York: night
        {12.5f, false, 1.0f, true, {0.90f, 0.93f, 0.99f}},    // 4 Venice Beach: day
        {12.5f, true, 0.0f, false, {0.96f, 1.06f, 1.26f}},    // 5 Skate Street: a covered street
        {13.5f, false, 0.8f, false, {0.95f, 0.92f, 0.91f}},   // 6 Philadelphia: an overcast day
        {12.5f, true, 0.0f, false, {0.82f, 0.93f, 1.15f}},    // 7 The Bullring: floodlit
        {19.5f, false, 0.4f, false, {1.34f, 1.25f, 1.23f}},   // 8 Chopper Drop: grey dusk at sea
        {12.5f, true, 0.0f, false, {0.96f, 1.01f, 0.91f}},    // 9 Skatepark Heaven: space, a time of day means little
        {13.0f, false, 1.0f, true, {0.83f, 0.86f, 0.90f}},    // 10 Downhill Jam: hazy day
        {12.5f, true, 0.0f, false, {1.46f, 1.50f, 1.58f}},    // 11 Skate Park (Vans)
        {12.5f, true, 0.0f, false, {1.30f, 1.40f, 1.55f}},    // 12 Warehouse
    };
    if (level >= 0 && level < static_cast<int>(sizeof(table) / sizeof(table[0]))) {
        return table[level];
    }
    return {12.5f, true, 0.0f, false, {1.00f, 1.00f, 1.00f}};   // the park editor's parks and anything else: no way to know
}

float lights_on(float hour) {
    hour = std::fmod(hour, 24.0f);
    if (hour < 0.0f) {
        hour += 24.0f;
    }
    if (hour >= 12.0f) {
        return smooth((hour - 17.5f) / 3.0f);
    }
    return 1.0f - smooth((hour - 5.0f) / 2.0f);
}

bool fill_view(OtHalAtmosphere& look, const float position[3], const float rot[9], float focal, float cx, float cy) {
    const double a = rot[0], b = rot[1], c = rot[2], d = rot[3], e = rot[4], f = rot[5], g = rot[6], h = rot[7], i = rot[8];
    const double cofactor0 = e * i - f * h, cofactor1 = f * g - d * i, cofactor2 = d * h - e * g;
    const double det = a * cofactor0 + b * cofactor1 + c * cofactor2;
    if (std::fabs(det) < 1e-9 || !(focal > 0.0f)) {
        return false;
    }
    const double inv[9] = {cofactor0 / det, (c * h - b * i) / det, (b * f - c * e) / det,
                           cofactor1 / det, (a * i - c * g) / det, (c * d - a * f) / det,
                           cofactor2 / det, (b * g - a * h) / det, (a * e - b * d) / det};
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            look.view_inv[row][col] = static_cast<float>(inv[row * 3 + col]);
        }
        look.view_inv[row][3] = 0.0f;
    }
    look.view_pos[0] = position[0];
    look.view_pos[1] = position[1];
    look.view_pos[2] = position[2];
    look.view_pos[3] = 0.0f;
    look.projection[0] = focal;
    look.projection[1] = cx;
    look.projection[2] = cy;
    look.projection[3] = 0.0f;
    return true;
}

static Scene evaluate_clock(const State& st, int level, std::uint32_t clear_colour, std::uint32_t fog_colour, float fog_scale) {
    Scene scene{};
    OtHalAtmosphere& look = scene.look;
    look.serial = st.revision;
    for (int c = 0; c < 3; ++c) {
        identity(look.grade[c], look.tone[c]);
    }
    float fog[3];
    unpack(fog_colour, fog);
    look.fog[0] = fog[0];
    look.fog[1] = fog[1];
    look.fog[2] = fog[2];
    look.fog[3] = 0.0f;
    look.distance = fog_scale;
    look.level = level;
    scene.clear = clear_colour & 0x00ffffffu;
    if (st.hour < 0.0f) {
        return scene;   // the level's own picture: look.lit stays zero, so no lit texture or lamp changes anything
    }
    const LevelInfo info = level_info(level);
    const Key target = at_hour(st.hour);
    const Key own = at_hour(info.own_hour);
    // how much of the curve a level takes: an indoor one shows half of it. W10: a chosen hour looks alike on every level whatever hour its art shows (New York at Night is as
    // dark as Venice Beach at Night); only Default is the level's own picture. The level's paint (its textures' brightness and tint) is brought to the levels' mean first.
    const float strength = info.indoor ? 0.5f : 1.0f;
    // W4: the lights of the place. On by night; dimmed off by day (a lit car's headlights at noon in New York)
    const float lights = lights_on(st.hour);
    look.lit[0] = lights;
    look.lit[1] = 1.0f - lights;
    look.lit[2] = 0.35f * lights;
    look.lit[3] = lights;
    const auto absolute = [strength](float v) { return lerp(1.0f, v, strength); };
    const auto relative = [strength](float a, float b, float lo, float hi) { return lerp(1.0f, clampf(a / b, lo, hi), strength); };
    // The world's light is absolute: every level's painted vertex colours are a neutral mid grey whatever hour its art shows (W1), so the hour is in the textures, the sky and
    // the fog and the curve is the hour's own (a ratio to the level's hour would tint a night level's paint yellow at noon). The sky models are textures with the hour in them:
    // their brightness is the ratio to the level's own, their tint the hour's.
    const auto luma = [](const float c[3]) { return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]; };
    const float sky_level = clampf(luma(target.sky) / luma(own.sky), 0.05f, 1.6f);
    float sky_gain[3];
    for (int c = 0; c < 3; ++c) {
        look.grade[OT_HAL_ATMOSPHERE_WORLD][c] = absolute(target.world[c] * info.paint[c]);
        sky_gain[c] = absolute(sky_level * target.sky[c] / luma(target.sky));
        look.grade[OT_HAL_ATMOSPHERE_SKY][c] = sky_gain[c];
    }
    look.grade[OT_HAL_ATMOSPHERE_WORLD][3] = absolute(target.gamma);
    look.tone[OT_HAL_ATMOSPHERE_WORLD][0] = absolute(target.saturation);
    look.grade[OT_HAL_ATMOSPHERE_SKY][3] = relative(target.sky_gamma, own.sky_gamma, 0.6f, 2.2f);
    look.tone[OT_HAL_ATMOSPHERE_SKY][0] = relative(target.sky_saturation, own.sky_saturation, 0.3f, 1.6f);
    // the skater: the world's curve, softened (a character is lit by the game's own light and has to stay readable), with a floor on how dark it goes
    float lum = 0.0f;
    for (int c = 0; c < 3; ++c) {
        look.grade[OT_HAL_ATMOSPHERE_SKATER][c] = std::pow(look.grade[OT_HAL_ATMOSPHERE_WORLD][c], 0.55f);
        lum += look.grade[OT_HAL_ATMOSPHERE_WORLD][c] * (c == 0 ? 0.299f : c == 1 ? 0.587f : 0.114f);
    }
    look.grade[OT_HAL_ATMOSPHERE_SKATER][3] = std::pow(look.grade[OT_HAL_ATMOSPHERE_WORLD][3], 0.6f);
    look.tone[OT_HAL_ATMOSPHERE_SKATER][0] = look.tone[OT_HAL_ATMOSPHERE_WORLD][0];
    look.tone[OT_HAL_ATMOSPHERE_SKATER][1] = 0.14f * clampf((1.0f - lum) / 0.6f, 0.0f, 1.0f);
    // the sky and fog colours: the level's own, graded like its sky models, replaced by the hour's own as far as the level allows (W10: whatever its own hour; a level whose
    // sky models are left out shows the hour's colours exactly)
    const float replace = info.sky_replace;
    float clear[3];
    unpack(clear_colour, clear);
    for (int c = 0; c < 3; ++c) {
        clear[c] = lerp(clampf(clear[c] * sky_gain[c], 0.0f, 1.0f), target.sky_colour[c], replace);
    }
    const bool fogged = fog_colour != 0x80000000u;
    if (fogged) {
        for (int c = 0; c < 3; ++c) {
            fog[c] = lerp(clampf(fog[c] * sky_gain[c], 0.0f, 1.0f), target.fog_colour[c], replace);
            look.fog[c] = fog[c];
        }
        look.fog[3] = info.indoor ? 0.0f : clampf(target.haze, 0.0f, 1.0f);   // W10: the hour's haze on every open level, not only the part beyond the level's own
    }
    scene.clear = pack(clear);
    // the sky behind the sky models (W3 follow-up): the clear colour at the horizon, overhead the hour's zenith in the same proportion to its horizon. W10: a level whose no-fog
    // draws are only sky models has them left out (the video never gets them) and shows this sky with the program's clouds instead, so every open level has the same sky at an
    // hour; Philadelphia and Chopper Drop keep theirs (their distant scenery is in the same class), graded. No band is recoloured or faded any more (sky_horizon[3] stays 0).
    if (!info.indoor) {
        for (int c = 0; c < 3; ++c) {
            look.sky_horizon[c] = clampf(static_cast<float>((scene.clear >> (16 - 8 * c)) & 0xffu) / 255.0f, 0.0f, 1.0f);
            const float ratio = clampf(target.zenith[c] / std::max(target.sky_colour[c], 0.02f), 0.2f, 1.3f);
            look.sky_zenith[c] = clampf(look.sky_horizon[c] * ratio, 0.0f, 1.0f);
        }
        if (info.sky_band) {
            scene.own_sky_hidden = true;
            Clouds& clouds = scene.clouds;
            clouds.cover = 0.34f;
            const float day = smooth((sky_bodies(st.hour, level).sun_elevation + 6.0f) / 16.0f);   // the clouds' glow toward the sun, from a little before sunrise
            for (int c = 0; c < 3; ++c) {
                clouds.lit[c] = target.cloud[c];
                clouds.shade[c] = clampf(0.55f * target.cloud[c] + 0.25f * target.sky_colour[c], 0.0f, 1.0f);
            }
            clouds.glow = 0.35f * day;
            const SkyBodies bodies = sky_bodies(st.hour, level);
            for (int c = 0; c < 3; ++c) {
                clouds.sun[c] = bodies.sun[c];
            }
        }
    }
    return scene;
}

void backdrop_colour(const OtHalAtmosphere& look, float elevation, float out[3]) {
    const float t = smooth(elevation / 0.698f);
    for (int c = 0; c < 3; ++c) {
        out[c] = lerp(look.sky_horizon[c], look.sky_zenith[c], t);
    }
}

void build_backdrop(const OtHalAtmosphere& look, float width, float height, std::vector<OtHalVertex>& out) {
    if (!(look.projection[0] > 0.0f) || width <= 0.0f || height <= 0.0f || (look.sky_horizon[0] == 0.0f && look.sky_horizon[1] == 0.0f && look.sky_horizon[2] == 0.0f &&
                                                                              look.sky_zenith[0] == 0.0f && look.sky_zenith[1] == 0.0f && look.sky_zenith[2] == 0.0f)) {
        return;
    }
    constexpr int kAcross = 24;
    constexpr int kDown = 16;
    std::uint32_t colour[kDown + 1][kAcross + 1];
    float xs[kAcross + 1];
    float ys[kDown + 1];
    for (int i = 0; i <= kAcross; ++i) {
        xs[i] = width * static_cast<float>(i) / kAcross;
    }
    for (int j = 0; j <= kDown; ++j) {
        ys[j] = height * static_cast<float>(j) / kDown;
    }
    for (int j = 0; j <= kDown; ++j) {
        for (int i = 0; i <= kAcross; ++i) {
            // the view ray of this corner in the world: R^-1 (x - cx, y - cy, f)
            const float v[3] = {xs[i] - look.projection[1], ys[j] - look.projection[2], look.projection[0]};
            float d[3];
            for (int row = 0; row < 3; ++row) {
                d[row] = look.view_inv[row][0] * v[0] + look.view_inv[row][1] * v[1] + look.view_inv[row][2] * v[2];
            }
            const float n = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            const float elevation = n > 0.0f ? std::asin(clampf(-d[1] / n, -1.0f, 1.0f)) : 0.0f;
            float c[3];
            backdrop_colour(look, elevation, c);
            colour[j][i] = 0xff000000u | pack(c);
        }
    }
    const auto corner = [&](int i, int j) {
        OtHalVertex v{};
        v.x = xs[i];
        v.y = ys[j];
        v.z = 0.5f;
        v.rhw = 1.0f;
        v.color = colour[j][i];
        v.specular = 0xff000000u;
        out.push_back(v);
    };
    for (int j = 0; j < kDown; ++j) {
        for (int i = 0; i < kAcross; ++i) {
            corner(i, j);
            corner(i + 1, j);
            corner(i + 1, j + 1);
            corner(i, j);
            corner(i + 1, j + 1);
            corner(i, j + 1);
        }
    }
}

// ---- W3: the sky -----------------------------------------------------------------------------------------------------------------------------------------------------
namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kDeg = kPi / 180.0f;

struct Vec3 {
    float x, y, z;
};
Vec3 operator*(Vec3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 normalise(Vec3 a) {
    const float n = std::sqrt(dot(a, a));
    return n > 0.0f ? a * (1.0f / n) : Vec3{0.0f, -1.0f, 0.0f};
}
// a direction at an elevation (degrees, up is -Y) and a heading (radians, from +X toward +Z)
Vec3 direction(float elevation_deg, float heading) {
    const float e = elevation_deg * kDeg;
    return {std::cos(e) * std::cos(heading), -std::sin(e), std::cos(e) * std::sin(heading)};
}

// The horizontal vector of each level's own sun (W1: the light record's "sun", the direction the light comes from; the numbers are in the plan's table)
float sun_heading(int level) {
    static const float table[][2] = {
        {4017, -799}, {-2598, 3166}, {-3857, 1380}, {1189, -3920}, {-3166, 2598}, {-1567, 3784}, {4096, 0},
        {-2896, 2896}, {0, 4096}, {3784, 1567}, {-2598, 3166}, {4017, -799}, {4017, -799},
    };
    if (level < 0 || level >= static_cast<int>(sizeof(table) / sizeof(table[0]))) {
        return 0.0f;
    }
    return std::atan2(table[level][1], table[level][0]);
}

// the hour in [5.5, 29.5): sunrise at 5.5, sunset at 19.5, the night to the next sunrise
float day_hour(float hour) {
    hour = std::fmod(hour, 24.0f);
    if (hour < 0.0f) {
        hour += 24.0f;
    }
    return hour < 5.5f ? hour + 24.0f : hour;
}

struct Corner {
    Vec3 d;
    float c[3];
};

// The triangle list under construction: corners are directions, projected through the view; a triangle with a corner far behind the camera or wholly off the picture is not built
struct Mesh {
    const SkyView& view;
    std::vector<OtHalVertex>& out;
    static std::uint32_t pack(const float c[3]) {
        const auto byte = [](float v) { return static_cast<std::uint32_t>(clampf(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
        return 0xff000000u | (byte(c[0]) << 16) | (byte(c[1]) << 8) | byte(c[2]);
    }
    bool project(Vec3 d, float& x, float& y) const {
        const float* r = view.rot;
        const float pz = r[6] * d.x + r[7] * d.y + r[8] * d.z;
        if (pz < 0.2f) {
            return false;
        }
        x = view.cx + view.focal * (r[0] * d.x + r[1] * d.y + r[2] * d.z) / pz;
        y = view.cy + view.focal * (r[3] * d.x + r[4] * d.y + r[5] * d.z) / pz;
        return true;
    }
    void vertex(float x, float y, const float c[3]) {
        OtHalVertex v{};
        v.x = x;
        v.y = y;
        v.z = 0.5f;
        v.rhw = 1.0f;
        v.color = pack(c);
        v.specular = 0xff000000u;
        out.push_back(v);
    }
    // a triangle in the screen's own pixels
    void flat(const float xy[3][2], const float c[3][3]) {
        const float margin = 8.0f;
        if ((xy[0][0] < -margin && xy[1][0] < -margin && xy[2][0] < -margin) || (xy[0][0] > view.width + margin && xy[1][0] > view.width + margin && xy[2][0] > view.width + margin) ||
            (xy[0][1] < -margin && xy[1][1] < -margin && xy[2][1] < -margin) || (xy[0][1] > view.height + margin && xy[1][1] > view.height + margin && xy[2][1] > view.height + margin)) {
            return;
        }
        for (int k = 0; k < 3; ++k) {
            vertex(xy[k][0], xy[k][1], c[k]);
        }
    }
    void triangle(const Corner& a, const Corner& b, const Corner& c) {
        float xy[3][2];
        if (!project(a.d, xy[0][0], xy[0][1]) || !project(b.d, xy[1][0], xy[1][1]) || !project(c.d, xy[2][0], xy[2][1])) {
            return;
        }
        const float colours[3][3] = {{a.c[0], a.c[1], a.c[2]}, {b.c[0], b.c[1], b.c[2]}, {c.c[0], c.c[1], c.c[2]}};
        flat(xy, colours);
    }
    void quad(const Corner& a, const Corner& b, const Corner& c, const Corner& d) {
        triangle(a, b, c);
        triangle(a, c, d);
    }
};

struct Ring {
    float radius;     // degrees from the centre
    float c[3];       // the light there
};

// A round soft shape around a direction: a fan from the centre and a strip between each pair of rings
void rings(Mesh& mesh, Vec3 centre, const float centre_light[3], const Ring* ring, int count, int segments) {
    const Vec3 helper = std::fabs(centre.y) < 0.9f ? Vec3{0.0f, -1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    const Vec3 u = normalise(cross(helper, centre));
    const Vec3 v = cross(centre, u);
    const auto at = [&](int r, int k) {
        const float rho = ring[r].radius * kDeg;
        const float phi = 2.0f * kPi * static_cast<float>(k % segments) / static_cast<float>(segments);
        Corner corner;
        corner.d = centre * std::cos(rho) + (u * std::cos(phi) + v * std::sin(phi)) * std::sin(rho);
        for (int c = 0; c < 3; ++c) {
            corner.c[c] = ring[r].c[c];
        }
        return corner;
    };
    Corner middle;
    middle.d = centre;
    for (int c = 0; c < 3; ++c) {
        middle.c[c] = centre_light[c];
    }
    for (int k = 0; k < segments; ++k) {
        mesh.triangle(middle, at(0, k), at(0, k + 1));
        for (int r = 0; r + 1 < count; ++r) {
            mesh.quad(at(r, k), at(r + 1, k), at(r + 1, k + 1), at(r, k + 1));
        }
    }
}

std::uint32_t next(std::uint32_t& state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}
float unit(std::uint32_t& state) { return static_cast<float>(next(state) >> 8) / 16777216.0f; }

struct Star {
    Vec3 d;           // in the celestial frame (the pole is up)
    float light;      // 0.2..1
    float tint[3];
};

// About 1,500 stars from a fixed seed (a sky that is the same every run), a few bright ones and a faint band: a part of the stars lie along a great circle
const std::vector<Star>& stars() {
    static const std::vector<Star> list = [] {
        std::vector<Star> out;
        std::uint32_t seed = 0x57a25eedu;
        const Vec3 band = normalise({0.35f, 0.75f, 0.55f});
        const Vec3 along = normalise(cross(band, Vec3{0.0f, 1.0f, 0.0f}));
        const Vec3 across = cross(band, along);
        for (int k = 0; k < 1500; ++k) {
            Star star;
            const bool in_band = unit(seed) < 0.38f;
            if (in_band) {
                const float angle = 2.0f * kPi * unit(seed);
                const float spread = (unit(seed) + unit(seed) + unit(seed) - 1.5f) * 0.28f;   // about a Gaussian of 0.12 radians
                star.d = normalise(along * std::cos(angle) + across * std::sin(angle) + band * spread);
            } else {
                const float y = 2.0f * unit(seed) - 1.0f;
                const float angle = 2.0f * kPi * unit(seed);
                const float ring = std::sqrt(std::max(0.0f, 1.0f - y * y));
                star.d = {ring * std::cos(angle), y, ring * std::sin(angle)};
            }
            const float r = unit(seed);
            star.light = 0.2f + 0.8f * std::pow(r, 12.0f);
            if (in_band) {
                star.light *= 0.75f;
            }
            const float warm = unit(seed);   // blue-white to yellow-white
            star.tint[0] = lerp(0.82f, 1.0f, warm);
            star.tint[1] = lerp(0.9f, 0.95f, warm);
            star.tint[2] = lerp(1.0f, 0.78f, warm);
            out.push_back(star);
        }
        return out;
    }();
    return list;
}

// the celestial frame to the world: the sky turns once a day about an axis tilted from the up (-Y) toward +Z, and is hour-angle 0 at 23.5 h
Vec3 celestial(Vec3 c, float hour) {
    const float angle = (hour - 23.5f) * 15.0f * kDeg;
    const float ca = std::cos(angle), sa = std::sin(angle);
    const Vec3 turned = {c.x * ca + c.z * sa, c.y, -c.x * sa + c.z * ca};   // about the pole (celestial Y)
    const float tilt = 40.0f * kDeg;
    const float ct = std::cos(tilt), st = std::sin(tilt);
    // the pole (0, 1, 0) goes to (0, ct, st) in the world: a rotation about X; the world's up is -Y, so the pole is mirrored to point upward
    return {turned.x, -(turned.y * ct - turned.z * st), turned.y * st + turned.z * ct};
}

float smooth_between(float a, float b, float v) { return smooth((v - a) / (b - a)); }

}  // namespace

SkyBodies sky_bodies(float hour, int level) {
    SkyBodies out{};
    const float h = day_hour(hour);
    // 62 degrees at the day's highest, down to the same below the horizon at the night's deepest, both ends at the horizon
    const float elevation = h <= 19.5f ? 62.0f * std::sin(kPi * (h - 5.5f) / 14.0f) : -62.0f * std::sin(kPi * (h - 19.5f) / 10.0f);
    const float base = sun_heading(level);
    const float heading = base + (h <= 19.5f ? 10.0f * (h - 19.5f) : 22.0f * (h - 19.5f)) * kDeg;
    const Vec3 sun = direction(elevation, heading);
    const float moon_elevation = -0.5f * elevation;   // at most 31 degrees: the skate camera hardly ever frames the sky higher
    const Vec3 moon = direction(moon_elevation, heading + kPi);
    out.sun[0] = sun.x;
    out.sun[1] = sun.y;
    out.sun[2] = sun.z;
    out.moon[0] = moon.x;
    out.moon[1] = moon.y;
    out.moon[2] = moon.z;
    out.sun_elevation = elevation;
    out.moon_elevation = moon_elevation;
    out.night = smooth_between(-4.0f, -16.0f, elevation);
    return out;
}

float moon_phase(double unix_seconds) {
    constexpr double kNewMoon = 947182440.0;   // 2000-01-06 18:14 UTC
    constexpr double kMonth = 29.530588853 * 86400.0;
    double cycles = (unix_seconds - kNewMoon) / kMonth;
    cycles -= std::floor(cycles);
    return static_cast<float>(cycles);
}

float shadow_strength(const State& st, int level) {
    const float cloudy = 1.0f - 0.7f * weather_look(st).cloud;   // under clouds the shadow is faint
    if (st.hour < 0.0f || level_info(level).indoor) {
        return level_info(level).indoor ? 1.0f : cloudy;
    }
    return smooth_between(-3.0f, 22.0f, sky_bodies(st.hour, level).sun_elevation) * cloudy;
}

void build_sky(const State& st, int level, const SkyView& view, double seconds, double now, std::vector<OtHalVertex>& out) {
    if (!st.on || st.hour < 0.0f || level_info(level).indoor) {
        return;
    }
    const SkyBodies bodies = sky_bodies(st.hour, level);
    const std::size_t first_vertex = out.size();
    Mesh mesh{view, out};
    const float e = bodies.sun_elevation;
    const Vec3 sun = {bodies.sun[0], bodies.sun[1], bodies.sun[2]};
    const Vec3 moon = {bodies.moon[0], bodies.moon[1], bodies.moon[2]};

    // the glow of the horizon at dawn and at sunset: a band of soft light under the sun's side of the sky
    const float glow = smooth_between(-10.0f, 0.0f, e) * smooth_between(22.0f, 4.0f, e);
    if (glow > 0.0f) {
        const float heading = std::atan2(sun.z, sun.x);
        const float warm = smooth_between(0.0f, 14.0f, e);   // orange at the horizon, paler when the sun is higher
        const float tint[3] = {lerp(0.46f, 0.40f, warm), lerp(0.19f, 0.24f, warm), lerp(0.06f, 0.12f, warm)};
        constexpr int kColumns = 19;
        constexpr float kRows[5][2] = {{-2.0f, 0.55f}, {0.0f, 1.0f}, {5.0f, 0.7f}, {12.0f, 0.32f}, {22.0f, 0.0f}};
        for (int column = 0; column + 1 < kColumns; ++column) {
            const float a0 = (-90.0f + 10.0f * static_cast<float>(column)) * kDeg;
            const float a1 = a0 + 10.0f * kDeg;
            const float f0 = std::cos(a0) * std::cos(a0), f1 = std::cos(a1) * std::cos(a1);
            for (int row = 0; row + 1 < 5; ++row) {
                Corner c[4];
                const float angles[4] = {a0, a1, a1, a0};
                const int rows[4] = {row, row, row + 1, row + 1};
                const float fa[4] = {f0, f1, f1, f0};
                for (int k = 0; k < 4; ++k) {
                    c[k].d = direction(kRows[rows[k]][0], heading + angles[k]);
                    for (int ch = 0; ch < 3; ++ch) {
                        c[k].c[ch] = tint[ch] * glow * fa[k] * kRows[rows[k]][1];
                    }
                }
                mesh.quad(c[0], c[1], c[2], c[3]);
            }
        }
    }

    // the sun: a disc with a soft halo, orange near the horizon, gone when it has set
    const float sun_alpha = smooth_between(-2.5f, 1.5f, e);
    if (sun_alpha > 0.0f) {
        const float high = smooth_between(0.0f, 25.0f, e);
        const float colour[3] = {1.0f, lerp(0.55f, 0.96f, high), lerp(0.25f, 0.85f, high)};
        const auto scaled = [&](float k, float out_c[3]) {
            for (int c = 0; c < 3; ++c) {
                out_c[c] = colour[c] * k * sun_alpha;
            }
        };
        float centre[3], halo[4][3];
        scaled(1.0f, centre);
        scaled(1.0f, halo[0]);
        scaled(0.5f, halo[1]);
        scaled(0.14f, halo[2]);
        scaled(0.0f, halo[3]);
        const Ring ring[4] = {{2.3f, {halo[0][0], halo[0][1], halo[0][2]}}, {5.0f, {halo[1][0], halo[1][1], halo[1][2]}}, {13.0f, {halo[2][0], halo[2][1], halo[2][2]}}, {30.0f, {0, 0, 0}}};
        rings(mesh, sun, centre, ring, 4, 28);
    }

    // the moon, the real date's phase unless the setting says full: the lit part is a strip of scanlines between the limb and the terminator, over a faint earthlit disc
    const float moon_alpha = smooth_between(0.0f, 10.0f, -e) * smooth_between(-3.0f, 1.0f, bodies.moon_elevation);
    if (moon_alpha > 0.0f) {
        const float phase = st.moon_full ? 0.5f : moon_phase(now);
        const float radius = 3.6f;
        const Vec3 helper = {0.0f, -1.0f, 0.0f};
        const Vec3 right = normalise(cross(helper, moon));   // the sky's right as seen from the ground, facing the moon
        const Vec3 up = cross(moon, right);
        const auto on_disc = [&](float x, float y) {
            // x, y in units of the radius; a point of the disc as a direction
            const float rho = std::sqrt(x * x + y * y) * radius * kDeg;
            const float phi = std::atan2(y, x);
            const Vec3 offset = right * std::cos(phi) + up * std::sin(phi);
            return moon * std::cos(rho) + offset * std::sin(rho);
        };
        const auto light = [&](float k, float c[3]) {
            c[0] = 0.92f * k * moon_alpha;
            c[1] = 0.93f * k * moon_alpha;
            c[2] = 0.88f * k * moon_alpha;
        };
        constexpr int kSlices = 24;
        const float cp = std::cos(2.0f * kPi * phase);
        const bool waxing = phase < 0.5f;
        // earthshine: the whole disc, very faint
        {
            float c[3];
            light(0.07f, c);
            const Ring ring[1] = {{radius, {c[0], c[1], c[2]}}};
            rings(mesh, moon, c, ring, 1, 32);
        }
        for (int k = 0; k < kSlices; ++k) {
            float edges[2][2];   // the lit span's two ends (x of the limb and of the terminator) at the slice's top and bottom
            float ys[2];
            for (int s = 0; s < 2; ++s) {
                const float y = -1.0f + 2.0f * static_cast<float>(k + s) / static_cast<float>(kSlices);
                const float w = std::sqrt(std::max(0.0f, 1.0f - y * y));
                ys[s] = y;
                if (waxing) {
                    edges[s][0] = w * cp;   // terminator
                    edges[s][1] = w;        // the right limb
                } else {
                    edges[s][0] = -w;       // the left limb
                    edges[s][1] = -w * cp;  // terminator
                }
            }
            Corner c[4];
            const float xs[4] = {edges[0][0], edges[0][1], edges[1][1], edges[1][0]};
            const float yy[4] = {ys[0], ys[0], ys[1], ys[1]};
            for (int q = 0; q < 4; ++q) {
                c[q].d = on_disc(xs[q], yy[q]);
                light(0.95f, c[q].c);
            }
            mesh.quad(c[0], c[1], c[2], c[3]);
        }
        // a halo that grows with the lit part
        const float lit = 0.5f - 0.5f * std::cos(2.0f * kPi * phase);
        float inner[3], outer[3] = {0, 0, 0};
        light(0.16f * lit, inner);
        const Ring ring[2] = {{radius * 1.05f, {inner[0], inner[1], inner[2]}}, {radius * 4.5f, {outer[0], outer[1], outer[2]}}};
        float centre[3];
        light(0.16f * lit, centre);
        rings(mesh, moon, centre, ring, 2, 28);
    }

    // the stars: soft diamonds, a few bright ones with a wider glow; fixed in the sky (they turn only with the clock), faded toward the horizon
    if (bodies.night > 0.0f) {
        for (const Star& star : stars()) {
            const Vec3 d = celestial(star.d, st.hour);
            const float fade = smooth_between(-1.0f, 12.0f, std::asin(clampf(-d.y, -1.0f, 1.0f)) / kDeg);   // the star's elevation in degrees: -Y is up
            if (fade <= 0.0f) {
                continue;
            }
            float x, y;
            if (!mesh.project(d, x, y) || x < -6.0f || x > view.width + 6.0f || y < -6.0f || y > view.height + 6.0f) {
                continue;
            }
            const float k = star.light * bodies.night * fade;
            const float c[3] = {star.tint[0] * k, star.tint[1] * k, star.tint[2] * k};
            const float zero[3] = {0, 0, 0};
            const float r = 1.5f + 2.4f * star.light * star.light;
            const float rim[4][2] = {{x - r, y}, {x, y - r}, {x + r, y}, {x, y + r}};
            for (int q = 0; q < 4; ++q) {
                const float xy[3][2] = {{x, y}, {rim[q][0], rim[q][1]}, {rim[(q + 1) % 4][0], rim[(q + 1) % 4][1]}};
                const float colours[3][3] = {{c[0], c[1], c[2]}, {zero[0], zero[1], zero[2]}, {zero[0], zero[1], zero[2]}};
                mesh.flat(xy, colours);
            }
        }
    }

    // a shooting star: rare, at night, on the game's own time (a pause holds it), from a fixed script of windows of 28 s
    if (st.rare && bodies.night > 0.85f) {
        const auto window = static_cast<std::uint32_t>(seconds / 28.0);
        std::uint32_t seed = 0x9e3779b9u ^ (window * 2654435761u);
        next(seed);
        if (unit(seed) < 0.6f) {
            const float start = 4.0f + 20.0f * unit(seed);
            const float t = static_cast<float>(seconds - static_cast<double>(window) * 28.0) - start;
            const float duration = 0.8f;
            if (t >= 0.0f && t < duration) {
                const float heading = 2.0f * kPi * unit(seed);
                const float elevation = 25.0f + 35.0f * unit(seed);
                const float dive = (unit(seed) < 0.5f ? -1.0f : 1.0f) * (6.0f + 6.0f * unit(seed));
                const float run = 20.0f + 10.0f * unit(seed);
                const auto at = [&](float u) {   // u 0..1 along the path
                    return direction(elevation - dive * u * 0.6f, heading + run * u * kDeg);
                };
                const float head = t / duration;
                const float fade = std::sin(kPi * head);
                constexpr int kSegments = 8;
                const float length = 0.35f;
                for (int k = 0; k < kSegments; ++k) {
                    const float u0 = std::max(0.0f, head - length * static_cast<float>(k + 1) / kSegments);
                    const float u1 = std::max(0.0f, head - length * static_cast<float>(k) / kSegments);
                    const float b0 = fade * (1.0f - static_cast<float>(k + 1) / kSegments), b1 = fade * (1.0f - static_cast<float>(k) / kSegments);
                    const Vec3 d0 = at(u0), d1 = at(u1);
                    const Vec3 side = normalise(cross(d1, Vec3{0.0f, -1.0f, 0.0f})) * (0.35f * kDeg);
                    Corner a{d0 + side, {b0 * 0.9f, b0 * 0.95f, b0}}, b{d0 + side * -1.0f, {b0 * 0.9f, b0 * 0.95f, b0}};
                    Corner c{d1 + side * -1.0f, {b1 * 0.9f, b1 * 0.95f, b1}}, d{d1 + side, {b1 * 0.9f, b1 * 0.95f, b1}};
                    mesh.quad(a, b, c, d);
                }
            }
        }
    }
    // W5: clouds hide the sky: the sun, the moon, the stars and the glow of the horizon (all additive) fade with the weather's cloud
    const float visible = 1.0f - 0.97f * weather_look(st).cloud;
    if (visible < 1.0f) {
        for (std::size_t k = first_vertex; k < out.size(); ++k) {
            std::uint32_t scaled = out[k].color & 0xff000000u;
            for (int shift = 0; shift < 24; shift += 8) {
                scaled |= static_cast<std::uint32_t>(static_cast<float>((out[k].color >> shift) & 0xffu) * visible + 0.5f) << shift;
            }
            out[k].color = scaled;
        }
    }
}

// ---- W10: the program's clouds ---------------------------------------------------------------------------------------------------------------------------------------
namespace {

// A smooth value noise on a plane: corners hashed from a fixed seed (the same sky every run), blended with a smoothstep; four octaves for the cloud shapes
float lattice(int x, int y) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 0x8da6b343u ^ static_cast<std::uint32_t>(y) * 0xd8163841u ^ 0x2545f491u;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return static_cast<float>(h & 0xffffu) / 65535.0f;
}

float value_noise(float x, float y) {
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const int ix = static_cast<int>(fx);
    const int iy = static_cast<int>(fy);
    const float tx = smooth(x - fx);
    const float ty = smooth(y - fy);
    const float top = lerp(lattice(ix, iy), lattice(ix + 1, iy), tx);
    const float bottom = lerp(lattice(ix, iy + 1), lattice(ix + 1, iy + 1), tx);
    return lerp(top, bottom, ty);
}

float cloud_noise(float x, float y) {
    float sum = 0.0f;
    float amplitude = 0.5f;
    float total = 0.0f;
    for (int octave = 0; octave < 4; ++octave) {
        sum += amplitude * value_noise(x, y);
        total += amplitude;
        x = x * 2.03f + 17.1f;
        y = y * 2.03f - 9.7f;
        amplitude *= 0.5f;
    }
    return sum / total;
}

}  // namespace

void build_clouds(const Clouds& clouds, const SkyView& view, double seconds, float wind, std::vector<OtHalVertex>& out) {
    if (!(clouds.cover > 0.0f) || !(view.focal > 0.0f) || view.width <= 0.0f || view.height <= 0.0f) {
        return;
    }
    // The layer is a mesh fixed on the sky (columns of heading, rows of elevation, closer near the horizon where the shapes crowd), each corner's cloud worked out for its
    // world direction and the corners projected through the view: a turn of the camera moves the clouds on the picture and nothing else. (A grid fixed on the picture, as
    // first built, sampled the noise at new places at every turn and the clouds shimmered.)
    constexpr int kColumns = 120;   // 3 degrees
    constexpr float kRows[] = {-3.0f, 0.0f, 1.0f, 2.0f, 3.5f, 5.0f, 7.0f, 9.5f, 12.5f, 16.0f, 20.0f, 25.0f, 31.0f, 38.0f, 46.0f, 55.0f, 65.0f, 77.0f, 90.0f};
    constexpr int kRowCount = static_cast<int>(sizeof(kRows) / sizeof(kRows[0]));
    // the layer drifts on the game's own time (a pause holds it), faster with the wind; the plane is a unit high: a ray's place on it is its horizontal part over its rise
    const float drift = static_cast<float>(std::fmod(seconds, 100000.0)) * (0.004f + 0.02f * std::fabs(clampf(wind, -1.0f, 1.0f)));
    const float threshold = 1.0f - clouds.cover;
    const float* r = view.rot;
    struct Point {
        float x, y;
        bool front;
        std::uint32_t colour;
    };
    static thread_local std::vector<Point> grid;
    grid.assign(static_cast<std::size_t>(kRowCount) * kColumns, Point{});
    bool any = false;
    for (int j = 0; j < kRowCount; ++j) {
        for (int i = 0; i < kColumns; ++i) {
            const Vec3 d = direction(kRows[j], 2.0f * kPi * static_cast<float>(i) / kColumns);
            Point& p = grid[static_cast<std::size_t>(j) * kColumns + i];
            const float pz = r[6] * d.x + r[7] * d.y + r[8] * d.z;
            p.front = pz >= 0.2f;
            if (p.front) {
                p.x = view.cx + view.focal * (r[0] * d.x + r[1] * d.y + r[2] * d.z) / pz;
                p.y = view.cy + view.focal * (r[3] * d.x + r[4] * d.y + r[5] * d.z) / pz;
            }
            const float below = -d.y;   // up is -Y
            const float up = std::max(below, 0.0f);
            float alpha = 0.0f;
            float thick = 0.0f;
            float toward_sun = 0.0f;
            // a little below the horizon too: a closed sky meets the ground with no band of the sky behind showing between (the world hides the rest)
            if (below > -0.06f) {
                const float rise = std::max(up, 0.06f);
                const float px = d.x / rise * 1.6f + drift;
                const float pzp = d.z / rise * 1.6f + 0.37f * drift;
                const float shape = cloud_noise(px, pzp);
                // near the horizon the shapes crowd together: they give way to an even haze of the same cover
                const float far = smooth(up / 0.22f);
                const float density = lerp(clouds.cover, smooth((shape - threshold + 0.12f) / 0.30f), far);
                thick = clampf((shape - threshold) / 0.35f, 0.0f, 1.0f);
                const float edge = lerp(smooth(up / 0.035f), 1.0f, clouds.cover * clouds.cover);   // a closed sky reaches down to the horizon
                alpha = clampf(density, 0.0f, 1.0f) * edge * (0.55f + 0.45f * clouds.cover);
                if (below < 0.0f) {
                    alpha *= smooth((clouds.cover - 0.6f) / 0.4f);   // only a closed sky goes below the horizon
                }
                const float facing = d.x * clouds.sun[0] + d.y * clouds.sun[1] + d.z * clouds.sun[2];
                toward_sun = facing > 0.0f ? facing * facing * facing * facing : 0.0f;
            }
            float c[3];
            for (int k = 0; k < 3; ++k) {
                c[k] = clampf(lerp(clouds.lit[k], clouds.shade[k], 0.75f * thick), 0.0f, 1.0f);
            }
            // the light through the edges of the clouds toward the sun (thin parts the most)
            const float glow = clouds.glow * toward_sun * (1.0f - 0.6f * thick);
            for (int k = 0; k < 3; ++k) {
                c[k] = clampf(c[k] + glow * clouds.lit[k], 0.0f, 1.0f);
            }
            const auto a = static_cast<std::uint32_t>(clampf(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
            any = any || a > 0;
            p.colour = (a << 24) | (Mesh::pack(c) & 0x00ffffffu);
        }
    }
    if (!any) {
        return;
    }
    const float margin = 8.0f;
    const auto emit = [&](const Point& p) {
        OtHalVertex v{};
        v.x = p.x;
        v.y = p.y;
        v.z = 0.5f;
        v.rhw = 1.0f;
        v.color = p.colour;
        v.specular = 0xff000000u;
        out.push_back(v);
    };
    const auto triangle = [&](const Point& a, const Point& b, const Point& c) {
        if (!a.front || !b.front || !c.front || ((a.colour | b.colour | c.colour) >> 24) == 0) {
            return;
        }
        if ((a.x < -margin && b.x < -margin && c.x < -margin) || (a.x > view.width + margin && b.x > view.width + margin && c.x > view.width + margin) ||
            (a.y < -margin && b.y < -margin && c.y < -margin) || (a.y > view.height + margin && b.y > view.height + margin && c.y > view.height + margin)) {
            return;
        }
        emit(a);
        emit(b);
        emit(c);
    };
    for (int j = 0; j + 1 < kRowCount; ++j) {
        for (int i = 0; i < kColumns; ++i) {
            const int n = (i + 1) % kColumns;
            const Point& p00 = grid[static_cast<std::size_t>(j) * kColumns + i];
            const Point& p10 = grid[static_cast<std::size_t>(j) * kColumns + n];
            const Point& p01 = grid[static_cast<std::size_t>(j + 1) * kColumns + i];
            const Point& p11 = grid[static_cast<std::size_t>(j + 1) * kColumns + n];
            triangle(p00, p10, p11);
            if (j + 2 < kRowCount) {   // the top row's corners all meet at the zenith: one triangle a column
                triangle(p00, p11, p01);
            }
        }
    }
}

// ---- W5: the weather's light -------------------------------------------------------------------------------------------------------------------------------------------

WeatherLook weather_look(const State& st) {
    WeatherLook w{};
    const float s = 0.3f + 0.7f * clampf(st.intensity, 0.0f, 1.0f);
    switch (st.weather) {
    case kOvercast:
        w.cloud = 0.55f;
        w.darken = 0.10f;
        w.desat = 0.30f;
        w.haze = 0.12f;
        w.nearer = 2.0f;
        break;
    case kRain:   // the light goes with the intensity too (s: 0.3 at none, 1 at full; full is the old 0.5's light)
        w.cloud = 0.80f * s;
        w.darken = 0.21f * s;
        w.desat = 0.40f * s;
        w.haze = 0.43f * s;
        w.nearer = 1.0f + 3.0f * s;
        w.precipitation = 1;
        break;
    case kSnow:
        w.cloud = 0.90f * s;
        w.darken = 0.0f;
        w.desat = 0.45f * s;
        w.haze = 0.52f * s;
        w.nearer = 1.0f + 3.5f * s;
        w.lighten = 0.25f * s;
        w.precipitation = 2;
        break;
    case kSunny:
        w.sun = 1.0f;
        break;
    default:
        break;
    }
    return w;
}

// ---- W6: wet ground and settled snow ---------------------------------------------------------------------------------------------------------------------------------

Surface surface_target(const State& st, int level) {
    Surface target{};
    if (!st.on || level < 0 || level > 12 || level_info(level).indoor) {
        return target;
    }
    const float i = clampf(st.intensity, 0.0f, 1.0f);
    if (st.weather == kRain) {
        target.wet = clampf(st.wet_ground, 0.0f, 1.0f) * (0.65f + 0.35f * i);   // the lightest rain still wets the street
    } else if (st.weather == kSnow) {
        target.snow = clampf(st.snow_cover, 0.0f, 1.0f) * (0.5f + 0.5f * i);
    }
    return target;
}

Surface surface_step(const State& st, int level, Surface now, float seconds, bool fresh) {
    // every run starts dry and bare (a new level, a retry, a replay): the ground soaks and the snow builds as the run goes on
    if (fresh) {
        return Surface{};
    }
    const Surface target = surface_target(st, level);
    const float dt = clampf(seconds, 0.0f, 1.0f);
    const auto toward = [dt](float value, float goal, float rise, float fall) {
        if (value < goal) {
            return std::min(goal, value + dt * rise);
        }
        return std::max(goal, value - dt / fall);
    };
    now.wet = toward(now.wet, target.wet, 1.0f / 30.0f, 60.0f);          // soaked in 30 s at most (light rain's lower target sooner)
    now.snow = toward(now.snow, target.snow, target.snow / 90.0f, 120.0f);   // bare to the target in 90 s whatever it is: light snow builds slower, not sooner
    return now;
}

float daylight(const State& st, int level) {
    const float hour = st.hour < 0.0f ? level_info(level).own_hour : st.hour;
    return smooth_between(-6.0f, 14.0f, sky_bodies(hour, level).sun_elevation);
}

// The weather over the clock's picture: the light grey and darker, the sky and the clear colour toward grey, the fog nearer and paler. The level's own picture (no hour) takes the same
// changes over what the art shows. Indoor levels take none of it: their weather is drops you do not see.
Scene evaluate(const State& st, int level, std::uint32_t clear_colour, std::uint32_t fog_colour, float fog_scale) {
    Scene scene = evaluate_clock(st, level, clear_colour, fog_colour, fog_scale);
    const WeatherLook w = weather_look(st);
    const LevelInfo info = level_info(level);
    if (info.indoor) {
        return scene;
    }
    OtHalAtmosphere& look = scene.look;
    if (w.sun > 0.0f) {
        // Sunny: a clear, warm day over whatever the clock gives: warmer and brighter light, deeper colours, thinner haze and fewer clouds. All of it goes with the daylight,
        // so the sunset has some and the night none (a sunny night is a clear one). It cannot clear a level's own painted overcast sky (Philadelphia's).
        const float sun = w.sun * daylight(st, level);
        if (sun <= 0.0f) {
            return scene;
        }
        const float warm[3] = {1.08f, 1.04f, 0.94f};
        for (int c = 0; c < 3; ++c) {
            const float gain = lerp(1.0f, warm[c], sun);
            look.grade[OT_HAL_ATMOSPHERE_WORLD][c] *= gain;
            look.grade[OT_HAL_ATMOSPHERE_SKATER][c] *= std::sqrt(gain);
            look.grade[OT_HAL_ATMOSPHERE_SKY][c] *= lerp(1.0f, 1.04f, sun);
        }
        look.tone[OT_HAL_ATMOSPHERE_WORLD][0] *= lerp(1.0f, 1.15f, sun);
        look.tone[OT_HAL_ATMOSPHERE_SKATER][0] *= lerp(1.0f, 1.08f, sun);
        look.tone[OT_HAL_ATMOSPHERE_SKY][0] *= lerp(1.0f, 1.3f, sun);
        float clear[3];
        unpack(scene.clear, clear);
        const float grey = 0.299f * clear[0] + 0.587f * clear[1] + 0.114f * clear[2];
        for (int c = 0; c < 3; ++c) {
            clear[c] = clampf(lerp(grey, clear[c], lerp(1.0f, 1.25f, sun)), 0.0f, 1.0f);
        }
        scene.clear = pack(clear);
        look.fog[3] *= 1.0f - 0.5f * sun;
        look.distance *= 1.0f - 0.2f * sun;   // and what haze is left starts further out
        if (scene.own_sky_hidden) {
            scene.clouds.cover *= 1.0f - 0.7f * sun;   // W10: the program's clouds: a few fair-weather ones
        }
        return scene;
    }
    if (w.cloud <= 0.0f) {
        return scene;
    }
    const float cloud = w.cloud;
    const float dim = 1.0f - w.darken;
    const float lift = 1.0f + w.lighten;
    const auto luma = [](const float c[3]) { return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]; };
    // the world: darker and greyer; the skater a little less (it has to stay readable), the sky models much greyer
    for (int c = 0; c < 3; ++c) {
        look.grade[OT_HAL_ATMOSPHERE_WORLD][c] *= dim * lift;
        look.grade[OT_HAL_ATMOSPHERE_SKATER][c] *= std::sqrt(dim) * std::sqrt(lift);
        look.grade[OT_HAL_ATMOSPHERE_SKY][c] *= std::min(dim, 1.0f - 0.12f * cloud) * std::sqrt(lift);   // clouds are never bright blue, even in snow
    }
    look.tone[OT_HAL_ATMOSPHERE_WORLD][0] *= 1.0f - w.desat;
    look.tone[OT_HAL_ATMOSPHERE_SKATER][0] *= 1.0f - 0.5f * w.desat;
    look.tone[OT_HAL_ATMOSPHERE_SKY][0] *= 1.0f - 0.95f * cloud;
    // a colour toward the weather's grey (its own brightness, dimmed and lifted): the clear colour, the fog, the sky gradient
    const auto greyer = [&](float c[3], float amount) {
        const float grey = luma(c) * dim * lift;
        for (int k = 0; k < 3; ++k) {
            c[k] = clampf(lerp(c[k], grey, amount), 0.0f, 1.0f);
        }
    };
    float clear[3];
    unpack(scene.clear, clear);
    greyer(clear, 0.9f * cloud);
    scene.clear = pack(clear);
    if (fog_colour != 0x80000000u) {
        float fog[3] = {look.fog[0], look.fog[1], look.fog[2]};
        greyer(fog, 0.6f * cloud);
        look.fog[0] = fog[0];
        look.fog[1] = fog[1];
        look.fog[2] = fog[2];
        look.fog[3] = std::max(look.fog[3], w.haze);
        look.distance *= w.nearer;   // the haze reaches its full strength at 1 / nearer of the far plane: the weather's fog comes close
    }
    if (look.sky_horizon[0] + look.sky_horizon[1] + look.sky_horizon[2] + look.sky_zenith[0] + look.sky_zenith[1] + look.sky_zenith[2] > 0.0f) {
        // the backdrop follows the clear colour; overhead it is flatter (an overcast sky has no zenith)
        float horizon[3] = {look.sky_horizon[0], look.sky_horizon[1], look.sky_horizon[2]};
        float zenith[3] = {look.sky_zenith[0], look.sky_zenith[1], look.sky_zenith[2]};
        greyer(horizon, 0.75f * cloud);
        greyer(zenith, 0.75f * cloud);
        for (int k = 0; k < 3; ++k) {
            look.sky_horizon[k] = horizon[k];
            look.sky_zenith[k] = lerp(zenith[k], horizon[k], 0.8f * cloud);
        }
    }
    if (scene.own_sky_hidden) {
        // W10: the program's clouds close over the sky (an overcast sky is all cloud), greyer and darker with the weather
        Clouds& clouds = scene.clouds;
        clouds.cover = clampf(clouds.cover + 1.2f * cloud, 0.0f, 1.0f);
        greyer(clouds.lit, 0.8f * cloud);
        greyer(clouds.shade, 0.8f * cloud);
        for (int k = 0; k < 3; ++k) {   // rain clouds are darker than fair-weather ones, their undersides most
            clouds.lit[k] *= 1.0f - 0.45f * cloud;
            clouds.shade[k] *= 1.0f - 0.6f * cloud;
        }
        clouds.glow *= 1.0f - 0.8f * cloud;
    }
    return scene;
}

}  // namespace opentony::runtime::atmosphere
