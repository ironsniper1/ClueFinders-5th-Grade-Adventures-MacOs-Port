/* The game loop: a scene script (scripts\*.mps) run by the VM, with the engine classes of
 * script/natives.c drawing and sounding the scene.
 * It is the port of WinMain / startup_Main (decomp: WinMain @ 0046d670, startup_Main @ 0044b930): the game starts
 * with STARTUP.MPS, which relays to the sign-in screen. Any other scene can be started for a test. */
#include "game.h"
#include "platform/platform.h"
#include "engine/mixer.h"
#include "save.h"
#include "rsc/files.h"
#include "script/vm.h"
#include "script/natives.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static void log_line(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    printf("cf5: %s", buf);
}

static void *read_all(const char *path, size_t *size)
{
    FILE *f = file_open(path);
    void *buf = NULL;
    long n;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0) {
        buf = malloc((size_t)n);
        if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); buf = NULL; }
        *size = (size_t)n;
    }
    fclose(f);
    return buf;
}

/* load scripts\<name> and run its main thread until it waits; 0 on success */
static int start_script(vm *v, const char *name)
{
    static const char *const state_names[] = { "running", "yielded", "waiting", "idle", "ended" };
    char path[CF5_PATH_MAX];
    size_t size = 0;
    void *data;
    uint32_t now = plat_ticks_ms();
    int st;

    snprintf(path, sizeof path, "%sscripts/%s", plat_data_root(), name);
    data = read_all(path, &size);
    if (!data || vm_load(v, data, size, name) != 0) {
        log_line("cannot load %s\n", path);
        free(data);
        return -1;
    }
    free(data);
    natives_set_time(now);
    st = vm_run(v, now, 200000);
    log_line("%s: main thread %s after %ld instructions\n", name, state_names[st], vm_get_stats(v)->instructions);
    vm_dispatch_events(v);
    return 0;
}

/* Until a button is pressed, the self-test clicks these in turn, so a run with no one at the pad still
 * exercises speech, the Chicken Man's stand-up (eJoniClicked, eSantiagoClicked, eChickenManClicked) and
 * then the right-hand exit (navHotspots.3, eNavHotspotClicked), which walks out and relays to ICLUE2. */
static const char *const self_test_targets[] = { "joni", "santiago", "chickenMan", "navHotspots.3" };
#define SELF_TEST_TARGETS (int)(sizeof self_test_targets / sizeof self_test_targets[0])

/* the screen goes black (app_OnCloseRequest), then the exit movie plays until its end, a button, a key or a second
 * Start+Select. The players are saved meanwhile. */
static void play_exit_movie(int quit_held)
{
    plat_pointer p;
    save_request();
    memset(plat_framebuffer(), 0, CF5_SCREEN_W * CF5_SCREEN_H);
    plat_present();
    if (natives_exit_movie()) {
        for (;;) {
            plat_poll_input(&p);
            if (p.pressed || p.keys || p.key || (p.quit && !quit_held)) { log_line("exit movie skipped\n"); break; }
            quit_held = p.quit;
            natives_update(plat_ticks_ms());
            if (!natives_movie_on()) break;
            mixer_update();
            natives_render(plat_framebuffer());
            save_update();
            plat_present();
        }
    }
    memset(plat_framebuffer(), 0, CF5_SCREEN_W * CF5_SCREEN_H);
    plat_present();
}

int game_run(const char *script)
{
    vm *v;
    plat_pointer p, fake;
    int self_test = 1, next_target = 0, frames = 0, fake_release = 0;
    uint32_t now, next_click, stats_ms;
    unsigned long audio_at_stats = 0;
    uint32_t work_ms = 0, slow[4] = { 0 };  /* for the log: all frames' work, and the slowest one's parts */

    if (mixer_init() != 0) log_line("mixer has no audio output\n");
    vm_log = log_line;
    v = vm_new();
    natives_init(v);
    {
        uint32_t seed = plat_seed();
        if (seed) {
            vm_seed(seed);
            natives_seed(seed ^ 0x5bd1e995u);
            log_line("random numbers start at %lu\n", (unsigned long)seed);
        }
    }
    if (strcasecmp(script, "STARTUP.MPS") == 0) self_test = 0;  /* its targets are IC1's characters */
    else natives_skip_startup();
    if (plat_is_pc()) self_test = 0;  /* a player is there */
    save_start();

    if (start_script(v, script) != 0) return 1;
    now = plat_ticks_ms();
    next_click = now + 4000;
    stats_ms = now + 5000;
    memset(&fake, 0, sizeof fake);
    for (;;) {
        uint32_t t_sound, t_draw, t_end;
        now = plat_ticks_ms();
        natives_set_time(now);
        plat_poll_input(&p);
        if (p.quit) break;
        if (self_test && natives_movie_on()) next_click = now + 4000;
        if (self_test && (p.buttons || p.pressed)) {
            self_test = 0;
            log_line("button pressed, self-test off\n");
        }
        if (self_test) {
            /* a click is a press this frame and a release the next */
            fake.keys = p.keys;
            fake.key = p.key;
            p = fake;
            p.pressed = p.released = 0;
            if (fake_release) { p.released = PLAT_BUTTON_LEFT; p.buttons = 0; fake_release = 0; }
            else if ((int32_t)(now - next_click) >= 0) {
                const char *t = self_test_targets[next_target++ % SELF_TEST_TARGETS];
                if (natives_click_point(t, &p.x, &p.y) == 0) {
                    log_line("%u ms: self-test click on %s at (%d, %d)\n", (unsigned)now, t, p.x, p.y);
                    p.pressed = p.buttons = PLAT_BUTTON_LEFT;
                    fake_release = 1;
                } else {
                    log_line("self-test: no point on %s\n", t);
                }
                next_click = now + 9000;
            }
            fake = p;
        }

        /* the main thread (after "yield" or "wait"), then clicks, the engine, and the events they raised */
        vm_run(v, now, 20000);
        natives_pointer(&p);
        natives_update(now);
        vm_dispatch_events(v);
        save_update();
        if (vm_quit_wanted(v) || natives_quit_wanted()) { log_line("the script quit the game\n"); break; }
        if (vm_relay_target(v)) {
            /* yThread_ServiceAll applies a pending relay after the threads ran: YThread::set kills this
             * script (its heap and objects) and compiles the named one */
            char next[64];
            snprintf(next, sizeof next, "%s", vm_relay_target(v));
            log_line("relay to %s\n", next);
            natives_end_scene();
            if (start_script(v, next) != 0) {
                log_line("%s did not load: the screen stays as it is\n", next);
            }
            self_test = 0;  /* its targets were IC1's characters */
            continue;
        }

        t_sound = plat_ticks_ms();
        mixer_update();
        t_draw = plat_ticks_ms();
        natives_render(plat_framebuffer());
        t_end = plat_ticks_ms();
        work_ms += t_end - now;
        if (t_end - now > slow[0]) {
            slow[0] = t_end - now; slow[1] = t_sound - now; slow[2] = t_draw - t_sound; slow[3] = t_end - t_draw;
        }

        natives_draw_notice(plat_framebuffer());
        natives_draw_cursor(plat_framebuffer(), &p);
        plat_present();
        frames++;
        if ((int32_t)(now - stats_ms) >= 0) {
            unsigned long a = mixer_frames_written();
            const vm_stats *s = vm_get_stats(v);
            log_line("%d frames, %lu audio frames in 5 s; script: %ld instructions, %ld native calls, %ld stubbed, %ld errors\n",
                     frames, a - audio_at_stats, s->instructions, s->native_calls, s->stub_calls, s->errors);
            log_line("work per frame: %lu/100 ms on average, slowest %lu ms (engine %lu, sound %lu, drawing %lu)\n",
                     (unsigned long)(work_ms * 100 / (uint32_t)frames), (unsigned long)slow[0], (unsigned long)slow[1],
                     (unsigned long)slow[2], (unsigned long)slow[3]);
            work_ms = 0;
            memset(slow, 0, sizeof slow);
            audio_at_stats = a;
            stats_ms = now + 5000;
            frames = 0;
        }
    }
    play_exit_movie(p.quit);
    save_finish();
    vm_free(v);
    return 0;
}
