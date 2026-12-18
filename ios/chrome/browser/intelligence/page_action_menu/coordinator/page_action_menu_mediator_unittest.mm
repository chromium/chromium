// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/page_action_menu/coordinator/page_action_menu_mediator.h"

#import <memory>

#import "base/containers/flat_map.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/lens/lens_overlay_permission_utils.h"
#import "components/pref_registry/pref_registry_syncable.h"
#import "components/prefs/pref_service.h"
#import "components/search_engines/search_engines_test_environment.h"
#import "components/search_engines/template_url_service.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/sync/test/test_sync_service.h"
#import "components/sync_preferences/pref_service_mock_factory.h"
#import "components/sync_preferences/pref_service_syncable.h"
#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/model/fake_gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_consumer.h"
#import "ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_content_entry_point.h"
#import "ios/chrome/browser/intelligence/page_action_menu/ui/page_action_menu_feature.h"
#import "ios/chrome/browser/intelligence/page_action_menu/utils/ai_hub_metrics.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/permissions/model/permissions_metrics.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/page_action_menu_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/permissions/permissions.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/navigation_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

// Fake consumer that absorbs delegate events during testing.
@interface FakePageActionMenuConsumer : NSObject <PageActionMenuConsumer>
@property(nonatomic, assign) BOOL permissionStateChangedCalled;
@end
@implementation FakePageActionMenuConsumer
- (void)pageLoadStatusChanged {
}
- (void)permissionStateChanged {
  self.permissionStateChangedCalled = YES;
}
@end

namespace {

// URL committed in the web state when the menu is opened.
constexpr char kInitialURL[] = "https://example.com";

// URL on another origin than `kInitialURL`.
constexpr char kOtherOriginURL[] = "https://attacker.test";

// Returns the camera permission feature among `features`, or nil if the camera
// row is not shown.
PageActionMenuFeature* CameraFeature(
    NSArray<PageActionMenuFeature*>* features) {
  for (PageActionMenuFeature* feature in features) {
    if (feature.featureType == PageActionMenuCameraPermission) {
      return feature;
    }
  }
  return nil;
}

// Initializes a `ScopedFeatureList` before `WebTaskEnvironment` starts worker
// threads when `feature_states` is non-empty.
struct ScopedFeatureListInit {
  explicit ScopedFeatureListInit(
      const base::flat_map<base::test::FeatureRef, bool>& feature_states) {
    if (!feature_states.empty()) {
      feature_list.InitWithFeatureStates(feature_states);
    }
  }
  base::test::ScopedFeatureList feature_list;
};

}  // namespace

// Test fixture for PageActionMenuMediator.
class PageActionMenuMediatorTest : public PlatformTest {
 protected:
  PageActionMenuMediatorTest()
      : PageActionMenuMediatorTest(
            base::flat_map<base::test::FeatureRef, bool>{}) {}
  explicit PageActionMenuMediatorTest(
      const base::flat_map<base::test::FeatureRef, bool>& feature_states)
      : feature_list_init_(feature_states),
        task_environment_(web::WebTaskEnvironment::MainThreadType::UI) {}
  void SetUp() override {
    PlatformTest::SetUp();

    // Prepare profile components and configure necessary test factories.
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        feature_engagement::TrackerFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        OptimizationGuideServiceFactory::GetInstance(),
        OptimizationGuideServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        GeminiServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<FakeGeminiService>));

    browser_state_ = profile_manager_.AddProfileWithBuilder(std::move(builder));

    // Fetch required services from the profile.
    auth_service_ = AuthenticationServiceFactory::GetForProfile(browser_state_);
    pref_service_ = browser_state_->GetPrefs();
    ASSERT_TRUE(pref_service_);
    fake_gemini_service_ = static_cast<FakeGeminiService*>(
        GeminiServiceFactory::GetForProfile(browser_state_));
    web_state_ = std::make_unique<web::FakeWebState>();
    web_state_->SetBrowserState(browser_state_);
    web_state_->SetCurrentURL(GURL(kInitialURL));
    web_state_->WasShown();

    // Set up the content settings map.
    settings_map_ =
        ios::HostContentSettingsMapFactory::GetForProfile(browser_state_).get();
    ASSERT_TRUE(settings_map_);

    // Attach required tab helpers to the fake web state.
    GeminiTabHelper::CreateForWebState(web_state_.get());
    gemini_tab_helper_ = GeminiTabHelper::FromWebState(web_state_.get());

    ReopenMediator();
  }

  // Replaces the mediator with one opened on the currently committed URL, as
  // if the menu was reopened.
  void ReopenMediator() {
    [mediator_ disconnect];
    mediator_ = [[PageActionMenuMediator alloc]
              initWithWebState:web_state_.get()
         authenticationService:auth_service_
            profilePrefService:pref_service_
            templateURLService:search_engines_test_environment_
                                   .template_url_service()
                 geminiService:fake_gemini_service_.get()
               geminiTabHelper:gemini_tab_helper_
           readerModeTabHelper:nil
        readerModeBrowserAgent:nil
        hostContentSettingsMap:settings_map_];
    fake_consumer_ = [[FakePageActionMenuConsumer alloc] init];
    mediator_.consumer = fake_consumer_;
  }
  void TearDown() override {
    [mediator_ disconnect];
    mediator_ = nil;
    fake_consumer_ = nil;
    gemini_tab_helper_ = nullptr;
    web_state_.reset();
    fake_gemini_service_ = nullptr;
    settings_map_ = nullptr;
    pref_service_ = nullptr;
    auth_service_ = nullptr;
    browser_state_ = nullptr;
    PlatformTest::TearDown();
  }

  void SignIn() {
    FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(identity);

    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(browser_state_);
    signin::AccountAvailabilityOptionsBuilder options_builder;
    options_builder.AsPrimary(signin::ConsentLevel::kSignin);
    options_builder.WithGaiaId(identity.gaiaId);
    signin::MakeAccountAvailable(
        identity_manager,
        options_builder.Build(base::SysNSStringToUTF8(identity.userEmail)));

    auth_service_->SignIn(identity, signin_metrics::AccessPoint::kStartPage);
  }

  // Simulates a navigation finishing in the web state.
  void FinishNavigation(bool has_committed, bool is_same_document) {
    web::FakeNavigationContext context;
    context.SetWebState(web_state_.get());
    context.SetHasCommitted(has_committed);
    context.SetIsSameDocument(is_same_document);
    web_state_->OnNavigationFinished(&context);
  }

  // Must be declared before `task_environment_` so worker threads do not race
  // with `base::FeatureList` initialization.
  ScopedFeatureListInit feature_list_init_;
  web::WebTaskEnvironment task_environment_;
  search_engines::SearchEnginesTestEnvironment search_engines_test_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> browser_state_ = nullptr;
  base::test::ScopedFeatureList scoped_feature_list_;
  raw_ptr<AuthenticationService> auth_service_;
  raw_ptr<PrefService> pref_service_ = nullptr;
  raw_ptr<HostContentSettingsMap> settings_map_ = nullptr;
  std::unique_ptr<web::FakeWebState> web_state_;
  raw_ptr<FakeGeminiService> fake_gemini_service_ = nullptr;
  raw_ptr<GeminiTabHelper> gemini_tab_helper_;
  PageActionMenuMediator* mediator_;
  FakePageActionMenuConsumer* fake_consumer_;
};

// Tests that isGeminiAvailable accurately reflects underlying service and
// tab helper state.
TEST_F(PageActionMenuMediatorTest, IsGeminiAvailable) {
  scoped_feature_list_.InitAndEnableFeature(kPageActionMenu);

  SignIn();

  // Happy Path: Profile is eligible AND WebState has an eligible URL.
  fake_gemini_service_->SetIsEligible(true);
  web_state_->SetVisibleURL(GURL("https://example.com"));

  EXPECT_TRUE([mediator_ geminiEntryPoint].enabled);

  // Failure state 1: Profile is explicitly not eligible.
  fake_gemini_service_->SetIsEligible(false);
  EXPECT_FALSE([mediator_ geminiEntryPoint].enabled);

  // Failure state 2: Gemini is not available in Incognito and returns the
  // Incognito footer item.
  fake_gemini_service_->SetIsEligible(true);
  web_state_->SetVisibleURL(GURL("https://example.com"));
  web_state_->SetBrowserState(browser_state_->GetOffTheRecordProfile());
  PageActionMenuContentEntryPoint* incognito_entry_point =
      [mediator_ geminiEntryPoint];
  EXPECT_FALSE(incognito_entry_point.enabled);
  ASSERT_NE(incognito_entry_point.unavailabilityItem, nil);
  EXPECT_EQ(incognito_entry_point.unavailabilityItem.metricIdentifier,
            IOSPageActionMenuFooterReason::kGeminiIncognito);
}

// Tests that lensEntryPointForTraitCollection reflects conditions correctly.
TEST_F(PageActionMenuMediatorTest, LensEntryPoint) {
  scoped_feature_list_.InitWithFeatures({kPageActionMenu}, {});

  UITraitCollection* portrait_traits = [UITraitCollection
      traitCollectionWithVerticalSizeClass:UIUserInterfaceSizeClassRegular];
  UITraitCollection* landscape_traits = [UITraitCollection
      traitCollectionWithVerticalSizeClass:UIUserInterfaceSizeClassCompact];

  // 1. Default state in tests: Google DSE, Lens allowed by policy.
  // Verify that Lens is available in portrait.
  pref_service_->SetInteger(
      lens::prefs::kLensOverlaySettings,
      static_cast<int>(lens::prefs::LensOverlaySettingsPolicyValue::kEnabled));

  EXPECT_TRUE(
      [mediator_ lensEntryPointForTraitCollection:portrait_traits].enabled);

  // 2. Test landscape mode unavailability.
  EXPECT_FALSE(
      [mediator_ lensEntryPointForTraitCollection:landscape_traits].enabled);

  // 3. Test policy unavailability.
  pref_service_->SetInteger(
      lens::prefs::kLensOverlaySettings,
      static_cast<int>(lens::prefs::LensOverlaySettingsPolicyValue::kDisabled));
  EXPECT_FALSE(
      [mediator_ lensEntryPointForTraitCollection:portrait_traits].enabled);

  // Reset policy.
  pref_service_->SetInteger(
      lens::prefs::kLensOverlaySettings,
      static_cast<int>(lens::prefs::LensOverlaySettingsPolicyValue::kEnabled));

  // 4. Test non-Google DSE unavailability.
  TemplateURLService* template_url_service =
      search_engines_test_environment_.template_url_service();
  template_url_service->Load();

  TemplateURLData non_google_provider_data;
  non_google_provider_data.SetURL("https://www.nongoogle.com/?q={searchTerms}");
  auto* non_google_provider = template_url_service->Add(
      std::make_unique<TemplateURL>(non_google_provider_data));
  template_url_service->SetUserSelectedDefaultSearchProvider(
      non_google_provider);

  EXPECT_FALSE(
      [mediator_ lensEntryPointForTraitCollection:portrait_traits].enabled);
}

// Tests that updatePermission updates WebState state correctly.
TEST_F(PageActionMenuMediatorTest, UpdatePermission) {
  scoped_feature_list_.InitWithFeatures({kPageActionMenu}, {});

  // 1. Test camera permission.
  [mediator_ updatePermission:YES forFeature:PageActionMenuCameraPermission];
  EXPECT_EQ(web_state_->GetStateForPermission(web::PermissionCamera),
            web::PermissionStateAllowed);

  [mediator_ updatePermission:NO forFeature:PageActionMenuCameraPermission];
  EXPECT_EQ(web_state_->GetStateForPermission(web::PermissionCamera),
            web::PermissionStateBlocked);

  // 2. Test microphone permission.
  [mediator_ updatePermission:YES
                   forFeature:PageActionMenuMicrophonePermission];
  EXPECT_EQ(web_state_->GetStateForPermission(web::PermissionMicrophone),
            web::PermissionStateAllowed);

  [mediator_ updatePermission:NO forFeature:PageActionMenuMicrophonePermission];
  EXPECT_EQ(web_state_->GetStateForPermission(web::PermissionMicrophone),
            web::PermissionStateBlocked);
}

// Tests that updatePermissionSetting updates both the session permission state
// and the persisted content setting of the site, and records metrics only when
// the setting changes.
TEST_F(PageActionMenuMediatorTest, UpdatePermissionSetting) {
  scoped_feature_list_.InitWithFeatures(
      {kPageActionMenu, kDomainLevelSitePermissions}, {});
  base::HistogramTester histogram_tester;

  const GURL url("https://example.com");
  web_state_->SetCurrentURL(url);

  // 1. Always allow persists an ALLOW content setting.
  [mediator_
      updatePermissionSetting:PageActionMenuPermissionSetting::kAlwaysAllow
                   forFeature:PageActionMenuCameraPermission];
  EXPECT_EQ(web_state_->GetStateForPermission(web::PermissionCamera),
            web::PermissionStateAllowed);
  EXPECT_EQ(settings_map_->GetContentSetting(
                url, url, ContentSettingsType::MEDIASTREAM_CAMERA),
            CONTENT_SETTING_ALLOW);
  histogram_tester.ExpectBucketCount(
      kPermissionPageActionMenuSettingChangedCameraHistogram,
      IOSPermissionSetting::kAlwaysAllow, 1);

  // 2. Never allow persists a BLOCK content setting and revokes the session.
  [mediator_
      updatePermissionSetting:PageActionMenuPermissionSetting::kNeverAllow
                   forFeature:PageActionMenuCameraPermission];
  EXPECT_EQ(web_state_->GetStateForPermission(web::PermissionCamera),
            web::PermissionStateNotAccessible);
  EXPECT_EQ(settings_map_->GetContentSetting(
                url, url, ContentSettingsType::MEDIASTREAM_CAMERA),
            CONTENT_SETTING_BLOCK);
  histogram_tester.ExpectBucketCount(
      kPermissionPageActionMenuSettingChangedCameraHistogram,
      IOSPermissionSetting::kNeverAllow, 1);

  // 3. Allow once clears the persisted decision but grants for the session.
  [mediator_ updatePermissionSetting:PageActionMenuPermissionSetting::kAllowOnce
                          forFeature:PageActionMenuCameraPermission];
  EXPECT_EQ(web_state_->GetStateForPermission(web::PermissionCamera),
            web::PermissionStateAllowed);
  EXPECT_EQ(settings_map_->GetContentSetting(
                url, url, ContentSettingsType::MEDIASTREAM_CAMERA),
            CONTENT_SETTING_ASK);
  histogram_tester.ExpectBucketCount(
      kPermissionPageActionMenuSettingChangedCameraHistogram,
      IOSPermissionSetting::kAllowOnce, 1);
  histogram_tester.ExpectTotalCount(
      kPermissionPageActionMenuSettingChangedCameraHistogram, 3);

  // Selecting the same setting again should not record metrics.
  [mediator_ updatePermissionSetting:PageActionMenuPermissionSetting::kAllowOnce
                          forFeature:PageActionMenuCameraPermission];
  histogram_tester.ExpectTotalCount(
      kPermissionPageActionMenuSettingChangedCameraHistogram, 3);

  // 4. The microphone permission is updated independently.
  [mediator_
      updatePermissionSetting:PageActionMenuPermissionSetting::kAlwaysAllow
                   forFeature:PageActionMenuMicrophonePermission];
  EXPECT_EQ(settings_map_->GetContentSetting(
                url, url, ContentSettingsType::MEDIASTREAM_MIC),
            CONTENT_SETTING_ALLOW);
  EXPECT_EQ(settings_map_->GetContentSetting(
                url, url, ContentSettingsType::MEDIASTREAM_CAMERA),
            CONTENT_SETTING_ASK);
  histogram_tester.ExpectUniqueSample(
      kPermissionPageActionMenuSettingChangedMicrophoneHistogram,
      IOSPermissionSetting::kAlwaysAllow, 1);
}

// Tests that permission rows are shown as dropdowns reflecting the persisted
// content setting while the permission is accessible, and hidden when the
// permission is not accessible.
TEST_F(PageActionMenuMediatorTest, PermissionFeatureDropdown) {
  scoped_feature_list_.InitWithFeatures(
      {kPageActionMenu, kDomainLevelSitePermissions}, {});

  const GURL url("https://example.com");
  web_state_->SetCurrentURL(url);
  web_state_->SetStateForPermission(web::PermissionStateAllowed,
                                    web::PermissionCamera);

  // 1. Without a persisted decision, the access lasts for this visit only.
  PageActionMenuFeature* feature = CameraFeature([mediator_ activeFeatures]);
  ASSERT_TRUE(feature);
  EXPECT_EQ(feature.actionType, PageActionMenuDropdownAction);
  EXPECT_EQ(feature.permissionSetting,
            PageActionMenuPermissionSetting::kAllowOnce);

  // 2. A persisted ALLOW is surfaced as "always allow".
  settings_map_->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_ALLOW);
  feature = CameraFeature([mediator_ activeFeatures]);
  ASSERT_TRUE(feature);
  EXPECT_EQ(feature.permissionSetting,
            PageActionMenuPermissionSetting::kAlwaysAllow);

  // 3. If the session blocks a permission while persisted setting is ALLOW,
  // session state takes precedence and consumer is notified.
  fake_consumer_.permissionStateChangedCalled = NO;
  web_state_->SetStateForPermission(web::PermissionStateBlocked,
                                    web::PermissionCamera);
  EXPECT_TRUE(fake_consumer_.permissionStateChangedCalled);
  feature = CameraFeature([mediator_ activeFeatures]);
  ASSERT_TRUE(feature);
  EXPECT_EQ(feature.permissionSetting,
            PageActionMenuPermissionSetting::kNeverAllow);

  // 4. A persisted BLOCK is surfaced as "never allow" even when session state
  // is not blocked.
  web_state_->SetStateForPermission(web::PermissionStateAllowed,
                                    web::PermissionCamera);
  settings_map_->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_BLOCK);
  feature = CameraFeature([mediator_ activeFeatures]);
  ASSERT_TRUE(feature);
  EXPECT_EQ(feature.permissionSetting,
            PageActionMenuPermissionSetting::kNeverAllow);

  // 5. Blocking a permission revokes WebState access (`NotAccessible`), so the
  // row is no longer available on subsequent queries when not in use.
  [mediator_
      updatePermissionSetting:PageActionMenuPermissionSetting::kNeverAllow
                   forFeature:PageActionMenuCameraPermission];
  EXPECT_EQ(web_state_->GetStateForPermission(web::PermissionCamera),
            web::PermissionStateNotAccessible);
  EXPECT_FALSE([mediator_ isFeatureAvailable:PageActionMenuCameraPermission]);
  EXPECT_FALSE(CameraFeature([mediator_ activeFeatures]));
}

// Tests that permission rows keep using a toggle, and are hidden when the
// permission is not allowed, while domain level site permissions are disabled.
TEST_F(PageActionMenuMediatorTest, PermissionFeatureToggle) {
  scoped_feature_list_.InitWithFeatures({kPageActionMenu},
                                        {kDomainLevelSitePermissions});

  web_state_->SetCurrentURL(GURL("https://example.com"));
  web_state_->SetStateForPermission(web::PermissionStateAllowed,
                                    web::PermissionCamera);

  PageActionMenuFeature* feature = CameraFeature([mediator_ activeFeatures]);
  ASSERT_TRUE(feature);
  EXPECT_EQ(feature.actionType, PageActionMenuToggleAction);
  EXPECT_TRUE(feature.toggleState);

  web_state_->SetStateForPermission(web::PermissionStateBlocked,
                                    web::PermissionCamera);
  EXPECT_FALSE([mediator_ isFeatureAvailable:PageActionMenuCameraPermission]);
  EXPECT_FALSE(CameraFeature([mediator_ activeFeatures]));
}

namespace {

// Flag combinations exercised by
// `PageActionMenuMediatorBlockedPermissionsTest`.
struct BlockedPermissionsFlagConfig {
  bool domain_level_enabled;
  bool blocked_badge_enabled;
  bool expect_row_available;
};

// Fixture initializing `kPageActionMenu`, `kDomainLevelSitePermissions`, and
// `kBlockedPermissionsBadge` before `WebTaskEnvironment`.
class PageActionMenuMediatorBlockedPermissionsTest
    : public PageActionMenuMediatorTest,
      public testing::WithParamInterface<BlockedPermissionsFlagConfig> {
 protected:
  PageActionMenuMediatorBlockedPermissionsTest()
      : PageActionMenuMediatorTest(
            {{kPageActionMenu, true},
             {kDomainLevelSitePermissions, GetParam().domain_level_enabled},
             {kBlockedPermissionsBadge, GetParam().blocked_badge_enabled}}) {}
};

// Fixture enabling `kPageActionMenu`, `kDomainLevelSitePermissions`, and
// `kBlockedPermissionsBadge` before `WebTaskEnvironment`.
class PageActionMenuMediatorBlockedPermissionsEnabledTest
    : public PageActionMenuMediatorTest {
 protected:
  PageActionMenuMediatorBlockedPermissionsEnabledTest()
      : PageActionMenuMediatorTest({{kPageActionMenu, true},
                                    {kDomainLevelSitePermissions, true},
                                    {kBlockedPermissionsBadge, true}}) {}
};

}  // namespace

// Tests that a non-accessible permission row is shown only for explicit
// per-site `CONTENT_SETTING_BLOCK` rules when both
// `kDomainLevelSitePermissions` and `kBlockedPermissionsBadge` are enabled, and
// excludes global-default blocks, explicit allows, and invalid URLs.
TEST_P(PageActionMenuMediatorBlockedPermissionsTest,
       ExplicitlyBlockedPermissionRowAvailability) {
  const GURL url(kInitialURL);
  const bool expect_available = GetParam().expect_row_available;

  // Global-default wildcard block must not surface a row.
  settings_map_->SetDefaultContentSetting(ContentSettingsType::MEDIASTREAM_MIC,
                                          CONTENT_SETTING_BLOCK);
  EXPECT_FALSE(
      [mediator_ isFeatureAvailable:PageActionMenuMicrophonePermission]);

  // Explicit per-site ALLOW while not accessible must not surface a row.
  settings_map_->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_ALLOW);
  EXPECT_FALSE([mediator_ isFeatureAvailable:PageActionMenuCameraPermission]);

  // Explicit per-site BLOCK surfaces the row only when both flags are enabled.
  settings_map_->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_BLOCK);
  settings_map_->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_MIC, CONTENT_SETTING_BLOCK);
  EXPECT_EQ(expect_available,
            [mediator_ isFeatureAvailable:PageActionMenuCameraPermission]);
  EXPECT_EQ(expect_available,
            [mediator_ isFeatureAvailable:PageActionMenuMicrophonePermission]);
  EXPECT_EQ(expect_available, CameraFeature([mediator_ activeFeatures]) != nil);

  // An invalid initial URL must never surface a blocked permission row.
  web_state_->SetCurrentURL(GURL());
  ReopenMediator();
  EXPECT_FALSE([mediator_ isFeatureAvailable:PageActionMenuCameraPermission]);
  EXPECT_FALSE(
      [mediator_ isFeatureAvailable:PageActionMenuMicrophonePermission]);
}

// Tests that an explicitly blocked non-accessible permission renders as a
// `kNeverAllow` dropdown and persists updates when switched to `kAlwaysAllow`.
TEST_F(PageActionMenuMediatorBlockedPermissionsEnabledTest,
       ExplicitlyBlockedPermissionDropdownUpdatesSetting) {
  const GURL url(kInitialURL);
  settings_map_->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_BLOCK);

  PageActionMenuFeature* camera_feature =
      CameraFeature([mediator_ activeFeatures]);
  ASSERT_TRUE(camera_feature);
  EXPECT_EQ(PageActionMenuDropdownAction, camera_feature.actionType);
  EXPECT_EQ(PageActionMenuPermissionSetting::kNeverAllow,
            camera_feature.permissionSetting);

  [mediator_
      updatePermissionSetting:PageActionMenuPermissionSetting::kAlwaysAllow
                   forFeature:PageActionMenuCameraPermission];
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            settings_map_->GetContentSetting(
                url, url, ContentSettingsType::MEDIASTREAM_CAMERA));
}

INSTANTIATE_TEST_SUITE_P(
    /* No InstantiationName */,
    PageActionMenuMediatorBlockedPermissionsTest,
    testing::Values(
        BlockedPermissionsFlagConfig{/*domain_level_enabled=*/true,
                                     /*blocked_badge_enabled=*/true,
                                     /*expect_row_available=*/true},
        BlockedPermissionsFlagConfig{/*domain_level_enabled=*/true,
                                     /*blocked_badge_enabled=*/false,
                                     /*expect_row_available=*/false},
        BlockedPermissionsFlagConfig{/*domain_level_enabled=*/false,
                                     /*blocked_badge_enabled=*/true,
                                     /*expect_row_available=*/false}));

// Tests that `currentSiteDomain` omits trivial subdomains like "www." while
// preserving non-trivial subdomains.
TEST_F(PageActionMenuMediatorTest, CurrentSiteDomainOmitsTrivialSubdomains) {
  web_state_->SetCurrentURL(GURL("https://www.example.com/path?q=1"));
  ReopenMediator();
  EXPECT_NSEQ([mediator_ currentSiteDomain], @"example.com");

  web_state_->SetCurrentURL(GURL("https://m.example.com/path"));
  ReopenMediator();
  EXPECT_NSEQ([mediator_ currentSiteDomain], @"m.example.com");

  [mediator_ disconnect];
  EXPECT_NSEQ([mediator_ currentSiteDomain], nil);
}

// Tests that permission changes made after the page navigated to another
// origin are dropped: nothing is persisted, the web state is not updated and no
// metric is recorded.
TEST_F(PageActionMenuMediatorTest,
       CrossOriginNavigationBlocksPermissionChange) {
  scoped_feature_list_.InitWithFeatures(
      {kPageActionMenu, kDomainLevelSitePermissions}, {});
  base::HistogramTester histogram_tester;
  const GURL initial_url(kInitialURL);
  const GURL other_url(kOtherOriginURL);
  web_state_->SetStateForPermission(web::PermissionStateAllowed,
                                    web::PermissionCamera);
  web_state_->SetCurrentURL(other_url);

  [mediator_
      updatePermissionSetting:PageActionMenuPermissionSetting::kAlwaysAllow
                   forFeature:PageActionMenuCameraPermission];
  [mediator_
      updatePermissionSetting:PageActionMenuPermissionSetting::kNeverAllow
                   forFeature:PageActionMenuMicrophonePermission];
  [mediator_ updatePermission:NO forFeature:PageActionMenuCameraPermission];

  EXPECT_EQ(settings_map_->GetContentSetting(
                other_url, other_url, ContentSettingsType::MEDIASTREAM_CAMERA),
            CONTENT_SETTING_ASK);
  EXPECT_EQ(settings_map_->GetContentSetting(
                other_url, other_url, ContentSettingsType::MEDIASTREAM_MIC),
            CONTENT_SETTING_ASK);
  EXPECT_EQ(
      settings_map_->GetContentSetting(initial_url, initial_url,
                                       ContentSettingsType::MEDIASTREAM_CAMERA),
      CONTENT_SETTING_ASK);
  EXPECT_EQ(web_state_->GetStateForPermission(web::PermissionCamera),
            web::PermissionStateAllowed);
  histogram_tester.ExpectTotalCount(
      kPermissionPageActionMenuSettingChangedCameraHistogram, 0);
  histogram_tester.ExpectTotalCount(
      kPermissionPageActionMenuSettingChangedMicrophoneHistogram, 0);
}

// Tests that a committed cross-document navigation dismisses the menu.
TEST_F(PageActionMenuMediatorTest, CrossDocumentNavigationDismissesMenu) {
  id handler = OCMStrictProtocolMock(@protocol(PageActionMenuCommands));
  mediator_.pageActionMenuHandler = handler;
  OCMExpect([handler dismissPageActionMenuWithCompletion:nil]);

  FinishNavigation(/*has_committed=*/true, /*is_same_document=*/false);

  EXPECT_OCMOCK_VERIFY(handler);
}

// Tests that same-document and uncommitted navigations keep the menu open.
TEST_F(PageActionMenuMediatorTest, NonCommittingNavigationKeepsMenu) {
  id handler = OCMStrictProtocolMock(@protocol(PageActionMenuCommands));
  mediator_.pageActionMenuHandler = handler;

  FinishNavigation(/*has_committed=*/true, /*is_same_document=*/true);
  FinishNavigation(/*has_committed=*/false, /*is_same_document=*/false);

  EXPECT_OCMOCK_VERIFY(handler);
}

// Tests that hiding the web state keeps the menu open: it also happens when a
// full-screen flow is presented over the menu.
TEST_F(PageActionMenuMediatorTest, WebStateHiddenKeepsMenu) {
  id handler = OCMStrictProtocolMock(@protocol(PageActionMenuCommands));
  mediator_.pageActionMenuHandler = handler;

  web_state_->WasHidden();

  EXPECT_OCMOCK_VERIFY(handler);
}

// Tests that the site name and the persisted permission setting used by the
// menu stay those of the initial origin after a cross-origin commit, and that
// permission state changes of the new page are not forwarded to the consumer.
// Whether a permission row is shown still follows the live WebState state,
// which is acceptable as the menu is closed when another document commits.
TEST_F(PageActionMenuMediatorTest, CrossOriginNavigationKeepsInitialSite) {
  scoped_feature_list_.InitWithFeatures(
      {kPageActionMenu, kDomainLevelSitePermissions}, {});
  const GURL other_url(kOtherOriginURL);
  settings_map_->SetContentSettingDefaultScope(
      other_url, other_url, ContentSettingsType::MEDIASTREAM_CAMERA,
      CONTENT_SETTING_ALLOW);
  web_state_->SetCurrentURL(other_url);

  EXPECT_NSEQ([mediator_ currentSiteDomain], @"example.com");
  web_state_->SetStateForPermission(web::PermissionStateAllowed,
                                    web::PermissionCamera);
  PageActionMenuFeature* feature = CameraFeature([mediator_ activeFeatures]);
  ASSERT_TRUE(feature);
  EXPECT_EQ(feature.permissionSetting,
            PageActionMenuPermissionSetting::kAllowOnce);
  EXPECT_FALSE(fake_consumer_.permissionStateChangedCalled);
}

// Tests that permission changes still apply after a navigation that stays on
// the same origin (e.g. a same-document URL change).
TEST_F(PageActionMenuMediatorTest, SameOriginNavigationAllowsPermissionChange) {
  scoped_feature_list_.InitWithFeatures(
      {kPageActionMenu, kDomainLevelSitePermissions}, {});
  const GURL same_origin_url("https://example.com/other_page");
  web_state_->SetCurrentURL(same_origin_url);

  [mediator_
      updatePermissionSetting:PageActionMenuPermissionSetting::kAlwaysAllow
                   forFeature:PageActionMenuCameraPermission];

  EXPECT_EQ(
      settings_map_->GetContentSetting(same_origin_url, same_origin_url,
                                       ContentSettingsType::MEDIASTREAM_CAMERA),
      CONTENT_SETTING_ALLOW);
}

// Tests that permission changes still apply on a page with an opaque origin
// (e.g. `about:blank`) as long as the committed URL did not change.
TEST_F(PageActionMenuMediatorTest, OpaqueOriginAllowsPermissionChange) {
  scoped_feature_list_.InitWithFeatures({kPageActionMenu}, {});
  web_state_->SetCurrentURL(GURL("about:blank"));
  ReopenMediator();

  [mediator_ updatePermission:YES forFeature:PageActionMenuCameraPermission];

  EXPECT_EQ(web_state_->GetStateForPermission(web::PermissionCamera),
            web::PermissionStateAllowed);
}

// Tests that destroying the web state dismisses the menu.
TEST_F(PageActionMenuMediatorTest, WebStateDestroyedDismissesMenu) {
  id handler = OCMStrictProtocolMock(@protocol(PageActionMenuCommands));
  mediator_.pageActionMenuHandler = handler;
  OCMExpect([handler dismissPageActionMenuWithCompletion:nil]);

  gemini_tab_helper_ = nullptr;
  web_state_.reset();

  EXPECT_OCMOCK_VERIFY(handler);
}
