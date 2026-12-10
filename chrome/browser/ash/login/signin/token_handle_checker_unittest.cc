// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/signin/token_handle_checker.h"

#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/account_id/account_id.h"
#include "google_apis/gaia/gaia_oauth_client.h"
#include "google_apis/gaia/gaia_urls.h"
#include "google_apis/gaia/oauth2_access_token_manager_test_util.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {

namespace {

constexpr char kFakeToken[] = "fake-token";
constexpr char kFakeEmail[] = "fake-email@example.com";
constexpr char kValidTokenInfoResponse[] =
    R"(
      { "email": "%s",
        "user_id": "1234567890",
        "expires_in": %d
      }
   )";

std::string GetValidTokenInfoResponse(const std::string& email,
                                      int expires_in) {
  return base::StringPrintf(kValidTokenInfoResponse, email, expires_in);
}

}  // namespace

class TokenHandleCheckerTest : public ::testing::Test {
 public:
  using TokenCheckedFuture =
      base::test::TestFuture<const AccountId&,
                             const std::string&,
                             const TokenHandleChecker::Status&>;
  using GaiaPasswordCallback = base::OnceCallback<void(std::optional<bool>)>;

  TokenHandleCheckerTest() = default;
  ~TokenHandleCheckerTest() override = default;

  scoped_refptr<network::SharedURLLoaderFactory> GetSharedURLLoaderFactory() {
    return url_loader_factory_.GetSafeWeakWrapper();
  }

  // Returns a checker whose Gaia password lookups are queued in
  // `gaia_password_callbacks_` until the test replies to them.
  std::unique_ptr<TokenHandleChecker> MakeTokenHandleChecker(
      const AccountId& account_id,
      const std::string& token) {
    return std::make_unique<TokenHandleChecker>(
        account_id, token, GetSharedURLLoaderFactory(),
        base::BindLambdaForTesting(
            [this](const AccountId&, GaiaPasswordCallback callback) {
              gaia_password_callbacks_.push_back(std::move(callback));
            }));
  }

  void AddFakeResponse(const std::string& response,
                       net::HttpStatusCode http_status) {
    url_loader_factory_.AddResponse(
        GaiaUrls::GetInstance()->oauth2_token_info_url().spec(), response,
        http_status);
  }

  // Waits for a Gaia password lookup, and replies to it with
  // `user_has_gaia_password`.
  void ReplyToGaiaPasswordLookup(std::optional<bool> user_has_gaia_password) {
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !gaia_password_callbacks_.empty(); }));
    GaiaPasswordCallback callback = std::move(gaia_password_callbacks_.front());
    gaia_password_callbacks_.pop_front();
    std::move(callback).Run(user_has_gaia_password);
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  network::TestURLLoaderFactory url_loader_factory_;
  std::deque<GaiaPasswordCallback> gaia_password_callbacks_;
};

TEST_F(TokenHandleCheckerTest, ValidTokenReturnsValidStatus) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  std::unique_ptr<TokenHandleChecker> token_handle_checker =
      MakeTokenHandleChecker(account_id, kFakeToken);
  AddFakeResponse(GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/1000),
                  net::HTTP_OK);

  TokenCheckedFuture future;
  token_handle_checker->StartCheck(future.GetCallback());

  EXPECT_EQ(future.Get<AccountId>(), account_id);
  EXPECT_EQ(future.Get<std::string>(), kFakeToken);
  EXPECT_EQ(future.Get<TokenHandleChecker::Status>(),
            TokenHandleChecker::Status::kValid);
}

TEST_F(TokenHandleCheckerTest, NegativeExpiryTimeReturnsExpiredStatus) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  std::unique_ptr<TokenHandleChecker> token_handle_checker =
      MakeTokenHandleChecker(account_id, kFakeToken);
  AddFakeResponse(GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/-1),
                  net::HTTP_OK);

  TokenCheckedFuture future;
  token_handle_checker->StartCheck(future.GetCallback());
  ReplyToGaiaPasswordLookup(/*user_has_gaia_password=*/true);

  EXPECT_EQ(future.Get<AccountId>(), account_id);
  EXPECT_EQ(future.Get<std::string>(), kFakeToken);
  EXPECT_EQ(future.Get<TokenHandleChecker::Status>(),
            TokenHandleChecker::Status::kExpired);
}

TEST_F(TokenHandleCheckerTest, OAuthErrorReturnsInvalidStatus) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  std::unique_ptr<TokenHandleChecker> token_handle_checker =
      MakeTokenHandleChecker(account_id, kFakeToken);
  AddFakeResponse(std::string(), net::HTTP_UNAUTHORIZED);

  TokenCheckedFuture future;
  token_handle_checker->StartCheck(future.GetCallback());

  EXPECT_EQ(future.Get<AccountId>(), account_id);
  EXPECT_EQ(future.Get<std::string>(), kFakeToken);
  EXPECT_EQ(future.Get<TokenHandleChecker::Status>(),
            TokenHandleChecker::Status::kInvalid);
}

// TODO(383733245): Add test for network errors.
TEST_F(TokenHandleCheckerTest, InvalidResponseReturnsUnknownStatus) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  std::unique_ptr<TokenHandleChecker> token_handle_checker =
      MakeTokenHandleChecker(account_id, kFakeToken);
  AddFakeResponse(std::string(), net::HTTP_OK);

  TokenCheckedFuture future;
  token_handle_checker->StartCheck(future.GetCallback());

  EXPECT_EQ(future.Get<AccountId>(), account_id);
  EXPECT_EQ(future.Get<std::string>(), kFakeToken);
  EXPECT_EQ(future.Get<TokenHandleChecker::Status>(),
            TokenHandleChecker::Status::kUnknown);
}

TEST_F(TokenHandleCheckerTest, GaiaPasswordIsOnlyLookedUpForExpiredToken) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);

  AddFakeResponse(GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/1000),
                  net::HTTP_OK);
  std::unique_ptr<TokenHandleChecker> valid_checker =
      MakeTokenHandleChecker(account_id, kFakeToken);
  TokenCheckedFuture valid_future;
  valid_checker->StartCheck(valid_future.GetCallback());
  EXPECT_EQ(valid_future.Get<TokenHandleChecker::Status>(),
            TokenHandleChecker::Status::kValid);

  AddFakeResponse(std::string(), net::HTTP_UNAUTHORIZED);
  std::unique_ptr<TokenHandleChecker> invalid_checker =
      MakeTokenHandleChecker(account_id, kFakeToken);
  TokenCheckedFuture invalid_future;
  invalid_checker->StartCheck(invalid_future.GetCallback());
  EXPECT_EQ(invalid_future.Get<TokenHandleChecker::Status>(),
            TokenHandleChecker::Status::kInvalid);

  AddFakeResponse(std::string(), net::HTTP_OK);
  std::unique_ptr<TokenHandleChecker> unknown_checker =
      MakeTokenHandleChecker(account_id, kFakeToken);
  TokenCheckedFuture unknown_future;
  unknown_checker->StartCheck(unknown_future.GetCallback());
  EXPECT_EQ(unknown_future.Get<TokenHandleChecker::Status>(),
            TokenHandleChecker::Status::kUnknown);

  EXPECT_TRUE(gaia_password_callbacks_.empty());

  AddFakeResponse(GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/-1),
                  net::HTTP_OK);
  std::unique_ptr<TokenHandleChecker> expired_checker =
      MakeTokenHandleChecker(account_id, kFakeToken);
  TokenCheckedFuture expired_future;
  expired_checker->StartCheck(expired_future.GetCallback());

  // The expired token handle check only completes once the Gaia password
  // lookup replies.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return gaia_password_callbacks_.size() == 1u; }));
  EXPECT_FALSE(expired_future.IsReady());
}

TEST_F(TokenHandleCheckerTest,
       ExpiredTokenReturnsExpiredWithoutGaiaPasswordIfUserHasNoGaiaPassword) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  std::unique_ptr<TokenHandleChecker> token_handle_checker =
      MakeTokenHandleChecker(account_id, kFakeToken);
  AddFakeResponse(GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/-1),
                  net::HTTP_OK);

  TokenCheckedFuture future;
  token_handle_checker->StartCheck(future.GetCallback());
  ReplyToGaiaPasswordLookup(/*user_has_gaia_password=*/false);

  EXPECT_EQ(future.Get<TokenHandleChecker::Status>(),
            TokenHandleChecker::Status::kExpiredWithoutGaiaPassword);
}

TEST_F(TokenHandleCheckerTest, DestroyingCheckerCancelsGaiaPasswordLookup) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  std::unique_ptr<TokenHandleChecker> token_handle_checker =
      MakeTokenHandleChecker(account_id, kFakeToken);
  AddFakeResponse(GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/-1),
                  net::HTTP_OK);

  TokenCheckedFuture future;
  token_handle_checker->StartCheck(future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return gaia_password_callbacks_.size() == 1u; }));

  // Destroy the checker while its Gaia password lookup is in flight, as
  // `TokenHandleStore` does when a newer check supersedes it. The reply to the
  // lookup must be dropped.
  token_handle_checker.reset();
  ReplyToGaiaPasswordLookup(/*user_has_gaia_password=*/true);

  EXPECT_FALSE(future.IsReady());
}

TEST_F(TokenHandleCheckerTest, CallbackMayDestroyChecker) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  // The Gaia password lookup replies synchronously, so the callback runs, and
  // destroys the checker, while the checker is still handling its tokeninfo
  // response.
  auto token_handle_checker = std::make_unique<TokenHandleChecker>(
      account_id, kFakeToken, GetSharedURLLoaderFactory(),
      base::BindRepeating([](const AccountId&, GaiaPasswordCallback callback) {
        std::move(callback).Run(/*user_has_gaia_password=*/true);
      }));
  AddFakeResponse(GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/-1),
                  net::HTTP_OK);

  TokenCheckedFuture future;
  token_handle_checker->StartCheck(base::BindLambdaForTesting(
      [&](const AccountId& checked_account_id, const std::string& token,
          const TokenHandleChecker::Status& status) {
        token_handle_checker.reset();
        future.SetValue(checked_account_id, token, status);
      }));

  EXPECT_EQ(future.Get<AccountId>(), account_id);
  EXPECT_EQ(future.Get<std::string>(), kFakeToken);
  EXPECT_EQ(future.Get<TokenHandleChecker::Status>(),
            TokenHandleChecker::Status::kExpired);
  EXPECT_FALSE(token_handle_checker);
}

TEST_F(TokenHandleCheckerTest, ValidTokenRecordsResponseTime) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  std::unique_ptr<TokenHandleChecker> token_handle_checker =
      MakeTokenHandleChecker(account_id, kFakeToken);
  AddFakeResponse(GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/1000),
                  net::HTTP_OK);
  base::HistogramTester histogram_tester;

  TokenCheckedFuture future;
  token_handle_checker->StartCheck(future.GetCallback());

  EXPECT_TRUE(future.Wait());
  histogram_tester.ExpectTotalCount(kTokenCheckResponseTime, 1);
}

// TODO(383733245): Add histogram test for network errors with response code.
TEST_F(TokenHandleCheckerTest, InvalidResponseRecordsResponseTime) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  std::unique_ptr<TokenHandleChecker> token_handle_checker =
      MakeTokenHandleChecker(account_id, kFakeToken);
  AddFakeResponse(std::string(), net::HTTP_OK);
  base::HistogramTester histogram_tester;

  TokenCheckedFuture future;
  token_handle_checker->StartCheck(future.GetCallback());

  EXPECT_TRUE(future.Wait());
  histogram_tester.ExpectTotalCount(kTokenCheckResponseTime, 1);
}

TEST_F(TokenHandleCheckerTest,
       NetworkErrorWithoutResponseCodeDoesNotRecordResponseTime) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  std::unique_ptr<TokenHandleChecker> token_handle_checker =
      MakeTokenHandleChecker(account_id, kFakeToken);
  url_loader_factory_.AddResponse(
      GURL(GaiaUrls::GetInstance()->oauth2_token_info_url().spec()),
      network::mojom::URLResponseHead::New(), std::string(),
      network::URLLoaderCompletionStatus{});
  base::HistogramTester histogram_tester;

  TokenCheckedFuture future;
  token_handle_checker->StartCheck(future.GetCallback());

  EXPECT_TRUE(future.Wait());
  histogram_tester.ExpectTotalCount(kTokenCheckResponseTime, 0);
}

TEST_F(TokenHandleCheckerTest, OAuthErrorRecordsResponseTime) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  std::unique_ptr<TokenHandleChecker> token_handle_checker =
      MakeTokenHandleChecker(account_id, kFakeToken);
  AddFakeResponse(std::string(), net::HTTP_UNAUTHORIZED);
  base::HistogramTester histogram_tester;

  TokenCheckedFuture future;
  token_handle_checker->StartCheck(future.GetCallback());

  EXPECT_TRUE(future.Wait());
  histogram_tester.ExpectTotalCount(kTokenCheckResponseTime, 1);
}

}  // namespace ash
