// The SDL GL backend on a thread of its own. The game thread records a frame's calls, with copies of everything they point at, into a batch; present hands the
// batch to the GL thread and returns once the batch before it is done, so the game runs at most one frame ahead. Calls that return something (texture and palette
// creation, read-back, mode changes) hand over what is recorded, wait, and run on the GL thread. The recorded calls must never write memory the game reads.

#include "sdl_video_thread.h"
#include "sdl_internal.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

const OtHalVideoBackend &gl = ot_hal_sdl_video_gl;

enum class Op { TextureUpdate, TextureDestroy, PaletteUpdate, PaletteDestroy, BeginFrame, Clear, Viewport, Scissor, Draw, Sprite, Present, Atmosphere, Cover, Call };
constexpr std::size_t kNone = static_cast<std::size_t>(-1);

struct Command {
    Op op;
    uint32_t a = 0, b = 0, c = 0;
    float depth = 0.0f;
    std::size_t first = kNone, second = kNone, third = kNone;   // offsets into the batch's bytes
    const std::function<void()> *call = nullptr;                // Op::Call: the caller waits, so it outlives the call
};

struct Batch {
    std::vector<Command> commands;
    std::vector<uint8_t> bytes;
    std::size_t copy(const void *data, std::size_t size) {
        if (data == nullptr) return kNone;
        const std::size_t at = (bytes.size() + 15u) & ~std::size_t{15};
        bytes.resize(at + size);
        std::memcpy(bytes.data() + at, data, size);
        return at;
    }
    template <class T> const T *at(std::size_t offset) const { return offset == kNone ? nullptr : reinterpret_cast<const T *>(bytes.data() + offset); }
};

struct State {
    int mode = 0;                 // 0 not started, 1 synchronous, 2 one frame ahead
    SDL_Window *window = nullptr;
    SDL_GLContext context = nullptr;
    std::thread thread;
    std::mutex lock;
    std::condition_variable wake, done;
    Batch recording, pending;     // recording: the game thread's; pending: the GL thread's while busy
    bool busy = false, quit = false;
    OtHalVideoStats stats{};      // published after each present, under the lock
    std::unordered_map<OtHalHandle, uint32_t> formats;   // game thread: a texture's row size
    // measurement, under the lock: seconds
    double replay = 0, idle = 0, waited = 0;
    unsigned presents = 0, stalls = 0;
};
State &state() {
    static State *s = new State;   // never destroyed: the process leaves through _Exit or exit while the GL thread may still wait on it
    return *s;
}

double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

void publish_stats(State &s) {
    const OtHalVideoStats copy = *ot_hal_sdl_video_stats();
    std::lock_guard<std::mutex> held(s.lock);
    s.stats = copy;
}

void execute(State &s, const Batch &batch) {
    for (const Command &c : batch.commands) {
        switch (c.op) {
        case Op::TextureUpdate: gl.texture_update(c.a, batch.at<OtHalRect>(c.first), batch.at<void>(c.second), static_cast<int32_t>(c.b)); break;
        case Op::TextureDestroy: gl.texture_destroy(c.a); break;
        case Op::PaletteUpdate: gl.palette_update(c.a, c.b, c.c, batch.at<uint32_t>(c.first)); break;
        case Op::PaletteDestroy: gl.palette_destroy(c.a); break;
        case Op::BeginFrame: gl.begin_frame(); break;
        case Op::Clear: gl.clear(c.a, c.b, c.depth, batch.at<OtHalRect>(c.first)); break;
        case Op::Viewport: gl.set_viewport(batch.at<OtHalRect>(c.first)); break;
        case Op::Scissor: gl.set_scissor(batch.at<OtHalRect>(c.first)); break;
        case Op::Draw: gl.draw(batch.at<OtHalDrawState>(c.first), c.a, batch.at<OtHalVertex>(c.second), c.b); break;
        case Op::Sprite: gl.draw_sprite(batch.at<OtHalDrawState>(c.first), batch.at<OtHalRect>(c.second), batch.at<OtHalRect>(c.third), c.a); break;
        case Op::Present: gl.present(); publish_stats(s); break;
        case Op::Atmosphere: ot_hal_sdl_video_gl_atmosphere(batch.at<OtHalAtmosphere>(c.first)); break;
        case Op::Cover: {
            OtHalCover cover = *batch.at<OtHalCover>(c.first);
            cover.top = batch.at<int16_t>(c.second);
            ot_hal_sdl_video_gl_cover(&cover);
            break;
        }
        case Op::Call: (*c.call)(); break;
        }
    }
}

void run_thread() {
    State &s = state();
    if (!OT_SDL(SDL_GL_MakeCurrent)(s.window, s.context)) std::fprintf(stderr, "glthread: %s\n", OT_SDL(SDL_GetError)());
    std::unique_lock<std::mutex> held(s.lock);
    for (;;) {
        const double from = now();
        s.wake.wait(held, [&] { return s.busy || s.quit; });
        if (!s.busy) break;
        const double start = now();
        s.idle += start - from;
        held.unlock();
        execute(s, s.pending);
        held.lock();
        s.replay += now() - start;
        s.busy = false;
        s.done.notify_all();
    }
    OT_SDL(SDL_GL_MakeCurrent)(s.window, nullptr);
}

// Hands the recorded batch to the GL thread, after the one before it is done; `wait`: returns when this one is done too.
void submit(bool wait) {
    State &s = state();
    std::unique_lock<std::mutex> held(s.lock);
    const double from = now();
    s.done.wait(held, [&] { return !s.busy; });
    if (!s.recording.commands.empty()) {
        std::swap(s.recording, s.pending);
        s.recording.commands.clear();
        s.recording.bytes.clear();
        s.busy = true;
        s.wake.notify_one();
        if (wait) s.done.wait(held, [&] { return !s.busy; });
    }
    s.waited += now() - from;
}

void push(const Command &command) {
    State &s = state();
    s.recording.commands.push_back(command);
    if (s.mode == 1) submit(true);
    else if (s.recording.bytes.size() > (8u << 20)) submit(false);   // a long load without a present
}

// On the GL thread, after everything recorded so far; returns when done.
void run(const std::function<void()> &call) {
    Command c{Op::Call};
    c.call = &call;
    state().recording.commands.push_back(c);
    submit(true);
}

bool direct() { return state().mode == 0; }

void stop() {
    State &s = state();
    if (direct()) return;
    submit(true);
    {
        std::lock_guard<std::mutex> held(s.lock);
        s.quit = true;
        s.wake.notify_one();
    }
    s.thread.join();
    s.quit = false;
    s.mode = 0;
    OT_SDL(SDL_GL_MakeCurrent)(s.window, s.context);
}

int OT_HAL_CALL t_init(const OtHalVideoMode *mode) { return gl.init(mode); }
void OT_HAL_CALL t_shutdown() {
    stop();
    gl.shutdown();
}
int OT_HAL_CALL t_set_mode(const OtHalVideoMode *mode) {
    if (direct()) return gl.set_mode(mode);
    int result = 0;
    run([&] { result = gl.set_mode(mode); });
    return result;
}
uint32_t OT_HAL_CALL t_enumerate_modes(OtHalVideoMode *modes, uint32_t capacity) { return gl.enumerate_modes(modes, capacity); }   // no GL: the display's list
OtHalHandle OT_HAL_CALL t_texture_create(const OtHalTextureDesc *desc) {
    State &s = state();
    OtHalHandle handle = OT_HAL_INVALID_HANDLE;
    if (direct()) handle = gl.texture_create(desc);
    else {
        ++s.stalls;
        run([&] { handle = gl.texture_create(desc); });
    }
    if (handle != OT_HAL_INVALID_HANDLE) s.formats[handle] = desc->format;
    return handle;
}
void OT_HAL_CALL t_texture_update(OtHalHandle texture, const OtHalRect *area, const void *pixels, int32_t pitch) {
    if (direct()) return gl.texture_update(texture, area, pixels, pitch);
    State &s = state();
    const auto format = s.formats.find(texture);
    if (format == s.formats.end() || area == nullptr || pixels == nullptr || area->w <= 0 || area->h <= 0) return;
    std::size_t row = static_cast<std::size_t>(area->w);
    switch (format->second) {
    case OT_HAL_PIXEL_INDEX8: break;
    case OT_HAL_PIXEL_INDEX4: row = (row + 1) / 2; break;
    case OT_HAL_PIXEL_ARGB8888: row *= 4; break;
    default: row *= 2; break;
    }
    if (pitch < 0) return run([&] { gl.texture_update(texture, area, pixels, pitch); });
    Command c{Op::TextureUpdate};
    c.a = texture;
    c.b = static_cast<uint32_t>(pitch);
    c.first = s.recording.copy(area, sizeof *area);
    c.second = s.recording.copy(pixels, static_cast<std::size_t>(area->h - 1) * static_cast<std::size_t>(pitch) + row);
    push(c);
}
void OT_HAL_CALL t_texture_destroy(OtHalHandle texture) {
    if (direct()) return gl.texture_destroy(texture);
    Command c{Op::TextureDestroy};
    c.a = texture;
    push(c);
}
OtHalHandle OT_HAL_CALL t_palette_create(uint32_t count) {
    if (direct()) return gl.palette_create(count);
    OtHalHandle handle = OT_HAL_INVALID_HANDLE;
    ++state().stalls;
    run([&] { handle = gl.palette_create(count); });
    return handle;
}
void OT_HAL_CALL t_palette_update(OtHalHandle palette, uint32_t first, uint32_t count, const uint32_t *colors) {
    if (direct()) return gl.palette_update(palette, first, count, colors);
    if (colors == nullptr || first >= 256u) return;
    Command c{Op::PaletteUpdate};
    c.a = palette;
    c.b = first;
    c.c = count < 256u - first ? count : 256u - first;
    c.first = state().recording.copy(colors, c.c * sizeof *colors);
    push(c);
}
void OT_HAL_CALL t_palette_destroy(OtHalHandle palette) {
    if (direct()) return gl.palette_destroy(palette);
    Command c{Op::PaletteDestroy};
    c.a = palette;
    push(c);
}
void OT_HAL_CALL t_begin_frame() {
    if (direct()) return gl.begin_frame();
    push(Command{Op::BeginFrame});
}
void OT_HAL_CALL t_clear(uint32_t flags, uint32_t color, float depth, const OtHalRect *area) {
    if (direct()) return gl.clear(flags, color, depth, area);
    Command c{Op::Clear};
    c.a = flags;
    c.b = color;
    c.depth = depth;
    c.first = state().recording.copy(area, sizeof *area);
    push(c);
}
void rectangle(Op op, const OtHalRect *area) {
    Command c{op};
    c.first = state().recording.copy(area, sizeof *area);
    push(c);
}
void OT_HAL_CALL t_set_viewport(const OtHalRect *area) {
    if (direct()) return gl.set_viewport(area);
    rectangle(Op::Viewport, area);
}
void OT_HAL_CALL t_set_scissor(const OtHalRect *area) {
    if (direct()) return gl.set_scissor(area);
    rectangle(Op::Scissor, area);
}
void OT_HAL_CALL t_draw(const OtHalDrawState *draw_state, uint32_t topology, const OtHalVertex *vertices, uint32_t count) {
    if (direct()) return gl.draw(draw_state, topology, vertices, count);
    if (draw_state == nullptr || vertices == nullptr || count == 0) return;
    State &s = state();
    Command c{Op::Draw};
    c.a = topology;
    c.b = count;
    c.first = s.recording.copy(draw_state, sizeof *draw_state);
    c.second = s.recording.copy(vertices, count * sizeof *vertices);
    push(c);
}
void OT_HAL_CALL t_draw_sprite(const OtHalDrawState *draw_state, const OtHalRect *source, const OtHalRect *target, uint32_t color) {
    if (direct()) return gl.draw_sprite(draw_state, source, target, color);
    if (draw_state == nullptr) return;
    State &s = state();
    Command c{Op::Sprite};
    c.a = color;
    c.first = s.recording.copy(draw_state, sizeof *draw_state);
    c.second = s.recording.copy(source, sizeof *source);
    c.third = s.recording.copy(target, sizeof *target);
    push(c);
}
void OT_HAL_CALL t_present() {
    if (direct()) return gl.present();
    State &s = state();
    push(Command{Op::Present});
    if (s.mode == 2) submit(false);
    std::lock_guard<std::mutex> held(s.lock);
    if (++s.presents == 120) {
        std::printf("glthread: per present %.2f ms GL thread busy, %.2f ms idle, %.2f ms game thread waited; %u creates in 120\n", s.replay * 1000.0 / 120,
                    s.idle * 1000.0 / 120, s.waited * 1000.0 / 120, s.stalls);
        s.replay = s.idle = s.waited = 0;
        s.presents = s.stalls = 0;
    }
}
int OT_HAL_CALL t_read_back(OtHalImage *image) {
    if (direct()) return gl.read_back(image);
    int result = 0;
    run([&] { result = gl.read_back(image); });
    return result;
}

}  // namespace

const OtHalVideoBackend ot_hal_sdl_video_threaded = {
    "sdl-gl-threaded", t_init,          t_shutdown,       t_set_mode,    t_enumerate_modes, t_texture_create, t_texture_update,
    t_texture_destroy, t_palette_create, t_palette_update, t_palette_destroy, t_begin_frame, t_clear,          t_set_viewport,
    t_set_scissor,     t_draw,           t_draw_sprite,    t_present,     t_read_back,
};

void ot_hal_sdl_video_thread_start(int mode) {
    State &s = state();
    s.window = ot_hal_sdl_window_get();
    s.context = OT_SDL(SDL_GL_GetCurrentContext)();
    if (!direct() || (mode != 1 && mode != 2) || s.window == nullptr || s.context == nullptr) return;
    s.stats = *ot_hal_sdl_video_stats();
    OT_SDL(SDL_GL_MakeCurrent)(s.window, nullptr);
    s.mode = mode;
    s.thread = std::thread(run_thread);
    std::printf("glthread: on, %s\n", mode == 1 ? "synchronous" : "one frame ahead");
}

void ot_hal_sdl_video_thread_atmosphere(const OtHalAtmosphere *look) {
    if (direct()) return ot_hal_sdl_video_gl_atmosphere(look);
    Command c{Op::Atmosphere};
    c.first = state().recording.copy(look, sizeof *look);
    push(c);
}

void ot_hal_sdl_video_thread_cover(const OtHalCover *cover) {
    if (direct() || cover == nullptr || cover->top == nullptr || cover->width <= 0 || cover->height <= 0) return ot_hal_sdl_video_gl_cover(cover);
    State &s = state();
    Command c{Op::Cover};
    c.first = s.recording.copy(cover, sizeof *cover);
    c.second = s.recording.copy(cover->top, static_cast<std::size_t>(cover->width) * static_cast<std::size_t>(cover->height) * sizeof *cover->top);
    push(c);
}

const OtHalVideoStats *ot_hal_sdl_video_thread_stats(void) {
    if (direct()) return ot_hal_sdl_video_stats();
    static OtHalVideoStats copy;   // the game thread's
    std::lock_guard<std::mutex> held(state().lock);
    copy = state().stats;
    return &copy;
}

int ot_hal_sdl_video_thread_capture_shown(OtHalImage *image) {
    if (direct()) return ot_hal_sdl_video_gl_capture_shown(image);
    int result = 0;
    run([&] { result = ot_hal_sdl_video_gl_capture_shown(image); });
    return result;
}

