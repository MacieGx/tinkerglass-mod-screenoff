/* screenoff.c itself against fake_ui.c, which is loaded RTLD_LOCAL as the Goggles N3 loads DJI's.
 * Usage: screenoff_test <fake library> <run dir> <full|nohook|nolight>
 * SPDX-License-Identifier: AGPL-3.0-or-later */
#include "../screenoff.c"

#include <fcntl.h>
#include <stdarg.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
enum { OFF = TG_LIGHT_OFF, ON = TG_LIGHT_ON };

static char g_log[65536], g_run[200];
static const char *g_conf_enabled = "0", *g_conf_limit = "0";
static unsigned long g_frames;
static int g_hidden;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static void (*g_fn)(void *);

static void h_log(char level, const char *component, const char *fmt, ...)
{
    va_list ap;
    (void)level, (void)component;
    pthread_mutex_lock(&g_mu);
    size_t n = strlen(g_log);
    va_start(ap, fmt);
    vsnprintf(g_log + n, sizeof g_log - n, fmt, ap);
    va_end(ap);
    strncat(g_log, "\n", sizeof g_log - strlen(g_log) - 1);
    pthread_mutex_unlock(&g_mu);
}
static int logged(const char *s)
{
    pthread_mutex_lock(&g_mu);
    int r = strstr(g_log, s) != NULL;
    pthread_mutex_unlock(&g_mu);
    return r;
}
static int h_cfg(const char *mod, const char *key, char *out, int n)
{
    (void)mod;
    return snprintf(out, (size_t)n, "%s", strcmp(key, "limit") ? g_conf_enabled : g_conf_limit);
}
static int h_path(int kind, const char *mod, char *out, int n)
{
    CHECK(kind == TG_PATH_KIND_RUN && !strcmp(mod, "core.display"));
    return snprintf(out, (size_t)n, "%s", g_run);
}
static unsigned long d_frames(void) { return __atomic_load_n(&g_frames, __ATOMIC_RELAXED); }
static int d_hidden(void) { return g_hidden; }
static int d_post(void (*fn)(void *), void *arg)
{
    (void)arg;
    pthread_mutex_lock(&g_mu);
    g_fn = fn;
    pthread_mutex_unlock(&g_mu);
    return 0;
}
static const tg_display_api DISPLAY = { .frames = d_frames, .gui_hidden = d_hidden, .ui_post = d_post };
static const void *h_service(const char *name, int version) { (void)version; return strcmp(name, "display") ? NULL : &DISPLAY; }
static const tg_host HOST = { .sdk = "test", .mod_id = "screenoff", .log = h_log, .cfg_get = h_cfg, .path = h_path, .service_get = h_service };

static int looks;
static void ui(int rounds)      /* this thread is the UI's: run what is posted, until it ran `rounds` times or 2 s passed */
{
    for (int t = 0; rounds && t < 2000; t++) {
        pthread_mutex_lock(&g_mu);
        void (*fn)(void *) = g_fn;
        g_fn = NULL;
        pthread_mutex_unlock(&g_mu);
        if (fn) { fn(NULL); rounds--; looks++; }
        usleep(1000);
    }
}
static void settings(const char *enabled, const char *limit)
{
    g_conf_enabled = enabled;
    g_conf_limit = limit;
    tg_mod_changed(TG_CHANGED_CONFIG);
}
static void file(const char *name, int there)
{
    char p[300];
    snprintf(p, sizeof p, "%s/%s", g_run, name);
    if (there) close(open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644));
    else unlink(p);
}

int main(int argc, char **argv)
{
    CHECK(argc == 4);
    const int nohook = !strcmp(argv[3], "nohook"), nolight = !strcmp(argv[3], "nolight");
    snprintf(g_run, sizeof g_run, "%s", argv[2]);
    file("popup.shown", 1);                 /* left by a UI that crashed: no reason to stay lit */
    usleep(20000);
    CHECK(tg_mod_init(&HOST) == 0);
    usleep(60000);
    CHECK(!logged("not in this UI"));       /* nothing is looked up before the UI draws */

    void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    CHECK(lib);
    CHECK(!dlsym(RTLD_DEFAULT, TG_IDLE_OBJECT));
    void (*state)(int) = (void (*)(int))dlsym(lib, "fake_state"), (*away)(int) = (void (*)(int))dlsym(lib, "fake_away");
    int *sent = dlsym(lib, "fake_sent"), *n = dlsym(lib, "fake_nsent"), *connected = dlsym(lib, "fake_connected");
    state(1);                               /* DJI's own state changes work while the mod is not ready */
    CHECK(((int *)((char *)dlsym(lib, TG_IDLE_OBJECT) + sizeof(void *)))[0] == 1);
    state(0);
    __atomic_store_n(&g_frames, 1, __ATOMIC_RELAXED);

    if (nolight) {
        settings("1", "0");
        usleep(300000);
        ui(0);
        CHECK(logged("not in this UI: " TG_LIGHT_SET_MODE) && logged("does nothing here"));
        state(1); usleep(100000);
        CHECK(!*n && !g_fn);
        state(0);
        puts("ok");
        return 0;
    }
    /* the setting is off: nothing is ever sent, the log says what would be */
    ui(2); CHECK(looks == 2);
    state(1); ui(2); state(0); ui(3);
    CHECK(*n == 0 && logged("would switch the display off: DJI's screensaver started") && logged("would switch the display on"));
    CHECK(nohook == logged("(seen by polling only)") && nohook == !logged("seen as they happen"));

    /* a press */
    settings("1", "0");
    state(1); ui(2);
    CHECK(*n == 1 && sent[0] == OFF);
    state(0);
    if (!nohook) CHECK(*n == 2 && sent[1] == ON);       /* inside DJI's own call */
    ui(3);
    CHECK(*n == 3 && sent[1] == ON && sent[2] == ON);

    if (!nohook) {      /* taken off while dark: DJI's "off" comes last; put on: DJI's "on" */
        *n = 0; state(1); ui(2); away(1); ui(3);
        CHECK(*n == 3 && sent[0] == OFF && sent[1] == ON && sent[2] == OFF);
        away(0); ui(3);
        CHECK(*n == 4 && sent[3] == ON);
    }
    /* what has to be seen lights it while DJI's state stays the same, and it stays lit */
    for (int k = 0; k < 4; k++) {
        *n = 0; state(1); ui(2); CHECK(*n == 1 && sent[0] == OFF);
        for (int there = 1; there >= 0; there--) {
            if (k == 0) file("gui_hidden", there);
            if (k == 1) file("popup.shown", there);
            if (k == 2) g_hidden = there;
            if (k == 3) *connected = there;
            ui(4);
            CHECK(*n == 3 && sent[1] == ON && sent[2] == ON);
        }
        state(0); ui(3);
        CHECK(*n == 3);
    }
    /* the setting and the limit, live */
    *n = 0; state(1); ui(2); settings("0", "0"); ui(3);
    CHECK(*n == 3 && sent[0] == OFF && sent[2] == ON);
    state(0); ui(2);
    *n = 0; settings("1", "1"); state(1); ui(2); CHECK(*n == 1);
    usleep(1000000); ui(4);
    CHECK(*n == 3 && sent[2] == ON && logged("display on: the time limit"));
    state(0); ui(1);
    puts("ok");
    return 0;
}
