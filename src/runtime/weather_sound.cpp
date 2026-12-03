// The weather's sound (weather_sound.hpp): the loops, synthesized from a fixed seed, and the mix.
#include "weather_sound.hpp"

#include <algorithm>
#include <cmath>

namespace opentony::runtime::weather_sound {
namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kRate = static_cast<float>(kSampleRate);

// splitmix64: the loops' own numbers (never the game's)
struct Random {
    std::uint64_t s;
    explicit Random(std::uint64_t seed) : s(seed) {}
    std::uint64_t next() {
        std::uint64_t z = (s += 0x9e3779b97f4a7c15ull);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        return z ^ (z >> 31);
    }
    float unit() { return static_cast<float>(next() >> 40) / 16777216.0f; }           // 0..1
    float range(float a, float b) { return a + (b - a) * unit(); }
    float signed_unit() { return unit() * 2.0f - 1.0f; }
    float log_range(float a, float b) { return a * std::pow(b / a, unit()); }
};

// A state-variable filter (the topology-preserving form: stable while its frequency moves)
struct Svf {
    float ic1 = 0.0f, ic2 = 0.0f;
    float a1 = 0.0f, a2 = 0.0f, a3 = 0.0f, k = 1.0f;
    void set(float frequency, float q) {
        const float g = std::tan(kPi * std::clamp(frequency, 10.0f, kRate * 0.45f) / kRate);
        k = 1.0f / q;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
    // returns the low pass; `band` and `high` the others
    float tick(float v0, float* band = nullptr, float* high = nullptr) {
        const float v3 = v0 - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        if (band != nullptr) {
            *band = v1;
        }
        if (high != nullptr) {
            *high = v0 - k * v1 - v2;
        }
        return v2;
    }
};

// One channel of `n` frames of white noise (the loop's own: index k is the same sample each lap)
std::vector<float> noise(std::size_t n, Random& random) {
    std::vector<float> out(n);
    for (float& v : out) {
        v = random.signed_unit();
    }
    return out;
}

// A sine that makes a whole number of turns in the loop, so it joins itself
float turn(std::size_t k, std::size_t n, float cycles, float phase) {
    return std::sin(2.0f * kPi * cycles * static_cast<float>(k) / static_cast<float>(n) + phase);
}

// Adds a short sound `f(t)` (seconds from its start, `length` long) at frame `at`, wrapping round the loop's end, panned (0 left .. 1 right)
template <typename F>
void add_wrapped(std::vector<float>& left, std::vector<float>& right, std::size_t at, float length, float pan, F f) {
    const std::size_t n = left.size();
    const std::size_t frames = static_cast<std::size_t>(length * kRate);
    const float gl = std::cos(pan * kPi * 0.5f);
    const float gr = std::sin(pan * kPi * 0.5f);
    for (std::size_t k = 0; k < frames; ++k) {
        const float v = f(static_cast<float>(k) / kRate);
        const std::size_t i = (at + k) % n;
        left[i] += v * gl;
        right[i] += v * gr;
    }
}

// A drop: a decaying tone with a soft 0.4 ms attack (no click of its own). `glide` raises the pitch over the drop (a bubble's "plip").
float drop(float t, float frequency, float decay, float glide, float phase) {
    const float attack = std::min(1.0f, t / 0.0004f);
    const float f = frequency * (1.0f + glide * t / decay);
    return attack * std::exp(-t / decay) * std::sin(2.0f * kPi * f * t + phase);
}

// The two channels to 16-bit PCM at an RMS level, the gain held so the peak stays under 0.95
std::vector<std::int16_t> finish(const std::vector<float>& left, const std::vector<float>& right, float rms_target) {
    double sum = 0.0;
    float peak = 1e-9f;
    for (std::size_t k = 0; k < left.size(); ++k) {
        sum += static_cast<double>(left[k]) * left[k] + static_cast<double>(right[k]) * right[k];
        peak = std::max({peak, std::fabs(left[k]), std::fabs(right[k])});
    }
    const float rms = static_cast<float>(std::sqrt(sum / static_cast<double>(2 * std::max<std::size_t>(left.size(), 1))));
    float gain = rms > 0.0f ? rms_target / rms : 1.0f;
    gain = std::min(gain, 0.95f / peak);
    std::vector<std::int16_t> out(left.size() * 2);
    for (std::size_t k = 0; k < left.size(); ++k) {
        out[2 * k] = static_cast<std::int16_t>(std::lround(std::clamp(left[k] * gain, -1.0f, 1.0f) * 32767.0f));
        out[2 * k + 1] = static_cast<std::int16_t>(std::lround(std::clamp(right[k] * gain, -1.0f, 1.0f) * 32767.0f));
    }
    return out;
}

// Runs `tick(k)` round the loop twice and keeps the second lap: a filter's state at the end of the first lap is what it is at the start of the second, so the kept lap
// joins its own start (for a stable filter, to far below one step of 16 bits).
template <typename Tick>
void circular(std::size_t n, std::vector<float>& left, std::vector<float>& right, Tick tick) {
    for (std::size_t lap = 0; lap < 2; ++lap) {
        for (std::size_t k = 0; k < n; ++k) {
            float l = 0.0f, r = 0.0f;
            tick(k, l, r);
            if (lap == 1) {
                left[k] = l;
                right[k] = r;
            }
        }
    }
}

std::vector<std::int16_t> rain_hiss(std::size_t n) {
    Random random(0x5241494e48495353ull);   // "RAINHISS"
    const std::vector<float> wl = noise(n, random);
    const std::vector<float> wr = noise(n, random);
    std::vector<float> left(n), right(n);
    struct Channel {
        float b0 = 0, b1 = 0, b2 = 0;
        Svf high, low, body;
    } cl, cr;
    for (Channel* c : {&cl, &cr}) {
        c->high.set(420.0f, 0.707f);
        c->low.set(8500.0f, 0.707f);
        c->body.set(1800.0f, 0.6f);
    }
    auto pink = [](Channel& c, float w) {   // Paul Kellet's economy pink filter
        c.b0 = 0.99765f * c.b0 + w * 0.0990460f;
        c.b1 = 0.96300f * c.b1 + w * 0.2965164f;
        c.b2 = 0.57000f * c.b2 + w * 1.0526913f;
        return c.b0 + c.b1 + c.b2 + w * 0.1848f;
    };
    circular(n, left, right, [&](std::size_t k, float& l, float& r) {
        // a little of each side in the other: wide, not two unrelated noises
        const float a = wl[k] * 0.85f + wr[k] * 0.15f;
        const float b = wr[k] * 0.85f + wl[k] * 0.15f;
        const float swell = 1.0f + 0.07f * turn(k, n, 3.0f, 0.4f) + 0.05f * turn(k, n, 7.0f, 2.1f) + 0.03f * turn(k, n, 13.0f, 5.0f);
        float hl = 0.0f, hr = 0.0f;
        cl.high.tick(pink(cl, a), nullptr, &hl);
        cr.high.tick(pink(cr, b), nullptr, &hr);
        float bl = 0.0f, br = 0.0f;
        cl.body.tick(hl, &bl);
        cr.body.tick(hr, &br);
        l = cl.low.tick(hl + 0.6f * bl) * swell;
        r = cr.low.tick(hr + 0.6f * br) * swell;
    });
    return finish(left, right, 0.11f);
}

std::vector<std::int16_t> rain_patter(std::size_t n) {
    Random random(0x5041545445520001ull);
    std::vector<float> left(n, 0.0f), right(n, 0.0f);
    const float seconds = static_cast<float>(n) / kRate;
    // the many small drops near you: short bright ticks
    const int small = static_cast<int>(seconds * 150.0f);
    for (int d = 0; d < small; ++d) {
        const std::size_t at = static_cast<std::size_t>(random.unit() * static_cast<float>(n)) % n;
        const float frequency = random.log_range(1600.0f, 6500.0f);
        const float decay = random.range(0.0015f, 0.006f);
        const float u = random.unit();
        const float amplitude = 0.08f + 0.9f * u * u * u;
        const float phase = random.range(0.0f, 2.0f * kPi);
        const float pan = random.range(0.05f, 0.95f);
        add_wrapped(left, right, at, decay * 7.0f, pan, [=](float t) { return amplitude * drop(t, frequency, decay, 0.0f, phase); });
    }
    // fewer, larger ones: a lower "plip" that rises a little
    const int large = static_cast<int>(seconds * 5.0f);
    for (int d = 0; d < large; ++d) {
        const std::size_t at = static_cast<std::size_t>(random.unit() * static_cast<float>(n)) % n;
        const float frequency = random.log_range(650.0f, 1700.0f);
        const float decay = random.range(0.010f, 0.024f);
        const float amplitude = random.range(0.3f, 0.75f);
        const float phase = random.range(0.0f, 2.0f * kPi);
        const float pan = random.range(0.1f, 0.9f);
        add_wrapped(left, right, at, decay * 6.0f, pan, [=](float t) { return amplitude * drop(t, frequency, decay, 0.6f, phase); });
    }
    return finish(left, right, 0.075f);
}

std::vector<std::int16_t> rain_roof(std::size_t n) {
    Random random(0x524f4f4652414e31ull);
    const std::vector<float> wl = noise(n, random);
    const std::vector<float> wr = noise(n, random);
    std::vector<float> left(n), right(n);
    Svf l1, l2, r1, r2, lb, rb;
    l1.set(420.0f, 0.707f);
    l2.set(420.0f, 0.707f);
    r1.set(420.0f, 0.707f);
    r2.set(420.0f, 0.707f);
    lb.set(130.0f, 1.4f);
    rb.set(130.0f, 1.4f);
    // the rumble of the rain on the roof, heard through it
    circular(n, left, right, [&](std::size_t k, float& l, float& r) {
        const float a = wl[k] * 0.8f + wr[k] * 0.2f;
        const float b = wr[k] * 0.8f + wl[k] * 0.2f;
        const float swell = 1.0f + 0.10f * turn(k, n, 2.0f, 1.0f) + 0.06f * turn(k, n, 5.0f, 3.3f);
        float band_l = 0.0f, band_r = 0.0f;
        lb.tick(a, &band_l);
        rb.tick(b, &band_r);
        l = (l2.tick(l1.tick(a)) + 0.25f * band_l) * swell;
        r = (r2.tick(r1.tick(b)) + 0.25f * band_r) * swell;
    });
    float rumble = 0.0f;
    for (std::size_t k = 0; k < n; ++k) {
        rumble = std::max({rumble, std::fabs(left[k]), std::fabs(right[k])});
    }
    const float scale = rumble > 0.0f ? 0.55f / rumble : 1.0f;
    for (std::size_t k = 0; k < n; ++k) {
        left[k] *= scale;
        right[k] *= scale;
    }
    const float seconds = static_cast<float>(n) / kRate;
    // the drops on the roof above: dull thumps
    const int thumps = static_cast<int>(seconds * 70.0f);
    for (int d = 0; d < thumps; ++d) {
        const std::size_t at = static_cast<std::size_t>(random.unit() * static_cast<float>(n)) % n;
        const float frequency = random.log_range(110.0f, 420.0f);
        const float decay = random.range(0.008f, 0.022f);
        const float u = random.unit();
        const float amplitude = 0.1f + 0.5f * u * u;
        const float phase = random.range(0.0f, 2.0f * kPi);
        const float pan = random.range(0.15f, 0.85f);
        add_wrapped(left, right, at, decay * 6.0f, pan, [=](float t) { return amplitude * drop(t, frequency, decay, -0.15f, phase); });
    }
    // a drip from an edge now and then, off to one side
    float at_seconds = random.range(0.2f, 0.8f);
    while (at_seconds < seconds - 0.05f) {
        const std::size_t at = static_cast<std::size_t>(at_seconds * kRate) % n;
        const float frequency = random.log_range(850.0f, 1250.0f);
        const float amplitude = random.range(0.25f, 0.45f);
        const float phase = random.range(0.0f, 2.0f * kPi);
        add_wrapped(left, right, at, 0.12f, 0.22f, [=](float t) { return amplitude * drop(t, frequency, 0.022f, 0.9f, phase); });
        at_seconds += random.range(0.9f, 2.1f);
    }
    return finish(left, right, 0.10f);
}

std::vector<std::int16_t> wind(std::size_t n) {
    Random random(0x57494e4447555354ull);   // "WINDGUST"
    const std::vector<float> wl = noise(n, random);
    const std::vector<float> wr = noise(n, random);
    std::vector<float> left(n), right(n);
    Svf bl, br, ll, lr;
    ll.set(380.0f, 0.6f);
    lr.set(380.0f, 0.6f);
    const std::size_t lag = static_cast<std::size_t>(0.45f * kRate);   // the right side's gusts arrive a little later: it moves
    auto gust = [n](std::size_t k) {
        const float g = 0.55f + 0.24f * turn(k, n, 2.0f, 0.3f) + 0.15f * turn(k, n, 5.0f, 1.7f) + 0.08f * turn(k, n, 11.0f, 4.1f) + 0.04f * turn(k, n, 23.0f, 2.2f);
        return std::max(0.12f, g);
    };
    circular(n, left, right, [&](std::size_t k, float& l, float& r) {
        const float gl = gust(k);
        const float gr = gust((k + n - lag) % n);
        if ((k & 15u) == 0) {   // the whistle's pitch rises with the gust
            bl.set(230.0f * std::pow(2.0f, 1.6f * (gl - 0.3f)), 2.2f);
            br.set(240.0f * std::pow(2.0f, 1.6f * (gr - 0.3f)), 2.2f);
        }
        float band_l = 0.0f, band_r = 0.0f;
        bl.tick(wl[k], &band_l);
        br.tick(wr[k], &band_r);
        l = (1.3f * band_l + 0.7f * ll.tick(wl[k])) * gl * gl;
        r = (1.3f * band_r + 0.7f * lr.tick(wr[k])) * gr * gr;
    });
    return finish(left, right, 0.10f);
}

std::vector<std::int16_t> crickets(std::size_t n) {
    Random random(0x435249434b455453ull);   // "CRICKETS"
    std::vector<float> left(n, 0.0f), right(n, 0.0f);
    const float seconds = static_cast<float>(n) / kRate;
    struct Cricket {
        float carrier, pulses, spacing, period, amplitude, pan;
    };
    const Cricket each[] = {
        {4650.0f, 4.0f, 0.021f, 0.78f, 0.55f, 0.30f},
        {4180.0f, 3.0f, 0.026f, 1.07f, 0.35f, 0.78f},
    };
    for (const Cricket& c : each) {
        float t = random.range(0.0f, 1.5f);
        while (t < seconds - 0.2f) {
            // a song of a few seconds, then a rest
            const float song = random.range(2.5f, 5.5f);
            const float song_end = std::min(t + song, seconds - 0.2f);
            while (t < song_end) {
                for (int p = 0; p < static_cast<int>(c.pulses); ++p) {
                    const std::size_t at = static_cast<std::size_t>((t + c.spacing * static_cast<float>(p)) * kRate) % n;
                    const float carrier = c.carrier * random.range(0.995f, 1.005f);
                    const float amplitude = c.amplitude * random.range(0.8f, 1.0f);
                    add_wrapped(left, right, at, 0.011f, c.pan, [=](float s) {
                        const float envelope = std::sin(kPi * s / 0.011f);
                        return amplitude * envelope * envelope * std::sin(2.0f * kPi * carrier * s);
                    });
                }
                t += c.period * random.range(0.95f, 1.05f);
            }
            t += random.range(1.5f, 4.0f);
        }
    }
    // a peak level, not an RMS one: the loop is mostly silence
    float peak = 1e-9f;
    for (std::size_t k = 0; k < n; ++k) {
        peak = std::max({peak, std::fabs(left[k]), std::fabs(right[k])});
    }
    std::vector<std::int16_t> out(n * 2);
    const float gain = 0.5f / peak;
    for (std::size_t k = 0; k < n; ++k) {
        out[2 * k] = static_cast<std::int16_t>(std::lround(left[k] * gain * 32767.0f));
        out[2 * k + 1] = static_cast<std::int16_t>(std::lround(right[k] * gain * 32767.0f));
    }
    return out;
}

float smooth_between(float edge0, float edge1, float x) {
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

}  // namespace

const char* loop_name(int loop) {
    static const char* const names[kLoopCount] = {"rain hiss", "rain patter", "rain on the roof", "wind", "crickets"};
    return loop >= 0 && loop < kLoopCount ? names[loop] : "?";
}

float loop_seconds(int loop) {
    // different lengths: the layers that play together line up again only after minutes
    static const float seconds[kLoopCount] = {7.3f, 11.1f, 9.4f, 23.0f, 16.6f};
    return loop >= 0 && loop < kLoopCount ? seconds[loop] : 0.0f;
}

std::vector<std::int16_t> make_loop(int loop) {
    const std::size_t n = static_cast<std::size_t>(loop_seconds(loop) * kRate);
    switch (loop) {
    case kRainHiss:
        return rain_hiss(n);
    case kRainPatter:
        return rain_patter(n);
    case kRainRoof:
        return rain_roof(n);
    case kWind:
        return wind(n);
    case kCrickets:
        return crickets(n);
    default:
        return {};
    }
}

bool audible(const atmosphere::State& state) {
    return state.on && state.sound > 0.0f && (state.weather != atmosphere::kClear || state.crickets);
}

Mix mix(const atmosphere::State& state, int level, float open, int effects_level) {
    Mix m;
    m.in_level = true;
    m.audible = audible(state);
    m.effects = std::clamp(static_cast<float>(effects_level) / 12.0f, 0.0f, 1.0f);
    if (!state.on || level < 0 || level > 12 || level == 9) {   // Skatepark Heaven is space: nothing to hear
        return m;
    }
    const bool indoor = atmosphere::level_info(level).indoor;
    open = indoor ? 0.0f : std::clamp(open, 0.0f, 1.0f);
    const float i = std::clamp(state.intensity, 0.0f, 1.0f);
    const float master = std::clamp(state.sound, 0.0f, 1.0f);
    const int falls = atmosphere::weather_look(state).precipitation;   // 1 rain, 2 snow
    if (falls == 1) {
        const float loud = 0.35f + 0.65f * i;
        m.gain[kRainHiss] = loud * (0.45f + 0.55f * i) * open;
        m.gain[kRainPatter] = loud * (0.9f - 0.25f * i) * open;
        m.gain[kRainRoof] = loud * 0.85f * (1.0f - open) * (indoor ? 0.75f : 1.0f);
    }
    // the wind: some with any weather, more with the wind the player set and with the rain or snow's strength
    static const float base[atmosphere::kWeatherCount] = {0.0f, 0.22f, 0.28f, 0.36f, 0.0f};   // (Sunny: calm, like a clear day)
    const int weather = std::clamp(state.weather, 0, atmosphere::kWeatherCount - 1);
    float w = base[weather] + 0.55f * std::fabs(state.wind);
    if (falls == 1) {
        w += 0.12f * i;
    } else if (falls == 2) {
        w += 0.2f * i;
    }
    w = std::min(w, 1.0f) * 0.8f;
    w *= indoor ? 0.3f : 0.45f + 0.55f * open;
    m.gain[kWind] = w;
    m.rate[kWind] = falls == 2 ? 0.72f : 1.0f;   // snow: lower and muffled
    // a clear night in an open level: crickets (not at sea: Chopper Drop)
    if (state.crickets && (weather == atmosphere::kClear || weather == atmosphere::kSunny) && !indoor && level != 8) {
        const float hour = state.hour >= 0.0f ? state.hour : atmosphere::level_info(level).own_hour;
        const float night = smooth_between(2.0f, -10.0f, atmosphere::sky_bodies(hour, level).sun_elevation);
        m.gain[kCrickets] = 0.2f * night * (0.3f + 0.7f * open);
    }
    for (float& g : m.gain) {
        g *= master;
    }
    return m;
}

}  // namespace opentony::runtime::weather_sound
