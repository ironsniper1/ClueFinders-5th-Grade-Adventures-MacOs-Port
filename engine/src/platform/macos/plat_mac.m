/* macOS platform layer (macOS 10.13 and later, Intel and Apple silicon), and the program's entry point.
 * System frameworks only.
 *   Picture  a resizable window that shows the 640x480 8-bit frame through a Core Animation layer (nearest
 *            neighbour), always 4:3. Ctrl+Cmd+F, Option+Return or F11: full screen.
 *   Input    mouse and keyboard, as the original. The game draws its own cursor, so macOS' is hidden over the picture.
 *   Sound    an Audio Queue, 16-bit stereo, that empties a ring filled by the game loop. Without a sound device the
 *            game runs silently.
 *   Files    --data <folder>, else inside the app (make mac-package), else the app's folder or one above it, else the
 *            folder picked last time, else any local volume with the game's CD, else a folder picked in a dialog
 *            (kept in cf5.ini).
 *   Saves    two files that take turns (save.c), cf5.ini and cf5.log, in ~/Library/Application Support/CF5. Not beside
 *            the app: macOS runs downloaded apps from a random read-only folder. */
#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#include <AudioToolbox/AudioToolbox.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/file.h>
#include <time.h>
#include <unistd.h>
#include "../platform.h"
#include "../../game.h"
#include "../../save.h"
#include "../../rsc/files.h"
#define vm_stats cf5_vm_stats  /* macOS has a function of this name */
#include "../../script/natives.h"
#include "pe_icon.h"

#define APP_TITLE @"ClueFinders 5th Grade Adventures"
#define FRAME_US 16667  /* 60 pictures a second */
#define DIR_MAX (CF5_PATH_MAX - 64)  /* a folder; the names of its files still fit behind it */

@interface GameView : NSView
@end
@interface GameDelegate : NSObject <NSApplicationDelegate, NSWindowDelegate>
@end

static NSWindow *window;
static GameView *view;
static GameDelegate *delegate;  /* NSApp and NSWindow hold their delegates weakly */
static CALayer *picture;        /* its frame is where the picture is in the view */
static NSCursor *blank;         /* a transparent cursor */
static CGColorSpaceRef rgb;
static id activity;
static int running;             /* the game loop is on: leaving goes through it, so it saves */
static int closing, cursor_hidden;
static char app_dir[DIR_MAX], save_dir[DIR_MAX], data_root[DIR_MAX], want_data[DIR_MAX];
static uint64_t t0;
static uint64_t held_us;        /* the clock stands still while a menu is open or the window is resized */

static uint8_t fb[CF5_SCREEN_W * CF5_SCREEN_H];  /* the game draws here */
static uint32_t palette[256];

/* ---------------------------------------------------------------- time */

static uint64_t real_us(void) { return (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t0) / 1000; }

uint32_t plat_ticks_ms(void) { return (uint32_t)((real_us() - held_us) / 1000); }

uint32_t plat_seed(void)
{
    uint32_t s = arc4random();
    return s ? s : 1;
}

/* ---------------------------------------------------------------- input */

enum { EV_MOVE, EV_DOWN, EV_UP };
#define EVENTS 256
static struct { int type, x, y; } events[EVENTS];
static unsigned ev_head, ev_tail;
#define KEYS 64
static char keys[KEYS][12];
static unsigned key_head, key_tail;

static int in_range(double v, int size) { return v < 0 ? 0 : v >= size ? size - 1 : (int)v; }

static void push_event(int type, NSEvent *e)
{
    NSPoint p = [view convertPoint:e.locationInWindow fromView:nil];
    CGRect r = picture.frame;
    if (r.size.width <= 0 || r.size.height <= 0) return;
    /* one move after another: only the last counts */
    if (type == EV_MOVE && ev_head != ev_tail && events[(ev_head - 1) % EVENTS].type == EV_MOVE) ev_head--;
    if (ev_head - ev_tail >= EVENTS) return;
    events[ev_head % EVENTS].type = type;
    events[ev_head % EVENTS].x = in_range((p.x - r.origin.x) * CF5_SCREEN_W / r.size.width, CF5_SCREEN_W);
    /* the view's y goes up, the game's down */
    events[ev_head % EVENTS].y = in_range((CGRectGetMaxY(r) - p.y) * CF5_SCREEN_H / r.size.height, CF5_SCREEN_H);
    ev_head++;
}

static void push_key(const char *name)
{
    if (key_head - key_tail >= KEYS) return;
    snprintf(keys[key_head++ % KEYS], sizeof keys[0], "%s", name);
}

/* Keep macOS' cursor away over the picture, but not under a menu or another window. Hiding alone isn't enough: macOS can
 * show a hidden cursor again without telling the app, so it is also made transparent, again every frame. NSCursor
 * counts the hides, so each is undone exactly once. */
static void update_cursor(int may_hide)
{
    int hide = 0;
    if (may_hide && NSApp.active && window.visible) {
        NSPoint p = [NSEvent mouseLocation];
        NSRect r = [window convertRectToScreen:[view convertRect:picture.frame toView:nil]];
        hide = NSPointInRect(p, r) && [NSWindow windowNumberAtPoint:p belowWindowWithWindowNumber:0] == window.windowNumber;
    }
    if (hide) [blank set];
    if (hide == cursor_hidden) return;
    cursor_hidden = hide;
    if (hide) [NSCursor hide];
    else { [[NSCursor arrowCursor] set]; [NSCursor unhide]; }
}

/* handles the waiting events; with a date, waits until then for the first one */
static void pump(NSDate *until)
{
    @autoreleasepool {
        NSEvent *e;
        while ((e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:until inMode:NSDefaultRunLoopMode dequeue:YES])) {
            uint64_t t = real_us();
            [NSApp sendEvent:e];
            /* an open menu or a drag of the window's edge stays in there until it is over */
            t = real_us() - t;
            if (t > 100000) held_us += t;
            until = nil;
        }
        update_cursor(1);
    }
}

void plat_poll_input(plat_pointer *out)
{
    static int x = CF5_SCREEN_W / 2, y = CF5_SCREEN_H / 2;
    static unsigned buttons;
    static char key[12];
    running = 1;
    pump(nil);
    memset(out, 0, sizeof *out);
    /* A frame ends at a press or release: the game sees it where it happened, whatever the mouse did next, and a
     * quick click as both. */
    while (ev_tail != ev_head && !out->pressed && !out->released) {
        int type = events[ev_tail % EVENTS].type;
        x = events[ev_tail % EVENTS].x;
        y = events[ev_tail % EVENTS].y;
        ev_tail++;
        if (type == EV_DOWN) { out->pressed = PLAT_BUTTON_LEFT; buttons = PLAT_BUTTON_LEFT; }
        if (type == EV_UP && buttons) { out->released = PLAT_BUTTON_LEFT; buttons = 0; }
    }
    out->x = x;
    out->y = y;
    out->buttons = buttons;
    if (key_tail != key_head) {
        strcpy(key, keys[key_tail++ % KEYS]);
        out->key = key;
        if (strcmp(key, " ") == 0) out->keys = PLAT_KEY_SPACE;
        if (strcmp(key, "Return") == 0 || strcmp(key, "Enter") == 0) out->keys = PLAT_KEY_RETURN;
    }
    out->quit = closing;
    closing = 0;
}

/* ---------------------------------------------------------------- the window */

static void layout_picture(void)
{
    CGFloat s = window ? window.backingScaleFactor : 1;
    /* in the display's own pixels, so the picture stays sharp on Retina screens */
    int cw = (int)(view.bounds.size.width * s), ch = (int)(view.bounds.size.height * s), w, h;
    w = cw * CF5_SCREEN_H >= ch * CF5_SCREEN_W ? ch * CF5_SCREEN_W / CF5_SCREEN_H : cw;
    if (w >= CF5_SCREEN_W && w % CF5_SCREEN_W < 16) w -= w % CF5_SCREEN_W;  /* a whole multiple when it is close */
    h = w * CF5_SCREEN_H / CF5_SCREEN_W;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    picture.frame = CGRectMake((cw - w) / 2 / s, (ch - h) / 2 / s, w / s, h / s);
    [CATransaction commit];
    [window invalidateCursorRectsForView:view];
}

@implementation GameView
- (void)resetCursorRects { if (blank) [self addCursorRect:NSRectFromCGRect(picture.frame) cursor:blank]; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)isOpaque { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)e { return YES; }  /* the click that activates the window counts, as on Windows */
- (void)setFrameSize:(NSSize)size { [super setFrameSize:size]; layout_picture(); }
- (void)viewDidChangeBackingProperties { [super viewDidChangeBackingProperties]; layout_picture(); }

- (void)mouseDown:(NSEvent *)e { push_event(EV_DOWN, e); }
- (void)mouseUp:(NSEvent *)e { push_event(EV_UP, e); }
- (void)mouseDragged:(NSEvent *)e { push_event(EV_MOVE, e); }
- (void)mouseMoved:(NSEvent *)e
{
    /* also sent for moves over the title bar and outside the window */
    if (NSPointInRect([self convertPoint:e.locationInWindow fromView:nil], self.bounds)) push_event(EV_MOVE, e);
}

/* the keys the game knows by name, by their place on the keyboard; the others by their character */
- (void)keyDown:(NSEvent *)e
{
    NSEventModifierFlags mods = e.modifierFlags;
    if (mods & NSEventModifierFlagCommand) return;  /* menu shortcuts never reach the game */
    switch (e.keyCode) {
    case 36:
        if (mods & NSEventModifierFlagOption) { if (!e.isARepeat) [window toggleFullScreen:nil]; }
        else push_key("Return");
        return;
    case 103: if (!e.isARepeat) [window toggleFullScreen:nil]; return;  /* F11 */
    case 53:
        if (window.styleMask & NSWindowStyleMaskFullScreen && mods & NSEventModifierFlagShift) [window toggleFullScreen:nil];
        else push_key("Esc");
        return;
    case 76:  push_key("Enter"); return;  /* the number pad's */
    case 49:  push_key(" "); return;
    case 51:  push_key("Backspace"); return;
    case 117: push_key("Delete"); return;
    case 116: push_key("PageUp"); return;
    case 121: push_key("PageDown"); return;
    case 126: push_key("Up"); return;
    case 125: push_key("Down"); return;
    case 123: push_key("Left"); return;
    case 124: push_key("Right"); return;
    case 115: push_key("Home"); return;
    case 119: push_key("End"); return;
    }
    if (mods & NSEventModifierFlagControl) {
        /* characters would hold a control code */
        NSString *s = e.charactersIgnoringModifiers.uppercaseString;
        unichar c = s.length == 1 ? [s characterAtIndex:0] : 0;
        char b[12];
        if (c < 'A' || c > 'Z' || mods & NSEventModifierFlagOption) return;
        snprintf(b, sizeof b, "Ctrl-%c", (char)c);
        push_key(b);
    } else {
        NSString *s = e.characters;
        unichar c = s.length == 1 ? [s characterAtIndex:0] : 0;
        char b[2] = { (char)c, 0 };
        if (c > 32 && c < 127) push_key(b);
    }
}
@end

@implementation GameDelegate
- (BOOL)windowShouldClose:(NSWindow *)w { closing = 1; return NO; }  /* the game ends itself: it saves and plays the exit movie */
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)app
{
    if (!running) return NSTerminateNow;  /* still asking for the game's folder: nothing to save */
    if ([[NSAppleEventManager sharedAppleEventManager].currentAppleEvent attributeDescriptorForKeyword:kAEQuitReason]) {
        save_request();  /* logging out or shutting down, which a refusal would stop: written at once */
        fflush(stdout);
        return NSTerminateNow;
    }
    closing = 1;  /* Cmd+Q: as the window's close button */
    return NSTerminateCancel;
}
@end

static void create_menu(void)
{
    NSMenu *bar = [NSMenu new], *m = [NSMenu new];
    NSMenuItem *it = [bar addItemWithTitle:@"" action:nil keyEquivalent:@""];
    [m addItemWithTitle:@"About CF5" action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
    [m addItem:[NSMenuItem separatorItem]];
    [m addItemWithTitle:@"Hide CF5" action:@selector(hide:) keyEquivalent:@"h"];
    [m addItemWithTitle:@"Hide Others" action:@selector(hideOtherApplications:) keyEquivalent:@"h"]
        .keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagOption;
    [m addItem:[NSMenuItem separatorItem]];
    [m addItemWithTitle:@"Quit CF5" action:@selector(terminate:) keyEquivalent:@"q"];
    it.submenu = m;

    it = [bar addItemWithTitle:@"" action:nil keyEquivalent:@""];
    m = [[NSMenu alloc] initWithTitle:@"Window"];
    [m addItemWithTitle:@"Close" action:@selector(performClose:) keyEquivalent:@"w"];
    [m addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [m addItemWithTitle:@"Enter Full Screen" action:@selector(toggleFullScreen:) keyEquivalent:@"f"]
        .keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagControl;
    it.submenu = m;
    NSApp.mainMenu = bar;
}

static void create_window(void)
{
    NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable |
                              NSWindowStyleMaskResizable;
    NSRect work = [NSScreen mainScreen].visibleFrame, r;
    NSSize fit = [NSWindow contentRectForFrameRect:work styleMask:style].size;
    int scale = 1;
    /* the largest whole multiple that fits the desktop */
    while (CF5_SCREEN_W * (scale + 1) <= fit.width && CF5_SCREEN_H * (scale + 1) <= fit.height) scale++;
    r = NSMakeRect(0, 0, CF5_SCREEN_W * scale, CF5_SCREEN_H * scale);
    window = [[NSWindow alloc] initWithContentRect:r styleMask:style backing:NSBackingStoreBuffered defer:NO];
    window.releasedWhenClosed = NO;
    window.title = APP_TITLE;
    window.delegate = delegate;
    window.contentMinSize = NSMakeSize(CF5_SCREEN_W / 2, CF5_SCREEN_H / 2);
    window.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
    window.tabbingMode = NSWindowTabbingModeDisallowed;
    window.backgroundColor = [NSColor blackColor];
    window.acceptsMouseMovedEvents = YES;

    picture = [CALayer layer];
    picture.magnificationFilter = kCAFilterNearest;
    picture.opaque = YES;
    view = [[GameView alloc] initWithFrame:r];
    view.wantsLayer = YES;
    view.layer.backgroundColor = CGColorGetConstantColor(kCGColorBlack);
    [view.layer addSublayer:picture];
    window.contentView = view;
    layout_picture();
    [window makeFirstResponder:view];
    [window setFrameOrigin:NSMakePoint(NSMidX(work) - window.frame.size.width / 2, NSMidY(work) - window.frame.size.height / 2)];
    [window makeKeyAndOrderFront:nil];
}

/* ---------------------------------------------------------------- picture */

uint8_t *plat_framebuffer(void) { return fb; }

void plat_set_palette(int first, int count, const plat_rgb *colors)
{
    for (int i = 0; i < count && first + i < 256; i++)
        palette[first + i] = (uint32_t)colors[i].r << 16 | (uint32_t)colors[i].g << 8 | colors[i].b;
}

static void show(void)
{
    @autoreleasepool {
        NSMutableData *d = [NSMutableData dataWithLength:sizeof fb * 4];
        uint32_t *px = d.mutableBytes;
        CGDataProviderRef from = CGDataProviderCreateWithCFData((__bridge CFDataRef)d);
        CGImageRef img;
        for (size_t i = 0; i < sizeof fb; i++) px[i] = palette[fb[i]];
        img = CGImageCreate(CF5_SCREEN_W, CF5_SCREEN_H, 8, 32, CF5_SCREEN_W * 4, rgb,
                            (CGBitmapInfo)kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Host, from, NULL, false,
                            kCGRenderingIntentDefault);
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        picture.contents = (__bridge id)img;
        [CATransaction commit];
        CGImageRelease(img);
        CGDataProviderRelease(from);
    }
}

/* shows the picture and waits until its time is up, so a frame takes 1/60 s however long its work took */
void plat_present(void)
{
    static uint64_t next;
    static uint32_t log_ms;
    uint64_t now;
    if (!window.miniaturized) show();
    if (plat_ticks_ms() - log_ms > 1000) { fflush(stdout); log_ms = plat_ticks_ms(); }

    now = real_us();
    next += FRAME_US;
    if (next < now || next > now + 2 * FRAME_US) next = now;  /* behind, or the first time */
    while ((now = real_us()) + 500 < next)
        @autoreleasepool { pump([NSDate dateWithTimeIntervalSinceNow:(double)(next - now) / 1e6]); }
}

/* ---------------------------------------------------------------- sound */

/* As much in all as on Windows, 4096 frames (186 ms at 22050 Hz): most in the ring, the rest in the queue. The queue
 * always plays, silence when the ring is empty, so it never has to be started again. */
#define RING 2560
#define BUFS 3
#define BUF_FRAMES 512
static AudioQueueRef queue;
static pthread_mutex_t ring_lock = PTHREAD_MUTEX_INITIALIZER;  /* for these three */
static int16_t ring[RING * 2];
static unsigned ring_head, ring_tail;
static uint64_t last_pull;            /* when the queue last asked for sound */
static int silent;                    /* no sound device: the sound goes nowhere, at the right speed */
static uint32_t rate_hz;
static uint64_t silent_from, silent_taken;

static void fill(void *ctx, AudioQueueRef q, AudioQueueBufferRef b)
{
    int16_t *out = b->mAudioData;
    int n = 0;
    pthread_mutex_lock(&ring_lock);
    for (; n < BUF_FRAMES && ring_tail != ring_head; n++, ring_tail++) {
        out[2 * n] = ring[ring_tail % RING * 2];
        out[2 * n + 1] = ring[ring_tail % RING * 2 + 1];
    }
    last_pull = real_us();
    pthread_mutex_unlock(&ring_lock);
    memset(out + 2 * n, 0, (size_t)(BUF_FRAMES - n) * 4);
    b->mAudioDataByteSize = BUF_FRAMES * 4;
    AudioQueueEnqueueBuffer(q, b, 0, NULL);
}

int plat_audio_open(int rate, int channels)
{
    AudioStreamBasicDescription f;
    AudioQueueBufferRef b;
    OSStatus err;
    if (channels != 2) return -1;
    rate_hz = (uint32_t)rate;
    memset(&f, 0, sizeof f);
    f.mSampleRate = rate;
    f.mFormatID = kAudioFormatLinearPCM;
    f.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked | kAudioFormatFlagsNativeEndian;
    f.mBytesPerPacket = f.mBytesPerFrame = 4;
    f.mFramesPerPacket = 1;
    f.mChannelsPerFrame = 2;
    f.mBitsPerChannel = 16;
    err = AudioQueueNewOutput(&f, fill, NULL, NULL, NULL, 0, &queue);  /* no run loop: the queue's own thread */
    for (int i = 0; !err && i < BUFS; i++)
        if (!(err = AudioQueueAllocateBuffer(queue, BUF_FRAMES * 4, &b))) fill(NULL, queue, b);
    if (!err) err = AudioQueueStart(queue, NULL);
    if (err) {
        printf("cf5: no sound device (%d), playing without sound\n", (int)err);
        plat_audio_close();
        silent = 1;
    }
    return 0;
}

int plat_audio_room(void)
{
    int room, stuck;
    if (!queue && !silent) return 0;
    pthread_mutex_lock(&ring_lock);
    room = RING - (int)(ring_head - ring_tail);
    /* the device may be gone, or come back: the game waits for the end of its sounds, so they must go on */
    stuck = !queue || real_us() - last_pull > 1000000;
    if (stuck) ring_tail = ring_head;
    pthread_mutex_unlock(&ring_lock);
    if (stuck != silent) {
        printf("cf5: the sound device %s\n", stuck ? "stopped working, playing on without sound" : "works again");
        silent = stuck;
    }
    if (silent) {
        /* what a device would have played by now; time with nothing to play is gone */
        uint64_t due = real_us() * rate_hz / 1000000u;
        if (due > silent_from + silent_taken + RING) silent_from = due - silent_taken - RING;
        return due > silent_from + silent_taken ? (int)(due - silent_from - silent_taken) : 0;
    }
    return room;
}

int plat_audio_write(const int16_t *samples, size_t frames)
{
    size_t room = (size_t)plat_audio_room();
    if (frames > room) frames = room;
    if (silent) { silent_taken += frames; return (int)frames; }
    pthread_mutex_lock(&ring_lock);
    for (size_t i = 0; i < frames; i++, ring_head++) memcpy(ring + ring_head % RING * 2, samples + i * 2, 4);
    pthread_mutex_unlock(&ring_lock);
    return (int)frames;
}

void plat_audio_close(void)
{
    if (!queue) return;
    AudioQueueStop(queue, true);
    AudioQueueDispose(queue, true);
    queue = NULL;
}

/* ---------------------------------------------------------------- saves */

int plat_is_pc(void) { return 1; }
int plat_card_status(void) { return PLAT_CARD_OK; }
int plat_card_format(void) { return -1; }

static int save_result;

static void save_path(char *out, size_t n, int slot) { snprintf(out, n, "%s/cf5-players-%d.sav", save_dir, slot + 1); }

long plat_save_read(int slot, void *buf, size_t max)
{
    char p[CF5_PATH_MAX];
    FILE *f;
    long n;
    save_path(p, sizeof p, slot);
    if (!(f = fopen(p, "rb"))) return errno == ENOENT ? -1 : -2;
    n = (long)fread(buf, 1, max, f);
    if (ferror(f)) n = -2;
    fclose(f);
    return n;
}

void plat_save_write(int slot, const void *data, size_t size)
{
    char p[CF5_PATH_MAX];
    FILE *f;
    save_path(p, sizeof p, slot);
    save_result = PLAT_SAVE_FAILED;
    if (!(f = fopen(p, "wb"))) return;
    if (fwrite(data, 1, size, f) == size) save_result = PLAT_SAVE_DONE;
    if (fclose(f) != 0) save_result = PLAT_SAVE_FAILED;
}

int plat_save_poll(void) { return save_result; }

/* ---------------------------------------------------------------- the game's files */

const char *plat_data_root(void) { return data_root; }

/* macOS reads ahead by itself */
plat_ahead *plat_ahead_open(FILE *f) { return NULL; }
int    plat_ahead_ready(plat_ahead *a, size_t n) { return 1; }
size_t plat_ahead_read(plat_ahead *a, void *buf, size_t n) { return 0; }
void   plat_ahead_close(plat_ahead *a) { }

static int is_file(const char *dir, const char *name)
{
    char p[CF5_PATH_MAX];
    FILE *f;
    snprintf(p, sizeof p, "%s/%s", dir, name);
    if (!(f = file_open(p))) return 0;
    fclose(f);
    return 1;
}

/* The 4th Grade game has RSC and scripts/STARTUP.MPS too, so a scene and an archive of this one are looked for. */
static int use_folder(const char *dir)
{
    size_t n = dir ? strlen(dir) : 0;
    if (!n || n + 2 > sizeof data_root) return 0;
    if (!is_file(dir, "scripts/STARTUP.MPS") || !is_file(dir, "scripts/ICLUE1.mps") || !is_file(dir, "RSC/COMPRE.RSC")) return 0;
    snprintf(data_root, sizeof data_root, "%s%s", dir, dir[n - 1] == '/' ? "" : "/");
    return 1;
}

static void ini_path(char *out, size_t n) { snprintf(out, n, "%s/cf5.ini", save_dir); }

static int find_game(void)
{
    char p[CF5_PATH_MAX];
    NSArray<NSURLResourceKey> *want = @[ NSURLVolumeIsLocalKey, NSURLVolumeIsReadOnlyKey ];
    FILE *f;
    if (use_folder(want_data)) return 1;
    if (use_folder([NSBundle mainBundle].resourcePath.fileSystemRepresentation)) return 1;
    snprintf(p, sizeof p, "%s", app_dir);
    for (int i = 0; i < 4; i++) {
        char *s;
        if (use_folder(p)) return 1;
        if (!(s = strrchr(p, '/'))) break;
        *s = 0;
    }
    ini_path(p, sizeof p);
    if ((f = fopen(p, "r"))) {
        int found = 0;
        while (!found && fgets(p, sizeof p, f)) {
            p[strcspn(p, "\r\n")] = 0;
            found = strncmp(p, "DataFolder=", 11) == 0 && use_folder(p + 11);
        }
        fclose(f);
        if (found) return 1;
    }
    for (int pass = 0; pass < 2; pass++)  /* CDs and images of them first */
        for (NSURL *u in [[NSFileManager defaultManager] mountedVolumeURLsIncludingResourceValuesForKeys:want
                                                         options:NSVolumeEnumerationSkipHiddenVolumes]) {
            NSDictionary *v = [u resourceValuesForKeys:want error:nil];
            if (![v[NSURLVolumeIsLocalKey] boolValue] || [v[NSURLVolumeIsReadOnlyKey] boolValue] != (pass == 0)) continue;
            if (![u.path isEqualToString:@"/"] && use_folder(u.fileSystemRepresentation)) return 1;
        }
    return 0;
}

static NSModalResponse message(NSString *text, NSString *info, NSString *button, NSString *other)
{
    NSAlert *a = [NSAlert new];
    a.messageText = text;
    a.informativeText = info;
    [a addButtonWithTitle:button];
    if (other) [a addButtonWithTitle:other];
    return [a runModal];
}

static int pick_game(void)
{
    for (;;) {
        NSOpenPanel *op = [NSOpenPanel openPanel];
        op.canChooseDirectories = YES;
        op.canChooseFiles = NO;
        op.title = APP_TITLE;
        op.message = @"Where is the ClueFinders 5th Grade Adventures CD?\n"
                      "Pick the CD, or a folder with a copy of the CD (it has RSC and scripts folders).";
        op.prompt = @"Choose";
        if ([op runModal] != NSModalResponseOK) return 0;
        if (use_folder(op.URL.fileSystemRepresentation)) {
            char p[CF5_PATH_MAX];
            FILE *f;
            ini_path(p, sizeof p);
            if ((f = fopen(p, "w"))) { fprintf(f, "[CF5]\nDataFolder=%s\n", data_root); fclose(f); }
            return 1;
        }
        if (message(@"That folder doesn't hold the game.",
                    @"It needs the RSC and scripts folders from the ClueFinders 5th Grade Adventures CD.",
                    @"Try Another Folder", @"Cancel") != NSAlertFirstButtonReturn) return 0;
    }
}

/* ---------------------------------------------------------------- start and end */

static void choose_folders(void)
{
    NSFileManager *fm = [NSFileManager defaultManager];
    NSString *app = [NSBundle mainBundle].bundlePath;  /* the program's folder when it isn't in an app */
    NSURL *dir = [[fm URLForDirectory:NSApplicationSupportDirectory inDomain:NSUserDomainMask appropriateForURL:nil
                               create:YES error:nil] URLByAppendingPathComponent:@"CF5" isDirectory:YES];
    if ([app.pathExtension isEqualToString:@"app"]) app = app.stringByDeletingLastPathComponent;
    snprintf(app_dir, sizeof app_dir, "%s", app.fileSystemRepresentation);
    if (dir) [fm createDirectoryAtURL:dir withIntermediateDirectories:YES attributes:nil error:nil];
    snprintf(save_dir, sizeof save_dir, "%s", dir ? dir.fileSystemRepresentation : ".");
}

/* two at once would write over each other's saves; 1: another copy runs, and comes to the front */
static int already_running(void)
{
    char p[CF5_PATH_MAX];
    int fd;
    snprintf(p, sizeof p, "%s/cf5.lock", save_dir);
    fd = open(p, O_RDWR | O_CREAT | O_CLOEXEC, 0644);  /* stays open, and locked, until the program ends */
    if (fd < 0) return 0;
    if (flock(fd, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK) {
        char b[16] = "";
        ssize_t n = read(fd, b, sizeof b - 1);
        pid_t pid = n > 0 ? (pid_t)atoi(b) : 0;
        if (pid > 0) [[NSRunningApplication runningApplicationWithProcessIdentifier:pid]
                         activateWithOptions:NSApplicationActivateAllWindows | NSApplicationActivateIgnoringOtherApps];
        close(fd);
        return 1;
    }
    if (ftruncate(fd, 0) == 0) dprintf(fd, "%d\n", (int)getpid());
    return 0;
}

int plat_init(const char *self)
{
    NSData *icon;
    NSImage *im;
    NSBitmapImageRep *clear;
    if (!find_game() && !pick_game()) {
        message(@"The game's files weren't found.",
                @"Copy the RSC and scripts folders of the ClueFinders 5th Grade Adventures CD next to this app, or insert "
                 "the CD, and start it again.", @"OK", nil);
        return -1;
    }
    printf("cf5: game files in %s, saves in %s\n", data_root, save_dir);
    /* the original's icon, from the player's own copy; an app made by mac-package has it already */
    if (![[NSBundle mainBundle] objectForInfoDictionaryKey:@"CFBundleIconFile"] &&
        (icon = [NSData dataWithContentsOfFile:[@(data_root) stringByAppendingString:@"HD/Win/5THAD32.EXE"]]) &&
        (icon = pe_icon(icon)) && (im = [[NSImage alloc] initWithData:icon])) NSApp.applicationIconImage = im;

    rgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    /* no App Nap: it would slow the clock and the sound down when the window is covered */
    activity = [[NSProcessInfo processInfo]
        beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical
                          reason:@"Playing the game"];
    clear = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:16 pixelsHigh:16 bitsPerSample:8
        samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:64 bitsPerPixel:32];
    memset(clear.bitmapData, 0, 64 * 16);
    im = [[NSImage alloc] initWithSize:NSMakeSize(16, 16)];
    [im addRepresentation:clear];
    blank = [[NSCursor alloc] initWithImage:im hotSpot:NSZeroPoint];
    create_window();
    return 0;
}

void plat_shutdown(void)
{
    plat_audio_close();
    @autoreleasepool {
        update_cursor(0);
        [window orderOut:nil];
        if (activity) [[NSProcessInfo processInfo] endActivity:activity];
        activity = nil;
    }
}

int main(int argc, char **argv)
{
    const char *script = "STARTUP.MPS";
    char p[CF5_PATH_MAX];
    int full = 0, r = 1;

    t0 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--data") == 0 && i + 1 < argc) snprintf(want_data, sizeof want_data, "%s", argv[++i]);
        else if (strcmp(argv[i], "--script") == 0 && i + 1 < argc) script = argv[++i];
        else if (strcmp(argv[i], "--fullscreen") == 0) full = 1;
        else if (strcmp(argv[i], "--trace") == 0) vm_trace = 1;
        else if (strncmp(argv[i], "--", 2) != 0) continue;  /* what macOS or Xcode adds, as -psn_0_1234 */
        else {
            fprintf(stderr, "CF5 [--data folder] [--fullscreen] [--script NAME.mps] [--trace]\n");
            return 2;
        }
    }
    @autoreleasepool {
        choose_folders();
        if (already_running()) return 0;
        snprintf(p, sizeof p, "%s/cf5.log", save_dir);
        if (!freopen(p, "w", stdout)) freopen("/dev/null", "w", stdout);

        /* the options above are not documents to open */
        [[NSUserDefaults standardUserDefaults] registerDefaults:@{ @"NSTreatUnknownArgumentsAsOpen": @"NO" }];
        [NSApplication sharedApplication];
        NSApp.activationPolicy = NSApplicationActivationPolicyRegular;  /* needed outside an app */
        delegate = [GameDelegate new];
        NSApp.delegate = delegate;
        create_menu();
        [NSApp finishLaunching];
        [NSApp activateIgnoringOtherApps:YES];

        if (plat_init(argv[0]) == 0) {
            if (full) [window toggleFullScreen:nil];
            r = game_run(script);
            running = 0;
            if (r != 0) message(@"The game could not start.", @"cf5.log, in Library/Application Support/CF5, says why.", @"OK", nil);
            plat_shutdown();
        }
    }
    fflush(stdout);
    return r;
}
