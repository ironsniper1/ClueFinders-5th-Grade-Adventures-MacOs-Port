/* Animations: a trinket that plays an ASEQ sequence (decomp: OMAnimation::trUpdate, processFrame,
 * doSeqPos, getMSecPerFrame, setSequence). */
#ifndef CF5_ANIM_H
#define CF5_ANIM_H

#include "trinket.h"
#include "bake.h"

enum { ANIM_STOPPED, ANIM_PLAYING, ANIM_PAUSED };

typedef struct anim anim;
typedef struct { aseq_step *step; int count; } anim_steps;
struct anim {
    trinket t;
    aseq a;
    void *data;         /* the ASEQ resource; owned */
    anim_steps *own;    /* per sequence, its steps once anim_attach_sound has changed them; or NULL */
    bake_bank *bank;    /* its file's baked cels, or NULL */
    int seq;            /* current sequence */
    int pos;            /* step index (field_0x150) */
    int cel;            /* cel on screen, -1 none */
    int reg_x, reg_y;   /* registration point: the screen position of step offsets (0, 0) */
    int state;          /* ANIM_* (field_0x148: 0 stopped, 1 playing, 2 paused) */
    int repeat;         /* repeatCount: 0 stop at the end, 1 hold the last frame, n > 1 loop n-1 times, < 0 forever */
    uint32_t next_ms;   /* when the next step is due (field_0x140) */
    int timed;          /* next_ms counts; not yet for an animation just set going (field_0x140 = 0) */
    int held;           /* set to the frame on screen: once running it shows that one again for its full time */
    int sound_on;
    int  (*on_sound)(anim *a, int sound_id);         /* step -101; nonzero if a sound started */
    void (*on_event)(anim *a, int code, int extra);  /* steps <= -500 (sobPass "special") */
    void (*on_click)(anim *a);
    void (*on_frame)(anim *a);                       /* playback has shown a step's cel (RAnimation::checkSeqPos) */
};

/* Takes ownership of data (free()d by anim_free). 0 on success. */
int  anim_init(anim *a, void *data, size_t size, int z, const char *name);
void anim_free(anim *a);
void anim_set_sequence(anim *a, int seq);
/* The engine moves all animations together, on a clock of 8 ticks a second and one frame per tick at most
 * (anim_TickFrameClock). Called once per update pass, before the animations'. */
void anim_clock(uint32_t now_ms);
/* Between ticks: bakes the next cels of the scene's large animations, a part in each frame. */
void anim_prepare(scene *s);
void anim_play(anim *a, int repeat);                   /* start, or resume; nothing for one that runs */
void anim_unpause(anim *a);                            /* OMAnimation::unPause */
int  anim_is_playing(const anim *a);
void anim_stop(anim *a);                               /* hide and rewind */
void anim_pause(anim *a);
void anim_show_first_frame(anim *a);                   /* the still the scene shows before a script plays it */
/* As a new OMAnimation: no repeats, its first frame set up. It waits there if its steps begin with a pause
 * (anim_StartSequence: setFrame(1)), or else runs. */
void anim_begin(anim *a);
/* Replaces the current sequence's steps (addSequence); takes over the malloc'd list. */
void anim_set_steps(anim *a, aseq_step *step, int count);
/* Frames are the steps that show a cel, counted from 1 (OMAnimation::getNumberOfFrames, getFrame).
 * anim_set_frame shows frame n and pauses there (OMAnimation::setFrame: setSequencePos, then pause). */
int  anim_frame_count(const anim *a);
int  anim_get_frame(const anim *a);
void anim_set_frame(anim *a, int n);
void anim_offset(anim *a, int dx, int dy);              /* moves it (registration point and box) */

/* Adds a sound step before frame n (n -1: the one on screen) of the current sequence (OMAnimation::attachSound). */
void anim_attach_sound(anim *a, int sound_id, int n);

#endif
