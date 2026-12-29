/* The first icon of a Windows program, as the contents of an .ICO file, which macOS can read. nil: there is none.
 * For the original's icon, from the player's own HD/Win/5THAD32.EXE. */
#ifndef CF5_PE_ICON_H
#define CF5_PE_ICON_H
#import <Foundation/Foundation.h>

typedef struct { const uint8_t *p; size_t n; size_t rsrc; uint32_t rsrc_rva; } pe_file;

/* reads past the end give 0 */
static uint32_t pe_u16(const pe_file *f, size_t o) { return o + 2 <= f->n ? (uint32_t)(f->p[o] | f->p[o + 1] << 8) : 0; }
static uint32_t pe_u32(const pe_file *f, size_t o) { return pe_u16(f, o) | pe_u16(f, o + 2) << 16; }

/* the entry with this id (-1: the first) of the resource folder at dir; what it points to, or 0 */
static uint32_t pe_entry(const pe_file *f, uint32_t dir, int id)
{
    size_t o = f->rsrc + (dir & 0x7fffffff);
    uint32_t n = pe_u16(f, o + 12) + pe_u16(f, o + 14);
    for (uint32_t i = 0; i < n; i++)
        if (id < 0 || pe_u32(f, o + 16 + i * 8) == (uint32_t)id) return pe_u32(f, o + 20 + i * 8);
    return 0;
}

/* a resource's data, in its first language */
static NSData *pe_resource(const pe_file *f, int type, int id)
{
    uint32_t t = pe_entry(f, 0, type), r = t ? pe_entry(f, t, id) : 0, d = r ? pe_entry(f, r, -1) : 0;
    size_t at, size;
    if (!d || d & 0x80000000) return nil;
    at = f->rsrc + (size_t)pe_u32(f, f->rsrc + d) - f->rsrc_rva;
    size = pe_u32(f, f->rsrc + d + 4);
    if (at > f->n || size > f->n - at) return nil;
    return [NSData dataWithBytes:f->p + at length:size];
}

static NSData *pe_icon(NSData *exe)
{
    enum { ICON = 3, GROUP_ICON = 14 };
    pe_file f = { exe.bytes, exe.length, 0, 0 };
    size_t pe = pe_u32(&f, 0x3c), opt = pe + 24, sections = opt + pe_u16(&f, pe + 20);
    NSData *group;
    NSMutableData *head, *body;
    const uint8_t *g;
    uint32_t n;

    if (pe_u16(&f, 0) != 0x5a4d || pe_u32(&f, pe) != 0x4550) return nil;
    f.rsrc_rva = pe_u32(&f, opt + (pe_u16(&f, opt) == 0x20b ? 112 : 96) + 2 * 8);
    for (uint32_t i = 0; f.rsrc_rva && i < pe_u16(&f, pe + 6); i++)
        if (pe_u32(&f, sections + i * 40 + 12) == f.rsrc_rva) f.rsrc = pe_u32(&f, sections + i * 40 + 20);
    if (!f.rsrc || !(group = pe_resource(&f, GROUP_ICON, -1)) || group.length < 6) return nil;

    /* the group is an .ICO's header, but for the pictures' places: there it has their resource ids */
    g = group.bytes;
    n = (uint32_t)(g[4] | g[5] << 8);
    if (!n || group.length < 6 + n * 14) return nil;
    head = [NSMutableData dataWithBytes:g length:6];
    body = [NSMutableData data];
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *e = g + 6 + i * 14;
        NSData *pic = pe_resource(&f, ICON, e[12] | e[13] << 8);
        uint32_t size = (uint32_t)pic.length, at = 6 + n * 16 + (uint32_t)body.length;
        uint8_t tail[8] = { (uint8_t)size, (uint8_t)(size >> 8), (uint8_t)(size >> 16), (uint8_t)(size >> 24),
                            (uint8_t)at, (uint8_t)(at >> 8), (uint8_t)(at >> 16), (uint8_t)(at >> 24) };
        if (!pic) return nil;
        [head appendBytes:e length:8];
        [head appendBytes:tail length:8];
        [body appendData:pic];
    }
    [head appendData:body];
    return head;
}

#endif
