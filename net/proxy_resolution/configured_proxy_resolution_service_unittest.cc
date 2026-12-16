// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/proxy_resolution/configured_proxy_resolution_service.h"

#include <array>
#include <cstdarg>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/format_macros.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "net/base/completion_once_callback.h"
#include "net/base/mock_network_change_notifier.h"
#include "net/base/net_errors.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/network_change_notifier.h"
#include "net/base/network_isolation_key.h"
#include "net/base/proxy_chain.h"
#include "net/base/proxy_delegate.h"
#include "net/base/proxy_server.h"
#include "net/base/proxy_string_util.h"
#include "net/base/request_priority.h"
#include "net/base/schemeful_site.h"
#include "net/base/test_completion_callback.h"
#include "net/dns/context_host_resolver.h"
#include "net/dns/dns_test_util.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_request_headers.h"
#include "net/log/net_log.h"
#include "net/log/net_log_event_type.h"
#include "net/log/net_log_source.h"
#include "net/log/net_log_source_type.h"
#include "net/log/net_log_with_source.h"
#include "net/log/test_net_log.h"
#include "net/log/test_net_log_util.h"
#include "net/proxy_resolution/dhcp_pac_file_fetcher.h"
#include "net/proxy_resolution/mock_pac_file_fetcher.h"
#include "net/proxy_resolution/mock_proxy_resolver.h"
#include "net/proxy_resolution/pac_file_fetcher.h"
#include "net/proxy_resolution/proxy_config_service.h"
#include "net/proxy_resolution/proxy_resolution_request.h"
#include "net/proxy_resolution/proxy_resolver.h"
#include "net/test/gtest_util.h"
#include "net/test/test_with_task_environment.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

using testing::ElementsAre;
using testing::Key;

using net::test::IsError;
using net::test::IsOk;

// TODO(eroman): Write a test which exercises
//              ConfiguredProxyResolutionService::SuspendAllPendingRequests().
namespace net {

namespace {

using ProxyOverrideRule = ProxyConfig::ProxyOverrideRule;

constexpr std::string_view kMatchingRule = "https://example.test";
constexpr std::string_view kNonMatchingRule = "https://testing.test";

constexpr std::string_view kMatchingUrl = "https://example.test/some/path";
constexpr std::string_view kSanitizedMatchingUrl = "https://example.test";

constexpr std::string_view kDnsHost1 = "https://host1.test:443";
constexpr std::string_view kDnsHost2 = "https://host2.test:443";

constexpr std::string_view kProxy1 = "HTTPS bar:333";
constexpr std::string_view kProxy2 = "HTTPS foo:333";

constexpr char kDynamicRoutingPauseDurationHistogram[] =
    "Net.ProxyResolution.DynamicRoutingPause.Duration";
constexpr char kDynamicRoutingPauseRequestCountHistogram[] =
    "Net.ProxyResolution.DynamicRoutingPause.PausedRequestCount";

// This polling policy will decide to poll every 1 ms.
class ImmediatePollPolicy
    : public ConfiguredProxyResolutionService::PacPollPolicy {
 public:
  ImmediatePollPolicy() = default;

  ImmediatePollPolicy(const ImmediatePollPolicy&) = delete;
  ImmediatePollPolicy& operator=(const ImmediatePollPolicy&) = delete;

  Mode GetNextDelay(int error,
                    base::TimeDelta current_delay,
                    base::TimeDelta* next_delay) const override {
    *next_delay = base::Milliseconds(1);
    return MODE_USE_TIMER;
  }
};

// This polling policy chooses a fantastically large delay. In other words, it
// will never trigger a poll
class NeverPollPolicy : public ConfiguredProxyResolutionService::PacPollPolicy {
 public:
  NeverPollPolicy() = default;

  NeverPollPolicy(const NeverPollPolicy&) = delete;
  NeverPollPolicy& operator=(const NeverPollPolicy&) = delete;

  Mode GetNextDelay(int error,
                    base::TimeDelta current_delay,
                    base::TimeDelta* next_delay) const override {
    *next_delay = base::Days(60);
    return MODE_USE_TIMER;
  }
};

// This polling policy starts a poll immediately after network activity.
class ImmediateAfterActivityPollPolicy
    : public ConfiguredProxyResolutionService::PacPollPolicy {
 public:
  ImmediateAfterActivityPollPolicy() = default;

  ImmediateAfterActivityPollPolicy(const ImmediateAfterActivityPollPolicy&) =
      delete;
  ImmediateAfterActivityPollPolicy& operator=(
      const ImmediateAfterActivityPollPolicy&) = delete;

  Mode GetNextDelay(int error,
                    base::TimeDelta current_delay,
                    base::TimeDelta* next_delay) const override {
    *next_delay = base::TimeDelta();
    return MODE_START_AFTER_ACTIVITY;
  }
};

ProxyConfig::DynamicRoutingRule CreateDynamicRoutingRule(
    std::string_view destination_pattern,
    std::string_view proxy_uri,
    ProxyServer::Scheme scheme = ProxyServer::SCHEME_HTTP) {
  ProxyConfig::DynamicRoutingRule rule;
  rule.destination_matchers.AddRuleFromString(destination_pattern);
  rule.proxy_list.AddProxyChain(ProxyUriToProxyChain(proxy_uri, scheme));
  return rule;
}

ProxyInfo ResolveProxySynchronously(ConfiguredProxyResolutionService* service,
                                    const GURL& url) {
  std::unique_ptr<ProxyResolutionRequest> request;
  ProxyInfo info;
  TestCompletionCallback callback;
  int rv = service->ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                 handles::kInvalidNetworkHandle, &info,
                                 callback.callback(), &request,
                                 NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_FALSE(request);
  return info;
}

struct PendingProxyResolve {
  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  NetLogWithSource net_log;
};

// Starts an asynchronous ResolveProxy call and expects it to pend.
std::unique_ptr<PendingProxyResolve> StartAsyncResolve(
    ConfiguredProxyResolutionService* service,
    std::string_view url,
    CompletionOnceCallback callback = {},
    NetLogWithSource net_log = NetLogWithSource()) {
  auto pending = std::make_unique<PendingProxyResolve>();
  pending->net_log = std::move(net_log);
  EXPECT_THAT(service->ResolveProxy(
                  GURL(url), std::string(), NetworkAnonymizationKey(),
                  handles::kInvalidNetworkHandle, &pending->info,
                  callback ? std::move(callback) : pending->callback.callback(),
                  &pending->request, pending->net_log, DEFAULT_PRIORITY),
              IsError(ERR_IO_PENDING));
  return pending;
}

// Completes the single pending PAC initialization request with `result`.
void CompletePendingPacInit(MockAsyncProxyResolverFactory* factory,
                            MockAsyncProxyResolver* resolver,
                            int result = OK) {
  ASSERT_EQ(1u, factory->pending_requests().size());
  factory->pending_requests()[0]->CompleteNowWithForwarder(result, resolver);
}

// Completes the single pending PAC job on `resolver`, resolving to `proxy` if
// non-empty or DIRECT otherwise.
void CompletePendingPacJob(MockAsyncProxyResolver* resolver,
                           std::string_view proxy = {}) {
  ASSERT_EQ(1u, resolver->pending_jobs().size());
  if (proxy.empty()) {
    resolver->pending_jobs()[0]->results()->UseDirect();
  } else {
    resolver->pending_jobs()[0]->results()->UseNamedProxy(std::string(proxy));
  }
  resolver->pending_jobs()[0]->CompleteNow(OK);
}

void ExpectDynamicRoutingPauseSample(const base::HistogramTester& tester,
                                     size_t expected_total_episodes,
                                     base::TimeDelta duration = {},
                                     size_t paused_requests = 0,
                                     size_t request_bucket_count = 1) {
  tester.ExpectTotalCount(kDynamicRoutingPauseDurationHistogram,
                          expected_total_episodes);
  tester.ExpectTotalCount(kDynamicRoutingPauseRequestCountHistogram,
                          expected_total_episodes);
  if (expected_total_episodes > 0) {
    tester.ExpectTimeBucketCount(kDynamicRoutingPauseDurationHistogram,
                                 duration, 1);
    tester.ExpectBucketCount(kDynamicRoutingPauseRequestCountHistogram,
                             paused_requests, request_bucket_count);
  }
}

// Verifies that the dynamic routing pause histograms contain one single-request
// pause sample for each distinct duration in `expected_durations`.
void ExpectDynamicRoutingPauseDurations(
    const base::HistogramTester& tester,
    const std::vector<base::TimeDelta>& expected_durations) {
  tester.ExpectTotalCount(kDynamicRoutingPauseDurationHistogram,
                          expected_durations.size());
  tester.ExpectTotalCount(kDynamicRoutingPauseRequestCountHistogram,
                          expected_durations.size());
  for (base::TimeDelta duration : expected_durations) {
    tester.ExpectTimeBucketCount(kDynamicRoutingPauseDurationHistogram,
                                 duration, 1);
  }
  if (!expected_durations.empty()) {
    tester.ExpectBucketCount(kDynamicRoutingPauseRequestCountHistogram, 1,
                             expected_durations.size());
  }
}

using WaitEvent = std::pair<NetLogEventType, NetLogEventPhase>;

// Extracts PAC-init and dynamic-routing wait BEGIN/END NetLog events recorded
// for `source`, preserving order.
std::vector<WaitEvent> GetWaitEventsForSource(
    const RecordingNetLogObserver& observer,
    const NetLogSource& source) {
  std::vector<WaitEvent> events;
  for (const auto& entry : observer.GetEntriesForSource(source)) {
    if (entry.type ==
            NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC ||
        entry.type ==
            NetLogEventType::
                PROXY_RESOLUTION_SERVICE_WAITING_FOR_DYNAMIC_PROXY_CONFIGS) {
      events.emplace_back(entry.type, entry.phase);
    }
  }
  return events;
}

// This test fixture is used to partially disable the background polling done by
// the ConfiguredProxyResolutionService (which it uses to detect whenever its
// PAC script contents or WPAD results have changed).
//
// We disable the feature by setting the poll interval to something really
// large, so it will never actually be reached even on the slowest bots that run
// these tests.
//
// We disable the polling in order to avoid any timing dependencies in the
// tests. If the bot were to run the tests very slowly and we hadn't disabled
// polling, then it might start a background re-try in the middle of our test
// and confuse our expectations leading to flaky failures.
//
// The tests which verify the polling code re-enable the polling behavior but
// are careful to avoid timing problems.
class MockProxyConfigService;

class ConfiguredProxyResolutionServiceTest : public ::testing::Test,
                                             public WithTaskEnvironment {
 protected:
  // Holds the test service and its associated mock config service.
  struct ServiceTestEnvironment {
    // The resolution service under test.
    std::unique_ptr<ConfiguredProxyResolutionService> service;

    // Unowned pointer to the mock config service owned by `service`.
    raw_ptr<MockProxyConfigService> config_service;
  };

  // Holds the test service, mock PAC resolver, and associated mock objects.
  // `resolver` is declared before `service` so it outlives `service` teardown,
  // and `raw_ptr` members are declared after `service` so they are destroyed
  // before `service` deletes their pointees.
  struct PacServiceTestEnvironment {
    std::unique_ptr<MockAsyncProxyResolver> resolver;
    std::unique_ptr<ConfiguredProxyResolutionService> service;
    raw_ptr<MockProxyConfigService> config_service;
    raw_ptr<MockAsyncProxyResolverFactory> factory;
  };

  ConfiguredProxyResolutionServiceTest()
      : WithTaskEnvironment(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    testing::Test::SetUp();
    previous_policy_ =
        ConfiguredProxyResolutionService::SetPacScriptPollPolicyForTesting(
            &never_poll_policy_);
  }

  void TearDown() override {
    // Restore the original policy.
    ConfiguredProxyResolutionService::SetPacScriptPollPolicyForTesting(
        previous_policy_);
    testing::Test::TearDown();
  }

  void AddDnsEntry(const GURL& dns_host, std::string_view result) {
    mock_host_resolver_->rules()->AddRule(dns_host.GetHost(), result);
  }

  void AddDnsEntry(const GURL& dns_host, Error error) {
    mock_host_resolver_->rules()->AddRule(dns_host.GetHost(), error);
  }

  ServiceTestEnvironment CreateServiceWithSystemResolver(
      const ProxyConfig& config = ProxyConfig::CreateDirect());
  PacServiceTestEnvironment CreateServiceWithPacResolver(
      const ProxyConfig& config =
          ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy.pac")),
      std::unique_ptr<MockAsyncProxyResolver> resolver = nullptr);
  ServiceTestEnvironment CreateServiceWithFailedAutodetect();

  std::unique_ptr<MockHostResolverBase> mock_host_resolver_{nullptr};

 private:
  NeverPollPolicy never_poll_policy_;
  raw_ptr<const ConfiguredProxyResolutionService::PacPollPolicy>
      previous_policy_;
};

const char kValidPacScript1[] = "pac-script-v1-FindProxyForURL";
const char16_t kValidPacScript116[] = u"pac-script-v1-FindProxyForURL";
const char kValidPacScript2[] = "pac-script-v2-FindProxyForURL";
const char16_t kValidPacScript216[] = u"pac-script-v2-FindProxyForURL";

class MockProxyConfigService : public ProxyConfigService {
 public:
  explicit MockProxyConfigService(const ProxyConfig& config)
      : config_(
            ProxyConfigWithAnnotation(config, TRAFFIC_ANNOTATION_FOR_TESTS)) {}

  explicit MockProxyConfigService(const std::string& pac_url)
      : config_(ProxyConfig::CreateFromCustomPacURL(GURL(pac_url)),
                TRAFFIC_ANNOTATION_FOR_TESTS) {}

  void AddObserver(Observer* observer) override {
    observers_.AddObserver(observer);
  }

  void RemoveObserver(Observer* observer) override {
    observers_.RemoveObserver(observer);
  }

  ConfigAvailability GetLatestProxyConfig(
      ProxyConfigWithAnnotation* results) override {
    if (availability_ == CONFIG_VALID)
      *results = config_;
    return availability_;
  }

  void SetConfig(const ProxyConfigWithAnnotation& config) {
    availability_ = CONFIG_VALID;
    config_ = config;
    for (auto& observer : observers_)
      observer.OnProxyConfigChanged(config_, availability_);
  }

  void SetPacUrlConfig(std::string_view pac_url) {
    SetConfig(ProxyConfigWithAnnotation(
        ProxyConfig::CreateFromCustomPacURL(GURL(pac_url)),
        TRAFFIC_ANNOTATION_FOR_TESTS));
  }

  void SetConfigWithDynamicRouting(
      ProxyConfig config,
      bool is_update_in_progress,
      std::vector<ProxyConfig::DynamicRoutingRule> rules = {}) {
    ProxyConfig::DynamicRoutingConfig dynamic_config;
    dynamic_config.is_update_in_progress = is_update_in_progress;
    dynamic_config.routing_rules = std::move(rules);
    config.set_dynamic_routing_config(std::move(dynamic_config));
    SetConfig(ProxyConfigWithAnnotation(config, TRAFFIC_ANNOTATION_FOR_TESTS));
  }

  void SetDynamicRoutingConfig(
      bool is_update_in_progress,
      std::vector<ProxyConfig::DynamicRoutingRule> rules = {}) {
    SetConfigWithDynamicRouting(config_.value(), is_update_in_progress,
                                std::move(rules));
  }

 private:
  ConfigAvailability availability_ = CONFIG_VALID;
  ProxyConfigWithAnnotation config_;
  base::ObserverList<Observer, true>::Unchecked observers_;
};

ConfiguredProxyResolutionServiceTest::ServiceTestEnvironment
ConfiguredProxyResolutionServiceTest::CreateServiceWithSystemResolver(
    const ProxyConfig& config) {
  auto config_service = std::make_unique<MockProxyConfigService>(config);
  auto* config_service_ptr = config_service.get();
  auto service =
      ConfiguredProxyResolutionService::CreateUsingSystemProxyResolver(
          std::move(config_service), mock_host_resolver_.get(),
          /*net_log=*/nullptr, /*quick_check_enabled=*/true);
  return {std::move(service), config_service_ptr};
}

ConfiguredProxyResolutionServiceTest::PacServiceTestEnvironment
ConfiguredProxyResolutionServiceTest::CreateServiceWithPacResolver(
    const ProxyConfig& config,
    std::unique_ptr<MockAsyncProxyResolver> resolver) {
  if (!resolver) {
    resolver = std::make_unique<MockAsyncProxyResolver>();
  }
  auto config_service = std::make_unique<MockProxyConfigService>(config);
  auto* config_service_ptr = config_service.get();
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();
  auto service = std::make_unique<ConfiguredProxyResolutionService>(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr, /*quick_check_enabled=*/true);
  return {std::move(resolver), std::move(service), config_service_ptr,
          factory_ptr};
}

ConfiguredProxyResolutionServiceTest::ServiceTestEnvironment
ConfiguredProxyResolutionServiceTest::CreateServiceWithFailedAutodetect() {
  auto config_service =
      std::make_unique<MockProxyConfigService>(ProxyConfig::CreateAutoDetect());
  auto* config_service_ptr = config_service.get();
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();
  auto service = std::make_unique<ConfiguredProxyResolutionService>(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      nullptr,
      /*quick_check_enabled=*/true);

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service->ResolveProxy(
      GURL("http://www.google.com"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  EXPECT_EQ(PacFileData::TYPE_AUTO_DETECT,
            factory_ptr->pending_requests()[0]->script_data()->type());
  factory_ptr->pending_requests()[0]->CompleteNow(ERR_PAC_SCRIPT_FAILED,
                                                  nullptr);
  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_TRUE(info.is_direct());
  EXPECT_TRUE(service->has_script_poller_for_testing());

  return {std::move(service), config_service_ptr};
}

// A test network delegate that exercises the OnResolveProxy callback.
class TestResolveProxyDelegate : public ProxyDelegate {
 public:
  void OnResolveProxy(const GURL& url,
                      const NetworkAnonymizationKey& network_anonymization_key,
                      const std::string& method,
                      const ProxyRetryInfoMap& proxy_retry_info,
                      ProxyInfo* result) override {
    method_ = method;
    num_resolve_proxy_called_++;
    network_anonymization_key_ = network_anonymization_key;
    proxy_retry_info_ = proxy_retry_info;
    DCHECK(!add_proxy_ || !remove_proxy_);
    if (add_proxy_) {
      result->UseNamedProxy("delegate_proxy.com");
    } else if (remove_proxy_) {
      result->UseDirect();
    }
  }

  int num_resolve_proxy_called() const { return num_resolve_proxy_called_; }

  const std::string& method() const { return method_; }

  void set_add_proxy(bool add_proxy) { add_proxy_ = add_proxy; }

  void set_remove_proxy(bool remove_proxy) { remove_proxy_ = remove_proxy; }

  NetworkAnonymizationKey network_anonymization_key() const {
    return network_anonymization_key_;
  }

  const ProxyRetryInfoMap& proxy_retry_info() const {
    return proxy_retry_info_;
  }

  void OnSuccessfulRequestAfterFailures(
      const ProxyRetryInfoMap& proxy_retry_info) override {}

  void OnFallback(const ProxyChain& bad_chain, int net_error) override {}

  base::expected<HttpRequestHeaders, Error> OnBeforeTunnelRequest(
      const ProxyChain& proxy_chain,
      size_t proxy_index,
      OnBeforeTunnelRequestCallback callback) override {
    return HttpRequestHeaders();
  }

  Error OnTunnelHeadersReceived(const ProxyChain& proxy_chain,
                                size_t proxy_index,
                                const HttpResponseHeaders& response_headers,
                                CompletionOnceCallback callback) override {
    return OK;
  }

  void SetProxyResolutionService(
      ProxyResolutionService* proxy_resolution_service) override {}

 private:
  int num_resolve_proxy_called_ = 0;
  bool add_proxy_ = false;
  bool remove_proxy_ = false;
  std::string method_;
  NetworkAnonymizationKey network_anonymization_key_;
  ProxyRetryInfoMap proxy_retry_info_;
};

// A test network delegate that exercises the OnProxyFallback callback.
class TestProxyFallbackProxyDelegate : public ProxyDelegate {
 public:
  // ProxyDelegate implementation:
  void OnResolveProxy(const GURL& url,
                      const NetworkAnonymizationKey& network_anonymization_key,
                      const std::string& method,
                      const ProxyRetryInfoMap& proxy_retry_info,
                      ProxyInfo* result) override {}

  void OnSuccessfulRequestAfterFailures(
      const ProxyRetryInfoMap& proxy_retry_info) override {
    last_proxy_retry_info_ = proxy_retry_info;
  }

  void OnFallback(const ProxyChain& bad_chain, int net_error) override {
    proxy_chain_ = bad_chain;
    last_proxy_fallback_net_error_ = net_error;
    num_proxy_fallback_called_++;
  }

  base::expected<HttpRequestHeaders, Error> OnBeforeTunnelRequest(
      const ProxyChain& proxy_chain,
      size_t proxy_index,
      OnBeforeTunnelRequestCallback callback) override {
    return HttpRequestHeaders();
  }

  Error OnTunnelHeadersReceived(const ProxyChain& proxy_chain,
                                size_t proxy_index,
                                const HttpResponseHeaders& response_headers,
                                CompletionOnceCallback callback) override {
    return OK;
  }

  void SetProxyResolutionService(
      ProxyResolutionService* proxy_resolution_service) override {}

  bool num_proxy_fallback_called() const { return num_proxy_fallback_called_; }

  const ProxyChain& proxy_chain() const { return proxy_chain_; }

  int last_proxy_fallback_net_error() const {
    return last_proxy_fallback_net_error_;
  }

  const ProxyRetryInfoMap& last_proxy_retry_info() const {
    return last_proxy_retry_info_;
  }

 private:
  int num_proxy_fallback_called_ = 0;
  ProxyChain proxy_chain_;
  int last_proxy_fallback_net_error_ = OK;
  ProxyRetryInfoMap last_proxy_retry_info_;
};

using JobMap = std::map<GURL, MockAsyncProxyResolver::Job*>;

// Given a jobmap and a list of target URLs |urls|, asserts that the set of URLs
// of the jobs appearing in |list| is exactly the set of URLs in |urls|.
JobMap GetJobsForURLs(const JobMap& map, const std::vector<GURL>& urls) {
  size_t a = urls.size();
  size_t b = map.size();
  if (a != b) {
    ADD_FAILURE() << "map size (" << map.size() << ") != urls size ("
                  << urls.size() << ")";
    return map;
  }
  for (const auto& it : urls) {
    if (map.count(it) != 1U) {
      ADD_FAILURE() << "url not in map: " << it.spec();
      break;
    }
  }
  return map;
}

// Given a MockAsyncProxyResolver |resolver| and some GURLs, validates that the
// set of pending request URLs for |resolver| is exactly the supplied list of
// URLs and returns a map from URLs to the corresponding pending jobs.
JobMap GetPendingJobsForURLs(const MockAsyncProxyResolver& resolver,
                             const GURL& url1 = GURL(),
                             const GURL& url2 = GURL(),
                             const GURL& url3 = GURL()) {
  std::vector<GURL> urls;
  if (!url1.is_empty())
    urls.push_back(url1);
  if (!url2.is_empty())
    urls.push_back(url2);
  if (!url3.is_empty())
    urls.push_back(url3);

  JobMap map;
  for (MockAsyncProxyResolver::Job* it : resolver.pending_jobs()) {
    DCHECK(it);
    map[it->url()] = it;
  }

  return GetJobsForURLs(map, urls);
}

// Given a MockAsyncProxyResolver |resolver| and some GURLs, validates that the
// set of cancelled request URLs for |resolver| is exactly the supplied list of
// URLs and returns a map from URLs to the corresponding cancelled jobs.
JobMap GetCancelledJobsForURLs(const MockAsyncProxyResolver& resolver,
                               const GURL& url1 = GURL(),
                               const GURL& url2 = GURL(),
                               const GURL& url3 = GURL()) {
  std::vector<GURL> urls;
  if (!url1.is_empty())
    urls.push_back(url1);
  if (!url2.is_empty())
    urls.push_back(url2);
  if (!url3.is_empty())
    urls.push_back(url3);

  JobMap map;
  for (const std::unique_ptr<MockAsyncProxyResolver::Job>& it :
       resolver.cancelled_jobs()) {
    DCHECK(it);
    map[it->url()] = it.get();
  }

  return GetJobsForURLs(map, urls);
}

ProxyOverrideRule CreateOverrideRule(
    std::string_view destination_matcher,
    const ProxyList& proxy_list,
    std::optional<std::string_view> dns_host = std::nullopt,
    ProxyOverrideRule::DnsProbeCondition::Result dns_condition_result =
        ProxyOverrideRule::DnsProbeCondition::Result::kResolved,
    std::string_view exclude_destination_matcher = "") {
  ProxyConfig::ProxyOverrideRule override_rule;
  override_rule.destination_matchers.AddRuleFromString(destination_matcher);
  override_rule.proxy_list = proxy_list;
  if (dns_host) {
    override_rule.dns_conditions.emplace_back(
        url::SchemeHostPort(GURL(dns_host.value())), dns_condition_result);
  }
  if (!exclude_destination_matcher.empty()) {
    override_rule.exclude_destination_matchers.AddRuleFromString(
        exclude_destination_matcher);
  }
  return override_rule;
}

ProxyList CreateProxyList(std::string_view pac_result_string) {
  ProxyList proxy_list;
  proxy_list.SetFromPacString(std::string(pac_result_string));
  return proxy_list;
}

// `MockAsyncProxyResolver` that reports a custom `LoadState` for pending
// requests so tests can verify `GetLoadState()` delegates to `resolve_job_`.
class CustomLoadStateProxyResolver : public MockAsyncProxyResolver {
 public:
  explicit CustomLoadStateProxyResolver(LoadState load_state)
      : load_state_(load_state) {}

  int GetProxyForURL(const GURL& url,
                     const NetworkAnonymizationKey& network_anonymization_key,
                     ProxyInfo* results,
                     CompletionOnceCallback callback,
                     std::unique_ptr<Request>* request,
                     const NetLogWithSource& net_log) override {
    std::unique_ptr<Request> inner;
    int rv = MockAsyncProxyResolver::GetProxyForURL(
        url, network_anonymization_key, results, std::move(callback), &inner,
        net_log);
    if (inner) {
      *request =
          std::make_unique<RequestWrapper>(std::move(inner), load_state_);
    }
    return rv;
  }

 private:
  class RequestWrapper : public Request {
   public:
    RequestWrapper(std::unique_ptr<Request> inner, LoadState load_state)
        : inner_(std::move(inner)), load_state_(load_state) {}
    LoadState GetLoadState() override { return load_state_; }

   private:
    std::unique_ptr<Request> inner_;
    LoadState load_state_;
  };

  LoadState load_state_;
};

// ProxyResolverFactory that delegates to MockAsyncProxyResolverFactory by
// default, or fails synchronously when `synchronous_fail_` is set.
class SyncFailProxyResolverFactory : public ProxyResolverFactory {
 public:
  explicit SyncFailProxyResolverFactory(bool resolvers_expect_pac_bytes)
      : ProxyResolverFactory(resolvers_expect_pac_bytes),
        async_factory_(resolvers_expect_pac_bytes) {}

  // Returns ERR_PAC_SCRIPT_FAILED synchronously if `synchronous_fail_` is set,
  // or forwards to `async_factory_` otherwise.
  int CreateProxyResolver(
      const scoped_refptr<PacFileData>& pac_script,
      std::unique_ptr<ProxyResolver>* resolver,
      CompletionOnceCallback callback,
      std::unique_ptr<ProxyResolverFactory::Request>* request_handle) override {
    if (synchronous_fail_) {
      return ERR_PAC_SCRIPT_FAILED;
    }
    return async_factory_.CreateProxyResolver(
        pac_script, resolver, std::move(callback), request_handle);
  }

  void set_synchronous_fail(bool synchronous_fail) {
    synchronous_fail_ = synchronous_fail;
  }

  const MockAsyncProxyResolverFactory::RequestsList& pending_requests() const {
    return async_factory_.pending_requests();
  }

 private:
  bool synchronous_fail_ = false;
  MockAsyncProxyResolverFactory async_factory_;
};

// Bundles the caller-owned state for a single proxy resolution request in
// tests.
struct TestResolveRequest {
  std::unique_ptr<ProxyInfo> info = std::make_unique<ProxyInfo>();
  std::unique_ptr<ProxyResolutionRequest> request;
  NetLogWithSource net_log = NetLogWithSource::Make(NetLogSourceType::NONE);
  CompletionOnceCallback callback;
};

// Starts two concurrent PAC requests and fails the first with
// ERR_PAC_SCRIPT_TERMINATED while forcing synchronous PAC re-initialization.
void SimulatePacTerminatedWithSyncReinit(TestResolveRequest& req1,
                                         TestResolveRequest& req2) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto resolver_factory = std::make_unique<SyncFailProxyResolverFactory>(false);
  auto* resolver_factory_ptr = resolver_factory.get();

  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(resolver_factory),
      /*host_resolver_for_override_rules=*/nullptr, /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  GURL url1("http://www.google.com/");
  GURL url2("https://www.google.com/");

  // Request 1: In-flight resolve request that will encounter
  // ERR_PAC_SCRIPT_TERMINATED and trigger proxy re-initialization.
  int rv1 = service.ResolveProxy(url1, std::string(), NetworkAnonymizationKey(),
                                 handles::kInvalidNetworkHandle,
                                 req1.info.get(), std::move(req1.callback),
                                 &req1.request, req1.net_log, DEFAULT_PRIORITY);

  // Request 2: Concurrent in-flight resolve request that will be paused in
  // `pending_requests_` and restarted upon re-initialization.
  int rv2 = service.ResolveProxy(url2, std::string(), NetworkAnonymizationKey(),
                                 handles::kInvalidNetworkHandle,
                                 req2.info.get(), std::move(req2.callback),
                                 &req2.request, req2.net_log, DEFAULT_PRIORITY);

  // Both requests should be waiting for PAC compilation now.
  EXPECT_THAT(rv1, IsError(ERR_IO_PENDING));
  EXPECT_THAT(rv2, IsError(ERR_IO_PENDING));

  // Complete PAC script compilation so the service becomes ready and
  // dispatches `url1` and `url2` to the resolver.
  ASSERT_EQ(1u, resolver_factory_ptr->pending_requests().size());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            resolver_factory_ptr->pending_requests()[0]->script_data()->url());
  resolver_factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(
      OK, &resolver);

  // Both `url1` and `url2` are now running as in-flight jobs in the resolver.
  JobMap jobs = GetPendingJobsForURLs(resolver, url1, url2);

  // Force synchronous re-initialization failure and crash `url1`.
  resolver_factory_ptr->set_synchronous_fail(true);
  jobs[url1]->CompleteNow(ERR_PAC_SCRIPT_TERMINATED);
  EXPECT_FALSE(req1.request);
  EXPECT_FALSE(req2.request);
}

// Reuses the asynchronous resolver mock while exposing the native service API.
class MockSystemProxyResolutionService : public ProxyResolutionService {
 public:
  class Request : public ProxyResolutionRequest {
   public:
    LoadState GetLoadState() const override { return job->GetLoadState(); }
    std::unique_ptr<ProxyResolver::Request> job;
  };

  int ResolveProxy(const GURL& url,
                   const std::string& method,
                   const NetworkAnonymizationKey& network_anonymization_key,
                   handles::NetworkHandle target_network,
                   ProxyInfo* results,
                   CompletionOnceCallback callback,
                   std::unique_ptr<ProxyResolutionRequest>* request,
                   const NetLogWithSource& net_log,
                   RequestPriority priority) override {
    ++resolve_count;
    last_net_log_source = net_log.source();
    auto native_request = std::make_unique<Request>();
    int rv = resolver.GetProxyForURL(url, network_anonymization_key, results,
                                     std::move(callback), &native_request->job,
                                     net_log);
    *request = std::move(native_request);
    return rv;
  }

  void ReportSuccess(const ProxyInfo&) override { ADD_FAILURE(); }
  void SetProxyDelegate(ProxyDelegate*) override { ADD_FAILURE(); }
  void OnShutdown() override { ++shutdown_count; }
  void ClearBadProxiesCache() override { ADD_FAILURE(); }
  const ProxyRetryInfoMap& proxy_retry_info() const override {
    return retry_info_;
  }
  base::DictValue GetProxyNetLogValues() override { return {}; }
  bool CastToConfiguredProxyResolutionService(
      ConfiguredProxyResolutionService** service) override {
    *service = nullptr;
    return false;
  }

  MockAsyncProxyResolver resolver;
  NetLogSource last_net_log_source;
  int resolve_count = 0;
  int shutdown_count = 0;

 private:
  ProxyRetryInfoMap retry_info_;
};

}  // namespace

// When a PAC runtime error occurs (ERR_PAC_SCRIPT_FAILED), subsequent
// resolutions during the backoff window should not invoke the resolver. For a
// non-mandatory PAC, they should return DIRECT synchronously.
TEST_F(ConfiguredProxyResolutionServiceTest,
       PacRuntimeErrorGatesResolver_NonMandatory) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);
  service.set_enable_pac_runtime_backoff_for_testing(true);

  GURL url("http://www.example.com/");
  ProxyInfo info;
  TestCompletionCallback cb1;
  std::unique_ptr<ProxyResolutionRequest> req1;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                cb1.callback(), &req1, NetLogWithSource(),
                                DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, factory_ptr->pending_requests().size());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // Fail with a PAC runtime error.
  resolver.pending_jobs()[0]->CompleteNow(ERR_PAC_SCRIPT_FAILED);
  EXPECT_THAT(cb1.WaitForResult(), IsOk());
  EXPECT_TRUE(info.is_direct());

  // Next resolution should be gated and complete synchronously as DIRECT.
  ProxyInfo info2;
  TestCompletionCallback cb2;
  std::unique_ptr<ProxyResolutionRequest> req2;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info2,
                            cb2.callback(), &req2, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_TRUE(info2.is_direct());
  // No new resolver job should have been started.
  EXPECT_TRUE(resolver.pending_jobs().empty());
}

// For a mandatory PAC, gating should return
// ERR_MANDATORY_PROXY_CONFIGURATION_FAILED during the backoff window and not
// invoke the resolver again.
TEST_F(ConfiguredProxyResolutionServiceTest,
       PacRuntimeErrorGatesResolver_Mandatory) {
  ProxyConfig config(
      ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy.pac")));
  config.set_pac_mandatory(true);
  auto config_service = std::make_unique<MockProxyConfigService>(config);

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);
  service.set_enable_pac_runtime_backoff_for_testing(true);

  GURL url("http://www.example.com/");
  ProxyInfo info;
  TestCompletionCallback cb1;
  std::unique_ptr<ProxyResolutionRequest> req1;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                cb1.callback(), &req1, NetLogWithSource(),
                                DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, factory_ptr->pending_requests().size());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // Fail with a PAC runtime error.
  resolver.pending_jobs()[0]->CompleteNow(ERR_PAC_SCRIPT_FAILED);
  EXPECT_EQ(ERR_MANDATORY_PROXY_CONFIGURATION_FAILED, cb1.WaitForResult());
  EXPECT_FALSE(info.is_direct());

  // Next resolution should be gated and return mandatory failure synchronously.
  ProxyInfo info2;
  TestCompletionCallback cb2;
  std::unique_ptr<ProxyResolutionRequest> req2;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info2,
                            cb2.callback(), &req2, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_EQ(ERR_MANDATORY_PROXY_CONFIGURATION_FAILED, rv);
  // No new resolver job should have been started.
  EXPECT_TRUE(resolver.pending_jobs().empty());
}

// After the backoff window and a successful PAC evaluation, throttling resets
// and subsequent resolutions should go through the resolver again.
TEST_F(ConfiguredProxyResolutionServiceTest,
       PacRuntimeErrorBackoffResetsOnSuccess) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);
  service.set_enable_pac_runtime_backoff_for_testing(true);

  GURL url("http://www.example.com/");
  ProxyInfo info;
  TestCompletionCallback cb1;
  std::unique_ptr<ProxyResolutionRequest> req1;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                cb1.callback(), &req1, NetLogWithSource(),
                                DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, factory_ptr->pending_requests().size());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);
  ASSERT_EQ(1u, resolver.pending_jobs().size());

  // First runtime failure triggers throttling.
  resolver.pending_jobs()[0]->CompleteNow(ERR_PAC_SCRIPT_FAILED);
  EXPECT_THAT(cb1.WaitForResult(), IsOk());

  // Fast-forward time beyond the initial backoff delay (8s) so a reload can be
  // scheduled and resolver can be attempted again on next request.
  FastForwardBy(base::Seconds(9));

  ProxyInfo info2;
  TestCompletionCallback cb2;
  std::unique_ptr<ProxyResolutionRequest> req2;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info2,
                            cb2.callback(), &req2, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // New resolver job should start.
  ASSERT_EQ(1u, factory_ptr->pending_requests().size());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);
  ASSERT_EQ(1u, resolver.pending_jobs().size());
  resolver.pending_jobs()[0]->results()->UseNamedProxy("ok:8080");
  resolver.pending_jobs()[0]->CompleteNow(OK);
  EXPECT_THAT(cb2.WaitForResult(), IsOk());

  // After success, throttler should be reset; a subsequent request should once
  // again go to the resolver (ERR_IO_PENDING), not be gated.
  ProxyInfo info3;
  TestCompletionCallback cb3;
  std::unique_ptr<ProxyResolutionRequest> req3;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info3,
                            cb3.callback(), &req3, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
}

// Consecutive PAC runtime failures should progress the backoff delay from the
// initial 8s to the next tier (32s) rather than restarting at 8s again.
TEST_F(ConfiguredProxyResolutionServiceTest,
       PacRuntimeErrorBackoffDelayProgresses) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);
  service.set_enable_pac_runtime_backoff_for_testing(true);

  const GURL url("http://www.example.com/");

  // First runtime failure triggers the initial 8s backoff window.
  ProxyInfo info1;
  TestCompletionCallback cb1;
  std::unique_ptr<ProxyResolutionRequest> req1;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info1,
                                cb1.callback(), &req1, NetLogWithSource(),
                                DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, factory_ptr->pending_requests().size());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);
  ASSERT_EQ(1u, resolver.pending_jobs().size());
  resolver.pending_jobs()[0]->CompleteNow(ERR_PAC_SCRIPT_FAILED);
  EXPECT_THAT(cb1.WaitForResult(), IsOk());
  EXPECT_TRUE(info1.is_direct());
  EXPECT_TRUE(resolver.pending_jobs().empty());

  // Advance past the first backoff interval so the throttler allows another
  // resolver attempt.
  FastForwardBy(base::Seconds(9));

  ProxyInfo info2;
  TestCompletionCallback cb2;
  std::unique_ptr<ProxyResolutionRequest> req2;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info2,
                            cb2.callback(), &req2, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, factory_ptr->pending_requests().size());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);
  ASSERT_EQ(1u, resolver.pending_jobs().size());
  resolver.pending_jobs()[0]->CompleteNow(ERR_PAC_SCRIPT_FAILED);
  EXPECT_THAT(cb2.WaitForResult(), IsOk());
  EXPECT_TRUE(info2.is_direct());
  EXPECT_TRUE(resolver.pending_jobs().empty());

  // Immediately resolving again should be gated and return DIRECT.
  ProxyInfo gated_info1;
  TestCompletionCallback gated_cb1;
  std::unique_ptr<ProxyResolutionRequest> gated_req1;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &gated_info1,
                            gated_cb1.callback(), &gated_req1,
                            NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_TRUE(gated_info1.is_direct());
  EXPECT_TRUE(resolver.pending_jobs().empty());

  // Before 32s elapse we should still be within the second backoff window and
  // continue to gate resolver invocations.
  FastForwardBy(base::Seconds(31));

  ProxyInfo gated_info2;
  TestCompletionCallback gated_cb2;
  std::unique_ptr<ProxyResolutionRequest> gated_req2;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &gated_info2,
                            gated_cb2.callback(), &gated_req2,
                            NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_TRUE(gated_info2.is_direct());
  EXPECT_TRUE(resolver.pending_jobs().empty());

  // Once 32s have elapsed the throttler schedules a reload and allows a new
  // resolver attempt to proceed.
  FastForwardBy(base::Seconds(1));

  ProxyInfo info3;
  TestCompletionCallback cb3;
  std::unique_ptr<ProxyResolutionRequest> req3;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info3,
                            cb3.callback(), &req3, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, factory_ptr->pending_requests().size());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);
  ASSERT_EQ(1u, resolver.pending_jobs().size());
  resolver.pending_jobs()[0]->results()->UseNamedProxy("ok:8080");
  resolver.pending_jobs()[0]->CompleteNow(OK);
  EXPECT_THAT(cb3.WaitForResult(), IsOk());
}

TEST_F(ConfiguredProxyResolutionServiceTest, Direct) {
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(
      std::make_unique<MockProxyConfigService>(ProxyConfig::CreateDirect()),
      std::move(factory), mock_host_resolver_.get(), nullptr,
      /*quick_check_enabled=*/true);

  GURL url("http://www.google.com/");

  ProxyInfo info;
  TestCompletionCallback callback;
  RecordingNetLogObserver net_log_observer;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      url, std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_TRUE(factory_ptr->pending_requests().empty());

  EXPECT_TRUE(info.is_direct());
  EXPECT_TRUE(info.proxy_resolve_start_time().is_null());
  EXPECT_TRUE(info.proxy_resolve_end_time().is_null());

  // Check the NetLog was filled correctly.
  auto entries = net_log_observer.GetEntries();

  EXPECT_EQ(3u, entries.size());
  EXPECT_TRUE(LogContainsBeginEvent(entries, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsEvent(
      entries, 1, NetLogEventType::PROXY_RESOLUTION_SERVICE_RESOLVED_PROXY_LIST,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEndEvent(entries, 2,
                                  NetLogEventType::PROXY_RESOLUTION_SERVICE));
}

TEST_F(ConfiguredProxyResolutionServiceTest, OnResolveProxyCallbackAddProxy) {
  ProxyConfig config;
  config.proxy_rules().ParseFromString("badproxy:8080,foopy1:8080");
  config.set_auto_detect(false);
  config.proxy_rules().bypass_rules.ParseFromString("*.org");

  ConfiguredProxyResolutionService service(
      std::make_unique<MockProxyConfigService>(config), nullptr,
      mock_host_resolver_.get(), nullptr,
      /*quick_check_enabled=*/true);

  GURL url("http://www.google.com/");
  GURL bypass_url("http://internet.org");

  ProxyInfo info;
  TestCompletionCallback callback;
  NetLogWithSource net_log_with_source =
      NetLogWithSource::Make(NetLogSourceType::NONE);

  // First, warm up the ConfiguredProxyResolutionService and fake an error to
  // mark the first server as bad.
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback.callback(), &request,
                                net_log_with_source, DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_EQ("[badproxy:8080]", info.proxy_chain().ToDebugString());

  EXPECT_TRUE(info.Fallback(ERR_PROXY_CONNECTION_FAILED, NetLogWithSource()));
  EXPECT_EQ("[foopy1:8080]", info.proxy_chain().ToDebugString());

  service.ReportSuccess(info);

  // Verify that network delegate is invoked.
  TestResolveProxyDelegate delegate;
  service.SetProxyDelegate(&delegate);
  rv = service.ResolveProxy(url, "GET", NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info,
                            callback.callback(), &request, net_log_with_source,
                            DEFAULT_PRIORITY);
  EXPECT_EQ(1, delegate.num_resolve_proxy_called());
  EXPECT_THAT(delegate.proxy_retry_info(),
              ElementsAre(Key(ProxyChain(ProxyUriToProxyChain(
                  "badproxy:8080", ProxyServer::SCHEME_HTTP)))));
  EXPECT_EQ(delegate.method(), "GET");

  // Verify that the ProxyDelegate's behavior is stateless across
  // invocations of ResolveProxy. Start by having the callback add a proxy
  // and checking that subsequent jobs are not affected.
  delegate.set_add_proxy(true);

  // Callback should interpose:
  rv = service.ResolveProxy(url, "GET", NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info,
                            callback.callback(), &request, net_log_with_source,
                            DEFAULT_PRIORITY);
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[delegate_proxy.com:80]", info.proxy_chain().ToDebugString());
  delegate.set_add_proxy(false);

  // Check non-bypassed URL:
  rv = service.ResolveProxy(url, "GET", NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info,
                            callback.callback(), &request, net_log_with_source,
                            DEFAULT_PRIORITY);
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foopy1:8080]", info.proxy_chain().ToDebugString());

  // Check bypassed URL:
  rv = service.ResolveProxy(bypass_url, "GET", NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info,
                            callback.callback(), &request, net_log_with_source,
                            DEFAULT_PRIORITY);
  EXPECT_TRUE(info.is_direct());
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       OnResolveProxyCallbackRemoveProxy) {
  // Same as OnResolveProxyCallbackAddProxy, but verify that the
  // ProxyDelegate's behavior is stateless across invocations after it
  // *removes* a proxy.
  ProxyConfig config;
  config.proxy_rules().ParseFromString("foopy1:8080");
  config.set_auto_detect(false);
  config.proxy_rules().bypass_rules.ParseFromString("*.org");

  ConfiguredProxyResolutionService service(
      std::make_unique<MockProxyConfigService>(config), nullptr,
      mock_host_resolver_.get(), nullptr,
      /*quick_check_enabled=*/true);

  GURL url("http://www.google.com/");
  GURL bypass_url("http://internet.org");

  ProxyInfo info;
  TestCompletionCallback callback;
  NetLogWithSource net_log_with_source =
      NetLogWithSource::Make(NetLogSourceType::NONE);

  // First, warm up the ConfiguredProxyResolutionService.
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback.callback(), &request,
                                net_log_with_source, DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());

  TestResolveProxyDelegate delegate;
  service.SetProxyDelegate(&delegate);
  delegate.set_remove_proxy(true);

  // Callback should interpose:
  rv = service.ResolveProxy(url, "GET", NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info,
                            callback.callback(), &request, net_log_with_source,
                            DEFAULT_PRIORITY);
  EXPECT_TRUE(info.is_direct());
  delegate.set_remove_proxy(false);

  // Check non-bypassed URL:
  rv = service.ResolveProxy(url, "GET", NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info,
                            callback.callback(), &request, net_log_with_source,
                            DEFAULT_PRIORITY);
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foopy1:8080]", info.proxy_chain().ToDebugString());

  // Check bypassed URL:
  rv = service.ResolveProxy(bypass_url, "GET", NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info,
                            callback.callback(), &request, net_log_with_source,
                            DEFAULT_PRIORITY);
  EXPECT_TRUE(info.is_direct());
}

TEST_F(ConfiguredProxyResolutionServiceTest, OnResolveProxyHasNak) {
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  ConfiguredProxyResolutionService service(
      std::make_unique<MockProxyConfigService>(ProxyConfig::CreateDirect()),
      std::move(factory), mock_host_resolver_.get(), nullptr,
      /*quick_check_enabled=*/true);

  auto proxy_delegate = TestResolveProxyDelegate();
  service.SetProxyDelegate(&proxy_delegate);

  GURL url("http://www.google.com/");
  NetworkAnonymizationKey network_anonymization_key =
      NetworkAnonymizationKey::CreateCrossSite(
          SchemefulSite(GURL("http://example.com")));

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  service.ResolveProxy(
      url, std::string(), network_anonymization_key,
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY);

  EXPECT_EQ(network_anonymization_key,
            proxy_delegate.network_anonymization_key());
}

// Test callback that deletes an item when called.  This is used to test various
// permutations of important objects being deleted in the middle of a series of
// requests.
template <typename T>
class DeletingCallback : public TestCompletionCallbackBase {
 public:
  explicit DeletingCallback(std::unique_ptr<T>* deletee);

  DeletingCallback(const DeletingCallback&) = delete;
  DeletingCallback& operator=(const DeletingCallback&) = delete;

  ~DeletingCallback() override;

  CompletionOnceCallback callback() {
    return base::BindOnce(&DeletingCallback::DeleteItem,
                          base::Unretained(this));
  }

 private:
  void DeleteItem(int result) {
    deletee_->reset();
    SetResult(result);
  }

  raw_ptr<std::unique_ptr<T>> deletee_;
};

template <typename T>
DeletingCallback<T>::DeletingCallback(std::unique_ptr<T>* deletee)
    : deletee_(deletee) {}

template <typename T>
DeletingCallback<T>::~DeletingCallback() = default;

// Test that the ConfiguredProxyResolutionService correctly handles the case
// where a request callback deletes another request.
TEST_F(ConfiguredProxyResolutionServiceTest, CallbackDeletesRequest) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  std::unique_ptr<ConfiguredProxyResolutionService> service =
      std::make_unique<ConfiguredProxyResolutionService>(
          std::move(config_service), std::move(factory),
          mock_host_resolver_.get(), nullptr,
          /*quick_check_enabled=*/true);

  GURL url("http://www.google.com/");
  GURL url2("http://www.example.com/");

  ProxyInfo info;
  std::unique_ptr<ProxyResolutionRequest> request, request2;
  DeletingCallback<ProxyResolutionRequest> callback(&request2);
  net::CompletionOnceCallback callback2 =
      base::BindOnce([](int result) { ASSERT_FALSE(true); });

  int rv = service->ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                 handles::kInvalidNetworkHandle, &info,
                                 callback.callback(), &request,
                                 NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  rv = service->ResolveProxy(url2, std::string(), NetworkAnonymizationKey(),
                             handles::kInvalidNetworkHandle, &info,
                             std::move(callback2), &request2,
                             NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Run pending requests.
  ASSERT_EQ(1u, factory_ptr->pending_requests().size());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(2u, resolver.pending_jobs().size());
  // Job order is nondeterministic, as requests are stored in an std::set, so
  // this loop figures out which one is the correct one to start.
  int deleting_job = 2;
  for (int i = 0; i < 2; i++) {
    if (resolver.pending_jobs()[i]->url() == url) {
      deleting_job = i;
      break;
    }
    ASSERT_LE(i, 1);  // The loop should never actually make it to the end.
  }

  // Set the result in proxy resolver.
  resolver.pending_jobs()[deleting_job]->results()->UseNamedProxy("foopy");
  resolver.pending_jobs()[deleting_job]->CompleteNow(OK);

  //// Only one of the callbacks should have been run:
  EXPECT_TRUE(callback.have_result());
  EXPECT_THAT(callback.WaitForResult(), IsOk());

  ASSERT_EQ(0u, resolver.pending_jobs().size());
  ASSERT_EQ(1u, resolver.cancelled_jobs().size());
  ASSERT_EQ(url2, resolver.cancelled_jobs()[0]->url());
}

// Test that the ConfiguredProxyResolutionService correctly handles the case
// where a request callback deletes another request.  (Triggered by the loop in
// ConfiguredProxyResolutionService's destructor).
TEST_F(ConfiguredProxyResolutionServiceTest,
       CallbackDeletesRequestDuringDestructor) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);

  std::unique_ptr<ConfiguredProxyResolutionService> service =
      std::make_unique<ConfiguredProxyResolutionService>(
          std::move(config_service), std::move(factory),
          mock_host_resolver_.get(), nullptr,
          /*quick_check_enabled=*/true);

  GURL url("http://www.google.com/");

  ProxyInfo info;
  std::unique_ptr<ProxyResolutionRequest> request, request2;
  DeletingCallback<ProxyResolutionRequest> callback(&request2),
      callback2(&request);

  int rv = service->ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                 handles::kInvalidNetworkHandle, &info,
                                 callback.callback(), &request,
                                 NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  rv = service->ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                             handles::kInvalidNetworkHandle, &info,
                             callback2.callback(), &request2,
                             NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Make sure that ProxyResolutionServices is deleted before the requests, as
  // this triggers completion of the pending requests.
  service.reset();

  // Only one of the callbacks should have been run:
  EXPECT_TRUE(callback.have_result() ^ callback2.have_result());

  // Callbacks run during destruction of ConfiguredProxyResolutionService for
  // Requests that have not been started are called with net::ERR_ABORTED
  if (callback.have_result()) {
    EXPECT_THAT(callback.WaitForResult(),
                IsError(net::ERR_MANDATORY_PROXY_CONFIGURATION_FAILED));
  }
  if (callback2.have_result()) {
    EXPECT_THAT(callback2.WaitForResult(),
                IsError(net::ERR_MANDATORY_PROXY_CONFIGURATION_FAILED));
  }
}

// Test that the ConfiguredProxyResolutionService correctly handles the case
// where a request callback deletes its own handle.
TEST_F(ConfiguredProxyResolutionServiceTest, CallbackDeletesSelf) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  std::unique_ptr<ConfiguredProxyResolutionService> service =
      std::make_unique<ConfiguredProxyResolutionService>(
          std::move(config_service), std::move(factory),
          mock_host_resolver_.get(), nullptr,
          /*quick_check_enabled=*/true);

  GURL url("http://www.google.com/");
  ProxyInfo info;

  std::unique_ptr<ProxyResolutionRequest> request1;
  TestCompletionCallback callback1;
  int rv = service->ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                 handles::kInvalidNetworkHandle, &info,
                                 callback1.callback(), &request1,
                                 NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  GURL url2("http://www.example.com/");
  std::unique_ptr<ProxyResolutionRequest> request2;
  DeletingCallback<ProxyResolutionRequest> callback2(&request2);
  rv = service->ResolveProxy(url2, std::string(), NetworkAnonymizationKey(),
                             handles::kInvalidNetworkHandle, &info,
                             callback2.callback(), &request2,
                             NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  std::unique_ptr<ProxyResolutionRequest> request3;
  TestCompletionCallback callback3;
  rv = service->ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                             handles::kInvalidNetworkHandle, &info,
                             callback3.callback(), &request3,
                             NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, factory_ptr->pending_requests().size());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(3u, resolver.pending_jobs().size());
  // Job order is nondeterministic, as requests are stored in an std::set, so
  // this loop figures out which one is the correct one to start.
  int self_deleting_job = 3;
  for (int i = 0; i < 3; i++) {
    if (resolver.pending_jobs()[i]->url() == url2) {
      self_deleting_job = i;
      break;
    }
    ASSERT_LE(i, 2);  // The loop should never actually make it to the end.
  }

  // Set the result in proxy resolver.
  resolver.pending_jobs()[self_deleting_job]->results()->UseNamedProxy("foopy");
  resolver.pending_jobs()[self_deleting_job]->CompleteNow(OK);

  ASSERT_EQ(2u, resolver.pending_jobs().size());
  ASSERT_EQ(0u, resolver.cancelled_jobs().size());
  ASSERT_EQ(url, resolver.pending_jobs()[0]->url());
  ASSERT_EQ(url, resolver.pending_jobs()[1]->url());
}

// Test that the ConfiguredProxyResolutionService correctly handles the case
// where a request callback deletes its own handle, when triggered by
// ConfiguredProxyResolutionService's destructor.
TEST_F(ConfiguredProxyResolutionServiceTest,
       CallbackDeletesSelfDuringDestructor) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);

  std::unique_ptr<ConfiguredProxyResolutionService> service =
      std::make_unique<ConfiguredProxyResolutionService>(
          std::move(config_service), std::move(factory),
          mock_host_resolver_.get(), nullptr,
          /*quick_check_enabled=*/true);

  GURL url("http://www.google.com/");
  ProxyInfo info;

  std::unique_ptr<ProxyResolutionRequest> request1;
  TestCompletionCallback callback1;
  int rv = service->ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                 handles::kInvalidNetworkHandle, &info,
                                 callback1.callback(), &request1,
                                 NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  std::unique_ptr<ProxyResolutionRequest> request2;
  DeletingCallback<ProxyResolutionRequest> callback2(&request2);
  rv = service->ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                             handles::kInvalidNetworkHandle, &info,
                             callback2.callback(), &request2,
                             NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  std::unique_ptr<ProxyResolutionRequest> request3;
  TestCompletionCallback callback3;
  rv = service->ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                             handles::kInvalidNetworkHandle, &info,
                             callback3.callback(), &request3,
                             NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  service.reset();

  EXPECT_THAT(callback1.WaitForResult(),
              IsError(net::ERR_MANDATORY_PROXY_CONFIGURATION_FAILED));
  EXPECT_THAT(callback2.WaitForResult(),
              IsError(net::ERR_MANDATORY_PROXY_CONFIGURATION_FAILED));
  EXPECT_THAT(callback3.WaitForResult(),
              IsError(net::ERR_MANDATORY_PROXY_CONFIGURATION_FAILED));
}

TEST_F(ConfiguredProxyResolutionServiceTest, ProxyServiceDeletedBeforeRequest) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  GURL url("http://www.google.com/");

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;

  int rv;
  {
    ConfiguredProxyResolutionService service(std::move(config_service),
                                             std::move(factory),
                                             mock_host_resolver_.get(), nullptr,
                                             /*quick_check_enabled=*/true);
    rv = service.ResolveProxy(
        url, std::string(), NetworkAnonymizationKey(),
        handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
        NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY);
    EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

    EXPECT_EQ(LOAD_STATE_RESOLVING_PROXY_FOR_URL, request->GetLoadState());

    ASSERT_EQ(1u, factory_ptr->pending_requests().size());
    EXPECT_EQ(GURL("http://foopy/proxy.pac"),
              factory_ptr->pending_requests()[0]->script_data()->url());
    factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);
    ASSERT_EQ(1u, resolver.pending_jobs().size());
  }

  ASSERT_EQ(0u, resolver.pending_jobs().size());

  EXPECT_THAT(callback.WaitForResult(), IsOk());
}

// Test that the ConfiguredProxyResolutionService correctly handles the case
// where a request callback deletes the service.
TEST_F(ConfiguredProxyResolutionServiceTest, CallbackDeletesService) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");
  auto* config_service_ptr = config_service.get();

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);

  std::unique_ptr<ConfiguredProxyResolutionService> service =
      std::make_unique<ConfiguredProxyResolutionService>(
          std::move(config_service), std::move(factory),
          mock_host_resolver_.get(), nullptr,
          /*quick_check_enabled=*/true);

  GURL url("http://www.google.com/");

  ProxyInfo info;

  DeletingCallback<ConfiguredProxyResolutionService> callback(&service);
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service->ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                 handles::kInvalidNetworkHandle, &info,
                                 callback.callback(), &request1,
                                 NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  EXPECT_EQ(LOAD_STATE_RESOLVING_PROXY_FOR_URL, request1->GetLoadState());

  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service->ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                             handles::kInvalidNetworkHandle, &info,
                             callback2.callback(), &request2,
                             NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  TestCompletionCallback callback3;
  std::unique_ptr<ProxyResolutionRequest> request3;
  rv = service->ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                             handles::kInvalidNetworkHandle, &info,
                             callback3.callback(), &request3,
                             NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  config_service_ptr->SetConfig(ProxyConfigWithAnnotation(
      ProxyConfig::CreateDirect(), TRAFFIC_ANNOTATION_FOR_TESTS));

  ASSERT_EQ(0u, resolver.pending_jobs().size());
  ASSERT_THAT(callback.WaitForResult(), IsOk());
  ASSERT_THAT(callback2.WaitForResult(), IsOk());
  ASSERT_THAT(callback3.WaitForResult(), IsOk());
}

TEST_F(ConfiguredProxyResolutionServiceTest, PAC) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  GURL url("http://www.google.com/");

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  RecordingNetLogObserver net_log_observer;

  int rv = service.ResolveProxy(
      url, std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  EXPECT_EQ(LOAD_STATE_RESOLVING_PROXY_FOR_URL, request->GetLoadState());

  ASSERT_EQ(1u, factory_ptr->pending_requests().size());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // Set the result in proxy resolver.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("foopy");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foopy:80]", info.proxy_chain().ToDebugString());

  EXPECT_FALSE(info.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info.proxy_resolve_end_time().is_null());
  EXPECT_LE(info.proxy_resolve_start_time(), info.proxy_resolve_end_time());

  // Check the NetLog was filled correctly.
  auto entries = net_log_observer.GetEntries();

  EXPECT_EQ(5u, entries.size());
  EXPECT_TRUE(LogContainsBeginEvent(entries, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 1,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 2,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));
  EXPECT_TRUE(LogContainsEndEvent(entries, 4,
                                  NetLogEventType::PROXY_RESOLUTION_SERVICE));
}

// Test that the proxy resolver does not see the URL's username/password
// or its reference section.
TEST_F(ConfiguredProxyResolutionServiceTest, PAC_NoIdentityOrHash) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  GURL url("http://username:password@www.google.com/?ref#hash#hash");

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback.callback(), &request,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  // The URL should have been simplified, stripping the username/password/hash.
  EXPECT_EQ(GURL("http://www.google.com/?ref"),
            resolver.pending_jobs()[0]->url());

  // We end here without ever completing the request -- destruction of
  // ConfiguredProxyResolutionService will cancel the outstanding request.
}

TEST_F(ConfiguredProxyResolutionServiceTest, PAC_FailoverWithoutDirect) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  GURL url("http://www.google.com/");

  ProxyInfo info;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback1.callback(), &request1,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // Set the result in proxy resolver.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("foopy:8080");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foopy:8080]", info.proxy_chain().ToDebugString());

  EXPECT_FALSE(info.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info.proxy_resolve_end_time().is_null());
  EXPECT_LE(info.proxy_resolve_start_time(), info.proxy_resolve_end_time());

  // Now, imagine that connecting to foopy:8080 fails: there is nothing
  // left to fallback to, since our proxy list was NOT terminated by
  // DIRECT.
  EXPECT_FALSE(info.Fallback(ERR_PROXY_CONNECTION_FAILED, NetLogWithSource()));
  EXPECT_TRUE(info.is_empty());
}

// Test that if the execution of the PAC script fails (i.e. javascript runtime
// error), and the PAC settings are non-mandatory, that we fall-back to direct.
TEST_F(ConfiguredProxyResolutionServiceTest, PAC_RuntimeError) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  GURL url("http://this-causes-js-error/");

  ProxyInfo info;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback1.callback(), &request1,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // Simulate a failure in the PAC executor.
  resolver.pending_jobs()[0]->CompleteNow(ERR_PAC_SCRIPT_FAILED);

  EXPECT_THAT(callback1.WaitForResult(), IsOk());

  // Since the PAC script was non-mandatory, we should have fallen-back to
  // DIRECT.
  EXPECT_TRUE(info.is_direct());

  EXPECT_FALSE(info.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info.proxy_resolve_end_time().is_null());
  EXPECT_LE(info.proxy_resolve_start_time(), info.proxy_resolve_end_time());
}

// The proxy list could potentially contain the DIRECT fallback choice
// in a location other than the very end of the list, and could even
// specify it multiple times.
//
// This is not a typical usage, but we will obey it.
// (If we wanted to disallow this type of input, the right place to
// enforce it would be in parsing the PAC result string).
//
// This test will use the PAC result string:
//
//   "DIRECT ; PROXY foobar:10 ; DIRECT ; PROXY foobar:20"
//
// For which we expect it to try DIRECT, then foobar:10, then DIRECT again,
// then foobar:20, and then give up and error.
//
// The important check of this test is to make sure that DIRECT is not somehow
// cached as being a bad proxy.
TEST_F(ConfiguredProxyResolutionServiceTest, PAC_FailoverAfterDirect) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  GURL url("http://www.google.com/");

  ProxyInfo info;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback1.callback(), &request1,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // Set the result in proxy resolver.
  resolver.pending_jobs()[0]->results()->UsePacString(
      "DIRECT ; PROXY foobar:10 ; DIRECT ; PROXY foobar:20");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_TRUE(info.is_direct());

  // Fallback 1.
  EXPECT_TRUE(info.Fallback(ERR_PROXY_CONNECTION_FAILED, NetLogWithSource()));
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foobar:10]", info.proxy_chain().ToDebugString());

  // Fallback 2.
  EXPECT_TRUE(info.Fallback(ERR_PROXY_CONNECTION_FAILED, NetLogWithSource()));
  EXPECT_TRUE(info.is_direct());

  // Fallback 3.
  EXPECT_TRUE(info.Fallback(ERR_PROXY_CONNECTION_FAILED, NetLogWithSource()));
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foobar:20]", info.proxy_chain().ToDebugString());

  // Fallback 4 -- Nothing to fall back to!
  EXPECT_FALSE(info.Fallback(ERR_PROXY_CONNECTION_FAILED, NetLogWithSource()));
  EXPECT_TRUE(info.is_empty());
}

TEST_F(ConfiguredProxyResolutionServiceTest, PAC_ConfigSourcePropagates) {
  // Test whether the ProxyConfigSource set by the ProxyConfigService is applied
  // to ProxyInfo after the proxy is resolved via a PAC script.
  ProxyConfig config =
      ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy.pac"));

  auto config_service = std::make_unique<MockProxyConfigService>(config);
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  // Resolve something.
  GURL url("http://www.google.com/");
  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback.callback(), &request,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  ASSERT_THAT(rv, IsError(ERR_IO_PENDING));
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);
  ASSERT_EQ(1u, resolver.pending_jobs().size());

  // Set the result in proxy resolver.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("foopy");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_EQ(MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
            info.traffic_annotation());

  EXPECT_FALSE(info.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info.proxy_resolve_end_time().is_null());
  EXPECT_LE(info.proxy_resolve_start_time(), info.proxy_resolve_end_time());
}

TEST_F(ConfiguredProxyResolutionServiceTest, ProxyResolverFails) {
  // Test what happens when the ProxyResolver fails. The download and setting
  // of the PAC script have already succeeded, so this corresponds with a
  // javascript runtime error while calling FindProxyForURL().

  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  // Start first resolve request.
  GURL url("http://www.google.com/");
  ProxyInfo info;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback1.callback(), &request,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // Fail the first resolve request in MockAsyncProxyResolver.
  resolver.pending_jobs()[0]->CompleteNow(ERR_FAILED);

  // Although the proxy resolver failed the request,
  // ConfiguredProxyResolutionService implicitly falls-back to DIRECT.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_TRUE(info.is_direct());

  // Failed PAC executions still have proxy resolution times.
  EXPECT_FALSE(info.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info.proxy_resolve_end_time().is_null());
  EXPECT_LE(info.proxy_resolve_start_time(), info.proxy_resolve_end_time());

  // The second resolve request will try to run through the proxy resolver,
  // regardless of whether the first request failed in it.
  TestCompletionCallback callback2;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info,
                            callback2.callback(), &request, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // This time we will have the resolver succeed (perhaps the PAC script has
  // a dependency on the current time).
  resolver.pending_jobs()[0]->results()->UseNamedProxy("foopy_valid:8080");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foopy_valid:8080]", info.proxy_chain().ToDebugString());
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       ProxyResolverTerminatedDuringRequest) {
  // Test what happens when the ProxyResolver fails with a fatal error while
  // a GetProxyForURL() call is in progress.

  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  // Start first resolve request.
  GURL url("http://www.google.com/");
  ProxyInfo info;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback1.callback(), &request,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, factory_ptr->pending_requests().size());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // Fail the first resolve request in MockAsyncProxyResolver.
  resolver.pending_jobs()[0]->CompleteNow(ERR_PAC_SCRIPT_TERMINATED);

  // Although the proxy resolver failed the request,
  // ConfiguredProxyResolutionService implicitly falls-back to DIRECT.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_TRUE(info.is_direct());

  // Failed PAC executions still have proxy resolution times.
  EXPECT_FALSE(info.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info.proxy_resolve_end_time().is_null());
  EXPECT_LE(info.proxy_resolve_start_time(), info.proxy_resolve_end_time());

  // With no other requests, the ConfiguredProxyResolutionService waits for a
  // new request before initializing a new ProxyResolver.
  EXPECT_TRUE(factory_ptr->pending_requests().empty());

  TestCompletionCallback callback2;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info,
                            callback2.callback(), &request, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, factory_ptr->pending_requests().size());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // This time we will have the resolver succeed.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("foopy_valid:8080");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foopy_valid:8080]", info.proxy_chain().ToDebugString());
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       ProxyResolverTerminatedDuringRequestWithConcurrentRequest) {
  // Test what happens when the ProxyResolver fails with a fatal error while
  // a GetProxyForURL() call is in progress.

  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  // Start two resolve requests.
  GURL url1("http://www.google.com/");
  GURL url2("https://www.google.com/");
  ProxyInfo info;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1, request2;
  int rv = service.ResolveProxy(url1, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback1.callback(), &request1,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  TestCompletionCallback callback2;
  rv = service.ResolveProxy(url2, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info,
                            callback2.callback(), &request2, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, factory_ptr->pending_requests().size());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  JobMap jobs = GetPendingJobsForURLs(resolver, url1, url2);

  // Fail the first resolve request in MockAsyncProxyResolver.
  jobs[url1]->CompleteNow(ERR_PAC_SCRIPT_TERMINATED);

  // Although the proxy resolver failed the request,
  // ConfiguredProxyResolutionService implicitly falls-back to DIRECT.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_TRUE(info.is_direct());

  // Failed PAC executions still have proxy resolution times.
  EXPECT_FALSE(info.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info.proxy_resolve_end_time().is_null());
  EXPECT_LE(info.proxy_resolve_start_time(), info.proxy_resolve_end_time());

  // The second request is cancelled when the proxy resolver terminates.
  jobs = GetCancelledJobsForURLs(resolver, url2);

  // Since a second request was in progress, the
  // ConfiguredProxyResolutionService starts initializing a new ProxyResolver.
  ASSERT_EQ(1u, factory_ptr->pending_requests().size());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  jobs = GetPendingJobsForURLs(resolver, url2);

  // This request succeeds.
  jobs[url2]->results()->UseNamedProxy("foopy_valid:8080");
  jobs[url2]->CompleteNow(OK);

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foopy_valid:8080]", info.proxy_chain().ToDebugString());
}

// Test what happens when the ProxyResolver fails with
// ERR_PAC_SCRIPT_TERMINATED while multiple requests are in progress, and the
// subsequent proxy re-initialization completes synchronously (e.g. fails and
// falls back to DIRECT). Make sure no use-after-free occurs when each request
// destroys itself in its completion callback (crbug.com/533534913).
TEST_F(ConfiguredProxyResolutionServiceTest,
       ProxyResolverTerminatedSyncReinitSelfDeletion) {
  TestResolveRequest req1, req2;

  int callback1_result = ERR_IO_PENDING;
  req1.callback = base::BindLambdaForTesting([&](int rv) {
    callback1_result = rv;
    // Destroy the request inside the completion callback, simulating the
    // behavior of consumers like HttpStreamFactory::JobController.
    req1.request.reset();
  });

  int callback2_result = ERR_IO_PENDING;
  req2.callback = base::BindLambdaForTesting([&](int rv) {
    callback2_result = rv;
    req2.request.reset();
  });

  SimulatePacTerminatedWithSyncReinit(req1, req2);

  // `req1` fell back to DIRECT per-request as the error fallback for
  // PAC runtime script crash (ERR_PAC_SCRIPT_TERMINATED).
  EXPECT_THAT(callback1_result, IsOk());
  EXPECT_TRUE(req1.info->is_direct());

  // PAC re-initialization failed, so the entire service entered DIRECT fallback
  // mode and restarted `req2` against this new DIRECT configuration.
  EXPECT_THAT(callback2_result, IsOk());
  EXPECT_TRUE(req2.info->is_direct());
}

// Verifies that cancelling the completing request from a sibling request's
// callback during synchronous PAC re-initialization is handled safely.
TEST_F(ConfiguredProxyResolutionServiceTest,
       ProxyResolverTerminatedSyncReinitSiblingDeletion) {
  TestResolveRequest req1, req2;
  RecordingNetLogObserver net_log_observer;

  bool callback1_called = false;
  req1.callback =
      base::BindLambdaForTesting([&](int rv) { callback1_called = true; });

  int callback2_result = ERR_IO_PENDING;
  req2.callback = base::BindLambdaForTesting([&](int rv) {
    callback2_result = rv;
    // Cancel `req1` while its completion frames are still on the stack.
    req1.info.reset();
    req1.request.reset();
    req2.request.reset();
  });

  SimulatePacTerminatedWithSyncReinit(req1, req2);

  EXPECT_THAT(callback2_result, IsOk());
  EXPECT_TRUE(req2.info->is_direct());
  EXPECT_FALSE(callback1_called);

  auto entries1 = net_log_observer.GetEntriesForSource(req1.net_log.source());
  ASSERT_EQ(5u, entries1.size());
  EXPECT_TRUE(LogContainsBeginEvent(entries1, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsEndEvent(entries1, 4,
                                  NetLogEventType::PROXY_RESOLUTION_SERVICE));
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       PacFileFetcherFailsDownloadingMandatoryPac) {
  // Test what happens when the ProxyResolver fails to download a mandatory PAC
  // script.

  ProxyConfig config(
      ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy.pac")));
  config.set_pac_mandatory(true);

  auto config_service = std::make_unique<MockProxyConfigService>(config);

  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  // Start first resolve request.
  GURL url("http://www.google.com/");
  ProxyInfo info;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback1.callback(), &request,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNow(ERR_FAILED, nullptr);

  ASSERT_EQ(0u, factory_ptr->pending_requests().size());
  // As the proxy resolver factory failed the request and is configured for a
  // mandatory PAC script, ConfiguredProxyResolutionService must not implicitly
  // fall-back to DIRECT.
  EXPECT_EQ(ERR_MANDATORY_PROXY_CONFIGURATION_FAILED,
            callback1.WaitForResult());
  EXPECT_FALSE(info.is_direct());

  // As the proxy resolver factory failed the request and is configured for a
  // mandatory PAC script, ConfiguredProxyResolutionService must not implicitly
  // fall-back to DIRECT.
  TestCompletionCallback callback2;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info,
                            callback2.callback(), &request, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_MANDATORY_PROXY_CONFIGURATION_FAILED));
  EXPECT_FALSE(info.is_direct());
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       ProxyResolverFailsParsingJavaScriptMandatoryPac) {
  // Test what happens when the ProxyResolver fails that is configured to use a
  // mandatory PAC script. The download of the PAC script has already
  // succeeded but the PAC script contains no valid javascript.

  ProxyConfig config(
      ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy.pac")));
  config.set_pac_mandatory(true);

  auto config_service = std::make_unique<MockProxyConfigService>(config);

  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Start resolve request.
  GURL url("http://www.google.com/");
  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback.callback(), &request,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Check that nothing has been sent to the proxy resolver factory yet.
  ASSERT_EQ(0u, factory_ptr->pending_requests().size());

  // Downloading the PAC script succeeds.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, "invalid-script-contents");

  EXPECT_FALSE(fetcher_ptr->has_pending_request());
  ASSERT_EQ(0u, factory_ptr->pending_requests().size());

  // Since PacFileDecider failed to identify a valid PAC and PAC was
  // mandatory for this configuration, the ConfiguredProxyResolutionService must
  // not implicitly fall-back to DIRECT.
  EXPECT_EQ(ERR_MANDATORY_PROXY_CONFIGURATION_FAILED, callback.WaitForResult());
  EXPECT_FALSE(info.is_direct());
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       ProxyResolverFailsInJavaScriptMandatoryPac) {
  // Test what happens when the ProxyResolver fails that is configured to use a
  // mandatory PAC script. The download and setting of the PAC script have
  // already succeeded, so this corresponds with a javascript runtime error
  // while calling FindProxyForURL().

  ProxyConfig config(
      ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy.pac")));
  config.set_pac_mandatory(true);

  auto config_service = std::make_unique<MockProxyConfigService>(config);

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  // Start first resolve request.
  GURL url("http://www.google.com/");
  ProxyInfo info;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback1.callback(), &request,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // Fail the first resolve request in MockAsyncProxyResolver.
  resolver.pending_jobs()[0]->CompleteNow(ERR_FAILED);

  // As the proxy resolver failed the request and is configured for a mandatory
  // PAC script, ConfiguredProxyResolutionService must not implicitly fall-back
  // to DIRECT.
  EXPECT_EQ(ERR_MANDATORY_PROXY_CONFIGURATION_FAILED,
            callback1.WaitForResult());
  EXPECT_FALSE(info.is_direct());

  // The second resolve request will try to run through the proxy resolver,
  // regardless of whether the first request failed in it.
  TestCompletionCallback callback2;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info,
                            callback2.callback(), &request, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // This time we will have the resolver succeed (perhaps the PAC script has
  // a dependency on the current time).
  resolver.pending_jobs()[0]->results()->UseNamedProxy("foopy_valid:8080");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foopy_valid:8080]", info.proxy_chain().ToDebugString());
}

TEST_F(ConfiguredProxyResolutionServiceTest, ProxyFallback) {
  // Test what happens when we specify multiple proxy servers and some of them
  // are bad.

  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  GURL url("http://www.google.com/");

  // Get the proxy information.
  ProxyInfo info;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback1.callback(), &request,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // Set the result in proxy resolver.
  resolver.pending_jobs()[0]->results()->UseNamedProxy(
      "foopy1:8080;foopy2:9090");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // The first item is valid.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foopy1:8080]", info.proxy_chain().ToDebugString());

  EXPECT_FALSE(info.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info.proxy_resolve_end_time().is_null());
  EXPECT_LE(info.proxy_resolve_start_time(), info.proxy_resolve_end_time());
  base::TimeTicks proxy_resolve_start_time = info.proxy_resolve_start_time();
  base::TimeTicks proxy_resolve_end_time = info.proxy_resolve_end_time();

  // Fake an error on the proxy.
  EXPECT_TRUE(info.Fallback(ERR_PROXY_CONNECTION_FAILED, NetLogWithSource()));

  // Proxy times should not have been modified by fallback.
  EXPECT_EQ(proxy_resolve_start_time, info.proxy_resolve_start_time());
  EXPECT_EQ(proxy_resolve_end_time, info.proxy_resolve_end_time());

  // The second proxy should be specified.
  EXPECT_EQ("[foopy2:9090]", info.proxy_chain().ToDebugString());
  // Report back that the second proxy worked.  This will globally mark the
  // first proxy as bad.
  TestProxyFallbackProxyDelegate test_delegate;
  service.SetProxyDelegate(&test_delegate);
  service.ReportSuccess(info);
  EXPECT_EQ("[foopy1:8080]", test_delegate.proxy_chain().ToDebugString());
  EXPECT_EQ(ERR_PROXY_CONNECTION_FAILED,
            test_delegate.last_proxy_fallback_net_error());
  service.SetProxyDelegate(nullptr);
  EXPECT_EQ(1u, info.proxy_retry_info().size());
  EXPECT_TRUE(
      info.proxy_retry_info().contains(ProxyChain::FromSchemeHostAndPort(
          ProxyServer::SCHEME_HTTP, "foopy1", 8080)));

  TestCompletionCallback callback3;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info,
                            callback3.callback(), &request, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // Set the result in proxy resolver -- the second result is already known
  // to be bad, so we will not try to use it initially.
  resolver.pending_jobs()[0]->results()->UseNamedProxy(
      "foopy3:7070;foopy1:8080;foopy2:9090");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  EXPECT_THAT(callback3.WaitForResult(), IsOk());
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foopy3:7070]", info.proxy_chain().ToDebugString());

  // Proxy times should have been updated, so get them again.
  EXPECT_LE(proxy_resolve_end_time, info.proxy_resolve_start_time());
  EXPECT_FALSE(info.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info.proxy_resolve_end_time().is_null());
  EXPECT_LE(info.proxy_resolve_start_time(), info.proxy_resolve_end_time());
  proxy_resolve_start_time = info.proxy_resolve_start_time();
  proxy_resolve_end_time = info.proxy_resolve_end_time();

  // We fake another error. It should now try the third one.
  EXPECT_TRUE(info.Fallback(ERR_PROXY_CONNECTION_FAILED, NetLogWithSource()));
  EXPECT_EQ("[foopy2:9090]", info.proxy_chain().ToDebugString());

  // We fake another error. At this point we have tried all of the
  // proxy servers we thought were valid; next we try the proxy server
  // that was in our bad proxies map (foopy1:8080).
  EXPECT_TRUE(info.Fallback(ERR_PROXY_CONNECTION_FAILED, NetLogWithSource()));
  EXPECT_EQ("[foopy1:8080]", info.proxy_chain().ToDebugString());

  // Fake another error, the last proxy is gone, the list should now be empty,
  // so there is nothing left to try.
  EXPECT_FALSE(info.Fallback(ERR_PROXY_CONNECTION_FAILED, NetLogWithSource()));
  EXPECT_FALSE(info.is_direct());
  EXPECT_TRUE(info.is_empty());

  // Proxy times should not have been modified by fallback.
  EXPECT_EQ(proxy_resolve_start_time, info.proxy_resolve_start_time());
  EXPECT_EQ(proxy_resolve_end_time, info.proxy_resolve_end_time());

  // Look up proxies again
  TestCompletionCallback callback7;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info,
                            callback7.callback(), &request, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // This time, the first 3 results have been found to be bad, but only the
  // first proxy has been confirmed ...
  resolver.pending_jobs()[0]->results()->UseNamedProxy(
      "foopy1:8080;foopy3:7070;foopy2:9090;foopy4:9091");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // ... therefore, we should see the second proxy first.
  EXPECT_THAT(callback7.WaitForResult(), IsOk());
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foopy3:7070]", info.proxy_chain().ToDebugString());

  EXPECT_LE(proxy_resolve_end_time, info.proxy_resolve_start_time());
  EXPECT_FALSE(info.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info.proxy_resolve_end_time().is_null());
  // TODO(nsylvain): Test that the proxy can be retried after the delay.
}

// This test is similar to ProxyFallback, but this time we have an explicit
// fallback choice to DIRECT.
TEST_F(ConfiguredProxyResolutionServiceTest, ProxyFallbackToDirect) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  GURL url("http://www.google.com/");

  // Get the proxy information.
  ProxyInfo info;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback1.callback(), &request1,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // Set the result in proxy resolver.
  resolver.pending_jobs()[0]->results()->UsePacString(
      "PROXY foopy1:8080; PROXY foopy2:9090; DIRECT");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // Get the first result.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foopy1:8080]", info.proxy_chain().ToDebugString());

  // Fake an error on the proxy.
  EXPECT_TRUE(info.Fallback(ERR_PROXY_CONNECTION_FAILED, NetLogWithSource()));

  // Now we get back the second proxy.
  EXPECT_EQ("[foopy2:9090]", info.proxy_chain().ToDebugString());

  // Fake an error on this proxy as well.
  EXPECT_TRUE(info.Fallback(ERR_PROXY_CONNECTION_FAILED, NetLogWithSource()));

  // Finally, we get back DIRECT.
  EXPECT_TRUE(info.is_direct());

  EXPECT_FALSE(info.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info.proxy_resolve_end_time().is_null());
  EXPECT_LE(info.proxy_resolve_start_time(), info.proxy_resolve_end_time());

  // Now we tell the proxy service that even DIRECT failed.
  // There was nothing left to try after DIRECT, so we are out of
  // choices.
  EXPECT_FALSE(info.Fallback(ERR_PROXY_CONNECTION_FAILED, NetLogWithSource()));
}

TEST_F(ConfiguredProxyResolutionServiceTest, ProxyFallback_BadConfig) {
  // Test proxy failover when the configuration is bad.

  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  GURL url("http://www.google.com/");

  // Get the proxy information.
  ProxyInfo info;
  TestCompletionCallback callback1;
  TestResolveProxyDelegate delegate;
  std::unique_ptr<ProxyResolutionRequest> request;
  service.SetProxyDelegate(&delegate);
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback1.callback(), &request,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);
  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  resolver.pending_jobs()[0]->results()->UseNamedProxy(
      "foopy1:8080;foopy2:9090");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // The first item is valid.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foopy1:8080]", info.proxy_chain().ToDebugString());

  // Fake a proxy error.
  EXPECT_TRUE(info.Fallback(ERR_PROXY_CONNECTION_FAILED, NetLogWithSource()));

  // The first proxy is ignored, and the second one is selected.
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foopy2:9090]", info.proxy_chain().ToDebugString());

  // Persist foopy1's failure to |service|'s cache of bad proxies, so it will
  // be considered by subsequent calls to ResolveProxy().
  service.ReportSuccess(info);

  // Fake a PAC failure.
  ProxyInfo info2;
  TestCompletionCallback callback2;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info2,
                            callback2.callback(), &request, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // This simulates a javascript runtime error in the PAC script.
  resolver.pending_jobs()[0]->CompleteNow(ERR_FAILED);

  // Although the resolver failed, the ConfiguredProxyResolutionService will
  // implicitly fall-back to a DIRECT connection.
  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_TRUE(info2.is_direct());
  EXPECT_FALSE(info2.is_empty());

  // The PAC script will work properly next time and successfully return a
  // proxy list. Since we have not marked the configuration as bad, it should
  // "just work" the next time we call it.
  ProxyInfo info3;
  TestCompletionCallback callback3;
  std::unique_ptr<ProxyResolutionRequest> request3;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info3,
                            callback3.callback(), &request3, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  resolver.pending_jobs()[0]->results()->UseNamedProxy(
      "foopy1:8080;foopy2:9090");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // The first proxy was deprioritized since it was added to the bad proxies
  // list by the earlier ReportSuccess().
  EXPECT_THAT(callback3.WaitForResult(), IsOk());
  EXPECT_FALSE(info3.is_direct());
  EXPECT_EQ("[foopy2:9090]", info3.proxy_chain().ToDebugString());
  EXPECT_EQ(2u, info3.proxy_list().size());

  EXPECT_FALSE(info.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info.proxy_resolve_end_time().is_null());
  EXPECT_LE(info.proxy_resolve_start_time(), info.proxy_resolve_end_time());

  EXPECT_EQ(3, delegate.num_resolve_proxy_called());
}

TEST_F(ConfiguredProxyResolutionServiceTest, ProxyFallback_BadConfigMandatory) {
  // Test proxy failover when the configuration is bad.

  ProxyConfig config(
      ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy.pac")));

  config.set_pac_mandatory(true);
  auto config_service = std::make_unique<MockProxyConfigService>(config);

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  GURL url("http://www.google.com/");

  // Get the proxy information.
  ProxyInfo info;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback1.callback(), &request1,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);
  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  resolver.pending_jobs()[0]->results()->UseNamedProxy(
      "foopy1:8080;foopy2:9090");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // The first item is valid.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foopy1:8080]", info.proxy_chain().ToDebugString());

  // Fake a proxy error.
  EXPECT_TRUE(info.Fallback(ERR_PROXY_CONNECTION_FAILED, NetLogWithSource()));

  // The first proxy is ignored, and the second one is selected.
  EXPECT_FALSE(info.is_direct());
  EXPECT_EQ("[foopy2:9090]", info.proxy_chain().ToDebugString());

  // Persist foopy1's failure to |service|'s cache of bad proxies, so it will
  // be considered by subsequent calls to ResolveProxy().
  service.ReportSuccess(info);

  // Fake a PAC failure.
  ProxyInfo info2;
  TestCompletionCallback callback3;
  std::unique_ptr<ProxyResolutionRequest> request3;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info2,
                            callback3.callback(), &request3, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  // This simulates a javascript runtime error in the PAC script.
  resolver.pending_jobs()[0]->CompleteNow(ERR_FAILED);

  // Although the resolver failed, the ConfiguredProxyResolutionService will NOT
  // fall-back to a DIRECT connection as it is configured as mandatory.
  EXPECT_EQ(ERR_MANDATORY_PROXY_CONFIGURATION_FAILED,
            callback3.WaitForResult());
  EXPECT_FALSE(info2.is_direct());
  EXPECT_TRUE(info2.is_empty());

  // The PAC script will work properly next time and successfully return a
  // proxy list. Since we have not marked the configuration as bad, it should
  // "just work" the next time we call it.
  ProxyInfo info3;
  TestCompletionCallback callback4;
  std::unique_ptr<ProxyResolutionRequest> request4;
  rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info3,
                            callback4.callback(), &request4, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

  resolver.pending_jobs()[0]->results()->UseNamedProxy(
      "foopy1:8080;foopy2:9090");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // The first proxy was deprioritized since it was added to the bad proxies
  // list by the earlier ReportSuccess().
  EXPECT_THAT(callback4.WaitForResult(), IsOk());
  EXPECT_FALSE(info3.is_direct());
  EXPECT_EQ("[foopy2:9090]", info3.proxy_chain().ToDebugString());
  EXPECT_EQ(2u, info3.proxy_list().size());
}

TEST_F(ConfiguredProxyResolutionServiceTest, ProxyBypassList) {
  // Test that the proxy bypass rules are consulted.

  std::array<TestCompletionCallback, 2> callback;
  std::array<ProxyInfo, 2> info;
  ProxyConfig config;
  config.proxy_rules().ParseFromString("foopy1:8080;foopy2:9090");
  config.set_auto_detect(false);
  config.proxy_rules().bypass_rules.ParseFromString("*.org");

  ConfiguredProxyResolutionService service(
      std::make_unique<MockProxyConfigService>(config), nullptr,
      mock_host_resolver_.get(), nullptr,
      /*quick_check_enabled=*/true);

  int rv;
  GURL url1("http://www.webkit.org");
  GURL url2("http://www.webkit.com");
  std::unique_ptr<ProxyResolutionRequest> request1;
  std::unique_ptr<ProxyResolutionRequest> request2;

  // Request for a .org domain should bypass proxy.
  rv = service.ResolveProxy(url1, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info[0],
                            callback[0].callback(), &request1,
                            NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_TRUE(info[0].is_direct());

  // Request for a .com domain hits the proxy.
  rv = service.ResolveProxy(url2, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info[1],
                            callback[1].callback(), &request2,
                            NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_EQ("[foopy1:8080]", info[1].proxy_chain().ToDebugString());
}

TEST_F(ConfiguredProxyResolutionServiceTest, PerProtocolProxyTests) {
  ProxyConfig config;
  config.proxy_rules().ParseFromString("http=foopy1:8080;https=foopy2:8080");
  config.set_auto_detect(false);
  std::unique_ptr<ProxyResolutionRequest> request;
  {
    ConfiguredProxyResolutionService service(
        std::make_unique<MockProxyConfigService>(config), nullptr,
        mock_host_resolver_.get(), nullptr,
        /*quick_check_enabled=*/true);
    GURL test_url("http://www.msn.com");
    ProxyInfo info;
    TestCompletionCallback callback;
    int rv = service.ResolveProxy(
        test_url, std::string(), NetworkAnonymizationKey(),
        handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
        NetLogWithSource(), DEFAULT_PRIORITY);
    EXPECT_THAT(rv, IsOk());
    EXPECT_FALSE(info.is_direct());
    EXPECT_EQ("[foopy1:8080]", info.proxy_chain().ToDebugString());
  }
  {
    ConfiguredProxyResolutionService service(
        std::make_unique<MockProxyConfigService>(config), nullptr,
        mock_host_resolver_.get(), nullptr,
        /*quick_check_enabled=*/true);
    GURL test_url("ftp://ftp.google.com");
    ProxyInfo info;
    TestCompletionCallback callback;
    int rv = service.ResolveProxy(
        test_url, std::string(), NetworkAnonymizationKey(),
        handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
        NetLogWithSource(), DEFAULT_PRIORITY);
    EXPECT_THAT(rv, IsOk());
    EXPECT_TRUE(info.is_direct());
    EXPECT_EQ("[direct://]", info.proxy_chain().ToDebugString());
  }
  {
    ConfiguredProxyResolutionService service(
        std::make_unique<MockProxyConfigService>(config), nullptr,
        mock_host_resolver_.get(), nullptr,
        /*quick_check_enabled=*/true);
    GURL test_url("https://webbranch.techcu.com");
    ProxyInfo info;
    TestCompletionCallback callback;
    int rv = service.ResolveProxy(
        test_url, std::string(), NetworkAnonymizationKey(),
        handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
        NetLogWithSource(), DEFAULT_PRIORITY);
    EXPECT_THAT(rv, IsOk());
    EXPECT_FALSE(info.is_direct());
    EXPECT_EQ("[foopy2:8080]", info.proxy_chain().ToDebugString());
  }
  {
    config.proxy_rules().ParseFromString("foopy1:8080");
    ConfiguredProxyResolutionService service(
        std::make_unique<MockProxyConfigService>(config), nullptr,
        mock_host_resolver_.get(), nullptr,
        /*quick_check_enabled=*/true);
    GURL test_url("http://www.microsoft.com");
    ProxyInfo info;
    TestCompletionCallback callback;
    int rv = service.ResolveProxy(
        test_url, std::string(), NetworkAnonymizationKey(),
        handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
        NetLogWithSource(), DEFAULT_PRIORITY);
    EXPECT_THAT(rv, IsOk());
    EXPECT_FALSE(info.is_direct());
    EXPECT_EQ("[foopy1:8080]", info.proxy_chain().ToDebugString());
  }
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       ProxyConfigTrafficAnnotationPropagates) {
  // Test that the proxy config source is set correctly when resolving proxies
  // using manual proxy rules. Namely, the config source should only be set if
  // any of the rules were applied.
  std::unique_ptr<ProxyResolutionRequest> request;
  {
    ProxyConfig config;
    config.proxy_rules().ParseFromString("https=foopy2:8080");
    ConfiguredProxyResolutionService service(
        std::make_unique<MockProxyConfigService>(config), nullptr,
        mock_host_resolver_.get(), nullptr,
        /*quick_check_enabled=*/true);
    GURL test_url("http://www.google.com");
    ProxyInfo info;
    TestCompletionCallback callback;
    int rv = service.ResolveProxy(
        test_url, std::string(), NetworkAnonymizationKey(),
        handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
        NetLogWithSource(), DEFAULT_PRIORITY);
    ASSERT_THAT(rv, IsOk());
    // Should be test, even if there are no HTTP proxies configured.
    EXPECT_EQ(MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
              info.traffic_annotation());
  }
  {
    ProxyConfig config;
    config.proxy_rules().ParseFromString("https=foopy2:8080");
    ConfiguredProxyResolutionService service(
        std::make_unique<MockProxyConfigService>(config), nullptr,
        mock_host_resolver_.get(), nullptr,
        /*quick_check_enabled=*/true);
    GURL test_url("https://www.google.com");
    ProxyInfo info;
    TestCompletionCallback callback;
    int rv = service.ResolveProxy(
        test_url, std::string(), NetworkAnonymizationKey(),
        handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
        NetLogWithSource(), DEFAULT_PRIORITY);
    ASSERT_THAT(rv, IsOk());
    // Used the HTTPS proxy. So traffic annotation should test.
    EXPECT_EQ(MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
              info.traffic_annotation());
  }
  {
    ProxyConfig config;
    ConfiguredProxyResolutionService service(
        std::make_unique<MockProxyConfigService>(config), nullptr,
        mock_host_resolver_.get(), nullptr,
        /*quick_check_enabled=*/true);
    GURL test_url("http://www.google.com");
    ProxyInfo info;
    TestCompletionCallback callback;
    int rv = service.ResolveProxy(
        test_url, std::string(), NetworkAnonymizationKey(),
        handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
        NetLogWithSource(), DEFAULT_PRIORITY);
    ASSERT_THAT(rv, IsOk());
    // ProxyConfig is empty. Traffic annotation should still be TEST.
    EXPECT_EQ(MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
              info.traffic_annotation());
  }
}

// If only HTTP and a SOCKS proxy are specified, check if ftp/https queries
// fall back to the SOCKS proxy.
TEST_F(ConfiguredProxyResolutionServiceTest, DefaultProxyFallbackToSOCKS) {
  ProxyConfig config;
  config.proxy_rules().ParseFromString("http=foopy1:8080;socks=foopy2:1080");
  config.set_auto_detect(false);
  EXPECT_EQ(ProxyConfig::ProxyRules::Type::PROXY_LIST_PER_SCHEME,
            config.proxy_rules().type);

  std::unique_ptr<ProxyResolutionRequest> request;
  {
    ConfiguredProxyResolutionService service(
        std::make_unique<MockProxyConfigService>(config), nullptr,
        mock_host_resolver_.get(), nullptr,
        /*quick_check_enabled=*/true);
    GURL test_url("http://www.msn.com");
    ProxyInfo info;
    TestCompletionCallback callback;
    int rv = service.ResolveProxy(
        test_url, std::string(), NetworkAnonymizationKey(),
        handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
        NetLogWithSource(), DEFAULT_PRIORITY);
    EXPECT_THAT(rv, IsOk());
    EXPECT_FALSE(info.is_direct());
    EXPECT_EQ("[foopy1:8080]", info.proxy_chain().ToDebugString());
  }
  {
    ConfiguredProxyResolutionService service(
        std::make_unique<MockProxyConfigService>(config), nullptr,
        mock_host_resolver_.get(), nullptr,
        /*quick_check_enabled=*/true);
    GURL test_url("ftp://ftp.google.com");
    ProxyInfo info;
    TestCompletionCallback callback;
    int rv = service.ResolveProxy(
        test_url, std::string(), NetworkAnonymizationKey(),
        handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
        NetLogWithSource(), DEFAULT_PRIORITY);
    EXPECT_THAT(rv, IsOk());
    EXPECT_FALSE(info.is_direct());
    EXPECT_EQ("[socks4://foopy2:1080]", info.proxy_chain().ToDebugString());
  }
  {
    ConfiguredProxyResolutionService service(
        std::make_unique<MockProxyConfigService>(config), nullptr,
        mock_host_resolver_.get(), nullptr,
        /*quick_check_enabled=*/true);
    GURL test_url("https://webbranch.techcu.com");
    ProxyInfo info;
    TestCompletionCallback callback;
    int rv = service.ResolveProxy(
        test_url, std::string(), NetworkAnonymizationKey(),
        handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
        NetLogWithSource(), DEFAULT_PRIORITY);
    EXPECT_THAT(rv, IsOk());
    EXPECT_FALSE(info.is_direct());
    EXPECT_EQ("[socks4://foopy2:1080]", info.proxy_chain().ToDebugString());
  }
  {
    ConfiguredProxyResolutionService service(
        std::make_unique<MockProxyConfigService>(config), nullptr,
        mock_host_resolver_.get(), nullptr,
        /*quick_check_enabled=*/true);
    GURL test_url("unknown://www.microsoft.com");
    ProxyInfo info;
    TestCompletionCallback callback;
    int rv = service.ResolveProxy(
        test_url, std::string(), NetworkAnonymizationKey(),
        handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
        NetLogWithSource(), DEFAULT_PRIORITY);
    EXPECT_THAT(rv, IsOk());
    EXPECT_FALSE(info.is_direct());
    EXPECT_EQ("[socks4://foopy2:1080]", info.proxy_chain().ToDebugString());
  }
}

// Test cancellation of an in-progress request.
TEST_F(ConfiguredProxyResolutionServiceTest, CancelInProgressRequest) {
  const GURL url1("http://request1");
  const GURL url2("http://request2");
  const GURL url3("http://request3");
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  // Start 3 requests.

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(url1, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info1,
                                callback1.callback(), &request1,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Successfully initialize the PAC script.
  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  GetPendingJobsForURLs(resolver, url1);

  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(url2, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info2,
                            callback2.callback(), &request2, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  GetPendingJobsForURLs(resolver, url1, url2);

  ProxyInfo info3;
  TestCompletionCallback callback3;
  std::unique_ptr<ProxyResolutionRequest> request3;
  rv = service.ResolveProxy(url3, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info3,
                            callback3.callback(), &request3, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  GetPendingJobsForURLs(resolver, url1, url2, url3);

  // Cancel the second request
  request2.reset();

  JobMap jobs = GetPendingJobsForURLs(resolver, url1, url3);

  // Complete the two un-cancelled jobs.
  // We complete the last one first, just to mix it up a bit.
  jobs[url3]->results()->UseNamedProxy("request3:80");
  jobs[url3]->CompleteNow(OK);  // dsaadsasd

  jobs[url1]->results()->UseNamedProxy("request1:80");
  jobs[url1]->CompleteNow(OK);

  EXPECT_EQ(OK, callback1.WaitForResult());
  EXPECT_EQ("[request1:80]", info1.proxy_chain().ToDebugString());

  EXPECT_FALSE(callback2.have_result());  // Cancelled.
  GetCancelledJobsForURLs(resolver, url2);

  EXPECT_THAT(callback3.WaitForResult(), IsOk());
  EXPECT_EQ("[request3:80]", info3.proxy_chain().ToDebugString());
}

// Test the initial PAC download for resolver that expects bytes.
TEST_F(ConfiguredProxyResolutionServiceTest, InitialPACScriptDownload) {
  const GURL url1("http://request1");
  const GURL url2("http://request2");
  const GURL url3("http://request3");
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Start 3 requests.

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(url1, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info1,
                                callback1.callback(), &request1,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // The first request should have triggered download of PAC script.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());

  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(url2, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info2,
                            callback2.callback(), &request2, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ProxyInfo info3;
  TestCompletionCallback callback3;
  std::unique_ptr<ProxyResolutionRequest> request3;
  rv = service.ResolveProxy(url3, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info3,
                            callback3.callback(), &request3, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Nothing has been sent to the factory yet.
  EXPECT_TRUE(factory_ptr->pending_requests().empty());

  EXPECT_EQ(LOAD_STATE_DOWNLOADING_PAC_FILE, request1->GetLoadState());
  EXPECT_EQ(LOAD_STATE_DOWNLOADING_PAC_FILE, request2->GetLoadState());
  EXPECT_EQ(LOAD_STATE_DOWNLOADING_PAC_FILE, request3->GetLoadState());

  // At this point the ConfiguredProxyResolutionService should be waiting for
  // the PacFileFetcher to invoke its completion callback, notifying it of PAC
  // script download completion.
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  // Now that the PAC script is downloaded, it will have been sent to the proxy
  // resolver.
  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  JobMap jobs = GetPendingJobsForURLs(resolver, url1, url2, url3);

  EXPECT_EQ(LOAD_STATE_RESOLVING_PROXY_FOR_URL, request1->GetLoadState());
  EXPECT_EQ(LOAD_STATE_RESOLVING_PROXY_FOR_URL, request2->GetLoadState());
  EXPECT_EQ(LOAD_STATE_RESOLVING_PROXY_FOR_URL, request3->GetLoadState());

  // Complete all the jobs (in some order).

  jobs[url3]->results()->UseNamedProxy("request3:80");
  jobs[url3]->CompleteNow(OK);

  jobs[url1]->results()->UseNamedProxy("request1:80");
  jobs[url1]->CompleteNow(OK);

  jobs[url2]->results()->UseNamedProxy("request2:80");
  jobs[url2]->CompleteNow(OK);

  // Complete and verify that jobs ran as expected.
  EXPECT_EQ(OK, callback1.WaitForResult());
  // ProxyResolver::GetProxyForURL() to take a std::unique_ptr<Request>* rather
  // than a RequestHandle* (patchset #11 id:200001 of
  // https://codereview.chromium.org/1439053002/ )
  EXPECT_EQ("[request1:80]", info1.proxy_chain().ToDebugString());
  EXPECT_FALSE(info1.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info1.proxy_resolve_end_time().is_null());
  EXPECT_LE(info1.proxy_resolve_start_time(), info1.proxy_resolve_end_time());

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_EQ("[request2:80]", info2.proxy_chain().ToDebugString());
  EXPECT_FALSE(info2.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info2.proxy_resolve_end_time().is_null());
  EXPECT_LE(info2.proxy_resolve_start_time(), info2.proxy_resolve_end_time());

  EXPECT_THAT(callback3.WaitForResult(), IsOk());
  EXPECT_EQ("[request3:80]", info3.proxy_chain().ToDebugString());
  EXPECT_FALSE(info3.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info3.proxy_resolve_end_time().is_null());
  EXPECT_LE(info3.proxy_resolve_start_time(), info3.proxy_resolve_end_time());
}

// Test changing the PacFileFetcher while PAC download is in progress.
TEST_F(ConfiguredProxyResolutionServiceTest,
       ChangeScriptFetcherWhilePACDownloadInProgress) {
  const GURL url1("http://request1");
  const GURL url2("http://request2");
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Start 2 jobs.

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(url1, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info1,
                                callback1.callback(), &request1,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // The first request should have triggered download of PAC script.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());

  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(url2, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info2,
                            callback2.callback(), &request2, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // At this point the ConfiguredProxyResolutionService should be waiting for
  // the PacFileFetcher to invoke its completion callback, notifying it of PAC
  // script download completion.

  // We now change out the ConfiguredProxyResolutionService's script fetcher. We
  // should restart the initialization with the new fetcher.

  fetcher = std::make_unique<MockPacFileFetcher>();
  fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Nothing has been sent to the factory yet.
  EXPECT_TRUE(factory_ptr->pending_requests().empty());

  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  // Now that the PAC script is downloaded, it will have been sent to the proxy
  // resolver.
  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  GetPendingJobsForURLs(resolver, url1, url2);
}

// Test cancellation of a request, while the PAC script is being fetched.
TEST_F(ConfiguredProxyResolutionServiceTest, CancelWhilePACFetching) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();

  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Start 3 requests.
  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  RecordingNetLogObserver net_log_observer;
  int rv = service.ResolveProxy(
      GURL("http://request1"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info1, callback1.callback(), &request1,
      NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // The first request should have triggered download of PAC script.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());

  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(
      GURL("http://request2"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info2, callback2.callback(), &request2,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ProxyInfo info3;
  TestCompletionCallback callback3;
  std::unique_ptr<ProxyResolutionRequest> request3;
  rv = service.ResolveProxy(
      GURL("http://request3"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info3, callback3.callback(), &request3,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Nothing has been sent to the factory yet.
  EXPECT_TRUE(factory_ptr->pending_requests().empty());

  // Cancel the first 2 jobs.
  request1.reset();
  request2.reset();

  // At this point the ConfiguredProxyResolutionService should be waiting for
  // the PacFileFetcher to invoke its completion callback, notifying it of PAC
  // script download completion.
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  // Now that the PAC script is downloaded, it will have been sent to the
  // proxy resolver.
  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(GURL("http://request3"), resolver.pending_jobs()[0]->url());

  // Complete all the jobs.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("request3:80");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  EXPECT_THAT(callback3.WaitForResult(), IsOk());
  EXPECT_EQ("[request3:80]", info3.proxy_chain().ToDebugString());

  EXPECT_TRUE(resolver.cancelled_jobs().empty());

  EXPECT_FALSE(callback1.have_result());  // Cancelled.
  EXPECT_FALSE(callback2.have_result());  // Cancelled.

  auto entries1 = net_log_observer.GetEntries();

  // Check the NetLog for request 1 (which was cancelled) got filled properly.
  EXPECT_EQ(4u, entries1.size());
  EXPECT_TRUE(LogContainsBeginEvent(entries1, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries1, 1,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));
  // Note that PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC is never completed
  // before the cancellation occurred.
  EXPECT_TRUE(LogContainsEvent(entries1, 2, NetLogEventType::CANCELLED,
                               NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEndEvent(entries1, 3,
                                  NetLogEventType::PROXY_RESOLUTION_SERVICE));
}

// Test that if auto-detect fails, we fall-back to the custom pac.
TEST_F(ConfiguredProxyResolutionServiceTest,
       FallbackFromAutodetectToCustomPac) {
  const GURL url1("http://request1");
  const GURL url2("http://request2");
  ProxyConfig config;
  config.set_auto_detect(true);
  config.set_pac_url(GURL("http://foopy/proxy.pac"));
  config.proxy_rules().ParseFromString("http=foopy:80");  // Won't be used.

  auto config_service = std::make_unique<MockProxyConfigService>(config);
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Start 2 requests.

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(url1, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info1,
                                callback1.callback(), &request1,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(url2, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info2,
                            callback2.callback(), &request2, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Check that nothing has been sent to the proxy resolver factory yet.
  ASSERT_EQ(0u, factory_ptr->pending_requests().size());

  // It should be trying to auto-detect first -- FAIL the autodetect during
  // the script download.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://wpad/wpad.dat"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(ERR_FAILED, std::string());

  // Next it should be trying the custom PAC url.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  // Now finally, the pending jobs should have been sent to the resolver
  // (which was initialized with custom PAC script).

  JobMap jobs = GetPendingJobsForURLs(resolver, url1, url2);

  // Complete the pending jobs.
  jobs[url2]->results()->UseNamedProxy("request2:80");
  jobs[url2]->CompleteNow(OK);
  jobs[url1]->results()->UseNamedProxy("request1:80");
  jobs[url1]->CompleteNow(OK);

  // Verify that jobs ran as expected.
  EXPECT_EQ(OK, callback1.WaitForResult());
  // ProxyResolver::GetProxyForURL() to take a std::unique_ptr<Request>* rather
  // than a RequestHandle* (patchset #11 id:200001 of
  // https://codereview.chromium.org/1439053002/ )
  EXPECT_EQ("[request1:80]", info1.proxy_chain().ToDebugString());
  EXPECT_FALSE(info1.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info1.proxy_resolve_end_time().is_null());
  EXPECT_LE(info1.proxy_resolve_start_time(), info1.proxy_resolve_end_time());

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_EQ("[request2:80]", info2.proxy_chain().ToDebugString());
  EXPECT_FALSE(info2.proxy_resolve_start_time().is_null());
  EXPECT_FALSE(info2.proxy_resolve_end_time().is_null());
  EXPECT_LE(info2.proxy_resolve_start_time(), info2.proxy_resolve_end_time());
}

// This is the same test as FallbackFromAutodetectToCustomPac, except
// the auto-detect script fails parsing rather than downloading.
TEST_F(ConfiguredProxyResolutionServiceTest,
       FallbackFromAutodetectToCustomPac2) {
  const GURL url1("http://request1");
  const GURL url2("http://request2");
  ProxyConfig config;
  config.set_auto_detect(true);
  config.set_pac_url(GURL("http://foopy/proxy.pac"));
  config.proxy_rules().ParseFromString("http=foopy:80");  // Won't be used.

  auto config_service = std::make_unique<MockProxyConfigService>(config);
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Start 2 requests.

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(url1, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info1,
                                callback1.callback(), &request1,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(url2, std::string(), NetworkAnonymizationKey(),
                            handles::kInvalidNetworkHandle, &info2,
                            callback2.callback(), &request2, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Check that nothing has been sent to the proxy resolver factory yet.
  ASSERT_EQ(0u, factory_ptr->pending_requests().size());

  // It should be trying to auto-detect first -- succeed the download.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://wpad/wpad.dat"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, "invalid-script-contents");

  // The script contents passed failed basic verification step (since didn't
  // contain token FindProxyForURL), so it was never passed to the resolver.

  // Next it should be trying the custom PAC url.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  // Now finally, the pending jobs should have been sent to the resolver
  // (which was initialized with custom PAC script).

  JobMap jobs = GetPendingJobsForURLs(resolver, url1, url2);

  // Complete the pending jobs.
  jobs[url2]->results()->UseNamedProxy("request2:80");
  jobs[url2]->CompleteNow(OK);
  jobs[url1]->results()->UseNamedProxy("request1:80");
  jobs[url1]->CompleteNow(OK);

  // Verify that jobs ran as expected.
  EXPECT_EQ(OK, callback1.WaitForResult());
  // ProxyResolver::GetProxyForURL() to take a std::unique_ptr<Request>* rather
  // than a RequestHandle* (patchset #11 id:200001 of
  // https://codereview.chromium.org/1439053002/ )
  EXPECT_EQ("[request1:80]", info1.proxy_chain().ToDebugString());

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_EQ("[request2:80]", info2.proxy_chain().ToDebugString());
}

// Test that if all of auto-detect, a custom PAC script, and manual settings
// are given, then we will try them in that order.
TEST_F(ConfiguredProxyResolutionServiceTest,
       FallbackFromAutodetectToCustomToManual) {
  ProxyConfig config;
  config.set_auto_detect(true);
  config.set_pac_url(GURL("http://foopy/proxy.pac"));
  config.proxy_rules().ParseFromString("http=foopy:80");

  auto config_service = std::make_unique<MockProxyConfigService>(config);
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Start 2 jobs.

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(
      GURL("http://request1"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info1, callback1.callback(), &request1,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(
      GURL("http://request2"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info2, callback2.callback(), &request2,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Check that nothing has been sent to the proxy resolver factory yet.
  ASSERT_EQ(0u, factory_ptr->pending_requests().size());

  // It should be trying to auto-detect first -- fail the download.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://wpad/wpad.dat"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(ERR_FAILED, std::string());

  // Next it should be trying the custom PAC url -- fail the download.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(ERR_FAILED, std::string());

  // Since we never managed to initialize a resolver, nothing should have been
  // sent to it.
  ASSERT_EQ(0u, factory_ptr->pending_requests().size());

  // Verify that jobs ran as expected -- they should have fallen back to
  // the manual proxy configuration for HTTP urls.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_EQ("[foopy:80]", info1.proxy_chain().ToDebugString());

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_EQ("[foopy:80]", info2.proxy_chain().ToDebugString());
}

// Test that the bypass rules are NOT applied when using autodetect.
TEST_F(ConfiguredProxyResolutionServiceTest, BypassDoesntApplyToPac) {
  ProxyConfig config;
  config.set_auto_detect(true);
  config.set_pac_url(GURL("http://foopy/proxy.pac"));
  config.proxy_rules().ParseFromString("http=foopy:80");  // Not used.
  config.proxy_rules().bypass_rules.ParseFromString("www.google.com");

  auto config_service = std::make_unique<MockProxyConfigService>(config);
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Start 1 requests.

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(
      GURL("http://www.google.com"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info1, callback1.callback(), &request1,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Check that nothing has been sent to the proxy resolver factory yet.
  ASSERT_EQ(0u, factory_ptr->pending_requests().size());

  // It should be trying to auto-detect first -- succeed the download.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://wpad/wpad.dat"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(GURL("http://www.google.com"), resolver.pending_jobs()[0]->url());

  // Complete the pending request.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("request1:80");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // Verify that request ran as expected.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_EQ("[request1:80]", info1.proxy_chain().ToDebugString());

  // Start another request, it should pickup the bypass item.
  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(
      GURL("http://www.google.com"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info2, callback2.callback(), &request2,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(GURL("http://www.google.com"), resolver.pending_jobs()[0]->url());

  // Complete the pending request.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("request2:80");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_EQ("[request2:80]", info2.proxy_chain().ToDebugString());
}

// Delete the ConfiguredProxyResolutionService while InitProxyResolver has an
// outstanding request to the script fetcher. When run under valgrind, should
// not have any memory errors (used to be that the PacFileFetcher was being
// deleted prior to the InitProxyResolver).
TEST_F(ConfiguredProxyResolutionServiceTest,
       DeleteWhileInitProxyResolverHasOutstandingFetch) {
  ProxyConfig config =
      ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy.pac"));

  auto config_service = std::make_unique<MockProxyConfigService>(config);
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Start 1 request.

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(
      GURL("http://www.google.com"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info1, callback1.callback(), &request1,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Check that nothing has been sent to the proxy resolver factory yet.
  ASSERT_EQ(0u, factory_ptr->pending_requests().size());

  // InitProxyResolver should have issued a request to the PacFileFetcher
  // and be waiting on that to complete.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());
}

// Delete the ConfiguredProxyResolutionService while InitProxyResolver has an
// outstanding request to the proxy resolver. When run under valgrind, should
// not have any memory errors (used to be that the ProxyResolver was being
// deleted prior to the InitProxyResolver).
TEST_F(ConfiguredProxyResolutionServiceTest,
       DeleteWhileInitProxyResolverHasOutstandingSet) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  GURL url("http://www.google.com/");

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback.callback(), &request,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  EXPECT_EQ(GURL("http://foopy/proxy.pac"),
            factory_ptr->pending_requests()[0]->script_data()->url());
}

// Test that when going from a configuration that required PAC to one
// that does NOT, we unset the variable |should_use_proxy_resolver_|.
TEST_F(ConfiguredProxyResolutionServiceTest, UpdateConfigFromPACToDirect) {
  ProxyConfig config = ProxyConfig::CreateAutoDetect();

  auto config_service = std::make_unique<MockProxyConfigService>(config);
  auto* config_service_ptr = config_service.get();
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  // Start 1 request.

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(
      GURL("http://www.google.com"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info1, callback1.callback(), &request1,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Successfully set the autodetect script.
  EXPECT_EQ(PacFileData::TYPE_AUTO_DETECT,
            factory_ptr->pending_requests()[0]->script_data()->type());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  // Complete the pending request.
  ASSERT_EQ(1u, resolver.pending_jobs().size());
  resolver.pending_jobs()[0]->results()->UseNamedProxy("request1:80");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // Verify that request ran as expected.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_EQ("[request1:80]", info1.proxy_chain().ToDebugString());

  // Force the ConfiguredProxyResolutionService to pull down a new proxy
  // configuration. (Even though the configuration isn't old/bad).
  //
  // This new configuration no longer has auto_detect set, so
  // jobs should complete synchronously now as direct-connect.
  config_service_ptr->SetConfig(ProxyConfigWithAnnotation::CreateDirect());

  // Start another request -- the effective configuration has changed.
  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(
      GURL("http://www.google.com"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info2, callback2.callback(), &request2,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());

  EXPECT_TRUE(info2.is_direct());
}

TEST_F(ConfiguredProxyResolutionServiceTest, NetworkChangeTriggersPacRefetch) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();

  RecordingNetLogObserver observer;

  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      net::NetLog::Get(),
      /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Disable the "wait after IP address changes" hack, so this unit-test can
  // complete quickly.
  service.set_stall_proxy_auto_config_delay(base::TimeDelta());

  // Start 1 request.

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(
      GURL("http://request1"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info1, callback1.callback(), &request1,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // The first request should have triggered initial download of PAC script.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());

  // Nothing has been sent to the factory yet.
  EXPECT_TRUE(factory_ptr->pending_requests().empty());

  // At this point the ConfiguredProxyResolutionService should be waiting for
  // the PacFileFetcher to invoke its completion callback, notifying it of PAC
  // script download completion.
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  // Now that the PAC script is downloaded, the request will have been sent to
  // the proxy resolver.
  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(GURL("http://request1"), resolver.pending_jobs()[0]->url());

  // Complete the pending request.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("request1:80");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // Wait for completion callback, and verify that the request ran as expected.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_EQ("[request1:80]", info1.proxy_chain().ToDebugString());

  // Now simluate a change in the network. The ProxyConfigService is still
  // going to return the same PAC URL as before, but this URL needs to be
  // refetched on the new network.
  NetworkChangeNotifier::NotifyObserversOfIPAddressChangeForTests();
  base::RunLoop().RunUntilIdle();  // Notification happens async.

  // Start a second request.
  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(
      GURL("http://request2"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info2, callback2.callback(), &request2,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // This second request should have triggered the re-download of the PAC
  // script (since we marked the network as having changed).
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());

  // Nothing has been sent to the factory yet.
  EXPECT_TRUE(factory_ptr->pending_requests().empty());

  // Simulate the PAC script fetch as having completed (this time with
  // different data).
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript2);

  // Now that the PAC script is downloaded, the second request will have been
  // sent to the proxy resolver.
  EXPECT_EQ(kValidPacScript216,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(GURL("http://request2"), resolver.pending_jobs()[0]->url());

  // Complete the pending second request.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("request2:80");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // Wait for completion callback, and verify that the request ran as expected.
  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_EQ("[request2:80]", info2.proxy_chain().ToDebugString());

  // Check that the expected events were output to the log stream. In particular
  // PROXY_CONFIG_CHANGED should have only been emitted once (for the initial
  // setup), and NOT a second time when the IP address changed.
  auto entries = observer.GetEntries();

  EXPECT_TRUE(LogContainsEntryWithType(entries, 0,
                                       NetLogEventType::PROXY_CONFIG_CHANGED));
  ASSERT_EQ(9u, entries.size());
  for (size_t i = 1; i < entries.size(); ++i)
    EXPECT_NE(NetLogEventType::PROXY_CONFIG_CHANGED, entries[i].type);
}

// This test verifies that the PAC script specified by the settings is
// periodically polled for changes. Specifically, if the initial fetch fails due
// to a network error, we will eventually re-configure the service to use the
// script once it becomes available.
TEST_F(ConfiguredProxyResolutionServiceTest, PACScriptRefetchAfterFailure) {
  // Change the retry policy to wait a mere 1 ms before retrying, so the test
  // runs quickly.
  ImmediatePollPolicy poll_policy;
  ConfiguredProxyResolutionService::SetPacScriptPollPolicyForTesting(
      &poll_policy);

  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Start 1 request.

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(
      GURL("http://request1"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info1, callback1.callback(), &request1,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // The first request should have triggered initial download of PAC script.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());

  // Nothing has been sent to the factory yet.
  EXPECT_TRUE(factory_ptr->pending_requests().empty());

  // At this point the ConfiguredProxyResolutionService should be waiting for
  // the PacFileFetcher to invoke its completion callback, notifying it of PAC
  // script download completion.
  //
  // We simulate a failed download attempt, the proxy service should now
  // fall-back to DIRECT connections.
  fetcher_ptr->NotifyFetchCompletion(ERR_FAILED, std::string());

  ASSERT_TRUE(factory_ptr->pending_requests().empty());

  // Wait for completion callback, and verify it used DIRECT.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_TRUE(info1.is_direct());

  // At this point we have initialized the proxy service using a PAC script,
  // however it failed and fell-back to DIRECT.
  //
  // A background task to periodically re-check the PAC script for validity will
  // have been started. We will now wait for the next download attempt to start.
  //
  // Note that we shouldn't have to wait long here, since our test enables a
  // special unit-test mode.
  fetcher_ptr->WaitUntilFetch();

  ASSERT_TRUE(factory_ptr->pending_requests().empty());

  // Make sure that our background checker is trying to download the expected
  // PAC script (same one as before). This time we will simulate a successful
  // download of the script.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  base::RunLoop().RunUntilIdle();

  // Now that the PAC script is downloaded, it should be used to initialize the
  // ProxyResolver. Simulate a successful parse.
  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  // At this point the ConfiguredProxyResolutionService should have
  // re-configured itself to use the PAC script (thereby recovering from the
  // initial fetch failure). We will verify that the next Resolve request uses
  // the resolver rather than DIRECT.

  // Start a second request.
  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(
      GURL("http://request2"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info2, callback2.callback(), &request2,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Check that it was sent to the resolver.
  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(GURL("http://request2"), resolver.pending_jobs()[0]->url());

  // Complete the pending second request.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("request2:80");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // Wait for completion callback, and verify that the request ran as expected.
  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_EQ("[request2:80]", info2.proxy_chain().ToDebugString());
}

// This test verifies that the PAC script specified by the settings is
// periodically polled for changes. Specifically, if the initial fetch succeeds,
// however at a later time its *contents* change, we will eventually
// re-configure the service to use the new script.
TEST_F(ConfiguredProxyResolutionServiceTest,
       PACScriptRefetchAfterContentChange) {
  // Change the retry policy to wait a mere 1 ms before retrying, so the test
  // runs quickly.
  ImmediatePollPolicy poll_policy;
  ConfiguredProxyResolutionService::SetPacScriptPollPolicyForTesting(
      &poll_policy);

  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Start 1 request.

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(
      GURL("http://request1"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info1, callback1.callback(), &request1,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // The first request should have triggered initial download of PAC script.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());

  // Nothing has been sent to the factory yet.
  EXPECT_TRUE(factory_ptr->pending_requests().empty());

  // At this point the ConfiguredProxyResolutionService should be waiting for
  // the PacFileFetcher to invoke its completion callback, notifying it of PAC
  // script download completion.
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  // Now that the PAC script is downloaded, the request will have been sent to
  // the proxy resolver.
  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(GURL("http://request1"), resolver.pending_jobs()[0]->url());

  // Complete the pending request.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("request1:80");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // Wait for completion callback, and verify that the request ran as expected.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_EQ("[request1:80]", info1.proxy_chain().ToDebugString());

  // At this point we have initialized the proxy service using a PAC script.
  //
  // A background task to periodically re-check the PAC script for validity will
  // have been started. We will now wait for the next download attempt to start.
  //
  // Note that we shouldn't have to wait long here, since our test enables a
  // special unit-test mode.
  fetcher_ptr->WaitUntilFetch();

  ASSERT_TRUE(factory_ptr->pending_requests().empty());
  ASSERT_TRUE(resolver.pending_jobs().empty());

  // Make sure that our background checker is trying to download the expected
  // PAC script (same one as before). This time we will simulate a successful
  // download of a DIFFERENT script.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript2);

  base::RunLoop().RunUntilIdle();

  // Now that the PAC script is downloaded, it should be used to initialize the
  // ProxyResolver. Simulate a successful parse.
  EXPECT_EQ(kValidPacScript216,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  // At this point the ConfiguredProxyResolutionService should have
  // re-configured itself to use the new PAC script.

  // Start a second request.
  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(
      GURL("http://request2"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info2, callback2.callback(), &request2,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Check that it was sent to the resolver.
  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(GURL("http://request2"), resolver.pending_jobs()[0]->url());

  // Complete the pending second request.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("request2:80");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // Wait for completion callback, and verify that the request ran as expected.
  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_EQ("[request2:80]", info2.proxy_chain().ToDebugString());
}

// This test verifies that the PAC script specified by the settings is
// periodically polled for changes. Specifically, if the initial fetch succeeds
// and so does the next poll, however the contents of the downloaded script
// have NOT changed, then we do not bother to re-initialize the proxy resolver.
TEST_F(ConfiguredProxyResolutionServiceTest,
       PACScriptRefetchAfterContentUnchanged) {
  // Change the retry policy to wait a mere 1 ms before retrying, so the test
  // runs quickly.
  ImmediatePollPolicy poll_policy;
  ConfiguredProxyResolutionService::SetPacScriptPollPolicyForTesting(
      &poll_policy);

  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Start 1 request.

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(
      GURL("http://request1"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info1, callback1.callback(), &request1,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // The first request should have triggered initial download of PAC script.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());

  // Nothing has been sent to the factory yet.
  EXPECT_TRUE(factory_ptr->pending_requests().empty());

  // At this point the ConfiguredProxyResolutionService should be waiting for
  // the PacFileFetcher to invoke its completion callback, notifying it of PAC
  // script download completion.
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  // Now that the PAC script is downloaded, the request will have been sent to
  // the proxy resolver.
  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(GURL("http://request1"), resolver.pending_jobs()[0]->url());

  // Complete the pending request.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("request1:80");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // Wait for completion callback, and verify that the request ran as expected.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_EQ("[request1:80]", info1.proxy_chain().ToDebugString());

  // At this point we have initialized the proxy service using a PAC script.
  //
  // A background task to periodically re-check the PAC script for validity will
  // have been started. We will now wait for the next download attempt to start.
  //
  // Note that we shouldn't have to wait long here, since our test enables a
  // special unit-test mode.
  fetcher_ptr->WaitUntilFetch();

  ASSERT_TRUE(factory_ptr->pending_requests().empty());
  ASSERT_TRUE(resolver.pending_jobs().empty());

  // Make sure that our background checker is trying to download the expected
  // PAC script (same one as before). We will simulate the same response as
  // last time (i.e. the script is unchanged).
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  base::RunLoop().RunUntilIdle();

  ASSERT_TRUE(factory_ptr->pending_requests().empty());
  ASSERT_TRUE(resolver.pending_jobs().empty());

  // At this point the ConfiguredProxyResolutionService is still running the
  // same PAC script as before.

  // Start a second request.
  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(
      GURL("http://request2"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info2, callback2.callback(), &request2,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Check that it was sent to the resolver.
  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(GURL("http://request2"), resolver.pending_jobs()[0]->url());

  // Complete the pending second request.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("request2:80");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // Wait for completion callback, and verify that the request ran as expected.
  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_EQ("[request2:80]", info2.proxy_chain().ToDebugString());
}

// This test verifies that the PAC script specified by the settings is
// periodically polled for changes. Specifically, if the initial fetch succeeds,
// however at a later time it starts to fail, we should re-configure the
// ConfiguredProxyResolutionService to stop using that PAC script.
TEST_F(ConfiguredProxyResolutionServiceTest, PACScriptRefetchAfterSuccess) {
  // Change the retry policy to wait a mere 1 ms before retrying, so the test
  // runs quickly.
  ImmediatePollPolicy poll_policy;
  ConfiguredProxyResolutionService::SetPacScriptPollPolicyForTesting(
      &poll_policy);

  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Start 1 request.

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(
      GURL("http://request1"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info1, callback1.callback(), &request1,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // The first request should have triggered initial download of PAC script.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());

  // Nothing has been sent to the factory yet.
  EXPECT_TRUE(factory_ptr->pending_requests().empty());

  // At this point the ConfiguredProxyResolutionService should be waiting for
  // the PacFileFetcher to invoke its completion callback, notifying it of PAC
  // script download completion.
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  // Now that the PAC script is downloaded, the request will have been sent to
  // the proxy resolver.
  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(GURL("http://request1"), resolver.pending_jobs()[0]->url());

  // Complete the pending request.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("request1:80");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // Wait for completion callback, and verify that the request ran as expected.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_EQ("[request1:80]", info1.proxy_chain().ToDebugString());

  // At this point we have initialized the proxy service using a PAC script.
  //
  // A background task to periodically re-check the PAC script for validity will
  // have been started. We will now wait for the next download attempt to start.
  //
  // Note that we shouldn't have to wait long here, since our test enables a
  // special unit-test mode.
  fetcher_ptr->WaitUntilFetch();

  ASSERT_TRUE(factory_ptr->pending_requests().empty());
  ASSERT_TRUE(resolver.pending_jobs().empty());

  // Make sure that our background checker is trying to download the expected
  // PAC script (same one as before). This time we will simulate a failure
  // to download the script.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(ERR_FAILED, std::string());

  base::RunLoop().RunUntilIdle();

  // At this point the ConfiguredProxyResolutionService should have
  // re-configured itself to use DIRECT connections rather than the given proxy
  // resolver.

  // Start a second request.
  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(
      GURL("http://request2"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info2, callback2.callback(), &request2,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_TRUE(info2.is_direct());
}

// Tests that the code which decides at what times to poll the PAC
// script follows the expected policy.
TEST_F(ConfiguredProxyResolutionServiceTest, PACScriptPollingPolicy) {
  // Retrieve the internal polling policy implementation used by
  // ConfiguredProxyResolutionService.
  std::unique_ptr<ConfiguredProxyResolutionService::PacPollPolicy> policy =
      ConfiguredProxyResolutionService::CreateDefaultPacPollPolicy();

  int error;
  ConfiguredProxyResolutionService::PacPollPolicy::Mode mode;
  const base::TimeDelta initial_delay = base::Milliseconds(-1);
  base::TimeDelta delay = initial_delay;

  // --------------------------------------------------
  // Test the poll sequence in response to a failure.
  // --------------------------------------------------
  error = ERR_NAME_NOT_RESOLVED;

  // Poll #0
  mode = policy->GetNextDelay(error, initial_delay, &delay);
  EXPECT_EQ(8, delay.InSeconds());
  EXPECT_EQ(ConfiguredProxyResolutionService::PacPollPolicy::MODE_USE_TIMER,
            mode);

  // Poll #1
  mode = policy->GetNextDelay(error, delay, &delay);
  EXPECT_EQ(32, delay.InSeconds());
  EXPECT_EQ(ConfiguredProxyResolutionService::PacPollPolicy::
                MODE_START_AFTER_ACTIVITY,
            mode);

  // Poll #2
  mode = policy->GetNextDelay(error, delay, &delay);
  EXPECT_EQ(120, delay.InSeconds());
  EXPECT_EQ(ConfiguredProxyResolutionService::PacPollPolicy::
                MODE_START_AFTER_ACTIVITY,
            mode);

  // Poll #3
  mode = policy->GetNextDelay(error, delay, &delay);
  EXPECT_EQ(14400, delay.InSeconds());
  EXPECT_EQ(ConfiguredProxyResolutionService::PacPollPolicy::
                MODE_START_AFTER_ACTIVITY,
            mode);

  // Poll #4
  mode = policy->GetNextDelay(error, delay, &delay);
  EXPECT_EQ(14400, delay.InSeconds());
  EXPECT_EQ(ConfiguredProxyResolutionService::PacPollPolicy::
                MODE_START_AFTER_ACTIVITY,
            mode);

  // --------------------------------------------------
  // Test the poll sequence in response to a success.
  // --------------------------------------------------
  error = OK;

  // Poll #0
  mode = policy->GetNextDelay(error, initial_delay, &delay);
  EXPECT_EQ(43200, delay.InSeconds());
  EXPECT_EQ(ConfiguredProxyResolutionService::PacPollPolicy::
                MODE_START_AFTER_ACTIVITY,
            mode);

  // Poll #1
  mode = policy->GetNextDelay(error, delay, &delay);
  EXPECT_EQ(43200, delay.InSeconds());
  EXPECT_EQ(ConfiguredProxyResolutionService::PacPollPolicy::
                MODE_START_AFTER_ACTIVITY,
            mode);

  // Poll #2
  mode = policy->GetNextDelay(error, delay, &delay);
  EXPECT_EQ(43200, delay.InSeconds());
  EXPECT_EQ(ConfiguredProxyResolutionService::PacPollPolicy::
                MODE_START_AFTER_ACTIVITY,
            mode);
}

// This tests the polling of the PAC script. Specifically, it tests that
// polling occurs in response to user activity.
TEST_F(ConfiguredProxyResolutionServiceTest, PACScriptRefetchAfterActivity) {
  ImmediateAfterActivityPollPolicy poll_policy;
  ConfiguredProxyResolutionService::SetPacScriptPollPolicyForTesting(
      &poll_policy);

  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Start 1 request.

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(
      GURL("http://request1"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info1, callback1.callback(), &request1,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // The first request should have triggered initial download of PAC script.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());

  // Nothing has been sent to the factory yet.
  EXPECT_TRUE(factory_ptr->pending_requests().empty());

  // At this point the ConfiguredProxyResolutionService should be waiting for
  // the PacFileFetcher to invoke its completion callback, notifying it of PAC
  // script download completion.
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  // Now that the PAC script is downloaded, the request will have been sent to
  // the proxy resolver.
  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(GURL("http://request1"), resolver.pending_jobs()[0]->url());

  // Complete the pending request.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("request1:80");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // Wait for completion callback, and verify that the request ran as expected.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_EQ("[request1:80]", info1.proxy_chain().ToDebugString());

  // At this point we have initialized the proxy service using a PAC script.
  // Our PAC poller is set to update ONLY in response to network activity,
  // (i.e. another call to ResolveProxy()).

  ASSERT_FALSE(fetcher_ptr->has_pending_request());
  ASSERT_TRUE(factory_ptr->pending_requests().empty());
  ASSERT_TRUE(resolver.pending_jobs().empty());

  // Start a second request.
  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(
      GURL("http://request2"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info2, callback2.callback(), &request2,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // This request should have sent work to the resolver; complete it.
  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(GURL("http://request2"), resolver.pending_jobs()[0]->url());
  resolver.pending_jobs()[0]->results()->UseNamedProxy("request2:80");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_EQ("[request2:80]", info2.proxy_chain().ToDebugString());

  // In response to getting that resolve request, the poller should have
  // started the next poll, and made it as far as to request the download.

  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());

  // This time we will fail the download, to simulate a PAC script change.
  fetcher_ptr->NotifyFetchCompletion(ERR_FAILED, std::string());

  // Drain the message loop, so ConfiguredProxyResolutionService is notified of
  // the change and has a chance to re-configure itself.
  base::RunLoop().RunUntilIdle();

  // Start a third request -- this time we expect to get a direct connection
  // since the PAC script poller experienced a failure.
  ProxyInfo info3;
  TestCompletionCallback callback3;
  std::unique_ptr<ProxyResolutionRequest> request3;
  rv = service.ResolveProxy(
      GURL("http://request3"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info3, callback3.callback(), &request3,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_TRUE(info3.is_direct());
}

TEST_F(ConfiguredProxyResolutionServiceTest, IpAddressChangeResetsProxy) {
  NeverPollPolicy poll_policy;
  ConfiguredProxyResolutionService::SetPacScriptPollPolicyForTesting(
      &poll_policy);

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(
      /*resolvers_expect_pac_bytes=*/true);
  MockAsyncProxyResolverFactory* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(
      std::make_unique<MockProxyConfigService>(ProxyConfig::CreateAutoDetect()),
      std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr, /*quick_check_enabled=*/true);
  auto fetcher = std::make_unique<MockPacFileFetcher>();
  MockPacFileFetcher* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  const base::TimeDelta kConfigDelay = base::Seconds(5);
  service.set_stall_proxy_auto_config_delay(kConfigDelay);

  // Initialize by making and completing a proxy request.
  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(
      GURL("http://request1"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info1, callback1.callback(), &request1,
      NetLogWithSource(), DEFAULT_PRIORITY);
  ASSERT_THAT(rv, IsError(ERR_IO_PENDING));
  ASSERT_TRUE(fetcher_ptr->has_pending_request());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);
  ASSERT_THAT(factory_ptr->pending_requests(), testing::SizeIs(1));
  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);
  ASSERT_THAT(resolver.pending_jobs(), testing::SizeIs(1));
  resolver.pending_jobs()[0]->CompleteNow(OK);
  ASSERT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_FALSE(fetcher_ptr->has_pending_request());

  // Expect IP address notification to trigger a fetch after wait period.
  NetworkChangeNotifier::NotifyObserversOfIPAddressChangeForTests();
  FastForwardBy(kConfigDelay - base::Milliseconds(2));
  EXPECT_FALSE(fetcher_ptr->has_pending_request());
  FastForwardBy(base::Milliseconds(2));
  EXPECT_TRUE(fetcher_ptr->has_pending_request());

  // Leave pending fetch hanging.

  // Expect proxy requests are blocked on completion of change-triggered fetch.
  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(
      GURL("http://request1"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info2, callback2.callback(), &request2,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_THAT(resolver.pending_jobs(), testing::IsEmpty());

  // Finish pending fetch and expect proxy request to be able to complete.
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript2);
  ASSERT_THAT(factory_ptr->pending_requests(), testing::SizeIs(1));
  EXPECT_EQ(kValidPacScript216,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);
  ASSERT_THAT(resolver.pending_jobs(), testing::SizeIs(1));
  resolver.pending_jobs()[0]->CompleteNow(OK);
  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_FALSE(fetcher_ptr->has_pending_request());
}

TEST_F(ConfiguredProxyResolutionServiceTest, DnsChangeTriggersPoll) {
  ImmediateAfterActivityPollPolicy poll_policy;
  ConfiguredProxyResolutionService::SetPacScriptPollPolicyForTesting(
      &poll_policy);

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(
      /*resolvers_expect_pac_bytes=*/true);
  MockAsyncProxyResolverFactory* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(
      std::make_unique<MockProxyConfigService>(ProxyConfig::CreateAutoDetect()),
      std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr, /*quick_check_enabled=*/true);
  auto fetcher = std::make_unique<MockPacFileFetcher>();
  MockPacFileFetcher* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Initialize config and poller by making and completing a proxy request.
  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(
      GURL("http://request1"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info1, callback1.callback(), &request1,
      NetLogWithSource(), DEFAULT_PRIORITY);
  ASSERT_THAT(rv, IsError(ERR_IO_PENDING));
  ASSERT_TRUE(fetcher_ptr->has_pending_request());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);
  ASSERT_THAT(factory_ptr->pending_requests(), testing::SizeIs(1));
  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);
  ASSERT_THAT(resolver.pending_jobs(), testing::SizeIs(1));
  resolver.pending_jobs()[0]->CompleteNow(OK);
  ASSERT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_FALSE(fetcher_ptr->has_pending_request());

  // Expect DNS notification to trigger a fetch.
  NetworkChangeNotifier::NotifyObserversOfDNSChangeForTests();
  fetcher_ptr->WaitUntilFetch();
  EXPECT_TRUE(fetcher_ptr->has_pending_request());

  // Leave pending fetch hanging.

  // Expect proxy requests are not blocked on completion of DNS-triggered fetch.
  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(
      GURL("http://request2"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info2, callback2.callback(), &request2,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  ASSERT_THAT(resolver.pending_jobs(), testing::SizeIs(1));
  resolver.pending_jobs()[0]->CompleteNow(OK);
  EXPECT_THAT(callback2.WaitForResult(), IsOk());

  // Complete DNS-triggered fetch.
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript2);
  RunUntilIdle();

  // Expect further proxy requests to use the new fetch result.
  ProxyInfo info3;
  TestCompletionCallback callback3;
  std::unique_ptr<ProxyResolutionRequest> request3;
  rv = service.ResolveProxy(
      GURL("http://request3"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info3, callback3.callback(), &request3,
      NetLogWithSource(), DEFAULT_PRIORITY);
  ASSERT_THAT(rv, IsError(ERR_IO_PENDING));
  ASSERT_THAT(factory_ptr->pending_requests(), testing::SizeIs(1));
  EXPECT_EQ(kValidPacScript216,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);
  ASSERT_THAT(resolver.pending_jobs(), testing::SizeIs(1));
  resolver.pending_jobs()[0]->CompleteNow(OK);
  ASSERT_THAT(callback3.WaitForResult(), IsOk());
  EXPECT_FALSE(fetcher_ptr->has_pending_request());
}

TEST_F(ConfiguredProxyResolutionServiceTest, DnsChangeNoopWithoutResolver) {
  ImmediateAfterActivityPollPolicy poll_policy;
  ConfiguredProxyResolutionService::SetPacScriptPollPolicyForTesting(
      &poll_policy);

  MockAsyncProxyResolver resolver;
  ConfiguredProxyResolutionService service(
      std::make_unique<MockProxyConfigService>(ProxyConfig::CreateAutoDetect()),
      std::make_unique<MockAsyncProxyResolverFactory>(
          /*resolvers_expect_pac_bytes=*/true),
      mock_host_resolver_.get(),
      /*net_log=*/nullptr, /*quick_check_enabled=*/true);
  auto fetcher = std::make_unique<MockPacFileFetcher>();
  MockPacFileFetcher* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Expect DNS notification to do nothing because no proxy requests have yet
  // been made.
  NetworkChangeNotifier::NotifyObserversOfDNSChangeForTests();
  RunUntilIdle();
  EXPECT_FALSE(fetcher_ptr->has_pending_request());
}

// Helper class to exercise URL sanitization by submitting URLs to the
// ConfiguredProxyResolutionService and returning the URL passed to the
// ProxyResolver.
class SanitizeUrlHelper {
 public:
  SanitizeUrlHelper() {
    auto config_service =
        std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");
    auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
    auto* factory_ptr = factory.get();
    service_ = std::make_unique<ConfiguredProxyResolutionService>(
        std::move(config_service), std::move(factory), nullptr, nullptr,
        /*quick_check_enabled=*/true);

    // Do an initial request to initialize the service (configure the PAC
    // script).
    GURL url("http://example.com");

    ProxyInfo info;
    TestCompletionCallback callback;
    std::unique_ptr<ProxyResolutionRequest> request;
    int rv = service_->ResolveProxy(
        url, std::string(), NetworkAnonymizationKey(),
        handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
        NetLogWithSource(), net::DEFAULT_PRIORITY);
    EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

    // First step is to download the PAC script.
    EXPECT_EQ(GURL("http://foopy/proxy.pac"),
              factory_ptr->pending_requests()[0]->script_data()->url());
    factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

    EXPECT_EQ(1u, resolver.pending_jobs().size());
    EXPECT_EQ(url, resolver.pending_jobs()[0]->url());

    // Complete the request.
    resolver.pending_jobs()[0]->results()->UsePacString("DIRECT");
    resolver.pending_jobs()[0]->CompleteNow(OK);
    EXPECT_THAT(callback.WaitForResult(), IsOk());
    EXPECT_TRUE(info.is_direct());
  }

  // Makes a proxy resolution request through the
  // ConfiguredProxyResolutionService, and returns the URL that was submitted to
  // the Proxy Resolver.
  GURL SanitizeUrl(const GURL& raw_url) {
    // Issue a request and see what URL is sent to the proxy resolver.
    ProxyInfo info;
    TestCompletionCallback callback;
    std::unique_ptr<ProxyResolutionRequest> request1;
    int rv = service_->ResolveProxy(
        raw_url, std::string(), NetworkAnonymizationKey(),
        handles::kInvalidNetworkHandle, &info, callback.callback(), &request1,
        NetLogWithSource(), net::DEFAULT_PRIORITY);
    EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

    EXPECT_EQ(1u, resolver.pending_jobs().size());

    GURL sanitized_url = resolver.pending_jobs()[0]->url();

    // Complete the request.
    resolver.pending_jobs()[0]->results()->UsePacString("DIRECT");
    resolver.pending_jobs()[0]->CompleteNow(OK);
    EXPECT_THAT(callback.WaitForResult(), IsOk());
    EXPECT_TRUE(info.is_direct());

    return sanitized_url;
  }

 private:
  MockAsyncProxyResolver resolver;
  std::unique_ptr<ConfiguredProxyResolutionService> service_;
};

// Tests that input URLs to proxy resolution are sanitized before being passed
// on to the ProxyResolver (i.e. PAC script evaluator). For instance PAC
// scripts should not be able to see the path for https:// URLs.
TEST_F(ConfiguredProxyResolutionServiceTest, SanitizeUrlForPacScript) {
  const struct {
    const char* raw_url;
    const char* sanitized_url;
  } kTests[] = {
      // ---------------------------------
      // Sanitize cryptographic URLs.
      // ---------------------------------

      // Embedded identity is stripped.
      {
          "https://foo:bar@example.com/",
          "https://example.com/",
      },
      // Fragments and path are stripped.
      {
          "https://example.com/blah#hello",
          "https://example.com/",
      },
      // Query is stripped.
      {
          "https://example.com/?hello",
          "https://example.com/",
      },
      // The embedded identity and fragment are stripped.
      {
          "https://foo:bar@example.com/foo/bar/baz?hello#sigh",
          "https://example.com/",
      },
      // The URL's port should not be stripped.
      {
          "https://example.com:88/hi",
          "https://example.com:88/",
      },
      // Try a wss:// URL, to make sure it is treated as a cryptographic schemed
      // URL.
      {
          "wss://example.com:88/hi",
          "wss://example.com:88/",
      },

      // ---------------------------------
      // Sanitize non-cryptographic URLs.
      // ---------------------------------

      // Embedded identity is stripped.
      {
          "http://foo:bar@example.com/",
          "http://example.com/",
      },
      {
          "ftp://foo:bar@example.com/",
          "ftp://example.com/",
      },
      {
          "ftp://example.com/some/path/here",
          "ftp://example.com/some/path/here",
      },
      // Reference fragment is stripped.
      {
          "http://example.com/blah#hello",
          "http://example.com/blah",
      },
      // Query parameters are NOT stripped.
      {
          "http://example.com/foo/bar/baz?hello",
          "http://example.com/foo/bar/baz?hello",
      },
      // Fragment is stripped, but path and query are left intact.
      {
          "http://foo:bar@example.com/foo/bar/baz?hello#sigh",
          "http://example.com/foo/bar/baz?hello",
      },
      // Port numbers are not affected.
      {
          "http://example.com:88/hi",
          "http://example.com:88/hi",
      },
  };

  SanitizeUrlHelper helper;

  for (const auto& test : kTests) {
    GURL raw_url(test.raw_url);
    ASSERT_TRUE(raw_url.is_valid());

    EXPECT_EQ(GURL(test.sanitized_url), helper.SanitizeUrl(raw_url));
  }
}

TEST_F(ConfiguredProxyResolutionServiceTest, OnShutdownWithLiveRequest) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL("http://request/"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // The first request should have triggered download of PAC script.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());

  service.OnShutdown();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(callback.have_result());
  EXPECT_FALSE(fetcher_ptr->has_pending_request());
}

TEST_F(ConfiguredProxyResolutionServiceTest, OnShutdownFollowedByRequest) {
  auto config_service =
      std::make_unique<MockProxyConfigService>("http://foopy/proxy.pac");

  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);

  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  service.OnShutdown();

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL("http://request/"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_FALSE(fetcher_ptr->has_pending_request());
  EXPECT_TRUE(info.is_direct());
}

constexpr const char* kImplicityBypassedHosts[] = {
    "localhost", "localhost.",  "foo.localhost", "127.0.0.1", "127.100.0.2",
    "[::1]",     "169.254.3.2", "169.254.100.1", "[FE80::8]", "[feb8::1]",
};

constexpr const char* kUrlSchemes[] = {"http://", "https://", "ftp://"};

TEST_F(ConfiguredProxyResolutionServiceTest,
       ImplicitlyBypassWithManualSettings) {
  // Use manual proxy settings that specify a single proxy for all traffic.
  ProxyConfig config;
  config.proxy_rules().ParseFromString("foopy1:8080");
  config.set_auto_detect(false);

  auto service = ConfiguredProxyResolutionService::CreateFixedForTest(
      ProxyConfigWithAnnotation(config, TRAFFIC_ANNOTATION_FOR_TESTS));

  // A normal request should use the proxy.
  std::unique_ptr<ProxyResolutionRequest> request1;
  ProxyInfo info1;
  TestCompletionCallback callback1;
  int rv = service->ResolveProxy(
      GURL("http://www.example.com"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info1, callback1.callback(), &request1,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_EQ("[foopy1:8080]", info1.proxy_chain().ToDebugString());

  // Test that localhost and link-local URLs bypass the proxy (independent of
  // the URL scheme).
  for (auto* host : kImplicityBypassedHosts) {
    for (auto* scheme : kUrlSchemes) {
      auto url = GURL(std::string(scheme) + std::string(host));

      std::unique_ptr<ProxyResolutionRequest> request;
      ProxyInfo info;
      TestCompletionCallback callback;
      rv = service->ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                 handles::kInvalidNetworkHandle, &info,
                                 callback.callback(), &request,
                                 NetLogWithSource(), DEFAULT_PRIORITY);
      EXPECT_THAT(rv, IsOk());
      EXPECT_TRUE(info.is_direct());
    }
  }
}

// Test that the when using a PAC script (sourced via auto-detect) certain
// localhost names are implicitly bypassed.
TEST_F(ConfiguredProxyResolutionServiceTest, ImplicitlyBypassWithPac) {
  ProxyConfig config;
  config.set_auto_detect(true);

  auto config_service = std::make_unique<MockProxyConfigService>(config);
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(std::move(config_service),
                                           std::move(factory),
                                           mock_host_resolver_.get(), nullptr,
                                           /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  // Start 1 requests.

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  int rv = service.ResolveProxy(
      GURL("http://www.google.com"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info1, callback1.callback(), &request1,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // This started auto-detect; complete it.
  ASSERT_EQ(0u, factory_ptr->pending_requests().size());
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://wpad/wpad.dat"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_EQ(1u, resolver.pending_jobs().size());
  EXPECT_EQ(GURL("http://www.google.com"), resolver.pending_jobs()[0]->url());

  // Complete the pending request.
  resolver.pending_jobs()[0]->results()->UseNamedProxy("request1:80");
  resolver.pending_jobs()[0]->CompleteNow(OK);

  // Verify that request ran as expected.
  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_EQ("[request1:80]", info1.proxy_chain().ToDebugString());

  // Test that localhost and link-local URLs bypass the use of PAC script
  // (independent of the URL scheme).
  for (auto* host : kImplicityBypassedHosts) {
    for (auto* scheme : kUrlSchemes) {
      auto url = GURL(std::string(scheme) + std::string(host));

      std::unique_ptr<ProxyResolutionRequest> request;
      ProxyInfo info;
      TestCompletionCallback callback;
      rv = service.ResolveProxy(url, std::string(), NetworkAnonymizationKey(),
                                handles::kInvalidNetworkHandle, &info,
                                callback.callback(), &request,
                                NetLogWithSource(), DEFAULT_PRIORITY);
      EXPECT_THAT(rv, IsOk());
      EXPECT_TRUE(info.is_direct());
    }
  }
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       CastToConfiguredProxyResolutionService) {
  auto config_service =
      std::make_unique<MockProxyConfigService>(ProxyConfig::CreateDirect());

  ConfiguredProxyResolutionService service(
      std::move(config_service),
      std::make_unique<MockAsyncProxyResolverFactory>(false),
      mock_host_resolver_.get(), nullptr,
      /*quick_check_enabled=*/true);

  ConfiguredProxyResolutionService* casted_service = nullptr;
  EXPECT_TRUE(service.CastToConfiguredProxyResolutionService(&casted_service));
  EXPECT_EQ(&service, casted_service);
}

TEST_F(ConfiguredProxyResolutionServiceTest, NoMatchingOverrideRule) {
  auto config = ProxyConfig::CreateDirect();
  auto override_rule =
      CreateOverrideRule(kNonMatchingRule, CreateProxyList(kProxy1));
  config.set_proxy_override_rules({override_rule});

  mock_host_resolver_ = std::make_unique<MockCachingHostResolver>();
  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);

  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  RecordingNetLogObserver net_log_observer;

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_FALSE(request);
  EXPECT_FALSE(callback.have_result());
  EXPECT_TRUE(info.is_direct());

  const auto& entries = net_log_observer.GetEntries();
  EXPECT_EQ(entries.size(), 3U);
  EXPECT_TRUE(LogContainsBeginEvent(entries, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsEvent(
      entries, 1, NetLogEventType::PROXY_RESOLUTION_SERVICE_RESOLVED_PROXY_LIST,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEndEvent(entries, 2,
                                  NetLogEventType::PROXY_RESOLUTION_SERVICE));
}

TEST_F(ConfiguredProxyResolutionServiceTest, NoMatchingOverrideRuleWithPac) {
  auto config = ProxyConfig::CreateAutoDetect();
  auto override_rule =
      CreateOverrideRule(kNonMatchingRule, CreateProxyList(kProxy1));
  config.set_proxy_override_rules({override_rule});

  mock_host_resolver_ = std::make_unique<MockCachingHostResolver>();
  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  RecordingNetLogObserver net_log_observer;

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request);
  ASSERT_FALSE(callback.have_result());

  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://wpad/wpad.dat"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  GURL sanitized_matching_url(kSanitizedMatchingUrl);
  JobMap jobs = GetPendingJobsForURLs(resolver, sanitized_matching_url);
  jobs[sanitized_matching_url]->results()->UseNamedProxy("request1:80");
  jobs[sanitized_matching_url]->CompleteNow(OK);

  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_EQ(info.proxy_chain().ToDebugString(), "[request1:80]");

  const auto& entries = net_log_observer.GetEntries();
  EXPECT_EQ(entries.size(), 7U);
  EXPECT_TRUE(LogContainsBeginEvent(entries, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 1,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 2,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 3, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULES));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 4, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULES));
  EXPECT_TRUE(LogContainsEvent(
      entries, 5, NetLogEventType::PROXY_RESOLUTION_SERVICE_RESOLVED_PROXY_LIST,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEndEvent(entries, 6,
                                  NetLogEventType::PROXY_RESOLUTION_SERVICE));
}

TEST_F(ConfiguredProxyResolutionServiceTest, ExcludedOverrideRuleWithPac) {
  auto config = ProxyConfig::CreateAutoDetect();
  auto override_rule = CreateOverrideRule(
      kMatchingRule, CreateProxyList(kProxy1), /*dns_host=*/std::nullopt,
      ProxyOverrideRule::DnsProbeCondition::Result::kResolved,
      /*exclude_destination_matcher=*/"*.test");
  config.set_proxy_override_rules({override_rule});

  mock_host_resolver_ = std::make_unique<MockCachingHostResolver>();
  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  RecordingNetLogObserver net_log_observer;

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request);
  ASSERT_FALSE(callback.have_result());

  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://wpad/wpad.dat"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  GURL sanitized_matching_url(kSanitizedMatchingUrl);
  JobMap jobs = GetPendingJobsForURLs(resolver, sanitized_matching_url);
  jobs[sanitized_matching_url]->results()->UseNamedProxy("request1:80");
  jobs[sanitized_matching_url]->CompleteNow(OK);

  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_EQ(info.proxy_chain().ToDebugString(), "[request1:80]");

  const auto& entries = net_log_observer.GetEntries();
  EXPECT_EQ(entries.size(), 7U);
  EXPECT_TRUE(LogContainsBeginEvent(entries, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 1,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 2,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 3, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULES));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 4, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULES));
  EXPECT_TRUE(LogContainsEvent(
      entries, 5, NetLogEventType::PROXY_RESOLUTION_SERVICE_RESOLVED_PROXY_LIST,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEndEvent(entries, 6,
                                  NetLogEventType::PROXY_RESOLUTION_SERVICE));
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       MatchingOverrideRuleWithHostNotApplyingSync) {
  auto config = ProxyConfig::CreateDirect();
  auto override_rule = CreateOverrideRule(
      kMatchingRule, CreateProxyList(kProxy1), kDnsHost1,
      ProxyOverrideRule::DnsProbeCondition::Result::kNotFound);
  override_rule.dns_conditions.push_back(
      ProxyConfig::ProxyOverrideRule::DnsProbeCondition{
          .host = url::SchemeHostPort(GURL(kDnsHost2)),
          .result = ProxyOverrideRule::DnsProbeCondition::Result::kNotFound});
  config.set_proxy_override_rules({override_rule});

  mock_host_resolver_ = std::make_unique<MockCachingHostResolver>();
  mock_host_resolver_->set_synchronous_mode(true);

  // No need to add an entry for kDnsHost2, as the cached result for kDnsHost1
  // will already fail its condition synchronously and get the rule skipped.
  AddDnsEntry(GURL(kDnsHost1), "1.2.3.4");

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  RecordingNetLogObserver net_log_observer;

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_FALSE(request);
  EXPECT_FALSE(callback.have_result());
  EXPECT_TRUE(info.is_direct());

  const auto& entries = net_log_observer.GetEntries();
  EXPECT_EQ(entries.size(), 8U);
  EXPECT_TRUE(LogContainsBeginEvent(entries, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 1, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULES));
  EXPECT_TRUE(LogContainsEvent(entries, 2,
                               NetLogEventType::PROXY_OVERRIDE_HOST_RESOLUTION,
                               NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEvent(
      entries, 3, NetLogEventType::PROXY_OVERRIDE_BEGIN_HOST_RESOLUTION,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEvent(
      entries, 4, NetLogEventType::PROXY_OVERRIDE_END_HOST_RESOLUTION,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 5, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULES));
  EXPECT_TRUE(LogContainsEvent(
      entries, 6, NetLogEventType::PROXY_RESOLUTION_SERVICE_RESOLVED_PROXY_LIST,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEndEvent(entries, 7,
                                  NetLogEventType::PROXY_RESOLUTION_SERVICE));
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       OverrideRuleWithoutHostAppliedSync) {
  auto proxy_list = CreateProxyList(kProxy1);
  auto config = ProxyConfig::CreateDirect();
  auto override_rule = CreateOverrideRule(kMatchingRule, proxy_list);
  config.set_proxy_override_rules({override_rule});

  mock_host_resolver_ = std::make_unique<MockCachingHostResolver>();
  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);

  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  RecordingNetLogObserver net_log_observer;

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_FALSE(request);
  EXPECT_FALSE(callback.have_result());
  EXPECT_TRUE(info.proxy_list().Equals(proxy_list));

  const auto& entries = net_log_observer.GetEntries();
  EXPECT_EQ(entries.size(), 4U);
  EXPECT_TRUE(LogContainsBeginEvent(entries, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));

  EXPECT_TRUE(LogContainsEvent(
      entries, 1, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULE_APPLIED,
      NetLogEventPhase::NONE));
  EXPECT_EQ(entries[1].params, override_rule.ToDict());

  EXPECT_TRUE(LogContainsEvent(
      entries, 2, NetLogEventType::PROXY_RESOLUTION_SERVICE_RESOLVED_PROXY_LIST,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEndEvent(entries, 3,
                                  NetLogEventType::PROXY_RESOLUTION_SERVICE));
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       OverrideRuleWithHostAppliedSyncWhenHostIsCached) {
  auto proxy_list = CreateProxyList(kProxy1);
  auto config = ProxyConfig::CreateDirect();
  auto override_rule = CreateOverrideRule(kMatchingRule, proxy_list, kDnsHost1);
  config.set_proxy_override_rules({override_rule});

  mock_host_resolver_ = std::make_unique<MockCachingHostResolver>();
  mock_host_resolver_->set_synchronous_mode(true);
  AddDnsEntry(GURL(kDnsHost1), "1.2.3.4");

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);

  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  RecordingNetLogObserver net_log_observer;

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_FALSE(request);
  EXPECT_FALSE(callback.have_result());
  EXPECT_TRUE(info.proxy_list().Equals(proxy_list));

  const auto& entries = net_log_observer.GetEntries();
  EXPECT_EQ(entries.size(), 9U);
  EXPECT_TRUE(LogContainsBeginEvent(entries, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 1, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULES));
  EXPECT_TRUE(LogContainsEvent(entries, 2,
                               NetLogEventType::PROXY_OVERRIDE_HOST_RESOLUTION,
                               NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEvent(
      entries, 3, NetLogEventType::PROXY_OVERRIDE_BEGIN_HOST_RESOLUTION,
      NetLogEventPhase::NONE));

  EXPECT_TRUE(LogContainsEvent(
      entries, 4, NetLogEventType::PROXY_OVERRIDE_END_HOST_RESOLUTION,
      NetLogEventPhase::NONE));
  EXPECT_EQ(GetStringValueFromParams(entries[4], "host"), "https://host1.test");
  EXPECT_EQ(GetBooleanValueFromParams(entries[4], "was_resolved_sync"), true);
  EXPECT_EQ(GetIntegerValueFromParams(entries[4], "net_error"), 0);
  EXPECT_EQ(GetBooleanValueFromParams(entries[4], "is_address_list_empty"),
            false);

  EXPECT_TRUE(LogContainsEvent(
      entries, 5, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULE_APPLIED,
      NetLogEventPhase::NONE));
  EXPECT_EQ(entries[5].params, override_rule.ToDict());

  EXPECT_TRUE(LogContainsEndEvent(
      entries, 6, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULES));
  EXPECT_TRUE(LogContainsEvent(
      entries, 7, NetLogEventType::PROXY_RESOLUTION_SERVICE_RESOLVED_PROXY_LIST,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEndEvent(entries, 8,
                                  NetLogEventType::PROXY_RESOLUTION_SERVICE));
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       MultipleOverrideRuleWithHostSecondResolutionCompletedAfterRequest) {
  auto config = ProxyConfig::CreateDirect();
  auto proxy_list1 = CreateProxyList(kProxy1);
  auto override_rule1 =
      CreateOverrideRule(kMatchingRule, proxy_list1, kDnsHost1);
  auto override_rule2 =
      CreateOverrideRule(kMatchingRule, CreateProxyList(kProxy2), kDnsHost2);

  config.set_proxy_override_rules({override_rule1, override_rule2});

  mock_host_resolver_ = std::make_unique<MockCachingHostResolver>();
  mock_host_resolver_->set_ondemand_mode(true);

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);

  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request);

  ASSERT_TRUE(mock_host_resolver_->has_pending_requests());
  ASSERT_EQ(mock_host_resolver_->last_id(), 2U);
  ASSERT_EQ(mock_host_resolver_->request_host(1U), "host1.test");

  AddDnsEntry(GURL(kDnsHost1), "1.2.3.4");
  mock_host_resolver_->ResolveNow(1U);

  // Completion of the DNS resolution for the first request is sufficient to
  // complete the proxy resolution; no need to block on the resolution of the
  // second DNS lookup.
  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_TRUE(info.proxy_list().Equals(proxy_list1));

  // Resolution of the second DNS request after completion shouldn't crash.
  ASSERT_TRUE(mock_host_resolver_->has_pending_requests());
  AddDnsEntry(GURL(kDnsHost2), "2.3.4.5");
  mock_host_resolver_->ResolveOnlyRequestNow();
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       OverrideRuleWithSecureAndInsecureHostsSeparateDnsRequests) {
  ProxyConfig config = ProxyConfig::CreateDirect();
  auto proxy_list = CreateProxyList(kProxy1);
  auto override_rule = CreateOverrideRule(kMatchingRule, proxy_list, kDnsHost1);

  constexpr std::string_view kInsecureHost1 = "http://insecure.test:80";
  override_rule.dns_conditions.push_back(
      ProxyConfig::ProxyOverrideRule::DnsProbeCondition{
          .host = url::SchemeHostPort(GURL(kInsecureHost1)),
          .result = ProxyOverrideRule::DnsProbeCondition::Result::kResolved});

  // Same hostname as the secure one.
  constexpr std::string_view kInsecureHost2 = "http://host1.test:80";
  override_rule.dns_conditions.push_back(
      ProxyConfig::ProxyOverrideRule::DnsProbeCondition{
          .host = url::SchemeHostPort(GURL(kInsecureHost2)),
          .result = ProxyOverrideRule::DnsProbeCondition::Result::kResolved});

  config.set_proxy_override_rules({std::move(override_rule)});

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  mock_host_resolver_->set_ondemand_mode(true);

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  auto nak = NetworkAnonymizationKey::CreateSameSite(
      net::SchemefulSite(GURL(kMatchingUrl)));
  int rv = service.ResolveProxy(GURL(kMatchingUrl), std::string(), nak,
                                handles::kInvalidNetworkHandle, &info,
                                callback.callback(), &request,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request);
  ASSERT_FALSE(callback.have_result());

  ASSERT_TRUE(mock_host_resolver_->has_pending_requests());
  ASSERT_EQ(mock_host_resolver_->last_id(), 3U);

  const auto& request_host_1 = mock_host_resolver_->request_full_host(1U);
  ASSERT_TRUE(request_host_1.HasScheme());
  EXPECT_EQ(request_host_1.GetScheme(), "https");
  EXPECT_EQ(request_host_1.GetHostnameWithoutBrackets(), "host1.test");
  EXPECT_EQ(request_host_1.GetPort(), 443);

  // Scheme should be stripped out for insecure schemes.
  const auto& request_host_2 = mock_host_resolver_->request_full_host(2U);
  ASSERT_FALSE(request_host_2.HasScheme());
  EXPECT_EQ(request_host_2.GetHostnameWithoutBrackets(), "insecure.test");
  EXPECT_EQ(request_host_2.GetPort(), 80);

  const auto& request_host_3 = mock_host_resolver_->request_full_host(3U);
  ASSERT_FALSE(request_host_3.HasScheme());
  EXPECT_EQ(request_host_3.GetHostnameWithoutBrackets(), "host1.test");
  EXPECT_EQ(request_host_3.GetPort(), 80);

  // The MockHostResolver doesn't make a distinction between HTTP and HTTPS.
  AddDnsEntry(GURL(kDnsHost1), "1.2.3.4");
  AddDnsEntry(GURL(kInsecureHost1), "2.3.4.5");
  mock_host_resolver_->ResolveAllPending();

  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_TRUE(info.proxy_list().Equals(proxy_list));
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       OverrideRuleWithHostTwoRequestsSameNak) {
  ProxyConfig config = ProxyConfig::CreateDirect();
  auto proxy_list = CreateProxyList(kProxy1);
  config.set_proxy_override_rules(
      {CreateOverrideRule(kMatchingRule, proxy_list, kDnsHost1)});

  RecordingNetLogObserver net_log_observer;

  scoped_refptr<MockHostResolverProc> resolver_proc =
      base::MakeRefCounted<MockHostResolverProc>();
  resolver_proc->AddRuleForAllFamilies(std::string(GURL(kDnsHost1).host()),
                                       "1.2.3.4");

  std::unique_ptr<ContextHostResolver> host_resolver =
      HostResolver::CreateStandaloneContextResolver(net::NetLog::Get());
  host_resolver->SetHostResolverSystemParamsForTest(
      HostResolverSystemTask::Params(resolver_proc,
                                     4u /* max_retry_attempts */));

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), host_resolver.get(),
      net::NetLog::Get(),
      /*quick_check_enabled=*/true);

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  auto nak = NetworkAnonymizationKey::CreateSameSite(
      net::SchemefulSite(GURL(kMatchingUrl)));
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), nak, handles::kInvalidNetworkHandle,
      &info1, callback1.callback(), &request1,
      NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request1);
  ASSERT_FALSE(callback1.have_result());

  ASSERT_TRUE(resolver_proc->WaitFor(1U));
  EXPECT_EQ(resolver_proc->GetCaptureList().size(), 1U);

  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), nak, handles::kInvalidNetworkHandle,
      &info2, callback2.callback(), &request2,
      NetLogWithSource::Make(NetLogSourceType::NONE), HIGHEST);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request2);
  ASSERT_FALSE(callback2.have_result());

  // There should only be one pending DNS resolution request in the proc.
  EXPECT_EQ(resolver_proc->GetCaptureList().size(), 1U);

  resolver_proc->SignalAll();

  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_TRUE(info1.proxy_list().Equals(proxy_list));

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_TRUE(info2.proxy_list().Equals(proxy_list));

  // Verify NetLog to confirm HostResolverManager received 2 queries
  // but only created 1 job (coalesced).
  size_t request_count = 0;
  size_t job_count = 0;
  for (const auto& entry : net_log_observer.GetEntries()) {
    if (entry.type == NetLogEventType::HOST_RESOLVER_MANAGER_REQUEST) {
      if (entry.phase == NetLogEventPhase::BEGIN) {
        request_count++;
      }
    } else if (entry.type ==
               NetLogEventType::HOST_RESOLVER_MANAGER_CREATE_JOB) {
      job_count++;
    }
  }
  EXPECT_EQ(request_count, 2U);
  EXPECT_EQ(job_count, 1U);
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       OverrideRuleWithHostTwoRequestsDifferentNak) {
  ProxyConfig config = ProxyConfig::CreateDirect();
  auto proxy_list = CreateProxyList(kProxy1);
  config.set_proxy_override_rules(
      {CreateOverrideRule(kMatchingRule, proxy_list, kDnsHost1)});

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  mock_host_resolver_->set_ondemand_mode(true);

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  ProxyInfo info1;
  TestCompletionCallback callback1;
  std::unique_ptr<ProxyResolutionRequest> request1;
  auto nak1 = NetworkAnonymizationKey::CreateSameSite(
      net::SchemefulSite(GURL(kMatchingUrl)));
  int rv = service.ResolveProxy(GURL(kMatchingUrl), std::string(), nak1,
                                handles::kInvalidNetworkHandle, &info1,
                                callback1.callback(), &request1,
                                NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request1);
  ASSERT_FALSE(callback1.have_result());

  ProxyInfo info2;
  TestCompletionCallback callback2;
  std::unique_ptr<ProxyResolutionRequest> request2;
  auto nak2 = NetworkAnonymizationKey::CreateCrossSite(
      net::SchemefulSite(GURL(kMatchingUrl)));
  rv = service.ResolveProxy(GURL(kMatchingUrl), std::string(), nak2,
                            handles::kInvalidNetworkHandle, &info2,
                            callback2.callback(), &request2, NetLogWithSource(),
                            DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request2);
  ASSERT_FALSE(callback2.have_result());

  // There should be two pending DNS resolution request due to the different
  // NAKs.
  ASSERT_TRUE(mock_host_resolver_->has_pending_requests());
  ASSERT_EQ(mock_host_resolver_->last_id(), 2U);

  AddDnsEntry(GURL(kDnsHost1), "1.2.3.4");

  // Resolve the second request first.
  mock_host_resolver_->ResolveNow(2U);

  EXPECT_THAT(callback2.WaitForResult(), IsOk());
  EXPECT_TRUE(info2.proxy_list().Equals(proxy_list));

  ASSERT_TRUE(mock_host_resolver_->has_pending_requests());
  mock_host_resolver_->ResolveNow(1U);

  EXPECT_THAT(callback1.WaitForResult(), IsOk());
  EXPECT_TRUE(info1.proxy_list().Equals(proxy_list));

  EXPECT_FALSE(mock_host_resolver_->has_pending_requests());
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       OverrideRuleAppliedFixedServerFallbackSync) {
  ProxyConfig config;
  config.proxy_rules().ParseFromString("http=foopy1:8080");
  config.set_auto_detect(false);

  auto proxy_list = CreateProxyList(kProxy1);
  config.set_proxy_override_rules(
      {CreateOverrideRule(kMatchingRule, proxy_list)});

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_FALSE(request);
  EXPECT_FALSE(callback.have_result());
  EXPECT_TRUE(info.proxy_list().Equals(proxy_list));
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       OverrideRuleNotAppliedFallbackFixedServerSync) {
  ProxyConfig config;
  config.proxy_rules().ParseFromString("https=foopy1:8080");
  config.set_auto_detect(false);
  config.set_proxy_override_rules(
      {CreateOverrideRule(kNonMatchingRule, CreateProxyList(kProxy1))});

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsOk());
  EXPECT_FALSE(request);
  EXPECT_FALSE(callback.have_result());
  EXPECT_EQ(info.proxy_chain().ToDebugString(), "[foopy1:8080]");
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       OverrideRuleWithHostNotAppliedFixedServerFallbackSync) {
  ProxyConfig config;
  config.proxy_rules().ParseFromString("https=foopy1:8080");
  config.set_auto_detect(false);
  config.set_proxy_override_rules(
      {CreateOverrideRule(kMatchingRule, CreateProxyList(kProxy1), kDnsHost1)});

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  AddDnsEntry(GURL(kDnsHost1), ERR_NAME_NOT_RESOLVED);
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request);

  ASSERT_FALSE(callback.have_result());
  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_EQ(info.proxy_chain().ToDebugString(), "[foopy1:8080]");
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       OverrideRuleWithHostMatchWithAutoConfig) {
  ProxyConfig config = ProxyConfig::CreateAutoDetect();
  auto proxy_list = CreateProxyList(kProxy1);
  config.set_proxy_override_rules(
      {CreateOverrideRule(kMatchingRule, proxy_list, kDnsHost1)});

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  AddDnsEntry(GURL(kDnsHost1), "1.2.3.4");

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request);
  ASSERT_FALSE(callback.have_result());

  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://wpad/wpad.dat"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_TRUE(info.proxy_list().Equals(proxy_list));
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       OverrideRuleWithHostNoMatchWithAutoConfig) {
  ProxyConfig config = ProxyConfig::CreateAutoDetect();
  auto proxy_list = CreateProxyList(kProxy1);
  config.set_proxy_override_rules(
      {CreateOverrideRule(kNonMatchingRule, proxy_list, kDnsHost1)});

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  AddDnsEntry(GURL(kDnsHost1), "1.2.3.4");

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request);
  ASSERT_FALSE(callback.have_result());

  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://wpad/wpad.dat"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  GURL sanitized_matching_url(kSanitizedMatchingUrl);
  JobMap jobs = GetPendingJobsForURLs(resolver, sanitized_matching_url);
  jobs[sanitized_matching_url]->results()->UseNamedProxy("request1:80");
  jobs[sanitized_matching_url]->CompleteNow(OK);

  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_EQ(info.proxy_chain().ToDebugString(), "[request1:80]");
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       OverrideRuleWithHostNoApplyWithPacInBackoffWindow) {
  GURL pac_url("http://foopy/proxy.pac");
  ProxyConfig config = ProxyConfig::CreateFromCustomPacURL(pac_url);
  config.set_pac_mandatory(true);
  auto proxy_list = CreateProxyList(kProxy1);
  config.set_proxy_override_rules(
      {CreateOverrideRule(kMatchingRule, proxy_list, kDnsHost1)});

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  AddDnsEntry(GURL(kDnsHost1), ERR_NAME_NOT_RESOLVED);

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);
  service.set_enable_pac_runtime_backoff_for_testing(true);

  // Make first request skip override rules altogether and yield a PAC failure.
  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);

  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request);
  ASSERT_FALSE(callback.have_result());

  EXPECT_EQ(callback.WaitForResult(), ERR_MANDATORY_PROXY_CONFIGURATION_FAILED);
  EXPECT_FALSE(info.is_direct());
}

TEST_F(ConfiguredProxyResolutionServiceTest, OverrideRuleWithHostCancelled) {
  auto config = ProxyConfig::CreateDirect();
  config.set_proxy_override_rules(
      {CreateOverrideRule(kMatchingRule, CreateProxyList(kProxy1), kDnsHost1)});

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  mock_host_resolver_->set_ondemand_mode(true);

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  RecordingNetLogObserver net_log_observer;
  auto nak = net::NetworkAnonymizationKey::CreateCrossSite(
      net::SchemefulSite(GURL("https://top.test")));
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), nak, handles::kInvalidNetworkHandle,
      &info, callback.callback(), &request,
      NetLogWithSource::Make(NetLogSourceType::NONE), MEDIUM);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request);

  ASSERT_TRUE(mock_host_resolver_->has_pending_requests());

  // Verify the pending request's parameters.
  size_t request_id = mock_host_resolver_->last_id();
  EXPECT_EQ(mock_host_resolver_->request_network_anonymization_key(request_id),
            nak);
  EXPECT_EQ(mock_host_resolver_->request_priority(request_id), MEDIUM);

  // Cancel the request.
  request.reset();

  // The DNS resolution request should still be pending.
  ASSERT_TRUE(mock_host_resolver_->has_pending_requests());

  // Resolving that request should not lead to a crash.
  AddDnsEntry(GURL(kDnsHost1), "1.2.3.4");
  mock_host_resolver_->ResolveOnlyRequestNow();

  auto entries = net_log_observer.GetEntries();
  EXPECT_EQ(entries.size(), 7U);
  EXPECT_TRUE(LogContainsBeginEvent(entries, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 1, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULES));
  EXPECT_TRUE(LogContainsEvent(entries, 2,
                               NetLogEventType::PROXY_OVERRIDE_HOST_RESOLUTION,
                               NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEvent(
      entries, 3, NetLogEventType::PROXY_OVERRIDE_BEGIN_HOST_RESOLUTION,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEvent(entries, 4, NetLogEventType::CANCELLED,
                               NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 5, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULES));
  EXPECT_TRUE(LogContainsEndEvent(entries, 6,
                                  NetLogEventType::PROXY_RESOLUTION_SERVICE));
}

TEST_F(
    ConfiguredProxyResolutionServiceTest,
    OverrideRuleWithHostConfigChangedToDifferentOverrideRuleWithHostDuringDnsResolution) {
  ProxyConfig config = ProxyConfig::CreateDirect();
  auto proxy_list1 = CreateProxyList(kProxy1);
  auto override_rule1 =
      CreateOverrideRule(kMatchingRule, proxy_list1, kDnsHost1);
  config.set_proxy_override_rules({override_rule1});

  ProxyConfig new_config = ProxyConfig::CreateDirect();
  auto proxy_list2 = CreateProxyList(kProxy2);
  auto override_rule2 =
      CreateOverrideRule(kMatchingRule, proxy_list2, kDnsHost2);
  new_config.set_proxy_override_rules({override_rule2});

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  mock_host_resolver_->set_ondemand_mode(true);

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);
  auto* config_service_ptr = config_service.get();
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  RecordingNetLogObserver net_log_observer;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request);
  ASSERT_FALSE(callback.have_result());

  ASSERT_TRUE(mock_host_resolver_->has_pending_requests());
  ASSERT_EQ(mock_host_resolver_->last_id(), 1U);

  // Update config.
  config_service_ptr->SetConfig(
      ProxyConfigWithAnnotation(new_config, TRAFFIC_ANNOTATION_FOR_TESTS));

  AddDnsEntry(GURL(kDnsHost2), "2.3.4.5");
  ASSERT_EQ(mock_host_resolver_->last_id(), 2U);
  mock_host_resolver_->ResolveOnlyRequestNow();

  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_TRUE(info.proxy_list().Equals(proxy_list2));

  // Verify NetLogs.
  auto entries = net_log_observer.GetEntries();
  EXPECT_EQ(entries.size(), 16U);
  EXPECT_TRUE(LogContainsBeginEvent(entries, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 1, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULES));

  EXPECT_TRUE(LogContainsEvent(entries, 2,
                               NetLogEventType::PROXY_OVERRIDE_HOST_RESOLUTION,
                               NetLogEventPhase::NONE));
  EXPECT_TRUE(entries[2].params.contains("source_dependency"));

  EXPECT_TRUE(LogContainsEvent(
      entries, 3, NetLogEventType::PROXY_OVERRIDE_BEGIN_HOST_RESOLUTION,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(entries[3].params.contains("source_dependency"));
  auto* dns_condition_params = entries[3].params.FindDict("dns_condition");
  ASSERT_TRUE(dns_condition_params);
  EXPECT_EQ(*dns_condition_params, override_rule1.dns_conditions[0].ToDict());

  EXPECT_TRUE(LogContainsEvent(entries, 4, NetLogEventType::CANCELLED,
                               NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 5, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULES));

  // Request restarted.
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 6,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 7,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));

  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 8, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULES));

  EXPECT_TRUE(LogContainsEvent(entries, 9,
                               NetLogEventType::PROXY_OVERRIDE_HOST_RESOLUTION,
                               NetLogEventPhase::NONE));
  EXPECT_TRUE(entries[9].params.contains("source_dependency"));

  EXPECT_TRUE(LogContainsEvent(
      entries, 10, NetLogEventType::PROXY_OVERRIDE_BEGIN_HOST_RESOLUTION,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(entries[10].params.contains("source_dependency"));
  dns_condition_params = entries[10].params.FindDict("dns_condition");
  ASSERT_TRUE(dns_condition_params);
  EXPECT_EQ(*dns_condition_params, override_rule2.dns_conditions[0].ToDict());

  EXPECT_TRUE(LogContainsEvent(
      entries, 11, NetLogEventType::PROXY_OVERRIDE_END_HOST_RESOLUTION,
      NetLogEventPhase::NONE));
  EXPECT_EQ(GetStringValueFromParams(entries[11], "host"),
            "https://host2.test");
  EXPECT_EQ(GetBooleanValueFromParams(entries[11], "was_resolved_sync"), false);
  EXPECT_EQ(GetIntegerValueFromParams(entries[11], "net_error"), 0);
  EXPECT_EQ(GetBooleanValueFromParams(entries[11], "is_address_list_empty"),
            false);

  EXPECT_TRUE(LogContainsEvent(
      entries, 12, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULE_APPLIED,
      NetLogEventPhase::NONE));
  EXPECT_EQ(entries[12].params, override_rule2.ToDict());

  EXPECT_TRUE(LogContainsEndEvent(
      entries, 13, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULES));
  EXPECT_TRUE(LogContainsEvent(
      entries, 14,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_RESOLVED_PROXY_LIST,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEndEvent(entries, 15,
                                  NetLogEventType::PROXY_RESOLUTION_SERVICE));
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       ThreeOverrideRulesWithPartiallySharedDnsHosts) {
  auto proxy_list1 = CreateProxyList(kProxy1);
  auto override_rule1 = CreateOverrideRule(kMatchingRule, proxy_list1);
  override_rule1.dns_conditions.emplace_back(
      url::SchemeHostPort(GURL(kDnsHost1)),
      ProxyOverrideRule::DnsProbeCondition::Result::kNotFound);

  auto override_rule2 = CreateOverrideRule(kMatchingRule, proxy_list1);
  override_rule2.dns_conditions.emplace_back(
      url::SchemeHostPort(GURL(kDnsHost2)),
      ProxyOverrideRule::DnsProbeCondition::Result::kResolved);

  // This rule uses the same DNS host as the first rule. Its position,
  // immediately following a rule with a different DNS host, is crucial. This
  // sequencing forces the rule to be evaluated (not skipped).
  auto proxy_list2 = CreateProxyList(kProxy2);
  auto override_rule3 = CreateOverrideRule(kMatchingRule, proxy_list2);
  override_rule2.dns_conditions.emplace_back(
      url::SchemeHostPort(GURL(kDnsHost1)),
      ProxyOverrideRule::DnsProbeCondition::Result::kResolved);

  auto config = ProxyConfig::CreateDirect();
  config.set_proxy_override_rules({std::move(override_rule1),
                                   std::move(override_rule2),
                                   std::move(override_rule3)});

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  AddDnsEntry(GURL(kDnsHost1), "1.2.3.4");
  AddDnsEntry(GURL(kDnsHost2), ERR_NAME_NOT_RESOLVED);

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);

  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request);

  ASSERT_FALSE(callback.have_result());
  EXPECT_THAT(callback.WaitForResult(), IsOk());

  EXPECT_TRUE(info.proxy_list().Equals(proxy_list2));
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       OverrideRuleWithHostAndPacFallbackConfigChangedToDirectDuringExecution) {
  ProxyConfig config = ProxyConfig::CreateAutoDetect();
  auto proxy_list = CreateProxyList(kProxy1);
  config.set_proxy_override_rules(
      {CreateOverrideRule(kMatchingRule, proxy_list, kDnsHost1)});

  ProxyConfig new_config = ProxyConfig::CreateDirect();
  new_config.set_proxy_override_rules(config.proxy_override_rules());

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  mock_host_resolver_->set_ondemand_mode(true);

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto* config_service_ptr = config_service.get();
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request);
  ASSERT_FALSE(callback.have_result());

  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://wpad/wpad.dat"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_TRUE(mock_host_resolver_->has_pending_requests());
  ASSERT_EQ(mock_host_resolver_->last_id(), 1U);

  // Update config.
  config_service_ptr->SetConfig(
      ProxyConfigWithAnnotation(new_config, TRAFFIC_ANNOTATION_FOR_TESTS));

  AddDnsEntry(GURL(kDnsHost1), ERR_NAME_NOT_RESOLVED);
  ASSERT_EQ(mock_host_resolver_->last_id(), 2U);
  mock_host_resolver_->ResolveOnlyRequestNow();

  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_TRUE(info.is_direct());
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       OverrideRuleWithHostAndPacFallbackConfigChangedToMatchingOverrideRule) {
  ProxyConfig config = ProxyConfig::CreateAutoDetect();
  auto proxy_list = CreateProxyList(kProxy1);
  config.set_proxy_override_rules(
      {CreateOverrideRule(kNonMatchingRule, proxy_list, kDnsHost1)});

  ProxyConfig new_config = ProxyConfig::CreateAutoDetect();
  new_config.set_proxy_override_rules(
      {CreateOverrideRule(kMatchingRule, proxy_list, kDnsHost1)});

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  mock_host_resolver_->set_ondemand_mode(true);

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto* config_service_ptr = config_service.get();
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request);
  ASSERT_FALSE(callback.have_result());

  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://wpad/wpad.dat"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  // Override rule was not matching, so not DNS request should be pending.
  ASSERT_FALSE(mock_host_resolver_->has_pending_requests());

  GURL sanitized_matching_url(kSanitizedMatchingUrl);
  JobMap jobs = GetPendingJobsForURLs(resolver, sanitized_matching_url);
  ASSERT_EQ(jobs.size(), 1U);

  // Update config.
  config_service_ptr->SetConfig(
      ProxyConfigWithAnnotation(new_config, TRAFFIC_ANNOTATION_FOR_TESTS));

  // Job was cancelled.
  EXPECT_TRUE(resolver.pending_jobs().empty());

  // PAC script gets downloaded again.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://wpad/wpad.dat"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  AddDnsEntry(GURL(kDnsHost1), "1.2.3.4");
  ASSERT_EQ(mock_host_resolver_->last_id(), 1U);
  mock_host_resolver_->ResolveOnlyRequestNow();

  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_TRUE(info.proxy_list().Equals(proxy_list));
}

TEST_F(
    ConfiguredProxyResolutionServiceTest,
    OverrideRuleWithHostConfigChangedToAdditionalPacFallbackDuringExecution) {
  ProxyConfig config = ProxyConfig::CreateDirect();
  auto proxy_list = CreateProxyList(kProxy1);
  config.set_proxy_override_rules(
      {CreateOverrideRule(kMatchingRule, proxy_list, kDnsHost1)});

  ProxyConfig new_config = ProxyConfig::CreateAutoDetect();
  new_config.set_proxy_override_rules(config.proxy_override_rules());

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  mock_host_resolver_->set_ondemand_mode(true);

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto* config_service_ptr = config_service.get();
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request);
  ASSERT_FALSE(callback.have_result());

  ASSERT_TRUE(mock_host_resolver_->has_pending_requests());
  ASSERT_EQ(mock_host_resolver_->last_id(), 1U);

  // Update config.
  config_service_ptr->SetConfig(
      ProxyConfigWithAnnotation(new_config, TRAFFIC_ANNOTATION_FOR_TESTS));

  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://wpad/wpad.dat"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  AddDnsEntry(GURL(kDnsHost1), ERR_NAME_NOT_RESOLVED);
  ASSERT_EQ(mock_host_resolver_->last_id(), 2U);
  mock_host_resolver_->ResolveOnlyRequestNow();

  GURL sanitized_matching_url(kSanitizedMatchingUrl);
  JobMap jobs = GetPendingJobsForURLs(resolver, sanitized_matching_url);
  jobs[sanitized_matching_url]->results()->UseNamedProxy("request1:80");
  jobs[sanitized_matching_url]->CompleteNow(OK);

  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_EQ(info.proxy_chain().ToDebugString(), "[request1:80]");
}

TEST_F(
    ConfiguredProxyResolutionServiceTest,
    OverrideRuleWithHostAndPacFallbackConfigChangedToDifferentPacFallbackDuringExecution) {
  GURL pac_url("http://foopy/proxy.pac");
  ProxyConfig config = ProxyConfig::CreateFromCustomPacURL(pac_url);
  auto proxy_list = CreateProxyList(kProxy1);
  config.set_proxy_override_rules(
      {CreateOverrideRule(kMatchingRule, proxy_list, kDnsHost1)});

  ProxyConfig new_config = ProxyConfig::CreateAutoDetect();
  new_config.set_proxy_override_rules(config.proxy_override_rules());

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  mock_host_resolver_->set_ondemand_mode(true);

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto* config_service_ptr = config_service.get();
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request);
  ASSERT_FALSE(callback.have_result());

  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_TRUE(mock_host_resolver_->has_pending_requests());
  ASSERT_EQ(mock_host_resolver_->last_id(), 1U);

  // Update config.
  config_service_ptr->SetConfig(
      ProxyConfigWithAnnotation(new_config, TRAFFIC_ANNOTATION_FOR_TESTS));

  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://wpad/wpad.dat"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript2);

  EXPECT_EQ(kValidPacScript216,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  AddDnsEntry(GURL(kDnsHost1), ERR_NAME_NOT_RESOLVED);
  ASSERT_EQ(mock_host_resolver_->last_id(), 2U);
  mock_host_resolver_->ResolveOnlyRequestNow();

  GURL sanitized_matching_url(kSanitizedMatchingUrl);
  JobMap jobs = GetPendingJobsForURLs(resolver, sanitized_matching_url);
  jobs[sanitized_matching_url]->results()->UseNamedProxy("request1:80");
  jobs[sanitized_matching_url]->CompleteNow(OK);

  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_EQ(info.proxy_chain().ToDebugString(), "[request1:80]");
}

TEST_F(
    ConfiguredProxyResolutionServiceTest,
    OverrideRuleWithHostAndPacFallbackConfigChangedToDifferentPacFallbackWithDelayDuringExecution) {
  GURL pac_url("http://foopy/proxy.pac");
  ProxyConfig config = ProxyConfig::CreateFromCustomPacURL(pac_url);
  auto proxy_list = CreateProxyList(kProxy1);
  config.set_proxy_override_rules(
      {CreateOverrideRule(kMatchingRule, proxy_list, kDnsHost1)});

  ProxyConfig new_config = ProxyConfig::CreateAutoDetect();
  new_config.set_proxy_override_rules(config.proxy_override_rules());

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  mock_host_resolver_->set_ondemand_mode(true);

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto* config_service_ptr = config_service.get();
  MockAsyncProxyResolver resolver;
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
  auto* factory_ptr = factory.get();
  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  auto fetcher = std::make_unique<MockPacFileFetcher>();
  auto* fetcher_ptr = fetcher.get();
  service.SetPacFileFetchers(std::move(fetcher),
                             std::make_unique<DoNothingDhcpPacFileFetcher>());

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
  EXPECT_TRUE(request);
  ASSERT_FALSE(callback.have_result());

  EXPECT_TRUE(fetcher_ptr->has_pending_request());
  EXPECT_EQ(GURL("http://foopy/proxy.pac"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript1);

  EXPECT_EQ(kValidPacScript116,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  ASSERT_TRUE(mock_host_resolver_->has_pending_requests());
  ASSERT_EQ(mock_host_resolver_->last_id(), 1U);

  // Update config.
  config_service_ptr->SetConfig(
      ProxyConfigWithAnnotation(new_config, TRAFFIC_ANNOTATION_FOR_TESTS));

  // Delay the second PAC's fetch.
  EXPECT_TRUE(fetcher_ptr->has_pending_request());

  // All DNS resolution requests should have been cancelled.
  ASSERT_FALSE(mock_host_resolver_->has_pending_requests());
  ASSERT_FALSE(callback.have_result());

  EXPECT_EQ(GURL("http://wpad/wpad.dat"), fetcher_ptr->pending_request_url());
  fetcher_ptr->NotifyFetchCompletion(OK, kValidPacScript2);

  EXPECT_EQ(kValidPacScript216,
            factory_ptr->pending_requests()[0]->script_data()->utf16());
  factory_ptr->pending_requests()[0]->CompleteNowWithForwarder(OK, &resolver);

  // New config's PAC file was fetched, so the request was restarted and a new
  // DNS resolution request was sent.
  ASSERT_TRUE(mock_host_resolver_->has_pending_requests());
  ASSERT_EQ(mock_host_resolver_->last_id(), 2U);

  AddDnsEntry(GURL(kDnsHost1), ERR_NAME_NOT_RESOLVED);
  mock_host_resolver_->ResolveOnlyRequestNow();

  GURL sanitized_matching_url(kSanitizedMatchingUrl);
  JobMap jobs = GetPendingJobsForURLs(resolver, sanitized_matching_url);
  jobs[sanitized_matching_url]->results()->UseNamedProxy("request1:80");
  jobs[sanitized_matching_url]->CompleteNow(OK);

  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_EQ(info.proxy_chain().ToDebugString(), "[request1:80]");
}

struct TwoDnsConditionsTestCase {
  bool first_condition_resolves;
  bool first_host_found;

  bool second_condition_resolves;
  bool second_host_found;

  bool resolution_completed_in_order = true;

  bool is_resolution_sync = false;

  bool is_rule_applied = false;
};

class TwoDnsConditionsConfiguredProxyResolutionServiceTest
    : public ConfiguredProxyResolutionServiceTest,
      public testing::WithParamInterface<TwoDnsConditionsTestCase> {
 protected:
  TwoDnsConditionsConfiguredProxyResolutionServiceTest() = default;
  ~TwoDnsConditionsConfiguredProxyResolutionServiceTest() override = default;
};

TEST_P(TwoDnsConditionsConfiguredProxyResolutionServiceTest,
       OverrideRuleWithTwoDnsConditionsParameterizedTest) {
  auto params = GetParam();

  auto proxy_list = CreateProxyList(kProxy1);
  auto config = ProxyConfig::CreateDirect();

  auto override_rule = CreateOverrideRule(
      kMatchingRule, proxy_list, kDnsHost1,
      params.first_condition_resolves
          ? ProxyOverrideRule::DnsProbeCondition::Result::kResolved
          : ProxyOverrideRule::DnsProbeCondition::Result::kNotFound);
  override_rule.dns_conditions.push_back(
      ProxyConfig::ProxyOverrideRule::DnsProbeCondition{
          .host = url::SchemeHostPort(GURL(kDnsHost2)),
          .result =
              params.second_condition_resolves
                  ? ProxyOverrideRule::DnsProbeCondition::Result::kResolved
                  : ProxyOverrideRule::DnsProbeCondition::Result::kNotFound});
  config.set_proxy_override_rules({std::move(override_rule)});

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  if (params.is_resolution_sync) {
    mock_host_resolver_->set_synchronous_mode(true);
  } else {
    mock_host_resolver_->set_ondemand_mode(true);
  }

  if (params.first_host_found) {
    AddDnsEntry(GURL(kDnsHost1), "1.2.3.4");
  } else {
    AddDnsEntry(GURL(kDnsHost1), ERR_NAME_NOT_RESOLVED);
  }

  if (params.second_host_found) {
    AddDnsEntry(GURL(kDnsHost2), "2.3.4.5");
  } else {
    AddDnsEntry(GURL(kDnsHost2), ERR_NAME_NOT_RESOLVED);
  }

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);

  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);

  if (params.is_resolution_sync) {
    EXPECT_THAT(rv, IsOk());
  } else {
    EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
    EXPECT_TRUE(request);
    ASSERT_FALSE(callback.have_result());

    ASSERT_EQ(mock_host_resolver_->last_id(), 2u);
    if (params.resolution_completed_in_order) {
      mock_host_resolver_->ResolveNow(1u);
      mock_host_resolver_->ResolveNow(2u);
    } else {
      mock_host_resolver_->ResolveNow(2u);
      mock_host_resolver_->ResolveNow(1u);
    }

    EXPECT_THAT(callback.WaitForResult(), IsOk());
  }

  if (params.is_rule_applied) {
    EXPECT_TRUE(info.proxy_list().Equals(proxy_list));
  } else {
    EXPECT_TRUE(info.is_direct());
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    TwoDnsConditionsConfiguredProxyResolutionServiceTest,
    ::testing::ValuesIn({
        // All DNS hosts found, and conditions fulfilled.
        // Rule applied.
        TwoDnsConditionsTestCase{.first_condition_resolves = true,
                                 .first_host_found = true,
                                 .second_condition_resolves = true,
                                 .second_host_found = true,
                                 .is_rule_applied = true},

        // First host not found, as expected.
        // Second host found, as expected.
        // Rule applied.
        TwoDnsConditionsTestCase{.first_condition_resolves = false,
                                 .first_host_found = false,
                                 .second_condition_resolves = true,
                                 .second_host_found = true,
                                 .is_rule_applied = true},

        // First host found, as expected.
        // Second host not found, as expected.
        // Rule applied.
        TwoDnsConditionsTestCase{.first_condition_resolves = true,
                                 .first_host_found = true,
                                 .second_condition_resolves = false,
                                 .second_host_found = false,
                                 .is_rule_applied = true},

        // First host not found, as expected.
        // Second host not found, as expected.
        // Rule applied.
        TwoDnsConditionsTestCase{.first_condition_resolves = false,
                                 .first_host_found = false,
                                 .second_condition_resolves = false,
                                 .second_host_found = false,
                                 .is_rule_applied = true},

        // First host not found, not expected.
        // Second host found, as expected.
        // Rule not applied.
        TwoDnsConditionsTestCase{.first_condition_resolves = true,
                                 .first_host_found = false,
                                 .second_condition_resolves = true,
                                 .second_host_found = true,
                                 .is_rule_applied = false},

        // First host found, not expected.
        // Second host found, as expected.
        // Rule not applied.
        TwoDnsConditionsTestCase{.first_condition_resolves = false,
                                 .first_host_found = true,
                                 .second_condition_resolves = true,
                                 .second_host_found = true,
                                 .is_rule_applied = false},

        // First host found, as expected.
        // Second host not found, not expected.
        // Rule not applied.
        TwoDnsConditionsTestCase{.first_condition_resolves = true,
                                 .first_host_found = true,
                                 .second_condition_resolves = true,
                                 .second_host_found = false,
                                 .is_rule_applied = false},

        // First host found, as expected.
        // Second host found, not expected.
        // Rule not applied.
        TwoDnsConditionsTestCase{.first_condition_resolves = true,
                                 .first_host_found = true,
                                 .second_condition_resolves = false,
                                 .second_host_found = true,
                                 .is_rule_applied = false},

        // Both hosts found, not expected.
        // Rule not applied.
        TwoDnsConditionsTestCase{.first_condition_resolves = false,
                                 .first_host_found = true,
                                 .second_condition_resolves = false,
                                 .second_host_found = true,
                                 .is_rule_applied = false},

        // Both hosts found synchronously, as expected.
        // Rule applied.
        TwoDnsConditionsTestCase{.first_condition_resolves = true,
                                 .first_host_found = true,
                                 .second_condition_resolves = true,
                                 .second_host_found = true,
                                 .is_resolution_sync = true,
                                 .is_rule_applied = true},

        // Both hosts found synchronously, second unexpected.
        // Rule not applied.
        TwoDnsConditionsTestCase{.first_condition_resolves = true,
                                 .first_host_found = true,
                                 .second_condition_resolves = true,
                                 .second_host_found = false,
                                 .is_resolution_sync = true,
                                 .is_rule_applied = false},

        // Both hosts found synchronously, first unexpected.
        // Rule not applied.
        TwoDnsConditionsTestCase{.first_condition_resolves = true,
                                 .first_host_found = false,
                                 .second_condition_resolves = true,
                                 .second_host_found = true,
                                 .is_resolution_sync = true,
                                 .is_rule_applied = false},

        // Both hosts found, as expected.
        // DNS resolution in order.
        // Rule applied.
        TwoDnsConditionsTestCase{.first_condition_resolves = true,
                                 .first_host_found = true,
                                 .second_condition_resolves = true,
                                 .second_host_found = true,
                                 .resolution_completed_in_order = true,
                                 .is_rule_applied = true},

        // Second host not found, unexpected.
        // DNS resolution in order.
        // Rule not applied.
        TwoDnsConditionsTestCase{.first_condition_resolves = true,
                                 .first_host_found = true,
                                 .second_condition_resolves = true,
                                 .second_host_found = false,
                                 .resolution_completed_in_order = true,
                                 .is_rule_applied = false},

        // Both hosts found, as expected.
        // DNS resolution out of order.
        // Rule applied.
        TwoDnsConditionsTestCase{.first_condition_resolves = true,
                                 .first_host_found = true,
                                 .second_condition_resolves = true,
                                 .second_host_found = true,
                                 .resolution_completed_in_order = false,
                                 .is_rule_applied = true},

        // Second host not found, unexpected.
        // DNS resolution out of order.
        // Rule not applied.
        TwoDnsConditionsTestCase{.first_condition_resolves = true,
                                 .first_host_found = true,
                                 .second_condition_resolves = true,
                                 .second_host_found = false,
                                 .resolution_completed_in_order = false,
                                 .is_rule_applied = false},
    }));

struct TwoRulesTestCase {
  bool first_rule_matches;
  bool first_rule_has_host;
  bool first_dns_host_resolves = false;
  bool result_is_first_rule = false;

  bool second_rule_matches;
  bool second_rule_has_host;
  bool second_dns_host_resolves = false;
  bool result_is_second_rule = false;

  bool completes_synchronously = false;
};

class TwoRulesConfiguredProxyResolutionServiceTest
    : public ConfiguredProxyResolutionServiceTest,
      public testing::WithParamInterface<TwoRulesTestCase> {
 protected:
  TwoRulesConfiguredProxyResolutionServiceTest() = default;
  ~TwoRulesConfiguredProxyResolutionServiceTest() override = default;
};

TEST_P(TwoRulesConfiguredProxyResolutionServiceTest,
       TwoOverrideRulesParameterizedTest) {
  auto params = GetParam();

  auto proxy_list1 = CreateProxyList(kProxy1);
  auto override_rule1 = CreateOverrideRule(
      params.first_rule_matches ? kMatchingRule : kNonMatchingRule,
      proxy_list1);
  if (params.first_rule_has_host) {
    override_rule1.dns_conditions.emplace_back(
        url::SchemeHostPort(GURL(kDnsHost1)),
        params.first_dns_host_resolves
            ? ProxyOverrideRule::DnsProbeCondition::Result::kResolved
            : ProxyOverrideRule::DnsProbeCondition::Result::kNotFound);
  }

  auto proxy_list2 = CreateProxyList(kProxy2);
  auto override_rule2 = CreateOverrideRule(
      params.second_rule_matches ? kMatchingRule : kNonMatchingRule,
      proxy_list2);
  if (params.second_rule_has_host) {
    override_rule2.dns_conditions.emplace_back(
        url::SchemeHostPort(GURL(kDnsHost2)),
        params.second_dns_host_resolves
            ? ProxyOverrideRule::DnsProbeCondition::Result::kResolved
            : ProxyOverrideRule::DnsProbeCondition::Result::kNotFound);
  }

  auto config = ProxyConfig::CreateDirect();
  config.set_proxy_override_rules(
      {std::move(override_rule1), std::move(override_rule2)});

  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  AddDnsEntry(GURL(kDnsHost1), "1.2.3.4");
  AddDnsEntry(GURL(kDnsHost2), "2.3.4.5");

  auto config_service =
      std::make_unique<MockProxyConfigService>(std::move(config));
  auto factory = std::make_unique<MockAsyncProxyResolverFactory>(false);

  ConfiguredProxyResolutionService service(
      std::move(config_service), std::move(factory), mock_host_resolver_.get(),
      /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  int rv = service.ResolveProxy(
      GURL(kMatchingUrl), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);

  if (params.completes_synchronously) {
    EXPECT_THAT(rv, IsOk());
  } else {
    EXPECT_THAT(rv, IsError(ERR_IO_PENDING));
    EXPECT_TRUE(request);

    ASSERT_FALSE(callback.have_result());
    EXPECT_THAT(callback.WaitForResult(), IsOk());
  }

  if (params.result_is_first_rule) {
    EXPECT_TRUE(info.proxy_list().Equals(proxy_list1));
  } else if (params.result_is_second_rule) {
    EXPECT_TRUE(info.proxy_list().Equals(proxy_list2));
  } else {
    EXPECT_TRUE(info.is_direct());
  }
}

INSTANTIATE_TEST_SUITE_P(,
                         TwoRulesConfiguredProxyResolutionServiceTest,
                         ::testing::ValuesIn({
                             // Sync first rule applied.
                             // Sync second rule skipped.
                             TwoRulesTestCase{.first_rule_matches = true,
                                              .first_rule_has_host = false,
                                              .result_is_first_rule = true,
                                              .second_rule_matches = true,
                                              .second_rule_has_host = false,
                                              .result_is_second_rule = false,
                                              .completes_synchronously = true},

                             // Sync first rule doesn't match.
                             // Sync second rule applied.
                             TwoRulesTestCase{.first_rule_matches = false,
                                              .first_rule_has_host = false,
                                              .result_is_first_rule = false,
                                              .second_rule_matches = true,
                                              .second_rule_has_host = false,
                                              .result_is_second_rule = true,
                                              .completes_synchronously = true},

                             // Both sync rules don't match.
                             TwoRulesTestCase{.first_rule_matches = false,
                                              .first_rule_has_host = false,
                                              .result_is_first_rule = false,
                                              .second_rule_matches = false,
                                              .second_rule_has_host = false,
                                              .result_is_second_rule = false,
                                              .completes_synchronously = true},

                             // Async first rule applied.
                             // Sync second rule skipped.
                             TwoRulesTestCase{.first_rule_matches = true,
                                              .first_rule_has_host = true,
                                              .first_dns_host_resolves = true,
                                              .result_is_first_rule = true,
                                              .second_rule_matches = true,
                                              .second_rule_has_host = false,
                                              .result_is_second_rule = false},

                             // Async first rule doesn't match.
                             // Sync second rule applied.
                             TwoRulesTestCase{.first_rule_matches = false,
                                              .first_rule_has_host = true,
                                              .first_dns_host_resolves = true,
                                              .result_is_first_rule = false,
                                              .second_rule_matches = true,
                                              .second_rule_has_host = false,
                                              .result_is_second_rule = true,
                                              .completes_synchronously = true},

                             // Async first rule matches, but doesn't apply.
                             // Sync second rule applied.
                             TwoRulesTestCase{.first_rule_matches = true,
                                              .first_rule_has_host = true,
                                              .first_dns_host_resolves = false,
                                              .result_is_first_rule = false,
                                              .second_rule_matches = true,
                                              .second_rule_has_host = false,
                                              .result_is_second_rule = true},

                             // Async first rule doesn't match.
                             // Sync second rule doesn't match.
                             TwoRulesTestCase{.first_rule_matches = false,
                                              .first_rule_has_host = true,
                                              .first_dns_host_resolves = false,
                                              .result_is_first_rule = false,
                                              .second_rule_matches = false,
                                              .second_rule_has_host = false,
                                              .result_is_second_rule = false,
                                              .completes_synchronously = true},

                             // Sync first rule applied.
                             // Async second rule skipped.
                             TwoRulesTestCase{.first_rule_matches = true,
                                              .first_rule_has_host = false,
                                              .result_is_first_rule = true,
                                              .second_rule_matches = true,
                                              .second_rule_has_host = true,
                                              .second_dns_host_resolves = true,
                                              .result_is_second_rule = false,
                                              .completes_synchronously = true},

                             // Sync first rule doesn't match.
                             // Async second rule applied.
                             TwoRulesTestCase{.first_rule_matches = false,
                                              .first_rule_has_host = false,
                                              .result_is_first_rule = false,
                                              .second_rule_matches = true,
                                              .second_rule_has_host = true,
                                              .second_dns_host_resolves = true,
                                              .result_is_second_rule = true},

                             // Sync first rule doesn't match.
                             // Async second rule matches, but doesn't apply.
                             TwoRulesTestCase{.first_rule_matches = false,
                                              .first_rule_has_host = false,
                                              .result_is_first_rule = false,
                                              .second_rule_matches = true,
                                              .second_rule_has_host = true,
                                              .second_dns_host_resolves = false,
                                              .result_is_second_rule = false},

                             // Sync first rule doesn't match.
                             // Async second rule doesn't match.
                             TwoRulesTestCase{.first_rule_matches = false,
                                              .first_rule_has_host = false,
                                              .result_is_first_rule = false,
                                              .second_rule_matches = false,
                                              .second_rule_has_host = true,
                                              .second_dns_host_resolves = true,
                                              .result_is_second_rule = false,
                                              .completes_synchronously = true},

                             // Async first rule applied.
                             // Async second rule skipped.
                             TwoRulesTestCase{.first_rule_matches = true,
                                              .first_rule_has_host = true,
                                              .first_dns_host_resolves = true,
                                              .result_is_first_rule = true,
                                              .second_rule_matches = true,
                                              .second_rule_has_host = true,
                                              .second_dns_host_resolves = true,
                                              .result_is_second_rule = false},

                             // Async first rule match, but not applied.
                             // Async second rule applied.
                             TwoRulesTestCase{.first_rule_matches = true,
                                              .first_rule_has_host = true,
                                              .first_dns_host_resolves = false,
                                              .result_is_first_rule = false,
                                              .second_rule_matches = true,
                                              .second_rule_has_host = true,
                                              .second_dns_host_resolves = true,
                                              .result_is_second_rule = true},

                             // Async first rule doesn't match.
                             // Async second rule applied.
                             TwoRulesTestCase{.first_rule_matches = false,
                                              .first_rule_has_host = true,
                                              .first_dns_host_resolves = true,
                                              .result_is_first_rule = false,
                                              .second_rule_matches = true,
                                              .second_rule_has_host = true,
                                              .second_dns_host_resolves = true,
                                              .result_is_second_rule = true},

                             // Async first rule match, but not applied.
                             // Async second rule match, but not applied.
                             TwoRulesTestCase{.first_rule_matches = true,
                                              .first_rule_has_host = true,
                                              .first_dns_host_resolves = false,
                                              .result_is_first_rule = false,
                                              .second_rule_matches = true,
                                              .second_rule_has_host = true,
                                              .second_dns_host_resolves = false,
                                              .result_is_second_rule = false},

                             // Both async rules don't match.
                             TwoRulesTestCase{.first_rule_matches = false,
                                              .first_rule_has_host = true,
                                              .first_dns_host_resolves = true,
                                              .result_is_first_rule = false,
                                              .second_rule_matches = false,
                                              .second_rule_has_host = true,
                                              .second_dns_host_resolves = true,
                                              .result_is_second_rule = false,
                                              .completes_synchronously = true},

                         }));

TEST_F(ConfiguredProxyResolutionServiceTest, DynamicRoutingRuleApplied) {
  ProxyConfig config = ProxyConfig::CreateDirect();
  ProxyConfig::DynamicRoutingConfig dynamic_config;
  dynamic_config.routing_rules.push_back(
      CreateDynamicRoutingRule("www.google.com", "proxy1:80"));
  config.set_dynamic_routing_config(dynamic_config);

  auto [service, config_service] = CreateServiceWithSystemResolver(config);

  // Matching URL gets routed.
  EXPECT_EQ("[proxy1:80]", ResolveProxySynchronously(
                               service.get(), GURL("http://www.google.com"))
                               .proxy_chain()
                               .ToDebugString());

  // Non-matching URL should go DIRECT.
  EXPECT_TRUE(
      ResolveProxySynchronously(service.get(), GURL("http://www.yahoo.com"))
          .is_direct());
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       OverrideRulesPrecedesDynamicRoutingRules) {
  mock_host_resolver_ = std::make_unique<MockHostResolver>();
  ProxyConfig config = ProxyConfig::CreateDirect();
  config.set_proxy_override_rules({CreateOverrideRule(
      "www.google.com", CreateProxyList("PROXY override_proxy:80"))});

  ProxyConfig::DynamicRoutingConfig dynamic_config;
  dynamic_config.routing_rules.push_back(
      CreateDynamicRoutingRule("www.google.com", "dynamic_proxy:80"));
  config.set_dynamic_routing_config(dynamic_config);

  auto [service, config_service] = CreateServiceWithSystemResolver(config);

  // OverrideRule has higher priority than DynamicRoutingRule.
  EXPECT_EQ(
      "[override_proxy:80]",
      ResolveProxySynchronously(service.get(), GURL("http://www.google.com"))
          .proxy_chain()
          .ToDebugString());
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       DynamicRoutingPvdOnlyUpdateDoesNotResetPac) {
  auto [service, config_service] = CreateServiceWithSystemResolver();

  // Initial resolve: DIRECT.
  EXPECT_TRUE(
      ResolveProxySynchronously(service.get(), GURL("http://www.google.com"))
          .is_direct());

  // Update ProxyConfig with dynamic routing rule only (PvD update).
  config_service->SetDynamicRoutingConfig(
      /*is_update_in_progress=*/false,
      {CreateDynamicRoutingRule("www.google.com", "pvd_proxy:443",
                                ProxyServer::SCHEME_HTTPS)});

  // Resolve again: should immediately use pvd_proxy:443 without resetting.
  EXPECT_EQ(
      "[https://pvd_proxy:443]",
      ResolveProxySynchronously(service.get(), GURL("http://www.google.com"))
          .proxy_chain()
          .ToDebugString());
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       DynamicRoutingUpdateInProgressPausesNetworkRequests) {
  auto [service, config_service] = CreateServiceWithSystemResolver();
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/true);

  RecordingNetLogObserver net_log_observer;
  std::unique_ptr<ProxyResolutionRequest> request;
  ProxyInfo info;
  TestCompletionCallback callback;
  int rv = service->ResolveProxy(
      GURL("http://www.google.com"), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
      NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY);
  EXPECT_THAT(rv, IsError(ERR_IO_PENDING));

  // Clear is_update_in_progress and supply dynamic routing rule.
  ProxyConfig::DynamicRoutingRule dynamic_rule = CreateDynamicRoutingRule(
      "www.google.com", "pvd_proxy:443", ProxyServer::SCHEME_HTTPS);
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/false,
                                          {dynamic_rule});

  // Now callback should finish and return OK with pvd_proxy:443.
  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_EQ("[https://pvd_proxy:443]", info.proxy_chain().ToDebugString());

  auto entries = net_log_observer.GetEntries();
  EXPECT_TRUE(LogContainsBeginEvent(entries, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 1,
      NetLogEventType::
          PROXY_RESOLUTION_SERVICE_WAITING_FOR_DYNAMIC_PROXY_CONFIGS));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 2,
      NetLogEventType::
          PROXY_RESOLUTION_SERVICE_WAITING_FOR_DYNAMIC_PROXY_CONFIGS));
  EXPECT_TRUE(LogContainsEvent(
      entries, 3, NetLogEventType::PROXY_RESOLUTION_DYNAMIC_RULE_APPLIED,
      NetLogEventPhase::NONE));
  EXPECT_EQ(entries[3].params, dynamic_rule.ToDict());
  EXPECT_TRUE(LogContainsEvent(
      entries, 4, NetLogEventType::PROXY_RESOLUTION_SERVICE_RESOLVED_PROXY_LIST,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEndEvent(entries, 5,
                                  NetLogEventType::PROXY_RESOLUTION_SERVICE));
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       DynamicRoutingConfigUpdate_PendingRequestCancelledInCallback) {
  auto [service, config_service] = CreateServiceWithSystemResolver();
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/true);

  ProxyInfo info1;
  std::unique_ptr<ProxyResolutionRequest> req1;
  ProxyInfo info2;
  std::unique_ptr<ProxyResolutionRequest> req2;
  int number_of_callbacks_run = 0;

  auto cb1 = base::BindLambdaForTesting([&](int result) {
    number_of_callbacks_run++;
    req2.reset();
  });
  auto cb2 = base::BindLambdaForTesting([&](int result) {
    number_of_callbacks_run++;
    req1.reset();
  });

  EXPECT_THAT(service->ResolveProxy(
                  GURL("http://www.google.com"), std::string(),
                  NetworkAnonymizationKey(), handles::kInvalidNetworkHandle,
                  &info1, cb1, &req1, NetLogWithSource(), DEFAULT_PRIORITY),
              IsError(ERR_IO_PENDING));
  EXPECT_THAT(service->ResolveProxy(
                  GURL("http://www.yahoo.com"), std::string(),
                  NetworkAnonymizationKey(), handles::kInvalidNetworkHandle,
                  &info2, cb2, &req2, NetLogWithSource(), DEFAULT_PRIORITY),
              IsError(ERR_IO_PENDING));

  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/false);

  // Exactly one callback ran, and it cancelled the other request before it
  // could be processed.
  EXPECT_EQ(number_of_callbacks_run, 1);
}

// Tests that deleting the ConfiguredProxyResolutionService synchronously from a
// resumed request's completion callback during a dynamic routing update does
// not cause a use-after-free.
TEST_F(ConfiguredProxyResolutionServiceTest,
       DynamicRoutingConfigUpdate_ServiceDeletedInCallback) {
  auto [service, config_service] = CreateServiceWithSystemResolver();
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/true);

  ProxyInfo info1;
  std::unique_ptr<ProxyResolutionRequest> req1;
  ProxyInfo info2;
  std::unique_ptr<ProxyResolutionRequest> req2;
  int resolved_before_destruction = 0;
  int completed_during_destruction = 0;

  auto on_complete = [&](int result) {
    EXPECT_THAT(result, IsOk());
    if (service) {
      resolved_before_destruction++;
      config_service = nullptr;
      service.reset();
    } else {
      completed_during_destruction++;
    }
  };

  EXPECT_THAT(service->ResolveProxy(
                  GURL("http://www.google.com"), std::string(),
                  NetworkAnonymizationKey(), handles::kInvalidNetworkHandle,
                  &info1, base::BindLambdaForTesting(on_complete), &req1,
                  NetLogWithSource(), DEFAULT_PRIORITY),
              IsError(ERR_IO_PENDING));
  EXPECT_THAT(service->ResolveProxy(
                  GURL("http://www.yahoo.com"), std::string(),
                  NetworkAnonymizationKey(), handles::kInvalidNetworkHandle,
                  &info2, base::BindLambdaForTesting(on_complete), &req2,
                  NetLogWithSource(), DEFAULT_PRIORITY),
              IsError(ERR_IO_PENDING));

  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/false);

  // The first resumed request deletes `service` (whose destructor aborts the
  // remaining request while `service` is already null), and
  // OnProxyConfigChanged returns early via `weak_this` without UAF.
  EXPECT_EQ(resolved_before_destruction, 1);
  EXPECT_EQ(completed_during_destruction, 1);
  EXPECT_FALSE(service);
}

// Tests that in-place dynamic routing updates cancel and restart in-flight
// per-request PAC `GetProxyForURL` jobs (`resolve_job_`) without restarting
// service-level PAC script initialization or hitting CHECK(!is_started()), and
// pause them while a dynamic routing update is in progress so newly fetched
// higher-priority dynamic routing rules can be applied.
TEST_F(ConfiguredProxyResolutionServiceTest,
       DynamicRoutingConfigUpdate_InFlightPacRequestPausedAndResumed) {
  auto [resolver, service, config_service, factory] =
      CreateServiceWithPacResolver();

  GURL url("http://www.google.com/");
  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  EXPECT_THAT(service->ResolveProxy(
                  url, std::string(), NetworkAnonymizationKey(),
                  handles::kInvalidNetworkHandle, &info, callback.callback(),
                  &request, NetLogWithSource(), DEFAULT_PRIORITY),
              IsError(ERR_IO_PENDING));

  // Complete service-level PAC script initialization so `request` starts an
  // in-flight per-request `GetProxyForURL` job (`resolve_job_`).
  ASSERT_EQ(1u, factory->pending_requests().size());
  factory->pending_requests()[0]->CompleteNowWithForwarder(OK, resolver.get());
  ASSERT_EQ(1u, resolver->pending_jobs().size());
  EXPECT_EQ(url, resolver->pending_jobs()[0]->url());

  // Trigger a dynamic routing rule update while the per-request
  // `GetProxyForURL` job is in flight (with is_update_in_progress = false).
  // Service-level PAC initialization is not re-run (`factory->pending_requests`
  // remains empty), while the per-request `GetProxyForURL` job is cancelled and
  // re-issued against the updated rules without hitting CHECK(!is_started()).
  auto other_rule = CreateDynamicRoutingRule("www.other.com", "other_proxy:443",
                                             ProxyServer::SCHEME_HTTPS);
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/false,
                                          {other_rule});

  EXPECT_TRUE(factory->pending_requests().empty());
  EXPECT_EQ(1u, resolver->cancelled_jobs().size());
  ASSERT_EQ(1u, resolver->pending_jobs().size());
  EXPECT_EQ(url, resolver->pending_jobs()[0]->url());
  EXPECT_FALSE(callback.have_result());

  // Now start a dynamic routing update (is_update_in_progress = true) while
  // the re-issued per-request `GetProxyForURL` job is still in flight. The
  // active `GetProxyForURL` job is cancelled and `request` pauses until the
  // dynamic routing update completes (again without re-fetching the PAC
  // script).
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/true,
                                          {other_rule});

  EXPECT_TRUE(factory->pending_requests().empty());
  EXPECT_EQ(2u, resolver->cancelled_jobs().size());
  EXPECT_TRUE(resolver->pending_jobs().empty());
  EXPECT_FALSE(callback.have_result());

  // Complete the dynamic routing update with a rule matching `url` so `request`
  // resolves synchronously using the new higher-priority dynamic routing rule
  // without issuing another `GetProxyForURL` job.
  config_service->SetDynamicRoutingConfig(
      /*is_update_in_progress=*/false,
      {other_rule, CreateDynamicRoutingRule("www.google.com", "pvd_proxy:443",
                                            ProxyServer::SCHEME_HTTPS)});

  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_EQ("[https://pvd_proxy:443]", info.proxy_chain().ToDebugString());
}

// Tests that starting a dynamic routing update while a `ProxyOverrideRules`
// (POR) DNS probe is in flight leaves the POR DNS probe running; if the POR
// rule does not apply when the DNS probe finishes (even for an implicit-bypass
// URL like `http://localhost`), the request pauses until the dynamic routing
// update completes and then resolves against the updated dynamic routing rules
// without re-probing DNS.
TEST_F(ConfiguredProxyResolutionServiceTest,
       DynamicRoutingConfigUpdate_InFlightDnsProbeContinuesAndPauses) {
  mock_host_resolver_ = std::make_unique<MockCachingHostResolver>();
  mock_host_resolver_->set_ondemand_mode(true);

  ProxyConfig config = ProxyConfig::CreateDirect();
  config.set_proxy_override_rules({CreateOverrideRule(
      "http://localhost", CreateProxyList(kProxy1), kDnsHost1,
      ProxyOverrideRule::DnsProbeCondition::Result::kResolved, "<-loopback>")});
  auto [service, config_service] = CreateServiceWithSystemResolver(config);

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  RecordingNetLogObserver net_log_observer;
  base::HistogramTester histogram_tester;
  EXPECT_THAT(
      service->ResolveProxy(
          GURL("http://localhost"), std::string(), NetworkAnonymizationKey(),
          handles::kInvalidNetworkHandle, &info, callback.callback(), &request,
          NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY),
      IsError(ERR_IO_PENDING));
  ASSERT_TRUE(mock_host_resolver_->has_pending_requests());
  EXPECT_EQ(1u, mock_host_resolver_->num_resolve());

  // Starting a dynamic routing update leaves the in-flight POR DNS probe
  // running.
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/true);
  ASSERT_TRUE(mock_host_resolver_->has_pending_requests());
  EXPECT_FALSE(callback.have_result());

  // Resolve the POR DNS probe while the dynamic routing update is still in
  // progress. Since the POR DNS condition fails, the request pauses waiting for
  // dynamic routing configs (rather than prematurely resolving to DIRECT via
  // implicit PAC bypass rules).
  AddDnsEntry(GURL(kDnsHost1), ERR_NAME_NOT_RESOLVED);
  mock_host_resolver_->ResolveOnlyRequestNow();
  EXPECT_FALSE(mock_host_resolver_->has_pending_requests());
  EXPECT_FALSE(callback.have_result());

  // A redundant pause notification while already paused must be a clean no-op
  // (neither opening a second NetLog wait event nor double-counting the pause
  // histogram).
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/true);
  EXPECT_FALSE(callback.have_result());

  // Completing the dynamic routing update resumes the request at
  // ContinueProxyResolution() without issuing a second POR DNS probe and
  // applies the new dynamic routing rule.
  config_service->SetDynamicRoutingConfig(
      /*is_update_in_progress=*/false,
      {CreateDynamicRoutingRule("localhost", "pvd_proxy:443",
                                ProxyServer::SCHEME_HTTPS)});
  EXPECT_FALSE(mock_host_resolver_->has_pending_requests());
  EXPECT_EQ(1u, mock_host_resolver_->num_resolve());

  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_EQ("[https://pvd_proxy:443]", info.proxy_chain().ToDebugString());
  histogram_tester.ExpectUniqueSample(
      "Net.ProxyResolution.DynamicRoutingPause.PausedRequestCount", 1, 1);

  const auto& entries = net_log_observer.GetEntries();
  ASSERT_EQ(entries.size(), 11u);
  EXPECT_TRUE(LogContainsBeginEvent(entries, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 1, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULES));
  EXPECT_TRUE(LogContainsEvent(entries, 2,
                               NetLogEventType::PROXY_OVERRIDE_HOST_RESOLUTION,
                               NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEvent(
      entries, 3, NetLogEventType::PROXY_OVERRIDE_BEGIN_HOST_RESOLUTION,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEvent(
      entries, 4, NetLogEventType::PROXY_OVERRIDE_END_HOST_RESOLUTION,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 5, NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULES));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 6,
      NetLogEventType::
          PROXY_RESOLUTION_SERVICE_WAITING_FOR_DYNAMIC_PROXY_CONFIGS));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 7,
      NetLogEventType::
          PROXY_RESOLUTION_SERVICE_WAITING_FOR_DYNAMIC_PROXY_CONFIGS));
  EXPECT_TRUE(LogContainsEvent(
      entries, 8, NetLogEventType::PROXY_RESOLUTION_DYNAMIC_RULE_APPLIED,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEvent(
      entries, 9, NetLogEventType::PROXY_RESOLUTION_SERVICE_RESOLVED_PROXY_LIST,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEndEvent(entries, 10,
                                  NetLogEventType::PROXY_RESOLUTION_SERVICE));
}

// Tests that if a resumed request's synchronous callback starts a dynamic
// routing update or resets the proxy config mid-loop in
// SetPacReadyAndResumePendingRequests(), the remaining unvisited pending
// request's NetLog wait events stay balanced.
TEST_F(ConfiguredProxyResolutionServiceTest,
       DynamicRoutingConfigUpdate_ReadinessResetInCallbackBalancesWaitEvents) {
  ProxyConfig::DynamicRoutingConfig dynamic_config;
  dynamic_config.routing_rules = {CreateDynamicRoutingRule(
      "www.google.com", "pvd_proxy:443", ProxyServer::SCHEME_HTTPS)};
  ProxyConfig config =
      ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy.pac"));
  config.set_dynamic_routing_config(dynamic_config);
  auto [resolver, service, config_service, factory] =
      CreateServiceWithPacResolver(config);

  RecordingNetLogObserver net_log_observer;
  NetLogWithSource net_log1 = NetLogWithSource::Make(NetLogSourceType::NONE);
  NetLogWithSource net_log2 = NetLogWithSource::Make(NetLogSourceType::NONE);
  ProxyInfo info1;
  ProxyInfo info2;
  std::unique_ptr<ProxyResolutionRequest> req1;
  std::unique_ptr<ProxyResolutionRequest> req2;
  int callbacks_run = 0;
  NetLogSource second_completed_source;

  auto make_callback = [&](NetLogSource source) {
    return base::BindLambdaForTesting([&, source](int result) {
      EXPECT_THAT(result, IsOk());
      callbacks_run++;
      if (callbacks_run == 1) {
        // Trigger a dynamic routing update from the first resumed request's
        // synchronous callback, pausing the remaining sibling request.
        config_service->SetDynamicRoutingConfig(
            /*is_update_in_progress=*/true, dynamic_config.routing_rules);
      } else {
        second_completed_source = source;
      }
    });
  };

  EXPECT_THAT(service->ResolveProxy(GURL("http://www.google.com/1"),
                                    std::string(), NetworkAnonymizationKey(),
                                    handles::kInvalidNetworkHandle, &info1,
                                    make_callback(net_log1.source()), &req1,
                                    net_log1, DEFAULT_PRIORITY),
              IsError(ERR_IO_PENDING));
  EXPECT_THAT(service->ResolveProxy(GURL("http://www.google.com/2"),
                                    std::string(), NetworkAnonymizationKey(),
                                    handles::kInvalidNetworkHandle, &info2,
                                    make_callback(net_log2.source()), &req2,
                                    net_log2, DEFAULT_PRIORITY),
              IsError(ERR_IO_PENDING));

  // Complete PAC initialization. The first resumed request resolves
  // synchronously via the dynamic routing rule and its callback starts a new
  // dynamic routing update, pausing the second request.
  ASSERT_EQ(1u, factory->pending_requests().size());
  factory->pending_requests()[0]->CompleteNowWithForwarder(OK, resolver.get());
  EXPECT_EQ(1, callbacks_run);

  // Trigger a PAC config reset while the second request is paused on dynamic
  // routing configs, then finish both PAC initialization and the dynamic
  // routing update.
  ProxyConfig new_pac_config =
      ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy2.pac"));
  new_pac_config.set_dynamic_routing_config(dynamic_config);
  config_service->SetConfig(
      ProxyConfigWithAnnotation(new_pac_config, TRAFFIC_ANNOTATION_FOR_TESTS));
  ASSERT_EQ(1u, factory->pending_requests().size());
  factory->pending_requests()[0]->CompleteNowWithForwarder(OK, resolver.get());
  EXPECT_EQ(2, callbacks_run);

  auto entries = net_log_observer.GetEntriesForSource(second_completed_source);
  ASSERT_EQ(entries.size(), 10u);
  EXPECT_TRUE(LogContainsBeginEvent(entries, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 1,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 2,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 3,
      NetLogEventType::
          PROXY_RESOLUTION_SERVICE_WAITING_FOR_DYNAMIC_PROXY_CONFIGS));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 4,
      NetLogEventType::
          PROXY_RESOLUTION_SERVICE_WAITING_FOR_DYNAMIC_PROXY_CONFIGS));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 5,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 6,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));
  EXPECT_TRUE(LogContainsEvent(
      entries, 7, NetLogEventType::PROXY_RESOLUTION_DYNAMIC_RULE_APPLIED,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEvent(
      entries, 8, NetLogEventType::PROXY_RESOLUTION_SERVICE_RESOLVED_PROXY_LIST,
      NetLogEventPhase::NONE));
  EXPECT_TRUE(LogContainsEndEvent(entries, 9,
                                  NetLogEventType::PROXY_RESOLUTION_SERVICE));
}

// Tests that a dynamic routing update starting while service-level PAC script
// initialization (`init_proxy_resolver_`) is in flight does not restart PAC
// script initialization, and keeps pending URL requests paused on dynamic
// routing configs after PAC script initialization completes.
TEST_F(ConfiguredProxyResolutionServiceTest,
       DynamicRoutingUpdateInProgressDuringPacInitPausesPendingRequests) {
  auto [resolver, service, config_service, factory] =
      CreateServiceWithPacResolver();

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  RecordingNetLogObserver net_log_observer;
  EXPECT_THAT(
      service->ResolveProxy(
          GURL("http://www.google.com/"), std::string(),
          NetworkAnonymizationKey(), handles::kInvalidNetworkHandle, &info,
          callback.callback(), &request,
          NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY),
      IsError(ERR_IO_PENDING));
  ASSERT_EQ(1u, factory->pending_requests().size());
  auto* initial_pac_init_request = factory->pending_requests()[0].get();

  // Start a dynamic routing update while service-level PAC script
  // initialization is in flight (PAC-fetching -> Both-fetching). The in-flight
  // PAC script initialization request must not be restarted.
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/true);
  ASSERT_EQ(1u, factory->pending_requests().size());
  EXPECT_EQ(initial_pac_init_request, factory->pending_requests()[0].get());

  // Complete service-level PAC script initialization while
  // `is_update_in_progress` is still true (Both-fetching -> PvD-fetching).
  // `request` must remain paused waiting for dynamic proxy configs instead of
  // starting a per-request `GetProxyForURL` job (`resolver->pending_jobs()`)
  // with stale rules.
  factory->pending_requests()[0]->CompleteNowWithForwarder(OK, resolver.get());
  EXPECT_TRUE(resolver->pending_jobs().empty());
  EXPECT_FALSE(callback.have_result());

  // Finish the dynamic routing update with a rule matching the request URL
  // (PvD-fetching -> Neither-fetching).
  config_service->SetDynamicRoutingConfig(
      /*is_update_in_progress=*/false,
      {CreateDynamicRoutingRule("www.google.com", "pvd_proxy:443",
                                ProxyServer::SCHEME_HTTPS)});

  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_EQ("[https://pvd_proxy:443]", info.proxy_chain().ToDebugString());

  auto entries = net_log_observer.GetEntries();
  EXPECT_TRUE(LogContainsBeginEvent(entries, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 1,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 2,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 3,
      NetLogEventType::
          PROXY_RESOLUTION_SERVICE_WAITING_FOR_DYNAMIC_PROXY_CONFIGS));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 4,
      NetLogEventType::
          PROXY_RESOLUTION_SERVICE_WAITING_FOR_DYNAMIC_PROXY_CONFIGS));
}

// Tests that switching to a PAC config while URL requests are paused on a
// dynamic routing update transitions those requests to waiting for
// service-level PAC script initialization, and that completing the dynamic
// routing update before PAC script initialization finishes does not restart PAC
// script initialization.
TEST_F(ConfiguredProxyResolutionServiceTest,
       DynamicRoutingUpdateCompletesDuringPacInitAfterConfigReset) {
  auto [resolver, service, config_service, factory] =
      CreateServiceWithPacResolver(ProxyConfig::CreateDirect());
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/true);

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  RecordingNetLogObserver net_log_observer;
  EXPECT_THAT(
      service->ResolveProxy(
          GURL("http://www.google.com/"), std::string(),
          NetworkAnonymizationKey(), handles::kInvalidNetworkHandle, &info,
          callback.callback(), &request,
          NetLogWithSource::Make(NetLogSourceType::NONE), DEFAULT_PRIORITY),
      IsError(ERR_IO_PENDING));

  // Switch to a PAC config while paused on PvD (PvD-fetching -> Both-fetching).
  // SuspendAllPendingRequests() transitions `request` to waiting for
  // service-level PAC script initialization.
  ProxyConfig pac_config =
      ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy.pac"));
  ProxyConfig::DynamicRoutingConfig dynamic_config;
  dynamic_config.is_update_in_progress = true;
  pac_config.set_dynamic_routing_config(dynamic_config);
  config_service->SetConfig(
      ProxyConfigWithAnnotation(pac_config, TRAFFIC_ANNOTATION_FOR_TESTS));
  ASSERT_EQ(1u, factory->pending_requests().size());
  auto* initial_pac_init_request = factory->pending_requests()[0].get();

  // Complete the PvD update while service-level PAC script initialization is
  // still in flight (Both-fetching -> PAC-fetching). In-flight PAC script
  // initialization must not be restarted.
  config_service->SetDynamicRoutingConfig(
      /*is_update_in_progress=*/false,
      {CreateDynamicRoutingRule("www.google.com", "pvd_proxy:443",
                                ProxyServer::SCHEME_HTTPS)});
  ASSERT_EQ(1u, factory->pending_requests().size());
  EXPECT_EQ(initial_pac_init_request, factory->pending_requests()[0].get());
  EXPECT_FALSE(callback.have_result());

  // Complete service-level PAC script initialization (PAC-fetching ->
  // Neither-fetching); `request` resolves immediately using the updated dynamic
  // routing rule.
  factory->pending_requests()[0]->CompleteNowWithForwarder(OK, resolver.get());
  EXPECT_THAT(callback.WaitForResult(), IsOk());
  EXPECT_EQ("[https://pvd_proxy:443]", info.proxy_chain().ToDebugString());

  auto entries = net_log_observer.GetEntries();
  EXPECT_TRUE(LogContainsBeginEvent(entries, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 1,
      NetLogEventType::
          PROXY_RESOLUTION_SERVICE_WAITING_FOR_DYNAMIC_PROXY_CONFIGS));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 2,
      NetLogEventType::
          PROXY_RESOLUTION_SERVICE_WAITING_FOR_DYNAMIC_PROXY_CONFIGS));
  EXPECT_TRUE(LogContainsBeginEvent(
      entries, 3,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));
  EXPECT_TRUE(LogContainsEndEvent(
      entries, 4,
      NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC));
}

// Tests that when a failed automatic PAC configuration falls back to Direct
// (with a background poller scheduled), a subsequent proxy config change to
// Direct properly tears down the background poller rather than treating it as
// an in-place dynamic routing update (crbug.com/551857769).
TEST_F(ConfiguredProxyResolutionServiceTest,
       UpdateConfigAfterFailedAutodetectResetsPollerOnDirectUpdate) {
  auto [service, config_service] = CreateServiceWithFailedAutodetect();

  // Now, system proxy config changes to Direct (non-automatic).
  config_service->SetConfig(ProxyConfigWithAnnotation::CreateDirect());

  // The poller must be reset because the new effective config has no automatic
  // settings.
  EXPECT_FALSE(service->has_script_poller_for_testing());
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       DynamicRoutingOnlyUpdatePreservesResolvedFallbackConfig) {
  auto [service, config_service] = CreateServiceWithFailedAutodetect();

  // Dynamic routing update arrives with the same underlying AutoDetect config.
  config_service->SetDynamicRoutingConfig(
      /*is_update_in_progress=*/false,
      {CreateDynamicRoutingRule("www.google.com", "pvd_proxy:443",
                                ProxyServer::SCHEME_HTTPS)});

  // Poller is preserved and dynamic routing rule is applied.
  EXPECT_TRUE(service->has_script_poller_for_testing());
  EXPECT_EQ(
      "[https://pvd_proxy:443]",
      ResolveProxySynchronously(service.get(), GURL("http://www.google.com"))
          .proxy_chain()
          .ToDebugString());
  EXPECT_TRUE(
      ResolveProxySynchronously(service.get(), GURL("http://www.yahoo.com"))
          .is_direct());
}

class ConfiguredProxyResolutionSystemServiceTest
    : public ConfiguredProxyResolutionServiceTest {
 protected:
  void CreateService(ProxyConfig config, bool use_system_proxy_service = true) {
    mock_host_resolver_ = std::make_unique<MockHostResolver>();
    auto source = std::make_unique<MockProxyConfigService>(config);
    config_service_ = source.get();
    std::unique_ptr<MockSystemProxyResolutionService> native;
    if (use_system_proxy_service) {
      native = std::make_unique<MockSystemProxyResolutionService>();
    }
    native_ = native.get();
    auto factory = std::make_unique<MockAsyncProxyResolverFactory>(true);
    factory_ = factory.get();
    service_ = std::make_unique<ConfiguredProxyResolutionService>(
        std::move(source), std::move(factory), mock_host_resolver_.get(),
        nullptr, /*quick_check_enabled=*/true,
        /*enable_pac_runtime_backoff=*/false, std::move(native));
    auto fetcher = std::make_unique<MockPacFileFetcher>();
    fetcher_ = fetcher.get();
    service_->SetPacFileFetchers(
        std::move(fetcher), std::make_unique<DoNothingDhcpPacFileFetcher>());
  }

  static ProxyConfig SystemConfig() {
    auto config = ProxyConfig::CreateDirect();
    config.set_from_system(true);
    return config;
  }

  int Resolve(ProxyInfo* info,
              TestCompletionCallback* callback,
              std::unique_ptr<ProxyResolutionRequest>* request,
              const GURL& url = GURL(kMatchingUrl),
              const NetLogWithSource& net_log = NetLogWithSource()) {
    return service_->ResolveProxy(
        url, "GET", NetworkAnonymizationKey(), handles::kInvalidNetworkHandle,
        info, callback->callback(), request, net_log, DEFAULT_PRIORITY);
  }

  void CompleteNative(const std::string& proxies = "PROXY native:80",
                      int result = OK) {
    ASSERT_EQ(1u, native_->resolver.pending_jobs().size());
    auto* job = native_->resolver.pending_jobs()[0].get();
    if (result == OK) {
      job->results()->UsePacString(proxies);
    }
    job->CompleteNow(result);
  }

  void ResetService() {
    config_service_ = nullptr;
    native_ = nullptr;
    factory_ = nullptr;
    fetcher_ = nullptr;
    service_.reset();
  }

  void TearDown() override {
    ResetService();
    ConfiguredProxyResolutionServiceTest::TearDown();
  }

  MockAsyncProxyResolver pac_resolver_;
  std::unique_ptr<ConfiguredProxyResolutionService> service_;
  raw_ptr<MockProxyConfigService> config_service_ = nullptr;
  raw_ptr<MockSystemProxyResolutionService> native_ = nullptr;
  raw_ptr<MockAsyncProxyResolverFactory> factory_ = nullptr;
  raw_ptr<MockPacFileFetcher> fetcher_ = nullptr;
};

TEST_F(ConfiguredProxyResolutionSystemServiceTest,
       SystemBaselinesSkipPacInitialization) {
  auto manual = ProxyConfig::CreateDirect();
  manual.proxy_rules().ParseFromString("snapshot:80");
  for (auto config :
       {ProxyConfig::CreateDirect(), manual, ProxyConfig::CreateAutoDetect(),
        ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy.pac"))}) {
    SCOPED_TRACE(config.ToValue());
    config.set_from_system(true);
    CreateService(config);
    ProxyInfo info;
    TestCompletionCallback callback;
    std::unique_ptr<ProxyResolutionRequest> request;
    ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback, &request));
    EXPECT_EQ(1, native_->resolve_count);
    EXPECT_FALSE(fetcher_->has_pending_request());
    EXPECT_TRUE(factory_->pending_requests().empty());
    CompleteNative();
    EXPECT_EQ(OK, callback.WaitForResult());
    EXPECT_EQ("PROXY native:80", info.ToPacString());
    request.reset();
    ResetService();
  }
}

TEST_F(ConfiguredProxyResolutionSystemServiceTest, SystemImplicitBypassRules) {
  struct TestCase {
    const char* name;
    ProxyConfig config;
    bool expect_native_resolution;
    bool expect_bypassed_proxy;
  };
  std::vector<TestCase> test_cases;

  auto pac =
      ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy.pac"));
  pac.set_from_system(true);
  pac.proxy_rules().bypass_rules.ParseFromString("<-loopback>");
  test_cases.push_back({"PAC with <-loopback>", pac,
                        /*expect_native_resolution=*/false,
                        /*expect_bypassed_proxy=*/true});

  auto manual = SystemConfig();
  manual.proxy_rules().ParseFromString("manual:80");
  test_cases.push_back({"manual proxy", manual,
                        /*expect_native_resolution=*/false,
                        /*expect_bypassed_proxy=*/true});

  test_cases.push_back({"DIRECT", SystemConfig(),
                        /*expect_native_resolution=*/false,
                        /*expect_bypassed_proxy=*/false});

  manual.proxy_rules().bypass_rules.ParseFromString("<-loopback>");
  test_cases.push_back({"manual proxy with <-loopback>", manual,
                        /*expect_native_resolution=*/true,
                        /*expect_bypassed_proxy=*/false});

  for (const char* url : {"http://sub.localhost/", "http://127.0.0.2/"}) {
    for (const auto& test_case : test_cases) {
      SCOPED_TRACE(test_case.name);
      SCOPED_TRACE(url);
      CreateService(test_case.config);

      ProxyInfo info;
      TestCompletionCallback callback;
      std::unique_ptr<ProxyResolutionRequest> request;
      const int rv = Resolve(&info, &callback, &request, GURL(url));
      if (test_case.expect_native_resolution) {
        ASSERT_EQ(ERR_IO_PENDING, rv);
        EXPECT_FALSE(info.did_bypass_proxy());
        EXPECT_EQ(1, native_->resolve_count);
        CompleteNative();
        EXPECT_EQ(OK, callback.WaitForResult());
        EXPECT_EQ("PROXY native:80", info.ToPacString());
      } else {
        ASSERT_EQ(OK, rv);
        EXPECT_TRUE(info.is_direct());
        EXPECT_EQ(test_case.expect_bypassed_proxy, info.did_bypass_proxy());
        EXPECT_EQ(0, native_->resolve_count);
        EXPECT_TRUE(native_->resolver.pending_jobs().empty());
        EXPECT_FALSE(callback.have_result());
      }

      request.reset();
      ResetService();
    }
  }
}

TEST_F(ConfiguredProxyResolutionSystemServiceTest,
       SystemProxyResolutionNetLogSourceLinks) {
  CreateService(SystemConfig());
  RecordingNetLogObserver net_log_observer;
  const NetLogWithSource request_net_log =
      NetLogWithSource::Make(NetLogSourceType::URL_REQUEST);

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback, &request,
                                    GURL(kMatchingUrl), request_net_log));
  ASSERT_EQ(1, native_->resolve_count);
  EXPECT_EQ(NetLogSourceType::SYSTEM_PROXY_RESOLUTION,
            native_->last_net_log_source.type);

  CompleteNative();
  EXPECT_EQ(OK, callback.WaitForResult());

  const auto request_entries =
      net_log_observer.GetEntriesForSource(request_net_log.source());
  ASSERT_EQ(1u, net_log_observer
                    .GetEntriesForSourceWithType(
                        request_net_log.source(),
                        NetLogEventType::PROXY_RESOLUTION_SERVICE,
                        NetLogEventPhase::BEGIN)
                    .size());
  ASSERT_EQ(1u, net_log_observer
                    .GetEntriesForSourceWithType(
                        request_net_log.source(),
                        NetLogEventType::PROXY_RESOLUTION_SERVICE,
                        NetLogEventPhase::END)
                    .size());
  ASSERT_EQ(1u, net_log_observer
                    .GetEntriesForSourceWithType(
                        request_net_log.source(),
                        NetLogEventType::SYSTEM_PROXY_RESOLUTION,
                        NetLogEventPhase::NONE)
                    .size());
  EXPECT_TRUE(LogContainsBeginEvent(request_entries, 0,
                                    NetLogEventType::PROXY_RESOLUTION_SERVICE));
  EXPECT_TRUE(LogContainsEndEvent(request_entries, -1,
                                  NetLogEventType::PROXY_RESOLUTION_SERVICE));

  const auto request_source_events =
      net_log_observer.GetEntriesForSourceWithType(
          request_net_log.source(), NetLogEventType::SYSTEM_PROXY_RESOLUTION,
          NetLogEventPhase::NONE);
  const base::DictValue* child_source =
      request_source_events[0].params.FindDict("source_dependency");
  ASSERT_TRUE(child_source);
  EXPECT_THAT(
      child_source->FindInt("type"),
      testing::Optional(static_cast<int>(native_->last_net_log_source.type)));
  EXPECT_THAT(
      child_source->FindInt("id"),
      testing::Optional(static_cast<int>(native_->last_net_log_source.id)));

  const auto native_source_events =
      net_log_observer.GetEntriesForSourceWithType(
          native_->last_net_log_source,
          NetLogEventType::SYSTEM_PROXY_RESOLUTION, NetLogEventPhase::NONE);
  ASSERT_EQ(1u, native_source_events.size());
  const base::DictValue* request_source =
      native_source_events[0].params.FindDict("source_dependency");
  ASSERT_TRUE(request_source);
  EXPECT_THAT(
      request_source->FindInt("type"),
      testing::Optional(static_cast<int>(request_net_log.source().type)));
  EXPECT_THAT(request_source->FindInt("id"),
              testing::Optional(static_cast<int>(request_net_log.source().id)));
}

TEST_F(ConfiguredProxyResolutionSystemServiceTest,
       BaselineProxyResolverNetLogValues) {
  CreateService(SystemConfig());
  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback, &request));
  CompleteNative();
  EXPECT_EQ(OK, callback.WaitForResult());
  request.reset();

  auto net_log_values = service_->GetProxyNetLogValues();
  ASSERT_TRUE(net_log_values.FindString("baseline_proxy_resolver"));
  EXPECT_EQ("system", *net_log_values.FindString("baseline_proxy_resolver"));

  config_service_->SetConfig(ProxyConfigWithAnnotation(
      ProxyConfig::CreateDirect(), TRAFFIC_ANNOTATION_FOR_TESTS));
  net_log_values = service_->GetProxyNetLogValues();
  ASSERT_TRUE(net_log_values.FindString("baseline_proxy_resolver"));
  EXPECT_EQ("configured",
            *net_log_values.FindString("baseline_proxy_resolver"));

  ResetService();
  CreateService(SystemConfig(), /*use_system_proxy_service=*/false);
  net_log_values = service_->GetProxyNetLogValues();
  EXPECT_FALSE(net_log_values.FindString("baseline_proxy_resolver"));
}

TEST_F(ConfiguredProxyResolutionSystemServiceTest,
       NativePacScriptFailureDoesNotArmRuntimeBackoff) {
  CreateService(SystemConfig());
  service_->set_enable_pac_runtime_backoff_for_testing(true);

  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback, &request));
  CompleteNative({}, ERR_PAC_SCRIPT_FAILED);
  EXPECT_EQ(ERR_PAC_SCRIPT_FAILED, callback.WaitForResult());

  request.reset();
  TestCompletionCallback callback2;
  ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback2, &request));
  EXPECT_EQ(2, native_->resolve_count);
  ASSERT_EQ(1u, native_->resolver.pending_jobs().size());
}

TEST_F(ConfiguredProxyResolutionSystemServiceTest, SystemRequestTeardown) {
  enum class RequestState {
    kNativeResolution,
    kPvdUpdate,
    kOverrideDns,
    kBrowserPac,
  };
  for (RequestState state :
       {RequestState::kNativeResolution, RequestState::kPvdUpdate,
        RequestState::kOverrideDns, RequestState::kBrowserPac}) {
    SCOPED_TRACE(static_cast<int>(state));
    auto config = SystemConfig();
    if (state == RequestState::kOverrideDns) {
      config.set_proxy_override_rules({CreateOverrideRule(
          kMatchingRule, CreateProxyList("PROXY override:80"), kDnsHost1)});
    }
    CreateService(config);
    mock_host_resolver_->set_ondemand_mode(true);

    ProxyInfo info;
    TestCompletionCallback callback;
    std::unique_ptr<ProxyResolutionRequest> request;
    ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback, &request));
    if (state == RequestState::kOverrideDns) {
      EXPECT_EQ(0, native_->resolve_count);
      ASSERT_TRUE(mock_host_resolver_->has_pending_requests());
    } else {
      ASSERT_EQ(1u, native_->resolver.pending_jobs().size());
    }

    if (state == RequestState::kPvdUpdate) {
      config_service_->SetDynamicRoutingConfig(/*is_update_in_progress=*/true);
      EXPECT_TRUE(native_->resolver.pending_jobs().empty());
      EXPECT_EQ(1u, native_->resolver.cancelled_jobs().size());
    } else if (state == RequestState::kBrowserPac) {
      config_service_->SetPacUrlConfig("http://foopy/proxy.pac");
      EXPECT_TRUE(native_->resolver.pending_jobs().empty());
      EXPECT_EQ(1u, native_->resolver.cancelled_jobs().size());
      ASSERT_TRUE(fetcher_->has_pending_request());
    }
    EXPECT_FALSE(callback.have_result());

    ResetService();
    EXPECT_EQ(state == RequestState::kBrowserPac
                  ? ERR_MANDATORY_PROXY_CONFIGURATION_FAILED
                  : ERR_ABORTED,
              callback.WaitForResult());
  }
}

TEST_F(ConfiguredProxyResolutionSystemServiceTest,
       BrowserBaselinesUseConfiguredRulesAndPac) {
  CreateService(SystemConfig());
  auto manual = ProxyConfig::CreateDirect();
  manual.proxy_rules().ParseFromString("browser:80");
  for (const auto& config : {ProxyConfig::CreateDirect(), manual}) {
    config_service_->SetConfig(
        ProxyConfigWithAnnotation(config, TRAFFIC_ANNOTATION_FOR_TESTS));
    auto info = ResolveProxySynchronously(service_.get(), GURL(kMatchingUrl));
    EXPECT_EQ(config.proxy_rules().empty() ? "DIRECT" : "PROXY browser:80",
              info.ToPacString());
    EXPECT_EQ(0, native_->resolve_count);
  }

  config_service_->SetPacUrlConfig("http://foopy/proxy.pac");
  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback, &request));
  ASSERT_TRUE(fetcher_->has_pending_request());
  fetcher_->NotifyFetchCompletion(OK, kValidPacScript1);
  ASSERT_EQ(1u, factory_->pending_requests().size());
  factory_->pending_requests()[0]->CompleteNowWithForwarder(OK, &pac_resolver_);
  ASSERT_EQ(1u, pac_resolver_.pending_jobs().size());
  EXPECT_EQ(0, native_->resolve_count);
  pac_resolver_.pending_jobs()[0]->results()->UsePacString("PROXY pac:80");
  pac_resolver_.pending_jobs()[0]->CompleteNow(OK);
  EXPECT_EQ(OK, callback.WaitForResult());
  EXPECT_EQ("PROXY pac:80", info.ToPacString());
}

TEST_F(ConfiguredProxyResolutionSystemServiceTest, OverrideAndPvdPrecedence) {
  auto config = SystemConfig();
  config.set_proxy_override_rules({CreateOverrideRule(
      kMatchingRule, CreateProxyList("PROXY override:80"))});
  ProxyConfig::DynamicRoutingConfig routing;
  routing.routing_rules = {CreateDynamicRoutingRule(kMatchingRule, "pvd:80")};
  config.set_dynamic_routing_config(routing);
  CreateService(config);
  EXPECT_EQ("PROXY override:80",
            ResolveProxySynchronously(service_.get(), GURL(kMatchingUrl))
                .ToPacString());
  EXPECT_EQ(0, native_->resolve_count);
  config.set_proxy_override_rules({});
  config_service_->SetConfig(
      ProxyConfigWithAnnotation(config, TRAFFIC_ANNOTATION_FOR_TESTS));
  EXPECT_EQ("PROXY pvd:80",
            ResolveProxySynchronously(service_.get(), GURL(kMatchingUrl))
                .ToPacString());
  EXPECT_EQ(0, native_->resolve_count);

  config.set_proxy_override_rules({CreateOverrideRule(
      kNonMatchingRule, CreateProxyList("PROXY unmatched:80"))});
  routing.routing_rules = {
      CreateDynamicRoutingRule(kNonMatchingRule, "unmatched-pvd:80")};
  config.set_dynamic_routing_config(routing);
  config_service_->SetConfig(
      ProxyConfigWithAnnotation(config, TRAFFIC_ANNOTATION_FOR_TESTS));
  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback, &request));
  CompleteNative();
  EXPECT_EQ(OK, callback.WaitForResult());
  EXPECT_EQ("PROXY native:80", info.ToPacString());
}

TEST_F(ConfiguredProxyResolutionSystemServiceTest, AsyncDnsOverridePrecedence) {
  for (bool dns_matches : {true, false}) {
    SCOPED_TRACE(dns_matches);
    auto config = SystemConfig();
    config.set_proxy_override_rules({CreateOverrideRule(
        kMatchingRule, CreateProxyList("PROXY override:80"), kDnsHost1)});
    CreateService(config);
    mock_host_resolver_->set_ondemand_mode(true);
    if (dns_matches) {
      AddDnsEntry(GURL(kDnsHost1), "1.2.3.4");
    } else {
      AddDnsEntry(GURL(kDnsHost1), ERR_NAME_NOT_RESOLVED);
    }
    ProxyInfo info;
    TestCompletionCallback callback;
    std::unique_ptr<ProxyResolutionRequest> request;
    ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback, &request));
    EXPECT_EQ(0, native_->resolve_count);
    ASSERT_TRUE(mock_host_resolver_->has_pending_requests());
    mock_host_resolver_->ResolveAllPending();
    base::RunLoop().RunUntilIdle();
    if (!dns_matches) {
      EXPECT_EQ(1, native_->resolve_count);
      CompleteNative();
    }
    EXPECT_EQ(OK, callback.WaitForResult());
    EXPECT_EQ(dns_matches ? "PROXY override:80" : "PROXY native:80",
              info.ToPacString());
    request.reset();
    ResetService();
  }
}

TEST_F(ConfiguredProxyResolutionSystemServiceTest,
       PvdUpdateCancelsNativeJobInPlace) {
  CreateService(SystemConfig());
  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback, &request));
  config_service_->SetDynamicRoutingConfig(/*is_update_in_progress=*/true);
  EXPECT_TRUE(native_->resolver.pending_jobs().empty());
  EXPECT_EQ(1u, native_->resolver.cancelled_jobs().size());
  EXPECT_FALSE(callback.have_result());
  config_service_->SetDynamicRoutingConfig(
      /*is_update_in_progress=*/false,
      {CreateDynamicRoutingRule(kMatchingRule, "pvd:80")});
  EXPECT_EQ(OK, callback.WaitForResult());
  EXPECT_EQ("PROXY pvd:80", info.ToPacString());
  EXPECT_EQ(1, native_->resolve_count);
  EXPECT_FALSE(fetcher_->has_pending_request());
  EXPECT_TRUE(factory_->pending_requests().empty());

  request.reset();
  config_service_->SetDynamicRoutingConfig(
      /*is_update_in_progress=*/false,
      {CreateDynamicRoutingRule(kNonMatchingRule, "other-pvd:80")});
  TestCompletionCallback callback2;
  ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback2, &request));
  CompleteNative();
  EXPECT_EQ(OK, callback2.WaitForResult());
  EXPECT_EQ("PROXY native:80", info.ToPacString());
}

TEST_F(ConfiguredProxyResolutionSystemServiceTest, InFlightBackendTransitions) {
  CreateService(SystemConfig());
  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback, &request));
  config_service_->SetPacUrlConfig("http://foopy/proxy.pac");
  EXPECT_TRUE(native_->resolver.pending_jobs().empty());
  EXPECT_EQ(1u, native_->resolver.cancelled_jobs().size());
  ASSERT_TRUE(fetcher_->has_pending_request());
  fetcher_->NotifyFetchCompletion(OK, kValidPacScript1);
  ASSERT_EQ(1u, factory_->pending_requests().size());
  factory_->pending_requests()[0]->CompleteNowWithForwarder(OK, &pac_resolver_);
  ASSERT_EQ(1u, pac_resolver_.pending_jobs().size());
  pac_resolver_.pending_jobs()[0]->results()->UsePacString("PROXY pac:80");
  pac_resolver_.pending_jobs()[0]->CompleteNow(OK);
  EXPECT_EQ(OK, callback.WaitForResult());
  EXPECT_EQ("PROXY pac:80", info.ToPacString());

  request.reset();
  TestCompletionCallback callback2;
  ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback2, &request));
  ASSERT_EQ(1u, pac_resolver_.pending_jobs().size());
  config_service_->SetConfig(
      ProxyConfigWithAnnotation(SystemConfig(), TRAFFIC_ANNOTATION_FOR_TESTS));
  ASSERT_EQ(1u, native_->resolver.pending_jobs().size());
  EXPECT_TRUE(pac_resolver_.pending_jobs().empty());
  EXPECT_EQ(1u, pac_resolver_.cancelled_jobs().size());
  EXPECT_EQ(1u, native_->resolver.cancelled_jobs().size());
  EXPECT_EQ(2, native_->resolve_count);
  CompleteNative();
  EXPECT_EQ(OK, callback2.WaitForResult());
  EXPECT_EQ("PROXY native:80", info.ToPacString());

  request.reset();
  config_service_->SetPacUrlConfig("http://foopy/another.pac");
  TestCompletionCallback callback3;
  ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback3, &request));
  ASSERT_TRUE(fetcher_->has_pending_request());
  config_service_->SetConfig(
      ProxyConfigWithAnnotation(SystemConfig(), TRAFFIC_ANNOTATION_FOR_TESTS));
  EXPECT_FALSE(fetcher_->has_pending_request());
  EXPECT_TRUE(factory_->pending_requests().empty());
  CompleteNative();
  EXPECT_EQ(OK, callback3.WaitForResult());
  EXPECT_EQ("PROXY native:80", info.ToPacString());
}

TEST_F(ConfiguredProxyResolutionSystemServiceTest, DelegateAndBadProxyCache) {
  TestResolveProxyDelegate delegate;
  CreateService(SystemConfig());
  service_->SetProxyDelegate(&delegate);
  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback, &request));
  CompleteNative("PROXY bad:80; PROXY good:80");
  EXPECT_EQ(OK, callback.WaitForResult());
  EXPECT_EQ(1, delegate.num_resolve_proxy_called());
  EXPECT_EQ("GET", delegate.method());
  ASSERT_TRUE(info.Fallback(ERR_PROXY_CONNECTION_FAILED, NetLogWithSource()));
  service_->ReportSuccess(info);
  ASSERT_EQ(1u, service_->proxy_retry_info().size());
  EXPECT_TRUE(native_->proxy_retry_info().empty());

  request.reset();
  TestCompletionCallback callback2;
  ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback2, &request));
  CompleteNative("PROXY bad:80; PROXY good:80");
  EXPECT_EQ(OK, callback2.WaitForResult());
  EXPECT_EQ(2, delegate.num_resolve_proxy_called());
  EXPECT_EQ(1u, delegate.proxy_retry_info().size());
  EXPECT_EQ("PROXY good:80;PROXY bad:80", info.ToPacString());
  service_->SetProxyDelegate(nullptr);
}

TEST_F(ConfiguredProxyResolutionSystemServiceTest,
       NativeErrorsCancellationAndShutdownForwarding) {
  CreateService(SystemConfig());
  ProxyInfo info;
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &callback, &request));
  CompleteNative({}, ERR_PAC_SCRIPT_FAILED);
  EXPECT_EQ(ERR_PAC_SCRIPT_FAILED, callback.WaitForResult());

  request.reset();
  TestCompletionCallback cancelled;
  ASSERT_EQ(ERR_IO_PENDING, Resolve(&info, &cancelled, &request));
  request.reset();
  EXPECT_TRUE(native_->resolver.pending_jobs().empty());
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(cancelled.have_result());

  service_->OnShutdown();
  EXPECT_EQ(1, native_->shutdown_count);
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       DynamicRoutingPauseMetrics_RequestCountingAndStationaryUpdates) {
  base::HistogramTester histogram_tester;
  mock_host_resolver_ = std::make_unique<MockCachingHostResolver>();
  mock_host_resolver_->set_ondemand_mode(true);

  ProxyConfig initial_config = ProxyConfig::CreateDirect();
  initial_config.set_proxy_override_rules({
      CreateOverrideRule(
          "http://matched.test", CreateProxyList(kProxy1), kDnsHost1,
          ProxyOverrideRule::DnsProbeCondition::Result::kResolved),
      CreateOverrideRule(
          "http://missed.test", CreateProxyList(kProxy1), kDnsHost2,
          ProxyOverrideRule::DnsProbeCondition::Result::kResolved),
  });
  auto config_service_owned =
      std::make_unique<MockProxyConfigService>(initial_config);
  auto* config_service = config_service_owned.get();
  auto service = ConfiguredProxyResolutionService::CreateWithoutProxyResolver(
      std::move(config_service_owned), mock_host_resolver_.get(),
      /*net_log=*/nullptr);

  EXPECT_TRUE(
      ResolveProxySynchronously(service.get(), GURL("http://www.example.com"))
          .is_direct());

  // Updating rules without pausing must not emit pause metrics.
  const auto pvd_rule = CreateDynamicRoutingRule(
      "www.google.com", "pvd_proxy:443", ProxyServer::SCHEME_HTTPS);
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/false,
                                          {pvd_rule});
  ExpectDynamicRoutingPauseSample(histogram_tester, 0);

  // Episode 1: idle pause with 0 requests.
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/true);
  FastForwardBy(base::Milliseconds(120));
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/false);
  ExpectDynamicRoutingPauseSample(histogram_tester, 1, base::Milliseconds(120),
                                  0);

  // Episode 2: `matched` resolves via override rule mid-pause (not counted);
  // `missed`, `req1`, and cancelled `req2` stall on dynamic routing (3 total).
  auto matched = StartAsyncResolve(service.get(), "http://matched.test");
  auto missed = StartAsyncResolve(service.get(), "http://missed.test");
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/true);
  auto req1 = StartAsyncResolve(service.get(), "http://www.google.com/1");
  auto req2 = StartAsyncResolve(service.get(), "http://www.google.com/2");
  FastForwardBy(base::Milliseconds(100));
  req2->request.reset();

  AddDnsEntry(GURL(kDnsHost1), "1.2.3.4");
  AddDnsEntry(GURL(kDnsHost2), ERR_NAME_NOT_RESOLVED);
  mock_host_resolver_->ResolveAllPending();
  EXPECT_THAT(matched->callback.WaitForResult(), IsOk());
  EXPECT_FALSE(missed->callback.have_result());

  // In-progress config updates (new rules, manual proxy, sync PAC init) keep
  // the pause active without splitting Episode 2 or recounting requests.
  config_service->SetDynamicRoutingConfig(
      /*is_update_in_progress=*/true,
      {CreateDynamicRoutingRule("www.other.com", "other_proxy:443",
                                ProxyServer::SCHEME_HTTPS)});
  ProxyConfig manual_config;
  manual_config.proxy_rules().ParseFromString("http=manual_proxy:8080");
  config_service->SetConfigWithDynamicRouting(manual_config,
                                              /*is_update_in_progress=*/true);
  config_service->SetConfigWithDynamicRouting(
      ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy.pac")),
      /*is_update_in_progress=*/true);
  ExpectDynamicRoutingPauseSample(histogram_tester, 1, base::Milliseconds(120),
                                  0);

  FastForwardBy(base::Milliseconds(150));
  config_service->SetDynamicRoutingConfig(
      /*is_update_in_progress=*/false,
      {pvd_rule, CreateDynamicRoutingRule("missed.test", "pvd_proxy:443",
                                          ProxyServer::SCHEME_HTTPS)});
  EXPECT_THAT(missed->callback.WaitForResult(), IsOk());
  EXPECT_THAT(req1->callback.WaitForResult(), IsOk());
  EXPECT_FALSE(req2->callback.have_result());
  ExpectDynamicRoutingPauseSample(histogram_tester, 2, base::Milliseconds(250),
                                  3);
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       DynamicRoutingPauseMetrics_PacTransitionsCallbackRepauseAndTeardown) {
  base::HistogramTester histogram_tester;
  const auto rule = CreateDynamicRoutingRule("www.google.com", "pvd_proxy:443",
                                             ProxyServer::SCHEME_HTTPS);
  auto [resolver, service, config_service, factory] =
      CreateServiceWithPacResolver();

  // Dynamic routing updates that finish while PAC init is still in flight never
  // stall solely on dynamic routing (0 episodes).
  auto req0 = StartAsyncResolve(service.get(), "http://www.google.com/0");
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/true);
  FastForwardBy(base::Milliseconds(100));
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/false,
                                          {rule});
  CompletePendingPacInit(factory, resolver.get());
  EXPECT_THAT(req0->callback.WaitForResult(), IsOk());
  ExpectDynamicRoutingPauseSample(histogram_tester, 0);

  // Episode 1: 300ms PAC init is excluded; pause timer starts only once PAC
  // becomes ready (90ms, 1 request).
  config_service->SetPacUrlConfig("http://foopy/proxy2.pac");
  auto req1 = StartAsyncResolve(service.get(), "http://www.google.com/1");
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/true);
  FastForwardBy(base::Milliseconds(300));
  CompletePendingPacInit(factory, resolver.get());
  FastForwardBy(base::Milliseconds(90));
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/false,
                                          {rule});
  EXPECT_THAT(req1->callback.WaitForResult(), IsOk());
  ExpectDynamicRoutingPauseSample(histogram_tester, 1, base::Milliseconds(90),
                                  1);

  // Episode 2: switching PAC URL ends the active pause (40ms, 2 requests) once
  // async PAC init takes over.
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/true,
                                          {rule});
  int callbacks_run = 0;
  auto on_complete = [&](int result) {
    if (++callbacks_run == 1) {
      EXPECT_THAT(result, IsOk());
      config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/true,
                                              {rule});
    }
  };
  auto req_a = StartAsyncResolve(service.get(), "http://www.google.com/a",
                                 base::BindLambdaForTesting(on_complete));
  auto req_b = StartAsyncResolve(service.get(), "http://www.google.com/b",
                                 base::BindLambdaForTesting(on_complete));

  FastForwardBy(base::Milliseconds(40));
  config_service->SetConfigWithDynamicRouting(
      ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy3.pac")),
      /*is_update_in_progress=*/false, {rule});
  ExpectDynamicRoutingPauseSample(histogram_tester, 2, base::Milliseconds(40),
                                  2);

  // Episode 3: first resumed callback re-pauses synchronously on PAC
  // completion; service teardown records the remaining request (75ms, 1).
  FastForwardBy(base::Milliseconds(200));
  CompletePendingPacInit(factory, resolver.get());
  EXPECT_EQ(1, callbacks_run);

  FastForwardBy(base::Milliseconds(75));
  config_service = nullptr;
  factory = nullptr;
  service.reset();
  ExpectDynamicRoutingPauseSample(histogram_tester, 3, base::Milliseconds(75),
                                  1, /*request_bucket_count=*/2);
}

// Verifies `GetLoadState()` does not crash across all request lifecycle states
// (including `kResolvingOverrideRulesDns`, where `resolve_job_` is null) and
// delegates to `resolve_job_->GetLoadState()` only in `kResolvingProxy`.
TEST_F(ConfiguredProxyResolutionServiceTest,
       GetLoadStateAcrossRequestLifecycleStates) {
  mock_host_resolver_ = std::make_unique<MockCachingHostResolver>();
  mock_host_resolver_->set_ondemand_mode(true);
  AddDnsEntry(GURL(kDnsHost1), ERR_NAME_NOT_RESOLVED);

  ProxyConfig config =
      ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy.pac"));
  config.set_proxy_override_rules({CreateOverrideRule(
      "http://matched.test", CreateProxyList(kProxy1), kDnsHost1,
      ProxyOverrideRule::DnsProbeCondition::Result::kResolved)});
  ProxyConfig::DynamicRoutingConfig dynamic_config;
  dynamic_config.is_update_in_progress = true;
  config.set_dynamic_routing_config(std::move(dynamic_config));

  auto [resolver, service, config_service, factory] =
      CreateServiceWithPacResolver(
          config, std::make_unique<CustomLoadStateProxyResolver>(
                      LOAD_STATE_RESOLVING_HOST_IN_PAC_FILE));

  // State: kWaitingForPacInit (takes precedence while dynamic routing is also
  // updating; while PAC init is pending, `GetLoadState()` returns early via
  // `service_->GetLoadStateIfAvailable()`).
  auto pending = StartAsyncResolve(service.get(), "http://matched.test");
  ASSERT_TRUE(pending->request);
  EXPECT_EQ(LOAD_STATE_RESOLVING_PROXY_FOR_URL,
            pending->request->GetLoadState());

  // State: kWaitingForDynamicRouting.
  CompletePendingPacInit(factory, resolver.get());
  EXPECT_FALSE(pending->callback.have_result());
  EXPECT_EQ(LOAD_STATE_RESOLVING_PROXY_FOR_URL,
            pending->request->GetLoadState());

  // State: kResolvingOverrideRulesDns (`resolve_job_` is null).
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/false);
  EXPECT_FALSE(pending->callback.have_result());
  EXPECT_EQ(LOAD_STATE_RESOLVING_PROXY_FOR_URL,
            pending->request->GetLoadState());

  // State: kResolvingProxy — DNS probe misses so execution falls through to the
  // async PAC resolver, and `GetLoadState()` delegates to `resolve_job_`.
  ASSERT_TRUE(mock_host_resolver_->has_pending_requests());
  mock_host_resolver_->ResolveOnlyRequestNow();
  ASSERT_EQ(1u, resolver->pending_jobs().size());
  EXPECT_EQ(LOAD_STATE_RESOLVING_HOST_IN_PAC_FILE,
            pending->request->GetLoadState());

  // State: kCompleted.
  resolver->pending_jobs()[0]->results()->UseNamedProxy("pac_proxy:8080");
  resolver->pending_jobs()[0]->CompleteNow(OK);
  EXPECT_THAT(pending->callback.WaitForResult(), IsOk());
  EXPECT_EQ("PROXY pac_proxy:8080", pending->info.ToPacString());
  EXPECT_EQ(LOAD_STATE_RESOLVING_PROXY_FOR_URL,
            pending->request->GetLoadState());
}

namespace {

ProxyConfig MakePacConfigWithOverlays(
    bool pac_mandatory,
    const ProxyConfig::ProxyOverrideRule& override_rule,
    const ProxyConfig::DynamicRoutingRule& pvd_rule) {
  ProxyConfig config =
      ProxyConfig::CreateFromCustomPacURL(GURL("http://foopy/proxy.pac"));
  config.set_pac_mandatory(pac_mandatory);
  config.proxy_rules().ParseFromString("http=manual_proxy:8080");
  config.set_proxy_override_rules({override_rule});
  ProxyConfig::DynamicRoutingConfig dynamic_config;
  dynamic_config.routing_rules = {pvd_rule};
  config.set_dynamic_routing_config(std::move(dynamic_config));
  return config;
}

int ResolveProxySynchronously(ConfiguredProxyResolutionService* service,
                              const std::string& url,
                              ProxyInfo* info) {
  TestCompletionCallback callback;
  std::unique_ptr<ProxyResolutionRequest> request;
  return service->ResolveProxy(
      GURL(url), std::string(), NetworkAnonymizationKey(),
      handles::kInvalidNetworkHandle, info, callback.callback(), &request,
      NetLogWithSource(), DEFAULT_PRIORITY);
}

void ExpectEffectiveConfigOverlays(
    const ConfiguredProxyResolutionService& service,
    const ProxyConfig::ProxyOverrideRule& expected_override,
    const ProxyConfig::DynamicRoutingRule& expected_pvd_rule) {
  ASSERT_TRUE(service.config().has_value());
  EXPECT_THAT(service.config()->value().dynamic_routing_config().routing_rules,
              ElementsAre(expected_pvd_rule));
  EXPECT_THAT(service.config()->value().proxy_override_rules(),
              ElementsAre(expected_override));
}

}  // namespace

TEST_F(ConfiguredProxyResolutionServiceTest,
       DynamicRoutingUpdateDuringPacInitPreservedOnPacSuccess) {
  mock_host_resolver_ = std::make_unique<MockCachingHostResolver>();
  const ProxyList override_proxy = CreateProxyList(kProxy1);
  const auto override_rule =
      CreateOverrideRule("http://override.test", override_proxy);
  const auto stale_pvd_rule = CreateDynamicRoutingRule(
      "stale.test", "old_pvd:443", ProxyServer::SCHEME_HTTPS);
  const auto fresh_pvd_rule = CreateDynamicRoutingRule(
      "fresh.test", "new_pvd:443", ProxyServer::SCHEME_HTTPS);

  auto [resolver, service, config_service, factory] =
      CreateServiceWithPacResolver(MakePacConfigWithOverlays(
          /*pac_mandatory=*/false, override_rule, stale_pvd_rule));
  auto pending = StartAsyncResolve(service.get(), "http://fresh.test");
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/false,
                                          {fresh_pvd_rule});
  CompletePendingPacInit(factory, resolver.get());

  EXPECT_THAT(pending->callback.WaitForResult(), IsOk());
  EXPECT_EQ("HTTPS new_pvd:443", pending->info.ToPacString());
  ExpectEffectiveConfigOverlays(*service, override_rule, fresh_pvd_rule);

  ProxyInfo override_info;
  EXPECT_THAT(ResolveProxySynchronously(service.get(), "http://override.test",
                                        &override_info),
              IsOk());
  EXPECT_TRUE(override_info.proxy_list().Equals(override_proxy));

  auto base_req = StartAsyncResolve(service.get(), "http://stale.test");
  ASSERT_EQ(1u, resolver->pending_jobs().size());
  resolver->pending_jobs()[0]->results()->UseNamedProxy("pac_proxy:8080");
  resolver->pending_jobs()[0]->CompleteNow(OK);
  EXPECT_THAT(base_req->callback.WaitForResult(), IsOk());
  EXPECT_EQ("PROXY pac_proxy:8080", base_req->info.ToPacString());
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       DynamicRoutingUpdateDuringPacInitPreservedOnNonMandatoryPacFailure) {
  mock_host_resolver_ = std::make_unique<MockCachingHostResolver>();
  const ProxyList override_proxy = CreateProxyList(kProxy1);
  const auto override_rule =
      CreateOverrideRule("http://override.test", override_proxy);
  const auto stale_pvd_rule = CreateDynamicRoutingRule(
      "stale.test", "old_pvd:443", ProxyServer::SCHEME_HTTPS);
  const auto fresh_pvd_rule = CreateDynamicRoutingRule(
      "fresh.test", "new_pvd:443", ProxyServer::SCHEME_HTTPS);

  auto [resolver, service, config_service, factory] =
      CreateServiceWithPacResolver(MakePacConfigWithOverlays(
          /*pac_mandatory=*/false, override_rule, stale_pvd_rule));
  auto pending = StartAsyncResolve(service.get(), "http://fresh.test");
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/false,
                                          {fresh_pvd_rule});
  ASSERT_EQ(1u, factory->pending_requests().size());
  factory->pending_requests()[0]->CompleteNow(ERR_PAC_SCRIPT_FAILED, nullptr);

  EXPECT_THAT(pending->callback.WaitForResult(), IsOk());
  EXPECT_EQ("HTTPS new_pvd:443", pending->info.ToPacString());
  ExpectEffectiveConfigOverlays(*service, override_rule, fresh_pvd_rule);

  ProxyInfo override_info;
  EXPECT_THAT(ResolveProxySynchronously(service.get(), "http://override.test",
                                        &override_info),
              IsOk());
  EXPECT_TRUE(override_info.proxy_list().Equals(override_proxy));

  ProxyInfo fallback_info;
  EXPECT_THAT(ResolveProxySynchronously(service.get(), "http://stale.test",
                                        &fallback_info),
              IsOk());
  EXPECT_EQ("PROXY manual_proxy:8080", fallback_info.ToPacString());
}

TEST_F(ConfiguredProxyResolutionServiceTest,
       DynamicRoutingUpdateDuringPacInitPreservedOnMandatoryPacFailure) {
  mock_host_resolver_ = std::make_unique<MockCachingHostResolver>();
  const ProxyList override_proxy = CreateProxyList(kProxy1);
  const auto override_rule =
      CreateOverrideRule("http://override.test", override_proxy);
  const auto stale_pvd_rule = CreateDynamicRoutingRule(
      "stale.test", "old_pvd:443", ProxyServer::SCHEME_HTTPS);
  const auto fresh_pvd_rule = CreateDynamicRoutingRule(
      "fresh.test", "new_pvd:443", ProxyServer::SCHEME_HTTPS);

  auto [resolver, service, config_service, factory] =
      CreateServiceWithPacResolver(MakePacConfigWithOverlays(
          /*pac_mandatory=*/true, override_rule, stale_pvd_rule));
  auto pending = StartAsyncResolve(service.get(), "http://fresh.test");
  config_service->SetDynamicRoutingConfig(/*is_update_in_progress=*/false,
                                          {fresh_pvd_rule});
  ASSERT_EQ(1u, factory->pending_requests().size());
  factory->pending_requests()[0]->CompleteNow(ERR_PAC_SCRIPT_FAILED, nullptr);

  EXPECT_THAT(pending->callback.WaitForResult(), IsOk());
  EXPECT_EQ("HTTPS new_pvd:443", pending->info.ToPacString());
  ExpectEffectiveConfigOverlays(*service, override_rule, fresh_pvd_rule);

  ProxyInfo override_info;
  EXPECT_THAT(ResolveProxySynchronously(service.get(), "http://override.test",
                                        &override_info),
              IsOk());
  EXPECT_TRUE(override_info.proxy_list().Equals(override_proxy));

  ProxyInfo unmatched_info;
  EXPECT_THAT(ResolveProxySynchronously(service.get(), "http://stale.test",
                                        &unmatched_info),
              IsError(ERR_MANDATORY_PROXY_CONFIGURATION_FAILED));
}

namespace {

// Readiness states formed by the cross-product of PAC-init and PvD-update
// readiness.
enum class ReadinessState {
  kReady,           // PAC ready, PvD ready (waiting for nothing).
  kWaitingForPac,   // PAC initializing, PvD ready.
  kWaitingForPvd,   // PAC ready, PvD updating.
  kWaitingForBoth,  // PAC initializing, PvD updating.
};

// Event applied to drive a transition out of a starting ReadinessState.
enum class TransitionAction {
  kPvdOnlyUpdateComplete,
  kPvdOnlyUpdateInProgress,
  kPacInitCompletes,
  kSwitchToPac2Ready,
  kSwitchToPac2Updating,
  kSwitchToDirectReady,
  kSwitchToDirectUpdating,
};

// Expected state of the PAC initialization request right after a transition.
enum class PacInitExpectation {
  kNone,       // No PAC init request pending and none cancelled.
  kCancelled,  // Existing in-flight PAC init cancelled and none pending.
  kNew,        // Fresh PAC init started (none was pending before).
  kPreserved,  // Existing in-flight PAC init request pointer unchanged.
  kRestarted,  // Existing PAC init replaced with a new request pointer.
};

constexpr char kPacProxyHostPort[] = "pac_proxy:8080";
constexpr char kPacProxyResult[] = "PROXY pac_proxy:8080";
constexpr char kPvdProxyHostPort[] = "pvd_proxy:443";
constexpr char kPvdProxyResult[] = "HTTPS pvd_proxy:443";
constexpr base::TimeDelta kPreTransitionDelay = base::Milliseconds(50);
constexpr base::TimeDelta kPostTransitionDelay = base::Milliseconds(30);

constexpr WaitEvent kBeginPac{
    NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC,
    NetLogEventPhase::BEGIN};
constexpr WaitEvent kEndPac{
    NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_INIT_PAC,
    NetLogEventPhase::END};
constexpr WaitEvent kBeginPvd{
    NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_DYNAMIC_PROXY_CONFIGS,
    NetLogEventPhase::BEGIN};
constexpr WaitEvent kEndPvd{
    NetLogEventType::PROXY_RESOLUTION_SERVICE_WAITING_FOR_DYNAMIC_PROXY_CONFIGS,
    NetLogEventPhase::END};

struct ReadinessTransitionTestCase {
  const char* name;
  ReadinessState from;
  ReadinessState to;
  TransitionAction action;
  PacInitExpectation pac_init;
  size_t expected_pending_pac_jobs_after_transition = 0;
  bool expected_resolved_on_transition = false;
  std::vector<WaitEvent> expected_wait_events_after_transition;
  std::vector<WaitEvent> expected_wait_events_after_drain;
  std::vector<base::TimeDelta> expected_pause_durations_after_transition;
  std::vector<base::TimeDelta> expected_pause_durations_after_drain;
  std::string_view expected_final_pac_string;
};

class ConfiguredProxyResolutionServiceReadinessTransitionTest
    : public ConfiguredProxyResolutionServiceTest,
      public ::testing::WithParamInterface<ReadinessTransitionTestCase> {
 protected:
  static constexpr char kInitialPacUrl[] = "http://foopy/proxy.pac";
  static constexpr char kUpdatedPacUrl[] = "http://foopy/proxy2.pac";
  static constexpr char kTargetHost[] = "www.google.com";
  static constexpr char kTargetUrl[] = "http://www.google.com/";

  // Creates a service in the `from` readiness state, initializing the PAC
  // resolver via a throwaway probe when `from` starts with PAC already ready.
  PacServiceTestEnvironment SetUpInReadinessState(ReadinessState from) {
    auto env = CreateServiceWithPacResolver(MakeInitialReadinessConfig(from));

    if (from == ReadinessState::kReady ||
        from == ReadinessState::kWaitingForPvd) {
      std::unique_ptr<PendingProxyResolve> probe =
          StartAsyncResolve(env.service.get(), "http://probe.test/");
      CompletePendingPacInit(env.factory, env.resolver.get());
      CompletePendingPacJob(env.resolver.get());
      EXPECT_THAT(probe->callback.WaitForResult(), IsOk());
      EXPECT_TRUE(env.service->IsReady());
      EXPECT_TRUE(env.factory->pending_requests().empty());
      EXPECT_TRUE(env.resolver->pending_jobs().empty());
    }

    if (from == ReadinessState::kWaitingForPvd) {
      env.config_service->SetDynamicRoutingConfig(
          /*is_update_in_progress=*/true);
    }

    return env;
  }

  // Applies `action` to transition `env` out of `from`.
  void ApplyTransitionAction(const PacServiceTestEnvironment& env,
                             ReadinessState from,
                             TransitionAction action) {
    switch (action) {
      case TransitionAction::kPvdOnlyUpdateComplete:
        // Install a matching rule when completing an active PvD update so the
        // request resolves via PvD; otherwise install an unrelated rule so PAC
        // resolution remains exercised.
        env.config_service->SetDynamicRoutingConfig(
            /*is_update_in_progress=*/false,
            from == ReadinessState::kWaitingForPvd ||
                    from == ReadinessState::kWaitingForBoth
                ? std::vector<
                      ProxyConfig::DynamicRoutingRule>{MatchingPvdRule()}
                : std::vector<ProxyConfig::DynamicRoutingRule>{OtherPvdRule()});
        break;
      case TransitionAction::kPvdOnlyUpdateInProgress:
        env.config_service->SetDynamicRoutingConfig(
            /*is_update_in_progress=*/true, {OtherPvdRule()});
        break;
      case TransitionAction::kPacInitCompletes:
        CompletePendingPacInit(env.factory, env.resolver.get());
        break;
      case TransitionAction::kSwitchToPac2Ready:
        env.config_service->SetConfigWithDynamicRouting(
            ProxyConfig::CreateFromCustomPacURL(GURL(kUpdatedPacUrl)),
            /*is_update_in_progress=*/false);
        break;
      case TransitionAction::kSwitchToPac2Updating:
        env.config_service->SetConfigWithDynamicRouting(
            ProxyConfig::CreateFromCustomPacURL(GURL(kUpdatedPacUrl)),
            /*is_update_in_progress=*/true);
        break;
      case TransitionAction::kSwitchToDirectReady:
        env.config_service->SetConfigWithDynamicRouting(
            ProxyConfig::CreateDirect(), /*is_update_in_progress=*/false,
            {MatchingPvdRule()});
        break;
      case TransitionAction::kSwitchToDirectUpdating:
        env.config_service->SetConfigWithDynamicRouting(
            ProxyConfig::CreateDirect(), /*is_update_in_progress=*/true);
        break;
    }
  }

  // Verifies whether the pending PAC init request on `factory` matches
  // `expectation` relative to `initial_pac_init`.
  static void VerifyPacInitExpectation(
      PacInitExpectation expectation,
      const MockAsyncProxyResolverFactory& factory,
      const MockAsyncProxyResolverFactory::Request* initial_pac_init) {
    switch (expectation) {
      case PacInitExpectation::kNone:
        EXPECT_TRUE(factory.pending_requests().empty());
        EXPECT_TRUE(factory.cancelled_requests().empty());
        break;
      case PacInitExpectation::kCancelled:
        EXPECT_TRUE(factory.pending_requests().empty());
        ASSERT_EQ(1u, factory.cancelled_requests().size());
        EXPECT_EQ(initial_pac_init, factory.cancelled_requests()[0].get());
        break;
      case PacInitExpectation::kNew:
        ASSERT_EQ(1u, factory.pending_requests().size());
        EXPECT_EQ(nullptr, initial_pac_init);
        EXPECT_TRUE(factory.cancelled_requests().empty());
        break;
      case PacInitExpectation::kPreserved:
        ASSERT_EQ(1u, factory.pending_requests().size());
        EXPECT_EQ(initial_pac_init, factory.pending_requests()[0].get());
        EXPECT_TRUE(factory.cancelled_requests().empty());
        break;
      case PacInitExpectation::kRestarted:
        ASSERT_EQ(1u, factory.pending_requests().size());
        EXPECT_NE(initial_pac_init, factory.pending_requests()[0].get());
        ASSERT_EQ(1u, factory.cancelled_requests().size());
        EXPECT_EQ(initial_pac_init, factory.cancelled_requests()[0].get());
        break;
    }
  }

  // Completes any remaining PAC init, PAC job, or PvD update needed to finish
  // `tracked` from post-transition state `to`.
  void DrainRemainingWaits(const PacServiceTestEnvironment& env,
                           ReadinessState to,
                           const PendingProxyResolve& tracked) {
    switch (to) {
      case ReadinessState::kReady:
        if (!tracked.callback.have_result()) {
          CompletePendingPacJob(env.resolver.get(), kPacProxyHostPort);
        }
        break;
      case ReadinessState::kWaitingForPac:
        CompletePendingPacInit(env.factory, env.resolver.get());
        if (!tracked.callback.have_result()) {
          CompletePendingPacJob(env.resolver.get(), kPacProxyHostPort);
        }
        break;
      case ReadinessState::kWaitingForPvd:
        FastForwardBy(kPostTransitionDelay);
        env.config_service->SetDynamicRoutingConfig(
            /*is_update_in_progress=*/false, {MatchingPvdRule()});
        break;
      case ReadinessState::kWaitingForBoth:
        CompletePendingPacInit(env.factory, env.resolver.get());
        EXPECT_TRUE(env.resolver->pending_jobs().empty());
        EXPECT_FALSE(tracked.callback.have_result());
        FastForwardBy(kPostTransitionDelay);
        env.config_service->SetDynamicRoutingConfig(
            /*is_update_in_progress=*/false, {MatchingPvdRule()});
        break;
    }
  }

 private:
  // Builds the initial PAC config for starting a test in `from`.
  static ProxyConfig MakeInitialReadinessConfig(ReadinessState from) {
    ProxyConfig config =
        ProxyConfig::CreateFromCustomPacURL(GURL(kInitialPacUrl));
    if (from == ReadinessState::kWaitingForBoth) {
      ProxyConfig::DynamicRoutingConfig dynamic_config;
      dynamic_config.is_update_in_progress = true;
      config.set_dynamic_routing_config(std::move(dynamic_config));
    }
    return config;
  }

  static ProxyConfig::DynamicRoutingRule MatchingPvdRule() {
    return CreateDynamicRoutingRule(kTargetHost, kPvdProxyHostPort,
                                    ProxyServer::SCHEME_HTTPS);
  }

  static ProxyConfig::DynamicRoutingRule OtherPvdRule() {
    return CreateDynamicRoutingRule("other.test", "other_proxy:443",
                                    ProxyServer::SCHEME_HTTPS);
  }
};

}  // namespace

// Exhaustively verifies all 16 (4 x 4) readiness transitions between:
//   - kReady          (waiting for nothing)
//   - kWaitingForPac  (waiting for PAC init only)
//   - kWaitingForPvd  (waiting for PvD dynamic routing update only)
//   - kWaitingForBoth (waiting for both PAC init and PvD update)
// including both PvD-only and PAC-URL-swap stationary updates where applicable.
TEST_P(ConfiguredProxyResolutionServiceReadinessTransitionTest, Transition) {
  const ReadinessTransitionTestCase& tc = GetParam();
  PacServiceTestEnvironment env = SetUpInReadinessState(tc.from);

  base::HistogramTester histogram_tester;
  RecordingNetLogObserver net_log_observer;

  // Start the tracked request in the `from` readiness state.
  std::unique_ptr<PendingProxyResolve> tracked =
      StartAsyncResolve(env.service.get(), kTargetUrl, /*callback=*/{},
                        NetLogWithSource::Make(NetLogSourceType::NONE));

  MockAsyncProxyResolverFactory::Request* initial_pac_init =
      env.factory->pending_requests().empty()
          ? nullptr
          : env.factory->pending_requests()[0].get();
  const bool from_pac_pending = tc.from == ReadinessState::kWaitingForPac ||
                                tc.from == ReadinessState::kWaitingForBoth;
  ASSERT_EQ(from_pac_pending, initial_pac_init != nullptr);
  ASSERT_EQ(tc.from == ReadinessState::kReady ? 1u : 0u,
            env.resolver->pending_jobs().size());

  FastForwardBy(kPreTransitionDelay);
  ApplyTransitionAction(env, tc.from, tc.action);

  // Verify immediate post-transition invariants.
  EXPECT_EQ(tc.to == ReadinessState::kReady, env.service->IsReady());
  EXPECT_EQ(tc.expected_resolved_on_transition,
            tracked->callback.have_result());
  EXPECT_EQ(tc.expected_pending_pac_jobs_after_transition,
            env.resolver->pending_jobs().size());
  EXPECT_EQ(tc.from == ReadinessState::kReady ? 1u : 0u,
            env.resolver->cancelled_jobs().size());
  VerifyPacInitExpectation(tc.pac_init, *env.factory, initial_pac_init);
  EXPECT_EQ(
      tc.expected_wait_events_after_transition,
      GetWaitEventsForSource(net_log_observer, tracked->net_log.source()));
  ExpectDynamicRoutingPauseDurations(
      histogram_tester, tc.expected_pause_durations_after_transition);

  // Drain any remaining waits to completion and confirm balanced NetLog wait
  // events, exact pause metrics, and final resolved proxy.
  DrainRemainingWaits(env, tc.to, *tracked);

  EXPECT_THAT(tracked->callback.WaitForResult(), IsOk());
  EXPECT_EQ(tc.expected_final_pac_string, tracked->info.ToPacString());
  EXPECT_TRUE(env.service->IsReady());
  EXPECT_TRUE(env.factory->pending_requests().empty());
  EXPECT_TRUE(env.resolver->pending_jobs().empty());
  EXPECT_EQ(
      tc.expected_wait_events_after_drain,
      GetWaitEventsForSource(net_log_observer, tracked->net_log.source()));
  ExpectDynamicRoutingPauseDurations(histogram_tester,
                                     tc.expected_pause_durations_after_drain);
}

INSTANTIATE_TEST_SUITE_P(
    All16ReadinessTransitions,
    ConfiguredProxyResolutionServiceReadinessTransitionTest,
    ::testing::Values(
        // --- From kReady (waiting for nothing) ---
        // A non-matching PvD-only update restarts the active PAC job without
        // pausing or restarting PAC init.
        ReadinessTransitionTestCase{
            .name = "ReadyToReady_PvdOnlyUpdate",
            .from = ReadinessState::kReady,
            .to = ReadinessState::kReady,
            .action = TransitionAction::kPvdOnlyUpdateComplete,
            .pac_init = PacInitExpectation::kNone,
            .expected_pending_pac_jobs_after_transition = 1,
            .expected_wait_events_after_transition = {},
            .expected_wait_events_after_drain = {},
            .expected_final_pac_string = kPacProxyResult,
        },
        ReadinessTransitionTestCase{
            .name = "ReadyToPac_PacUrlChange",
            .from = ReadinessState::kReady,
            .to = ReadinessState::kWaitingForPac,
            .action = TransitionAction::kSwitchToPac2Ready,
            .pac_init = PacInitExpectation::kNew,
            .expected_wait_events_after_transition = {kBeginPac},
            .expected_wait_events_after_drain = {kBeginPac, kEndPac},
            .expected_final_pac_string = kPacProxyResult,
        },
        ReadinessTransitionTestCase{
            .name = "ReadyToPvd_PvdUpdateStarts",
            .from = ReadinessState::kReady,
            .to = ReadinessState::kWaitingForPvd,
            .action = TransitionAction::kPvdOnlyUpdateInProgress,
            .pac_init = PacInitExpectation::kNone,
            .expected_wait_events_after_transition = {kBeginPvd},
            .expected_wait_events_after_drain = {kBeginPvd, kEndPvd},
            .expected_pause_durations_after_drain = {kPostTransitionDelay},
            .expected_final_pac_string = kPvdProxyResult,
        },
        // PAC init takes precedence over the PvD wait (`kBeginPac` first); the
        // PvD pause (`kBeginPvd` and its duration metric) only starts once PAC
        // init finishes while PvD is still updating.
        ReadinessTransitionTestCase{
            .name = "ReadyToBoth_PacUrlAndPvdUpdate",
            .from = ReadinessState::kReady,
            .to = ReadinessState::kWaitingForBoth,
            .action = TransitionAction::kSwitchToPac2Updating,
            .pac_init = PacInitExpectation::kNew,
            .expected_wait_events_after_transition = {kBeginPac},
            .expected_wait_events_after_drain = {kBeginPac, kEndPac, kBeginPvd,
                                                 kEndPvd},
            .expected_pause_durations_after_drain = {kPostTransitionDelay},
            .expected_final_pac_string = kPvdProxyResult,
        },
        // --- From kWaitingForPac ---
        ReadinessTransitionTestCase{
            .name = "PacToReady_PacInitCompletes",
            .from = ReadinessState::kWaitingForPac,
            .to = ReadinessState::kReady,
            .action = TransitionAction::kPacInitCompletes,
            .pac_init = PacInitExpectation::kNone,
            .expected_pending_pac_jobs_after_transition = 1,
            .expected_wait_events_after_transition = {kBeginPac, kEndPac},
            .expected_wait_events_after_drain = {kBeginPac, kEndPac},
            .expected_final_pac_string = kPacProxyResult,
        },
        // A stationary PvD-only update preserves the in-flight PAC init.
        ReadinessTransitionTestCase{
            .name = "PacToPac_PvdOnlyUpdate",
            .from = ReadinessState::kWaitingForPac,
            .to = ReadinessState::kWaitingForPac,
            .action = TransitionAction::kPvdOnlyUpdateComplete,
            .pac_init = PacInitExpectation::kPreserved,
            .expected_wait_events_after_transition = {kBeginPac},
            .expected_wait_events_after_drain = {kBeginPac, kEndPac},
            .expected_final_pac_string = kPacProxyResult,
        },
        // Swapping the PAC URL cancels and restarts the in-flight PAC init
        // while keeping the request in a single PAC wait NetLog span.
        ReadinessTransitionTestCase{
            .name = "PacToPac_PacUrlChange",
            .from = ReadinessState::kWaitingForPac,
            .to = ReadinessState::kWaitingForPac,
            .action = TransitionAction::kSwitchToPac2Ready,
            .pac_init = PacInitExpectation::kRestarted,
            .expected_wait_events_after_transition = {kBeginPac},
            .expected_wait_events_after_drain = {kBeginPac, kEndPac},
            .expected_final_pac_string = kPacProxyResult,
        },
        // Switching to DIRECT cancels PAC init (`kEndPac`) and transitions
        // directly into the PvD pause (`kBeginPvd`).
        ReadinessTransitionTestCase{
            .name = "PacToPvd_DirectWithPvdUpdate",
            .from = ReadinessState::kWaitingForPac,
            .to = ReadinessState::kWaitingForPvd,
            .action = TransitionAction::kSwitchToDirectUpdating,
            .pac_init = PacInitExpectation::kCancelled,
            .expected_wait_events_after_transition = {kBeginPac, kEndPac,
                                                      kBeginPvd},
            .expected_wait_events_after_drain = {kBeginPac, kEndPac, kBeginPvd,
                                                 kEndPvd},
            .expected_pause_durations_after_drain = {kPostTransitionDelay},
            .expected_final_pac_string = kPvdProxyResult,
        },
        // Starting a PvD update during PAC init preserves the PAC init; the
        // PvD wait and pause metric only begin once PAC finishes.
        ReadinessTransitionTestCase{
            .name = "PacToBoth_PvdUpdateStarts",
            .from = ReadinessState::kWaitingForPac,
            .to = ReadinessState::kWaitingForBoth,
            .action = TransitionAction::kPvdOnlyUpdateInProgress,
            .pac_init = PacInitExpectation::kPreserved,
            .expected_wait_events_after_transition = {kBeginPac},
            .expected_wait_events_after_drain = {kBeginPac, kEndPac, kBeginPvd,
                                                 kEndPvd},
            .expected_pause_durations_after_drain = {kPostTransitionDelay},
            .expected_final_pac_string = kPvdProxyResult,
        },
        // --- From kWaitingForPvd ---
        // Completing the PvD update closes the pause episode and resolves the
        // request synchronously via the matching PvD rule.
        ReadinessTransitionTestCase{
            .name = "PvdToReady_PvdUpdateCompletes",
            .from = ReadinessState::kWaitingForPvd,
            .to = ReadinessState::kReady,
            .action = TransitionAction::kPvdOnlyUpdateComplete,
            .pac_init = PacInitExpectation::kNone,
            .expected_resolved_on_transition = true,
            .expected_wait_events_after_transition = {kBeginPvd, kEndPvd},
            .expected_wait_events_after_drain = {kBeginPvd, kEndPvd},
            .expected_pause_durations_after_transition = {kPreTransitionDelay},
            .expected_pause_durations_after_drain = {kPreTransitionDelay},
            .expected_final_pac_string = kPvdProxyResult,
        },
        // Switching to a new PAC URL while PvD completes ends the PvD pause
        // episode (`kPreTransitionDelay`) and transitions the NetLog wait from
        // `kEndPvd` to `kBeginPac`.
        ReadinessTransitionTestCase{
            .name = "PvdToPac_PacUrlChangeAndPvdCompletes",
            .from = ReadinessState::kWaitingForPvd,
            .to = ReadinessState::kWaitingForPac,
            .action = TransitionAction::kSwitchToPac2Ready,
            .pac_init = PacInitExpectation::kNew,
            .expected_wait_events_after_transition = {kBeginPvd, kEndPvd,
                                                      kBeginPac},
            .expected_wait_events_after_drain = {kBeginPvd, kEndPvd, kBeginPac,
                                                 kEndPac},
            .expected_pause_durations_after_transition = {kPreTransitionDelay},
            .expected_pause_durations_after_drain = {kPreTransitionDelay},
            .expected_final_pac_string = kPacProxyResult,
        },
        // A stationary PvD-in-progress update keeps the same pause episode open
        // so its total duration accumulates across the transition.
        ReadinessTransitionTestCase{
            .name = "PvdToPvd_PvdOnlyUpdate",
            .from = ReadinessState::kWaitingForPvd,
            .to = ReadinessState::kWaitingForPvd,
            .action = TransitionAction::kPvdOnlyUpdateInProgress,
            .pac_init = PacInitExpectation::kNone,
            .expected_wait_events_after_transition = {kBeginPvd},
            .expected_wait_events_after_drain = {kBeginPvd, kEndPvd},
            .expected_pause_durations_after_drain = {kPreTransitionDelay +
                                                     kPostTransitionDelay},
            .expected_final_pac_string = kPvdProxyResult,
        },
        // Starting a new PAC init during a PvD pause closes the first pause
        // episode (`kPreTransitionDelay`), waits for PAC, then opens a second
        // pause episode (`kPostTransitionDelay`) once PAC finishes before PvD,
        // recording 2 pause samples and 3 balanced NetLog wait pairs.
        ReadinessTransitionTestCase{
            .name = "PvdToBoth_PacUrlChangeWhilePvdInProgress",
            .from = ReadinessState::kWaitingForPvd,
            .to = ReadinessState::kWaitingForBoth,
            .action = TransitionAction::kSwitchToPac2Updating,
            .pac_init = PacInitExpectation::kNew,
            .expected_wait_events_after_transition = {kBeginPvd, kEndPvd,
                                                      kBeginPac},
            .expected_wait_events_after_drain = {kBeginPvd, kEndPvd, kBeginPac,
                                                 kEndPac, kBeginPvd, kEndPvd},
            .expected_pause_durations_after_transition = {kPreTransitionDelay},
            .expected_pause_durations_after_drain = {kPreTransitionDelay,
                                                     kPostTransitionDelay},
            .expected_final_pac_string = kPvdProxyResult,
        },
        // --- From kWaitingForBoth ---
        // Switching to DIRECT while PvD completes cancels PAC init and resolves
        // synchronously via the matching PvD rule without entering a PvD pause.
        ReadinessTransitionTestCase{
            .name = "BothToReady_DirectAndPvdCompletes",
            .from = ReadinessState::kWaitingForBoth,
            .to = ReadinessState::kReady,
            .action = TransitionAction::kSwitchToDirectReady,
            .pac_init = PacInitExpectation::kCancelled,
            .expected_resolved_on_transition = true,
            .expected_wait_events_after_transition = {kBeginPac, kEndPac},
            .expected_wait_events_after_drain = {kBeginPac, kEndPac},
            .expected_final_pac_string = kPvdProxyResult,
        },
        // PvD finishing during PAC init preserves the in-flight PAC init with
        // no pause metric; once PAC finishes, the newly installed PvD rule
        // resolves the request directly without dispatching a PAC job.
        ReadinessTransitionTestCase{
            .name = "BothToPac_PvdUpdateCompletes",
            .from = ReadinessState::kWaitingForBoth,
            .to = ReadinessState::kWaitingForPac,
            .action = TransitionAction::kPvdOnlyUpdateComplete,
            .pac_init = PacInitExpectation::kPreserved,
            .expected_wait_events_after_transition = {kBeginPac},
            .expected_wait_events_after_drain = {kBeginPac, kEndPac},
            .expected_final_pac_string = kPvdProxyResult,
        },
        // PAC init finishing while PvD is still updating hands off the NetLog
        // wait span from `kEndPac` to `kBeginPvd` and starts the PvD pause.
        ReadinessTransitionTestCase{
            .name = "BothToPvd_PacInitCompletes",
            .from = ReadinessState::kWaitingForBoth,
            .to = ReadinessState::kWaitingForPvd,
            .action = TransitionAction::kPacInitCompletes,
            .pac_init = PacInitExpectation::kNone,
            .expected_wait_events_after_transition = {kBeginPac, kEndPac,
                                                      kBeginPvd},
            .expected_wait_events_after_drain = {kBeginPac, kEndPac, kBeginPvd,
                                                 kEndPvd},
            .expected_pause_durations_after_drain = {kPostTransitionDelay},
            .expected_final_pac_string = kPvdProxyResult,
        },
        // A stationary PvD-in-progress update preserves the in-flight PAC init.
        ReadinessTransitionTestCase{
            .name = "BothToBoth_PvdOnlyUpdate",
            .from = ReadinessState::kWaitingForBoth,
            .to = ReadinessState::kWaitingForBoth,
            .action = TransitionAction::kPvdOnlyUpdateInProgress,
            .pac_init = PacInitExpectation::kPreserved,
            .expected_wait_events_after_transition = {kBeginPac},
            .expected_wait_events_after_drain = {kBeginPac, kEndPac, kBeginPvd,
                                                 kEndPvd},
            .expected_pause_durations_after_drain = {kPostTransitionDelay},
            .expected_final_pac_string = kPvdProxyResult,
        },
        // Swapping the PAC URL while PvD remains in progress restarts PAC init
        // without splitting the PAC wait NetLog span.
        ReadinessTransitionTestCase{
            .name = "BothToBoth_PacUrlChange",
            .from = ReadinessState::kWaitingForBoth,
            .to = ReadinessState::kWaitingForBoth,
            .action = TransitionAction::kSwitchToPac2Updating,
            .pac_init = PacInitExpectation::kRestarted,
            .expected_wait_events_after_transition = {kBeginPac},
            .expected_wait_events_after_drain = {kBeginPac, kEndPac, kBeginPvd,
                                                 kEndPvd},
            .expected_pause_durations_after_drain = {kPostTransitionDelay},
            .expected_final_pac_string = kPvdProxyResult,
        }),
    [](const ::testing::TestParamInfo<ReadinessTransitionTestCase>& info) {
      return info.param.name;
    });

}  // namespace net
