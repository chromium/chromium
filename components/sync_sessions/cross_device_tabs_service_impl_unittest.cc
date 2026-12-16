// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_sessions/cross_device_tabs_service_impl.h"

#include <memory>
#include <string>

#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/history/core/common/pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/core/browser/account_preview_data_service.h"
#include "components/signin/core/browser/test_account_preview_data_service.h"
#include "components/signin/public/base/consent_level.h"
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
#include "components/sync_sessions/session_sync_prefs.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "components/signin/public/base/signin_pref_names.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "components/signin/public/base/signin_switches.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace sync_sessions {
namespace {

using ::signin::AccountPreviewDataService;
using ::signin::ConsentLevel;
using ::signin::IdentityTestEnvironment;
using ::signin::TestAccountPreviewDataService;
using ::syncer::FakeDeviceInfoTracker;
using ::syncer::TestDeviceInfoBuilder;
using ::syncer::TestSyncService;
using ::syncer::UserSelectableType;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::ExplainMatchResult;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::Test;

constexpr base::TimeDelta kActiveRecencyThreshold = base::Days(14);
using OsType = ::syncer::DeviceInfo::OsType;

constexpr char kPrimaryEmail[] = "primary@example.com";
constexpr char kLocalGuid[] = "local_guid";
constexpr char kPhoneGuid[] = "phone_guid";
constexpr char kPhoneName[] = "Pixel 9";
constexpr char kTabletGuid[] = "tablet_guid";
constexpr char kMacGuid[] = "mac_guid";
constexpr char kMacCanaryGuid[] = "mac_canary_guid";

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

    service_ = std::make_unique<CrossDeviceTabsServiceImpl>(
        &profile_prefs_, &local_state_, &sync_service_,
        identity_test_env_.identity_manager(), &account_preview_data_service_,
        &device_info_tracker_);
  }

  void TearDown() override {
    if (service_) {
      service_->Shutdown();
    }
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

  base::test::ScopedFeatureList scoped_feature_list_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  network::TestURLLoaderFactory test_url_loader_factory_;
  TestingPrefServiceSimple profile_prefs_;
  TestingPrefServiceSimple local_state_;
  TestSyncService sync_service_;
  IdentityTestEnvironment identity_test_env_{&test_url_loader_factory_};
  TestAccountPreviewDataService account_preview_data_service_;
  FakeDeviceInfoTracker device_info_tracker_;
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
// saving is disabled, local sync is enabled, Sync is disabled by enterprise
// policy, or `kTabs` (unlike `kHistory`) is managed by policy or custodian.
TEST_F(CrossDeviceTabsServiceImplTest, GetSnapshotPolicyGates) {
  SignInPrimaryAccount();

  // `kSavingBrowserHistoryDisabled` reports `kUnavailable`.
  profile_prefs_.SetBoolean(prefs::kSavingBrowserHistoryDisabled, true);
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kUnavailable);
  profile_prefs_.SetBoolean(prefs::kSavingBrowserHistoryDisabled, false);

  // Local sync (roaming profile mode) reports `kUnavailable`.
  sync_service_.SetLocalSyncEnabled(true);
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kUnavailable);
  sync_service_.SetLocalSyncEnabled(false);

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
// including ChromeOS, `prefs::kSigninAllowed == false`, and local sync mode.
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

  // When web-signed-in, disallowing sign-in or enabling local sync suppresses
  // `promo_account` and reports `kUnavailable`.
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
  profile_prefs_.SetBoolean(prefs::kSigninAllowed, true);

  sync_service_.SetLocalSyncEnabled(true);
  CrossDeviceTabsService::Snapshot local_sync = GetSnapshot();
  EXPECT_EQ(local_sync.status, CrossDeviceTabsService::Status::kUnavailable);
  EXPECT_FALSE(local_sync.promo_account.has_value());
#endif  // BUILDFLAG(IS_CHROMEOS)
}

#if !BUILDFLAG(IS_CHROMEOS)
// Verifies that web-signed-in promo account resolution defaults to the first
// cookie account, honors `AccountPreviewDataService` when matching, and ignores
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

  account_preview_data_service_.SetPreferredAccountForSignin(
      AccountPreviewDataService::AccountPreviewPreference{
          .gaia_id = second.GetGaiaId()});

  CrossDeviceTabsService::Snapshot preferred_promo = GetSnapshot();
  EXPECT_EQ(preferred_promo.status, CrossDeviceTabsService::Status::kSignedOut);
  ASSERT_TRUE(preferred_promo.promo_account.has_value());
  EXPECT_EQ(preferred_promo.promo_account->GetGaiaId(), second.GetGaiaId());

  // An unknown preferred Gaia ID leaves cookie ordering unchanged.
  account_preview_data_service_.SetPreferredAccountForSignin(
      AccountPreviewDataService::AccountPreviewPreference{
          .gaia_id = GaiaId("unknown_gaia")});
  CrossDeviceTabsService::Snapshot unknown_preferred = GetSnapshot();
  ASSERT_TRUE(unknown_preferred.promo_account.has_value());
  EXPECT_EQ(unknown_preferred.promo_account->GetGaiaId(), first.GetGaiaId());
}

// Verifies that null `local_state` and null `AccountPreviewDataService` fall
// back cleanly to the first web-signed-in cookie account without crashing.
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
      /*account_preview_data_service=*/nullptr,
      /*device_info_tracker=*/nullptr);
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

// Verifies that disabling local `kTabs` reports `kLocalTabSyncOff`, whereas
// disabling `kHistory` alone keeps cross-device tabs eligible.
TEST_F(CrossDeviceTabsServiceImplTest, GetSnapshotLocalTabSyncSelection) {
  SignInPrimaryAccount();

  // Disabling local `kTabs` reports `kLocalTabSyncOff` even when
  // `kHistory` remains selected.
  sync_service_.GetUserSettings()->SetSelectedType(UserSelectableType::kTabs,
                                                   /*is_type_on=*/false);
  EXPECT_EQ(GetSnapshot().status,
            CrossDeviceTabsService::Status::kLocalTabSyncOff);

  // Re-enabling `kTabs` while turning off only `kHistory` keeps cross-device
  // tabs eligible.
  sync_service_.GetUserSettings()->SetSelectedType(UserSelectableType::kTabs,
                                                   /*is_type_on=*/true);
  sync_service_.GetUserSettings()->SetSelectedType(UserSelectableType::kHistory,
                                                   /*is_type_on=*/false);
  EXPECT_EQ(GetSnapshot().status,
            CrossDeviceTabsService::Status::kNoOtherDevices);
}

// Verifies that `Shutdown()` transitions `GetSnapshot()` to `kUnavailable`
// (clearing any `promo_account`), is idempotent across repeated calls, and
// releases raw pointers so upstream services can be destroyed before
// `~CrossDeviceTabsServiceImpl()`.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotReturnsUnavailableAfterShutdown) {
  // `promo_account` is cleared on `Shutdown()`.
  AccountInfo primary = SignInPrimaryAccount(ConsentLevel::kSignin);
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  ASSERT_TRUE(GetSnapshot().promo_account.has_value());

  service_->Shutdown();
  service_->Shutdown();
  CrossDeviceTabsService::Snapshot after_shutdown = GetSnapshot();
  EXPECT_EQ(after_shutdown.status,
            CrossDeviceTabsService::Status::kUnavailable);
  EXPECT_FALSE(after_shutdown.promo_account.has_value());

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

  CrossDeviceTabsServiceImpl scoped_service(
      owned_profile_prefs.get(), &local_state_, owned_sync.get(),
      owned_identity->identity_manager(), &account_preview_data_service_,
      owned_tracker.get());
  scoped_service.Shutdown();
  owned_tracker.reset();
  owned_identity.reset();
  owned_sync.reset();
  owned_profile_prefs.reset();
  EXPECT_EQ(scoped_service.GetSnapshot().status,
            CrossDeviceTabsService::Status::kUnavailable);
}

// Verifies that local devices, non-Chrome devices, and stale (`> 14 days`)
// devices are excluded from `GetSnapshot()`, while devices at the exact 14-day
// `kActiveRecencyThreshold` boundary remain included, and that a null or
// non-syncing `DeviceInfoTracker` returns `kNoOtherDevices`.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotExcludesLocalNonChromeStaleAndUnsyncedTracker) {
  SignInPrimaryAccount();
  const base::Time now = base::Time::Now();

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kLinux)
                               .WithGuid(kLocalGuid)
                               .WithClientName("Local Linux")
                               .WithLastUpdatedTimestamp(now)
                               .Build());
  device_info_tracker_.SetLocalCacheGuid(kLocalGuid);

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid("non_chrome_guid")
                               .WithClientName("Play Services")
                               .WithChromeVersion("")
                               .WithLastUpdatedTimestamp(now)
                               .Build());
  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kWindows)
          .WithGuid("stale_guid")
          .WithClientName("Stale PC")
          .WithLastUpdatedTimestamp(now - kActiveRecencyThreshold -
                                    base::Microseconds(1))
          .Build());

  CrossDeviceTabsService::Snapshot empty = GetSnapshot();
  EXPECT_EQ(empty.status, CrossDeviceTabsService::Status::kNoOtherDevices);
  EXPECT_THAT(empty.visible_devices, IsEmpty());

  // Exact `kActiveRecencyThreshold` age (`<= 14 days`) is included, unless the
  // tracker is not syncing or null.
  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kMac)
          .WithGuid(kMacGuid)
          .WithClientName("Boundary Mac")
          .WithLastUpdatedTimestamp(now - kActiveRecencyThreshold)
          .Build());
  CrossDeviceTabsService::Snapshot boundary = GetSnapshot();
  EXPECT_EQ(boundary.status, CrossDeviceTabsService::Status::kAvailable);
  EXPECT_THAT(
      boundary.visible_devices,
      ElementsAre(IsDeviceEntry(
          kMacGuid, CrossDeviceTabsService::RemoteDeviceTabSyncState::kEnabled,
          IsEmpty())));

  device_info_tracker_.SetIsSyncingOverride(false);
  EXPECT_EQ(GetSnapshot().status,
            CrossDeviceTabsService::Status::kNoOtherDevices);

  CrossDeviceTabsServiceImpl null_tracker_service(
      &profile_prefs_, &local_state_, &sync_service_,
      identity_test_env_.identity_manager(), &account_preview_data_service_,
      /*device_info_tracker=*/nullptr);
  EXPECT_EQ(null_tracker_service.GetSnapshot().status,
            CrossDeviceTabsService::Status::kNoOtherDevices);
  null_tracker_service.Shutdown();
}

// Verifies recency ordering, remote `kEnabled` vs `kDisabled` tab-sync state
// (treating empty `interested_data_types()` as `kEnabled`), and hidden-device
// visibility filtering (`kAvailable` -> `kAllDevicesHidden`).
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotResolvesRemoteTabSyncStateAndHiddenTransitions) {
  SignInPrimaryAccount();
  const base::Time now = base::Time::Now();

  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kAndroid)
          .WithGuid(kPhoneGuid)
          .WithClientName(kPhoneName)
          .WithInterestedDataTypes({syncer::SESSIONS, syncer::BOOKMARKS})
          .WithLastUpdatedTimestamp(now - base::Minutes(1))
          .Build());
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kIOS)
                               .WithGuid(kTabletGuid)
                               .WithClientName("iPad")
                               .WithInterestedDataTypes({syncer::BOOKMARKS})
                               .WithLastUpdatedTimestamp(now - base::Minutes(2))
                               .Build());
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kMac)
                               .WithGuid(kMacGuid)
                               .WithClientName("MacBook")
                               .WithInterestedDataTypes({})
                               .WithLastUpdatedTimestamp(now - base::Minutes(3))
                               .Build());

  CrossDeviceTabsService::Snapshot snapshot = GetSnapshot();
  EXPECT_EQ(snapshot.status, CrossDeviceTabsService::Status::kAvailable);
  EXPECT_THAT(
      snapshot.visible_devices,
      ElementsAre(
          IsDeviceEntry(
              kPhoneGuid,
              CrossDeviceTabsService::RemoteDeviceTabSyncState::kEnabled,
              IsEmpty()),
          IsDeviceEntry(
              kTabletGuid,
              CrossDeviceTabsService::RemoteDeviceTabSyncState::kDisabled,
              IsEmpty()),
          IsDeviceEntry(
              kMacGuid,
              CrossDeviceTabsService::RemoteDeviceTabSyncState::kEnabled,
              IsEmpty())));

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  SessionSyncPrefs prefs(&profile_prefs_);
  prefs.SetSessionVisibility(kPhoneGuid, SessionVisibility::kHidden);
  EXPECT_THAT(
      GetSnapshot().visible_devices,
      ElementsAre(
          IsDeviceEntry(
              kTabletGuid,
              CrossDeviceTabsService::RemoteDeviceTabSyncState::kDisabled,
              IsEmpty()),
          IsDeviceEntry(
              kMacGuid,
              CrossDeviceTabsService::RemoteDeviceTabSyncState::kEnabled,
              IsEmpty())));

  prefs.SetSessionVisibility(kTabletGuid, SessionVisibility::kHidden);
  prefs.SetSessionVisibility(kMacGuid, SessionVisibility::kHidden);
  CrossDeviceTabsService::Snapshot all_hidden = GetSnapshot();
  EXPECT_EQ(all_hidden.status,
            CrossDeviceTabsService::Status::kAllDevicesHidden);
  EXPECT_THAT(all_hidden.visible_devices, IsEmpty());
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
}

// Verifies that Apple `DeviceInfo` entries with empty `model_name` fall back to
// `client_name()`, and duplicate remote device names are disambiguated.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotHandlesEmptyAppleModelNamesAndDisambiguatesDuplicates) {
  base::test::ScopedFeatureList disambiguate_feature(
      syncer::kSyncDisambiguateDeviceNamesWithChannel);
  SignInPrimaryAccount();
  const base::Time now = base::Time::Now();

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kIOS)
                               .WithGuid(kPhoneGuid)
                               .WithClientName("iPhone")
                               .WithModelName("")
                               .WithLastUpdatedTimestamp(now - base::Minutes(1))
                               .Build());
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
}

// Verifies that Android clients predating M156 or reporting an unparsable
// `chrome_version()` are treated as `kEnabled` even when `SESSIONS` is omitted
// from `interested_data_types()`, while M156+ Android (including suffixed
// non-Stable/developer builds) and older non-Android clients report
// `kDisabled`.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotTreatsLegacyAndroidWithoutSessionsAsEnabled) {
  SignInPrimaryAccount();
  const base::Time now = base::Time::Now();

  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid("android_m155")
                               .WithClientName("Old Pixel")
                               .WithChromeVersion("155.0.8049.0")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Minutes(1))
                               .Build());
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid("android_m155_canary")
                               .WithClientName("Old Canary Pixel")
                               .WithChromeVersion("155.0.8049.0 canary")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Minutes(2))
                               .Build());
  // Default `TestDeviceInfoBuilder` uses `"chrome_version"`, exercising the
  // unparsable version fail-open path.
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid("android_unparsable_version")
                               .WithClientName("Unknown Version Pixel")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Minutes(3))
                               .Build());
  // Leading-space modifier with no numeric prefix also fails open.
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid("android_leading_space_version")
                               .WithClientName("Leading Space Pixel")
                               .WithChromeVersion(" canary")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Minutes(4))
                               .Build());
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid("android_m156_stable")
                               .WithClientName("New Stable Pixel")
                               .WithChromeVersion("156.0.0.0")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Minutes(5))
                               .Build());
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kAndroid)
                               .WithGuid("android_m156_canary")
                               .WithClientName("New Canary Pixel")
                               .WithChromeVersion("156.0.8100.0 canary")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Minutes(6))
                               .Build());
  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kAndroid)
          .WithGuid("android_m156_dev_build")
          .WithClientName("New Dev Build Pixel")
          .WithChromeVersion("156.0.8100.0 (Developer Build)")
          .WithInterestedDataTypes({syncer::DEVICE_INFO})
          .WithLastUpdatedTimestamp(now - base::Minutes(7))
          .Build());
  device_info_tracker_.Add(TestDeviceInfoBuilder(OsType::kIOS)
                               .WithGuid("ios_m150")
                               .WithClientName("Old iPhone")
                               .WithChromeVersion("150.0.0.0")
                               .WithInterestedDataTypes({syncer::DEVICE_INFO})
                               .WithLastUpdatedTimestamp(now - base::Minutes(8))
                               .Build());

  CrossDeviceTabsService::Snapshot snapshot = GetSnapshot();
  EXPECT_EQ(snapshot.status, CrossDeviceTabsService::Status::kAvailable);
  EXPECT_THAT(
      snapshot.visible_devices,
      ElementsAre(
          IsDeviceEntry(
              "android_m155",
              CrossDeviceTabsService::RemoteDeviceTabSyncState::kEnabled,
              IsEmpty()),
          IsDeviceEntry(
              "android_m155_canary",
              CrossDeviceTabsService::RemoteDeviceTabSyncState::kEnabled,
              IsEmpty()),
          IsDeviceEntry(
              "android_unparsable_version",
              CrossDeviceTabsService::RemoteDeviceTabSyncState::kEnabled,
              IsEmpty()),
          IsDeviceEntry(
              "android_leading_space_version",
              CrossDeviceTabsService::RemoteDeviceTabSyncState::kEnabled,
              IsEmpty()),
          IsDeviceEntry(
              "android_m156_stable",
              CrossDeviceTabsService::RemoteDeviceTabSyncState::kDisabled,
              IsEmpty()),
          IsDeviceEntry(
              "android_m156_canary",
              CrossDeviceTabsService::RemoteDeviceTabSyncState::kDisabled,
              IsEmpty()),
          IsDeviceEntry(
              "android_m156_dev_build",
              CrossDeviceTabsService::RemoteDeviceTabSyncState::kDisabled,
              IsEmpty()),
          IsDeviceEntry(
              "ios_m150",
              CrossDeviceTabsService::RemoteDeviceTabSyncState::kDisabled,
              IsEmpty())));
}

// Verifies that when `kDeviceTabVisibilitySettings` is disabled, persisted
// hidden preferences are ignored when resolving remote devices.
TEST_F(CrossDeviceTabsServiceImplVisibilityDisabledTest,
       IgnoresPersistedHiddenPrefsWhenFeatureDisabled) {
  SignInPrimaryAccount();
  SessionSyncPrefs(&profile_prefs_)
      .SetSessionVisibility(kPhoneGuid, SessionVisibility::kHidden);
  device_info_tracker_.Add(
      TestDeviceInfoBuilder(OsType::kAndroid)
          .WithGuid(kPhoneGuid)
          .WithClientName(kPhoneName)
          .WithLastUpdatedTimestamp(base::Time::Now() - base::Minutes(1))
          .Build());

  CrossDeviceTabsService::Snapshot snapshot = GetSnapshot();
  EXPECT_EQ(snapshot.status, CrossDeviceTabsService::Status::kAvailable);
  EXPECT_THAT(snapshot.visible_devices,
              ElementsAre(IsDeviceEntry(
                  kPhoneGuid,
                  CrossDeviceTabsService::RemoteDeviceTabSyncState::kEnabled,
                  IsEmpty())));
}

}  // namespace
}  // namespace sync_sessions
