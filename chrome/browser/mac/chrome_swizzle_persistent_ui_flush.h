// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_MAC_CHROME_SWIZZLE_PERSISTENT_UI_FLUSH_H_
#define CHROME_BROWSER_MAC_CHROME_SWIZZLE_PERSISTENT_UI_FLUSH_H_

#import <Foundation/Foundation.h>

// On macOS 13, skips `-[NSPersistentUIManager flushAllChanges]` while
// `NSApp.delegate` is nil so AppKit does not latch secure restorable state
// coding as disabled during early startup modal alerts before `AppController`
// is installed (see https://crbug.com/40869494#comment15).
//
// This is safe because Chromium does not use restorable state encoding anyway,
// and doubly-safe because, even if it did, who cares about restoring the state
// of the earliest startup modal alerts?
//
// TODO(https://crbug.com/40869494): Remove this class and all callers once
// macOS 14 is the minimum supported OS.
@interface ChromeSwizzlePersistentUIFlush : NSObject

+ (void)install;

+ (void)installForClassForTesting:(Class)targetClass;
+ (BOOL)isInstalledForTesting;
+ (void)uninstallForTesting;

@end

#endif  // CHROME_BROWSER_MAC_CHROME_SWIZZLE_PERSISTENT_UI_FLUSH_H_
