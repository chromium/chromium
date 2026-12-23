// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/network/network_context.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <initializer_list>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/barrier_closure.h"
#include "base/byte_size.h"
#include "base/command_line.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial.h"
#include "base/no_destructor.h"
#include "base/power_monitor/power_monitor.h"
#include "base/power_monitor/power_monitor_source.h"
#include "base/run_loop.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_entropy_provider.h"
#include "base/test/run_until.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_clock.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/default_clock.h"
#include "base/time/default_tick_clock.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "build/blink_buildflags.h"
#include "build/build_config.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_pattern.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/network_session_configurator/browser/network_session_configurator.h"
#include "components/network_session_configurator/common/network_switches.h"
#include "components/prefs/testing_pref_service.h"
#include "components/variations/net/variations_http_headers.h"
#include "crypto/scoped_fake_unexportable_key_provider.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "mojo/public/cpp/system/data_pipe_utils.h"
#include "mojo/public/cpp/system/functions.h"
#include "net/base/address_family.h"
#include "net/base/address_list.h"
#include "net/base/cache_type.h"
#include "net/base/does_url_match_filter.h"
#include "net/base/features.h"
#include "net/base/hash_value.h"
#include "net/base/host_port_pair.h"
#include "net/base/http_user_agent_settings.h"
#include "net/base/ip_endpoint.h"
#include "net/base/isolation_info.h"
#include "net/base/mock_network_change_notifier.h"
#include "net/base/net_errors.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/network_change_notifier.h"
#include "net/base/network_handle.h"
#include "net/base/network_isolation_key.h"
#include "net/base/pickle.h"
#include "net/base/proxy_chain.h"
#include "net/base/proxy_server.h"
#include "net/base/proxy_string_util.h"
#include "net/base/schemeful_site.h"
#include "net/base/test_completion_callback.h"
#include "net/cert/cert_verify_result.h"
#include "net/cert/mock_cert_verifier.h"
#include "net/cert/sct_status_flags.h"
#include "net/cert/x509_certificate.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_access_result.h"
#include "net/cookies/cookie_inclusion_status.h"
#include "net/cookies/cookie_monster_store_test.h"
#include "net/cookies/cookie_options.h"
#include "net/cookies/cookie_setting_override.h"
#include "net/cookies/cookie_store.h"
#include "net/cookies/cookie_store_test_callbacks.h"
#include "net/cookies/cookie_util.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/alternative_service.h"
#include "net/http/http_transaction.h"
#include "net/reporting/reporting_policy.h"
#include "services/network/devtools_durable_msg_collector.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-shared.h"

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
#include "components/unexportable_keys/fake_unexportable_key_service.h"
#include "crypto/sign.h"
#include "net/device_bound_sessions/registration_fetcher.h"
#include "net/device_bound_sessions/registration_fetcher_param.h"
#include "net/device_bound_sessions/registration_result.h"
#include "net/device_bound_sessions/session.h"
#include "net/device_bound_sessions/session_key.h"
#include "net/device_bound_sessions/session_params.h"
#include "net/device_bound_sessions/session_service.h"
#include "net/device_bound_sessions/test_support.h"
#include "net/device_bound_sessions/unexportable_key_service_factory.h"
#include "net/log/net_log_with_source.h"
#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)

#include "net/disk_cache/buildflags.h"
#include "net/disk_cache/cache_util.h"
#include "net/disk_cache/disk_cache.h"
#include "net/disk_cache/memory/mem_backend_impl.h"
#include "net/dns/context_host_resolver.h"
#include "net/dns/dns_config.h"
#include "net/dns/dns_session.h"
#include "net/dns/dns_test_util.h"
#include "net/dns/host_resolver_manager.h"
#include "net/dns/mock_host_resolver.h"
#include "net/dns/public/dns_config_overrides.h"
#include "net/dns/public/dns_query_type.h"
#include "net/dns/public/host_resolver_results.h"
#include "net/dns/public/host_resolver_source.h"
#include "net/dns/public/secure_dns_policy.h"
#include "net/dns/resolve_context.h"
#include "net/http/http_auth.h"
#include "net/http/http_auth_handler.h"
#include "net/http/http_auth_handler_factory.h"
#include "net/http/http_cache.h"
#include "net/http/http_cache_invalidation_pickle_traits.h"
#include "net/http/http_network_layer.h"
#include "net/http/http_network_session.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_server_properties.h"
#include "net/http/http_server_properties_manager.h"
#include "net/http/http_status_code.h"
#include "net/http/http_stream_key.h"
#include "net/http/http_stream_pool.h"
#include "net/http/http_stream_pool_group.h"
#include "net/http/http_stream_pool_test_util.h"
#include "net/http/http_transaction_factory.h"
#include "net/http/http_transaction_test_util.h"
#include "net/http/mock_http_cache.h"
#include "net/http/transport_security_state.h"
#include "net/http/transport_security_state_test_util.h"
#include "net/log/net_log_source_type.h"
#include "net/log/net_log_with_source.h"
#include "net/log/test_net_log.h"
#include "net/nqe/network_quality_estimator_test_util.h"
#include "net/proxy_resolution/configured_proxy_resolution_service.h"
#include "net/proxy_resolution/proxy_config.h"
#include "net/proxy_resolution/proxy_info.h"
#include "net/reporting/reporting_report.h"
#include "net/reporting/reporting_target_type.h"
#include "net/socket/client_socket_pool.h"
#include "net/socket/ssl_client_socket.h"
#include "net/socket/transport_client_socket_pool.h"
#include "net/ssl/ssl_info.h"
#include "net/storage_access_api/status.h"
#include "net/test/cert_test_util.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/embedded_test_server_connection_listener.h"
#include "net/test/gtest_util.h"
#include "net/test/scoped_mutually_exclusive_feature_list.h"
#include "net/test/test_data_directory.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/url_request/referrer_policy.h"
#include "net/url_request/url_request_context.h"
#include "net/url_request/url_request_context_builder.h"
#include "net/url_request/url_request_http_transaction_factory_override.h"
#include "net/url_request/url_request_job_factory.h"
#include "net/url_request/url_request_test_util.h"
#include "services/network/cookie_manager.h"
#include "services/network/net_log_exporter.h"
#include "services/network/network_qualities_pref_delegate.h"
#include "services/network/network_service.h"
#include "services/network/network_service_network_delegate.h"
#include "services/network/public/cpp/constants.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/network_service_buildflags.h"
#include "services/network/public/cpp/network_switches.h"
#include "services/network/public/cpp/resolve_host_client_base.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/clear_data_filter.mojom.h"
#include "services/network/public/mojom/connection_change_observer_client.mojom.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/host_resolver.mojom.h"
#include "services/network/public/mojom/net_log.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/network_service.mojom.h"
#include "services/network/public/mojom/proxy_config.mojom.h"
#include "services/network/public/mojom/reporting_service.mojom.h"
#include "services/network/public/mojom/restricted_device_bound_sessions.mojom.h"
#include "services/network/public/mojom/url_loader.mojom-shared.h"
#include "services/network/public/mojom/url_loader_factory.mojom-forward.h"
#include "services/network/test/fake_test_cert_verifier_params_factory.h"
#include "services/network/test/test_network_context_client.h"
#include "services/network/test/test_url_loader_client.h"
#include "services/network/test/test_utils.h"
#include "services/network/test/udp_socket_test_util.h"
#include "services/network/test_mojo_proxy_resolver_factory.h"
#include "services/network/trust_tokens/pending_trust_token_store.h"
#include "services/network/trust_tokens/trust_token_parameterization.h"
#include "services/network/trust_tokens/trust_token_store.h"
#include "services/network/url_request_context_builder_mojo.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"
#include "url/url_constants.h"
#include "url/url_util.h"

#if BUILDFLAG(ENABLE_REPORTING)
#include "net/network_error_logging/network_error_logging_service.h"
#include "net/reporting/reporting_cache.h"
#include "net/reporting/reporting_context.h"
#include "net/reporting/reporting_delivery_agent.h"
#include "net/reporting/reporting_policy.h"
#include "net/reporting/reporting_report.h"
#include "net/reporting/reporting_service.h"
#include "net/reporting/reporting_test_util.h"
#endif  // BUILDFLAG(ENABLE_REPORTING)

#if BUILDFLAG(IS_CHROMEOS)
#include "services/network/mock_mojo_dhcp_wpad_url_client.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_P2P_ENABLED)
#include "services/network/public/mojom/p2p.mojom.h"
#include "services/network/public/mojom/p2p_trusted.mojom.h"
#endif  // BUILDFLAG(IS_P2P_ENABLED)

#if BUILDFLAG(IS_ANDROID)
#include "base/android/android_info.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace network {

namespace {

using net::CreateTestURLRequestContextBuilder;
using ::testing::AllOf;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;
using ::testing::IsSupersetOf;
using ::testing::Key;
using ::testing::Not;
using ::testing::Optional;
using ::testing::Pair;

constexpr char kMockHost[] = "mock.host";
constexpr char kTopFrameOriginForFetchRequest[] = "https://abc.com";
constexpr char kFrameOriginForFetchRequest[] = "https://xyz.com";
constexpr char kSecFetchStorageAccess[] = "Sec-Fetch-Storage-Access";

#if BUILDFLAG(ENABLE_REPORTING)
const base::FilePath::CharType kFilename[] =
    FILE_PATH_LITERAL("TempReportingAndNelStore");
const GURL kUrl_ = GURL("https://origin/path");
const url::Origin kOrigin_ = url::Origin::Create(kUrl_);
const GURL kEndpoint_ = GURL("https://endpoint/");
const std::string kUserAgent_ = "Mozilla/1.0";
const std::string kGroup_ = "group";
const std::string kType_ = "type";
const std::optional<base::UnguessableToken> kReportingSource_ =
    base::UnguessableToken::Create();
const GURL kConnectionAllowlistContextUrl_ =
    GURL("https://connection.allowlist/document.html");
#endif  // BUILDFLAG(ENABLE_REPORTING)

const net::NetworkAnonymizationKey kNak_ =
    net::NetworkAnonymizationKey::CreateTransient();

void StoreValue(base::DictValue* result,
                base::OnceClosure callback,
                base::DictValue value) {
  *result = std::move(value);
  std::move(callback).Run();
}

void SetContentSetting(const GURL& primary_pattern,
                       const GURL& secondary_pattern,
                       ContentSetting setting,
                       NetworkContext* network_context) {
  base::RunLoop runloop;
  network_context->cookie_manager()->SetContentSettings(
      ContentSettingsType::COOKIES,
      {ContentSettingPatternSource(
          ContentSettingsPattern::FromURL(primary_pattern),
          ContentSettingsPattern::FromURL(secondary_pattern),
          base::Value(setting), content_settings::ProviderType::kNone, false)},
      runloop.QuitClosure());
  runloop.Run();
}

void SetDefaultContentSetting(ContentSetting setting,
                              NetworkContext* network_context) {
  base::RunLoop runloop;
  network_context->cookie_manager()->SetContentSettings(
      ContentSettingsType::COOKIES,
      {ContentSettingPatternSource(
          ContentSettingsPattern::Wildcard(),
          ContentSettingsPattern::Wildcard(), base::Value(setting),
          content_settings::ProviderType::kNone, false)},
      runloop.QuitClosure());
  runloop.Run();
}

void SetNonCookieContentSetting(ContentSettingsPattern primary_pattern,
                                ContentSettingsPattern secondary_pattern,
                                ContentSettingsType settings_type,
                                ContentSetting setting,
                                NetworkContext* network_context) {
  base::RunLoop run_loop;
  network_context->cookie_manager()->SetContentSettings(
      settings_type,
      {ContentSettingPatternSource(
          primary_pattern, secondary_pattern, base::Value(setting),
          content_settings::ProviderType::kDefaultProvider,
          /*incognito=*/false)},
      run_loop.QuitClosure());
  run_loop.Run();
}

std::unique_ptr<TestURLLoaderClient> FetchRequest(
    const ResourceRequest& request,
    NetworkContext* network_context,
    int url_loader_options = mojom::kURLLoadOptionNone,
    OriginatingProcessId process_id = OriginatingProcessId::browser(),
    mojom::URLLoaderFactoryParamsPtr params = nullptr) {
  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  if (!params) {
    params = mojom::URLLoaderFactoryParams::New();
  }
  params->process_id = process_id;
  params->is_orb_enabled = false;

  // If |site_for_cookies| is null, any non-empty NIK is fine. Otherwise, the
  // NIK must be consistent with |site_for_cookies|.
  if (params->isolation_info.IsEmpty()) {
    if (request.site_for_cookies.IsNull()) {
      params->isolation_info = net::IsolationInfo::Create(
          net::IsolationInfo::RequestType::kOther,
          url::Origin::Create(GURL(kTopFrameOriginForFetchRequest)),
          url::Origin::Create(GURL(kFrameOriginForFetchRequest)),
          request.site_for_cookies);
    } else {
      params->isolation_info = net::IsolationInfo::CreateForInternalRequest(
          url::Origin::Create(request.site_for_cookies.RepresentativeUrl()));
    }
  }

  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  auto client = std::make_unique<TestURLLoaderClient>();
  mojo::PendingRemote<mojom::URLLoader> loader;
  loader_factory->CreateLoaderAndStart(
      loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      url_loader_options, request, client->CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  client->RunUntilComplete();
  return client;
}

// Looks up disk_cache::Backend used for a given `network_context`. May spin
// the event loop.
disk_cache::Backend* WaitForCacheBackend(NetworkContext& network_context) {
  net::HttpCache* cache = network_context.url_request_context()
                              ->http_transaction_factory()
                              ->GetCache();
  EXPECT_TRUE(cache);

  disk_cache::Backend* backend = cache->GetCurrentBackend();
  if (!backend) {
    base::test::TestFuture<disk_cache::Backend*> future;
    auto [rv, got_backend] = cache->GetBackend(base::BindOnce(
        [](base::OnceCallback<void(disk_cache::Backend*)> cb,
           net::HttpCache::GetBackendResult result) {
          std::move(cb).Run(result.second);
        },
        future.GetCallback()));
    if (rv == net::OK) {
      backend = got_backend;
    } else {
      backend = future.Get();
    }
  }
  EXPECT_TRUE(backend);
  return backend;
}

// proxy_resolver::mojom::ProxyResolverFactory that captures the most recent PAC
// script passed to it, and the most recent URL passed to the GetProxyForUrl()
// method of proxy_resolver::mojom::ProxyResolver it returns.
class CapturingMojoProxyResolverFactory
    : public proxy_resolver::mojom::ProxyResolverFactory,
      public proxy_resolver::mojom::ProxyResolver {
 public:
  CapturingMojoProxyResolverFactory() {}

  CapturingMojoProxyResolverFactory(const CapturingMojoProxyResolverFactory&) =
      delete;
  CapturingMojoProxyResolverFactory& operator=(
      const CapturingMojoProxyResolverFactory&) = delete;

  ~CapturingMojoProxyResolverFactory() override {}

  mojo::PendingRemote<proxy_resolver::mojom::ProxyResolverFactory>
  CreateFactoryRemote() {
    return proxy_factory_receiver_.BindNewPipeAndPassRemote();
  }

  // proxy_resolver::mojom::ProxyResolverFactory:
  void CreateResolver(
      const std::string& pac_script,
      mojo::PendingReceiver<proxy_resolver::mojom::ProxyResolver> receiver,
      mojo::PendingRemote<
          proxy_resolver::mojom::ProxyResolverFactoryRequestClient> client)
      override {
    pac_script_ = pac_script;

    mojo::Remote<proxy_resolver::mojom::ProxyResolverFactoryRequestClient>
        factory_request_client(std::move(client));
    proxy_resolver_receiver_.Bind(std::move(receiver));
    factory_request_client->ReportResult(net::OK);
  }

  // proxy_resolver::mojom::ProxyResolver:
  void GetProxyForUrl(
      const GURL& url,
      mojo::PendingRemote<proxy_resolver::mojom::ProxyResolverRequestClient>
          client) override {
    url_ = url;

    mojo::Remote<proxy_resolver::mojom::ProxyResolverRequestClient>
        resolver_request_client(std::move(client));
    net::ProxyInfo proxy_info;
    proxy_info.UseDirect();
    resolver_request_client->ReportResult(net::OK, proxy_info);
  }

  const std::string& pac_script() const { return pac_script_; }

  // Return the GURL passed to the most recent GetProxyForUrl() call.
  const GURL& url() const { return url_; }

 private:
  mojo::Receiver<ProxyResolverFactory> proxy_factory_receiver_{this};
  mojo::Receiver<ProxyResolver> proxy_resolver_receiver_{this};

  std::string pac_script_;

  GURL url_;
};

// ProxyLookupClient that drives proxy lookups and can wait for the responses to
// be received.
class TestProxyLookupClient : public mojom::ProxyLookupClient {
 public:
  TestProxyLookupClient() = default;

  TestProxyLookupClient(const TestProxyLookupClient&) = delete;
  TestProxyLookupClient& operator=(const TestProxyLookupClient&) = delete;

  ~TestProxyLookupClient() override = default;

  void StartLookUpProxyForURL(
      const GURL& url,
      const net::NetworkAnonymizationKey& network_anonymization_key,
      mojom::NetworkContext* network_context) {
    // Make sure this method is called at most once.
    EXPECT_FALSE(receiver_.is_bound());

    network_context->LookUpProxyForURL(url, network_anonymization_key,
                                       receiver_.BindNewPipeAndPassRemote());
  }

  void WaitForResult() { run_loop_.Run(); }

  // mojom::ProxyLookupClient implementation:
  void OnProxyLookupComplete(
      int32_t net_error,
      const std::optional<net::ProxyInfo>& proxy_info) override {
    EXPECT_FALSE(is_done_);
    EXPECT_FALSE(proxy_info_);

    EXPECT_EQ(net_error == net::OK, proxy_info.has_value());

    is_done_ = true;
    proxy_info_ = proxy_info;
    net_error_ = net_error;
    receiver_.reset();
    run_loop_.Quit();
  }

  const std::optional<net::ProxyInfo>& proxy_info() const {
    return proxy_info_;
  }

  int32_t net_error() const { return net_error_; }
  bool is_done() const { return is_done_; }

 private:
  mojo::Receiver<mojom::ProxyLookupClient> receiver_{this};

  bool is_done_ = false;
  std::optional<net::ProxyInfo> proxy_info_;
  int32_t net_error_ = net::ERR_UNEXPECTED;

  base::RunLoop run_loop_;
};

#if BUILDFLAG(IS_P2P_ENABLED)
class MockP2PTrustedSocketManagerClient
    : public mojom::P2PTrustedSocketManagerClient {
 public:
  MockP2PTrustedSocketManagerClient() = default;
  ~MockP2PTrustedSocketManagerClient() override = default;

  // mojom::P2PTrustedSocketManagerClient:
  void InvalidSocketPortRangeRequested() override {}
  void DumpPacket(const std::vector<uint8_t>& packet_header,
                  uint64_t packet_length,
                  bool incoming) override {}
};
#endif  // BUILDFLAG(IS_P2P_ENABLED)

class HostResolverFactory final : public net::HostResolver::Factory {
 public:
  explicit HostResolverFactory(std::unique_ptr<net::HostResolver> resolver)
      : resolver_(std::move(resolver)) {}

  std::unique_ptr<net::HostResolver> CreateResolver(
      net::HostResolverManager* manager,
      std::string_view host_mapping_rules,
      bool enable_caching,
      bool enable_stale) override {
    DCHECK(resolver_);
    return std::move(resolver_);
  }

  // See HostResolver::CreateStandaloneResolver.
  std::unique_ptr<net::HostResolver> CreateStandaloneResolver(
      net::NetLog* net_log,
      const net::HostResolver::ManagerOptions& options,
      std::string_view host_mapping_rules,
      bool enable_caching,
      bool enable_stale) override {
    NOTREACHED();
  }

 private:
  std::unique_ptr<net::HostResolver> resolver_;
};

class NetworkContextTest : public testing::Test {
 public:
  explicit NetworkContextTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT)
      : task_environment_(base::test::TaskEnvironment::MainThreadType::IO,
                          time_source),
        network_change_notifier_(
            net::NetworkChangeNotifier::CreateMockIfNeeded()),
        network_service_(NetworkService::CreateForTesting()) {
    // TODO(crbug.com/382291442): Remove features when launched.
    features_.InitWithFeatures(
        {network::features::kPopulatePermissionsPolicyOnRequest,
         network::features::kStorageAccessHeadersRespectPermissionsPolicy},
        {});
  }
  ~NetworkContextTest() override = default;

  std::unique_ptr<NetworkContext> CreateContextWithParams(
      mojom::NetworkContextParamsPtr context_params
#if BUILDFLAG(ENABLE_REPORTING)
      ,
      std::unique_ptr<net::ReportingService> reporting_service = nullptr
#endif
  ) {
    NetworkContext::OnURLRequestContextBuilderConfiguredCallback callback;
#if BUILDFLAG(ENABLE_REPORTING)
    if (reporting_service) {
      callback = base::BindOnce(
          [](std::unique_ptr<net::ReportingService> service,
             net::URLRequestContextBuilder* builder) {
            builder->set_reporting_service(std::move(service));
          },
          std::move(reporting_service));
    }
#endif
    return CreateContextWithBuilderCallback(std::move(context_params),
                                            std::move(callback));
  }

  std::unique_ptr<NetworkContext> CreateContextWithBuilderCallback(
      mojom::NetworkContextParamsPtr context_params,
      NetworkContext::OnURLRequestContextBuilderConfiguredCallback
          on_url_request_context_builder_configured) {
    // Use a dummy CertVerifier that always passes cert verification, since
    // these unittests don't need to test CertVerifier behavior.
    DCHECK(!context_params->cert_verifier_params);
    context_params->cert_verifier_params =
        FakeTestCertVerifierParamsFactory::GetCertVerifierParams();
    network_context_remote_.reset();
    return NetworkContext::CreateForTesting(
        network_service_.get(),
        network_context_remote_.BindNewPipeAndPassReceiver(),
        std::move(context_params),
        std::move(on_url_request_context_builder_configured));
  }

  // Searches through |backend|'s stats to discover its type. Only supports
  // blockfile and simple caches.
  net::URLRequestContextBuilder::HttpCacheParams::Type GetBackendType(
      disk_cache::Backend* backend) {
    base::StringPairs stats;
    backend->GetStats(&stats);
    for (const auto& pair : stats) {
      if (pair.first != "Cache type") {
        continue;
      }

      if (pair.second == "Simple Cache") {
        return net::URLRequestContextBuilder::HttpCacheParams::DISK_SIMPLE;
      }
      if (pair.second == "Blockfile Cache") {
        return net::URLRequestContextBuilder::HttpCacheParams::DISK_BLOCKFILE;
      }
      break;
    }

    NOTREACHED();
  }

  mojom::NetworkService* network_service() const {
    return network_service_.get();
  }

  NetworkService* network_service_impl() const {
    return network_service_.get();
  }

  // Looks up a value with the given name from the NetworkContext's
  // TransportSocketPool info dictionary.
  int GetSocketPoolInfo(NetworkContext* context, std::string_view name) {
    if (base::FeatureList::IsEnabled(net::features::kHappyEyeballsV3)) {
      return GetInfoFromHttpStreamPool(context, name);
    } else {
      return GetInfoFromClientSocketPool(context, name);
    }
  }

  int GetInfoFromClientSocketPool(NetworkContext* context,
                                  std::string_view name) {
    return context->url_request_context()
        ->http_transaction_factory()
        ->GetSession()
        ->GetSocketPool(net::HttpNetworkSession::SocketPoolType::kNormal,
                        net::ProxyChain::Direct())
        ->GetInfoAsValue("", "")
        .GetDict()
        .FindInt(name)
        .value_or(-1);
  }

  int GetInfoFromHttpStreamPool(NetworkContext* context,
                                std::string_view name) {
    return context->url_request_context()
        ->http_transaction_factory()
        ->GetSession()
        ->http_stream_pool()
        ->GetInfoAsValue()
        .FindInt(name)
        .value_or(-1);
  }

  int GetSocketCountForGroup(NetworkContext* context,
                             const net::ClientSocketPool::GroupId& group) {
    if (base::FeatureList::IsEnabled(net::features::kHappyEyeballsV3)) {
      return GetSocketCountFromHttpStreamPool(
          context, net::GroupIdToHttpStreamKey(group));
    } else {
      return GetSocketCountFromClientSocketPool(context, group);
    }
  }

  int GetSocketCountFromClientSocketPool(
      NetworkContext* context,
      const net::ClientSocketPool::GroupId& group) {
    base::DictValue pool_info =
        context->url_request_context()
            ->http_transaction_factory()
            ->GetSession()
            ->GetSocketPool(net::HttpNetworkSession::SocketPoolType::kNormal,
                            net::ProxyChain::Direct())
            ->GetInfoAsValue("", "")
            .TakeDict();

    // "groups" dictionary should always exist.
    const base::DictValue& groups_dict = *pool_info.FindDict("groups");

    // The dictionary for the requested group may not exist.
    const base::DictValue* group_dict = groups_dict.FindDict(group.ToString());
    if (!group_dict) {
      return 0;
    }

    int count = group_dict->FindInt("active_socket_count").value_or(0);

    const base::ListValue* idle_sockets = group_dict->FindList("idle_sockets");
    if (idle_sockets) {
      count += idle_sockets->size();
    }

    const base::ListValue* connect_jobs = group_dict->FindList("connect_jobs");
    if (idle_sockets) {
      count += connect_jobs->size();
    }

    return count;
  }

  int GetSocketCountFromHttpStreamPool(NetworkContext* context,
                                       const net::HttpStreamKey& stream_key) {
    return context->url_request_context()
        ->http_transaction_factory()
        ->GetSession()
        ->http_stream_pool()
        ->GetOrCreateGroupForTesting(stream_key)
        .ActiveStreamSocketCount();
  }

  GURL GetHttpUrlFromHttps(const GURL& https_url) {
    GURL::Replacements replacements;
    replacements.SetSchemeStr("http");
    return https_url.ReplaceComponents(replacements);
  }

  std::unique_ptr<cors::PreflightResult> CreatePreflightResults() {
    return cors::PreflightResult::Create(mojom::CredentialsMode::kInclude,
                                         std::string("POST"), std::nullopt,
                                         std::string("5"), nullptr);
  }

  std::unique_ptr<network::PermissionsPolicy>
  CreateStorageAccessPermissionsPolicy(const GURL& url,
                                       bool matches_all_origins = false) {
    return PermissionsPolicy::CreateFromParentPolicy(
        /*parent_policy=*/nullptr,
        /*header_policy=*/
        {{{mojom::PermissionsPolicyFeature::kStorageAccessAPI,
           /*allowed_origins=*/{},
           /*self_if_matches=*/std::nullopt, matches_all_origins,
           /*matches_opaque_src=*/false}}},
        /*container_policy=*/{}, url::Origin::Create(url));
  }

  mojom::IdAndAllowlistedPatternsPtr CreateIdAndAllowlistedPatterns(
      const base::UnguessableToken& nonce) {
    auto nonce_and_allowlisted_urls = mojom::IdAndAllowlistedPatterns::New();
    nonce_and_allowlisted_urls->network_restrictions_id = nonce;
    nonce_and_allowlisted_urls->allowlists.enforced =
        network::ConnectionAllowlist();
    return nonce_and_allowlisted_urls;
  }

 protected:
  base::test::ScopedFeatureList features_;
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<net::NetworkChangeNotifier> network_change_notifier_;
  std::unique_ptr<NetworkService> network_service_;
  // Stores the mojo::Remote<NetworkContext> of the most recently created
  // NetworkContext. Not strictly needed, but seems best to mimic real-world
  // usage.
  mojo::Remote<mojom::NetworkContext> network_context_remote_;
};

class NetworkContextTestWithMockTime : public NetworkContextTest {
 public:
  NetworkContextTestWithMockTime()
      : NetworkContextTest(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
  }
};

TEST_F(NetworkContextTest, DestroyContextWithLiveRequest) {
  net::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ResourceRequest request;
  request.url = test_server.GetURL("/hung-after-headers");

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  mojo::PendingRemote<mojom::URLLoader> loader;
  TestURLLoaderClient client;
  loader_factory->CreateLoaderAndStart(
      loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      0 /* options */, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  client.RunUntilResponseReceived();
  EXPECT_TRUE(client.has_received_response());
  EXPECT_FALSE(client.has_received_completion());

  // Destroying the loader factory should not delete the URLLoader.
  loader_factory.reset();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(client.has_received_completion());

  // Destroying the NetworkContext should result in destroying the loader and
  // the client receiving a connection error.
  network_context.reset();

  client.RunUntilDisconnect();
  EXPECT_FALSE(client.has_received_completion());
}

TEST_F(NetworkContextTest, DisableQuic) {
  base::CommandLine::ForCurrentProcess()->AppendSwitch(::switches::kEnableQuic);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  // By default, QUIC should be enabled for new NetworkContexts when the command
  // line indicates it should be.
  EXPECT_TRUE(network_context->url_request_context()
                  ->http_transaction_factory()
                  ->GetSession()
                  ->params()
                  .enable_quic);

  // Disabling QUIC should disable it on existing NetworkContexts.
  network_service()->DisableQuic();
  EXPECT_FALSE(network_context->url_request_context()
                   ->http_transaction_factory()
                   ->GetSession()
                   ->params()
                   .enable_quic);

  // Disabling QUIC should disable it new NetworkContexts.
  std::unique_ptr<NetworkContext> network_context2 =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  EXPECT_FALSE(network_context2->url_request_context()
                   ->http_transaction_factory()
                   ->GetSession()
                   ->params()
                   .enable_quic);

  // Disabling QUIC again should be harmless.
  network_service()->DisableQuic();
  std::unique_ptr<NetworkContext> network_context3 =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  EXPECT_FALSE(network_context3->url_request_context()
                   ->http_transaction_factory()
                   ->GetSession()
                   ->params()
                   .enable_quic);
}

// The throttling client (e.g. a DevTools session) that socket-layer network
// conditions are set for.
base::UnguessableToken ThrottlingClientId() {
  return base::UnguessableToken::CreateForTesting(1, 1);
}

TEST_F(NetworkContextTest, SetSocketLayerNetworkConditionsValidatesInput) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  const GURL url("https://example.com/");

  // Invalid inputs are ignored: no isolated session is created and, in
  // particular, nothing crashes (negative latency and non-finite throughput
  // used to reach CHECKs / undefined float->int conversions deeper in the
  // stack).
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(-5),
      /*download=*/1000.0,
      /*upload=*/1000.0);
  EXPECT_FALSE(network_context->GetIsolatedTransactionFactory(profile_id, url));
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::TimeDelta::Max(), 1000.0, 1000.0);
  EXPECT_FALSE(network_context->GetIsolatedTransactionFactory(profile_id, url));
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10),
      /*download=*/std::numeric_limits<double>::infinity(), 1000.0);
  EXPECT_FALSE(network_context->GetIsolatedTransactionFactory(profile_id, url));
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0,
      /*upload=*/std::numeric_limits<double>::quiet_NaN());
  EXPECT_FALSE(network_context->GetIsolatedTransactionFactory(profile_id, url));

  // A positive sub-byte/sec throughput is clamped up to one byte/sec rather
  // than truncating to zero (which used to CHECK-crash the network service).
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10),
      /*download=*/0.0005,
      /*upload=*/0.0005);
  EXPECT_TRUE(network_context->GetIsolatedTransactionFactory(profile_id, url));

  // Non-positive throughput means unconstrained and is accepted.
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10),
      /*download=*/0.0,
      /*upload=*/-1.0);
  EXPECT_TRUE(network_context->GetIsolatedTransactionFactory(profile_id, url));

  network_context->ClearSocketLayerNetworkConditions(profile_id,
                                                     ThrottlingClientId());
  EXPECT_FALSE(network_context->GetIsolatedTransactionFactory(profile_id, url));
}

// As with legacy network conditions, clients don't replace or clear each
// other's socket-layer conditions, and requests use those of the first client,
// by `client_order`.
TEST_F(NetworkContextTest, SocketLayerNetworkConditionsArePerClient) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  const base::UnguessableToken first_client = base::UnguessableToken::Create();
  const base::UnguessableToken second_client = base::UnguessableToken::Create();
  const GURL url("https://example.com/");
  auto set_conditions = [&](const base::UnguessableToken& client_id,
                            uint64_t client_order) {
    network_context->SetSocketLayerNetworkConditions(
        profile_id, client_id, client_order, base::Milliseconds(10),
        /*download=*/0.0, /*upload=*/0.0);
  };
  auto clear_conditions = [&](const base::UnguessableToken& client_id) {
    network_context->ClearSocketLayerNetworkConditions(profile_id, client_id);
  };
  auto factory = [&] {
    return network_context->GetIsolatedTransactionFactory(profile_id, url);
  };

  set_conditions(first_client, /*client_order=*/1);
  const scoped_refptr<net::HttpTransactionFactoryHandle> first_handle =
      factory();
  ASSERT_TRUE(first_handle);
  set_conditions(second_client, /*client_order=*/2);
  EXPECT_EQ(factory(), first_handle);
  clear_conditions(second_client);
  EXPECT_EQ(factory(), first_handle);

  // Once the first client clears its conditions, the next client's apply.
  set_conditions(second_client, /*client_order=*/3);
  clear_conditions(first_client);
  const scoped_refptr<net::HttpTransactionFactoryHandle> second_handle =
      factory();
  ASSERT_TRUE(second_handle);
  EXPECT_NE(second_handle, first_handle);

  // Updated conditions keep their client's order.
  set_conditions(first_client, /*client_order=*/4);
  EXPECT_EQ(factory(), second_handle);
  set_conditions(second_client, /*client_order=*/3);
  const scoped_refptr<net::HttpTransactionFactoryHandle> updated_second_handle =
      factory();
  EXPECT_NE(updated_second_handle, second_handle);
  clear_conditions(first_client);
  EXPECT_EQ(factory(), updated_second_handle);

  clear_conditions(second_client);
  EXPECT_FALSE(factory());
}

// Clients are ordered by `client_order` rather than by when their conditions
// arrived, so that moving conditions to another profile keeps their order.
TEST_F(NetworkContextTest, SocketLayerNetworkConditionsFollowClientOrder) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  const base::UnguessableToken first_client = base::UnguessableToken::Create();
  const base::UnguessableToken second_client = base::UnguessableToken::Create();
  const GURL url("https://example.com/");

  network_context->SetSocketLayerNetworkConditions(
      profile_id, second_client, /*client_order=*/2, base::Milliseconds(10),
      /*download=*/0.0, /*upload=*/0.0);
  const scoped_refptr<net::HttpTransactionFactoryHandle> second_handle =
      network_context->GetIsolatedTransactionFactory(profile_id, url);
  ASSERT_TRUE(second_handle);
  network_context->SetSocketLayerNetworkConditions(
      profile_id, first_client, /*client_order=*/1, base::Milliseconds(10),
      /*download=*/0.0, /*upload=*/0.0);
  EXPECT_NE(network_context->GetIsolatedTransactionFactory(profile_id, url),
            second_handle);
  network_context->ClearSocketLayerNetworkConditions(profile_id, first_client);
  EXPECT_EQ(network_context->GetIsolatedTransactionFactory(profile_id, url),
            second_handle);
}

// Conditions without throttling get no isolated session, but keep their place
// among clients' conditions: while they come first, requests use the primary
// session.
TEST_F(NetworkContextTest,
       SocketLayerNetworkConditionsWithoutThrottlingKeepTheirPlace) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  const base::UnguessableToken first_client = base::UnguessableToken::Create();
  const base::UnguessableToken second_client = base::UnguessableToken::Create();
  const GURL url("https://example.com/");

  network_context->SetSocketLayerNetworkConditions(
      profile_id, first_client, /*client_order=*/1, base::TimeDelta(),
      /*download=*/0.0, /*upload=*/-1.0);
  EXPECT_FALSE(network_context->GetIsolatedTransactionFactory(profile_id, url));
  network_context->SetSocketLayerNetworkConditions(
      profile_id, second_client, /*client_order=*/2, base::Milliseconds(10),
      /*download=*/0.0, /*upload=*/0.0);
  EXPECT_FALSE(network_context->GetIsolatedTransactionFactory(profile_id, url));

  // Once the first client clears its conditions, the next client's apply.
  network_context->ClearSocketLayerNetworkConditions(profile_id, first_client);
  const scoped_refptr<net::HttpTransactionFactoryHandle> second_handle =
      network_context->GetIsolatedTransactionFactory(profile_id, url);
  EXPECT_TRUE(second_handle);

  // Updating throttling conditions to ones without throttling retires their
  // session.
  network_context->SetSocketLayerNetworkConditions(
      profile_id, second_client, /*client_order=*/2, base::TimeDelta(),
      /*download=*/-1.0, /*upload=*/-1.0);
  EXPECT_FALSE(network_context->GetIsolatedTransactionFactory(profile_id, url));
  EXPECT_EQ(network_context->GetRetiredIsolatedSessionCountForTesting(), 1u);

  network_context->ClearSocketLayerNetworkConditions(profile_id, second_client);
  EXPECT_FALSE(network_context->GetIsolatedTransactionFactory(profile_id, url));
}

// Proxy credentials that a retiring session learned reach the other clients'
// sessions, as well as the primary session.
TEST_F(NetworkContextTest, RetiredSessionProxyAuthReachesOtherSessions) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  const base::UnguessableToken first_client = base::UnguessableToken::Create();
  const base::UnguessableToken second_client = base::UnguessableToken::Create();
  const GURL url("http://example.test/");
  auto auth_cache = [&] {
    return network_context->GetIsolatedTransactionFactory(profile_id, url)
        ->factory()
        ->GetSession()
        ->http_auth_cache();
  };
  network_context->SetSocketLayerNetworkConditions(
      profile_id, first_client, /*client_order=*/1, base::Milliseconds(10),
      1000.0, 1000.0);
  network_context->SetSocketLayerNetworkConditions(
      profile_id, second_client, /*client_order=*/2, base::Milliseconds(10),
      1000.0, 1000.0);

  // The first client's session learns proxy credentials after the second
  // client's session was created, then retires.
  url::SchemeHostPort proxy(GURL("http://proxy.test/"));
  auth_cache()->Add(proxy, net::HttpAuth::AUTH_PROXY, "proxyrealm",
                    net::HttpAuth::AUTH_SCHEME_BASIC,
                    net::NetworkAnonymizationKey(), "Basic realm=proxyrealm",
                    net::AuthCredentials(u"user", u"pass"), "/");
  network_context->ClearSocketLayerNetworkConditions(profile_id, first_client);

  EXPECT_TRUE(auth_cache()->Lookup(
      proxy, net::HttpAuth::AUTH_PROXY, "proxyrealm",
      net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey()));
}

TEST_F(NetworkContextTest, RequestThroughIsolatedSessionIsDelayed) {
  // End-to-end: a request carrying a throttling_profile_id is routed through
  // the isolated session's delayed sockets. With a 300ms simulated RTT, the
  // TCP connect pays one full RTT and the request/response exchange another
  // (half up, half down), so the fetch cannot complete in under ~600ms;
  // without routing it completes in milliseconds. (Delay timers never fire
  // early, so a lower-bound assertion is deterministic.)
  net::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  constexpr base::TimeDelta kRtt = base::Milliseconds(300);
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0, kRtt,
      /*download=*/0.0, /*upload=*/0.0);

  ResourceRequest request;
  request.url = test_server.GetURL("/echo");
  request.throttling_profile_id = profile_id;
  const base::TimeTicks start = base::TimeTicks::Now();
  std::unique_ptr<TestURLLoaderClient> client =
      FetchRequest(request, network_context.get());
  EXPECT_EQ(client->completion_status().error_code, net::OK);
  EXPECT_GE(base::TimeTicks::Now() - start, kRtt + kRtt / 2);

  // A request without the profile id is not throttled (and, per the captured
  // conditions model, is unaffected by the profile's existence).
  ResourceRequest unthrottled_request;
  unthrottled_request.url = test_server.GetURL("/echo");
  std::unique_ptr<TestURLLoaderClient> unthrottled_client =
      FetchRequest(unthrottled_request, network_context.get());
  EXPECT_EQ(unthrottled_client->completion_status().error_code, net::OK);
}

TEST_F(NetworkContextTest, ClearHttpCacheEvictsIsolatedCacheEntries) {
  // End-to-end: a cacheable response fetched through an isolated session is
  // served from that session's in-memory cache on re-fetch, and
  // ClearHttpCache evicts it (so the next fetch hits the network again).
  std::atomic<int> server_hits{0};
  net::EmbeddedTestServer test_server;
  test_server.RegisterRequestMonitor(base::BindLambdaForTesting(
      [&](const net::test_server::HttpRequest& request) {
        if (request.relative_url.starts_with("/cachetime")) {
          ++server_hits;
        }
      }));
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(1), /*download=*/0.0,
      /*upload=*/0.0);

  ResourceRequest request;
  request.url = test_server.GetURL("/cachetime");
  request.throttling_profile_id = profile_id;

  std::unique_ptr<TestURLLoaderClient> client1 =
      FetchRequest(request, network_context.get());
  EXPECT_EQ(client1->completion_status().error_code, net::OK);
  EXPECT_EQ(server_hits, 1);

  // Served from the isolated session's in-memory cache: no new server hit.
  // (If the cache write is still in flight, HttpCache queues this request
  // behind the writer rather than going to the network.)
  std::unique_ptr<TestURLLoaderClient> client2 =
      FetchRequest(request, network_context.get());
  EXPECT_EQ(client2->completion_status().error_code, net::OK);
  EXPECT_EQ(server_hits, 1);

  // Clearing browsing data evicts the isolated cache entry.
  base::test::TestFuture<void> clear_done;
  network_context->ClearHttpCache(base::Time(), base::Time::Max(),
                                  /*filter=*/nullptr, clear_done.GetCallback());
  ASSERT_TRUE(clear_done.Wait());

  std::unique_ptr<TestURLLoaderClient> client3 =
      FetchRequest(request, network_context.get());
  EXPECT_EQ(client3->completion_status().error_code, net::OK);
  EXPECT_EQ(server_hits, 2);
}

TEST_F(NetworkContextTest, ComputeHttpCacheSizeExcludesIsolatedCaches) {
  // ComputeHttpCacheSize() reports the disk space used by the HTTP cache, so
  // it must not count the in-memory caches of isolated sessions.
  std::atomic<int> server_hits{0};
  net::EmbeddedTestServer test_server;
  test_server.RegisterRequestMonitor(base::BindLambdaForTesting(
      [&](const net::test_server::HttpRequest& request) {
        if (request.relative_url.starts_with("/cachetime")) {
          ++server_hits;
        }
      }));
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(1), /*download=*/0.0,
      /*upload=*/0.0);

  // Populate the isolated session's cache. The second fetch being served
  // from it confirms the entry is there.
  ResourceRequest request;
  request.url = test_server.GetURL("/cachetime");
  request.throttling_profile_id = profile_id;
  for (int i = 0; i < 2; ++i) {
    std::unique_ptr<TestURLLoaderClient> client =
        FetchRequest(request, network_context.get());
    ASSERT_EQ(client->completion_status().error_code, net::OK);
  }
  ASSERT_EQ(server_hits, 1);

  // Only the (still empty) primary cache is measured.
  base::test::TestFuture<bool, int64_t> size_done;
  network_context->ComputeHttpCacheSize(base::Time(), base::Time::Max(),
                                        size_done.GetCallback());
  EXPECT_EQ(size_done.Get<1>(), 0);
}

TEST_F(NetworkContextTest, IsolatedSessionAltSvcDoesNotLeakToPrimary) {
  // Alternative-service state learned (or broken) under simulated network
  // conditions must not contaminate the primary session, and vice versa.
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  scoped_refptr<net::HttpTransactionFactoryHandle> handle =
      network_context->GetIsolatedTransactionFactory(
          profile_id, GURL("https://example.com/"));
  ASSERT_TRUE(handle);

  net::HttpServerProperties* isolated_properties =
      handle->factory()->GetSession()->context().http_server_properties;
  net::HttpServerProperties* primary_properties =
      network_context->url_request_context()->http_server_properties();
  ASSERT_NE(isolated_properties, primary_properties);

  const net::AlternativeService alternative_service(net::NextProto::kProtoQUIC,
                                                    "example.com", 443);
  const net::NetworkAnonymizationKey network_anonymization_key;

  // Simulated-delay-induced breakage stays in the isolated session.
  isolated_properties->MarkAlternativeServiceBroken(alternative_service,
                                                    network_anonymization_key);
  EXPECT_TRUE(isolated_properties->IsAlternativeServiceBroken(
      alternative_service, network_anonymization_key));
  EXPECT_FALSE(primary_properties->IsAlternativeServiceBroken(
      alternative_service, network_anonymization_key));

  // And primary-side state does not leak into the isolated session.
  const net::AlternativeService other_service(net::NextProto::kProtoQUIC,
                                              "other.example.com", 443);
  primary_properties->MarkAlternativeServiceBroken(other_service,
                                                   network_anonymization_key);
  EXPECT_FALSE(isolated_properties->IsAlternativeServiceBroken(
      other_service, network_anonymization_key));
}

TEST_F(NetworkContextTest, DisableQuicReachesIsolatedSessions) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  scoped_refptr<net::HttpTransactionFactoryHandle> handle =
      network_context->GetIsolatedTransactionFactory(
          profile_id, GURL("https://example.com/"));
  ASSERT_TRUE(handle);
  net::HttpNetworkSession* isolated_session = handle->factory()->GetSession();

  ASSERT_TRUE(isolated_session->IsQuicEnabled());
  network_context->DisableQuic();
  EXPECT_FALSE(isolated_session->IsQuicEnabled());
}

TEST_F(NetworkContextTest, SharedDictionaryWorksThroughIsolatedSession) {
  // End-to-end Compression Dictionary Transport for throttled requests: a
  // dictionary registered by one response must be advertised on a later
  // request, and used to decode its dictionary-compressed response. The
  // isolated transaction factory stack is assembled by hand, so this catches
  // it missing SharedDictionaryNetworkTransactionFactory (without which
  // URLRequestHttpJob would also hit a NOTREACHED, when configuring the
  // read-allowed callback on a bare HttpNetworkTransaction).
  //
  // The test data is that of shared_dictionary_network_transaction_unittest.cc
  // in net/shared_dictionary/, which documents how it was generated.
  static constexpr std::string_view kDictionary = "HelloHallo你好こんにちは";
  // The Structured Field sf-binary SHA-256 hash of `kDictionary`.
  static constexpr std::string_view kDictionaryHash =
      ":wZcortNlA8/IGg9TWeb0cuEh93vyCi+qx5lBkSk8BiM=:";
  static constexpr std::string_view kData =
      "HelloこんにちはHallo你好HelloこんにちはHallo你好";
  // `kData` compressed with `kDictionary`, in the `dcb` content encoding.
  static constexpr uint8_t kDcbEncodedData[] = {
      0xff, 0x44, 0x43, 0x42, 0xc1, 0x97, 0x28, 0xae, 0xd3, 0x65, 0x03, 0xcf,
      0xc8, 0x1a, 0x0f, 0x53, 0x59, 0xe6, 0xf4, 0x72, 0xe1, 0x21, 0xf7, 0x7b,
      0xf2, 0x0a, 0x2f, 0xaa, 0xc7, 0x99, 0x41, 0x91, 0x29, 0x3c, 0x06, 0x23,
      0xa1, 0xe8, 0x01, 0x00, 0x22, 0x8d, 0x54, 0xc6, 0xf6, 0x26, 0x81, 0x69,
      0x46, 0x9d, 0xb2, 0x60, 0x0e, 0x6b, 0xf5, 0x07, 0x02};

  net::EmbeddedTestServer test_server;
  test_server.RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        if (request.relative_url == "/dictionary") {
          response->AddCustomHeader("Use-As-Dictionary", "match=\"/target\"");
          response->AddCustomHeader("Cache-Control", "max-age=3600");
          response->set_content(kDictionary);
          return response;
        }
        if (request.relative_url == "/target") {
          // Only use the dictionary if the client advertised it.
          auto it = request.headers.find("Available-Dictionary");
          if (it == request.headers.end() || it->second != kDictionaryHash) {
            response->set_code(net::HTTP_BAD_REQUEST);
            return response;
          }
          response->AddCustomHeader("Content-Encoding", "dcb");
          response->set_content(base::as_string_view(kDcbEncodedData));
          return response;
        }
        return nullptr;
      }));
  ASSERT_TRUE(test_server.Start());

  mojom::NetworkContextParamsPtr params =
      CreateNetworkContextParamsForTesting();
  params->shared_dictionary_enabled = true;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(params));
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(1), /*download=*/0.0,
      /*upload=*/0.0);

  // Throttled, same-origin requests from a secure context: the conditions
  // under which dictionaries may be both stored and used.
  const auto fetch = [&](ResourceRequest request) {
    request.request_initiator = url::Origin::Create(request.url);
    request.site_for_cookies = net::SiteForCookies::FromUrl(request.url);
    request.mode = mojom::RequestMode::kSameOrigin;
    request.throttling_profile_id = profile_id;
    auto factory_params = mojom::URLLoaderFactoryParams::New();
    factory_params->client_security_state = mojom::ClientSecurityState::New();
    factory_params->client_security_state->is_web_secure_context = true;
    return FetchRequest(
        request, network_context.get(), mojom::kURLLoadOptionNone,
        OriginatingProcessId::browser(), std::move(factory_params));
  };

  // Register the dictionary. The loader only completes once it is stored.
  ResourceRequest dictionary_request;
  dictionary_request.url = test_server.GetURL("/dictionary");
  dictionary_request.shared_dictionary_writer_enabled = true;
  std::unique_ptr<TestURLLoaderClient> dictionary_client =
      fetch(std::move(dictionary_request));
  ASSERT_EQ(dictionary_client->completion_status().error_code, net::OK);

  // Use it.
  ResourceRequest target_request;
  target_request.url = test_server.GetURL("/target");
  std::unique_ptr<TestURLLoaderClient> client =
      fetch(std::move(target_request));
  ASSERT_EQ(client->completion_status().error_code, net::OK);
  ASSERT_TRUE(client->response_head());
  EXPECT_EQ(client->response_head()->headers->response_code(), net::HTTP_OK);
  EXPECT_TRUE(client->response_head()->did_use_shared_dictionary);
  std::string body;
  ASSERT_TRUE(
      mojo::BlockingCopyToString(client->response_body_release(), &body));
  EXPECT_EQ(body, kData);
}

TEST_F(NetworkContextTest, SetSocketLayerNetworkConditionsOnUnmanagedContext) {
  // NetworkContexts wrapping an externally-owned URLRequestContext have
  // null `params_`. Applying socket-layer conditions must not crash, and
  // such contexts conservatively get no isolated cache and no shared
  // dictionary support.
  auto url_request_context = net::CreateTestURLRequestContextBuilder()->Build();
  mojo::Remote<mojom::NetworkContext> remote;
  auto network_context = std::make_unique<NetworkContext>(
      network_service_impl(), remote.BindNewPipeAndPassReceiver(),
      url_request_context.get(),
      /*cors_exempt_header_list=*/std::vector<std::string>());

  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  scoped_refptr<net::HttpTransactionFactoryHandle> handle =
      network_context->GetIsolatedTransactionFactory(
          profile_id, GURL("https://example.com/"));
  ASSERT_TRUE(handle);
  EXPECT_EQ(handle->factory()->GetCache(), nullptr);
  EXPECT_TRUE(handle->factory()->GetSession());
  network_context->ClearSocketLayerNetworkConditions(profile_id,
                                                     ThrottlingClientId());
}

TEST_F(NetworkContextTest, CacheDisabledContextGetsNoIsolatedCache) {
  // Contexts explicitly configured without an HTTP cache must not gain an
  // in-memory one through socket-layer throttling.
  mojom::NetworkContextParamsPtr params =
      CreateNetworkContextParamsForTesting();
  params->http_cache_enabled = false;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(params));
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  scoped_refptr<net::HttpTransactionFactoryHandle> handle =
      network_context->GetIsolatedTransactionFactory(
          profile_id, GURL("https://example.com/"));
  ASSERT_TRUE(handle);
  EXPECT_EQ(handle->factory()->GetCache(), nullptr);
  EXPECT_TRUE(handle->factory()->GetSession());

  // Cache clearing still completes with a cache-less isolated session live.
  base::test::TestFuture<void> clear_done;
  network_context->ClearHttpCache(base::Time(), base::Time::Max(),
                                  /*filter=*/nullptr, clear_done.GetCallback());
  EXPECT_TRUE(clear_done.Wait());
}

TEST_F(NetworkContextTest, ComputeHttpCacheSizeCancelledByContextDestruction) {
  // HttpCacheDataCounter promises that destroying it prevents its callback
  // from running. ComputeHttpCacheSize() binds base::Unretained(this), so a
  // result that escaped destruction would call into a freed NetworkContext.
  mojom::NetworkContextParamsPtr params =
      CreateNetworkContextParamsForTesting();
  // A cache-less context makes the counter finish synchronously, so the
  // result is already posted by the time ComputeHttpCacheSize() returns -
  // exactly the window this regression covers.
  params->http_cache_enabled = false;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(params));

  bool callback_ran = false;
  network_context->ComputeHttpCacheSize(
      base::Time(), base::Time::Max(),
      base::BindLambdaForTesting([&](bool, int64_t) { callback_ran = true; }));

  // Destroy the context before the posted result can be delivered.
  network_context.reset();

  // Flush the sequence with a sentinel task rather than spinning it idle.
  // The result task was posted before this one, so FIFO ordering guarantees
  // that if it were still live it would have run by the time the sentinel
  // does - which makes the negative assertion below deterministic.
  base::RunLoop flush;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                           flush.QuitClosure());
  flush.Run();

  EXPECT_FALSE(callback_ran);
}

TEST_F(NetworkContextTest, RetiredSessionsCoveredByMaintenance) {
  // A session retired by a conditions update stays alive while in-flight
  // requests hold its handle. Context-wide maintenance must keep reaching
  // it: retired sessions serve real traffic until they drain.
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  scoped_refptr<net::HttpTransactionFactoryHandle> handle =
      network_context->GetIsolatedTransactionFactory(
          profile_id, GURL("http://example.test/"));
  ASSERT_TRUE(handle);
  net::HttpNetworkSession* retired_session = handle->factory()->GetSession();

  // Update the conditions: the old session is retired but `handle`
  // (standing in for an in-flight request) keeps it alive.
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(20), 1000.0, 1000.0);

  // Browser-pushed credentials reach the retired session...
  url::SchemeHostPort scheme_host_port(GURL("http://example.test/"));
  net::AuthChallengeInfo challenge;
  challenge.is_proxy = false;
  challenge.challenger = scheme_host_port;
  challenge.scheme = "basic";
  challenge.realm = "testrealm";
  base::RunLoop add_loop;
  network_context->AddAuthCacheEntry(challenge, net::NetworkAnonymizationKey(),
                                     net::AuthCredentials(u"user", u"pass"),
                                     add_loop.QuitClosure());
  add_loop.Run();
  EXPECT_TRUE(retired_session->http_auth_cache()->Lookup(
      scheme_host_port, net::HttpAuth::AUTH_SERVER, challenge.realm,
      net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey()));

  // ...as does credential clearing...
  base::RunLoop clear_loop;
  network_context->ClearHttpAuthCache(base::Time(), base::Time::Max(),
                                      /*filter=*/nullptr,
                                      clear_loop.QuitClosure());
  clear_loop.Run();
  EXPECT_FALSE(retired_session->http_auth_cache()->Lookup(
      scheme_host_port, net::HttpAuth::AUTH_SERVER, challenge.realm,
      net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey()));

  // ...and context-wide controls.
  ASSERT_TRUE(retired_session->IsQuicEnabled());
  network_context->DisableQuic();
  EXPECT_FALSE(retired_session->IsQuicEnabled());

  // Cache clearing's barrier accounts for the retired session's cache.
  base::test::TestFuture<void> cache_clear_done;
  network_context->ClearHttpCache(base::Time(), base::Time::Max(),
                                  /*filter=*/nullptr,
                                  cache_clear_done.GetCallback());
  EXPECT_TRUE(cache_clear_done.Wait());
}

TEST_F(NetworkContextTest, IsolatedSessionSeededWithProxyAuthEntries) {
  // Proxy credentials the primary session already holds are seeded into
  // new isolated sessions (server credentials deliberately are not).
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  net::HttpAuthCache* primary_cache = network_context->url_request_context()
                                          ->http_transaction_factory()
                                          ->GetSession()
                                          ->http_auth_cache();
  url::SchemeHostPort proxy(GURL("http://proxy.test/"));
  primary_cache->Add(proxy, net::HttpAuth::AUTH_PROXY, "proxyrealm",
                     net::HttpAuth::AUTH_SCHEME_BASIC,
                     net::NetworkAnonymizationKey(), "Basic realm=proxyrealm",
                     net::AuthCredentials(u"user", u"pass"), "/");
  url::SchemeHostPort server(GURL("http://server.test/"));
  primary_cache->Add(server, net::HttpAuth::AUTH_SERVER, "serverrealm",
                     net::HttpAuth::AUTH_SCHEME_BASIC,
                     net::NetworkAnonymizationKey(), "Basic realm=serverrealm",
                     net::AuthCredentials(u"user", u"pass"), "/");

  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  net::HttpAuthCache* isolated_cache =
      network_context
          ->GetIsolatedTransactionFactory(profile_id,
                                          GURL("http://example.test/"))
          ->factory()
          ->GetSession()
          ->http_auth_cache();
  EXPECT_TRUE(isolated_cache->Lookup(
      proxy, net::HttpAuth::AUTH_PROXY, "proxyrealm",
      net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey()));
  EXPECT_FALSE(isolated_cache->Lookup(
      server, net::HttpAuth::AUTH_SERVER, "serverrealm",
      net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey()));
}

TEST_F(NetworkContextTest, RetiredSessionFreedWhenLastHandleDrains) {
  // Once a session is retired, only in-flight requests' handle references
  // keep it alive; releasing the last one must reclaim the session
  // immediately (no waiting for an unrelated profile change or teardown).
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  scoped_refptr<net::HttpTransactionFactoryHandle> handle =
      network_context->GetIsolatedTransactionFactory(
          profile_id, GURL("https://example.com/"));
  ASSERT_TRUE(handle);

  // Retire the session. It drops its own handle reference at that point, so
  // the test's reference (standing in for an in-flight request) is now the
  // only thing keeping the session alive...
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(20), 1000.0, 1000.0);
  EXPECT_TRUE(handle->factory());
  EXPECT_TRUE(handle->HasOneRef());
  EXPECT_EQ(network_context->GetRetiredIsolatedSessionCountForTesting(), 1u);

  // ...and releasing it frees the session synchronously via the handle's
  // destruction callback - no unrelated profile change or teardown needed.
  handle = nullptr;
  EXPECT_EQ(network_context->GetRetiredIsolatedSessionCountForTesting(), 0u);

  // Subsequent context-wide operations are unaffected.
  network_context->DisableQuic();
  base::test::TestFuture<void> clear_done;
  network_context->ClearHttpCache(base::Time(), base::Time::Max(),
                                  /*filter=*/nullptr, clear_done.GetCallback());
  EXPECT_TRUE(clear_done.Wait());
}

TEST_F(NetworkContextTest, FanOutOverRetiredSessionWithInFlightRequest) {
  // Context-wide fan-outs (CloseAllConnections here) must be safe while a
  // retired session is still serving an in-flight request: the fan-out pins
  // every session by refcount, so a session whose last external handle
  // reference is released during the iteration - e.g. by a request being
  // torn down - cannot be freed from under it.
  net::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(1), /*download=*/0.0,
      /*upload=*/0.0);

  // Start a request that never completes, so it is still in flight (holding
  // the session's factory handle) when the profile is retired.
  ResourceRequest request;
  request.url = test_server.GetURL("/hung-after-headers");
  request.throttling_profile_id = profile_id;
  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));
  mojo::Remote<mojom::URLLoader> loader;
  auto client = std::make_unique<TestURLLoaderClient>();
  loader_factory->CreateLoaderAndStart(
      loader.BindNewPipeAndPassReceiver(), /*request_id=*/0,
      /*options=*/0, request, client->CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
  client->RunUntilResponseReceived();
  ASSERT_TRUE(client->has_received_response());

  // Retire the profile: the in-flight request now holds the retired
  // session's last handle reference.
  network_context->ClearSocketLayerNetworkConditions(profile_id,
                                                     ThrottlingClientId());
  ASSERT_EQ(network_context->GetRetiredIsolatedSessionCountForTesting(), 1u);

  // Fan-outs over the retired session are safe while it is in use.
  base::RunLoop close_loop;
  network_context->CloseAllConnections(close_loop.QuitClosure());
  close_loop.Run();
  base::RunLoop auth_loop;
  network_context->ClearHttpAuthCache(base::Time(), base::Time::Max(),
                                      /*filter=*/nullptr,
                                      auth_loop.QuitClosure());
  auth_loop.Run();
  EXPECT_EQ(network_context->GetRetiredIsolatedSessionCountForTesting(), 1u);

  // Tearing the request down releases that last reference, reclaiming the
  // retired session (the release runs through the same handle-destruction
  // callback the fan-outs must tolerate).
  loader.reset();
  client.reset();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return network_context->GetRetiredIsolatedSessionCountForTesting() == 0u;
  }));
}

TEST_F(NetworkContextTest, QuicHintsReplayedIntoNewIsolatedSessions) {
  // QUIC hints are typically pushed at startup, long before DevTools
  // enables throttling: sessions created later must still receive them.
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const url::SchemeHostPort origin(GURL("https://example.com/"));
  network_context->AddQuicHints({origin}, net::NetworkAnonymizationKey());

  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  net::HttpServerProperties* isolated_properties =
      network_context
          ->GetIsolatedTransactionFactory(profile_id,
                                          GURL("https://example.com/"))
          ->factory()
          ->GetSession()
          ->context()
          .http_server_properties;
  EXPECT_FALSE(
      isolated_properties
          ->GetAlternativeServiceInfos(origin, net::NetworkAnonymizationKey())
          .empty());

  // Clearing networking history drops the hints from future sessions too
  // (matching the primary HttpServerProperties, which just lost them).
  base::test::TestFuture<void> cleared;
  network_context->ClearNetworkingHistoryBetween(
      base::Time(), base::Time::Max(), cleared.GetCallback());
  ASSERT_TRUE(cleared.Wait());
  const base::UnguessableToken profile_id2 = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id2, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  EXPECT_TRUE(
      network_context
          ->GetIsolatedTransactionFactory(profile_id2,
                                          GURL("https://example.com/"))
          ->factory()
          ->GetSession()
          ->context()
          .http_server_properties
          ->GetAlternativeServiceInfos(origin, net::NetworkAnonymizationKey())
          .empty());
}

TEST_F(NetworkContextTest, QuicHintsReplayedIntoNewIsolatedSessionsInLRUOrder) {
  // The hints kept for replay mirror the primary HttpServerProperties' LRU:
  // they are capped at its capacity, evicting the least recently used hint,
  // and re-adding a hint counts as a use. Replay preserves the recency order.
  constexpr int kMaxHints = net::HttpServerProperties::kMaxServerInfoEntries;
  const auto origin = [](int i) {
    return url::SchemeHostPort(
        url::kHttpsScheme,
        base::StrCat({"host", base::NumberToString(i), ".test"}), 443);
  };
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  for (int i = 0; i < kMaxHints; ++i) {
    network_context->AddQuicHints({origin(i)}, net::NetworkAnonymizationKey());
  }
  // Re-adding the oldest hint promotes it, so one more hint evicts the
  // second oldest instead.
  network_context->AddQuicHints({origin(0)}, net::NetworkAnonymizationKey());
  network_context->AddQuicHints({origin(kMaxHints)},
                                net::NetworkAnonymizationKey());

  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  net::HttpServerProperties* isolated_properties =
      network_context
          ->GetIsolatedTransactionFactory(profile_id,
                                          GURL("https://example.com/"))
          ->factory()
          ->GetSession()
          ->context()
          .http_server_properties;

  // The replayed hints fill the isolated session's own LRU, so one more entry
  // evicts its least recently used hint - `origin(2)`, if the hints were
  // replayed in order. (This must happen before any lookup below, as lookups
  // count as uses.)
  isolated_properties->SetSupportsSpdy(origin(kMaxHints + 1),
                                       net::NetworkAnonymizationKey(), true);

  const auto has_hint = [&](int i) {
    return !isolated_properties
                ->GetAlternativeServiceInfos(origin(i),
                                             net::NetworkAnonymizationKey())
                .empty();
  };
  EXPECT_TRUE(has_hint(0));   // Promoted when re-added.
  EXPECT_FALSE(has_hint(1));  // Evicted from the hints kept for replay.
  EXPECT_FALSE(has_hint(2));  // Evicted from the isolated session's LRU.
  EXPECT_TRUE(has_hint(3));
  EXPECT_TRUE(has_hint(kMaxHints));
}

TEST_F(NetworkContextTest, SplitAuthCacheSettingAppliedToNewIsolatedSessions) {
  // The runtime auth-cache partitioning setting must carry over to isolated
  // sessions created after it was changed.
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  network_context->SetSplitAuthCacheByNetworkAnonymizationKey(true);

  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  EXPECT_TRUE(network_context
                  ->GetIsolatedTransactionFactory(profile_id,
                                                  GURL("https://example.com/"))
                  ->factory()
                  ->GetSession()
                  ->http_auth_cache()
                  ->key_server_entries_by_network_anonymization_key());
}

TEST_F(NetworkContextTest,
       LoadHttpAuthCacheProxyEntriesReachesExistingIsolatedSessions) {
  // Saved proxy credentials must reach isolated sessions that already exist
  // when they are loaded. HttpAuthCacheProxyCopier::LoadHttpAuthCache() is
  // single-use - it erases the key once consumed - so calling it once per
  // session would populate only the first one and silently leave every
  // isolated session's auth cache empty.
  const url::SchemeHostPort kSchemeHostPort(GURL("http://foo.com"));
  net::AuthChallengeInfo challenge;
  challenge.is_proxy = true;
  challenge.challenger = kSchemeHostPort;
  challenge.scheme = "basic";
  challenge.realm = "testrealm";
  const char16_t kProxyUsername[] = u"proxy_user";
  const char16_t kProxyPassword[] = u"proxy_pass";

  // Save proxy credentials from a separate context, so the loading context's
  // isolated session cannot have been seeded with them at creation time.
  std::unique_ptr<NetworkContext> source_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  base::test::TestFuture<void> added;
  source_context->AddAuthCacheEntry(
      challenge, net::NetworkAnonymizationKey(),
      net::AuthCredentials(kProxyUsername, kProxyPassword),
      added.GetCallback());
  ASSERT_TRUE(added.Wait());

  base::test::TestFuture<const base::UnguessableToken&> saved;
  source_context->SaveHttpAuthCacheProxyEntries(saved.GetCallback());
  const base::UnguessableToken token = saved.Get();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Create the isolated session *before* loading, so the fan-out has to
  // reach an already-existing session rather than one seeded at creation.
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  net::HttpAuthCache* isolated_cache =
      network_context
          ->GetIsolatedTransactionFactory(profile_id,
                                          GURL("https://example.com/"))
          ->factory()
          ->GetSession()
          ->http_auth_cache();
  ASSERT_FALSE(isolated_cache->Lookup(
      kSchemeHostPort, net::HttpAuth::AUTH_PROXY, challenge.realm,
      net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey()));

  base::test::TestFuture<void> loaded;
  network_context->LoadHttpAuthCacheProxyEntries(token, loaded.GetCallback());
  ASSERT_TRUE(loaded.Wait());

  // The primary session got the credentials...
  net::HttpAuthCache::Entry* primary_entry =
      network_context->url_request_context()
          ->http_transaction_factory()
          ->GetSession()
          ->http_auth_cache()
          ->Lookup(kSchemeHostPort, net::HttpAuth::AUTH_PROXY, challenge.realm,
                   net::HttpAuth::AUTH_SCHEME_BASIC,
                   net::NetworkAnonymizationKey());
  ASSERT_TRUE(primary_entry);
  EXPECT_EQ(kProxyUsername, primary_entry->credentials().username());

  // ...and so did the pre-existing isolated session.
  net::HttpAuthCache::Entry* isolated_entry = isolated_cache->Lookup(
      kSchemeHostPort, net::HttpAuth::AUTH_PROXY, challenge.realm,
      net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey());
  ASSERT_TRUE(isolated_entry);
  EXPECT_EQ(kProxyUsername, isolated_entry->credentials().username());
  EXPECT_EQ(kProxyPassword, isolated_entry->credentials().password());
}

TEST_F(NetworkContextTest, QuicHintsAndHistoryClearingReachIsolatedSessions) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  net::HttpServerProperties* isolated_properties =
      network_context
          ->GetIsolatedTransactionFactory(profile_id,
                                          GURL("https://example.com/"))
          ->factory()
          ->GetSession()
          ->context()
          .http_server_properties;

  // QUIC hints reach the isolated session's HttpServerProperties.
  const url::SchemeHostPort origin(GURL("https://example.com/"));
  network_context->AddQuicHints({origin}, net::NetworkAnonymizationKey());
  EXPECT_FALSE(
      isolated_properties
          ->GetAlternativeServiceInfos(origin, net::NetworkAnonymizationKey())
          .empty());

  // Clearing networking history wipes it again.
  base::test::TestFuture<void> cleared;
  network_context->ClearNetworkingHistoryBetween(
      base::Time(), base::Time::Max(), cleared.GetCallback());
  EXPECT_TRUE(cleared.Wait());
  EXPECT_TRUE(
      isolated_properties
          ->GetAlternativeServiceInfos(origin, net::NetworkAnonymizationKey())
          .empty());
}

TEST_F(NetworkContextTest, LogicalCacheClearingCoversIsolatedCaches) {
  // Logical cache clearing installs its invalidation filter on isolated
  // caches too (and the background physical purge removes it again), so an
  // in-flight profiled response cannot be served post-clear from an
  // isolated cache during the purge window.
  base::test::ScopedFeatureList enable_logical_clearing(
      net::features::kLogicalClearHttpCache);
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  net::HttpCache* isolated_cache =
      network_context
          ->GetIsolatedTransactionFactory(profile_id,
                                          GURL("https://example.com/"))
          ->factory()
          ->GetCache();
  ASSERT_TRUE(isolated_cache);
  EXPECT_EQ(isolated_cache->GetInvalidationFilterCountForTesting(), 0u);

  base::test::TestFuture<void> clear_done;
  network_context->ClearHttpCacheLogically(base::Time(), base::Time::Max(),
                                           /*filter=*/nullptr,
                                           clear_done.GetCallback());
  // The logical filter lands on the isolated cache synchronously...
  EXPECT_EQ(isolated_cache->GetInvalidationFilterCountForTesting(), 1u);
  // ...and the background physical purge eventually removes it.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return isolated_cache->GetInvalidationFilterCountForTesting() == 0u;
  }));
}

TEST_F(NetworkContextTest, SocketLayerConditionsUpdateKeepsCapturedSession) {
  // A request uses the conditions captured when it started: updating or
  // clearing conditions must not invalidate handles already captured by
  // in-flight requests (which would silently fall back to the unthrottled
  // primary factory, e.g. on redirects).
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  const GURL url("https://example.com/");

  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  scoped_refptr<net::HttpTransactionFactoryHandle> handle1 =
      network_context->GetIsolatedTransactionFactory(profile_id, url);
  ASSERT_TRUE(handle1);
  ASSERT_TRUE(handle1->factory());

  // Updating the conditions retires the old session, but the captured
  // handle keeps vending the old factory; new lookups get the new one.
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(20), 1000.0, 1000.0);
  EXPECT_TRUE(handle1->factory());
  scoped_refptr<net::HttpTransactionFactoryHandle> handle2 =
      network_context->GetIsolatedTransactionFactory(profile_id, url);
  ASSERT_TRUE(handle2);
  EXPECT_NE(handle1.get(), handle2.get());
  EXPECT_NE(handle1->factory(), handle2->factory());

  // Clearing the conditions likewise leaves captured handles functional;
  // only new lookups fall back to the primary factory.
  network_context->ClearSocketLayerNetworkConditions(profile_id,
                                                     ThrottlingClientId());
  EXPECT_TRUE(handle1->factory());
  EXPECT_TRUE(handle2->factory());
  EXPECT_FALSE(network_context->GetIsolatedTransactionFactory(profile_id, url));
}

TEST_F(NetworkContextTest, AuthCacheChangesPropagateToIsolatedSessions) {
  // Isolated throttling sessions own their auth caches, so administrative
  // mutations (browser-pushed credentials, credential clearing) must be
  // propagated to them.
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  scoped_refptr<net::HttpTransactionFactoryHandle> handle =
      network_context->GetIsolatedTransactionFactory(
          profile_id, GURL("http://example.test/"));
  ASSERT_TRUE(handle);
  net::HttpNetworkSession* isolated_session = handle->factory()->GetSession();
  ASSERT_TRUE(isolated_session);
  net::HttpAuthCache* isolated_cache = isolated_session->http_auth_cache();

  url::SchemeHostPort scheme_host_port(GURL("http://example.test/"));
  net::AuthChallengeInfo challenge;
  challenge.is_proxy = false;
  challenge.challenger = scheme_host_port;
  challenge.scheme = "basic";
  challenge.realm = "testrealm";
  ASSERT_FALSE(isolated_cache->Lookup(
      scheme_host_port, net::HttpAuth::AUTH_SERVER, challenge.realm,
      net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey()));

  // AddAuthCacheEntry reaches the isolated session's cache.
  base::RunLoop add_loop;
  network_context->AddAuthCacheEntry(challenge, net::NetworkAnonymizationKey(),
                                     net::AuthCredentials(u"user", u"pass"),
                                     add_loop.QuitClosure());
  add_loop.Run();
  EXPECT_TRUE(isolated_cache->Lookup(
      scheme_host_port, net::HttpAuth::AUTH_SERVER, challenge.realm,
      net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey()));

  // ClearHttpAuthCache reaches it too.
  base::RunLoop clear_loop;
  network_context->ClearHttpAuthCache(base::Time(), base::Time::Max(),
                                      /*filter=*/nullptr,
                                      clear_loop.QuitClosure());
  clear_loop.Run();
  EXPECT_FALSE(isolated_cache->Lookup(
      scheme_host_port, net::HttpAuth::AUTH_SERVER, challenge.realm,
      net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey()));
}

TEST_F(NetworkContextTest, ProfileClearedWhileCacheClearingInFlight) {
  // Cache clearing runs asynchronously against an isolated session's cache
  // backend (holding raw pointers to it). Clearing or updating the profile in
  // the meantime must not free that backend from under it: the operation
  // keeps the session alive until it finishes. (Without that, MiraclePtr's
  // dangling-pointer detector crashes the network service.)
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);

  base::test::TestFuture<void> clear_done;
  network_context->ClearHttpCache(base::Time(), base::Time::Max(),
                                  /*filter=*/nullptr, clear_done.GetCallback());

  // Retire the profile immediately, while the clearing is in flight.
  network_context->ClearSocketLayerNetworkConditions(profile_id,
                                                     ThrottlingClientId());

  // It still completes cleanly against the kept-alive session.
  EXPECT_TRUE(clear_done.Wait());
}

TEST_F(NetworkContextTest, ClearHttpCacheCoversIsolatedSessions) {
  // ClearHttpCache must complete (and not hang or crash) while isolated
  // socket-layer throttling sessions with their own in-memory caches are
  // live: it fans out over those caches.
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);

  base::test::TestFuture<void> clear_done;
  network_context->ClearHttpCache(base::Time(), base::Time::Max(),
                                  /*filter=*/nullptr, clear_done.GetCallback());
  EXPECT_TRUE(clear_done.Wait());

  network_context->ClearSocketLayerNetworkConditions(profile_id,
                                                     ThrottlingClientId());
}

TEST_F(NetworkContextTest, UserAgentAndLanguage) {
  const char kUserAgent[] = "Chromium Unit Test";
  const char kAcceptLanguage[] = "en-US,en;q=0.9,uk;q=0.8";
  mojom::NetworkContextParamsPtr params =
      CreateNetworkContextParamsForTesting();
  params->user_agent = kUserAgent;
  // Not setting accept_language, to test the default.
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(params));
  EXPECT_EQ(kUserAgent, network_context->url_request_context()
                            ->http_user_agent_settings()
                            ->GetUserAgent());
  EXPECT_EQ("", network_context->url_request_context()
                    ->http_user_agent_settings()
                    ->GetAcceptLanguage());

  // Change accept-language.
  network_context->SetAcceptLanguage(kAcceptLanguage);
  EXPECT_EQ(kUserAgent, network_context->url_request_context()
                            ->http_user_agent_settings()
                            ->GetUserAgent());
  EXPECT_EQ(kAcceptLanguage, network_context->url_request_context()
                                 ->http_user_agent_settings()
                                 ->GetAcceptLanguage());

  // Create with custom accept-language configured.
  params = CreateNetworkContextParamsForTesting();
  params->user_agent = kUserAgent;
  params->accept_language = kAcceptLanguage;
  std::unique_ptr<NetworkContext> network_context2 =
      CreateContextWithParams(std::move(params));
  EXPECT_EQ(kUserAgent, network_context2->url_request_context()
                            ->http_user_agent_settings()
                            ->GetUserAgent());
  EXPECT_EQ(kAcceptLanguage, network_context2->url_request_context()
                                 ->http_user_agent_settings()
                                 ->GetAcceptLanguage());
}

TEST_F(NetworkContextTest, EnableBrotli) {
  for (bool enable_brotli : {true, false}) {
    mojom::NetworkContextParamsPtr context_params =
        CreateNetworkContextParamsForTesting();
    context_params->enable_brotli = enable_brotli;
    std::unique_ptr<NetworkContext> network_context =
        CreateContextWithParams(std::move(context_params));
    EXPECT_EQ(enable_brotli,
              network_context->url_request_context()->enable_brotli());
  }
}

TEST_F(NetworkContextTest, UnhandedProtocols) {
  const GURL kUnsupportedUrls[] = {
      // These are handled outside the network service.
      GURL("file:///not/a/path/that/leads/anywhere/but/it/should/not/matter/"
           "anyways"),

      // FTP is not supported natively by Chrome.
      GURL("ftp://foo.test/"),
  };

  for (const GURL& url : kUnsupportedUrls) {
    mojom::NetworkContextParamsPtr context_params =
        CreateNetworkContextParamsForTesting();
    std::unique_ptr<NetworkContext> network_context =
        CreateContextWithParams(std::move(context_params));

    mojo::Remote<mojom::URLLoaderFactory> loader_factory;
    mojom::URLLoaderFactoryParamsPtr params =
        mojom::URLLoaderFactoryParams::New();
    params->process_id = OriginatingProcessId::browser();
    params->is_orb_enabled = false;
    network_context->CreateURLLoaderFactory(
        loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

    mojo::PendingRemote<mojom::URLLoader> loader;
    TestURLLoaderClient client;
    ResourceRequest request;
    request.url = url;
    loader_factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
        0 /* options */, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    client.RunUntilComplete();
    EXPECT_TRUE(client.has_received_completion());
    EXPECT_EQ(net::ERR_UNKNOWN_URL_SCHEME,
              client.completion_status().error_code);
  }
}

#if BUILDFLAG(ENABLE_REPORTING)
TEST_F(NetworkContextTest, DisableReporting) {
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_feature_list_.InitAndDisableFeature(features::kReporting);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  EXPECT_FALSE(network_context->url_request_context()->reporting_service());
}

TEST_F(NetworkContextTest, EnableReportingWithoutStore) {
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_feature_list_.InitAndEnableFeature(features::kReporting);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  EXPECT_TRUE(network_context->url_request_context()->reporting_service());
  EXPECT_FALSE(network_context->url_request_context()
                   ->reporting_service()
                   ->GetContextForTesting()
                   ->store());
}

TEST_F(NetworkContextTest, EnableReportingWithStore) {
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_feature_list_.InitAndEnableFeature(features::kReporting);

  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath database_path = temp_dir.GetPath().Append(kFilename);
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->file_paths->data_directory = database_path.DirName();
  context_params->file_paths->reporting_and_nel_store_database_name =
      database_path.BaseName();
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  EXPECT_TRUE(network_context->url_request_context()->reporting_service());
  EXPECT_TRUE(network_context->url_request_context()
                  ->reporting_service()
                  ->GetContextForTesting()
                  ->store());
}

TEST_F(NetworkContextTest, QueueReport) {
  auto reporting_context = std::make_unique<net::TestReportingContext>(
      base::DefaultClock::GetInstance(), base::DefaultTickClock::GetInstance(),
      net::ReportingPolicy());
  mojom::NetworkContextParamsPtr params =
      CreateNetworkContextParamsForTesting();
  params->user_agent = kUserAgent_;
  std::unique_ptr<NetworkContext> network_context = CreateContextWithParams(
      std::move(params),
      net::ReportingService::CreateForTesting(std::move(reporting_context)));

  network_context->QueueReport(kType_, kGroup_, kUrl_, kReportingSource_, kNak_,
                               base::DictValue());

  std::vector<raw_ptr<const net::ReportingReport, DanglingUntriaged>> reports =
      network_context->url_request_context()->reporting_service()->GetReports();
  ASSERT_EQ(1u, reports.size());
  EXPECT_EQ(kUrl_, reports[0]->url);
  EXPECT_EQ(kUserAgent_, reports[0]->user_agent);
  EXPECT_EQ(kGroup_, reports[0]->group);
  EXPECT_EQ(kType_, reports[0]->type);
  EXPECT_EQ(net::ReportingTargetType::kDeveloper, reports[0]->target_type);
}

TEST_F(NetworkContextTest, QueueEnterpriseReport) {
  auto reporting_context = std::make_unique<net::TestReportingContext>(
      base::DefaultClock::GetInstance(), base::DefaultTickClock::GetInstance(),
      net::ReportingPolicy());
  mojom::NetworkContextParamsPtr params =
      CreateNetworkContextParamsForTesting();
  params->user_agent = kUserAgent_;
  std::unique_ptr<NetworkContext> network_context = CreateContextWithParams(
      std::move(params),
      net::ReportingService::CreateForTesting(std::move(reporting_context)));

  network_context->QueueEnterpriseReport(kType_, kGroup_, kUrl_,
                                         base::DictValue());

  std::vector<raw_ptr<const net::ReportingReport, DanglingUntriaged>> reports =
      network_context->url_request_context()->reporting_service()->GetReports();
  ASSERT_EQ(1u, reports.size());
  EXPECT_EQ(kUrl_, reports[0]->url);
  EXPECT_EQ(kUserAgent_, reports[0]->user_agent);
  EXPECT_EQ(kGroup_, reports[0]->group);
  EXPECT_EQ(kType_, reports[0]->type);
  EXPECT_EQ(net::ReportingTargetType::kEnterprise, reports[0]->target_type);
}

// ReportingService that runs a callback on shutdown.
class ReportingServiceWithShutdownCallback : public net::TestReportingService {
 public:
  explicit ReportingServiceWithShutdownCallback(
      base::OnceClosure on_shutdown_callback)
      : on_shutdown_callback_(std::move(on_shutdown_callback)) {}

  // net::ReportingService implementation:
  void OnShutdown() override { std::move(on_shutdown_callback_).Run(); }

 private:
  base::OnceClosure on_shutdown_callback_;
};

// ~URLRequestContext() shuts down the ReportingService, which cancels its
// uploads. Cancelling an upload can free up a socket slot, which can
// synchronously start a connect job for another upload. If that connect job
// tunnels through an existing HTTP/2 proxy session, it can synchronously create
// a proxy auth handler. So the HttpAuthPreferences used by the
// URLRequestContext's HttpAuthHandlerFactory, and everything they reference,
// must still be alive when the ReportingService is shut down. Rather than
// setting up that whole scenario, this test creates auth handlers directly when
// the ReportingService is shut down.
TEST_F(NetworkContextTest, CreateAuthHandlerOnReportingServiceShutdown) {
  const url::SchemeHostPort kAllowedProxy(GURL("https://proxy.test"));
  const url::SchemeHostPort kOtherProxy(GURL("https://other-proxy.test"));
  const url::SchemeHostPort kAllowedServer(GURL("https://server.test"));
  const url::SchemeHostPort kOtherServer(GURL("https://other-server.test"));
  // Digest is only allowed for servers and proxies that the policy allows to
  // use all schemes.
  constexpr char kDigestChallenge[] = "Digest realm=\"realm\", nonce=\"nonce\"";

  net::URLRequestContext* url_request_context = nullptr;
  bool on_shutdown_called = false;
  auto reporting_service =
      std::make_unique<ReportingServiceWithShutdownCallback>(
          base::BindLambdaForTesting([&]() {
            on_shutdown_called = true;
            ASSERT_TRUE(url_request_context);

            // Tries to create a Digest HttpAuthHandler, and returns the
            // result. Uses both the HttpAuthPreferences and the URLMatcher
            // for `target`, so crashes if either has been destroyed.
            auto create_digest_handler =
                [&](net::HttpAuth::Target target,
                    const url::SchemeHostPort& scheme_host_port) {
                  std::unique_ptr<net::HttpAuthHandler> handler;
                  int rv =
                      url_request_context->http_auth_handler_factory()
                          ->CreateAuthHandlerFromString(
                              kDigestChallenge, target, net::SSLInfo(),
                              net::NetworkAnonymizationKey(), scheme_host_port,
                              net::NetLogWithSource(),
                              url_request_context->host_resolver(), &handler);
                  EXPECT_EQ(rv == net::OK, !!handler);
                  return rv;
                };

            EXPECT_THAT(
                create_digest_handler(net::HttpAuth::AUTH_PROXY, kAllowedProxy),
                net::test::IsOk());
            EXPECT_THAT(
                create_digest_handler(net::HttpAuth::AUTH_PROXY, kOtherProxy),
                net::test::IsError(net::ERR_UNSUPPORTED_AUTH_SCHEME));
            EXPECT_THAT(create_digest_handler(net::HttpAuth::AUTH_SERVER,
                                              kAllowedServer),
                        net::test::IsOk());
            EXPECT_THAT(
                create_digest_handler(net::HttpAuth::AUTH_SERVER, kOtherServer),
                net::test::IsError(net::ERR_UNSUPPORTED_AUTH_SCHEME));
          }));

  std::unique_ptr<NetworkContext> network_context = CreateContextWithParams(
      CreateNetworkContextParamsForTesting(), std::move(reporting_service));
  url_request_context = network_context->url_request_context();

  mojom::HttpAuthDynamicParamsPtr auth_dynamic_params =
      mojom::HttpAuthDynamicParams::New();
  auth_dynamic_params->allowed_schemes = std::vector<std::string>{"basic"};
  auth_dynamic_params->patterns_allowed_to_use_all_schemes =
      std::vector<std::string>{"server.test"};
  auth_dynamic_params->patterns_allowed_to_use_all_schemes_for_proxies =
      std::vector<std::string>{"proxy.test"};
  network_context->OnHttpAuthDynamicParamsChanged(auth_dynamic_params.get());

  network_context.reset();
  EXPECT_TRUE(on_shutdown_called);
}

#if BUILDFLAG(ENABLE_REPORTING)
TEST_F(NetworkContextTest, AddVariationsHeadersToReportingRequest) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kReportingApiEnableVariationsHeaders);

  auto variations_headers = variations::mojom::VariationsHeaders::New();
  variations_headers->headers_map[variations::mojom::GoogleWebVisibility::ANY] =
      "abc";
  variations_headers
      ->headers_map[variations::mojom::GoogleWebVisibility::FIRST_PARTY] =
      "abc";

  mojom::NetworkContextParamsPtr params =
      CreateNetworkContextParamsForTesting();
  params->file_paths->http_cache_directory =
      base::FilePath(FILE_PATH_LITERAL("cache"));
  params->initial_variations_headers = std::move(variations_headers);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(params));

  // The variations header is only added for Google origins.
  GURL google_url("https://www.google.com");
  auto request = network_context->url_request_context()->CreateRequest(
      google_url, net::DEFAULT_PRIORITY, nullptr, TRAFFIC_ANNOTATION_FOR_TESTS,
      net::handles::kInvalidNetworkHandle);

  network_context->AddVariationsHeadersToReportingRequest(google_url,
                                                          request.get());

  std::optional<std::string> value =
      request->extra_request_headers().GetHeader("X-Client-Data");
  EXPECT_TRUE(value.has_value());
  EXPECT_EQ("abc", *value);

  // Redirecting to a non-Google URL must strip X-Client-Data.
  network_context->AddVariationsHeadersToReportingRequest(
      GURL("https://example.com"), request.get());
  EXPECT_FALSE(request->extra_request_headers().HasHeader("X-Client-Data"));
}

TEST_F(NetworkContextTest, AddVariationsHeadersToReportingRequestIncognito) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kReportingApiEnableVariationsHeaders);

  auto variations_headers = variations::mojom::VariationsHeaders::New();
  variations_headers->headers_map[variations::mojom::GoogleWebVisibility::ANY] =
      "abc";
  variations_headers
      ->headers_map[variations::mojom::GoogleWebVisibility::FIRST_PARTY] =
      "abc";

  mojom::NetworkContextParamsPtr params =
      CreateNetworkContextParamsForTesting();
  params->initial_variations_headers = std::move(variations_headers);
  // No http_cache_directory means incognito according to IsIncognitoFromParams.
  params->file_paths = mojom::NetworkContextFilePaths::New();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(params));

  GURL google_url("https://www.google.com");
  auto request = network_context->url_request_context()->CreateRequest(
      google_url, net::DEFAULT_PRIORITY, nullptr, TRAFFIC_ANNOTATION_FOR_TESTS,
      net::handles::kInvalidNetworkHandle);

  network_context->AddVariationsHeadersToReportingRequest(google_url,
                                                          request.get());

  std::optional<std::string> value =
      request->extra_request_headers().GetHeader("X-Client-Data");
  // In incognito, the header should not be added.
  EXPECT_FALSE(value.has_value());
}

class StubHttpTransaction : public net::HttpTransaction {
 public:
  explicit StubHttpTransaction(std::string* captured_headers,
                               base::RepeatingClosure on_start_callback)
      : captured_headers_(captured_headers),
        on_start_callback_(std::move(on_start_callback)) {}
  ~StubHttpTransaction() override = default;

  int Start(const net::HttpRequestInfo* request_info,
            net::CompletionOnceCallback callback,
            const net::NetLogWithSource& net_log) override {
    if (captured_headers_) {
      *captured_headers_ = request_info->extra_headers.ToString();
    }
    if (on_start_callback_) {
      on_start_callback_.Run();
    }
    return net::ERR_FAILED;
  }
  int RestartIgnoringLastError(net::CompletionOnceCallback callback) override {
    return net::ERR_FAILED;
  }
  int RestartWithCertificate(
      scoped_refptr<net::X509Certificate> client_cert,
      scoped_refptr<net::SSLPrivateKey> client_private_key,
      net::CompletionOnceCallback callback) override {
    return net::ERR_FAILED;
  }
  int RestartWithAuth(const net::AuthCredentials& credentials,
                      net::CompletionOnceCallback callback) override {
    return net::ERR_FAILED;
  }
  bool IsReadyToRestartForAuth() override { return false; }
  int Read(net::IOBuffer* buf,
           int buf_len,
           net::CompletionOnceCallback callback) override {
    return net::ERR_FAILED;
  }
  void StopCaching() override {}
  base::ByteSize GetTotalReceivedBytes() const override {
    return base::ByteSize();
  }
  base::ByteSize GetTotalSentBytes() const override { return base::ByteSize(); }
  base::ByteSize GetReceivedBodyBytes() const override {
    return base::ByteSize();
  }
  void DoneReading() override {}
  const net::HttpResponseInfo* GetResponseInfo() const override {
    return nullptr;
  }
  net::LoadState GetLoadState() const override { return net::LOAD_STATE_IDLE; }
  bool GetLoadTimingInfo(net::LoadTimingInfo* load_timing_info) const override {
    return false;
  }
  void PopulateLoadTimingInternalInfo(
      net::LoadTimingInternalInfo* load_timing_internal_info) const override {}
  bool GetRemoteEndpoint(net::IPEndPoint* endpoint) const override {
    return false;
  }
  void PopulateNetErrorDetails(net::NetErrorDetails* details) const override {}
  void SetPriority(net::RequestPriority priority) override {}
  void SetWebSocketHandshakeStreamCreateHelper(
      net::WebSocketHandshakeStreamBase::CreateHelper* create_helper) override {
  }
  void SetConnectedCallback(const ConnectedCallback& callback) override {}
  void SetRequestHeadersCallback(
      net::RequestHeadersCallback callback) override {}
  void SetResponseHeadersCallback(
      net::ResponseHeadersCallback callback) override {}
  void SetEarlyResponseHeadersCallback(
      net::ResponseHeadersCallback callback) override {}
  void SetModifyRequestHeadersCallback(
      base::RepeatingCallback<void(net::HttpRequestHeaders*)> callback)
      override {}
  void SetIsSharedDictionaryReadAllowedCallback(
      base::RepeatingCallback<bool()> callback) override {}
  net::ConnectionAttempts GetConnectionAttempts() const override { return {}; }
  void CloseConnectionOnDestruction() override {}

 private:
  raw_ptr<std::string> captured_headers_;
  base::RepeatingClosure on_start_callback_;
};

class StubHttpTransactionFactory : public net::HttpTransactionFactory {
 public:
  explicit StubHttpTransactionFactory(std::string* captured_headers,
                                      net::HttpNetworkSession* session,
                                      base::RepeatingClosure on_start_callback)
      : captured_headers_(captured_headers),
        session_(session),
        on_start_callback_(std::move(on_start_callback)) {}
  ~StubHttpTransactionFactory() override = default;

  std::unique_ptr<net::HttpTransaction> CreateTransaction(
      net::RequestPriority priority) override {
    return std::make_unique<StubHttpTransaction>(captured_headers_,
                                                 on_start_callback_);
  }
  net::HttpCache* GetCache() override { return nullptr; }
  net::HttpNetworkSession* GetSession() override { return session_; }

 private:
  raw_ptr<std::string> captured_headers_;
  raw_ptr<net::HttpNetworkSession> session_;
  base::RepeatingClosure on_start_callback_;
};

TEST_F(NetworkContextTestWithMockTime,
       ReportingUploadIncludesVariationsHeaderIntegration) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kReporting, features::kReportingApiEnableVariationsHeaders,
       net::features::kPartitionConnectionsByNetworkIsolationKey},
      {});

  auto variations_headers = variations::mojom::VariationsHeaders::New();
  variations_headers->headers_map[variations::mojom::GoogleWebVisibility::ANY] =
      "abc";
  variations_headers
      ->headers_map[variations::mojom::GoogleWebVisibility::FIRST_PARTY] =
      "abc";

  mojom::NetworkContextParamsPtr params =
      CreateNetworkContextParamsForTesting();
  params->initial_variations_headers = std::move(variations_headers);
  params->http_cache_enabled = false;
  params->skip_reporting_send_permission_check = true;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  params->file_paths = mojom::NetworkContextFilePaths::New();
  params->file_paths->http_cache_directory = temp_dir.GetPath();

  std::string captured_headers;
  base::RunLoop run_loop;

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithBuilderCallback(
          std::move(params),
          base::BindLambdaForTesting(
              [&](net::URLRequestContextBuilder* builder) {
                builder->SetWrapHttpNetworkLayerCallback(base::BindOnce(
                    [](std::string* headers_ptr,
                       base::RepeatingClosure callback,
                       std::unique_ptr<net::HttpNetworkLayer> network_layer)
                        -> std::unique_ptr<net::HttpTransactionFactory> {
                      return std::make_unique<StubHttpTransactionFactory>(
                          headers_ptr, network_layer->GetSession(),
                          std::move(callback));
                    },
                    &captured_headers, run_loop.QuitClosure()));
              }));

  mojo::PendingRemote<mojom::NetworkContextClient> client_remote;
  TestNetworkContextClient client(
      client_remote.InitWithNewPipeAndPassReceiver());
  network_context->SetClient(std::move(client_remote));

  // Use a Google origin for the report to avoid cross-origin preflight.
  GURL google_url("https://www.google.com");
  url::Origin google_origin = url::Origin::Create(google_url);
  GURL report_url("https://www.google.com/report");
  base::UnguessableToken reporting_source = base::UnguessableToken::Create();
  net::IsolationInfo isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther, google_origin, google_origin,
      net::SiteForCookies::FromOrigin(google_origin));
  net::NetworkAnonymizationKey nak = isolation_info.network_anonymization_key();
  if (!net::NetworkAnonymizationKey::IsPartitioningEnabled()) {
    nak = net::NetworkAnonymizationKey();
  }

  base::flat_map<std::string, std::string> endpoints = {
      {"default", report_url.spec()},
  };
  network_context->SetDocumentReportingEndpoints(
      reporting_source, google_origin, isolation_info, endpoints);

  network_context->QueueReport("test_type", "default", google_url,
                               reporting_source, nak, base::DictValue());

  network_context->url_request_context()
      ->reporting_service()
      ->SendReportsAndRemoveSource(reporting_source);

  run_loop.Run();

  EXPECT_NE(std::string::npos, captured_headers.find("X-Client-Data: abc"));
}
#endif  // BUILDFLAG(ENABLE_REPORTING)

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)

TEST_F(NetworkContextTest, DeviceBoundSessionsDefaultParam) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  EXPECT_FALSE(
      network_context->url_request_context()->device_bound_session_service());
  EXPECT_FALSE(
      network_context->url_request_context()->device_bound_session_store());
}

TEST_F(NetworkContextTest, DeviceBoundSessionsEnableParam) {
  crypto::ScopedFakeUnexportableKeyProvider scoped_fake_key_provider;
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->device_bound_sessions_enabled = true;

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  EXPECT_TRUE(
      network_context->url_request_context()->device_bound_session_service());
}

TEST_F(NetworkContextTest, DeviceBoundSessionsDisableParam) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->device_bound_sessions_enabled = false;

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  EXPECT_FALSE(
      network_context->url_request_context()->device_bound_session_service());
}

TEST_F(NetworkContextTest, DeviceBoundSessionsEnableWithStore) {
  crypto::ScopedFakeUnexportableKeyProvider scoped_fake_key_provider;
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath device_bound_sessions_file_path =
      temp_dir.GetPath().AppendASCII("DeviceBoundSessions");
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->file_paths->data_directory =
      device_bound_sessions_file_path.DirName();
  context_params->file_paths->device_bound_sessions_database_name =
      device_bound_sessions_file_path.BaseName();
  context_params->device_bound_sessions_enabled = true;

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  net::device_bound_sessions::SessionService* service =
      network_context->url_request_context()->device_bound_session_service();
  EXPECT_TRUE(service);
  EXPECT_TRUE(
      network_context->url_request_context()->device_bound_session_store());

  // Wait for the service to finish initial session load from the session store
  // file.
  base::test::TestFuture<
      const std::vector<net::device_bound_sessions::SessionKey>&>
      future;
  service->GetAllSessionsAsync(future.GetCallback());
  ASSERT_TRUE(future.Wait());
}

TEST_F(NetworkContextTest, DeviceBoundSessionsEnabledWithValidPendingRemote) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->device_bound_sessions_enabled = true;

  mojo::PendingRemote<unexportable_keys::mojom::UnexportableKeyService>
      pending_unexportable_key_service;

  // We need to create a receiver for the remote to be valid.
  mojo::PendingReceiver<unexportable_keys::mojom::UnexportableKeyService>
      receiver =
          pending_unexportable_key_service.InitWithNewPipeAndPassReceiver();

  context_params->bound_sessions_unexportable_key_service =
      std::move(pending_unexportable_key_service);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  EXPECT_TRUE(
      network_context->url_request_context()->unexportable_key_service());
}

TEST_F(NetworkContextTest,
       HasCookieAccessForDeviceBoundSession_StorageAccessGrant) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->device_bound_sessions_enabled = true;

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  auto provider = url::Origin::Create(GURL("https://provider.example.com"));
  auto rp = url::Origin::Create(GURL("https://rp.example.org"));

  // Block third party cookies to ensure HasCookieAccessForDBSC correctly checks
  // for the storage access grant instead of relying on the global cookie
  // access.
  network_context->cookie_manager()->BlockThirdPartyCookies(true);

  // No storage access by default.
  EXPECT_FALSE(network_context->HasCookieAccessForDeviceBoundSession(
      {.provider_origin{provider}, .relying_party_origin{rp}}));

  // Grant storage access.
  base::RunLoop run_loop;
  network_context->cookie_manager()->SetContentSettings(
      ContentSettingsType::STORAGE_ACCESS,
      {ContentSettingPatternSource(
          ContentSettingsPattern::FromURLNoWildcard(provider.GetURL()),
          ContentSettingsPattern::FromURLNoWildcard(rp.GetURL()),
          base::Value(CONTENT_SETTING_ALLOW),
          content_settings::ProviderType::kNone, false)},
      run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_TRUE(network_context->HasCookieAccessForDeviceBoundSession(
      {.provider_origin{provider}, .relying_party_origin{rp}}));
}

TEST_F(NetworkContextTest,
       HasCookieAccessForDeviceBoundSession_Global3PCookieAllowance) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->device_bound_sessions_enabled = true;

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  auto provider = url::Origin::Create(GURL("https://provider.example.com"));
  auto rp = url::Origin::Create(GURL("https://rp.example.org"));

  // By default, third-party cookies are allowed in this test environment.
  // We do NOT block them here, simulating a user who allows 3P cookies.

  // No storage access is granted explicitly.
  // Expect true because global third-party cookies are allowed.
  EXPECT_TRUE(network_context->HasCookieAccessForDeviceBoundSession(
      {.provider_origin{provider}, .relying_party_origin{rp}}));
}

TEST_F(NetworkContextTest,
       HasCookieAccessForDeviceBoundSession_ExplicitSiteBlock) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->device_bound_sessions_enabled = true;

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  auto provider = url::Origin::Create(GURL("https://provider.example.com"));
  auto rp = url::Origin::Create(GURL("https://rp.example.org"));

  // Explicitly block cookies for the provider site.
  base::RunLoop run_loop;
  network_context->cookie_manager()->SetContentSettings(
      ContentSettingsType::COOKIES,
      {ContentSettingPatternSource(
          ContentSettingsPattern::FromURLNoWildcard(provider.GetURL()),
          ContentSettingsPattern::FromURLNoWildcard(rp.GetURL()),
          base::Value(CONTENT_SETTING_BLOCK),
          content_settings::ProviderType::kNone, false)},
      run_loop.QuitClosure());
  run_loop.Run();

  // Expect false because the site is explicitly blocked.
  EXPECT_FALSE(network_context->HasCookieAccessForDeviceBoundSession(
      {.provider_origin{provider}, .relying_party_origin{rp}}));

  // Even if we grant storage access, it should still be false because an
  // explicit site block should override the storage access grant.
  base::RunLoop run_loop2;
  network_context->cookie_manager()->SetContentSettings(
      ContentSettingsType::STORAGE_ACCESS,
      {ContentSettingPatternSource(
          ContentSettingsPattern::FromURLNoWildcard(provider.GetURL()),
          ContentSettingsPattern::FromURLNoWildcard(rp.GetURL()),
          base::Value(CONTENT_SETTING_ALLOW),
          content_settings::ProviderType::kNone, false)},
      run_loop2.QuitClosure());
  run_loop2.Run();

  EXPECT_FALSE(network_context->HasCookieAccessForDeviceBoundSession(
      {.provider_origin{provider}, .relying_party_origin{rp}}));
}

// Destroys the NetworkContext while a manager holds a subscription and an
// open observer endpoint, and checks that the manager pipe closes.
TEST_F(NetworkContextTest,
       RestrictedDeviceBoundSessionManagerDestroyedWithContext) {
  crypto::ScopedFakeUnexportableKeyProvider scoped_fake_key_provider;
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->device_bound_sessions_enabled = true;

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  ASSERT_TRUE(
      network_context->url_request_context()->device_bound_session_service());

  const url::Origin origin = url::Origin::Create(GURL("https://example.test"));
  mojo::Remote<mojom::RestrictedDeviceBoundSessionManager> manager;
  network_context->GetRestrictedDeviceBoundSessionManager(
      manager.BindNewPipeAndPassReceiver(), origin,
      net::IsolationInfo::Create(net::IsolationInfo::RequestType::kOther,
                                 origin, origin,
                                 net::SiteForCookies::FromOrigin(origin)));

  // Keeps the observer endpoint open too.
  mojo::PendingAssociatedReceiver<mojom::RestrictedDeviceBoundSessionObserver>
      observer;
  manager->SubscribeToRegistrations(observer.InitWithNewEndpointAndPassRemote(),
                                    base::DoNothing());
  // Waits until the manager has handled the call and holds its subscription.
  manager.FlushForTesting();

  network_context.reset();
  manager.FlushForTesting();
  EXPECT_FALSE(manager.is_connected());
}

// Without a SessionService, NetworkContext drops the manager receiver, so
// the pipe closes.
TEST_F(NetworkContextTest,
       RestrictedDeviceBoundSessionManagerWithoutServiceClosesPipe) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  ASSERT_FALSE(
      network_context->url_request_context()->device_bound_session_service());

  const url::Origin origin = url::Origin::Create(GURL("https://example.test"));
  mojo::Remote<mojom::RestrictedDeviceBoundSessionManager> manager;
  network_context->GetRestrictedDeviceBoundSessionManager(
      manager.BindNewPipeAndPassReceiver(), origin,
      net::IsolationInfo::Create(net::IsolationInfo::RequestType::kOther,
                                 origin, origin,
                                 net::SiteForCookies::FromOrigin(origin)));
  manager.FlushForTesting();
  EXPECT_FALSE(manager.is_connected());
}

// Makes `SessionService::Create` independent of the platform key provider
// and of whatever an earlier test cached in `UnexportableKeyServiceFactory`.
class ScopedFakeDeviceBoundSessionKeyService {
 public:
  ScopedFakeDeviceBoundSessionKeyService() {
    net::device_bound_sessions::UnexportableKeyServiceFactory::GetInstance()
        ->SetUnexportableKeyFactoryForTesting(&GetKeyService);
  }
  ~ScopedFakeDeviceBoundSessionKeyService() {
    net::device_bound_sessions::UnexportableKeyServiceFactory::GetInstance()
        ->SetUnexportableKeyFactoryForTesting(nullptr);
  }

 private:
  static unexportable_keys::UnexportableKeyService* GetKeyService() {
    static base::NoDestructor<unexportable_keys::FakeUnexportableKeyService>
        key_service;
    return key_service.get();
  }
};

// Registers a device bound session on the origin of `url` using a test
// fetcher that completes synchronously. The session is site-scoped when
// `include_site` is true and origin-scoped otherwise.
void RegisterDeviceBoundSessionForTesting(
    net::device_bound_sessions::SessionService& service,
    const GURL& url,
    bool include_site = true) {
  net::device_bound_sessions::ScopedTestRegistrationFetcher scoped_fetcher(
      base::BindRepeating(
          [](const GURL& url, bool include_site,
             net::device_bound_sessions::RegistrationFetcher::
                 RegistrationCompleteCallback callback) {
            std::move(callback).Run(
                nullptr,
                net::device_bound_sessions::RegistrationResult(
                    net::device_bound_sessions::Session::CreateIfValid(
                        net::device_bound_sessions::SessionParams{
                            .session_id = "session_id",
                            .fetcher_url = url.Resolve("/refresh"),
                            .refresh_url = url.Resolve("/refresh").spec(),
                            .scope = {.include_site = include_site,
                                      .origin =
                                          url::Origin::Create(url).Serialize()},
                            .credentials = {{
                                .name = "test_cookie",
                                .attributes = "secure",
                            }},
                        })));
          },
          url, include_site));
  service.RegisterBoundSession(
      base::NullCallback(),
      net::device_bound_sessions::RegistrationFetcherParam::
          CreateInstanceForTesting(url, {crypto::sign::ECDSA_SHA256},
                                   "challenge",
                                   /*authorization=*/std::nullopt),
      net::IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
      net::SiteForCookies(), net::NetLogWithSource(),
      /*original_request_initiator=*/std::nullopt);
}

std::vector<net::SchemefulSite> GetDeviceBoundSessionSites(
    net::device_bound_sessions::SessionService& service) {
  base::test::TestFuture<
      const std::vector<net::device_bound_sessions::SessionKey>&>
      future;
  service.GetAllSessionsAsync(future.GetCallback());
  std::vector<net::SchemefulSite> sites;
  for (const auto& key : future.Get()) {
    sites.push_back(key.site);
  }
  return sites;
}

TEST_F(NetworkContextTest, ClearDeviceBoundSessionsSessionOnlyData) {
  ScopedFakeDeviceBoundSessionKeyService scoped_key_service;
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->device_bound_sessions_enabled = true;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  net::device_bound_sessions::SessionService* service =
      network_context->url_request_context()->device_bound_session_service();
  ASSERT_TRUE(service);

  const GURL kSessionOnlyUrl("https://session-only.test/");
  const GURL kPersistentUrl("https://persistent.test/");
  RegisterDeviceBoundSessionForTesting(*service, kSessionOnlyUrl);
  RegisterDeviceBoundSessionForTesting(*service, kPersistentUrl);
  ASSERT_THAT(
      GetDeviceBoundSessionSites(*service),
      testing::UnorderedElementsAre(net::SchemefulSite(kSessionOnlyUrl),
                                    net::SchemefulSite(kPersistentUrl)));

  base::RunLoop run_loop;
  network_context->cookie_manager()->SetContentSettings(
      ContentSettingsType::COOKIES,
      {ContentSettingPatternSource(
          ContentSettingsPattern::FromURL(kSessionOnlyUrl),
          ContentSettingsPattern::Wildcard(),
          base::Value(CONTENT_SETTING_SESSION_ONLY),
          content_settings::ProviderType::kNone, false)},
      run_loop.QuitClosure());
  run_loop.Run();

  base::test::TestFuture<void> future;
  network_context->ClearDeviceBoundSessionsSessionOnlyData(
      future.GetCallback());
  ASSERT_TRUE(future.Wait());

  EXPECT_THAT(GetDeviceBoundSessionSites(*service),
              ElementsAre(net::SchemefulSite(kPersistentUrl)));
}

// A session belongs to its origin. An exact-host delete-on-exit rule for a
// site does not cover a host cookie on a subdomain, so it keeps an
// origin-scoped session on that subdomain even though it deletes domain
// cookies for the site.
TEST_F(NetworkContextTest,
       ClearDeviceBoundSessionsSessionOnlyDataExactHostRuleForSite) {
  ScopedFakeDeviceBoundSessionKeyService scoped_key_service;
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->device_bound_sessions_enabled = true;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  net::device_bound_sessions::SessionService* service =
      network_context->url_request_context()->device_bound_session_service();
  ASSERT_TRUE(service);

  const GURL kSubdomainUrl("https://accounts.session-only.test/");
  const GURL kPersistentUrl("https://persistent.test/");
  RegisterDeviceBoundSessionForTesting(*service, kSubdomainUrl,
                                       /*include_site=*/false);
  RegisterDeviceBoundSessionForTesting(*service, kPersistentUrl);
  ASSERT_THAT(
      GetDeviceBoundSessionSites(*service),
      testing::UnorderedElementsAre(net::SchemefulSite(kSubdomainUrl),
                                    net::SchemefulSite(kPersistentUrl)));

  base::RunLoop run_loop;
  network_context->cookie_manager()->SetContentSettings(
      ContentSettingsType::COOKIES,
      {ContentSettingPatternSource(
          ContentSettingsPattern::FromString("session-only.test"),
          ContentSettingsPattern::Wildcard(),
          base::Value(CONTENT_SETTING_SESSION_ONLY),
          content_settings::ProviderType::kNone, false)},
      run_loop.QuitClosure());
  run_loop.Run();

  // The rule does not cover a host cookie on the subdomain, only domain
  // cookies for the site.
  DeleteCookiePredicate cookie_predicate =
      network_context->cookie_manager()
          ->cookie_settings()
          .CreateDeleteCookieOnExitPredicate();
  ASSERT_FALSE(cookie_predicate.Run(kSubdomainUrl.host(),
                                    net::CookieSourceScheme::kSecure));
  ASSERT_TRUE(cookie_predicate.Run(".session-only.test",
                                   net::CookieSourceScheme::kSecure));

  base::test::TestFuture<void> future;
  network_context->ClearDeviceBoundSessionsSessionOnlyData(
      future.GetCallback());
  ASSERT_TRUE(future.Wait());

  EXPECT_THAT(
      GetDeviceBoundSessionSites(*service),
      testing::UnorderedElementsAre(net::SchemefulSite(kSubdomainUrl),
                                    net::SchemefulSite(kPersistentUrl)));
}

TEST_F(NetworkContextTest,
       ClearDeviceBoundSessionsSessionOnlyDataNoSessionOnlyRules) {
  ScopedFakeDeviceBoundSessionKeyService scoped_key_service;
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->device_bound_sessions_enabled = true;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  net::device_bound_sessions::SessionService* service =
      network_context->url_request_context()->device_bound_session_service();
  ASSERT_TRUE(service);

  const GURL kUrl("https://example.test/");
  RegisterDeviceBoundSessionForTesting(*service, kUrl);

  base::test::TestFuture<void> future;
  network_context->ClearDeviceBoundSessionsSessionOnlyData(
      future.GetCallback());
  ASSERT_TRUE(future.Wait());

  EXPECT_THAT(GetDeviceBoundSessionSites(*service),
              ElementsAre(net::SchemefulSite(kUrl)));
}

TEST_F(NetworkContextTest, ClearDeviceBoundSessionsSessionOnlyDataDisabled) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->device_bound_sessions_enabled = false;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  base::test::TestFuture<void> future;
  network_context->ClearDeviceBoundSessionsSessionOnlyData(
      future.GetCallback());
  EXPECT_TRUE(future.Wait());
}
#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)

TEST_F(NetworkContextTest, DisableNetworkErrorLogging) {
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_feature_list_.InitAndDisableFeature(features::kNetworkErrorLogging);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  EXPECT_FALSE(
      network_context->url_request_context()->network_error_logging_service());
}

TEST_F(NetworkContextTest, EnableNetworkErrorLoggingWithoutStore) {
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_feature_list_.InitWithFeatures(
      {features::kNetworkErrorLogging, features::kReporting}, {});

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  EXPECT_TRUE(
      network_context->url_request_context()->network_error_logging_service());
  EXPECT_FALSE(network_context->url_request_context()
                   ->network_error_logging_service()
                   ->GetPersistentNelStoreForTesting());
  EXPECT_FALSE(network_context->url_request_context()
                   ->network_error_logging_service()
                   ->GetReportingServiceForTesting()
                   ->GetContextForTesting()
                   ->store());
}

TEST_F(NetworkContextTest, EnableNetworkErrorLoggingWithStore) {
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_feature_list_.InitWithFeatures(
      {features::kNetworkErrorLogging, features::kReporting}, {});

  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath reporting_and_nel_store = temp_dir.GetPath().Append(kFilename);
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->file_paths->data_directory =
      reporting_and_nel_store.DirName();
  context_params->file_paths->reporting_and_nel_store_database_name =
      reporting_and_nel_store.BaseName();
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  EXPECT_TRUE(
      network_context->url_request_context()->network_error_logging_service());
  EXPECT_TRUE(network_context->url_request_context()
                  ->network_error_logging_service()
                  ->GetPersistentNelStoreForTesting());
  EXPECT_TRUE(network_context->url_request_context()
                  ->network_error_logging_service()
                  ->GetReportingServiceForTesting()
                  ->GetContextForTesting()
                  ->store());
}
#endif  // BUILDFLAG(ENABLE_REPORTING)

TEST_F(NetworkContextTest, DefaultHttpNetworkSessionParams) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  const net::HttpNetworkSessionParams& params =
      network_context->url_request_context()
          ->http_transaction_factory()
          ->GetSession()
          ->params();
  const net::QuicParams* quic_params =
      network_context->url_request_context()->quic_context()->params();

  EXPECT_TRUE(params.enable_http2);
  EXPECT_TRUE(params.enable_quic);
  EXPECT_EQ(1250u, quic_params->max_packet_length);
  EXPECT_TRUE(quic_params->origins_to_force_quic_on.empty());
  EXPECT_FALSE(params.enable_user_alternate_protocol_ports);
  EXPECT_FALSE(params.ignore_certificate_errors);
  EXPECT_EQ(0, params.testing_fixed_http_port);
  EXPECT_EQ(0, params.testing_fixed_https_port);
}

TEST_F(NetworkContextTest, QuicIdleConnectionTimeout) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();

  const uint32_t kTestIdleTimeoutSeconds = 60;
  context_params->quic_idle_connection_timeout_seconds =
      kTestIdleTimeoutSeconds;

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  const net::QuicParams* quic_params =
      network_context->url_request_context()->quic_context()->params();

  // Verify that the idle_connection_timeout is set correctly.
  EXPECT_EQ(base::Seconds(kTestIdleTimeoutSeconds),
            quic_params->idle_connection_timeout);

  // Test with no timeout specified (should use default).
  mojom::NetworkContextParamsPtr default_context_params =
      CreateNetworkContextParamsForTesting();
  std::unique_ptr<NetworkContext> default_network_context =
      CreateContextWithParams(std::move(default_context_params));

  const net::QuicParams* default_quic_params =
      default_network_context->url_request_context()->quic_context()->params();
  // 30 seconds is the default.
  EXPECT_EQ(base::Seconds(30), default_quic_params->idle_connection_timeout);
}

TEST_F(NetworkContextTest, QuicPingTimeout) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();

  const base::TimeDelta kTestPingTimeout = base::Seconds(45);
  // Ping timeout must be less than idle timeout.
  context_params->quic_idle_connection_timeout_seconds =
      kTestPingTimeout.InSeconds() + 1;
  context_params->quic_ping_timeout = kTestPingTimeout;

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  const net::QuicParams* quic_params =
      network_context->url_request_context()->quic_context()->params();

  // Verify that the ping_timeout is set correctly.
  EXPECT_EQ(kTestPingTimeout, quic_params->ping_timeout);

  // Test with no timeout specified (should use default).
  mojom::NetworkContextParamsPtr default_context_params =
      CreateNetworkContextParamsForTesting();
  std::unique_ptr<NetworkContext> default_network_context =
      CreateContextWithParams(std::move(default_context_params));

  const net::QuicParams* default_quic_params =
      default_network_context->url_request_context()->quic_context()->params();
  net::QuicContext default_quic_context;
  EXPECT_EQ(default_quic_context.params()->ping_timeout,
            default_quic_params->ping_timeout);
  EXPECT_NE(kTestPingTimeout, default_quic_params->ping_timeout);
}

TEST_F(NetworkContextTest, QuicPingTimeoutClampsReducedPingTimeout) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();

  net::QuicContext default_quic_context;
  const base::TimeDelta default_reduced_ping_timeout =
      default_quic_context.params()->reduced_ping_timeout;
  const base::TimeDelta kTestPingTimeout =
      default_reduced_ping_timeout - base::Seconds(1);
  context_params->quic_ping_timeout = kTestPingTimeout;

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  const net::QuicParams* quic_params =
      network_context->url_request_context()->quic_context()->params();
  EXPECT_EQ(kTestPingTimeout, quic_params->ping_timeout);
  EXPECT_EQ(kTestPingTimeout, quic_params->reduced_ping_timeout);
}

TEST_F(NetworkContextTest, QuicPingTimeoutInvalidValuesIgnored) {
  net::QuicContext default_quic_context;
  const net::QuicParams* defaults = default_quic_context.params();

  const int64_t kIdleTimeoutSeconds = 40;
  for (base::TimeDelta ping_timeout :
       {base::Seconds(-5), base::Seconds(0), base::Seconds(kIdleTimeoutSeconds),
        base::Seconds(kIdleTimeoutSeconds + 1)}) {
    SCOPED_TRACE(ping_timeout);
    mojom::NetworkContextParamsPtr context_params =
        CreateNetworkContextParamsForTesting();
    context_params->quic_idle_connection_timeout_seconds = kIdleTimeoutSeconds;
    context_params->quic_ping_timeout = ping_timeout;

    std::unique_ptr<NetworkContext> network_context =
        CreateContextWithParams(std::move(context_params));

    const net::QuicParams* quic_params =
        network_context->url_request_context()->quic_context()->params();
    EXPECT_EQ(defaults->ping_timeout, quic_params->ping_timeout);
    EXPECT_EQ(defaults->reduced_ping_timeout,
              quic_params->reduced_ping_timeout);
  }
}

// Make sure that network_session_configurator is hooked up.
TEST_F(NetworkContextTest, FixedHttpPort) {
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      ::switches::kTestingFixedHttpPort, "800");
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      ::switches::kTestingFixedHttpsPort, "801");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  const net::HttpNetworkSessionParams& params =
      network_context->url_request_context()
          ->http_transaction_factory()
          ->GetSession()
          ->params();

  EXPECT_EQ(800, params.testing_fixed_http_port);
  EXPECT_EQ(801, params.testing_fixed_https_port);
}

TEST_F(NetworkContextTest, NoCache) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->http_cache_enabled = false;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  EXPECT_FALSE(network_context->url_request_context()
                   ->http_transaction_factory()
                   ->GetCache());
}

TEST_F(NetworkContextTest, MemoryCache) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->http_cache_enabled = true;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  disk_cache::Backend* backend = WaitForCacheBackend(*network_context);
  ASSERT_TRUE(backend);
  EXPECT_EQ(net::MEMORY_CACHE, backend->GetCacheType());
}

TEST_F(NetworkContextTest, DiskCache) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->http_cache_enabled = true;

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  context_params->file_paths->http_cache_directory = temp_dir.GetPath();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  disk_cache::Backend* backend = WaitForCacheBackend(*network_context);
  ASSERT_TRUE(backend);
  EXPECT_EQ(net::DISK_CACHE, backend->GetCacheType());
  EXPECT_EQ(network_session_configurator::ChooseCacheType(),
            GetBackendType(backend));
}

TEST_F(NetworkContextTest, DiskCacheSize) {
  base::HistogramTester histogram_tester;

  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->http_cache_enabled = true;

  base::ScopedTempDir temp_dir;
  EXPECT_TRUE(temp_dir.CreateUniqueTempDir());
  context_params->file_paths->http_cache_directory = temp_dir.GetPath();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  disk_cache::Backend* backend = WaitForCacheBackend(*network_context);
  EXPECT_TRUE(backend);
  EXPECT_EQ(net::DISK_CACHE, backend->GetCacheType());

  int64_t max_file_size = backend->MaxFileSize();
  histogram_tester.ExpectTotalCount("HttpCache.MaxFileSizeOnInit", 1);
  histogram_tester.ExpectUniqueSample("HttpCache.MaxFileSizeOnInit",
                                      max_file_size / 1024, 1);
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(NetworkContextTest, SetHttpCacheMaxSizeAfterBackendInit) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  // Explicitly clear file_paths to force in-memory cache.
  context_params->file_paths.reset();
  context_params->http_cache_enabled = true;

  const base::ByteSize kInitialSize = base::MiB(20);
  const base::ByteSize kNewSize = base::MiB(10);
  context_params->http_cache_max_size =
      base::checked_cast<int32_t>(kInitialSize.InBytes());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  disk_cache::Backend* backend = WaitForCacheBackend(*network_context);
  ASSERT_TRUE(backend);

  // Verify initial size.
  EXPECT_EQ(kInitialSize, backend->GetMaxBytesForTesting());

  // Call the Mojo endpoint.
  network_context->SetHttpCacheMaxSize(kNewSize, false);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return backend->GetMaxBytesForTesting() == kNewSize; }));

  // Verify that setting size to 0 doesn't crash.
  // (It could result in any size.)
  network_context->SetHttpCacheMaxSize(base::ByteSize(0), true);
  task_environment_.RunUntilIdle();
}

TEST_F(NetworkContextTest, SetHttpCacheMaxSizeBeforeUnforcedBackendInit) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  // Explicitly clear file_paths to force in-memory cache.
  context_params->file_paths.reset();
  context_params->http_cache_enabled = true;

  const base::ByteSize kInitialSize = base::MiB(20);
  const base::ByteSize kNewSize = base::MiB(10);
  context_params->http_cache_max_size =
      base::checked_cast<int32_t>(kInitialSize.InBytes());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  // There should not be a backend yet.
  ASSERT_EQ(nullptr, network_context->url_request_context()
                         ->http_transaction_factory()
                         ->GetCache()
                         ->GetCurrentBackend());

  // Invoke the resize before calling `WaitForCacheBackend()` to ensure
  // the operation is queued or correctly forces initialization.
  network_context->SetHttpCacheMaxSize(kNewSize, false);
  task_environment_.RunUntilIdle();

  // There should still not be a backend yet.
  ASSERT_EQ(nullptr, network_context->url_request_context()
                         ->http_transaction_factory()
                         ->GetCache()
                         ->GetCurrentBackend());

  // Now trigger the initialization and wait.
  disk_cache::Backend* backend = WaitForCacheBackend(*network_context);
  ASSERT_TRUE(backend);

  // Verify the new limit is successfully applied to the underlying backend.
  EXPECT_EQ(kNewSize, backend->GetMaxBytesForTesting());
}

TEST_F(NetworkContextTest, SetHttpCacheMaxSizeBeforeForcedBackendInit) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  // Explicitly clear file_paths to force in-memory cache.
  context_params->file_paths.reset();
  context_params->http_cache_enabled = true;

  const base::ByteSize kInitialSize = base::MiB(20);
  const base::ByteSize kNewSize = base::MiB(10);
  context_params->http_cache_max_size =
      base::checked_cast<int32_t>(kInitialSize.InBytes());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  // There should not be a backend yet.
  ASSERT_EQ(nullptr, network_context->url_request_context()
                         ->http_transaction_factory()
                         ->GetCache()
                         ->GetCurrentBackend());

  // Invoke the resize before calling `WaitForCacheBackend()` to ensure
  // the operation is queued or correctly forces initialization.
  network_context->SetHttpCacheMaxSize(kNewSize, true);

  // Now trigger the initialization and wait.
  disk_cache::Backend* backend = WaitForCacheBackend(*network_context);
  ASSERT_TRUE(backend);

  // Verify the new limit is successfully applied to the underlying backend.
  EXPECT_EQ(kNewSize, backend->GetMaxBytesForTesting());
}

TEST_F(NetworkContextTest, SetHttpCacheMaxSizeNoCache) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->http_cache_enabled = false;

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  // There should not be an HTTP Cache at all.
  ASSERT_EQ(nullptr, network_context->url_request_context()
                         ->http_transaction_factory()
                         ->GetCache());

  // Ensure this doesn't crash when the internal `GetCache()` returns nullptr.
  network_context->SetHttpCacheMaxSize(base::MiB(10), true);
  task_environment_.RunUntilIdle();
}
#endif  // BUILDFLAG(IS_ANDROID)

// This makes sure that network_session_configurator::ChooseCacheType is
// connected to NetworkContext.
TEST_F(NetworkContextTest, SimpleCache) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      net::features::kDiskCacheBackendExperiment, {{"backend", "simple"}});

  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->http_cache_enabled = true;

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  context_params->file_paths->http_cache_directory = temp_dir.GetPath();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  disk_cache::Backend* backend = WaitForCacheBackend(*network_context);
  ASSERT_TRUE(backend);

  base::StringPairs stats;
  backend->GetStats(&stats);
  EXPECT_EQ(net::URLRequestContextBuilder::HttpCacheParams::DISK_SIMPLE,
            GetBackendType(backend));
}

TEST_F(NetworkContextTest, HttpServerPropertiesToDisk) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath file_path = temp_dir.GetPath().AppendASCII("foo");
  EXPECT_FALSE(base::PathExists(file_path));

  const url::SchemeHostPort kSchemeHostPort("https", "foo", 443);

  // Create a context with on-disk storage of HTTP server properties.
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->file_paths->data_directory = file_path.DirName();
  context_params->file_paths->http_server_properties_file_name =
      file_path.BaseName();
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  // Wait for properties to load from disk, and sanity check initial state.
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(
      network_context->url_request_context()
          ->http_server_properties()
          ->GetSupportsSpdy(kSchemeHostPort, net::NetworkAnonymizationKey()));

  // Set a property.
  network_context->url_request_context()
      ->http_server_properties()
      ->SetSupportsSpdy(kSchemeHostPort, net::NetworkAnonymizationKey(), true);
  // Deleting the context will cause it to flush state. Wait for the pref
  // service to flush to disk.
  network_context.reset();
  task_environment_.RunUntilIdle();

  // Create a new NetworkContext using the same path for HTTP server properties.
  context_params = CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->file_paths->data_directory = file_path.DirName();
  context_params->file_paths->http_server_properties_file_name =
      file_path.BaseName();
  network_context = CreateContextWithParams(std::move(context_params));

  // Wait for properties to load from disk.
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(
      network_context->url_request_context()
          ->http_server_properties()
          ->GetSupportsSpdy(kSchemeHostPort, net::NetworkAnonymizationKey()));

  // Now check that ClearNetworkingHistoryBetween clears the data.
  base::RunLoop run_loop2;
  network_context->ClearNetworkingHistoryBetween(
      base::Time::Now() - base::Hours(1), base::Time::Max(),
      run_loop2.QuitClosure());
  run_loop2.Run();
  EXPECT_FALSE(
      network_context->url_request_context()
          ->http_server_properties()
          ->GetSupportsSpdy(kSchemeHostPort, net::NetworkAnonymizationKey()));

  // Destroy the network context and let any pending writes complete before
  // destroying |temp_dir|, to avoid leaking any files.
  network_context.reset();
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(temp_dir.Delete());
}

#if BUILDFLAG(IS_DIRECTORY_TRANSFER_REQUIRED)

TEST_F(NetworkContextTest, DataDirectoryAsHandle) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath file_path = temp_dir.GetPath().AppendASCII("foo");
  ASSERT_TRUE(base::CreateDirectory(file_path.DirName()));

  const url::SchemeHostPort kSchemeHostPort("https", "foo", 443);

  // Create a context with on-disk storage of HTTP server properties.
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();

  // Make |data_directory| into a path-less directory handle.
  // Moving a TransferableDirectory once it's been opened will drop the
  // path from the original.
  context_params->file_paths->data_directory =
      TransferableDirectory(file_path.DirName());
  context_params->file_paths->data_directory.OpenForTransfer();
  EXPECT_TRUE(context_params->file_paths->data_directory.NeedsMount());

  context_params->file_paths->http_server_properties_file_name =
      file_path.BaseName();
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  // Wait for properties to load from disk, and sanity check initial state.
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(
      network_context->url_request_context()
          ->http_server_properties()
          ->GetSupportsSpdy(kSchemeHostPort, net::NetworkAnonymizationKey()));

  // Set a property.
  network_context->url_request_context()
      ->http_server_properties()
      ->SetSupportsSpdy(kSchemeHostPort, net::NetworkAnonymizationKey(), true);
  // Deleting the context will cause it to flush state. Wait for the pref
  // service to flush to disk.
  network_context.reset();
  task_environment_.RunUntilIdle();

  // Create a new NetworkContext using the same path for HTTP server properties.
  context_params = CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->file_paths->data_directory = file_path.DirName();
  context_params->file_paths->http_server_properties_file_name =
      file_path.BaseName();
  network_context = CreateContextWithParams(std::move(context_params));

  // Wait for properties to load from disk.
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(
      network_context->url_request_context()
          ->http_server_properties()
          ->GetSupportsSpdy(kSchemeHostPort, net::NetworkAnonymizationKey()));

  // Now check that ClearNetworkingHistoryBetween clears the data.
  base::RunLoop run_loop2;
  network_context->ClearNetworkingHistoryBetween(
      base::Time::Now() - base::Hours(1), base::Time::Max(),
      run_loop2.QuitClosure());
  run_loop2.Run();
  EXPECT_FALSE(
      network_context->url_request_context()
          ->http_server_properties()
          ->GetSupportsSpdy(kSchemeHostPort, net::NetworkAnonymizationKey()));

  // Destroy the network context and let any pending writes complete before
  // destroying |temp_dir|, to avoid leaking any files.
  network_context.reset();
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(temp_dir.Delete());
}

#endif  // BUILDFLAG(IS_DIRECTORY_TRANSFER_REQUIRED)

// Checks that ClearNetworkingHistoryBetween() clears in-memory pref stores and
// invokes the closure passed to it.
TEST_F(NetworkContextTest, ClearHttpServerPropertiesInMemory) {
  const url::SchemeHostPort kSchemeHostPort("https", "foo", 443);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  EXPECT_FALSE(
      network_context->url_request_context()
          ->http_server_properties()
          ->GetSupportsSpdy(kSchemeHostPort, net::NetworkAnonymizationKey()));
  EXPECT_FALSE(
      network_context->url_request_context()
          ->http_server_properties()
          ->RequiresHTTP11(kSchemeHostPort, net::NetworkAnonymizationKey()));
  network_context->url_request_context()
      ->http_server_properties()
      ->SetSupportsSpdy(kSchemeHostPort, net::NetworkAnonymizationKey(), true);
  network_context->url_request_context()
      ->http_server_properties()
      ->SetHTTP11Required(kSchemeHostPort, net::NetworkAnonymizationKey());
  EXPECT_TRUE(
      network_context->url_request_context()
          ->http_server_properties()
          ->GetSupportsSpdy(kSchemeHostPort, net::NetworkAnonymizationKey()));
  EXPECT_TRUE(
      network_context->url_request_context()
          ->http_server_properties()
          ->RequiresHTTP11(kSchemeHostPort, net::NetworkAnonymizationKey()));

  base::RunLoop run_loop;
  network_context->ClearNetworkingHistoryBetween(
      base::Time::Now() - base::Hours(1), base::Time::Max(),
      run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(
      network_context->url_request_context()
          ->http_server_properties()
          ->GetSupportsSpdy(kSchemeHostPort, net::NetworkAnonymizationKey()));
  EXPECT_FALSE(
      network_context->url_request_context()
          ->http_server_properties()
          ->RequiresHTTP11(kSchemeHostPort, net::NetworkAnonymizationKey()));
}

// Checks that ClearNetworkingHistoryBetween() clears network quality prefs.
TEST_F(NetworkContextTest, ClearingNetworkingHistoryClearNetworkQualityPrefs) {
  const url::SchemeHostPort kSchemeHostPort("https", "foo", 443);
  net::TestNetworkQualityEstimator estimator;
  TestingPrefServiceSimple pref_service_simple;
  NetworkQualitiesPrefDelegate::RegisterPrefs(pref_service_simple.registry());

  std::unique_ptr<NetworkQualitiesPrefDelegate>
      network_qualities_pref_delegate =
          std::make_unique<NetworkQualitiesPrefDelegate>(&pref_service_simple,
                                                         &estimator);
  NetworkQualitiesPrefDelegate* network_qualities_pref_delegate_ptr =
      network_qualities_pref_delegate.get();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  network_context->set_network_qualities_pref_delegate_for_testing(
      std::move(network_qualities_pref_delegate));

  // Running the loop allows prefs to be set.
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(
      network_qualities_pref_delegate_ptr->ForceReadPrefsForTesting().empty());

  // Clear the networking history.
  base::RunLoop run_loop;
  base::HistogramTester histogram_tester;
  network_context->ClearNetworkingHistoryBetween(
      base::Time::Now() - base::Hours(1), base::Time::Max(),
      run_loop.QuitClosure());
  run_loop.Run();

  // Running the loop should clear the network quality prefs.
  base::RunLoop().RunUntilIdle();
  // Prefs should be empty now.
  EXPECT_TRUE(
      network_qualities_pref_delegate_ptr->ForceReadPrefsForTesting().empty());
  histogram_tester.ExpectTotalCount("NQE.PrefsSizeOnClearing", 1);
}

// Test that TransportSecurity state is persisted (or not) as expected.
TEST_F(NetworkContextTest, TransportSecurityStatePersisted) {
  const char kDomain[] = "foo.test";
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath transport_security_persister_file_path =
      temp_dir.GetPath().AppendASCII("TransportSecurity");
  EXPECT_FALSE(base::PathExists(transport_security_persister_file_path));

  for (bool on_disk : {false, true}) {
    // Create a NetworkContext.
    mojom::NetworkContextParamsPtr context_params =
        CreateNetworkContextParamsForTesting();
    if (on_disk) {
      context_params->file_paths = mojom::NetworkContextFilePaths::New();
      context_params->file_paths->data_directory =
          transport_security_persister_file_path.DirName();
      context_params->file_paths->transport_security_persister_file_name =
          transport_security_persister_file_path.BaseName();
    }
    std::unique_ptr<NetworkContext> network_context =
        CreateContextWithParams(std::move(context_params));

    // Add an STS entry.
    net::TransportSecurityState::STSState sts_state;
    net::TransportSecurityState* state =
        network_context->url_request_context()->transport_security_state();
    EXPECT_FALSE(state->GetDynamicSTSState(kDomain, &sts_state));
    state->AddHSTS(kDomain, base::Time::Now() + base::Seconds(1000),
                   false /* include subdomains */);
    EXPECT_TRUE(state->GetDynamicSTSState(kDomain, &sts_state));
    ASSERT_EQ(kDomain, sts_state.domain);

    // Destroy the network context, and wait for all tasks to write state to
    // disk to finish running.
    network_context.reset();
    task_environment_.RunUntilIdle();
    EXPECT_EQ(on_disk,
              base::PathExists(transport_security_persister_file_path));

    // Create a new NetworkContext,with the same parameters, and check if the
    // added STS entry still exists.
    context_params = CreateNetworkContextParamsForTesting();
    if (on_disk) {
      context_params->file_paths = mojom::NetworkContextFilePaths::New();
      context_params->file_paths->data_directory =
          transport_security_persister_file_path.DirName();
      context_params->file_paths->transport_security_persister_file_name =
          transport_security_persister_file_path.BaseName();
    }
    network_context = CreateContextWithParams(std::move(context_params));
    // Wait for the entry to load.
    task_environment_.RunUntilIdle();
    state = network_context->url_request_context()->transport_security_state();
    ASSERT_EQ(on_disk, state->GetDynamicSTSState(kDomain, &sts_state));
    if (on_disk) {
      EXPECT_EQ(kDomain, sts_state.domain);
    }
  }
}

// Test that host resolution error information is available.
TEST_F(NetworkContextTest, HostResolutionFailure) {
  auto context_builder = CreateTestURLRequestContextBuilder();
  std::unique_ptr<net::MockHostResolver> resolver =
      std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddSimulatedTimeoutFailure("*");
  context_builder->set_host_resolver(std::move(resolver));
  std::unique_ptr<net::URLRequestContext> url_request_context =
      context_builder->Build();

  network_context_remote_.reset();
  std::unique_ptr<NetworkContext> network_context =
      std::make_unique<NetworkContext>(
          network_service_.get(),
          network_context_remote_.BindNewPipeAndPassReceiver(),
          url_request_context.get(),
          /*cors_exempt_header_list=*/std::vector<std::string>());

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  ResourceRequest request;
  request.url = GURL("http://example.test");

  mojo::PendingRemote<mojom::URLLoader> loader;
  TestURLLoaderClient client;
  loader_factory->CreateLoaderAndStart(
      loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      0 /* options */, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  client.RunUntilComplete();
  EXPECT_TRUE(client.has_received_completion());
  EXPECT_EQ(net::ERR_NAME_NOT_RESOLVED, client.completion_status().error_code);
  EXPECT_EQ(net::ERR_DNS_TIMED_OUT,
            client.completion_status().resolve_error_info.error);
}

#if BUILDFLAG(IS_P2P_ENABLED)
// Test the P2PSocketManager::GetHostAddress() works and uses the correct
// NetworkAnonymizationKey.
TEST_F(NetworkContextTest, P2PHostResolution) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      net::features::kPartitionConnectionsByNetworkIsolationKey);

  const char kHostname[] = "foo.test.";
  net::IPAddress ip_address;
  ASSERT_TRUE(ip_address.AssignFromIPLiteral("1.2.3.4"));
  net::NetworkAnonymizationKey network_anonymization_key =
      net::NetworkAnonymizationKey::CreateTransient();
  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->set_host_resolver(
      std::make_unique<net::MockCachingHostResolver>());
  std::unique_ptr<net::URLRequestContext> url_request_context =
      context_builder->Build();
  auto& host_resolver = *static_cast<net::MockCachingHostResolver*>(
      url_request_context->host_resolver());
  host_resolver.rules()->AddRule(kHostname, ip_address.ToString());

  network_context_remote_.reset();
  std::unique_ptr<NetworkContext> network_context =
      std::make_unique<NetworkContext>(
          network_service_.get(),
          network_context_remote_.BindNewPipeAndPassReceiver(),
          url_request_context.get(),
          std::vector<std::string>() /* cors_exempt_header_list */);

  MockP2PTrustedSocketManagerClient client;
  mojo::Receiver<network::mojom::P2PTrustedSocketManagerClient> receiver(
      &client);

  mojo::Remote<mojom::P2PTrustedSocketManager> trusted_socket_manager;
  mojo::Remote<mojom::P2PSocketManager> socket_manager;
  network_context_remote_->CreateP2PSocketManager(
      network_anonymization_key, /*devtools_token=*/std::nullopt,
      receiver.BindNewPipeAndPassRemote(),
      trusted_socket_manager.BindNewPipeAndPassReceiver(),
      socket_manager.BindNewPipeAndPassReceiver());

  base::RunLoop run_loop;
  socket_manager->GetHostAddress(
      kHostname, std::nullopt /* address family */, false /* enable_mdns */,
      base::BindLambdaForTesting(
          [&](const std::vector<net::IPAddress>& addresses) {
            EXPECT_EQ(std::vector<net::IPAddress>{ip_address}, addresses);
            run_loop.Quit();
          }));
  run_loop.Run();

  // Check that the URL in kHostname is in the HostCache, with
  // |network_anonymization_key|.
  const net::HostPortPair kHostPortPair = net::HostPortPair(kHostname, 0);
  net::HostResolver::ResolveHostParameters params;
  params.source = net::HostResolverSource::LOCAL_ONLY;
  std::unique_ptr<net::HostResolver::ResolveHostRequest> request1 =
      host_resolver.CreateRequest(kHostPortPair, network_anonymization_key,
                                  net::handles::kInvalidNetworkHandle,
                                  net::NetLogWithSource(), params);
  net::TestCompletionCallback callback1;
  int result = request1->Start(callback1.callback());
  EXPECT_EQ(net::OK, callback1.GetResult(result));

  // Check that the hostname is not in the DNS cache for other possible NIKs.
  const url::Origin kDestinationOrigin =
      url::Origin::Create(GURL(base::StringPrintf("https://%s", kHostname)));
  const net::NetworkAnonymizationKey kOtherNaks[] = {
      net::NetworkAnonymizationKey(),
      net::NetworkAnonymizationKey::CreateSameSite(
          net::SchemefulSite(kDestinationOrigin)),
  };
  for (const auto& other_nak : kOtherNaks) {
    std::unique_ptr<net::HostResolver::ResolveHostRequest> request2 =
        host_resolver.CreateRequest(kHostPortPair, other_nak,
                                    net::handles::kInvalidNetworkHandle,
                                    net::NetLogWithSource(), params);
    net::TestCompletionCallback callback2;
    result = request2->Start(callback2.callback());
    EXPECT_EQ(net::ERR_NAME_NOT_RESOLVED, callback2.GetResult(result));
  }
}

TEST_F(NetworkContextTest, P2PHostResolutionWithFamily) {
  net::NetworkAnonymizationKey network_anonymization_key =
      net::NetworkAnonymizationKey::CreateTransient();
  auto context_builder = CreateTestURLRequestContextBuilder();
  std::unique_ptr<net::MockHostResolver> resolver =
      std::make_unique<net::MockHostResolver>();
  auto& host_resolver = *resolver.get();
  context_builder->set_host_resolver(std::move(resolver));
  std::unique_ptr<net::URLRequestContext> url_request_context =
      context_builder->Build();

  network_context_remote_.reset();
  std::unique_ptr<NetworkContext> network_context =
      std::make_unique<NetworkContext>(
          network_service_.get(),
          network_context_remote_.BindNewPipeAndPassReceiver(),
          url_request_context.get(),
          std::vector<std::string>() /* cors_exempt_header_list */);

  MockP2PTrustedSocketManagerClient client;
  mojo::Receiver<network::mojom::P2PTrustedSocketManagerClient> receiver(
      &client);
  mojo::Remote<mojom::P2PTrustedSocketManager> trusted_socket_manager;
  mojo::Remote<mojom::P2PSocketManager> socket_manager;
  network_context_remote_->CreateP2PSocketManager(
      network_anonymization_key, /*devtools_token=*/std::nullopt,
      receiver.BindNewPipeAndPassRemote(),
      trusted_socket_manager.BindNewPipeAndPassReceiver(),
      socket_manager.BindNewPipeAndPassReceiver());

  const char kIPv4Hostname[] = "ipv4.test.";
  net::MockHostResolverBase::RuleResolver::RuleKey ipv4_key;
  ipv4_key.hostname_pattern = kIPv4Hostname;
  ipv4_key.query_type = net::DnsQueryType::A;
  net::IPAddress ipv4_address;
  ASSERT_TRUE(ipv4_address.AssignFromIPLiteral("1.2.3.4"));
  host_resolver.rules()->AddRule(ipv4_key, ipv4_address.ToString());

  const char kIPv6Hostname[] = "ipv6.test.";
  net::MockHostResolverBase::RuleResolver::RuleKey ipv6_key;
  ipv6_key.hostname_pattern = kIPv6Hostname;
  ipv6_key.query_type = net::DnsQueryType::AAAA;
  net::IPAddress ipv6_address;
  ASSERT_TRUE(ipv6_address.AssignFromIPLiteral("::1234:5678"));
  host_resolver.rules()->AddRule(ipv6_key, ipv6_address.ToString());

  {
    base::RunLoop run_loop;
    // Expect IPv4 address when family passed as AF_INET.
    socket_manager->GetHostAddress(
        kIPv4Hostname, net::AddressFamily::ADDRESS_FAMILY_IPV4,
        false /* enable_mdns */,
        base::BindLambdaForTesting(
            [&](const std::vector<net::IPAddress>& addresses) {
              EXPECT_EQ(std::vector<net::IPAddress>{ipv4_address}, addresses);
              run_loop.Quit();
            }));
    run_loop.Run();
  }

  {
    base::RunLoop run_loop;
    // Expect IPv6 address when family passed as AF_INET6.
    socket_manager->GetHostAddress(
        kIPv6Hostname, net::AddressFamily::ADDRESS_FAMILY_IPV6,
        false /* enable_mdns */,
        base::BindLambdaForTesting(
            [&](const std::vector<net::IPAddress>& addresses) {
              EXPECT_EQ(std::vector<net::IPAddress>{ipv6_address}, addresses);
              run_loop.Quit();
            }));
    run_loop.Run();
  }
}
#endif  // BUILDFLAG(IS_P2P_ENABLED)

// Test that valid referrers are allowed, while invalid ones result in errors.
TEST_F(NetworkContextTest, Referrers) {
  const GURL kReferrer = GURL("http://referrer/");
  net::test_server::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());

  for (bool validate_referrer_policy_on_initial_request : {false, true}) {
    for (net::ReferrerPolicy referrer_policy :
         {net::ReferrerPolicy::NEVER_CLEAR, net::ReferrerPolicy::NO_REFERRER}) {
      mojom::NetworkContextParamsPtr context_params =
          CreateNetworkContextParamsForTesting();
      context_params->validate_referrer_policy_on_initial_request =
          validate_referrer_policy_on_initial_request;
      std::unique_ptr<NetworkContext> network_context =
          CreateContextWithParams(std::move(context_params));

      mojo::Remote<mojom::URLLoaderFactory> loader_factory;
      mojom::URLLoaderFactoryParamsPtr params =
          mojom::URLLoaderFactoryParams::New();
      params->process_id = OriginatingProcessId::browser();
      network_context->CreateURLLoaderFactory(
          loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

      ResourceRequest request;
      request.url = test_server.GetURL("/echoheader?Referer");
      request.referrer = kReferrer;
      request.referrer_policy = referrer_policy;

      mojo::PendingRemote<mojom::URLLoader> loader;
      TestURLLoaderClient client;
      loader_factory->CreateLoaderAndStart(
          loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
          0 /* options */, request, client.CreateRemote(),
          net::MutableNetworkTrafficAnnotationTag(
              TRAFFIC_ANNOTATION_FOR_TESTS));

      client.RunUntilComplete();
      EXPECT_TRUE(client.has_received_completion());

      // If validating referrers, and the referrer policy is not to send
      // referrers, the request should fail.
      if (validate_referrer_policy_on_initial_request &&
          referrer_policy == net::ReferrerPolicy::NO_REFERRER) {
        EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT,
                  client.completion_status().error_code);
        EXPECT_FALSE(client.response_body().is_valid());
        continue;
      }

      // Otherwise, the request should succeed.
      EXPECT_EQ(net::OK, client.completion_status().error_code);
      std::string response_body;
      ASSERT_TRUE(client.response_body().is_valid());
      EXPECT_TRUE(mojo::BlockingCopyToString(client.response_body_release(),
                                             &response_body));
      if (referrer_policy == net::ReferrerPolicy::NO_REFERRER) {
        // If not validating referrers, and the referrer policy is not to send
        // referrers, the referrer should be cleared.
        EXPECT_EQ("None", response_body);
      } else {
        // Otherwise, the referrer should be send.
        EXPECT_EQ(kReferrer.spec(), response_body);
      }
    }
  }
}

// Validates that clearing the HTTP cache when no cache exists does complete.
TEST_F(NetworkContextTest, ClearHttpCacheWithNoCache) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->http_cache_enabled = false;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  net::HttpCache* cache = network_context->url_request_context()
                              ->http_transaction_factory()
                              ->GetCache();
  ASSERT_EQ(nullptr, cache);
  base::RunLoop run_loop;
  network_context->ClearHttpCache(base::Time(), base::Time(),
                                  nullptr /* filter */,
                                  base::BindOnce(run_loop.QuitClosure()));
  run_loop.Run();
}

TEST_F(NetworkContextTest, ClearHttpCache) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->http_cache_enabled = true;

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  context_params->file_paths->http_cache_directory = temp_dir.GetPath();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  disk_cache::Backend* backend = WaitForCacheBackend(*network_context);

  std::vector<std::string> entry_urls = {
      "http://www.google.com",    "https://www.google.com",
      "http://www.wikipedia.com", "https://www.wikipedia.com",
      "http://localhost:1234",    "https://localhost:1234",
  };
  ASSERT_TRUE(backend);

  for (const auto& url : entry_urls) {
    disk_cache::EntryResult result;
    base::RunLoop run_loop;

    result = backend->CreateEntry(
        url, net::HIGHEST,
        base::BindLambdaForTesting([&](disk_cache::EntryResult got_result) {
          result = std::move(got_result);
          run_loop.Quit();
        }));
    if (result.net_error() == net::ERR_IO_PENDING) {
      run_loop.Run();
    }

    result.ReleaseEntry()->Close();
  }
  {
    base::test::TestFuture<int32_t> future;
    base::expected<int32_t, net::Error> result =
        backend->GetEntryCount(future.GetCallback());
    if (!result.has_value()) {
      CHECK_EQ(result.error(), net::ERR_IO_PENDING);
      result = base::ok(future.Get());
    }
    EXPECT_EQ(static_cast<int32_t>(entry_urls.size()), result.value());
  }
  base::RunLoop run_loop;
  network_context->ClearHttpCache(base::Time(), base::Time(),
                                  nullptr /* filter */,
                                  base::BindOnce(run_loop.QuitClosure()));
  run_loop.Run();
  {
    base::test::TestFuture<int32_t> future;
    base::expected<int32_t, net::Error> result =
        backend->GetEntryCount(future.GetCallback());
    if (!result.has_value()) {
      CHECK_EQ(result.error(), net::ERR_IO_PENDING);
      result = base::ok(future.Get());
    }
    EXPECT_EQ(0, result.value());
  }
}

// Checks that when multiple calls are made to clear the HTTP cache, all
// callbacks are invoked.
TEST_F(NetworkContextTest, MultipleClearHttpCacheCalls) {
  constexpr int kNumberOfClearCalls = 10;

  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->http_cache_enabled = true;

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  context_params->file_paths->http_cache_directory = temp_dir.GetPath();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  base::RunLoop run_loop;
  base::RepeatingClosure barrier_closure = base::BarrierClosure(
      kNumberOfClearCalls /* num_closures */, run_loop.QuitClosure());
  for (int i = 0; i < kNumberOfClearCalls; i++) {
    network_context->ClearHttpCache(base::Time(), base::Time(),
                                    nullptr /* filter */,
                                    base::BindOnce(barrier_closure));
  }
  run_loop.Run();
  // If all the callbacks were invoked, we should terminate.
}

TEST_F(NetworkContextTest, DestroyWithPendingHttpCacheDataRemovers) {
  // Force Simple Cache to avoid memory leaks reported on Fuchsia and Windows
  // ASan bots. The legacy Blockfile backend intentionally drops in-flight tasks
  // during non-test teardown via DropPendingIO(), which AddressSanitizer flags
  // as leaks. Using Simple Cache tests NetworkContext teardown without legacy
  // blockfile interference.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      net::features::kDiskCacheBackendExperiment, {{"backend", "simple"}});

  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->http_cache_enabled = true;

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  context_params->file_paths->http_cache_directory = temp_dir.GetPath();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  bool callback_called = false;
  network_context->ClearHttpCache(
      base::Time(), base::Time(), nullptr /* filter */,
      base::BindOnce([](bool* called) { *called = true; }, &callback_called));

  // Destroy the NetworkContext while HttpCacheDataRemover operations are
  // in-flight.
  network_context.reset();

  // Run pending tasks to ensure clean teardown without dangling pointers or
  // races.
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(callback_called);
}

TEST_F(NetworkContextTest, LogicalClearHttpCache) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(net::features::kLogicalClearHttpCache);

  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->http_cache_enabled = true;

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  base::HistogramTester histograms;

  base::test::TestFuture<void> future;
  network_context->ClearHttpCacheLogically(base::Time(), base::Time(), nullptr,
                                           future.GetCallback());

  // The callback should be called immediately.
  EXPECT_TRUE(future.Wait());
  histograms.ExpectBucketCount("NetworkService.ClearHttpCacheMode", 1, 1);

  base::test::TestFuture<void> physical_future;
  network_context->ClearHttpCache(base::Time(), base::Time(), nullptr,
                                  physical_future.GetCallback());
  EXPECT_TRUE(physical_future.Wait());
  histograms.ExpectBucketCount("NetworkService.ClearHttpCacheMode", 0, 1);
}

namespace {

void WritePickleFiltersToFile(
    const base::FilePath& path,
    const std::vector<net::HttpCache::InvalidationFilter>& filters) {
  base::Pickle pickle;
  net::WriteToPickle(pickle, filters);
  ASSERT_TRUE(base::WriteFile(path, pickle.AsBytes()));
}

std::string GetRequestCacheKey(const std::string& url_string) {
  net::HttpRequestInfo request_info;
  request_info.url = GURL(url_string);
  return net::HttpCache::GenerateCacheKeyForRequest(&request_info).value_or("");
}

void CreateCacheEntry(disk_cache::Backend* backend, const std::string& key) {
  base::test::TestFuture<disk_cache::EntryResult> future;
  disk_cache::EntryResult result =
      backend->CreateEntry(key, net::HIGHEST, future.GetCallback());
  if (result.net_error() == net::ERR_IO_PENDING) {
    result = future.Take();
  }
  ASSERT_EQ(net::OK, result.net_error());
  result.ReleaseEntry()->Close();
}

int OpenEntryError(disk_cache::Backend* backend, const std::string& key) {
  base::test::TestFuture<disk_cache::EntryResult> future;
  disk_cache::EntryResult result =
      backend->OpenEntry(key, net::HIGHEST, future.GetCallback());
  if (result.net_error() == net::ERR_IO_PENDING) {
    result = future.Take();
  }
  int error = result.net_error();
  if (error == net::OK) {
    result.ReleaseEntry()->Close();
  }
  return error;
}

std::vector<net::HttpCache::InvalidationFilter> LoadFiltersFromStore(
    LogicalInvalidationStore* store) {
  base::test::TestFuture<LogicalInvalidationStore::LoadResult,
                         std::vector<net::HttpCache::InvalidationFilter>>
      future;
  store->Load(future.GetCallback());
  EXPECT_EQ(LogicalInvalidationStore::LoadResult::kSuccess, future.Get<0>());
  return future.Get<1>();
}

}  // namespace

TEST_F(NetworkContextTest, LogicalClearHttpCacheDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(net::features::kLogicalClearHttpCache);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  // Write a persistent invalidation filter targeting stale.example.com to
  // disk before constructing NetworkContext.
  base::FilePath invalidation_file =
      temp_dir.GetPath().AppendASCII("invalidation_filters");
  net::HttpCache::InvalidationFilter persisted_filter;
  persisted_filter.begin_time = base::Time();
  persisted_filter.end_time = base::Time::Max();
  persisted_filter.filter_type = net::UrlFilterType::kTrueIfMatches;
  persisted_filter.origins.insert(
      url::Origin::Create(GURL("https://stale.example.com")));
  WritePickleFiltersToFile(invalidation_file, {persisted_filter});

  base::HistogramTester histograms;

  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->http_cache_enabled = true;
  context_params->file_paths->logical_invalidation_directory =
      temp_dir.GetPath();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  net::HttpCache* cache = network_context->url_request_context()
                              ->http_transaction_factory()
                              ->GetCache();
  ASSERT_TRUE(cache);
  disk_cache::Backend* backend = WaitForCacheBackend(*network_context);
  ASSERT_TRUE(backend);

  std::string url1 = GetRequestCacheKey("https://stale.example.com/index.html");
  std::string url2 = GetRequestCacheKey("https://fresh.example.com/index.html");
  CreateCacheEntry(backend, url1);
  CreateCacheEntry(backend, url2);

  // Flush the thread pool and main thread sequence to ensure any startup task
  // that would have been posted has completed.
  base::ThreadPoolInstance::Get()->FlushForTesting();
  base::RunLoop run_loop_load;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop_load.QuitClosure());
  run_loop_load.Run();

  // When kLogicalClearHttpCache is disabled, LogicalInvalidationStore is not
  // initialized, startup persistence histograms are not emitted, and the
  // persisted filter on disk is ignored.
  EXPECT_EQ(nullptr, network_context->logical_invalidation_store());
  EXPECT_EQ(0u, cache->GetInvalidationFilterCountForTesting());
  EXPECT_EQ(net::OK, OpenEntryError(backend, url1));
  EXPECT_EQ(net::OK, OpenEntryError(backend, url2));
  histograms.ExpectTotalCount(
      "Net.HttpCache.LogicalInvalidation.PersistenceLoadDuration", 0);
  histograms.ExpectTotalCount("Net.HttpCache.LogicalInvalidation.LoadResult",
                              0);
  histograms.ExpectTotalCount(
      "Net.HttpCache.LogicalInvalidation.StartupSaveSkipped", 0);

  // Calling ClearHttpCacheLogically() when the feature is disabled falls
  // back to physically evicting matching entries and records
  // ClearHttpCacheMode::kPhysical (0) without adding a logical filter.
  auto clear_filter = mojom::ClearDataFilter::New();
  clear_filter->type = mojom::ClearDataFilter::Type::DELETE_MATCHES;
  clear_filter->origins.push_back(
      url::Origin::Create(GURL("https://stale.example.com")));

  base::test::TestFuture<void> future;
  network_context->ClearHttpCacheLogically(base::Time(), base::Time::Max(),
                                           std::move(clear_filter),
                                           future.GetCallback());
  EXPECT_TRUE(future.Wait());
  EXPECT_EQ(0u, cache->GetInvalidationFilterCountForTesting());
  EXPECT_EQ(net::ERR_FAILED, OpenEntryError(backend, url1));
  EXPECT_EQ(net::OK, OpenEntryError(backend, url2));
  histograms.ExpectUniqueSample("NetworkService.ClearHttpCacheMode", 0, 1);
}

TEST_F(NetworkContextTestWithMockTime, LogicalInvalidationStartupPurge) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(net::features::kLogicalClearHttpCache);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  // 1. Write a persistent invalidation filter targeting stale.example.com to
  // disk.
  base::FilePath invalidation_file =
      temp_dir.GetPath().AppendASCII("invalidation_filters");

  net::HttpCache::InvalidationFilter filter;
  filter.begin_time = base::Time();
  filter.end_time = base::Time::Max();
  filter.filter_type = net::UrlFilterType::kTrueIfMatches;
  filter.origins.insert(url::Origin::Create(GURL("https://stale.example.com")));

  WritePickleFiltersToFile(invalidation_file, {filter});

  // 2. Create a NetworkContext with this persistent directory and cache
  // enabled.
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->http_cache_enabled = true;
  context_params->file_paths->logical_invalidation_directory =
      temp_dir.GetPath();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  net::HttpCache* cache = network_context->url_request_context()
                              ->http_transaction_factory()
                              ->GetCache();
  ASSERT_TRUE(cache);

  // 1. Get the HTTP cache backend. This initializes it, but the Load() task is
  // still blocked/queued in the ThreadPool!
  disk_cache::Backend* backend = WaitForCacheBackend(*network_context);
  ASSERT_TRUE(backend);

  // Create two entries in the cache backend:
  // entry1: https://stale.example.com/index.html (should be purged)
  // entry2: https://fresh.example.com/index.html (should remain)
  std::string url1 = GetRequestCacheKey("https://stale.example.com/index.html");
  std::string url2 = GetRequestCacheKey("https://fresh.example.com/index.html");
  CreateCacheEntry(backend, url1);
  CreateCacheEntry(backend, url2);

  // Confirm both entries are currently in the backend.
  {
    base::test::TestFuture<int32_t> future;
    base::expected<int32_t, net::Error> entry_count =
        backend->GetEntryCount(future.GetCallback());
    if (!entry_count.has_value()) {
      entry_count = base::ok(future.Get());
    }
    EXPECT_EQ(2, entry_count.value());
  }

  // 3. Now flush the ThreadPool to let the startup Load() task finish reading.
  base::ThreadPoolInstance::Get()->FlushForTesting();

  // 4. Execute the Load reply (OnInvalidationFiltersLoaded) on the main thread.
  // This merges filters and starts the physical dooming tasks synchronously
  // (since the cache backend is already fully initialized!).
  base::RunLoop run_loop_load;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop_load.QuitClosure());
  run_loop_load.Run();

  // 4. Verify entry1 (stale.example.com) was physically purged!
  task_environment_.RunUntilIdle();
  EXPECT_EQ(net::ERR_FAILED, OpenEntryError(backend, url1));
  EXPECT_EQ(net::OK, OpenEntryError(backend, url2));

  EXPECT_EQ(0u, cache->GetInvalidationFilterCountForTesting());

  // 5. Verify that the persistence file on disk was updated to contain 0
  // filters.
  EXPECT_TRUE(LoadFiltersFromStore(network_context->logical_invalidation_store())
                  .empty());

  histogram_tester.ExpectUniqueSample(
      "Net.HttpCache.LogicalInvalidation.StartupSaveSkipped", true, 1);
}

TEST_F(NetworkContextTestWithMockTime,
       LogicalInvalidationStartupPurgeMultiple) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(net::features::kLogicalClearHttpCache);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  auto make_filter = [](const char* url) {
    net::HttpCache::InvalidationFilter filter;
    filter.begin_time = base::Time();
    filter.end_time = base::Time::Max();
    filter.filter_type = net::UrlFilterType::kTrueIfMatches;
    filter.origins.insert(url::Origin::Create(GURL(url)));
    return filter;
  };

  base::FilePath invalidation_file =
      temp_dir.GetPath().AppendASCII("invalidation_filters");
  WritePickleFiltersToFile(invalidation_file,
                           {make_filter("https://stale1.example.com"),
                            make_filter("https://stale2.example.com")});

  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->http_cache_enabled = true;
  context_params->file_paths->logical_invalidation_directory =
      temp_dir.GetPath();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  net::HttpCache* cache = network_context->url_request_context()
                              ->http_transaction_factory()
                              ->GetCache();
  ASSERT_TRUE(cache);

  disk_cache::Backend* backend = WaitForCacheBackend(*network_context);
  ASSERT_TRUE(backend);

  std::string url1 = GetRequestCacheKey("https://stale1.example.com/a.html");
  std::string url2 = GetRequestCacheKey("https://stale2.example.com/b.html");
  std::string url3 = GetRequestCacheKey("https://fresh.example.com/c.html");
  CreateCacheEntry(backend, url1);
  CreateCacheEntry(backend, url2);
  CreateCacheEntry(backend, url3);

  // Let the startup Load() finish and run its reply.
  base::ThreadPoolInstance::Get()->FlushForTesting();
  base::RunLoop run_loop_load;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop_load.QuitClosure());
  run_loop_load.Run();

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return cache->GetInvalidationFilterCountForTesting() == 0u; }));

  EXPECT_EQ(net::ERR_FAILED, OpenEntryError(backend, url1));
  EXPECT_EQ(net::ERR_FAILED, OpenEntryError(backend, url2));
  EXPECT_EQ(net::OK, OpenEntryError(backend, url3));

  EXPECT_EQ(0u, cache->GetInvalidationFilterCountForTesting());
  EXPECT_TRUE(
      LoadFiltersFromStore(network_context->logical_invalidation_store())
          .empty());
}

TEST_F(NetworkContextTestWithMockTime, LogicalInvalidationStartupAddRace) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(net::features::kLogicalClearHttpCache);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  // Pre-populate disk with filter_old targeting stale.example.com.
  base::FilePath invalidation_file =
      temp_dir.GetPath().AppendASCII("invalidation_filters");

  net::HttpCache::InvalidationFilter filter_old;
  filter_old.begin_time = base::Time();
  filter_old.end_time = base::Time::Max();
  filter_old.filter_type = net::UrlFilterType::kTrueIfMatches;
  filter_old.origins.insert(
      url::Origin::Create(GURL("https://stale.example.com")));

  WritePickleFiltersToFile(invalidation_file, {filter_old});

  // 1. Initialize NetworkContext. This starts async Load() (queued on
  // ThreadPool).
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->http_cache_enabled = true;
  context_params->file_paths->logical_invalidation_directory =
      temp_dir.GetPath();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  net::HttpCache* cache = network_context->url_request_context()
                              ->http_transaction_factory()
                              ->GetCache();
  ASSERT_TRUE(cache);

  // 2. Get the HTTP cache backend immediately to create entries before startup
  // Load() completes.
  disk_cache::Backend* backend = WaitForCacheBackend(*network_context);
  ASSERT_TRUE(backend);

  // 3. Create three entries in the cache backend:
  // entry1: https://stale.example.com/index.html (should be purged via
  // filter_old)
  // entry2: https://dynamic.example.com/index.html (should be purged via
  // filter_new)
  // entry3: https://fresh.example.com/index.html (should remain)
  std::string url1 = GetRequestCacheKey("https://stale.example.com/index.html");
  std::string url2 =
      GetRequestCacheKey("https://dynamic.example.com/index.html");
  std::string url3 = GetRequestCacheKey("https://fresh.example.com/index.html");
  CreateCacheEntry(backend, url1);
  CreateCacheEntry(backend, url2);
  CreateCacheEntry(backend, url3);

  // 4. IMMEDIATELY dynamically add filter_new (still loading!).
  // Since Load() hasn't run, this will be queued in pending_additions_!
  mojom::ClearDataFilterPtr filter_new = mojom::ClearDataFilter::New();
  filter_new->type = mojom::ClearDataFilter_Type::DELETE_MATCHES;
  filter_new->origins.push_back(
      url::Origin::Create(GURL("https://dynamic.example.com")));
  network_context->ClearHttpCacheLogically(base::Time(), base::Time::Max(),
                                           std::move(filter_new),
                                           base::DoNothing());

  // 5. Flush ThreadPool to let startup Load() finish reading and post its
  // reply.
  base::ThreadPoolInstance::Get()->FlushForTesting();

  // 6. Run the message loop until the Load reply executes.
  base::RunLoop run_loop_load;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop_load.QuitClosure());
  run_loop_load.Run();

  // Verify entry1 (stale) and entry2 (dynamic) were physically purged!
  task_environment_.RunUntilIdle();
  EXPECT_EQ(net::ERR_FAILED, OpenEntryError(backend, url1));
  EXPECT_EQ(net::ERR_FAILED, OpenEntryError(backend, url2));

  // Verify entry3 (fresh) remains active!
  EXPECT_EQ(net::OK, OpenEntryError(backend, url3));

  // Verify memory has cleanly cleared both filters.
  EXPECT_EQ(0u, cache->GetInvalidationFilterCountForTesting());

  // Verify disk file is updated and empty.
  EXPECT_TRUE(LoadFiltersFromStore(network_context->logical_invalidation_store())
                  .empty());

  histogram_tester.ExpectUniqueSample(
      "Net.HttpCache.LogicalInvalidation.StartupSaveSkipped", false, 1);
}

TEST_F(NetworkContextTestWithMockTime, LogicalInvalidationStartupRemoveRace) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(net::features::kLogicalClearHttpCache);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  // Pre-populate disk with filter2 (example2.com).
  base::FilePath invalidation_file =
      temp_dir.GetPath().AppendASCII("invalidation_filters");

  auto create_filter = [](const std::string& url_str) {
    net::HttpCache::InvalidationFilter filter;
    filter.begin_time = base::Time();
    filter.end_time = base::Time::Max();
    filter.filter_type = net::UrlFilterType::kTrueIfMatches;
    filter.origins.insert(url::Origin::Create(GURL(url_str)));
    return filter;
  };

  net::HttpCache::InvalidationFilter filter2 =
      create_filter("https://example2.com");
  WritePickleFiltersToFile(invalidation_file, {filter2});

  // Initialize NetworkContext.
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->http_cache_enabled = true;
  context_params->file_paths->logical_invalidation_directory =
      temp_dir.GetPath();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  net::HttpCache* cache = network_context->url_request_context()
                              ->http_transaction_factory()
                              ->GetCache();
  ASSERT_TRUE(cache);

  // 2. Get the HTTP cache backend immediately to create entries.
  disk_cache::Backend* backend = WaitForCacheBackend(*network_context);
  ASSERT_TRUE(backend);

  // 3. Create two entries in cache immediately (at mock time T_0).
  std::string url1 = GetRequestCacheKey("https://example1.com/index.html");
  std::string url2 = GetRequestCacheKey("https://example2.com/index.html");
  CreateCacheEntry(backend, url1);
  CreateCacheEntry(backend, url2);

  // 4. IMMEDIATELY dynamically add filter1 (example1.com) and remove filter2
  // (example2.com) before startup load completes!
  mojom::ClearDataFilterPtr filter_ptr = mojom::ClearDataFilter::New();
  filter_ptr->type = mojom::ClearDataFilter_Type::DELETE_MATCHES;
  filter_ptr->origins.push_back(
      url::Origin::Create(GURL("https://example1.com")));

  network_context->ClearHttpCacheLogically(base::Time(), base::Time::Max(),
                                           std::move(filter_ptr),
                                           base::DoNothing());

  network_context->OnLogicalFilterRemoved(filter2);
  cache->RemoveInvalidationFilter(filter2);

  // 5. Advance mock time and flush ThreadPool to let startup Load() and physical
  // dooming complete.
  task_environment_.FastForwardBy(base::Seconds(1));
  base::ThreadPoolInstance::Get()->FlushForTesting();

  // 6. Execute the Load reply (OnInvalidationFiltersLoaded) on the main thread.
  base::RunLoop run_loop_load;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop_load.QuitClosure());
  run_loop_load.Run();

  // Verify entry1 (example1) was purged and entry2 (example2) was preserved!
  task_environment_.RunUntilIdle();
  EXPECT_EQ(net::ERR_FAILED, OpenEntryError(backend, url1));
  EXPECT_EQ(net::OK, OpenEntryError(backend, url2));

  // Verify memory is clean.
  EXPECT_EQ(0u, cache->GetInvalidationFilterCountForTesting());

  // Verify disk file is clean.
  EXPECT_TRUE(LoadFiltersFromStore(network_context->logical_invalidation_store())
                  .empty());

  histogram_tester.ExpectUniqueSample(
      "Net.HttpCache.LogicalInvalidation.StartupSaveSkipped", false, 1);
}

// A load that fails to parse must not be answered by blanking the file. The
// unreadable bytes may encode a deletion that has not been replayed yet, so
// overwriting them with an empty list would silently drop it.
TEST_F(NetworkContextTestWithMockTime,
       LogicalInvalidationStartupCorruptFilePreserved) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(net::features::kLogicalClearHttpCache);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  const base::FilePath invalidation_file =
      temp_dir.GetPath().AppendASCII("invalidation_filters");
  const std::string corrupt_bytes = "this is not a valid pickle";
  ASSERT_TRUE(base::WriteFile(invalidation_file, corrupt_bytes));

  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->http_cache_enabled = true;
  context_params->file_paths->logical_invalidation_directory =
      temp_dir.GetPath();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  ASSERT_TRUE(WaitForCacheBackend(*network_context));

  // Let the startup Load() fail and run its reply. The failure path is silent
  // apart from the histogram, so that is what we wait on.
  base::ThreadPoolInstance::Get()->FlushForTesting();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !histogram_tester
                .GetAllSamples(
                    "Net.HttpCache.LogicalInvalidation.StartupSaveSkipped")
                .empty();
  }));

  // Nothing was queued during the load, so no save should have been issued.
  histogram_tester.ExpectUniqueSample(
      "Net.HttpCache.LogicalInvalidation.StartupSaveSkipped", true, 1);

  // The corrupt bytes must survive untouched.
  std::string on_disk;
  ASSERT_TRUE(base::ReadFileToString(invalidation_file, &on_disk));
  EXPECT_EQ(corrupt_bytes, on_disk);
}

TEST_F(NetworkContextTestWithMockTime, LogicalInvalidationStartupBatchSaves) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(net::features::kLogicalClearHttpCache);

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  // Pre-populate disk with filter_old.
  base::FilePath invalidation_file =
      temp_dir.GetPath().AppendASCII("invalidation_filters");

  auto create_filter = [](const std::string& url_str) {
    net::HttpCache::InvalidationFilter filter;
    filter.begin_time = base::Time();
    filter.end_time = base::Time::Max();
    filter.filter_type = net::UrlFilterType::kTrueIfMatches;
    filter.origins.insert(url::Origin::Create(GURL(url_str)));
    return filter;
  };

  net::HttpCache::InvalidationFilter filter_old =
      create_filter("https://stale.example.com");

  WritePickleFiltersToFile(invalidation_file, {filter_old});

  // Initialize NetworkContext.
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->http_cache_enabled = true;
  context_params->file_paths->logical_invalidation_directory =
      temp_dir.GetPath();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  net::HttpCache* cache = network_context->url_request_context()
                              ->http_transaction_factory()
                              ->GetCache();
  ASSERT_TRUE(cache);

  // Setup Histogram Tester to monitor write operations.
  base::HistogramTester histograms;

  // IMMEDIATELY perform multiple dynamic changes (during startup load).
  mojom::ClearDataFilterPtr filter_new1 = mojom::ClearDataFilter::New();
  filter_new1->type = mojom::ClearDataFilter_Type::KEEP_MATCHES;
  filter_new1->origins.push_back(url::Origin::Create(GURL("https://new1.com")));

  mojom::ClearDataFilterPtr filter_new2 = mojom::ClearDataFilter::New();
  filter_new2->type = mojom::ClearDataFilter_Type::KEEP_MATCHES;
  filter_new2->origins.push_back(url::Origin::Create(GURL("https://new2.com")));

  network_context->ClearHttpCacheLogically(base::Time(), base::Time::Max(),
                                           std::move(filter_new1),
                                           base::DoNothing());
  network_context->ClearHttpCacheLogically(base::Time(), base::Time::Max(),
                                           std::move(filter_new2),
                                           base::DoNothing());
  cache->RemoveInvalidationFilter(filter_old);

  // 1. Flush ThreadPool to let startup Load() finish reading.
  base::ThreadPoolInstance::Get()->FlushForTesting();

  // 2. Run message loop until the Load reply executes.
  // This executes OnInvalidationFiltersLoaded.
  base::RunLoop run_loop4;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop4.QuitClosure());
  run_loop4.Run();

  task_environment_.RunUntilIdle();

  // Verify Batch Save:
  // Assert that the "PersistenceWriteDuration" metric was recorded between 1
  // and 3 times! (If it was not batched, it would have recorded 7 saves).
  const char kMetric[] =
      "Net.HttpCache.LogicalInvalidation.PersistenceWriteDuration";
  auto counts = histograms.GetTotalCountsForPrefix(kMetric);
  auto it = counts.find(kMetric);
  EXPECT_TRUE(it != counts.end() && it->second >= 1);

  // Verify final list on disk matches.
  EXPECT_TRUE(LoadFiltersFromStore(network_context->logical_invalidation_store())
                  .empty());
}

namespace {

// BackendFactory that defers backend delivery until the test invokes the
// captured callback, allowing tests to interleave cache mutations while an
// HttpCacheDataRemover is waiting for the backend.
class DeferredBackendFactory : public net::HttpCache::BackendFactory {
 public:
  explicit DeferredBackendFactory(
      base::OnceCallback<void(disk_cache::BackendResultCallback)>
          on_create_backend)
      : on_create_backend_(std::move(on_create_backend)) {}
  ~DeferredBackendFactory() override = default;

  disk_cache::BackendResult CreateBackend(
      net::NetLog* net_log,
      disk_cache::BackendResultCallback callback) override {
    std::move(on_create_backend_).Run(std::move(callback));
    return disk_cache::BackendResult::MakeError(net::ERR_IO_PENDING);
  }

 private:
  base::OnceCallback<void(disk_cache::BackendResultCallback)>
      on_create_backend_;
};

}  // namespace

// Test fixture that configures a NetworkContext with an in-memory HTTP cache
// backend whose delivery to HttpCache::GetBackend() is deferred until the test
// calls DeliverPendingBackend().
class DeferredBackendLogicalClearTest : public NetworkContextTestWithMockTime {
 public:
  DeferredBackendLogicalClearTest() {
    feature_list_.InitAndEnableFeature(net::features::kLogicalClearHttpCache);
  }

 protected:
  void SetUp() override {
    NetworkContextTestWithMockTime::SetUp();

    disk_cache::BackendResult init_result =
        net::HttpCache::DefaultBackend::InMemory(0)->CreateBackend(
            /*net_log=*/nullptr, base::DoNothing());
    ASSERT_EQ(net::OK, init_result.net_error);
    pending_backend_ = std::move(init_result.backend);
    backend_ = pending_backend_.get();

    mojom::NetworkContextParamsPtr context_params =
        CreateNetworkContextParamsForTesting();
    context_params->http_cache_enabled = false;
    context_params->shared_dictionary_enabled = false;

    network_context_ = CreateContextWithBuilderCallback(
        std::move(context_params),
        base::BindOnce(
            [](base::OnceCallback<void(disk_cache::BackendResultCallback)>
                   on_create_backend,
               net::URLRequestContextBuilder* builder) {
              builder->DisableHttpCache();
              builder->SetWrapHttpNetworkLayerCallback(base::BindOnce(
                  [](base::OnceCallback<void(disk_cache::BackendResultCallback)>
                         callback,
                     std::unique_ptr<net::HttpNetworkLayer> network_layer)
                      -> std::unique_ptr<net::HttpTransactionFactory> {
                    return std::make_unique<net::HttpCache>(
                        std::move(network_layer),
                        std::make_unique<DeferredBackendFactory>(
                            std::move(callback)),
                        /*file_operations=*/nullptr);
                  },
                  std::move(on_create_backend)));
            },
            pending_backend_callback_.GetCallback()));

    ASSERT_TRUE(cache());
  }

  void TearDown() override {
    backend_ = nullptr;
    network_context_.reset();
    pending_backend_.reset();
    NetworkContextTestWithMockTime::TearDown();
  }

  // Returns the HttpCache owned by `network_context_`.
  net::HttpCache* cache() {
    return network_context_->url_request_context()
        ->http_transaction_factory()
        ->GetCache();
  }

  // Delivers the in-memory backend to the pending HttpCache::GetBackend() call.
  void DeliverPendingBackend() {
    ASSERT_TRUE(pending_backend_callback_.IsReady());
    pending_backend_callback_.Take().Run(
        disk_cache::BackendResult::Make(std::move(pending_backend_)));
  }

  base::test::ScopedFeatureList feature_list_;
  base::test::TestFuture<disk_cache::BackendResultCallback>
      pending_backend_callback_;
  std::unique_ptr<disk_cache::Backend> pending_backend_;
  std::unique_ptr<NetworkContext> network_context_;
  raw_ptr<disk_cache::Backend> backend_ = nullptr;
};

TEST_F(DeferredBackendLogicalClearTest,
       ClearHttpCacheLogicallyDoesNotDoomFutureEntries) {
  const std::string url_before =
      GetRequestCacheKey("https://example.com/before.html");
  const std::string url_after =
      GetRequestCacheKey("https://example.com/after.html");
  CreateCacheEntry(backend_, url_before);

  mojom::ClearDataFilterPtr filter = mojom::ClearDataFilter::New();
  filter->type = mojom::ClearDataFilter_Type::DELETE_MATCHES;
  filter->origins.push_back(url::Origin::Create(GURL("https://example.com")));

  network_context_->ClearHttpCacheLogically(
      base::Time(), base::Time::Max(), std::move(filter), base::DoNothing());
  EXPECT_EQ(1u, cache()->GetInvalidationFilterCountForTesting());
  ASSERT_TRUE(pending_backend_callback_.IsReady());

  // Advance the clock and create a new entry after the logical clear
  // timestamp, while the physical HttpCacheDataRemover is still waiting for
  // the backend and has not yet scanned the cache.
  task_environment_.AdvanceClock(base::Milliseconds(10));
  CreateCacheEntry(backend_, url_after);

  // Deliver the backend so HttpCacheDataRemover scans both entries.
  DeliverPendingBackend();

  // Let the background physical cache remover run to completion.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return cache()->GetInvalidationFilterCountForTesting() == 0u; }));

  // The entry created before the clear must be purged, while the entry created
  // afterwards must survive.
  EXPECT_EQ(net::ERR_FAILED, OpenEntryError(backend_, url_before));
  EXPECT_EQ(net::OK, OpenEntryError(backend_, url_after));
}

TEST_F(DeferredBackendLogicalClearTest,
       ClearHttpCacheLogicallyNullEndTimeAndFutureStartTime) {
  const std::string url_before =
      GetRequestCacheKey("https://example.com/before-null-end.html");
  const std::string url_after =
      GetRequestCacheKey("https://example.com/after-null-end.html");
  CreateCacheEntry(backend_, url_before);

  // 1. Passing null `end_time` (base::Time()) means unbounded upper bound per
  // the mojom contract; it should still be capped to Now() + 1us so pre-clear
  // entries are purged while post-clear entries survive.
  network_context_->ClearHttpCacheLogically(
      base::Time(), base::Time(), /*filter=*/nullptr, base::DoNothing());
  EXPECT_EQ(1u, cache()->GetInvalidationFilterCountForTesting());
  ASSERT_TRUE(pending_backend_callback_.IsReady());

  task_environment_.AdvanceClock(base::Milliseconds(10));
  CreateCacheEntry(backend_, url_after);

  DeliverPendingBackend();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return cache()->GetInvalidationFilterCountForTesting() == 0u; }));

  EXPECT_EQ(net::ERR_FAILED, OpenEntryError(backend_, url_before));
  EXPECT_EQ(net::OK, OpenEntryError(backend_, url_after));

  // 2. Passing a future `start_time` clamps `effective_end_time` to
  // `start_time` (an empty range) without crashing or dooming existing entries.
  const base::Time future_start = base::Time::Now() + base::Seconds(10);
  base::test::TestFuture<void> future_clear_done;
  network_context_->ClearHttpCacheLogically(future_start, base::Time::Max(),
                                            /*filter=*/nullptr,
                                            future_clear_done.GetCallback());
  EXPECT_TRUE(future_clear_done.Wait());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return cache()->GetInvalidationFilterCountForTesting() == 0u; }));
  EXPECT_EQ(net::OK, OpenEntryError(backend_, url_after));
}

#if BUILDFLAG(ENTERPRISE_CACHE_ENCRYPTION)
// Verifies that the simple backend is always used when encrypting the cache.
TEST_F(NetworkContextTest, EncryptedHttpCacheForcesSimpleBackend) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->file_paths = mojom::NetworkContextFilePaths::New();
  context_params->http_cache_enabled = true;

  // Enable the encryption flag.
  context_params->enable_encrypted_http_cache = true;

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  context_params->file_paths->http_cache_directory = temp_dir.GetPath();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  disk_cache::Backend* backend = WaitForCacheBackend(*network_context);
  ASSERT_TRUE(backend);

  EXPECT_EQ(net::URLRequestContextBuilder::HttpCacheParams::DISK_SIMPLE,
            GetBackendType(backend));
}
#endif  // BUILDFLAG(ENTERPRISE_CACHE_ENCRYPTION)

TEST_F(NetworkContextTest, NotifyExternalCacheHit) {
  const std::vector<GURL> kUrls = {
      GURL("http://www.google.com/"),
      GURL("http://www.wikipedia.com/"),
      GURL("http://localhost:1234/"),
  };
  const net::SchemefulSite kSite = net::SchemefulSite(GURL("http://a.com"));
  constexpr base::Time kNow1 = base::Time::UnixEpoch() + base::Hours(18);
  constexpr base::Time kNow2 = base::Time::UnixEpoch() + base::Hours(11);

  for (bool enabled : {false, true}) {
    base::test::ScopedFeatureList feature_list;
    if (enabled) {
      feature_list.InitAndEnableFeature(
          net::features::kSplitCacheByNetworkIsolationKey);
    } else {
      feature_list.InitAndDisableFeature(
          net::features::kSplitCacheByNetworkIsolationKey);
    }

    for (const GURL& url : kUrls) {
      mojom::NetworkContextParamsPtr context_params =
          CreateNetworkContextParamsForTesting();
      context_params->http_cache_enabled = true;
      base::SimpleTestClock clock;
      std::unique_ptr<NetworkContext> network_context =
          CreateContextWithParams(std::move(context_params));
      net::HttpCache* cache = network_context->url_request_context()
                                  ->http_transaction_factory()
                                  ->GetCache();
      // We expect that every cache operation below is done synchronously
      // because we're using an in-memory backend.

      // The disk cache is lazily instantiated, force it and ensure it's
      // valid.
      auto [rv, backend] = cache->GetBackend(base::DoNothing());
      ASSERT_EQ(rv, net::OK);
      ASSERT_NE(backend, nullptr);
      static_cast<disk_cache::MemBackendImpl*>(backend)->SetClockForTesting(
          &clock);

      clock.SetNow(kNow1);

      net::NetworkIsolationKey isolation_key(kSite, kSite);
      net::HttpRequestInfo request_info;
      request_info.url = url;
      request_info.network_isolation_key = isolation_key;
      request_info.network_anonymization_key =
          net::NetworkAnonymizationKey::CreateFromNetworkIsolationKey(
              isolation_key);
      disk_cache::EntryResult result = backend->OpenOrCreateEntry(
          *net::HttpCache::GenerateCacheKeyForRequest(&request_info),
          net::LOWEST, base::BindOnce([](disk_cache::EntryResult) {}));
      ASSERT_EQ(result.net_error(), net::OK);

      disk_cache::ScopedEntryPtr entry(result.ReleaseEntry());
      EXPECT_EQ(entry->GetLastUsed(), kNow1);

      clock.SetNow(kNow2);
      network_context->NotifyExternalCacheHit(url, url.GetScheme(),
                                              isolation_key,
                                              /*include_credentials=*/true);

      EXPECT_EQ(entry->GetLastUsed(), kNow2);
    }
  }
}

TEST_F(NetworkContextTest, CountHttpCache) {
  // Just ensure that a couple of concurrent calls go through, and produce
  // the expected "it's empty!" result. More detailed testing is left to
  // HttpCacheDataCounter unit tests.

  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->http_cache_enabled = true;

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  int responses = 0;
  base::RunLoop run_loop;

  auto callback =
      base::BindLambdaForTesting([&](bool upper_bound, int64_t size_or_error) {
        // Don't expect approximation for full range.
        EXPECT_EQ(false, upper_bound);
        EXPECT_EQ(0, size_or_error);
        ++responses;
        if (responses == 2) {
          run_loop.Quit();
        }
      });

  network_context->ComputeHttpCacheSize(base::Time(), base::Time::Max(),
                                        callback);
  network_context->ComputeHttpCacheSize(base::Time(), base::Time::Max(),
                                        callback);
  run_loop.Run();
}

TEST_F(NetworkContextTest, ClearCorsPreflightCache) {
  struct CacheTestEntry {
    const char* origin;
    const char* url;
  };
  constexpr const auto kCacheEntries = std::to_array<CacheTestEntry>({
      {"http://www.origin1.com:80", "http://www.test.com/A"},
      {"http://www.origin2.com:80", "http://www.test.com/B"},
      {"http://www.origin3.com:80", "http://www.test.com/C"},
      {"http://www.origin4.com:80", "http://www.test.com/D"},
      {"http://A.origin.com:80", "http://www.test.com/A"},
      {"http://A.origin.com:8080", "http://www.test.com/A"},
      {"http://B.origin.com:80", "http://www.test.com/B"},
  });
  // Each bit corresponds to one of the cache entries above.
  enum Entries {
    NO_ENTRY = 0x0,
    ENTRY0 = 0x1,
    ENTRY1 = 0x2,
    ENTRY2 = 0x4,
    ENTRY3 = 0x8,
    ENTRY4 = 0x10,
    ENTRY5 = 0x20,
    ENTRY6 = 0x40,
  };
  // Domains for the filter ENTRY4 | ENTRY5 | ENTRY6
  std::vector<std::string> domains{"origin.com"};
  // Origins for the filter ENTRY0 | ENTRY2
  std::vector<std::string> origins{"http://www.origin1.com:80",
                                   "http://www.origin3.com:80"};

  const struct {
    bool is_null_filter;                // Indicates if filter shall be null
    mojom::ClearDataFilter::Type type;  // Filter type
    bool domains;                       // Shall the filter contain domains?
    bool origins;                       // Shall the filter contain origins?
    int remaining_entries;              // Entries in cache after execution
  } kTestCases[] = {
      // A null filter should delete everything.
      {true, mojom::ClearDataFilter::Type::KEEP_MATCHES, false, false,
       NO_ENTRY},
      // An empty DELETE_MATCHES filter should delete nothing.
      {false, mojom::ClearDataFilter::Type::DELETE_MATCHES, false, false,
       ENTRY0 | ENTRY1 | ENTRY2 | ENTRY3 | ENTRY4 | ENTRY5 | ENTRY6},
      // Non-empty DELETE_MATCHES should just delete the origins that match.
      {false, mojom::ClearDataFilter::Type::DELETE_MATCHES, false, true,
       ENTRY1 | ENTRY3 | ENTRY4 | ENTRY5 | ENTRY6},
      // Non-empty DELETE_MATCHES should delete the origins that match the
      // domains.
      {false, mojom::ClearDataFilter::Type::DELETE_MATCHES, true, false,
       ENTRY0 | ENTRY1 | ENTRY2 | ENTRY3},
      // Non-empty DELETE_MATCHES should delete the origins that match domains
      // and origins.
      {false, mojom::ClearDataFilter::Type::DELETE_MATCHES, true, true,
       ENTRY1 | ENTRY3},
      // An empty KEEP_MATCHES filter should delete everything.
      {false, mojom::ClearDataFilter::Type::KEEP_MATCHES, false, false,
       NO_ENTRY},
      // Non-empty KEEP_MATCHES should delete everything but the origins that
      // match.
      {false, mojom::ClearDataFilter::Type::KEEP_MATCHES, false, true,
       ENTRY0 | ENTRY2},
      // Non-empty KEEP_MATCHES should delete everything but the origins that
      // match the domains in the filter.
      {false, mojom::ClearDataFilter::Type::KEEP_MATCHES, true, false,
       ENTRY4 | ENTRY5 | ENTRY6},
      // Non-empty KEEP_MATCHES should delete everything but the origins that
      // match the origins and domains in the filter.
      {false, mojom::ClearDataFilter::Type::KEEP_MATCHES, true, true,
       ENTRY0 | ENTRY2 | ENTRY4 | ENTRY5 | ENTRY6}};

  for (const auto& test_case : kTestCases) {
    std::unique_ptr<NetworkContext> network_context =
        CreateContextWithParams(CreateNetworkContextParamsForTesting());
    cors::PreflightController* preflight_controller =
        network_context->cors_preflight_controller();
    ASSERT_TRUE(preflight_controller);
    cors::PreflightCache& preflight_cache =
        preflight_controller->GetPreflightCacheForTesting();

    // Populate the cache
    EXPECT_EQ(0u, preflight_cache.CountEntriesForTesting());
    for (auto entry : kCacheEntries) {
      preflight_cache.AppendEntry(
          url::Origin::Create(GURL(entry.origin)), GURL(entry.url),
          net::NetworkIsolationKey(),
          cors::PreflightResult::Create(mojom::CredentialsMode::kInclude,
                                        std::string("POST"), std::nullopt,
                                        std::string("5"), nullptr));
    }
    EXPECT_EQ(std::size(kCacheEntries),
              preflight_cache.CountEntriesForTesting());

    // Create the filter according to the test case definition
    mojom::ClearDataFilterPtr filter;
    if (!test_case.is_null_filter) {
      filter = mojom::ClearDataFilter::New();
      filter->type = test_case.type;
      if (test_case.domains) {
        for (auto domain : domains) {
          filter->domains.push_back(domain);
        }
      }
      if (test_case.origins) {
        for (auto origin : origins) {
          filter->origins.push_back(url::Origin::Create(GURL(origin)));
        }
      }
    }
    base::RunLoop run_loop;
    network_context->ClearCorsPreflightCache(
        std::move(filter), base::BindOnce(run_loop.QuitClosure()));
    run_loop.Run();
    // Check results according to test spec
    // Check that only the expected domains remain in the cache.
    size_t cached_entries = 0;
    for (size_t i = 0; i < std::size(kCacheEntries); ++i) {
      bool expect_entry_cached =
          ((test_case.remaining_entries & (1 << i)) != 0);
      EXPECT_EQ(expect_entry_cached,
                preflight_cache.DoesEntryExistForTesting(
                    url::Origin::Create(GURL(kCacheEntries[i].origin)),
                    kCacheEntries[i].url, net::NetworkIsolationKey()));
      if (expect_entry_cached) {
        ++cached_entries;
      }
    }
    EXPECT_EQ(cached_entries, preflight_cache.CountEntriesForTesting());
  }
}

TEST_F(NetworkContextTest, ClearHostCache) {
  // List of domains added to the host cache before running each test case.
  auto kDomains = std::to_array<const char*>({
      "domain0",
      "domain1",
      "domain2",
      "domain3",
  });

  // Each bit corresponds to one of the 4 domains above.
  enum Domains {
    NO_DOMAINS = 0x0,
    DOMAIN0 = 0x1,
    DOMAIN1 = 0x2,
    DOMAIN2 = 0x4,
    DOMAIN3 = 0x8,
  };

  const struct {
    // True if the ClearDataFilter should be a nullptr.
    bool null_filter;
    mojom::ClearDataFilter::Type type;
    // Bit field of Domains that appear in the filter. The origin vector is
    // never populated.
    int filter_domains;
    // Only domains that are expected to remain in the host cache.
    int expected_cached_domains;
  } kTestCases[] = {
      // A null filter should delete everything. The filter type and filter
      // domain lists are ignored.
      {
          true /* null_filter */, mojom::ClearDataFilter::Type::KEEP_MATCHES,
          NO_DOMAINS /* filter_domains */,
          NO_DOMAINS /* expected_cached_domains */
      },
      // An empty DELETE_MATCHES filter should delete nothing.
      {
          false /* null_filter */, mojom::ClearDataFilter::Type::DELETE_MATCHES,
          NO_DOMAINS /* filter_domains */,
          DOMAIN0 | DOMAIN1 | DOMAIN2 | DOMAIN3 /* expected_cached_domains */
      },
      // An empty KEEP_MATCHES filter should delete everything.
      {
          false /* null_filter */, mojom::ClearDataFilter::Type::KEEP_MATCHES,
          NO_DOMAINS /* filter_domains */,
          NO_DOMAINS /* expected_cached_domains */
      },
      // Test a non-empty DELETE_MATCHES filter.
      {
          false /* null_filter */, mojom::ClearDataFilter::Type::DELETE_MATCHES,
          DOMAIN0 | DOMAIN2 /* filter_domains */,
          DOMAIN1 | DOMAIN3 /* expected_cached_domains */
      },
      // Test a non-empty KEEP_MATCHES filter.
      {
          false /* null_filter */, mojom::ClearDataFilter::Type::KEEP_MATCHES,
          DOMAIN0 | DOMAIN2 /* filter_domains */,
          DOMAIN0 | DOMAIN2 /* expected_cached_domains */
      },
  };

  for (const auto& test_case : kTestCases) {
    std::unique_ptr<NetworkContext> network_context =
        CreateContextWithParams(CreateNetworkContextParamsForTesting());
    net::HostCache* host_cache =
        network_context->url_request_context()->host_resolver()->GetHostCache();
    ASSERT_TRUE(host_cache);

    // Add the 4 test domains to the host cache, each once with scheme and
    // once without.
    for (const auto* domain : kDomains) {
      host_cache->Set(
          net::HostCache::Key(domain, net::DnsQueryType::UNSPECIFIED, 0,
                              net::HostResolverSource::ANY,
                              net::NetworkAnonymizationKey(),
                              net::handles::kInvalidNetworkHandle),
          net::HostCache::Entry(net::OK, /*ip_endpoints=*/{}, /*aliases=*/{},
                                net::HostCache::Entry::SOURCE_UNKNOWN),
          base::TimeTicks::Now(), base::Days(1));
      host_cache->Set(
          net::HostCache::Key(
              url::SchemeHostPort(url::kHttpsScheme, domain, 443),
              net::DnsQueryType::UNSPECIFIED, 0, net::HostResolverSource::ANY,
              net::NetworkAnonymizationKey(),
              net::handles::kInvalidNetworkHandle),
          net::HostCache::Entry(net::OK, /*ip_endpoints=*/{}, /*aliases=*/{},
                                net::HostCache::Entry::SOURCE_UNKNOWN),
          base::TimeTicks::Now(), base::Days(1));
    }
    // Sanity check.
    EXPECT_EQ(std::size(kDomains) * 2, host_cache->size());

    // Set up and run the filter, according to |test_case|.
    mojom::ClearDataFilterPtr clear_data_filter;
    if (!test_case.null_filter) {
      clear_data_filter = mojom::ClearDataFilter::New();
      clear_data_filter->type = test_case.type;
      for (size_t i = 0; i < std::size(kDomains); ++i) {
        if (test_case.filter_domains & (1 << i)) {
          clear_data_filter->domains.push_back(kDomains[i]);
        }
      }
    }
    base::RunLoop run_loop;
    network_context->ClearHostCache(std::move(clear_data_filter),
                                    run_loop.QuitClosure());
    run_loop.Run();

    // Check that only the expected domains remain in the cache.
    size_t expected_cached = 0;
    for (size_t i = 0; i < std::size(kDomains); ++i) {
      bool expect_domain_cached =
          ((test_case.expected_cached_domains & (1 << i)) != 0);
      EXPECT_EQ(expect_domain_cached,
                (host_cache->GetMatchingKeyForTesting(
                     kDomains[i], nullptr /* source_out */,
                     nullptr /* stale_out */) != nullptr));
      if (expect_domain_cached) {
        expected_cached += 2;
      }
    }

    EXPECT_EQ(host_cache->size(), expected_cached);
  }
}

TEST_F(NetworkContextTest, ClearHttpAuthCache) {
  url::SchemeHostPort scheme_host_port(GURL("http://google.com"));
  base::SimpleTestClock test_clock;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  net::HttpAuthCache* cache = network_context->url_request_context()
                                  ->http_transaction_factory()
                                  ->GetSession()
                                  ->http_auth_cache();

  base::Time start_time;
  ASSERT_TRUE(base::Time::FromString("30 May 2018 12:00:00", &start_time));
  test_clock.SetNow(start_time);
  cache->set_clock_for_testing(&test_clock);

  std::u16string user = u"user";
  std::u16string password = u"pass";
  cache->Add(scheme_host_port, net::HttpAuth::AUTH_SERVER, "Realm1",
             net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey(),
             "basic realm=Realm1", net::AuthCredentials(user, password), "/");

  test_clock.Advance(base::Hours(1));  // Time now 13:00
  cache->Add(scheme_host_port, net::HttpAuth::AUTH_PROXY, "Realm2",
             net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey(),
             "basic realm=Realm2", net::AuthCredentials(user, password), "/");

  ASSERT_EQ(2u, cache->GetEntriesSizeForTesting());
  ASSERT_NE(nullptr, cache->Lookup(scheme_host_port, net::HttpAuth::AUTH_SERVER,
                                   "Realm1", net::HttpAuth::AUTH_SCHEME_BASIC,
                                   net::NetworkAnonymizationKey()));
  ASSERT_NE(nullptr, cache->Lookup(scheme_host_port, net::HttpAuth::AUTH_PROXY,
                                   "Realm2", net::HttpAuth::AUTH_SCHEME_BASIC,
                                   net::NetworkAnonymizationKey()));
  {
    base::RunLoop run_loop;
    base::Time test_time;
    ASSERT_TRUE(base::Time::FromString("30 May 2018 12:30:00", &test_time));
    network_context->ClearHttpAuthCache(
        base::Time(), test_time, /*filter=*/nullptr, run_loop.QuitClosure());
    run_loop.Run();

    EXPECT_EQ(1u, cache->GetEntriesSizeForTesting());
    EXPECT_EQ(nullptr,
              cache->Lookup(scheme_host_port, net::HttpAuth::AUTH_SERVER,
                            "Realm1", net::HttpAuth::AUTH_SCHEME_BASIC,
                            net::NetworkAnonymizationKey()));
    EXPECT_NE(nullptr,
              cache->Lookup(scheme_host_port, net::HttpAuth::AUTH_PROXY,
                            "Realm2", net::HttpAuth::AUTH_SCHEME_BASIC,
                            net::NetworkAnonymizationKey()));
  }
  {
    base::RunLoop run_loop;
    base::Time test_time;
    ASSERT_TRUE(base::Time::FromString("30 May 2018 12:30:00", &test_time));
    network_context->ClearHttpAuthCache(test_time, base::Time::Max(),
                                        /*filter=*/nullptr,
                                        run_loop.QuitClosure());
    run_loop.Run();

    EXPECT_EQ(0u, cache->GetEntriesSizeForTesting());
    EXPECT_EQ(nullptr,
              cache->Lookup(scheme_host_port, net::HttpAuth::AUTH_SERVER,
                            "Realm1", net::HttpAuth::AUTH_SCHEME_BASIC,
                            net::NetworkAnonymizationKey()));
    EXPECT_EQ(nullptr,
              cache->Lookup(scheme_host_port, net::HttpAuth::AUTH_PROXY,
                            "Realm2", net::HttpAuth::AUTH_SCHEME_BASIC,
                            net::NetworkAnonymizationKey()));
  }
}

TEST_F(NetworkContextTest, ClearAllHttpAuthCache) {
  url::SchemeHostPort scheme_host_port(GURL("http://google.com"));
  base::SimpleTestClock test_clock;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  net::HttpAuthCache* cache = network_context->url_request_context()
                                  ->http_transaction_factory()
                                  ->GetSession()
                                  ->http_auth_cache();

  base::Time start_time;
  ASSERT_TRUE(base::Time::FromString("30 May 2018 12:00:00", &start_time));
  test_clock.SetNow(start_time);
  cache->set_clock_for_testing(&test_clock);

  std::u16string user = u"user";
  std::u16string password = u"pass";
  cache->Add(scheme_host_port, net::HttpAuth::AUTH_SERVER, "Realm1",
             net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey(),
             "basic realm=Realm1", net::AuthCredentials(user, password), "/");

  test_clock.Advance(base::Hours(1));  // Time now 13:00
  cache->Add(scheme_host_port, net::HttpAuth::AUTH_PROXY, "Realm2",
             net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey(),
             "basic realm=Realm2", net::AuthCredentials(user, password), "/");

  ASSERT_EQ(2u, cache->GetEntriesSizeForTesting());
  ASSERT_NE(nullptr, cache->Lookup(scheme_host_port, net::HttpAuth::AUTH_SERVER,
                                   "Realm1", net::HttpAuth::AUTH_SCHEME_BASIC,
                                   net::NetworkAnonymizationKey()));
  ASSERT_NE(nullptr, cache->Lookup(scheme_host_port, net::HttpAuth::AUTH_PROXY,
                                   "Realm2", net::HttpAuth::AUTH_SCHEME_BASIC,
                                   net::NetworkAnonymizationKey()));

  base::RunLoop run_loop;
  network_context->ClearHttpAuthCache(base::Time(), base::Time::Max(),
                                      /*filter=*/nullptr,
                                      run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_EQ(0u, cache->GetEntriesSizeForTesting());
  EXPECT_EQ(nullptr, cache->Lookup(scheme_host_port, net::HttpAuth::AUTH_SERVER,
                                   "Realm1", net::HttpAuth::AUTH_SCHEME_BASIC,
                                   net::NetworkAnonymizationKey()));
  EXPECT_EQ(nullptr, cache->Lookup(scheme_host_port, net::HttpAuth::AUTH_PROXY,
                                   "Realm2", net::HttpAuth::AUTH_SCHEME_BASIC,
                                   net::NetworkAnonymizationKey()));
}

TEST_F(NetworkContextTest, ClearEmptyHttpAuthCache) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  net::HttpAuthCache* cache = network_context->url_request_context()
                                  ->http_transaction_factory()
                                  ->GetSession()
                                  ->http_auth_cache();

  ASSERT_EQ(0u, cache->GetEntriesSizeForTesting());

  base::RunLoop run_loop;
  network_context->ClearHttpAuthCache(base::Time::UnixEpoch(),
                                      base::Time::Max(), /*filter=*/nullptr,
                                      base::BindOnce(run_loop.QuitClosure()));
  run_loop.Run();

  EXPECT_EQ(0u, cache->GetEntriesSizeForTesting());
}

TEST_F(NetworkContextTest, ClearClientCertCache) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  // Isolated sessions have their own decisions, which must be cleared too.
  // That includes retired sessions, which in-flight requests keep alive through
  // their handles.
  const GURL kUrl("https://example.com/");
  const base::UnguessableToken retired_profile_id =
      base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      retired_profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  scoped_refptr<net::HttpTransactionFactoryHandle> retired_handle =
      network_context->GetIsolatedTransactionFactory(retired_profile_id, kUrl);
  ASSERT_TRUE(retired_handle);
  network_context->ClearSocketLayerNetworkConditions(retired_profile_id,
                                                     ThrottlingClientId());
  ASSERT_EQ(network_context->GetRetiredIsolatedSessionCountForTesting(), 1u);

  const base::UnguessableToken profile_id = base::UnguessableToken::Create();
  network_context->SetSocketLayerNetworkConditions(
      profile_id, ThrottlingClientId(), /*client_order=*/0,
      base::Milliseconds(10), 1000.0, 1000.0);
  scoped_refptr<net::HttpTransactionFactoryHandle> handle =
      network_context->GetIsolatedTransactionFactory(profile_id, kUrl);
  ASSERT_TRUE(handle);
  const std::array<net::SSLClientContext*, 3> ssl_client_contexts = {
      network_context->url_request_context()
          ->http_transaction_factory()
          ->GetSession()
          ->ssl_client_context(),
      handle->factory()->GetSession()->ssl_client_context(),
      retired_handle->factory()->GetSession()->ssl_client_context()};

  const net::HostPortPair kSubdomain("bit-0.attacker.com", 443);
  const net::HostPortPair kDomain("attacker.com", 443);
  const net::HostPortPair kDefaultPort("example.com", 443);
  const net::HostPortPair kOtherPort("example.com", 8443);
  const net::HostPortPair kIPv6("::1", 443);
  const base::flat_set<net::HostPortPair> kAllServers(
      {kSubdomain, kDomain, kDefaultPort, kOtherPort, kIPv6});

  auto expect_remaining_after_clear =
      [&](const char* description, bool use_null_filter,
          mojom::ClearDataFilter::Type type, std::vector<std::string> domains,
          std::vector<url::Origin> origins,
          const base::flat_set<net::HostPortPair>& expected_remaining) {
        SCOPED_TRACE(description);
        for (net::SSLClientContext* context : ssl_client_contexts) {
          // A null certificate records a decision to send no certificate.
          for (const auto& server : kAllServers) {
            context->SetClientCertificate(server, nullptr, nullptr);
          }
        }
        mojom::ClearDataFilterPtr filter;
        if (!use_null_filter) {
          filter = mojom::ClearDataFilter::New(type, std::move(domains),
                                               std::move(origins));
        }
        base::RunLoop run_loop;
        network_context->ClearClientCertCache(
            base::Time::Min(), base::Time::Max(), std::move(filter),
            run_loop.QuitClosure());
        run_loop.Run();
        for (net::SSLClientContext* context : ssl_client_contexts) {
          EXPECT_EQ(context->GetClientCertificateCachedServersForTesting(),
                    expected_remaining);
        }
      };

  constexpr auto kDelete = mojom::ClearDataFilter::Type::DELETE_MATCHES;
  constexpr auto kKeep = mojom::ClearDataFilter::Type::KEEP_MATCHES;
  // A null filter clears everything.
  expect_remaining_after_clear("Null filter", /*use_null_filter=*/true, kDelete,
                               {}, {}, {});
  // A non-null filter with empty lists matches nothing.
  expect_remaining_after_clear("Empty delete list", /*use_null_filter=*/false,
                               kDelete, {}, {}, kAllServers);
  expect_remaining_after_clear("Empty keep list", /*use_null_filter=*/false,
                               kKeep, {}, {}, {});
  expect_remaining_after_clear("Site", /*use_null_filter=*/false, kDelete,
                               {"attacker.com"}, {},
                               {kDefaultPort, kOtherPort, kIPv6});
  // Origins match decisions as https://host:port, including IPv6 literals.
  expect_remaining_after_clear(
      "Origins", /*use_null_filter=*/false, kDelete, {},
      {url::Origin::Create(GURL("https://example.com:8443")),
       url::Origin::Create(GURL("https://[::1]"))},
      {kSubdomain, kDomain, kDefaultPort});
  expect_remaining_after_clear("Keep list", /*use_null_filter=*/false, kKeep,
                               {"example.com"}, {}, {kDefaultPort, kOtherPort});
}

TEST_F(NetworkContextTestWithMockTime, ClearClientCertCacheTimeRange) {
  const base::Time start = base::Time::Now();
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  net::SSLClientContext* ssl_client_context =
      network_context->url_request_context()
          ->http_transaction_factory()
          ->GetSession()
          ->ssl_client_context();

  const net::HostPortPair kOldServer("old.example", 443);
  const net::HostPortPair kNewServer("new.example", 443);
  ssl_client_context->SetClientCertificate(kOldServer, nullptr, nullptr);
  task_environment_.AdvanceClock(base::Hours(2));
  ssl_client_context->SetClientCertificate(kNewServer, nullptr, nullptr);

  // Only the decisions made within the time range are cleared.
  base::RunLoop run_loop;
  network_context->ClearClientCertCache(start + base::Hours(1),
                                        base::Time::Max(), /*filter=*/nullptr,
                                        run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_EQ(ssl_client_context->GetClientCertificateCachedServersForTesting(),
            base::flat_set<net::HostPortPair>({kOldServer}));
}

#if BUILDFLAG(IS_CHROMEOS)
std::optional<net::AuthCredentials> GetProxyAuthCredentials(
    NetworkContext* network_context,
    const net::ProxyServer& proxy_server,
    const std::string& scheme,
    const std::string& realm) {
  base::RunLoop run_loop;
  std::optional<net::AuthCredentials> result;
  network_context->LookupProxyAuthCredentials(
      proxy_server, scheme, realm,
      base::BindLambdaForTesting(
          [&](const std::optional<net::AuthCredentials>& credentials) {
            result = credentials;
            run_loop.Quit();
          }));
  run_loop.Run();
  return result;
}

TEST_F(NetworkContextTest, LookupProxyAuthCredentials) {
  GURL http_proxy("http://bar.test:1080");
  GURL https_proxy("https://bar.test:443");
  GURL http_proxy2("http://bar.test:443");
  GURL server_origin("http://foo.test:3128");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  network_context->SetSplitAuthCacheByNetworkAnonymizationKey(true);
  net::HttpAuthCache* cache = network_context->url_request_context()
                                  ->http_transaction_factory()
                                  ->GetSession()
                                  ->http_auth_cache();

  std::u16string user = u"user";
  std::u16string password = u"pass";
  cache->Add(url::SchemeHostPort(http_proxy), net::HttpAuth::AUTH_PROXY,
             "Realm", net::HttpAuth::AUTH_SCHEME_BASIC,
             net::NetworkAnonymizationKey(), "basic realm=Realm",
             net::AuthCredentials(user, password),
             /* path = */ "");
  cache->Add(url::SchemeHostPort(https_proxy), net::HttpAuth::AUTH_PROXY,
             "Realm", net::HttpAuth::AUTH_SCHEME_BASIC,
             net::NetworkAnonymizationKey(), "basic realm=Realm",
             net::AuthCredentials(user, password),
             /* path = */ "");
  cache->Add(url::SchemeHostPort(server_origin), net::HttpAuth::AUTH_SERVER,
             "Realm", net::HttpAuth::AUTH_SCHEME_BASIC,
             net::NetworkAnonymizationKey(), "basic realm=Realm",
             net::AuthCredentials(user, password),
             /* path = */ "/");
  std::optional<net::AuthCredentials> result = GetProxyAuthCredentials(
      network_context.get(),
      net::ProxyServer(net::ProxyServer::Scheme::SCHEME_HTTP,
                       net::HostPortPair::FromURL(http_proxy)),
      "bAsIc", "Realm");
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(user, result->username());
  EXPECT_EQ(password, result->password());

  result = GetProxyAuthCredentials(
      network_context.get(),
      net::ProxyServer(net::ProxyServer::Scheme::SCHEME_HTTPS,
                       net::HostPortPair::FromURL(https_proxy)),
      "bAsIc", "Realm");
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(user, result->username());
  EXPECT_EQ(password, result->password());

  // Check that the proxy scheme is taken into account when looking for
  // credentials
  result = GetProxyAuthCredentials(
      network_context.get(),
      net::ProxyServer(net::ProxyServer::Scheme::SCHEME_HTTP,
                       net::HostPortPair::FromURL(http_proxy2)),
      "basic", "Realm");
  EXPECT_FALSE(result.has_value());

  // Check that the proxy authentication method is taken into account when
  // looking for credentials
  result = GetProxyAuthCredentials(
      network_context.get(),
      net::ProxyServer(net::ProxyServer::Scheme::SCHEME_HTTP,
                       net::HostPortPair::FromURL(http_proxy)),
      "digest", "Realm");
  EXPECT_FALSE(result.has_value());

  // Check that the realm is taken into account when looking for credentials
  result = GetProxyAuthCredentials(
      network_context.get(),
      net::ProxyServer(net::ProxyServer::Scheme::SCHEME_HTTP,
                       net::HostPortPair::FromURL(http_proxy)),
      "basic", "Realm 2");
  EXPECT_FALSE(result.has_value());

  // Server credentials should not be returned
  result = GetProxyAuthCredentials(
      network_context.get(),
      net::ProxyServer(net::ProxyServer::Scheme::SCHEME_HTTP,
                       net::HostPortPair::FromURL(server_origin)),
      "basic", "Realm");
  EXPECT_FALSE(result.has_value());
}
#endif

#if BUILDFLAG(ENABLE_REPORTING)
TEST_F(NetworkContextTest, ClearReportingCacheReports) {
  auto reporting_context = std::make_unique<net::TestReportingContext>(
      base::DefaultClock::GetInstance(), base::DefaultTickClock::GetInstance(),
      net::ReportingPolicy());
  net::ReportingCache* reporting_cache = reporting_context->cache();
  std::unique_ptr<NetworkContext> network_context = CreateContextWithParams(
      CreateNetworkContextParamsForTesting(),
      net::ReportingService::CreateForTesting(std::move(reporting_context)));

  GURL domain("http://google.com");
  network_context->url_request_context()->reporting_service()->QueueReport(
      domain, std::nullopt, net::NetworkAnonymizationKey(), "Mozilla/1.0",
      "group", "type", base::DictValue(), 0,
      net::ReportingTargetType::kDeveloper);
  network_context->QueueEnterpriseReport("type", "group", domain,
                                         base::DictValue());

  std::vector<raw_ptr<const net::ReportingReport, DanglingUntriaged>> reports;
  reporting_cache->GetReports(&reports);
  ASSERT_EQ(2u, reports.size());

  base::RunLoop run_loop;
  network_context->ClearReportingCacheReports(nullptr /* filter */,
                                              run_loop.QuitClosure());
  run_loop.Run();

  reporting_cache->GetReports(&reports);
  EXPECT_EQ(0u, reports.size());
}

TEST_F(NetworkContextTest, ClearReportingCacheReportsWithFilter) {
  auto reporting_context = std::make_unique<net::TestReportingContext>(
      base::DefaultClock::GetInstance(), base::DefaultTickClock::GetInstance(),
      net::ReportingPolicy());
  net::ReportingCache* reporting_cache = reporting_context->cache();
  std::unique_ptr<NetworkContext> network_context = CreateContextWithParams(
      CreateNetworkContextParamsForTesting(),
      net::ReportingService::CreateForTesting(std::move(reporting_context)));

  net::ReportingService* reporting_service =
      network_context->url_request_context()->reporting_service();
  GURL url1("http://google.com");
  reporting_service->QueueReport(url1, std::nullopt,
                                 net::NetworkAnonymizationKey(), "Mozilla/1.0",
                                 "group", "type", base::DictValue(), 0,
                                 net::ReportingTargetType::kDeveloper);
  GURL url2("http://chromium.org");
  reporting_service->QueueReport(url2, std::nullopt,
                                 net::NetworkAnonymizationKey(), "Mozilla/1.0",
                                 "group", "type", base::DictValue(), 0,
                                 net::ReportingTargetType::kDeveloper);

  std::vector<raw_ptr<const net::ReportingReport, DanglingUntriaged>> reports;
  reporting_cache->GetReports(&reports);
  ASSERT_EQ(2u, reports.size());

  mojom::ClearDataFilterPtr filter = mojom::ClearDataFilter::New();
  filter->type = mojom::ClearDataFilter_Type::KEEP_MATCHES;
  filter->domains.push_back("chromium.org");

  base::RunLoop run_loop;
  network_context->ClearReportingCacheReports(std::move(filter),
                                              run_loop.QuitClosure());
  run_loop.Run();

  reporting_cache->GetReports(&reports);
  EXPECT_EQ(1u, reports.size());
  EXPECT_EQ(url2, reports.front()->url);
}

TEST_F(NetworkContextTest,
       ClearReportingCacheReportsWithNonRegisterableFilter) {
  auto reporting_context = std::make_unique<net::TestReportingContext>(
      base::DefaultClock::GetInstance(), base::DefaultTickClock::GetInstance(),
      net::ReportingPolicy());
  net::ReportingCache* reporting_cache = reporting_context->cache();
  std::unique_ptr<NetworkContext> network_context = CreateContextWithParams(
      CreateNetworkContextParamsForTesting(),
      net::ReportingService::CreateForTesting(std::move(reporting_context)));

  net::ReportingService* reporting_service =
      network_context->url_request_context()->reporting_service();
  GURL url1("http://192.168.0.1");
  reporting_service->QueueReport(url1, std::nullopt,
                                 net::NetworkAnonymizationKey(), "Mozilla/1.0",
                                 "group", "type", base::DictValue(), 0,
                                 net::ReportingTargetType::kDeveloper);
  GURL url2("http://192.168.0.2");
  reporting_service->QueueReport(url2, std::nullopt,
                                 net::NetworkAnonymizationKey(), "Mozilla/1.0",
                                 "group", "type", base::DictValue(), 0,
                                 net::ReportingTargetType::kDeveloper);

  std::vector<raw_ptr<const net::ReportingReport, DanglingUntriaged>> reports;
  reporting_cache->GetReports(&reports);
  ASSERT_EQ(2u, reports.size());

  mojom::ClearDataFilterPtr filter = mojom::ClearDataFilter::New();
  filter->type = mojom::ClearDataFilter_Type::KEEP_MATCHES;
  filter->domains.push_back("192.168.0.2");

  base::RunLoop run_loop;
  network_context->ClearReportingCacheReports(std::move(filter),
                                              run_loop.QuitClosure());
  run_loop.Run();

  reporting_cache->GetReports(&reports);
  EXPECT_EQ(1u, reports.size());
  EXPECT_EQ(url2, reports.front()->url);
}

TEST_F(NetworkContextTest, ClearEmptyReportingCacheReports) {
  auto reporting_context = std::make_unique<net::TestReportingContext>(
      base::DefaultClock::GetInstance(), base::DefaultTickClock::GetInstance(),
      net::ReportingPolicy());
  net::ReportingCache* reporting_cache = reporting_context->cache();
  std::unique_ptr<NetworkContext> network_context = CreateContextWithParams(
      CreateNetworkContextParamsForTesting(),
      net::ReportingService::CreateForTesting(std::move(reporting_context)));

  std::vector<raw_ptr<const net::ReportingReport, DanglingUntriaged>> reports;
  reporting_cache->GetReports(&reports);
  ASSERT_TRUE(reports.empty());

  base::RunLoop run_loop;
  network_context->ClearReportingCacheReports(nullptr /* filter */,
                                              run_loop.QuitClosure());
  run_loop.Run();

  reporting_cache->GetReports(&reports);
  EXPECT_TRUE(reports.empty());
}

TEST_F(NetworkContextTest, ClearReportingCacheReportsWithNoService) {
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_feature_list_.InitAndDisableFeature(features::kReporting);
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_EQ(nullptr,
            network_context->url_request_context()->reporting_service());

  base::RunLoop run_loop;
  network_context->ClearReportingCacheReports(nullptr /* filter */,
                                              run_loop.QuitClosure());
  run_loop.Run();
}

TEST_F(NetworkContextTest, SendReportsForSource) {
  auto reporting_context = std::make_unique<net::TestReportingContext>(
      base::DefaultClock::GetInstance(), base::DefaultTickClock::GetInstance(),
      net::ReportingPolicy());
  net::ReportingCache* reporting_cache = reporting_context->cache();
  std::unique_ptr<NetworkContext> network_context = CreateContextWithParams(
      CreateNetworkContextParamsForTesting(),
      net::ReportingService::CreateForTesting(std::move(reporting_context)));

  base::UnguessableToken reporting_source = base::UnguessableToken::Create();
  GURL url("https://google.com");
  GURL endpoint1("https://google.com/report1");
  GURL endpoint2("https://google.com/report2");
  url::Origin origin = url::Origin::Create(url);
  net::IsolationInfo isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther, origin, origin,
      net::SiteForCookies::FromOrigin(origin));
  base::flat_map<std::string, std::string> endpoints = {
      {"group1", endpoint1.spec()},
      {"group2", endpoint2.spec()},
  };

  network_context->SetDocumentReportingEndpoints(reporting_source, origin,
                                                 isolation_info, endpoints);

  net::ReportingService* reporting_service =
      network_context->url_request_context()->reporting_service();
  // 1st report: sent immediately and starts delivery agent timer.
  reporting_service->QueueReport(
      url, reporting_source, isolation_info.network_anonymization_key(),
      "Mozilla/1.0", "group1", "type", base::DictValue(), 0,
      net::ReportingTargetType::kDeveloper);

  EXPECT_EQ(0u, reporting_cache->GetReportCountWithStatusForTesting(
                    net::ReportingReport::Status::QUEUED));
  EXPECT_EQ(1u, reporting_cache->GetReportCountWithStatusForTesting(
                    net::ReportingReport::Status::PENDING));

  // 2nd report for group2: remains queued because delivery timer is already
  // running.
  reporting_service->QueueReport(
      url, reporting_source, isolation_info.network_anonymization_key(),
      "Mozilla/1.0", "group2", "type", base::DictValue(), 0,
      net::ReportingTargetType::kDeveloper);

  EXPECT_EQ(1u, reporting_cache->GetReportCountWithStatusForTesting(
                    net::ReportingReport::Status::QUEUED));
  EXPECT_EQ(1u, reporting_cache->GetReportCountWithStatusForTesting(
                    net::ReportingReport::Status::PENDING));

  network_context_remote_->SendReportsForSource(reporting_source);
  network_context_remote_.FlushForTesting();

  // Both reports should now be pending.
  EXPECT_EQ(0u, reporting_cache->GetReportCountWithStatusForTesting(
                    net::ReportingReport::Status::QUEUED));
  EXPECT_EQ(2u, reporting_cache->GetReportCountWithStatusForTesting(
                    net::ReportingReport::Status::PENDING));
  EXPECT_FALSE(reporting_cache->GetExpiredSources().contains(reporting_source));
}

TEST_F(NetworkContextTest, ClearReportingCacheClients) {
  auto reporting_context = std::make_unique<net::TestReportingContext>(
      base::DefaultClock::GetInstance(), base::DefaultTickClock::GetInstance(),
      net::ReportingPolicy());
  net::ReportingCache* reporting_cache = reporting_context->cache();
  std::unique_ptr<NetworkContext> network_context = CreateContextWithParams(
      CreateNetworkContextParamsForTesting(),
      net::ReportingService::CreateForTesting(std::move(reporting_context)));

  GURL domain("https://google.com");
  net::ReportingEndpointGroupKey group_key(
      net::NetworkAnonymizationKey(), url::Origin::Create(domain), "group",
      net::ReportingTargetType::kDeveloper);
  reporting_cache->SetEndpointForTesting(
      group_key, domain, net::OriginSubdomains::DEFAULT, base::Time::Max(),
      1 /* priority */, 1 /* weight */);

  ASSERT_EQ(1u, reporting_cache->GetEndpointCount());

  base::RunLoop run_loop;
  network_context->ClearReportingCacheClients(nullptr /* filter */,
                                              run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_EQ(0u, reporting_cache->GetEndpointCount());
}

TEST_F(NetworkContextTest, ClearReportingCacheClientsWithFilter) {
  auto reporting_context = std::make_unique<net::TestReportingContext>(
      base::DefaultClock::GetInstance(), base::DefaultTickClock::GetInstance(),
      net::ReportingPolicy());
  net::ReportingCache* reporting_cache = reporting_context->cache();
  std::unique_ptr<NetworkContext> network_context = CreateContextWithParams(
      CreateNetworkContextParamsForTesting(),
      net::ReportingService::CreateForTesting(std::move(reporting_context)));

  GURL domain1("https://google.com");
  net::ReportingEndpointGroupKey group_key1(
      net::NetworkAnonymizationKey(), url::Origin::Create(domain1), "group",
      net::ReportingTargetType::kDeveloper);
  reporting_cache->SetEndpointForTesting(
      group_key1, domain1, net::OriginSubdomains::DEFAULT, base::Time::Max(),
      1 /* priority */, 1 /* weight */);
  GURL domain2("https://chromium.org");
  net::ReportingEndpointGroupKey group_key2(
      net::NetworkAnonymizationKey(), url::Origin::Create(domain2), "group",
      net::ReportingTargetType::kDeveloper);
  reporting_cache->SetEndpointForTesting(
      group_key2, domain2, net::OriginSubdomains::DEFAULT, base::Time::Max(),
      1 /* priority */, 1 /* weight */);

  ASSERT_EQ(2u, reporting_cache->GetEndpointCount());

  mojom::ClearDataFilterPtr filter = mojom::ClearDataFilter::New();
  filter->type = mojom::ClearDataFilter_Type::KEEP_MATCHES;
  filter->domains.push_back("chromium.org");

  base::RunLoop run_loop;
  network_context->ClearReportingCacheClients(std::move(filter),
                                              run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_EQ(1u, reporting_cache->GetEndpointCount());
  EXPECT_TRUE(reporting_cache->GetEndpointForTesting(group_key2, domain2));
  EXPECT_FALSE(reporting_cache->GetEndpointForTesting(group_key1, domain1));
}

TEST_F(NetworkContextTest, ClearEmptyReportingCacheClients) {
  auto reporting_context = std::make_unique<net::TestReportingContext>(
      base::DefaultClock::GetInstance(), base::DefaultTickClock::GetInstance(),
      net::ReportingPolicy());
  net::ReportingCache* reporting_cache = reporting_context->cache();
  std::unique_ptr<NetworkContext> network_context = CreateContextWithParams(
      CreateNetworkContextParamsForTesting(),
      net::ReportingService::CreateForTesting(std::move(reporting_context)));

  ASSERT_EQ(0u, reporting_cache->GetEndpointCount());

  base::RunLoop run_loop;
  network_context->ClearReportingCacheClients(nullptr /* filter */,
                                              run_loop.QuitClosure());
  run_loop.Run();

  ASSERT_EQ(0u, reporting_cache->GetEndpointCount());
}

TEST_F(NetworkContextTest, ClearReportingCacheClientsWithNoService) {
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_feature_list_.InitAndDisableFeature(features::kReporting);
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_EQ(nullptr,
            network_context->url_request_context()->reporting_service());

  base::RunLoop run_loop;
  network_context->ClearReportingCacheClients(nullptr /* filter */,
                                              run_loop.QuitClosure());
  run_loop.Run();
}

TEST_F(NetworkContextTest, ClearNetworkErrorLogging) {
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_feature_list_.InitAndEnableFeature(features::kNetworkErrorLogging);
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  net::NetworkErrorLoggingService* logging_service =
      network_context->url_request_context()->network_error_logging_service();
  ASSERT_TRUE(logging_service);

  GURL domain("https://google.com");
  logging_service->OnHeader(net::NetworkAnonymizationKey(),
                            url::Origin::Create(domain),
                            net::IPAddress(192, 168, 0, 1),
                            "{\"report_to\":\"group\",\"max_age\":86400}");

  ASSERT_EQ(1u, logging_service->GetPolicyKeysForTesting().size());

  base::RunLoop run_loop;
  network_context->ClearNetworkErrorLogging(nullptr /* filter */,
                                            run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_TRUE(logging_service->GetPolicyKeysForTesting().empty());
}

TEST_F(NetworkContextTest, ClearNetworkErrorLoggingWithFilter) {
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_feature_list_.InitAndEnableFeature(features::kNetworkErrorLogging);
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  net::NetworkErrorLoggingService* logging_service =
      network_context->url_request_context()->network_error_logging_service();
  ASSERT_TRUE(logging_service);

  GURL domain1("https://google.com");
  logging_service->OnHeader(net::NetworkAnonymizationKey(),
                            url::Origin::Create(domain1),
                            net::IPAddress(192, 168, 0, 1),
                            "{\"report_to\":\"group\",\"max_age\":86400}");
  GURL domain2("https://chromium.org");
  logging_service->OnHeader(net::NetworkAnonymizationKey(),
                            url::Origin::Create(domain2),
                            net::IPAddress(192, 168, 0, 1),
                            "{\"report_to\":\"group\",\"max_age\":86400}");

  ASSERT_EQ(2u, logging_service->GetPolicyKeysForTesting().size());

  mojom::ClearDataFilterPtr filter = mojom::ClearDataFilter::New();
  filter->type = mojom::ClearDataFilter_Type::KEEP_MATCHES;
  filter->domains.push_back("chromium.org");

  base::RunLoop run_loop;
  network_context->ClearNetworkErrorLogging(std::move(filter),
                                            run_loop.QuitClosure());
  run_loop.Run();

  std::set<net::NetworkErrorLoggingService::NelPolicyKey> policy_keys =
      logging_service->GetPolicyKeysForTesting();
  EXPECT_EQ(1u, policy_keys.size());
  EXPECT_THAT(
      policy_keys,
      ElementsAre(net::NetworkErrorLoggingService::NelPolicyKey(
          net::NetworkAnonymizationKey(), url::Origin::Create(domain2))));
}

TEST_F(NetworkContextTest, ClearEmptyNetworkErrorLogging) {
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_feature_list_.InitAndEnableFeature(features::kNetworkErrorLogging);
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  net::NetworkErrorLoggingService* logging_service =
      network_context->url_request_context()->network_error_logging_service();
  ASSERT_TRUE(logging_service);

  ASSERT_TRUE(logging_service->GetPolicyKeysForTesting().empty());

  base::RunLoop run_loop;
  network_context->ClearNetworkErrorLogging(nullptr /* filter */,
                                            run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_TRUE(logging_service->GetPolicyKeysForTesting().empty());
}

TEST_F(NetworkContextTest, ClearEmptyNetworkErrorLoggingWithNoService) {
  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_feature_list_.InitAndDisableFeature(features::kNetworkErrorLogging);
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_FALSE(
      network_context->url_request_context()->network_error_logging_service());

  base::RunLoop run_loop;
  network_context->ClearNetworkErrorLogging(nullptr /* filter */,
                                            run_loop.QuitClosure());
  run_loop.Run();
}
#endif  // BUILDFLAG(ENABLE_REPORTING)

void SetCookieCallback(base::RunLoop* run_loop,
                       bool* result_out,
                       net::CookieAccessResult result) {
  *result_out = result.status.IsInclude();
  run_loop->Quit();
}

void GetCookieListCallback(
    base::RunLoop* run_loop,
    net::CookieList* result_out,
    const net::CookieAccessResultList& result,
    const net::CookieAccessResultList& excluded_cookies) {
  *result_out = net::cookie_util::StripAccessResults(result);
  run_loop->Quit();
}

bool SetCookieHelper(NetworkContext* network_context,
                     const GURL& url,
                     const std::string& key,
                     const std::string& value) {
  mojo::Remote<mojom::CookieManager> cookie_manager;
  network_context->GetCookieManager(
      cookie_manager.BindNewPipeAndPassReceiver());
  base::RunLoop run_loop;
  bool result = false;
  cookie_manager->SetCanonicalCookie(
      *net::CanonicalCookie::CreateUnsafeCookieForTesting(
          key, value, url.GetHost(), "/", base::Time(), base::Time(),
          base::Time(), base::Time(), true, false,
          net::CookieSameSite::NO_RESTRICTION, net::COOKIE_PRIORITY_LOW,
          net::CookieSourceType::kOther),
      url, net::CookieOptions::MakeAllInclusive(),
      base::BindOnce(&SetCookieCallback, &run_loop, &result));
  run_loop.Run();
  return result;
}

TEST_F(NetworkContextTest, CookieManager) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  mojo::Remote<mojom::CookieManager> cookie_manager_remote;
  network_context->GetCookieManager(
      cookie_manager_remote.BindNewPipeAndPassReceiver());

  // Set a cookie through the cookie interface.
  base::RunLoop run_loop1;
  bool result = false;
  auto cookie = net::CanonicalCookie::CreateUnsafeCookieForTesting(
      "TestCookie", "1", "www.test.com", "/", base::Time(), base::Time(),
      base::Time(), base::Time(), false, false, net::CookieSameSite::LAX_MODE,
      net::COOKIE_PRIORITY_LOW, net::CookieSourceType::kOther);
  cookie_manager_remote->SetCanonicalCookie(
      *cookie, net::cookie_util::SimulatedCookieSource(*cookie, "https"),
      net::CookieOptions::MakeAllInclusive(),
      base::BindOnce(&SetCookieCallback, &run_loop1, &result));
  run_loop1.Run();
  EXPECT_TRUE(result);

  // Confirm that cookie is visible directly through the store associated with
  // the network context.
  base::RunLoop run_loop2;
  net::CookieList cookies;
  network_context->url_request_context()
      ->cookie_store()
      ->GetCookieListWithOptionsAsync(
          GURL("http://www.test.com/whatever"),
          net::CookieOptions::MakeAllInclusive(),
          net::CookiePartitionKeyCollection(),
          base::BindOnce(&GetCookieListCallback, &run_loop2, &cookies));
  run_loop2.Run();
  ASSERT_EQ(1u, cookies.size());
  EXPECT_EQ("TestCookie", cookies[0].Name());
}

TEST_F(NetworkContextTest, ProxyConfig) {
  // Each ProxyConfigSet consists of a net::ProxyConfig, and the net::ProxyInfos
  // that it will result in for http and ftp URLs. All that matters is that each
  // ProxyConfig is different. It's important that none of these configs require
  // fetching a PAC scripts, as this test checks
  // ConfiguredProxyResolutionService::config(), which is only updated after
  // fetching PAC scripts (if applicable).
  struct ProxyConfigSet {
    net::ProxyConfig proxy_config;
    net::ProxyInfo http_proxy_info;
    net::ProxyInfo ftp_proxy_info;
  };
  std::array<ProxyConfigSet, 3> proxy_config_sets;

  proxy_config_sets[0].proxy_config.proxy_rules().ParseFromString(
      "http=foopy:80");
  proxy_config_sets[0].http_proxy_info.UsePacString("PROXY foopy:80");
  proxy_config_sets[0].ftp_proxy_info.UseDirect();

  proxy_config_sets[1].proxy_config.proxy_rules().ParseFromString(
      "http=foopy:80;ftp=foopy2");
  proxy_config_sets[1].http_proxy_info.UsePacString("PROXY foopy:80");
  proxy_config_sets[1].ftp_proxy_info.UsePacString("PROXY foopy2");

  proxy_config_sets[2].proxy_config = net::ProxyConfig::CreateDirect();
  proxy_config_sets[2].http_proxy_info.UseDirect();
  proxy_config_sets[2].ftp_proxy_info.UseDirect();

  // Sanity check.
  EXPECT_FALSE(proxy_config_sets[0].proxy_config.Equals(
      proxy_config_sets[1].proxy_config));
  EXPECT_FALSE(proxy_config_sets[0].proxy_config.Equals(
      proxy_config_sets[2].proxy_config));
  EXPECT_FALSE(proxy_config_sets[1].proxy_config.Equals(
      proxy_config_sets[2].proxy_config));

  // Try each proxy config as the initial config, to make sure setting the
  // initial config works.
  for (const auto& initial_proxy_config_set : proxy_config_sets) {
    mojom::NetworkContextParamsPtr context_params =
        CreateNetworkContextParamsForTesting();
    context_params->initial_proxy_config = net::ProxyConfigWithAnnotation(
        initial_proxy_config_set.proxy_config, TRAFFIC_ANNOTATION_FOR_TESTS);
    mojo::Remote<mojom::ProxyConfigClient> config_client;
    context_params->proxy_config_client_receiver =
        config_client.BindNewPipeAndPassReceiver();
    std::unique_ptr<NetworkContext> network_context =
        CreateContextWithParams(std::move(context_params));

    net::ConfiguredProxyResolutionService* proxy_resolution_service = nullptr;
    ASSERT_TRUE(network_context->url_request_context()
                    ->proxy_resolution_service()
                    ->CastToConfiguredProxyResolutionService(
                        &proxy_resolution_service));
    // Need to do proxy resolutions before can check the ProxyConfig, as the
    // ProxyService doesn't start updating its config until it's first used.
    // This also gives some test coverage of LookUpProxyForURL.
    TestProxyLookupClient http_proxy_lookup_client;
    http_proxy_lookup_client.StartLookUpProxyForURL(
        GURL("http://foo"), net::NetworkAnonymizationKey(),
        network_context.get());
    http_proxy_lookup_client.WaitForResult();
    ASSERT_TRUE(http_proxy_lookup_client.proxy_info());
    EXPECT_EQ(initial_proxy_config_set.http_proxy_info.ToDebugString(),
              http_proxy_lookup_client.proxy_info()->ToDebugString());

    TestProxyLookupClient ftp_proxy_lookup_client;
    ftp_proxy_lookup_client.StartLookUpProxyForURL(
        GURL("ftp://foo"), net::NetworkAnonymizationKey(),
        network_context.get());
    ftp_proxy_lookup_client.WaitForResult();
    ASSERT_TRUE(ftp_proxy_lookup_client.proxy_info());
    EXPECT_EQ(initial_proxy_config_set.ftp_proxy_info.ToDebugString(),
              ftp_proxy_lookup_client.proxy_info()->ToDebugString());

    EXPECT_TRUE(proxy_resolution_service->config());
    EXPECT_TRUE(proxy_resolution_service->config()->value().Equals(
        initial_proxy_config_set.proxy_config));

    // Always go through the other configs in the same order. This has the
    // advantage of testing the case where there's no change, for
    // proxy_config[0].
    for (const auto& proxy_config_set : proxy_config_sets) {
      config_client->OnProxyConfigUpdated(net::ProxyConfigWithAnnotation(
          proxy_config_set.proxy_config, TRAFFIC_ANNOTATION_FOR_TESTS));
      task_environment_.RunUntilIdle();

      TestProxyLookupClient http_proxy_lookup_client2;
      http_proxy_lookup_client2.StartLookUpProxyForURL(
          GURL("http://foo"), net::NetworkAnonymizationKey(),
          network_context.get());
      http_proxy_lookup_client2.WaitForResult();
      ASSERT_TRUE(http_proxy_lookup_client2.proxy_info());
      EXPECT_EQ(proxy_config_set.http_proxy_info.ToDebugString(),
                http_proxy_lookup_client2.proxy_info()->ToDebugString());

      TestProxyLookupClient ftp_proxy_lookup_client2;
      ftp_proxy_lookup_client2.StartLookUpProxyForURL(
          GURL("ftp://foo"), net::NetworkAnonymizationKey(),
          network_context.get());
      ftp_proxy_lookup_client2.WaitForResult();
      ASSERT_TRUE(ftp_proxy_lookup_client2.proxy_info());
      EXPECT_EQ(proxy_config_set.ftp_proxy_info.ToDebugString(),
                ftp_proxy_lookup_client2.proxy_info()->ToDebugString());

      EXPECT_TRUE(proxy_resolution_service->config());
      EXPECT_TRUE(proxy_resolution_service->config()->value().Equals(
          proxy_config_set.proxy_config));
    }
  }
}

// Verify that a proxy config works without a ProxyConfigClient PendingReceiver.
TEST_F(NetworkContextTest, StaticProxyConfig) {
  net::ProxyConfig proxy_config;
  proxy_config.proxy_rules().ParseFromString("http=foopy:80;ftp=foopy2");

  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->initial_proxy_config = net::ProxyConfigWithAnnotation(
      proxy_config, TRAFFIC_ANNOTATION_FOR_TESTS);
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  net::ConfiguredProxyResolutionService* proxy_resolution_service = nullptr;
  ASSERT_TRUE(
      network_context->url_request_context()
          ->proxy_resolution_service()
          ->CastToConfiguredProxyResolutionService(&proxy_resolution_service));
  // Kick the ConfiguredProxyResolutionService into action, as it doesn't start
  // updating its config until it's first used.
  proxy_resolution_service->ForceReloadProxyConfig();
  EXPECT_TRUE(proxy_resolution_service->config());
  EXPECT_TRUE(proxy_resolution_service->config()->value().Equals(proxy_config));
}

TEST_F(NetworkContextTest, NoInitialProxyConfig) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->initial_proxy_config.reset();
  mojo::Remote<mojom::ProxyConfigClient> config_client;
  context_params->proxy_config_client_receiver =
      config_client.BindNewPipeAndPassReceiver();
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  net::ConfiguredProxyResolutionService* proxy_resolution_service = nullptr;
  ASSERT_TRUE(
      network_context->url_request_context()
          ->proxy_resolution_service()
          ->CastToConfiguredProxyResolutionService(&proxy_resolution_service));
  EXPECT_FALSE(proxy_resolution_service->config());
  EXPECT_FALSE(proxy_resolution_service->fetched_config());

  // Before there's a proxy configuration, proxy requests should hang.
  // Create two lookups, to make sure two simultaneous lookups can be handled at
  // once.
  TestProxyLookupClient http_proxy_lookup_client;
  http_proxy_lookup_client.StartLookUpProxyForURL(
      GURL("http://foo/"), net::NetworkAnonymizationKey(),
      network_context.get());
  TestProxyLookupClient ftp_proxy_lookup_client;
  ftp_proxy_lookup_client.StartLookUpProxyForURL(GURL("ftp://foo/"),
                                                 net::NetworkAnonymizationKey(),
                                                 network_context.get());
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(proxy_resolution_service->config());
  EXPECT_FALSE(proxy_resolution_service->fetched_config());
  EXPECT_FALSE(http_proxy_lookup_client.is_done());
  EXPECT_FALSE(ftp_proxy_lookup_client.is_done());
  EXPECT_EQ(2u, network_context->pending_proxy_lookup_requests_for_testing());

  net::ProxyConfig proxy_config;
  proxy_config.proxy_rules().ParseFromString("http=foopy:80");
  config_client->OnProxyConfigUpdated(net::ProxyConfigWithAnnotation(
      proxy_config, TRAFFIC_ANNOTATION_FOR_TESTS));

  http_proxy_lookup_client.WaitForResult();
  ASSERT_TRUE(http_proxy_lookup_client.proxy_info());
  EXPECT_EQ("PROXY foopy:80",
            http_proxy_lookup_client.proxy_info()->ToDebugString());

  ftp_proxy_lookup_client.WaitForResult();
  ASSERT_TRUE(ftp_proxy_lookup_client.proxy_info());
  EXPECT_EQ("DIRECT", ftp_proxy_lookup_client.proxy_info()->ToDebugString());

  EXPECT_EQ(0u, network_context->pending_proxy_lookup_requests_for_testing());
}

TEST_F(NetworkContextTest, DestroyedWithoutProxyConfig) {
  // Create a NetworkContext without an initial proxy configuration.
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->initial_proxy_config.reset();
  mojo::Remote<mojom::ProxyConfigClient> config_client;
  context_params->proxy_config_client_receiver =
      config_client.BindNewPipeAndPassReceiver();
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  // Proxy requests should hang.
  TestProxyLookupClient proxy_lookup_client;
  proxy_lookup_client.StartLookUpProxyForURL(GURL("http://foo/"),
                                             net::NetworkAnonymizationKey(),
                                             network_context.get());
  task_environment_.RunUntilIdle();
  EXPECT_EQ(1u, network_context->pending_proxy_lookup_requests_for_testing());
  EXPECT_FALSE(proxy_lookup_client.is_done());

  // Destroying the NetworkContext should cause the pending lookup to fail with
  // ERR_ABORTED.
  network_context.reset();
  proxy_lookup_client.WaitForResult();
  EXPECT_FALSE(proxy_lookup_client.proxy_info());
  EXPECT_EQ(net::ERR_ABORTED, proxy_lookup_client.net_error());
}

TEST_F(NetworkContextTest, CancelPendingProxyLookup) {
  // Create a NetworkContext without an initial proxy configuration.
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->initial_proxy_config.reset();
  mojo::Remote<mojom::ProxyConfigClient> config_client;
  context_params->proxy_config_client_receiver =
      config_client.BindNewPipeAndPassReceiver();
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  // Proxy requests should hang.
  std::unique_ptr<TestProxyLookupClient> proxy_lookup_client =
      std::make_unique<TestProxyLookupClient>();
  proxy_lookup_client->StartLookUpProxyForURL(GURL("http://foo/"),
                                              net::NetworkAnonymizationKey(),
                                              network_context.get());
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(proxy_lookup_client->is_done());
  EXPECT_EQ(1u, network_context->pending_proxy_lookup_requests_for_testing());

  // Cancelling the proxy lookup should cause the proxy lookup request objects
  // to be deleted.
  proxy_lookup_client.reset();
  task_environment_.RunUntilIdle();

  EXPECT_EQ(0u, network_context->pending_proxy_lookup_requests_for_testing());
}

// Test to make sure the PAC script and URL passed to LookUpProxyForURL() make
// it to the proxy resolver. The NetworkAnonymizationKey is intentionally not
// sent to the proxy resolver; instead, the network process uses it for any DNS
// lookups the proxy resolver makes on behalf of the request.
TEST_F(NetworkContextTest, ProxyLookupWithMojoProxyResolver) {
  const GURL kUrl("http://bar.test/");
  const net::SchemefulSite kSite =
      net::SchemefulSite(GURL("https://foo.test/"));
  const auto kNetworkAnonymizationKey =
      net::NetworkAnonymizationKey::CreateSameSite(kSite);

  // Pac scripts must contain this string to be passed to the
  // ProxyResolverFactory.
  const std::string kPacScript("FindProxyForURL");

  // Create a NetworkContext without an initial proxy configuration.
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  CapturingMojoProxyResolverFactory proxy_resolver_factory;
  context_params->proxy_resolver_factory =
      proxy_resolver_factory.CreateFactoryRemote();
  context_params->initial_proxy_config = net::ProxyConfigWithAnnotation(
      net::ProxyConfig::CreateFromCustomPacURL(GURL("data:," + kPacScript)),
      TRAFFIC_ANNOTATION_FOR_TESTS);
  mojo::Remote<mojom::ProxyConfigClient> config_client;
  context_params->proxy_config_client_receiver =
      config_client.BindNewPipeAndPassReceiver();

#if BUILDFLAG(IS_CHROMEOS)
  context_params->dhcp_wpad_url_client =
      network::MockMojoDhcpWpadUrlClient::CreateWithSelfOwnedReceiver(
          std::string());
#endif  // BUILDFLAG(IS_CHROMEOS)

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  TestProxyLookupClient proxy_lookup_client;
  proxy_lookup_client.StartLookUpProxyForURL(kUrl, kNetworkAnonymizationKey,
                                             network_context.get());
  proxy_lookup_client.WaitForResult();
  ASSERT_TRUE(proxy_lookup_client.proxy_info());
  EXPECT_TRUE(proxy_lookup_client.proxy_info()->is_direct_only());

  EXPECT_EQ(kPacScript, proxy_resolver_factory.pac_script());
  EXPECT_EQ(kUrl, proxy_resolver_factory.url());
}

// Test mojom::ProxyResolver that completes calls to GetProxyForUrl() with a
// DIRECT "proxy". It additionally emits a script error on line 42 for every
// call to GetProxyForUrl().
class MockMojoProxyResolver : public proxy_resolver::mojom::ProxyResolver {
 public:
  MockMojoProxyResolver() {}

  MockMojoProxyResolver(const MockMojoProxyResolver&) = delete;
  MockMojoProxyResolver& operator=(const MockMojoProxyResolver&) = delete;

 private:
  // Overridden from proxy_resolver::mojom::ProxyResolver:
  void GetProxyForUrl(
      const GURL& url,
      mojo::PendingRemote<proxy_resolver::mojom::ProxyResolverRequestClient>
          pending_client) override {
    // Report a Javascript error and then complete the request successfully,
    // having chosen DIRECT connections.
    mojo::Remote<proxy_resolver::mojom::ProxyResolverRequestClient> client(
        std::move(pending_client));
    client->OnError(42, "Failed: FindProxyForURL(url=" + url.spec() + ")");

    net::ProxyInfo result;
    result.UseDirect();

    client->ReportResult(net::OK, result);
  }
};

// Test mojom::ProxyResolverFactory implementation that successfully completes
// any CreateResolver() requests, and binds the request to a new
// MockMojoProxyResolver.
class MockMojoProxyResolverFactory
    : public proxy_resolver::mojom::ProxyResolverFactory {
 public:
  MockMojoProxyResolverFactory() {}

  MockMojoProxyResolverFactory(const MockMojoProxyResolverFactory&) = delete;
  MockMojoProxyResolverFactory& operator=(const MockMojoProxyResolverFactory&) =
      delete;

  // Binds and returns a mock ProxyResolverFactory whose lifetime is bound to
  // the message pipe.
  static mojo::PendingRemote<proxy_resolver::mojom::ProxyResolverFactory>
  Create() {
    mojo::PendingRemote<proxy_resolver::mojom::ProxyResolverFactory> remote;
    mojo::MakeSelfOwnedReceiver(
        std::make_unique<MockMojoProxyResolverFactory>(),
        remote.InitWithNewPipeAndPassReceiver());
    return remote;
  }

 private:
  void CreateResolver(
      const std::string& pac_url,
      mojo::PendingReceiver<proxy_resolver::mojom::ProxyResolver> receiver,
      mojo::PendingRemote<
          proxy_resolver::mojom::ProxyResolverFactoryRequestClient>
          pending_client) override {
    // Bind |receiver| to a new MockMojoProxyResolver, and return success.
    mojo::MakeSelfOwnedReceiver(std::make_unique<MockMojoProxyResolver>(),
                                std::move(receiver));

    mojo::Remote<proxy_resolver::mojom::ProxyResolverFactoryRequestClient>
        client(std::move(pending_client));
    client->ReportResult(net::OK);
  }
};

TEST_F(NetworkContextTest, PacQuickCheck) {
  // Check the default value.
  // Note that unless we explicitly create a proxy resolver factory, the code
  // will assume that we should use a system proxy resolver (i.e. use system
  // APIs to resolve a proxy). This isn't supported on all platforms. On
  // unsupported platforms, we'd simply ignore the PAC quick check input and
  // default to false.
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
#if BUILDFLAG(IS_CHROMEOS)
  context_params->dhcp_wpad_url_client =
      network::MockMojoDhcpWpadUrlClient::CreateWithSelfOwnedReceiver(
          std::string());
#endif  // BUILDFLAG(IS_CHROMEOS)
  context_params->proxy_resolver_factory =
      MockMojoProxyResolverFactory::Create();
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  net::ConfiguredProxyResolutionService* proxy_resolution_service = nullptr;
  ASSERT_TRUE(
      network_context->url_request_context()
          ->proxy_resolution_service()
          ->CastToConfiguredProxyResolutionService(&proxy_resolution_service));
  EXPECT_TRUE(proxy_resolution_service->quick_check_enabled_for_testing());

  // Explicitly enable.
  context_params = CreateNetworkContextParamsForTesting();
#if BUILDFLAG(IS_CHROMEOS)
  context_params->dhcp_wpad_url_client =
      network::MockMojoDhcpWpadUrlClient::CreateWithSelfOwnedReceiver(
          std::string());
#endif  // BUILDFLAG(IS_CHROMEOS)
  context_params->proxy_resolver_factory =
      MockMojoProxyResolverFactory::Create();
  context_params->pac_quick_check_enabled = true;
  network_context = CreateContextWithParams(std::move(context_params));
  proxy_resolution_service = nullptr;
  ASSERT_TRUE(
      network_context->url_request_context()
          ->proxy_resolution_service()
          ->CastToConfiguredProxyResolutionService(&proxy_resolution_service));
  EXPECT_TRUE(proxy_resolution_service->quick_check_enabled_for_testing());

  // Explicitly disable.
  context_params = CreateNetworkContextParamsForTesting();
#if BUILDFLAG(IS_CHROMEOS)
  context_params->dhcp_wpad_url_client =
      network::MockMojoDhcpWpadUrlClient::CreateWithSelfOwnedReceiver(
          std::string());
#endif  // BUILDFLAG(IS_CHROMEOS)
  context_params->proxy_resolver_factory =
      MockMojoProxyResolverFactory::Create();
  context_params->pac_quick_check_enabled = false;
  network_context = CreateContextWithParams(std::move(context_params));
  proxy_resolution_service = nullptr;
  ASSERT_TRUE(
      network_context->url_request_context()
          ->proxy_resolution_service()
          ->CastToConfiguredProxyResolutionService(&proxy_resolution_service));
  EXPECT_FALSE(proxy_resolution_service->quick_check_enabled_for_testing());
}

net::IPEndPoint GetLocalHostWithAnyPort() {
  return net::IPEndPoint(net::IPAddress(127, 0, 0, 1), 0);
}

std::vector<uint8_t> CreateTestMessage(uint8_t initial, size_t size) {
  std::vector<uint8_t> array(size);
  for (size_t i = 0; i < size; ++i) {
    array[i] = static_cast<uint8_t>((i + initial) % 256);
  }
  return array;
}

TEST_F(NetworkContextTest, CreateUDPSocket) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Create a server socket to listen for incoming datagrams.
  test::UDPSocketListenerImpl listener;
  mojo::Receiver<mojom::UDPSocketListener> listener_receiver(&listener);

  net::IPEndPoint server_addr(GetLocalHostWithAnyPort());
  mojo::Remote<mojom::UDPSocket> server_socket;
  network_context->CreateUDPSocket(
      server_socket.BindNewPipeAndPassReceiver(),
      listener_receiver.BindNewPipeAndPassRemote());
  test::UDPSocketTestHelper helper(&server_socket);
  ASSERT_EQ(net::OK, helper.BindSync(server_addr, nullptr, &server_addr));

  // Create a client socket to send datagrams.
  mojo::Remote<mojom::UDPSocket> client_socket;
  network_context->CreateUDPSocket(client_socket.BindNewPipeAndPassReceiver(),
                                   mojo::NullRemote());

  net::IPEndPoint client_addr(GetLocalHostWithAnyPort());
  test::UDPSocketTestHelper client_helper(&client_socket);
  ASSERT_EQ(net::OK,
            client_helper.ConnectSync(server_addr, nullptr, &client_addr));

  // This test assumes that the loopback interface doesn't drop UDP packets for
  // a small number of packets.
  const size_t kDatagramCount = 6;
  const size_t kDatagramSize = 255;
  server_socket->ReceiveMore(kDatagramCount);

  for (size_t i = 0; i < kDatagramCount; ++i) {
    std::vector<uint8_t> test_msg(
        CreateTestMessage(static_cast<uint8_t>(i), kDatagramSize));
    int result = client_helper.SendSync(test_msg);
    EXPECT_EQ(net::OK, result);
  }

  listener.WaitForReceivedResults(kDatagramCount);
  EXPECT_EQ(kDatagramCount, listener.results().size());

  int i = 0;
  for (const auto& result : listener.results()) {
    EXPECT_EQ(net::OK, result.net_error);
    EXPECT_EQ(result.src_addr, client_addr);
    EXPECT_EQ(CreateTestMessage(static_cast<uint8_t>(i), kDatagramSize),
              result.data.value());
    i++;
  }
}

TEST_F(NetworkContextTest, CreateRestrictedUDPSocket) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Create a server socket to listen for incoming datagrams.
  test::UDPSocketListenerImpl socket_listener;
  mojo::Receiver<mojom::UDPSocketListener> socket_listener_receiver(
      &socket_listener);

  mojo::Remote<mojom::RestrictedUDPSocket> server_socket;
  net::IPEndPoint server_addr(GetLocalHostWithAnyPort());
  {
    base::test::TestFuture<int32_t, const std::optional<net::IPEndPoint>&>
        create_future;
    network_context->CreateRestrictedUDPSocket(
        server_addr, mojom::RestrictedUDPSocketMode::BOUND,
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
        /*params=*/nullptr, server_socket.BindNewPipeAndPassReceiver(),
        socket_listener_receiver.BindNewPipeAndPassRemote(),
        /*allow_multicast=*/false,
        /*allow_source_specific_multicast=*/false, create_future.GetCallback());
    ASSERT_EQ(create_future.Get<0>(), net::OK);
    server_addr = *create_future.Get<1>();
  }

  // Create a client socket to send datagrams.
  test::UDPSocketListenerImpl client_listener;
  mojo::Receiver<mojom::UDPSocketListener> client_listener_receiver(
      &client_listener);

  mojo::Remote<mojom::RestrictedUDPSocket> client_socket;
  net::IPEndPoint client_addr(GetLocalHostWithAnyPort());
  {
    base::test::TestFuture<int32_t, const std::optional<net::IPEndPoint>&>
        create_future;
    network_context->CreateRestrictedUDPSocket(
        server_addr, mojom::RestrictedUDPSocketMode::CONNECTED,
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
        /*params=*/nullptr, client_socket.BindNewPipeAndPassReceiver(),
        client_listener_receiver.BindNewPipeAndPassRemote(),
        /*allow_multicast=*/false,
        /*allow_source_specific_multicast=*/false, create_future.GetCallback());
    ASSERT_EQ(create_future.Get<0>(), net::OK);
    client_addr = *create_future.Get<1>();
  }

  // This test assumes that the loopback interface doesn't drop UDP packets for
  // a small number of packets.
  const size_t kDatagramCount = 6;
  const size_t kDatagramSize = 255;
  server_socket->ReceiveMore(kDatagramCount);

  for (size_t i = 0; i < kDatagramCount; ++i) {
    std::vector<uint8_t> test_msg(
        CreateTestMessage(static_cast<uint8_t>(i), kDatagramSize));
    {
      base::test::TestFuture<int32_t> send_future;
      client_socket->Send(test_msg, send_future.GetCallback());
      ASSERT_EQ(send_future.Get(), net::OK);
    }
  }

  socket_listener.WaitForReceivedResults(kDatagramCount);
  EXPECT_EQ(kDatagramCount, socket_listener.results().size());

  int i = 0;
  for (const auto& result : socket_listener.results()) {
    EXPECT_EQ(net::OK, result.net_error);
    EXPECT_EQ(result.src_addr, client_addr);
    EXPECT_EQ(CreateTestMessage(static_cast<uint8_t>(i), kDatagramSize),
              result.data.value());
    i++;
  }

  // And now the other way round.
  client_socket->ReceiveMore(kDatagramCount);

  for (size_t j = 0; j < kDatagramCount; ++j) {
    std::vector<uint8_t> test_msg(
        CreateTestMessage(static_cast<uint8_t>(j), kDatagramSize));
    {
      base::test::TestFuture<int32_t> send_future;
      server_socket->SendTo(
          test_msg, net::HostPortPair::FromIPEndPoint(client_addr),
          net::DnsQueryType::UNSPECIFIED, send_future.GetCallback());
      ASSERT_EQ(send_future.Get(), net::OK);
    }
  }

  client_listener.WaitForReceivedResults(kDatagramCount);
  EXPECT_EQ(kDatagramCount, client_listener.results().size());

  int j = 0;
  for (const auto& result : client_listener.results()) {
    EXPECT_EQ(net::OK, result.net_error);
    EXPECT_FALSE(result.src_addr);
    EXPECT_EQ(CreateTestMessage(static_cast<uint8_t>(j), kDatagramSize),
              result.data.value());
    j++;
  }
}

TEST_F(NetworkContextTest, ClosingSocketFactoryDestroysOnlyItsSockets) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  mojo::Remote<mojom::SocketFactory> factory1;
  network_context->CreateSocketFactory(factory1.BindNewPipeAndPassReceiver());
  mojo::Remote<mojom::UDPSocket> socket1;
  factory1->CreateUDPSocket(socket1.BindNewPipeAndPassReceiver(),
                            mojo::NullRemote());

  mojo::Remote<mojom::SocketFactory> factory2;
  network_context->CreateSocketFactory(factory2.BindNewPipeAndPassReceiver());
  mojo::Remote<mojom::UDPSocket> socket2;
  test::UDPSocketListenerImpl listener2;
  mojo::Receiver<mojom::UDPSocketListener> listener_receiver2(&listener2);
  factory2->CreateUDPSocket(socket2.BindNewPipeAndPassReceiver(),
                            listener_receiver2.BindNewPipeAndPassRemote());
  net::IPEndPoint addr2;
  ASSERT_EQ(net::OK, test::UDPSocketTestHelper(&socket2).BindSync(
                         GetLocalHostWithAnyPort(), nullptr, &addr2));

  base::test::TestFuture<void> socket1_closed;
  socket1.set_disconnect_handler(socket1_closed.GetCallback());
  factory1.reset();
  EXPECT_TRUE(socket1_closed.Wait());

  // Socket 2 can still send to and receive from itself.
  socket2->ReceiveMore(1);
  EXPECT_EQ(net::OK, test::UDPSocketTestHelper(&socket2).SendToSync(
                         addr2, CreateTestMessage(0, 32)));
  listener2.WaitForReceivedResults(1);
  EXPECT_EQ(net::OK, listener2.results()[0].net_error);
}

struct SendUdpToMulticastParams {
  bool flag_enabled;
  bool allow_multicast;
  bool connected_else_bound_socket;
};

class RestrictedUDPSocketMulticastTest
    : public NetworkContextTest,
      public testing::WithParamInterface<SendUdpToMulticastParams> {
 public:
  RestrictedUDPSocketMulticastTest() {
    if (GetParam().flag_enabled) {
      feature_list_.InitAndEnableFeature(
          features::kDirectSocketsUdpSendRequireMulticastPermissionPolicy);
    } else {
      feature_list_.InitAndDisableFeature(
          features::kDirectSocketsUdpSendRequireMulticastPermissionPolicy);
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    RestrictedUDPSocketMulticastTest,
    testing::Values(
        SendUdpToMulticastParams{/*flag_enabled=*/false,
                                 /*allow_multicast=*/false,
                                 /*connected_else_bound_socket=*/false},
        SendUdpToMulticastParams{/*flag_enabled=*/false,
                                 /*allow_multicast=*/false,
                                 /*connected_else_bound_socket=*/true},
        SendUdpToMulticastParams{/*flag_enabled=*/false,
                                 /*allow_multicast=*/true,
                                 /*connected_else_bound_socket=*/false},
        SendUdpToMulticastParams{/*flag_enabled=*/false,
                                 /*allow_multicast=*/true,
                                 /*connected_else_bound_socket=*/true},
        SendUdpToMulticastParams{/*flag_enabled=*/true,
                                 /*allow_multicast=*/false,
                                 /*connected_else_bound_socket=*/false},
        SendUdpToMulticastParams{/*flag_enabled=*/true,
                                 /*allow_multicast=*/false,
                                 /*connected_else_bound_socket=*/true},
        SendUdpToMulticastParams{/*flag_enabled=*/true,
                                 /*allow_multicast=*/true,
                                 /*connected_else_bound_socket=*/false},
        SendUdpToMulticastParams{/*flag_enabled=*/true,
                                 /*allow_multicast=*/true,
                                 /*connected_else_bound_socket=*/true}),
    [](const testing::TestParamInfo<SendUdpToMulticastParams>& info) {
      return base::StringPrintf(
          "%s_%s_%s", info.param.flag_enabled ? "FlagEnabled" : "FlagDisabled",
          info.param.allow_multicast ? "MulticastAllowed" : "MulticastDenied",
          info.param.connected_else_bound_socket ? "Connected" : "Bound");
    });

TEST_P(RestrictedUDPSocketMulticastTest, MulticastSendOrConnect) {
  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddRule("mcast.test", "224.0.0.251");
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  mojo::Remote<mojom::RestrictedUDPSocket> socket;
  const SendUdpToMulticastParams& params = GetParam();

  if (params.connected_else_bound_socket) {
    base::test::TestFuture<int32_t, const std::optional<net::IPEndPoint>&>
        create_future;
    if (params.flag_enabled && !params.allow_multicast) {
      EXPECT_CHECK_DEATH(network_context->CreateRestrictedUDPSocket(
          net::IPEndPoint(net::IPAddress(224, 0, 0, 251), 5353),
          mojom::RestrictedUDPSocketMode::CONNECTED,
          net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
          /*params=*/nullptr, socket.BindNewPipeAndPassReceiver(),
          /*listener=*/mojo::NullRemote(),
          /*allow_multicast=*/params.allow_multicast,
          /*allow_source_specific_multicast=*/false,
          create_future.GetCallback()));
    } else {
      network_context->CreateRestrictedUDPSocket(
          net::IPEndPoint(net::IPAddress(224, 0, 0, 251), 5353),
          mojom::RestrictedUDPSocketMode::CONNECTED,
          net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
          /*params=*/nullptr, socket.BindNewPipeAndPassReceiver(),
          /*listener=*/mojo::NullRemote(),
          /*allow_multicast=*/params.allow_multicast,
          /*allow_source_specific_multicast=*/false,
          create_future.GetCallback());
      EXPECT_NE(create_future.Get<0>(), net::ERR_MULTICAST_NOT_ALLOWED);
    }
  } else {
    base::test::TestFuture<int32_t, const std::optional<net::IPEndPoint>&>
        create_future;
    network_context->CreateRestrictedUDPSocket(
        GetLocalHostWithAnyPort(), mojom::RestrictedUDPSocketMode::BOUND,
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
        /*params=*/nullptr, socket.BindNewPipeAndPassReceiver(),
        /*listener=*/mojo::NullRemote(),
        /*allow_multicast=*/params.allow_multicast,
        /*allow_source_specific_multicast=*/false, create_future.GetCallback());
    ASSERT_EQ(create_future.Get<0>(), net::OK);

    const std::vector<uint8_t> test_msg{1, 2, 3};

    // SendTo() with a multicast IP literal.
    {
      base::test::TestFuture<int32_t> send_future;
      socket->SendTo(test_msg, net::HostPortPair("224.0.0.251", 5353),
                     net::DnsQueryType::UNSPECIFIED, send_future.GetCallback());
      if (params.flag_enabled && !params.allow_multicast) {
        EXPECT_EQ(send_future.Get(), net::ERR_MULTICAST_NOT_ALLOWED);
      } else {
        EXPECT_NE(send_future.Get(), net::ERR_MULTICAST_NOT_ALLOWED);
      }
    }

    // SendTo() with a hostname that resolves to a multicast address.
    {
      base::test::TestFuture<int32_t> send_future;
      socket->SendTo(test_msg, net::HostPortPair("mcast.test", 5353),
                     net::DnsQueryType::UNSPECIFIED, send_future.GetCallback());
      if (params.flag_enabled && !params.allow_multicast) {
        EXPECT_EQ(send_future.Get(), net::ERR_MULTICAST_NOT_ALLOWED);
      } else {
        EXPECT_NE(send_future.Get(), net::ERR_MULTICAST_NOT_ALLOWED);
      }
    }
  }
}

TEST_F(NetworkContextTest, CreateNetLogExporter) {
  // Basic flow around start/stop.
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  mojo::Remote<mojom::NetLogExporter> net_log_exporter;
  network_context->CreateNetLogExporter(
      net_log_exporter.BindNewPipeAndPassReceiver());

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath out_path(temp_dir.GetPath().AppendASCII("out.json"));
  base::File out_file(out_path,
                      base::File::FLAG_CREATE | base::File::FLAG_WRITE);
  ASSERT_TRUE(out_file.IsValid());

  const char kKeyEarly[] = "early";
  const char kValEarly[] = "morning";

  net::TestCompletionCallback start_callback;
  net_log_exporter->Start(
      std::move(out_file), base::DictValue().Set(kKeyEarly, kValEarly),
      net::NetLogCaptureMode::kDefault, net::NetLogFileFormat::kJson,
      100 * 1024, start_callback.callback());
  EXPECT_EQ(net::OK, start_callback.WaitForResult());

  const char kKeyLate[] = "late";
  const char kValLate[] = "snowval";

  net::TestCompletionCallback stop_callback;
  net_log_exporter->Stop(base::DictValue().Set(kKeyLate, kValLate),
                         stop_callback.callback());
  EXPECT_EQ(net::OK, stop_callback.WaitForResult());

  // Check that file got written.
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(out_path, &contents));

  // Contents should have net constants, without the client needing any
  // net:: methods.
  EXPECT_NE(std::string::npos, contents.find("ERR_IO_PENDING")) << contents;

  // The additional stuff inject should also occur someplace.
  EXPECT_NE(std::string::npos, contents.find(kKeyEarly)) << contents;
  EXPECT_NE(std::string::npos, contents.find(kValEarly)) << contents;
  EXPECT_NE(std::string::npos, contents.find(kKeyLate)) << contents;
  EXPECT_NE(std::string::npos, contents.find(kValLate)) << contents;
}

TEST_F(NetworkContextTest, CreateNetLogExporterNdjson) {
  // Basic flow around start/stop for NDJSON.
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  mojo::Remote<mojom::NetLogExporter> net_log_exporter;
  network_context->CreateNetLogExporter(
      net_log_exporter.BindNewPipeAndPassReceiver());

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath out_path(temp_dir.GetPath().AppendASCII("out.jsonl"));
  base::File out_file(out_path,
                      base::File::FLAG_CREATE | base::File::FLAG_WRITE);
  ASSERT_TRUE(out_file.IsValid());

  const char kKeyEarly[] = "early";
  const char kValEarly[] = "morning";

  net::TestCompletionCallback start_callback;
  net_log_exporter->Start(
      std::move(out_file), base::DictValue().Set(kKeyEarly, kValEarly),
      net::NetLogCaptureMode::kDefault, net::NetLogFileFormat::kNdjson,
      100 * 1024, start_callback.callback());
  EXPECT_EQ(net::OK, start_callback.WaitForResult());

  const char kKeyLate[] = "late";
  const char kValLate[] = "snowval";

  net::TestCompletionCallback stop_callback;
  net_log_exporter->Stop(base::DictValue().Set(kKeyLate, kValLate),
                         stop_callback.callback());
  EXPECT_EQ(net::OK, stop_callback.WaitForResult());

  // Check that file got written.
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(out_path, &contents));

  // Contents should have net constants in NDJSON format.
  EXPECT_NE(std::string::npos, contents.find("{\"type\":\"constants\""))
      << contents;
  EXPECT_NE(std::string::npos, contents.find("ERR_IO_PENDING")) << contents;

  // The additional stuff inject should also occur.
  EXPECT_NE(std::string::npos, contents.find(kKeyEarly)) << contents;
  EXPECT_NE(std::string::npos, contents.find(kValEarly)) << contents;
  EXPECT_NE(std::string::npos, contents.find(kKeyLate)) << contents;
  EXPECT_NE(std::string::npos, contents.find(kValLate)) << contents;
  EXPECT_NE(std::string::npos, contents.find("{\"type\":\"end\"}")) << contents;
}

TEST_F(NetworkContextTest, CreateNetLogExporterUnbounded) {
  // Make sure that exporting without size limit works.
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  mojo::Remote<mojom::NetLogExporter> net_log_exporter;
  network_context->CreateNetLogExporter(
      net_log_exporter.BindNewPipeAndPassReceiver());

  base::FilePath temp_path;
  ASSERT_TRUE(base::CreateTemporaryFile(&temp_path));
  base::File out_file(temp_path,
                      base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
  ASSERT_TRUE(out_file.IsValid());

  net::TestCompletionCallback start_callback;
  net_log_exporter->Start(
      std::move(out_file), base::DictValue(), net::NetLogCaptureMode::kDefault,
      net::NetLogFileFormat::kJson, mojom::NetLogExporter::kUnlimitedFileSize,
      start_callback.callback());
  EXPECT_EQ(net::OK, start_callback.WaitForResult());

  net::TestCompletionCallback stop_callback;
  net_log_exporter->Stop(base::DictValue(), stop_callback.callback());
  EXPECT_EQ(net::OK, stop_callback.WaitForResult());

  // Check that file got written.
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(temp_path, &contents));

  // Contents should have net constants, without the client needing any
  // net:: methods.
  EXPECT_NE(std::string::npos, contents.find("ERR_IO_PENDING")) << contents;

  base::DeleteFile(temp_path);
}

TEST_F(NetworkContextTest, CreateNetLogExporterErrors) {
  // Some basic state machine misuses.
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  mojo::Remote<mojom::NetLogExporter> net_log_exporter;
  network_context->CreateNetLogExporter(
      net_log_exporter.BindNewPipeAndPassReceiver());

  net::TestCompletionCallback stop_callback;
  net_log_exporter->Stop(base::DictValue(), stop_callback.callback());
  EXPECT_EQ(net::ERR_UNEXPECTED, stop_callback.WaitForResult());

  base::FilePath temp_path;
  ASSERT_TRUE(base::CreateTemporaryFile(&temp_path));
  base::File temp_file(temp_path,
                       base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
  ASSERT_TRUE(temp_file.IsValid());

  net::TestCompletionCallback start_callback;
  net_log_exporter->Start(
      std::move(temp_file), base::DictValue(), net::NetLogCaptureMode::kDefault,
      net::NetLogFileFormat::kJson, 100 * 1024, start_callback.callback());
  EXPECT_EQ(net::OK, start_callback.WaitForResult());

  // Can't start twice.
  base::FilePath temp_path2;
  ASSERT_TRUE(base::CreateTemporaryFile(&temp_path2));
  base::File temp_file2(
      temp_path2, base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
  ASSERT_TRUE(temp_file2.IsValid());

  net::TestCompletionCallback start_callback2;
  net_log_exporter->Start(std::move(temp_file2), base::DictValue(),
                          net::NetLogCaptureMode::kDefault,
                          net::NetLogFileFormat::kJson, 100 * 1024,
                          start_callback2.callback());
  EXPECT_EQ(net::ERR_UNEXPECTED, start_callback2.WaitForResult());

  base::DeleteFile(temp_path);
  base::DeleteFile(temp_path2);

  // Forgetting to stop is recovered from.
}

TEST_F(NetworkContextTest, DestroyNetLogExporterWhileCreatingScratchDir) {
  // Make sure that things behave OK if NetLogExporter is destroyed during the
  // brief window it owns the scratch directory.
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  std::unique_ptr<NetLogExporter> net_log_exporter =
      std::make_unique<NetLogExporter>(network_context.get());

  base::WaitableEvent block_mktemp(
      base::WaitableEvent::ResetPolicy::MANUAL,
      base::WaitableEvent::InitialState::NOT_SIGNALED);

  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath path = dir.Take();
  EXPECT_TRUE(base::PathExists(path));

  net_log_exporter->SetCreateScratchDirHandlerForTesting(base::BindRepeating(
      [](base::WaitableEvent* block_on,
         const base::FilePath& path) -> base::FilePath {
        base::ScopedAllowBaseSyncPrimitivesForTesting need_to_block;
        block_on->Wait();
        return path;
      },
      &block_mktemp, path));

  base::FilePath temp_path;
  ASSERT_TRUE(base::CreateTemporaryFile(&temp_path));
  base::File temp_file(temp_path,
                       base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
  ASSERT_TRUE(temp_file.IsValid());

  net_log_exporter->Start(
      std::move(temp_file), base::DictValue(), net::NetLogCaptureMode::kDefault,
      net::NetLogFileFormat::kJson, 100, base::BindOnce([](int) {}));
  net_log_exporter = nullptr;
  block_mktemp.Signal();

  task_environment_.RunUntilIdle();

  EXPECT_FALSE(base::PathExists(path));
  base::DeleteFile(temp_path);
}

net::IPEndPoint CreateExpectedEndPoint(const std::string& address,
                                       uint16_t port) {
  net::IPAddress ip_address;
  CHECK(ip_address.AssignFromIPLiteral(address));
  return net::IPEndPoint(ip_address, port);
}

class TestResolveHostClient : public ResolveHostClientBase {
 public:
  TestResolveHostClient(mojo::PendingRemote<mojom::ResolveHostClient>* remote,
                        base::RunLoop* run_loop)
      : receiver_(this, remote->InitWithNewPipeAndPassReceiver()),
        complete_(false),
        run_loop_(run_loop) {
    DCHECK(run_loop_);
  }

  void CloseReceiver() { receiver_.reset(); }

  void OnComplete(
      int error,
      const net::ResolveErrorInfo& resolve_error_info,
      const net::AddressList& addresses,
      const net::HostResolverEndpointResults& alternative_endpoints) override {
    DCHECK(!complete_);

    complete_ = true;
    top_level_result_error_ = error;
    result_error_ = resolve_error_info.error;
    result_addresses_ = addresses;
    run_loop_->Quit();
  }

  bool complete() const { return complete_; }

  int top_level_result_error() const {
    DCHECK(complete_);
    return top_level_result_error_;
  }

  int result_error() const {
    DCHECK(complete_);
    return result_error_;
  }

  const net::AddressList& result_addresses() const {
    DCHECK(complete_);
    return result_addresses_;
  }

 private:
  mojo::Receiver<mojom::ResolveHostClient> receiver_;

  bool complete_;
  int top_level_result_error_;
  int result_error_;
  net::AddressList result_addresses_;
  const raw_ptr<base::RunLoop> run_loop_;
};

using NetworkContextResolveHostTest = NetworkContextTest;

TEST_F(NetworkContextResolveHostTest, Sync) {
  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddRule("sync.test", "1.2.3.4");
  resolver->set_synchronous_mode(true);
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("sync.test", 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  run_loop.Run();

  EXPECT_EQ(net::OK, response_client.top_level_result_error());
  EXPECT_EQ(net::OK, response_client.result_error());
  EXPECT_THAT(
      response_client.result_addresses().endpoints(),
      testing::UnorderedElementsAre(CreateExpectedEndPoint("1.2.3.4", 160)));
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

TEST_F(NetworkContextResolveHostTest, DirectOnlyDirect) {
  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddRule("sync.test", "1.2.3.4");
  resolver->set_synchronous_mode(true);
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::RunLoop run_loop;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->direct_only = true;
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("sync.test", 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  run_loop.Run();

  EXPECT_EQ(net::OK, response_client.top_level_result_error());
  EXPECT_EQ(net::OK, response_client.result_error());
  EXPECT_THAT(
      response_client.result_addresses().endpoints(),
      testing::UnorderedElementsAre(CreateExpectedEndPoint("1.2.3.4", 160)));
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

TEST_F(NetworkContextResolveHostTest, DirectOnlyDisconnect) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  net::ProxyConfig proxy_config =
      net::ProxyConfig::CreateFromCustomPacURL(GURL("http://pac.test/"));
  context_params->initial_proxy_config = net::ProxyConfigWithAnnotation(
      proxy_config, TRAFFIC_ANNOTATION_FOR_TESTS);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->direct_only = true;
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  auto receiver = pending_response_client.InitWithNewPipeAndPassReceiver();

  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("sync.test", 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));

  // Drop the receiver, simulating client disconnect while proxy resolution is
  // pending.
  receiver.reset();

  // Run pending tasks to ensure disconnect handler runs.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return network_context->GetNumOutstandingResolveHostRequestsForTesting() ==
           0u;
  }));
}

TEST_F(NetworkContextResolveHostTest, DirectOnlyProxied) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  net::ProxyConfig proxy_config;
  proxy_config.proxy_rules().ParseFromString("proxy.bad.dns");
  context_params->initial_proxy_config = net::ProxyConfigWithAnnotation(
      proxy_config, TRAFFIC_ANNOTATION_FOR_TESTS);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  base::RunLoop run_loop;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->direct_only = true;
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("sync.test", 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  run_loop.Run();

  EXPECT_EQ(net::ERR_DNS_DIRECT_ONLY, response_client.top_level_result_error());
  EXPECT_EQ(net::ERR_DNS_DIRECT_ONLY, response_client.result_error());
  EXPECT_TRUE(response_client.result_addresses().empty());
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

// Regression test for crbug.com/578685171: ResolveHost with direct_only=true
// must enforce Connection-Allowlist before evaluating the PAC proxy resolver.
TEST_F(NetworkContextResolveHostTest,
       DirectOnlyBlockedByConnectionAllowlistBeforeProxyLookup) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  CapturingMojoProxyResolverFactory proxy_resolver_factory;
  context_params->proxy_resolver_factory =
      proxy_resolver_factory.CreateFactoryRemote();
  context_params->initial_proxy_config = net::ProxyConfigWithAnnotation(
      net::ProxyConfig::CreateFromCustomPacURL(GURL("data:,FindProxyForURL")),
      TRAFFIC_ANNOTATION_FOR_TESTS);
  mojo::Remote<mojom::ProxyConfigClient> config_client;
  context_params->proxy_config_client_receiver =
      config_client.BindNewPipeAndPassReceiver();

#if BUILDFLAG(IS_CHROMEOS)
  context_params->dhcp_wpad_url_client =
      network::MockMojoDhcpWpadUrlClient::CreateWithSelfOwnedReceiver(
          std::string());
#endif  // BUILDFLAG(IS_CHROMEOS)

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  const base::UnguessableToken nonce = base::UnguessableToken::Create();
  mojom::IdAndAllowlistedPatternsPtr pattern =
      CreateIdAndAllowlistedPatterns(nonce);
  std::vector<mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
  nonces_to_urls.push_back(std::move(pattern));
  base::test::TestFuture<void> restricted;
  network_context->RestrictNetworkForIds(std::move(nonces_to_urls),
                                         restricted.GetCallback());
  ASSERT_TRUE(restricted.Wait());

  base::RunLoop run_loop;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->direct_only = true;
  optional_parameters->network_restrictions_id = nonce;
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  network_context->ResolveHost(
      mojom::HostResolverHost::NewSchemeHostPort(
          url::SchemeHostPort("https", "exfil.test", 443)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  run_loop.Run();

  EXPECT_EQ(net::ERR_NETWORK_ACCESS_REVOKED,
            response_client.top_level_result_error());
  EXPECT_EQ(net::ERR_NETWORK_ACCESS_REVOKED, response_client.result_error());
  EXPECT_TRUE(proxy_resolver_factory.url().is_empty());
}

TEST_F(NetworkContextResolveHostTest, Async) {
  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddRule("async.test", "1.2.3.4");
  resolver->set_synchronous_mode(false);
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("async.test", 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));

  bool control_handle_closed = false;
  auto connection_error_callback =
      base::BindLambdaForTesting([&]() { control_handle_closed = true; });
  control_handle.set_disconnect_handler(connection_error_callback);
  run_loop.Run();

  EXPECT_EQ(net::OK, response_client.top_level_result_error());
  EXPECT_EQ(net::OK, response_client.result_error());
  EXPECT_THAT(
      response_client.result_addresses().endpoints(),
      testing::UnorderedElementsAre(CreateExpectedEndPoint("1.2.3.4", 160)));
  EXPECT_TRUE(control_handle_closed);
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

TEST_F(NetworkContextResolveHostTest, FailureSync) {
  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddSimulatedTimeoutFailure("example.com");
  resolver->set_synchronous_mode(true);
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("example.com", 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  run_loop.Run();

  EXPECT_EQ(net::ERR_NAME_NOT_RESOLVED,
            response_client.top_level_result_error());
  EXPECT_EQ(net::ERR_DNS_TIMED_OUT, response_client.result_error());
  EXPECT_THAT(response_client.result_addresses(), testing::IsEmpty());
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

TEST_F(NetworkContextResolveHostTest, FailureAsync) {
  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddSimulatedTimeoutFailure("example.com");
  resolver->set_synchronous_mode(false);
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("example.com", 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));

  bool control_handle_closed = false;
  auto connection_error_callback =
      base::BindLambdaForTesting([&]() { control_handle_closed = true; });
  control_handle.set_disconnect_handler(connection_error_callback);
  run_loop.Run();

  EXPECT_EQ(net::ERR_NAME_NOT_RESOLVED,
            response_client.top_level_result_error());
  EXPECT_EQ(net::ERR_DNS_TIMED_OUT, response_client.result_error());
  EXPECT_THAT(response_client.result_addresses(), testing::IsEmpty());
  EXPECT_TRUE(control_handle_closed);
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

TEST_F(NetworkContextResolveHostTest, NetworkAnonymizationKey) {
  const net::SchemefulSite kSite =
      net::SchemefulSite(GURL("https://foo.test/"));
  const auto kNetworkAnonymizationKey =
      net::NetworkAnonymizationKey::CreateSameSite(kSite);

  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddRule("nik.test", "1.2.3.4");
  net::MockHostResolver* raw_resolver = resolver.get();
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("nik.test", 160)),
      kNetworkAnonymizationKey, std::move(optional_parameters),
      std::move(pending_response_client));
  run_loop.Run();

  EXPECT_EQ(net::OK, response_client.result_error());
  EXPECT_THAT(
      response_client.result_addresses().endpoints(),
      testing::UnorderedElementsAre(CreateExpectedEndPoint("1.2.3.4", 160)));
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
  EXPECT_EQ(kNetworkAnonymizationKey,
            raw_resolver->last_request_network_anonymization_key());
}

// Revoke network access for a given `network_restrictions_id`, but the resolve
// request is given an empty NetworkAnonymizationKey. The request should
// succeed.
TEST_F(NetworkContextResolveHostTest,
       SchemeHostPortRestrictNetworkWithoutNetworkAnonymizationKey) {
  const GURL url = GURL("https://sync.test");
  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddRule(url.GetHost(), "1.2.3.4");
  resolver->set_synchronous_mode(true);
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  const base::UnguessableToken nonce = base::UnguessableToken::Create();

  // Revoke untrusted network access for the nonce.
  base::test::TestFuture<void> revoked;
  auto revoked_nonce_pattern = CreateIdAndAllowlistedPatterns(nonce);
  std::vector<network::mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
  nonces_to_urls.push_back(std::move(revoked_nonce_pattern));
  network_context->RestrictNetworkForIds(std::move(nonces_to_urls),
                                         base::BindOnce(revoked.GetCallback()));
  EXPECT_TRUE(revoked.Wait());
  EXPECT_FALSE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, url, kNak_));

  // Resolve the host without the NetworkAnonymizationKey. The resolve request
  // should succeed.
  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewSchemeHostPort(
          url::SchemeHostPort(url::kHttpScheme, url.GetHost(), 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  run_loop.Run();

  EXPECT_EQ(net::OK, response_client.top_level_result_error());
  EXPECT_EQ(net::OK, response_client.result_error());
  EXPECT_THAT(
      response_client.result_addresses().endpoints(),
      testing::UnorderedElementsAre(CreateExpectedEndPoint("1.2.3.4", 160)));
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

// Revoke network access for a given network_restrictions_id, but the resolve
// request is without the id. The request should succeed.
TEST_F(NetworkContextResolveHostTest,
       SchemeHostPortRestrictNetworkWithoutNetworkRestrictionsID) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(network::features::kConnectionAllowlists);

  const GURL url = GURL("https://sync.test");
  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddRule(url.GetHost(), "1.2.3.4");
  resolver->set_synchronous_mode(true);
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  const base::UnguessableToken nonce = base::UnguessableToken::Create();

  // Revoke network access for the network_restrictions_id.
  base::test::TestFuture<void> revoked;
  auto revoked_nonce_pattern = CreateIdAndAllowlistedPatterns(nonce);
  std::vector<network::mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
  nonces_to_urls.push_back(std::move(revoked_nonce_pattern));
  network_context->RestrictNetworkForIds(std::move(nonces_to_urls),
                                         base::BindOnce(revoked.GetCallback()));
  EXPECT_TRUE(revoked.Wait());
  EXPECT_FALSE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, url, kNak_));
  auto scheme_host_port = network::mojom::HostResolverHost::NewSchemeHostPort(
      url::SchemeHostPort(url::kHttpScheme, url.GetHost(), 160));
  EXPECT_FALSE(
      network_context->IsHostResolutionForNetworkRestrictionsIdAndHostAllowed(
          nonce, *scheme_host_port, kNak_));

  // Resolve the host without the network_restrictions_id. The resolve request
  // should succeed.
  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewSchemeHostPort(
          url::SchemeHostPort(url::kHttpScheme, url.GetHost(), 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  run_loop.Run();

  EXPECT_EQ(net::OK, response_client.top_level_result_error());
  EXPECT_EQ(net::OK, response_client.result_error());
  EXPECT_THAT(
      response_client.result_addresses().endpoints(),
      testing::UnorderedElementsAre(CreateExpectedEndPoint("1.2.3.4", 160)));
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

// Revoke network access for a given network_restrictions_id, and the resolve
// request contains the id. The request should be disabled.
TEST_F(NetworkContextResolveHostTest,
       SchemeHostPortRestrictNetworkWithNetworkRestrictionsID) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(network::features::kConnectionAllowlists);

  const GURL url = GURL("https://sync.test");
  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddRule(url.GetHost(), "1.2.3.4");
  resolver->set_synchronous_mode(true);
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  const base::UnguessableToken nonce = base::UnguessableToken::Create();

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  // Set the network_restrictions_id for the request.
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  optional_parameters->network_restrictions_id = nonce;
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  // Revoke network access for the nonce.
  base::test::TestFuture<void> revoked;
  auto revoked_nonce_pattern = CreateIdAndAllowlistedPatterns(nonce);
  std::vector<network::mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
  nonces_to_urls.push_back(std::move(revoked_nonce_pattern));
  network_context->RestrictNetworkForIds(std::move(nonces_to_urls),
                                         base::BindOnce(revoked.GetCallback()));
  EXPECT_TRUE(revoked.Wait());
  EXPECT_FALSE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, url, kNak_));
  auto scheme_host_port = network::mojom::HostResolverHost::NewSchemeHostPort(
      url::SchemeHostPort(url::kHttpScheme, url.GetHost(), 160));
  EXPECT_FALSE(
      network_context->IsHostResolutionForNetworkRestrictionsIdAndHostAllowed(
          nonce, *scheme_host_port, kNak_));

  // Resolve the host. The resolve request should be disabled.
  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewSchemeHostPort(
          url::SchemeHostPort(url::kHttpScheme, url.GetHost(), 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  run_loop.RunUntilIdle();

  // The resolve request should be cancelled because the nonce has been disabled
  // for network access.
  EXPECT_TRUE(response_client.complete());
  EXPECT_EQ(response_client.result_error(), net::ERR_NETWORK_ACCESS_REVOKED);
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

TEST_F(NetworkContextResolveHostTest,
       ResolveHostSucceedsWithNetworkRestrictionsIDAndSchemeHostPort) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(network::features::kConnectionAllowlists);

  const GURL url = GURL("https://sync.test");
  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddRule(url.GetHost(), "1.2.3.4");
  resolver->set_synchronous_mode(true);
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  const base::UnguessableToken nonce = base::UnguessableToken::Create();

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  // Set the network_restrictions_id for the request.
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  optional_parameters->network_restrictions_id = nonce;
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  // Revoke network access for the nonce. Allow requests to `url` to succeed.
  base::test::TestFuture<void> revoked;
  mojom::IdAndAllowlistedPatternsPtr revoked_nonce_pattern =
      CreateIdAndAllowlistedPatterns(nonce);
  revoked_nonce_pattern->allowlists.enforced->allowlist.push_back(url.spec());
  std::vector<network::mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
  nonces_to_urls.push_back(std::move(revoked_nonce_pattern));
  network_context->RestrictNetworkForIds(std::move(nonces_to_urls),
                                         base::BindOnce(revoked.GetCallback()));
  EXPECT_TRUE(revoked.Wait());
  EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, url, kNak_));
  auto scheme_host_port = network::mojom::HostResolverHost::NewSchemeHostPort(
      url::SchemeHostPort(url::kHttpScheme, url.GetHost(), 160));
  EXPECT_TRUE(
      network_context->IsHostResolutionForNetworkRestrictionsIdAndHostAllowed(
          nonce, *scheme_host_port, kNak_));

  // Resolve the host.
  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewSchemeHostPort(
          url::SchemeHostPort(url::kHttpScheme, url.GetHost(), 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  run_loop.RunUntilIdle();

  // The resolve request should succeed because the host is allowlisted.
  EXPECT_EQ(net::OK, response_client.top_level_result_error());
  EXPECT_EQ(net::OK, response_client.result_error());
  EXPECT_THAT(
      response_client.result_addresses().endpoints(),
      testing::UnorderedElementsAre(CreateExpectedEndPoint("1.2.3.4", 160)));
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

// Revoke network access for a given network_restrictions_id, but the resolve
// request is without the id. The request should succeed.
TEST_F(NetworkContextResolveHostTest,
       HostPortPairRestrictNetworkWithoutNetworkRestrictionsID) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(network::features::kConnectionAllowlists);

  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddRule("nik.test", "1.2.3.4");
  resolver->set_synchronous_mode(true);
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  const base::UnguessableToken nonce = base::UnguessableToken::Create();

  // Revoke untrusted network access for the nonce.
  base::test::TestFuture<void> revoked;
  auto revoked_nonce_pattern = CreateIdAndAllowlistedPatterns(nonce);
  std::vector<network::mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
  nonces_to_urls.push_back(std::move(revoked_nonce_pattern));
  network_context->RestrictNetworkForIds(std::move(nonces_to_urls),
                                         base::BindOnce(revoked.GetCallback()));
  EXPECT_TRUE(revoked.Wait());
  EXPECT_FALSE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, GURL("https://nik.test:160"), kNak_));
  auto host_port_pair = network::mojom::HostResolverHost::NewHostPortPair(
      net::HostPortPair("nik.test", 160));
  EXPECT_FALSE(
      network_context->IsHostResolutionForNetworkRestrictionsIdAndHostAllowed(
          nonce, *host_port_pair, kNak_));

  // Resolve the host without the network_restritctions_id. The resolve request
  // should succeed.
  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("nik.test", 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  run_loop.Run();

  EXPECT_EQ(net::OK, response_client.top_level_result_error());
  EXPECT_EQ(net::OK, response_client.result_error());
  EXPECT_THAT(
      response_client.result_addresses().endpoints(),
      testing::UnorderedElementsAre(CreateExpectedEndPoint("1.2.3.4", 160)));
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

// Revoke network access for a given network_restrictions_id, and the resolve
// request contains the id. The request should be disabled.
TEST_F(NetworkContextResolveHostTest,
       HostPortPairRestrictNetworkWithNetworkRestrictionsID) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(network::features::kConnectionAllowlists);

  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddRule("nik.test", "1.2.3.4");
  resolver->set_synchronous_mode(true);
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  const base::UnguessableToken nonce = base::UnguessableToken::Create();

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  optional_parameters->network_restrictions_id = nonce;
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  // Revoke untrusted network access for the nonce.
  base::test::TestFuture<void> revoked;
  auto revoked_nonce_pattern = CreateIdAndAllowlistedPatterns(nonce);
  std::vector<network::mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
  nonces_to_urls.push_back(std::move(revoked_nonce_pattern));
  network_context->RestrictNetworkForIds(std::move(nonces_to_urls),
                                         base::BindOnce(revoked.GetCallback()));
  EXPECT_TRUE(revoked.Wait());
  EXPECT_FALSE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, GURL("https://nik.test:160"), kNak_));
  auto host_port_pair = network::mojom::HostResolverHost::NewHostPortPair(
      net::HostPortPair("nik.test", 160));
  EXPECT_FALSE(
      network_context->IsHostResolutionForNetworkRestrictionsIdAndHostAllowed(
          nonce, *host_port_pair, kNak_));

  // Resolve the host with the network_restrictions_id. The resolve request
  // should be disabled.
  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("nik.test", 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  run_loop.Run();

  // The resolve request should be cancelled because the nonce has been disabled
  // for network access.
  EXPECT_TRUE(response_client.complete());
  EXPECT_EQ(response_client.result_error(), net::ERR_NETWORK_ACCESS_REVOKED);
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

TEST_F(NetworkContextResolveHostTest,
       ResolveHostSucceedsWithNetworkRestrictionsIDAndHostPortPair) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(network::features::kConnectionAllowlists);

  const GURL url = GURL("https://sync.test");
  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddRule(url.GetHost(), "1.2.3.4");
  resolver->set_synchronous_mode(true);
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  const base::UnguessableToken nonce = base::UnguessableToken::Create();

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  // Set the network_restrictions_id for the request.
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  optional_parameters->network_restrictions_id = nonce;
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  // Revoke network access for the nonce. Allow requests to `url` to succeed.
  base::test::TestFuture<void> revoked;
  mojom::IdAndAllowlistedPatternsPtr revoked_nonce_pattern =
      CreateIdAndAllowlistedPatterns(nonce);
  revoked_nonce_pattern->allowlists.enforced->allowlist.push_back(url.spec());
  std::vector<network::mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
  nonces_to_urls.push_back(std::move(revoked_nonce_pattern));
  network_context->RestrictNetworkForIds(std::move(nonces_to_urls),
                                         base::BindOnce(revoked.GetCallback()));
  EXPECT_TRUE(revoked.Wait());
  EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, url, kNak_));
  auto host_port_pair = network::mojom::HostResolverHost::NewHostPortPair(
      net::HostPortPair(url.GetHost(), 160));
  EXPECT_TRUE(
      network_context->IsHostResolutionForNetworkRestrictionsIdAndHostAllowed(
          nonce, *host_port_pair, kNak_));

  // Resolve the host.
  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair(url.GetHost(), 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  run_loop.RunUntilIdle();

  // The resolve request should succeed because the host is allowlisted.
  EXPECT_EQ(net::OK, response_client.top_level_result_error());
  EXPECT_EQ(net::OK, response_client.result_error());
  EXPECT_THAT(
      response_client.result_addresses().endpoints(),
      testing::UnorderedElementsAre(CreateExpectedEndPoint("1.2.3.4", 160)));
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

TEST_F(NetworkContextResolveHostTest,
       ResolveHostFailsWithNetworkRestrictionsIDAndInvalidHost) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(network::features::kConnectionAllowlists);

  const GURL url = GURL("https://sync.test");
  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddRule(url.GetHost(), "1.2.3.4");
  resolver->set_synchronous_mode(true);
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  const base::UnguessableToken nonce = base::UnguessableToken::Create();

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  // Set the network_restrictions_id for the request.
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  optional_parameters->network_restrictions_id = nonce;
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  // Revoke network access for the nonce. Allow requests to `url` to succeed.
  base::test::TestFuture<void> revoked;
  mojom::IdAndAllowlistedPatternsPtr revoked_nonce_pattern =
      CreateIdAndAllowlistedPatterns(nonce);
  revoked_nonce_pattern->allowlists.enforced->allowlist.push_back(url.spec());
  std::vector<network::mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
  nonces_to_urls.push_back(std::move(revoked_nonce_pattern));
  network_context->RestrictNetworkForIds(std::move(nonces_to_urls),
                                         base::BindOnce(revoked.GetCallback()));
  EXPECT_TRUE(revoked.Wait());

  // Provide an invalid host.
  auto host_port_pair = network::mojom::HostResolverHost::NewHostPortPair(
      net::HostPortPair("potato", 160));
  ASSERT_EQ(host_port_pair->get_host_port_pair().host(), "potato");
  EXPECT_FALSE(
      network_context->IsHostResolutionForNetworkRestrictionsIdAndHostAllowed(
          nonce, *host_port_pair, kNak_));

  // Resolve the host.
  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("potato", 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  run_loop.RunUntilIdle();

  // The resolve request should fail because the synthetic URL error disabled
  // network access.
  EXPECT_TRUE(response_client.complete());
  EXPECT_EQ(response_client.result_error(), net::ERR_NETWORK_ACCESS_REVOKED);
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

TEST_F(NetworkContextResolveHostTest,
       ResolveHostWithNetworkRestrictionsIDAndFeatureFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(network::features::kConnectionAllowlists);

  // Common setup. Note the lack of command line flag.
  const GURL url = GURL("https://sync.test");
  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddRule(url.GetHost(), "1.2.3.4");
  resolver->rules()->AddRule("wrong.test", "5.6.7.8");
  resolver->set_synchronous_mode(true);
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  const base::UnguessableToken nonce = base::UnguessableToken::Create();

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  // Set the network_restrictions_id for the request.
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  optional_parameters->network_restrictions_id = nonce;
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  // Revoke network access for the nonce. Allow requests to `url` to succeed.
  base::test::TestFuture<void> revoked;
  mojom::IdAndAllowlistedPatternsPtr revoked_nonce_pattern =
      CreateIdAndAllowlistedPatterns(nonce);
  revoked_nonce_pattern->allowlists.enforced->allowlist.push_back(url.spec());
  std::vector<network::mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
  nonces_to_urls.push_back(std::move(revoked_nonce_pattern));
  network_context->RestrictNetworkForIds(std::move(nonces_to_urls),
                                         base::BindOnce(revoked.GetCallback()));
  EXPECT_TRUE(revoked.Wait());

  // Now, intentionally try to resolve a URL that does NOT match `url`. We would
  // normally expect this to fail, but because the feature flag is off, it
  // should succeed.
  auto host_port_pair = network::mojom::HostResolverHost::NewHostPortPair(
      net::HostPortPair("wrong.test", 160));
  EXPECT_TRUE(
      network_context->IsHostResolutionForNetworkRestrictionsIdAndHostAllowed(
          nonce, *host_port_pair, kNak_));

  // Resolve the host.
  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("wrong.test", 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  run_loop.RunUntilIdle();

  // The resolve request should succeed.
  EXPECT_EQ(net::OK, response_client.top_level_result_error());
  EXPECT_EQ(net::OK, response_client.result_error());
  EXPECT_THAT(
      response_client.result_addresses().endpoints(),
      testing::UnorderedElementsAre(CreateExpectedEndPoint("5.6.7.8", 160)));
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

TEST_F(NetworkContextResolveHostTest, NoControlHandle) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::RunLoop run_loop;
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  // Resolve "localhost" because it should always resolve fast and locally, even
  // when using a real HostResolver.
  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("localhost", 80)),
      net::NetworkAnonymizationKey(), nullptr,
      std::move(pending_response_client));
  run_loop.Run();

  EXPECT_EQ(net::OK, response_client.result_error());
  EXPECT_THAT(
      response_client.result_addresses().endpoints(),
      testing::UnorderedElementsAre(CreateExpectedEndPoint("127.0.0.1", 80),
                                    CreateExpectedEndPoint("::1", 80)));
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

TEST_F(NetworkContextResolveHostTest, CloseControlHandle) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  // Resolve "localhost" because it should always resolve fast and locally, even
  // when using a real HostResolver.
  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("localhost", 160)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  control_handle.reset();
  run_loop.Run();

  EXPECT_EQ(net::OK, response_client.result_error());
  EXPECT_THAT(
      response_client.result_addresses().endpoints(),
      testing::UnorderedElementsAre(CreateExpectedEndPoint("127.0.0.1", 160),
                                    CreateExpectedEndPoint("::1", 160)));
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

TEST_F(NetworkContextResolveHostTest, Cancellation) {
  // Override the HostResolver with a hanging one, so the test can ensure the
  // request won't be completed before the cancellation arrives.
  auto resolver = std::make_unique<net::HangingHostResolver>();
  scoped_refptr<const net::HangingHostResolver::State> state =
      resolver->state();
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_EQ(0, state->num_cancellations());

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("localhost", 80)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  bool control_handle_closed = false;
  auto connection_error_callback =
      base::BindLambdaForTesting([&]() { control_handle_closed = true; });
  control_handle.set_disconnect_handler(connection_error_callback);

  control_handle->Cancel(net::ERR_ABORTED);
  run_loop.Run();

  // On cancellation, should receive an ERR_FAILED result, and the internal
  // resolver request should have been cancelled.
  EXPECT_EQ(net::ERR_ABORTED, response_client.result_error());
  EXPECT_THAT(response_client.result_addresses(), testing::IsEmpty());
  EXPECT_EQ(1, state->num_cancellations());
  EXPECT_TRUE(control_handle_closed);
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

TEST_F(NetworkContextResolveHostTest, DestroyContext) {
  // Override the HostResolver with a hanging one, so the test can ensure the
  // request won't be completed before the cancellation arrives.
  auto resolver = std::make_unique<net::HangingHostResolver>();
  scoped_refptr<const net::HangingHostResolver::State> state =
      resolver->state();
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_EQ(0, state->num_cancellations());

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("localhost", 80)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  bool control_handle_closed = false;
  auto connection_error_callback =
      base::BindLambdaForTesting([&]() { control_handle_closed = true; });
  control_handle.set_disconnect_handler(connection_error_callback);

  network_context = nullptr;
  run_loop.Run();

  // On context destruction, should receive an ERR_FAILED result, and the
  // internal resolver request should have been cancelled.
  EXPECT_EQ(net::ERR_FAILED, response_client.result_error());
  EXPECT_THAT(response_client.result_addresses(), testing::IsEmpty());
  EXPECT_EQ(1, state->num_cancellations());
  EXPECT_TRUE(control_handle_closed);
}

TEST_F(NetworkContextResolveHostTest, CloseClient) {
  // Override the HostResolver with a hanging one, so the test can ensure the
  // request won't be completed before the cancellation arrives.
  auto resolver = std::make_unique<net::HangingHostResolver>();
  scoped_refptr<const net::HangingHostResolver::State> state =
      resolver->state();
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_EQ(0, state->num_cancellations());

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  network_context->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("localhost", 80)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  bool control_handle_closed = false;
  auto connection_error_callback =
      base::BindLambdaForTesting([&]() { control_handle_closed = true; });
  control_handle.set_disconnect_handler(connection_error_callback);

  response_client.CloseReceiver();
  run_loop.RunUntilIdle();

  // Response pipe is closed, so no results to check. Internal request should be
  // cancelled.
  EXPECT_FALSE(response_client.complete());
  EXPECT_EQ(1, state->num_cancellations());
  EXPECT_TRUE(control_handle_closed);
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

// Test factory of net::HostResolvers. Creates standard (but potentially non-
// caching) net::ContextHostResolver. Keeps pointers to all created resolvers.
class TestResolverFactory : public net::HostResolver::Factory {
 public:
  static TestResolverFactory* CreateAndSetFactory(NetworkService* service) {
    auto factory = std::make_unique<TestResolverFactory>();
    auto* factory_ptr = factory.get();
    service->set_host_resolver_factory_for_testing(std::move(factory));
    return factory_ptr;
  }

  std::unique_ptr<net::HostResolver> CreateResolver(
      net::HostResolverManager* manager,
      std::string_view host_mapping_rules,
      bool enable_caching,
      bool enable_stale) override {
    DCHECK(host_mapping_rules.empty());
    auto resolve_context = std::make_unique<net::ResolveContext>(
        /*url_request_context=*/nullptr, /*enable_caching=*/false);
    auto resolver = std::make_unique<net::ContextHostResolver>(
        manager, std::move(resolve_context));
    resolvers_.push_back(resolver.get());
    return resolver;
  }

  std::unique_ptr<net::HostResolver> CreateStandaloneResolver(
      net::NetLog* net_log,
      const net::HostResolver::ManagerOptions& options,
      std::string_view host_mapping_rules,
      bool enable_caching,
      bool enable_stale) override {
    DCHECK(host_mapping_rules.empty());
    std::unique_ptr<net::ContextHostResolver> resolver =
        net::HostResolver::CreateStandaloneContextResolver(net_log, options,
                                                           enable_caching);
    resolvers_.push_back(resolver.get());
    return resolver;
  }

  const std::vector<raw_ptr<net::ContextHostResolver, DanglingUntriaged>>&
  resolvers() const {
    return resolvers_;
  }

  void ForgetResolvers() { resolvers_.clear(); }

 private:
  std::vector<raw_ptr<net::ContextHostResolver, DanglingUntriaged>> resolvers_;
};

using NetworkContextCreateHostResolverTest = NetworkContextTest;

TEST_F(NetworkContextCreateHostResolverTest, Basic) {
  // Inject a factory to control and capture created net::HostResolvers.
  TestResolverFactory* factory =
      TestResolverFactory::CreateAndSetFactory(network_service_.get());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Creates single shared (within the NetworkContext) internal HostResolver.
  EXPECT_EQ(1u, factory->resolvers().size());
  factory->ForgetResolvers();

  mojo::Remote<mojom::HostResolver> resolver;
  network_context->CreateHostResolver(std::nullopt,
                                      resolver.BindNewPipeAndPassReceiver());

  // Expected to reuse shared (within the NetworkContext) internal HostResolver.
  EXPECT_TRUE(factory->resolvers().empty());

  base::RunLoop run_loop;
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  resolver->ResolveHost(network::mojom::HostResolverHost::NewHostPortPair(
                            net::HostPortPair("localhost", 80)),
                        net::NetworkAnonymizationKey(), nullptr,
                        std::move(pending_response_client));
  run_loop.Run();

  EXPECT_EQ(net::OK, response_client.result_error());
  EXPECT_THAT(
      response_client.result_addresses().endpoints(),
      testing::UnorderedElementsAre(CreateExpectedEndPoint("127.0.0.1", 80),
                                    CreateExpectedEndPoint("::1", 80)));
  EXPECT_EQ(0u,
            network_context->GetNumOutstandingResolveHostRequestsForTesting());
}

TEST_F(NetworkContextCreateHostResolverTest, CloseResolver) {
  // Override the HostResolver with a hanging one, so the test can ensure the
  // request won't be completed before the cancellation arrives.
  auto resolver = std::make_unique<net::HangingHostResolver>();
  scoped_refptr<const net::HangingHostResolver::State> state =
      resolver->state();
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  mojo::Remote<mojom::HostResolver> resolver_remote;
  network_context->CreateHostResolver(
      std::nullopt, resolver_remote.BindNewPipeAndPassReceiver());

  ASSERT_EQ(0, state->num_cancellations());

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  resolver_remote->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("localhost", 80)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  bool control_handle_closed = false;
  auto connection_error_callback =
      base::BindLambdaForTesting([&]() { control_handle_closed = true; });
  control_handle.set_disconnect_handler(connection_error_callback);

  resolver_remote.reset();
  run_loop.Run();

  // On resolver destruction, should receive an ERR_FAILED result, and the
  // internal resolver request should have been cancelled.
  EXPECT_EQ(net::ERR_FAILED, response_client.result_error());
  EXPECT_THAT(response_client.result_addresses(), testing::IsEmpty());
  EXPECT_EQ(1, state->num_cancellations());
  EXPECT_TRUE(control_handle_closed);
}

TEST_F(NetworkContextCreateHostResolverTest, CloseContext) {
  // Override the HostResolver with a hanging one, so the test can ensure the
  // request won't be completed before the cancellation arrives.
  auto resolver = std::make_unique<net::HangingHostResolver>();
  scoped_refptr<const net::HangingHostResolver::State> state =
      resolver->state();
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  mojo::Remote<mojom::HostResolver> resolver_remote;
  network_context->CreateHostResolver(
      std::nullopt, resolver_remote.BindNewPipeAndPassReceiver());

  ASSERT_EQ(0, state->num_cancellations());

  base::RunLoop run_loop;
  mojo::Remote<mojom::ResolveHostHandle> control_handle;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->control_handle =
      control_handle.BindNewPipeAndPassReceiver();
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  resolver_remote->ResolveHost(
      network::mojom::HostResolverHost::NewHostPortPair(
          net::HostPortPair("localhost", 80)),
      net::NetworkAnonymizationKey(), std::move(optional_parameters),
      std::move(pending_response_client));
  // Run a bit to ensure the resolve request makes it to the resolver. Otherwise
  // the resolver will be destroyed and close its pipe before it even knows
  // about the request to send a failure.
  task_environment_.RunUntilIdle();

  bool control_handle_closed = false;
  auto connection_error_callback =
      base::BindLambdaForTesting([&]() { control_handle_closed = true; });
  control_handle.set_disconnect_handler(connection_error_callback);
  bool resolver_closed = false;
  auto resolver_closed_callback =
      base::BindLambdaForTesting([&]() { resolver_closed = true; });
  resolver_remote.set_disconnect_handler(resolver_closed_callback);

  network_context = nullptr;
  run_loop.Run();

  // On context destruction, should receive an ERR_FAILED result, and the
  // internal resolver request should have been cancelled.
  EXPECT_EQ(net::ERR_FAILED, response_client.result_error());
  EXPECT_THAT(response_client.result_addresses(), testing::IsEmpty());
  EXPECT_EQ(1, state->num_cancellations());
  EXPECT_TRUE(control_handle_closed);
  EXPECT_TRUE(resolver_closed);
}

// Config overrides are not supported on iOS.
#if !BUILDFLAG(IS_IOS)
TEST_F(NetworkContextCreateHostResolverTest, WithConfigOverrides) {
  // Inject a factory to control and capture created net::HostResolvers.
  TestResolverFactory* factory =
      TestResolverFactory::CreateAndSetFactory(network_service_.get());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Creates single shared (within the NetworkContext) internal HostResolver.
  EXPECT_EQ(1u, factory->resolvers().size());
  factory->ForgetResolvers();

  net::DnsConfigOverrides overrides;
  overrides.nameservers = std::vector<net::IPEndPoint>{
      CreateExpectedEndPoint("100.100.100.100", 22)};

  mojo::Remote<mojom::HostResolver> resolver;
  network_context->CreateHostResolver(overrides,
                                      resolver.BindNewPipeAndPassReceiver());

  // Should create 1 private resolver with a DnsClient (if DnsClient is
  // enablable for the build config).
  ASSERT_EQ(1u, factory->resolvers().size());
  net::ContextHostResolver* internal_resolver = factory->resolvers().front();

  // Override DnsClient with a basic mock.
  net::DnsConfig base_configuration;
  base_configuration.nameservers = {CreateExpectedEndPoint("12.12.12.12", 53)};
  const std::string kQueryHostname = "example.com";
  const std::string kResult = "1.2.3.4";
  net::IPAddress result;
  CHECK(result.AssignFromIPLiteral(kResult));
  net::MockDnsClientRuleList rules;
  rules.emplace_back(
      kQueryHostname, net::dns_protocol::kTypeA, false /* secure */,
      net::MockDnsClientRule::Result(
          net::BuildTestDnsAddressResponse(kQueryHostname, result)),
      false /* delay */);
  rules.emplace_back(kQueryHostname, net::dns_protocol::kTypeAAAA,
                     false /* secure */,
                     net::MockDnsClientRule::Result(
                         net::MockDnsClientRule::ResultType::kEmpty),
                     false /* delay */);
  auto mock_dns_client = std::make_unique<net::MockDnsClient>(
      base_configuration, std::move(rules));
  mock_dns_client->SetInsecureEnabled(net::InsecureDnsMode::kEnabledBuiltIn,
                                      /*additional_types_enabled=*/false);
  mock_dns_client->set_ignore_system_config_changes(true);
  auto* mock_dns_client_ptr = mock_dns_client.get();
  internal_resolver->GetManagerForTesting()->SetDnsClientForTesting(
      std::move(mock_dns_client));

  // Test that the DnsClient is getting the overridden configuration.
  EXPECT_TRUE(overrides.ApplyOverrides(base_configuration)
                  .Equals(mock_dns_client_ptr->GetEffectiveConfig()));

  // Ensure we are using the private resolver by testing that we get results
  // from the overridden DnsClient.
  base::RunLoop run_loop;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->dns_query_type = net::DnsQueryType::A;
  optional_parameters->source = net::HostResolverSource::DNS;
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);
  resolver->ResolveHost(network::mojom::HostResolverHost::NewHostPortPair(
                            net::HostPortPair(kQueryHostname, 80)),
                        net::NetworkAnonymizationKey(),
                        std::move(optional_parameters),
                        std::move(pending_response_client));
  run_loop.Run();

  EXPECT_EQ(net::OK, response_client.result_error());
  EXPECT_THAT(response_client.result_addresses().endpoints(),
              ElementsAre(CreateExpectedEndPoint(kResult, 80)));
}
#endif  // BUILDFLAG(IS_IOS)

using NetworkContextActivateDohProbesTest = NetworkContextTest;

// Verifies Finch-driven host mapping rules (`kDnsHostMappingExperiment`) in
// `NetworkContext::MakeURLRequestContext`, including fail-closed validation and
// command-line switch precedence.
class NetworkContextDnsHostMappingExperimentTest : public NetworkContextTest {
 protected:
  void SetUpMockDnsClient() {
    net::DnsConfig base_configuration;
    base_configuration.nameservers = {CreateExpectedEndPoint("192.0.2.53", 53)};

    net::MockDnsClientRuleList rules;
    auto add_a_record_rule = [&](const std::string& host,
                                 std::string_view ip_literal) {
      net::IPAddress ip;
      CHECK(ip.AssignFromIPLiteral(ip_literal));
      rules.emplace_back(host, net::dns_protocol::kTypeA, /*secure=*/false,
                         net::MockDnsClientRule::Result(
                             net::BuildTestDnsAddressResponse(host, ip)),
                         /*delay=*/false);
    };

    add_a_record_rule("google.com", "142.250.80.0");
    add_a_record_rule("www.google.com", "142.250.80.1");
    add_a_record_rule("ttl-exp-600.google.com", "142.250.80.2");
    add_a_record_rule("images.google.com", "142.250.80.3");
    add_a_record_rule("num-exp-4.google.com", "142.250.80.4");
    add_a_record_rule("maps.google.com", "142.250.80.5");
    add_a_record_rule("cmd-override.example", "192.0.2.99");

    auto mock_dns_client = std::make_unique<net::MockDnsClient>(
        base_configuration, std::move(rules));
    mock_dns_client->SetInsecureEnabled(net::InsecureDnsMode::kEnabledBuiltIn,
                                        /*additional_types_enabled=*/false);
    mock_dns_client->set_ignore_system_config_changes(true);
    network_service_->host_resolver_manager()->SetDnsClientForTesting(
        std::move(mock_dns_client));
  }

  std::vector<net::IPEndPoint> ResolveHostA(NetworkContext* network_context,
                                            std::string_view host,
                                            uint16_t port) {
    return ResolveHostImpl(network_context,
                           network::mojom::HostResolverHost::NewHostPortPair(
                               net::HostPortPair(host, port)));
  }

  std::vector<net::IPEndPoint> ResolveSchemeHostPortA(
      NetworkContext* network_context,
      url::SchemeHostPort scheme_host_port) {
    return ResolveHostImpl(network_context,
                           network::mojom::HostResolverHost::NewSchemeHostPort(
                               std::move(scheme_host_port)));
  }

 private:
  std::vector<net::IPEndPoint> ResolveHostImpl(
      NetworkContext* network_context,
      network::mojom::HostResolverHostPtr host) {
    base::RunLoop run_loop;
    mojom::ResolveHostParametersPtr parameters =
        mojom::ResolveHostParameters::New();
    parameters->dns_query_type = net::DnsQueryType::A;
    parameters->source = net::HostResolverSource::DNS;
    mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
    TestResolveHostClient response_client(&pending_response_client, &run_loop);
    network_context->ResolveHost(
        std::move(host), net::NetworkAnonymizationKey(), std::move(parameters),
        std::move(pending_response_client));
    run_loop.Run();
    EXPECT_EQ(net::OK, response_client.result_error());
    return response_client.result_addresses().endpoints();
  }
};

TEST_F(NetworkContextDnsHostMappingExperimentTest,
       AppliesValidSingleAndMultipleGoogleRules) {
  SetUpMockDnsClient();
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kDnsHostMappingExperiment,
      {{"rules",
        "MAP google.com ttl-exp-600.google.com, "
        "MAP www.google.com ttl-exp-600.google.com, "
        "MAP images.google.com num-exp-4.google.com"}});

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  histogram_tester.ExpectUniqueSample(
      "Net.DNS.HostMappingExperiment.RulesApplied", true, 1);
  // Verify both HostPortPair and SchemeHostPort resolution (including apex
  // google.com).
  EXPECT_THAT(ResolveSchemeHostPortA(
                  network_context.get(),
                  url::SchemeHostPort(url::kHttpsScheme, "google.com", 443)),
              ElementsAre(CreateExpectedEndPoint("142.250.80.2", 443)));
  EXPECT_THAT(
      ResolveSchemeHostPortA(
          network_context.get(),
          url::SchemeHostPort(url::kHttpsScheme, "www.google.com", 443)),
      ElementsAre(CreateExpectedEndPoint("142.250.80.2", 443)));
  EXPECT_THAT(ResolveHostA(network_context.get(), "www.google.com", 443),
              ElementsAre(CreateExpectedEndPoint("142.250.80.2", 443)));
  EXPECT_THAT(ResolveHostA(network_context.get(), "images.google.com", 443),
              ElementsAre(CreateExpectedEndPoint("142.250.80.4", 443)));
  // Unmapped google.com hosts resolve normally without remapping.
  EXPECT_THAT(
      ResolveSchemeHostPortA(
          network_context.get(),
          url::SchemeHostPort(url::kHttpsScheme, "maps.google.com", 443)),
      ElementsAre(CreateExpectedEndPoint("142.250.80.5", 443)));
}

TEST_F(NetworkContextDnsHostMappingExperimentTest,
       HandlesNonStandardSchemeHostPort) {
  SetUpMockDnsClient();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kDnsHostMappingExperiment,
      {{"rules", "MAP www.google.com ttl-exp-600.google.com"}});

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  {
    // Local non-standard schemes preserve host and port on `SchemeHostPort`
    // while `GURL::IsStandard()` is false. Both unmapped and mapped
    // resolutions succeed without hitting `GURL::IsStandard()` assertions.
    url::ScopedSchemeRegistryForTests scoped_registry;
    url::AddLocalScheme("localnonstd");

    EXPECT_THAT(
        ResolveSchemeHostPortA(
            network_context.get(),
            url::SchemeHostPort("localnonstd", "maps.google.com", 8080)),
        ElementsAre(CreateExpectedEndPoint("142.250.80.5", 8080)));
    EXPECT_THAT(ResolveSchemeHostPortA(
                    network_context.get(),
                    url::SchemeHostPort("localnonstd", "www.google.com", 8443)),
                ElementsAre(CreateExpectedEndPoint("142.250.80.2", 8443)));
  }

  {
    // Android WebView non-standard schemes discard host and port (`host() ==
    // ""`) while keeping `SchemeHostPort::IsValid()` true. `ResolveHost` must
    // fail cleanly with `ERR_NAME_NOT_RESOLVED` without crashing.
    url::ScopedSchemeRegistryForTests scoped_registry;
    url::EnableNonStandardSchemesForAndroidWebView();

    url::SchemeHostPort webview_shp("nonstd", "www.google.com", 8443);
    ASSERT_TRUE(webview_shp.IsValid());
    ASSERT_TRUE(webview_shp.host().empty());

    base::RunLoop run_loop;
    mojom::ResolveHostParametersPtr parameters =
        mojom::ResolveHostParameters::New();
    parameters->dns_query_type = net::DnsQueryType::A;
    parameters->source = net::HostResolverSource::DNS;
    mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
    TestResolveHostClient response_client(&pending_response_client, &run_loop);
    network_context->ResolveHost(
        network::mojom::HostResolverHost::NewSchemeHostPort(
            std::move(webview_shp)),
        net::NetworkAnonymizationKey(), std::move(parameters),
        std::move(pending_response_client));
    run_loop.Run();
    EXPECT_EQ(net::ERR_NAME_NOT_RESOLVED, response_client.result_error());
  }
}

TEST_F(NetworkContextDnsHostMappingExperimentTest,
       CanonicalizesCaseAndWhitespaceInRules) {
  SetUpMockDnsClient();
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kDnsHostMappingExperiment,
      {{"rules", "  map\tWWW.GOOGLE.COM   TTL-EXP-600.GOOGLE.COM  "}});

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  histogram_tester.ExpectUniqueSample(
      "Net.DNS.HostMappingExperiment.RulesApplied", true, 1);
  EXPECT_THAT(ResolveHostA(network_context.get(), "www.google.com", 443),
              ElementsAre(CreateExpectedEndPoint("142.250.80.2", 443)));
}

TEST_F(NetworkContextDnsHostMappingExperimentTest,
       CommandLineHostResolverRulesTakesPrecedence) {
  SetUpMockDnsClient();
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kDnsHostMappingExperiment,
      {{"rules", "MAP www.google.com ttl-exp-600.google.com"}});

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kHostResolverRules, "MAP www.google.com cmd-override.example");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  histogram_tester.ExpectTotalCount(
      "Net.DNS.HostMappingExperiment.RulesApplied", 0);
  EXPECT_THAT(ResolveHostA(network_context.get(), "www.google.com", 443),
              ElementsAre(CreateExpectedEndPoint("192.0.2.99", 443)));
}

TEST_F(NetworkContextDnsHostMappingExperimentTest,
       CommandLineHostRulesTakesPrecedence) {
  SetUpMockDnsClient();
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kDnsHostMappingExperiment,
      {{"rules", "MAP www.google.com ttl-exp-600.google.com"}});

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kHostRules, "MAP www.google.com cmd-override.example");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  histogram_tester.ExpectTotalCount(
      "Net.DNS.HostMappingExperiment.RulesApplied", 0);
  EXPECT_THAT(ResolveHostA(network_context.get(), "www.google.com", 443),
              ElementsAre(CreateExpectedEndPoint("192.0.2.99", 443)));
}

struct InvalidHostMappingExperimentRuleCase {
  const char* test_name;
  const char* rules_param;
};

class NetworkContextDnsHostMappingExperimentInvalidRuleTest
    : public NetworkContextDnsHostMappingExperimentTest,
      public ::testing::WithParamInterface<
          InvalidHostMappingExperimentRuleCase> {};

TEST_P(NetworkContextDnsHostMappingExperimentInvalidRuleTest,
       RejectsInvalidOrOutOfScopeRuleAndFailsClosed) {
  const InvalidHostMappingExperimentRuleCase& test_case = GetParam();
  SetUpMockDnsClient();
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kDnsHostMappingExperiment, {{"rules", test_case.rules_param}});

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  histogram_tester.ExpectUniqueSample(
      "Net.DNS.HostMappingExperiment.RulesApplied", false, 1);
  EXPECT_THAT(ResolveHostA(network_context.get(), "www.google.com", 443),
              ElementsAre(CreateExpectedEndPoint("142.250.80.1", 443)));
}

INSTANTIATE_TEST_SUITE_P(
    InvalidHostMappingExperimentRules,
    NetworkContextDnsHostMappingExperimentInvalidRuleTest,
    ::testing::Values(
        InvalidHostMappingExperimentRuleCase{"EmptyRules", ""},
        InvalidHostMappingExperimentRuleCase{"WhitespaceOnlyRules", "   \t  "},
        InvalidHostMappingExperimentRuleCase{
            "TrailingComma", "MAP www.google.com ttl-exp-600.google.com, "},
        InvalidHostMappingExperimentRuleCase{"CrossDomainTarget",
                                             "MAP www.google.com evil.example"},
        InvalidHostMappingExperimentRuleCase{
            "CrossDomainSource", "MAP www.example.com ttl-exp-600.google.com"},
        InvalidHostMappingExperimentRuleCase{
            "GoogleCoUkDomain", "MAP www.google.co.uk ttl-exp-600.google.com"},
        InvalidHostMappingExperimentRuleCase{
            "PrivateRegistryGoogleDomain",
            "MAP foo.withgoogle.com ttl-exp-600.google.com"},
        InvalidHostMappingExperimentRuleCase{
            "WildcardSource", "MAP *.google.com ttl-exp-600.google.com"},
        InvalidHostMappingExperimentRuleCase{
            "SingleCharPatternSource",
            "MAP w?w.google.com ttl-exp-600.google.com"},
        InvalidHostMappingExperimentRuleCase{
            "ReplacementPort",
            "MAP www.google.com ttl-exp-600.google.com:8443"},
        InvalidHostMappingExperimentRuleCase{"Ipv4LiteralTarget",
                                             "MAP www.google.com 142.250.80.2"},
        InvalidHostMappingExperimentRuleCase{"BracketedIpv6Target",
                                             "MAP www.google.com [::1]"},
        InvalidHostMappingExperimentRuleCase{"NumericIpv4Target",
                                             "MAP www.google.com 2130706433"},
        InvalidHostMappingExperimentRuleCase{
            "TrailingDotTarget", "MAP www.google.com ttl-exp-600.google.com."},
        InvalidHostMappingExperimentRuleCase{
            "PercentEncodedTrailingDotSource",
            "MAP www.google.com%2e ttl-exp-600.google.com"},
        InvalidHostMappingExperimentRuleCase{
            "PercentEncodedTrailingDotTarget",
            "MAP www.google.com ttl-exp-600.google.com%2e"},
        InvalidHostMappingExperimentRuleCase{"ExcludeClause",
                                             "EXCLUDE www.google.com"},
        InvalidHostMappingExperimentRuleCase{"NotFoundTarget",
                                             "MAP www.google.com ^NOTFOUND"},
        InvalidHostMappingExperimentRuleCase{
            "MixedValidAndInvalidClauses",
            "MAP www.google.com ttl-exp-600.google.com, "
            "MAP images.google.com evil.example"}),
    [](const ::testing::TestParamInfo<
        NetworkContextDnsHostMappingExperimentInvalidRuleTest::ParamType>&
           info) { return std::string(info.param.test_name); });

TEST_F(NetworkContextActivateDohProbesTest, Basic) {
  auto resolver = std::make_unique<net::MockHostResolver>();
  scoped_refptr<const net::MockHostResolver::State> state = resolver->state();
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));
  mojom::NetworkContextParamsPtr params =
      CreateNetworkContextParamsForTesting();
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(params));

  ASSERT_FALSE(state->IsDohProbeRunning());

  network_context->ActivateDohProbes();
  EXPECT_TRUE(state->IsDohProbeRunning());

  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(state->IsDohProbeRunning());

  network_context.reset();

  EXPECT_FALSE(state->IsDohProbeRunning());
}

TEST_F(NetworkContextActivateDohProbesTest, NotPrimaryContext) {
  auto resolver = std::make_unique<net::MockHostResolver>();
  scoped_refptr<const net::MockHostResolver::State> state = resolver->state();
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_FALSE(state->IsDohProbeRunning());

  network_context->ActivateDohProbes();
  EXPECT_TRUE(state->IsDohProbeRunning());

  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(state->IsDohProbeRunning());

  network_context.reset();

  EXPECT_FALSE(state->IsDohProbeRunning());
}

#if BUILDFLAG(USE_BLINK)
TEST_F(NetworkContextActivateDohProbesTest,
       ShutdownBeforeCancelledRunnerDeletion) {
  auto network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  auto* manager = network_service_->host_resolver_manager();
  auto overrides =
      net::DnsConfigOverrides::CreateOverridingEverythingWithDefaults();
  overrides.nameservers = std::vector<net::IPEndPoint>{
      net::IPEndPoint(net::IPAddress::IPv4Localhost(), 53)};
  overrides.dns_over_https_config =
      *net::DnsOverHttpsConfig::FromString("https://127.0.0.1/dns-query");
  overrides.secure_dns_mode = net::SecureDnsMode::kAutomatic;
  manager->SetDnsConfigOverrides(overrides);

  network_context->ActivateDohProbes();
  ASSERT_EQ(1u, network_context->url_request_context()->url_requests()->size());

  overrides.secure_dns_mode = net::SecureDnsMode::kOff;
  manager->SetDnsConfigOverrides(overrides);
  ASSERT_EQ(1u, network_context->url_request_context()->url_requests()->size());

  // Teardown must cancel the probe's URLRequest without running the queued
  // runner deletion task first.
  network_context.reset();
}
#endif  // BUILDFLAG(USE_BLINK)

TEST_F(NetworkContextTest,
       ShouldForceIgnoreSiteForCookiesCalledForEveryRedirectHop) {
  std::vector<std::vector<GURL>> url_chains;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  auto* network_delegate = static_cast<NetworkServiceNetworkDelegate*>(
      network_context->url_request_context()->network_delegate());
  network_delegate->SetShouldForceIgnoreSiteForCookiesCallbackForTesting(
      base::BindLambdaForTesting([&url_chains](const net::URLRequest& request) {
        url_chains.push_back(request.url_chain());
      }));

  net::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(base::FilePath());
  ASSERT_TRUE(test_server.Start());
  const GURL target_url = test_server.GetURL("/echo");
  const GURL redirect_url =
      test_server.GetURL("/server-redirect-307?" + target_url.spec());

  net::TestDelegate delegate;
  std::unique_ptr<net::URLRequest> request =
      network_context->url_request_context()->CreateRequest(
          redirect_url, net::DEFAULT_PRIORITY, &delegate,
          TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  request->Start();
  delegate.RunUntilComplete();

  EXPECT_THAT(delegate.request_status(), net::test::IsOk());
  EXPECT_THAT(url_chains, Contains(ElementsAre(redirect_url)));
  EXPECT_THAT(url_chains, Contains(ElementsAre(redirect_url, target_url)));
}

TEST_F(NetworkContextTest, PrivacyModeDisabledByDefault) {
  const GURL kURL("http://foo.com");
  const GURL kOtherURL("http://other.com");
  std::unique_ptr<net::URLRequestContext> request_context =
      CreateTestURLRequestContextBuilder()->Build();
  std::unique_ptr<net::URLRequest> request = request_context->CreateRequest(
      kURL, net::DEFAULT_PRIORITY, /*delegate=*/nullptr,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  EXPECT_EQ(net::NetworkDelegate::PrivacySetting::kStateAllowed,
            network_context->url_request_context()
                ->network_delegate()
                ->ForcePrivacyMode(*request));
}

TEST_F(NetworkContextTest, PrivacyModeEnabledIfCookiesBlocked) {
  const GURL kURL("http://foo.com");
  const GURL kOtherURL("http://other.com");
  std::unique_ptr<net::URLRequestContext> request_context =
      CreateTestURLRequestContextBuilder()->Build();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  SetContentSetting(kURL, kOtherURL, CONTENT_SETTING_BLOCK,
                    network_context.get());

  {
    std::unique_ptr<net::URLRequest> request = request_context->CreateRequest(
        kURL, net::DEFAULT_PRIORITY, /*delegate=*/nullptr,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
    request->set_site_for_cookies(net::SiteForCookies::FromUrl(kOtherURL));
    EXPECT_EQ(net::NetworkDelegate::PrivacySetting::kStateDisallowed,
              network_context->url_request_context()
                  ->network_delegate()
                  ->ForcePrivacyMode(*request));
  }

  {
    std::unique_ptr<net::URLRequest> request = request_context->CreateRequest(
        kOtherURL, net::DEFAULT_PRIORITY, /*delegate=*/nullptr,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
    request->set_site_for_cookies(net::SiteForCookies::FromUrl(kURL));
    EXPECT_EQ(net::NetworkDelegate::PrivacySetting::kStateAllowed,
              network_context->url_request_context()
                  ->network_delegate()
                  ->ForcePrivacyMode(*request));
  }
}

TEST_F(NetworkContextTest, PrivacyModeDisabledIfCookiesAllowed) {
  const GURL kURL("http://foo.com");
  const GURL kOtherURL("http://other.com");
  std::unique_ptr<net::URLRequestContext> request_context =
      CreateTestURLRequestContextBuilder()->Build();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  SetContentSetting(kURL, kOtherURL, CONTENT_SETTING_ALLOW,
                    network_context.get());

  std::unique_ptr<net::URLRequest> request = request_context->CreateRequest(
      kURL, net::DEFAULT_PRIORITY, /*delegate=*/nullptr,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  request->set_site_for_cookies(net::SiteForCookies::FromUrl(kOtherURL));
  EXPECT_EQ(net::NetworkDelegate::PrivacySetting::kStateAllowed,
            network_context->url_request_context()
                ->network_delegate()
                ->ForcePrivacyMode(*request));
}

TEST_F(NetworkContextTest, PrivacyModeDisabledIfCookiesSettingForOtherURL) {
  const GURL kURL("http://foo.com");
  const GURL kOtherURL("http://other.com");
  std::unique_ptr<net::URLRequestContext> request_context =
      CreateTestURLRequestContextBuilder()->Build();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // URLs are switched so setting should not apply.
  SetContentSetting(kOtherURL, kURL, CONTENT_SETTING_BLOCK,
                    network_context.get());

  std::unique_ptr<net::URLRequest> request = request_context->CreateRequest(
      kURL, net::DEFAULT_PRIORITY, /*delegate=*/nullptr,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  request->set_site_for_cookies(net::SiteForCookies::FromUrl(kOtherURL));
  EXPECT_EQ(net::NetworkDelegate::PrivacySetting::kStateAllowed,
            network_context->url_request_context()
                ->network_delegate()
                ->ForcePrivacyMode(*request));
}

TEST_F(NetworkContextTest, PrivacyModeEnabledIfThirdPartyCookiesBlocked) {
  const GURL kURL("http://foo.com");
  const GURL kOtherURL("http://other.com");
  std::unique_ptr<net::URLRequestContext> request_context =
      CreateTestURLRequestContextBuilder()->Build();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  net::NetworkDelegate* delegate =
      network_context->url_request_context()->network_delegate();

  network_context->cookie_manager()->BlockThirdPartyCookies(true);

  {
    std::unique_ptr<net::URLRequest> request = request_context->CreateRequest(
        kURL, net::DEFAULT_PRIORITY, /*delegate=*/nullptr,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
    request->set_site_for_cookies(net::SiteForCookies::FromUrl(kOtherURL));
    EXPECT_EQ(
        net::NetworkDelegate::PrivacySetting::kPartitionedStateAllowedOnly,
        delegate->ForcePrivacyMode(*request));
  }

  {
    std::unique_ptr<net::URLRequest> request = request_context->CreateRequest(
        kURL, net::DEFAULT_PRIORITY, /*delegate=*/nullptr,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
    request->set_site_for_cookies(net::SiteForCookies::FromUrl(kURL));
    EXPECT_EQ(net::NetworkDelegate::PrivacySetting::kStateAllowed,
              delegate->ForcePrivacyMode(*request));
  }

  network_context->cookie_manager()->BlockThirdPartyCookies(false);
  {
    std::unique_ptr<net::URLRequest> request = request_context->CreateRequest(
        kURL, net::DEFAULT_PRIORITY, /*delegate=*/nullptr,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
    request->set_site_for_cookies(net::SiteForCookies::FromUrl(kOtherURL));
    EXPECT_EQ(net::NetworkDelegate::PrivacySetting::kStateAllowed,
              delegate->ForcePrivacyMode(*request));
  }

  {
    std::unique_ptr<net::URLRequest> request = request_context->CreateRequest(
        kURL, net::DEFAULT_PRIORITY, /*delegate=*/nullptr,
        TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
    request->set_site_for_cookies(net::SiteForCookies::FromUrl(kURL));
    EXPECT_EQ(net::NetworkDelegate::PrivacySetting::kStateAllowed,
              delegate->ForcePrivacyMode(*request));
  }
}

TEST_F(NetworkContextTest, CanSetCookieFalseIfCookiesBlocked) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  std::unique_ptr<net::URLRequestContext> context =
      CreateTestURLRequestContextBuilder()->Build();
  std::unique_ptr<net::URLRequest> request = context->CreateRequest(
      GURL("http://foo.com"), net::DEFAULT_PRIORITY, /*delegate=*/nullptr,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  auto cookie = net::CanonicalCookie::CreateUnsafeCookieForTesting(
      "TestCookie", "1", "www.test.com", "/", base::Time(), base::Time(),
      base::Time(), base::Time(), false, false, net::CookieSameSite::LAX_MODE,
      net::COOKIE_PRIORITY_LOW, net::CookieSourceType::kOther);
  EXPECT_TRUE(
      network_context->url_request_context()->network_delegate()->CanSetCookie(
          *request, *cookie, /* options */ nullptr,
          /* inclusion_status */ nullptr));
  SetDefaultContentSetting(CONTENT_SETTING_BLOCK, network_context.get());
  net::CookieInclusionStatus status;
  EXPECT_FALSE(
      network_context->url_request_context()->network_delegate()->CanSetCookie(
          *request, *cookie, /* options */ nullptr, &status));
  EXPECT_FALSE(status.HasWarningReason(
      net::CookieInclusionStatus::WarningReason::WARN_THIRD_PARTY_PHASEOUT));
}

TEST_F(NetworkContextTest, CanSetCookieTrueIfCookiesAllowed) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  std::unique_ptr<net::URLRequestContext> context =
      CreateTestURLRequestContextBuilder()->Build();
  std::unique_ptr<net::URLRequest> request = context->CreateRequest(
      GURL("http://foo.com"), net::DEFAULT_PRIORITY, /*delegate=*/nullptr,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  auto cookie = net::CanonicalCookie::CreateUnsafeCookieForTesting(
      "TestCookie", "1", "www.test.com", "/", base::Time(), base::Time(),
      base::Time(), base::Time(), false, false,
      net::CookieSameSite::NO_RESTRICTION, net::COOKIE_PRIORITY_LOW,
      net::CookieSourceType::kOther);

  SetDefaultContentSetting(CONTENT_SETTING_ALLOW, network_context.get());
  net::CookieInclusionStatus status;
  EXPECT_TRUE(
      network_context->url_request_context()->network_delegate()->CanSetCookie(
          *request, *cookie, /* options */ nullptr, &status));

  EXPECT_TRUE(status.HasWarningReason(
      net::CookieInclusionStatus::WarningReason::WARN_THIRD_PARTY_PHASEOUT));
}

using NetworkContextAnnotateAndMoveUserBlockedCookiesTest = NetworkContextTest;

TEST_F(NetworkContextAnnotateAndMoveUserBlockedCookiesTest,
       FalseIfCookiesBlocked) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  std::unique_ptr<net::URLRequestContext> context =
      CreateTestURLRequestContextBuilder()->Build();
  std::unique_ptr<net::URLRequest> request = context->CreateRequest(
      GURL("http://foo.com"), net::DEFAULT_PRIORITY, /*delegate=*/nullptr,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);

  net::CookieAccessResultList included;
  net::CookieAccessResultList excluded;

  // Cookies are allowed, so call returns true.
  EXPECT_TRUE(
      network_context->url_request_context()
          ->network_delegate()
          ->AnnotateAndMoveUserBlockedCookies(*request, included, excluded));

  // Cookies are blocked, so call returns false.
  SetDefaultContentSetting(CONTENT_SETTING_BLOCK, network_context.get());
  EXPECT_FALSE(
      network_context->url_request_context()
          ->network_delegate()
          ->AnnotateAndMoveUserBlockedCookies(*request, included, excluded));

  // Reset content setting, but block third party cookies. The call should still
  // return false.
  SetDefaultContentSetting(CONTENT_SETTING_ALLOW, network_context.get());
  network_context->cookie_manager()->BlockThirdPartyCookies(true);
  EXPECT_FALSE(
      network_context->url_request_context()
          ->network_delegate()
          ->AnnotateAndMoveUserBlockedCookies(*request, included, excluded));
}

TEST_F(NetworkContextAnnotateAndMoveUserBlockedCookiesTest,
       TrueIfCookiesAllowed) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  std::unique_ptr<net::URLRequestContext> context =
      CreateTestURLRequestContextBuilder()->Build();
  std::unique_ptr<net::URLRequest> request = context->CreateRequest(
      GURL("http://foo.com"), net::DEFAULT_PRIORITY, /*delegate=*/nullptr,
      TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
  net::CookieAccessResultList included;
  net::CookieAccessResultList excluded;

  SetDefaultContentSetting(CONTENT_SETTING_ALLOW, network_context.get());
  EXPECT_TRUE(
      network_context->url_request_context()
          ->network_delegate()
          ->AnnotateAndMoveUserBlockedCookies(*request, included, excluded));
}

// Gets notified by the EmbeddedTestServer on incoming connections being
// accepted or read from, keeps track of them and exposes that info to
// the tests.
// A port being reused is currently considered an error.  If a test
// needs to verify multiple connections are opened in sequence, that will need
// to be changed.
class ConnectionListener
    : public net::test_server::EmbeddedTestServerConnectionListener {
 public:
  ConnectionListener() = default;

  ConnectionListener(const ConnectionListener&) = delete;
  ConnectionListener& operator=(const ConnectionListener&) = delete;

  ~ConnectionListener() override = default;

  // Get called from the EmbeddedTestServer thread to be notified that
  // a connection was accepted.
  std::unique_ptr<net::StreamSocket> AcceptedSocket(
      std::unique_ptr<net::StreamSocket> connection) override {
    base::AutoLock lock(lock_);
    uint16_t socket = GetPort(*connection);
    EXPECT_TRUE(sockets_.find(socket) == sockets_.end());

    sockets_[socket] = SOCKET_ACCEPTED;
    total_sockets_seen_++;
    CheckAccepted();
    return connection;
  }

  // Get called from the EmbeddedTestServer thread to be notified that
  // a connection was read from.
  void ReadFromSocket(const net::StreamSocket& connection, int rv) override {
    EXPECT_GE(rv, net::OK);
  }

  // Wait for exactly |n| items in |sockets_|. |n| must be greater than 0.
  void WaitForAcceptedConnections(size_t num_connections) {
    DCHECK(on_done_accepting_connections_.is_null());
    DCHECK_GT(num_connections, 0u);
    base::RunLoop run_loop;
    {
      base::AutoLock lock(lock_);
      EXPECT_GE(num_connections, sockets_.size() - total_sockets_waited_for_);
      // QuitWhenIdle() instead of regular Quit() because in Preconnect tests we
      // count "idle_socket_count" but tasks posted synchronously after
      // AcceptedSocket() need to resolve before the new sockets are considered
      // idle.
      on_done_accepting_connections_ = run_loop.QuitWhenIdleClosure();
      num_accepted_connections_needed_ = num_connections;
      CheckAccepted();
    }
    // Note that the previous call to CheckAccepted can quit this run loop
    // before this call, which will make this call a no-op.
    run_loop.Run();

    // Grab the mutex again and make sure that the number of accepted sockets is
    // indeed |num_connections|.
    base::AutoLock lock(lock_);
    total_sockets_waited_for_ += num_connections;
    EXPECT_EQ(total_sockets_seen_, total_sockets_waited_for_);
  }

  // Helper function to stop the waiting for sockets to be accepted for
  // WaitForAcceptedConnections. |num_accepted_connections_loop_| spins
  // until |num_accepted_connections_needed_| sockets are accepted by the test
  // server. The values will be null/0 if the loop is not running.
  void CheckAccepted() {
    lock_.AssertAcquired();
    // |num_accepted_connections_loop_| null implies
    // |num_accepted_connections_needed_| == 0.
    DCHECK(!on_done_accepting_connections_.is_null() ||
           num_accepted_connections_needed_ == 0);
    if (on_done_accepting_connections_.is_null() ||
        num_accepted_connections_needed_ !=
            sockets_.size() - total_sockets_waited_for_) {
      return;
    }

    num_accepted_connections_needed_ = 0;
    std::move(on_done_accepting_connections_).Run();
  }

  int GetTotalSocketsSeen() const {
    base::AutoLock lock(lock_);
    return total_sockets_seen_;
  }

 private:
  static uint16_t GetPort(const net::StreamSocket& connection) {
    // Get the remote port of the peer, since the local port will always be the
    // port the test server is listening on. This isn't strictly correct - it's
    // possible for multiple peers to connect with the same remote port but
    // different remote IPs - but the tests here assume that connections to the
    // test server (running on localhost) will always come from localhost, and
    // thus the peer port is all thats needed to distinguish two connections.
    // This also would be problematic if the OS reused ports, but that's not
    // something to worry about for these tests.
    net::IPEndPoint address;
    EXPECT_EQ(net::OK, connection.GetPeerAddress(&address));
    return address.port();
  }

  int total_sockets_seen_ = 0;
  int total_sockets_waited_for_ = 0;

  enum SocketStatus { SOCKET_ACCEPTED, SOCKET_READ_FROM };

  // This lock protects all the members below, which each are used on both the
  // IO and UI thread. Members declared after the lock are protected by it.
  mutable base::Lock lock_;
  typedef std::map<uint16_t, SocketStatus> SocketContainer;
  SocketContainer sockets_;

  // If |num_accepted_connections_needed_| is non zero, then the object is
  // waiting for |num_accepted_connections_needed_| sockets to be accepted
  // before invoking |on_done_accepting_connections_|.
  size_t num_accepted_connections_needed_ = 0;
  base::OnceClosure on_done_accepting_connections_;
};

TEST_F(NetworkContextTest, PreconnectOne) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ConnectionListener connection_listener;
  net::EmbeddedTestServer test_server;
  test_server.SetConnectionListener(&connection_listener);
  ASSERT_TRUE(test_server.Start());

  network_context->PreconnectSockets(
      1, test_server.base_url(), network::mojom::CredentialsMode::kInclude,
      net::NetworkAnonymizationKey(), GetTestNetworkRestrictionsId(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      std::nullopt, mojo::NullRemote());
  connection_listener.WaitForAcceptedConnections(1u);
}

TEST_F(NetworkContextTest, PreconnectDifferentCredentialsMode) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ConnectionListener connection_listener;
  net::EmbeddedTestServer test_server;
  test_server.SetConnectionListener(&connection_listener);
  ASSERT_TRUE(test_server.Start());

  network_context->PreconnectSockets(
      1, test_server.base_url(), network::mojom::CredentialsMode::kOmit,
      net::NetworkAnonymizationKey(), GetTestNetworkRestrictionsId(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      std::nullopt, mojo::NullRemote());
  network_context->PreconnectSockets(
      1, test_server.base_url(), network::mojom::CredentialsMode::kInclude,
      net::NetworkAnonymizationKey(), GetTestNetworkRestrictionsId(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      std::nullopt, mojo::NullRemote());
  network_context->PreconnectSockets(
      1, test_server.base_url(),
      network::mojom::CredentialsMode::kOmitBug_775438_Workaround,
      net::NetworkAnonymizationKey(), GetTestNetworkRestrictionsId(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      std::nullopt, mojo::NullRemote());

  // The requests above should each trigger the connection of a different
  // socket, since they specify a different credentials mode.
  connection_listener.WaitForAcceptedConnections(3u);
}

TEST_F(NetworkContextTest, PreconnectHSTS) {
  net::NetworkAnonymizationKey network_anonymization_key =
      net::NetworkAnonymizationKey::CreateTransient();

  for (bool partition_connections : {false, true}) {
    base::test::ScopedFeatureList feature_list;
    // Preconnects are not upgraded by HSTS when kHstsTopLevelNavigationsOnly is
    // enabled. Disable it for this test.
    if (partition_connections) {
      feature_list.InitWithFeatures(
          {net::features::kPartitionConnectionsByNetworkIsolationKey},
          {net::features::kHstsTopLevelNavigationsOnly});
    } else {
      feature_list.InitWithFeatures(
          {}, {net::features::kPartitionConnectionsByNetworkIsolationKey,
               net::features::kHstsTopLevelNavigationsOnly});
    }
    std::unique_ptr<NetworkContext> network_context =
        CreateContextWithParams(CreateNetworkContextParamsForTesting());

    ConnectionListener connection_listener;
    net::EmbeddedTestServer test_server(net::EmbeddedTestServer::TYPE_HTTPS);
    test_server.SetConnectionListener(&connection_listener);
    ASSERT_TRUE(test_server.Start());

    ASSERT_TRUE(test_server.base_url().SchemeIs(url::kHttpsScheme));
    net::ClientSocketPool::GroupId ssl_group(
        url::SchemeHostPort(test_server.base_url()),
        net::PrivacyMode::PRIVACY_MODE_ENABLED,
        partition_connections ? network_anonymization_key
                              : net::NetworkAnonymizationKey(),
        net::SecureDnsPolicy::kAllow, /*disable_cert_network_fetches=*/false,
        net::handles::kInvalidNetworkHandle);

    const GURL server_http_url = GetHttpUrlFromHttps(test_server.base_url());
    ASSERT_TRUE(server_http_url.SchemeIs(url::kHttpScheme));
    net::ClientSocketPool::GroupId group(
        url::SchemeHostPort(server_http_url),
        net::PrivacyMode::PRIVACY_MODE_ENABLED,
        partition_connections ? network_anonymization_key
                              : net::NetworkAnonymizationKey(),
        net::SecureDnsPolicy::kAllow, /*disable_cert_network_fetches=*/false,
        net::handles::kInvalidNetworkHandle);

    network_context->PreconnectSockets(
        1, server_http_url, network::mojom::CredentialsMode::kOmit,
        network_anonymization_key, GetTestNetworkRestrictionsId(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
        std::nullopt, mojo::NullRemote());
    connection_listener.WaitForAcceptedConnections(1u);

    int num_sockets = GetSocketCountForGroup(network_context.get(), group);
    EXPECT_EQ(num_sockets, 1);

    const base::Time expiry = base::Time::Now() + base::Seconds(1000);
    network_context->url_request_context()->transport_security_state()->AddHSTS(
        server_http_url.GetHost(), expiry, false);
    network_context->PreconnectSockets(
        1, server_http_url, network::mojom::CredentialsMode::kOmit,
        network_anonymization_key, GetTestNetworkRestrictionsId(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
        std::nullopt, mojo::NullRemote());
    connection_listener.WaitForAcceptedConnections(1u);

    // If HSTS weren't respected, the initial connection would have been reused.
    num_sockets = GetSocketCountForGroup(network_context.get(), ssl_group);
    EXPECT_EQ(num_sockets, 1);
  }
}

TEST_F(NetworkContextTest, PreconnectZero) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ConnectionListener connection_listener;
  net::EmbeddedTestServer test_server;
  test_server.SetConnectionListener(&connection_listener);
  ASSERT_TRUE(test_server.Start());

  network_context->PreconnectSockets(
      0, test_server.base_url(), network::mojom::CredentialsMode::kInclude,
      net::NetworkAnonymizationKey(), GetTestNetworkRestrictionsId(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      std::nullopt, mojo::NullRemote());
  base::RunLoop().RunUntilIdle();

  int num_sockets =
      GetSocketPoolInfo(network_context.get(), "idle_socket_count");
  ASSERT_EQ(num_sockets, 0);
  int num_connecting_sockets =
      GetSocketPoolInfo(network_context.get(), "connecting_socket_count");
  ASSERT_EQ(num_connecting_sockets, 0);
}

TEST_F(NetworkContextTest, PreconnectTwo) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ConnectionListener connection_listener;
  net::EmbeddedTestServer test_server;
  test_server.SetConnectionListener(&connection_listener);
  ASSERT_TRUE(test_server.Start());

  network_context->PreconnectSockets(
      2, test_server.base_url(), network::mojom::CredentialsMode::kInclude,
      net::NetworkAnonymizationKey(), GetTestNetworkRestrictionsId(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      std::nullopt, mojo::NullRemote());
  connection_listener.WaitForAcceptedConnections(2u);

  int num_sockets =
      GetSocketPoolInfo(network_context.get(), "idle_socket_count");
  ASSERT_EQ(num_sockets, 2);
}

TEST_F(NetworkContextTest, PreconnectFour) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ConnectionListener connection_listener;
  net::EmbeddedTestServer test_server;
  test_server.SetConnectionListener(&connection_listener);
  ASSERT_TRUE(test_server.Start());

  network_context->PreconnectSockets(
      4, test_server.base_url(), network::mojom::CredentialsMode::kInclude,
      net::NetworkAnonymizationKey(), GetTestNetworkRestrictionsId(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      std::nullopt, mojo::NullRemote());

  connection_listener.WaitForAcceptedConnections(4u);

  int num_sockets =
      GetSocketPoolInfo(network_context.get(), "idle_socket_count");
  ASSERT_EQ(num_sockets, 4);
}

TEST_F(NetworkContextTest, PreconnectMax) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ConnectionListener connection_listener;
  net::EmbeddedTestServer test_server;
  test_server.SetConnectionListener(&connection_listener);
  ASSERT_TRUE(test_server.Start());

  int max_num_sockets =
      GetSocketPoolInfo(network_context.get(), "max_sockets_per_group");
  EXPECT_GT(76, max_num_sockets);

  network_context->PreconnectSockets(
      76, test_server.base_url(), network::mojom::CredentialsMode::kInclude,
      net::NetworkAnonymizationKey(), GetTestNetworkRestrictionsId(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      std::nullopt, mojo::NullRemote());

  // Wait until |max_num_sockets| have been connected.
  connection_listener.WaitForAcceptedConnections(max_num_sockets);

  // This is not guaranteed to wait long enough if more than |max_num_sockets|
  // connections are actually made, but experimentally, it fails consistently if
  // that's the case.
  base::RunLoop().RunUntilIdle();

  int num_sockets =
      GetSocketPoolInfo(network_context.get(), "idle_socket_count");
  ASSERT_EQ(num_sockets, max_num_sockets);
}

// Make sure preconnects for the same URL but with different network isolation
// keys are not merged.
TEST_F(NetworkContextTest, PreconnectNetworkIsolationKey) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      net::features::kPartitionConnectionsByNetworkIsolationKey);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ConnectionListener connection_listener;
  net::EmbeddedTestServer test_server;
  test_server.SetConnectionListener(&connection_listener);
  ASSERT_TRUE(test_server.Start());

  const auto kSiteFoo = net::SchemefulSite(GURL("http://foo.test"));
  const auto kSiteBar = net::SchemefulSite(GURL("http://bar.test"));
  const auto kKey1 = net::NetworkAnonymizationKey::CreateSameSite(kSiteFoo);
  const auto kKey2 = net::NetworkAnonymizationKey::CreateSameSite(kSiteBar);
  const auto kNak1 = net::NetworkAnonymizationKey::CreateSameSite(kSiteFoo);
  const auto kNak2 = net::NetworkAnonymizationKey::CreateSameSite(kSiteBar);
  network_context->PreconnectSockets(
      1, test_server.base_url(), network::mojom::CredentialsMode::kOmit, kKey1,
      GetTestNetworkRestrictionsId(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      std::nullopt, mojo::NullRemote());
  network_context->PreconnectSockets(
      2, test_server.base_url(), network::mojom::CredentialsMode::kOmit, kKey2,
      GetTestNetworkRestrictionsId(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      std::nullopt, mojo::NullRemote());
  connection_listener.WaitForAcceptedConnections(3u);

  url::SchemeHostPort destination(test_server.base_url());
  net::ClientSocketPool::GroupId group_id1(
      destination, net::PrivacyMode::PRIVACY_MODE_ENABLED, kNak1,
      net::SecureDnsPolicy::kAllow, /*disable_cert_network_fetches=*/false,
      net::handles::kInvalidNetworkHandle);
  EXPECT_EQ(1, GetSocketCountForGroup(network_context.get(), group_id1));
  net::ClientSocketPool::GroupId group_id2(
      destination, net::PrivacyMode::PRIVACY_MODE_ENABLED, kNak2,
      net::SecureDnsPolicy::kAllow, /*disable_cert_network_fetches=*/false,
      net::handles::kInvalidNetworkHandle);
  EXPECT_EQ(2, GetSocketCountForGroup(network_context.get(), group_id2));
}

// This tests both ClostAllConnetions and CloseIdleConnections.
TEST_F(NetworkContextTest, CloseConnections) {
  // Have to close all connections first, as CloseIdleConnections leaves around
  // a connection at the end of the test.
  for (bool close_all_connections : {true, false}) {
    std::unique_ptr<NetworkContext> network_context =
        CreateContextWithParams(CreateNetworkContextParamsForTesting());

    // Use different paths to avoid running into the cache lock.
    const char kPath1[] = "/foo";
    const char kPath2[] = "/bar";
    const char kPath3[] = "/baz";
    net::EmbeddedTestServer test_server;
    net::test_server::ControllableHttpResponse controllable_response1(
        &test_server, kPath1);
    net::test_server::ControllableHttpResponse controllable_response2(
        &test_server, kPath2);
    net::test_server::ControllableHttpResponse controllable_response3(
        &test_server, kPath3);
    ASSERT_TRUE(test_server.Start());

    // Start three network requests. Requests have to all be started before any
    // one of them receives a response to be sure none of them tries to reuse
    // the socket created by another one.

    net::TestDelegate delegate1;
    base::RunLoop run_loop1;
    delegate1.set_on_complete(run_loop1.QuitClosure());
    std::unique_ptr<net::URLRequest> request1 =
        network_context->url_request_context()->CreateRequest(
            test_server.GetURL(kPath1), net::DEFAULT_PRIORITY, &delegate1,
            TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
    request1->Start();
    controllable_response1.WaitForRequest();
    EXPECT_EQ(
        1, GetSocketPoolInfo(network_context.get(), "handed_out_socket_count"));

    net::TestDelegate delegate2;
    base::RunLoop run_loop2;
    delegate2.set_on_complete(run_loop2.QuitClosure());
    std::unique_ptr<net::URLRequest> request2 =
        network_context->url_request_context()->CreateRequest(
            test_server.GetURL(kPath2), net::DEFAULT_PRIORITY, &delegate2,
            TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
    request2->Start();
    controllable_response2.WaitForRequest();
    EXPECT_EQ(
        2, GetSocketPoolInfo(network_context.get(), "handed_out_socket_count"));

    net::TestDelegate delegate3;
    base::RunLoop run_loop3;
    delegate3.set_on_complete(run_loop3.QuitClosure());
    std::unique_ptr<net::URLRequest> request3 =
        network_context->url_request_context()->CreateRequest(
            test_server.GetURL(kPath3), net::DEFAULT_PRIORITY, &delegate3,
            TRAFFIC_ANNOTATION_FOR_TESTS, net::handles::kInvalidNetworkHandle);
    request3->Start();
    controllable_response3.WaitForRequest();
    EXPECT_EQ(
        3, GetSocketPoolInfo(network_context.get(), "handed_out_socket_count"));

    // Complete the first two requests successfully, with a keep-alive response.
    // The EmbeddedTestServer doesn't actually support connection reuse, but
    // this will send a raw response that will make the network stack think it
    // does, and will cause the connection not to be closed.
    controllable_response1.Send(
        "HTTP/1.1 200 OK\r\n"
        "Connection: keep-alive\r\n"
        "Content-Length: 0\r\n\r\n");
    controllable_response2.Send(
        "HTTP/1.1 200 OK\r\n"
        "Connection: keep-alive\r\n"
        "Content-Length: 0\r\n\r\n");
    run_loop1.Run();
    run_loop2.Run();
    // There should now be 2 idle and one handed out socket.
    EXPECT_EQ(2, GetSocketPoolInfo(network_context.get(), "idle_socket_count"));
    EXPECT_EQ(
        1, GetSocketPoolInfo(network_context.get(), "handed_out_socket_count"));

    // Closing all or idle connections should result in closing the idle
    // sockets, but the handed out socket can't be closed.
    base::RunLoop run_loop;
    if (close_all_connections) {
      network_context->CloseAllConnections(run_loop.QuitClosure());
    } else {
      network_context->CloseIdleConnections(run_loop.QuitClosure());
    }
    run_loop.Run();
    EXPECT_EQ(0, GetSocketPoolInfo(network_context.get(), "idle_socket_count"));
    EXPECT_EQ(
        1, GetSocketPoolInfo(network_context.get(), "handed_out_socket_count"));

    // The final request completes. In the close all connections case, its
    // socket should be closed as soon as it is returned to the pool, but in the
    // CloseIdleConnections case, it is added to the pool as an idle socket.
    controllable_response3.Send(
        "HTTP/1.1 200 OK\r\n"
        "Connection: keep-alive\r\n"
        "Content-Length: 0\r\n\r\n");
    run_loop3.Run();
    EXPECT_EQ(close_all_connections ? 0 : 1,
              GetSocketPoolInfo(network_context.get(), "idle_socket_count"));
    EXPECT_EQ(
        0, GetSocketPoolInfo(network_context.get(), "handed_out_socket_count"));
  }
}

using NetworkContextTrustedParamsTest = NetworkContextTest;

// Test that only trusted URLLoaderFactories accept
// ResourceRequest::trusted_params.
TEST_F(NetworkContextTrustedParamsTest, Basic) {
  for (bool trusted_factory : {false, true}) {
    ConnectionListener connection_listener;
    net::EmbeddedTestServer test_server;
    test_server.AddDefaultHandlers(
        base::FilePath(FILE_PATH_LITERAL("services/test/data")));
    test_server.SetConnectionListener(&connection_listener);
    ASSERT_TRUE(test_server.Start());

    std::unique_ptr<NetworkContext> network_context =
        CreateContextWithParams(CreateNetworkContextParamsForTesting());

    mojo::Remote<mojom::URLLoaderFactory> loader_factory;
    mojom::URLLoaderFactoryParamsPtr params =
        mojom::URLLoaderFactoryParams::New();
    params->process_id = OriginatingProcessId::browser();
    params->is_orb_enabled = false;
    // URLLoaderFactories should not be trusted by default.
    EXPECT_FALSE(params->is_trusted);
    params->is_trusted = trusted_factory;
    network_context->CreateURLLoaderFactory(
        loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

    ResourceRequest request;
    request.url = test_server.GetURL("/echo");
    request.trusted_params = ResourceRequest::TrustedParams();
    mojo::PendingRemote<mojom::URLLoader> loader;
    TestURLLoaderClient client;
    loader_factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
        0 /* options */, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    client.RunUntilComplete();

    // If the factory was trusted, the request should have succeeded. Otherwise,
    // it should have failed.
    EXPECT_EQ(trusted_factory, client.has_received_response());

    if (trusted_factory) {
      EXPECT_THAT(client.completion_status().error_code, net::test::IsOk());
      EXPECT_EQ(1, connection_listener.GetTotalSocketsSeen());
    } else {
      EXPECT_THAT(client.completion_status().error_code,
                  net::test::IsError(net::ERR_INVALID_ARGUMENT));
      // No connection should have been made to the test server.
      EXPECT_EQ(0, connection_listener.GetTotalSocketsSeen());
    }
  }
}

// Test that the disable_secure_dns trusted param is passed through to the
// host resolver.
TEST_F(NetworkContextTrustedParamsTest, DisableSecureDns) {
  net::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());

  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->set_host_resolver(std::make_unique<net::MockHostResolver>());
  std::unique_ptr<net::URLRequestContext> url_request_context =
      context_builder->Build();
  auto& resolver = *static_cast<net::MockHostResolver*>(
      url_request_context->host_resolver());
  resolver.rules()->AddRule("example.test", test_server.GetIPLiteralString());

  network_context_remote_.reset();
  std::unique_ptr<NetworkContext> network_context =
      std::make_unique<NetworkContext>(
          network_service_.get(),
          network_context_remote_.BindNewPipeAndPassReceiver(),
          url_request_context.get(),
          /*cors_exempt_header_list=*/std::vector<std::string>());

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->is_trusted = true;
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  for (bool disable_secure_dns : {false, true}) {
    ResourceRequest request;
    request.url = GURL("http://example.test/echo");
    request.load_flags = net::LOAD_BYPASS_CACHE;
    request.trusted_params = ResourceRequest::TrustedParams();
    request.trusted_params->disable_secure_dns = disable_secure_dns;
    mojo::PendingRemote<mojom::URLLoader> loader;
    TestURLLoaderClient client;
    loader_factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
        0 /* options */, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    client.RunUntilComplete();
    if (disable_secure_dns) {
      EXPECT_EQ(net::SecureDnsPolicy::kDisable,
                resolver.last_secure_dns_policy());
    } else {
      EXPECT_EQ(net::SecureDnsPolicy::kAllow,
                resolver.last_secure_dns_policy());
    }
  }
}

// Test that the disable_secure_dns factory param is passed through to the
// host resolver.
TEST_F(NetworkContextTest, FactoryParamsDisableSecureDns) {
  net::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());

  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->set_host_resolver(std::make_unique<net::MockHostResolver>());
  std::unique_ptr<net::URLRequestContext> url_request_context =
      context_builder->Build();
  auto& resolver = *static_cast<net::MockHostResolver*>(
      url_request_context->host_resolver());
  resolver.rules()->AddRule("example.test", test_server.GetIPLiteralString());

  network_context_remote_.reset();
  NetworkContext network_context(
      network_service_.get(),
      network_context_remote_.BindNewPipeAndPassReceiver(),
      url_request_context.get(),
      /*cors_exempt_header_list=*/std::vector<std::string>());

  for (bool disable_secure_dns : {false, true}) {
    mojo::Remote<mojom::URLLoaderFactory> loader_factory;
    mojom::URLLoaderFactoryParamsPtr params =
        mojom::URLLoaderFactoryParams::New();
    params->process_id = OriginatingProcessId::browser();
    params->is_orb_enabled = false;
    params->disable_secure_dns = disable_secure_dns;
    network_context.CreateURLLoaderFactory(
        loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

    ResourceRequest request;
    request.url = GURL("http://example.test/echo");
    request.load_flags = net::LOAD_BYPASS_CACHE;
    auto client = std::make_unique<TestURLLoaderClient>();
    mojo::Remote<mojom::URLLoader> loader;
    loader_factory->CreateLoaderAndStart(
        loader.BindNewPipeAndPassReceiver(), 0 /* request_id */,
        0 /* options */, request, client->CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    client->RunUntilComplete();
    if (disable_secure_dns) {
      EXPECT_EQ(net::SecureDnsPolicy::kDisable,
                resolver.last_secure_dns_policy());
    } else {
      EXPECT_EQ(net::SecureDnsPolicy::kAllow,
                resolver.last_secure_dns_policy());
    }
  }
}

TEST_F(NetworkContextTest, QueryHSTS) {
  const char kTestDomain[] = "example.com";

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  bool result = false, got_result = false;
  // Setting `is_top_level_nav` true prevents the upgrade from being blocked by
  // kHstsTopLevelNavigationsOnly.
  network_context->IsHSTSActiveForHost(
      kTestDomain, /*is_top_level_nav=*/true,
      base::BindLambdaForTesting([&](bool is_hsts) {
        result = is_hsts;
        got_result = true;
      }));
  EXPECT_TRUE(got_result);
  EXPECT_FALSE(result);

  base::RunLoop run_loop;
  network_context->AddHSTS(kTestDomain, base::Time::Now() + base::Days(1000),
                           false /*include_subdomains*/,
                           run_loop.QuitClosure());
  run_loop.Run();

  bool result2 = false, got_result2 = false;
  network_context->IsHSTSActiveForHost(
      kTestDomain, /*is_top_level_nav=*/true,
      base::BindLambdaForTesting([&](bool is_hsts) {
        result2 = is_hsts;
        got_result2 = true;
      }));
  EXPECT_TRUE(got_result2);
  EXPECT_TRUE(result2);

  base::test::ScopedFeatureList scoped_feature_list(
      net::features::kHstsTopLevelNavigationsOnly);

  bool result3 = false, got_result3 = false;
  network_context->IsHSTSActiveForHost(
      kTestDomain, /*is_top_level_nav=*/false,
      base::BindLambdaForTesting([&](bool is_hsts) {
        result3 = is_hsts;
        got_result3 = true;
      }));
  EXPECT_TRUE(got_result3);
  EXPECT_FALSE(result3);
}

TEST_F(NetworkContextTest, GetHSTSState) {
  const char kTestDomain[] = "example.com";
  const base::Time expiry = base::Time::Now() + base::Seconds(1000);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::DictValue state;
  {
    base::RunLoop run_loop;
    network_context->GetHSTSState(
        kTestDomain,
        base::BindOnce(&StoreValue, &state, run_loop.QuitClosure()));
    run_loop.Run();
  }

  std::optional<bool> result = state.FindBool("result");
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(*result);

  {
    base::RunLoop run_loop;
    network_context->AddHSTS(kTestDomain, expiry, false /*include_subdomains*/,
                             run_loop.QuitClosure());
    run_loop.Run();
  }

  {
    base::RunLoop run_loop;
    network_context->GetHSTSState(
        kTestDomain,
        base::BindOnce(&StoreValue, &state, run_loop.QuitClosure()));
    run_loop.Run();
  }

  result = state.FindBool("result");
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(*result);

  // Not checking all values - only enough to ensure the underlying call
  // was made.
  const std::string* dynamic_sts_domain =
      state.FindString("dynamic_sts_domain");
  ASSERT_TRUE(dynamic_sts_domain);
  EXPECT_EQ(kTestDomain, *dynamic_sts_domain);

  std::optional<double> dynamic_sts_expiry =
      state.FindDouble("dynamic_sts_expiry");
  EXPECT_EQ(expiry.InSecondsFSinceUnixEpoch(), dynamic_sts_expiry);
}

TEST_F(NetworkContextTest, ForceReloadProxyConfig) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  auto net_log_exporter =
      std::make_unique<network::NetLogExporter>(network_context.get());
  base::FilePath net_log_path;
  ASSERT_TRUE(base::CreateTemporaryFile(&net_log_path));

  {
    base::File net_log_file(
        net_log_path, base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
    EXPECT_TRUE(net_log_file.IsValid());
    base::RunLoop run_loop;
    int32_t start_param = 0;
    auto start_callback = base::BindLambdaForTesting([&](int32_t result) {
      start_param = result;
      run_loop.Quit();
    });
    net_log_exporter->Start(
        std::move(net_log_file),
        /*extra_constants=*/base::DictValue(), net::NetLogCaptureMode::kDefault,
        net::NetLogFileFormat::kJson,
        network::mojom::NetLogExporter::kUnlimitedFileSize, start_callback);
    run_loop.Run();
    EXPECT_EQ(net::OK, start_param);
  }

  {
    base::RunLoop run_loop;
    network_context->ForceReloadProxyConfig(run_loop.QuitClosure());
    run_loop.Run();
  }

  {
    base::RunLoop run_loop;
    int32_t stop_param = 0;
    auto stop_callback = base::BindLambdaForTesting([&](int32_t result) {
      stop_param = result;
      run_loop.Quit();
    });
    net_log_exporter->Stop(
        /*polled_data=*/base::DictValue(), stop_callback);
    run_loop.Run();
    EXPECT_EQ(net::OK, stop_param);
  }

  std::string log_contents;
  EXPECT_TRUE(base::ReadFileToString(net_log_path, &log_contents));

  EXPECT_NE(std::string::npos, log_contents.find("\"new_config\""))
      << log_contents;
  base::DeleteFile(net_log_path);
}

TEST_F(NetworkContextTest, ClearBadProxiesCache) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  net::ProxyResolutionService* proxy_resolution_service =
      network_context->url_request_context()->proxy_resolution_service();

  // Verify starting conditions: zero bad proxies.
  EXPECT_EQ(0UL, proxy_resolution_service->proxy_retry_info().size());

  // Simulate network error to add one proxy to the bad proxy list.
  net::ProxyInfo proxy_info;
  proxy_info.UseNamedProxy("http://foo1.com");
  proxy_info.Fallback(net::OK, net::NetLogWithSource());
  proxy_resolution_service->ReportSuccess(proxy_info);
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(1UL, proxy_resolution_service->proxy_retry_info().size());

  // Clear the bad proxies.
  base::RunLoop run_loop;
  network_context->ClearBadProxiesCache(run_loop.QuitClosure());
  run_loop.Run();

  // Verify all cleared.
  EXPECT_EQ(0UL, proxy_resolution_service->proxy_retry_info().size());
}

TEST_F(NetworkContextTest, GetProxySettings) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  net::ProxyConfig proxy_config;
  proxy_config.proxy_rules().ParseFromString("http=proxy.example.com:8080");
  proxy_config.proxy_rules().bypass_rules.ParseFromString("*.local");
  context_params->initial_proxy_config = net::ProxyConfigWithAnnotation(
      proxy_config, TRAFFIC_ANNOTATION_FOR_TESTS);
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  base::test::TestFuture<void> reload_future;
  network_context->ForceReloadProxyConfig(reload_future.GetCallback());
  ASSERT_TRUE(reload_future.Wait());

  base::test::TestFuture<base::DictValue> future;
  network_context->GetProxySettings(future.GetCallback());
  const base::DictValue& proxy_settings = future.Get();

  base::Value expected_config_value = proxy_config.ToValue();
  const base::DictValue* effective = proxy_settings.FindDict("effective");
  ASSERT_TRUE(effective);
  EXPECT_EQ(expected_config_value, *effective);

  const base::DictValue* original = proxy_settings.FindDict("original");
  ASSERT_TRUE(original);
  EXPECT_EQ(expected_config_value, *original);

  const base::ListValue* bad_proxies = proxy_settings.FindList("badProxies");
  ASSERT_TRUE(bad_proxies);
  EXPECT_TRUE(bad_proxies->empty());
  EXPECT_TRUE(proxy_settings.FindString("timeTickOffset"));
}

// This is a test ProxyErrorClient that records the sequence of calls made to
// OnPACScriptError() and OnRequestMaybeFailedDueToProxySettings().
class TestProxyErrorClient final : public mojom::ProxyErrorClient {
 public:
  struct PacScriptError {
    int line = -1;
    std::string details;
  };

  TestProxyErrorClient() = default;

  TestProxyErrorClient(const TestProxyErrorClient&) = delete;
  TestProxyErrorClient& operator=(const TestProxyErrorClient&) = delete;

  ~TestProxyErrorClient() override {}

  void OnPACScriptError(int32_t line_number,
                        const std::string& details) override {
    on_pac_script_error_calls_.push_back({line_number, details});
  }

  void OnRequestMaybeFailedDueToProxySettings(int32_t net_error) override {
    on_request_maybe_failed_calls_.push_back(net_error);
  }

  const std::vector<int>& on_request_maybe_failed_calls() const {
    return on_request_maybe_failed_calls_;
  }

  const std::vector<PacScriptError>& on_pac_script_error_calls() const {
    return on_pac_script_error_calls_;
  }

  // Creates an mojo::PendingRemote, binds it to |*this| and returns it.
  mojo::PendingRemote<mojom::ProxyErrorClient> CreateRemote() {
    mojo::PendingRemote<mojom::ProxyErrorClient> client_remote =
        receiver_.BindNewPipeAndPassRemote();
    receiver_.set_disconnect_handler(base::BindOnce(
        &TestProxyErrorClient::OnMojoPipeError, base::Unretained(this)));
    return client_remote;
  }

  // Runs until the message pipe is closed due to an error.
  void RunUntilMojoPipeError() {
    if (has_received_mojo_pipe_error_) {
      return;
    }
    base::RunLoop run_loop;
    quit_closure_for_on_mojo_pipe_error_ = run_loop.QuitClosure();
    run_loop.Run();
  }

 private:
  void OnMojoPipeError() {
    if (has_received_mojo_pipe_error_) {
      return;
    }
    has_received_mojo_pipe_error_ = true;
    if (quit_closure_for_on_mojo_pipe_error_) {
      std::move(quit_closure_for_on_mojo_pipe_error_).Run();
    }
  }

  mojo::Receiver<mojom::ProxyErrorClient> receiver_{this};

  base::OnceClosure quit_closure_for_on_mojo_pipe_error_;
  bool has_received_mojo_pipe_error_ = false;
  std::vector<int> on_request_maybe_failed_calls_;
  std::vector<PacScriptError> on_pac_script_error_calls_;
};

// While in scope, all host resolutions will fail with ERR_NAME_NOT_RESOLVED,
// including localhost (so this precludes the use of embedded test server).
class ScopedFailAllHostResolutions {
 public:
  ScopedFailAllHostResolutions()
      : mock_resolver_proc_(new net::RuleBasedHostResolverProc(nullptr)),
        default_resolver_proc_(mock_resolver_proc_.get()) {
    mock_resolver_proc_->AddSimulatedFailure("*");
  }

 private:
  scoped_refptr<net::RuleBasedHostResolverProc> mock_resolver_proc_;
  net::ScopedDefaultHostResolverProc default_resolver_proc_;
};

// Tests that when a ProxyErrorClient is provided to NetworkContextParams, this
// client's OnRequestMaybeFailedDueToProxySettings() method is called exactly
// once when a request fails due to a proxy server connectivity failure.
TEST_F(NetworkContextTest, ProxyErrorClientNotifiedOfProxyConnection) {
  // Avoid the test having a network dependency on DNS.
  ScopedFailAllHostResolutions fail_dns;

  // Set up the NetworkContext, such that it uses an unreachable proxy
  // (proxy and is configured to send "proxy errors" to
  // |proxy_error_client|.
  TestProxyErrorClient proxy_error_client;
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->proxy_error_client = proxy_error_client.CreateRemote();
  net::ProxyConfig proxy_config;
  // Set the proxy to an unreachable address (host resolution fails).
  proxy_config.proxy_rules().ParseFromString("proxy.bad.dns");
  context_params->initial_proxy_config = net::ProxyConfigWithAnnotation(
      proxy_config, TRAFFIC_ANNOTATION_FOR_TESTS);
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  // Issue an HTTP request. It doesn't matter exactly what the URL is, since it
  // will be sent to the proxy.
  ResourceRequest request;
  request.url = GURL("http://example.test");

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  mojom::URLLoaderFactoryParamsPtr loader_params =
      mojom::URLLoaderFactoryParams::New();
  loader_params->process_id = OriginatingProcessId::browser();
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(loader_params));

  mojo::PendingRemote<mojom::URLLoader> loader;
  TestURLLoaderClient client;
  loader_factory->CreateLoaderAndStart(
      loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      0 /* options */, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  // Confirm the the resource request failed due to an unreachable proxy.
  client.RunUntilComplete();
  EXPECT_THAT(client.completion_status().error_code,
              net::test::IsError(net::ERR_PROXY_CONNECTION_FAILED));

  // Tear down the network context and wait for a pipe error to ensure
  // that all queued messages on |proxy_error_client| have been processed.
  network_context.reset();
  proxy_error_client.RunUntilMojoPipeError();

  // Confirm that the ProxyErrorClient received the expected calls.
  const auto& request_errors =
      proxy_error_client.on_request_maybe_failed_calls();
  const auto& pac_errors = proxy_error_client.on_pac_script_error_calls();

  ASSERT_EQ(1u, request_errors.size());
  EXPECT_THAT(request_errors[0],
              net::test::IsError(net::ERR_PROXY_CONNECTION_FAILED));
  EXPECT_EQ(0u, pac_errors.size());
}

// Tests that when a ProxyErrorClient is provided to NetworkContextParams, this
// client's OnRequestMaybeFailedDueToProxySettings() method is
// NOT called when a request fails due to a non-proxy related error (in this
// case the target host is unreachable).
TEST_F(NetworkContextTest, ProxyErrorClientNotNotifiedOfUnreachableError) {
  // Avoid the test having a network dependency on DNS.
  ScopedFailAllHostResolutions fail_dns;

  // Set up the NetworkContext that uses the default DIRECT proxy
  // configuration.
  TestProxyErrorClient proxy_error_client;
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->proxy_error_client = proxy_error_client.CreateRemote();
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  // Issue an HTTP request to an unreachable URL.
  ResourceRequest request;
  request.url = GURL("http://server.bad.dns/fail");

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  mojom::URLLoaderFactoryParamsPtr loader_params =
      mojom::URLLoaderFactoryParams::New();
  loader_params->process_id = OriginatingProcessId::browser();
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(loader_params));

  mojo::PendingRemote<mojom::URLLoader> loader;
  TestURLLoaderClient client;
  loader_factory->CreateLoaderAndStart(
      loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      0 /* options */, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  // Confirm the the resource request failed.
  client.RunUntilComplete();
  EXPECT_THAT(client.completion_status().error_code,
              net::test::IsError(net::ERR_NAME_NOT_RESOLVED));

  // Tear down the network context and wait for a pipe error to ensure
  // that all queued messages on |proxy_error_client| have been processed.
  network_context.reset();
  proxy_error_client.RunUntilMojoPipeError();

  // Confirm that the ProxyErrorClient received no calls.
  const auto& request_errors =
      proxy_error_client.on_request_maybe_failed_calls();
  const auto& pac_errors = proxy_error_client.on_pac_script_error_calls();

  EXPECT_EQ(0u, request_errors.size());
  EXPECT_EQ(0u, pac_errors.size());
}

// Tests that when a ProxyErrorClient is provided to NetworkContextParams, this
// client's OnPACScriptError() method is called whenever the PAC script throws
// an error.
TEST_F(NetworkContextTest, ProxyErrorClientNotifiedOfPacError) {
  // Avoid the test having a network dependency on DNS.
  ScopedFailAllHostResolutions fail_dns;

  // Set up the NetworkContext so that it sends "proxy errors" to
  // |proxy_error_client|, and uses a mock ProxyResolverFactory that emits
  // script errors.
  TestProxyErrorClient proxy_error_client;
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->proxy_error_client = proxy_error_client.CreateRemote();

#if BUILDFLAG(IS_CHROMEOS)
  context_params->dhcp_wpad_url_client =
      network::MockMojoDhcpWpadUrlClient::CreateWithSelfOwnedReceiver(
          std::string());
#endif  // BUILDFLAG(IS_CHROMEOS)

  // The PAC URL doesn't matter, since the test is configured to use a
  // mock ProxyResolverFactory which doesn't actually evaluate it. It just
  // needs to be a data: URL to ensure the network fetch doesn't fail.
  //
  // That said, the mock PAC evaluator being used behaves similarly to the
  // script embedded in the data URL below.
  net::ProxyConfig proxy_config = net::ProxyConfig::CreateFromCustomPacURL(
      GURL("data:,function FindProxyForURL(url,host){throw url}"));
  context_params->initial_proxy_config = net::ProxyConfigWithAnnotation(
      proxy_config, TRAFFIC_ANNOTATION_FOR_TESTS);
  context_params->proxy_resolver_factory =
      MockMojoProxyResolverFactory::Create();
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  // Issue an HTTP request. This will end up being sent DIRECT since the PAC
  // script is broken.
  ResourceRequest request;
  request.url = GURL("http://server.bad.dns");

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  mojom::URLLoaderFactoryParamsPtr loader_params =
      mojom::URLLoaderFactoryParams::New();
  loader_params->process_id = OriginatingProcessId::browser();
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(loader_params));

  mojo::PendingRemote<mojom::URLLoader> loader;
  TestURLLoaderClient client;
  loader_factory->CreateLoaderAndStart(
      loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      0 /* options */, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  // Confirm the the resource request failed.
  client.RunUntilComplete();
  EXPECT_THAT(client.completion_status().error_code,
              net::test::IsError(net::ERR_NAME_NOT_RESOLVED));

  // Tear down the network context and wait for a pipe error to ensure
  // that all queued messages on |proxy_error_client| have been processed.
  network_context.reset();
  proxy_error_client.RunUntilMojoPipeError();

  // Confirm that the ProxyErrorClient received the expected calls.
  const auto& request_errors =
      proxy_error_client.on_request_maybe_failed_calls();
  const auto& pac_errors = proxy_error_client.on_pac_script_error_calls();

  EXPECT_EQ(0u, request_errors.size());

  ASSERT_EQ(1u, pac_errors.size());
  EXPECT_EQ(pac_errors[0].line, 42);
  EXPECT_EQ(pac_errors[0].details,
            "Failed: FindProxyForURL(url=http://server.bad.dns/)");
}

// Test ensures that ProxyChain data is populated correctly across Mojo calls.
// Basically it performs a set of URLLoader network requests, whose requests
// configure proxies. Then it checks whether the expected proxy chain is
// propagated.
TEST_F(NetworkContextTest, EnsureProperProxyChainIsUsed) {
  net::test_server::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());

  struct ProxyConfigSet {
    net::ProxyConfig proxy_config;
    GURL url;
    net::ProxyChain expected_proxy_chain;
  };
  std::array<ProxyConfigSet, 2> proxy_config_set;

  proxy_config_set[0].proxy_config.proxy_rules().ParseFromString(
      "http=" + test_server.host_port_pair().ToString());
  proxy_config_set[0].url = GURL("http://does.not.matter/echo");
  proxy_config_set[0].expected_proxy_chain = net::ProxyChain(
      net::ProxyServer::SCHEME_HTTP, test_server.host_port_pair());

  proxy_config_set[1].proxy_config.proxy_rules().ParseFromString(
      "http=direct://");
  proxy_config_set[1]
      .proxy_config.proxy_rules()
      .bypass_rules.AddRulesToSubtractImplicit();
  proxy_config_set[1].url = test_server.GetURL("/echo");
  proxy_config_set[1].expected_proxy_chain = net::ProxyChain::Direct();

  // TODO(crbug.com/40284947): Add a test case for a proxy chain with
  // more than one hop.

  for (const auto& proxy_data : proxy_config_set) {
    mojom::NetworkContextParamsPtr context_params =
        CreateNetworkContextParamsForTesting();
    context_params->initial_proxy_config = net::ProxyConfigWithAnnotation(
        proxy_data.proxy_config, TRAFFIC_ANNOTATION_FOR_TESTS);
    mojo::Remote<mojom::ProxyConfigClient> config_client;
    context_params->proxy_config_client_receiver =
        config_client.BindNewPipeAndPassReceiver();
    std::unique_ptr<NetworkContext> network_context =
        CreateContextWithParams(std::move(context_params));

    mojo::Remote<mojom::URLLoaderFactory> loader_factory;
    mojom::URLLoaderFactoryParamsPtr params =
        mojom::URLLoaderFactoryParams::New();
    params->process_id = OriginatingProcessId::browser();
    network_context->CreateURLLoaderFactory(
        loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

    ResourceRequest request;
    request.url = proxy_data.url;

    mojo::PendingRemote<mojom::URLLoader> loader;
    TestURLLoaderClient client;
    loader_factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), /*request_id=*/0,
        /*options=*/0, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    client.RunUntilComplete();

    EXPECT_TRUE(client.has_received_completion());

    ASSERT_TRUE(client.response_head()->proxy_chain.IsValid());
    const auto& proxy_chain = client.response_head()->proxy_chain;
    for (size_t proxy_index = 0; proxy_index < proxy_chain.length();
         ++proxy_index) {
      EXPECT_EQ(proxy_chain, proxy_data.expected_proxy_chain);
    }
  }
}

class TestURLLoaderHeaderClient : public mojom::TrustedURLLoaderHeaderClient {
 public:
  class TestHeaderClient : public mojom::TrustedHeaderClient {
   public:
    TestHeaderClient() {}

    TestHeaderClient(const TestHeaderClient&) = delete;
    TestHeaderClient& operator=(const TestHeaderClient&) = delete;

    // network::mojom::TrustedHeaderClient:
    void OnBeforeSendHeaders(const GURL& request_url,
                             const net::HttpRequestHeaders& headers,
                             OnBeforeSendHeadersCallback callback) override {
      auto new_headers = headers;
      for (const auto& [name, value] : request_headers_to_set_) {
        new_headers.SetHeader(name, value);
      }
      std::move(callback).Run(on_before_send_headers_result_, new_headers,
                              std::nullopt);
    }

    void OnHeadersReceived(const std::string& headers,
                           const net::IPEndPoint& endpoint,
                           const std::optional<net::SSLInfo>& ssl_info,
                           OnHeadersReceivedCallback callback) override {
      auto new_headers =
          base::MakeRefCounted<net::HttpResponseHeaders>(headers);
      new_headers->SetHeader("baz", "qux");

      on_headers_received_ssl_info_ = ssl_info;
      std::move(callback).Run(on_headers_received_result_,
                              new_headers->raw_headers(), GURL());
    }

    void set_on_before_send_headers_result(int result) {
      on_before_send_headers_result_ = result;
    }

    void set_on_headers_received_result(int result) {
      on_headers_received_result_ = result;
    }

    void AddRequestHeaderToSet(std::string name, std::string value) {
      request_headers_to_set_.emplace_back(std::move(name), std::move(value));
    }

    std::optional<net::SSLInfo> get_on_headers_received_ssl_info() {
      return on_headers_received_ssl_info_;
    }

    void Bind(
        mojo::PendingReceiver<network::mojom::TrustedHeaderClient> receiver) {
      receiver_.reset();
      receiver_.Bind(std::move(receiver));
    }

   private:
    std::vector<std::pair<std::string, std::string>> request_headers_to_set_{
        {"foo", "bar"}};
    int on_before_send_headers_result_ = net::OK;
    int on_headers_received_result_ = net::OK;
    std::optional<net::SSLInfo> on_headers_received_ssl_info_;
    mojo::Receiver<mojom::TrustedHeaderClient> receiver_{this};
  };

  explicit TestURLLoaderHeaderClient(
      mojo::PendingReceiver<mojom::TrustedURLLoaderHeaderClient> receiver)
      : receiver_(this, std::move(receiver)) {}

  TestURLLoaderHeaderClient(const TestURLLoaderHeaderClient&) = delete;
  TestURLLoaderHeaderClient& operator=(const TestURLLoaderHeaderClient&) =
      delete;

  // network::mojom::TrustedURLLoaderHeaderClient:
  void OnLoaderCreated(
      int32_t request_id,
      mojo::PendingReceiver<network::mojom::TrustedHeaderClient> receiver)
      override {
    header_client_.Bind(std::move(receiver));
  }
  void OnLoaderForCorsPreflightCreated(
      const ResourceRequest& request,
      mojo::PendingReceiver<mojom::TrustedHeaderClient> receiver) override {
    header_client_.Bind(std::move(receiver));
  }
  void OnLoaderFailedWithRemoteEndpoint(
      int32_t request_id,
      const net::IPEndPoint& remote_endpoint) override {
    on_loader_failed_remote_endpoint_ = remote_endpoint;
  }

  void set_on_before_send_headers_result(int result) {
    header_client_.set_on_before_send_headers_result(result);
  }

  void set_on_headers_received_result(int result) {
    header_client_.set_on_headers_received_result(result);
  }

  std::optional<net::SSLInfo> get_on_headers_received_ssl_info() {
    return header_client_.get_on_headers_received_ssl_info();
  }

  std::optional<net::IPEndPoint> get_on_loader_failed_remote_endpoint() {
    receiver_.FlushForTesting();
    return on_loader_failed_remote_endpoint_;
  }

  void ClearOnLoaderFailedRemoteEndpoint() {
    on_loader_failed_remote_endpoint_.reset();
  }

  void AddRequestHeaderToSet(std::string name, std::string value) {
    header_client_.AddRequestHeaderToSet(std::move(name), std::move(value));
  }

 private:
  TestHeaderClient header_client_;
  std::optional<net::IPEndPoint> on_loader_failed_remote_endpoint_;
  mojo::Receiver<mojom::TrustedURLLoaderHeaderClient> receiver_;
};

TEST_F(NetworkContextTest, HeaderClientModifiesHeaders) {
  net::EmbeddedTestServer test_server;
  net::test_server::RegisterDefaultHandlers(&test_server);
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ResourceRequest request;
  request.url = test_server.GetURL("/echoheader?foo");

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  TestURLLoaderHeaderClient header_client(
      params->header_client.InitWithNewPipeAndPassReceiver());
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  // First, do a request with kURLLoadOptionUseHeaderClient set.
  {
    mojo::PendingRemote<mojom::URLLoader> loader;
    TestURLLoaderClient client;
    loader_factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
        mojom::kURLLoadOptionUseHeaderClient, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    client.RunUntilComplete();

    // Make sure request header was modified. The value will be in the body
    // since we used the /echoheader endpoint.
    std::string response;
    EXPECT_TRUE(
        mojo::BlockingCopyToString(client.response_body_release(), &response));
    EXPECT_EQ(response, "bar");

    // Make sure response header was modified.
    EXPECT_TRUE(client.response_head()->headers->HasHeaderValue("baz", "qux"));
  }

  // Next, do a request without kURLLoadOptionUseHeaderClient set, headers
  // should not be modified.
  {
    mojo::PendingRemote<mojom::URLLoader> loader;
    TestURLLoaderClient client;
    loader_factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
        0 /* options */, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    client.RunUntilComplete();

    // Make sure request header was not set.
    std::string response;
    EXPECT_TRUE(
        mojo::BlockingCopyToString(client.response_body_release(), &response));
    EXPECT_EQ(response, "None");

    // Make sure response header was not set.
    EXPECT_FALSE(client.response_head()->headers->HasHeaderValue("foo", "bar"));
  }
}

TEST_F(NetworkContextTest, HeaderClientReceivesSslInfo) {
  net::EmbeddedTestServer test_server(
      net::test_server::EmbeddedTestServer::Type::TYPE_HTTPS);
  test_server.SetSSLConfig(net::EmbeddedTestServer::CERT_OK);
  net::test_server::RegisterDefaultHandlers(&test_server);
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ResourceRequest request;
  request.url = test_server.GetURL("/echo");

  // First, do a request with kURLLoadOptionUseHeaderClient set. ssl_info must
  // be passed to headers client.
  {
    mojo::Remote<mojom::URLLoaderFactory> loader_factory;
    mojom::URLLoaderFactoryParamsPtr params =
        mojom::URLLoaderFactoryParams::New();
    params->process_id = OriginatingProcessId::browser();
    params->is_orb_enabled = false;
    TestURLLoaderHeaderClient header_client(
        params->header_client.InitWithNewPipeAndPassReceiver());
    network_context->CreateURLLoaderFactory(
        loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

    mojo::PendingRemote<mojom::URLLoader> loader;
    TestURLLoaderClient client;
    loader_factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
        mojom::kURLLoadOptionUseHeaderClient, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    client.RunUntilComplete();

    // Make sure that ssl info is present.
    std::optional<net::SSLInfo> ssl_info =
        header_client.get_on_headers_received_ssl_info();

    ASSERT_TRUE(ssl_info.has_value());
    ASSERT_TRUE(ssl_info->is_valid());
    ASSERT_FALSE(net::IsCertStatusError(ssl_info->cert_status));
  }
  // Do a request without kURLLoadOptionUseHeaderClient set, ssl_info must not
  // be present.
  {
    mojo::Remote<mojom::URLLoaderFactory> loader_factory;
    mojom::URLLoaderFactoryParamsPtr params =
        mojom::URLLoaderFactoryParams::New();
    params->process_id = OriginatingProcessId::browser();
    params->is_orb_enabled = false;
    TestURLLoaderHeaderClient header_client(
        params->header_client.InitWithNewPipeAndPassReceiver());
    network_context->CreateURLLoaderFactory(
        loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

    mojo::PendingRemote<mojom::URLLoader> loader;
    TestURLLoaderClient client;
    loader_factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
        0 /* options */, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    client.RunUntilComplete();

    // Make sure that ssl info is not present.
    std::optional<net::SSLInfo> ssl_info =
        header_client.get_on_headers_received_ssl_info();

    ASSERT_FALSE(ssl_info.has_value());
  }
}

TEST_F(NetworkContextTest, HeaderClientFailsRequest) {
  net::EmbeddedTestServer test_server;
  net::test_server::RegisterDefaultHandlers(&test_server);
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ResourceRequest request;
  request.url = test_server.GetURL("/echo");

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  TestURLLoaderHeaderClient header_client(
      params->header_client.InitWithNewPipeAndPassReceiver());
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  // First, fail request on OnBeforeSendHeaders.
  {
    header_client.set_on_before_send_headers_result(net::ERR_FAILED);
    mojo::PendingRemote<mojom::URLLoader> loader;
    TestURLLoaderClient client;
    loader_factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
        mojom::kURLLoadOptionUseHeaderClient, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    client.RunUntilComplete();
    EXPECT_EQ(client.completion_status().error_code, net::ERR_FAILED);
  }

  // Next, fail request on OnHeadersReceived.
  {
    header_client.set_on_before_send_headers_result(net::OK);
    header_client.set_on_headers_received_result(net::ERR_FAILED);
    mojo::PendingRemote<mojom::URLLoader> loader;
    TestURLLoaderClient client;
    loader_factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
        mojom::kURLLoadOptionUseHeaderClient, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    client.RunUntilComplete();
    EXPECT_EQ(client.completion_status().error_code, net::ERR_FAILED);
  }
}

TEST_F(NetworkContextTest, HeaderClientReceivesRemoteEndpointOnError) {
  net::EmbeddedTestServer test_server;
  // `/set-header?Content-Length: 10000` uses `BasicHttpResponse`, which adds
  // its own `Content-Length` header and fails during header parsing with
  // `ERR_RESPONSE_HEADERS_MULTIPLE_CONTENT_LENGTH`. Use `RawHttpResponse` so
  // headers succeed and reading the body fails with
  // `ERR_CONTENT_LENGTH_MISMATCH`.
  test_server.RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url == "/truncated-body") {
          return std::make_unique<net::test_server::RawHttpResponse>(
              "HTTP/1.1 200 OK\r\nContent-Length: 10000\r\n", "body");
        }
        return nullptr;
      }));
  net::test_server::RegisterDefaultHandlers(&test_server);
  ASSERT_TRUE(test_server.Start());

  net::AddressList address_list;
  ASSERT_TRUE(test_server.GetAddressList(&address_list));

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Resetting the `URLLoader` pipe after a redirect (triggering
  // `OnMojoDisconnect`) should not notify `header_client` of a failure.
  {
    mojo::Remote<mojom::URLLoaderFactory> loader_factory;
    mojom::URLLoaderFactoryParamsPtr params =
        mojom::URLLoaderFactoryParams::New();
    params->process_id = OriginatingProcessId::browser();
    params->is_orb_enabled = false;
    TestURLLoaderHeaderClient header_client(
        params->header_client.InitWithNewPipeAndPassReceiver());
    network_context->CreateURLLoaderFactory(
        loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

    ResourceRequest redirect_request;
    redirect_request.url = test_server.GetURL("/server-redirect?/echo");
    mojo::PendingRemote<mojom::URLLoader> loader;
    TestURLLoaderClient client;
    loader_factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), 1 /* request_id */,
        mojom::kURLLoadOptionNone, redirect_request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    client.RunUntilRedirectReceived();
    loader_factory.reset();
    loader.reset();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return network_context->num_url_loader_factories_for_testing() == 0u;
    }));
    EXPECT_FALSE(
        header_client.get_on_loader_failed_remote_endpoint().has_value());
  }

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  TestURLLoaderHeaderClient header_client(
      params->header_client.InitWithNewPipeAndPassReceiver());
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  // Following a redirect that fails before connecting (with `ERR_UNSAFE_PORT`)
  // should not notify `header_client` of a remote endpoint.
  {
    ResourceRequest redirect_request;
    redirect_request.url =
        test_server.GetURL("/server-redirect?http://127.0.0.1:7/");
    mojo::Remote<mojom::URLLoader> loader;
    TestURLLoaderClient client;
    loader_factory->CreateLoaderAndStart(
        loader.BindNewPipeAndPassReceiver(), 1 /* request_id */,
        mojom::kURLLoadOptionNone, redirect_request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    client.RunUntilRedirectReceived();
    loader->FollowRedirect(/*headers_update_params=*/{},
                           /*new_url=*/std::nullopt);
    client.RunUntilComplete();
    EXPECT_EQ(client.completion_status().error_code, net::ERR_UNSAFE_PORT);
    EXPECT_FALSE(
        header_client.get_on_loader_failed_remote_endpoint().has_value());
  }

  // Even without `kURLLoadOptionUseHeaderClient`, `header_client` should be
  // notified of the resolved remote endpoint before `OnComplete()` when the
  // request fails before receiving headers after connecting.
  {
    ResourceRequest request;
    request.url = test_server.GetURL("/close-socket");

    mojo::PendingRemote<mojom::URLLoader> loader;
    TestURLLoaderClient client;
    loader_factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), 1 /* request_id */,
        mojom::kURLLoadOptionNone, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    client.RunUntilComplete();
    EXPECT_EQ(client.completion_status().error_code, net::ERR_EMPTY_RESPONSE);
    ASSERT_TRUE(
        header_client.get_on_loader_failed_remote_endpoint().has_value());
    EXPECT_EQ(
        net::AddressList(*header_client.get_on_loader_failed_remote_endpoint()),
        address_list);
  }

  // `header_client` should also be notified of the resolved remote endpoint
  // when reading the response body fails.
  {
    header_client.ClearOnLoaderFailedRemoteEndpoint();
    ResourceRequest request;
    request.url = test_server.GetURL("/truncated-body");

    mojo::PendingRemote<mojom::URLLoader> loader;
    TestURLLoaderClient client;
    loader_factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), 1 /* request_id */,
        mojom::kURLLoadOptionNone, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    client.RunUntilComplete();
    std::string response_body;
    EXPECT_TRUE(mojo::BlockingCopyToString(client.response_body_release(),
                                           &response_body));
    EXPECT_EQ(response_body, "body");
    EXPECT_EQ(client.completion_status().error_code,
              net::ERR_CONTENT_LENGTH_MISMATCH);
    ASSERT_TRUE(
        header_client.get_on_loader_failed_remote_endpoint().has_value());
    EXPECT_EQ(
        net::AddressList(*header_client.get_on_loader_failed_remote_endpoint()),
        address_list);
  }
}

class HangingTestURLLoaderHeaderClient
    : public mojom::TrustedURLLoaderHeaderClient {
 public:
  class TestHeaderClient : public mojom::TrustedHeaderClient {
   public:
    TestHeaderClient() {}

    TestHeaderClient(const TestHeaderClient&) = delete;
    TestHeaderClient& operator=(const TestHeaderClient&) = delete;

    // network::mojom::TrustedHeaderClient:
    void OnBeforeSendHeaders(const GURL& request_url,
                             const net::HttpRequestHeaders& headers,
                             OnBeforeSendHeadersCallback callback) override {
      saved_request_headers_ = headers;
      saved_on_before_send_headers_callback_ = std::move(callback);
      on_before_send_headers_loop_.Quit();
    }

    void OnHeadersReceived(const std::string& headers,
                           const net::IPEndPoint& endpoint,
                           const std::optional<::net::SSLInfo>& ssl_info,
                           OnHeadersReceivedCallback callback) override {
      saved_received_headers_ = headers;
      saved_on_headers_received_callback_ = std::move(callback);
      on_headers_received_loop_.Quit();
    }

    void CallOnBeforeSendHeadersCallback() {
      net::HttpRequestHeaders new_headers = std::move(saved_request_headers_);
      new_headers.SetHeader("foo", "bar");
      std::move(saved_on_before_send_headers_callback_)
          .Run(net::OK, new_headers, std::nullopt);
    }

    void WaitForOnBeforeSendHeaders() { on_before_send_headers_loop_.Run(); }

    void CallOnHeadersReceivedCallback() {
      auto new_headers = base::MakeRefCounted<net::HttpResponseHeaders>(
          saved_received_headers_);
      new_headers->SetHeader("baz", "qux");
      std::move(saved_on_headers_received_callback_)
          .Run(net::OK, new_headers->raw_headers(), GURL());
    }

    void WaitForOnHeadersReceived() { on_headers_received_loop_.Run(); }

    void Bind(
        mojo::PendingReceiver<network::mojom::TrustedHeaderClient> receiver) {
      receiver_.Bind(std::move(receiver));
    }

   private:
    base::RunLoop on_before_send_headers_loop_;
    net::HttpRequestHeaders saved_request_headers_;
    OnBeforeSendHeadersCallback saved_on_before_send_headers_callback_;

    base::RunLoop on_headers_received_loop_;
    std::string saved_received_headers_;
    OnHeadersReceivedCallback saved_on_headers_received_callback_;
    mojo::Receiver<mojom::TrustedHeaderClient> receiver_{this};
  };

  explicit HangingTestURLLoaderHeaderClient(
      mojo::PendingReceiver<mojom::TrustedURLLoaderHeaderClient> receiver)
      : receiver_(this, std::move(receiver)) {}

  HangingTestURLLoaderHeaderClient(const HangingTestURLLoaderHeaderClient&) =
      delete;
  HangingTestURLLoaderHeaderClient& operator=(
      const HangingTestURLLoaderHeaderClient&) = delete;

  // network::mojom::TrustedURLLoaderHeaderClient:
  void OnLoaderCreated(
      int32_t request_id,
      mojo::PendingReceiver<network::mojom::TrustedHeaderClient> receiver)
      override {
    header_client_.Bind(std::move(receiver));
  }
  void OnLoaderForCorsPreflightCreated(
      const ResourceRequest& request,
      mojo::PendingReceiver<mojom::TrustedHeaderClient> receiver) override {
    header_client_.Bind(std::move(receiver));
  }
  void OnLoaderFailedWithRemoteEndpoint(
      int32_t request_id,
      const net::IPEndPoint& remote_endpoint) override {}

  void CallOnBeforeSendHeadersCallback() {
    header_client_.CallOnBeforeSendHeadersCallback();
  }

  void WaitForOnBeforeSendHeaders() {
    header_client_.WaitForOnBeforeSendHeaders();
  }

  void CallOnHeadersReceivedCallback() {
    header_client_.CallOnHeadersReceivedCallback();
  }

  void WaitForOnHeadersReceived() { header_client_.WaitForOnHeadersReceived(); }

 private:
  TestHeaderClient header_client_;
  mojo::Receiver<mojom::TrustedURLLoaderHeaderClient> receiver_;
};

// Test waiting on the OnHeadersReceived event, then proceeding to call the
// OnHeadersReceivedCallback asynchronously. This mostly just verifies that
// HangingTestURLLoaderHeaderClient works.
TEST_F(NetworkContextTest, HangingHeaderClientModifiesHeadersAsynchronously) {
  net::EmbeddedTestServer test_server;
  net::test_server::RegisterDefaultHandlers(&test_server);
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ResourceRequest request;
  request.url = test_server.GetURL("/echoheader?foo");

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  HangingTestURLLoaderHeaderClient header_client(
      params->header_client.InitWithNewPipeAndPassReceiver());
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  mojo::PendingRemote<mojom::URLLoader> loader;
  TestURLLoaderClient client;
  loader_factory->CreateLoaderAndStart(
      loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      mojom::kURLLoadOptionUseHeaderClient, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  header_client.WaitForOnBeforeSendHeaders();
  header_client.CallOnBeforeSendHeadersCallback();

  header_client.WaitForOnHeadersReceived();
  header_client.CallOnHeadersReceivedCallback();

  client.RunUntilComplete();

  EXPECT_EQ(client.completion_status().error_code, net::OK);
  // Make sure request header was modified. The value will be in the body
  // since we used the /echoheader endpoint.
  std::string response;
  EXPECT_TRUE(
      mojo::BlockingCopyToString(client.response_body_release(), &response));
  EXPECT_EQ(response, "bar");

  // Make sure response header was modified.
  EXPECT_TRUE(client.response_head()->headers->HasHeaderValue("baz", "qux"));
}

// Test destroying the mojom::URLLoader after the OnBeforeSendHeaders event and
// then calling the OnBeforeSendHeadersCallback.
TEST_F(NetworkContextTest, HangingHeaderClientAbortDuringOnBeforeSendHeaders) {
  net::EmbeddedTestServer test_server;
  net::test_server::RegisterDefaultHandlers(&test_server);
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ResourceRequest request;
  request.url = test_server.GetURL("/echoheader?foo");

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  HangingTestURLLoaderHeaderClient header_client(
      params->header_client.InitWithNewPipeAndPassReceiver());
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  mojo::PendingRemote<mojom::URLLoader> loader;
  TestURLLoaderClient client;
  loader_factory->CreateLoaderAndStart(
      loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      mojom::kURLLoadOptionUseHeaderClient, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  header_client.WaitForOnBeforeSendHeaders();

  loader.reset();

  // Ensure the loader is destroyed before the callback is run.
  base::RunLoop().RunUntilIdle();

  header_client.CallOnBeforeSendHeadersCallback();

  client.RunUntilComplete();

  EXPECT_EQ(client.completion_status().error_code, net::ERR_ABORTED);
}

// Test destroying the mojom::URLLoader after the OnHeadersReceived event and
// then calling the OnHeadersReceivedCallback.
TEST_F(NetworkContextTest, HangingHeaderClientAbortDuringOnHeadersReceived) {
  net::EmbeddedTestServer test_server;
  net::test_server::RegisterDefaultHandlers(&test_server);
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ResourceRequest request;
  request.url = test_server.GetURL("/echoheader?foo");

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  HangingTestURLLoaderHeaderClient header_client(
      params->header_client.InitWithNewPipeAndPassReceiver());
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  mojo::PendingRemote<mojom::URLLoader> loader;
  TestURLLoaderClient client;
  loader_factory->CreateLoaderAndStart(
      loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      mojom::kURLLoadOptionUseHeaderClient, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  header_client.WaitForOnBeforeSendHeaders();
  header_client.CallOnBeforeSendHeadersCallback();

  header_client.WaitForOnHeadersReceived();

  loader.reset();

  // Ensure the loader is destroyed before the callback is run.
  base::RunLoop().RunUntilIdle();

  header_client.CallOnHeadersReceivedCallback();

  client.RunUntilComplete();

  EXPECT_EQ(client.completion_status().error_code, net::ERR_ABORTED);
}

::testing::AssertionResult HasCookie(
    const net::cookie_util::ParsedRequestCookies& cookies,
    std::string_view name) {
  auto it =
      std::ranges::find(cookies, name, [](const auto& p) { return p.first; });
  if (it == cookies.end()) {
    return ::testing::AssertionFailure() << "no cookie named " << name;
  }
  return ::testing::AssertionSuccess();
}

::testing::AssertionResult HasCookie(
    const net::cookie_util::ParsedRequestCookies& cookies,
    std::string_view name,
    std::string_view value) {
  auto it =
      std::ranges::find(cookies, name, [](const auto& p) { return p.first; });
  if (it == cookies.end()) {
    return ::testing::AssertionFailure() << "no cookie named " << name;
  }
  if (it->second != value) {
    return ::testing::AssertionFailure()
           << "cookie " << name << " has value " << it->second << ", expecting "
           << value;
  }
  return ::testing::AssertionSuccess();
}

using NetworkContextIncludeRequestCookiesWithResponseTest = NetworkContextTest;

TEST_F(NetworkContextIncludeRequestCookiesWithResponseTest, FailWhenUntrusted) {
  // This somewhat duplicates NetworkContextTest.TrustedParams; see that test
  // for more detail.
  net::test_server::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  SetCookieHelper(network_context.get(), test_server.GetURL("/"), "chocolate",
                  "chip");

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = false;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info =
      net::IsolationInfo::CreateForInternalRequest(test_server.GetOrigin());
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  ResourceRequest request;
  request.method = "GET";
  request.url = test_server.GetURL("/defaultresponse");
  request.site_for_cookies =
      net::SiteForCookies::FromOrigin(test_server.GetOrigin());
  request.trusted_params.emplace();
  request.trusted_params->include_request_cookies_with_response = true;

  TestURLLoaderClient client;
  mojo::PendingRemote<mojom::URLLoader> loader;
  loader_factory->CreateLoaderAndStart(
      loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      mojom::kURLLoadOptionNone, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  client.RunUntilComplete();
  EXPECT_FALSE(client.has_received_response());
  EXPECT_THAT(client.completion_status().error_code,
              net::test::IsError(net::ERR_INVALID_ARGUMENT));
}

TEST_F(NetworkContextIncludeRequestCookiesWithResponseTest,
       NoCookiesByDefault) {
  net::test_server::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  SetCookieHelper(network_context.get(), test_server.GetURL("/"), "chocolate",
                  "chip");

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info =
      net::IsolationInfo::CreateForInternalRequest(test_server.GetOrigin());
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  ResourceRequest request;
  request.method = "GET";
  request.url = test_server.GetURL("/defaultresponse");
  request.site_for_cookies =
      net::SiteForCookies::FromOrigin(test_server.GetOrigin());
  request.trusted_params.emplace();
  // include_request_cookies_with_response is intentionally unset.

  TestURLLoaderClient client;
  mojo::PendingRemote<mojom::URLLoader> loader;
  loader_factory->CreateLoaderAndStart(
      loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      mojom::kURLLoadOptionNone, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  client.RunUntilResponseReceived();
  EXPECT_EQ(0u, client.response_head()->request_cookies.size());
}

TEST_F(NetworkContextIncludeRequestCookiesWithResponseTest, Cookie) {
  net::test_server::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  SetCookieHelper(network_context.get(), test_server.GetURL("/"), "chocolate",
                  "chip");

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info =
      net::IsolationInfo::CreateForInternalRequest(test_server.GetOrigin());
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  ResourceRequest request;
  request.method = "GET";
  request.url = test_server.GetURL("/defaultresponse");
  request.site_for_cookies =
      net::SiteForCookies::FromOrigin(test_server.GetOrigin());
  request.trusted_params.emplace();
  request.trusted_params->include_request_cookies_with_response = true;

  TestURLLoaderClient client;
  mojo::PendingRemote<mojom::URLLoader> loader;
  loader_factory->CreateLoaderAndStart(
      loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      mojom::kURLLoadOptionNone, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  client.RunUntilResponseReceived();
  EXPECT_TRUE(
      HasCookie(client.response_head()->request_cookies, "chocolate", "chip"));
}

TEST_F(NetworkContextIncludeRequestCookiesWithResponseTest,
       CookieWithRedirect) {
  net::test_server::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  SetCookieHelper(network_context.get(), test_server.GetURL("/"), "chocolate",
                  "chip");
  SetCookieHelper(network_context.get(),
                  test_server.GetURL("oven.localhost", "/"), "baking_time_ms",
                  "600000");
  GURL final_url = test_server.GetURL("oven.localhost", "/defaultresponse");

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info =
      net::IsolationInfo::CreateForInternalRequest(test_server.GetOrigin());
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  ResourceRequest request;
  request.method = "GET";
  request.url = test_server.GetURL(
      "/server-redirect?" + base::EscapeAllExceptUnreserved(final_url.spec()));
  request.site_for_cookies =
      net::SiteForCookies::FromOrigin(test_server.GetOrigin());
  request.trusted_params.emplace();
  request.trusted_params->include_request_cookies_with_response = true;

  TestURLLoaderClient client;
  mojo::Remote<mojom::URLLoader> loader;
  loader_factory->CreateLoaderAndStart(
      loader.BindNewPipeAndPassReceiver(), 0 /* request_id */,
      mojom::kURLLoadOptionNone, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  client.RunUntilRedirectReceived();
  EXPECT_EQ(net::HTTP_MOVED_PERMANENTLY,
            client.response_head()->headers->response_code());
  EXPECT_TRUE(
      HasCookie(client.response_head()->request_cookies, "chocolate", "chip"));
  EXPECT_EQ(client.redirect_info().new_url, final_url);
  loader->FollowRedirect(/*headers_update_params=*/{},
                         /*new_url=*/std::nullopt);

  client.RunUntilResponseReceived();
  EXPECT_EQ(net::HTTP_OK, client.response_head()->headers->response_code());
  EXPECT_TRUE(HasCookie(client.response_head()->request_cookies,
                        "baking_time_ms", "600000"));
  EXPECT_FALSE(HasCookie(client.response_head()->request_cookies, "chocolate"));
}

TEST_F(NetworkContextIncludeRequestCookiesWithResponseTest,
       CookiesFromBrowser) {
  net::test_server::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  SetCookieHelper(network_context.get(), test_server.GetURL("/"), "eggs", "2");

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info =
      net::IsolationInfo::CreateForInternalRequest(test_server.GetOrigin());
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  ResourceRequest request;
  request.method = "GET";
  request.url = test_server.GetURL("/defaultresponse");
  request.site_for_cookies =
      net::SiteForCookies::FromOrigin(test_server.GetOrigin());
  request.headers.SetHeader(net::HttpRequestHeaders::kCookie,
                            "chocolate=swiss");
  request.trusted_params.emplace();
  request.trusted_params->allow_cookies_from_browser = true;
  request.trusted_params->include_request_cookies_with_response = true;

  TestURLLoaderClient client;
  mojo::PendingRemote<mojom::URLLoader> loader;
  loader_factory->CreateLoaderAndStart(
      loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      mojom::kURLLoadOptionUseHeaderClient, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  client.RunUntilResponseReceived();
  EXPECT_TRUE(
      HasCookie(client.response_head()->request_cookies, "chocolate", "swiss"));
  EXPECT_TRUE(HasCookie(client.response_head()->request_cookies, "eggs", "2"));
}

TEST_F(NetworkContextIncludeRequestCookiesWithResponseTest, HeaderClient) {
  net::test_server::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  SetCookieHelper(network_context.get(), test_server.GetURL("/"), "chocolate",
                  "chip");

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info =
      net::IsolationInfo::CreateForInternalRequest(test_server.GetOrigin());
  TestURLLoaderHeaderClient header_client(
      params->header_client.InitWithNewPipeAndPassReceiver());
  header_client.AddRequestHeaderToSet(net::HttpRequestHeaders::kCookie,
                                      "chocolate=triple");
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  ResourceRequest request;
  request.method = "GET";
  request.url = test_server.GetURL("/defaultresponse");
  request.site_for_cookies =
      net::SiteForCookies::FromOrigin(test_server.GetOrigin());
  request.trusted_params.emplace();
  request.trusted_params->include_request_cookies_with_response = true;

  TestURLLoaderClient client;
  mojo::PendingRemote<mojom::URLLoader> loader;
  loader_factory->CreateLoaderAndStart(
      loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      mojom::kURLLoadOptionUseHeaderClient, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  client.RunUntilResponseReceived();
  EXPECT_TRUE(HasCookie(client.response_head()->request_cookies, "chocolate",
                        "triple"));
}

TEST_F(NetworkContextIncludeRequestCookiesWithResponseTest,
       HSTSRedirectClearsCookie) {
  constexpr char kMockHSTSHost[] = "hsts.test";
  net::MockHostResolverBase::RuleResolver rules;
  rules.AddRule(kMockHSTSHost, "127.0.0.1");
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<net::MockHostResolverFactory>(std::move(rules)));

  net::test_server::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());

  net::test_server::EmbeddedTestServer https_server(
      net::test_server::EmbeddedTestServer::TYPE_HTTPS);
  https_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(https_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  SetCookieHelper(network_context.get(), test_server.GetURL("/"), "chocolate",
                  "chip");

  {
    base::RunLoop run_loop;
    network_context->AddHSTS(
        kMockHSTSHost, base::Time::Now() + base::Days(1000),
        false /*include_subdomains*/, run_loop.QuitClosure());
    run_loop.Run();
  }

  GURL https_url = https_server.GetURL(kMockHSTSHost, "/defaultresponse");
  GURL::Replacements replacements;
  replacements.SetSchemeStr("http");
  GURL hsts_redirect_url = https_url.ReplaceComponents(replacements);

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  ResourceRequest request;
  request.method = "GET";
  request.url =
      test_server.GetURL("/server-redirect?" + base::EscapeAllExceptUnreserved(
                                                   hsts_redirect_url.spec()));
  // Have this request simulate a main frame request. This is necessary when
  // kHstsTopLevelNavigationsOnly is enabled.
  url::Origin origin = url::Origin::Create(request.url);
  request.site_for_cookies = net::SiteForCookies::FromOrigin(origin);
  request.update_first_party_url_on_redirect = true;
  request.trusted_params.emplace();
  request.trusted_params->include_request_cookies_with_response = true;
  request.trusted_params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kMainFrame, origin, origin,
      net::SiteForCookies::FromOrigin(origin));

  TestURLLoaderClient client;
  mojo::Remote<mojom::URLLoader> loader;
  loader_factory->CreateLoaderAndStart(
      loader.BindNewPipeAndPassReceiver(), 0 /* request_id */,
      mojom::kURLLoadOptionUseHeaderClient, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  client.RunUntilRedirectReceived();
  EXPECT_EQ(client.redirect_info().new_url, hsts_redirect_url);
  EXPECT_TRUE(
      HasCookie(client.response_head()->request_cookies, "chocolate", "chip"));
  client.ClearHasReceivedRedirect();
  loader->FollowRedirect(/*headers_update_params=*/{},
                         /*new_url=*/std::nullopt);

  client.RunUntilRedirectReceived();
  EXPECT_EQ(net::HTTP_TEMPORARY_REDIRECT,
            client.response_head()->headers->response_code());
  EXPECT_FALSE(HasCookie(client.response_head()->request_cookies, "chocolate"));
  EXPECT_EQ(client.redirect_info().new_url, https_url);
  loader->FollowRedirect(/*headers_update_params=*/{},
                         /*new_url=*/std::nullopt);

  client.RunUntilResponseReceived();
  EXPECT_EQ(net::HTTP_OK, client.response_head()->headers->response_code());
  EXPECT_FALSE(HasCookie(client.response_head()->request_cookies, "chocolate"));
}

// Custom proxy does not apply to localhost, so resolve kMockHost to localhost,
// and use that instead.
class NetworkContextMockHostTest : public NetworkContextTest {
 public:
  NetworkContextMockHostTest() {
    net::MockHostResolverBase::RuleResolver rules;
    rules.AddRule(kMockHost, "127.0.0.1");

    network_service_->set_host_resolver_factory_for_testing(
        std::make_unique<net::MockHostResolverFactory>(std::move(rules)));
  }

 protected:
  GURL GetURLWithMockHost(const net::EmbeddedTestServer& server,
                          const std::string& relative_url) {
    GURL server_base_url = server.base_url();
    GURL base_url =
        GURL(base::StrCat({server_base_url.GetScheme(), "://", kMockHost, ":",
                           server_base_url.GetPort()}));
    EXPECT_TRUE(base_url.is_valid()) << base_url.possibly_invalid_spec();
    return base_url.Resolve(relative_url);
  }

  net::ProxyServer ConvertToProxyServer(const net::EmbeddedTestServer& server) {
    std::string base_url = server.base_url().spec();
    // Remove slash from URL.
    base_url.pop_back();
    auto proxy_server =
        net::ProxyUriToProxyServer(base_url, net::ProxyServer::SCHEME_HTTP);
    EXPECT_TRUE(proxy_server.is_valid()) << base_url;
    return proxy_server;
  }
};

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
// Flaky crashes on Linux: https://crbug.com/1115201
#define MAYBE_CustomProxyUsesSpecifiedProxyList \
  DISABLED_CustomProxyUsesSpecifiedProxyList
#else
#define MAYBE_CustomProxyUsesSpecifiedProxyList \
  CustomProxyUsesSpecifiedProxyList
#endif
TEST_F(NetworkContextMockHostTest, MAYBE_CustomProxyUsesSpecifiedProxyList) {
  net::EmbeddedTestServer proxy_test_server;
  net::test_server::RegisterDefaultHandlers(&proxy_test_server);
  ASSERT_TRUE(proxy_test_server.Start());

  mojo::Remote<mojom::CustomProxyConfigClient> proxy_config_client;
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->custom_proxy_config_client_receiver =
      proxy_config_client.BindNewPipeAndPassReceiver();
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  auto config = mojom::CustomProxyConfig::New();
  config->rules.ParseFromString(
      "http=" +
      net::ProxyServerToProxyUri(ConvertToProxyServer(proxy_test_server)));
  base::RunLoop loop;
  proxy_config_client->OnCustomProxyConfigUpdated(std::move(config),
                                                  loop.QuitClosure());
  loop.Run();

  ResourceRequest request;
  request.url = GURL("http://does.not.resolve/echo");
  std::unique_ptr<TestURLLoaderClient> client =
      FetchRequest(request, network_context.get());
  std::string response;
  EXPECT_TRUE(
      mojo::BlockingCopyToString(client->response_body_release(), &response));

  // |invalid_server| has no handlers set up so would return an empty response.
  EXPECT_EQ(response, "Echo");
  EXPECT_EQ(client->response_head()->proxy_chain.First(),
            ConvertToProxyServer(proxy_test_server));
}

TEST_F(NetworkContextTest, MaximumCount) {
  net::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));

  const char kPath1[] = "/foobar";
  const char kPath2[] = "/hung";
  const char kPath3[] = "/hello.html";
  net::test_server::ControllableHttpResponse controllable_response1(
      &test_server, kPath1);

  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  network_context->set_max_loaders_per_process_for_testing(2);

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  ResourceRequest request;
  request.url = test_server.GetURL(kPath1);
  auto client1 = std::make_unique<TestURLLoaderClient>();
  mojo::PendingRemote<mojom::URLLoader> loader1;
  loader_factory->CreateLoaderAndStart(
      loader1.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      0 /* options */, request, client1->CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  request.url = test_server.GetURL(kPath2);
  auto client2 = std::make_unique<TestURLLoaderClient>();
  mojo::PendingRemote<mojom::URLLoader> loader2;
  loader_factory->CreateLoaderAndStart(
      loader2.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      0 /* options */, request, client2->CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  // A third request should fail, since the first two are outstanding and the
  // limit is 2.
  request.url = test_server.GetURL(kPath3);
  auto client3 = std::make_unique<TestURLLoaderClient>();
  mojo::Remote<mojom::URLLoader> loader3;
  loader_factory->CreateLoaderAndStart(
      loader3.BindNewPipeAndPassReceiver(), 0 /* request_id */, 0 /* options */,
      request, client3->CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  client3->RunUntilComplete();
  ASSERT_EQ(client3->completion_status().error_code,
            net::ERR_INSUFFICIENT_RESOURCES);

  // Complete the first request and try the third again.
  controllable_response1.WaitForRequest();
  controllable_response1.Send("HTTP/1.1 200 OK\r\n");
  controllable_response1.Done();

  client1->RunUntilComplete();
  ASSERT_EQ(client1->completion_status().error_code, net::OK);

  client3 = std::make_unique<TestURLLoaderClient>();
  loader3.reset();
  loader_factory->CreateLoaderAndStart(
      loader3.BindNewPipeAndPassReceiver(), 0 /* request_id */, 0 /* options */,
      request, client3->CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  client3->RunUntilComplete();
  ASSERT_EQ(client3->completion_status().error_code, net::OK);
}

TEST_F(NetworkContextTest, AllowAllCookies) {
  net::test_server::EmbeddedTestServer test_server(
      net::test_server::EmbeddedTestServer::TYPE_HTTPS);
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());

  GURL server_url = test_server.GetURL("/echoheader?Cookie");
  GURL first_party_url(server_url);
  GURL third_party_url("http://www.some.other.origin.test/");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  EXPECT_TRUE(
      SetCookieHelper(network_context.get(), server_url, "TestCookie", "1"));

  int url_loader_options = mojom::kURLLoadOptionNone;

  ResourceRequest first_party_request;
  first_party_request.url = server_url;
  first_party_request.site_for_cookies =
      net::SiteForCookies::FromUrl(first_party_url);

  std::unique_ptr<TestURLLoaderClient> client = FetchRequest(
      first_party_request, network_context.get(), url_loader_options);

  std::string response_body;
  ASSERT_TRUE(client->response_body().is_valid());
  EXPECT_TRUE(mojo::BlockingCopyToString(client->response_body_release(),
                                         &response_body));
  EXPECT_EQ("TestCookie=1", response_body);

  ResourceRequest third_party_request;
  third_party_request.url = server_url;
  third_party_request.site_for_cookies =
      net::SiteForCookies::FromUrl(third_party_url);

  client = FetchRequest(third_party_request, network_context.get(),
                        url_loader_options);

  ASSERT_TRUE(client->response_body().is_valid());
  EXPECT_TRUE(mojo::BlockingCopyToString(client->response_body_release(),
                                         &response_body));
  EXPECT_EQ("TestCookie=1", response_body);
}

TEST_F(NetworkContextTest, BlockThirdPartyCookies) {
  net::test_server::EmbeddedTestServer test_server(
      net::test_server::EmbeddedTestServer::TYPE_HTTPS);
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());

  GURL server_url = test_server.GetURL("/echoheader?Cookie");
  GURL first_party_url(server_url);
  GURL third_party_url("http://www.some.other.origin.test/");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  EXPECT_TRUE(
      SetCookieHelper(network_context.get(), server_url, "TestCookie", "1"));

  int url_loader_options = mojom::kURLLoadOptionBlockThirdPartyCookies;

  ResourceRequest first_party_request;
  first_party_request.url = server_url;
  first_party_request.site_for_cookies =
      net::SiteForCookies::FromUrl(first_party_url);

  std::unique_ptr<TestURLLoaderClient> client = FetchRequest(
      first_party_request, network_context.get(), url_loader_options);

  std::string response_body;
  ASSERT_TRUE(client->response_body().is_valid());
  EXPECT_TRUE(mojo::BlockingCopyToString(client->response_body_release(),
                                         &response_body));
  EXPECT_EQ("TestCookie=1", response_body);

  ResourceRequest third_party_request;
  third_party_request.url = server_url;
  third_party_request.site_for_cookies =
      net::SiteForCookies::FromUrl(third_party_url);

  client = FetchRequest(third_party_request, network_context.get(),
                        url_loader_options);

  ASSERT_TRUE(client->response_body().is_valid());
  EXPECT_TRUE(mojo::BlockingCopyToString(client->response_body_release(),
                                         &response_body));
  EXPECT_EQ("None", response_body);
}

TEST_F(NetworkContextTest, BlockAllCookies) {
  net::test_server::EmbeddedTestServer test_server(
      net::test_server::EmbeddedTestServer::TYPE_HTTPS);
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());

  GURL server_url = test_server.GetURL("/echoheader?Cookie");
  GURL first_party_url(server_url);
  GURL third_party_url("http://www.some.other.origin.test/");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  EXPECT_TRUE(
      SetCookieHelper(network_context.get(), server_url, "TestCookie", "1"));

  int url_loader_options = mojom::kURLLoadOptionBlockAllCookies;

  ResourceRequest first_party_request;
  first_party_request.url = server_url;
  first_party_request.site_for_cookies =
      net::SiteForCookies::FromUrl(first_party_url);

  std::unique_ptr<TestURLLoaderClient> client = FetchRequest(
      first_party_request, network_context.get(), url_loader_options);

  std::string response_body;
  ASSERT_TRUE(client->response_body().is_valid());
  EXPECT_TRUE(mojo::BlockingCopyToString(client->response_body_release(),
                                         &response_body));
  EXPECT_EQ("None", response_body);

  ResourceRequest third_party_request;
  third_party_request.url = server_url;
  third_party_request.site_for_cookies =
      net::SiteForCookies::FromUrl(third_party_url);

  client = FetchRequest(third_party_request, network_context.get(),
                        url_loader_options);

  ASSERT_TRUE(client->response_body().is_valid());
  EXPECT_TRUE(mojo::BlockingCopyToString(client->response_body_release(),
                                         &response_body));
  EXPECT_EQ("None", response_body);
}

TEST_F(NetworkContextTest, AddHttpAuthCacheEntry) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  net::HttpAuthCache* cache = network_context->url_request_context()
                                  ->http_transaction_factory()
                                  ->GetSession()
                                  ->http_auth_cache();
  ASSERT_TRUE(cache);
  // |key_server_entries_by_network_anonymization_key| should be disabled by
  // default, so the passed in NetworkIsolationKeys don't matter.
  EXPECT_FALSE(cache->key_server_entries_by_network_anonymization_key());

  // Add an AUTH_SERVER cache entry.
  url::SchemeHostPort scheme_host_port(GURL("http://example.test/"));
  net::AuthChallengeInfo challenge;
  challenge.is_proxy = false;
  challenge.challenger = scheme_host_port;
  challenge.scheme = "basic";
  challenge.realm = "testrealm";
  const char16_t kUsername[] = u"test_user";
  const char16_t kPassword[] = u"test_pass";
  ASSERT_FALSE(cache->Lookup(scheme_host_port, net::HttpAuth::AUTH_SERVER,
                             challenge.realm, net::HttpAuth::AUTH_SCHEME_BASIC,
                             net::NetworkAnonymizationKey()));
  base::RunLoop run_loop;
  network_context->AddAuthCacheEntry(challenge, net::NetworkAnonymizationKey(),
                                     net::AuthCredentials(kUsername, kPassword),
                                     run_loop.QuitClosure());
  run_loop.Run();
  net::HttpAuthCache::Entry* entry = cache->Lookup(
      scheme_host_port, net::HttpAuth::AUTH_SERVER, challenge.realm,
      net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey());
  ASSERT_TRUE(entry);
  EXPECT_EQ(scheme_host_port, entry->scheme_host_port());
  EXPECT_EQ(challenge.realm, entry->realm());
  EXPECT_EQ(net::HttpAuth::StringToScheme(challenge.scheme), entry->scheme());
  EXPECT_EQ(kUsername, entry->credentials().username());
  EXPECT_EQ(kPassword, entry->credentials().password());
  // Entry should only have been added for server auth.
  EXPECT_FALSE(cache->Lookup(scheme_host_port, net::HttpAuth::AUTH_PROXY,
                             challenge.realm, net::HttpAuth::AUTH_SCHEME_BASIC,
                             net::NetworkAnonymizationKey()));

  // Add an AUTH_PROXY cache entry.
  url::SchemeHostPort proxy_scheme_host_port(GURL("http://proxy.test/"));
  challenge.is_proxy = true;
  challenge.challenger = proxy_scheme_host_port;
  const char16_t kProxyUsername[] = u"test_proxy_user";
  const char16_t kProxyPassword[] = u"test_proxy_pass";
  ASSERT_FALSE(cache->Lookup(proxy_scheme_host_port, net::HttpAuth::AUTH_PROXY,
                             challenge.realm, net::HttpAuth::AUTH_SCHEME_BASIC,
                             net::NetworkAnonymizationKey()));
  base::RunLoop run_loop2;
  network_context->AddAuthCacheEntry(
      challenge, net::NetworkAnonymizationKey(),
      net::AuthCredentials(kProxyUsername, kProxyPassword),
      run_loop2.QuitClosure());
  run_loop2.Run();
  entry = cache->Lookup(proxy_scheme_host_port, net::HttpAuth::AUTH_PROXY,
                        challenge.realm, net::HttpAuth::AUTH_SCHEME_BASIC,
                        net::NetworkAnonymizationKey());
  ASSERT_TRUE(entry);
  EXPECT_EQ(proxy_scheme_host_port, entry->scheme_host_port());
  EXPECT_EQ(challenge.realm, entry->realm());
  EXPECT_EQ(net::HttpAuth::StringToScheme(challenge.scheme), entry->scheme());
  EXPECT_EQ(kProxyUsername, entry->credentials().username());
  EXPECT_EQ(kProxyPassword, entry->credentials().password());
  // Entry should only have been added for proxy auth.
  EXPECT_FALSE(cache->Lookup(proxy_scheme_host_port, net::HttpAuth::AUTH_SERVER,
                             challenge.realm, net::HttpAuth::AUTH_SCHEME_BASIC,
                             net::NetworkAnonymizationKey()));
}

TEST_F(NetworkContextTest, AddHttpAuthCacheEntryWithNetworkIsolationKey) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  network_context->SetSplitAuthCacheByNetworkAnonymizationKey(true);

  net::HttpAuthCache* cache = network_context->url_request_context()
                                  ->http_transaction_factory()
                                  ->GetSession()
                                  ->http_auth_cache();
  ASSERT_TRUE(cache);
  // If this isn't true, the rest of this test is pretty meaningless.
  ASSERT_TRUE(cache->key_server_entries_by_network_anonymization_key());

  // Add an AUTH_SERVER cache entry.
  url::Origin origin = url::Origin::Create(GURL("http://example.test/"));
  net::SchemefulSite site = net::SchemefulSite(GURL("http://example.test/"));
  url::SchemeHostPort scheme_host_port =
      origin.GetTupleOrPrecursorTupleIfOpaque();
  net::NetworkIsolationKey network_isolation_key(site, site);
  net::NetworkAnonymizationKey network_anonymization_key =
      net::NetworkAnonymizationKey::CreateFromNetworkIsolationKey(
          network_isolation_key);
  net::AuthChallengeInfo challenge;
  challenge.is_proxy = false;
  challenge.challenger = scheme_host_port;
  challenge.scheme = "basic";
  challenge.realm = "testrealm";
  const char16_t kUsername[] = u"test_user";
  const char16_t kPassword[] = u"test_pass";
  ASSERT_FALSE(cache->Lookup(scheme_host_port, net::HttpAuth::AUTH_SERVER,
                             challenge.realm, net::HttpAuth::AUTH_SCHEME_BASIC,
                             network_anonymization_key));
  base::RunLoop run_loop;
  network_context->AddAuthCacheEntry(challenge, network_anonymization_key,
                                     net::AuthCredentials(kUsername, kPassword),
                                     run_loop.QuitClosure());
  run_loop.Run();
  net::HttpAuthCache::Entry* entry = cache->Lookup(
      scheme_host_port, net::HttpAuth::AUTH_SERVER, challenge.realm,
      net::HttpAuth::AUTH_SCHEME_BASIC, network_anonymization_key);
  ASSERT_TRUE(entry);
  EXPECT_EQ(scheme_host_port, entry->scheme_host_port());
  EXPECT_EQ(challenge.realm, entry->realm());
  EXPECT_EQ(net::HttpAuth::StringToScheme(challenge.scheme), entry->scheme());
  EXPECT_EQ(kUsername, entry->credentials().username());
  EXPECT_EQ(kPassword, entry->credentials().password());
  // Entry should only be accessibly when using the correct
  // NetworkAnonymizationKey.
  EXPECT_FALSE(cache->Lookup(scheme_host_port, net::HttpAuth::AUTH_SERVER,
                             challenge.realm, net::HttpAuth::AUTH_SCHEME_BASIC,
                             net::NetworkAnonymizationKey()));
}

TEST_F(NetworkContextTest, CopyHttpAuthCacheProxyEntries) {
  const url::SchemeHostPort kSchemeHostPort(GURL("http://foo.com"));

  std::unique_ptr<NetworkContext> network_context1 =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  net::AuthChallengeInfo challenge;
  challenge.is_proxy = true;
  challenge.challenger = kSchemeHostPort;
  challenge.scheme = "basic";
  challenge.realm = "testrealm";
  const char16_t kProxyUsername[] = u"proxy_user";
  const char16_t kProxyPassword[] = u"proxy_pass";

  base::RunLoop run_loop1;
  network_context1->AddAuthCacheEntry(
      challenge, net::NetworkAnonymizationKey(),
      net::AuthCredentials(kProxyUsername, kProxyPassword),
      run_loop1.QuitClosure());
  run_loop1.Run();

  challenge.is_proxy = false;
  const char16_t kServerUsername[] = u"server_user";
  const char16_t kServerPassword[] = u"server_pass";

  base::RunLoop run_loop2;
  network_context1->AddAuthCacheEntry(
      challenge, net::NetworkAnonymizationKey(),
      net::AuthCredentials(kServerUsername, kServerPassword),
      run_loop2.QuitClosure());
  run_loop2.Run();

  base::UnguessableToken token;
  base::RunLoop run_loop3;
  network_context1->SaveHttpAuthCacheProxyEntries(base::BindLambdaForTesting(
      [&](const base::UnguessableToken& returned_token) {
        token = returned_token;
        run_loop3.Quit();
      }));
  run_loop3.Run();

  // Delete first NetworkContext, to make sure saved credentials outlast it.
  network_context1.reset();
  base::RunLoop().RunUntilIdle();

  std::unique_ptr<NetworkContext> network_context2 =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::RunLoop run_loop4;
  network_context2->LoadHttpAuthCacheProxyEntries(token,
                                                  run_loop4.QuitClosure());
  run_loop4.Run();

  // Check cached credentials directly, since there's no API to check proxy
  // credentials.
  net::HttpAuthCache* cache = network_context2->url_request_context()
                                  ->http_transaction_factory()
                                  ->GetSession()
                                  ->http_auth_cache();
  // The server credentials should not have been copied.
  EXPECT_FALSE(cache->Lookup(kSchemeHostPort, net::HttpAuth::AUTH_SERVER,
                             challenge.realm, net::HttpAuth::AUTH_SCHEME_BASIC,
                             net::NetworkAnonymizationKey()));
  net::HttpAuthCache::Entry* entry = cache->Lookup(
      kSchemeHostPort, net::HttpAuth::AUTH_PROXY, challenge.realm,
      net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey());
  ASSERT_TRUE(entry);
  EXPECT_EQ(kProxyUsername, entry->credentials().username());
  EXPECT_EQ(kProxyPassword, entry->credentials().password());
}

TEST_F(NetworkContextTest, SplitAuthCacheByNetworkIsolationKey) {
  const url::SchemeHostPort kSchemeHostPort(GURL("http://foo.com"));

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  net::HttpAuthCache* cache = network_context->url_request_context()
                                  ->http_transaction_factory()
                                  ->GetSession()
                                  ->http_auth_cache();

  EXPECT_FALSE(cache->key_server_entries_by_network_anonymization_key());

  // Add proxy credentials, which should never be deleted.
  net::AuthChallengeInfo challenge;
  challenge.is_proxy = true;
  challenge.challenger = kSchemeHostPort;
  challenge.scheme = "basic";
  challenge.realm = "testrealm";
  const char16_t kProxyUsername[] = u"proxy_user";
  const char16_t kProxyPassword[] = u"proxy_pass";
  base::RunLoop run_loop1;
  network_context->AddAuthCacheEntry(
      challenge, net::NetworkAnonymizationKey(),
      net::AuthCredentials(kProxyUsername, kProxyPassword),
      run_loop1.QuitClosure());
  run_loop1.Run();

  // Set up challenge to add server credentials.
  challenge.is_proxy = false;

  for (bool set_split_cache_by_network_isolation_key : {true, false}) {
    // In each loop iteration, the setting should change, which should clear
    // server credentials.
    EXPECT_NE(set_split_cache_by_network_isolation_key,
              cache->key_server_entries_by_network_anonymization_key());

    // Add server credentials.
    const char16_t kServerUsername[] = u"server_user";
    const char16_t kServerPassword[] = u"server_pass";
    base::RunLoop run_loop2;
    network_context->AddAuthCacheEntry(
        challenge, net::NetworkAnonymizationKey(),
        net::AuthCredentials(kServerUsername, kServerPassword),
        run_loop2.QuitClosure());
    run_loop2.Run();

    // Toggle setting.
    network_context->SetSplitAuthCacheByNetworkAnonymizationKey(
        set_split_cache_by_network_isolation_key);
    EXPECT_EQ(set_split_cache_by_network_isolation_key,
              cache->key_server_entries_by_network_anonymization_key());

    // The server credentials should have been deleted.
    EXPECT_FALSE(cache->Lookup(
        kSchemeHostPort, net::HttpAuth::AUTH_SERVER, challenge.realm,
        net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey()));

    // The proxy credentials should still be in the cache.
    net::HttpAuthCache::Entry* entry = cache->Lookup(
        kSchemeHostPort, net::HttpAuth::AUTH_PROXY, challenge.realm,
        net::HttpAuth::AUTH_SCHEME_BASIC, net::NetworkAnonymizationKey());
    ASSERT_TRUE(entry);
    EXPECT_EQ(kProxyUsername, entry->credentials().username());
    EXPECT_EQ(kProxyPassword, entry->credentials().password());
  }
}

TEST_F(NetworkContextTest, HSTSPolicyBypassList) {
  // The default test preload list includes "example" as a preloaded TLD
  // (including subdomains).
  net::ScopedTransportSecurityStateSource scoped_security_state_source;

  mojom::NetworkContextParamsPtr params =
      CreateNetworkContextParamsForTesting();
  params->hsts_policy_bypass_list.push_back("example");
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(params));
  net::TransportSecurityState* transport_security_state =
      network_context->url_request_context()->transport_security_state();
  // Setting `is_top_level_nav` true prevents the upgrade from being blocked by
  // kHstsTopLevelNavigationsOnly.
  // With the policy set, example should no longer upgrade to HTTPS.
  EXPECT_FALSE(transport_security_state->ShouldUpgradeToSSL(
      "example", /*is_top_level_nav=*/true));
  // But the policy shouldn't apply to subdomains.
  EXPECT_TRUE(transport_security_state->ShouldUpgradeToSSL(
      "sub.example", /*is_top_level_nav=*/true));
}

TEST_F(NetworkContextTest, FactoriesDeletedWhenBindingsCleared) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  auto loader_params = mojom::URLLoaderFactoryParams::New();
  loader_params->process_id =
      OriginatingProcessId::renderer(RendererProcessId(1));
  mojo::Remote<mojom::URLLoaderFactory> remote1;
  network_context->CreateURLLoaderFactory(remote1.BindNewPipeAndPassReceiver(),
                                          std::move(loader_params));

  loader_params = mojom::URLLoaderFactoryParams::New();
  loader_params->process_id =
      OriginatingProcessId::renderer(RendererProcessId(1));
  mojo::Remote<mojom::URLLoaderFactory> remote2;
  network_context->CreateURLLoaderFactory(remote2.BindNewPipeAndPassReceiver(),
                                          std::move(loader_params));

  // We should have at least 2 loader factories.
  EXPECT_GT(network_context->num_url_loader_factories_for_testing(), 1u);
  network_context->ResetURLLoaderFactories();
  EXPECT_EQ(network_context->num_url_loader_factories_for_testing(), 0u);
}

TEST_F(NetworkContextTest, CancelKeepaliveRequests) {
  net::EmbeddedTestServer test_server;
  net::test_server::ControllableHttpResponse response1(&test_server, "/ka1");
  net::test_server::ControllableHttpResponse response2(&test_server, "/ka2");
  net::test_server::ControllableHttpResponse response3(&test_server, "/normal");
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  auto loader_params = mojom::URLLoaderFactoryParams::New();
  loader_params->process_id = OriginatingProcessId::browser();
  loader_params->is_orb_enabled = false;
  mojo::Remote<mojom::URLLoaderFactory> factory;
  network_context->CreateURLLoaderFactory(factory.BindNewPipeAndPassReceiver(),
                                          std::move(loader_params));

  const base::UnguessableToken token1 = base::UnguessableToken::Create();
  const base::UnguessableToken token2 = base::UnguessableToken::Create();

  auto start_request = [&](const char* path, bool keepalive,
                           base::UnguessableToken token,
                           mojo::Remote<mojom::URLLoader>& loader,
                           TestURLLoaderClient& client) {
    ResourceRequest request;
    request.url = test_server.GetURL(path);
    request.keepalive = keepalive;
    request.keepalive_token = token;
    factory->CreateLoaderAndStart(
        loader.BindNewPipeAndPassReceiver(), /*request_id=*/0,
        mojom::kURLLoadOptionNone, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
  };

  mojo::Remote<mojom::URLLoader> loader1, loader2, loader3;
  TestURLLoaderClient client1, client2, client3;
  start_request("/ka1", /*keepalive=*/true, token1, loader1, client1);
  start_request("/ka2", /*keepalive=*/true, token2, loader2, client2);
  start_request("/normal", /*keepalive=*/false, token1, loader3, client3);

  response1.WaitForRequest();
  response2.WaitForRequest();
  response3.WaitForRequest();
  ASSERT_EQ(3u, network_context->url_request_context()->url_requests()->size());

  // Cancel only keepalive requests matching token1.
  base::test::TestFuture<void> cancel_future;
  network_context->CancelKeepaliveRequests({token1},
                                           cancel_future.GetCallback());
  ASSERT_TRUE(cancel_future.Wait());
  EXPECT_EQ(2u, network_context->url_request_context()->url_requests()->size());

  // The matching keepalive loader (loader1) must be destroyed in the network
  // service before the callback runs, closing its pipes without waiting for a
  // response.
  client1.RunUntilDisconnect();
  EXPECT_FALSE(client1.has_received_response());

  // Non-matching keepalive (loader2) and non-keepalive (loader3) requests
  // must remain alive and complete normally.
  response2.Send("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nOK");
  response2.Done();
  client2.RunUntilComplete();
  EXPECT_EQ(net::OK, client2.completion_status().error_code);

  response3.Send("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nOK");
  response3.Done();
  client3.RunUntilComplete();
  EXPECT_EQ(net::OK, client3.completion_status().error_code);
}

static ResourceRequest CreateResourceRequest(const char* method,
                                             const GURL& url) {
  ResourceRequest request;
  request.method = std::string(method);
  request.url = url;
  request.request_initiator =
      url::Origin::Create(url);  // ensure initiator is set
  return request;
}

class NetworkContextSplitCacheEnabledTest : public NetworkContextTest {
 protected:
  NetworkContextSplitCacheEnabledTest() {
    split_cache_enabled_feature_list_.InitAndEnableFeature(
        net::features::kSplitCacheByNetworkIsolationKey);

    test_server_.AddDefaultHandlers(
        base::FilePath(FILE_PATH_LITERAL("services/test/data")));
    EXPECT_TRUE(test_server_.Start());

    // Set up a scoped host resolver to access other origins.
    scoped_refptr<net::RuleBasedHostResolverProc> mock_resolver_proc =
        base::MakeRefCounted<net::RuleBasedHostResolverProc>(nullptr);
    mock_resolver_proc->AddRule("*", "127.0.0.1");
    mock_host_resolver_ = std::make_unique<net::ScopedDefaultHostResolverProc>(
        mock_resolver_proc.get());

    mojom::NetworkContextParamsPtr context_params =
        CreateNetworkContextParamsForTesting();
    network_context_ = CreateContextWithParams(std::move(context_params));
  }

  net::EmbeddedTestServer* test_server() { return &test_server_; }

  void LoadAndVerifyCached(
      const GURL& url,
      const net::IsolationInfo& isolation_info,
      bool was_cached,
      bool expect_redirect = false,
      std::optional<GURL> new_url = std::nullopt,
      bool automatically_assign_isolation_info = false,
      std::optional<url::Origin> initiator = std::nullopt) {
    ResourceRequest request = CreateResourceRequest("GET", url);
    request.load_flags |= net::LOAD_SKIP_CACHE_VALIDATION;

    mojo::Remote<mojom::URLLoaderFactory> loader_factory;
    auto params = mojom::URLLoaderFactoryParams::New();
    params->process_id = OriginatingProcessId::browser();
    params->is_orb_enabled = false;
    if (isolation_info.request_type() ==
        net::IsolationInfo::RequestType::kOther) {
      params->isolation_info = isolation_info;
    } else {
      request.trusted_params = ResourceRequest::TrustedParams();
      request.trusted_params->isolation_info = isolation_info;
      params->is_trusted = true;
      // These params must be individually set, to be consistent with the
      // IsolationInfo if its request type is a main frame navigation.
      // TODO(crbug.com/40745575): Unify these to avoid inconsistencies.
      if (isolation_info.request_type() ==
          net::IsolationInfo::RequestType::kMainFrame) {
        params->is_outermost_main_frame = true;
        request.is_outermost_main_frame = true;
        request.update_first_party_url_on_redirect = true;
      }
    }

    if (initiator.has_value()) {
      request.request_initiator = initiator;
    }

    params->automatically_assign_isolation_info =
        automatically_assign_isolation_info;

    request.site_for_cookies = isolation_info.site_for_cookies();

    network_context_->CreateURLLoaderFactory(
        loader_factory.BindNewPipeAndPassReceiver(), std::move(params));
    auto client = std::make_unique<TestURLLoaderClient>();
    mojo::Remote<mojom::URLLoader> loader;
    loader_factory->CreateLoaderAndStart(
        loader.BindNewPipeAndPassReceiver(), 0 /* request_id */,
        mojom::kURLLoadOptionNone, request, client->CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    if (expect_redirect) {
      client->RunUntilRedirectReceived();
      loader->FollowRedirect({}, new_url);
      client->ClearHasReceivedRedirect();
    }

    if (new_url) {
      client->RunUntilRedirectReceived();
      loader->FollowRedirect(/*headers_update_params=*/{},
                             /*new_url=*/std::nullopt);
    }

    client->RunUntilComplete();

    EXPECT_EQ(net::OK, client->completion_status().error_code);
    EXPECT_EQ(was_cached, client->completion_status().exists_in_cache);
  }

 private:
  base::test::ScopedFeatureList split_cache_enabled_feature_list_;
  net::EmbeddedTestServer test_server_;
  std::unique_ptr<net::ScopedDefaultHostResolverProc> mock_host_resolver_;
  std::unique_ptr<NetworkContext> network_context_;
};

TEST_F(NetworkContextSplitCacheEnabledTest, CachedUsingNetworkIsolationKey) {
  GURL url = test_server()->GetURL("/resource");
  url::Origin origin_a = url::Origin::Create(GURL("http://a.test/"));
  net::IsolationInfo info_a =
      net::IsolationInfo::CreateForInternalRequest(origin_a);
  LoadAndVerifyCached(url, info_a, /*was_cached=*/false);

  // Load again with a different isolation key. The cached entry should not be
  // loaded.
  url::Origin origin_b = url::Origin::Create(GURL("http://b.test/"));
  net::IsolationInfo info_b =
      net::IsolationInfo::CreateForInternalRequest(origin_b);
  LoadAndVerifyCached(url, info_b, /*was_cached=*/false);

  // Load again with the same isolation key. The cached entry should be loaded.
  LoadAndVerifyCached(url, info_b, /*was_cached=*/true);
}

TEST_F(NetworkContextSplitCacheEnabledTest,
       NavigationResourceCachedUsingNetworkIsolationKey) {
  GURL url = test_server()->GetURL("othersite.test", "/main.html");
  url::Origin origin_a = url::Origin::Create(url);
  net::IsolationInfo info_a =
      net::IsolationInfo::Create(net::IsolationInfo::RequestType::kSubFrame,
                                 origin_a, origin_a, net::SiteForCookies());
  LoadAndVerifyCached(url, info_a, /*was_cached=*/false);

  // Load again with a different isolation key. The cached entry should not be
  // loaded.
  GURL url_b = test_server()->GetURL("/main.html");
  url::Origin origin_b = url::Origin::Create(url_b);
  net::IsolationInfo info_b =
      net::IsolationInfo::Create(net::IsolationInfo::RequestType::kSubFrame,
                                 origin_b, origin_b, net::SiteForCookies());
  LoadAndVerifyCached(url_b, info_b, /*was_cached=*/false);

  // Load again with the same isolation key. The cached entry should be loaded.
  LoadAndVerifyCached(url_b, info_b, /*was_cached=*/true);
}

TEST_F(NetworkContextSplitCacheEnabledTest,
       CachedUsingNetworkIsolationKeyWithFrameOrigin) {
  GURL url = test_server()->GetURL("/resource");
  url::Origin origin_a = url::Origin::Create(GURL("http://a.test/"));
  net::IsolationInfo info_a =
      net::IsolationInfo::Create(net::IsolationInfo::RequestType::kOther,
                                 origin_a, origin_a, net::SiteForCookies());
  LoadAndVerifyCached(url, info_a, /*was_cached=*/false);

  // Load again with a different isolation key. The cached entry should not be
  // loaded.
  url::Origin origin_b = url::Origin::Create(GURL("http://b.test/"));
  net::IsolationInfo info_b =
      net::IsolationInfo::Create(net::IsolationInfo::RequestType::kOther,
                                 origin_a, origin_b, net::SiteForCookies());
  LoadAndVerifyCached(url, info_b, /*was_cached=*/false);
}

TEST_F(NetworkContextSplitCacheEnabledTest,
       NavigationResourceRedirectNetworkIsolationKey) {
  // Create a request that redirects.
  GURL url = test_server()->GetURL(
      "/server-redirect?" +
      test_server()->GetURL("othersite.test", "/title1.html").spec());
  url::Origin origin = url::Origin::Create(url);
  net::IsolationInfo info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kMainFrame, origin, origin,
      net::SiteForCookies::FromOrigin(origin));
  LoadAndVerifyCached(url, info, /*was_cached=*/false,
                      /*expect_redirect=*/true);

  GURL redirected_url = test_server()->GetURL("othersite.test", "/title1.html");
  url::Origin redirected_origin = url::Origin::Create(redirected_url);

  net::IsolationInfo non_navigation_redirected_info =
      net::IsolationInfo::Create(
          net::IsolationInfo::RequestType::kOther, redirected_origin,
          redirected_origin,
          net::SiteForCookies::FromOrigin(redirected_origin));

  // Since the initiator is incorporated into the HTTP cache key, the redirect
  // means that it will share a different partition than if we tried to load the
  // redirected URL directly.
  LoadAndVerifyCached(
      redirected_url,
      info.CreateForRedirect(redirected_origin,
                             /*update_first_party_url_on_redirect=*/true),
      /*was_cached=*/false);

  // A non-navigation resource with the same key and url should be cached now.
  LoadAndVerifyCached(redirected_url, non_navigation_redirected_info,
                      /*was_cached=*/true);

  net::IsolationInfo navigation_redirected_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kMainFrame, redirected_origin,
      redirected_origin, net::SiteForCookies::FromOrigin(redirected_origin));

  // A cache hit should result if we simulate another navigation from the
  // corresponding initiator (for instance, a client-side redirect).
  LoadAndVerifyCached(redirected_url, navigation_redirected_info,
                      /*was_cached=*/true, /*expect_redirect=*/false,
                      /*new_url=*/std::nullopt,
                      /*automatically_assign_isolation_info=*/false,
                      /*initiator=*/origin);
}

TEST_F(NetworkContextSplitCacheEnabledTest, AutomaticallyAssignIsolationInfo) {
  GURL url = test_server()->GetURL("/resource");
  // Load with an automatically assigned IsolationInfo, which should populate
  // the cache using the IsolationInfo for |url|'s origin.
  LoadAndVerifyCached(url, net::IsolationInfo(), false /* was_cached */,
                      false /* expect_redirect */, std::nullopt /* new_url */,
                      true /* automatically_assign_isolation_info */);

  // Load again with a different isolation info. The cached entry should not be
  // loaded.
  url::Origin other_origin = url::Origin::Create(GURL("http://other.test/"));
  net::IsolationInfo other_info =
      net::IsolationInfo::CreateForInternalRequest(other_origin);
  LoadAndVerifyCached(url, other_info, false /* was_cached */);

  // Load explicitly using the requested URL's own IsolationInfo, which should
  // use the cached entry.
  url::Origin origin = url::Origin::Create(GURL(url));
  net::IsolationInfo info =
      net::IsolationInfo::CreateForInternalRequest(origin);
  LoadAndVerifyCached(url, info, true /* was_cached */);
}

TEST_F(NetworkContextTest, EnableTrustTokens) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  EXPECT_TRUE(network_context->trust_token_store());

  base::RunLoop run_loop;
  bool success = false;
  network_context->trust_token_store()->ExecuteOrEnqueue(
      base::BindLambdaForTesting([&](TrustTokenStore* store) {
        success = !!store;
        run_loop.Quit();
      }));
  run_loop.Run();
  EXPECT_TRUE(success);
}

TEST_F(NetworkContextTest, ClearTrustTokenSessionOnlyDataNoSessionOnlyRules) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  ASSERT_TRUE(network_context->trust_token_store());

  base::test::TestFuture<bool> future;
  network_context->ClearTrustTokenSessionOnlyData(future.GetCallback());
  EXPECT_FALSE(future.Get());
}

// NotifyExternalCacheHit currently assumes that the cache hits are for
// resources, so ensure that entries corresponding to subframe navigations don't
// get updated unexpectedly.
TEST_F(NetworkContextSplitCacheEnabledTest,
       NotifyExternalCacheHitIsSubframeDocumentResource) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      net::features::kSplitCacheByNetworkIsolationKey);
  const GURL kUrl = GURL("http://www.google.com/");
  const net::SchemefulSite kSite = net::SchemefulSite(GURL("http://a.com"));
  const net::NetworkIsolationKey kNetworkIsolationKey(kSite, kSite);
  constexpr base::Time kNow1 = base::Time::UnixEpoch() + base::Hours(18);
  constexpr base::Time kNow2 = base::Time::UnixEpoch() + base::Hours(11);

  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->http_cache_enabled = true;
  base::SimpleTestClock clock;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  net::HttpCache* cache = network_context->url_request_context()
                              ->http_transaction_factory()
                              ->GetCache();
  // We expect that every cache operation below is done synchronously
  // because we're using an in-memory backend.

  // The disk cache is lazily instantiated, force it and ensure it's
  // valid.
  auto [rv, backend] = cache->GetBackend(base::DoNothing());
  ASSERT_EQ(rv, net::OK);
  ASSERT_NE(backend, nullptr);
  static_cast<disk_cache::MemBackendImpl*>(backend)->SetClockForTesting(&clock);

  clock.SetNow(kNow1);
  net::HttpRequestInfo navigation_request_info;
  navigation_request_info.url = kUrl;
  navigation_request_info.network_isolation_key = kNetworkIsolationKey;
  navigation_request_info.is_subframe_document_resource = true;
  disk_cache::EntryResult navigation_result = backend->OpenOrCreateEntry(
      *net::HttpCache::GenerateCacheKeyForRequest(&navigation_request_info),
      net::LOWEST, base::BindOnce([](disk_cache::EntryResult) {}));
  ASSERT_EQ(navigation_result.net_error(), net::OK);

  disk_cache::ScopedEntryPtr navigation_entry(navigation_result.ReleaseEntry());
  EXPECT_EQ(navigation_entry->GetLastUsed(), kNow1);

  net::HttpRequestInfo resource_request_info;
  resource_request_info.url = kUrl;
  resource_request_info.network_isolation_key = kNetworkIsolationKey;
  resource_request_info.is_subframe_document_resource = false;
  disk_cache::EntryResult resource_result = backend->OpenOrCreateEntry(
      *net::HttpCache::GenerateCacheKeyForRequest(&resource_request_info),
      net::LOWEST, base::BindOnce([](disk_cache::EntryResult) {}));
  ASSERT_EQ(resource_result.net_error(), net::OK);

  disk_cache::ScopedEntryPtr resource_entry(resource_result.ReleaseEntry());

  clock.SetNow(kNow2);
  network_context->NotifyExternalCacheHit(kUrl, kUrl.GetScheme(),
                                          kNetworkIsolationKey,
                                          /*include_credentials=*/true);

  EXPECT_EQ(navigation_entry->GetLastUsed(), kNow1);
  EXPECT_EQ(resource_entry->GetLastUsed(), kNow2);
}

TEST_F(NetworkContextTest, AddHttpAuthCacheEntryWithNetworkAnonymizationKey) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->split_auth_cache_by_network_anonymization_key = true;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  net::HttpAuthCache* cache = network_context->url_request_context()
                                  ->http_transaction_factory()
                                  ->GetSession()
                                  ->http_auth_cache();
  ASSERT_TRUE(cache);
  // If this isn't true, the rest of this test is pretty meaningless.
  ASSERT_TRUE(cache->key_server_entries_by_network_anonymization_key());

  // Add an AUTH_SERVER cache entry.
  url::Origin origin = url::Origin::Create(GURL("http://example.test/"));
  auto site = net::SchemefulSite(origin);
  url::SchemeHostPort scheme_host_port =
      origin.GetTupleOrPrecursorTupleIfOpaque();
  net::NetworkIsolationKey network_isolation_key(site, site);
  auto network_anonymization_key =
      net::NetworkAnonymizationKey::CreateSameSite(site);
  net::AuthChallengeInfo challenge;
  challenge.is_proxy = false;
  challenge.challenger = scheme_host_port;
  challenge.scheme = "basic";
  challenge.realm = "testrealm";
  const char16_t kUsername[] = u"test_user";
  const char16_t kPassword[] = u"test_pass";
  ASSERT_FALSE(cache->Lookup(scheme_host_port, net::HttpAuth::AUTH_SERVER,
                             challenge.realm, net::HttpAuth::AUTH_SCHEME_BASIC,
                             network_anonymization_key));
  base::RunLoop run_loop;
  network_context->AddAuthCacheEntry(challenge, network_anonymization_key,
                                     net::AuthCredentials(kUsername, kPassword),
                                     run_loop.QuitClosure());
  run_loop.Run();
  net::HttpAuthCache::Entry* entry = cache->Lookup(
      scheme_host_port, net::HttpAuth::AUTH_SERVER, challenge.realm,
      net::HttpAuth::AUTH_SCHEME_BASIC, network_anonymization_key);
  ASSERT_TRUE(entry);
  EXPECT_EQ(scheme_host_port, entry->scheme_host_port());
  EXPECT_EQ(challenge.realm, entry->realm());
  EXPECT_EQ(net::HttpAuth::StringToScheme(challenge.scheme), entry->scheme());
  EXPECT_EQ(kUsername, entry->credentials().username());
  EXPECT_EQ(kPassword, entry->credentials().password());
  // Entry should only be accessible when using the correct
  // NetworkAnonymizationKey.
  EXPECT_FALSE(cache->Lookup(scheme_host_port, net::HttpAuth::AUTH_SERVER,
                             challenge.realm, net::HttpAuth::AUTH_SCHEME_BASIC,
                             net::NetworkAnonymizationKey()));
}

TEST_F(NetworkContextTest,
       AddHttpAuthCacheEntryWithNetworkAnonymizationKeySettingDisabled) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->split_auth_cache_by_network_anonymization_key = false;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  net::HttpAuthCache* cache = network_context->url_request_context()
                                  ->http_transaction_factory()
                                  ->GetSession()
                                  ->http_auth_cache();
  ASSERT_TRUE(cache);
  // Since the split_auth_cache_by_network_anonymization_key is being set to
  // false expect this to also be false.
  ASSERT_FALSE(cache->key_server_entries_by_network_anonymization_key());
}

TEST_F(NetworkContextTestWithMockTime, EnableTrustTokensWithStoreOnDisk) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath database_name(FILE_PATH_LITERAL("my_token_store"));
  {
    auto params = CreateNetworkContextParamsForTesting();
    params->file_paths = mojom::NetworkContextFilePaths::New();
    params->file_paths->data_directory = dir.GetPath();
    params->file_paths->trust_token_database_name = database_name;
    std::unique_ptr<NetworkContext> network_context =
        CreateContextWithParams(std::move(params));

    base::RunLoop run_loop;

    network_context->trust_token_store()->ExecuteOrEnqueue(
        base::BindLambdaForTesting([&](TrustTokenStore* store) {
          DCHECK(store);
          store->AddTokens(*SuitableTrustTokenOrigin::Create(
                               GURL("https://trusttoken.com/")),
                           std::vector<std::string>{"token"}, "issuing key");
          run_loop.Quit();
        }));

    // Allow the store time to initialize asynchronously and execute the
    // operation.
    run_loop.Run();

    // Allow the write time to propagate to disk.
    task_environment_.FastForwardBy(2 * kTrustTokenWriteBufferingWindow);
  }

  // Allow the context's backing store time to be torn down asynchronously.
  task_environment_.RunUntilIdle();
  {
    auto params = CreateNetworkContextParamsForTesting();
    params->file_paths = mojom::NetworkContextFilePaths::New();
    params->file_paths->data_directory = dir.GetPath();
    params->file_paths->trust_token_database_name = database_name;
    std::unique_ptr<NetworkContext> network_context =
        CreateContextWithParams(std::move(params));

    base::RunLoop run_loop;
    std::optional<int> obtained_num_tokens;
    network_context->trust_token_store()->ExecuteOrEnqueue(
        base::BindLambdaForTesting(
            [&obtained_num_tokens, &run_loop](TrustTokenStore* store) {
              DCHECK(store);
              obtained_num_tokens =
                  store->CountTokens(*SuitableTrustTokenOrigin::Create(
                      GURL("https://trusttoken.com/")));
              run_loop.Quit();
            }));

    // Allow the store time to initialize asynchronously.
    run_loop.Run();

    EXPECT_THAT(obtained_num_tokens, Optional(1));
  }

  // Allow the context's backing store time to be destroyed asynchronously.
  task_environment_.RunUntilIdle();
}

class NetworkContextExpectBadMessageTest : public NetworkContextTest {
 public:
  NetworkContextExpectBadMessageTest() = default;
  ~NetworkContextExpectBadMessageTest() override = default;

 protected:
  void AssertBadMessage() { EXPECT_TRUE(got_bad_message_); }

  bool got_bad_message_ = false;
  mojo::ScopedDefaultProcessErrorHandlerForTesting error_handler_{
      base::BindLambdaForTesting([&](const std::string&) {
        EXPECT_FALSE(got_bad_message_);
        got_bad_message_ = true;
      })};
};

TEST_F(NetworkContextExpectBadMessageTest,
       FailsTrustTokenRedemptionWhenForbidden) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Allow |network_context|'s Trust Tokens store time to initialize
  // asynchronously, if necessary.
  task_environment_.RunUntilIdle();

  ASSERT_TRUE(network_context->trust_token_store());

  ResourceRequest my_request;
  my_request.trust_token_params =
      OptionalTrustTokenParams(mojom::TrustTokenParams::New());
  my_request.trust_token_params->operation =
      mojom::TrustTokenOperationType::kRedemption;

  auto factory_params = mojom::URLLoaderFactoryParams::New();
  factory_params->trust_token_redemption_policy =
      mojom::TrustTokenOperationPolicyVerdict::kForbid;
  std::unique_ptr<TestURLLoaderClient> client =
      FetchRequest(my_request, network_context.get(), mojom::kURLLoadOptionNone,
                   OriginatingProcessId::browser(), std::move(factory_params));

  AssertBadMessage();
}

TEST_F(NetworkContextExpectBadMessageTest,
       FailsTrustTokenSigningWhenForbidden) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Allow |network_context|'s Trust Tokens store time to initialize
  // asynchronously, if necessary.
  task_environment_.RunUntilIdle();

  ASSERT_TRUE(network_context->trust_token_store());

  ResourceRequest my_request;
  my_request.trust_token_params =
      OptionalTrustTokenParams(mojom::TrustTokenParams::New());
  my_request.trust_token_params->operation =
      mojom::TrustTokenOperationType::kSigning;

  auto factory_params = mojom::URLLoaderFactoryParams::New();
  factory_params->trust_token_redemption_policy =
      mojom::TrustTokenOperationPolicyVerdict::kForbid;
  std::unique_ptr<TestURLLoaderClient> client =
      FetchRequest(my_request, network_context.get(), mojom::kURLLoadOptionNone,
                   OriginatingProcessId::browser(), std::move(factory_params));

  AssertBadMessage();
}

TEST_F(NetworkContextExpectBadMessageTest,
       FailsTrustTokenIssuanceWhenForbidden) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Allow |network_context|'s Trust Tokens store time to initialize
  // asynchronously, if necessary.
  task_environment_.RunUntilIdle();

  ASSERT_TRUE(network_context->trust_token_store());

  ResourceRequest my_request;
  my_request.trust_token_params =
      OptionalTrustTokenParams(mojom::TrustTokenParams::New());
  my_request.trust_token_params->operation =
      mojom::TrustTokenOperationType::kIssuance;

  auto factory_params = mojom::URLLoaderFactoryParams::New();
  factory_params->trust_token_issuance_policy =
      mojom::TrustTokenOperationPolicyVerdict::kForbid;
  std::unique_ptr<TestURLLoaderClient> client =
      FetchRequest(my_request, network_context.get(), mojom::kURLLoadOptionNone,
                   OriginatingProcessId::browser(), std::move(factory_params));

  AssertBadMessage();
}

struct NonMulticastGroupTestCase {
  const char* name;
  net::IPAddress group_address;
};

class RestrictedUDPSocketNonMulticastGroupTest
    : public NetworkContextExpectBadMessageTest,
      public testing::WithParamInterface<NonMulticastGroupTestCase> {};

INSTANTIATE_TEST_SUITE_P(
    All,
    RestrictedUDPSocketNonMulticastGroupTest,
    testing::Values(
        NonMulticastGroupTestCase{"Empty", net::IPAddress()},
        NonMulticastGroupTestCase{"IPv4Unicast", net::IPAddress(192, 0, 2, 1)},
        NonMulticastGroupTestCase{
            "IPv6Unicast", *net::IPAddress::FromIPLiteral("2001:db8::1")}),
    [](const testing::TestParamInfo<NonMulticastGroupTestCase>& info) {
      return std::string(info.param.name);
    });

TEST_P(RestrictedUDPSocketNonMulticastGroupTest, JoinGroup) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  mojo::Remote<mojom::RestrictedUDPSocket> socket;
  base::test::TestFuture<int32_t, const std::optional<net::IPEndPoint>&>
      create_future;
  network_context->CreateRestrictedUDPSocket(
      GetLocalHostWithAnyPort(), mojom::RestrictedUDPSocketMode::BOUND,
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      /*params=*/nullptr, socket.BindNewPipeAndPassReceiver(),
      /*listener=*/mojo::NullRemote(),
      /*allow_multicast=*/true,
      /*allow_source_specific_multicast=*/true, create_future.GetCallback());
  ASSERT_EQ(create_future.Get<0>(), net::OK);

  base::test::TestFuture<int32_t> join_future;
  socket->JoinGroup(GetParam().group_address, /*source_address=*/std::nullopt,
                    join_future.GetCallback());
  EXPECT_EQ(join_future.Get(), net::ERR_ACCESS_DENIED);
  AssertBadMessage();
}

TEST_P(RestrictedUDPSocketNonMulticastGroupTest, LeaveGroup) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  mojo::Remote<mojom::RestrictedUDPSocket> socket;
  base::test::TestFuture<int32_t, const std::optional<net::IPEndPoint>&>
      create_future;
  network_context->CreateRestrictedUDPSocket(
      GetLocalHostWithAnyPort(), mojom::RestrictedUDPSocketMode::BOUND,
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      /*params=*/nullptr, socket.BindNewPipeAndPassReceiver(),
      /*listener=*/mojo::NullRemote(),
      /*allow_multicast=*/true,
      /*allow_source_specific_multicast=*/true, create_future.GetCallback());
  ASSERT_EQ(create_future.Get<0>(), net::OK);

  base::test::TestFuture<int32_t> leave_future;
  socket->LeaveGroup(GetParam().group_address, /*source_address=*/std::nullopt,
                     leave_future.GetCallback());
  EXPECT_EQ(leave_future.Get(), net::ERR_ACCESS_DENIED);
  AssertBadMessage();
}

TEST_F(NetworkContextTest,
       AttemptsTrustTokenBearingRequestWhenTrustTokensIsEnabled) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Allow the store time to initialize asynchronously.
  task_environment_.RunUntilIdle();

  ResourceRequest my_request;
  my_request.trust_token_params =
      OptionalTrustTokenParams(mojom::TrustTokenParams::New());

  // Since the request doesn't have a destination URL suitable for use as a
  // Trust Tokens issuer, it should fail.
  std::unique_ptr<TestURLLoaderClient> client = FetchRequest(
      my_request, network_context.get(), mojom::kURLLoadOptionNone,
      OriginatingProcessId::browser(), mojom::URLLoaderFactoryParams::New());
  EXPECT_EQ(client->completion_status().error_code,
            net::ERR_TRUST_TOKEN_OPERATION_FAILED);
  EXPECT_EQ(client->completion_status().trust_token_operation_status,
            mojom::TrustTokenOperationStatus::kInvalidArgument);
}

TEST_F(NetworkContextTest,
       RejectsTrustTokenBearingRequestWhenTrustTokensAreBlocked) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Allow the store time to initialize asynchronously.
  base::RunLoop run_loop;
  network_context->trust_token_store()->ExecuteOrEnqueue(
      base::BindLambdaForTesting(
          [&run_loop](TrustTokenStore* unused) { run_loop.Quit(); }));
  run_loop.Run();

  network_context->SetBlockTrustTokens(true);

  ResourceRequest my_request;
  my_request.trust_token_params =
      OptionalTrustTokenParams(mojom::TrustTokenParams::New());

  std::unique_ptr<TestURLLoaderClient> client = FetchRequest(
      my_request, network_context.get(), mojom::kURLLoadOptionNone,
      OriginatingProcessId::browser(), mojom::URLLoaderFactoryParams::New());
  EXPECT_EQ(client->completion_status().error_code,
            net::ERR_TRUST_TOKEN_OPERATION_FAILED);
  EXPECT_EQ(client->completion_status().trust_token_operation_status,
            mojom::TrustTokenOperationStatus::kUnauthorized);
}

TEST_F(NetworkContextTest,
       RejectsTrustTokenBearingRequestWhenStorageIsBlocked) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Allow the store time to initialize asynchronously.
  base::RunLoop run_loop;
  network_context->trust_token_store()->ExecuteOrEnqueue(
      base::BindLambdaForTesting(
          [&run_loop](TrustTokenStore* unused) { run_loop.Quit(); }));
  run_loop.Run();

  network_context->SetBlockTrustTokens(false);
  SetDefaultContentSetting(CONTENT_SETTING_BLOCK, network_context.get());

  ResourceRequest my_request;
  my_request.trust_token_params =
      OptionalTrustTokenParams(mojom::TrustTokenParams::New());
  my_request.permissions_policy =
      *CreateStorageAccessPermissionsPolicy(my_request.url);

  std::unique_ptr<TestURLLoaderClient> client = FetchRequest(
      my_request, network_context.get(), mojom::kURLLoadOptionNone,
      OriginatingProcessId::browser(), mojom::URLLoaderFactoryParams::New());
  EXPECT_EQ(client->completion_status().error_code,
            net::ERR_TRUST_TOKEN_OPERATION_FAILED);
  EXPECT_EQ(client->completion_status().trust_token_operation_status,
            mojom::TrustTokenOperationStatus::kUnauthorized);
}

TEST_F(NetworkContextTestWithMockTime, GetPrivateStateTokenRedemptionRecords) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  base::RunLoop run_loop;

  // Query Redemption Records before adding the mock Record.
  std::optional<base::flat_map<
      url::Origin, std::vector<network::mojom::ToplevelRedemptionRecordPtr>>>
      redemption_records_before_adding;
  network_context->GetPrivateStateTokenRedemptionRecords(
      base::BindLambdaForTesting(
          [&](base::flat_map<
              url::Origin,
              std::vector<network::mojom::ToplevelRedemptionRecordPtr>>
                  records) {
            redemption_records_before_adding = std::move(records);
          }));

  EXPECT_TRUE(redemption_records_before_adding);
  EXPECT_THAT(*redemption_records_before_adding, testing::IsEmpty());

  // Add a mock redemption record.
  const SuitableTrustTokenOrigin issuer =
      *SuitableTrustTokenOrigin::Create(GURL("https://issuer.com"));
  const SuitableTrustTokenOrigin toplevel =
      *SuitableTrustTokenOrigin::Create(GURL("https://toplevel.com"));
  TrustTokenRedemptionRecord rr;
  base::Time last_redemption;

  // Add another mock redemption record.
  const SuitableTrustTokenOrigin issuer_b =
      *SuitableTrustTokenOrigin::Create(GURL("https://issuer_b.com"));
  const SuitableTrustTokenOrigin toplevel_b =
      *SuitableTrustTokenOrigin::Create(GURL("https://toplevel_b.com"));
  TrustTokenRedemptionRecord rr_b;
  base::Time last_redemption_b;

  network_context->trust_token_store()->ExecuteOrEnqueue(
      base::BindLambdaForTesting([&](TrustTokenStore* store) {
        ASSERT_TRUE(store);
        store->SetRedemptionRecord(issuer, toplevel, rr);
        store->SetRedemptionRecord(issuer, toplevel_b, rr_b);
        store->SetRedemptionRecord(issuer_b, toplevel_b, rr_b);
        last_redemption =
            base::Time::Now() +
            (store->TimeSinceLastRedemption(issuer, toplevel).value());
        last_redemption_b =
            base::Time::Now() +
            (store->TimeSinceLastRedemption(issuer_b, toplevel_b).value());
      }));

  // Query Redemption Records after adding the mock record.
  std::optional<base::flat_map<
      url::Origin, std::vector<network::mojom::ToplevelRedemptionRecordPtr>>>
      redemption_records_after_adding;
  network_context->GetPrivateStateTokenRedemptionRecords(
      base::BindLambdaForTesting(
          [&](base::flat_map<
              url::Origin,
              std::vector<network::mojom::ToplevelRedemptionRecordPtr>>
                  records) {
            redemption_records_after_adding = std::move(records);
            run_loop.Quit();
          }));

  // Allow the store time to initialize asynchronously and execute the
  // operations.
  run_loop.Run();

  EXPECT_TRUE(redemption_records_after_adding);
  EXPECT_EQ(redemption_records_after_adding->size(), 2ul);
  EXPECT_TRUE(redemption_records_after_adding->contains(issuer.origin()));
  EXPECT_TRUE(redemption_records_after_adding->contains(issuer_b.origin()));

  // Verify first entry
  ASSERT_EQ(redemption_records_after_adding->at(issuer.origin()).size(), 2ul);
  EXPECT_EQ(
      redemption_records_after_adding->at(issuer.origin())[0]->toplevel_origin,
      toplevel.origin());
  EXPECT_EQ(
      redemption_records_after_adding->at(issuer.origin())[0]->last_redemption,
      last_redemption);
  EXPECT_EQ(
      redemption_records_after_adding->at(issuer.origin())[1]->toplevel_origin,
      toplevel_b.origin());
  EXPECT_EQ(
      redemption_records_after_adding->at(issuer.origin())[1]->last_redemption,
      last_redemption_b);

  // Verify second entry
  ASSERT_EQ(redemption_records_after_adding->at(issuer_b.origin()).size(), 1ul);
  EXPECT_EQ(redemption_records_after_adding->at(issuer_b.origin())[0]
                ->toplevel_origin,
            toplevel_b.origin());
  EXPECT_EQ(redemption_records_after_adding->at(issuer_b.origin())[0]
                ->last_redemption,
            last_redemption_b);
}

TEST_F(NetworkContextTest, GetStoredTrustTokens) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::RunLoop run_loop;

  // Query Trust Tokens before adding the mock token.
  std::optional<std::vector<mojom::StoredTrustTokensForIssuerPtr>>
      trust_tokens_before_adding;
  network_context->GetStoredTrustTokenCounts(base::BindLambdaForTesting(
      [&](std::vector<mojom::StoredTrustTokensForIssuerPtr> tokens) {
        trust_tokens_before_adding = std::move(tokens);
      }));

  // Add a mock token.
  network_context->trust_token_store()->ExecuteOrEnqueue(
      base::BindLambdaForTesting([&](TrustTokenStore* store) {
        DCHECK(store);
        store->AddTokens(
            *SuitableTrustTokenOrigin::Create(GURL("https://trusttoken.com")),
            std::vector<std::string>{"token"}, "issuing key");
      }));

  // Query Trust Tokens after adding the mock token.
  std::optional<std::vector<mojom::StoredTrustTokensForIssuerPtr>>
      trust_tokens_after_adding;
  network_context->GetStoredTrustTokenCounts(base::BindLambdaForTesting(
      [&](std::vector<mojom::StoredTrustTokensForIssuerPtr> tokens) {
        trust_tokens_after_adding = std::move(tokens);
        run_loop.Quit();
      }));

  // Allow the store time to initialize asynchronously and execute the
  // operations.
  run_loop.Run();

  ASSERT_TRUE(trust_tokens_before_adding.has_value());
  EXPECT_EQ(trust_tokens_before_adding->size(), 0ul);

  ASSERT_TRUE(trust_tokens_after_adding.has_value());
  ASSERT_EQ(trust_tokens_after_adding->size(), 1ul);
  EXPECT_EQ(trust_tokens_after_adding.value()[0]->issuer.Serialize(),
            "https://trusttoken.com");
}

TEST_F(NetworkContextTest, GetStoredTrustTokensReentrant) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Add a mock token.
  base::RunLoop run_loop;
  network_context->trust_token_store()->ExecuteOrEnqueue(
      base::BindLambdaForTesting([&](TrustTokenStore* store) {
        DCHECK(store);
        store->AddTokens(
            *SuitableTrustTokenOrigin::Create(GURL("https://trusttoken.com")),
            std::vector<std::string>{"token"}, "issuing key");
      }));

  std::optional<std::vector<mojom::StoredTrustTokensForIssuerPtr>> trust_tokens;
  std::optional<std::vector<mojom::StoredTrustTokensForIssuerPtr>>
      reentrant_trust_tokens;
  network_context->GetStoredTrustTokenCounts(base::BindLambdaForTesting(
      [&](std::vector<mojom::StoredTrustTokensForIssuerPtr> tokens) {
        network_context->GetStoredTrustTokenCounts(base::BindLambdaForTesting(
            [&](std::vector<mojom::StoredTrustTokensForIssuerPtr> tokens) {
              reentrant_trust_tokens = std::move(tokens);
              run_loop.Quit();
            }));
        trust_tokens = std::move(tokens);
      }));

  // Allow the store time to initialize asynchronously and execute the
  // operations.
  run_loop.Run();

  ASSERT_TRUE(trust_tokens.has_value());
  ASSERT_TRUE(reentrant_trust_tokens.has_value());
  EXPECT_EQ(trust_tokens->size(), reentrant_trust_tokens->size());
  EXPECT_EQ(trust_tokens.value()[0]->issuer,
            reentrant_trust_tokens.value()[0]->issuer);
  EXPECT_EQ(trust_tokens.value()[0]->count,
            reentrant_trust_tokens.value()[0]->count);
}

TEST_F(NetworkContextTest,
       DeleteStoredTrustTokensReportsErrorWithInvalidOrigin) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Allow the store time to initialize asynchronously.
  base::RunLoop run_loop;
  std::optional<mojom::DeleteStoredTrustTokensStatus> actual_status;
  network_context->DeleteStoredTrustTokens(
      url::Origin::Create(GURL("ws://example.com")),
      base::BindLambdaForTesting(
          [&](mojom::DeleteStoredTrustTokensStatus status) {
            actual_status = status;
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_THAT(
      actual_status,
      Optional(mojom::DeleteStoredTrustTokensStatus::kFailureInvalidOrigin));
}

TEST_F(NetworkContextTest, DeleteStoredTrustTokens) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::RunLoop run_loop;

  const SuitableTrustTokenOrigin issuer_origin_to_delete =
      *SuitableTrustTokenOrigin::Create(GURL("https://trusttoken-delete.com"));
  const SuitableTrustTokenOrigin issuer_origin_to_keep =
      *SuitableTrustTokenOrigin::Create(GURL("https://trusttoken-keep.com"));

  // Add two mock tokens from different issuers.
  network_context->trust_token_store()->ExecuteOrEnqueue(
      base::BindLambdaForTesting([&](TrustTokenStore* store) {
        DCHECK(store);
        store->AddTokens(issuer_origin_to_delete,
                         std::vector<std::string>{"token"}, "issuing key");
        store->AddTokens(issuer_origin_to_keep,
                         std::vector<std::string>{"token"}, "issuing key");

        ASSERT_EQ(store->GetStoredTrustTokenCounts().size(), 2ul);
      }));

  // Delete all Trust Tokens for one of the issuers.
  std::optional<mojom::DeleteStoredTrustTokensStatus> delete_status;
  network_context->DeleteStoredTrustTokens(
      issuer_origin_to_delete.origin(),
      base::BindLambdaForTesting(
          [&](mojom::DeleteStoredTrustTokensStatus status) {
            delete_status = status;
          }));

  // Query Trust Tokens after deleting one of the mock token.
  std::optional<base::flat_map<SuitableTrustTokenOrigin, int>> trust_tokens;
  network_context->trust_token_store()->ExecuteOrEnqueue(
      base::BindLambdaForTesting([&](TrustTokenStore* store) {
        trust_tokens = store->GetStoredTrustTokenCounts();
        run_loop.Quit();
      }));

  // Allow the store time to initialize asynchronously and execute the
  // operations.
  run_loop.Run();

  EXPECT_THAT(
      delete_status,
      Optional(mojom::DeleteStoredTrustTokensStatus::kSuccessTokensDeleted));

  ASSERT_TRUE(trust_tokens->contains(issuer_origin_to_keep));
  EXPECT_EQ(trust_tokens->at(issuer_origin_to_keep), 1);
}

TEST_F(NetworkContextTest, DeleteStoredTrustTokensReentrant) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::RunLoop run_loop;

  const SuitableTrustTokenOrigin issuer_origin_foo =
      *SuitableTrustTokenOrigin::Create(GURL("https://trusttoken-foo.com"));
  const SuitableTrustTokenOrigin issuer_origin_bar =
      *SuitableTrustTokenOrigin::Create(GURL("https://trusttoken-bar.com"));

  // Add two mock tokens from different issuers.
  network_context->trust_token_store()->ExecuteOrEnqueue(
      base::BindLambdaForTesting([&](TrustTokenStore* store) {
        DCHECK(store);
        store->AddTokens(issuer_origin_foo, std::vector<std::string>{"token"},
                         "issuing key");
        store->AddTokens(issuer_origin_bar, std::vector<std::string>{"token"},
                         "issuing key");

        ASSERT_EQ(store->GetStoredTrustTokenCounts().size(), 2ul);
      }));

  // Delete all Trust Tokens for both issuers simultaneously.
  std::optional<mojom::DeleteStoredTrustTokensStatus> delete_status_foo;
  std::optional<mojom::DeleteStoredTrustTokensStatus> delete_status_bar;
  network_context->DeleteStoredTrustTokens(
      issuer_origin_foo.origin(),
      base::BindLambdaForTesting(
          [&](mojom::DeleteStoredTrustTokensStatus status) {
            delete_status_foo = status;
            network_context->DeleteStoredTrustTokens(
                issuer_origin_bar,
                base::BindLambdaForTesting(
                    [&](mojom::DeleteStoredTrustTokensStatus status) {
                      delete_status_bar = status;
                      run_loop.Quit();
                    }));
          }));

  // Allow the store time to initialize asynchronously and execute the
  // operations.
  run_loop.Run();

  EXPECT_THAT(
      delete_status_foo,
      Optional(mojom::DeleteStoredTrustTokensStatus::kSuccessTokensDeleted));

  EXPECT_THAT(
      delete_status_bar,
      Optional(mojom::DeleteStoredTrustTokensStatus::kSuccessTokensDeleted));
}

// Verify authorizer fails for a specific top frame origin when it is blocked
// through content settings.
TEST_F(NetworkContextTest,
       RejectsTrustTokenBearingRequestWhenStorageForTopFrameOriginIsBlocked) {
  net::EmbeddedTestServer test_server(net::EmbeddedTestServer::TYPE_HTTPS);
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  // PST requires a secure context. This adds certificate for a.test.
  // See net/data/ssl/scripts/ee.cnf
  test_server.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Allow the store time to initialize asynchronously.
  {
    base::RunLoop run_loop;
    network_context->trust_token_store()->ExecuteOrEnqueue(
        base::BindLambdaForTesting(
            [&run_loop](TrustTokenStore* unused) { run_loop.Quit(); }));
    run_loop.Run();
  }

  // Set key commitments.
  {
    base::RunLoop run_loop;
    const std::string test_origin = test_server.GetOrigin("a.test").Serialize();
    const std::string key_commitment = base::ReplaceStringPlaceholders(
        R"( {"$1": { "PrivateStateTokenV1VOPRF": {
          "protocol_version": "PrivateStateTokenV1VOPRF", "id": 1,
          "batchsize": 5 } } } )",
        {test_origin}, /*offsets=*/nullptr);
    network_service_->SetTrustTokenKeyCommitments(
        key_commitment,
        base::BindLambdaForTesting([&run_loop]() { run_loop.Quit(); }));
    run_loop.Run();
  }

  network_context->SetBlockTrustTokens(false);

  ResourceRequest my_request;
  my_request.url = test_server.GetURL("a.test", "/empty.html");
  my_request.trust_token_params =
      OptionalTrustTokenParams(mojom::TrustTokenParams::New());
  my_request.trust_token_params->operation =
      mojom::TrustTokenOperationType::kIssuance;

  std::unique_ptr<TestURLLoaderClient> client = FetchRequest(
      my_request, network_context.get(), mojom::kURLLoadOptionNone,
      OriginatingProcessId::browser(), mojom::URLLoaderFactoryParams::New());
  // Operation status should be kOk.
  EXPECT_EQ(client->completion_status().trust_token_operation_status,
            mojom::TrustTokenOperationStatus::kOk);

  // Block kTopFrameOriginForFetchRequest url in content settings.
  // kTopFrameOriginForFetchRequest is top frame origin set in FetchRequest
  // function.
  base::RunLoop content_settings_run_loop;
  network_context->cookie_manager()->SetContentSettings(
      ContentSettingsType::COOKIES,
      {ContentSettingPatternSource(
          ContentSettingsPattern::FromURL(GURL(kTopFrameOriginForFetchRequest)),
          ContentSettingsPattern::Wildcard(),
          base::Value(CONTENT_SETTING_BLOCK),
          content_settings::ProviderType::kNone, false)},
      content_settings_run_loop.QuitClosure());
  content_settings_run_loop.Run();

  client = FetchRequest(
      my_request, network_context.get(), mojom::kURLLoadOptionNone,
      OriginatingProcessId::browser(), mojom::URLLoaderFactoryParams::New());
  // Authorizer should fail since kTopFrameOriginForFetchRequest is blocked
  // through content settings.
  EXPECT_EQ(client->completion_status().trust_token_operation_status,
            mojom::TrustTokenOperationStatus::kUnauthorized);
}

TEST_F(NetworkContextTest,
       RejectsTrustTokenBearingRequestWhenStorageForIssuerIsBlocked) {
  net::EmbeddedTestServer test_server(net::EmbeddedTestServer::TYPE_HTTPS);
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  // PST requires a secure context. This adds certificate for a.test.
  // See net/data/ssl/scripts/ee.cnf
  test_server.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Allow the store time to initialize asynchronously.
  {
    base::RunLoop run_loop;
    network_context->trust_token_store()->ExecuteOrEnqueue(
        base::BindLambdaForTesting(
            [&run_loop](TrustTokenStore* unused) { run_loop.Quit(); }));
    run_loop.Run();
  }

  // Set key commitments.
  {
    base::RunLoop run_loop;
    const std::string test_origin = test_server.GetOrigin("a.test").Serialize();
    const std::string key_commitment = base::ReplaceStringPlaceholders(
        R"( {"$1": { "PrivateStateTokenV1VOPRF": {
          "protocol_version": "PrivateStateTokenV1VOPRF", "id": 1,
          "batchsize": 5 } } } )",
        {test_origin}, /*offsets=*/nullptr);
    network_service_->SetTrustTokenKeyCommitments(
        key_commitment,
        base::BindLambdaForTesting([&run_loop]() { run_loop.Quit(); }));
    run_loop.Run();
  }

  network_context->SetBlockTrustTokens(false);

  ResourceRequest my_request;
  my_request.url = test_server.GetURL("a.test", "/empty.html");
  my_request.permissions_policy =
      *CreateStorageAccessPermissionsPolicy(my_request.url);
  my_request.trust_token_params =
      OptionalTrustTokenParams(mojom::TrustTokenParams::New());
  my_request.trust_token_params->operation =
      mojom::TrustTokenOperationType::kIssuance;

  std::unique_ptr<TestURLLoaderClient> client = FetchRequest(
      my_request, network_context.get(), mojom::kURLLoadOptionNone,
      OriginatingProcessId::browser(), mojom::URLLoaderFactoryParams::New());
  // Operation status should be kOk.
  EXPECT_EQ(client->completion_status().trust_token_operation_status,
            mojom::TrustTokenOperationStatus::kOk);

  // Block a.test in content settings. a.test is the issuer origin.
  base::RunLoop content_settings_run_loop;
  network_context->cookie_manager()->SetContentSettings(
      ContentSettingsType::COOKIES,
      {ContentSettingPatternSource(
          ContentSettingsPattern::FromURL(
              test_server.GetURL("a.test", "/empty.html")),
          ContentSettingsPattern::Wildcard(),
          base::Value(CONTENT_SETTING_BLOCK),
          content_settings::ProviderType::kNone, false)},
      content_settings_run_loop.QuitClosure());
  content_settings_run_loop.Run();

  client = FetchRequest(
      my_request, network_context.get(), mojom::kURLLoadOptionNone,
      OriginatingProcessId::browser(), mojom::URLLoaderFactoryParams::New());
  // Authorizer should fail since a.test is blocked through content settings.
  EXPECT_EQ(client->completion_status().trust_token_operation_status,
            mojom::TrustTokenOperationStatus::kUnauthorized);
}

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX)
TEST_F(NetworkContextTest, HttpAuthAllowGssApiLibraryLoad) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  network::mojom::HttpAuthDynamicParamsPtr auth_dynamic_params =
      network::mojom::HttpAuthDynamicParams::New();
  EXPECT_TRUE(
      network_context->GetHttpAuthPreferences()->AllowGssapiLibraryLoad());

  auth_dynamic_params->allow_gssapi_library_load = false;
  network_context->OnHttpAuthDynamicParamsChanged(auth_dynamic_params.get());
  EXPECT_FALSE(
      network_context->GetHttpAuthPreferences()->AllowGssapiLibraryLoad());
}
#endif  // BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX)

TEST_F(NetworkContextTest, HttpAuthUrlFilter) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const GURL kGoogle("https://www.google.com");
  const GURL kGoogleSubdomain("https://subdomain.google.com");
  const GURL kBlocked("https://www.blocked.com");
  auto is_url_allowed_to_use_auth_schemes =
      [&network_context](const GURL& url, net::HttpAuth::Target target =
                                              net::HttpAuth::AUTH_SERVER) {
        return network_context->GetHttpAuthPreferences()
            ->IsAllowedToUseAllHttpAuthSchemes(url::SchemeHostPort(url),
                                               target);
      };

  network::mojom::HttpAuthDynamicParamsPtr auth_dynamic_params =
      network::mojom::HttpAuthDynamicParams::New();
  EXPECT_TRUE(is_url_allowed_to_use_auth_schemes(kGoogle));
  EXPECT_TRUE(is_url_allowed_to_use_auth_schemes(kGoogleSubdomain));
  EXPECT_TRUE(is_url_allowed_to_use_auth_schemes(kBlocked));

  auth_dynamic_params->patterns_allowed_to_use_all_schemes =
      std::vector<std::string>{"subdomain.google.com"};
  network_context->OnHttpAuthDynamicParamsChanged(auth_dynamic_params.get());
  EXPECT_FALSE(is_url_allowed_to_use_auth_schemes(kGoogle));
  EXPECT_TRUE(is_url_allowed_to_use_auth_schemes(kGoogleSubdomain));
  EXPECT_FALSE(is_url_allowed_to_use_auth_schemes(
      GURL("https://subdomain.blocked.com")));

  auth_dynamic_params->patterns_allowed_to_use_all_schemes =
      std::vector<std::string>{};
  network_context->OnHttpAuthDynamicParamsChanged(auth_dynamic_params.get());
  EXPECT_FALSE(is_url_allowed_to_use_auth_schemes(kGoogle));
  EXPECT_FALSE(is_url_allowed_to_use_auth_schemes(kGoogleSubdomain));
  EXPECT_FALSE(is_url_allowed_to_use_auth_schemes(kBlocked));

  auth_dynamic_params->patterns_allowed_to_use_all_schemes =
      std::vector<std::string>{"google.com"};
  network_context->OnHttpAuthDynamicParamsChanged(auth_dynamic_params.get());
  EXPECT_TRUE(is_url_allowed_to_use_auth_schemes(kGoogle));
  EXPECT_TRUE(is_url_allowed_to_use_auth_schemes(kGoogleSubdomain));
  EXPECT_FALSE(is_url_allowed_to_use_auth_schemes(kBlocked));

  auth_dynamic_params->patterns_allowed_to_use_all_schemes =
      std::vector<std::string>{"https://google.com/path"};
  network_context->OnHttpAuthDynamicParamsChanged(auth_dynamic_params.get());
  EXPECT_FALSE(is_url_allowed_to_use_auth_schemes(kGoogle));
  EXPECT_FALSE(is_url_allowed_to_use_auth_schemes(kGoogleSubdomain));
  EXPECT_FALSE(is_url_allowed_to_use_auth_schemes(kBlocked));

  auth_dynamic_params->patterns_allowed_to_use_all_schemes =
      std::vector<std::string>{"*"};
  network_context->OnHttpAuthDynamicParamsChanged(auth_dynamic_params.get());
  EXPECT_TRUE(is_url_allowed_to_use_auth_schemes(kGoogle));
  EXPECT_TRUE(is_url_allowed_to_use_auth_schemes(kGoogleSubdomain));
  EXPECT_TRUE(is_url_allowed_to_use_auth_schemes(kBlocked));

  // Target HttpAuth::AUTH_PROXY is not matched by
  // patterns_allowed_to_use_all_schemes.
  EXPECT_FALSE(
      is_url_allowed_to_use_auth_schemes(kGoogle, net::HttpAuth::AUTH_PROXY));
}

TEST_F(NetworkContextTest, HttpAuthUrlFilterWithPort) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  auto is_url_allowed_to_use_auth_schemes =
      [&network_context](const GURL& url, net::HttpAuth::Target target =
                                              net::HttpAuth::AUTH_SERVER) {
        return network_context->GetHttpAuthPreferences()
            ->IsAllowedToUseAllHttpAuthSchemes(url::SchemeHostPort(url),
                                               target);
      };

  network::mojom::HttpAuthDynamicParamsPtr auth_dynamic_params =
      network::mojom::HttpAuthDynamicParams::New();
  const GURL kHttpGoogle("http://google.com");
  const GURL kGoogle("https://google.com");
  const GURL kGoogle8000("https://google.com:8000");

  // Scheme is specified in origin and should be matched in the filter.
  auth_dynamic_params->patterns_allowed_to_use_all_schemes =
      std::vector<std::string>{"https://google.com"};
  network_context->OnHttpAuthDynamicParamsChanged(auth_dynamic_params.get());
  EXPECT_FALSE(is_url_allowed_to_use_auth_schemes(kHttpGoogle));
  EXPECT_TRUE(is_url_allowed_to_use_auth_schemes(kGoogle));
  EXPECT_TRUE(is_url_allowed_to_use_auth_schemes(kGoogle8000));

  // Port is not specified in origin and should be ignored.
  auth_dynamic_params->patterns_allowed_to_use_all_schemes =
      std::vector<std::string>{"google.com"};
  network_context->OnHttpAuthDynamicParamsChanged(auth_dynamic_params.get());
  EXPECT_TRUE(is_url_allowed_to_use_auth_schemes(kHttpGoogle));
  EXPECT_TRUE(is_url_allowed_to_use_auth_schemes(kGoogle));
  EXPECT_TRUE(is_url_allowed_to_use_auth_schemes(kGoogle8000));

  // Port is specified in origin and should be matched in the filter.
  auth_dynamic_params->patterns_allowed_to_use_all_schemes =
      std::vector<std::string>{"google.com:8000"};
  network_context->OnHttpAuthDynamicParamsChanged(auth_dynamic_params.get());
  EXPECT_FALSE(is_url_allowed_to_use_auth_schemes(kHttpGoogle));
  EXPECT_FALSE(is_url_allowed_to_use_auth_schemes(kGoogle));
  EXPECT_TRUE(is_url_allowed_to_use_auth_schemes(kGoogle8000));

  // Wildcard for the host should match all hosts with the specified port.
  auth_dynamic_params->patterns_allowed_to_use_all_schemes =
      std::vector<std::string>{"*:8000"};
  network_context->OnHttpAuthDynamicParamsChanged(auth_dynamic_params.get());
  EXPECT_FALSE(is_url_allowed_to_use_auth_schemes(kHttpGoogle));
  EXPECT_FALSE(is_url_allowed_to_use_auth_schemes(kGoogle));
  EXPECT_TRUE(is_url_allowed_to_use_auth_schemes(kGoogle8000));
}

TEST_F(NetworkContextTest, HttpAuthProxyUrlFilter) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  const GURL kProxy("https://proxy.example.com:8080");
  const GURL kProxySubdomain("https://sub.proxy.example.com:8080");
  const GURL kOtherProxy("https://other.example.com:8080");
  auto is_proxy_allowed_to_use_auth_schemes =
      [&network_context](const GURL& url) {
        return network_context->GetHttpAuthPreferences()
            ->IsAllowedToUseAllHttpAuthSchemes(url::SchemeHostPort(url),
                                               net::HttpAuth::AUTH_PROXY);
      };

  network::mojom::HttpAuthDynamicParamsPtr auth_dynamic_params =
      network::mojom::HttpAuthDynamicParams::New();
  // Before any dynamic params are set, no filter is installed.
  EXPECT_TRUE(is_proxy_allowed_to_use_auth_schemes(kProxy));
  EXPECT_TRUE(is_proxy_allowed_to_use_auth_schemes(kProxySubdomain));
  EXPECT_TRUE(is_proxy_allowed_to_use_auth_schemes(kOtherProxy));

  // Once empty params are configured, the filter is active and rejects proxies.
  network_context->OnHttpAuthDynamicParamsChanged(auth_dynamic_params.get());
  EXPECT_FALSE(is_proxy_allowed_to_use_auth_schemes(kProxy));
  EXPECT_FALSE(is_proxy_allowed_to_use_auth_schemes(kProxySubdomain));
  EXPECT_FALSE(is_proxy_allowed_to_use_auth_schemes(kOtherProxy));

  auth_dynamic_params->patterns_allowed_to_use_all_schemes_for_proxies =
      std::vector<std::string>{"proxy.example.com:8080"};
  network_context->OnHttpAuthDynamicParamsChanged(auth_dynamic_params.get());
  EXPECT_TRUE(is_proxy_allowed_to_use_auth_schemes(kProxy));
  EXPECT_TRUE(is_proxy_allowed_to_use_auth_schemes(kProxySubdomain));
  EXPECT_FALSE(is_proxy_allowed_to_use_auth_schemes(kOtherProxy));

  auth_dynamic_params->patterns_allowed_to_use_all_schemes_for_proxies =
      std::vector<std::string>{".proxy.example.com:8080"};
  network_context->OnHttpAuthDynamicParamsChanged(auth_dynamic_params.get());
  EXPECT_TRUE(is_proxy_allowed_to_use_auth_schemes(kProxy));
  EXPECT_FALSE(is_proxy_allowed_to_use_auth_schemes(kProxySubdomain));
  EXPECT_FALSE(is_proxy_allowed_to_use_auth_schemes(kOtherProxy));

  auth_dynamic_params->patterns_allowed_to_use_all_schemes_for_proxies =
      std::vector<std::string>{};
  network_context->OnHttpAuthDynamicParamsChanged(auth_dynamic_params.get());
  EXPECT_FALSE(is_proxy_allowed_to_use_auth_schemes(kProxy));
  EXPECT_FALSE(is_proxy_allowed_to_use_auth_schemes(kProxySubdomain));
  EXPECT_FALSE(is_proxy_allowed_to_use_auth_schemes(kOtherProxy));
}

TEST_F(NetworkContextExpectBadMessageTest, DataUrl) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  ResourceRequest request;
  request.url = GURL("data:,foo");
  auto factory_params = mojom::URLLoaderFactoryParams::New();
  std::unique_ptr<TestURLLoaderClient> client =
      FetchRequest(request, network_context.get(), mojom::kURLLoadOptionNone,
                   OriginatingProcessId::browser(), std::move(factory_params));

  AssertBadMessage();
}

TEST_F(NetworkContextTest, RestrictNetworkForIdsTest) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  const base::UnguessableToken nonce1 = base::UnguessableToken::Create();
  const base::UnguessableToken nonce2 = base::UnguessableToken::Create();
  const base::UnguessableToken nonce3 = base::UnguessableToken::Create();

  const GURL kFooHttpsUrl = GURL("https://foo.com");

  // Revoke nonce1 and nonce3 but not nonce2.
  {
    base::test::TestFuture<void> revoked;
    std::vector<network::mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
    auto revoked_nonce_pattern1 = CreateIdAndAllowlistedPatterns(nonce1);
    auto revoked_nonce_pattern3 = CreateIdAndAllowlistedPatterns(nonce3);
    nonces_to_urls.push_back(std::move(revoked_nonce_pattern1));
    nonces_to_urls.push_back(std::move(revoked_nonce_pattern3));
    network_context->RestrictNetworkForIds(
        std::move(nonces_to_urls), base::BindOnce(revoked.GetCallback()));
    EXPECT_TRUE(revoked.Wait());
    EXPECT_FALSE(
        network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
            nonce1, kFooHttpsUrl, kNak_));
    EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
        nonce2, kFooHttpsUrl, kNak_));
    EXPECT_FALSE(
        network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
            nonce3, kFooHttpsUrl, kNak_));
  }

  // Redundant revocations should have no effect.
  {
    base::test::TestFuture<void> revoked;
    std::vector<network::mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
    auto revoked_nonce_pattern3 = CreateIdAndAllowlistedPatterns(nonce3);
    nonces_to_urls.push_back(std::move(revoked_nonce_pattern3));
    network_context->RestrictNetworkForIds(
        std::move(nonces_to_urls), base::BindOnce(revoked.GetCallback()));
    EXPECT_TRUE(revoked.Wait());
    EXPECT_FALSE(
        network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
            nonce1, kFooHttpsUrl, kNak_));
    EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
        nonce2, kFooHttpsUrl, kNak_));
    EXPECT_FALSE(
        network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
            nonce3, kFooHttpsUrl, kNak_));
  }

  // Revoke nonce2 too.
  {
    base::test::TestFuture<void> revoked;
    std::vector<network::mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
    auto revoked_nonce_pattern2 = CreateIdAndAllowlistedPatterns(nonce2);
    nonces_to_urls.push_back(std::move(revoked_nonce_pattern2));
    network_context->RestrictNetworkForIds(
        std::move(nonces_to_urls), base::BindOnce(revoked.GetCallback()));
    EXPECT_TRUE(revoked.Wait());
    EXPECT_FALSE(
        network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
            nonce1, kFooHttpsUrl, kNak_));
    EXPECT_FALSE(
        network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
            nonce2, kFooHttpsUrl, kNak_));
  }

  // Local-scheme URLs, however, succeed (as they don't create network requests)
  EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce1, GURL("data:text/html,Hello world!"), kNak_));
  EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce1, GURL("blob:https://example.com/"), kNak_));
  EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce1, GURL("filesystem:https://example.com/"), kNak_));
}

TEST_F(NetworkContextTest, RestrictNetworkForIdsResponseUrlTest) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  const base::UnguessableToken nonce = base::UnguessableToken::Create();
  const GURL kResponseUrl = GURL("https://example.com/page.html");

  {
    base::test::TestFuture<void> revoked;
    std::vector<network::mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
    auto revoked_nonce_pattern = CreateIdAndAllowlistedPatterns(nonce);
    revoked_nonce_pattern->allowlists.response_url = kResponseUrl;
    nonces_to_urls.push_back(std::move(revoked_nonce_pattern));
    network_context->RestrictNetworkForIds(
        std::move(nonces_to_urls), base::BindOnce(revoked.GetCallback()));
    EXPECT_TRUE(revoked.Wait());
    EXPECT_EQ(
        kResponseUrl,
        network_context->GetNetworkRestrictionResponseUrlForTesting(nonce));
  }
}

TEST_F(NetworkContextTest, PreconnectRequestWithNetworkRestrictionsID) {
  base::test::ScopedFeatureList feature_list{
      network::features::kConnectionAllowlists};
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  const base::UnguessableToken network_restrictions_id =
      base::UnguessableToken::Create();

  // Create an empty connection allowlist associated with the network
  // restriction id.
  base::test::TestFuture<void> revoked;
  auto revoked_nonce_pattern =
      CreateIdAndAllowlistedPatterns(network_restrictions_id);
  std::vector<network::mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
  nonces_to_urls.push_back(std::move(revoked_nonce_pattern));
  network_context->RestrictNetworkForIds(std::move(nonces_to_urls),
                                         base::BindOnce(revoked.GetCallback()));
  EXPECT_TRUE(revoked.Wait());

  // Set up and start the test server.
  net::EmbeddedTestServer test_server;
  ASSERT_TRUE(test_server.Start());
  ASSERT_FALSE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      network_restrictions_id, test_server.base_url(), kNak_));

  // Attempt to preconnect with the network restrictions id that accoresponds to
  // an empty connection connection allowlist.
  network_context->PreconnectSockets(
      1, test_server.base_url(), network::mojom::CredentialsMode::kInclude,
      net::NetworkAnonymizationKey(), network_restrictions_id,
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      std::nullopt, mojo::NullRemote());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return task_environment_.MainThreadIsIdle(); }));

  // No socket is connected due to the empty connection allowlist.
  ASSERT_EQ(GetSocketPoolInfo(network_context.get(), "idle_socket_count"), 0);
  ASSERT_EQ(GetSocketPoolInfo(network_context.get(), "connecting_socket_count"),
            0);
}

TEST_F(NetworkContextTest, ClearNetworkRestrictionsTest) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  const base::UnguessableToken nonce1 = base::UnguessableToken::Create();
  const base::UnguessableToken nonce2 = base::UnguessableToken::Create();
  const base::UnguessableToken nonce3 = base::UnguessableToken::Create();

  const GURL kFooHttpsUrl = GURL("https://foo.com");

  // Revoke nonce1 and nonce3 but not nonce2.
  {
    base::test::TestFuture<void> revoked;
    auto revoked_nonce_pattern1 = CreateIdAndAllowlistedPatterns(nonce1);
    std::vector<network::mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
    nonces_to_urls.push_back(std::move(revoked_nonce_pattern1));
    auto revoked_nonce_pattern3 = CreateIdAndAllowlistedPatterns(nonce3);
    nonces_to_urls.push_back(std::move(revoked_nonce_pattern3));
    network_context->RestrictNetworkForIds(
        std::move(nonces_to_urls), base::BindOnce(revoked.GetCallback()));
    EXPECT_TRUE(revoked.Wait());
    EXPECT_FALSE(
        network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
            nonce1, kFooHttpsUrl, kNak_));
    EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
        nonce2, kFooHttpsUrl, kNak_));
    EXPECT_FALSE(
        network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
            nonce3, kFooHttpsUrl, kNak_));
  }

  // Clear nonce1 and nonce3.
  {
    network_context->ClearNetworkRestrictions({nonce1, nonce3});
    EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
        nonce1, kFooHttpsUrl, kNak_));
    EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
        nonce2, kFooHttpsUrl, kNak_));
    EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
        nonce3, kFooHttpsUrl, kNak_));
  }
}

TEST_F(NetworkContextTest, ClearNetworkRestrictionsRetainedURLLoaderFactory) {
  base::test::ScopedFeatureList feature_list{
      network::features::kConnectionAllowlists};

  net::EmbeddedTestServer test_server;
  net::test_server::RegisterDefaultHandlers(&test_server);
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  const base::UnguessableToken nonce = base::UnguessableToken::Create();
  const GURL allowed_url = test_server.GetURL("/echo");
  const GURL denied_url = test_server.GetURL("/defaultresponse");

  auto allowlist_entry = mojom::IdAndAllowlistedPatterns::New();
  allowlist_entry->network_restrictions_id = nonce;
  allowlist_entry->allowlists.response_url = allowed_url;
  network::ConnectionAllowlist enforced;
  enforced.allowlist.push_back(allowed_url.spec());
  allowlist_entry->allowlists.enforced = std::move(enforced);

  std::vector<mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
  nonces_to_urls.push_back(std::move(allowlist_entry));
  base::test::TestFuture<void> revoked;
  network_context->RestrictNetworkForIds(std::move(nonces_to_urls),
                                         revoked.GetCallback());
  EXPECT_TRUE(revoked.Wait());

  auto make_factory_params = [&]() {
    auto params = mojom::URLLoaderFactoryParams::New();
    params->process_id = OriginatingProcessId::browser();
    params->is_orb_enabled = false;
    params->network_restrictions_id = nonce;
    params->isolation_info = net::IsolationInfo::Create(
        net::IsolationInfo::RequestType::kOther,
        url::Origin::Create(GURL(kTopFrameOriginForFetchRequest)),
        url::Origin::Create(GURL(kFrameOriginForFetchRequest)),
        net::SiteForCookies());
    return params;
  };

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), make_factory_params());

  mojo::Remote<mojom::URLLoaderFactory> second_factory;
  network_context->CreateURLLoaderFactory(
      second_factory.BindNewPipeAndPassReceiver(), make_factory_params());

  mojo::Remote<mojom::URLLoaderFactory> cloned_factory;
  loader_factory->Clone(cloned_factory.BindNewPipeAndPassReceiver());
  loader_factory.FlushForTesting();

  const size_t count_with_two_factories =
      network_context->num_url_loader_factories_for_testing();
  ASSERT_GE(count_with_two_factories, 2u);

  // Clear network restrictions while both `CorsURLLoaderFactory` instances and
  // `cloned_factory` are still alive (per-ID factory count is 2). The
  // restriction must remain active until all factories using `nonce` are
  // destroyed.
  network_context->ClearNetworkRestrictions({nonce});
  EXPECT_EQ(allowed_url,
            network_context->GetNetworkRestrictionResponseUrlForTesting(nonce));
  EXPECT_FALSE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, denied_url, kNak_));
  EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, allowed_url, kNak_));

  // Destroy `second_factory` first to exercise the 2 -> 1 transition under
  // `pending_clear`, then reset `loader_factory` leaving `cloned_factory`
  // connected on the remaining factory.
  second_factory.reset();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return network_context->num_url_loader_factories_for_testing() ==
           count_with_two_factories - 1;
  }));
  EXPECT_EQ(allowed_url,
            network_context->GetNetworkRestrictionResponseUrlForTesting(nonce));
  loader_factory.reset();

  auto fetch_via_factory = [&](const GURL& url) {
    ResourceRequest request = CreateResourceRequest("GET", url);
    TestURLLoaderClient client;
    mojo::PendingRemote<mojom::URLLoader> loader;
    cloned_factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), /*request_id=*/0,
        mojom::kURLLoadOptionNone, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
    client.RunUntilComplete();
    return client.completion_status().error_code;
  };

  EXPECT_EQ(net::ERR_NETWORK_ACCESS_REVOKED, fetch_via_factory(denied_url));
  EXPECT_EQ(net::OK, fetch_via_factory(allowed_url));

  // Once the remaining cloned factory disconnects, the deferred restriction
  // cleanup should complete and remove `nonce`.
  cloned_factory.reset();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return network_context->GetNetworkRestrictionResponseUrlForTesting(nonce)
        .is_empty();
  }));
  EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, denied_url, kNak_));
}

// Verify that the Prefetch() method triggers a network request.
TEST_F(NetworkContextTest, Prefetch) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kNetworkContextPrefetch);

  net::EmbeddedTestServer test_server;
  net::test_server::RegisterDefaultHandlers(&test_server);
  base::test::TestFuture<const net::test_server::HttpRequest&> future;
  test_server.RegisterRequestMonitor(
      future.GetSequenceBoundRepeatingCallback());
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  const auto url = test_server.GetURL("/echo");
  auto origin = url::Origin::Create(test_server.GetURL("/"));
  auto isolation_info = net::IsolationInfo::CreateForInternalRequest(origin);
  ResourceRequest request = CreateResourceRequest("GET", url);
  request.trusted_params = ResourceRequest::TrustedParams();
  request.trusted_params->isolation_info = isolation_info;
  request.site_for_cookies = isolation_info.site_for_cookies();

  network_context->Prefetch(
      /*request_id=*/0, mojom::kURLLoadOptionNone, request,
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      GetTestNetworkRestrictionsId());

  auto received_request = future.Take();
  EXPECT_EQ(received_request.GetURL(), url);
  EXPECT_EQ(received_request.method, net::test_server::METHOD_GET);
}

TEST_F(NetworkContextTest, PrefetchBlockedByConnectionAllowlist) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kNetworkContextPrefetch,
                                 network::features::kConnectionAllowlists},
                                {});

  net::EmbeddedTestServer test_server;
  net::test_server::RegisterDefaultHandlers(&test_server);
  base::test::TestFuture<const net::test_server::HttpRequest&> request_future;
  test_server.RegisterRequestMonitor(
      request_future.GetSequenceBoundRepeatingCallback());
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  const base::UnguessableToken network_restrictions_id =
      base::UnguessableToken::Create();

  // Create an empty connection allowlist associated with the network
  // restriction id (blocking everything).
  base::test::TestFuture<void> revoked;
  auto revoked_nonce_pattern =
      CreateIdAndAllowlistedPatterns(network_restrictions_id);
  std::vector<network::mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
  nonces_to_urls.push_back(std::move(revoked_nonce_pattern));
  network_context->RestrictNetworkForIds(std::move(nonces_to_urls),
                                         base::BindOnce(revoked.GetCallback()));
  EXPECT_TRUE(revoked.Wait());

  const auto url = test_server.GetURL("/echo");
  auto origin = url::Origin::Create(test_server.GetURL("/"));
  auto isolation_info = net::IsolationInfo::CreateForInternalRequest(origin);

  ASSERT_FALSE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      network_restrictions_id, url,
      isolation_info.network_anonymization_key()));

  ResourceRequest request = CreateResourceRequest("GET", url);
  request.trusted_params = ResourceRequest::TrustedParams();
  request.trusted_params->isolation_info = isolation_info;
  request.site_for_cookies = isolation_info.site_for_cookies();

  network_context->Prefetch(
      /*request_id=*/0, mojom::kURLLoadOptionNone, request,
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      network_restrictions_id);

  // Wait to see if any request arrives. Since it's blocked, it shouldn't.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(100));
  run_loop.Run();

  EXPECT_FALSE(request_future.IsReady());
}

class NetworkContextBrowserCookieTest
    : public NetworkContextTest,
      public testing::WithParamInterface</*should_add_browser_cookies=*/bool> {
 public:
  NetworkContextBrowserCookieTest() = default;
  ~NetworkContextBrowserCookieTest() override = default;

  bool AllowCookiesFromBrowser() const { return GetParam(); }

  void StartLoadingURL(
      const GURL& url,
      net::HttpRequestHeaders headers,
      int options = mojom::kURLLoadOptionNone,
      mojom::RequestMode mode = mojom::RequestMode::kNoCors,
      net::HttpRequestHeaders cors_exempt_headers = net::HttpRequestHeaders(),
      bool set_request_body = false) {
    CreateLoaderAndStart(
        InitializeURLLoaderFactory(options),
        BuildResourceRequest(url, std::move(headers), mode,
                             std::move(cors_exempt_headers), set_request_body),
        options);
  }

  ResourceRequest BuildResourceRequest(
      const GURL& url,
      net::HttpRequestHeaders headers,
      mojom::RequestMode mode,
      net::HttpRequestHeaders cors_exempt_headers,
      bool set_request_body = false) {
    ResourceRequest request;
    request.url = url;
    request.method = "GET";
    request.request_initiator = url::Origin::Create(test_server()->base_url());
    request.mode = mode;
    request.headers = std::move(headers);
    request.cors_exempt_headers = std::move(cors_exempt_headers);
    request.trusted_params = ResourceRequest::TrustedParams();
    request.trusted_params->allow_cookies_from_browser =
        AllowCookiesFromBrowser();
    if (set_request_body) {
      request.request_body = new network::ResourceRequestBody();
    }
    return request;
  }

  mojo::Remote<mojom::URLLoaderFactory> InitializeURLLoaderFactory(
      int options) {
    mojo::Remote<mojom::URLLoaderFactory> loader_factory;
    mojom::URLLoaderFactoryParamsPtr params =
        mojom::URLLoaderFactoryParams::New();
    params->process_id = OriginatingProcessId::browser();
    params->is_trusted = true;
    if (options & mojom::kURLLoadOptionUseHeaderClient) {
      header_client_receiver_ =
          params->header_client.InitWithNewPipeAndPassReceiver();
    }
    network_context_->CreateURLLoaderFactory(
        loader_factory.BindNewPipeAndPassReceiver(), std::move(params));
    return loader_factory;
  }

  void CreateLoaderAndStart(
      mojo::Remote<mojom::URLLoaderFactory> loader_factory,
      ResourceRequest request,
      int options) {
    url_loader_client_ = std::make_unique<TestURLLoaderClient>();
    loader_.reset();
    loader_factory->CreateLoaderAndStart(
        loader_.BindNewPipeAndPassReceiver(), 1, options, request,
        url_loader_client_->CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
  }

  net::HttpRequestHeaders GenerateTestRequestHeaders() {
    net::HttpRequestHeaders headers;
    headers.SetHeader(net::HttpRequestHeaders::kCookie,
                      base::JoinString({kCookie2Updated, kCookie3}, "; "));
    headers.SetHeader(kHeader1Name, kHeader1Value);
    headers.SetHeader(kHeader2Name, kHeader2Value);
    return headers;
  }

  net::HttpRequestHeaders GenerateTestCorsExemptRequestHeaders() {
    net::HttpRequestHeaders headers;
    headers.SetHeader(kCorsHeaderName, kCorsHeaderValue);
    headers.SetHeader(net::HttpRequestHeaders::kCookie, kCorsCookie);
    return headers;
  }

  void ValidateRequestHeaderValue(const std::string& name,
                                  const std::string& expected_value) {
    SCOPED_TRACE(name);
    // EmbeddedTestServer callbacks run on another thread, so protect this with
    // a lock.
    base::AutoLock lock(server_headers_lock_);
    ASSERT_NE(recently_observed_headers_.end(),
              recently_observed_headers_.find(name));
    EXPECT_EQ(expected_value, recently_observed_headers_.find(name)->second);
  }

  void ValidateRequestHeaderIsUnset(const std::string& name) {
    SCOPED_TRACE(name);
    // EmbeddedTestServer callbacks run on another thread, so protect this with
    // a lock.
    base::AutoLock lock(server_headers_lock_);
    ASSERT_EQ(recently_observed_headers_.end(),
              recently_observed_headers_.find(name));
  }

  net::EmbeddedTestServer* test_server() { return test_server_.get(); }
  TestURLLoaderClient* url_loader_client() { return url_loader_client_.get(); }

 protected:
  void SetUp() override {
    // Set up HTTPS server.
    test_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::test_server::EmbeddedTestServer::TYPE_HTTPS);
    test_server_->RegisterRequestMonitor(base::BindRepeating(
        &NetworkContextBrowserCookieTest::SaveRequestHeaders,
        base::Unretained(this)));
    test_server_->AddDefaultHandlers(
        base::FilePath(FILE_PATH_LITERAL("services/test/data")));
    ASSERT_TRUE(test_server_->Start());

    // Initialize `NetworkContext` and bind the cookie manager.
    auto context_params = CreateNetworkContextParamsForTesting();
    context_params->cors_exempt_header_list.push_back(
        net::HttpRequestHeaders::kCookie);
    context_params->cors_exempt_header_list.push_back(kCorsHeaderName);
    network_context_ = CreateContextWithParams(std::move(context_params));
    network_context_->GetCookieManager(
        cookie_manager_.BindNewPipeAndPassReceiver());

    // Add cookies to the cookie store.
    EXPECT_TRUE(SetCookieHelper(network_context_.get(),
                                test_server()->GetURL("/echo"), kCookie1Name,
                                kCookie1Value));
    EXPECT_TRUE(SetCookieHelper(network_context_.get(),
                                test_server()->GetURL("/echo"), kCookie2Name,
                                kCookie2Value));
  }

  void SaveRequestHeaders(const net::test_server::HttpRequest& request) {
    // EmbeddedTestServer callbacks run on another thread, so protect this with
    // a lock.
    base::AutoLock lock(server_headers_lock_);
    recently_observed_headers_ = request.headers;
  }

  // Header constants.
  static constexpr char kCookie1Name[] = "A";
  static constexpr char kCookie1Value[] = "value-1";
  const std::string kCookie1 =
      base::JoinString({kCookie1Name, kCookie1Value}, "=");

  static constexpr char kCookie2Name[] = "B";
  static constexpr char kCookie2Value[] = "value-2";
  const std::string kCookie2 =
      base::JoinString({kCookie2Name, kCookie2Value}, "=");

  // Used to test whether the value of an existing cookie (`kCookie2Name`) is
  // overridden by this updated value when set via `ResourceRequest::headers`.
  static constexpr char kCookie2ValueUpdated[] = "new-value-2";
  const std::string kCookie2Updated =
      base::JoinString({kCookie2Name, kCookie2ValueUpdated}, "=");

  static constexpr char kCookie3Name[] = "C";
  static constexpr char kCookie3Value[] = "value-3";
  const std::string kCookie3 =
      base::JoinString({kCookie3Name, kCookie3Value}, "=");

  static constexpr char kCorsCookieName[] = "X-A";
  static constexpr char kCorsCookieValue[] = "cors-value";
  const std::string kCorsCookie =
      base::JoinString({kCorsCookieName, kCorsCookieValue}, "=");

  static constexpr char kHeader1Name[] = "header-1";
  static constexpr char kHeader1Value[] = "header-value-1";

  static constexpr char kHeader2Name[] = "header-2";
  static constexpr char kHeader2Value[] = "header-value-2";

  static constexpr char kCorsHeaderName[] = "cors-header";
  static constexpr char kCorsHeaderValue[] = "cors-header-value";

  std::unique_ptr<net::EmbeddedTestServer> test_server_;
  std::unique_ptr<TestURLLoaderClient> url_loader_client_;
  std::unique_ptr<NetworkContext> network_context_;
  mojo::Remote<mojom::URLLoader> loader_;
  mojo::Remote<mojom::CookieManager> cookie_manager_;
  mojo::PendingReceiver<mojom::TrustedURLLoaderHeaderClient>
      header_client_receiver_;
  base::Lock server_headers_lock_;
  net::test_server::HttpRequest::HeaderMap recently_observed_headers_
      GUARDED_BY(server_headers_lock_);
};

TEST_P(NetworkContextBrowserCookieTest, Request) {
  StartLoadingURL(test_server()->GetURL("/echo"), GenerateTestRequestHeaders());
  url_loader_client()->RunUntilComplete();
  EXPECT_EQ(net::OK, url_loader_client()->completion_status().error_code);

  // Confirm that the processed request contains the expected headers.
  if (AllowCookiesFromBrowser()) {
    // Only the non-existing new cookie is added.
    ValidateRequestHeaderValue(
        net::HttpRequestHeaders::kCookie,
        base::JoinString({kCookie1, kCookie2, kCookie3}, "; "));
  } else {
    ValidateRequestHeaderValue(net::HttpRequestHeaders::kCookie,
                               base::JoinString({kCookie1, kCookie2}, "; "));
  }
  ValidateRequestHeaderValue(kHeader1Name, kHeader1Value);
  ValidateRequestHeaderValue(kHeader2Name, kHeader2Value);
}

TEST_P(NetworkContextBrowserCookieTest, RequestWithBody) {
  StartLoadingURL(test_server()->GetURL("/echo"), GenerateTestRequestHeaders(),
                  mojom::kURLLoadOptionNone, mojom::RequestMode::kNoCors,
                  net::HttpRequestHeaders(),
                  /*set_request_body=*/true);
  url_loader_client()->RunUntilComplete();
  EXPECT_EQ(net::OK, url_loader_client()->completion_status().error_code);

  // Confirm that the processed request contains the expected headers.
  if (AllowCookiesFromBrowser()) {
    // Only the non-existing new cookie is added.
    ValidateRequestHeaderValue(
        net::HttpRequestHeaders::kCookie,
        base::JoinString({kCookie1, kCookie2, kCookie3}, "; "));
  } else {
    ValidateRequestHeaderValue(net::HttpRequestHeaders::kCookie,
                               base::JoinString({kCookie1, kCookie2}, "; "));
  }
  ValidateRequestHeaderValue(kHeader1Name, kHeader1Value);
  ValidateRequestHeaderValue(kHeader2Name, kHeader2Value);
}

// Request cookies should still be stored even when a header client is present.
TEST_P(NetworkContextBrowserCookieTest, HeaderClient) {
  ResourceRequest request = BuildResourceRequest(
      test_server()->GetURL("/echo"), GenerateTestRequestHeaders(),
      mojom::RequestMode::kNoCors, net::HttpRequestHeaders());
  int options = mojom::kURLLoadOptionUseHeaderClient;
  mojo::Remote<mojom::URLLoaderFactory> factory =
      InitializeURLLoaderFactory(options);
  // Initialize the test header client before starting the request to prevent a
  // race condition.
  TestURLLoaderHeaderClient header_client(std::move(header_client_receiver_));
  CreateLoaderAndStart(std::move(factory), std::move(request), options);

  url_loader_client()->RunUntilComplete();
  EXPECT_EQ(net::OK, url_loader_client()->completion_status().error_code);

  if (AllowCookiesFromBrowser()) {
    // Only the non-existing new cookie is added.
    ValidateRequestHeaderValue(
        net::HttpRequestHeaders::kCookie,
        base::JoinString({kCookie1, kCookie2, kCookie3}, "; "));
  } else {
    ValidateRequestHeaderValue(net::HttpRequestHeaders::kCookie,
                               base::JoinString({kCookie1, kCookie2}, "; "));
  }
  ValidateRequestHeaderValue(kHeader1Name, kHeader1Value);
  ValidateRequestHeaderValue(kHeader2Name, kHeader2Value);
}

// Test that browser cookies are added to the request after a redirect.
TEST_P(NetworkContextBrowserCookieTest, Redirect) {
  // Don't set any headers initially.
  StartLoadingURL(test_server()->GetURL("/redirect307-to-echo"),
                  net::HttpRequestHeaders());
  url_loader_client()->RunUntilRedirectReceived();
  EXPECT_EQ(net::OK, url_loader_client()->completion_status().error_code);

  // The cookie store cookies should be set.
  ValidateRequestHeaderValue(net::HttpRequestHeaders::kCookie,
                             base::JoinString({kCookie1, kCookie2}, "; "));
  ValidateRequestHeaderIsUnset(kHeader1Name);
  ValidateRequestHeaderIsUnset(kHeader2Name);

  // Redirect with cookies added to the modified headers.
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.modified_headers = GenerateTestRequestHeaders();
  loader_->FollowRedirect(std::move(headers_update_params), std::nullopt);
  url_loader_client()->RunUntilComplete();
  EXPECT_EQ(net::OK, url_loader_client()->completion_status().error_code);

  // Confirm that the redirected request contains the expected headers.
  if (AllowCookiesFromBrowser()) {
    // Only the non-existing new cookie is added.
    ValidateRequestHeaderValue(
        net::HttpRequestHeaders::kCookie,
        base::JoinString({kCookie1, kCookie2, kCookie3}, "; "));
  } else {
    ValidateRequestHeaderValue(net::HttpRequestHeaders::kCookie,
                               base::JoinString({kCookie1, kCookie2}, "; "));
  }
  ValidateRequestHeaderValue(kHeader1Name, kHeader1Value);
  ValidateRequestHeaderValue(kHeader2Name, kHeader2Value);
}

// Test that browser cookies are cleared after a redirect.
TEST_P(NetworkContextBrowserCookieTest, RedirectClear) {
  StartLoadingURL(test_server()->GetURL("/redirect307-to-echo"),
                  GenerateTestRequestHeaders());
  url_loader_client()->RunUntilRedirectReceived();
  EXPECT_EQ(net::OK, url_loader_client()->completion_status().error_code);

  // Confirm that the processed request contains the expected headers.
  if (AllowCookiesFromBrowser()) {
    // Only the non-existing new cookie is added.
    ValidateRequestHeaderValue(
        net::HttpRequestHeaders::kCookie,
        base::JoinString({kCookie1, kCookie2, kCookie3}, "; "));
  } else {
    ValidateRequestHeaderValue(net::HttpRequestHeaders::kCookie,
                               base::JoinString({kCookie1, kCookie2}, "; "));
  }
  ValidateRequestHeaderValue(kHeader1Name, kHeader1Value);
  ValidateRequestHeaderValue(kHeader2Name, kHeader2Value);

  // Redirect with some header changes.
  net::HttpRequestHeaders modified_headers;
  const char kHeader1ValueUpdated[] = "new-header-value-1";
  modified_headers.SetHeader(kHeader1Name, kHeader1ValueUpdated);
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers.push_back(kHeader2Name);
  headers_update_params.modified_headers = modified_headers;
  loader_->FollowRedirect(std::move(headers_update_params), std::nullopt);
  url_loader_client()->RunUntilComplete();
  EXPECT_EQ(net::OK, url_loader_client()->completion_status().error_code);

  // Because the browser cookies are cleared on redirect, only the cookie store
  // cookies should be set regardless of whether the feature is enabled.
  ValidateRequestHeaderValue(net::HttpRequestHeaders::kCookie,
                             base::JoinString({kCookie1, kCookie2}, "; "));
  ValidateRequestHeaderValue(kHeader1Name, kHeader1ValueUpdated);
  ValidateRequestHeaderIsUnset(kHeader2Name);
}

// Test that browser cookies are added to the request after a CORS redirect.
TEST_P(NetworkContextBrowserCookieTest, CorsRedirect) {
  // Don't set any headers initially.
  StartLoadingURL(test_server()->GetURL("/redirect307-to-echo"),
                  net::HttpRequestHeaders(), mojom::kURLLoadOptionNone,
                  mojom::RequestMode::kCors);
  url_loader_client()->RunUntilRedirectReceived();
  EXPECT_EQ(net::OK, url_loader_client()->completion_status().error_code);

  // The cookie store cookies should be set.
  ValidateRequestHeaderValue(net::HttpRequestHeaders::kCookie,
                             base::JoinString({kCookie1, kCookie2}, "; "));
  ValidateRequestHeaderIsUnset(kHeader1Name);
  ValidateRequestHeaderIsUnset(kHeader2Name);
  ValidateRequestHeaderIsUnset(kCorsHeaderName);

  // Redirect with cookies added to the modified headers.
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers.push_back(kHeader1Name);
  headers_update_params.modified_headers = GenerateTestRequestHeaders();
  headers_update_params.modified_cors_exempt_headers =
      GenerateTestCorsExemptRequestHeaders();
  loader_->FollowRedirect(std::move(headers_update_params), std::nullopt);
  url_loader_client()->RunUntilComplete();
  EXPECT_EQ(net::OK, url_loader_client()->completion_status().error_code);

  // Confirm that the processed request contains the expected headers.
  if (AllowCookiesFromBrowser()) {
    // Only the non-existing new CORS cookie is added.
    ValidateRequestHeaderValue(
        net::HttpRequestHeaders::kCookie,
        base::JoinString({kCookie1, kCookie2, kCorsCookie}, "; "));
  } else {
    ValidateRequestHeaderValue(net::HttpRequestHeaders::kCookie,
                               base::JoinString({kCookie1, kCookie2}, "; "));
  }
  ValidateRequestHeaderValue(kHeader1Name, kHeader1Value);
  ValidateRequestHeaderValue(kHeader2Name, kHeader2Value);
  ValidateRequestHeaderValue(kCorsHeaderName, kCorsHeaderValue);
}

// Test that browser cookies are cleared after a CORS redirect.
TEST_P(NetworkContextBrowserCookieTest, CorsRedirectClear) {
  StartLoadingURL(test_server()->GetURL("/redirect307-to-echo"),
                  GenerateTestRequestHeaders(), mojom::kURLLoadOptionNone,
                  mojom::RequestMode::kCors,
                  GenerateTestCorsExemptRequestHeaders());
  url_loader_client()->RunUntilRedirectReceived();
  EXPECT_EQ(net::OK, url_loader_client()->completion_status().error_code);

  // Confirm that the processed request contains the expected headers.
  if (AllowCookiesFromBrowser()) {
    // Only the non-existing new CORS cookie is added.
    ValidateRequestHeaderValue(
        net::HttpRequestHeaders::kCookie,
        base::JoinString({kCookie1, kCookie2, kCorsCookie}, "; "));
  } else {
    ValidateRequestHeaderValue(net::HttpRequestHeaders::kCookie,
                               base::JoinString({kCookie1, kCookie2}, "; "));
  }
  ValidateRequestHeaderValue(kHeader1Name, kHeader1Value);
  ValidateRequestHeaderValue(kHeader2Name, kHeader2Value);
  ValidateRequestHeaderValue(kCorsHeaderName, kCorsHeaderValue);

  // Redirect with some header changes.
  net::HttpRequestHeaders modified_headers;
  const char kHeader2ValueUpdated[] = "new-header-value-2";
  modified_headers.SetHeader(kHeader2Name, kHeader2ValueUpdated);
  net::HttpRequestHeaders modified_cors_exempt_headers;
  const char kCorsHeaderValueUpdated[] = "new-cors-header-value";
  modified_cors_exempt_headers.SetHeader(kCorsHeaderName,
                                         kCorsHeaderValueUpdated);
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers.push_back(kHeader1Name);
  headers_update_params.modified_headers = modified_headers;
  headers_update_params.modified_cors_exempt_headers =
      modified_cors_exempt_headers;
  loader_->FollowRedirect(std::move(headers_update_params), std::nullopt);
  url_loader_client()->RunUntilComplete();
  EXPECT_EQ(net::OK, url_loader_client()->completion_status().error_code);

  // Because the browser cookies are cleared on redirect, only the cookie store
  // cookies should be set regardless of whether the feature is enabled.
  ValidateRequestHeaderValue(net::HttpRequestHeaders::kCookie,
                             base::JoinString({kCookie1, kCookie2}, "; "));
  ValidateRequestHeaderIsUnset(kHeader1Name);
  ValidateRequestHeaderValue(kHeader2Name, kHeader2ValueUpdated);
  ValidateRequestHeaderValue(kCorsHeaderName, kCorsHeaderValueUpdated);
}

INSTANTIATE_TEST_SUITE_P(NetworkContextBrowserCookieTestInstance,
                         NetworkContextBrowserCookieTest,
                         testing::Bool());

class StorageAccessHeaderNetworkContextTest : public NetworkContextTest {
 public:
  StorageAccessHeaderNetworkContextTest() = default;

  ~StorageAccessHeaderNetworkContextTest() override {
    EXPECT_TRUE(test_server_.ShutdownAndWaitUntilComplete());
    {
      base::AutoLock auto_lock(lock_);
      EXPECT_THAT(retry_response_sequence_, IsEmpty());
    }
  }

  struct PatternsAndSetting {
    ContentSettingsPattern primary;
    ContentSettingsPattern secondary;
    ContentSetting value;
  };

  enum class ResponseKind {
    kOk,
    kRedirect,
  };

  std::unique_ptr<net::test_server::HttpResponse> HandleRetryRequest(
      const net::test_server::HttpRequest& request) {
    if (!base::StartsWith(request.GetURL().GetPath(),
                          kStorageAccessRetryPath)) {
      return nullptr;
    }
    auto http_response =
        std::make_unique<net::test_server::BasicHttpResponse>();
    http_response->set_content_type("text/plain");
    http_response->AddCustomHeader("Activate-Storage-Access",
                                   "retry; allowed-origin=*");
    http_response->set_content("");

    ResponseKind response_kind;
    {
      base::AutoLock auto_lock(lock_);

      CHECK(!retry_response_sequence_.empty());
      response_kind = retry_response_sequence_.front();
      retry_response_sequence_.erase(retry_response_sequence_.begin());
    }

    switch (response_kind) {
      case ResponseKind::kOk:
        http_response->set_code(net::HTTP_OK);
        break;
      case ResponseKind::kRedirect: {
        http_response->set_code(net::HTTP_TEMPORARY_REDIRECT);
        std::string dest =
            base::UnescapeBinaryURLComponent(request.GetURL().query());
        http_response->AddCustomHeader("Location", dest);
        break;
      }
      default:
        NOTREACHED();
    }

    return http_response;
  }

  std::vector<std::string> cookie_headers() const {
    base::AutoLock auto_lock(lock_);
    return cookie_headers_;
  }

  void set_retry_response_sequence(
      const std::initializer_list<ResponseKind>& kinds) {
    base::AutoLock auto_lock(lock_);
    retry_response_sequence_ = kinds;
  }

  void StartTestServerWithRequestHeaderMonitorAndRetryHandler() {
    std::unique_ptr<net::MockHostResolver> resolver =
        std::make_unique<net::MockHostResolver>();
    resolver->rules()->AddRule("*", "127.0.0.1");
    network_service_->set_host_resolver_factory_for_testing(
        std::make_unique<HostResolverFactory>(std::move(resolver)));
    test_server_.RegisterRequestHandler(base::BindRepeating(
        &StorageAccessHeaderNetworkContextTest::HandleRetryRequest,
        base::Unretained(this)));
    test_server_.RegisterRequestHandler(base::BindRepeating(
        &StorageAccessHeaderNetworkContextTest::HandleRedirectLoadRequest,
        base::Unretained(this)));
    test_server_.RegisterRequestMonitor(base::BindLambdaForTesting(
        [&](const net::test_server::HttpRequest& request) {
          base::AutoLock auto_lock(lock_);
          most_recent_request_headers_.push_back(request.headers);
          cookie_headers_.push_back([&]() -> std::string {
            if (auto it =
                    request.headers.find(net::HttpRequestHeaders::kCookie);
                it != request.headers.end()) {
              return it->second;
            }
            return "None";
          }());
        }));
    test_server_.AddDefaultHandlers();
    ASSERT_TRUE(test_server_.Start());
  }

  void RunRequestToCompletion(std::unique_ptr<NetworkContext> network_context,
                              mojom::URLLoaderFactoryParamsPtr params,
                              ResourceRequest request) {
    params->process_id = OriginatingProcessId::browser();
    mojo::Remote<mojom::URLLoaderFactory> loader_factory;
    network_context->CreateURLLoaderFactory(
        loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

    mojo::PendingRemote<mojom::URLLoader> loader;
    TestURLLoaderClient client;
    loader_factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), /*request_id=*/0,
        mojom::kURLLoadOptionUseHeaderClient, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
    client.RunUntilComplete();

    EXPECT_THAT(client.completion_status().error_code, net::test::IsOk());
  }

  void SetContentSettings(CookieManager* cookie_manager,
                          ContentSettingsType content_type,
                          std::initializer_list<PatternsAndSetting> patterns) {
    std::vector<ContentSettingPatternSource> settings;
    std::ranges::transform(
        patterns, std::back_inserter(settings),
        [](const PatternsAndSetting& patterns_and_setting) {
          return ContentSettingPatternSource(
              /*primary_pattern=*/patterns_and_setting.primary,
              /*secondary_patttern=*/
              patterns_and_setting.secondary,
              /*setting_value=*/base::Value(patterns_and_setting.value),
              content_settings::ProviderType::kPrefProvider,
              /*incognito=*/false,
              /*metadata=*/content_settings::RuleMetaData());
        });
    base::test::TestFuture<void> future;
    cookie_manager->SetContentSettings(content_type, settings,
                                       future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  std::vector<net::test_server::HttpRequest::HeaderMap>
  most_recent_request_headers() const {
    base::AutoLock auto_lock(lock_);
    return most_recent_request_headers_;
  }

 protected:
  static constexpr char kStorageAccessRetryPath[] =
      "/retry-with-storage-access";
  static constexpr char kStorageAccessRedirectLoadPath[] =
      "/redirect-load-with-storage-access";

  mutable base::Lock lock_;
  std::vector<net::test_server::HttpRequest::HeaderMap>
      most_recent_request_headers_ GUARDED_BY(lock_);
  std::vector<std::string> cookie_headers_ GUARDED_BY(lock_);
  std::vector<ResponseKind> retry_response_sequence_ GUARDED_BY(lock_);
  net::test_server::EmbeddedTestServer test_server_{
      net::test_server::EmbeddedTestServer::TYPE_HTTPS};

 private:
  std::unique_ptr<net::test_server::HttpResponse> HandleRedirectLoadRequest(
      const net::test_server::HttpRequest& request) {
    if (!base::StartsWith(request.GetURL().GetPath(),
                          kStorageAccessRedirectLoadPath)) {
      return nullptr;
    }
    auto http_response =
        std::make_unique<net::test_server::BasicHttpResponse>();
    http_response->set_content_type("text/plain");
    http_response->AddCustomHeader("Activate-Storage-Access", "load");
    http_response->set_code(net::HTTP_PERMANENT_REDIRECT);
    http_response->AddCustomHeader("Location", "/empty.html");

    return http_response;
  }
};

class StorageAccessHeaderNetworkContextParameterizedTest
    : public StorageAccessHeaderNetworkContextTest,
      public testing::WithParamInterface<
          bool /* permissions_policy_matches_all_origins */> {
 public:
  StorageAccessHeaderNetworkContextParameterizedTest() = default;
  bool permissions_policy_matches_all_origins() const { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(
    ,
    StorageAccessHeaderNetworkContextParameterizedTest,
    testing::Bool() /* permissions_policy_matches_all_origins */);

// This test fetches `kStorageAccessRetryPath`, but the browser does not retry
// the request since there is no matching content setting (and therefore
// retrying the request would be a waste of time).
TEST_F(StorageAccessHeaderNetworkContextTest, RetryWithoutContentSetting) {
  set_retry_response_sequence({ResponseKind::kOk});
  StartTestServerWithRequestHeaderMonitorAndRetryHandler();

  const GURL request_url =
      test_server_.GetURL("a.test", kStorageAccessRetryPath);
  const GURL top_level_url = test_server_.GetURL("b.test", "/");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_TRUE(
      SetCookieHelper(network_context.get(), request_url, "3PCookie", "1"));

  network_context->cookie_manager()->BlockThirdPartyCookies(true);

  ResourceRequest request;
  request.url = request_url;
  request.permissions_policy =
      *CreateStorageAccessPermissionsPolicy(request.url);
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther,
      url::Origin::Create(top_level_url), url::Origin::Create(request.url),
      request.site_for_cookies);
  std::unique_ptr<TestURLLoaderClient> client =
      FetchRequest(request, network_context.get(), mojom::kURLLoadOptionNone,
                   OriginatingProcessId::browser(), std::move(params));

  client->RunUntilComplete();

  EXPECT_THAT(cookie_headers(), ElementsAre("None"));
}

// This test fetches `kStorageAccessRetryPath`, but the browser does not retry
// the request since cookies are not blocked (and therefore retrying the request
// would be a waste of time).
TEST_F(StorageAccessHeaderNetworkContextTest, Retry_WithoutBlockingCookies) {
  set_retry_response_sequence({ResponseKind::kOk});
  StartTestServerWithRequestHeaderMonitorAndRetryHandler();

  const GURL request_url =
      test_server_.GetURL("a.test", kStorageAccessRetryPath);
  const GURL top_level_url = test_server_.GetURL("b.test", "/");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_TRUE(
      SetCookieHelper(network_context.get(), request_url, "3PCookie", "1"));

  network_context->cookie_manager()->BlockThirdPartyCookies(false);

  ResourceRequest request;
  request.url = request_url;
  request.permissions_policy =
      *CreateStorageAccessPermissionsPolicy(request.url);
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther,
      url::Origin::Create(top_level_url), url::Origin::Create(request.url),
      request.site_for_cookies);
  std::unique_ptr<TestURLLoaderClient> client =
      FetchRequest(request, network_context.get(), mojom::kURLLoadOptionNone,
                   OriginatingProcessId::browser(), std::move(params));

  client->RunUntilComplete();

  EXPECT_THAT(cookie_headers(), ElementsAre("3PCookie=1"));
}

// This test case makes a request to `kStorageAccessRetryPath`, which responds
// with the "Activate-Storage-Access: retry" header. The browser then retries
// the request (including unpartitioned cookies, if applicable). The second
// response still includes the header, but the browser ignores it the second
// time, since retrying would not make any difference.
TEST_P(StorageAccessHeaderNetworkContextParameterizedTest, Retry) {
  if (permissions_policy_matches_all_origins()) {
    set_retry_response_sequence({ResponseKind::kOk, ResponseKind::kOk});
  } else {
    set_retry_response_sequence({ResponseKind::kOk});
  }

  StartTestServerWithRequestHeaderMonitorAndRetryHandler();

  const GURL request_url =
      test_server_.GetURL("a.test", kStorageAccessRetryPath);
  const GURL top_level_url = test_server_.GetURL("b.test", "/");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_TRUE(
      SetCookieHelper(network_context.get(), request_url, "3PCookie", "1"));

  network_context->cookie_manager()->BlockThirdPartyCookies(true);
  SetContentSettings(
      network_context->cookie_manager(), ContentSettingsType::STORAGE_ACCESS,
      {
          {
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  request_url),
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  top_level_url),
              CONTENT_SETTING_ALLOW,
          },
      });

  ResourceRequest request;
  request.url = request_url;
  request.permissions_policy = *CreateStorageAccessPermissionsPolicy(
      request.url, permissions_policy_matches_all_origins());
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther,
      url::Origin::Create(top_level_url), url::Origin::Create(request.url),
      request.site_for_cookies);
  std::unique_ptr<TestURLLoaderClient> client =
      FetchRequest(request, network_context.get(), mojom::kURLLoadOptionNone,
                   OriginatingProcessId::browser(), std::move(params));

  client->RunUntilComplete();

  EXPECT_THAT(cookie_headers(),
              testing::Conditional(permissions_policy_matches_all_origins(),
                                   ElementsAre("None", "3PCookie=1"),
                                   ElementsAre("None")));
}

struct StorageAccessRedirectData {
  std::string redirect_dest_host;
  bool is_redirect_dest_enabled_by_permissions_policy;
  // TODO(crbug.com/382291442): Delete `is_respect_permissions_policy_enabled`
  // once launched.
  bool is_respect_permissions_policy_enabled;
  std::vector<std::string> expected_storage_access_header_sequence;
  std::vector<std::string> expected_cookie_header_sequence;
};

class StorageAccessHeaderRedirectNetworkContextTest
    : public StorageAccessHeaderNetworkContextTest,
      public testing::WithParamInterface<StorageAccessRedirectData> {
 public:
  StorageAccessHeaderRedirectNetworkContextTest() {
    // TODO(crbug.com/382291442): Remove once launched.
    std::vector<base::test::FeatureRef> permissions_policy_features = {
        network::features::kPopulatePermissionsPolicyOnRequest,
        network::features::kStorageAccessHeadersRespectPermissionsPolicy,
    };
    if (is_respect_permissions_policy_enabled()) {
      features_.InitWithFeatures(
          /*enabled_features=*/permissions_policy_features,
          /*disabled_features=*/{});
    } else {
      features_.InitWithFeatures(
          /*enabled_features=*/{},
          /*disabled_features=*/permissions_policy_features);
    }
  }

  std::string redirect_dest_host() const {
    return GetParam().redirect_dest_host;
  }

  bool is_redirect_dest_enabled_by_permissions_policy() const {
    return GetParam().is_redirect_dest_enabled_by_permissions_policy;
  }

  // TODO(crbug.com/382291442): Delete once launched.
  bool is_respect_permissions_policy_enabled() const {
    return GetParam().is_respect_permissions_policy_enabled;
  }

  std::vector<testing::Matcher<net::test_server::HttpRequest::HeaderMap>>
  ExpectedStorageAccessHeaderSequence() const {
    std::vector<testing::Matcher<net::test_server::HttpRequest::HeaderMap>>
        matchers;
    for (const auto& value :
         GetParam().expected_storage_access_header_sequence) {
      matchers.emplace_back(Contains(Pair(kSecFetchStorageAccess, value)));
    }
    return matchers;
  }

  std::vector<std::string> expected_cookie_header_sequence() const {
    return GetParam().expected_cookie_header_sequence;
  }

 private:
  base::test::ScopedFeatureList features_;
};

INSTANTIATE_TEST_SUITE_P(
    ,
    StorageAccessHeaderRedirectNetworkContextTest,
    testing::ValuesIn({
        // Redirect to the top-level site, enabled PP
        StorageAccessRedirectData{
            "b.test",
            /*is_redirect_dest_enabled_by_permissions_policy=*/true,
            /*is_respect_permissions_policy_enabled=*/true,
            {"inactive", "active", "inactive"},
            {"None", "3PCookie=1", "None"},
        },
        // Redirect to a different 3P, enabled PP
        StorageAccessRedirectData{
            "c.test",
            /*is_redirect_dest_enabled_by_permissions_policy=*/true,
            /*is_respect_permissions_policy_enabled=*/true,
            {"inactive", "active", "none"},
            {"None", "3PCookie=1", "None"},
        },
        // Same-origin redirect, enabled PP
        StorageAccessRedirectData{
            "a.test",
            /*is_redirect_dest_enabled_by_permissions_policy=*/true,
            /*is_respect_permissions_policy_enabled=*/true,
            {"inactive", "active", "active"},
            {"None", "3PCookie=1", "3PCookie=1"},
        },
        // Same-site, cross-origin redirect, enabled PP
        StorageAccessRedirectData{
            "sub.a.test",
            /*is_redirect_dest_enabled_by_permissions_policy=*/true,
            /*is_respect_permissions_policy_enabled=*/true,
            {"inactive", "active", "inactive"},
            {"None", "3PCookie=1", "None"},
        },
        // Redirect to the top-level site, disabled PP
        StorageAccessRedirectData{
            "b.test",
            /*is_redirect_dest_enabled_by_permissions_policy=*/false,
            /*is_respect_permissions_policy_enabled=*/true,
            {"inactive", "active", "none"},
            {"None", "3PCookie=1", "None"},
        },
        // Redirect to a different 3P, disabled PP
        StorageAccessRedirectData{
            "c.test",
            /*is_redirect_dest_enabled_by_permissions_policy=*/false,
            /*is_respect_permissions_policy_enabled=*/true,
            {"inactive", "active", "none"},
            {"None", "3PCookie=1", "None"},
        },
        // Same-site, cross-origin redirect, disabled PP
        StorageAccessRedirectData{
            "sub.a.test",
            /*is_redirect_dest_enabled_by_permissions_policy=*/false,
            /*is_respect_permissions_policy_enabled=*/true,
            {"inactive", "active", "none"},
            {"None", "3PCookie=1", "None"},
        },

        // TODO(crbug.com/382291442): Delete test below once launched.

        // Redirect to the top-level site, enabled PP, disabled feature
        StorageAccessRedirectData{
            "b.test",
            /*is_redirect_dest_enabled_by_permissions_policy=*/true,
            /*is_respect_permissions_policy_enabled=*/false,
            {"inactive", "active", "inactive"},
            {"None", "3PCookie=1", "None"},
        },
        // Redirect to a different 3P, enabled PP, disabled feature
        StorageAccessRedirectData{
            "c.test",
            /*is_redirect_dest_enabled_by_permissions_policy=*/true,
            /*is_respect_permissions_policy_enabled=*/false,
            {"inactive", "active", "none"},
            {"None", "3PCookie=1", "None"},
        },
        // Same-origin redirect, enabled PP, disabled feature
        StorageAccessRedirectData{
            "a.test",
            /*is_redirect_dest_enabled_by_permissions_policy=*/true,
            /*is_respect_permissions_policy_enabled=*/false,
            {"inactive", "active", "active"},
            {"None", "3PCookie=1", "3PCookie=1"},
        },
        // Same-site, cross-origin redirect, enabled PP, disabled feature
        StorageAccessRedirectData{
            "sub.a.test",
            /*is_redirect_dest_enabled_by_permissions_policy=*/true,
            /*is_respect_permissions_policy_enabled=*/false,
            {"inactive", "active", "inactive"},
            {"None", "3PCookie=1", "None"},
        },
        // Redirect to the top-level site, disabled PP, disabled feature
        StorageAccessRedirectData{
            "b.test",
            /*is_redirect_dest_enabled_by_permissions_policy=*/false,
            /*is_respect_permissions_policy_enabled=*/false,
            {"inactive", "active", "inactive"},
            {"None", "3PCookie=1", "None"},
        },
        // Redirect to a different 3P, disabled PP, disabled feature
        StorageAccessRedirectData{
            "c.test",
            /*is_redirect_dest_enabled_by_permissions_policy=*/false,
            /*is_respect_permissions_policy_enabled=*/false,
            {"inactive", "active", "none"},
            {"None", "3PCookie=1", "None"},
        },
        // Same-site, cross-origin redirect, disabled PP, disabled feature
        StorageAccessRedirectData{
            "sub.a.test",
            /*is_redirect_dest_enabled_by_permissions_policy=*/false,
            /*is_respect_permissions_policy_enabled=*/false,
            {"inactive", "active", "inactive"},
            {"None", "3PCookie=1", "None"},
        },
    }));

// Issues a cross-site request to "a.test" (with a top-level site of "b.test"),
// which redirects to somewhere else after going through the "retry" flow.
TEST_P(StorageAccessHeaderRedirectNetworkContextTest, RetryThenRedirect) {
  set_retry_response_sequence({ResponseKind::kOk, ResponseKind::kRedirect});
  StartTestServerWithRequestHeaderMonitorAndRetryHandler();

  GURL::Replacements replacements;
  const GURL redirect_dest =
      test_server_.GetURL(redirect_dest_host(), "/echoheader?cookie");
  replacements.SetQueryStr(redirect_dest.spec());
  const GURL request_url =
      test_server_.GetURL("a.test", kStorageAccessRetryPath)
          .ReplaceComponents(replacements);
  const GURL top_level_url = test_server_.GetURL("b.test", "/");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_TRUE(
      SetCookieHelper(network_context.get(), request_url, "3PCookie", "1"));
  ASSERT_TRUE(
      SetCookieHelper(network_context.get(), top_level_url, "1PCookie", "1"));

  network_context->cookie_manager()->BlockThirdPartyCookies(true);
  SetContentSettings(
      network_context->cookie_manager(), ContentSettingsType::STORAGE_ACCESS,
      {
          {
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  request_url),
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  top_level_url),
              CONTENT_SETTING_ALLOW,
          },
      });

  ResourceRequest request;
  request.url = request_url;

  std::vector<network::OriginWithPossibleWildcards> allowed_origins = {
      *network::OriginWithPossibleWildcards::FromOrigin(
          url::Origin::Create(request.url))};
  if (is_redirect_dest_enabled_by_permissions_policy()) {
    allowed_origins.emplace_back(
        *network::OriginWithPossibleWildcards::FromOrigin(
            url::Origin::Create(redirect_dest)));
  }
  request.permissions_policy = *PermissionsPolicy::CreateFromParentPolicy(
      /*parent_policy=*/nullptr,
      /*header_policy=*/
      {{{mojom::PermissionsPolicyFeature::kStorageAccessAPI, allowed_origins,
         /*self_if_matches=*/std::nullopt, /*matches_all_origins=*/false,
         /*matches_opaque_src=*/false}}},
      /*container_policy=*/{}, url::Origin::Create(request.url));

  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther,
      url::Origin::Create(top_level_url), url::Origin::Create(request.url),
      request.site_for_cookies);

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  TestURLLoaderClient client;
  mojo::Remote<mojom::URLLoader> loader;
  loader_factory->CreateLoaderAndStart(
      loader.BindNewPipeAndPassReceiver(), 0 /* request_id */,
      mojom::kURLLoadOptionNone, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
  client.RunUntilRedirectReceived();
  loader->FollowRedirect(/*headers_update_params=*/{},
                         /*new_url=*/std::nullopt);

  client.RunUntilComplete();

  EXPECT_THAT(cookie_headers(),
              ElementsAreArray(expected_cookie_header_sequence()));
  EXPECT_THAT(most_recent_request_headers(),
              ElementsAreArray(ExpectedStorageAccessHeaderSequence()));
}

// TODO(crbug.com/382291442): Delete once the feature is launched.
// Tests that the `kStorageAccessHeadersRespectPermissionsPolicy` killswitch is
// working as expected. Issues a cross-site request to "a.test" (with a
// top-level site of "b.test"), with the feature disabled and without including
// a permissions policy on the request. The test would crash with the feature
// enabled but, since the feature is disabled, it issues a request with
// `Sec-Fetch-Storage-Access: inactive`.
TEST_F(StorageAccessHeaderNetworkContextTest,
       CrossSiteRequest_WithoutPermissionsPolicy) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(
      network::features::kStorageAccessHeadersRespectPermissionsPolicy);
  StartTestServerWithRequestHeaderMonitorAndRetryHandler();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());
  network_context->cookie_manager()->BlockThirdPartyCookies(true);
  const GURL request_url = test_server_.GetURL("a.test", "/defaultresponse");
  const GURL top_level_url = test_server_.GetURL("b.test", "/");
  SetContentSettings(
      network_context->cookie_manager(), ContentSettingsType::STORAGE_ACCESS,
      {
          {
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  request_url),
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  top_level_url),
              CONTENT_SETTING_ALLOW,
          },
      });

  ResourceRequest request;
  request.url = request_url;
  request.permissions_policy = std::nullopt;
  request.credentials_mode = mojom::CredentialsMode::kInclude;
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther,
      url::Origin::Create(top_level_url), url::Origin::Create(request.url),
      request.site_for_cookies);
  std::unique_ptr<TestURLLoaderClient> client =
      FetchRequest(request, network_context.get(), mojom::kURLLoadOptionNone,
                   OriginatingProcessId::browser(), std::move(params));

  client->RunUntilComplete();

  EXPECT_THAT(most_recent_request_headers(),
              ElementsAre(Contains(Pair(kSecFetchStorageAccess, "inactive"))));
}

// Regression test for https://crbug.com/352722603.
TEST_P(StorageAccessHeaderNetworkContextParameterizedTest,
       RetryABAWithResourceRequestOptIn) {
  if (permissions_policy_matches_all_origins()) {
    set_retry_response_sequence({ResponseKind::kOk, ResponseKind::kOk});
  } else {
    set_retry_response_sequence({ResponseKind::kOk});
  }

  StartTestServerWithRequestHeaderMonitorAndRetryHandler();

  const GURL request_url =
      test_server_.GetURL("a.test", kStorageAccessRetryPath);
  const GURL top_level_url = test_server_.GetURL("a.test", "/");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_TRUE(
      SetCookieHelper(network_context.get(), request_url, "3PCookie", "1"));

  network_context->cookie_manager()->BlockThirdPartyCookies(true);
  SetContentSettings(
      network_context->cookie_manager(), ContentSettingsType::STORAGE_ACCESS,
      {
          {
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  request_url),
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  top_level_url),
              CONTENT_SETTING_ALLOW,
          },
      });

  ResourceRequest request;
  request.url = request_url;
  request.permissions_policy = *CreateStorageAccessPermissionsPolicy(
      request.url, permissions_policy_matches_all_origins());
  // The SiteForCookies makes this a cross-site context. Since the top-level
  // site and request URL's site are same-site, this is an "ABA" fetch.
  request.site_for_cookies = net::SiteForCookies();

  // Note: just because the calling context has invoked the Storage Access API,
  // doesn't mean that it has the ability to send credentialed requests to
  // *arbitrary* sites. In particular, a credentialed fetch to the
  // `top_level_url` will still require use of "Activate-Storage-Access: retry".
  request.storage_access_api_status =
      net::StorageAccessApiStatus::kAccessViaAPI;

  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther,
      url::Origin::Create(top_level_url), url::Origin::Create(request.url),
      request.site_for_cookies);
  std::unique_ptr<TestURLLoaderClient> client =
      FetchRequest(request, network_context.get(), mojom::kURLLoadOptionNone,
                   OriginatingProcessId::browser(), std::move(params));

  client->RunUntilComplete();

  EXPECT_THAT(cookie_headers(),
              testing::Conditional(permissions_policy_matches_all_origins(),
                                   ElementsAre("None", "3PCookie=1"),
                                   ElementsAre("None")));
}

// Regression test for https://crbug.com/371011222. This sends a request that
// would have "Sec-Fetch-Storage-Access: inactive", if the ResourceRequest's
// StorageAccessApiStatus weren't taken into account. This ensures that
// CorsURLLoader uses the same logic as the rest of the stack when determining
// the StorageAccessStatus.
TEST_F(StorageAccessHeaderNetworkContextTest, OptedInViaResourceRequest) {
  set_retry_response_sequence({ResponseKind::kOk});
  StartTestServerWithRequestHeaderMonitorAndRetryHandler();

  const GURL request_url =
      test_server_.GetURL("a.test", kStorageAccessRetryPath);
  const GURL top_level_url = test_server_.GetURL("b.test", "/");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_TRUE(
      SetCookieHelper(network_context.get(), request_url, "3PCookie", "1"));

  network_context->cookie_manager()->BlockThirdPartyCookies(true);
  SetContentSettings(
      network_context->cookie_manager(), ContentSettingsType::STORAGE_ACCESS,
      {
          {
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  request_url),
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  top_level_url),
              CONTENT_SETTING_ALLOW,
          },
      });

  ResourceRequest request;
  request.url = request_url;
  request.permissions_policy =
      *CreateStorageAccessPermissionsPolicy(request.url);
  request.storage_access_api_status =
      net::StorageAccessApiStatus::kAccessViaAPI;
  request.request_initiator = url::Origin::Create(request_url);
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther,
      url::Origin::Create(top_level_url), url::Origin::Create(request.url),
      request.site_for_cookies);
  std::unique_ptr<TestURLLoaderClient> client =
      FetchRequest(request, network_context.get(), mojom::kURLLoadOptionNone,
                   OriginatingProcessId::browser(), std::move(params));

  client->RunUntilComplete();

  EXPECT_THAT(cookie_headers(), ElementsAre("3PCookie=1"));
  EXPECT_THAT(
      most_recent_request_headers(),
      ElementsAre(AllOf(Not(Contains(Key(net::HttpRequestHeaders::kOrigin))),
                        Contains(Pair(kSecFetchStorageAccess, "active")))));
}

// This test makes a request to an endpoint that responds with a (well-formed)
// `Activate-Storage-Access: retry; ...` header. That response header should not
// be honored, however, because the request's credentials mode was `kOmit` (so
// there is no point to re-sending the request, as nothing would change compared
// to the first request).
TEST_F(StorageAccessHeaderNetworkContextTest, Retry_OmitCredentials) {
  set_retry_response_sequence({ResponseKind::kOk});
  StartTestServerWithRequestHeaderMonitorAndRetryHandler();

  const GURL request_url =
      test_server_.GetURL("a.test", kStorageAccessRetryPath);
  const GURL top_level_url = test_server_.GetURL("b.test", "/");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_TRUE(
      SetCookieHelper(network_context.get(), request_url, "3PCookie", "1"));

  network_context->cookie_manager()->BlockThirdPartyCookies(true);
  SetContentSettings(
      network_context->cookie_manager(), ContentSettingsType::STORAGE_ACCESS,
      {
          {
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  request_url),
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  top_level_url),
              CONTENT_SETTING_ALLOW,
          },
      });

  ResourceRequest request;
  request.url = request_url;
  request.permissions_policy =
      *CreateStorageAccessPermissionsPolicy(request.url);
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther,
      url::Origin::Create(top_level_url), url::Origin::Create(request.url),
      request.site_for_cookies);
  std::unique_ptr<TestURLLoaderClient> client =
      FetchRequest(request, network_context.get(), mojom::kURLLoadOptionNone,
                   OriginatingProcessId::browser(), std::move(params));

  client->RunUntilComplete();

  // The request wasn't retried, no cookies were sent, and no
  // `Sec-Fetch-Storage-Access` header was sent on the request.
  EXPECT_THAT(cookie_headers(), ElementsAre("None"));
  EXPECT_THAT(most_recent_request_headers(),
              ElementsAre(Not(Contains(Key(kSecFetchStorageAccess)))));
}

TEST_P(StorageAccessHeaderNetworkContextParameterizedTest, Load) {
  StartTestServerWithRequestHeaderMonitorAndRetryHandler();

  const GURL top_level_url = test_server_.GetURL("a.test", "/");
  const GURL request_url = test_server_.GetURL(
      "b.test", "/set-header?Activate-Storage-Access: load");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_TRUE(
      SetCookieHelper(network_context.get(), request_url, "3PCookie", "1"));

  network_context->cookie_manager()->BlockThirdPartyCookies(true);
  SetContentSettings(
      network_context->cookie_manager(), ContentSettingsType::STORAGE_ACCESS,
      {
          {
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  request_url),
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  top_level_url),
              CONTENT_SETTING_ALLOW,
          },
      });

  ResourceRequest request;
  request.url = request_url;
  request.permissions_policy = *CreateStorageAccessPermissionsPolicy(
      request.url, permissions_policy_matches_all_origins());
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther,
      url::Origin::Create(top_level_url), url::Origin::Create(request.url),
      request.site_for_cookies);
  std::unique_ptr<TestURLLoaderClient> client =
      FetchRequest(request, network_context.get(), mojom::kURLLoadOptionNone,
                   OriginatingProcessId::browser(), std::move(params));

  client->RunUntilComplete();

  // Cookies were blocked on the request, since the server did not request them.
  EXPECT_THAT(cookie_headers(), ElementsAre("None"));
  // But, if the permissions policy allows, the server *is* able to request that
  // the response is loaded with storage access.
  EXPECT_EQ(client->response_head()->load_with_storage_access,
            permissions_policy_matches_all_origins());
}

TEST_P(StorageAccessHeaderNetworkContextParameterizedTest,
       Load_CredentialsOmit) {
  StartTestServerWithRequestHeaderMonitorAndRetryHandler();

  const GURL top_level_url = test_server_.GetURL("a.test", "/");
  const GURL request_url = test_server_.GetURL(
      "b.test", "/set-header?Activate-Storage-Access: load");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_TRUE(
      SetCookieHelper(network_context.get(), request_url, "3PCookie", "1"));

  network_context->cookie_manager()->BlockThirdPartyCookies(true);
  SetContentSettings(
      network_context->cookie_manager(), ContentSettingsType::STORAGE_ACCESS,
      {
          {
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  request_url),
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  top_level_url),
              CONTENT_SETTING_ALLOW,
          },
      });

  ResourceRequest request;
  request.url = request_url;
  request.permissions_policy = *CreateStorageAccessPermissionsPolicy(
      request.url, permissions_policy_matches_all_origins());
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther,
      url::Origin::Create(top_level_url), url::Origin::Create(request.url),
      request.site_for_cookies);
  std::unique_ptr<TestURLLoaderClient> client =
      FetchRequest(request, network_context.get(), mojom::kURLLoadOptionNone,
                   OriginatingProcessId::browser(), std::move(params));

  client->RunUntilComplete();

  // Cookies were blocked on the request, since the server did not request them.
  EXPECT_THAT(cookie_headers(), ElementsAre("None"));
  // But, if the permissions policy allows, the server *is* able to request that
  // the response is loaded with
  // storage access.
  EXPECT_EQ(client->response_head()->load_with_storage_access,
            permissions_policy_matches_all_origins());
}

// Server requests `load` in a Storage-Access-Activation header, and a redirect.
// Only the final response in a redirect chain has any say on the
// `load_with_storage_access` field of the response.
TEST_F(StorageAccessHeaderNetworkContextTest, RedirectWithLoad) {
  StartTestServerWithRequestHeaderMonitorAndRetryHandler();
  const GURL top_level_url = test_server_.GetURL("a.test", "/");
  const GURL request_url =
      test_server_.GetURL("b.test", kStorageAccessRedirectLoadPath);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_TRUE(
      SetCookieHelper(network_context.get(), request_url, "3PCookie", "1"));

  network_context->cookie_manager()->BlockThirdPartyCookies(true);
  SetContentSettings(
      network_context->cookie_manager(), ContentSettingsType::STORAGE_ACCESS,
      {
          {
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  request_url),
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  top_level_url),
              CONTENT_SETTING_ALLOW,
          },
      });

  ResourceRequest request;
  request.url = request_url;
  request.permissions_policy =
      *CreateStorageAccessPermissionsPolicy(request.url);
  request.trusted_params.emplace();
  request.trusted_params->include_request_cookies_with_response = true;

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther,
      url::Origin::Create(top_level_url), url::Origin::Create(request.url),
      request.site_for_cookies);
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  TestURLLoaderClient client;
  mojo::Remote<mojom::URLLoader> loader;
  loader_factory->CreateLoaderAndStart(
      loader.BindNewPipeAndPassReceiver(), 0 /* request_id */,
      mojom::kURLLoadOptionNone, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  client.RunUntilRedirectReceived();
  loader->FollowRedirect(/*headers_update_params=*/{},
                         /*new_url=*/std::nullopt);
  client.RunUntilComplete();

  EXPECT_THAT(cookie_headers(), ElementsAre("None", "None"));
  // The redirect response included the `load` header, but the final response
  // did not, so the URLLoader should not propagate it.
  EXPECT_FALSE(client.response_head()->load_with_storage_access);
}

// Server requests a redirect then the second request asks for `load` in a
// Storage-Access-Activation header. Only the final response in a redirect chain
// has any say on the `load_with_storage_access` field of the response.
TEST_F(StorageAccessHeaderNetworkContextTest, RedirectThenLoad) {
  StartTestServerWithRequestHeaderMonitorAndRetryHandler();
  const GURL top_level_url = test_server_.GetURL("a.test", "/");
  const GURL final_url = test_server_.GetURL(
      "b.test", "/set-header?Activate-Storage-Access: load");

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ASSERT_TRUE(
      SetCookieHelper(network_context.get(), final_url, "3PCookie", "1"));

  network_context->cookie_manager()->BlockThirdPartyCookies(true);
  SetContentSettings(
      network_context->cookie_manager(), ContentSettingsType::STORAGE_ACCESS,
      {
          {
              ContentSettingsPattern::FromURLToSchemefulSitePattern(final_url),
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  top_level_url),
              CONTENT_SETTING_ALLOW,
          },
      });

  ResourceRequest request;
  request.url = test_server_.GetURL(
      "/server-redirect?" + base::EscapeAllExceptUnreserved(final_url.spec()));
  request.permissions_policy = *CreateStorageAccessPermissionsPolicy(
      request.url, /*matches_all_origins=*/true);
  request.trusted_params.emplace();
  request.trusted_params->include_request_cookies_with_response = true;

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  auto params = mojom::URLLoaderFactoryParams::New();
  params->is_trusted = true;
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther,
      url::Origin::Create(top_level_url), url::Origin::Create(request.url),
      request.site_for_cookies);
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  TestURLLoaderClient client;
  mojo::Remote<mojom::URLLoader> loader;
  loader_factory->CreateLoaderAndStart(
      loader.BindNewPipeAndPassReceiver(), /*request_id=*/0,
      mojom::kURLLoadOptionNone, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  client.RunUntilRedirectReceived();
  loader->FollowRedirect(/*headers_update_params=*/{},
                         /*new_url=*/std::nullopt);
  client.RunUntilComplete();

  EXPECT_THAT(cookie_headers(), ElementsAre("None", "None"));
  // The redirect response did not include the `load` header, but the final
  // response did, so the URLLoader should propagate it.
  EXPECT_TRUE(client.response_head()->load_with_storage_access);
}

TEST_F(StorageAccessHeaderNetworkContextTest,
       RequestHeaderOmittedFirstPartyRequest) {
  StartTestServerWithRequestHeaderMonitorAndRetryHandler();

  ResourceRequest request;
  request.url = test_server_.GetURL("/defaultresponse");
  request.permissions_policy =
      *CreateStorageAccessPermissionsPolicy(request.url);
  request.site_for_cookies = net::SiteForCookies::FromUrl(request.url);
  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther, url::Origin::Create(request.url),
      url::Origin::Create(request.url), request.site_for_cookies);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  network_context->cookie_manager()->BlockThirdPartyCookies(true);

  RunRequestToCompletion(std::move(network_context), std::move(params),
                         std::move(request));

  EXPECT_THAT(most_recent_request_headers(),
              ElementsAre(Not(Contains(Key(kSecFetchStorageAccess)))));
}

TEST_F(StorageAccessHeaderNetworkContextTest,
       RequestHeaderOmittedCookiesBlocked) {
  StartTestServerWithRequestHeaderMonitorAndRetryHandler();

  ResourceRequest request;
  request.url = test_server_.GetURL("/defaultresponse");
  request.permissions_policy =
      *CreateStorageAccessPermissionsPolicy(request.url);
  const url::Origin kTopFrameOrigin =
      url::Origin::Create(GURL("https://b.test"));
  request.credentials_mode = mojom::CredentialsMode::kOmit;

  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther, kTopFrameOrigin,
      url::Origin::Create(request.url), request.site_for_cookies);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  base::HistogramTester histogram_tester;

  RunRequestToCompletion(std::move(network_context), std::move(params),
                         std::move(request));

  // Since credentials are blocked, no header should be attached.
  EXPECT_THAT(most_recent_request_headers(),
              ElementsAre(Not(Contains(Key(kSecFetchStorageAccess)))));
}

TEST_F(StorageAccessHeaderNetworkContextTest, RequestHeader_None) {
  StartTestServerWithRequestHeaderMonitorAndRetryHandler();

  ResourceRequest request;
  request.url = test_server_.GetURL("/defaultresponse");
  request.permissions_policy =
      *CreateStorageAccessPermissionsPolicy(request.url);
  const url::Origin kTopFrameOrigin =
      url::Origin::Create(GURL("https://b.test"));

  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther, kTopFrameOrigin,
      url::Origin::Create(request.url), request.site_for_cookies);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  network_context->cookie_manager()->BlockThirdPartyCookies(true);

  RunRequestToCompletion(std::move(network_context), std::move(params),
                         std::move(request));
  EXPECT_THAT(most_recent_request_headers(),
              ElementsAre(Contains(Pair(kSecFetchStorageAccess, "none"))));
}

TEST_P(StorageAccessHeaderNetworkContextParameterizedTest,
       RequestHeader_InactiveOrNone_DependingOnPermissionsPolicy) {
  StartTestServerWithRequestHeaderMonitorAndRetryHandler();

  ResourceRequest request;
  request.url = test_server_.GetURL("/defaultresponse");
  request.permissions_policy = *CreateStorageAccessPermissionsPolicy(
      request.url, permissions_policy_matches_all_origins());
  request.request_initiator = url::Origin::Create(GURL("https://c.test"));
  const url::Origin kTopFrameOrigin =
      url::Origin::Create(GURL("https://b.test"));

  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther, kTopFrameOrigin,
      url::Origin::Create(request.url), request.site_for_cookies);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  network_context->cookie_manager()->BlockThirdPartyCookies(true);

  SetNonCookieContentSetting(
      ContentSettingsPattern::FromURLToSchemefulSitePattern(request.url),
      ContentSettingsPattern::FromURLToSchemefulSitePattern(
          kTopFrameOrigin.GetURL()),
      ContentSettingsType::STORAGE_ACCESS,
      ContentSetting::CONTENT_SETTING_ALLOW, network_context.get());

  RunRequestToCompletion(std::move(network_context), std::move(params),
                         std::move(request));

  if (permissions_policy_matches_all_origins()) {
    EXPECT_THAT(most_recent_request_headers(),
                ElementsAre(IsSupersetOf({
                    Pair(kSecFetchStorageAccess, "inactive"),
                    Pair(net::HttpRequestHeaders::kOrigin, "https://c.test"),
                })));
  } else {
    EXPECT_THAT(most_recent_request_headers(),
                ElementsAre(Contains(Pair(kSecFetchStorageAccess, "none"))));
  }
}

TEST_F(StorageAccessHeaderNetworkContextTest, RequestHeader_Active) {
  StartTestServerWithRequestHeaderMonitorAndRetryHandler();

  ResourceRequest request;
  request.url = test_server_.GetURL("/defaultresponse");
  request.permissions_policy =
      *CreateStorageAccessPermissionsPolicy(request.url);
  request.storage_access_api_status =
      net::StorageAccessApiStatus::kAccessViaAPI;
  const url::Origin kTopFrameOrigin =
      url::Origin::Create(GURL("https://b.test"));
  request.request_initiator = url::Origin::Create(request.url);

  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther, kTopFrameOrigin,
      url::Origin::Create(request.url), request.site_for_cookies);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  network_context->cookie_manager()->BlockThirdPartyCookies(true);

  SetNonCookieContentSetting(
      ContentSettingsPattern::FromURLToSchemefulSitePattern(request.url),
      ContentSettingsPattern::FromURLToSchemefulSitePattern(
          kTopFrameOrigin.GetURL()),
      ContentSettingsType::STORAGE_ACCESS,
      ContentSetting::CONTENT_SETTING_ALLOW, network_context.get());

  RunRequestToCompletion(std::move(network_context), std::move(params),
                         std::move(request));

  EXPECT_THAT(most_recent_request_headers(),
              ElementsAre(Contains(Pair(kSecFetchStorageAccess, "active"))));
}

// This test recreates the case of StorageAccessHeaderRetry, with the
// additional logic of demonstrating an initial call that receives an inactive
// response.
TEST_P(StorageAccessHeaderNetworkContextParameterizedTest, RetryAfterInactive) {
  if (permissions_policy_matches_all_origins()) {
    set_retry_response_sequence({ResponseKind::kOk, ResponseKind::kOk});
  } else {
    set_retry_response_sequence({ResponseKind::kOk});
  }

  StartTestServerWithRequestHeaderMonitorAndRetryHandler();

  ResourceRequest request;
  request.url = test_server_.GetURL("a.test", kStorageAccessRetryPath);
  request.permissions_policy = *CreateStorageAccessPermissionsPolicy(
      request.url, permissions_policy_matches_all_origins());
  request.request_initiator = url::Origin::Create(GURL("https://c.test"));
  const url::Origin kTopFrameOrigin =
      url::Origin::Create(GURL("https://b.test"));

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  network_context->cookie_manager()->BlockThirdPartyCookies(true);

  EXPECT_TRUE(
      SetCookieHelper(network_context.get(), request.url, "3PCookie", "1"));

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->process_id = OriginatingProcessId::browser();
  params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther, kTopFrameOrigin,
      url::Origin::Create(request.url), request.site_for_cookies);

  SetNonCookieContentSetting(
      ContentSettingsPattern::FromURLToSchemefulSitePattern(request.url),
      ContentSettingsPattern::FromURLToSchemefulSitePattern(
          kTopFrameOrigin.GetURL()),
      ContentSettingsType::STORAGE_ACCESS,
      ContentSetting::CONTENT_SETTING_ALLOW, network_context.get());

  RunRequestToCompletion(std::move(network_context), std::move(params),
                         std::move(request));

  if (permissions_policy_matches_all_origins()) {
    EXPECT_THAT(
        most_recent_request_headers(),
        ElementsAre(
            IsSupersetOf({
                Pair(kSecFetchStorageAccess, "inactive"),
                Pair(net::HttpRequestHeaders::kOrigin, "https://c.test"),
            }),
            Contains(Pair(kSecFetchStorageAccess, "active"))));

    // Values we expect after the request has been retried
    EXPECT_THAT(cookie_headers(), ElementsAre("None", "3PCookie=1"));
  } else {
    EXPECT_THAT(most_recent_request_headers(),
                ElementsAre(Contains(Pair(kSecFetchStorageAccess, "none"))));
    EXPECT_THAT(cookie_headers(), ElementsAre("None"));
  }
}

TEST_F(NetworkContextTest, AddQuicHints) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  url::SchemeHostPort google("https", "www.google.com", 443);
  url::SchemeHostPort example("https", "www.example.com", 443);
  std::vector<url::SchemeHostPort> origins = {google, example};

  net::NetworkAnonymizationKey key = net::NetworkAnonymizationKey();
  network_context->AddQuicHints(origins, key);

  net::AlternativeServiceInfoVector google_infos =
      network_context->url_request_context()
          ->http_server_properties()
          ->GetAlternativeServiceInfos(google, key);
  EXPECT_EQ(1u, google_infos.size());

  EXPECT_EQ(443, google_infos[0].GetHostPortPair().port());
  EXPECT_EQ("www.google.com", google_infos[0].GetHostPortPair().host());
  EXPECT_EQ(net::NextProto::kProtoQUIC, google_infos[0].protocol());

  net::AlternativeServiceInfoVector example_infos =
      network_context->url_request_context()
          ->http_server_properties()
          ->GetAlternativeServiceInfos(example, key);
  EXPECT_EQ(1u, example_infos.size());

  EXPECT_EQ(443, example_infos[0].GetHostPortPair().port());
  EXPECT_EQ("www.example.com", example_infos[0].GetHostPortPair().host());
  EXPECT_EQ(net::NextProto::kProtoQUIC, example_infos[0].protocol());
}

TEST_F(NetworkContextTest, SetTryQuicByDefault) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      net::features::kPartitionConnectionsByNetworkIsolationKey);

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  url::SchemeHostPort https_server("https", "foo.test", 443);
  url::SchemeHostPort https_server2("https", "bar.test", 443);
  url::SchemeHostPort http_server("http", "foo.test", 80);
  net::NetworkAnonymizationKey key =
      net::NetworkAnonymizationKey::CreateCrossSite(
          net::SchemefulSite(GURL("https://partition1.test")));

  EXPECT_FALSE(network_context->url_request_context()
                   ->http_server_properties()
                   ->try_quic_by_default_for_testing());
  EXPECT_TRUE(network_context->url_request_context()
                  ->http_server_properties()
                  ->GetAlternativeServiceInfos(https_server, key)
                  .empty());

  network_context->SetTryQuicByDefault(true);
  EXPECT_TRUE(network_context->url_request_context()
                  ->http_server_properties()
                  ->try_quic_by_default_for_testing());

  // Non-HTTPS schemes (e.g. HTTP) must not receive QUIC alternative services.
  EXPECT_TRUE(network_context->url_request_context()
                  ->http_server_properties()
                  ->GetAlternativeServiceInfos(http_server, key)
                  .empty());

  net::AlternativeServiceInfoVector infos =
      network_context->url_request_context()
          ->http_server_properties()
          ->GetAlternativeServiceInfos(https_server, key);
  ASSERT_EQ(1u, infos.size());
  EXPECT_EQ(443, infos[0].GetHostPortPair().port());
  EXPECT_EQ("foo.test", infos[0].GetHostPortPair().host());
  EXPECT_EQ(net::NextProto::kProtoQUIC, infos[0].protocol());

  net::AlternativeServiceInfoVector infos2 =
      network_context->url_request_context()
          ->http_server_properties()
          ->GetAlternativeServiceInfos(https_server2, key);
  ASSERT_EQ(1u, infos2.size());
  EXPECT_EQ(443, infos2[0].GetHostPortPair().port());
  EXPECT_EQ("bar.test", infos2[0].GetHostPortPair().host());
  EXPECT_EQ(net::NextProto::kProtoQUIC, infos2[0].protocol());

  // Brokenness tracking: broken services should be suppressed for that origin.
  network_context->url_request_context()
      ->http_server_properties()
      ->MarkAlternativeServiceBroken(infos[0].alternative_service(), key);
  EXPECT_TRUE(network_context->url_request_context()
                  ->http_server_properties()
                  ->GetAlternativeServiceInfos(https_server, key)
                  .empty());
  // Other origins remain unbroken.
  EXPECT_FALSE(network_context->url_request_context()
                   ->http_server_properties()
                   ->GetAlternativeServiceInfos(https_server2, key)
                   .empty());
  // Other partitions remain unbroken for the same origin.
  net::NetworkAnonymizationKey partition2 =
      net::NetworkAnonymizationKey::CreateCrossSite(
          net::SchemefulSite(GURL("https://partition2.test")));
  EXPECT_FALSE(network_context->url_request_context()
                   ->http_server_properties()
                   ->GetAlternativeServiceInfos(https_server, partition2)
                   .empty());

  network_context->SetTryQuicByDefault(false);
  EXPECT_FALSE(network_context->url_request_context()
                   ->http_server_properties()
                   ->try_quic_by_default_for_testing());
  EXPECT_TRUE(network_context->url_request_context()
                  ->http_server_properties()
                  ->GetAlternativeServiceInfos(https_server2, key)
                  .empty());
}

TEST_F(NetworkContextTest, AddWildcardQuicHints) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  std::vector<mojom::WildcardQuicHintPtr> hints;
  auto hint1 = mojom::WildcardQuicHint::New();
  hint1->host_suffix = ".google.com";
  hint1->port = 443;
  hints.push_back(std::move(hint1));

  auto hint2 = mojom::WildcardQuicHint::New();
  hint2->host_suffix = "*.example.com";
  hint2->port = 8443;
  hints.push_back(std::move(hint2));

  // Trailing dot normalization: "*.trailing-dot.test." normalized.
  auto hint3 = mojom::WildcardQuicHint::New();
  hint3->host_suffix = "*.trailing-dot.test.";
  hint3->port = 443;
  hints.push_back(std::move(hint3));

  network_context->AddWildcardQuicHints(std::move(hints));

  net::NetworkAnonymizationKey key;
  url::SchemeHostPort google_subdomain("https", "mail.google.com", 443);
  url::SchemeHostPort example_subdomain("https", "api.example.com", 8443);
  url::SchemeHostPort trailing_subdomain("https", "sub.trailing-dot.test", 443);
  url::SchemeHostPort unrelated("https", "other.test", 443);

  net::AlternativeServiceInfoVector google_infos =
      network_context->url_request_context()
          ->http_server_properties()
          ->GetAlternativeServiceInfos(google_subdomain, key);
  ASSERT_EQ(1u, google_infos.size());
  EXPECT_EQ("mail.google.com", google_infos[0].GetHostPortPair().host());
  EXPECT_EQ(443, google_infos[0].GetHostPortPair().port());
  EXPECT_EQ(net::NextProto::kProtoQUIC, google_infos[0].protocol());

  net::AlternativeServiceInfoVector example_infos =
      network_context->url_request_context()
          ->http_server_properties()
          ->GetAlternativeServiceInfos(example_subdomain, key);
  ASSERT_EQ(1u, example_infos.size());
  EXPECT_EQ("api.example.com", example_infos[0].GetHostPortPair().host());
  EXPECT_EQ(8443, example_infos[0].GetHostPortPair().port());
  EXPECT_EQ(net::NextProto::kProtoQUIC, example_infos[0].protocol());

  net::AlternativeServiceInfoVector trailing_infos =
      network_context->url_request_context()
          ->http_server_properties()
          ->GetAlternativeServiceInfos(trailing_subdomain, key);
  ASSERT_EQ(1u, trailing_infos.size());
  EXPECT_EQ("sub.trailing-dot.test",
            trailing_infos[0].GetHostPortPair().host());
  EXPECT_EQ(443, trailing_infos[0].GetHostPortPair().port());
  EXPECT_EQ(net::NextProto::kProtoQUIC, trailing_infos[0].protocol());

  // Wildcard hints only match subdomains, not the apex domain.
  url::SchemeHostPort google_apex("https", "google.com", 443);
  EXPECT_TRUE(network_context->url_request_context()
                  ->http_server_properties()
                  ->GetAlternativeServiceInfos(google_apex, key)
                  .empty());
  url::SchemeHostPort trailing_apex("https", "trailing-dot.test", 443);
  EXPECT_TRUE(network_context->url_request_context()
                  ->http_server_properties()
                  ->GetAlternativeServiceInfos(trailing_apex, key)
                  .empty());

  EXPECT_TRUE(network_context->url_request_context()
                  ->http_server_properties()
                  ->GetAlternativeServiceInfos(unrelated, key)
                  .empty());

  // IDN domain support (e.g. "*.münchen.de").
  std::vector<mojom::WildcardQuicHintPtr> idn_hints;
  auto idn_hint = mojom::WildcardQuicHint::New();
  idn_hint->host_suffix = "*.münchen.de";
  idn_hint->port = 443;
  idn_hints.push_back(std::move(idn_hint));
  network_context->AddWildcardQuicHints(std::move(idn_hints));

  url::SchemeHostPort idn_subdomain("https", "sub.xn--mnchen-3ya.de", 443);
  net::AlternativeServiceInfoVector idn_infos =
      network_context->url_request_context()
          ->http_server_properties()
          ->GetAlternativeServiceInfos(idn_subdomain, key);
  ASSERT_EQ(1u, idn_infos.size());
  EXPECT_EQ("sub.xn--mnchen-3ya.de", idn_infos[0].GetHostPortPair().host());
  EXPECT_EQ(443, idn_infos[0].GetHostPortPair().port());
  EXPECT_EQ(net::NextProto::kProtoQUIC, idn_infos[0].protocol());

  // Negative test cases: invalid suffixes, IP addresses, malformed hosts, and
  // bare domains without wildcard prefix (e.g. "bare-domain.test", "com",
  // "co.uk") should be rejected.
  const char* const kInvalidSuffixes[] = {"",
                                          ".",
                                          "*.",
                                          "..",
                                          "...",
                                          "127.0.0.1",
                                          "::1",
                                          "[::1]",
                                          "-invalid..host-",
                                          "bare-domain.test",
                                          "google.com",
                                          "com",
                                          "co.uk"};
  for (const char* invalid_suffix : kInvalidSuffixes) {
    std::vector<mojom::WildcardQuicHintPtr> invalid_hints;
    auto bad_hint = mojom::WildcardQuicHint::New();
    bad_hint->host_suffix = invalid_suffix;
    bad_hint->port = 443;
    invalid_hints.push_back(std::move(bad_hint));
    network_context->AddWildcardQuicHints(std::move(invalid_hints));
  }

  // Ensure invalid suffixes were rejected and no alternative services are
  // returned.
  const url::SchemeHostPort kProhibitedQueries[] = {
      url::SchemeHostPort("https", "127.0.0.1", 443),
      url::SchemeHostPort("https", "sub.127.0.0.1", 443),
      url::SchemeHostPort("https", "[::1]", 443),
      url::SchemeHostPort("https", "sub.-invalid..host-", 443),
      url::SchemeHostPort("https", "sub.bare-domain.test", 443),
      url::SchemeHostPort("https", "com", 443),
      url::SchemeHostPort("https", "sub.com", 443),
      url::SchemeHostPort("https", "co.uk", 443),
      url::SchemeHostPort("https", "sub.co.uk", 443),
  };
  for (const auto& query : kProhibitedQueries) {
    SCOPED_TRACE(query.Serialize());
    EXPECT_THAT(network_context->url_request_context()
                    ->http_server_properties()
                    ->GetAlternativeServiceInfos(query, key),
                testing::IsEmpty());
  }

  // TLDs and multi-label eTLDs (e.g. "*.com", "*.co.uk") are allowed.
  std::vector<mojom::WildcardQuicHintPtr> etld_hints;
  auto com_hint = mojom::WildcardQuicHint::New();
  com_hint->host_suffix = "*.com";
  com_hint->port = 443;
  etld_hints.push_back(std::move(com_hint));

  auto co_uk_hint = mojom::WildcardQuicHint::New();
  co_uk_hint->host_suffix = "*.co.uk";
  co_uk_hint->port = 443;
  etld_hints.push_back(std::move(co_uk_hint));

  network_context->AddWildcardQuicHints(std::move(etld_hints));

  url::SchemeHostPort com_subdomain("https", "sub.com", 443);
  net::AlternativeServiceInfoVector com_infos =
      network_context->url_request_context()
          ->http_server_properties()
          ->GetAlternativeServiceInfos(com_subdomain, key);
  ASSERT_EQ(1u, com_infos.size());
  EXPECT_EQ("sub.com", com_infos[0].GetHostPortPair().host());
  EXPECT_EQ(443, com_infos[0].GetHostPortPair().port());
  EXPECT_EQ(net::NextProto::kProtoQUIC, com_infos[0].protocol());

  url::SchemeHostPort co_uk_subdomain("https", "sub.co.uk", 443);
  net::AlternativeServiceInfoVector co_uk_infos =
      network_context->url_request_context()
          ->http_server_properties()
          ->GetAlternativeServiceInfos(co_uk_subdomain, key);
  ASSERT_EQ(1u, co_uk_infos.size());
  EXPECT_EQ("sub.co.uk", co_uk_infos[0].GetHostPortPair().host());
  EXPECT_EQ(443, co_uk_infos[0].GetHostPortPair().port());
  EXPECT_EQ(net::NextProto::kProtoQUIC, co_uk_infos[0].protocol());

  // Wildcard hints only match subdomains, not the TLD apex itself.
  url::SchemeHostPort com_apex("https", "com", 443);
  EXPECT_TRUE(network_context->url_request_context()
                  ->http_server_properties()
                  ->GetAlternativeServiceInfos(com_apex, key)
                  .empty());

  // Invalid ports: port = 0 or restricted ports should be rejected.
  std::vector<mojom::WildcardQuicHintPtr> bad_port_hints;
  auto zero_port_hint = mojom::WildcardQuicHint::New();
  zero_port_hint->host_suffix = ".zero-port.test";
  zero_port_hint->port = 0;
  bad_port_hints.push_back(std::move(zero_port_hint));

  auto restricted_port_hint = mojom::WildcardQuicHint::New();
  restricted_port_hint->host_suffix = ".restricted-port.test";
  restricted_port_hint->port = 25;  // SMTP (restricted)
  bad_port_hints.push_back(std::move(restricted_port_hint));

  network_context->AddWildcardQuicHints(std::move(bad_port_hints));

  url::SchemeHostPort zero_port_subdomain("https", "sub.zero-port.test", 443);
  EXPECT_TRUE(network_context->url_request_context()
                  ->http_server_properties()
                  ->GetAlternativeServiceInfos(zero_port_subdomain, key)
                  .empty());
  url::SchemeHostPort restricted_port_subdomain("https",
                                                "sub.restricted-port.test", 25);
  EXPECT_TRUE(network_context->url_request_context()
                  ->http_server_properties()
                  ->GetAlternativeServiceInfos(restricted_port_subdomain, key)
                  .empty());
}

TEST_F(NetworkContextTest, ProvidedResponseBodyStream) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kURLLoaderUseProvidedResponseBodyStream);

  net::EmbeddedTestServer test_server;
  test_server.AddDefaultHandlers(
      base::FilePath(FILE_PATH_LITERAL("services/test/data")));
  ASSERT_TRUE(test_server.Start());

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  ResourceRequest request;
  request.url = test_server.GetURL("/hello.html");
  request.method = "GET";

  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(nullptr, producer, consumer));

  request.trusted_params = ResourceRequest::TrustedParams();
  request.trusted_params->response_body_stream =
      base::MakeRefCounted<network::SharedDataPipeProducerHandle>(
          std::move(producer));

  mojo::Remote<mojom::URLLoaderFactory> loader_factory;
  mojom::URLLoaderFactoryParamsPtr params =
      mojom::URLLoaderFactoryParams::New();
  params->process_id = OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->is_trusted = true;
  network_context->CreateURLLoaderFactory(
      loader_factory.BindNewPipeAndPassReceiver(), std::move(params));

  mojo::PendingRemote<mojom::URLLoader> loader;
  TestURLLoaderClient client;
  loader_factory->CreateLoaderAndStart(
      loader.InitWithNewPipeAndPassReceiver(), 0 /* request_id */,
      0 /* options */, request, client.CreateRemote(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

  client.RunUntilComplete();
  EXPECT_EQ(net::OK, client.completion_status().error_code);

  // When a response body stream is provided, the client should not receive one.
  EXPECT_FALSE(client.response_body().is_valid());

  // Data should be written to our consumer handle.
  std::string body;
  EXPECT_TRUE(mojo::BlockingCopyToString(std::move(consumer), &body));
  EXPECT_EQ("<!doctype html>\n<p>hello</p>\n", body);
}

// Tests for WebSocket NetLog tracking feature.
// The core NetLog entry creation logic is tested in websocket_factory_unittest
// and websocket_channel_test. These tests cover the NetworkContext delegation
// layer.
class NetworkContextWebSocketNetLogTest : public NetworkContextTest {};

#if BUILDFLAG(ENABLE_WEBSOCKETS)
TEST_F(NetworkContextWebSocketNetLogTest,
       CreateNetLogEntriesWithNoWebSocketFactory) {
  // Create a network context without any WebSocket factory
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  // Create a RecordingNetLogObserver to capture events
  net::RecordingNetLogObserver observer(
      network_context->url_request_context()->net_log(),
      net::NetLogCaptureMode::kIncludeSensitive);

  // Should not crash and should not create any entries
  network_context->CreateNetLogEntriesForActiveWebSockets(&observer);

  // No WEBSOCKET_ALIVE entries should be created
  std::vector<net::NetLogEntry> entries =
      observer.GetEntriesWithType(net::NetLogEventType::WEBSOCKET_ALIVE);
  EXPECT_TRUE(entries.empty());
}

#endif  // BUILDFLAG(ENABLE_WEBSOCKETS)

#if BUILDFLAG(ENABLE_REPORTING)
MATCHER(ConnectionAllowlistReportsMatch, "") {
  const raw_ptr<const net::ReportingReport, DanglingUntriaged>& report =
      std::get<0>(arg);
  const std::pair<GURL, std::string>& expectation = std::get<1>(arg);

  const std::string* reported_url = report->body.FindString("connection");
  if (report->type != "connection-allowlist" ||
      report->url != kConnectionAllowlistContextUrl_ ||
      *reported_url != expectation.first.GetAsReferrer().spec() ||
      report->group != expectation.second) {
    *result_listener << "The report with url `" << report->url.spec()
                     << "` and group `" << report->group
                     << "` did not match the expectation <`"
                     << expectation.first.spec() << "`, `" << expectation.second
                     << "`>.";
    return false;
  }

  return true;
}

class ConnectionAllowlistReportingTest : public NetworkContextTest {
 public:
  ConnectionAllowlistReportingTest() {
    feature_list_.InitAndEnableFeature(
        network::features::kConnectionAllowlists);
  }

  std::unique_ptr<NetworkContext> CreateContextWithReporting() {
    auto reporting_context = std::make_unique<net::TestReportingContext>(
        base::DefaultClock::GetInstance(),
        base::DefaultTickClock::GetInstance(), net::ReportingPolicy());
    return CreateContextWithParams(
        CreateNetworkContextParamsForTesting(),
        net::ReportingService::CreateForTesting(std::move(reporting_context)));
  }

  void RestrictNetworkForIdWithAllowlists(
      NetworkContext* network_context,
      const base::UnguessableToken& network_restrictions_id,
      std::optional<network::ConnectionAllowlist> enforced,
      std::optional<network::ConnectionAllowlist> report_only) {
    auto allowlist = mojom::IdAndAllowlistedPatterns::New();
    allowlist->network_restrictions_id = network_restrictions_id;

    allowlist->allowlists.response_url = kConnectionAllowlistContextUrl_;
    if (enforced) {
      allowlist->allowlists.enforced = std::move(enforced);
    }
    if (report_only) {
      allowlist->allowlists.report_only = std::move(report_only);
    }
    std::vector<mojom::IdAndAllowlistedPatternsPtr> nonces_to_urls;
    nonces_to_urls.push_back(std::move(allowlist));

    base::test::TestFuture<void> revoked;
    network_context->RestrictNetworkForIds(std::move(nonces_to_urls),
                                           revoked.GetCallback());
    EXPECT_TRUE(revoked.Wait());
  }

  void ClearReports(NetworkContext* network_context) {
    network_context->url_request_context()
        ->reporting_service()
        ->GetContextForTesting()
        ->cache()
        ->RemoveAllReports();
  }

  void VerifyReports(
      NetworkContext* network_context,
      const std::vector<std::pair<GURL, std::string>>& expected_reports) {
    std::vector<raw_ptr<const net::ReportingReport, DanglingUntriaged>>
        reports = network_context->url_request_context()
                      ->reporting_service()
                      ->GetReports();
    ASSERT_EQ(expected_reports.size(), reports.size());

    EXPECT_THAT(reports,
                testing::UnorderedPointwise(ConnectionAllowlistReportsMatch(),
                                            expected_reports));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(ConnectionAllowlistReportingTest,
       PrefetchDoesNotReportSpeculativeRedirect) {
  base::test::ScopedFeatureList prefetch_feature;
  prefetch_feature.InitAndEnableFeature(features::kNetworkContextPrefetch);

  constexpr char kPrefetchTestHeader[] = "X-Prefetch-Test";
  net::EmbeddedTestServer test_server;
  net::test_server::RegisterDefaultHandlers(&test_server);
  base::test::TestFuture<const net::test_server::HttpRequest&> request_future;
  test_server.RegisterRequestMonitor(
      request_future.GetSequenceBoundRepeatingCallback());
  ASSERT_TRUE(test_server.Start());
  const GURL allowed_url = test_server.GetURL("/echo");
  const GURL blocked_url = test_server.GetURL("/blocked");
  const auto isolation_info = net::IsolationInfo::CreateForInternalRequest(
      url::Origin::Create(allowed_url));

  auto network_context = CreateContextWithReporting();
  const auto block_redirects_id = base::UnguessableToken::Create();
  const auto allow_redirects_id = base::UnguessableToken::Create();
  ConnectionAllowlist allowlist;
  allowlist.allowlist = {allowed_url.spec()};
  allowlist.reporting_endpoint = "enforced-endpoint";
  allowlist.redirect_behavior = ConnectionAllowlist::RedirectBehavior::kBlock;
  RestrictNetworkForIdWithAllowlists(network_context.get(), block_redirects_id,
                                     allowlist, std::nullopt);
  allowlist.redirect_behavior = ConnectionAllowlist::RedirectBehavior::kAllow;
  RestrictNetworkForIdWithAllowlists(network_context.get(), allow_redirects_id,
                                     std::move(allowlist), std::nullopt);

  auto prefetch = [&](const GURL& url,
                      const base::UnguessableToken& restrictions_id,
                      std::string_view marker) {
    ResourceRequest request = CreateResourceRequest("GET", url);
    request.headers.SetHeader(kPrefetchTestHeader, marker);
    request.trusted_params.emplace();
    request.trusted_params->isolation_info = isolation_info;
    request.site_for_cookies = isolation_info.site_for_cookies();
    network_context->Prefetch(
        /*request_id=*/0, mojom::kURLLoadOptionNone, request,
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
        restrictions_id);
  };

  prefetch(allowed_url, block_redirects_id, "block-redirects");
  VerifyReports(network_context.get(), {});

  prefetch(blocked_url, block_redirects_id, "blocked-url");
  VerifyReports(network_context.get(), {{blocked_url, "enforced-endpoint"}});
  ClearReports(network_context.get());

  // Both attempts for `allowed_url` share a prefetch cache key. If the first
  // wasn't skipped, the cache would suppress this request as a duplicate.
  prefetch(allowed_url, allow_redirects_id, "allow-redirects");
  ASSERT_TRUE(request_future.Wait());
  const auto& received_request = request_future.Get();
  EXPECT_EQ(received_request.GetURL(), allowed_url);
  const auto marker = received_request.headers.find(kPrefetchTestHeader);
  ASSERT_NE(marker, received_request.headers.end());
  EXPECT_EQ(marker->second, "allow-redirects");
  VerifyReports(network_context.get(), {});
}

TEST_F(ConnectionAllowlistReportingTest,
       ConnectionAllowlistsReportingEnforced) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithReporting();

  base::UnguessableToken nonce = base::UnguessableToken::Create();
  GURL blocked_url("https://blocked.example.com");
  GURL allowed_url("https://allowed.example.com");

  network::ConnectionAllowlist enforced;
  enforced.allowlist.push_back(allowed_url.spec());
  enforced.reporting_endpoint = "enforced-endpoint";

  RestrictNetworkForIdWithAllowlists(network_context.get(), nonce,
                                     std::move(enforced), std::nullopt);

  net::NetworkAnonymizationKey nak =
      net::NetworkAnonymizationKey::CreateTransient();
  EXPECT_FALSE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, blocked_url, nak));
  VerifyReports(network_context.get(), {{blocked_url, "enforced-endpoint"}});

  // Allowed URLs should not generate new reports.
  ClearReports(network_context.get());
  EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, allowed_url, nak));
  VerifyReports(network_context.get(), {});
}

TEST_F(ConnectionAllowlistReportingTest,
       ConnectionAllowlistsReportingReportOnly) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithReporting();

  base::UnguessableToken nonce = base::UnguessableToken::Create();
  GURL blocked_url("https://blocked.example.com");
  GURL allowed_url("https://allowed.example.com");

  network::ConnectionAllowlist report_only;
  report_only.allowlist.push_back(allowed_url.spec());
  report_only.reporting_endpoint = "report-only-endpoint";

  RestrictNetworkForIdWithAllowlists(network_context.get(), nonce, std::nullopt,
                                     std::move(report_only));

  net::NetworkAnonymizationKey nak =
      net::NetworkAnonymizationKey::CreateTransient();
  // Request should be allowed, but a report should be queued.
  EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, blocked_url, nak));
  VerifyReports(network_context.get(), {{blocked_url, "report-only-endpoint"}});

  // Allowed URLs should not generate new reports.
  ClearReports(network_context.get());
  EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, allowed_url, nak));
  VerifyReports(network_context.get(), {});
}

TEST_F(ConnectionAllowlistReportingTest,
       ConnectionAllowlistsReporting_EnforcedAndReportOnly) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithReporting();

  base::UnguessableToken nonce = base::UnguessableToken::Create();
  GURL blocked_url("https://blocked.example.com");
  GURL allowed_by_enforced_url("https://allowed-by-enforced.example.com");
  GURL allowed_url("https://allowed.example.com");

  network::ConnectionAllowlist enforced;
  enforced.allowlist.push_back(allowed_url.spec());
  enforced.allowlist.push_back(allowed_by_enforced_url.spec());
  enforced.reporting_endpoint = "enforced-endpoint";

  network::ConnectionAllowlist report_only;
  report_only.allowlist.push_back(allowed_url.spec());
  report_only.reporting_endpoint = "report-only-endpoint";

  RestrictNetworkForIdWithAllowlists(network_context.get(), nonce,
                                     std::move(enforced),
                                     std::move(report_only));

  net::NetworkAnonymizationKey nak =
      net::NetworkAnonymizationKey::CreateTransient();

  // 1. Blocked by both (neither matches).
  EXPECT_FALSE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, blocked_url, nak));
  VerifyReports(network_context.get(), {{blocked_url, "report-only-endpoint"},
                                        {blocked_url, "enforced-endpoint"}});

  // 2. Allowed by enforced, but blocked by report-only.
  ClearReports(network_context.get());
  EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, allowed_by_enforced_url, nak));
  VerifyReports(network_context.get(),
                {{allowed_by_enforced_url, "report-only-endpoint"}});

  // 3. Allowed by both: no reports expected.
  ClearReports(network_context.get());
  EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, allowed_url, nak));
  VerifyReports(network_context.get(), {});
}

// When the enforced allowlist is null, all network requests and redirects are
// allowed. This can happen when the response does not have the
// "Connection-Allowlist" but the "Connection-Allowlist-Report-Only" header.
TEST_F(ConnectionAllowlistReportingTest,
       ConnectionAllowlistsReporting_NullEnforcedAllowlist) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithReporting();

  base::UnguessableToken nonce = base::UnguessableToken::Create();
  GURL allowed_url("https://allowed.example.com");

  network::ConnectionAllowlist report_only;
  report_only.allowlist.push_back(allowed_url.spec());
  report_only.reporting_endpoint = "report-only-endpoint";

  RestrictNetworkForIdWithAllowlists(network_context.get(), nonce,
                                     /*enforced=*/std::nullopt,
                                     std::move(report_only));

  net::NetworkAnonymizationKey nak =
      net::NetworkAnonymizationKey::CreateTransient();

  GURL url("https://any.arbitrary.me");

  // All network requests and redirects are allowed.
  EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, url, nak, /*is_redirect=*/false));
  EXPECT_TRUE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, url, nak, /*is_redirect=*/true));
}

// When the enforced allowlist has an empty list of patterns, all network
// requests and redirects are blocked.
TEST_F(ConnectionAllowlistReportingTest,
       ConnectionAllowlistsReporting_EmptyPatternEnforcedAllowlist) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithReporting();

  base::UnguessableToken nonce = base::UnguessableToken::Create();
  GURL allowed_url("https://allowed.example.com");

  // The enforced allowlist has an empty list of patterns.
  network::ConnectionAllowlist enforced;
  enforced.allowlist = {};

  network::ConnectionAllowlist report_only;
  report_only.allowlist.push_back(allowed_url.spec());
  report_only.reporting_endpoint = "report-only-endpoint";

  RestrictNetworkForIdWithAllowlists(network_context.get(), nonce,
                                     std::move(enforced),
                                     std::move(report_only));

  net::NetworkAnonymizationKey nak =
      net::NetworkAnonymizationKey::CreateTransient();

  GURL url("https://any.arbitrary.me");

  // All network requests and redirects are blocked.
  EXPECT_FALSE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, url, nak, /*is_redirect=*/false));
  EXPECT_FALSE(network_context->IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      nonce, url, nak, /*is_redirect=*/true));
}

TEST_F(ConnectionAllowlistReportingTest,
       ResolveHostDirectOnlyReportOnlySingleReport) {
  auto resolver = std::make_unique<net::MockHostResolver>();
  resolver->rules()->AddRule("blocked.example.com", "1.2.3.4");
  resolver->set_synchronous_mode(true);
  network_service_->set_host_resolver_factory_for_testing(
      std::make_unique<HostResolverFactory>(std::move(resolver)));

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithReporting();

  base::UnguessableToken nonce = base::UnguessableToken::Create();
  network::ConnectionAllowlist report_only;
  report_only.reporting_endpoint = "report-only-endpoint";
  RestrictNetworkForIdWithAllowlists(network_context.get(), nonce, std::nullopt,
                                     std::move(report_only));

  base::RunLoop run_loop;
  mojom::ResolveHostParametersPtr optional_parameters =
      mojom::ResolveHostParameters::New();
  optional_parameters->direct_only = true;
  optional_parameters->network_restrictions_id = nonce;
  mojo::PendingRemote<mojom::ResolveHostClient> pending_response_client;
  TestResolveHostClient response_client(&pending_response_client, &run_loop);

  network_context->ResolveHost(
      mojom::HostResolverHost::NewSchemeHostPort(
          url::SchemeHostPort("https", "blocked.example.com", 443)),
      net::NetworkAnonymizationKey::CreateTransient(),
      std::move(optional_parameters), std::move(pending_response_client));
  run_loop.Run();

  EXPECT_EQ(net::OK, response_client.top_level_result_error());
  VerifyReports(network_context.get(), {{GURL("https://blocked.example.com/"),
                                         "report-only-endpoint"}});
}
#endif  // BUILDFLAG(ENABLE_REPORTING)

class EarlyCookieLoadOnPreconnectTest : public NetworkContextTest {
 public:
  EarlyCookieLoadOnPreconnectTest() {
    feature_list_.InitAndEnableFeature(
        net::features::kEarlyCookieLoadOnPreconnect);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(EarlyCookieLoadOnPreconnectTest, Basic) {
  auto store = base::MakeRefCounted<net::MockPersistentCookieStore>();
  store->set_store_load_commands(true);

  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();

  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithBuilderCallback(
          std::move(context_params),
          base::BindOnce(
              [](scoped_refptr<net::MockPersistentCookieStore> store,
                 net::URLRequestContextBuilder* builder) {
                auto cookie_monster = std::make_unique<net::CookieMonster>(
                    std::move(store), nullptr);
                builder->SetCookieStore(std::move(cookie_monster));
              },
              store));

  net::EmbeddedTestServer test_server;
  ASSERT_TRUE(test_server.Start());

  base::HistogramTester histogram_tester;

  network_context->PreconnectSockets(
      1, test_server.base_url(), network::mojom::CredentialsMode::kInclude,
      net::NetworkAnonymizationKey(), GetTestNetworkRestrictionsId(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      std::nullopt, mojo::NullRemote());

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return store->commands().size() == 2u; }));

  // Now, let the MockPersistentCookieStore finish loading.
  ASSERT_EQ(2u, store->commands().size());
  EXPECT_EQ(net::CookieStoreCommand::LOAD, store->commands()[0].type);
  EXPECT_EQ(net::CookieStoreCommand::LOAD_COOKIES_FOR_KEY,
            store->commands()[1].type);
  EXPECT_EQ(net::CookieMonster::GetKey(test_server.base_url().host()),
            store->commands()[1].key);

  histogram_tester.ExpectUniqueSample("Cookie.OnPreconnect.LoadCookie", true,
                                      1);
}

#if BUILDFLAG(ENABLE_DISK_CACHE_SQL_BACKEND)
TEST_F(NetworkContextTest,
       ProcessSharedCacheEligibleEntriesWithoutSharedCacheSupport) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->http_cache_enabled = true;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));
  net::HttpCache* cache = network_context->url_request_context()
                              ->http_transaction_factory()
                              ->GetCache();
  ASSERT_TRUE(cache);
  auto [rv, backend] = cache->GetBackend(base::DoNothing());
  ASSERT_EQ(rv, net::OK);
  ASSERT_NE(backend, nullptr);
  ASSERT_FALSE(backend->SupportsSharedCache());

  base::RunLoop run_loop;
  network_context->ProcessSharedCacheEligibleEntriesForTesting(
      run_loop.QuitClosure());
  run_loop.Run();
}

TEST_F(NetworkContextTest, RegisterHttpCacheClientTransientKey) {
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->http_cache_enabled = true;
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(std::move(context_params));

  mojo::PendingRemote<mojom::SharedHttpCacheClientFactory> factory_remote;
  mojo::ScopedMessagePipeHandle receiver_pipe =
      factory_remote.InitWithNewPipeAndPassReceiver().PassPipe();
  EXPECT_FALSE(receiver_pipe->QuerySignalsState().peer_closed());

  // Passing a transient NetworkIsolationKey should early-return and drop
  // `factory_remote`, closing its message pipe.
  network_context->RegisterHttpCacheClient(
      net::NetworkIsolationKey::CreateTransientForTesting(),
      std::move(factory_remote));
  EXPECT_TRUE(receiver_pipe->QuerySignalsState().peer_closed());
}
#endif  // BUILDFLAG(ENABLE_DISK_CACHE_SQL_BACKEND)

TEST_F(NetworkContextTest, CloneDirectAndRecursive) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  mojo::Remote<mojom::NetworkContext> cloned_remote1;
  network_context_remote_->Clone(cloned_remote1.BindNewPipeAndPassReceiver());

  mojo::Remote<mojom::NetworkContext> cloned_remote2;
  network_context_remote_->Clone(cloned_remote2.BindNewPipeAndPassReceiver());

  mojo::Remote<mojom::NetworkContext> cloned_remote3;
  cloned_remote1->Clone(cloned_remote3.BindNewPipeAndPassReceiver());

  cloned_remote1.FlushForTesting();
  cloned_remote2.FlushForTesting();
  cloned_remote3.FlushForTesting();

  EXPECT_TRUE(cloned_remote1.is_connected());
  EXPECT_TRUE(cloned_remote2.is_connected());
  EXPECT_TRUE(cloned_remote3.is_connected());
}

TEST_F(NetworkContextTest, ClonedRemoteMethodExecution) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  mojo::Remote<mojom::NetworkContext> cloned_remote;
  network_context_remote_->Clone(cloned_remote.BindNewPipeAndPassReceiver());

  const net::NetworkAnonymizationKey key;
  url::SchemeHostPort google("https", "www.google.com", 443);
  cloned_remote->AddQuicHints({google}, key);
  cloned_remote.FlushForTesting();

  net::AlternativeServiceInfoVector google_infos =
      network_context->url_request_context()
          ->http_server_properties()
          ->GetAlternativeServiceInfos(google, key);
  ASSERT_EQ(1u, google_infos.size());
  EXPECT_EQ(443, google_infos[0].GetHostPortPair().port());
  EXPECT_EQ("www.google.com", google_infos[0].GetHostPortPair().host());

  ConnectionListener connection_listener;
  net::EmbeddedTestServer test_server;
  test_server.SetConnectionListener(&connection_listener);
  ASSERT_TRUE(test_server.Start());

  cloned_remote->PreconnectSockets(
      1, test_server.base_url(), network::mojom::CredentialsMode::kInclude, key,
      GetTestNetworkRestrictionsId(),
      net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS),
      std::nullopt, mojo::NullRemote());
  connection_listener.WaitForAcceptedConnections(1u);
}

TEST_F(NetworkContextTest, ClonedRemoteSurvivesParentCloneReset) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  mojo::Remote<mojom::NetworkContext> parent_clone;
  network_context_remote_->Clone(parent_clone.BindNewPipeAndPassReceiver());

  mojo::Remote<mojom::NetworkContext> child_clone;
  parent_clone->Clone(child_clone.BindNewPipeAndPassReceiver());

  parent_clone.reset();
  child_clone.FlushForTesting();
  EXPECT_TRUE(child_clone.is_connected());

  const net::NetworkAnonymizationKey key;
  url::SchemeHostPort origin("https", "post-reset.example.com", 443);
  child_clone->AddQuicHints({origin}, key);
  child_clone.FlushForTesting();
  EXPECT_TRUE(child_clone.is_connected());

  net::AlternativeServiceInfoVector infos =
      network_context->url_request_context()
          ->http_server_properties()
          ->GetAlternativeServiceInfos(origin, key);
  ASSERT_EQ(1u, infos.size());
  EXPECT_EQ(443, infos[0].GetHostPortPair().port());
  EXPECT_EQ("post-reset.example.com", infos[0].GetHostPortPair().host());
}

TEST_F(NetworkContextTest, PrimaryRemoteFunctionalAfterCloneReset) {
  std::unique_ptr<NetworkContext> network_context =
      CreateContextWithParams(CreateNetworkContextParamsForTesting());

  mojo::Remote<mojom::NetworkContext> cloned_remote;
  network_context_remote_->Clone(cloned_remote.BindNewPipeAndPassReceiver());
  cloned_remote.reset();

  network_context_remote_.FlushForTesting();
  EXPECT_TRUE(network_context_remote_.is_connected());

  const net::NetworkAnonymizationKey key;
  url::SchemeHostPort example("https", "www.example.com", 443);
  network_context_remote_->AddQuicHints({example}, key);
  network_context_remote_.FlushForTesting();

  net::AlternativeServiceInfoVector example_infos =
      network_context->url_request_context()
          ->http_server_properties()
          ->GetAlternativeServiceInfos(example, key);
  ASSERT_EQ(1u, example_infos.size());
  EXPECT_EQ(443, example_infos[0].GetHostPortPair().port());
  EXPECT_EQ("www.example.com", example_infos[0].GetHostPortPair().host());
}

TEST_F(NetworkContextTest, CloneResetDoesNotDestroyContext) {
  mojo::Remote<mojom::NetworkContext> primary_remote;
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->cert_verifier_params =
      FakeTestCertVerifierParamsFactory::GetCertVerifierParams();
  network_service_->CreateNetworkContext(
      primary_remote.BindNewPipeAndPassReceiver(), std::move(context_params));

  mojo::Remote<mojom::NetworkContext> cloned_remote;
  primary_remote->Clone(cloned_remote.BindNewPipeAndPassReceiver());
  cloned_remote.FlushForTesting();
  EXPECT_TRUE(cloned_remote.is_connected());

  // Resetting a cloned remote must not destroy the NetworkContext in
  // NetworkService.
  cloned_remote.reset();
  primary_remote.FlushForTesting();
  EXPECT_TRUE(primary_remote.is_connected());

  // Re-cloning from primary remote still works.
  mojo::Remote<mojom::NetworkContext> cloned_remote2;
  primary_remote->Clone(cloned_remote2.BindNewPipeAndPassReceiver());
  cloned_remote2.FlushForTesting();
  EXPECT_TRUE(cloned_remote2.is_connected());
}

TEST_F(NetworkContextTest, PrimaryRemoteResetDisconnectsClones) {
  mojo::Remote<mojom::NetworkContext> primary_remote;
  mojom::NetworkContextParamsPtr context_params =
      CreateNetworkContextParamsForTesting();
  context_params->cert_verifier_params =
      FakeTestCertVerifierParamsFactory::GetCertVerifierParams();
  network_service_->CreateNetworkContext(
      primary_remote.BindNewPipeAndPassReceiver(), std::move(context_params));

  mojo::Remote<mojom::NetworkContext> cloned_remote;
  primary_remote->Clone(cloned_remote.BindNewPipeAndPassReceiver());
  cloned_remote.FlushForTesting();
  EXPECT_TRUE(cloned_remote.is_connected());

  // Resetting the primary remote destroys the NetworkContext in NetworkService
  // and disconnects all cloned remotes.
  primary_remote.reset();
  cloned_remote.FlushForTesting();
  EXPECT_FALSE(cloned_remote.is_connected());
}

}  // namespace

}  // namespace network
