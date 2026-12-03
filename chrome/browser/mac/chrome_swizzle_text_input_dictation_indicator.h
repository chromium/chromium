// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_MAC_CHROME_SWIZZLE_TEXT_INPUT_DICTATION_INDICATOR_H_
#define CHROME_BROWSER_MAC_CHROME_SWIZZLE_TEXT_INPUT_DICTATION_INDICATOR_H_

#import <Foundation/Foundation.h>

// Serializes NSTextInputContext's private dictation cursor-accessory SPI onto
// the main thread and suppresses same-context re-entrancy during teardown.
// TODO(https://crbug.com/591922369): Remove once FB25817488 is fixed in AppKit.
@interface ChromeSwizzleTextInputDictationIndicator : NSObject

+ (void)install;

+ (BOOL)isInstalledForTesting;
+ (void)uninstallForTesting;

@end

#endif  // CHROME_BROWSER_MAC_CHROME_SWIZZLE_TEXT_INPUT_DICTATION_INDICATOR_H_
