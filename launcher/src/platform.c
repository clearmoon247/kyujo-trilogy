/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * platform.c - what differs between the systems: folders, listing them, starting a game session and waiting for it,
 * and the system's own folder dialog. Windows uses the wide-character API throughout (paths are UTF-8 everywhere
 * else in the launcher); Linux uses POSIX calls.
 */
#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "trilogy.h"

#ifdef _WIN32
#define COBJMACROS
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#else
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#if defined(__linux__) && !defined(__ANDROID__)
#include <sys/prctl.h>
#endif
#ifdef __SWITCH__
#include <switch.h>
#endif
#include <sys/wait.h>
#include <unistd.h>
#endif

const char *plat_sep(void)
{
#ifdef _WIN32
    return "\\";
#else
    return "/";
#endif
}

void path_join(char *out, size_t n, const char *a, const char *b)
{
    size_t la = strlen(a);
    if (!la) { snprintf(out, n, "%s", b); return; }
    if (a[la - 1] == '/' || a[la - 1] == '\\') snprintf(out, n, "%s%s", a, b);
    else snprintf(out, n, "%s%s%s", a, plat_sep(), b);
}

const char *path_base(const char *p)
{
    const char *s = strrchr(p, '/'), *b = strrchr(p, '\\');
    if (b && (!s || b > s)) s = b;
    return s ? s + 1 : p;
}

void path_parent(const char *p, char *out, size_t n)
{
    char tmp[TRI_PATH];
    char *s, *b;
    size_t len;
    snprintf(tmp, sizeof tmp, "%s", p);
    len = strlen(tmp);
    while (len > 1 && (tmp[len - 1] == '/' || tmp[len - 1] == '\\')) tmp[--len] = 0;
#ifdef _WIN32
    if (len <= 3 && len >= 2 && tmp[1] == ':') { out[0] = 0; return; }   /* "C:\" -> the list of drives */
#endif
    s = strrchr(tmp, '/'); b = strrchr(tmp, '\\');
    if (b && (!s || b > s)) s = b;
    if (!s) { snprintf(out, n, "%s", tmp); return; }
    if (s == tmp) s[1] = 0;                                    /* "/home" -> "/" */
#ifdef _WIN32
    else if (s == tmp + 2 && tmp[1] == ':') s[1] = 0;          /* "C:\Users" -> "C:\" */
#endif
    else *s = 0;
    snprintf(out, n, "%s", tmp);
}

#ifdef _WIN32
/* ================================================= Windows ======================================================= */
static wchar_t *wide(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w = (wchar_t *)malloc(sizeof(wchar_t) * (n > 0 ? n : 1));
    if (!w) return NULL;
    if (n <= 0) { w[0] = 0; return w; }
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}
static void narrow(const wchar_t *w, char *out, size_t n)
{
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)n, NULL, NULL)) out[0] = 0;
}

const char *plat_self_exe(void)
{
    static char exe[TRI_PATH];
    wchar_t w[TRI_PATH];
    DWORD n;
    if (exe[0]) return exe;
    n = GetModuleFileNameW(NULL, w, TRI_PATH);
    if (n == 0 || n >= TRI_PATH) return "";
    narrow(w, exe, sizeof exe);
    return exe;
}

const char *plat_exe_dir(void)
{
    static char dir[TRI_PATH];
    wchar_t w[TRI_PATH];
    DWORD n;
    if (dir[0]) return dir;
    n = GetModuleFileNameW(NULL, w, TRI_PATH);
    if (n == 0 || n >= TRI_PATH) { strcpy(dir, "."); return dir; }
    narrow(w, dir, sizeof dir);
    path_parent(dir, dir, sizeof dir);
    return dir;
}

int plat_is_dir(const char *p)
{
    wchar_t *w = wide(p);
    DWORD a = w ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES;
    free(w);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
int plat_is_file(const char *p)
{
    wchar_t *w = wide(p);
    DWORD a = w ? GetFileAttributesW(w) : INVALID_FILE_ATTRIBUTES;
    free(w);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
int plat_mkdirs(const char *p)
{
    wchar_t *w = wide(p);
    int r = w ? SHCreateDirectoryExW(NULL, w, NULL) : -1;
    free(w);
    return r == ERROR_SUCCESS || r == ERROR_ALREADY_EXISTS || r == ERROR_FILE_EXISTS;
}

static int cmp_entry(const void *a, const void *b)
{
    const DirEntry *x = (const DirEntry *)a, *y = (const DirEntry *)b;
    if (x->is_dir != y->is_dir) return y->is_dir - x->is_dir;
    return _stricmp(x->name, y->name);
}

int plat_list_dir(const char *dir, DirEntry *out, int max)
{
    char pat[TRI_PATH];
    wchar_t *w;
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int n = 0;
    if (!dir[0]) {                                             /* the drives */
        DWORD mask = GetLogicalDrives();
        int d;
        for (d = 0; d < 26 && n < max; d++)
            if (mask & (1u << d)) { snprintf(out[n].name, sizeof out[n].name, "%c:\\", 'A' + d); out[n].is_dir = 1; out[n].size = 0; n++; }
        return n;
    }
    path_join(pat, sizeof pat, dir, "*");
    w = wide(pat);
    if (!w) return -1;
    h = FindFirstFileW(w, &fd);
    free(w);
    if (h == INVALID_HANDLE_VALUE) return -1;
    do {
        if (fd.cFileName[0] == L'.' ) continue;                /* ".", ".." and hidden dot folders */
        if (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        if (n >= max) break;
        narrow(fd.cFileName, out[n].name, sizeof out[n].name);
        out[n].is_dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        out[n].size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        n++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    qsort(out, (size_t)n, sizeof *out, cmp_entry);
    return n;
}

void plat_home_dirs(char out[][TRI_PATH], int *n, int max)
{
    static const KNOWNFOLDERID *ids[] = { &FOLDERID_Downloads, &FOLDERID_Desktop, &FOLDERID_Documents, &FOLDERID_Profile };
    size_t i;
    *n = 0;
    for (i = 0; i < sizeof ids / sizeof ids[0] && *n < max; i++) {
        PWSTR w = NULL;
        if (SUCCEEDED(SHGetKnownFolderPath(ids[i], 0, NULL, &w)) && w) {
            narrow(w, out[*n], TRI_PATH);
            if (out[*n][0]) (*n)++;
        }
        CoTaskMemFree(w);
    }
}

/* A game is started inside a job object, and counts as running while any process is left in the job: the games restart
 * themselves on Windows by starting a new copy and exiting (Kyujo host_restart, Kyujo2 windows_menu_restart), and
 * the new copy belongs to the same job. Without it the launcher would come back while the restarted game runs. */
struct Child { HANDLE process, job; DWORD pid; int have_code; DWORD code; };

static void append_quoted(wchar_t *cmd, size_t cap, const wchar_t *arg)
{
    /* The rules CommandLineToArgvW reads back: backslashes are literal except before a quote. */
    size_t len = wcslen(cmd);
    const wchar_t *p;
    if (len && len + 1 < cap) cmd[len++] = L' ';
    if (len + 1 < cap) cmd[len++] = L'"';
    for (p = arg; *p; p++) {
        size_t bs = 0;
        while (*p == L'\\') { bs++; p++; }
        if (!*p) { while (bs-- && len + 2 < cap) { cmd[len++] = L'\\'; cmd[len++] = L'\\'; } break; }
        if (*p == L'"') { bs = bs * 2 + 1; }
        while (bs-- && len + 1 < cap) cmd[len++] = L'\\';
        if (len + 1 < cap) cmd[len++] = *p;
    }
    if (len + 1 < cap) cmd[len++] = L'"';
    cmd[len] = 0;
}

Child *plat_spawn(const char *const *argv, const char *const *env_add, const char *workdir, const char *log_path, char *why, size_t why_n)
{
    static wchar_t cmd[32768];
    STARTUPINFOW si;
    (void)log_path;                                           /* the Windows programs write their own log files */
    PROCESS_INFORMATION pi;
    wchar_t *exe, *wd;
    Child *c;
    int i;
    cmd[0] = 0;
    for (i = 0; argv[i]; i++) { wchar_t *a = wide(argv[i]); if (a) { append_quoted(cmd, 32768, a); free(a); } }
    for (i = 0; env_add && env_add[i]; i++) {
        const char *eq = strchr(env_add[i], '=');
        char name[128];
        wchar_t *wn, *wv;
        if (!eq || eq - env_add[i] >= (int)sizeof name) continue;
        memcpy(name, env_add[i], (size_t)(eq - env_add[i])); name[eq - env_add[i]] = 0;
        wn = wide(name); wv = wide(eq + 1);
        if (wn && wv) SetEnvironmentVariableW(wn, wv);         /* the child inherits the launcher's environment */
        free(wn); free(wv);
    }
    memset(&si, 0, sizeof si); si.cb = sizeof si;
    exe = wide(argv[0]); wd = workdir ? wide(workdir) : NULL;
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, wd, &si, &pi)) {
        snprintf(why, why_n, "Windows could not start %s (error %lu).", path_base(argv[0]), (unsigned long)GetLastError());
        free(exe); free(wd);
        return NULL;
    }
    free(exe); free(wd);
    c = (Child *)calloc(1, sizeof *c);
    if (!c) { ResumeThread(pi.hThread); CloseHandle(pi.hThread); CloseHandle(pi.hProcess); return NULL; }
    c->process = pi.hProcess;
    c->pid = pi.dwProcessId;
    c->job = CreateJobObjectW(NULL, NULL);
    if (c->job && !AssignProcessToJobObject(c->job, pi.hProcess)) { CloseHandle(c->job); c->job = NULL; }   /* then only the process itself is watched */
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    AllowSetForegroundWindow(pi.dwProcessId);
    return c;
}

int plat_child_done(Child *c, int *exit_code)
{
    if (!c->have_code) {
        if (WaitForSingleObject(c->process, 0) != WAIT_OBJECT_0) return 0;
        GetExitCodeProcess(c->process, &c->code);
        c->have_code = 1;
    }
    if (c->job) {
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info;
        if (QueryInformationJobObject(c->job, JobObjectBasicAccountingInformation, &info, sizeof info, NULL) && info.ActiveProcesses > 0)
            return 0;                                          /* a restarted copy of the game is still running */
        CloseHandle(c->job);
    }
    CloseHandle(c->process);
    *exit_code = (int)c->code;
    free(c);
    return 1;
}

typedef struct { DWORD pid; HWND found; } FindChildWin;
static BOOL CALLBACK find_child_win_cb(HWND hwnd, LPARAM lp)
{
    FindChildWin *fc = (FindChildWin *)lp;
    DWORD wpid = 0;
    if (!IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER)) return TRUE;
    GetWindowThreadProcessId(hwnd, &wpid);
    if (wpid == fc->pid) { fc->found = hwnd; return FALSE; }
    return TRUE;
}

int plat_child_window_ready(Child *c)
{
    FindChildWin fc;
    if (!c) return 1;
    if (WaitForSingleObject(c->process, 0) == WAIT_OBJECT_0) return 1;
    fc.pid = c->pid;
    fc.found = NULL;
    EnumWindows(find_child_win_cb, (LPARAM)&fc);
    if (!fc.found) return 0;
    AllowSetForegroundWindow(c->pid);
    BringWindowToTop(fc.found);
    SetForegroundWindow(fc.found);
    return 1;
}

unsigned long plat_current_pid(void)
{
    return (unsigned long)GetCurrentProcessId();
}

void plat_focus_process_window(void)
{
    FindChildWin fc;
    HWND fg;
    DWORD fg_tid = 0, my_tid = GetCurrentThreadId();
    fc.pid = GetCurrentProcessId();
    fc.found = NULL;
    EnumWindows(find_child_win_cb, (LPARAM)&fc);
    if (!fc.found) return;
    if (IsIconic(fc.found)) ShowWindow(fc.found, SW_RESTORE);
    fg = GetForegroundWindow();
    if (fg && fg != fc.found) fg_tid = GetWindowThreadProcessId(fg, NULL);
    if (fg_tid && fg_tid != my_tid) AttachThreadInput(fg_tid, my_tid, TRUE);
    BringWindowToTop(fc.found);
    SetForegroundWindow(fc.found);
    SetActiveWindow(fc.found);
    if (fg_tid && fg_tid != my_tid) AttachThreadInput(fg_tid, my_tid, FALSE);
}

void plat_child_stop(Child *c)
{
    (void)c;            /* the game is left to close itself (forcing it could lose a save being written) */
}

int plat_pick_folder(char *out, size_t n)
{
    IFileOpenDialog *dlg = NULL;
    IShellItem *item = NULL;
    PWSTR path = NULL;
    DWORD opts;
    int ok = 0;
    HRESULT init = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&dlg))) goto done;
    if (SUCCEEDED(IFileOpenDialog_GetOptions(dlg, &opts))) IFileOpenDialog_SetOptions(dlg, opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    IFileOpenDialog_SetTitle(dlg, L"Choose the folder that holds your game files");
    if (FAILED(IFileOpenDialog_Show(dlg, GetActiveWindow()))) goto done;
    if (FAILED(IFileOpenDialog_GetResult(dlg, &item))) goto done;
    if (FAILED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &path))) goto done;
    narrow(path, out, n);
    ok = out[0] != 0;
done:
    if (path) CoTaskMemFree(path);
    if (item) IShellItem_Release(item);
    if (dlg) IFileOpenDialog_Release(dlg);
    if (SUCCEEDED(init)) CoUninitialize();
    return ok;
}

void plat_open_folder(const char *dir)
{
    wchar_t *w = wide(dir);
    if (w) ShellExecuteW(NULL, L"open", w, NULL, NULL, SW_SHOWNORMAL);
    free(w);
}

#else
/* ================================================== POSIX ======================================================== */
#ifdef __SWITCH__
static char sSelf[TRI_PATH] = "sdmc:/switch/kyujo_trilogy/KyujoTrilogy.nro";
void switch_set_self(const char *argv0)
{
    if (!argv0 || !argv0[0]) return;
    if (!strncmp(argv0, "sdmc:/", 6)) snprintf(sSelf, sizeof sSelf, "%s", argv0);
    else if (argv0[0] == '/') snprintf(sSelf, sizeof sSelf, "sdmc:%s", argv0);
}
const char *switch_self(void) { return sSelf; }
#endif
const char *plat_self_exe(void)
{
    static char exe[TRI_PATH];
#ifdef __SWITCH__
    return sSelf;
#else
    ssize_t n;
    if (exe[0]) return exe;
    n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n <= 0) return "";
    exe[n] = 0;
    return exe;
#endif
}

#ifdef __ANDROID__
static char sLibDir[TRI_PATH];
void android_set_libdir(const char *dir) { snprintf(sLibDir, sizeof sLibDir, "%s", dir); }
const char *android_libdir(void) { return sLibDir; }
#endif

const char *plat_exe_dir(void)
{
    static char dir[TRI_PATH];
    ssize_t n;
    if (dir[0]) return dir;
#ifdef __SWITCH__
    path_parent(sSelf, dir, sizeof dir);
    return dir;
#endif
    n = readlink("/proc/self/exe", dir, sizeof dir - 1);
    if (n <= 0) { strcpy(dir, "."); return dir; }
    dir[n] = 0;
    path_parent(dir, dir, sizeof dir);
    return dir;
}

int plat_is_dir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }
int plat_is_file(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISREG(st.st_mode); }

int plat_mkdirs(const char *p)
{
    char tmp[TRI_PATH];
    char *s;
    snprintf(tmp, sizeof tmp, "%s", p);
    for (s = tmp + 1; *s; s++)
        if (*s == '/') { *s = 0; mkdir(tmp, 0755); *s = '/'; }
    return mkdir(tmp, 0755) == 0 || errno == EEXIST;
}

static int cmp_entry(const void *a, const void *b)
{
    const DirEntry *x = (const DirEntry *)a, *y = (const DirEntry *)b;
    if (x->is_dir != y->is_dir) return y->is_dir - x->is_dir;
    return strcasecmp(x->name, y->name);
}

int plat_list_dir(const char *dir, DirEntry *out, int max)
{
    DIR *d = opendir(dir[0] ? dir : "/");
    struct dirent *e;
    int n = 0;
    if (!d) return -1;
    while ((e = readdir(d)) != NULL && n < max) {
        char full[TRI_PATH];
        struct stat st;
        if (e->d_name[0] == '.') continue;
        path_join(full, sizeof full, dir[0] ? dir : "/", e->d_name);
        if (stat(full, &st) != 0) continue;
        if (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) continue;
        snprintf(out[n].name, sizeof out[n].name, "%s", e->d_name);
        out[n].is_dir = S_ISDIR(st.st_mode);
        out[n].size = (uint64_t)st.st_size;
        n++;
    }
    closedir(d);
    qsort(out, (size_t)n, sizeof *out, cmp_entry);
    return n;
}

void plat_home_dirs(char out[][TRI_PATH], int *n, int max)
{
#if defined(__SWITCH__)
    /* the usual places on the SD card: the games' own folders (a player who used them before keeps the files there) */
    static const char *dirs[] = { "sdmc:/roms", "sdmc:/switch/kyujo", "sdmc:/switch/kyujo0", "sdmc:/switch/Kyujo2", "sdmc:/" };
    size_t i;
    *n = 0;
    for (i = 0; i < sizeof dirs / sizeof dirs[0] && *n < max; i++) if (plat_is_dir(dirs[i])) snprintf(out[(*n)++], TRI_PATH, "%s", dirs[i]);
#elif defined(__ANDROID__)
    (void)out; (void)max;
    *n = 0;                                                     /* the files come in through the system's folder picker */
#else
    static const char *subs[] = { "Downloads", "Desktop", "Documents", "ROMs", "roms", "Games", "" };
    const char *home = getenv("HOME");
    size_t i;
    *n = 0;
    if (!home || !home[0]) return;
    for (i = 0; i < sizeof subs / sizeof subs[0] && *n < max; i++) {
        char p[TRI_PATH];
        if (subs[i][0]) path_join(p, sizeof p, home, subs[i]); else snprintf(p, sizeof p, "%s", home);
        if (plat_is_dir(p)) snprintf(out[(*n)++], TRI_PATH, "%s", p);
    }
#endif
}

/* A game runs in a process group of its own, and counts as running while that group has any process: Kyujo and
 * Kyujo0 restart themselves by starting a new copy and exiting (host_restart), and the copy stays in the group. The
 * launcher is a "child subreaper", so such a copy becomes its child when the old one ends, and is collected here. */
struct Child { pid_t pid; int have_code, code; };

#if defined(__SWITCH__) || defined(__ANDROID__)
/* ---- Switch: the game's .nro is loaded when the launcher has ended (libnx envSetNextLoad), and the file below makes the game load
 * the launcher again when it ends ("Return to Stadium Selection"; patches/kyujo-switch-return.patch and the others). Android: the game's own activity. ---- */
Child *plat_spawn(const char *const *argv, const char *const *env_add, const char *workdir, const char *log_path, char *why, size_t why_n)
{
    Child *c;
    (void)env_add; (void)workdir; (void)log_path;
#ifdef __SWITCH__
    {
        static char cmd[4096];
        char marker[TRI_PATH];
        FILE *f;
        int i;
        size_t len = 0;
        if (!plat_is_file(argv[0])) { snprintf(why, why_n, "%s is missing.", argv[0]); return NULL; }
        cmd[0] = 0;
        for (i = 0; argv[i]; i++) len += (size_t)snprintf(cmd + len, len < sizeof cmd ? sizeof cmd - len : 0, "%s\"%s\"", i ? " " : "", argv[i]);
        if (len >= sizeof cmd) { snprintf(why, why_n, "the paths are too long"); return NULL; }
        path_join(marker, sizeof marker, plat_exe_dir(), "return-to-menu.txt");
        f = fopen(marker, "w");
        if (f) { fprintf(f, "%s\n", sSelf); fclose(f); }
        if (R_FAILED(envSetNextLoad(argv[0], cmd))) { snprintf(why, why_n, "the Homebrew loader cannot start other programs (start the trilogy from the Homebrew Menu)"); return NULL; }
    }
#else
    {
        const char *id = argv[0];
        int n = 0;
        if (!strncmp(id, "android:", 8)) id += 8;
        while (argv[1 + n]) n++;
        if (!android_start_game(id, argv + 1, n)) { snprintf(why, why_n, "the game's screen could not be opened"); return NULL; }
    }
#endif
    c = (Child *)calloc(1, sizeof *c);
    return c;
}

int plat_child_done(Child *c, int *exit_code)
{
#ifdef __ANDROID__
    int restart = 0;
    if (!android_game_ended(&restart)) return 0;
    *exit_code = restart ? 75 : 0;                             /* 75: the game asked to be started again (Kyujo2's Restart on Android) */
    free(c);
    return 1;
#else
    (void)c; (void)exit_code;
    return 0;                                                   /* the Switch launcher ends right after starting a game */
#endif
}

int plat_child_window_ready(Child *c) { (void)c; return 1; }
unsigned long plat_current_pid(void) { return 0; }
void plat_focus_process_window(void) {}
void plat_child_stop(Child *c) { (void)c; }
int plat_pick_folder(char *out, size_t n) { (void)out; (void)n; return 0; }
void plat_open_folder(const char *dir) { (void)dir; }
#else

static void reap(Child *c)
{
    int st = 0;
    pid_t r;
    while ((r = waitpid(-1, &st, WNOHANG)) > 0) {
        if (c && r == c->pid) {
            c->have_code = 1;
            c->code = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
        }
    }
}

Child *plat_spawn(const char *const *argv, const char *const *env_add, const char *workdir, const char *log_path, char *why, size_t why_n)
{
    int pipefd[2], err = 0;
    pid_t pid;
    Child *c;
    if (access(argv[0], X_OK) != 0) {
        snprintf(why, why_n, "%s is missing or cannot be run.", argv[0]);
        return NULL;
    }
    if (pipe(pipefd) != 0) { snprintf(why, why_n, "cannot start a program (pipe)"); return NULL; }
#ifdef __linux__
    {
        static int subreaper;
        if (!subreaper) { prctl(PR_SET_CHILD_SUBREAPER, 1, 0, 0, 0); subreaper = 1; }
    }
#endif
    pid = fork();
    if (pid < 0) { close(pipefd[0]); close(pipefd[1]); snprintf(why, why_n, "cannot start a program (fork)"); return NULL; }
    if (pid == 0) {
        int i;
        setpgid(0, 0);
        close(pipefd[0]);
        fcntl(pipefd[1], F_SETFD, FD_CLOEXEC);
        for (i = 0; env_add && env_add[i]; i++) putenv((char *)env_add[i]);
        if (workdir && chdir(workdir) != 0) {}
        if (log_path) {
            int fd = open(log_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); close(fd); }
        }
        signal(SIGPIPE, SIG_DFL);
        execv(argv[0], (char *const *)argv);
        err = errno;
        if (write(pipefd[1], &err, sizeof err) < 0) {}
        _exit(127);
    }
    close(pipefd[1]);
    setpgid(pid, pid);                                         /* also here: whichever of the two runs first */
    /* the pipe closes without data when exec succeeded (close-on-exec) */
    if (read(pipefd[0], &err, sizeof err) == (ssize_t)sizeof err) {
        close(pipefd[0]);
        waitpid(pid, NULL, 0);
        snprintf(why, why_n, "%s could not be started: %s", path_base(argv[0]), strerror(err));
        return NULL;
    }
    close(pipefd[0]);
    c = (Child *)calloc(1, sizeof *c);
    if (!c) return NULL;
    c->pid = pid;
    return c;
}

int plat_child_done(Child *c, int *exit_code)
{
    reap(c);
    if (!c->have_code) return 0;
    if (kill(-c->pid, 0) == 0 || errno == EPERM) return 0;    /* a restarted copy of the game is still running */
    *exit_code = c->code;
    free(c);
    return 1;
}

int plat_child_window_ready(Child *c) { (void)c; return 1; }
unsigned long plat_current_pid(void) { return 0; }
void plat_focus_process_window(void) {}
void plat_child_stop(Child *c)
{
    if (c) kill(-c->pid, SIGTERM);                             /* the games save and close on SIGTERM like on a window close */
}

static int have_tool(const char *name)
{
    const char *path = getenv("PATH");
    char buf[4096], *tok, *save = NULL;
    if (!path) return 0;
    snprintf(buf, sizeof buf, "%s", path);
    for (tok = strtok_r(buf, ":", &save); tok; tok = strtok_r(NULL, ":", &save)) {
        char full[TRI_PATH];
        path_join(full, sizeof full, tok, name);
        if (access(full, X_OK) == 0) return 1;
    }
    return 0;
}

int plat_pick_folder(char *out, size_t n)
{
    /* The desktop's own dialog when one of the usual helpers is installed; otherwise the launcher's own browser. */
    const char *cmd = NULL;
    FILE *p;
    if (getenv("KYUJO_TRILOGY_NO_DIALOG")) return 0;
    if (have_tool("zenity")) cmd = "zenity --file-selection --directory --title='Choose the folder that holds your game files' 2>/dev/null";
    else if (have_tool("kdialog")) cmd = "kdialog --getexistingdirectory ~ --title 'Choose the folder that holds your game files' 2>/dev/null";
    if (!cmd || !(p = popen(cmd, "r"))) return 0;
    if (!fgets(out, (int)n, p)) out[0] = 0;
    pclose(p);
    out[strcspn(out, "\r\n")] = 0;
    return out[0] != 0;
}

void plat_open_folder(const char *dir)
{
    pid_t pid = fork();
    if (pid == 0) {
        execlp("xdg-open", "xdg-open", dir, (char *)NULL);
        _exit(127);
    }
}
#endif  /* the POSIX programs */
#endif
