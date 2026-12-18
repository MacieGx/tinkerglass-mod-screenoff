/* The decisions of logic.h, one case a line. SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../logic.h"

enum { ACTIVE = 0, SAVER = 1, SUSPEND = 2, BUSY = 3, AWAY = 4, ALARM = 5, SLEEP = 6, SHUTDOWN = 7 };
static so_ctl c;
static so_in in;
static const char *why;

#define CHECK(x) do { if (!(x)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static int step(int state, int poll) { in.state = state; in.poll = poll; in.now_ms += 500; return so_step(&c, &in, &why); }
static void fresh(void) { c = (so_ctl){ 0 }; in = (so_in){ .enabled = 1 }; }
static void dark(void) { fresh(); CHECK(step(ACTIVE, 1) == SO_NOTHING); CHECK(step(SAVER, 1) == SO_OFF); CHECK(c.dark); }

int main(void)
{
    /* dark once, and only at a look with fresh facts */
    fresh();
    CHECK(step(SAVER, 0) == SO_NOTHING);
    CHECK(step(SAVER, 1) == SO_OFF && why);
    for (int i = 0; i < 100; i++) CHECK(step(SAVER, i & 1) == SO_NOTHING);

    /* every state but the screensaver's lights it, from the hook and from a look */
    for (int s = ACTIVE; s <= SHUTDOWN + 1; s++) for (int poll = 0; poll < 2; poll++) {
        if (s == SAVER) continue;
        dark();
        CHECK(step(s, poll) == SO_ON && why);
        CHECK(!c.dark);
    }
    /* no other state than the screensaver's makes it dark */
    for (int s = -1; s < 12; s++) if (s != SAVER) { fresh(); CHECK(step(s, 1) == SO_NOTHING); }

    /* "on" goes out twice, then never again */
    dark();
    CHECK(step(ACTIVE, 0) == SO_ON);
    CHECK(step(ACTIVE, 0) == SO_NOTHING);
    CHECK(step(ACTIVE, 1) == SO_ON && !why);
    CHECK(step(ACTIVE, 1) == SO_NOTHING);
    /* not against DJI, which switched the light off for these */
    dark(); CHECK(step(AWAY, 0) == SO_ON); CHECK(step(AWAY, 1) == SO_NOTHING); CHECK(step(ACTIVE, 1) == SO_NOTHING);
    dark(); CHECK(step(BUSY, 0) == SO_ON); in.away = 1; CHECK(step(BUSY, 1) == SO_NOTHING);

    /* a new UI lights the display once, and not when off the head */
    fresh(); c.again = 1; CHECK(step(ACTIVE, 1) == SO_ON); CHECK(step(ACTIVE, 1) == SO_NOTHING);
    fresh(); c.again = 1; in.away = 1; CHECK(step(ACTIVE, 1) == SO_NOTHING);

    /* something to show lights it, and this screensaver stays lit after it is gone */
    dark(); in.blocked = "video";
    CHECK(step(SAVER, 0) == SO_ON && !strcmp(why, "video"));
    in.blocked = NULL;
    CHECK(step(SAVER, 1) == SO_ON && !why);     /* the repeat */
    for (int i = 0; i < 10; i++) CHECK(step(SAVER, 1) == SO_NOTHING);
    CHECK(step(ACTIVE, 1) == SO_NOTHING);
    CHECK(step(SAVER, 1) == SO_OFF);
    /* blocked from the start */
    fresh(); in.blocked = "video"; CHECK(step(SAVER, 1) == SO_NOTHING); in.blocked = NULL; CHECK(step(SAVER, 1) == SO_NOTHING);

    /* the setting, live; also in the middle of a screensaver */
    dark(); in.enabled = 0; CHECK(step(SAVER, 1) == SO_ON && why); CHECK(step(SAVER, 1) == SO_ON); CHECK(step(SAVER, 1) == SO_NOTHING);
    in.enabled = 1; CHECK(step(SAVER, 1) == SO_OFF);

    /* the time limit, once per screensaver */
    dark(); in.limit_ms = 2000;
    CHECK(step(SAVER, 1) == SO_NOTHING); CHECK(step(SAVER, 1) == SO_NOTHING); CHECK(step(SAVER, 1) == SO_NOTHING);
    CHECK(step(SAVER, 1) == SO_ON && why);
    CHECK(step(SAVER, 1) == SO_ON); CHECK(step(SAVER, 1) == SO_NOTHING);
    CHECK(step(ACTIVE, 1) == SO_NOTHING); CHECK(step(SAVER, 1) == SO_OFF);

    /* whatever comes in whatever order: "we are dark" means what was sent last is "off", inside an unblocked screensaver */
    srand(1);
    fresh();
    int last = SO_ON;
    for (int i = 0; i < 1000000; i++) {
        in.enabled = rand() % 8 != 0;
        in.away = rand() % 8 == 0;
        in.blocked = rand() % 16 ? NULL : "x";
        in.limit_ms = rand() % 4 ? 0 : 3000;
        int act = step(rand() % 3 ? SAVER : rand() % 8, rand() % 2);
        if (act != SO_NOTHING) last = act;
        CHECK((last == SO_OFF) == c.dark);
        if (c.dark) CHECK(in.state == SAVER && in.enabled && !in.blocked);
    }
    puts("ok");
    return 0;
}
