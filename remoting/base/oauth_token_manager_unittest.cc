// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/oauth_token_manager.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/strings/escape.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "google_apis/api_key_cache.h"
#include "google_apis/default_api_keys.h"
#include "google_apis/gaia/gaia_urls.h"
#include "google_apis/google_api_keys.h"
#include "net/http/http_status_code.h"
#include "remoting/base/oauth_token_getter.h"
#include "remoting/base/oauth_token_getter_proxy.h"
#include "remoting/base/oauth_token_info.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {
#include "google_apis/default_api_keys-inc.cc"
}  // namespace

namespace remoting {
namespace {

using ::testing::HasSubstr;
using ::testing::Not;

constexpr char kServiceAccountEmail[] = "host@chromoting.gserviceaccount.com";
constexpr char kUserAccountEmail[] = "user@example.com";
constexpr char kRefreshToken[] = "test_refresh_token";
constexpr char kCorpScope[] =
    "https://www.googleapis.com/auth/chromoting.me2me.host";
constexpr char kScopeA[] = "https://www.googleapis.com/auth/scope.a";
constexpr char kTestUserClientId[] = "test_remoting_user_client_id";
constexpr char kTestHostClientId[] = "test_remoting_host_client_id";

google_apis::DefaultApiKeys MakeTestDefaultApiKeys() {
  google_apis::DefaultApiKeys keys = GetDefaultApiKeysFromDefinedValues();
  keys.allow_unset_values = true;
  keys.allow_override_via_environment = false;
  keys.google_client_id_remoting = kTestUserClientId;
  keys.google_client_secret_remoting = "test_user_secret";
  keys.google_client_id_remoting_host = kTestHostClientId;
  keys.google_client_secret_remoting_host = "test_host_secret";
  return keys;
}

std::string MakeRefreshTokenResponse(std::string_view access_token,
                                     int expires_in_seconds = 3600) {
  return "{\"access_token\":\"" + std::string(access_token) +
         "\",\"expires_in\":" + base::NumberToString(expires_in_seconds) + "}";
}

std::string MakeUserEmailResponse(std::string_view email) {
  return "{\"email\":\"" + std::string(email) + "\"}";
}

class OAuthTokenManagerTest : public testing::Test {
 protected:
  OAuthTokenManagerTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        api_key_cache_(MakeTestDefaultApiKeys()),
        scoped_api_key_cache_(
            google_apis::SetScopedApiKeyCacheForTesting(&api_key_cache_)) {}

  std::unique_ptr<OAuthTokenManager> CreateManager(
      std::string_view login = kServiceAccountEmail,
      std::string_view refresh_token = kRefreshToken,
      bool is_service_account = true) {
    return std::make_unique<OAuthTokenManager>(
        OAuthTokenManager::Credentials(login, refresh_token,
                                       is_service_account),
        url_loader_factory_.GetSafeWeakWrapper());
  }

  std::string TokenUrl() const {
    return GaiaUrls::GetInstance()->oauth2_token_url().spec();
  }

  std::string UserInfoUrl() const {
    return GaiaUrls::GetInstance()->oauth_user_info_url().spec();
  }

  base::test::TaskEnvironment task_environment_;
  google_apis::ApiKeyCache api_key_cache_;
  base::ScopedClosureRunner scoped_api_key_cache_;
  network::TestURLLoaderFactory url_loader_factory_;
};

TEST_F(OAuthTokenManagerTest, CacheHitAndPreExpiryRefresh) {
  auto manager = CreateManager();
  auto getter = manager->CreateTokenGetter();

  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      first_call;
  getter->CallWithToken(first_call.GetCallback());

  ASSERT_EQ(url_loader_factory_.NumPending(), 1);
  std::string body =
      network::GetUploadData(url_loader_factory_.GetPendingRequest(0)->request);
  EXPECT_THAT(body, HasSubstr(kTestHostClientId));
  EXPECT_THAT(body, Not(HasSubstr(kTestUserClientId)));
  EXPECT_THAT(body, Not(HasSubstr("scope=")));

  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(),
      MakeRefreshTokenResponse("token_1", /*expires_in_seconds=*/3600)));

  auto [status1, info1] = first_call.Take();
  EXPECT_EQ(status1, OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(info1.access_token(), "token_1");
  EXPECT_EQ(info1.user_email(), kServiceAccountEmail);

  // Just before the 120s pre-expiry buffer (3600 - 120 = 3480s), cache hits.
  task_environment_.FastForwardBy(base::Seconds(3479));
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      cached_call;
  getter->CallWithToken(cached_call.GetCallback());
  EXPECT_EQ(url_loader_factory_.NumPending(), 0);
  EXPECT_EQ(url_loader_factory_.total_requests(), 1u);

  auto [status2, info2] = cached_call.Take();
  EXPECT_EQ(status2, OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(info2.access_token(), "token_1");
  EXPECT_EQ(info2.user_email(), kServiceAccountEmail);

  // Crossing the 120s pre-expiry boundary triggers a fresh Gaia refresh.
  task_environment_.FastForwardBy(base::Seconds(1));
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      refreshed_call;
  getter->CallWithToken(refreshed_call.GetCallback());

  ASSERT_EQ(url_loader_factory_.NumPending(), 1);
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(),
      MakeRefreshTokenResponse("token_2", /*expires_in_seconds=*/3600)));

  auto [status3, info3] = refreshed_call.Take();
  EXPECT_EQ(status3, OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(info3.access_token(), "token_2");
  EXPECT_EQ(url_loader_factory_.total_requests(), 2u);
}

TEST_F(OAuthTokenManagerTest, SameScopeCoalescingAndCanonicalization) {
  static constexpr char kScopeB[] = "https://www.googleapis.com/auth/scope.b";
  auto manager = CreateManager();
  auto getter1 = manager->CreateTokenGetter({kScopeB, kScopeA});
  auto getter2 = manager->CreateTokenGetter({kScopeA, kScopeB, kScopeA});

  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      future1;
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      future2;
  getter1->CallWithToken(future1.GetCallback());
  getter2->CallWithToken(future2.GetCallback());

  // Both getters share one canonical ScopeKey and coalesce into 1 request.
  ASSERT_EQ(url_loader_factory_.NumPending(), 1);
  std::string body =
      network::GetUploadData(url_loader_factory_.GetPendingRequest(0)->request);
  EXPECT_THAT(body, HasSubstr("scope=" + base::EscapeUrlEncodedData(
                                             std::string(kScopeA) + " " +
                                                 std::string(kScopeB),
                                             /*use_plus=*/true)));

  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("shared_scoped_token")));

  auto [status1, info1] = future1.Take();
  auto [status2, info2] = future2.Take();
  EXPECT_EQ(status1, OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(info1.access_token(), "shared_scoped_token");
  EXPECT_EQ(status2, OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(info2.access_token(), "shared_scoped_token");
  EXPECT_EQ(url_loader_factory_.total_requests(), 1u);
}

TEST_F(OAuthTokenManagerTest,
       DistinctScopesRefreshConcurrentlyWithoutHeadOfLineBlocking) {
  auto manager = CreateManager();
  auto corp_getter = manager->CreateTokenGetter({kCorpScope});
  auto default_getter = manager->CreateTokenGetter();

  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      corp_future;
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      default_future;

  // Start corp refresh first and keep it pending, then start default refresh.
  corp_getter->CallWithToken(corp_future.GetCallback());
  default_getter->CallWithToken(default_future.GetCallback());

  ASSERT_EQ(url_loader_factory_.NumPending(), 2);
  EXPECT_THAT(
      network::GetUploadData(url_loader_factory_.GetPendingRequest(0)->request),
      HasSubstr(base::EscapeUrlEncodedData(kCorpScope, /*use_plus=*/true)));
  EXPECT_THAT(
      network::GetUploadData(url_loader_factory_.GetPendingRequest(1)->request),
      Not(HasSubstr("scope=")));

  // Complete the second (default) request first; it must not block on corp.
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("default_token"), net::HTTP_OK,
      network::TestURLLoaderFactory::kMostRecentMatch));

  auto [default_status, default_info] = default_future.Take();
  EXPECT_EQ(default_status, OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(default_info.access_token(), "default_token");
  EXPECT_FALSE(corp_future.IsReady());

  // Now complete the corp request.
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("corp_token")));

  auto [corp_status, corp_info] = corp_future.Take();
  EXPECT_EQ(corp_status, OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(corp_info.access_token(), "corp_token");
}

TEST_F(OAuthTokenManagerTest, ScopedInvalidateCachePreservesOtherScopes) {
  auto manager = CreateManager();
  auto default_getter = manager->CreateTokenGetter();
  auto corp_getter = manager->CreateTokenGetter({kCorpScope});

  // Warm both caches.
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      default_init;
  default_getter->CallWithToken(default_init.GetCallback());
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("default_v1")));
  ASSERT_EQ(default_init.Get<0>(), OAuthTokenGetter::SUCCESS);

  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      corp_init;
  corp_getter->CallWithToken(corp_init.GetCallback());
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("corp_v1")));
  ASSERT_EQ(corp_init.Get<0>(), OAuthTokenGetter::SUCCESS);
  ASSERT_EQ(url_loader_factory_.total_requests(), 2u);

  // Invalidate on an unused scope is a safe no-op, and invalidating corp
  // preserves default.
  auto unused_getter = manager->CreateTokenGetter({kScopeA});
  unused_getter->InvalidateCache();
  corp_getter->InvalidateCache();

  // Default scope still hits cache.
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      default_cached;
  default_getter->CallWithToken(default_cached.GetCallback());
  EXPECT_EQ(url_loader_factory_.NumPending(), 0);
  EXPECT_EQ(default_cached.Get<1>().access_token(), "default_v1");

  // Corp scope triggers a fresh network request.
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      corp_refreshed;
  corp_getter->CallWithToken(corp_refreshed.GetCallback());
  ASSERT_EQ(url_loader_factory_.NumPending(), 1);
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("corp_v2")));
  EXPECT_EQ(corp_refreshed.Get<0>(), OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(corp_refreshed.Get<1>().access_token(), "corp_v2");
}

TEST_F(OAuthTokenManagerTest, InvalidateCacheDuringInFlightRefresh) {
  auto manager = CreateManager();
  auto getter = manager->CreateTokenGetter({kCorpScope});

  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      future;
  getter->CallWithToken(future.GetCallback());
  ASSERT_EQ(url_loader_factory_.NumPending(), 1);

  getter->InvalidateCache();
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("fresh_token")));

  auto [status, info] = future.Take();
  EXPECT_EQ(status, OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(info.access_token(), "fresh_token");
}

TEST_F(OAuthTokenManagerTest,
       AuthErrorIsolatedPerScopeAndAllowsReentrantRetry) {
  auto manager = CreateManager();
  auto corp_getter = manager->CreateTokenGetter({kCorpScope});
  auto default_getter = manager->CreateTokenGetter();

  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      corp_retry;
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      default_future;
  OAuthTokenGetter::Status first_corp_status = OAuthTokenGetter::SUCCESS;

  corp_getter->CallWithToken(base::BindLambdaForTesting(
      [&](OAuthTokenGetter::Status status, const OAuthTokenInfo& info) {
        first_corp_status = status;
        EXPECT_TRUE(info.access_token().empty());
        // Re-entrantly retry on the same scope after AUTH_ERROR; the recreated
        // GaiaOAuthClient must accept a new request cleanly.
        corp_getter->CallWithToken(corp_retry.GetCallback());
      }));
  default_getter->CallWithToken(default_future.GetCallback());
  ASSERT_EQ(url_loader_factory_.NumPending(), 2);

  // HTTP 400 (e.g. invalid_scope) on corp must fail only corp.
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), "{\"error\":\"invalid_scope\"}", net::HTTP_BAD_REQUEST));
  EXPECT_EQ(first_corp_status, OAuthTokenGetter::AUTH_ERROR);

  // Default scope refresh (oldest pending) still completes cleanly.
  ASSERT_EQ(url_loader_factory_.NumPending(), 2);
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("healthy_default_token")));
  EXPECT_EQ(default_future.Get<0>(), OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(default_future.Get<1>().access_token(), "healthy_default_token");

  // Complete the re-entrant corp retry.
  ASSERT_EQ(url_loader_factory_.NumPending(), 1);
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("recovered_corp_token")));
  EXPECT_EQ(corp_retry.Get<0>(), OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(corp_retry.Get<1>().access_token(), "recovered_corp_token");
}

TEST_F(OAuthTokenManagerTest, NetworkErrorIsolatedPerScope) {
  auto manager = CreateManager();
  auto corp_getter = manager->CreateTokenGetter({kCorpScope});
  auto default_getter = manager->CreateTokenGetter();

  // Warm default cache first.
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      default_init;
  default_getter->CallWithToken(default_init.GetCallback());
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("default_token")));
  ASSERT_EQ(default_init.Get<0>(), OAuthTokenGetter::SUCCESS);

  // Return HTTP 500 across GaiaOAuthClient's retries for corp. Advance less
  // than the 30s response timeout so OnNetworkError (not OnResponseTimeout)
  // must resolve the callback.
  url_loader_factory_.AddResponse(TokenUrl(), "server error",
                                  net::HTTP_INTERNAL_SERVER_ERROR);
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      corp_future;
  corp_getter->CallWithToken(corp_future.GetCallback());
  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_TRUE(corp_future.IsReady());
  EXPECT_EQ(corp_future.Get<0>(), OAuthTokenGetter::NETWORK_ERROR);

  // Default cache remains intact.
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      default_cached;
  default_getter->CallWithToken(default_cached.GetCallback());
  EXPECT_EQ(default_cached.Get<0>(), OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(default_cached.Get<1>().access_token(), "default_token");
}

TEST_F(OAuthTokenManagerTest,
       ResponseTimeoutIsolatedAndCancelsTimedOutRequest) {
  auto manager = CreateManager();
  auto corp_getter = manager->CreateTokenGetter({kCorpScope});
  auto default_getter = manager->CreateTokenGetter();

  // Start corp at t=0s.
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      corp_future;
  corp_getter->CallWithToken(corp_future.GetCallback());
  ASSERT_EQ(url_loader_factory_.NumPending(), 1);

  // Start default at t=15s so the two timers are staggered.
  task_environment_.FastForwardBy(base::Seconds(15));
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      default_future;
  default_getter->CallWithToken(default_future.GetCallback());
  ASSERT_EQ(url_loader_factory_.NumPending(), 2);

  // At t=29s, neither has timed out.
  task_environment_.FastForwardBy(base::Seconds(14));
  EXPECT_FALSE(corp_future.IsReady());
  EXPECT_FALSE(default_future.IsReady());

  // At t=30s, corp times out with NETWORK_ERROR while default stays pending.
  task_environment_.FastForwardBy(base::Seconds(1));
  ASSERT_TRUE(corp_future.IsReady());
  EXPECT_EQ(corp_future.Get<0>(), OAuthTokenGetter::NETWORK_ERROR);
  EXPECT_FALSE(default_future.IsReady());

  // Recreating GaiaOAuthClient cancels the timed-out corp loader (index 0),
  // leaving only the default-scope request (index 1) connected.
  ASSERT_EQ(url_loader_factory_.NumPending(), 1);
  EXPECT_FALSE(url_loader_factory_.GetPendingRequest(0)->client.is_connected());
  EXPECT_TRUE(url_loader_factory_.GetPendingRequest(1)->client.is_connected());

  // Default scope completes cleanly on its own request.
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("default_after_timeout")));
  EXPECT_EQ(default_future.Get<0>(), OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(default_future.Get<1>().access_token(), "default_after_timeout");

  // Corp can now issue a fresh request and recover.
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      corp_retry;
  corp_getter->CallWithToken(corp_retry.GetCallback());
  ASSERT_EQ(url_loader_factory_.NumPending(), 1);
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("corp_recovered")));
  EXPECT_EQ(corp_retry.Get<0>(), OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(corp_retry.Get<1>().access_token(), "corp_recovered");
}

TEST_F(OAuthTokenManagerTest, ManagerDestroyedDropsPendingAndSubsequentCalls) {
  auto manager = CreateManager();
  auto getter = manager->CreateTokenGetter({kCorpScope});

  bool pending_called = false;
  getter->CallWithToken(base::BindLambdaForTesting(
      [&](OAuthTokenGetter::Status, const OAuthTokenInfo&) {
        pending_called = true;
      }));
  ASSERT_EQ(url_loader_factory_.NumPending(), 1);

  // Destroying the manager cancels pending work without running callbacks.
  manager.reset();
  task_environment_.FastForwardBy(base::Seconds(31));
  url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("late_token"));
  EXPECT_FALSE(pending_called);

  // Subsequent calls on the view are safely dropped.
  bool after_destroy_called = false;
  getter->InvalidateCache();
  getter->CallWithToken(base::BindLambdaForTesting(
      [&](OAuthTokenGetter::Status, const OAuthTokenInfo&) {
        after_destroy_called = true;
      }));
  EXPECT_FALSE(after_destroy_called);
  EXPECT_EQ(url_loader_factory_.total_requests(), 1u);
}

TEST_F(OAuthTokenManagerTest,
       DestroyingViewCancelsItsCallbacksWithoutAffectingSiblingView) {
  auto manager = CreateManager();
  auto doomed_getter = manager->CreateTokenGetter({kCorpScope});
  auto surviving_getter = manager->CreateTokenGetter({kCorpScope});

  bool doomed_called = false;
  doomed_getter->CallWithToken(base::BindLambdaForTesting(
      [&](OAuthTokenGetter::Status, const OAuthTokenInfo&) {
        doomed_called = true;
      }));

  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      surviving_future;
  surviving_getter->CallWithToken(surviving_future.GetCallback());
  ASSERT_EQ(url_loader_factory_.NumPending(), 1);

  // Destroy the first view before Gaia responds.
  doomed_getter.reset();

  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("corp_token")));

  auto [status, info] = surviving_future.Take();
  EXPECT_EQ(status, OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(info.access_token(), "corp_token");
  EXPECT_FALSE(doomed_called);
}

TEST_F(OAuthTokenManagerTest, ReentrantInvalidateAndRefreshFromCallback) {
  auto manager = CreateManager();
  auto getter = manager->CreateTokenGetter();

  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      second_future;
  getter->CallWithToken(base::BindLambdaForTesting(
      [&](OAuthTokenGetter::Status status, const OAuthTokenInfo& info) {
        ASSERT_EQ(status, OAuthTokenGetter::SUCCESS);
        EXPECT_EQ(info.access_token(), "token_v1");
        getter->InvalidateCache();
        getter->CallWithToken(second_future.GetCallback());
      }));

  ASSERT_EQ(url_loader_factory_.NumPending(), 1);
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("token_v1")));

  // Re-entrant CallWithToken after InvalidateCache started a fresh request.
  ASSERT_EQ(url_loader_factory_.NumPending(), 1);
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("token_v2")));

  auto [status2, info2] = second_future.Take();
  EXPECT_EQ(status2, OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(info2.access_token(), "token_v2");
}

TEST_F(OAuthTokenManagerTest, ReentrantManagerDestructionStopsRemainingBatch) {
  auto manager = CreateManager();
  auto getter = manager->CreateTokenGetter();

  bool first_called = false;
  bool second_called = false;
  getter->CallWithToken(base::BindLambdaForTesting(
      [&](OAuthTokenGetter::Status status, const OAuthTokenInfo&) {
        first_called = true;
        EXPECT_EQ(status, OAuthTokenGetter::SUCCESS);
        manager.reset();
      }));
  getter->CallWithToken(base::BindLambdaForTesting(
      [&](OAuthTokenGetter::Status, const OAuthTokenInfo&) {
        second_called = true;
      }));

  ASSERT_EQ(url_loader_factory_.NumPending(), 1);
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("token_v1")));

  EXPECT_TRUE(first_called);
  EXPECT_FALSE(second_called);
}

TEST_F(OAuthTokenManagerTest, UserAccountVerifiesEmailOnceAndUsesClientId) {
  auto manager = CreateManager(kUserAccountEmail, kRefreshToken,
                               /*is_service_account=*/false);
  auto getter = manager->CreateTokenGetter();

  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      first_future;
  getter->CallWithToken(first_future.GetCallback());

  ASSERT_EQ(url_loader_factory_.NumPending(), 1);
  std::string body =
      network::GetUploadData(url_loader_factory_.GetPendingRequest(0)->request);
  EXPECT_THAT(body, HasSubstr(kTestUserClientId));
  EXPECT_THAT(body, Not(HasSubstr(kTestHostClientId)));

  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("user_token_1")));
  // Not resolved yet: waiting for GetUserEmail verification.
  EXPECT_FALSE(first_future.IsReady());
  ASSERT_EQ(url_loader_factory_.NumPending(), 1);

  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      UserInfoUrl(), MakeUserEmailResponse(kUserAccountEmail)));

  auto [status1, info1] = first_future.Take();
  EXPECT_EQ(status1, OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(info1.access_token(), "user_token_1");
  EXPECT_EQ(info1.user_email(), kUserAccountEmail);

  // Subsequent refresh after expiry does not re-verify email.
  task_environment_.FastForwardBy(base::Seconds(3600));
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      second_future;
  getter->CallWithToken(second_future.GetCallback());
  ASSERT_EQ(url_loader_factory_.NumPending(), 1);
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("user_token_2")));

  auto [status2, info2] = second_future.Take();
  EXPECT_EQ(status2, OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(info2.access_token(), "user_token_2");
  EXPECT_EQ(url_loader_factory_.NumPending(), 0);
}

TEST_F(OAuthTokenManagerTest, UserAccountAuthErrorResetsEmailVerification) {
  auto manager = CreateManager(kUserAccountEmail, kRefreshToken,
                               /*is_service_account=*/false);
  auto getter = manager->CreateTokenGetter();

  // First call verifies email.
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      initial_future;
  getter->CallWithToken(initial_future.GetCallback());
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("user_token_1")));
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      UserInfoUrl(), MakeUserEmailResponse(kUserAccountEmail)));
  ASSERT_EQ(initial_future.Get<0>(), OAuthTokenGetter::SUCCESS);

  // Expire token and trigger AUTH_ERROR; email_verified_ must be cleared.
  task_environment_.FastForwardBy(base::Seconds(3600));
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      error_future;
  getter->CallWithToken(error_future.GetCallback());
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), "{\"error\":\"invalid_grant\"}", net::HTTP_BAD_REQUEST));
  EXPECT_EQ(error_future.Get<0>(), OAuthTokenGetter::AUTH_ERROR);

  // Next call must re-verify email via UserInfoUrl before resolving.
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      retry_future;
  getter->CallWithToken(retry_future.GetCallback());
  ASSERT_EQ(url_loader_factory_.NumPending(), 1);
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("user_token_2")));
  EXPECT_FALSE(retry_future.IsReady());
  ASSERT_EQ(url_loader_factory_.NumPending(), 1);
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      UserInfoUrl(), MakeUserEmailResponse(kUserAccountEmail)));

  auto [status, info] = retry_future.Take();
  EXPECT_EQ(status, OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(info.access_token(), "user_token_2");
}

TEST_F(OAuthTokenManagerTest, UserAccountEmailMismatchReturnsAuthError) {
  auto manager = CreateManager(kUserAccountEmail, kRefreshToken,
                               /*is_service_account=*/false);
  auto getter = manager->CreateTokenGetter();

  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      future;
  getter->CallWithToken(future.GetCallback());

  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("user_token")));
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      UserInfoUrl(), MakeUserEmailResponse("wrong@example.com")));

  auto [status, info] = future.Take();
  EXPECT_EQ(status, OAuthTokenGetter::AUTH_ERROR);
  EXPECT_TRUE(info.access_token().empty());
}

TEST_F(OAuthTokenManagerTest,
       UserAccountEmailNetworkErrorDoesNotServeUnverifiedToken) {
  auto manager = CreateManager(kUserAccountEmail, kRefreshToken,
                               /*is_service_account=*/false);
  auto getter = manager->CreateTokenGetter();

  url_loader_factory_.AddResponse(UserInfoUrl(), "server error",
                                  net::HTTP_INTERNAL_SERVER_ERROR);
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      first_future;
  getter->CallWithToken(first_future.GetCallback());
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("unverified_token")));
  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_TRUE(first_future.IsReady());
  EXPECT_EQ(first_future.Get<0>(), OAuthTokenGetter::NETWORK_ERROR);

  // Next call must not serve the unverified cached token; it must re-fetch and
  // verify email.
  url_loader_factory_.ClearResponses();
  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      retry_future;
  getter->CallWithToken(retry_future.GetCallback());
  ASSERT_EQ(url_loader_factory_.NumPending(), 1);
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("verified_token")));
  EXPECT_FALSE(retry_future.IsReady());
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      UserInfoUrl(), MakeUserEmailResponse(kUserAccountEmail)));

  auto [status, info] = retry_future.Take();
  EXPECT_EQ(status, OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(info.access_token(), "verified_token");
  EXPECT_EQ(info.user_email(), kUserAccountEmail);
}

TEST_F(OAuthTokenManagerTest, ScopedGetterWorksWithOAuthTokenGetterProxy) {
  auto manager = CreateManager();
  auto getter = manager->CreateTokenGetter({kCorpScope});
  auto proxy = std::make_unique<OAuthTokenGetterProxy>(getter->GetWeakPtr());

  // Fetch via OAuthTokenGetterProxy from a ThreadPool sequence to verify the
  // documented cross-sequence usage pattern.
  auto worker_runner = base::ThreadPool::CreateSequencedTaskRunner({});
  base::test::TestFuture<OAuthTokenGetter::Status, OAuthTokenInfo> proxy_future;
  auto on_done = proxy_future.GetSequenceBoundCallback();
  worker_runner->PostTask(
      FROM_HERE,
      base::BindLambdaForTesting([&, on_done = std::move(on_done)]() mutable {
        proxy->CallWithToken(
            base::BindLambdaForTesting([&, on_done = std::move(on_done)](
                                           OAuthTokenGetter::Status status,
                                           const OAuthTokenInfo& info) mutable {
              EXPECT_TRUE(worker_runner->RunsTasksInCurrentSequence());
              std::move(on_done).Run(status, info);
            }));
      }));

  // Wait for the proxied CallWithToken to reach the manager sequence and issue
  // the Gaia request, then respond.
  url_loader_factory_.WaitForRequest(
      GaiaUrls::GetInstance()->oauth2_token_url());
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("proxied_corp_token")));

  auto [status, info] = proxy_future.Take();
  EXPECT_EQ(status, OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(info.access_token(), "proxied_corp_token");
}

TEST_F(OAuthTokenManagerTest,
       UserAccountInvalidateCacheDuringInFlightGetUserEmail) {
  auto manager = CreateManager(kUserAccountEmail, kRefreshToken,
                               /*is_service_account=*/false);
  auto getter = manager->CreateTokenGetter();

  base::test::TestFuture<OAuthTokenGetter::Status, const OAuthTokenInfo&>
      future;
  getter->CallWithToken(future.GetCallback());

  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      TokenUrl(), MakeRefreshTokenResponse("user_token_1")));
  EXPECT_FALSE(future.IsReady());
  ASSERT_EQ(url_loader_factory_.NumPending(), 1);

  // Invalidating the cache while GetUserEmail is in flight must not wipe the
  // pending token before email verification completes.
  getter->InvalidateCache();

  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      UserInfoUrl(), MakeUserEmailResponse(kUserAccountEmail)));

  auto [status, info] = future.Take();
  EXPECT_EQ(status, OAuthTokenGetter::SUCCESS);
  EXPECT_EQ(info.access_token(), "user_token_1");
  EXPECT_EQ(info.user_email(), kUserAccountEmail);
}

TEST_F(OAuthTokenManagerTest, UserAccountRejectsNonEmptyScopes) {
  auto manager = CreateManager(kUserAccountEmail, kRefreshToken,
                               /*is_service_account=*/false);
  EXPECT_DEATH_IF_SUPPORTED(manager->CreateTokenGetter({kCorpScope}), "");
}

TEST_F(OAuthTokenManagerTest, RejectsEmptyScopeString) {
  auto manager = CreateManager();
  EXPECT_DEATH_IF_SUPPORTED(manager->CreateTokenGetter({""}), "");
}

}  // namespace
}  // namespace remoting
