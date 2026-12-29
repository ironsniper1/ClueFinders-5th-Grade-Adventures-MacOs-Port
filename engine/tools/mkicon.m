/* Makes an .iconset folder (for iconutil) from the icon in the original game's program, its square pixels kept sharp.
 * usage: mkicon <5THAD32.EXE> <out.iconset> */
#import <Cocoa/Cocoa.h>
#import "../src/platform/macos/pe_icon.h"

int main(int argc, char **argv)
{
    @autoreleasepool {
        static const int sizes[] = { 16, 32, 128, 256, 512 };
        NSData *exe = argc == 3 ? [NSData dataWithContentsOfFile:@(argv[1])] : nil, *ico = exe ? pe_icon(exe) : nil;
        CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGImageRef img = NULL;
        NSBitmapImageRep *best = nil;
        NSString *out;
        /* the largest picture */
        if (ico) for (NSBitmapImageRep *r in [NSBitmapImageRep imageRepsWithData:ico])
            if (!best || r.pixelsWide > best.pixelsWide) best = r;
        if (!(img = best.CGImage)) {
            fprintf(stderr, "usage: mkicon <5THAD32.EXE> <out.iconset>\n");
            return 1;
        }
        out = @(argv[2]);
        [[NSFileManager defaultManager] createDirectoryAtPath:out withIntermediateDirectories:YES attributes:nil error:nil];
        for (int i = 0; i < 5; i++) for (int x = 1; x <= 2; x++) {
            size_t n = (size_t)(sizes[i] * x);
            CGContextRef c = CGBitmapContextCreate(NULL, n, n, 8, 0, cs, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
            CGImageRef big;
            NSData *png;
            CGContextSetInterpolationQuality(c, n < CGImageGetWidth(img) ? kCGInterpolationHigh : kCGInterpolationNone);
            CGContextDrawImage(c, CGRectMake(0, 0, n, n), img);
            big = CGBitmapContextCreateImage(c);
            png = [[[NSBitmapImageRep alloc] initWithCGImage:big] representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
            if (![png writeToFile:[out stringByAppendingFormat:@"/icon_%dx%d%s.png", sizes[i], sizes[i], x == 2 ? "@2x" : ""]
                       atomically:YES]) return 1;
            CGImageRelease(big);
            CGContextRelease(c);
        }
    }
    return 0;
}
