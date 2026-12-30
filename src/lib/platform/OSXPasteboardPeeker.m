/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2013 - 2016 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#import "platform/OSXPasteboardPeeker.h"

#import <Cocoa/Cocoa.h>
#import <CoreData/CoreData.h>
#import <Foundation/Foundation.h>

#include <string.h>

static NSString *imagePasteboardType(NSData *data)
{
  const unsigned char *bytes = data.bytes;
  const unsigned char png[] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  if (data.length >= sizeof(png) && memcmp(bytes, png, sizeof(png)) == 0)
    return NSPasteboardTypePNG;
  if (data.length >= 3 && bytes[0] == 0xff && bytes[1] == 0xd8 && bytes[2] == 0xff)
    return @"public.jpeg";
  if (data.length >= 4 &&
      (memcmp(bytes, "II*\0", 4) == 0 || memcmp(bytes, "MM\0*", 4) == 0))
    return NSPasteboardTypeTIFF;
  return nil;
}

long long writeClipboardFilePaths(const char *const *paths, size_t count, CFStringRef name)
{
  @autoreleasepool {
    if (!paths || count == 0)
      return -1;
    NSPasteboard *board = name ? [NSPasteboard pasteboardWithName:(__bridge NSString *)name]
                               : NSPasteboard.generalPasteboard;
    if (!board)
      return -1;
    NSMutableArray<NSURL *> *urls = [NSMutableArray arrayWithCapacity:count];
    for (size_t i = 0; i < count; ++i) {
      NSString *path = paths[i] ? [NSString stringWithUTF8String:paths[i]] : nil;
      if (!path || ![path isAbsolutePath] || ![[NSFileManager defaultManager] isReadableFileAtPath:path])
        return -1;
      [urls addObject:[NSURL fileURLWithPath:path isDirectory:NO]];
    }

    // Finder accepts real NSURL pasteboard objects. For a single image, publish
    // the original image bytes as another representation on the SAME item, so
    // image-aware editors can paste it without losing the native file URL.
    if (urls.count == 1) {
      NSURL *url = urls.firstObject;
      NSData *data = [NSData dataWithContentsOfURL:url options:NSDataReadingMappedIfSafe error:NULL];
      NSString *imageType = imagePasteboardType(data);
      if (imageType) {
        NSPasteboardItem *item = [[NSPasteboardItem alloc] init];
        for (NSPasteboardType type in [url writableTypesForPasteboard:board]) {
          id representation = [url pasteboardPropertyListForType:type];
          if (representation)
            [item setPropertyList:representation forType:type];
        }
        BOOL hasFile = [item setString:url.absoluteString forType:NSPasteboardTypeFileURL];
        BOOL hasImage = [item setData:data forType:imageType];
        if (hasFile && hasImage) {
          [board clearContents];
          BOOL wrote = [board writeObjects:@[item]];
#if !__has_feature(objc_arc)
          [item release];
#endif
          if (wrote)
            return board.changeCount;
        } else {
#if !__has_feature(objc_arc)
          [item release];
#endif
        }
      }
    }

    [board clearContents];
    if (![board writeObjects:urls])
      return -1;
    return board.changeCount;
  }
}

int clipboardHasFilePaths(CFStringRef name)
{
  @autoreleasepool {
    NSPasteboard *board = name ? [NSPasteboard pasteboardWithName:(__bridge NSString *)name]
                               : NSPasteboard.generalPasteboard;
    if (!board)
      return 0;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    if ([board.types containsObject:NSPasteboardTypeFileURL] ||
        [board.types containsObject:NSFilenamesPboardType])
      return 1;
#pragma clang diagnostic pop
    return [board canReadObjectForClasses:@[[NSURL class]]
                                  options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}];
  }
}

CFArrayRef copyClipboardFilePaths(CFStringRef name)
{
  @autoreleasepool {
    NSPasteboard *board = name ? [NSPasteboard pasteboardWithName:(__bridge NSString *)name]
                               : NSPasteboard.generalPasteboard;
    if (!board)
      return NULL;
    NSDictionary *options = @{NSPasteboardURLReadingFileURLsOnlyKey: @YES};
    NSArray *urls = [board readObjectsForClasses:@[[NSURL class]] options:options];
    NSMutableArray<NSString *> *paths = [NSMutableArray arrayWithCapacity:urls.count];
    for (NSURL *url in urls) {
      NSString *path = url.path;
      if (!url.isFileURL || !path.isAbsolutePath ||
          (url.host.length && ![url.host isEqualToString:@"localhost"]))
        return NULL;
      [paths addObject:path];
    }
    // Some older file managers provide a legacy filename array.
    if (paths.count == 0) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
      NSArray *legacy = [board propertyListForType:NSFilenamesPboardType];
#pragma clang diagnostic pop
      if ([legacy isKindOfClass:NSArray.class]) {
        for (id path in legacy) {
          if (![path isKindOfClass:NSString.class] || ![(NSString *)path isAbsolutePath])
            return NULL;
          [paths addObject:path];
        }
      }
    }
    return (CFArrayRef)CFRetain((__bridge CFArrayRef)paths);
  }
}

long long getClipboardChangeCount(void)
{
  @autoreleasepool {
    return NSPasteboard.generalPasteboard.changeCount;
  }
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

CFStringRef getDraggedFileURL()
{
  NSString *pbName = NSDragPboard;
  NSPasteboard *pboard = [NSPasteboard pasteboardWithName:pbName];

  NSMutableString *string;
  string = [[NSMutableString alloc] initWithCapacity:0];

  NSArray *files = [pboard propertyListForType:NSFilenamesPboardType];
  for (id file in files) {
    [string appendString:(NSString *)file];
    [string appendString:@"\0"];
  }

  return (CFStringRef)string;
}
