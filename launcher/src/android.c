/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * android.c - what the launcher asks of its Java activity on Android (org.stadiumtrilogy.app.TrilogyActivity), and what
 * the activity tells it back.
 *
 *   starting a game      launchGame(id, args): the game's own activity (each in a process of its own, as in the games'
 *                        own apps) is started for a result; when it ends, nativeGameEnded(restart) arrives here.
 *   the game files       importGameFiles(dest): the system's folder picker; the activity copies the N64 game files and the
 *                        Game Boy games (with their saves) it finds there into `dest` (the app's own roms folder, where the
 *                        launcher and the games read them), then nativeImportDone(count, message).
 *   exporting the saves  exportSaves(src): the shared Game Boy saves and the games' save folders, copied into a folder
 *                        "Pokemon Stadium Trilogy saves" of the folder the player chose (scoped storage keeps the app's own
 *                        files out of the player's reach otherwise).
 */
#ifdef __ANDROID__
#include <jni.h>
#include <stdio.h>
#include <string.h>

#include <SDL.h>

#include "trilogy.h"

static SDL_atomic_t sEnded, sRestart, sImportDone, sImportCount, sTouchMask;
static char sImportMsg[512];
static char sSaveFolderLabel[256];
static SDL_SpinLock sMsgLock;

JNIEXPORT void JNICALL Java_org_stadiumtrilogy_app_TrilogyActivity_nativeSaveFolderChanged(JNIEnv *env, jclass cls, jstring label)
{
    const char *s = label ? (*env)->GetStringUTFChars(env, label, NULL) : NULL;
    (void)cls;
    SDL_AtomicLock(&sMsgLock);
    snprintf(sSaveFolderLabel, sizeof sSaveFolderLabel, "%s", s ? s : "");
    SDL_AtomicUnlock(&sMsgLock);
    if (s) (*env)->ReleaseStringUTFChars(env, label, s);
}

JNIEXPORT void JNICALL Java_org_stadiumtrilogy_app_TrilogyActivity_nativeTouchMask(JNIEnv *env, jclass cls, jint mask)
{
    (void)env; (void)cls;
    SDL_AtomicSet(&sTouchMask, mask);
}

int android_touch_mask(void)
{
    return SDL_AtomicGet(&sTouchMask);
}

JNIEXPORT void JNICALL Java_org_stadiumtrilogy_app_TrilogyActivity_nativeGameEnded(JNIEnv *env, jclass cls, jint restart)
{
    (void)env; (void)cls;
    SDL_AtomicSet(&sRestart, restart ? 1 : 0);
    SDL_AtomicSet(&sEnded, 1);
}

JNIEXPORT void JNICALL Java_org_stadiumtrilogy_app_TrilogyActivity_nativeImportDone(JNIEnv *env, jclass cls, jint count, jstring msg)
{
    const char *s = msg ? (*env)->GetStringUTFChars(env, msg, NULL) : NULL;
    (void)cls;
    SDL_AtomicLock(&sMsgLock);
    snprintf(sImportMsg, sizeof sImportMsg, "%s", s ? s : "");
    SDL_AtomicUnlock(&sMsgLock);
    if (s) (*env)->ReleaseStringUTFChars(env, msg, s);
    SDL_AtomicSet(&sImportCount, count);
    SDL_AtomicSet(&sImportDone, 1);
}

/* Calls a method of the activity: (Ljava/lang/String;)V or (Ljava/lang/String;[Ljava/lang/String;)V. */
static int call_activity(const char *name, const char *sig, const char *s1, const char *const *arr, int n)
{
    JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
    jobject act = (jobject)SDL_AndroidGetActivity();
    jclass cls;
    jmethodID mid;
    jstring js;
    int ok = 0;
    if (!env || !act) return 0;
    cls = (*env)->GetObjectClass(env, act);
    mid = (*env)->GetMethodID(env, cls, name, sig);
    if (mid) {
        js = (*env)->NewStringUTF(env, s1);
        if (arr) {
            jclass scls = (*env)->FindClass(env, "java/lang/String");
            jobjectArray ja = (*env)->NewObjectArray(env, n, scls, NULL);
            int i;
            for (i = 0; i < n; i++) {
                jstring e = (*env)->NewStringUTF(env, arr[i]);
                (*env)->SetObjectArrayElement(env, ja, i, e);
                (*env)->DeleteLocalRef(env, e);
            }
            (*env)->CallVoidMethod(env, act, mid, js, ja);
            (*env)->DeleteLocalRef(env, ja);
            (*env)->DeleteLocalRef(env, scls);
        } else (*env)->CallVoidMethod(env, act, mid, js);
        (*env)->DeleteLocalRef(env, js);
        ok = !(*env)->ExceptionCheck(env);
        if (!ok) (*env)->ExceptionClear(env);
    } else (*env)->ExceptionClear(env);
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, act);
    return ok;
}

int android_start_game(const char *id, const char *const *args, int n)
{
    SDL_AtomicSet(&sEnded, 0);
    SDL_AtomicSet(&sRestart, 0);
    return call_activity("launchGame", "(Ljava/lang/String;[Ljava/lang/String;)V", id, args, n);
}

int android_game_ended(int *restart)
{
    if (!SDL_AtomicGet(&sEnded)) return 0;
    *restart = SDL_AtomicGet(&sRestart);
    SDL_AtomicSet(&sEnded, 0);
    return 1;
}

int android_import_start(const char *dest)
{
    SDL_AtomicSet(&sImportDone, 0);
    return call_activity("importGameFiles", "(Ljava/lang/String;)V", dest, NULL, 0);
}

int android_import_poll(int *count, char *msg, size_t n)
{
    if (!SDL_AtomicGet(&sImportDone)) return 0;
    SDL_AtomicSet(&sImportDone, 0);
    *count = SDL_AtomicGet(&sImportCount);
    SDL_AtomicLock(&sMsgLock);
    snprintf(msg, n, "%s", sImportMsg);
    SDL_AtomicUnlock(&sMsgLock);
    return 1;
}

int android_export_saves(const char *src)
{
    SDL_AtomicSet(&sImportDone, 0);
    return call_activity("exportSaves", "(Ljava/lang/String;)V", src, NULL, 0);
}

int android_select_save_folder(const char *data_root)
{
    SDL_AtomicSet(&sImportDone, 0);
    return call_activity("selectSaveFolder", "(Ljava/lang/String;)V", data_root, NULL, 0);
}

void android_init_save_folder(const char *data_root)
{
    call_activity("setSaveDataRoot", "(Ljava/lang/String;)V", data_root, NULL, 0);
}

void android_save_folder_label(char *out, size_t n)
{
    if (!out || !n) return;
    SDL_AtomicLock(&sMsgLock);
    snprintf(out, n, "%s", sSaveFolderLabel);
    SDL_AtomicUnlock(&sMsgLock);
}
#endif
