#include "atmosphere.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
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
};

constexpr Key kKeys[] = {
    //  hour   world gain              gam  sat   sky gain               gam  sat   sky colour              fog colour               haze
    {5.5f,  {0.80f, 0.76f, 0.88f}, 1.15f, 0.90f, {0.92f, 0.78f, 0.88f}, 1.10f, 0.90f, {0.74f, 0.52f, 0.55f}, {0.72f, 0.56f, 0.60f}, 0.35f},   // dawn
    {8.5f,  {1.03f, 1.00f, 0.94f}, 1.00f, 1.00f, {1.00f, 1.00f, 1.00f}, 1.00f, 1.00f, {0.58f, 0.74f, 0.92f}, {0.70f, 0.80f, 0.88f}, 0.15f},   // morning
    {12.5f, {1.00f, 1.00f, 1.00f}, 1.00f, 1.00f, {1.00f, 1.00f, 1.00f}, 1.00f, 1.00f, {0.52f, 0.72f, 0.96f}, {0.76f, 0.85f, 0.92f}, 0.00f},   // noon
    {17.5f, {1.10f, 0.97f, 0.80f}, 1.00f, 1.10f, {1.10f, 0.96f, 0.80f}, 1.00f, 1.05f, {0.84f, 0.72f, 0.56f}, {0.88f, 0.76f, 0.60f}, 0.20f},   // golden hour
    {19.5f, {1.06f, 0.82f, 0.68f}, 1.08f, 1.05f, {1.15f, 0.78f, 0.60f}, 1.10f, 1.10f, {0.92f, 0.46f, 0.28f}, {0.86f, 0.46f, 0.34f}, 0.30f},   // sunset
    {20.7f, {0.64f, 0.56f, 0.78f}, 1.30f, 0.90f, {0.62f, 0.56f, 0.80f}, 1.25f, 0.90f, {0.20f, 0.18f, 0.36f}, {0.24f, 0.21f, 0.35f}, 0.40f},   // dusk
    {23.5f, {0.36f, 0.42f, 0.66f}, 1.50f, 0.70f, {0.30f, 0.35f, 0.58f}, 1.40f, 0.70f, {0.02f, 0.03f, 0.09f}, {0.03f, 0.04f, 0.10f}, 0.50f},   // night
    {26.0f, {0.36f, 0.42f, 0.66f}, 1.50f, 0.70f, {0.30f, 0.35f, 0.58f}, 1.40f, 0.70f, {0.02f, 0.03f, 0.09f}, {0.03f, 0.04f, 0.10f}, 0.50f},   // the small hours (2.0)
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
            }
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

float hour_distance(float a, float b) {
    float d = std::fabs(std::fmod(a - b, 24.0f));
    return d > 12.0f ? 24.0f - d : d;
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
    static const char* const names[kWeatherCount] = {"clear", "overcast", "mist", "rain", "storm", "snow"};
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
        } else if (key == "intensity" || key == "wind") {
            char* stop = nullptr;
            const float number = std::strtof(value.c_str(), &stop);
            if (stop != value.c_str() && number == number) {
                (key == "intensity" ? s.intensity : s.wind) = clampf(number, key == "intensity" ? 0.0f : -1.0f, 1.0f);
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
    const float from = s.hour < 0.0f ? 12.0f : s.hour;
    float hour = std::fmod(from + delta, 24.0f);
    if (hour < 0.0f) {
        hour += 24.0f;
    }
    set_hour(hour);
}

void set_weather(int weather) {
    State& s = state();
    s.weather = weather >= 0 && weather < kWeatherCount ? weather : kClear;
    ++s.revision;
}

void cycle_weather() { set_weather((state().weather + 1) % kWeatherCount); }

LevelInfo level_info(int level) {
    //                          own    indoor  replace
    static const LevelInfo table[] = {
        {12.5f, true, 0.0f},    // 0 Hangar
        {12.5f, false, 1.0f},   // 1 School II
        {19.0f, false, 1.0f},   // 2 Marseille: sunset
        {23.0f, false, 1.0f},   // 3 New York: night
        {18.5f, false, 1.0f},   // 4 Venice Beach: golden hour and sunset
        {12.5f, true, 0.0f},    // 5 Skate Street: a covered street
        {13.5f, false, 0.8f},   // 6 Philadelphia: an overcast day
        {12.5f, true, 0.0f},    // 7 The Bullring: floodlit
        {19.5f, false, 0.4f},   // 8 Chopper Drop: grey dusk at sea
        {12.5f, true, 0.0f},    // 9 Skatepark Heaven: space, a time of day means little
        {13.0f, false, 1.0f},   // 10 Downhill Jam: hazy day
        {12.5f, true, 0.0f},    // 11 Skate Park (Vans)
        {12.5f, true, 0.0f},    // 12 Warehouse
    };
    if (level >= 0 && level < static_cast<int>(sizeof(table) / sizeof(table[0]))) {
        return table[level];
    }
    return {12.5f, true, 0.0f};   // the park editor's parks and anything else: no way to know
}

Scene evaluate(const State& st, int level, std::uint32_t clear_colour, std::uint32_t fog_colour, float fog_scale) {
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
    scene.clear = clear_colour & 0x00ffffffu;
    if (st.hour < 0.0f) {
        return scene;
    }
    const LevelInfo info = level_info(level);
    const Key target = at_hour(st.hour);
    const Key own = at_hour(info.own_hour);
    // how much of the curve a level takes: an indoor one shows half of it, and a level whose art already shows the hour (New York is night, Venice Beach golden hour) takes
    // less of it the nearer the hour is to its own, or its night would be darkened twice: nothing within the hour, the whole of it from four hours away
    const float already = smooth(hour_distance(st.hour, info.own_hour) / 4.0f);
    const float strength = (info.indoor ? 0.5f : 1.0f) * already;
    const auto absolute = [strength](float v) { return lerp(1.0f, v, strength); };
    const auto relative = [strength](float a, float b, float lo, float hi) { return lerp(1.0f, clampf(a / b, lo, hi), strength); };
    // The world's light is absolute: every level's painted vertex colours are a neutral mid grey whatever hour its art shows (W1), so the hour is in the textures, the sky and
    // the fog and the curve is the hour's own (a ratio to the level's hour would tint a night level's paint yellow at noon). The sky models are textures with the hour in them:
    // their brightness is the ratio to the level's own, their tint the hour's.
    const auto luma = [](const float c[3]) { return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]; };
    const float sky_level = clampf(luma(target.sky) / luma(own.sky), 0.15f, 1.6f);
    float sky_gain[3];
    for (int c = 0; c < 3; ++c) {
        look.grade[OT_HAL_ATMOSPHERE_WORLD][c] = absolute(target.world[c]);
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
    // the sky and fog colours: the level's own, graded like its sky models, and the further the clock is from the level's hour the more of the open air's own colours
    const float replace = info.sky_replace * 0.9f * smooth(hour_distance(st.hour, info.own_hour) / 5.0f);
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
        look.fog[3] = info.indoor ? 0.0f : clampf(target.haze - own.haze, 0.0f, 1.0f);
    }
    scene.clear = pack(clear);
    return scene;
}

}  // namespace opentony::runtime::atmosphere
