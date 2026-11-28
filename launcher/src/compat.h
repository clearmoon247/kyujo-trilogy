/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * compat.h - the few SDL facilities the launcher's logic uses (threads, an atomic counter, a millisecond clock), on
 * the Nintendo Switch without SDL.
 *
 * On the Switch the launcher does not use SDL's window: SDL's Switch port draws through the Mesa graphics driver, and
 * homebrew programs share one process (the loader's); a game started after a program that has used that driver can
 * find it in a state it cannot use (Kyujo docs/switch-android-plan.md, sections 16-19). So the launcher draws in
 * software to the screen's frame buffer, like the Homebrew Menu, and a game started from it starts as it would from
 * the Homebrew Menu. Everywhere else this header is just SDL.
 */
#ifndef TRILOGY_COMPAT_H
#define TRILOGY_COMPAT_H

#ifndef __SWITCH__
#include <SDL.h>
#else
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <switch.h>

typedef uint8_t Uint8;
typedef uint16_t Uint16;
typedef uint32_t Uint32;
typedef struct { atomic_int value; } SDL_atomic_t;
static inline int SDL_AtomicGet(SDL_atomic_t *a) { return atomic_load(&a->value); }
static inline void SDL_AtomicSet(SDL_atomic_t *a, int v) { atomic_store(&a->value, v); }
static inline int SDL_AtomicAdd(SDL_atomic_t *a, int v) { return atomic_fetch_add(&a->value, v); }

typedef struct SDL_Thread { pthread_t t; int (*fn)(void *); void *data; } SDL_Thread;
static void *compat_thread_main(void *p) { SDL_Thread *t = (SDL_Thread *)p; t->fn(t->data); return NULL; }
static inline SDL_Thread *SDL_CreateThread(int (*fn)(void *), const char *name, void *data)
{
    SDL_Thread *t = (SDL_Thread *)calloc(1, sizeof *t);
    pthread_attr_t attr;
    (void)name;
    if (!t) return NULL;
    t->fn = fn; t->data = data;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 512 * 1024);
    if (pthread_create(&t->t, &attr, compat_thread_main, t) != 0) { free(t); t = NULL; }
    pthread_attr_destroy(&attr);
    return t;
}
static inline void SDL_WaitThread(SDL_Thread *t, int *status) { (void)status; if (t) { pthread_join(t->t, NULL); free(t); } }
static inline Uint32 SDL_GetTicks(void) { return (Uint32)(armTicksToNs(armGetSystemTick()) / 1000000ULL); }
#endif

#endif
