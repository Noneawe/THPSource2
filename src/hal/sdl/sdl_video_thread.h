#ifndef OPENTONY_HAL_SDL_VIDEO_THREAD_H
#define OPENTONY_HAL_SDL_VIDEO_THREAD_H

/* The SDL GL backend on a thread of its own (Linux; OT_GL_THREAD=1 synchronous, 2 one frame ahead).
 * Until ot_hal_sdl_video_thread_start every entry calls the GL backend directly. */

#include "sdl_video.h"

extern const OtHalVideoBackend ot_hal_sdl_video_threaded;
/* Call on the thread that owns the context, after every init-time GL call. */
void ot_hal_sdl_video_thread_start(int mode);
void ot_hal_sdl_video_thread_atmosphere(const OtHalAtmosphere *look);
void ot_hal_sdl_video_thread_cover(const OtHalCover *cover);
const OtHalVideoStats *ot_hal_sdl_video_thread_stats(void);
int ot_hal_sdl_video_thread_capture_shown(OtHalImage *image);

#endif
