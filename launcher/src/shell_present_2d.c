/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * shell_present_2d.c - shows the pictures of Pokemon Stadium 0 and Pokemon Stadium with SDL's 2D renderer (Direct3D on Windows), in place of
 * the shell's OpenGL ES renderer (shell/core/gpu_gles.c), for the trilogy's Windows program.
 *
 * Why: the games' own Windows builds draw with their software renderer and hand each finished picture to the window (StretchDIBits); the
 * sandboxed shell was written for the Switch and Android, where it draws with OpenGL ES. On Windows that meant the graphics driver's OpenGL ES,
 * which on the tester's AMD laptop lagged badly (shader builds, picture uploads) and drew lines across Stadium 0's menu. With this file the
 * shell does what the native builds do: the game's software renderer draws (no GPU back end is installed, so rdp.c renders into game memory,
 * exactly as with the headless front), and the finished RGB pictures are shown here. No OpenGL is used at all.
 *
 * It implements the gles_* functions main_sdl.c calls (gpu_gles.h). The renderer belongs to the main thread: gles_present (any thread) keeps the
 * newest picture and wakes the event loop, which calls gles_pump() (main_sdl.c, TRILOGY_PRESENT_2D) to put it on the screen.
 */
#include <SDL.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gpu_gles.h"

void gles_pump(void);

static SDL_Window *sWin;
static SDL_Renderer *sRen;
static SDL_Texture *sTex, *sBackTex;
static int sTexW, sTexH, sOutW, sOutH, sStretch, sFilter, sTexFilter = -1;
static pthread_mutex_t sMu = PTHREAD_MUTEX_INITIALIZER;
static unsigned char *sBuf, *sBackdrop;
static size_t sBufCap;
static unsigned sW, sH, sSeq, sShownSeq, sBdW, sBdH, sBdSeq, sBdShownSeq;
static atomic_int sWakePending;
static Uint32 sWakeEvent = (Uint32)-1;
static unsigned long long sPeriodShown, sPeriodNs, sTotalShown;
static char sName[64] = "none";

static unsigned long long now_ns(void) { return (unsigned long long)SDL_GetPerformanceCounter() * 1000000000ULL / SDL_GetPerformanceFrequency(); }

int gles_start(const GlesHost *host)
{
    SDL_RendererInfo info;
    sWin = (SDL_Window *)host->user;
    if (!sWin) return -1;
    sRen = SDL_CreateRenderer(sWin, -1, SDL_RENDERER_ACCELERATED);
    if (!sRen) {
        fprintf(stderr, "present2d: no accelerated 2D renderer (%s): drawing with SDL's software renderer\n", SDL_GetError());
        sRen = SDL_CreateRenderer(sWin, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!sRen) { fprintf(stderr, "present2d: no 2D renderer: %s\n", SDL_GetError()); return -1; }
    if (SDL_GetRendererInfo(sRen, &info) == 0 && info.name) snprintf(sName, sizeof sName, "%s", info.name);
    sWakeEvent = SDL_RegisterEvents(1);
    SDL_SetRenderDrawColor(sRen, 0, 0, 0, 255);
    SDL_RenderClear(sRen);
    SDL_RenderPresent(sRen);
    fprintf(stderr, "present2d: the game draws with its software renderer; pictures are shown with SDL's %s renderer\n", sName);
    return 0;
}

void gles_stop(void)
{
    if (sTex) SDL_DestroyTexture(sTex);
    if (sBackTex) SDL_DestroyTexture(sBackTex);
    if (sRen) SDL_DestroyRenderer(sRen);
    sTex = sBackTex = NULL;
    sRen = NULL;
}

void gles_quiesce(void) { }
void gles_graphics_go(void) { }
void gles_set_stretch(int on) { sStretch = on ? 1 : 0; sOutW = -1; }
int gles_filter(void) { return sFilter; }
void gles_set_filter(int mode) { sFilter = mode < 0 || mode > 2 ? 0 : mode; sOutW = -1; }
int gles_cycle_filter(void) { gles_set_filter((sFilter + 1) % 3); return sFilter; }
void gles_stats(GlesStats *out) { memset(out, 0, sizeof *out); }
uint64_t gles_pictures_shown(void) { return 0; }      /* (only pictures shown straight from a GPU surface count here; main_sdl counts the uploaded ones) */

static void wake(void)
{
    SDL_Event e;
    if (sWakeEvent == (Uint32)-1 || atomic_exchange(&sWakePending, 1)) return;
    SDL_zero(e);
    e.type = sWakeEvent;
    SDL_PushEvent(&e);
}

void gles_present(const unsigned char *rgb, unsigned w, unsigned h)
{
    size_t n = (size_t)w * h * 3;
    if (!rgb || !w || !h) return;
    pthread_mutex_lock(&sMu);
    if (n > sBufCap) {
        unsigned char *b = (unsigned char *)realloc(sBuf, n);
        if (!b) { pthread_mutex_unlock(&sMu); return; }
        sBuf = b;
        sBufCap = n;
    }
    memcpy(sBuf, rgb, n);
    sW = w; sH = h;
    sSeq++;
    pthread_mutex_unlock(&sMu);
    wake();
}

void gles_set_backdrop(const unsigned char *rgb, unsigned w, unsigned h)
{
    size_t n = (size_t)w * h * 3;
    unsigned char *b;
    if (!rgb || !w || !h || !(b = (unsigned char *)malloc(n))) return;
    memcpy(b, rgb, n);
    pthread_mutex_lock(&sMu);
    free(sBackdrop);
    sBackdrop = b; sBdW = w; sBdH = h; sBdSeq++;
    pthread_mutex_unlock(&sMu);
    wake();
}

/* The game's stop message: a message box (the OpenGL start-up picture with its own lettering is not here). */
void gles_show_notice(const char *heading, const char *line1, const char *line2)
{
    char text[400];
    snprintf(text, sizeof text, "%s\n%s", line1 ? line1 : "", line2 ? line2 : "");
    fprintf(stderr, "present2d: notice: %s / %s\n", heading ? heading : "", text);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, heading ? heading : "Pokemon Stadium Trilogy", text, sWin);
}

/* Main thread: shows the newest picture (or the same one again after the window changed size). */
void gles_pump(void)
{
    int ow = 0, oh = 0, fresh = 0, have;
    unsigned long long t0;
    if (!sRen) return;
    atomic_store(&sWakePending, 0);
    SDL_GetRendererOutputSize(sRen, &ow, &oh);
    pthread_mutex_lock(&sMu);
    if (sSeq != sShownSeq && sBuf) {
        if (!sTex || sTexW != (int)sW || sTexH != (int)sH) {
            if (sTex) SDL_DestroyTexture(sTex);
            sTex = SDL_CreateTexture(sRen, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING, (int)sW, (int)sH);
            sTexW = (int)sW; sTexH = (int)sH; sTexFilter = -1;
        }
        if (sTex) SDL_UpdateTexture(sTex, NULL, sBuf, (int)sW * 3);
        sShownSeq = sSeq;
        fresh = 1;
    }
    if (sBdSeq != sBdShownSeq && sBackdrop) {
        if (sBackTex) SDL_DestroyTexture(sBackTex);
        sBackTex = SDL_CreateTexture(sRen, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STATIC, (int)sBdW, (int)sBdH);
        if (sBackTex) SDL_UpdateTexture(sBackTex, NULL, sBackdrop, (int)sBdW * 3);
        sBdShownSeq = sBdSeq;
        fresh = 1;
    }
    pthread_mutex_unlock(&sMu);
    if (!fresh && ow == sOutW && oh == sOutH) return;
    sOutW = ow; sOutH = oh;
    t0 = now_ns();
    SDL_SetRenderDrawColor(sRen, 0, 0, 0, 255);
    SDL_RenderClear(sRen);
    have = sTex != NULL && sShownSeq != 0;
    if (have) {
        SDL_Rect d;
        if (sTexFilter != sFilter) { SDL_SetTextureScaleMode(sTex, sFilter == 1 ? SDL_ScaleModeNearest : SDL_ScaleModeLinear); sTexFilter = sFilter; }
        if (sStretch) { d.x = 0; d.y = 0; d.w = ow; d.h = oh; }
        else {                                                     /* the console's picture is 4:3 whatever its size in pixels */
            if ((long long)ow * 3 > (long long)oh * 4) { d.h = oh; d.w = oh * 4 / 3; }
            else { d.w = ow; d.h = ow * 3 / 4; }
            d.x = (ow - d.w) / 2; d.y = (oh - d.h) / 2;
        }
        SDL_RenderCopy(sRen, sTex, NULL, &d);
    } else if (sBackTex) {                                         /* before the first picture: the menu wallpaper, as the start-up picture had */
        int x, y;
        for (y = 0; y < oh; y += (int)sBdH)
            for (x = 0; x < ow; x += (int)sBdW) { SDL_Rect d = { x, y, (int)sBdW, (int)sBdH }; SDL_RenderCopy(sRen, sBackTex, NULL, &d); }
    }
    if (have && fresh) {                                           /* development: TRILOGY_PRESENT_SHOT=<folder> keeps every 30th picture shown (BMP) */
        static const char *dir = (const char *)-1;
        if (dir == (const char *)-1) dir = getenv("TRILOGY_PRESENT_SHOT");
        if (dir && sTotalShown % 30 == 0) {
            SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, ow, oh, 24, SDL_PIXELFORMAT_RGB24);
            if (s && SDL_RenderReadPixels(sRen, NULL, SDL_PIXELFORMAT_RGB24, s->pixels, s->pitch) == 0) {
                char p[1024];
                snprintf(p, sizeof p, "%s/present_%05llu.bmp", dir, sTotalShown / 30);
                SDL_SaveBMP(s, p);
            }
            if (s) SDL_FreeSurface(s);
        }
    }
    SDL_RenderPresent(sRen);
    if (have && fresh) { sPeriodShown++; sTotalShown++; }
    sPeriodNs += now_ns() - t0;
}

void gles_period_stats(char *buf, size_t n)
{
    snprintf(buf, n, "present2d (%s): %llu pictures shown, %.1f ms showing them", sName, sPeriodShown, sPeriodNs / 1e6);
    sPeriodShown = 0;
    sPeriodNs = 0;
}

void gles_describe(char *buf, size_t n) { snprintf(buf, n, "2D presenter (%s): %llu pictures shown", sName, sTotalShown); }
