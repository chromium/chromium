// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_sessions/cross_device_tabs_service_impl.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/scoped_observation.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/history/core/common/pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/session_types.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/browser/account_preview/account_preview_service.h"
#include "components/signin/public/browser/account_preview/test_account_preview_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/features.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/fake_device_info_tracker.h"
#include "components/sync_device_info/remote_device_info.h"
#include "components/sync_device_info/test_device_info_builder.h"
#include "components/sync_sessions/cross_device_tabs_service.h"
#include "components/sync_sessions/fake_open_tabs_ui_delegate.h"
#include "components/sync_sessions/fake_session_sync_service.h"
#include "components/sync_sessions/mock_open_tabs_ui_delegate.h"
#include "components/sync_sessions/mock_session_sync_service.h"
#include "components/sync_sessions/open_tabs_ui_delegate.h"
#include "components/sync_sessions/session_sync_prefs.h"
#include "components/sync_sessions/synced_session.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "components/signin/public/base/signin_pref_names.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "components/signin/public/base/signin_switches.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace sync_sessions {
namespace {

using ::signin::AccountPreviewService;
using ::signin::ConsentLevel;
using ::signin::IdentityTestEnvironment;
using ::signin::TestAccountPreviewService;
using ::syncer::DeviceInfo;
using ::syncer::FakeDeviceInfoTracker;
using ::syncer::TestDeviceInfoBuilder;
using ::syncer::TestSyncService;
using ::syncer::UserSelectableType;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::ExplainMatchResult;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::Matcher;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::StrictMock;
using ::testing::Test;
using FormFactor = ::syncer::DeviceInfo::FormFactor;
using OsType = ::syncer::DeviceInfo::OsType;
using RemoteDeviceTabSyncState =
    CrossDeviceTabsService::RemoteDeviceTabSyncState;
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_CHROMEOS)
using ::testing::AtLeast;
using ::testing::Mock;
#endif

constexpr base::TimeDelta kActiveRecencyThreshold = base::Days(14);

class MockCrossDeviceTabsObserver : public CrossDeviceTabsService::Observer {
 public:
  MOCK_METHOD(void, OnCrossDeviceTabsChanged, (), (override));
  MOCK_METHOD(void, OnCrossDeviceTabsServiceShutdown, (), (override));
};

constexpr char kPrimaryEmail[] = "primary@example.com";
constexpr char kLocalGuid[] = "local_guid";
constexpr char kPhoneGuid[] = "phone_guid";
constexpr char kPhoneName[] = "Pixel 9";
constexpr char kMacGuid[] = "mac_guid";
constexpr char kMacCanaryGuid[] = "mac_canary_guid";
constexpr char kLinuxGuid[] = "linux_guid";
constexpr char kSignedOutOrphanGuid[] = "signed_out_orphan_guid";
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
constexpr char kTabletGuid[] = "tablet_guid";
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

MATCHER_P3(IsDeviceEntry, cache_guid, tab_sync_state, open_tabs_matcher, "") {
  return ExplainMatchResult(
      AllOf(
          Field(&CrossDeviceTabsService::RemoteDeviceTabsEntry::device,
                Field(&syncer::RemoteDeviceInfo::cache_guid, cache_guid)),
          Field(&CrossDeviceTabsService::RemoteDeviceTabsEntry::tab_sync_state,
                tab_sync_state),
          Field(&CrossDeviceTabsService::RemoteDeviceTabsEntry::open_tabs,
                open_tabs_matcher)),
      arg, result_listener);
}

Matcher<const CrossDeviceTabsService::RemoteDeviceTabsEntry&>
HasLastUpdatedTimestamp(base::Time expected_time,
                        bool expected_high_precision) {
  return Field(
      &CrossDeviceTabsService::RemoteDeviceTabsEntry::device,
      AllOf(Field(&syncer::RemoteDeviceInfo::last_updated_timestamp,
                  expected_time),
            Field(&syncer::RemoteDeviceInfo::has_high_precision_timestamp,
                  expected_high_precision)));
}

MATCHER_P2(IsVisibilityEntry, cache_guid, visibility, "") {
  return ExplainMatchResult(
      AllOf(
          Field(&CrossDeviceTabsService::RemoteDeviceVisibilityEntry::device,
                Field(&syncer::RemoteDeviceInfo::cache_guid, cache_guid)),
          Field(
              &CrossDeviceTabsService::RemoteDeviceVisibilityEntry::visibility,
              visibility)),
      arg, result_listener);
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
Matcher<const CrossDeviceTabsService::RemoteDeviceVisibilityEntry&>
HasVisibilityLastUpdatedTimestamp(base::Time expected_time,
                                  bool expected_high_precision) {
  return Field(
      &CrossDeviceTabsService::RemoteDeviceVisibilityEntry::device,
      AllOf(Field(&syncer::RemoteDeviceInfo::last_updated_timestamp,
                  expected_time),
            Field(&syncer::RemoteDeviceInfo::has_high_precision_timestamp,
                  expected_high_precision)));
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

struct TestFeatureOptions {
  bool enable_device_tab_visibility = true;
#if BUILDFLAG(IS_ANDROID)
  bool enable_restrict_signin_to_pattern = true;
#endif  // BUILDFLAG(IS_ANDROID)
};

base::test::ScopedFeatureList CreateTestFeatureList(
    [[maybe_unused]] const TestFeatureOptions& options) {
  base::test::ScopedFeatureList feature_list;
#if BUILDFLAG(IS_ANDROID)
  feature_list.InitWithFeatureState(
      switches::kSupportRestrictSigninToPatternPolicy,
      options.enable_restrict_signin_to_pattern);
#elif !BUILDFLAG(IS_IOS)
  feature_list.InitWithFeatureState(syncer::kDeviceTabVisibilitySettings,
                                    options.enable_device_tab_visibility);
#endif
  return feature_list;
}

std::unique_ptr<SyncedSession> CreateForeignSession(const std::string& tag,
                                                    const std::string& name,
                                                    base::Time modified_time,
                                                    FormFactor form_factor) {
  auto session = std::make_unique<SyncedSession>();
  session->SetSessionTag(tag);
  session->SetSessionName(name);
  session->SetModifiedTime(modified_time);
  session->SetDeviceTypeAndFormFactor(DeviceInfo::DeviceType::kUnset,
                                      form_factor);
  return session;
}

class CrossDeviceTabsServiceImplTest : public Test {
 public:
  CrossDeviceTabsServiceImplTest()
      : CrossDeviceTabsServiceImplTest(TestFeatureOptions{}) {}
  explicit CrossDeviceTabsServiceImplTest(TestFeatureOptions options)
      : scoped_feature_list_(CreateTestFeatureList(options)) {}

  void SetUp() override {
    // Advance mock time past `UnixEpoch` so multi-week lookbacks remain
    // positive timestamps.
    task_environment_.FastForwardBy(base::Days(60));

    SessionSyncPrefs::RegisterProfilePrefs(profile_prefs_.registry());
    profile_prefs_.registry()->RegisterBooleanPref(
        prefs::kSavingBrowserHistoryDisabled, /*default_value=*/false);
#if !BUILDFLAG(IS_CHROMEOS)
    profile_prefs_.registry()->RegisterBooleanPref(prefs::kSigninAllowed,
                                                   /*default_value=*/true);
    // Read by `signin::GetSingleAccountForPromos()` from `local_state`.
    local_state_.registry()->RegisterStringPref(
        prefs::kGoogleServicesUsernamePattern, std::string());
#endif

    session_sync_service_ =
        std::make_unique<FakeSessionSyncService>(&profile_prefs_);
    service_ = std::make_unique<CrossDeviceTabsServiceImpl>(
        &profile_prefs_, &local_state_, &sync_service_,
        identity_test_env_.identity_manager(), &account_preview_service_,
        &device_info_tracker_, session_sync_service_.get());
  }

  void TearDown() override {
    if (service_) {
      service_->Shutdown();
    }
    session_sync_service_.reset();
  }

  AccountInfo SignInPrimaryAccount(
      ConsentLevel consent_level = ConsentLevel::kSignin) {
    AccountInfo account = identity_test_env_.MakePrimaryAccountAvailable(
        kPrimaryEmail, consent_level);
    sync_service_.SetSignedIn(
        consent_level,
        identity_test_env_.identity_manager()->GetPrimaryAccountInfo(
            consent_level));
    return account;
  }

  CrossDeviceTabsService::Snapshot GetSnapshot() const {
    return service_->GetSnapshot();
  }

  FakeOpenTabsUIDelegate* open_tabs_ui_delegate() {
    return session_sync_service_->GetOpenTabsUIDelegate();
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  network::TestURLLoaderFactory test_url_loader_factory_;
  TestingPrefServiceSimple profile_prefs_;
  TestingPrefServiceSimple local_state_;
  TestSyncService sync_service_;
  IdentityTestEnvironment identity_test_env_{&test_url_loader_factory_};
  TestAccountPreviewService account_preview_service_;
  FakeDeviceInfoTracker device_info_tracker_;
  std::unique_ptr<FakeSessionSyncService> session_sync_service_;
  std::unique_ptr<CrossDeviceTabsServiceImpl> service_;
};

class CrossDeviceTabsServiceImplVisibilityDisabledTest
    : public CrossDeviceTabsServiceImplTest {
 public:
  CrossDeviceTabsServiceImplVisibilityDisabledTest()
      : CrossDeviceTabsServiceImplTest(
            {.enable_device_tab_visibility = false}) {}
};

// Verifies that `GetSnapshot()` reports `kUnavailable` when browser history
// saving is disabled, Sync is disabled by enterprise policy, or `kTabs`
// (unlike `kHistory`) is managed by policy or custodian.
TEST_F(CrossDeviceTabsServiceImplTest, GetSnapshotPolicyGates) {
  SignInPrimaryAccount();

  // `kSavingBrowserHistoryDisabled` reports `kUnavailable`.
  profile_prefs_.SetBoolean(prefs::kSavingBrowserHistoryDisabled, true);
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kUnavailable);
  profile_prefs_.SetBoolean(prefs::kSavingBrowserHistoryDisabled, false);

  // Enterprise-disabled Sync reports `kUnavailable`.
  sync_service_.SetAllowedByEnterprisePolicy(false);
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kUnavailable);
  sync_service_.SetAllowedByEnterprisePolicy(true);

  // Managed `kTabs` (by policy or custodian) reports `kUnavailable`.
  sync_service_.GetUserSettings()->SetTypeIsManagedByPolicy(
      UserSelectableType::kTabs, true);
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kUnavailable);

  sync_service_.GetUserSettings()->SetTypeIsManagedByPolicy(
      UserSelectableType::kTabs, false);
  sync_service_.GetUserSettings()->SetTypeIsManagedByCustodian(
      UserSelectableType::kTabs, true);
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kUnavailable);

  sync_service_.GetUserSettings()->SetTypeIsManagedByCustodian(
      UserSelectableType::kTabs, false);
  EXPECT_EQ(GetSnapshot().status,
            CrossDeviceTabsService::Status::kNoOtherDevices);

  // Managed `kHistory` alone does not disable cross-device tabs.
  sync_service_.GetUserSettings()->SetTypeIsManagedByPolicy(
      UserSelectableType::kHistory, true);
  EXPECT_EQ(GetSnapshot().status,
            CrossDeviceTabsService::Status::kNoOtherDevices);
  sync_service_.GetUserSettings()->SetTypeIsManagedByPolicy(
      UserSelectableType::kHistory, false);

  sync_service_.GetUserSettings()->SetTypeIsManagedByCustodian(
      UserSelectableType::kHistory, true);
  EXPECT_EQ(GetSnapshot().status,
            CrossDeviceTabsService::Status::kNoOtherDevices);
  sync_service_.GetUserSettings()->SetTypeIsManagedByCustodian(
      UserSelectableType::kHistory, false);
}

// Verifies signed-out and web-signed-in unavailability states across platforms,
// including ChromeOS and `prefs::kSigninAllowed == false`.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotSignedOutAndSigninDisallowedStates) {
  sync_service_.SetSignedOut();
#if BUILDFLAG(IS_CHROMEOS)
  // In-browser sign-in is unsupported on ChromeOS, so signed-out and
  // web-signed-in states always report `kUnavailable` without a promo account.
  CrossDeviceTabsService::Snapshot signed_out = GetSnapshot();
  EXPECT_EQ(signed_out.status, CrossDeviceTabsService::Status::kUnavailable);
  EXPECT_FALSE(signed_out.promo_account.has_value());

  AccountInfo web_account =
      identity_test_env_.MakeAccountAvailable(kPrimaryEmail);
  signin::SetCookieAccounts(
      identity_test_env_.identity_manager(), &test_url_loader_factory_,
      {{std::string(web_account.GetEmail()), web_account.GetGaiaId()}});
  CrossDeviceTabsService::Snapshot web_signed_in = GetSnapshot();
  EXPECT_EQ(web_signed_in.status, CrossDeviceTabsService::Status::kUnavailable);
  EXPECT_FALSE(web_signed_in.promo_account.has_value());
#else
  // Signed-out with no web accounts reports `kSignedOut` with no promo account,
  // or `kUnavailable` when sign-in is disallowed.
  CrossDeviceTabsService::Snapshot signed_out = GetSnapshot();
  EXPECT_EQ(signed_out.status, CrossDeviceTabsService::Status::kSignedOut);
  EXPECT_FALSE(signed_out.promo_account.has_value());

  profile_prefs_.SetBoolean(prefs::kSigninAllowed, false);
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kUnavailable);
  profile_prefs_.SetBoolean(prefs::kSigninAllowed, true);

  // When web-signed-in, disallowing sign-in suppresses `promo_account` and
  // reports `kUnavailable`.
  AccountInfo web_account =
      identity_test_env_.MakeAccountAvailable(kPrimaryEmail);
  signin::SetCookieAccounts(
      identity_test_env_.identity_manager(), &test_url_loader_factory_,
      {{std::string(web_account.GetEmail()), web_account.GetGaiaId()}});

  profile_prefs_.SetBoolean(prefs::kSigninAllowed, false);
  CrossDeviceTabsService::Snapshot signin_disallowed = GetSnapshot();
  EXPECT_EQ(signin_disallowed.status,
            CrossDeviceTabsService::Status::kUnavailable);
  EXPECT_FALSE(signin_disallowed.promo_account.has_value());
#endif  // BUILDFLAG(IS_CHROMEOS)
}

#if !BUILDFLAG(IS_CHROMEOS)
// Verifies that web-signed-in promo account resolution defaults to the first
// cookie account, honors `AccountPreviewService` when matching, and ignores
// unknown preferred Gaia IDs.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotWebPromoSelectsFirstCookieOrPreferredAccount) {
  sync_service_.SetSignedOut();
  static constexpr char kSecondaryEmail[] = "secondary@example.com";
  AccountInfo first = identity_test_env_.MakeAccountAvailable(kPrimaryEmail);
  AccountInfo second = identity_test_env_.MakeAccountAvailable(kSecondaryEmail);
  signin::SetCookieAccounts(
      identity_test_env_.identity_manager(), &test_url_loader_factory_,
      {{std::string(first.GetEmail()), first.GetGaiaId()},
       {std::string(second.GetEmail()), second.GetGaiaId()}});

  CrossDeviceTabsService::Snapshot default_promo = GetSnapshot();
  EXPECT_EQ(default_promo.status, CrossDeviceTabsService::Status::kSignedOut);
  ASSERT_TRUE(default_promo.promo_account.has_value());
  EXPECT_EQ(default_promo.promo_account->GetGaiaId(), first.GetGaiaId());

  account_preview_service_.SetPreferredAccountForSignin(
      AccountPreviewService::AccountPreviewPreference{.gaia_id =
                                                          second.GetGaiaId()});

  CrossDeviceTabsService::Snapshot preferred_promo = GetSnapshot();
  EXPECT_EQ(preferred_promo.status, CrossDeviceTabsService::Status::kSignedOut);
  ASSERT_TRUE(preferred_promo.promo_account.has_value());
  EXPECT_EQ(preferred_promo.promo_account->GetGaiaId(), second.GetGaiaId());

  // An unknown preferred Gaia ID leaves cookie ordering unchanged.
  account_preview_service_.SetPreferredAccountForSignin(
      AccountPreviewService::AccountPreviewPreference{
          .gaia_id = GaiaId("unknown_gaia")});
  CrossDeviceTabsService::Snapshot unknown_preferred = GetSnapshot();
  ASSERT_TRUE(unknown_preferred.promo_account.has_value());
  EXPECT_EQ(unknown_preferred.promo_account->GetGaiaId(), first.GetGaiaId());
}

// Verifies that null optional dependencies (`local_state` and
// `AccountPreviewService`) fall back cleanly to the first web-signed-in
// cookie account without crashing.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotWebPromoHandlesNullOptionalDependencies) {
  sync_service_.SetSignedOut();
  AccountInfo first = identity_test_env_.MakeAccountAvailable(kPrimaryEmail);
  signin::SetCookieAccounts(
      identity_test_env_.identity_manager(), &test_url_loader_factory_,
      {{std::string(first.GetEmail()), first.GetGaiaId()}});

  CrossDeviceTabsServiceImpl null_optional_deps_service(
      &profile_prefs_, /*local_state=*/nullptr, &sync_service_,
      identity_test_env_.identity_manager(),
      /*account_preview_service=*/nullptr, &device_info_tracker_,
      session_sync_service_.get());
  CrossDeviceTabsService::Snapshot snapshot =
      null_optional_deps_service.GetSnapshot();
  EXPECT_EQ(snapshot.status, CrossDeviceTabsService::Status::kSignedOut);
  ASSERT_TRUE(snapshot.promo_account.has_value());
  EXPECT_EQ(snapshot.promo_account->GetGaiaId(), first.GetGaiaId());
  null_optional_deps_service.Shutdown();
}

// Verifies that enterprise `prefs::kGoogleServicesUsernamePattern` restrictions
// in `local_state` suppress `promo_account` while keeping `kSignedOut`.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotWebPromoHonorsUsernamePatternRestriction) {
  sync_service_.SetSignedOut();
  AccountInfo first = identity_test_env_.MakeAccountAvailable(kPrimaryEmail);
  signin::SetCookieAccounts(
      identity_test_env_.identity_manager(), &test_url_loader_factory_,
      {{std::string(first.GetEmail()), first.GetGaiaId()}});

  local_state_.SetString(prefs::kGoogleServicesUsernamePattern,
                         "*@corp-only.example");
  CrossDeviceTabsService::Snapshot restricted = GetSnapshot();
  EXPECT_EQ(restricted.status, CrossDeviceTabsService::Status::kSignedOut);
  EXPECT_FALSE(restricted.promo_account.has_value());
}

#if BUILDFLAG(IS_ANDROID)
class CrossDeviceTabsServiceImplRestrictSigninToPatternDisabledTest
    : public CrossDeviceTabsServiceImplTest {
 public:
  CrossDeviceTabsServiceImplRestrictSigninToPatternDisabledTest()
      : CrossDeviceTabsServiceImplTest(
            {.enable_restrict_signin_to_pattern = false}) {}
};

// Verifies that `prefs::kGoogleServicesUsernamePattern` doesn't suppress
// `promo_account` on Android when
// `switches::kSupportRestrictSigninToPatternPolicy` is disabled.
TEST_F(CrossDeviceTabsServiceImplRestrictSigninToPatternDisabledTest,
       GetSnapshotWebPromoIgnoresUsernamePatternRestriction) {
  sync_service_.SetSignedOut();
  AccountInfo first = identity_test_env_.MakeAccountAvailable(kPrimaryEmail);

  local_state_.SetString(prefs::kGoogleServicesUsernamePattern,
                         "*@corp-only.example");
  CrossDeviceTabsService::Snapshot snapshot = GetSnapshot();
  EXPECT_EQ(snapshot.status, CrossDeviceTabsService::Status::kSignedOut);
  ASSERT_TRUE(snapshot.promo_account.has_value());
  EXPECT_EQ(snapshot.promo_account->GetGaiaId(), first.GetGaiaId());
}
#endif  // BUILDFLAG(IS_ANDROID)
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Verifies that `kSignInPending` and `kSyncPaused` both report `kSignInPending`
// with `promo_account` populated, and that clearing the persistent error
// restores `kNoOtherDevices` with no `promo_account`.
TEST_F(CrossDeviceTabsServiceImplTest, GetSnapshotSignInPendingAndSyncPaused) {
  AccountInfo primary = SignInPrimaryAccount(ConsentLevel::kSignin);
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  CrossDeviceTabsService::Snapshot pending = GetSnapshot();
  EXPECT_EQ(pending.status, CrossDeviceTabsService::Status::kSignInPending);
  ASSERT_TRUE(pending.promo_account.has_value());
  EXPECT_EQ(pending.promo_account->GetGaiaId(), primary.GetGaiaId());

  // Clearing the error transitions back to `kNoOtherDevices` with no
  // `promo_account`.
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());
  CrossDeviceTabsService::Snapshot recovered = GetSnapshot();
  EXPECT_EQ(recovered.status, CrossDeviceTabsService::Status::kNoOtherDevices);
  EXPECT_FALSE(recovered.promo_account.has_value());

  // Upgrading to `ConsentLevel::kSync` with a persistent error yields
  // `kSyncPaused`, which also maps to
  // `CrossDeviceTabsService::Status::kSignInPending`.
  SignInPrimaryAccount(ConsentLevel::kSync);
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  CrossDeviceTabsService::Snapshot paused = GetSnapshot();
  EXPECT_EQ(paused.status, CrossDeviceTabsService::Status::kSignInPending);
  ASSERT_TRUE(paused.promo_account.has_value());
  EXPECT_EQ(paused.promo_account->GetGaiaId(), primary.GetGaiaId());
}

// Verifies that `GetSnapshot()` gates on local `UserSelectableType::kTabs`
// selection rather than `kHistory`.
TEST_F(CrossDeviceTabsServiceImplTest, GetSnapshotChecksLocalTabSyncSelection) {
  SignInPrimaryAccount();
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid(kPhoneGuid)
                               .WithClientName(kPhoneName)
                               .Build());

  // Disabling local `kTabs` reports `kLocalTabSyncOff` even when
  // `kHistory` remains selected.
  sync_service_.GetUserSettings()->SetSelectedType(UserSelectableType::kTabs,
                                                   /*is_type_on=*/false);
  EXPECT_EQ(GetSnapshot().status,
            CrossDeviceTabsService::Status::kLocalTabSyncOff);

  // Re-enabling `kTabs` while turning off only `kHistory` keeps cross-device
  // tabs available.
  sync_service_.GetUserSettings()->SetSelectedType(UserSelectableType::kTabs,
                                                   /*is_type_on=*/true);
  sync_service_.GetUserSettings()->SetSelectedType(UserSelectableType::kHistory,
                                                   /*is_type_on=*/false);
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kAvailable);
}

// Verifies that an unavailable `OpenTabsUIDelegate` reports `kNoOtherDevices`
// with empty `visible_devices`, and recovers once the delegate becomes
// available.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotReturnsNoOtherDevicesWhenSessionSyncNotReady) {
  SignInPrimaryAccount();
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid(kPhoneGuid)
                               .WithClientName(kPhoneName)
                               .Build());

  // When `SessionSyncService` is still loading (`GetOpenTabsUIDelegate() ==
  // nullptr`), report `kNoOtherDevices` both when `DeviceInfoTracker` is
  // already syncing and when it is not yet syncing.
  session_sync_service_->SetOpenTabsUIDelegateEnabled(false);
  CrossDeviceTabsService::Snapshot no_delegate_with_device_info = GetSnapshot();
  EXPECT_EQ(no_delegate_with_device_info.status,
            CrossDeviceTabsService::Status::kNoOtherDevices);
  EXPECT_THAT(no_delegate_with_device_info.visible_devices, IsEmpty());

  device_info_tracker_.SetIsSyncingOverride(false);
  CrossDeviceTabsService::Snapshot no_delegate_cold_start = GetSnapshot();
  EXPECT_EQ(no_delegate_cold_start.status,
            CrossDeviceTabsService::Status::kNoOtherDevices);
  EXPECT_THAT(no_delegate_cold_start.visible_devices, IsEmpty());

  // Reset `DeviceInfoTracker` readiness and verify re-enabling the delegate
  // recovers.
  device_info_tracker_.SetIsSyncingOverride(std::nullopt);
  session_sync_service_->SetOpenTabsUIDelegateEnabled(true);
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kAvailable);
}

// Verifies that `Shutdown()` is idempotent across repeated calls and releases
// raw pointers so upstream services can be destroyed before
// `~CrossDeviceTabsServiceImpl()`.
TEST_F(CrossDeviceTabsServiceImplTest,
       ShutdownIsIdempotentAndReleasesUpstreamPointers) {
  service_->Shutdown();
  service_->Shutdown();

  // Destroying upstream services after `Shutdown()` and before
  // `~CrossDeviceTabsServiceImpl()` leaves no dangling `raw_ptr`.
  auto owned_profile_prefs = std::make_unique<TestingPrefServiceSimple>();
  SessionSyncPrefs::RegisterProfilePrefs(owned_profile_prefs->registry());
  owned_profile_prefs->registry()->RegisterBooleanPref(
      prefs::kSavingBrowserHistoryDisabled, /*default_value=*/false);
#if !BUILDFLAG(IS_CHROMEOS)
  owned_profile_prefs->registry()->RegisterBooleanPref(prefs::kSigninAllowed,
                                                       /*default_value=*/true);
#endif
  auto owned_sync = std::make_unique<TestSyncService>();
  auto owned_identity = std::make_unique<IdentityTestEnvironment>();
  auto owned_tracker = std::make_unique<FakeDeviceInfoTracker>();
  auto owned_session_sync_service =
      std::make_unique<FakeSessionSyncService>(owned_profile_prefs.get());

  CrossDeviceTabsServiceImpl scoped_service(
      owned_profile_prefs.get(), &local_state_, owned_sync.get(),
      owned_identity->identity_manager(), &account_preview_service_,
      owned_tracker.get(), owned_session_sync_service.get());
  scoped_service.Shutdown();
  owned_session_sync_service.reset();
  owned_tracker.reset();
  owned_identity.reset();
  owned_sync.reset();
  owned_profile_prefs.reset();
}

// Verifies that local devices, non-Chrome devices, stale (`> 14 days`) devices,
// and signed-out orphan sessions are excluded, while devices at the exact
// 14-day `kActiveRecencyThreshold` boundary remain included.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotExcludesLocalNonChromeStaleAndSignedOutOrphans) {
  SignInPrimaryAccount();
  const base::Time now = base::Time::Now();

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kLinux)
                               .WithGuid(kLocalGuid)
                               .WithClientName("Local Linux")
                               .Build());
  device_info_tracker_.SetLocalCacheGuid(kLocalGuid);

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid("non_chrome_guid")
                               .WithChromeVersion("")
                               .Build());

  // 1 microsecond past `kActiveRecencyThreshold` is excluded.
  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kWindows)
          .WithGuid("stale_guid")
          .WithClientName("Stale PC")
          .WithLastUpdatedTimestamp(now - kActiveRecencyThreshold -
                                    base::Microseconds(1))
          .Build());

  // Simulate a remote device that signed out (tombstoning its `DeviceInfo`)
  // while its named `SyncedSession` lingers on the Sync server.
  open_tabs_ui_delegate()->AddForeignSession(
      CreateForeignSession(kSignedOutOrphanGuid, "Signed Out",
                           now - base::Minutes(1), FormFactor::kDesktop));
  open_tabs_ui_delegate()->AddTabToForeignSession(
      kSignedOutOrphanGuid, GURL("https://orphan.example.com"),
      SessionID::FromSerializedValue(99));

  CrossDeviceTabsService::Snapshot empty_snapshot = GetSnapshot();
  EXPECT_EQ(empty_snapshot.status,
            CrossDeviceTabsService::Status::kNoOtherDevices);
  EXPECT_THAT(empty_snapshot.visible_devices, IsEmpty());

  // Exact `kActiveRecencyThreshold` age (`<= 14 days`) is included.
  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kMac)
          .WithGuid(kMacGuid)
          .WithClientName("Boundary Mac")
          .WithLastUpdatedTimestamp(now - kActiveRecencyThreshold)
          .Build());
  EXPECT_THAT(
      GetSnapshot().visible_devices,
      ElementsAre(IsDeviceEntry(
          kMacGuid, CrossDeviceTabsService::RemoteDeviceTabSyncState::kEnabled,
          IsEmpty())));
}

// Verifies that a remote device with zero open tabs is surfaced as `kAvailable`
// with `kEnabled` and empty `open_tabs`, retaining its high-precision session
// timestamp from `ForeignSessionFilter::kAll`.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotZeroOpenTabsDeviceRetainsHighPrecisionTimestamp) {
  SignInPrimaryAccount();
  const base::Time now = base::Time::Now();

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid(kPhoneGuid)
                               .WithClientName(kPhoneName)
                               .WithFormFactor(FormFactor::kPhone)
                               .WithLastUpdatedTimestamp(now - base::Days(3))
                               .Build());
  open_tabs_ui_delegate()->AddForeignSession(CreateForeignSession(
      kPhoneGuid, kPhoneName, now - base::Minutes(2), FormFactor::kPhone));

  CrossDeviceTabsService::Snapshot snapshot = GetSnapshot();
  EXPECT_EQ(snapshot.status, CrossDeviceTabsService::Status::kAvailable);
  EXPECT_THAT(snapshot.visible_devices,
              ElementsAre(AllOf(
                  IsDeviceEntry(kPhoneGuid, RemoteDeviceTabSyncState::kEnabled,
                                IsEmpty()),
                  HasLastUpdatedTimestamp(now - base::Minutes(2),
                                          /*expected_high_precision=*/true))));
}

// Verifies that remote devices omitting `SESSIONS` from
// `interested_data_types()` stay `kAvailable` with `kDisabled` and suppress
// stale server tabs and session timestamps (without resurrecting stale
// `DeviceInfo` entries), while empty `interested_data_types()` and enabled
// devices with stale `DeviceInfo` but recent sessions remain active with their
// open tabs and high-precision session timestamps.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotRemoteTabSyncDisabledSuppressesStaleServerTabs) {
  SignInPrimaryAccount();
  const base::Time now = base::Time::Now();

  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kAndroid)
          .WithGuid(kPhoneGuid)
          .WithClientName(kPhoneName)
          .WithChromeVersion("156.0.0.0")
          .WithInterestedDataTypes({syncer::DEVICE_INFO, syncer::NIGORI})
          .WithLastUpdatedTimestamp(now - base::Days(2))
          .Build());

  // Stale `SessionTab` lingering on the Sync server after the remote device
  // disabled History/Tabs sync.
  open_tabs_ui_delegate()->AddForeignSession(CreateForeignSession(
      kPhoneGuid, kPhoneName, now - base::Minutes(1), FormFactor::kPhone));
  open_tabs_ui_delegate()->AddTabToForeignSession(
      kPhoneGuid, GURL("https://stale.example.com"),
      SessionID::FromSerializedValue(42));

  CrossDeviceTabsService::Snapshot snapshot = GetSnapshot();
  EXPECT_EQ(snapshot.status, CrossDeviceTabsService::Status::kAvailable);
  EXPECT_THAT(snapshot.visible_devices,
              ElementsAre(AllOf(
                  IsDeviceEntry(kPhoneGuid, RemoteDeviceTabSyncState::kDisabled,
                                IsEmpty()),
                  HasLastUpdatedTimestamp(now - base::Days(2),
                                          /*expected_high_precision=*/false))));

  // A legacy device with an empty `interested_data_types()` set is treated as
  // `kEnabled`, retaining its open tabs and high-precision session timestamp
  // (outranking `kPhoneGuid`'s coarse `DeviceInfo` timestamp).
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kLinux)
                               .WithGuid(kLinuxGuid)
                               .WithClientName("Legacy Linux")
                               .WithInterestedDataTypes({})
                               .WithLastUpdatedTimestamp(now - base::Days(3))
                               .Build());
  open_tabs_ui_delegate()->AddForeignSession(
      CreateForeignSession(kLinuxGuid, "Legacy Linux", now - base::Minutes(5),
                           FormFactor::kDesktop));
  const sessions::SessionTab* linux_tab =
      open_tabs_ui_delegate()->AddTabToForeignSession(
          kLinuxGuid, GURL("https://legacy.example.com"),
          SessionID::FromSerializedValue(43));

  // Boundary: stale `DeviceInfo` (> `kActiveRecencyThreshold`) with a recent
  // `SyncedSession` (< `kActiveRecencyThreshold`). A `kDisabled` device must
  // not be resurrected by its lingering session timestamp, whereas an enabled
  // device stays active via its recent session timestamp.
  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kMac)
          .WithGuid(kMacGuid)
          .WithClientName("Stale Disabled Mac")
          .WithInterestedDataTypes({syncer::DEVICE_INFO})
          .WithLastUpdatedTimestamp(now - kActiveRecencyThreshold -
                                    base::Days(1))
          .Build());
  open_tabs_ui_delegate()->AddForeignSession(
      CreateForeignSession(kMacGuid, "Stale Disabled Mac",
                           now - base::Minutes(2), FormFactor::kDesktop));
  open_tabs_ui_delegate()->AddTabToForeignSession(
      kMacGuid, GURL("https://stale-disabled.example.com"),
      SessionID::FromSerializedValue(44));

  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kMac)
          .WithGuid(kMacCanaryGuid)
          .WithClientName("Stale Enabled Mac")
          .WithLastUpdatedTimestamp(now - kActiveRecencyThreshold -
                                    base::Days(1))
          .Build());
  open_tabs_ui_delegate()->AddForeignSession(
      CreateForeignSession(kMacCanaryGuid, "Stale Enabled Mac",
                           now - base::Minutes(3), FormFactor::kDesktop));
  const sessions::SessionTab* stale_enabled_mac_tab =
      open_tabs_ui_delegate()->AddTabToForeignSession(
          kMacCanaryGuid, GURL("https://active-session.example.com"),
          SessionID::FromSerializedValue(45));

  CrossDeviceTabsService::Snapshot with_boundary_devices = GetSnapshot();
  EXPECT_EQ(with_boundary_devices.status,
            CrossDeviceTabsService::Status::kAvailable);
  EXPECT_THAT(
      with_boundary_devices.visible_devices,
      ElementsAre(
          AllOf(
              IsDeviceEntry(kMacCanaryGuid, RemoteDeviceTabSyncState::kEnabled,
                            ElementsAre(stale_enabled_mac_tab)),
              HasLastUpdatedTimestamp(now - base::Minutes(3),
                                      /*expected_high_precision=*/true)),
          AllOf(IsDeviceEntry(kLinuxGuid, RemoteDeviceTabSyncState::kEnabled,
                              ElementsAre(linux_tab)),
                HasLastUpdatedTimestamp(now - base::Minutes(5),
                                        /*expected_high_precision=*/true)),
          AllOf(IsDeviceEntry(kPhoneGuid, RemoteDeviceTabSyncState::kDisabled,
                              IsEmpty()),
                HasLastUpdatedTimestamp(now - base::Days(2),
                                        /*expected_high_precision=*/false))));
}

// Verifies cross-platform multi-device recency ordering (high-precision
// session timestamps overtaking coarse `DeviceInfo` timestamps while disabled
// devices' stale server timestamps stay ignored) and multi-tab order
// preservation.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotOrdersByHighPrecisionTimestampsAndPopulatesMultipleTabs) {
  SignInPrimaryAccount();
  const base::Time now = base::Time::Now();

  // Enabled device with older coarse `DeviceInfo` (`3 days`) but recent
  // session (`5 minutes`) and two open tabs should sort first.
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kMac)
                               .WithGuid(kMacGuid)
                               .WithClientName("MacBook Pro")
                               .WithLastUpdatedTimestamp(now - base::Days(3))
                               .Build());
  open_tabs_ui_delegate()->AddForeignSession(CreateForeignSession(
      kMacGuid, "MacBook Pro", now - base::Minutes(5), FormFactor::kDesktop));
  const sessions::SessionTab* first_mac_tab =
      open_tabs_ui_delegate()->AddTabToForeignSession(
          kMacGuid, GURL("https://first.example.com"),
          SessionID::FromSerializedValue(201));
  const sessions::SessionTab* second_mac_tab =
      open_tabs_ui_delegate()->AddTabToForeignSession(
          kMacGuid, GURL("https://second.example.com"),
          SessionID::FromSerializedValue(202));

  // Enabled zero-session device with newer coarse `DeviceInfo` (`1 day`) sorts
  // second with coarse timestamp precision.
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kLinux)
                               .WithGuid(kLinuxGuid)
                               .WithClientName("Linux Workstation")
                               .WithLastUpdatedTimestamp(now - base::Days(1))
                               .Build());

  // Disabled device with `2 day` `DeviceInfo` and a stale `1 minute` session
  // sorts last because its stale session timestamp is ignored.
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid(kPhoneGuid)
                               .WithClientName(kPhoneName)
                               .WithChromeVersion("156.0.0.0")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Days(2))
                               .Build());
  open_tabs_ui_delegate()->AddForeignSession(CreateForeignSession(
      kPhoneGuid, kPhoneName, now - base::Minutes(1), FormFactor::kPhone));
  open_tabs_ui_delegate()->AddTabToForeignSession(
      kPhoneGuid, GURL("https://stale-phone.example.com"),
      SessionID::FromSerializedValue(203));

  CrossDeviceTabsService::Snapshot snapshot = GetSnapshot();
  EXPECT_EQ(snapshot.status, CrossDeviceTabsService::Status::kAvailable);
  EXPECT_THAT(
      snapshot.visible_devices,
      ElementsAre(
          AllOf(IsDeviceEntry(kMacGuid, RemoteDeviceTabSyncState::kEnabled,
                              ElementsAre(first_mac_tab, second_mac_tab)),
                HasLastUpdatedTimestamp(now - base::Minutes(5),
                                        /*expected_high_precision=*/true)),
          AllOf(IsDeviceEntry(kLinuxGuid, RemoteDeviceTabSyncState::kEnabled,
                              IsEmpty()),
                HasLastUpdatedTimestamp(now - base::Days(1),
                                        /*expected_high_precision=*/false)),
          AllOf(IsDeviceEntry(kPhoneGuid, RemoteDeviceTabSyncState::kDisabled,
                              IsEmpty()),
                HasLastUpdatedTimestamp(now - base::Days(2),
                                        /*expected_high_precision=*/false))));
}

// Verifies that `GetSnapshot()` queries `ForeignSessionFilter::kAll` for
// timestamps and skips `GetForeignSessionTabs()` for devices absent from that
// session list (e.g. sessionless or expired sessions) or with tab sync
// disabled.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotQueriesAllForeignSessionsAndSkipsTabsWithoutMatchingSession) {
  SignInPrimaryAccount();
  const base::Time now = base::Time::Now();

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kMac)
                               .WithGuid(kMacGuid)
                               .WithClientName("MacBook Pro")
                               .WithLastUpdatedTimestamp(now - base::Hours(2))
                               .Build());
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kLinux)
                               .WithGuid(kLinuxGuid)
                               .WithClientName("Linux Workstation")
                               .WithLastUpdatedTimestamp(now - base::Hours(3))
                               .Build());
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid(kPhoneGuid)
                               .WithClientName(kPhoneName)
                               .WithChromeVersion("156.0.0.0")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Hours(4))
                               .Build());

  std::unique_ptr<SyncedSession> mac_session = CreateForeignSession(
      kMacGuid, "MacBook Pro", now - base::Minutes(3), FormFactor::kDesktop);
  // Session belonging to a `kDisabled` device should be omitted from
  // `session_timestamps` and must not trigger `GetForeignSessionTabs()`.
  std::unique_ptr<SyncedSession> disabled_phone_session = CreateForeignSession(
      kPhoneGuid, kPhoneName, now - base::Minutes(1), FormFactor::kPhone);
  sessions::SessionTab mac_tab;
  mac_tab.tab_id = SessionID::FromSerializedValue(301);

  NiceMock<MockSessionSyncService> mock_session_sync_service;
  NiceMock<MockOpenTabsUIDelegate> mock_open_tabs;
  ON_CALL(mock_session_sync_service, GetOpenTabsUIDelegate())
      .WillByDefault(Return(&mock_open_tabs));

  EXPECT_CALL(
      mock_open_tabs,
      GetAllForeignSessions(OpenTabsUIDelegate::ForeignSessionFilter::kAll))
      .WillOnce(Return(std::vector<const SyncedSession*>{
          mac_session.get(), disabled_phone_session.get()}));
  EXPECT_CALL(mock_open_tabs, GetForeignSessionTabs(kMacGuid))
      .WillOnce(Return(std::vector<const sessions::SessionTab*>{&mac_tab}));
  EXPECT_CALL(mock_open_tabs, GetForeignSessionTabs(kLinuxGuid)).Times(0);
  EXPECT_CALL(mock_open_tabs, GetForeignSessionTabs(kPhoneGuid)).Times(0);

  CrossDeviceTabsServiceImpl mock_backed_service(
      &profile_prefs_, &local_state_, &sync_service_,
      identity_test_env_.identity_manager(), &account_preview_service_,
      &device_info_tracker_, &mock_session_sync_service);

  CrossDeviceTabsService::Snapshot snapshot = mock_backed_service.GetSnapshot();
  EXPECT_EQ(snapshot.status, CrossDeviceTabsService::Status::kAvailable);
  EXPECT_THAT(
      snapshot.visible_devices,
      ElementsAre(
          AllOf(IsDeviceEntry(kMacGuid, RemoteDeviceTabSyncState::kEnabled,
                              ElementsAre(&mac_tab)),
                HasLastUpdatedTimestamp(now - base::Minutes(3),
                                        /*expected_high_precision=*/true)),
          AllOf(IsDeviceEntry(kLinuxGuid, RemoteDeviceTabSyncState::kEnabled,
                              IsEmpty()),
                HasLastUpdatedTimestamp(now - base::Hours(3),
                                        /*expected_high_precision=*/false)),
          AllOf(IsDeviceEntry(kPhoneGuid, RemoteDeviceTabSyncState::kDisabled,
                              IsEmpty()),
                HasLastUpdatedTimestamp(now - base::Hours(4),
                                        /*expected_high_precision=*/false))));
  mock_backed_service.Shutdown();
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
// Verifies mixed multi-device resolution across open-tab, zero-tab, hidden, and
// remote-History-off devices in recency order, plus transitioning to
// `kAllDevicesHidden`.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotMixedRemoteStatesAndHiddenTransitions) {
  SignInPrimaryAccount();
  const base::Time now = base::Time::Now();

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kMac)
                               .WithGuid(kMacGuid)
                               .WithClientName("MacBook Pro")
                               .WithLastUpdatedTimestamp(now - base::Minutes(1))
                               .Build());
  open_tabs_ui_delegate()->AddForeignSession(CreateForeignSession(
      kMacGuid, "MacBook Pro", now - base::Minutes(1), FormFactor::kDesktop));
  const sessions::SessionTab* mac_tab =
      open_tabs_ui_delegate()->AddTabToForeignSession(
          kMacGuid, GURL("https://mac.example.com"),
          SessionID::FromSerializedValue(101));

  // Hidden device with an open tab is excluded from `visible_devices`.
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kIOS)
                               .WithGuid(kTabletGuid)
                               .WithClientName("iPad Air")
                               .WithFormFactor(FormFactor::kTablet)
                               .WithLastUpdatedTimestamp(now - base::Minutes(2))
                               .Build());
  open_tabs_ui_delegate()->AddForeignSession(CreateForeignSession(
      kTabletGuid, "iPad Air", now - base::Minutes(2), FormFactor::kTablet));
  open_tabs_ui_delegate()->AddTabToForeignSession(
      kTabletGuid, GURL("https://tablet.example.com"),
      SessionID::FromSerializedValue(102));
  SessionSyncPrefs prefs(&profile_prefs_);
  prefs.SetSessionVisibility(kTabletGuid, SessionVisibility::kHidden);

  // Visible device with remote `SESSIONS` sync disabled.
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid(kPhoneGuid)
                               .WithClientName(kPhoneName)
                               .WithChromeVersion("156.0.0.0")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Minutes(3))
                               .Build());

  // Visible device with `SESSIONS` sync enabled and zero open tabs.
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kLinux)
                               .WithGuid(kLinuxGuid)
                               .WithClientName("Linux Workstation")
                               .WithLastUpdatedTimestamp(now - base::Minutes(4))
                               .Build());

  CrossDeviceTabsService::Snapshot snapshot = GetSnapshot();
  EXPECT_EQ(snapshot.status, CrossDeviceTabsService::Status::kAvailable);
  EXPECT_THAT(
      snapshot.visible_devices,
      ElementsAre(
          IsDeviceEntry(
              kMacGuid,
              CrossDeviceTabsService::RemoteDeviceTabSyncState::kEnabled,
              ElementsAre(mac_tab)),
          IsDeviceEntry(
              kPhoneGuid,
              CrossDeviceTabsService::RemoteDeviceTabSyncState::kDisabled,
              IsEmpty()),
          IsDeviceEntry(
              kLinuxGuid,
              CrossDeviceTabsService::RemoteDeviceTabSyncState::kEnabled,
              IsEmpty())));

  // Hiding both `SESSIONS`-enabled devices leaves only `kPhoneGuid`
  // (`kDisabled`), keeping `status` as `kAvailable`.
  prefs.SetSessionVisibility(kMacGuid, SessionVisibility::kHidden);
  prefs.SetSessionVisibility(kLinuxGuid, SessionVisibility::kHidden);
  CrossDeviceTabsService::Snapshot disabled_only = GetSnapshot();
  EXPECT_EQ(disabled_only.status, CrossDeviceTabsService::Status::kAvailable);
  EXPECT_THAT(disabled_only.visible_devices,
              ElementsAre(IsDeviceEntry(
                  kPhoneGuid,
                  CrossDeviceTabsService::RemoteDeviceTabSyncState::kDisabled,
                  IsEmpty())));

  // Hiding the last remaining device flips `status` to `kAllDevicesHidden`.
  prefs.SetSessionVisibility(kPhoneGuid, SessionVisibility::kHidden);
  CrossDeviceTabsService::Snapshot all_hidden = GetSnapshot();
  EXPECT_EQ(all_hidden.status,
            CrossDeviceTabsService::Status::kAllDevicesHidden);
  EXPECT_THAT(all_hidden.visible_devices, IsEmpty());
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

// Verifies that `GetSnapshot()` reports `kNoOtherDevices` when
// `DeviceInfoTracker` is not yet syncing even if foreign sessions are present
// in `OpenTabsUIDelegate`, and becomes `kAvailable` once syncing.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotReturnsNoOtherDevicesWhenDeviceInfoNotReady) {
  SignInPrimaryAccount();
  const base::Time now = base::Time::Now();

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid(kPhoneGuid)
                               .WithClientName(kPhoneName)
                               .WithLastUpdatedTimestamp(now - base::Minutes(5))
                               .Build());
  open_tabs_ui_delegate()->AddForeignSession(CreateForeignSession(
      kPhoneGuid, kPhoneName, now - base::Minutes(5), FormFactor::kPhone));
  const sessions::SessionTab* phone_tab =
      open_tabs_ui_delegate()->AddTabToForeignSession(
          kPhoneGuid, GURL("https://phone.example.com"),
          SessionID::FromSerializedValue(77));

  // Wait while `DeviceInfoTracker` has not started syncing yet.
  device_info_tracker_.SetIsSyncingOverride(false);
  CrossDeviceTabsService::Snapshot not_syncing = GetSnapshot();
  EXPECT_EQ(not_syncing.status,
            CrossDeviceTabsService::Status::kNoOtherDevices);
  EXPECT_THAT(not_syncing.visible_devices, IsEmpty());

  // Once `DeviceInfoTracker` is syncing, the remote device becomes available.
  device_info_tracker_.SetIsSyncingOverride(true);
  CrossDeviceTabsService::Snapshot ready = GetSnapshot();
  EXPECT_EQ(ready.status, CrossDeviceTabsService::Status::kAvailable);
  EXPECT_THAT(ready.visible_devices,
              ElementsAre(IsDeviceEntry(
                  kPhoneGuid,
                  CrossDeviceTabsService::RemoteDeviceTabSyncState::kEnabled,
                  ElementsAre(phone_tab))));
}

// Verifies that when `kDeviceTabVisibilitySettings` is disabled, persisted
// hidden preferences are ignored.
TEST_F(CrossDeviceTabsServiceImplVisibilityDisabledTest,
       IgnoresPersistedHiddenPrefsWhenFeatureDisabled) {
  SignInPrimaryAccount();
  SessionSyncPrefs(&profile_prefs_)
      .SetSessionVisibility(kPhoneGuid, SessionVisibility::kHidden);

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid(kPhoneGuid)
                               .WithClientName(kPhoneName)
                               .Build());
  open_tabs_ui_delegate()->AddForeignSession(CreateForeignSession(
      kPhoneGuid, kPhoneName, base::Time::Now(), FormFactor::kPhone));
  const SessionID tab_id = SessionID::FromSerializedValue(88);
  const sessions::SessionTab* phone_tab =
      open_tabs_ui_delegate()->AddTabToForeignSession(
          kPhoneGuid, GURL("https://phone.example.com"), tab_id);

  CrossDeviceTabsService::Snapshot snapshot = GetSnapshot();
  EXPECT_EQ(snapshot.status, CrossDeviceTabsService::Status::kAvailable);
  EXPECT_THAT(snapshot.visible_devices,
              ElementsAre(IsDeviceEntry(
                  kPhoneGuid,
                  CrossDeviceTabsService::RemoteDeviceTabSyncState::kEnabled,
                  ElementsAre(phone_tab))));
}

// Verifies that Apple `DeviceInfo` entries with empty `model_name` retain their
// `client_name()` via `GetDeviceDisplayName()`, and duplicate remote device
// names are disambiguated.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotHandlesEmptyAppleModelNamesAndDisambiguatesDuplicates) {
  base::test::ScopedFeatureList disambiguate_feature(
      syncer::kSyncDisambiguateDeviceNamesWithChannel);
  SignInPrimaryAccount();
  const base::Time now = base::Time::Now();

  // Generic iOS `client_name` ("iPhone") with empty `model_name` falls back to
  // `"iPhone"` in `GetDeviceDisplayName()`.
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kIOS)
                               .WithGuid(kPhoneGuid)
                               .WithClientName("iPhone")
                               .WithModelName("")
                               .WithLastUpdatedTimestamp(now - base::Minutes(1))
                               .Build());
  // Two remote Mac devices sharing the same base name are disambiguated by
  // `GetRemoteDeviceInfoSortedList()`.
  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kMac)
          .WithGuid(kMacGuid)
          .WithClientName("MacBook Pro")
          .WithSyncUserAgent("Chrome MAC 120.0.0.0 (abc) channel(stable)")
          .WithLastUpdatedTimestamp(now - base::Minutes(3))
          .Build());
  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kMac)
          .WithGuid(kMacCanaryGuid)
          .WithClientName("MacBook Pro")
          .WithSyncUserAgent("Chrome MAC 120.0.0.0 (abc) channel(canary)")
          .WithLastUpdatedTimestamp(now - base::Minutes(4))
          .Build());

  CrossDeviceTabsService::Snapshot snapshot = GetSnapshot();
  EXPECT_EQ(snapshot.status, CrossDeviceTabsService::Status::kAvailable);
  ASSERT_EQ(snapshot.visible_devices.size(), 3u);
  EXPECT_EQ(snapshot.visible_devices[0].device.cache_guid, kPhoneGuid);
  EXPECT_EQ(snapshot.visible_devices[0].device.device_name, "iPhone");
  EXPECT_EQ(snapshot.visible_devices[1].device.cache_guid, kMacGuid);
  EXPECT_EQ(snapshot.visible_devices[2].device.cache_guid, kMacCanaryGuid);
  EXPECT_NE(snapshot.visible_devices[1].device.device_name,
            snapshot.visible_devices[2].device.device_name);

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  // `GetAllRemoteDevices()` preserves the fallback name and disambiguated
  // names.
  std::vector<CrossDeviceTabsService::RemoteDeviceVisibilityEntry> all_devices =
      service_->GetAllRemoteDevices();
  ASSERT_EQ(all_devices.size(), 3u);
  EXPECT_EQ(all_devices[0].device.cache_guid, kPhoneGuid);
  EXPECT_EQ(all_devices[0].device.device_name, "iPhone");
  EXPECT_EQ(all_devices[1].device.cache_guid, kMacGuid);
  EXPECT_EQ(all_devices[2].device.cache_guid, kMacCanaryGuid);
  EXPECT_NE(all_devices[1].device.device_name,
            all_devices[2].device.device_name);
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
// Verifies that `GetAllRemoteDevices()` returns active remote devices
// including hidden, zero-session, and remote-tab-sync-disabled devices in
// recency order, excludes local/non-Chrome/stale/orphan entries, still lists
// `DeviceInfo` devices when local `kTabs` is off or `open_tabs` is null, and
// returns empty when `DeviceInfoTracker` is not yet syncing, disabled by
// policy, or not signed in.
TEST_F(CrossDeviceTabsServiceImplTest, GetAllRemoteDevicesCoversAllStates) {
  AccountInfo primary = SignInPrimaryAccount();
  const base::Time now = base::Time::Now();

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kLinux)
                               .WithGuid(kLocalGuid)
                               .WithClientName("Local Linux")
                               .Build());
  device_info_tracker_.SetLocalCacheGuid(kLocalGuid);
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid("non_chrome_guid")
                               .WithChromeVersion("")
                               .Build());
  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kWindows)
          .WithGuid("stale_guid")
          .WithClientName("Stale PC")
          .WithLastUpdatedTimestamp(now - kActiveRecencyThreshold -
                                    base::Microseconds(1))
          .Build());
  open_tabs_ui_delegate()->AddForeignSession(
      CreateForeignSession(kSignedOutOrphanGuid, "Signed Out",
                           now - base::Minutes(2), FormFactor::kDesktop));

  // Add an active visible device with session timestamp, a hidden zero-session
  // device, and a remote-`SESSIONS`-disabled device.
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid(kPhoneGuid)
                               .WithClientName(kPhoneName)
                               .WithLastUpdatedTimestamp(now - base::Days(2))
                               .Build());
  open_tabs_ui_delegate()->AddForeignSession(CreateForeignSession(
      kPhoneGuid, kPhoneName, now - base::Minutes(1), FormFactor::kPhone));

  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kIOS)
          .WithGuid(kTabletGuid)
          .WithClientName("iPad Air")
          .WithLastUpdatedTimestamp(now - base::Minutes(10))
          .Build());
  SessionSyncPrefs(&profile_prefs_)
      .SetSessionVisibility(kTabletGuid, SessionVisibility::kHidden);

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kLinux)
                               .WithGuid(kLinuxGuid)
                               .WithClientName("Linux Workstation")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Hours(1))
                               .Build());

  EXPECT_THAT(
      service_->GetAllRemoteDevices(),
      ElementsAre(
          AllOf(IsVisibilityEntry(kPhoneGuid, SessionVisibility::kVisible),
                HasVisibilityLastUpdatedTimestamp(
                    now - base::Minutes(1), /*expected_high_precision=*/true)),
          IsVisibilityEntry(kTabletGuid, SessionVisibility::kHidden),
          IsVisibilityEntry(kLinuxGuid, SessionVisibility::kVisible)));

  // Turning off local `kTabs` still returns `DeviceInfo` devices using coarse
  // `DeviceInfo` timestamps instead of session timestamps.
  sync_service_.GetUserSettings()->SetSelectedType(UserSelectableType::kTabs,
                                                   /*is_type_on=*/false);
  EXPECT_THAT(
      service_->GetAllRemoteDevices(),
      ElementsAre(
          IsVisibilityEntry(kTabletGuid, SessionVisibility::kHidden),
          IsVisibilityEntry(kLinuxGuid, SessionVisibility::kVisible),
          AllOf(IsVisibilityEntry(kPhoneGuid, SessionVisibility::kVisible),
                HasVisibilityLastUpdatedTimestamp(
                    now - base::Days(2), /*expected_high_precision=*/false))));
  sync_service_.GetUserSettings()->SetSelectedType(UserSelectableType::kTabs,
                                                   /*is_type_on=*/true);

  // Null `OpenTabsUIDelegate` still returns `DeviceInfo` devices while
  // `DeviceInfoTracker` is syncing.
  session_sync_service_->SetOpenTabsUIDelegateEnabled(false);
  EXPECT_THAT(
      service_->GetAllRemoteDevices(),
      ElementsAre(IsVisibilityEntry(kTabletGuid, SessionVisibility::kHidden),
                  IsVisibilityEntry(kLinuxGuid, SessionVisibility::kVisible),
                  IsVisibilityEntry(kPhoneGuid, SessionVisibility::kVisible)));
  session_sync_service_->SetOpenTabsUIDelegateEnabled(true);

  // Wait when `DeviceInfoTracker` is not yet syncing even if foreign sessions
  // exist in `OpenTabsUIDelegate`.
  device_info_tracker_.SetIsSyncingOverride(false);
  EXPECT_THAT(service_->GetAllRemoteDevices(), IsEmpty());
  device_info_tracker_.SetIsSyncingOverride(true);

  // Policy-disabled, auth error (`kSignInPending`), and signed-out all return
  // empty.
  profile_prefs_.SetBoolean(prefs::kSavingBrowserHistoryDisabled, true);
  EXPECT_THAT(service_->GetAllRemoteDevices(), IsEmpty());
  profile_prefs_.SetBoolean(prefs::kSavingBrowserHistoryDisabled, false);

  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_THAT(service_->GetAllRemoteDevices(), IsEmpty());
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());

#if !BUILDFLAG(IS_CHROMEOS)
  identity_test_env_.ClearPrimaryAccount();
  sync_service_.SetSignedOut();
  EXPECT_THAT(service_->GetAllRemoteDevices(), IsEmpty());
#endif
}

// Verifies that `SetDeviceVisibility()` persists hiding and re-enabling a
// device, notifies observers exactly once per actual change, and ignores
// ineligible mutations.
TEST_F(CrossDeviceTabsServiceImplTest, SetDeviceVisibilityPersistsAndGuards) {
  AccountInfo primary = SignInPrimaryAccount();
  SessionSyncPrefs prefs(&profile_prefs_);

  StrictMock<MockCrossDeviceTabsObserver> observer;
  base::ScopedObservation<CrossDeviceTabsService,
                          CrossDeviceTabsService::Observer>
      observation(&observer);
  observation.Observe(service_.get());

  // Hiding and repeating idempotently fires exactly one notification.
  EXPECT_CALL(observer, OnCrossDeviceTabsChanged()).Times(1);
  service_->SetDeviceVisibility(kPhoneGuid, SessionVisibility::kHidden);
  service_->SetDeviceVisibility(kPhoneGuid, SessionVisibility::kHidden);
  EXPECT_EQ(prefs.GetSessionVisibility(kPhoneGuid), SessionVisibility::kHidden);

  // Restoring to `kVisible` and repeating idempotently fires one more
  // notification.
  EXPECT_CALL(observer, OnCrossDeviceTabsChanged()).Times(1);
  service_->SetDeviceVisibility(kPhoneGuid, SessionVisibility::kVisible);
  service_->SetDeviceVisibility(kPhoneGuid, SessionVisibility::kVisible);
  EXPECT_EQ(prefs.GetSessionVisibility(kPhoneGuid),
            SessionVisibility::kVisible);

  // Policy-disabled, auth error, and signed-out calls are no-ops.
  EXPECT_CALL(observer, OnCrossDeviceTabsChanged()).Times(2);
  profile_prefs_.SetBoolean(prefs::kSavingBrowserHistoryDisabled, true);
  service_->SetDeviceVisibility(kPhoneGuid, SessionVisibility::kHidden);
  EXPECT_EQ(prefs.GetSessionVisibility(kPhoneGuid),
            SessionVisibility::kVisible);
  profile_prefs_.SetBoolean(prefs::kSavingBrowserHistoryDisabled, false);

  EXPECT_CALL(observer, OnCrossDeviceTabsChanged()).Times(2);
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  service_->SetDeviceVisibility(kPhoneGuid, SessionVisibility::kHidden);
  EXPECT_EQ(prefs.GetSessionVisibility(kPhoneGuid),
            SessionVisibility::kVisible);
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());

#if !BUILDFLAG(IS_CHROMEOS)
  // Sign-out emits multiple `IdentityManager` notifications; clear expectations
  // afterward so the signed-out `SetDeviceVisibility()` call is verified to
  // emit none.
  Mock::VerifyAndClearExpectations(&observer);
  EXPECT_CALL(observer, OnCrossDeviceTabsChanged()).Times(AtLeast(1));
  identity_test_env_.ClearPrimaryAccount();
  sync_service_.SetSignedOut();
  Mock::VerifyAndClearExpectations(&observer);
  service_->SetDeviceVisibility(kPhoneGuid, SessionVisibility::kHidden);
  EXPECT_EQ(prefs.GetSessionVisibility(kPhoneGuid),
            SessionVisibility::kVisible);
#endif

  EXPECT_CALL(observer, OnCrossDeviceTabsServiceShutdown()).WillOnce([&] {
    observation.Reset();
  });
  service_->Shutdown();
}

// Verifies that `GetAllRemoteDevices()` and `SetDeviceVisibility()` remain
// active for `ConsentLevel::kSync` (`kSyncing`) accounts and become inactive
// when a persistent auth error puts the account in `kSyncPaused`.
TEST_F(CrossDeviceTabsServiceImplTest,
       VisibilityApiSupportsSyncingAndBlocksSyncPaused) {
  AccountInfo primary = SignInPrimaryAccount(ConsentLevel::kSync);
  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kAndroid)
          .WithGuid(kPhoneGuid)
          .WithClientName("Pixel 9")
          .WithLastUpdatedTimestamp(base::Time::Now() - base::Minutes(5))
          .Build());
  SessionSyncPrefs prefs(&profile_prefs_);

  EXPECT_THAT(
      service_->GetAllRemoteDevices(),
      ElementsAre(IsVisibilityEntry(kPhoneGuid, SessionVisibility::kVisible)));

  service_->SetDeviceVisibility(kPhoneGuid, SessionVisibility::kHidden);
  EXPECT_EQ(prefs.GetSessionVisibility(kPhoneGuid), SessionVisibility::kHidden);
  EXPECT_THAT(
      service_->GetAllRemoteDevices(),
      ElementsAre(IsVisibilityEntry(kPhoneGuid, SessionVisibility::kHidden)));

  // A persistent refresh-token error on a `ConsentLevel::kSync` account maps to
  // `kSyncPaused`, blocking reads and writes.
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_THAT(service_->GetAllRemoteDevices(), IsEmpty());
  service_->SetDeviceVisibility(kPhoneGuid, SessionVisibility::kVisible);
  EXPECT_EQ(prefs.GetSessionVisibility(kPhoneGuid), SessionVisibility::kHidden);
}

#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

using CrossDeviceTabsServiceImplVisibilityDisabledDeathTest =
    CrossDeviceTabsServiceImplVisibilityDisabledTest;

// Verifies that calling `GetAllRemoteDevices()` or `SetDeviceVisibility()`
// when `SessionSyncPrefs::IsDeviceTabVisibilityEnabled()` is false triggers a
// `CHECK` failure.
TEST_F(CrossDeviceTabsServiceImplVisibilityDisabledDeathTest,
       GetAllRemoteDevicesAndSetVisibilityCheckFeatureEnabled) {
  SignInPrimaryAccount();
  EXPECT_CHECK_DEATH((void)service_->GetAllRemoteDevices());
  EXPECT_CHECK_DEATH(
      service_->SetDeviceVisibility(kPhoneGuid, SessionVisibility::kHidden));
}

// Verifies that Android clients predating M156 or reporting an unparsable
// `chrome_version()` are treated as `kEnabled` even when `SESSIONS` is omitted
// from `interested_data_types()`, retaining open tabs and high-precision
// session timestamps, while M156+ Android (including suffixed non-Stable and
// developer builds) and older non-Android clients report `kDisabled` and
// suppress foreign sessions and tabs.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotTreatsLegacyAndroidWithoutSessionsAsEnabled) {
  SignInPrimaryAccount();
  const base::Time now = base::Time::Now();

  auto add_foreign_session_with_tab =
      [&](const std::string& guid, const std::string& name,
          base::Time session_time, int tab_id) -> const sessions::SessionTab* {
    open_tabs_ui_delegate()->AddForeignSession(
        CreateForeignSession(guid, name, session_time, FormFactor::kPhone));
    return open_tabs_ui_delegate()->AddTabToForeignSession(
        guid, GURL("https://" + guid + ".example.com"),
        SessionID::FromSerializedValue(tab_id));
  };

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid("android_m155")
                               .WithClientName("Old Pixel")
                               .WithChromeVersion("155.0.8049.0")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Hours(1))
                               .Build());
  const sessions::SessionTab* m155_tab = add_foreign_session_with_tab(
      "android_m155", "Old Pixel", now - base::Minutes(1), 501);

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid("android_m155_canary")
                               .WithClientName("Old Canary Pixel")
                               .WithChromeVersion("155.0.8049.0 canary")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Hours(2))
                               .Build());
  const sessions::SessionTab* m155_canary_tab = add_foreign_session_with_tab(
      "android_m155_canary", "Old Canary Pixel", now - base::Minutes(2), 502);

  // Default `TestDeviceInfoBuilder` uses `"chrome_version"`, exercising the
  // unparsable version fail-open path.
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid("android_unparsable_version")
                               .WithClientName("Unknown Version Pixel")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Hours(3))
                               .Build());
  const sessions::SessionTab* unparsable_tab = add_foreign_session_with_tab(
      "android_unparsable_version", "Unknown Version Pixel",
      now - base::Minutes(3), 503);

  // Leading-space modifier with no numeric prefix also fails open.
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid("android_leading_space_version")
                               .WithClientName("Leading Space Pixel")
                               .WithChromeVersion(" canary")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Hours(4))
                               .Build());
  const sessions::SessionTab* leading_space_tab = add_foreign_session_with_tab(
      "android_leading_space_version", "Leading Space Pixel",
      now - base::Minutes(4), 504);

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid("android_m156_stable")
                               .WithClientName("New Stable Pixel")
                               .WithChromeVersion("156.0.0.0")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Hours(5))
                               .Build());
  add_foreign_session_with_tab("android_m156_stable", "New Stable Pixel",
                               now - base::Minutes(5), 505);

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid("android_m156_canary")
                               .WithClientName("New Canary Pixel")
                               .WithChromeVersion("156.0.8100.0 canary")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Hours(6))
                               .Build());
  add_foreign_session_with_tab("android_m156_canary", "New Canary Pixel",
                               now - base::Minutes(6), 506);

  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kAndroid)
          .WithGuid("android_m156_dev_build")
          .WithClientName("New Dev Build Pixel")
          .WithChromeVersion("156.0.8100.0 (Developer Build)")
          .WithInterestedDataTypes({syncer::DEVICE_INFO})
          .WithLastUpdatedTimestamp(now - base::Hours(7))
          .Build());
  add_foreign_session_with_tab("android_m156_dev_build", "New Dev Build Pixel",
                               now - base::Minutes(7), 507);

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kIOS)
                               .WithGuid("ios_m150")
                               .WithClientName("Old iPhone")
                               .WithChromeVersion("150.0.0.0")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Hours(8))
                               .Build());
  add_foreign_session_with_tab("ios_m150", "Old iPhone", now - base::Minutes(8),
                               508);

  CrossDeviceTabsService::Snapshot snapshot = GetSnapshot();
  EXPECT_EQ(snapshot.status, CrossDeviceTabsService::Status::kAvailable);
  EXPECT_THAT(
      snapshot.visible_devices,
      ElementsAre(
          AllOf(
              IsDeviceEntry("android_m155", RemoteDeviceTabSyncState::kEnabled,
                            ElementsAre(m155_tab)),
              HasLastUpdatedTimestamp(now - base::Minutes(1),
                                      /*expected_high_precision=*/true)),
          AllOf(IsDeviceEntry("android_m155_canary",
                              RemoteDeviceTabSyncState::kEnabled,
                              ElementsAre(m155_canary_tab)),
                HasLastUpdatedTimestamp(now - base::Minutes(2),
                                        /*expected_high_precision=*/true)),
          AllOf(IsDeviceEntry("android_unparsable_version",
                              RemoteDeviceTabSyncState::kEnabled,
                              ElementsAre(unparsable_tab)),
                HasLastUpdatedTimestamp(now - base::Minutes(3),
                                        /*expected_high_precision=*/true)),
          AllOf(IsDeviceEntry("android_leading_space_version",
                              RemoteDeviceTabSyncState::kEnabled,
                              ElementsAre(leading_space_tab)),
                HasLastUpdatedTimestamp(now - base::Minutes(4),
                                        /*expected_high_precision=*/true)),
          AllOf(IsDeviceEntry("android_m156_stable",
                              RemoteDeviceTabSyncState::kDisabled, IsEmpty()),
                HasLastUpdatedTimestamp(now - base::Hours(5),
                                        /*expected_high_precision=*/false)),
          AllOf(IsDeviceEntry("android_m156_canary",
                              RemoteDeviceTabSyncState::kDisabled, IsEmpty()),
                HasLastUpdatedTimestamp(now - base::Hours(6),
                                        /*expected_high_precision=*/false)),
          AllOf(IsDeviceEntry("android_m156_dev_build",
                              RemoteDeviceTabSyncState::kDisabled, IsEmpty()),
                HasLastUpdatedTimestamp(now - base::Hours(7),
                                        /*expected_high_precision=*/false)),
          AllOf(IsDeviceEntry("ios_m150", RemoteDeviceTabSyncState::kDisabled,
                              IsEmpty()),
                HasLastUpdatedTimestamp(now - base::Hours(8),
                                        /*expected_high_precision=*/false))));
}

// Verifies that a freshly pulsed device whose foreign session is older than the
// 14-day `kActiveRecencyThreshold` retains coarse `DeviceInfo` recency and does
// not surface expired open tabs, while a foreign session at the exact 14-day
// boundary still surfaces its open tabs with a high-precision timestamp.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotIgnoresStaleForeignSessionOnFreshDevice) {
  SignInPrimaryAccount();
  const base::Time now = base::Time::Now();

  // Foreign session 1 microsecond past `kActiveRecencyThreshold` is omitted.
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kMac)
                               .WithGuid(kMacGuid)
                               .WithClientName("Fresh Mac")
                               .WithLastUpdatedTimestamp(now - base::Days(1))
                               .Build());
  open_tabs_ui_delegate()->AddForeignSession(CreateForeignSession(
      kMacGuid, "Fresh Mac",
      now - kActiveRecencyThreshold - base::Microseconds(1),
      FormFactor::kDesktop));
  open_tabs_ui_delegate()->AddTabToForeignSession(
      kMacGuid, GURL("https://expired-session.example.com"),
      SessionID::FromSerializedValue(401));

  // Foreign session at the exact `now - kActiveRecencyThreshold` boundary stays
  // included, surfacing open tabs and high-precision recency.
  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kMac)
          .WithGuid(kMacCanaryGuid)
          .WithClientName("Boundary Mac")
          .WithLastUpdatedTimestamp(now - kActiveRecencyThreshold)
          .Build());
  open_tabs_ui_delegate()->AddForeignSession(CreateForeignSession(
      kMacCanaryGuid, "Boundary Mac", now - kActiveRecencyThreshold,
      FormFactor::kDesktop));
  const sessions::SessionTab* boundary_tab =
      open_tabs_ui_delegate()->AddTabToForeignSession(
          kMacCanaryGuid, GURL("https://boundary-session.example.com"),
          SessionID::FromSerializedValue(402));

  CrossDeviceTabsService::Snapshot snapshot = GetSnapshot();
  EXPECT_EQ(snapshot.status, CrossDeviceTabsService::Status::kAvailable);
  EXPECT_THAT(
      snapshot.visible_devices,
      ElementsAre(
          AllOf(IsDeviceEntry(kMacGuid, RemoteDeviceTabSyncState::kEnabled,
                              IsEmpty()),
                HasLastUpdatedTimestamp(now - base::Days(1),
                                        /*expected_high_precision=*/false)),
          AllOf(
              IsDeviceEntry(kMacCanaryGuid, RemoteDeviceTabSyncState::kEnabled,
                            ElementsAre(boundary_tab)),
              HasLastUpdatedTimestamp(now - kActiveRecencyThreshold,
                                      /*expected_high_precision=*/true))));

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  // `GetAllRemoteDevices()` also omits the expired foreign session timestamp
  // while keeping high-precision recency at the exact 14-day boundary.
  EXPECT_THAT(
      service_->GetAllRemoteDevices(),
      ElementsAre(
          AllOf(IsVisibilityEntry(kMacGuid, SessionVisibility::kVisible),
                HasVisibilityLastUpdatedTimestamp(
                    now - base::Days(1), /*expected_high_precision=*/false)),
          AllOf(IsVisibilityEntry(kMacCanaryGuid, SessionVisibility::kVisible),
                HasVisibilityLastUpdatedTimestamp(
                    now - kActiveRecencyThreshold,
                    /*expected_high_precision=*/true))));
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
}

// Verifies that `AddObserver()` / `RemoveObserver()` lazily attach upstream
// observations across all 5 upstream sources, detach when the last observer is
// removed, handle re-entrant observer changes inside notifications, notify on
// `Shutdown()` once, and still allow `RemoveObserver()` after `Shutdown()`.
TEST_F(CrossDeviceTabsServiceImplTest,
       ObserversNotifyAllUpstreamSourcesAndManageLazyLifecycle) {
  StrictMock<MockCrossDeviceTabsObserver> observer1;
  StrictMock<MockCrossDeviceTabsObserver> observer2;

  // Before observing, upstream mutations do not invoke any observers.
  session_sync_service_->NotifyForeignSessionsChanged();
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid(kPhoneGuid)
                               .WithClientName(kPhoneName)
                               .Build());
  sync_service_.FireStateChanged();

  service_->AddObserver(&observer1);
  service_->AddObserver(&observer2);

  // 1. Foreign sessions changed.
  EXPECT_CALL(observer1, OnCrossDeviceTabsChanged()).Times(1);
  EXPECT_CALL(observer2, OnCrossDeviceTabsChanged()).Times(1);
  session_sync_service_->NotifyForeignSessionsChanged();

  // 2. `DeviceInfoTracker` changed.
  EXPECT_CALL(observer1, OnCrossDeviceTabsChanged()).Times(1);
  EXPECT_CALL(observer2, OnCrossDeviceTabsChanged()).Times(1);
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kMac)
                               .WithGuid(kMacGuid)
                               .WithClientName("MacBook")
                               .Build());

  // 3. `SyncService` state changed.
  EXPECT_CALL(observer1, OnCrossDeviceTabsChanged()).Times(1);
  EXPECT_CALL(observer2, OnCrossDeviceTabsChanged()).Times(1);
  sync_service_.FireStateChanged();

  // 4. History-saving and sign-in policy prefs changed.
  EXPECT_CALL(observer1, OnCrossDeviceTabsChanged()).Times(1);
  EXPECT_CALL(observer2, OnCrossDeviceTabsChanged()).Times(1);
  profile_prefs_.SetBoolean(prefs::kSavingBrowserHistoryDisabled, true);
  EXPECT_CALL(observer1, OnCrossDeviceTabsChanged()).Times(1);
  EXPECT_CALL(observer2, OnCrossDeviceTabsChanged()).Times(1);
  profile_prefs_.SetBoolean(prefs::kSavingBrowserHistoryDisabled, false);
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_CALL(observer1, OnCrossDeviceTabsChanged()).Times(1);
  EXPECT_CALL(observer2, OnCrossDeviceTabsChanged()).Times(1);
  profile_prefs_.SetBoolean(prefs::kSigninAllowed, false);
  EXPECT_CALL(observer1, OnCrossDeviceTabsChanged()).Times(1);
  EXPECT_CALL(observer2, OnCrossDeviceTabsChanged()).Times(1);
  profile_prefs_.SetBoolean(prefs::kSigninAllowed, true);
#endif

  // 5. `IdentityManager` changed (primary account / cookie / auth error).
  service_->RemoveObserver(&observer1);
  service_->RemoveObserver(&observer2);
  int identity_notifications = 0;
  StrictMock<MockCrossDeviceTabsObserver> id_observer;
  EXPECT_CALL(id_observer, OnCrossDeviceTabsChanged()).WillRepeatedly([&]() {
    ++identity_notifications;
  });
  service_->AddObserver(&id_observer);
  SignInPrimaryAccount();
  EXPECT_GT(identity_notifications, 0);

  // Removing the last observer stops upstream observation; re-adding an
  // observer re-attaches cleanly.
  service_->RemoveObserver(&id_observer);
  session_sync_service_->NotifyForeignSessionsChanged();
  sync_service_.FireStateChanged();

  StrictMock<MockCrossDeviceTabsObserver> reattached;
  service_->AddObserver(&reattached);
  EXPECT_CALL(reattached, OnCrossDeviceTabsChanged()).Times(1);
  sync_service_.FireStateChanged();

  // Re-entrant removal and addition inside a notification callback must keep
  // upstream observation attached without double-registering.
  StrictMock<MockCrossDeviceTabsObserver> replacement;
  EXPECT_CALL(reattached, OnCrossDeviceTabsChanged()).WillOnce([&]() {
    service_->RemoveObserver(&reattached);
    service_->AddObserver(&replacement);
  });
  EXPECT_CALL(replacement, OnCrossDeviceTabsChanged()).Times(1);
  sync_service_.FireStateChanged();
  EXPECT_CALL(replacement, OnCrossDeviceTabsChanged()).Times(1);
  sync_service_.FireStateChanged();

  // `Shutdown()` notifies active observers once (and is idempotent on repeat
  // calls), stops all upstream observations, and still allows
  // `RemoveObserver()`.
  EXPECT_CALL(replacement, OnCrossDeviceTabsServiceShutdown()).Times(1);
  service_->Shutdown();
  service_->Shutdown();
  service_->RemoveObserver(&replacement);
  session_sync_service_->NotifyForeignSessionsChanged();
}

// Verifies that removing all observers resets `PrefChangeRegistrar` so
// destroying `PrefService` after `Shutdown()` and before
// `~CrossDeviceTabsServiceImpl()` leaves no dangling `raw_ptr`.
TEST_F(CrossDeviceTabsServiceImplTest,
       ShutdownAfterObserverDetachAllowsPrefServiceDestruction) {
  auto owned_profile_prefs = std::make_unique<TestingPrefServiceSimple>();
  SessionSyncPrefs::RegisterProfilePrefs(owned_profile_prefs->registry());
  owned_profile_prefs->registry()->RegisterBooleanPref(
      prefs::kSavingBrowserHistoryDisabled, /*default_value=*/false);
#if !BUILDFLAG(IS_CHROMEOS)
  owned_profile_prefs->registry()->RegisterBooleanPref(prefs::kSigninAllowed,
                                                       /*default_value=*/true);
#endif

  auto owned_session_sync_service =
      std::make_unique<FakeSessionSyncService>(owned_profile_prefs.get());
  auto local_service = std::make_unique<CrossDeviceTabsServiceImpl>(
      owned_profile_prefs.get(), &local_state_, &sync_service_,
      identity_test_env_.identity_manager(), &account_preview_service_,
      &device_info_tracker_, owned_session_sync_service.get());

  // Attach and detach an observer, then shut down and destroy upstream
  // dependencies before `local_service` is destroyed.
  StrictMock<MockCrossDeviceTabsObserver> observer;
  local_service->AddObserver(&observer);
  local_service->RemoveObserver(&observer);
  local_service->Shutdown();
  owned_session_sync_service.reset();
  owned_profile_prefs.reset();
  local_service.reset();
}

}  // namespace
}  // namespace sync_sessions
