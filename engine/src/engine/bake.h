/* Baked cels: a large cel at the bottom of the scene, already drawn over the background, so that showing it is a
 * plain copy. The full-screen water of End and IBA takes 10 to 40 ms to draw from its runs; anim_prepare spreads
 * that over the frames before the cel is due, and a loop is drawn from memory from its second round on. */
#ifndef CF5_BAKE_H
#define CF5_BAKE_H

#include "trinket.h"

typedef struct { uint8_t *pix; rect box; unsigned gen, use; int done; aseq_pos pos; } baked;
/* one per ASEQ file in memory, shared by the animations that play it */
typedef struct bake_bank { struct bake_bank *next; int count; baked *cel; } bake_bank;

#define BAKE_MIN_PIXELS 20000
#define BAKE_MAX_BYTES (7u << 20)

int  bake_bank_init(bake_bank *b, int cels);   /* 0 on success */
void bake_bank_free(bake_bank *b);
void bake_drop_all(void);                      /* memory is short */
/* Works on cel `index`, shown with box `at`, for about *bytes of its data (taken off *bytes). */
void bake_work(bake_bank *b, const aseq *a, int index, const rect *at, const scene *s, size_t *bytes);
/* the picture (its box's width in bytes a row), or NULL if there is none for this place */
const uint8_t *bake_get(bake_bank *b, const aseq *a, int index, const rect *at, const scene *s);

#endif
