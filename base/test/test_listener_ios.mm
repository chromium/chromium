// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/test_listener_ios.h"

#import <Foundation/Foundation.h>

#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_IOS_TVOS)
#import <UIKit/UIKit.h>
#endif

// The iOS watchdog timer will kill an app that doesn't spin the main event
// loop often enough. This uses a Gtest TestEventListener to spin the current
// loop after each test finishes. However, if any individual test takes too
// long, it is still possible that the app will get killed.

namespace {

// Clears the app's persistent `NSUserDefaults` domain when non-empty. Skipping
// removal when already empty avoids unnecessary `cfprefsd` writes and
// `NSUserDefaultsDidChangeNotification` broadcasts between tests.
void ClearStandardUserDefaults() {
  NSString* bundle_id = [NSBundle mainBundle].bundleIdentifier;
  if (!bundle_id) {
    return;
  }
  NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
  if ([defaults persistentDomainForName:bundle_id].count > 0) {
    [defaults removePersistentDomainForName:bundle_id];
  }
}

class IOSRunLoopListener : public testing::EmptyTestEventListener {
 public:
  void OnTestProgramStart(const testing::UnitTest& unit_test) override;
  void OnTestEnd(const testing::TestInfo& test_info) override;

 private:
#if !BUILDFLAG(IS_IOS_TVOS)
  // Clears `UIPasteboard.generalPasteboard` when `force_check` is true or when
  // its `changeCount` has changed since the last clear.
  void ClearPasteboardIfNeeded(bool force_check);

  NSInteger last_cleared_change_count_ = -1;
#endif
};

void IOSRunLoopListener::OnTestProgramStart(
    const testing::UnitTest& unit_test) {
  @autoreleasepool {
    // Clear stale NSUserDefaults and UIPasteboard state left by a prior run on
    // a reused simulator (e.g. after a crash or watchdog kill that skipped
    // OnTestEnd).
    ClearStandardUserDefaults();
#if !BUILDFLAG(IS_IOS_TVOS)
    ClearPasteboardIfNeeded(/*force_check=*/true);
#endif
  }
}

void IOSRunLoopListener::OnTestEnd(const testing::TestInfo& test_info) {
  @autoreleasepool {
    // At the end of the test, spin the default loop for a moment.
    NSDate* stop_date = [NSDate dateWithTimeIntervalSinceNow:0.001];
    [NSRunLoop.currentRunLoop runUntilDate:stop_date];

    // Clear NSUserDefaults and UIPasteboard to prevent state leakage.
    ClearStandardUserDefaults();
#if !BUILDFLAG(IS_IOS_TVOS)
    ClearPasteboardIfNeeded(/*force_check=*/false);
#endif
  }
}

#if !BUILDFLAG(IS_IOS_TVOS)
void IOSRunLoopListener::ClearPasteboardIfNeeded(bool force_check) {
  UIPasteboard* pasteboard = UIPasteboard.generalPasteboard;
  if (!force_check && pasteboard.changeCount == last_cleared_change_count_) {
    return;
  }
  if (pasteboard.numberOfItems > 0) {
    pasteboard.items = @[];
  }
  last_cleared_change_count_ = pasteboard.changeCount;
}
#endif

}  // namespace

namespace base::test_listener_ios {

void RegisterTestEndListener() {
  testing::TestEventListeners& listeners =
      testing::UnitTest::GetInstance()->listeners();
  listeners.Append(new IOSRunLoopListener);
}

}  // namespace base::test_listener_ios
