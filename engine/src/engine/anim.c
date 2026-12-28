#include "anim.h"
#include <stdlib.h>
#include <string.h>

enum { STEP_END = -1, STEP_LOOP = -2, STEP_PAUSE = -4, STEP_SOUND = -101, STEP_EVENT = -500 };

static int step_count(const anim *a)
{
    return a->own && a->own[a->seq].step ? a->own[a->seq].count : aseq_step_count(&a->a, a->seq);
}

static int get_step(const anim *a, int k, aseq_step *out)
{
    if (!a->own || !a->own[a->seq].step) return aseq_get_step(&a->a, a->seq, k, out);
    if (k < 0 || k >= a->own[a->seq].count) return -1;
    *out = a->own[a->seq].step[k];
    return 0;
}

static void anim_paint(trinket *t, uint8_t *fb, const rect *clip, int dx, int dy)
{
    anim *a = (anim *)t;
    if (a->cel >= 0) aseq_draw_cel(&a->a, a->cel, fb, CF5_SCREEN_W, CF5_SCREEN_H, t->box.x0 - dx, t->box.y0 - dy, clip);
}

static int anim_covers(trinket *t, int x, int y)
{
    anim *a = (anim *)t;
    return a->cel >= 0 && aseq_cel_opaque_at(&a->a, a->cel, x - t->box.x0, y - t->box.y0);
}

static void anim_mouse_down(trinket *t, int x, int y)
{
    anim *a = (anim *)t;
    (void)x; (void)y;
    if (a->on_click) a->on_click(a);
}

/* processFrame: show step k's cel at the registration point plus the step offset */
static void show_step(anim *a, const aseq_step *s)
{
    aseq_cel c;
    rect r;
    const rect *b = &a->t.box;
    if (aseq_cel_info(&a->a, s->cel, &c) != 0) return;
    r.x0 = a->reg_x + s->x;
    r.y0 = a->reg_y + s->y;
    r.x1 = r.x0 + c.width;
    r.y1 = r.y0 + c.height;
    if (s->cel == a->cel && a->t.visible && b->x0 == r.x0 && b->y0 == r.y0 && b->x1 == r.x1 && b->y1 == r.y1) return;
    if (s->cel != a->cel && a->t.scene && trinket_shown(&a->t)) scene_invalidate(a->t.scene, &a->t.box);
    a->cel = s->cel;
    trinket_set_box(&a->t, &r);
    trinket_set_visible(&a->t, 1);
    if (a->t.scene && trinket_shown(&a->t)) scene_invalidate(a->t.scene, &a->t.box);
}

/* getMSecPerFrame: 1000/fps, or with fps 0 the step's own duration */
static int msec_per_frame(const anim *a, const aseq_step *s)
{
    if (a->a.fps) return 1000 / a->a.fps;
    return s && s->cel >= 0 ? s->extra : 0;
}

#define TICK_MS 125
static uint32_t tick, tick_next;  /* the time of this tick and of the next one */
static int tick_due;

void anim_clock(uint32_t now_ms)
{
    tick_due = (int32_t)(now_ms - tick_next) >= 0;
    if (!tick_due) return;
    tick = tick_next + (now_ms - tick_next) / TICK_MS * TICK_MS;
    tick_next = tick + TICK_MS;
}

static void anim_update(trinket *t, uint32_t now)
{
    anim *a = (anim *)t;
    int n = step_count(a);
    aseq_step s;

    int ms;

    (void)now;
    if (!tick_due || a->state != ANIM_PLAYING || (a->timed && (int32_t)(tick - a->next_ms) < 0)) return;
    if (a->held) { a->held = 0; if (a->pos > 0) a->pos--; }
    ms = msec_per_frame(a, get_step(a, a->pos, &s) == 0 ? &s : NULL);
    if (ms <= 0) ms = TICK_MS;
    if (!a->timed) { a->timed = 1; a->next_ms = tick + (uint32_t)ms; }
    else while ((int32_t)(a->next_ms - tick) < 0) a->next_ms += (uint32_t)ms;

    /* Run command steps until a cel is shown or playback stops; bounded so a bad file can't hang us. */
    for (int guard = 0; guard < 4 * n + 8; guard++) {
        if (a->pos >= n || get_step(a, a->pos, &s) != 0) {
            s.cel = STEP_END;
            s.x = s.y = s.extra = 0;
        }
        if (s.cel >= 0) {
            show_step(a, &s);
            a->pos++;
            if (a->on_frame) a->on_frame(a);
            return;
        }
        switch (s.cel) {
        case STEP_SOUND:
            /* soundSync: the frames wait for the sound to start, and go on at the next tick */
            a->pos++;
            if (a->sound_on && a->on_sound && a->on_sound(a, s.extra)) return;
            continue;
        case STEP_PAUSE:
            a->pos++;
            if (a->repeat == 0) { a->state = ANIM_PAUSED; return; }
            continue;
        case STEP_END:
            if (a->repeat == 0) {
                a->state = ANIM_STOPPED;
                trinket_set_visible(&a->t, 0);
                a->pos = 0;
                return;
            }
            /* with repeats left, the end works like a loop */
            /* fall through */
        case STEP_LOOP:
            if (a->repeat == 1) {
                /* last time through: pause and hold the last cel shown */
                a->repeat = 0;
                a->state = ANIM_PAUSED;
                while (a->pos > 0) {
                    aseq_step b;
                    a->pos--;
                    if (get_step(a, a->pos, &b) == 0 && b.cel >= 0) { a->pos++; a->held = 1; break; }
                }
                return;
            }
            a->pos = 0;
            if (a->repeat > 0) a->repeat--;
            continue;
        default:
            if (s.cel <= STEP_EVENT && a->on_event) a->on_event(a, s.cel, s.extra);
            a->pos++;
            continue;
        }
    }
    a->state = ANIM_STOPPED;  /* only command steps, no cel: nothing to play */
}

static const uint8_t *anim_baked(trinket *t)
{
    anim *a = (anim *)t;
    return a->bank && a->cel >= 0 ? bake_get(a->bank, &a->a, a->cel, &t->box, t->scene) : NULL;
}

static const trinket_class anim_class = { anim_paint, anim_update, anim_covers, anim_mouse_down, NULL, anim_baked };

#define PREPARE_BYTES 60000  /* of cel data in a frame: about 4 ms */

void anim_prepare(scene *s)
{
    size_t left = PREPARE_BYTES;
    if (tick_due || s->black || s->covered || !s->bg) return;
    for (trinket *t = s->first; t && left; t = t->next) {
        anim *a = (anim *)t;
        aseq_step st;
        aseq_cel c;
        rect r;
        int k, n;
        if (t->cls != &anim_class || !a->bank || a->state != ANIM_PLAYING || !trinket_shown(t)) continue;
        n = step_count(a);
        k = a->held && a->pos > 0 ? a->pos - 1 : a->pos;
        st.cel = STEP_END;
        for (int guard = 0; guard <= n; guard++) {
            if (get_step(a, k, &st) != 0) st.cel = STEP_END;
            if (st.cel >= 0) break;
            k = st.cel == STEP_LOOP || st.cel == STEP_END ? 0 : k + 1;
        }
        if (st.cel < 0 || aseq_cel_info(&a->a, st.cel, &c) != 0 || c.width * c.height < BAKE_MIN_PIXELS) continue;
        r.x0 = a->reg_x + st.x;
        r.y0 = a->reg_y + st.y;
        r.x1 = r.x0 + c.width;
        r.y1 = r.y0 + c.height;
        if (scene_at_bottom(s, t, &r)) bake_work(a->bank, &a->a, st.cel, &r, s, &left);
    }
}

int anim_init(anim *a, void *data, size_t size, int z, const char *name)
{
    memset(a, 0, sizeof *a);
    if (aseq_parse(&a->a, data, size) != 0 || a->a.seq_count < 1) return -1;
    a->data = data;
    a->t.cls = &anim_class;
    a->t.z = z;
    a->t.touchy = 1;
    a->t.name = name;
    a->cel = -1;
    a->sound_on = 1;
    anim_set_sequence(a, 0);
    return 0;
}

void anim_free(anim *a)
{
    if (a->own) for (int i = 0; i < a->a.seq_count; i++) free(a->own[i].step);
    free(a->own);
    a->own = NULL;
    free(a->data);
    a->data = NULL;
}

void anim_set_sequence(anim *a, int seq)
{
    if (seq < 0) seq = 0;
    if (seq >= a->a.seq_count) seq = a->a.seq_count - 1;
    a->seq = seq;
    a->pos = 0;
    aseq_seq_reg(&a->a, seq, &a->reg_x, &a->reg_y);
}

/* The first step of most sequences is a -4 pause: an animation waits there until it is played.
 * Playing a stopped animation shows its first frame at once and starts there; a paused one goes on where it waits. */
void anim_play(anim *a, int repeat)
{
    if (a->state == ANIM_PLAYING) { if (repeat < 0) a->repeat = repeat; return; }
    a->repeat = repeat;
    if (a->state == ANIM_STOPPED) { a->cel = -1; anim_show_first_frame(a); }
    a->state = ANIM_PLAYING;
    a->timed = 0;
}

void anim_unpause(anim *a)
{
    if (a->state != ANIM_PAUSED) return;
    a->state = ANIM_PLAYING;
    a->timed = 0;
}

int anim_is_playing(const anim *a) { return a->state == ANIM_PLAYING; }

void anim_stop(anim *a)
{
    a->state = ANIM_STOPPED;
    a->pos = 0;
    a->held = 0;
    trinket_set_visible(&a->t, 0);
}
void anim_pause(anim *a)
{
    if (a->state == ANIM_PLAYING) a->state = ANIM_PAUSED;
}

void anim_show_first_frame(anim *a)
{
    int n = step_count(a);
    aseq_step s;
    for (int k = 0; k < n; k++)
        if (get_step(a, k, &s) == 0 && s.cel >= 0) {
            show_step(a, &s);
            a->pos = k + 1;
            a->held = 1;
            a->state = ANIM_PAUSED;
            return;
        }
}

void anim_begin(anim *a)
{
    aseq_step s;
    a->repeat = 0;
    anim_show_first_frame(a);
    if (get_step(a, 0, &s) == 0 && s.cel != STEP_PAUSE) { a->state = ANIM_PLAYING; a->timed = 0; }
}

void anim_set_steps(anim *a, aseq_step *step, int count)
{
    if (!a->own && !(a->own = calloc((size_t)a->a.seq_count, sizeof *a->own))) { free(step); return; }
    free(a->own[a->seq].step);
    a->own[a->seq].step = step;
    a->own[a->seq].count = count;
    a->pos = 0;
    a->held = 0;
}

/* insertSeqEntry: the step goes in before frame n's, or before the sequence's end if there are fewer frames.
 * The engine steps over it when it lands where playback is now: the step on screen for one that was set to
 * its frame, else the next one. */
void anim_attach_sound(anim *a, int sound_id, int n)
{
    int count = step_count(a), at = -1;
    aseq_step s, *list;
    if (n == -1) n = anim_get_frame(a);
    if (n <= 0) return;
    while (at + 1 < count) {
        if (get_step(a, ++at, &s) != 0 || s.cel == STEP_END) break;
        if (s.cel >= 0 && --n == 0) break;
    }
    if (at < 0 || !(list = malloc((size_t)(count + 1) * sizeof *list))) return;
    if (!a->own && !(a->own = calloc((size_t)a->a.seq_count, sizeof *a->own))) { free(list); return; }
    for (int k = 0; k < count; k++) get_step(a, k, &list[k < at ? k : k + 1]);
    list[at].x = list[at].y = 0;
    list[at].cel = STEP_SOUND;
    list[at].extra = sound_id;
    free(a->own[a->seq].step);
    a->own[a->seq].step = list;
    a->own[a->seq].count = count + 1;
    if (at < a->pos || (at == a->pos && !a->held)) a->pos++;
}

int anim_frame_count(const anim *a)
{
    int n = step_count(a), frames = 0;
    aseq_step s;
    for (int k = 0; k < n; k++) if (get_step(a, k, &s) == 0 && s.cel >= 0) frames++;
    return frames;
}

/* the frame on screen: pos is one past the step last shown */
int anim_get_frame(const anim *a)
{
    int frames = 0;
    aseq_step s;
    if (a->cel < 0) return 0;
    for (int k = 0; k < a->pos; k++) if (get_step(a, k, &s) == 0 && s.cel >= 0) frames++;
    return frames;
}

void anim_set_frame(anim *a, int n)
{
    int count = step_count(a), last = -1;
    aseq_step s, ls;
    if (n <= 0) return;
    /* the n-th cel step; past the end, the last one */
    for (int k = 0; k < count; k++) {
        if (get_step(a, k, &s) != 0 || s.cel < 0) continue;
        last = k;
        ls = s;
        if (--n == 0) break;
    }
    if (last < 0) return;
    show_step(a, &ls);
    a->pos = last + 1;
    a->held = 1;
    a->state = ANIM_PAUSED;
}

void anim_offset(anim *a, int dx, int dy)
{
    rect r = a->t.box;
    if (!dx && !dy) return;
    a->reg_x += dx;
    a->reg_y += dy;
    r.x0 += dx; r.x1 += dx; r.y0 += dy; r.y1 += dy;
    trinket_set_box(&a->t, &r);
}