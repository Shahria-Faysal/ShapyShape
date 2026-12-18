/*
 * src/renderer/preview.c
 *
 * Real-time preview window and image saving, built on the SDL2 C API.
 *
 * How the window shows our pixels:
 *   SDL_Window    the OS window
 *   SDL_Renderer  SDL's drawing context for that window
 *   SDL_Texture   an image that lives in SDL's renderer; every frame we upload
 *                 our framebuffer into it ("streaming" texture) and copy it
 *                 to the window.
 */

/* We provide our own main() (in main.c), so tell SDL not to rename it to
 * SDL_main. Must come before SDL.h. SDL_SetMainReady() is called below. */
#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <stdio.h>
#include <string.h>

#include "playback.h"
#include "preview.h"
#include "scene.h"

static void report_sdl_error(const char *what)
{
    fprintf(stderr, "motionc: %s: %s\n", what, SDL_GetError());
}

/* Shrink a window that would be bigger than the screen, keeping proportions.
 * (The picture itself is not changed; SDL scales it to the window.) */
static void choose_window_size(int canvas_w, int canvas_h, int *window_w, int *window_h)
{
    *window_w = canvas_w;
    *window_h = canvas_h;

    SDL_Rect usable;
    if (SDL_GetDisplayUsableBounds(0, &usable) != 0 || usable.w <= 0 || usable.h <= 0) {
        return;     /* unknown screen size: use the canvas size */
    }
    double fit_w = usable.w * 0.9 / canvas_w;    /* 90% leaves room for the title bar */
    double fit_h = usable.h * 0.9 / canvas_h;
    double fit   = fit_w < fit_h ? fit_w : fit_h;
    if (fit < 1.0) {
        *window_w = (int)(canvas_w * fit) > 0 ? (int)(canvas_w * fit) : 1;
        *window_h = (int)(canvas_h * fit) > 0 ? (int)(canvas_h * fit) : 1;
    }
}

/* Clear the window (the gray shows as bars when the window's proportions
 * differ from the canvas), copy the picture, and show it. */
static void present(SDL_Renderer *renderer, SDL_Texture *texture)
{
    SDL_SetRenderDrawColor(renderer, 40, 40, 40, 255);
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, texture, NULL, NULL);
    SDL_RenderPresent(renderer);
}

/* The window title doubles as the playback display (no text rendering needed). */
static void update_title(SDL_Window *window, const char *name, const Playback *playback,
                         char *last_title, size_t size)
{
    const char *status = playback->state == PLAYBACK_PLAYING  ? "playing"
                       : playback->state == PLAYBACK_PAUSED   ? "paused (Space)"
                                                              : "finished (Space or R to replay)";
    char title[320];
    snprintf(title, sizeof title, "%s - %s %.1fs / %.1fs", name, status, playback->time,
             playback->duration);
    if (strcmp(title, last_title) != 0) {       /* only call SDL when the text changed */
        SDL_SetWindowTitle(window, title);
        snprintf(last_title, size, "%s", title);
    }
}

bool preview_play(const IrProgram *program, const char *title, const PreviewOptions *options)
{
    Scene        *scene    = NULL;
    Framebuffer  *frame    = NULL;
    SDL_Window   *window   = NULL;
    SDL_Renderer *renderer = NULL;
    SDL_Texture  *texture  = NULL;
    bool          ok       = false;
    bool          sdl_up   = false;

    /* Runtime objects first: they need no SDL, so failures here are simple. */
    scene = scene_create(program);
    frame = framebuffer_create(program->canvas.width, program->canvas.height);
    if (scene == NULL || frame == NULL) {
        fprintf(stderr, "motionc: out of memory (canvas too large?)\n");
        goto cleanup;
    }

    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        report_sdl_error("cannot start SDL");
        goto cleanup;
    }
    sdl_up = true;

    int window_w, window_h;
    choose_window_size(frame->width, frame->height, &window_w, &window_h);

    window = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              window_w, window_h, SDL_WINDOW_RESIZABLE);
    if (window == NULL) {
        report_sdl_error("cannot create the window");
        goto cleanup;
    }

    /* Ask for vsync (frames are shown in step with the monitor, which keeps
     * motion smooth and the CPU idle). If that is not available, fall back to
     * a plain renderer and pace the loop ourselves with SDL_Delay below. */
    renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_PRESENTVSYNC);
    if (renderer == NULL) {
        renderer = SDL_CreateRenderer(window, -1, 0);
    }
    if (renderer == NULL) {
        report_sdl_error("cannot create the renderer");
        goto cleanup;
    }
    SDL_RendererInfo info;
    bool vsync = SDL_GetRendererInfo(renderer, &info) == 0 &&
                 (info.flags & SDL_RENDERER_PRESENTVSYNC) != 0;

    /* Draw in canvas coordinates; SDL scales to the window and adds bars. */
    SDL_RenderSetLogicalSize(renderer, frame->width, frame->height);

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");   /* smooth when scaled */
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
                                frame->width, frame->height);
    if (texture == NULL) {
        report_sdl_error("cannot create the texture");
        goto cleanup;
    }

    /* ---- composition timer ------------------------------------------------
     * SDL_GetPerformanceCounter() is SDL's high-resolution clock; dividing a
     * difference of two readings by SDL_GetPerformanceFrequency() gives real
     * seconds. */
    Playback pb;
    playback_init(&pb, program->canvas.duration, options->loop);

    const double  frequency  = (double)SDL_GetPerformanceFrequency();
    const Uint64  start      = SDL_GetPerformanceCounter();
    Uint64        last       = start;
    unsigned long frames     = 0;
    char          last_title[320] = "";
    bool          running    = true;
    ok = true;

    while (running) {
        /* 1. Events. While playing we only peek (never wait), because the next
         *    frame is due. While paused or finished nothing changes, so we
         *    sleep in SDL_WaitEventTimeout and wake up for any event. */
        SDL_Event event;
        bool      have = pb.state == PLAYBACK_PLAYING ? SDL_PollEvent(&event)
                                                      : SDL_WaitEventTimeout(&event, 50);
        while (have) {
            switch (event.type) {
            case SDL_QUIT:                    /* window close button */
                running = false;
                break;
            case SDL_KEYDOWN:
                if (event.key.keysym.sym == SDLK_ESCAPE || event.key.keysym.sym == SDLK_q) {
                    running = false;
                } else if (event.key.keysym.sym == SDLK_SPACE && !event.key.repeat) {
                    playback_toggle_pause(&pb);
                } else if (event.key.keysym.sym == SDLK_r && !event.key.repeat) {
                    playback_restart(&pb);
                }
                break;
            default:
                break;
            }
            have = SDL_PollEvent(&event);
        }
        if (!running) {
            break;
        }

        /* 2. Elapsed real time since the previous frame. This is measured
         *    even while paused, so that resuming does not jump ahead. */
        Uint64 now = SDL_GetPerformanceCounter();
        double dt  = (double)(now - last) / frequency;
        last       = now;

        /* 3-5. Timer -> runtime -> renderer. No SDL in any of these calls. */
        playback_advance(&pb, dt);
        scene_evaluate(scene, pb.time);
        renderer_draw_scene(frame, program, scene->states);

        /* 6. Show the frame. */
        if (SDL_UpdateTexture(texture, NULL, frame->pixels, frame->width * 4) != 0) {
            report_sdl_error("cannot upload the frame");
            ok = false;
            break;
        }
        present(renderer, texture);
        update_title(window, title, &pb, last_title, sizeof last_title);
        frames++;

        if (options->auto_close && pb.completions >= 1) {
            running = false;
        }
        if (!vsync && pb.state == PLAYBACK_PLAYING) {
            SDL_Delay(1);                     /* do not spin at 100% CPU */
        }
    }

    if (ok) {
        double seconds = (double)(SDL_GetPerformanceCounter() - start) / frequency;
        printf("Preview ran %.2fs: %lu frames (%.1f fps average)\n", seconds, frames,
               seconds > 0 ? frames / seconds : 0.0);
    }

cleanup:
    /* Release in the reverse order of creation. The SDL_Destroy* and free
     * functions accept NULL, so this is safe after a partial failure. */
    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    if (sdl_up) {
        SDL_Quit();
    }
    framebuffer_destroy(frame);
    scene_destroy(scene);
    return ok;
}

bool preview_save_bmp(const Framebuffer *framebuffer, const char *path)
{
    /* Wrap our pixels in an SDL surface (no copy), convert to 24-bit RGB
     * (the most widely readable BMP form), and let SDL write the file. */
    SDL_Surface *rgba = SDL_CreateRGBSurfaceWithFormatFrom(
        framebuffer->pixels, framebuffer->width, framebuffer->height, 32,
        framebuffer->width * 4, SDL_PIXELFORMAT_RGBA32);
    if (rgba == NULL) {
        report_sdl_error("cannot wrap the picture");
        return false;
    }
    SDL_Surface *rgb = SDL_ConvertSurfaceFormat(rgba, SDL_PIXELFORMAT_RGB24, 0);
    SDL_FreeSurface(rgba);
    if (rgb == NULL) {
        report_sdl_error("cannot convert the picture");
        return false;
    }

    bool saved = SDL_SaveBMP(rgb, path) == 0;
    if (!saved) {
        report_sdl_error("cannot save the BMP file");
    }
    SDL_FreeSurface(rgb);
    return saved;
}
