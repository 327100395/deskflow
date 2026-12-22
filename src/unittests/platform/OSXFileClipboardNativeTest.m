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
        @"iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+a5ioAAAAASUVORK5CYII=" options:0];
    require([png writeToFile:image atomically:YES] &&
            [@"fixture" writeToFile:other atomically:YES encoding:NSUTF8StringEncoding error:NULL],
            @"could not write source fixtures");
    CFStringRef name = (__bridge CFStringRef)board.name;
    NSDictionary *options = @{NSPasteboardURLReadingFileURLsOnlyKey:@YES};
    const char *single[] = {image.UTF8String};
    require(writeClipboardFilePaths(single, 1, name) >= 0, @"single image publication failed");
    NSArray<NSURL *> *urls = [board readObjectsForClasses:@[[NSURL class]] options:options];
    require(urls.count == 1 && [urls.firstObject.path isEqualToString:image], @"native image file URL missing");
    require([[board dataForType:NSPasteboardTypePNG] isEqualToData:png], @"native PNG content missing or altered");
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
