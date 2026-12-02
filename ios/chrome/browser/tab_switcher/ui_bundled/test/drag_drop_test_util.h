// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TEST_DRAG_DROP_TEST_UTIL_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TEST_DRAG_DROP_TEST_UTIL_H_

#import <Foundation/Foundation.h>

// Waits for `item_provider` to asynchronously load an `NSURL` and returns
// whether loading succeeded without error and produced an `NSURL` instance.
bool ItemProviderLoadsURL(NSItemProvider* item_provider);

// Returns an `NSItemProvider` advertising `UTTypeURL` whose load handler
// always invokes its completion callback with a test `NSError`.
NSItemProvider* CreateFailingURLItemProvider();

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TEST_DRAG_DROP_TEST_UTIL_H_
