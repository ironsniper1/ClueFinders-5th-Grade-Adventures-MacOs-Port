#include "trinket.h"
#include <string.h>

static int rect_empty(const rect *r) { return r->x0 >= r->x1 || r->y0 >= r->y1; }

static rect rect_and(const rect *a, const rect *b)
{
    rect r = { a->x0 > b->x0 ? a->x0 : b->x0, a->y0 > b->y0 ? a->y0 : b->y0,
               a->x1 < b->x1 ? a->x1 : b->x1, a->y1 < b->y1 ? a->y1 : b->y1 };
    return r;
}

static rect rect_or(const rect *a, const rect *b)
{
    rect r = { a->x0 < b->x0 ? a->x0 : b->x0, a->y0 < b->y0 ? a->y0 : b->y0,
               a->x1 > b->x1 ? a->x1 : b->x1, a->y1 > b->y1 ? a->y1 : b->y1 };
    return r;
}

static const rect screen = { 0, 0, CF5_SCREEN_W, CF5_SCREEN_H };

void scene_init(scene *s, const uint8_t *bg, int bg_w, int bg_h)
{
    memset(s, 0, sizeof *s);
    s->bg = bg;
    s->bg_w = bg_w;
    s->bg_h = bg_h;
    s->view_x = SCENE_VIEW_X;
    s->view_y = SCENE_VIEW_Y;
    scene_invalidate_screen(s, &screen);
}

void scene_add(scene *s, trinket *t)
{
    trinket **pp = &s->first;
    while (*pp && (*pp)->z <= t->z) pp = &(*pp)->next;
    t->next = *pp;
    *pp = t;
    t->scene = s;
    if (trinket_shown(t)) scene_invalidate(s, &t->box);
}

void scene_remove(scene *s, trinket *t)
{
    trinket **pp = &s->first;
    while (*pp && *pp != t) pp = &(*pp)->next;
    if (!*pp) return;
    *pp = t->next;
    t->next = NULL;
    if (trinket_shown(t)) scene_invalidate(s, &t->box);
    if (s->pressed == t) s->pressed = NULL;
    t->scene = NULL;
}

void trinket_set_z(trinket *t, int z)
{
    scene *s = t->scene;
    if (t->z == z) return;
    if (s) scene_remove(s, t);
    t->z = z;
    if (s) scene_add(s, t);
}

void trinket_set_hidden(trinket *t, int hidden)
{
    hidden = hidden != 0;
    if (t->hidden == hidden) return;
    t->hidden = hidden;
    if (t->scene && t->visible) scene_invalidate(t->scene, &t->box);
}

void scene_invalidate(scene *s, const rect *r)
{
    rect v = { r->x0 - s->view_x, r->y0 - s->view_y, r->x1 - s->view_x, r->y1 - s->view_y };
    scene_invalidate_screen(s, &v);
}

void scene_invalidate_screen(scene *s, const rect *r)
{
    rect c = rect_and(r, &screen);
    if (rect_empty(&c)) return;
    /* merge with every rectangle it overlaps, and those the grown one then overlaps: no pixel is drawn twice */
    for (int i = 0; i < s->ndirty; i++) {
        rect both = rect_and(&s->dirty[i], &c);
        if (!rect_empty(&both)) {
            c = rect_or(&s->dirty[i], &c);
            s->dirty[i] = s->dirty[--s->ndirty];
            i = -1;
        }
    }
    if (s->ndirty == SCENE_MAX_DIRTY) {
        /* full: fold everything into one rectangle */
        for (int i = 1; i < s->ndirty; i++) s->dirty[0] = rect_or(&s->dirty[0], &s->dirty[i]);
        s->dirty[0] = rect_or(&s->dirty[0], &c);
        s->ndirty = 1;
        return;
    }
    s->dirty[s->ndirty++] = c;
}

void scene_update(scene *s, uint32_t now_ms)
{
    for (trinket *t = s->first; t; t = t->next)
        if (t->cls->update) t->cls->update(t, now_ms);
}

/* the background at scene (x0, y), n pixels of it */
static void background_row(const scene *s, uint8_t *dst, int x0, int y, int n)
{
    if (s->bg && y >= 0 && y < s->bg_h && x0 >= 0) {
        int avail = s->bg_w - x0;
        if (avail < 0) avail = 0;
        if (avail > n) avail = n;
        if (avail) memcpy(dst, s->bg + y * s->bg_w + x0, (size_t)avail);
        if (avail < n) memset(dst + avail, 0, (size_t)(n - avail));
    } else {
        memset(dst, 0, (size_t)n);
    }
}

void scene_copy_background(const scene *s, uint8_t *dst, const rect *r)
{
    for (int y = r->y0; y < r->y1; y++, dst += r->x1 - r->x0) background_row(s, dst, r->x0, y, r->x1 - r->x0);
}

int scene_at_bottom(const scene *s, const trinket *t, const rect *r)
{
    for (const trinket *u = s->first; u && u != t; u = u->next) {
        rect both = rect_and(&u->box, r);
        if (trinket_shown(u) && u->cls->paint && !rect_empty(&both)) return 0;
    }
    return 1;
}

/* the background in r (screen), and over it pix, the picture of the box b (screen), if there is one */
static void draw_background(const scene *s, uint8_t *fb, const rect *r, const uint8_t *pix, const rect *b)
{
    for (int y = r->y0; y < r->y1; y++) {
        uint8_t *row = fb + y * CF5_SCREEN_W;
        int sy = y + s->view_y, x0, x1;
        if (!pix || y < b->y0 || y >= b->y1) {
            background_row(s, row + r->x0, r->x0 + s->view_x, sy, r->x1 - r->x0);
            continue;
        }
        x0 = b->x0 > r->x0 ? b->x0 : r->x0;
        x1 = b->x1 < r->x1 ? b->x1 : r->x1;
        if (r->x0 < x0) background_row(s, row + r->x0, r->x0 + s->view_x, sy, x0 - r->x0);
        memcpy(row + x0, pix + (y - b->y0) * (b->x1 - b->x0) + (x0 - b->x0), (size_t)(x1 - x0));
        if (x1 < r->x1) background_row(s, row + x1, x1 + s->view_x, sy, r->x1 - x1);
    }
}

void scene_render(scene *s, uint8_t *fb)
{
    for (int i = 0; i < s->ndirty; i++) {
        const rect *r = &s->dirty[i];
        int bottom = 1;  /* nothing drawn yet: the first trinket may bring its own background */
        if (s->black) {
            for (int y = r->y0; y < r->y1; y++) memset(fb + y * CF5_SCREEN_W + r->x0, 0, (size_t)(r->x1 - r->x0));
            continue;
        }
        for (trinket *t = s->first; t; t = t->next) {
            rect sb, both;
            if (!trinket_shown(t) || !t->cls->paint || (s->covered && t->z < s->cover_z)) continue;
            sb.x0 = t->box.x0 - s->view_x; sb.y0 = t->box.y0 - s->view_y;
            sb.x1 = t->box.x1 - s->view_x; sb.y1 = t->box.y1 - s->view_y;
            both = rect_and(&sb, r);
            if (rect_empty(&both)) continue;
            if (bottom) {
                const uint8_t *pix = t->cls->baked ? t->cls->baked(t) : NULL;
                bottom = 0;
                draw_background(s, fb, r, pix, &sb);
                if (pix) continue;
            }
            t->cls->paint(t, fb, &both, s->view_x, s->view_y);
        }
        if (bottom) draw_background(s, fb, r, NULL, NULL);
    }
    s->ndirty = 0;
}

trinket *scene_hit(scene *s, int x, int y)
{
    trinket *hit = NULL;
    /* the list runs bottom to top, so the last match is the topmost */
    for (trinket *t = s->first; t; t = t->next) {
        if (!trinket_shown(t) || !t->touchy) continue;
        if (x < t->box.x0 || x >= t->box.x1 || y < t->box.y0 || y >= t->box.y1) continue;
        if (t->cls->covers && !t->cls->covers(t, x, y)) continue;
        hit = t;
    }
    return hit;
}

void scene_pointer(scene *s, const plat_pointer *p)
{
    int x = p->x + s->view_x, y = p->y + s->view_y;
    if (p->pressed & PLAT_BUTTON_LEFT) {
        s->pressed = scene_hit(s, x, y);
        if (s->pressed && s->pressed->cls->mouse_down) s->pressed->cls->mouse_down(s->pressed, x, y);
    }
    if (p->released & PLAT_BUTTON_LEFT) {
        if (s->pressed && s->pressed->cls->mouse_up) s->pressed->cls->mouse_up(s->pressed, x, y);
        s->pressed = NULL;
    }
}

void trinket_set_box(trinket *t, const rect *r)
{
    if (t->box.x0 == r->x0 && t->box.y0 == r->y0 && t->box.x1 == r->x1 && t->box.y1 == r->y1) return;
    if (t->scene && trinket_shown(t)) scene_invalidate(t->scene, &t->box);
    t->box = *r;
    if (t->scene && trinket_shown(t)) scene_invalidate(t->scene, &t->box);
}

void trinket_set_visible(trinket *t, int visible)
{
    visible = visible != 0;
    if (t->visible == visible) return;
    t->visible = visible;
    if (t->scene && !t->hidden) scene_invalidate(t->scene, &t->box);
}
