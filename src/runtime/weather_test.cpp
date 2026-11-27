#include "weather.hpp"

#include "tests/test_check.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <vector>

namespace weather = opentony::runtime::weather;

namespace {

// a flat rectangle of two triangles at height y (up is -Y)
void rectangle(weather::Cover& cover, float x0, float z0, float x1, float z1, float y) {
    const float a[3] = {x0, y, z0}, b[3] = {x1, y, z0}, c[3] = {x1, y, z1}, d[3] = {x0, y, z1};
    cover.add_triangle(a, b, c);
    cover.add_triangle(a, c, d);
}

// a pixel of the list back to the world, for a camera looking along +z (rot = identity): world = camera + ((x - cx) / rhw, (y - cy) / rhw, f / rhw)
void unproject(const weather::Camera& cam, const OtHalVertex& v, float out[3]) {
    out[0] = cam.position[0] + (v.x - cam.cx) / v.rhw;
    out[1] = cam.position[1] + (v.y - cam.cy) / v.rhw;
    out[2] = cam.position[2] + cam.focal / v.rhw;
}

}  // namespace

int main() {
    // ---- the cover map ----
    {
        weather::Cover cover;
        CHECK(!cover.built());
        CHECK(cover.surface_below(0, 0, 0) == weather::Cover::kNone);
        cover.begin(-2000, -2000, 2000, 2000, 128);
        rectangle(cover, -1500, -1500, 1500, 1500, 0.0f);       // the ground
        rectangle(cover, 0, 0, 600, 600, -300.0f);              // a roof over a corner of it
        // a wall (vertical) and a rail narrower than a cell leave no cover
        const float w0[3] = {-1000, 0, 800}, w1[3] = {-1000, -500, 800}, w2[3] = {-500, 0, 800};
        cover.add_triangle(w0, w1, w2);
        rectangle(cover, -1200, -1200, -1190, -400, -150.0f);   // a 10-unit rail
        cover.finish();
        CHECK(cover.built());
        CHECK(cover.surface_below(300, -1000, 300) == -300.0f);   // from above the roof: the roof
        CHECK(cover.surface_below(300, -200, 300) == 0.0f);       // from under it: the ground
        CHECK(cover.top(300, 300) == -300.0f);
        CHECK(cover.covered(300, -100, 300));
        CHECK(!cover.covered(-800, -100, -800));
        CHECK(!cover.covered(300, -400, 300));                    // above the roof is not covered by it
        CHECK(cover.surface_below(-800, -1000, -800) == 0.0f);
        CHECK(cover.surface_below(-1195, -1000, -800) == 0.0f);   // the rail is no roof
        CHECK(cover.surface_below(-1000, -1000, 800) == 0.0f);    // a wall is a line from above
        CHECK(cover.surface_below(5000, -1000, 0) == weather::Cover::kNone);   // outside the map
        CHECK(cover.surface_below(1900, -1000, 1900) == weather::Cover::kNone);   // in the map, over no face
        CHECK(cover.stacked_cells() > 0 && cover.stacked_cells() < cover.filled_cells());
        // layers within the merge distance are one layer, the top kept
        weather::Cover merged;
        merged.begin(0, 0, 500, 500, 128);
        rectangle(merged, 0, 0, 500, 500, 0.0f);
        rectangle(merged, 0, 0, 500, 500, -50.0f);
        merged.finish();
        CHECK(merged.surface_below(250, -1000, 250) == -50.0f && merged.stacked_cells() == 0);
        // a map too large for the cells keeps within them by growing the cell
        weather::Cover huge;
        huge.begin(-200000, -200000, 200000, 200000, 128);
        CHECK(huge.cells() <= 1300000 && huge.cell() > 128.0f);
    }

    // ---- the drops ----
    weather::Camera cam;
    cam.position[1] = -100.0f;
    cam.focal = 384.0f;
    cam.cx = 320.0f;
    cam.cy = 240.0f;
    cam.near_depth = 16.0f;
    cam.width = 640.0f;
    cam.height = 480.0f;
    weather::Precipitation rain;
    rain.kind = weather::kRain;
    rain.intensity = 0.6f;
    rain.seconds = 12.3;
    {
        std::vector<OtHalVertex> a, b;
        weather::build_precipitation(rain, cam, nullptr, a);
        weather::build_precipitation(rain, cam, nullptr, b);
        CHECK(!a.empty() && a.size() % 3 == 0);
        CHECK(a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const OtHalVertex& l, const OtHalVertex& r) { return l.x == r.x && l.y == r.y && l.z == r.z && l.color == r.color; }));
        for (const OtHalVertex& v : a) {
            CHECK(v.z > 0.0f && v.z <= 0.995f && v.rhw > 0.0f && (v.color >> 24) <= 255u);
            CHECK(std::isfinite(v.x) && std::isfinite(v.y));
        }
        // time moves the drops, a pause (the same time) does not
        std::vector<OtHalVertex> later;
        weather::Precipitation moved = rain;
        moved.seconds += 0.05;
        weather::build_precipitation(moved, cam, nullptr, later);
        CHECK(later.size() != a.size() || !std::equal(a.begin(), a.end(), later.begin(), [](const OtHalVertex& l, const OtHalVertex& r) { return l.y == r.y; }));
        // the intensity sets how many
        weather::Precipitation light = rain, heavy = rain;
        light.intensity = 0.1f;
        heavy.intensity = 1.0f;
        std::vector<OtHalVertex> few, many;
        weather::build_precipitation(light, cam, nullptr, few);
        weather::build_precipitation(heavy, cam, nullptr, many);
        CHECK(few.size() < a.size() && a.size() < many.size());
        CHECK(weather::box_for(heavy).drops > weather::box_for(light).drops);
        // a camera that cannot be projected builds nothing
        weather::Camera blind = cam;
        blind.focal = 0.0f;
        std::vector<OtHalVertex> none;
        weather::build_precipitation(rain, blind, nullptr, none);
        CHECK(none.empty());
        // no kind, no drops
        weather::Precipitation nothing = rain;
        nothing.kind = weather::kNoPrecipitation;
        weather::build_precipitation(nothing, cam, nullptr, none);
        CHECK(none.empty());
    }
    {
        // under a roof: nothing falls below it. A roof at y = -400 over the whole box, the ground at +50: every drop vertex of the streaks (and the splashes, a hair above the roof) is
        // above the roof's height, found by putting the pixel back in the world
        weather::Cover cover;
        cover.begin(-4000, -4000, 4000, 4000, 128);
        rectangle(cover, -3900, -3900, 3900, 3900, 50.0f);
        rectangle(cover, -3900, -3900, 3900, 3900, -400.0f);
        cover.finish();
        for (const int kind : {weather::kRain, weather::kSnow}) {
            weather::Precipitation p = rain;
            p.kind = kind;
            p.intensity = 1.0f;
            std::vector<OtHalVertex> list;
            weather::build_precipitation(p, cam, &cover, list);
            CHECK(!list.empty());
            float lowest = -1.0e9f;
            for (const OtHalVertex& v : list) {
                float w[3];
                unproject(cam, v, w);
                lowest = std::max(lowest, w[1]);
            }
            CHECK(lowest < -400.0f + 12.0f);   // the width of a streak, a pixel or two, is all that is allowed past the roof
        }
        // and a roof over a part of the box only: drops fall where there is none
        weather::Cover patch;
        patch.begin(-4000, -4000, 4000, 4000, 128);
        rectangle(patch, -3900, -3900, 3900, 3900, 50.0f);
        rectangle(patch, -800, 200, 800, 3000, -400.0f);
        patch.finish();
        std::vector<OtHalVertex> list;
        weather::Precipitation heavy = rain;
        heavy.intensity = 1.0f;
        weather::build_precipitation(heavy, cam, &patch, list);
        int low_under = 0, low_open = 0;
        for (const OtHalVertex& v : list) {
            float w[3];
            unproject(cam, v, w);
            if (w[1] > -380.0f) {
                (std::fabs(w[0]) < 700.0f && w[2] > 300.0f && w[2] < 2900.0f ? low_under : low_open)++;
            }
        }
        CHECK(low_under == 0 && low_open > 0);
        // a wet floor with splashes: some of the list lies on the floor
        weather::Cover floor_only;
        floor_only.begin(-4000, -4000, 4000, 4000, 128);
        rectangle(floor_only, -3900, -3900, 3900, 3900, 50.0f);
        floor_only.finish();
        std::vector<OtHalVertex> splashes;
        bool seen_splash = false;
        for (double t = 0.0; t < 3.0 && !seen_splash; t += 0.1) {
            weather::Precipitation q = heavy;
            q.seconds = t;
            splashes.clear();
            weather::build_precipitation(q, cam, &floor_only, splashes);
            for (const OtHalVertex& v : splashes) {
                float w[3];
                unproject(cam, v, w);
                if (std::fabs(w[1] - 48.0f) < 1.0f) {
                    seen_splash = true;
                }
            }
        }
        CHECK(seen_splash);
    }
    {
        // the same time gives the same drops whatever the frame rate: a function of the time and the camera alone (nothing carried from a frame to the next)
        std::vector<OtHalVertex> first, second;
        weather::build_precipitation(rain, cam, nullptr, first);
        for (int k = 0; k < 7; ++k) {
            std::vector<OtHalVertex> other;
            weather::Precipitation q = rain;
            q.seconds = 100.0 + k;
            weather::build_precipitation(q, cam, nullptr, other);
        }
        weather::build_precipitation(rain, cam, nullptr, second);
        CHECK(first.size() == second.size() && std::equal(first.begin(), first.end(), second.begin(), [](const OtHalVertex& l, const OtHalVertex& r) { return l.x == r.x && l.y == r.y; }));
        // drops stay where they are in the world when the camera moves: a camera one box width along is the same set of drops
        weather::Camera moved = cam;
        moved.position[0] += weather::box_for(rain).half_width * 2.0f;
        std::vector<OtHalVertex> shifted;
        weather::build_precipitation(rain, moved, nullptr, shifted);
        CHECK(shifted.size() == first.size() && std::equal(first.begin(), first.end(), shifted.begin(), [](const OtHalVertex& l, const OtHalVertex& r) { return std::fabs(l.x - r.x) < 0.2f && std::fabs(l.y - r.y) < 0.2f; }));
    }
    std::cout << "weather_test passed\n";
    return 0;
}
