/* The players' saves: what save_LoadAll and save_WriteAll do with a file in the original, on a memory card. */
#ifndef CF5_SAVE_H
#define CF5_SAVE_H

void save_start(void);    /* before the first script: looks at the card (asks before formatting it), loads the players */
void save_request(void);  /* StartTransition: write them, if anything changed; goes on in the background */
void save_update(void);   /* every frame */
void save_finish(void);   /* leaving the game: write, and wait until it is done */

#endif
