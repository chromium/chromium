// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/cross_device_signin_promo_manager.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/signin/mock_signin_ui_delegate.h"
#include "chrome/browser/signin/signin_ui_util.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync/base/features.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/fake_device_info_sync_service.h"
#include "components/sync_device_info/fake_device_info_tracker.h"
#include "components/sync_device_info/test_device_info_builder.h"
#include "content/public/test/browser_task_environment.h"
#include "net/base/url_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

using signin_ui_util::MockSigninUiDelegate;

class CrossDeviceSigninPromoManagerTest : public testing::Test {
 public:
  CrossDeviceSigninPromoManagerTest() {
    scoped_feature_list_.InitWithFeatures(
        {switches::kCrossDeviceSigninFromDesktop,
         switches::kCrossDeviceSigninFromDesktopFollowup,
         syncer::kCrossDeviceTabsInAppMenu,
         features::kTabsFromOtherDevicesSidePanel},
        {});
  }
  ~CrossDeviceSigninPromoManagerTest() override = default;

  void SetUp() override {
    profile_ = IdentityTestEnvironmentProfileAdaptor::
        CreateProfileForIdentityTestEnvironment();

    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());

    DeviceInfoSyncServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<syncer::FakeDeviceInfoSyncService>();
        }));

    SyncServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<syncer::TestSyncService>();
        }));
  }

 protected:
  TestingProfile* profile() { return profile_.get(); }

  void FastForwardBy(base::TimeDelta delta) {
    task_environment_.FastForwardBy(delta);
  }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }

  syncer::FakeDeviceInfoTracker* device_info_tracker() {
    auto* service = static_cast<syncer::FakeDeviceInfoSyncService*>(
        DeviceInfoSyncServiceFactory::GetForProfile(profile_.get()));
    return static_cast<syncer::FakeDeviceInfoTracker*>(
        service->GetDeviceInfoTracker());
  }

  syncer::TestSyncService* sync_service() {
    return static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(profile_.get()));
  }

  void SetHistoryAndTabsSyncingPreference(bool enable_sync) {
    auto* user_settings = sync_service()->GetUserSettings();
    user_settings->SetSelectedType(syncer::UserSelectableType::kHistory,
                                   /*is_type_on=*/enable_sync);
    user_settings->SetSelectedType(syncer::UserSelectableType::kTabs,
                                   /*is_type_on=*/enable_sync);
    user_settings->SetSelectedType(syncer::UserSelectableType::kSavedTabGroups,
                                   /*is_type_on=*/enable_sync);
  }

  void SetTabsSyncingPreference(bool enable_sync) {
    sync_service()->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kTabs, /*is_type_on=*/enable_sync);
  }

  void SetBookmarksSyncingPreference(bool enable_sync) {
    sync_service()->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kBookmarks, /*is_type_on=*/enable_sync);
  }

  void SetSyncTypePreference(syncer::UserSelectableType type,
                             bool enable_sync) {
    sync_service()->GetUserSettings()->SetSelectedType(
        type, /*is_type_on=*/enable_sync);
  }

  void AddDevice(
      const std::string& guid,
      bool is_local,
      syncer::DeviceInfo::OsType os_type = syncer::DeviceInfo::OsType::kLinux,
      const std::string& chrome_version = "chrome_version") {
    syncer::TestDeviceInfoBuilder builder(os_type);
    builder.WithGuid(guid)
        .WithChromeVersion(chrome_version)
        .WithLastUpdatedTimestamp(base::Time::Now());
    auto device = builder.Build();
    device_info_tracker()->Add(std::move(device));
    if (is_local) {
      device_info_tracker()->SetLocalCacheGuid(guid);
    }
  }

 private:
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Runs the eligibility checks that are shared by all entry points.
class CrossDeviceSigninPromoManagerEntryPointTest
    : public CrossDeviceSigninPromoManagerTest,
      public testing::WithParamInterface<CrossDeviceSigninPromoEntryPoint> {
 public:
  CrossDeviceSigninPromoEntryPoint entry_point() const { return GetParam(); }

  std::string GetShouldShowResultHistogramName() const {
    return base::StrCat(
        {"Signin.CrossDeviceSigninPromo.ShouldShowResult.",
         GetEntryPointHistogramSuffixForTesting(entry_point())});
  }

  void EnableEntryPointDataTypeRequirement() {
    // Disable all data types by default (`syncer::TestSyncService` enables them
    // all upon creation) and only enable the one required by `entry_point()`.
    sync_service()->GetUserSettings()->SetSelectedTypes(
        /*sync_everything=*/false, {});
    switch (entry_point()) {
      case CrossDeviceSigninPromoEntryPoint::kHistoryPage:
        SetHistoryAndTabsSyncingPreference(/*enable_sync=*/true);
        break;
      case CrossDeviceSigninPromoEntryPoint::kForeignTabs:
        SetTabsSyncingPreference(/*enable_sync=*/true);
        break;
      case CrossDeviceSigninPromoEntryPoint::kBookmarkSave:
        SetBookmarksSyncingPreference(/*enable_sync=*/true);
        break;
      case CrossDeviceSigninPromoEntryPoint::kPasswordSave:
        SetSyncTypePreference(syncer::UserSelectableType::kPasswords,
                              /*enable_sync=*/true);
        break;
      case CrossDeviceSigninPromoEntryPoint::kAddressSave:
        SetSyncTypePreference(syncer::UserSelectableType::kAutofill,
                              /*enable_sync=*/true);
        break;
      case CrossDeviceSigninPromoEntryPoint::kPaymentSave:
        SetSyncTypePreference(syncer::UserSelectableType::kPayments,
                              /*enable_sync=*/true);
        break;
      case CrossDeviceSigninPromoEntryPoint::kProfileMenu:
      case CrossDeviceSigninPromoEntryPoint::kSendTabToSelf:
      case CrossDeviceSigninPromoEntryPoint::kWhatsNewPage:
      case CrossDeviceSigninPromoEntryPoint::kOtherDeviceTabsMenu:
      case CrossDeviceSigninPromoEntryPoint::kTabsFromOtherDevicesSidePanel:
        break;
    }
  }
};

static_assert(
    CrossDeviceSigninPromoEntryPoint::kMaxValue ==
        CrossDeviceSigninPromoEntryPoint::kTabsFromOtherDevicesSidePanel,
    "Add new entry points to the list below.");
INSTANTIATE_TEST_SUITE_P(
    All,
    CrossDeviceSigninPromoManagerEntryPointTest,
    testing::Values(CrossDeviceSigninPromoEntryPoint::kProfileMenu,
                    CrossDeviceSigninPromoEntryPoint::kHistoryPage,
                    CrossDeviceSigninPromoEntryPoint::kSendTabToSelf,
                    CrossDeviceSigninPromoEntryPoint::kWhatsNewPage,
                    CrossDeviceSigninPromoEntryPoint::kForeignTabs,
                    CrossDeviceSigninPromoEntryPoint::kBookmarkSave,
                    CrossDeviceSigninPromoEntryPoint::kPasswordSave,
                    CrossDeviceSigninPromoEntryPoint::kOtherDeviceTabsMenu,
                    CrossDeviceSigninPromoEntryPoint::kAddressSave,
                    CrossDeviceSigninPromoEntryPoint::kPaymentSave,
                    CrossDeviceSigninPromoEntryPoint::
                        kTabsFromOtherDevicesSidePanel),
    [](const testing::TestParamInfo<CrossDeviceSigninPromoEntryPoint>& info) {
      return std::string(GetEntryPointHistogramSuffixForTesting(info.param));
    });

TEST_P(CrossDeviceSigninPromoManagerEntryPointTest,
       ShouldShowPromo_FeatureFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(switches::kCrossDeviceSigninFromDesktop);

  // Setup: Signed in, only local device, required data types enabled.
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  EnableEntryPointDataTypeRequirement();

  // By default, eligibility is still logged when the feature flag is disabled
  // so that study arms can be compared.
  {
    base::HistogramTester histogram_tester;
    EXPECT_FALSE(
        ShouldStartShowingCrossDeviceSigninPromo(entry_point(), profile()));
    histogram_tester.ExpectUniqueSample(
        GetShouldShowResultHistogramName(),
        CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
  }

  // When the eligibility logging kill switch is disabled, nothing is logged.
  {
    base::test::ScopedFeatureList kill_switch;
    kill_switch.InitAndDisableFeature(
        switches::kCrossDeviceSigninPromoEligibilityLogging);
    base::HistogramTester histogram_tester;
    EXPECT_FALSE(
        ShouldStartShowingCrossDeviceSigninPromo(entry_point(), profile()));
    histogram_tester.ExpectTotalCount(GetShouldShowResultHistogramName(), 0);
  }
}

TEST_P(CrossDeviceSigninPromoManagerEntryPointTest, ShouldShowPromo_SignedOut) {
  base::HistogramTester histogram_tester;
  // Setup: User is signed out.
  ASSERT_FALSE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));

  EXPECT_FALSE(
      ShouldStartShowingCrossDeviceSigninPromo(entry_point(), profile()));
  histogram_tester.ExpectUniqueSample(
      GetShouldShowResultHistogramName(),
      CrossDeviceSigninPromoShouldShowResult::kNotSignedIn, 1);
}

TEST_P(CrossDeviceSigninPromoManagerEntryPointTest, ShouldShowPromo_AuthError) {
  base::HistogramTester histogram_tester;
  // Setup: User is signed in but has a persistent error.
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      account_info.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));
  AddDevice("local_device_guid", /*is_local=*/true);
  EnableEntryPointDataTypeRequirement();

  EXPECT_FALSE(
      ShouldStartShowingCrossDeviceSigninPromo(entry_point(), profile()));
  histogram_tester.ExpectUniqueSample(
      GetShouldShowResultHistogramName(),
      CrossDeviceSigninPromoShouldShowResult::kNotSignedIn, 1);
}

TEST_P(CrossDeviceSigninPromoManagerEntryPointTest,
       ShouldShowPromo_HasMobileDevice) {
  base::HistogramTester histogram_tester;
  // Setup: Signed in, local device added, remote device added.
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  AddDevice("remote_device_guid", /*is_local=*/false,
            syncer::DeviceInfo::OsType::kAndroid);
  EnableEntryPointDataTypeRequirement();

  // The What's New page, Send Tab To Self, and Other Device Tabs menu entry
  // points skip the mobile device check, so signed-in users are eligible even
  // if they already have a phone.
  if (entry_point() == CrossDeviceSigninPromoEntryPoint::kWhatsNewPage ||
      entry_point() == CrossDeviceSigninPromoEntryPoint::kSendTabToSelf ||
      entry_point() ==
          CrossDeviceSigninPromoEntryPoint::kOtherDeviceTabsMenu ||
      entry_point() ==
          CrossDeviceSigninPromoEntryPoint::kTabsFromOtherDevicesSidePanel) {
    EXPECT_TRUE(
        ShouldStartShowingCrossDeviceSigninPromo(entry_point(), profile()));
    EXPECT_TRUE(
        ShouldKeepShowingCrossDeviceSigninPromo(entry_point(), profile()));
    histogram_tester.ExpectUniqueSample(
        GetShouldShowResultHistogramName(),
        CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
    return;
  }
  EXPECT_FALSE(
      ShouldStartShowingCrossDeviceSigninPromo(entry_point(), profile()));
  histogram_tester.ExpectUniqueSample(
      GetShouldShowResultHistogramName(),
      CrossDeviceSigninPromoShouldShowResult::kHasMobileDevice, 1);
}

TEST_P(CrossDeviceSigninPromoManagerEntryPointTest,
       ShouldShowPromo_HasMobileDeviceNotSignedInToChrome) {
  base::HistogramTester histogram_tester;
  // Setup: Signed in, local device added, remote mobile device added that is
  // not signed in to Chrome (only signed in to the device).
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  AddDevice("remote_device_guid", /*is_local=*/false,
            syncer::DeviceInfo::OsType::kAndroid, /*chrome_version=*/"");
  EnableEntryPointDataTypeRequirement();

  EXPECT_TRUE(
      ShouldStartShowingCrossDeviceSigninPromo(entry_point(), profile()));
  histogram_tester.ExpectUniqueSample(
      GetShouldShowResultHistogramName(),
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
}

TEST_P(CrossDeviceSigninPromoManagerEntryPointTest,
       ShouldShowPromo_HasOtherDesktopDevices) {
  base::HistogramTester histogram_tester;
  // Setup: Signed in, local device added, remote desktop device added.
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  AddDevice("remote_desktop_guid", /*is_local=*/false,
            syncer::DeviceInfo::OsType::kWindows);
  EnableEntryPointDataTypeRequirement();

  EXPECT_TRUE(
      ShouldStartShowingCrossDeviceSigninPromo(entry_point(), profile()));
  histogram_tester.ExpectUniqueSample(
      GetShouldShowResultHistogramName(),
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
}

TEST_F(CrossDeviceSigninPromoManagerTest, ShouldShowPromoHistorySyncDisabled) {
  base::HistogramTester histogram_tester;
  // Setup: Signed in, only local device, history sync disabled.
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(false);

  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
      CrossDeviceSigninPromoShouldShowResult::kDataTypeNotEnabled, 1);
}

TEST_F(CrossDeviceSigninPromoManagerTest, ShouldShowPromoHistorySyncEnabled) {
  base::HistogramTester histogram_tester;
  // Setup: Signed in, only local device, history sync enabled.
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);

  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       ShouldShowPromoForeignTabsSyncDisabled) {
  base::HistogramTester histogram_tester;
  // Setup: Signed in, only local device, tabs sync disabled.
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetTabsSyncingPreference(false);

  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kForeignTabs, profile()));
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.ForeignTabs",
      CrossDeviceSigninPromoShouldShowResult::kDataTypeNotEnabled, 1);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       ShouldShowPromoForeignTabsSyncEnabled) {
  base::HistogramTester histogram_tester;
  // Setup: Signed in, only local device, tabs sync enabled.
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetTabsSyncingPreference(true);

  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kForeignTabs, profile()));
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.ForeignTabs",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       ShouldShowPromoProfileMenuEntryIgnoreHistorySync) {
  base::HistogramTester histogram_tester;
  // Setup: Signed in, only local device, history sync disabled.
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(false);

  // Profile menu promo should still return true even if history sync is
  // disabled.
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kProfileMenu, profile()));
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.ProfileMenu",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
}

TEST_F(CrossDeviceSigninPromoManagerTest, ShouldShowPromoShownLimitReached) {
  base::HistogramTester histogram_tester;
  // Setup: Signed in, local device, history sync enabled.
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);

  // Show the promo 4 times.
  for (int i = 0; i < 4; ++i) {
    EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
        CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
    OnCrossDeviceSigninPromoShown(
        CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile());
    histogram_tester.ExpectBucketCount(
        "Signin.CrossDeviceSigninPromo.ShownCount.HistoryPage", i + 1, 1);
  }

  // 5th time: still allowed.
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  OnCrossDeviceSigninPromoShown(CrossDeviceSigninPromoEntryPoint::kHistoryPage,
                                profile());
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShownCount.HistoryPage", 5, 1);

  // 6th time: limit reached.
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
      CrossDeviceSigninPromoShouldShowResult::kShownLimitReached, 1);
}

TEST_F(CrossDeviceSigninPromoManagerTest, ShouldShowPromoDismissedCooldown) {
  base::HistogramTester histogram_tester;
  // Setup: Signed in, local device, history sync enabled.
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);

  // Show once.
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  OnCrossDeviceSigninPromoShown(CrossDeviceSigninPromoEntryPoint::kHistoryPage,
                                profile());
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShownCount.HistoryPage", 1, 1);

  // Dismiss it.
  OnCrossDeviceSigninPromoDismissed(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile());
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.DismissedAtShownCount.HistoryPage", 1, 1);

  // Cooldown active: should not show.
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
      CrossDeviceSigninPromoShouldShowResult::kCooldownActive, 1);

  // Fast forward by 6 days: still active.
  FastForwardBy(base::Days(6));
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
      CrossDeviceSigninPromoShouldShowResult::kCooldownActive, 2);

  // Fast forward to 7 days: cooldown expired, allowed to show.
  FastForwardBy(base::Days(1));
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 2);
}

TEST_F(CrossDeviceSigninPromoManagerTest, ShouldShowPromoDismissalLimit) {
  base::HistogramTester histogram_tester;
  // Setup: Signed in, local device, history sync enabled.
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);

  // Show and dismiss.
  OnCrossDeviceSigninPromoShown(CrossDeviceSigninPromoEntryPoint::kHistoryPage,
                                profile());
  OnCrossDeviceSigninPromoDismissed(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile());

  // Wait 7 days.
  FastForwardBy(base::Days(7));
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);

  // Showing it again after the dismissal does not block it.
  OnCrossDeviceSigninPromoShown(CrossDeviceSigninPromoEntryPoint::kHistoryPage,
                                profile());
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));

  // A second dismissal blocks it permanently.
  OnCrossDeviceSigninPromoDismissed(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile());
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
      CrossDeviceSigninPromoShouldShowResult::kDismissalLimitReached, 1);

  // Even after another 7 days.
  FastForwardBy(base::Days(7));
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
      CrossDeviceSigninPromoShouldShowResult::kDismissalLimitReached, 2);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       ProfileMenuPromoIgnoresDismissalLimits) {
  base::HistogramTester histogram_tester;
  // Setup: Signed in, local device, history sync enabled.
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);

  // Show 10 times.
  for (int i = 0; i < 10; ++i) {
    EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
        CrossDeviceSigninPromoEntryPoint::kProfileMenu, profile()));
  }
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.ProfileMenu",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 10);
}

// The eligibility logging tests below cover `kWhatsNewPage` (gated by
// `kCrossDeviceSigninFromDesktopFollowup` and its `whats_new` param) and
// `kHistoryPage` to cover the dismissible promo caps.

TEST_F(CrossDeviceSigninPromoManagerTest,
       EligibilityLogging_ControlArmRecordsResultWithoutWritingPrefs) {
  base::HistogramTester histogram_tester;
  // Setup: Signed in, only local device, history sync enabled.
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);

  // Any write to the signin account prefs (shown count, dismissal, ...) during
  // the triggers would be a side effect.
  int signin_prefs_change_count = 0;
  PrefChangeRegistrar pref_change_registrar;
  pref_change_registrar.Init(profile()->GetPrefs());
  SigninPrefs::ObserveSigninPrefsChanges(
      pref_change_registrar,
      base::BindLambdaForTesting(
          [&signin_prefs_change_count] { ++signin_prefs_change_count; }));

  // What's New entry point disabled via the follow-up feature flag or its
  // `whats_new` parameter: returns false and records `kCanShow` each time.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        switches::kCrossDeviceSigninFromDesktopFollowup);
    EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
        CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, profile()));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        switches::kCrossDeviceSigninFromDesktopFollowup,
        {{"whats_new", "false"}});
    EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
        CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, profile()));
  }
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.WhatsNewPage",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 2);

  // Dismissible entry point in the control arm: triggering repeatedly never
  // advances the caps.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(switches::kCrossDeviceSigninFromDesktop);
    constexpr int kTriggerCount = 6;
    for (int i = 0; i < kTriggerCount; ++i) {
      EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
          CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
    }
    histogram_tester.ExpectUniqueSample(
        "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
        CrossDeviceSigninPromoShouldShowResult::kCanShow, kTriggerCount);
    histogram_tester.ExpectTotalCount(
        "Signin.CrossDeviceSigninPromo.ShownCount.HistoryPage", 0);
  }

  EXPECT_EQ(signin_prefs_change_count, 0);
  SigninPrefs signin_prefs(*profile()->GetPrefs());
  const GaiaId& gaia_id = account_info.GetGaiaId();
  EXPECT_EQ(signin_prefs.GetCrossDevicePromoState(
                gaia_id, SigninPrefs::CrossDevicePromoSurface::kHistory),
            SigninPrefs::CrossDevicePromoState());

  // Sanity check: an actual show is detected by the observer.
  OnCrossDeviceSigninPromoShown(CrossDeviceSigninPromoEntryPoint::kHistoryPage,
                                profile());
  EXPECT_GT(signin_prefs_change_count, 0);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       EligibilityLogging_ControlArmRecordsBlockReason) {
  base::test::ScopedFeatureList control_arm;
  control_arm.InitAndDisableFeature(
      switches::kCrossDeviceSigninFromDesktopFollowup);
  base::HistogramTester histogram_tester;
  // Signed out, entry point disabled (control arm).
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, profile()));
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.WhatsNewPage",
      CrossDeviceSigninPromoShouldShowResult::kNotSignedIn, 1);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       EligibilityLogging_ExperimentArmRecordsBlockReason) {
  base::HistogramTester histogram_tester;
  // Signed out, entry point enabled (experiment arm).
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, profile()));
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.WhatsNewPage",
      CrossDeviceSigninPromoShouldShowResult::kNotSignedIn, 1);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       EligibilityLogging_ExperimentArmRecordsOncePerCall) {
  base::HistogramTester histogram_tester;
  // Setup: Signed in, only local device, history sync enabled.
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);

  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, profile()));
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.WhatsNewPage",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);

  // Dismissible entry point: the caps apply as usual once the promo is shown
  // and dismissed, and each trigger is recorded exactly once.
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  OnCrossDeviceSigninPromoShown(CrossDeviceSigninPromoEntryPoint::kHistoryPage,
                                profile());
  OnCrossDeviceSigninPromoDismissed(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile());
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
      CrossDeviceSigninPromoShouldShowResult::kCooldownActive, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage", 2);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       EligibilityLogging_KillSwitchDisabled) {
  base::test::ScopedFeatureList kill_switch;
  kill_switch.InitAndDisableFeature(
      switches::kCrossDeviceSigninPromoEligibilityLogging);
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);

  {
    // Control arm: nothing is recorded.
    base::test::ScopedFeatureList control_arm;
    control_arm.InitAndDisableFeature(
        switches::kCrossDeviceSigninFromDesktopFollowup);
    base::HistogramTester histogram_tester;
    EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
        CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, profile()));
    histogram_tester.ExpectTotalCount(
        "Signin.CrossDeviceSigninPromo.ShouldShowResult.WhatsNewPage", 0);
  }

  {
    // Experiment arm: recorded as usual.
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
        CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, profile()));
    histogram_tester.ExpectUniqueSample(
        "Signin.CrossDeviceSigninPromo.ShouldShowResult.WhatsNewPage",
        CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
  }
}

// Non-regular profiles can never see the promo: they record
// `kProfileTypeNotEligible` in either arm, so both arms log the same
// population.
TEST_F(CrossDeviceSigninPromoManagerTest,
       EligibilityLogging_OffTheRecordProfileRecordsSameResultInBothArms) {
  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  for (bool entry_point_enabled : {false, true}) {
    SCOPED_TRACE(entry_point_enabled ? "Experiment arm" : "Control arm");
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatureState(
        switches::kCrossDeviceSigninFromDesktopFollowup, entry_point_enabled);
    base::HistogramTester histogram_tester;
    EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
        CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, otr_profile));
    histogram_tester.ExpectUniqueSample(
        "Signin.CrossDeviceSigninPromo.ShouldShowResult.WhatsNewPage",
        CrossDeviceSigninPromoShouldShowResult::kProfileTypeNotEligible, 1);
  }
}

// The Send Tab To Self entry point is gated by the follow-up feature flag. The
// eligibility is still recorded when it is disabled (control arm).
TEST_F(CrossDeviceSigninPromoManagerTest,
       SendTabToSelfRequiresFollowupFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      switches::kCrossDeviceSigninFromDesktopFollowup);
  base::HistogramTester histogram_tester;
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);

  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kSendTabToSelf, profile()));
  EXPECT_FALSE(ShouldKeepShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kSendTabToSelf, profile()));
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.SendTabToSelf",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       WhatsNewPromoIgnoresCapsAndDataTypes) {
  base::HistogramTester histogram_tester;
  // Signed in with only this device. Exhaust the History page promo budget
  // first and then disable History sync to verify What's New is unaffected by
  // either.
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);

  for (int i = 0; i < 5; ++i) {
    OnCrossDeviceSigninPromoShown(
        CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile());
  }
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));

  SetHistoryAndTabsSyncingPreference(false);

  for (int i = 0; i < 10; ++i) {
    EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
        CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, profile()));
  }
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.WhatsNewPage",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 10);
}

TEST_F(CrossDeviceSigninPromoManagerTest, WhatsNewPromoRespectsFeatureFlag) {
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);

  // Shown with the default feature state of this fixture.
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, profile()));

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(switches::kCrossDeviceSigninFromDesktop);
    EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
        CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, profile()));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        switches::kCrossDeviceSigninFromDesktopFollowup);
    EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
        CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, profile()));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        switches::kCrossDeviceSigninFromDesktopFollowup,
        {{"whats_new", "false"}});
    EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
        CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, profile()));
  }
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       OpenSigninToPhoneQrCodeBubble_NoAccountOrWindowDropsBubble) {
  base::HistogramTester histogram_tester;

  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);
  EXPECT_CALL(mock_delegate, ShowCrossDeviceSigninQrBubble).Times(0);

  // Null window drops bubble.
  OpenSigninToPhoneQrCodeBubble(nullptr,
                                CrossDeviceSigninPromoEntryPoint::kHistoryPage,
                                base::DoNothing());
  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble", 0);

  // Signed out drops bubble even if window is present.
  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));
  OpenSigninToPhoneQrCodeBubble(&browser_window,
                                CrossDeviceSigninPromoEntryPoint::kProfileMenu,
                                base::DoNothing());
  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble", 0);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       OpenSigninToPhoneQrCodeBubbleRecordsOpenedMetricAndGeneratesCorrectUrl) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      switches::kCrossDeviceSigninFromDesktop);

  identity_test_env()->MakePrimaryAccountAvailable(
      "user+test@gmail.com", signin::ConsentLevel::kSignin);

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));

  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  // Test ProfileMenu entry point.
  GURL captured_url;
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kProfileMenu, testing::_))
      .WillOnce(testing::SaveArg<1>(&captured_url));

  OpenSigninToPhoneQrCodeBubble(&browser_window,
                                CrossDeviceSigninPromoEntryPoint::kProfileMenu,
                                base::DoNothing());
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble",
      CrossDeviceSigninPromoEntryPoint::kProfileMenu, 1);

  std::string campaign_val;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(captured_url, "ios-campaign", &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceProfileMenu");
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "android-campaign",
                                         &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceProfileMenu");
  std::string email_val;
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "email", &email_val));
  EXPECT_EQ(email_val, "user+test@gmail.com");
  std::string entry_point_id_val;
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "entry_point_id",
                                         &entry_point_id_val));
  EXPECT_EQ(entry_point_id_val, "1");

  // Test HistoryPage entry point.
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kHistoryPage, testing::_))
      .WillOnce(testing::SaveArg<1>(&captured_url));

  OpenSigninToPhoneQrCodeBubble(&browser_window,
                                CrossDeviceSigninPromoEntryPoint::kHistoryPage,
                                base::DoNothing());
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble",
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, 1);

  EXPECT_TRUE(
      net::GetValueForKeyInQuery(captured_url, "ios-campaign", &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceHistoryPage");
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "android-campaign",
                                         &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceHistoryPage");
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "email", &email_val));
  EXPECT_EQ(email_val, "user+test@gmail.com");
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "entry_point_id",
                                         &entry_point_id_val));
  EXPECT_EQ(entry_point_id_val, "1");

  // Test WhatsNewPage entry point.
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, testing::_))
      .WillOnce(testing::SaveArg<1>(&captured_url));

  OpenSigninToPhoneQrCodeBubble(&browser_window,
                                CrossDeviceSigninPromoEntryPoint::kWhatsNewPage,
                                base::DoNothing());
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble",
      CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, 1);

  EXPECT_TRUE(
      net::GetValueForKeyInQuery(captured_url, "ios-campaign", &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceWhatsNew");
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "android-campaign",
                                         &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceWhatsNew");
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "email", &email_val));
  EXPECT_EQ(email_val, "user+test@gmail.com");
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "entry_point_id",
                                         &entry_point_id_val));
  EXPECT_EQ(entry_point_id_val, "1");
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       OpenSigninToPhoneQrCodeBubble_ReplacesExistingCampaignParams) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      switches::kCrossDeviceSigninFromDesktop,
      {{"url",
        "https://www.google.com/"
        "chrome/go-mobile?ios-campaign=old&android-campaign=old"}});

  identity_test_env()->MakePrimaryAccountAvailable(
      "test@gmail.com", signin::ConsentLevel::kSignin);

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));

  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  GURL captured_url;
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kProfileMenu, testing::_))
      .WillOnce(testing::SaveArg<1>(&captured_url));

  OpenSigninToPhoneQrCodeBubble(&browser_window,
                                CrossDeviceSigninPromoEntryPoint::kProfileMenu,
                                base::DoNothing());

  std::string campaign_val;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(captured_url, "ios-campaign", &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceProfileMenu");
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "android-campaign",
                                         &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceProfileMenu");
}

// Verifies that OpenSigninToPhoneQrCodeBubble generates the expected URL with
// the SendTabToSelf campaign and forwards the SendTabToSelf entry point.
TEST_F(CrossDeviceSigninPromoManagerTest,
       OpenSigninToPhoneQrCodeBubble_SendTabToSelf) {
  base::HistogramTester histogram_tester;

  identity_test_env()->MakePrimaryAccountAvailable(
      "user+test@gmail.com", signin::ConsentLevel::kSignin);

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));

  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  GURL captured_url;
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kSendTabToSelf, testing::_))
      .WillOnce(testing::SaveArg<1>(&captured_url));

  OpenSigninToPhoneQrCodeBubble(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kSendTabToSelf,
      base::DoNothing());
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble",
      CrossDeviceSigninPromoEntryPoint::kSendTabToSelf, 1);

  std::string campaign_val;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(captured_url, "ios-campaign", &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceSendTabToSelf");
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "android-campaign",
                                         &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceSendTabToSelf");

  std::string email_val;
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "email", &email_val));
  EXPECT_EQ(email_val, "user+test@gmail.com");
}

// Verifies that OpenSigninToPhoneQrCodeBubble generates the expected URL with
// the ForeignTabs campaign and forwards the ForeignTabs entry point.
TEST_F(CrossDeviceSigninPromoManagerTest,
       OpenSigninToPhoneQrCodeBubble_ForeignTabs) {
  base::HistogramTester histogram_tester;

  identity_test_env()->MakePrimaryAccountAvailable(
      "user+test@gmail.com", signin::ConsentLevel::kSignin);

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));

  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  GURL captured_url;
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kForeignTabs, testing::_))
      .WillOnce(testing::SaveArg<1>(&captured_url));

  OpenSigninToPhoneQrCodeBubble(&browser_window,
                                CrossDeviceSigninPromoEntryPoint::kForeignTabs,
                                base::DoNothing());
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble",
      CrossDeviceSigninPromoEntryPoint::kForeignTabs, 1);

  std::string campaign_val;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(captured_url, "ios-campaign", &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceForeignTabs");
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "android-campaign",
                                         &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceForeignTabs");

  std::string email_val;
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "email", &email_val));
  EXPECT_EQ(email_val, "user+test@gmail.com");
}

// Verifies that OpenSigninToPhoneQrCodeBubble generates the expected URL with
// the OtherDeviceTabsMenu campaign and forwards the OtherDeviceTabsMenu entry
// point.
TEST_F(CrossDeviceSigninPromoManagerTest,
       OpenSigninToPhoneQrCodeBubble_OtherDeviceTabsMenu) {
  base::HistogramTester histogram_tester;

  identity_test_env()->MakePrimaryAccountAvailable(
      "user+test@gmail.com", signin::ConsentLevel::kSignin);

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));

  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  GURL captured_url;
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kOtherDeviceTabsMenu,
                  testing::_))
      .WillOnce(testing::SaveArg<1>(&captured_url));

  OpenSigninToPhoneQrCodeBubble(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kOtherDeviceTabsMenu,
      base::DoNothing());
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble",
      CrossDeviceSigninPromoEntryPoint::kOtherDeviceTabsMenu, 1);

  std::string campaign_val;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(captured_url, "ios-campaign", &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceOtherDeviceTabsMenu");
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "android-campaign",
                                         &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceOtherDeviceTabsMenu");

  std::string email_val;
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "email", &email_val));
  EXPECT_EQ(email_val, "user+test@gmail.com");
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       OpenSigninToPhoneQrCodeBubble_TabsFromOtherDevicesSidePanel) {
  base::HistogramTester histogram_tester;

  identity_test_env()->MakePrimaryAccountAvailable(
      "user+test@gmail.com", signin::ConsentLevel::kSignin);

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));

  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  GURL captured_url;
  EXPECT_CALL(
      mock_delegate,
      ShowCrossDeviceSigninQrBubble(
          &browser_window, testing::_, testing::_,
          CrossDeviceSigninPromoEntryPoint::kTabsFromOtherDevicesSidePanel,
          testing::_))
      .WillOnce(testing::SaveArg<1>(&captured_url));

  OpenSigninToPhoneQrCodeBubble(
      &browser_window,
      CrossDeviceSigninPromoEntryPoint::kTabsFromOtherDevicesSidePanel,
      base::DoNothing());
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble",
      CrossDeviceSigninPromoEntryPoint::kTabsFromOtherDevicesSidePanel, 1);

  std::string campaign_val;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(captured_url, "ios-campaign", &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceTabsFromOtherDevicesSidePanel");
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "android-campaign",
                                         &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceTabsFromOtherDevicesSidePanel");
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       OpenSigninToPhoneQrCodeBubbleFromPromoIsNoOpWhileBubbleIsOpen) {
  base::HistogramTester histogram_tester;
  identity_test_env()->MakePrimaryAccountAvailable(
      "test@gmail.com", signin::ConsentLevel::kSignin);

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));

  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  std::vector<bool> observed_states;
  base::CallbackListSubscription subscription =
      RegisterCrossDeviceSigninPromoBubbleStateCallback(
          profile(), base::BindLambdaForTesting([&](bool is_open) {
            observed_states.push_back(is_open);
          }));

  base::OnceClosure closing_callback;
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kHistoryPage, testing::_))
      .WillOnce(MoveArg<2>(&closing_callback));

  OpenSigninToPhoneQrCodeBubble(&browser_window,
                                CrossDeviceSigninPromoEntryPoint::kHistoryPage,
                                base::DoNothing());
  ASSERT_TRUE(closing_callback);

  bool second_closing_callback_run = false;
  OpenSigninToPhoneQrCodeBubble(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kHistoryPage,
      base::BindLambdaForTesting([&] { second_closing_callback_run = true; }));

  EXPECT_FALSE(second_closing_callback_run);
  EXPECT_TRUE(IsCrossDeviceSigninPromoBubbleOpen(profile()));
  EXPECT_THAT(observed_states, testing::ElementsAre(true));
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble",
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, 1);

  std::move(closing_callback).Run();
  EXPECT_FALSE(IsCrossDeviceSigninPromoBubbleOpen(profile()));
  EXPECT_THAT(observed_states, testing::ElementsAre(true, false));
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       ProfileMenuReopensBubbleWhenAlreadyOpen) {
  base::HistogramTester histogram_tester;
  identity_test_env()->MakePrimaryAccountAvailable(
      "test@gmail.com", signin::ConsentLevel::kSignin);

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));

  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  std::vector<bool> observed_states;
  base::CallbackListSubscription subscription =
      RegisterCrossDeviceSigninPromoBubbleStateCallback(
          profile(), base::BindLambdaForTesting([&](bool is_open) {
            observed_states.push_back(is_open);
          }));

  base::OnceClosure first_bubble_on_closed;
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kHistoryPage, testing::_))
      .WillOnce(MoveArg<2>(&first_bubble_on_closed));

  bool first_closing_callback_run = false;
  OpenSigninToPhoneQrCodeBubble(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kHistoryPage,
      base::BindLambdaForTesting([&] { first_closing_callback_run = true; }));
  ASSERT_TRUE(first_bubble_on_closed);

  base::OnceClosure second_bubble_on_closed;
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kProfileMenu, testing::_))
      .WillOnce(MoveArg<2>(&second_bubble_on_closed));

  bool second_closing_callback_run = false;
  OpenSigninToPhoneQrCodeBubble(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kProfileMenu,
      base::BindLambdaForTesting([&] { second_closing_callback_run = true; }));
  ASSERT_TRUE(second_bubble_on_closed);
  EXPECT_TRUE(IsCrossDeviceSigninPromoBubbleOpen(profile()));
  EXPECT_THAT(observed_states, testing::ElementsAre(true));

  // The replaced bubble is destroyed asynchronously; its destruction must not
  // mark the new bubble as closed.
  std::move(first_bubble_on_closed).Run();
  EXPECT_TRUE(first_closing_callback_run);
  EXPECT_FALSE(second_closing_callback_run);
  EXPECT_TRUE(IsCrossDeviceSigninPromoBubbleOpen(profile()));
  EXPECT_THAT(observed_states, testing::ElementsAre(true));
  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.OpenedQrCodeBubble", 2);

  std::move(second_bubble_on_closed).Run();
  EXPECT_TRUE(second_closing_callback_run);
  EXPECT_FALSE(IsCrossDeviceSigninPromoBubbleOpen(profile()));
  EXPECT_THAT(observed_states, testing::ElementsAre(true, false));
}

TEST_F(CrossDeviceSigninPromoManagerTest, BubbleOpenStateIsPerProfile) {
  identity_test_env()->MakePrimaryAccountAvailable(
      "test@gmail.com", signin::ConsentLevel::kSignin);
  std::unique_ptr<TestingProfile> other_profile =
      TestingProfile::Builder().Build();

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));

  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  base::OnceClosure closing_callback;
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kHistoryPage, testing::_))
      .WillOnce(MoveArg<2>(&closing_callback));

  OpenSigninToPhoneQrCodeBubble(&browser_window,
                                CrossDeviceSigninPromoEntryPoint::kHistoryPage,
                                base::DoNothing());

  EXPECT_TRUE(IsCrossDeviceSigninPromoBubbleOpen(profile()));
  EXPECT_FALSE(IsCrossDeviceSigninPromoBubbleOpen(other_profile.get()));
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       ShouldKeepShowingPromo_IgnoresCapsAndRecordsNoMetrics) {
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);

  for (int i = 0; i < 5; ++i) {
    OnCrossDeviceSigninPromoShown(
        CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile());
  }
  OnCrossDeviceSigninPromoDismissed(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile());
  ASSERT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));

  base::HistogramTester histogram_tester;
  EXPECT_TRUE(ShouldKeepShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage", 0);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       ShouldKeepShowingPromo_FalseWhenNoLongerEligible) {
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);
  ASSERT_TRUE(ShouldKeepShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));

  base::HistogramTester histogram_tester;
  SetHistoryAndTabsSyncingPreference(false);
  EXPECT_FALSE(ShouldKeepShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));

  SetHistoryAndTabsSyncingPreference(true);
  AddDevice("remote_device_guid", /*is_local=*/false,
            syncer::DeviceInfo::OsType::kAndroid);
  EXPECT_FALSE(ShouldKeepShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));

  identity_test_env()->ClearPrimaryAccount();
  EXPECT_FALSE(ShouldKeepShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage", 0);
}

TEST_F(
    CrossDeviceSigninPromoManagerTest,
    MaybeShowCrossDeviceSigninQrPromo_AlreadyOpenDoesNotRecordOrRunCallback) {
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));

  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  base::OnceClosure close_callback;
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kHistoryPage, testing::_))
      .WillOnce(MoveArg<2>(&close_callback));
  ASSERT_TRUE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kHistoryPage));

  base::HistogramTester histogram_tester;
  bool callback_ran = false;
  EXPECT_FALSE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kHistoryPage,
      base::BindLambdaForTesting([&] { callback_ran = true; })));
  EXPECT_FALSE(callback_ran);
  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage", 0);

  std::move(close_callback).Run();
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       GlobalDismissalLimitSuppressesDismissiblePromosOnly) {
  base::HistogramTester histogram_tester;
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);
  const GaiaId gaia_id = account_info.GetGaiaId();
  SigninPrefs signin_prefs(*profile()->GetPrefs());

  // 3 prior dismissals across other surfaces: still allowed.
  signin_prefs.SetCrossDevicePromoState(
      gaia_id, SigninPrefs::CrossDevicePromoSurface::kBookmarkSave,
      {.shown_count = 2, .dismissed_count = 2});
  signin_prefs.SetCrossDevicePromoState(
      gaia_id, SigninPrefs::CrossDevicePromoSurface::kPasswordSave,
      {.shown_count = 1, .dismissed_count = 1});
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));

  // A 4th dismissal reaches the global cap across all surfaces.
  signin_prefs.SetCrossDevicePromoState(
      gaia_id, SigninPrefs::CrossDevicePromoSurface::kAddressSave,
      {.shown_count = 1, .dismissed_count = 1});
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
      CrossDeviceSigninPromoShouldShowResult::kGlobalDismissalLimitReached, 1);

  // Permanent entry points are unaffected by the global cap.
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kProfileMenu, profile()));
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, profile()));
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       GlobalShownLimitAndGlobalCooldownSuppressDismissiblePromosOnly) {
  base::HistogramTester histogram_tester;
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);
  const GaiaId gaia_id = account_info.GetGaiaId();
  SigninPrefs signin_prefs(*profile()->GetPrefs());

  // A dismissal on another surface starts a 7-day cooldown on all surfaces.
  signin_prefs.SetCrossDevicePromoState(
      gaia_id, SigninPrefs::CrossDevicePromoSurface::kPaymentSave,
      {.shown_count = 1,
       .dismissed_count = 1,
       .last_dismissed_time = base::Time::Now()});
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
      CrossDeviceSigninPromoShouldShowResult::kCooldownActive, 1);

  FastForwardBy(base::Days(7));
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));

  // 5 impressions across all surfaces: a 6th impression is still allowed, then
  // the 6-impression global cap suppresses further dismissible promos while
  // leaving permanent entry points unaffected.
  signin_prefs.SetCrossDevicePromoState(
      gaia_id, SigninPrefs::CrossDevicePromoSurface::kBookmarkSave,
      {.shown_count = 4});
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  OnCrossDeviceSigninPromoShown(CrossDeviceSigninPromoEntryPoint::kHistoryPage,
                                profile());

  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
      CrossDeviceSigninPromoShouldShowResult::kGlobalShownLimitReached, 1);

  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kProfileMenu, profile()));
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kWhatsNewPage, profile()));
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       DismissalDuringCooldownCountsOnceAndDoesNotExtendCooldown) {
  base::HistogramTester histogram_tester;
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);

  OnCrossDeviceSigninPromoShown(CrossDeviceSigninPromoEntryPoint::kHistoryPage,
                                profile());
  const base::Time first_dismissal_time = base::Time::Now();
  OnCrossDeviceSigninPromoDismissed(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile());

  // A concurrent dismissal (e.g. from another History tab) a day later is
  // ignored.
  FastForwardBy(base::Days(1));
  OnCrossDeviceSigninPromoDismissed(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile());
  EXPECT_EQ(SigninPrefs(*profile()->GetPrefs())
                .GetCrossDevicePromoState(
                    account_info.GetGaiaId(),
                    SigninPrefs::CrossDevicePromoSurface::kHistory),
            SigninPrefs::CrossDevicePromoState(
                {.shown_count = 1,
                 .dismissed_count = 1,
                 .last_dismissed_time = first_dismissal_time}));
  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.DismissedAtShownCount.HistoryPage", 1);

  // The cooldown still ends 7 days after the first dismissal.
  FastForwardBy(base::Days(6));
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       DismissalDuringOtherSurfaceCooldownIsIgnored) {
  base::HistogramTester histogram_tester;
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);
  const GaiaId gaia_id = account_info.GetGaiaId();
  SigninPrefs signin_prefs(*profile()->GetPrefs());

  // The History page promo card is shown, e.g. in a tab loaded earlier.
  OnCrossDeviceSigninPromoShown(CrossDeviceSigninPromoEntryPoint::kHistoryPage,
                                profile());

  // A dismissal on another surface starts the cooldown on all surfaces.
  const base::Time first_dismissal_time = base::Time::Now();
  signin_prefs.SetCrossDevicePromoState(
      gaia_id, SigninPrefs::CrossDevicePromoSurface::kBookmarkSave,
      {.shown_count = 1,
       .dismissed_count = 1,
       .last_dismissed_time = first_dismissal_time});

  // Dismissing the History card a day later neither counts nor extends the
  // cooldown.
  FastForwardBy(base::Days(1));
  OnCrossDeviceSigninPromoDismissed(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile());
  EXPECT_EQ(signin_prefs.GetCrossDevicePromoState(
                gaia_id, SigninPrefs::CrossDevicePromoSurface::kHistory),
            SigninPrefs::CrossDevicePromoState({.shown_count = 1}));
  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.DismissedAtShownCount.HistoryPage", 0);

  // The cooldown still ends 7 days after the first dismissal.
  FastForwardBy(base::Days(6));
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       MaybeShowCrossDeviceSigninQrPromo_ExplicitVsImplicitClose) {
  base::HistogramTester histogram_tester;
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));

  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  // 1. Implicit close (e.g. window teardown) records an impression but NOT a
  // dismissal.
  base::OnceClosure close_callback;
  base::OnceClosure explicit_dismissal_callback;
  auto capture_callbacks = [&](BrowserWindowInterface*, GURL,
                               base::OnceClosure on_closed,
                               CrossDeviceSigninPromoEntryPoint,
                               base::OnceClosure on_explicit_dismissal) {
    close_callback = std::move(on_closed);
    explicit_dismissal_callback = std::move(on_explicit_dismissal);
  };
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kHistoryPage, testing::_))
      .WillOnce(capture_callbacks);
  EXPECT_TRUE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kHistoryPage));
  std::move(close_callback).Run();

  SigninPrefs signin_prefs(*profile()->GetPrefs());
  const GaiaId gaia_id = account_info.GetGaiaId();
  constexpr auto kHistory = SigninPrefs::CrossDevicePromoSurface::kHistory;
  EXPECT_EQ(signin_prefs.GetCrossDevicePromoState(gaia_id, kHistory),
            SigninPrefs::CrossDevicePromoState({.shown_count = 1}));
  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.DismissedAtShownCount.HistoryPage", 0);

  // 2. Explicit dismissal while still eligible records a dismissal and starts
  // the 7-day cooldown.
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kHistoryPage, testing::_))
      .WillOnce(capture_callbacks);
  EXPECT_TRUE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kHistoryPage));
  ASSERT_TRUE(explicit_dismissal_callback);
  std::move(explicit_dismissal_callback).Run();
  std::move(close_callback).Run();

  EXPECT_EQ(
      signin_prefs.GetCrossDevicePromoState(gaia_id, kHistory).dismissed_count,
      1);
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.DismissedAtShownCount.HistoryPage", 2, 1);
  EXPECT_FALSE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kHistoryPage));

  // 3. After cooldown expires, if the user completes sign-in on mobile before
  // closing the QR bubble with 'X', it is NOT counted as a dismissal.
  FastForwardBy(base::Days(7));
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kHistoryPage, testing::_))
      .WillOnce(capture_callbacks);
  EXPECT_TRUE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kHistoryPage));
  AddDevice("phone_guid", /*is_local=*/false,
            syncer::DeviceInfo::OsType::kAndroid);
  ASSERT_TRUE(explicit_dismissal_callback);
  std::move(explicit_dismissal_callback).Run();
  std::move(close_callback).Run();

  EXPECT_EQ(
      signin_prefs.GetCrossDevicePromoState(gaia_id, kHistory).dismissed_count,
      1);
  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.DismissedAtShownCount.HistoryPage", 1);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       MaybeShowCrossDeviceSigninQrPromo_SynchronousCloseRecordsShownFirst) {
  base::HistogramTester histogram_tester;
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));

  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kHistoryPage, testing::_))
      .WillOnce([](BrowserWindowInterface*, GURL, base::OnceClosure on_closed,
                   CrossDeviceSigninPromoEntryPoint,
                   base::OnceClosure on_explicit_dismissal) {
        std::move(on_explicit_dismissal).Run();
        std::move(on_closed).Run();
      });

  EXPECT_TRUE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kHistoryPage));

  SigninPrefs signin_prefs(*profile()->GetPrefs());
  const SigninPrefs::CrossDevicePromoState state =
      signin_prefs.GetCrossDevicePromoState(
          account_info.GetGaiaId(),
          SigninPrefs::CrossDevicePromoSurface::kHistory);
  EXPECT_EQ(state.shown_count, 1);
  EXPECT_EQ(state.dismissed_count, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.DismissedAtShownCount.HistoryPage", 1, 1);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       BookmarkSavePromo_EligibilityFlagsCapsAndCampaign) {
  base::HistogramTester histogram_tester;
  identity_test_env()->MakePrimaryAccountAvailable(
      "user+test@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);

  // Disabled when bookmarks sync is off.
  SetBookmarksSyncingPreference(false);
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kBookmarkSave, profile()));
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.BookmarkSave",
      CrossDeviceSigninPromoShouldShowResult::kDataTypeNotEnabled, 1);

  // Enabled when bookmarks sync is on.
  SetBookmarksSyncingPreference(true);
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kBookmarkSave, profile()));

  // Respects followup feature flag and `bookmark_save` feature param, while
  // still recording `ShouldShowResult` in the control arm.
  {
    base::test::ScopedFeatureList control_arm;
    control_arm.InitAndDisableFeature(
        switches::kCrossDeviceSigninFromDesktopFollowup);
    EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
        CrossDeviceSigninPromoEntryPoint::kBookmarkSave, profile()));
  }
  {
    base::test::ScopedFeatureList param_disabled;
    param_disabled.InitAndEnableFeatureWithParameters(
        switches::kCrossDeviceSigninFromDesktopFollowup,
        {{"bookmark_save", "false"}});
    EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
        CrossDeviceSigninPromoEntryPoint::kBookmarkSave, profile()));
  }
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.BookmarkSave",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 3);

  // Per-surface impression budget is independent from HistoryPage (up to the
  // 6-impression global cap across all contextual surfaces).
  for (int i = 0; i < 5; ++i) {
    OnCrossDeviceSigninPromoShown(
        CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile());
  }
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));
  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  GURL captured_url;
  base::OnceClosure close_callback;
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kBookmarkSave, testing::_))
      .WillOnce(testing::DoAll(testing::SaveArg<1>(&captured_url),
                               MoveArg<2>(&close_callback)));

  EXPECT_TRUE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kBookmarkSave));

  std::string campaign_val;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(captured_url, "ios-campaign", &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceBookmarkSave");
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "android-campaign",
                                         &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceBookmarkSave");

  std::move(close_callback).Run();
  EXPECT_FALSE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kBookmarkSave));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.BookmarkSave",
      CrossDeviceSigninPromoShouldShowResult::kGlobalShownLimitReached, 1);
}

TEST_F(
    CrossDeviceSigninPromoManagerTest,
    BookmarkSavePromo_TwoExplicitDismissalsCapSurfaceWhilePassiveCloseDoesNot) {
  base::HistogramTester histogram_tester;
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetBookmarksSyncingPreference(true);
  SetHistoryAndTabsSyncingPreference(true);

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));
  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  // 1st save + 1st explicit dismissal starts a 7-day global cooldown across
  // contextual surfaces (`BookmarkSave` and `HistoryPage`).
  base::OnceClosure close_callback;
  base::OnceClosure explicit_dismissal_callback;
  auto capture_callbacks = [&](BrowserWindowInterface*, GURL,
                               base::OnceClosure on_closed,
                               CrossDeviceSigninPromoEntryPoint,
                               base::OnceClosure on_explicit_dismissal) {
    close_callback = std::move(on_closed);
    explicit_dismissal_callback = std::move(on_explicit_dismissal);
  };
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kBookmarkSave, testing::_))
      .WillOnce(capture_callbacks);
  ASSERT_TRUE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kBookmarkSave));
  ASSERT_TRUE(explicit_dismissal_callback);
  std::move(explicit_dismissal_callback).Run();
  std::move(close_callback).Run();

  EXPECT_FALSE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kBookmarkSave));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.BookmarkSave",
      CrossDeviceSigninPromoShouldShowResult::kCooldownActive, 1);
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
      CrossDeviceSigninPromoShouldShowResult::kCooldownActive, 1);

  // After 7 days, 2nd save closed passively (e.g. tab switch or browser
  // teardown) counts only as an impression and does NOT cap `BookmarkSave` or
  // start a cooldown.
  FastForwardBy(base::Days(7));
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kBookmarkSave, testing::_))
      .WillOnce(MoveArg<2>(&close_callback));
  ASSERT_TRUE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kBookmarkSave));
  std::move(close_callback).Run();

  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kBookmarkSave, profile()));

  // 3rd save + 2nd explicit dismissal permanently caps `BookmarkSave`
  // (`kDismissalLimitReached`), while other surfaces remain eligible after the
  // 7-day cooldown.
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kBookmarkSave, testing::_))
      .WillOnce(capture_callbacks);
  ASSERT_TRUE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kBookmarkSave));
  ASSERT_TRUE(explicit_dismissal_callback);
  std::move(explicit_dismissal_callback).Run();
  std::move(close_callback).Run();

  FastForwardBy(base::Days(7));
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kBookmarkSave, profile()));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.BookmarkSave",
      CrossDeviceSigninPromoShouldShowResult::kDismissalLimitReached, 1);
  EXPECT_TRUE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       PasswordSavePromo_EligibilityFlagsCapsAndCampaign) {
  base::HistogramTester histogram_tester;
  identity_test_env()->MakePrimaryAccountAvailable(
      "user+test@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);

  SetSyncTypePreference(syncer::UserSelectableType::kPasswords, false);
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave, profile()));
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.PasswordSave",
      CrossDeviceSigninPromoShouldShowResult::kDataTypeNotEnabled, 1);

  SetSyncTypePreference(syncer::UserSelectableType::kPasswords, true);
  {
    base::test::ScopedFeatureList param_disabled;
    param_disabled.InitAndEnableFeatureWithParameters(
        switches::kCrossDeviceSigninFromDesktopFollowup,
        {{"password_save", "false"}});
    EXPECT_FALSE(IsCrossDeviceSigninPromoEntryPointEnabled(
        CrossDeviceSigninPromoEntryPoint::kPasswordSave));
    {
      base::HistogramTester lookahead_histograms;
      EXPECT_FALSE(CanShowCrossDeviceSigninQrPromo(
          CrossDeviceSigninPromoEntryPoint::kPasswordSave, profile(),
          /*record_metrics=*/false));
      lookahead_histograms.ExpectTotalCount(
          "Signin.CrossDeviceSigninPromo.ShouldShowResult.PasswordSave", 0);
    }
    EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
        CrossDeviceSigninPromoEntryPoint::kPasswordSave, profile()));
  }
  EXPECT_TRUE(IsCrossDeviceSigninPromoEntryPointEnabled(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave));

  // Per-surface impression budget is independent from BookmarkSave (up to the
  // 6-impression global cap across dismissible surfaces).
  SetBookmarksSyncingPreference(true);
  for (int i = 0; i < 5; ++i) {
    OnCrossDeviceSigninPromoShown(
        CrossDeviceSigninPromoEntryPoint::kBookmarkSave, profile());
  }
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kBookmarkSave, profile()));
  {
    base::HistogramTester lookahead_histograms;
    EXPECT_TRUE(CanShowCrossDeviceSigninQrPromo(
        CrossDeviceSigninPromoEntryPoint::kPasswordSave, profile(),
        /*record_metrics=*/false));
    lookahead_histograms.ExpectTotalCount(
        "Signin.CrossDeviceSigninPromo.ShouldShowResult.PasswordSave", 0);
  }

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));
  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  GURL captured_url;
  base::OnceClosure close_callback;
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kPasswordSave, testing::_))
      .WillOnce(testing::DoAll(testing::SaveArg<1>(&captured_url),
                               MoveArg<2>(&close_callback)));

  EXPECT_TRUE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kPasswordSave));
  std::string campaign_val;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(captured_url, "ios-campaign", &campaign_val));
  EXPECT_EQ(campaign_val, "XDevicePasswordSave");
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "android-campaign",
                                         &campaign_val));
  EXPECT_EQ(campaign_val, "XDevicePasswordSave");

  std::move(close_callback).Run();
  EXPECT_FALSE(CanShowCrossDeviceSigninQrPromo(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave, profile(),
      /*record_metrics=*/false));
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave, profile()));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.PasswordSave",
      CrossDeviceSigninPromoShouldShowResult::kGlobalShownLimitReached, 1);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       CanShowCrossDeviceSigninQrPromo_RespectsOpenBubbleAndRecordMetrics) {
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetSyncTypePreference(syncer::UserSelectableType::kPasswords, true);

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));
  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  base::OnceClosure close_callback;
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kPasswordSave, testing::_))
      .WillOnce(MoveArg<2>(&close_callback));
  ASSERT_TRUE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kPasswordSave));

  // With only 1 impression recorded, `kPasswordSave` is blocked strictly by
  // the open bubble, whereas `kProfileMenu` can replace an open bubble.
  base::HistogramTester lookahead_histograms;
  EXPECT_FALSE(CanShowCrossDeviceSigninQrPromo(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave, profile(),
      /*record_metrics=*/false));
  EXPECT_TRUE(CanShowCrossDeviceSigninQrPromo(
      CrossDeviceSigninPromoEntryPoint::kProfileMenu, profile(),
      /*record_metrics=*/false));
  lookahead_histograms.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.PasswordSave", 0);
  lookahead_histograms.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.ProfileMenu", 0);

  // Closing the bubble passively restores eligibility; `record_metrics=false`
  // emits no metrics while the default `record_metrics=true` records
  // `kCanShow`.
  std::move(close_callback).Run();
  EXPECT_TRUE(CanShowCrossDeviceSigninQrPromo(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave, profile(),
      /*record_metrics=*/false));
  lookahead_histograms.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.PasswordSave", 0);
  EXPECT_TRUE(CanShowCrossDeviceSigninQrPromo(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave, profile()));
  lookahead_histograms.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.PasswordSave",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       AddressSavePromo_EligibilityFlagsCapsAndCampaign) {
  base::HistogramTester histogram_tester;
  identity_test_env()->MakePrimaryAccountAvailable(
      "user+test@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);

  SetSyncTypePreference(syncer::UserSelectableType::kAutofill, false);
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kAddressSave, profile()));
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.AddressSave",
      CrossDeviceSigninPromoShouldShowResult::kDataTypeNotEnabled, 1);

  SetSyncTypePreference(syncer::UserSelectableType::kAutofill, true);
  {
    base::test::ScopedFeatureList param_disabled;
    param_disabled.InitAndEnableFeatureWithParameters(
        switches::kCrossDeviceSigninFromDesktopFollowup,
        {{"address_save", "false"}});
    EXPECT_FALSE(IsCrossDeviceSigninPromoEntryPointEnabled(
        CrossDeviceSigninPromoEntryPoint::kAddressSave));
    EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
        CrossDeviceSigninPromoEntryPoint::kAddressSave, profile()));
  }
  EXPECT_TRUE(IsCrossDeviceSigninPromoEntryPointEnabled(
      CrossDeviceSigninPromoEntryPoint::kAddressSave));

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));
  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  GURL captured_url;
  base::OnceClosure close_callback;
  base::OnceClosure explicit_dismissal_callback;
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kAddressSave, testing::_))
      .WillOnce([&](BrowserWindowInterface*, GURL url,
                    base::OnceClosure on_closed,
                    CrossDeviceSigninPromoEntryPoint,
                    base::OnceClosure on_explicit_dismissal) {
        captured_url = std::move(url);
        close_callback = std::move(on_closed);
        explicit_dismissal_callback = std::move(on_explicit_dismissal);
      });

  EXPECT_TRUE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kAddressSave));
  std::string campaign_val;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(captured_url, "ios-campaign", &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceAddressSave");
  EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "android-campaign",
                                         &campaign_val));
  EXPECT_EQ(campaign_val, "XDeviceAddressSave");

  ASSERT_TRUE(explicit_dismissal_callback);
  std::move(explicit_dismissal_callback).Run();
  std::move(close_callback).Run();
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kAddressSave, profile()));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.AddressSave",
      CrossDeviceSigninPromoShouldShowResult::kCooldownActive, 1);

  // After the 7-day cooldown expires, reaching the 6-impression global cap
  // across dismissible surfaces caps `AddressSave` too.
  FastForwardBy(base::Days(7));
  for (int i = 0; i < 5; ++i) {
    OnCrossDeviceSigninPromoShown(
        CrossDeviceSigninPromoEntryPoint::kPasswordSave, profile());
  }
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kAddressSave, profile()));
  histogram_tester.ExpectBucketCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.AddressSave",
      CrossDeviceSigninPromoShouldShowResult::kGlobalShownLimitReached, 1);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       PaymentSavePromo_EligibilityFlagsCapsAndCrossSurfaceGlobalDismissal) {
  base::HistogramTester histogram_tester;
  identity_test_env()->MakePrimaryAccountAvailable(
      "user+test@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);

  SetSyncTypePreference(syncer::UserSelectableType::kPayments, false);
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kPaymentSave, profile()));
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.PaymentSave",
      CrossDeviceSigninPromoShouldShowResult::kDataTypeNotEnabled, 1);

  SetSyncTypePreference(syncer::UserSelectableType::kPayments, true);
  {
    base::test::ScopedFeatureList param_disabled;
    param_disabled.InitAndEnableFeatureWithParameters(
        switches::kCrossDeviceSigninFromDesktopFollowup,
        {{"payment_save", "false"}});
    EXPECT_FALSE(IsCrossDeviceSigninPromoEntryPointEnabled(
        CrossDeviceSigninPromoEntryPoint::kPaymentSave));
    EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
        CrossDeviceSigninPromoEntryPoint::kPaymentSave, profile()));
  }
  EXPECT_TRUE(IsCrossDeviceSigninPromoEntryPointEnabled(
      CrossDeviceSigninPromoEntryPoint::kPaymentSave));

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));
  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  // Explicitly dismiss BookmarkSave, PasswordSave, AddressSave, and PaymentSave
  // once each across 7-day cooldown windows (4 total explicit dismissals across
  // the 4 post-save surfaces).
  SetBookmarksSyncingPreference(true);
  SetSyncTypePreference(syncer::UserSelectableType::kPasswords, true);
  SetSyncTypePreference(syncer::UserSelectableType::kAutofill, true);

  for (CrossDeviceSigninPromoEntryPoint entry_point :
       {CrossDeviceSigninPromoEntryPoint::kBookmarkSave,
        CrossDeviceSigninPromoEntryPoint::kPasswordSave,
        CrossDeviceSigninPromoEntryPoint::kAddressSave,
        CrossDeviceSigninPromoEntryPoint::kPaymentSave}) {
    GURL captured_url;
    base::OnceClosure close_callback;
    base::OnceClosure explicit_dismissal_callback;
    EXPECT_CALL(mock_delegate, ShowCrossDeviceSigninQrBubble(
                                   &browser_window, testing::_, testing::_,
                                   entry_point, testing::_))
        .WillOnce([&](BrowserWindowInterface*, GURL url,
                      base::OnceClosure on_closed,
                      CrossDeviceSigninPromoEntryPoint,
                      base::OnceClosure on_explicit_dismissal) {
          captured_url = std::move(url);
          close_callback = std::move(on_closed);
          explicit_dismissal_callback = std::move(on_explicit_dismissal);
        });

    EXPECT_TRUE(
        MaybeShowCrossDeviceSigninQrPromo(&browser_window, entry_point));
    if (entry_point == CrossDeviceSigninPromoEntryPoint::kPaymentSave) {
      std::string campaign_val;
      EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "ios-campaign",
                                             &campaign_val));
      EXPECT_EQ(campaign_val, "XDevicePaymentSave");
      EXPECT_TRUE(net::GetValueForKeyInQuery(captured_url, "android-campaign",
                                             &campaign_val));
      EXPECT_EQ(campaign_val, "XDevicePaymentSave");
    }
    ASSERT_TRUE(explicit_dismissal_callback);
    std::move(explicit_dismissal_callback).Run();
    std::move(close_callback).Run();
    if (entry_point == CrossDeviceSigninPromoEntryPoint::kBookmarkSave) {
      // Explicit dismissal on one surface starts the 7-day global cooldown
      // across other dismissible surfaces too.
      EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
          CrossDeviceSigninPromoEntryPoint::kPaymentSave, profile()));
      histogram_tester.ExpectBucketCount(
          "Signin.CrossDeviceSigninPromo.ShouldShowResult.PaymentSave",
          CrossDeviceSigninPromoShouldShowResult::kCooldownActive, 1);
    }
    FastForwardBy(base::Days(7));
  }

  // Even after cooldowns expire, all dismissible promos (including HistoryPage)
  // are globally suppressed by the 4-dismissal cap.
  FastForwardBy(base::Days(8));
  SetHistoryAndTabsSyncingPreference(true);
  base::HistogramTester global_cap_histograms;
  EXPECT_FALSE(ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kHistoryPage, profile()));
  global_cap_histograms.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.HistoryPage",
      CrossDeviceSigninPromoShouldShowResult::kGlobalDismissalLimitReached, 1);
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       MaybeShowCrossDeviceSigninQrPromo_PromoClosedCallback) {
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  AddDevice("local_device_guid", /*is_local=*/true);
  SetHistoryAndTabsSyncingPreference(true);

  MockBrowserWindowInterface browser_window;
  EXPECT_CALL(browser_window, GetProfile())
      .WillRepeatedly(testing::Return(profile()));

  MockSigninUiDelegate mock_delegate;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_reset =
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_delegate);

  std::vector<bool> observed_states;
  base::CallbackListSubscription subscription =
      RegisterCrossDeviceSigninPromoBubbleStateCallback(
          profile(), base::BindLambdaForTesting([&](bool is_open) {
            observed_states.push_back(is_open);
          }));

  // 1. Run once when the bubble closes.
  base::OnceClosure promo_bubble_on_closed;
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kHistoryPage, testing::_))
      .WillOnce(MoveArg<2>(&promo_bubble_on_closed));
  int promo_closed_count = 0;
  ASSERT_TRUE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kHistoryPage,
      base::DoNothing(),
      base::BindLambdaForTesting([&] { ++promo_closed_count; })));
  EXPECT_EQ(promo_closed_count, 0);
  std::move(promo_bubble_on_closed).Run();
  EXPECT_EQ(promo_closed_count, 1);

  // 2. Run when the bubble is replaced by a bubble opened from a permanent
  // entry point, without waiting for the new bubble to close.
  observed_states.clear();
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kHistoryPage, testing::_))
      .WillOnce(MoveArg<2>(&promo_bubble_on_closed));
  promo_closed_count = 0;
  ASSERT_TRUE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kHistoryPage,
      base::DoNothing(),
      base::BindLambdaForTesting([&] { ++promo_closed_count; })));

  // Not run if the promo is not shown, e.g. because a bubble is already open.
  bool not_shown_promo_closed_callback_run = false;
  EXPECT_FALSE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kHistoryPage,
      base::DoNothing(), base::BindLambdaForTesting([&] {
        not_shown_promo_closed_callback_run = true;
      })));

  base::OnceClosure profile_menu_bubble_on_closed;
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kProfileMenu, testing::_))
      .WillOnce(MoveArg<2>(&profile_menu_bubble_on_closed));
  OpenSigninToPhoneQrCodeBubble(&browser_window,
                                CrossDeviceSigninPromoEntryPoint::kProfileMenu,
                                base::DoNothing());
  // The replaced bubble is destroyed asynchronously.
  std::move(promo_bubble_on_closed).Run();
  EXPECT_EQ(promo_closed_count, 1);
  // The profile-wide state still reports an open bubble.
  EXPECT_TRUE(IsCrossDeviceSigninPromoBubbleOpen(profile()));
  EXPECT_THAT(observed_states, testing::ElementsAre(true));

  std::move(profile_menu_bubble_on_closed).Run();
  EXPECT_EQ(promo_closed_count, 1);
  EXPECT_FALSE(not_shown_promo_closed_callback_run);
  EXPECT_THAT(observed_states, testing::ElementsAre(true, false));

  // 3. Run before returning if the bubble cannot be created.
  EXPECT_CALL(mock_delegate,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window, testing::_, testing::_,
                  CrossDeviceSigninPromoEntryPoint::kHistoryPage, testing::_))
      .WillOnce([](BrowserWindowInterface*, GURL, base::OnceClosure on_closed,
                   CrossDeviceSigninPromoEntryPoint,
                   base::OnceClosure) { std::move(on_closed).Run(); });
  promo_closed_count = 0;
  EXPECT_TRUE(MaybeShowCrossDeviceSigninQrPromo(
      &browser_window, CrossDeviceSigninPromoEntryPoint::kHistoryPage,
      base::DoNothing(),
      base::BindLambdaForTesting([&] { ++promo_closed_count; })));
  EXPECT_EQ(promo_closed_count, 1);
  EXPECT_FALSE(IsCrossDeviceSigninPromoBubbleOpen(profile()));
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       OtherDeviceTabsMenuRespectsFeatureFlag) {
  EXPECT_TRUE(IsCrossDeviceSigninPromoEntryPointEnabled(
      CrossDeviceSigninPromoEntryPoint::kOtherDeviceTabsMenu));
  {
    base::test::ScopedFeatureList disabled;
    disabled.InitAndDisableFeature(syncer::kCrossDeviceTabsInAppMenu);
    EXPECT_FALSE(IsCrossDeviceSigninPromoEntryPointEnabled(
        CrossDeviceSigninPromoEntryPoint::kOtherDeviceTabsMenu));
  }
  {
    base::test::ScopedFeatureList followup_disabled;
    followup_disabled.InitAndDisableFeature(
        switches::kCrossDeviceSigninFromDesktopFollowup);
    EXPECT_TRUE(IsCrossDeviceSigninPromoEntryPointEnabled(
        CrossDeviceSigninPromoEntryPoint::kOtherDeviceTabsMenu));
  }
}

TEST_F(CrossDeviceSigninPromoManagerTest,
       TabsFromOtherDevicesSidePanelRespectsFeatureFlag) {
  EXPECT_TRUE(IsCrossDeviceSigninPromoEntryPointEnabled(
      CrossDeviceSigninPromoEntryPoint::kTabsFromOtherDevicesSidePanel));
  {
    base::test::ScopedFeatureList disabled;
    disabled.InitAndDisableFeature(features::kTabsFromOtherDevicesSidePanel);
    EXPECT_FALSE(IsCrossDeviceSigninPromoEntryPointEnabled(
        CrossDeviceSigninPromoEntryPoint::kTabsFromOtherDevicesSidePanel));
  }
  {
    base::test::ScopedFeatureList followup_disabled;
    followup_disabled.InitAndDisableFeature(
        switches::kCrossDeviceSigninFromDesktopFollowup);
    EXPECT_TRUE(IsCrossDeviceSigninPromoEntryPointEnabled(
        CrossDeviceSigninPromoEntryPoint::kTabsFromOtherDevicesSidePanel));
  }
}
