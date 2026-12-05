#ifndef OPENTONY_HAL_SDL_VIDEO_H
#define OPENTONY_HAL_SDL_VIDEO_H

/* Video service on SDL3 (sdl_video_gl.cpp): OpenGL 3.3 core through SDL's
 * GL context. SDL_GPU is the preferred long-term backend; it needs offline
 * shader compilation (SPIR-V/DXIL), so GL 3.3, the stated fallback, came
 * first. Uses the window service's SDL window. */

#include "../video.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const OtHalVideoBackend ot_hal_sdl_video_gl;

/* SDL_GL_* attributes for a 3.3 core context: call before creating the
 * window the backend will draw into. */
void ot_hal_sdl_video_gl_hints(void);
/* Why the last init/compile failed. */
const char *ot_hal_sdl_video_error(void);

/* How the GL backend renders and presents, apart from the mode (which stays
 * the size the game draws in: its vertices and rectangles are in mode
 * pixels). All zero is the default: a target of the mode's size, the draws'
 * own filter, a bilinear blit to the window with the mode's aspect kept.
 * Set it before init, or later: a new target takes effect at the next frame. */
enum OtHalSdlTextureFilter {
    OT_HAL_SDL_FILTER_AS_DRAWN = 0,
    OT_HAL_SDL_FILTER_NEAREST = 1,
    OT_HAL_SDL_FILTER_LINEAR = 2
};
enum OtHalSdlPresentFilter {
    OT_HAL_SDL_PRESENT_LINEAR = 0,
    OT_HAL_SDL_PRESENT_NEAREST = 1,
    OT_HAL_SDL_PRESENT_SHARP = 2, /* whole texels with antialiased edges ("sharp bilinear") */
    OT_HAL_SDL_PRESENT_CRT = 3    /* scanlines that follow the source's lines, a soft blur across them, a faint aperture mask at four output pixels a texel or more */
};
typedef struct OtHalSdlVideoOptions {
    int32_t target_width;   /* the render target in pixels; 0 = the mode's size */
    int32_t target_height;
    int32_t follow_window;  /* 1: the target is the part of the window the picture covers, remade when the window changes */
    int32_t samples;        /* multisampling: 0 or 1 none, else 2, 4, 8 (capped at what the driver has) */
    int32_t texture_filter; /* OtHalSdlTextureFilter */
    int32_t present_filter; /* OtHalSdlPresentFilter */
    int32_t stretch;        /* 1: the picture fills the window whatever its shape */
    int32_t anisotropy;     /* texture detail: 0 off (the draws' own filter, no mips); 1 mips with trilinear filtering; 2, 4, 8, 16 also anisotropic
                               (capped at the driver's limit). Only world draws that filter use mips: the 2D layer, nearest draws and
                               OT_HAL_SDL_FILTER_NEAREST are unchanged */
    float lod_bias;         /* added to the mip level of those draws (0 = none; negative sharpens) */
    int32_t supersample;    /* x100: 0 or 100 off; 150, 200, 300, 400 multiply the size of a target that follows the window or has a size set (never the mode's own).
                               Lowered until the target fits GL_MAX_RENDERBUFFER_SIZE and about 400 MB; world draws then get a LOD bias of -log2(factor) (at most -2) */
    int32_t alpha_to_coverage; /* 1: with multisampling, a cut-out texture (alpha only 0 or 255) drawn as a plain blended world draw is drawn without blending, its
                               alpha sharpened around one half and turned into coverage, so fences and leaves get antialiased edges */
    int32_t sharp_2d;          /* 1: a 2D draw (every reciprocal depth exactly 1: HUD, fonts, menus) that filters linearly keeps whole texels and blends only the last output
                               pixel at each texel edge, so magnified 2D art stays crisp at high resolution. World draws are unchanged */
    const char *texture_pack;  /* (up to four folders joined by '|': the first that holds a key supplies its picture) a folder of <key>.png files (texture_key_hash.h): a texture the game uploads whole whose key is there is drawn from that picture, larger than
                               the game's own, which it keeps believing in (its size, a sprite's source rectangle). A miss, an unreadable file or a size that does not fit
                               (not the same shape, smaller, over 1024 on a side) draws the original. 0 or "" = off: nothing is hashed or read. Copied */
    int32_t texture_pack_log;  /* 1, with a pack: one stdout line `video: pack use: <key> <w>x<h> replaced|missed 2d|world` the first time each hashed texture is drawn in 2D and in the world, and again (`replaced`) when a picture decoded on the worker thread is applied after it was logged `missed` */
    int32_t time_draws;        /* 1: the stats' draw_us and swap_us count the time spent in video_draw and in the swap (a measurement; the default makes no timer call) */
    int32_t ambient_occlusion; /* an experiment: 0 off, 1 low (8 taps), 2 high (12 taps). The depth buffer becomes a texture; once per viewport, before the first 2D draw that follows a world
                               draw (and at a depth clear and at the present), a half-resolution occlusion pass over a copy of the depth darkens the colour where surfaces meet.
                               The 2D layer is drawn after it and is not touched. Off: no GL call differs */
    int32_t psx_dither;        /* 1: a pass over the finished picture before the present adds the PlayStation's 4 x 4 dither matrix and cuts each channel to 5 bits. Meant for a
                               240-line target. Off: no GL call differs */
    int32_t crt_curve;         /* 1: the present bends the picture as on a curved tube (a barrel warp, the screen's edge a rounded rectangle, black outside it), whatever the
                               present filter and the target's size. Off: the picture is as it was before the option */
    int32_t diagnostics;       /* 1 (OT_DIAG, the launcher's Debug mode): the driver's debug messages (KHR_debug) are asked for, asynchronous so the game never waits on
                               them; each is counted (driver_messages) and the first of each kind kept for ot_hal_sdl_video_gl_driver_message. Off: no GL call differs */
} OtHalSdlVideoOptions;
void ot_hal_sdl_video_gl_options(const OtHalSdlVideoOptions *options);
/* The grade of the scene about to be drawn (weather.md): the first call builds a second shader program, which only the draws that carry OT_HAL_DRAW_ATMOSPHERE use (a
 * level's world, with the vertex colour as the light before the fog). Never called, no GL call differs. */
void ot_hal_sdl_video_gl_atmosphere(const OtHalAtmosphere *look);
/* W6: the level's cover map (video.h, OtHalCover), for wet ground and settled snow: copied into a texture the atmosphere program reads. Given again when the level changes;
 * never called, the program has no surface. */
void ot_hal_sdl_video_gl_cover(const OtHalCover *cover);
/* The lit textures are on (weather.md, W4): windows, lamps and signs on the built-in list (sdl_video.h's lit_textures.h) keep their light at night, a car's headlights are off by
 * day, and the lit faces light the ground near them. `overrides` is the text of the player's Config\Atmosphere\lit_textures.txt (a line `+<key>` adds a texture, `-<key>` takes one
 * off; `#` starts a comment), or 0. Call it before the textures are uploaded, once; never called, no texture is looked at. */
void ot_hal_sdl_video_gl_lit_textures(const char *overrides);
/* The render target's size right now (the mode's before init). */
void ot_hal_sdl_video_gl_target(int32_t *width, int32_t *height, int32_t *samples);
/* The supersampling factor (x100) the target actually has: 100 when off or when it could not be kept. */
int32_t ot_hal_sdl_video_gl_supersample(void);
/* The frame as the window shows it, for a screenshot: with the CRT scaling, the curved screen or the dither on, the present's own pass run over the frame
 * in the render target (no swap) and the picture's rectangle read back at the window's resolution, 32-bit X8R8G8B8, top row first; the backend owns the
 * pixels until the next call. 0 (use read_back) when none of those is on or there is no frame. */
int ot_hal_sdl_video_gl_capture_shown(OtHalImage *image);
/* The video memory as the driver says (GL_NVX_gpu_memory_info: all four; GL_ATI_meminfo: free only, the rest -1): 0 when it says nothing. A glGet: the
 * caller's thread waits for the driver's, so ask at a scene change, never every frame. */
int ot_hal_sdl_video_gl_memory(int32_t *total_mb, int32_t *free_mb, int32_t *evictions, int32_t *evicted_mb);
/* With options.diagnostics: the next driver message of a kind not seen before ("error high #1282: ..."), copied into text; 0 when none is waiting. The messages come
 * on the driver's thread; this is called on the game's. */
int ot_hal_sdl_video_gl_driver_message(char *text, int capacity);

typedef struct OtHalVideoStats {
    uint32_t frames;
    uint32_t draws;
    uint32_t vertices;
    uint32_t textures;
    uint32_t mip_builds;   /* mip chains built (texture detail on); a texture is rebuilt when drawn after its texels or palette changed */
    uint32_t mip_cutouts;  /* of those, chains of cut-out textures (made on the CPU to keep their coverage) */
    uint32_t pack_files;   /* texture pack: keys found in the folder (read at the first upload) */
    uint32_t pack_hashes;  /* whole-texture uploads hashed */
    uint32_t pack_hits;    /* ... that had a picture in the pack and were replaced */
    uint32_t pack_rejected;/* ... that had a file the backend did not use (unreadable, too small, too big, another shape) */
    uint32_t pack_live;    /* textures drawn from the pack now */
    uint32_t pack_flat_draws; /* draws of a picture from the pack in 2D (every reciprocal depth 1, a sprite included): the HUD and menus should have none */
    uint64_t pack_bytes;   /* their size on the GPU: RGBA level 0, a third more with mip maps */
    uint64_t pack_us;      /* microseconds spent in the pack's hashing, decoding and uploading, in all */
    uint64_t mip_us;       /* microseconds spent building mip chains, in all */
    uint64_t draw_us;      /* time_draws: microseconds spent inside video_draw (the CPU side of the GL calls, driver stalls included), in all */
    uint64_t swap_us;      /* time_draws: microseconds spent in SDL_GL_SwapWindow (the wait for the display or for a GPU that is behind), in all */
    uint32_t ao_passes;    /* ambient occlusion: passes run, in all */
    uint32_t ao_late;      /* ... of those, passes after which another world draw followed in the same frame (a second pass darkens the same pixels again) */
    /* Where a frame's time goes (the FPS log's split lines). The counts are always kept; the times only with time_draws. */
    uint64_t present_us;   /* time_draws: microseconds in video_present before the swap (the occlusion at the present, the dither, the scaling to the window), in all */
    uint64_t ao_us;        /* time_draws: microseconds of CPU in the ambient occlusion passes, in all (inside draw_us, present_us or a clear, wherever the pass ran) */
    uint32_t atmo_draws;   /* the game's draws in the atmosphere's program */
    uint32_t atmo_lamp_draws; /* GL calls in it lit by the lamps (a run of draws is one call: gl_draws) */
    uint32_t atmo_sky_draws;  /* GL calls in it that sent the sky band (a sky draw is a call of its own) */
    uint32_t atmo_surface_draws; /* W6: GL calls in it whose ground answers the weather (wet, snow) */
    uint32_t program_switches; /* glUseProgram calls made by draws */
    uint32_t lit_harvests; /* draws of a lit texture searched for lamps */
    uint32_t lamps;        /* lamps found in this level so far (now) */
    uint32_t lamps_shown;  /* the nearest of them lighting the scene (now) */
    uint32_t indexed_uploads; /* paletted textures expanded and uploaded again at a draw (their palette changed) */
    uint32_t gpu_frames;   /* time_draws: frames whose GPU timestamps were read back (a few frames later, never waited for) */
    uint32_t gpu_dropped;  /* time_draws: frames whose timestamps were not ready when their slot came round again (not counted) */
    uint64_t gpu_us;       /* time_draws: GPU microseconds from the frame's start to just before the swap, in all; a GPU that waits for commands counts that wait too */
    uint64_t gpu_ao_us;    /* time_draws: GPU microseconds in the ambient occlusion passes, in all */
    uint64_t gpu_present_us; /* time_draws: GPU microseconds in the present's passes (dither, scaling to the window), in all */
    uint32_t gl_draws;     /* GL draw calls of the game's draws: a run of draws with the same state is one (draws counts the game's) */
    uint32_t shader_compiles; /* shaders compiled (the programs are made at init and the first time a look needs one) */
    uint64_t shader_us;    /* microseconds spent compiling them, in all */
    uint32_t driver_messages; /* options.diagnostics: the driver's debug messages, in all; of them errors and performance warnings */
    uint32_t driver_errors;
    uint32_t driver_performance;
} OtHalVideoStats;
const OtHalVideoStats *ot_hal_sdl_video_stats(void);

#ifdef __cplusplus
}
#endif

#endif /* OPENTONY_HAL_SDL_VIDEO_H */
