#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Prepares the sandboxed shell of Pokemon Stadium 0 and Pokemon Stadium (shell/sdl/main_sdl.c) for the trilogy:
  * the window opens where the trilogy's menu was, at its size (TRILOGY_WINDOW=x,y,w,h, set by the menu; without it, as before), so the
    three games and the menu share one window size;
  * the sound is played slightly faster or slower to follow the game's pace (no drops or gaps from clock drift), and fades out and in around
    a gap when the game is late (no pops);
    on Windows the log is written unbuffered, so a crash keeps its last lines;
  * the 2D presenter of the Windows program (launcher/src/shell_present_2d.c): when TRILOGY_PRESENT_2D is defined, the window has no OpenGL
    context, the presenter gets the window, and the event loop puts the newest picture on the screen. Those changes are inside
    #ifdef TRILOGY_PRESENT_2D / #ifndef, so the Linux, Android and Switch builds draw exactly as they did.

    shell_trilogy.py <repo>/shell/sdl/main_sdl.c
"""
import sys

EDITS = [
    ('static void on_audio(const void *pcm, unsigned bytes, void *user)\n{\n',
     'static void on_audio(const void *pcm, unsigned bytes, void *user)\n{\n'
     '    {   /* Pokemon Stadium Trilogy: for the log, the longest wait between two pieces of the game\'s sound */\n'
     '        static Uint64 last;\n'
     '        Uint64 now = SDL_GetPerformanceCounter();\n'
     '        if (last) { unsigned us = (unsigned)((now - last) * 1000000u / SDL_GetPerformanceFrequency()); if (us > sLongWaitUs) sLongWaitUs = us; }\n'
     '        last = now;\n'
     '        sFramesIn += bytes / 4u;\n'
     '    }\n'),
    ('            fprintf(stderr, "sdl: audio: %u underruns, %u bytes dropped in total; core memory %llu MiB"\n',
     '            fprintf(stderr, "sdl: audio: in the last 10 s: fewest in hand %u ms, longest wait for the game\'s sound %u ms; frames from the game %u, to the device %u\\n", sLowFill == ~0u ? 0u : sLowFill / 48u, sLongWaitUs / 1000u, sFramesIn, sFramesOut);\n'
     '            sLowFill = ~0u; sLongWaitUs = 0; sFramesIn = sFramesOut = 0;\n'
     '            fprintf(stderr, "sdl: audio: %u underruns, %u bytes dropped in total; core memory %llu MiB"\n'),
    # Windows: its C library has no line buffering (_IOLBF is full buffering there), so the log lost its last lines when the game crashed
    ('    setvbuf(stderr, NULL, _IOLBF, 0);\n',
     '#ifdef _WIN32\n'
     '    setvbuf(stderr, NULL, _IONBF, 0);                            /* Pokemon Stadium Trilogy: every line reaches the log at once, also before a crash */\n'
     '#else\n'
     '    setvbuf(stderr, NULL, _IOLBF, 0);\n'
     '#endif\n'),
    ('#define RING_PRIME 8192u                        /* bytes (about 43 ms) the ring must hold before playing starts, and again after it ran dry */\nstatic int sPrimed;                             /* audio callback only */\n\nstatic void audio_callback(void *user, Uint8 *out, int len)\n{\n    unsigned rd = atomic_load_explicit(&sRingRd, memory_order_relaxed), wr = atomic_load_explicit(&sRingWr, memory_order_acquire);\n    unsigned avail = wr - rd, n, i;\n    (void)user;\n    if (!sPrimed && avail >= RING_PRIME) sPrimed = 1;\n    if (!sPrimed) { memset(out, 0, (size_t)len); return; }                       /* still filling: silence */\n    n = avail < (unsigned)len ? avail : (unsigned)len;\n    for (i = 0; i < n; i++) out[i] = sRing[(rd + i) & (RING_SIZE - 1)];\n    if (n < (unsigned)len) {                                                     /* ran dry: the rest is silence, and playing waits until the ring has filled again */\n        memset(out + n, 0, (size_t)len - n);\n        atomic_fetch_add(&sAudioUnderruns, 1);\n        sPrimed = 0;\n    }\n    atomic_store_explicit(&sRingRd, rd + n, memory_order_release);\n}\n',
     "#define RING_PRIME 8192u                        /* bytes (about 43 ms) the ring must hold before playing starts, and again after it ran dry */\nstatic int sPrimed;                             /* audio callback only */\n/* Pokemon Stadium Trilogy: the game's sound comes at the pace of the game's clock, the device takes 48000 frames a second by its own clock, and\n * the two drift apart. The ring then filled up until new sound had to be dropped, or ran dry, and every drop or gap was a click or a pop (0.7.0\n * on Windows). So the ring is read slightly faster or slower than one frame per frame (up to 1.5 percent when far from the target; the game's\n * sound was measured 0.3 to 0.6 percent slow on Windows, which then costs about 9 cents of pitch),\n * steered towards RING_TARGET frames in hand, with linear interpolation between frames. If it does run dry, the sound fades out over the last\n * frames it has and fades in again when playing resumes, instead of stopping dead. */\n#define RING_TARGET 5760                        /* frames (120 ms) */\n#define RING_START 19200u                       /* bytes (100 ms) in hand before playing starts, and again after it ran dry: the game delivers its sound in pieces of tens of milliseconds, and WASAPI takes 21 ms at a time (0.7.1: an underrun every few seconds with 43 ms) */\n#define RING_FADE 192u                          /* frames (4 ms) */\nstatic unsigned sFadeIn;\nstatic double sFrac;                            /* the read position's fraction of a frame */\nstatic unsigned sLowFill = ~0u, sLongWaitUs, sFramesIn, sFramesOut;    /* for the log: the fewest frames in hand at a callback, the longest time between two pieces of the game's sound */\n\nstatic int16_t ring_sample(unsigned rd, unsigned frame, int ch)\n{\n    unsigned at = rd + frame * 4u + (unsigned)ch * 2u;\n    return (int16_t)(sRing[at & (RING_SIZE - 1)] | (sRing[(at + 1) & (RING_SIZE - 1)] << 8));\n}\n\nstatic void audio_callback(void *user, Uint8 *out, int len)\n{\n    unsigned rd = atomic_load_explicit(&sRingRd, memory_order_relaxed), wr = atomic_load_explicit(&sRingWr, memory_order_acquire);\n    unsigned avail = (wr - rd) / 4u, frames = (unsigned)len / 4u, i, made = 0, used;\n    int16_t *smp = (int16_t *)out;\n    double ratio, pos;\n    (void)user;\n    if (sPrimed && avail < sLowFill) sLowFill = avail;\n    if (!sPrimed && avail * 4u >= RING_START) { sPrimed = 1; sFadeIn = RING_FADE; sFrac = 0; }\n    if (!sPrimed) { memset(out, 0, (size_t)len); return; }                       /* still filling: silence */\n    {\n        double d = ((double)avail - RING_TARGET) / RING_TARGET;\n        if (d > 1) d = 1;\n        if (d < -1) d = -1;\n        ratio = 1.0 + 0.015 * d;\n    }\n    for (pos = sFrac; made < frames; made++, pos += ratio) {\n        unsigned f0 = (unsigned)pos;\n        double t = pos - f0;\n        int ch;\n        if (f0 + 1 >= avail) break;                                              /* ran dry */\n        for (ch = 0; ch < 2; ch++) {\n            double a = ring_sample(rd, f0, ch), b = ring_sample(rd, f0 + 1, ch);\n            smp[2 * made + ch] = (int16_t)(a + (b - a) * t);\n        }\n    }\n    used = (unsigned)pos;\n    sFrac = pos - used;\n    for (i = 0; sFadeIn && i < made; i++, sFadeIn--) {                           /* fading in after a gap */\n        int g = (int)(RING_FADE - sFadeIn);\n        smp[2 * i] = (int16_t)(smp[2 * i] * g / (int)RING_FADE);\n        smp[2 * i + 1] = (int16_t)(smp[2 * i + 1] * g / (int)RING_FADE);\n    }\n    if (made < frames) {                                                         /* ran dry: fade out, the rest is silence, and playing waits until the ring has filled again */\n        unsigned f = made < RING_FADE ? made : RING_FADE;\n        for (i = 0; i < f; i++) {\n            unsigned k = made - f + i;\n            int g = (int)(f - i);\n            smp[2 * k] = (int16_t)(smp[2 * k] * g / (int)(f + 1));\n            smp[2 * k + 1] = (int16_t)(smp[2 * k + 1] * g / (int)(f + 1));\n        }\n        memset(out + made * 4u, 0, (size_t)(frames - made) * 4u);\n        atomic_fetch_add(&sAudioUnderruns, 1);\n        sPrimed = 0;\n        if (used > avail) used = avail;\n    }\n    sFramesOut += frames;\n    atomic_store_explicit(&sRingRd, rd + used * 4u, memory_order_release);\n}\n"),

    ('#include "../core/gpu_gles.h"\n',
     '#include "../core/gpu_gles.h"\n'
     'static int sTrilogyX = SDL_WINDOWPOS_UNDEFINED, sTrilogyY = SDL_WINDOWPOS_UNDEFINED;   /* Pokemon Stadium Trilogy: TRILOGY_WINDOW */\n'
     'static int sTriWinX = -100000, sTriWinY = -100000, sTriWinW = 0, sTriWinH = 0, sTriHavePos = 0;\n'
     'static void trilogy_remember_windowed(SDL_Window *win, int is_full)\n'
     '{\n'
     '    if (!win || is_full) return;\n'
     '    if (SDL_GetWindowFlags(win) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_HIDDEN)) return;\n'
     '    SDL_GetWindowPosition(win, &sTriWinX, &sTriWinY);\n'
     '    SDL_GetWindowSize(win, &sTriWinW, &sTriWinH);\n'
     '    if (sTriWinW >= 320 && sTriWinH >= 240) sTriHavePos = 1;\n'
     '}\n'
     'static void trilogy_save_window_state(int is_full)\n'
     '{\n'
     '#if !defined(__SWITCH__) && !defined(__ANDROID__)\n'
     '    const char *out = getenv("TRILOGY_WINDOW_OUT");\n'
     '    FILE *f;\n'
     '    if (out && out[0]) {\n'
     '        f = fopen(out, "w");\n'
     '        if (f) {\n'
     '            fprintf(f, "%d %d %d %d %d\\n", is_full ? 1 : 0, sTriHavePos ? sTriWinX : -100000, sTriHavePos ? sTriWinY : -100000, sTriWinW, sTriWinH);\n'
     '            fclose(f);\n'
     '        }\n'
     '    }\n'
     '#ifdef _WIN32\n'
     '    {\n'
     '        extern __declspec(dllimport) int __stdcall AllowSetForegroundWindow(unsigned long);\n'
     '        const char *pp = getenv("TRILOGY_PARENT_PID");\n'
     '        if (pp && pp[0]) AllowSetForegroundWindow(strtoul(pp, NULL, 10));\n'
     '    }\n'
     '#endif\n'
     '#else\n'
     '    (void)is_full;\n'
     '#endif\n'
     '}\n'
     '#ifdef TRILOGY_PRESENT_2D\n'
     'void gles_pump(void);                                            /* Pokemon Stadium Trilogy (Windows): shows the newest picture, on this thread */\n'
     '#define TRILOGY_WINDOW_GL\n'
     '#else\n'
     '#define TRILOGY_WINDOW_GL SDL_WINDOW_OPENGL |\n'
     '#endif\n'),
    ('    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);\n',
     '#ifndef TRILOGY_PRESENT_2D\n'
     '    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);\n'),
    ('    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);\n',
     '    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);\n'
     '#endif\n'),
    ('SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN', 'TRILOGY_WINDOW_GL SDL_WINDOW_SHOWN'),
    ('    sWin = SDL_CreateWindow(',
     '    {   /* Pokemon Stadium Trilogy: where the menu\'s window was, at its size, and whether it was full screen */\n'
     '        const char *tw = getenv("TRILOGY_WINDOW");\n'
     '        const char *tf = getenv("TRILOGY_FULLSCREEN");\n'
     '        int a, b, c, d;\n'
     '        if (tw && sscanf(tw, "%d,%d,%d,%d", &a, &b, &c, &d) == 4 && c > 0 && d > 0) {\n'
     '            if (a > -10000 && b > -10000) { sTrilogyX = a; sTrilogyY = b; sTriWinX = a; sTriWinY = b; sTriHavePos = 1; }\n'
     '            win_w = c; win_h = d; sTriWinW = c; sTriWinH = d;\n'
     '        }\n'
     '#if !defined(__SWITCH__) && !defined(__ANDROID__)\n'
     '        if (tf && atoi(tf) != 0) sFullscreen = 1;\n'
     '#else\n'
     '        (void)tf;\n'
     '#endif\n'
     '    }\n'
     '    sWin = SDL_CreateWindow('),
    ('SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, win_w, win_h,', 'sTrilogyX, sTrilogyY, win_w, win_h,'),
    ('    if (!sWin) { fprintf(stderr, "sdl: cannot create the window: %s\\n", SDL_GetError()); return 1; }\n',
     '    if (!sWin) { fprintf(stderr, "sdl: cannot create the window: %s\\n", SDL_GetError()); return 1; }\n'
     '#if !defined(__SWITCH__) && !defined(__ANDROID__)\n'
     '    if (sFullscreen) SDL_SetWindowFullscreen(sWin, SDL_WINDOW_FULLSCREEN_DESKTOP);\n'
     '    else trilogy_remember_windowed(sWin, 0);\n'
     '    SDL_RaiseWindow(sWin);\n'
     '#endif\n'),
    ('                    if (ev.key.keysym.scancode == SDL_SCANCODE_RETURN && (ev.key.keysym.mod & KMOD_ALT)) atomic_store(&sFullscreenReq, !sFullscreen);\n',
     '                    if (ev.key.keysym.scancode == SDL_SCANCODE_F11 || (ev.key.keysym.scancode == SDL_SCANCODE_RETURN && (ev.key.keysym.mod & KMOD_ALT))) atomic_store(&sFullscreenReq, !sFullscreen);\n'),
    ('                case SDL_QUIT: atomic_store(&sQuit, 1); break;\n',
     '                case SDL_QUIT: atomic_store(&sQuit, 1); break;\n'
     '#if !defined(__SWITCH__) && !defined(__ANDROID__)\n'
     '                case SDL_WINDOWEVENT:\n'
     '                    if (ev.window.event == SDL_WINDOWEVENT_MOVED || ev.window.event == SDL_WINDOWEVENT_RESIZED || ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED)\n'
     '                        trilogy_remember_windowed(sWin, sFullscreen);\n'
     '                    break;\n'
     '#endif\n'),
    ('        if (req >= 0 && req != sFullscreen) { sFullscreen = req; SDL_SetWindowFullscreen(sWin, req ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0); }\n',
     '        if (req >= 0 && req != sFullscreen) {\n'
     '            if (req) trilogy_remember_windowed(sWin, 0);\n'
     '            sFullscreen = req;\n'
     '            SDL_SetWindowFullscreen(sWin, req ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);\n'
     '            if (!req && sTriWinW >= 320 && sTriWinH >= 240) {\n'
     '                SDL_SetWindowSize(sWin, sTriWinW, sTriWinH);\n'
     '                if (sTriHavePos) SDL_SetWindowPosition(sWin, sTriWinX, sTriWinY);\n'
     '            }\n'
     '        }\n'),
    ('    SDL_DestroyWindow(sWin);\n',
     '    trilogy_remember_windowed(sWin, sFullscreen);\n'
     '    trilogy_save_window_state(sFullscreen);\n'
     '    SDL_DestroyWindow(sWin);\n'),
    ('    sCtx = SDL_GL_CreateContext(sWin);\n',
     '#ifndef TRILOGY_PRESENT_2D\n'
     '    sCtx = SDL_GL_CreateContext(sWin);\n'),
    ('    SDL_GL_MakeCurrent(sWin, NULL);                              /* the render thread takes the context */\n',
     '    SDL_GL_MakeCurrent(sWin, NULL);                              /* the render thread takes the context */\n'
     '#endif\n'),
    ('    host.window_size = gl_size;\n',
     '    host.window_size = gl_size;\n'
     '#ifdef TRILOGY_PRESENT_2D\n'
     '    host.user = sWin;                                            /* the 2D presenter draws into the window itself */\n'
     '#endif\n'),
    ('        if (SDL_WaitEventTimeout(&ev, 8)) {\n',
     '#ifdef TRILOGY_PRESENT_2D\n'
     '        gles_pump();\n'
     '#endif\n'
     '        if (SDL_WaitEventTimeout(&ev, 8)) {\n'),
    ('    SDL_GL_DeleteContext(sCtx);\n',
     '#ifndef TRILOGY_PRESENT_2D\n'
     '    SDL_GL_DeleteContext(sCtx);\n'
     '#endif\n'),
]


def main():
    path = sys.argv[1]
    text = open(path, encoding="utf-8").read()
    if "TRILOGY_PRESENT_2D" in text:
        print("   main_sdl.c: already prepared for the trilogy")
        return
    for old, new in EDITS:
        if text.count(old) != 1:
            sys.exit("shell_trilogy: %s: expected exactly one '%s'" % (path, old.strip()[:70]))
        text = text.replace(old, new)
    open(path, "w", encoding="utf-8").write(text)
    print("   main_sdl.c: prepared for the trilogy (window, and the 2D presenter for Windows: %d changes)" % len(EDITS))


if __name__ == "__main__":
    main()
