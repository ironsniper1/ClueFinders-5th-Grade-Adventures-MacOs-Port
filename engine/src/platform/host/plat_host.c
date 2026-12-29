/* PC test platform (tools/hostrun): no window and no sound card. Time is virtual (one 60 Hz frame per
 * plat_present), audio is consumed at the real rate and counted, clicks come from CF5_CLICKS and
 * screenshots go to BMP files at the times in CF5_SHOTS, so a run is repeatable.
 *   CF5_CLICKS="5000:300:250,9000:120:400"   time_ms:x:y (screen coordinates)
 *   CF5_DRAGS="5000:600:240:30:50"            time_ms:x1:y1:x2:y2 (pressed, moved for 0.5 s, released)
 *   CF5_KEYS="5000:32,9000:13"               time_ms:key (a character code; 8 Backspace, 13 Return, 18 Ctrl-R, 27 Esc)
 *   CF5_SHOTS="3000,6000"                   writes shot_<ms>.bmp in the current folder
 *   CF5_END=30000                            quits at this time (default 30000) */
#include "../platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t fb[CF5_SCREEN_W * CF5_SCREEN_H];
static plat_rgb pal[256];
static uint64_t frame_no;
static unsigned long audio_written;
static int audio_rate = 22050;

static uint32_t now_ms(void) { return (uint32_t)(frame_no * 1000 / 60); }

int plat_init(const char *self) { return 0; }
/* CF5_PC=1: as the Windows program (no on-screen keyboard, no memory card in the messages) */
int plat_is_pc(void) { return getenv("CF5_PC") != NULL; }
void plat_shutdown(void) {}
uint8_t *plat_framebuffer(void) { return fb; }

void plat_set_palette(int first, int count, const plat_rgb *colors)
{
    for (int i = 0; i < count && first + i < 256; i++) pal[first + i] = colors[i];
}

static void write_bmp(const char *path)
{
    FILE *f = fopen(path, "wb");
    uint8_t h[54 + 1024];
    uint32_t size = 54 + 1024 + CF5_SCREEN_W * CF5_SCREEN_H;
    if (!f) return;
    memset(h, 0, sizeof h);
#define P32(o, v) do { h[o] = (uint8_t)(v); h[o + 1] = (uint8_t)((v) >> 8); h[o + 2] = (uint8_t)((v) >> 16); h[o + 3] = (uint8_t)((v) >> 24); } while (0)
    h[0] = 'B'; h[1] = 'M';
    P32(2, size); P32(10, 54 + 1024); P32(14, 40); P32(18, CF5_SCREEN_W); P32(22, CF5_SCREEN_H);
    h[26] = 1; h[28] = 8; P32(46, 256);
    for (int i = 0; i < 256; i++) { h[54 + i * 4] = pal[i].b; h[55 + i * 4] = pal[i].g; h[56 + i * 4] = pal[i].r; }
    fwrite(h, 1, sizeof h, f);
    for (int y = CF5_SCREEN_H - 1; y >= 0; y--) fwrite(fb + y * CF5_SCREEN_W, 1, CF5_SCREEN_W, f);
    fclose(f);
#undef P32
}

/* the next number in a list like "3000,6000" or "5000:300:250,..." */
static const char *next_num(const char *s, long *out)
{
    char *end;
    if (!s) return NULL;
    while (*s == ',' || *s == ':' || *s == ' ') s++;
    if (!*s) return NULL;
    *out = strtol(s, &end, 10);
    return end == s ? NULL : end;
}

void (*plat_host_frame)(uint32_t now);  /* a test looks at each frame (hostrun.c) */

void plat_present(void)
{
    uint32_t before = now_ms(), after;
    const char *s = getenv("CF5_SHOTS");
    long t;
    if (plat_host_frame) plat_host_frame(before);
    frame_no++;
    after = now_ms();
    while ((s = next_num(s, &t)) != NULL)
        if ((uint32_t)t > before && (uint32_t)t <= after) {
            char name[64];
            snprintf(name, sizeof name, "shot_%05ld.bmp", t);
            write_bmp(name);
            printf("host: wrote %s\n", name);
        }
}

void plat_poll_input(plat_pointer *out)
{
    static int x = 320, y = 240, held, done;  /* done: clicks already given */
    const char *s = getenv("CF5_CLICKS"), *e = getenv("CF5_END");
    uint32_t now = now_ms();
    long t, cx, cy;
    out->pressed = out->released = 0;
    if (held) { held = 0; out->released = PLAT_BUTTON_LEFT; }
    /* a click at the first frame at or after its time: pressed now, released on the next poll */
    for (int k = 0; (s = next_num(s, &t)) && (s = next_num(s, &cx)) && (s = next_num(s, &cy)); k++)
        if (k == done && (uint32_t)t <= now) { x = (int)cx; y = (int)cy; out->pressed = PLAT_BUTTON_LEFT; held = 1; done++; break; }
    /* a drag: pressed at x1,y1 at its time, moved to x2,y2 over half a second, released there */
    {
        static int dragging, ddone;
        static long dt, dx1, dy1, dx2, dy2;
        const char *d = getenv("CF5_DRAGS");
        if (!dragging && !out->pressed && !held) {
            for (int k = 0; (d = next_num(d, &t)) && (d = next_num(d, &cx)) && (d = next_num(d, &cy)) &&
                            (d = next_num(d, &dx2)) && (d = next_num(d, &dy2)); k++)
                if (k == ddone && (uint32_t)t <= now) {
                    dt = t; dx1 = cx; dy1 = cy;
                    x = (int)cx; y = (int)cy;
                    out->pressed = PLAT_BUTTON_LEFT;
                    dragging = 1;
                    ddone++;
                    break;
                }
        } else if (dragging) {
            long el = (long)now - dt;
            if (el >= 500) {
                x = (int)dx2; y = (int)dy2;
                if (el >= 550) { dragging = 0; out->released = PLAT_BUTTON_LEFT; }
            } else {
                x = (int)(dx1 + (dx2 - dx1) * el / 500);
                y = (int)(dy1 + (dy2 - dy1) * el / 500);
            }
        }
        out->x = x;
        out->y = y;
        out->buttons = held || (dragging && !out->released) ? PLAT_BUTTON_LEFT : 0;
    }
    {
        static int kdone;
        const char *ks = getenv("CF5_KEYS");
        long key;
        static char ch[2];
        out->keys = 0;
        out->key = NULL;
        for (int k = 0; (ks = next_num(ks, &t)) && (ks = next_num(ks, &key)); k++)
            if (k == kdone && (uint32_t)t <= now) {
                out->keys = key == 32 ? PLAT_KEY_SPACE : key == 13 ? PLAT_KEY_RETURN : 0;
                ch[0] = (char)key;
                out->key = key == 13 ? "Return" : key == 8 ? "Backspace" : key == 18 ? "Ctrl-R" : key == 27 ? "Esc" : ch;
                kdone++;
                break;
            }
    }
    out->quit = now >= (uint32_t)(e ? atol(e) : 30000);
}

uint32_t plat_ticks_ms(void) { return now_ms(); }

/* CF5_SEED: a number, as the log of another run gives it; without it every run is the same */
uint32_t plat_seed(void)
{
    const char *s = getenv("CF5_SEED");
    return s ? (uint32_t)strtoul(s, NULL, 10) : 0;
}

int plat_audio_open(int rate, int channels) { (void)channels; audio_rate = rate; return 0; }
int plat_audio_room(void)
{
    /* what real hardware would have played by now */
    unsigned long due = (unsigned long)((uint64_t)now_ms() * (uint64_t)audio_rate / 1000);
    static unsigned long silence;  /* time with nothing to play is gone: the buffer holds 5120 frames, as audsrv's */
    if (due > audio_written + silence + 5120) silence = due - audio_written - 5120;
    return due > audio_written + silence ? (int)(due - audio_written - silence) : 0;
}
int plat_audio_write(const int16_t *samples, size_t frames) { (void)samples; audio_written += frames; return (int)frames; }
void plat_audio_close(void) {}

/* The memory card is the folder CF5_SAVE_DIR (none: no saves). CF5_CARD=none or blank: what is in the slot at first;
 * blank becomes good by formatting. CF5_SWAP=ms: from then on the card is the folder CF5_SAVE_DIR2, or none.
 * CF5_CUT=n: writing stops after n bytes, as when the card is pulled out. */
static int card_formatted, card_seen_second, save_result;
static const char *card_dir(void)
{
    const char *s = getenv("CF5_SWAP");
    return getenv(s && now_ms() >= (uint32_t)atol(s) ? "CF5_SAVE_DIR2" : "CF5_SAVE_DIR");
}
static int card_second(void) { const char *s = getenv("CF5_SWAP"); return s && now_ms() >= (uint32_t)atol(s); }
int plat_card_status(void)
{
    const char *c = getenv("CF5_CARD");
    if (!getenv("CF5_SAVE_DIR")) return PLAT_CARD_OFF;
    card_seen_second = card_second();
    if (!card_dir()) return PLAT_CARD_NONE;
    if (c && !card_second() && strcmp(c, "none") == 0) return PLAT_CARD_NONE;
    if (c && !card_second() && strcmp(c, "blank") == 0 && !card_formatted) return PLAT_CARD_BLANK;
    return PLAT_CARD_OK;
}
int plat_card_format(void) { card_formatted = 1; return 0; }
static FILE *save_open(int slot, const char *mode)
{
    char path[CF5_PATH_MAX];
    snprintf(path, sizeof path, "%s/save%d", card_dir(), slot);
    return fopen(path, mode);
}
long plat_save_read(int slot, void *buf, size_t max)
{
    FILE *f = save_open(slot, "rb");
    long n;
    if (!f) return -1;
    n = (long)fread(buf, 1, max, f);
    fclose(f);
    return n;
}
void plat_save_write(int slot, const void *data, size_t size)
{
    const char *cut = getenv("CF5_CUT");
    FILE *f;
    save_result = PLAT_SAVE_FAILED;
    if (card_second() != card_seen_second && card_dir()) { card_seen_second = card_second(); save_result = PLAT_SAVE_CHANGED; return; }
    if (plat_card_status() != PLAT_CARD_OK || !(f = save_open(slot, "r+b")) ) {
        if (plat_card_status() != PLAT_CARD_OK || !(f = save_open(slot, "wb"))) return;
    }
    if (cut && (size_t)atol(cut) < size) fwrite(data, 1, (size_t)atol(cut), f);
    else if (fwrite(data, 1, size, f) == size) save_result = PLAT_SAVE_DONE;
    fclose(f);
}
int plat_save_poll(void) { return save_result; }

/* CF5_DISK=300 plays a disk of 300 KB/s: a movie's file then comes in the background at that speed */
struct plat_ahead { FILE *f; uint32_t t0; size_t taken; int rate; };
plat_ahead *plat_ahead_open(FILE *f)
{
    const char *r = getenv("CF5_DISK");
    plat_ahead *a = r ? calloc(1, sizeof *a) : NULL;
    if (!a) return NULL;
    a->f = f;
    a->rate = atoi(r);
    a->t0 = plat_ticks_ms();
    return a;
}
int plat_ahead_ready(plat_ahead *a, size_t n) { return (uint64_t)(plat_ticks_ms() - a->t0) * (unsigned)a->rate >= a->taken + n; }
size_t plat_ahead_read(plat_ahead *a, void *buf, size_t n) { a->taken += n; return fread(buf, 1, n, a->f); }
void plat_ahead_close(plat_ahead *a) { free(a); }

/* CF5_DATA: the game's folder (default: data) */
const char *plat_data_root(void)
{
    static char root[CF5_PATH_MAX];
    const char *s = getenv("CF5_DATA");
    if (!root[0]) snprintf(root, sizeof root, "%s/", s && *s ? s : "data");
    return root;
}
