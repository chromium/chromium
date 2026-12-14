// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/remote_actor/remote_actor_utils.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/memory/scoped_refptr.h"
#include "base/test/task_environment.h"
#include "components/password_manager/core/browser/password_store/actionable_error.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/test/test_sync_service.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace password_manager {
namespace {

// Tests that a bare host is treated as an HTTPS origin.
TEST(RemoteActorUtilsTest, BareHostAssumesHttps) {
  EXPECT_EQ(GetOriginFromDomainOrOrigin("example.com"),
            url::Origin::Create(GURL("https://example.com")));
}

// Tests that the sender's HTTPS scheme and port are kept, and that the path and
// query are dropped.
TEST(RemoteActorUtilsTest, FullUrlIsCanonicalizedToOrigin) {
  EXPECT_EQ(GetOriginFromDomainOrOrigin("https://Example.COM:8443/a?b=1"),
            url::Origin::Create(GURL("https://example.com:8443")));
}

// Tests that invalid, non-HTTPS, IP, localhost, userinfo, trailing-dot,
// whitespace, NUL, and Google/Gaia inputs are rejected.
TEST(RemoteActorUtilsTest, InvalidOrDisallowedInputIsRejected) {
  constexpr std::string_view kInvalidInputs[] = {
      "",
      "https://",
      "://",
      "https://[invalid]",
      "example.com:invalid_port",
      "http://example.com",
      "http://example.com:8080",
      "wss://example.com",
      "ftp://example.com",
      "file:///etc",
      "https://user:pw@example.com",
      "user:pw@example.com",
      "user@example.com",
      "127.0.0.1",
      "[::1]",
      "https://127.0.0.1",
      "https://192.168.1.1",
      "https://[::1]",
      "localhost",
      "https://localhost:8443",
      "https://sub.localhost",
      "example.com.",
      "https://example.com./",
      " example.com",
      "example.com ",
      "ex\tample.com",
      "https://example.com\n/login",
      "https://example.com\r",
      "http:/example.com",
      "https:/example.com",
      "https:\\example.com",
      "http:/\t/example.com",
      "//example.com",
      "\\example.com",
      "google.com",
      "https://google.com",
      "https://google.com.",
      "accounts.google.com",
      "https://accounts.google.com",
      "https://accounts.google.com.",
      "https://accounts.google.com:8443",
      "https://mail.google.com",
      "gmail.com",
      "https://mail.gmail.com",
      "googlemail.com",
      "https://youtube.com",
      "https://www.googleapis.com",
      "https://www.googleapis.com.",
  };
  for (std::string_view input : kInvalidInputs) {
    SCOPED_TRACE(input);
    EXPECT_EQ(GetOriginFromDomainOrOrigin(input), std::nullopt);
  }
  EXPECT_EQ(GetOriginFromDomainOrOrigin(std::string("example\0.com", 12)),
            std::nullopt);
}

TEST(RemoteActorUtilsTest, IsGoogleOrGaiaUrl) {
  for (std::string_view blocked : {
           "https://google.com/",
           "https://google.com./",
           "https://mail.google.com/",
           "https://accounts.google.com/",
           "https://accounts.google.com../",
           "https://gmail.com/",
           "https://mail.gmail.com/",
           "https://googlemail.com/",
           "https://storage.googleapis.com/",
       }) {
    SCOPED_TRACE(blocked);
    EXPECT_TRUE(IsGoogleOrGaiaUrl(GURL(blocked)));
  }

  for (std::string_view allowed : {
           "",
           "https://example.com/",
           "https://notgoogle.com/",
           "https://notgmail.com/",
       }) {
    SCOPED_TRACE(allowed);
    EXPECT_FALSE(IsGoogleOrGaiaUrl(GURL(allowed)));
  }
}

TEST(RemoteActorUtilsTest, CheckAndVerifyIdentityAndSyncState) {
  base::test::TaskEnvironment task_environment;
  signin::IdentityTestEnvironment identity_env;
  syncer::TestSyncService sync_service;

  auto expect_state = [&](const signin::IdentityManager* identity_manager,
                          const syncer::SyncService* sync,
                          std::string_view gaia_id,
                          RemoteActorIdentityAndVaultState expected) {
    EXPECT_EQ(
        CheckRemoteActorIdentityAndVaultState(identity_manager, sync, gaia_id),
        expected);
    EXPECT_EQ(VerifyRemoteActorUserIdentityAndSyncState(identity_manager, sync,
                                                        gaia_id),
              expected == RemoteActorIdentityAndVaultState::kReady);
  };

  // Null IdentityManager or signed out -> kNotSignedIn.
  expect_state(/*identity_manager=*/nullptr, &sync_service, "gaia",
               RemoteActorIdentityAndVaultState::kNotSignedIn);
  expect_state(identity_env.identity_manager(), &sync_service, "gaia",
               RemoteActorIdentityAndVaultState::kNotSignedIn);

  AccountInfo account = identity_env.MakePrimaryAccountAvailable(
      "user@example.com", signin::ConsentLevel::kSignin);
  const std::string gaia = account.GetGaiaId().ToString();

  expect_state(identity_env.identity_manager(), &sync_service, gaia,
               RemoteActorIdentityAndVaultState::kReady);
  expect_state(identity_env.identity_manager(), /*sync=*/nullptr, gaia,
               RemoteActorIdentityAndVaultState::kReady);
  expect_state(identity_env.identity_manager(), &sync_service, "other_gaia",
               RemoteActorIdentityAndVaultState::kProfileMismatch);

  // Persistent refresh-token error (e.g. SigninPaused during startup before
  // SyncService reports an auth error) must fail closed.
  identity_env.UpdatePersistentErrorOfRefreshTokenForAccount(
      account.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  expect_state(identity_env.identity_manager(), &sync_service, gaia,
               RemoteActorIdentityAndVaultState::kNotSignedIn);
  identity_env.UpdatePersistentErrorOfRefreshTokenForAccount(
      account.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());
  expect_state(identity_env.identity_manager(), &sync_service, gaia,
               RemoteActorIdentityAndVaultState::kReady);

  sync_service.SetPersistentAuthError();
  expect_state(identity_env.identity_manager(), &sync_service, gaia,
               RemoteActorIdentityAndVaultState::kNotSignedIn);
  sync_service.ClearAuthError();

  sync_service.SetTrustedVaultKeyRequired(true);
  expect_state(identity_env.identity_manager(), &sync_service, gaia,
               RemoteActorIdentityAndVaultState::kVaultLocked);
  sync_service.SetTrustedVaultKeyRequired(false);

  sync_service.SetPassphraseRequired();
  expect_state(identity_env.identity_manager(), &sync_service, gaia,
               RemoteActorIdentityAndVaultState::kVaultLocked);
}

TEST(RemoteActorUtilsTest, IsStoreReadyForSaving) {
  base::test::TaskEnvironment task_environment;
  syncer::TestSyncService sync_service;
  auto store = base::MakeRefCounted<TestPasswordStore>(IsAccountStore(true));
  store->Init();

  EXPECT_FALSE(IsRemoteActorStoreReadyForSaving(nullptr, &sync_service));

  store->SetError(ActionableError::kNoError);
  EXPECT_TRUE(IsRemoteActorStoreReadyForSaving(store.get(), &sync_service));

  store->SetError(ActionableError::kInactionableTemporaryError);
  EXPECT_TRUE(IsRemoteActorStoreReadyForSaving(store.get(), &sync_service));

  store->SetError(ActionableError::kKeychainError);
  EXPECT_FALSE(IsRemoteActorStoreReadyForSaving(store.get(), &sync_service));

  store->SetError(ActionableError::kInactionable);
  EXPECT_FALSE(IsRemoteActorStoreReadyForSaving(store.get(), nullptr));
  EXPECT_FALSE(IsRemoteActorStoreReadyForSaving(store.get(), &sync_service));

  sync_service.SetBookmarksLimitExceeded(true);
  EXPECT_TRUE(IsRemoteActorStoreReadyForSaving(store.get(), &sync_service));

  store->ShutdownOnUIThread();
}

TEST(RemoteActorUtilsTest, GetSyncedStore) {
  base::test::TaskEnvironment task_environment;
  syncer::TestSyncService sync_service;
  auto profile_store =
      base::MakeRefCounted<TestPasswordStore>(IsAccountStore(false));
  profile_store->Init();
  auto account_store =
      base::MakeRefCounted<TestPasswordStore>(IsAccountStore(true));
  account_store->Init();

  // Default TestSyncService uses account storage (ConsentLevel::kSignin).
  auto result = GetRemoteActorSyncedStore(&sync_service, profile_store.get(),
                                          account_store.get());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->store, account_store.get());
  EXPECT_EQ(result->store_type, PasswordForm::Store::kAccountStore);

  // Null account store -> kStoreUnavailable.
  EXPECT_EQ(
      GetRemoteActorSyncedStore(&sync_service, profile_store.get(), nullptr),
      base::unexpected(RemoteActorSyncedStoreError::kStoreUnavailable));

  // Sync-the-feature -> profile store.
  sync_service.SetSignedIn(signin::ConsentLevel::kSync);
  result = GetRemoteActorSyncedStore(&sync_service, profile_store.get(),
                                     account_store.get());
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->store, profile_store.get());
  EXPECT_EQ(result->store_type, PasswordForm::Store::kProfileStore);

  // Null profile store when sync active -> kStoreUnavailable.
  EXPECT_EQ(
      GetRemoteActorSyncedStore(&sync_service, nullptr, account_store.get()),
      base::unexpected(RemoteActorSyncedStoreError::kStoreUnavailable));

  // Local sync or null SyncService -> kNoSyncOrAccountStorage.
  sync_service.SetLocalSyncEnabled(true);
  EXPECT_EQ(
      GetRemoteActorSyncedStore(&sync_service, profile_store.get(),
                                account_store.get()),
      base::unexpected(RemoteActorSyncedStoreError::kNoSyncOrAccountStorage));
  EXPECT_EQ(
      GetRemoteActorSyncedStore(nullptr, profile_store.get(),
                                account_store.get()),
      base::unexpected(RemoteActorSyncedStoreError::kNoSyncOrAccountStorage));

  // Passwords deselected -> kNoSyncOrAccountStorage.
  sync_service.SetLocalSyncEnabled(false);
  sync_service.SetSignedIn(signin::ConsentLevel::kSignin);
  sync_service.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, syncer::UserSelectableTypeSet());
  EXPECT_EQ(
      GetRemoteActorSyncedStore(&sync_service, profile_store.get(),
                                account_store.get()),
      base::unexpected(RemoteActorSyncedStoreError::kNoSyncOrAccountStorage));

  account_store->ShutdownOnUIThread();
  profile_store->ShutdownOnUIThread();
}

TEST(RemoteActorUtilsTest, GetActorTypeHistogramToken) {
  EXPECT_EQ(GetRemoteActorTypeHistogramToken(RemoteActorType::kGemini),
            "Gemini");
  EXPECT_EQ(GetRemoteActorTypeHistogramToken(RemoteActorType::kSearch),
            "Search");
  for (RemoteActorType actor_type : kAllRemoteActorTypes) {
    EXPECT_FALSE(GetRemoteActorTypeHistogramToken(actor_type).empty());
  }
}

}  // namespace
}  // namespace password_manager
