// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/live_activity/model/ios_chrome_live_activity_manager.h"

#import <optional>
#import <string_view>

#import "base/scoped_observation.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/live_activity/model/fake_live_activity_handler.h"
#import "ios/chrome/browser/live_activity/model/live_activity_observer_bridge.h"
#import "ios/chrome/browser/live_activity/model/live_activity_swift.h"
#import "ios/chrome/browser/live_activity/public/features.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

constexpr char kID[] = "test-activity-id";
NSString* const kTestActivityID = @"test-activity-id";

class MockLiveActivityObserver : public IOSChromeLiveActivityManager::Observer {
 public:
  MOCK_METHOD(void,
              OnLiveActivityDidStart,
              (LiveActivityFeature feature, std::string_view activity_id),
              (override));
  MOCK_METHOD(void,
              OnLiveActivityDidFailToStart,
              (LiveActivityFeature feature, std::string_view error_description),
              (override));
  MOCK_METHOD(void,
              OnLiveActivityDidChangeState,
              (LiveActivityFeature feature,
               std::string_view activity_id,
               LiveActivityState state),
              (override));
  MOCK_METHOD(void,
              OnLiveActivityBackgroundDidFinish,
              (LiveActivityFeature feature,
               std::string_view activity_id,
               LiveActivityOutcome outcome),
              (override));
};

// Unit tests for `IOSChromeLiveActivityManager` and
// `LiveActivityObserverBridge`.
class IOSChromeLiveActivityManagerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    manager_.emplace(
        [[LiveActivityHandler alloc] initWithProfileName:@"TestProfile"]);
  }

  void TearDown() override {
    if (manager_) {
      manager_->Shutdown();
      manager_.reset();
    }
    PlatformTest::TearDown();
  }

  // Must be declared before `task_environment_` so feature overrides are set
  // before worker threads start and torn down after they join.
  base::test::ScopedFeatureList scoped_feature_list_{kIOSLiveActivityManager};
  web::WebTaskEnvironment task_environment_;
  std::optional<IOSChromeLiveActivityManager> manager_;
};

// Tests that `IOSChromeLiveActivityManager` exposes its profile name, forwards
// all bridged callbacks to `Observer`s, and stops forwarding on removal,
// `[bridge disconnect]`, and `Shutdown()`.
TEST_F(IOSChromeLiveActivityManagerTest,
       ObserverReceivesStartFailureAndLifecycleStateChanges) {
  testing::StrictMock<MockLiveActivityObserver> observer;
  base::ScopedObservation<IOSChromeLiveActivityManager,
                          IOSChromeLiveActivityManager::Observer>
      observation(&observer);
  observation.Observe(&*manager_);

  id<LiveActivityHandling> handler = manager_->GetLiveActivityHandler();
  ASSERT_NE(handler, nil);
  EXPECT_NSEQ(handler.profileName, @"TestProfile");

  EXPECT_CALL(observer, OnLiveActivityDidStart(
                            LiveActivityFeature::kFirstRunOnboarding, kID));
  [handler activityDidStartWithFeature:LiveActivityFeatureObjCFirstRunOnboarding
                            activityID:kTestActivityID];

  EXPECT_CALL(observer,
              OnLiveActivityDidFailToStart(
                  LiveActivityFeature::kFirstRunOnboarding, "Simulated error"));
  [handler activityDidFailToStartWithFeature:
               LiveActivityFeatureObjCFirstRunOnboarding
                            errorDescription:@"Simulated error"];

  EXPECT_CALL(observer, OnLiveActivityDidChangeState(
                            LiveActivityFeature::kFirstRunOnboarding, kID,
                            LiveActivityState::kStale));
  [handler activityDidChangeStateWithFeature:
               LiveActivityFeatureObjCFirstRunOnboarding
                                  activityID:kTestActivityID
                                       state:LiveActivityStateObjCStale];

  EXPECT_CALL(observer, OnLiveActivityBackgroundDidFinish(
                            LiveActivityFeature::kFirstRunOnboarding, kID,
                            LiveActivityOutcome::kCompleted));
  [handler
      activityBackgroundDidFinishWithFeature:
          LiveActivityFeatureObjCFirstRunOnboarding
                                  activityID:kTestActivityID
                                     outcome:LiveActivityOutcomeObjCCompleted];
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Removing `observation` suppresses subsequent callbacks.
  observation.Reset();
  [handler activityDidStartWithFeature:LiveActivityFeatureObjCFirstRunOnboarding
                            activityID:kTestActivityID];

  // Re-attach `observation` to verify `[standalone_bridge disconnect]` and
  // `manager_->Shutdown()` against an active observer.
  observation.Observe(&*manager_);
  LiveActivityObserverBridge* standalone_bridge =
      [[LiveActivityObserverBridge alloc] initWithManager:&*manager_];
  EXPECT_CALL(observer, OnLiveActivityDidStart(
                            LiveActivityFeature::kFirstRunOnboarding, kID));
  [standalone_bridge
      activityDidStartWithFeature:LiveActivityFeatureObjCFirstRunOnboarding
                       activityID:kTestActivityID];
  testing::Mock::VerifyAndClearExpectations(&observer);

  [standalone_bridge disconnect];
  [standalone_bridge
      activityDidStartWithFeature:LiveActivityFeatureObjCFirstRunOnboarding
                       activityID:kTestActivityID];

  manager_->Shutdown();
  EXPECT_EQ(manager_->GetLiveActivityHandler(), nil);
  EXPECT_EQ(handler.observer, nil);
  [handler activityDidStartWithFeature:LiveActivityFeatureObjCFirstRunOnboarding
                            activityID:kTestActivityID];
}

// Tests that `IOSChromeLiveActivityManager` accepts an injected
// `FakeLiveActivityHandler`, forwards its observer callbacks, and shuts it down
// on `Shutdown()`.
TEST_F(IOSChromeLiveActivityManagerTest,
       InjectedFakeHandlerForwardsCallbacksAndShutsDown) {
  FakeLiveActivityHandler* fake_handler =
      [[FakeLiveActivityHandler alloc] initWithProfileName:@"FakeProfile"];
  IOSChromeLiveActivityManager fake_manager(fake_handler);

  testing::StrictMock<MockLiveActivityObserver> observer;
  base::ScopedObservation<IOSChromeLiveActivityManager,
                          IOSChromeLiveActivityManager::Observer>
      observation(&observer);
  observation.Observe(&fake_manager);

  EXPECT_EQ(fake_manager.GetLiveActivityHandler(), fake_handler);
  EXPECT_NSEQ(fake_manager.GetLiveActivityHandler().profileName,
              @"FakeProfile");
  EXPECT_CALL(observer, OnLiveActivityDidStart(
                            LiveActivityFeature::kFirstRunOnboarding, kID));
  [fake_handler
      activityDidStartWithFeature:LiveActivityFeatureObjCFirstRunOnboarding
                       activityID:kTestActivityID];
  testing::Mock::VerifyAndClearExpectations(&observer);

  fake_manager.Shutdown();
  EXPECT_TRUE(fake_handler.shutdownCalled);
  EXPECT_EQ(fake_handler.observer, nil);
  EXPECT_EQ(fake_manager.GetLiveActivityHandler(), nil);
}

}  // namespace
