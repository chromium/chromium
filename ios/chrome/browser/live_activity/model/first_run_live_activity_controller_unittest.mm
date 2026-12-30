// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/live_activity/model/live_activity_swift.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

// Unit tests for `FirstRunLiveActivityControllerImpl`. iOS refuses Live
// Activities in the test app, so these cover the cases without an activity. The
// strict delegate mock fails on any unexpected callback.
class FirstRunLiveActivityControllerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    controller_ = [[FirstRunLiveActivityControllerImpl alloc]
        initWithProfileName:@"TestProfile"];
    delegate_ = OCMStrictProtocolMock(
        @protocol(FirstRunLiveActivityControllerDelegate));
    controller_.delegate = delegate_;
  }

  void TearDown() override {
    [controller_ shutdown];
    EXPECT_OCMOCK_VERIFY(delegate_);
    PlatformTest::TearDown();
  }

  // Starts the staged activity, with 20 seconds in the Dynamic Island and one
  // hour on the Lock Screen.
  void StartActivity() {
    [controller_
        startActivityWithConfig:[FirstRunLiveActivityConfig
                                    configDismissingDynamicIslandAfter:20
                                                       lockScreenAfter:3600]];
  }

  FirstRunLiveActivityControllerImpl* controller_ = nil;
  OCMockObject<FirstRunLiveActivityControllerDelegate>* delegate_ = nil;
};

// Tests that restoring and ending do nothing without an activity.
TEST_F(FirstRunLiveActivityControllerTest, NoActivityToRestoreOrEnd) {
  EXPECT_EQ([controller_ restoreStepFromPreviousSession], 0);
  EXPECT_EQ([controller_ endActivityImmediately], LiveActivityEndResultNone);
}

// Tests that a refused request isn't reported while staging.
TEST_F(FirstRunLiveActivityControllerTest, StagingIsSilentWhenRefused) {
  [controller_ stageActivityInForegroundWithStep:1];
  EXPECT_EQ([controller_ endActivityImmediately], LiveActivityEndResultNone);
}

// Tests that starting reports a failure when no activity is staged, because the
// step is invalid or iOS refused the request.
TEST_F(FirstRunLiveActivityControllerTest, StartingWithoutActivityFails) {
  for (NSInteger step : {-1, 0, 1, 5}) {
    SCOPED_TRACE(step);
    [controller_ stageActivityInForegroundWithStep:step];
    OCMExpect([delegate_ firstRunLiveActivityController:controller_
                     didFailToStartWithErrorDescription:[OCMArg any]]);
    StartActivity();
    EXPECT_OCMOCK_VERIFY(delegate_);
  }
}

// Tests that `-shutdown` clears the delegate and stops all callbacks.
TEST_F(FirstRunLiveActivityControllerTest, ShutdownStopsCallbacks) {
  ASSERT_EQ(controller_.delegate, delegate_);
  [controller_ stageActivityInForegroundWithStep:1];
  [controller_ shutdown];
  EXPECT_EQ(controller_.delegate, nil);
  StartActivity();
}

}  // namespace
