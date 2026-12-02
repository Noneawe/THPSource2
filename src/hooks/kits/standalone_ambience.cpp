// The weather's sound of a standalone program (docs/plans weather.md, W7): the loops of runtime/weather_sound.* played on the HAL audio service, as the draw path's mix
// asks once a scene (draw_kit.cpp, ambience_scene). Host-side: no game word is read or written here, the game's own voices are untouched (these are voices of their own,
// outside the 128 slots), and with the atmosphere off nothing calls this.
//
// The loops are made on a thread of their own the first time the atmosphere could make a sound (before the level, on its loading screen) and kept for the run. Each layer's gain moves toward
// the mix's over 0.8 s (0.15 s out of a level), so walking under a roof crossfades the rain and the menus fade it out; a layer silent for 3 s stops its voice. The game's
// pause menu pauses every voice where it is. The loudness: the mix's gain times the square of the game's effects level (Options > Sound), in millibels for the HAL.
//
// Each voice's start and stop is a line on stderr ("ambience: ..."). OT_AMBIENCE_DUMP=<folder> writes the loops as WAV files there, to listen to or to look at the seam.
#include "kit_bridge.hpp"

#include "audio.h"
#include "../../runtime/draw_kit.hpp"
#include "../../runtime/weather_sound.hpp"

#include "../../platform/path_separator.h"

#ifdef _WIN32
#include <windows.h>
#else
#include "win32_posix.h"
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

namespace opentony::kitdll {

const OtHalAudioBackend* standalone_audio_backend();   // standalone_audio.cpp

namespace {

namespace ws = runtime::weather_sound;

struct Layer {
    OtHalHandle sound = 0;
    OtHalHandle voice = 0;
    float gain = 0.0f;
    float rate = 1.0f;
    std::int32_t sent_mb = 1;   // not a value the HAL takes: the first update always goes
    std::uint32_t sent_frequency = 0;
    float silent = 0.0f;        // seconds at no gain: the voice stops after kHold (walking in and out under a roof's edge does not restart it)
};
constexpr float kHold = 3.0f;
Layer g_layers[ws::kLoopCount];
// the loops are made on a thread of their own (about 0.15 s of work) as soon as the atmosphere could make a sound, so a level's first frames never wait for them
std::atomic<int> g_build{0};   // 0 not started, 1 making, 2 made
std::vector<std::int16_t> g_pcm[ws::kLoopCount];
unsigned long g_build_ms = 0;
bool g_made = false;
bool g_paused = false;
std::uint64_t g_last = 0;

void write_wav(const std::string& path, const std::vector<std::int16_t>& pcm) {
    FILE* file = std::fopen(path.c_str(), "wb");
    if (file == nullptr) {
        return;
    }
    const std::uint32_t data = static_cast<std::uint32_t>(pcm.size() * 2);
    const std::uint32_t rate = ws::kSampleRate;
    auto u32 = [file](std::uint32_t v) { std::fwrite(&v, 4, 1, file); };
    auto u16 = [file](std::uint16_t v) { std::fwrite(&v, 2, 1, file); };
    std::fwrite("RIFF", 1, 4, file);
    u32(36 + data);
    std::fwrite("WAVEfmt ", 1, 8, file);
    u32(16);
    u16(1);
    u16(2);
    u32(rate);
    u32(rate * 4);
    u16(4);
    u16(16);
    std::fwrite("data", 1, 4, file);
    u32(data);
    std::fwrite(pcm.data(), 2, pcm.size(), file);
    std::fclose(file);
}

void build_loops() {
    const DWORD start = GetTickCount();
    for (int k = 0; k < ws::kLoopCount; ++k) {
        g_pcm[k] = ws::make_loop(k);
    }
    g_build_ms = static_cast<unsigned long>(GetTickCount() - start);
    g_build.store(2);
}

// on the game thread once the loops are made: the HAL's sounds (copies), then the loops' memory is let go
void make_sounds(const OtHalAudioBackend* audio) {
    g_made = true;
    const char* dump = std::getenv("OT_AMBIENCE_DUMP");
    std::size_t bytes = 0;
    for (int k = 0; k < ws::kLoopCount; ++k) {
        const std::vector<std::int16_t>& pcm = g_pcm[k];
        if (dump != nullptr && *dump != '\0') {
            std::string name = ws::loop_name(k);
            std::replace(name.begin(), name.end(), ' ', '_');
            write_wav(std::string(dump) + OT_PATH_SEPARATOR + name + ".wav", pcm);
        }
        OtHalSoundDesc desc{};
        desc.format.sample_rate = ws::kSampleRate;
        desc.format.channels = 2;
        desc.format.bits_per_sample = 16;
        desc.data = pcm.data();
        desc.size = static_cast<std::uint32_t>(pcm.size() * 2);
        g_layers[k].sound = audio->sound_create(&desc);
        bytes += desc.size;
        std::vector<std::int16_t>().swap(g_pcm[k]);
    }
    std::fprintf(stderr, "ambience: %d loops made (%.1f MB) in %lu ms on their own thread\n", static_cast<int>(ws::kLoopCount), static_cast<double>(bytes) / 1048576.0, g_build_ms);
}

std::int32_t millibels(float amplitude) {
    if (amplitude <= 0.0001f) {
        return OT_HAL_VOLUME_SILENT;
    }
    return std::clamp(static_cast<std::int32_t>(std::lround(2000.0f * std::log10(amplitude))), OT_HAL_VOLUME_SILENT, 0);
}

void take(const ws::Mix* mix) {
    const OtHalAudioBackend* audio = standalone_audio_backend();
    if (audio == nullptr || mix == nullptr) {
        return;
    }
    const std::uint64_t now = standalone_clock_micros();
    const float dt = g_last != 0 && now > g_last ? std::min(static_cast<float>(now - g_last) / 1.0e6f, 0.25f) : 0.0f;
    g_last = now;
    if (!g_made) {
        if (g_build.load() == 0 && mix->audible) {
            g_build.store(1);
            std::thread(build_loops).detach();
        }
        if (g_build.load() != 2) {
            return;
        }
        make_sounds(audio);
    }
    // the pause menu holds every voice where it is (and nothing moves while it is up)
    const bool paused = mix->in_level && mix->paused;
    if (paused != g_paused) {
        g_paused = paused;
        std::fprintf(stderr, "ambience: %s\n", paused ? "paused" : "resumed");
        for (Layer& layer : g_layers) {
            if (layer.voice != 0) {
                audio->voice_pause(layer.voice, paused ? 1 : 0);
            }
        }
    }
    if (paused) {
        return;
    }
    // OT_AMBIENCE_LOG=1: each layer's level once a second of the clock (mB, "-" when it has no voice)
    static const bool chatty = std::getenv("OT_AMBIENCE_LOG") != nullptr;
    static std::uint64_t next_line = 0;
    if (chatty && now >= next_line) {
        next_line = now + 1000000u;
        std::fprintf(stderr, "ambience: %s effects %.2f", mix->in_level ? "level" : "out", static_cast<double>(mix->effects));
        for (int k = 0; k < ws::kLoopCount; ++k) {
            if (g_layers[k].voice != 0) {
                std::fprintf(stderr, ", %s %d", ws::loop_name(k), static_cast<int>(g_layers[k].sent_mb));
            } else {
                std::fprintf(stderr, ", %s -", ws::loop_name(k));
            }
        }
        std::fprintf(stderr, " (wanted");
        for (int k = 0; k < ws::kLoopCount; ++k) {
            std::fprintf(stderr, " %.2f", static_cast<double>(mix->gain[k]));
        }
        std::fprintf(stderr, ")\n");
    }
    const float follow = 1.0f - std::exp(-dt / (mix->in_level ? 0.8f : 0.15f));
    const float level = mix->effects * mix->effects;
    for (int k = 0; k < ws::kLoopCount; ++k) {
        Layer& layer = g_layers[k];
        const float target = mix->in_level ? mix->gain[k] * level : 0.0f;
        layer.gain += (target - layer.gain) * follow;
        layer.rate += (mix->rate[k] - layer.rate) * follow;
        if (target <= 0.0f && layer.gain < 0.002f) {
            layer.gain = 0.0f;
        }
        const std::int32_t mb = millibels(layer.gain);
        const std::uint32_t frequency = std::fabs(layer.rate - 1.0f) < 0.002f ? 0u : static_cast<std::uint32_t>(std::lround(layer.rate * static_cast<float>(ws::kSampleRate)));
        if (layer.sound == 0) {
            continue;
        }
        if (layer.voice == 0) {
            if (mb > OT_HAL_VOLUME_SILENT) {
                OtHalVoiceParams params{};
                params.volume_mb = mb;
                params.frequency = frequency;
                params.flags = OT_HAL_VOICE_LOOP;
                layer.voice = audio->voice_play(layer.sound, &params, 0);
                layer.sent_mb = mb;
                layer.sent_frequency = frequency;
                std::fprintf(stderr, "ambience: %s started (voice %u, %d mB)\n", ws::loop_name(k), static_cast<unsigned>(layer.voice), static_cast<int>(mb));
            }
        } else if (layer.gain <= 0.0f && (layer.silent += dt) >= kHold) {
            audio->voice_stop(layer.voice);
            std::fprintf(stderr, "ambience: %s stopped\n", ws::loop_name(k));
            layer.voice = 0;
            layer.silent = 0.0f;
        } else if (layer.gain > 0.0f) {
            layer.silent = 0.0f;
        }
        if (layer.voice != 0 && (std::abs(mb - layer.sent_mb) >= 5 || frequency != layer.sent_frequency)) {
            OtHalVoiceParams params{};
            params.volume_mb = mb;
            params.frequency = frequency;
            params.flags = OT_HAL_VOICE_LOOP;
            audio->voice_update(layer.voice, &params);
            layer.sent_mb = mb;
            layer.sent_frequency = frequency;
        }
    }
}

}  // namespace

// standalone_audio.cpp calls this when the program hands it a real audio service: from then on the draw path's mix (with the atmosphere on) is played
void register_ambience() { runtime::drawkit::set_ambience(&take); }

}  // namespace opentony::kitdll
