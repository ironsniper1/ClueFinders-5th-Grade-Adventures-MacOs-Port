/* PC test build of the whole game (src/game.c over src/platform/host): run from the engine folder,
 *   CF5_DATA=/path/to/game CF5_SHOTS=3000,8000 CF5_END=12000 build/cf5-headless ICLUE1.mps
 * and look at the shot_*.bmp files and the log. CF5_TRACE=1 logs every script event.
 * CF5_ITEMS=1:2,3:1 puts items in the backpack first (item:count).
 * CF5_TIMERS=8000 makes the global timers (the tremors) come every 8 s.
 * CF5_PLAYERS=Ann,Bob puts players in the sign-in list.
 * CF5_OVERLAP=1 lists the pictures that covered each other (overlap.c).
 * CF5_WORLD=inGame:1 sets RWorldPort values first (name:number); inGame 1 is the story, 0 a visit;
 * visitedCount.IWS2:1, currentLevel.IWS2:2 and then currentDataset.IWS2:5 set an area's. */
#include "../src/platform/platform.h"
#include "../src/game.h"
#include "../src/script/natives.h"
#include "overlap.h"
#include <stdio.h>
#include <stdlib.h>

extern void (*plat_host_frame)(uint32_t now);
static void overlaps(uint32_t now) { overlap_frame(natives_scene(), now); }

int main(int argc, char **argv)
{
    int r;
    vm_trace = getenv("CF5_TRACE") != NULL;
    if (plat_init(argv[0]) != 0) return 1;
    for (const char *e = getenv("CF5_ITEMS"); e && *e; e++) {
        int item, count, n = 0;
        if (sscanf(e, "%d:%d%n", &item, &count, &n) < 2) break;
        natives_give_item(item, count);
        e += n;
        if (!*e) break;
    }
    for (const char *e = getenv("CF5_WORLD"); e && *e; e++) {
        char name[48];
        int num, n = 0;
        if (sscanf(e, "%47[^:]:%d%n", name, &num, &n) < 2) break;
        natives_give_world(name, num);
        e += n;
        if (!*e) break;
    }
    for (const char *e = getenv("CF5_PLAYERS"); e && *e; ) {
        char name[24];
        int n = 0;
        if (sscanf(e, "%23[^,]%n", name, &n) < 1) break;
        natives_give_player(name);
        e += n;
        if (*e == ',') e++;
    }
    if (getenv("CF5_OVERLAP")) plat_host_frame = overlaps;
    if (getenv("CF5_TIMERS")) natives_test_timers((uint32_t)atol(getenv("CF5_TIMERS")));
    r = game_run(argc > 1 ? argv[1] : "STARTUP.MPS");
    plat_shutdown();
    return r;
}
