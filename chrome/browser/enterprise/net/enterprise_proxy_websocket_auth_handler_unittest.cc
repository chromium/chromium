// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/net/enterprise_proxy_websocket_auth_handler.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/enterprise/net/enterprise_proxy_error_service_factory.h"
#include "chrome/browser/enterprise/net/enterprise_proxy_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/testing_profile.h"
#include "components/enterprise/net/core/enterprise_proxy_error_service.h"
#include "components/enterprise/net/core/enterprise_proxy_service.h"
#include "components/enterprise/net/core/features.h"
#include "components/enterprise/net/core/mock_enterprise_proxy_service.h"
#include "components/enterprise/net/core/types.h"
#include "components/keyed_service/core/keyed_service.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/auth.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/proxy_chain.h"
#include "net/base/proxy_server.h"
#include "net/http/http_response_headers.h"
#include "net/log/net_log_with_source.h"
#include "services/network/public/mojom/websocket.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/scheme_host_port.h"

namespace enterprise_net {
namespace {

using ::testing::_;
using ::testing::Return;
using Decision = EnterpriseProxyService::ProxyAuthChallengeMatch::Decision;
using Outcome = EnterpriseProxyService::CredentialFetchOutcome;

constexpr char kWebSocketUrl[] = "wss://app.example.com/socket";

net::AuthChallengeInfo MakeAuthChallenge(bool is_proxy) {
  net::AuthChallengeInfo auth_info;
  auth_info.is_proxy = is_proxy;
  auth_info.challenger =
      url::SchemeHostPort("https", "proxy1.example.com", 443);
  auth_info.scheme = "basic";
  auth_info.realm = "cloud_secure_gateway";
  return auth_info;
}

scoped_refptr<net::HttpResponseHeaders> Make401Headers() {
  return net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 401 Unauthorized\r\n"
      "WWW-Authenticate: Basic realm=\"origin\"\r\n\r\n");
}

scoped_refptr<net::HttpResponseHeaders> Make407Headers() {
  return net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 407 Proxy Authentication Required\r\n"
      "Proxy-Authenticate: Basic realm=\"cloud_secure_gateway\"\r\n\r\n");
}

net::IPEndPoint MakeRemoteEndpoint() {
  return net::IPEndPoint(net::IPAddress::IPv4Localhost(), 443);
}

EnterpriseProxyService::ProxyAuthChallengeMatch MakeNeedsCredentialsMatch(
    bool first_auth_attempt = true) {
  EnterpriseProxyService::ProxyAuthChallengeMatch match;
  match.decision = Decision::kNeedsCredentials;
  match.first_auth_attempt = first_auth_attempt;
  ProvisioningDomainProxyConfig::ProxyEndpoint endpoint;
  endpoint.proxy_chain = net::ProxyChain::FromSchemeHostAndPort(
      net::ProxyServer::SCHEME_HTTPS, "proxy1.example.com", 443);
  endpoint.auth = ProxyAuthConfig{AuthType::kProfileBearerToken,
                                  AuthScope::kCloudSecureGateway};
  match.endpoint = std::move(endpoint);
  return match;
}

std::unique_ptr<TestingProfile> BuildProfile(
    bool has_managed_pvds,
    bool include_error_service = true) {
  TestingProfile::Builder builder;
  builder.AddTestingFactory(
      EnterpriseProxyServiceFactory::GetInstance(),
      base::BindRepeating(
          [](bool has_pvds,
             content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            auto mock = std::make_unique<
                testing::StrictMock<MockEnterpriseProxyService>>();
            EXPECT_CALL(*mock, HasManagedProvisioningDomains())
                .WillRepeatedly(Return(has_pvds));
            return mock;
          },
          has_managed_pvds));
  if (include_error_service) {
    builder.AddTestingFactory(
        EnterpriseProxyErrorServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<EnterpriseProxyErrorService>(
              EnterpriseProxyServiceFactory::GetForProfile(
                  Profile::FromBrowserContext(context)));
        }));
  }
  return builder.Build();
}

class EnterpriseProxyWebSocketAuthHandlerTest : public testing::Test {
 protected:
  mojo::Remote<network::mojom::WebSocketAuthenticationHandler> CreateHandler(
      EnterpriseProxyErrorService* error_service,
      const GURL& destination_url = GURL(kWebSocketUrl)) {
    mojo::Remote<network::mojom::WebSocketAuthenticationHandler> remote;
    EnterpriseProxyWebSocketAuthHandler::Create(
        error_service->GetWeakPtr(), destination_url,
        remote.BindNewPipeAndPassReceiver());
    return remote;
  }

  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(EnterpriseProxyWebSocketAuthHandlerTest, Proxy407ReturnsCredentials) {
  testing::StrictMock<MockEnterpriseProxyService> service;
  EnterpriseProxyErrorService error_service(&service);
  auto remote = CreateHandler(&error_service);

  const net::AuthCredentials kExpectedCreds(u"X-Profile-ID=p1",
                                            u"bearer_token");
  EXPECT_CALL(service, ClassifyProxyAuthChallenge(_, GURL(kWebSocketUrl), _,
                                                  /*first_auth_attempt=*/true))
      .WillOnce(Return(MakeNeedsCredentialsMatch()));
  EXPECT_CALL(service, FetchProxyAuthCredentials(_, _))
      .WillOnce([&](EnterpriseProxyService::ProxyAuthChallengeMatch match,
                    EnterpriseProxyService::ProxyAuthChallengeCallback cb) {
        EXPECT_TRUE(match.first_auth_attempt);
        std::move(cb).Run(Outcome::kSuccess, kExpectedCreds,
                          net::NetLogWithSource());
      });

  base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
  remote->OnAuthRequired(MakeAuthChallenge(/*is_proxy=*/true), Make407Headers(),
                         MakeRemoteEndpoint(), future.GetCallback());
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(kExpectedCreds.username(), future.Get()->username());
  EXPECT_EQ(kExpectedCreds.password(), future.Get()->password());
}

TEST_F(EnterpriseProxyWebSocketAuthHandlerTest,
       NonProxy401ReturnsNulloptWithoutCallingService) {
  testing::StrictMock<MockEnterpriseProxyService> service;
  EnterpriseProxyErrorService error_service(&service);
  auto remote = CreateHandler(&error_service);

  base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
  remote->OnAuthRequired(MakeAuthChallenge(/*is_proxy=*/false),
                         Make401Headers(), MakeRemoteEndpoint(),
                         future.GetCallback());
  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(EnterpriseProxyWebSocketAuthHandlerTest,
       SecondProxyChallengePassesFirstAuthAttemptFalse) {
  testing::StrictMock<MockEnterpriseProxyService> service;
  EnterpriseProxyErrorService error_service(&service);
  auto remote = CreateHandler(&error_service);

  // A non-proxy 401 before the first proxy challenge must not record the
  // challenger in `seen_challengers_`.
  {
    base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
    remote->OnAuthRequired(MakeAuthChallenge(/*is_proxy=*/false),
                           Make401Headers(), MakeRemoteEndpoint(),
                           future.GetCallback());
    EXPECT_FALSE(future.Get().has_value());
  }

  {
    testing::InSequence seq;
    EXPECT_CALL(service,
                ClassifyProxyAuthChallenge(_, GURL(kWebSocketUrl), _,
                                           /*first_auth_attempt=*/true))
        .WillOnce(
            Return(MakeNeedsCredentialsMatch(/*first_auth_attempt=*/true)));
    EXPECT_CALL(service, FetchProxyAuthCredentials(_, _))
        .WillOnce([](EnterpriseProxyService::ProxyAuthChallengeMatch match,
                     EnterpriseProxyService::ProxyAuthChallengeCallback cb) {
          EXPECT_TRUE(match.first_auth_attempt);
          std::move(cb).Run(Outcome::kSuccess,
                            net::AuthCredentials(u"user", u"stale_token"),
                            net::NetLogWithSource());
        });

    EXPECT_CALL(service,
                ClassifyProxyAuthChallenge(_, GURL(kWebSocketUrl), _,
                                           /*first_auth_attempt=*/false))
        .WillOnce(
            Return(MakeNeedsCredentialsMatch(/*first_auth_attempt=*/false)));
    EXPECT_CALL(service, FetchProxyAuthCredentials(_, _))
        .WillOnce([](EnterpriseProxyService::ProxyAuthChallengeMatch match,
                     EnterpriseProxyService::ProxyAuthChallengeCallback cb) {
          EXPECT_FALSE(match.first_auth_attempt);
          std::move(cb).Run(Outcome::kSuccess,
                            net::AuthCredentials(u"user", u"fresh_token"),
                            net::NetLogWithSource());
        });
  }

  {
    base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
    remote->OnAuthRequired(MakeAuthChallenge(/*is_proxy=*/true),
                           Make407Headers(), MakeRemoteEndpoint(),
                           future.GetCallback());
    ASSERT_TRUE(future.Get().has_value());
    EXPECT_EQ(u"stale_token", future.Get()->password());
  }

  {
    base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
    remote->OnAuthRequired(MakeAuthChallenge(/*is_proxy=*/true),
                           Make407Headers(), MakeRemoteEndpoint(),
                           future.GetCallback());
    ASSERT_TRUE(future.Get().has_value());
    EXPECT_EQ(u"fresh_token", future.Get()->password());
  }
}

TEST_F(EnterpriseProxyWebSocketAuthHandlerTest,
       FirstAuthAttemptTrackedPerChallengerAndIgnoresNonApplicable) {
  testing::StrictMock<MockEnterpriseProxyService> service;
  EnterpriseProxyErrorService error_service(&service);
  auto remote = CreateHandler(&error_service);

  net::AuthChallengeInfo proxy1_challenge =
      MakeAuthChallenge(/*is_proxy=*/true);
  net::AuthChallengeInfo proxy2_challenge =
      MakeAuthChallenge(/*is_proxy=*/true);
  proxy2_challenge.challenger =
      url::SchemeHostPort("https", "proxy2.example.com", 443);

  {
    testing::InSequence seq;
    // Non-applicable decision on proxy1 must not mark proxy1 as seen.
    EXPECT_CALL(service,
                ClassifyProxyAuthChallenge(_, GURL(kWebSocketUrl), _,
                                           /*first_auth_attempt=*/true))
        .WillOnce([]() {
          EnterpriseProxyService::ProxyAuthChallengeMatch match;
          match.decision = Decision::kNotApplicable;
          return match;
        });

    // Subsequent applicable challenge on proxy1 still has first_auth_attempt =
    // true.
    EXPECT_CALL(service,
                ClassifyProxyAuthChallenge(_, GURL(kWebSocketUrl), _,
                                           /*first_auth_attempt=*/true))
        .WillOnce(
            Return(MakeNeedsCredentialsMatch(/*first_auth_attempt=*/true)));
    EXPECT_CALL(service, FetchProxyAuthCredentials(_, _))
        .WillOnce([](EnterpriseProxyService::ProxyAuthChallengeMatch,
                     EnterpriseProxyService::ProxyAuthChallengeCallback cb) {
          std::move(cb).Run(Outcome::kSuccess,
                            net::AuthCredentials(u"user", u"proxy1_token"),
                            net::NetLogWithSource());
        });

    // First challenge from a fallback proxy (proxy2) still has
    // first_auth_attempt = true even though proxy1 was already seen.
    EXPECT_CALL(service,
                ClassifyProxyAuthChallenge(_, GURL(kWebSocketUrl), _,
                                           /*first_auth_attempt=*/true))
        .WillOnce(
            Return(MakeNeedsCredentialsMatch(/*first_auth_attempt=*/true)));
    EXPECT_CALL(service, FetchProxyAuthCredentials(_, _))
        .WillOnce([](EnterpriseProxyService::ProxyAuthChallengeMatch,
                     EnterpriseProxyService::ProxyAuthChallengeCallback cb) {
          std::move(cb).Run(Outcome::kSuccess,
                            net::AuthCredentials(u"user", u"proxy2_token"),
                            net::NetLogWithSource());
        });
  }

  {
    base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
    remote->OnAuthRequired(proxy1_challenge, Make407Headers(),
                           MakeRemoteEndpoint(), future.GetCallback());
    EXPECT_FALSE(future.Get().has_value());
  }
  {
    base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
    remote->OnAuthRequired(proxy1_challenge, Make407Headers(),
                           MakeRemoteEndpoint(), future.GetCallback());
    ASSERT_TRUE(future.Get().has_value());
    EXPECT_EQ(u"proxy1_token", future.Get()->password());
  }
  {
    base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
    remote->OnAuthRequired(proxy2_challenge, Make407Headers(),
                           MakeRemoteEndpoint(), future.GetCallback());
    ASSERT_TRUE(future.Get().has_value());
    EXPECT_EQ(u"proxy2_token", future.Get()->password());
  }
}

TEST_F(EnterpriseProxyWebSocketAuthHandlerTest,
       NonCredentialsDecisionsAndFetchFailuresReturnNullopt) {
  for (Decision decision : {Decision::kNotApplicable, Decision::kDisguisedError,
                            Decision::kNoCredentialsNeeded}) {
    testing::StrictMock<MockEnterpriseProxyService> service;
    EnterpriseProxyErrorService error_service(&service);
    auto remote = CreateHandler(&error_service);

    EXPECT_CALL(service,
                ClassifyProxyAuthChallenge(_, GURL(kWebSocketUrl), _, true))
        .WillOnce([decision]() {
          EnterpriseProxyService::ProxyAuthChallengeMatch match;
          match.decision = decision;
          return match;
        });

    base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
    remote->OnAuthRequired(MakeAuthChallenge(/*is_proxy=*/true),
                           Make407Headers(), MakeRemoteEndpoint(),
                           future.GetCallback());
    EXPECT_FALSE(future.Get().has_value());
    EXPECT_FALSE(error_service.TakeDisguisedError(0).has_value());
  }

  for (Outcome outcome : {Outcome::kSignInRequired, Outcome::kFailure}) {
    testing::StrictMock<MockEnterpriseProxyService> service;
    EnterpriseProxyErrorService error_service(&service);
    auto remote = CreateHandler(&error_service);

    EXPECT_CALL(service,
                ClassifyProxyAuthChallenge(_, GURL(kWebSocketUrl), _, true))
        .WillOnce(Return(MakeNeedsCredentialsMatch()));
    EXPECT_CALL(service, FetchProxyAuthCredentials(_, _))
        .WillOnce(
            [outcome](EnterpriseProxyService::ProxyAuthChallengeMatch,
                      EnterpriseProxyService::ProxyAuthChallengeCallback cb) {
              std::move(cb).Run(outcome, std::nullopt, net::NetLogWithSource());
            });

    base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
    remote->OnAuthRequired(MakeAuthChallenge(/*is_proxy=*/true),
                           Make407Headers(), MakeRemoteEndpoint(),
                           future.GetCallback());
    EXPECT_FALSE(future.Get().has_value());
    EXPECT_FALSE(error_service.TakeDisguisedError(0).has_value());
  }
}

TEST_F(EnterpriseProxyWebSocketAuthHandlerTest,
       TryHandleAuthRequiredDistinguishesNotApplicableFromManagedFailClosed) {
  testing::StrictMock<MockEnterpriseProxyService> service;
  EnterpriseProxyErrorService error_service(&service);
  EnterpriseProxyWebSocketAuthHandler handler(error_service.GetWeakPtr(),
                                              GURL(kWebSocketUrl));

  // Non-proxy 401 returns false and leaves the callback untouched for
  // extensions.
  {
    base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
    auto callback = future.GetCallback();
    EXPECT_FALSE(handler.TryHandleAuthRequired(
        MakeAuthChallenge(/*is_proxy=*/false), Make401Headers(), callback));
    EXPECT_TRUE(callback);
    EXPECT_FALSE(future.IsReady());
  }

  // `kNotApplicable` proxy 407 returns false and leaves the callback untouched.
  {
    EXPECT_CALL(service,
                ClassifyProxyAuthChallenge(_, GURL(kWebSocketUrl), _, true))
        .WillOnce([]() {
          EnterpriseProxyService::ProxyAuthChallengeMatch match;
          match.decision = Decision::kNotApplicable;
          return match;
        });
    base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
    auto callback = future.GetCallback();
    EXPECT_FALSE(handler.TryHandleAuthRequired(
        MakeAuthChallenge(/*is_proxy=*/true), Make407Headers(), callback));
    EXPECT_TRUE(callback);
    EXPECT_FALSE(future.IsReady());
  }

  // Managed fail-closed decisions (`kDisguisedError`, `kNoCredentialsNeeded`)
  // return true and consume the callback with `std::nullopt` so extensions
  // cannot intercept managed gateway challenges.
  for (Decision decision :
       {Decision::kDisguisedError, Decision::kNoCredentialsNeeded}) {
    EnterpriseProxyWebSocketAuthHandler fail_closed_handler(
        error_service.GetWeakPtr(), GURL(kWebSocketUrl));
    EXPECT_CALL(service,
                ClassifyProxyAuthChallenge(_, GURL(kWebSocketUrl), _, true))
        .WillOnce([decision]() {
          EnterpriseProxyService::ProxyAuthChallengeMatch match;
          match.decision = decision;
          return match;
        });
    base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
    auto callback = future.GetCallback();
    EXPECT_TRUE(fail_closed_handler.TryHandleAuthRequired(
        MakeAuthChallenge(/*is_proxy=*/true), Make407Headers(), callback));
    EXPECT_FALSE(callback);
    ASSERT_TRUE(future.IsReady());
    EXPECT_FALSE(future.Get().has_value());
    EXPECT_FALSE(error_service.TakeDisguisedError(0).has_value());
  }
}

TEST_F(EnterpriseProxyWebSocketAuthHandlerTest,
       ServiceDestroyedBeforeChallengeReturnsNullopt) {
  auto service =
      std::make_unique<testing::StrictMock<MockEnterpriseProxyService>>();
  auto error_service =
      std::make_unique<EnterpriseProxyErrorService>(service.get());
  auto remote = CreateHandler(error_service.get());

  error_service.reset();
  service.reset();

  base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
  remote->OnAuthRequired(MakeAuthChallenge(/*is_proxy=*/true), Make407Headers(),
                         MakeRemoteEndpoint(), future.GetCallback());
  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(EnterpriseProxyWebSocketAuthHandlerTest,
       ServiceDestroyedDuringFetchReturnsNullopt) {
  auto service =
      std::make_unique<testing::StrictMock<MockEnterpriseProxyService>>();
  auto error_service =
      std::make_unique<EnterpriseProxyErrorService>(service.get());
  auto remote = CreateHandler(error_service.get());

  EnterpriseProxyService::ProxyAuthChallengeCallback in_flight_cb;
  EXPECT_CALL(*service,
              ClassifyProxyAuthChallenge(_, GURL(kWebSocketUrl), _, true))
      .WillOnce(Return(MakeNeedsCredentialsMatch()));
  EXPECT_CALL(*service, FetchProxyAuthCredentials(_, _))
      .WillOnce([&](EnterpriseProxyService::ProxyAuthChallengeMatch,
                    EnterpriseProxyService::ProxyAuthChallengeCallback cb) {
        in_flight_cb = std::move(cb);
      });

  base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
  remote->OnAuthRequired(MakeAuthChallenge(/*is_proxy=*/true), Make407Headers(),
                         MakeRemoteEndpoint(), future.GetCallback());
  remote.FlushForTesting();
  ASSERT_TRUE(in_flight_cb);
  EXPECT_FALSE(future.IsReady());

  // Destroying the services and dropping the pending fetch callback must still
  // resolve the Mojo callback cleanly with `std::nullopt`.
  error_service.reset();
  service.reset();
  in_flight_cb.Reset();

  EXPECT_FALSE(future.Get().has_value());
}

TEST_F(EnterpriseProxyWebSocketAuthHandlerTest,
       MaybeCreateHelpersRespectFeatureAndPolicyConfig) {
  // Feature disabled -> neither helper binds.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(kEnableDynamicRouteFetching);
    std::unique_ptr<TestingProfile> profile =
        BuildProfile(/*has_managed_pvds=*/true);
    EXPECT_FALSE(
        MaybeCreateWebSocketAuthHandler(profile.get(), GURL(kWebSocketUrl))
            .is_valid());
    EXPECT_TRUE(
        MaybeCreateWebSocketAuthCallback(profile.get(), GURL(kWebSocketUrl))
            .is_null());
  }

  // Null browser context -> neither helper binds.
  {
    base::test::ScopedFeatureList feature_list(kEnableDynamicRouteFetching);
    EXPECT_FALSE(MaybeCreateWebSocketAuthHandler(nullptr, GURL(kWebSocketUrl))
                     .is_valid());
    EXPECT_TRUE(MaybeCreateWebSocketAuthCallback(nullptr, GURL(kWebSocketUrl))
                    .is_null());
  }

  // Feature enabled with no managed PvDs -> neither helper binds.
  {
    base::test::ScopedFeatureList feature_list(kEnableDynamicRouteFetching);
    std::unique_ptr<TestingProfile> profile =
        BuildProfile(/*has_managed_pvds=*/false);
    EXPECT_FALSE(
        MaybeCreateWebSocketAuthHandler(profile.get(), GURL(kWebSocketUrl))
            .is_valid());
    EXPECT_TRUE(
        MaybeCreateWebSocketAuthCallback(profile.get(), GURL(kWebSocketUrl))
            .is_null());
  }

  // Feature enabled with managed PvDs -> both helpers bind when
  // `EnterpriseProxyErrorService` is available (and stay null without it).
  {
    base::test::ScopedFeatureList feature_list(kEnableDynamicRouteFetching);
    std::unique_ptr<TestingProfile> profile_without_error_service =
        BuildProfile(/*has_managed_pvds=*/true,
                     /*include_error_service=*/false);
    EXPECT_FALSE(MaybeCreateWebSocketAuthHandler(
                     profile_without_error_service.get(), GURL(kWebSocketUrl))
                     .is_valid());
    EXPECT_TRUE(MaybeCreateWebSocketAuthCallback(
                    profile_without_error_service.get(), GURL(kWebSocketUrl))
                    .is_null());

    std::unique_ptr<TestingProfile> profile =
        BuildProfile(/*has_managed_pvds=*/true);
    EXPECT_TRUE(
        MaybeCreateWebSocketAuthHandler(profile.get(), GURL(kWebSocketUrl))
            .is_valid());
    EXPECT_FALSE(
        MaybeCreateWebSocketAuthCallback(profile.get(), GURL(kWebSocketUrl))
            .is_null());
  }
}

}  // namespace
}  // namespace enterprise_net
