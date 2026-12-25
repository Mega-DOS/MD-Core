// tools/mac_view.m  |  Present the Q35 framebuffer in an AppKit window.
//
// This runs on the Mac. Only window.py owns QMP and COM1. It sends
// packed RGB frames down one pipe and reads ASCII keys from the other.
// See docs/README.md for the path from guest video RAM to the desktop.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#import <AppKit/AppKit.h>
#include <arpa/inet.h>
#include <unistd.h>

static NSString *const title = @"Mega-DOS  •  Q35  •  PS/2";

@interface Screen : NSView
@property(strong) NSImage *framebuffer;
@end

@implementation Screen
- (BOOL)acceptsFirstResponder { return YES; }

- (void)drawRect:(NSRect)dirty {
    // Our bitmap font already has hard edges. Nearest-neighbor scaling
    // keeps each guest pixel a solid block on a 2x Retina display.
    NSSize size = self.framebuffer.size;
    if (size.width == 0 || size.height == 0) return;
    NSRect bounds = self.bounds;
    CGFloat scale = MIN(bounds.size.width / size.width, bounds.size.height / size.height);
    CGFloat w = size.width * scale, h = size.height * scale;
    NSRect dest = NSMakeRect(NSMidX(bounds) - w/2, NSMidY(bounds) - h/2, w, h);
    [self.framebuffer drawInRect:dest fromRect:NSZeroRect operation:NSCompositingOperationCopy
                        fraction:1.0 respectFlipped:YES
                           hints:@{NSImageHintInterpolation: @(NSImageInterpolationNone)}];
}

- (void)mouseDown:(NSEvent *)event {
    [self.window makeFirstResponder:self];
}

- (void)keyDown:(NSEvent *)event {
    // Keep host shortcuts out of the guest. AppKit has already applied
    // Shift and the local keyboard layout to printable characters.
    if (event.modifierFlags & NSEventModifierFlagCommand) return;
    if (event.characters.length != 1) return;
    unichar key = [event.characters characterAtIndex:0];
    if (key == NSDeleteCharacter) key = '\b';
    if (key == NSDeleteFunctionKey) key = 127;
    if (key == NSEnterCharacter) key = '\r';
    if (key == '\r' || key == '\b' || (key >= 32 && key <= 127)) {
        uint8_t byte = key;
        if (write(STDOUT_FILENO, &byte, 1) != 1) [NSApp terminate:nil];
    }
}
@end

@interface Viewer : NSObject <NSApplicationDelegate>
@property(strong) NSWindow *window;
@property(strong) Screen *screen;
@end

@implementation Viewer
- (void)present:(NSData *)pixels width:(size_t)width height:(size_t)height {
    // QEMU has converted the guest's video format to three bytes per
    // pixel, red first. Retain the data with the image so AppKit can
    // repaint an uncovered window without another guest screen dump.
    CGDataProviderRef source = CGDataProviderCreateWithCFData((__bridge CFDataRef)pixels);
    CGColorSpaceRef color = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGImageRef image = CGImageCreate(width, height, 8, 24, 3 * width, color,
                                    (CGBitmapInfo)kCGImageAlphaNone, source, NULL, false,
                                    kCGRenderingIntentDefault);
    CGColorSpaceRelease(color);
    CGDataProviderRelease(source);
    if (!image) {
        fprintf(stderr, "Could not create a Q35 framebuffer image\n");
        [NSApp terminate:nil];
        return;
    }
    NSSize size = NSMakeSize(width, height);
    self.screen.framebuffer = [[NSImage alloc] initWithCGImage:image size:size];
    self.screen.needsDisplay = YES;
    CGImageRelease(image);
    if (!self.window) {
        // Show only after the first complete image. Size in points,
        // preserving the guest aspect ratio on smaller host displays.
        NSRect rect = NSMakeRect(0, 0, width, height);
        self.window = [[NSWindow alloc] initWithContentRect:rect
            styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                      NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
            backing:NSBackingStoreBuffered defer:NO];
        self.window.releasedWhenClosed = NO;
        self.window.title = title;
        self.window.backgroundColor = NSColor.blackColor;
        self.window.contentView = self.screen;
        self.window.contentAspectRatio = size;
        [self.window center];
        [self.window makeFirstResponder:self.screen];
        [self.window makeKeyAndOrderFront:nil];
        if (@available(macOS 14.0, *)) [NSApp activate];
    }
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    self.screen = [Screen new];
    self.screen.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    // Never wait for a pipe on the main thread. Keep at most one frame
    // queued for presentation and serialize every view change on AppKit.
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        int message;
        while ((message = getchar()) != EOF) {
            @autoreleasepool {
                if (message == 'B' || message == 'R') {
                    dispatch_sync(dispatch_get_main_queue(), ^{
                        self.window.title = message == 'B'
                            ? @"Mega-DOS  •  COM1 transfer  •  :break in Terminal to interrupt"
                            : title;
                    });
                    continue;
                }
                // F, two big-endian 32-bit dimensions, then packed RGB.
                // Reject a broken header before multiplying or allocating.
                uint32_t shape[2];
                if (message != 'F' || fread(shape, sizeof shape, 1, stdin) != 1) break;
                size_t width = ntohl(shape[0]), height = ntohl(shape[1]);
                if (!width || !height || width > 4096 || height > 4096) break;
                NSMutableData *rgb = [NSMutableData dataWithLength:width * height * 3];
                if (fread(rgb.mutableBytes, 1, rgb.length, stdin) != rgb.length) break;
                dispatch_sync(dispatch_get_main_queue(), ^{
                    [self present:rgb width:width height:height];
                });
            }
        }
        dispatch_async(dispatch_get_main_queue(), ^{ [NSApp terminate:nil]; });
    });
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app {
    return YES;
}
@end

int main(void) {
    @autoreleasepool {
        NSApplication *app = NSApplication.sharedApplication;
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        Viewer *viewer = [Viewer new];
        app.delegate = viewer;
        [app run];
    }
    return 0;
}
