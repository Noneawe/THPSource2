// Weather (docs/plans weather.md, W5): rain and snow that fall in the world and stop at roofs. Host-side and read-only: the cover map is made from the level's static collision faces
// (read from the game's memory, never written), the drops are a pure function of the game's time and the camera (no state, no random numbers of the game's), and the pass is one
// list of alpha-blended triangles, depth-tested against the world and drawn before the 2D layer. With the option off nothing here runs.
#pragma once

#include "../hal/video.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace opentony::runtime::weather {

// The cover map: from above, which surfaces a level has at each place, so that a drop can be stopped by the first one below it. The world's y points down (up is -Y), so
// "above" is a smaller y. Cells are `cell` units square; each holds up to kLayers surface heights, topmost first. A surface is kept where the middle of a cell is inside a face
// (a rail or a post narrower than a cell makes no roof), faces too steep to stand on are left out, and heights within kMerge of each other are one layer.
class Cover {
public:
    static constexpr int kLayers = 6;
    static constexpr float kMerge = 96.0f;
    static constexpr float kNone = 1.0e9f;   // "no surface below"

    // Starts a map over [min_x, max_x] x [min_z, max_z] (world units). The cell grows when the area would need more than ~1.2 million cells.
    void begin(float min_x, float min_z, float max_x, float max_z, float cell);
    // A face (three corners, world units); the rest of the build is cells touched by it
    void add_triangle(const float a[3], const float b[3], const float c[3]);
    void finish() { built_ = true; }
    void clear();

    [[nodiscard]] bool built() const { return built_; }
    [[nodiscard]] std::size_t faces() const { return faces_; }
    [[nodiscard]] float cell() const { return cell_; }
    // The y of the first surface at or below `y` over (x, z) (kNone when there is none or the place is outside the map)
    [[nodiscard]] float surface_below(float x, float y, float z) const;
    // The y of the topmost surface over (x, z) (kNone when there is none)
    [[nodiscard]] float top(float x, float z) const;
    // Is there a surface over (x, z) at least `gap` above `y`?
    [[nodiscard]] bool covered(float x, float y, float z, float gap = 64.0f) const;
    // How many cells have any surface (a measure of the level, and the share of floor with a roof)
    [[nodiscard]] std::size_t filled_cells() const;
    [[nodiscard]] std::size_t cells() const { return static_cast<std::size_t>(nx_) * static_cast<std::size_t>(nz_); }
    // The share of the cells that have a second layer (something under a roof or a bridge)
    [[nodiscard]] std::size_t stacked_cells() const;
    // W6: the map as the video's atmosphere program reads it (OtHalCover): the topmost surface of each cell, row by row along x, OT_HAL_COVER_NONE where there is none
    [[nodiscard]] int width() const { return nx_; }
    [[nodiscard]] int depth() const { return nz_; }
    [[nodiscard]] float min_x() const { return min_x_; }
    [[nodiscard]] float min_z() const { return min_z_; }
    void top_layer(std::vector<std::int16_t>& out) const;

    // A picture of the map for a check by eye (a binary PPM, one pixel a cell, north up as z grows downward): grey by the topmost surface's height, red where there is ground under a roof
    // (a second layer more than `gap` below the first), black where there is nothing. False when the file cannot be written.
    bool write_image(const char* path, float gap = 150.0f) const;

private:
    void put(int cx, int cz, float y);
    [[nodiscard]] const std::int16_t* column(float x, float z) const;

    bool built_ = false;
    float min_x_ = 0.0f;
    float min_z_ = 0.0f;
    float cell_ = 128.0f;
    int nx_ = 0;
    int nz_ = 0;
    std::size_t faces_ = 0;
    std::vector<std::int16_t> heights_;   // nx * nz * kLayers, ascending y (topmost first); kEmpty ends a column
};

enum Kind : int { kNoPrecipitation = 0, kRain, kSnow };

// What falls and how, read from the atmosphere's state once a scene
struct Precipitation {
    int kind = kNoPrecipitation;
    float intensity = 0.5f;   // 0..1: how many drops and how large
    float wind = 0.0f;        // -1..1: slant (rain) and drift (snow), along the world's x
    float ambient = 1.0f;     // 0..1: how bright the day is (the colour of the drops follows it)
    double seconds = 0.0;     // the game's own time: a pause holds it
};

// The camera of the scene, as the game projects it
struct Camera {
    float position[3] = {0, 0, 0};
    float rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};   // view = rot x (world - position); x right, y down, z forward
    float focal = 384.0f;
    float cx = 320.0f;
    float cy = 240.0f;
    float near_depth = 16.0f;   // the game's near plane: a vertex's depth is near / Z (reversed: 1 is nearest)
    float width = 640.0f;
    float height = 480.0f;
    float shift = 0.0f;         // added to x: the fitted view's offset
};

// The weather's drops as one triangle list (alpha in the colour; depth test against the world, no depth write). Appends to `out`. `cover` may be null (nothing stops a drop).
void build_precipitation(const Precipitation& what, const Camera& camera, const Cover* cover, std::vector<OtHalVertex>& out);

// The box the drops fill around the camera, and the number of them, for the checks and the log
struct Box {
    float half_width;    // the box is [camera - half_width, camera + half_width] in x and z
    float top;           // above the camera (units)
    float depth;         // below the box's top
    int drops;
};
[[nodiscard]] Box box_for(const Precipitation& what);

}  // namespace opentony::runtime::weather
