// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/enterprise_proxy_service.h"

#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/enterprise/browser/identifiers/profile_id_service.h"
#include "components/enterprise/net/core/auth_scope_metadata.h"
#include "components/enterprise/net/core/enterprise_network_auth_service.h"
#include "components/enterprise/net/core/features.h"
#include "components/enterprise/net/core/mock_enterprise_network_auth_service.h"
#include "components/enterprise/net/core/prefs.h"
#include "components/enterprise/net/core/scoped_extra_allowed_domains_for_testing.h"
#include "components/enterprise/net/core/utils.h"
#include "components/language/core/browser/pref_names.h"
#include "components/policy/core/common/policy_logger.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/prefs/testing_pref_service.h"
#include "components/proxy_config/dynamic_routing_overlay_provider.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/version_info/channel.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_constants.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/mock_network_change_notifier.h"
#include "net/base/proxy_chain.h"
#include "net/base/proxy_server.h"
#include "net/base/proxy_string_util.h"
#include "net/log/net_log.h"
#include "net/log/net_log_entry.h"
#include "net/log/test_net_log.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/origin.h"

namespace enterprise_net {

namespace {

net::ProxyChain MakeHttpsProxyChain(const std::string& host_and_port) {
  return net::ProxyChain(net::ProxyUriToProxyServer(
      host_and_port, net::ProxyServer::SCHEME_HTTPS));
}

class MockObserver : public EnterpriseProxyService::Observer {
 public:
  MockObserver() = default;
  ~MockObserver() override = default;

  MOCK_METHOD(void, OnDynamicProxyConfigsStatusChanged, (), (override));
};

class MockDynamicRoutingOverlayObserver
    : public proxy_config::DynamicRoutingOverlayProvider::Observer {
 public:
  explicit MockDynamicRoutingOverlayObserver(
      proxy_config::DynamicRoutingOverlayProvider* provider) {
    observation_.Observe(provider);
  }
  ~MockDynamicRoutingOverlayObserver() override = default;

  bool IsObserving() const { return observation_.IsObserving(); }
  int destroyed_count() const { return destroyed_count_; }

  // proxy_config::DynamicRoutingOverlayProvider::Observer:
  MOCK_METHOD(void, OnDynamicRoutingOverlayChanged, (), (override));
  void OnDynamicRoutingOverlayProviderDestroyed() override {
    ++destroyed_count_;
    observation_.Reset();
  }

 private:
  int destroyed_count_ = 0;
  base::ScopedObservation<proxy_config::DynamicRoutingOverlayProvider,
                          proxy_config::DynamicRoutingOverlayProvider::Observer>
      observation_{this};
};

constexpr char kTestDomain1[] = "domain1.example.com";
constexpr char kTestDomain2[] = "domain2.example.com";
constexpr char kTestFailDomain[] = "fail.example.com";
constexpr char kProxy1Origin[] = "https://proxy1.example.com:443";
constexpr char kProxy1UpdatedOrigin[] =
    "https://proxy1-updated.example.com:443";
constexpr char kProxy2Origin[] = "https://proxy2.example.com:443";

// A user agent with characters that must be escaped in the Basic auth username.
constexpr char kUserAgent[] = "Mozilla/5.0 (iPhone; CPU) CriOS/1.0";

const char kValidPvdJson1[] = R"({
  "identifier": "domain1.example.com",
  "expires": "Wed, 21 Oct 2026 07:28:00 GMT",
  "proxies": [
    {
      "protocol": "https-connect",
      "identity": "proxy1",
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
    }
  ],
  "proxy-match": [
    {
      "proxies": ["proxy1"],
      "domains": ["*.example.com"],
      "subnets": ["192.168.1.0/24"],
      "ports": [443]
    }
  ]
})";

// An extra version of above response to test updating config works.
const char kValidPvdJson1Updated[] = R"({
  "identifier": "domain1.example.com",
  "proxies": [
    {
      "protocol": "https-connect",
      "identity": "proxy1_updated",
      "proxy": "https://proxy1-updated.example.com:443"
    }
  ],
  "proxy-match": [
    {
      "proxies": ["proxy1_updated"],
      "domains": ["*.example.com"]
    }
  ]
})";

#if !BUILDFLAG(IS_CHROMEOS)
// Authenticated variant of `kValidPvdJson1Updated` for account-change flush
// tests that verify authenticated endpoints are flushed while unauthenticated
// endpoints are skipped.
constexpr char kValidPvdJson1UpdatedWithAuth[] = R"({
  "identifier": "domain1.example.com",
  "proxies": [
    {
      "protocol": "https-connect",
      "identity": "proxy1_updated",
      "proxy": "https://proxy1-updated.example.com:443",
      "google_chrome": {
        "auth": {
          "type": "profile_bearer_token",
          "scope": "cloud_secure_gateway"
        }
      }
    }
  ],
  "proxy-match": [
    {
      "proxies": ["proxy1_updated"],
      "domains": ["*.example.com"]
    }
  ]
})";
#endif  // !BUILDFLAG(IS_CHROMEOS)

const char kValidPvdJson2[] = R"({
  "identifier": "domain2.example.com",
  "proxies": [
    {
      "protocol": "https-connect",
      "identity": "proxy2",
      "proxy": "proxy2.example.com:443"
    }
  ],
  "proxy-match": [
    {
      "proxies": ["proxy2"],
      "domains": ["*.domain2.com"]
    }
  ]
})";

base::DictValue CreateDomainPolicyEntry(
    const std::string& pvd_id,
    const std::string& auth_type = "none",
    const std::string& auth_scope = "",
    base::ListValue extra_headers = base::ListValue()) {
  base::DictValue entry;
  entry.Set("pvd_id", pvd_id);
  base::DictValue auth;
  auth.Set("type", auth_type);
  if (!auth_scope.empty()) {
    auth.Set("scope", auth_scope);
  }
  entry.Set("auth_config", std::move(auth));
  if (!extra_headers.empty()) {
    entry.Set("extra_headers", std::move(extra_headers));
  }
  return entry;
}

base::DictValue CreateDomainPolicyEntry(const std::string& pvd_id,
                                        bool use_oauth) {
  return CreateDomainPolicyEntry(pvd_id,
                                 use_oauth ? "profile_bearer_token" : "none",
                                 use_oauth ? "cloud_secure_gateway" : "");
}

class EnterpriseProxyServiceTest : public testing::Test {
 protected:
  explicit EnterpriseProxyServiceTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT)
      : task_environment_(time_source) {
    RegisterProfilePrefs(pref_service_.registry());
  }

  void SetUp() override {
    policy::PolicyLogger::GetInstance()->ResetLoggerForTesting();
    scoped_allowed_domains_ =
        std::make_unique<ScopedExtraAllowedDomainsForTesting>(
            std::vector<std::string>{"example.com"});
    // On ChromeOS, IdentityTestEnvironment loads initial refresh tokens
    // asynchronously; finish startup before observing account state changes.
    identity_test_env_.WaitForRefreshTokensLoaded();
    auth_service_ = std::make_unique<EnterpriseNetworkAuthService>(
        identity_test_env_.identity_manager(), &pref_service_,
        &profile_id_service_, version_info::Channel::UNKNOWN,
        base::NullCallback(), is_isolated_mode_);
  }

  void TearDown() override {
    service_.reset();
    auth_service_.reset();
    scoped_allowed_domains_.reset();
    policy::PolicyLogger::GetInstance()->ResetLoggerForTesting();
  }

  base::ListValue GetPolicyLogs() {
    base::test::TestFuture<base::ListValue> future;
    policy::PolicyLogger::GetInstance()->GetAsList(future.GetCallback());
    return future.Take();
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

  void CreateService(net::NetLog* net_log = nullptr) {
    if (!net_log) {
      net_log = net::NetLog::Get();
    }
    auto callback = base::BindRepeating(
        [](network::TestURLLoaderFactory* factory)
            -> scoped_refptr<network::SharedURLLoaderFactory> {
          return factory->GetSafeWeakWrapper();
        },
        base::Unretained(&test_url_loader_factory_));
    auto flush_callback = base::BindRepeating(
        [](EnterpriseProxyServiceTest* test,
           const std::vector<url::Origin>& origins,
           base::OnceClosure done_callback) {
          test->flushed_proxy_origin_batches_.push_back(origins);
          if (test->defer_flush_completion_) {
            test->pending_flush_callbacks_.push_back(std::move(done_callback));
          } else if (done_callback) {
            std::move(done_callback).Run();
          }
        },
        base::Unretained(this));
    service_ = std::make_unique<EnterpriseProxyService>(
        &pref_service_, auth_service_.get(), std::move(callback), net_log,
        user_agent_, std::move(flush_callback));
  }

  void SetPolicyDomains(const std::vector<std::string>& domain_ids,
                        bool use_oauth = false) {
    base::ListValue policy_domains;
    for (const auto& domain_id : domain_ids) {
      policy_domains.Append(CreateDomainPolicyEntry(domain_id, use_oauth));
    }
    pref_service_.SetList(kProxyProvisioningDomains, std::move(policy_domains));
  }

  using AuthChallengeFuture =
      base::test::TestFuture<EnterpriseProxyService::CredentialFetchOutcome,
                             const std::optional<net::AuthCredentials>&,
                             const net::NetLogWithSource&>;

  net::AuthChallengeInfo CreateProxyAuthChallengeInfo(
      std::string_view host = "proxy1.example.com",
      uint16_t port = 443,
      std::string_view realm = "",
      std::string_view scheme = "https") {
    net::AuthChallengeInfo auth_info;
    auth_info.is_proxy = true;
    auth_info.challenger =
        url::SchemeHostPort(std::string(scheme), std::string(host), port);
    if (!realm.empty()) {
      auth_info.realm = std::string(realm);
    }
    return auth_info;
  }

  EnterpriseProxyService::ProxyAuthChallengeMatch Classify(
      const net::AuthChallengeInfo& auth_info,
      const GURL& destination_url,
      bool first_auth_attempt = true) {
    return service_->ClassifyProxyAuthChallenge(auth_info, destination_url,
                                                nullptr, first_auth_attempt);
  }

  void SimulatePvdResponse(std::string_view domain, std::string_view pvd_json) {
    ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
        "https://" + std::string(domain) + "/.well-known/pvd",
        std::string(pvd_json)));
  }

  void SimulatePvdResponsesAndWait(
      std::initializer_list<std::pair<std::string_view, std::string_view>>
          domain_responses) {
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return service_->IsRefreshInProgress(); }));
    for (const auto& [domain, json] : domain_responses) {
      SimulatePvdResponse(domain, json);
    }
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !service_->IsRefreshInProgress(); }));
  }

  void SeedCachedConfigForDomain(const std::string& domain_id,
                                 const std::string& pvd_json,
                                 bool use_oauth = true) {
    std::optional<ProvisioningDomainConfig> parsed_policy =
        ParseProxyProvisioningDomainPolicy(
            CreateDomainPolicyEntry(domain_id, use_oauth));
    ASSERT_TRUE(parsed_policy.has_value());
    const std::string policy_hash = ComputePolicyHash(*parsed_policy);
    ASSERT_FALSE(policy_hash.empty());

    std::optional<ProvisioningDomainProxyConfig> parsed_config =
        ParseProvisioningDomainConfig(pvd_json);
    ASSERT_TRUE(parsed_config.has_value());

    base::DictValue cached_domain_dict;
    cached_domain_dict.Set("policy_hash", policy_hash);
    cached_domain_dict.Set("policy",
                           ProvisioningDomainConfigToDict(*parsed_policy));
    cached_domain_dict.Set("fetched_config",
                           ProvisioningDomainProxyConfigToDict(*parsed_config));
    ScopedDictPrefUpdate update(&pref_service_,
                                kProvisioningDomainProxyConfigs);
    update->Set(policy_hash, std::move(cached_domain_dict));
  }

  void ExpectSingleFlushAndClear(
      std::initializer_list<std::string_view> expected_urls) {
    std::vector<url::Origin> expected_origins;
    for (std::string_view url : expected_urls) {
      expected_origins.push_back(url::Origin::Create(GURL(url)));
    }
    ASSERT_EQ(1u, flushed_proxy_origin_batches_.size());
    EXPECT_THAT(flushed_proxy_origin_batches_[0],
                testing::UnorderedElementsAreArray(expected_origins));
    flushed_proxy_origin_batches_.clear();
  }

  void ExpectDeferredFlushInProgress(
      std::initializer_list<std::string_view> expected_urls,
      size_t expected_pending_flushes = 1u) {
    ExpectSingleFlushAndClear(expected_urls);
    ASSERT_EQ(expected_pending_flushes, pending_flush_callbacks_.size());
    EXPECT_TRUE(service_->IsRefreshInProgress());
    EXPECT_TRUE(service_->GetDynamicRoutingConfig().is_update_in_progress);
  }

  void CompleteNextDeferredFlush() {
    ASSERT_FALSE(pending_flush_callbacks_.empty());
    base::OnceClosure callback = std::move(pending_flush_callbacks_.front());
    pending_flush_callbacks_.erase(pending_flush_callbacks_.begin());
    std::move(callback).Run();
  }

  void CompleteDeferredFlushAndExpectEmptyUnpaused(
      MockDynamicRoutingOverlayObserver& overlay_observer) {
    EXPECT_CALL(overlay_observer, OnDynamicRoutingOverlayChanged())
        .WillOnce([&]() {
          const net::ProxyConfig::DynamicRoutingConfig config =
              service_->GetDynamicRoutingConfig();
          EXPECT_FALSE(config.is_update_in_progress);
          EXPECT_TRUE(config.routing_rules.empty());
        });
    defer_flush_completion_ = false;
    CompleteNextDeferredFlush();
    EXPECT_FALSE(service_->IsRefreshInProgress());
    EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
  }

  void RecordOverlayTransitions(
      MockDynamicRoutingOverlayObserver& overlay_observer,
      std::vector<std::pair<bool, size_t>>& observed_states) {
    EXPECT_CALL(overlay_observer, OnDynamicRoutingOverlayChanged())
        .WillRepeatedly([&]() {
          const net::ProxyConfig::DynamicRoutingConfig config =
              service_->GetDynamicRoutingConfig();
          observed_states.emplace_back(config.is_update_in_progress,
                                       config.routing_rules.size());
        });
  }

  void CompleteOAuthPvdRefresh(
      std::string_view token,
      std::initializer_list<std::pair<std::string_view, std::string_view>>
          domain_responses) {
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return service_->IsRefreshInProgress(); }));
    identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
        std::string(token), base::Time::Max());
    SimulatePvdResponsesAndWait(domain_responses);
  }

  void SetUpActiveService(
      const std::vector<std::string>& domain_ids,
      std::initializer_list<std::pair<std::string_view, std::string_view>>
          domain_responses,
      bool use_oauth = true,
      std::string_view token = "token_1") {
    SetUpPrimaryAccount("user1@managed.com");
    CreateService();
    SetPolicyDomains(domain_ids, use_oauth);
    if (use_oauth) {
      CompleteOAuthPvdRefresh(token, domain_responses);
    } else {
      SimulatePvdResponsesAndWait(domain_responses);
    }
    EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
  }

  CoreAccountId GetPrimaryAccountId() {
    return identity_test_env_.identity_manager()->GetPrimaryAccountId(
        signin::ConsentLevel::kSignin);
  }

#if !BUILDFLAG(IS_CHROMEOS)
  void RemovePrimaryAccountButKeepTokens() {
    ASSERT_TRUE(identity_test_env_.identity_manager()
                    ->GetPrimaryAccountMutator()
                    ->RemovePrimaryAccountButKeepTokens(
                        signin_metrics::ProfileSignout::kTest));
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)

  void RunPendingTasks() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void TriggerPersistentAuthError(const CoreAccountId& account_id) {
    identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
        account_id, GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
                        GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                            CREDENTIALS_REJECTED_BY_SERVER));
  }

  base::test::TaskEnvironment task_environment_;
  net::RecordingNetLogObserver net_log_observer_;
  std::unique_ptr<net::test::MockNetworkChangeNotifier>
      mock_network_change_notifier_ =
          net::test::MockNetworkChangeNotifier::Create();
  TestingPrefServiceSimple pref_service_;
  enterprise::ProfileIdService profile_id_service_{"test_profile_id"};
  signin::IdentityTestEnvironment identity_test_env_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service_;
  std::unique_ptr<EnterpriseProxyService> service_;
  std::unique_ptr<ScopedExtraAllowedDomainsForTesting> scoped_allowed_domains_;
  // User agent passed to the service by `CreateService()`.
  std::optional<std::string> user_agent_;
  // Whether the service represents an enterprise isolated mode profile.
  bool is_isolated_mode_ = false;
  std::vector<std::vector<url::Origin>> flushed_proxy_origin_batches_;
  bool defer_flush_completion_ = false;
  std::vector<base::OnceClosure> pending_flush_callbacks_;
};

TEST_F(EnterpriseProxyServiceTest, InitializesAndRegistersPrefs) {
  base::HistogramTester histogram_tester;
  CreateService();
  EXPECT_TRUE(service_->GetProvisioningDomainConfigs().empty());
  EXPECT_FALSE(service_->IsRefreshInProgress());
  EXPECT_EQ(0, *service_->GetDebugInfo().FindInt("refreshing_configs_count"));
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", 0);
}

// Tests service width: Covers the complete lifecycle of EnterpriseProxyService
// when configured with multiple domain policies:
// - adding multiple domains
// - fetch orchestration counter transitions
// - merged dynamic routing
// - endpoint resolution
// - policy updates
// - service shutdown
TEST_F(EnterpriseProxyServiceTest, MultiDomainServiceLifecycle) {
  CreateService();
  MockObserver observer;
  service_->AddObserver(&observer);

  testing::InSequence seq;

  // Phase 1 Expectations: Initial 3 domains policy set.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged())
      .WillOnce([&]() {
        EXPECT_TRUE(service_->GetDynamicRoutingConfig().is_update_in_progress);
      })
      .WillOnce([&]() {
        EXPECT_FALSE(service_->GetDynamicRoutingConfig().is_update_in_progress);
        EXPECT_EQ(2u, service_->GetDynamicRoutingConfig().routing_rules.size());
      });

  // Phase 2 Expectations: Policy update reducing to 1 domain immediately drops
  // domain2's route while keeping domain1's cached route and marking the
  // refresh as in progress, then completes the refresh.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged())
      .WillOnce([&]() {
        EXPECT_TRUE(service_->GetDynamicRoutingConfig().is_update_in_progress);
        EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());
      })
      .WillOnce([&]() {
        EXPECT_FALSE(service_->GetDynamicRoutingConfig().is_update_in_progress);
        EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());
      });

  base::HistogramTester histogram_tester;

  // Set 3 policy domains and run pending tasks to execute initial fetch calls.
  SetPolicyDomains({kTestDomain1, kTestDomain2, kTestFailDomain});
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ProvisioningDomain.RefreshTrigger",
      ProvisioningDomainRefreshTrigger::kInitialOrPolicy, 3);

  auto pause_entries = net_log_observer_.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_NETWORK_PAUSE);
  ASSERT_EQ(1u, pause_entries.size());
  EXPECT_EQ(net::NetLogEventPhase::BEGIN, pause_entries[0].phase);

  EXPECT_TRUE(service_->IsRefreshInProgress());
  EXPECT_EQ(3, test_url_loader_factory_.NumPending());

  // Check initial debug info while 3 fetches are in progress.
  base::DictValue debug_info_initial = service_->GetDebugInfo();
  EXPECT_TRUE(*debug_info_initial.FindBool("is_refresh_in_progress"));
  EXPECT_EQ(3, *debug_info_initial.FindInt("refreshing_configs_count"));
  const base::ListValue* domains_list = debug_info_initial.FindList("domains");
  ASSERT_NE(nullptr, domains_list);
  EXPECT_EQ(3u, domains_list->size());

  // Fulfill fetches for domain1 and domain2, and fail domain3 (across 5xx
  // retries).
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return *service_->GetDebugInfo().FindInt("refreshing_configs_count") == 2;
  }));
  EXPECT_TRUE(service_->IsRefreshInProgress());
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", 0);

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain2.example.com/.well-known/pvd", kValidPvdJson2);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return *service_->GetDebugInfo().FindInt("refreshing_configs_count") == 1;
  }));
  EXPECT_TRUE(service_->IsRefreshInProgress());
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", 0);

  while (test_url_loader_factory_.NumPending() > 0) {
    test_url_loader_factory_.SimulateResponseForPendingRequest(
        "https://fail.example.com/.well-known/pvd", "",
        net::HTTP_INTERNAL_SERVER_ERROR);
  }
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));

  // All 3 fetches completed -> counter hits 0 and network pause ends.
  EXPECT_FALSE(service_->IsRefreshInProgress());
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", 1);

  pause_entries = net_log_observer_.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_NETWORK_PAUSE);
  ASSERT_EQ(2u, pause_entries.size());
  EXPECT_EQ(net::NetLogEventPhase::BEGIN, pause_entries[0].phase);
  EXPECT_EQ(net::NetLogEventPhase::END, pause_entries[1].phase);

  base::DictValue debug_info_complete = service_->GetDebugInfo();
  EXPECT_FALSE(*debug_info_complete.FindBool("is_refresh_in_progress"));
  EXPECT_EQ(0, *debug_info_complete.FindInt("refreshing_configs_count"));

  // Verify GetMergedDynamicRoutingConfig returns merged network stack rules
  // from valid PvD configs in order.
  net::ProxyConfig::DynamicRoutingConfig merged_config =
      service_->GetDynamicRoutingConfig();
  EXPECT_EQ(2u, merged_config.routing_rules.size());

  // Verify FindMatchingProxyEndpoint resolves endpoints across domains.
  auto endpoint1 = service_->FindMatchingProxyEndpoint(
      GURL("https://foo.example.com/test"),
      MakeHttpsProxyChain("proxy1.example.com:443"));
  ASSERT_TRUE(endpoint1.has_value());
  EXPECT_EQ(MakeHttpsProxyChain("proxy1.example.com:443"),
            endpoint1->proxy_chain);

  auto endpoint2 = service_->FindMatchingProxyEndpoint(
      GURL("https://foo.domain2.com/test"),
      MakeHttpsProxyChain("proxy2.example.com:443"));
  ASSERT_TRUE(endpoint2.has_value());
  EXPECT_EQ(MakeHttpsProxyChain("proxy2.example.com:443"),
            endpoint2->proxy_chain);

  // Policy update: Reduce to only kTestDomain1.
  SetPolicyDomains({kTestDomain1});
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ProvisioningDomain.RefreshTrigger",
      ProvisioningDomainRefreshTrigger::kInitialOrPolicy, 4);

  EXPECT_TRUE(service_->IsRefreshInProgress());

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  EXPECT_FALSE(service_->IsRefreshInProgress());
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", 2);

  EXPECT_EQ(1u, service_->GetProvisioningDomainConfigs().size());

  // Verify FindMatchingProxyEndpoint returns nullopt for domain2 after its
  // removal.
  auto removed_endpoint = service_->FindMatchingProxyEndpoint(
      GURL("https://foo.domain2.com/test"),
      MakeHttpsProxyChain("proxy2.example.com:443"));
  EXPECT_FALSE(removed_endpoint.has_value());

  // Service Shutdown: Verifies Shutdown clears all state and managers.
  service_->RemoveObserver(&observer);
  static_cast<KeyedService*>(service_.get())->Shutdown();
  EXPECT_FALSE(service_->IsRefreshInProgress());
  EXPECT_TRUE(service_->GetProvisioningDomainConfigs().empty());
  EXPECT_EQ(0, *service_->GetDebugInfo().FindInt("refreshing_configs_count"));
}

// Tests service depth: Covers the state lifecycle of a single domain config
// across:
// - success
// - forced refresh while in-flight
// - transient failure
// - recovery via another success
TEST_F(EnterpriseProxyServiceTest, SingleDomainLifecycleAndStateTransitions) {
  base::HistogramTester histogram_tester;
  CreateService();
  MockObserver observer;
  service_->AddObserver(&observer);

  testing::InSequence seq;

  auto expect_refresh_cycle = [&](size_t expected_rules) {
    EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged())
        .WillOnce([&]() {
          EXPECT_TRUE(service_->IsRefreshInProgress());
          EXPECT_TRUE(
              service_->GetDynamicRoutingConfig().is_update_in_progress);
        })
        .WillOnce([&, expected_rules]() {
          EXPECT_FALSE(service_->IsRefreshInProgress());
          EXPECT_FALSE(
              service_->GetDynamicRoutingConfig().is_update_in_progress);
          EXPECT_EQ(expected_rules,
                    service_->GetDynamicRoutingConfig().routing_rules.size());
        });
  };

  // A successful fetch following the initial policy value set.
  expect_refresh_cycle(1u);

  SetPolicyDomains({kTestDomain1});
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));

  EXPECT_TRUE(service_->IsRefreshInProgress());
  EXPECT_EQ(1, *service_->GetDebugInfo().FindInt("refreshing_configs_count"));

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  EXPECT_FALSE(service_->IsRefreshInProgress());
  EXPECT_EQ(0, *service_->GetDebugInfo().FindInt("refreshing_configs_count"));

  EXPECT_EQ(1u, service_->GetProvisioningDomainConfigs().size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid,
            service_->GetProvisioningDomainConfigs()[0].state);

  // Two force refreshes (to test that inflight-fetches are cancelled), which
  // results in a transient failure.
  expect_refresh_cycle(1u);

  service_->ForceRefreshAllConfigs();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));

  EXPECT_TRUE(service_->IsRefreshInProgress());
  EXPECT_EQ(1, *service_->GetDebugInfo().FindInt("refreshing_configs_count"));

  // Call ForceRefreshAllConfigs again while fetch is already in-progress.
  service_->ForceRefreshAllConfigs();
  EXPECT_EQ(1, test_url_loader_factory_.NumPending());

  EXPECT_TRUE(service_->IsRefreshInProgress());
  EXPECT_EQ(1, *service_->GetDebugInfo().FindInt("refreshing_configs_count"));

  // Simulate transient failure (HTTP 500) across 5xx retries.
  while (test_url_loader_factory_.NumPending() > 0) {
    test_url_loader_factory_.SimulateResponseForPendingRequest(
        "https://domain1.example.com/.well-known/pvd", "",
        net::HTTP_INTERNAL_SERVER_ERROR);
  }
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));

  EXPECT_FALSE(service_->IsRefreshInProgress());
  EXPECT_EQ(0, *service_->GetDebugInfo().FindInt("refreshing_configs_count"));
  EXPECT_EQ(1u, service_->GetProvisioningDomainConfigs().size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedTransient,
            service_->GetProvisioningDomainConfigs()[0].state);

  // Verify that existing fetched config and endpoint remain accessible
  // despite kFailedTransient state.
  auto endpoint = service_->FindMatchingProxyEndpoint(
      GURL("https://foo.example.com/test"),
      MakeHttpsProxyChain("proxy1.example.com:443"));
  ASSERT_TRUE(endpoint.has_value());

  net::ProxyConfig::DynamicRoutingConfig merged_config =
      service_->GetDynamicRoutingConfig();
  EXPECT_EQ(1u, merged_config.routing_rules.size());

  // A successful force-fetch following the initial transient failure, which is
  // successful and recovered configs.
  expect_refresh_cycle(1u);
  service_->ForceRefreshAllConfigs();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));

  EXPECT_TRUE(service_->IsRefreshInProgress());
  EXPECT_EQ(1, *service_->GetDebugInfo().FindInt("refreshing_configs_count"));

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1Updated);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));

  EXPECT_FALSE(service_->IsRefreshInProgress());
  EXPECT_EQ(0, *service_->GetDebugInfo().FindInt("refreshing_configs_count"));
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid,
            service_->GetProvisioningDomainConfigs()[0].state);

  // Verify that the new successful fetch overrides the old cached config.
  auto updated_endpoint = service_->FindMatchingProxyEndpoint(
      GURL("https://foo.example.com/test"),
      MakeHttpsProxyChain("proxy1-updated.example.com:443"));
  ASSERT_TRUE(updated_endpoint.has_value());
  EXPECT_EQ(MakeHttpsProxyChain("proxy1-updated.example.com:443"),
            updated_endpoint->proxy_chain);

  auto old_endpoint = service_->FindMatchingProxyEndpoint(
      GURL("https://foo.example.com/test"),
      MakeHttpsProxyChain("proxy1.example.com:443"));
  EXPECT_FALSE(old_endpoint.has_value());

  histogram_tester.ExpectBucketCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger",
      ProvisioningDomainRefreshTrigger::kInitialOrPolicy, 1);
  histogram_tester.ExpectBucketCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger",
      ProvisioningDomainRefreshTrigger::kManual, 3);
  histogram_tester.ExpectTotalCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger", 4);

  service_->RemoveObserver(&observer);
}

TEST_F(EnterpriseProxyServiceTest, OAuthAuthenticationFetch) {
  SetUpPrimaryAccount();
  CreateService();
  SetPolicyDomains({kTestDomain1}, /*use_oauth=*/true);

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "bearer_token_abc", base::Time::Max());

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());

  // Verify authorization header contains bearer token.
  const network::ResourceRequest* request =
      &test_url_loader_factory_.GetPendingRequest(0)->request;
  std::optional<std::string> auth_header =
      request->headers.GetHeader(net::HttpRequestHeaders::kAuthorization);
  EXPECT_EQ("Bearer bearer_token_abc", auth_header.value_or(""));

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  EXPECT_EQ(1u, service_->GetProvisioningDomainConfigs().size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid,
            service_->GetProvisioningDomainConfigs()[0].state);
}

TEST_F(EnterpriseProxyServiceTest, PolicyExtraHeadersExpandedInPvdFetch) {
  pref_service_.registry()->RegisterStringPref(
      language::prefs::kAcceptLanguages, "en-US,en;q=0.9");
  SetUpPrimaryAccount();
  CreateService();

  base::ListValue extra_headers;
  extra_headers.Append(base::DictValue()
                           .Set("key", "x-resource-key")
                           .Set("value", "arbitrary-resource-key-value"));
  extra_headers.Append(base::DictValue()
                           .Set("key", "x-profile-id")
                           .Set("value", "${profile_id}"));
  extra_headers.Append(base::DictValue()
                           .Set("key", "accept-language")
                           .Set("value", "${accept_language}"));
  extra_headers.Append(base::DictValue()
                           .Set("key", "x-unknown")
                           .Set("value", "${unsupported_var}"));

  base::ListValue policy_domains;
  policy_domains.Append(CreateDomainPolicyEntry(
      kTestDomain1, "profile_bearer_token", "cloud_secure_gateway",
      std::move(extra_headers)));
  pref_service_.SetList(kProxyProvisioningDomains, std::move(policy_domains));

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "bearer_token_abc", base::Time::Max());

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_EQ("Bearer bearer_token_abc",
            request.headers.GetHeader(net::HttpRequestHeaders::kAuthorization)
                .value_or(""));
  EXPECT_EQ("arbitrary-resource-key-value",
            request.headers.GetHeader("x-resource-key").value_or(""));
  EXPECT_EQ("test_profile_id",
            request.headers.GetHeader("x-profile-id").value_or(""));
  EXPECT_EQ("en-US,en;q=0.9",
            request.headers.GetHeader("accept-language").value_or(""));
  EXPECT_FALSE(request.headers.HasHeader("x-unknown"));

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  ASSERT_EQ(1u, service_->GetProvisioningDomainConfigs().size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid,
            service_->GetProvisioningDomainConfigs()[0].state);
}

TEST_F(EnterpriseProxyServiceTest,
       CachesResponsesIncrementallyAndPrunesOnPolicyChange) {
  CreateService();

  base::ListValue policy_domains;
  policy_domains.Append(CreateDomainPolicyEntry(kTestDomain1));
  policy_domains.Append(CreateDomainPolicyEntry(kTestDomain2));
  pref_service_.SetList(kProxyProvisioningDomains, std::move(policy_domains));

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));

  // Simulate response for domain1 ONLY.
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);

  // Verify pref cache dict is updated incrementally after domain1 completes:
  // domain1's cached state becomes "Valid" while domain2 remains
  // "RefreshNeeded".
  const base::DictValue& partial_cache =
      pref_service_.GetDict(kProvisioningDomainProxyConfigs);
  EXPECT_EQ(2u, partial_cache.size());

  for (const auto [key, value] : partial_cache) {
    ASSERT_TRUE(value.is_dict());
    ASSERT_OK_AND_ASSIGN(std::string_view pvd_id,
                         value.GetDict().FindStrByDottedPath("policy.pvd_id"));
    ASSERT_OK_AND_ASSIGN(
        std::string_view state,
        value.GetDict().FindStrByDottedPath("fetched_config.state"));
    if (pvd_id == kTestDomain1) {
      EXPECT_EQ("Valid", state);
    } else if (pvd_id == kTestDomain2) {
      EXPECT_EQ("RefreshNeeded", state);
    }
  }

  // Simulate response for domain2.
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain2.example.com/.well-known/pvd", kValidPvdJson2);

  // Verify pref cache dict contains entries for both domains.
  const base::DictValue& full_cache =
      pref_service_.GetDict(kProvisioningDomainProxyConfigs);
  EXPECT_EQ(2u, full_cache.size());

  // Remove domain2 from policy.
  base::ListValue updated_domains;
  updated_domains.Append(CreateDomainPolicyEntry(kTestDomain1));
  pref_service_.SetList(kProxyProvisioningDomains, std::move(updated_domains));

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));

  // Finish background refresh for domain1.
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);

  // Verify updated cache contains only 1 entry for domain1.
  const base::DictValue& updated_cache =
      pref_service_.GetDict(kProvisioningDomainProxyConfigs);
  EXPECT_EQ(1u, updated_cache.size());
}

TEST_F(EnterpriseProxyServiceTest,
       RestoresActiveRoutesFromCachedConfigOnStartup) {
  CreateService();

  // Populate initial cache.
  base::ListValue policy_domains;
  policy_domains.Append(CreateDomainPolicyEntry(kTestDomain1));
  pref_service_.SetList(kProxyProvisioningDomains, std::move(policy_domains));

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);

  ASSERT_FALSE(service_->IsRefreshInProgress());

  // Re-create service (simulating Chrome startup with populated cache).
  service_.reset();
  CreateService();

  // Immediately upon startup (before any posted tasks run), the service must
  // report that a refresh is in progress so network requests wait for fresh
  // routing rules.
  EXPECT_TRUE(service_->IsRefreshInProgress());
  EXPECT_TRUE(service_->GetDynamicRoutingConfig().is_update_in_progress);
  EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());

  // Verify active routes are immediately available from cache BEFORE
  // simulating network response.
  const auto endpoint = service_->FindMatchingProxyEndpoint(
      GURL("https://foo.example.com/test"),
      MakeHttpsProxyChain("proxy1.example.com:443"));
  ASSERT_TRUE(endpoint.has_value());
  ASSERT_TRUE(endpoint->auth.has_value());
  EXPECT_EQ(AuthType::kProfileBearerToken, endpoint->auth->type);
  EXPECT_EQ(AuthScope::kCloudSecureGateway, endpoint->auth->scope);
  EXPECT_EQ(2u, endpoint->extra_headers.size());
}

TEST_F(EnterpriseProxyServiceTest,
       MarksRefreshInProgressOnStartupWithoutPriorCache) {
  // Configure a domain in policy before creating the service, with no prior
  // cached configuration in `kProvisioningDomainProxyConfigs`.
  base::ListValue policy_domains;
  policy_domains.Append(CreateDomainPolicyEntry(kTestDomain1));
  pref_service_.SetList(kProxyProvisioningDomains, std::move(policy_domains));
  ASSERT_TRUE(pref_service_.GetDict(kProvisioningDomainProxyConfigs).empty());

  CreateService();

  // Immediately upon startup (before any posted tasks run), the service must
  // report that a refresh is in progress so network requests wait for the
  // initial PvD fetch.
  EXPECT_TRUE(service_->IsRefreshInProgress());
  EXPECT_TRUE(service_->GetDynamicRoutingConfig().is_update_in_progress);
  EXPECT_TRUE(service_->GetDynamicRoutingConfig().routing_rules.empty());
  EXPECT_TRUE(test_url_loader_factory_.pending_requests()->empty());

  // Once the posted startup task runs and the fetch completes,
  // `IsRefreshInProgress()` becomes false and routing rules are populated.
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1));
  EXPECT_FALSE(service_->IsRefreshInProgress());
  EXPECT_FALSE(service_->GetDynamicRoutingConfig().is_update_in_progress);
  EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());
}

TEST_F(EnterpriseProxyServiceTest,
       HasDomainsPendingInitialRulesTracksMultiDomainProgress) {
  CreateService();
  EXPECT_FALSE(service_->HasDomainsPendingInitialRules());

  // Seed cached rules for `kTestDomain1` only.
  SetPolicyDomains({kTestDomain1});
  EXPECT_TRUE(service_->HasDomainsPendingInitialRules());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1));
  ASSERT_FALSE(service_->IsRefreshInProgress());
  EXPECT_FALSE(service_->HasDomainsPendingInitialRules());

  // Restart with only `kTestDomain1` (all active domains have cached rules).
  service_.reset();
  CreateService();
  EXPECT_TRUE(service_->IsRefreshInProgress());
  EXPECT_FALSE(service_->HasDomainsPendingInitialRules());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1));

  // Add `kTestDomain2` alongside cached `kTestDomain1` and restart:
  // `kTestDomain1` restores cached rules, while `kTestDomain2` has no cached
  // rules.
  service_.reset();
  SetPolicyDomains({kTestDomain1, kTestDomain2});
  CreateService();
  EXPECT_TRUE(service_->IsRefreshInProgress());
  EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());
  EXPECT_TRUE(service_->HasDomainsPendingInitialRules());

  ASSERT_EQ(2, test_url_loader_factory_.NumPending());
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1));
  EXPECT_TRUE(service_->HasDomainsPendingInitialRules());

  // `kTestDomain2` fails transiently (HTTP 403): `IsRefreshInProgress()`
  // becomes false, yet `kTestDomain2` still lacks rules in `kFailedTransient`.
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain2.example.com/.well-known/pvd", "", net::HTTP_FORBIDDEN));
  EXPECT_FALSE(service_->IsRefreshInProgress());
  EXPECT_TRUE(service_->HasDomainsPendingInitialRules());

  // Manual refresh where `kTestDomain2` hits a permanent/blocking 404 clears
  // the pending state even though `kTestDomain2` has no rules.
  service_->ForceRefreshAllConfigs();
  ASSERT_EQ(2, test_url_loader_factory_.NumPending());
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1));
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain2.example.com/.well-known/pvd", "", net::HTTP_NOT_FOUND));
  EXPECT_FALSE(service_->IsRefreshInProgress());
  EXPECT_FALSE(service_->HasDomainsPendingInitialRules());
}

TEST_F(EnterpriseProxyServiceTest,
       HasDomainsPendingInitialRulesClearedWhenPolicyRemoved) {
  CreateService();
  MockObserver observer;
  service_->AddObserver(&observer);
  MockDynamicRoutingOverlayObserver overlay_observer(service_.get());

  // Policy removed while the initial fetch is in progress, which changes the
  // routing config by ending its update, so the overlay observers are notified
  // too.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged())
      .Times(testing::AnyNumber());
  EXPECT_CALL(overlay_observer, OnDynamicRoutingOverlayChanged())
      .Times(testing::AnyNumber());
  SetPolicyDomains({kTestDomain1});
  ASSERT_TRUE(service_->IsRefreshInProgress());
  ASSERT_TRUE(service_->HasDomainsPendingInitialRules());
  testing::Mock::VerifyAndClearExpectations(&observer);
  testing::Mock::VerifyAndClearExpectations(&overlay_observer);

  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged());
  EXPECT_CALL(overlay_observer, OnDynamicRoutingOverlayChanged());
  SetPolicyDomains({});
  EXPECT_FALSE(service_->HasDomainsPendingInitialRules());
  testing::Mock::VerifyAndClearExpectations(&observer);
  testing::Mock::VerifyAndClearExpectations(&overlay_observer);

  // Policy removed while waiting in `kFailedTransient` for a retry, which
  // leaves the empty routing config unchanged, so only the `Observer`s, which
  // track the domains pending their initial rules, are notified.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged())
      .Times(testing::AnyNumber());
  EXPECT_CALL(overlay_observer, OnDynamicRoutingOverlayChanged())
      .Times(testing::AnyNumber());
  SetPolicyDomains({kTestDomain1});
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", "", net::HTTP_FORBIDDEN));
  ASSERT_FALSE(service_->IsRefreshInProgress());
  ASSERT_TRUE(service_->HasDomainsPendingInitialRules());
  testing::Mock::VerifyAndClearExpectations(&observer);
  testing::Mock::VerifyAndClearExpectations(&overlay_observer);

  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged());
  EXPECT_CALL(overlay_observer, OnDynamicRoutingOverlayChanged()).Times(0);
  SetPolicyDomains({});
  EXPECT_FALSE(service_->HasDomainsPendingInitialRules());
  testing::Mock::VerifyAndClearExpectations(&observer);
  testing::Mock::VerifyAndClearExpectations(&overlay_observer);

  service_->RemoveObserver(&observer);
}

// Tests that `Observer`s, but not the overlay observers, are notified when the
// last domain without cached rules gets them while a domain with cached rules
// still refreshes.
TEST_F(EnterpriseProxyServiceTest,
       HasDomainsPendingInitialRulesClearedDuringRefresh) {
  // Seed cached rules for `kTestDomain1` only.
  CreateService();
  SetPolicyDomains({kTestDomain1});
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1));
  ASSERT_FALSE(service_->IsRefreshInProgress());

  // Restart with `kTestDomain2`, which has no cached rules, alongside cached
  // `kTestDomain1`.
  service_.reset();
  SetPolicyDomains({kTestDomain1, kTestDomain2});
  CreateService();
  ASSERT_TRUE(service_->IsRefreshInProgress());
  ASSERT_TRUE(service_->HasDomainsPendingInitialRules());
  ASSERT_EQ(2, test_url_loader_factory_.NumPending());
  MockObserver observer;
  service_->AddObserver(&observer);
  MockDynamicRoutingOverlayObserver overlay_observer(service_.get());

  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged());
  EXPECT_CALL(overlay_observer, OnDynamicRoutingOverlayChanged()).Times(0);
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain2.example.com/.well-known/pvd", kValidPvdJson2));
  EXPECT_TRUE(service_->IsRefreshInProgress());
  EXPECT_FALSE(service_->HasDomainsPendingInitialRules());
  testing::Mock::VerifyAndClearExpectations(&observer);
  testing::Mock::VerifyAndClearExpectations(&overlay_observer);

  // The end of the refresh notifies both kinds of observers.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged());
  EXPECT_CALL(overlay_observer, OnDynamicRoutingOverlayChanged());
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1));
  EXPECT_FALSE(service_->IsRefreshInProgress());
  testing::Mock::VerifyAndClearExpectations(&observer);
  testing::Mock::VerifyAndClearExpectations(&overlay_observer);

  service_->RemoveObserver(&observer);
}

TEST_F(EnterpriseProxyServiceTest, NetworkChangeTriggersRefresh) {
  base::HistogramTester histogram_tester;
  CreateService();
  MockObserver observer;
  service_->AddObserver(&observer);

  // Initial policy set triggers fetch start and completion.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).Times(2);
  SetPolicyDomains({kTestDomain1, kTestDomain2});

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ProvisioningDomain.RefreshTrigger",
      ProvisioningDomainRefreshTrigger::kInitialOrPolicy, 2);

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain2.example.com/.well-known/pvd", kValidPvdJson2);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
  testing::Mock::VerifyAndClearExpectations(&observer);

  // CONNECTION_NONE should NOT trigger a refresh.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).Times(0);
  net::NetworkChangeNotifier::NotifyObserversOfNetworkChangeForTests(
      net::NetworkChangeNotifier::CONNECTION_NONE);
  EXPECT_FALSE(service_->IsRefreshInProgress());
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
  histogram_tester.ExpectTotalCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger", 2);
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Active connection change (e.g. CONNECTION_WIFI) SHOULD trigger a refresh
  // for all domains.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).Times(2);
  net::NetworkChangeNotifier::NotifyObserversOfNetworkChangeForTests(
      net::NetworkChangeNotifier::CONNECTION_WIFI);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  EXPECT_EQ(2, test_url_loader_factory_.NumPending());
  histogram_tester.ExpectBucketCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger",
      ProvisioningDomainRefreshTrigger::kNetworkChange, 2);
  histogram_tester.ExpectTotalCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger", 4);

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1Updated);
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain2.example.com/.well-known/pvd", kValidPvdJson2);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  testing::Mock::VerifyAndClearExpectations(&observer);

  service_->RemoveObserver(&observer);
}

TEST_F(EnterpriseProxyServiceTest, AccountChangeTriggersRefresh) {
  base::HistogramTester histogram_tester;
  CreateService();
  SetPolicyDomains({kTestDomain1}, /*use_oauth=*/true);

  // Initial fetch fails with blocked transient error because there is no
  // primary account.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  EXPECT_EQ(0u, service_->GetDynamicRoutingConfig().routing_rules.size());
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ProvisioningDomain.RefreshTrigger",
      ProvisioningDomainRefreshTrigger::kInitialOrPolicy, 1);
  std::vector<ProvisioningDomainProxyConfig> configs =
      service_->GetProvisioningDomainConfigs();
  ASSERT_EQ(1u, configs.size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedBlocked,
            configs[0].state);

  MockObserver observer;
  service_->AddObserver(&observer);

  // Sign in primary account automatically triggers refresh (start + finish).
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged())
      .Times(testing::AtLeast(2));
  SetUpPrimaryAccount();

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  // SetUpPrimaryAccount() emits primary account, refresh token, and extended
  // account info updates, each triggering an account-change refresh.
  const base::HistogramBase::Count32 account_change_count =
      histogram_tester.GetBucketCount(
          "Enterprise.ProvisioningDomain.RefreshTrigger",
          ProvisioningDomainRefreshTrigger::kAccountChange);
  EXPECT_GE(account_change_count, 1);
  histogram_tester.ExpectBucketCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger",
      ProvisioningDomainRefreshTrigger::kInitialOrPolicy, 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.ProvisioningDomain.RefreshTrigger", 1 + account_change_count);

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "test_token", base::Time::Max());

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  testing::Mock::VerifyAndClearExpectations(&observer);

  configs = service_->GetProvisioningDomainConfigs();
  ASSERT_EQ(1u, configs.size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid, configs[0].state);
  EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());

  service_->RemoveObserver(&observer);
}

TEST_F(EnterpriseProxyServiceTest, RouteFlushingOnAuthFailureAndRecovery) {
  CreateService();
  SetUpPrimaryAccount();
  SetPolicyDomains({kTestDomain1}, /*use_oauth=*/true);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "test_token", base::Time::Max());

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());
  std::vector<ProvisioningDomainProxyConfig> configs =
      service_->GetProvisioningDomainConfigs();
  ASSERT_EQ(1u, configs.size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid, configs[0].state);

  // Invalidate refresh token with auth error.
  CoreAccountId primary_account_id =
      identity_test_env_.identity_manager()->GetPrimaryAccountId(
          signin::ConsentLevel::kSignin);

  // Trigger refresh. Token fetch fails with auth error -> transitions to
  // kFailedBlocked.
  service_->ForceRefreshAllConfigs();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));

  // Verify that active routes are PRESERVED on blocked state for maximal
  // availability.
  EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());
  configs = service_->GetProvisioningDomainConfigs();
  ASSERT_EQ(1u, configs.size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedBlocked,
            configs[0].state);

  // Recovery: Credentials resolved / new token issued.
  identity_test_env_.SetRefreshTokenForAccount(primary_account_id);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "new_token", base::Time::Max());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));

  // Routes are restored!
  EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());
  configs = service_->GetProvisioningDomainConfigs();
  ASSERT_EQ(1u, configs.size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid, configs[0].state);
}

TEST_F(EnterpriseProxyServiceTest, MalformedPolicyDoesNotRefresh) {
  CreateService();
  MockObserver observer;
  service_->AddObserver(&observer);

  // Set policy with one malformed entry and one valid entry.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).Times(2);
  base::ListValue policy_domains;
  base::DictValue malformed_entry;
  malformed_entry.Set("invalid_field", "value");
  policy_domains.Append(std::move(malformed_entry));
  policy_domains.Append(
      CreateDomainPolicyEntry(kTestDomain1, /*use_oauth=*/false));
  pref_service_.SetList(kProxyProvisioningDomains, std::move(policy_domains));

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  // Only the valid domain produces a request.
  EXPECT_EQ(1, test_url_loader_factory_.NumPending());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  testing::Mock::VerifyAndClearExpectations(&observer);

  std::vector<ProvisioningDomainProxyConfig> configs =
      service_->GetProvisioningDomainConfigs();
  ASSERT_EQ(2u, configs.size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedPermanent,
            configs[0].state);
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid, configs[1].state);

  // Trigger network change.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).Times(2);
  net::NetworkChangeNotifier::NotifyObserversOfNetworkChangeForTests(
      net::NetworkChangeNotifier::CONNECTION_WIFI);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  // Only the valid domain produces a request; the malformed one does not.
  EXPECT_EQ(1, test_url_loader_factory_.NumPending());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  testing::Mock::VerifyAndClearExpectations(&observer);

  configs = service_->GetProvisioningDomainConfigs();
  ASSERT_EQ(2u, configs.size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedPermanent,
            configs[0].state);
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid, configs[1].state);

  service_->RemoveObserver(&observer);
}

TEST_F(EnterpriseProxyServiceTest,
       ForceRefreshAllConfigsRecoversFromHttp4xxErrors) {
  CreateService();
  MockObserver observer;
  service_->AddObserver(&observer);

  // Initial fetch fails with HTTP 404 Not Found -> kFailedBlocked.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).Times(2);
  SetPolicyDomains({kTestDomain1});
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", "", net::HTTP_NOT_FOUND);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  testing::Mock::VerifyAndClearExpectations(&observer);

  ASSERT_EQ(1u, service_->GetProvisioningDomainConfigs().size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedBlocked,
            service_->GetProvisioningDomainConfigs()[0].state);

  // ForceRefreshAllConfigs() retries kFailedBlocked and transitions to
  // kFailedTransient on HTTP 403 Forbidden.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).Times(2);
  service_->ForceRefreshAllConfigs();
  EXPECT_TRUE(service_->IsRefreshInProgress());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", "", net::HTTP_FORBIDDEN);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  testing::Mock::VerifyAndClearExpectations(&observer);

  ASSERT_EQ(1u, service_->GetProvisioningDomainConfigs().size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedTransient,
            service_->GetProvisioningDomainConfigs()[0].state);

  // Another ForceRefreshAllConfigs() retries and recovers to kValid.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).Times(2);
  service_->ForceRefreshAllConfigs();
  EXPECT_TRUE(service_->IsRefreshInProgress());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  testing::Mock::VerifyAndClearExpectations(&observer);

  ASSERT_EQ(1u, service_->GetProvisioningDomainConfigs().size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid,
            service_->GetProvisioningDomainConfigs()[0].state);
  EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());

  service_->RemoveObserver(&observer);
}

TEST_F(EnterpriseProxyServiceTest, NetLogEmittedOnShutdownDuringNetworkPause) {
  base::HistogramTester histogram_tester;
  CreateService();

  SetPolicyDomains({kTestDomain1});
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));

  auto pause_entries = net_log_observer_.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_NETWORK_PAUSE);
  ASSERT_EQ(1u, pause_entries.size());
  EXPECT_EQ(net::NetLogEventPhase::BEGIN, pause_entries[0].phase);

  service_->Shutdown();

  pause_entries = net_log_observer_.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_NETWORK_PAUSE);
  ASSERT_EQ(2u, pause_entries.size());
  EXPECT_EQ(net::NetLogEventPhase::BEGIN, pause_entries[0].phase);
  EXPECT_EQ(net::NetLogEventPhase::END, pause_entries[1].phase);
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", 1);
}

TEST_F(EnterpriseProxyServiceTest, ClearsDynamicRoutingWhenPolicyCleared) {
  CreateService();
  MockObserver observer;
  service_->AddObserver(&observer);

  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).Times(2);
  SetPolicyDomains({kTestDomain1});
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Clearing the policy synchronously clears active dynamic routing rules and
  // notifies observers.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).WillOnce([&]() {
    net::ProxyConfig::DynamicRoutingConfig config =
        service_->GetDynamicRoutingConfig();
    EXPECT_FALSE(config.is_update_in_progress);
    EXPECT_TRUE(config.routing_rules.empty());
  });
  SetPolicyDomains({});
  testing::Mock::VerifyAndClearExpectations(&observer);

  service_->RemoveObserver(&observer);
}

TEST_F(EnterpriseProxyServiceTest,
       ClearsDynamicRoutingWhenPolicyClearedDuringRefresh) {
  base::HistogramTester histogram_tester;
  CreateService();
  MockObserver observer;
  service_->AddObserver(&observer);

  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).WillOnce([&]() {
    EXPECT_TRUE(service_->GetDynamicRoutingConfig().is_update_in_progress);
  });
  SetPolicyDomains({kTestDomain1});
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Clearing the policy while a fetch is in flight closes the network pause and
  // notifies observers immediately.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).WillOnce([&]() {
    net::ProxyConfig::DynamicRoutingConfig config =
        service_->GetDynamicRoutingConfig();
    EXPECT_FALSE(config.is_update_in_progress);
    EXPECT_TRUE(config.routing_rules.empty());
  });
  SetPolicyDomains({});
  testing::Mock::VerifyAndClearExpectations(&observer);

  auto pause_entries = net_log_observer_.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_NETWORK_PAUSE);
  ASSERT_EQ(2u, pause_entries.size());
  EXPECT_EQ(net::NetLogEventPhase::BEGIN, pause_entries[0].phase);
  EXPECT_EQ(net::NetLogEventPhase::END, pause_entries[1].phase);
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", 1);

  service_->RemoveObserver(&observer);
}

TEST_F(EnterpriseProxyServiceTest,
       ClearsDynamicRoutingWhenReplacedWithMalformedPolicy) {
  CreateService();
  MockObserver observer;
  service_->AddObserver(&observer);

  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).Times(2);
  SetPolicyDomains({kTestDomain1});
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Replacing with a permanently invalid policy entry synchronously clears
  // dynamic routing rules without scheduling any fetch.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).WillOnce([&]() {
    net::ProxyConfig::DynamicRoutingConfig config =
        service_->GetDynamicRoutingConfig();
    EXPECT_FALSE(config.is_update_in_progress);
    EXPECT_TRUE(config.routing_rules.empty());
  });
  base::ListValue malformed_domains;
  malformed_domains.Append(base::DictValue().Set("invalid_field", "value"));
  pref_service_.SetList(kProxyProvisioningDomains,
                        std::move(malformed_domains));
  testing::Mock::VerifyAndClearExpectations(&observer);

  service_->RemoveObserver(&observer);
}

TEST_F(EnterpriseProxyServiceTest, LogsPolicyAndRoutingConfigChanges) {
  CreateService();

  // No logs should be emitted on startup when no policy is configured.
  EXPECT_TRUE(GetPolicyLogs().empty());

  SetPolicyDomains({kTestDomain1});
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));

  // Clearing the policy logs the policy update and synchronous routing change.
  SetPolicyDomains({});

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
              "ProxyProvisioningDomains policy updated with 1 domain(s)."),
          testing::HasSubstr(
              "Enterprise proxy configuration refresh in progress"),
          testing::HasSubstr(
              "Successfully fetched configuration for PvD "
              "'domain1.example.com' (1 proxy endpoint(s), 1 routing "
              "rule(s))."),
          testing::HasSubstr(
              "Enterprise proxy configuration refresh completed (1 active "
              "routing rule(s))."),
          testing::HasSubstr(
              "ProxyProvisioningDomains policy updated with 0 domain(s)."),
          testing::HasSubstr(
              "Dynamic proxy routing configuration updated (0 active routing "
              "rule(s))."),
      }));
}

class EnterpriseProxyServiceMockTimeTest : public EnterpriseProxyServiceTest {
 protected:
  EnterpriseProxyServiceMockTimeTest()
      : EnterpriseProxyServiceTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

TEST_F(EnterpriseProxyServiceMockTimeTest, RecordsExactNetworkPauseDuration) {
  base::HistogramTester histogram_tester;
  CreateService();

  // Multi-domain pause records duration only when the final domain completes.
  SetPolicyDomains({kTestDomain1, kTestDomain2});
  ASSERT_EQ(2, test_url_loader_factory_.NumPending());
  ASSERT_TRUE(service_->IsRefreshInProgress());

  task_environment_.FastForwardBy(base::Milliseconds(100));
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1));
  EXPECT_TRUE(service_->IsRefreshInProgress());
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", 0);

  task_environment_.FastForwardBy(base::Milliseconds(150));
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain2.example.com/.well-known/pvd", kValidPvdJson2));
  EXPECT_FALSE(service_->IsRefreshInProgress());
  histogram_tester.ExpectUniqueTimeSample(
      "Enterprise.SecureGateway.NetworkPause.Duration", base::Milliseconds(250),
      1);

  // Policy clearance during a refresh records the interrupted pause duration.
  service_->ForceRefreshAllConfigs();
  ASSERT_TRUE(service_->IsRefreshInProgress());
  task_environment_.FastForwardBy(base::Milliseconds(80));
  SetPolicyDomains({});
  EXPECT_FALSE(service_->IsRefreshInProgress());
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", 2);
  histogram_tester.ExpectTimeBucketCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", base::Milliseconds(80),
      1);

  // Shutdown during a refresh records the interrupted pause duration.
  SetPolicyDomains({kTestDomain1});
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  ASSERT_TRUE(service_->IsRefreshInProgress());
  task_environment_.FastForwardBy(base::Milliseconds(120));
  service_->Shutdown();
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", 3);
  histogram_tester.ExpectTimeBucketCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", base::Milliseconds(120),
      1);
}

class EnterpriseProxyServiceAuthChallengeTest
    : public EnterpriseProxyServiceTest {
 protected:
  using Decision = EnterpriseProxyService::ProxyAuthChallengeMatch::Decision;
  using Outcome = EnterpriseProxyService::CredentialFetchOutcome;

  EnterpriseProxyServiceAuthChallengeTest()
      : EnterpriseProxyServiceTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    EnterpriseProxyServiceTest::SetUp();
    SetUpPrimaryAccount();
    CreateService();
    // Configure default managed domain using existing kValidPvdJson1.
    SetUpDomainAndSimulateResponse(kTestDomain1, kValidPvdJson1);
  }

  void SetUpDomainAndSimulateResponse(std::string_view pvd_id,
                                      std::string_view json_response) {
    base::ListValue policy_domains;
    policy_domains.Append(CreateDomainPolicyEntry(std::string(pvd_id), false));
    pref_service_.SetList(kProxyProvisioningDomains, std::move(policy_domains));
    test_url_loader_factory_.SimulateResponseForPendingRequest(
        GURL("https://" + std::string(pvd_id) + "/.well-known/pvd").spec(),
        std::string(json_response));
  }

  std::unique_ptr<AuthChallengeFuture> StartPendingAuthChallenge(
      std::string_view destination_url) {
    EnterpriseProxyService::ProxyAuthChallengeMatch match =
        Classify(CreateProxyAuthChallengeInfo(), GURL(destination_url));
    EXPECT_EQ(Decision::kNeedsCredentials, match.decision);
    auto future = std::make_unique<AuthChallengeFuture>();
    service_->FetchProxyAuthCredentials(std::move(match),
                                        future->GetCallback());
    EXPECT_FALSE(future->IsReady());
    return future;
  }

  void ExpectDecisionHistogram(
      const base::HistogramTester& histogram_tester,
      EnterpriseProxyService::ProxyAuthChallengeMatch::Decision expected) {
    histogram_tester.ExpectUniqueSample(
        "Enterprise.SecureGateway.ProxyAuthChallengeDecision", expected, 1);
  }

  void ExpectFetchOutcomeHistogram(
      const base::HistogramTester& histogram_tester,
      EnterpriseProxyService::CredentialFetchOutcome expected) {
    histogram_tester.ExpectUniqueSample(
        "Enterprise.SecureGateway.ProxyAuthCredentialFetchOutcome", expected,
        1);
  }

  void ExpectNotApplicable(
      const net::AuthChallengeInfo& auth_info,
      const GURL& destination_url,
      std::optional<std::string_view> expected_failure_reason = std::nullopt) {
    base::HistogramTester histogram_tester;
    size_t resolved_before =
        net_log_observer_
            .GetEntriesWithType(
                net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RESOLVED)
            .size();

    EnterpriseProxyService::ProxyAuthChallengeMatch match =
        Classify(auth_info, destination_url);
    EXPECT_EQ(Decision::kNotApplicable, match.decision);
    EXPECT_FALSE(match.endpoint.has_value());
    EXPECT_FALSE(identity_test_env_.IsAccessTokenRequestPending());
    ExpectDecisionHistogram(histogram_tester, Decision::kNotApplicable);

    std::vector<net::NetLogEntry> resolved_entries =
        net_log_observer_.GetEntriesWithType(
            net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RESOLVED);
    ASSERT_EQ(resolved_before + 1, resolved_entries.size());
    const base::DictValue& params = resolved_entries.back().params;
    EXPECT_EQ("not_applicable", params.FindStr("decision"));
    EXPECT_EQ(expected_failure_reason, params.FindStr("failure_reason"));
  }

  static constexpr char kDefaultProxyHost[] = "proxy1.example.com";
  static constexpr char kDefaultProxyUrl[] = "https://proxy1.example.com:443";
  static constexpr char kDefaultDestinationUrl[] =
      "https://foo.example.com/test";
  static constexpr char kDefaultPvdUrl[] =
      "https://domain1.example.com/.well-known/pvd";
  static constexpr char kStaleToken[] = "stale_token";
  static constexpr char kFreshToken[] = "fresh_token";

  void StartAuthChallenge(AuthChallengeFuture& future,
                          bool first_auth_attempt = true,
                          EnterpriseProxyService* service = nullptr) {
    EnterpriseProxyService* target = service ? service : service_.get();
    EnterpriseProxyService::ProxyAuthChallengeMatch match =
        target->ClassifyProxyAuthChallenge(
            CreateProxyAuthChallengeInfo(kDefaultProxyHost),
            GURL(kDefaultDestinationUrl), nullptr, first_auth_attempt);
    ASSERT_EQ(Decision::kNeedsCredentials, match.decision);
    EXPECT_EQ(first_auth_attempt, match.first_auth_attempt);
    target->FetchProxyAuthCredentials(std::move(match), future.GetCallback());
  }

  void ExpectResolvedOutcome(
      AuthChallengeFuture& future,
      Outcome expected_outcome,
      std::optional<std::string_view> expected_token = std::nullopt) {
    ASSERT_TRUE(future.IsReady());
    EXPECT_EQ(expected_outcome, future.Get<0>());
    if (expected_token.has_value()) {
      ASSERT_TRUE(future.Get<1>().has_value());
      EXPECT_EQ(base::UTF8ToUTF16(*expected_token),
                future.Get<1>()->password());
    } else {
      EXPECT_FALSE(future.Get<1>().has_value());
    }
  }

  void ExpectChallengeSucceedsWithToken(std::string_view token,
                                        bool first_auth_attempt = true) {
    AuthChallengeFuture future;
    StartAuthChallenge(future, first_auth_attempt);
    identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
        std::string(token), base::Time::Max());
    ExpectResolvedOutcome(future, Outcome::kSuccess, token);
  }

  void ExpectLastResolvedNetLog(
      std::string_view expected_decision,
      std::optional<std::string_view> expected_failure_reason = std::nullopt) {
    std::vector<net::NetLogEntry> resolved_entries =
        net_log_observer_.GetEntriesWithType(
            net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RESOLVED);
    ASSERT_FALSE(resolved_entries.empty());
    EXPECT_EQ(expected_decision,
              resolved_entries.back().params.FindStr("decision"));
    EXPECT_EQ(expected_failure_reason,
              resolved_entries.back().params.FindStr("failure_reason"));
  }

  std::unique_ptr<EnterpriseProxyService> CreateServiceWithMockAuth(
      MockEnterpriseNetworkAuthService& mock_auth_service) {
    EXPECT_CALL(mock_auth_service, ResolveExtraHeaders(testing::_))
        .WillRepeatedly(testing::Return(net::HttpRequestHeaders()));
    auto url_loader_callback = base::BindRepeating(
        [](network::TestURLLoaderFactory* factory)
            -> scoped_refptr<network::SharedURLLoaderFactory> {
          return factory->GetSafeWeakWrapper();
        },
        base::Unretained(&test_url_loader_factory_));
    auto mock_service = std::make_unique<EnterpriseProxyService>(
        &pref_service_, &mock_auth_service, std::move(url_loader_callback),
        net::NetLog::Get());
    EXPECT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
        kDefaultPvdUrl, kValidPvdJson1));
    return mock_service;
  }

  void ExpectMockTokenFetch(MockEnterpriseNetworkAuthService& mock_auth_service,
                            AccessTokenResult result) {
    EXPECT_CALL(mock_auth_service,
                FetchAccessToken(AuthScope::kCloudSecureGateway,
                                 GURL(kDefaultProxyUrl), testing::_))
        .WillOnce([result = std::move(result)](
                      AuthScope, const GURL&,
                      EnterpriseNetworkAuthService::AccessTokenCallback cb) {
          std::move(cb).Run(result);
        });
  }

  void ExpectAsyncMockTokenFetch(
      MockEnterpriseNetworkAuthService& mock_auth_service,
      EnterpriseNetworkAuthService::AccessTokenCallback& out_callback) {
    EXPECT_CALL(mock_auth_service,
                FetchAccessToken(AuthScope::kCloudSecureGateway,
                                 GURL(kDefaultProxyUrl), testing::_))
        .WillOnce([&out_callback](
                      AuthScope, const GURL&,
                      EnterpriseNetworkAuthService::AccessTokenCallback cb) {
          out_callback = std::move(cb);
        });
  }
};

TEST_F(EnterpriseProxyServiceAuthChallengeTest, NotProxyChallenge) {
  net::AuthChallengeInfo auth_info = CreateProxyAuthChallengeInfo();
  auth_info.is_proxy = false;
  ExpectNotApplicable(auth_info, GURL("https://foo.example.com/test"));
}

TEST_F(EnterpriseProxyServiceAuthChallengeTest, NotManagedProxy) {
  ExpectNotApplicable(CreateProxyAuthChallengeInfo("unmanaged-proxy.com"),
                      GURL("https://foo.example.com/test"));
}

TEST_F(EnterpriseProxyServiceAuthChallengeTest, NonHttpsChallenger) {
  const GURL kDestinationUrl("https://foo.example.com/test");

  // Case #1: Plain-HTTP challenger sharing host:port with an active
  // `https-connect` PvD endpoint.
  ExpectNotApplicable(
      CreateProxyAuthChallengeInfo("proxy1.example.com", 443, "", "http"),
      kDestinationUrl, "non_https_challenger");

  // Case #2: Plain-HTTP challenger carrying a disguised-error realm (even with
  // forced disguised error code enabled) cannot spoof Enterprise Proxy errors.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kEnterpriseProxyErrorHandling,
        {{kForcedDisguisedErrorCodeParamName, "502"}});
    ExpectNotApplicable(
        CreateProxyAuthChallengeInfo("proxy1.example.com", 443, "403", "http"),
        kDestinationUrl, "non_https_challenger");
  }

  // Case #3: An unauthenticated `http-connect` PvD proxy still forwards
  // traffic, and its 407 challenges return `kNotApplicable` (not
  // `kNoCredentialsNeeded`) so extensions or login UI can handle them.
  std::string unauth_http_pvd_json = kValidPvdJson2;
  base::ReplaceFirstSubstringAfterOffset(&unauth_http_pvd_json, 0,
                                         "https-connect", "http-connect");
  SetUpDomainAndSimulateResponse(kTestDomain2, unauth_http_pvd_json);
  EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());
  ExpectNotApplicable(
      CreateProxyAuthChallengeInfo("proxy2.example.com", 443, "", "http"),
      GURL("https://foo.domain2.com/test"), "non_https_challenger");

  // Case #4: An `http-connect` PvD proxy with a browser auth config is not
  // applied for traffic forwarding at all.
  std::string auth_http_pvd_json = kValidPvdJson1;
  base::ReplaceFirstSubstringAfterOffset(&auth_http_pvd_json, 0,
                                         "https-connect", "http-connect");
  SetUpDomainAndSimulateResponse(kTestDomain1, auth_http_pvd_json);
  EXPECT_TRUE(service_->GetDynamicRoutingConfig().routing_rules.empty());
  ExpectNotApplicable(
      CreateProxyAuthChallengeInfo("proxy1.example.com", 443, "", "http"),
      kDestinationUrl, "non_https_challenger");
}

TEST_F(EnterpriseProxyServiceAuthChallengeTest, InvalidDestinationUrl) {
  ExpectNotApplicable(CreateProxyAuthChallengeInfo("proxy1.example.com"),
                      GURL());
}

TEST_F(EnterpriseProxyServiceAuthChallengeTest, NoCredentialsNeeded) {
  base::HistogramTester histogram_tester;
  SetUpDomainAndSimulateResponse(kTestDomain2, kValidPvdJson2);

  EXPECT_EQ(Decision::kNoCredentialsNeeded,
            Classify(CreateProxyAuthChallengeInfo("proxy2.example.com"),
                     GURL("https://foo.domain2.com/test"))
                .decision);
  ExpectDecisionHistogram(histogram_tester, Decision::kNoCredentialsNeeded);

  // kValidPvdJson2 advertises no `google_chrome.auth` block at all. That is a
  // different misconfiguration from a route whose auth block asks for
  // something we cannot supply, and the two share a histogram bucket, so the
  // NetLog reason is the only way to tell them apart.
  auto resolved_entries = net_log_observer_.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RESOLVED);
  ASSERT_EQ(1u, resolved_entries.size());
  EXPECT_EQ("no_auth_config_advertised",
            resolved_entries[0].params.FindStr("failure_reason"));
}

TEST_F(EnterpriseProxyServiceAuthChallengeTest, DisguisedErrorRealm) {
  base::HistogramTester histogram_tester;

  EXPECT_EQ(
      Decision::kDisguisedError,
      Classify(CreateProxyAuthChallengeInfo("proxy1.example.com", 443, "403"),
               GURL("https://foo.example.com/test"))
          .decision);
  ExpectDecisionHistogram(histogram_tester, Decision::kDisguisedError);
}

// The forcing param stands in for the identity layer rejecting the account, so
// it must surface where a real rejection does: out of the credential fetch,
// leaving classification untouched.
TEST_F(EnterpriseProxyServiceAuthChallengeTest, ForcedSignInRequired) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kEnterpriseProxyErrorHandling, {{kForceSignInRequiredParamName, "true"}});

  base::HistogramTester histogram_tester;

  auto match = Classify(CreateProxyAuthChallengeInfo("proxy1.example.com"),
                        GURL("https://foo.example.com/test"));
  ASSERT_EQ(Decision::kNeedsCredentials, match.decision);

  AuthChallengeFuture future;
  service_->FetchProxyAuthCredentials(std::move(match), future.GetCallback());

  // Resolved without consulting the identity layer at all.
  EXPECT_FALSE(identity_test_env_.IsAccessTokenRequestPending());
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(Outcome::kSignInRequired, future.Get<0>());
  EXPECT_FALSE(future.Get<1>().has_value());
  ExpectFetchOutcomeHistogram(histogram_tester, Outcome::kSignInRequired);
  histogram_tester.ExpectUniqueTimeSample(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.SignInRequired",
      base::TimeDelta(), 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Success", 0);
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Failure", 0);

  auto resolved_entries = net_log_observer_.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RESOLVED);
  ASSERT_EQ(1u, resolved_entries.size());
  EXPECT_EQ("forced_sign_in_required",
            resolved_entries[0].params.FindStr("failure_reason"));
}

// Classification must be fully synchronous. The original bug reported
// `kNotApplicable` by writing through a pointer to the caller's stack local,
// which is only reachable if classification can answer after the caller has
// returned. Nothing here may start a fetch or queue a task.
TEST_F(EnterpriseProxyServiceAuthChallengeTest, ClassifyDoesNotStartAsyncWork) {
  base::HistogramTester histogram_tester;
  size_t pending_tasks_before =
      task_environment_.GetPendingMainThreadTaskCount();

  // A terminal decision must be fully resolved, and its result already
  // recorded, by the time Classify() returns -- with no run loop in between.
  EXPECT_EQ(Decision::kNotApplicable,
            Classify(CreateProxyAuthChallengeInfo("unmanaged-proxy.com"),
                     GURL("https://foo.example.com/test"))
                .decision);
  histogram_tester.ExpectBucketCount(
      "Enterprise.SecureGateway.ProxyAuthChallengeDecision",
      Decision::kNotApplicable, 1);

  // The non-terminal decision must not start the token fetch either; that
  // belongs to FetchProxyAuthCredentials(), which this test never calls.
  EXPECT_EQ(Decision::kNeedsCredentials,
            Classify(CreateProxyAuthChallengeInfo("proxy1.example.com"),
                     GURL("https://foo.example.com/test"))
                .decision);
  EXPECT_FALSE(identity_test_env_.IsAccessTokenRequestPending());
  histogram_tester.ExpectBucketCount(
      "Enterprise.SecureGateway.ProxyAuthChallengeDecision",
      Decision::kNeedsCredentials, 1);

  // Classification records the decision stage only. The fetch stage belongs to
  // FetchProxyAuthCredentials(), so its histogram must still be empty.
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchOutcome", 0);
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Success", 0);
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.SignInRequired",
      0);
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Failure", 0);

  // Neither classification may have queued anything, so dropping the
  // `kNeedsCredentials` match above is inert rather than merely survivable.
  EXPECT_EQ(pending_tasks_before,
            task_environment_.GetPendingMainThreadTaskCount());
}

TEST_F(EnterpriseProxyServiceAuthChallengeTest, CredentialFetchSuccess) {
  base::HistogramTester histogram_tester;
  pref_service_.registry()->RegisterStringPref(
      language::prefs::kAcceptLanguages, std::string());
  pref_service_.SetString(language::prefs::kAcceptLanguages, "en-US,en;q=0.9");

  auto match = Classify(CreateProxyAuthChallengeInfo("proxy1.example.com"),
                        GURL("https://foo.example.com/test"));
  ASSERT_EQ(Decision::kNeedsCredentials, match.decision);

  AuthChallengeFuture future;
  service_->FetchProxyAuthCredentials(std::move(match), future.GetCallback());

  task_environment_.FastForwardBy(base::Milliseconds(45));
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "access_token", base::Time::Max());

  EXPECT_EQ(Outcome::kSuccess, future.Get<0>());
  ExpectFetchOutcomeHistogram(histogram_tester, Outcome::kSuccess);
  histogram_tester.ExpectUniqueTimeSample(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Success",
      base::Milliseconds(45), 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.SignInRequired",
      0);
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Failure", 0);

  ASSERT_TRUE(future.Get<1>().has_value());
  EXPECT_EQ(u"access_token", future.Get<1>()->password());

  std::string expected_username =
      "X-Client-ID=test_client"
      "&X-Profile-ID=test_profile_id";
  EXPECT_EQ(base::UTF8ToUTF16(expected_username), future.Get<1>()->username());

  auto received_entries = net_log_observer_.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RECEIVED);
  ASSERT_EQ(1u, received_entries.size());
  EXPECT_EQ("https://foo.example.com/test",
            received_entries[0].params.FindStr("destination_url"));

  auto resolved_entries = net_log_observer_.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RESOLVED);
  ASSERT_EQ(1u, resolved_entries.size());
  EXPECT_EQ("token_acquired", resolved_entries[0].params.FindStr("decision"));
  EXPECT_EQ(resolved_entries[0].params.FindStr("failure_reason"), std::nullopt);
  // The classification and the terminal result must share a NetLog source.
  EXPECT_EQ(received_entries[0].source.id, resolved_entries[0].source.id);
}

TEST_F(EnterpriseProxyServiceAuthChallengeTest, CredentialFetchFailure) {
  base::HistogramTester histogram_tester;
  auto match = Classify(CreateProxyAuthChallengeInfo("proxy1.example.com"),
                        GURL("https://foo.example.com/test"));
  ASSERT_EQ(Decision::kNeedsCredentials, match.decision);

  AuthChallengeFuture future;
  service_->FetchProxyAuthCredentials(std::move(match), future.GetCallback());

  task_environment_.FastForwardBy(base::Milliseconds(60));
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromServiceUnavailable("error"));

  EXPECT_EQ(Outcome::kFailure, future.Get<0>());
  EXPECT_FALSE(future.Get<1>().has_value());
  ExpectFetchOutcomeHistogram(histogram_tester, Outcome::kFailure);
  histogram_tester.ExpectUniqueTimeSample(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Failure",
      base::Milliseconds(60), 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Success", 0);
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.SignInRequired",
      0);

  auto resolved_entries = net_log_observer_.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RESOLVED);
  ASSERT_EQ(1u, resolved_entries.size());
  EXPECT_EQ("failed", resolved_entries[0].params.FindStr("decision"));
  EXPECT_EQ("transient_error",
            resolved_entries[0].params.FindStr("failure_reason"));
}

TEST_F(EnterpriseProxyServiceAuthChallengeTest,
       SignInRequired_InvalidCredentials) {
  base::HistogramTester histogram_tester;
  auto match = Classify(CreateProxyAuthChallengeInfo("proxy1.example.com"),
                        GURL("https://foo.example.com/test"));
  ASSERT_EQ(Decision::kNeedsCredentials, match.decision);

  AuthChallengeFuture future;
  service_->FetchProxyAuthCredentials(std::move(match), future.GetCallback());

  task_environment_.FastForwardBy(base::Milliseconds(35));
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  EXPECT_EQ(Outcome::kSignInRequired, future.Get<0>());
  EXPECT_FALSE(future.Get<1>().has_value());
  ExpectFetchOutcomeHistogram(histogram_tester, Outcome::kSignInRequired);
  histogram_tester.ExpectUniqueTimeSample(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.SignInRequired",
      base::Milliseconds(35), 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Success", 0);
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Failure", 0);

  auto resolved_entries = net_log_observer_.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RESOLVED);
  ASSERT_EQ(1u, resolved_entries.size());
  EXPECT_EQ("sign_in_required", resolved_entries[0].params.FindStr("decision"));
  EXPECT_EQ("invalid_credentials",
            resolved_entries[0].params.FindStr("failure_reason"));
}

TEST_F(EnterpriseProxyServiceAuthChallengeTest,
       ShutdownDuringPendingAuthRequest) {
  base::HistogramTester histogram_tester;
  auto match = Classify(CreateProxyAuthChallengeInfo("proxy1.example.com"),
                        GURL("https://foo.example.com/test"));
  ASSERT_EQ(Decision::kNeedsCredentials, match.decision);

  AuthChallengeFuture future;
  service_->FetchProxyAuthCredentials(std::move(match), future.GetCallback());

  task_environment_.FastForwardBy(base::Milliseconds(50));
  service_->Shutdown();

  EXPECT_EQ(Outcome::kFailure, future.Get<0>());
  EXPECT_FALSE(future.Get<1>().has_value());
  ExpectFetchOutcomeHistogram(histogram_tester, Outcome::kFailure);
  histogram_tester.ExpectUniqueTimeSample(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Failure",
      base::Milliseconds(50), 1);

  auto resolved_entries = net_log_observer_.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RESOLVED);
  ASSERT_EQ(1u, resolved_entries.size());
  EXPECT_EQ("failed", resolved_entries[0].params.FindStr("decision"));
  EXPECT_EQ("service_shutdown",
            resolved_entries[0].params.FindStr("failure_reason"));
}

TEST_F(EnterpriseProxyServiceAuthChallengeTest, InapplicableProxyServer) {
  base::HistogramTester histogram_tester;

  // Configure a domain with an untrusted proxy server host not in the allowed
  // domain list.
  constexpr char kUntrustedProxyPvdJson[] = R"({
    "identifier": "domain2.example.com",
    "proxies": [
      {
        "protocol": "https-connect",
        "identity": "untrusted_proxy",
        "proxy": "https://untrusted-proxy.com:443",
        "google_chrome": {
          "auth": {
            "type": "profile_bearer_token",
            "scope": "cloud_secure_gateway"
          }
        }
      }
    ],
    "proxy-match": [
      {
        "proxies": ["untrusted_proxy"],
        "domains": ["*.untrusted-match.com"]
      }
    ]
  })";
  SetUpDomainAndSimulateResponse(kTestDomain2, kUntrustedProxyPvdJson);

  auto match = Classify(CreateProxyAuthChallengeInfo("untrusted-proxy.com"),
                        GURL("https://foo.untrusted-match.com/test"));
  ASSERT_EQ(Decision::kNeedsCredentials, match.decision);

  AuthChallengeFuture future;
  service_->FetchProxyAuthCredentials(std::move(match), future.GetCallback());

  EXPECT_EQ(Outcome::kFailure, future.Get<0>());
  EXPECT_FALSE(future.Get<1>().has_value());
  ExpectFetchOutcomeHistogram(histogram_tester, Outcome::kFailure);

  auto resolved_entries = net_log_observer_.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RESOLVED);
  ASSERT_EQ(1u, resolved_entries.size());
  EXPECT_EQ("inapplicable_server",
            resolved_entries[0].params.FindStr("failure_reason"));
}

// Regression test: destroying the service without calling Shutdown() used to
// silently drop every pending callback. Callers such as iOS treat a dropped
// callback as fatal, so the callback must still run.
TEST_F(EnterpriseProxyServiceAuthChallengeTest,
       DestructionWithoutShutdownRunsPendingCallbacks) {
  auto match = Classify(CreateProxyAuthChallengeInfo("proxy1.example.com"),
                        GURL("https://foo.example.com/test"));
  ASSERT_EQ(Decision::kNeedsCredentials, match.decision);

  AuthChallengeFuture future;
  service_->FetchProxyAuthCredentials(std::move(match), future.GetCallback());
  ASSERT_FALSE(future.IsReady());

  service_.reset();

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(Outcome::kFailure, future.Get<0>());
  EXPECT_FALSE(future.Get<1>().has_value());

  auto resolved_entries = net_log_observer_.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RESOLVED);
  ASSERT_EQ(1u, resolved_entries.size());
  EXPECT_EQ("request_destroyed",
            resolved_entries[0].params.FindStr("failure_reason"));
}

// Coalesced challenges share a single token fetch; every one of their
// callbacks must still run exactly once when the request is torn down.
TEST_F(EnterpriseProxyServiceAuthChallengeTest,
       CoalescedRequestsAllRunOnDestruction) {
  base::HistogramTester histogram_tester;
  AuthChallengeFuture first_future;
  AuthChallengeFuture second_future;

  auto first = Classify(CreateProxyAuthChallengeInfo("proxy1.example.com"),
                        GURL("https://foo.example.com/one"));
  ASSERT_EQ(Decision::kNeedsCredentials, first.decision);
  service_->FetchProxyAuthCredentials(std::move(first),
                                      first_future.GetCallback());

  task_environment_.FastForwardBy(base::Milliseconds(30));

  auto second = Classify(CreateProxyAuthChallengeInfo("proxy1.example.com"),
                         GURL("https://foo.example.com/two"));
  ASSERT_EQ(Decision::kNeedsCredentials, second.decision);
  service_->FetchProxyAuthCredentials(std::move(second),
                                      second_future.GetCallback());

  ASSERT_FALSE(first_future.IsReady());
  ASSERT_FALSE(second_future.IsReady());

  task_environment_.FastForwardBy(base::Milliseconds(70));
  service_.reset();

  EXPECT_TRUE(first_future.IsReady());
  EXPECT_TRUE(second_future.IsReady());
  EXPECT_EQ(Outcome::kFailure, first_future.Get<0>());
  EXPECT_EQ(Outcome::kFailure, second_future.Get<0>());
  histogram_tester.ExpectUniqueSample(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchOutcome",
      Outcome::kFailure, 2);
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Failure", 2);
  histogram_tester.ExpectTimeBucketCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Failure",
      base::Milliseconds(100), 1);
  histogram_tester.ExpectTimeBucketCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Failure",
      base::Milliseconds(70), 1);
}

TEST_F(EnterpriseProxyServiceAuthChallengeTest,
       CoalescedRequestsRecordIndividualSuccessLatencies) {
  base::HistogramTester histogram_tester;
  AuthChallengeFuture first_future;
  AuthChallengeFuture second_future;

  auto first = Classify(CreateProxyAuthChallengeInfo("proxy1.example.com"),
                        GURL("https://foo.example.com/one"));
  ASSERT_EQ(Decision::kNeedsCredentials, first.decision);
  service_->FetchProxyAuthCredentials(std::move(first),
                                      first_future.GetCallback());

  task_environment_.FastForwardBy(base::Milliseconds(40));

  auto second = Classify(CreateProxyAuthChallengeInfo("proxy1.example.com"),
                         GURL("https://foo.example.com/two"));
  ASSERT_EQ(Decision::kNeedsCredentials, second.decision);
  service_->FetchProxyAuthCredentials(std::move(second),
                                      second_future.GetCallback());

  task_environment_.FastForwardBy(base::Milliseconds(80));
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "coalesced_token", base::Time::Max());

  EXPECT_EQ(Outcome::kSuccess, first_future.Get<0>());
  EXPECT_EQ(Outcome::kSuccess, second_future.Get<0>());
  histogram_tester.ExpectUniqueSample(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchOutcome",
      Outcome::kSuccess, 2);
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Success", 2);
  histogram_tester.ExpectTimeBucketCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Success",
      base::Milliseconds(120), 1);
  histogram_tester.ExpectTimeBucketCount(
      "Enterprise.SecureGateway.ProxyAuthCredentialFetchLatency.Success",
      base::Milliseconds(80), 1);
}

TEST_F(EnterpriseProxyServiceAuthChallengeTest,
       IgnoresLoopbackAndLinkLocalDestinations) {
  constexpr char kCatchAllPvdJson[] = R"({
    "identifier": "domain2.example.com",
    "expires": "Wed, 21 Oct 2030 07:28:00 GMT",
    "proxies": [
      {
        "protocol": "https-connect",
        "identity": "proxy2",
        "proxy": "proxy2.example.com:443",
        "google_chrome": {
          "auth": {
            "type": "profile_bearer_token",
            "scope": "cloud_secure_gateway"
          }
        }
      }
    ],
    "proxy-match": [
      {
        "proxies": ["proxy2"]
      }
    ]
  })";
  SetPolicyDomains({});
  SetPolicyDomains({kTestDomain1, kTestDomain2});
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1));
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain2.example.com/.well-known/pvd", kCatchAllPvdJson));
  ASSERT_FALSE(service_->IsRefreshInProgress());
  ASSERT_EQ(2u, service_->GetDynamicRoutingConfig().routing_rules.size());

  // External destinations match `domain2`'s catch-all rule.
  EXPECT_EQ(Decision::kNeedsCredentials,
            Classify(CreateProxyAuthChallengeInfo("proxy2.example.com"),
                     GURL("https://other.corp.net/test"))
                .decision);

  // Loopback and link-local destinations must never match either PvD.
  ExpectNotApplicable(CreateProxyAuthChallengeInfo("proxy1.example.com"),
                      GURL("http://localhost:8080/test"));
  ExpectNotApplicable(CreateProxyAuthChallengeInfo("proxy2.example.com"),
                      GURL("http://127.0.0.1:8080/test"));
  ExpectNotApplicable(CreateProxyAuthChallengeInfo("proxy2.example.com"),
                      GURL("http://169.254.169.254/latest/meta-data/"));
}

class RecordingAccessTokenRemovalObserver
    : public signin::IdentityManager::DiagnosticsObserver {
 public:
  explicit RecordingAccessTokenRemovalObserver(
      signin::IdentityManager* identity_manager) {
    observation_.Observe(identity_manager);
  }
  ~RecordingAccessTokenRemovalObserver() override = default;

  int removal_count() const { return removal_count_; }

  void OnAccessTokenRemovedFromCache(const CoreAccountId& account_id,
                                     const signin::ScopeSet& scopes) override {
    if (scopes.contains(GaiaConstants::kSecureGatewayOAuth2Scope)) {
      ++removal_count_;
    }
  }

 private:
  int removal_count_ = 0;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::DiagnosticsObserver>
      observation_{this};
};

TEST_F(EnterpriseProxyServiceAuthChallengeTest,
       RetryAfterRejectedTokenInvalidatesCacheAndFetchesFreshToken) {
  RecordingAccessTokenRemovalObserver removal_observer(
      identity_test_env_.identity_manager());

  ExpectChallengeSucceedsWithToken(kStaleToken, /*first_auth_attempt=*/true);
  EXPECT_EQ(0, removal_observer.removal_count());

  // Proxy rejects the previously delivered token -> retry challenge must
  // invalidate the cached token and mint a fresh one.
  ExpectChallengeSucceedsWithToken(kFreshToken, /*first_auth_attempt=*/false);
  EXPECT_EQ(1, removal_observer.removal_count());

  std::vector<net::NetLogEntry> received_entries =
      net_log_observer_.GetEntriesWithType(
          net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RECEIVED);
  ASSERT_EQ(2u, received_entries.size());
  EXPECT_EQ(true, received_entries[0].params.FindBool("first_auth_attempt"));
  EXPECT_EQ(false, received_entries[1].params.FindBool("first_auth_attempt"));
}

TEST_F(
    EnterpriseProxyServiceAuthChallengeTest,
    RepeatedRejectedTokenWithinCooldownFailsClosedAndResetsAfterCooldownOrAccountChange) {
  RecordingAccessTokenRemovalObserver removal_observer(
      identity_test_env_.identity_manager());

  // Initial delivery, then first retry invalidates it and delivers a new token.
  ExpectChallengeSucceedsWithToken("token_1", /*first_auth_attempt=*/true);
  ExpectChallengeSucceedsWithToken("token_2", /*first_auth_attempt=*/false);
  EXPECT_EQ(1, removal_observer.removal_count());

  // Second retry within cooldown fails closed without invalidating or fetching.
  task_environment_.FastForwardBy(base::Seconds(10));
  {
    base::HistogramTester histogram_tester;
    AuthChallengeFuture future;
    StartAuthChallenge(future, /*first_auth_attempt=*/false);
    ExpectResolvedOutcome(future, Outcome::kFailure);
    EXPECT_EQ(1, removal_observer.removal_count());
    EXPECT_FALSE(identity_test_env_.IsAccessTokenRequestPending());
    ExpectFetchOutcomeHistogram(histogram_tester, Outcome::kFailure);
    ExpectLastResolvedNetLog("failed", "rejected_token_retry_exhausted");
  }

  // Advancing past cooldown allows a fresh invalidation retry.
  task_environment_.FastForwardBy(
      EnterpriseProxyService::kProxyAuthTokenInvalidationCooldown);
  ExpectChallengeSucceedsWithToken("token_3", /*first_auth_attempt=*/false);
  EXPECT_EQ(2, removal_observer.removal_count());

  // Account state change clears cooldown immediately so retries work without
  // waiting 30s.
  identity_test_env_.SetRefreshTokenForPrimaryAccount();
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kDefaultPvdUrl, kValidPvdJson1));
  ExpectChallengeSucceedsWithToken("token_4", /*first_auth_attempt=*/false);
}

TEST_F(EnterpriseProxyServiceAuthChallengeTest,
       RetryReturningIdenticalTokenAfterInvalidationFailsClosed) {
  ExpectChallengeSucceedsWithToken(kStaleToken, /*first_auth_attempt=*/true);

  // Retry after invalidation receives the exact same token -> fails closed.
  base::HistogramTester histogram_tester;
  AuthChallengeFuture retry_future;
  StartAuthChallenge(retry_future, /*first_auth_attempt=*/false);
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      kStaleToken, base::Time::Max());

  ExpectResolvedOutcome(retry_future, Outcome::kFailure);
  ExpectFetchOutcomeHistogram(histogram_tester, Outcome::kFailure);
  ExpectLastResolvedNetLog("failed", "same_token_after_invalidation");
}

TEST_F(EnterpriseProxyServiceAuthChallengeTest,
       ConcurrentRetryDoesNotCoalesceWithPreInvalidationFetch) {
  testing::StrictMock<MockEnterpriseNetworkAuthService> mock_auth_service;
  std::unique_ptr<EnterpriseProxyService> mock_service =
      CreateServiceWithMockAuth(mock_auth_service);

  // Step 1: Seed `last_delivered_token` with `kStaleToken`.
  ExpectMockTokenFetch(mock_auth_service, kStaleToken);
  {
    AuthChallengeFuture future;
    StartAuthChallenge(future, /*first_auth_attempt=*/true, mock_service.get());
    ExpectResolvedOutcome(future, Outcome::kSuccess, kStaleToken);
  }

  // Step 2: Start normal fetch #1 (in-flight), then arrive with retry #1
  // (invalidates `kStaleToken` and starts separate fetch #2), then arrive with
  // retry #2 and normal #2 (both coalesce onto retry fetch #2 without
  // triggering another invalidation or hitting cooldown).
  EnterpriseNetworkAuthService::AccessTokenCallback pre_invalidation_cb;
  EnterpriseNetworkAuthService::AccessTokenCallback retry_cb;
  {
    testing::InSequence seq;
    ExpectAsyncMockTokenFetch(mock_auth_service, pre_invalidation_cb);
    EXPECT_CALL(
        mock_auth_service,
        InvalidateAccessToken(AuthScope::kCloudSecureGateway, kStaleToken));
    ExpectAsyncMockTokenFetch(mock_auth_service, retry_cb);
  }

  AuthChallengeFuture pre_invalidation_future;
  StartAuthChallenge(pre_invalidation_future, /*first_auth_attempt=*/true,
                     mock_service.get());
  ASSERT_TRUE(pre_invalidation_cb);

  AuthChallengeFuture retry_future_1;
  StartAuthChallenge(retry_future_1, /*first_auth_attempt=*/false,
                     mock_service.get());
  ASSERT_TRUE(retry_cb);

  AuthChallengeFuture retry_future_2;
  StartAuthChallenge(retry_future_2, /*first_auth_attempt=*/false,
                     mock_service.get());

  AuthChallengeFuture post_invalidation_normal_future;
  StartAuthChallenge(post_invalidation_normal_future,
                     /*first_auth_attempt=*/true, mock_service.get());

  // Completing pre-invalidation fetch #1 resolves only the original normal
  // request.
  std::move(pre_invalidation_cb).Run(kStaleToken);
  ExpectResolvedOutcome(pre_invalidation_future, Outcome::kSuccess,
                        kStaleToken);
  EXPECT_FALSE(retry_future_1.IsReady());
  EXPECT_FALSE(retry_future_2.IsReady());
  EXPECT_FALSE(post_invalidation_normal_future.IsReady());

  // Completing invalidation-retry fetch #2 delivers `kFreshToken` to both
  // concurrent retries and the post-invalidation normal request.
  std::move(retry_cb).Run(kFreshToken);
  ExpectResolvedOutcome(retry_future_1, Outcome::kSuccess, kFreshToken);
  ExpectResolvedOutcome(retry_future_2, Outcome::kSuccess, kFreshToken);
  ExpectResolvedOutcome(post_invalidation_normal_future, Outcome::kSuccess,
                        kFreshToken);

  mock_service->Shutdown();
}

TEST_F(
    EnterpriseProxyServiceAuthChallengeTest,
    ConcurrentRetryCompletingBeforePreInvalidationFetchDoesNotOverwriteToken) {
  testing::StrictMock<MockEnterpriseNetworkAuthService> mock_auth_service;
  std::unique_ptr<EnterpriseProxyService> mock_service =
      CreateServiceWithMockAuth(mock_auth_service);

  // Step 1: Seed `last_delivered_token` with `kStaleToken`.
  ExpectMockTokenFetch(mock_auth_service, kStaleToken);
  {
    AuthChallengeFuture future;
    StartAuthChallenge(future, /*first_auth_attempt=*/true, mock_service.get());
    ExpectResolvedOutcome(future, Outcome::kSuccess, kStaleToken);
  }

  // Step 2: Start normal fetch #1 and retry fetch #2 within the same MOCK_TIME
  // tick, then complete retry fetch #2 BEFORE pre-invalidation fetch #1.
  EnterpriseNetworkAuthService::AccessTokenCallback pre_invalidation_cb;
  EnterpriseNetworkAuthService::AccessTokenCallback retry_cb;
  {
    testing::InSequence seq;
    ExpectAsyncMockTokenFetch(mock_auth_service, pre_invalidation_cb);
    EXPECT_CALL(
        mock_auth_service,
        InvalidateAccessToken(AuthScope::kCloudSecureGateway, kStaleToken));
    ExpectAsyncMockTokenFetch(mock_auth_service, retry_cb);
  }

  AuthChallengeFuture pre_invalidation_future;
  StartAuthChallenge(pre_invalidation_future, /*first_auth_attempt=*/true,
                     mock_service.get());
  ASSERT_TRUE(pre_invalidation_cb);

  AuthChallengeFuture retry_future;
  StartAuthChallenge(retry_future, /*first_auth_attempt=*/false,
                     mock_service.get());
  ASSERT_TRUE(retry_cb);

  // Retry completes first with `kFreshToken`, then the superseded
  // pre-invalidation fetch completes with `kStaleToken` within the same tick.
  std::move(retry_cb).Run(kFreshToken);
  ExpectResolvedOutcome(retry_future, Outcome::kSuccess, kFreshToken);

  std::move(pre_invalidation_cb).Run(kStaleToken);
  ExpectResolvedOutcome(pre_invalidation_future, Outcome::kSuccess,
                        kStaleToken);

  // Step 3: After cooldown expires, a subsequent retry must evict `kFreshToken`
  // (proving the stale pre-invalidation fetch did not overwrite
  // `last_delivered_token`).
  task_environment_.FastForwardBy(
      EnterpriseProxyService::kProxyAuthTokenInvalidationCooldown);
  {
    testing::InSequence seq;
    EXPECT_CALL(
        mock_auth_service,
        InvalidateAccessToken(AuthScope::kCloudSecureGateway, kFreshToken));
    ExpectMockTokenFetch(mock_auth_service, "token_3");
  }
  {
    AuthChallengeFuture next_retry_future;
    StartAuthChallenge(next_retry_future, /*first_auth_attempt=*/false,
                       mock_service.get());
    ExpectResolvedOutcome(next_retry_future, Outcome::kSuccess, "token_3");
  }

  mock_service->Shutdown();
}

TEST_F(EnterpriseProxyServiceAuthChallengeTest,
       RetrySignInRequiredDoesNotTriggerCooldownOrRedundantInvalidation) {
  testing::StrictMock<MockEnterpriseNetworkAuthService> mock_auth_service;
  std::unique_ptr<EnterpriseProxyService> mock_service =
      CreateServiceWithMockAuth(mock_auth_service);

  // Step 1: Seed `last_delivered_token` with `kStaleToken`.
  ExpectMockTokenFetch(mock_auth_service, kStaleToken);
  {
    AuthChallengeFuture future;
    StartAuthChallenge(future, /*first_auth_attempt=*/true, mock_service.get());
    ExpectResolvedOutcome(future, Outcome::kSuccess, kStaleToken);
  }

  // Step 2: First retry invalidates `kStaleToken` once and fails with
  // `kInvalidCredentials` -> `kSignInRequired`.
  EXPECT_CALL(
      mock_auth_service,
      InvalidateAccessToken(AuthScope::kCloudSecureGateway, kStaleToken));
  ExpectMockTokenFetch(mock_auth_service,
                       base::unexpected(TokenFetchError::kInvalidCredentials));
  {
    AuthChallengeFuture future;
    StartAuthChallenge(future, /*first_auth_attempt=*/false,
                       mock_service.get());
    ExpectResolvedOutcome(future, Outcome::kSignInRequired);
  }

  // Step 3: Immediate follow-up retry within cooldown still surfaces
  // `kSignInRequired` and does not re-invalidate (enforced by StrictMock).
  ExpectMockTokenFetch(mock_auth_service,
                       base::unexpected(TokenFetchError::kInvalidCredentials));
  {
    base::HistogramTester histogram_tester;
    AuthChallengeFuture future;
    StartAuthChallenge(future, /*first_auth_attempt=*/false,
                       mock_service.get());
    ExpectResolvedOutcome(future, Outcome::kSignInRequired);
    ExpectFetchOutcomeHistogram(histogram_tester, Outcome::kSignInRequired);
    ExpectLastResolvedNetLog("sign_in_required", "invalid_credentials");
  }

  // A subsequent retry still within cooldown also remains `kSignInRequired`
  // without re-arming cooldown or re-invalidating.
  task_environment_.FastForwardBy(base::Seconds(5));
  ExpectMockTokenFetch(mock_auth_service,
                       base::unexpected(TokenFetchError::kInvalidCredentials));
  {
    AuthChallengeFuture future;
    StartAuthChallenge(future, /*first_auth_attempt=*/false,
                       mock_service.get());
    ExpectResolvedOutcome(future, Outcome::kSignInRequired);
  }

  mock_service->Shutdown();
}

TEST_F(EnterpriseProxyServiceAuthChallengeTest,
       RetryWithoutRecordedTokenActsAsNormalFetchAndDoesNotArmCooldown) {
  RecordingAccessTokenRemovalObserver removal_observer(
      identity_test_env_.identity_manager());

  // Initial delivery seeds `last_delivered_token`.
  ExpectChallengeSucceedsWithToken(kStaleToken, /*first_auth_attempt=*/true);
  EXPECT_EQ(0, removal_observer.removal_count());

  // Policy reload triggers `RecreateProvisioningDomainManagers()`, clearing
  // `proxy_auth_retry_states_` before the proxy's 407 retry arrives.
  SetPolicyDomains({});
  SetPolicyDomains({kTestDomain1});
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      kDefaultPvdUrl, kValidPvdJson1));

  // Retry with no recorded token acts as a normal fetch: nothing to invalidate,
  // records the delivered token, and does not arm cooldown.
  ExpectChallengeSucceedsWithToken(kStaleToken, /*first_auth_attempt=*/false);
  EXPECT_EQ(0, removal_observer.removal_count());

  // An immediate follow-up 407 retry must still invalidate `kStaleToken` and
  // mint `kFreshToken` rather than failing closed on cooldown.
  ExpectChallengeSucceedsWithToken(kFreshToken, /*first_auth_attempt=*/false);
  EXPECT_EQ(1, removal_observer.removal_count());
}

// Fixture for a service that embeds the browser user agent in proxy
// credentials, as on iOS.
class EnterpriseProxyServiceUserAgentTest
    : public EnterpriseProxyServiceAuthChallengeTest {
 protected:
  EnterpriseProxyServiceUserAgentTest() { user_agent_ = kUserAgent; }
};

// Tests that the user agent is appended to the Basic auth username as
// `x-user-agent`, URL-escaped with spaces as "+", which Secure Gateway decodes
// back to the original value.
TEST_F(EnterpriseProxyServiceUserAgentTest, CredentialsEmbedUserAgent) {
  EnterpriseProxyService::ProxyAuthChallengeMatch match =
      Classify(CreateProxyAuthChallengeInfo("proxy1.example.com"),
               GURL("https://foo.example.com/test"));
  ASSERT_EQ(Decision::kNeedsCredentials, match.decision);

  AuthChallengeFuture future;
  service_->FetchProxyAuthCredentials(std::move(match), future.GetCallback());
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "access_token", base::Time::Max());

  ASSERT_TRUE(future.Get<1>().has_value());
  EXPECT_EQ(
      u"X-Client-ID=test_client&X-Profile-ID=test_profile_id&x-user-agent="
      u"Mozilla%2F5.0+(iPhone%3B+CPU)+CriOS%2F1.0",
      future.Get<1>()->username());
}

// Tests that a PvD `X-User-Agent` entry is replaced by a single lowercase
// `x-user-agent` entry carrying the browser user agent, since Secure Gateway
// matches the key case-sensitively and reads only its first occurrence.
TEST_F(EnterpriseProxyServiceUserAgentTest, CredentialsReplacePvdUserAgent) {
  constexpr char kPvdUserAgentJson[] = R"({
    "identifier": "domain2.example.com",
    "proxies": [
      {
        "protocol": "https-connect",
        "identity": "proxy2",
        "proxy": "proxy2.example.com:443",
        "google_chrome": {
          "auth": {
            "type": "profile_bearer_token",
            "scope": "cloud_secure_gateway"
          },
          "extra_headers": [
            {
              "key": "X-User-Agent",
              "value": "pvd_user_agent",
              "type": "constant"
            }
          ]
        }
      }
    ],
    "proxy-match": [
      {
        "proxies": ["proxy2"],
        "domains": ["*.example.com"]
      }
    ]
  })";
  SetUpDomainAndSimulateResponse(kTestDomain2, kPvdUserAgentJson);

  EnterpriseProxyService::ProxyAuthChallengeMatch match =
      Classify(CreateProxyAuthChallengeInfo("proxy2.example.com"),
               GURL("https://foo.example.com/test"));
  ASSERT_EQ(Decision::kNeedsCredentials, match.decision);

  AuthChallengeFuture future;
  service_->FetchProxyAuthCredentials(std::move(match), future.GetCallback());
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "access_token", base::Time::Max());

  ASSERT_TRUE(future.Get<1>().has_value());
  EXPECT_EQ(u"x-user-agent=Mozilla%2F5.0+(iPhone%3B+CPU)+CriOS%2F1.0",
            future.Get<1>()->username());
}

TEST_F(EnterpriseProxyServiceTest, DynamicRoutingOverlayProviderLifecycle) {
  CreateService();
  proxy_config::DynamicRoutingOverlayProvider* provider = service_.get();
  MockDynamicRoutingOverlayObserver overlay_observer(provider);

  testing::InSequence seq;
  EXPECT_CALL(overlay_observer, OnDynamicRoutingOverlayChanged())
      .WillOnce([&] {
        EXPECT_TRUE(provider->GetDynamicRoutingConfig().is_update_in_progress);
      })
      .WillOnce([&] {
        const net::ProxyConfig::DynamicRoutingConfig cfg =
            provider->GetDynamicRoutingConfig();
        EXPECT_FALSE(cfg.is_update_in_progress);
        EXPECT_EQ(1u, cfg.routing_rules.size());
      })
      .WillOnce([&] {
        const net::ProxyConfig::DynamicRoutingConfig cfg =
            provider->GetDynamicRoutingConfig();
        EXPECT_FALSE(cfg.is_update_in_progress);
        EXPECT_TRUE(cfg.routing_rules.empty());
      });

  SetPolicyDomains({kTestDomain2});
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain2.example.com/.well-known/pvd", kValidPvdJson2);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));

  SetPolicyDomains({});

  EXPECT_TRUE(overlay_observer.IsObserving());
  service_->Shutdown();
  EXPECT_EQ(1, overlay_observer.destroyed_count());
  EXPECT_FALSE(overlay_observer.IsObserving());

  // Destroying the service after Shutdown() must not double-notify.
  service_.reset();
  EXPECT_EQ(1, overlay_observer.destroyed_count());
}

TEST_F(EnterpriseProxyServiceTest,
       ObserversNotifiedOnDestructionWithoutShutdown) {
  class ServiceDestructionObserver : public EnterpriseProxyService::Observer {
   public:
    explicit ServiceDestructionObserver(EnterpriseProxyService* service) {
      observation_.Observe(service);
    }
    bool IsObserving() const { return observation_.IsObserving(); }
    bool destroyed_called() const { return destroyed_called_; }
    void OnDynamicProxyConfigsStatusChanged() override {}
    void OnEnterpriseProxyServiceDestroyed() override {
      destroyed_called_ = true;
      observation_.Reset();
    }

   private:
    bool destroyed_called_ = false;
    base::ScopedObservation<EnterpriseProxyService,
                            EnterpriseProxyService::Observer>
        observation_{this};
  };

  CreateService();
  ServiceDestructionObserver service_observer(service_.get());
  MockDynamicRoutingOverlayObserver overlay_observer(service_.get());

  EXPECT_TRUE(service_observer.IsObserving());
  EXPECT_TRUE(overlay_observer.IsObserving());
  service_.reset();
  EXPECT_TRUE(service_observer.destroyed_called());
  EXPECT_FALSE(service_observer.IsObserving());
  EXPECT_EQ(1, overlay_observer.destroyed_count());
  EXPECT_FALSE(overlay_observer.IsObserving());
}

class EnterpriseProxyServiceIsolatedModeTest
    : public EnterpriseProxyServiceAuthChallengeTest,
      public testing::WithParamInterface<bool> {
 protected:
  EnterpriseProxyServiceIsolatedModeTest() { is_isolated_mode_ = GetParam(); }
};

TEST_P(EnterpriseProxyServiceIsolatedModeTest,
       PvdFetchExpandsIsIsolatedModePlaceholder) {
  base::ListValue extra_headers;
  extra_headers.Append(base::DictValue()
                           .Set("key", "x-is-isolated-mode")
                           .Set("value", "${is_isolated_mode}"));

  base::ListValue policy_domains;
  policy_domains.Append(CreateDomainPolicyEntry(
      kTestDomain2, "profile_bearer_token", "cloud_secure_gateway",
      std::move(extra_headers)));
  pref_service_.SetList(kProxyProvisioningDomains, std::move(policy_domains));

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "bearer_token_abc", base::Time::Max());

  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  const network::ResourceRequest& request =
      test_url_loader_factory_.GetPendingRequest(0)->request;
  EXPECT_EQ(GetParam() ? "true" : "false",
            request.headers.GetHeader("x-is-isolated-mode").value_or(""));

  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain2.example.com/.well-known/pvd", kValidPvdJson2));
  ASSERT_FALSE(service_->IsRefreshInProgress());
  ASSERT_EQ(1u, service_->GetProvisioningDomainConfigs().size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid,
            service_->GetProvisioningDomainConfigs()[0].state);
}

TEST_P(EnterpriseProxyServiceIsolatedModeTest,
       CredentialsExpandIsIsolatedModePlaceholder) {
  constexpr char kPvdIsolatedModeJson[] = R"({
    "identifier": "domain2.example.com",
    "proxies": [
      {
        "protocol": "https-connect",
        "identity": "proxy2",
        "proxy": "proxy2.example.com:443",
        "google_chrome": {
          "auth": {
            "type": "profile_bearer_token",
            "scope": "cloud_secure_gateway"
          },
          "extra_headers": [
            {
              "key": "x-is-isolated-mode",
              "value": "${is_isolated_mode}",
              "type": "variable"
            }
          ]
        }
      }
    ],
    "proxy-match": [
      {
        "proxies": ["proxy2"],
        "domains": ["*.example.com"]
      }
    ]
  })";

  SetUpDomainAndSimulateResponse(kTestDomain2, kPvdIsolatedModeJson);
  EnterpriseProxyService::ProxyAuthChallengeMatch match =
      Classify(CreateProxyAuthChallengeInfo("proxy2.example.com"),
               GURL("https://foo.example.com/test"));
  ASSERT_EQ(Decision::kNeedsCredentials, match.decision);

  AuthChallengeFuture future;
  service_->FetchProxyAuthCredentials(std::move(match), future.GetCallback());
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "access_token", base::Time::Max());

  ASSERT_TRUE(future.Get<1>().has_value());
  EXPECT_EQ(
      GetParam() ? u"x-is-isolated-mode=true" : u"x-is-isolated-mode=false",
      future.Get<1>()->username());
}

INSTANTIATE_TEST_SUITE_P(All,
                         EnterpriseProxyServiceIsolatedModeTest,
                         testing::Bool());

TEST_F(EnterpriseProxyServiceTest, IsolatedModeSkipsPrefCacheReadAndWrite) {
  // First, populate the pref cache from a regular profile.
  CreateService();
  SetPolicyDomains({kTestDomain1});
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", kValidPvdJson1));
  ASSERT_FALSE(service_->IsRefreshInProgress());
  ASSERT_FALSE(service_->GetDynamicRoutingConfig().routing_rules.empty());

  const base::DictValue regular_cache =
      pref_service_.GetDict(kProvisioningDomainProxyConfigs).Clone();
  ASSERT_EQ(1u, regular_cache.size());

  // Tear down the regular service and spin up an Isolated Mode service sharing
  // the same PrefService (simulating OTR OverlayUserPrefStore fallthrough).
  service_.reset();
  auth_service_ = std::make_unique<EnterpriseNetworkAuthService>(
      identity_test_env_.identity_manager(), &pref_service_,
      &profile_id_service_, version_info::Channel::UNKNOWN,
      base::NullCallback(), /*is_isolated_mode=*/true);
  CreateService();

  // Even before the fetch completes, Isolated Mode must not restore the
  // regular profile's cached routing rules.
  EXPECT_TRUE(service_->GetDynamicRoutingConfig().routing_rules.empty());

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain1.example.com/.well-known/pvd", "", net::HTTP_FORBIDDEN));
  ASSERT_FALSE(service_->IsRefreshInProgress());

  // After a failed initial fetch, Isolated Mode still has no routing rules and
  // has not modified the pref cache.
  EXPECT_TRUE(service_->GetDynamicRoutingConfig().routing_rules.empty());
  EXPECT_EQ(regular_cache,
            pref_service_.GetDict(kProvisioningDomainProxyConfigs));

  // Changing policy to a different domain and completing a valid fetch must
  // neither prune the existing entry nor write the new entry to the cache.
  SetPolicyDomains({kTestDomain2});
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));
  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      "https://domain2.example.com/.well-known/pvd", kValidPvdJson2));
  ASSERT_FALSE(service_->IsRefreshInProgress());

  ASSERT_EQ(1u, service_->GetProvisioningDomainConfigs().size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kValid,
            service_->GetProvisioningDomainConfigs()[0].state);
  EXPECT_FALSE(service_->GetDynamicRoutingConfig().routing_rules.empty());
  EXPECT_EQ(regular_cache,
            pref_service_.GetDict(kProvisioningDomainProxyConfigs));
}

TEST_F(EnterpriseProxyServiceTest,
       EvictsStaleRoutesAndPrefCacheOnUnauthorizedAccount) {
#if !BUILDFLAG(IS_CHROMEOS)
  // 1. Live sign-out clears active routes, evicts the persisted pref cache,
  // flushes active proxy state, and leaves zero routes on subsequent startup.
  SetUpActiveService({kTestDomain1}, {{kTestDomain1, kValidPvdJson1}});
  EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());
  EXPECT_EQ(1u, pref_service_.GetDict(kProvisioningDomainProxyConfigs).size());

  identity_test_env_.ClearPrimaryAccount();

  EXPECT_FALSE(service_->IsRefreshInProgress());
  EXPECT_TRUE(service_->GetDynamicRoutingConfig().routing_rules.empty());
  ASSERT_EQ(1u, service_->GetProvisioningDomainConfigs().size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedBlocked,
            service_->GetProvisioningDomainConfigs()[0].state);
  EXPECT_TRUE(pref_service_.GetDict(kProvisioningDomainProxyConfigs).empty());
  ExpectSingleFlushAndClear({kProxy1Origin});

  service_.reset();
  CreateService();
  EXPECT_TRUE(service_->GetDynamicRoutingConfig().routing_rules.empty());
  service_.reset();
#endif  // !BUILDFLAG(IS_CHROMEOS)

  SetPolicyDomains({kTestDomain1}, /*use_oauth=*/true);
  auto verify_startup_evicts_cache = [&]() {
    service_.reset();
    SeedCachedConfigForDomain(kTestDomain1, kValidPvdJson1, /*use_oauth=*/true);
    CreateService();
    EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());
    EXPECT_TRUE(service_->IsRefreshInProgress());
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !service_->IsRefreshInProgress(); }));
    EXPECT_TRUE(service_->GetDynamicRoutingConfig().routing_rules.empty());
    EXPECT_TRUE(pref_service_.GetDict(kProvisioningDomainProxyConfigs).empty());
    // Cold startup held traffic paused until the initial refresh failed, so no
    // proxied connections existed and no spurious flush should fire.
    EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
  };

  // 2. Signed-out startup with leftover disk cache clears stale routes and
  // evicts the pref cache entry without triggering a spurious startup flush.
  verify_startup_evicts_cache();

  // 3. Startup with an unmanaged consumer account similarly evicts leftover
  // cached routes without triggering a spurious startup flush.
  SetUpPrimaryAccount("user@gmail.com", /*hosted_domain=*/"");
  verify_startup_evicts_cache();
}

TEST_F(EnterpriseProxyServiceTest,
       EvictsStaleRoutesAndPrefCacheOnPermanentFailure) {
  SetPolicyDomains({kTestDomain1}, /*use_oauth=*/false);
  SeedCachedConfigForDomain(kTestDomain1, kValidPvdJson1, /*use_oauth=*/false);
  CreateService();
  EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());
  EXPECT_EQ(1u, pref_service_.GetDict(kProvisioningDomainProxyConfigs).size());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));

  ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
      GURL("https://" + std::string(kTestDomain1) + "/.well-known/pvd"),
      network::URLLoaderCompletionStatus(net::ERR_INVALID_URL),
      network::mojom::URLResponseHead::New(), ""));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));

  ASSERT_EQ(1u, service_->GetProvisioningDomainConfigs().size());
  EXPECT_EQ(ProvisioningDomainProxyConfig::State::kFailedPermanent,
            service_->GetProvisioningDomainConfigs()[0].state);
  EXPECT_TRUE(service_->GetDynamicRoutingConfig().routing_rules.empty());
  EXPECT_TRUE(pref_service_.GetDict(kProvisioningDomainProxyConfigs).empty());
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(EnterpriseProxyServiceAuthChallengeTest,
       SignOutCancelsInFlightProxyAuthRequestAndFlushes) {
  // 1. Sign-out while `signin::AccessTokenFetcher` is pending resolves with
  // `kSignInRequired` (`no_primary_account`) and flushes active proxy state.
  flushed_proxy_origin_batches_.clear();
  std::unique_ptr<AuthChallengeFuture> future1 =
      StartPendingAuthChallenge("https://foo.example.com/test");
  ASSERT_TRUE(identity_test_env_.IsAccessTokenRequestPending());
  identity_test_env_.ClearPrimaryAccount();

  ASSERT_TRUE(future1->IsReady());
  EXPECT_EQ(Outcome::kSignInRequired, future1->Get<0>());
  EXPECT_FALSE(future1->Get<1>().has_value());
  ExpectSingleFlushAndClear({kProxy1Origin});

  // 2. Removing the primary account while keeping tokens (so
  // `AccountManagedStatusFinder` stays pending rather than observing a token
  // removal) cancels the finder via `TakePendingTokenFetchCallbacks()`
  // (`canceled` -> `kFailure`) and flushes active proxy state.
  SimulatePvdResponse(kTestDomain1, kValidPvdJson1);
  identity_test_env_.MakePrimaryAccountAvailable("user2@custom-domain.com",
                                                 signin::ConsentLevel::kSignin);
  SimulatePvdResponse(kTestDomain1, kValidPvdJson1);
  flushed_proxy_origin_batches_.clear();

  std::unique_ptr<AuthChallengeFuture> future2 =
      StartPendingAuthChallenge("https://foo.example.com/test2");
  RemovePrimaryAccountButKeepTokens();

  ASSERT_TRUE(future2->IsReady());
  EXPECT_EQ(Outcome::kFailure, future2->Get<0>());
  EXPECT_FALSE(future2->Get<1>().has_value());

  std::vector<net::NetLogEntry> resolved_entries =
      net_log_observer_.GetEntriesWithType(
          net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RESOLVED);
  ASSERT_EQ(2u, resolved_entries.size());
  EXPECT_EQ("no_primary_account",
            *resolved_entries[0].params.FindStr("failure_reason"));
  EXPECT_EQ("canceled", *resolved_entries[1].params.FindStr("failure_reason"));
  ExpectSingleFlushAndClear({kProxy1Origin});
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(EnterpriseProxyServiceTest,
       TokenUpdatesRefreshWithoutFlushingProxyState) {
  SetUpActiveService({kTestDomain1}, {{kTestDomain1, kValidPvdJson1}});
  const CoreAccountId primary_id = GetPrimaryAccountId();

  // Routine refresh-token updates and `OnRefreshTokensLoaded` refresh PvD
  // without flushing active proxy connections.
  identity_test_env_.SetRefreshTokenForAccount(primary_id);
  CompleteOAuthPvdRefresh("token_2", {{kTestDomain1, kValidPvdJson1}});
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());

  auth_service_->OnRefreshTokensLoaded();
  CompleteOAuthPvdRefresh("token_3", {{kTestDomain1, kValidPvdJson1}});
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
}

TEST_F(EnterpriseProxyServiceTest,
       PersistentAuthErrorFlushesProxyStateAndRecoveryRefreshesWithoutFlush) {
  SetUpActiveService({kTestDomain1}, {{kTestDomain1, kValidPvdJson1}});
  const CoreAccountId primary_id = GetPrimaryAccountId();

  // Entering a persistent auth error pauses traffic and flushes active proxy
  // endpoints upfront before refreshing into `kFailedBlocked`.
  defer_flush_completion_ = true;
  TriggerPersistentAuthError(primary_id);
  ExpectDeferredFlushInProgress({kProxy1Origin});

  defer_flush_completion_ = false;
  CompleteNextDeferredFlush();
  EXPECT_FALSE(service_->IsRefreshInProgress());
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());

  // Recovering from the persistent auth error refreshes PvD without flushing.
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_id, GoogleServiceAuthError::AuthErrorNone());
  CompleteOAuthPvdRefresh("token_2", {{kTestDomain1, kValidPvdJson1}});
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(EnterpriseProxyServiceTest,
       PrimaryAccountChangeKeepsPauseDuringFlushAndGatesConcurrentEvents) {
  SetUpActiveService({kTestDomain1}, {{kTestDomain1, kValidPvdJson1}});

  // 1. Sign-out mid-refresh cancels the in-flight HTTP fetch, keeps network
  // traffic paused across the deferred flush without an intermediate unpause,
  // and gates concurrent token, network, manual, and policy events until
  // `CloseAllConnections()` completes.
  service_->ForceRefreshAllConfigs();
  ASSERT_TRUE(service_->IsRefreshInProgress());
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "token_in_flight", base::Time::Max());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());

  MockDynamicRoutingOverlayObserver overlay_observer(service_.get());
  EXPECT_CALL(overlay_observer, OnDynamicRoutingOverlayChanged()).Times(0);

  defer_flush_completion_ = true;
  identity_test_env_.ClearPrimaryAccount();

  ExpectDeferredFlushInProgress({kProxy1Origin});
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());

  auth_service_->OnRefreshTokensLoaded();
  net::NetworkChangeNotifier::NotifyObserversOfNetworkChangeForTests(
      net::NetworkChangeNotifier::CONNECTION_WIFI);
  service_->ForceRefreshAllConfigs();
  SetPolicyDomains({kTestDomain1, kTestDomain2}, /*use_oauth=*/false);
  RunPendingTasks();
  EXPECT_TRUE(service_->IsRefreshInProgress());
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
  testing::Mock::VerifyAndClearExpectations(&overlay_observer);

  // Completing the flush applies the deferred policy update cleanly without a
  // redundant second flush.
  EXPECT_CALL(overlay_observer, OnDynamicRoutingOverlayChanged())
      .Times(testing::AtLeast(1));
  defer_flush_completion_ = false;
  CompleteNextDeferredFlush();
  SimulatePvdResponsesAndWait(
      {{kTestDomain1, kValidPvdJson1}, {kTestDomain2, kValidPvdJson2}});
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
  testing::Mock::VerifyAndClearExpectations(&overlay_observer);

  // 2. Multi-domain mid-refresh primary-account sign-in flushes the union of
  // previously committed authenticated endpoints (`kProxy1Origin`) and newly
  // fetched live authenticated endpoints (`kProxy1UpdatedOrigin`), while
  // skipping unauthenticated endpoints (`kProxy2Origin`) and keeping traffic
  // paused while cancelling the remaining in-flight fetch.
  service_->ForceRefreshAllConfigs();
  ASSERT_EQ(2, test_url_loader_factory_.NumPending());
  SimulatePvdResponse(kTestDomain1, kValidPvdJson1UpdatedWithAuth);
  EXPECT_TRUE(service_->IsRefreshInProgress());

  EXPECT_CALL(overlay_observer, OnDynamicRoutingOverlayChanged()).Times(0);
  defer_flush_completion_ = true;
  identity_test_env_.MakePrimaryAccountAvailable("user2@managed.com",
                                                 signin::ConsentLevel::kSignin);
  ExpectDeferredFlushInProgress({kProxy1Origin, kProxy1UpdatedOrigin});
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
  testing::Mock::VerifyAndClearExpectations(&overlay_observer);

  EXPECT_CALL(overlay_observer, OnDynamicRoutingOverlayChanged())
      .Times(testing::AtLeast(1));
  defer_flush_completion_ = false;
  CompleteNextDeferredFlush();
  SimulatePvdResponsesAndWait(
      {{kTestDomain1, kValidPvdJson1}, {kTestDomain2, kValidPvdJson2}});
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
}

TEST_F(EnterpriseProxyServiceTest,
       SignOutMidTokenFetchKeepsPauseAndFlushesOnce) {
  // Sign in as an account with unknown managed status and seed a cached config
  // so startup restores an active route while blocking inside
  // `AccountManagedStatusFinder` (canceled via
  // `TakePendingTokenFetchCallbacks()` rather than token removal).
  identity_test_env_.MakePrimaryAccountAvailable("user@custom-domain.com",
                                                 signin::ConsentLevel::kSignin);
  SetPolicyDomains({kTestDomain1}, /*use_oauth=*/true);
  SeedCachedConfigForDomain(kTestDomain1, kValidPvdJson1, /*use_oauth=*/true);
  CreateService();
  RunPendingTasks();
  ASSERT_TRUE(service_->IsRefreshInProgress());
  ASSERT_EQ(1u, auth_service_->GetPendingTokenFetchCountForTesting());

  // Removing the primary account while keeping tokens must NOT prematurely
  // unpause traffic or dispatch a duplicate flush before the upfront account
  // flush completes.
  MockDynamicRoutingOverlayObserver overlay_observer(service_.get());
  EXPECT_CALL(overlay_observer, OnDynamicRoutingOverlayChanged()).Times(0);

  defer_flush_completion_ = true;
  RemovePrimaryAccountButKeepTokens();
  ExpectDeferredFlushInProgress({kProxy1Origin});
  testing::Mock::VerifyAndClearExpectations(&overlay_observer);

  CompleteDeferredFlushAndExpectEmptyUnpaused(overlay_observer);
}

TEST_F(EnterpriseProxyServiceTest,
       PrimaryAccountChangeSupersedingPostRefreshFlushUnpausesOnEmptyPolicy) {
  SetUpActiveService({kTestDomain1}, {{kTestDomain1, kValidPvdJson1}},
                     /*use_oauth=*/false);

  // Trigger a deferred post-refresh flush so `active_flush_reason_`
  // (`FlushReason::kPostRefresh`) holds the active network pause.
  defer_flush_completion_ = true;
  service_->ForceRefreshAllConfigs();
  SimulatePvdResponse(kTestDomain1, kValidPvdJson1UpdatedWithAuth);
  ExpectDeferredFlushInProgress({kProxy1Origin});

  // A primary-account change supersedes the post-refresh flush without
  // unpausing traffic, then an empty policy update arrives mid-account-flush.
  MockDynamicRoutingOverlayObserver overlay_observer(service_.get());
  EXPECT_CALL(overlay_observer, OnDynamicRoutingOverlayChanged()).Times(0);
  identity_test_env_.ClearPrimaryAccount();
  ExpectDeferredFlushInProgress({kProxy1UpdatedOrigin},
                                /*expected_pending_flushes=*/2u);

  SetPolicyDomains({});
  // Completing the invalidated post-refresh flush callback is a no-op.
  CompleteNextDeferredFlush();
  EXPECT_TRUE(service_->IsRefreshInProgress());
  testing::Mock::VerifyAndClearExpectations(&overlay_observer);

  // Completing the account flush applies the empty policy and notifies overlay
  // observers that the network pause ended.
  CompleteDeferredFlushAndExpectEmptyUnpaused(overlay_observer);
}

TEST_F(EnterpriseProxyServiceTest,
       SignOutMidUncachedStartupFlushesAlreadyFetchedEndpoints) {
  SetUpPrimaryAccount("user1@managed.com");
  CreateService();
  SetPolicyDomains({kTestDomain1, kTestDomain2}, /*use_oauth=*/false);
  ASSERT_EQ(2, test_url_loader_factory_.NumPending());
  SimulatePvdResponse(kTestDomain1, kValidPvdJson1);
  EXPECT_TRUE(service_->IsRefreshInProgress());

  identity_test_env_.ClearPrimaryAccount();
  ExpectSingleFlushAndClear({kProxy1Origin});
}

TEST_F(EnterpriseProxyServiceTest,
       AccountChangeSkipsFlushForUnauthenticatedProxies) {
  static constexpr char kValidPvdJsonAuthNone[] = R"({
    "identifier": "domain1.example.com",
    "proxies": [{
      "protocol": "https-connect",
      "identity": "proxy1",
      "proxy": "https://proxy1.example.com:443",
      "google_chrome": {
        "auth": {
          "type": "none"
        }
      }
    }],
    "proxy-match": [{"proxies": ["proxy1"], "domains": ["*.example.com"]}]
  })";

  SetUpActiveService(
      {kTestDomain1, kTestDomain2},
      {{kTestDomain1, kValidPvdJsonAuthNone}, {kTestDomain2, kValidPvdJson2}},
      /*use_oauth=*/false);

  // When no active proxy chain uses OAuth (`AuthType::kProfileBearerToken`)
  // authentication—including both omitted `auth` blocks and explicit `"type":
  // "none"`—primary-account sign-out refreshes without issuing an upfront
  // `CloseAllConnections()` flush.
  identity_test_env_.ClearPrimaryAccount();
  SimulatePvdResponsesAndWait(
      {{kTestDomain1, kValidPvdJsonAuthNone}, {kTestDomain2, kValidPvdJson2}});
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(EnterpriseProxyServiceTest,
       EndpointRemovalsAndConfigChangesFlushOnlyAffectedProxies) {
  CreateService();
  SetPolicyDomains({kTestDomain1, kTestDomain2});
  SimulatePvdResponsesAndWait(
      {{kTestDomain1, kValidPvdJson1}, {kTestDomain2, kValidPvdJson2}});
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());

  // 1. Refresh returning identical endpoints does not trigger a flush.
  service_->ForceRefreshAllConfigs();
  SimulatePvdResponsesAndWait(
      {{kTestDomain1, kValidPvdJson1}, {kTestDomain2, kValidPvdJson2}});
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());

  // 2. Changing only proxy1's extra_headers defers flushing until sibling
  // domain2 finishes refreshing, then flushes only proxy1, not proxy2.
  std::string updated_headers_json = kValidPvdJson1;
  base::ReplaceFirstSubstringAfterOffset(&updated_headers_json, 0,
                                         "test_client", "updated_client");
  service_->ForceRefreshAllConfigs();
  ASSERT_EQ(2, test_url_loader_factory_.NumPending());
  SimulatePvdResponse(kTestDomain1, updated_headers_json);
  EXPECT_TRUE(service_->IsRefreshInProgress());
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
  SimulatePvdResponse(kTestDomain2, kValidPvdJson2);
  ExpectSingleFlushAndClear({kProxy1Origin});

  // 3. Replacing endpoints on BOTH domains in one refresh batches them into a
  // single flush after both complete.
  service_->ForceRefreshAllConfigs();
  ASSERT_EQ(2, test_url_loader_factory_.NumPending());
  SimulatePvdResponse(kTestDomain1, kValidPvdJson1Updated);
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
  SimulatePvdResponse(kTestDomain2, kValidPvdJson1);
  ExpectSingleFlushAndClear({kProxy1Origin, kProxy2Origin});

  // 4. Clearing policy flushes both remaining active proxy endpoints.
  SetPolicyDomains({});
  ExpectSingleFlushAndClear({kProxy1UpdatedOrigin, kProxy1Origin});

  // 5. Removing a SOCKS5 endpoint invokes the flush callback with an empty
  // origins list so connections are closed without an invalid ClearDataFilter.
  static constexpr char kSocksPvdJson[] = R"({
    "identifier": "domain1.example.com",
    "proxies": [{
      "protocol": "socks5", "identity": "s", "proxy": "socks.example.com:1080"
    }],
    "proxy-match": [{"proxies": ["s"], "domains": ["*.example.com"]}]
  })";
  SetPolicyDomains({kTestDomain1});
  SimulatePvdResponsesAndWait({{kTestDomain1, kSocksPvdJson}});
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());

  SetPolicyDomains({});
  ExpectSingleFlushAndClear({});
}

TEST_F(EnterpriseProxyServiceTest,
       PostRefreshFlushKeepsNetworkPausedUntilFlushCompletes) {
  CreateService();
  SetPolicyDomains({kTestDomain1});
  SimulatePvdResponsesAndWait({{kTestDomain1, kValidPvdJson1}});

  MockObserver observer;
  service_->AddObserver(&observer);
  base::HistogramTester histogram_tester;

  // 1. A refresh that mutates proxy headers keeps the network paused until
  // `FlushProxyStateCallback` completes, deferring concurrent refreshes.
  std::string updated_headers_json = kValidPvdJson1;
  base::ReplaceFirstSubstringAfterOffset(&updated_headers_json, 0,
                                         "test_client", "updated_client");

  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).WillOnce([&]() {
    EXPECT_TRUE(service_->GetDynamicRoutingConfig().is_update_in_progress);
  });
  service_->ForceRefreshAllConfigs();
  testing::Mock::VerifyAndClearExpectations(&observer);

  defer_flush_completion_ = true;
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).Times(0);
  SimulatePvdResponse(kTestDomain1, updated_headers_json);
  ExpectSingleFlushAndClear({kProxy1Origin});
  ASSERT_EQ(1u, pending_flush_callbacks_.size());
  EXPECT_TRUE(service_->IsRefreshInProgress());
  EXPECT_TRUE(service_->GetDynamicRoutingConfig().is_update_in_progress);
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", 0);

  // Concurrent refresh requested mid-flush is deferred until flush completes.
  service_->ForceRefreshAllConfigs();
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Completing the flush starts the deferred refresh while staying paused, and
  // once that unchanged refresh finishes, the network unpauses synchronously.
  defer_flush_completion_ = false;
  CompleteNextDeferredFlush();
  EXPECT_TRUE(service_->IsRefreshInProgress());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());

  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).WillOnce([&]() {
    EXPECT_FALSE(service_->GetDynamicRoutingConfig().is_update_in_progress);
  });
  SimulatePvdResponse(kTestDomain1, updated_headers_json);
  EXPECT_FALSE(service_->IsRefreshInProgress());
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", 1);
  testing::Mock::VerifyAndClearExpectations(&observer);

  // 2. Clearing policy dispatches the proxy state flush before notifying
  // routing observers.
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).WillOnce([&]() {
    EXPECT_EQ(1u, flushed_proxy_origin_batches_.size());
  });
  SetPolicyDomains({});
  ExpectSingleFlushAndClear({kProxy1Origin});

  service_->RemoveObserver(&observer);
}

TEST_F(EnterpriseProxyServiceTest,
       PostRefreshFlushDefersPolicyUpdateUntilFlushCompletes) {
  CreateService();
  SetPolicyDomains({kTestDomain1});
  SimulatePvdResponsesAndWait({{kTestDomain1, kValidPvdJson1}});

  MockObserver observer;
  service_->AddObserver(&observer);

  // 1. Updating policy while a post-refresh flush is in flight defers manager
  // recreation (and initial PvD fetches) until `CloseAllConnections` completes.
  std::string updated_headers_json = kValidPvdJson1;
  base::ReplaceFirstSubstringAfterOffset(&updated_headers_json, 0,
                                         "test_client", "updated_client");

  service_->ForceRefreshAllConfigs();
  defer_flush_completion_ = true;
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).Times(0);
  SimulatePvdResponse(kTestDomain1, updated_headers_json);
  ExpectSingleFlushAndClear({kProxy1Origin});
  ASSERT_EQ(1u, pending_flush_callbacks_.size());
  EXPECT_TRUE(service_->IsRefreshInProgress());

  SetPolicyDomains({kTestDomain1, kTestDomain2});
  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
  EXPECT_TRUE(service_->IsRefreshInProgress());
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Completing the flush replays the deferred policy update and starts both
  // initial PvD fetches while staying paused.
  defer_flush_completion_ = false;
  CompleteNextDeferredFlush();
  EXPECT_TRUE(service_->IsRefreshInProgress());
  ASSERT_EQ(2, test_url_loader_factory_.NumPending());
  SimulatePvdResponsesAndWait(
      {{kTestDomain1, updated_headers_json}, {kTestDomain2, kValidPvdJson2}});
  EXPECT_FALSE(service_->IsRefreshInProgress());
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());

  // 2. Clearing policy mid-flush is also deferred until the flush completes,
  // then flushes the remaining active proxies and notifies observers to unpause
  // (`is_update_in_progress == false`).
  service_->ForceRefreshAllConfigs();
  defer_flush_completion_ = true;
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).Times(0);
  SimulatePvdResponse(kTestDomain1, kValidPvdJson1);
  SimulatePvdResponse(kTestDomain2, kValidPvdJson2);
  ExpectSingleFlushAndClear({kProxy1Origin});
  ASSERT_EQ(1u, pending_flush_callbacks_.size());

  SetPolicyDomains({});
  EXPECT_TRUE(service_->IsRefreshInProgress());
  EXPECT_TRUE(service_->GetDynamicRoutingConfig().is_update_in_progress);
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
  testing::Mock::VerifyAndClearExpectations(&observer);

  defer_flush_completion_ = false;
  EXPECT_CALL(observer, OnDynamicProxyConfigsStatusChanged()).WillOnce([&]() {
    EXPECT_FALSE(service_->GetDynamicRoutingConfig().is_update_in_progress);
    EXPECT_TRUE(service_->GetDynamicRoutingConfig().routing_rules.empty());
    EXPECT_EQ(1u, flushed_proxy_origin_batches_.size());
  });
  CompleteNextDeferredFlush();
  EXPECT_FALSE(service_->IsRefreshInProgress());
  ExpectSingleFlushAndClear({kProxy1Origin, kProxy2Origin});

  service_->RemoveObserver(&observer);
}

TEST_F(EnterpriseProxyServiceTest,
       ColdStartupTransientFailureSnapshotsDiskRoutesOnUnpause) {
  SetPolicyDomains({kTestDomain1}, /*use_oauth=*/false);
  SeedCachedConfigForDomain(kTestDomain1, kValidPvdJson1, /*use_oauth=*/false);
  CreateService();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsRefreshInProgress(); }));

  // Transient failure leaves the disk-restored route active and unpauses
  // traffic without triggering a spurious startup flush.
  while (test_url_loader_factory_.NumPending() > 0) {
    test_url_loader_factory_.SimulateResponseForPendingRequest(
        "https://domain1.example.com/.well-known/pvd", "",
        net::HTTP_INTERNAL_SERVER_ERROR);
  }
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !service_->IsRefreshInProgress(); }));
  EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());

  // Because the route was snapshotted upon unpausing, clearing policy flushes
  // it.
  SetPolicyDomains({});
  ExpectSingleFlushAndClear({kProxy1Origin});
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(EnterpriseProxyServiceTest,
       MultiDomainOAuthSignOutFlushesOnceWithoutPrematureUnpause) {
  SetUpActiveService(
      {kTestDomain1, kTestDomain2},
      {{kTestDomain1, kValidPvdJson1}, {kTestDomain2, kValidPvdJson2}});
  ASSERT_EQ(2u, service_->GetDynamicRoutingConfig().routing_rules.size());

  MockDynamicRoutingOverlayObserver overlay_observer(service_.get());
  std::vector<std::pair<bool, size_t>> observed_states;
  RecordOverlayTransitions(overlay_observer, observed_states);

  base::HistogramTester histogram_tester;
  defer_flush_completion_ = true;
  identity_test_env_.ClearPrimaryAccount();

  // Upfront flush covers only authenticated proxy chains (`kProxy1Origin`;
  // `kProxy2Origin` is unauthenticated) while traffic stays paused.
  ExpectDeferredFlushInProgress({kProxy1Origin});

  // Completing the upfront flush kicks off both OAuth managers, which both fail
  // synchronously into `kFailedBlocked`. Traffic must unpause exactly once
  // after BOTH domains clear their routes, with zero duplicate flushes.
  defer_flush_completion_ = false;
  CompleteNextDeferredFlush();

  EXPECT_FALSE(service_->IsRefreshInProgress());
  EXPECT_TRUE(service_->GetDynamicRoutingConfig().routing_rules.empty());
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", 1);
  EXPECT_THAT(observed_states, testing::ElementsAre(std::make_pair(true, 2u),
                                                    std::make_pair(false, 0u)));
}

TEST_F(EnterpriseProxyServiceTest,
       MixedOAuthAndNonOAuthSignOutKeepsPauseUntilNonOAuthCompletes) {
  SetUpPrimaryAccount("user1@managed.com");
  CreateService();

  base::ListValue policy_domains;
  policy_domains.Append(
      CreateDomainPolicyEntry(kTestDomain1, /*use_oauth=*/true));
  policy_domains.Append(
      CreateDomainPolicyEntry(kTestDomain2, /*use_oauth=*/false));
  pref_service_.SetList(kProxyProvisioningDomains, std::move(policy_domains));
  CompleteOAuthPvdRefresh("token_1", {{kTestDomain1, kValidPvdJson1},
                                      {kTestDomain2, kValidPvdJson2}});
  ASSERT_EQ(2u, service_->GetDynamicRoutingConfig().routing_rules.size());
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());

  MockDynamicRoutingOverlayObserver overlay_observer(service_.get());
  std::vector<std::pair<bool, size_t>> observed_states;
  RecordOverlayTransitions(overlay_observer, observed_states);

  base::HistogramTester histogram_tester;
  defer_flush_completion_ = true;
  identity_test_env_.ClearPrimaryAccount();
  ExpectDeferredFlushInProgress({kProxy1Origin});

  // Completing the upfront flush fails `kTestDomain1` (OAuth) synchronously
  // while starting the async HTTP fetch for `kTestDomain2` (non-OAuth).
  // Traffic must remain continuously paused without an intermediate unpause.
  defer_flush_completion_ = false;
  CompleteNextDeferredFlush();
  EXPECT_TRUE(service_->IsRefreshInProgress());
  EXPECT_TRUE(service_->GetDynamicRoutingConfig().is_update_in_progress);
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", 0);

  SimulatePvdResponsesAndWait({{kTestDomain2, kValidPvdJson2}});
  EXPECT_FALSE(service_->IsRefreshInProgress());
  EXPECT_EQ(1u, service_->GetDynamicRoutingConfig().routing_rules.size());
  EXPECT_TRUE(flushed_proxy_origin_batches_.empty());
  histogram_tester.ExpectTotalCount(
      "Enterprise.SecureGateway.NetworkPause.Duration", 1);
  EXPECT_THAT(observed_states, testing::ElementsAre(std::make_pair(true, 2u),
                                                    std::make_pair(false, 1u)));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace
}  // namespace enterprise_net
