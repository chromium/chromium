// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/privacy/privacy_table_view_controller.h"

#import <LocalAuthentication/LAContext.h>

#import <memory>

#import "base/apple/foundation_util.h"
#import "base/ios/ios_util.h"
#import "base/memory/ptr_util.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/content_settings/core/common/features.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/handoff/pref_names_ios.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/prefs/pref_service.h"
#import "components/safe_browsing/core/common/safe_browsing_prefs.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/strings/grit/components_strings.h"
#import "components/sync/test/test_sync_service.h"
#import "components/sync_preferences/pref_service_mock_factory.h"
#import "components/sync_preferences/pref_service_syncable.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "components/universal_optout/features.h"
#import "components/universal_optout/prefs.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_table_view_controller_constants.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/browser_prefs.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_detail_icon_item.h"
#import "ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller_test.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/web_extension/model/extension_service_factory.h"
#import "ios/chrome/browser/web_extension/model/fake_extension_service.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/components/security_interstitials/https_only_mode/feature.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "ui/base/l10n/l10n_util.h"

using ::testing::Return;

namespace {

NSString* const kSpdyProxyEnabled = @"SpdyProxyEnabled";

// Checks if the device has Passcode, Face ID, or Touch ID set up.
BOOL DeviceSupportsAuthentication() {
  LAContext* context = [[LAContext alloc] init];
  return [context canEvaluatePolicy:LAPolicyDeviceOwnerAuthentication
                              error:nil];
}

class PrivacyTableViewControllerTest
    : public LegacyChromeTableViewControllerTest,
      public testing::WithParamInterface<std::tuple<IncognitoModePrefs, bool>> {
 protected:
  PrivacyTableViewControllerTest() {}

  void SetUp() override {
    LegacyChromeTableViewControllerTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<feature_engagement::test::MockTracker>));
    builder.AddTestingFactory(
        ExtensionServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<FakeExtensionService>));
    profile_ = std::move(builder).Build();

    test_sync_service()->SetSignedOut();

    browser_ = std::make_unique<TestBrowser>(profile_.get());

    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    initialValueForSpdyProxyEnabled_ =
        [[defaults valueForKey:kSpdyProxyEnabled] copy];
    [defaults setValue:@"Disabled" forKey:kSpdyProxyEnabled];

    // Set Incognito Mode availability depending on test config.
    profile_->GetTestingPrefService()->SetManagedPref(
        policy::policy_prefs::kIncognitoModeAvailability,
        std::make_unique<base::Value>(
            static_cast<int>(IncognitoModeAvailability())));

    feature_list_.InitWithFeatureStates({{kIOSSoftLock, SoftLockEnabled()}});
  }

  void TearDown() override {
    if (initialValueForSpdyProxyEnabled_) {
      [[NSUserDefaults standardUserDefaults]
          setObject:initialValueForSpdyProxyEnabled_
             forKey:kSpdyProxyEnabled];
    } else {
      [[NSUserDefaults standardUserDefaults]
          removeObjectForKey:kSpdyProxyEnabled];
    }
    [base::apple::ObjCCastStrict<PrivacyTableViewController>(controller())
        settingsWillBeDismissed];
    LegacyChromeTableViewControllerTest::TearDown();
  }

  LegacyChromeTableViewController* InstantiateController() override {
    return [[PrivacyTableViewController alloc] initWithBrowser:browser_.get()
                                        reauthenticationModule:nil];
  }

  // Calls `settingsWillBeDismissed` on the current controller, so that it stops
  // observing prefs, and resets it.
  void DismissAndResetController() {
    [base::apple::ObjCCastStrict<PrivacyTableViewController>(controller())
        settingsWillBeDismissed];
    ResetController();
  }

  syncer::TestSyncService* test_sync_service() {
    return static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(profile_.get()));
  }

  // Returns the proper detail text for the safe browsing item depending on the
  // safe browsing and enhanced protection preference values.
  NSString* SafeBrowsingDetailText() {
    PrefService* prefService = profile_->GetPrefs();
    if (safe_browsing::IsEnhancedProtectionEnabled(*prefService)) {
      return l10n_util::GetNSString(
          IDS_IOS_SAFE_BROWSING_ENHANCED_PROTECTION_TITLE);
    } else if (safe_browsing::IsSafeBrowsingEnabled(*prefService)) {
      return l10n_util::GetNSString(
          IDS_IOS_PRIVACY_SAFE_BROWSING_STANDARD_PROTECTION_TITLE);
    }
    return l10n_util::GetNSString(
        IDS_IOS_PRIVACY_SAFE_BROWSING_NO_PROTECTION_DETAIL_TITLE);
  }

  IncognitoModePrefs IncognitoModeAvailability() {
    return std::get<0>(GetParam());
  }

  bool SoftLockEnabled() { return std::get<1>(GetParam()); }

  bool HasUniversalOptOutItem() {
    TableViewModel* model = [controller() tableViewModel];
    for (NSInteger section = 0; section < [model numberOfSections]; ++section) {
      for (NSInteger item = 0; item < [model numberOfItemsInSection:section];
           ++item) {
        TableViewItem* table_item =
            [model itemAtIndexPath:[NSIndexPath indexPathForItem:item
                                                       inSection:section]];
        if ([table_item.accessibilityIdentifier
                isEqualToString:kSettingsUniversalOptOutCellId]) {
          return true;
        }
      }
    }
    return false;
  }

  TableViewDetailIconItem* GetUniversalOptOutItem() {
    TableViewModel* model = [controller() tableViewModel];
    for (NSInteger section = 0; section < [model numberOfSections]; ++section) {
      for (NSInteger item = 0; item < [model numberOfItemsInSection:section];
           ++item) {
        TableViewItem* table_item =
            [model itemAtIndexPath:[NSIndexPath indexPathForItem:item
                                                       inSection:section]];
        if ([table_item.accessibilityIdentifier
                isEqualToString:kSettingsUniversalOptOutCellId]) {
          return base::apple::ObjCCast<TableViewDetailIconItem>(table_item);
        }
      }
    }
    return nil;
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<Browser> browser_;
  NSString* initialValueForSpdyProxyEnabled_;
  base::test::ScopedFeatureList feature_list_;
};

// Tests PrivacyTableViewController is set up with all appropriate items
// and sections.
TEST_P(PrivacyTableViewControllerTest, TestModel) {
  PrefService* prefService = profile_->GetPrefs();
  CreateController();
  CheckController();

  EXPECT_EQ(8, NumberOfSections());

  int currentSection = 0;
  // PrivacyContent section.
  EXPECT_EQ(1, NumberOfItemsInSection(currentSection));
  CheckTextCellTextAndDetailText(
      l10n_util::GetNSString(IDS_IOS_CLEAR_BROWSING_DATA_TITLE), nil,
      currentSection, 0);

  // SafeBrowsing section.
  currentSection++;
  EXPECT_EQ(1, NumberOfItemsInSection(currentSection));
  CheckTextCellTextAndDetailText(
      l10n_util::GetNSString(IDS_IOS_PRIVACY_SAFE_BROWSING_TITLE),
      SafeBrowsingDetailText(), currentSection, 0);

  // HTTPS-Only Mode section.
  currentSection++;
  EXPECT_EQ(1, NumberOfItemsInSection(currentSection));
  CheckSwitchCellStateAndTextWithId(NO, IDS_IOS_SETTINGS_HTTPS_ONLY_MODE_TITLE,
                                    currentSection, 0);

  // Password leak check section.
  currentSection++;
  EXPECT_EQ(1, NumberOfItemsInSection(currentSection));
  CheckSwitchCellStateAndTextWithId(
      YES, IDS_IOS_SAFE_BROWSING_STANDARD_PROTECTION_LEAK_CHECK_TITLE,
      currentSection, 0);

  // WebServices section.
  currentSection++;
  EXPECT_EQ(1, NumberOfItemsInSection(currentSection));
  NSString* handoffSubtitle =
      profile_->GetPrefs()->GetBoolean(prefs::kIosHandoffToOtherDevices)
          ? l10n_util::GetNSString(IDS_IOS_SETTING_ON)
          : l10n_util::GetNSString(IDS_IOS_SETTING_OFF);
  CheckTextCellTextAndDetailText(
      l10n_util::GetNSString(IDS_IOS_OPTIONS_ENABLE_HANDOFF_TO_OTHER_DEVICES),
      handoffSubtitle, currentSection, 0);

  currentSection++;
  EXPECT_EQ(1, NumberOfItemsInSection(currentSection));
  if (IsIOSSoftLockEnabled()) {
    // IncognitoLock section.
    if (IsIncognitoModeDisabled(prefService)) {
      // Disabled version of Incognito lock item is expected in this case.
      CheckInfoButtonCellStatusWithIdAndTextWithId(
          IDS_IOS_SETTING_OFF, IDS_IOS_INCOGNITO_LOCK_SETTING_NAME,
          currentSection, 0);
    } else {
      CheckTextCellTextAndDetailText(
          l10n_util::GetNSString(IDS_IOS_INCOGNITO_LOCK_SETTING_NAME),
          l10n_util::GetNSString(IDS_IOS_SETTING_ON), currentSection, 0);
    }
  } else {
    // IncognitoAuth section.
    if ((IsIncognitoModeDisabled(prefService) ||
         !DeviceSupportsAuthentication())) {
      // Disabled version of Incognito auth item is expected in this case.
      CheckInfoButtonCellStatusWithIdAndTextWithId(
          IDS_IOS_SETTING_OFF, IDS_IOS_INCOGNITO_REAUTH_SETTING_NAME,
          currentSection, 0);
    } else {
      CheckSwitchCellStateAndTextWithId(
          NO, IDS_IOS_INCOGNITO_REAUTH_SETTING_NAME, currentSection, 0);
    }
  }

  // IncognitoInterstitial section.
  currentSection++;
  EXPECT_EQ(1, NumberOfItemsInSection(currentSection));
  if ((IsIncognitoModeDisabled(prefService) ||
       IsIncognitoModeForced(prefService))) {
    // Disabled version of Incognito interstitial item is expected in this
    // case.
    CheckInfoButtonCellStatusWithIdAndTextWithId(
        IDS_IOS_SETTING_OFF, IDS_IOS_OPTIONS_ENABLE_INCOGNITO_INTERSTITIAL,
        currentSection, 0);
  } else {
    CheckSwitchCellStateAndTextWithId(
        NO, IDS_IOS_OPTIONS_ENABLE_INCOGNITO_INTERSTITIAL, currentSection, 0);
  }

  // Lockdown Mode section.
  currentSection++;
  EXPECT_EQ(1, NumberOfItemsInSection(currentSection));
  CheckTextCellTextAndDetailText(
      l10n_util::GetNSString(IDS_IOS_LOCKDOWN_MODE_TITLE),
      l10n_util::GetNSString(IDS_IOS_SETTING_OFF), currentSection, 0);

  // Testing section index and text of the privacy footer.
  CheckSectionFooter(l10n_util::GetNSString(IDS_IOS_PRIVACY_SIGNED_OUT_FOOTER),
                     /* section= */ NumberOfSections() - 1);
}

// Tests PrivacyTableViewController sets the correct privacy footer for a
// signed out user.
TEST_P(PrivacyTableViewControllerTest, TestModelFooterSignedOut) {
  CreateController();
  CheckController();

  EXPECT_EQ(8, NumberOfSections());

  // Testing section index and text of the privacy footer.
  CheckSectionFooter(l10n_util::GetNSString(IDS_IOS_PRIVACY_SIGNED_OUT_FOOTER),
                     /* section= */ NumberOfSections() - 1);
}

// Tests that the Enhanced Safe Browsing Inline Promo is triggered when a
// Privacy & Security Setting is changed.
TEST_P(PrivacyTableViewControllerTest,
       TestInlinePromoTriggerIsMetWhenModifyingPrivacyAndSecuritySettings) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      feature_engagement::kIPHiOSInlineEnhancedSafeBrowsingPromoFeature);
  PrefService* prefService = profile_->GetPrefs();
  feature_engagement::test::MockTracker* tracker =
      static_cast<feature_engagement::test::MockTracker*>(
          feature_engagement::TrackerFactory::GetForProfile(profile_.get()));

  CreateController();
  CheckController();
  EXPECT_CALL(
      *tracker,
      NotifyEvent(
          feature_engagement::events::kEnhancedSafeBrowsingPromoCriterionMet))
      .Times(2);

  prefService->Set(prefs::kIosHandoffToOtherDevices, base::Value(true));
  GetApplicationContext()->GetLocalState()->Set(
      prefs::kBrowserLockdownModeEnabled, base::Value(true));
}

// Tests that Universal Opt Out setting is visible only when eligible and
// feature flags are enabled.
TEST_P(PrivacyTableViewControllerTest, TestUniversalOptOutVisibility) {
  // Hidden when features are enabled but user is ineligible.
  profile_->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEligible, false);
  profile_->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEnabled, false);
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/
        {universal_optout::features::kUniversalOptOut,
         universal_optout::features::kUniversalOptOutExtension,
         universal_optout::features::kUniversalOptOutSettings},
        /*disabled_features=*/{});

    CreateController();
    CheckController();
    EXPECT_FALSE(HasUniversalOptOutItem());
    histogram_tester.ExpectUniqueSample(
        "Privacy.UniversalOptOut.SettingsVisibility", false, 1);
  }

  // Hidden when user is eligible but features are disabled.
  DismissAndResetController();
  profile_->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEligible, true);
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{
            universal_optout::features::kUniversalOptOut,
            universal_optout::features::kUniversalOptOutExtension,
            universal_optout::features::kUniversalOptOutSettings});

    CreateController();
    CheckController();
    EXPECT_FALSE(HasUniversalOptOutItem());
    histogram_tester.ExpectUniqueSample(
        "Privacy.UniversalOptOut.SettingsVisibility", false, 1);
  }

  // When user is eligible and kUniversalOptOut is enabled, but
  // kUniversalOptOutExtension is disabled.
  DismissAndResetController();
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/{universal_optout::features::kUniversalOptOut,
                              universal_optout::features::
                                  kUniversalOptOutSettings},
        /*disabled_features=*/{
            universal_optout::features::kUniversalOptOutExtension});

    CreateController();
    CheckController();
    if (base::ios::IsRunningOnIOS27OrLater()) {
      EXPECT_TRUE(HasUniversalOptOutItem());
    } else {
      EXPECT_FALSE(HasUniversalOptOutItem());
    }
  }

  // Visible when user is eligible and features are enabled (on iOS 18.4+).
  DismissAndResetController();
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/
        {universal_optout::features::kUniversalOptOut,
         universal_optout::features::kUniversalOptOutExtension,
         universal_optout::features::kUniversalOptOutSettings},
        /*disabled_features=*/{});

    CreateController();
    CheckController();
    if (base::ios::IsRunningOnOrLater(18, 4, 0)) {
      EXPECT_TRUE(HasUniversalOptOutItem());
      histogram_tester.ExpectUniqueSample(
          "Privacy.UniversalOptOut.SettingsVisibility", true, 1);
    } else {
      EXPECT_FALSE(HasUniversalOptOutItem());
      histogram_tester.ExpectUniqueSample(
          "Privacy.UniversalOptOut.SettingsVisibility", false, 1);
    }
  }

  // Hidden when eligible and features enabled, but eligibility is forced off.
  DismissAndResetController();
  {
    [[NSUserDefaults standardUserDefaults]
        setInteger:static_cast<NSInteger>(
                       experimental_flags::UniversalOptOutEligibilityOverride::
                           kForcedOff)
            forKey:@"UniversalOptOutEligibilityOverride"];
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/
        {universal_optout::features::kUniversalOptOut,
         universal_optout::features::kUniversalOptOutExtension,
         universal_optout::features::kUniversalOptOutSettings},
        /*disabled_features=*/{});

    CreateController();
    CheckController();
    EXPECT_FALSE(HasUniversalOptOutItem());
    histogram_tester.ExpectUniqueSample(
        "Privacy.UniversalOptOut.SettingsVisibility", false, 1);
    [[NSUserDefaults standardUserDefaults]
        removeObjectForKey:@"UniversalOptOutEligibilityOverride"];
  }

  // Visible when ineligible and features enabled, but eligibility is forced on
  // (on iOS 18.4+).
  DismissAndResetController();
  profile_->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEligible, false);
  {
    [[NSUserDefaults standardUserDefaults]
        setInteger:static_cast<NSInteger>(
                       experimental_flags::UniversalOptOutEligibilityOverride::
                           kForcedOn)
            forKey:@"UniversalOptOutEligibilityOverride"];
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/
        {universal_optout::features::kUniversalOptOut,
         universal_optout::features::kUniversalOptOutExtension,
         universal_optout::features::kUniversalOptOutSettings},
        /*disabled_features=*/{});

    CreateController();
    CheckController();
    if (base::ios::IsRunningOnOrLater(18, 4, 0)) {
      EXPECT_TRUE(HasUniversalOptOutItem());
      histogram_tester.ExpectUniqueSample(
          "Privacy.UniversalOptOut.SettingsVisibility", true, 1);
    } else {
      EXPECT_FALSE(HasUniversalOptOutItem());
      histogram_tester.ExpectUniqueSample(
          "Privacy.UniversalOptOut.SettingsVisibility", false, 1);
    }
    [[NSUserDefaults standardUserDefaults]
        removeObjectForKey:@"UniversalOptOutEligibilityOverride"];
  }
}

// Tests that the Universal Opt-Out item displays an error badge when
// ExtensionService reports a load error.
TEST_P(PrivacyTableViewControllerTest, TestUniversalOptOutErrorBadge) {
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    return;
  }

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {universal_optout::features::kUniversalOptOut,
       universal_optout::features::kUniversalOptOutExtension,
       universal_optout::features::kUniversalOptOutSettings},
      /*disabled_features=*/{});

  profile_->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEligible, true);
  profile_->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEnabled, true);

  CreateController();
  CheckController();

  FakeExtensionService* fake_service = static_cast<FakeExtensionService*>(
      ExtensionServiceFactory::GetForProfile(profile_.get()));
  ASSERT_TRUE(fake_service != nullptr);

  TableViewDetailIconItem* item = GetUniversalOptOutItem();
  ASSERT_TRUE(item != nil);
  EXPECT_TRUE(item.badgeType == BadgeType::kNone);
  EXPECT_NSEQ(item.detailText, l10n_util::GetNSString(IDS_IOS_SETTING_ON));

  // Simulate load error.
  fake_service->SetHasGPCLoadError(true);
  EXPECT_TRUE(item.badgeType == BadgeType::kWarning);
  EXPECT_EQ(item.detailText, nil);

  // Simulate load success / resolved error.
  fake_service->SetHasGPCLoadError(false);
  EXPECT_TRUE(item.badgeType == BadgeType::kNone);
  EXPECT_NSEQ(item.detailText, l10n_util::GetNSString(IDS_IOS_SETTING_ON));

  // Pref change to disabled when there is no error updates detail text to
  // "Off".
  profile_->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEnabled, false);
  EXPECT_TRUE(item.badgeType == BadgeType::kNone);
  EXPECT_NSEQ(item.detailText, l10n_util::GetNSString(IDS_IOS_SETTING_OFF));
}

// Tests that the Universal Opt-Out item is not displayed when the extension
// service is in silent mode even if it reports a load error.
TEST_P(PrivacyTableViewControllerTest,
       TestUniversalOptOutSilentModeNoErrorBadge) {
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    return;
  }

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {universal_optout::features::kUniversalOptOut,
       universal_optout::features::kUniversalOptOutExtension,
       universal_optout::features::kUniversalOptOutExtensionSilent},
      /*disabled_features=*/
      {universal_optout::features::kUniversalOptOutSettings});

  profile_->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEligible, true);
  profile_->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEnabled, true);

  CreateController();
  CheckController();

  FakeExtensionService* fake_service = static_cast<FakeExtensionService*>(
      ExtensionServiceFactory::GetForProfile(profile_.get()));
  ASSERT_TRUE(fake_service != nullptr);

  EXPECT_FALSE(HasUniversalOptOutItem());

  // Simulate load error in silent mode.
  fake_service->SetHasGPCLoadError(true);
  EXPECT_FALSE(HasUniversalOptOutItem());
}

// Tests that the Universal Opt-Out item is not displayed and does not show an
// error badge when kUniversalOptOutSettings is disabled.
TEST_P(PrivacyTableViewControllerTest,
       TestUniversalOptOutSettingsDisabledNoErrorBadge) {
  if (!base::ios::IsRunningOnOrLater(18, 4, 0)) {
    return;
  }

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {universal_optout::features::kUniversalOptOut,
       universal_optout::features::kUniversalOptOutExtension},
      /*disabled_features=*/
      {universal_optout::features::kUniversalOptOutSettings});

  profile_->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEligible, true);
  profile_->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEnabled, true);

  CreateController();
  CheckController();

  FakeExtensionService* fake_service = static_cast<FakeExtensionService*>(
      ExtensionServiceFactory::GetForProfile(profile_.get()));
  ASSERT_TRUE(fake_service != nullptr);

  EXPECT_FALSE(HasUniversalOptOutItem());

  // Simulate load error when settings feature is disabled.
  fake_service->SetHasGPCLoadError(true);
  EXPECT_FALSE(HasUniversalOptOutItem());
}

// Tests that the Lockdown Mode row displays "On" whenever either OS Lockdown
// Mode or Browser Lockdown Mode is enabled, and updates dynamically on changes.
TEST_P(PrivacyTableViewControllerTest,
       TestLockdownModeDetailTextReflectsOSLockdownMode) {
  PrefService* localState = GetApplicationContext()->GetLocalState();
  ASSERT_FALSE(localState->GetBoolean(prefs::kBrowserLockdownModeEnabled));
  ASSERT_FALSE(localState->GetBoolean(prefs::kOSLockdownModeEnabled));

  CreateController();
  CheckController();
  const int lockdownSection = NumberOfSections() - 1;

  // Baseline: both browser and OS Lockdown Mode are disabled -> "Off".
  CheckTextCellTextAndDetailText(
      l10n_util::GetNSString(IDS_IOS_LOCKDOWN_MODE_TITLE),
      l10n_util::GetNSString(IDS_IOS_SETTING_OFF), lockdownSection, 0);

  // Enabling OS Lockdown Mode updates the row dynamically to "On".
  localState->SetBoolean(prefs::kOSLockdownModeEnabled, true);
  CheckTextCellTextAndDetailText(
      l10n_util::GetNSString(IDS_IOS_LOCKDOWN_MODE_TITLE),
      l10n_util::GetNSString(IDS_IOS_SETTING_ON), lockdownSection, 0);

  // Recreating the controller while only OS Lockdown Mode is enabled also shows
  // "On" initially.
  DismissAndResetController();
  CreateController();
  CheckController();
  CheckTextCellTextAndDetailText(
      l10n_util::GetNSString(IDS_IOS_LOCKDOWN_MODE_TITLE),
      l10n_util::GetNSString(IDS_IOS_SETTING_ON), lockdownSection, 0);

  // Disabling OS Lockdown Mode while Browser Lockdown Mode is enabled keeps
  // the row "On", and disabling both returns it to "Off".
  localState->SetBoolean(prefs::kBrowserLockdownModeEnabled, true);
  localState->SetBoolean(prefs::kOSLockdownModeEnabled, false);
  CheckTextCellTextAndDetailText(
      l10n_util::GetNSString(IDS_IOS_LOCKDOWN_MODE_TITLE),
      l10n_util::GetNSString(IDS_IOS_SETTING_ON), lockdownSection, 0);

  localState->SetBoolean(prefs::kBrowserLockdownModeEnabled, false);
  CheckTextCellTextAndDetailText(
      l10n_util::GetNSString(IDS_IOS_LOCKDOWN_MODE_TITLE),
      l10n_util::GetNSString(IDS_IOS_SETTING_OFF), lockdownSection, 0);
}

INSTANTIATE_TEST_SUITE_P(
    PrivacyTableViewControllerTestAllConfigs,
    PrivacyTableViewControllerTest,
    testing::Combine(/*incognitoModeAvailability*/ testing::Values(
                         IncognitoModePrefs::kEnabled,
                         IncognitoModePrefs::kDisabled,
                         IncognitoModePrefs::kForced),
                     /*softLockEnabled*/ testing::Bool()));
}  // namespace
