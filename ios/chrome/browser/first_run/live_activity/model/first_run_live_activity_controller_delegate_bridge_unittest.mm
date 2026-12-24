// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/live_activity/model/first_run_live_activity_controller_delegate_bridge.h"

#import <optional>
#import <string>

#import "ios/chrome/browser/first_run/live_activity/model/fake_first_run_live_activity_controller.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

class RecordingTarget
    : public FirstRunLiveActivityControllerDelegateBridgeTarget {
 public:
  void OnLiveActivityDidStart() override { started_ = true; }

  void OnLiveActivityDidFailToStart(
      const std::string& error_description) override {
    failed_ = error_description;
  }

  void OnLiveActivityDidChangeState(LiveActivityState state) override {
    state_ = state;
  }

  void OnDynamicIslandDismissalDidFinish(
      DynamicIslandDismissalOutcome outcome) override {
    outcome_ = outcome;
  }

  bool started_ = false;
  std::string failed_;
  std::optional<LiveActivityState> state_;
  std::optional<DynamicIslandDismissalOutcome> outcome_;
};

using FirstRunLiveActivityControllerDelegateBridgeTest = PlatformTest;

// Tests that all four delegate callbacks forward to the C++ target with
// converted arguments and are ignored after `-disconnect`.
TEST_F(FirstRunLiveActivityControllerDelegateBridgeTest,
       ForwardsCallbacksAndIgnoresAfterDisconnect) {
  RecordingTarget target;
  FakeFirstRunLiveActivityController* controller =
      [[FakeFirstRunLiveActivityController alloc] init];
  FirstRunLiveActivityControllerDelegateBridge* bridge =
      [[FirstRunLiveActivityControllerDelegateBridge alloc]
          initWithTarget:&target];

  auto invoke_all = ^{
    [bridge firstRunLiveActivityControllerDidStart:controller];
    [bridge firstRunLiveActivityController:controller
        didFailToStartWithErrorDescription:@"boom"];
    [bridge firstRunLiveActivityController:controller
                            didChangeState:LiveActivityStateObjCStale];
    [bridge firstRunLiveActivityController:controller
        didFinishDynamicIslandDismissalWithOutcome:
            DynamicIslandDismissalOutcomeObjCFailedTimeoutWillDimInstead];
  };

  invoke_all();
  EXPECT_TRUE(target.started_);
  EXPECT_EQ(target.failed_, "boom");
  EXPECT_EQ(target.state_, LiveActivityState::kStale);
  EXPECT_EQ(target.outcome_,
            DynamicIslandDismissalOutcome::kFailedTimeoutWillDimInstead);

  target = {};
  [bridge disconnect];
  invoke_all();
  EXPECT_FALSE(target.started_);
  EXPECT_TRUE(target.failed_.empty());
  EXPECT_FALSE(target.state_.has_value());
  EXPECT_FALSE(target.outcome_.has_value());
}

}  // namespace
