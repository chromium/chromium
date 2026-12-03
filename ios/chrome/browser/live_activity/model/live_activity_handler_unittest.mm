// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "base/apple/foundation_util.h"
#import "ios/chrome/browser/live_activity/model/live_activity_swift.h"
#import "ios/chrome/browser/live_activity/public/constants.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

// Compile-time parity checks between C++ and Swift lifecycle enums.
static_assert(static_cast<NSInteger>(LiveActivityFeature::kUnknown) ==
              LiveActivityFeatureObjCUnknown);
static_assert(
    static_cast<NSInteger>(LiveActivityFeature::kFirstRunOnboarding) ==
    LiveActivityFeatureObjCFirstRunOnboarding);

static_assert(static_cast<NSInteger>(LiveActivityState::kActive) ==
              LiveActivityStateObjCActive);
static_assert(static_cast<NSInteger>(LiveActivityState::kEnded) ==
              LiveActivityStateObjCEnded);
static_assert(static_cast<NSInteger>(LiveActivityState::kDismissed) ==
              LiveActivityStateObjCDismissed);
static_assert(static_cast<NSInteger>(LiveActivityState::kStale) ==
              LiveActivityStateObjCStale);
static_assert(static_cast<NSInteger>(LiveActivityState::kDisabled) ==
              LiveActivityStateObjCDisabled);

static_assert(static_cast<NSInteger>(LiveActivityOutcome::kCompleted) ==
              LiveActivityOutcomeObjCCompleted);
static_assert(static_cast<NSInteger>(LiveActivityOutcome::kCanceled) ==
              LiveActivityOutcomeObjCCanceled);
static_assert(static_cast<NSInteger>(LiveActivityOutcome::kExpired) ==
              LiveActivityOutcomeObjCExpired);

NSString* const kTestProfileName = @"TestProfile";
NSString* const kTestActivityID = @"test-activity-id";

using LiveActivityHandlerTest = PlatformTest;

// Tests that `LiveActivityHandler` exposes its originating profile name and
// lazily creates `FirstRunLiveActivityManager` with the same profile name.
TEST_F(LiveActivityHandlerTest, ExposesProfileNameAndFirstRunManager) {
  LiveActivityHandler* handler =
      [[LiveActivityHandler alloc] initWithProfileName:kTestProfileName];
  EXPECT_NSEQ(handler.profileName, kTestProfileName);

  FirstRunLiveActivityManager* first_run_manager =
      base::apple::ObjCCastStrict<FirstRunLiveActivityManager>(
          handler.firstRunManager);
  ASSERT_NE(first_run_manager, nil);
  EXPECT_EQ(first_run_manager, handler.firstRunManager);
  EXPECT_NSEQ(first_run_manager.profileName, kTestProfileName);
  EXPECT_EQ(first_run_manager.feature,
            LiveActivityFeatureObjCFirstRunOnboarding);
  EXPECT_EQ([first_run_manager rehydratedActiveStep], 0);

  [handler shutdown];
  EXPECT_EQ(handler.firstRunManager, nil);

  // Accessing `firstRunManager` after `shutdown` without prior instantiation
  // also returns `nil`.
  LiveActivityHandler* shutdown_handler =
      [[LiveActivityHandler alloc] initWithProfileName:kTestProfileName];
  [shutdown_handler shutdown];
  EXPECT_EQ(shutdown_handler.firstRunManager, nil);
}

// Tests that `LiveActivityHandler` forwards all observer callbacks to its
// `observer` and stops forwarding after `shutdown`.
TEST_F(LiveActivityHandlerTest, ForwardsObserverCallbacksAndStopsOnShutdown) {
  LiveActivityHandler* handler =
      [[LiveActivityHandler alloc] initWithProfileName:kTestProfileName];
  OCMockObject<LiveActivityObserver>* observer =
      OCMStrictProtocolMock(@protocol(LiveActivityObserver));
  handler.observer = observer;

  OCMExpect([observer
      activityDidStartWithFeature:LiveActivityFeatureObjCFirstRunOnboarding
                       activityID:kTestActivityID]);
  OCMExpect([observer activityDidFailToStartWithFeature:
                          LiveActivityFeatureObjCFirstRunOnboarding
                                       errorDescription:@"Simulated failure"]);
  OCMExpect([observer
      activityDidChangeStateWithFeature:
          LiveActivityFeatureObjCFirstRunOnboarding
                             activityID:kTestActivityID
                                  state:LiveActivityStateObjCStale]);
  OCMExpect([observer
      activityBackgroundDidFinishWithFeature:
          LiveActivityFeatureObjCFirstRunOnboarding
                                  activityID:kTestActivityID
                                     outcome:LiveActivityOutcomeObjCCompleted]);

  [handler activityDidStartWithFeature:LiveActivityFeatureObjCFirstRunOnboarding
                            activityID:kTestActivityID];
  [handler activityDidFailToStartWithFeature:
               LiveActivityFeatureObjCFirstRunOnboarding
                            errorDescription:@"Simulated failure"];
  [handler activityDidChangeStateWithFeature:
               LiveActivityFeatureObjCFirstRunOnboarding
                                  activityID:kTestActivityID
                                       state:LiveActivityStateObjCStale];
  [handler
      activityBackgroundDidFinishWithFeature:
          LiveActivityFeatureObjCFirstRunOnboarding
                                  activityID:kTestActivityID
                                     outcome:LiveActivityOutcomeObjCCompleted];
  EXPECT_OCMOCK_VERIFY(observer);

  [handler shutdown];
  EXPECT_EQ(handler.observer, nil);
  [handler activityDidStartWithFeature:LiveActivityFeatureObjCFirstRunOnboarding
                            activityID:kTestActivityID];
  EXPECT_OCMOCK_VERIFY(observer);
}

}  // namespace
