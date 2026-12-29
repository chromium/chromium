// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/remote_tabs_menu_util.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/metrics/field_trial.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/features.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/fake_device_info_sync_service.h"
#include "components/sync_device_info/fake_device_info_tracker.h"
#include "components/sync_device_info/test_device_info_builder.h"
#include "components/sync_sessions/fake_open_tabs_ui_delegate.h"
#include "components/sync_sessions/fake_session_sync_service.h"
#include "components/sync_sessions/mock_open_tabs_ui_delegate.h"
#include "components/sync_sessions/mock_session_sync_service.h"
#include "components/sync_sessions/open_tabs_ui_delegate.h"
#include "components/sync_sessions/session_sync_prefs.h"
#include "components/sync_sessions/synced_session.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

namespace remote_tabs_menu_util {
namespace {

using DeviceInfo = syncer::DeviceInfo;

constexpr char kModelNameHygieneHistogram[] =
    "Sync.CrossDeviceTabsInAppMenu.ModelNameHygiene";

constexpr char kNamingTrialName[] = "CrossDeviceTabsNamingTrial";

void ExpectIneligible(Profile* profile) {
  base::HistogramTester histogram_tester;
  EXPECT_EQ(GetOtherDeviceTabsMenuOverride(profile), std::nullopt);
  histogram_tester.ExpectTotalCount(kModelNameHygieneHistogram, 0);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kNamingTrialName));
}

class RemoteTabsMenuUtilTest : public testing::Test {
 protected:
  void Init(const std::vector<base::test::FeatureRef>& enabled_features,
            const std::vector<base::test::FeatureRef>& disabled_features = {}) {
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
    CreateEnvironmentAndProfile();
  }

  void InitDeviceModelVariant() {
    feature_list_.InitWithFeaturesAndParameters(
        {{syncer::kCrossDeviceTabsInAppMenu, {}},
         {syncer::kCrossDeviceTabsInAppMenuNaming,
          {{"variant", "device_model"}}}},
        {});
    CreateEnvironmentAndProfile();
  }

  void InitWithNamingTrial(bool base_feature_enabled = true,
                           bool naming_feature_enabled = true,
                           bool visibility_settings_enabled = false) {
    // Scope `CreateFieldTrial()` to this test before `InitFromCommandLine()`
    // binds the naming feature to it (including when disabled).
    trial_list_guard_.InitWithFeatureStates(
        {{syncer::kCrossDeviceTabsInAppMenu, base_feature_enabled},
         {syncer::kDeviceTabVisibilitySettings, visibility_settings_enabled}});
    ASSERT_NE(base::FieldTrialList::CreateFieldTrial(kNamingTrialName, "Group"),
              nullptr);
    const std::string naming_entry =
        std::string(syncer::kCrossDeviceTabsInAppMenuNaming.name) + "<" +
        kNamingTrialName;
    if (naming_feature_enabled) {
      feature_list_.InitFromCommandLine(naming_entry, "");
    } else {
      feature_list_.InitFromCommandLine("", naming_entry);
    }
    CreateEnvironmentAndProfile();
    ASSERT_FALSE(base::FieldTrialList::IsTrialActive(kNamingTrialName));
  }

  TestingProfile* profile() { return profile_.get(); }

  syncer::TestSyncService* sync_service() {
    return static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(profile_.get()));
  }

  sync_sessions::FakeSessionSyncService* session_sync_service() {
    return static_cast<sync_sessions::FakeSessionSyncService*>(
        SessionSyncServiceFactory::GetForProfile(profile_.get()));
  }

  sync_sessions::FakeOpenTabsUIDelegate* open_tabs() {
    return session_sync_service()->GetOpenTabsUIDelegate();
  }

  syncer::FakeDeviceInfoTracker* device_info_tracker() {
    return static_cast<syncer::FakeDeviceInfoSyncService*>(
               DeviceInfoSyncServiceFactory::GetForProfile(profile_.get()))
        ->GetDeviceInfoTracker();
  }

  void AddSession(const std::string& tag, DeviceInfo::FormFactor form_factor) {
    sync_sessions::SyncedSession* session = open_tabs()->AddForeignSession(tag);
    session->SetSessionName(tag);
    session->SetDeviceTypeAndFormFactor(DeviceInfo::DeviceType::kUnset,
                                        form_factor);
    open_tabs()->AddTabToForeignSession(tag, GURL("https://example.com/"));
  }

  void AddDeviceInfo(
      const std::string& guid,
      DeviceInfo::OsType os_type,
      DeviceInfo::FormFactor form_factor,
      std::optional<std::string> server_model_name,
      syncer::DataTypeSet interested_types = syncer::DataTypeSet::All()) {
    device_info_tracker()->Add(
        syncer::TestDeviceInfoBuilder(os_type)
            .WithGuid(guid)
            .WithClientName("Remote Device")
            .WithFormFactor(form_factor)
            .WithInterestedDataTypes(interested_types)
            .WithServerDeterminedModelName(server_model_name)
            .Build());
  }

  // Called alongside `DeleteForeignSession()` in loops so prior `DeviceInfo`
  // entries do not linger across iterations.
  void RemoveDeviceInfo(const std::string& guid) {
    const DeviceInfo* device = device_info_tracker()->GetChromeDeviceInfo(guid);
    ASSERT_NE(device, nullptr);
    device_info_tracker()->Remove(device);
  }

 private:
  void CreateEnvironmentAndProfile() {
    task_environment_.emplace();
    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        SyncServiceFactory::GetInstance(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<syncer::TestSyncService>();
            }));
    builder.AddTestingFactory(
        SessionSyncServiceFactory::GetInstance(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<sync_sessions::FakeSessionSyncService>();
            }));
    builder.AddTestingFactory(
        DeviceInfoSyncServiceFactory::GetInstance(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<syncer::FakeDeviceInfoSyncService>();
            }));
    profile_ = builder.Build();
    // Default to syncing so tests without inserted `DeviceInfo` entries still
    // reach downstream checks; tests for non-syncing override this to false.
    device_info_tracker()->SetIsSyncingOverride(true);
    signin::MakePrimaryAccountAvailable(
        IdentityManagerFactory::GetForProfile(profile_.get()),
        "test@example.com", signin::ConsentLevel::kSignin);
  }

  // Declared before `task_environment_` and `profile_` so feature state is
  // initialized before background threads start and destroyed after they stop.
  base::test::ScopedFeatureList trial_list_guard_;
  base::test::ScopedFeatureList feature_list_;
  std::optional<content::BrowserTaskEnvironment> task_environment_;
  std::unique_ptr<TestingProfile> profile_;
};

TEST_F(RemoteTabsMenuUtilTest, OverrideDisabledWhenBaseFeatureOff) {
  InitWithNamingTrial(/*base_feature_enabled=*/false);
  AddSession("phone", DeviceInfo::FormFactor::kPhone);
  AddDeviceInfo("phone", DeviceInfo::OsType::kAndroid,
                DeviceInfo::FormFactor::kPhone, "Pixel 9");

  ExpectIneligible(profile());
}

TEST_F(RemoteTabsMenuUtilTest, ControlActivatesTrialWithoutOverrideOrHygiene) {
  InitWithNamingTrial(/*base_feature_enabled=*/true,
                      /*naming_feature_enabled=*/false);
  ExpectIneligible(profile());

  AddSession("phone", DeviceInfo::FormFactor::kPhone);
  AddDeviceInfo("phone", DeviceInfo::OsType::kAndroid,
                DeviceInfo::FormFactor::kPhone, "Pixel 9");

  base::HistogramTester histogram_tester;
  EXPECT_EQ(GetOtherDeviceTabsMenuOverride(profile()), std::nullopt);
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(kNamingTrialName));
  histogram_tester.ExpectTotalCount(kModelNameHygieneHistogram, 0);
}

TEST_F(RemoteTabsMenuUtilTest, IneligibleWhenProfileNull) {
  InitWithNamingTrial();
  ExpectIneligible(nullptr);
}

TEST_F(RemoteTabsMenuUtilTest, NamingTrialActivatesAfterHistorySyncEnabled) {
  InitWithNamingTrial();
  AddSession("phone", DeviceInfo::FormFactor::kPhone);
  sync_service()->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kTabs, false);
  sync_service()->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, false);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  ASSERT_EQ(GetOtherDeviceTabsMenuState(profile()),
            OtherDeviceTabsMenuState::kHistorySyncOff);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
  ExpectIneligible(profile());

  sync_service()->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kTabs, true);
  sync_service()->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, true);
  ASSERT_EQ(GetOtherDeviceTabsMenuState(profile()),
            OtherDeviceTabsMenuState::kShowingTabs);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(kNamingTrialName));
  EXPECT_TRUE(GetOtherDeviceTabsMenuOverride(profile()).has_value());
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(kNamingTrialName));
}

TEST_F(RemoteTabsMenuUtilTest, IneligibleWhenOpenTabsDelegateNull) {
  InitWithNamingTrial();
  AddSession("phone", DeviceInfo::FormFactor::kPhone);
  session_sync_service()->SetOpenTabsUIDelegateEnabled(false);

  ExpectIneligible(profile());
}

TEST_F(RemoteTabsMenuUtilTest, IneligibleWhenDeviceInfoNotSyncing) {
  InitWithNamingTrial();
  AddSession("phone", DeviceInfo::FormFactor::kPhone);
  AddDeviceInfo("phone", DeviceInfo::OsType::kAndroid,
                DeviceInfo::FormFactor::kPhone, "Pixel 9");
  device_info_tracker()->SetIsSyncingOverride(false);

  ExpectIneligible(profile());
}

TEST_F(RemoteTabsMenuUtilTest, IneligibleWhenZeroOrMultipleVisibleDevices) {
  InitWithNamingTrial();
  ExpectIneligible(profile());

  AddSession("phone1", DeviceInfo::FormFactor::kPhone);
  AddSession("phone2", DeviceInfo::FormFactor::kPhone);
  ExpectIneligible(profile());
}

TEST_F(RemoteTabsMenuUtilTest,
       IneligibleWhenOneSupportedAndOneUnsupportedFormFactor) {
  Init({syncer::kCrossDeviceTabsInAppMenu,
        syncer::kCrossDeviceTabsInAppMenuNaming});
  AddSession("phone", DeviceInfo::FormFactor::kPhone);
  AddSession("tv", DeviceInfo::FormFactor::kTv);

  base::HistogramTester histogram_tester;
  EXPECT_EQ(GetOtherDeviceTabsMenuOverride(profile()), std::nullopt);
  histogram_tester.ExpectTotalCount(kModelNameHygieneHistogram, 0);
}

TEST_F(RemoteTabsMenuUtilTest, EligibleWhenOneVisibleAndOneHiddenSession) {
  Init({syncer::kCrossDeviceTabsInAppMenu,
        syncer::kCrossDeviceTabsInAppMenuNaming,
        syncer::kDeviceTabVisibilitySettings});
  AddSession("visible_phone", DeviceInfo::FormFactor::kPhone);
  AddSession("hidden_tablet", DeviceInfo::FormFactor::kTablet);
  sync_sessions::SessionSyncPrefs(profile()->GetPrefs())
      .SetSessionVisibility("hidden_tablet",
                            sync_sessions::SessionVisibility::kHidden);

  std::optional<OtherDeviceTabsMenuOverride> result =
      GetOtherDeviceTabsMenuOverride(profile());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->text,
            l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MENU_PHONE));
  EXPECT_EQ(result->icon,
            GetDeviceFormFactorIcon(DeviceInfo::FormFactor::kPhone));
}

TEST_F(RemoteTabsMenuUtilTest,
       EligibleWhenOneVisibleAndOneHiddenHistorySyncOffDevice) {
  Init({syncer::kCrossDeviceTabsInAppMenu,
        syncer::kCrossDeviceTabsInAppMenuNaming,
        syncer::kDeviceTabVisibilitySettings});
  AddSession("visible_phone", DeviceInfo::FormFactor::kPhone);
  AddDeviceInfo("hidden_off", DeviceInfo::OsType::kAndroid,
                DeviceInfo::FormFactor::kTablet, "Pixel Tablet",
                {syncer::BOOKMARKS});
  sync_sessions::SessionSyncPrefs(profile()->GetPrefs())
      .SetSessionVisibility("hidden_off",
                            sync_sessions::SessionVisibility::kHidden);

  std::optional<OtherDeviceTabsMenuOverride> result =
      GetOtherDeviceTabsMenuOverride(profile());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->text,
            l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MENU_PHONE));
}

TEST_F(RemoteTabsMenuUtilTest, IneligibleWhenAllRemoteDevicesHidden) {
  InitWithNamingTrial(/*base_feature_enabled=*/true,
                      /*naming_feature_enabled=*/true,
                      /*visibility_settings_enabled=*/true);
  AddSession("hidden_phone", DeviceInfo::FormFactor::kPhone);
  AddDeviceInfo("hidden_phone", DeviceInfo::OsType::kAndroid,
                DeviceInfo::FormFactor::kPhone, "Pixel 9");
  sync_sessions::SessionSyncPrefs prefs(profile()->GetPrefs());
  prefs.SetSessionVisibility("hidden_phone",
                             sync_sessions::SessionVisibility::kHidden);
  EXPECT_EQ(GetOtherDeviceTabsMenuState(profile()),
            OtherDeviceTabsMenuState::kAllDevicesHidden);
  EXPECT_TRUE(ShouldShowOtherDeviceTabsMenuItem(profile()));
  ExpectIneligible(profile());

  AddDeviceInfo("hidden_off", DeviceInfo::OsType::kAndroid,
                DeviceInfo::FormFactor::kTablet, "Pixel Tablet",
                {syncer::BOOKMARKS});
  prefs.SetSessionVisibility("hidden_off",
                             sync_sessions::SessionVisibility::kHidden);
  EXPECT_EQ(GetOtherDeviceTabsMenuState(profile()),
            OtherDeviceTabsMenuState::kAllDevicesHidden);
  EXPECT_TRUE(ShouldShowOtherDeviceTabsMenuItem(profile()));
  ExpectIneligible(profile());

  // A sole hidden history-sync-off device also yields `kAllDevicesHidden`.
  open_tabs()->DeleteForeignSession("hidden_phone");
  RemoveDeviceInfo("hidden_phone");
  EXPECT_EQ(GetOtherDeviceTabsMenuState(profile()),
            OtherDeviceTabsMenuState::kAllDevicesHidden);
  EXPECT_TRUE(ShouldShowOtherDeviceTabsMenuItem(profile()));
  ExpectIneligible(profile());
}

TEST_F(RemoteTabsMenuUtilTest,
       BaseMenuStateTakesPrecedenceOverAllDevicesHidden) {
  Init({syncer::kCrossDeviceTabsInAppMenu,
        syncer::kDeviceTabVisibilitySettings});
  AddSession("hidden_phone", DeviceInfo::FormFactor::kPhone);
  sync_sessions::SessionSyncPrefs(profile()->GetPrefs())
      .SetSessionVisibility("hidden_phone",
                            sync_sessions::SessionVisibility::kHidden);
  ASSERT_EQ(GetOtherDeviceTabsMenuState(profile()),
            OtherDeviceTabsMenuState::kAllDevicesHidden);

  sync_service()->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kTabs, false);
  sync_service()->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, false);
  EXPECT_EQ(GetOtherDeviceTabsMenuState(profile()),
            BUILDFLAG(ENABLE_DICE_SUPPORT)
                ? OtherDeviceTabsMenuState::kHistorySyncOff
                : OtherDeviceTabsMenuState::kHidden);
  EXPECT_EQ(ShouldShowOtherDeviceTabsMenuItem(profile()),
            BUILDFLAG(ENABLE_DICE_SUPPORT));

  sync_service()->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kTabs, true);
  sync_service()->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, true);
  ASSERT_EQ(GetOtherDeviceTabsMenuState(profile()),
            OtherDeviceTabsMenuState::kAllDevicesHidden);

  sync_service()->SetPassphraseRequired();
  EXPECT_EQ(GetOtherDeviceTabsMenuState(profile()),
            OtherDeviceTabsMenuState::kHidden);
  EXPECT_FALSE(ShouldShowOtherDeviceTabsMenuItem(profile()));
}

TEST_F(RemoteTabsMenuUtilTest, NotAllDevicesHiddenWhenOpenTabsDelegateNull) {
  Init({syncer::kCrossDeviceTabsInAppMenu,
        syncer::kDeviceTabVisibilitySettings});
  AddDeviceInfo("hidden_off", DeviceInfo::OsType::kAndroid,
                DeviceInfo::FormFactor::kTablet, "Pixel Tablet",
                {syncer::BOOKMARKS});
  sync_sessions::SessionSyncPrefs(profile()->GetPrefs())
      .SetSessionVisibility("hidden_off",
                            sync_sessions::SessionVisibility::kHidden);
  ASSERT_EQ(GetOtherDeviceTabsMenuState(profile()),
            OtherDeviceTabsMenuState::kAllDevicesHidden);

  // While foreign sessions are unavailable during loading, a hidden
  // history-sync-off device must not trigger `kAllDevicesHidden`.
  session_sync_service()->SetOpenTabsUIDelegateEnabled(false);
  EXPECT_EQ(GetOtherDeviceTabsMenuState(profile()),
            OtherDeviceTabsMenuState::kShowingTabs);
}

TEST_F(RemoteTabsMenuUtilTest, EligibleWhenSoleZeroTabSession) {
  Init({syncer::kCrossDeviceTabsInAppMenu,
        syncer::kCrossDeviceTabsInAppMenuNaming,
        syncer::kDeviceTabVisibilitySettings});
  sync_sessions::SyncedSession empty_phone;
  empty_phone.SetSessionTag("empty_phone");
  empty_phone.SetSessionName("empty_phone");
  empty_phone.SetDeviceTypeAndFormFactor(DeviceInfo::DeviceType::kUnset,
                                         DeviceInfo::FormFactor::kPhone);

  // `FakeOpenTabsUIDelegate::GetAllForeignSessions()` ignores its filter, so
  // use a mock to verify `kAll` is requested once with visibility enabled.
  testing::StrictMock<sync_sessions::MockOpenTabsUIDelegate> mock_open_tabs;
  EXPECT_CALL(
      mock_open_tabs,
      GetAllForeignSessions(
          sync_sessions::OpenTabsUIDelegate::ForeignSessionFilter::kAll))
      .WillOnce(testing::Return(
          std::vector<const sync_sessions::SyncedSession*>{&empty_phone}));
  auto* mock_session_sync_service =
      SessionSyncServiceFactory::GetInstance()->SetTestingSubclassFactoryAndUse(
          profile(), base::BindOnce([](content::BrowserContext*) {
            return std::make_unique<
                testing::NiceMock<sync_sessions::MockSessionSyncService>>();
          }));
  ON_CALL(*mock_session_sync_service, GetOpenTabsUIDelegate())
      .WillByDefault(testing::Return(&mock_open_tabs));

  std::optional<OtherDeviceTabsMenuOverride> result =
      GetOtherDeviceTabsMenuOverride(profile());
  // Clear the pointer before stack-local `mock_open_tabs` is destroyed.
  ON_CALL(*mock_session_sync_service, GetOpenTabsUIDelegate())
      .WillByDefault(testing::Return(nullptr));
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->text,
            l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MENU_PHONE));
}

TEST_F(RemoteTabsMenuUtilTest, EligibleWhenSoleRemoteHistorySyncOffDevice) {
  InitDeviceModelVariant();
  AddDeviceInfo("off_phone", DeviceInfo::OsType::kAndroid,
                DeviceInfo::FormFactor::kPhone, "Pixel 9", {syncer::BOOKMARKS});

  base::HistogramTester histogram_tester;
  std::optional<OtherDeviceTabsMenuOverride> result =
      GetOtherDeviceTabsMenuOverride(profile());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->text,
            l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_MENU_DEVICE_MODEL,
                                       u"Pixel 9"));
  EXPECT_EQ(result->icon,
            GetDeviceFormFactorIcon(DeviceInfo::FormFactor::kPhone));
  histogram_tester.ExpectUniqueSample(
      kModelNameHygieneHistogram,
      CrossDeviceTabsModelNameHygiene::kCleanModelName, 1);
}

TEST_F(RemoteTabsMenuUtilTest,
       IneligibleWhenOneSyncingAndOneHistorySyncOffDevice) {
  Init({syncer::kCrossDeviceTabsInAppMenu,
        syncer::kCrossDeviceTabsInAppMenuNaming});
  AddSession("syncing_phone", DeviceInfo::FormFactor::kPhone);
  AddDeviceInfo("off_tablet", DeviceInfo::OsType::kAndroid,
                DeviceInfo::FormFactor::kTablet, "Pixel Tablet",
                {syncer::BOOKMARKS});

  base::HistogramTester histogram_tester;
  EXPECT_EQ(GetOtherDeviceTabsMenuOverride(profile()), std::nullopt);
  histogram_tester.ExpectTotalCount(kModelNameHygieneHistogram, 0);
}

TEST_F(RemoteTabsMenuUtilTest, IneligibleForUnsupportedFormFactors) {
  InitWithNamingTrial();
  for (DeviceInfo::FormFactor form_factor :
       {DeviceInfo::FormFactor::kUnknown, DeviceInfo::FormFactor::kAutomotive,
        DeviceInfo::FormFactor::kWearable, DeviceInfo::FormFactor::kTv}) {
    AddSession("device", form_factor);
    ExpectIneligible(profile());
    open_tabs()->DeleteForeignSession("device");
  }
}

TEST_F(RemoteTabsMenuUtilTest, FallsBackToDeviceInfoFormFactorWhenUnknown) {
  Init({syncer::kCrossDeviceTabsInAppMenu,
        syncer::kCrossDeviceTabsInAppMenuNaming});
  AddSession("phone", DeviceInfo::FormFactor::kUnknown);
  AddDeviceInfo("phone", DeviceInfo::OsType::kAndroid,
                DeviceInfo::FormFactor::kPhone, "Pixel 9");

  std::optional<OtherDeviceTabsMenuOverride> result =
      GetOtherDeviceTabsMenuOverride(profile());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->text,
            l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MENU_PHONE));
}

TEST_F(RemoteTabsMenuUtilTest, FormFactorVariantForSupportedFormFactors) {
  // Default parameter when `kCrossDeviceTabsInAppMenuNaming` is enabled is
  // `kFormFactor`.
  Init({syncer::kCrossDeviceTabsInAppMenu,
        syncer::kCrossDeviceTabsInAppMenuNaming});
  static constexpr struct {
    const char* guid;
    DeviceInfo::FormFactor form_factor;
    int expected_string_id;
  } kCases[] = {
      {"phone", DeviceInfo::FormFactor::kPhone,
       IDS_OTHER_DEVICE_TABS_MENU_PHONE},
      {"tablet", DeviceInfo::FormFactor::kTablet,
       IDS_OTHER_DEVICE_TABS_MENU_TABLET},
      {"desktop", DeviceInfo::FormFactor::kDesktop,
       IDS_OTHER_DEVICE_TABS_MENU_COMPUTER},
  };

  for (const auto& test_case : kCases) {
    AddSession(test_case.guid, test_case.form_factor);
    AddDeviceInfo(test_case.guid, DeviceInfo::OsType::kAndroid,
                  test_case.form_factor, "Pixel 9");
    base::HistogramTester histogram_tester;
    std::optional<OtherDeviceTabsMenuOverride> result =
        GetOtherDeviceTabsMenuOverride(profile());
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->text,
              l10n_util::GetStringUTF16(test_case.expected_string_id));
    EXPECT_EQ(result->icon, GetDeviceFormFactorIcon(test_case.form_factor));
    histogram_tester.ExpectTotalCount(kModelNameHygieneHistogram, 0);
    open_tabs()->DeleteForeignSession(test_case.guid);
    RemoveDeviceInfo(test_case.guid);
  }
}

TEST_F(RemoteTabsMenuUtilTest, DeviceModelVariantCleanModelNames) {
  InitDeviceModelVariant();
  static constexpr struct {
    const char* guid;
    DeviceInfo::OsType os_type;
    DeviceInfo::FormFactor form_factor;
    const char* raw_model_name;
    const char16_t* expected_model_name;
  } kCases[] = {
      {"android", DeviceInfo::OsType::kAndroid, DeviceInfo::FormFactor::kPhone,
       "Pixel 9", u"Pixel 9"},
      {"ios", DeviceInfo::OsType::kIOS, DeviceInfo::FormFactor::kPhone,
       "iPhone 16", u"iPhone 16"},
      {"mac", DeviceInfo::OsType::kMac, DeviceInfo::FormFactor::kDesktop,
       "MacBook Pro", u"MacBook Pro"},
      {"non_ascii", DeviceInfo::OsType::kAndroid,
       DeviceInfo::FormFactor::kPhone, "Pixel \xc3\xa9", u"Pixel \u00e9"},
      {"padded", DeviceInfo::OsType::kAndroid, DeviceInfo::FormFactor::kPhone,
       "  Pixel 9  ", u"Pixel 9"},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.guid);
    AddSession(test_case.guid, test_case.form_factor);
    AddDeviceInfo(test_case.guid, test_case.os_type, test_case.form_factor,
                  test_case.raw_model_name);
    base::HistogramTester histogram_tester;
    std::optional<OtherDeviceTabsMenuOverride> result =
        GetOtherDeviceTabsMenuOverride(profile());
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->text, l10n_util::GetStringFUTF16(
                                IDS_OTHER_DEVICE_TABS_MENU_DEVICE_MODEL,
                                test_case.expected_model_name));
    EXPECT_EQ(result->icon, GetDeviceFormFactorIcon(test_case.form_factor));
    histogram_tester.ExpectUniqueSample(
        kModelNameHygieneHistogram,
        CrossDeviceTabsModelNameHygiene::kCleanModelName, 1);
    open_tabs()->DeleteForeignSession(test_case.guid);
    RemoveDeviceInfo(test_case.guid);
  }
}

TEST_F(RemoteTabsMenuUtilTest, DeviceModelVariantMissingModelNameFallsBack) {
  InitDeviceModelVariant();
  const std::optional<std::string> kMissingNames[] = {std::nullopt, "", "   ",
                                                      " \t"};
  int index = 0;
  for (const auto& name : kMissingNames) {
    const std::string guid = "phone_" + base::NumberToString(index++);
    AddSession(guid, DeviceInfo::FormFactor::kPhone);
    AddDeviceInfo(guid, DeviceInfo::OsType::kAndroid,
                  DeviceInfo::FormFactor::kPhone, name);
    base::HistogramTester histogram_tester;
    std::optional<OtherDeviceTabsMenuOverride> result =
        GetOtherDeviceTabsMenuOverride(profile());
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->text,
              l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MENU_PHONE));
    histogram_tester.ExpectUniqueSample(
        kModelNameHygieneHistogram,
        CrossDeviceTabsModelNameHygiene::kFallbackMissingModelName, 1);
    open_tabs()->DeleteForeignSession(guid);
    RemoveDeviceInfo(guid);
  }
}

TEST_F(RemoteTabsMenuUtilTest, DeviceModelVariantMissingDeviceInfoFallsBack) {
  InitDeviceModelVariant();
  AddSession("phone", DeviceInfo::FormFactor::kPhone);

  base::HistogramTester histogram_tester;
  std::optional<OtherDeviceTabsMenuOverride> result =
      GetOtherDeviceTabsMenuOverride(profile());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->text,
            l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MENU_PHONE));
  histogram_tester.ExpectUniqueSample(
      kModelNameHygieneHistogram,
      CrossDeviceTabsModelNameHygiene::kFallbackMissingDeviceInfo, 1);
}

TEST_F(RemoteTabsMenuUtilTest, DeviceModelVariantLengthBoundary) {
  InitDeviceModelVariant();
  const size_t max_len = static_cast<size_t>(
      GetLayoutConstant(LayoutConstant::kAppMenuMaximumCharacterLength));
  const size_t template_len =
      l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_MENU_DEVICE_MODEL, u"")
          .size();
  ASSERT_GT(max_len, template_len);
  const size_t max_model_len = max_len - template_len;
  const std::string exact_model(max_model_len, 'A');
  std::string utf8_model;
  for (size_t i = 0; i < max_model_len; ++i) {
    utf8_model += "\xc3\xa9";  // U+00E9 (2 UTF-8 bytes, 1 UTF-16 code unit).
  }
  ASSERT_GT(utf8_model.size(), max_model_len);

  const struct {
    const char* guid;
    std::string model_name;
    std::u16string expected_text;
    CrossDeviceTabsModelNameHygiene expected_hygiene;
  } cases[] = {
      {"exact", exact_model,
       l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_MENU_DEVICE_MODEL,
                                  base::UTF8ToUTF16(exact_model)),
       CrossDeviceTabsModelNameHygiene::kCleanModelName},
      {"padded_exact", " " + exact_model + " ",
       l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_MENU_DEVICE_MODEL,
                                  base::UTF8ToUTF16(exact_model)),
       CrossDeviceTabsModelNameHygiene::kCleanModelName},
      // Multi-byte UTF-8 at the UTF-16 code-unit limit (exceeds limit in UTF-8
      // bytes) is kept.
      {"utf8_exact", utf8_model,
       l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_MENU_DEVICE_MODEL,
                                  std::u16string(max_model_len, u'\u00e9')),
       CrossDeviceTabsModelNameHygiene::kCleanModelName},
      {"too_long", std::string(max_model_len + 1, 'A'),
       l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MENU_PHONE),
       CrossDeviceTabsModelNameHygiene::kFallbackTooLong},
  };

  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.guid);
    AddSession(test_case.guid, DeviceInfo::FormFactor::kPhone);
    AddDeviceInfo(test_case.guid, DeviceInfo::OsType::kAndroid,
                  DeviceInfo::FormFactor::kPhone, test_case.model_name);
    base::HistogramTester histogram_tester;
    std::optional<OtherDeviceTabsMenuOverride> result =
        GetOtherDeviceTabsMenuOverride(profile());
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->text, test_case.expected_text);
    histogram_tester.ExpectUniqueSample(kModelNameHygieneHistogram,
                                        test_case.expected_hygiene, 1);
    open_tabs()->DeleteForeignSession(test_case.guid);
    RemoveDeviceInfo(test_case.guid);
  }
}

}  // namespace
}  // namespace remote_tabs_menu_util
