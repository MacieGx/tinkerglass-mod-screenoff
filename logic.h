/*
 * logic — when the display goes dark and when it must come back. No device calls: the host test
 * (test/logic_test.c) drives it. SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef SO_LOGIC_H
#define SO_LOGIC_H

#include <stddef.h>
#include <stdint.h>

#include "tg_screenoff_contract.h"

enum { SO_NOTHING, SO_OFF, SO_ON };

typedef struct {
    int state;              /* DJI's idle manager */
    int enabled;            /* the setting */
    int poll;               /* the regular look, with fresh facts; 0: called from DJI's state change */
    int away;               /* DJI says the goggles are off the head */
    const char *blocked;    /* why the display must stay lit, or NULL */
    int64_t now_ms, limit_ms;
} so_in;

typedef struct {
    int dark;               /* we switched the display off */
    int lit;                /* this screensaver stays lit, whatever comes */
    int again;              /* send "on" once more at the next look */
    int64_t since;
} so_ctl;

/* What to send now; *why says it for the log (NULL: a repeat, not worth a line).
 * Dark only from a poll, whose facts are fresh; light at any call. A screensaver that was blocked once
 * or reached the limit stays lit until DJI leaves it: an app that closes must not leave a dark display.
 * "On" goes out twice, half a second apart: it is a message that can get lost, and the press that
 * would repeat it is gone. Not in DJI's other states or off the head: there DJI owns the light. */
static inline int so_step(so_ctl *c, const so_in *in, const char **why)
{
    const int saver = in->state == TG_IDLE_STATE_SCREENSAVER;
    const char *lit = NULL;
    *why = NULL;
    if (!saver) c->lit = 0;
    else if (in->blocked) { c->lit = 1; lit = in->blocked; }
    else if (c->dark && in->limit_ms > 0 && in->now_ms - c->since >= in->limit_ms) { c->lit = 1; lit = "the time limit"; }
    const int want = saver && in->enabled && !c->lit;
    if (c->dark && !want) {
        c->dark = 0;
        c->again = 1;
        *why = !saver ? "DJI's UI left the screensaver" : lit ? lit : "the setting is off";
        return SO_ON;
    }
    if (!in->poll) return SO_NOTHING;
    if (!c->dark && want) {
        *c = (so_ctl){ .dark = 1, .since = in->now_ms };
        *why = "DJI's screensaver started";
        return SO_OFF;
    }
    if (!c->again) return SO_NOTHING;
    c->again = 0;
    return !in->away && (saver || in->state == TG_IDLE_STATE_ACTIVE || in->state == TG_IDLE_STATE_BUSY) ? SO_ON : SO_NOTHING;
}

#endif
