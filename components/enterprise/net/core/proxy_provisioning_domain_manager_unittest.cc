// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/proxy_provisioning_domain_manager.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/enterprise/browser/identifiers/profile_id_service.h"
#include "components/enterprise/net/core/auth_scope_metadata.h"
#include "components/enterprise/net/core/enterprise_network_auth_service.h"
#include "components/enterprise/net/core/features.h"
#include "components/enterprise/net/core/provisioning_domain_fetcher.h"
#include "components/enterprise/net/core/scoped_extra_allowed_domains_for_testing.h"
#include "components/enterprise/net/core/timer_utils.h"
#include "components/enterprise/net/core/types.h"
#include "components/enterprise/net/core/utils.h"
#include "components/policy/core/common/policy_logger.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/version_info/channel.h"
#include "net/http/http_status_code.h"
#include "net/http/http_util.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace enterprise_net {
namespace {

constexpr char kTestDomain[] = "api.example.com";
constexpr char kTestUrl[] = "https://api.example.com/.well-known/pvd";

constexpr char kTestPvdJson[] = R"({
  "identifier": "api.example.com",
  "expires": "Wed, 21 Oct 2026 07:28:00 GMT",
  "proxies": [
    {
      "identifier": "proxy1",
      "protocol": "https-connect",
      "proxy": "proxy1.example.com:443",
      "google_chrome": {
        "auth": {
          "type": "profile_bearer_token",
          "scope": "cloud_secure_gateway"
        },
        "extra_headers": [
          {
            "key": "X-Client-ID",
            "value": "test_client",
            "type": "constant"
          },
          {
            "key": "X-Profile-ID",
            "value": "${profile_id}",
            "type": "variable"
          }
        ]
      }
    },
    {
      "identifier": "proxy2",
      "protocol": "https-connect",
      "proxy": "proxy2.example.com:443"
    }
  ],
  "proxy-match": [
    {
      "proxies": ["proxy1"],
      "domains": ["*.secure.com"],
      "ports": [443]
    },
    {
      "proxies": ["DIRECT"],
      "domains": ["internal.direct.com"]
    },
    {
      "proxies": ["proxy2"],
      "subnets": ["10.0.0.0/8"]
    }
  ]
})";

class MockDomainObserver : public ProxyProvisioningDomainManager::Observer {
 public:
  MOCK_METHOD(void,
              OnProvisioningDomainStateChanged,
              (ProxyProvisioningDomainManager * domain_manager),
              (override));
};

class ProxyProvisioningDomainManagerTest : public testing::Test {
 public:
  ProxyProvisioningDomainManagerTest() {
    pref_service_.registry()->RegisterStringPref("intl.accept_languages",
                                                 "en-US,en;q=0.9");
  }

  void SetUp() override {
    policy::PolicyLogger::GetInstance()->ResetLoggerForTesting();
    scoped_allowed_domains_ =
        std::make_unique<ScopedExtraAllowedDomainsForTesting>(
            std::vector<std::string>{"example.com"});
  }

  void TearDown() override {
    policy::PolicyLogger::GetInstance()->ResetLoggerForTesting();
  }

 protected:
  base::ListValue GetPolicyLogs() {
    base::test::TestFuture<base::ListValue> future;
    policy::PolicyLogger::GetInstance()->GetAsList(future.GetCallback());
    return future.Take();
  }

  std::unique_ptr<EnterpriseNetworkAuthService> CreateAuthService() {
    return std::make_unique<EnterpriseNetworkAuthService>(
        identity_test_env_.identity_manager(), &pref_service_,
        &profile_id_service_, version_info::Channel::UNKNOWN);
  }

  std::unique_ptr<ProxyProvisioningDomainManager> CreateManager(
      const ProvisioningDomainConfig& policy,
      EnterpriseNetworkAuthService* auth_service,
      const base::DictValue* cached_config_dict = nullptr) {
    auto url_loader_factory_callback = base::BindRepeating(
        [](network::TestURLLoaderFactory* test_url_loader_factory)
            -> scoped_refptr<network::SharedURLLoaderFactory> {
          return test_url_loader_factory->GetSafeWeakWrapper();
        },
        &test_url_loader_factory_);
    return std::make_unique<ProxyProvisioningDomainManager>(
        base::Value(ProvisioningDomainConfigToDict(policy)), cached_config_dict,
        auth_service, std::move(url_loader_factory_callback));
  }

  void SetUpPrimaryAccount(const std::string& email = "user@managed.com",
                           const std::string& hosted_domain = "managed.com") {
    AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
        email, signin::ConsentLevel::kSignin);
    identity_test_env_.SimulateSuccessfulFetchOfAccountInfo(
        account_info.GetAccountId(), account_info.GetEmail(),
        account_info.GetGaiaId(), hosted_domain, "Full Name", "Given Name",
        "en-US", "picture_url");
  }

  void ExpectRoutesEvicted(ProxyProvisioningDomainManager* manager,
                           TokenFetchError expected_error) {
    EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedBlocked,
              manager->state());
    ASSERT_TRUE(manager->last_failure().has_value());
    ASSERT_TRUE(manager->last_failure()->fetch_error.has_value());
    EXPECT_EQ(expected_error,
              manager->last_failure()->fetch_error->token_fetch_error);
    EXPECT_TRUE(manager->fetched_config().proxy_endpoints.empty());
    EXPECT_TRUE(manager->fetched_config().routing_rules.empty());
    EXPECT_EQ(kTestDomain, manager->fetched_config().pvd_id);
    EXPECT_TRUE(manager->ShouldEvictCachedConfig());
  }

  ProvisioningDomainConfig CreateTestPolicyConfig() {
    ProvisioningDomainConfig policy;
    policy.pvd_id = kTestDomain;
    return policy;
  }

  ProvisioningDomainConfig CreateTestPolicyConfigWithAuthAndHeaders() {
    ProvisioningDomainConfig policy;
    policy.pvd_id = kTestDomain;
    policy.auth_config = ProxyAuthConfig{
        .type = AuthType::kProfileBearerToken,
        .scope = AuthScope::kCloudSecureGateway,
    };
    policy.extra_headers = {
        ProxyExtraHeader("X-Client-ID", "test_client",
                         ProxyExtraHeader::HeaderType::kConstant),
        ProxyExtraHeader("X-Profile-ID", "${profile_id}",
                         ProxyExtraHeader::HeaderType::kVariable),
    };
    return policy;
  }

  void ExpectStateTransitions(
      MockDomainObserver& observer,
      ProxyProvisioningDomainManager* manager,
      const std::vector<ProvisioningDomainProxyConfig::State>& states) {
    auto& call =
        EXPECT_CALL(observer, OnProvisioningDomainStateChanged(manager));
    for (auto expected_state : states) {
      call.WillOnce(
          [manager, expected_state](ProxyProvisioningDomainManager* m) {
            EXPECT_EQ(manager, m);
            EXPECT_EQ(expected_state, m->state());
          });
    }
  }

  void ExpectStateTransitionTo(
      MockDomainObserver& observer,
      ProxyProvisioningDomainManager* manager,
      ProvisioningDomainProxyConfig::State final_state) {
    ExpectStateTransitions(
        observer, manager,
        {ProvisioningDomainProxyConfig::State::kFetching, final_state});
  }

  void SimulateHttpError(int http_status = 500,
                         const std::string& url = kTestUrl) {
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());
    network::URLLoaderCompletionStatus status(net::ERR_FAILED);
    auto head = network::mojom::URLResponseHead::New();
    head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
        base::StringPrintf("HTTP/1.1 %d Error\r\n\r\n", http_status));
    test_url_loader_factory_.SimulateResponseForPendingRequest(
        GURL(url), status, std::move(head), "");
  }

  void FastForwardAndFailTransient(ProxyProvisioningDomainManager* manager,
                                   base::TimeDelta expected_delay) {
    task_environment_.FastForwardBy(
        manager->GetCurrentExpirationDelayForTesting());
    SimulateHttpError(500);
    EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedTransient,
              manager->state());
    EXPECT_TRUE(manager->IsExpirationTimerRunningForTesting());
    EXPECT_EQ(expected_delay, manager->GetCurrentExpirationDelayForTesting());
  }

  void WaitForFetchingState(ProxyProvisioningDomainManager* manager) {
    MockDomainObserver observer;
    manager->AddObserver(&observer);
    base::RunLoop fetching_loop;
    EXPECT_CALL(observer, OnProvisioningDomainStateChanged(manager))
        .WillOnce([&](ProxyProvisioningDomainManager* m) {
          EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFetching,
                    m->state());
          fetching_loop.Quit();
        });
    fetching_loop.Run();
    manager->RemoveObserver(&observer);
    ASSERT_EQ(ProvisioningDomainProxyConfig::State::kFetching,
              manager->state());
  }

  void ExpectFailedTransientWithInitialRetry(
      const ProxyProvisioningDomainManager& manager,
      ProvisioningDomainFetchResultStatus expected_status) {
    EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedTransient,
              manager.state());
    ASSERT_TRUE(manager.last_failure().has_value());
    ASSERT_TRUE(manager.last_failure()->fetch_error.has_value());
    EXPECT_EQ(expected_status, manager.last_failure()->fetch_error->status);
    EXPECT_TRUE(manager.IsExpirationTimerRunningForTesting());
    EXPECT_EQ(kTransientInitialRetryDelay,
              manager.GetCurrentExpirationDelayForTesting());
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  signin::IdentityTestEnvironment identity_test_env_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  TestingPrefServiceSimple pref_service_;
  enterprise::ProfileIdService profile_id_service_{"test_profile_id"};
  std::unique_ptr<ScopedExtraAllowedDomainsForTesting> scoped_allowed_domains_;
};

TEST_F(ProxyProvisioningDomainManagerTest,
       StateTransitionsAndRoutePreservation) {
  auto auth_service = CreateAuthService();
  MockDomainObserver observer;

  // On creation, manager automatically posts an initial casual refresh.
  auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());
  manager->AddObserver(&observer);

  // Simulate successful HTTP response with diverse rules.
  ExpectStateTransitionTo(observer, manager.get(),
                          ProvisioningDomainProxyConfig::State::kValid);

  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, kTestPvdJson));

  EXPECT_FALSE(manager->is_refresh_in_progress());
  EXPECT_EQ(2u, manager->fetched_config().proxy_endpoints.size());
  EXPECT_EQ(3u, manager->fetched_config().routing_rules.size());
  EXPECT_EQ(std::vector<std::string>{"DIRECT"},
            manager->fetched_config().routing_rules[1].proxies);

  // Trigger another refresh using ForceRefresh that fails with transient HTTP
  // 500 error.
  ExpectStateTransitionTo(
      observer, manager.get(),
      ProvisioningDomainProxyConfig::State::kFailedTransient);

  manager->ForceRefresh();
  for (int i = 0; i < 3; ++i) {
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());
    test_url_loader_factory_.SimulateResponseForPendingRequest(
        kTestUrl, "", net::HTTP_INTERNAL_SERVER_ERROR);
  }
  EXPECT_FALSE(manager->is_refresh_in_progress());
  // Verify previous valid routes were PRESERVED!
  EXPECT_EQ(2u, manager->fetched_config().proxy_endpoints.size());
  EXPECT_EQ(3u, manager->fetched_config().routing_rules.size());

  // Trigger another refresh that fails with blocked JSON parse error.
  ExpectStateTransitionTo(observer, manager.get(),
                          ProvisioningDomainProxyConfig::State::kFailedBlocked);

  manager->ForceRefresh();
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  test_url_loader_factory_.SimulateResponseForPendingRequest(kTestUrl,
                                                             "{invalid_json");
  EXPECT_FALSE(manager->is_refresh_in_progress());
  // Verify previous valid routes were PRESERVED on blocked error for maximal
  // availability!
  EXPECT_EQ(2u, manager->fetched_config().proxy_endpoints.size());
  EXPECT_EQ(3u, manager->fetched_config().routing_rules.size());

  manager->RemoveObserver(&observer);
}

TEST_F(ProxyProvisioningDomainManagerTest, ForceRefreshCancelsInFlightFetch) {
  auto auth_service = CreateAuthService();
  auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());

  MockDomainObserver observer;
  manager->AddObserver(&observer);

  ExpectStateTransitionTo(observer, manager.get(),
                          ProvisioningDomainProxyConfig::State::kValid);

  // ForceRefresh should cancel the in-flight fetch and re-trigger.
  manager->ForceRefresh();
  EXPECT_TRUE(manager->is_refresh_in_progress());
  EXPECT_EQ(1, test_url_loader_factory_.NumPending());

  test_url_loader_factory_.SimulateResponseForPendingRequest(kTestUrl,
                                                             kTestPvdJson);
  EXPECT_FALSE(manager->is_refresh_in_progress());

  manager->RemoveObserver(&observer);
}

TEST_F(ProxyProvisioningDomainManagerTest, CancelRefreshAbortsInFlightRequest) {
  auto auth_service = CreateAuthService();
  auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());

  WaitForFetchingState(manager.get());
  EXPECT_TRUE(manager->is_refresh_in_progress());
  EXPECT_EQ(1, test_url_loader_factory_.NumPending());

  MockDomainObserver observer;
  manager->AddObserver(&observer);
  ExpectStateTransitions(
      observer, manager.get(),
      {ProvisioningDomainProxyConfig::State::kRefreshNeeded});

  manager->CancelRefresh();
  EXPECT_FALSE(manager->is_refresh_in_progress());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kRefreshNeeded,
            manager->state());

  manager->RemoveObserver(&observer);
}

TEST_F(ProxyProvisioningDomainManagerTest,
       CancelRefreshImmediatelyAfterConstruction) {
  base::HistogramTester histogram_tester;
  auto auth_service = CreateAuthService();
  auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());

  MockDomainObserver observer;
  manager->AddObserver(&observer);
  ExpectStateTransitions(
      observer, manager.get(),
      {ProvisioningDomainProxyConfig::State::kRefreshNeeded});

  // Immediately upon construction (before the posted StartRefreshInternal task
  // runs), is_refresh_in_progress() is true while in kRefreshNeeded.
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kRefreshNeeded,
            manager->state());
  EXPECT_TRUE(manager->is_refresh_in_progress());
  EXPECT_TRUE(test_url_loader_factory_.pending_requests()->empty());

  manager->CancelRefresh();
  EXPECT_FALSE(manager->is_refresh_in_progress());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kRefreshNeeded,
            manager->state());

  // Draining pending tasks via `NumPending()` should not start a fetch after
  // cancellation.
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
  EXPECT_FALSE(manager->is_refresh_in_progress());
  histogram_tester.ExpectTotalCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger", 0);

  manager->RemoveObserver(&observer);
}

TEST_F(ProxyProvisioningDomainManagerTest, ToDictContainsDetailedContent) {
  auto auth_service = CreateAuthService();
  auto manager = CreateManager(CreateTestPolicyConfigWithAuthAndHeaders(),
                               auth_service.get());

  // Verify debug info before fetch runs.
  base::DictValue debug_info_initial = manager->ToDict();
  const base::DictValue* policy_dict = debug_info_initial.FindDict("policy");
  ASSERT_NE(nullptr, policy_dict);
  EXPECT_EQ(kTestDomain, policy_dict->FindStr("pvd_id"));
  ASSERT_NE(nullptr, policy_dict->FindDict("auth_config"));
  EXPECT_EQ("profile_bearer_token",
            policy_dict->FindDict("auth_config")->FindStr("type"));

  const base::ListValue* extra_headers_list =
      policy_dict->FindList("extra_headers");
  ASSERT_NE(nullptr, extra_headers_list);

  base::ListValue expected_headers;
  {
    base::DictValue h1;
    h1.Set("key", "X-Client-ID");
    h1.Set("value", "test_client");
    h1.Set("type", "constant");
    expected_headers.Append(std::move(h1));

    base::DictValue h2;
    h2.Set("key", "X-Profile-ID");
    h2.Set("value", "${profile_id}");
    h2.Set("type", "variable");
    expected_headers.Append(std::move(h2));
  }
  EXPECT_EQ(*extra_headers_list, expected_headers);

  const base::DictValue* initial_config_dict =
      debug_info_initial.FindDict("fetched_config");
  ASSERT_NE(nullptr, initial_config_dict);
  EXPECT_EQ("RefreshNeeded", initial_config_dict->FindStr("state"));

  // Start refresh and complete successfully.
  auto manager_http =
      CreateManager(CreateTestPolicyConfig(), auth_service.get());

  MockDomainObserver observer;
  manager_http->AddObserver(&observer);

  ExpectStateTransitionTo(observer, manager_http.get(),
                          ProvisioningDomainProxyConfig::State::kValid);

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, kTestPvdJson));

  // Verify detailed debug info after successful refresh.
  base::DictValue debug_info = manager_http->ToDict();
  const base::DictValue* fetched_config_dict =
      debug_info.FindDict("fetched_config");
  ASSERT_NE(nullptr, fetched_config_dict);
  EXPECT_EQ(kTestDomain, fetched_config_dict->FindStr("identifier"));
  EXPECT_EQ("Valid", fetched_config_dict->FindStr("state"));

  const base::ListValue* proxies = fetched_config_dict->FindList("proxies");
  ASSERT_NE(nullptr, proxies);
  EXPECT_EQ(2u, proxies->size());

  const base::ListValue* proxy_match =
      fetched_config_dict->FindList("proxy-match");
  ASSERT_NE(nullptr, proxy_match);
  EXPECT_EQ(3u, proxy_match->size());

  manager_http->RemoveObserver(&observer);
}

TEST_F(ProxyProvisioningDomainManagerTest,
       ErrorClassificationTransientVsPermanent) {
  auto auth_service = CreateAuthService();

  // Test blocked error case with HTTP 404 Not Found and 400 Bad Request.
  for (net::HttpStatusCode status_code :
       {net::HTTP_NOT_FOUND, net::HTTP_BAD_REQUEST}) {
    auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());
    test_url_loader_factory_.SimulateResponseForPendingRequest(kTestUrl, "",
                                                               status_code);
    EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedBlocked,
              manager->state());
    ASSERT_TRUE(manager->last_failure().has_value());
    ASSERT_TRUE(manager->last_failure()->fetch_error.has_value());
    EXPECT_EQ(ProvisioningDomainFetchResultStatus::kHttpError,
              manager->last_failure()->fetch_error->status);
    EXPECT_EQ(net::OK, manager->last_failure()->fetch_error->net_error);
    EXPECT_EQ(status_code, manager->last_failure()->fetch_error->response_code);
    base::DictValue dict_info = manager->ToDict();
    EXPECT_EQ("HttpError",
              dict_info.FindStrByDottedPath("last_failure.failure_reason"));
    EXPECT_EQ(dict_info.FindStrByDottedPath("last_failure.net_error"),
              std::nullopt);
    EXPECT_EQ(status_code,
              dict_info.FindIntByDottedPath("last_failure.http_response_code"));
  }

  // Test transient error case with network disconnection error.
  {
    auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());
    test_url_loader_factory_.SimulateResponseForPendingRequest(
        GURL(kTestUrl),
        network::URLLoaderCompletionStatus(net::ERR_INTERNET_DISCONNECTED),
        network::mojom::URLResponseHead::New(), "");
    EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedTransient,
              manager->state());
    ASSERT_TRUE(manager->last_failure().has_value());
    ASSERT_TRUE(manager->last_failure()->fetch_error.has_value());
    EXPECT_EQ(ProvisioningDomainFetchResultStatus::kHttpError,
              manager->last_failure()->fetch_error->status);
    EXPECT_EQ(net::ERR_INTERNET_DISCONNECTED,
              manager->last_failure()->fetch_error->net_error);
    EXPECT_FALSE(
        manager->last_failure()->fetch_error->response_code.has_value());
    base::DictValue dict_info = manager->ToDict();
    EXPECT_EQ("ERR_INTERNET_DISCONNECTED",
              dict_info.FindStrByDottedPath("last_failure.net_error"));
  }

  // Test blocked transient error case with auth token fetch without primary
  // account.
  {
    auto manager = CreateManager(CreateTestPolicyConfigWithAuthAndHeaders(),
                                 auth_service.get());
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return manager->state() ==
             ProvisioningDomainProxyConfig::State::kFailedBlocked;
    }));
    EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedBlocked,
              manager->state());
    ASSERT_TRUE(manager->last_failure().has_value());
    ASSERT_TRUE(manager->last_failure()->fetch_error.has_value());
    EXPECT_EQ(ProvisioningDomainFetchResultStatus::kTokenFetchError,
              manager->last_failure()->fetch_error->status);
    EXPECT_EQ(TokenFetchError::kNoPrimaryAccount,
              manager->last_failure()->fetch_error->token_fetch_error);
    EXPECT_EQ(net::OK, manager->last_failure()->fetch_error->net_error);
    base::DictValue dict_info = manager->ToDict();
    EXPECT_EQ("TokenFetchError",
              dict_info.FindStrByDottedPath("last_failure.failure_reason"));
    EXPECT_EQ("no_primary_account",
              dict_info.FindStrByDottedPath("last_failure.token_fetch_error"));
    EXPECT_EQ(dict_info.FindStrByDottedPath("last_failure.net_error"),
              std::nullopt);
  }

  // Test blocked error case with certificate error.
  {
    auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());
    test_url_loader_factory_.SimulateResponseForPendingRequest(
        GURL(kTestUrl),
        network::URLLoaderCompletionStatus(net::ERR_CERT_COMMON_NAME_INVALID),
        network::mojom::URLResponseHead::New(), "");
    EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedBlocked,
              manager->state());
    ASSERT_TRUE(manager->last_failure().has_value());
    ASSERT_TRUE(manager->last_failure()->fetch_error.has_value());
    EXPECT_EQ(ProvisioningDomainFetchResultStatus::kHttpError,
              manager->last_failure()->fetch_error->status);
    EXPECT_EQ(net::ERR_CERT_COMMON_NAME_INVALID,
              manager->last_failure()->fetch_error->net_error);
    EXPECT_FALSE(
        manager->last_failure()->fetch_error->response_code.has_value());
    base::DictValue dict_info = manager->ToDict();
    EXPECT_EQ("ERR_CERT_COMMON_NAME_INVALID",
              dict_info.FindStrByDottedPath("last_failure.net_error"));
  }

  // Test permanent error case with invalid URL net error.
  {
    auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());
    test_url_loader_factory_.SimulateResponseForPendingRequest(
        GURL(kTestUrl),
        network::URLLoaderCompletionStatus(net::ERR_INVALID_URL),
        network::mojom::URLResponseHead::New(), "");
    EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedPermanent,
              manager->state());
    ASSERT_TRUE(manager->last_failure().has_value());
    ASSERT_TRUE(manager->last_failure()->fetch_error.has_value());
    EXPECT_EQ(ProvisioningDomainFetchResultStatus::kHttpError,
              manager->last_failure()->fetch_error->status);
    EXPECT_EQ(net::ERR_INVALID_URL,
              manager->last_failure()->fetch_error->net_error);
    EXPECT_FALSE(
        manager->last_failure()->fetch_error->response_code.has_value());
    base::DictValue dict_info = manager->ToDict();
    EXPECT_EQ("ERR_INVALID_URL",
              dict_info.FindStrByDottedPath("last_failure.net_error"));
  }

  // Test transient error case with HTTP 429 Too Many Requests.
  {
    auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());
    test_url_loader_factory_.SimulateResponseForPendingRequest(
        kTestUrl, "", net::HTTP_TOO_MANY_REQUESTS);
    EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedTransient,
              manager->state());
    ASSERT_TRUE(manager->last_failure().has_value());
    ASSERT_TRUE(manager->last_failure()->fetch_error.has_value());
    EXPECT_EQ(ProvisioningDomainFetchResultStatus::kHttpError,
              manager->last_failure()->fetch_error->status);
    EXPECT_EQ(net::HTTP_TOO_MANY_REQUESTS,
              manager->last_failure()->fetch_error->response_code);
  }

  // Test transient error case with HTTP 503 Service Unavailable (exhausting
  // SimpleURLLoader retries).
  {
    auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());
    for (int i = 0; i < 3; ++i) {
      ASSERT_EQ(1, test_url_loader_factory_.NumPending());
      test_url_loader_factory_.SimulateResponseForPendingRequest(
          kTestUrl, "", net::HTTP_SERVICE_UNAVAILABLE);
    }
    EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedTransient,
              manager->state());
    ASSERT_TRUE(manager->last_failure().has_value());
    ASSERT_TRUE(manager->last_failure()->fetch_error.has_value());
    EXPECT_EQ(ProvisioningDomainFetchResultStatus::kHttpError,
              manager->last_failure()->fetch_error->status);
    EXPECT_EQ(net::HTTP_SERVICE_UNAVAILABLE,
              manager->last_failure()->fetch_error->response_code);
  }

  // Test transient error case with HTTP 408 Request Timeout.
  {
    auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());
    test_url_loader_factory_.SimulateResponseForPendingRequest(
        kTestUrl, "", net::HTTP_REQUEST_TIMEOUT);
    EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedTransient,
              manager->state());
    ASSERT_TRUE(manager->last_failure().has_value());
    ASSERT_TRUE(manager->last_failure()->fetch_error.has_value());
    EXPECT_EQ(ProvisioningDomainFetchResultStatus::kHttpError,
              manager->last_failure()->fetch_error->status);
    EXPECT_EQ(net::HTTP_REQUEST_TIMEOUT,
              manager->last_failure()->fetch_error->response_code);
  }

  // Test transient error cases with HTTP 401 Unauthorized and 403 Forbidden.
  for (net::HttpStatusCode status_code :
       {net::HTTP_UNAUTHORIZED, net::HTTP_FORBIDDEN}) {
    auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());
    test_url_loader_factory_.SimulateResponseForPendingRequest(kTestUrl, "",
                                                               status_code);
    EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedTransient,
              manager->state());
    ASSERT_TRUE(manager->last_failure().has_value());
    ASSERT_TRUE(manager->last_failure()->fetch_error.has_value());
    EXPECT_EQ(ProvisioningDomainFetchResultStatus::kHttpError,
              manager->last_failure()->fetch_error->status);
    EXPECT_EQ(status_code, manager->last_failure()->fetch_error->response_code);
  }

  // Test blocked error case with unparsable JSON response.
  {
    auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());
    test_url_loader_factory_.SimulateResponseForPendingRequest(
        kTestUrl, "{ not valid json }", net::HTTP_OK);
    EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedBlocked,
              manager->state());
    ASSERT_TRUE(manager->last_failure().has_value());
    ASSERT_TRUE(manager->last_failure()->fetch_error.has_value());
    EXPECT_EQ(ProvisioningDomainFetchResultStatus::kParseError,
              manager->last_failure()->fetch_error->status);
    EXPECT_FALSE(
        manager->last_failure()->fetch_error->response_code.has_value());
    base::DictValue dict_info = manager->ToDict();
    EXPECT_EQ("ParseError",
              dict_info.FindStrByDottedPath("last_failure.failure_reason"));
  }
}

TEST_F(ProxyProvisioningDomainManagerTest, NullURLLoaderFactoryRecovery) {
  auto auth_service = CreateAuthService();
  bool return_valid_factory = false;

  auto url_loader_factory_callback = base::BindRepeating(
      [](network::TestURLLoaderFactory* test_url_loader_factory,
         bool* return_valid_factory)
          -> scoped_refptr<network::SharedURLLoaderFactory> {
        if (!*return_valid_factory) {
          return nullptr;
        }
        return test_url_loader_factory->GetSafeWeakWrapper();
      },
      &test_url_loader_factory_, &return_valid_factory);

  MockDomainObserver observer;

  base::RunLoop run_loop;
  EXPECT_CALL(observer, OnProvisioningDomainStateChanged(testing::_))
      .WillOnce([&run_loop](auto*) { run_loop.Quit(); });

  auto manager = std::make_unique<ProxyProvisioningDomainManager>(
      base::Value(ProvisioningDomainConfigToDict(CreateTestPolicyConfig())),
      /*cached_config_dict=*/nullptr, auth_service.get(),
      std::move(url_loader_factory_callback));
  manager->AddObserver(&observer);

  run_loop.Run();
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedTransient,
            manager->state());
  EXPECT_FALSE(manager->last_failure().has_value());

  // Make factory available and force refresh.
  return_valid_factory = true;
  ExpectStateTransitionTo(observer, manager.get(),
                          ProvisioningDomainProxyConfig::State::kValid);
  manager->ForceRefresh();

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, kTestPvdJson));

  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid, manager->state());
  EXPECT_FALSE(manager->last_failure().has_value());
}

TEST_F(ProxyProvisioningDomainManagerTest, RestoresFromCachedConfigDict) {
  auto auth_service = CreateAuthService();

  // Create a manager and populate its fetched config by simulating network
  // response.
  auto initial_manager =
      CreateManager(CreateTestPolicyConfig(), auth_service.get());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, kTestPvdJson));

  base::DictValue cached_dict = initial_manager->ToDict();

  auto url_loader_factory_callback = base::BindRepeating(
      [](network::TestURLLoaderFactory* test_url_loader_factory)
          -> scoped_refptr<network::SharedURLLoaderFactory> {
        return test_url_loader_factory->GetSafeWeakWrapper();
      },
      &test_url_loader_factory_);

  // Create a new manager initialized with cached_dict.
  auto manager = std::make_unique<ProxyProvisioningDomainManager>(
      base::Value(ProvisioningDomainConfigToDict(CreateTestPolicyConfig())),
      &cached_dict, auth_service.get(), std::move(url_loader_factory_callback));

  // Active routes should be restored immediately from cache.
  const auto& restored_config = manager->fetched_config();
  EXPECT_EQ(2u, restored_config.proxy_endpoints.size());
  EXPECT_EQ(3u, restored_config.routing_rules.size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kRefreshNeeded,
            manager->state());
  EXPECT_TRUE(manager->is_refresh_in_progress());

  EXPECT_TRUE(restored_config.proxy_endpoints.contains("proxy1"));
  EXPECT_TRUE(restored_config.proxy_endpoints.contains("proxy2"));
  const auto& p1 = restored_config.proxy_endpoints.at("proxy1");
  ASSERT_TRUE(p1.auth.has_value());
  EXPECT_EQ(AuthType::kProfileBearerToken, p1.auth->type);
  EXPECT_EQ(2u, p1.extra_headers.size());
  EXPECT_EQ(std::vector<std::string>{"DIRECT"},
            restored_config.routing_rules[1].proxies);
}

TEST_F(ProxyProvisioningDomainManagerTest, HandlesMalformedPolicyDict) {
  auto auth_service = CreateAuthService();

  // Create a dummy cached_dict.
  auto dummy_manager =
      CreateManager(CreateTestPolicyConfig(), auth_service.get());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, kTestPvdJson));
  base::DictValue cached_dict = dummy_manager->ToDict();

  // Pass malformed policy alongside a non-null cached_config_dict.
  base::DictValue malformed_policy;
  malformed_policy.Set("invalid_key", "invalid_value");

  auto url_loader_factory_callback = base::BindRepeating(
      [](network::TestURLLoaderFactory* test_url_loader_factory)
          -> scoped_refptr<network::SharedURLLoaderFactory> {
        return test_url_loader_factory->GetSafeWeakWrapper();
      },
      &test_url_loader_factory_);

  auto manager = std::make_unique<ProxyProvisioningDomainManager>(
      base::Value(std::move(malformed_policy)), &cached_dict,
      auth_service.get(), std::move(url_loader_factory_callback));

  // Policy parsing failure should return early as FailedPermanent and NOT set
  // fetched config from cached_dict.
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedPermanent,
            manager->state());
  ASSERT_TRUE(manager->last_failure().has_value());
  EXPECT_TRUE(manager->last_failure()->invalid_policy);
  EXPECT_FALSE(manager->is_refresh_in_progress());
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
  EXPECT_EQ(0u, manager->fetched_config().proxy_endpoints.size());
  EXPECT_EQ(0u, manager->fetched_config().routing_rules.size());

  base::DictValue dict_info = manager->ToDict();
  EXPECT_EQ("FailedPermanent",
            dict_info.FindStrByDottedPath("fetched_config.state"));
  EXPECT_EQ("InvalidPolicy",
            dict_info.FindStrByDottedPath("last_failure.failure_reason"));
}

TEST_F(ProxyProvisioningDomainManagerTest, HandlesNonDictPolicyValue) {
  auto auth_service = CreateAuthService();
  base::Value non_dict_policy("not_a_dictionary");

  auto url_loader_factory_callback = base::BindRepeating(
      [](network::TestURLLoaderFactory* test_url_loader_factory)
          -> scoped_refptr<network::SharedURLLoaderFactory> {
        return test_url_loader_factory->GetSafeWeakWrapper();
      },
      &test_url_loader_factory_);

  auto manager = std::make_unique<ProxyProvisioningDomainManager>(
      non_dict_policy, /*cached_config_dict=*/nullptr, auth_service.get(),
      std::move(url_loader_factory_callback));

  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedPermanent,
            manager->state());
  ASSERT_TRUE(manager->last_failure().has_value());
  EXPECT_TRUE(manager->last_failure()->invalid_policy);
  EXPECT_FALSE(manager->is_refresh_in_progress());
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());

  base::DictValue dict_info = manager->ToDict();
  EXPECT_EQ("FailedPermanent",
            dict_info.FindStrByDottedPath("fetched_config.state"));
  EXPECT_EQ("InvalidPolicy",
            dict_info.FindStrByDottedPath("last_failure.failure_reason"));
}

TEST_F(ProxyProvisioningDomainManagerTest,
       ForceRefreshRecoversFromBlockedFetchError) {
  auto auth_service = CreateAuthService();
  MockDomainObserver observer;

  // Create a manager with auth config requiring primary account. Since no
  // account is signed in, initial fetch enters blocked transient error state.
  auto manager = CreateManager(CreateTestPolicyConfigWithAuthAndHeaders(),
                               auth_service.get());
  manager->AddObserver(&observer);

  ExpectStateTransitions(
      observer, manager.get(),
      {ProvisioningDomainProxyConfig::State::kFetching,
       ProvisioningDomainProxyConfig::State::kFailedBlocked});
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return manager->state() ==
           ProvisioningDomainProxyConfig::State::kFailedBlocked;
  }));

  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedBlocked,
            manager->state());
  ASSERT_TRUE(manager->last_failure().has_value());
  ASSERT_TRUE(manager->last_failure()->fetch_error.has_value());
  EXPECT_EQ(ProvisioningDomainFetchResultStatus::kTokenFetchError,
            manager->last_failure()->fetch_error->status);
  EXPECT_EQ(TokenFetchError::kNoPrimaryAccount,
            manager->last_failure()->fetch_error->token_fetch_error);

  // Now make primary account available and force refresh.
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "user@managed.com", signin::ConsentLevel::kSignin);
  identity_test_env_.SimulateSuccessfulFetchOfAccountInfo(
      account_info.GetAccountId(), account_info.GetEmail(),
      account_info.GetGaiaId(), "managed.com", "Full Name", "Given Name",
      "en-US", "picture_url");

  ExpectStateTransitionTo(observer, manager.get(),
                          ProvisioningDomainProxyConfig::State::kValid);

  manager->ForceRefresh();

  // Simulate token fetch success and PvD network response.
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "test_token", base::Time::Max());

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, kTestPvdJson));

  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid, manager->state());
  EXPECT_FALSE(manager->last_failure().has_value());
}

TEST_F(ProxyProvisioningDomainManagerTest,
       ForceRefreshDoesNotRetryMalformedPolicy) {
  base::HistogramTester histogram_tester;
  auto auth_service = CreateAuthService();
  base::DictValue malformed_policy;
  malformed_policy.Set("invalid_field", 123);

  auto url_loader_factory_callback = base::BindRepeating(
      [](network::TestURLLoaderFactory* test_url_loader_factory)
          -> scoped_refptr<network::SharedURLLoaderFactory> {
        return test_url_loader_factory->GetSafeWeakWrapper();
      },
      &test_url_loader_factory_);

  auto manager = std::make_unique<ProxyProvisioningDomainManager>(
      base::Value(std::move(malformed_policy)), /*cached_config_dict=*/nullptr,
      auth_service.get(), std::move(url_loader_factory_callback));

  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedPermanent,
            manager->state());

  // ForceRefresh should do nothing for malformed policies.
  manager->ForceRefresh();
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedPermanent,
            manager->state());
  EXPECT_FALSE(manager->is_refresh_in_progress());
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
  histogram_tester.ExpectTotalCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger", 0);
}

TEST_F(ProxyProvisioningDomainManagerTest,
       ForceRefreshRecoversFromHttp4xxErrors) {
  auto auth_service = CreateAuthService();
  MockDomainObserver observer;

  auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());
  manager->AddObserver(&observer);

  // Initial fetch fails with HTTP 404 Not Found -> kFailedBlocked (no timer).
  ExpectStateTransitionTo(observer, manager.get(),
                          ProvisioningDomainProxyConfig::State::kFailedBlocked);
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, "", net::HTTP_NOT_FOUND);
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedBlocked,
            manager->state());
  EXPECT_FALSE(manager->IsExpirationTimerRunningForTesting());

  // ForceRefresh retries and transitions to kFailedTransient on HTTP 403
  // Forbidden (which schedules a backoff timer).
  ExpectStateTransitionTo(
      observer, manager.get(),
      ProvisioningDomainProxyConfig::State::kFailedTransient);
  manager->ForceRefresh();
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, "", net::HTTP_FORBIDDEN);
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedTransient,
            manager->state());
  EXPECT_TRUE(manager->IsExpirationTimerRunningForTesting());

  // Another ForceRefresh recovers when the server responds with valid PvD JSON.
  ExpectStateTransitionTo(observer, manager.get(),
                          ProvisioningDomainProxyConfig::State::kValid);
  manager->ForceRefresh();
  EXPECT_TRUE(manager->is_refresh_in_progress());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, kTestPvdJson));

  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid, manager->state());
  EXPECT_EQ(2u, manager->fetched_config().proxy_endpoints.size());
  EXPECT_EQ(3u, manager->fetched_config().routing_rules.size());

  manager->RemoveObserver(&observer);
}

TEST_F(ProxyProvisioningDomainManagerTest,
       SchedulesProactiveRefreshTimerOnSuccess) {
  base::HistogramTester histogram_tester;
  auto auth_service = CreateAuthService();
  MockDomainObserver observer;

  auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());
  manager->AddObserver(&observer);

  ExpectStateTransitionTo(observer, manager.get(),
                          ProvisioningDomainProxyConfig::State::kValid);

  // Initial fetch starts.
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, kTestPvdJson));

  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid, manager->state());
  EXPECT_TRUE(manager->IsExpirationTimerRunningForTesting());
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ProvisioningDomain.RefreshTrigger",
      ProvisioningDomainRefreshTrigger::kInitialOrPolicy, 1);

  // Verify delay is greater than 0 and close to 80% TTL.
  base::TimeDelta delay = manager->GetCurrentExpirationDelayForTesting();
  EXPECT_GE(delay, kMinRefreshDelay);

  // Fast forward by the delay to trigger proactive refresh.
  ExpectStateTransitionTo(observer, manager.get(),
                          ProvisioningDomainProxyConfig::State::kValid);

  task_environment_.FastForwardBy(delay);

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, kTestPvdJson));
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid, manager->state());
  EXPECT_TRUE(manager->IsExpirationTimerRunningForTesting());
  histogram_tester.ExpectBucketCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger",
      ProvisioningDomainRefreshTrigger::kProactiveExpiry, 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger", 2);
}

TEST_F(ProxyProvisioningDomainManagerTest,
       ForceRefreshCancelsAndReschedulesTimer) {
  base::HistogramTester histogram_tester;
  auto auth_service = CreateAuthService();
  MockDomainObserver observer;

  auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());
  manager->AddObserver(&observer);

  ExpectStateTransitionTo(observer, manager.get(),
                          ProvisioningDomainProxyConfig::State::kValid);

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, kTestPvdJson));

  EXPECT_TRUE(manager->IsExpirationTimerRunningForTesting());

  // ForceRefresh cancels timer and initiates immediate refresh.
  ExpectStateTransitionTo(observer, manager.get(),
                          ProvisioningDomainProxyConfig::State::kValid);
  manager->ForceRefresh();

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, kTestPvdJson));

  EXPECT_TRUE(manager->IsExpirationTimerRunningForTesting());
  histogram_tester.ExpectBucketCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger",
      ProvisioningDomainRefreshTrigger::kInitialOrPolicy, 1);
  histogram_tester.ExpectBucketCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger",
      ProvisioningDomainRefreshTrigger::kManual, 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger", 2);
}

TEST_F(ProxyProvisioningDomainManagerTest,
       TransientRetryExponentialBackoffAndBlockedTransition) {
  base::HistogramTester histogram_tester;
  auto auth_service = CreateAuthService();

  auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, kTestPvdJson));
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid, manager->state());
  EXPECT_EQ(2u, manager->fetched_config().proxy_endpoints.size());
  EXPECT_EQ(3u, manager->fetched_config().routing_rules.size());

  // Proactive refresh fires at 80% TTL.
  task_environment_.FastForwardBy(
      manager->GetCurrentExpirationDelayForTesting());

  // 1st transient failure -> 15s retry scheduled.
  SimulateHttpError(500);
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedTransient,
            manager->state());
  EXPECT_TRUE(manager->IsExpirationTimerRunningForTesting());
  EXPECT_EQ(base::Seconds(15), manager->GetCurrentExpirationDelayForTesting());

  // 2nd (1m), 3rd (4m), and 4th (16m cap) retries with exponential backoff.
  FastForwardAndFailTransient(manager.get(), base::Minutes(1));
  FastForwardAndFailTransient(manager.get(), base::Minutes(4));
  FastForwardAndFailTransient(manager.get(), base::Minutes(16));

  // 5th failure exceeds kMaxTransientRetries (5) -> transitions to
  // kFailedBlocked.
  task_environment_.FastForwardBy(
      manager->GetCurrentExpirationDelayForTesting());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFetching, manager->state());
  EXPECT_TRUE(manager->last_failure().has_value());
  SimulateHttpError(500);
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedBlocked,
            manager->state());
  EXPECT_FALSE(manager->IsExpirationTimerRunningForTesting());
  // Active routes are preserved for maximal availability.
  EXPECT_EQ(2u, manager->fetched_config().proxy_endpoints.size());
  EXPECT_EQ(3u, manager->fetched_config().routing_rules.size());
  histogram_tester.ExpectBucketCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger",
      ProvisioningDomainRefreshTrigger::kInitialOrPolicy, 1);
  histogram_tester.ExpectBucketCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger",
      ProvisioningDomainRefreshTrigger::kProactiveExpiry, 1);
  histogram_tester.ExpectBucketCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger",
      ProvisioningDomainRefreshTrigger::kTransientRetry, 4);
  histogram_tester.ExpectTotalCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger", 6);
}

TEST_F(ProxyProvisioningDomainManagerTest,
       TransientFailureOnExpiredConfigPreservesRoutesAndRetries) {
  auto auth_service = CreateAuthService();

  // Create response with an expiration timestamp just past `kMinRefreshDelay`
  // (60s) so proactive refresh fires before expiration and advancing a few
  // seconds crosses expiration without hitting `GetPvdFetchTimeout()`.
  base::Time expires = base::Time::Now() + base::Seconds(62);
  std::string pvd_json = base::StringPrintf(
      R"({
    "identifier": "api.example.com",
    "expires": "%s",
    "proxies": [
      {
        "identifier": "proxy1",
        "protocol": "https-connect",
        "proxy": "proxy1.example.com:443"
      }
    ],
    "proxy-match": [
      {
        "proxies": ["proxy1"],
        "domains": ["*.secure.com"]
      }
    ]
  })",
      net::HttpUtil::TimeFormatHTTP(expires).c_str());

  auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, pvd_json));
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid, manager->state());
  EXPECT_GT(manager->fetched_config().proxy_endpoints.size(), 0u);

  base::TimeDelta delay = manager->GetCurrentExpirationDelayForTesting();
  EXPECT_EQ(kMinRefreshDelay, delay);
  task_environment_.FastForwardBy(delay);

  // A proactive refresh is now in flight.
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());

  // Advance virtual clock past expiration before server responds, staying below
  // `GetPvdFetchTimeout()`.
  task_environment_.AdvanceClock(base::Seconds(5));
  ASSERT_GT(base::Time::Now(), manager->fetched_config().expires);

  SimulateHttpError(500);

  // Expired configs remain in effect and active routes are preserved in memory
  // while retries are ongoing.
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedTransient,
            manager->state());
  EXPECT_TRUE(manager->IsExpirationTimerRunningForTesting());
  EXPECT_EQ(1u, manager->fetched_config().proxy_endpoints.size());
  EXPECT_EQ(1u, manager->fetched_config().routing_rules.size());
}

TEST_F(ProxyProvisioningDomainManagerTest, EmitsPolicyLogsForErrors) {
  auto auth_service = CreateAuthService();

  // 1. Invalid policy entry logs an ERROR.
  {
    base::DictValue malformed_policy;
    malformed_policy.Set("invalid_key", "invalid_value");
    auto url_loader_factory_callback = base::BindRepeating(
        [](network::TestURLLoaderFactory* test_url_loader_factory)
            -> scoped_refptr<network::SharedURLLoaderFactory> {
          return test_url_loader_factory->GetSafeWeakWrapper();
        },
        &test_url_loader_factory_);
    auto manager = std::make_unique<ProxyProvisioningDomainManager>(
        base::Value(std::move(malformed_policy)),
        /*cached_config_dict=*/nullptr, auth_service.get(),
        std::move(url_loader_factory_callback));
  }

  // 2. Token fetch error without primary account logs an ERROR with
  // TokenFetchError(no_primary_account) and FailedBlocked state.
  {
    auto manager = CreateManager(CreateTestPolicyConfigWithAuthAndHeaders(),
                                 auth_service.get());
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return manager->state() ==
             ProvisioningDomainProxyConfig::State::kFailedBlocked;
    }));
  }

  // 3. Transient HTTP 500 error logs a WARNING, and blocked JSON parse error
  // logs an ERROR.
  {
    auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());
    SimulateHttpError(500);
    EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedTransient,
              manager->state());

    manager->ForceRefresh();
    ASSERT_EQ(1, test_url_loader_factory_.NumPending());
    test_url_loader_factory_.SimulateResponseForPendingRequest(
        kTestUrl, "{ not valid json }", net::HTTP_OK);
    EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedBlocked,
              manager->state());
  }

  base::ListValue logs = GetPolicyLogs();
  std::vector<std::string> messages;
  for (const auto& entry : logs) {
    ASSERT_TRUE(entry.is_dict());
    EXPECT_EQ("Enterprise Proxy", entry.GetDict().FindStr("logSource"));
    messages.emplace_back(*entry.GetDict().FindStr("message"));
  }

  EXPECT_THAT(
      messages,
      testing::IsSupersetOf({
          testing::HasSubstr(
              "Invalid ProxyProvisioningDomains policy entry. Transitioning to "
              "FailedPermanent."),
          testing::HasSubstr(
              "Failed to fetch configuration for PvD 'api.example.com': "
              "TokenFetchError (no_primary_account). Transitioning to "
              "FailedBlocked."),
          testing::HasSubstr(
              "Transient failure fetching configuration for PvD "
              "'api.example.com' (attempt 1/5): HttpError (net_error: "
              "ERR_FAILED). Transitioning to FailedTransient."),
          testing::HasSubstr(
              "Failed to fetch configuration for PvD 'api.example.com': "
              "ParseError. Transitioning to FailedBlocked."),
      }));
}

TEST_F(ProxyProvisioningDomainManagerTest,
       HttpFetchTimeoutTransitionsToFailedTransientAndRetries) {
  auto auth_service = CreateAuthService();
  auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());

  WaitForFetchingState(manager.get());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());

  task_environment_.FastForwardBy(GetPvdFetchTimeout());

  ExpectFailedTransientWithInitialRetry(
      *manager, ProvisioningDomainFetchResultStatus::kHttpError);
  EXPECT_EQ(net::ERR_TIMED_OUT,
            manager->last_failure()->fetch_error->net_error);
}

TEST_F(ProxyProvisioningDomainManagerTest,
       AccountManagedStatusTimeoutTransitionsToFailedTransientAndRetries) {
  identity_test_env_.MakePrimaryAccountAvailable("user@custom-domain.com",
                                                 signin::ConsentLevel::kSignin);
  auto auth_service = CreateAuthService();
  auto manager = CreateManager(CreateTestPolicyConfigWithAuthAndHeaders(),
                               auth_service.get());

  WaitForFetchingState(manager.get());
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());

  task_environment_.FastForwardBy(GetAccountManagedStatusTimeout());

  ExpectFailedTransientWithInitialRetry(
      *manager, ProvisioningDomainFetchResultStatus::kTokenFetchError);
  EXPECT_EQ(TokenFetchError::kTransientError,
            manager->last_failure()->fetch_error->token_fetch_error);
}

TEST_F(ProxyProvisioningDomainManagerTest,
       AccessTokenFetchTimeoutTransitionsToFailedTransientAndRetries) {
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "user@managed.com", signin::ConsentLevel::kSignin);
  identity_test_env_.SimulateSuccessfulFetchOfAccountInfo(
      account_info.GetAccountId(), account_info.GetEmail(),
      account_info.GetGaiaId(), "managed.com", "Full Name", "Given Name",
      "en-US", "picture_url");
  auto auth_service = CreateAuthService();
  auto manager = CreateManager(CreateTestPolicyConfigWithAuthAndHeaders(),
                               auth_service.get());

  WaitForFetchingState(manager.get());
  ASSERT_TRUE(identity_test_env_.IsAccessTokenRequestPending());
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());

  task_environment_.FastForwardBy(GetAccessTokenFetchTimeout());

  ExpectFailedTransientWithInitialRetry(
      *manager, ProvisioningDomainFetchResultStatus::kTokenFetchError);
  EXPECT_EQ(TokenFetchError::kTimeout,
            manager->last_failure()->fetch_error->token_fetch_error);
  EXPECT_FALSE(identity_test_env_.IsAccessTokenRequestPending());
}

TEST_F(ProxyProvisioningDomainManagerTest,
       RestoredCachedRoutesClearedOnNoPrimaryAccountAndUnmanagedUser) {
  auto auth_service = CreateAuthService();

  // Build a valid cached config dictionary with active proxy endpoints/routes.
  auto seed_manager =
      CreateManager(CreateTestPolicyConfig(), auth_service.get());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, kTestPvdJson));
  base::DictValue cached_dict = seed_manager->ToDict();

  auto expect_cached_eviction = [&](TokenFetchError expected_error) {
    auto manager = CreateManager(CreateTestPolicyConfigWithAuthAndHeaders(),
                                 auth_service.get(), &cached_dict);
    EXPECT_EQ(3u, manager->fetched_config().routing_rules.size());
    EXPECT_FALSE(manager->ShouldEvictCachedConfig());
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return manager->state() ==
             ProvisioningDomainProxyConfig::State::kFailedBlocked;
    }));
    ExpectRoutesEvicted(manager.get(), expected_error);
  };

  // 1. Signed-out startup (`kNoPrimaryAccount`) clears restored cached routes.
  expect_cached_eviction(TokenFetchError::kNoPrimaryAccount);

  // 2. Unmanaged consumer account (`kUnmanagedUser`) clears cached routes.
  SetUpPrimaryAccount("user@gmail.com", /*hosted_domain=*/"");
  expect_cached_eviction(TokenFetchError::kUnmanagedUser);

  // 3. Permanent fetch failure (`kFailedPermanent`) clears restored cached
  // routes and requests cache eviction.
  auto permanent_failure_manager =
      CreateManager(CreateTestPolicyConfig(), auth_service.get(), &cached_dict);
  EXPECT_EQ(3u,
            permanent_failure_manager->fetched_config().routing_rules.size());
  EXPECT_FALSE(permanent_failure_manager->ShouldEvictCachedConfig());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      GURL(kTestUrl), network::URLLoaderCompletionStatus(net::ERR_INVALID_URL),
      network::mojom::URLResponseHead::New(), ""));
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedPermanent,
            permanent_failure_manager->state());
  EXPECT_TRUE(
      permanent_failure_manager->fetched_config().proxy_endpoints.empty());
  EXPECT_TRUE(
      permanent_failure_manager->fetched_config().routing_rules.empty());
  EXPECT_TRUE(permanent_failure_manager->ShouldEvictCachedConfig());
}

TEST_F(ProxyProvisioningDomainManagerTest,
       RoutesPreservedOnInvalidCredentialsAndEvictedOnSignOut) {
  SetUpPrimaryAccount();
  auto auth_service = CreateAuthService();
  auto manager = CreateManager(CreateTestPolicyConfigWithAuthAndHeaders(),
                               auth_service.get());
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "test_token", base::Time::Max());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, kTestPvdJson));
  ASSERT_EQ(ProvisioningDomainProxyConfig::State::kValid, manager->state());
  EXPECT_EQ(2u, manager->fetched_config().proxy_endpoints.size());
  EXPECT_EQ(3u, manager->fetched_config().routing_rules.size());
  EXPECT_FALSE(manager->ShouldEvictCachedConfig());

  // 1. Credential-refresh failure (`kInvalidCredentials`) preserves active
  // routes and does not request cache eviction.
  manager->ForceRefresh();
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedBlocked,
            manager->state());
  ASSERT_TRUE(manager->last_failure().has_value());
  ASSERT_TRUE(manager->last_failure()->fetch_error.has_value());
  EXPECT_EQ(TokenFetchError::kInvalidCredentials,
            manager->last_failure()->fetch_error->token_fetch_error);
  EXPECT_EQ(2u, manager->fetched_config().proxy_endpoints.size());
  EXPECT_EQ(3u, manager->fetched_config().routing_rules.size());
  EXPECT_FALSE(manager->ShouldEvictCachedConfig());

#if !BUILDFLAG(IS_CHROMEOS)
  // 2. Sign-out (`kNoPrimaryAccount`) clears active routes, marks the cache
  // entry for eviction, and serializes empty proxies/matches.
  identity_test_env_.ClearPrimaryAccount();
  manager->ForceRefresh(ProvisioningDomainRefreshTrigger::kAccountChange);
  ExpectRoutesEvicted(manager.get(), TokenFetchError::kNoPrimaryAccount);

  base::DictValue dict_info = manager->ToDict();
  const base::ListValue* proxies =
      dict_info.FindListByDottedPath("fetched_config.proxies");
  ASSERT_NE(nullptr, proxies);
  EXPECT_TRUE(proxies->empty());
  const base::ListValue* matches =
      dict_info.FindListByDottedPath("fetched_config.proxy-match");
  ASSERT_NE(nullptr, matches);
  EXPECT_TRUE(matches->empty());
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

TEST_F(ProxyProvisioningDomainManagerTest,
       EmptyPvdResponseOmittingProxyMatchClearsStaleRoutes) {
  auto auth_service = CreateAuthService();
  auto manager = CreateManager(CreateTestPolicyConfig(), auth_service.get());

  // Initial fetch populates routes.
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, kTestPvdJson));
  ASSERT_EQ(ProvisioningDomainProxyConfig::State::kValid, manager->state());
  ASSERT_EQ(3u, manager->fetched_config().routing_rules.size());

  // Follow-up refresh returns HTTP 200 omitting "proxy-match" (e.g. after all
  // applications are removed from a Secure Gateway). The manager must stay
  // kValid, clear the previously active routes, and keep proactive refresh
  // scheduling active.
  const base::Time expires = base::Time::Now() + base::Days(1);
  const std::string empty_pvd_json = base::StringPrintf(
      R"({
    "identifier": "domain1.example.com",
    "expires": "%s",
    "proxies": [
      {
        "protocol": "https-connect",
        "proxy": "proxy1.example.com:443",
        "identifier": "proxy1"
      }
    ]
  })",
      net::HttpUtil::TimeFormatHTTP(expires).c_str());
  manager->ForceRefresh();
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, empty_pvd_json));

  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid, manager->state());
  EXPECT_FALSE(manager->last_failure().has_value());
  EXPECT_EQ(1u, manager->fetched_config().proxy_endpoints.size());
  EXPECT_TRUE(manager->fetched_config().routing_rules.empty());
  EXPECT_TRUE(manager->IsExpirationTimerRunningForTesting());

  // Advancing past the expiration delay triggers a proactive refresh, allowing
  // newly added routes to be picked up again.
  const base::TimeDelta delay = manager->GetCurrentExpirationDelayForTesting();
  EXPECT_GT(delay, kMinRefreshDelay);
  task_environment_.FastForwardBy(delay);
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kTestUrl, kTestPvdJson));
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid, manager->state());
  EXPECT_EQ(3u, manager->fetched_config().routing_rules.size());
}

}  // namespace
}  // namespace enterprise_net
