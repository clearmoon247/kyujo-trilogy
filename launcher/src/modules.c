/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * modules.c - the games built into this program. Each game is one module (tools/make_module.py): its whole code, with every name private
 * except its entry point. The build defines TRILOGY_WITH_<GAME> for each module it links in.
 *
 * Pokemon Stadium (USA) supports all three revisions (first release, Rev 1, Rev 2) in one binary via TRILOGY_WITH_KYUJO,
 * TRILOGY_WITH_KYUJO_REV1 and TRILOGY_WITH_KYUJO_REV2; the launcher selects the module matching the player's cartridge at runtime.
 */
#include <stddef.h>
#include "trilogy.h"

#ifdef __ANDROID__
#include <jni.h>
#endif

#ifdef TRILOGY_WITH_KYUJO0
int trilogy_kyujo0_main(int argc, char **argv);
#endif
#ifdef TRILOGY_WITH_KYUJO
int trilogy_kyujo_main(int argc, char **argv);
#ifdef __ANDROID__
void trilogy_kyujo_jni_touch(JNIEnv *env, jclass cls, jint mask, jint lx, jint ly);
void trilogy_kyujo_jni_active(JNIEnv *env, jclass cls, jboolean on);
void trilogy_kyujo_jni_gbpicked(JNIEnv *env, jclass cls, jint port, jint kind, jstring path, jstring msg, jstring detail);
#endif
#endif
#ifdef TRILOGY_WITH_KYUJO_REV1
int trilogy_kyujo_rev1_main(int argc, char **argv);
#ifdef __ANDROID__
void trilogy_kyujo_rev1_jni_touch(JNIEnv *env, jclass cls, jint mask, jint lx, jint ly);
void trilogy_kyujo_rev1_jni_active(JNIEnv *env, jclass cls, jboolean on);
void trilogy_kyujo_rev1_jni_gbpicked(JNIEnv *env, jclass cls, jint port, jint kind, jstring path, jstring msg, jstring detail);
#endif
#endif
#ifdef TRILOGY_WITH_KYUJO_REV2
int trilogy_kyujo_rev2_main(int argc, char **argv);
#ifdef __ANDROID__
void trilogy_kyujo_rev2_jni_touch(JNIEnv *env, jclass cls, jint mask, jint lx, jint ly);
void trilogy_kyujo_rev2_jni_active(JNIEnv *env, jclass cls, jboolean on);
void trilogy_kyujo_rev2_jni_gbpicked(JNIEnv *env, jclass cls, jint port, jint kind, jstring path, jstring msg, jstring detail);
#endif
#endif
#ifdef TRILOGY_WITH_KYUJO2
#ifdef _WIN32
/* Kyujo2's Windows entry is WinMain, which reads the command line itself (a game session's command line is the game's usual one: the trilogy
 * names the game in TRILOGY_GAME, not in the arguments). */
#include <windows.h>
int WINAPI trilogy_kyujo2_winmain(HINSTANCE, HINSTANCE, LPSTR, int);
static int trilogy_kyujo2_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    return trilogy_kyujo2_winmain(GetModuleHandleW(NULL), NULL, GetCommandLineA(), SW_SHOWNORMAL);
}
#else
int trilogy_kyujo2_main(int argc, char **argv);
#endif
#endif

#ifdef __ANDROID__
static volatile int sActiveKyujoRev;

void trilogy_set_kyujo_rev(int rev) { sActiveKyujoRev = rev; }

JNIEXPORT void JNICALL Java_org_kyujo_app_TouchOverlay_nativeTouch(JNIEnv *env, jclass cls, jint mask, jint lx, jint ly)
{
#ifdef TRILOGY_WITH_KYUJO
    trilogy_kyujo_jni_touch(env, cls, mask, lx, ly);
#endif
#ifdef TRILOGY_WITH_KYUJO_REV1
    trilogy_kyujo_rev1_jni_touch(env, cls, mask, lx, ly);
#endif
#ifdef TRILOGY_WITH_KYUJO_REV2
    trilogy_kyujo_rev2_jni_touch(env, cls, mask, lx, ly);
#endif
}

JNIEXPORT void JNICALL Java_org_kyujo_app_TouchOverlay_nativeActive(JNIEnv *env, jclass cls, jboolean on)
{
#ifdef TRILOGY_WITH_KYUJO
    trilogy_kyujo_jni_active(env, cls, on);
#endif
#ifdef TRILOGY_WITH_KYUJO_REV1
    trilogy_kyujo_rev1_jni_active(env, cls, on);
#endif
#ifdef TRILOGY_WITH_KYUJO_REV2
    trilogy_kyujo_rev2_jni_active(env, cls, on);
#endif
}

JNIEXPORT void JNICALL Java_org_kyujo_app_GameActivity_nativeGbPicked(JNIEnv *env, jclass cls, jint port, jint kind, jstring path, jstring msg, jstring detail)
{
    switch (sActiveKyujoRev) {
#ifdef TRILOGY_WITH_KYUJO_REV1
    case 1: trilogy_kyujo_rev1_jni_gbpicked(env, cls, port, kind, path, msg, detail); return;
#endif
#ifdef TRILOGY_WITH_KYUJO_REV2
    case 2: trilogy_kyujo_rev2_jni_gbpicked(env, cls, port, kind, path, msg, detail); return;
#endif
    default:
#ifdef TRILOGY_WITH_KYUJO
        trilogy_kyujo_jni_gbpicked(env, cls, port, kind, path, msg, detail);
#elif defined(TRILOGY_WITH_KYUJO_REV1)
        trilogy_kyujo_rev1_jni_gbpicked(env, cls, port, kind, path, msg, detail);
#elif defined(TRILOGY_WITH_KYUJO_REV2)
        trilogy_kyujo_rev2_jni_gbpicked(env, cls, port, kind, path, msg, detail);
#endif
        return;
    }
}
#endif

TrilogyMain trilogy_kyujo_module(int rev)
{
    switch (rev) {
#ifdef TRILOGY_WITH_KYUJO
    case 0: return trilogy_kyujo_main;
#endif
#ifdef TRILOGY_WITH_KYUJO_REV1
    case 1: return trilogy_kyujo_rev1_main;
#endif
#ifdef TRILOGY_WITH_KYUJO_REV2
    case 2: return trilogy_kyujo_rev2_main;
#endif
    default: return NULL;
    }
}

TrilogyMain trilogy_module(int game)
{
    switch (game) {
#ifdef TRILOGY_WITH_KYUJO0
    case GAME_KYUJO0: return trilogy_kyujo0_main;
#endif
    case GAME_KYUJO:
#ifdef TRILOGY_WITH_KYUJO
        return trilogy_kyujo_main;
#elif defined(TRILOGY_WITH_KYUJO_REV1)
        return trilogy_kyujo_rev1_main;
#elif defined(TRILOGY_WITH_KYUJO_REV2)
        return trilogy_kyujo_rev2_main;
#else
        return NULL;
#endif
#ifdef TRILOGY_WITH_KYUJO2
    case GAME_KYUJO2: return trilogy_kyujo2_main;
#endif
    default: return NULL;
    }
}
