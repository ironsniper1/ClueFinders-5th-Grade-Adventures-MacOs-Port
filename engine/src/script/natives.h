/* The engine's script classes, over src/engine: what a scene script creates and drives.
 *   RResourcePort  activateDLL / deactivateAllDLLs (cache* calls are no-ops: everything loads on demand)
 *   RScenePort     scene <id> (palette + background), background music, backgroundClicked
 *   RWorldPort     the game's saved state: currentLocation, visitedCount, previousLocation ...
 *   RAnimation     an ASEQ trinket (decomp: RAnimation::factory, OMAnimation)
 *   RCharacter     a "set" pose with fidget groups, speech layers and playAnim (decomp: RCharacter)
 *   RHotSpot       an invisible clickable rectangle
 *   RQueue, RCompositeAction and the actions they hold (decomp: ActionContainer::sobAdd, RQueue::halt ...)
 *   RBackPack      the open backpack: pouches, items dragged out of it (decomp: RBackPack)
 *   RSmackerMovie  a movie; while it plays the scene stands still (MovieAction plays one in a queue)
 *   commands       PlaySound, StartTransition, EndTransition, SubstituteFont, InstallCursors */
#ifndef CF5_NATIVES_H
#define CF5_NATIVES_H

#include "vm.h"
#include "../engine/trinket.h"

void   natives_init(vm *v);
void   natives_seed(uint32_t seed);  /* where the engine's own random choices start */
void   natives_activate_dll(const char *name, int permanent);  /* RSC\<name> */
scene *natives_scene(void);
void natives_end_scene(void);  /* before the next script loads: drop the old scene's objects and actions */
void   natives_set_time(uint32_t now_ms);
void   natives_update(uint32_t now_ms);           /* the movie, or characters, actions and trinkets; posts their events */
void   natives_render(uint8_t *fb);               /* the scene, or the movie over it */
int    natives_movie_on(void);
int    natives_exit_movie(void);  /* the scene ends, all sound stops and MVAdExit.smk starts: 0 if it can't */
int  natives_quit_wanted(void);  /* "yes" in the quit dialog */
void   natives_pointer(const plat_pointer *p);   /* clicks: trinkets, else backgroundClicked; the keys */
/* a screen point that is on the object a variable holds (an opaque pixel of a character or animation) */
int    natives_click_point(const char *var_name, int *sx, int *sy);

void   natives_skip_startup(void);  /* what STARTUP.MPS sets, when the game starts at another script */
void   natives_draw_cursor(uint8_t *fb, const plat_pointer *p);  /* over the finished picture */
void   natives_test_timers(uint32_t ms);  /* for tests: the global timers' time, before the first scene */

void   natives_give_world(const char *name, int n);  /* for tests: a RWorldPort value ("inGame") before the first scene */
void   natives_give_item(int item, int count);     /* for tests: backpack items before a scene starts */
void   natives_give_player(const char *name);          /* for tests: a name in the sign-in list */

/* the players and their progress as text, for save.c: natives_save_text's is the caller's to free;
 * natives_load_text puts them in the sign-in list, and gives their number */
char  *natives_save_text(size_t *len);
int    natives_load_text(const char *text);
void   natives_message(uint8_t *fb, const char *const *line, int n);  /* a black page of text, before the first scene */
void   natives_notice(const char *text, uint32_t ms);  /* a line at the bottom of the picture for a while */
void   natives_draw_notice(uint8_t *fb);

#endif
