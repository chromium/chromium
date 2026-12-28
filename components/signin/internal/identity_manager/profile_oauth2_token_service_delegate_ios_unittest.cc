// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/internal/identity_manager/profile_oauth2_token_service_delegate_ios.h"

#include <optional>

#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/internal/identity_manager/account_tracker_service.h"
#include "components/signin/internal/identity_manager/mock_profile_oauth2_token_service_observer.h"
#include "components/signin/internal/identity_manager/profile_oauth2_token_service_observer.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/base/test_signin_client.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/ios/fake_device_accounts_provider.h"
#include "google_apis/gaia/gaia_urls.h"
#include "google_apis/gaia/oauth2_access_token_consumer.h"
#include "google_apis/gaia/oauth2_access_token_fetcher.h"
#include "google_apis/gaia/oauth2_access_token_manager_test_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/platform_test.h"

using ProviderAccount = DeviceAccountsProvider::DeviceAccountInfo;

namespace {
constexpr char kNoBindingChallenge[] = "";
}

class ProfileOAuth2TokenServiceIOSDelegateTest
    : public PlatformTest,
      public OAuth2AccessTokenConsumer,
      public ProfileOAuth2TokenServiceObserver {
 public:
  ProfileOAuth2TokenServiceIOSDelegateTest()
      : client_(&prefs_),
        last_access_token_error_(GoogleServiceAuthError::AuthErrorNone()) {}

  void SetUp() override {
    AccountTrackerService::RegisterPrefs(prefs_.registry());
    account_tracker_ =
        std::make_unique<AccountTrackerService>(&prefs_, base::FilePath());

    fake_provider_ = new FakeDeviceAccountsProvider();
    oauth2_delegate_.reset(new ProfileOAuth2TokenServiceIOSDelegate(
        &client_, base::WrapUnique(fake_provider_), account_tracker_.get()));
    oauth2_delegate_->SetOnRefreshTokenRevokedNotified(base::DoNothing());
    token_service_observation_.Observe(oauth2_delegate_.get());
  }

  void TearDown() override { oauth2_delegate_->Shutdown(); }

  // OAuth2AccessTokenConsumer implementation.
  void OnGetTokenSuccess(
      const OAuth2AccessTokenConsumer::TokenResponse& token_response) override {
    ++access_token_success_;
  }

  void OnGetTokenFailure(const GoogleServiceAuthError& error) override {
    ++access_token_failure_;
    last_access_token_error_ = error;
  }

  std::string GetConsumerName() const override {
    return "profile_oauth2_token_service_delegate_ios_unittest";
  }

  // ProfileOAuth2TokenServiceObserver implementation.
  void OnRefreshTokenAvailable(const CoreAccountId& account_id) override {
    ++token_available_count_;
  }
  void OnRefreshTokenRevoked(const CoreAccountId& account_id) override {
    ++token_revoked_count_;
  }
  void OnRefreshTokensLoaded() override { ++tokens_loaded_count_; }
  void OnAuthErrorChanged(
      const CoreAccountId& account_id,
      const GoogleServiceAuthError& error,
      signin_metrics::SourceForRefreshTokenOperation source) override {
    ++auth_error_changed_count_;
  }

  void OnAccountsOnDeviceChanged() override {
    ++accounts_on_device_changed_count_;
  }

  void OnAccountOnDeviceUpdated(const AccountInfo& account_info) override {
    ++account_on_device_updated_count_;
    last_account_on_device_updated_ = account_info;
  }

  void ResetObserverCounts() {
    token_available_count_ = 0;
    token_revoked_count_ = 0;
    tokens_loaded_count_ = 0;
    token_available_count_ = 0;
    access_token_failure_ = 0;
    auth_error_changed_count_ = 0;
    accounts_on_device_changed_count_ = 0;
    account_on_device_updated_count_ = 0;
    last_account_on_device_updated_ = AccountInfo();
  }

  CoreAccountId GetAccountId(const ProviderAccount& provider_account) {
    return account_tracker_->PickAccountIdForAccount(
        provider_account.GetGaiaId(), provider_account.GetEmail());
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple prefs_;
  TestSigninClient client_;
  std::unique_ptr<AccountTrackerService> account_tracker_;
  FakeDeviceAccountsProvider* fake_provider_;
  std::unique_ptr<ProfileOAuth2TokenServiceIOSDelegate> oauth2_delegate_;
  TestingOAuth2AccessTokenManagerConsumer consumer_;
  int token_available_count_ = 0;
  int token_revoked_count_ = 0;
  int tokens_loaded_count_ = 0;
  int access_token_success_ = 0;
  int access_token_failure_ = 0;
  int auth_error_changed_count_ = 0;
  int accounts_on_device_changed_count_ = 0;
  int account_on_device_updated_count_ = 0;
  AccountInfo last_account_on_device_updated_;
  GoogleServiceAuthError last_access_token_error_;
  base::ScopedObservation<ProfileOAuth2TokenServiceIOSDelegate,
                          ProfileOAuth2TokenServiceObserver>
      token_service_observation_{this};
};

TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest,
       LoadRevokeCredentialsOneAccount) {
  ProviderAccount account =
      fake_provider_->AddAccount(GaiaId("gaia_1"), "email_1@x");
  oauth2_delegate_->LoadCredentials(GetAccountId(account));
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, token_available_count_);
  EXPECT_EQ(1, tokens_loaded_count_);
  EXPECT_EQ(0, token_revoked_count_);
  EXPECT_EQ(1U, oauth2_delegate_->GetAccounts().size());
  EXPECT_TRUE(oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(account)));

  ResetObserverCounts();
  oauth2_delegate_->RevokeAllCredentials();
  EXPECT_EQ(0, token_available_count_);
  EXPECT_EQ(0, tokens_loaded_count_);
  EXPECT_EQ(1, token_revoked_count_);
  EXPECT_EQ(0U, oauth2_delegate_->GetAccounts().size());
  EXPECT_FALSE(oauth2_delegate_->RefreshTokenIsAvailable(
      CoreAccountId::FromGaiaId(GaiaId("another_account"))));
}

TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest,
       LoadRevokeCredentialsMultipleAccounts) {
  ProviderAccount account1 =
      fake_provider_->AddAccount(GaiaId("gaia_1"), "email_1@x");
  ProviderAccount account2 =
      fake_provider_->AddAccount(GaiaId("gaia_2"), "email_2@x");
  ProviderAccount account3 =
      fake_provider_->AddAccount(GaiaId("gaia_3"), "email_3@x");
  oauth2_delegate_->LoadCredentials(GetAccountId(account1));
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(3, token_available_count_);
  EXPECT_EQ(1, tokens_loaded_count_);
  EXPECT_EQ(0, token_revoked_count_);
  EXPECT_EQ(3U, oauth2_delegate_->GetAccounts().size());
  EXPECT_TRUE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(account1)));
  EXPECT_TRUE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(account2)));
  EXPECT_TRUE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(account3)));

  ResetObserverCounts();
  oauth2_delegate_->RevokeAllCredentials();
  EXPECT_EQ(0, token_available_count_);
  EXPECT_EQ(0, tokens_loaded_count_);
  EXPECT_EQ(3, token_revoked_count_);
  EXPECT_EQ(0U, oauth2_delegate_->GetAccounts().size());
  EXPECT_FALSE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(account1)));
  EXPECT_FALSE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(account2)));
  EXPECT_FALSE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(account3)));
}

TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest,
       LoadCredentialsPrimaryAccountMissing) {
  CoreAccountId primary_account =
      account_tracker_->SeedAccountInfo(GaiaId("gaia_1"), "email_1@x");
  oauth2_delegate_->LoadCredentials(primary_account);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, token_available_count_);
  EXPECT_EQ(1, tokens_loaded_count_);
  EXPECT_EQ(0, token_revoked_count_);
  EXPECT_EQ(1, auth_error_changed_count_);
  EXPECT_EQ(1U, oauth2_delegate_->GetAccounts().size());
  EXPECT_TRUE(oauth2_delegate_->RefreshTokenIsAvailable(primary_account));
  EXPECT_EQ(GoogleServiceAuthError::INVALID_GAIA_CREDENTIALS,
            oauth2_delegate_->GetAuthError(primary_account).state());
  ResetObserverCounts();

  // Reloading the account should not remove the primary account even if it is
  // missing from the device.
  oauth2_delegate_->ReloadAllAccountsFromSystemWithPrimaryAccount(
      primary_account);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0, token_available_count_);
  EXPECT_EQ(0, tokens_loaded_count_);
  EXPECT_EQ(0, token_revoked_count_);
  EXPECT_EQ(0, auth_error_changed_count_);
  EXPECT_EQ(1U, oauth2_delegate_->GetAccounts().size());
  EXPECT_TRUE(oauth2_delegate_->RefreshTokenIsAvailable(primary_account));
  EXPECT_EQ(GoogleServiceAuthError::INVALID_GAIA_CREDENTIALS,
            oauth2_delegate_->GetAuthError(primary_account).state());
}

TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest, ReloadAllAccountsFromSystem) {
  ProviderAccount account1 =
      fake_provider_->AddAccount(GaiaId("gaia_1"), "email_1@x");
  ProviderAccount account2 =
      fake_provider_->AddAccount(GaiaId("gaia_2"), "email_2@x");
  ProviderAccount account3 =
      fake_provider_->AddAccount(GaiaId("gaia_3"), "email_3@x");
  oauth2_delegate_->LoadCredentials(GetAccountId(account1));
  base::RunLoop().RunUntilIdle();

  // Change the accounts.
  ResetObserverCounts();
  fake_provider_->ClearAccounts();
  fake_provider_->AddAccount(account1.GetGaiaId(), account1.GetEmail());
  ProviderAccount account4 =
      fake_provider_->AddAccount(GaiaId("gaia_4"), "email_4@x");
  oauth2_delegate_->ReloadAllAccountsFromSystemWithPrimaryAccount(
      GetAccountId(account1));
  fake_provider_->UpdateAccount(account4.GetGaiaId(), "email_4_new@x");

  EXPECT_EQ(1, token_available_count_);
  EXPECT_EQ(0, tokens_loaded_count_);
  EXPECT_EQ(2, token_revoked_count_);

  // One notification should come from `ClearAccounts` and two from `AddAccount`
  // calls.
  EXPECT_EQ(3, accounts_on_device_changed_count_);
  // One notification should come from `UpdateAccount`.
  EXPECT_EQ(1, account_on_device_updated_count_);

  EXPECT_EQ(2U, oauth2_delegate_->GetAccounts().size());
  EXPECT_TRUE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(account1)));
  EXPECT_FALSE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(account2)));
  EXPECT_FALSE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(account3)));
  EXPECT_TRUE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(account4)));
}

TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest,
       ReloadAllAccountsFromSystemWithPrimaryAccountId) {
  ProviderAccount account1 =
      fake_provider_->AddAccount(GaiaId("gaia_1"), "email_1@x");
  ProviderAccount account2 =
      fake_provider_->AddAccount(GaiaId("gaia_2"), "email_2@x");
  oauth2_delegate_->ReloadAllAccountsFromSystemWithPrimaryAccount(
      GetAccountId(account1));

  EXPECT_EQ(2, token_available_count_);
  EXPECT_EQ(0, tokens_loaded_count_);
  EXPECT_EQ(0, token_revoked_count_);
  EXPECT_EQ(2U, oauth2_delegate_->GetAccounts().size());
  EXPECT_TRUE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(account1)));
  EXPECT_TRUE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(account2)));
}

TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest, StartRequestSuccess) {
  ProviderAccount account1 =
      fake_provider_->AddAccount(GaiaId("gaia_1"), "email_1@x");
  oauth2_delegate_->LoadCredentials(GetAccountId(account1));
  base::RunLoop().RunUntilIdle();

  // Fetch access tokens.
  ResetObserverCounts();
  std::vector<std::string> scopes;
  scopes.push_back("scope");
  std::unique_ptr<OAuth2AccessTokenFetcher> fetcher1(
      oauth2_delegate_->CreateAccessTokenFetcher(
          GetAccountId(account1), oauth2_delegate_->GetURLLoaderFactory(), this,
          kNoBindingChallenge));
  fetcher1->Start("foo", "bar", scopes);
  EXPECT_EQ(0, access_token_success_);
  EXPECT_EQ(0, access_token_failure_);

  ResetObserverCounts();
  fake_provider_->IssueAccessTokenForAllRequests();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1, access_token_success_);
  EXPECT_EQ(0, access_token_failure_);
}

TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest, StartRequestFailure) {
  ProviderAccount account1 =
      fake_provider_->AddAccount(GaiaId("gaia_1"), "email_1@x");
  oauth2_delegate_->LoadCredentials(GetAccountId(account1));
  base::RunLoop().RunUntilIdle();

  // Fetch access tokens.
  ResetObserverCounts();
  std::vector<std::string> scopes;
  scopes.push_back("scope");
  std::unique_ptr<OAuth2AccessTokenFetcher> fetcher1(
      oauth2_delegate_->CreateAccessTokenFetcher(
          GetAccountId(account1), oauth2_delegate_->GetURLLoaderFactory(), this,
          kNoBindingChallenge));
  fetcher1->Start("foo", "bar", scopes);
  EXPECT_EQ(0, access_token_success_);
  EXPECT_EQ(0, access_token_failure_);

  ResetObserverCounts();
  fake_provider_->IssueAccessTokenErrorForAllRequests();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(0, access_token_success_);
  EXPECT_EQ(1, access_token_failure_);
}

// Verifies that UpdateAuthError does nothing after the credentials have been
// revoked.
TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest,
       UpdateAuthErrorAfterRevokeCredentials) {
  ProviderAccount account1 =
      fake_provider_->AddAccount(GaiaId("gaia_1"), "email_1@x");
  oauth2_delegate_->LoadCredentials(GetAccountId(account1));
  base::RunLoop().RunUntilIdle();

  ResetObserverCounts();
  GoogleServiceAuthError error = GoogleServiceAuthError::FromServiceError("");
  oauth2_delegate_->UpdateAuthError(GetAccountId(account1), error);
  EXPECT_EQ(error, oauth2_delegate_->GetAuthError(GetAccountId(account1)));
  EXPECT_EQ(1, auth_error_changed_count_);

  oauth2_delegate_->RevokeAllCredentials();
  ResetObserverCounts();
  oauth2_delegate_->UpdateAuthError(GetAccountId(account1), error);
  EXPECT_EQ(0, auth_error_changed_count_);
}

TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest, GetAuthError) {
  // Accounts have no error by default.
  ProviderAccount account1 =
      fake_provider_->AddAccount(GaiaId("gaia_1"), "email_1@x");
  oauth2_delegate_->LoadCredentials(GetAccountId(account1));
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(GoogleServiceAuthError::AuthErrorNone(),
            oauth2_delegate_->GetAuthError(GetAccountId(account1)));
  // Update the error.
  GoogleServiceAuthError error =
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER);
  oauth2_delegate_->UpdateAuthError(GetAccountId(account1), error);
  EXPECT_EQ(error, oauth2_delegate_->GetAuthError(GetAccountId(account1)));
  // Unknown account has no error.
  EXPECT_EQ(GoogleServiceAuthError::AuthErrorNone(),
            oauth2_delegate_->GetAuthError(
                CoreAccountId::FromGaiaId(GaiaId("gaia_2"))));
}

TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest,
       OnAuthErrorChangedAfterUpdatingCredentials) {
  // Initialize delegate with an empty list of accounts.
  oauth2_delegate_->LoadCredentials(CoreAccountId());
  ProviderAccount account1 =
      fake_provider_->AddAccount(GaiaId("gaia_1"), "email_1@x");
  CoreAccountId account_id = GetAccountId(account1);
  testing::StrictMock<signin::MockProfileOAuth2TokenServiceObserver> observer(
      oauth2_delegate_.get());

  {
    testing::InSequence in_sequence;
    base::RunLoop run_loop;
    EXPECT_CALL(observer, OnRefreshTokenAvailable(account_id))
        .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
    // `OnAuthErrorChanged()` is called after `OnRefreshTokenAvailable()`
    // after adding a new account on iOS.
    EXPECT_CALL(
        observer,
        OnAuthErrorChanged(account_id, GoogleServiceAuthError::AuthErrorNone(),
                           testing::_));
    EXPECT_CALL(observer, OnEndBatchChanges());
    oauth2_delegate_->ReloadAllAccountsFromSystemWithPrimaryAccount(
        std::nullopt);
    run_loop.Run();
    testing::Mock::VerifyAndClearExpectations(&observer);
  }

  {
    testing::InSequence in_sequence;
    // No observer methods are called when a token is updated without changing
    // its error state.
    EXPECT_CALL(observer, OnAuthErrorChanged).Times(0);
    EXPECT_CALL(observer, OnRefreshTokenAvailable).Times(0);
    EXPECT_CALL(observer, OnEndBatchChanges).Times(0);
    oauth2_delegate_->AddOrUpdateAccount(
        account_id, GoogleServiceAuthError::AuthErrorNone());
    testing::Mock::VerifyAndClearExpectations(&observer);
  }
}

// Tests that ProfileOAuth2TokenServiceIOSDelegate loads credentials when there
// is no primary account.
TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest, LoadCredentialWhenSignedOut) {
  ProviderAccount account1 =
      fake_provider_->AddAccount(GaiaId("gaia_1"), "email_1@x");
  ProviderAccount account2 =
      fake_provider_->AddAccount(GaiaId("gaia_2"), "email_2@x");
  oauth2_delegate_->LoadCredentials(CoreAccountId());
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(2, token_available_count_);
  EXPECT_EQ(1, tokens_loaded_count_);
  EXPECT_EQ(0, token_revoked_count_);
  EXPECT_EQ(2U, oauth2_delegate_->GetAccounts().size());
  EXPECT_TRUE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(account1)));
  EXPECT_TRUE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(account2)));
}

// Tests that when `kTrackAllDeviceAccountsIos` is disabled, device-only
// accounts are not seeded into `AccountTrackerService` and
// `OnAccountOnDeviceUpdated` preserves the legacy `AccountInfo` shape without
// populating `account_id` when `kGaiaAccountIdEnforcement` is disabled.
TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest,
       TrackAllDeviceAccountsDisabled_PreservesLegacyBehavior) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{switches::kTrackAllDeviceAccountsIos,
                             switches::kGaiaAccountIdEnforcement});

  ProviderAccount profile_account =
      fake_provider_->AddAccount(GaiaId("gaia_1"), "email_1@x");
  ProviderAccount device_only_account =
      fake_provider_->AddAccountOnDeviceOnly(GaiaId("gaia_2"), "email_2@x");

  oauth2_delegate_->LoadCredentials(GetAccountId(profile_account));

  EXPECT_EQ(1U, account_tracker_->GetAccounts().size());
  EXPECT_TRUE(
      account_tracker_->GetAccountInfo(GetAccountId(device_only_account))
          .IsEmpty());

  ResetObserverCounts();
  fake_provider_->UpdateAccount(profile_account.GetGaiaId(), "email_1_new@x");
  EXPECT_EQ(1, account_on_device_updated_count_);
  EXPECT_TRUE(last_account_on_device_updated_.GetAccountId().empty());
  EXPECT_EQ(last_account_on_device_updated_.GetEmail(), "email_1_new@x");
}

// Tests that `LoadCredentials` itself seeds all device accounts (including
// accounts not in the current profile) and prunes stale accounts when
// `kTrackAllDeviceAccountsIos` is enabled.
TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest,
       TrackAllDeviceAccounts_LoadCredentialsSeedsDeviceAccounts) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{switches::kTrackAllDeviceAccountsIos,
                            switches::kUseAccountInfoFetcherIos},
      /*disabled_features=*/{});

  CoreAccountId stale_account_id =
      account_tracker_->SeedAccountInfo(GaiaId("gaia_stale"), "stale@x");
  ProviderAccount profile_account =
      fake_provider_->AddAccount(GaiaId("gaia_1"), "email_1@x");
  ProviderAccount device_only_account =
      fake_provider_->AddAccountOnDeviceOnly(GaiaId("gaia_2"), "email_2@x");

  // Clear accounts seeded during `AddAccount*()` so `LoadCredentials()` itself
  // is responsible for seeding pre-existing device accounts at startup.
  account_tracker_->RemoveAccount(GetAccountId(profile_account));
  account_tracker_->RemoveAccount(GetAccountId(device_only_account));
  ASSERT_EQ(1U, account_tracker_->GetAccounts().size());

  oauth2_delegate_->LoadCredentials(GetAccountId(profile_account));

  EXPECT_EQ(1U, oauth2_delegate_->GetAccounts().size());
  EXPECT_TRUE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(profile_account)));
  EXPECT_FALSE(oauth2_delegate_->RefreshTokenIsAvailable(
      GetAccountId(device_only_account)));
  EXPECT_TRUE(oauth2_delegate_->RefreshTokenIsAvailableOnDevice(
      GetAccountId(device_only_account)));

  EXPECT_EQ(2U, account_tracker_->GetAccounts().size());
  EXPECT_EQ(account_tracker_->GetAccountInfo(GetAccountId(profile_account))
                .GetEmail(),
            "email_1@x");
  EXPECT_EQ(account_tracker_->GetAccountInfo(GetAccountId(device_only_account))
                .GetEmail(),
            "email_2@x");
  EXPECT_TRUE(account_tracker_->GetAccountInfo(stale_account_id).IsEmpty());
}

// Tests that `OnAccountsOnDeviceChanged` seeds newly added device-only accounts
// and prunes removed device-only accounts, without prematurely removing
// accounts that still have profile refresh tokens.
TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest,
       TrackAllDeviceAccounts_OnAccountsOnDeviceChangedSeedsAndPrunes) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{switches::kTrackAllDeviceAccountsIos,
                            switches::kUseAccountInfoFetcherIos},
      /*disabled_features=*/{});

  ProviderAccount profile_account =
      fake_provider_->AddAccount(GaiaId("gaia_1"), "email_1@x");
  ProviderAccount device_only_1 =
      fake_provider_->AddAccountOnDeviceOnly(GaiaId("gaia_2"), "email_2@x");
  oauth2_delegate_->LoadCredentials(GetAccountId(profile_account));

  // Adding a device-only account seeds it immediately.
  ProviderAccount device_only_2 =
      fake_provider_->AddAccountOnDeviceOnly(GaiaId("gaia_3"), "email_3@x");
  EXPECT_EQ(
      account_tracker_->GetAccountInfo(GetAccountId(device_only_2)).GetEmail(),
      "email_3@x");

  // Removing a device-only account prunes it immediately.
  fake_provider_->RemoveAccount(device_only_1.GetGaiaId());
  EXPECT_TRUE(
      account_tracker_->GetAccountInfo(GetAccountId(device_only_1)).IsEmpty());
  EXPECT_FALSE(
      account_tracker_->GetAccountInfo(GetAccountId(device_only_2)).IsEmpty());

  // Removing a profile account from the device keeps it tracked until profile
  // credentials are reloaded (matching `AccountProfileMapper` event ordering).
  fake_provider_->RemoveAccount(profile_account.GetGaiaId());
  EXPECT_TRUE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(profile_account)));
  EXPECT_FALSE(account_tracker_->GetAccountInfo(GetAccountId(profile_account))
                   .IsEmpty());

  // Reloading profile credentials revokes and removes the removed account.
  oauth2_delegate_->ReloadAllAccountsFromSystemWithPrimaryAccount(std::nullopt);
  EXPECT_FALSE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(profile_account)));
  EXPECT_TRUE(account_tracker_->GetAccountInfo(GetAccountId(profile_account))
                  .IsEmpty());
  EXPECT_EQ(1U, account_tracker_->GetAccounts().size());
}

// Tests that a missing primary account seeded in prefs is preserved across
// early `OnAccountsOnDeviceChanged` events and `LoadCredentials`.
TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest,
       TrackAllDeviceAccounts_LoadCredentialsPrimaryAccountMissing) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{switches::kTrackAllDeviceAccountsIos,
                            switches::kUseAccountInfoFetcherIos},
      /*disabled_features=*/{});

  CoreAccountId primary_account =
      account_tracker_->SeedAccountInfo(GaiaId("gaia_1"), "email_1@x");
  // Fires `OnAccountsOnDeviceChanged` before `LoadCredentials`.
  ProviderAccount device_only =
      fake_provider_->AddAccountOnDeviceOnly(GaiaId("gaia_2"), "email_2@x");

  oauth2_delegate_->LoadCredentials(primary_account);

  EXPECT_TRUE(oauth2_delegate_->RefreshTokenIsAvailable(primary_account));
  EXPECT_FALSE(account_tracker_->GetAccountInfo(primary_account).IsEmpty());
  EXPECT_FALSE(
      account_tracker_->GetAccountInfo(GetAccountId(device_only)).IsEmpty());

  // Revoking all credentials removes the missing primary account (since it is
  // not on device) while keeping the device-only account tracked.
  oauth2_delegate_->RevokeAllCredentials();
  EXPECT_TRUE(account_tracker_->GetAccountInfo(primary_account).IsEmpty());
  EXPECT_FALSE(
      account_tracker_->GetAccountInfo(GetAccountId(device_only)).IsEmpty());
}

// Tests that `RevokeAllCredentials` keeps accounts that remain on the device
// tracked in `AccountTrackerService`.
TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest,
       TrackAllDeviceAccounts_RevokeAllCredentialsKeepsDeviceAccounts) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{switches::kTrackAllDeviceAccountsIos,
                            switches::kUseAccountInfoFetcherIos},
      /*disabled_features=*/{});

  ProviderAccount profile_account =
      fake_provider_->AddAccount(GaiaId("gaia_1"), "email_1@x");
  ProviderAccount device_only =
      fake_provider_->AddAccountOnDeviceOnly(GaiaId("gaia_2"), "email_2@x");
  oauth2_delegate_->LoadCredentials(GetAccountId(profile_account));

  oauth2_delegate_->RevokeAllCredentials();

  EXPECT_TRUE(oauth2_delegate_->GetAccounts().empty());
  EXPECT_FALSE(account_tracker_->GetAccountInfo(GetAccountId(profile_account))
                   .IsEmpty());
  EXPECT_FALSE(
      account_tracker_->GetAccountInfo(GetAccountId(device_only)).IsEmpty());
}

// Tests that reassigning an account out of the current profile while it stays
// on the device revokes its profile refresh token but keeps it tracked.
TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest,
       TrackAllDeviceAccounts_ReassignAccountOutOfProfileKeepsTracked) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{switches::kTrackAllDeviceAccountsIos,
                            switches::kUseAccountInfoFetcherIos},
      /*disabled_features=*/{});

  ProviderAccount primary_account =
      fake_provider_->AddAccount(GaiaId("gaia_1"), "email_1@x");
  ProviderAccount moved_account =
      fake_provider_->AddAccount(GaiaId("gaia_2"), "email_2@x");
  oauth2_delegate_->LoadCredentials(GetAccountId(primary_account));

  fake_provider_->SetAccountInProfile(moved_account.GetGaiaId(), false);
  oauth2_delegate_->ReloadAllAccountsFromSystemWithPrimaryAccount(
      GetAccountId(primary_account));

  EXPECT_FALSE(
      oauth2_delegate_->RefreshTokenIsAvailable(GetAccountId(moved_account)));
  EXPECT_TRUE(oauth2_delegate_->RefreshTokenIsAvailableOnDevice(
      GetAccountId(moved_account)));
  EXPECT_FALSE(
      account_tracker_->GetAccountInfo(GetAccountId(moved_account)).IsEmpty());
}

// Tests that `OnAccountOnDeviceUpdated` updates `AccountTrackerService` and
// forwards the full tracked `AccountInfo` for accounts on the device, while
// ignoring accounts not on the device.
TEST_F(ProfileOAuth2TokenServiceIOSDelegateTest,
       TrackAllDeviceAccounts_OnAccountOnDeviceUpdated) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{switches::kTrackAllDeviceAccountsIos,
                            switches::kUseAccountInfoFetcherIos},
      /*disabled_features=*/{});

  ProviderAccount device_only =
      fake_provider_->AddAccountOnDeviceOnly(GaiaId("gaia_1"), "email_1@x");
  oauth2_delegate_->LoadCredentials(CoreAccountId());
  account_tracker_->SeedAccountInfo(
      AccountInfo::Builder(device_only.GetGaiaId(), device_only.GetEmail())
          .SetAccountId(GetAccountId(device_only))
          .SetFullName("Tracked Name")
          .SetGivenName("Tracked")
          .SetHostedDomain("example.com")
          .Build());
  ResetObserverCounts();

  // Firing a device update with unchanged email (e.g. avatar update) forwards
  // the full tracked `AccountInfo`.
  fake_provider_->UpdateAccount(device_only.GetGaiaId(),
                                device_only.GetEmail());
  EXPECT_EQ(1, account_on_device_updated_count_);
  EXPECT_EQ(last_account_on_device_updated_.GetAccountId(),
            GetAccountId(device_only));
  EXPECT_EQ(last_account_on_device_updated_.GetEmail(), "email_1@x");
  EXPECT_EQ(last_account_on_device_updated_.GetFullName(), "Tracked Name");
  EXPECT_EQ(last_account_on_device_updated_.GetHostedDomain(), "example.com");

  // Firing a device update with a new email updates `AccountTrackerService` and
  // forwards the updated email along with existing tracked fields.
  fake_provider_->UpdateAccount(device_only.GetGaiaId(), "email_1_new@x");
  EXPECT_EQ(2, account_on_device_updated_count_);
  EXPECT_EQ(last_account_on_device_updated_.GetAccountId(),
            GetAccountId(device_only));
  EXPECT_EQ(last_account_on_device_updated_.GetEmail(), "email_1_new@x");
  EXPECT_EQ(last_account_on_device_updated_.GetFullName(), "Tracked Name");
  EXPECT_EQ(
      account_tracker_->GetAccountInfo(GetAccountId(device_only)).GetEmail(),
      "email_1_new@x");

  // Updates for an account not present in `GetAccountsOnDevice()` (for example,
  // filtered out by account restrictions) are ignored.
  ProviderAccount unknown_account(GaiaId("gaia_unknown"), "unknown@x", "");
  fake_provider_->FireAccountOnDeviceUpdatedForTesting(unknown_account);
  EXPECT_TRUE(account_tracker_->GetAccountInfo(GetAccountId(unknown_account))
                  .IsEmpty());
  EXPECT_EQ(2, account_on_device_updated_count_);
}
