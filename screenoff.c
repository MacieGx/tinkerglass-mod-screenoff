/*
 * screenoff — the display goes dark when DJI's screensaver starts, and comes back at any press.
 *
 * Trigger: the state of DJI's idle manager (SCREENSAVER after 30 s without a press). No timer of ours:
 * DJI's manager does not count while a video, an aircraft, the player, an upgrade or analog is on.
 * Light: DJI's own switch, what its UI calls when the goggles are taken off and put on again. It runs
 * in this process as DJI's code does, stores nothing, and a new dji_glasses starts without it.
 *
 * Dark: only from the worker's look, twice a second, with fresh facts. Light again: at once, from
 * inside DJI's own state change (interposed), and from the worker should that hook not be called.
 * The press itself is left alone: DJI counts it before it hands it to the screensaver's dialog, so
 * holding it back here would hold back the wake-up too.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "logic.h"
#include "tg.h"
#include "tg_sym.h"

TG_MOD("screenoff");

static const tg_host *H;
static const tg_display_api *g_display;

/* DJI's UI objects and methods: UI thread only (Embedded Wizard is not thread-safe) */
static struct {
    void *(*object)(void *global, void *cls);
    void *idle, *idle_class, *light, *light_class, *air, *air_class, *prox, *prox_class;
    int (*state)(void *), (*has_reason)(void *), (*connected)(void *), (*away)(void *);
    void (*set_mode)(void *, int);
} U;

static int g_ready;                 /* atomic: everything needed was found and the UI has settled */
static int g_enabled, g_limit_s;    /* atomic: the settings */
static int g_pending;               /* atomic: a look is queued on the UI thread */
static const char *g_blocked;       /* atomic: what the worker saw that keeps the display lit */

/* UI thread only */
static so_ctl g_ctl;                /* what is really done */
static so_ctl g_dry;                /* with the setting off: what would be done, for the log */
static int g_state = -1, g_hooked;

static int64_t mono_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int ask(void *global, void *cls, int (*get)(void *))     /* a bool property of one of DJI's objects */
{
    void *o = get ? U.object(global, cls) : NULL;
    return o ? get(o) & 0xff : 0;
}

static void look(int poll)
{
    void *idle = U.object(U.idle, U.idle_class), *light = U.object(U.light, U.light_class);
    if (!idle || !light) return;
    so_in in = {
        .state = U.state(idle), .enabled = __atomic_load_n(&g_enabled, __ATOMIC_RELAXED), .poll = poll,
        .away = ask(U.prox, U.prox_class, U.away), .now_ms = mono_ms(),
        .limit_ms = (int64_t)__atomic_load_n(&g_limit_s, __ATOMIC_RELAXED) * 1000,
        .blocked = __atomic_load_n(&g_blocked, __ATOMIC_ACQUIRE),
    };
    if (g_display->gui_hidden()) in.blocked = "an app's picture";
    else if (U.has_reason(idle) & 0xff) in.blocked = "DJI's UI is busy";
    else if (ask(U.air, U.air_class, U.connected)) in.blocked = "an aircraft";

    if (in.state != g_state) {
        TG_LOG(H, TG_INFO, "idle state %d -> %d%s%s", g_state, in.state, in.away ? ", off the head" : "",
               poll && g_state >= 0 ? " (seen by polling only)" : "");
        g_state = in.state;
        if (in.state == TG_IDLE_STATE_SCREENSAVER && in.blocked) TG_LOG(H, TG_INFO, "the display stays on: %s", in.blocked);
    }
    const char *why;
    int act = so_step(&g_ctl, &in, &why);
    if (act != SO_NOTHING) U.set_mode(light, act == SO_OFF ? TG_LIGHT_OFF : TG_LIGHT_ON);
    if (why) TG_LOG(H, TG_INFO, "display %s: %s", act == SO_OFF ? "off" : "on", why);
    if (in.enabled) { g_dry = (so_ctl){ 0 }; return; }
    in.enabled = 1;
    act = so_step(&g_dry, &in, &why);
    if (why) TG_LOG(H, TG_INFO, "would switch the display %s: %s", act == SO_OFF ? "off" : "on", why);
}

/* DJI's state change, through the idle manager's method table: the UI's own thread. First DJI's
 * work, then ours, so that a light DJI switches off for its new state stays off. */
__attribute__((visibility("default"))) void so_set_state(void *idle, int state) __asm__(TG_IDLE_SET_STATE);
void so_set_state(void *idle, int state)
{
    static void (*real)(void *, int);
    if (!real) *(void **)&real = tg_sym_next(TG_IDLE_SET_STATE, (const void *)so_set_state);
    if (real) real(idle, state);
    if (!__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) return;
    if (!g_hooked++) TG_LOG(H, TG_INFO, "DJI's state changes are seen as they happen");
    look(0);
}

static void poll_look(void *arg)
{
    (void)arg;
    look(1);
    __atomic_store_n(&g_pending, 0, __ATOMIC_RELEASE);
}

static int resolve(void)        /* 0: everything the mod needs is there */
{
    int missing = 0;
    const struct { void *to; const char *name; int optional; } want[] = {
        { &U.object, TG_IDLE_AUTO_OBJECT, 0 },
        { &U.idle, TG_IDLE_OBJECT, 0 }, { &U.idle_class, TG_IDLE_CLASS, 0 },
        { &U.state, TG_IDLE_GET_STATE, 0 }, { &U.has_reason, TG_IDLE_HAS_REASON, 0 },
        { &U.light, TG_LIGHT_OBJECT, 0 }, { &U.light_class, TG_LIGHT_CLASS, 0 }, { &U.set_mode, TG_LIGHT_SET_MODE, 0 },
        { &U.air, TG_AIRCRAFT_OBJECT, 0 }, { &U.air_class, TG_AIRCRAFT_CLASS, 0 }, { &U.connected, TG_AIRCRAFT_CONNECTED, 0 },
        { &U.prox, TG_PROXIMITY_OBJECT, 1 }, { &U.prox_class, TG_PROXIMITY_CLASS, 1 }, { &U.away, TG_PROXIMITY_AWAY, 1 },
    };
    for (size_t i = 0; i < sizeof want / sizeof want[0]; i++) {
        void *p = tg_sym(want[i].name);
        memcpy(want[i].to, &p, sizeof p);
        if (p) continue;
        TG_LOG(H, TG_WARN, "not in this UI%s: %s", want[i].optional ? " (not needed)" : "", want[i].name);
        missing += !want[i].optional;
    }
    if (!U.prox || !U.prox_class) U.away = NULL;
    if (!tg_sym_next(TG_IDLE_SET_STATE, (const void *)so_set_state))
        TG_LOG(H, TG_WARN, "not in this UI (not needed): %s; a press lights the display up to %d ms later",
               TG_IDLE_SET_STATE, TG_TIMING_POLL_MS);
    return missing;
}

static void *worker(void *arg)
{
    (void)arg;
    char run[200], lease[256], popup[256];
    struct stat st, old = { 0 };
    const struct timespec tick = { TG_TIMING_POLL_MS / 1000, TG_TIMING_POLL_MS % 1000 * 1000000L };
    if (H->path(TG_PATH_KIND_RUN, "core.display", run, sizeof run) < 0) return NULL;
    snprintf(lease, sizeof lease, "%s%s", run, strchr(TG_FILE_GUI_HIDDEN, '/'));
    snprintf(popup, sizeof popup, "%s%s.shown", run, strchr(TG_FILE_POPUP, '/'));
    if (stat(popup, &old) < 0) old.st_ino = 0;     /* a crashed UI's, nothing clears it */

    while (!g_display->frames()) nanosleep(&tick, NULL);     /* the UI library is loaded by then */
    if (resolve()) { TG_LOG(H, TG_WARN, "does nothing here"); return NULL; }
    for (int64_t until = mono_ms() + TG_TIMING_SETTLE_MS; mono_ms() < until;) nanosleep(&tick, NULL);
    /* the UI before this one may have ended dark */
    g_ctl.again = __atomic_load_n(&g_enabled, __ATOMIC_RELAXED);
    TG_LOG(H, TG_INFO, "ready, %s", g_ctl.again ? "on" : "off: only logs what it would do");
    __atomic_store_n(&g_ready, 1, __ATOMIC_RELEASE);
    for (;; nanosleep(&tick, NULL)) {
        const char *why = NULL;
        if (stat(lease, &st) == 0) why = "an app's picture";
        else if (stat(popup, &st) == 0 && !(st.st_ino == old.st_ino && st.st_mtim.tv_sec == old.st_mtim.tv_sec &&
                                            st.st_mtim.tv_nsec == old.st_mtim.tv_nsec)) why = "an app's window";
        __atomic_store_n(&g_blocked, why, __ATOMIC_RELEASE);
        if (__atomic_exchange_n(&g_pending, 1, __ATOMIC_ACQ_REL)) continue;
        if (g_display->ui_post(poll_look, NULL) < 0) __atomic_store_n(&g_pending, 0, __ATOMIC_RELEASE);
    }
}

__attribute__((visibility("default"))) void tg_mod_changed(int what)
{
    char v[16] = "";
    if (!(what & TG_CHANGED_CONFIG)) return;
    __atomic_store_n(&g_enabled, H->cfg_get(NULL, "enabled", v, sizeof v) > 0 && v[0] == '1', __ATOMIC_RELAXED);
    __atomic_store_n(&g_limit_s, H->cfg_get(NULL, "limit", v, sizeof v) > 0 ? atoi(v) : 0, __ATOMIC_RELAXED);
}

__attribute__((visibility("default"))) int tg_mod_init(const tg_host *host)
{
    H = host;
    g_display = H->service_get(TG_SERVICE_DISPLAY, 2);
    if (!g_display) { TG_LOG(H, TG_WARN, "does nothing: no core.display"); return 0; }
    tg_mod_changed(TG_CHANGED_CONFIG);
    pthread_t t;
    if (pthread_create(&t, NULL, worker, NULL) != 0) { TG_LOG(H, TG_WARN, "does nothing: no worker thread"); return 0; }
    pthread_detach(t);
    return 0;
}
