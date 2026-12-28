/* The players' saves (decomp: save_LoadAll, save_WriteAll, worldport_SaveAndClose).
 * The original writes them at every StartTransition and when the game closes, first to a temporary file. Here two
 * files take turns: the older one is overwritten, so a write that is cut short (power, card pulled out) leaves the
 * one before it. On a PC they are two files in a folder, handled the same way. Each starts with a 64-byte header: the number of the save, the length and a checksum of the text
 * after it (natives_save_text), and an id that tells one card's saves from another's. */
#include "save.h"
#include "platform/platform.h"
#include "script/natives.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HEADER 64
#define SAVE_MAX (512 * 1024)
#define NOTICE_MS 6000

static struct {
    int on;          /* there is a place for saves (not in most PC tests) */
    int checked;     /* what is on the card in the slot is known to be ours, or nothing */
    int told;        /* the player knows that there is no card to save on: not said again */
    int busy, again; /* writing; asked for once more meanwhile */
    unsigned long id, gen;
    int slot;        /* the file to write next */
    char *last;      /* the text on the card */
    char *writing;
} S;

static unsigned long checksum(const char *p, size_t n)  /* CRC-32 */
{
    uint32_t c = 0xffffffffu;
    while (n--) {
        c ^= (uint8_t)*p++;
        for (int k = 0; k < 8; k++) c = c & 1 ? c >> 1 ^ 0xedb88320u : c >> 1;
    }
    return (unsigned long)(c ^ 0xffffffffu);
}

typedef struct { int state; unsigned long id, gen; char *text; } savefile;
enum { SF_NONE, SF_GOOD, SF_BAD, SF_NEWER, SF_UNREADABLE };

static savefile read_slot(int slot)
{
    savefile f = { SF_NONE, 0, 0, NULL };
    char *buf = malloc(SAVE_MAX);
    long n = buf ? plat_save_read(slot, buf, SAVE_MAX) : -2;
    unsigned long len = 0, crc = 0;
    int version = 0;
    if (n < 0) { f.state = n == -1 ? SF_NONE : SF_UNREADABLE; free(buf); return f; }
    f.state = SF_BAD;
    if (n > HEADER) {
        buf[HEADER - 1] = 0;
        if (sscanf(buf, "CF5SAVE %d id %lx gen %lu len %lu crc %lx", &version, &f.id, &f.gen, &len, &crc) == 5) {
            if (version > 1) f.state = SF_NEWER;
            else if (len <= (unsigned long)(n - HEADER) && checksum(buf + HEADER, len) == crc && (f.text = malloc(len + 1)) != NULL) {
                memcpy(f.text, buf + HEADER, len);
                f.text[len] = 0;
                f.state = SF_GOOD;
            }
        }
    }
    free(buf);
    return f;
}

/* both files, and which one is the latest: -1 for none. Sets the number and place of the next save. */
static int read_both(savefile f[2])
{
    int best = -1;
    for (int i = 0; i < 2; i++) {
        f[i] = read_slot(i);
        if (f[i].state == SF_GOOD && (best < 0 || f[i].gen > f[best].gen)) best = i;
    }
    S.gen = best < 0 ? 1 : f[best].gen + 1;
    S.slot = best < 0 ? 0 : !best;
    vm_log("save: file 0 %d, file 1 %d (1 good, 2 damaged), latest %d\n", f[0].state, f[1].state, best);
    return best;
}

static int either(const savefile f[2], int state) { return f[0].state == state || f[1].state == state; }

/* a card that was put in after the start: may it be written to? Not over saves that are not from this one. */
static int check_card(void)
{
    savefile f[2];
    int ok, other = 0;
    if (plat_card_status() != PLAT_CARD_OK) {
        if (!S.told) natives_notice("Progress is not saved: no formatted memory card in slot 1.", NOTICE_MS);
        S.told = 1;
        return 0;
    }
    read_both(f);
    ok = !either(f, SF_NEWER) && !either(f, SF_UNREADABLE);
    for (int i = 0; i < 2; i++) if (f[i].state == SF_GOOD && f[i].id != S.id) { other = 1; ok = 0; }
    for (int i = 0; i < 2; i++) free(f[i].text);
    if (!ok) natives_notice(other ? "Progress is not saved: this memory card has other ClueFinders players."
                                  : plat_is_pc() ? "Progress is not saved: the save files could not be read."
                                  : "Progress is not saved: the saves on the memory card could not be read.", NOTICE_MS);
    /* what was on the other card may not be on this one */
    if (ok) { free(S.last); S.last = NULL; S.checked = 1; }
    return ok;
}

static void begin_write(void)
{
    size_t len, size;
    char *text = natives_save_text(&len), *buf;
    if (!text) return;
    if (S.checked && S.last && strcmp(S.last, text) == 0) { free(text); return; }
    if (!S.checked && !check_card()) { free(text); return; }
    size = (HEADER + len + 4095) & ~(size_t)4095;  /* the card has no way to shorten a file */
    buf = size <= SAVE_MAX ? calloc(1, size) : NULL;
    if (!buf) { free(text); natives_notice("Progress is not saved: too many players.", NOTICE_MS); return; }
    snprintf(buf, HEADER, "CF5SAVE 1 id %08lx gen %lu len %lu crc %08lx", S.id, S.gen, (unsigned long)len, checksum(text, len));
    memcpy(buf + HEADER, text, len);
    plat_save_write(S.slot, buf, size);
    free(buf);
    free(S.writing);
    S.writing = text;
    S.busy = 1;
}

void save_request(void)
{
    if (!S.on) return;
    if (S.busy) S.again = 1;
    else begin_write();
}

void save_update(void)
{
    if (!S.busy) return;
    switch (plat_save_poll()) {
    case PLAT_SAVE_BUSY: return;
    case PLAT_SAVE_DONE:
        vm_log("save: number %lu written to file %d\n", S.gen, S.slot);
        S.told = 0;
        S.gen++;
        S.slot = !S.slot;
        free(S.last);
        S.last = S.writing;
        S.writing = NULL;
        break;
    case PLAT_SAVE_CHANGED:  /* nothing was written yet */
        vm_log("save: another card\n");
        S.checked = 0;
        S.again = 1;
        break;
    default:
        /* the file that was being written is now bad; the next try writes the same one again */
        vm_log("save: writing failed\n");
        S.checked = 0;
        natives_notice(plat_is_pc() ? "Progress is not saved: the save file could not be written."
                                    : "Progress is not saved: the memory card is full or was taken out.", NOTICE_MS);
    }
    S.busy = 0;
    if (S.again) { S.again = 0; begin_write(); }
}

void save_finish(void)
{
    uint32_t start = plat_ticks_ms();
    save_request();
    while (S.busy && plat_ticks_ms() - start < 15000) {
        plat_present();
        save_update();
    }
}

/* a page of text until a key, the card changes or the time is up: 1 for Triangle (Space), 0 for Cross (a click)
 * or the time, -1 if the card changed */
static int ask(const char *const *line, int n, int status, uint32_t ms)
{
    uint32_t start = plat_ticks_ms(), look = start + 1000;
    int r = 0;
    natives_message(plat_framebuffer(), line, n);
    while (plat_ticks_ms() - start < ms) {
        plat_pointer p;
        plat_present();
        plat_poll_input(&p);
        if (p.keys & PLAT_KEY_SPACE) { r = 1; break; }
        if (p.pressed & PLAT_BUTTON_LEFT) break;
        if ((int32_t)(plat_ticks_ms() - look) >= 0) {
            if (plat_card_status() != status) { r = -1; break; }
            look = plat_ticks_ms() + 1000;
        }
    }
    memset(plat_framebuffer(), 0, CF5_SCREEN_W * CF5_SCREEN_H);
    plat_present();
    return r;
}

void save_start(void)
{
    static const char *const none[] = { "There is no PlayStation 2 memory card in slot 1.",
        "Players and progress will not be saved.", "", "Put a memory card in, or press Cross to play without saving." };
    static const char *const blank[] = { "The memory card in slot 1 is not formatted.",
        "Formatting erases everything that is on it.", "", "Triangle: format the memory card", "Cross: play without saving" };
    static const char *const failed[] = { "The memory card could not be formatted.", "", "Press Cross to play without saving." };
    savefile f[2];
    int st, best, r;

    S.id = ((unsigned long)plat_seed() ^ plat_ticks_ms()) & 0xffffffffu;
    S.gen = 1;
    while ((st = plat_card_status()) != PLAT_CARD_OK) {
        if (st == PLAT_CARD_OFF) return;
        S.on = S.told = 1;
        vm_log("save: %s\n", st == PLAT_CARD_BLANK ? "the card is not formatted" : "no card");
        r = st == PLAT_CARD_BLANK ? ask(blank, 5, st, 30000) : ask(none, 4, st, 15000);
        if (r < 0) continue;
        if (st == PLAT_CARD_BLANK && r == 1) {
            r = plat_card_format();
            vm_log("save: formatting the card: %s\n", r == 0 ? "done" : "failed");
            if (r == 0) continue;
            ask(failed, 3, PLAT_CARD_BLANK, 15000);
        }
        return;
    }
    S.on = 1;
    best = read_both(f);
    if (best >= 0) {
        S.id = f[best].id;
        vm_log("save: number %lu read, %d players\n", f[best].gen, natives_load_text(f[best].text));
        S.checked = 1;
        S.last = f[best].text;
        f[best].text = NULL;
    } else if (either(f, SF_BAD)) natives_notice("The saved players are damaged and could not be read.", NOTICE_MS * 2);
    if (either(f, SF_NEWER) || either(f, SF_UNREADABLE)) {
        /* leave them alone */
        S.checked = 0;
        natives_notice("The saved players could not be read.", NOTICE_MS * 2);
    } else S.checked = 1;
    for (int i = 0; i < 2; i++) free(f[i].text);
}
