#ifndef OPENTONY_HAL_VIDEO_H
#define OPENTONY_HAL_VIDEO_H

/* Video service (docs/HAL.md, "Video").
 *
 * Retail builds a PlayStation-style ordering table every frame (libgpu
 * POLY_F3/FT4/GT4, LINE_*, TILE, DR_TPAGE, DR_AREA, plus a PC-only
 * pre-transformed polygon, command 0xB0) and D3D_DrawPolygonList walks it,
 * dispatching each packet through D3DPrimitiveDispatchTable to Direct3D 7
 * DrawPrimitive calls on pre-transformed vertices.
 *
 * The HAL does not see the ordering table. The adapter walks it and
 * flattens every packet into draw calls on pre-transformed vertices with an
 * explicit render state: the primitive stream. The stream is what the
 * primitive-stream oracle compares, retail against HAL, call by call.
 * Textures, palettes and sprites are uploaded through the same backend;
 * present ends the frame. */

#include "hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One pre-transformed vertex: screen-space position, reciprocal W for
 * perspective-correct texturing, colour and fog, texture coordinates.
 * The layout of a Direct3D 7 D3DTLVERTEX, which is what retail submits. */
typedef struct OtHalVertex {
    float x; /* pixels, render-target space */
    float y;
    float z;   /* depth, 0 (near) .. 1 (far) */
    float rhw; /* 1 / w */
    uint32_t color;    /* 0xAARRGGBB diffuse */
    uint32_t specular; /* 0xAARRGGBB; alpha is the fog factor (255 = no fog) */
    float u;
    float v;
} OtHalVertex;

enum OtHalTopology {
    OT_HAL_TRIANGLES = 0,
    OT_HAL_TRIANGLE_STRIP = 1,
    OT_HAL_TRIANGLE_FAN = 2,
    OT_HAL_LINES = 3,
    OT_HAL_LINE_STRIP = 4
};

/* Fixed-function blending: result = op(src_factor * F, dst_factor * B),
 * F = incoming fragment, B = framebuffer. General enough for both the
 * PlayStation modes and what retail Direct3D actually programs for them
 * (which only approximates some: its "subtract" is B * (1 - F)). */
enum OtHalBlendFactor {
    OT_HAL_FACTOR_ZERO = 0,
    OT_HAL_FACTOR_ONE = 1,
    OT_HAL_FACTOR_SRC_COLOR = 2,
    OT_HAL_FACTOR_INV_SRC_COLOR = 3,
    OT_HAL_FACTOR_SRC_ALPHA = 4,
    OT_HAL_FACTOR_INV_SRC_ALPHA = 5,
    OT_HAL_FACTOR_DST_COLOR = 6,
    OT_HAL_FACTOR_INV_DST_COLOR = 7,
    OT_HAL_FACTOR_DST_ALPHA = 8,
    OT_HAL_FACTOR_INV_DST_ALPHA = 9
};

enum OtHalBlendOp {
    OT_HAL_BLEND_OP_ADD = 0,         /* src + dst */
    OT_HAL_BLEND_OP_SUBTRACT = 1,    /* src - dst */
    OT_HAL_BLEND_OP_REV_SUBTRACT = 2 /* dst - src */
};

/* PlayStation semi-transparency modes (DR_TPAGE abr) as presets for
 * ot_hal_blend_preset. B = framebuffer, F = incoming fragment. */
enum OtHalBlend {
    OT_HAL_BLEND_OPAQUE = 0,
    OT_HAL_BLEND_HALF = 1,         /* 0.5 B + 0.5 F */
    OT_HAL_BLEND_ADD = 2,          /* B + F */
    OT_HAL_BLEND_SUBTRACT = 3,     /* B - F */
    OT_HAL_BLEND_ADD_QUARTER = 4,  /* B + 0.25 F */
    OT_HAL_BLEND_ALPHA = 5         /* (1 - a) B + a F */
};

enum OtHalDrawFlags {
    OT_HAL_DRAW_DEPTH_TEST = 1u << 0, /* pass when z <= stored z (>= with DEPTH_GREATER) */
    OT_HAL_DRAW_DEPTH_WRITE = 1u << 1,
    OT_HAL_DRAW_ALPHA_TEST = 1u << 2, /* discard alpha <= alpha_ref (PSX colour key: ref 0) */
    OT_HAL_DRAW_FILTER = 1u << 3,     /* bilinear; nearest otherwise */
    OT_HAL_DRAW_WRAP = 1u << 4,       /* repeat; clamp otherwise */
    OT_HAL_DRAW_FOG = 1u << 5,
    OT_HAL_DRAW_MODULATE = 1u << 6,   /* texture x colour; texture only otherwise */
    OT_HAL_DRAW_BLEND = 1u << 7,      /* use the blend fields; opaque otherwise */
    OT_HAL_DRAW_FLAT = 1u << 8,       /* one colour per triangle (its first vertex) */
    OT_HAL_DRAW_PERSPECTIVE = 1u << 9, /* perspective-correct texturing from rhw; affine otherwise */
    OT_HAL_DRAW_DEPTH_GREATER = 1u << 10, /* reversed depth: pass when z >= stored z (retail clears to 0) */
    OT_HAL_DRAW_MODULATE_2X = 1u << 11,   /* with MODULATE: texture x colour x 2 (the PlayStation's blend: 0x80 is the texture as it is) */
    OT_HAL_DRAW_ATMOSPHERE = 1u << 12,    /* a world draw of a level with the atmosphere on (weather.md): the vertex colour is the light before the fog, the specular alpha is
                                             255 minus the fog amount, and the class (OtHalAtmosphereClass << OT_HAL_ATMOSPHERE_CLASS_SHIFT) says which grade it gets.
                                             Backends without an atmosphere program draw it as a plain draw */
    OT_HAL_DRAW_ATMOSPHERE_CLASS_MASK = 3u << 13
};
#define OT_HAL_ATMOSPHERE_CLASS_SHIFT 13

enum OtHalAtmosphereClass {
    OT_HAL_ATMOSPHERE_WORLD = 0,  /* the level's own geometry and objects: painted vertex colours */
    OT_HAL_ATMOSPHERE_SKY = 1,    /* the sky models and distant scenery (the no-fog bit) */
    OT_HAL_ATMOSPHERE_SKATER = 2  /* lit by the game's light matrix: the skater */
};

/* What an atmosphere draw is graded with (the host evaluates the clock and the weather into it once a scene; `serial` changes with each new look). Per class, `grade` is
 * {gain r, gain g, gain b, gamma} and `tone` {saturation, floor, 0, 0}: light' = max(pow(light, gamma) * gain, floor), pulled toward its own grey by the saturation.
 * Identity (gain 1, gamma 1, saturation 1, floor 0) leaves the light as it is. The fog colour mixes in after the grade, per pixel, by the vertex's fog amount or the haze's. */
typedef struct OtHalAtmosphere {
    uint32_t serial;
    float grade[3][4];  /* by OtHalAtmosphereClass */
    float tone[3][4];
    float fog[4];       /* r, g, b of the fog colour (0..1), haze strength 0..1: fog nearer than the level's, never further */
    float distance;     /* fog distance of a pixel = w * distance (1 = the far plane): the fog's own scale (far edge / (span x fog yon scale)) */
    /* W4, night lights. `lit`: {on, off dimming, gain, lamp strength}. A texture on the lit list (the program's own list: sdl_video_gl.cpp) has its bright texels left out of the
     * grade, by `on` (1 at the level's own hour, so Default is the art as it is; each texture comes on a little earlier or later than the rest); with `off dimming` they are
     * dimmed when the lights are off (a car's headlights by day), and `gain` adds to them. Lamp strength is how much light the level's lit faces throw on what is near them
     * (0: none). `view_pos` (the camera, world units), `view_inv` (the inverse of the view matrix, one row each) and `projection` ({focal, cx, cy, sky y stretch}) give a pixel its place in the
     * world (weather.md, W1: world = cam + R^-1 ((x - cx) / rhw, (y - cy) / rhw, f / rhw)); `level` is the game's number, or -1 when the scene has none. The sky models are
     * stretched by the fourth word in the camera's y before their projection (1.15 in retail; 0 or 1: none): the direction of the model a pixel shows is R^-1 (x - cx, (y - cy) /
     * stretch, f). */
    float lit[4];
    float view_pos[4];
    float view_inv[3][4];
    float projection[4];
    int32_t level;
    /* W3 follow-up, the sky behind the sky models: a gradient by elevation from `sky_horizon` (rgb; the clear colour) at the horizon and below to `sky_zenith` (rgb) overhead,
     * smoothstep over 0..40 degrees (0.698 rad; up is -Y). The host draws it after the clear; the program fades the edges of the sky models' band into it. `sky_horizon[3]` 1:
     * this level's sky class is only its sky models (no distant scenery), so they may be recoloured and their band's edges faded; `sky_zenith[3]`: how far the sky models'
     * texels are turned grey before the grade (0..1). All zero at the level's own hour. */
    float sky_horizon[4];
    float sky_zenith[4];
    /* W6, the ground answers the weather. `surface`: {wet 0..1, snow cover 0..1, ripples 0..1 (it is raining now), the game's seconds (a pause holds them, wrapped at an hour)};
     * all zero: nothing (W5's picture). Only the world class of a projected draw that is not additive or subtractive takes it, and only with the level's cover map (OtHalCover) given: a pixel under a
     * surface of the map more than a roof's height above it stays dry and bare. `reflect`: rgb of the sky the wet ground shows at a grazing angle. */
    float surface[4];
    float reflect[4];
} OtHalAtmosphere;

/* W6: the level's cover map for the atmosphere program, given once a level (weather.md, W5's map): the height of the topmost surface over each cell of a grid on the world's
 * x and z (the world's y points down: a smaller y is higher), OT_HAL_COVER_NONE where there is none. The video copies it; `top` need not outlive the call. */
#define OT_HAL_COVER_NONE 0x7fff
typedef struct OtHalCover {
    int32_t level;      /* the game's level number the map is of (OtHalAtmosphere.level) */
    int32_t width;      /* cells along x */
    int32_t height;     /* cells along z */
    float min_x;        /* the world x and z of cell (0, 0)'s corner */
    float min_z;
    float cell;         /* a cell's side, world units */
    const int16_t *top; /* width x height heights, row by row along x */
} OtHalCover;

typedef struct OtHalDrawState {
    OtHalHandle texture;  /* OT_HAL_INVALID_HANDLE = untextured */
    uint32_t flags;       /* OtHalDrawFlags */
    uint8_t src_factor;   /* OtHalBlendFactor, with OT_HAL_DRAW_BLEND */
    uint8_t dst_factor;
    uint8_t blend_op;     /* OtHalBlendOp */
    uint8_t alpha_ref;    /* with OT_HAL_DRAW_ALPHA_TEST */
    uint32_t fog_color;   /* 0x00RRGGBB, with OT_HAL_DRAW_FOG */
} OtHalDrawState;

/* Fills the blend fields and OT_HAL_DRAW_BLEND of `state` for a PlayStation
 * mode. HALF and ADD_QUARTER weight F by the source alpha the caller puts in
 * the vertex colours (0x80 / 0x40), as the PSX GPU weights by 0.5 / 0.25. */
void OT_HAL_CALL ot_hal_blend_preset(OtHalDrawState *state, uint32_t blend);

enum OtHalPixelFormat {
    OT_HAL_PIXEL_ARGB8888 = 1, /* uint32 0xAARRGGBB */
    OT_HAL_PIXEL_ARGB1555 = 2, /* uint16; retail texture surfaces */
    OT_HAL_PIXEL_ARGB4444 = 3,
    OT_HAL_PIXEL_RGB565 = 4,
    OT_HAL_PIXEL_INDEX8 = 5,   /* uint8 into a palette */
    OT_HAL_PIXEL_INDEX4 = 6    /* two texels per byte, low nibble first */
};

typedef struct OtHalTextureDesc {
    int32_t width;
    int32_t height;
    uint32_t format;     /* OtHalPixelFormat */
    OtHalHandle palette; /* indexed formats only */
} OtHalTextureDesc;

/* Mode of the render target / output. */
typedef struct OtHalVideoMode {
    int32_t width;
    int32_t height;
    uint32_t bits_per_pixel; /* 16 or 32; the presentation format */
    uint32_t fullscreen;
    uint32_t vsync;
} OtHalVideoMode;

/* A CPU image, for screenshots and the image oracle. */
typedef struct OtHalImage {
    int32_t width;
    int32_t height;
    int32_t pitch;   /* bytes per row */
    uint32_t format; /* OtHalPixelFormat */
    void *pixels;
} OtHalImage;

enum OtHalClearFlags {
    OT_HAL_CLEAR_COLOR = 1u << 0,
    OT_HAL_CLEAR_DEPTH = 1u << 1
};

typedef struct OtHalVideoBackend {
    const char *name;
    /* Uses the window service's window. 1 on success. */
    int(OT_HAL_CALL *init)(const OtHalVideoMode *mode);
    void(OT_HAL_CALL *shutdown)(void);
    int(OT_HAL_CALL *set_mode)(const OtHalVideoMode *mode);
    /* Modes the output supports; returns the total count, writes at most `capacity`. */
    uint32_t(OT_HAL_CALL *enumerate_modes)(OtHalVideoMode *modes, uint32_t capacity);

    /* Textures and palettes. `pixels` rows are `pitch` bytes apart. */
    OtHalHandle(OT_HAL_CALL *texture_create)(const OtHalTextureDesc *desc);
    void(OT_HAL_CALL *texture_update)(OtHalHandle texture, const OtHalRect *area, const void *pixels, int32_t pitch);
    void(OT_HAL_CALL *texture_destroy)(OtHalHandle texture);
    /* `colors` are 0xAARRGGBB; count is 16 or 256. Textures that use the
     * palette see the change from the next draw on. */
    OtHalHandle(OT_HAL_CALL *palette_create)(uint32_t count);
    void(OT_HAL_CALL *palette_update)(OtHalHandle palette, uint32_t first, uint32_t count, const uint32_t *colors);
    void(OT_HAL_CALL *palette_destroy)(OtHalHandle palette);

    /* Frame. */
    void(OT_HAL_CALL *begin_frame)(void);
    void(OT_HAL_CALL *clear)(uint32_t flags, uint32_t color, float depth, const OtHalRect *area /* 0 = all */);
    void(OT_HAL_CALL *set_viewport)(const OtHalRect *area);
    void(OT_HAL_CALL *set_scissor)(const OtHalRect *area /* 0 = none */);
    void(OT_HAL_CALL *draw)(const OtHalDrawState *state, uint32_t topology, const OtHalVertex *vertices, uint32_t count);
    /* Sprite: a screen-aligned textured rectangle (`source` in texels),
     * modulated by `color`. Equivalent to a two-triangle draw; kept separate
     * because retail sprites (D3DSprite) are tiled images, not packets. */
    void(OT_HAL_CALL *draw_sprite)(const OtHalDrawState *state, const OtHalRect *source, const OtHalRect *target, uint32_t color);
    void(OT_HAL_CALL *present)(void);

    /* Copies the last presented frame (or the current target if none). The
     * backend owns `image->pixels` until the next call. 1 on success. */
    int(OT_HAL_CALL *read_back)(OtHalImage *image);
} OtHalVideoBackend;

#ifdef __cplusplus
}
#endif

#endif /* OPENTONY_HAL_VIDEO_H */
