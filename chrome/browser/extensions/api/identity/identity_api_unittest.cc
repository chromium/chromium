// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/identity/identity_api.h"

#include <memory>
#include <optional>

#include "base/functional/callback_helpers.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/mock_callback.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/extensions/api/identity/identity_launch_web_auth_flow_function.h"
#include "chrome/common/extensions/api/identity.h"
#include "chrome/test/base/testing_profile.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "content/public/test/browser_task_environment.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/extension_event_histogram_value.h"
#include "extensions/browser/test_extension_prefs.h"
#include "extensions/buildflags/buildflags.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

using testing::_;
using testing::Mock;
constexpr char kTestAccount[] = "test@example.com";

namespace extensions {

namespace {

MATCHER_P2(IsSignInChangedEvent, gaia_id, is_signed_in, "") {
  api::identity::AccountInfo api_account_info;
  api_account_info.id = gaia_id.ToString();
  base::ListValue expected_args =
      api::identity::OnSignInChanged::Create(api_account_info, is_signed_in);
  return arg && arg->histogram_value == events::IDENTITY_ON_SIGN_IN_CHANGED &&
         arg->event_name == api::identity::OnSignInChanged::kEventName &&
         arg->args() == expected_args;
}

}  // namespace

class IdentityAPITest : public testing::Test {
 public:
  using MockOnSigninChangedCallback =
      testing::StrictMock<base::MockRepeatingCallback<void(Event*)>>;

  IdentityAPITest()
      : prefs_(base::SingleThreadTaskRunner::GetCurrentDefault(),
               std::make_unique<TestingProfile>()),
        event_router_(prefs_.browser_context(), prefs_.prefs()),
        api_(CreateIdentityAPI()) {
    // IdentityAPITest requires the extended account info callbacks to be fired
    // on account update/removal.
    identity_env_.EnableRemovalOfExtendedAccountInfo();
  }

  ~IdentityAPITest() override { api_->Shutdown(); }

  std::unique_ptr<IdentityAPI> CreateIdentityAPI() {
    auto identity_api = base::WrapUnique(new IdentityAPI(
        Profile::FromBrowserContext(prefs_.browser_context()),
        identity_env_.identity_manager(), prefs_.prefs(), &event_router_));
    identity_api->set_on_signin_changed_callback_for_testing(
        mock_on_signin_changed_callback_.Get());
    return identity_api;
  }

  void ResetIdentityAPI(std::unique_ptr<IdentityAPI> new_api) {
    api_ = std::move(new_api);
  }

  content::BrowserTaskEnvironment* task_env() { return &task_env_; }

  signin::IdentityTestEnvironment* identity_env() { return &identity_env_; }

  TestExtensionPrefs* prefs() { return &prefs_; }

  IdentityAPI* api() { return api_.get(); }

  MockOnSigninChangedCallback& mock_on_signin_changed_callback() {
    return mock_on_signin_changed_callback_;
  }

 private:
  content::BrowserTaskEnvironment task_env_;
  signin::IdentityTestEnvironment identity_env_;
  TestExtensionPrefs prefs_;
  EventRouter event_router_;
  MockOnSigninChangedCallback mock_on_signin_changed_callback_;
  std::unique_ptr<IdentityAPI> api_;
};

// Tests that all accounts in extensions is enabled for regular profiles.
TEST_F(IdentityAPITest, AllAccountsExtensionEnabled) {
  EXPECT_FALSE(api()->AreExtensionsRestrictedToPrimaryAccount());
}

TEST_F(IdentityAPITest, GetGaiaIdForExtension) {
  std::string extension_id = prefs()->AddExtensionAndReturnId("extension");
  GaiaId gaia_id =
      identity_env()->MakeAccountAvailable(kTestAccount).GetGaiaId();
  api()->SetGaiaIdForExtension(extension_id, gaia_id);
  EXPECT_EQ(api()->GetGaiaIdForExtension(extension_id), gaia_id);

  std::string another_extension_id =
      prefs()->AddExtensionAndReturnId("another_extension");
  EXPECT_EQ(api()->GetGaiaIdForExtension(another_extension_id), std::nullopt);
}

TEST_F(IdentityAPITest, GetGaiaIdForExtensionSurvivesShutdown) {
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_));
  std::string extension_id = prefs()->AddExtensionAndReturnId("extension");
  GaiaId gaia_id = identity_env()
                       ->MakePrimaryAccountAvailable(
                           kTestAccount, signin::ConsentLevel::kSignin)
                       .GetGaiaId();
  api()->SetGaiaIdForExtension(extension_id, gaia_id);
  EXPECT_EQ(api()->GetGaiaIdForExtension(extension_id), gaia_id);

  api()->Shutdown();
  ResetIdentityAPI(CreateIdentityAPI());
  EXPECT_EQ(api()->GetGaiaIdForExtension(extension_id), gaia_id);
}

TEST_F(IdentityAPITest, EraseGaiaIdForExtension) {
  std::string extension_id = prefs()->AddExtensionAndReturnId("extension");
  AccountInfo account = identity_env()->MakeAccountAvailable(kTestAccount);
  api()->SetGaiaIdForExtension(extension_id, account.GetGaiaId());
  EXPECT_EQ(api()->GetGaiaIdForExtension(extension_id), account.GetGaiaId());

  api()->EraseGaiaIdForExtension(extension_id);
  EXPECT_EQ(api()->GetGaiaIdForExtension(extension_id), std::nullopt);
}

TEST_F(IdentityAPITest, GaiaIdErasedAfterSignOut) {
  std::string extension_id = prefs()->AddExtensionAndReturnId("extension");
  AccountInfo account = identity_env()->MakeAccountAvailable(kTestAccount);
  api()->SetGaiaIdForExtension(extension_id, account.GetGaiaId());
  EXPECT_EQ(api()->GetGaiaIdForExtension(extension_id), account.GetGaiaId());

  identity_env()->RemoveRefreshTokenForAccount(account.GetAccountId());
  EXPECT_EQ(api()->GetGaiaIdForExtension(extension_id), std::nullopt);
}

TEST_F(IdentityAPITest, StartTrackingWebAuthFlow) {
  std::string extension_id = prefs()->AddExtensionAndReturnId("extension");
  std::string extension_id_2 = prefs()->AddExtensionAndReturnId("extension2");

  // First call should succeed and return a valid tracker.
  base::ScopedClosureRunner tracker1 =
      api()->StartTrackingWebAuthFlow(extension_id);
  EXPECT_TRUE(tracker1);

  // Second call for the same extension should fail.
  base::ScopedClosureRunner tracker2 =
      api()->StartTrackingWebAuthFlow(extension_id);
  EXPECT_FALSE(tracker2);

  // A call for a different extension should succeed.
  base::ScopedClosureRunner tracker3 =
      api()->StartTrackingWebAuthFlow(extension_id_2);
  EXPECT_TRUE(tracker3);

  // Releasing the first tracker should allow a new call for the same extension.
  tracker1.RunAndReset();
  base::ScopedClosureRunner tracker4 =
      api()->StartTrackingWebAuthFlow(extension_id);
  EXPECT_TRUE(tracker4);
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(IdentityAPITest, GaiaIdErasedAfterClearPrimaryAccount) {
  std::string extension_id = prefs()->AddExtensionAndReturnId("extension");
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(2);
  AccountInfo account = identity_env()->MakePrimaryAccountAvailable(
      kTestAccount, signin::ConsentLevel::kSignin);
  api()->SetGaiaIdForExtension(extension_id, account.GetGaiaId());
  EXPECT_EQ(api()->GetGaiaIdForExtension(extension_id), account.GetGaiaId());

  identity_env()->ClearPrimaryAccount();
  EXPECT_EQ(api()->GetGaiaIdForExtension(extension_id), std::nullopt);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(IdentityAPITest, GaiaIdErasedAfterSignOutTwoAccounts) {
  std::string extension1_id = prefs()->AddExtensionAndReturnId("extension1");
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(3);
  AccountInfo account1 = identity_env()->MakePrimaryAccountAvailable(
      kTestAccount, signin::ConsentLevel::kSignin);
  api()->SetGaiaIdForExtension(extension1_id, account1.GetGaiaId());
  EXPECT_EQ(api()->GetGaiaIdForExtension(extension1_id), account1.GetGaiaId());

  std::string extension2_id = prefs()->AddExtensionAndReturnId("extension2");
  AccountInfo account2 =
      identity_env()->MakeAccountAvailable("test2@example.com");
  api()->SetGaiaIdForExtension(extension2_id, account2.GetGaiaId());
  EXPECT_EQ(api()->GetGaiaIdForExtension(extension2_id), account2.GetGaiaId());

  identity_env()->RemoveRefreshTokenForAccount(account2.GetAccountId());
  EXPECT_EQ(api()->GetGaiaIdForExtension(extension1_id), account1.GetGaiaId());
  EXPECT_EQ(api()->GetGaiaIdForExtension(extension2_id), std::nullopt);
}

TEST_F(IdentityAPITest, GaiaIdErasedAfterSignOutAfterShutdown) {
  std::string extension_id = prefs()->AddExtensionAndReturnId("extension");
  AccountInfo account = identity_env()->MakeAccountAvailable(kTestAccount);
  api()->SetGaiaIdForExtension(extension_id, account.GetGaiaId());
  EXPECT_EQ(api()->GetGaiaIdForExtension(extension_id), account.GetGaiaId());

  api()->Shutdown();
  ResetIdentityAPI(nullptr);

  identity_env()->RemoveRefreshTokenForAccount(account.GetAccountId());
  ResetIdentityAPI(CreateIdentityAPI());
  EXPECT_EQ(api()->GetGaiaIdForExtension(extension_id), std::nullopt);
}

TEST_F(IdentityAPITest, ShutdownOnProfileWillBeDestroyed) {
  base::MockOnceClosure shutdown_callback;
  base::CallbackListSubscription subscription =
      api()->RegisterOnShutdownCallback(shutdown_callback.Get());
  EXPECT_CALL(shutdown_callback, Run()).Times(1);

  Profile::FromBrowserContext(prefs()->browser_context())
      ->MaybeSendDestroyedNotification();
  Mock::VerifyAndClearExpectations(&shutdown_callback);

  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(0);
  identity_env()->MakePrimaryAccountAvailable(kTestAccount,
                                              signin::ConsentLevel::kSignin);
  api()->Shutdown();
}

TEST_F(IdentityAPITest, FireOnAccountSignInChangedOnlyIfSignedIn) {
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(0);
  AccountInfo account = identity_env()->MakeAccountAvailable(kTestAccount);

  // Add second account.
  AccountInfo account_2 =
      identity_env()->MakeAccountAvailable("test2@example.com");
  AccountInfo account_3 =
      identity_env()->MakeAccountAvailable("test3@example.com");
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  // Only notify when there is a primary account.
  // Notify with the 3 accounts.
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(3);
  identity_env()->SetPrimaryAccount(account.GetEmail(),
                                    signin::ConsentLevel::kSignin);
  ASSERT_TRUE(identity_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  // Remove one refresh token.
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(1);
  identity_env()->RemoveRefreshTokenForAccount(account_3.GetAccountId());
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

#if !BUILDFLAG(IS_CHROMEOS)
  // Clear primary account is expected to remove two accounts and fire two
  // notifications.
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(2);
  identity_env()->ClearPrimaryAccount();
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(IdentityAPITest, TokenCacheErasedAfterClearPrimaryAccount) {
  std::string extension_id = prefs()->AddExtensionAndReturnId("extension");
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(1);
  AccountInfo account = identity_env()->MakePrimaryAccountAvailable(
      kTestAccount, signin::ConsentLevel::kSignin);
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  ExtensionTokenKey key(extension_id, account.GetCoreAccountInfo(),
                        std::set<std::string>{"scope1"});
  IdentityTokenCacheValue token = IdentityTokenCacheValue::CreateToken(
      "token1", {"scope1"}, base::Seconds(3600));

  // 1. Removing the primary account while keeping refresh tokens specifically
  // triggers OnPrimaryAccountChanged(kCleared) without triggering
  // OnExtendedAccountInfoRemoved.
  api()->token_cache().SetToken(key, token);
  EXPECT_EQ(IdentityTokenCacheValue::CACHE_STATUS_TOKEN,
            api()->token_cache().GetToken(key).status());

  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(1);
  identity_env()
      ->identity_manager()
      ->GetPrimaryAccountMutator()
      ->RemovePrimaryAccountButKeepTokens(
          signin_metrics::ProfileSignout::kTest);
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  EXPECT_EQ(IdentityTokenCacheValue::CACHE_STATUS_NOTFOUND,
            api()->token_cache().GetToken(key).status());

  // 2. Full ClearPrimaryAccount revokes all refresh tokens and clears the
  // primary account.
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(1);
  identity_env()->SetPrimaryAccount(account.GetEmail(),
                                    signin::ConsentLevel::kSignin);
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  api()->token_cache().SetToken(key, token);
  EXPECT_EQ(IdentityTokenCacheValue::CACHE_STATUS_TOKEN,
            api()->token_cache().GetToken(key).status());

  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(1);
  identity_env()->ClearPrimaryAccount();
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  EXPECT_EQ(IdentityTokenCacheValue::CACHE_STATUS_NOTFOUND,
            api()->token_cache().GetToken(key).status());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(IdentityAPITest, TokenCacheErasedAfterRefreshTokenRemoved) {
  std::string extension_id = prefs()->AddExtensionAndReturnId("extension");
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(2);
  AccountInfo primary = identity_env()->MakePrimaryAccountAvailable(
      kTestAccount, signin::ConsentLevel::kSignin);
  AccountInfo secondary =
      identity_env()->MakeAccountAvailable("secondary@example.com");
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  ExtensionTokenKey key(extension_id, secondary.GetCoreAccountInfo(),
                        std::set<std::string>{"scope1"});
  IdentityTokenCacheValue token = IdentityTokenCacheValue::CreateToken(
      "token1", {"scope1"}, base::Seconds(3600));
  api()->token_cache().SetToken(key, token);
  EXPECT_EQ(IdentityTokenCacheValue::CACHE_STATUS_TOKEN,
            api()->token_cache().GetToken(key).status());

  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(1);
  identity_env()->RemoveRefreshTokenForAccount(secondary.GetAccountId());
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  EXPECT_EQ(IdentityTokenCacheValue::CACHE_STATUS_NOTFOUND,
            api()->token_cache().GetToken(key).status());
}

TEST_F(IdentityAPITest, TokenCacheErasedAfterPersistentAuthError) {
  std::string extension_id = prefs()->AddExtensionAndReturnId("extension");
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(1);
  AccountInfo account = identity_env()->MakePrimaryAccountAvailable(
      kTestAccount, signin::ConsentLevel::kSignin);
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  ExtensionTokenKey key(extension_id, account.GetCoreAccountInfo(),
                        std::set<std::string>{"scope1"});
  IdentityTokenCacheValue token = IdentityTokenCacheValue::CreateToken(
      "token1", {"scope1"}, base::Seconds(3600));
  api()->token_cache().SetToken(key, token);
  EXPECT_EQ(IdentityTokenCacheValue::CACHE_STATUS_TOKEN,
            api()->token_cache().GetToken(key).status());

  // Updating a valid refresh token triggers
  // OnErrorStateOfRefreshTokenUpdatedForAccount with AuthErrorNone(), which
  // should neither evict the cached token nor re-fire onSignInChanged.
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(0);
  identity_env()->SetRefreshTokenForAccount(account.GetAccountId());
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());
  EXPECT_EQ(IdentityTokenCacheValue::CACHE_STATUS_TOKEN,
            api()->token_cache().GetToken(key).status());

  EXPECT_CALL(mock_on_signin_changed_callback(),
              Run(IsSignInChangedEvent(account.GetGaiaId(), false)));
  identity_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      account.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());
  EXPECT_EQ(IdentityTokenCacheValue::CACHE_STATUS_NOTFOUND,
            api()->token_cache().GetToken(key).status());
}

TEST_F(IdentityAPITest, OnSignInChangedOnRefreshTokenInvalidationAndRecovery) {
  const GaiaId expected_gaia_id = signin::GetTestGaiaIdForEmail(kTestAccount);
  EXPECT_CALL(mock_on_signin_changed_callback(),
              Run(IsSignInChangedEvent(expected_gaia_id, true)));
  AccountInfo account = identity_env()->MakePrimaryAccountAvailable(
      kTestAccount, signin::ConsentLevel::kSignin);
  ASSERT_EQ(account.GetGaiaId(), expected_gaia_id);
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  // Invalidating the primary account's refresh token (e.g. on web sign-out)
  // must fire onSignInChanged with `signedIn = false`.
  EXPECT_CALL(mock_on_signin_changed_callback(),
              Run(IsSignInChangedEvent(account.GetGaiaId(), false)));
  identity_env()->SetInvalidRefreshTokenForPrimaryAccount();
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  // Restoring a valid refresh token must fire onSignInChanged with
  // `signedIn = true`.
  EXPECT_CALL(mock_on_signin_changed_callback(),
              Run(IsSignInChangedEvent(account.GetGaiaId(), true)));
  identity_env()->SetRefreshTokenForPrimaryAccount();
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  // Entering a persistent auth error state (e.g. server-rejected credentials)
  // must also fire onSignInChanged with `signedIn = false`.
  EXPECT_CALL(mock_on_signin_changed_callback(),
              Run(IsSignInChangedEvent(account.GetGaiaId(), false)));
  identity_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      account.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

#if !BUILDFLAG(IS_CHROMEOS)
  // Clearing the primary account after it is already signed out for extensions
  // must not fire a duplicate `signedIn = false` event.
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(0);
  identity_env()->ClearPrimaryAccount();
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  // Setting a primary account whose refresh token is already invalid must not
  // fire `signedIn = true` until a valid refresh token is provided.
  AccountInfo invalid_account =
      identity_env()->MakeAccountAvailable("invalid@example.com");
  identity_env()->SetInvalidRefreshTokenForAccount(
      invalid_account.GetAccountId());
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(0);
  identity_env()->SetPrimaryAccount(invalid_account.GetEmail(),
                                    signin::ConsentLevel::kSignin);
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  EXPECT_CALL(mock_on_signin_changed_callback(),
              Run(IsSignInChangedEvent(invalid_account.GetGaiaId(), true)));
  identity_env()->SetRefreshTokenForPrimaryAccount();
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

TEST_F(IdentityAPITest, ConstructorSeedsSignedInAccounts) {
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_));
  AccountInfo account = identity_env()->MakePrimaryAccountAvailable(
      kTestAccount, signin::ConsentLevel::kSignin);
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  // Recreating `IdentityAPI` while `account` has a valid refresh token seeds
  // `signed_in_accounts_known_to_extensions_` without firing an event: a
  // subsequent valid token update does not re-fire `signedIn = true`, and
  // invalidation fires `signedIn = false`.
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(0);
  api()->Shutdown();
  ResetIdentityAPI(CreateIdentityAPI());
  identity_env()->SetRefreshTokenForPrimaryAccount();
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  EXPECT_CALL(mock_on_signin_changed_callback(),
              Run(IsSignInChangedEvent(account.GetGaiaId(), false)));
  identity_env()->SetInvalidRefreshTokenForPrimaryAccount();
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  // Recreating `IdentityAPI` while `account` is in a persistent auth error
  // state does not seed it as signed in: another persistent error update does
  // not fire `signedIn = false`, and restoring a valid refresh token fires
  // `signedIn = true`.
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_)).Times(0);
  api()->Shutdown();
  ResetIdentityAPI(CreateIdentityAPI());
  identity_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      account.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());

  EXPECT_CALL(mock_on_signin_changed_callback(),
              Run(IsSignInChangedEvent(account.GetGaiaId(), true)));
  identity_env()->SetRefreshTokenForPrimaryAccount();
  Mock::VerifyAndClearExpectations(&mock_on_signin_changed_callback());
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
TEST_F(IdentityAPITest, MaybeShowChromeSigninDialogChromeAlreadySignedIn) {
  EXPECT_CALL(mock_on_signin_changed_callback(), Run(_));
  identity_env()->MakePrimaryAccountAvailable(kTestAccount,
                                              signin::ConsentLevel::kSignin);
  ASSERT_TRUE(identity_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));
  base::test::TestFuture<void> on_complete;
  api()->MaybeShowChromeSigninDialog(u"Extension name",
                                     on_complete.GetCallback());
  // The UI is not shown and the callback is shown immediately.
  EXPECT_TRUE(on_complete.IsReady());
}

TEST_F(IdentityAPITest, MaybeShowChromeSigninDialogNoAccountsOnTheWeb) {
  ASSERT_TRUE(identity_env()
                  ->identity_manager()
                  ->GetAccountsWithRefreshTokens()
                  .empty());
  base::test::TestFuture<void> on_complete;
  api()->MaybeShowChromeSigninDialog(u"Extension name",
                                     on_complete.GetCallback());
  // The UI is not shown and the callback is shown immediately.
  EXPECT_TRUE(on_complete.IsReady());
}

TEST_F(IdentityAPITest, MaybeShowChromeSigninDialog) {
  identity_env()->MakeAccountAvailable(kTestAccount);
  ASSERT_FALSE(identity_env()
                   ->identity_manager()
                   ->GetAccountsWithRefreshTokens()
                   .empty());

  const size_t kShowTwice = 2;
  for (size_t i = 0; i < kShowTwice; i++) {
    base::test::TestFuture<base::OnceClosure> on_ui_triggered;
    api()->SetSkipUIForTesting(on_ui_triggered.GetCallback());

    base::test::TestFuture<void> on_complete;
    api()->MaybeShowChromeSigninDialog(u"Extension name",
                                       on_complete.GetCallback());

    EXPECT_FALSE(on_complete.IsReady());
    EXPECT_TRUE(on_ui_triggered.IsReady());

    // Complete the dialog.
    std::move(on_ui_triggered.Take()).Run();
    EXPECT_TRUE(on_complete.IsReady());
  }
}

TEST_F(IdentityAPITest, MaybeShowChromeSigninDialogConcurrent) {
  identity_env()->MakeAccountAvailable(kTestAccount);
  ASSERT_FALSE(identity_env()
                   ->identity_manager()
                   ->GetAccountsWithRefreshTokens()
                   .empty());

  base::test::TestFuture<base::OnceClosure> on_ui_triggered;
  api()->SetSkipUIForTesting(on_ui_triggered.GetCallback());

  base::test::TestFuture<void> on_complete_1;
  base::test::TestFuture<void> on_complete_2;
  api()->MaybeShowChromeSigninDialog(u"Extension name",
                                     on_complete_1.GetCallback());

  EXPECT_TRUE(on_ui_triggered.IsReady());
  // Should crash if UI is shown as `on_ui_triggered` should have been already
  // consumed.
  api()->MaybeShowChromeSigninDialog(u"Extension name",
                                     on_complete_2.GetCallback());

  EXPECT_FALSE(on_complete_1.IsReady());
  EXPECT_FALSE(on_complete_2.IsReady());
  // Complete the dialog.
  std::move(on_ui_triggered.Take()).Run();
  EXPECT_TRUE(on_complete_1.IsReady());
  EXPECT_TRUE(on_complete_2.IsReady());
}
#endif

TEST(IdentityLaunchWebAuthFlowFunctionTest, ShouldInterceptRedirect) {
  GURL default_origin("https://abcdefghij.chromiumapp.org/");
  std::vector<GURL> allowed_urls;
  allowed_urls.emplace_back("https://example.com/a");
  allowed_urls.emplace_back("https://example.com/b/");

  // Default origin matching
  EXPECT_TRUE(IdentityLaunchWebAuthFlowFunction::ShouldInterceptRedirect(
      GURL("https://abcdefghij.chromiumapp.org/callback"), default_origin,
      allowed_urls));
  EXPECT_TRUE(IdentityLaunchWebAuthFlowFunction::ShouldInterceptRedirect(
      GURL("https://abcdefghij.chromiumapp.org"), default_origin,
      allowed_urls));
  EXPECT_FALSE(IdentityLaunchWebAuthFlowFunction::ShouldInterceptRedirect(
      GURL("https://other.chromiumapp.org/callback"), default_origin,
      allowed_urls));

  // Allowed URLs matching (without trailing slash)
  EXPECT_TRUE(IdentityLaunchWebAuthFlowFunction::ShouldInterceptRedirect(
      GURL("https://example.com/a"), default_origin, allowed_urls));
  EXPECT_TRUE(IdentityLaunchWebAuthFlowFunction::ShouldInterceptRedirect(
      GURL("https://example.com/a/b"), default_origin, allowed_urls));
  EXPECT_FALSE(IdentityLaunchWebAuthFlowFunction::ShouldInterceptRedirect(
      GURL("https://example.com/ab"), default_origin, allowed_urls));

  // Allowed URLs matching (with trailing slash)
  EXPECT_TRUE(IdentityLaunchWebAuthFlowFunction::ShouldInterceptRedirect(
      GURL("https://example.com/b/"), default_origin, allowed_urls));
  EXPECT_TRUE(IdentityLaunchWebAuthFlowFunction::ShouldInterceptRedirect(
      GURL("https://example.com/b/c"), default_origin, allowed_urls));
  EXPECT_FALSE(IdentityLaunchWebAuthFlowFunction::ShouldInterceptRedirect(
      GURL("https://example.com/b"), default_origin, allowed_urls));

  // Query parameters ignored
  EXPECT_TRUE(IdentityLaunchWebAuthFlowFunction::ShouldInterceptRedirect(
      GURL("https://example.com/a?code=secret"), default_origin, allowed_urls));

  std::vector<GURL> allowed_urls_with_query;
  allowed_urls_with_query.emplace_back("https://example.com/a?foo=bar");
  EXPECT_TRUE(IdentityLaunchWebAuthFlowFunction::ShouldInterceptRedirect(
      GURL("https://example.com/a"), default_origin, allowed_urls_with_query));
}

}  // namespace extensions
