#include "atmosphere.hpp"

#include "tests/test_check.hpp"

#include <cmath>
#include <iostream>

int main() {
    namespace atmo = opentony::runtime::atmosphere;

    // OT_ATMOSPHERE
    atmo::State s;
    CHECK(!atmo::parse(nullptr, s));
    CHECK(!atmo::parse("", s));
    CHECK(!atmo::parse("nonsense", s));
    CHECK(!atmo::parse("hour=banana", s));
    CHECK(atmo::parse("hour=19.5,weather=rain,intensity=0.25,wind=-0.5", s));
    CHECK(s.on && s.hour == 19.5f && s.weather == atmo::kRain && s.intensity == 0.25f && s.wind == -0.5f);
    CHECK(atmo::parse("hour=own", s) && s.on && s.hour < 0.0f && s.weather == atmo::kClear);
    CHECK(atmo::parse("hour=25", s) && s.hour == 1.0f);   // the day wraps
    CHECK(atmo::parse("weather=snow,passing=frozen", s) && s.weather == atmo::kSnow && s.hour < 0.0f);

    // the setters wrap, clamp and count
    atmo::state() = atmo::State{};
    const std::uint32_t before = atmo::state().revision;
    atmo::set_hour(23.75f);
    atmo::step_hour(1.0f);
    CHECK(std::fabs(atmo::state().hour - 0.75f) < 1e-5f);
    atmo::step_hour(-1.0f);
    CHECK(std::fabs(atmo::state().hour - 23.75f) < 1e-5f);
    atmo::cycle_weather();
    CHECK(atmo::state().weather == atmo::kOvercast);
    atmo::set_weather(99);
    CHECK(atmo::state().weather == atmo::kClear);
    CHECK(atmo::state().revision == before + 5);

    // the level's own time is the identity: every grade of every level, whatever the colours; noon (the key that is one) leaves the world's light alone on every level
    for (int level = 0; level <= 13; ++level) {
        atmo::State own;
        own.on = true;
        own.hour = -1.0f;
        const auto scene = atmo::evaluate(own, level, 0x00564152, 0x0063435b, 0.5f);
        CHECK(scene.clear == 0x00564152u);
        for (int c = 0; c < 3; ++c) {
            CHECK(scene.look.grade[c][0] == 1.0f && scene.look.grade[c][1] == 1.0f && scene.look.grade[c][2] == 1.0f && scene.look.grade[c][3] == 1.0f);
            CHECK(scene.look.tone[c][0] == 1.0f && scene.look.tone[c][1] == 0.0f);
        }
        CHECK(scene.look.fog[3] == 0.0f);
        atmo::State noon_state;
        noon_state.on = true;
        noon_state.hour = 12.5f;
        const auto noon_scene = atmo::evaluate(noon_state, level, 0x00564152, 0x0063435b, 0.5f);
        for (int k = 0; k < 4; ++k) {
            CHECK(std::fabs(noon_scene.look.grade[OT_HAL_ATMOSPHERE_WORLD][k] - 1.0f) < 1e-5f);
        }
        CHECK(std::fabs(noon_scene.look.tone[OT_HAL_ATMOSPHERE_WORLD][0] - 1.0f) < 1e-5f && noon_scene.look.tone[OT_HAL_ATMOSPHERE_WORLD][1] == 0.0f);
    }

    // night in the open is darker, bluer, thicker in the air than noon; the skater is lit less harshly than the world and keeps a floor
    atmo::State noon, night;
    noon.on = night.on = true;
    noon.hour = 12.5f;
    night.hour = 23.5f;
    const auto venice_noon = atmo::evaluate(noon, 4, 0x00c3d6dc, 0x00c3d6dc, 0.5f);
    const auto venice_night = atmo::evaluate(night, 4, 0x00c3d6dc, 0x00c3d6dc, 0.5f);
    CHECK(venice_noon.clear == 0x00c3d6dcu);   // Venice's art is a day: midday is its own picture
    CHECK(venice_night.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] < 0.5f);
    CHECK(venice_night.look.grade[OT_HAL_ATMOSPHERE_WORLD][2] > venice_night.look.grade[OT_HAL_ATMOSPHERE_WORLD][0]);
    CHECK(venice_night.look.grade[OT_HAL_ATMOSPHERE_WORLD][3] > 1.2f);
    CHECK(venice_night.look.grade[OT_HAL_ATMOSPHERE_SKATER][0] > venice_night.look.grade[OT_HAL_ATMOSPHERE_WORLD][0]);
    CHECK(venice_night.look.tone[OT_HAL_ATMOSPHERE_SKATER][1] > 0.05f);
    CHECK(venice_night.look.fog[3] > 0.15f);
    CHECK(((venice_night.clear >> 16) & 0xff) < 0x40);   // a night sky, not Venice's pale one

    // indoors takes half the curve, keeps its clear colour and has no haze; a level without fog gets none
    const auto warehouse_night = atmo::evaluate(night, 12, 0x00000000, 0x80000000, 0.5f);
    CHECK(warehouse_night.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] > venice_night.look.grade[OT_HAL_ATMOSPHERE_WORLD][0]);
    CHECK(warehouse_night.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] < 1.0f);
    CHECK(warehouse_night.clear == 0u);
    CHECK(warehouse_night.look.fog[3] == 0.0f);
    const auto chopper = atmo::evaluate(night, 8, 0x00000000, 0x80000000, 0.5f);
    CHECK(chopper.look.fog[3] == 0.0f);

    // New York is a night: noon brightens it, and brings the day's sky and fog
    const auto ny_noon = atmo::evaluate(noon, 3, 0x00000919, 0x00000919, 0.5f);
    CHECK(std::fabs(ny_noon.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] - 1.0f) < 1e-5f);   // its paint is neutral: the night is in its sky, fog and textures
    CHECK(((ny_noon.clear >> 16) & 0xff) > 0x30 && (ny_noon.clear & 0xff) > 0xa0);
    CHECK(ny_noon.look.fog[3] == 0.0f);   // the level's own haze is the night's: never more fog than the level has, and noon has none

    // a level whose art already shows the hour is not darkened twice: New York at night is its own picture (within a colour step), a few hours either way takes part of the curve
    const auto ny_night = atmo::evaluate(night, 3, 0x00000919, 0x00000919, 0.5f);
    CHECK(ny_night.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] > 0.97f && ny_night.look.grade[OT_HAL_ATMOSPHERE_SKY][2] > 0.95f && ny_night.look.grade[OT_HAL_ATMOSPHERE_SKY][2] < 1.03f);
    CHECK(((ny_night.clear >> 16) & 0xff) <= 2 && ((ny_night.clear >> 8) & 0xff) >= 7 && ((ny_night.clear >> 8) & 0xff) <= 9 && (ny_night.clear & 0xff) >= 0x17 && (ny_night.clear & 0xff) <= 0x1b && ny_night.look.fog[3] < 0.02f);   // within two steps of its own sky
    atmo::State ny_evening;
    ny_evening.on = true;
    ny_evening.hour = 20.5f;   // three hours before New York's 23
    const auto ny_dusk = atmo::evaluate(ny_evening, 3, 0x00000919, 0x00000919, 0.5f);
    CHECK(ny_dusk.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] < 0.95f && ny_dusk.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] > venice_night.look.grade[OT_HAL_ATMOSPHERE_WORLD][0]);

    // the hour wraps: 23.5 and 2.0 are the same night, 0 is between
    atmo::State small_hours;
    small_hours.on = true;
    small_hours.hour = 0.5f;
    const auto zero = atmo::evaluate(small_hours, 4, 0x00c3d6dc, 0x00c3d6dc, 0.5f);
    CHECK(std::fabs(zero.look.grade[0][0] - venice_night.look.grade[0][0]) < 1e-4f);

    std::cout << "atmosphere test ok\n";
    return 0;
}
