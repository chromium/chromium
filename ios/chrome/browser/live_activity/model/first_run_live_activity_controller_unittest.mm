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

// Tests that `-shutdown` clears the delegate.
TEST_F(FirstRunLiveActivityControllerTest, ShutdownClearsDelegate) {
  ASSERT_EQ(controller_.delegate, delegate_);
  [controller_ shutdown];
  EXPECT_EQ(controller_.delegate, nil);
}

}  // namespace
