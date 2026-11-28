/* SPDX-License-Identifier: GPL-3.0-only */
/* Copyright (C) 2026 Dan B. Cooper */
/*
 * host_cheat.c - the host's side of the debug cheat in port patch 0029 (L+R: knock out the opponent's Pokemon, L+R+Z: win the battle).
 *
 * The cheat itself runs inside the game's battle code (port/patches/0029-knockout-cheat.patch). The host only says whether it is switched on
 * and receives notices, to write them to the log and to show a short message on the picture (host_menu.c, when the menus exist).
 * HOST-side file: may use the C library.
 */
#include <stdio.h>
#include <stdlib.h>

#include "platform.h"
#include "host_ui.h"

/* 1 = on. The setting (menu, kyujo0.cfg) decides; KYUJO_CHEATS=0 or =1 overrides it for one run (tests). */
int __osHostCheatsEnabled(void)
{
    const char *env = getenv("KYUJO_CHEATS");
    if (env && env[0] == '0') return 0;
    if (env && env[0] == '1') return 1;
    return host_settings()->cheats;
}

/* what: 1 = knock out the opponent's active Pokemon, 2 = win the battle. applied: 0 = armed (the buttons were pressed), 1 = carried out. */
void __osHostCheatNotice(int what, int applied)
{
    fprintf(stderr, "kyujo0: cheat: %s %s\n", what == 2 ? "win the battle" : "knock out the opponent",
            applied ? "carried out (the opponent faints now)" : "armed (takes effect when this turn is played: choose a move)");
    if (applied) host_menu_notice(what == 2 ? "Cheat: you win this battle" : "Cheat: opponent's Pokemon knocked out");
    else host_menu_notice(what == 2 ? "Cheat armed: win the battle (choose a move)" : "Cheat armed: knock out the opponent (choose a move)");
}

/* The cheat's keys as they are bound now, for the menu: "Q + E knocks out, Q + E + C wins" (the first key of L, R and Z). The cheat chord is
 * the N64 buttons L + R (+ Z) of the first controller, so it follows whatever the keyboard and gamepads are bound to. */
/* A console's own names for the gamepad inputs of the cheat: the shoulder buttons are L and R, the triggers ZL and ZR. */
static const char *console_name(int pb)
{
    switch (pb) {
    case PB_LB: return "L";
    case PB_RB: return "R";
    case PB_LT: return "ZL";
    case PB_RT: return "ZR";
    default: return host_pad_button_label(pb);
    }
}

void host_cheat_help(const HostSettings *s, char *out, unsigned size)
{
    HostRawInput raw;
    host_raw_get(&raw);
    if (raw.console) {                                     /* no keys on a console: the gamepad's buttons, as the first connected gamepad (or the default layout) has them bound */
        HostPadProfile def;
        const HostPadProfile *pr = &def;
        int i;
        host_profile_set_defaults(&def, 0);
        for (i = 0; i < HOST_PADS; i++) {
            int k;
            if (!raw.pad[i].connected) continue;
            k = host_profile_find(s, &raw.pad[i]);
            if (k >= 0) pr = &s->profile[k];
            break;
        }
        {
            int li = pr->pad[ACT_L][0] >= 0 ? pr->pad[ACT_L][0] : pr->pad[ACT_L][1], ri = pr->pad[ACT_R][0] >= 0 ? pr->pad[ACT_R][0] : pr->pad[ACT_R][1], zi = pr->pad[ACT_Z][0] >= 0 ? pr->pad[ACT_Z][0] : pr->pad[ACT_Z][1];
            const char *l = li >= 0 ? console_name(li) : NULL, *r = ri >= 0 ? console_name(ri) : NULL, *z = zi >= 0 ? console_name(zi) : NULL;
            if (l && r && z) snprintf(out, size, "%s + %s knocks out, %s + %s + %s wins", l, r, l, r, z);
            else if (l && r) snprintf(out, size, "%s + %s knocks out", l, r);
            else snprintf(out, size, "Hold the N64 buttons L + R (+ Z to win)");
        }
        return;
    }
    const char *l = host_key_name(s->key[ACT_L][0] ? s->key[ACT_L][0] : s->key[ACT_L][1]);
    const char *r = host_key_name(s->key[ACT_R][0] ? s->key[ACT_R][0] : s->key[ACT_R][1]);
    const char *z = host_key_name(s->key[ACT_Z][0] ? s->key[ACT_Z][0] : s->key[ACT_Z][1]);
    if (l && r && z) snprintf(out, size, "Keys: %s + %s knocks out, %s + %s + %s wins", l, r, l, r, z);
    else if (l && r) snprintf(out, size, "Keys: %s + %s knocks out (no key for Z)", l, r);
    else snprintf(out, size, "Hold the N64 buttons L + R (+ Z to win)");
}
