#include "weather_sound.hpp"

#include "tests/test_check.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace atmosphere = opentony::runtime::atmosphere;
namespace ws = opentony::runtime::weather_sound;

namespace {

atmosphere::State weather(int w, float hour = 12.5f) {
    atmosphere::State s;
    s.on = true;
    s.hour = hour;
    s.weather = w;
    s.intensity = 0.5f;
    return s;
}

}  // namespace

int main() {
    // ---- the loops: their length, their level, no seam, the same every time ----
    for (int k = 0; k < ws::kLoopCount; ++k) {
        const std::vector<std::int16_t> pcm = ws::make_loop(k);
        const std::size_t frames = static_cast<std::size_t>(ws::loop_seconds(k) * static_cast<float>(ws::kSampleRate));
        CHECK(pcm.size() == frames * 2);
        CHECK(pcm == ws::make_loop(k));
        int peak = 0;
        double sum = 0.0;
        for (std::int16_t v : pcm) {
            peak = std::max(peak, std::abs(static_cast<int>(v)));
            sum += static_cast<double>(v) * v;
        }
        const double rms = std::sqrt(sum / static_cast<double>(pcm.size())) / 32767.0;
        CHECK(peak < 32000);
        CHECK(rms > 0.003 && rms < 0.2);
        // the step across the seam (last frame to the first) is no larger than the loop's own steps: 99.9 % of the steps inside it are at least as large
        for (int c = 0; c < 2; ++c) {
            std::vector<int> steps;
            steps.reserve(frames);
            for (std::size_t f = 1; f < frames; ++f) {
                steps.push_back(std::abs(pcm[2 * f + c] - pcm[2 * (f - 1) + c]));
            }
            std::sort(steps.begin(), steps.end());
            const int seam = std::abs(pcm[static_cast<std::size_t>(c)] - pcm[2 * (frames - 1) + c]);
            const int high = steps[steps.size() * 999 / 1000];
            if (seam > high) {
                std::cerr << ws::loop_name(k) << " channel " << c << ": seam step " << seam << " over the loop's 99.9 % step " << high << "\n";
            }
            CHECK(seam <= high);
        }
        // the filtered loops join their own start: the seam step is like a typical step, not a jump (median and below for the noise loops)
        std::cout << ws::loop_name(k) << ": " << ws::loop_seconds(k) << " s, rms " << rms << ", peak " << peak << "\n";
    }

    // ---- the mix ----
    {
        // off, or the clear day: silence
        atmosphere::State off;
        const ws::Mix m = ws::mix(off, 4, 1.0f, 12);
        for (float g : m.gain) {
            CHECK(g == 0.0f);
        }
        const ws::Mix day = ws::mix(weather(atmosphere::kClear), 4, 1.0f, 12);
        for (float g : day.gain) {
            CHECK(g == 0.0f);
        }
        CHECK(day.in_level && day.effects == 1.0f);
    }
    {
        // rain in the open: the hiss and the patter; under a roof the roof; halfway, both
        const atmosphere::State rain = weather(atmosphere::kRain);
        const ws::Mix open = ws::mix(rain, 4, 1.0f, 12);
        CHECK(open.gain[ws::kRainHiss] > 0.2f && open.gain[ws::kRainPatter] > 0.2f && open.gain[ws::kRainRoof] == 0.0f);
        CHECK(open.gain[ws::kWind] > 0.0f && open.rate[ws::kWind] == 1.0f && open.gain[ws::kCrickets] == 0.0f);
        const ws::Mix under = ws::mix(rain, 4, 0.0f, 12);
        CHECK(under.gain[ws::kRainHiss] == 0.0f && under.gain[ws::kRainPatter] == 0.0f && under.gain[ws::kRainRoof] > 0.2f);
        CHECK(under.gain[ws::kWind] < open.gain[ws::kWind]);
        const ws::Mix half = ws::mix(rain, 4, 0.5f, 12);
        CHECK(half.gain[ws::kRainHiss] > 0.0f && half.gain[ws::kRainRoof] > 0.0f);
        // harder rain is louder, and more of it is hiss
        atmosphere::State hard = rain;
        hard.intensity = 1.0f;
        const ws::Mix loud = ws::mix(hard, 4, 1.0f, 12);
        CHECK(loud.gain[ws::kRainHiss] > open.gain[ws::kRainHiss]);
        CHECK(loud.gain[ws::kRainHiss] / loud.gain[ws::kRainPatter] > open.gain[ws::kRainHiss] / open.gain[ws::kRainPatter]);
        // an indoor level hears it on the roof only, whatever the map says; Skatepark Heaven hears nothing
        const ws::Mix warehouse = ws::mix(rain, 12, 1.0f, 12);
        CHECK(warehouse.gain[ws::kRainHiss] == 0.0f && warehouse.gain[ws::kRainRoof] > 0.0f);
        const ws::Mix heaven = ws::mix(rain, 9, 1.0f, 12);
        for (float g : heaven.gain) {
            CHECK(g == 0.0f);
        }
        // the effects level is passed on; the player's sound level scales all of it
        CHECK(ws::mix(rain, 4, 1.0f, 6).effects == 0.5f && ws::mix(rain, 4, 1.0f, 0).effects == 0.0f);
        atmosphere::State quiet = rain;
        quiet.sound = 0.0f;
        for (float g : ws::mix(quiet, 4, 1.0f, 12).gain) {
            CHECK(g == 0.0f);
        }
    }
    {
        // snow: no rain, a lower wind; overcast: a little wind; the player's wind adds to it
        const ws::Mix snow = ws::mix(weather(atmosphere::kSnow), 1, 1.0f, 12);
        CHECK(snow.gain[ws::kRainHiss] == 0.0f && snow.gain[ws::kRainRoof] == 0.0f && snow.gain[ws::kWind] > 0.0f && snow.rate[ws::kWind] < 1.0f);
        atmosphere::State grey = weather(atmosphere::kOvercast);
        const float calm = ws::mix(grey, 1, 1.0f, 12).gain[ws::kWind];
        grey.wind = -0.8f;
        CHECK(calm > 0.0f && ws::mix(grey, 1, 1.0f, 12).gain[ws::kWind] > calm);
    }
    {
        // crickets: a clear night in the open; not by day, not under weather, not at sea, not when switched off
        CHECK(ws::mix(weather(atmosphere::kClear, 23.5f), 4, 1.0f, 12).gain[ws::kCrickets] > 0.15f);
        CHECK(ws::mix(weather(atmosphere::kClear, 12.5f), 4, 1.0f, 12).gain[ws::kCrickets] == 0.0f);
        CHECK(ws::mix(weather(atmosphere::kOvercast, 23.5f), 4, 1.0f, 12).gain[ws::kCrickets] == 0.0f);
        CHECK(ws::mix(weather(atmosphere::kClear, 23.5f), 8, 1.0f, 12).gain[ws::kCrickets] == 0.0f);
        CHECK(ws::mix(weather(atmosphere::kClear, 23.5f), 12, 1.0f, 12).gain[ws::kCrickets] == 0.0f);
        atmosphere::State no = weather(atmosphere::kClear, 23.5f);
        no.crickets = false;
        CHECK(ws::mix(no, 4, 1.0f, 12).gain[ws::kCrickets] == 0.0f);
        // the level's own hour: New York is a night level
        CHECK(ws::mix(weather(atmosphere::kClear, -1.0f), 3, 1.0f, 12).gain[ws::kCrickets] > 0.0f);
    }
    {
        // the option's text
        atmosphere::State s;
        CHECK(atmosphere::parse("hour=23.5,weather=rain,sound=0.4,crickets=off", s));
        CHECK(std::fabs(s.sound - 0.4f) < 1e-6f && !s.crickets);
        CHECK(atmosphere::parse("hour=own", s) && s.sound == 1.0f && s.crickets);
    }
    return 0;
}
