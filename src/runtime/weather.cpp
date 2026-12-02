#include "weather.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace opentony::runtime::weather {
namespace {

constexpr std::int16_t kEmpty = 0x7fff;
static_assert(kEmpty == OT_HAL_COVER_NONE, "the video reads the cover map's empty word");

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float smooth(float t) { t = clampf(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }

// A fixed hash of the drop's number: the drops are the same every run (the host's own generator, never the game's), and every one is a pure function of the time and the camera
std::uint32_t hash(std::uint32_t v) {
    v ^= v >> 16;
    v *= 0x7feb352du;
    v ^= v >> 15;
    v *= 0x846ca68bu;
    v ^= v >> 16;
    return v;
}
float unit(std::uint32_t h) { return static_cast<float>(h >> 8) * (1.0f / 16777216.0f); }
float draw_of(std::uint32_t drop, std::uint32_t which) { return unit(hash(drop * 8u + which + 0x9e3779b9u)); }

float positive_mod(float a, float m) {
    const float r = std::fmod(a, m);
    return r < 0.0f ? r + m : r;
}

struct Projected {
    float x, y, z, rhw, depth;
};

// The game's projection: view = rot x (world - camera), x = cx + f X / Z, y = cy + f Y / Z, the reversed depth near / Z (capped as the game caps it, 0.99), rhw = f / Z
bool project(const Camera& c, float wx, float wy, float wz, float least, Projected& out) {
    const float dx = wx - c.position[0];
    const float dy = wy - c.position[1];
    const float dz = wz - c.position[2];
    const float vx = c.rot[0] * dx + c.rot[1] * dy + c.rot[2] * dz;
    const float vy = c.rot[3] * dx + c.rot[4] * dy + c.rot[5] * dz;
    const float vz = c.rot[6] * dx + c.rot[7] * dy + c.rot[8] * dz;
    if (!(vz > least)) {
        return false;
    }
    out.depth = vz;
    out.x = c.cx + c.focal * vx / vz + c.shift;
    out.y = c.cy + c.focal * vy / vz;
    out.z = std::min(0.99f, c.near_depth / vz);
    out.rhw = c.focal / vz;
    return true;
}

std::uint32_t colour(float r, float g, float b, float a) {
    const auto byte = [](float v) { return static_cast<std::uint32_t>(clampf(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return (byte(a) << 24) | (byte(r) << 16) | (byte(g) << 8) | byte(b);
}

OtHalVertex vertex(const Projected& p, std::uint32_t argb, float z_bias = 1.0f) {
    OtHalVertex v{};
    v.x = p.x;
    v.y = p.y;
    v.z = std::min(0.995f, p.z * z_bias);
    v.rhw = p.rhw;
    v.color = argb;
    v.specular = 0xff000000u;
    return v;
}

void triangle(std::vector<OtHalVertex>& out, const OtHalVertex& a, const OtHalVertex& b, const OtHalVertex& c) {
    out.push_back(a);
    out.push_back(b);
    out.push_back(c);
}

bool on_screen(const Camera& c, float x, float y, float margin) { return x > -margin && x < c.width + margin && y > -margin && y < c.height + margin; }

}  // namespace

// ---- the cover map -------------------------------------------------------------------------------------------------------------------------------------------------------

void Cover::top_layer(std::vector<std::int16_t>& out) const {
    const std::size_t count = cells();
    out.assign(count, static_cast<std::int16_t>(OT_HAL_COVER_NONE));
    for (std::size_t k = 0; k < count && k * kLayers < heights_.size(); ++k) {
        out[k] = heights_[k * kLayers];   // kEmpty is OT_HAL_COVER_NONE
    }
}

void Cover::clear() {
    built_ = false;
    faces_ = 0;
    nx_ = nz_ = 0;
    heights_.clear();
    heights_.shrink_to_fit();
}

void Cover::begin(float min_x, float min_z, float max_x, float max_z, float cell) {
    clear();
    cell_ = cell > 8.0f ? cell : 128.0f;
    min_x_ = min_x;
    min_z_ = min_z;
    const double width = std::max(1.0f, max_x - min_x);
    const double depth = std::max(1.0f, max_z - min_z);
    for (;;) {
        const double cx = std::ceil(width / cell_) + 1.0;
        const double cz = std::ceil(depth / cell_) + 1.0;
        if (cx * cz <= 1.2e6) {
            nx_ = static_cast<int>(cx);
            nz_ = static_cast<int>(cz);
            break;
        }
        cell_ *= 1.25f;
    }
    heights_.assign(static_cast<std::size_t>(nx_) * static_cast<std::size_t>(nz_) * kLayers, kEmpty);
}

void Cover::put(int cx, int cz, float y) {
    if (cx < 0 || cz < 0 || cx >= nx_ || cz >= nz_) {
        return;
    }
    std::int16_t* column = &heights_[(static_cast<std::size_t>(cz) * static_cast<std::size_t>(nx_) + static_cast<std::size_t>(cx)) * kLayers];
    const auto value = static_cast<std::int16_t>(clampf(std::round(y), -32000.0f, 32000.0f));
    for (int k = 0; k < kLayers; ++k) {
        if (column[k] == kEmpty) {
            column[k] = value;
            return;
        }
        if (std::fabs(static_cast<float>(column[k]) - static_cast<float>(value)) < kMerge) {
            column[k] = std::min(column[k], value);   // one layer: its top
            return;
        }
        if (value < column[k]) {
            // inserted above this one; what was here and below moves down a place (the lowest falls off a full column)
            for (int j = kLayers - 1; j > k; --j) {
                column[j] = column[j - 1];
            }
            column[k] = value;
            return;
        }
    }
}

void Cover::add_triangle(const float a[3], const float b[3], const float c[3]) {
    if (nx_ == 0) {
        return;
    }
    // the face's normal: faces too steep to stand on or to roof anything are left out (a wall is a line seen from above)
    const double ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
    const double vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
    const double nxn = uy * vz - uz * vy;
    const double nyn = uz * vx - ux * vz;
    const double nzn = ux * vy - uy * vx;
    const double length = std::sqrt(nxn * nxn + nyn * nyn + nzn * nzn);
    if (!(length > 1e-9) || std::fabs(nyn) / length < 0.2) {
        return;
    }
    ++faces_;
    const double det = ux * vz - uz * vx;   // twice the area seen from above
    const float lo_x = std::min({a[0], b[0], c[0]});
    const float hi_x = std::max({a[0], b[0], c[0]});
    const float lo_z = std::min({a[2], b[2], c[2]});
    const float hi_z = std::max({a[2], b[2], c[2]});
    const int x0 = std::max(0, static_cast<int>(std::floor((lo_x - min_x_) / cell_ - 0.5f)));
    const int x1 = std::min(nx_ - 1, static_cast<int>(std::ceil((hi_x - min_x_) / cell_ - 0.5f)));
    const int z0 = std::max(0, static_cast<int>(std::floor((lo_z - min_z_) / cell_ - 0.5f)));
    const int z1 = std::min(nz_ - 1, static_cast<int>(std::ceil((hi_z - min_z_) / cell_ - 0.5f)));
    for (int cz = z0; cz <= z1; ++cz) {
        const double pz = static_cast<double>(min_z_) + (cz + 0.5) * cell_ - a[2];
        for (int cx = x0; cx <= x1; ++cx) {
            const double px = static_cast<double>(min_x_) + (cx + 0.5) * cell_ - a[0];
            // barycentric coordinates of the cell's middle over the face (u along b - a, v along c - a)
            const double u = (px * vz - pz * vx) / det;
            const double v = (ux * pz - uz * px) / det;
            constexpr double kEdge = -1.0e-4;
            if (u < kEdge || v < kEdge || u + v > 1.0 - kEdge) {
                continue;
            }
            put(cx, cz, static_cast<float>(a[1] + u * uy + v * vy));
        }
    }
}

const std::int16_t* Cover::column(float x, float z) const {
    if (!built_ || nx_ == 0) {
        return nullptr;
    }
    const int cx = static_cast<int>(std::floor((x - min_x_) / cell_));
    const int cz = static_cast<int>(std::floor((z - min_z_) / cell_));
    if (cx < 0 || cz < 0 || cx >= nx_ || cz >= nz_) {
        return nullptr;
    }
    return &heights_[(static_cast<std::size_t>(cz) * static_cast<std::size_t>(nx_) + static_cast<std::size_t>(cx)) * kLayers];
}

float Cover::surface_below(float x, float y, float z) const {
    const std::int16_t* c = column(x, z);
    if (c == nullptr) {
        return kNone;
    }
    for (int k = 0; k < kLayers && c[k] != kEmpty; ++k) {
        if (static_cast<float>(c[k]) >= y - 1.0f) {
            return static_cast<float>(c[k]);
        }
    }
    return kNone;
}

float Cover::top(float x, float z) const {
    const std::int16_t* c = column(x, z);
    return c != nullptr && c[0] != kEmpty ? static_cast<float>(c[0]) : kNone;
}

bool Cover::covered(float x, float y, float z, float gap) const {
    const std::int16_t* c = column(x, z);
    return c != nullptr && c[0] != kEmpty && static_cast<float>(c[0]) < y - gap;
}

std::size_t Cover::filled_cells() const {
    std::size_t n = 0;
    for (std::size_t k = 0; k < heights_.size(); k += kLayers) {
        n += heights_[k] != kEmpty ? 1 : 0;
    }
    return n;
}

std::size_t Cover::stacked_cells() const {
    std::size_t n = 0;
    for (std::size_t k = 0; k < heights_.size(); k += kLayers) {
        n += heights_[k + 1] != kEmpty ? 1 : 0;
    }
    return n;
}

bool Cover::write_image(const char* path, float gap) const {
    if (!built_ || nx_ == 0 || path == nullptr) {
        return false;
    }
    std::FILE* file = std::fopen(path, "wb");
    if (file == nullptr) {
        return false;
    }
    float lo = 1.0e9f, hi = -1.0e9f;
    for (std::size_t k = 0; k < heights_.size(); k += kLayers) {
        if (heights_[k] != kEmpty) {
            lo = std::min(lo, static_cast<float>(heights_[k]));
            hi = std::max(hi, static_cast<float>(heights_[k]));
        }
    }
    std::fprintf(file, "P6\n%d %d\n255\n", nx_, nz_);
    std::vector<unsigned char> row(static_cast<std::size_t>(nx_) * 3);
    for (int cz = 0; cz < nz_; ++cz) {
        for (int cx = 0; cx < nx_; ++cx) {
            const std::int16_t* c = &heights_[(static_cast<std::size_t>(cz) * static_cast<std::size_t>(nx_) + static_cast<std::size_t>(cx)) * kLayers];
            unsigned char* px = &row[static_cast<std::size_t>(cx) * 3];
            if (c[0] == kEmpty) {
                px[0] = px[1] = px[2] = 0;
                continue;
            }
            // up is -Y: the higher a surface, the lighter
            const float t = hi > lo ? (hi - static_cast<float>(c[0])) / (hi - lo) : 0.5f;
            const auto grey = static_cast<unsigned char>(60.0f + 170.0f * t);
            if (c[1] != kEmpty && static_cast<float>(c[1]) - static_cast<float>(c[0]) > gap) {
                px[0] = static_cast<unsigned char>(std::min(255, grey + 80));
                px[1] = px[2] = static_cast<unsigned char>(grey / 4);
            } else {
                px[0] = px[1] = px[2] = grey;
            }
        }
        std::fwrite(row.data(), 1, row.size(), file);
    }
    std::fclose(file);
    return true;
}

// ---- the drops ---------------------------------------------------------------------------------------------------------------------------------------------------------

// The intensity's scale (re-based 2026-12-01: the old lowest was too heavy in play): the count goes with its square, so the low half steps finely; 0.5 is a little
// lighter than the old 0.1 (rain 1,725 drops, snow 1,150) and 1.0 is rain 6,000, snow 4,000.
Box box_for(const Precipitation& what) {
    const float i = clampf(what.intensity, 0.0f, 1.0f);
    if (what.kind == kSnow) {
        return {1600.0f, 900.0f, 1300.0f, static_cast<int>(200.0f + 3800.0f * i * i)};
    }
    return {1800.0f, 1100.0f, 1500.0f, static_cast<int>(300.0f + 5700.0f * i * i)};
}

namespace {

void build_rain(const Precipitation& what, const Camera& cam, const Cover* cover, std::vector<OtHalVertex>& out) {
    const Box box = box_for(what);
    const float width = box.half_width * 2.0f;
    const float top_y = cam.position[1] - box.top;
    const float speed = 900.0f;
    const float slant = clampf(what.wind, -1.0f, 1.0f) * 0.45f;   // x moved per unit fallen
    const float scale = cam.height / 480.0f;
    const float i = clampf(what.intensity, 0.0f, 1.0f);
    const float bright = 0.28f + 0.72f * clampf(what.ambient, 0.0f, 1.0f);
    const float head_alpha = clampf(0.25f + 0.35f * i, 0.0f, 0.85f);
    const float t = static_cast<float>(what.seconds);
    // the direction a drop moves, and its streak's length (the streak is the distance it falls in about a thirtieth of a second, so it looks the same at any frame rate)
    const float vlen = std::sqrt(1.0f + slant * slant);
    const float dir_x = slant / vlen;
    const float dir_y = 1.0f / vlen;
    out.reserve(out.size() + static_cast<std::size_t>(box.drops) * 6);
    int splashes = 0;
    for (int d = 0; d < box.drops; ++d) {
        const auto n = static_cast<std::uint32_t>(d);
        const float bx = draw_of(n, 0) * width;
        const float bz = draw_of(n, 1) * width;
        const float phase = draw_of(n, 2);
        const float rate = speed * (0.9f + 0.2f * draw_of(n, 3));
        const float frac = positive_mod(phase + t * rate / box.depth, 1.0f);
        const float column_x = cam.position[0] + positive_mod(bx - cam.position[0] + box.half_width, width) - box.half_width;
        const float column_z = cam.position[2] + positive_mod(bz - cam.position[2] + box.half_width, width) - box.half_width;
        const float fallen = frac * box.depth;
        const float wx = column_x + slant * fallen;
        const float wy = top_y + fallen;
        const float wz = column_z;
        const float length = 90.0f + 60.0f * draw_of(n, 4);
        // the first surface below the top of the box stops the drop; under a roof nothing falls
        const float floor_y = cover != nullptr ? cover->surface_below(wx, top_y, wz) : Cover::kNone;
        const float far_x = wx - cam.position[0];
        const float far_z = wz - cam.position[2];
        const float distance = std::sqrt(far_x * far_x + far_z * far_z);
        const float fade = 1.0f - smooth((distance / box.half_width - 0.6f) / 0.4f);

        if (wy < floor_y && fade > 0.0f) {
            float bottom = wy + length * dir_y;
            float bottom_x = wx + length * dir_x;
            if (bottom > floor_y) {
                // the streak ends where the drop meets the surface
                const float keep = (floor_y - wy) / (bottom - wy);
                bottom = floor_y;
                bottom_x = wx + (bottom_x - wx) * keep;
            }
            Projected head{}, tail{};
            if (project(cam, wx, wy, wz, 40.0f, head) && project(cam, bottom_x, bottom, wz, 40.0f, tail) && (on_screen(cam, head.x, head.y, 64.0f) || on_screen(cam, tail.x, tail.y, 64.0f))) {
                float sx = tail.x - head.x;
                float sy = tail.y - head.y;
                float len = std::sqrt(sx * sx + sy * sy);
                if (len < 0.25f) {
                    sx = 0.0f;
                    sy = 1.0f;
                    len = 1.0f;
                }
                // half a pixel's width at least, so a far drop is a faint line and not nothing
                const float half = std::max(0.55f * scale, 0.55f * cam.focal / head.depth);
                const float px = -sy / len * half;
                const float py = sx / len * half;
                const float closeness = smooth((head.depth - 60.0f) / 260.0f);
                const float a = head_alpha * fade * closeness;
                const std::uint32_t tail_colour = colour(0.78f * bright, 0.84f * bright, 0.95f * bright, a);
                const std::uint32_t head_colour = colour(0.78f * bright, 0.84f * bright, 0.95f * bright, 0.0f);
                OtHalVertex h0 = vertex(head, head_colour);
                OtHalVertex h1 = h0;
                h0.x += px; h0.y += py;
                h1.x -= px; h1.y -= py;
                OtHalVertex t0 = vertex(tail, tail_colour);
                OtHalVertex t1 = t0;
                t0.x += px; t0.y += py;
                t1.x -= px; t1.y -= py;
                triangle(out, h0, h1, t0);
                triangle(out, h1, t1, t0);
            }
        }

        // a ring where the drop meets the surface, for a third of the drops near the camera, while the drop's hit is recent
        if (cover != nullptr && floor_y < Cover::kNone && (n % 4u) == 0u && distance < 1400.0f && splashes < 420 && floor_y > top_y && floor_y < top_y + box.depth) {
            const float hit = (floor_y - top_y) / box.depth;
            const float since = positive_mod(frac - hit, 1.0f) * box.depth / rate;
            constexpr float kLife = 0.22f;
            if (since < kLife) {
                const float age = since / kLife;
                const float hx = column_x + slant * (floor_y - top_y);
                const float radius = 5.0f + 34.0f * age;
                const float a = 0.22f * (1.0f - age) * (1.0f - smooth((distance / 1400.0f - 0.5f) / 0.5f));
                Projected p[16];
                bool ok = a > 0.01f;
                constexpr int kSides = 8;
                for (int s = 0; s < kSides && ok; ++s) {
                    const float angle = 6.2831853f * static_cast<float>(s) / kSides;
                    const float ca = std::cos(angle), sa = std::sin(angle);
                    // a ring flattened in the picture only by perspective: it lies on the ground
                    ok = project(cam, hx + ca * radius, floor_y - 2.0f, wz + sa * radius, 40.0f, p[s]) &&
                         project(cam, hx + ca * radius * 0.78f, floor_y - 2.0f, wz + sa * radius * 0.78f, 40.0f, p[kSides + s]);
                }
                if (ok) {
                    ++splashes;
                    const std::uint32_t c = colour(0.80f * bright, 0.86f * bright, 0.95f * bright, a);
                    for (int s = 0; s < kSides; ++s) {
                        const int q = (s + 1) % kSides;
                        const OtHalVertex o0 = vertex(p[s], c, 1.004f), o1 = vertex(p[q], c, 1.004f);
                        const OtHalVertex i0 = vertex(p[kSides + s], c, 1.004f), i1 = vertex(p[kSides + q], c, 1.004f);
                        triangle(out, o0, o1, i0);
                        triangle(out, o1, i1, i0);
                    }
                }
            }
        }
    }
}

void build_snow(const Precipitation& what, const Camera& cam, const Cover* cover, std::vector<OtHalVertex>& out) {
    const Box box = box_for(what);
    const float width = box.half_width * 2.0f;
    const float top_y = cam.position[1] - box.top;
    const float drift = clampf(what.wind, -1.0f, 1.0f) * 0.35f;   // x moved per unit fallen
    const float scale = cam.height / 480.0f;
    const float i = clampf(what.intensity, 0.0f, 1.0f);
    const float bright = 0.45f + 0.55f * clampf(what.ambient, 0.0f, 1.0f);
    const float t = static_cast<float>(what.seconds);
    out.reserve(out.size() + static_cast<std::size_t>(box.drops) * 12);
    for (int d = 0; d < box.drops; ++d) {
        const auto n = static_cast<std::uint32_t>(d);
        const float bx = draw_of(n, 0) * width;
        const float bz = draw_of(n, 1) * width;
        const float phase = draw_of(n, 2);
        const float rate = (95.0f + 70.0f * draw_of(n, 3)) * (0.8f + 0.4f * i);
        const float frac = positive_mod(phase + t * rate / box.depth, 1.0f);
        const float column_x = cam.position[0] + positive_mod(bx - cam.position[0] + box.half_width, width) - box.half_width;
        const float column_z = cam.position[2] + positive_mod(bz - cam.position[2] + box.half_width, width) - box.half_width;
        const float fallen = frac * box.depth;
        const float sway = 6.2831853f * (t * (0.25f + 0.25f * draw_of(n, 5)) + draw_of(n, 6));
        const float wx = column_x + drift * fallen + 34.0f * std::sin(sway);
        const float wy = top_y + fallen;
        const float wz = column_z + 34.0f * std::cos(sway * 0.83f);
        const float floor_y = cover != nullptr ? cover->surface_below(wx, top_y, wz) : Cover::kNone;
        if (!(wy < floor_y)) {
            continue;
        }
        const float far_x = wx - cam.position[0];
        const float far_z = wz - cam.position[2];
        const float distance = std::sqrt(far_x * far_x + far_z * far_z);
        const float fade = 1.0f - smooth((distance / box.half_width - 0.6f) / 0.4f);
        // a flake settles into the ground softly: it fades over its last stretch
        const float landing = floor_y < Cover::kNone ? smooth((floor_y - wy) / 120.0f) : 1.0f;
        Projected p{};
        if (fade <= 0.0f || !project(cam, wx, wy, wz, 40.0f, p) || !on_screen(cam, p.x, p.y, 16.0f)) {
            continue;
        }
        const float radius_units = (3.0f + 3.5f * draw_of(n, 4)) * (0.8f + 0.5f * i);
        const float r = std::max(1.1f * scale, radius_units * cam.focal / p.depth);
        const float a = (0.95f * fade * landing * smooth((p.depth - 40.0f) / 200.0f));
        if (a < 0.02f) {
            continue;
        }
        const std::uint32_t middle = colour(0.93f * bright, 0.95f * bright, 1.0f * bright, a);
        const std::uint32_t rim = colour(0.93f * bright, 0.95f * bright, 1.0f * bright, 0.0f);
        const OtHalVertex centre = vertex(p, middle);
        OtHalVertex east = vertex(p, rim), south = east, west = east, north = east;
        east.x += r;
        west.x -= r;
        south.y += r;
        north.y -= r;
        triangle(out, centre, east, south);
        triangle(out, centre, south, west);
        triangle(out, centre, west, north);
        triangle(out, centre, north, east);
    }
}

}  // namespace

void build_precipitation(const Precipitation& what, const Camera& camera, const Cover* cover, std::vector<OtHalVertex>& out) {
    if (!(camera.focal > 0.0f)) {
        return;
    }
    const Cover* use = cover != nullptr && cover->built() ? cover : nullptr;
    if (what.kind == kRain) {
        build_rain(what, camera, use, out);
    } else if (what.kind == kSnow) {
        build_snow(what, camera, use, out);
    }
}

}  // namespace opentony::runtime::weather
