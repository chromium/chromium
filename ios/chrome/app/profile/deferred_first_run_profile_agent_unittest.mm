// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/app/profile/deferred_first_run_profile_agent.h"

#import <memory>
#import <utility>
#import <vector>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/values.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/app/profile/profile_init_stage.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/profile/profile_state_test_utils.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/mock_promos_manager.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/screen/ui_bundled/screen_type.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_activation_level.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/platform_test.h"

using ::testing::_;
using ::testing::NiceMock;

namespace {

class DeferredFirstRunProfileAgentTest : public PlatformTest {
 protected:
  DeferredFirstRunProfileAgentTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        PromosManagerFactory::GetInstance(),
        base::BindOnce(&std::make_unique<NiceMock<MockPromosManager>>));
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(&std::make_unique<
                       NiceMock<feature_engagement::test::MockTracker>>));
    profile_ = std::move(builder).Build();

    promos_manager_ = static_cast<NiceMock<MockPromosManager>*>(
        PromosManagerFactory::GetForProfile(profile_.get()));
    mock_tracker_ =
        static_cast<NiceMock<feature_engagement::test::MockTracker>*>(
            feature_engagement::TrackerFactory::GetForProfile(profile_.get()));

    profile_state_ = [[ProfileState alloc] initWithAppState:nil];
    profile_state_.profile = profile_.get();

    profile_agent_ = [[DeferredFirstRunProfileAgent alloc] init];
    [profile_state_ addAgent:profile_agent_];
  }

  void TearDown() override {
    [scene_state_ shutdown];
    scene_state_ = nil;
    profile_state_.profile = nullptr;
    profile_agent_ = nil;
    profile_state_ = nil;
    mock_tracker_ = nullptr;
    promos_manager_ = nullptr;
    profile_.reset();
    PlatformTest::TearDown();
  }

  // Connects a fake scene at `level` to `profile_state_`.
  void ConnectSceneWithActivationLevel(SceneActivationLevel level) {
    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_.get()];
    scene_state_.activationLevel = level;
    [profile_state_ sceneStateConnected:scene_state_];
  }

  // Persists `screens` as the deferred screens in Local State. Tests that
  // expect the promo to stay registered use `ScreenType::kBestFeatures`,
  // which is always eligible and is never pruned.
  void SetDeferredScreens(const std::vector<ScreenType>& screens) {
    base::ListValue deferred_screens;
    for (ScreenType screen : screens) {
      deferred_screens.Append(static_cast<int>(screen));
    }
    GetApplicationContext()->GetLocalState()->SetList(
        prefs::kFirstRunDeferredScreens, std::move(deferred_screens));
  }

  // Clears deferred screens in Local State.
  void ClearDeferredScreens() {
    GetApplicationContext()->GetLocalState()->ClearPref(
        prefs::kFirstRunDeferredScreens);
  }

  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<NiceMock<MockPromosManager>> promos_manager_ = nullptr;
  raw_ptr<NiceMock<feature_engagement::test::MockTracker>> mock_tracker_ =
      nullptr;
  ProfileState* profile_state_ = nil;
  DeferredFirstRunProfileAgent* profile_agent_ = nil;
  FakeSceneState* scene_state_ = nil;
};

// Tests that reaching `kFinal` registers the DeferredFirstRun promo when
// deferred screens exist in Local State.
TEST_F(DeferredFirstRunProfileAgentTest, RegistersPromoAtFinalStage) {
  SetDeferredScreens({ScreenType::kBestFeatures});

  EXPECT_CALL(*promos_manager_, RegisterPromoForSingleDisplay(
                                    promos_manager::Promo::DeferredFirstRun))
      .Times(1);
  EXPECT_CALL(*promos_manager_, DeregisterPromo(_)).Times(0);

  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);
}

// Tests that reaching `kFinal` deregisters the DeferredFirstRun promo when no
// deferred screens remain in Local State.
TEST_F(DeferredFirstRunProfileAgentTest,
       DeregistersPromoAtFinalStageWhenNoDeferredScreens) {
  ClearDeferredScreens();

  EXPECT_CALL(*promos_manager_, RegisterPromoForSingleDisplay(_)).Times(0);
  EXPECT_CALL(*promos_manager_,
              DeregisterPromo(promos_manager::Promo::DeferredFirstRun))
      .Times(1);

  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);
}

// Tests that reaching `kFinal` removes deferred screens that are no longer
// eligible (`kHistorySync` while signed out), and that emptying the list
// completes the deferred First Run, deregisters the promo and removes the
// agent.
TEST_F(DeferredFirstRunProfileAgentTest,
       PrunesIneligibleScreensAndDeregistersPromoAtFinalStage) {
  SetDeferredScreens({ScreenType::kHistorySync});

  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSDeferredFirstRunComplete))
      .Times(1);
  EXPECT_CALL(*promos_manager_, RegisterPromoForSingleDisplay(_)).Times(0);
  EXPECT_CALL(*promos_manager_,
              DeregisterPromo(promos_manager::Promo::DeferredFirstRun))
      .Times(1);

  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);

  EXPECT_TRUE(GetApplicationContext()
                  ->GetLocalState()
                  ->GetList(prefs::kFirstRunDeferredScreens)
                  .empty());
  EXPECT_FALSE([profile_state_.connectedAgents containsObject:profile_agent_]);
}

// Tests that after cold start completes (`kFinal`), every time a scene becomes
// foreground active, the DeferredFirstRun promo is registered when deferred
// screens exist in Local State.
TEST_F(DeferredFirstRunProfileAgentTest,
       RegistersPromoWhenSceneBecomesActiveAtFinalStage) {
  SetDeferredScreens({ScreenType::kBestFeatures});
  ConnectSceneWithActivationLevel(SceneActivationLevelBackground);
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);

  EXPECT_CALL(*promos_manager_, RegisterPromoForSingleDisplay(
                                    promos_manager::Promo::DeferredFirstRun))
      .Times(1);
  EXPECT_CALL(*promos_manager_, DeregisterPromo(_)).Times(0);

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
}

// Tests that after cold start completes (`kFinal`), every time a scene becomes
// foreground active, the DeferredFirstRun promo is deregistered once deferred
// screens have been cleared from Local State.
TEST_F(DeferredFirstRunProfileAgentTest,
       DeregistersPromoWhenSceneBecomesActiveAfterClearingScreens) {
  SetDeferredScreens({ScreenType::kBestFeatures});
  ConnectSceneWithActivationLevel(SceneActivationLevelForegroundActive);
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);

  ClearDeferredScreens();
  scene_state_.activationLevel = SceneActivationLevelBackground;

  EXPECT_CALL(*promos_manager_, RegisterPromoForSingleDisplay(_)).Times(0);
  EXPECT_CALL(*promos_manager_,
              DeregisterPromo(promos_manager::Promo::DeferredFirstRun))
      .Times(1);

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
}

// Tests that a scene becoming foreground active before `kFinal` does not
// register or deregister the promo.
TEST_F(DeferredFirstRunProfileAgentTest,
       DoesNotUpdatePromoWhenSceneBecomesActiveBeforeFinalStage) {
  SetDeferredScreens({ScreenType::kBestFeatures});
  ConnectSceneWithActivationLevel(SceneActivationLevelBackground);
  SetProfileStateInitStage(profile_state_, ProfileInitStage::kNormalUI);

  EXPECT_CALL(*promos_manager_, RegisterPromoForSingleDisplay(_)).Times(0);
  EXPECT_CALL(*promos_manager_, DeregisterPromo(_)).Times(0);

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
}

}  // namespace
