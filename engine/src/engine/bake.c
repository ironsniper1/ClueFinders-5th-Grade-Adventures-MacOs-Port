#include "bake.h"
#include <stdlib.h>
#include <string.h>

static bake_bank *banks;
static size_t used;
static unsigned stamp;

static size_t bytes_of(const baked *c) { return (size_t)(c->box.x1 - c->box.x0) * (size_t)(c->box.y1 - c->box.y0); }

static void drop(baked *c)
{
    if (c->pix) used -= bytes_of(c);
    free(c->pix);
    memset(c, 0, sizeof *c);
}

int bake_bank_init(bake_bank *b, int cels)
{
    b->count = cels;
    b->cel = calloc((size_t)(cels > 0 ? cels : 1), sizeof *b->cel);
    if (!b->cel) { b->count = 0; return -1; }
    b->next = banks;
    banks = b;
    return 0;
}

void bake_bank_free(bake_bank *b)
{
    for (int i = 0; i < b->count; i++) drop(&b->cel[i]);
    free(b->cel);
    for (bake_bank **pp = &banks; *pp; pp = &(*pp)->next) if (*pp == b) { *pp = b->next; break; }
    memset(b, 0, sizeof *b);
}

void bake_drop_all(void)
{
    for (bake_bank *b = banks; b; b = b->next) for (int i = 0; i < b->count; i++) drop(&b->cel[i]);
}

/* the least recently used one goes, but none used just now; 0 if there is none */
static int drop_oldest(void)
{
    baked *old = NULL;
    for (bake_bank *b = banks; b; b = b->next)
        for (int i = 0; i < b->count; i++)
            if (b->cel[i].pix && (!old || b->cel[i].use < old->use)) old = &b->cel[i];
    if (!old || stamp - old->use < 4) return 0;
    drop(old);
    return 1;
}

static int same_place(const baked *c, const rect *at, const scene *s)
{
    return c->pix && c->gen == s->bg_gen && c->box.x0 == at->x0 && c->box.y0 == at->y0 && c->box.x1 == at->x1 && c->box.y1 == at->y1;
}

static void draw_on(baked *c, const aseq *a, int index, size_t bytes)
{
    c->done = aseq_draw_part(a, index, c->pix, c->box.x1 - c->box.x0, c->box.y1 - c->box.y0, &c->pos, bytes);
}

void bake_work(bake_bank *b, const aseq *a, int index, const rect *at, const scene *s, size_t *bytes)
{
    baked *c;
    size_t size, from;
    if (index < 0 || index >= b->count) return;
    c = &b->cel[index];
    if (!same_place(c, at, s)) {
        drop(c);
        size = (size_t)(at->x1 - at->x0) * (size_t)(at->y1 - at->y0);
        while (used + size > BAKE_MAX_BYTES) if (!drop_oldest()) return;
        if (!(c->pix = malloc(size))) return;
        c->box = *at;
        c->gen = s->bg_gen;
        used += size;
        scene_copy_background(s, c->pix, at);
        c->use = ++stamp;
    }
    if (c->done) return;
    c->use = ++stamp;
    from = c->pos.at;
    draw_on(c, a, index, *bytes);
    size = from ? c->pos.at - from : *bytes;
    *bytes -= size < *bytes ? size : *bytes;
}

const uint8_t *bake_get(bake_bank *b, const aseq *a, int index, const rect *at, const scene *s)
{
    baked *c;
    if (index < 0 || index >= b->count) return NULL;
    c = &b->cel[index];
    if (!same_place(c, at, s)) return NULL;
    if (!c->done) draw_on(c, a, index, a->size);
    c->use = ++stamp;
    return c->pix;
}
