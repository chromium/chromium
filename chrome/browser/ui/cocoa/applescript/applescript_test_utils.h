// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_COCOA_APPLESCRIPT_APPLESCRIPT_TEST_UTILS_H_
#define CHROME_BROWSER_UI_COCOA_APPLESCRIPT_APPLESCRIPT_TEST_UTILS_H_

#import <Foundation/Foundation.h>

namespace AppleScript {

// Loads the Chromium script suite as defined by the .sdef so that test code can
// do end-to-end testing. Returns true iff the suite was successfully loaded.
bool EnsureAppleScriptSuiteLoaded();

// Dispatches a raw Apple event to the current process and returns its reply
// descriptor, or nil if dispatch fails.
NSAppleEventDescriptor* DispatchAppleEvent(NSAppleEventDescriptor* event);

}  // namespace AppleScript

#endif  // CHROME_BROWSER_UI_COCOA_APPLESCRIPT_APPLESCRIPT_TEST_UTILS_H_
