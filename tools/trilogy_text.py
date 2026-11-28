#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The in-game wording of the three games when they run inside Pokemon Stadium Trilogy (called by build.sh).

Inside the trilogy a game does not end the program: "Quit game" becomes "Exit to Main Menu", and the names of the
port projects (Kyujo, Kyujo0, Kyujo2) are replaced by the games' own names wherever the player can see them (menus,
window titles, message boxes, the Windows file description). Mostly text; the one behaviour it adds is "Quit Stadium Trilogy" in the
games' menus (below).

    trilogy_text.py <game> <file> [<file> ...]      game: kyujo, kyujo0 or kyujo2

Each replacement is either required (the build stops if its text is neither found nor already replaced, so a change
in the games' sources cannot slip through unnoticed) or optional (text that only some of the games have).
"""
import sys
from pathlib import Path

MENU = [  # host_menu.c (Kyujo, Kyujo0; Kyujo2's copy after its own patches)
    ('"Quit game"', '"Return to Stadium Selection"', True),
    ('case SC_QUIT: return "Quit the game?";', 'case SC_QUIT: return "Return to Stadium Selection?";', True),
    ('sRawNow.console ? "Yes, quit to the launcher" : "Yes, quit the game"', '"Yes, return to Stadium Selection"', True),
    ('"Quitting..."', '"Returning to Stadium Selection..."', True),
    # the battle cheat is the same in all three games inside the trilogy: L + R wins the battle (patches/kyujo*-cheat-lr-wins.patch)
    ('"Cheat: knock out opponent"', '"Cheat: defeat opponent"', True),
    # the menu's buttons in the Nintendo layout, as in the trilogy's launcher and the games' gamepad profiles: on a PC pad the right face button
    # chooses and the bottom one goes back. Not changed: the Switch (its pads report A on the right already), Nintendo pads elsewhere (SDL reports
    # their buttons by label, so A is on the right there too) and Android's touch controls.
    ('        if (d[PB_A] || d[PB_START]) v |= NV_OK;\n        if (d[PB_B]) v |= NV_BACK;\n',
     '        {\n'
     '            int ok = PB_A, back = PB_B;\n'
     '            if (!sRawNow.console && !strstr(p->name, "Nintendo") && !strstr(p->name, "Switch") && !strstr(p->name, "Joy-Con") &&\n'
     '                strcmp(p->name, "Touch controls") != 0) { ok = PB_B; back = PB_A; }\n'
     '            if (d[ok] || d[PB_START]) v |= NV_OK;\n'
     '            if (d[back]) v |= NV_BACK;\n'
     '        }\n', True),
    ('"Log: kyujo-log.txt in the folder"', '"Log: in the folder above"', False),
    ('"Log: kyujo0-log.txt in the folder"', '"Log: in the folder above"', False),
    ('"Pokemon Stadium 2 (USA) - Kyujo2"', '"Pokemon Stadium 2 (USA)"', False),
    ('case SC_MAIN: return "Kyujo2";', 'case SC_MAIN: return "Pokemon Stadium 2";', False),
    # "Quit Stadium Trilogy" next to "Exit to Main Menu" (only when the trilogy started the game: it names the file in KYUJO_TRILOGY_QUIT_FILE; a KYUJO_ name, because only those reach the sandboxed Stadium 0 and Stadium).
    # Choosing it writes that file and leaves the game as "Exit to Main Menu" does; the trilogy's menu then sees the file and closes too.
    ('typedef enum { K_ACTION, K_CHOICE, K_LABEL } Kind;\n',
     'typedef enum { K_ACTION, K_CHOICE, K_LABEL } Kind;\n'
     'static int sQuitAll;                                                 /* Pokemon Stadium Trilogy: the quit page is for quitting the whole trilogy */\n'
     'static void trilogy_mark_quit(void)\n'
     '{\n'
     '    const char *p = getenv("KYUJO_TRILOGY_QUIT_FILE");\n'
     '    FILE *f = p && *p ? fopen(p, "w") : NULL;\n'
     '    if (f) { fputs("quit\\n", f); fclose(f); }\n'
     '}\n', True),
    ('I_QUIT, I_QUIT_YES, I_RESTART,', 'I_QUIT, I_QUIT_YES, I_TQUIT, I_TQUIT_YES, I_RESTART,', True),
    ('        add_item(K_ACTION, I_QUIT, "Return to Stadium Selection", NULL);\n',
     '        add_item(K_ACTION, I_QUIT, "Return to Stadium Selection", NULL);\n'
     '        if (getenv("KYUJO_TRILOGY_QUIT_FILE")) add_item(K_ACTION, I_TQUIT, "Quit Stadium Trilogy", NULL);\n', True),
    ('        add_item(K_ACTION, I_QUIT_YES, "Yes, return to Stadium Selection", NULL);\n        if (sRawNow.console) {',
     '        if (sQuitAll) add_item(K_ACTION, I_TQUIT_YES, "Yes, quit Pokemon Stadium Trilogy", NULL);\n'
     '        else add_item(K_ACTION, I_QUIT_YES, "Yes, return to Stadium Selection", NULL);\n        if (sRawNow.console && !sQuitAll) {', True),
    ('case SC_QUIT: return "Return to Stadium Selection?";', 'case SC_QUIT: return sQuitAll ? "Quit Pokemon Stadium Trilogy?" : "Return to Stadium Selection?";', True),
    ('    case I_QUIT: push(SC_QUIT); return;\n',
     '    case I_QUIT: sQuitAll = 0; push(SC_QUIT); return;\n'
     '    case I_TQUIT: sQuitAll = 1; push(SC_QUIT); return;\n', True),
    ('    case I_QUIT_YES:\n    case I_QUIT_CLOSE:\n        host_menu_notice("Returning to Stadium Selection...");\n',
     '    case I_TQUIT_YES:\n    case I_QUIT_YES:\n    case I_QUIT_CLOSE:\n'
     '        if (it->id == I_TQUIT_YES) trilogy_mark_quit();\n'
     '        host_menu_notice(it->id == I_TQUIT_YES ? "Closing Pokemon Stadium Trilogy..." : "Returning to Stadium Selection...");\n', True),
]

RULES = {
    "host_menu.c": MENU,
    "host_settings.c": [('    s->cheats = 0;\n', '    s->cheats = 1;\n', False)],        # Stadium 2: cheats on by default, matching Stadium 0 & Stadium 1
    "host_rom.c": [('return "Kyujo0";', 'return "Pokemon Stadium 0";', False)],          # Kyujo0's name without a ROM
    "main_sdl.c": [('SDL_CreateWindow("Kyujo0"', 'SDL_CreateWindow("Pokemon Stadium 0"', False)],   # the sandboxed shell's window (all systems)
    "host_x11.c": [('"kyujo\\0Kyujo"', '"pokemon-stadium\\0Pokemon Stadium"', False)],   # the X11 window class
    "winres.py": [('"Kyujo (test build, unofficial)"', '"Pokemon Stadium"', False),
                  ('"Kyujo0 (unofficial port)"', '"Pokemon Stadium 0"', False),
                  ('VALUE "ProductName", "Kyujo0"', 'VALUE "ProductName", "Pokemon Stadium 0"', False),
                  ('VALUE "ProductName", "kyujo"', 'VALUE "ProductName", "Pokemon Stadium"', False)],
    "desktop.cpp": [('SDL_CreateWindow("Kyujo2"', 'SDL_CreateWindow("Pokemon Stadium 2"', True),
                    # the window opens where the trilogy's menu was, at its size (TRILOGY_WINDOW=x,y,w,h), like the other two games
                    ('#include "region.hpp"\n',
                     '#include "region.hpp"\n'
                     '#include <cstdio>\n#include <cstdlib>\n'
                     '// Pokemon Stadium Trilogy: the window opens where the trilogy\'s menu was, at its size (TRILOGY_WINDOW=x,y,w,h); otherwise as before\n'
                     'static int trilogy_window(int i) {\n'
                     '    static int v[4] = {SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 640, 480};\n'
                     '    static bool done = false;\n'
                     '    if (!done) {\n'
                     '        done = true;\n'
                     '        int a, b, c, d;\n'
                     '        const char *e = std::getenv("TRILOGY_WINDOW");\n'
                     '        if (e && std::sscanf(e, "%d,%d,%d,%d", &a, &b, &c, &d) == 4 && c > 0 && d > 0) { v[0] = a > -10000 ? a : SDL_WINDOWPOS_CENTERED; v[1] = b > -10000 ? b : SDL_WINDOWPOS_CENTERED; v[2] = c; v[3] = d; }\n'
                     '    }\n'
                     '    return v[i];\n'
                     '}\n', True),
                    ('SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,\n                                  640, 480,',
                     'trilogy_window(0), trilogy_window(1),\n                                  trilogy_window(2), trilogy_window(3),', True),
                    ('    if (!window) { std::fprintf(stderr, "%s\\n", SDL_GetError()); std::exit(2); }\n',
                     '    if (!window) { std::fprintf(stderr, "%s\\n", SDL_GetError()); std::exit(2); }\n'
                     '#if !defined(__SWITCH__) && !defined(__ANDROID__)\n'
                     '    if (const char *tf = std::getenv("TRILOGY_FULLSCREEN"); tf && std::atoi(tf) != 0) SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);\n'
                     '    SDL_RaiseWindow(window);\n'
                     '#endif\n', True),
                    ('SDL_SetWindowTitle(window, "Kyujo2")', 'SDL_SetWindowTitle(window, "Pokemon Stadium 2")', True),
                    # four periods of sound in hand (about 128 ms) instead of two: the GB Tower and battles have frames late enough to empty two
                    # (0.7.0 on Windows: "GB Tower has audio popping really bad")
                    ('    audio_cushion_bytes = 2u * have.samples * 4u;\n', '    audio_cushion_bytes = 4u * have.samples * 4u;\n', True),
                    # the sound through a ring read by SDL's audio callback, which follows the game's pace (see trilogy_audio_callback)
                    ('uint32_t audio_frequency;\n', "// Pokemon Stadium Trilogy: the sound goes through a ring that SDL's audio callback reads, slightly faster or slower than one frame per frame\n// (up to 1.5 percent when far from the target), steered towards 95 ms in hand (the 64 ms cushion the game is not told about, plus the game's own amount). The game's sound comes at the pace of the\n// game's clock and the device plays by its own; with SDL's queue the queue ran dry over and over (0.7.1 on Windows: 14 times in 90 s, heard\n// as stutters in battles). If it does run dry, the sound fades out and in instead of stopping dead.\nconstexpr uint32_t trilogy_ring_size = 1u << 18;          // bytes\nuint8_t trilogy_ring[trilogy_ring_size];\nstd::atomic<uint32_t> trilogy_rd{0}, trilogy_wr{0}, trilogy_dry{0}, trilogy_out{0};\nuint32_t trilogy_rate = 32000;                           // the device's (the game's) rate, set when the device opens\nbool trilogy_primed;\nuint32_t trilogy_fade_in;\ndouble trilogy_frac;\nint16_t trilogy_sample(uint32_t rd, uint32_t frame, int ch) {\n    uint32_t at = rd + frame * 4u + uint32_t(ch) * 2u;\n    return int16_t(trilogy_ring[at & (trilogy_ring_size - 1)] | (trilogy_ring[(at + 1) & (trilogy_ring_size - 1)] << 8));\n}\nvoid trilogy_audio_callback(void *, Uint8 *out, int len) {\n    uint32_t rd = trilogy_rd.load(std::memory_order_relaxed), wr = trilogy_wr.load(std::memory_order_acquire);\n    uint32_t avail = (wr - rd) / 4u, frames = uint32_t(len) / 4u, made = 0;\n    uint32_t target = trilogy_rate * 95u / 1000u, start = trilogy_rate * 80u / 1000u, fade = trilogy_rate / 250u;\n    int16_t *smp = reinterpret_cast<int16_t *>(out);\n    if (!trilogy_primed && avail >= start) { trilogy_primed = true; trilogy_fade_in = fade; trilogy_frac = 0; }\n    if (!trilogy_primed) { std::memset(out, 0, size_t(len)); return; }\n    double d = (double(avail) - target) / target;\n    if (d > 1) d = 1;\n    if (d < -1) d = -1;\n    double ratio = 1.0 + 0.015 * d, pos = trilogy_frac;\n    for (; made < frames; made++, pos += ratio) {\n        uint32_t f0 = uint32_t(pos);\n        double t = pos - f0;\n        if (f0 + 1 >= avail) break;\n        for (int ch = 0; ch < 2; ch++) {\n            double a = trilogy_sample(rd, f0, ch), b = trilogy_sample(rd, f0 + 1, ch);\n            smp[2 * made + ch] = int16_t(a + (b - a) * t);\n        }\n    }\n    uint32_t used = uint32_t(pos);\n    trilogy_frac = pos - used;\n    for (uint32_t i = 0; trilogy_fade_in && i < made; i++, trilogy_fade_in--) {\n        int g = int(fade - trilogy_fade_in);\n        smp[2 * i] = int16_t(smp[2 * i] * g / int(fade));\n        smp[2 * i + 1] = int16_t(smp[2 * i + 1] * g / int(fade));\n    }\n    if (made < frames) {\n        uint32_t f = made < fade ? made : fade;\n        for (uint32_t i = 0; i < f; i++) {\n            uint32_t k = made - f + i;\n            int g = int(f - i);\n            smp[2 * k] = int16_t(smp[2 * k] * g / int(f + 1));\n            smp[2 * k + 1] = int16_t(smp[2 * k + 1] * g / int(f + 1));\n        }\n        std::memset(out + made * 4u, 0, size_t(frames - made) * 4u);\n        trilogy_primed = false;\n        trilogy_dry.fetch_add(1);\n        if (used > avail) used = avail;\n    }\n    trilogy_out.fetch_add(frames);\n    trilogy_rd.store(rd + used * 4u, std::memory_order_release);\n}\n\n" + 'uint32_t audio_frequency;\n', True),
                    ('    spec.samples = audio_period;\n    audio_device = SDL_OpenAudioDevice(nullptr, 0, &spec, &have, 0);\n',
                     '    spec.samples = audio_period;\n'
                     '    spec.callback = trilogy_audio_callback;\n'
                     '    trilogy_rd.store(0); trilogy_wr.store(0); trilogy_primed = false; trilogy_frac = 0;\n'
                     '    audio_device = SDL_OpenAudioDevice(nullptr, 0, &spec, &have, 0);\n'
                     '    trilogy_rate = have.freq > 0 ? uint32_t(have.freq) : frequency;\n'
                     '    if (audio_device) SDL_PauseAudioDevice(audio_device, 0);\n', True),
                    ('    Uint32 queued = SDL_GetQueuedAudioSize(audio_device);\n',
                     '    {\n'
                     '        static uint32_t told;\n'
                     '        uint32_t dry = trilogy_dry.load();\n'
                     '        if (dry != told && (dry <= 50 || dry / 50 != told / 50)) std::fprintf(stderr, "Audio: ran dry (%u times so far)\\n", dry);\n'
                     '        told = dry;\n'
                     '        static uint32_t in_frames, last_ms, longest_ms, prev_ms;\n'
                     '        uint32_t now = SDL_GetTicks();\n'
                     '        in_frames += uint32_t(count / 2);\n'
                     '        if (prev_ms && now - prev_ms > longest_ms) longest_ms = now - prev_ms;\n'
                     '        prev_ms = now;\n'
                     '        if (!last_ms) last_ms = now;\n'
                     '        if (now - last_ms >= 10000) {\n'
                     '            std::fprintf(stderr, "Audio: in %u ms: %u frames from the game, %u to the device (%u Hz); longest wait for the game\'s sound %u ms; in hand %u ms\\n",\n'
                     '                         now - last_ms, in_frames, trilogy_out.exchange(0), trilogy_rate, longest_ms, (trilogy_wr.load() - trilogy_rd.load()) / 4u * 1000u / trilogy_rate);\n'
                     '            in_frames = 0; longest_ms = 0; last_ms = now;\n'
                     '        }\n'
                     '        uint32_t rd = trilogy_rd.load(std::memory_order_acquire), wr = trilogy_wr.load(std::memory_order_relaxed);\n'
                     '        uint32_t bytes = uint32_t(count * 2), keep = trilogy_rate * 4u * 2u / 5u;   // at most 400 ms in hand\n'
                     '        if ((wr - rd) + bytes > keep) return;                    // far too much: a backlog (the device stood still); this piece is dropped\n'
                     '        const uint8_t *src = reinterpret_cast<const uint8_t *>(samples.data());\n'
                     '        for (uint32_t i = 0; i < bytes; i++) trilogy_ring[(wr + i) & (trilogy_ring_size - 1)] = src[i];\n'
                     '        trilogy_wr.store(wr + bytes, std::memory_order_release);\n'
                     '        return;\n'
                     '    }\n'
                     '    Uint32 queued = SDL_GetQueuedAudioSize(audio_device);\n', True),
                    # the game makes its sound by how much the audio interface still holds and keeps that near its own small target (about 30 ms):
                    # it is told only what lies beyond a cushion of 64 ms, so the ring holds the cushion plus the game's own amount
                    ('        return audio_device ? SDL_GetQueuedAudioSize(audio_device)/4 : 0;\n',
                     '        if (!audio_device) return size_t(0);\n'
                     '        uint32_t held = (trilogy_wr.load() - trilogy_rd.load()) / 4u, cushion = trilogy_rate * 64u / 1000u;\n'
                     '        return size_t(held > cushion ? held - cushion : 0);\n', True)],
    # The display-list interpreter (all three games): a vertex load whose start slot works out negative (G_VTX's end slot smaller than its count,
    # which only a garbage display list has) wrote below the vertex cache, over the renderer's state, and the modelview stack index there then
    # pointed outside memory (0.7.2: Stadium 0 stopped with code 70 when Venusaur was chosen in the Lv. 50-55 tournament: the Pokemon icon loader
    # was rewriting a model's display list while the graphics thread drew it). The real microcode cannot write outside its own memory either.
    "f3dex2.c": [('    for (i = 0; i < n && v0 + i < VTX_CACHE; i++, p += 16) {',
                  '    for (i = 0; v0 >= 0 && i < n && v0 + i < VTX_CACHE; i++, p += 16) {   /* Pokemon Stadium Trilogy: no slot below the cache */', True)],
    "trace.cpp": [('SDL_MESSAGEBOX_ERROR, "Kyujo2"', 'SDL_MESSAGEBOX_ERROR, "Pokemon Stadium 2"', True)],
    "shared_menu.cpp": [('"Kyujo2\'s copy of it', '"Stadium 2\'s copy of it', False),
                        ('"Kyujo2 could not store', '"Stadium 2 could not store', True),
                        ('"Kyujo2\'s copy of this save (', '"Stadium 2\'s copy of this save (', False),
                        ('extern "C" void host_window_set_fullscreen(int on) {SDL_SetWindowFullscreen(window,on?SDL_WINDOW_FULLSCREEN_DESKTOP:0);}\n',
                         'static int tri_win_x=-100000,tri_win_y=-100000,tri_win_w=0,tri_win_h=0,tri_have_pos=0;\n'
                         'static void tri_win_init() {\n'
                         '    static bool init=false; if(init) return; init=true;\n'
                         '    int a,b,c,d; const char *tw=std::getenv("TRILOGY_WINDOW");\n'
                         '    if(tw && std::sscanf(tw,"%d,%d,%d,%d",&a,&b,&c,&d)==4 && c>0 && d>0) {\n'
                         '        tri_win_w=c; tri_win_h=d;\n'
                         '        if(a>-10000 && b>-10000) { tri_win_x=a; tri_win_y=b; tri_have_pos=1; }\n'
                         '    }\n'
                         '}\n'
                         'static void tri_win_remember() {\n'
                         '    tri_win_init();\n'
                         '    if(!window) return;\n'
                         '    if(SDL_GetWindowFlags(window)&(SDL_WINDOW_FULLSCREEN|SDL_WINDOW_MINIMIZED|SDL_WINDOW_MAXIMIZED|SDL_WINDOW_HIDDEN)) return;\n'
                         '    SDL_GetWindowPosition(window,&tri_win_x,&tri_win_y);\n'
                         '    SDL_GetWindowSize(window,&tri_win_w,&tri_win_h);\n'
                         '    if(tri_win_w>=320 && tri_win_h>=240) tri_have_pos=1;\n'
                         '}\n'
                         '#ifdef _WIN32\n'
                         'extern "C" __declspec(dllimport) int __stdcall AllowSetForegroundWindow(unsigned long);\n'
                         '#endif\n'
                         'static void tri_win_save_state() {\n'
                         '#if !defined(__SWITCH__) && !defined(__ANDROID__)\n'
                         '    tri_win_remember();\n'
                         '    const char *out=std::getenv("TRILOGY_WINDOW_OUT");\n'
                         '    if(out && out[0]) {\n'
                         '        int full=window && (SDL_GetWindowFlags(window)&SDL_WINDOW_FULLSCREEN)!=0;\n'
                         '        if(FILE *f=std::fopen(out,"w")) {\n'
                         '            std::fprintf(f,"%d %d %d %d %d\\n",full,tri_have_pos?tri_win_x:-100000,tri_have_pos?tri_win_y:-100000,tri_win_w,tri_win_h);\n'
                         '            std::fclose(f);\n'
                         '        }\n'
                         '    }\n'
                         '#ifdef _WIN32\n'
                         '    if(const char *pp=std::getenv("TRILOGY_PARENT_PID"); pp && pp[0]) {\n'
                         '        AllowSetForegroundWindow(std::strtoul(pp,nullptr,10));\n'
                         '    }\n'
                         '#endif\n'
                         '#endif\n'
                         '}\n'
                         'extern "C" void host_window_set_fullscreen(int on) {\n'
                         '    tri_win_init();\n'
                         '    if(on) tri_win_remember();\n'
                         '    SDL_SetWindowFullscreen(window,on?SDL_WINDOW_FULLSCREEN_DESKTOP:0);\n'
                         '    if(!on && tri_win_w>=320 && tri_win_h>=240) {\n'
                         '        SDL_SetWindowSize(window,tri_win_w,tri_win_h);\n'
                         '        if(tri_have_pos) SDL_SetWindowPosition(window,tri_win_x,tri_win_y);\n'
                         '    }\n'
                         '    host_settings()->fullscreen=on?1:0;\n'
                         '}\n', True),
                        ('           (e.key.keysym.scancode==SDL_SCANCODE_RETURN && (e.key.keysym.mod&KMOD_ALT)))) host_window_set_fullscreen(!host_window_is_fullscreen());\n',
                         '           (e.key.keysym.scancode==SDL_SCANCODE_RETURN && (e.key.keysym.mod&KMOD_ALT)))) { host_window_set_fullscreen(!host_window_is_fullscreen()); host_settings_save(host_settings(),host_settings_path()); }\n'
                         '#if !defined(__SWITCH__) && !defined(__ANDROID__)\n'
                         '        if(e.type==SDL_WINDOWEVENT && (e.window.event==SDL_WINDOWEVENT_MOVED || e.window.event==SDL_WINDOWEVENT_RESIZED || e.window.event==SDL_WINDOWEVENT_SIZE_CHANGED)) tri_win_remember();\n'
                         '#endif\n', True),
                        ('    if(s->fullscreen) host_window_set_fullscreen(1);\n',
                         '    tri_win_init();\n'
                         '    if(s->fullscreen || (std::getenv("TRILOGY_FULLSCREEN") && std::atoi(std::getenv("TRILOGY_FULLSCREEN"))!=0)) host_window_set_fullscreen(1);\n'
                         '    else tri_win_remember();\n', True),
                        ('void shared_menu::finish() {\n',
                         'void shared_menu::finish() {\n    tri_win_save_state();\n', True)],
    "menu_windows.cpp": [('    SDL_SysWMinfo info{};SDL_VERSION(&info.version);\n'
                          '    if(!SDL_GetWindowWMInfo(window,&info)) return;\n'
                          '    auto h=info.info.win.window;\n'
                          '    auto bar=CreateMenu();\n'
                          '    struct Entry { const wchar_t *name; int screen; };\n'
                          '    const Entry items[]={{L"&File",HM_GAMEROM},{L"&Controllers",HM_CONTROLLERS},{L"&Game Paks",HM_PAKS},{L"&Options",HM_OPTIONS},{L"C&heats",HM_OPTIONS},{L"&Help",HM_ABOUT}};\n'
                          '    const wchar_t *labels[]={L"Stadium ROM and save file…",L"Devices and button assignments…",L"Configure Transfer Paks…",L"Options…",L"Battle cheats…",L"About and file locations…"};\n'
                          '    for(unsigned i=0;i<6;++i) {\n'
                          '        auto sub=CreatePopupMenu();AppendMenuW(sub,MF_STRING,base+items[i].screen,labels[i]);\n'
                          '        if(!i){AppendMenuW(sub,MF_STRING,base+HM_MAIN,L"Open game menu");AppendMenuW(sub,MF_STRING,base+HM_RESTART,L"Restart game…");}\n'
                          '        AppendMenuW(bar,MF_POPUP,reinterpret_cast<UINT_PTR>(sub),items[i].name);\n'
                          '    }\n'
                          '    SetMenu(h,bar);SetWindowSubclass(h,command,14,0);DrawMenuBar(h);\n',
                          '    // Pokemon Stadium Trilogy: omit the Win32 top menu bar for consistency with Stadium Selection, Stadium 0, and Stadium 1 (F1/Esc opens the in-game menu).\n'
                          '    (void)window; (void)command;\n', True)],
}


def apply(path):
    rules = RULES.get(path.name)
    if rules is None:
        sys.exit(f"trilogy_text: no rules for {path.name}")
    text = path.read_text(encoding="utf-8")
    changed = 0
    for old, new, required in rules:
        if old in text:
            n = text.count(old)
            text = text.replace(old, new)
            changed += n
        elif required and new not in text:
            sys.exit(f"trilogy_text: {path}: expected text not found: {old}")
    path.write_text(text, encoding="utf-8")
    print(f"   {path.name}: {changed} text change(s)")


def main():
    if len(sys.argv) < 3 or sys.argv[1] not in ("kyujo", "kyujo0", "kyujo2"):
        sys.exit(__doc__)
    for f in sys.argv[2:]:
        apply(Path(f))


if __name__ == "__main__":
    main()
