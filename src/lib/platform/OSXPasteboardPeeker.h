/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2013 - 2016 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#import <CoreFoundation/CoreFoundation.h>
#include <stddef.h>

#if defined(__cplusplus)
extern "C"
{
#endif

  CFStringRef getDraggedFileURL();

  // Publish existing local files using native AppKit pasteboard writers.
  // NULL name selects the system clipboard; another name allows isolated tests.
  // Returns the resulting change count, or -1 on failure.
  long long writeClipboardFilePaths(const char *const *paths, size_t count, CFStringRef name);
  long long getClipboardChangeCount(void);

#if defined(__cplusplus)
}
#endif
