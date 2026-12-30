/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */
#import <Cocoa/Cocoa.h>
#import "platform/OSXPasteboardPeeker.h"
#include <stdlib.h>

static void require(BOOL condition, NSString *message)
{
  if (!condition) {
    NSLog(@"%@", message);
    exit(1);
  }
}

int main(void)
{
  @autoreleasepool {
    NSPasteboard *board = [NSPasteboard pasteboardWithUniqueName];
    NSString *folder = [NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    NSFileManager *manager = NSFileManager.defaultManager;
    require([manager createDirectoryAtPath:folder withIntermediateDirectories:NO attributes:nil error:NULL],
            @"could not make fixture directory");
    NSString *image = [folder stringByAppendingPathComponent:@"sample image.png"];
    NSString *other = [folder stringByAppendingPathComponent:@"其他.bin"];
    NSData *png = [[NSData alloc] initWithBase64EncodedString:
        @"iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAAEElEQVR4AQEFAPr/AOcxTP8FywJk8oamEAAAAABJRU5ErkJggg==" options:0];
    require([png writeToFile:image atomically:YES] &&
            [@"fixture" writeToFile:other atomically:YES encoding:NSUTF8StringEncoding error:NULL],
            @"could not write source fixtures");
    CFStringRef name = (__bridge CFStringRef)board.name;
    NSDictionary *options = @{NSPasteboardURLReadingFileURLsOnlyKey:@YES};
    // Publish Finder-compatible URLs independently from the Deskflow writer.
    [board clearContents];
    require([board writeObjects:@[[NSURL fileURLWithPath:image], [NSURL fileURLWithPath:other]]],
            @"could not seed a native file selection");
    CFArrayRef captured = copyClipboardFilePaths(name);
    require(captured && CFArrayGetCount(captured) == 2 &&
            [(__bridge NSString *)CFArrayGetValueAtIndex(captured, 0) isEqualToString:image] &&
            [(__bridge NSString *)CFArrayGetValueAtIndex(captured, 1) isEqualToString:other],
            @"native file capture failed");
    CFRelease(captured);

    [board clearContents];
    require([board setString:@"previous clipboard" forType:NSPasteboardTypeString],
            @"could not seed previous clipboard");
    const char *single[] = {image.UTF8String};
    require(writeClipboardFilePaths(single, 1, name) >= 0, @"single image publication failed");
    NSArray<NSURL *> *urls = [board readObjectsForClasses:@[[NSURL class]] options:options];
    require(urls.count == 1 && [urls.firstObject.path isEqualToString:image], @"native image file URL missing");
    NSData *readback = [board dataForType:NSPasteboardTypePNG];
    require([readback isEqualToData:png], @"native PNG content missing or altered");
    NSBitmapImageRep *decoded = [NSBitmapImageRep imageRepWithData:readback];
    require(decoded && decoded.pixelsWide == 1 && decoded.pixelsHigh == 1 &&
            [decoded colorAtX:0 y:0] != nil, @"native PNG could not be decoded");
    require(![[board stringForType:NSPasteboardTypeString] isEqualToString:@"previous clipboard"],
            @"previous text clipboard survived file publication");
    const char *multiple[] = {image.UTF8String, other.UTF8String};
    require(writeClipboardFilePaths(multiple, 2, name) >= 0, @"multi-file publication failed");
    urls = [board readObjectsForClasses:@[[NSURL class]] options:options];
    require(urls.count == 2 && [urls[0].path isEqualToString:image] &&
            [urls[1].path isEqualToString:other], @"native multi-file URLs missing or reordered");
    [board releaseGlobally];
    [manager removeItemAtPath:folder error:NULL];
    NSLog(@"native file and PNG pasteboard round trip passed");
  }
  return 0;
}
