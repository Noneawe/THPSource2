#include "weather_guest.hpp"

#include "collision_views.hpp"

#include <algorithm>
#include <array>
#include <vector>

namespace opentony::runtime::weather {

using namespace opentony::runtime::collision::views;

namespace {

constexpr Word kEnvironmentList = 0x0056db28;   // PsxEnvironmentObjectListHead

}  // namespace

std::uint32_t environment_head(RetailMemory& memory) { return read_scalar<Word>(memory, kEnvironmentList); }

bool collect_cover(RetailMemory& memory, Cover& cover) {
    struct Face {
        std::array<float, 9> corner;
    };
    std::vector<Face> faces;
    float lo_x = 1.0e30f, lo_z = 1.0e30f, hi_x = -1.0e30f, hi_z = -1.0e30f;
    int guard = 0;
    for (Word at = read_scalar<Word>(memory, kEnvironmentList); at != 0 && guard < 20000; at = RuntimeCollisionObjectView(memory, at).collision_next().address, ++guard) {
        const RuntimeCollisionObjectView item(memory, at);
        const Word model = model_of(memory, item);
        if (model == 0) {
            continue;
        }
        const CollisionModelDataHeaderView header(memory, model);
        const Word vertex_count = header.vertex_count();
        const Word face_count = header.face_count();
        if (vertex_count == 0 || vertex_count > 4096 || face_count == 0 || face_count > 40000) {
            continue;
        }
        float origin[3];
        for (Word k = 0; k < 3; ++k) {
            origin[k] = static_cast<float>(static_cast<std::int32_t>(item.position_q12(k))) / 4096.0f;
        }
        const Word vertices = model + static_cast<Word>(guest::kCollisionModelDataHeaderSize);
        Word face = vertices + 8 * (Word{header.normal_count()} + vertex_count);
        for (Word n = face_count; n != 0; --n) {
            const CollisionFacePrefixView record(memory, face);
            const Word stride = face_stride(record);
            if (stride == 0) {
                break;
            }
            face += stride;
            // a trigger face (0x20000) or a face that is only 0x10000 is a zone, not a surface
            const Word surface = record.surface_flags();
            if ((surface & 0x2u) != 0 || surface == 0x1u) {
                continue;
            }
            const bool quad = (record.base_flags() & 0x10u) == 0;
            float corner[4][3];
            const Word count = quad ? 4 : 3;
            bool ok = true;
            for (Word c = 0; c < count; ++c) {
                const Word index = record.vertex_indices(c);
                if (index >= vertex_count) {
                    ok = false;
                    break;
                }
                const CollisionVertexRecordView v(memory, vertices + 8 * index);
                for (Word k = 0; k < 3; ++k) {
                    corner[c][k] = static_cast<float>(component(v, k)) + origin[k];
                }
            }
            if (!ok) {
                continue;
            }
            // a quad's corners go 0, 1, 3, 2 around it
            const auto add = [&](int a, int b, int c) {
                Face f;
                const int pick[3] = {a, b, c};
                for (int k = 0; k < 3; ++k) {
                    for (int j = 0; j < 3; ++j) {
                        f.corner[static_cast<std::size_t>(k * 3 + j)] = corner[pick[k]][j];
                    }
                    lo_x = std::min(lo_x, corner[pick[k]][0]);
                    hi_x = std::max(hi_x, corner[pick[k]][0]);
                    lo_z = std::min(lo_z, corner[pick[k]][2]);
                    hi_z = std::max(hi_z, corner[pick[k]][2]);
                }
                faces.push_back(f);
            };
            add(0, 1, 2);
            if (quad) {
                add(1, 3, 2);
            }
        }
    }
    if (faces.empty()) {
        return false;
    }
    cover.begin(lo_x - 128.0f, lo_z - 128.0f, hi_x + 128.0f, hi_z + 128.0f, 128.0f);
    for (const Face& f : faces) {
        cover.add_triangle(&f.corner[0], &f.corner[3], &f.corner[6]);
    }
    cover.finish();
    return true;
}

}  // namespace opentony::runtime::weather
