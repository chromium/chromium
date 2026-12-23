// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/default_browser/coordinator/default_browser_screen_coordinator.h"

#import <optional>
#import <string>
#import <utility>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/metrics/field_trial.h"
#import "base/metrics/field_trial_params.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/run_until.h"
#import "base/test/scoped_command_line.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/prefs/pref_service.h"
#import "components/segmentation_platform/embedder/default_model/device_switcher_model.h"
#import "components/segmentation_platform/public/features.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/sync/test/test_sync_service.h"
#import "components/web_resource/web_resource_pref_names.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/first_run/default_browser/coordinator/default_browser_screen_mediator.h"
#import "ios/chrome/browser/first_run/default_browser/ui/default_browser_android_switcher_screen_view_controller.h"
#import "ios/chrome/browser/first_run/default_browser/ui/default_browser_animated_screen_view_controller.h"
#import "ios/chrome/browser/first_run/default_browser/ui/default_browser_screen_view_controller.h"
#import "ios/chrome/browser/first_run/model/first_run_metrics.h"
#import "ios/chrome/browser/first_run/public/features.h"
#import "ios/chrome/browser/first_run/public/first_run_constants.h"
#import "ios/chrome/browser/first_run/public/first_run_screen_delegate.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/segmentation_platform/model/segmentation_platform_service_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/providers/switcher_info/test_switcher_info.h"
#import "ios/public/provider/chrome/browser/switcher_info/switcher_info_api.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util.h"

// Test implementation of `FirstRunScreenDelegate`.
@interface DefaultBrowserFirstRunScreenTestDelegate
    : NSObject <FirstRunScreenDelegate>
@property(nonatomic, weak) ChromeCoordinator* stoppedCoordinator;
@end

@implementation DefaultBrowserFirstRunScreenTestDelegate

- (void)firstRunScreenCoordinatorWantsToBeStopped:
    (ChromeCoordinator*)coordinator {
  self.stoppedCoordinator = coordinator;
}

@end

// Test implementation of `DefaultBrowserScreenMediatorDelegate`.
@interface FakeDefaultBrowserScreenMediatorDelegate
    : NSObject <DefaultBrowserScreenMediatorDelegate>
@property(nonatomic, assign) BOOL evaluationFinished;
@property(nonatomic, assign) BOOL showAndroidSwitcherPromo;
@end

@implementation FakeDefaultBrowserScreenMediatorDelegate

- (void)defaultBrowserScreenMediator:(DefaultBrowserScreenMediator*)mediator
    didFinishEvaluationWithAndroidSwitcherPromo:(BOOL)showAndroidSwitcherPromo {
  self.evaluationFinished = YES;
  self.showAndroidSwitcherPromo = showAndroidSwitcherPromo;
}

@end

namespace {

ProfileIOS& SetupProfileForSegmentationPlatformService(
    std::optional<std::vector<std::string>> labels,
    ProfileIOS& profile) {
  if (labels.has_value()) {
    base::ListValue labels_list;
    for (const std::string& label : *labels) {
      labels_list.Append(label);
    }
    profile.GetPrefs()->SetDict(
        "segmentation_platform.device_switcher_util",
        base::DictValue().Set(
            "result", base::DictValue().Set("labels", std::move(labels_list))));
  }
  return profile;
}

// Unit tests for `DefaultBrowserScreenCoordinator`.
class DefaultBrowserScreenCoordinatorTest : public PlatformTest {
 protected:
  void TearDown() override {
    [coordinator_ stop];
    coordinator_ = nil;
    delegate_ = nil;
    navigation_controller_ = nil;
    browser_.reset();
    profile_ = nullptr;
    ios::provider::test::ResetSwitcherInfoState();
    PlatformTest::TearDown();
  }

  // Adds `identity` to the device without signing in to Chrome.
  void AddIdentityOnDevice(
      id<SystemIdentity> identity = [FakeSystemIdentity fakeIdentity1]) {
    if (!profile_) {
      ConfigureSegmentationLabels();
    }
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(identity);
  }

  // Signs in with a fake identity.
  void SignIn() {
    FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
    AddIdentityOnDevice(identity);
    AuthenticationServiceFactory::GetForProfile(profile_)->SignIn(
        identity, signin_metrics::AccessPoint::kStartPage);
  }

  // Returns the parameter string corresponding to `variation`.
  const char* VariationParamValue(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType
          variation) {
    switch (variation) {
      case first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kDisabled:
        return first_run::kAndroidSwitcherDefaultBrowserPromoInFREParamDisabled;
      case first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSegmentationSignal:
        return first_run::
            kAndroidSwitcherDefaultBrowserPromoInFREParamSegmentationSignal;
      case first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSwitcherInfoSignal:
        return first_run::
            kAndroidSwitcherDefaultBrowserPromoInFREParamSwitcherInfoSignal;
    }
  }

  // Returns the parameter string corresponding to `arm`.
  const char* ArmParamValue(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREArm arm) {
    switch (arm) {
      case first_run::AndroidSwitcherDefaultBrowserPromoInFREArm::
          kGoogleEcosystem:
        return first_run::
            kAndroidSwitcherDefaultBrowserPromoInFREArmGoogleEcosystem;
      case first_run::AndroidSwitcherDefaultBrowserPromoInFREArm::kHybrid:
        return first_run::kAndroidSwitcherDefaultBrowserPromoInFREArmHybrid;
    }
  }

  // Enables `variation` (and optional `arm`) of
  // `kAndroidSwitcherDefaultBrowserPromoInFRE` and disables the animated promo.
  void EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType variation,
      std::optional<first_run::AndroidSwitcherDefaultBrowserPromoInFREArm> arm =
          std::nullopt) {
    base::FieldTrialParams params = {
        {first_run::kAndroidSwitcherDefaultBrowserPromoInFREParam,
         VariationParamValue(variation)}};
    if (arm.has_value()) {
      params[first_run::kAndroidSwitcherDefaultBrowserPromoInFREArmParam] =
          ArmParamValue(*arm);
    }
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{first_run::kAndroidSwitcherDefaultBrowserPromoInFRE, params}},
        /*disabled_features=*/{first_run::kAnimatedDefaultBrowserPromoInFRE});
  }

  // Initializes `profile_` and `coordinator_` with cached segmentation
  // `labels`.
  void ConfigureSegmentationLabels(
      std::optional<std::vector<std::string>> labels = std::nullopt) {
    [coordinator_ stop];
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<
                testing::NiceMock<feature_engagement::test::MockTracker>>));
    builder.AddTestingFactory(
        segmentation_platform::SegmentationPlatformServiceFactory::
            GetInstance(),
        base::BindOnce(&SetupProfileForSegmentationPlatformService,
                       std::move(labels))
            .Then(segmentation_platform::SegmentationPlatformServiceFactory::
                      GetDefaultFactory()));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    browser_ = std::make_unique<TestBrowser>(profile_);
    navigation_controller_ = [[UINavigationController alloc] init];
    delegate_ = [[DefaultBrowserFirstRunScreenTestDelegate alloc] init];
    coordinator_ = [[DefaultBrowserScreenCoordinator alloc]
        initWithBaseNavigationController:navigation_controller_
                                 browser:browser_.get()
                                firstRun:YES
                                delegate:delegate_];
  }

  // Verifies that the top view controller is an Android Switcher promo
  // configured with `expected_title` and the switcher subtitle.
  void ExpectAndroidSwitcherCopy(NSString* expected_title) {
    UIViewController* presented_view_controller =
        navigation_controller_.topViewController;
    ASSERT_TRUE([presented_view_controller
        isMemberOfClass:[DefaultBrowserAndroidSwitcherScreenViewController
                            class]]);
    DefaultBrowserAndroidSwitcherScreenViewController*
        switcher_view_controller = base::apple::ObjCCastStrict<
            DefaultBrowserAndroidSwitcherScreenViewController>(
            presented_view_controller);
    [switcher_view_controller loadViewIfNeeded];
    EXPECT_NSEQ(
        switcher_view_controller.view.accessibilityIdentifier,
        first_run::
            kFirstRunDefaultBrowserAndroidSwitcherScreenAccessibilityIdentifier);
    EXPECT_NSEQ(switcher_view_controller.titleText, expected_title);
    EXPECT_NSEQ(
        switcher_view_controller.subtitleText,
        l10n_util::GetNSString(
            IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SWITCHER_SUBTITLE));
  }

  // Verifies that the top view controller is an Android Switcher promo
  // configured with the Google Ecosystem copy.
  void ExpectGoogleEcosystemCopy() {
    const bool uses_tablet =
        ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET;
    ExpectAndroidSwitcherCopy(l10n_util::GetNSString(
        uses_tablet
            ? IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SWITCHER_GOOGLE_ECOSYSTEM_TITLE_IPAD
            : IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SWITCHER_GOOGLE_ECOSYSTEM_TITLE));
  }

  // Taps the primary button and verifies that it opens the iOS settings page at
  // `url_string` and finishes the screen.
  void ExpectPrimaryActionOpensSettings(NSString* url_string) {
    ConfigureSegmentationLabels();
    [coordinator_ start];
    id mock_application = OCMPartialMock([UIApplication sharedApplication]);
    OCMExpect([mock_application openURL:[NSURL URLWithString:url_string]
                                options:{}
                      completionHandler:nil]);
    // Keeps an unexpected URL from reaching the real application, which would
    // leave the test app.
    OCMStub([mock_application openURL:[OCMArg any]
                              options:[OCMArg any]
                    completionHandler:[OCMArg any]]);

    [coordinator_ didTapPrimaryActionButton];

    EXPECT_OCMOCK_VERIFY(mock_application);
    [mock_application stopMocking];
    EXPECT_EQ(delegate_.stoppedCoordinator, coordinator_);
  }

  // Verifies the recorded segmentation result and latency histograms.
  void ExpectSignalMetrics(
      first_run::DefaultBrowserPromoSegmentationResult expected_result,
      bool is_success) {
    histogram_tester_.ExpectUniqueSample(
        first_run::kDefaultBrowserPromoSegmentationResultHistogram,
        expected_result, 1);
    histogram_tester_.ExpectTotalCount(
        first_run::kDefaultBrowserPromoSegmentationLatencySuccessHistogram,
        is_success ? 1 : 0);
    histogram_tester_.ExpectTotalCount(
        first_run::kDefaultBrowserPromoSegmentationLatencyFailureHistogram,
        is_success ? 0 : 1);
  }

  web::WebTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  base::test::ScopedFeatureList scoped_feature_list_;
  base::HistogramTester histogram_tester_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  std::unique_ptr<TestBrowser> browser_;
  UINavigationController* navigation_controller_;
  DefaultBrowserFirstRunScreenTestDelegate* delegate_;
  DefaultBrowserScreenCoordinator* coordinator_;
};

// Tests that the standard static Default Browser promo is presented when the
// Android Switcher flag is disabled, even if the user is signed in.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsStandardPromoWhenFlagDisabled) {
  scoped_feature_list_.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{
          first_run::kAnimatedDefaultBrowserPromoInFRE,
          first_run::kAndroidSwitcherDefaultBrowserPromoInFRE});
  SignIn();
  ASSERT_FALSE(
      WasDefaultBrowserFREPromoShownRecently(kDefaultBrowserFREPromoWindow));

  [coordinator_ start];

  EXPECT_TRUE(
      WasDefaultBrowserFREPromoShownRecently(kDefaultBrowserFREPromoWindow));
  UIViewController* presented_view_controller =
      navigation_controller_.topViewController;
  EXPECT_TRUE([presented_view_controller
      isMemberOfClass:[DefaultBrowserScreenViewController class]]);
  histogram_tester_.ExpectTotalCount(
      first_run::kDefaultBrowserPromoSegmentationResultHistogram, 0);
}

// Tests that the standard static Default Browser promo is presented without
// activating the Finch trial when the Android Switcher flag is enabled in a
// study but there are no on-device accounts in the consumer profile.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsStandardPromoWhenNoIdentitiesOnDevice) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSegmentationSignal);
  ConfigureSegmentationLabels(std::vector<std::string>{
      segmentation_platform::DeviceSwitcherModel::kAndroidPhoneLabel});

  [coordinator_ start];

  UIViewController* presented_view_controller =
      navigation_controller_.topViewController;
  EXPECT_TRUE([presented_view_controller
      isMemberOfClass:[DefaultBrowserScreenViewController class]]);
  histogram_tester_.ExpectTotalCount(
      first_run::kDefaultBrowserPromoSegmentationResultHistogram, 0);
  base::FieldTrial* trial = base::FeatureList::GetFieldTrial(
      first_run::kAndroidSwitcherDefaultBrowserPromoInFRE);
  ASSERT_TRUE(trial);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

// Tests that when an on-device consumer account is present while signed out of
// Chrome and the segmentation signal variation is enabled, the Finch trial is
// activated and the standard static Default Browser promo is immediately
// presented without waiting for segmentation classification.
TEST_F(
    DefaultBrowserScreenCoordinatorTest,
    PresentsStandardPromoWhenSignedOutWithOnDeviceConsumerAccountInSegmentation) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSegmentationSignal);
  ConfigureSegmentationLabels();
  AddIdentityOnDevice();

  [coordinator_ start];

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserScreenViewController class]]);
  histogram_tester_.ExpectTotalCount(
      first_run::kDefaultBrowserPromoSegmentationResultHistogram, 0);
  base::FieldTrial* trial = base::FeatureList::GetFieldTrial(
      first_run::kAndroidSwitcherDefaultBrowserPromoInFRE);
  ASSERT_TRUE(trial);
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

// Tests that when the segmentation signal variation is enabled and the user is
// classified as an Android switcher, the Android Switcher promo is presented
// and `kAndroidSwitcher` with success latency is recorded.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsAndroidSwitcherPromoWhenSegmentedAsAndroidSwitcher) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSegmentationSignal);
  ConfigureSegmentationLabels(std::vector<std::string>{
      segmentation_platform::DeviceSwitcherModel::kAndroidPhoneLabel});
  SignIn();

  [coordinator_ start];

  ExpectGoogleEcosystemCopy();
  ExpectSignalMetrics(
      first_run::DefaultBrowserPromoSegmentationResult::kAndroidSwitcher,
      /*is_success=*/true);
}

// Tests that explicitly selecting the Google Ecosystem arm parameter configures
// the Google Ecosystem title and switcher subtitle.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsGoogleEcosystemArmCopyWhenSelected) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSegmentationSignal,
      first_run::AndroidSwitcherDefaultBrowserPromoInFREArm::kGoogleEcosystem);
  ConfigureSegmentationLabels(std::vector<std::string>{
      segmentation_platform::DeviceSwitcherModel::kAndroidPhoneLabel});
  SignIn();

  [coordinator_ start];

  EXPECT_EQ(
      first_run::GetAndroidSwitcherDefaultBrowserPromoInFREArm(),
      first_run::AndroidSwitcherDefaultBrowserPromoInFREArm::kGoogleEcosystem);
  ExpectGoogleEcosystemCopy();
}

// Tests that explicitly selecting the Hybrid arm parameter configures the
// Hybrid title and switcher subtitle.
TEST_F(DefaultBrowserScreenCoordinatorTest, PresentsHybridArmCopyWhenSelected) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSegmentationSignal,
      first_run::AndroidSwitcherDefaultBrowserPromoInFREArm::kHybrid);
  ConfigureSegmentationLabels(std::vector<std::string>{
      segmentation_platform::DeviceSwitcherModel::kAndroidPhoneLabel});
  SignIn();

  [coordinator_ start];

  EXPECT_EQ(first_run::GetAndroidSwitcherDefaultBrowserPromoInFREArm(),
            first_run::AndroidSwitcherDefaultBrowserPromoInFREArm::kHybrid);
  ExpectAndroidSwitcherCopy(l10n_util::GetNSString(
      IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SWITCHER_HYBRID_TITLE));
}

// Tests that enabling `kAndroidSwitcherDefaultBrowserPromoInFRE` without
// explicit feature parameters defaults to the segmentation signal variation.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsAndroidSwitcherPromoWhenEnabledWithoutParams) {
  scoped_feature_list_.InitWithFeatures(
      /*enabled_features=*/{first_run::
                                kAndroidSwitcherDefaultBrowserPromoInFRE},
      /*disabled_features=*/{first_run::kAnimatedDefaultBrowserPromoInFRE});
  ConfigureSegmentationLabels(std::vector<std::string>{
      segmentation_platform::DeviceSwitcherModel::kAndroidPhoneLabel});
  SignIn();

  [coordinator_ start];

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserAndroidSwitcherScreenViewController
                          class]]);
  ExpectSignalMetrics(
      first_run::DefaultBrowserPromoSegmentationResult::kAndroidSwitcher,
      /*is_success=*/true);
}

// Tests that when the user has both Android phone and iOS phone Chrome labels,
// the standard promo is presented and `kNotAndroidSwitcher` is recorded.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsStandardPromoWhenIosPhoneLabelPresent) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSegmentationSignal);
  ConfigureSegmentationLabels(std::vector<std::string>{
      segmentation_platform::DeviceSwitcherModel::kAndroidPhoneLabel,
      segmentation_platform::DeviceSwitcherModel::kIosPhoneChromeLabel});
  SignIn();

  [coordinator_ start];

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserScreenViewController class]]);
  ExpectSignalMetrics(
      first_run::DefaultBrowserPromoSegmentationResult::kNotAndroidSwitcher,
      /*is_success=*/true);
}

// Tests that when the segmentation request times out after 1 second, the
// standard promo is presented and `kNotReady` with failure latency is recorded.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsStandardPromoWhenSegmentationTimesOut) {
  scoped_feature_list_.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{first_run::kAndroidSwitcherDefaultBrowserPromoInFRE,
        {{first_run::kAndroidSwitcherDefaultBrowserPromoInFREParam,
          first_run::
              kAndroidSwitcherDefaultBrowserPromoInFREParamSegmentationSignal}}}},
      /*disabled_features=*/{
          first_run::kAnimatedDefaultBrowserPromoInFRE,
          segmentation_platform::features::kSegmentationPlatformDeviceSwitcher,
          segmentation_platform::features::kSegmentationPlatformUmaFromSqlDb});
  ConfigureSegmentationLabels();
  SignIn();

  [coordinator_ start];
  task_environment_.FastForwardBy(base::Seconds(1));

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserScreenViewController class]]);
  ExpectSignalMetrics(
      first_run::DefaultBrowserPromoSegmentationResult::kNotReady,
      /*is_success=*/false);
}

// Tests that when Sync is disabled by enterprise policy, the standard promo is
// presented synchronously without waiting for the segmentation timeout or
// recording segmentation metrics.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsStandardPromoImmediatelyWhenSyncDisabledByPolicy) {
  scoped_feature_list_.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{first_run::kAndroidSwitcherDefaultBrowserPromoInFRE,
        {{first_run::kAndroidSwitcherDefaultBrowserPromoInFREParam,
          first_run::
              kAndroidSwitcherDefaultBrowserPromoInFREParamSegmentationSignal}}}},
      /*disabled_features=*/{
          first_run::kAnimatedDefaultBrowserPromoInFRE,
          segmentation_platform::features::kSegmentationPlatformDeviceSwitcher,
          segmentation_platform::features::kSegmentationPlatformUmaFromSqlDb});
  ConfigureSegmentationLabels();
  SignIn();
  static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_))
      ->SetAllowedByEnterprisePolicy(false);

  [coordinator_ start];

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserScreenViewController class]]);
  histogram_tester_.ExpectTotalCount(
      first_run::kDefaultBrowserPromoSegmentationResultHistogram, 0);
}

// Tests that when Sync is paused due to a persistent auth error, the standard
// promo is presented synchronously without waiting for the segmentation timeout
// or recording segmentation metrics.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsStandardPromoImmediatelyWhenSyncPaused) {
  scoped_feature_list_.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{first_run::kAndroidSwitcherDefaultBrowserPromoInFRE,
        {{first_run::kAndroidSwitcherDefaultBrowserPromoInFREParam,
          first_run::
              kAndroidSwitcherDefaultBrowserPromoInFREParamSegmentationSignal}}}},
      /*disabled_features=*/{
          first_run::kAnimatedDefaultBrowserPromoInFRE,
          segmentation_platform::features::kSegmentationPlatformDeviceSwitcher,
          segmentation_platform::features::kSegmentationPlatformUmaFromSqlDb});
  ConfigureSegmentationLabels();
  SignIn();
  static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_))
      ->SetPersistentAuthError();

  [coordinator_ start];

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserScreenViewController class]]);
  histogram_tester_.ExpectTotalCount(
      first_run::kDefaultBrowserPromoSegmentationResultHistogram, 0);
}

// Tests that when `SyncService` is unavailable (e.g., `--disable-sync`), the
// mediator completes synchronously with the standard promo without waiting for
// the segmentation timeout or recording segmentation metrics.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsStandardPromoImmediatelyWhenSyncServiceUnavailable) {
  scoped_feature_list_.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{first_run::kAndroidSwitcherDefaultBrowserPromoInFRE,
        {{first_run::kAndroidSwitcherDefaultBrowserPromoInFREParam,
          first_run::
              kAndroidSwitcherDefaultBrowserPromoInFREParamSegmentationSignal}}}},
      /*disabled_features=*/{
          first_run::kAnimatedDefaultBrowserPromoInFRE,
          segmentation_platform::features::kSegmentationPlatformDeviceSwitcher,
          segmentation_platform::features::kSegmentationPlatformUmaFromSqlDb});
  ConfigureSegmentationLabels();
  SignIn();

  // `AuthenticationService` DCHECKs a non-null `SyncService`, so construct the
  // mediator directly to exercise its null `syncService` guard.
  DefaultBrowserScreenMediator* mediator = [[DefaultBrowserScreenMediator alloc]
       initWithAuthenticationService:AuthenticationServiceFactory::
                                         GetForProfile(profile_)
               accountManagerService:ChromeAccountManagerServiceFactory::
                                         GetForProfile(profile_)
                         syncService:nullptr
      deviceSwitcherResultDispatcher:segmentation_platform::
                                         SegmentationPlatformServiceFactory::
                                             GetDispatcherForProfile(profile_)
                  templateURLService:ios::TemplateURLServiceFactory::
                                         GetForProfile(profile_)
                            firstRun:YES];
  FakeDefaultBrowserScreenMediatorDelegate* mediator_delegate =
      [[FakeDefaultBrowserScreenMediatorDelegate alloc] init];
  mediator.delegate = mediator_delegate;

  [mediator startPromoEvaluation];

  EXPECT_TRUE(mediator_delegate.evaluationFinished);
  EXPECT_FALSE(mediator_delegate.showAndroidSwitcherPromo);
  histogram_tester_.ExpectTotalCount(
      first_run::kDefaultBrowserPromoSegmentationResultHistogram, 0);

  mediator.delegate = nil;
  [mediator disconnect];
}

// Tests that when Sync transport is still initializing (as immediately after
// FRE sign-in), segmentation evaluation still runs instead of short-circuiting.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       EvaluatesSegmentationWhenSyncTransportIsInitializing) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSegmentationSignal);
  ConfigureSegmentationLabels(std::vector<std::string>{
      segmentation_platform::DeviceSwitcherModel::kAndroidPhoneLabel});
  SignIn();
  static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_))
      ->SetMaxTransportState(syncer::SyncService::TransportState::INITIALIZING);

  [coordinator_ start];

  ExpectGoogleEcosystemCopy();
  ExpectSignalMetrics(
      first_run::DefaultBrowserPromoSegmentationResult::kAndroidSwitcher,
      /*is_success=*/true);
}

// Tests that when `kNotSyncedLabel` is present in the segmentation result, the
// standard promo is presented and `kNotReady` is recorded.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsStandardPromoWhenNotSyncedLabelPresent) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSegmentationSignal);
  ConfigureSegmentationLabels(std::vector<std::string>{
      segmentation_platform::DeviceSwitcherModel::kNotSyncedLabel});
  SignIn();

  [coordinator_ start];

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserScreenViewController class]]);
  ExpectSignalMetrics(
      first_run::DefaultBrowserPromoSegmentationResult::kNotReady,
      /*is_success=*/false);
}

// Tests that when the segmentation result has empty labels, the standard promo
// is presented and `kFailed` is recorded.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsStandardPromoWhenSegmentationLabelsEmpty) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSegmentationSignal);
  ConfigureSegmentationLabels(std::vector<std::string>{});
  SignIn();

  [coordinator_ start];

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserScreenViewController class]]);
  ExpectSignalMetrics(first_run::DefaultBrowserPromoSegmentationResult::kFailed,
                      /*is_success=*/false);
}

// Tests that when the forced device switcher flag is set to `AndroidPhone`, the
// Android Switcher promo is presented and `kAndroidSwitcher` with success
// latency is recorded.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsAndroidSwitcherPromoWhenForcedDeviceSwitcherFlagSet) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSegmentationSignal);
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      "force-device-switcher-experience",
      segmentation_platform::DeviceSwitcherModel::kAndroidPhoneLabel);
  SignIn();

  [coordinator_ start];

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserAndroidSwitcherScreenViewController
                          class]]);
  ExpectSignalMetrics(
      first_run::DefaultBrowserPromoSegmentationResult::kAndroidSwitcher,
      /*is_success=*/true);
}

// Tests that when the forced device switcher flag is set to a non-Android
// segment, the standard promo is presented and `kNotAndroidSwitcher` with
// success latency is recorded.
TEST_F(
    DefaultBrowserScreenCoordinatorTest,
    PresentsStandardPromoWhenForcedDeviceSwitcherFlagSetToNonAndroidSegment) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSegmentationSignal);
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      "force-device-switcher-experience",
      segmentation_platform::DeviceSwitcherModel::kDesktopLabel);
  SignIn();

  [coordinator_ start];

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserScreenViewController class]]);
  ExpectSignalMetrics(
      first_run::DefaultBrowserPromoSegmentationResult::kNotAndroidSwitcher,
      /*is_success=*/true);
}

// Tests that the animated Default Browser promo takes precedence when both the
// animated and Android Switcher promo flags are enabled.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsAnimatedPromoWhenBothFlagsEnabled) {
  scoped_feature_list_.InitWithFeatures(
      {first_run::kAnimatedDefaultBrowserPromoInFRE,
       first_run::kAndroidSwitcherDefaultBrowserPromoInFRE},
      {});
  SignIn();

  [coordinator_ start];

  UIViewController* presented_view_controller =
      navigation_controller_.topViewController;
  EXPECT_TRUE([presented_view_controller
      isMemberOfClass:[DefaultBrowserAnimatedScreenViewController class]]);
}

// Tests that stopping the coordinator while a segmentation signal request is in
// flight does not present a screen or record metrics when the timeout fires.
TEST_F(
    DefaultBrowserScreenCoordinatorTest,
    StopWhileSegmentationRequestInFlightDoesNotPresentScreenOrRecordMetrics) {
  scoped_feature_list_.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{first_run::kAndroidSwitcherDefaultBrowserPromoInFRE,
        {{first_run::kAndroidSwitcherDefaultBrowserPromoInFREParam,
          first_run::
              kAndroidSwitcherDefaultBrowserPromoInFREParamSegmentationSignal}}}},
      /*disabled_features=*/{
          first_run::kAnimatedDefaultBrowserPromoInFRE,
          segmentation_platform::features::kSegmentationPlatformDeviceSwitcher,
          segmentation_platform::features::kSegmentationPlatformUmaFromSqlDb});
  ConfigureSegmentationLabels();
  SignIn();

  [coordinator_ start];
  [coordinator_ stop];
  task_environment_.FastForwardBy(base::Seconds(1));

  EXPECT_EQ(navigation_controller_.topViewController, nil);
  histogram_tester_.ExpectTotalCount(
      first_run::kDefaultBrowserPromoSegmentationResultHistogram, 0);
}

// Tests that when the switcher info signal variation is enabled in a study but
// there are no on-device accounts in the consumer profile, the standard promo
// is presented without activating the Finch trial.
TEST_F(
    DefaultBrowserScreenCoordinatorTest,
    PresentsStandardPromoWithoutActivatingTrialWhenNoIdentitiesOnDeviceInSwitcherInfo) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSwitcherInfoSignal);
  ConfigureSegmentationLabels();

  [coordinator_ start];

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserScreenViewController class]]);
  histogram_tester_.ExpectTotalCount(
      first_run::kDefaultBrowserPromoSegmentationResultHistogram, 0);
  base::FieldTrial* trial = base::FeatureList::GetFieldTrial(
      first_run::kAndroidSwitcherDefaultBrowserPromoInFRE);
  ASSERT_TRUE(trial);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

// Tests that when only a managed account is on the device, the consumer profile
// has no identities and the standard promo is presented without activating the
// Finch trial.
TEST_F(
    DefaultBrowserScreenCoordinatorTest,
    PresentsStandardPromoWithoutActivatingTrialWhenOnlyManagedIdentityOnDevice) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSwitcherInfoSignal);
  ios::provider::test::SetSwitcherInfoResult(ios::provider::SwitcherInfoResult{
      .switcher_status = ios::provider::SwitcherStatus::kSwitcher,
      .is_chrome_user = true});
  AddIdentityOnDevice([FakeSystemIdentity fakeManagedIdentity]);

  [coordinator_ start];

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserScreenViewController class]]);
  histogram_tester_.ExpectTotalCount(
      first_run::kDefaultBrowserPromoSegmentationResultHistogram, 0);
  base::FieldTrial* trial = base::FeatureList::GetFieldTrial(
      first_run::kAndroidSwitcherDefaultBrowserPromoInFRE);
  ASSERT_TRUE(trial);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

// Tests that when an on-device consumer account is present while signed out of
// Chrome and the SwitcherInfo API returns `kSwitcher`, the Android Switcher
// promo is presented.
TEST_F(
    DefaultBrowserScreenCoordinatorTest,
    PresentsAndroidSwitcherPromoWhenSignedOutWithOnDeviceConsumerAccountInSwitcherInfo) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSwitcherInfoSignal);
  ios::provider::test::SetSwitcherInfoResult(ios::provider::SwitcherInfoResult{
      .switcher_status = ios::provider::SwitcherStatus::kSwitcher,
      .is_chrome_user = true});
  AddIdentityOnDevice();

  [coordinator_ start];
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return navigation_controller_.topViewController != nil; }));

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserAndroidSwitcherScreenViewController
                          class]]);
  ExpectSignalMetrics(
      first_run::DefaultBrowserPromoSegmentationResult::kAndroidSwitcher,
      /*is_success=*/true);
}

// Tests that when multiple on-device consumer accounts exist and a secondary
// account returns `kSwitcher` while the first account returns `kNotSwitcher`,
// the Android Switcher promo is presented.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsAndroidSwitcherPromoFromSecondaryOnDeviceConsumerAccount) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSwitcherInfoSignal);
  FakeSystemIdentity* identity1 = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* identity2 = [FakeSystemIdentity fakeIdentity2];
  ios::provider::test::SetSwitcherInfoResultForIdentity(
      identity1,
      ios::provider::SwitcherInfoResult{
          .switcher_status = ios::provider::SwitcherStatus::kNotSwitcher,
          .is_chrome_user = false});
  ios::provider::test::SetSwitcherInfoResultForIdentity(
      identity2,
      ios::provider::SwitcherInfoResult{
          .switcher_status = ios::provider::SwitcherStatus::kSwitcher,
          .is_chrome_user = true});
  AddIdentityOnDevice(identity1);
  AddIdentityOnDevice(identity2);

  [coordinator_ start];
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return navigation_controller_.topViewController != nil; }));

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserAndroidSwitcherScreenViewController
                          class]]);
  ExpectSignalMetrics(
      first_run::DefaultBrowserPromoSegmentationResult::kAndroidSwitcher,
      /*is_success=*/true);
}

// Tests that when the switcher info signal variation is enabled and the API
// returns `kSwitcher`, the Android Switcher promo is presented and
// `kAndroidSwitcher` with success latency is recorded.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsAndroidSwitcherPromoWhenSwitcherInfoReturnsSwitcher) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSwitcherInfoSignal);
  ios::provider::test::SetSwitcherInfoResult(ios::provider::SwitcherInfoResult{
      .switcher_status = ios::provider::SwitcherStatus::kSwitcher,
      .is_chrome_user = true});
  SignIn();

  [coordinator_ start];
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return navigation_controller_.topViewController != nil; }));

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserAndroidSwitcherScreenViewController
                          class]]);
  ExpectSignalMetrics(
      first_run::DefaultBrowserPromoSegmentationResult::kAndroidSwitcher,
      /*is_success=*/true);
}

// Tests that when the switcher info signal variation is enabled and the API
// returns `kNotSwitcher`, the standard promo is presented and
// `kNotAndroidSwitcher` with success latency is recorded.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsStandardPromoWhenSwitcherInfoReturnsNotSwitcher) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSwitcherInfoSignal);
  ios::provider::test::SetSwitcherInfoResult(ios::provider::SwitcherInfoResult{
      .switcher_status = ios::provider::SwitcherStatus::kNotSwitcher,
      .is_chrome_user = false});
  SignIn();

  [coordinator_ start];
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return navigation_controller_.topViewController != nil; }));

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserScreenViewController class]]);
  ExpectSignalMetrics(
      first_run::DefaultBrowserPromoSegmentationResult::kNotAndroidSwitcher,
      /*is_success=*/true);
}

// Tests that when the switcher info signal variation is enabled and the API
// returns `kUnknown`, the standard promo is presented and `kNotReady` with
// failure latency is recorded.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsStandardPromoWhenSwitcherInfoReturnsUnknown) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSwitcherInfoSignal);
  ios::provider::test::SetSwitcherInfoResult(ios::provider::SwitcherInfoResult{
      .switcher_status = ios::provider::SwitcherStatus::kUnknown,
      .is_chrome_user = false});
  SignIn();

  [coordinator_ start];
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return navigation_controller_.topViewController != nil; }));

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserScreenViewController class]]);
  ExpectSignalMetrics(
      first_run::DefaultBrowserPromoSegmentationResult::kNotReady,
      /*is_success=*/false);
}

// Tests that when the switcher info signal variation is enabled and the API
// fails (`std::nullopt`), the standard promo is presented and `kFailed` with
// failure latency is recorded.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsStandardPromoWhenSwitcherInfoFails) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSwitcherInfoSignal);
  ios::provider::test::SetSwitcherInfoResult(std::nullopt);
  SignIn();

  [coordinator_ start];
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return navigation_controller_.topViewController != nil; }));

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserScreenViewController class]]);
  ExpectSignalMetrics(first_run::DefaultBrowserPromoSegmentationResult::kFailed,
                      /*is_success=*/false);
}

// Tests that stopping the coordinator while a switcher info request is in
// flight does not present a screen or record metrics when the request later
// completes.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       StopWhileSignalRequestInFlightDoesNotPresentScreenOrRecordMetrics) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSwitcherInfoSignal);
  ios::provider::test::SetSwitcherInfoResult(ios::provider::SwitcherInfoResult{
      .switcher_status = ios::provider::SwitcherStatus::kSwitcher,
      .is_chrome_user = true});
  SignIn();

  [coordinator_ start];
  [coordinator_ stop];
  task_environment_.FastForwardBy(base::Seconds(1));

  EXPECT_EQ(navigation_controller_.topViewController, nil);
  histogram_tester_.ExpectTotalCount(
      first_run::kDefaultBrowserPromoSegmentationResultHistogram, 0);
}

// Tests that when the switcher info signal variation is enabled and the forced
// device switcher flag is set to `AndroidPhone`, the Android Switcher promo is
// presented and `kAndroidSwitcher` with success latency is recorded even if the
// provider returns `std::nullopt`.
TEST_F(
    DefaultBrowserScreenCoordinatorTest,
    PresentsAndroidSwitcherPromoWhenForcedDeviceSwitcherFlagSetInSwitcherInfo) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSwitcherInfoSignal);
  ios::provider::test::SetSwitcherInfoResult(std::nullopt);
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      "force-device-switcher-experience",
      segmentation_platform::DeviceSwitcherModel::kAndroidPhoneLabel);
  AddIdentityOnDevice();

  [coordinator_ start];

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserAndroidSwitcherScreenViewController
                          class]]);
  ExpectSignalMetrics(
      first_run::DefaultBrowserPromoSegmentationResult::kAndroidSwitcher,
      /*is_success=*/true);
}

// Tests that when the switcher info signal variation is enabled and the forced
// device switcher flag is set to a non-Android segment, the standard promo is
// presented and `kNotAndroidSwitcher` with success latency is recorded.
TEST_F(
    DefaultBrowserScreenCoordinatorTest,
    PresentsStandardPromoWhenForcedNonAndroidDeviceSwitcherFlagSetInSwitcherInfo) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSwitcherInfoSignal);
  ios::provider::test::SetSwitcherInfoResult(ios::provider::SwitcherInfoResult{
      .switcher_status = ios::provider::SwitcherStatus::kSwitcher,
      .is_chrome_user = true});
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      "force-device-switcher-experience",
      segmentation_platform::DeviceSwitcherModel::kDesktopLabel);
  AddIdentityOnDevice();

  [coordinator_ start];

  EXPECT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserScreenViewController class]]);
  ExpectSignalMetrics(
      first_run::DefaultBrowserPromoSegmentationResult::kNotAndroidSwitcher,
      /*is_success=*/true);
}

// Tests that the Android Switcher promo shows the Safe Browsing row instead of
// the Lens row when the Lens provider is unsupported, as in test builds.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PresentsSafeBrowsingRowWhenLensProviderUnsupported) {
  EnableVariation(
      first_run::AndroidSwitcherDefaultBrowserPromoInFREVariationType::
          kSegmentationSignal);
  ConfigureSegmentationLabels(std::vector<std::string>{
      segmentation_platform::DeviceSwitcherModel::kAndroidPhoneLabel});
  SignIn();

  [coordinator_ start];

  ASSERT_TRUE([navigation_controller_.topViewController
      isMemberOfClass:[DefaultBrowserAndroidSwitcherScreenViewController
                          class]]);
  // The view controller defaults to showing Lens, so rendering the Safe
  // Browsing row verifies that the mediator updated the consumer.
  UIView* view = navigation_controller_.topViewController.view;
  EXPECT_TRUE(chrome_test_util::FindLabelWithText(
      view,
      l10n_util::GetNSString(
          IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SWITCHER_SAFE_BROWSING_ROW)));
  EXPECT_FALSE(chrome_test_util::FindLabelWithText(
      view, l10n_util::GetNSString(
                IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SWITCHER_LENS_ROW)));
}

// Tests that when `firstRun` is `NO`, the coordinator allows swipe-to-dismiss
// (`modalInPresentation == NO`), notifies Feature Engagement so post-FRE
// Default Browser cooldowns still apply, records the promo display timestamp,
// does not show the First Run TOS/UMA footer or mutate `prefs::kEulaAccepted`,
// and does not emit First Run histograms.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       SkipsFirstRunMetricsAndAllowsDismissalWhenNotFirstRun) {
  scoped_feature_list_.InitWithFeaturesAndParameters(
      {{first_run::kAndroidSwitcherDefaultBrowserPromoInFRE,
        {{first_run::kAndroidSwitcherDefaultBrowserPromoInFREParam,
          first_run::
              kAndroidSwitcherDefaultBrowserPromoInFREParamSegmentationSignal}}}},
      /*disabled_features=*/{
          first_run::kAnimatedDefaultBrowserPromoInFRE,
          segmentation_platform::features::kSegmentationPlatformDeviceSwitcher,
          segmentation_platform::features::kSegmentationPlatformUmaFromSqlDb});
  GetApplicationContext()->GetLocalState()->SetBoolean(prefs::kEulaAccepted,
                                                       false);
  ConfigureSegmentationLabels(std::vector<std::string>{
      segmentation_platform::DeviceSwitcherModel::kIosPhoneChromeLabel});
  SignIn();
  [coordinator_ stop];
  coordinator_ = [[DefaultBrowserScreenCoordinator alloc]
      initWithBaseNavigationController:navigation_controller_
                               browser:browser_.get()
                              firstRun:NO
                              delegate:delegate_];
  auto* mock_tracker = static_cast<feature_engagement::test::MockTracker*>(
      feature_engagement::TrackerFactory::GetForProfile(profile_));
  EXPECT_CALL(
      *mock_tracker,
      NotifyEvent(feature_engagement::events::kIOSDefaultBrowserFREShown))
      .Times(1);
  ASSERT_FALSE(
      WasDefaultBrowserFREPromoShownRecently(kDefaultBrowserFREPromoWindow));

  [coordinator_ start];

  EXPECT_TRUE(
      WasDefaultBrowserFREPromoShownRecently(kDefaultBrowserFREPromoWindow));
  DefaultBrowserScreenViewController* presented_view_controller =
      base::apple::ObjCCastStrict<DefaultBrowserScreenViewController>(
          navigation_controller_.topViewController);
  ASSERT_NE(presented_view_controller, nil);
  EXPECT_FALSE(presented_view_controller.modalInPresentation);
  EXPECT_EQ(presented_view_controller.screenIntent,
            DefaultBrowserScreenConsumerScreenIntent::kDefault);
  histogram_tester_.ExpectTotalCount(first_run::kFirstRunStageHistogram, 0);
  histogram_tester_.ExpectTotalCount(
      first_run::kDefaultBrowserPromoSegmentationResultHistogram, 0);
  histogram_tester_.ExpectTotalCount(
      first_run::kDefaultBrowserPromoSegmentationLatencySuccessHistogram, 0);
  histogram_tester_.ExpectTotalCount(
      first_run::kDefaultBrowserPromoSegmentationLatencyFailureHistogram, 0);

  [coordinator_ didTapSecondaryActionButton];
  EXPECT_EQ(delegate_.stoppedCoordinator, coordinator_);
  EXPECT_FALSE(GetApplicationContext()->GetLocalState()->GetBoolean(
      prefs::kEulaAccepted));
  histogram_tester_.ExpectTotalCount(first_run::kFirstRunStageHistogram, 0);
}

// Tests that the primary button opens the iOS Default Apps settings when the
// Default Apps destination is enabled.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PrimaryActionOpensDefaultAppsSettingsWhenEnabled) {
  if (@available(iOS 18.3, *)) {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{first_run::kDefaultAppsDestinationInFRE},
        /*disabled_features=*/{
            first_run::kAnimatedDefaultBrowserPromoInFRE,
            first_run::kAndroidSwitcherDefaultBrowserPromoInFRE});

    ExpectPrimaryActionOpensSettings(
        UIApplicationOpenDefaultApplicationsSettingsURLString);
  } else {
    GTEST_SKIP() << "The Default Apps destination is not available.";
  }
}

// Tests that the primary button opens Chrome's page in the iOS settings when
// the Default Apps destination is disabled.
TEST_F(DefaultBrowserScreenCoordinatorTest,
       PrimaryActionOpensChromeSettingsWhenDefaultAppsDisabled) {
  scoped_feature_list_.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{
          first_run::kAnimatedDefaultBrowserPromoInFRE,
          first_run::kAndroidSwitcherDefaultBrowserPromoInFRE,
          first_run::kDefaultAppsDestinationInFRE});

  ExpectPrimaryActionOpensSettings(UIApplicationOpenSettingsURLString);
}

}  // namespace
