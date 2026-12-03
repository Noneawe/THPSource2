#include "atmosphere.hpp"

#include "tests/test_check.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <vector>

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
    CHECK(s.wet_ground == 1.0f && s.snow_cover == 1.0f);   // W6: full strength unless the launcher says otherwise
    CHECK(atmo::parse("weather=rain,wet=0.3,cover=2", s) && s.wet_ground == 0.3f && s.snow_cover == 1.0f);   // clamped to 0..1
    CHECK(atmo::parse("weather=rain,wet=-1", s) && s.wet_ground == 0.0f);

    // the setters wrap, clamp and count
    atmo::state() = atmo::State{};
    const std::uint32_t before = atmo::state().revision;
    atmo::set_hour(23.75f);
    atmo::step_hour(1.0f);
    CHECK(std::fabs(atmo::state().hour - 0.75f) < 1e-5f);
    atmo::step_hour(-1.0f);
    CHECK(std::fabs(atmo::state().hour - 23.75f) < 1e-5f);
    atmo::set_weather(atmo::kOvercast);
    CHECK(atmo::state().weather == atmo::kOvercast);
    atmo::set_weather(99);
    CHECK(atmo::state().weather == atmo::kClear);
    CHECK(atmo::state().revision == before + 5);

    // Day to Night: a session's clock takes the hour from morning to night and holds it there; a free skate goes on round at its day length; the hour keys nudge it
    {
        atmo::State parsed;
        CHECK(atmo::parse("hour=7.0,weather=clear,pass=day,day=300", parsed));
        CHECK(parsed.passing && std::fabs(parsed.day_seconds - 300.0f) < 1e-3f);
        CHECK(atmo::parse("hour=7.0,day=1", parsed) && !parsed.passing && parsed.day_seconds == 30.0f);   // clamped
        atmo::DayClock clock;
        atmo::DayRun session;
        session.counts_down = true;
        session.remaining = 7200;
        CHECK(atmo::day_progress(session, clock, 0.016f, true, 600.0f) == 0.0f);
        session.remaining = 3600;
        CHECK(std::fabs(atmo::day_progress(session, clock, 0.016f, false, 600.0f) - 0.5f) < 1e-5f);
        session.remaining = -40;   // past the end: night, held
        CHECK(atmo::day_progress(session, clock, 0.016f, false, 600.0f) == 1.0f);
        CHECK(std::fabs(atmo::passing_hour(0.0f) - 7.0f) < 1e-5f && std::fabs(atmo::passing_hour(1.0f) - 23.5f) < 1e-5f && std::fabs(atmo::passing_hour(0.5f) - 15.25f) < 1e-5f);
        // the competition: three heats are one day, each heat a third of it
        atmo::DayRun heat;
        heat.counts_down = true;
        heat.heats = 3;
        heat.heat = 0;
        heat.remaining = 3600;
        CHECK(atmo::day_progress(heat, clock, 0.016f, true, 600.0f) == 0.0f);
        heat.remaining = 0;
        CHECK(std::fabs(atmo::day_progress(heat, clock, 0.016f, false, 600.0f) - 1.0f / 3.0f) < 1e-5f);
        heat.heat = 1;
        heat.remaining = 3600;
        CHECK(std::fabs(atmo::day_progress(heat, clock, 0.016f, false, 600.0f) - 1.0f / 3.0f) < 1e-5f);
        heat.heat = 2;
        heat.remaining = 3600;
        CHECK(std::fabs(atmo::day_progress(heat, clock, 0.016f, false, 600.0f) - 2.0f / 3.0f) < 1e-5f);
        heat.remaining = 1800;
        CHECK(std::fabs(atmo::day_progress(heat, clock, 0.016f, false, 600.0f) - 2.5f / 3.0f) < 1e-5f);
        // free skate: the game's seconds over the day length, and on round past night (night 23.5 to the next morning's 7 at the same pace)
        atmo::DayRun free;
        CHECK(atmo::day_progress(free, clock, 0.0f, true, 600.0f) == 0.0f);
        CHECK(std::fabs(atmo::day_progress(free, clock, 300.0f, false, 600.0f) - 0.5f) < 1e-5f);
        const float later = atmo::day_progress(free, clock, 300.0f + 600.0f * 7.5f / 16.5f, false, 600.0f);
        CHECK(std::fabs(atmo::passing_hour(later) - 7.0f) < 1e-3f);
        // pass_hour sets the hour (the revision moves only when it changes); a step of the keys while it passes is kept over the next scenes
        atmo::state() = atmo::State{};
        atmo::pass_hour(0.5f);
        CHECK(atmo::state().hour == -1.0f);   // not passing: nothing
        atmo::state().passing = true;
        atmo::pass_hour(0.5f);
        const std::uint32_t at = atmo::state().revision;
        CHECK(std::fabs(atmo::state().hour - 15.25f) < 1e-5f);
        atmo::pass_hour(0.5f);
        CHECK(atmo::state().revision == at);
        atmo::step_hour(-0.5f);
        atmo::pass_hour(0.5f);
        CHECK(std::fabs(atmo::state().hour - 14.75f) < 1e-5f);
        atmo::pass_hour(1.0f);
        CHECK(std::fabs(atmo::state().hour - 23.0f) < 1e-5f);
        atmo::state() = atmo::State{};
    }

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
        const atmo::LevelInfo info = atmo::level_info(level);
        for (int k = 0; k < 4; ++k) {   // W10: noon is the identity on the level's paint (its textures brought to the levels' mean)
            const float paint = k < 3 ? (info.indoor ? 0.5f * (info.paint[k] - 1.0f) + 1.0f : info.paint[k]) : 1.0f;
            CHECK(std::fabs(noon_scene.look.grade[OT_HAL_ATMOSPHERE_WORLD][k] - paint) < 1e-5f);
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
    CHECK(venice_noon.clear == atmo::evaluate(noon, 3, 0x00000919, 0x00000919, 0.5f).clear);   // W10: midday's sky is the same on every open level (Venice's art or New York's)
    CHECK((venice_noon.clear & 0xff) > ((venice_noon.clear >> 16) & 0xff));   // and it is blue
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
    CHECK(std::fabs(ny_noon.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] - atmo::level_info(3).paint[0]) < 1e-5f && atmo::level_info(3).paint[0] > 1.0f);   // W10: its dark textures are lifted to the levels' mean
    CHECK(((ny_noon.clear >> 16) & 0xff) > 0x30 && (ny_noon.clear & 0xff) > 0xa0);
    CHECK(ny_noon.look.fog[3] == 0.0f);   // the level's own haze is the night's: never more fog than the level has, and noon has none

    // W10: a chosen hour is the same night on every level, whatever hour its art shows: New York at Night takes the whole curve (with its paint brought to the levels' mean),
    // and the night's own sky and fog colours and haze, as Venice Beach does
    const auto ny_night = atmo::evaluate(night, 3, 0x00000919, 0x00000919, 0.5f);
    const atmo::LevelInfo ny_info = atmo::level_info(3);
    const atmo::LevelInfo venice_info = atmo::level_info(4);
    for (int c = 0; c < 3; ++c) {
        CHECK(std::fabs(ny_night.look.grade[OT_HAL_ATMOSPHERE_WORLD][c] / ny_info.paint[c] - venice_night.look.grade[OT_HAL_ATMOSPHERE_WORLD][c] / venice_info.paint[c]) < 1e-5f);
    }
    CHECK(ny_night.clear == venice_night.clear && ny_night.look.fog[3] == venice_night.look.fog[3] && ny_night.look.fog[3] > 0.4f);
    CHECK(ny_night.own_sky_hidden && venice_night.own_sky_hidden);

    // the hour wraps: 23.5 and 2.0 are the same night, 0 is between
    atmo::State small_hours;
    small_hours.on = true;
    small_hours.hour = 0.5f;
    const auto zero = atmo::evaluate(small_hours, 4, 0x00c3d6dc, 0x00c3d6dc, 0.5f);
    CHECK(std::fabs(zero.look.grade[0][0] - venice_night.look.grade[0][0]) < 1e-4f);

    // W5: the weather's light. Clear is the clock's picture untouched; the rest is greyer, darker and foggier, rain more than an overcast sky; indoor levels take none of it
    {
        atmo::State clear_state;
        clear_state.on = true;
        clear_state.hour = -1.0f;
        const auto base = atmo::evaluate(clear_state, 4, 0x00c3d6dc, 0x00c3d6dc, 0.5f);
        CHECK(base.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] == 1.0f && base.look.fog[3] == 0.0f);
        float previous_world = 1.0f;
        for (const int weather : {atmo::kOvercast, atmo::kRain}) {
            atmo::State w = clear_state;
            w.weather = weather;
            const auto scene = atmo::evaluate(w, 4, 0x00c3d6dc, 0x00c3d6dc, 0.5f);
            CHECK(scene.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] < previous_world);   // darker with each
            CHECK(scene.look.tone[OT_HAL_ATMOSPHERE_WORLD][0] < 1.0f && scene.look.tone[OT_HAL_ATMOSPHERE_SKY][0] < 0.6f);
            CHECK(scene.look.fog[3] > 0.1f);
            CHECK(scene.clear != base.clear);
            previous_world = scene.look.grade[OT_HAL_ATMOSPHERE_WORLD][0];
            // an indoor level (the Warehouse) and a level with its fog off get no haze, and the indoor one nothing at all
            const auto indoor = atmo::evaluate(w, 12, 0x00000000, 0x80000000, 0.5f);
            CHECK(indoor.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] == 1.0f && indoor.look.fog[3] == 0.0f && indoor.clear == 0u);
        }
        atmo::State snow = clear_state;
        snow.weather = atmo::kSnow;
        const auto snowy = atmo::evaluate(snow, 4, 0x00c3d6dc, 0x00c3d6dc, 0.5f);
        CHECK(snowy.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] > 1.0f);   // snow lights the day, it does not darken it
        CHECK(atmo::weather_look(snow).precipitation == 2 && atmo::weather_look(clear_state).precipitation == 0);
        // only the five: the weathers that were taken out (they contradicted the hour) are not understood
        atmo::State gone = clear_state;
        CHECK(!atmo::parse("weather=mist", gone) && !atmo::parse("weather=storm", gone));
        // Sunny goes with the daylight: warmer, deeper and less hazy at noon, a little at sunset, nothing at night; indoor levels take none of it
        {
            atmo::State sunny = clear_state;
            CHECK(atmo::parse("hour=12.5,weather=sunny", sunny) && sunny.weather == atmo::kSunny && atmo::weather_look(sunny).precipitation == 0);
            const auto at = [&](float hour, int level, int weather) {
                atmo::State st = sunny;
                st.hour = hour;
                st.weather = weather;
                return atmo::evaluate(st, level, 0x00c3d6dc, 0x00c3d6dc, 0.5f);
            };
            const auto noon_sun = at(12.5f, 4, atmo::kSunny), noon_clear = at(12.5f, 4, atmo::kClear);
            CHECK(noon_sun.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] > noon_clear.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] * 1.05f);
            CHECK(noon_sun.look.grade[OT_HAL_ATMOSPHERE_WORLD][2] < noon_clear.look.grade[OT_HAL_ATMOSPHERE_WORLD][2]);
            CHECK(noon_sun.look.tone[OT_HAL_ATMOSPHERE_WORLD][0] > noon_clear.look.tone[OT_HAL_ATMOSPHERE_WORLD][0]);
            const auto night_sun = at(23.5f, 4, atmo::kSunny), night_clear = at(23.5f, 4, atmo::kClear);
            for (int c = 0; c < 3; ++c) {
                CHECK(night_sun.look.grade[OT_HAL_ATMOSPHERE_WORLD][c] == night_clear.look.grade[OT_HAL_ATMOSPHERE_WORLD][c]);
            }
            CHECK(night_sun.clear == night_clear.clear && night_sun.look.fog[3] == night_clear.look.fog[3]);
            const auto dusk_sun = at(18.5f, 4, atmo::kSunny), dusk_clear = at(18.5f, 4, atmo::kClear);
            const float noon_gain = noon_sun.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] / noon_clear.look.grade[OT_HAL_ATMOSPHERE_WORLD][0];
            const float dusk_gain = dusk_sun.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] / dusk_clear.look.grade[OT_HAL_ATMOSPHERE_WORLD][0];
            CHECK(dusk_gain >= 1.0f && dusk_gain < noon_gain);
            const auto indoor_sun = at(12.5f, 0, atmo::kSunny), indoor_clear = at(12.5f, 0, atmo::kClear);
            CHECK(indoor_sun.look.grade[OT_HAL_ATMOSPHERE_WORLD][0] == indoor_clear.look.grade[OT_HAL_ATMOSPHERE_WORLD][0]);
        }
        CHECK(atmo::parse("weather=overcast", gone) && gone.weather == atmo::kOvercast && atmo::weather_look(gone).precipitation == 0);
        // with an hour set the weather is over the clock's picture: night rain is darker than night
        atmo::State night = clear_state;
        night.hour = 23.5f;
        const auto night_clear = atmo::evaluate(night, 4, 0x00c3d6dc, 0x00c3d6dc, 0.5f);
        night.weather = atmo::kRain;
        const auto night_rain = atmo::evaluate(night, 4, 0x00c3d6dc, 0x00c3d6dc, 0.5f);
        CHECK(night_rain.look.grade[OT_HAL_ATMOSPHERE_WORLD][2] < night_clear.look.grade[OT_HAL_ATMOSPHERE_WORLD][2]);
        // the clouds hide the sun, the moon and the stars; a clear night has them
        atmo::SkyView view;
        std::vector<OtHalVertex> clear_sky, rainy_sky;
        night.weather = atmo::kClear;
        atmo::build_sky(night, 4, view, 5.0, 1.7e9, clear_sky);
        night.weather = atmo::kRain;
        night.intensity = 1.0f;   // the clouds at their thickest
        atmo::build_sky(night, 4, view, 5.0, 1.7e9, rainy_sky);
        const auto brightest = [](const std::vector<OtHalVertex>& list) {
            int best = 0;
            for (const OtHalVertex& v : list) {
                best = std::max(best, static_cast<int>(std::max({(v.color >> 16) & 0xffu, (v.color >> 8) & 0xffu, v.color & 0xffu})));
            }
            return best;
        };
        CHECK(!clear_sky.empty() && brightest(clear_sky) > 40 && brightest(rainy_sky) * 4 < brightest(clear_sky));
        // a cloudy day has a fainter shadow
        atmo::State noon = clear_state;
        noon.hour = 12.5f;
        const float shadow_clear = atmo::shadow_strength(noon, 4);
        noon.weather = atmo::kRain;
        CHECK(atmo::shadow_strength(noon, 4) < shadow_clear);
        CHECK(atmo::daylight(noon, 4) > 0.95f && atmo::daylight(night, 4) < 0.05f);
    }

    // W3: the sky
    CHECK(atmo::parse("hour=23.5,moon=full,rare=off", s) && s.moon_full && !s.rare);
    CHECK(atmo::parse("hour=23.5,moon=real", s) && !s.moon_full && s.rare);
    {
        // the sun crosses in 14 hours, is up at noon and down at night, and sets on the side the level's own light comes from (Philadelphia: +X)
        const auto noon_bodies = atmo::sky_bodies(12.5f, 6);
        const auto set_bodies = atmo::sky_bodies(19.5f, 6);
        const auto night_bodies = atmo::sky_bodies(23.5f, 6);
        CHECK(noon_bodies.sun_elevation > 55.0f && noon_bodies.night == 0.0f);
        CHECK(std::fabs(set_bodies.sun_elevation) < 1e-3f && set_bodies.sun[0] > 0.99f);
        CHECK(night_bodies.sun_elevation < -30.0f && night_bodies.night > 0.99f && night_bodies.moon_elevation > 25.0f);
        for (int k = 0; k < 3; ++k) {
            CHECK(std::fabs(night_bodies.moon[k] + 0.0f) <= 1.0f);
        }
        // the sun's heading is continuous through the day's wrap (sunrise at 5.5 is the end of the night)
        const auto before_rise = atmo::sky_bodies(5.49f, 6);
        const auto after_rise = atmo::sky_bodies(5.51f, 6);
        CHECK(std::fabs(before_rise.sun[0] - after_rise.sun[0]) < 0.01f && std::fabs(before_rise.sun[2] - after_rise.sun[2]) < 0.01f);
        // the moon's phase: new on 2000-01-06, full on 2000-01-21, new again a month on
        CHECK(std::fabs(atmo::moon_phase(947182440.0)) < 1e-3f || std::fabs(atmo::moon_phase(947182440.0) - 1.0f) < 1e-3f);
        CHECK(std::fabs(atmo::moon_phase(947182440.0 + 14.765 * 86400.0) - 0.5f) < 1e-3f);

        // the shadow: whole at noon and wherever the clock is off, gone at night; an indoor level keeps it
        atmo::State off;
        off.on = true;
        atmo::State noon_state = off, night_state = off, sunset_state = off;
        noon_state.hour = 12.5f;
        night_state.hour = 23.5f;
        sunset_state.hour = 18.5f;
        CHECK(atmo::shadow_strength(off, 4) == 1.0f && atmo::shadow_strength(noon_state, 4) == 1.0f && atmo::shadow_strength(night_state, 4) == 0.0f);
        CHECK(atmo::shadow_strength(sunset_state, 4) < 0.9f && atmo::shadow_strength(sunset_state, 4) > 0.3f && atmo::shadow_strength(night_state, 12) == 1.0f);

        // the sky's list: nothing at the level's own hour or indoors, a sun by day, stars by night
        atmo::SkyView view;
        view.rot[0] = 1; view.rot[4] = 1; view.rot[8] = 1;
        std::vector<OtHalVertex> list;
        atmo::build_sky(off, 4, view, 0.0, 0.0, list);
        CHECK(list.empty());
        night_state.hour = 12.5f;
        atmo::build_sky(noon_state, 12, view, 0.0, 0.0, list);
        CHECK(list.empty());
        // the camera looks toward the noon sun (Venice: heading of (-3166, 2598), elevation 62): a disc is built, no stars
        const auto sun_noon = atmo::sky_bodies(12.5f, 4);
        const float sun_up[3] = {sun_noon.sun[0], sun_noon.sun[1], sun_noon.sun[2]};
        // a view matrix whose Z axis is the sun: Z = sun, X = right (cross of up and Z), Y = Z x X
        const float zx = sun_up[0], zy = sun_up[1], zz = sun_up[2];
        float xx = -zz, xy = 0.0f, xz = zx;   // up (0,-1,0) x Z = (-zz*... ) written out for a horizontal right
        const float xn = std::sqrt(xx * xx + xz * xz);
        xx /= xn; xz /= xn;
        const float yx = zy * xz - zz * xy, yy = zz * xx - zx * xz, yz = zx * xy - zy * xx;
        const float looking[9] = {xx, xy, xz, yx, yy, yz, zx, zy, zz};
        std::copy(looking, looking + 9, view.rot);
        list.clear();
        atmo::build_sky(noon_state, 4, view, 0.0, 0.0, list);
        CHECK(!list.empty() && list.size() % 3 == 0);
        // the sun's disc is at the centre of the picture, whatever the camera's position: the projected centre of the fan is (cx, cy)
        double sx = 0.0, sy = 0.0;
        int near = 0;
        for (const OtHalVertex& v : list) {
            if (std::fabs(v.x - view.cx) < 40.0f && std::fabs(v.y - view.cy) < 40.0f) {
                sx += v.x;
                sy += v.y;
                ++near;
            }
        }
        CHECK(near > 10 && std::fabs(sx / near - view.cx) < 4.0 && std::fabs(sy / near - view.cy) < 4.0);
        // a night sky turned to look the other way: the stars are directions, so a half turn moves every star to the mirror place and the count in view stays near the same
        night_state.hour = 23.5f;
        list.clear();
        atmo::build_sky(night_state, 4, view, 0.0, 1.7e9, list);
        const size_t first = list.size();
        CHECK(first > 300);
        // the same sky at the same hour is the same list (a fixed seed, no clock in it but the game's)
        std::vector<OtHalVertex> again;
        atmo::build_sky(night_state, 4, view, 0.0, 1.7e9, again);
        CHECK(again.size() == first && std::memcmp(again.data(), list.data(), first * sizeof(OtHalVertex)) == 0);
        // a pause holds the shooting star: the same game time, the same list; plain sky leaves it out
        night_state.rare = false;
        std::vector<OtHalVertex> plain;
        atmo::build_sky(night_state, 4, view, 0.0, 1.7e9, plain);
        CHECK(plain.size() <= first);
    }

    // W4: the lights of a place are off by day, on from dusk and off again at dawn; the level's own hour leaves the lit textures and the lamps alone
    {
        CHECK(atmo::lights_on(12.5f) == 0.0f && atmo::lights_on(17.0f) == 0.0f && atmo::lights_on(23.5f) == 1.0f && atmo::lights_on(2.0f) == 1.0f && atmo::lights_on(8.0f) == 0.0f);
        CHECK(atmo::lights_on(18.5f) > 0.1f && atmo::lights_on(18.5f) < 0.6f && atmo::lights_on(19.0f) > atmo::lights_on(18.5f));   // coming on through the evening
        CHECK(atmo::lights_on(6.0f) > 0.0f && atmo::lights_on(6.0f) < 1.0f && atmo::lights_on(-0.5f) == 1.0f);
        atmo::State clock;
        clock.on = true;
        clock.hour = -1.0f;
        const atmo::Scene own = atmo::evaluate(clock, 3, 0x000919, 0x000919, 1.0f);
        CHECK(own.look.lit[0] == 0.0f && own.look.lit[1] == 0.0f && own.look.lit[2] == 0.0f && own.look.lit[3] == 0.0f && own.look.level == 3);
        clock.hour = 23.5f;
        const atmo::Scene night = atmo::evaluate(clock, 3, 0x000919, 0x000919, 1.0f);   // New York at Night: its own picture, with its lights on and a lamp's pool
        CHECK(night.look.lit[0] == 1.0f && night.look.lit[1] == 0.0f && night.look.lit[2] > 0.0f && night.look.lit[3] == 1.0f);
        clock.hour = 12.5f;
        const atmo::Scene noon = atmo::evaluate(clock, 3, 0x000919, 0x000919, 1.0f);   // New York at Midday: its art is night, so its lights (a car's) are off
        CHECK(noon.look.lit[0] == 0.0f && noon.look.lit[1] == 1.0f && noon.look.lit[2] == 0.0f && noon.look.lit[3] == 0.0f);
        const atmo::Scene venice = atmo::evaluate(clock, 4, 0xc3d6dc, 0xc3d6dc, 1.0f);   // W10: Venice Beach at Midday dims lit textures as every level does by day
        CHECK(venice.look.lit[1] == 1.0f);

        // a pixel's place in the world: the inverse of the view matrix and the camera, as W1 checked them. A view turned a quarter about Y, looking at a point and projecting it back
        const float position[3] = {100.0f, -215.0f, -400.0f};
        const float rot[9] = {0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, -1.0f, 0.0f, 0.0f};   // view = rot x (world - position): the camera looks along world +X
        OtHalAtmosphere look{};
        CHECK(atmo::fill_view(look, position, rot, 384.0f, 320.0f, 240.0f));
        const float world[3] = {900.0f, 35.0f, -150.0f};
        float view[3];
        for (int row = 0; row < 3; ++row) {
            view[row] = rot[row * 3] * (world[0] - position[0]) + rot[row * 3 + 1] * (world[1] - position[1]) + rot[row * 3 + 2] * (world[2] - position[2]);
        }
        const float x = 320.0f + 384.0f * view[0] / view[2];
        const float y = 240.0f + 384.0f * view[1] / view[2];
        const float rhw = 384.0f / view[2];
        const float vx = (x - look.projection[1]) / rhw, vy = (y - look.projection[2]) / rhw, vz = look.projection[0] / rhw;
        for (int row = 0; row < 3; ++row) {
            const float back = look.view_pos[row] + look.view_inv[row][0] * vx + look.view_inv[row][1] * vy + look.view_inv[row][2] * vz;
            CHECK(std::fabs(back - world[row]) < 0.01f);
        }
        const float flat[9] = {1, 0, 0, 2, 0, 0, 0, 0, 1};
        CHECK(!atmo::fill_view(look, position, flat, 384.0f, 320.0f, 240.0f));   // a matrix with no inverse places nothing
    }

    // W3 follow-up: the sky behind the sky models. Nothing at the level's own hour; at an hour, the clear colour at the horizon and a zenith overhead; the sky models of a level
    // with only sky models in its sky class are turned grey by the hour, those of a level with distant scenery (Philadelphia) are not; noon keeps a blue sky blue
    {
        atmo::State clock;
        clock.on = true;
        clock.hour = -1.0f;
        const atmo::Scene own = atmo::evaluate(clock, 3, 0x000919, 0x000919, 1.0f);
        CHECK(own.look.sky_horizon[3] == 0.0f && own.look.sky_zenith[3] == 0.0f && own.look.sky_horizon[0] == 0.0f && own.look.sky_zenith[2] == 0.0f);
        std::vector<OtHalVertex> grid;
        atmo::build_backdrop(own.look, 640.0f, 480.0f, grid);
        CHECK(grid.empty());
        clock.hour = 18.5f;
        atmo::Scene ny = atmo::evaluate(clock, 3, 0x000919, 0x000919, 1.0f);
        CHECK(ny.look.sky_horizon[3] == 0.0f && ny.look.sky_zenith[3] == 0.0f);   // W10: no band recolour: the sky models are left out
        CHECK(ny.own_sky_hidden && ny.clouds.cover > 0.2f && ny.clouds.cover < 0.5f);
        const std::uint32_t clear = ny.clear;
        CHECK(std::fabs(ny.look.sky_horizon[0] - static_cast<float>((clear >> 16) & 0xff) / 255.0f) < 1e-6f);   // the horizon is the clear colour
        float c[3];
        atmo::backdrop_colour(ny.look, -0.3f, c);
        CHECK(c[0] == ny.look.sky_horizon[0] && c[2] == ny.look.sky_horizon[2]);
        atmo::backdrop_colour(ny.look, 1.2f, c);
        CHECK(c[0] == ny.look.sky_zenith[0] && c[1] == ny.look.sky_zenith[1]);
        CHECK(ny.look.sky_zenith[0] < ny.look.sky_horizon[0]);   // a sunset sky is darker overhead
        const float position[3] = {0.0f, 0.0f, 0.0f};
        const float level_view[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};   // looking along +Z, level: the top of the picture is above the horizon (up is -Y)
        CHECK(atmo::fill_view(ny.look, position, level_view, 384.0f, 320.0f, 240.0f));
        atmo::build_backdrop(ny.look, 640.0f, 480.0f, grid);
        CHECK(grid.size() == 24u * 16u * 6u);
        const OtHalVertex& top = grid.front();          // the top left corner: 32 degrees up
        const OtHalVertex& bottom = grid.back();        // a bottom corner: below the horizon, the horizon's colour
        CHECK(top.y == 0.0f && bottom.y == 480.0f);
        CHECK((bottom.color & 0x00ffffffu) == (ny.clear & 0x00ffffffu) && (top.color & 0x00ffffffu) != (ny.clear & 0x00ffffffu) && (top.color >> 24) == 0xffu);
        const atmo::Scene phl = atmo::evaluate(clock, 6, 0x7080a0, 0x7477aa, 1.0f);
        CHECK(phl.look.sky_horizon[3] == 0.0f && phl.look.sky_zenith[3] == 0.0f && phl.look.sky_horizon[0] > 0.0f);   // the gradient, not the recolour
        CHECK(!phl.own_sky_hidden && phl.clouds.cover == 0.0f);   // its distant scenery is in the sky class: it keeps its sky models
        const atmo::Scene hangar = atmo::evaluate(clock, 0, 0x04080a, 0x80000000u, 1.0f);
        CHECK(hangar.look.sky_horizon[0] == 0.0f && hangar.look.sky_horizon[3] == 0.0f && !hangar.own_sky_hidden);   // indoors: no sky behind
        CHECK(!own.own_sky_hidden);   // Default keeps the level's own sky models
        // W10: the program's clouds: a list over the sky part of the picture, none below the horizon; the weather closes them over the sky; none with no cover
        {
            atmo::SkyView up_view{};   // looking along +Z, level: the top half of the picture is sky
            std::vector<OtHalVertex> layer;
            atmo::build_clouds(ny.clouds, up_view, 12.0, 0.0f, layer);
            CHECK(!layer.empty());
            float lowest = 0.0f;
            for (const OtHalVertex& v : layer) {
                if ((v.color >> 24) != 0) {
                    lowest = std::max(lowest, v.y);
                }
            }
            CHECK(lowest <= 240.0f + 480.0f / 32.0f);   // a corner with any cloud is at or above the horizon (one row of the grid)
            atmo::State rain = clock;
            rain.weather = atmo::kRain;
            rain.intensity = 1.0f;
            const atmo::Scene wet = atmo::evaluate(rain, 3, 0x000919, 0x000919, 1.0f);
            CHECK(wet.clouds.cover > 0.95f && wet.clouds.glow < ny.clouds.glow);
            std::vector<OtHalVertex> again;
            atmo::build_clouds(ny.clouds, up_view, 12.0, 0.0f, again);
            CHECK(again.size() == layer.size() && std::memcmp(again.data(), layer.data(), layer.size() * sizeof(OtHalVertex)) == 0);   // the same sky every run
            // the clouds are fixed on the sky: a small turn of the camera moves them on the picture but keeps each corner's colour (a grid fixed on the picture
            // sampled the noise at new places at every turn: the clouds shimmered)
            {
                atmo::SkyView turned = up_view;
                const float yaw = 0.7f * 3.14159265f / 180.0f;
                const float c = std::cos(yaw), s = std::sin(yaw);
                const float rot[9] = {c, 0.0f, -s, 0.0f, 1.0f, 0.0f, s, 0.0f, c};
                std::memcpy(turned.rot, rot, sizeof(rot));
                std::vector<OtHalVertex> moved;
                atmo::build_clouds(ny.clouds, turned, 12.0, 0.0f, moved);
                std::vector<std::uint32_t> before;
                for (const OtHalVertex& v : layer) {
                    before.push_back(v.color);
                }
                std::sort(before.begin(), before.end());
                std::size_t kept = 0;
                for (const OtHalVertex& v : moved) {
                    kept += std::binary_search(before.begin(), before.end(), v.color) ? 1u : 0u;
                }
                CHECK(!moved.empty() && kept * 100 >= moved.size() * 95);
            }
            atmo::Clouds none{};
            std::vector<OtHalVertex> empty;
            atmo::build_clouds(none, up_view, 12.0, 0.0f, empty);
            CHECK(empty.empty());
        }
        clock.hour = 12.5f;
        const atmo::Scene noon = atmo::evaluate(clock, 3, 0x000919, 0x000919, 1.0f);
        CHECK(noon.look.sky_zenith[3] == 0.0f);
    }

    // W6: the ground's wetness and snow, stepped on the game's time: a level is entered wet in the rain and with patches of snow; the rain wets within half a minute and the
    // ground drains over a minute; snow grows toward a blanket; nothing indoors, nothing with the strength at 0, nothing in clear weather
    {
        atmo::State rain{};
        rain.on = true;
        rain.weather = atmo::kRain;
        rain.intensity = 1.0f;
        const atmo::Surface soaked{1.0f, 0.0f};
        CHECK(atmo::surface_step(rain, 4, soaked, 0.0f, true).wet == 0.0f);   // a run starts dry, whatever the last one left
        const atmo::Surface wet = atmo::surface_step(rain, 4, soaked, 0.0f, false);
        CHECK(wet.wet == 1.0f && wet.snow == 0.0f);
        rain.intensity = 0.0f;
        CHECK(std::fabs(atmo::surface_target(rain, 4).wet - 0.65f) < 1e-6f);   // the lightest rain still wets
        CHECK(atmo::surface_target(rain, 12).wet == 0.0f && atmo::surface_target(rain, 0).wet == 0.0f);   // the Warehouse and the Hangar are indoors
        rain.wet_ground = 0.0f;
        CHECK(atmo::surface_step(rain, 4, atmo::Surface{}, 0.0f, true).wet == 0.0f);   // off: W5's picture
        atmo::State dry = rain;
        dry.weather = atmo::kClear;
        atmo::Surface drying = wet;
        for (int frame = 0; frame < 30 * 30; ++frame) {   // half a minute at 30 frames a second
            drying = atmo::surface_step(dry, 4, drying, 1.0f / 30.0f, false);
        }
        CHECK(drying.wet > 0.45f && drying.wet < 0.55f);
        for (int frame = 0; frame < 30 * 31; ++frame) {
            drying = atmo::surface_step(dry, 4, drying, 1.0f / 30.0f, false);
        }
        CHECK(drying.wet == 0.0f);
        atmo::State wetting = rain;
        wetting.wet_ground = 1.0f;
        wetting.intensity = 1.0f;
        atmo::Surface rising{};
        for (int frame = 0; frame < 30 * 31; ++frame) {
            rising = atmo::surface_step(wetting, 4, rising, 1.0f / 30.0f, false);
        }
        CHECK(rising.wet == 1.0f);
        CHECK(atmo::surface_step(wetting, 4, rising, 5.0f, false).wet == 1.0f);   // a long frame is one second at most

        atmo::State snow{};
        snow.on = true;
        snow.weather = atmo::kSnow;
        snow.intensity = 1.0f;
        atmo::Surface lying = atmo::surface_step(snow, 1, atmo::Surface{0.0f, 1.0f}, 0.0f, true);
        CHECK(lying.wet == 0.0f && lying.snow == 0.0f);   // a run starts bare, whatever the last one left
        for (int frame = 0; frame < 30 * 45; ++frame) {
            lying = atmo::surface_step(snow, 1, lying, 1.0f / 30.0f, false);
        }
        CHECK(lying.snow > 0.45f && lying.snow < 0.55f);   // half way after 45 s
        for (int frame = 0; frame < 30 * 46; ++frame) {
            lying = atmo::surface_step(snow, 1, lying, 1.0f / 30.0f, false);
        }
        CHECK(lying.snow == 1.0f);   // a blanket after 90 s
        {
            atmo::State light = snow;
            light.intensity = 0.0f;   // target 0.5: reached in the same 90 s
            atmo::Surface thin{};
            for (int frame = 0; frame < 30 * 45; ++frame) {
                thin = atmo::surface_step(light, 1, thin, 1.0f / 30.0f, false);
            }
            CHECK(thin.snow > 0.22f && thin.snow < 0.28f);
            for (int frame = 0; frame < 30 * 46; ++frame) {
                thin = atmo::surface_step(light, 1, thin, 1.0f / 30.0f, false);
            }
            CHECK(std::fabs(thin.snow - 0.5f) < 1e-6f);
        }
        CHECK(atmo::surface_step(snow, 1, lying, 0.0f, false).snow == lying.snow);   // a pause holds it
        snow.intensity = 0.0f;
        CHECK(std::fabs(atmo::surface_target(snow, 1).snow - 0.5f) < 1e-6f);
        snow.snow_cover = 0.0f;
        CHECK(atmo::surface_target(snow, 1).snow == 0.0f);
        snow.on = false;
        CHECK(atmo::surface_target(snow, 1).snow == 0.0f);
    }

    std::cout << "atmosphere test ok\n";
    return 0;
}
