#include "natives.h"
#include "../rsc/files.h"
#include "../engine/anim.h"
#include "../engine/mixer.h"
#include "../engine/soundbank.h"
#include "../engine/nfnt.h"
#include "../engine/movie.h"
#include "../rsc/ne.h"
#include "../rsc/aseq.h"
#include "../save.h"
#include <stdarg.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static vm *V;
static scene SC;
static uint8_t *bg;
static uint32_t NOW;
static uint32_t rng = 20261220u;

void natives_seed(uint32_t seed) { rng = seed; }

static int rand_between(int lo, int hi)
{
    rng = rng * 1103515245u + 12345u;
    return hi > lo ? lo + (int)((rng >> 8) % (uint32_t)(hi - lo + 1)) : lo;
}

static int same_name(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x != y) return 0;
    }
    return *a == *b;
}

static int arg_int(int argc, const value *argv, int k, int dflt) { return k < argc && argv[k].t != VAL_NONE ? (int)val_num(&argv[k]) : dflt; }
static const char *arg_text(int argc, const value *argv, int k, char *buf, size_t n)
{
    return k < argc ? val_text(&argv[k], buf, n) : "";
}

/* the script's "event" properties hold a procedure name: post it with the object as RECEIVER */
static void fire(vm_obj *o, const char *prop)
{
    value h = { VAL_NONE, 0, 0, NULL, NULL };
    if (o && vm_obj_prop(V, o, prop, &h) == 0 && h.t == VAL_STR && h.s[0]) vm_post_event(V, h.s, o);
    val_free(&h);
}

static void once(const char *what)
{
    static char seen[64][48];
    static int n;
    for (int i = 0; i < n; i++) if (strcmp(seen[i], what) == 0) return;
    if (n < 64) snprintf(seen[n++], sizeof seen[0], "%s", what);
    vm_log("natives: %s (not done yet)\n", what);
}

/* ---------------------------------------------------------------- resource DLLs */

#define MAX_DLLS 32
static struct { char name[32]; ne_archive a; int open, active, permanent; } dlls[MAX_DLLS];
static int ndlls;

void natives_activate_dll(const char *name, int permanent)
{
    char path[CF5_PATH_MAX];
    int i;
    for (i = 0; i < ndlls; i++) if (same_name(dlls[i].name, name)) break;
    if (i == ndlls) {
        if (ndlls == MAX_DLLS) { vm_log("natives: too many DLLs for %s\n", name); return; }
        snprintf(dlls[i].name, sizeof dlls[i].name, "%s", name);
        snprintf(path, sizeof path, "%sRSC/%s", plat_data_root(), name);
        if (ne_open(&dlls[i].a, path) != 0) {
            vm_log("natives: cannot open RSC/%s\n", name);
            return;
        }
        dlls[i].open = 1;
        ndlls++;
    }
    dlls[i].active = 1;
    dlls[i].permanent |= permanent;
}

/* RResourcePort::deactivateDLL: the file closes and its slot is freed (the order of the rest is kept) */
static void close_dll(int i)
{
    if (dlls[i].open) ne_close(&dlls[i].a);
    for (int k = i; k + 1 < ndlls; k++) dlls[k] = dlls[k + 1];
    ndlls--;
}

/* where the active DLLs have a resource: the DLL's number, or -1 */
static int find_res(const char *type, int id, const ne_entry **e)
{
    for (int i = 0; i < ndlls; i++) {
        if (!dlls[i].open || !dlls[i].active) continue;
        *e = ne_find(&dlls[i].a, type, (uint16_t)id);
        if (*e) return i;
    }
    return -1;
}

static int afiles_trim(size_t keep);

static void *load_res(const char *type, int id, size_t *size)
{
    const ne_entry *e;
    int i = find_res(type, id, &e);
    void *p;
    if (i < 0) return NULL;
    *size = e->length;
    p = ne_load(&dlls[i].a, e);
    if (p) return p;
    /* no memory: give up what is only kept in case */
    bake_drop_all();
    afiles_trim(0);
    return ne_load(&dlls[i].a, e);
}

/* The ASEQ files in memory, shared by the animations that play them. The last ones used stay a while: End's
 * script starts its water (5014, 1.8 MB) anew every 3/4 s. */
typedef struct afile {
    struct afile *next;
    char dll[32];
    int id, refs;
    unsigned use;
    uint8_t *data;
    size_t size;
    bake_bank bank;
} afile;
static afile *afiles;
static unsigned afile_clock;
#define AFILES_KEEP (4u << 20)

/* files not in use go, oldest first, until at most keep bytes of them are left; how many went */
static int afiles_trim(size_t keep)
{
    int gone = 0;
    for (;;) {
        afile **old = NULL, *f;
        size_t total = 0;
        for (afile **pp = &afiles; *pp; pp = &(*pp)->next) {
            if ((*pp)->refs) continue;
            total += (*pp)->size;
            if (!old || (*pp)->use < (*old)->use) old = pp;
        }
        if (!old || total <= keep) return gone;
        f = *old;
        *old = f->next;
        bake_bank_free(&f->bank);
        free(f->data);
        free(f);
        gone++;
    }
}

static afile *afile_get(int id)
{
    const ne_entry *e;
    int i = find_res("ASEQ", id, &e);
    afile *f;
    if (i < 0) return NULL;
    for (f = afiles; f; f = f->next) if (f->id == id && same_name(f->dll, dlls[i].name)) break;
    if (!f) {
        if (!(f = calloc(1, sizeof *f))) return NULL;
        if (!(f->data = load_res("ASEQ", id, &f->size))) { free(f); return NULL; }
        snprintf(f->dll, sizeof f->dll, "%s", dlls[i].name);
        f->id = id;
        f->next = afiles;
        afiles = f;
    }
    f->refs++;
    f->use = ++afile_clock;
    return f;
}

static void afile_release(afile *f)
{
    if (--f->refs == 0) afiles_trim(AFILES_KEEP);
}

/* ---------------------------------------------------------------- animations */

typedef struct character character;
typedef struct ranim {
    anim a;
    char name[24];
    int id;
    afile *file;          /* its data, or NULL if it has its own */
    vm_obj *obj;          /* RAnimation object, or NULL for a character's layer */
    character *ch;        /* the character it belongs to */
    int script_paused;    /* paused by "pause": "resume" continues it */
    struct pbutton *btn;  /* the RPButton it draws */
    struct { int id, voice; } snd[4];  /* the sounds an RAnimation object has played */
} ranim;

static void character_clicked(character *c);
static void pbutton_down(struct pbutton *b);

static void ranim_clicked(anim *a)
{
    ranim *r = (ranim *)a;
    if (r->ch) character_clicked(r->ch);
    else if (r->btn) pbutton_down(r->btn);
    else if (r->obj) fire(r->obj, "mouseDown");
}

enum { SND_STOP, SND_PAUSE, SND_RESUME };

/* An OMAnimation owns its sounds: they stop when it is paused, set to a frame or dropped, and wait while it
 * is suspended. Done for the script's own RAnimations only (snd is empty in the others). */
static void ranim_sounds(ranim *r, int what)
{
    if (!r) return;
    for (int i = 0; i < 4; i++) {
        if (!r->snd[i].id) continue;
        if (what == SND_STOP) { mixer_stop_voice(r->snd[i].voice, r->snd[i].id); r->snd[i].id = 0; }
        else mixer_pause_voice(r->snd[i].voice, r->snd[i].id, what == SND_PAUSE);
    }
}

/* one started again while it plays starts over (OMWaveSound::Play stops it first) */
static int ranim_sound(anim *a, int id)
{
    ranim *r = (ranim *)a;
    int i, v;
    if (!r->obj) return soundbank_play(id) >= 0;
    for (i = 0; i < 3 && r->snd[i].id && r->snd[i].id != id; i++) ;
    if (r->snd[i].id == id) mixer_stop_voice(r->snd[i].voice, id);
    v = soundbank_play(id);
    r->snd[i].id = v >= 0 ? id : 0;
    r->snd[i].voice = v;
    return v >= 0;
}

/* frameNotification: the script's frameNotify runs for each frame shown while the animation plays */
static void ranim_frame(anim *a) { fire(((ranim *)a)->obj, "frameNotify"); }

static ranim *ranim_ready(ranim *r, int id)
{
    r->id = id;
    r->a.on_click = ranim_clicked;
    r->a.on_sound = ranim_sound;
    r->a.t.cursor = r->a.t.grab = 4061;  /* anim_SetDefaultAOCursor */
    scene_add(&SC, &r->a.t);
    return r;
}

/* takes over data */
static ranim *ranim_from(void *data, size_t size, int id, int z)
{
    ranim *r = calloc(1, sizeof *r);
    snprintf(r->name, sizeof r->name, "ASEQ %d", id);
    if (anim_init(&r->a, data, size, z, r->name) != 0) { free(data); free(r); return NULL; }
    return ranim_ready(r, id);
}

static ranim *ranim_load(int id, int z)
{
    afile *f = afile_get(id);
    ranim *r;
    if (!f) { vm_log("natives: ASEQ %d not found\n", id); return NULL; }
    r = calloc(1, sizeof *r);
    snprintf(r->name, sizeof r->name, "ASEQ %d", id);
    if (anim_init(&r->a, f->data, f->size, z, r->name) != 0) { free(r); afile_release(f); return NULL; }
    r->file = f;
    if (f->bank.cel || bake_bank_init(&f->bank, r->a.a.cel_count) == 0) r->a.bank = &f->bank;
    return ranim_ready(r, id);
}

static void ranim_free(ranim *r)
{
    if (!r) return;
    ranim_sounds(r, SND_STOP);
    if (r->a.t.scene) scene_remove(r->a.t.scene, &r->a.t);
    if (r->file) r->a.data = NULL;
    anim_free(&r->a);
    if (r->file) afile_release(r->file);
    free(r);
}

/* play once and hold the last frame (repeat 1), or n times / forever */
static void ranim_play(ranim *r, int repeat)
{
    anim_play(&r->a, repeat);
    r->script_paused = 0;
}

/* A new animation (anim_InitFromASEQ) is running with no repeats: it plays through once. One that opens
 * with a pause step shows its first frame and waits there (anim_StartSequence: setFrame(1)). */
static void ranim_begin(ranim *r)
{
    anim_begin(&r->a);
}

static void ranim_pause(ranim *r) { if (r && anim_is_playing(&r->a)) { anim_pause(&r->a); r->script_paused = 1; } }
static void ranim_resume(ranim *r)
{
    if (r && r->script_paused) anim_unpause(&r->a);
    if (r) r->script_paused = 0;
}

static int trinket_set_common(trinket *t, const char *prop, const value *val)
{
    if (strcmp(prop, "z") == 0) { trinket_set_z(t, (int)val_num(val)); return VM_OK; }
    if (strcmp(prop, "touchy") == 0) { t->touchy = val_num(val) != 0; return VM_OK; }
    if (strcmp(prop, "visible") == 0) { trinket_set_hidden(t, val_num(val) == 0); return VM_OK; }
    if (strcmp(prop, "movable") == 0) return VM_PROP_STORE;  /* dragging is not ported yet */
    return VM_UNKNOWN;
}

static int trinket_get_common(trinket *t, const char *prop, value *out)
{
    if (strcmp(prop, "x") == 0) { val_int(out, t->box.x0); return VM_OK; }
    if (strcmp(prop, "y") == 0) { val_int(out, t->box.y0); return VM_OK; }
    if (strcmp(prop, "width") == 0) { val_int(out, t->box.x1 - t->box.x0); return VM_OK; }
    if (strcmp(prop, "height") == 0) { val_int(out, t->box.y1 - t->box.y0); return VM_OK; }
    if (strcmp(prop, "visible") == 0) { val_int(out, !t->hidden); return VM_OK; }
    if (strcmp(prop, "z") == 0) { val_int(out, t->z); return VM_OK; }
    if (strcmp(prop, "touchy") == 0) { val_int(out, t->touchy); return VM_OK; }
    return VM_UNKNOWN;
}

/* setAOCursor id [id while held] */
static int set_cursors(int *cursor, int *grab, int argc, const value *argv)
{
    int id = arg_int(argc, argv, 0, 0), held = arg_int(argc, argv, 1, 0);
    if (!id) return VM_OK;
    *cursor = id;
    *grab = held ? held : id;
    return VM_OK;
}

static int is_handler(const char *p)
{
    return strcmp(p, "mouseDown") == 0 || strcmp(p, "mouseUp") == 0 || strcmp(p, "dblClick") == 0 ||
           strcmp(p, "userData") == 0 || strcmp(p, "finished") == 0 || strcmp(p, "frameNotify") == 0 ||
           strcmp(p, "tag") == 0;
}

/* RAnimation <id> or RAnimation <x> <y> <id> (RAnimation::factory; x, y 11111 = the file's own position) */
static int ranimation_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    int id = argc >= 3 ? arg_int(argc, argv, 2, 0) : arg_int(argc, argv, 0, 0);
    ranim *r = ranim_load(id, 0);
    (void)v;
    if (!r) return -1;
    r->obj = o;
    o->data = r;
    if (argc >= 3) {
        int x = arg_int(argc, argv, 0, 11111), y = arg_int(argc, argv, 1, 11111);
        if (x != 11111) r->a.reg_x = x;
        if (y != 11111) r->a.reg_y = y;
    }
    ranim_begin(r);
    return 0;
}

static void multi_forget(vm_obj *o);  /* below: a trinket that goes away leaves its OMMultiTrinket */
static void actions_forget(const ranim *r);  /* below: PlayAnimAction's handle goes empty */
static void ranimation_destroy(vm *v, vm_obj *o) { (void)v; multi_forget(o); actions_forget(o->data); ranim_free(o->data); o->data = NULL; }

/* RAnimation::RAnimation(const&): a second animation of the same resource, in the same place and state */
static int ranimation_copy(vm *v, vm_obj *o, const vm_obj *src)
{
    const ranim *s = src->data;
    ranim *r;
    (void)v;
    if (!s || !(r = ranim_load(s->id, s->a.t.z))) return -1;
    r->obj = o;
    o->data = r;
    r->a.reg_x = s->a.reg_x;
    r->a.reg_y = s->a.reg_y;
    r->a.t.touchy = s->a.t.touchy;
    ranim_begin(r);
    if (s->a.cel >= 0) anim_set_frame(&r->a, anim_get_frame(&s->a));
    trinket_set_hidden(&r->a.t, s->a.t.hidden);
    r->a.repeat = s->a.repeat;
    if (anim_is_playing(&s->a)) ranim_play(r, s->a.repeat);
    return 0;
}

static int ranimation_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    ranim *r = o->data;
    (void)v; (void)argc; (void)argv;
    if (!r) return VM_OK;
    /* the count of repeats is the animation's own (OMAnimation::repeatCount): play goes on with what is left,
     * and one set going "forever" stays so */
    if (strcmp(m, "play") == 0) { ranim_play(r, r->a.repeat); return VM_OK; }
    if (strcmp(m, "forever") == 0) { ranim_play(r, -1); return VM_OK; }
    if (strcmp(m, "pause") == 0) { ranim_pause(r); ranim_sounds(r, SND_STOP); return VM_OK; }
    if (strcmp(m, "resume") == 0) { ranim_resume(r); return VM_OK; }
    if (strcmp(m, "attachSound") == 0) { anim_attach_sound(&r->a, arg_int(argc, argv, 1, 0), arg_int(argc, argv, 0, 0)); return VM_OK; }
    if (strcmp(m, "offset") == 0) { anim_offset(&r->a, arg_int(argc, argv, 0, 0), arg_int(argc, argv, 1, 0)); return VM_OK; }
    if (strcmp(m, "setAOCursor") == 0) return set_cursors(&r->a.t.cursor, &r->a.t.grab, argc, argv);
    return VM_UNKNOWN;
}

static int ranimation_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    ranim *r = o->data;
    int k;
    (void)v;
    if (is_handler(p)) return VM_PROP_STORE;
    if (!r) return VM_OK;
    if (strcmp(p, "repeatCount") == 0) { r->a.repeat = (int)val_num(val); return VM_OK; }
    if (strcmp(p, "frameNotification") == 0) { r->a.on_frame = val_num(val) != 0 ? ranim_frame : NULL; return VM_OK; }
    if (strcmp(p, "frame") == 0) {
        anim_set_frame(&r->a, (int)val_num(val));
        if (val_num(val) > 0) ranim_sounds(r, SND_STOP);
        r->script_paused = 0;
        return VM_OK;
    }
    /* trSetXY: the animation's location, the registration point its steps are offset from (as the
     * x, y of "RAnimation x y id") */
    if (strcmp(p, "x") == 0) { anim_offset(&r->a, (int)val_num(val) - r->a.reg_x, 0); return VM_OK; }
    if (strcmp(p, "y") == 0) { anim_offset(&r->a, 0, (int)val_num(val) - r->a.reg_y); return VM_OK; }
    k = trinket_set_common(&r->a.t, p, val);
    /* shown while it has no frame yet: show its first one */
    if (k == VM_OK && strcmp(p, "visible") == 0 && val_num(val) != 0 && r->a.cel < 0) anim_show_first_frame(&r->a);
    return k;
}

static int ranimation_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    ranim *r = o->data;
    (void)v; (void)argc; (void)argv;
    if (is_handler(p)) return VM_PROP_STORE;
    if (!r) { val_int(out, 0); return VM_OK; }
    if (strcmp(p, "frame") == 0) { val_int(out, anim_get_frame(&r->a)); return VM_OK; }
    if (strcmp(p, "frameCount") == 0) { val_int(out, anim_frame_count(&r->a)); return VM_OK; }
    if (strcmp(p, "frameNotification") == 0) { val_int(out, r->a.on_frame != NULL); return VM_OK; }
    return trinket_get_common(&r->a.t, p, out);
}

static const vm_class c_ranimation = { "RAnimation", ranimation_create, ranimation_destroy, ranimation_play, ranimation_set, ranimation_get, ranimation_copy };

/* ---------------------------------------------------------------- RHotSpot */

typedef struct { trinket t; vm_obj *obj; } hotspot;

static void hotspot_mouse_down(trinket *t, int x, int y) { (void)x; (void)y; fire(((hotspot *)t)->obj, "mouseDown"); }
static const trinket_class hotspot_class = { NULL, NULL, NULL, hotspot_mouse_down, NULL };

/* RHotSpot x1 y1 x2 y2 [z] (scene coordinates) */
static int hotspot_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    hotspot *h = calloc(1, sizeof *h);
    (void)v;
    h->t.cls = &hotspot_class;
    h->t.box.x0 = arg_int(argc, argv, 0, 0);
    h->t.box.y0 = arg_int(argc, argv, 1, 0);
    h->t.box.x1 = arg_int(argc, argv, 2, 0);
    h->t.box.y1 = arg_int(argc, argv, 3, 0);
    h->t.z = arg_int(argc, argv, 4, 0);
    h->t.visible = 1;
    h->t.touchy = 1;
    h->t.name = "RHotSpot";
    h->obj = o;
    o->data = h;
    if (vm_trace) vm_log("RHotSpot (%d,%d)-(%d,%d) z %d from %d args\n", h->t.box.x0, h->t.box.y0, h->t.box.x1, h->t.box.y1, h->t.z, argc);
    scene_add(&SC, &h->t);
    return 0;
}

static void hotspot_destroy(vm *v, vm_obj *o)
{
    hotspot *h = o->data;
    (void)v;
    if (h && h->t.scene) scene_remove(h->t.scene, &h->t);
    free(h);
    o->data = NULL;
}

static int hotspot_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    hotspot *h = o->data;
    (void)v;
    if (strcmp(m, "setAOCursor") != 0) return VM_UNKNOWN;
    return h ? set_cursors(&h->t.cursor, &h->t.grab, argc > 1 ? 1 : argc, argv) : VM_OK;  /* one for both */
}

static int hotspot_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    hotspot *h = o->data;
    (void)v;
    if (is_handler(p) || strcmp(p, "outlined") == 0) return VM_PROP_STORE;
    return h ? trinket_set_common(&h->t, p, val) : VM_OK;
}

static int hotspot_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    hotspot *h = o->data;
    (void)v; (void)argc; (void)argv;
    if (is_handler(p)) return VM_PROP_STORE;
    if (!h) { val_int(out, 0); return VM_OK; }
    return trinket_get_common(&h->t, p, out);
}

static const vm_class c_hotspot = { "RHotSpot", hotspot_create, hotspot_destroy, hotspot_play, hotspot_set, hotspot_get };

/* ---------------------------------------------------------------- RCharacter */

#define CH_SPEECH 4
#define CH_GROUPS 4
#define CH_FIDGETS 6
#define CH_ANIMS 12
enum { CH_SETTLED, CH_SPEAKING, CH_ANIM };

struct character {
    vm_obj *obj;
    int z, hidden, touchy, paused, animate_settled;
    int reg_speech, reg_fidgets, reg_anims;  /* register...ToSettle: these layers are put where the set pose is */
    ranim *set;
    int set_off;                 /* it speaks or plays an animation: the set pose is hidden (and runs on) */
    struct { ranim *r; int zoff, lips; } speech[CH_SPEECH];  /* lips: moves by the speech's lip data */
    int nspeech;
    struct {
        int min_s, max_s, n;
        uint32_t next;
        ranim *f[CH_FIDGETS];
        int hides[CH_FIDGETS];   /* the set pose is hidden while it plays */
        unsigned used;           /* each fidget of a group plays once before one comes again */
    } group[CH_GROUPS];
    ranim *fidget;               /* the one playing (one at a time over all groups) */
    int fidget_group, fidget_hides;
    ranim *anims[CH_ANIMS];  /* loaded by playAnim, kept for the next time */
    int nanims;
    ranim *cur;              /* the playAnim animation on screen */
    int state, wave, settle_after;
};

static void ch_each(character *c, void (*fn)(ranim *r, character *c))
{
    if (c->set) fn(c->set, c);
    for (int i = 0; i < c->nspeech; i++) fn(c->speech[i].r, c);
    for (int g = 0; g < CH_GROUPS; g++) for (int k = 0; k < c->group[g].n; k++) fn(c->group[g].f[k], c);
    for (int i = 0; i < c->nanims; i++) fn(c->anims[i], c);
}

static ranim *ch_layer(character *c, int id, int z)
{
    ranim *r = ranim_load(id, z);
    if (!r) return NULL;
    r->ch = c;
    r->a.t.touchy = c->touchy;
    r->a.t.hidden = c->hidden;
    r->a.t.cursor = r->a.t.grab = 4062;  /* char_SetPartCursor1 and 2 */
    return r;
}

/* RCharacter::loadAnim: a layer is at its own stored place, or with "register" at the x and y of the set pose
 * (IBA's talking and fidget pictures are stored 40 pixels beside the poses) */
static void ch_place(const character *c, ranim *r, int to_settle)
{
    aseq_seq_reg(&r->a.a, r->a.seq, &r->a.reg_x, &r->a.reg_y);
    if (to_settle && c->set && c->set->a.cel >= 0) { r->a.reg_x = c->set->a.t.box.x0; r->a.reg_y = c->set->a.t.box.y0; }
}

static void layer_hidden(ranim *r, character *c);

static void ch_next_fidget(character *c, int g)
{
    int lo = c->group[g].min_s, hi = c->group[g].max_s;
    c->group[g].next = NOW + 1000u * (uint32_t)rand_between(lo, hi > lo ? hi - 1 : lo);
}

/* RCharacter::fidgetDone: over or cut short; the set pose is back */
static void ch_fidget_done(character *c)
{
    if (!c->fidget) return;
    anim_stop(&c->fidget->a);
    c->fidget = NULL;
    c->fidget_hides = 0;
    if (c->set) layer_hidden(c->set, c);
    ch_next_fidget(c, c->fidget_group);
}

/* RCharacter::char_RunDueFidget: the first group whose time has come; if the character is busy, hidden or
 * paused the group just waits for another turn */
static void ch_run_due_fidget(character *c)
{
    int g, k, left;
    for (g = 0; g < CH_GROUPS; g++) if (c->group[g].n && (int32_t)(NOW - c->group[g].next) >= 0) break;
    if (g == CH_GROUPS) return;
    if (c->hidden || c->state != CH_SETTLED || c->fidget || c->paused) { ch_next_fidget(c, g); return; }
    for (left = 0, k = 0; k < c->group[g].n; k++) left += !(c->group[g].used >> k & 1);
    left = rand_between(0, left - 1);
    for (k = 0; (c->group[g].used >> k & 1) || left-- > 0; k++) ;
    c->group[g].used |= 1u << k;
    if (c->group[g].used == (1u << c->group[g].n) - 1) c->group[g].used = 0;
    c->fidget = c->group[g].f[k];
    c->fidget_group = g;
    c->fidget_hides = c->group[g].hides[k];
    if (c->set) layer_hidden(c->set, c);
    anim_stop(&c->fidget->a);
    ranim_play(c->fidget, 0);
}

static void ch_stop_layers(character *c)
{
    ch_fidget_done(c);
    for (int i = 0; i < c->nspeech; i++) anim_stop(&c->speech[i].r->a);
    for (int g = 0; g < CH_GROUPS; g++) for (int k = 0; k < c->group[g].n; k++) anim_stop(&c->group[g].f[k]->a);
    if (c->cur) { anim_stop(&c->cur->a); c->cur = NULL; }
}

static void ch_show_set(character *c, int on) { c->set_off = !on; if (c->set) layer_hidden(c->set, c); }

/* RCharacter::setSettleAnimated: the set pose runs round and round, or stands on its first frame */
static void ch_animate_set(character *c, int on)
{
    c->animate_settled = on;
    if (!c->set) return;
    if (on) anim_unpause(&c->set->a);
    else anim_set_frame(&c->set->a, 1);
}

/* RCharacter::playSpeechUsingParts: the steps of speech layer k (from 0) are made anew for each speech. Its
 * lip data (LIPS for the first layer, LIP2, LIP3, LIP4 for the others, with the number of the sound) has a
 * frame for each 1/8 s of the voice; it runs through once and holds the last. A layer without stands still. */
static void ch_speech_layer(character *c, int k, int wave)
{
    static const char *const types[CH_SPEECH] = { "LIPS", "LIP2", "LIP3", "LIP4" };
    anim *a = &c->speech[k].r->a;
    size_t size = 0;
    uint8_t *d = c->speech[k].lips ? load_res(types[k], wave, &size) : NULL;
    int big = d && size >= 6 && (d[0] | d[1] << 8) > 0x1ff, n = 0, m = 0;
    aseq_step *list, s;
#define LIP_WORD(i) (int16_t)(big ? d[2 * (i)] << 8 | d[2 * (i) + 1] : d[2 * (i)] | d[2 * (i) + 1] << 8)
    if (d && size >= 6) n = LIP_WORD(2);
    if (n < 0) n = 0;
    if (n > ((int)size - 6) / 6) n = size >= 6 ? ((int)size - 6) / 6 : 0;
    list = calloc((size_t)n + 4, sizeof *list);
    if (!list || aseq_get_step(&a->a, 0, 1, &s) != 0) { free(list); free(d); return; }
    list[m++].cel = -4;
    list[m] = s;
    list[m].extra = 0;
    list[m++].cel = 0;
    for (int i = 0; i < n; i++) {
        int f = LIP_WORD(3 + 3 * i);
        if (f < 0 || f >= a->a.cel_count || aseq_get_step(&a->a, 0, f + 1, &list[m]) != 0) { f = 0; list[m] = s; }
        list[m].extra = 0;
        list[m++].cel = f;
    }
#undef LIP_WORD
    list[m++].cel = -2;
    list[m++].cel = -1;
    free(d);
    anim_stop(a);
    anim_set_steps(a, list, m);
    ranim_play(c->speech[k].r, 0);
    /* the voice has started by now (the engine starts it at the step after the first frame): no wait there */
    if (n) a->held = 0;
}

/* back to the set pose */
static void ch_settle(character *c)
{
    ch_stop_layers(c);
    ch_show_set(c, 1);
    c->state = CH_SETTLED;
}

static int ch_speak(character *c, int wave)
{
    if (c->state != CH_SETTLED) return -1;  /* busy: refused, its done link runs at once */
    if (soundbank_play(wave) < 0) return -1;
    ch_fidget_done(c);
    if (c->nspeech) {
        /* the set gives way to the speech layers (setSpeechAnims) */
        ch_stop_layers(c);
        ch_show_set(c, 0);
        for (int i = 0; i < c->nspeech; i++) ch_speech_layer(c, i, wave);
    }
    c->state = CH_SPEAKING;
    c->wave = wave;
    return 0;
}

static int ch_play_anim(character *c, int id, int repeat, int settle)
{
    ranim *r = NULL;
    if (c->state != CH_SETTLED) return -1;  /* as in ch_speak */
    for (int i = 0; i < c->nanims; i++) if (c->anims[i]->id == id) r = c->anims[i];
    if (!r && c->nanims < CH_ANIMS) {
        r = ch_layer(c, id, c->z);
        if (r) c->anims[c->nanims++] = r;
    }
    if (!r) return -1;
    ch_stop_layers(c);
    ch_show_set(c, 0);
    anim_stop(&r->a);
    ch_place(c, r, c->reg_anims);
    ranim_play(r, repeat);
    c->cur = r;
    c->state = CH_ANIM;
    c->settle_after = settle;
    return 0;
}

/* the animation is over or was stopped (RCharacter::animDone, play_stop): it goes, the set pose is back,
 * and the character is made invisible unless playAnim was told to leave it on; the script then shows it
 * again with "visible" */
static void ch_anim_over(character *c)
{
    ch_settle(c);
    if (!c->settle_after) { c->hidden = 1; ch_each(c, layer_hidden); }
}

static void ch_stop(character *c)
{
    if (c->state == CH_SPEAKING) mixer_stop_tag(c->wave);
    if (c->state == CH_ANIM) ch_anim_over(c);
    else if (c->state != CH_SETTLED) ch_settle(c);
}

static void ch_update(character *c)
{
    ch_run_due_fidget(c);
    if (c->paused) return;
    switch (c->state) {
    case CH_SPEAKING:
        /* over when both the voice and the lips are */
        if (!mixer_busy(c->wave) && !(c->nspeech && anim_is_playing(&c->speech[0].r->a))) ch_settle(c);
        break;
    case CH_ANIM:
        if (!c->cur || !anim_is_playing(&c->cur->a)) ch_anim_over(c);
        break;
    case CH_SETTLED:
        if (c->fidget && !anim_is_playing(&c->fidget->a) && !c->fidget->script_paused) ch_fidget_done(c);
        break;
    }
}

static void character_clicked(character *c) { fire(c->obj, "mouseDown"); }

/* one of its layers (blink and fidget layers lie over the set, and pass clicks on to the character) */
static int ch_owns(const character *c, const trinket *t)
{
    if (c->set && &c->set->a.t == t) return 1;
    for (int i = 0; i < c->nspeech; i++) if (&c->speech[i].r->a.t == t) return 1;
    for (int g = 0; g < CH_GROUPS; g++) for (int k = 0; k < c->group[g].n; k++) if (&c->group[g].f[k]->a.t == t) return 1;
    for (int i = 0; i < c->nanims; i++) if (&c->anims[i]->a.t == t) return 1;
    return 0;
}

#define MAX_CHARS 16
static character *chars[MAX_CHARS];
static int nchars;

static int ch_cur, ch_grab;
static void layer_cursor(ranim *r, character *c) { (void)c; r->a.t.cursor = ch_cur; r->a.t.grab = ch_grab; }

/* RCharacter <setID> <z> */
static int character_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    character *c = calloc(1, sizeof *c);
    (void)v;
    c->obj = o;
    c->z = arg_int(argc, argv, 1, 0);
    c->touchy = 1;
    c->reg_speech = c->reg_fidgets = 1;
    o->data = c;
    c->set = ch_layer(c, arg_int(argc, argv, 0, 0), c->z);
    if (c->set) { ranim_begin(c->set); c->set->a.repeat = -1; }  /* waits on its first frame until animateSettled */
    if (nchars < MAX_CHARS) chars[nchars++] = c;
    return 0;
}

static void free_layer(ranim *r, character *c) { (void)c; ranim_free(r); }

static void character_destroy(vm *v, vm_obj *o)
{
    character *c = o->data;
    (void)v;
    if (!c) return;
    if (c->state == CH_SPEAKING) mixer_stop_tag(c->wave);
    ch_each(c, free_layer);
    for (int i = 0; i < nchars; i++) if (chars[i] == c) chars[i] = chars[--nchars];
    free(c);
    o->data = NULL;
}

static void layer_pause(ranim *r, character *c) { (void)c; ranim_pause(r); }
static void layer_resume(ranim *r, character *c) { (void)c; ranim_resume(r); }

static int character_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    character *c = o->data;
    (void)v;
    if (!c) return VM_OK;
    if (strcmp(m, "setSpeechAnims") == 0) {
        /* (id, z offset, moves by lip data) for each layer */
        for (int k = 0; k + 2 < argc + 2 && k < argc && c->nspeech < CH_SPEECH; k += 3) {
            int id = arg_int(argc, argv, k, 0), zoff = arg_int(argc, argv, k + 1, 0), lips = arg_int(argc, argv, k + 2, 0);
            ranim *r = ch_layer(c, id, c->z + zoff);
            if (!r) continue;
            ch_place(c, r, c->reg_speech);
            c->speech[c->nspeech].r = r;
            c->speech[c->nspeech].zoff = zoff;
            c->speech[c->nspeech].lips = lips;
            c->nspeech++;
        }
        return VM_OK;
    }
    if (strcmp(m, "addFidgetGroup") == 0) {
        int g = arg_int(argc, argv, 0, 1) - 1;
        if (g < 0 || g >= CH_GROUPS) return VM_OK;
        c->group[g].min_s = arg_int(argc, argv, 1, 5);
        c->group[g].max_s = arg_int(argc, argv, 2, c->group[g].min_s);
        ch_next_fidget(c, g);
        return VM_OK;
    }
    if (strcmp(m, "addFidget") == 0) {
        int g = arg_int(argc, argv, 0, 1) - 1;
        ranim *r;
        if (g < 0 || g >= CH_GROUPS || c->group[g].n >= CH_FIDGETS) return VM_OK;
        r = ch_layer(c, arg_int(argc, argv, 1, 0), c->z + 1);
        if (!r) return VM_OK;
        ch_place(c, r, c->reg_fidgets);
        c->group[g].hides[c->group[g].n] = arg_int(argc, argv, 2, 1);
        c->group[g].f[c->group[g].n++] = r;
        return VM_OK;
    }
    if (strcmp(m, "pause") == 0) { c->paused = 1; ch_each(c, layer_pause); return VM_OK; }
    if (strcmp(m, "resume") == 0) { c->paused = 0; ch_each(c, layer_resume); return VM_OK; }
    if (strcmp(m, "stop") == 0) { ch_stop(c); return VM_OK; }
    if (strcmp(m, "setAOCursor") == 0) {
        /* OMMultiTrinket::setSpotCursor and setGrabCursor: the layers there are now */
        if (!arg_int(argc, argv, 0, 0)) return VM_OK;
        set_cursors(&ch_cur, &ch_grab, argc, argv);
        ch_each(c, layer_cursor);
        return VM_OK;
    }
    return VM_UNKNOWN;
}

static void layer_z(ranim *r, character *c)
{
    int off = 0;
    for (int i = 0; i < c->nspeech; i++) if (c->speech[i].r == r) off = c->speech[i].zoff;
    for (int g = 0; g < CH_GROUPS; g++) for (int k = 0; k < c->group[g].n; k++) if (c->group[g].f[k] == r) off = 1;
    trinket_set_z(&r->a.t, c->z + off);
}
static void layer_hidden(ranim *r, character *c) { trinket_set_hidden(&r->a.t, c->hidden || (r == c->set && (c->fidget_hides || c->set_off))); }
static void layer_touchy(ranim *r, character *c) { r->a.t.touchy = c->touchy; }

static int character_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    character *c = o->data;
    (void)v;
    if (is_handler(p) || strcmp(p, "movable") == 0) return VM_PROP_STORE;
    if (!c) return VM_OK;
    if (strcmp(p, "registerSpeechToSettle") == 0) { c->reg_speech = val_num(val) != 0; return VM_OK; }
    if (strcmp(p, "registerFidgetsToSettle") == 0) { c->reg_fidgets = val_num(val) != 0; return VM_OK; }
    if (strcmp(p, "registerAnimsToSettle") == 0) { c->reg_anims = val_num(val) != 0; return VM_OK; }
    if (strcmp(p, "z") == 0) { c->z = (int)val_num(val); ch_each(c, layer_z); return VM_OK; }
    if (strcmp(p, "visible") == 0) {
        int hide = val_num(val) == 0;
        if (hide != c->hidden) ch_fidget_done(c);  /* RCharacter::trSetVisible */
        c->hidden = hide;
        ch_each(c, layer_hidden);
        return VM_OK;
    }
    if (strcmp(p, "touchy") == 0) { c->touchy = val_num(val) != 0; ch_each(c, layer_touchy); return VM_OK; }
    if (strcmp(p, "settlePoseID") == 0) {
        /* RCharacter::setSettlePoseID: a new set pose at the old one's place, shown if that was; it stands on
         * its first frame, animateSettled or not */
        ranim *r = ch_layer(c, (int)val_num(val), c->z), *old = c->set;
        if (!r) return VM_OK;
        ch_place(c, r, 1);
        ranim_begin(r);
        c->set = r;
        layer_hidden(r, c);
        ranim_free(old);
        return VM_OK;
    }
    if (strcmp(p, "animateSettled") == 0) {
        ch_animate_set(c, val_num(val) != 0);
        return VM_OK;
    }
    return VM_UNKNOWN;
}

static int character_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    character *c = o->data;
    (void)v; (void)argc; (void)argv;
    if (is_handler(p)) return VM_PROP_STORE;
    if (!c) { val_int(out, 0); return VM_OK; }
    if (strcmp(p, "visible") == 0) { val_int(out, !c->hidden); return VM_OK; }
    if (strcmp(p, "z") == 0) { val_int(out, c->z); return VM_OK; }
    if (strcmp(p, "settlePoseID") == 0) { val_int(out, c->set ? c->set->id : 0); return VM_OK; }
    /* position and size: the set pose's */
    return c->set ? trinket_get_common(&c->set->a.t, p, out) : VM_UNKNOWN;
}

static const vm_class c_character = { "RCharacter", character_create, character_destroy, character_play, character_set, character_get };

static character *object_character(vm_obj *o) { return o && o->cls == &c_character ? o->data : NULL; }

/* ---------------------------------------------------------------- actions, RQueue, RCompositeAction */

typedef struct action action;
enum { A_QUEUE, A_COMPOSITE, A_WRAP, A_DELAY, A_SOUND, A_PLAYANIM, A_PROPERTY, A_SPEECH, A_CHARANIM, A_ANIM, A_INSTANT, A_RANDOM, A_VERB,
       A_BPOPEN, A_BPCLOSE, A_BPADD, A_MOVIE, A_MAP, A_SNDWAVE };

struct action {
    int kind, active, interruptible, paused, pending;
    action *parent;         /* told when this one finishes (the container's finished link) */
    vm_obj *obj;            /* RQueue / RCompositeAction object: gets the "finished" event */
    action *next_all;
    /* leaves */
    int n1, n2, n3, n4;
    int x, y;               /* AnimAction: where, when n4 is set */
    uint32_t due, left;
    char s1[48], s2[32];
    value val;
    ranim *anim;
    struct rmovie *movie;   /* MovieAction: while it plays */
    value *args;            /* VerbAction: the words after the method */
    int nargs;
    /* containers */
    action **kids;
    int nkids, cap, cur, loops, repeat, done;
    uint32_t used[4];       /* RRandomAction with useAllBeforeRepeat (n1): the actions already picked */
};

static action *all_actions;
static int depth;
static int freeing;         /* in action_free: a halt then has no effect on the script's objects */

static void action_start(action *a);
static void action_halt(action *a);

static action *action_new(int kind, int interruptible)
{
    action *a = calloc(1, sizeof *a);
    a->kind = kind;
    a->interruptible = interruptible;
    a->cur = -1;
    a->val.t = VAL_NONE;
    a->next_all = all_actions;
    all_actions = a;
    return a;
}

/* a PlayAnimAction keeps a handle: once its animation is dropped it has nothing to halt or pause, and as the
 * animation took the "finished" link with it, the action isn't told and doesn't end by itself */
static void actions_forget(const ranim *r)
{
    for (action *a = all_actions; r && a; a = a->next_all) if (a->kind == A_PLAYANIM && a->anim == r) a->anim = NULL;
}

typedef struct rmovie rmovie;
static void rmovie_free(rmovie *r);

static void action_free(action *a)
{
    action **pp = &all_actions;
    if (!a) return;
    freeing++;
    if (a->active) action_halt(a);
    while (*pp && *pp != a) pp = &(*pp)->next_all;
    if (*pp) *pp = a->next_all;
    if (a->kind == A_ANIM) ranim_free(a->anim);
    if (a->kind == A_MOVIE) rmovie_free(a->movie);
    /* a container frees the actions it made; wrapped script objects live on */
    if (a->kind != A_WRAP) for (int i = 0; i < a->nkids; i++) action_free(a->kids[i]);
    free(a->kids);
    for (int i = 0; i < a->nargs; i++) val_free(&a->args[i]);
    free(a->args);
    val_free(&a->val);
    free(a);
    freeing--;
}

static vm_obj *named_object(const char *name);

/* the movies, below: this one's end calls movie_action_done */
static rmovie *rmovie_new(const char *name, int x, int y, int set_palette, vm_obj *obj, action *act);
static int rmovie_start(rmovie *r);
static void rmovie_pause(rmovie *r, int pause);

/* the backpack, below: each of these ends by finishing the action given (its link), or with the script's event */
typedef struct backpack backpack;
static backpack *object_backpack(vm_obj *o);
static void bp_open(backpack *b, int x, int y, int z, int pouch, action *link);
static void bp_close(backpack *b, action *link);
static void bp_add(backpack *b, int item, int pouch, int show, action *link);
static void bp_stop_current(backpack *b);
static void bp_pause(backpack *b, int pause);
static action bp_no_link;  /* action_HaltNop_cb: nothing is told */

/* RIWS2Map, below */
typedef struct iwsmap iwsmap;
static iwsmap *object_map(vm_obj *o);
static void map_move(iwsmap *m);
static void map_finish(iwsmap *m, int tell);
static void map_pause(iwsmap *m, int pause);
static int map_moving(const iwsmap *m);

/* RSndWave, below */
typedef struct sndwave sndwave;
static sndwave *object_sndwave(vm_obj *o);
static int sndwave_start(sndwave *w, int id, action *link);
static void sndwave_stop(sndwave *w);
static void sndwave_pause(sndwave *w, int pause);
static int sndwave_done(sndwave *w, const action *link);

static void bp_action_run(const action *a, backpack *b, action *link)
{
    if (a->kind == A_BPOPEN) bp_open(b, a->n1, a->n2, a->n3, a->n4, link);
    else if (a->kind == A_BPCLOSE) bp_close(b, link);
    else bp_add(b, a->n1, a->n2, a->n3, link);
}

static int action_alive(const action *a)
{
    for (const action *p = all_actions; p; p = p->next_all) if (p == a) return 1;
    return 0;
}

/* VerbAction::execute sets the property, VerbAction::verb_Send plays the method. The method may free
 * the action itself ("clear" on its own queue): 0 if it did */
static int action_apply(action *a)
{
    vm_obj *o = named_object(a->s1);
    if (!o) return 1;
    if (a->kind == A_PROPERTY) vm_obj_set_words(V, o, a->s2, &a->val, a->nargs, a->args);
    else {
        value args[8];
        char method[32];
        int n = a->nargs;
        for (int i = 0; i < n; i++) { memset(&args[i], 0, sizeof args[i]); val_copy(&args[i], &a->args[i]); }
        snprintf(method, sizeof method, "%s", a->s2);
        vm_obj_play(V, o, method, n, args);
        for (int i = 0; i < n; i++) val_free(&args[i]);
    }
    return action_alive(a);
}

static void child_done(action *parent, action *child);

/* Action::finished: inactive, tell the container, then the script */
static void action_finished(action *a)
{
    a->active = 0;
    if (a->parent) child_done(a->parent, a);
    if (a->obj) fire(a->obj, "finished");
}

static int action_interruptible(const action *a)
{
    if (a->kind == A_QUEUE || a->kind == A_COMPOSITE || a->kind == A_WRAP || a->kind == A_RANDOM) {
        if (a->kind == A_COMPOSITE && !a->interruptible) return 0;
        for (int i = 0; i < a->nkids; i++) if (!action_interruptible(a->kids[i])) return 0;
        return 1;
    }
    return a->interruptible;
}

static void start_kid(action *a, action *kid)
{
    kid->parent = a;
    if (depth > 40) { kid->pending = 1; return; }  /* a long chain of instant actions: go on next frame */
    depth++;
    action_start(kid);
    depth--;
}

static void child_done(action *a, action *child)
{
    if (!a->active) return;
    switch (a->kind) {
    case A_QUEUE:
        /* RQueue::actionFinished: next action; at the end, repeat or finish */
        if (a->cur < 0 || a->kids[a->cur] != child) return;
        a->cur++;
        if (a->cur >= a->nkids) {
            if (a->repeat != -1 && ++a->loops >= a->repeat) { a->cur = -1; action_finished(a); return; }
            a->cur = 0;
        }
        start_kid(a, a->kids[a->cur]);
        break;
    case A_COMPOSITE:
        if (++a->done >= a->nkids) action_finished(a);
        break;
    case A_WRAP:
        action_finished(a);
        break;
    case A_RANDOM:
        /* RRandomAction::actionFinished: no current action, Action::finished */
        if (a->cur < 0 || a->kids[a->cur] != child) return;
        a->cur = -1;
        action_finished(a);
        break;
    }
}

/* RRandomAction::start: one action at random; with useAllBeforeRepeat it leaves the pool until every
 * action has had its turn, then the pool fills again */
static void random_start(action *a)
{
    int n = a->nkids > 128 ? 128 : a->nkids, left = 0, pick;
    if (n == 0) { a->cur = -1; action_finished(a); return; }
    for (int i = 0; i < n; i++) if (!a->n1 || !(a->used[i >> 5] & (1u << (i & 31)))) left++;
    if (left == 0) { memset(a->used, 0, sizeof a->used); left = n; }
    pick = rand_between(0, left - 1);
    for (int i = 0; i < n; i++) {
        if (a->n1 && (a->used[i >> 5] & (1u << (i & 31)))) continue;
        if (pick-- == 0) { a->cur = i; break; }
    }
    if (a->n1) {
        a->used[a->cur >> 5] |= 1u << (a->cur & 31);
        left = 0;
        for (int i = 0; i < n; i++) if (!(a->used[i >> 5] & (1u << (i & 31)))) left++;
        if (left == 0) memset(a->used, 0, sizeof a->used);
    }
    start_kid(a, a->kids[a->cur]);
}

static void container_add(action *a, action *kid)
{
    if (a->nkids == a->cap) {
        a->cap = a->cap ? a->cap * 2 : 8;
        a->kids = realloc(a->kids, (size_t)a->cap * sizeof *a->kids);
    }
    a->kids[a->nkids++] = kid;
    kid->parent = a;
}

static vm_obj *named_object(const char *name) { return vm_find_object(V, name); }

static void action_start(action *a)
{
    a->pending = 0;
    if (a->active && a->kind != A_WRAP) return;
    a->active = 1;
    a->paused = 0;
    switch (a->kind) {
    case A_QUEUE:
        a->loops = 0;
        if (a->nkids == 0) { a->cur = -1; action_finished(a); return; }
        a->cur = 0;
        start_kid(a, a->kids[0]);
        return;
    case A_COMPOSITE:
        a->done = 0;
        if (a->nkids == 0) { action_finished(a); return; }
        for (int i = 0; i < a->nkids && a->active; i++) start_kid(a, a->kids[i]);
        return;
    case A_RANDOM:
        random_start(a);
        return;
    case A_WRAP:
        if (!a->nkids) { action_finished(a); return; }
        a->kids[0]->parent = a;
        action_start(a->kids[0]);
        return;
    case A_DELAY:
        a->due = NOW + (uint32_t)(a->n2 > a->n1 ? rand_between(a->n1, a->n2) : a->n1);
        return;
    case A_SOUND:
        if (soundbank_play_ex(a->n1, a->n2, 0) < 0) action_finished(a);
        return;
    case A_PLAYANIM: {
        vm_obj *o = named_object(a->s1);
        ranim *r = o && o->cls == &c_ranimation ? o->data : NULL;
        if (!r) { action_finished(a); return; }
        a->anim = r;
        ranim_play(r, r->a.repeat);
        return;
    }
    case A_PROPERTY: case A_VERB:
        if (action_apply(a)) action_finished(a);
        return;
    case A_SPEECH: {
        character *c = object_character(named_object(a->s1));
        if (!c || ch_speak(c, a->n1) != 0) action_finished(a);
        return;
    }
    case A_CHARANIM: {
        character *c = object_character(named_object(a->s1));
        if (!c || ch_play_anim(c, a->n1, a->n2, a->n3) != 0) action_finished(a);
        return;
    }
    case A_ANIM:
        /* AnimAction: a passing animation, removed when it ends */
        a->anim = ranim_load(a->n1, a->n2);
        if (!a->anim) { action_finished(a); return; }
        if (a->n4) { a->anim->a.reg_x = a->x; a->anim->a.reg_y = a->y; }
        ranim_play(a->anim, a->n3);
        return;
    case A_MOVIE:
        /* MovieAction::start: a movie over the whole view; one that can't play is over at once */
        a->movie = rmovie_new(a->s1, SC.view_x, SC.view_y, a->n1, NULL, a);
        if (!a->movie || !rmovie_start(a->movie)) { rmovie_free(a->movie); a->movie = NULL; action_finished(a); }
        return;
    case A_BPOPEN: case A_BPCLOSE: case A_BPADD: {
        backpack *b = object_backpack(named_object(a->s1));
        if (!b) { action_finished(a); return; }
        bp_action_run(a, b, a);
        return;
    }
    case A_MAP: {
        iwsmap *m = object_map(named_object(a->s1));
        if (!m) { action_finished(a); return; }
        map_move(m);
        return;
    }
    case A_SNDWAVE: {
        /* SndWaveAction::start. A sound that can't be loaded never ends in the original; here it is over at once */
        sndwave *w = object_sndwave(named_object(a->s1));
        if (!w || !sndwave_start(w, a->n1, a)) action_finished(a);
        return;
    }
    default:
        action_finished(a);
        return;
    }
}

static void action_update(action *a)
{
    character *c;
    if (a->pending && a->parent && a->parent->active) { depth = 0; action_start(a); return; }
    if (!a->active || a->paused) return;
    switch (a->kind) {
    case A_DELAY:
        if ((int32_t)(NOW - a->due) >= 0) action_finished(a);
        break;
    case A_SOUND:
        if (!mixer_busy(a->n1)) action_finished(a);
        break;
    case A_PLAYANIM:
        if (a->anim && !anim_is_playing(&a->anim->a)) action_finished(a);
        break;
    case A_SPEECH:
        c = object_character(named_object(a->s1));
        if (!c || c->state != CH_SPEAKING || c->wave != a->n1) action_finished(a);
        break;
    case A_CHARANIM:
        c = object_character(named_object(a->s1));
        if (!c || c->state == CH_SETTLED) action_finished(a);
        break;
    case A_MAP: {
        iwsmap *m = object_map(named_object(a->s1));
        if (!m || !map_moving(m)) action_finished(a);
        break;
    }
    case A_SNDWAVE: {
        sndwave *w = object_sndwave(named_object(a->s1));
        if (!w || sndwave_done(w, a)) action_finished(a);
        break;
    }
    case A_ANIM:
        if (!a->anim || !anim_is_playing(&a->anim->a)) {
            ranim_free(a->anim);
            a->anim = NULL;
            action_finished(a);
        }
        break;
    }
}

/* A container halts its actions whether or not they have started. For most that means nothing until
 * they run, but PropertyAction::halt, VerbAction::halt, the backpack and the map actions still act, and the
 * character ones stop the character, so a queue skipped by a click leaves the objects as if it had played to
 * its end. (A script's own queue inside it that has not started does nothing: RQueue::halt.) */
static void halt_kid(action *k)
{
    if (k->active || k->kind == A_PROPERTY || k->kind == A_VERB || k->kind == A_COMPOSITE || k->kind == A_WRAP ||
        k->kind == A_BPOPEN || k->kind == A_BPCLOSE || k->kind == A_BPADD || k->kind == A_MAP || k->kind == A_SNDWAVE ||
        k->kind == A_SPEECH || k->kind == A_CHARANIM) action_halt(k);
}

/* halt: stop without the "finished" event (RQueue::halt halts its interruptible actions in turn) */
static void action_halt(action *a)
{
    character *c;
    if (a->kind == A_RANDOM) {
        /* RRandomAction::halt: only an interruptible current action stops it */
        if (a->cur >= 0 && a->cur < a->nkids && action_interruptible(a->kids[a->cur])) {
            if (a->kids[a->cur]->active) action_halt(a->kids[a->cur]);
            a->cur = -1;
            a->active = 0;
        }
        return;
    }
    if (a->kind == A_QUEUE) {
        int advanced = 0;
        while (a->cur >= 0 && a->cur < a->nkids) {
            action *k = a->kids[a->cur];
            if (!action_interruptible(k)) break;
            a->cur++;  /* first: a verb may halt or clear this queue */
            advanced = 1;
            halt_kid(k);
            if (a->cur < 0) return;
        }
        if (a->cur < 0 || a->cur >= a->nkids) { a->cur = -1; a->active = 0; }
        else if (advanced) start_kid(a, a->kids[a->cur]);
        return;
    }
    if (a->kind == A_BPOPEN || a->kind == A_BPCLOSE || a->kind == A_BPADD) {
        /* BackPackOpenAction::halt: one that has not started is done now, without its animation */
        backpack *b = freeing ? NULL : object_backpack(named_object(a->s1));
        int was = a->active;
        a->active = 0;
        if (b && !was) bp_action_run(a, b, &bp_no_link);
        if (b) bp_stop_current(b);
        return;
    }
    if (a->kind == A_MAP) {
        /* IWS2MapAction::halt: one that has not started leaves its lines on the map all the same */
        iwsmap *m = freeing ? NULL : object_map(named_object(a->s1));
        if (m && !a->active) map_move(m);
        a->active = 0;
        if (m) map_finish(m, 0);
        return;
    }
    a->active = 0;
    switch (a->kind) {
    case A_COMPOSITE:
        for (int i = 0; i < a->nkids; i++) if (action_interruptible(a->kids[i])) halt_kid(a->kids[i]);
        break;
    case A_WRAP:
        if (a->nkids && (a->kids[0]->active || a->kids[0]->kind == A_COMPOSITE)) action_halt(a->kids[0]);
        break;
    case A_PROPERTY: case A_VERB:
        if (!freeing) action_apply(a);
        break;
    case A_SOUND: mixer_stop_tag(a->n1); break;
    case A_SNDWAVE: {
        /* SndWaveAction::halt stops whatever the display plays, also for an action that has not started */
        sndwave *w = object_sndwave(named_object(a->s1));
        if (w) sndwave_stop(w);
        break;
    }
    case A_PLAYANIM: if (a->anim) { anim_pause(&a->anim->a); ranim_sounds(a->anim, SND_STOP); } break;
    case A_SPEECH: case A_CHARANIM:
        c = object_character(named_object(a->s1));
        if (c) ch_stop(c);
        break;
    case A_ANIM: ranim_free(a->anim); a->anim = NULL; break;
    case A_MOVIE: rmovie_free(a->movie); a->movie = NULL; break;
    }
}

static void action_pause(action *a, int pause)
{
    character *c;
    if (!a->active) return;
    switch (a->kind) {
    case A_QUEUE: case A_RANDOM:
        if (a->cur >= 0 && a->cur < a->nkids) action_pause(a->kids[a->cur], pause);
        return;
    case A_COMPOSITE: case A_WRAP:
        for (int i = 0; i < a->nkids; i++) action_pause(a->kids[i], pause);
        return;
    case A_DELAY:
        if (pause && !a->paused) a->left = a->due - NOW;
        if (!pause && a->paused) a->due = NOW + a->left;
        break;
    case A_PLAYANIM: case A_ANIM:
        if (pause) ranim_pause(a->anim); else ranim_resume(a->anim);
        ranim_sounds(a->anim, pause ? SND_PAUSE : SND_RESUME);
        break;
    case A_MOVIE:
        if (a->movie) rmovie_pause(a->movie, pause);
        break;
    case A_SPEECH: case A_CHARANIM:
        c = object_character(named_object(a->s1));
        if (c) vm_obj_play(V, c->obj, pause ? "pause" : "resume", 0, NULL);
        break;
    case A_BPOPEN: case A_BPCLOSE: case A_BPADD: {
        backpack *b = object_backpack(named_object(a->s1));
        if (b) bp_pause(b, pause);
        break;
    }
    case A_MAP: {
        iwsmap *m = object_map(named_object(a->s1));
        if (m) map_pause(m, pause);
        break;
    }
    case A_SOUND: mixer_pause_tag(a->n1, pause); break;
    case A_SNDWAVE: {
        sndwave *w = object_sndwave(named_object(a->s1));
        if (w) sndwave_pause(w, pause);
        break;
    }
    }
    a->paused = pause;
}

static const vm_class c_queue, c_composite, c_random;

static action *object_action(vm_obj *o) { return o && (o->cls == &c_queue || o->cls == &c_composite || o->cls == &c_random) ? o->data : NULL; }

/* "add <ActionType> args..." or "add <variable holding a queue or composite>" (ActionContainer::sobAdd) */
static action *make_action(int argc, const value *argv, int interruptible)
{
    char t[48], b1[48], b2[48];
    const char *type = arg_text(argc, argv, 0, t, sizeof t);
    action *a;
    vm_obj *o = named_object(type);
    if (object_action(o)) {
        a = action_new(A_WRAP, interruptible);
        container_add(a, object_action(o));
        a->kids[0]->parent = NULL;
        return a;
    }
#define ARG(k, d) arg_int(argc, argv, (k), (d))
#define HAS(k) ((k) < argc && argv[k].t != VAL_NONE)
    if (strcmp(type, "DelayAction") == 0) { a = action_new(A_DELAY, HAS(2) ? ARG(2, 0) != 0 : interruptible); a->n1 = ARG(1, 0); return a; }
    if (strcmp(type, "RandomDelayAction") == 0) {
        a = action_new(A_DELAY, HAS(3) ? ARG(3, 0) != 0 : interruptible); a->n1 = ARG(1, 0); a->n2 = ARG(2, a->n1); return a;
    }
    if (strcmp(type, "SoundAction") == 0) {
        /* id [buffered 0 [interruptible [volume 100]]] (SoundAction::creator); the buffering doesn't matter here */
        a = action_new(A_SOUND, HAS(3) ? ARG(3, 0) != 0 : interruptible);
        a->n1 = ARG(1, 0);
        a->n2 = HAS(4) ? ARG(4, 0) : 100;
        return a;
    }
    if (strcmp(type, "PlayAnimAction") == 0) {
        a = action_new(A_PLAYANIM, HAS(2) ? ARG(2, 0) != 0 : interruptible);
        snprintf(a->s1, sizeof a->s1, "%s", arg_text(argc, argv, 1, b1, sizeof b1));
        return a;
    }
    if (strcmp(type, "PropertyAction") == 0) {
        /* PropertyAction "object" property value [interruptible [the value's other words...]] (creator) */
        a = action_new(A_PROPERTY, HAS(4) ? ARG(4, 0) != 0 : interruptible);
        snprintf(a->s1, sizeof a->s1, "%s", arg_text(argc, argv, 1, b1, sizeof b1));
        snprintf(a->s2, sizeof a->s2, "%s", arg_text(argc, argv, 2, b2, sizeof b2));
        if (argc > 3) val_copy(&a->val, &argv[3]);
        if (argc > 5) {
            a->args = calloc(8, sizeof *a->args);
            for (int i = 5; i < argc && a->nargs < 8; i++) val_copy(&a->args[a->nargs++], &argv[i]);
        }
        return a;
    }
    if (strcmp(type, "VerbAction") == 0) {
        /* VerbAction "object" interruptible method args... (VerbAction::creator) */
        a = action_new(A_VERB, ARG(2, 0) != 0);
        snprintf(a->s1, sizeof a->s1, "%s", arg_text(argc, argv, 1, b1, sizeof b1));
        snprintf(a->s2, sizeof a->s2, "%s", arg_text(argc, argv, 3, b2, sizeof b2));
        if (argc > 4) {
            a->args = calloc(8, sizeof *a->args);
            for (int i = 4; i < argc && a->nargs < 8; i++) val_copy(&a->args[a->nargs++], &argv[i]);
        }
        return a;
    }
    if (strcmp(type, "CharacterSpeechAction") == 0) {
        /* "character" waveID [flag [interruptible]] (CharacterSpeechAction::creator) */
        a = action_new(A_SPEECH, HAS(4) ? ARG(4, 0) != 0 : interruptible);
        snprintf(a->s1, sizeof a->s1, "%s", arg_text(argc, argv, 1, b1, sizeof b1));
        a->n1 = ARG(2, 0);
        return a;
    }
    if (strcmp(type, "CharacterAnimAction") == 0) {
        /* "character" animID [repeat 1 [settle 1 [interruptible]]] (CharacterAnimAction::creator) */
        a = action_new(A_CHARANIM, HAS(5) ? ARG(5, 1) != 0 : interruptible);
        snprintf(a->s1, sizeof a->s1, "%s", arg_text(argc, argv, 1, b1, sizeof b1));
        a->n1 = ARG(2, 0);
        a->n2 = ARG(3, 1);
        a->n3 = ARG(4, 1);
        return a;
    }
    if (strcmp(type, "AnimAction") == 0) {
        /* AnimAction::creator goes by the number of words: id z repeat [interruptible], or
         * id x y z repeat [interruptible] */
        int at = HAS(5), i = at ? 4 : 2;
        a = action_new(A_ANIM, HAS(i + 2) ? ARG(i + 2, 0) != 0 : interruptible);
        a->n1 = ARG(1, 0);
        a->n2 = ARG(i, 0);
        a->n3 = ARG(i + 1, 1);
        if (at) { a->n4 = 1; a->x = ARG(2, 0); a->y = ARG(3, 0); }
        return a;
    }
    if (strcmp(type, "BackPackOpenAction") == 0) {
        /* "backpack" x y z pouch [interruptible]. With the last word given, the creator reads the flag
         * from the pouch instead; no script gives it */
        a = action_new(A_BPOPEN, HAS(6) ? ARG(5, 0) != 0 : interruptible);
        snprintf(a->s1, sizeof a->s1, "%s", arg_text(argc, argv, 1, b1, sizeof b1));
        a->n1 = ARG(2, 0); a->n2 = ARG(3, 0); a->n3 = ARG(4, 0); a->n4 = ARG(5, 0);
        return a;
    }
    if (strcmp(type, "BackPackCloseAction") == 0) {
        a = action_new(A_BPCLOSE, HAS(2) ? ARG(2, 0) != 0 : interruptible);
        snprintf(a->s1, sizeof a->s1, "%s", arg_text(argc, argv, 1, b1, sizeof b1));
        return a;
    }
    if (strcmp(type, "BackPackAddItemAction") == 0) {
        /* "backpack" item pouch animate [interruptible] */
        a = action_new(A_BPADD, HAS(5) ? ARG(5, 0) != 0 : interruptible);
        snprintf(a->s1, sizeof a->s1, "%s", arg_text(argc, argv, 1, b1, sizeof b1));
        a->n1 = ARG(2, 0); a->n2 = ARG(3, 0); a->n3 = ARG(4, 0);
        return a;
    }
    if (strcmp(type, "MovieAction") == 0) {
        /* "name" [buffer -1 [its palette 1 [background loading goes on 0 [interruptible]]]] (MovieAction::creator);
         * the buffer and the loading don't matter here */
        a = action_new(A_MOVIE, HAS(5) ? ARG(5, 0) != 0 : interruptible);
        snprintf(a->s1, sizeof a->s1, "%s", arg_text(argc, argv, 1, b1, sizeof b1));
        a->n1 = ARG(3, 1) != 0;
        return a;
    }
    if (strcmp(type, "IWS2MapAction") == 0) {
        /* "map" [interruptible] (IWS2MapAction::creator) */
        a = action_new(A_MAP, HAS(2) ? ARG(2, 0) != 0 : interruptible);
        snprintf(a->s1, sizeof a->s1, "%s", arg_text(argc, argv, 1, b1, sizeof b1));
        return a;
    }
    if (strcmp(type, "SndWaveAction") == 0) {
        /* "display" id type [interruptible] (SndWaveAction::creator); the type is not used: the loader is WAVE's */
        a = action_new(A_SNDWAVE, HAS(4) ? ARG(4, 0) != 0 : interruptible);
        snprintf(a->s1, sizeof a->s1, "%s", arg_text(argc, argv, 1, b1, sizeof b1));
        a->n1 = ARG(2, 0);
        return a;
    }
    /* CacheDLLAction name [4 flags [interruptible]], CacheResourceAction id type [flag [interruptible]],
     * EmptyAction [interruptible] */
    if (strcmp(type, "CacheDLLAction") == 0) return action_new(A_INSTANT, HAS(6) ? ARG(6, 0) != 0 : interruptible);
    if (strcmp(type, "CacheResourceAction") == 0) return action_new(A_INSTANT, HAS(4) ? ARG(4, 0) != 0 : interruptible);
    if (strcmp(type, "EmptyAction") == 0) return action_new(A_INSTANT, HAS(1) ? ARG(1, 0) != 0 : interruptible);
    if (strstr(type, "Cache")) return action_new(A_INSTANT, interruptible);
    {
        char msg[80];
        snprintf(msg, sizeof msg, "action %s", type);
        once(msg);
    }
    return action_new(A_INSTANT, interruptible);
#undef ARG
#undef HAS
}

/* RQueue [repeat [interruptible]]: repeat 0 means 1, -1 forever (RQueue::factory) */
static int queue_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    action *a = action_new(A_QUEUE, arg_int(argc, argv, 1, 1) != 0);
    (void)v;
    a->repeat = arg_int(argc, argv, 0, 1);
    if (a->repeat == 0) a->repeat = 1;
    a->obj = o;
    o->data = a;
    return 0;
}

/* RCompositeAction [interruptible]: its actions run at once; finished when all are */
static int composite_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    action *a = action_new(A_COMPOSITE, arg_int(argc, argv, 0, 1) != 0);
    (void)v;
    a->obj = o;
    o->data = a;
    return 0;
}

/* RRandomAction [useAllBeforeRepeat 0 [interruptible 1]] (RRandomAction::factory) */
static int random_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    action *a = action_new(A_RANDOM, arg_int(argc, argv, 1, 1) != 0);
    (void)v;
    a->n1 = arg_int(argc, argv, 0, 0);
    a->obj = o;
    o->data = a;
    return 0;
}

static void container_destroy(vm *v, vm_obj *o)
{
    action *a = o->data;
    (void)v;
    if (!a) return;
    /* wrappers in other containers keep a pointer: leave it inert instead of freeing */
    if (a->active) action_halt(a);
    a->obj = NULL;
    o->data = NULL;
}

static void container_clear(action *a)
{
    action_halt(a);
    if (a->cur < 0) {
        for (int i = 0; i < a->nkids; i++) action_free(a->kids[i]);
        a->nkids = 0;
    }
}

static int container_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    action *a = o->data;
    (void)v;
    if (!a) return VM_OK;
    if (strcmp(m, "add") == 0) { container_add(a, make_action(argc, argv, a->interruptible)); return VM_OK; }
    if (strcmp(m, "start") == 0) { depth = 0; action_start(a); return VM_OK; }
    if (strcmp(m, "halt") == 0) { action_halt(a); return VM_OK; }
    if (strcmp(m, "clear") == 0 && a->kind == A_QUEUE) { container_clear(a); return VM_OK; }
    if (strcmp(m, "pause") == 0) { action_pause(a, 1); return VM_OK; }
    if (strcmp(m, "resume") == 0) { action_pause(a, 0); return VM_OK; }
    return VM_UNKNOWN;
}

static int container_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    action *a = o->data;
    (void)v;
    if (strcmp(p, "finished") == 0) return VM_PROP_STORE;
    if (a && strcmp(p, "repeatCount") == 0 && a->kind == A_QUEUE) { a->repeat = (int)val_num(val); if (!a->repeat) a->repeat = 1; return VM_OK; }
    if (a && strcmp(p, "useAllBeforeRepeat") == 0 && a->kind == A_RANDOM) { a->n1 = (int)val_num(val); return VM_OK; }
    return VM_UNKNOWN;
}

static int container_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    action *a = o->data;
    (void)v; (void)argc; (void)argv;
    if (strcmp(p, "finished") == 0) return VM_PROP_STORE;
    if (strcmp(p, "actionCount") == 0) { val_int(out, a ? a->nkids : 0); return VM_OK; }
    if (strcmp(p, "isActive") == 0) { val_int(out, a ? a->active : 0); return VM_OK; }
    if (strcmp(p, "isInterruptible") == 0) { val_int(out, a ? action_interruptible(a) : 1); return VM_OK; }
    if (strcmp(p, "repeatCount") == 0) { val_int(out, a ? a->repeat : 1); return VM_OK; }
    if (strcmp(p, "useAllBeforeRepeat") == 0) { val_int(out, a ? a->n1 : 0); return VM_OK; }
    return VM_UNKNOWN;
}

static const vm_class c_queue = { "RQueue", queue_create, container_destroy, container_play, container_set, container_get };
static const vm_class c_composite = { "RCompositeAction", composite_create, container_destroy, container_play, container_set, container_get };
static const vm_class c_random = { "RRandomAction", random_create, container_destroy, container_play, container_set, container_get };

/* text the engine hands back (it keeps every value as text): a whole number becomes a number */
static void val_auto(value *out, const char *s)
{
    const char *p = s;
    if (*p == '-') p++;
    if (*p) {
        const char *q = p;
        while (*q >= '0' && *q <= '9') q++;
        if (!*q && q - p < 10) { val_int(out, atoi(s)); return; }
    }
    val_str(out, s);
}

static void *read_data_file(const char *name, size_t *size)
{
    char path[CF5_PATH_MAX];
    FILE *f;
    void *buf;
    long n;
    snprintf(path, sizeof path, "%sscripts/%s", plat_data_root(), name);
    f = file_open(path);
    if (!f) {
        snprintf(path, sizeof path, "%s%s", plat_data_root(), name);
        f = file_open(path);
    }
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = malloc((size_t)(n > 0 ? n : 1));
    if (buf && n > 0 && fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); buf = NULL; }
    fclose(f);
    *size = (size_t)(n > 0 ? n : 0);
    return buf;
}

/* ---------------------------------------------------------------- RDatasetBank */

/* A word splitter (Class_004c96a4): words are runs of characters outside the delimiter set; a space in
 * the set stands for all white space (isspace). parse 0 is Class_004c96b4, which does not split: no
 * words, and a count of 1. */
typedef struct { int parse, white; char delims[24]; } ds_filter;

static void filter_parse(ds_filter *f, const char *spec)
{
    const char *q1, *q2;
    int n = 0;
    memset(f, 0, sizeof *f);
    if (!strstr(spec, "parse")) return;
    f->parse = 1;
    q1 = strchr(spec, '"');
    q2 = strrchr(spec, '"');
    if (!q1 || q2 <= q1) return;
    for (const char *p = q1 + 1; p < q2; p++) {
        if (*p == ' ') f->white = 1;
        else if (n < (int)sizeof f->delims - 1) f->delims[n++] = *p;
    }
}

static int filter_delim(const ds_filter *f, char c)
{
    if (f->white && (c == ' ' || (c >= '\t' && c <= '\r'))) return 1;
    return c && strchr(f->delims, c) != NULL;
}

/* tokenizer_GetWord: the n-th word (from 1), at most 0x4f characters */
static void filter_word(const ds_filter *f, const char *s, int n, char *out, size_t cap)
{
    int in = 0;
    size_t k = 0;
    out[0] = 0;
    if (!f->parse || n <= 0) return;
    for (; *s; s++) {
        if (filter_delim(f, *s)) { in = 0; continue; }
        if (!in && --n == 0) break;
        in = 1;
    }
    if (n) return;
    while (*s && !filter_delim(f, *s) && k < 0x4f && k + 1 < cap) out[k++] = *s++;
    out[k] = 0;
}

static int filter_count(const ds_filter *f, const char *s)
{
    int words = 0, in = 0;
    if (!f->parse) return 1;
    for (; *s; s++) {
        if (filter_delim(f, *s)) in = 0;
        else { if (!in) words++; in = 1; }
    }
    return words;
}

typedef struct { int nlines; char **lines; } ds_set;
typedef struct { int nsets, cur; ds_set *sets; } ds_level;
typedef struct {
    ds_level *levels;
    int nlevels, cur;   /* cur -1: nothing loaded */
    ds_filter *filters; /* one for each line of a dataset: as many as the longest dataset has */
    int nfilters;
} dsbank;

static void dsbank_free_tables(dsbank *d)
{
    for (int l = 0; l < d->nlevels; l++) {
        for (int s = 0; s < d->levels[l].nsets; s++) {
            for (int k = 0; k < d->levels[l].sets[s].nlines; k++) free(d->levels[l].sets[s].lines[k]);
            free(d->levels[l].sets[s].lines);
        }
        free(d->levels[l].sets);
    }
    free(d->levels);
    free(d->filters);
    d->levels = NULL;
    d->filters = NULL;
    d->nlevels = d->nfilters = 0;
    d->cur = -1;
}

/* RDatasetBank::play_load. The engine reads the text in passes (levels, then each level's datasets, then
 * each dataset's lines); in one pass here, with the same results: a line holding the comment marker is
 * skipped, the end-of-level marker ("&&") is looked for before the end-of-dataset one ("&"), lines after
 * a level's last "&" and levels after the last "&&" are dropped, and every other non-empty line is a
 * field. Directives (comment=, endOfDataset=, endOfLevel=, defaultFilter=, lineFilter n parse "...")
 * are matched anywhere in a line, before the markers. */
static void dsbank_parse(dsbank *d, const char *text, size_t size)
{
    char comment[80] = ";", end_set[80] = "&", end_level[80] = "&&", deflt[80] = "parse \" \"";
    struct { int n; char spec[80]; } lf[32];
    int nlf = 0, run = 0, maxlines = 0;
    const char *p = text, *end = text + size;
    ds_level lv = { 0, 0, NULL };
    ds_set cur = { 0, NULL };

    dsbank_free_tables(d);
    while (p < end) {
        char line[1024];
        size_t k = 0;
        const char *eq;
        while (p < end && *p != '\r' && *p != '\n') { if (k + 1 < sizeof line) line[k++] = *p; p++; }
        line[k] = 0;
        while (p < end && (*p == '\r' || *p == '\n')) p++;  /* text_CopyLine skips the line breaks */
        eq = strchr(line, '=');
        if (strstr(line, "comment") && eq) { snprintf(comment, sizeof comment, "%s", eq + 1); continue; }
        if (strstr(line, "endOfDataset") && eq) { snprintf(end_set, sizeof end_set, "%s", eq + 1); continue; }
        if (strstr(line, "endOfLevel") && eq) { snprintf(end_level, sizeof end_level, "%s", eq + 1); continue; }
        if (strstr(line, "defaultFilter") && eq) { snprintf(deflt, sizeof deflt, "%s", eq + 1); continue; }
        if (strstr(line, "lineFilter")) {
            int n = 0;
            char word[80] = "";
            if (sscanf(line, "lineFilter %d %79s", &n, word) >= 1 && nlf < 32) {
                lf[nlf].n = n;
                snprintf(lf[nlf].spec, sizeof lf[nlf].spec, "%s", strcmp(word, "parse") == 0 ? strstr(line, "parse") : "");
                nlf++;
            }
            continue;
        }
        if (comment[0] && strstr(line, comment)) continue;
        if (end_level[0] && strstr(line, end_level)) {
            /* the level ends; lines since its last dataset are dropped */
            for (int i = 0; i < cur.nlines; i++) free(cur.lines[i]);
            free(cur.lines);
            cur.nlines = 0;
            cur.lines = NULL;
            d->levels = realloc(d->levels, (size_t)(d->nlevels + 1) * sizeof *d->levels);
            d->levels[d->nlevels++] = lv;
            memset(&lv, 0, sizeof lv);
            continue;
        }
        if (end_set[0] && strstr(line, end_set)) {
            if (run > maxlines) maxlines = run;
            run = 0;
            lv.sets = realloc(lv.sets, (size_t)(lv.nsets + 1) * sizeof *lv.sets);
            lv.sets[lv.nsets++] = cur;
            cur.nlines = 0;
            cur.lines = NULL;
            continue;
        }
        if (!line[0]) continue;
        run++;  /* the engine's first pass counts lines from one "&" to the next, across "&&" */
        cur.lines = realloc(cur.lines, (size_t)(cur.nlines + 1) * sizeof *cur.lines);
        cur.lines[cur.nlines++] = strdup(line);
    }
    for (int i = 0; i < cur.nlines; i++) free(cur.lines[i]);
    free(cur.lines);
    for (int s = 0; s < lv.nsets; s++) {
        for (int i = 0; i < lv.sets[s].nlines; i++) free(lv.sets[s].lines[i]);
        free(lv.sets[s].lines);
    }
    free(lv.sets);
    if (d->nlevels < 1) return;
    d->nfilters = maxlines;
    d->filters = calloc((size_t)(maxlines > 0 ? maxlines : 1), sizeof *d->filters);
    for (int i = 0; i < maxlines; i++) filter_parse(&d->filters[i], deflt);
    for (int i = 0; i < nlf; i++)
        if (lf[i].n >= 1 && lf[i].n <= maxlines) filter_parse(&d->filters[lf[i].n - 1], lf[i].spec);
    d->cur = 0;
}

static ds_set *dsbank_cur_set(dsbank *d)
{
    ds_level *l;
    if (d->cur < 0 || d->cur >= d->nlevels) return NULL;
    l = &d->levels[d->cur];
    return l->cur >= 0 && l->cur < l->nsets ? &l->sets[l->cur] : NULL;
}

/* an optional level argument (from 1); -1 when it is given but out of range */
static int dsbank_level_arg(dsbank *d, int argc, const value *argv, int k)
{
    char b[24];
    int l;
    if (k >= argc || argv[k].t == VAL_NONE || !val_text(&argv[k], b, sizeof b)[0]) return d->cur;
    l = (int)val_num(&argv[k]) - 1;
    return l >= 0 && l < d->nlevels ? l : -1;
}

static int dsbank_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    dsbank *d = calloc(1, sizeof *d);
    (void)v; (void)argc; (void)argv;
    d->cur = -1;
    o->data = d;
    return 0;
}

static void dsbank_destroy(vm *v, vm_obj *o)
{
    (void)v;
    if (o->data) { dsbank_free_tables(o->data); free(o->data); }
    o->data = NULL;
}

static int dsbank_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    dsbank *d = o->data;
    char b[64], t[16];
    (void)v;
    if (!d) return VM_OK;
    if (strcmp(m, "load") == 0) {
        /* load "file", or load id type (a resource, through datasetBank's resource loader) */
        size_t size = 0;
        void *data;
        const char *type = arg_text(argc, argv, 1, t, sizeof t);
        if (type[0]) data = load_res(type, arg_int(argc, argv, 0, 0), &size);
        else data = read_data_file(arg_text(argc, argv, 0, b, sizeof b), &size);
        if (!data) { vm_log("natives: RDatasetBank: cannot load %s\n", arg_text(argc, argv, 0, b, sizeof b)); return VM_OK; }
        dsbank_parse(d, data, size);
        free(data);
        return VM_OK;
    }
    if (strcmp(m, "incrementDataset") == 0) {
        int l = dsbank_level_arg(d, argc, argv, 0);
        if (d->cur < 0 || l < 0) return VM_OK;
        if (++d->levels[l].cur == d->levels[l].nsets) d->levels[l].cur = 0;
        return VM_OK;
    }
    return VM_UNKNOWN;
}

static int dsbank_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    dsbank *d = o->data;
    const value *ex;
    int nex = vm_set_extra(v, &ex), k = (int)val_num(val) - 1;
    if (!d) return VM_OK;
    if (strcmp(p, "currentLevel") == 0) { if (k >= 0 && k < d->nlevels) d->cur = k; return VM_OK; }
    if (strcmp(p, "currentDataset") == 0) {
        /* set currentDataset n [level] */
        int l = dsbank_level_arg(d, nex, ex, 0);
        if (d->cur < 0 || l < 0) return VM_OK;
        if (k >= 0 && k < d->levels[l].nsets) d->levels[l].cur = k;
        return VM_OK;
    }
    return VM_UNKNOWN;
}

static int dsbank_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    dsbank *d = o->data;
    ds_set *s;
    char b[24];
    (void)v;
    if (!d) { val_str(out, ""); return VM_OK; }
    s = dsbank_cur_set(d);
    if (strcmp(p, "isDataLoaded") == 0) { val_int(out, d->cur != -1); return VM_OK; }
    if (strcmp(p, "numLevels") == 0) { val_int(out, d->nlevels); return VM_OK; }
    if (strcmp(p, "currentLevel") == 0) { val_int(out, d->cur + 1); return VM_OK; }
    if (strcmp(p, "numLines") == 0) { if (s) val_int(out, s->nlines); else val_str(out, ""); return VM_OK; }
    if (strcmp(p, "currentDataset") == 0 || strcmp(p, "numDatasets") == 0) {
        int l = dsbank_level_arg(d, argc, argv, 0);
        if (d->cur < 0 || l < 0) val_str(out, "");
        else val_int(out, p[0] == 'c' ? d->levels[l].cur + 1 : d->levels[l].nsets);
        return VM_OK;
    }
    if (strcmp(p, "data") == 0 || strcmp(p, "numFields") == 0) {
        int line = arg_int(argc, argv, 0, 0) - 1;
        const char *word = arg_text(argc, argv, 1, b, sizeof b);
        if (!s || line < 0 || line >= s->nlines) { val_str(out, ""); return VM_OK; }
        if (p[0] == 'n') { val_int(out, line < d->nfilters ? filter_count(&d->filters[line], s->lines[line]) : 1); return VM_OK; }
        if (!word[0]) { val_auto(out, s->lines[line]); return VM_OK; }
        {
            char w[0x50];
            if (line < d->nfilters) filter_word(&d->filters[line], s->lines[line], atoi(word), w, sizeof w);
            else w[0] = 0;
            val_auto(out, w);
        }
        return VM_OK;
    }
    return VM_UNKNOWN;
}

static const vm_class c_dsbank = { "RDatasetBank", dsbank_create, dsbank_destroy, dsbank_play, dsbank_set, dsbank_get, NULL };

/* ---------------------------------------------------------------- puzzles */

/* RPuzzle keeps the answers and containers the script adds; RGraphicAnswer is a draggable answer whose
 * picture is an animation child (graphicID, graphicFrameNumber); RAttributeContainer holds one answer and
 * is solved when that answer's attribute is its own. Dragging: the engine's movable trinkets follow the
 * mouse between the mouse-down (answer_FirePickedUp) and the mouse-up (answer_FireDropped) links. */
typedef struct pz_answer pz_answer;
typedef struct rtext rtext;
static void label_sync(pz_answer *a);
static void label_free(pz_answer *a);
static void label_copy(pz_answer *a, const pz_answer *s);
typedef struct pz_cont pz_cont;
typedef struct puzzle puzzle;

struct pz_answer {
    int cursor, grab;  /* 0: answer_SetDefaultCursorBC and AOCursor's 4064 and 4065 */
    vm_obj *obj;
    ranim *gfx;                  /* child 1: RGraphicAnswer::setGraphicID */
    int graphic_id, is_solid;
    int x, y;                    /* top-left, kept for an answer with no picture */
    int home_x, home_y, home_z;  /* home_z: +0x150, the z ReturnHome restores */
    int z, value, held, movable, touchy, hidden;
    int go_home_sound, pick_up_sound, snap_sound;
    int extra_l, extra_t, extra_r, extra_b;
    int hot_x, hot_y, using_hot;
    char attr[64];
    rtext *label;                /* RGraphicTextAnswer: its text, drawn in the picture's box */
    int tm_l, tm_t, tm_r, tm_b, toff_x, toff_y, tcenter, twrap;
    struct {                     /* RDoubleGraphicTextAnswer: the second picture and its text */
        ranim *gfx;
        rtext *label;
        int graphic_id, x, y;    /* +0x1a0: where the picture is loaded */
        int tm_l, tm_t, tm_r, tm_b, toff_x, toff_y, tcenter, twrap;
    } b;
    int x1, y1;                  /* +0x198: where the first is loaded, when there are two */
    int is_double;
    pz_cont *in;                 /* +0x168: the container it is in */
    puzzle *pz;                  /* the puzzle that linked it (puzzle_LinkAnswer) */
};

#define PZ_HOLD 64
#define PZ_MATCH 64
enum { CONT_ATTR, CONT_VERTICAL, CONT_STACKING, CONT_GRID };
struct pz_cont {
    int kind;
    vm_obj *obj;
    ranim *gfx;                  /* the graphic forms of the factory */
    rect box;
    int z, hidden, touchy;
    char attr[64];
    pz_answer *held[PZ_HOLD];
    int nheld;
    int enabled, lock_correct, reject_incorrect, highlighted, anchor, anchor_x, anchor_y, pixel_compare;
    char *match[PZ_MATCH];       /* addAnswerMatch: the strings that solve it */
    int nmatch;
    int delta_z, slide_sound;    /* vertical */
    int top, value, solved_count, dropped_sound;  /* stacking: top is +0x15c, where the next answer goes */
    int cols, rows, cell_w, cell_h, grid_visible, fill_color, grid_color;  /* grid */
    char *cells;                 /* +0x15c: cols * rows characters, ' ' free */
    pz_answer *perm[PZ_HOLD];    /* addPermanentPiece */
    int nperm;
};

#define PZ_ITEMS 96
#define PZ_LISTS 32
struct puzzle {
    vm_obj *obj;
    pz_answer *ans[PZ_ITEMS];
    int nans;
    pz_cont *cont[PZ_ITEMS];
    int ncont;
    struct { pz_cont *c[24]; int n; } solved[PZ_LISTS];  /* addSolvedContainerList */
    int nsolved;
    int home_type, lock_correct, reject_incorrect, flyovers, scramble;
    int prev_x, prev_y;          /* +0xd0, +0xd4: where the answer was picked up */
    pz_cont *prev_cont;          /* +0xd8 */
    pz_cont *flyover;            /* +0xdc: the container last told answerFlyOn */
};

static puzzle *puzzles[16];
static int npuzzles;
static pz_answer *answers[PZ_ITEMS];
static int nanswers;
static pz_cont *conts[PZ_ITEMS * 2];
static int nconts;
static struct { pz_answer *a; int dx, dy; } drag;

static int answer_g_go_home, answer_g_pick_up, answer_g_snap;  /* SetAnswer...Sound: defaults for new answers */

static const vm_class c_ganswer, c_attrcont, c_puzzle;

static const vm_class c_gtanswer, c_dgtanswer, c_vertcont, c_stackcont, c_gridcont;
static pz_answer *object_answer(vm_obj *o)
{
    return o && !o->dead && (o->cls == &c_ganswer || o->cls == &c_gtanswer || o->cls == &c_dgtanswer) ? o->data : NULL;
}
static pz_cont *object_cont(vm_obj *o)
{
    return o && !o->dead && (o->cls == &c_attrcont || o->cls == &c_vertcont || o->cls == &c_stackcont || o->cls == &c_gridcont) ? o->data : NULL;
}

/* a script argument naming an object ("answerH."+i) or holding one */
static vm_obj *arg_object(int argc, const value *argv, int k)
{
    char b[64];
    if (k >= argc) return NULL;
    if (argv[k].t == VAL_OBJ) return argv[k].o;
    return named_object(val_text(&argv[k], b, sizeof b));
}

static rect answer_box(const pz_answer *a)
{
    rect r;
    if (a->gfx && a->b.gfx) {  /* OMMultiTrinket::updateBox: around both */
        rect q = a->b.gfx->a.t.box;
        r = a->gfx->a.t.box;
        if (q.x0 < r.x0) r.x0 = q.x0;
        if (q.y0 < r.y0) r.y0 = q.y0;
        if (q.x1 > r.x1) r.x1 = q.x1;
        if (q.y1 > r.y1) r.y1 = q.y1;
        return r;
    }
    if (a->gfx) return a->gfx->a.t.box;
    r.x0 = r.x1 = a->x;
    r.y0 = r.y1 = a->y;
    return r;
}

static void answer_move(pz_answer *a, int x, int y)
{
    rect b = answer_box(a);
    if (a->gfx) anim_offset(&a->gfx->a, x - b.x0, y - b.y0);
    if (a->b.gfx) anim_offset(&a->b.gfx->a, x - b.x0, y - b.y0);
    a->x = x;
    a->y = y;
    label_sync(a);
}

static void answer_set_z(pz_answer *a, int z)
{
    a->z = z;
    if (a->gfx) trinket_set_z(&a->gfx->a.t, z);
    if (a->b.gfx) trinket_set_z(&a->b.gfx->a.t, z);
    label_sync(a);
}

static void answer_set_touchy(pz_answer *a, int on)
{
    a->touchy = on;
    if (a->gfx) a->gfx->a.t.touchy = on;
    if (a->b.gfx) a->b.gfx->a.t.touchy = on;
}

static void sfx(int id) { if (id) soundbank_play(id); }

/* RAnswer::ReturnHome (slot 68): unless held, home, the home z, and the go-home sound */
static void answer_return_home(pz_answer *a)
{
    if (a->held) return;
    answer_move(a, a->home_x, a->home_y);
    answer_set_z(a, a->home_z);
    sfx(a->go_home_sound);
}

/* RAnswer::answer_GetDropRect: the box less the extra margins */
static rect answer_drop_rect(const pz_answer *a)
{
    rect b = answer_box(a), r;
    r.x0 = b.x0 + a->extra_l;
    r.y0 = b.y0 + a->extra_t;
    r.x1 = b.x1 - a->extra_r;
    r.y1 = b.y1 - a->extra_b;
    return r;
}

/* RAnswer::SnapIntoPlace (slot 69): the drop rectangle centred in r, then the snap sound */
static void answer_snap(pz_answer *a, const rect *r)
{
    rect d = answer_drop_rect(a);
    answer_move(a, ((d.x0 - d.x1 - r->x0 + r->x1) / 2 - a->extra_l) + r->x0,
                   ((d.y0 - d.y1 - r->y0 + r->y1) / 2 - a->extra_t) + r->y0);
    sfx(a->snap_sound);
}

static void answer_disable(pz_answer *a) { a->movable = 0; answer_set_touchy(a, 0); }  /* slot 67 */
static void answer_enable(pz_answer *a) { a->movable = 1; answer_set_touchy(a, 1); }   /* slot 70 */

/* answer_SetContainer: removedFromContainer for the old one, addedToContainer for the new */
static void answer_set_container(pz_answer *a, pz_cont *c)
{
    if (a->in == c) return;
    if (a->in) fire(a->obj, "removedFromContainer");
    if (c) fire(a->obj, "addedToContainer");
    a->in = c;
}

static int drop_height(const pz_answer *a) { rect d = answer_drop_rect(a); return d.y1 - d.y0; }

static int held_height(const pz_cont *c)
{
    int h = 0;
    for (int i = 0; i < c->nheld; i++) h += drop_height(c->held[i]);
    return h;
}

/* RVerticalContainer::vContainer_BuildAttributeString: the attributes, top to bottom */
static void vert_string(const pz_cont *c, char *out, size_t n)
{
    size_t k = 0;
    out[0] = 0;
    for (int i = 0; i < c->nheld && k < n; i++) k += (size_t)snprintf(out + k, n - k, "%s", c->held[i]->attr);
}

/* matchString_Equals_cb: '~' stands for any character */
static int grid_match(const char *m, const char *cells)
{
    for (; *m; m++, cells++) {
        if (!*cells) return 1;
        if (*m != '~' && *m != *cells) return 0;
    }
    return 1;
}

static int cont_solved(const pz_cont *c)
{
    switch (c->kind) {
    case CONT_VERTICAL: {
        char s[512];
        vert_string(c, s, sizeof s);
        for (int i = 0; i < c->nmatch; i++) if (strcmp(c->match[i], s) == 0) return 1;
        return 0;
    }
    case CONT_STACKING: {
        int sum = 0;
        for (int i = 0; i < c->nheld; i++) sum += c->held[i]->value;
        return sum == c->value && (c->solved_count == -1 || c->solved_count == c->nheld);
    }
    case CONT_GRID:
        for (int i = 0; i < c->nmatch; i++) if (grid_match(c->match[i], c->cells)) return 1;
        return 0;
    }
    return c->nheld > 0 && strcmp(c->held[0]->attr, c->attr) == 0;  /* RAttributeContainer::isSolved */
}

static int cont_full(const pz_cont *c)
{
    switch (c->kind) {
    case CONT_VERTICAL: return held_height(c) >= c->box.y1 - c->box.y0;
    /* RStackingContainer::isFull answers the other way round: 1 while there is still room */
    case CONT_STACKING: return held_height(c) < c->box.y1 - c->box.y0;
    case CONT_GRID: return 0;
    }
    return c->nheld == 1;  /* RAttributeContainer::isFull */
}

/* a grid piece's attribute "width;height;column;row;cells": the last is width * height characters, '*'
 * where the piece is open, and column, row (from 1) is the cell its hot point is in */
typedef struct { int w, h, col, row; char cells[52]; } grid_piece;

static int grid_parse(const pz_answer *a, grid_piece *g)
{
    memset(g, 0, sizeof *g);
    if (sscanf(a->attr, "%d;%d;%d;%d;%51s", &g->w, &g->h, &g->col, &g->row, g->cells) != 5) return 0;
    return g->w > 0 && g->h > 0 && g->w * g->h <= (int)strlen(g->cells);
}

static int grid_piece_fits(const pz_cont *c, const pz_answer *a, int col, int row)  /* grid_PieceFits */
{
    grid_piece g;
    int x0, y0;
    if (col < 0 || col >= c->cols || row < 0 || row >= c->rows || !grid_parse(a, &g)) return 0;
    x0 = col - g.col + 1;
    y0 = row - g.row + 1;
    if (x0 < 0 || y0 < 0 || x0 + g.w > c->cols || y0 + g.h > c->rows) return 0;
    for (int y = 0; y < g.h; y++)
        for (int x = 0; x < g.w; x++)
            if (g.cells[y * g.w + x] != '*' && c->cells[(y0 + y) * c->cols + x0 + x] != ' ') return 0;
    return 1;
}

/* grid_StampPiece (erase 0) and grid_ClearPiece (erase 1) */
static void grid_stamp(pz_cont *c, const pz_answer *a, int col, int row, int erase)
{
    grid_piece g;
    if (!grid_parse(a, &g)) {
        if (col >= 0 && col < c->cols && row >= 0 && row < c->rows) c->cells[row * c->cols + col] = erase ? ' ' : '*';
        return;
    }
    for (int y = 0; y < g.h; y++)
        for (int x = 0; x < g.w; x++) {
            int cx = col - g.col + 1 + x, cy = row - g.row + 1 + y;
            if (g.cells[y * g.w + x] == '*' || cx < 0 || cx >= c->cols || cy < 0 || cy >= c->rows) continue;
            c->cells[cy * c->cols + cx] = erase ? ' ' : g.cells[y * g.w + x];
        }
}

static void grid_cell_of(const pz_cont *c, const pz_answer *a, int *col, int *row)
{
    rect b = answer_box(a);
    *col = (b.x0 + a->hot_x - c->box.x0) / c->cell_w;
    *row = (b.y0 + a->hot_y - c->box.y0) / c->cell_h;
}

/* the cell under the hot point, or the first of its neighbours where the piece fits */
static int grid_find(const pz_cont *c, const pz_answer *a, int *col, int *row)
{
    static const signed char near[9][2] = { { 0, 0 }, { -1, -1 }, { 0, -1 }, { 1, -1 }, { -1, 0 }, { 1, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 } };
    int x, y;
    grid_cell_of(c, a, &x, &y);
    for (int i = 0; i < 9; i++) {
        *col = x + near[i][0];
        *row = y + near[i][1];
        if (grid_piece_fits(c, a, *col, *row)) return 1;
    }
    return 0;
}

static void answer_snap(pz_answer *a, const rect *r);

/* move the hot point to the middle of the cell, one above the grid, and mark the cells */
static void grid_put(pz_cont *c, pz_answer *a, int col, int row)
{
    rect b = answer_box(a);
    int dx = c->box.x0 + c->cell_w * col + c->cell_w / 2 - (b.x0 + a->hot_x);
    int dy = c->box.y0 + c->cell_h * row + c->cell_h / 2 - (b.y0 + a->hot_y);
    b.x0 += dx; b.x1 += dx; b.y0 += dy; b.y1 += dy;
    answer_snap(a, &b);
    answer_set_z(a, c->z + 1);
    grid_stamp(c, a, col, row, 0);
}

static int rect_area_of_overlap(const rect *a, const rect *b)
{
    int x0 = a->x0 > b->x0 ? a->x0 : b->x0, x1 = a->x1 < b->x1 ? a->x1 : b->x1;
    int y0 = a->y0 > b->y0 ? a->y0 : b->y0, y1 = a->y1 < b->y1 ? a->y1 : b->y1;
    return x1 > x0 && y1 > y0 ? (x1 - x0) * (y1 - y0) : 0;
}

/* RAttributeContainer::acceptsAnswer (slot 71): enabled and empty; the score is how much of the answer's
 * drop rectangle lies on the box (or, with isUsingHotPoint, whether its hot point does); a container
 * that rejects incorrect answers takes only its own attribute */
static int cont_accepts(const pz_cont *c, const pz_answer *a, int *score)
{
    int ok = c->enabled && c->nheld == 0;
    rect ab = answer_box(a), d = answer_drop_rect(a);
    if (c->kind == CONT_VERTICAL || c->kind == CONT_STACKING) {
        /* enabled, room for its height, and touching the box */
        *score = rect_area_of_overlap(&d, &c->box);
        return c->enabled && drop_height(a) + held_height(c) <= c->box.y1 - c->box.y0 && rect_area_of_overlap(&ab, &c->box) > 0;
    }
    if (c->kind == CONT_GRID) {
        /* the hot point on the grid, and a place for the piece at that cell or beside it */
        int px = ab.x0 + a->hot_x, py = ab.y0 + a->hot_y, col, row;
        if (px < c->box.x0 || px >= c->box.x1 || py < c->box.y0 || py >= c->box.y1) return 0;
        *score = rect_area_of_overlap(&d, &c->box);
        return grid_find(c, a, &col, &row);
    }
    if (a->using_hot) {
        int px = ab.x0 + a->hot_x, py = ab.y0 + a->hot_y;
        int in = px >= c->box.x0 && px < c->box.x1 && py >= c->box.y0 && py < c->box.y1;
        ok &= in;
        *score = in;
    } else {
        ok &= rect_area_of_overlap(&ab, &c->box) > 0;
        *score = rect_area_of_overlap(&d, &c->box);
    }
    if (c->reject_incorrect && strcmp(a->attr, c->attr) != 0) ok = 0;
    return ok;
}

/* RAttributeContainer::placeAnswer (slot 74): snapped into the box (or at the anchor point), one above
 * the container, and disabled if it is right and right answers lock */
static void answer_offset_y(pz_answer *a, int dy) { rect b = answer_box(a); answer_move(a, b.x0, b.y0 + dy); }

/* RVerticalContainer::placeAnswer: the answer goes in where it was dropped, above the first one whose
 * middle is below its top; those above slide up and those below slide down to make room, then all are
 * pushed back inside the box from the top and from the bottom */
static void vert_place(pz_cont *c, pz_answer *a)
{
    rect r = answer_drop_rect(a), snap;
    int n = 0, k, y, slid = 0;
    for (int i = 0; i < c->nheld; i++) if (c->held[i] != a) c->held[n++] = c->held[i];
    c->nheld = n;
    for (k = 0; k < n; k++) {
        rect d = answer_drop_rect(c->held[k]);
        if (r.y0 <= (d.y1 + d.y0) / 2) break;
    }
    y = r.y0;
    for (int i = k - 1; i >= 0; i--) {
        rect d = answer_drop_rect(c->held[i]);
        if (d.y1 < y) break;
        answer_offset_y(c->held[i], y - d.y1);
        slid = 1;
        y = answer_drop_rect(c->held[i]).y0;
    }
    y = r.y1;
    for (int i = k; i < n; i++) {
        rect d = answer_drop_rect(c->held[i]);
        if (y <= d.y0) break;
        answer_offset_y(c->held[i], y - d.y0);
        slid = 1;
        y = answer_drop_rect(c->held[i]).y1;
    }
    snap.x0 = c->box.x0;
    snap.x1 = c->box.x1;
    snap.y0 = r.y0;
    snap.y1 = r.y1;
    answer_snap(a, &snap);
    if (n < PZ_HOLD) {
        memmove(&c->held[k + 1], &c->held[k], (size_t)(n - k) * sizeof *c->held);
        c->held[k] = a;
        c->nheld = n + 1;
    }
    /* vContainer_RestackAnswers */
    {
        int z = c->delta_z < 0 ? c->z + 1 - c->delta_z * c->nheld : c->z + 1;
        for (int i = 0; i < c->nheld; i++, z += c->delta_z) answer_set_z(c->held[i], z);
    }
    y = c->box.y0;
    for (int i = 0; i < c->nheld; i++) {
        rect d = answer_drop_rect(c->held[i]);
        if (d.y0 < y) { answer_offset_y(c->held[i], y - d.y0); slid = 1; }
        y = answer_drop_rect(c->held[i]).y1;
    }
    y = c->box.y1;
    for (int i = c->nheld - 1; i >= 0; i--) {
        rect d = answer_drop_rect(c->held[i]);
        if (d.y1 > y) { answer_offset_y(c->held[i], y - d.y1); slid = 1; }
        y = answer_drop_rect(c->held[i]).y0;
    }
    if (slid) sfx(c->slide_sound);
}

/* RStackingContainer::placeAnswer: on top of the pile */
static void stack_place(pz_cont *c, pz_answer *a)
{
    int h = drop_height(a);
    rect r;
    r.x0 = c->box.x0;
    r.x1 = c->box.x1;
    r.y1 = c->top;
    r.y0 = h < 1 ? c->top : c->top - h;
    answer_snap(a, &r);
    if (h >= 1) c->top -= drop_height(a);
}

/* RStackingContainer::unplaceAnswer: those above it drop down */
static void stack_unplace(pz_cont *c, pz_answer *a)
{
    rect d = answer_drop_rect(a);
    int h = d.y1 - d.y0, moved = 0;
    c->top += h;
    for (int i = 0; i < c->nheld; i++)
        if (answer_drop_rect(c->held[i]).y0 < d.y0) { answer_offset_y(c->held[i], h); moved = 1; }
    if (moved && c->dropped_sound != -1) sfx(c->dropped_sound);
}

static void cont_place(pz_cont *c, pz_answer *a)
{
    rect r = c->box;
    if (c->kind == CONT_VERTICAL) { vert_place(c, a); return; }
    if (c->kind == CONT_STACKING) { stack_place(c, a); return; }
    if (c->kind == CONT_GRID) {
        int col, row;
        grid_find(c, a, &col, &row);  /* none fits: the last one tried, as in the game */
        grid_put(c, a, col, row);
        return;
    }
    if (c->anchor) {
        rect b = answer_box(a);
        r.x0 = c->box.x0 + c->anchor_x;
        r.y0 = c->box.y0 + c->anchor_y;
        r.x1 = r.x0 + (b.x1 - b.x0);
        r.y1 = r.y0 + (b.y1 - b.y0);
    }
    if (a->using_hot) { r.x0 -= a->hot_x; r.x1 -= a->hot_x; r.y0 -= a->hot_y; r.y1 -= a->hot_y; }
    answer_snap(a, &r);
    answer_set_z(a, c->z + 1);
    if (c->lock_correct && cont_solved(c)) answer_disable(a);
}

/* RContainer::addAnswer: listed, placed, then "answerPlaced" */
static void cont_add_answer(pz_cont *c, pz_answer *a)
{
    if (c->nheld < PZ_HOLD) c->held[c->nheld++] = a;
    cont_place(c, a);
    fire(c->obj, "answerPlaced");
}

/* RContainer::removeAnswer: unlisted, unplaceAnswer (nothing to do for the attribute and vertical ones),
 * "answerRemoved" */
static void cont_remove_answer(pz_cont *c, pz_answer *a)
{
    for (int i = 0; i < c->nheld; i++)
        if (c->held[i] == a) { memmove(&c->held[i], &c->held[i + 1], (size_t)(c->nheld - i - 1) * sizeof *c->held); c->nheld--; break; }
    if (c->kind == CONT_STACKING) stack_unplace(c, a);
    if (c->kind == CONT_GRID) {
        int col, row;
        grid_cell_of(c, a, &col, &row);
        grid_stamp(c, a, col, row, 1);
    }
    fire(c->obj, "answerRemoved");
}

static void cont_remove_if_holding(pz_answer *a, pz_cont *c)  /* container_RemoveIfHolding */
{
    if (a->in != c || !c) return;
    cont_remove_answer(c, a);
    answer_set_container(a, NULL);
}

static void puzzle_put(puzzle *pz, pz_answer *a, pz_cont *c)  /* RPuzzle::PutAnswerInContainer */
{
    (void)pz;
    answer_set_container(a, c);
    cont_add_answer(c, a);
}

/* RPuzzle::AreAllContainersSolved: a solution list all of whose containers are solved (an empty list
 * counts); with none, every container */
static int puzzle_solved(const puzzle *pz)
{
    for (int l = 0; l < pz->nsolved; l++) {
        int all = 1;
        for (int i = 0; i < pz->solved[l].n; i++) if (pz->solved[l].c[i] && !cont_solved(pz->solved[l].c[i])) { all = 0; break; }
        if (all) return 1;
    }
    for (int i = 0; i < pz->ncont; i++) if (!cont_solved(pz->cont[i])) return 0;
    return 1;
}

static int puzzle_all_full(const puzzle *pz)
{
    for (int i = 0; i < pz->ncont; i++) if (!cont_full(pz->cont[i])) return 0;
    return 1;
}

static int puzzle_all_used(const puzzle *pz)
{
    for (int i = 0; i < pz->nans; i++) if (!pz->ans[i]->in) return 0;
    return 1;
}

static pz_cont *puzzle_best_container(const puzzle *pz, const pz_answer *a)
{
    pz_cont *best = NULL;
    int top = 0;
    for (int i = 0; i < pz->ncont; i++) {
        int score = 0;
        if (cont_accepts(pz->cont[i], a, &score) && score > top) { top = score; best = pz->cont[i]; }
    }
    return best;
}

static void puzzle_flyover(puzzle *pz, pz_cont *c)
{
    if (c == pz->flyover) return;
    if (pz->flyover) fire(pz->flyover->obj, "answerFlyOff");
    if (c) fire(c->obj, "answerFlyOn");
    pz->flyover = c;
}

/* puzzle_OnAnswerDropped: into the container that takes most of it, or home; then the puzzle's events */
static void puzzle_dropped(puzzle *pz, pz_answer *a)
{
    pz_cont *c = puzzle_best_container(pz, a);
    int wrong = 0;
    if (!c && pz->home_type == 1) {
        /* answerHomeType 1: back where it was picked up, into the container it came from */
        answer_move(a, pz->prev_x, pz->prev_y);
        c = pz->prev_cont;
    }
    puzzle_flyover(pz, c);
    if (!c) {
        answer_return_home(a);
        if (puzzle_solved(pz)) fire(pz->obj, "puzzleSolved");
        return;
    }
    puzzle_put(pz, a, c);
    if (puzzle_all_full(pz)) { fire(pz->obj, "containersFull"); wrong = 1; }
    if (puzzle_all_used(pz)) { fire(pz->obj, "answersUsed"); wrong = 1; }
    if (puzzle_solved(pz)) fire(pz->obj, "puzzleSolved");
    else if (wrong) fire(pz->obj, "puzzleWrong");
}

/* puzzle_DetachAnswer: remember where it was, and take it out of its container */
static void puzzle_detach(puzzle *pz, pz_answer *a)
{
    rect b = answer_box(a);
    pz->prev_x = b.x0;
    pz->prev_y = b.y0;
    pz->prev_cont = a->in;
    if (!a->in) { pz->flyover = NULL; return; }
    pz->flyover = a->in;
    cont_remove_if_holding(a, a->in);
}

static void answer_picked_up(pz_answer *a)  /* answer_FirePickedUp */
{
    a->held = 1;
    sfx(a->pick_up_sound);
    fire(a->obj, "pickedUp");
    if (a->pz) puzzle_detach(a->pz, a);
}

static void answer_dropped(pz_answer *a)  /* answer_FireDropped */
{
    a->held = 0;
    fire(a->obj, "dropped");
    if (a->pz) puzzle_dropped(a->pz, a);
}

static void label_raise(pz_answer *a);

/* OMTrinket::trTop, called for a movable trinket as the button goes down on it (twDoMouseDown): in front of all with
 * the same z, its pictures first and its texts over them */
static void answer_top(pz_answer *a)
{
    ranim *g[2];
    g[0] = a->gfx;
    g[1] = a->b.gfx;
    for (int i = 0; i < 2; i++) if (g[i] && g[i]->a.t.scene) { scene_remove(&SC, &g[i]->a.t); scene_add(&SC, &g[i]->a.t); }
    label_raise(a);
}

static void answer_load_graphic(pz_answer *a, int id)  /* RGraphicAnswer::setGraphicID */
{
    if (a->gfx) { if (drag.a == a) drag.a = NULL; ranim_free(a->gfx); a->gfx = NULL; }
    a->graphic_id = id;
    if (!id || !(a->gfx = ranim_load(id, a->z))) return;
    /* new OMAnimation(res, homeX, homeY, z): its location is the home point */
    a->gfx->a.reg_x = a->is_double ? a->x1 : a->home_x;
    a->gfx->a.reg_y = a->is_double ? a->y1 : a->home_y;
    a->gfx->a.t.touchy = a->touchy;
    a->gfx->a.t.hidden = a->hidden;
    ranim_begin(a->gfx);
    label_raise(a);
}

static void label_swap(pz_answer *a);

static void answer_load_graphic2(pz_answer *a, int id)  /* RDoubleGraphicTextAnswer::setGraphic2ID */
{
    int x = a->x1, y = a->y1;
    label_swap(a);
    a->x1 = a->b.x;
    a->y1 = a->b.y;
    answer_load_graphic(a, id);
    a->x1 = x;
    a->y1 = y;
    label_swap(a);
}

static void registry_add(void **list, int *n, int cap, void *x) { if (*n < cap) list[(*n)++] = x; }
static void registry_remove(void **list, int *n, void *x)
{
    for (int i = 0; i < *n; i++) if (list[i] == x) { list[i] = list[--*n]; return; }
}

static pz_answer *answer_new(vm_obj *o)
{
    pz_answer *a = calloc(1, sizeof *a);
    a->obj = o;
    a->movable = a->touchy = 1;
    a->go_home_sound = answer_g_go_home;
    a->pick_up_sound = answer_g_pick_up;
    a->snap_sound = answer_g_snap;
    o->data = a;
    registry_add((void **)answers, &nanswers, PZ_ITEMS, a);
    return a;
}

/* RGraphicAnswer x y z graphicID attribute value */
static int ganswer_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    pz_answer *a = answer_new(o);
    char b[64];
    (void)v;
    a->home_x = a->x = arg_int(argc, argv, 0, 0);
    a->home_y = a->y = arg_int(argc, argv, 1, 0);
    a->home_z = a->z = arg_int(argc, argv, 2, 0);
    snprintf(a->attr, sizeof a->attr, "%s", arg_text(argc, argv, 4, b, sizeof b));
    a->value = arg_int(argc, argv, 5, 0);
    answer_load_graphic(a, arg_int(argc, argv, 3, 0));
    return 0;
}

/* the copy constructor: everything but the puzzle's links and the container (RAnswer::RAnswer(const&)) */
static int ganswer_copy(vm *v, vm_obj *o, const vm_obj *src)
{
    const pz_answer *s = src->data;
    pz_answer *a;
    (void)v;
    if (!s) return -1;
    a = answer_new(o);
    *a = *s;
    a->obj = o;
    a->gfx = NULL;
    a->held = 0;
    a->in = NULL;
    a->pz = NULL;
    a->label = NULL;
    a->b.gfx = NULL;
    a->b.label = NULL;
    if (s->graphic_id || s->b.graphic_id) {
        rect b = answer_box(s);
        answer_load_graphic(a, s->graphic_id);
        if (s->b.graphic_id) answer_load_graphic2(a, s->b.graphic_id);
        if (a->gfx && s->gfx && s->gfx->a.cel >= 0) anim_set_frame(&a->gfx->a, anim_get_frame(&s->gfx->a));
        if (a->b.gfx && s->b.gfx && s->b.gfx->a.cel >= 0) anim_set_frame(&a->b.gfx->a, anim_get_frame(&s->b.gfx->a));
        if (a->gfx || a->b.gfx) answer_move(a, b.x0, b.y0);
    }
    label_copy(a, s);  /* after the pictures, so the text lies over them */
    return 0;
}

static void puzzle_forget_answer(puzzle *pz, pz_answer *a)
{
    for (int i = 0; i < pz->nans; i++)
        if (pz->ans[i] == a) { memmove(&pz->ans[i], &pz->ans[i + 1], (size_t)(pz->nans - i - 1) * sizeof *pz->ans); pz->nans--; i--; }
}

static void ganswer_destroy(vm *v, vm_obj *o)
{
    pz_answer *a = o->data;
    (void)v;
    if (!a) return;
    if (drag.a == a) drag.a = NULL;
    if (a->in) {
        pz_cont *c = a->in;
        for (int i = 0; i < c->nheld; i++)
            if (c->held[i] == a) { memmove(&c->held[i], &c->held[i + 1], (size_t)(c->nheld - i - 1) * sizeof *c->held); c->nheld--; break; }
    }
    for (int i = 0; i < npuzzles; i++) puzzle_forget_answer(puzzles[i], a);
    for (int i = 0; i < nconts; i++)
        for (int k = 0; k < conts[i]->nperm; k++) if (conts[i]->perm[k] == a) conts[i]->perm[k--] = conts[i]->perm[--conts[i]->nperm];
    registry_remove((void **)answers, &nanswers, a);
    label_free(a);
    ranim_free(a->gfx);
    if (a->b.gfx) ranim_free(a->b.gfx);
    free(a);
    o->data = NULL;
}

static int ganswer_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    pz_answer *a = o->data;
    (void)v; (void)argc; (void)argv;
    if (!a) return VM_OK;
    if (strcmp(m, "playAnimation") == 0) { if (a->gfx) ranim_play(a->gfx, -1); return VM_OK; }
    if (strcmp(m, "stopAnimation") == 0) { if (a->gfx) anim_pause(&a->gfx->a); return VM_OK; }
    if (strcmp(m, "replacePaletteEntry") == 0) { once("replacePaletteEntry"); return VM_OK; }
    if (strcmp(m, "setAOCursor") == 0) return set_cursors(&a->cursor, &a->grab, argc, argv);
    return VM_UNKNOWN;
}

static int ganswer_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    pz_answer *a = o->data;
    int n = (int)val_num(val);
    char b[64];
    (void)v;
    if (is_handler(p) || strcmp(p, "pickedUp") == 0 || strcmp(p, "dropped") == 0 ||
        strcmp(p, "addedToContainer") == 0 || strcmp(p, "removedFromContainer") == 0)
        return VM_PROP_STORE;
    if (!a) return VM_OK;
    if (strcmp(p, "attribute") == 0) { snprintf(a->attr, sizeof a->attr, "%s", val_text(val, b, sizeof b)); return VM_OK; }
    if (strcmp(p, "graphicID") == 0) { answer_load_graphic(a, n); return VM_OK; }
    if (strcmp(p, "graphicFrameNumber") == 0) { if (a->gfx) anim_set_frame(&a->gfx->a, n); return VM_OK; }
    if (strcmp(p, "isSolid") == 0) { a->is_solid = n; return VM_OK; }
    /* set_homeX / set_homeY also move it there (trSetX, trSetY) */
    if (strcmp(p, "homeX") == 0) { a->home_x = n; answer_move(a, n, answer_box(a).y0); return VM_OK; }
    if (strcmp(p, "homeY") == 0) { a->home_y = n; answer_move(a, answer_box(a).x0, n); return VM_OK; }
    if (strcmp(p, "x") == 0) { answer_move(a, n, answer_box(a).y0); return VM_OK; }
    if (strcmp(p, "y") == 0) { answer_move(a, answer_box(a).x0, n); return VM_OK; }
    if (strcmp(p, "z") == 0) { answer_set_z(a, n); return VM_OK; }
    if (strcmp(p, "visible") == 0) {
        a->hidden = n == 0;
        if (a->gfx) trinket_set_hidden(&a->gfx->a.t, a->hidden);
        if (a->b.gfx) trinket_set_hidden(&a->b.gfx->a.t, a->hidden);
        label_sync(a);
        return VM_OK;
    }
    if (strcmp(p, "touchy") == 0) { answer_set_touchy(a, n != 0); return VM_OK; }
    if (strcmp(p, "movable") == 0) { a->movable = n != 0; return VM_OK; }
    if (strcmp(p, "goHomeSound") == 0) { a->go_home_sound = n; return VM_OK; }
    if (strcmp(p, "pickUpSound") == 0) { a->pick_up_sound = n; return VM_OK; }
    if (strcmp(p, "snapSound") == 0) { a->snap_sound = n; return VM_OK; }
    if (strcmp(p, "value") == 0) { a->value = n; return VM_OK; }
    if (strcmp(p, "extraLeft") == 0) { a->extra_l = n; return VM_OK; }
    if (strcmp(p, "extraTop") == 0) { a->extra_t = n; return VM_OK; }
    if (strcmp(p, "extraRight") == 0) { a->extra_r = n; return VM_OK; }
    if (strcmp(p, "extraBottom") == 0) { a->extra_b = n; return VM_OK; }
    if (strcmp(p, "hotPointX") == 0) { a->hot_x = n; return VM_OK; }
    if (strcmp(p, "hotPointY") == 0) { a->hot_y = n; return VM_OK; }
    if (strcmp(p, "isUsingHotPoint") == 0) { a->using_hot = n; return VM_OK; }
    return VM_UNKNOWN;
}

static int ganswer_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    pz_answer *a = o->data;
    rect b;
    (void)v; (void)argc; (void)argv;
    if (is_handler(p) || strcmp(p, "pickedUp") == 0 || strcmp(p, "dropped") == 0 ||
        strcmp(p, "addedToContainer") == 0 || strcmp(p, "removedFromContainer") == 0)
        return VM_PROP_STORE;
    if (!a) { val_int(out, 0); return VM_OK; }
    b = answer_box(a);
    if (strcmp(p, "attribute") == 0) { val_auto(out, a->attr); return VM_OK; }
    if (strcmp(p, "graphicFrameNumber") == 0) { val_int(out, a->gfx ? anim_get_frame(&a->gfx->a) : 0); return VM_OK; }
    if (strcmp(p, "isSolid") == 0) { val_int(out, a->is_solid); return VM_OK; }
    if (strcmp(p, "homeX") == 0) { val_int(out, a->home_x); return VM_OK; }
    if (strcmp(p, "homeY") == 0) { val_int(out, a->home_y); return VM_OK; }
    if (strcmp(p, "x") == 0) { val_int(out, b.x0); return VM_OK; }
    if (strcmp(p, "y") == 0) { val_int(out, b.y0); return VM_OK; }
    if (strcmp(p, "width") == 0) { val_int(out, b.x1 - b.x0); return VM_OK; }
    if (strcmp(p, "height") == 0) { val_int(out, b.y1 - b.y0); return VM_OK; }
    if (strcmp(p, "z") == 0) { val_int(out, a->z); return VM_OK; }
    if (strcmp(p, "visible") == 0) { val_int(out, !a->hidden); return VM_OK; }
    if (strcmp(p, "touchy") == 0) { val_int(out, a->touchy); return VM_OK; }
    if (strcmp(p, "movable") == 0) { val_int(out, a->movable); return VM_OK; }
    if (strcmp(p, "isUsed") == 0) { val_int(out, a->in != NULL); return VM_OK; }
    if (strcmp(p, "goHomeSound") == 0) { val_int(out, a->go_home_sound); return VM_OK; }
    if (strcmp(p, "pickUpSound") == 0) { val_int(out, a->pick_up_sound); return VM_OK; }
    if (strcmp(p, "snapSound") == 0) { val_int(out, a->snap_sound); return VM_OK; }
    if (strcmp(p, "value") == 0) { val_int(out, a->value); return VM_OK; }
    if (strcmp(p, "extraLeft") == 0) { val_int(out, a->extra_l); return VM_OK; }
    if (strcmp(p, "extraTop") == 0) { val_int(out, a->extra_t); return VM_OK; }
    if (strcmp(p, "extraRight") == 0) { val_int(out, a->extra_r); return VM_OK; }
    if (strcmp(p, "extraBottom") == 0) { val_int(out, a->extra_b); return VM_OK; }
    if (strcmp(p, "hotPointX") == 0) { val_int(out, a->hot_x); return VM_OK; }
    if (strcmp(p, "hotPointY") == 0) { val_int(out, a->hot_y); return VM_OK; }
    if (strcmp(p, "isUsingHotPoint") == 0) { val_int(out, a->using_hot); return VM_OK; }
    return VM_UNKNOWN;
}

static const vm_class c_ganswer = { "RGraphicAnswer", ganswer_create, ganswer_destroy, ganswer_play, ganswer_set, ganswer_get, ganswer_copy };

static pz_cont *cont_new(vm_obj *o)
{
    pz_cont *c = calloc(1, sizeof *c);
    c->obj = o;
    c->enabled = c->touchy = 1;
    o->data = c;
    registry_add((void **)conts, &nconts, PZ_ITEMS * 2, c);
    return c;
}

/* RAttributeContainer x y w h z attribute (a rectangle), or the graphic forms
 * RAttributeContainer graphicID z attribute / RAttributeContainer graphicID x y z attribute */
static int attrcont_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    pz_cont *c = cont_new(o);
    char b[64];
    (void)v;
    if (argc >= 6) {
        int x = arg_int(argc, argv, 0, 0), y = arg_int(argc, argv, 1, 0);
        c->box.x0 = x;
        c->box.y0 = y;
        c->box.x1 = x + arg_int(argc, argv, 2, 0);
        c->box.y1 = y + arg_int(argc, argv, 3, 0);
        c->z = arg_int(argc, argv, 4, 0);
        snprintf(c->attr, sizeof c->attr, "%s", arg_text(argc, argv, 5, b, sizeof b));
        return 0;
    }
    {
        int four = argc >= 5, x = four ? arg_int(argc, argv, 1, 11111) : 11111, y = four ? arg_int(argc, argv, 2, 11111) : 11111;
        c->z = arg_int(argc, argv, four ? 3 : 1, 0);
        snprintf(c->attr, sizeof c->attr, "%s", arg_text(argc, argv, four ? 4 : 2, b, sizeof b));
        c->gfx = ranim_load(arg_int(argc, argv, 0, 0), c->z);
        if (c->gfx) c->gfx->a.t.cursor = c->gfx->a.t.grab = 0;  /* a plain trinket's */
        if (c->gfx) {
            if (x != 11111) c->gfx->a.reg_x = x;
            if (y != 11111) c->gfx->a.reg_y = y;
            ranim_begin(c->gfx);
            c->gfx->a.t.touchy = 0;
            c->box = c->gfx->a.t.box;
        }
    }
    return 0;
}

static int attrcont_copy(vm *v, vm_obj *o, const vm_obj *src)
{
    const pz_cont *s = src->data;
    pz_cont *c;
    (void)v;
    if (!s) return -1;
    c = cont_new(o);
    *c = *s;
    c->obj = o;
    c->nheld = c->nperm = 0;
    c->top = c->box.y1;
    c->gfx = NULL;  /* a picture is not copied: the copies of the scripts here are of plain rectangles */
    for (int i = 0; i < c->nmatch; i++) c->match[i] = strdup(s->match[i]);
    if (s->cells) c->cells = strdup(s->cells);
    return 0;
}

static void attrcont_destroy(vm *v, vm_obj *o)
{
    pz_cont *c = o->data;
    (void)v;
    if (!c) return;
    for (int i = 0; i < nanswers; i++) if (answers[i]->in == c) answers[i]->in = NULL;
    for (int i = 0; i < npuzzles; i++) {
        puzzle *pz = puzzles[i];
        for (int k = 0; k < pz->ncont; k++)
            if (pz->cont[k] == c) { memmove(&pz->cont[k], &pz->cont[k + 1], (size_t)(pz->ncont - k - 1) * sizeof *pz->cont); pz->ncont--; k--; }
        for (int l = 0; l < pz->nsolved; l++) for (int k = 0; k < pz->solved[l].n; k++) if (pz->solved[l].c[k] == c) pz->solved[l].c[k] = NULL;
        if (pz->flyover == c) pz->flyover = NULL;
        if (pz->prev_cont == c) pz->prev_cont = NULL;
    }
    registry_remove((void **)conts, &nconts, c);
    for (int i = 0; i < c->nmatch; i++) free(c->match[i]);
    free(c->cells);
    ranim_free(c->gfx);
    free(c);
    o->data = NULL;
}

static int attrcont_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    pz_cont *c = o->data;
    (void)v; (void)argc; (void)argv;
    if (!c) return VM_OK;
    if (strcmp(m, "playAnimation") == 0) { if (c->gfx) ranim_play(c->gfx, -1); return VM_OK; }
    if (strcmp(m, "stopAnimation") == 0) { if (c->gfx) anim_pause(&c->gfx->a); return VM_OK; }
    if (strcmp(m, "replacePaletteEntry") == 0) { once("replacePaletteEntry"); return VM_OK; }
    if (strcmp(m, "setAOCursor") == 0) return c->gfx ? set_cursors(&c->gfx->a.t.cursor, &c->gfx->a.t.grab, argc, argv) : VM_OK;
    return VM_UNKNOWN;
}

static int is_cont_handler(const char *p)
{
    return strcmp(p, "answerPlaced") == 0 || strcmp(p, "answerRemoved") == 0 || strcmp(p, "answerFlyOn") == 0 ||
           strcmp(p, "answerFlyOff") == 0 || is_handler(p);
}

static int attrcont_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    pz_cont *c = o->data;
    int n = (int)val_num(val);
    char b[64];
    (void)v;
    if (is_cont_handler(p)) return VM_PROP_STORE;
    if (!c) return VM_OK;
    if (strcmp(p, "attribute") == 0) { snprintf(c->attr, sizeof c->attr, "%s", val_text(val, b, sizeof b)); return VM_OK; }
    if (strcmp(p, "visible") == 0) { c->hidden = n == 0; if (c->gfx) trinket_set_hidden(&c->gfx->a.t, c->hidden); return VM_OK; }
    if (strcmp(p, "z") == 0) { c->z = n; if (c->gfx) trinket_set_z(&c->gfx->a.t, n); return VM_OK; }
    if (strcmp(p, "touchy") == 0) { c->touchy = n != 0; return VM_OK; }
    if (strcmp(p, "enabled") == 0) {
        /* disableAnswers / enableAnswers: the answers in it too */
        c->enabled = n != 0;
        for (int i = 0; i < c->nheld; i++) { if (n) answer_enable(c->held[i]); else answer_disable(c->held[i]); }
        return VM_OK;
    }
    if (strcmp(p, "lockCorrectAnswers") == 0) { c->lock_correct = n; return VM_OK; }
    if (strcmp(p, "rejectIncorrectAnswers") == 0) { c->reject_incorrect = n; return VM_OK; }
    if (strcmp(p, "highlighted") == 0) { c->highlighted = n; return VM_OK; }
    if (strcmp(p, "anchorAnswerAtPoint") == 0) { c->anchor = n; return VM_OK; }
    if (strcmp(p, "answerAnchorPointX") == 0) { c->anchor_x = n; return VM_OK; }
    if (strcmp(p, "answerAnchorPointY") == 0) { c->anchor_y = n; return VM_OK; }
    if (strcmp(p, "doPixelCompare") == 0) { c->pixel_compare = n; return VM_OK; }
    if (strcmp(p, "partFrame") == 0) { if (c->gfx) anim_set_frame(&c->gfx->a, n); return VM_OK; }
    return VM_UNKNOWN;
}

static int attrcont_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    pz_cont *c = o->data;
    (void)argc; (void)argv;
    if (is_cont_handler(p)) return VM_PROP_STORE;
    if (!c) { val_int(out, 0); return VM_OK; }
    if (strcmp(p, "attribute") == 0) { val_auto(out, c->attr); return VM_OK; }
    if (strcmp(p, "answerCount") == 0) { val_int(out, c->nheld); return VM_OK; }
    if (strcmp(p, "enabled") == 0) { val_int(out, c->enabled); return VM_OK; }
    if (strcmp(p, "isFull") == 0) { val_int(out, cont_full(c)); return VM_OK; }
    if (strcmp(p, "isSolved") == 0) { val_int(out, cont_solved(c)); return VM_OK; }
    if (strcmp(p, "lockCorrectAnswers") == 0) { val_int(out, c->lock_correct); return VM_OK; }
    if (strcmp(p, "rejectIncorrectAnswers") == 0) { val_int(out, c->reject_incorrect); return VM_OK; }
    if (strcmp(p, "highlighted") == 0) { val_int(out, c->highlighted); return VM_OK; }
    if (strcmp(p, "answerProperty") == 0) {
        /* attrContainer_GetHeldAttribute: a property of the answer it holds, "" if empty */
        char b[64];
        if (!c->nheld || !c->held[0]->obj) { val_str(out, ""); return VM_OK; }
        {   /* sobGet: the answer's own properties, then those any object has (userData) */
            const char *q = arg_text(argc, argv, 0, b, sizeof b);
            vm_obj *held = c->held[0]->obj;
            if (ganswer_get(v, held, q, 0, NULL, out) != VM_OK && vm_obj_prop(v, held, q, out) != 0) val_str(out, "");
        }
        return VM_OK;
    }
    if (strcmp(p, "visible") == 0) { val_int(out, !c->hidden); return VM_OK; }
    if (strcmp(p, "z") == 0) { val_int(out, c->z); return VM_OK; }
    if (strcmp(p, "x") == 0) { val_int(out, c->box.x0); return VM_OK; }
    if (strcmp(p, "y") == 0) { val_int(out, c->box.y0); return VM_OK; }
    if (strcmp(p, "width") == 0) { val_int(out, c->box.x1 - c->box.x0); return VM_OK; }
    if (strcmp(p, "height") == 0) { val_int(out, c->box.y1 - c->box.y0); return VM_OK; }
    if (strcmp(p, "touchy") == 0) { val_int(out, c->touchy); return VM_OK; }
    return VM_UNKNOWN;
}

static const vm_class c_attrcont = { "RAttributeContainer", attrcont_create, attrcont_destroy, attrcont_play, attrcont_set, attrcont_get, attrcont_copy };

static void cont_rect(pz_cont *c, int argc, const value *argv)  /* x y w h z */
{
    c->box.x0 = arg_int(argc, argv, 0, 0);
    c->box.y0 = arg_int(argc, argv, 1, 0);
    c->box.x1 = c->box.x0 + arg_int(argc, argv, 2, 0);
    c->box.y1 = c->box.y0 + arg_int(argc, argv, 3, 0);
    c->z = arg_int(argc, argv, 4, 0);
}

/* RVerticalContainer x y w h z (its graphic forms are in no script) */
static int vertcont_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    pz_cont *c = cont_new(o);
    (void)v;
    c->kind = CONT_VERTICAL;
    cont_rect(c, argc, argv);
    if (argc < 5) once("RVerticalContainer with a graphic");
    return 0;
}

/* RStackingContainer x y w h z value solvedAnswerCount (its graphic forms are in no script) */
static int stackcont_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    pz_cont *c = cont_new(o);
    (void)v;
    c->kind = CONT_STACKING;
    cont_rect(c, argc, argv);
    c->top = c->box.y1;
    c->value = arg_int(argc, argv, 5, 0);
    c->solved_count = arg_int(argc, argv, 6, -1);
    c->dropped_sound = -1;
    if (argc < 7) once("RStackingContainer with a graphic");
    return 0;
}

/* RGridContainer x y z columns rows cellWidth cellHeight pattern; pattern 0: all cells free, 1: every
 * second cell blocked from the second on, 2: from the first on */
static int gridcont_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    pz_cont *c = cont_new(o);
    int n, pattern = arg_int(argc, argv, 7, 0);
    (void)v;
    c->kind = CONT_GRID;
    c->box.x0 = arg_int(argc, argv, 0, 0);
    c->box.y0 = arg_int(argc, argv, 1, 0);
    c->z = arg_int(argc, argv, 2, 0);
    c->cols = arg_int(argc, argv, 3, 1);
    c->rows = arg_int(argc, argv, 4, 1);
    c->cell_w = arg_int(argc, argv, 5, 1);
    c->cell_h = arg_int(argc, argv, 6, 1);
    if (c->cols < 1) c->cols = 1;
    if (c->rows < 1) c->rows = 1;
    if (c->cell_w < 1) c->cell_w = 1;
    if (c->cell_h < 1) c->cell_h = 1;
    c->box.x1 = c->box.x0 + c->cols * c->cell_w;
    c->box.y1 = c->box.y0 + c->rows * c->cell_h;
    c->fill_color = c->grid_color = -1;
    n = c->cols * c->rows;
    c->cells = malloc((size_t)n + 1);
    for (int i = 0; i < n; i++) c->cells[i] = (pattern == 1 && (i & 1)) || (pattern == 2 && !(i & 1)) ? '*' : ' ';
    c->cells[n] = 0;
    return 0;
}

/* the members RVerticalContainer, RStackingContainer and RGridContainer add to RContainer's */
static int morecont_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    pz_cont *c = o->data;
    char b[256];
    if (c && c->kind != CONT_STACKING) {
        if (strcmp(m, "addAnswerMatch") == 0) {
            if (c->nmatch < PZ_MATCH) c->match[c->nmatch++] = strdup(arg_text(argc, argv, 0, b, sizeof b));
            else once("more answer matches than fit");
            return VM_OK;
        }
        if (strcmp(m, "dumpAnswerMatches") == 0) {
            for (int i = 0; i < c->nmatch; i++) free(c->match[i]);
            c->nmatch = 0;
            return VM_OK;
        }
    }
    if (c && c->kind == CONT_GRID) {
        if (strcmp(m, "addPermanentPiece") == 0) {
            /* "answer" column row (from 1): placed and disabled, not one of the grid's answers */
            pz_answer *a = object_answer(arg_object(argc, argv, 0));
            int col = arg_int(argc, argv, 1, 0) - 1, row = arg_int(argc, argv, 2, 0) - 1;
            if (!a || col < 0 || col >= c->cols || row < 0 || row >= c->rows) return VM_OK;
            grid_put(c, a, col, row);
            answer_disable(a);
            if (c->nperm < PZ_HOLD) c->perm[c->nperm++] = a;
            return VM_OK;
        }
        if (strcmp(m, "clearPermanentPieces") == 0) {
            for (int i = 0; i < c->nperm; i++) {
                int col, row;
                grid_cell_of(c, c->perm[i], &col, &row);
                grid_stamp(c, c->perm[i], col, row, 1);
                answer_enable(c->perm[i]);
            }
            c->nperm = 0;
            return VM_OK;
        }
    }
    return attrcont_play(v, o, m, argc, argv);
}

static int morecont_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    pz_cont *c = o->data;
    int n = (int)val_num(val);
    if (c && c->kind == CONT_VERTICAL) {
        if (strcmp(p, "deltaZ") == 0) { c->delta_z = n; return VM_OK; }
        if (strcmp(p, "slideSound") == 0) { c->slide_sound = n; return VM_OK; }
    }
    if (c && c->kind == CONT_STACKING) {
        if (strcmp(p, "value") == 0) { c->value = n; return VM_OK; }
        if (strcmp(p, "solvedAnswerCount") == 0) { c->solved_count = n; return VM_OK; }
        if (strcmp(p, "droppedSound") == 0) { c->dropped_sound = n; return VM_OK; }
    }
    if (c && c->kind == CONT_GRID) {
        if (strcmp(p, "isGridVisible") == 0) { c->grid_visible = n; if (n) once("RGridContainer drawing its lines"); return VM_OK; }
        if (strcmp(p, "fillColorIndex") == 0) { c->fill_color = n; return VM_OK; }
        if (strcmp(p, "gridColorIndex") == 0) { c->grid_color = n; return VM_OK; }
    }
    return attrcont_set(v, o, p, val);
}

static int morecont_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    pz_cont *c = o->data;
    if (c && c->kind == CONT_VERTICAL) {
        if (strcmp(p, "answerMatchString") == 0) { char s[512]; vert_string(c, s, sizeof s); val_str(out, s); return VM_OK; }
        if (strcmp(p, "deltaZ") == 0) { val_int(out, c->delta_z); return VM_OK; }
        if (strcmp(p, "slideSound") == 0) { val_int(out, c->slide_sound); return VM_OK; }
    }
    if (c && c->kind == CONT_STACKING) {
        if (strcmp(p, "answerValue") == 0) {  /* stack_SumValues */
            int sum = 0;
            for (int i = 0; i < c->nheld; i++) sum += c->held[i]->value;
            val_int(out, sum);
            return VM_OK;
        }
        if (strcmp(p, "value") == 0) { val_int(out, c->value); return VM_OK; }
        if (strcmp(p, "solvedAnswerCount") == 0) { val_int(out, c->solved_count); return VM_OK; }
        if (strcmp(p, "droppedSound") == 0) { val_int(out, c->dropped_sound); return VM_OK; }
    }
    if (c && c->kind == CONT_GRID) {
        int h = strcmp(p, "answerGridCellH") == 0;
        if (h || strcmp(p, "answerGridCellV") == 0) {
            /* the cell (from 1) of an answer in the grid, "" if it is not there */
            pz_answer *a = object_answer(arg_object(argc, argv, 0));
            int col, row;
            if (!a || a->in != c) { val_str(out, ""); return VM_OK; }
            grid_cell_of(c, a, &col, &row);
            val_int(out, (h ? col : row) + 1);
            return VM_OK;
        }
        if (strcmp(p, "answerMatchString") == 0) { val_str(out, c->cells); return VM_OK; }
        if (strcmp(p, "isGridVisible") == 0) { val_int(out, c->grid_visible); return VM_OK; }
        if (strcmp(p, "fillColorIndex") == 0) { val_int(out, c->fill_color); return VM_OK; }
        if (strcmp(p, "gridColorIndex") == 0) { val_int(out, c->grid_color); return VM_OK; }
    }
    return attrcont_get(v, o, p, argc, argv, out);
}

static const vm_class c_vertcont = { "RVerticalContainer", vertcont_create, attrcont_destroy, morecont_play, morecont_set, morecont_get, attrcont_copy };
static const vm_class c_stackcont = { "RStackingContainer", stackcont_create, attrcont_destroy, morecont_play, morecont_set, morecont_get, attrcont_copy };
static const vm_class c_gridcont = { "RGridContainer", gridcont_create, attrcont_destroy, morecont_play, morecont_set, morecont_get, attrcont_copy };

static int puzzle_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    puzzle *pz = calloc(1, sizeof *pz);
    (void)v; (void)argc; (void)argv;
    pz->obj = o;
    pz->scramble = 1;
    o->data = pz;
    registry_add((void **)puzzles, &npuzzles, 16, pz);
    return 0;
}

static void puzzle_destroy(vm *v, vm_obj *o)
{
    puzzle *pz = o->data;
    (void)v;
    if (!pz) return;
    for (int i = 0; i < nanswers; i++) if (answers[i]->pz == pz) answers[i]->pz = NULL;
    registry_remove((void **)puzzles, &npuzzles, pz);
    free(pz);
    o->data = NULL;
}

static int puzzle_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    puzzle *pz = o->data;
    (void)v;
    if (!pz) return VM_OK;
    if (strcmp(m, "addContainer") == 0) {
        /* listed, then container_CopyPuzzleOptions */
        pz_cont *c = object_cont(arg_object(argc, argv, 0));
        if (!c) return VM_OK;
        if (pz->ncont < PZ_ITEMS) pz->cont[pz->ncont++] = c;
        c->lock_correct = pz->lock_correct;
        c->reject_incorrect = pz->reject_incorrect;
        return VM_OK;
    }
    if (strcmp(m, "addAnswer") == 0) {
        /* listed, then puzzle_LinkAnswer: its drop, flyover and pick-up links lead here */
        pz_answer *a = object_answer(arg_object(argc, argv, 0));
        if (!a) return VM_OK;
        if (pz->nans < PZ_ITEMS) pz->ans[pz->nans++] = a;
        a->pz = pz;
        return VM_OK;
    }
    if (strcmp(m, "addAnswerToContainer") == 0) {
        pz_answer *a = object_answer(arg_object(argc, argv, 0));
        pz_cont *c = object_cont(arg_object(argc, argv, 1));
        if (a && c) puzzle_put(pz, a, c);
        return VM_OK;
    }
    if (strcmp(m, "addSolvedContainerList") == 0) {
        /* the names up to the first empty one; a list is kept only if it has a container */
        char b[64];
        int l = pz->nsolved;
        if (l >= PZ_LISTS) { once("more solved container lists than fit"); return VM_OK; }
        pz->solved[l].n = 0;
        for (int k = 0; k < argc && val_text(&argv[k], b, sizeof b)[0]; k++) {
            pz_cont *c = object_cont(arg_object(argc, argv, k));
            if (c && pz->solved[l].n < 24) pz->solved[l].c[pz->solved[l].n++] = c;
        }
        if (!pz->solved[l].n) return VM_OK;
        /* the scripts add the list again with each new puzzle and never clear them: one copy will do */
        for (int i = 0; i < l; i++)
            if (pz->solved[i].n == pz->solved[l].n && memcmp(pz->solved[i].c, pz->solved[l].c, (size_t)pz->solved[l].n * sizeof pz->solved[l].c[0]) == 0) return VM_OK;
        pz->nsolved++;
        return VM_OK;
    }
    if (strcmp(m, "clearSolvedContainerList") == 0) { pz->nsolved = 0; return VM_OK; }
    if (strcmp(m, "removeAnswer") == 0) {
        /* puzzle_RemoveAndDeleteAnswer: unlisted, out of its container, unlinked */
        pz_answer *a = object_answer(arg_object(argc, argv, 0));
        if (!a) return VM_OK;
        puzzle_forget_answer(pz, a);
        if (a->in) { cont_remove_answer(a->in, a); answer_set_container(a, NULL); }
        if (a->pz == pz) a->pz = NULL;
        return VM_OK;
    }
    if (strcmp(m, "removeAnswerFromContainer") == 0) {
        pz_answer *a = object_answer(arg_object(argc, argv, 0));
        pz_cont *c = object_cont(arg_object(argc, argv, 1));
        if (a && c && a->in == c) { cont_remove_if_holding(a, c); answer_return_home(a); }
        return VM_OK;
    }
    if (strcmp(m, "removeContainer") == 0) {
        pz_cont *c = object_cont(arg_object(argc, argv, 0));
        for (int k = 0; c && k < pz->ncont; k++)
            if (pz->cont[k] == c) { memmove(&pz->cont[k], &pz->cont[k + 1], (size_t)(pz->ncont - k - 1) * sizeof *pz->cont); pz->ncont--; break; }
        return VM_OK;
    }
    if (strcmp(m, "reset") == 0) {
        /* puzzle_ResetAnswer_cb: each answer in a container comes out and goes home */
        for (int i = 0; i < pz->nans; i++) {
            pz_answer *a = pz->ans[i];
            if (!a->in) continue;
            cont_remove_answer(a->in, a);
            answer_set_container(a, NULL);
            answer_return_home(a);
        }
        return VM_OK;
    }
    if (strcmp(m, "anchorAnswers") == 0) { for (int i = 0; i < pz->nans; i++) answer_disable(pz->ans[i]); return VM_OK; }
    if (strcmp(m, "unanchorAnswers") == 0) { for (int i = 0; i < pz->nans; i++) answer_enable(pz->ans[i]); return VM_OK; }
    /* start deals out a random dataset of the puzzle's own. Only setAnswer, setContainer, setPuzzleGraphic and
     * setPuzzleText make those, and no script calls them: for WMA, the one script with start, it does nothing */
    if (strcmp(m, "start") == 0) return VM_OK;
    if (strcmp(m, "shiftAnswers") == 0 || strcmp(m, "shiftContainers") == 0 ||
        strcmp(m, "setAnswer") == 0 || strcmp(m, "setContainer") == 0 || strcmp(m, "setPuzzleGraphic") == 0 ||
        strcmp(m, "setPuzzleText") == 0 || strcmp(m, "setPuzzleTextFont") == 0) {
        char msg[48];
        snprintf(msg, sizeof msg, "RPuzzle.%s", m);
        once(msg);
        return VM_OK;
    }
    return VM_UNKNOWN;
}

static int puzzle_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    puzzle *pz = o->data;
    int n = (int)val_num(val);
    (void)v;
    if (strcmp(p, "puzzleSolved") == 0 || strcmp(p, "puzzleWrong") == 0 || strcmp(p, "containersFull") == 0 ||
        strcmp(p, "answersUsed") == 0 || is_handler(p))
        return VM_PROP_STORE;
    if (!pz) return VM_OK;
    if (strcmp(p, "answerHomeType") == 0) { pz->home_type = n; return VM_OK; }
    if (strcmp(p, "lockCorrectAnswers") == 0) { pz->lock_correct = n; return VM_OK; }
    if (strcmp(p, "rejectIncorrectAnswers") == 0) { pz->reject_incorrect = n; return VM_OK; }
    if (strcmp(p, "processFlyovers") == 0) { pz->flyovers = n; return VM_OK; }
    if (strcmp(p, "scrambleAnswers") == 0) { pz->scramble = n; return VM_OK; }
    if (strcmp(p, "puzzleTextColorIndex") == 0) return VM_PROP_STORE;
    return VM_UNKNOWN;
}

static int puzzle_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    puzzle *pz = o->data;
    (void)v; (void)argc; (void)argv;
    if (strcmp(p, "puzzleSolved") == 0 || strcmp(p, "puzzleWrong") == 0 || strcmp(p, "containersFull") == 0 ||
        strcmp(p, "answersUsed") == 0 || strcmp(p, "puzzleTextColorIndex") == 0 || is_handler(p))
        return VM_PROP_STORE;
    if (!pz) { val_int(out, 0); return VM_OK; }
    if (strcmp(p, "isSolved") == 0) { val_int(out, puzzle_solved(pz)); return VM_OK; }
    if (strcmp(p, "areContainersFull") == 0) { val_int(out, puzzle_all_full(pz)); return VM_OK; }
    if (strcmp(p, "areAnswersUsed") == 0) { val_int(out, puzzle_all_used(pz)); return VM_OK; }
    if (strcmp(p, "answerHomeType") == 0) { val_int(out, pz->home_type); return VM_OK; }
    if (strcmp(p, "lockCorrectAnswers") == 0) { val_int(out, pz->lock_correct); return VM_OK; }
    if (strcmp(p, "rejectIncorrectAnswers") == 0) { val_int(out, pz->reject_incorrect); return VM_OK; }
    if (strcmp(p, "processFlyovers") == 0) { val_int(out, pz->flyovers); return VM_OK; }
    if (strcmp(p, "scrambleAnswers") == 0) { val_int(out, pz->scramble); return VM_OK; }
    return VM_UNKNOWN;
}

static const vm_class c_puzzle = { "RPuzzle", puzzle_create, puzzle_destroy, puzzle_play, puzzle_set, puzzle_get, NULL };

/* ---------------------------------------------------------------- RText */

/* The engine draws RText with an NFNT resource (font <id>) or a Windows TrueType font (font "name"
 * style size [colour]), for which STARTUP.MPS names one of the game's own NFNT fonts (COMPRE.RSC 4100-4114,
 * SubstituteFont). One it does not name would come from Windows; the port, which has none of those, takes the
 * NFNT whose ascent + descent is nearest the size: the port's choice, not the engine's. */
#define NFONTS 16
static struct { int id; nfnt f; int ok; } fonts[NFONTS];

static const nfnt *font_get(int id)
{
    size_t size;
    void *data;
    int i;
    for (i = 0; i < NFONTS; i++) if (fonts[i].id == id) return fonts[i].ok ? &fonts[i].f : NULL;
    for (i = 0; i < NFONTS && fonts[i].id; i++) ;
    if (i == NFONTS) return NULL;
    fonts[i].id = id;
    natives_activate_dll("COMPRE.RSC", 1);
    data = load_res("NFNT", id, &size);
    fonts[i].ok = data && nfnt_init(&fonts[i].f, data, size) == 0;
    if (!fonts[i].ok) { free(data); vm_log("natives: NFNT %d not found\n", id); return NULL; }
    return &fonts[i].f;
}

static int font_for_size(int size)
{
    int best = 4100, bd = 1 << 30;
    for (int id = 4100; id <= 4114; id++) {
        const nfnt *f = font_get(id);
        int d;
        if (!f) continue;
        d = f->ascent + f->descent - size;
        if (d < 0) d = -d;
        if (d < bd) { bd = d; best = id; }
    }
    return best;
}

/* SubstituteFont "name" style size id (font_AliasTTToNFNT), kept for the whole game */
static struct { char name[24]; int style, size, id; } font_aliases[24];
static int nfont_aliases;

static void font_alias(const char *name, int style, int size, int id)
{
    int i;
    for (i = 0; i < nfont_aliases; i++)
        if (strcmp(font_aliases[i].name, name) == 0 && font_aliases[i].style == style && font_aliases[i].size == size) break;
    if (i == (int)(sizeof font_aliases / sizeof *font_aliases)) return;
    if (i == nfont_aliases) nfont_aliases++;
    snprintf(font_aliases[i].name, sizeof font_aliases[i].name, "%s", name);
    font_aliases[i].style = style;
    font_aliases[i].size = size;
    font_aliases[i].id = id;
}

/* font_GetTrueType */
static int font_named(const char *name, int style, int size)
{
    char what[48];
    for (int i = 0; i < nfont_aliases; i++)
        if (strcmp(font_aliases[i].name, name) == 0 && font_aliases[i].style == style && font_aliases[i].size == size)
            return font_aliases[i].id;
    snprintf(what, sizeof what, "font %.20s style %d size %d", name, style, size);
    once(what);
    return font_for_size(size);
}

static int cmd_substitute_font(vm *v, int argc, const value *argv, value *result)
{
    char b[24];
    (void)v;
    if (argc == 4) font_alias(arg_text(argc, argv, 0, b, sizeof b), arg_int(argc, argv, 1, 0), arg_int(argc, argv, 2, 0), arg_int(argc, argv, 3, 0));
    else once("SubstituteFont's other forms");  /* STARTUP.MPS has only this one */
    val_int(result, 0);
    return 0;
}

struct rtext {
    trinket t;
    vm_obj *obj;
    char *text;
    int font, color, px, py, center, wrap, boxed;  /* boxed: the x y w h form, words wrapped in the box */
};

/* the lines of the text: in a box, words wrapped at its width (text_SkipToChar/text_SkipChar on ' ') */
static int rtext_lines(const rtext *r, const nfnt *f, const char **start, int *len, int max)
{
    const char *s = r->text ? r->text : "";
    int n = 0, width = r->t.box.x1 - r->t.box.x0;
    while (*s && n < max) {
        const char *e = s, *best = NULL;
        while (*e && *e != '\r' && *e != '\n') {
            const char *w = e;
            while (*w == ' ') w++;
            while (*w && *w != ' ' && *w != '\r' && *w != '\n') w++;
            if (r->boxed && r->wrap && best && nfnt_text_width(f, s, (size_t)(w - s)) > width) break;
            best = e = w;
        }
        if (!best) best = e;
        start[n] = s;
        len[n++] = (int)(best - s);
        s = best;
        while (*s == ' ') s++;
        if (*s == '\r') s++;
        if (*s == '\n') s++;
    }
    return n;
}

static void rtext_update_box(rtext *r)
{
    const nfnt *f = font_get(r->font);
    const char *st[32];
    int ln[32], n, w = 0, h;
    rect b;
    if (r->boxed || !f) { scene_invalidate(&SC, &r->t.box); return; }
    n = rtext_lines(r, f, st, ln, 32);
    for (int i = 0; i < n; i++) { int lw = nfnt_text_width(f, st[i], (size_t)ln[i]); if (lw > w) w = lw; }
    h = n * (f->ascent + f->descent + f->leading);
    /* RText::updateBox: the text's bounds put at the point, or centred on it */
    b.x0 = r->center ? r->px - w / 2 : r->px;
    b.y0 = r->center ? r->py - h / 2 : r->py;
    b.x1 = b.x0 + w;
    b.y1 = b.y0 + h;
    trinket_set_box(&r->t, &b);
}

static void rtext_paint(trinket *t, uint8_t *fb, const rect *clip, int dx, int dy)
{
    rtext *r = (rtext *)t;
    const nfnt *f = font_get(r->font);
    const char *st[32];
    int ln[32], n, lh, base;
    rect c = *clip;
    if (!f) return;
    n = rtext_lines(r, f, st, ln, 32);
    lh = f->ascent + f->descent + f->leading;
    /* RText::text_Draw: at a point, the first baseline is the ascent below the top; in a box the text is
     * centred in the height, one line by its ascent and descent, wrapped lines by whole line heights */
    base = t->box.y0 + f->ascent;
    if (r->boxed) {
        int h = t->box.y1 - t->box.y0;
        if (!r->wrap) base = t->box.y0 + (h - f->descent + f->ascent) / 2;
        else base = t->box.y0 + h / 2 - lh * ((n - 1) / 2) - (n % 2 == 0 ? lh / 2 : 0);
    }
    for (int i = 0; i < n; i++) {
        int w = nfnt_text_width(f, st[i], (size_t)ln[i]);
        int x = r->center ? (t->box.x0 + t->box.x1 - w) / 2 : t->box.x0;
        nfnt_draw(f, fb, &c, x - dx, base - dy + i * lh, st[i], (size_t)ln[i], (uint8_t)r->color);
    }
}

static const trinket_class rtext_class = { rtext_paint, NULL, NULL, NULL, NULL };

static void rtext_set_text(rtext *r, const char *s)
{
    free(r->text);
    r->text = strdup(s);
    rtext_update_box(r);
}

/* RText "text" colour x y [center], or RText "text" colour x y w h [wrap] (RText::factory). The box form
 * is centred unless the script says otherwise. Both start at z 0. */
static int rtext_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    rtext *r = calloc(1, sizeof *r);
    char b[256];
    (void)v;
    r->t.cls = &rtext_class;
    r->t.name = "RText";
    r->t.visible = 1;
    r->obj = o;
    r->font = 4100;
    r->color = arg_int(argc, argv, 1, 0);
    r->px = arg_int(argc, argv, 2, 0);
    r->py = arg_int(argc, argv, 3, 0);
    if (argc >= 6) {
        r->boxed = r->center = 1;
        r->wrap = arg_int(argc, argv, 6, 0) != 0;
        r->t.box.x0 = r->px;
        r->t.box.y0 = r->py;
        r->t.box.x1 = r->px + arg_int(argc, argv, 4, 0);
        r->t.box.y1 = r->py + arg_int(argc, argv, 5, 0);
    } else {
        r->center = arg_int(argc, argv, 4, 0) != 0;
    }
    scene_add(&SC, &r->t);
    o->data = r;
    rtext_set_text(r, arg_text(argc, argv, 0, b, sizeof b));
    return 0;
}

static int rtext_copy(vm *v, vm_obj *o, const vm_obj *src)
{
    const rtext *s = src->data;
    rtext *r;
    (void)v;
    if (!s) return -1;
    r = malloc(sizeof *r);
    *r = *s;
    r->obj = o;
    r->t.scene = NULL;
    r->t.next = NULL;
    r->text = strdup(s->text ? s->text : "");
    scene_add(&SC, &r->t);
    o->data = r;
    return 0;
}

static void rtext_destroy(vm *v, vm_obj *o)
{
    rtext *r = o->data;
    (void)v;
    if (!r) return;
    multi_forget(o);
    if (r->t.scene) scene_remove(r->t.scene, &r->t);
    free(r->text);
    free(r);
    o->data = NULL;
}

static int rtext_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    rtext *r = o->data;
    char b[256];
    if (r && strcmp(p, "cursor") == 0 && val_num(val) != 0) r->t.cursor = r->t.grab = (int)val_num(val);
    if (is_handler(p) || strcmp(p, "cursor") == 0 || strcmp(p, "movable") == 0) return VM_PROP_STORE;
    if (!r) return VM_OK;
    if (strcmp(p, "text") == 0) { rtext_set_text(r, val_text(val, b, sizeof b)); return VM_OK; }
    if (strcmp(p, "colorIndex") == 0) { r->color = (int)val_num(val); scene_invalidate(&SC, &r->t.box); return VM_OK; }
    if (strcmp(p, "center") == 0) { r->center = val_num(val) != 0; rtext_update_box(r); return VM_OK; }
    if (strcmp(p, "wrap") == 0) { r->wrap = val_num(val) != 0; rtext_update_box(r); return VM_OK; }
    if (strcmp(p, "pointX") == 0 || strcmp(p, "x") == 0) { r->px = (int)val_num(val); rtext_update_box(r); return VM_OK; }
    if (strcmp(p, "pointY") == 0 || strcmp(p, "y") == 0) { r->py = (int)val_num(val); rtext_update_box(r); return VM_OK; }
    if (strcmp(p, "font") == 0) {
        /* RText::set_font: id | id colour | "name" style size | "name" style size colour (the setter's own
         * parameter is the last word, and nextArg gives the ones before it) */
        const value *ex;
        int n = vm_set_extra(v, &ex);
        if (n == 0) r->font = (int)val_num(val);
        else if (n == 1) { r->font = (int)val_num(val); r->color = (int)val_num(&ex[0]); }
        else {
            if (n > 2) r->color = (int)val_num(&ex[2]);
            r->font = font_named(val_text(val, b, sizeof b), (int)val_num(&ex[0]), (int)val_num(&ex[1]));
        }
        rtext_update_box(r);
        return VM_OK;
    }
    return trinket_set_common(&r->t, p, val);
}

static int rtext_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    rtext *r = o->data;
    const nfnt *f;
    (void)v; (void)argc; (void)argv;
    if (is_handler(p) || strcmp(p, "cursor") == 0 || strcmp(p, "movable") == 0) return VM_PROP_STORE;
    if (!r) { val_int(out, 0); return VM_OK; }
    f = font_get(r->font);
    if (strcmp(p, "text") == 0) { val_str(out, r->text ? r->text : ""); return VM_OK; }
    if (strcmp(p, "colorIndex") == 0) { val_int(out, r->color); return VM_OK; }
    if (strcmp(p, "center") == 0) { val_int(out, r->center); return VM_OK; }
    if (strcmp(p, "pointX") == 0) { val_int(out, r->px); return VM_OK; }
    if (strcmp(p, "pointY") == 0) { val_int(out, r->py); return VM_OK; }
    if (strcmp(p, "fontAscent") == 0) { val_int(out, f ? f->ascent : 0); return VM_OK; }
    if (strcmp(p, "fontDescent") == 0) { val_int(out, f ? f->descent : 0); return VM_OK; }
    if (strcmp(p, "fontLeading") == 0) { val_int(out, f ? f->leading : 0); return VM_OK; }
    if (strcmp(p, "textWidth") == 0) { val_int(out, r->t.box.x1 - r->t.box.x0); return VM_OK; }
    if (strcmp(p, "textHeight") == 0) { val_int(out, r->t.box.y1 - r->t.box.y0); return VM_OK; }
    return trinket_get_common(&r->t, p, out);
}

static const vm_class c_rtext = { "RText", rtext_create, rtext_destroy, NULL, rtext_set, rtext_get, rtext_copy };

/* ---------------------------------------------------------------- RGraphicTextAnswer */

/* An RGraphicAnswer with text: the text is laid out in the picture's box less the text margins, moved by
 * the text offsets, centred with textIsCentering and wrapped with textWrap. */
static rtext *label_new(const char *s, int z)
{
    rtext *r = calloc(1, sizeof *r);
    r->t.cls = &rtext_class;
    r->t.name = "answer text";
    r->t.visible = 1;
    r->t.z = z;
    r->font = 4100;
    r->boxed = 1;
    r->text = strdup(s);
    scene_add(&SC, &r->t);
    return r;
}

#define SWAP(t, x, y) do { t q_ = (x); (x) = (y); (y) = q_; } while (0)
/* change the two halves of a double answer over: the code for one picture and text then serves both */
static void label_swap(pz_answer *a)
{
    SWAP(ranim *, a->gfx, a->b.gfx);
    SWAP(rtext *, a->label, a->b.label);
    SWAP(int, a->graphic_id, a->b.graphic_id);
    SWAP(int, a->tm_l, a->b.tm_l); SWAP(int, a->tm_t, a->b.tm_t);
    SWAP(int, a->tm_r, a->b.tm_r); SWAP(int, a->tm_b, a->b.tm_b);
    SWAP(int, a->toff_x, a->b.toff_x); SWAP(int, a->toff_y, a->b.toff_y);
    SWAP(int, a->tcenter, a->b.tcenter); SWAP(int, a->twrap, a->b.twrap);
}

static void label_sync_one(pz_answer *a)
{
    rtext *r = a->label;
    rect b;
    if (!r) return;
    b = a->is_double && a->gfx ? a->gfx->a.t.box : answer_box(a);
    b.x0 += a->tm_l + a->toff_x;
    b.y0 += a->tm_t + a->toff_y;
    b.x1 += -a->tm_r + a->toff_x;
    b.y1 += -a->tm_b + a->toff_y;
    if (b.x1 < b.x0) b.x1 = b.x0;
    if (b.y1 < b.y0) b.y1 = b.y0;
    r->center = a->tcenter;
    r->wrap = a->twrap;
    if (r->t.z != a->z) trinket_set_z(&r->t, a->z);
    trinket_set_hidden(&r->t, a->hidden);
    scene_invalidate(&SC, &r->t.box);
    trinket_set_box(&r->t, &b);
}

/* a new picture goes in front of what has the same z: put the text back over it */
static void label_raise(pz_answer *a)
{
    rtext *l[2];
    l[0] = a->label;
    l[1] = a->b.label;
    for (int i = 0; i < 2; i++) if (l[i] && l[i]->t.scene) { scene_remove(&SC, &l[i]->t); scene_add(&SC, &l[i]->t); }
}

static void label_sync(pz_answer *a)
{
    label_sync_one(a);
    if (a->is_double) { label_swap(a); label_sync_one(a); label_swap(a); }
}

static void label_free(pz_answer *a)
{
    if (a->b.label) { rtext *r = a->b.label; if (r->t.scene) scene_remove(r->t.scene, &r->t); free(r->text); free(r); a->b.label = NULL; }
    if (!a->label) return;
    if (a->label->t.scene) scene_remove(a->label->t.scene, &a->label->t);
    free(a->label->text);
    free(a->label);
    a->label = NULL;
}

static void label_copy(pz_answer *a, const pz_answer *s)
{
    if (!s->label) return;
    a->label = label_new(s->label->text ? s->label->text : "", s->z);
    a->label->font = s->label->font;
    a->label->color = s->label->color;
    if (s->b.label) {
        a->b.label = label_new(s->b.label->text ? s->b.label->text : "", s->z);
        a->b.label->font = s->b.label->font;
        a->b.label->color = s->b.label->color;
    }
    label_sync(a);
}

/* RGraphicTextAnswer x y z graphicID text attribute value (RGraphicTextAnswer::factory) */
static int gtanswer_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    value args[6] = { { VAL_NONE, 0, 0, NULL, NULL } };
    char b[256];
    pz_answer *a;
    int n = argc < 7 ? argc : 7, k = 0;
    /* the RGraphicAnswer words without the text */
    for (int i = 0; i < n && k < 6; i++) if (i != 4) args[k++] = argv[i];
    if (ganswer_create(v, o, k, args) != 0) return -1;
    a = o->data;
    a->tcenter = 1;  /* RText_2(text, box, 0, 0, wrap 0, z): centred, not wrapped */
    a->label = label_new(arg_text(argc, argv, 4, b, sizeof b), a->z);
    label_sync(a);
    return 0;
}

static int gtanswer_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    pz_answer *a = o->data;
    int n = (int)val_num(val);
    char b[256];
    if (!a || !a->label) return ganswer_set(v, o, p, val);
    if (strcmp(p, "text") == 0) { free(a->label->text); a->label->text = strdup(val_text(val, b, sizeof b)); label_sync(a); return VM_OK; }
    if (strcmp(p, "textColorIndex") == 0) { a->label->color = n; label_sync(a); return VM_OK; }
    if (strcmp(p, "textIsCentering") == 0) { a->tcenter = n != 0; label_sync(a); return VM_OK; }
    if (strcmp(p, "textWrap") == 0) { a->twrap = n != 0; label_sync(a); return VM_OK; }
    if (strcmp(p, "textMarginLeft") == 0) { a->tm_l = n; label_sync(a); return VM_OK; }
    if (strcmp(p, "textMarginTop") == 0) { a->tm_t = n; label_sync(a); return VM_OK; }
    if (strcmp(p, "textMarginRight") == 0) { a->tm_r = n; label_sync(a); return VM_OK; }
    if (strcmp(p, "textMarginBottom") == 0) { a->tm_b = n; label_sync(a); return VM_OK; }
    if (strcmp(p, "textOffsetX") == 0) { a->toff_x = n; label_sync(a); return VM_OK; }
    if (strcmp(p, "textOffsetY") == 0) { a->toff_y = n; label_sync(a); return VM_OK; }
    if (strcmp(p, "font") == 0) {
        /* as RText's font */
        const value *ex;
        char fb[32];
        int nx = vm_set_extra(v, &ex);
        if (nx == 0) a->label->font = n;
        else if (nx == 1) { a->label->font = n; a->label->color = (int)val_num(&ex[0]); }
        else { if (nx >= 3) a->label->color = (int)val_num(&ex[2]); a->label->font = font_named(val_text(val, fb, sizeof fb), (int)val_num(&ex[0]), (int)val_num(&ex[1])); }
        label_sync(a);
        return VM_OK;
    }
    return ganswer_set(v, o, p, val);
}

static int gtanswer_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    pz_answer *a = o->data;
    if (!a || !a->label) return ganswer_get(v, o, p, argc, argv, out);
    if (strcmp(p, "text") == 0) { val_str(out, a->label->text ? a->label->text : ""); return VM_OK; }
    if (strcmp(p, "textColorIndex") == 0) { val_int(out, a->label->color); return VM_OK; }
    if (strcmp(p, "textIsCentering") == 0) { val_int(out, a->tcenter); return VM_OK; }
    if (strcmp(p, "textWrap") == 0) { val_int(out, a->twrap); return VM_OK; }
    if (strcmp(p, "textMarginLeft") == 0) { val_int(out, a->tm_l); return VM_OK; }
    if (strcmp(p, "textMarginTop") == 0) { val_int(out, a->tm_t); return VM_OK; }
    if (strcmp(p, "textMarginRight") == 0) { val_int(out, a->tm_r); return VM_OK; }
    if (strcmp(p, "textMarginBottom") == 0) { val_int(out, a->tm_b); return VM_OK; }
    if (strcmp(p, "textOffsetX") == 0) { val_int(out, a->toff_x); return VM_OK; }
    if (strcmp(p, "textOffsetY") == 0) { val_int(out, a->toff_y); return VM_OK; }
    return ganswer_get(v, o, p, argc, argv, out);
}

static const vm_class c_gtanswer = { "RGraphicTextAnswer", gtanswer_create, ganswer_destroy, ganswer_play, gtanswer_set, gtanswer_get, ganswer_copy };

/* RDoubleGraphicTextAnswer x1 y1 graphic1ID text1 x2 y2 graphic2ID text2 z attribute value
 * (RDoubleGraphicTextAnswer::factory): one answer of two pictures, each with a text; its home is the
 * smaller x and the smaller y */
static int dgtanswer_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    pz_answer *a = answer_new(o);
    char b[256];
    (void)v;
    a->is_double = 1;
    a->x1 = arg_int(argc, argv, 0, 0);
    a->y1 = arg_int(argc, argv, 1, 0);
    a->b.x = arg_int(argc, argv, 4, 0);
    a->b.y = arg_int(argc, argv, 5, 0);
    a->home_x = a->x = a->x1 < a->b.x ? a->x1 : a->b.x;
    a->home_y = a->y = a->y1 < a->b.y ? a->y1 : a->b.y;
    a->home_z = a->z = arg_int(argc, argv, 8, 0);
    snprintf(a->attr, sizeof a->attr, "%s", arg_text(argc, argv, 9, b, sizeof b));
    a->value = arg_int(argc, argv, 10, 0);
    a->tcenter = a->b.tcenter = 1;
    answer_load_graphic(a, arg_int(argc, argv, 2, 0));
    answer_load_graphic2(a, arg_int(argc, argv, 6, 0));
    a->label = label_new(arg_text(argc, argv, 3, b, sizeof b), a->z);
    a->b.label = label_new(arg_text(argc, argv, 7, b, sizeof b), a->z);
    label_sync(a);
    return 0;
}

/* text1Wrap -> textWrap of half 1, graphic2FrameNumber -> graphicFrameNumber of half 2; 0: neither */
static int double_part(const char *p, char *out, size_t n)
{
    static const char *const stem[] = { "text", "graphic" };
    for (int i = 0; i < 2; i++) {
        size_t k = strlen(stem[i]);
        if (strncmp(p, stem[i], k) == 0 && (p[k] == '1' || p[k] == '2')) {
            snprintf(out, n, "%s%s", stem[i], p + k + 1);
            return p[k] - '0';
        }
    }
    return 0;
}

static int dgtanswer_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    pz_answer *a = o->data;
    char q[48];
    int part = double_part(p, q, sizeof q), r;
    if (!a) return VM_OK;
    if (strcmp(p, "graphic1ID") == 0) { answer_load_graphic(a, (int)val_num(val)); label_sync(a); return VM_OK; }
    if (strcmp(p, "graphic2ID") == 0) { answer_load_graphic2(a, (int)val_num(val)); label_sync(a); return VM_OK; }
    if (part == 1) return gtanswer_set(v, o, q, val);
    /* the font and the colour are for both */
    if (part == 0) {
        r = gtanswer_set(v, o, p, val);
        if (r != VM_OK || (strcmp(p, "font") != 0 && strcmp(p, "textColorIndex") != 0)) return r;
    }
    label_swap(a);
    r = gtanswer_set(v, o, part ? q : p, val);
    label_swap(a);
    return r;
}

static int dgtanswer_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    pz_answer *a = o->data;
    char q[48];
    int part = double_part(p, q, sizeof q), r;
    if (!a || part != 2) return gtanswer_get(v, o, part ? q : p, argc, argv, out);
    label_swap(a);
    r = gtanswer_get(v, o, q, argc, argv, out);
    label_swap(a);
    return r;
}

static int dgtanswer_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    pz_answer *a = o->data;
    if (a && strcmp(m, "playAnimations") == 0) {
        if (a->gfx) ranim_play(a->gfx, -1);
        if (a->b.gfx) ranim_play(a->b.gfx, -1);
        return VM_OK;
    }
    if (a && strcmp(m, "stopAnimations") == 0) {
        if (a->gfx) anim_pause(&a->gfx->a);
        if (a->b.gfx) anim_pause(&a->b.gfx->a);
        return VM_OK;
    }
    return ganswer_play(v, o, m, argc, argv);
}

static const vm_class c_dgtanswer = { "RDoubleGraphicTextAnswer", dgtanswer_create, ganswer_destroy, dgtanswer_play, dgtanswer_set, dgtanswer_get, ganswer_copy };

static int cmd_answer_sound(vm *v, int argc, const value *argv, value *result, int *which)
{
    (void)v;
    *which = arg_int(argc, argv, 0, 0);
    val_int(result, 0);
    return 0;
}
static int cmd_go_home_sound(vm *v, int argc, const value *argv, value *r) { return cmd_answer_sound(v, argc, argv, r, &answer_g_go_home); }
static int cmd_pick_up_sound(vm *v, int argc, const value *argv, value *r) { return cmd_answer_sound(v, argc, argv, r, &answer_g_pick_up); }
static int cmd_snap_sound(vm *v, int argc, const value *argv, value *r) { return cmd_answer_sound(v, argc, argv, r, &answer_g_snap); }

static pz_answer *answer_at(const trinket *t)
{
    for (int i = 0; t && i < nanswers; i++) {
        if (answers[i]->gfx && &answers[i]->gfx->a.t == t) return answers[i];
        if (answers[i]->b.gfx && &answers[i]->b.gfx->a.t == t) return answers[i];
    }
    return NULL;
}

/* ---------------------------------------------------------------- movies: RSmackerMovie
 * While one plays, the engine takes the window's own task off its list and stops the window's clock
 * (play_start), so nothing else in the scene moves, draws or gets the mouse; play_stop starts the clock
 * where it was, brings back the scene's palette and redraws everything. As long as a movie object
 * exists, the sounds that were playing are paused (constructor, destructor). */

struct rmovie {
    movie *m;           /* NULL: no such file */
    vm_obj *obj;        /* the script's object: gets finished and mouseDown */
    action *act;        /* or the MovieAction */
    int x, y, set_palette;
    int on;             /* started and not over */
    int fresh, fresh_pal;  /* a picture, a palette not shown yet */
    int held;           /* hidden and still while the quit dialog is up (startCollecting) */
    rmovie *next;
};

static rmovie *movies;
static void music_started(void);
static plat_rgb scene_pal[256];
static int scene_pal_due;

static rmovie *movie_on(void)
{
    for (rmovie *r = movies; r; r = r->next) if (r->on && !r->held) return r;
    return NULL;
}

static rmovie *rmovie_new(const char *name, int x, int y, int set_palette, vm_obj *obj, action *act)
{
    rmovie *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->x = x;
    r->y = y;
    r->set_palette = set_palette;
    r->obj = obj;
    r->act = act;
    r->m = movie_open(name);
    if (r->m) vm_log("movie %s: %d pictures\n", name, movie_frames(r->m));
    else vm_log("natives: no movie %s\n", name);
    if (!movies) mixer_pause_all(1);
    r->next = movies;
    movies = r;
    return r;
}

static int rmovie_start(rmovie *r)
{
    if (!r->m || r->on) return 0;
    r->on = 1;
    movie_play(r->m);
    return 1;
}

/* play_stop without its event */
static void rmovie_over(rmovie *r)
{
    static const rect all = { 0, 0, CF5_SCREEN_W, CF5_SCREEN_H };
    if (!r->on) return;
    r->on = 0;
    scene_pal_due = 1;
    scene_invalidate_screen(&SC, &all);
}

/* The quit dialog over a movie: the movie waits unseen, and a picture of its own (4041, with its palette) lies
 * behind the dialog. */
#define QUIT_BACKDROP 4041
static struct { rmovie *movie; plat_rgb pal[256]; int black; } quit_hold;

static int load_scene_palette(int id)
{
    size_t size;
    void *raw = load_res("RRGB", id, &size);
    if (!raw) return 0;
    rrgb_to_palette(raw, size, scene_pal);
    palette_to_screen(scene_pal, 256);
    scene_pal_due = 1;  /* natives_render sets it, with the picture it belongs to */
    free(raw);
    return 1;
}

static int quit_hold_movie(void)
{
    static const rect all = { 0, 0, CF5_SCREEN_W, CF5_SCREEN_H };
    rmovie *r = movie_on();
    if (!r) return 0;
    movie_pause(r->m, 1);
    r->held = 1;
    quit_hold.movie = r;
    memcpy(quit_hold.pal, scene_pal, sizeof scene_pal);
    quit_hold.black = SC.black;
    SC.black = 0;
    load_scene_palette(QUIT_BACKDROP);
    scene_invalidate_screen(&SC, &all);
    return 1;
}

static void quit_release_movie(void)  /* "no", or the movie is gone */
{
    static const rect all = { 0, 0, CF5_SCREEN_W, CF5_SCREEN_H };
    rmovie *r = quit_hold.movie;
    if (!r) return;
    quit_hold.movie = NULL;
    r->held = 0;
    memcpy(scene_pal, quit_hold.pal, sizeof scene_pal);
    scene_pal_due = 1;
    SC.black = quit_hold.black;
    scene_invalidate_screen(&SC, &all);
    if (!r->on || !r->m) return;
    memset(plat_framebuffer(), 0, CF5_SCREEN_W * CF5_SCREEN_H);
    if (!r->set_palette) plat_set_palette(0, 256, scene_pal);
    r->fresh = r->fresh_pal = movie_frame(r->m) >= 0;  /* the last picture again */
    movie_pause(r->m, 0);
}

static void rmovie_free(rmovie *r)
{
    rmovie **pp = &movies;
    if (!r) return;
    if (quit_hold.movie == r) quit_release_movie();
    rmovie_over(r);
    while (*pp && *pp != r) pp = &(*pp)->next;
    if (*pp) *pp = r->next;
    movie_close(r->m);
    free(r);
    if (!movies) { mixer_pause_all(0); music_started(); }
}

static void rmovie_pause(rmovie *r, int pause) { if (r->on) movie_pause(r->m, pause); }

static void rmovie_update(rmovie *r, uint32_t real_ms)
{
    int f = movie_update(r->m, real_ms);
    if (f & MOVIE_PICTURE) r->fresh = 1;
    if (f & MOVIE_PALETTE) r->fresh_pal = 1;
    if (!(f & MOVIE_END)) return;
    if (r->act) {
        /* movieAction_HaltAndFinish */
        action *a = r->act;
        a->movie = NULL;
        rmovie_free(r);
        depth = 0;
        action_finished(a);
    } else {
        rmovie_over(r);
        fire(r->obj, "finished");
    }
}

/* RSmackerMovie "name.smk" x y [buffer [its palette 1 [collect]]] (factory; no script collects) */
static int rmovie_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    char b[48];
    (void)v;
    o->data = rmovie_new(arg_text(argc, argv, 0, b, sizeof b), arg_int(argc, argv, 1, 0), arg_int(argc, argv, 2, 0),
                         arg_int(argc, argv, 4, 1) != 0, o, NULL);
    return o->data ? 0 : -1;
}

static void rmovie_destroy(vm *v, vm_obj *o) { (void)v; rmovie_free(o->data); o->data = NULL; }

static int rmovie_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    rmovie *r = o->data;
    (void)v; (void)argc; (void)argv;
    if (!r) return VM_OK;
    if (strcmp(m, "start") == 0) { rmovie_start(r); return VM_OK; }
    if (strcmp(m, "stop") == 0 || strcmp(m, "release") == 0) {
        int was = r->on;
        rmovie_over(r);
        if (r->m) movie_pause(r->m, 1);
        if (*m == 'r') { movie_close(r->m); r->m = NULL; }
        if (was) fire(o, "finished");
        return VM_OK;
    }
    return VM_UNKNOWN;
}

static int rmovie_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    rmovie *r = o->data;
    (void)v;
    if (is_handler(p)) return VM_PROP_STORE;
    if (r && strcmp(p, "x") == 0) { r->x = (int)val_num(val); return VM_OK; }
    if (r && strcmp(p, "y") == 0) { r->y = (int)val_num(val); return VM_OK; }
    return VM_UNKNOWN;
}

static int rmovie_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    const rmovie *r = o->data;
    (void)v; (void)argc; (void)argv;
    if (is_handler(p)) return VM_PROP_STORE;
    if (!r) return VM_UNKNOWN;
    if (strcmp(p, "x") == 0) { val_int(out, r->x); return VM_OK; }
    if (strcmp(p, "y") == 0) { val_int(out, r->y); return VM_OK; }
    if (strcmp(p, "width") == 0) { val_int(out, r->m ? movie_width(r->m) : 0); return VM_OK; }
    if (strcmp(p, "height") == 0) { val_int(out, r->m ? movie_height(r->m) : 0); return VM_OK; }
    if (strcmp(p, "frames") == 0) { val_int(out, r->m ? movie_frames(r->m) : 0); return VM_OK; }
    return VM_UNKNOWN;
}

static const vm_class c_movie = { "RSmackerMovie", rmovie_create, rmovie_destroy, rmovie_play, rmovie_set, rmovie_get };

int natives_movie_on(void) { return movie_on() != NULL; }

/* What lies under the cursor in the picture: put back before the next one is drawn, so that a cursor over a
 * picture at rest costs nothing. */
static struct { int on; rect r; uint8_t pix[80 * 80]; } under;

static void cursor_lift(uint8_t *fb)
{
    int w = under.r.x1 - under.r.x0;
    if (!under.on) return;
    under.on = 0;
    if (movie_on()) { scene_invalidate_screen(&SC, &under.r); return; }  /* it stays until the movie covers it */
    for (int y = under.r.y0, k = 0; y < under.r.y1; y++, k += w) memcpy(fb + y * CF5_SCREEN_W + under.r.x0, under.pix + k, (size_t)w);
}

void natives_render(uint8_t *fb)
{
    rmovie *r = movie_on();
    cursor_lift(fb);
    if (!r) {
        if (scene_pal_due) { plat_set_palette(0, 256, scene_pal); scene_pal_due = 0; }
        scene_render(&SC, fb);
        return;
    }
    /* until the first picture the last one stays up, as nothing else draws */
    if (r->fresh) {
        int w = movie_width(r->m), h = movie_height(r->m), x = r->x - SC.view_x, y = r->y - SC.view_y;
        int x0 = x < 0 ? 0 : x, x1 = x + w > CF5_SCREEN_W ? CF5_SCREEN_W : x + w;
        const uint8_t *pic = movie_picture(r->m);
        for (int row = 0; row < h && x0 < x1; row++)
            if (y + row >= 0 && y + row < CF5_SCREEN_H)
                memcpy(fb + (y + row) * CF5_SCREEN_W + x0, pic + row * w + (x0 - x), (size_t)(x1 - x0));
        r->fresh = 0;
    }
    if (r->fresh_pal) {
        if (r->set_palette) {
            static plat_rgb pal[256];
            memcpy(pal, movie_palette(r->m), sizeof pal);
            palette_to_screen(pal, 257);
            plat_set_palette(0, 256, pal);
        }
        r->fresh_pal = 0;
    }
}

/* ---------------------------------------------------------------- ports */

static int music_id, music_volume = 100, music_on = 1;
static void music_play(void);

/* scene_EnableMusic: while it is off, the number and volume are still kept */
static void music_enable(int on)
{
    if (on == music_on) return;
    music_on = on;
    if (!music_id) return;
    if (!on) mixer_stop_tag(music_id);
    else if (!mixer_busy(music_id)) music_play();
}

/* scene picture [palette]: the palette is the picture's own number unless given (AOBackground) */
static void set_scene(int id, int pal)
{
    size_t size;
    void *raw;
    if (!load_scene_palette(pal)) vm_log("natives: no RRGB %d for the scene\n", pal);
    raw = load_res("ASEQ", id, &size);
    if (raw) {
        aseq a;
        aseq_cel c;
        if (aseq_parse(&a, raw, size) == 0 && aseq_cel_info(&a, 0, &c) == 0) {
            uint8_t *nb = calloc(1, (size_t)c.width * c.height);
            if (nb && aseq_draw_cel(&a, 0, nb, c.width, c.height, 0, 0, NULL) == 0) {
                free(bg);
                bg = nb;
                SC.bg = bg;
                SC.bg_gen++;
                SC.bg_w = c.width;
                SC.bg_h = c.height;
            } else {
                free(nb);
            }
        }
        free(raw);
    } else {
        vm_log("natives: no background ASEQ %d\n", id);
    }
    {
        rect all = { 0, 0, CF5_SCREEN_W, CF5_SCREEN_H };
        scene_invalidate_screen(&SC, &all);
    }
}

/* every RScenePort object is a handle on the one scene; its events go to each that has a handler */
static vm_obj *scene_ports[8];
static int nscene_ports;
static void fire_ports(const char *event) { for (int i = 0; i < nscene_ports; i++) fire(scene_ports[i], event); }

/* StartTransition and EndTransition, and the scripts' pauseBackgroundMusic and resumeBackgroundMusic: the
 * pauses are counted, music started meanwhile waits too, and a movie keeps it waiting until it is over */
static int music_pauses;
static void music_started(void) { if (music_pauses > 0) mixer_pause_tag(music_id, 1); }
static void music_play(void) { soundbank_play_ex(music_id, music_volume, 1); music_started(); }
static void music_pause(void)
{
    if (music_id) mixer_pause_tag(music_id, 1);
    music_pauses++;
}
static void music_resume(void)
{
    if (music_pauses > 0) music_pauses--;
    if (!music_pauses && music_id && !movies) mixer_pause_tag(music_id, 0);
}

static void invalidate_all(void)
{
    static const rect all = { 0, 0, CF5_SCREEN_W, CF5_SCREEN_H };
    scene_invalidate_screen(&SC, &all);
}

/* EffectsWindow::shake: the view moves about by chance, up to ax and ay at half time and still at both
 * ends. len is in OMSysTickCount's 60ths of a second. A second shake takes the place of the first. */
static struct { int on, len, ax, ay; uint32_t start, rnd; } shake;
static uint32_t real_now;  /* the clock that runs on in movies (timeGetTime) */

static void shake_view(int dx, int dy)
{
    if (SC.view_x == SCENE_VIEW_X + dx && SC.view_y == SCENE_VIEW_Y + dy) return;
    SC.view_x = SCENE_VIEW_X + dx;
    SC.view_y = SCENE_VIEW_Y + dy;
    invalidate_all();
}

static void shake_start(int len, int ax, int ay)
{
    shake.on = 1;
    shake.len = len;
    shake.ax = ax;
    shake.ay = ay;
    shake.start = real_now;
    shake_view(0, 0);
}

static int shake_by(int most, int t)
{
    most = t < shake.len / 2 ? most * t * 2 / shake.len : most * 2 - most * t * 2 / shake.len;
    if (most < 1) return 0;
    shake.rnd = shake.rnd * 1103515245u + 12345u;
    return (int)((shake.rnd >> 8) % (uint32_t)(most * 2)) - most;
}

static void shake_tick(void)  /* EffectsWindow::doShake */
{
    int t = (int)((real_now - shake.start) * 60 / 1000);
    if (!shake.on) return;
    if (t < shake.len) {
        int dx = shake_by(shake.ax, t), dy = shake_by(shake.ay, t);
        if (movies) dx = dy = 0;  /* the port draws a movie straight to the screen */
        shake_view(dx, dy);
        return;
    }
    shake.on = 0;
    shake_view(0, 0);
    fire_ports("effectFinished");
}

/* effects_GoToBlack: at once, as the script goes on to load the next scene */
static void go_black(void)
{
    shake.on = 0;
    shake_view(0, 0);
    SC.black = 1;
    memset(plat_framebuffer(), 0, CF5_SCREEN_W * CF5_SCREEN_H);
    plat_present();
}

/* effects_Finish (displayScreen): the scene is drawn again from the next picture on */
static void display_screen(void)
{
    shake.on = 0;
    shake_view(0, 0);
    SC.black = 0;
    invalidate_all();
}

/* RScenePort addGlobalTimer seconds retry "name" flags: every so many seconds each scene port gets
 * "<name>Event". Disabled when it is due, it looks again every retry seconds. The timers outlive the scenes.
 * flags | 1 is what may disable it: 1 the script, 2 the window losing the focus (never here), 4 the quit dialog. */
#define MAX_GTIMERS 4
static struct { char name[32]; uint32_t period, retry, due; int disabled, flags; } gtimers[MAX_GTIMERS];
static int ngtimers;
static uint32_t gtimer_test_ms;

void natives_test_timers(uint32_t ms) { gtimer_test_ms = ms; }

static void gtimer_add(int seconds, int retry, const char *name, int flags)
{
    if (ngtimers == MAX_GTIMERS) return;
    snprintf(gtimers[ngtimers].name, sizeof gtimers[0].name, "%s", name);
    gtimers[ngtimers].period = gtimer_test_ms ? gtimer_test_ms : (uint32_t)seconds * 1000u;
    gtimers[ngtimers].retry = (uint32_t)retry * 1000u;
    gtimers[ngtimers].due = real_now + gtimers[ngtimers].period;
    gtimers[ngtimers].disabled = 0;
    gtimers[ngtimers++].flags = flags | 1;
}

/* the count may go below 0, as in the original */
static void gtimer_disable(const char *name, int by)
{
    for (int i = 0; i < ngtimers; i++) if (strcmp(gtimers[i].name, name) == 0) { gtimers[i].disabled += by; return; }
}
static void gtimers_disable(int flag, int by)
{
    for (int i = 0; i < ngtimers; i++) if (gtimers[i].flags & flag) gtimers[i].disabled += by;
}

static void gtimers_tick(void)
{
    for (int i = 0; i < ngtimers; i++) {
        char event[40];
        if ((int32_t)(real_now - gtimers[i].due) < 0) continue;
        if (gtimers[i].disabled > 0) { gtimers[i].due += gtimers[i].retry; continue; }
        snprintf(event, sizeof event, "%.31sEvent", gtimers[i].name);
        fire_ports(event);
        gtimers[i].due = real_now + gtimers[i].period;
    }
}

static int cmd_start_transition(vm *v, int argc, const value *argv, value *result)
{
    (void)v; (void)argc; (void)argv;
    music_pause();
    save_request();  /* save_WriteAll */
    mixer_stop_all_but(music_id);
    val_int(result, 0);
    return 0;
}

static int cmd_end_transition(vm *v, int argc, const value *argv, value *result)
{
    (void)v; (void)argc; (void)argv;
    music_resume();
    val_int(result, 0);
    return 0;
}

static int sceneport_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    char b[32];
    (void)v; (void)o;
    if (strcmp(m, "scene") == 0) { int id = arg_int(argc, argv, 0, 0); set_scene(id, arg_int(argc, argv, 1, id)); return VM_OK; }
    if (strcmp(m, "displayScreen") == 0) { display_screen(); return VM_OK; }
    if (strcmp(m, "addGlobalTimer") == 0) {
        gtimer_add(arg_int(argc, argv, 0, 0), arg_int(argc, argv, 1, 0), arg_text(argc, argv, 2, b, sizeof b), arg_int(argc, argv, 3, 0));
        return VM_OK;
    }
    if (strcmp(m, "enableGlobalTimer") == 0) { gtimer_disable(arg_text(argc, argv, 0, b, sizeof b), -1); return VM_OK; }
    if (strcmp(m, "disableGlobalTimer") == 0) { gtimer_disable(arg_text(argc, argv, 0, b, sizeof b), 1); return VM_OK; }
    if (strcmp(m, "pauseBackgroundMusic") == 0) { music_pause(); return VM_OK; }
    if (strcmp(m, "resumeBackgroundMusic") == 0) { music_resume(); return VM_OK; }
    /* startBackgroundMusic [id [volume [fade]]]: with no words, the last music again. Stopping it keeps its
     * number, so setting the same backgroundMusicID does not start it (scene_StartMusic, scene_FadeOutMusic) */
    if (strcmp(m, "startBackgroundMusic") == 0) {
        int id = arg_int(argc, argv, 0, music_id);
        if (id != music_id && music_id) mixer_stop_tag(music_id);
        music_id = id;
        music_volume = arg_int(argc, argv, 1, music_volume);
        if (argc > 2) once("music fade-in");
        if (id && music_on) {
            if (mixer_busy(id)) mixer_set_volume(id, music_volume);
            else music_play();
        }
        return VM_OK;
    }
    if (strcmp(m, "stopBackgroundMusic") == 0) {
        if (argc > 0 && arg_int(argc, argv, 0, 0) > 0) once("music fade-out");
        if (music_id) mixer_stop_tag(music_id);
        return VM_OK;
    }
    if (strcmp(m, "goToBlack") == 0) { go_black(); return VM_OK; }
    if (strcmp(m, "shake") == 0) { shake_start(arg_int(argc, argv, 0, 0), arg_int(argc, argv, 1, 0), arg_int(argc, argv, 2, 0)); return VM_OK; }
    return VM_UNKNOWN;
}

static int sceneport_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    (void)v; (void)o;
    if (strcmp(p, "backgroundMusicVolume") == 0) {
        /* also for the music that is playing (set_backgroundMusicVolume): the scripts start it, then set this */
        music_volume = (int)val_num(val);
        if (music_id) mixer_set_volume(music_id, music_volume);
        return VM_OK;
    }
    if (strcmp(p, "backgroundMusicID") == 0) {
        int id = (int)val_num(val);
        if (id == music_id) return VM_OK;
        if (music_id) mixer_stop_tag(music_id);
        music_id = id;
        if (id && music_on) music_play();
        return VM_OK;
    }
    if (strcmp(p, "isBackgroundMusicEnabled") == 0) { music_enable(val_num(val) != 0); return VM_OK; }
    /* handlers: backgroundClicked, paused, resumed, spacebarPressed, returnPressed, effectFinished,
     * tremorTimerEvent; all RScenePort objects share them (the one scene) */
    return VM_PROP_STORE;
}

static int sceneport_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    (void)v; (void)o; (void)argc; (void)argv;
    if (strcmp(p, "sceneFlag") == 0) { val_int(out, 0); return VM_OK; }
    if (strcmp(p, "isBackgroundMusicEnabled") == 0) { val_int(out, music_on); return VM_OK; }
    return VM_PROP_STORE;
}

static int sceneport_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    (void)v; (void)argc; (void)argv;
    if (nscene_ports < 8) scene_ports[nscene_ports++] = o;
    return 0;
}

static const vm_class c_sceneport = { "RScenePort", sceneport_create, NULL, sceneport_play, sceneport_set, sceneport_get };

/* RWorldPort: kept in VM variables named "world.*", so they outlive scenes */
static void world_name(char *b, size_t n, const char *p, const char *loc) { if (loc) snprintf(b, n, "world.%.56s.%.24s", p, loc); else snprintf(b, n, "world.%.80s", p); }

static const char *current_location(char *buf, size_t n)
{
    const value *x = vm_var_get(V, "world.currentLocation");
    return x ? val_text(x, buf, n) : "";
}

/* The player record (Player in the original, +0x04..+0x63c). It outlives scenes; save.c keeps it.
 * An activity (areas 1-7) keeps its last 20 guesses, from which autoLevel moves the level; the three
 * others with levels (9, 13-15) go up each time autoLevel is played. */
#define AREAS 28
#define GUESSES 20
typedef struct {
    int auto_level;           /* isAutoLevelingEnabled */
    int guess[GUESSES];       /* oldest first: 1 right, 0 wrong */
    int nguess;               /* wsCurrentLevelEntryCount */
    int correct, total;
    int dataset[5];           /* by level, 1-4 */
    int level;
    int visited;
    int color[5];             /* levelColor by level: 1 done, 2 too hard */
} area_record;

static struct player_state { int ready; area_record area[AREAS]; int item[7]; } player;  /* item: the backpack's, 1-6 */

/* the table at 004d05b0 */
static const struct { const char *name; int id; } area_names[] = {
        { "IBA", 1 }, { "IWS1", 2 }, { "IWS2", 3 }, { "WBA", 4 }, { "WWS1", 5 }, { "WWS2", 6 }, { "VBA", 7 },
        { "HUB", 11 }, { "IMA", 13 }, { "WMA", 14 }, { "VMA", 15 },
        { "ICLUE1", 17 }, { "ICLUE2", 18 }, { "ICLUE4", 19 }, { "ICLUE5", 20 },
        { "WCLUE1", 21 }, { "WCLUE2", 22 }, { "WCLUE4", 23 }, { "WCLUE5", 24 },
        { "SIGNIN", 26 }, { "END", 27 },
};
#define AREA_NAMES (sizeof area_names / sizeof *area_names)

/* areaIdFromName: 0 for a name that is not in it */
static int area_id(const char *name)
{
    for (size_t i = 0; i < AREA_NAMES; i++) if (strcmp(area_names[i].name, name) == 0) return area_names[i].id;
    return 0;
}

static const char *area_name(int id)  /* location_NameFromId */
{
    for (size_t i = 0; i < AREA_NAMES; i++) if (area_names[i].id == id) return area_names[i].name;
    return "";
}

static int area_is_workshop(int id) { return id >= 1 && id <= 7; }
static int area_has_level(int id) { return area_is_workshop(id) || id == 9 || (id >= 13 && id <= 15); }

static void player_init(void)  /* worldport_InitPlayerRecord */
{
    if (player.ready) return;
    player.ready = 1;
    for (int i = 0; i < AREAS; i++) player.area[i].level = player.area[i].auto_level = 1;
}

static void player_set_level(int id, int level)
{
    area_record *r = &player.area[id];
    if (!area_has_level(id)) return;
    if (r->level != level && area_is_workshop(id)) { memset(r->guess, 0, sizeof r->guess); r->nguess = 0; }
    r->level = level;
}

static void player_new_game(void)  /* script_play_newGame: levels and datasets stay */
{
    for (int i = 0; i < AREAS; i++) {
        player.area[i].visited = 0;
        memset(player.area[i].guess, 0, sizeof player.area[i].guess);
    }
    memset(player.item, 0, sizeof player.item);
}

/* script_play_backpackAddItem, script_play_backpackRemoveItem: 0 to 99 of each */
static void player_item(int item, int d)
{
    if (item < 1 || item > 6) return;
    if ((d > 0 && player.item[item] < 99) || (d < 0 && player.item[item] > 0)) player.item[item] += d;
}

void natives_give_item(int item, int count) { while (count-- > 0) player_item(item, 1); }

/* "" or no name: the area of currentLocation */
static int area_arg(const char *name)
{
    char loc[48];
    player_init();
    return area_id(name && name[0] ? name : current_location(loc, sizeof loc));
}

static void add_guess(area_record *r, int right)  /* script_play_correctGuess, script_play_incorrectGuess */
{
    r->total++;
    if (right) r->correct++;
    if (r->nguess == GUESSES) {
        /* the original drops the oldest guess but writes the new one one place too far, over its count of
         * right guesses, so the last place keeps its value */
        memmove(&r->guess[0], &r->guess[1], (GUESSES - 1) * sizeof r->guess[0]);
        r->correct = right;
        return;
    }
    r->guess[r->nguess++] = right;
}

/* script_play_autoLevel. The table at 004d8478 has four numbers for each workshop: up on UP right in the last
 * WINDOW with RUN of them following a right one, down on fewer than DOWN right in WINDOW. These are what
 * save_LoadAll's caller puts there; STARTUP.MPS then sets its own (wsAutoLevelingA, B, X and Y). */
enum { WS_RUN, WS_UP, WS_DOWN, WS_WINDOW };
static int ws_level[8][4] = { { 5, 6, 4, 10 }, { 5, 6, 4, 10 }, { 5, 6, 4, 10 }, { 5, 6, 4, 10 },
                              { 5, 6, 4, 10 }, { 5, 6, 4, 10 }, { 5, 6, 4, 10 }, { 5, 6, 4, 10 } };

/* the number a wsAutoLeveling? property names, or -1 */
static int ws_level_index(const char *p)
{
    if (strncmp(p, "wsAutoLeveling", 14) != 0 || !p[14] || p[15]) return -1;
    return p[14] == 'A' ? WS_RUN : p[14] == 'B' ? WS_UP : p[14] == 'X' ? WS_DOWN : p[14] == 'Y' ? WS_WINDOW : -1;
}

static void auto_level(int id)
{
    area_record *r = &player.area[id];
    int right = 0, run = 0, n = 0;
    if (!area_has_level(id)) return;
    if (r->level < 1 || r->level > 4) return;
    if (!area_is_workshop(id)) {
        r->color[r->level] = 1;
        if (r->auto_level && r->level < 4) r->level++;
        return;
    }
    for (int i = r->nguess - 1; i >= 0 && right < ws_level[id][WS_UP] && n < ws_level[id][WS_WINDOW]; i--, n++)
        if (r->guess[i]) { right++; if (i < 1 || r->guess[i - 1]) run++; }
    if (right == ws_level[id][WS_UP] && run >= ws_level[id][WS_RUN]) {
        r->color[r->level] = 1;
        if (r->auto_level && r->level < 4) r->level++;
    } else {
        if (n != ws_level[id][WS_WINDOW] || right >= ws_level[id][WS_DOWN]) return;
        r->color[r->level] = 2;
        if (r->auto_level && r->level >= 2) r->level--;
    }
    memset(r->guess, 0, sizeof r->guess);
    r->nguess = 0;
}

/* The players (the list at 004d8548): each has its record and its own values of the properties below. The
 * one playing has them in "player" and in the "world.*" variables; the others' are kept here. */
typedef struct profile {
    struct profile *next;
    char name[24];
    struct player_state state;
    value *val;            /* one for each of wprops[0..nval) */
    int nval;
    char *saved;           /* a player from the memory card who has not played yet: the lines of these values */
} profile;
static profile *players, *current_player;

/* the properties a player has of its own, with their first values: the engine's (registerProperties), then
 * those the scripts add with addIntProperty and addStringProperty */
static struct { char *name; value first; } *wprops;
static int nwprops, cap_wprops;

static void wprop_add(const char *name, const value *first)
{
    for (int i = 0; i < nwprops; i++) if (strcmp(wprops[i].name, name) == 0) return;
    if (nwprops == cap_wprops) {
        cap_wprops = cap_wprops ? cap_wprops * 2 : 64;
        wprops = realloc(wprops, (size_t)cap_wprops * sizeof *wprops);
    }
    wprops[nwprops].name = strdup(name);
    memset(&wprops[nwprops].first, 0, sizeof(value));
    val_copy(&wprops[nwprops++].first, first);
}

static void wprops_init(void)
{
    static const char *const own[] = {
        "seenChooseActivity", "seenProgressLevels", "seenLapTrapInGame", "seenLapTrapInPractice", "isBackgroundMusicOff",
        "beenLeveled", "areBackgroundAnimationsOff", "IBASolved", "IMASolved", "VBASolved", "VMASolved", "WBASolved",
        "WMASolved", "seenMap" };
    char name[96];
    value x;
    if (nwprops) return;
    memset(&x, 0, sizeof x);
    val_int(&x, 0);
    for (size_t i = 0; i < sizeof own / sizeof *own; i++) { world_name(name, sizeof name, own[i], NULL); wprop_add(name, &x); }
    val_str(&x, "HUB");  /* +0x63c = 11, the area of that name */
    wprop_add("world.currentLocation", &x);
    val_free(&x);
}

static void profile_drop_values(profile *p)
{
    for (int i = 0; i < p->nval; i++) val_free(&p->val[i]);
    free(p->val);
    p->val = NULL;
    p->nval = 0;
}

static profile *profile_find(const char *name)
{
    profile *p = players;
    while (p && strcmp(p->name, name) != 0) p = p->next;
    return p;
}

/* save_SetPlayerProperty for each line "i world.name 5" or "s world.name text"; a name that isn't one of the
 * player's properties (any more) is passed over */
static void player_restore_values(vm *v, profile *p)
{
    char *s = p->saved;
    while (s && *s) {
        char *end = strchr(s, '\n'), *name = s + 2, *text;
        if (!end) break;
        *end = 0;
        text = s[0] && s[1] ? strchr(name, ' ') : NULL;
        if (text) {
            value x;
            *text++ = 0;
            memset(&x, 0, sizeof x);
            if (s[0] == 'i') val_int(&x, (int32_t)strtol(text, NULL, 10)); else val_str(&x, text);
            for (int i = 0; i < nwprops; i++) if (strcmp(wprops[i].name, name) == 0) { vm_var_set(v, name, &x); break; }
            val_free(&x);
        }
        s = end + 1;
    }
    free(p->saved);
    p->saved = NULL;
}

/* play_activatePlayer: back to an old player, or a new one with a fresh record */
static void player_activate(vm *v, const char *name)
{
    profile *p = profile_find(name), *old = current_player;
    if (p && p == old) return;
    wprops_init();
    if (old) {
        old->state = player;
        old->val = calloc((size_t)nwprops, sizeof *old->val);
        old->nval = nwprops;
        for (int i = 0; i < nwprops; i++) {
            const value *x = vm_var_get(v, wprops[i].name);
            val_copy(&old->val[i], x && x->t != VAL_NONE && x->t != VAL_OBJ ? x : &wprops[i].first);
        }
    }
    if (p) player = p->state;
    else {
        p = calloc(1, sizeof *p);
        snprintf(p->name, sizeof p->name, "%s", name);
        p->next = players;
        players = p;
        memset(&player, 0, sizeof player);
        player_init();
    }
    for (int i = 0; i < nwprops; i++) vm_var_set(v, wprops[i].name, i < p->nval ? &p->val[i] : &wprops[i].first);
    profile_drop_values(p);
    current_player = p;
    player_restore_values(v, p);
    vm_log("natives: player \"%s\" is playing\n", name);
}

/* a player who has signed in before, with a new record (for tests) */
void natives_give_player(const char *name)
{
    profile *p = calloc(1, sizeof *p);
    snprintf(p->name, sizeof p->name, "%s", name);
    for (int i = 0; i < AREAS; i++) p->state.area[i].level = p->state.area[i].auto_level = 1;
    p->state.ready = 1;
    p->next = players;
    players = p;
}

static void player_remove(const char *name)
{
    for (profile **pp = &players; *pp; pp = &(*pp)->next) {
        profile *p = *pp;
        if (strcmp(p->name, name) != 0) continue;
        *pp = p->next;
        if (p == current_player) current_player = NULL;
        profile_drop_values(p);
        free(p->saved);
        free(p);
        vm_log("natives: player \"%s\" removed\n", name);
        return;
    }
}

/* save_WritePlayerRecord as lines of text: "player name", "item" with the six counts, "area" for each that is not
 * as at the start, "i" and "s" for the properties, "end" */
typedef struct { char *s; size_t n, cap; } sbuf;
static void put(sbuf *b, const char *fmt, ...)
{
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (b->n + (size_t)n + 1 > b->cap) { b->cap = (b->n + (size_t)n + 1) * 2 + 1024; b->s = realloc(b->s, b->cap); }
    va_start(ap, fmt);
    vsnprintf(b->s + b->n, (size_t)n + 1, fmt, ap);
    va_end(ap);
    b->n += (size_t)n;
}

static void put_value(sbuf *b, const char *name, const value *x)
{
    char t[512];
    size_t at;
    if (x->t == VAL_INT) { put(b, "i %s %d\n", name, (int)val_num(x)); return; }
    put(b, "s %s ", name);
    at = b->n;
    put(b, "%s", val_text(x, t, sizeof t));
    for (; at < b->n; at++) if (b->s[at] == '\n' || b->s[at] == '\r') b->s[at] = ' ';
    put(b, "\n");
}

char *natives_save_text(size_t *len)
{
    sbuf b = { NULL, 0, 0 };
    area_record start;
    memset(&start, 0, sizeof start);
    start.level = start.auto_level = 1;
    put(&b, "%s", "");
    for (const profile *p = players; p; p = p->next) {
        const struct player_state *st = p == current_player ? &player : &p->state;
        if (strcmp(p->name, "****") == 0) continue;  /* Practice Mode's: SIGNIN.MPS removes it when it starts */
        put(&b, "player %s\nitem", p->name);
        for (int i = 1; i <= 6; i++) put(&b, " %d", st->item[i]);
        put(&b, "\n");
        for (int id = 1; id < AREAS; id++) {
            const area_record *r = &st->area[id];
            if (memcmp(r, &start, sizeof start) == 0) continue;
            put(&b, "area %d %d %d %d %d %d %d", id, r->auto_level, r->level, r->visited, r->nguess, r->correct, r->total);
            for (int i = 1; i <= 4; i++) put(&b, " %d", r->dataset[i]);
            for (int i = 1; i <= 4; i++) put(&b, " %d", r->color[i]);
            put(&b, " ");
            for (int i = 0; i < GUESSES; i++) put(&b, "%d", r->guess[i] != 0);
            put(&b, "\n");
        }
        if (p->saved) put(&b, "%s", p->saved);
        else for (int i = 0; i < nwprops; i++) {
            const value *x = p == current_player ? vm_var_get(V, wprops[i].name) : i < p->nval ? &p->val[i] : NULL;
            put_value(&b, wprops[i].name, x && x->t != VAL_NONE && x->t != VAL_OBJ ? x : &wprops[i].first);
        }
        put(&b, "end\n");
    }
    *len = b.n;
    return b.s;
}

static int within(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }

int natives_load_text(const char *text)
{
    profile *p = NULL, **tail = &players;
    sbuf vals = { NULL, 0, 0 };
    int n = 0;
    while (*tail) tail = &(*tail)->next;
    while (*text) {
        const char *end = strchr(text, '\n');
        char line[640];
        if (!end) break;
        snprintf(line, sizeof line, "%.*s", (int)(end - text), text);
        text = end + 1;
        if (strncmp(line, "player ", 7) == 0 && line[7]) {
            p = profile_find(line + 7);
            if (p) { p = NULL; continue; }
            p = calloc(1, sizeof *p);
            snprintf(p->name, sizeof p->name, "%.23s", line + 7);
            p->state.ready = 1;
            for (int i = 0; i < AREAS; i++) p->state.area[i].level = p->state.area[i].auto_level = 1;
            *tail = p;
            tail = &p->next;
            n++;
            vals.s = NULL;
            vals.n = vals.cap = 0;
        } else if (!p) continue;
        else if (strncmp(line, "item ", 5) == 0) {
            int *i = p->state.item;
            sscanf(line + 5, "%d %d %d %d %d %d", &i[1], &i[2], &i[3], &i[4], &i[5], &i[6]);
            for (int k = 1; k <= 6; k++) i[k] = within(i[k], 0, 99);
        } else if (strncmp(line, "area ", 5) == 0) {
            area_record r;
            char g[GUESSES + 1] = "";
            int id = 0;
            memset(&r, 0, sizeof r);
            if (sscanf(line + 5, "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %20s", &id, &r.auto_level, &r.level, &r.visited, &r.nguess,
                       &r.correct, &r.total, &r.dataset[1], &r.dataset[2], &r.dataset[3], &r.dataset[4],
                       &r.color[1], &r.color[2], &r.color[3], &r.color[4], g) != 16 || id < 1 || id >= AREAS) continue;
            r.level = within(r.level, 1, 4);
            r.nguess = within(r.nguess, 0, GUESSES);
            for (int i = 0; i < GUESSES && g[i]; i++) r.guess[i] = g[i] == '1';
            p->state.area[id] = r;
        } else if ((line[0] == 'i' || line[0] == 's') && line[1] == ' ') {
            put(&vals, "%s\n", line);
            p->saved = vals.s;
        } else if (strcmp(line, "end") == 0) p = NULL;
    }
    return n;
}

/* The words of "set gWorldPort currentDataset "WWS2" level n": the value is the last one, and the ones
 * before it say which area and level */
static int worldport_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    char name[96], b1[48], b2[48];
    const value *ex, *w[4];
    int nx = vm_set_extra(v, &ex), n = 0, x, id;
    (void)o;
    w[n++] = val;
    for (int i = 0; i < nx && n < 4; i++) w[n++] = &ex[i];
    x = (int)val_num(w[n - 1]);
#define WORD(k, b) ((k) < n - 1 ? val_text(w[k], (b), sizeof (b)) : "")
    if (strcmp(p, "currentLevel") == 0) {
        id = area_arg(WORD(0, b1));
        player_set_level(id, x);
        return VM_OK;
    }
    if (strcmp(p, "currentDataset") == 0) {
        const char *lev;
        int level;
        id = area_arg(WORD(0, b1));
        lev = WORD(1, b2);
        level = lev[0] ? atoi(lev) : player.area[id].level;
        if (area_has_level(id) && level >= 1 && level <= 4) player.area[id].dataset[level] = x;
        return VM_OK;
    }
    if (strcmp(p, "isAutoLevelingEnabled") == 0) {
        id = area_arg(WORD(0, b1));
        if (area_has_level(id)) player.area[id].auto_level = x;
        return VM_OK;
    }
    if (strcmp(p, "levelColor") == 0) {  /* level [area] colour */
        int level = atoi(WORD(0, b1));
        id = area_arg(WORD(1, b2));
        if (area_has_level(id) && level >= 1 && level <= 4) player.area[id].color[level] = x;
        return VM_OK;
    }
    if (strcmp(p, "visitedCount") == 0) { player.area[area_arg(WORD(0, b1))].visited = x; return VM_OK; }
    if (ws_level_index(p) >= 0) {
        id = area_id(WORD(0, b1));
        if (area_is_workshop(id)) ws_level[id][ws_level_index(p)] = x;
        return VM_OK;
    }
#undef WORD
    world_name(name, sizeof name, p, NULL);
    vm_var_set(v, name, val);
    return VM_OK;
}

static int worldport_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    char name[96], b1[48], b2[48];
    const value *x;
    int id;
    (void)o;
#define WORD(k, b) ((k) < argc ? val_text(&argv[k], (b), sizeof (b)) : "")
#define ANSWER(ok, n) do { if (ok) val_int(out, (n)); else val_str(out, ""); return VM_OK; } while (0)
    if (strcmp(p, "currentLevel") == 0) { id = area_arg(WORD(0, b1)); ANSWER(area_has_level(id), player.area[id].level); }
    if (strcmp(p, "isAutoLevelingEnabled") == 0) { id = area_arg(WORD(0, b1)); ANSWER(area_has_level(id), player.area[id].auto_level); }
    if (strcmp(p, "visitedCount") == 0) { id = area_arg(WORD(0, b1)); ANSWER(id != 0, player.area[id].visited); }
    if (strcmp(p, "currentDataset") == 0) {
        const char *lev;
        int level;
        id = area_arg(WORD(0, b1));
        lev = WORD(1, b2);
        level = lev[0] ? atoi(lev) : player.area[id].level;
        ANSWER(area_has_level(id) && level >= 1 && level <= 4, player.area[id].dataset[level]);
    }
    if (strcmp(p, "levelColor") == 0) {
        int level = atoi(WORD(0, b1));
        id = area_arg(WORD(1, b2));
        ANSWER(area_has_level(id) && level >= 1 && level <= 4, player.area[id].color[level]);
    }
    if (ws_level_index(p) >= 0) { id = area_id(WORD(0, b1)); ANSWER(area_is_workshop(id), ws_level[id][ws_level_index(p)]); }
    if (strcmp(p, "playersCount") == 0) {
        int n = 0;
        for (const profile *q = players; q; q = q->next) n++;
        ANSWER(1, n);
    }
    if (strcmp(p, "playersName") == 0) {
        const profile *q = players;
        for (int k = atoi(WORD(0, b1)); q && k > 0; k--) q = q->next;
        val_str(out, q ? q->name : "");
        return VM_OK;
    }
    if (strcmp(p, "backpackItemCount") == 0) { id = atoi(WORD(0, b1)); ANSWER(id >= 1 && id <= 6, player.item[id]); }
#undef ANSWER
#undef WORD
    world_name(name, sizeof name, p, NULL);
    x = vm_var_get(v, name);
    if (x && x->t != VAL_NONE) val_copy(out, x);
    else if (strcmp(p, "previousLocation") == 0) val_str(out, "");
    else val_int(out, 0);  /* inGame 0: a visit outside the game (no tremors) */
    return VM_OK;
}

static int worldport_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    char b[96], name[128];
    int id;
    (void)o;
    if (strcmp(m, "autoLevel") == 0) { auto_level(area_arg(arg_text(argc, argv, 0, b, sizeof b))); return VM_OK; }
    if (strcmp(m, "correctGuess") == 0 || strcmp(m, "incorrectGuess") == 0) {
        id = area_arg(arg_text(argc, argv, 0, b, sizeof b));
        if (area_is_workshop(id)) add_guess(&player.area[id], m[0] == 'c');
        return VM_OK;
    }
    if (strcmp(m, "addIntProperty") == 0 || strcmp(m, "addGlobalIntProperty") == 0 ||
        strcmp(m, "addStringProperty") == 0 || strcmp(m, "addGlobalStringProperty") == 0) {
        /* "name" [first value]: a property of the player, or of the game */
        const value *x;
        world_name(name, sizeof name, arg_text(argc, argv, 0, b, sizeof b), NULL);
        x = vm_var_get(v, name);
        if (!x || x->t == VAL_NONE) {
            value first;
            memset(&first, 0, sizeof first);
            if (argc > 1) val_copy(&first, &argv[1]);
            else if (strstr(m, "Int")) val_int(&first, 0);
            else val_str(&first, "");
            vm_var_set(v, name, &first);
            if (!strstr(m, "Global")) { wprops_init(); wprop_add(name, &first); }
            val_free(&first);
        }
        return VM_OK;
    }
    if (strcmp(m, "activatePlayer") == 0) { player_activate(v, arg_text(argc, argv, 0, b, sizeof b)); return VM_OK; }
    if (strcmp(m, "removePlayer") == 0) { player_remove(arg_text(argc, argv, 0, b, sizeof b)); return VM_OK; }
    if (strcmp(m, "backpackAddItem") == 0) { player_item(arg_int(argc, argv, 0, 0), 1); return VM_OK; }
    if (strcmp(m, "backpackRemoveItem") == 0) { player_item(arg_int(argc, argv, 0, 0), -1); return VM_OK; }
    if (strcmp(m, "newGame") == 0) {
        value hub;
        player_init();
        player_new_game();
        memset(&hub, 0, sizeof hub);
        val_str(&hub, "HUB");
        vm_var_set(v, "world.currentLocation", &hub);
        val_free(&hub);
        return VM_OK;
    }
    return VM_UNKNOWN;
}

static const vm_class c_worldport = { "RWorldPort", NULL, NULL, worldport_play, worldport_set, worldport_get };

static int resport_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    char b[48];
    (void)v; (void)o;
    if (strcmp(m, "activateDLL") == 0) { natives_activate_dll(arg_text(argc, argv, 0, b, sizeof b), arg_int(argc, argv, 1, 0)); return VM_OK; }
    if (strcmp(m, "deactivateAllDLLs") == 0) {
        for (int i = ndlls - 1; i >= 0; i--) if (!dlls[i].permanent) close_dll(i);
        return VM_OK;
    }
    if (strcmp(m, "deactivateDLL") == 0) {
        for (int i = ndlls - 1; i >= 0; i--) if (!dlls[i].permanent && same_name(dlls[i].name, arg_text(argc, argv, 0, b, sizeof b))) close_dll(i);
        return VM_OK;
    }
    /* caching: everything here loads when first used */
    if (strstr(m, "cache") || strstr(m, "Cache")) return VM_OK;
    return VM_UNKNOWN;
}

static const vm_class c_resport = { "RResourcePort", NULL, NULL, resport_play, NULL, NULL };

/* ---------------------------------------------------------------- RBackPack */

/* The open backpack (decomp: RBackPack, 47665-49600): four pouches, each with an opening picture, a tab and
 * a closing one, all children of the pack; and six kinds of item, which lie on the pouch they belong to. */
#define POUCHES 4
#define ITEMS 6
#define BP_CLOSE_X0 0x83  /* the spot that closes it, from the pack's corner (backpack_OnOpened) */
#define BP_CLOSE_Y0 0x9e
#define BP_CLOSE_X1 0x97
#define BP_CLOSE_Y1 0xbc

/* the tables at 004cf94c, 004c9200 and 004d057c */
static const struct { int open, tab, close; } bp_pouch_art[POUCHES] = {
    { 2000, 2004, 2008 }, { 2002, 2005, 2009 }, { 2002, 2006, 2010 }, { 2003, 2007, 2011 } };
static const struct { int pouch, x, y, add, art; } bp_item_tab[ITEMS] = {
    { 1, 55, 50, 2161, 2103 }, { 1, 165, 50, 2162, 2104 }, { 2, 55, 50, 2163, 2105 },
    { 2, 139, 50, 2164, 2106 }, { 4, 77, 50, 0, 2102 }, { 3, 60, 45, 0, 2101 } };
enum { SFX_BP_OPEN = 2000, SFX_BP_TAB = 2001, SFX_BP_CLOSE = 2002, SFX_BP_TAKE = 2151, SFX_BP_DROP = 2152, SFX_BP_ADD = 2161 };

struct backpack {
    vm_obj *obj;
    int built, pouch;            /* pouch 0: closed */
    int z, x, y, w, h;
    ranim *open[POUCHES], *tab[POUCHES], *shut[POUCHES];
    struct { ranim *under, *top, *add; rtext *num; int count; } item[ITEMS];
    int cur_item;
    ranim *cur;                  /* the open, close or add-item animation playing */
    enum { BP_NONE, BP_OPENING, BP_CLOSING, BP_ADDING } doing;
    int sound;
    action *link;                /* told instead of the script's event */
    hotspot *spot;
    int spot_enabled;            /* closedHSEnabled */
    int drop_id, drop_x, drop_y, drop_w, drop_h;
};

static backpack *packs[4];
static int npacks;
static struct { backpack *b; enum { BPD_PACK, BPD_TAB, BPD_ITEM } what; int n, x, y; } bpdrag;

static const vm_class c_backpack;
static backpack *object_backpack(vm_obj *o) { return o && o->cls == &c_backpack ? o->data : NULL; }

static void ranim_show(ranim *r, int on) { if (r) trinket_set_hidden(&r->a.t, !on); }
static void ranim_to(ranim *r, int x, int y) { if (r) anim_offset(&r->a, x - r->a.t.box.x0, y - r->a.t.box.y0); }

/* setFrame(1), trSetVisible(1), unPause */
static void bp_run_anim(backpack *b, ranim *r, int doing, int sound)
{
    b->cur = r;
    b->doing = doing;
    anim_set_frame(&r->a, 1);
    ranim_show(r, 1);
    r->a.repeat = 0;
    anim_unpause(&r->a);
    b->sound = sound;
    soundbank_play(sound);
}

static void bp_tell(backpack *b, const char *event)
{
    action *l = b->link;
    b->link = NULL;
    if (l == &bp_no_link) return;
    if (l) { if (action_alive(l) && l->active) action_finished(l); }
    else fire(b->obj, event);
}

static void bp_refresh_counts(backpack *b)
{
    char t[12];
    for (int i = 0; i < ITEMS; i++) {
        if (b->item[i].under && b->item[i].top) ranim_to(b->item[i].top, b->item[i].under->a.t.box.x0, b->item[i].under->a.t.box.y0);
        snprintf(t, sizeof t, "%d", b->item[i].count);
        if (b->item[i].num) rtext_set_text(b->item[i].num, t);
    }
}

/* backpack_ShowLevelAnims: the current pouch open with its items, the other pouches by their tabs. After a
 * removeItem with the pack closed the original shows the tabs too; no script does that once it is built. */
static void bp_show_pouch(backpack *b)
{
    for (int i = 0; i < POUCHES; i++) {
        int on = i + 1 == b->pouch;
        ranim_show(b->open[i], on);
        if (on && b->open[i]) anim_set_frame(&b->open[i]->a, 5);
        ranim_show(b->tab[i], 1);
        if (b->tab[i]) anim_set_frame(&b->tab[i]->a, on ? 3 : 1);
    }
    for (int i = 0; i < ITEMS; i++) {
        int n = bp_item_tab[i].pouch == b->pouch ? b->item[i].count : 0;
        ranim_show(b->item[i].top, n > 0);
        ranim_show(b->item[i].under, n > 1);
        if (b->item[i].num) trinket_set_hidden(&b->item[i].num->t, n < 2);
    }
}

static void bp_set_items_touchy(backpack *b, int on)
{
    for (int i = 0; i < POUCHES; i++) if (b->tab[i]) b->tab[i]->a.t.touchy = on;
    for (int i = 0; i < ITEMS; i++) if (b->item[i].top) b->item[i].top->a.t.touchy = on;
}

static void bp_offset(backpack *b, int dx, int dy)  /* RBackPack::trOffset, kept on the screen (trNormalize) */
{
    int lox = SCENE_VIEW_X, loy = SCENE_VIEW_Y, hix = lox + CF5_SCREEN_W - b->w, hiy = loy + CF5_SCREEN_H - b->h;
    int x = b->x + dx, y = b->y + dy;
    if (x > hix) x = hix;
    if (x < lox) x = lox;
    if (y > hiy) y = hiy;
    if (y < loy) y = loy;
    dx = x - b->x;
    dy = y - b->y;
    if (!dx && !dy) return;
    b->x = x;
    b->y = y;
    for (int i = 0; i < POUCHES; i++) {
        if (b->open[i]) anim_offset(&b->open[i]->a, dx, dy);
        if (b->tab[i]) anim_offset(&b->tab[i]->a, dx, dy);
        if (b->shut[i]) anim_offset(&b->shut[i]->a, dx, dy);
    }
    for (int i = 0; i < ITEMS; i++) {
        if (b->item[i].under) anim_offset(&b->item[i].under->a, dx, dy);
        if (b->item[i].top) anim_offset(&b->item[i].top->a, dx, dy);
        if (b->item[i].add) anim_offset(&b->item[i].add->a, dx, dy);
        if (b->item[i].num) { b->item[i].num->px += dx; b->item[i].num->py += dy; rtext_update_box(b->item[i].num); }
    }
    if (b->spot) {
        rect r = b->spot->t.box;
        r.x0 += dx; r.x1 += dx; r.y0 += dy; r.y1 += dy;
        trinket_set_box(&b->spot->t, &r);
    }
}

static ranim *bp_part(int id, int z)
{
    ranim *r = id ? ranim_load(id, z) : NULL;
    if (r) { ranim_begin(r); ranim_show(r, 0); }
    return r;
}

static void bp_build(backpack *b)  /* backpack_BuildParts */
{
    rect u = { 0, 0, 0, 0 };
    int first = 1;
    b->built = 1;
    for (int i = 0; i < POUCHES; i++) {
        ranim *part[3];
        part[0] = b->open[i] = bp_part(bp_pouch_art[i].open, b->z);
        part[1] = b->tab[i] = bp_part(bp_pouch_art[i].tab, b->z + 1);
        part[2] = b->shut[i] = bp_part(bp_pouch_art[i].close, b->z);
        if (b->tab[i]) b->tab[i]->a.t.cursor = 4062;
        for (int k = 0; k < 3; k++) {
            rect r;
            if (!part[k]) continue;
            r = part[k]->a.t.box;
            if (first) { u = r; first = 0; continue; }
            if (r.x0 < u.x0) u.x0 = r.x0;
            if (r.y0 < u.y0) u.y0 = r.y0;
            if (r.x1 > u.x1) u.x1 = r.x1;
            if (r.y1 > u.y1) u.y1 = r.y1;
        }
    }
    b->x = u.x0;
    b->y = u.y0;
    b->w = u.x1 - u.x0;
    b->h = u.y1 - u.y0;
    for (int i = 0; i < ITEMS; i++) {
        int x = b->x + bp_item_tab[i].x, y = b->y + bp_item_tab[i].y;
        rtext *n;
        b->item[i].under = bp_part(bp_item_tab[i].art, b->z + 2);
        b->item[i].top = bp_part(bp_item_tab[i].art, b->z + 4);
        if (b->item[i].top) b->item[i].top->a.t.cursor = 4064;
        b->item[i].add = bp_part(bp_item_tab[i].add, b->z + 2);
        ranim_to(b->item[i].under, x, y);
        ranim_to(b->item[i].top, x, y);
        ranim_to(b->item[i].add, x, y);
        /* the count, at the picture's far corner, colour 10, in bold "Geneva" 10 */
        n = b->item[i].num = label_new("0", b->z + 2);
        n->boxed = 0;
        n->color = 10;
        n->font = font_named("Geneva", 1, 10);
        if (b->item[i].under) { n->px = b->item[i].under->a.t.box.x1; n->py = b->item[i].under->a.t.box.y1; }
        rtext_update_box(n);
        trinket_set_hidden(&n->t, 1);
    }
}

static void bp_spot_clicked(trinket *t, int x, int y)
{
    (void)x; (void)y;
    for (int i = 0; i < npacks; i++) if (packs[i]->spot && &packs[i]->spot->t == t) { bp_close(packs[i], NULL); return; }
}
static const trinket_class bp_spot_class = { NULL, NULL, NULL, bp_spot_clicked, NULL };

static void bp_on_opened(backpack *b)
{
    bp_set_items_touchy(b, 1);
    if (b->cur) anim_pause(&b->cur->a);
    b->cur = NULL;
    b->doing = BP_NONE;
    if (!b->spot) {
        hotspot *h = b->spot = calloc(1, sizeof *h);
        h->t.cls = &bp_spot_class;
        h->t.name = "backpack close";
        h->t.cursor = h->t.grab = 4062;  /* backpack_OnOpened */
        h->t.box.x0 = b->x + BP_CLOSE_X0;
        h->t.box.y0 = b->y + BP_CLOSE_Y0;
        h->t.box.x1 = b->x + BP_CLOSE_X1;
        h->t.box.y1 = b->y + BP_CLOSE_Y1;
        h->t.z = b->z + 3;
        h->t.visible = h->t.touchy = 1;
        scene_add(&SC, &h->t);
    }
    trinket_set_hidden(&b->spot->t, !b->spot_enabled);
    bp_show_pouch(b);
}

static void bp_hide_anim(backpack *b)
{
    if (b->cur) { anim_pause(&b->cur->a); ranim_show(b->cur, 0); }
    b->cur = NULL;
    b->doing = BP_NONE;
    b->pouch = 0;
}

static void bp_finish_add(backpack *b)  /* backpack_FinishAnim */
{
    int i = b->cur_item;
    if (b->pouch) {
        bp_set_items_touchy(b, 1);
        if (b->cur) { anim_pause(&b->cur->a); ranim_show(b->cur, 0); }
        ranim_show(b->item[i].top, 1);
        if (b->item[i].count > 1) ranim_show(b->item[i].under, 1);
    }
    b->cur = NULL;
    b->doing = BP_NONE;
}

static void bp_stop_current(backpack *b)
{
    if (!b->cur) return;
    mixer_stop_tag(b->sound);
    b->link = NULL;
    if (b->doing == BP_OPENING) bp_on_opened(b);
    else if (b->doing == BP_CLOSING) bp_hide_anim(b);
    else bp_finish_add(b);
}

static void bp_open(backpack *b, int x, int y, int z, int pouch, action *link)
{
    int was = b->pouch;
    bp_stop_current(b);
    b->link = link;
    b->pouch = pouch < 1 ? 1 : pouch > POUCHES ? POUCHES : pouch;
    if (!was) {
        player_init();
        for (int i = 0; i < ITEMS; i++) b->item[i].count = player.item[i + 1];
        b->z = z;
        if (!b->built) bp_build(b);
        for (int i = 0; i < POUCHES; i++) {  /* the items keep the z they were made with */
            if (b->open[i]) trinket_set_z(&b->open[i]->a.t, z);
            if (b->tab[i]) trinket_set_z(&b->tab[i]->a.t, z + 1);
            if (b->shut[i]) trinket_set_z(&b->shut[i]->a.t, z);
        }
        bp_refresh_counts(b);
        bp_offset(b, x - b->x, y - b->y);
        if (b->open[b->pouch - 1]) { bp_run_anim(b, b->open[b->pouch - 1], BP_OPENING, SFX_BP_OPEN); return; }
    }
    bp_on_opened(b);
    bp_tell(b, "opened");
}

static void bp_close(backpack *b, action *link)
{
    bp_stop_current(b);
    b->link = link;
    if (b->pouch) {
        bp_set_items_touchy(b, 0);
        if (b->spot) trinket_set_hidden(&b->spot->t, 1);
        for (int i = 0; i < POUCHES; i++) { ranim_show(b->open[i], 0); ranim_show(b->tab[i], 0); }
        for (int i = 0; i < ITEMS; i++) {
            ranim_show(b->item[i].top, 0);
            ranim_show(b->item[i].under, 0);
            ranim_show(b->item[i].add, 0);
            if (b->item[i].num) trinket_set_hidden(&b->item[i].num->t, 1);
        }
        if (b->shut[b->pouch - 1]) { bp_run_anim(b, b->shut[b->pouch - 1], BP_CLOSING, SFX_BP_CLOSE); return; }
    }
    bp_hide_anim(b);
    bp_tell(b, "closed");
}

static void bp_add(backpack *b, int item, int pouch, int show, action *link)
{
    int i = item - 1;
    bp_stop_current(b);
    b->link = link;
    player_init();
    player_item(item, 1);
    if (i < 0 || i >= ITEMS) { bp_tell(b, "itemAdded"); return; }
    b->cur_item = i;
    if (b->item[i].count < 99) b->item[i].count++;
    if (b->built) bp_refresh_counts(b);
    if (b->pouch) {
        b->pouch = pouch < 1 ? 1 : pouch > POUCHES ? POUCHES : pouch;
        bp_show_pouch(b);
        if (show && b->item[i].add) {
            bp_set_items_touchy(b, 0);
            ranim_show(b->item[i].top, 0);
            ranim_show(b->item[i].under, 0);
            bp_run_anim(b, b->item[i].add, BP_ADDING, SFX_BP_ADD);
            return;
        }
        bp_finish_add(b);
    }
    bp_tell(b, "itemAdded");
}

static void bp_pause(backpack *b, int pause) { if (b->cur) { if (pause) ranim_pause(b->cur); else ranim_resume(b->cur); } }

static void bp_update(backpack *b)
{
    int doing = b->doing;
    if (!b->cur || b->cur->script_paused || anim_is_playing(&b->cur->a)) return;
    if (doing == BP_OPENING) { bp_on_opened(b); bp_tell(b, "opened"); }
    else if (doing == BP_CLOSING) { bp_hide_anim(b); bp_tell(b, "closed"); }
    else { bp_finish_add(b); bp_tell(b, "itemAdded"); }
}

/* a press on a part of the pack: a tab goes down, an item is taken out, the rest drags the pack */
static int bp_press(trinket *t, int x, int y)
{
    for (int p = 0; t && p < npacks; p++) {
        backpack *b = packs[p];
        bpdrag.x = x;
        bpdrag.y = y;
        for (int i = 0; i < ITEMS; i++)
            if (b->item[i].top && t == &b->item[i].top->a.t) {  /* backpack_TakeItem */
                bpdrag.b = b; bpdrag.what = BPD_ITEM; bpdrag.n = i;
                if (b->item[i].count > 0) b->item[i].count--;
                bp_refresh_counts(b);
                if (b->item[i].count < 2) trinket_set_hidden(&b->item[i].num->t, 1);
                soundbank_play(SFX_BP_TAKE);
                return 1;
            }
        for (int i = 0; i < POUCHES; i++) {
            if (b->tab[i] && t == &b->tab[i]->a.t) {  /* backpack_OnPartPressed */
                bpdrag.b = b; bpdrag.what = BPD_TAB; bpdrag.n = i;
                anim_set_frame(&b->tab[i]->a, 2);
                return 1;
            }
            if ((b->open[i] && t == &b->open[i]->a.t) || (b->shut[i] && t == &b->shut[i]->a.t)) {
                bpdrag.b = b; bpdrag.what = BPD_PACK;
                return 1;
            }
        }
    }
    return 0;
}

static void bp_drag(int x, int y, int released)
{
    backpack *b = bpdrag.b;
    int dx = x - bpdrag.x, dy = y - bpdrag.y, i = bpdrag.n;
    bpdrag.x = x;
    bpdrag.y = y;
    if (bpdrag.what == BPD_PACK) bp_offset(b, dx, dy);
    if (bpdrag.what == BPD_ITEM) anim_offset(&b->item[i].top->a, dx, dy);
    if (!released) return;
    bpdrag.b = NULL;
    if (bpdrag.what == BPD_TAB && !b->cur && b->pouch) {  /* backpack_OnPartReleased */
        if (b->pouch == i + 1) anim_set_frame(&b->tab[i]->a, 3);
        else { b->pouch = i + 1; bp_show_pouch(b); soundbank_play(SFX_BP_TAB); }
    }
    if (bpdrag.what == BPD_ITEM) {  /* backpack_OnObjectDropped: it goes back, and the script is told where it fell */
        rect r = b->item[i].top->a.t.box;
        b->drop_id = i + 1;
        b->drop_x = r.x0;
        b->drop_y = r.y0;
        b->drop_w = r.x1 - r.x0;
        b->drop_h = r.y1 - r.y0;
        if (b->item[i].count < 99) b->item[i].count++;
        bp_refresh_counts(b);
        if (b->item[i].count > 1 && b->pouch) trinket_set_hidden(&b->item[i].num->t, 0);
        soundbank_play(SFX_BP_DROP);
        fire(b->obj, "itemDropped");
    }
}

static int backpack_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    backpack *b = calloc(1, sizeof *b);
    (void)v; (void)argc; (void)argv;
    b->obj = o;
    b->spot_enabled = 1;
    o->data = b;
    registry_add((void **)packs, &npacks, 4, b);
    return 0;
}

static void backpack_destroy(vm *v, vm_obj *o)
{
    backpack *b = o->data;
    (void)v;
    if (!b) return;
    if (bpdrag.b == b) bpdrag.b = NULL;
    registry_remove((void **)packs, &npacks, b);
    for (int i = 0; i < POUCHES; i++) { ranim_free(b->open[i]); ranim_free(b->tab[i]); ranim_free(b->shut[i]); }
    for (int i = 0; i < ITEMS; i++) {
        rtext *n = b->item[i].num;
        ranim_free(b->item[i].under);
        ranim_free(b->item[i].top);
        ranim_free(b->item[i].add);
        if (n) { if (n->t.scene) scene_remove(n->t.scene, &n->t); free(n->text); free(n); }
    }
    if (b->spot) { if (b->spot->t.scene) scene_remove(b->spot->t.scene, &b->spot->t); free(b->spot); }
    free(b);
    o->data = NULL;
}

static int backpack_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    backpack *b = o->data;
    (void)v;
    if (!b) return VM_OK;
#define N(k) arg_int(argc, argv, (k), 0)
    if (strcmp(m, "addItem") == 0) { bp_add(b, N(0), N(1), N(2), NULL); return VM_OK; }
    if (strcmp(m, "removeItem") == 0) {
        int item = N(0);
        player_init();
        player_item(item, -1);
        if (item >= 1 && item <= ITEMS && b->item[item - 1].count > 0) b->item[item - 1].count--;
        if (b->built) { bp_refresh_counts(b); bp_show_pouch(b); }
        return VM_OK;
    }
    if (strcmp(m, "open") == 0) { bp_open(b, N(0), N(1), N(2), N(3), NULL); return VM_OK; }
    if (strcmp(m, "close") == 0) { bp_close(b, NULL); return VM_OK; }
#undef N
    return VM_UNKNOWN;
}

static int backpack_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    backpack *b = o->data;
    (void)v;
    if (!b) return VM_PROP_STORE;
    if (strcmp(p, "closedHSEnabled") == 0) {
        b->spot_enabled = val_num(val) != 0;
        if (b->spot && b->pouch) trinket_set_hidden(&b->spot->t, !b->spot_enabled);
        return VM_OK;
    }
    if (strcmp(p, "z") == 0) {
        b->z = (int)val_num(val);
        for (int i = 0; i < POUCHES; i++) {
            if (b->open[i]) trinket_set_z(&b->open[i]->a.t, b->z);
            if (b->tab[i]) trinket_set_z(&b->tab[i]->a.t, b->z + 1);
            if (b->shut[i]) trinket_set_z(&b->shut[i]->a.t, b->z);
        }
        return VM_OK;
    }
    return VM_PROP_STORE;  /* closed, opened, itemAdded, itemDropped: the script's handlers */
}

static int backpack_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    const backpack *b = o->data;
    (void)v; (void)argc; (void)argv;
    if (!b) return VM_PROP_STORE;
    if (strcmp(p, "droppedItemID") == 0) { val_int(out, b->drop_id); return VM_OK; }
    if (strcmp(p, "droppedItemX") == 0) { val_int(out, b->drop_x); return VM_OK; }
    if (strcmp(p, "droppedItemY") == 0) { val_int(out, b->drop_y); return VM_OK; }
    if (strcmp(p, "droppedItemW") == 0) { val_int(out, b->drop_w); return VM_OK; }
    if (strcmp(p, "droppedItemH") == 0) { val_int(out, b->drop_h); return VM_OK; }
    if (strcmp(p, "closedHSEnabled") == 0) { val_int(out, b->spot_enabled); return VM_OK; }
    if (strcmp(p, "z") == 0) { val_int(out, b->z); return VM_OK; }
    if (strcmp(p, "x") == 0) { val_int(out, b->x); return VM_OK; }
    if (strcmp(p, "y") == 0) { val_int(out, b->y); return VM_OK; }
    return VM_PROP_STORE;
}

static const vm_class c_backpack = { "RBackPack", backpack_create, backpack_destroy, backpack_play, backpack_set, backpack_get };

/* IntersectTest "a" "b": RESULT is 1 when the two objects' regions meet (OMTrinket::overlaps). A trinket's
 * region is its box; a group's is the boxes of its children together, shown or not (OMMultiTrinket::region). */
static int object_boxes(vm_obj *o, rect *out, int max)
{
    int n = 0;
    backpack *b = object_backpack(o);
    pz_answer *a = object_answer(o);
    character *c = object_character(o);
    if (b) {
        for (int i = 0; i < POUCHES && n + 3 <= max; i++) {
            if (b->open[i]) out[n++] = b->open[i]->a.t.box;
            if (b->tab[i]) out[n++] = b->tab[i]->a.t.box;
            if (b->shut[i]) out[n++] = b->shut[i]->a.t.box;
        }
    } else if (a) out[n++] = answer_box(a);
    else if (c) { if (c->set) out[n++] = c->set->a.t.box; }
    else if (o && o->data && o->cls == &c_ranimation) out[n++] = ((ranim *)o->data)->a.t.box;
    else if (o && o->data && o->cls == &c_hotspot) out[n++] = ((hotspot *)o->data)->t.box;
    else if (o && o->data && o->cls == &c_rtext) out[n++] = ((rtext *)o->data)->t.box;
    return n;
}

static int cmd_intersect(vm *v, int argc, const value *argv, value *result)
{
    rect a[12], b[12];
    int na = object_boxes(arg_object(argc, argv, 0), a, 12), nb = object_boxes(arg_object(argc, argv, 1), b, 12), hit = 0;
    (void)v;
    for (int i = 0; i < na; i++)
        for (int k = 0; k < nb; k++)
            if (a[i].x0 < b[k].x1 && b[k].x0 < a[i].x1 && a[i].y0 < b[k].y1 && b[k].y0 < a[i].y1) hit = 1;
    val_int(result, hit);
    return 0;
}

/* PlaySound id [loop [volume]]: RESULT is what KillSound, PauseSound and ResumeSound take, here the WAVE's id */
static int cmd_playsound(vm *v, int argc, const value *argv, value *result)
{
    int id = arg_int(argc, argv, 0, 0);
    (void)v;
    val_int(result, soundbank_play_ex(id, arg_int(argc, argv, 2, 100), arg_int(argc, argv, 1, 0)) >= 0 ? id : 0);
    return 0;
}
static int cmd_killsound(vm *v, int argc, const value *argv, value *result) { (void)v; mixer_stop_tag(arg_int(argc, argv, 0, 0)); val_int(result, 0); return 0; }
static int cmd_pausesound(vm *v, int argc, const value *argv, value *result) { (void)v; mixer_pause_tag(arg_int(argc, argv, 0, 0), 1); val_int(result, 0); return 0; }
static int cmd_resumesound(vm *v, int argc, const value *argv, value *result) { (void)v; mixer_pause_tag(arg_int(argc, argv, 0, 0), 0); val_int(result, 0); return 0; }

/* ---------------------------------------------------------------- RPButton */

/* A push button (RPButton): an animation whose frames are 1 up, 2 down and 3 disabled. It is tracked from
 * the press to the release, and "hit" is fired if it is let go over the button. */
typedef struct pbutton {
    vm_obj *obj;           /* the script's RPButton, or NULL in a dialog */
    struct dialog *dlg;
    int value;             /* RDialog addButton resID value */
    ranim *r;
    int click_sound, play_delay;
    int inside;
    int up, down;          /* its two frames */
    void (*hit)(struct pbutton *b);  /* RLapTrap's buttons, with fn and arg */
    int fn, arg;
} pbutton;
static pbutton *tracked;   /* the button held down */

static void dialog_button_hit(pbutton *b);

static void pbutton_click(pbutton *b) { if (b->click_sound != -1) soundbank_play(b->click_sound); }

static void pbutton_down(pbutton *b)
{
    tracked = b;
    b->inside = 1;
    anim_set_frame(&b->r->a, b->down);
    pbutton_click(b);
}

static int pbutton_covers(const pbutton *b, int x, int y)
{
    trinket *t = &b->r->a.t;
    return x >= t->box.x0 && x < t->box.x1 && y >= t->box.y0 && y < t->box.y1 && t->cls->covers(t, x, y);
}

/* the pointer while a button is held */
static void pbutton_track(int x, int y, int up)
{
    pbutton *b = tracked;
    int in = pbutton_covers(b, x, y);
    if (up) {
        tracked = NULL;
        anim_set_frame(&b->r->a, b->up);
        if (!in) return;
        if (b->hit) b->hit(b);
        else if (b->dlg) dialog_button_hit(b);
        else fire(b->obj, "hit");
        return;
    }
    if (in == b->inside) return;
    b->inside = in;
    anim_set_frame(&b->r->a, in ? b->down : b->up);
    if (in) pbutton_click(b);
}

static pbutton *pbutton_of(ranim *r)
{
    pbutton *b;
    if (!r) return NULL;
    b = calloc(1, sizeof *b);
    b->r = r;
    r->btn = b;
    b->click_sound = -1;
    b->play_delay = 250;
    b->up = 1;
    b->down = 2;
    r->a.t.touchy = 1;
    r->a.t.cursor = r->a.t.grab = 4062;  /* RPButton::RPButton */
    return b;
}

static pbutton *pbutton_new(int id, int z) { return pbutton_of(ranim_load(id, z)); }

static void pbutton_free(pbutton *b)
{
    if (!b) return;
    if (tracked == b) tracked = NULL;
    ranim_free(b->r);
    free(b);
}

/* RPButton id, or RPButton x y id (11111: the file's own position) */
static int pbutton_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    pbutton *b = pbutton_new(arg_int(argc, argv, argc >= 3 ? 2 : 0, 0), 0);
    (void)v;
    if (!b) return -1;
    if (argc >= 3) {
        int x = arg_int(argc, argv, 0, 11111), y = arg_int(argc, argv, 1, 11111);
        if (x != 11111) b->r->a.reg_x = x;
        if (y != 11111) b->r->a.reg_y = y;
    }
    b->obj = o;
    o->data = b;
    anim_set_frame(&b->r->a, 1);
    return 0;
}

static void pbutton_destroy(vm *v, vm_obj *o) { (void)v; pbutton_free(o->data); o->data = NULL; }

static int pbutton_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    pbutton *b = o->data;
    (void)v;
    if (strcmp(m, "setAOCursor") != 0) return VM_UNKNOWN;
    return b ? set_cursors(&b->r->a.t.cursor, &b->r->a.t.grab, argc, argv) : VM_OK;
}

static int pbutton_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    pbutton *b = o->data;
    (void)v;
    if (strcmp(p, "hit") == 0 || is_handler(p)) return VM_PROP_STORE;
    if (!b) return VM_OK;
    if (strcmp(p, "clickSoundID") == 0) { b->click_sound = (int)val_num(val); return VM_OK; }
    if (strcmp(p, "playDelay") == 0) { b->play_delay = (int)val_num(val) < 50 ? 50 : (int)val_num(val); return VM_OK; }
    if (strcmp(p, "enabled") == 0) {
        int on = val_num(val) != 0;
        b->r->a.t.touchy = on;
        if (!on && tracked == b) tracked = NULL;
        anim_set_frame(&b->r->a, on ? 1 : 3);
        return VM_OK;
    }
    return trinket_set_common(&b->r->a.t, p, val);
}

static int pbutton_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    pbutton *b = o->data;
    (void)v; (void)argc; (void)argv;
    if (strcmp(p, "hit") == 0 || is_handler(p)) return VM_PROP_STORE;
    if (!b) { val_int(out, 0); return VM_OK; }
    if (strcmp(p, "clickSoundID") == 0) { val_int(out, b->click_sound); return VM_OK; }
    if (strcmp(p, "playDelay") == 0) { val_int(out, b->play_delay); return VM_OK; }
    if (strcmp(p, "enabled") == 0) { val_int(out, b->r->a.t.touchy); return VM_OK; }
    return trinket_get_common(&b->r->a.t, p, out);
}

static const vm_class c_pbutton = { "RPButton", pbutton_create, pbutton_destroy, pbutton_play, pbutton_set, pbutton_get, NULL };

/* ---------------------------------------------------------------- RDialog */

/* RDialog graphicID z: a picture with buttons that takes every click, and the keys, until it is dropped
 * (its constructor covers the window with a hot spot and unhooks the key handler). Its parts' z are the
 * dialog's plus 0 the picture, 1 more pictures, 2 the cover, 3 the buttons. */
#define DIALOG_PARTS 8
typedef struct dialog {
    vm_obj *obj;
    int z;
    trinket cover;
    ranim *art[DIALOG_PARTS];
    pbutton *button[DIALOG_PARTS];
    int nart, nbutton;
    int selected, has_selected;
    void (*done)(void *who, int value);  /* a dialog of the port's own classes, without obj */
    void *who;
} dialog;
static int open_dialogs;

static const trinket_class dialog_cover_class = { NULL, NULL, NULL, NULL, NULL };

static void dialog_button_hit(pbutton *b)
{
    if (b->dlg->done) { b->dlg->done(b->dlg->who, b->value); return; }  /* frees the dialog */
    b->dlg->selected = b->value;
    b->dlg->has_selected = 1;
    fire(b->dlg->obj, "buttonPressed");
}

static void dialog_add_art(dialog *d, int id, int z)
{
    ranim *r = d->nart < DIALOG_PARTS ? ranim_load(id, z) : NULL;
    if (!r) return;
    r->a.t.touchy = 0;
    anim_set_frame(&r->a, 1);
    d->art[d->nart++] = r;
}

static void dialog_add_button(dialog *d, int id, int value)
{
    pbutton *b = d->nbutton < DIALOG_PARTS ? pbutton_new(id, d->z + 3) : NULL;
    if (!b) return;
    b->dlg = d;
    b->value = value;
    anim_set_frame(&b->r->a, 1);
    d->button[d->nbutton++] = b;
}

static dialog *dialog_new(int id, int z)
{
    dialog *d = calloc(1, sizeof *d);
    d->z = z;
    dialog_add_art(d, id, z);
    d->cover.cls = &dialog_cover_class;
    d->cover.name = "RDialog cover";
    d->cover.box.x1 = CF5_SCREEN_W + 2 * SCENE_VIEW_X;
    d->cover.box.y1 = CF5_SCREEN_H + 2 * SCENE_VIEW_Y;
    d->cover.z = z + 2;
    d->cover.visible = d->cover.touchy = 1;
    scene_add(&SC, &d->cover);
    open_dialogs++;
    return d;
}

static void dialog_free(dialog *d)
{
    if (!d) return;
    for (int i = 0; i < d->nart; i++) ranim_free(d->art[i]);
    for (int i = 0; i < d->nbutton; i++) pbutton_free(d->button[i]);
    if (d->cover.scene) scene_remove(d->cover.scene, &d->cover);
    open_dialogs--;
    free(d);
}

static int dialog_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    dialog *d = dialog_new(arg_int(argc, argv, 0, 0), arg_int(argc, argv, 1, 0));
    (void)v;
    d->obj = o;
    o->data = d;
    return 0;
}

static void dialog_destroy(vm *v, vm_obj *o) { (void)v; dialog_free(o->data); o->data = NULL; }

static int dialog_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    dialog *d = o->data;
    (void)v;
    if (!d) return VM_OK;
    if (strcmp(m, "setScreenCursor") == 0) return set_cursors(&d->cover.cursor, &d->cover.grab, argc > 1 ? 1 : argc, argv);
    if (strcmp(m, "addGraphic") == 0) { dialog_add_art(d, arg_int(argc, argv, 0, 0), d->z + 1); return VM_OK; }
    if (strcmp(m, "addButton") == 0) { dialog_add_button(d, arg_int(argc, argv, 0, 0), arg_int(argc, argv, 1, 0)); return VM_OK; }
    return VM_UNKNOWN;
}

static int dialog_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    (void)v; (void)o; (void)val;
    return strcmp(p, "buttonPressed") == 0 || is_handler(p) ? VM_PROP_STORE : VM_UNKNOWN;
}

static int dialog_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    dialog *d = o->data;
    (void)v; (void)argc; (void)argv;
    if (strcmp(p, "buttonPressed") == 0 || is_handler(p)) return VM_PROP_STORE;
    if (strcmp(p, "selectedButton") == 0) {
        if (d && d->has_selected) val_int(out, d->selected); else val_str(out, "");
        return VM_OK;
    }
    return VM_UNKNOWN;
}

static const vm_class c_dialog = { "RDialog", dialog_create, dialog_destroy, dialog_play, dialog_set, dialog_get, NULL };

/* ---------------------------------------------------------------- the quit dialog */

/* app_ShowPauseDialog, from Laptrap's quit button and the Esc key: the scene is told "paused", then the
 * script's quit or "resumed". */
static dialog *quit_dialog;
static int quit_wanted;

int natives_quit_wanted(void) { return quit_wanted; }

static void quit_answered(void *who, int answer)  /* app_OnPauseDialogClosed */
{
    (void)who;
    dialog_free(quit_dialog);
    quit_dialog = NULL;
    if (answer == 0x1011) {
        fire_ports("exittingGame");
        quit_wanted = 1;
        return;
    }
    fire_ports("resumed");
    gtimers_disable(4, -1);
    quit_release_movie();
}

static dialog *yes_no_dialog(int picture, int z, void (*done)(void *, int), void *who)
{
    dialog *d = dialog_new(picture, z);
    d->done = done;
    d->who = who;
    d->cover.cursor = d->cover.grab = 4061;
    dialog_add_art(d, 0x100f, z + 1);
    dialog_add_button(d, 0x1011, 0x1011);
    dialog_add_button(d, 0x1012, 0x1012);
    return d;
}

static void quit_ask(void)
{
    int over;
    if (quit_dialog) return;
    fire_ports("paused");
    gtimers_disable(4, 1);
    over = quit_hold_movie();
    quit_dialog = yes_no_dialog(0x101a, 20000, quit_answered, NULL);
    if (over) dialog_add_art(quit_dialog, QUIT_BACKDROP, 20000 - 1);
}

/* ---------------------------------------------------------------- RLapTrap */

/* RLapTrap z [location]: Laptrap opened up, a set of pages: its menu, options, the practice activities,
 * the map, the levels, the ClueFinders Club and the credits. It tells the script "closed", or "locationSelected"
 * with selectedLocation. The z of its parts are its own plus 1 the area around it, 2 the page, 4 the
 * buttons, 5 a question. A page that fills the screen has its own palette, and what lies under it is not
 * drawn (twSetZDepth). What a button does waits for the next update, as it often frees the button. */
enum { LT_NONE, LT_PAGE, LT_CLOSE, LT_GO, LT_SOUND, LT_OPTION, LT_QUIT, LT_ITEM, LT_MOVIE, LT_LEVEL, LT_AUTO, LT_TOGGLE };
enum { LP_MENU, LP_OPTIONS, LP_PRACTICE, LP_MAP, LP_LEVELS, LP_CREDITS1, LP_CREDITS_SECRET, LP_CREDITS2, LP_CREDITS3,
       LP_CLUB, LP_CLUB1, LP_CLUB2, LP_CLUB3, LP_CLUB4, LP_CLUB5, LP_CLUB6 };  /* laptrap_State0 to 15 */

typedef struct { trinket t; int fn, arg; } lt_spot;
#define LT_BUTTONS 64
typedef struct laptrap {
    vm_obj *obj;
    int z, here, page, selected;
    int fn, arg;              /* what the last click asked for */
    lt_spot outside, spot;
    ranim *art[4];
    int nart;
    pbutton *btn[LT_BUTTONS];
    int nbtn;
    rtext *name;
    dialog *ask;              /* "change the level?" */
    int ask_area, ask_level;
    unsigned changed;         /* areas whose level was changed on this page: not asked again */
    int sound, sound_next;    /* playing, and what follows it */
    uint32_t idle_at;
    char typed[12];
    int all_places;           /* the map with everything on it */
    rmovie *movie;
} laptrap;
static laptrap *lap;

static void lt_spot_down(trinket *t, int x, int y)
{
    (void)x; (void)y;
    if (lap) { lap->fn = ((lt_spot *)t)->fn; lap->arg = ((lt_spot *)t)->arg; }
}
static const trinket_class lt_spot_class = { NULL, NULL, NULL, lt_spot_down, NULL };

static int lt_prop(const char *p)
{
    char name[96];
    const value *x;
    world_name(name, sizeof name, p, NULL);
    x = vm_var_get(V, name);
    return x && x->t != VAL_NONE ? (int)val_num(x) : 0;
}

static void lt_set_prop(const char *p, int n)
{
    char name[64];
    value x;
    memset(&x, 0, sizeof x);
    val_int(&x, n);
    world_name(name, sizeof name, p, NULL);
    vm_var_set(V, name, &x);
}

static void lt_stop_sound(laptrap *l)
{
    if (l->sound) mixer_stop_tag(l->sound);
    l->sound = 0;
    l->idle_at = NOW + 7000;
}

static void lt_play(laptrap *l, int id, int next)  /* laptrap_PlaySoundThen */
{
    lt_stop_sound(l);
    l->sound_next = next;
    if (soundbank_play(id) >= 0) l->sound = id;
    if (vm_trace) vm_log("RLapTrap plays %d%s\n", id, l->sound ? "" : " (no sound)");
}

static void lt_spot_add(laptrap *l, lt_spot *s, int x0, int y0, int x1, int y1, int dz, int fn, int arg)
{
    s->t.cls = &lt_spot_class;
    s->t.name = "RLapTrap spot";
    s->t.box.x0 = x0; s->t.box.y0 = y0; s->t.box.x1 = x1; s->t.box.y1 = y1;
    s->t.z = l->z + dz;
    s->t.visible = s->t.touchy = 1;
    s->fn = fn;
    s->arg = arg;
    scene_add(&SC, &s->t);
}

static void lt_clear(laptrap *l)  /* dumpTrinkets(2) */
{
    for (int i = 0; i < l->nart; i++) ranim_free(l->art[i]);
    for (int i = 0; i < l->nbtn; i++) pbutton_free(l->btn[i]);
    l->nart = l->nbtn = 0;
    if (l->name) { scene_remove(&SC, &l->name->t); free(l->name->text); free(l->name); l->name = NULL; }
    if (l->spot.t.scene) scene_remove(&SC, &l->spot.t);
}

static void lt_cover(laptrap *l, int on)
{
    static const rect all = { 0, 0, CF5_SCREEN_W, CF5_SCREEN_H };
    if (!on && SC.covered) scene_pal_due = 1;
    SC.covered = on;
    SC.cover_z = l->z;
    scene_invalidate_screen(&SC, &all);
}

static void lt_picture(laptrap *l, int id, int x, int y, int dz)
{
    ranim *r = l->nart < 4 ? ranim_load(id, l->z + dz) : NULL;
    if (!r) return;
    if (x != 11111) r->a.reg_x = x;
    if (y != 11111) r->a.reg_y = y;
    anim_set_frame(&r->a, 1);
    r->a.t.touchy = dz == 2;  /* clicks on the page go no further */
    l->art[l->nart++] = r;
}

static void lt_page(laptrap *l, int id, int covers)  /* laptrap_CreateAnimPart */
{
    size_t size;
    void *raw = covers ? load_res("RRGB", id, &size) : NULL;
    lt_picture(l, id, 11111, 11111, 2);
    lt_cover(l, covers);
    if (raw) {
        static plat_rgb pal[256];
        rrgb_to_palette(raw, size, pal);
        palette_to_screen(pal, 256);
        free(raw);
        plat_set_palette(0, 256, pal);
        scene_pal_due = 0;
    } else if (covers) scene_pal_due = 1;
}

static void lt_hit(pbutton *b);

static pbutton *lt_add(laptrap *l, pbutton *b, int up, int fn, int arg)
{
    if (!b) return NULL;
    if (l->nbtn == LT_BUTTONS) { pbutton_free(b); return NULL; }
    b->hit = lt_hit;
    b->up = up;
    b->down = up + 1;
    b->fn = fn;
    b->arg = arg;
    anim_set_frame(&b->r->a, up);
    l->btn[l->nbtn++] = b;
    return b;
}

static void lt_button_at(laptrap *l, int id, int x, int y, int fn, int arg)
{
    pbutton *b = lt_add(l, pbutton_new(id, l->z + 4), 1, fn, arg);
    if (!b) return;
    b->click_sound = 11;
    if (x != 11111) anim_offset(&b->r->a, x - b->r->a.reg_x, y - b->r->a.reg_y);
}

static void lt_button(laptrap *l, int id, int fn, int arg) { lt_button_at(l, id, 11111, 11111, fn, arg); }

/* the way to a place; where one is already, it only closes */
static void lt_go_button_at(laptrap *l, int id, int x, int y, int area)
{
    if (l->here == area) lt_button_at(l, id, x, y, LT_CLOSE, 0);
    else lt_button_at(l, id, x, y, LT_GO, area);
}

/* MapButton: frames 1 and 2, or 3 and 4 for the place one is in */
static void lt_map_button(laptrap *l, int id, int dz, int place, int fn, int arg)
{
    lt_add(l, pbutton_new(id, l->z + dz), place == l->here ? 3 : 1, fn, arg);
}

static void lt_place(laptrap *l, int id, int area, int place)
{
    if (l->here == area) lt_map_button(l, id, 4, place, LT_CLOSE, 0);
    else lt_map_button(l, id, 4, place, LT_GO, area);
}

/* the ten activities, down the pages of practice and levels: y of the practice button, the level buttons,
 * the check box and the mark on the one being played (laptrap_State2, laptrap_State4) */
static const struct { int area, practice, level, box, mark; } lt_rows[10] = {
    { 4, 136, 120, 117, 116 }, { 1, 155, 141, 139, 137 }, { 13, 174, 163, 160, 158 }, { 6, 193, 183, 181, 179 },
    { 7, 244, 226, 224, 222 }, { 2, 263, 247, 245, 243 }, { 14, 282, 269, 266, 264 }, { 15, 333, 315, 313, 311 },
    { 5, 352, 336, 334, 332 }, { 3, 403, 387, 385, 383 } };

static int lt_level_frame(int area, int level)
{
    const area_record *r = &player.area[area];
    return r->color[level] * 16 + level * 4 - 3 + (r->level == level ? 2 : 0);
}

static void lt_levels(laptrap *l)  /* laptrap_State4 */
{
    static const int ids[2] = { 0x123, 0x124 };
    rtext *t;
    lt_page(l, 0x105, 1);
    t = l->name = label_new(!lt_prop("inGame") ? "Practice Mode" : current_player ? current_player->name : "", l->z + 4);
    t->color = 10;
    t->center = 1;
    t->font = font_named("Arial", 0, 14);
    t->t.box.x0 = 0x15c; t->t.box.y0 = 0x18; t->t.box.x1 = 0x21f; t->t.box.y1 = 0x28;
    scene_invalidate(&SC, &t->t.box);
    l->changed = 0;
    for (int k = 0; k < 2; k++) {
        /* 40 level buttons from one picture and 10 check boxes from another: each read once */
        size_t size;
        void *data = load_res("ASEQ", ids[k], &size);
        for (int i = 0; data && i < 10; i++) {
            int area = lt_rows[i].area;
            for (int level = 1; level <= (k ? 1 : 4); level++) {
                void *copy = malloc(size);
                pbutton *b;
                if (!copy) break;
                memcpy(copy, data, size);
                b = pbutton_of(ranim_from(copy, size, ids[k], l->z + 4));
                if (!k) lt_add(l, b, lt_level_frame(area, level), LT_LEVEL, area * 8 + level);
                else if (lt_add(l, b, player.area[area].auto_level ? 1 : 2, LT_AUTO, area)) b->down = 3 - b->up;
                if (b) anim_offset(&b->r->a, (k ? 600 : 446 + 24 * (level - 1)) - b->r->a.reg_x,
                                   (k ? lt_rows[i].box : lt_rows[i].level) - b->r->a.reg_y);
            }
        }
        free(data);
    }
    for (int i = 0; i < 10; i++)
        if (lt_rows[i].area == l->here) { lt_picture(l, 0x15b, 11111, 11111, 4); lt_picture(l, 0x15a, 21, lt_rows[i].mark, 4); }
    lt_button(l, 11, LT_PAGE, LP_MENU);
    if (!lt_prop("inGame")) lt_button(l, 0x126, LT_PAGE, LP_PRACTICE);
    if (!lt_prop("seenProgressLevels")) lt_play(l, 0x113, 0);
    lt_set_prop("seenProgressLevels", 1);
}

static void lt_map(laptrap *l)  /* laptrap_State3 */
{
    static const struct { int id, area; } place[] = {
        { 0xdf, 2 }, { 0xe7, 4 }, { 0xe1, 13 }, { 0xe8, 5 }, { 0xea, 14 }, { 0xdd, 11 }, { 0xde, 1 }, { 0xe0, 3 },
        { 0xe2, 17 }, { 0xe3, 18 }, { 0xe5, 19 }, { 0xe6, 20 }, { 0xe9, 6 }, { 0xeb, 21 }, { 0xec, 22 },
        { 0xee, 23 }, { 0xef, 24 } };
    lt_button(l, 11, LT_PAGE, LP_MENU);
    if (!l->all_places && (l->here == 7 || l->here == 15)) {
        /* in the volcano there is no way out but its own */
        lt_page(l, 0xb6, 1);
        lt_map_button(l, 0xf0, 4, l->here, LT_CLOSE, 0);
        lt_spot_add(l, &l->spot, 0, 0, 640, 480, 3, LT_SOUND, 0xdd);
    } else {
        lt_page(l, 0xb5, 1);
        for (size_t i = 0; i < sizeof place / sizeof *place; i++)
            if (l->all_places || player.area[place[i].area].visited > 0) lt_place(l, place[i].id, place[i].area, place[i].area);
        if (l->all_places) {
            lt_place(l, 0xf2, 7, 0);
            lt_place(l, 0xf3, 15, 0);
            lt_map_button(l, 0xfa, 6, 0, LT_GO, 27);
            for (int i = 1; i <= 4; i++) lt_map_button(l, 0xf3 + i, 6, 0, LT_ITEM, i);
            lt_map_button(l, 0xf8, 6, 0, LT_MOVIE, 0);
        }
    }
    if (!lt_prop("seenMap")) lt_play(l, 0xbf, 0);
    lt_set_prop("seenMap", 1);
}

static void lt_toggle(laptrap *l, int id, int on, int x, int y, int option)
{
    pbutton *b = lt_add(l, pbutton_new(id, l->z + 4), on ? 3 : 1, LT_TOGGLE, option);
    if (!b) return;
    b->click_sound = 11;
    if (x != 11111) anim_offset(&b->r->a, x - b->r->a.reg_x, y - b->r->a.reg_y);
}

static void lt_open_page(laptrap *l, int page)
{
    static const uint8_t club[6] = { 0x48, 0x49, 0x4b, 0x4a, 0x4c, 0x4d };  /* laptrap_State10 to 15 */
    int off;
    l->page = page;
    lt_clear(l);
    lt_stop_sound(l);
    switch (page) {
    case LP_MENU:
        lt_page(l, 0x15, 0);
        lt_button(l, 0x33, LT_QUIT, 0);
        lt_button(l, 0x34, LT_CLOSE, 0);
        lt_go_button_at(l, 0x35, 11111, 11111, 26);
        lt_button(l, 0x36, LT_PAGE, LP_OPTIONS);
        if (lt_prop("inGame")) lt_button(l, 0x37, LT_PAGE, LP_MAP);
        else lt_button(l, 0x38, LT_PAGE, LP_PRACTICE);
        lt_button(l, 0x39, LT_PAGE, LP_CLUB);
        lt_button(l, 0x3a, LT_PAGE, LP_LEVELS);
        lt_button(l, 0x3b, LT_PAGE, LP_CREDITS1);
        if (!lt_prop("inGame") && !lt_prop("seenLapTrapInPractice")) {
            lt_play(l, 0x21, 0);
            lt_set_prop("seenLapTrapInPractice", 1);
        }
        break;
    case LP_OPTIONS:
        lt_page(l, 0x13c, 1);
        off = lt_prop("isBackgroundMusicOff") != 0;
        lt_toggle(l, 0x14b, !off, 11111, 11111, 0);
        lt_toggle(l, 0x14c, off, 11111, 11111, 1);
        off = lt_prop("areBackgroundAnimationsOff") != 0;
        lt_toggle(l, 0x14b, !off, 0x11c, 0x13a, 2);
        lt_toggle(l, 0x14c, off, 0x151, 0x13a, 3);
        lt_button(l, 11, LT_PAGE, LP_MENU);
        break;
    case LP_PRACTICE:
        lt_page(l, 0x8d, 1);
        for (int i = 0; i < 10; i++) lt_go_button_at(l, 0xa1, 0xa9, lt_rows[i].practice, lt_rows[i].area);
        lt_button(l, 11, LT_PAGE, LP_MENU);
        lt_button(l, 0xa2, LT_PAGE, LP_LEVELS);
        lt_go_button_at(l, 0xa3, 11111, 11111, 26);
        break;
    case LP_MAP: lt_map(l); break;
    case LP_LEVELS: lt_levels(l); break;
    case LP_CREDITS1:
        lt_page(l, 0x79, 1);
        lt_button(l, 0x84, LT_PAGE, LP_CREDITS2);
        lt_button(l, 11, LT_PAGE, LP_MENU);
        lt_spot_add(l, &l->spot, 0x41, 0x134, 0x47, 0x13a, 4, LT_PAGE, LP_CREDITS_SECRET);
        break;
    case LP_CREDITS_SECRET:
        lt_page(l, 999, 1);
        lt_spot_add(l, &l->spot, 0, 0, 672, 512, 4, LT_PAGE, LP_CREDITS1);
        break;
    case LP_CREDITS2:
        lt_page(l, 0x7a, 1);
        lt_button(l, 0x83, LT_PAGE, LP_CREDITS1);
        lt_button(l, 0x84, LT_PAGE, LP_CREDITS3);
        lt_button(l, 11, LT_PAGE, LP_MENU);
        break;
    case LP_CREDITS3:
        lt_page(l, 0x7b, 1);
        lt_button(l, 0x83, LT_PAGE, LP_CREDITS2);
        lt_button(l, 11, LT_PAGE, LP_MENU);
        break;
    case LP_CLUB:
        lt_page(l, 0x47, 1);
        lt_button(l, 0x5b, LT_PAGE, LP_CLUB1);
        lt_button(l, 0x5c, LT_PAGE, LP_CLUB2);
        lt_button(l, 0x5d, LT_PAGE, LP_CLUB4);
        lt_button(l, 0x5e, LT_PAGE, LP_CLUB3);
        lt_button(l, 0x5f, LT_PAGE, LP_CLUB5);
        lt_button(l, 0x60, LT_PAGE, LP_CLUB6);
        lt_button_at(l, 11, 0x247, 0x17, LT_PAGE, LP_MENU);
        lt_spot_add(l, &l->spot, 0xe6, 0x5a, 0x140, 0xbe, 4, LT_PAGE, LP_MENU);
        break;
    default:
        lt_page(l, club[page - LP_CLUB1], 1);
        lt_button(l, 0x61, LT_PAGE, LP_CLUB);
        break;
    }
}

static void lt_show_level(laptrap *l, int area, int level)  /* laptrap_ShowCurrentLevel */
{
    player_set_level(area, level);
    l->changed |= 1u << area;
    for (int i = 0; i < l->nbtn; i++) {
        pbutton *b = l->btn[i];
        if (b->fn != LT_LEVEL || b->arg / 8 != area) continue;
        b->up = lt_level_frame(area, b->arg % 8);
        b->down = b->up + 1;
        anim_set_frame(&b->r->a, b->up);
    }
}

static void lt_level_answered(void *who, int answer)
{
    laptrap *l = who;
    dialog_free(l->ask);
    l->ask = NULL;
    if (answer == 0x1011) lt_show_level(l, l->ask_area, l->ask_level);
}

/* bigOle_OnLevelButton: a puzzle that is under way would start again, so it asks first */
static void lt_pick_level(laptrap *l, int area, int level)
{
    int ask = 0;
    if (player.area[area].level == level) return;
    if (!(l->changed & 1u << area)) {
        if (area == 13) ask = player.area[area].visited > 0 && !lt_prop("IMASolved") ? 0x101e : 0;
        else if (area == 14) ask = player.area[area].visited > 0 && !lt_prop("WMASolved") ? 0x101e : 0;
        else if (l->here == area) {
            const char *done = area == 1 ? "IBASolved" : area == 4 ? "WBASolved" : area == 7 ? "VBASolved" : area == 15 ? "VMASolved" : NULL;
            ask = done && lt_prop(done) ? 0 : 0x101d;
        }
    }
    if (!ask) { lt_show_level(l, area, level); return; }
    l->ask_area = area;
    l->ask_level = level;
    l->ask = yes_no_dialog(ask, l->z + 5, lt_level_answered, l);
}

static void lt_option(int option)  /* laptrap_SetMusicOption */
{
    if (option < 2) music_enable(option == 0);
    lt_set_prop(option < 2 ? "isBackgroundMusicOff" : "areBackgroundAnimationsOff", option & 1);
}

static void lt_hit(pbutton *b)
{
    laptrap *l = lap;
    if (!l) return;
    if (b->fn == LT_TOGGLE) {  /* toggleGroup_OnButtonUp */
        if (b->up == 3) return;
        for (int i = 0; i < l->nbtn; i++) {
            pbutton *o = l->btn[i];
            if (o->fn != LT_TOGGLE || o->arg / 2 != b->arg / 2) continue;
            o->up = o == b ? 3 : 1;
            o->down = o->up + 1;
            anim_set_frame(&o->r->a, o->up);
        }
        lt_option(b->arg);
        return;
    }
    if (b->fn == LT_AUTO) {
        area_record *r = &player.area[b->arg];
        r->auto_level = !r->auto_level;
        b->up = r->auto_level ? 1 : 2;
        b->down = 3 - b->up;
        anim_set_frame(&b->r->a, b->up);
        return;
    }
    l->fn = b->fn;
    l->arg = b->arg;
}

static void laptrap_update(void)
{
    laptrap *l = lap;
    int fn, arg;
    if (!l) return;
    if (l->movie) {
        if (l->movie->on) return;
        rmovie_free(l->movie);
        l->movie = NULL;
        lt_open_page(l, l->page);  /* the page's palette again */
    }
    fn = l->fn;
    arg = l->arg;
    l->fn = LT_NONE;
    if (fn == LT_PAGE) lt_open_page(l, arg);
    else if (fn == LT_CLOSE) fire(l->obj, "closed");
    else if (fn == LT_GO) { l->selected = arg; fire(l->obj, "locationSelected"); }
    else if (fn == LT_SOUND) lt_play(l, arg, 0);
    else if (fn == LT_QUIT) quit_ask();
    else if (fn == LT_ITEM) player_item(arg, 1);
    else if (fn == LT_LEVEL) lt_pick_level(l, arg / 8, arg % 8);
    else if (fn == LT_MOVIE) { l->movie = rmovie_new("MVClosing.smk", 16, 16, 1, NULL, NULL); rmovie_start(l->movie); return; }
    if (l->sound && !mixer_busy(l->sound)) {
        int next = l->sound_next;
        l->sound = 0;
        if (next) lt_play(l, next, 0);
    }
    /* laptrap_PickIdle: after 7 seconds of silence, one of three things to say */
    if ((int32_t)(NOW - l->idle_at) > 0) {
        if (l->sound) l->idle_at = NOW + 7000;
        else lt_play(l, rand_between(1, 3), 0);
    }
}

/* RLapTrap::keyDown: letters are its own; they are gathered for a word that opens the whole map */
static int laptrap_key(const char *key)
{
    static const char word[] = "loveless";
    laptrap *l = lap;
    size_t n;
    char c = key[0];
    if (!l || key[1]) return 0;
    if (c >= 'A' && c <= 'Z') c += 32;
    if (c < 'a' || c > 'z') return 0;
    n = strlen(l->typed);
    if (n == sizeof word - 1) { memmove(l->typed, l->typed + 1, n); n--; }
    l->typed[n] = c;
    l->typed[n + 1] = 0;
    if (strcmp(l->typed, word) == 0) { l->all_places = 1; if (l->page == LP_MAP) { l->fn = LT_PAGE; l->arg = LP_MAP; } }
    return 1;
}

static int laptrap_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    laptrap *l = calloc(1, sizeof *l);
    char b[48];
    const char *where = arg_text(argc, argv, 1, b, sizeof b), *seen;
    int first;
    (void)v;
    l->obj = o;
    l->z = arg_int(argc, argv, 0, 0);
    l->here = area_arg(where);
    o->data = l;
    lap = l;
    lt_spot_add(l, &l->outside, 0, 0, CF5_SCREEN_W + 2 * SCENE_VIEW_X, CF5_SCREEN_H + 2 * SCENE_VIEW_Y, 1, LT_CLOSE, 0);
    lt_open_page(l, lt_prop("inGame") ? LP_MENU : LP_PRACTICE);
    seen = lt_prop("inGame") ? "seenLapTrapInGame" : "seenChooseActivity";
    first = !lt_prop(seen);
    lt_play(l, 0x1f, !first ? 0 : lt_prop("inGame") ? 0x20 : 0x97);
    lt_set_prop(seen, 1);
    return 0;
}

static void laptrap_destroy(vm *v, vm_obj *o)
{
    laptrap *l = o->data;
    (void)v;
    if (!l) return;
    if (l->movie) rmovie_free(l->movie);
    if (l->ask) dialog_free(l->ask);
    lt_stop_sound(l);
    lt_clear(l);
    scene_remove(&SC, &l->outside.t);
    lt_cover(l, 0);
    if (lap == l) lap = NULL;
    free(l);
    o->data = NULL;
}

static int laptrap_member(const char *p) { return strcmp(p, "closed") == 0 || strcmp(p, "locationSelected") == 0 || is_handler(p); }

static int laptrap_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    (void)v; (void)o; (void)val;
    return laptrap_member(p) ? VM_PROP_STORE : VM_UNKNOWN;
}

static int laptrap_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    const laptrap *l = o->data;
    (void)v; (void)argc; (void)argv;
    if (laptrap_member(p)) return VM_PROP_STORE;
    if (l && strcmp(p, "selectedLocation") == 0) { val_str(out, area_name(l->selected)); return VM_OK; }
    return VM_UNKNOWN;
}

static const vm_class c_laptrap = { "RLapTrap", laptrap_create, laptrap_destroy, NULL, laptrap_set, laptrap_get, NULL };
/* ---------------------------------------------------------------- RKbdInp */

/* RKbdInp !: "keyPressed" for each key, whose name is then its "key" (get_key: a character as itself, the
 * others by name: Backspace, Enter, PageUp, Up, Esc, Ctrl-R ...). The window has one key handler. */
static vm_obj *kbd;
static char kbd_key[16];

static void kbd_press(const char *key)
{
    if (open_dialogs || laptrap_key(key)) return;
    if (!kbd) { if (strcmp(key, "Esc") == 0) quit_ask(); return; }  /* app_OnKeyDown */
    snprintf(kbd_key, sizeof kbd_key, "%s", key);
    fire(kbd, "keyPressed");
}

static int kbd_create(vm *v, vm_obj *o, int argc, const value *argv) { (void)v; (void)argc; (void)argv; kbd = o; return 0; }
static void kbd_destroy(vm *v, vm_obj *o) { (void)v; if (kbd == o) kbd = NULL; }
static int kbd_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    (void)v; (void)o; (void)val;
    return strcmp(p, "keyPressed") == 0 || is_handler(p) ? VM_PROP_STORE : VM_UNKNOWN;
}
static int kbd_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    (void)v; (void)o; (void)argc; (void)argv;
    if (strcmp(p, "keyPressed") == 0 || is_handler(p)) return VM_PROP_STORE;
    if (strcmp(p, "key") == 0) { val_str(out, kbd_key); return VM_OK; }
    return VM_UNKNOWN;
}

static const vm_class c_kbdinp = { "RKbdInp", kbd_create, kbd_destroy, NULL, kbd_set, kbd_get, NULL };

/* ---------------------------------------------------------------- RSelList */

/* RSelList x y w h (decomp: 179000-182000): a sorted list of names, one highlighted, that also takes typing.
 * Typed letters find the first entry that starts with them; when none does they become a new entry. */
#define SL_MAX 99
#define SL_LEN 16
enum { SL_BROWSE, SL_MATCH, SL_NEW, SL_EXPLICIT };  /* entryIsNew's field: 2 and 3 answer 1 */
typedef struct sellist {
    trinket t;
    vm_obj *obj;
    char entry[SL_MAX][SL_LEN + 1];
    int count, hl, top, vis;
    int state, valid;
    char typed[SL_LEN + 1];
    char deleted[SL_LEN + 1];
    int has_deleted;
    int font;
    int c_list, c_hl, c_normal, c_matched, c_selected;
    uint32_t click_ms;
    int click_line;
} sellist;
static int dbl_clicks;  /* SetDoubleClicksEnabled */

/* The on-screen keyboard is the port's own: the game expects a PC keyboard and the PS2 has a pad. It shows
 * while a name is being typed (New opens it), on the empty map to the right of the parchment, and sends the
 * keys RKbdInp would, so the script and the list work unchanged. */
#define KB_X 512
#define KB_Y 84
#define KB_W 23
#define KB_H 27
#define KB_KEYS 38
static struct { trinket t; sellist *l; int down; } kb;

static rect kb_cell(int i)
{
    rect r;
    r.x0 = KB_X + (i < 36 ? i % 6 * KB_W : (i - 36) * 3 * KB_W);
    r.y0 = KB_Y + (i < 36 ? i / 6 : 6) * KB_H;
    r.x1 = r.x0 + (i < 36 ? KB_W : 3 * KB_W);
    r.y1 = r.y0 + KB_H;
    return r;
}

static const char *kb_label(int i, char *b)
{
    if (i >= 36) return i == 36 ? "Space" : "Erase";
    b[0] = (char)(i < 26 ? 'A' + i : '0' + i - 26);
    b[1] = 0;
    return b;
}

static void fill_rect(uint8_t *fb, const rect *clip, int x0, int y0, int x1, int y1, int c)
{
    if (x0 < clip->x0) x0 = clip->x0;
    if (y0 < clip->y0) y0 = clip->y0;
    if (x1 > clip->x1) x1 = clip->x1;
    if (y1 > clip->y1) y1 = clip->y1;
    for (; y0 < y1 && x0 < x1; y0++) memset(fb + y0 * CF5_SCREEN_W + x0, c, (size_t)(x1 - x0));
}

static void kb_paint(trinket *t, uint8_t *fb, const rect *clip, int dx, int dy)
{
    const nfnt *f = font_get(4108);
    (void)t;
    for (int i = 0; i < KB_KEYS; i++) {
        rect r = kb_cell(i);
        char b[2];
        const char *s = kb_label(i, b);
        fill_rect(fb, clip, r.x0 - dx, r.y0 - dy, r.x1 - dx, r.y1 - dy, kb.l->c_normal);
        fill_rect(fb, clip, r.x0 - dx + 1, r.y0 - dy + 1, r.x1 - dx - 1, r.y1 - dy - 1, kb.down == i ? kb.l->c_hl : kb.l->c_list);
        if (f) {
            int w = nfnt_text_width(f, s, strlen(s));
            nfnt_draw(f, fb, clip, (r.x0 + r.x1 - w) / 2 - dx, (r.y0 + r.y1 + f->ascent - f->descent) / 2 - dy, s, strlen(s),
                      (uint8_t)(kb.down == i ? kb.l->c_selected : kb.l->c_normal));
        }
    }
}

static void kb_mouse_down(trinket *t, int x, int y)
{
    for (int i = 0; i < KB_KEYS; i++) {
        rect r = kb_cell(i);
        char b[2] = "";
        if (x < r.x0 || x >= r.x1 || y < r.y0 || y >= r.y1) continue;
        kb.down = i;
        scene_invalidate(&SC, &t->box);
        /* small letters: the list makes the first of each word a capital */
        kb_label(i, b);
        if (i < 26) b[0] = (char)(b[0] + 32);
        kbd_press(i == 36 ? " " : i == 37 ? "Backspace" : b);
        return;
    }
}

static void kb_mouse_up(trinket *t, int x, int y) { (void)x; (void)y; kb.down = -1; scene_invalidate(&SC, &t->box); }

static const trinket_class kb_class = { kb_paint, NULL, NULL, kb_mouse_down, kb_mouse_up };

static void sl_changed(sellist *l)
{
    scene_invalidate(&SC, &l->t.box);
    if (kb.l == l) trinket_set_visible(&kb.t, kbd && l->state != SL_BROWSE && !plat_is_pc());
}

static int sl_line_height(const sellist *l)
{
    const nfnt *f = font_get(l->font);
    return f ? f->ascent + f->descent + f->leading : 1;
}

/* sellist_Paint */
static void sl_paint(trinket *t, uint8_t *fb, const rect *clip, int dx, int dy)
{
    sellist *l = (sellist *)t;
    const nfnt *f = font_get(l->font);
    int lh = sl_line_height(l), x = t->box.x0 - dx, y = t->box.y0 - dy;
    fill_rect(fb, clip, clip->x0, clip->y0, clip->x1, clip->y1, l->c_list);
    if (!f) return;
    for (int i = l->top; i < l->count && i < l->top + l->vis; i++) {
        const char *s = l->entry[i];
        int base = y + (i - l->top + 1) * lh, c = l->c_normal;
        if (i == l->hl) {
            fill_rect(fb, clip, x, base - lh + f->descent, x + t->box.x1 - t->box.x0, base + f->descent, l->c_hl);
            c = l->state == SL_BROWSE || l->state == SL_MATCH ? l->c_selected : l->c_matched;
        }
        nfnt_draw(f, fb, clip, x + 10, base, s, strlen(s), (uint8_t)c);
        if (i == l->hl && l->state == SL_MATCH) nfnt_draw(f, fb, clip, x + 10, base, l->typed, strlen(l->typed), (uint8_t)l->c_matched);
    }
}

static void sl_mouse_down(trinket *t, int x, int y)
{
    sellist *l = (sellist *)t;
    const nfnt *f = font_get(l->font);
    int line = f ? (y - t->box.y0 - f->descent) / sl_line_height(l) : 0, twice;
    (void)x;
    if (l->state != SL_BROWSE && l->state != SL_MATCH) return;
    if (line < 0 || line >= l->vis || l->top + line >= l->count) return;
    twice = dbl_clicks && l->click_line == l->top + line && NOW - l->click_ms < 500;  /* Windows' own default time */
    l->click_ms = NOW;
    l->click_line = twice ? -1 : l->top + line;
    l->hl = l->top + line;
    l->state = SL_BROWSE;
    l->typed[0] = 0;
    sl_changed(l);
    if (twice) fire(l->obj, "entrySelected");
}

static const trinket_class sellist_class = { sl_paint, NULL, NULL, sl_mouse_down, NULL };

static void sl_insert(sellist *l, int at, const char *s)
{
    memmove(l->entry[at + 1], l->entry[at], (size_t)(l->count - at) * sizeof l->entry[0]);
    snprintf(l->entry[at], sizeof l->entry[0], "%s", s);
    l->count++;
}

static void sl_remove(sellist *l, int at)
{
    l->count--;
    memmove(l->entry[at], l->entry[at + 1], (size_t)(l->count - at) * sizeof l->entry[0]);
}

static void sl_clamp_top(sellist *l)
{
    if (l->top > l->count - l->vis) l->top = l->count - l->vis;
    if (l->top < 0) l->top = 0;
}

/* when the highlight left the window, or the list became too short for it: put it in the middle */
static void sl_show_highlight(sellist *l)
{
    if (l->hl >= l->top && l->hl < l->top + l->vis && l->top <= l->count - l->vis) return;
    l->top = l->hl - l->vis / 2;
    sl_clamp_top(l);
}

static int sl_is_other(const sellist *l, const char *s)
{
    for (int i = 0; i < l->count; i++) if (i != l->hl && strcmp(l->entry[i], s) == 0) return 1;
    return 0;
}

/* play_addChar's RESULT: 0 taken, 1 the name is full, 2 a space first, 3 two spaces, 4 the list is full */
static int sl_add_char(sellist *l, char c)
{
    size_t n = strlen(l->typed);
    int i;
    if (n == SL_LEN) return 1;
    if (c == ' ' && n == 0) return 2;
    if (c == ' ' && l->typed[n - 1] == ' ') return 3;
    if (c >= 'a' && c <= 'z' && (n == 0 || l->typed[n - 1] == ' ')) c = (char)(c - 32);
    l->typed[n] = c;
    l->typed[n + 1] = 0;
    if (l->state == SL_BROWSE || l->state == SL_MATCH) {
        for (i = 0; i < l->count && strncmp(l->entry[i], l->typed, n + 1) < 0; i++) ;
        if (i < l->count && strncmp(l->entry[i], l->typed, n + 1) == 0) l->state = SL_MATCH;
        else if (l->count < SL_MAX) { l->state = SL_NEW; sl_insert(l, i, l->typed); }
        else { l->typed[n] = 0; return 4; }
        l->hl = i;
        sl_show_highlight(l);
        l->valid = 1;
    } else {
        strcpy(l->entry[l->hl], l->typed);
        l->valid = l->state == SL_NEW || !sl_is_other(l, l->typed);
    }
    sl_changed(l);
    return 0;
}

static void sl_delete_char(sellist *l)
{
    size_t n = strlen(l->typed);
    int i;
    if (n) l->typed[--n] = 0;
    if (l->state == SL_BROWSE) return;
    if (l->state == SL_MATCH) {
        if (!n) l->state = SL_BROWSE;
        else {
            for (i = 0; i < l->count - 1 && strncmp(l->entry[i], l->typed, n) != 0; i++) ;
            l->hl = i;
            sl_show_highlight(l);
            l->valid = l->count > 0;
        }
    } else if (!n) {
        /* nothing typed any more: the new entry goes */
        int was = l->state;
        l->state = SL_BROWSE;
        sl_remove(l, l->hl);
        if (was == SL_NEW) l->hl = l->top = 0;
        else {
            if (l->hl == l->count && l->count > 0) l->hl--;
            sl_show_highlight(l);
        }
        l->valid = l->count > 0;
    } else if (l->state == SL_NEW) {
        for (i = 0; i < l->count; i++) if (i != l->hl && strncmp(l->entry[i], l->typed, n) == 0) break;
        if (i < l->count) {
            l->state = SL_MATCH;
            sl_remove(l, l->hl);
            l->hl = l->hl < i ? i - 1 : i;
            sl_show_highlight(l);
        } else strcpy(l->entry[l->hl], l->typed);
        l->valid = 1;
    } else {
        strcpy(l->entry[l->hl], l->typed);
        l->valid = !sl_is_other(l, l->typed);
    }
    sl_changed(l);
}

static void sl_delete_entry(sellist *l)
{
    if (!l->count) return;
    l->has_deleted = l->state == SL_BROWSE || l->state == SL_MATCH;
    if (l->has_deleted) strcpy(l->deleted, l->entry[l->hl]);
    sl_remove(l, l->hl);
    l->state = SL_BROWSE;
    if (l->hl == l->count && l->count > 0) l->hl--;
    sl_show_highlight(l);
    l->typed[0] = 0;
    l->valid = l->count > 0;
    sl_changed(l);
}

static void sl_start_new(sellist *l)
{
    if (l->state == SL_EXPLICIT) return;
    if (l->state != SL_NEW) {
        if (l->count >= SL_MAX) { fire(l->obj, "listFull"); return; }
        if (l->state == SL_BROWSE) {
            l->hl = l->top = 0;
            l->typed[0] = 0;
            l->valid = 0;
        } else l->valid = strcmp(l->typed, l->entry[l->hl]) != 0;
        sl_insert(l, l->hl, l->typed);
    }
    l->state = SL_EXPLICIT;
    sl_changed(l);
}

static void sl_move(sellist *l, int d)
{
    if (l->state != SL_BROWSE || l->hl + d < 0 || l->hl + d >= l->count) return;
    l->hl += d;
    if (l->hl < l->top || l->hl >= l->top + l->vis) { l->top += d * (l->vis > 1 ? l->vis / 2 : 1); sl_clamp_top(l); }
    l->typed[0] = 0;
    sl_changed(l);
}

static void sl_scroll(sellist *l, int d)
{
    if (l->state != SL_BROWSE || !l->count) return;
    l->top += d;
    sl_clamp_top(l);
    if (l->hl < l->top) l->hl = l->top;
    if (l->hl >= l->top + l->vis) l->hl = l->top + l->vis - 1;
    sl_changed(l);
}

static int sellist_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    sellist *l = calloc(1, sizeof *l);
    (void)v;
    l->t.cls = &sellist_class;
    l->t.name = "RSelList";
    l->t.box.x0 = arg_int(argc, argv, 0, 0);
    l->t.box.y0 = arg_int(argc, argv, 1, 0);
    l->t.box.x1 = l->t.box.x0 + arg_int(argc, argv, 2, 0);
    l->t.box.y1 = l->t.box.y0 + arg_int(argc, argv, 3, 0);
    l->t.visible = l->t.touchy = 1;
    l->obj = o;
    l->vis = 3;
    l->font = 4100;
    l->click_line = -1;
    o->data = l;
    scene_add(&SC, &l->t);
    if (!kb.l) {
        rect a = kb_cell(0), b = kb_cell(KB_KEYS - 1);
        memset(&kb, 0, sizeof kb);
        kb.l = l;
        kb.down = -1;
        kb.t.cls = &kb_class;
        kb.t.name = "on-screen keyboard";
        kb.t.box.x0 = a.x0; kb.t.box.y0 = a.y0; kb.t.box.x1 = b.x1; kb.t.box.y1 = b.y1;
        kb.t.z = 900;  /* over the scene, under its dialogs (1000) */
        kb.t.touchy = 1;
        scene_add(&SC, &kb.t);
    }
    return 0;
}

static void sellist_destroy(vm *v, vm_obj *o)
{
    sellist *l = o->data;
    (void)v;
    if (!l) return;
    if (kb.l == l) { if (kb.t.scene) scene_remove(kb.t.scene, &kb.t); kb.l = NULL; }
    if (l->t.scene) scene_remove(l->t.scene, &l->t);
    free(l);
    o->data = NULL;
}

static int sellist_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    sellist *l = o->data;
    char b[64];
    if (!l) return VM_OK;
    if (strcmp(m, "addListEntry") == 0) {
        const char *s = arg_text(argc, argv, 0, b, sizeof b);
        int i = 0;
        if (l->count >= SL_MAX) return VM_OK;
        b[SL_LEN] = 0;
        while (i < l->count && strcmp(l->entry[i], s) < 0) i++;
        sl_insert(l, i, s);
        l->valid = 1;
        sl_changed(l);
        return VM_OK;
    }
    if (strcmp(m, "addChar") == 0) { vm_set_result(v, sl_add_char(l, arg_text(argc, argv, 0, b, sizeof b)[0])); return VM_OK; }
    if (strcmp(m, "deleteChar") == 0) { sl_delete_char(l); return VM_OK; }
    if (strcmp(m, "deleteEntry") == 0) { sl_delete_entry(l); return VM_OK; }
    if (strcmp(m, "startNewEntry") == 0) { sl_start_new(l); return VM_OK; }
    if (strcmp(m, "moveHighlightUp") == 0) { sl_move(l, -1); return VM_OK; }
    if (strcmp(m, "moveHighlightDown") == 0) { sl_move(l, 1); return VM_OK; }
    if (strcmp(m, "scrollListPageUp") == 0) { sl_scroll(l, -l->vis); return VM_OK; }
    if (strcmp(m, "scrollListPageDown") == 0) { sl_scroll(l, l->vis); return VM_OK; }
    return VM_UNKNOWN;
}

static int *sl_color(sellist *l, const char *p)
{
    if (strcmp(p, "listBackgroundColor") == 0) return &l->c_list;
    if (strcmp(p, "highlightedBackgroundColor") == 0) return &l->c_hl;
    if (strcmp(p, "normalTextColor") == 0) return &l->c_normal;
    if (strcmp(p, "matchedTextColor") == 0) return &l->c_matched;
    if (strcmp(p, "selectedTextColor") == 0) return &l->c_selected;
    return NULL;
}

static int sellist_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    sellist *l = o->data;
    int *c;
    (void)v;
    if (strcmp(p, "entrySelected") == 0 || strcmp(p, "listFull") == 0 || is_handler(p)) return VM_PROP_STORE;
    if (!l) return VM_OK;
    if ((c = sl_color(l, p)) != NULL) { *c = (int)val_num(val); sl_changed(l); return VM_OK; }
    if (strcmp(p, "textFontID") == 0) { l->font = (int)val_num(val); sl_changed(l); return VM_OK; }
    return trinket_set_common(&l->t, p, val);
}

static int sellist_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    sellist *l = o->data;
    int *c;
    (void)v; (void)argc; (void)argv;
    if (strcmp(p, "entrySelected") == 0 || strcmp(p, "listFull") == 0 || is_handler(p)) return VM_PROP_STORE;
    if (!l) { val_int(out, 0); return VM_OK; }
    if ((c = sl_color(l, p)) != NULL) { val_int(out, *c); return VM_OK; }
    if (strcmp(p, "entryIsValid") == 0) { val_int(out, l->valid); return VM_OK; }
    if (strcmp(p, "entryIsNew") == 0) { val_int(out, l->state == SL_NEW || l->state == SL_EXPLICIT); return VM_OK; }
    if (strcmp(p, "listIsFull") == 0) { val_int(out, l->count == SL_MAX); return VM_OK; }
    if (strcmp(p, "canDeleteChar") == 0) { val_int(out, l->state == SL_EXPLICIT || l->typed[0]); return VM_OK; }
    if (strcmp(p, "currentEntry") == 0) { val_str(out, l->valid ? l->entry[l->hl] : ""); return VM_OK; }
    if (strcmp(p, "deletedEntry") == 0) { val_str(out, l->has_deleted ? l->deleted : ""); return VM_OK; }
    return trinket_get_common(&l->t, p, out);
}

static const vm_class c_sellist = { "RSelList", sellist_create, sellist_destroy, sellist_play, sellist_set, sellist_get, NULL };

static int cmd_double_clicks(vm *v, int argc, const value *argv, value *result)
{
    (void)v;
    dbl_clicks = arg_int(argc, argv, 0, 0) != 0;
    val_int(result, 0);
    return 0;
}

/* ---------------------------------------------------------------- RPreData */

/* RPreData "CF5PLS.TXT": levels left by the assessment program, which is not part of the game's own files.
 * The port has no such program, so the file never exists. */
static int predata_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    (void)v; (void)o; (void)argc; (void)argv;
    return strcmp(m, "checkFile") == 0 || strcmp(m, "cutFile") == 0 ? VM_OK : VM_UNKNOWN;
}
static int predata_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    (void)v; (void)o; (void)argc; (void)argv;
    if (strcmp(p, "fileExists") == 0) { val_int(out, 0); return VM_OK; }
    return VM_UNKNOWN;
}

static const vm_class c_predata = { "RPreData", NULL, NULL, predata_play, NULL, predata_get, NULL };

/* ---------------------------------------------------------------- RGraph */

/* RGraph x y z w h points max lines (decomp: 59271-60700): lines plotted from the left, one step of
 * w / points for each value; a value of max would be at the top. */
#define GRAPH_LINES 4
typedef struct graph {
    trinket t;
    int points, max, nlines, shown;  /* shown: noDisplayedPoints */
    int outline;
    struct { int color, width; int *val; } line[GRAPH_LINES];
} graph;

static uint8_t nearest_color(int r, int g, int b)
{
    int best = 0, bd = 1 << 30;
    for (int i = 0; i < 256; i++) {
        int dr = scene_pal[i].r - r, dg = scene_pal[i].g - g, db = scene_pal[i].b - b, d = dr * dr + dg * dg + db * db;
        if (d < bd) { bd = d; best = i; }
    }
    return (uint8_t)best;
}

static void draw_line(uint8_t *fb, const rect *clip, int x0, int y0, int x1, int y1, uint8_t c)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1, err = dx + dy;
    for (;;) {
        if (x0 >= clip->x0 && x0 < clip->x1 && y0 >= clip->y0 && y0 < clip->y1) fb[y0 * CF5_SCREEN_W + x0] = c;
        if (x0 == x1 && y0 == y1) return;
        int e = 2 * err;
        if (e >= dy) { err += dy; x0 += sx; }
        if (e <= dx) { err += dx; y0 += sy; }
    }
}

static void graph_paint(trinket *t, uint8_t *fb, const rect *clip, int dx, int dy)
{
    graph *g = (graph *)t;
    int x = t->box.x0 - dx, y = t->box.y0 - dy, w = t->box.x1 - t->box.x0, h = t->box.y1 - t->box.y0;
    if (g->outline) {
        uint8_t blue = nearest_color(0, 0, 255);
        draw_line(fb, clip, x, y, x + w - 1, y, blue);
        draw_line(fb, clip, x, y + h - 1, x + w - 1, y + h - 1, blue);
        draw_line(fb, clip, x, y, x, y + h - 1, blue);
        draw_line(fb, clip, x + w - 1, y, x + w - 1, y + h - 1, blue);
    }
    for (int k = 0; k < g->nlines && g->shown > 0; k++) {
        int lw = g->line[k].width, px = 0, py = 0;
        for (int i = 0; i < g->shown; i++) {
            int nx = x + i * w / g->points, ny = y + h - h * g->line[k].val[i] / g->max - lw;
            if (i == 0) { px = nx; py = ny; }
            for (int j = 0; j < (lw < 1 ? 1 : lw); j++) draw_line(fb, clip, px, py + j, nx, ny + j, (uint8_t)g->line[k].color);
            px = nx;
            py = ny;
        }
    }
}

static const trinket_class graph_class = { graph_paint, NULL, NULL, NULL, NULL };

static void graph_set_point(graph *g, int line, int i, int v)
{
    if (line < 1 || line > g->nlines || i < 0 || i >= g->points || v < 0 || v >= g->max) return;
    g->line[line - 1].val[i] = v;
    scene_invalidate(&SC, &g->t.box);
}

static void graph_show(graph *g, int n)
{
    g->shown = n < 0 ? 0 : n > g->points ? g->points : n;
    scene_invalidate(&SC, &g->t.box);
}

static int graph_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    graph *g = calloc(1, sizeof *g);
    (void)v;
    g->t.cls = &graph_class;
    g->t.name = "RGraph";
    g->t.box.x0 = arg_int(argc, argv, 0, 0);
    g->t.box.y0 = arg_int(argc, argv, 1, 0);
    g->t.z = arg_int(argc, argv, 2, 0);
    g->t.box.x1 = g->t.box.x0 + arg_int(argc, argv, 3, 0);
    g->t.box.y1 = g->t.box.y0 + arg_int(argc, argv, 4, 0);
    g->points = arg_int(argc, argv, 5, 1);
    g->max = arg_int(argc, argv, 6, 1);
    g->nlines = arg_int(argc, argv, 7, 1);
    if (g->points < 1) g->points = 1;
    if (g->max < 1) g->max = 1;
    if (g->nlines > GRAPH_LINES) g->nlines = GRAPH_LINES;
    for (int i = 0; i < g->nlines; i++) { g->line[i].width = 1; g->line[i].val = calloc((size_t)g->points, sizeof(int)); }
    g->t.visible = 1;
    scene_add(&SC, &g->t);
    o->data = g;
    return 0;
}

static void graph_destroy(vm *v, vm_obj *o)
{
    graph *g = o->data;
    (void)v;
    if (!g) return;
    if (g->t.scene) scene_remove(g->t.scene, &g->t);
    for (int i = 0; i < g->nlines; i++) free(g->line[i].val);
    free(g);
    o->data = NULL;
}

static int graph_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    graph *g = o->data;
    const value *ex;
    int nx = vm_set_extra(v, &ex);
    if (is_handler(p)) return VM_PROP_STORE;
    if (!g) return VM_OK;
    if (strcmp(p, "lineColorIndex") == 0 || strcmp(p, "lineWidth") == 0) {  /* line value */
        int k = nx > 0 ? (int)val_num(val) : 0, n = nx > 0 ? (int)val_num(&ex[0]) : 0;
        if (k < 1 || k > g->nlines) return VM_OK;
        if (p[4] == 'C') g->line[k - 1].color = n; else g->line[k - 1].width = n;
        scene_invalidate(&SC, &g->t.box);
        return VM_OK;
    }
    if (strcmp(p, "isOutlineVisible") == 0) { g->outline = val_num(val) != 0; scene_invalidate(&SC, &g->t.box); return VM_OK; }
    if (strcmp(p, "noDisplayedPoints") == 0) { graph_show(g, (int)val_num(val)); return VM_OK; }
    return trinket_set_common(&g->t, p, val);
}

static int graph_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    graph *g = o->data;
    (void)v;
    if (is_handler(p)) return VM_PROP_STORE;
    if (!g) { val_int(out, 0); return VM_OK; }
    if (strcmp(p, "isOutlineVisible") == 0) { val_int(out, g->outline); return VM_OK; }
    if (strcmp(p, "noDisplayedPoints") == 0) { val_int(out, g->shown); return VM_OK; }
    if (strcmp(p, "point") == 0) {
        int k = arg_int(argc, argv, 0, 0), i = arg_int(argc, argv, 1, 0);
        val_int(out, k >= 1 && k <= g->nlines && i >= 0 && i < g->points ? g->line[k - 1].val[i] : 0);
        return VM_OK;
    }
    return trinket_get_common(&g->t, p, out);
}

static int graph_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    graph *g = o->data;
    (void)v;
    if (strcmp(m, "setPoints") != 0) return VM_UNKNOWN;
    for (int k = 2; g && k < argc; k++)
        graph_set_point(g, arg_int(argc, argv, 0, 0), arg_int(argc, argv, 1, 0) + k - 2, arg_int(argc, argv, k, 0));
    return VM_OK;
}

/* ---------------------------------------------------------------- RSndWave: an oscilloscope */

/* RSndWave x y w h: a box that shows the sound it plays as a moving line, flat when silent. The original
 * draws the sound's 8-bit samples from where it should be by the clock, one sample per pixel. */
struct sndwave {
    trinket t;
    vm_obj *obj;
    int bg, border, wave, border_w, wave_w;
    int hscale;             /* hundredths of a pixel per sample drawn */
    int skip;               /* +0xe0: hundredths of a sample from one to the next, used whole */
    int paused;
    int id;                 /* what it plays, 0: nothing */
    const uint8_t *pcm;
    int frames, pos, window; /* +0xe8, +0xdc: samples played at the last update, and how many may be shown */
    int moving;             /* +0xd8: the line is shown */
    uint32_t last;          /* +0xec, in ticks */
    uint32_t delay, due;    /* idle: ticks of silence before the next sound */
    int idle[17], idle_next;
    const action *link;
};

static uint32_t ticks60(void) { return (uint32_t)((uint64_t)NOW * 60u / 1000u); }  /* OMSysTickCount */

/* the box inside the border; its right side is a border's width short, as in the original */
static rect sndwave_inner(const sndwave *w)
{
    rect r;
    r.x0 = w->t.box.x0 + w->border_w;
    r.y0 = w->t.box.y0 + w->border_w;
    r.x1 = w->t.box.x1 - 2 * w->border_w;
    r.y1 = w->t.box.y1 - w->border_w;
    return r;
}

static void sndwave_silent(sndwave *w)
{
    w->id = 0;
    w->pcm = NULL;
    w->moving = 0;
    if (w->delay) w->due = ticks60() + w->delay;
    scene_invalidate(&SC, &w->t.box);
}

static void sndwave_stop(sndwave *w)
{
    if (w->id) mixer_stop_tag(w->id);
    w->link = NULL;
    sndwave_silent(w);
}

/* sndWave_LoadAndPlay: the sound before is cut off */
static int sndwave_start(sndwave *w, int id, action *link)
{
    rect in = sndwave_inner(w);
    int wide = abs(in.x1 - in.x0), n;
    size_t frames = 0;
    if (w->id) mixer_stop_tag(w->id);
    w->id = 0;
    w->pcm = NULL;
    w->moving = 0;
    w->link = link;
    w->last = ticks60();
    scene_invalidate(&SC, &w->t.box);
    if (soundbank_play(id) < 0) { w->link = NULL; return 0; }
    w->id = id;
    w->pcm = soundbank_pcm(id, &frames);
    w->frames = (int)frames;
    w->pos = 0;
    w->moving = w->pcm != NULL;
    w->window = MIXER_RATE / 60 * 3 / 2;
    n = w->window * 100;
    w->skip = wide ? n / wide : 100;
    if (w->skip < 100) w->skip = 100;
    w->hscale = n / w->skip < wide ? wide * 100 / n : 100;
    if (w->paused) mixer_pause_tag(id, 1);
    return 1;
}

/* sndWave_OnFinished, when the voice has ended */
static void sndwave_poll(sndwave *w)
{
    if (!w->id || mixer_busy(w->id)) return;
    sndwave_silent(w);
    fire(w->obj, "finished");
}

static int sndwave_done(sndwave *w, const action *link)
{
    if (w->link != link) return 0;
    sndwave_poll(w);
    if (w->id) return 0;
    w->link = NULL;
    return 1;
}

static void sndwave_pause(sndwave *w, int pause)
{
    w->paused = pause;
    if (w->id) mixer_pause_tag(w->id, pause);
    if (!pause) w->last = ticks60();
}

/* RSndWave::trUpdate */
static void sndwave_update(trinket *t, uint32_t now_ms)
{
    sndwave *w = (sndwave *)t;
    uint32_t now = ticks60();
    (void)now_ms;
    if (w->paused) return;
    sndwave_poll(w);
    if (w->moving && now != w->last) {
        int gone = (int)((uint32_t)MIXER_RATE * (now - w->last) / 60u);
        w->last = now;
        if (w->pos < w->frames - gone) {
            w->pos += gone;
            w->window = gone < w->frames - w->pos ? gone : w->frames - w->pos;
            if (!(now & 1)) scene_invalidate(&SC, &w->t.box);
        } else {
            w->moving = 0;
            scene_invalidate(&SC, &w->t.box);
            if (w->delay) w->due = now + w->delay;
        }
    }
    if (!w->delay || (int32_t)(now - w->due) < 0) return;
    if (!w->id) {
        sndwave_start(w, w->idle[w->idle_next], NULL);
        if (++w->idle_next == 16 || !w->idle[w->idle_next]) w->idle_next = 0;
    }
    w->due = now + w->delay;
}

static inline void put_dot(uint8_t *fb, const rect *clip, int x, int y, uint8_t c)
{
    if (x >= clip->x0 && x < clip->x1 && y >= clip->y0 && y < clip->y1) fb[y * CF5_SCREEN_W + x] = c;
}

/* One step of the line. For a pen 2 wide going at most one pixel right, or level, these are the pixels
 * Windows' LineTo sets (compared with GDI); other lines are only close. */
static void wave_line(uint8_t *fb, const rect *clip, int x0, int y0, int x1, int y1, int wide, uint8_t c)
{
    int s = y1 > y0 ? 1 : -1;
    if (wide == 2 && y0 == y1) {
        for (int x = x0; x <= x1; x++) { put_dot(fb, clip, x, y0, c); if (x > x0) put_dot(fb, clip, x, y0 - 1, c); }
    } else if (wide == 2 && x1 == x0 + 1) {
        for (int y = y0; ; y += s) {
            int x = y == y0 && abs(y1 - y0) > 1 ? x0 - 1 : x0;
            put_dot(fb, clip, x, y, c);
            put_dot(fb, clip, x + 1, y, c);
            if (y == y1) break;
        }
    } else {
        for (int k = 0; k < (wide < 1 ? 1 : wide); k++) draw_line(fb, clip, x0, y0 - k, x1, y1 - k, c);
    }
}

/* RSndWave::sndWave_Draw */
static void sndwave_paint(trinket *t, uint8_t *fb, const rect *clip, int dx, int dy)
{
    sndwave *w = (sndwave *)t;
    rect in = sndwave_inner(w), b = t->box;
    int bw = w->border_w < 1 ? 1 : w->border_w, mid, x, y, part = 0, at = w->pos;
    uint8_t c = (uint8_t)w->wave;
    in.x0 -= dx; in.x1 -= dx; in.y0 -= dy; in.y1 -= dy;
    mid = (in.y0 + in.y1) / 2;
    /* Rectangle(box inset by 1), its pen centred on the edge */
    b.x0 += 1 - dx - bw / 2; b.y0 += 1 - dy - bw / 2;
    b.x1 += -2 - dx - bw / 2 + bw; b.y1 += -2 - dy - bw / 2 + bw;
    for (y = b.y0 > clip->y0 ? b.y0 : clip->y0; y < b.y1 && y < clip->y1; y++)
        for (x = b.x0 > clip->x0 ? b.x0 : clip->x0; x < b.x1 && x < clip->x1; x++)
            fb[y * CF5_SCREEN_W + x] = (uint8_t)(x < b.x0 + bw || x >= b.x1 - bw || y < b.y0 + bw || y >= b.y1 - bw ? w->border : w->bg);
    x = in.x0;
    y = mid;
    if (w->moving && w->id && mixer_busy(w->id)) {
        int range = abs(in.y1 - in.y0);
        while (x < in.x1) {
            int ny, nx = w->hscale / 100;
            if (w->window <= at - w->pos + 1) break;
            at += w->skip / 100;
            if (at >= w->pos + w->window || at >= w->frames) break;
            ny = in.y1 + w->border_w - range * w->pcm[at] / 255;
            if (w->hscale % 100) { part += w->hscale % 100; nx += part / 100; part %= 100; }
            if (ny <= in.y0) ny = in.y0; else if (ny >= in.y1) ny = in.y1;
            ny -= w->border_w;
            wave_line(fb, clip, x, y, x + nx, ny, w->wave_w, c);
            x += nx;
            y = ny;
        }
    }
    if (x < in.x1) { wave_line(fb, clip, x, y, in.x1, mid, w->wave_w, c); x = in.x1; y = mid; }
    wave_line(fb, clip, x, y, x + 1, y, w->wave_w, c);
}

static const trinket_class sndwave_class = { sndwave_paint, sndwave_update, NULL, NULL, NULL };

static int sndwave_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    sndwave *w = calloc(1, sizeof *w);
    (void)v;
    if (!w) return -1;
    w->t.cls = &sndwave_class;
    w->t.name = "RSndWave";
    w->t.box.x0 = arg_int(argc, argv, 0, 0);
    w->t.box.y0 = arg_int(argc, argv, 1, 0);
    w->t.box.x1 = w->t.box.x0 + arg_int(argc, argv, 2, 0);
    w->t.box.y1 = w->t.box.y0 + arg_int(argc, argv, 3, 0);
    w->t.visible = 1;
    w->bg = 255;
    w->border_w = w->wave_w = 2;
    w->skip = 100;
    w->obj = o;
    scene_add(&SC, &w->t);
    o->data = w;
    return 0;
}

static void sndwave_destroy(vm *v, vm_obj *o)
{
    sndwave *w = o->data;
    (void)v;
    if (!w) return;
    if (w->id) mixer_stop_tag(w->id);
    if (w->t.scene) scene_remove(w->t.scene, &w->t);
    free(w);
    o->data = NULL;
}

static int sndwave_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    sndwave *w = o->data;
    int n = (int)val_num(val);
    (void)v;
    if (is_handler(p)) return VM_PROP_STORE;
    if (!w) return VM_OK;
    if (strcmp(p, "backgroundcolor") == 0) w->bg = n;
    else if (strcmp(p, "bordercolor") == 0) w->border = n;
    else if (strcmp(p, "wavecolor") == 0) w->wave = n;
    else if (strcmp(p, "borderLineWidth") == 0) w->border_w = n;
    else if (strcmp(p, "waveLineWidth") == 0) w->wave_w = n;
    else if (strcmp(p, "hScale") == 0) w->hscale = n;
    else if (strcmp(p, "pauseFlag") == 0) sndwave_pause(w, n);
    else return trinket_set_common(&w->t, p, val);
    scene_invalidate(&SC, &w->t.box);
    return VM_OK;
}

static int sndwave_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    sndwave *w = o->data;
    (void)v; (void)argc; (void)argv;
    if (is_handler(p)) return VM_PROP_STORE;
    if (!w) { val_int(out, 0); return VM_OK; }
    if (strcmp(p, "borderLineWidth") == 0) val_int(out, w->border_w);
    else if (strcmp(p, "waveLineWidth") == 0) val_int(out, w->wave_w);
    else if (strcmp(p, "hScale") == 0) val_int(out, w->hscale);
    else if (strcmp(p, "pauseFlag") == 0) val_int(out, w->paused);
    else return trinket_get_common(&w->t, p, out);
    return VM_OK;
}

static int sndwave_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    sndwave *w = o->data;
    (void)v;
    if (!w) return VM_OK;
    if (strcmp(m, "start") == 0) { sndwave_start(w, arg_int(argc, argv, 0, 0), NULL); return VM_OK; }
    if (strcmp(m, "stop") == 0) { sndwave_stop(w); return VM_OK; }
    if (strcmp(m, "idle") == 0) {
        /* idle seconds id... (up to 16): after that long without a sound, the next of these (play_idle) */
        w->idle_next = 0;
        w->delay = (uint32_t)arg_int(argc, argv, 0, 0) * 60u;
        if (!w->moving) w->due = ticks60() + w->delay;
        memset(w->idle, 0, sizeof w->idle);
        for (int i = 0; i < 16 && (w->idle[i] = arg_int(argc, argv, i + 1, 0)) != 0; i++) ;
        if (!w->idle[0]) w->delay = 0;
        return VM_OK;
    }
    return VM_UNKNOWN;
}

static const vm_class c_sndwave = { "RSndWave", sndwave_create, sndwave_destroy, sndwave_play, sndwave_set, sndwave_get, NULL };
static sndwave *object_sndwave(vm_obj *o) { return o && o->cls == &c_sndwave ? o->data : NULL; }

static const vm_class c_graph = { "RGraph", graph_create, graph_destroy, graph_play, graph_set, graph_get, NULL };

/* ---------------------------------------------------------------- RVMASimulator */

/* RVMASimulator x y z columns rows cellW cellH steps iconID (decomp: 76444-77656): predators and prey on a
 * grid whose edges join. Each step a predator eats a neighbouring prey or moves, breeds when it is old
 * enough, and dies after a number of steps without food; then each prey moves or breeds. It ends after the
 * last step or when either kind is gone. */
enum { SIM_EMPTY, SIM_PREDATOR, SIM_PREY };
typedef struct simulator {
    trinket t;
    vm_obj *obj;
    int cols, rows, cw, ch, steps, step;
    ranim *icons;                    /* never shown: only its cels are drawn */
    int predator_cel, prey_cel;
    int predators, prey, predator_breed, prey_breed, food;
    uint8_t *cell, *done;            /* done: has acted in this step */
    int *age, *fed;                  /* steps since it bred; steps it can still go without food */
    int running, grid;
    uint32_t start_ms, pause_ms, length_ms;
    char graph_name[48];
} simulator;

static graph *sim_graph(simulator *s)
{
    vm_obj *o = s->graph_name[0] ? vm_find_object(V, s->graph_name) : NULL;
    return o && o->cls == &c_graph ? o->data : NULL;
}

/* vmaSim_RandomNeighbor: one of the cells left, right, above and below that hold what, or -1 */
static int sim_neighbor(const simulator *s, int at, int what)
{
    int x = at % s->cols, y = at / s->cols, found[4], n = 0;
    int near[4] = { y * s->cols + (x + s->cols - 1) % s->cols, y * s->cols + (x + 1) % s->cols,
                    (y + s->rows - 1) % s->rows * s->cols + x, (y + 1) % s->rows * s->cols + x };
    for (int i = 0; i < 4; i++) if (s->cell[near[i]] == what) found[n++] = near[i];
    return n ? found[rand_between(0, n - 1)] : -1;
}

static void sim_put(simulator *s, int at, int what, int age, int fed) { s->cell[at] = (uint8_t)what; s->age[at] = age; s->fed[at] = fed; }

static void sim_step(simulator *s)
{
    int n = s->cols * s->rows;
    memset(s->done, 0, (size_t)n);
    for (int i = 0; i < n; i++) {
        int to, eats, fed;
        if (s->cell[i] != SIM_PREDATOR || s->done[i]) continue;
        to = sim_neighbor(s, i, SIM_PREY);
        eats = to >= 0;
        if (!eats) {
            if (s->fed[i] == 0) { sim_put(s, i, SIM_EMPTY, 0, 0); s->predators--; continue; }
            to = sim_neighbor(s, i, SIM_EMPTY);
            if (to < 0) {
                s->age[i] = s->age[i] == s->predator_breed ? 0 : s->age[i] + 1;
                s->fed[i]--;
                s->done[i] = 1;
                continue;
            }
        }
        fed = eats ? s->food : s->fed[i] - 1;
        if (eats) s->prey--;
        if (s->age[i] == s->predator_breed) {  /* the young takes the new cell; the parent stays, as if it had eaten */
            sim_put(s, to, SIM_PREDATOR, 0, fed);
            sim_put(s, i, SIM_PREDATOR, 0, s->food);
            s->predators++;
            s->done[i] = 1;
        } else {
            sim_put(s, to, SIM_PREDATOR, s->age[i] + 1, fed);
            sim_put(s, i, SIM_EMPTY, 0, 0);
        }
        s->done[to] = 1;
    }
    for (int i = 0; i < n; i++) {
        int to;
        if (s->cell[i] != SIM_PREY || s->done[i]) continue;
        to = sim_neighbor(s, i, SIM_EMPTY);
        if (to < 0) {
            s->age[i] = s->age[i] == s->prey_breed ? 0 : s->age[i] + 1;
            s->done[i] = 1;
        } else if (s->age[i] == s->prey_breed) {
            sim_put(s, to, SIM_PREY, 0, 0);
            s->age[i] = 0;
            s->prey++;
            s->done[to] = s->done[i] = 1;
        } else {
            sim_put(s, to, SIM_PREY, s->age[i] + 1, 0);
            sim_put(s, i, SIM_EMPTY, 0, 0);
            s->done[to] = 1;
        }
    }
}

static void sim_update(trinket *t, uint32_t now)
{
    simulator *s = (simulator *)t;
    graph *g;
    if (!s->running || s->step >= s->steps) return;
    if (s->step > (int)((uint64_t)(now - s->start_ms) * (unsigned)s->steps / s->length_ms) - 1) return;
    s->step++;
    sim_step(s);
    scene_invalidate(&SC, &t->box);
    if ((g = sim_graph(s)) != NULL) {
        graph_set_point(g, 1, s->step - 1, s->predators);
        graph_set_point(g, 2, s->step - 1, s->prey);
        graph_show(g, s->step);
    }
    if (s->step == s->steps || !s->predators || !s->prey) {
        vm_log("natives: simulation over after %d steps: %d predators, %d prey\n", s->step, s->predators, s->prey);
        s->running = s->step = 0;
        fire(s->obj, "finished");
    }
}

static void sim_paint(trinket *t, uint8_t *fb, const rect *clip, int dx, int dy)
{
    simulator *s = (simulator *)t;
    int x0 = t->box.x0 - dx + 1, y0 = t->box.y0 - dy + 1;
    if (s->grid) {
        uint8_t green = nearest_color(0, 255, 0);
        for (int i = 0; i <= s->cols; i++) draw_line(fb, clip, x0 + i * s->cw, y0, x0 + i * s->cw, y0 + s->rows * s->ch, green);
        for (int i = 0; i <= s->rows; i++) draw_line(fb, clip, x0, y0 + i * s->ch, x0 + s->cols * s->cw, y0 + i * s->ch, green);
    }
    for (int i = 0; s->icons && i < s->cols * s->rows; i++)
        if (s->cell[i])
            aseq_draw_cel(&s->icons->a.a, s->cell[i] == SIM_PREDATOR ? s->predator_cel : s->prey_cel, fb, CF5_SCREEN_W, CF5_SCREEN_H,
                          x0 + i % s->cols * s->cw, y0 + i / s->cols * s->ch, clip);
}

static const trinket_class sim_class = { sim_paint, sim_update, NULL, NULL, NULL };

static void sim_clear(simulator *s)
{
    size_t n = (size_t)(s->cols * s->rows);
    graph *g = sim_graph(s);
    memset(s->cell, 0, n);
    memset(s->age, 0, n * sizeof *s->age);
    memset(s->fed, 0, n * sizeof *s->fed);
    if (g) graph_show(g, 0);
    s->running = s->step = 0;
    scene_invalidate(&SC, &s->t.box);
}

static void sim_scatter(simulator *s, int count, int what, int breed, int food)
{
    int n = s->cols * s->rows;
    while (count-- > 0) {
        int at = rand_between(0, n - 1), tries = 0;
        while (s->cell[at] != SIM_EMPTY && tries++ < n) at = (at + 1) % n;
        if (s->cell[at] != SIM_EMPTY) return;
        sim_put(s, at, what, breed > 0 ? rand_between(0, breed - 1) : 0, food);
    }
}

static int sim_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    simulator *s = calloc(1, sizeof *s);
    size_t n;
    (void)v;
    s->obj = o;
    s->cols = arg_int(argc, argv, 3, 1);
    s->rows = arg_int(argc, argv, 4, 1);
    if (s->cols < 1) s->cols = 1;
    if (s->rows < 1) s->rows = 1;
    s->cw = arg_int(argc, argv, 5, 1);
    s->ch = arg_int(argc, argv, 6, 1);
    s->steps = arg_int(argc, argv, 7, 1);
    s->length_ms = 20000;
    n = (size_t)(s->cols * s->rows);
    s->cell = calloc(n, 1);
    s->done = calloc(n, 1);
    s->age = calloc(n, sizeof *s->age);
    s->fed = calloc(n, sizeof *s->fed);
    s->t.cls = &sim_class;
    s->t.name = "RVMASimulator";
    s->t.box.x0 = arg_int(argc, argv, 0, 0);
    s->t.box.y0 = arg_int(argc, argv, 1, 0);
    s->t.box.x1 = s->t.box.x0 + s->cols * s->cw;
    s->t.box.y1 = s->t.box.y0 + s->rows * s->ch;
    s->t.z = arg_int(argc, argv, 2, 0);
    s->t.visible = 1;
    s->icons = ranim_load(arg_int(argc, argv, 8, 0), s->t.z);
    if (s->icons) trinket_set_hidden(&s->icons->a.t, 1);
    scene_add(&SC, &s->t);
    o->data = s;
    return 0;
}

static void sim_destroy(vm *v, vm_obj *o)
{
    simulator *s = o->data;
    (void)v;
    if (!s) return;
    if (s->t.scene) scene_remove(s->t.scene, &s->t);
    ranim_free(s->icons);
    free(s->cell);
    free(s->done);
    free(s->age);
    free(s->fed);
    free(s);
    o->data = NULL;
}

static int sim_play(vm *v, vm_obj *o, const char *m, int argc, const value *argv)
{
    simulator *s = o->data;
    (void)v;
    if (!s) return VM_OK;
    if (strcmp(m, "start") == 0) {  /* predators prey predatorBreedAge preyBreedAge stepsWithoutFood */
        sim_clear(s);
        s->predators = arg_int(argc, argv, 0, 0);
        s->prey = arg_int(argc, argv, 1, 0);
        s->predator_breed = arg_int(argc, argv, 2, 0);
        s->prey_breed = arg_int(argc, argv, 3, 0);
        s->food = arg_int(argc, argv, 4, 0);
        sim_scatter(s, s->prey, SIM_PREY, s->prey_breed, 0);
        sim_scatter(s, s->predators, SIM_PREDATOR, s->predator_breed, s->food);
        s->running = 1;
        s->start_ms = NOW;
        return VM_OK;
    }
    if (strcmp(m, "halt") == 0) { s->running = s->step = 0; return VM_OK; }
    if (strcmp(m, "pause") == 0) { s->running = 0; s->pause_ms = NOW; return VM_OK; }
    if (strcmp(m, "resume") == 0) { s->running = 1; s->start_ms += NOW - s->pause_ms; return VM_OK; }
    if (strcmp(m, "clear") == 0) { sim_clear(s); s->predators = s->prey = 0; return VM_OK; }
    return VM_UNKNOWN;
}

static int sim_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    simulator *s = o->data;
    char b[48];
    (void)v;
    if (is_handler(p)) return VM_PROP_STORE;
    if (!s) return VM_OK;
    if (strcmp(p, "predatorFrameNumber") == 0) { s->predator_cel = (int)val_num(val) - 1; scene_invalidate(&SC, &s->t.box); return VM_OK; }
    if (strcmp(p, "preyFrameNumber") == 0) { s->prey_cel = (int)val_num(val) - 1; scene_invalidate(&SC, &s->t.box); return VM_OK; }
    if (strcmp(p, "predatorCount") == 0) { s->predators = (int)val_num(val); return VM_OK; }
    if (strcmp(p, "preyCount") == 0) { s->prey = (int)val_num(val); return VM_OK; }
    if (strcmp(p, "simLength") == 0) { if (val_num(val) >= 1) s->length_ms = (uint32_t)val_num(val) * 1000; return VM_OK; }
    if (strcmp(p, "isGridVisible") == 0) { s->grid = val_num(val) != 0; scene_invalidate(&SC, &s->t.box); return VM_OK; }
    if (strcmp(p, "graphTrinket") == 0) {
        graph *g;
        snprintf(s->graph_name, sizeof s->graph_name, "%s", val_text(val, b, sizeof b));
        if ((g = sim_graph(s)) != NULL) graph_show(g, s->step);
        return VM_OK;
    }
    if (strcmp(p, "kSimulatorZ") == 0) return VM_OK;  /* VMA.MPS leaves out the word "z": the engine has no such property */
    return trinket_set_common(&s->t, p, val);
}

static int sim_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    simulator *s = o->data;
    (void)v; (void)argc; (void)argv;
    if (is_handler(p)) return VM_PROP_STORE;
    if (!s) { val_int(out, 0); return VM_OK; }
    if (strcmp(p, "predatorCount") == 0) { val_int(out, s->predators); return VM_OK; }
    if (strcmp(p, "preyCount") == 0) { val_int(out, s->prey); return VM_OK; }
    if (strcmp(p, "predatorFrameNumber") == 0) { val_int(out, s->predator_cel + 1); return VM_OK; }
    if (strcmp(p, "preyFrameNumber") == 0) { val_int(out, s->prey_cel + 1); return VM_OK; }
    if (strcmp(p, "simLength") == 0) { val_int(out, (int)(s->length_ms / 1000)); return VM_OK; }
    if (strcmp(p, "isGridVisible") == 0) { val_int(out, s->grid); return VM_OK; }
    return trinket_get_common(&s->t, p, out);
}

static const vm_class c_simulator = { "RVMASimulator", sim_create, sim_destroy, sim_play, sim_set, sim_get, NULL };

/* ---------------------------------------------------------------- OMMultiTrinket, RIWS2Map */

/* OMMultiTrinket: trinkets shown, moved and layered as one. The engine takes its members off the window's
 * list and draws them itself, in the order of their z offsets, then itself. Here they stay in the scene, all
 * with the multi trinket's z and in that order. The script's trinkets are not its own: dropping it leaves
 * them. Its box is the union of theirs. */
typedef struct multi multi;
typedef struct {
    vm_obj *o;   /* the script's trinket, or */
    ranim *r;    /* the map's own animation */
    int dz, id;
} mkid;
struct multi {
    trinket t;   /* t.touchy stays 0: its members take the clicks */
    vm_obj *obj;
    mkid *kids;
    int nkids, touchy;
    multi *next;
};
static multi *multis;
static const vm_class c_multi, c_iwsmap;

static multi *object_multi(vm_obj *o) { return o && (o->cls == &c_multi || o->cls == &c_iwsmap) ? o->data : NULL; }

static trinket *kid_trinket(const mkid *k)
{
    if (k->r) return &k->r->a.t;
    if (!k->o->data) return NULL;
    if (k->o->cls == &c_ranimation) return &((ranim *)k->o->data)->a.t;
    if (k->o->cls == &c_rtext) return &((rtext *)k->o->data)->t;
    if (object_multi(k->o)) return &object_multi(k->o)->t;
    return NULL;
}

static multi *kid_multi(const mkid *k) { return k->r ? NULL : object_multi(k->o); }

static void multi_stack(multi *m, int z)
{
    m->t.z = z;
    for (int i = 0; i < m->nkids; i++) {
        trinket *t = kid_trinket(&m->kids[i]);
        if (kid_multi(&m->kids[i])) { multi_stack(kid_multi(&m->kids[i]), z); continue; }
        if (!t) continue;
        scene_remove(&SC, t);
        t->z = z;
        scene_add(&SC, t);
    }
    scene_remove(&SC, &m->t);
    scene_add(&SC, &m->t);
}

/* trOffset */
static void multi_offset(multi *m, int dx, int dy)
{
    rect b = m->t.box;
    if (!dx && !dy) return;
    for (int i = 0; i < m->nkids; i++) {
        mkid *k = &m->kids[i];
        if (kid_multi(k)) multi_offset(kid_multi(k), dx, dy);
        else if (k->r) anim_offset(&k->r->a, dx, dy);
        else if (k->o->data && k->o->cls == &c_ranimation) anim_offset(&((ranim *)k->o->data)->a, dx, dy);
        else if (k->o->data && k->o->cls == &c_rtext) {
            rtext *r = k->o->data;
            r->px += dx;
            r->py += dy;
            if (r->boxed) {
                rect tb = { r->t.box.x0 + dx, r->t.box.y0 + dy, r->t.box.x1 + dx, r->t.box.y1 + dy };
                trinket_set_box(&r->t, &tb);
            } else rtext_update_box(r);
        }
    }
    b.x0 += dx; b.x1 += dx; b.y0 += dy; b.y1 += dy;
    trinket_set_box(&m->t, &b);
}

/* updateBox(1); with no members left the box stays as it was */
static void multi_update_box(multi *m)
{
    rect u = { 0, 0, 0, 0 };
    int any = 0;
    for (int i = 0; i < m->nkids; i++) {
        const trinket *t = kid_trinket(&m->kids[i]);
        const rect *b;
        if (!t || t->box.x0 >= t->box.x1 || t->box.y0 >= t->box.y1) continue;
        b = &t->box;
        if (!any++) { u = *b; continue; }
        if (b->x0 < u.x0) u.x0 = b->x0;
        if (b->y0 < u.y0) u.y0 = b->y0;
        if (b->x1 > u.x1) u.x1 = b->x1;
        if (b->y1 > u.y1) u.y1 = b->y1;
    }
    if (any) trinket_set_box(&m->t, &u);
}

static void multi_set_hidden(multi *m, int hidden)
{
    trinket_set_hidden(&m->t, hidden);
    for (int i = 0; i < m->nkids; i++) {
        trinket *t = kid_trinket(&m->kids[i]);
        if (kid_multi(&m->kids[i])) multi_set_hidden(kid_multi(&m->kids[i]), hidden);
        else if (t) trinket_set_hidden(t, hidden);
    }
}

static void multi_set_touchy(multi *m, int touchy)
{
    m->touchy = touchy;
    for (int i = 0; i < m->nkids; i++) {
        trinket *t = kid_trinket(&m->kids[i]);
        if (kid_multi(&m->kids[i])) multi_set_touchy(kid_multi(&m->kids[i]), touchy);
        else if (t) t->touchy = touchy;
    }
}

/* the new member takes the multi trinket's visible and touchy (trinketRecordAdded) */
static void multi_add(multi *m, vm_obj *o, ranim *r, int dz, int id)
{
    mkid k = { o, r, dz, id };
    int i;
    if (!kid_trinket(&k) || kid_multi(&k) == m) { once("addTrinket of this class"); return; }
    m->kids = realloc(m->kids, (size_t)(m->nkids + 1) * sizeof *m->kids);
    for (i = m->nkids++; i > 0 && m->kids[i - 1].dz > dz; i--) m->kids[i] = m->kids[i - 1];
    m->kids[i] = k;
    multi_set_hidden(m, m->t.hidden);
    multi_set_touchy(m, m->touchy);
    multi_stack(m, m->t.z);
    multi_update_box(m);
}

static void multi_drop_kid(multi *m, int i)
{
    ranim_free(m->kids[i].r);
    memmove(&m->kids[i], &m->kids[i + 1], (size_t)(--m->nkids - i) * sizeof *m->kids);
}

/* dumpTrinkets(id) */
static void multi_dump(multi *m, int id)
{
    int n = m->nkids;
    for (int i = m->nkids - 1; i >= 0; i--) if (m->kids[i].id == id) multi_drop_kid(m, i);
    if (m->nkids != n) multi_update_box(m);
}

static void multi_forget(vm_obj *o)
{
    for (multi *m = multis; m; m = m->next)
        for (int i = m->nkids - 1; i >= 0; i--) if (!m->kids[i].r && m->kids[i].o == o) multi_drop_kid(m, i);
}

static const trinket_class multi_class = { NULL, NULL, NULL, NULL, NULL };

static void multi_init(multi *m, vm_obj *o, const trinket_class *cls)
{
    m->t.cls = cls;
    m->t.name = o->class_name;
    m->t.visible = 1;
    m->touchy = 1;
    m->obj = o;
    m->next = multis;
    multis = m;
    o->data = m;
    scene_add(&SC, &m->t);
}

static int multi_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    (void)v; (void)argc; (void)argv;
    multi_init(calloc(1, sizeof(multi)), o, &multi_class);
    return 0;
}

static void multi_destroy(vm *v, vm_obj *o)
{
    multi *m = o->data, **pp = &multis;
    (void)v;
    if (!m) return;
    multi_forget(o);
    while (*pp && *pp != m) pp = &(*pp)->next;
    if (*pp) *pp = m->next;
    while (m->nkids) multi_drop_kid(m, m->nkids - 1);
    scene_remove(&SC, &m->t);
    free(m->kids);
    free(m);
    o->data = NULL;
}

static int multi_play(vm *v, vm_obj *o, const char *p, int argc, const value *argv)
{
    multi *m = o->data;
    (void)v;
    if (!m) return VM_OK;
    if (strcmp(p, "addTrinket") == 0) {  /* "name" [z offset 0 [id 0]] */
        vm_obj *k = arg_object(argc, argv, 0);
        if (k) multi_add(m, k, NULL, arg_int(argc, argv, 1, 0), arg_int(argc, argv, 2, 0));
        return VM_OK;
    }
    if (strcmp(p, "offset") == 0) { multi_offset(m, arg_int(argc, argv, 0, 0), arg_int(argc, argv, 1, 0)); return VM_OK; }
    if (strcmp(p, "place") == 0) {
        multi_offset(m, arg_int(argc, argv, 0, 0) - m->t.box.x0, arg_int(argc, argv, 1, 0) - m->t.box.y0);
        return VM_OK;
    }
    return VM_UNKNOWN;
}

static int multi_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    multi *m = o->data;
    int n = (int)val_num(val);
    (void)v;
    if (is_handler(p) || strcmp(p, "isCorralled") == 0 || strcmp(p, "movable") == 0) return VM_PROP_STORE;
    if (!m) return VM_OK;
    if (strcmp(p, "x") == 0) { multi_offset(m, n - m->t.box.x0, 0); return VM_OK; }
    if (strcmp(p, "y") == 0) { multi_offset(m, 0, n - m->t.box.y0); return VM_OK; }
    if (strcmp(p, "z") == 0) { multi_stack(m, n); return VM_OK; }
    if (strcmp(p, "visible") == 0) { multi_set_hidden(m, n == 0); return VM_OK; }
    if (strcmp(p, "touchy") == 0) { multi_set_touchy(m, n != 0); return VM_OK; }
    return VM_UNKNOWN;
}

static int multi_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    multi *m = o->data;
    (void)v; (void)argc; (void)argv;
    if (is_handler(p) || strcmp(p, "isCorralled") == 0 || strcmp(p, "movable") == 0) return VM_PROP_STORE;
    if (!m) { val_int(out, 0); return VM_OK; }
    if (strcmp(p, "touchy") == 0) { val_int(out, m->touchy); return VM_OK; }
    return trinket_get_common(&m->t, p, out);
}

static const vm_class c_multi = { "OMMultiTrinket", multi_create, multi_destroy, multi_play, multi_set, multi_get, NULL };

/* RIWS2Map z (decomp: 60899-62460): a map picture with marks on it, and the player's way drawn over them
 * from point to point, as far as the first wrong one. Points are relative to the map's top-left. */
#define MAP_POINTS 32
typedef struct { int n; struct { int x, y; } p[MAP_POINTS]; } mpath;
struct iwsmap {
    multi m;
    int graphic, draw_color, right_color, wrong_color, speed, width;
    mpath correct, current, last;  /* last: the way drawn by the last move, which stays */
    int moving, distance;          /* pixels of the current way drawn so far */
    uint32_t start, paused_at;
    int paused;
};
enum { MAP_KID_PICTURE = 1, MAP_KID_OVERLAY };

static iwsmap *object_map(vm_obj *o) { return o && o->cls == &c_iwsmap ? o->data : NULL; }
static int map_moving(const iwsmap *m) { return m->moving; }

static int path_same(const mpath *a, const mpath *b, int i)
{
    return i < a->n && i < b->n && a->p[i].x == b->p[i].x && a->p[i].y == b->p[i].y;
}

static int path_length(const mpath *a, int i)  /* from point i - 1 to i */
{
    double dx = a->p[i].x - a->p[i - 1].x, dy = a->p[i].y - a->p[i - 1].y;
    return (int)sqrt(dx * dx + dy * dy);
}

static void path_add(mpath *a, int x, int y)
{
    if (a->n == MAP_POINTS) return;
    a->p[a->n].x = x;
    a->p[a->n++].y = y;
}

/* a pen of the given width, its corners off when it has any to spare */
static void draw_wide_line(uint8_t *fb, const rect *clip, int x0, int y0, int x1, int y1, int w, uint8_t c)
{
    if (w < 1) w = 1;
    for (int j = 0; j < w; j++)
        for (int i = 0; i < w; i++) {
            int ox = i - w / 2, oy = j - w / 2;
            if (w > 2 && (i == 0 || i == w - 1) && (j == 0 || j == w - 1)) continue;
            draw_line(fb, clip, x0 + ox, y0 + oy, x1 + ox, y1 + oy, c);
        }
}

static void map_paint(trinket *t, uint8_t *fb, const rect *clip, int dx, int dy)
{
    iwsmap *m = (iwsmap *)t;
    int x = t->box.x0 - dx, y = t->box.y0 - dy;
    if (m->correct.n < 2) return;
    for (int i = 1; i < m->last.n && i < m->correct.n; i++) {
        int right = path_same(&m->last, &m->correct, i);
        draw_wide_line(fb, clip, x + m->last.p[i - 1].x, y + m->last.p[i - 1].y, x + m->last.p[i].x, y + m->last.p[i].y,
                       m->width, (uint8_t)(right ? m->right_color : m->wrong_color));
        if (!right) break;
    }
    if (m->moving) {
        const mpath *c = &m->current;
        int left = m->distance;
        for (int i = 1; i < c->n && left > 0; i++) {
            int len = path_length(c, i), ex = c->p[i].x, ey = c->p[i].y;
            if (left <= len) {
                ex = c->p[i - 1].x + (ex - c->p[i - 1].x) * left / len;
                ey = c->p[i - 1].y + (ey - c->p[i - 1].y) * left / len;
            }
            draw_wide_line(fb, clip, x + c->p[i - 1].x, y + c->p[i - 1].y, x + ex, y + ey, m->width, (uint8_t)m->draw_color);
            left -= len;
        }
    }
}

static void map_finish(iwsmap *m, int tell)
{
    m->moving = 0;
    m->paused = 0;
    m->last = m->current;
    m->current.n = 0;
    scene_invalidate(&SC, &m->m.t.box);
    if (tell) fire(m->m.obj, "finished");
}

static void map_move(iwsmap *m)
{
    if (m->correct.n < 2 || m->current.n < 2) { map_finish(m, 1); return; }
    m->moving = 1;
    m->paused = 0;
    m->start = NOW;
    m->distance = 0;
}

static void map_pause(iwsmap *m, int pause)
{
    if (!m->moving || m->paused == pause) return;
    m->paused = pause;
    if (pause) m->paused_at = NOW;
    else m->start += NOW - m->paused_at;
}

static void map_update(trinket *t, uint32_t now)
{
    iwsmap *m = (iwsmap *)t;
    int length = 0, from = m->distance, pad = m->width + 1;
    if (!m->moving || m->paused) return;
    m->distance = (int)(now - m->start) * m->speed / 1000;
    /* redraw the legs that grew (the engine redraws the whole map: trMakeAllDirty) */
    for (int i = 1, at = 0; i < m->current.n && at <= m->distance; i++) {
        int x0 = m->current.p[i - 1].x, y0 = m->current.p[i - 1].y, x1 = m->current.p[i].x, y1 = m->current.p[i].y;
        rect r = { t->box.x0 + (x0 < x1 ? x0 : x1) - pad, t->box.y0 + (y0 < y1 ? y0 : y1) - pad,
                   t->box.x0 + (x0 > x1 ? x0 : x1) + pad, t->box.y0 + (y0 > y1 ? y0 : y1) + pad };
        at += path_length(&m->current, i);
        if (at >= from) scene_invalidate(&SC, &r);
    }
    for (int i = 1; i < m->current.n && i < m->correct.n; i++) {
        length += path_length(&m->current, i);
        if (!path_same(&m->current, &m->correct, i)) break;
    }
    if (length < m->distance) map_finish(m, 1);
}

static const trinket_class map_class = { map_paint, map_update, NULL, NULL, NULL };

static int map_create(vm *v, vm_obj *o, int argc, const value *argv)
{
    iwsmap *m = calloc(1, sizeof *m);
    (void)v;
    m->m.t.z = arg_int(argc, argv, 0, 0);
    m->draw_color = 5;
    m->right_color = 7;
    m->wrong_color = 9;
    m->speed = 200;
    m->width = 5;
    multi_init(&m->m, o, &map_class);
    m->m.touchy = 0;
    return 0;
}

/* iws2map_AddAnimation: 11111 leaves the file's own position */
static void map_add_art(iwsmap *m, int id, int dz, int kid, int x, int y)
{
    ranim *r = ranim_load(id, m->m.t.z);
    if (!r) return;
    if (x != 11111) r->a.reg_x = x;
    if (y != 11111) r->a.reg_y = y;
    ranim_begin(r);
    multi_add(&m->m, NULL, r, dz, kid);
}

static int map_play(vm *v, vm_obj *o, const char *p, int argc, const value *argv)
{
    iwsmap *m = o->data;
    int a = arg_int(argc, argv, 0, 0), b = arg_int(argc, argv, 1, 0);
    if (!m) return VM_OK;
    if (strcmp(p, "addGraphicOverlay") == 0) {  /* id [x y] */
        map_add_art(m, a, 1, MAP_KID_OVERLAY, argc >= 3 ? b : 11111, arg_int(argc, argv, 2, 11111));
        return VM_OK;
    }
    if (strcmp(p, "clearGraphicOverlays") == 0) { multi_dump(&m->m, MAP_KID_OVERLAY); return VM_OK; }
    if (strcmp(p, "addCorrectMove") == 0) { path_add(&m->correct, a, b); return VM_OK; }
    if (strcmp(p, "addCurrentMove") == 0) { path_add(&m->current, a, b); return VM_OK; }
    if (strcmp(p, "clearMoves") == 0) {
        m->correct.n = m->current.n = m->last.n = 0;
        scene_invalidate(&SC, &m->m.t.box);
        return VM_OK;
    }
    if (strcmp(p, "move") == 0) { map_move(m); return VM_OK; }
    if (strcmp(p, "interruptMove") == 0) { map_finish(m, 0); return VM_OK; }
    if (strcmp(p, "pause") == 0) { map_pause(m, 1); return VM_OK; }
    if (strcmp(p, "resume") == 0) { map_pause(m, 0); return VM_OK; }
    return multi_play(v, o, p, argc, argv);
}

static int *map_number(iwsmap *m, const char *p)
{
    if (strcmp(p, "lineDrawColorIndex") == 0) return &m->draw_color;
    if (strcmp(p, "lineRightColorIndex") == 0) return &m->right_color;
    if (strcmp(p, "lineWrongColorIndex") == 0) return &m->wrong_color;
    if (strcmp(p, "lineSpeed") == 0) return &m->speed;
    if (strcmp(p, "lineWidth") == 0) return &m->width;
    if (strcmp(p, "mapGraphicID") == 0) return &m->graphic;
    return NULL;
}

static int map_set(vm *v, vm_obj *o, const char *p, const value *val)
{
    iwsmap *m = o->data;
    int *n = m ? map_number(m, p) : NULL;
    if (!n) return multi_set(v, o, p, val);
    *n = (int)val_num(val);
    if (n == &m->graphic) {
        multi_dump(&m->m, MAP_KID_PICTURE);
        map_add_art(m, *n, 0, MAP_KID_PICTURE, 11111, 11111);
    }
    scene_invalidate(&SC, &m->m.t.box);
    return VM_OK;
}

static int map_get(vm *v, vm_obj *o, const char *p, int argc, const value *argv, value *out)
{
    iwsmap *m = o->data;
    int *n = m ? map_number(m, p) : NULL;
    if (!n) return multi_get(v, o, p, argc, argv, out);
    val_int(out, *n);
    return VM_OK;
}

static const vm_class c_iwsmap = { "RIWS2Map", map_create, multi_destroy, map_play, map_set, map_get, NULL };

/* ---------------------------------------------------------------- the frame */
static struct { char name[48]; int n; } given_world[8];
static int ngiven_world;

void natives_give_world(const char *name, int n)
{
    if (ngiven_world == 8) return;
    snprintf(given_world[ngiven_world].name, sizeof given_world[0].name, "%s", name);
    given_world[ngiven_world++].n = n;
}

/* What STARTUP.MPS sets for the whole game, for a run that starts at another scene */
void natives_skip_startup(void)
{
    static const char *const dll[] = { "BGTunz.rsc", "bp.rsc", "com.rsc", "compre.rsc", "help.rsc", "lt.rsc" };
    static const struct { const char *name; int style, size; } font[] = {
        { "Geneva", 1, 10 }, { "Geneva", 0, 12 }, { "Geneva", 0, 14 }, { "Chicago", 0, 12 }, { "Chicago", 0, 14 },
        { "Arial", 0, 12 }, { "Arial", 1, 12 }, { "Dado", 0, 14 }, { "Jackie", 0, 16 }, { "Alien", 0, 12 },
        { "Alien", 0, 18 }, { "Arial", 0, 14 }, { "Arial", 1, 14 }, { "Arial", 1, 18 }, { "Times New Roman", 0, 12 }
    };
    for (int i = 0; i < (int)(sizeof dll / sizeof *dll); i++) natives_activate_dll(dll[i], 1);
    for (int i = 0; i < (int)(sizeof font / sizeof *font); i++) font_alias(font[i].name, font[i].style, font[i].size, 4100 + i);
    gtimer_add(1482, 10, "tremorTimer", 2 + 4);
}

static int cmd_install_cursors(vm *v, int argc, const value *argv, value *result);

void natives_init(vm *v)
{
    static const rect all = { 0, 0, CF5_SCREEN_W, CF5_SCREEN_H };
    V = v;
    player_init();
    for (int i = 0; i < ngiven_world; i++) {
        char name[96];
        value x = { VAL_NONE, 0, 0, NULL, NULL };
        const char *g = given_world[i].name;
        if (strncmp(g, "visitedCount.", 13) == 0) { player.area[area_id(g + 13)].visited = given_world[i].n; continue; }
        if (strncmp(g, "currentLevel.", 13) == 0) { player.area[area_id(g + 13)].level = given_world[i].n; continue; }
        if (strncmp(g, "currentDataset.", 15) == 0) {  /* of the level given before it */
            area_record *r = &player.area[area_id(g + 15)];
            r->dataset[r->level] = given_world[i].n;
            continue;
        }
        world_name(name, sizeof name, g, NULL);
        val_int(&x, given_world[i].n);
        vm_var_set(v, name, &x);
    }
    soundbank_set_finder(load_res);
    scene_init(&SC, NULL, 0, 0);
    scene_invalidate_screen(&SC, &all);
    vm_register_class(v, &c_ranimation);
    vm_register_class(v, &c_hotspot);
    vm_register_class(v, &c_character);
    vm_register_class(v, &c_queue);
    vm_register_class(v, &c_composite);
    vm_register_class(v, &c_random);
    vm_register_class(v, &c_sceneport);
    vm_register_class(v, &c_movie);
    vm_register_class(v, &c_worldport);
    vm_register_class(v, &c_resport);
    vm_register_class(v, &c_backpack);
    vm_register_class(v, &c_dsbank);
    vm_register_class(v, &c_ganswer);
    vm_register_class(v, &c_attrcont);
    vm_register_class(v, &c_puzzle);
    vm_register_class(v, &c_rtext);
    vm_register_class(v, &c_gtanswer);
    vm_register_class(v, &c_dgtanswer);
    vm_register_class(v, &c_vertcont);
    vm_register_class(v, &c_stackcont);
    vm_register_class(v, &c_gridcont);
    vm_register_class(v, &c_pbutton);
    vm_register_class(v, &c_graph);
    vm_register_class(v, &c_sndwave);
    vm_register_class(v, &c_simulator);
    vm_register_class(v, &c_multi);
    vm_register_class(v, &c_iwsmap);
    vm_register_class(v, &c_dialog);
    vm_register_class(v, &c_laptrap);
    vm_register_class(v, &c_kbdinp);
    vm_register_class(v, &c_sellist);
    vm_register_class(v, &c_predata);
    vm_register_command(v, "SetDoubleClicksEnabled", cmd_double_clicks);
    vm_register_command(v, "SetAnswerGoHomeSound", cmd_go_home_sound);
    vm_register_command(v, "SetAnswerPickUpSound", cmd_pick_up_sound);
    vm_register_command(v, "SetAnswerSnapSound", cmd_snap_sound);
    vm_register_command(v, "PlaySound", cmd_playsound);
    vm_register_command(v, "KillSound", cmd_killsound);
    vm_register_command(v, "PauseSound", cmd_pausesound);
    vm_register_command(v, "ResumeSound", cmd_resumesound);
    vm_register_command(v, "IntersectTest", cmd_intersect);
    vm_register_command(v, "StartTransition", cmd_start_transition);
    vm_register_command(v, "EndTransition", cmd_end_transition);
    vm_register_command(v, "SubstituteFont", cmd_substitute_font);
    vm_register_command(v, "InstallCursors", cmd_install_cursors);
}

/* A relay (yThread_ServiceAll -> YThread::set): the old script's objects go with its heap. Every action
 * stops first, so none runs on a character or animation already freed, then the VM drops the objects and
 * all variables but the RWorldPort state, and the actions are freed. The scene port's background music
 * keeps playing: the next scene's backgroundMusicID replaces it only if it differs (the port's reading,
 * not checked against the engine). */
void natives_end_scene(void)
{
    for (action *a = all_actions; a; a = a->next_all) a->active = a->pending = 0;
    mixer_stop_all_but(music_id);
    soundbank_flush_except(music_id);
    drag.a = NULL;
    bpdrag.b = NULL;
    if (quit_dialog) gtimers_disable(4, -1);
    dialog_free(quit_dialog);
    quit_dialog = NULL;
    vm_reset(V, "world.");
    while (all_actions) {
        action *a = all_actions;
        all_actions = a->next_all;
        if (a->kind == A_ANIM) ranim_free(a->anim);  /* the only animations an action owns */
        if (a->kind == A_MOVIE) rmovie_free(a->movie);
        free(a->kids);
        val_free(&a->val);
        free(a);
    }
    nscene_ports = 0;
    nchars = 0;
    depth = 0;
}

/* app_RunAndPlayExitMovie, after its message loop */
int natives_exit_movie(void)
{
    rmovie *r;
    natives_end_scene();
    mixer_stop_tag(music_id);
    music_id = 0;
    shake.on = 0;
    shake_view(0, 0);
    r = rmovie_new("MVAdExit.smk", 16, 16, 1, NULL, NULL);
    return r && rmovie_start(r);
}

scene *natives_scene(void) { return &SC; }

/* the scene's clock (NOW) stands still while a movie plays */
void natives_set_time(uint32_t now_ms)
{
    static uint32_t last, stopped;
    real_now = now_ms;
    if (movie_on()) stopped += now_ms - last;
    last = now_ms;
    NOW = now_ms - stopped;
}

void natives_update(uint32_t now_ms)
{
    rmovie *r;
    natives_set_time(now_ms);
    gtimers_tick();
    shake_tick();
    if ((r = movie_on()) != NULL) { rmovie_update(r, now_ms); return; }
    for (int i = 0; i < nchars; i++) ch_update(chars[i]);
    for (int i = 0; i < npacks; i++) bp_update(packs[i]);
    laptrap_update();
    depth = 0;
    /* actions made during the pass go to the front of the list and wait for the next frame */
    for (action *a = all_actions, *next; a; a = next) {
        next = a->next_all;
        action_update(a);
    }
    anim_clock(NOW);
    scene_update(&SC, NOW);
    anim_prepare(&SC);
}

/* A movable answer under the button follows the pointer from the press (pickedUp) to the release
 * (dropped), holding the point it was grabbed by. */
void natives_pointer(const plat_pointer *p)
{
    int x = p->x + SC.view_x, y = p->y + SC.view_y;
    rmovie *r = movie_on();
    for (int i = 0; i < nscene_ports && !open_dialogs; i++) {  /* a dialog unhooks the key handler */
        /* fireSpacebarOrReturnPressed: each port that has a handler */
        if (p->keys & PLAT_KEY_SPACE) fire(scene_ports[i], "spacebarPressed");
        else if (p->keys & PLAT_KEY_RETURN) fire(scene_ports[i], "returnPressed");
    }
    if (p->key && !r) kbd_press(p->key);
    if (p->key && r && !kbd && !lap && strcmp(p->key, "Esc") == 0) { quit_ask(); return; }
    if (r) {
        /* it lies over everything (trSetSpecialZ) */
        if ((p->pressed & PLAT_BUTTON_LEFT) && r->obj) fire(r->obj, "mouseDown");
        if (lap && lap->movie == r && p->keys) rmovie_over(r);
        return;
    }
    if (tracked) {
        pbutton_track(x, y, (p->released & PLAT_BUTTON_LEFT) || !(p->buttons & PLAT_BUTTON_LEFT));
        return;
    }
    if (bpdrag.b) {
        bp_drag(x, y, (p->released & PLAT_BUTTON_LEFT) || !(p->buttons & PLAT_BUTTON_LEFT));
        return;
    }
    if (drag.a) {
        answer_move(drag.a, x - drag.dx, y - drag.dy);
        if (p->released & PLAT_BUTTON_LEFT || !(p->buttons & PLAT_BUTTON_LEFT)) {
            pz_answer *a = drag.a;
            drag.a = NULL;
            answer_dropped(a);
        }
        return;
    }
    if (p->pressed & PLAT_BUTTON_LEFT) {
        trinket *t = scene_hit(&SC, x, y);
        pz_answer *a = answer_at(t);
        if (a && a->movable && a->touchy && !a->hidden) {
            rect b = answer_box(a);
            drag.a = a;
            drag.dx = x - b.x0;
            drag.dy = y - b.y0;
            answer_picked_up(a);
            if (drag.a == a) answer_top(a);  /* after "pickedUp", which may change the z */
            if (drag.a && (p->released & PLAT_BUTTON_LEFT)) { drag.a = NULL; answer_dropped(a); }
            return;
        }
        if (bp_press(t, x, y)) {
            if (p->released & PLAT_BUTTON_LEFT) bp_drag(x, y, 1);
            return;
        }
        if (!t)
            fire_ports("backgroundClicked");
    }
    scene_pointer(&SC, p);
}

/* ---------------------------------------------------------------- the cursor */

/* The cursors are ASEQ pictures of COMPRE.RSC (InstallCursors, cursor_LoadAnimated); the point of each is
 * from the table at 004d0768. */
enum { CUR_NORMAL = 4061, CUR_HOT, CUR_FINGER, CUR_HAND, CUR_HOLD, CUR_FIRST = CUR_NORMAL, CUR_LAST = 4076 };
static const uint8_t cursor_point[CUR_LAST - CUR_FIRST + 1][2] = {
    { 1, 2 }, { 1, 1 }, { 7, 1 }, { 7, 5 }, { 11, 6 }, { 16, 1 }, { 30, 13 }, { 1, 13 },
    { 17, 31 }, { 3, 1 }, { 28, 1 }, { 1, 28 }, { 30, 28 }, { 15, 15 }, { 6, 22 }, { 14, 2 }
};
static struct { aseq a; aseq_cel c; int state; } cursors[CUR_LAST - CUR_FIRST + 1];  /* state: 1 loaded, -1 none */

static int cursor_load(int id)
{
    int i = id - CUR_FIRST;
    size_t size;
    void *data;
    if (id < CUR_FIRST || id > CUR_LAST) return -1;
    if (cursors[i].state) return cursors[i].state > 0 ? i : -1;
    natives_activate_dll("COMPRE.RSC", 1);
    data = load_res("ASEQ", id, &size);
    cursors[i].state = data && aseq_parse(&cursors[i].a, data, size) == 0 && aseq_cel_info(&cursors[i].a, 0, &cursors[i].c) == 0 ? 1 : -1;
    if (cursors[i].state > 0) return i;
    free(data);
    vm_log("natives: no cursor %d\n", id);
    return -1;
}

static int cmd_install_cursors(vm *v, int argc, const value *argv, value *result)
{
    (void)v; (void)argc; (void)argv;
    for (int id = CUR_NORMAL; id <= CUR_HOLD; id++) cursor_load(id);
    val_int(result, 0);
    return 0;
}

/* app_SetCursorUnderMouse: that of the trinket under the pointer, or of the one held */
static int cursor_id(int x, int y)
{
    const trinket *t;
    const pz_answer *a;
    int held = 1, id;
    if (drag.a) return drag.a->grab ? drag.a->grab : CUR_HOLD;
    if (bpdrag.b) return bpdrag.what == BPD_TAB ? CUR_HOT : CUR_HOLD;
    if (tracked) return tracked->r->a.t.cursor;
    t = SC.pressed;
    if (!t) { held = 0; t = scene_hit(&SC, x, y); }
    if (!t) return CUR_NORMAL;
    if ((a = answer_at(t)) != NULL) {
        id = held ? a->grab : a->cursor;
        return id ? id : held ? CUR_HOLD : CUR_HAND;
    }
    id = held ? t->grab : t->cursor;
    return id ? id : CUR_FINGER;
}

void natives_draw_cursor(uint8_t *fb, const plat_pointer *p)
{
    rect r;
    int id, i;
    if (movie_on()) return;  /* a movie hides it */
    id = cursor_id(p->x + SC.view_x, p->y + SC.view_y);
    i = cursor_load(id);
    if (i < 0 && (i = cursor_load(CUR_NORMAL)) < 0) return;
    r.x0 = p->x - cursor_point[i][0];
    r.y0 = p->y - cursor_point[i][1];
    r.x1 = r.x0 + cursors[i].c.width;
    r.y1 = r.y0 + cursors[i].c.height;
    {
        rect c = r;
        int w;
        if (c.x0 < 0) c.x0 = 0;
        if (c.y0 < 0) c.y0 = 0;
        if (c.x1 > CF5_SCREEN_W) c.x1 = CF5_SCREEN_W;
        if (c.y1 > CF5_SCREEN_H) c.y1 = CF5_SCREEN_H;
        w = c.x1 - c.x0;
        if (w > 0 && c.y1 > c.y0 && (size_t)(w * (c.y1 - c.y0)) <= sizeof under.pix) {
            under.on = 1;
            under.r = c;
            for (int y = c.y0, k = 0; y < c.y1; y++, k += w) memcpy(under.pix + k, fb + y * CF5_SCREEN_W + c.x0, (size_t)w);
        } else {
            scene_invalidate_screen(&SC, &r);  /* so the next picture has the scene there again */
        }
    }
    aseq_draw_cel(&cursors[i].a, 0, fb, CF5_SCREEN_W, CF5_SCREEN_H, r.x0, r.y0, NULL);
    if (vm_trace) {
        static int last;
        if (i != last) vm_log("cursor %d at (%d,%d)\n", CUR_FIRST + i, p->x, p->y);
        last = i;
    }
}

/* ---------------------------------------------------------------- the port's own messages (saves) */

/* the game's Arial 14 bold; colours 0 and 255 are black and white in every scene */
#define NOTICE_FONT 4112

void natives_message(uint8_t *fb, const char *const *line, int n)
{
    static const rect all = { 0, 0, CF5_SCREEN_W, CF5_SCREEN_H };
    static const plat_rgb black = { 0, 0, 0 }, white = { 255, 255, 255 };
    const nfnt *f = font_get(NOTICE_FONT);
    memset(fb, 0, CF5_SCREEN_W * CF5_SCREEN_H);
    plat_set_palette(0, 1, &black);
    plat_set_palette(255, 1, &white);
    for (int i = 0; f && i < n; i++) {
        size_t len = strlen(line[i]);
        nfnt_draw(f, fb, &all, (CF5_SCREEN_W - nfnt_text_width(f, line[i], len)) / 2, 200 + i * 24, line[i], len, 255);
    }
}

static struct { char text[96]; uint32_t ms, until; int up; } notice;

void natives_notice(const char *text, uint32_t ms)
{
    vm_log("notice: %s\n", text);
    snprintf(notice.text, sizeof notice.text, "%s", text);
    notice.ms = ms;
}

void natives_draw_notice(uint8_t *fb)
{
    const nfnt *f;
    rect r;
    size_t n = strlen(notice.text);
    if (!n || SC.black || movie_on() || !(f = font_get(NOTICE_FONT))) return;  /* shown once a scene is up */
    if (!notice.up) { notice.up = 1; notice.until = real_now + notice.ms; }
    r.x0 = (CF5_SCREEN_W - nfnt_text_width(f, notice.text, n)) / 2 - 8;
    r.x1 = CF5_SCREEN_W - r.x0;
    r.y1 = CF5_SCREEN_H - 8;
    r.y0 = r.y1 - f->ascent - f->descent - 8;
    if (r.x0 < 0) { r.x0 = 0; r.x1 = CF5_SCREEN_W; }
    scene_invalidate_screen(&SC, &r);
    if ((int32_t)(real_now - notice.until) >= 0) { notice.text[0] = 0; notice.up = 0; return; }
    for (int y = r.y0; y < r.y1; y++) memset(fb + y * CF5_SCREEN_W + r.x0, 0, (size_t)(r.x1 - r.x0));
    nfnt_draw(f, fb, &r, r.x0 + 8, r.y0 + 4 + f->ascent, notice.text, n, 255);
}

int natives_click_point(const char *var_name, int *sx, int *sy)
{
    vm_obj *o = vm_find_object(V, var_name);
    const trinket *t = NULL;
    if (!o) return -1;
    if (o->cls == &c_character && ((character *)o->data)->set) t = &((character *)o->data)->set->a.t;
    else if (o->cls == &c_ranimation) t = &((ranim *)o->data)->a.t;
    else if (o->cls == &c_hotspot) t = &((hotspot *)o->data)->t;
    else if (object_answer(o) && object_answer(o)->gfx) t = &object_answer(o)->gfx->a.t;
    if (!t) return -1;

    /* the first point on a 12-pixel grid, from the middle out, where a click lands on it */
    {
        int w = t->box.x1 - t->box.x0, h = t->box.y1 - t->box.y0, tests = 0;
        for (int dy = 0; dy <= h / 2 && tests < 400; dy += 12)
            for (int sgn = -1; sgn <= 1; sgn += 2)
                for (int dx = 0; dx <= w / 2 && tests < 400; dx += 12, tests++) {
                    int x = t->box.x0 + w / 2 + dx, y = t->box.y0 + h / 2 + sgn * dy;
                    trinket *h = scene_hit(&SC, x, y);
                    if (h && (h == t || (o->cls == &c_character && ch_owns(o->data, h)))) { *sx = x - SC.view_x; *sy = y - SC.view_y; return 0; }
                }
    }
    return -1;
}
