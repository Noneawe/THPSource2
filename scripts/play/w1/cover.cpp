// Weather W1 step 5: what share of each level's floor has a face above it (roof, ceiling, bridge, overhang)?
// build: scripts/play/w1/cover.sh   run: build/w1/cover FILE.PSX [spacing in world units, default 100]
// Floor = collision faces whose normal points up (-y in the game's y-down world, slope under 60 degrees). Samples on a world grid, each a surface point; a vertical segment
// from 30 units above it to 30000 units above it that meets any collision face (either side) marks it covered. Heights of the first face above go in the histogram.
#include "psx_collision.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <unordered_map>
#include <vector>

using namespace opentony::assets;

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: cover FILE.PSX [spacing]\n");
        return 2;
    }
    const double spacing = argc > 2 ? std::atof(argv[2]) : 100.0;
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<char> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<std::byte> bytes(raw.size());
    std::memcpy(bytes.data(), raw.data(), raw.size());
    const PsxArchive archive = PsxArchive::parse(bytes, argv[1]);
    const PsxCollisionWorld world = PsxCollisionWorld::build(archive);
    const double kUnit = 4096.0;
    std::size_t floor_faces = 0, samples = 0, covered = 0;
    std::array<std::size_t, 6> height_bins{};   // first face above: <100, <300, <600, <1500, <5000, higher (units)
    double minx = 1e30, maxx = -1e30, minz = 1e30, maxz = -1e30, area_all = 0;
    for (const auto& f : world.faces()) {
        const double ny = f.normal[1];
        if (ny > -0.5 * 4096.0) continue;   // up is -y
        ++floor_faces;
        const int tris = f.vertex_count == 4 ? 2 : 1;
        for (int t = 0; t < tris; ++t) {
            const std::array<int, 3> idx = t == 0 ? std::array<int, 3>{0, 1, 2} : std::array<int, 3>{0, 2, 3};
            double p[3][3];
            for (int k = 0; k < 3; ++k)
                for (int c = 0; c < 3; ++c) p[k][c] = f.vertices[idx[k]][c] / kUnit;
            const double x0 = std::min({p[0][0], p[1][0], p[2][0]}), x1 = std::max({p[0][0], p[1][0], p[2][0]});
            const double z0 = std::min({p[0][2], p[1][2], p[2][2]}), z1 = std::max({p[0][2], p[1][2], p[2][2]});
            const double det = (p[1][2] - p[2][2]) * (p[0][0] - p[2][0]) + (p[2][0] - p[1][0]) * (p[0][2] - p[2][2]);
            if (std::fabs(det) < 1e-9) continue;
            for (double x = std::ceil(x0 / spacing) * spacing; x <= x1; x += spacing) {
                for (double z = std::ceil(z0 / spacing) * spacing; z <= z1; z += spacing) {
                    const double l0 = ((p[1][2] - p[2][2]) * (x - p[2][0]) + (p[2][0] - p[1][0]) * (z - p[2][2])) / det;
                    const double l1 = ((p[2][2] - p[0][2]) * (x - p[2][0]) + (p[0][0] - p[2][0]) * (z - p[2][2])) / det;
                    const double l2 = 1.0 - l0 - l1;
                    if (l0 < 0 || l1 < 0 || l2 < 0) continue;
                    const double y = l0 * p[0][1] + l1 * p[1][1] + l2 * p[2][1];
                    ++samples;
                    minx = std::min(minx, x); maxx = std::max(maxx, x); minz = std::min(minz, z); maxz = std::max(maxz, z);
                    const std::array<std::int32_t, 3> from{static_cast<std::int32_t>(x * kUnit), static_cast<std::int32_t>((y - 30.0) * kUnit), static_cast<std::int32_t>(z * kUnit)};
                    const std::array<std::int32_t, 3> to{from[0], static_cast<std::int32_t>(std::max((y - 30000.0) * kUnit, -2147483000.0)), from[2]};
                    const auto hit = world.trace_segment(from, to);
                    if (hit) {
                        ++covered;
                        const double rise = (from[1] - hit->position[1]) / kUnit + 30.0;
                        ++height_bins[rise < 100 ? 0 : rise < 300 ? 1 : rise < 600 ? 2 : rise < 1500 ? 3 : rise < 5000 ? 4 : 5];
                    }
                }
            }
        }
    }
    (void)area_all;
    // ---- the visual mesh: every object's every face (no rotation applied: object angles are not decoded here), as triangles gridded in x/z; a floor sample is "under a roof"
    // when a face lies above it (within `kReach` units) in its cell. Collision leaves out what a skater can never touch (most roofs), the picture does not.
    constexpr double kReach = 3000.0;
    std::unordered_map<long long, std::vector<float>> above;   // cell -> y of every face over it
    auto key = [&](long long ix, long long iz) { return ix * 1000003LL + iz; };
    std::size_t visual_faces = 0;
    for (const auto& obj : archive.objects()) {
        if (obj.model_index >= archive.models().size()) continue;
        const auto& model = archive.models()[obj.model_index];
        for (const auto& f : model.faces) {
            const int n = (f.flags & 0x0010U) != 0 ? 3 : 4;
            const std::array<int, 4> order = n == 3 ? std::array<int, 4>{0, 1, 2, 3} : std::array<int, 4>{0, 2, 3, 1};
            double p[4][3];
            bool ok = true;
            for (int k = 0; k < n; ++k) {
                const auto vi = f.vertex_indices[order[k]];
                if (vi >= model.vertices.size()) { ok = false; break; }
                for (int c = 0; c < 3; ++c) p[k][c] = obj.position[c] / kUnit + model.vertices[vi][c];
            }
            if (!ok) continue;
            ++visual_faces;
            for (int t = 0; t + 2 < n + (n == 4 ? 0 : 0) && t < n - 2; ++t) {
                const double* a = p[0]; const double* b = p[t + 1]; const double* c = p[t + 2];
                const double det = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]);
                if (std::fabs(det) < 1e-6) continue;
                const double x0 = std::min({a[0], b[0], c[0]}), x1 = std::max({a[0], b[0], c[0]});
                const double z0 = std::min({a[2], b[2], c[2]}), z1 = std::max({a[2], b[2], c[2]});
                for (double x = std::ceil(x0 / spacing) * spacing; x <= x1; x += spacing)
                    for (double z = std::ceil(z0 / spacing) * spacing; z <= z1; z += spacing) {
                        const double l0 = ((b[2] - c[2]) * (x - c[0]) + (c[0] - b[0]) * (z - c[2])) / det;
                        const double l1 = ((c[2] - a[2]) * (x - c[0]) + (a[0] - c[0]) * (z - c[2])) / det;
                        const double l2 = 1.0 - l0 - l1;
                        if (l0 < 0 || l1 < 0 || l2 < 0) continue;
                        above[key(std::llround(x / spacing), std::llround(z / spacing))].push_back(static_cast<float>(l0 * a[1] + l1 * b[1] + l2 * c[1]));
                    }
            }
        }
    }
    std::size_t vis_samples = 0, vis_covered = 0;
    std::array<std::size_t, 6> vis_bins{};
    for (const auto& f : world.faces()) {
        if (f.normal[1] > -0.5 * 4096.0) continue;
        const int tris = f.vertex_count == 4 ? 2 : 1;
        for (int t = 0; t < tris; ++t) {
            const std::array<int, 3> idx = t == 0 ? std::array<int, 3>{0, 1, 2} : std::array<int, 3>{0, 2, 3};
            double p[3][3];
            for (int k = 0; k < 3; ++k) for (int c = 0; c < 3; ++c) p[k][c] = f.vertices[idx[k]][c] / kUnit;
            const double det = (p[1][2] - p[2][2]) * (p[0][0] - p[2][0]) + (p[2][0] - p[1][0]) * (p[0][2] - p[2][2]);
            if (std::fabs(det) < 1e-9) continue;
            const double x0 = std::min({p[0][0], p[1][0], p[2][0]}), x1 = std::max({p[0][0], p[1][0], p[2][0]});
            const double z0 = std::min({p[0][2], p[1][2], p[2][2]}), z1 = std::max({p[0][2], p[1][2], p[2][2]});
            for (double x = std::ceil(x0 / spacing) * spacing; x <= x1; x += spacing)
                for (double z = std::ceil(z0 / spacing) * spacing; z <= z1; z += spacing) {
                    const double l0 = ((p[1][2] - p[2][2]) * (x - p[2][0]) + (p[2][0] - p[1][0]) * (z - p[2][2])) / det;
                    const double l1 = ((p[2][2] - p[0][2]) * (x - p[2][0]) + (p[0][0] - p[2][0]) * (z - p[2][2])) / det;
                    if (l0 < 0 || l1 < 0 || 1.0 - l0 - l1 < 0) continue;
                    const double y = l0 * p[0][1] + l1 * p[1][1] + (1.0 - l0 - l1) * p[2][1];
                    ++vis_samples;
                    double nearest = 1e30;   // the closest face above (smallest rise over 30 units)
                    auto it = above.find(key(std::llround(x / spacing), std::llround(z / spacing)));
                    if (it != above.end())
                        for (const float fy : it->second) { const double rise = y - fy; if (rise > 30.0 && rise < nearest) nearest = rise; }
                    if (nearest <= kReach) {
                        ++vis_covered;
                        ++vis_bins[nearest < 100 ? 0 : nearest < 300 ? 1 : nearest < 600 ? 2 : nearest < 1500 ? 3 : nearest < 3000 ? 4 : 5];
                    }
                }
        }
    }
    std::printf("  visual mesh (%zu faces, reach %.0f): samples %zu, under a face %zu = %.1f%%; nearest face above: <100 %zu, <300 %zu, <600 %zu, <1500 %zu, <3000 %zu\n", visual_faces, kReach,
                vis_samples, vis_covered, vis_samples ? 100.0 * vis_covered / vis_samples : 0.0, vis_bins[0], vis_bins[1], vis_bins[2], vis_bins[3], vis_bins[4]);
    std::printf("%s: faces %zu, floor faces %zu, samples %zu (spacing %.0f), covered %zu = %.1f%%; first face above: <100 %zu, <300 %zu, <600 %zu, <1500 %zu, <5000 %zu, more %zu; floor x %.0f..%.0f z %.0f..%.0f\n",
                argv[1], world.faces().size(), floor_faces, samples, spacing, covered, samples ? 100.0 * covered / samples : 0.0, height_bins[0], height_bins[1], height_bins[2],
                height_bins[3], height_bins[4], height_bins[5], minx, maxx, minz, maxz);
    return 0;
}
