// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_sessions/cross_device_tabs_service_impl.h"

#include <memory>
#include <string>

#include "base/test/task_environment.h"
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
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_sessions/cross_device_tabs_service.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "components/signin/public/base/signin_pref_names.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/test/scoped_feature_list.h"
#include "components/signin/public/base/signin_switches.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace sync_sessions {
namespace {

using ::signin::AccountPreviewDataService;
using ::signin::ConsentLevel;
using ::signin::IdentityTestEnvironment;
using ::signin::TestAccountPreviewDataService;
using ::syncer::TestSyncService;
using ::syncer::UserSelectableType;
using ::testing::Test;

constexpr char kPrimaryEmail[] = "primary@example.com";

#if BUILDFLAG(IS_ANDROID)
base::test::ScopedFeatureList CreateRestrictSigninFeatureList(bool enabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatureState(
      switches::kSupportRestrictSigninToPatternPolicy, enabled);
  return feature_list;
}
#endif  // BUILDFLAG(IS_ANDROID)

class CrossDeviceTabsServiceImplTest : public Test {
 public:
#if BUILDFLAG(IS_ANDROID)
  explicit CrossDeviceTabsServiceImplTest(
      bool enable_restrict_signin_to_pattern = true)
      : scoped_feature_list_(CreateRestrictSigninFeatureList(
            enable_restrict_signin_to_pattern)) {}
#endif  // BUILDFLAG(IS_ANDROID)

  void SetUp() override {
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
        identity_test_env_.identity_manager(), &account_preview_data_service_);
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

#if BUILDFLAG(IS_ANDROID)
  // On Android, the username pattern is applied only when this flag is enabled.
  base::test::ScopedFeatureList scoped_feature_list_;
#endif  // BUILDFLAG(IS_ANDROID)
  base::test::TaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  TestingPrefServiceSimple profile_prefs_;
  TestingPrefServiceSimple local_state_;
  TestSyncService sync_service_;
  IdentityTestEnvironment identity_test_env_{&test_url_loader_factory_};
  TestAccountPreviewDataService account_preview_data_service_;
  std::unique_ptr<CrossDeviceTabsServiceImpl> service_;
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
      /*account_preview_data_service=*/nullptr);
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
            /*enable_restrict_signin_to_pattern=*/false) {}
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
  owned_profile_prefs->registry()->RegisterBooleanPref(
      prefs::kSavingBrowserHistoryDisabled, /*default_value=*/false);
#if !BUILDFLAG(IS_CHROMEOS)
  owned_profile_prefs->registry()->RegisterBooleanPref(prefs::kSigninAllowed,
                                                       /*default_value=*/true);
#endif
  auto owned_sync = std::make_unique<TestSyncService>();
  auto owned_identity = std::make_unique<IdentityTestEnvironment>();

  CrossDeviceTabsServiceImpl scoped_service(
      owned_profile_prefs.get(), &local_state_, owned_sync.get(),
      owned_identity->identity_manager(), &account_preview_data_service_);
  scoped_service.Shutdown();
  owned_identity.reset();
  owned_sync.reset();
  owned_profile_prefs.reset();
  EXPECT_EQ(scoped_service.GetSnapshot().status,
            CrossDeviceTabsService::Status::kUnavailable);
}

}  // namespace
}  // namespace sync_sessions
