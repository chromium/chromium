// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TEST_FAKE_DROP_PLACEHOLDER_CONTEXT_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TEST_FAKE_DROP_PLACEHOLDER_CONTEXT_H_

#import <UIKit/UIKit.h>

// Fake `UICollectionViewDropPlaceholderContext` that records
// `deletePlaceholder` invocations for mediator drop unit tests.
@interface FakeDropPlaceholderContext
    : NSObject <UICollectionViewDropPlaceholderContext>

// Whether `deletePlaceholder` has been called on this context.
@property(nonatomic, assign, getter=isPlaceholderDeleted)
    BOOL placeholderDeleted;

@end

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TEST_FAKE_DROP_PLACEHOLDER_CONTEXT_H_
