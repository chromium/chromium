// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/promo/model/default_browser_promo_scene_agent.h"

#import <memory>
#import <set>
#import <string>
#import <utility>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/scoped_refptr.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "base/time/time_override.h"
#import "base/values.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/prefs/pref_service.h"
#import "components/segmentation_platform/embedder/default_model/device_switcher_result_dispatcher.h"
#import "components/segmentation_platform/public/constants.h"
#import "components/segmentation_platform/public/features.h"
#import "components/segmentation_platform/public/input_context.h"
#import "components/segmentation_platform/public/prediction_options.h"
#import "components/segmentation_platform/public/result.h"
#import "components/segmentation_platform/public/segmentation_platform_service.h"
#import "components/segmentation_platform/public/testing/mock_segmentation_platform_service.h"
#import "components/segmentation_platform/public/types/processed_value.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/app/profile/profile_init_stage.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/profile/profile_state_test_utils.h"
#import "ios/chrome/browser/default_browser/model/features.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "ios/chrome/browser/default_browser/promo/post_default_abandonment/public/features.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/mock_promos_manager.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_metrics_helper.h"
#import "ios/chrome/browser/segmentation_platform/model/segmentation_platform_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/signin_util.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/web_distiller/model/distiller_service_factory.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/testing_application_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/device_form_factor.h"

using testing::_;
using testing::AnyNumber;
using testing::Mock;
using testing::NiceMock;

class DefaultBrowserPromoSceneAgentTest : public PlatformTest {
 public:
  DefaultBrowserPromoSceneAgentTest() : PlatformTest() {}

  static base::Time NowOverride() { return now_override_; }

  static void SetNowOverride(base::Time now_override) {
    now_override_ = now_override;
  }

 protected:
  void SetUp() override {
    ClearDefaultBrowserPromoData();
    ClearSharedUserDefaults();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<feature_engagement::test::MockTracker>));
    builder.AddTestingFactory(
        PromosManagerFactory::GetInstance(),
        base::BindOnce(&std::make_unique<NiceMock<MockPromosManager>>));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));

    promos_manager_ = static_cast<NiceMock<MockPromosManager>*>(
        PromosManagerFactory::GetForProfile(profile_));

    mock_tracker_ = static_cast<feature_engagement::test::MockTracker*>(
        feature_engagement::TrackerFactory::GetForProfile(profile_));

    profile_state_ = [[ProfileState alloc] initWithAppState:nil];
    SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);
    profile_state_.profile = profile_;

    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_];
    scene_state_.scene = static_cast<UIWindowScene*>(
        [[[UIApplication sharedApplication] connectedScenes] anyObject]);
    scene_state_.profileState = profile_state_;

    agent_ = [[DefaultBrowserPromoSceneAgent alloc] init];
    agent_.sceneState = scene_state_;
    agent_.promosManager = promos_manager_.get();

    web_state_.SetBrowserState(profile_);
    distilled_page_prefs_ = DistillerServiceFactory::GetForProfile(profile_)
                                ->GetDistilledPagePrefs();
    metrics_helper_ = std::make_unique<ReaderModeMetricsHelper>(
        &web_state_, distilled_page_prefs_);

    base::RunLoop run_loop;
    // Call IsFirstSessionAfterDeviceRestore() explicitly to make sure sentinel
    // files related to backup/restore are fully created before the test begins.
    IsFirstSessionAfterDeviceRestore(run_loop.QuitClosure());
    run_loop.Run();
  }

  void TearDown() override {
    [[NSUserDefaults standardUserDefaults]
        setBool:NO
         forKey:@"SimulatePostDeviceRestore"];
    [scene_state_ shutdown];
    scene_state_ = nil;
    profile_state_ = nil;
    agent_ = nil;
    metrics_helper_.reset();
    distilled_page_prefs_ = nullptr;
    mock_tracker_ = nullptr;
    promos_manager_ = nullptr;
    profile_ = nullptr;
    ClearDefaultBrowserPromoData();
    ClearSharedUserDefaults();
    ResetDeviceRestoreDataForTesting();
    PlatformTest::TearDown();
  }

  void SignIn() {
    FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(identity);
    AuthenticationServiceFactory::GetForProfile(profile_)->SignIn(
        identity, signin_metrics::AccessPoint::kStartPage);
  }

  void SimulatePostDeviceRestore() {
    [[NSUserDefaults standardUserDefaults]
        setBool:YES
         forKey:@"SimulatePostDeviceRestore"];

    ResetDeviceRestoreDataForTesting();
  }

  void SimulateReadingModeInteraction() {
    metrics_helper_->RecordReaderShown();
  }

  void VerifyPromoRegistration(std::set<promos_manager::Promo> promos) {
    // Allow other promo registration calls.
    EXPECT_CALL(*promos_manager_.get(), RegisterPromoForSingleDisplay(_))
        .Times(AnyNumber());
    // Expect a call to register the given promo.
    for (auto promo : promos) {
      EXPECT_CALL(*promos_manager_.get(), RegisterPromoForSingleDisplay(promo))
          .Times(1);
    }
    // Allow other promo deregistration calls.
    EXPECT_CALL(*promos_manager_.get(), DeregisterPromo(_)).Times(AnyNumber());
    // Expect no call to deregister the given promo.
    for (auto promo : promos) {
      EXPECT_CALL(*promos_manager_.get(), DeregisterPromo(promo)).Times(0);
    }
  }

  void VerifyPromoDeregistration(std::set<promos_manager::Promo> promos) {
    // Allow other promo registration calls.
    EXPECT_CALL(*promos_manager_.get(), RegisterPromoForSingleDisplay(_))
        .Times(AnyNumber());
    // Expect no call to register the given promo.
    for (auto promo : promos) {
      EXPECT_CALL(*promos_manager_.get(), RegisterPromoForSingleDisplay(promo))
          .Times(0);
    }
    // Allow other promo deregistration calls.
    EXPECT_CALL(*promos_manager_.get(), DeregisterPromo(_)).Times(AnyNumber());
    // Expect a call to deregister the given promo.
    for (auto promo : promos) {
      EXPECT_CALL(*promos_manager_.get(), DeregisterPromo(promo)).Times(1);
    }
  }

  void VerifyAllDeregistration() {
    // No registration calls should happen for any promo.
    EXPECT_CALL(*promos_manager_.get(), RegisterPromoForSingleDisplay(_))
        .Times(0);

    // All promos should be deregistered.
    EXPECT_CALL(
        *promos_manager_.get(),
        DeregisterPromo(promos_manager::Promo::PostRestoreDefaultBrowserAlert))
        .Times(1);
    EXPECT_CALL(*promos_manager_.get(),
                DeregisterPromo(promos_manager::Promo::PostDefaultAbandonment))
        .Times(1);
    EXPECT_CALL(*promos_manager_.get(),
                DeregisterPromo(promos_manager::Promo::AllTabsDefaultBrowser))
        .Times(1);
    EXPECT_CALL(
        *promos_manager_.get(),
        DeregisterPromo(promos_manager::Promo::MadeForIOSDefaultBrowser))
        .Times(1);
    EXPECT_CALL(*promos_manager_.get(),
                DeregisterPromo(promos_manager::Promo::StaySafeDefaultBrowser))
        .Times(1);
    EXPECT_CALL(
        *promos_manager_.get(),
        DeregisterPromo(promos_manager::Promo::DefaultBrowserRemindMeLater))
        .Times(1);
    EXPECT_CALL(*promos_manager_.get(),
                DeregisterPromo(promos_manager::Promo::DefaultBrowser))
        .Times(1);
    EXPECT_CALL(*promos_manager_.get(),
                DeregisterPromo(promos_manager::Promo::DefaultBrowserOffCycle))
        .Times(1);
  }

  void ClearSharedUserDefaults() {
    NSUserDefaults* sharedDefaults = app_group::GetCommonGroupUserDefaults();
    [sharedDefaults removeObjectForKey:app_group::kChromeLikelyDefaultBrowser];
    [sharedDefaults removeObjectForKey:
                        app_group::kChromeLikelyDefaultBrowserUpdateTimestamp];
  }

  web::WebTaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  raw_ptr<MockPromosManager> promos_manager_ = nullptr;
  raw_ptr<feature_engagement::test::MockTracker> mock_tracker_ = nullptr;
  ProfileState* profile_state_ = nil;
  FakeSceneState* scene_state_ = nil;
  DefaultBrowserPromoSceneAgent* agent_ = nil;
  web::FakeWebState web_state_;
  std::unique_ptr<ReaderModeMetricsHelper> metrics_helper_;
  raw_ptr<web_distiller::DistilledPagePrefs> distilled_page_prefs_ = nullptr;
  static base::Time now_override_;
};

base::Time DefaultBrowserPromoSceneAgentTest::now_override_;

// Tests that DefaultBrowser was registered with the promo manager when user is
// likely not a default browser user.
TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPromoRegistrationLikelyInterestedDefault) {
  // Verify registration for default browser promo.
  VerifyPromoRegistration({promos_manager::Promo::DefaultBrowser});

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

// Tests that no promo was registered to the promo manager when Chrome is likley
// default browser.
TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestChromeLikelyDefaultBrowserNoPromoRegistration) {
  scoped_feature_list_.InitAndEnableFeature(kIOSDefaultBrowserOffCyclePromo);
  LogOpenHTTPURLFromExternalURL();

  // All promos should be deregistered.
  VerifyAllDeregistration();

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

// Tests that the Remind Me Later promo is deregistered when Chrome is likely
// the default browser.
TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestRemindMeLaterPromoDeregisteredWhenChromeLikelyDefault) {
  LogOpenHTTPURLFromExternalURL();

  VerifyPromoDeregistration(
      {promos_manager::Promo::DefaultBrowserRemindMeLater});

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

// Tests that the Remind Me Later promo is left untouched when Chrome is likely
// not the default browser: it is neither deregistered, so the reminder still
// shows, nor registered, since only the user's snooze registers it.
TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestRemindMeLaterPromoKeptWhenChromeLikelyNotDefault) {
  EXPECT_CALL(*promos_manager_.get(), RegisterPromoForSingleDisplay(_))
      .Times(AnyNumber());
  EXPECT_CALL(*promos_manager_.get(),
              RegisterPromoForSingleDisplay(
                  promos_manager::Promo::DefaultBrowserRemindMeLater))
      .Times(0);
  EXPECT_CALL(*promos_manager_.get(), DeregisterPromo(_)).Times(AnyNumber());
  EXPECT_CALL(
      *promos_manager_.get(),
      DeregisterPromo(promos_manager::Promo::DefaultBrowserRemindMeLater))
      .Times(0);

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

// Tests that the Post Restore Default Browser Promo is not registered when the
// user is not in a post restore state.
TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPromoRegistrationPostRestore_UserNotInPostRestoreState) {
  LogOpenHTTPURLFromExternalURL();

  TestingApplicationContext::GetGlobal()->SetLastShutdownClean(true);

  VerifyPromoDeregistration(
      {promos_manager::Promo::PostRestoreDefaultBrowserAlert});

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

// Tests that the Post Restore Default Browser Promo is not registered when
// Chrome was not set as the user's default browser before the iOS restore.
TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPromoRegistrationPostRestore_ChromeNotSetDefaultBrowser) {
  SimulatePostDeviceRestore();
  TestingApplicationContext::GetGlobal()->SetLastShutdownClean(true);

  VerifyPromoDeregistration(
      {promos_manager::Promo::PostRestoreDefaultBrowserAlert});

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
}

// Tests that the Post Restore Default Browser Promo is registered when the
// conditions are met.
TEST_F(DefaultBrowserPromoSceneAgentTest, TestPromoRegistrationPostRestore) {
  SimulatePostDeviceRestore();
  TestingApplicationContext::GetGlobal()->SetLastShutdownClean(true);
  LogOpenHTTPURLFromExternalURL();

  VerifyPromoRegistration(
      {promos_manager::Promo::PostRestoreDefaultBrowserAlert});

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

// Tests that Made for iOS and Stay Safe default browser promos are registered
// with the promo manager when Chrome is likely not the default browser.
TEST_F(DefaultBrowserPromoSceneAgentTest, TestTailoredPromoRegistration) {
  TestingApplicationContext::GetGlobal()->SetLastShutdownClean(true);

  // Expect a call to register the given promos.
  VerifyPromoRegistration({promos_manager::Promo::MadeForIOSDefaultBrowser,
                           promos_manager::Promo::StaySafeDefaultBrowser});

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

// Tests that all individual tailored default browser promos are registered with
// the promo manager when Chrome is likely not the default browser and user is
// signed in.
TEST_F(DefaultBrowserPromoSceneAgentTest, TestTailoredPromoRegistrationSignIn) {
  TestingApplicationContext::GetGlobal()->SetLastShutdownClean(true);
  SignIn();

  // Expect a call to register the All Tabs promo
  VerifyPromoRegistration({promos_manager::Promo::AllTabsDefaultBrowser,
                           promos_manager::Promo::MadeForIOSDefaultBrowser,
                           promos_manager::Promo::StaySafeDefaultBrowser});

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoDisabled_NoTimeSet) {
  scoped_feature_list_.InitAndDisableFeature(kPostDefaultAbandonmentPromo);

  VerifyPromoDeregistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoDisabled_TwoDaysAgo) {
  scoped_feature_list_.InitAndDisableFeature(kPostDefaultAbandonmentPromo);
  NSDate* two_days_ago =
      (base::Time::Now() - base::Days(2) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, two_days_ago);

  VerifyPromoDeregistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoDisabled_UnderSevenDaysAgo) {
  scoped_feature_list_.InitAndDisableFeature(kPostDefaultAbandonmentPromo);
  NSDate* under_seven_days_ago =
      (base::Time::Now() - base::Days(7) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, under_seven_days_ago);

  VerifyPromoDeregistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoDisabled_OverSevenDaysAgo) {
  scoped_feature_list_.InitAndDisableFeature(kPostDefaultAbandonmentPromo);
  NSDate* over_seven_days_ago =
      (base::Time::Now() - base::Days(7) - base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, over_seven_days_ago);

  VerifyPromoDeregistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoDisabled_TwelveDaysAgo) {
  scoped_feature_list_.InitAndDisableFeature(kPostDefaultAbandonmentPromo);
  NSDate* twelve_days_ago =
      (base::Time::Now() - base::Days(12) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, twelve_days_ago);

  VerifyPromoDeregistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoDisabled_FiftyDaysAgo) {
  scoped_feature_list_.InitAndDisableFeature(kPostDefaultAbandonmentPromo);
  NSDate* fifty_days_ago =
      (base::Time::Now() - base::Days(50) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, fifty_days_ago);

  VerifyPromoDeregistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoDefaultParamValues_NeverDefault) {
  scoped_feature_list_.InitAndEnableFeature(kPostDefaultAbandonmentPromo);

  VerifyPromoDeregistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoDefaultParamValues_TwoDaysAgo) {
  scoped_feature_list_.InitAndEnableFeature(kPostDefaultAbandonmentPromo);
  NSDate* two_days_ago =
      (base::Time::Now() - base::Days(2) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, two_days_ago);

  VerifyPromoDeregistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoDefaultParamValues_UnderSevenDaysAgo) {
  scoped_feature_list_.InitAndEnableFeature(kPostDefaultAbandonmentPromo);
  NSDate* under_seven_days_ago =
      (base::Time::Now() - base::Days(7) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, under_seven_days_ago);

  VerifyPromoDeregistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoDefaultParamValues_OverSevenDaysAgo) {
  scoped_feature_list_.InitAndEnableFeature(kPostDefaultAbandonmentPromo);
  NSDate* over_seven_days_ago =
      (base::Time::Now() - base::Days(7) - base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, over_seven_days_ago);

  VerifyPromoRegistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoDefaultParamValues_TwelveDaysAgo) {
  scoped_feature_list_.InitAndEnableFeature(kPostDefaultAbandonmentPromo);
  NSDate* twelve_days_ago =
      (base::Time::Now() - base::Days(12) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, twelve_days_ago);

  VerifyPromoRegistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoDefaultParamValues_FiftyDaysAgo) {
  scoped_feature_list_.InitAndEnableFeature(kPostDefaultAbandonmentPromo);
  NSDate* fifty_days_ago =
      (base::Time::Now() - base::Days(50) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, fifty_days_ago);

  VerifyPromoDeregistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoCustomParamValues_NeverDefault) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      kPostDefaultAbandonmentPromo,
      {
          {kPostDefaultAbandonmentIntervalStart.name, "35"},
          {kPostDefaultAbandonmentIntervalEnd.name, "14"},
      });

  VerifyPromoDeregistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoCustomParamValues_TwoDaysAgo) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      kPostDefaultAbandonmentPromo,
      {
          {kPostDefaultAbandonmentIntervalStart.name, "35"},
          {kPostDefaultAbandonmentIntervalEnd.name, "14"},
      });
  NSDate* two_days_ago =
      (base::Time::Now() - base::Days(2) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, two_days_ago);

  VerifyPromoDeregistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoCustomParamValues_UnderFourteenDaysAgo) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      kPostDefaultAbandonmentPromo,
      {
          {kPostDefaultAbandonmentIntervalStart.name, "35"},
          {kPostDefaultAbandonmentIntervalEnd.name, "14"},
      });
  NSDate* under_fourteen_days_ago =
      (base::Time::Now() - base::Days(14) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, under_fourteen_days_ago);

  VerifyPromoDeregistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoCustomParamValues_OverFourteenDaysAgo) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      kPostDefaultAbandonmentPromo,
      {
          {kPostDefaultAbandonmentIntervalStart.name, "35"},
          {kPostDefaultAbandonmentIntervalEnd.name, "14"},
      });
  NSDate* over_fourteen_days_ago =
      (base::Time::Now() - base::Days(14) - base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, over_fourteen_days_ago);

  VerifyPromoRegistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoCustomParamValues_TwentyFiveDaysAgo) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      kPostDefaultAbandonmentPromo,
      {
          {kPostDefaultAbandonmentIntervalStart.name, "35"},
          {kPostDefaultAbandonmentIntervalEnd.name, "14"},
      });
  NSDate* twenty_five_days_ago =
      (base::Time::Now() - base::Days(25) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, twenty_five_days_ago);

  VerifyPromoRegistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestPostDefaultAbandonmentPromoCustomParamValues_FiftyDaysAgo) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      kPostDefaultAbandonmentPromo,
      {
          {kPostDefaultAbandonmentIntervalStart.name, "35"},
          {kPostDefaultAbandonmentIntervalEnd.name, "14"},
      });
  NSDate* fifty_days_ago =
      (base::Time::Now() - base::Days(50) + base::Minutes(10)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, fifty_days_ago);

  VerifyPromoDeregistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestMultipleCallsNoRegistrationChange) {
  scoped_feature_list_.InitAndEnableFeature(kPostDefaultAbandonmentPromo);

  NSDate* over_seven_days_ago = (base::Time::Now() - base::Days(8)).ToNSDate();
  SetObjectIntoStorageForKey(kLastHTTPURLOpenTime, over_seven_days_ago);

  // First call should register the promo.
  VerifyPromoRegistration({promos_manager::Promo::PostDefaultAbandonment});
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());

  // Second call should not register or deregister the promo, as
  // _foregroundPromoHandled remains YES after the first call, preventing
  // further registration changes.
  EXPECT_CALL(*promos_manager_.get(), RegisterPromoForSingleDisplay(_))
      .Times(0);
  EXPECT_CALL(*promos_manager_.get(), DeregisterPromo(_)).Times(0);
  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestDefaultBrowserOffCyclePromoRegistration) {
  scoped_feature_list_.InitAndEnableFeature(kIOSDefaultBrowserOffCyclePromo);
  if (IsDefaultBrowserOffCyclePromoEnabled()) {
    VerifyPromoRegistration({promos_manager::Promo::DefaultBrowserOffCycle});
    EXPECT_CALL(*promos_manager_.get(),
                DeregisterPromo(promos_manager::Promo::DefaultBrowser))
        .Times(1);
  } else {
    VerifyPromoDeregistration({promos_manager::Promo::DefaultBrowserOffCycle});
  }

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

TEST_F(DefaultBrowserPromoSceneAgentTest,
       TestDefaultBrowserOffCyclePromoDeregistration) {
  scoped_feature_list_.InitAndEnableFeature(kIOSDefaultBrowserOffCyclePromo);
  LogOpenHTTPURLFromExternalURL();

  VerifyAllDeregistration();

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  Mock::VerifyAndClearExpectations(promos_manager_.get());
}

// Test that the default status is correctly set to true with the right
// timestamp.
TEST_F(DefaultBrowserPromoSceneAgentTest, ShareDefaultStatusIsDefault) {
  scoped_feature_list_.InitAndEnableFeature(kShareDefaultBrowserStatus);
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserPromoSceneAgentTest::NowOverride, nullptr, nullptr);
  base::Time now_override = base::Time::FromNSDate([NSDate date]);
  SetNowOverride(now_override);

  LogOpenHTTPURLFromExternalURL();

  scene_state_.activationLevel = SceneActivationLevelBackground;

  NSUserDefaults* sharedDefaults = app_group::GetCommonGroupUserDefaults();
  EXPECT_TRUE(
      [sharedDefaults boolForKey:app_group::kChromeLikelyDefaultBrowser]);
  NSDate* timestamp = [sharedDefaults
      objectForKey:app_group::kChromeLikelyDefaultBrowserUpdateTimestamp];
  EXPECT_TRUE(timestamp);
  EXPECT_EQ(base::Time::FromNSDate(timestamp), now_override);
}

// Test that the default status is correctly set to false with the right
// timestamp.
TEST_F(DefaultBrowserPromoSceneAgentTest, ShareDefaultStatusIsNotDefault) {
  scoped_feature_list_.InitAndEnableFeature(kShareDefaultBrowserStatus);
  base::subtle::ScopedTimeClockOverrides time_override(
      &DefaultBrowserPromoSceneAgentTest::NowOverride, nullptr, nullptr);
  base::Time now_override = base::Time::FromNSDate([NSDate date]);
  SetNowOverride(now_override);

  scene_state_.activationLevel = SceneActivationLevelBackground;

  NSUserDefaults* sharedDefaults = app_group::GetCommonGroupUserDefaults();
  EXPECT_FALSE(
      [sharedDefaults boolForKey:app_group::kChromeLikelyDefaultBrowser]);
  NSDate* timestamp = [sharedDefaults
      objectForKey:app_group::kChromeLikelyDefaultBrowserUpdateTimestamp];
  EXPECT_TRUE(timestamp);
  EXPECT_EQ(base::Time::FromNSDate(timestamp), now_override);
}

namespace {

// Builds an `AnnotatedNumericResult` containing `score` for
// `kIosDefaultBrowserPromoShowLabel`.
segmentation_platform::AnnotatedNumericResult MakePropensityNumericResult(
    float score) {
  segmentation_platform::AnnotatedNumericResult numeric_result(
      segmentation_platform::PredictionStatus::kSucceeded);
  numeric_result.result.mutable_output_config()
      ->mutable_predictor()
      ->mutable_generic_predictor()
      ->add_output_labels(
          segmentation_platform::kIosDefaultBrowserPromoShowLabel);
  numeric_result.result.add_result(score);
  return numeric_result;
}

}  // namespace

// Test fixture for `DefaultBrowserPromoSceneAgent` propensity model flows.
class DefaultBrowserPromoPropensitySceneAgentTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    ClearDefaultBrowserPromoData();
    scoped_feature_list_.InitWithFeatures(
        {segmentation_platform::features::kDefaultBrowserPromoPropensityModel},
        {kIOSDefaultBrowserOffCyclePromo});
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(&std::make_unique<
                       NiceMock<feature_engagement::test::MockTracker>>));
    builder.AddTestingFactory(
        PromosManagerFactory::GetInstance(),
        base::BindOnce(&std::make_unique<NiceMock<MockPromosManager>>));
    if (use_real_segmentation_service_) {
      builder.AddTestingFactory(
          segmentation_platform::SegmentationPlatformServiceFactory::
              GetInstance(),
          segmentation_platform::SegmentationPlatformServiceFactory::
              GetDefaultFactory());
    } else {
      builder.AddTestingFactory(
          segmentation_platform::SegmentationPlatformServiceFactory::
              GetInstance(),
          base::BindOnce(
              &std::make_unique<NiceMock<
                  segmentation_platform::MockSegmentationPlatformService>>));
    }
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));

    promos_manager_ = static_cast<NiceMock<MockPromosManager>*>(
        PromosManagerFactory::GetForProfile(profile_));
    mock_tracker_ =
        static_cast<NiceMock<feature_engagement::test::MockTracker>*>(
            feature_engagement::TrackerFactory::GetForProfile(profile_));
    if (!use_real_segmentation_service_) {
      mock_segmentation_service_ = static_cast<
          NiceMock<segmentation_platform::MockSegmentationPlatformService>*>(
          segmentation_platform::SegmentationPlatformServiceFactory::
              GetForProfile(profile_));
    }

    // Models an already-initialized tracker by default. Cold-start tests
    // override this to capture and run the callback later.
    ON_CALL(*mock_tracker_, AddOnInitializedCallback(_))
        .WillByDefault(
            [](feature_engagement::Tracker::OnInitializedCallback callback) {
              std::move(callback).Run(true);
            });

    profile_state_ = [[ProfileState alloc] initWithAppState:nil];
    SetProfileStateInitStage(profile_state_, ProfileInitStage::kFinal);
    profile_state_.profile = profile_;

    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_];
    scene_state_.profileState = profile_state_;
    scene_state_.UIEnabled = YES;

    agent_ = [[DefaultBrowserPromoSceneAgent alloc] init];
    agent_.promosManager = promos_manager_.get();
    agent_.sceneState = scene_state_;
  }

  void TearDown() override {
    scene_state_.UIEnabled = NO;
    [scene_state_ shutdown];
    scene_state_ = nil;
    profile_state_ = nil;
    agent_ = nil;
    mock_segmentation_service_ = nullptr;
    mock_tracker_ = nullptr;
    promos_manager_ = nullptr;
    profile_ = nullptr;
    ClearDefaultBrowserPromoData();
    PlatformTest::TearDown();
  }

  void SignIn() {
    FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(identity);
    AuthenticationServiceFactory::GetForProfile(profile_)->SignIn(
        identity, signin_metrics::AccessPoint::kStartPage);
  }

  // `scoped_feature_list_` must outlive `task_environment_` so feature
  // overrides remain active until ThreadPool tasks finish.
  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  raw_ptr<MockPromosManager> promos_manager_ = nullptr;
  raw_ptr<feature_engagement::test::MockTracker> mock_tracker_ = nullptr;
  raw_ptr<segmentation_platform::MockSegmentationPlatformService>
      mock_segmentation_service_ = nullptr;
  ProfileState* profile_state_ = nil;
  FakeSceneState* scene_state_ = nil;
  DefaultBrowserPromoSceneAgent* agent_ = nil;
  // Whether to use the real `SegmentationPlatformService` (with its real
  // `DeviceSwitcherResultDispatcher`) instead of a mock.
  bool use_real_segmentation_service_ = false;
};

// Tests that signed-in status is notified to FET before checking promo
// eligibility, `kIsPhone` matches the device form factor, and a null
// `DeviceSwitcherResultDispatcher` does not crash.
TEST_F(DefaultBrowserPromoPropensitySceneAgentTest,
       NotifiesSigninBeforeEligibilityAndPassesFormFactorWithNullDispatcher) {
  ASSERT_EQ(nullptr, segmentation_platform::SegmentationPlatformServiceFactory::
                         GetDispatcherForProfile(profile_));
  SignIn();
  {
    testing::InSequence sequence;
    EXPECT_CALL(*mock_tracker_,
                NotifyEvent(feature_engagement::events::
                                kGenericDefaultBrowserPromoConditionsMet));
    EXPECT_CALL(
        *mock_tracker_,
        WouldTriggerHelpUI(testing::Ref(
            feature_engagement::kIPHiOSPromoGenericDefaultBrowserFeature)))
        .WillOnce(testing::Return(true));
  }

  scoped_refptr<segmentation_platform::InputContext> captured_input_context;
  segmentation_platform::AnnotatedNumericResultCallback numeric_callback;
  EXPECT_CALL(*mock_segmentation_service_,
              GetAnnotatedNumericResult(
                  segmentation_platform::kIosDefaultBrowserPromoKey, _, _, _))
      .WillOnce([&](const std::string&,
                    const segmentation_platform::PredictionOptions&,
                    scoped_refptr<segmentation_platform::InputContext> context,
                    segmentation_platform::AnnotatedNumericResultCallback cb) {
        captured_input_context = std::move(context);
        numeric_callback = std::move(cb);
      });

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  ASSERT_TRUE(captured_input_context);
  ASSERT_TRUE(numeric_callback);

  const float expected_is_phone =
      ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE ? 1.0f : 0.0f;
  EXPECT_EQ(segmentation_platform::processing::ProcessedValue::FromFloat(
                expected_is_phone),
            captured_input_context->metadata_args.at(
                segmentation_platform::kIsPhone));
  EXPECT_EQ(segmentation_platform::processing::ProcessedValue::FromFloat(0.0f),
            captured_input_context->metadata_args.at(
                segmentation_platform::kSegmentationAndroidPhone));

  EXPECT_CALL(
      *mock_tracker_,
      WouldTriggerHelpUI(testing::Ref(
          feature_engagement::kIPHiOSPromoGenericDefaultBrowserFeature)))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*promos_manager_, RegisterPromoForSingleDisplay(
                                    promos_manager::Promo::DefaultBrowser));
  std::move(numeric_callback).Run(MakePropensityNumericResult(0.8f));
}

// Tests that `Promo::DefaultBrowser` is deregistered when Chrome is likely the
// default browser even when both the propensity model and off-cycle promo
// features are enabled.
TEST_F(DefaultBrowserPromoPropensitySceneAgentTest,
       DeregistersGenericPromoWhenLikelyDefaultAndOffCycleEnabled) {
  // The fixture disables the off-cycle promo; re-enable it for this test.
  base::test::ScopedFeatureList off_cycle_feature;
  off_cycle_feature.InitAndEnableFeature(kIOSDefaultBrowserOffCyclePromo);
  LogOpenHTTPURLFromExternalURL();

  EXPECT_CALL(*promos_manager_, RegisterPromoForSingleDisplay(_)).Times(0);
  EXPECT_CALL(*promos_manager_, DeregisterPromo(_)).Times(AnyNumber());
  EXPECT_CALL(*promos_manager_,
              DeregisterPromo(promos_manager::Promo::DefaultBrowser))
      .Times(1);
  EXPECT_CALL(*promos_manager_,
              DeregisterPromo(promos_manager::Promo::DefaultBrowserOffCycle))
      .Times(1);

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
}

// Tests that propensity evaluation waits for `AddOnInitializedCallback` on cold
// start instead of prematurely deregistering the generic promo before FET is
// initialized.
TEST_F(DefaultBrowserPromoPropensitySceneAgentTest,
       WaitsForTrackerInitializationOnColdStart) {
  feature_engagement::Tracker::OnInitializedCallback init_callback;
  EXPECT_CALL(*mock_tracker_, AddOnInitializedCallback(_))
      .WillOnce([&](feature_engagement::Tracker::OnInitializedCallback cb) {
        init_callback = std::move(cb);
      });
  EXPECT_CALL(
      *mock_tracker_,
      WouldTriggerHelpUI(testing::Ref(
          feature_engagement::kIPHiOSPromoGenericDefaultBrowserFeature)))
      .Times(0);
  EXPECT_CALL(*promos_manager_, DeregisterPromo(_)).Times(AnyNumber());
  EXPECT_CALL(*promos_manager_,
              DeregisterPromo(promos_manager::Promo::DefaultBrowser))
      .Times(0);

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  ASSERT_TRUE(init_callback);
  Mock::VerifyAndClearExpectations(mock_tracker_);
  Mock::VerifyAndClearExpectations(promos_manager_);

  EXPECT_CALL(
      *mock_tracker_,
      WouldTriggerHelpUI(testing::Ref(
          feature_engagement::kIPHiOSPromoGenericDefaultBrowserFeature)))
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(*mock_segmentation_service_,
              GetAnnotatedNumericResult(
                  segmentation_platform::kIosDefaultBrowserPromoKey, _, _, _))
      .WillOnce([](const std::string&,
                   const segmentation_platform::PredictionOptions&,
                   scoped_refptr<segmentation_platform::InputContext>,
                   segmentation_platform::AnnotatedNumericResultCallback cb) {
        std::move(cb).Run(MakePropensityNumericResult(0.8f));
      });
  EXPECT_CALL(*promos_manager_, RegisterPromoForSingleDisplay(
                                    promos_manager::Promo::DefaultBrowser));

  std::move(init_callback).Run(true);
}

// Tests that a failed FET cold-start initialization (`initialized == false`)
// deregisters `Promo::DefaultBrowser` without querying segmentation.
TEST_F(DefaultBrowserPromoPropensitySceneAgentTest,
       DeregistersGenericPromoWhenTrackerInitializationFails) {
  feature_engagement::Tracker::OnInitializedCallback init_callback;
  EXPECT_CALL(*mock_tracker_, AddOnInitializedCallback(_))
      .WillOnce([&](feature_engagement::Tracker::OnInitializedCallback cb) {
        init_callback = std::move(cb);
      });

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  ASSERT_TRUE(init_callback);
  Mock::VerifyAndClearExpectations(promos_manager_);

  EXPECT_CALL(*mock_segmentation_service_,
              GetAnnotatedNumericResult(_, _, _, _))
      .Times(0);
  EXPECT_CALL(*promos_manager_,
              DeregisterPromo(promos_manager::Promo::DefaultBrowser))
      .Times(1);
  std::move(init_callback).Run(false);
}

// Tests that disabling scene UI clears `promosManager` so in-flight async
// segmentation and tracker-initialization callbacks become safe no-ops.
TEST_F(DefaultBrowserPromoPropensitySceneAgentTest,
       SceneStateDidDisableUIClearsPromosManagerBeforeAsyncCallback) {
  ON_CALL(*mock_tracker_,
          WouldTriggerHelpUI(testing::Ref(
              feature_engagement::kIPHiOSPromoGenericDefaultBrowserFeature)))
      .WillByDefault(testing::Return(true));

  segmentation_platform::AnnotatedNumericResultCallback numeric_callback;
  EXPECT_CALL(*mock_segmentation_service_,
              GetAnnotatedNumericResult(
                  segmentation_platform::kIosDefaultBrowserPromoKey, _, _, _))
      .WillOnce([&](const std::string&,
                    const segmentation_platform::PredictionOptions&,
                    scoped_refptr<segmentation_platform::InputContext>,
                    segmentation_platform::AnnotatedNumericResultCallback cb) {
        numeric_callback = std::move(cb);
      });

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  ASSERT_TRUE(numeric_callback);
  Mock::VerifyAndClearExpectations(promos_manager_);

  scene_state_.UIEnabled = NO;
  EXPECT_EQ(nullptr, agent_.promosManager);

  EXPECT_CALL(*promos_manager_, RegisterPromoForSingleDisplay(_)).Times(0);
  EXPECT_CALL(*promos_manager_, DeregisterPromo(_)).Times(0);
  std::move(numeric_callback).Run(MakePropensityNumericResult(0.8f));
}

// Tests that disabling scene UI while `AddOnInitializedCallback` is pending
// makes the tracker-initialized callback a no-op.
TEST_F(DefaultBrowserPromoPropensitySceneAgentTest,
       SceneStateDidDisableUIBeforeTrackerInitCallback) {
  feature_engagement::Tracker::OnInitializedCallback init_callback;
  EXPECT_CALL(*mock_tracker_, AddOnInitializedCallback(_))
      .WillOnce([&](feature_engagement::Tracker::OnInitializedCallback cb) {
        init_callback = std::move(cb);
      });

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
  ASSERT_TRUE(init_callback);
  Mock::VerifyAndClearExpectations(promos_manager_);

  scene_state_.UIEnabled = NO;
  EXPECT_EQ(nullptr, agent_.promosManager);

  EXPECT_CALL(*mock_segmentation_service_,
              GetAnnotatedNumericResult(_, _, _, _))
      .Times(0);
  EXPECT_CALL(*promos_manager_, RegisterPromoForSingleDisplay(_)).Times(0);
  EXPECT_CALL(*promos_manager_, DeregisterPromo(_)).Times(0);
  std::move(init_callback).Run(true);
}

// Test fixture using the real `SegmentationPlatformService`, so that
// `DeviceSwitcherResultDispatcher` reads its cached result from prefs.
class DefaultBrowserPromoRealSegmentationSceneAgentTest
    : public DefaultBrowserPromoPropensitySceneAgentTest {
 protected:
  DefaultBrowserPromoRealSegmentationSceneAgentTest() {
    use_real_segmentation_service_ = true;
  }
};

// Tests that a cached device switcher result with an empty label list does not
// read out of bounds when building the propensity model inputs.
TEST_F(DefaultBrowserPromoRealSegmentationSceneAgentTest,
       HandlesEmptyDeviceSwitcherLabelsWithoutCrash) {
  // Mirrors the pref format read by
  // `DeviceSwitcherResultDispatcher::ReadResultFromPref()`.
  base::DictValue result;
  result.Set("labels", base::ListValue());
  base::DictValue pref_value;
  pref_value.Set("result", std::move(result));
  profile_->GetPrefs()->SetDict("segmentation_platform.device_switcher_util",
                                std::move(pref_value));

  // Guards against the pref format drifting, which would silently stop
  // exercising the empty-labels path.
  segmentation_platform::DeviceSwitcherResultDispatcher* dispatcher =
      segmentation_platform::SegmentationPlatformServiceFactory::
          GetDispatcherForProfile(profile_);
  ASSERT_TRUE(dispatcher);
  segmentation_platform::ClassificationResult cached_result =
      dispatcher->GetCachedClassificationResult();
  ASSERT_EQ(segmentation_platform::PredictionStatus::kSucceeded,
            cached_result.status);
  ASSERT_TRUE(cached_result.ordered_labels.empty());

  // Passing eligibility makes the agent build the propensity model inputs.
  EXPECT_CALL(
      *mock_tracker_,
      WouldTriggerHelpUI(testing::Ref(
          feature_engagement::kIPHiOSPromoGenericDefaultBrowserFeature)))
      .Times(testing::AtLeast(1))
      .WillRepeatedly(testing::Return(true));

  scene_state_.activationLevel = SceneActivationLevelForegroundActive;
}
