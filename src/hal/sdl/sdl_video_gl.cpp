#include "sdl_internal.h"
#include "sdl_video.h"

#define GL_GLEXT_PROTOTYPES 1
#include <SDL3/SDL_opengl.h>

#include "../texture_key_hash.h"
#include "lit_textures.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif

// Video service on SDL3 + OpenGL 3.3 core (docs/HAL.md, "Video").
//
// Frames render into an offscreen framebuffer of the mode's size, so
// read_back is independent of the window; present blits it to the window.
// Vertices arrive pre-transformed as Direct3D 7 submits them (OtHalVertex),
// and the shaders reproduce its conventions: pixel centres on integer
// coordinates, depth 0..1, w = 1/rhw so every attribute interpolates
// perspective-correctly as a Direct3D 7 device does today (the retail
// D3DRS_TEXTUREPERSPECTIVE switch is ignored by current implementations),
// flat shading from each triangle's first vertex.
//
// The target need not have the mode's size (ot_hal_sdl_video_gl_options): the
// vertices stay in mode pixels and the viewport stretches them over a target
// of any size, multisampled or not, so the game's 640 x 480 picture can be
// drawn at the window's resolution. With no options set every call is what
// it was before they existed.

namespace {

// OPENTONY_GLES: OpenGL ES 3.1 for devices with no desktop GL (Mali, libmali). No multisampling, supersampling, ambient occlusion or atmosphere there yet.
#ifdef OPENTONY_GLES
#define OT_GL_DESKTOP_FUNCTIONS(X)
#else
#define OT_GL_DESKTOP_FUNCTIONS(X) X(glClearDepth) X(glProvokingVertex) X(glGetTexImage) X(glTexImage2DMultisample) X(glDrawBuffer)
#endif

// OpenGL entry points, resolved through SDL_GL_GetProcAddress.
#define OT_GL_FUNCTIONS(X)                                                                                         \
    X(glGetString) X(glGetError) X(glViewport) X(glScissor) X(glEnable) X(glDisable) X(glClearColor)              \
    X(glClear) X(glBlendFuncSeparate) X(glBlendEquation) X(glDepthFunc) X(glDepthMask)            \
    X(glFinish) X(glGenTextures) X(glDeleteTextures) X(glBindTexture) X(glTexImage2D) X(glTexSubImage2D) X(glTexParameteri)  \
    X(glPixelStorei) X(glActiveTexture) X(glReadPixels) X(glCreateShader) X(glShaderSource) X(glCompileShader)    \
    X(glGetShaderiv) X(glGetShaderInfoLog) X(glCreateProgram) X(glAttachShader) X(glLinkProgram)                  \
    X(glGetProgramiv) X(glGetProgramInfoLog) X(glUseProgram) X(glGetUniformLocation) X(glUniform1i)               \
    X(glUniform1f) X(glUniform4f) X(glGenVertexArrays) X(glBindVertexArray) X(glGenBuffers) X(glBindBuffer)       \
    X(glBufferData) X(glVertexAttribPointer) X(glEnableVertexAttribArray) X(glGenFramebuffers)                    \
    X(glBindFramebuffer) X(glFramebufferRenderbuffer) X(glGenRenderbuffers) X(glBindRenderbuffer)                 \
    X(glRenderbufferStorage) X(glCheckFramebufferStatus) X(glBlitFramebuffer) X(glDeleteFramebuffers)             \
    X(glDeleteRenderbuffers) X(glDeleteBuffers) X(glDeleteVertexArrays) X(glDeleteProgram) X(glDeleteShader)      \
    X(glDrawArrays) X(glGetIntegerv) X(glRenderbufferStorageMultisample)                      \
    X(glFramebufferTexture2D) X(glUniform2f)                                                                       \
    X(glGenerateMipmap) X(glGetFloatv) X(glGetStringi) X(glGenSamplers) X(glDeleteSamplers) X(glBindSampler)      \
    X(glSamplerParameteri) X(glSamplerParameterf) OT_GL_DESKTOP_FUNCTIONS(X) X(glReadBuffer) X(glUniform2i) X(glUniform4fv)

struct GlApi {
#define OT_GL_POINTER(name) decltype(&::name) name;
    OT_GL_FUNCTIONS(OT_GL_POINTER)
#undef OT_GL_POINTER
#ifdef OPENTONY_GLES
    decltype(&::glClearDepth) glClearDepth;
    decltype(&::glProvokingVertex) glProvokingVertex;
    decltype(&::glGetTexImage) glGetTexImage;
    decltype(&::glTexImage2DMultisample) glTexImage2DMultisample;
    decltype(&::glDrawBuffer) glDrawBuffer;
#endif
};
GlApi gl;

#ifdef OPENTONY_GLES
// BGRA pixels: EXT_texture_format_BGRA8888 / EXT_read_format_bgra take them with BGRA as the internal format too and bytes as the type (the same bytes as 8_8_8_8_REV)
constexpr GLenum kBgraEs = 0x80E1;
struct EsReal {
    decltype(&::glTexImage2D) tex_image;
    decltype(&::glTexSubImage2D) tex_sub_image;
    decltype(&::glReadPixels) read_pixels;
    void(APIENTRY *clear_depth)(GLfloat);
    decltype(&::glGetTexLevelParameteriv) level_parameter;
    GLuint read_framebuffer;
};
EsReal es = {};

void APIENTRY es_tex_image(GLenum target, GLint level, GLint internal, GLsizei w, GLsizei h, GLint border, GLenum format, GLenum type, const void *pixels) {
    if (format == kBgraEs) {
        internal = static_cast<GLint>(kBgraEs);
        type = GL_UNSIGNED_BYTE;
    }
    es.tex_image(target, level, internal, w, h, border, format, type, pixels);
}
void APIENTRY es_tex_sub_image(GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, const void *pixels) {
    // the game's 16-bit texels: ES has none of the _REV layouts and a BGRA texture takes BGRA only, so they are widened here (rows are tight: the callers give no row length)
    if (type == GL_UNSIGNED_SHORT_1_5_5_5_REV || type == GL_UNSIGNED_SHORT_4_4_4_4_REV || type == GL_UNSIGNED_SHORT_5_6_5) {
        static uint32_t *wide = 0;
        static size_t room = 0;
        const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
        if (count > room) {
            uint32_t *grown = static_cast<uint32_t *>(realloc(wide, count * 4u));
            if (grown == 0) {
                return;
            }
            wide = grown;
            room = count;
        }
        const uint16_t *in = static_cast<const uint16_t *>(pixels);
        for (size_t i = 0; i < count; ++i) {
            const uint32_t v = in[i];
            uint32_t a = 255u, r, g, b;
            if (type == GL_UNSIGNED_SHORT_1_5_5_5_REV) {
                a = (v >> 15) * 255u;
                r = (((v >> 10) & 31u) * 255u + 15u) / 31u;
                g = (((v >> 5) & 31u) * 255u + 15u) / 31u;
                b = ((v & 31u) * 255u + 15u) / 31u;
            } else if (type == GL_UNSIGNED_SHORT_4_4_4_4_REV) {
                a = (v >> 12) * 17u;
                r = ((v >> 8) & 15u) * 17u;
                g = ((v >> 4) & 15u) * 17u;
                b = (v & 15u) * 17u;
            } else {
                r = (((v >> 11) & 31u) * 255u + 15u) / 31u;
                g = (((v >> 5) & 63u) * 255u + 31u) / 63u;
                b = ((v & 31u) * 255u + 15u) / 31u;
            }
            wide[i] = (a << 24) | (r << 16) | (g << 8) | b;
        }
        es.tex_sub_image(target, level, x, y, w, h, kBgraEs, GL_UNSIGNED_BYTE, wide);
        return;
    }
    es.tex_sub_image(target, level, x, y, w, h, format, format == kBgraEs ? static_cast<GLenum>(GL_UNSIGNED_BYTE) : type, pixels);
}
void APIENTRY es_read_pixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void *pixels) {
    es.read_pixels(x, y, w, h, format, format == kBgraEs ? static_cast<GLenum>(GL_UNSIGNED_BYTE) : type, pixels);
}
void APIENTRY es_clear_depth(GLdouble depth) { es.clear_depth(static_cast<GLfloat>(depth)); }
void APIENTRY es_provoking_vertex(GLenum) {}   // ES takes the last vertex: the draw queue turns flat triangles round
void APIENTRY es_tex_image_multisample(GLenum, GLsizei, GLenum, GLsizei, GLsizei, GLboolean) {}
void APIENTRY es_draw_buffer(GLenum) {}
// level `level` of the bound 2D texture, read through a framebuffer of its own
void APIENTRY es_get_tex_image(GLenum, GLint level, GLenum format, GLenum, void *pixels) {
    GLint texture = 0, w = 0, h = 0, before = 0;
    gl.glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
    gl.glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &before);
    es.level_parameter(GL_TEXTURE_2D, level, GL_TEXTURE_WIDTH, &w);
    es.level_parameter(GL_TEXTURE_2D, level, GL_TEXTURE_HEIGHT, &h);
    if (es.read_framebuffer == 0) {
        gl.glGenFramebuffers(1, &es.read_framebuffer);
    }
    gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, es.read_framebuffer);
    gl.glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, static_cast<GLuint>(texture), level);
    es.read_pixels(0, 0, w, h, format, GL_UNSIGNED_BYTE, pixels);
    gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(before));
}
#endif

#ifdef OPENTONY_GLES
#define OT_BGRA ".bgra"
constexpr GLint kColourSize = 4;
#else
#define OT_BGRA ""
constexpr GLint kColourSize = GL_BGRA;
#endif

#ifdef OPENTONY_GLES
constexpr int kContextMinor = 1, kContextProfile = SDL_GL_CONTEXT_PROFILE_ES;
#else
constexpr int kContextMinor = 3, kContextProfile = SDL_GL_CONTEXT_PROFILE_CORE;
#endif

const char *kVertexShader =
    "#version 330 core\n"
    "layout(location = 0) in vec4 a_position;\n" // x, y, z, rhw
    "layout(location = 1) in vec4 a_color;\n"
    "layout(location = 2) in vec2 a_uv;\n"
    "uniform vec4 u_target;\n" // width, height, perspective (0/1)
    "out vec4 v_color;\n"
    "flat out vec4 v_flat_color;\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "    vec2 pixel = a_position.xy + vec2(0.5);\n"
    "    vec2 ndc = vec2(pixel.x / u_target.x * 2.0 - 1.0, 1.0 - pixel.y / u_target.y * 2.0);\n"
    "    float w = (u_target.z != 0.0 && a_position.w > 0.0) ? 1.0 / a_position.w : 1.0;\n"
    "    gl_Position = vec4(ndc * w, (a_position.z * 2.0 - 1.0) * w, w);\n"
    "    v_color = a_color" OT_BGRA ";\n"
    "    v_flat_color = a_color" OT_BGRA ";\n"
    "    v_uv = a_uv;\n"
    "}\n";

const char *kFragmentShader =
    "#version 330 core\n"
    "in vec4 v_color;\n"
    "flat in vec4 v_flat_color;\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_texture;\n"
    "uniform int u_mode;\n" // 0 colour, 1 texture, 2 texture x colour
    "uniform int u_flat;\n"
    "uniform int u_alpha_test;\n"
    "uniform float u_alpha_ref;\n"
    "uniform int u_coverage;\n" // alpha-to-coverage: the alpha is sharpened around one half and left to the multisample coverage
    "uniform vec2 u_sharp;\n"   // sharp 2D: the texture's size in texels (0 = off). Each texel keeps its whole area, only the last output pixel at its edge blends
    "out vec4 o_color;\n"
    "void main() {\n"
    "    vec4 color = u_flat != 0 ? v_flat_color : v_color;\n"
    "    vec4 result = color;\n"
    "    vec2 uv = v_uv;\n"
    "    if (u_sharp.x != 0.0) {\n"
    "        vec2 t = v_uv * u_sharp;\n"
    "        vec2 w = clamp(fwidth(t), vec2(1e-4), vec2(1.0));\n" // texels per output pixel; 1 or more = plain bilinear
    "        w = mix(w, vec2(1.0), 0.4);\n"                       // played at 4K, the full-sharp edge was a touch hard: 60% of the way from bilinear (w = 1) to sharp
    "        vec2 off = fract(t) - vec2(0.5);\n"
    "        vec2 range = vec2(0.5) - vec2(0.5) * w;\n"
    "        uv = (floor(t) + vec2(0.5) + (off - clamp(off, -range, range)) / w) / u_sharp;\n"
    "    }\n"
    "    if (u_mode == 1) result = texture(u_texture, uv);\n"
    "    else if (u_mode == 2) result = texture(u_texture, uv) * color;\n"
    "    else if (u_mode == 3) result = texture(u_texture, uv) * color * vec4(2.0, 2.0, 2.0, 1.0);\n"
    "    if (u_alpha_test != 0 && result.a <= u_alpha_ref) discard;\n"
    "    if (u_coverage != 0) result.a = clamp((result.a - 0.5) / max(fwidth(result.a), 1e-4) + 0.5, 0.0, 1.0);\n"
    "    o_color = result;\n"
    "}\n";

// The atmosphere's program (weather.md, W2), built the first time the host hands over a grade (ot_hal_sdl_video_gl_atmosphere): the draws that carry
// OT_HAL_DRAW_ATMOSPHERE use it, every other draw the program above, untouched. The vertex colour of such a draw is the light before the fog and the specular alpha is
// 255 minus the fog amount. Per pixel: grade the light by the draw's class (gamma, gain, saturation, floor), mix the fog colour in by the vertex's fog amount or the
// haze's (the nearer of the two never makes the fog thinner), then texel x colour as the draw's mode says. With the identity grade and a fog colour the game's own this is
// the fixed pipeline's picture (the fog mixed into the vertex colour first, then the texel multiplied in: that is retail's order, and the texel is tinted by the fog).
const char *kAtmosphereVertexShader =
    "#version 330 core\n"
    "layout(location = 0) in vec4 a_position;\n"
    "layout(location = 1) in vec4 a_color;\n"
    "layout(location = 2) in vec2 a_uv;\n"
    "layout(location = 3) in vec4 a_specular;\n" // alpha: 255 minus the fog amount
    "uniform vec4 u_target;\n"
    "out vec4 v_color;\n"
    "flat out vec4 v_flat_color;\n"
    "out vec2 v_uv;\n"
    "out float v_fog;\n"
    "void main() {\n"
    "    vec2 pixel = a_position.xy + vec2(0.5);\n"
    "    vec2 ndc = vec2(pixel.x / u_target.x * 2.0 - 1.0, 1.0 - pixel.y / u_target.y * 2.0);\n"
    "    float w = (u_target.z != 0.0 && a_position.w > 0.0) ? 1.0 / a_position.w : 1.0;\n"
    "    gl_Position = vec4(ndc * w, (a_position.z * 2.0 - 1.0) * w, w);\n"
    "    v_color = a_color" OT_BGRA ";\n"
    "    v_flat_color = a_color" OT_BGRA ";\n"
    "    v_uv = a_uv;\n"
    "    v_fog = a_specular.a;\n"
    "}\n";

const char *kAtmosphereFragmentShader =
    "#version 330 core\n"
    "in vec4 v_color;\n"
    "flat in vec4 v_flat_color;\n"
    "in vec2 v_uv;\n"
    "in float v_fog;\n"
    "uniform sampler2D u_texture;\n"
    "uniform int u_mode;\n"
    "uniform int u_flat;\n"
    "uniform int u_alpha_test;\n"
    "uniform float u_alpha_ref;\n"
    "uniform int u_coverage;\n"
    "uniform vec4 u_grade;\n"    // this draw's class: gain rgb, gamma
    "uniform vec4 u_tone;\n"     // saturation, floor
    "uniform vec4 u_fog;\n"      // fog colour rgb, haze strength (0 for the sky: it has no fog)
    "uniform float u_distance;\n" // a pixel's distance as a part of the far plane = w * u_distance
    "uniform vec4 u_lit;\n"      // this draw's lit texture (W4): lights on (this texture's own), lights off, gain, kind (0 none, 1 a lit texture, 2 a blended one)
    "uniform vec4 u_view_pos;\n" // the camera in the world
    "uniform vec4 u_view_inv[3];\n" // the inverse of the view matrix, a row each
    "uniform vec4 u_proj;\n"     // focal, cx, cy, the sky models' y stretch (0: none)
    "uniform vec4 u_screen;\n"   // the game's picture size, the render target's size
    "uniform int u_lamps;\n"     // lamps lighting what is near them (0: none)
    "uniform float u_lamp_gain;\n" // how much of it this draw takes (the skater a little less than the world)
    "uniform vec4 u_lamp_pos[8];\n" // world position, reach
    "uniform vec4 u_lamp_col[8];\n" // colour x strength
    "uniform int u_sky_on;\n"    // a sky model of a level whose sky class is only sky models (W3 follow-up): recolour it and fade its band's edges into the sky behind
    "uniform vec4 u_sky_h;\n"    // the sky behind: rgb at the horizon
    "uniform vec4 u_sky_z;\n"    // rgb overhead, w how far the texels are turned grey
    "uniform vec4 u_sky_band[64];\n" // the band's lowest and highest elevation (as its sine) in 128 bins of azimuth, two to a vec4 (lowest > highest: not seen)
    "uniform int u_surf;\n"      // W6: this draw's ground answers the weather (a projected, unblended world draw with the level's cover map)
    "uniform vec4 u_surface;\n"  // wet, snow cover, ripples (raining now), the game's seconds
    "uniform vec4 u_reflect;\n"  // rgb: the sky the wet ground shows at a grazing angle
    "uniform sampler2D u_cover;\n" // the cover map: the topmost surface's height (world y, down positive) of each cell, 32767 none
    "uniform vec4 u_cover_at;\n" // the map's corner x, z, 1 / cell, the height above a pixel that makes a roof
    "out vec4 o_color;\n"
    // W6's helpers: a fixed hash of a cell (the host's own numbers, never the game's), value noise on the world's ground plane, the rings of drops landing
    "uint hash_u(uint x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16; return x; }\n"
    "float hash2(ivec2 c) { return float(hash_u(uint(c.x) * 0x9e3779b1u ^ hash_u(uint(c.y) + 0x632be5abu)) >> 8) * (1.0 / 16777216.0); }\n"
    "float vnoise(vec2 x) {\n"
    "    vec2 i = floor(x);\n"
    "    vec2 f = x - i;\n"
    "    vec2 u = f * f * (3.0 - 2.0 * f);\n"
    "    ivec2 c = ivec2(i) + ivec2(65536);\n"
    "    return mix(mix(hash2(c), hash2(c + ivec2(1, 0)), u.x), mix(hash2(c + ivec2(0, 1)), hash2(c + ivec2(1, 1)), u.x), u.y);\n"
    "}\n"
    // how open the sky is over a pixel, 0..1: each of the four nearest cells is open when its topmost surface is not a roof's height above the pixel; blended over a cell, so the
    // dry ground under a roof has a soft edge
    "float cover_open(vec3 p) {\n"
    "    vec2 c = (p.xz - u_cover_at.xy) * u_cover_at.z - vec2(0.5);\n"
    "    vec2 i = floor(c);\n"
    "    vec2 f = c - i;\n"
    "    ivec2 size = textureSize(u_cover, 0);\n"
    "    float o = 0.0;\n"
    "    for (int k = 0; k < 4; ++k) {\n"
    "        ivec2 q = ivec2(i) + ivec2(k & 1, k >> 1);\n"
    "        float top = (q.x < 0 || q.y < 0 || q.x >= size.x || q.y >= size.y) ? 32767.0 : texelFetch(u_cover, q, 0).r;\n"
    "        float w = ((k & 1) == 1 ? f.x : 1.0 - f.x) * ((k >> 1) == 1 ? f.y : 1.0 - f.y);\n"
    "        o += (top >= p.y - u_cover_at.w ? 1.0 : 0.0) * w;\n"
    "    }\n"
    "    return smoothstep(0.0, 1.0, o);\n"
    "}\n"
    // rings where drops land: two offset grids of 56-unit cells, a ring in each that grows from its own point and fades, each on its own phase
    "float ripple(vec2 q, float t) {\n"
    "    float r = 0.0;\n"
    "    for (int layer = 0; layer < 2; ++layer) {\n"
    "        vec2 g = q / 56.0 + vec2(float(layer) * 0.5);\n"
    "        vec2 i = floor(g);\n"
    "        ivec2 c = ivec2(i) + ivec2(65536 + layer * 977);\n"
    "        float ph = fract(t * 1.4 + hash2(c));\n"
    "        vec2 centre = i + vec2(0.3) + 0.4 * vec2(hash2(c + ivec2(13, 7)), hash2(c + ivec2(5, 31)));\n"
    "        float d = length(g - centre) * 56.0;\n"
    "        float x = (d - ph * 18.0) / 2.5;\n"
    "        r += exp(-x * x) * (1.0 - ph) * step(0.55, hash2(c + ivec2(71, 3)));\n"
    "    }\n"
    "    return r;\n"
    "}\n"
    "void main() {\n"
    "    vec4 color = u_flat != 0 ? v_flat_color : v_color;\n"
    "    vec3 light = color.rgb;\n"
    "    if (u_sky_on != 0) light = mix(light, vec3(dot(light, vec3(0.299, 0.587, 0.114))), u_sky_z.w);\n"
    "    if (u_grade.w != 1.0) light = pow(max(light, vec3(0.0)), vec3(u_grade.w));\n"
    "    light *= u_grade.rgb;\n"
    "    if (u_tone.x != 1.0) light = mix(vec3(dot(light, vec3(0.299, 0.587, 0.114))), light, u_tone.x);\n"
    "    light = max(light, vec3(u_tone.y));\n"
    // lamp light on what is near a lit face: the pixel's place in the world from its depth (the plan's W1: world = cam + R^-1 ((x - cx) / rhw, (y - cy) / rhw, f / rhw)), the face's
    // direction from the screen derivatives (turned toward the camera: what is seen faces it), a soft pool by distance, kept off faces that point away from the lamp
    "    vec3 p = vec3(0.0);\n"
    "    vec3 n = vec3(0.0, -1.0, 0.0);\n"
    "    float nl = 0.0;\n"
    "    vec3 lamp = vec3(0.0);\n"
    "    if (u_lamps > 0 || u_surf != 0) {\n"
    "        vec2 px = vec2(gl_FragCoord.x / u_screen.z * u_screen.x, (1.0 - gl_FragCoord.y / u_screen.w) * u_screen.y) - vec2(0.5);\n"
    "        vec3 v = vec3(px.x - u_proj.y, px.y - u_proj.z, u_proj.x) / gl_FragCoord.w;\n"
    "        p = u_view_pos.xyz + vec3(dot(u_view_inv[0].xyz, v), dot(u_view_inv[1].xyz, v), dot(u_view_inv[2].xyz, v));\n"
    "        n = cross(dFdx(p), dFdy(p));\n"
    "        nl = length(n);\n"
    "        n = nl > 0.0 ? n / nl : vec3(0.0, -1.0, 0.0);\n"
    "        if (dot(n, u_view_pos.xyz - p) < 0.0) n = -n;\n"
    "    }\n"
    "    if (u_lamps > 0) {\n"
    "        for (int i = 0; i < u_lamps; ++i) {\n"
    "            vec3 d = u_lamp_pos[i].xyz - p;\n"
    "            float dist = length(d);\n"
    "            float f = clamp(1.0 - dist / u_lamp_pos[i].w, 0.0, 1.0);\n"
    "            float facing = nl > 0.0 ? smoothstep(-0.2, 0.4, dot(n, d / max(dist, 1.0))) : 0.5;\n"
    "            lamp += u_lamp_col[i].rgb * (f * f * facing);\n"
    "        }\n"
    "        lamp *= u_lamp_gain * (u_mode == 3 ? 0.5 : 1.0);\n"
    "        light += lamp;\n"
    "    }\n"
    "    float fog = clamp(1.0 - v_fog, 0.0, 1.0);\n"
    "    if (u_fog.w > 0.0) fog = max(fog, u_fog.w * clamp((u_distance / gl_FragCoord.w - 0.1) / 0.9, 0.0, 1.0));\n"
    "    vec3 raw = mix(color.rgb, u_fog.rgb, fog);\n" // the light as the art has it, before the grade (the lit texels use it)
    "    vec3 graded = light;\n"   // the graded light before the fog (settled snow is lit by it)
    "    light = mix(light, u_fog.rgb, fog);\n"
    "    vec4 lit = vec4(light, color.a);\n"
    "    vec4 result = lit;\n"
    "    vec4 tex = vec4(1.0);\n"
    "    if (u_mode >= 1) tex = texture(u_texture, v_uv);\n"
    "    if (u_sky_on != 0) tex.rgb = mix(tex.rgb, vec3(dot(tex.rgb, vec3(0.299, 0.587, 0.114))), u_sky_z.w);\n"
    // W6: the ground answers the weather. Where the sky is open over a pixel (the cover map) the paint darkens and deepens when wet (walls less than the ground), and on flat
    // ground a slow noise picks puddles, darker still; snow lies on faces that point up, through a noise edge that grows from patches to a blanket with the cover, never on a
    // face steeper than about 40 degrees, and capped so the paint underneath shows a little
    "    float wet = 0.0;\n"
    "    float puddle = 0.0;\n"
    "    float snow = 0.0;\n"
    "    float upness = 0.0;\n"
    "    float nearby = 0.0;\n"
    "    float paint = dot(tex.rgb, vec3(0.299, 0.587, 0.114));\n"
    "    if (u_surf != 0 && u_mode >= 2) {\n"
    "        float open = cover_open(p);\n"
    "        upness = nl > 0.0 ? -n.y : 0.0;\n"
    "        nearby = 1.0 - smoothstep(2200.0, 4200.0, length(p - u_view_pos.xyz));\n"
    "        if (u_surface.x > 0.0) {\n"
    "            wet = u_surface.x * open;\n"
    "            puddle = wet * smoothstep(0.85, 0.97, upness) * smoothstep(0.56, 0.72, vnoise(p.xz / 420.0) * 0.7 + vnoise(p.xz / 130.0) * 0.3);\n"
    "            float darken = wet * mix(0.45, 1.0, smoothstep(0.3, 0.8, upness));\n"
    "            vec3 soaked = max(mix(vec3(paint), tex.rgb, 1.3) * 0.6, vec3(0.0));\n"
    "            tex.rgb = mix(tex.rgb, soaked, clamp(darken * 0.85 + puddle * 0.15, 0.0, 1.0)) * (1.0 - 0.25 * puddle);\n"
    "        }\n"
    "        if (u_surface.y > 0.0) {\n"
    "            float pattern = vnoise(p.xz / 300.0) * 0.6 + vnoise(p.xz / 90.0) * 0.3 + mix(0.5, vnoise(p.xz / 23.0), nearby) * 0.1;\n"
    "            float edge = 1.0 - u_surface.y * 1.15;\n"
    "            snow = smoothstep(edge - 0.04, edge + 0.04, pattern) * open * smoothstep(0.74, 0.90, upness) * 0.78;\n"
    "        }\n"
    "    }\n"
    "    if (u_mode == 1) result = tex;\n"
    "    else if (u_mode == 2) result = tex * lit;\n"
    "    else if (u_mode == 3) result = tex * lit * vec4(2.0, 2.0, 2.0, 1.0);\n"
    // a lit texture (a window, a lamp, a sign): its bright texels keep the art's light, not the night's, and gain a little; with the lights off they are dimmed, and a blended one
    // (a glow) is faded out
    "    if (u_lit.w > 0.5 && u_mode >= 2) {\n"
    "        float blended = step(1.5, u_lit.w);\n"
    "        float mask = mix(smoothstep(0.55, 0.85, max(tex.r, max(tex.g, tex.b))), 1.0, blended);\n"
    "        vec3 emit = tex.rgb * (raw * (1.0 + 1.5 * u_lit.z) + vec3(0.2 * u_lit.z * (1.0 - fog))) * (u_mode == 3 ? 2.0 : 1.0);\n"
    "        result.rgb = mix(result.rgb, emit, mask * u_lit.x);\n"
    "        result.rgb *= 1.0 - mix(0.45, 1.0, blended) * u_lit.y * mask;\n"
    "    }\n"
    // W6: the snow, lit as the ground is and fogged as a texture is (the paint shows faintly through it); then the wet ground's sheen: the sky's colour (and the lamps' light)
    // at grazing angles (Schlick's curve), stronger on the puddles, with the rings of the rain on them near the camera
    "    if (u_surf != 0 && u_mode >= 2) {\n"
    "        if (snow > 0.0) {\n"
    "            float scale = u_mode == 3 ? 2.0 : 1.0;\n"
    "            vec3 lit_snow = mix(graded * (u_mode == 3 ? 0.85 : 1.45), u_fog.rgb, fog) * scale;\n"
    "            vec3 flake = vec3(0.90, 0.93, 0.98) * mix(0.62, 1.0, clamp(paint * 1.6, 0.0, 1.0));\n"
    "            result.rgb = mix(result.rgb, min(flake * lit_snow, vec3(1.0)), snow);\n"
    "        }\n"
    "        if (wet > 0.0) {\n"
    "            float ndv = clamp(dot(n, normalize(u_view_pos.xyz - p)), 0.0, 1.0);\n"
    "            float fresnel = 0.03 + 0.97 * pow(1.0 - ndv, 5.0);\n"
    "            float rings = u_surface.z > 0.0 ? ripple(p.xz, u_surface.w) * nearby : 0.0;\n"
    "            float face = smoothstep(0.5, 0.9, upness);\n"
    "            float sheen = face * (wet * 0.22 + puddle * 0.38) * fresnel * (1.0 + 1.5 * rings) + face * rings * (wet * 0.015 + puddle * 0.05);\n"
    "            result.rgb += (u_reflect.rgb + lamp * 1.5) * sheen * (1.0 - fog);\n"
    "        }\n"
    "    }\n"
    // the sky model's band: the pixel's view ray (W1's formula without the depth), its elevation and azimuth; near the band's lowest and highest elevation at that azimuth
    // (interpolated between the bins) the model fades into the sky behind it, which the host drew with the same gradient
    "    if (u_sky_on != 0) {\n"
    "        vec2 px = vec2(gl_FragCoord.x / u_screen.z * u_screen.x, (1.0 - gl_FragCoord.y / u_screen.w) * u_screen.y) - vec2(0.5);\n"
    "        vec3 v = vec3(px.x - u_proj.y, px.y - u_proj.z, u_proj.x);\n"
    "        vec3 d = normalize(vec3(dot(u_view_inv[0].xyz, v), dot(u_view_inv[1].xyz, v), dot(u_view_inv[2].xyz, v)));\n"
    "        float e = asin(clamp(-d.y, -1.0, 1.0));\n"
    // the direction of the model the pixel shows: the game stretched the sky models' y in the camera before the projection, so their band sits higher or lower on the
    // screen with the camera's pitch; undone, the band's edges are where they were learned at any pitch
    "        vec3 vm = vec3(v.x, v.y / (u_proj.w > 0.0 ? u_proj.w : 1.0), v.z);\n"
    "        vec3 m = normalize(vec3(dot(u_view_inv[0].xyz, vm), dot(u_view_inv[1].xyz, vm), dot(u_view_inv[2].xyz, vm)));\n"
    "        float sn = clamp(-m.y, -1.0, 1.0);\n"
    "        float f = (atan(m.z, m.x) + 3.14159265) / 6.2831853 * 128.0 - 0.5;\n"
    "        float fl = floor(f);\n"
    "        int i0 = int(mod(fl, 128.0));\n"
    "        int i1 = int(mod(fl + 1.0, 128.0));\n"
    "        vec4 q0 = u_sky_band[i0 / 2];\n"
    "        vec4 q1 = u_sky_band[i1 / 2];\n"
    "        vec2 b0 = (i0 % 2) == 0 ? q0.xy : q0.zw;\n"
    "        vec2 b1 = (i1 % 2) == 0 ? q1.xy : q1.zw;\n"
    "        bool s0 = b0.x <= b0.y;\n"
    "        bool s1 = b1.x <= b1.y;\n"
    "        if (s0 || s1) {\n"
    "            vec2 b = (s0 && s1) ? mix(b0, b1, f - fl) : (s0 ? b0 : b1);\n"
    "            float w = clamp((b.y - b.x) * 0.25, 0.02, 0.14);\n"
    "            float edge = smoothstep(b.x, b.x + w, sn) * (1.0 - smoothstep(b.y - w, b.y, sn));\n"
    "            vec3 behind = mix(u_sky_h.rgb, u_sky_z.rgb, smoothstep(0.0, 0.698, e));\n"
    "            result.rgb = mix(behind, result.rgb, edge);\n"
    "        }\n"
    "    }\n"
    "    if (u_alpha_test != 0 && result.a <= u_alpha_ref) discard;\n"
    "    if (u_coverage != 0) result.a = clamp((result.a - 0.5) / max(fwidth(result.a), 1e-4) + 0.5, 0.0, 1.0);\n"
    "    o_color = result;\n"
    "}\n";

// The curved screen (g_options.crt_curve), shared by every present shader (with_curve puts it after the #version line): a barrel warp in which each axis bulges by the
// square of the other (1/32 across, 1/24 down at the corners), the screen's edge a rounded rectangle (corner radius 3% of the height) faded over one output pixel. Returns
// the warped uv and, in edge, the coverage of the output pixel (1 inside, 0 outside: black). u_curve 0 returns the uv as it came.
const char *kCurveGlsl =
    "uniform float u_curve;\n" // 1: the curved screen
    "uniform vec2 u_shown;\n"  // the shown rectangle in output pixels
    "vec2 curve_warp(vec2 v, out float edge) {\n"
    "    edge = 1.0;\n"
    "    if (u_curve < 0.5) return v;\n"
    "    vec2 c = v * 2.0 - vec2(1.0);\n"
    "    c *= vec2(1.0 + c.y * c.y / 32.0, 1.0 + c.x * c.x / 24.0);\n"
    "    vec2 uv = c * 0.5 + vec2(0.5);\n"
    "    float radius = 0.03 * u_shown.y;\n"
    "    vec2 q = abs(uv - vec2(0.5)) * u_shown - (u_shown * 0.5 - vec2(radius));\n"
    "    float outside = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - radius;\n"
    "    edge = clamp(0.5 - outside, 0.0, 1.0);\n"
    "    return uv;\n"
    "}\n";

// The present of OT_HAL_SDL_PRESENT_SHARP: one triangle over the shown rectangle; each source texel keeps its whole
// area and only the last output pixel at its edges is blended with the neighbour ("sharp bilinear").
const char *kPresentVertexShader =
    "#version 330 core\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "    vec2 corner = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
    "    v_uv = corner;\n"
    "    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

const char *kPresentFragmentShader =
    "#version 330 core\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_image;\n"
    "uniform vec2 u_source;\n" // the image's size in texels
    "uniform vec2 u_scale;\n"  // output pixels per texel
    "out vec4 o_color;\n"
    "void main() {\n"
    "    float edge;\n"
    "    vec2 uv = curve_warp(v_uv, edge);\n"
    "    if (edge <= 0.0) {\n"
    "        o_color = vec4(0.0, 0.0, 0.0, 1.0);\n"
    "        return;\n"
    "    }\n"
    "    vec2 texel = uv * u_source;\n"
    "    vec2 scale = max(floor(u_scale), vec2(1.0));\n"
    "    vec2 range = vec2(0.5) - vec2(0.5) / scale;\n"
    "    vec2 off = fract(texel) - vec2(0.5);\n"
    "    vec2 f = (off - clamp(off, -range, range)) * scale + vec2(0.5);\n"
    "    o_color = vec4(texture(u_image, (floor(texel) + f) / u_source).rgb * edge, 1.0);\n"
    "}\n";

// The present of a target larger than the rectangle it is shown in: a box filter over each output pixel's footprint in the source, as taps.x x taps.y bilinear taps
// spread evenly across it (taps = the footprint's size in texels, rounded up). Uses the present's vertex shader; the source is sampled with linear filtering.
const char *kDownsampleFragmentShader =
    "#version 330 core\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_image;\n"
    "uniform vec2 u_source;\n" // the image's size in texels
    "uniform vec2 u_ratio;\n"  // source texels per output pixel
    "uniform vec2 u_taps;\n"   // taps across and down (whole numbers)
    "out vec4 o_color;\n"
    "void main() {\n"
    "    float edge;\n"
    "    vec2 uv = curve_warp(v_uv, edge);\n"
    "    if (edge <= 0.0) {\n"
    "        o_color = vec4(0.0, 0.0, 0.0, 1.0);\n"
    "        return;\n"
    "    }\n"
    "    vec2 centre = uv * u_source;\n"
    "    vec3 sum = vec3(0.0);\n"
    "    for (int j = 0; j < int(u_taps.y); ++j) {\n"
    "        for (int i = 0; i < int(u_taps.x); ++i) {\n"
    "            vec2 along = (vec2(float(i), float(j)) + vec2(0.5)) / u_taps - vec2(0.5);\n"
    "            sum += texture(u_image, (centre + along * u_ratio) / u_source).rgb;\n"
    "        }\n"
    "    }\n"
    "    o_color = vec4(sum / (u_taps.x * u_taps.y) * edge, 1.0);\n"
    "}\n";

// The CRT present (OT_HAL_SDL_PRESENT_CRT), written for this project (no shader pack). Per output pixel, 4 sub-samples across its height, so a window height that is not a
// multiple of the source's gives no moire: each takes the source line it falls in (never blending lines, so the lines stay distinct), 3 taps across the line (a soft
// blur of about one source pixel), and a beam profile down the line: a Gaussian that is wider on bright pixels, so bright pixels darken less between lines. u_mask (the
// output has at least 4 pixels a texel across) adds a faint red, green, blue column mask. The curved screen is not part of it: curve_warp, when g_options.crt_curve is on.
const char *kCrtFragmentShader =
    "#version 330 core\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_image;\n"
    "uniform vec2 u_source;\n" // the image's size in texels
    "uniform vec2 u_scale;\n"  // output pixels per texel
    "uniform float u_mask;\n"  // 1: the aperture mask
    "out vec4 o_color;\n"
    "void main() {\n"
    "    float edge;\n"
    "    vec2 uv = curve_warp(v_uv, edge);\n"
    "    if (edge <= 0.0) {\n"
    "        o_color = vec4(0.0, 0.0, 0.0, 1.0);\n"
    "        return;\n"
    "    }\n"
    "    vec2 texel = uv * u_source;\n"
    "    vec3 sum = vec3(0.0);\n"
    "    for (int k = 0; k < 4; ++k) {\n"
    "        float y = texel.y + ((float(k) + 0.5) / 4.0 - 0.5) / u_scale.y;\n"
    "        float row = floor(y);\n"
    "        float dy = y - row - 0.5;\n"
    "        float v = (row + 0.5) / u_source.y;\n"
    "        vec3 c = texture(u_image, vec2((texel.x - 0.75) / u_source.x, v)).rgb * 0.25 + texture(u_image, vec2(texel.x / u_source.x, v)).rgb * 0.5 +\n"
    "                 texture(u_image, vec2((texel.x + 0.75) / u_source.x, v)).rgb * 0.25;\n"
    "        float sigma = mix(0.22, 0.40, dot(c, vec3(0.299, 0.587, 0.114)));\n"
    "        sum += c * exp(-dy * dy / (2.0 * sigma * sigma));\n"
    "    }\n"
    "    vec3 colour = sum * (1.35 / 4.0);\n"
    "    if (u_mask > 0.5) {\n"
    "        int column = int(mod(floor(gl_FragCoord.x), 3.0));\n"
    "        vec3 mask = vec3(0.72);\n"
    "        mask[column] = 1.0;\n"
    "        colour *= mask * 1.18;\n"
    "    }\n"
    "    o_color = vec4(min(colour, vec3(1.0)) * edge, 1.0);\n"
    "}\n";

// The present of the curved screen when no other present shader is wanted (a linear or nearest scaling): the picture through curve_warp, read with the texture's own
// linear filter, or (u_nearest) by the nearest texel.
const char *kPlainFragmentShader =
    "#version 330 core\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_image;\n"
    "uniform vec2 u_source;\n"   // the image's size in texels
    "uniform float u_nearest;\n" // 1: the nearest texel
    "out vec4 o_color;\n"
    "void main() {\n"
    "    float edge;\n"
    "    vec2 uv = curve_warp(v_uv, edge);\n"
    "    if (edge <= 0.0) {\n"
    "        o_color = vec4(0.0, 0.0, 0.0, 1.0);\n"
    "        return;\n"
    "    }\n"
    "    vec3 colour = u_nearest > 0.5 ? texelFetch(u_image, ivec2(clamp(floor(uv * u_source), vec2(0.0), u_source - vec2(1.0))), 0).rgb : texture(u_image, uv).rgb;\n"
    "    o_color = vec4(colour * edge, 1.0);\n"
    "}\n";

// The PlayStation dither (g_options.psx_dither), over the finished single-sample picture at its own size: the console added this 4 x 4 matrix to each 8-bit channel
// before dropping the low three bits (psx-spx, "GPU Rendering Attributes", dithering; Nocash's PSX specifications). Applied here to the whole picture, not only to the
// shaded polygons as the console did. Output: 5 bits a channel, expanded back to 8 (c * 255 / 31).
const char *kDitherFragmentShader =
    "#version 330 core\n"
    "uniform sampler2D u_image;\n"
    "uniform ivec2 u_size;\n"
    "out vec4 o_color;\n"
    "const int kMatrix[16] = int[16](-4, 0, -3, 1, 2, -2, 3, -1, -3, 1, -4, 0, 3, -1, 2, -2);\n"
    "void main() {\n"
    "    ivec2 p = ivec2(gl_FragCoord.xy);\n"
    "    int d = kMatrix[((u_size.y - 1 - p.y) & 3) * 4 + (p.x & 3)];\n"
    "    vec3 c = floor(texelFetch(u_image, p, 0).rgb * 255.0 + 0.5) + float(d);\n"
    "    c = floor(clamp(c, 0.0, 255.0) / 8.0);\n"
    "    o_color = vec4(c / 31.0, 1.0);\n"
    "}\n";

// Ambient occlusion (g_options.ambient_occlusion). Depth is the game's reciprocal z = near / depth (larger is nearer, cleared to 0), so a view-space position is
// proportional to (ndc x tan_x, ndc y tan_y, 1) / z in units of the near plane. The near plane's size and the field of view are not known to the backend (they are the
// game's, in guest memory): the radius, the field of view and the strengths below were tuned by eye against the Warehouse, the School and New York.
// Pass 1 (half resolution): from a copy of the depth, per pixel the view position, a normal from the smaller depth step on each axis, and taps spread on a
// spiral (rotated per pixel by interleaved gradient noise) within a radius that shrinks with distance; a tap occludes by how far above the surface plane it
// lies, fading out with its distance from the pixel. Output: occlusion (r) and the depth (g, for the blur and the upsample).
// Pass 2: a separable 7-tap blur, weighted by depth similarity. Pass 3 (full resolution): a bilateral upsample of the occlusion multiplied onto the colour.
const char *kAoFragmentShader =
    "#version 330 core\n"
    "uniform sampler2D u_depth;\n"
    "uniform vec4 u_size;\n"   // full width, full height
    "uniform vec4 u_params;\n" // radius (near units), strength, tan of half the vertical field of view, bias
    "uniform int u_taps;\n"
    "out vec2 o_color;\n"
    "float depth_at(ivec2 p) { return texelFetch(u_depth, clamp(p, ivec2(0), ivec2(u_size.xy) - ivec2(1)), 0).r; }\n"
    "vec3 view_pos(vec2 pixel, float z) {\n"
    "    vec2 ndc = pixel / u_size.xy * 2.0 - 1.0;\n"
    "    float tan_y = u_params.z;\n"
    "    return vec3(ndc.x * tan_y * u_size.x / u_size.y, ndc.y * tan_y, 1.0) / max(z, 1e-5);\n"
    "}\n"
    "void main() {\n"
    "    ivec2 base = ivec2(gl_FragCoord.xy) * 2;\n"
    "    float z = depth_at(base);\n"
    "    if (z <= 1e-5) { o_color = vec2(1.0, 0.0); return; }\n"
    "    vec2 centre = vec2(base) + 0.5;\n"
    "    vec3 p = view_pos(centre, z);\n"
    "    float zr = depth_at(base + ivec2(2, 0)); float zl = depth_at(base - ivec2(2, 0));\n"
    "    float zu = depth_at(base + ivec2(0, 2)); float zd = depth_at(base - ivec2(0, 2));\n"
    "    vec3 dx = abs(1.0 / max(zr, 1e-5) - 1.0 / z) < abs(1.0 / z - 1.0 / max(zl, 1e-5)) ? view_pos(centre + vec2(2.0, 0.0), zr) - p : p - view_pos(centre - vec2(2.0, 0.0), zl);\n"
    "    vec3 dy = abs(1.0 / max(zu, 1e-5) - 1.0 / z) < abs(1.0 / z - 1.0 / max(zd, 1e-5)) ? view_pos(centre + vec2(0.0, 2.0), zu) - p : p - view_pos(centre - vec2(0.0, 2.0), zd);\n"
    "    vec3 n = normalize(cross(dx, dy));\n"
    "    if (dot(n, p) > 0.0) n = -n;\n"
    "    float radius = u_params.x;\n"
    "    float focal = u_size.y / (2.0 * u_params.z);\n"
    "    float reach = clamp(radius * z * focal, 3.0, 0.08 * u_size.y);\n"
    "    float noise = fract(52.9829189 * fract(dot(vec2(base), vec2(0.06711056, 0.00583715))));\n"
    "    float sum = 0.0;\n"
    "    for (int i = 0; i < u_taps; ++i) {\n"
    "        float a = float(i) * 2.399963 + noise * 6.2831853;\n"
    "        float r = sqrt((float(i) + 0.5) / float(u_taps));\n"
    "        vec2 sp = centre + vec2(cos(a), sin(a)) * r * reach;\n"
    "        float zs = depth_at(ivec2(sp));\n"
    "        if (zs <= 1e-5) continue;\n"
    "        vec3 v = view_pos(vec2(ivec2(sp)) + 0.5, zs) - p;\n"
    "        float dist = max(length(v), 1e-5);\n"
    "        float occlusion = max(dot(n, v) / dist - u_params.w, 0.0);\n"
    "        sum += occlusion * (1.0 - smoothstep(0.6 * radius, 1.6 * radius, dist));\n"
    "    }\n"
    "    o_color = vec2(clamp(1.0 - u_params.y * sum / float(u_taps), 0.0, 1.0), z);\n"
    "}\n";

const char *kAoBlurFragmentShader =
    "#version 330 core\n"
    "uniform sampler2D u_ao;\n"
    "uniform ivec2 u_dir;\n"
    "out vec2 o_color;\n"
    "void main() {\n"
    "    ivec2 p = ivec2(gl_FragCoord.xy);\n"
    "    ivec2 last = textureSize(u_ao, 0) - ivec2(1);\n"
    "    vec2 c = texelFetch(u_ao, p, 0).rg;\n"
    "    if (c.g <= 0.0) { o_color = c; return; }\n"
    "    float sum = c.r * 4.0;\n"
    "    float total = 4.0;\n"
    "    for (int i = -3; i <= 3; ++i) {\n"
    "        if (i == 0) continue;\n"
    "        vec2 s = texelFetch(u_ao, clamp(p + i * u_dir, ivec2(0), last), 0).rg;\n"
    "        float w = s.g > 0.0 ? float(4 - abs(i)) * exp(-abs(s.g / c.g - 1.0) * 30.0) : 0.0;\n"
    "        sum += s.r * w;\n"
    "        total += w;\n"
    "    }\n"
    "    o_color = vec2(sum / total, c.g);\n"
    "}\n";

const char *kAoCompositeFragmentShader =
    "#version 330 core\n"
    "uniform sampler2D u_depth;\n"
    "uniform sampler2D u_ao;\n"
    "uniform vec2 u_fade;\n" // the depth (reciprocal) below which the occlusion fades out, and the depth at which it is whole
    "out vec4 o_color;\n"
    "void main() {\n"
    "    ivec2 p = ivec2(gl_FragCoord.xy);\n"
    "    float z = texelFetch(u_depth, p, 0).r;\n"
    "    if (z <= 1e-5) { o_color = vec4(1.0); return; }\n"
    "    ivec2 last = textureSize(u_ao, 0) - ivec2(1);\n"
    "    vec2 h = (vec2(p) + 0.5) * 0.5 - 0.5;\n"
    "    ivec2 b = ivec2(floor(h));\n"
    "    vec2 f = h - vec2(b);\n"
    "    float sum = 0.0;\n"
    "    float total = 0.0;\n"
    "    for (int k = 0; k < 4; ++k) {\n"
    "        ivec2 at = b + ivec2(k & 1, k >> 1);\n"
    "        vec2 s = texelFetch(u_ao, clamp(at, ivec2(0), last), 0).rg;\n"
    "        float bilinear = ((k & 1) != 0 ? f.x : 1.0 - f.x) * ((k >> 1) != 0 ? f.y : 1.0 - f.y);\n"
    "        float w = s.g > 0.0 ? bilinear * exp(-abs(s.g / z - 1.0) * 30.0) : 0.0;\n"
    "        sum += s.r * w;\n"
    "        total += w;\n"
    "    }\n"
    "    float ao = total > 1e-4 ? sum / total : 1.0;\n"
    "    ao = mix(1.0, ao, smoothstep(u_fade.x, u_fade.y, z));\n"
    "    o_color = vec4(ao, ao, ao, 1.0);\n"
    "}\n";

const uint32_t kMaxTextures = 8192;
const uint32_t kMaxPalettes = 1024;

struct Texture {
    GLuint name;
    int32_t width;
    int32_t height;
    uint32_t format;
    OtHalHandle palette;
    uint32_t palette_version; // indexed textures: the version last converted
    uint8_t *indices;         // indexed textures: texels kept for palette changes
    uint8_t mips_dirty;       // level 0 changed since the mip chain was built (or it never was)
    uint8_t cutout;           // 0 not looked at since level 0 changed, 1 a cut-out (alpha only 0 or 255, some of each), 2 not
    // texture pack (g_options.texture_pack): width and height stay what the game thinks (its sprite rectangles, the 2D layer); the GL texture has the real size
    int32_t real_width;
    int32_t real_height;
    uint8_t replaced;         // level 0 is a picture from the pack; `cutout` was settled from the original texels and stays
    uint8_t hashed;           // the last whole upload was hashed: `key` is its key (replaced or not)
    uint8_t logged;           // texture_pack_log: bit 0 a 2D draw of this upload was logged, bit 1 a world draw
    uint64_t key;
    uint32_t serial;          // which upload (or creation) of this texture it is now, from g_pack_serial: a picture decoded for an earlier one is not used
    // lit textures (weather.md, W4; only with the atmosphere's list on): a whole upload whose key is on the list is a light source
    uint8_t lit;
    uint8_t lit_offset;       // 0..255 from the key: this texture's lights come on a little before or after the rest at dusk
    float lit_rgb[3];         // the mean colour of its bright texels (the colour of the light it throws on what is near it)
    GLint set_filter;         // the filter and wrap last set on the GL texture by a draw (0: not set); only flush_draws sets them
    GLint set_wrap;
};

struct Palette {
    uint32_t used;
    uint32_t version;
    uint32_t count;
    uint32_t colors[256];
};

Texture g_textures[kMaxTextures];
Palette g_palettes[kMaxPalettes];
SDL_GLContext g_context = 0;
// Texture names made ahead. glGenTextures returns a value, so with NVIDIA's threaded driver it waits for the driver's thread, which is 50-120 ms behind just after a level's
// load (its uploads): the first texture made after a load paid that (texture_create 53-82 ms in the frame after it, measured on the rig 2026-12-01). The names come from
// this pool, made at video_init and filled again only after kNameCalmFrames frames that made no texture, when the driver has long caught up.
const uint32_t kNamePool = 1024;
const uint32_t kNameCalmFrames = 60;
GLuint g_names[kNamePool];
uint32_t g_name_count = 0;
uint32_t g_name_calm = 0;      // frames in a row that made no texture
bool g_name_made = false;      // a texture was made since the last begin_frame
// A frame that made this many textures is a level's load: its present waits for the driver to finish (glFinish after the swap, the level's first picture on the screen), so
// the frames after it do not pay for the load's uploads (the driver's thread 50-80 ms behind; one call in the next frame waited for it: texture_create, then with the name
// pool a texture_update or a draw, 35-55 ms, measured on the rig 2026-12-01)
const uint32_t kLoadCreates = 32;
uint32_t g_frame_creates = 0;
GLuint g_program = 0;
GLuint g_vertex_array = 0;
GLuint g_vertex_buffer = 0;
GLuint g_framebuffer = 0;
GLuint g_color_buffer = 0;
GLuint g_depth_buffer = 0;
GLint g_uniform_target = -1;
GLint g_uniform_mode = -1;
GLint g_uniform_flat = -1;
GLint g_uniform_alpha_test = -1;
GLint g_uniform_alpha_ref = -1;
OtHalVideoMode g_mode;
OtHalSdlVideoOptions g_options = {};
int32_t g_target_width = 0;  // the render target in pixels (the mode's size unless the options say otherwise)
int32_t g_target_height = 0;
int32_t g_samples = 0;       // of the target; 0 = not multisampled
GLuint g_resolve_framebuffer = 0; // a single-sample copy of the target, when it is multisampled or the present samples it
GLuint g_resolve_texture = 0;
GLuint g_present_program = 0;
GLuint g_present_array = 0;
GLint g_present_source = -1;
GLint g_present_scale = -1;
GLuint g_crt_program = 0;
GLuint g_plain_program = 0;       // crt_curve with a linear or nearest scaling
GLint g_plain_source = -1;
GLint g_plain_nearest = -1;
GLint g_crt_source = -1;
GLint g_crt_scale = -1;
GLint g_crt_mask = -1;
GLuint g_dither_program = 0;      // psx_dither: the pass, and the single-sample copy it writes (the present reads that instead of the resolve)
GLint g_dither_size = -1;
GLuint g_dither_texture = 0;
GLuint g_dither_fbo = 0;
GLuint g_downsample_program = 0;
GLint g_downsample_source = -1;
GLint g_downsample_ratio = -1;
GLint g_downsample_taps = -1;
GLint g_uniform_coverage = -1;
GLint g_uniform_sharp = -1;
// The atmosphere program (built at the first grade the host hands over; never otherwise) and its uniforms
GLuint g_atmo_program = 0;
GLint g_atmo_target = -1, g_atmo_mode = -1, g_atmo_flat = -1, g_atmo_alpha_test = -1, g_atmo_alpha_ref = -1, g_atmo_coverage = -1;
GLint g_atmo_grade = -1, g_atmo_tone = -1, g_atmo_fog = -1, g_atmo_distance = -1;
OtHalAtmosphere g_atmo_look;       // the grade of the scene being drawn
bool g_atmo_look_valid = false;
bool g_atmo_look_dirty = false;    // the program does not have g_atmo_look's fog and distance yet
// The atmosphere's program stays current over a run of its draws (a level's world is thousands in a row: switching to it and back for each one doubled the GPU's frame,
// 2026-11-25); leave_atmosphere() makes the plain program current again before a plain draw and before any other work that uses a program or the plain one's uniforms.
bool g_atmo_current = false;
// The camera and the lamp lists change only with a scene's look (ot_hal_sdl_video_gl_atmosphere): sent to the program once a look, not with every draw
uint32_t g_atmo_scene_serial = 0;
uint32_t g_atmo_view_sent = ~0u;   // the look whose camera the program has (~0u: none)
int32_t g_atmo_view_sent_target[2] = {0, 0};
uint32_t g_atmo_lamps_sent = ~0u;  // the look whose lamp lists the program has
int32_t g_plain_coverage = -1;     // u_coverage as last set in the plain program (-1 not set): an atmosphere draw changes the coverage state without it
int g_atmo_class_set = -1;         // the class whose grade the program holds (-1: none)
bool g_atmo_tried = false;
GLint g_atmo_sky_on = -1, g_atmo_sky_h = -1, g_atmo_sky_z = -1, g_atmo_sky_band = -1;
// W6: the level's cover map (ot_hal_sdl_video_gl_cover) as a float texture on unit 2, which nothing else binds; the surface uniforms are sent once a look
GLint g_atmo_surf = -1, g_atmo_surface = -1, g_atmo_reflect = -1, g_atmo_cover_at = -1;
GLuint g_cover_texture = 0;
int32_t g_cover_level = -1;
float g_cover_at[4] = {0.0f, 0.0f, 0.0f, 0.0f};
uint32_t g_atmo_surface_sent = ~0u;   // the look whose surface uniforms the program has
const float kCoverRoof = 240.0f;      // a surface this far above a pixel (world units; the skater is about 164 tall) keeps it dry
// The sky models' band (W3 follow-up): per level, the lowest and highest elevation the sky class covers in each of 128 bins of azimuth, from the draws seen (they are placed by
// the camera's rotation alone, so the band stays put in the directions); a new level forgets the last one's
const int kSkyBins = 128;
float g_sky_band[kSkyBins * 2];
int32_t g_sky_level = -2;
GLint g_atmo_lamp_gain = -1, g_atmo_lit = -1, g_atmo_view_pos = -1, g_atmo_view_inv = -1, g_atmo_proj = -1, g_atmo_screen = -1, g_atmo_lamps = -1, g_atmo_lamp_pos = -1, g_atmo_lamp_col = -1;
// The lit textures and the lamps the lit faces make (W4). The list is the file's (lit_textures.h) with the player's `+` / `-` lines on it; off until the host asks for it.
const int kMaxLitOverrides = 512;
const int kMaxLamps = 768;
const int kLampsShown = 8;
const float kLampReach = 650.0f;      // world units (the skater is about 164 tall)
bool g_lit_watch = false;
uint64_t g_lit_override_key[kMaxLitOverrides];
int8_t g_lit_override_sign[kMaxLitOverrides];
int g_lit_override_count = 0;
struct Lamp {
    float pos[3];
    float rgb[3];
};
Lamp g_lamps[kMaxLamps];             // what the lit faces drawn so far in this level are: points on them
int g_lamp_count = 0;
int32_t g_lamp_level = -2;
int g_lamps_shown = 0;               // the nearest of them to the camera of this scene, handed to the program
float g_lamp_pos[kLampsShown * 4];
float g_lamp_col[kLampsShown * 4];
float g_sharp_width = 0.0f;       // u_sharp as last set (the texture's size, 0 = off); only touched with g_options.sharp_2d
float g_sharp_height = 0.0f;
// Ambient occlusion state (only touched with g_options.ambient_occlusion)
GLuint g_depth_texture = 0;       // the target's depth when it is a texture (multisampled with the target); else 0 and g_depth_buffer is a renderbuffer
GLuint g_ao_depth_texture = 0;    // a single-sample copy of it, made when a pass runs
GLuint g_ao_depth_fbo = 0;
GLuint g_ao_texture[2] = {0, 0};  // half resolution, RG16F: occlusion and depth
GLuint g_ao_fbo[2] = {0, 0};
GLuint g_ao_program = 0;
GLuint g_ao_blur_program = 0;
GLuint g_ao_composite_program = 0;
GLint g_ao_u_size = -1;
GLint g_ao_u_params = -1;
GLint g_ao_u_taps = -1;
GLint g_ao_u_dir = -1;
GLint g_ao_u_fade = -1;
bool g_target_ao = false;         // the target was made for ambient occlusion (the option was on)
bool g_ao_ready = false;          // the programs and buffers exist for the current target
bool g_ao_pending = false;        // a world draw since the last pass
bool g_ao_programs_tried = false;
bool g_ao_after_pass = false;     // a pass ran in this frame (for ao_late)
int32_t g_ao_rect[4] = {0, 0, 0, 0}; // the union of the scissors of those draws, mode pixels: left, top, right, bottom
int32_t g_scissor[4] = {0, 0, 0, 0}; // the scissor as last set, mode pixels: x, y, w, h
// Tuned by eye (see the header comment of the shaders): the radius in near units, the strength, tan of half the vertical field of view, the bias, and the depths
// (reciprocal) between which the occlusion fades in (the far scenery, and the sky drawn at a fixed depth, get none).
const float kAoRadius = 4.0f;
const float kAoStrength = 3.0f;
const float kAoTan = 0.7f;
const float kAoBias = 0.1f;
const float kAoFadeFrom = 0.003f;
const float kAoFadeTo = 0.012f;
int32_t g_supersample_used = 100; // the factor (x100) wanted_target() settled on
// the most bytes a supersampled target may cost (width x height x (8 x samples + 6 with ambient occlusion)). A fixed number, not the card's memory: 1 GB crashed
// an AMD driver stack within seconds of the first frames (2026-11 report), so it is 400 MB
const int64_t kSupersampleBudget = 400000000ll;
int32_t g_coverage_state = -1;    // alpha-to-coverage on (1) or off (0) as last set; -1 not set yet
OtHalVertex *g_line_quads = 0;    // lines widened to quads for a target larger than the mode
uint32_t g_line_capacity = 0;
uint32_t *g_read_back = 0;
// The picture as the present shows it (ot_hal_sdl_video_gl_capture_shown): the window's shown rectangle, read back after a present that does not swap
uint32_t *g_shown_pixels = 0;
size_t g_shown_capacity = 0;     // pixels
int32_t g_shown_width = 0;
int32_t g_shown_height = 0;
bool g_capturing = false;        // video_present is running for a capture: it reads the shown rectangle in place of the swap
OtHalVideoStats g_stats;
// Texture detail (g_options.anisotropy != 0): world draws sample a mip chain through sampler objects. Made on the first draw that needs them, and again when the options change.
GLuint g_samplers[6] = {0, 0, 0, 0, 0, 0}; // [0,1] nearest, [2,3] linear, [4,5] linear with mips and anisotropy; each clamp then repeat
bool g_samplers_made = false;
int32_t g_sampler_anisotropy = -1;
float g_sampler_bias = 0.0f;
bool g_sampler_bound = false;     // a sampler object is bound to unit 0 (the draws' own parameters would not apply)
bool g_anisotropy_checked = false;
float g_anisotropy_limit = 1.0f;  // 1: the driver has no anisotropic filtering
char g_error[256];
// Texture pack: the folders (copied from the options, several joined by '|': the first one holding a key supplies its picture), and the keys of their files, sorted,
// read at the first upload that could use them
char g_pack_dir[1024];
struct PackKey {
    uint64_t key;
    uint32_t dir; // which folder (0 = the first)
};
PackKey *g_pack_keys = 0;
uint32_t g_pack_count = 0;
bool g_pack_scanned = false;
// Pictures decoded off the game's thread (see pack_replace_timed): the frame count of the last burst of uploads (a level's load), and how many uploads this frame has had
uint32_t g_pack_serial = 0;
uint32_t g_pack_upload_frame = 0;
uint32_t g_pack_frame_uploads = 0;
uint32_t g_pack_burst_frame = 0;
bool g_pack_burst_seen = false;
void pack_worker_stop();   // joins the decoding thread, drops what it had not delivered
uint64_t g_draw_ticks = 0; // time_draws: ticks inside video_draw
uint64_t g_swap_ticks = 0; // time_draws: ticks inside SDL_GL_SwapWindow
uint64_t g_present_ticks = 0; // time_draws: ticks inside video_present before the swap
uint64_t g_ao_ticks = 0;      // time_draws: ticks inside the ambient occlusion passes
// time_draws: the GPU's own clock (GL 3.3 timestamp queries) at the frame's start, at the present's start, just before the swap and around each occlusion pass. Each frame
// has a slot of queries; a slot is read when it comes round again, kGpuSlots frames later, and only if the GPU has answered (never waited for: the game would stall on it).
// Resolved apart from the GL list above: a driver without them still runs, with no GPU numbers.
struct GpuQueryApi {
    decltype(&::glGenQueries) gen;
    decltype(&::glQueryCounter) counter;
    decltype(&::glGetQueryObjectiv) get_iv;
    decltype(&::glGetQueryObjectui64v) get_u64;
};
GpuQueryApi g_gpu_api = {0, 0, 0, 0};
const int kGpuSlots = 4;
const int kGpuAoPairs = 4;
struct GpuSlot {
    GLuint query[3 + 2 * kGpuAoPairs]; // 0 the frame's start, 1 the present's start, 2 before the swap, then the occlusion passes' start and end
    int ao_pairs;
    bool pending;                      // stamped, not read yet
};
GpuSlot g_gpu_slots[kGpuSlots];
bool g_gpu_tried = false;
bool g_gpu_ready = false;
int g_gpu_slot = 0;
bool g_gpu_open = false;               // the current frame's start is stamped
uint64_t g_mip_ticks = 0;  // performance-counter ticks spent building mip chains (build_mips), all textures
uint64_t g_shader_ticks = 0; // performance-counter ticks spent compiling shaders
int g_memory_kind = 0;     // log_gpu: 0 no memory query, 1 GL_NVX_gpu_memory_info, 2 GL_ATI_meminfo
// options.diagnostics: the driver's debug messages (KHR_debug), which come on the driver's own thread. Each kind (source, type, id) is counted; the first of a kind is
// queued for ot_hal_sdl_video_gl_driver_message. Asynchronous output only: GL_DEBUG_OUTPUT_SYNCHRONOUS would make the driver call back inside each GL call, which
// on NVIDIA takes its threaded optimisation away (the thing the frame times measure). glGetError is never asked per frame for the same reason: it waits for the driver.
const int kDriverKinds = 128;
const int kDriverQueue = 16;
const int kDriverText = 320;
struct DriverKind {
    uint32_t source, type, id;
};
DriverKind g_driver_kinds[kDriverKinds];
int g_driver_kind_count = 0;
char g_driver_queue[kDriverQueue][kDriverText];
int g_driver_queued = 0;         // waiting in g_driver_queue, oldest first
SDL_Mutex *g_driver_lock = 0;
bool g_driver_on = false;
uint64_t g_pack_ticks = 0; // performance-counter ticks spent in pack_replace (the folder scan, hashing, decoding, uploading), all uploads
const int32_t kPackMaxSide = 1024; // a larger picture is refused (a 256 x 256 texture at 4x)

void set_error(const char *text) {
    OT_SDL(SDL_strlcpy)(g_error, text, sizeof(g_error));
}

// Draw batching (2026-11-25, fix 2 of the long views: OPEN_ITEMS). A long view is 4,000-5,000 of the game's polygons a frame, 3-64 vertices each; one GL call each (a
// buffer upload and about 15 state calls) took 1.5 ms of the main thread. draw_impl does a draw's CPU work and queues its vertices: onto the last run when its GL state
// is the same (one triangle list: a fan is cut into triangles), else as a new run. flush_draws uploads the queue once and replays the runs in the order the draws came
// (the game's painter's order is the picture; GL keeps the order of the triangles within a call), setting only the state that changed from one run to the next. A sky
// draw (each one widens the sky band its own uniform shows), a strip and lines are a run of their own. Whatever draws otherwise, reads the target, changes a texture
// or changes the state a queued draw is drawn with flushes first. OT_GL_BATCH=0: each draw in its own call, at once.
struct DrawRun {
    OtHalDrawState state;  // the run's (every draw in it has the same)
    uint32_t topology;     // OT_HAL_TRIANGLES for a run that can grow
    int32_t mode;          // u_mode
    int32_t sampler;       // the sampler object's index (texture detail on), or -1: the texture's own filter and wrap
    GLint filter;
    GLint wrap;
    float sharp_width;     // u_sharp
    float sharp_height;
    bool textured;
    bool coverage;         // alpha-to-coverage
    bool atmosphere;       // in the atmosphere's program
    bool open;             // a later draw with the same state may join
    uint32_t first;        // its vertices in the queue
    uint32_t count;
};
DrawRun *g_runs = 0;           // the runs queued since the last flush, in the game's order
uint32_t g_run_count = 0;
uint32_t g_run_room = 0;
OtHalVertex *g_queue = 0;      // their vertices, uploaded at the flush in one buffer
uint32_t g_queued = 0;
uint32_t g_queue_room = 0;
int g_batching = 1;            // OT_GL_BATCH=0 turns it off (read at video_init)
void flush_draws();

// the plain program current again after a run of atmosphere draws
void leave_atmosphere() {
    if (g_atmo_current) {
        gl.glUseProgram(g_program);
        g_atmo_current = false;
        ++g_stats.program_switches;
    }
}

// time_draws: the timestamp queries, made at the first frame that wants them
bool gpu_timer_ready() {
    if (!g_options.time_draws) {
        return false;
    }
    if (!g_gpu_tried) {
        g_gpu_tried = true;
        g_gpu_api.gen = reinterpret_cast<decltype(g_gpu_api.gen)>(OT_SDL(SDL_GL_GetProcAddress)("glGenQueries"));
        g_gpu_api.counter = reinterpret_cast<decltype(g_gpu_api.counter)>(OT_SDL(SDL_GL_GetProcAddress)("glQueryCounter"));
        g_gpu_api.get_iv = reinterpret_cast<decltype(g_gpu_api.get_iv)>(OT_SDL(SDL_GL_GetProcAddress)("glGetQueryObjectiv"));
        g_gpu_api.get_u64 = reinterpret_cast<decltype(g_gpu_api.get_u64)>(OT_SDL(SDL_GL_GetProcAddress)("glGetQueryObjectui64v"));
        if (g_gpu_api.gen != 0 && g_gpu_api.counter != 0 && g_gpu_api.get_iv != 0 && g_gpu_api.get_u64 != 0) {
            for (int slot = 0; slot < kGpuSlots; ++slot) {
                g_gpu_api.gen(3 + 2 * kGpuAoPairs, g_gpu_slots[slot].query);
                g_gpu_slots[slot].ao_pairs = 0;
                g_gpu_slots[slot].pending = false;
            }
            g_gpu_ready = true;
        }
    }
    return g_gpu_ready;
}

uint64_t gpu_query_value(GLuint query) {
    GLuint64 value = 0;
    g_gpu_api.get_u64(query, GL_QUERY_RESULT, &value);
    return static_cast<uint64_t>(value);
}

// a slot stamped kGpuSlots frames ago: its times into the stats if the GPU has answered (its last stamp is the swap's; the earlier ones are answered before it)
void gpu_collect(GpuSlot &slot) {
    if (!slot.pending) {
        return;
    }
    slot.pending = false;
    GLint available = 0;
    g_gpu_api.get_iv(slot.query[2], GL_QUERY_RESULT_AVAILABLE, &available);
    if (!available) {
        ++g_stats.gpu_dropped;
        return;
    }
    const uint64_t start = gpu_query_value(slot.query[0]);
    const uint64_t present = gpu_query_value(slot.query[1]);
    const uint64_t end = gpu_query_value(slot.query[2]);
    if (end > start && end - start > 250000000u) {
        return;   // over a quarter second: the frame a level loads in (its textures and chains), not a GPU number; the half second after it would carry it as 15-27 ms a frame
    }
    g_stats.gpu_us += end > start ? (end - start) / 1000u : 0u;
    g_stats.gpu_present_us += end > present ? (end - present) / 1000u : 0u;
    for (int pair = 0; pair < slot.ao_pairs; ++pair) {
        const uint64_t from = gpu_query_value(slot.query[3 + 2 * pair]);
        const uint64_t to = gpu_query_value(slot.query[4 + 2 * pair]);
        g_stats.gpu_ao_us += to > from ? (to - from) / 1000u : 0u;
    }
    ++g_stats.gpu_frames;
}

// the stamps of a frame: its start (the first begin_frame after a present), the present's start, and the end before the swap
void gpu_frame_start() {
    if (g_gpu_open || !gpu_timer_ready()) {
        return;
    }
    GpuSlot &slot = g_gpu_slots[g_gpu_slot];
    gpu_collect(slot);
    g_gpu_api.counter(slot.query[0], GL_TIMESTAMP);
    slot.ao_pairs = 0;
    g_gpu_open = true;
}

void gpu_present_start() {
    if (g_gpu_open) {
        g_gpu_api.counter(g_gpu_slots[g_gpu_slot].query[1], GL_TIMESTAMP);
    }
}

void gpu_frame_end() {
    if (!g_gpu_open) {
        return;
    }
    GpuSlot &slot = g_gpu_slots[g_gpu_slot];
    g_gpu_api.counter(slot.query[2], GL_TIMESTAMP);
    slot.pending = true;
    g_gpu_open = false;
    g_gpu_slot = (g_gpu_slot + 1) % kGpuSlots;
}

// an occlusion pass's start (true: its end is to be stamped too) and end
bool gpu_ao_start() {
    GpuSlot &slot = g_gpu_slots[g_gpu_slot];
    if (!g_gpu_open || slot.ao_pairs >= kGpuAoPairs) {
        return false;
    }
    g_gpu_api.counter(slot.query[3 + 2 * slot.ao_pairs], GL_TIMESTAMP);
    return true;
}

void gpu_ao_end() {
    GpuSlot &slot = g_gpu_slots[g_gpu_slot];
    g_gpu_api.counter(slot.query[4 + 2 * slot.ao_pairs], GL_TIMESTAMP);
    ++slot.ao_pairs;
}

bool load_gl() {
    bool complete = true;
#define OT_GL_RESOLVE(name)                                                                              \
    gl.name = reinterpret_cast<decltype(gl.name)>(OT_SDL(SDL_GL_GetProcAddress)(#name));                  \
    if (gl.name == 0) {                                                                                  \
        set_error("OpenGL lacks " #name);                                                                \
        complete = false;                                                                                \
    }
    OT_GL_FUNCTIONS(OT_GL_RESOLVE)
#undef OT_GL_RESOLVE
#ifdef OPENTONY_GLES
    es = {};
    es.clear_depth = reinterpret_cast<decltype(es.clear_depth)>(OT_SDL(SDL_GL_GetProcAddress)("glClearDepthf"));
    es.level_parameter = reinterpret_cast<decltype(es.level_parameter)>(OT_SDL(SDL_GL_GetProcAddress)("glGetTexLevelParameteriv"));
    if (es.clear_depth == 0 || es.level_parameter == 0) {
        set_error("OpenGL ES lacks glClearDepthf or glGetTexLevelParameteriv");
        complete = false;
    }
    es.tex_image = gl.glTexImage2D;
    es.tex_sub_image = gl.glTexSubImage2D;
    es.read_pixels = gl.glReadPixels;
    gl.glTexImage2D = es_tex_image;
    gl.glTexSubImage2D = es_tex_sub_image;
    gl.glReadPixels = es_read_pixels;
    gl.glClearDepth = es_clear_depth;
    gl.glProvokingVertex = es_provoking_vertex;
    gl.glGetTexImage = es_get_tex_image;
    gl.glTexImage2DMultisample = es_tex_image_multisample;
    gl.glDrawBuffer = es_draw_buffer;
#endif
    return complete;
}

// One line in run.txt naming the GPU and the driver the picture goes through (a crash report says only which DLL faulted), and the video memory where the driver says:
// GL_NVX_gpu_memory_info (total dedicated and what is free now) or GL_ATI_meminfo (what is free now). Neither is standard; with neither the line has no memory
void log_gpu() {
    const char *vendor = reinterpret_cast<const char *>(gl.glGetString(GL_VENDOR));
    const char *renderer = reinterpret_cast<const char *>(gl.glGetString(GL_RENDERER));
    const char *version = reinterpret_cast<const char *>(gl.glGetString(GL_VERSION));
    // 0 = no memory query, 1 = total and free (NVIDIA), 2 = free only (AMD)
    int memory_kind = 0;
    GLint total_mb = 0;
    GLint free_mb = 0;
    GLint count = 0;
    gl.glGetIntegerv(GL_NUM_EXTENSIONS, &count);
    for (GLint index = 0; index < count && memory_kind == 0; ++index) {
        const char *name = reinterpret_cast<const char *>(gl.glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(index)));
        if (name == 0) {
            continue;
        }
        GLint kb[4] = {0, 0, 0, 0};
        if (strcmp(name, "GL_NVX_gpu_memory_info") == 0) {
            GLint free_kb = 0;
            gl.glGetIntegerv(0x9047 /* GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX */, kb);
            gl.glGetIntegerv(0x9049 /* GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX */, &free_kb);
            total_mb = kb[0] / 1024;
            free_mb = free_kb / 1024;
            memory_kind = 1;
        } else if (strcmp(name, "GL_ATI_meminfo") == 0) {
            gl.glGetIntegerv(0x87FC /* TEXTURE_FREE_MEMORY_ATI */, kb);
            free_mb = kb[0] / 1024;
            memory_kind = 2;
        }
    }
    gl.glGetError(); // a query the driver refused leaves an error that is not the draws'
    g_memory_kind = memory_kind;
    // (no snprintf: the 32-bit VC6 SDK has none)
    printf("video: GPU %s | %s | OpenGL %s", vendor != 0 ? vendor : "?", renderer != 0 ? renderer : "?", version != 0 ? version : "?");
    if (memory_kind == 1) {
        printf(", %d MB video memory, %d MB free", total_mb, free_mb);
    } else if (memory_kind == 2) {
        printf(", %d MB of video memory free", free_mb);
    }
    printf("\n");
}

const char *driver_type_name(GLenum type) {
    switch (type) {
    case GL_DEBUG_TYPE_ERROR: return "error";
    case GL_DEBUG_TYPE_DEPRECATED_BEHAVIOR: return "deprecated";
    case GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR: return "undefined";
    case GL_DEBUG_TYPE_PORTABILITY: return "portability";
    case GL_DEBUG_TYPE_PERFORMANCE: return "performance";
    case GL_DEBUG_TYPE_MARKER: return "marker";
    default: return "other";
    }
}

const char *driver_severity_name(GLenum severity) {
    switch (severity) {
    case GL_DEBUG_SEVERITY_HIGH: return "high";
    case GL_DEBUG_SEVERITY_MEDIUM: return "medium";
    case GL_DEBUG_SEVERITY_LOW: return "low";
    default: return "note";
    }
}

// appends text to out (used of capacity), always terminated; no snprintf in the 32-bit VC6 SDK
void append_text(char *out, int *used, int capacity, const char *text, int length) {
    for (int k = 0; (length < 0 ? text[k] != '\0' : k < length) && *used + 1 < capacity; ++k) {
        const char c = text[k];
        out[(*used)++] = c == '\n' || c == '\r' ? ' ' : c;
    }
    out[*used] = '\0';
}

void append_number(char *out, int *used, int capacity, uint32_t value) {
    char digits[12];
    int count = 0;
    do {
        digits[count++] = static_cast<char>('0' + value % 10u);
        value /= 10u;
    } while (value != 0 && count < 11);
    char text[12];
    for (int k = 0; k < count; ++k) {
        text[k] = digits[count - 1 - k];
    }
    append_text(out, used, capacity, text, count);
}

void GLAPIENTRY on_driver_message(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length, const GLchar *message, const void *) {
    if (g_driver_lock == 0) {
        return;
    }
    OT_SDL(SDL_LockMutex)(g_driver_lock);
    ++g_stats.driver_messages;
    g_stats.driver_errors += type == GL_DEBUG_TYPE_ERROR ? 1u : 0u;
    g_stats.driver_performance += type == GL_DEBUG_TYPE_PERFORMANCE ? 1u : 0u;
    bool known = false;
    for (int k = 0; k < g_driver_kind_count && !known; ++k) {
        known = g_driver_kinds[k].source == source && g_driver_kinds[k].type == type && g_driver_kinds[k].id == id;
    }
    if (!known && g_driver_kind_count < kDriverKinds) {
        DriverKind &kind = g_driver_kinds[g_driver_kind_count++];
        kind.source = source;
        kind.type = type;
        kind.id = id;
        if (g_driver_queued < kDriverQueue) {
            char *text = g_driver_queue[g_driver_queued++];
            int used = 0;
            text[0] = '\0';
            append_text(text, &used, kDriverText, driver_type_name(type), -1);
            append_text(text, &used, kDriverText, " ", -1);
            append_text(text, &used, kDriverText, driver_severity_name(severity), -1);
            append_text(text, &used, kDriverText, " #", -1);
            append_number(text, &used, kDriverText, id);
            append_text(text, &used, kDriverText, ": ", -1);
            append_text(text, &used, kDriverText, message != 0 ? message : "", message != 0 ? static_cast<int>(length) : 0);
        }
    }   // a kind past kDriverKinds is counted, not shown
    OT_SDL(SDL_UnlockMutex)(g_driver_lock);
}

// options.diagnostics: the driver's messages asked for, where it has KHR_debug (GL 4.3) or ARB_debug_output (the latter only speaks in a debug context)
void start_driver_messages() {
    if (!g_options.diagnostics || g_driver_on) {
        return;
    }
    typedef void(GLAPIENTRY * Callback)(GLDEBUGPROC, const void *);
    Callback set = reinterpret_cast<Callback>(OT_SDL(SDL_GL_GetProcAddress)("glDebugMessageCallback"));
    const char *which = "KHR_debug";
    if (set == 0) {
        set = reinterpret_cast<Callback>(OT_SDL(SDL_GL_GetProcAddress)("glDebugMessageCallbackARB"));
        which = "ARB_debug_output";
    }
    if (set == 0) {
        printf("video: driver messages: the driver has no debug output\n");
        return;
    }
    if (g_driver_lock == 0) {
        g_driver_lock = OT_SDL(SDL_CreateMutex)();
    }
    if (g_driver_lock == 0) {
        return;
    }
    set(&on_driver_message, 0);
    gl.glEnable(GL_DEBUG_OUTPUT);
    gl.glGetError();   // ARB_debug_output has no GL_DEBUG_OUTPUT switch: the enable is refused there
    // every severity but the notes: NVIDIA sends a note for each buffer it places ("will use VIDEO memory"), thousands a second with the draws' vertex buffer
    typedef void(GLAPIENTRY * Control)(GLenum, GLenum, GLenum, GLsizei, const GLuint *, GLboolean);
    typedef void(GLAPIENTRY * Insert)(GLenum, GLenum, GLuint, GLenum, GLsizei, const GLchar *);
    const bool khr = which[0] == 'K';
    Control control = reinterpret_cast<Control>(OT_SDL(SDL_GL_GetProcAddress)(khr ? "glDebugMessageControl" : "glDebugMessageControlARB"));
    Insert insert = reinterpret_cast<Insert>(OT_SDL(SDL_GL_GetProcAddress)(khr ? "glDebugMessageInsert" : "glDebugMessageInsertARB"));
    if (control != 0) {
        control(GL_DONT_CARE, GL_DONT_CARE, GL_DONT_CARE, 0, 0, GL_TRUE);
        control(GL_DONT_CARE, GL_DONT_CARE, GL_DEBUG_SEVERITY_NOTIFICATION, 0, 0, GL_FALSE);
        gl.glGetError();   // ARB_debug_output has no notes to switch off
    }
    g_driver_on = true;
    printf("video: driver messages on (%s, asynchronous, notes left out)\n", which);
    if (insert != 0) {   // one message of our own: the run's log shows the way from the driver to it works (a "marker" line)
        insert(GL_DEBUG_SOURCE_APPLICATION, khr ? GL_DEBUG_TYPE_MARKER : GL_DEBUG_TYPE_OTHER, 1, GL_DEBUG_SEVERITY_LOW, -1, "THPSource2: the driver's messages reach run.txt");
        gl.glGetError();
    }
}

void stop_driver_messages() {
    if (!g_driver_on) {
        return;
    }
    typedef void(GLAPIENTRY * Callback)(GLDEBUGPROC, const void *);
    Callback set = reinterpret_cast<Callback>(OT_SDL(SDL_GL_GetProcAddress)("glDebugMessageCallback"));
    if (set == 0) {
        set = reinterpret_cast<Callback>(OT_SDL(SDL_GL_GetProcAddress)("glDebugMessageCallbackARB"));
    }
    gl.glDisable(GL_DEBUG_OUTPUT);
    if (set != 0) {
        set(0, 0);
    }
    g_driver_on = false;
}

GLuint compile(GLenum type, const char *source) {
    const uint64_t from = OT_SDL(SDL_GetPerformanceCounter)();
    GLuint shader = gl.glCreateShader(type);
#ifdef OPENTONY_GLES
    const char *body = strchr(source, '\n');
    const char *parts[2] = {"#version 310 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;\n", body != 0 ? body + 1 : source};
    gl.glShaderSource(shader, 2, parts, 0);
#else
    gl.glShaderSource(shader, 1, &source, 0);
#endif
    gl.glCompileShader(shader);
    GLint ok = 0;
    gl.glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);   // the status waits for the compile: the time below is the compile's
    g_shader_ticks += OT_SDL(SDL_GetPerformanceCounter)() - from;
    ++g_stats.shader_compiles;
    if (!ok) {
        gl.glGetShaderInfoLog(shader, sizeof(g_error), 0, g_error);
        gl.glDeleteShader(shader);
        return 0;
    }
    return shader;
}

GLenum gl_factor(uint8_t factor) {
    switch (factor) {
    case OT_HAL_FACTOR_ZERO: return GL_ZERO;
    case OT_HAL_FACTOR_SRC_COLOR: return GL_SRC_COLOR;
    case OT_HAL_FACTOR_INV_SRC_COLOR: return GL_ONE_MINUS_SRC_COLOR;
    case OT_HAL_FACTOR_SRC_ALPHA: return GL_SRC_ALPHA;
    case OT_HAL_FACTOR_INV_SRC_ALPHA: return GL_ONE_MINUS_SRC_ALPHA;
    case OT_HAL_FACTOR_DST_COLOR: return GL_DST_COLOR;
    case OT_HAL_FACTOR_INV_DST_COLOR: return GL_ONE_MINUS_DST_COLOR;
    case OT_HAL_FACTOR_DST_ALPHA: return GL_DST_ALPHA;
    case OT_HAL_FACTOR_INV_DST_ALPHA: return GL_ONE_MINUS_DST_ALPHA;
    default: return GL_ONE;
    }
}

GLenum gl_topology(uint32_t topology) {
    switch (topology) {
    case OT_HAL_TRIANGLE_STRIP: return GL_TRIANGLE_STRIP;
    case OT_HAL_TRIANGLE_FAN: return GL_TRIANGLE_FAN;
    case OT_HAL_LINES: return GL_LINES;
    case OT_HAL_LINE_STRIP: return GL_LINE_STRIP;
    default: return GL_TRIANGLES;
    }
}

void release_target() {
    if (g_framebuffer != 0) {
        gl.glDeleteFramebuffers(1, &g_framebuffer);
        gl.glDeleteRenderbuffers(1, &g_color_buffer);
        if (g_depth_texture != 0) {
            gl.glDeleteTextures(1, &g_depth_texture);
            g_depth_texture = 0;
        } else {
            gl.glDeleteRenderbuffers(1, &g_depth_buffer);
        }
        g_framebuffer = 0;
    }
    if (g_ao_depth_fbo != 0) {
        gl.glDeleteFramebuffers(1, &g_ao_depth_fbo);
        gl.glDeleteTextures(1, &g_ao_depth_texture);
        gl.glDeleteFramebuffers(2, g_ao_fbo);
        gl.glDeleteTextures(2, g_ao_texture);
        g_ao_depth_fbo = 0;
        g_ao_depth_texture = 0;
    }
    g_ao_ready = false;
    g_ao_pending = false;
    if (g_dither_fbo != 0) {
        gl.glDeleteFramebuffers(1, &g_dither_fbo);
        gl.glDeleteTextures(1, &g_dither_texture);
        g_dither_fbo = 0;
        g_dither_texture = 0;
    }
    if (g_resolve_framebuffer != 0) {
        gl.glDeleteFramebuffers(1, &g_resolve_framebuffer);
        gl.glDeleteTextures(1, &g_resolve_texture);
        g_resolve_framebuffer = 0;
        g_resolve_texture = 0;
    }
}

// Whether the target has a single-sample copy: it is multisampled, the present samples it, or the picture is larger than the mode (the downsample reads it)
bool wants_resolve(int32_t width, int32_t height) {
    return g_options.samples >= 2 || g_options.present_filter == OT_HAL_SDL_PRESENT_SHARP || g_options.present_filter == OT_HAL_SDL_PRESENT_CRT || g_options.crt_curve != 0 || g_options.psx_dither != 0 || width > g_mode.width || height > g_mode.height;
}

// A present fragment shader with the curved screen's code after its #version line (a shader too long for the buffer is cut, and fails to compile)
struct CurvedShader {
    char text[8192];
};

void append_shader_text(CurvedShader *shader, size_t *used, const char *text, size_t length) {
    const size_t room = sizeof(shader->text) - 1 - *used;
    const size_t count = length < room ? length : room;
    memcpy(shader->text + *used, text, count);
    *used += count;
    shader->text[*used] = 0;
}

CurvedShader with_curve(const char *fragment) {
    CurvedShader shader;
    size_t used = 0;
    shader.text[0] = 0;
    const char *line_end = strchr(fragment, '\n');
    const size_t head = line_end != 0 ? static_cast<size_t>(line_end - fragment) + 1 : 0;
    append_shader_text(&shader, &used, fragment, head);
    append_shader_text(&shader, &used, kCurveGlsl, strlen(kCurveGlsl));
    append_shader_text(&shader, &used, fragment + head, strlen(fragment + head));
    return shader;
}

// u_curve and u_shown of the program in use: the present's curved screen over a shown rectangle of this size
void set_curve(GLuint program, int32_t width, int32_t height) {
    gl.glUniform1f(gl.glGetUniformLocation(program, "u_curve"), g_options.crt_curve != 0 ? 1.0f : 0.0f);
    gl.glUniform2f(gl.glGetUniformLocation(program, "u_shown"), static_cast<float>(width), static_cast<float>(height));
}

// The programs of the ambient occlusion passes, made at the first target that wants them (never with the option off)
GLuint make_program(const char *vertex_source, const char *fragment_source) {
    GLuint vertex = compile(GL_VERTEX_SHADER, vertex_source);
    GLuint fragment = compile(GL_FRAGMENT_SHADER, fragment_source);
    GLuint program = 0;
    if (vertex != 0 && fragment != 0) {
        program = gl.glCreateProgram();
        gl.glAttachShader(program, vertex);
        gl.glAttachShader(program, fragment);
        gl.glLinkProgram(program);
        GLint linked = 0;
        gl.glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (!linked) {
            gl.glGetProgramInfoLog(program, sizeof(g_error), 0, g_error);
            gl.glDeleteProgram(program);
            program = 0;
        }
    }
    if (vertex != 0) {
        gl.glDeleteShader(vertex);
    }
    if (fragment != 0) {
        gl.glDeleteShader(fragment);
    }
    return program;
}

bool ensure_ao_programs() {
    if (!g_ao_programs_tried) {
        g_ao_programs_tried = true;
        g_ao_program = make_program(kPresentVertexShader, kAoFragmentShader);
        g_ao_blur_program = make_program(kPresentVertexShader, kAoBlurFragmentShader);
        g_ao_composite_program = make_program(kPresentVertexShader, kAoCompositeFragmentShader);
        if (g_ao_program == 0 || g_ao_blur_program == 0 || g_ao_composite_program == 0) {
            printf("video: ambient occlusion unavailable: %s\n", g_error);
            return false;
        }
        gl.glUseProgram(g_ao_program);
        gl.glUniform1i(gl.glGetUniformLocation(g_ao_program, "u_depth"), 0);
        g_ao_u_size = gl.glGetUniformLocation(g_ao_program, "u_size");
        g_ao_u_params = gl.glGetUniformLocation(g_ao_program, "u_params");
        g_ao_u_taps = gl.glGetUniformLocation(g_ao_program, "u_taps");
        gl.glUseProgram(g_ao_blur_program);
        gl.glUniform1i(gl.glGetUniformLocation(g_ao_blur_program, "u_ao"), 0);
        g_ao_u_dir = gl.glGetUniformLocation(g_ao_blur_program, "u_dir");
        gl.glUseProgram(g_ao_composite_program);
        gl.glUniform1i(gl.glGetUniformLocation(g_ao_composite_program, "u_depth"), 0);
        gl.glUniform1i(gl.glGetUniformLocation(g_ao_composite_program, "u_ao"), 1);
        g_ao_u_fade = gl.glGetUniformLocation(g_ao_composite_program, "u_fade");
        gl.glUseProgram(g_program);
        if (g_present_array == 0) {
            gl.glGenVertexArrays(1, &g_present_array);
        }
    }
    return g_ao_program != 0 && g_ao_blur_program != 0 && g_ao_composite_program != 0;
}

// A single-sample 2D texture for the occlusion passes: depth, or RG16F colour, with nearest filtering and no mip chain
GLuint make_ao_texture(GLenum internal_format, GLenum format, GLenum type, int32_t width, int32_t height) {
    GLuint texture = 0;
    gl.glGenTextures(1, &texture);
    gl.glBindTexture(GL_TEXTURE_2D, texture);
    gl.glTexImage2D(GL_TEXTURE_2D, 0, internal_format, width, height, 0, format, type, 0);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return texture;
}

// The single-sample depth copy and the two half-resolution occlusion buffers of a target of this size. False (the passes stay off) when one is incomplete.
bool create_ao_buffers(int32_t width, int32_t height) {
    const int32_t half_width = (width + 1) / 2;
    const int32_t half_height = (height + 1) / 2;
    g_ao_depth_texture = make_ao_texture(GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, width, height);
    gl.glGenFramebuffers(1, &g_ao_depth_fbo);
    gl.glBindFramebuffer(GL_FRAMEBUFFER, g_ao_depth_fbo);
    gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, g_ao_depth_texture, 0);
    gl.glDrawBuffer(GL_NONE);
    gl.glReadBuffer(GL_NONE);
    bool complete = gl.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    gl.glGenFramebuffers(2, g_ao_fbo);
    for (int index = 0; index < 2; ++index) {
        g_ao_texture[index] = make_ao_texture(GL_RG16F, GL_RG, GL_FLOAT, half_width, half_height);
        gl.glBindFramebuffer(GL_FRAMEBUFFER, g_ao_fbo[index]);
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_ao_texture[index], 0);
        complete = complete && gl.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    return complete;
}

// The CRT present's and the dither pass's programs, made the first time a target or a present wants them (never with their options off)
bool g_crt_tried = false;
bool g_dither_tried = false;

void ensure_present_array() {
    if (g_present_array == 0) {
        gl.glGenVertexArrays(1, &g_present_array);
    }
}

bool ensure_crt_program() {
    if (!g_crt_tried) {
        g_crt_tried = true;
        g_crt_program = make_program(kPresentVertexShader, with_curve(kCrtFragmentShader).text);
        if (g_crt_program == 0) {
            printf("video: CRT scaling unavailable: %s\n", g_error);
        } else {
            gl.glUseProgram(g_crt_program);
            gl.glUniform1i(gl.glGetUniformLocation(g_crt_program, "u_image"), 0);
            g_crt_source = gl.glGetUniformLocation(g_crt_program, "u_source");
            g_crt_scale = gl.glGetUniformLocation(g_crt_program, "u_scale");
            g_crt_mask = gl.glGetUniformLocation(g_crt_program, "u_mask");
            gl.glUseProgram(g_program);
            ensure_present_array();
        }
    }
    return g_crt_program != 0;
}

bool g_plain_tried = false;

bool ensure_plain_program() {
    if (!g_plain_tried) {
        g_plain_tried = true;
        g_plain_program = make_program(kPresentVertexShader, with_curve(kPlainFragmentShader).text);
        if (g_plain_program == 0) {
            printf("video: curved screen unavailable: %s\n", g_error);
        } else {
            gl.glUseProgram(g_plain_program);
            gl.glUniform1i(gl.glGetUniformLocation(g_plain_program, "u_image"), 0);
            g_plain_source = gl.glGetUniformLocation(g_plain_program, "u_source");
            g_plain_nearest = gl.glGetUniformLocation(g_plain_program, "u_nearest");
            gl.glUseProgram(g_program);
            ensure_present_array();
        }
    }
    return g_plain_program != 0;
}

bool ensure_dither_program() {
    if (!g_dither_tried) {
        g_dither_tried = true;
        g_dither_program = make_program(kPresentVertexShader, kDitherFragmentShader);
        if (g_dither_program == 0) {
            printf("video: PlayStation dither unavailable: %s\n", g_error);
        } else {
            gl.glUseProgram(g_dither_program);
            gl.glUniform1i(gl.glGetUniformLocation(g_dither_program, "u_image"), 0);
            g_dither_size = gl.glGetUniformLocation(g_dither_program, "u_size");
            gl.glUseProgram(g_program);
            ensure_present_array();
        }
    }
    return g_dither_program != 0;
}

bool create_target(int32_t width, int32_t height) {
    release_target();
    GLint max_samples = 0;
    gl.glGetIntegerv(GL_MAX_SAMPLES, &max_samples);
    g_samples = g_options.samples > max_samples ? max_samples : g_options.samples;
    if (g_samples < 2) {
        g_samples = 0;
    }
    // ambient occlusion needs the depth as a texture; with the option off the depth is the renderbuffer it always was
    g_target_ao = g_options.ambient_occlusion != 0;
    const bool occlusion = g_target_ao && ensure_ao_programs();
    gl.glGenFramebuffers(1, &g_framebuffer);
    gl.glGenRenderbuffers(1, &g_color_buffer);
    gl.glBindRenderbuffer(GL_RENDERBUFFER, g_color_buffer);
    if (g_samples != 0) {
        gl.glRenderbufferStorageMultisample(GL_RENDERBUFFER, g_samples, GL_RGBA8, width, height);
    } else {
        gl.glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
    }
    if (occlusion) {
        const GLenum kind = g_samples != 0 ? GL_TEXTURE_2D_MULTISAMPLE : GL_TEXTURE_2D;
        gl.glGenTextures(1, &g_depth_texture);
        gl.glBindTexture(kind, g_depth_texture);
        if (g_samples != 0) {
            gl.glTexImage2DMultisample(kind, g_samples, GL_DEPTH_COMPONENT24, width, height, GL_TRUE);
        } else {
            gl.glTexImage2D(kind, 0, GL_DEPTH_COMPONENT24, width, height, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, 0);
            gl.glTexParameteri(kind, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            gl.glTexParameteri(kind, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        }
    } else {
        gl.glGenRenderbuffers(1, &g_depth_buffer);
        gl.glBindRenderbuffer(GL_RENDERBUFFER, g_depth_buffer);
        if (g_samples != 0) {
            gl.glRenderbufferStorageMultisample(GL_RENDERBUFFER, g_samples, GL_DEPTH_COMPONENT24, width, height);
        } else {
            gl.glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
        }
    }
    gl.glBindFramebuffer(GL_FRAMEBUFFER, g_framebuffer);
    gl.glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, g_color_buffer);
    if (occlusion) {
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, g_samples != 0 ? GL_TEXTURE_2D_MULTISAMPLE : GL_TEXTURE_2D, g_depth_texture, 0);
    } else {
        gl.glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g_depth_buffer);
    }
    if (gl.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        set_error("incomplete framebuffer");
        return false;
    }
    if (occlusion) {
        g_ao_ready = create_ao_buffers(width, height);
        gl.glBindFramebuffer(GL_FRAMEBUFFER, g_framebuffer);
        if (!g_ao_ready) {
            printf("video: ambient occlusion unavailable: incomplete buffers\n");
        }
    }
    if (g_samples != 0 || wants_resolve(width, height)) {
        gl.glGenFramebuffers(1, &g_resolve_framebuffer);
        gl.glGenTextures(1, &g_resolve_texture);
        gl.glBindTexture(GL_TEXTURE_2D, g_resolve_texture);
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_BGRA, GL_UNSIGNED_BYTE, 0);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        gl.glBindFramebuffer(GL_FRAMEBUFFER, g_resolve_framebuffer);
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_resolve_texture, 0);
        if (gl.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            set_error("incomplete resolve framebuffer");
            return false;
        }
        gl.glBindFramebuffer(GL_FRAMEBUFFER, g_framebuffer);
    }
    if (g_options.psx_dither != 0 && g_resolve_texture != 0 && ensure_dither_program()) {
        // the dithered copy of the picture: the present reads it instead of the resolved target
        gl.glGenFramebuffers(1, &g_dither_fbo);
        gl.glGenTextures(1, &g_dither_texture);
        gl.glBindTexture(GL_TEXTURE_2D, g_dither_texture);
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_BGRA, GL_UNSIGNED_BYTE, 0);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        gl.glBindFramebuffer(GL_FRAMEBUFFER, g_dither_fbo);
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_dither_texture, 0);
        if (gl.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            printf("video: PlayStation dither unavailable: incomplete buffer\n");
            gl.glDeleteFramebuffers(1, &g_dither_fbo);
            gl.glDeleteTextures(1, &g_dither_texture);
            g_dither_fbo = 0;
            g_dither_texture = 0;
        }
        gl.glBindFramebuffer(GL_FRAMEBUFFER, g_framebuffer);
    }
    if (g_samples != 0) {
        if (kContextProfile != SDL_GL_CONTEXT_PROFILE_ES) gl.glEnable(GL_MULTISAMPLE);
    } else {
        if (kContextProfile != SDL_GL_CONTEXT_PROFILE_ES) gl.glDisable(GL_MULTISAMPLE);
    }
    gl.glViewport(0, 0, width, height);
    g_target_width = width;
    g_target_height = height;
    if (g_read_back != 0) {
        OT_SDL(SDL_free)(g_read_back);
    }
    g_read_back = static_cast<uint32_t *>(OT_SDL(SDL_malloc)(static_cast<size_t>(width) * height * 8u));
    return g_read_back != 0;
}

// The rectangle of a `width` x `height` window the picture covers: all of it when stretched, else the largest one of the mode's shape, centred.
void shown_rectangle(int width, int height, int *left, int *bottom, int *shown_width, int *shown_height) {
    *shown_width = width;
    *shown_height = height;
    if (!g_options.stretch && g_mode.width > 0 && g_mode.height > 0) {
        *shown_height = static_cast<int>(static_cast<long long>(width) * g_mode.height / g_mode.width);
        if (*shown_height > height) {
            *shown_height = height;
            *shown_width = static_cast<int>(static_cast<long long>(height) * g_mode.width / g_mode.height);
        }
    }
    *left = (width - *shown_width) / 2;
    *bottom = (height - *shown_height) / 2;
}

// The driver's limits, asked once: a glGet is a point where the driver's thread must have caught up with every call queued before it, so asking each frame made
// the first frame after a level's load (130 texture chains and a world's first draws queued behind it) wait 80-120 ms in it
GLint g_limit_renderbuffer = -1;
GLint g_limit_samples = -1;

// The size the options ask of the target: the mode's, a fixed one, or what the picture covers of the window
void wanted_target(int32_t *width, int32_t *height) {
    *width = g_mode.width;
    *height = g_mode.height;
    if (g_options.follow_window) {
        SDL_Window *window = ot_hal_sdl_window_get();
        int window_width = 0;
        int window_height = 0;
        if (window != 0 && OT_SDL(SDL_GetWindowSizeInPixels)(window, &window_width, &window_height) && window_width > 0 && window_height > 0) {
            int left = 0;
            int bottom = 0;
            int shown_width = 0;
            int shown_height = 0;
            shown_rectangle(window_width, window_height, &left, &bottom, &shown_width, &shown_height);
            if (shown_width > 0 && shown_height > 0) {
                *width = shown_width;
                *height = shown_height;
            }
        }
    } else if (g_options.target_width > 0 && g_options.target_height > 0) {
        *width = g_options.target_width;
        *height = g_options.target_height;
    }
    if (g_limit_renderbuffer < 0) {
        g_limit_renderbuffer = 0;
        gl.glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &g_limit_renderbuffer);
        g_limit_samples = 0;
        gl.glGetIntegerv(GL_MAX_SAMPLES, &g_limit_samples);
    }
    const GLint limit = g_limit_renderbuffer;
    g_supersample_used = 100;
    if (g_options.supersample > 100 && (g_options.follow_window || (g_options.target_width > 0 && g_options.target_height > 0))) {
        // the largest factor up to the one asked (in steps of 5%) whose target fits the driver's size limit and about 400 MB: width x height x (4 colour + 4 depth) x samples
        // (the budget limits only the factor: a window-sized target is made whatever it costs)
        const GLint max_samples = g_limit_samples;
        const int64_t samples = g_options.samples < 2 ? 1 : (g_options.samples > max_samples ? (max_samples < 1 ? 1 : max_samples) : g_options.samples);
        for (int32_t factor = g_options.supersample > 400 ? 400 : g_options.supersample; factor > 100; factor -= 5) {
            const int64_t scaled_width = (static_cast<int64_t>(*width) * factor / 100 + 1) & ~static_cast<int64_t>(1);
            const int64_t scaled_height = (static_cast<int64_t>(*height) * factor / 100 + 1) & ~static_cast<int64_t>(1);
            // (ambient occlusion adds a single-sample depth copy, 4 bytes, and two half-resolution RG16F buffers, 2 bytes, a pixel)
            if ((limit > 0 && (scaled_width > limit || scaled_height > limit)) ||
                scaled_width * scaled_height * (8 * samples + (g_options.ambient_occlusion != 0 ? 6 : 0)) > kSupersampleBudget) {
                continue;
            }
            *width = static_cast<int32_t>(scaled_width);
            *height = static_cast<int32_t>(scaled_height);
            g_supersample_used = factor;
            break;
        }
    }
    if (limit > 0 && (*width > limit || *height > limit)) {
        // still too big (a fixed size, or the window itself): the largest target of the same shape the driver takes
        const double fit = static_cast<double>(limit) / static_cast<double>(*width > *height ? *width : *height);
        *width = static_cast<int32_t>(static_cast<double>(*width) * fit) & ~1;
        *height = static_cast<int32_t>(static_cast<double>(*height) * fit) & ~1;
        if (*width < 2 || *height < 2) {
            *width = g_mode.width;
            *height = g_mode.height;
        }
    }
}

bool create_wanted_target() {
    int32_t width = 0;
    int32_t height = 0;
    wanted_target(&width, &height);
    return create_target(width, height);
}

// lround, which the VC6 SDK headers of the video_replay target lack: half away from zero
int64_t round_away(double value) { return static_cast<int64_t>(value >= 0.0 ? floor(value + 0.5) : ceil(value - 0.5)); }

// GL_EXT_texture_filter_anisotropic / ARB_texture_filter_anisotropic and its limit (1 without them)
void check_anisotropy() {
    if (g_anisotropy_checked) {
        return;
    }
    g_anisotropy_checked = true;
    GLint count = 0;
    gl.glGetIntegerv(GL_NUM_EXTENSIONS, &count);
    for (GLint index = 0; index < count; ++index) {
        const char *name = reinterpret_cast<const char *>(gl.glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(index)));
        if (name != 0 && (strcmp(name, "GL_EXT_texture_filter_anisotropic") == 0 || strcmp(name, "GL_ARB_texture_filter_anisotropic") == 0)) {
            GLfloat limit = 1.0f;
            gl.glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &limit);
            if (limit > 1.0f) {
                g_anisotropy_limit = limit;
            }
            return;
        }
    }
}

void release_samplers() {
    if (g_samplers_made) {
        gl.glDeleteSamplers(6, g_samplers);
        g_samplers_made = false;
    }
}

// The LOD bias of the world's filtered draws: the option's, and -log2 of the supersampling factor (at most -2), so a texture is as sharp as it is at the picture's own size
float world_lod_bias() {
    float bias = g_options.lod_bias;
    if (g_supersample_used > 100) {
        const float sharpen = -static_cast<float>(log(static_cast<double>(g_supersample_used) / 100.0) / 0.6931471805599453);
        bias += sharpen < -2.0f ? -2.0f : sharpen;
    }
    return bias;
}

// The six samplers for the options' anisotropy (1 = trilinear, 2..16 = that many taps up to the driver's limit) and LOD bias
bool samplers_current() {
    return g_samplers_made && g_sampler_anisotropy == g_options.anisotropy && g_sampler_bias == world_lod_bias();
}

void ensure_samplers() {
    if (samplers_current()) {
        return;
    }
    check_anisotropy();
    release_samplers();
    gl.glGenSamplers(6, g_samplers);
    float taps = static_cast<float>(g_options.anisotropy);
    if (taps > g_anisotropy_limit) {
        taps = g_anisotropy_limit;
    }
    for (int index = 0; index < 6; ++index) {
        const GLuint sampler = g_samplers[index];
        const GLint wrap = (index & 1) ? GL_REPEAT : GL_CLAMP_TO_EDGE;
        const GLint min_filter = index < 2 ? GL_NEAREST : index < 4 ? GL_LINEAR : GL_LINEAR_MIPMAP_LINEAR;
        gl.glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, min_filter);
        gl.glSamplerParameteri(sampler, GL_TEXTURE_MAG_FILTER, index < 2 ? GL_NEAREST : GL_LINEAR);
        gl.glSamplerParameteri(sampler, GL_TEXTURE_WRAP_S, wrap);
        gl.glSamplerParameteri(sampler, GL_TEXTURE_WRAP_T, wrap);
        if (index >= 4) {
            if (taps > 1.0f) {
                gl.glSamplerParameterf(sampler, GL_TEXTURE_MAX_ANISOTROPY_EXT, taps);
            }
            if (world_lod_bias() != 0.0f) {
                gl.glSamplerParameterf(sampler, GL_TEXTURE_LOD_BIAS, world_lod_bias());
            }
        }
    }
    g_samplers_made = true;
    g_sampler_anisotropy = g_options.anisotropy;
    g_sampler_bias = world_lod_bias();
}

// The mip chain of a texture whose alpha is a cut-out (every texel 0 or 255: a fence, a leaf, a chain-link). Averaged alpha would thin it out with distance, and the
// colour of the clear texels would darken its edges, so: each level averages colour weighted by alpha, and its alpha is scaled (clipped at 1) until the share of
// texels past the cut-off (one half) is the base level's. `base` is level 0 as BGRA. False when there is nothing to preserve (opaque, or alpha that is not a cut-out):
// the caller lets the driver build the chain. `smooth`: level 0 is a picture from the texture pack of a texture that is a cut-out, whose alpha an upscaler made smooth;
// it counts as a cut-out all the same, its coverage being the texels at one half or more (for alpha of 0 and 255 only, the same count as without).
struct MipTexel {
    float r, g, b, a; // colour 0..255, alpha 0..1 (the true average, which the next level is made from)
};

bool build_cutout_mips(const uint32_t *base, int32_t width, int32_t height, bool smooth) {
    const uint32_t texels = static_cast<uint32_t>(width) * static_cast<uint32_t>(height);
    uint32_t covered = 0;
    for (uint32_t index = 0; index < texels; ++index) {
        const uint32_t alpha = base[index] >> 24;
        if (!smooth && alpha != 0 && alpha != 255) {
            return false;
        }
        covered += alpha >= 128 ? 1u : 0u;
    }
    if (covered == 0 || covered == texels || width * height < 2) {
        return false;
    }
    const float target = static_cast<float>(covered) / static_cast<float>(texels);
    MipTexel *previous = static_cast<MipTexel *>(OT_SDL(SDL_malloc)(sizeof(MipTexel) * texels));
    MipTexel *current = static_cast<MipTexel *>(OT_SDL(SDL_malloc)(sizeof(MipTexel) * texels));
    uint32_t *bytes = static_cast<uint32_t *>(OT_SDL(SDL_malloc)(sizeof(uint32_t) * texels));
    if (previous == 0 || current == 0 || bytes == 0) {
        OT_SDL(SDL_free)(previous);
        OT_SDL(SDL_free)(current);
        OT_SDL(SDL_free)(bytes);
        return false;
    }
    for (uint32_t index = 0; index < texels; ++index) {
        previous[index].r = static_cast<float>((base[index] >> 16) & 0xffu);
        previous[index].g = static_cast<float>((base[index] >> 8) & 0xffu);
        previous[index].b = static_cast<float>(base[index] & 0xffu);
        previous[index].a = static_cast<float>(base[index] >> 24) / 255.0f;
    }
    int32_t source_width = width;
    int32_t source_height = height;
    for (int32_t level = 1; source_width > 1 || source_height > 1; ++level) {
        const int32_t level_width = source_width > 1 ? source_width / 2 : 1;
        const int32_t level_height = source_height > 1 ? source_height / 2 : 1;
        const uint32_t count = static_cast<uint32_t>(level_width) * static_cast<uint32_t>(level_height);
        for (int32_t y = 0; y < level_height; ++y) {
            for (int32_t x = 0; x < level_width; ++x) {
                float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f, plain_r = 0.0f, plain_g = 0.0f, plain_b = 0.0f;
                for (int32_t k = 0; k < 4; ++k) {
                    const int32_t sx = (2 * x + (k & 1)) < source_width ? 2 * x + (k & 1) : source_width - 1;
                    const int32_t sy = (2 * y + (k >> 1)) < source_height ? 2 * y + (k >> 1) : source_height - 1;
                    const MipTexel &texel = previous[sy * source_width + sx];
                    r += texel.r * texel.a;
                    g += texel.g * texel.a;
                    b += texel.b * texel.a;
                    plain_r += texel.r;
                    plain_g += texel.g;
                    plain_b += texel.b;
                    a += texel.a;
                }
                MipTexel &out = current[y * level_width + x];
                out.a = a * 0.25f;
                out.r = a > 0.0f ? r / a : plain_r * 0.25f;
                out.g = a > 0.0f ? g / a : plain_g * 0.25f;
                out.b = a > 0.0f ? b / a : plain_b * 0.25f;
            }
        }
        // the smallest scale (1..64) that gives the base level's share of texels past one half
        float scale = 1.0f;
        uint32_t past = 0;
        for (uint32_t index = 0; index < count; ++index) {
            past += current[index].a > 0.5f ? 1u : 0u;
        }
        if (static_cast<float>(past) < target * static_cast<float>(count)) {
            float low = 1.0f;
            float high = 64.0f;
            for (int step = 0; step < 14; ++step) {
                const float middle = (low + high) * 0.5f;
                uint32_t over = 0;
                for (uint32_t index = 0; index < count; ++index) {
                    over += current[index].a * middle > 0.5f ? 1u : 0u;
                }
                if (static_cast<float>(over) >= target * static_cast<float>(count)) {
                    high = middle;
                } else {
                    low = middle;
                }
            }
            scale = high;
        }
        for (uint32_t index = 0; index < count; ++index) {
            const float alpha = current[index].a * scale;
            const uint32_t a8 = static_cast<uint32_t>((alpha > 1.0f ? 1.0f : alpha) * 255.0f + 0.5f);
            bytes[index] = (a8 << 24) | (static_cast<uint32_t>(current[index].r + 0.5f) << 16) | (static_cast<uint32_t>(current[index].g + 0.5f) << 8) |
                           static_cast<uint32_t>(current[index].b + 0.5f);
        }
        gl.glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA8, level_width, level_height, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, bytes);
        MipTexel *swap = previous;
        previous = current;
        current = swap;
        source_width = level_width;
        source_height = level_height;
    }
    OT_SDL(SDL_free)(previous);
    OT_SDL(SDL_free)(current);
    OT_SDL(SDL_free)(bytes);
    return true;
}

// The mip chain of the bound texture, from its level 0 as it is now: `known` is that level (BGRA, as the texture holds it), or 0 to read it back from the texture
void build_mips(Texture &texture, const uint32_t *known = 0) {
    uint32_t *read = 0;
    if (known == 0) {
        read = static_cast<uint32_t *>(OT_SDL(SDL_malloc)(static_cast<size_t>(texture.real_width) * texture.real_height * 4u));
        if (read != 0) {
            gl.glGetTexImage(GL_TEXTURE_2D, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, read);   // the driver's thread must have caught up with everything queued before this
        }
    }
    const uint32_t *base = known != 0 ? known : read;
    bool built = false;
    if (base != 0) {
        built = build_cutout_mips(base, texture.real_width, texture.real_height, texture.replaced && texture.cutout == 1);
        g_stats.mip_cutouts += built ? 1u : 0u;
        if (!texture.replaced) {
            texture.cutout = built ? 1 : 2; // a replaced texture's class is its original's: an upscaled alpha is smooth, which would drop it out of the cut-out path
        }
        OT_SDL(SDL_free)(read);
    }
    if (!built) {
        gl.glGenerateMipmap(GL_TEXTURE_2D);
    }
}

// Whether the bound texture is a cut-out (every texel's alpha 0 or 255, some of each), looked at once after its texels change (build_mips settles it too)
bool is_cutout(Texture &texture) {
    if (texture.cutout == 0) {
        const uint32_t texels = static_cast<uint32_t>(texture.width) * static_cast<uint32_t>(texture.height);
        uint32_t *base = static_cast<uint32_t *>(OT_SDL(SDL_malloc)(static_cast<size_t>(texels) * 4u));
        texture.cutout = 2;
        if (base != 0) {
            gl.glGetTexImage(GL_TEXTURE_2D, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, base);
            uint32_t clear = 0;
            uint32_t solid = 0;
            for (uint32_t index = 0; index < texels; ++index) {
                const uint32_t alpha = base[index] >> 24;
                clear += alpha == 0 ? 1u : 0u;
                solid += alpha == 255 ? 1u : 0u;
            }
            texture.cutout = (clear != 0 && solid != 0 && clear + solid == texels) ? 1 : 2;
            OT_SDL(SDL_free)(base);
        }
    }
    return texture.cutout == 1;
}

// A rectangle in mode pixels (top-left origin) as the target's scissor
void scissor_mode(int32_t x, int32_t y, int32_t w, int32_t h) {
    if (g_run_count != 0 && (x != g_scissor[0] || y != g_scissor[1] || w != g_scissor[2] || h != g_scissor[3])) {
        flush_draws();   // the queued draws are clipped to the scissor they came with
    }
    g_scissor[0] = x;
    g_scissor[1] = y;
    g_scissor[2] = w;
    g_scissor[3] = h;
    if (g_target_width == g_mode.width && g_target_height == g_mode.height) {
        gl.glScissor(x, g_mode.height - y - h, w, h);
        return;
    }
    const double sx = static_cast<double>(g_target_width) / g_mode.width;
    const double sy = static_cast<double>(g_target_height) / g_mode.height;
    const int32_t left = static_cast<int32_t>(round_away(x * sx));
    const int32_t right = static_cast<int32_t>(round_away((x + w) * sx));
    const int32_t top = static_cast<int32_t>(round_away(y * sy));
    const int32_t bottom = static_cast<int32_t>(round_away((y + h) * sy));
    gl.glScissor(left, g_target_height - bottom, right - left, bottom - top);
}

// The single-sample picture of the target: the target itself, or its copy (made here) when there is one
GLuint resolved_target() {
    if (g_resolve_framebuffer == 0) {
        return g_framebuffer;
    }
    gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, g_framebuffer);
    gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_resolve_framebuffer);
    gl.glDisable(GL_SCISSOR_TEST);
    gl.glBlitFramebuffer(0, 0, g_target_width, g_target_height, 0, 0, g_target_width, g_target_height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    gl.glEnable(GL_SCISSOR_TEST);
    gl.glBindFramebuffer(GL_FRAMEBUFFER, g_framebuffer);
    return g_resolve_framebuffer;
}

// The ambient occlusion passes over the part of the frame the world draws since the last pass covered (g_ao_rect). Leaves the state a draw expects: the target
// bound, the main program and vertex array, the full viewport, the scissor as it was.
void ao_apply() {
    if (!g_ao_pending) {
        return;
    }
    flush_draws();   // the world draws queued are part of what the pass darkens
    leave_atmosphere();
    g_ao_pending = false;
    if (!g_ao_ready) {
        return;
    }
    const uint64_t timed_from = g_options.time_draws ? OT_SDL(SDL_GetPerformanceCounter)() : 0;
    const bool gpu_timed = g_options.time_draws && gpu_ao_start();
    const int32_t saved[4] = {g_scissor[0], g_scissor[1], g_scissor[2], g_scissor[3]};
    const int32_t half_width = (g_target_width + 1) / 2;
    const int32_t half_height = (g_target_height + 1) / 2;
    // the draws that follow may leave these on: the coverage would take the composite's alpha, a sampler object would replace the textures' own parameters
    if (g_coverage_state == 1) {
        g_coverage_state = 0;
        g_plain_coverage = 0;
        gl.glUniform1i(g_uniform_coverage, 0);
        gl.glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    }
    if (g_sampler_bound) {
        gl.glBindSampler(0, 0);
        g_sampler_bound = false;
    }
    gl.glDisable(GL_SCISSOR_TEST);
    gl.glDisable(GL_BLEND);
    gl.glDisable(GL_DEPTH_TEST);
    gl.glDepthMask(GL_FALSE);
    // a single-sample copy of the depth (the multisampled one is resolved by taking a sample)
    gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, g_framebuffer);
    gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_ao_depth_fbo);
    gl.glBlitFramebuffer(0, 0, g_target_width, g_target_height, 0, 0, g_target_width, g_target_height, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    gl.glBindVertexArray(g_present_array);
    gl.glActiveTexture(GL_TEXTURE0);
    // 1: the occlusion, from the depth copy
    gl.glBindFramebuffer(GL_FRAMEBUFFER, g_ao_fbo[0]);
    gl.glViewport(0, 0, half_width, half_height);
    gl.glUseProgram(g_ao_program);
    gl.glUniform4f(g_ao_u_size, static_cast<float>(g_target_width), static_cast<float>(g_target_height), 0.0f, 0.0f);
    gl.glUniform4f(g_ao_u_params, kAoRadius, kAoStrength, kAoTan, kAoBias);
    gl.glUniform1i(g_ao_u_taps, g_options.ambient_occlusion >= 2 ? 12 : 8);
    gl.glBindTexture(GL_TEXTURE_2D, g_ao_depth_texture);
    gl.glDrawArrays(GL_TRIANGLES, 0, 3);
    // 2: the blur, across and then down (the result is in the first buffer again)
    gl.glUseProgram(g_ao_blur_program);
    gl.glBindFramebuffer(GL_FRAMEBUFFER, g_ao_fbo[1]);
    gl.glUniform2i(g_ao_u_dir, 1, 0);
    gl.glBindTexture(GL_TEXTURE_2D, g_ao_texture[0]);
    gl.glDrawArrays(GL_TRIANGLES, 0, 3);
    gl.glBindFramebuffer(GL_FRAMEBUFFER, g_ao_fbo[0]);
    gl.glUniform2i(g_ao_u_dir, 0, 1);
    gl.glBindTexture(GL_TEXTURE_2D, g_ao_texture[1]);
    gl.glDrawArrays(GL_TRIANGLES, 0, 3);
    // 3: multiplied onto the colour, inside the part of the frame the world covered
    gl.glBindFramebuffer(GL_FRAMEBUFFER, g_framebuffer);
    gl.glViewport(0, 0, g_target_width, g_target_height);
    scissor_mode(g_ao_rect[0], g_ao_rect[1], g_ao_rect[2] - g_ao_rect[0], g_ao_rect[3] - g_ao_rect[1]);
    gl.glEnable(GL_SCISSOR_TEST);
    gl.glEnable(GL_BLEND);
    gl.glBlendFuncSeparate(GL_DST_COLOR, GL_ZERO, GL_ZERO, GL_ONE);
    gl.glBlendEquation(GL_FUNC_ADD);
    gl.glUseProgram(g_ao_composite_program);
    gl.glUniform2f(g_ao_u_fade, kAoFadeFrom, kAoFadeTo);
    gl.glActiveTexture(GL_TEXTURE1);
    gl.glBindTexture(GL_TEXTURE_2D, g_ao_texture[0]);
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glBindTexture(GL_TEXTURE_2D, g_ao_depth_texture);
    gl.glDrawArrays(GL_TRIANGLES, 0, 3);
    gl.glDisable(GL_BLEND);
    gl.glUseProgram(g_program);
    gl.glBindVertexArray(g_vertex_array);
    scissor_mode(saved[0], saved[1], saved[2], saved[3]);
    ++g_stats.ao_passes;
    g_ao_after_pass = true;
    if (gpu_timed) {
        gpu_ao_end();
    }
    if (g_options.time_draws) {
        g_ao_ticks += OT_SDL(SDL_GetPerformanceCounter)() - timed_from;
        g_stats.ao_us = g_ao_ticks * 1000000u / OT_SDL(SDL_GetPerformanceFrequency)();
    }
}

void names_fill() {
    if (g_name_count < kNamePool) {
        gl.glGenTextures(static_cast<GLsizei>(kNamePool - g_name_count), g_names + g_name_count);
        g_name_count = kNamePool;
    }
}

GLuint name_take() {
    g_name_made = true;
    ++g_frame_creates;
    if (g_name_count == 0) {
        names_fill();   // a pool used up between calm frames: made now, as before
    }
    return g_names[--g_name_count];
}

// at each begin_frame: the pool filled again after a calm stretch
void names_between_frames() {
    g_frame_creates = 0;
    g_name_calm = g_name_made ? 0 : g_name_calm + 1;
    g_name_made = false;
    if (g_name_calm >= kNameCalmFrames && g_name_count < kNamePool / 2) {
        names_fill();
    }
}

void names_release() {
    if (g_name_count != 0) {
        gl.glDeleteTextures(static_cast<GLsizei>(g_name_count), g_names);
    }
    g_name_count = 0;
    g_name_calm = 0;
    g_name_made = false;
}

int OT_HAL_CALL video_init(const OtHalVideoMode *mode) {
    SDL_Window *window = ot_hal_sdl_window_get();
    if (window == 0) {
        set_error("no SDL window");
        return 0;
    }
    g_context = OT_SDL(SDL_GL_CreateContext)(window);
    if (g_context == 0) {
        set_error(OT_SDL(SDL_GetError)());
        return 0;
    }
    OT_SDL(SDL_GL_MakeCurrent)(window, g_context);
    if (!load_gl()) {
        return 0;
    }
    log_gpu();
    names_fill();
    memset(&g_stats, 0, sizeof(g_stats));   // before the first compile, which counts (the rest of the state is reset below, as before)
    g_shader_ticks = 0;
    start_driver_messages();
    GLuint vertex = compile(GL_VERTEX_SHADER, kVertexShader);
    GLuint fragment = compile(GL_FRAGMENT_SHADER, kFragmentShader);
    if (vertex == 0 || fragment == 0) {
        return 0;
    }
    g_program = gl.glCreateProgram();
    gl.glAttachShader(g_program, vertex);
    gl.glAttachShader(g_program, fragment);
    gl.glLinkProgram(g_program);
    GLint linked = 0;
    gl.glGetProgramiv(g_program, GL_LINK_STATUS, &linked);
    gl.glDeleteShader(vertex);
    gl.glDeleteShader(fragment);
    if (!linked) {
        gl.glGetProgramInfoLog(g_program, sizeof(g_error), 0, g_error);
        return 0;
    }
    gl.glUseProgram(g_program);
    g_uniform_target = gl.glGetUniformLocation(g_program, "u_target");
    g_uniform_mode = gl.glGetUniformLocation(g_program, "u_mode");
    g_uniform_flat = gl.glGetUniformLocation(g_program, "u_flat");
    g_uniform_alpha_test = gl.glGetUniformLocation(g_program, "u_alpha_test");
    g_uniform_alpha_ref = gl.glGetUniformLocation(g_program, "u_alpha_ref");
    g_uniform_coverage = gl.glGetUniformLocation(g_program, "u_coverage");
    g_uniform_sharp = gl.glGetUniformLocation(g_program, "u_sharp");
    g_sharp_width = 0.0f;
    g_sharp_height = 0.0f;
    g_coverage_state = -1;
    g_plain_coverage = -1;
    g_atmo_current = false;   // a new plain program is current
    gl.glUniform1i(gl.glGetUniformLocation(g_program, "u_texture"), 0);

    gl.glGenVertexArrays(1, &g_vertex_array);
    gl.glBindVertexArray(g_vertex_array);
    gl.glGenBuffers(1, &g_vertex_buffer);
    gl.glBindBuffer(GL_ARRAY_BUFFER, g_vertex_buffer);
    gl.glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(OtHalVertex), reinterpret_cast<void *>(0));
    gl.glVertexAttribPointer(1, kColourSize, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(OtHalVertex), reinterpret_cast<void *>(16));
    gl.glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(OtHalVertex), reinterpret_cast<void *>(24));
    gl.glEnableVertexAttribArray(0);
    gl.glEnableVertexAttribArray(1);
    gl.glEnableVertexAttribArray(2);
    gl.glProvokingVertex(GL_FIRST_VERTEX_CONVENTION);
    {
        const char *batch = getenv("OT_GL_BATCH");
        g_batching = (batch != 0 && strcmp(batch, "0") == 0) ? 0 : 1;
        if (g_batching == 0) {
            printf("video: draws not batched (OT_GL_BATCH=0)\n");
        }
    }
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl.glPixelStorei(GL_PACK_ALIGNMENT, 1);
    gl.glDepthFunc(GL_LEQUAL);
    gl.glEnable(GL_SCISSOR_TEST);
    memset(g_textures, 0, sizeof(g_textures));
    memset(g_palettes, 0, sizeof(g_palettes));
    {   // the counts so far are this init's own shaders and messages
        const uint32_t compiles = g_stats.shader_compiles, messages = g_stats.driver_messages, errors = g_stats.driver_errors, performance = g_stats.driver_performance;
        memset(&g_stats, 0, sizeof(g_stats));
        g_stats.shader_compiles = compiles;
        g_stats.driver_messages = messages;
        g_stats.driver_errors = errors;
        g_stats.driver_performance = performance;
    }
    g_pack_scanned = false; // the folder is read at the first upload that could use it
    g_pack_ticks = 0;
    g_pack_upload_frame = 0;
    g_pack_frame_uploads = 0;
    g_pack_burst_frame = 0;
    g_pack_burst_seen = false;
    g_mip_ticks = 0;
    g_draw_ticks = 0;
    g_swap_ticks = 0;
    g_present_ticks = 0;
    g_ao_ticks = 0;
    g_gpu_tried = false;   // a new context: the queries are made again at the first frame
    g_gpu_ready = false;
    g_gpu_open = false;
    g_gpu_slot = 0;
    g_samplers_made = false;
    g_sampler_bound = false;
    g_anisotropy_checked = false;
    g_anisotropy_limit = 1.0f;
    g_ao_programs_tried = false;
    g_ao_program = 0;
    g_ao_blur_program = 0;
    g_ao_composite_program = 0;
    g_mode = *mode;
    // the sharp present's program and its empty vertex array (the triangle comes from gl_VertexID)
    {
        GLuint present_vertex = compile(GL_VERTEX_SHADER, kPresentVertexShader);
        GLuint present_fragment = compile(GL_FRAGMENT_SHADER, with_curve(kPresentFragmentShader).text);
        if (present_vertex != 0 && present_fragment != 0) {
            g_present_program = gl.glCreateProgram();
            gl.glAttachShader(g_present_program, present_vertex);
            gl.glAttachShader(g_present_program, present_fragment);
            gl.glLinkProgram(g_present_program);
            GLint present_linked = 0;
            gl.glGetProgramiv(g_present_program, GL_LINK_STATUS, &present_linked);
            if (!present_linked) {
                gl.glDeleteProgram(g_present_program);
                g_present_program = 0;
            } else {
                gl.glUseProgram(g_present_program);
                gl.glUniform1i(gl.glGetUniformLocation(g_present_program, "u_image"), 0);
                g_present_source = gl.glGetUniformLocation(g_present_program, "u_source");
                g_present_scale = gl.glGetUniformLocation(g_present_program, "u_scale");
                gl.glUseProgram(g_program);
                gl.glGenVertexArrays(1, &g_present_array);
            }
        }
        // the downsample's program, from the same vertex shader
        GLuint downsample_fragment = present_vertex != 0 ? compile(GL_FRAGMENT_SHADER, with_curve(kDownsampleFragmentShader).text) : 0;
        if (downsample_fragment != 0) {
            g_downsample_program = gl.glCreateProgram();
            gl.glAttachShader(g_downsample_program, present_vertex);
            gl.glAttachShader(g_downsample_program, downsample_fragment);
            gl.glLinkProgram(g_downsample_program);
            GLint downsample_linked = 0;
            gl.glGetProgramiv(g_downsample_program, GL_LINK_STATUS, &downsample_linked);
            if (!downsample_linked) {
                gl.glDeleteProgram(g_downsample_program);
                g_downsample_program = 0;
            } else {
                gl.glUseProgram(g_downsample_program);
                gl.glUniform1i(gl.glGetUniformLocation(g_downsample_program, "u_image"), 0);
                g_downsample_source = gl.glGetUniformLocation(g_downsample_program, "u_source");
                g_downsample_ratio = gl.glGetUniformLocation(g_downsample_program, "u_ratio");
                g_downsample_taps = gl.glGetUniformLocation(g_downsample_program, "u_taps");
                gl.glUseProgram(g_program);
                if (g_present_array == 0) {
                    gl.glGenVertexArrays(1, &g_present_array);
                }
            }
            gl.glDeleteShader(downsample_fragment);
        }
        if (present_vertex != 0) {
            gl.glDeleteShader(present_vertex);
        }
        if (present_fragment != 0) {
            gl.glDeleteShader(present_fragment);
        }
    }
    if (!create_wanted_target()) {
        return 0;
    }
    scissor_mode(0, 0, mode->width, mode->height);
    gl.glUniform4f(g_uniform_target, static_cast<float>(mode->width), static_cast<float>(mode->height), 0.0f, 0.0f);
    return 1;
}

void OT_HAL_CALL video_shutdown(void) {
    if (g_context == 0) {
        return;
    }
    g_run_count = 0;   // nothing is shown after this
    g_queued = 0;
    stop_driver_messages();   // the callback is not called on a context that is gone
    OT_SDL(SDL_free)(g_runs);
    OT_SDL(SDL_free)(g_queue);
    g_runs = 0;
    g_queue = 0;
    g_run_room = 0;
    g_queue_room = 0;
    leave_atmosphere();
    names_release();
    for (uint32_t index = 1; index < kMaxTextures; ++index) {
        if (g_textures[index].name != 0) {
            gl.glDeleteTextures(1, &g_textures[index].name);
        }
        if (g_textures[index].indices != 0) {
            OT_SDL(SDL_free)(g_textures[index].indices);
        }
    }
    pack_worker_stop();
    OT_SDL(SDL_free)(g_pack_keys);
    g_pack_keys = 0;
    g_pack_count = 0;
    release_samplers();
    release_target();
    GLuint *const ao_programs[3] = {&g_ao_program, &g_ao_blur_program, &g_ao_composite_program};
    for (GLuint *program : ao_programs) {
        if (*program != 0) {
            gl.glDeleteProgram(*program);
            *program = 0;
        }
    }
    gl.glDeleteBuffers(1, &g_vertex_buffer);
    gl.glDeleteVertexArrays(1, &g_vertex_array);
    gl.glDeleteProgram(g_program);
    if (g_cover_texture != 0) {
        gl.glDeleteTextures(1, &g_cover_texture);
        g_cover_texture = 0;
        g_cover_level = -1;
    }
    if (g_atmo_program != 0) {
        gl.glDeleteProgram(g_atmo_program);
        g_atmo_program = 0;
    }
    g_atmo_tried = false;
    g_atmo_look_valid = false;
    if (g_present_program != 0) {
        gl.glDeleteProgram(g_present_program);
        g_present_program = 0;
    }
    if (g_downsample_program != 0) {
        gl.glDeleteProgram(g_downsample_program);
        g_downsample_program = 0;
    }
    GLuint *const extra_programs[3] = {&g_crt_program, &g_plain_program, &g_dither_program};
    for (GLuint *program : extra_programs) {
        if (*program != 0) {
            gl.glDeleteProgram(*program);
            *program = 0;
        }
    }
    g_crt_tried = false;
    g_plain_tried = false;
    g_dither_tried = false;
    if (g_present_array != 0) {
        gl.glDeleteVertexArrays(1, &g_present_array);
        g_present_array = 0;
    }
    OT_SDL(SDL_GL_DestroyContext)(g_context);
    g_context = 0;
    if (g_line_quads != 0) {
        OT_SDL(SDL_free)(g_line_quads);
        g_line_quads = 0;
        g_line_capacity = 0;
    }
    if (g_read_back != 0) {
        OT_SDL(SDL_free)(g_read_back);
        g_read_back = 0;
    }
    if (g_shown_pixels != 0) {
        OT_SDL(SDL_free)(g_shown_pixels);
        g_shown_pixels = 0;
        g_shown_capacity = 0;
    }
}

int OT_HAL_CALL video_set_mode(const OtHalVideoMode *mode) {
    flush_draws();
    leave_atmosphere();   // the plain program's uniform below
    g_mode = *mode;
    if (!create_wanted_target()) {
        return 0;
    }
    scissor_mode(0, 0, mode->width, mode->height);
    gl.glUniform4f(g_uniform_target, static_cast<float>(mode->width), static_cast<float>(mode->height), 0.0f, 0.0f);
    return 1;
}

uint32_t OT_HAL_CALL video_enumerate_modes(OtHalVideoMode *modes, uint32_t capacity) {
    // The offscreen target takes any size; report the retail defaults.
    static const int32_t kSizes[][2] = {{512, 384}, {640, 480}, {800, 600}, {1024, 768}, {1280, 960}};
    const uint32_t count = sizeof(kSizes) / sizeof(kSizes[0]);
    for (uint32_t index = 0; index < count && index < capacity; ++index) {
        modes[index].width = kSizes[index][0];
        modes[index].height = kSizes[index][1];
        modes[index].bits_per_pixel = 32;
        modes[index].fullscreen = 0;
        modes[index].vsync = 1;
    }
    return count;
}

// ---- Texture pack (g_options.texture_pack). Everything below is skipped while g_pack_dir is empty. ----

int compare_keys(const void *a, const void *b) {
    const PackKey &left = *static_cast<const PackKey *>(a);
    const PackKey &right = *static_cast<const PackKey *>(b);
    return left.key < right.key ? -1 : left.key > right.key ? 1 : left.dir < right.dir ? -1 : left.dir > right.dir ? 1 : 0;
}

int compare_key_only(const void *a, const void *b) {
    const uint64_t left = *static_cast<const uint64_t *>(a);
    const uint64_t right = static_cast<const PackKey *>(b)->key;
    return left < right ? -1 : left > right ? 1 : 0;
}

// The `index`-th folder of g_pack_dir (folders are joined by '|'): its start and length. False past the last one.
bool pack_folder(uint32_t index, const char *&start, size_t &length) {
    const char *at = g_pack_dir;
    for (;;) {
        const char *end = strchr(at, '|');
        const size_t size = end != 0 ? static_cast<size_t>(end - at) : strlen(at);
        if (index == 0) {
            start = at;
            length = size;
            return size != 0;
        }
        if (end == 0) {
            return false;
        }
        at = end + 1;
        --index;
    }
}

// "<16 lower-case hex digits>.png" -> the key
bool pack_file_key(const char *name, uint64_t &key) {
    uint64_t value = 0;
    int digits = 0;
    for (; digits < 16; ++digits) {
        const char c = name[digits];
        const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (digit < 0) {
            return false;
        }
        value = (value << 4) | static_cast<uint64_t>(digit);
    }
    if (strcmp(name + 16, ".png") != 0) {
        return false;
    }
    key = value;
    return true;
}

// The names in the folders, once. A folder that cannot be read is an empty one. A key in several folders is kept for the first.
void pack_scan() {
    g_pack_scanned = true;
    OT_SDL(SDL_free)(g_pack_keys);
    g_pack_keys = 0;
    g_pack_count = 0;
    g_stats.pack_files = 0;
    uint32_t capacity = 0;
    for (uint32_t folder = 0; folder < 4; ++folder) {
        const char *start = 0;
        size_t length = 0;
        if (!pack_folder(folder, start, length) || length >= 1024) {
            continue;
        }
        char path[1024];
        memcpy(path, start, length);
        path[length] = ' ';
        int count = 0;
        char **names = OT_SDL(SDL_GlobDirectory)(path, 0, 0, &count);
        if (names == 0 || count <= 0) {
            OT_SDL(SDL_free)(names);
            continue;
        }
        PackKey *grown = static_cast<PackKey *>(OT_SDL(SDL_malloc)(sizeof(PackKey) * (capacity + static_cast<uint32_t>(count))));
        if (grown == 0) {
            OT_SDL(SDL_free)(names);
            continue;
        }
        if (g_pack_keys != 0) {
            memcpy(grown, g_pack_keys, sizeof(PackKey) * g_pack_count);
            OT_SDL(SDL_free)(g_pack_keys);
        }
        g_pack_keys = grown;
        capacity += static_cast<uint32_t>(count);
        for (int index = 0; index < count; ++index) {
            uint64_t key = 0;
            if (names[index] != 0 && pack_file_key(names[index], key)) {
                g_pack_keys[g_pack_count].key = key;
                g_pack_keys[g_pack_count].dir = folder;
                ++g_pack_count;
            }
        }
        OT_SDL(SDL_free)(names);
    }
    if (g_pack_count > 0) {
        qsort(g_pack_keys, g_pack_count, sizeof(PackKey), compare_keys);
        uint32_t kept = 0; // sorted by key then folder: the first of a run is the folder that wins
        for (uint32_t index = 0; index < g_pack_count; ++index) {
            if (kept == 0 || g_pack_keys[kept - 1].key != g_pack_keys[index].key) {
                g_pack_keys[kept++] = g_pack_keys[index];
            }
        }
        g_pack_count = kept;
    }
    g_stats.pack_files = g_pack_count;
}

// Whether the texels of a texture the game uploads are a cut-out (some clear, some set, nothing between), the way is_cutout reads it from the GL texture
uint8_t original_cutout(uint32_t format, const void *pixels, int32_t width, int32_t height) {
    const uint32_t texels = static_cast<uint32_t>(width) * static_cast<uint32_t>(height);
    const uint8_t *bytes = static_cast<const uint8_t *>(pixels);
    uint32_t clear = 0;
    uint32_t solid = 0;
    for (uint32_t index = 0; index < texels; ++index) {
        switch (format) {
        case OT_HAL_PIXEL_ARGB1555: {
            const bool set = (bytes[2 * index + 1] & 0x80u) != 0;
            clear += set ? 0u : 1u;
            solid += set ? 1u : 0u;
            break;
        }
        case OT_HAL_PIXEL_ARGB4444: {
            const uint32_t alpha = bytes[2 * index + 1] >> 4;
            clear += alpha == 0 ? 1u : 0u;
            solid += alpha == 15 ? 1u : 0u;
            break;
        }
        case OT_HAL_PIXEL_ARGB8888: {
            const uint32_t alpha = bytes[4 * index + 3];
            clear += alpha == 0 ? 1u : 0u;
            solid += alpha == 255 ? 1u : 0u;
            break;
        }
        default: // RGB565 has no alpha
            solid += 1u;
            break;
        }
    }
    return (clear != 0 && solid != 0 && clear + solid == texels) ? 1 : 2;
}

uint64_t pack_gpu_bytes(int32_t width, int32_t height) {
    const uint64_t level0 = static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * 4u;
    return g_options.anisotropy > 0 ? level0 + level0 / 3u : level0;
}

// A texture that was drawn from the pack goes back to its own size (before it takes other texels, or is destroyed)
void pack_release(Texture &texture, bool respecify) {
    if (!texture.replaced) {
        return;
    }
    g_stats.pack_bytes -= pack_gpu_bytes(texture.real_width, texture.real_height);
    --g_stats.pack_live;
    texture.replaced = 0;
    texture.real_width = texture.width;
    texture.real_height = texture.height;
    if (respecify) {
        gl.glBindTexture(GL_TEXTURE_2D, texture.name);
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, texture.width, texture.height, 0, GL_BGRA, GL_UNSIGNED_BYTE, 0);
        texture.mips_dirty = 1;
        texture.cutout = 0;
    }
}

// The picture of a pack file as ARGB8888, or 0. Touches no GL and no state of ours: the worker thread runs it too.
SDL_Surface *pack_decode(const char *path) {
    SDL_Surface *loaded = OT_SDL(SDL_LoadPNG)(path);
    SDL_Surface *picture = loaded != 0 ? OT_SDL(SDL_ConvertSurface)(loaded, SDL_PIXELFORMAT_ARGB8888) : 0;
    OT_SDL(SDL_DestroySurface)(loaded);
    return picture;
}

// Make the texture's level 0 the picture (and its mip chain, from the picture in hand). Takes the picture: false, and it is freed, when it is not the texture's shape.
bool pack_apply(Texture &texture, SDL_Surface *picture, uint8_t cutout) {
    // the same shape, never smaller, not past the cap: anything else is a file made for another texture
    if (picture == 0 || picture->pixels == 0 || picture->w < texture.width || picture->h < texture.height || picture->w > kPackMaxSide || picture->h > kPackMaxSide ||
        static_cast<int64_t>(picture->w) * texture.height != static_cast<int64_t>(picture->h) * texture.width || picture->pitch < picture->w * 4) {
        OT_SDL(SDL_DestroySurface)(picture);
        ++g_stats.pack_rejected;
        return false;
    }
    pack_release(texture, false);
    gl.glBindTexture(GL_TEXTURE_2D, texture.name);
    gl.glPixelStorei(GL_UNPACK_ROW_LENGTH, picture->pitch / 4);
    gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, picture->w, picture->h, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, picture->pixels);
    gl.glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    texture.real_width = picture->w;
    texture.real_height = picture->h;
    texture.replaced = 1;
    texture.cutout = cutout;
    texture.mips_dirty = 1;
    if (g_options.anisotropy > 0 && picture->pitch == picture->w * 4) {
        // the chain now, from the picture in hand: made at the texture's first world draw it read the texture back (the driver's thread must have caught up for that),
        // 130 times in the frame a level loads in, and the work behind it came due in the frame after (80-120 ms of nothing)
        const uint64_t start = OT_SDL(SDL_GetPerformanceCounter)();
        build_mips(texture, static_cast<const uint32_t *>(picture->pixels));
        texture.mips_dirty = 0;
        ++g_stats.mip_builds;
        g_mip_ticks += OT_SDL(SDL_GetPerformanceCounter)() - start;
        g_stats.mip_us = g_mip_ticks * 1000000u / OT_SDL(SDL_GetPerformanceFrequency)();
    }
    ++g_stats.pack_hits;
    ++g_stats.pack_live;
    g_stats.pack_bytes += pack_gpu_bytes(picture->w, picture->h);
    OT_SDL(SDL_DestroySurface)(picture);
    return true;
}

// ---- Pictures decoded off the game's thread ----
// Decoding a picture takes 5-40 ms. At a level's load that is hidden by the loading screen (and the frame is 800 ms anyway), but a texture the game uploads later (a
// frame in the level; 6 of them cost a 50 ms frame, one big one 22 ms) was a hitch. So once a load's burst of uploads is over, an upload whose picture is in the pack
// goes up as the game's own texels at once and its picture is decoded by a worker thread; the next frames take the finished ones (at most two a frame) and make them
// level 0, as the upload would have. A texture uploaded or destroyed in between is not touched (the job's `serial` is no longer its own).
const uint32_t kPackBurst = 8;          // uploads of pack textures in one frame that make it a load's
const uint32_t kPackSettle = 60;        // frames after the last burst before pictures are decoded off the thread
const int kPackTakenPerFrame = 2;

// A fixed table of jobs, one lock, one semaphore counting the queued ones (plain Win32: this file builds with no C++ library)
enum { kPackJobs = 32 };
enum { kJobFree = 0, kJobQueued = 1, kJobDecoding = 2, kJobDone = 3 };

struct PackJob {
    int state;
    uint32_t order;      // FIFO: the lowest queued is decoded first, the lowest finished is taken first
    uint32_t handle;
    uint32_t serial;
    uint8_t cutout;
    SDL_Surface *picture;
    char path[1100];
};

struct PackWorker {
    bool started;
    bool stop;
    uint32_t next_order;
    PackJob jobs[kPackJobs];
#ifdef _WIN32
    CRITICAL_SECTION lock;
    HANDLE queued;       // a semaphore: one count per queued job
    HANDLE thread;
#endif
};

PackWorker g_pack_worker;

#ifdef _WIN32
// The job in `wanted` state with the lowest order, or -1. The lock is held.
int pack_pick(int wanted) {
    int best = -1;
    for (int index = 0; index < kPackJobs; ++index) {
        const PackJob &job = g_pack_worker.jobs[index];
        if (job.state == wanted && (best < 0 || static_cast<int32_t>(job.order - g_pack_worker.jobs[best].order) < 0)) {
            best = index;
        }
    }
    return best;
}

DWORD WINAPI pack_worker_main(LPVOID) {
    for (;;) {
        WaitForSingleObject(g_pack_worker.queued, INFINITE);
        EnterCriticalSection(&g_pack_worker.lock);
        const int index = g_pack_worker.stop ? -1 : pack_pick(kJobQueued);
        if (index < 0) {
            LeaveCriticalSection(&g_pack_worker.lock);
            return 0;
        }
        PackJob &job = g_pack_worker.jobs[index];
        job.state = kJobDecoding;
        char path[sizeof(job.path)];
        memcpy(path, job.path, sizeof(path));
        LeaveCriticalSection(&g_pack_worker.lock);
        SDL_Surface *picture = pack_decode(path);
        EnterCriticalSection(&g_pack_worker.lock);
        job.picture = picture;
        job.state = kJobDone;
        LeaveCriticalSection(&g_pack_worker.lock);
    }
}

// Joins the decoding thread and drops what it had not delivered.
void pack_worker_stop() {
    if (!g_pack_worker.started) {
        return;
    }
    EnterCriticalSection(&g_pack_worker.lock);
    g_pack_worker.stop = true;
    LeaveCriticalSection(&g_pack_worker.lock);
    ReleaseSemaphore(g_pack_worker.queued, 1, 0);
    WaitForSingleObject(g_pack_worker.thread, INFINITE);
    CloseHandle(g_pack_worker.thread);
    CloseHandle(g_pack_worker.queued);
    for (int index = 0; index < kPackJobs; ++index) {
        if (g_pack_worker.jobs[index].picture != 0) {
            OT_SDL(SDL_DestroySurface)(g_pack_worker.jobs[index].picture);
        }
    }
    DeleteCriticalSection(&g_pack_worker.lock);
    memset(&g_pack_worker, 0, sizeof(g_pack_worker));
}

// Hand a picture to the worker; false when the table is full (the upload then decodes at once).
bool pack_queue(uint32_t handle, const Texture &texture, uint8_t cutout, const char *path) {
    if (!g_pack_worker.started) {
        memset(&g_pack_worker, 0, sizeof(g_pack_worker));
        InitializeCriticalSection(&g_pack_worker.lock);
        g_pack_worker.queued = CreateSemaphoreA(0, 0, kPackJobs, 0);
        g_pack_worker.thread = g_pack_worker.queued != 0 ? CreateThread(0, 0, pack_worker_main, 0, 0, 0) : 0;
        if (g_pack_worker.thread == 0) {
            if (g_pack_worker.queued != 0) {
                CloseHandle(g_pack_worker.queued);
            }
            DeleteCriticalSection(&g_pack_worker.lock);
            memset(&g_pack_worker, 0, sizeof(g_pack_worker));
            return false;
        }
        g_pack_worker.started = true;
    }
    EnterCriticalSection(&g_pack_worker.lock);
    int slot = -1;
    for (int index = 0; index < kPackJobs && slot < 0; ++index) {
        slot = g_pack_worker.jobs[index].state == kJobFree ? index : -1;
    }
    if (slot >= 0) {
        PackJob &job = g_pack_worker.jobs[slot];
        job.order = g_pack_worker.next_order++;
        job.handle = handle;
        job.serial = texture.serial;
        job.cutout = cutout;
        job.picture = 0;
        strcpy(job.path, path);
        job.state = kJobQueued;
    }
    LeaveCriticalSection(&g_pack_worker.lock);
    if (slot < 0) {
        return false;
    }
    ReleaseSemaphore(g_pack_worker.queued, 1, 0);
    return true;
}

// Between frames: take the finished pictures (the queued draws are flushed).
void pack_take() {
    if (!g_pack_worker.started) {
        return;
    }
    const uint64_t start = OT_SDL(SDL_GetPerformanceCounter)();
    bool any = false;
    for (int taken = 0; taken < kPackTakenPerFrame; ++taken) {
        EnterCriticalSection(&g_pack_worker.lock);
        const int index = pack_pick(kJobDone);
        PackJob job;
        if (index >= 0) {
            job = g_pack_worker.jobs[index];
            g_pack_worker.jobs[index].state = kJobFree;
            g_pack_worker.jobs[index].picture = 0;
        }
        LeaveCriticalSection(&g_pack_worker.lock);
        if (index < 0) {
            break;
        }
        any = true;
        Texture &texture = g_textures[job.handle];
        if (texture.name != 0 && texture.serial == job.serial) {
            pack_apply(texture, job.picture, job.cutout);
        } else {
            OT_SDL(SDL_DestroySurface)(job.picture);
        }
    }
    if (any) {
        g_pack_ticks += OT_SDL(SDL_GetPerformanceCounter)() - start;
        g_stats.pack_us = g_pack_ticks * 1000000u / OT_SDL(SDL_GetPerformanceFrequency)();
    }
}
#else
void pack_worker_stop() {}
bool pack_queue(uint32_t, const Texture &, uint8_t, const char *) { return false; }
void pack_take() {}
#endif

// Whether a whole-texture upload has a picture in the pack; if so, the picture is level 0 and true is returned (the texels are not uploaded)
bool pack_replace_timed(OtHalHandle handle, Texture &texture, const OtHalRect *area, const void *pixels, int32_t pitch);

bool pack_replace(OtHalHandle handle, Texture &texture, const OtHalRect *area, const void *pixels, int32_t pitch) {
    const uint64_t start = OT_SDL(SDL_GetPerformanceCounter)();
    const bool replaced = pack_replace_timed(handle, texture, area, pixels, pitch);
    g_pack_ticks += OT_SDL(SDL_GetPerformanceCounter)() - start;
    g_stats.pack_us = g_pack_ticks * 1000000u / OT_SDL(SDL_GetPerformanceFrequency)();
    return replaced;
}

bool pack_replace_timed(OtHalHandle handle, Texture &texture, const OtHalRect *area, const void *pixels, int32_t pitch) {
    texture.hashed = 0;
    texture.logged = 0;
    if (texture.indices != 0 || area->x != 0 || area->y != 0 || area->w != texture.width || area->h != texture.height || texture.width > 512 || texture.height > 512) {
        return false;
    }
    const int32_t bytes = texture.format == OT_HAL_PIXEL_ARGB8888 ? 4
                          : (texture.format == OT_HAL_PIXEL_ARGB1555 || texture.format == OT_HAL_PIXEL_ARGB4444 || texture.format == OT_HAL_PIXEL_RGB565) ? 2
                                                                                                                                                        : 0;
    if (bytes == 0 || pitch != texture.width * bytes) {
        return false;
    }
    if (!g_pack_scanned) {
        pack_scan();
    }
    if (g_pack_count == 0) {
        return false;
    }
    const uint64_t key = ot_hal_texture_key(texture.width, texture.height, texture.format, pixels, static_cast<size_t>(texture.width) * texture.height * bytes);
    ++g_stats.pack_hashes;
    texture.key = key;
    texture.hashed = 1;
    // a frame with a burst of uploads is a level's load
    if (g_pack_upload_frame != g_stats.frames) {
        g_pack_upload_frame = g_stats.frames;
        g_pack_frame_uploads = 0;
    }
    if (++g_pack_frame_uploads >= kPackBurst) {
        g_pack_burst_frame = g_stats.frames;
        g_pack_burst_seen = true;
    }
    const PackKey *found = static_cast<const PackKey *>(bsearch(&key, g_pack_keys, g_pack_count, sizeof(PackKey), compare_key_only));
    if (found == 0) {
        return false;
    }
    char path[1100];
    const char *folder_start = 0;
    size_t length = 0;
    if (!pack_folder(found->dir, folder_start, length) || length >= 1024) {
        return false;
    }
    memcpy(path, folder_start, length);
    if (length > 0 && path[length - 1] != '\\' && path[length - 1] != '/') {
        path[length++] = '/';
    }
    for (int index = 15; index >= 0; --index) {
        path[length++] = "0123456789abcdef"[(key >> (4 * index)) & 0xfu];
    }
    memcpy(path + length, ".png", 5);
    const uint8_t cutout = original_cutout(texture.format, pixels, texture.width, texture.height);
    if (g_pack_burst_seen && g_stats.frames - g_pack_burst_frame >= kPackSettle && pack_queue(handle, texture, cutout, path)) {
        return false;   // the game's own texels now, the picture when it is decoded
    }
    return pack_apply(texture, pack_decode(path), cutout);
}

OtHalHandle OT_HAL_CALL video_texture_create(const OtHalTextureDesc *desc) {
    flush_draws();   // the texture bound below
    for (uint32_t index = 1; index < kMaxTextures; ++index) {
        Texture &texture = g_textures[index];
        if (texture.name != 0) {
            continue;
        }
        texture.name = name_take();
        gl.glBindTexture(GL_TEXTURE_2D, texture.name);
        gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, desc->width, desc->height, 0, GL_BGRA, GL_UNSIGNED_BYTE, 0);
        texture.serial = ++g_pack_serial;
        texture.width = desc->width;
        texture.height = desc->height;
        texture.real_width = desc->width;
        texture.real_height = desc->height;
        texture.replaced = 0;
        texture.format = desc->format;
        texture.palette = desc->palette;
        texture.palette_version = 0;
        texture.mips_dirty = 1;
        texture.cutout = 0;
        texture.lit = 0;
        texture.lit_offset = 0;
        texture.set_filter = 0;
        texture.set_wrap = 0;
        if (desc->format == OT_HAL_PIXEL_INDEX8 || desc->format == OT_HAL_PIXEL_INDEX4) {
            texture.indices = static_cast<uint8_t *>(OT_SDL(SDL_malloc)(static_cast<size_t>(desc->width) * desc->height));
        }
        ++g_stats.textures;
        return index;
    }
    return OT_HAL_INVALID_HANDLE;
}

// Indexed texels -> BGRA through the palette, for the whole texture.
void upload_indexed(Texture &texture) {
    if (texture.indices == 0 || texture.palette == 0 || texture.palette >= kMaxPalettes) {
        return;
    }
    const Palette &palette = g_palettes[texture.palette];
    const uint32_t texels = static_cast<uint32_t>(texture.width) * static_cast<uint32_t>(texture.height);
    uint32_t *converted = static_cast<uint32_t *>(OT_SDL(SDL_malloc)(texels * 4u));
    if (converted == 0) {
        return;
    }
    for (uint32_t index = 0; index < texels; ++index) {
        converted[index] = palette.colors[texture.indices[index] & 0xffu];
    }
    gl.glBindTexture(GL_TEXTURE_2D, texture.name);
    gl.glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, texture.width, texture.height, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV,
        converted);
    OT_SDL(SDL_free)(converted);
    texture.palette_version = palette.version;
    texture.mips_dirty = 1;
    texture.cutout = 0;
}

// Whether a whole upload is a light source (W4): its key is on the list, as the player's file has changed it. The mean colour of its bright texels is the colour of the light.
void lit_classify(Texture &texture, const void *pixels, int32_t pitch) {
    texture.lit = 0;
    if (texture.indices != 0 || texture.width <= 0 || texture.height <= 0) {
        return;
    }
    const int32_t bytes = texture.format == OT_HAL_PIXEL_ARGB8888 ? 4
                          : (texture.format == OT_HAL_PIXEL_ARGB1555 || texture.format == OT_HAL_PIXEL_ARGB4444 || texture.format == OT_HAL_PIXEL_RGB565) ? 2
                                                                                                                                                        : 0;
    if (bytes == 0 || pitch != texture.width * bytes) {
        return;
    }
    const uint64_t key = ot_hal_texture_key(texture.width, texture.height, texture.format, pixels, static_cast<size_t>(texture.width) * texture.height * bytes);
    int lit = 0;
    for (unsigned int entry = 0; entry < sizeof(kLitDefaultKeys) / sizeof(kLitDefaultKeys[0]); ++entry) {
        if (kLitDefaultKeys[entry] == key) {
            lit = 1;
        }
    }
    for (int over = 0; over < g_lit_override_count; ++over) {
        if (g_lit_override_key[over] == key) {
            lit = g_lit_override_sign[over] > 0 ? 1 : 0;
        }
    }
    if (!lit) {
        return;
    }
    // the bright texels' mean colour
    float sum[3] = {0.0f, 0.0f, 0.0f};
    int count = 0;
    const int32_t texels = texture.width * texture.height;
    for (int32_t at = 0; at < texels; ++at) {
        float r, g, b, a = 1.0f;
        if (bytes == 4) {
            const uint32_t t = static_cast<const uint32_t *>(pixels)[at];
            a = static_cast<float>(t >> 24) / 255.0f;
            r = static_cast<float>((t >> 16) & 0xffu) / 255.0f;
            g = static_cast<float>((t >> 8) & 0xffu) / 255.0f;
            b = static_cast<float>(t & 0xffu) / 255.0f;
        } else {
            const uint32_t t = static_cast<const uint16_t *>(pixels)[at];
            if (texture.format == OT_HAL_PIXEL_RGB565) {
                r = static_cast<float>((t >> 11) & 0x1fu) / 31.0f;
                g = static_cast<float>((t >> 5) & 0x3fu) / 63.0f;
                b = static_cast<float>(t & 0x1fu) / 31.0f;
            } else if (texture.format == OT_HAL_PIXEL_ARGB1555) {
                a = static_cast<float>(t >> 15);
                r = static_cast<float>((t >> 10) & 0x1fu) / 31.0f;
                g = static_cast<float>((t >> 5) & 0x1fu) / 31.0f;
                b = static_cast<float>(t & 0x1fu) / 31.0f;
            } else {
                a = static_cast<float>(t >> 12) / 15.0f;
                r = static_cast<float>((t >> 8) & 0xfu) / 15.0f;
                g = static_cast<float>((t >> 4) & 0xfu) / 15.0f;
                b = static_cast<float>(t & 0xfu) / 15.0f;
            }
        }
        if (a >= 0.5f && 0.299f * r + 0.587f * g + 0.114f * b >= 0.6f) {
            sum[0] += r;
            sum[1] += g;
            sum[2] += b;
            ++count;
        }
    }
    texture.lit = 1;
    texture.lit_offset = static_cast<uint8_t>((key >> 8) & 0xffu);
    if (count > 0) {
        for (int c = 0; c < 3; ++c) {
            texture.lit_rgb[c] = sum[c] / static_cast<float>(count);
        }
    } else {
        texture.lit_rgb[0] = 1.0f;
        texture.lit_rgb[1] = 0.8f;
        texture.lit_rgb[2] = 0.5f;
    }
}

void OT_HAL_CALL video_texture_update(OtHalHandle handle, const OtHalRect *area, const void *pixels, int32_t pitch) {
    if (handle == 0 || handle >= kMaxTextures || g_textures[handle].name == 0) {
        return;
    }
    flush_draws();   // the queued draws are of the texels before this
    Texture &texture = g_textures[handle];
    texture.serial = ++g_pack_serial;   // a picture being decoded for the texels before this is not for these
    if (g_lit_watch && area->x == 0 && area->y == 0 && area->w == texture.width && area->h == texture.height) {
        lit_classify(texture, pixels, pitch);
    }
    if (g_pack_dir[0] != '\0') {
        if (pack_replace(handle, texture, area, pixels, pitch)) {
            return;
        }
        pack_release(texture, true); // other texels than the ones whose picture it was
    }
    const uint8_t *rows = static_cast<const uint8_t *>(pixels);
    if (texture.indices != 0) {
        for (int32_t y = 0; y < area->h; ++y) {
            uint8_t *out = texture.indices + (area->y + y) * texture.width + area->x;
            const uint8_t *in = rows + y * pitch;
            for (int32_t x = 0; x < area->w; ++x) {
                out[x] = texture.format == OT_HAL_PIXEL_INDEX8 ? in[x]
                                                               : static_cast<uint8_t>((in[x / 2] >> ((x & 1) * 4)) & 0xf);
            }
        }
        upload_indexed(texture);
        return;
    }
    GLenum format = GL_BGRA;
    GLenum type = GL_UNSIGNED_INT_8_8_8_8_REV;
    int32_t bytes = 4;
    switch (texture.format) {
    case OT_HAL_PIXEL_ARGB1555: type = GL_UNSIGNED_SHORT_1_5_5_5_REV; bytes = 2; break;
    case OT_HAL_PIXEL_ARGB4444: type = GL_UNSIGNED_SHORT_4_4_4_4_REV; bytes = 2; break;
    case OT_HAL_PIXEL_RGB565: format = GL_RGB; type = GL_UNSIGNED_SHORT_5_6_5; bytes = 2; break;
    default: break;
    }
    gl.glBindTexture(GL_TEXTURE_2D, texture.name);
    if (pitch == area->w * bytes) {
        gl.glTexSubImage2D(GL_TEXTURE_2D, 0, area->x, area->y, area->w, area->h, format, type, pixels);
    } else {
        for (int32_t y = 0; y < area->h; ++y) {
            gl.glTexSubImage2D(GL_TEXTURE_2D, 0, area->x, area->y + y, area->w, 1, format, type, rows + y * pitch);
        }
    }
    texture.mips_dirty = 1;
    texture.cutout = 0;
}

void OT_HAL_CALL video_texture_destroy(OtHalHandle handle) {
    if (handle == 0 || handle >= kMaxTextures || g_textures[handle].name == 0) {
        return;
    }
    flush_draws();
    pack_release(g_textures[handle], false);
    gl.glDeleteTextures(1, &g_textures[handle].name);
    if (g_textures[handle].indices != 0) {
        OT_SDL(SDL_free)(g_textures[handle].indices);
    }
    memset(&g_textures[handle], 0, sizeof(Texture));
}

OtHalHandle OT_HAL_CALL video_palette_create(uint32_t count) {
    for (uint32_t index = 1; index < kMaxPalettes; ++index) {
        if (!g_palettes[index].used) {
            memset(&g_palettes[index], 0, sizeof(Palette));
            g_palettes[index].used = 1;
            g_palettes[index].count = count > 256u ? 256u : count;
            return index;
        }
    }
    return OT_HAL_INVALID_HANDLE;
}

void OT_HAL_CALL video_palette_update(OtHalHandle handle, uint32_t first, uint32_t count, const uint32_t *colors) {
    if (handle == 0 || handle >= kMaxPalettes || !g_palettes[handle].used) {
        return;
    }
    Palette &palette = g_palettes[handle];
    for (uint32_t index = 0; index < count && first + index < 256u; ++index) {
        palette.colors[first + index] = colors[index];
    }
    ++palette.version;
}

void OT_HAL_CALL video_palette_destroy(OtHalHandle handle) {
    if (handle != 0 && handle < kMaxPalettes) {
        g_palettes[handle].used = 0;
    }
}

void OT_HAL_CALL video_begin_frame(void) {
    flush_draws();
    names_between_frames();
    pack_take();   // pictures the worker has decoded since the last frame
    leave_atmosphere();   // a target remade here may build the occlusion's programs, which end on the plain one
    // a target that follows the window, or whose options changed, is remade between frames
    int32_t width = 0;
    int32_t height = 0;
    wanted_target(&width, &height);
    const int32_t samples = g_options.samples < 2 ? 0 : g_options.samples;
    const bool resolve = samples != 0 || wants_resolve(width, height);
    if (width != g_target_width || height != g_target_height || (samples == 0) != (g_samples == 0) || resolve != (g_resolve_framebuffer != 0) ||
        (g_options.ambient_occlusion != 0) != g_target_ao) {
        if (!create_target(width, height)) {
            create_target(g_mode.width, g_mode.height);
        }
        scissor_mode(0, 0, g_mode.width, g_mode.height);
    }
    gl.glBindFramebuffer(GL_FRAMEBUFFER, g_framebuffer);
    ++g_stats.frames;
    g_ao_after_pass = false;
    gpu_frame_start();
}

void OT_HAL_CALL video_clear(uint32_t flags, uint32_t color, float depth, const OtHalRect *area) {
    flush_draws();
    GLbitfield mask = 0;
    if (g_ao_pending && (flags & OT_HAL_CLEAR_DEPTH)) {
        ao_apply(); // the world drawn so far is about to lose its depth: its occlusion is made now
    }
    gl.glBindFramebuffer(GL_FRAMEBUFFER, g_framebuffer);
    if (area != 0) {
        scissor_mode(area->x, area->y, area->w, area->h);
    } else {
        scissor_mode(0, 0, g_mode.width, g_mode.height);
    }
    if (flags & OT_HAL_CLEAR_COLOR) {
        gl.glClearColor(((color >> 16) & 0xff) / 255.0f, ((color >> 8) & 0xff) / 255.0f, (color & 0xff) / 255.0f,
            ((color >> 24) & 0xff) / 255.0f);
        mask |= GL_COLOR_BUFFER_BIT;
    }
    if (flags & OT_HAL_CLEAR_DEPTH) {
        gl.glClearDepth(depth);
        gl.glDepthMask(GL_TRUE);
        mask |= GL_DEPTH_BUFFER_BIT;
    }
    if (mask != 0) {
        gl.glClear(mask);
    }
    scissor_mode(0, 0, g_mode.width, g_mode.height);
}

void OT_HAL_CALL video_set_viewport(const OtHalRect *area) {
    // Pre-transformed vertices are already in target pixels: the viewport
    // only clips (Direct3D 7 clips TL vertices to it).
    scissor_mode(area->x, area->y, area->w, area->h);
}

void OT_HAL_CALL video_set_scissor(const OtHalRect *area) {
    if (area != 0) {
        scissor_mode(area->x, area->y, area->w, area->h);
    } else {
        scissor_mode(0, 0, g_mode.width, g_mode.height);
    }
}

// A line is one target pixel wide, which on a target larger than the mode is thinner than the mode pixel the game drew: each segment becomes a quad one mode pixel
// wide (two triangles), in g_line_quads. Returns the vertex count, 0 when the lines are drawn as they are.
uint32_t widen_lines(uint32_t topology, const OtHalVertex *vertices, uint32_t count) {
    const float scale = static_cast<float>(g_target_height) / static_cast<float>(g_mode.height);
    if ((topology != OT_HAL_LINES && topology != OT_HAL_LINE_STRIP) || scale < 1.5f || count < 2) {
        return 0;
    }
    const uint32_t segments = topology == OT_HAL_LINES ? count / 2 : count - 1;
    if (segments * 6 > g_line_capacity) {
        if (g_line_quads != 0) {
            OT_SDL(SDL_free)(g_line_quads);
        }
        g_line_capacity = segments * 6 + 60;
        g_line_quads = static_cast<OtHalVertex *>(OT_SDL(SDL_malloc)(g_line_capacity * sizeof(OtHalVertex)));
        if (g_line_quads == 0) {
            g_line_capacity = 0;
            return 0;
        }
    }
    uint32_t out = 0;
    for (uint32_t segment = 0; segment < segments; ++segment) {
        const OtHalVertex &a = vertices[topology == OT_HAL_LINES ? segment * 2 : segment];
        const OtHalVertex &b = vertices[topology == OT_HAL_LINES ? segment * 2 + 1 : segment + 1];
        float dx = b.x - a.x;
        float dy = b.y - a.y;
        const float length = sqrtf(dx * dx + dy * dy);
        if (length > 0.0f) {
            dx /= length;
            dy /= length;
        } else {
            dx = 1.0f;
            dy = 0.0f;
        }
        const float nx = -dy * 0.5f;
        const float ny = dx * 0.5f;
        // the ends reach half a pixel further, as a line's own end pixels do
        OtHalVertex corners[4] = {a, a, b, b};
        corners[0].x = a.x - dx * 0.5f + nx;
        corners[0].y = a.y - dy * 0.5f + ny;
        corners[1].x = a.x - dx * 0.5f - nx;
        corners[1].y = a.y - dy * 0.5f - ny;
        corners[2].x = b.x + dx * 0.5f + nx;
        corners[2].y = b.y + dy * 0.5f + ny;
        corners[3].x = b.x + dx * 0.5f - nx;
        corners[3].y = b.y + dy * 0.5f - ny;
        const int order[6] = {0, 1, 2, 2, 1, 3};
        for (int k = 0; k < 6; ++k) {
            g_line_quads[out++] = corners[order[k]];
        }
    }
    return out;
}

// The atmosphere program (kAtmosphereFragmentShader): built once, on the first grade; false when it could not be (the draws then use the plain program)
bool build_atmosphere_program() {
    if (g_atmo_program != 0) {
        return true;
    }
    if (g_atmo_tried || g_program == 0) {
        return false;
    }
    g_atmo_tried = true;
    GLuint vertex = compile(GL_VERTEX_SHADER, kAtmosphereVertexShader);
    GLuint fragment = compile(GL_FRAGMENT_SHADER, kAtmosphereFragmentShader);
    if (vertex == 0 || fragment == 0) {
        fprintf(stderr, "video: atmosphere shader: %s\n", g_error);
        return false;
    }
    g_atmo_program = gl.glCreateProgram();
    gl.glAttachShader(g_atmo_program, vertex);
    gl.glAttachShader(g_atmo_program, fragment);
    gl.glLinkProgram(g_atmo_program);
    GLint linked = 0;
    gl.glGetProgramiv(g_atmo_program, GL_LINK_STATUS, &linked);
    gl.glDeleteShader(vertex);
    gl.glDeleteShader(fragment);
    if (!linked) {
        gl.glGetProgramInfoLog(g_atmo_program, sizeof(g_error), 0, g_error);
        fprintf(stderr, "video: atmosphere program: %s\n", g_error);
        gl.glDeleteProgram(g_atmo_program);
        g_atmo_program = 0;
        return false;
    }
    gl.glUseProgram(g_atmo_program);
    g_atmo_target = gl.glGetUniformLocation(g_atmo_program, "u_target");
    g_atmo_mode = gl.glGetUniformLocation(g_atmo_program, "u_mode");
    g_atmo_flat = gl.glGetUniformLocation(g_atmo_program, "u_flat");
    g_atmo_alpha_test = gl.glGetUniformLocation(g_atmo_program, "u_alpha_test");
    g_atmo_alpha_ref = gl.glGetUniformLocation(g_atmo_program, "u_alpha_ref");
    g_atmo_coverage = gl.glGetUniformLocation(g_atmo_program, "u_coverage");
    g_atmo_grade = gl.glGetUniformLocation(g_atmo_program, "u_grade");
    g_atmo_tone = gl.glGetUniformLocation(g_atmo_program, "u_tone");
    g_atmo_fog = gl.glGetUniformLocation(g_atmo_program, "u_fog");
    g_atmo_distance = gl.glGetUniformLocation(g_atmo_program, "u_distance");
    g_atmo_lit = gl.glGetUniformLocation(g_atmo_program, "u_lit");
    g_atmo_view_pos = gl.glGetUniformLocation(g_atmo_program, "u_view_pos");
    g_atmo_view_inv = gl.glGetUniformLocation(g_atmo_program, "u_view_inv");
    g_atmo_proj = gl.glGetUniformLocation(g_atmo_program, "u_proj");
    g_atmo_screen = gl.glGetUniformLocation(g_atmo_program, "u_screen");
    g_atmo_lamps = gl.glGetUniformLocation(g_atmo_program, "u_lamps");
    g_atmo_lamp_gain = gl.glGetUniformLocation(g_atmo_program, "u_lamp_gain");
    g_atmo_sky_on = gl.glGetUniformLocation(g_atmo_program, "u_sky_on");
    g_atmo_sky_h = gl.glGetUniformLocation(g_atmo_program, "u_sky_h");
    g_atmo_sky_z = gl.glGetUniformLocation(g_atmo_program, "u_sky_z");
    g_atmo_sky_band = gl.glGetUniformLocation(g_atmo_program, "u_sky_band");
    g_atmo_lamp_pos = gl.glGetUniformLocation(g_atmo_program, "u_lamp_pos");
    g_atmo_lamp_col = gl.glGetUniformLocation(g_atmo_program, "u_lamp_col");
    g_atmo_surf = gl.glGetUniformLocation(g_atmo_program, "u_surf");
    g_atmo_surface = gl.glGetUniformLocation(g_atmo_program, "u_surface");
    g_atmo_reflect = gl.glGetUniformLocation(g_atmo_program, "u_reflect");
    g_atmo_cover_at = gl.glGetUniformLocation(g_atmo_program, "u_cover_at");
    gl.glUniform1i(gl.glGetUniformLocation(g_atmo_program, "u_texture"), 0);
    gl.glUniform1i(gl.glGetUniformLocation(g_atmo_program, "u_cover"), 2);
    gl.glUniform1i(g_atmo_surf, 0);
    gl.glUseProgram(g_program);
    g_atmo_current = false;
    g_atmo_view_sent = ~0u;
    g_atmo_lamps_sent = ~0u;
    g_atmo_surface_sent = ~0u;
    // the specular word's alpha is the fourth attribute (the vertex array is the one every draw uses)
    gl.glBindVertexArray(g_vertex_array);
    gl.glBindBuffer(GL_ARRAY_BUFFER, g_vertex_buffer);
    gl.glVertexAttribPointer(3, GL_BGRA, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(OtHalVertex), reinterpret_cast<void *>(20));
    gl.glEnableVertexAttribArray(3);
    printf("video: atmosphere program built\n");
    return true;
}

// The state a replay of the queued runs has set (flush_draws): a GL call is made only when its value changes. Unknown at the start of each replay, since other work
// between replays (the occlusion, the present, uploads, a clear, a program built) changes GL state. A blend factor, function or uniform of -1 / ~0u / kUnset is unknown.
const float kUnset = -1e30f;
struct ReplayState {
    GLuint texture;
    bool texture_known;
    GLuint sampler;        // bound to unit 0 (0 none)
    bool sampler_known;
    int blend, depth_test, depth_mask;
    GLenum blend_src, blend_dst, blend_eq, depth_func;
    int plain_mode, plain_perspective, plain_flat, plain_alpha_test;   // the plain program's uniforms
    float plain_alpha_ref;
    int atmo_mode, atmo_perspective, atmo_flat, atmo_alpha_test, atmo_coverage, atmo_lamps, atmo_sky, atmo_surf;   // the atmosphere program's
    float atmo_alpha_ref, atmo_lamp_gain;
    float atmo_lit[4];
};

void replay_reset(ReplayState &c) {
    c.texture = 0;
    c.texture_known = false;
    c.sampler = 0;
    c.sampler_known = false;
    c.blend = c.depth_test = c.depth_mask = -1;
    c.blend_src = c.blend_dst = c.blend_eq = c.depth_func = ~0u;
    c.plain_mode = c.plain_perspective = c.plain_flat = c.plain_alpha_test = -1;
    c.plain_alpha_ref = kUnset;
    c.atmo_mode = c.atmo_perspective = c.atmo_flat = c.atmo_alpha_test = c.atmo_coverage = c.atmo_lamps = c.atmo_sky = c.atmo_surf = -1;
    c.atmo_alpha_ref = c.atmo_lamp_gain = kUnset;
    for (float &value : c.atmo_lit) {
        value = kUnset;
    }
}

// a uniform of the current program, set when it differs from what the replay last gave it
void uniform_int(GLint location, int value, int &known) {
    if (known != value) {
        known = value;
        gl.glUniform1i(location, value);
    }
}

void uniform_float(GLint location, float value, float &known) {
    if (known != value) {
        known = value;
        gl.glUniform1f(location, value);
    }
}

// The lit texture of this run and the lamps (W4). A lit texture is one on the list, drawn as a world draw of a level; its lights come on by the scene's `on` with a stagger from
// its key; the lamps are given to the world and the skater, and only to a draw that is projected (a pixel's place in the world needs its depth).
void set_atmosphere_lights(const OtHalDrawState *state, ReplayState &c) {
    const int cls = static_cast<int>((state->flags & OT_HAL_DRAW_ATMOSPHERE_CLASS_MASK) >> OT_HAL_ATMOSPHERE_CLASS_SHIFT);
    float lit[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (g_lit_watch && cls == OT_HAL_ATMOSPHERE_WORLD && state->texture != OT_HAL_INVALID_HANDLE && state->texture < kMaxTextures && g_textures[state->texture].lit) {
        const float stagger = static_cast<float>(g_textures[state->texture].lit_offset) / 255.0f;
        float on = g_atmo_look.lit[0] * 1.6f - stagger * 0.6f;
        on = on < 0.0f ? 0.0f : (on > 1.0f ? 1.0f : on);
        lit[0] = on;
        lit[1] = g_atmo_look.lit[1];
        lit[2] = g_atmo_look.lit[2];
        lit[3] = (state->flags & OT_HAL_DRAW_BLEND) ? 2.0f : 1.0f;
    }
    if (lit[0] != c.atmo_lit[0] || lit[1] != c.atmo_lit[1] || lit[2] != c.atmo_lit[2] || lit[3] != c.atmo_lit[3]) {
        memcpy(c.atmo_lit, lit, sizeof(lit));
        gl.glUniform4f(g_atmo_lit, lit[0], lit[1], lit[2], lit[3]);
    }
    const int lamps = (cls != OT_HAL_ATMOSPHERE_SKY && (state->flags & OT_HAL_DRAW_PERSPECTIVE) && g_atmo_look.projection[0] > 0.0f) ? g_lamps_shown : 0;
    const int sky = (cls == OT_HAL_ATMOSPHERE_SKY && g_atmo_look.sky_horizon[3] > 0.5f && g_atmo_look.projection[0] > 0.0f) ? 1 : 0;
    // W6: the ground answers the weather on a projected world draw that is not additive or subtractive (retail blends everything: opaque is ONE, ZERO, and a cut-out or the
    // paint's alpha bit is SRC_ALPHA, INV_SRC_ALPHA), with this level's cover map
    const bool glow = (state->flags & OT_HAL_DRAW_BLEND) && (state->dst_factor == OT_HAL_FACTOR_ONE || state->src_factor == OT_HAL_FACTOR_ZERO ||
                                                            state->dst_factor == OT_HAL_FACTOR_INV_SRC_COLOR || state->blend_op != OT_HAL_BLEND_OP_ADD);
    const int surf = (cls == OT_HAL_ATMOSPHERE_WORLD && (state->flags & OT_HAL_DRAW_PERSPECTIVE) && !glow && g_atmo_look.projection[0] > 0.0f &&
                      g_cover_texture != 0 && g_cover_level == g_atmo_look.level && (g_atmo_look.surface[0] > 0.0f || g_atmo_look.surface[1] > 0.0f)) ? 1 : 0;
    uniform_int(g_atmo_lamps, lamps, c.atmo_lamps);
    uniform_int(g_atmo_sky_on, sky, c.atmo_sky);
    uniform_int(g_atmo_surf, surf, c.atmo_surf);
    g_stats.atmo_surface_draws += surf != 0 ? 1u : 0u;
    g_stats.atmo_lamp_draws += lamps > 0 ? 1u : 0u;
    g_stats.atmo_sky_draws += sky != 0 ? 1u : 0u;
    g_stats.lamps = static_cast<uint32_t>(g_lamp_count);
    g_stats.lamps_shown = static_cast<uint32_t>(g_lamps_shown);
    const int32_t target_w = g_target_width != 0 ? g_target_width : g_mode.width;
    const int32_t target_h = g_target_height != 0 ? g_target_height : g_mode.height;
    if ((lamps > 0 || sky || surf) && (g_atmo_view_sent != g_atmo_scene_serial || g_atmo_view_sent_target[0] != target_w || g_atmo_view_sent_target[1] != target_h)) {
        g_atmo_view_sent = g_atmo_scene_serial;
        g_atmo_view_sent_target[0] = target_w;
        g_atmo_view_sent_target[1] = target_h;
        gl.glUniform4f(g_atmo_view_pos, g_atmo_look.view_pos[0], g_atmo_look.view_pos[1], g_atmo_look.view_pos[2], 0.0f);
        gl.glUniform4fv(g_atmo_view_inv, 3, &g_atmo_look.view_inv[0][0]);
        gl.glUniform4f(g_atmo_proj, g_atmo_look.projection[0], g_atmo_look.projection[1], g_atmo_look.projection[2], g_atmo_look.projection[3]);
        gl.glUniform4f(g_atmo_screen, static_cast<float>(g_mode.width), static_cast<float>(g_mode.height), static_cast<float>(target_w), static_cast<float>(target_h));
    }
    if (sky) {   // a sky draw is a run of its own, and the band has grown since the last one
        gl.glUniform4fv(g_atmo_sky_h, 1, g_atmo_look.sky_horizon);
        gl.glUniform4fv(g_atmo_sky_z, 1, g_atmo_look.sky_zenith);
        gl.glUniform4fv(g_atmo_sky_band, kSkyBins / 2, g_sky_band);
    }
    if (surf && g_atmo_surface_sent != g_atmo_scene_serial) {
        g_atmo_surface_sent = g_atmo_scene_serial;
        gl.glUniform4fv(g_atmo_surface, 1, g_atmo_look.surface);
        gl.glUniform4fv(g_atmo_reflect, 1, g_atmo_look.reflect);
        gl.glUniform4fv(g_atmo_cover_at, 1, g_cover_at);
    }
    if (lamps > 0) {
        uniform_float(g_atmo_lamp_gain, cls == OT_HAL_ATMOSPHERE_SKATER ? 0.6f : 1.0f, c.atmo_lamp_gain);
        if (g_atmo_lamps_sent != g_atmo_scene_serial) {
            g_atmo_lamps_sent = g_atmo_scene_serial;
            gl.glUniform4fv(g_atmo_lamp_pos, kLampsShown, g_lamp_pos);
            gl.glUniform4fv(g_atmo_lamp_col, kLampsShown, g_lamp_col);
        }
    }
}

// The run's state in the atmosphere program, which the caller made current. The grade and the fog are held by the program between draws and set again only when the
// scene's grade changed or the class did.
void set_atmosphere_uniforms(const OtHalDrawState *state, int mode, bool coverage, ReplayState &c) {
    uniform_int(g_atmo_mode, mode, c.atmo_mode);
    set_atmosphere_lights(state, c);
    const int perspective = (state->flags & OT_HAL_DRAW_PERSPECTIVE) ? 1 : 0;
    if (c.atmo_perspective != perspective) {
        c.atmo_perspective = perspective;
        gl.glUniform4f(g_atmo_target, static_cast<float>(g_mode.width), static_cast<float>(g_mode.height), perspective ? 1.0f : 0.0f, 0.0f);
    }
    uniform_int(g_atmo_flat, (state->flags & OT_HAL_DRAW_FLAT) ? 1 : 0, c.atmo_flat);
    uniform_int(g_atmo_alpha_test, (state->flags & OT_HAL_DRAW_ALPHA_TEST) ? 1 : 0, c.atmo_alpha_test);
    uniform_float(g_atmo_alpha_ref, state->alpha_ref / 255.0f, c.atmo_alpha_ref);
    uniform_int(g_atmo_coverage, coverage ? 1 : 0, c.atmo_coverage);
    const int cls = static_cast<int>((state->flags & OT_HAL_DRAW_ATMOSPHERE_CLASS_MASK) >> OT_HAL_ATMOSPHERE_CLASS_SHIFT);
    const int clamped = cls > 2 ? 0 : cls;
    if (g_atmo_look_dirty || g_atmo_class_set != clamped) {
        const float *grade = g_atmo_look.grade[clamped];
        const float *tone = g_atmo_look.tone[clamped];
        gl.glUniform4f(g_atmo_grade, grade[0], grade[1], grade[2], grade[3]);
        gl.glUniform4f(g_atmo_tone, tone[0], tone[1], tone[2], tone[3]);
        // the sky and the distant scenery have no fog of their own and take none from the haze
        gl.glUniform4f(g_atmo_fog, g_atmo_look.fog[0], g_atmo_look.fog[1], g_atmo_look.fog[2], clamped == OT_HAL_ATMOSPHERE_SKY ? 0.0f : g_atmo_look.fog[3]);
        gl.glUniform1f(g_atmo_distance, g_atmo_look.distance);
        g_atmo_class_set = clamped;
        g_atmo_look_dirty = false;
    }
}

// The band of the sky models (W3 follow-up): a point of a sky draw turned into the direction of the model it shows (R^-1 (x - cx, (y - cy) / stretch, f): the game stretched
// the models' camera y before the projection) widens the lowest and highest elevation of the bin of its azimuth. Those directions do not move with the camera's pitch.
void sky_band_point(float x, float y) {
    const float stretch = g_atmo_look.projection[3] > 0.0f ? g_atmo_look.projection[3] : 1.0f;   // the sky models' y stretch, undone: the model's own direction
    const float vx = x - g_atmo_look.projection[1], vy = (y - g_atmo_look.projection[2]) / stretch, vz = g_atmo_look.projection[0];
    float d[3];
    for (int row = 0; row < 3; ++row) {
        d[row] = g_atmo_look.view_inv[row][0] * vx + g_atmo_look.view_inv[row][1] * vy + g_atmo_look.view_inv[row][2] * vz;
    }
    const float n = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!(n > 0.0f)) {
        return;
    }
    const float up = -d[1] / n;   // the sine of the elevation
    int bin = static_cast<int>((atan2f(d[2], d[0]) + 3.14159265f) / 6.2831853f * kSkyBins);
    bin = bin < 0 ? 0 : (bin >= kSkyBins ? kSkyBins - 1 : bin);
    if (up < g_sky_band[bin * 2]) {
        g_sky_band[bin * 2] = up;
    }
    if (up > g_sky_band[bin * 2 + 1]) {
        g_sky_band[bin * 2 + 1] = up;
    }
}

// The band of the sky models (W3 follow-up): points along the edges of each triangle of a sky draw (about 4 pixels apart: the highest and lowest direction of a triangle within
// a slice of azimuth are on its edges), each turned into the model's direction R^-1 (x - cx, (y - cy) / stretch, f), widen the lowest and highest elevation of the bin of its azimuth.
void sky_band_add(uint32_t topology, const OtHalVertex *vertices, uint32_t count) {
    if ((topology != OT_HAL_TRIANGLE_FAN && topology != OT_HAL_TRIANGLES) || count < 3) {
        return;
    }
    const uint32_t triangles = topology == OT_HAL_TRIANGLES ? count / 3 : count - 2;
    for (uint32_t tri = 0; tri < triangles; ++tri) {
        const OtHalVertex *corner[3];
        corner[0] = topology == OT_HAL_TRIANGLES ? &vertices[tri * 3] : &vertices[0];
        corner[1] = topology == OT_HAL_TRIANGLES ? &vertices[tri * 3 + 1] : &vertices[tri + 1];
        corner[2] = topology == OT_HAL_TRIANGLES ? &vertices[tri * 3 + 2] : &vertices[tri + 2];
        if (!(corner[0]->rhw > 0.0f) || !(corner[1]->rhw > 0.0f) || !(corner[2]->rhw > 0.0f)) {
            continue;
        }
        for (int edge = 0; edge < 3; ++edge) {
            const OtHalVertex &a = *corner[edge];
            const OtHalVertex &b = *corner[(edge + 1) % 3];
            const float dx = b.x - a.x, dy = b.y - a.y;
            int steps = static_cast<int>(sqrtf(dx * dx + dy * dy) / 4.0f) + 1;
            steps = steps > 1024 ? 1024 : steps;
            for (int k = 0; k < steps; ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(steps);
                sky_band_point(a.x + dx * t, a.y + dy * t);
            }
        }
    }
}

// A point in the world from a vertex of a projected draw (the plan's W1 formula: the vertex's x, y are the game's pixels, rhw its reciprocal depth); false behind the camera
bool lit_unproject(const OtHalVertex &vertex, float out[3]) {
    if (!(vertex.rhw > 0.0f) || g_atmo_look.projection[0] <= 0.0f) {
        return false;
    }
    const float x = (vertex.x - g_atmo_look.projection[1]) / vertex.rhw;
    const float y = (vertex.y - g_atmo_look.projection[2]) / vertex.rhw;
    const float z = g_atmo_look.projection[0] / vertex.rhw;
    for (int row = 0; row < 3; ++row) {
        out[row] = g_atmo_look.view_pos[row] + g_atmo_look.view_inv[row][0] * x + g_atmo_look.view_inv[row][1] * y + g_atmo_look.view_inv[row][2] * z;
    }
    return true;
}

void lit_add_lamp(const float pos[3], const float rgb[3]) {
    for (int existing = 0; existing < g_lamp_count; ++existing) {
        const float dx = g_lamps[existing].pos[0] - pos[0], dy = g_lamps[existing].pos[1] - pos[1], dz = g_lamps[existing].pos[2] - pos[2];
        if (dx * dx + dy * dy + dz * dz < 140.0f * 140.0f) {
            return;
        }
    }
    if (g_lamp_count >= kMaxLamps) {
        return;
    }
    Lamp &lamp = g_lamps[g_lamp_count++];
    if (g_lamp_count == 1 || g_lamp_count == 8 || g_lamp_count == 32 || g_lamp_count == 128 || g_lamp_count == 512) {
        printf("video: lit lamps %d (level %d)\n", g_lamp_count, static_cast<int>(g_lamp_level));
    }
    for (int c = 0; c < 3; ++c) {
        lamp.pos[c] = pos[c];
        lamp.rgb[c] = rgb[c];
    }
}

// The faces of a lit texture drawn in a level are where its light is: a point on each, more on a face larger than a lamp's pool (a facade of windows is a row of them). Kept
// for the level; the nearest few to the camera light the ground at each scene.
void lit_harvest(const Texture &texture, uint32_t topology, const OtHalVertex *vertices, uint32_t count) {
    if (g_atmo_look.lit[3] <= 0.0f || (topology != OT_HAL_TRIANGLE_FAN && topology != OT_HAL_TRIANGLES) || count < 3) {
        return;
    }
    float corner[4][3];
    uint32_t faces = topology == OT_HAL_TRIANGLES ? count / 3 : 1;
    for (uint32_t face = 0; face < faces; ++face) {
        const uint32_t corners = (topology == OT_HAL_TRIANGLE_FAN && count == 4) ? 4u : 3u;
        bool ok = true;
        for (uint32_t k = 0; k < corners; ++k) {
            ok = ok && lit_unproject(vertices[topology == OT_HAL_TRIANGLES ? face * 3 + k : k], corner[k]);
        }
        if (!ok) {
            continue;
        }
        // a quad: points on a grid of about 450 units; a triangle: its centre
        int nx = 1, ny = 1;
        if (corners == 4) {
            const float ex = sqrtf((corner[1][0] - corner[0][0]) * (corner[1][0] - corner[0][0]) + (corner[1][1] - corner[0][1]) * (corner[1][1] - corner[0][1]) + (corner[1][2] - corner[0][2]) * (corner[1][2] - corner[0][2]));
            const float ey = sqrtf((corner[3][0] - corner[0][0]) * (corner[3][0] - corner[0][0]) + (corner[3][1] - corner[0][1]) * (corner[3][1] - corner[0][1]) + (corner[3][2] - corner[0][2]) * (corner[3][2] - corner[0][2]));
            if (ex > 6000.0f || ey > 6000.0f) {
                continue;   // the scene's own walls, not a lamp
            }
            nx = static_cast<int>(ex / 450.0f) + 1;
            ny = static_cast<int>(ey / 450.0f) + 1;
            nx = nx > 4 ? 4 : nx;
            ny = ny > 4 ? 4 : ny;
        }
        for (int j = 0; j < ny; ++j) {
            for (int i = 0; i < nx; ++i) {
                float point[3];
                if (corners == 4) {
                    const float s = (static_cast<float>(i) + 0.5f) / static_cast<float>(nx);
                    const float t = (static_cast<float>(j) + 0.5f) / static_cast<float>(ny);
                    for (int c = 0; c < 3; ++c) {
                        const float top = corner[0][c] + (corner[1][c] - corner[0][c]) * s;
                        const float bottom = corner[3][c] + (corner[2][c] - corner[3][c]) * s;
                        point[c] = top + (bottom - top) * t;
                    }
                } else {
                    for (int c = 0; c < 3; ++c) {
                        point[c] = (corner[0][c] + corner[1][c] + corner[2][c]) / 3.0f;
                    }
                }
                lit_add_lamp(point, texture.lit_rgb);
            }
        }
    }
}

// Whether two queued draws are drawn with the same GL state (a run's state is its first draw's)
bool same_run(const DrawRun &a, const DrawRun &b) {
    return a.state.texture == b.state.texture && a.state.flags == b.state.flags && a.state.src_factor == b.state.src_factor && a.state.dst_factor == b.state.dst_factor &&
           a.state.blend_op == b.state.blend_op && a.state.alpha_ref == b.state.alpha_ref && a.state.fog_color == b.state.fog_color && a.topology == b.topology &&
           a.mode == b.mode && a.sampler == b.sampler && a.filter == b.filter && a.wrap == b.wrap && a.sharp_width == b.sharp_width && a.sharp_height == b.sharp_height &&
           a.textured == b.textured && a.coverage == b.coverage && a.atmosphere == b.atmosphere;
}

// Room for `more` items in a growing array holding `used`; false when it could not be made
template <typename T>
bool grow(T *&items, uint32_t &room, uint32_t used, uint32_t more) {
    if (used + more <= room) {
        return true;
    }
    uint32_t wanted = room < 1024u ? 1024u : room * 2u;
    while (wanted < used + more) {
        wanted *= 2u;
    }
    T *grown = static_cast<T *>(OT_SDL(SDL_malloc)(static_cast<size_t>(wanted) * sizeof(T)));
    if (grown == 0) {
        return false;
    }
    if (used != 0) {
        memcpy(grown, items, static_cast<size_t>(used) * sizeof(T));
    }
    OT_SDL(SDL_free)(items);
    items = grown;
    room = wanted;
    return true;
}

// One queued run's GL state, set where it differs from what the replay set last (the calls draw_impl made for every draw before the runs)
void apply_run(const DrawRun &run, ReplayState &c) {
    const OtHalDrawState *state = &run.state;
    if (run.textured) {
        Texture &texture = g_textures[state->texture];
        if (!c.texture_known || c.texture != texture.name) {
            c.texture_known = true;
            c.texture = texture.name;
            gl.glBindTexture(GL_TEXTURE_2D, texture.name);
        }
        if (run.sampler >= 0) {
            if (!samplers_current()) {
                ensure_samplers();
                c.sampler_known = false;
            }
            const GLuint sampler = g_samplers[run.sampler];
            if (!g_sampler_bound || !c.sampler_known || c.sampler != sampler) {
                gl.glBindSampler(0, sampler);
                g_sampler_bound = true;
                c.sampler_known = true;
                c.sampler = sampler;
            }
        } else {
            if (g_sampler_bound) {
                gl.glBindSampler(0, 0);
                g_sampler_bound = false;
                c.sampler_known = true;
                c.sampler = 0;
            }
            if (texture.set_filter != run.filter) {
                texture.set_filter = run.filter;
                gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, run.filter);
                gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, run.filter);
            }
            if (texture.set_wrap != run.wrap) {
                texture.set_wrap = run.wrap;
                gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, run.wrap);
                gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, run.wrap);
            }
        }
    }
    // a run of the atmosphere (a level's world, graded per pixel) is drawn with its own program, which stays current over the runs of such draws; a plain run makes the
    // plain one current again and sets the plain one's uniforms (each program keeps its own)
    if (!run.atmosphere) {
        leave_atmosphere();
        if (g_options.sharp_2d && (run.sharp_width != g_sharp_width || run.sharp_height != g_sharp_height)) {
            g_sharp_width = run.sharp_width;
            g_sharp_height = run.sharp_height;
            gl.glUniform2f(g_uniform_sharp, run.sharp_width, run.sharp_height);
        }
        uniform_int(g_uniform_mode, run.mode, c.plain_mode);
        const int perspective = (state->flags & OT_HAL_DRAW_PERSPECTIVE) ? 1 : 0;
        if (c.plain_perspective != perspective) {
            c.plain_perspective = perspective;
            gl.glUniform4f(g_uniform_target, static_cast<float>(g_mode.width), static_cast<float>(g_mode.height), perspective ? 1.0f : 0.0f, 0.0f);
        }
        uniform_int(g_uniform_flat, (state->flags & OT_HAL_DRAW_FLAT) ? 1 : 0, c.plain_flat);
        uniform_int(g_uniform_alpha_test, (state->flags & OT_HAL_DRAW_ALPHA_TEST) ? 1 : 0, c.plain_alpha_test);
        uniform_float(g_uniform_alpha_ref, state->alpha_ref / 255.0f, c.plain_alpha_ref);
    }
    if (g_options.alpha_to_coverage && g_samples != 0) {
        if (g_coverage_state != (run.coverage ? 1 : 0)) {
            g_coverage_state = run.coverage ? 1 : 0;
            if (run.coverage) {
                gl.glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
            } else {
                gl.glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
            }
        }
        if (!run.atmosphere && g_plain_coverage != g_coverage_state) {   // the atmosphere's program takes its u_coverage with its runs (set_atmosphere_uniforms)
            g_plain_coverage = g_coverage_state;
            gl.glUniform1i(g_uniform_coverage, g_plain_coverage);
        }
    }
    if ((state->flags & OT_HAL_DRAW_BLEND) && !run.coverage) {
        if (c.blend != 1) {
            c.blend = 1;
            gl.glEnable(GL_BLEND);
        }
        const GLenum source = gl_factor(state->src_factor);
        const GLenum destination = gl_factor(state->dst_factor);
        if (c.blend_src != source || c.blend_dst != destination) {
            c.blend_src = source;
            c.blend_dst = destination;
            gl.glBlendFuncSeparate(source, destination, source, destination);
        }
        const GLenum equation = state->blend_op == OT_HAL_BLEND_OP_SUBTRACT       ? GL_FUNC_SUBTRACT
                                : state->blend_op == OT_HAL_BLEND_OP_REV_SUBTRACT ? GL_FUNC_REVERSE_SUBTRACT
                                                                                  : GL_FUNC_ADD;
        if (c.blend_eq != equation) {
            c.blend_eq = equation;
            gl.glBlendEquation(equation);
        }
    } else if (c.blend != 0) {
        c.blend = 0;
        gl.glDisable(GL_BLEND);
    }
    if (state->flags & OT_HAL_DRAW_DEPTH_TEST) {
        if (c.depth_test != 1) {
            c.depth_test = 1;
            gl.glEnable(GL_DEPTH_TEST);
        }
        const GLenum function = (state->flags & OT_HAL_DRAW_DEPTH_GREATER) ? GL_GEQUAL : GL_LEQUAL;
        if (c.depth_func != function) {
            c.depth_func = function;
            gl.glDepthFunc(function);
        }
    } else if (c.depth_test != 0) {
        c.depth_test = 0;
        gl.glDisable(GL_DEPTH_TEST);
    }
    const int depth_mask = (state->flags & OT_HAL_DRAW_DEPTH_WRITE) ? 1 : 0;
    if (c.depth_mask != depth_mask) {
        c.depth_mask = depth_mask;
        gl.glDepthMask(depth_mask ? GL_TRUE : GL_FALSE);
    }
    if (run.atmosphere) {
        if (!g_atmo_current) {
            gl.glUseProgram(g_atmo_program);
            g_atmo_current = true;
            ++g_stats.program_switches;
        }
        set_atmosphere_uniforms(state, run.mode, run.coverage, c);
    }
}

// The queued runs to the GPU, in the order they came: their vertices in one upload, then each run's state (only what changed) and one call
void flush_draws() {
    if (g_run_count == 0) {
        return;
    }
    const uint32_t runs = g_run_count;
    g_run_count = 0;
    gl.glBindFramebuffer(GL_FRAMEBUFFER, g_framebuffer);
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glBindBuffer(GL_ARRAY_BUFFER, g_vertex_buffer);
    gl.glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(g_queued * sizeof(OtHalVertex)), g_queue, GL_STREAM_DRAW);
    g_queued = 0;
    ReplayState c;
    replay_reset(c);
    for (uint32_t index = 0; index < runs; ++index) {
        const DrawRun &run = g_runs[index];
        apply_run(run, c);
        gl.glDrawArrays(gl_topology(run.topology), static_cast<GLint>(run.first), static_cast<GLsizei>(run.count));
        ++g_stats.gl_draws;
    }
}

// A draw of the game: its CPU side now (the occlusion's bookkeeping, a paletted re-upload, a mip chain, the sky band, the lamps), its GL state worked out, and its vertices
// queued: onto the last run when the state is the same, else as a new run (see DrawRun)
void draw_impl(const OtHalDrawState *state, uint32_t topology, const OtHalVertex *vertices, uint32_t count) {
    if (count == 0) {
        return;
    }
    if (g_ao_ready) {
        // ambient occlusion: the world is what has a reciprocal depth other than 1; its occlusion is made before the 2D layer (HUD, menus) is drawn over it
        // A draw laid out in screen pixels (every rhw exactly 1) that tests depth against a real depth is part of the world too: the shattering glass of a level's
        // start is made of such polygons, drawn between the world's own. The 2D layer's draws test no depth, or sit at depth 0 (a sprite's).
        bool world_draw = false;
        bool any_z = false;
        for (uint32_t k = 0; k < count && !world_draw; ++k) {
            world_draw = vertices[k].rhw != 1.0f;
            any_z = any_z || vertices[k].z != 0.0f;
        }
        const bool flat_in_world = !world_draw && (state->flags & OT_HAL_DRAW_DEPTH_TEST) && any_z;
        world_draw = world_draw || flat_in_world;
        if (world_draw) {
            if (!g_ao_pending) {
                g_ao_pending = true;
                g_ao_rect[0] = g_scissor[0];
                g_ao_rect[1] = g_scissor[1];
                g_ao_rect[2] = g_scissor[0] + g_scissor[2];
                g_ao_rect[3] = g_scissor[1] + g_scissor[3];
                g_stats.ao_late += g_ao_after_pass ? 1u : 0u;
            } else {
                g_ao_rect[0] = g_scissor[0] < g_ao_rect[0] ? g_scissor[0] : g_ao_rect[0];
                g_ao_rect[1] = g_scissor[1] < g_ao_rect[1] ? g_scissor[1] : g_ao_rect[1];
                g_ao_rect[2] = g_scissor[0] + g_scissor[2] > g_ao_rect[2] ? g_scissor[0] + g_scissor[2] : g_ao_rect[2];
                g_ao_rect[3] = g_scissor[1] + g_scissor[3] > g_ao_rect[3] ? g_scissor[1] + g_scissor[3] : g_ao_rect[3];
            }
        } else if (g_ao_pending) {
            ao_apply();   // the queued world draws are flushed first
        }
    }
    if (const uint32_t widened = widen_lines(topology, vertices, count)) {
        topology = OT_HAL_TRIANGLES;
        vertices = g_line_quads;
        count = widened;
    }
    DrawRun run;
    memset(&run, 0, sizeof(run));
    run.state = *state;
    run.sampler = -1;
    if (state->texture != OT_HAL_INVALID_HANDLE && state->texture < kMaxTextures &&
        g_textures[state->texture].name != 0) {
        Texture &texture = g_textures[state->texture];
        run.textured = true;
        if (texture.indices != 0 && texture.palette < kMaxPalettes &&
            g_palettes[texture.palette].version != texture.palette_version) {
            flush_draws();   // the queued draws of this texture are of its old texels
            upload_indexed(texture);
            ++g_stats.indexed_uploads;
        }
        if (texture.replaced || (g_options.texture_pack_log && texture.hashed)) {
            // a 2D draw (every reciprocal depth exactly 1) that uses a picture from the pack: the HUD and the menus are meant to stay original, so the stats line counts these
            bool flat = true;
            for (uint32_t k = 0; k < count && flat; ++k) {
                flat = vertices[k].rhw == 1.0f;
            }
            g_stats.pack_flat_draws += (texture.replaced && flat) ? 1u : 0u;
            // texture_pack_log: how each hashed texture is used, once per upload and kind of draw, the play-time census (keys as the dump names them)
            const uint8_t bit = flat ? 1u : 2u;
            if (g_options.texture_pack_log && texture.hashed && !(texture.logged & bit)) {
                texture.logged |= bit;
                printf("video: pack use: %08x%08x %dx%d %s %s\n", static_cast<unsigned>(texture.key >> 32), static_cast<unsigned>(texture.key & 0xffffffffu), texture.width,
                       texture.height, texture.replaced ? "replaced" : "missed", flat ? "2d" : "world");
            }
        }
        const GLint filter = g_options.texture_filter == OT_HAL_SDL_FILTER_NEAREST  ? GL_NEAREST
                             : g_options.texture_filter == OT_HAL_SDL_FILTER_LINEAR ? GL_LINEAR
                             : (state->flags & OT_HAL_DRAW_FILTER)                  ? GL_LINEAR
                                                                                    : GL_NEAREST;
        const GLint wrap = (state->flags & OT_HAL_DRAW_WRAP) ? GL_REPEAT : GL_CLAMP_TO_EDGE;
        bool world = false;
        if (g_options.anisotropy > 0 || g_options.alpha_to_coverage || g_options.sharp_2d) {
            for (uint32_t k = 0; k < count && !world; ++k) {
                world = vertices[k].rhw != 1.0f;
            }
        }
        if (g_options.anisotropy > 0) {
            // A world draw (a vertex with a reciprocal depth other than 1: the 2D layer is laid out in screen pixels with every one exactly 1) that filters
            // samples the mip chain, built when the texture is first drawn after a change; everything else keeps the draw's own nearest or linear.
            if (!samplers_current()) {
                flush_draws();   // the queued draws keep the samplers they were worked out with
            }
            ensure_samplers();
            const bool mipped = world && filter == GL_LINEAR;
            if (mipped && texture.mips_dirty) {
                flush_draws();   // the queued draws of this texture sample its old chain
                gl.glActiveTexture(GL_TEXTURE0);
                gl.glBindTexture(GL_TEXTURE_2D, texture.name);   // build_mips works on the bound texture
                const uint64_t start = OT_SDL(SDL_GetPerformanceCounter)();
                build_mips(texture);
                texture.mips_dirty = 0;
                ++g_stats.mip_builds;
                g_mip_ticks += OT_SDL(SDL_GetPerformanceCounter)() - start;
                g_stats.mip_us = g_mip_ticks * 1000000u / OT_SDL(SDL_GetPerformanceFrequency)();
            }
            run.sampler = (mipped ? 4 : filter == GL_LINEAR ? 2 : 0) + (wrap == GL_REPEAT ? 1 : 0);
        } else {
            run.filter = filter;
            run.wrap = wrap;
        }
        // alpha-to-coverage: a cut-out drawn as a world draw with plain alpha blending (the game never uses the alpha test: a fence is blended from its alpha bit)
        // and untinted alpha becomes coverage instead, which the multisampling antialiases
        if (g_options.alpha_to_coverage && g_samples != 0 && world && (state->flags & OT_HAL_DRAW_BLEND) && state->src_factor == OT_HAL_FACTOR_SRC_ALPHA &&
            state->dst_factor == OT_HAL_FACTOR_INV_SRC_ALPHA && !(state->flags & OT_HAL_DRAW_ALPHA_TEST)) {
            if (texture.cutout == 0) {
                gl.glActiveTexture(GL_TEXTURE0);
                gl.glBindTexture(GL_TEXTURE_2D, texture.name);   // is_cutout reads the bound texture
            }
            if (is_cutout(texture)) {
                run.coverage = true;
                for (uint32_t k = 0; k < count && run.coverage; ++k) {
                    run.coverage = (vertices[k].color >> 24) == 0xffu;
                }
            }
        }
        // sharp 2D: a 2D draw (every reciprocal depth exactly 1) that filters keeps whole texels, blending only the last output pixel at each texel edge
        // (a replaced texture keeps its picture's texels: with the logical size it would snap back to the original's and throw the upscale away)
        if (g_options.sharp_2d && !world && filter == GL_LINEAR && texture.width > 0 && texture.height > 0) {
            run.sharp_width = static_cast<float>(texture.replaced ? texture.real_width : texture.width);
            run.sharp_height = static_cast<float>(texture.replaced ? texture.real_height : texture.height);
        }
        run.mode = (state->flags & OT_HAL_DRAW_MODULATE) ? ((state->flags & OT_HAL_DRAW_MODULATE_2X) ? 3 : 2) : 1;
    }
    run.atmosphere = (state->flags & OT_HAL_DRAW_ATMOSPHERE) != 0 && g_atmo_program != 0 && g_atmo_look_valid;
    const int cls = static_cast<int>((state->flags & OT_HAL_DRAW_ATMOSPHERE_CLASS_MASK) >> OT_HAL_ATMOSPHERE_CLASS_SHIFT);
    // a sky draw widens the band its own uniform shows (each one sees the draws before it and itself): it is a run of its own, drawn at once
    const bool sky = run.atmosphere && cls == OT_HAL_ATMOSPHERE_SKY && g_atmo_look.sky_horizon[3] > 0.5f && g_atmo_look.projection[0] > 0.0f;
    // with OT_GL_BATCH=0 every draw is drawn as it came, in its own call, at once
#ifdef OPENTONY_GLES
    const bool turn_flat = (state->flags & OT_HAL_DRAW_FLAT) != 0;   // a flat strip is not handled: its colour comes from another vertex than on desktop
#else
    const bool turn_flat = false;
#endif
    const bool listed = (g_batching == 1 || turn_flat) && (topology == OT_HAL_TRIANGLES || topology == OT_HAL_TRIANGLE_FAN);
    run.topology = listed ? static_cast<uint32_t>(OT_HAL_TRIANGLES) : topology;
    run.open = listed && !sky;
    if (sky) {
        sky_band_add(topology, vertices, count);
    }
    if (run.atmosphere) {
        ++g_stats.atmo_draws;
        if (g_lit_watch && cls == OT_HAL_ATMOSPHERE_WORLD && state->texture != OT_HAL_INVALID_HANDLE && state->texture < kMaxTextures && g_textures[state->texture].lit) {
            lit_harvest(g_textures[state->texture], topology, vertices, count);
            ++g_stats.lit_harvests;
        }
    }
    ++g_stats.draws;
    g_stats.vertices += count;
    const uint32_t queued = !listed                      ? count
                            : topology == OT_HAL_TRIANGLES ? count - count % 3u
                                                           : (count >= 3u ? (count - 2u) * 3u : 0u);
    if (queued == 0) {
        return;   // a fan of fewer than three vertices draws nothing
    }
    const bool join = g_run_count != 0 && g_runs[g_run_count - 1].open && run.open && same_run(g_runs[g_run_count - 1], run);
    if (!grow(g_queue, g_queue_room, g_queued, queued) || (!join && !grow(g_runs, g_run_room, g_run_count, 1u))) {
        set_error("video: no memory for the draw queue");
        return;
    }
    OtHalVertex *out = g_queue + g_queued;
    if (listed && topology == OT_HAL_TRIANGLE_FAN) {
        // triangle i of the fan as (i + 1, i + 2, 0): under the first vertex convention vertex i + 1 gives a flat draw its colour, and this is the order the driver cuts a fan in
        for (uint32_t i = 0; i + 2u < count; ++i) {
            if (turn_flat) {
                *out++ = vertices[i + 2u];
                *out++ = vertices[0];
                *out++ = vertices[i + 1u];
            } else {
                *out++ = vertices[i + 1u];
                *out++ = vertices[i + 2u];
                *out++ = vertices[0];
            }
        }
    } else if (turn_flat && listed) {
        for (uint32_t i = 0; i + 2u < queued; i += 3u) {
            *out++ = vertices[i + 1u];
            *out++ = vertices[i + 2u];
            *out++ = vertices[i];
        }
    } else {
        memcpy(out, vertices, static_cast<size_t>(queued) * sizeof(OtHalVertex));
    }
    if (join) {
        g_runs[g_run_count - 1].count += queued;
    } else {
        run.first = g_queued;
        run.count = queued;
        g_runs[g_run_count++] = run;
    }
    g_queued += queued;
    if (sky || g_batching == 0) {
        flush_draws();   // the next sky draw widens the band this one is drawn with
    }
}

void OT_HAL_CALL video_draw(const OtHalDrawState *state, uint32_t topology, const OtHalVertex *vertices, uint32_t count) {
    if (!g_options.time_draws) {
        draw_impl(state, topology, vertices, count);
        return;
    }
    const uint64_t start = OT_SDL(SDL_GetPerformanceCounter)();
    draw_impl(state, topology, vertices, count);
    g_draw_ticks += OT_SDL(SDL_GetPerformanceCounter)() - start;
    g_stats.draw_us = g_draw_ticks * 1000000u / OT_SDL(SDL_GetPerformanceFrequency)();
}

void OT_HAL_CALL video_draw_sprite(const OtHalDrawState *state, const OtHalRect *source, const OtHalRect *target,
    uint32_t color) {
    if (state->texture == OT_HAL_INVALID_HANDLE || state->texture >= kMaxTextures) {
        return;
    }
    const Texture &texture = g_textures[state->texture];
    const float u0 = static_cast<float>(source->x) / texture.width;
    const float v0 = static_cast<float>(source->y) / texture.height;
    const float u1 = static_cast<float>(source->x + source->w) / texture.width;
    const float v1 = static_cast<float>(source->y + source->h) / texture.height;
    const float x0 = static_cast<float>(target->x) - 0.5f;
    const float y0 = static_cast<float>(target->y) - 0.5f;
    const float x1 = x0 + static_cast<float>(target->w);
    const float y1 = y0 + static_cast<float>(target->h);
    OtHalVertex quad[4] = {
        {x0, y0, 0.0f, 1.0f, color, 0xff000000u, u0, v0},
        {x1, y0, 0.0f, 1.0f, color, 0xff000000u, u1, v0},
        {x1, y1, 0.0f, 1.0f, color, 0xff000000u, u1, v1},
        {x0, y1, 0.0f, 1.0f, color, 0xff000000u, u0, v1},
    };
    video_draw(state, OT_HAL_TRIANGLE_FAN, quad, 4);
}

// Reads the shown rectangle of the window's back buffer (just drawn by the present) into g_shown_pixels, top row first, opaque
void read_shown_rectangle(int left, int bottom, int shown_width, int shown_height) {
    g_shown_width = 0;
    g_shown_height = 0;
    if (shown_width <= 0 || shown_height <= 0) {
        return;
    }
    const size_t count = static_cast<size_t>(shown_width) * static_cast<size_t>(shown_height);
    if (count > g_shown_capacity) {
        if (g_shown_pixels != 0) {
            OT_SDL(SDL_free)(g_shown_pixels);
        }
        g_shown_pixels = static_cast<uint32_t *>(OT_SDL(SDL_malloc)(count * 4u));
        g_shown_capacity = g_shown_pixels != 0 ? count : 0;
    }
    if (g_shown_pixels == 0) {
        return;
    }
    gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    gl.glReadPixels(left, bottom, shown_width, shown_height, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, g_shown_pixels);
    // bottom row first from GL: turn it over, and make every pixel opaque (the window's alpha is whatever the driver gave it)
    for (int y = 0; y < shown_height / 2; ++y) {
        uint32_t *top = g_shown_pixels + static_cast<size_t>(y) * shown_width;
        uint32_t *end = g_shown_pixels + static_cast<size_t>(shown_height - 1 - y) * shown_width;
        for (int x = 0; x < shown_width; ++x) {
            const uint32_t swap = top[x];
            top[x] = end[x];
            end[x] = swap;
        }
    }
    for (size_t i = 0; i < count; ++i) {
        g_shown_pixels[i] |= 0xff000000u;
    }
    g_shown_width = shown_width;
    g_shown_height = shown_height;
}

void OT_HAL_CALL video_present(void) {
    flush_draws();
    leave_atmosphere();
    SDL_Window *window = ot_hal_sdl_window_get();
    int width = 0;
    int height = 0;
    if (window == 0) {
        return;
    }
    const uint64_t present_from = g_options.time_draws ? OT_SDL(SDL_GetPerformanceCounter)() : 0;
    if (!OT_SDL(SDL_GetWindowSizeInPixels)(window, &width, &height)) {
        OT_SDL(SDL_GetWindowSize)(window, &width, &height);
    }
    // Scale to the window keeping the frame's aspect ratio; black bars.
    int left = 0;
    int bottom = 0;
    int shown_width = 0;
    int shown_height = 0;
    shown_rectangle(width, height, &left, &bottom, &shown_width, &shown_height);
    ao_apply(); // a frame with no 2D layer after the world (the HUD hidden)
    if (!g_capturing) {
        gpu_present_start();
    }
    // alpha-to-coverage is left on when the frame's last draw was a cut-out (a frame with no 2D layer after the world, e.g. the HUD hidden): the present's own draw
    // (downsample, sharp) would take its alpha as coverage and draw nothing, a black window
    if (g_coverage_state == 1) {
        g_coverage_state = 0;
        g_plain_coverage = 0;
        gl.glUniform1i(g_uniform_coverage, 0);
        gl.glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
    }
    // likewise the sampler object of a world draw with texture detail on: its mipmapped minification would read the resolve texture (one level) as incomplete, black
    if (g_sampler_bound) {
        gl.glBindSampler(0, 0);
        g_sampler_bound = false;
    }
    GLuint source = resolved_target();
    GLuint source_texture = g_resolve_texture;
    if (g_dither_fbo != 0 && g_resolve_texture != 0) {
        // the PlayStation dither: the resolved picture into the dithered copy, which is then what the present scales
        gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_dither_fbo);
        gl.glViewport(0, 0, g_target_width, g_target_height);
        gl.glDisable(GL_SCISSOR_TEST);
        gl.glDisable(GL_BLEND);
        gl.glDisable(GL_DEPTH_TEST);
        gl.glDepthMask(GL_FALSE);
        gl.glUseProgram(g_dither_program);
        gl.glUniform2i(g_dither_size, g_target_width, g_target_height);
        gl.glActiveTexture(GL_TEXTURE0);
        gl.glBindTexture(GL_TEXTURE_2D, g_resolve_texture);
        gl.glBindVertexArray(g_present_array);
        gl.glDrawArrays(GL_TRIANGLES, 0, 3);
        gl.glBindVertexArray(g_vertex_array);
        gl.glUseProgram(g_program);
        source = g_dither_fbo;
        source_texture = g_dither_texture;
    }
    gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, source);
    gl.glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    gl.glDisable(GL_SCISSOR_TEST);
    if (shown_width != width || shown_height != height) {
        gl.glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.glClear(GL_COLOR_BUFFER_BIT);
    }
    const float ratio_x = shown_width > 0 ? static_cast<float>(g_target_width) / static_cast<float>(shown_width) : 1.0f;
    const float ratio_y = shown_height > 0 ? static_cast<float>(g_target_height) / static_cast<float>(shown_height) : 1.0f;
    if ((ratio_x > 1.001f || ratio_y > 1.001f) && g_options.present_filter != OT_HAL_SDL_PRESENT_NEAREST && g_downsample_program != 0 && g_resolve_texture != 0 && shown_width > 0 &&
        shown_height > 0) {
        // a target larger than the picture's rectangle: a box filter over each output pixel's footprint (it takes the place of every scaling but nearest, so the
        // launcher sends smooth at Native, the only size that is as large as the window or larger: the pixel looks never meet it)
        float taps_x = static_cast<float>(ceil(ratio_x - 0.001f));
        float taps_y = static_cast<float>(ceil(ratio_y - 0.001f));
        taps_x = taps_x < 1.0f ? 1.0f : (taps_x > 6.0f ? 6.0f : taps_x);
        taps_y = taps_y < 1.0f ? 1.0f : (taps_y > 6.0f ? 6.0f : taps_y);
        gl.glViewport(left, bottom, shown_width, shown_height);
        gl.glDisable(GL_BLEND);
        gl.glDisable(GL_DEPTH_TEST);
        gl.glDepthMask(GL_FALSE);
        gl.glUseProgram(g_downsample_program);
        gl.glUniform2f(g_downsample_source, static_cast<float>(g_target_width), static_cast<float>(g_target_height));
        gl.glUniform2f(g_downsample_ratio, ratio_x, ratio_y);
        gl.glUniform2f(g_downsample_taps, taps_x, taps_y);
        set_curve(g_downsample_program, shown_width, shown_height);
        gl.glActiveTexture(GL_TEXTURE0);
        gl.glBindTexture(GL_TEXTURE_2D, source_texture);
        gl.glBindVertexArray(g_present_array);
        gl.glDrawArrays(GL_TRIANGLES, 0, 3);
        gl.glBindVertexArray(g_vertex_array);
        gl.glUseProgram(g_program);
        gl.glViewport(0, 0, g_target_width, g_target_height);
    } else if (g_options.present_filter == OT_HAL_SDL_PRESENT_CRT && ensure_crt_program() && source_texture != 0 && shown_width > 0 && shown_height > 0) {
        const float scale_x = static_cast<float>(shown_width) / static_cast<float>(g_target_width);
        const float scale_y = static_cast<float>(shown_height) / static_cast<float>(g_target_height);
        gl.glViewport(left, bottom, shown_width, shown_height);
        gl.glDisable(GL_BLEND);
        gl.glDisable(GL_DEPTH_TEST);
        gl.glDepthMask(GL_FALSE);
        gl.glUseProgram(g_crt_program);
        gl.glUniform2f(g_crt_source, static_cast<float>(g_target_width), static_cast<float>(g_target_height));
        gl.glUniform2f(g_crt_scale, scale_x, scale_y);
        gl.glUniform1f(g_crt_mask, scale_x >= 4.0f ? 1.0f : 0.0f);
        set_curve(g_crt_program, shown_width, shown_height);
        gl.glActiveTexture(GL_TEXTURE0);
        gl.glBindTexture(GL_TEXTURE_2D, source_texture);
        gl.glBindVertexArray(g_present_array);
        gl.glDrawArrays(GL_TRIANGLES, 0, 3);
        gl.glBindVertexArray(g_vertex_array);
        gl.glUseProgram(g_program);
        gl.glViewport(0, 0, g_target_width, g_target_height);
    } else if (g_options.present_filter == OT_HAL_SDL_PRESENT_SHARP && g_present_program != 0 && g_resolve_texture != 0 && shown_width > 0 && shown_height > 0) {
        gl.glViewport(left, bottom, shown_width, shown_height);
        gl.glDisable(GL_BLEND);
        gl.glDisable(GL_DEPTH_TEST);
        gl.glDepthMask(GL_FALSE);
        gl.glUseProgram(g_present_program);
        gl.glUniform2f(g_present_source, static_cast<float>(g_target_width), static_cast<float>(g_target_height));
        gl.glUniform2f(g_present_scale, static_cast<float>(shown_width) / static_cast<float>(g_target_width),
            static_cast<float>(shown_height) / static_cast<float>(g_target_height));
        set_curve(g_present_program, shown_width, shown_height);
        gl.glActiveTexture(GL_TEXTURE0);
        gl.glBindTexture(GL_TEXTURE_2D, source_texture);
        gl.glBindVertexArray(g_present_array);
        gl.glDrawArrays(GL_TRIANGLES, 0, 3);
        gl.glBindVertexArray(g_vertex_array);
        gl.glUseProgram(g_program);
        gl.glViewport(0, 0, g_target_width, g_target_height);
    } else if (g_options.crt_curve != 0 && ensure_plain_program() && source_texture != 0 && shown_width > 0 && shown_height > 0) {
        // the curved screen over a linear or nearest scaling
        gl.glViewport(left, bottom, shown_width, shown_height);
        gl.glDisable(GL_BLEND);
        gl.glDisable(GL_DEPTH_TEST);
        gl.glDepthMask(GL_FALSE);
        gl.glUseProgram(g_plain_program);
        gl.glUniform2f(g_plain_source, static_cast<float>(g_target_width), static_cast<float>(g_target_height));
        gl.glUniform1f(g_plain_nearest, g_options.present_filter == OT_HAL_SDL_PRESENT_NEAREST ? 1.0f : 0.0f);
        set_curve(g_plain_program, shown_width, shown_height);
        gl.glActiveTexture(GL_TEXTURE0);
        gl.glBindTexture(GL_TEXTURE_2D, source_texture);
        gl.glBindVertexArray(g_present_array);
        gl.glDrawArrays(GL_TRIANGLES, 0, 3);
        gl.glBindVertexArray(g_vertex_array);
        gl.glUseProgram(g_program);
        gl.glViewport(0, 0, g_target_width, g_target_height);
    } else {
        gl.glBlitFramebuffer(0, 0, g_target_width, g_target_height, left, bottom, left + shown_width, bottom + shown_height, GL_COLOR_BUFFER_BIT,
            g_options.present_filter == OT_HAL_SDL_PRESENT_NEAREST ? GL_NEAREST : GL_LINEAR);
    }
    gl.glEnable(GL_SCISSOR_TEST);
    if (g_capturing) {
        // a capture draws the present and keeps what it drew: no swap (the next real present draws the back buffer again)
        read_shown_rectangle(left, bottom, shown_width, shown_height);
        gl.glBindFramebuffer(GL_FRAMEBUFFER, g_framebuffer);
        return;
    }
    if (g_options.time_draws) {
        gpu_frame_end();
        const uint64_t start = OT_SDL(SDL_GetPerformanceCounter)();
        g_present_ticks += start - present_from;
        g_stats.present_us = g_present_ticks * 1000000u / OT_SDL(SDL_GetPerformanceFrequency)();
        OT_SDL(SDL_GL_SwapWindow)(window);
        g_swap_ticks += OT_SDL(SDL_GetPerformanceCounter)() - start;
        g_stats.swap_us = g_swap_ticks * 1000000u / OT_SDL(SDL_GetPerformanceFrequency)();
    } else {
        OT_SDL(SDL_GL_SwapWindow)(window);
    }
    if (g_frame_creates >= kLoadCreates) {
        gl.glFinish();   // a load: the driver catches up now, with the picture shown (kLoadCreates)
    }
    gl.glBindFramebuffer(GL_FRAMEBUFFER, g_framebuffer);
}

int OT_HAL_CALL video_read_back(OtHalImage *image) {
    flush_draws();
    leave_atmosphere();
    if (g_read_back == 0) {
        return 0;
    }
    ao_apply();
    const int32_t width = g_target_width;
    const int32_t height = g_target_height;
    uint32_t *flipped = g_read_back + static_cast<size_t>(width) * height;
    gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, resolved_target());
    gl.glReadPixels(0, 0, width, height, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, g_read_back);
    gl.glBindFramebuffer(GL_READ_FRAMEBUFFER, g_framebuffer);
    for (int32_t y = 0; y < height; ++y) {
        memcpy(flipped + static_cast<size_t>(y) * width, g_read_back + static_cast<size_t>(height - 1 - y) * width,
            static_cast<size_t>(width) * 4u);
    }
    image->width = width;
    image->height = height;
    image->pitch = width * 4;
    image->format = OT_HAL_PIXEL_ARGB8888;
    image->pixels = flipped;
    return 1;
}

} // namespace

// The frame as the window shows it, for a screenshot: the present's own pass (the CRT scanlines, the curved screen, the dither) run once more over the frame
// in the render target, with no swap, and the shown rectangle read back at the window's resolution. 0 when none of those looks is on (read_back is the
// picture then), when there is no window or no frame yet.
extern "C" int ot_hal_sdl_video_gl_capture_shown(OtHalImage *image) {
    if (g_read_back == 0 || (g_options.present_filter != OT_HAL_SDL_PRESENT_CRT && g_options.crt_curve == 0 && g_options.psx_dither == 0)) {
        return 0;
    }
    g_capturing = true;
    video_present();
    g_capturing = false;
    if (g_shown_pixels == 0 || g_shown_width <= 0 || g_shown_height <= 0) {
        return 0;
    }
    image->width = g_shown_width;
    image->height = g_shown_height;
    image->pitch = g_shown_width * 4;
    image->format = OT_HAL_PIXEL_ARGB8888;
    image->pixels = g_shown_pixels;
    return 1;
}

extern "C" const OtHalVideoBackend ot_hal_sdl_video_gl = {
    "sdl-gl33",
    video_init,
    video_shutdown,
    video_set_mode,
    video_enumerate_modes,
    video_texture_create,
    video_texture_update,
    video_texture_destroy,
    video_palette_create,
    video_palette_update,
    video_palette_destroy,
    video_begin_frame,
    video_clear,
    video_set_viewport,
    video_set_scissor,
    video_draw,
    video_draw_sprite,
    video_present,
    video_read_back,
};

// The grade of the scene about to be drawn (video.h, OtHalAtmosphere): the first call builds the atmosphere program, which only draws that carry
// OT_HAL_DRAW_ATMOSPHERE use. Never called, the backend is what it was.
extern "C" void ot_hal_sdl_video_gl_atmosphere(const OtHalAtmosphere *look) {
    flush_draws();   // the queued draws are of the scene before
    leave_atmosphere();
    if (look == 0 || !build_atmosphere_program()) {
        return;
    }
    g_atmo_look = *look;
    ++g_atmo_scene_serial;   // a new camera and lamp lists: sent again at the next draw that uses them
    g_atmo_scene_serial = g_atmo_scene_serial == ~0u ? 0u : g_atmo_scene_serial;
    g_atmo_look_valid = true;
    g_atmo_look_dirty = true;
    if (look->level != g_sky_level) {
        g_sky_level = look->level;
        for (int bin = 0; bin < kSkyBins; ++bin) {
            g_sky_band[bin * 2] = 10.0f;      // not seen: lowest above highest
            g_sky_band[bin * 2 + 1] = -10.0f;
        }
    }
    if (!g_lit_watch) {
        g_lamps_shown = 0;
        return;
    }
    // the lamps of this level (a new level forgets the last one's), and the nearest few to the camera for this scene
    if (look->level != g_lamp_level) {
        g_lamp_level = look->level;
        g_lamp_count = 0;
    }
    g_lamps_shown = 0;
    if (look->lit[3] <= 0.0f || look->projection[0] <= 0.0f) {
        return;
    }
    float taken[kLampsShown];
    int chosen[kLampsShown];
    for (int slot = 0; slot < kLampsShown; ++slot) {
        float best = 1e30f;
        int pick = -1;
        for (int lamp = 0; lamp < g_lamp_count; ++lamp) {
            const float dx = g_lamps[lamp].pos[0] - look->view_pos[0], dy = g_lamps[lamp].pos[1] - look->view_pos[1], dz = g_lamps[lamp].pos[2] - look->view_pos[2];
            const float d = dx * dx + dy * dy + dz * dz;
            bool used = false;
            for (int before = 0; before < slot; ++before) {
                used = used || chosen[before] == lamp;
            }
            if (!used && d < best) {
                best = d;
                pick = lamp;
            }
        }
        if (pick < 0) {
            break;
        }
        chosen[slot] = pick;
        taken[slot] = best;
        g_lamp_pos[slot * 4 + 0] = g_lamps[pick].pos[0];
        g_lamp_pos[slot * 4 + 1] = g_lamps[pick].pos[1];
        g_lamp_pos[slot * 4 + 2] = g_lamps[pick].pos[2];
        g_lamp_pos[slot * 4 + 3] = kLampReach;
        // a lamp's colour: the light the texture's bright texels have, a little saturated up, by the night's strength
        const float strength = 0.4f * look->lit[3];
        const float warm[3] = {1.0f, 0.88f, 0.7f};
        for (int c = 0; c < 3; ++c) {
            g_lamp_col[slot * 4 + c] = (g_lamps[pick].rgb[c] * 0.7f + 0.27f) * warm[c] * strength;   // a third of the way to white: a lit window is not sodium
        }
        g_lamp_col[slot * 4 + 3] = 0.0f;
        ++g_lamps_shown;
    }
    (void)taken;
}

// W6: the level's cover map (video.h, OtHalCover) into a float texture on unit 2 (the heights as they are; 32767 none), read by the atmosphere program with texelFetch. Unit 0
// stays the active one.
extern "C" void ot_hal_sdl_video_gl_cover(const OtHalCover *cover) {
    if (cover == 0 || cover->top == 0 || cover->width <= 0 || cover->height <= 0 || !(cover->cell > 0.0f)) {
        return;
    }
    GLint largest = 0;
    gl.glGetIntegerv(GL_MAX_TEXTURE_SIZE, &largest);
    if (cover->width > largest || cover->height > largest) {
        fprintf(stderr, "video: cover map %dx%d is larger than the textures can be (%d): no wet ground or snow\n", static_cast<int>(cover->width), static_cast<int>(cover->height),
                static_cast<int>(largest));
        return;
    }
    flush_draws();   // the queued draws are of the map before
    const size_t count = static_cast<size_t>(cover->width) * static_cast<size_t>(cover->height);
    float *heights = static_cast<float *>(malloc(count * sizeof(float)));
    if (heights == 0) {
        return;
    }
    for (size_t k = 0; k < count; ++k) {
        heights[k] = static_cast<float>(cover->top[k]);
    }
    if (g_cover_texture == 0) {
        gl.glGenTextures(1, &g_cover_texture);
    }
    gl.glActiveTexture(GL_TEXTURE2);
    gl.glBindTexture(GL_TEXTURE_2D, g_cover_texture);
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gl.glTexImage2D(GL_TEXTURE_2D, 0, GL_R32F, cover->width, cover->height, 0, GL_RED, GL_FLOAT, heights);
    gl.glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.glActiveTexture(GL_TEXTURE0);
    free(heights);
    g_cover_level = cover->level;
    g_cover_at[0] = cover->min_x;
    g_cover_at[1] = cover->min_z;
    g_cover_at[2] = 1.0f / cover->cell;
    g_cover_at[3] = kCoverRoof;
    g_atmo_surface_sent = ~0u;
    printf("video: cover map of level %d, %dx%d cells of %.0f\n", static_cast<int>(cover->level), static_cast<int>(cover->width), static_cast<int>(cover->height), cover->cell);
}

// The list of lit textures is on (weather.md, W4): `overrides` is the text of the player's Config\Atmosphere\lit_textures.txt (`+<key>` or `-<key>` a line, `#` a comment; 0 = no file).
// Called before the first texture is uploaded; never called, no texture is looked at.
extern "C" void ot_hal_sdl_video_gl_lit_textures(const char *overrides) {
    flush_draws();
    g_lit_watch = true;
    g_lit_override_count = 0;
    for (const char *at = overrides; at != 0 && *at != '\0';) {
        while (*at == ' ' || *at == '\t' || *at == '\r' || *at == '\n') {
            ++at;
        }
        if ((*at == '+' || *at == '-') && g_lit_override_count < kMaxLitOverrides) {
            const int8_t sign = *at == '+' ? 1 : -1;
            ++at;
            uint64_t key = 0;
            int digits = 0;
            while ((*at >= '0' && *at <= '9') || (*at >= 'a' && *at <= 'f') || (*at >= 'A' && *at <= 'F')) {
                const int d = *at <= '9' ? *at - '0' : (*at | 0x20) - 'a' + 10;
                key = (key << 4) | static_cast<uint64_t>(d);
                ++digits;
                ++at;
            }
            if (digits == 16) {
                g_lit_override_key[g_lit_override_count] = key;
                g_lit_override_sign[g_lit_override_count] = sign;
                ++g_lit_override_count;
            }
        }
        while (*at != '\0' && *at != '\n') {
            ++at;
        }
    }
}

extern "C" void ot_hal_sdl_video_gl_hints(void) {
    OT_SDL(SDL_GL_SetAttribute)(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    OT_SDL(SDL_GL_SetAttribute)(SDL_GL_CONTEXT_MINOR_VERSION, kContextMinor);
    OT_SDL(SDL_GL_SetAttribute)(SDL_GL_CONTEXT_PROFILE_MASK, kContextProfile);
    OT_SDL(SDL_GL_SetAttribute)(SDL_GL_DOUBLEBUFFER, 1);
}

extern "C" void ot_hal_sdl_video_gl_options(const OtHalSdlVideoOptions *options) {
    flush_draws();   // the queued draws were worked out with the options before
    char pack[sizeof(g_pack_dir)];
    size_t used = 0;
    for (const char *from = options->texture_pack; from != 0 && *from != '\0' && used + 1 < sizeof(pack); ++from) {
        pack[used++] = *from;
    }
    pack[used] = '\0';
    if (strcmp(pack, g_pack_dir) != 0) {
        pack_worker_stop();   // pictures of the folder before
        memcpy(g_pack_dir, pack, sizeof(pack));
        g_pack_scanned = false; // a folder is read at the first upload that could use it
    }
    g_options = *options;
#ifdef OPENTONY_GLES
    g_options.samples = 0;
    g_options.ambient_occlusion = 0;
#endif
    g_options.texture_pack = g_pack_dir;
}

extern "C" void ot_hal_sdl_video_gl_target(int32_t *width, int32_t *height, int32_t *samples) {
    *width = g_target_width != 0 ? g_target_width : g_mode.width;
    *height = g_target_height != 0 ? g_target_height : g_mode.height;
    *samples = g_samples;
}

extern "C" int32_t ot_hal_sdl_video_gl_supersample(void) {
    return g_supersample_used;
}

extern "C" const char *ot_hal_sdl_video_error(void) {
    return g_error;
}

extern "C" const OtHalVideoStats *ot_hal_sdl_video_stats(void) {
    g_stats.shader_us = g_shader_ticks * 1000000u / OT_SDL(SDL_GetPerformanceFrequency)();
    return &g_stats;
}

extern "C" int ot_hal_sdl_video_gl_memory(int32_t *total_mb, int32_t *free_mb, int32_t *evictions, int32_t *evicted_mb) {
    *total_mb = *free_mb = *evictions = *evicted_mb = -1;
    if (g_context == 0 || g_memory_kind == 0) {
        return 0;
    }
    GLint kb[4] = {0, 0, 0, 0};
    if (g_memory_kind == 1) {
        gl.glGetIntegerv(0x9047 /* GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX */, kb);
        *total_mb = kb[0] / 1024;
        gl.glGetIntegerv(0x9049 /* GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX */, kb);
        *free_mb = kb[0] / 1024;
        gl.glGetIntegerv(0x904A /* GPU_MEMORY_INFO_EVICTION_COUNT_NVX */, kb);
        *evictions = kb[0];
        gl.glGetIntegerv(0x904B /* GPU_MEMORY_INFO_EVICTED_MEMORY_NVX */, kb);
        *evicted_mb = kb[0] / 1024;
    } else {
        gl.glGetIntegerv(0x87FC /* TEXTURE_FREE_MEMORY_ATI */, kb);
        *free_mb = kb[0] / 1024;
    }
    gl.glGetError();
    return g_memory_kind;
}

extern "C" int ot_hal_sdl_video_gl_driver_message(char *text, int capacity) {
    if (g_driver_lock == 0 || capacity <= 0) {
        return 0;
    }
    OT_SDL(SDL_LockMutex)(g_driver_lock);
    const int got = g_driver_queued > 0 ? 1 : 0;
    if (got) {
        int used = 0;
        text[0] = '\0';
        append_text(text, &used, capacity, g_driver_queue[0], -1);
        for (int k = 1; k < g_driver_queued; ++k) {
            memcpy(g_driver_queue[k - 1], g_driver_queue[k], kDriverText);
        }
        --g_driver_queued;
    }
    OT_SDL(SDL_UnlockMutex)(g_driver_lock);
    return got;
}
