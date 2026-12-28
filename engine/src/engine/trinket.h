/* Trinkets: the engine's screen objects (decomp: OMTrinket, OMWindow's trinket list).
 * A scene holds a background and a z-ordered list of trinkets, redraws only dirty rectangles
 * (OMTrinket::trInvalidate / trMakePartlyDirty) and sends pointer events to the trinket under the cursor
 * (OMTrinket::covers, mouseDown, mouseUp). */
#ifndef CF5_TRINKET_H
#define CF5_TRINKET_H

#include <stdint.h>
#include "../platform/platform.h"
#include "../rsc/aseq.h"

typedef aseq_clip rect;  /* half-open */

typedef struct trinket trinket;
typedef struct scene scene;

typedef struct {
    /* draws into the 640x480 frame; (dx, dy) is the view origin to subtract from scene coordinates */
    void (*paint)(trinket *t, uint8_t *fb, const rect *clip, int dx, int dy);
    void (*update)(trinket *t, uint32_t now_ms);          /* trUpdate */
    int  (*covers)(trinket *t, int x, int y);              /* NULL: the whole box */
    void (*mouse_down)(trinket *t, int x, int y);
    void (*mouse_up)(trinket *t, int x, int y);
    const uint8_t *(*baked)(trinket *t);                   /* its box already drawn over the background, or NULL (bake.h) */
} trinket_class;

struct trinket {
    const trinket_class *cls;
    scene *scene;
    trinket *next;     /* scene list, lowest z first */
    rect box;          /* in scene coordinates (see scene.view_x) */
    int z;
    int visible;
    int hidden;        /* set by the script (visible kFalse): wins over visible, which animations set as they play */
    int touchy;        /* receives pointer events (trSetTouchy) */
    int cursor, grab;  /* the cursor over it, and while it is held (+0xc8, +0xcc); 0: the OMTrinket default */
    const char *name;  /* for logs */
};

#define SCENE_MAX_DIRTY 32

/* Scene coordinates are the scripts' 672x512 space (kScreenWidth=16+640+16): the 640x480 screen shows
 * scene (16, 16) to (656, 496). */
#define SCENE_VIEW_X 16
#define SCENE_VIEW_Y 16

struct scene {
    trinket *first;
    const uint8_t *bg;  /* 8-bit background, bg_w x bg_h, at scene (0, 0) */
    int view_x, view_y; /* scene point shown at the screen's top-left */
    int bg_w, bg_h;
    unsigned bg_gen;    /* counts the backgrounds set */
    rect dirty[SCENE_MAX_DIRTY];
    int ndirty;
    int black;          /* the screen is black and nothing is drawn (EffectsWindow after goToBlack) */
    int covered, cover_z;  /* a full-screen page lies at cover_z: what is under it is not drawn (twSetZDepth) */
    trinket *pressed;   /* gets mouse_up after mouse_down, like a captured mouse */
};

void scene_init(scene *s, const uint8_t *bg, int bg_w, int bg_h);
void scene_add(scene *s, trinket *t);        /* keeps z order */
void scene_invalidate(scene *s, const rect *r);         /* scene coordinates */
void scene_invalidate_screen(scene *s, const rect *r);  /* screen coordinates */
void scene_update(scene *s, uint32_t now_ms);
void scene_copy_background(const scene *s, uint8_t *dst, const rect *r);  /* r in scene coordinates; black past its edges */
int  scene_at_bottom(const scene *s, const trinket *t, const rect *r);    /* no trinket shown below t touches r */
void scene_render(scene *s, uint8_t *fb);    /* redraws dirty rectangles only */
trinket *scene_hit(scene *s, int x, int y);  /* topmost visible, touchy trinket covering scene (x, y) */
void scene_pointer(scene *s, const plat_pointer *p);  /* p is in screen coordinates */

void trinket_set_box(trinket *t, const rect *r);  /* invalidates old and new area */
void trinket_set_visible(trinket *t, int visible);
void trinket_set_hidden(trinket *t, int hidden);
void trinket_set_z(trinket *t, int z);          /* moves it in the scene's z order */
void scene_remove(scene *s, trinket *t);
static inline int trinket_shown(const trinket *t) { return t->visible && !t->hidden; }

#endif
