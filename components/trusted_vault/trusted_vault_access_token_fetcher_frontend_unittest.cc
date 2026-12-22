// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/trusted_vault_access_token_fetcher_frontend.h"

#include <string>

#include "base/run_loop.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/signin/public/identity_manager/access_token_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/trusted_vault/trusted_vault_access_token_fetcher.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace trusted_vault {

namespace {

using testing::Eq;
using testing::Ne;

using TokenFuture = base::test::TestFuture<
    TrustedVaultAccessTokenFetcher::AccessTokenInfoOrError>;

MATCHER_P(HasExpectedToken, token, "") {
  const TrustedVaultAccessTokenFetcher::AccessTokenInfoOrError&
      token_info_or_error = arg;
  return token_info_or_error.has_value() && token_info_or_error->token == token;
}

MATCHER_P(HasUnexpectedError, error, "") {
  const TrustedVaultAccessTokenFetcher::AccessTokenInfoOrError&
      token_info_or_error = arg;
  return !token_info_or_error.has_value() &&
         token_info_or_error.error() == error;
}

class TrustedVaultAccessTokenFetcherFrontendTest : public testing::Test {
 public:
  TrustedVaultAccessTokenFetcherFrontendTest()
      : frontend_(identity_env_.identity_manager()) {}
  ~TrustedVaultAccessTokenFetcherFrontendTest() override = default;

  TrustedVaultAccessTokenFetcherFrontend* frontend() { return &frontend_; }

  signin::IdentityTestEnvironment* identity_env() { return &identity_env_; }

 private:
  base::test::SingleThreadTaskEnvironment task_environment_;
  // |identity_env_| must outlive |frontend_|.
  signin::IdentityTestEnvironment identity_env_;
  TrustedVaultAccessTokenFetcherFrontend frontend_;
};

TEST_F(TrustedVaultAccessTokenFetcherFrontendTest,
       ShouldFetchAccessTokenForPrimaryAccount) {
  const CoreAccountId kAccountId =
      identity_env()
          ->MakePrimaryAccountAvailable("test@gmail.com",
                                        signin::ConsentLevel::kSignin)
          .GetAccountId();
  const std::string kAccessToken = "access_token";

  TokenFuture future;
  frontend()->FetchAccessToken(kAccountId, future.GetCallback());

  // Callback should be posted asynchronously upon fetching access token from
  // the server (not invoked synchronously inside
  // `OnAccessTokenFetchCompleted()`).
  identity_env()->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      kAccountId, kAccessToken, base::Time::Now() + base::Hours(1));
  EXPECT_FALSE(future.IsReady());

  EXPECT_THAT(future.Get(), HasExpectedToken(kAccessToken));
}

TEST_F(TrustedVaultAccessTokenFetcherFrontendTest,
       ShouldFetchAccessTokenForUnconsentedPrimaryAccount) {
  const CoreAccountId kAccountId =
      identity_env()
          ->MakePrimaryAccountAvailable("test@gmail.com",
                                        signin::ConsentLevel::kSignin)
          .GetAccountId();
  const std::string kAccessToken = "access_token";

  TokenFuture future;
  frontend()->FetchAccessToken(kAccountId, future.GetCallback());

  // Callback should be posted asynchronously upon fetching access token from
  // the server (not invoked synchronously inside
  // `OnAccessTokenFetchCompleted()`).
  identity_env()->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      kAccountId, kAccessToken, base::Time::Now() + base::Hours(1));
  EXPECT_FALSE(future.IsReady());

  EXPECT_THAT(future.Get(), HasExpectedToken(kAccessToken));
}

TEST_F(TrustedVaultAccessTokenFetcherFrontendTest,
       ShouldRejectFetchAttemptForNonPrimaryAccount) {
  identity_env()->MakePrimaryAccountAvailable("test1@gmail.com",
                                              signin::ConsentLevel::kSignin);
  const CoreAccountId kSecondaryAccountId =
      identity_env()->MakeAccountAvailable("test2@gmail.com").GetAccountId();

  // Fetch should be rejected asynchronously (never synchronously inside
  // `FetchAccessToken()`).
  TokenFuture future;
  frontend()->FetchAccessToken(kSecondaryAccountId, future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  EXPECT_THAT(
      future.Get(),
      HasUnexpectedError(
          TrustedVaultAccessTokenFetcher::FetchingError::kNotPrimaryAccount));
}

TEST_F(TrustedVaultAccessTokenFetcherFrontendTest,
       ShouldReplyOnUnsuccessfulFetchAttemptWithTransientAuthError) {
  const CoreAccountId kAccountId =
      identity_env()
          ->MakePrimaryAccountAvailable("test@gmail.com",
                                        signin::ConsentLevel::kSignin)
          .GetAccountId();

  TokenFuture future;
  frontend()->FetchAccessToken(kAccountId, future.GetCallback());

  // Callback should be called asynchronously upon unsuccessful token fetching
  // attempt.
  identity_env()->WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromConnectionError(net::ERR_FAILED));
  EXPECT_FALSE(future.IsReady());

  EXPECT_THAT(
      future.Get(),
      HasUnexpectedError(
          TrustedVaultAccessTokenFetcher::FetchingError::kTransientAuthError));
}

TEST_F(TrustedVaultAccessTokenFetcherFrontendTest,
       ShouldReplyOnUnsuccessfulFetchAttemptWithPersistentAuthError) {
  const CoreAccountId kAccountId =
      identity_env()
          ->MakePrimaryAccountAvailable("test@gmail.com",
                                        signin::ConsentLevel::kSignin)
          .GetAccountId();

  TokenFuture future;
  frontend()->FetchAccessToken(kAccountId, future.GetCallback());

  // Callback should be called asynchronously upon unsuccessful token fetching
  // attempt.
  identity_env()->WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromUnexpectedServiceResponse("error"));
  EXPECT_FALSE(future.IsReady());

  EXPECT_THAT(
      future.Get(),
      HasUnexpectedError(
          TrustedVaultAccessTokenFetcher::FetchingError::kPersistentAuthError));
}

TEST_F(TrustedVaultAccessTokenFetcherFrontendTest, ShouldAllowMultipleFetches) {
  const CoreAccountId kAccountId =
      identity_env()
          ->MakePrimaryAccountAvailable("test@gmail.com",
                                        signin::ConsentLevel::kSignin)
          .GetAccountId();
  const std::string kAccessToken = "access_token";

  TokenFuture future1;
  frontend()->FetchAccessToken(kAccountId, future1.GetCallback());

  // Start second fetch before the first one completes.
  TokenFuture future2;
  frontend()->FetchAccessToken(kAccountId, future2.GetCallback());

  // Both token callbacks should be called asynchronously upon fetching access
  // token from the server.
  identity_env()->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      kAccountId, kAccessToken, base::Time::Now() + base::Hours(1));
  EXPECT_FALSE(future1.IsReady());
  EXPECT_FALSE(future2.IsReady());
  EXPECT_THAT(future1.Get(), HasExpectedToken(kAccessToken));
  EXPECT_THAT(future2.Get(), HasExpectedToken(kAccessToken));
}

// Verifies that pending callbacks are delivered asynchronously on error and
// that destroying the frontend inside the first callback neither causes UAF nor
// prevents remaining callbacks from running (regression test for
// crbug.com/427316421).
TEST_F(TrustedVaultAccessTokenFetcherFrontendTest,
       ShouldHandleDestructionWhenFulfillingPendingRequests) {
  std::unique_ptr<TrustedVaultAccessTokenFetcherFrontend> frontend =
      std::make_unique<TrustedVaultAccessTokenFetcherFrontend>(
          identity_env()->identity_manager());

  const CoreAccountId kAccountId =
      identity_env()
          ->MakePrimaryAccountAvailable("test1@gmail.com",
                                        signin::ConsentLevel::kSignin)
          .GetAccountId();

  base::MockCallback<TrustedVaultAccessTokenFetcher::TokenCallback>
      token_callback1;
  base::MockCallback<TrustedVaultAccessTokenFetcher::TokenCallback>
      token_callback2;
  frontend->FetchAccessToken(kAccountId, token_callback1.Get());
  frontend->FetchAccessToken(kAccountId, token_callback2.Get());

  // Neither callback should be invoked synchronously inside
  // `OnAccessTokenFetchCompleted()`.
  EXPECT_CALL(token_callback1, Run).Times(0);
  EXPECT_CALL(token_callback2, Run).Times(0);
  identity_env()->WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromUnexpectedServiceResponse("error"));
  testing::Mock::VerifyAndClearExpectations(&token_callback1);
  testing::Mock::VerifyAndClearExpectations(&token_callback2);

  base::RunLoop run_loop;
  EXPECT_CALL(
      token_callback1,
      Run(HasUnexpectedError(
          TrustedVaultAccessTokenFetcher::FetchingError::kPersistentAuthError)))
      .WillOnce(
          [&frontend](TrustedVaultAccessTokenFetcher::AccessTokenInfoOrError) {
            // Destroying the frontend inside the first callback must not cause
            // UAF or prevent remaining callbacks from running.
            frontend.reset();
          });
  EXPECT_CALL(
      token_callback2,
      Run(HasUnexpectedError(
          TrustedVaultAccessTokenFetcher::FetchingError::kPersistentAuthError)))
      .WillOnce(base::test::RunOnceClosure(run_loop.QuitClosure()));
  run_loop.Run();
}

}  // namespace

}  // namespace trusted_vault
