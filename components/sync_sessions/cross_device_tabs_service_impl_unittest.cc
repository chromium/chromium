// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_sessions/cross_device_tabs_service_impl.h"

#include <memory>

#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_sessions/cross_device_tabs_service.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "components/signin/public/base/signin_pref_names.h"
#endif

namespace sync_sessions {
namespace {

using ::signin::ConsentLevel;
using ::signin::IdentityTestEnvironment;
using ::syncer::TestSyncService;
using ::syncer::UserSelectableType;
using ::testing::Test;

constexpr char kPrimaryEmail[] = "primary@example.com";

class CrossDeviceTabsServiceImplTest : public Test {
 public:
  void SetUp() override {
#if !BUILDFLAG(IS_CHROMEOS)
    pref_service_.registry()->RegisterBooleanPref(prefs::kSigninAllowed,
                                                  /*default_value=*/true);
#endif
    service_ = std::make_unique<CrossDeviceTabsServiceImpl>(
        &pref_service_, &sync_service_, identity_test_env_.identity_manager());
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

  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple pref_service_;
  TestSyncService sync_service_;
  IdentityTestEnvironment identity_test_env_;
  std::unique_ptr<CrossDeviceTabsServiceImpl> service_;
};

// Verifies signed-out and web-only signed-in snapshot states across platforms,
// including `kUnavailable` on ChromeOS, when local sync is enabled, or when
// browser sign-in is disallowed (`prefs::kSigninAllowed == false`).
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotSignedOutAndSigninDisallowedStates) {
  // Local sync (roaming profile mode) reports `kUnavailable` even when signed
  // in.
  SignInPrimaryAccount();
  sync_service_.SetLocalSyncEnabled(true);
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kUnavailable);
  sync_service_.SetLocalSyncEnabled(false);
  EXPECT_EQ(GetSnapshot().status,
            CrossDeviceTabsService::Status::kNoOtherDevices);

#if BUILDFLAG(IS_CHROMEOS)
  // On ChromeOS, in-browser sign-in is unsupported; constructing a signed-out
  // or web-only signed-in identity environment reports `kUnavailable`.
  IdentityTestEnvironment signed_out_identity;
  CrossDeviceTabsServiceImpl chromeos_signed_out_service(
      &pref_service_, &sync_service_, signed_out_identity.identity_manager());
  EXPECT_EQ(chromeos_signed_out_service.GetSnapshot().status,
            CrossDeviceTabsService::Status::kUnavailable);
  signed_out_identity.MakeAccountAvailable(kPrimaryEmail);
  EXPECT_EQ(chromeos_signed_out_service.GetSnapshot().status,
            CrossDeviceTabsService::Status::kUnavailable);
  chromeos_signed_out_service.Shutdown();
#else
  identity_test_env_.ClearPrimaryAccount();
  sync_service_.SetSignedOut();

  // Signed-out with no web accounts reports `kSignedOut`, or `kUnavailable`
  // when sign-in is disallowed or local sync is enabled.
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kSignedOut);

  pref_service_.SetBoolean(prefs::kSigninAllowed, false);
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kUnavailable);
  pref_service_.SetBoolean(prefs::kSigninAllowed, true);

  sync_service_.SetLocalSyncEnabled(true);
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kUnavailable);
  sync_service_.SetLocalSyncEnabled(false);

  // Web-only signed-in (refresh token without primary account) also reports
  // `kSignedOut` when sign-in is allowed, and `kUnavailable` when disallowed
  // or when local sync is enabled.
  identity_test_env_.MakeAccountAvailable(kPrimaryEmail);
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kSignedOut);

  pref_service_.SetBoolean(prefs::kSigninAllowed, false);
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kUnavailable);
  pref_service_.SetBoolean(prefs::kSigninAllowed, true);

  sync_service_.SetLocalSyncEnabled(true);
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kUnavailable);
#endif  // BUILDFLAG(IS_CHROMEOS)
}

// Verifies that `kSignInPending` and `kSyncPaused` both report `kSignInPending`
// and recover once the persistent auth error is cleared.
TEST_F(CrossDeviceTabsServiceImplTest, GetSnapshotSignInPendingAndSyncPaused) {
  AccountInfo primary = SignInPrimaryAccount(ConsentLevel::kSignin);
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_EQ(GetSnapshot().status,
            CrossDeviceTabsService::Status::kSignInPending);

  // Clearing the error transitions out of `kSignInPending`.
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());
  EXPECT_EQ(GetSnapshot().status,
            CrossDeviceTabsService::Status::kNoOtherDevices);

  // Upgrading to `ConsentLevel::kSync` with a persistent error yields
  // `kSyncPaused`, which also maps to `Status::kSignInPending`.
  SignInPrimaryAccount(ConsentLevel::kSync);
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_EQ(GetSnapshot().status,
            CrossDeviceTabsService::Status::kSignInPending);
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

// Verifies that `Shutdown()` transitions `GetSnapshot()` to `kUnavailable`,
// is idempotent across repeated calls, and releases raw pointers so upstream
// services can be destroyed before `~CrossDeviceTabsServiceImpl()`.
TEST_F(CrossDeviceTabsServiceImplTest,
       GetSnapshotReturnsUnavailableAfterShutdown) {
  SignInPrimaryAccount();
  ASSERT_EQ(GetSnapshot().status,
            CrossDeviceTabsService::Status::kNoOtherDevices);

  service_->Shutdown();
  service_->Shutdown();
  EXPECT_EQ(GetSnapshot().status, CrossDeviceTabsService::Status::kUnavailable);

  // Destroying upstream services after `Shutdown()` and before
  // `~CrossDeviceTabsServiceImpl()` leaves no dangling `raw_ptr`.
  auto owned_prefs = std::make_unique<TestingPrefServiceSimple>();
#if !BUILDFLAG(IS_CHROMEOS)
  owned_prefs->registry()->RegisterBooleanPref(prefs::kSigninAllowed,
                                               /*default_value=*/true);
#endif
  auto owned_sync = std::make_unique<TestSyncService>();
  auto owned_identity = std::make_unique<IdentityTestEnvironment>();

  CrossDeviceTabsServiceImpl scoped_service(owned_prefs.get(), owned_sync.get(),
                                            owned_identity->identity_manager());
  scoped_service.Shutdown();
  owned_identity.reset();
  owned_sync.reset();
  owned_prefs.reset();
  EXPECT_EQ(scoped_service.GetSnapshot().status,
            CrossDeviceTabsService::Status::kUnavailable);
}

}  // namespace
}  // namespace sync_sessions
