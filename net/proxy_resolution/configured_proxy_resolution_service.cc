// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/proxy_resolution/configured_proxy_resolution_service.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "net/base/features.h"
#include "net/base/net_errors.h"
#include "net/base/net_info_source_list.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/network_handle.h"
#include "net/base/proxy_delegate.h"
#include "net/base/proxy_server.h"
#include "net/base/proxy_string_util.h"
#include "net/base/request_priority.h"
#include "net/base/url_util.h"
#include "net/dns/host_resolver.h"
#include "net/log/net_log.h"
#include "net/log/net_log_event_type.h"
#include "net/log/net_log_source_type.h"
#include "net/log/net_log_util.h"
#include "net/log/net_log_with_source.h"
#include "net/proxy_resolution/configured_proxy_resolution_request.h"
#include "net/proxy_resolution/dhcp_pac_file_fetcher.h"
#include "net/proxy_resolution/init_proxy_resolver.h"
#include "net/proxy_resolution/multi_threaded_proxy_resolver.h"
#include "net/proxy_resolution/pac_file_decider_poller.h"
#include "net/proxy_resolution/pac_file_fetcher.h"
#include "net/proxy_resolution/proxy_config_service_fixed.h"
#include "net/proxy_resolution/proxy_host_matching_rules.h"
#include "net/proxy_resolution/proxy_resolution_url_sanitizer.h"
#include "net/proxy_resolution/proxy_resolver_factory.h"
#include "net/url_request/url_request_context.h"

#if BUILDFLAG(IS_WIN)
#include "net/proxy_resolution/win/proxy_resolver_winhttp.h"
#elif BUILDFLAG(IS_APPLE)
#include "net/proxy_resolution/proxy_resolver_apple.h"
#endif

using base::TimeTicks;

namespace net {

namespace {

const size_t kDefaultNumPacThreads = 4;

// When the IP address changes we don't immediately re-run proxy auto-config.
// Instead, we  wait for |kDelayAfterNetworkChangesMs| before
// attempting to re-valuate proxy auto-config.
//
// During this time window, any resolve requests sent to the
// ConfiguredProxyResolutionService will be queued. Once we have waited the
// required amount of them, the proxy auto-config step will be run, and the
// queued requests resumed.
//
// The reason we play this game is that our signal for detecting network
// changes (NetworkChangeNotifier) may fire *before* the system's networking
// dependencies are fully configured. This is a problem since it means if
// we were to run proxy auto-config right away, it could fail due to spurious
// DNS failures. (see http://crbug.com/50779 for more details.)
//
// By adding the wait window, we give things a better chance to get properly
// set up. Network failures can happen at any time though, so we additionally
// poll the PAC script for changes, which will allow us to recover from these
// sorts of problems.
const int64_t kDelayAfterNetworkChangesMs = 2000;

// Config getter that always returns direct settings.
class ProxyConfigServiceDirect : public ProxyConfigService {
 public:
  // ProxyConfigService implementation:
  void AddObserver(Observer* observer) override {}
  void RemoveObserver(Observer* observer) override {}
  ConfigAvailability GetLatestProxyConfig(
      ProxyConfigWithAnnotation* config) override {
    *config = ProxyConfigWithAnnotation::CreateDirect();
    return CONFIG_VALID;
  }
};

// Proxy resolver that fails every time.
class ProxyResolverNull : public ProxyResolver {
 public:
  ProxyResolverNull() = default;

  // ProxyResolver implementation.
  int GetProxyForURL(const GURL& url,
                     const NetworkAnonymizationKey& network_anonymization_key,
                     ProxyInfo* results,
                     CompletionOnceCallback callback,
                     std::unique_ptr<Request>* request,
                     const NetLogWithSource& net_log) override {
    return ERR_NOT_IMPLEMENTED;
  }
};

// ProxyResolver that simulates a PAC script which returns
// |pac_string| for every single URL.
class ProxyResolverFromPacString : public ProxyResolver {
 public:
  explicit ProxyResolverFromPacString(const std::string& pac_string)
      : pac_string_(pac_string) {}

  int GetProxyForURL(const GURL& url,
                     const NetworkAnonymizationKey& network_anonymization_key,
                     ProxyInfo* results,
                     CompletionOnceCallback callback,
                     std::unique_ptr<Request>* request,
                     const NetLogWithSource& net_log) override {
    results->UsePacString(pac_string_);
    return OK;
  }

 private:
  const std::string pac_string_;
};

// ProxyResolver that simulates a proxy chain which returns
// |proxy_chain| for every single URL.
class ProxyResolverFromProxyChains : public ProxyResolver {
 public:
  explicit ProxyResolverFromProxyChains(
      const std::vector<ProxyChain>& proxy_chains)
      : proxy_chains_(proxy_chains) {}

  int GetProxyForURL(const GURL& url,
                     const NetworkAnonymizationKey& network_anonymization_key,
                     ProxyInfo* results,
                     CompletionOnceCallback callback,
                     std::unique_ptr<Request>* request,
                     const NetLogWithSource& net_log) override {
    net::ProxyList proxy_list;
    for (const ProxyChain& proxy_chain : proxy_chains_) {
      proxy_list.AddProxyChain(proxy_chain);
    }
    results->UseProxyList(proxy_list);
    return OK;
  }

 private:
  const std::vector<ProxyChain> proxy_chains_;
};

// Creates ProxyResolvers using a platform-specific implementation.
class ProxyResolverFactoryForSystem : public MultiThreadedProxyResolverFactory {
 public:
  explicit ProxyResolverFactoryForSystem(size_t max_num_threads)
      : MultiThreadedProxyResolverFactory(max_num_threads,
                                          false /*expects_pac_bytes*/) {}

  ProxyResolverFactoryForSystem(const ProxyResolverFactoryForSystem&) = delete;
  ProxyResolverFactoryForSystem& operator=(
      const ProxyResolverFactoryForSystem&) = delete;

  std::unique_ptr<ProxyResolverFactory> CreateProxyResolverFactory() override {
#if BUILDFLAG(IS_WIN)
    return std::make_unique<ProxyResolverFactoryWinHttp>();
#elif BUILDFLAG(IS_APPLE)
    return std::make_unique<ProxyResolverFactoryApple>();
#else
    NOTREACHED();
#endif
  }

  static bool IsSupported() {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_APPLE)
    return true;
#else
    return false;
#endif
  }
};

std::unique_ptr<ProxyResolverFactory> CreateSystemProxyResolverFactory() {
#if BUILDFLAG(IS_APPLE)
  // `ProxyResolverApple` is asynchronous and cancellable under this feature, so
  // it does not need `MultiThreadedProxyResolver`.
  if (base::FeatureList::IsEnabled(features::kAsyncProxyResolverApple)) {
    return std::make_unique<ProxyResolverFactoryApple>();
  }
#endif
  return std::make_unique<ProxyResolverFactoryForSystem>(kDefaultNumPacThreads);
}

class ProxyResolverFactoryForNullResolver : public ProxyResolverFactory {
 public:
  ProxyResolverFactoryForNullResolver() : ProxyResolverFactory(false) {}

  ProxyResolverFactoryForNullResolver(
      const ProxyResolverFactoryForNullResolver&) = delete;
  ProxyResolverFactoryForNullResolver& operator=(
      const ProxyResolverFactoryForNullResolver&) = delete;

  // ProxyResolverFactory overrides.
  int CreateProxyResolver(const scoped_refptr<PacFileData>& pac_script,
                          std::unique_ptr<ProxyResolver>* resolver,
                          CompletionOnceCallback callback,
                          std::unique_ptr<Request>* request) override {
    *resolver = std::make_unique<ProxyResolverNull>();
    return OK;
  }
};

class ProxyResolverFactoryForPacResult : public ProxyResolverFactory {
 public:
  explicit ProxyResolverFactoryForPacResult(const std::string& pac_string)
      : ProxyResolverFactory(false), pac_string_(pac_string) {}

  ProxyResolverFactoryForPacResult(const ProxyResolverFactoryForPacResult&) =
      delete;
  ProxyResolverFactoryForPacResult& operator=(
      const ProxyResolverFactoryForPacResult&) = delete;

  // ProxyResolverFactory override.
  int CreateProxyResolver(const scoped_refptr<PacFileData>& pac_script,
                          std::unique_ptr<ProxyResolver>* resolver,
                          CompletionOnceCallback callback,
                          std::unique_ptr<Request>* request) override {
    *resolver = std::make_unique<ProxyResolverFromPacString>(pac_string_);
    return OK;
  }

 private:
  const std::string pac_string_;
};

class ProxyResolverFactoryForProxyChains : public ProxyResolverFactory {
 public:
  explicit ProxyResolverFactoryForProxyChains(
      const std::vector<ProxyChain>& proxy_chains)
      : ProxyResolverFactory(false), proxy_chains_(proxy_chains) {}

  ProxyResolverFactoryForProxyChains(
      const ProxyResolverFactoryForProxyChains&) = delete;
  ProxyResolverFactoryForProxyChains& operator=(
      const ProxyResolverFactoryForProxyChains&) = delete;

  // ProxyResolverFactory override.
  int CreateProxyResolver(const scoped_refptr<PacFileData>& pac_script,
                          std::unique_ptr<ProxyResolver>* resolver,
                          CompletionOnceCallback callback,
                          std::unique_ptr<Request>* request) override {
    *resolver = std::make_unique<ProxyResolverFromProxyChains>(proxy_chains_);
    return OK;
  }

 private:
  const std::vector<ProxyChain> proxy_chains_;
};

// Returns NetLog parameters describing a proxy configuration change.
base::DictValue NetLogProxyConfigChangedParams(
    const std::optional<ProxyConfigWithAnnotation>* old_config,
    const ProxyConfigWithAnnotation* new_config) {
  base::DictValue dict;
  // The "old_config" is optional -- the first notification will not have
  // any "previous" configuration.
  if (old_config->has_value()) {
    dict.Set("old_config", (*old_config)->value().ToValue());
  }
  dict.Set("new_config", new_config->value().ToValue());
  return dict;
}

base::DictValue NetLogBadProxyListParams(const ProxyRetryInfoMap* retry_info) {
  base::DictValue dict;
  base::ListValue list;

  for (const auto& retry_info_pair : *retry_info) {
    list.Append(retry_info_pair.first.ToDebugString());
  }
  dict.Set("bad_proxy_list", std::move(list));
  return dict;
}

base::DictValue CreateDnsConditionNetLogParam(
    const ProxyConfig::ProxyOverrideRule::DnsProbeCondition& dns_condition) {
  base::DictValue dict;
  dict.Set("dns_condition", dns_condition.ToDict());
  return dict;
}

}  // namespace

// Adapts native system resolution to the configured service's resolver jobs.
class ConfiguredProxyResolutionService::SystemProxyResolver
    : public ProxyResolver {
 public:
  explicit SystemProxyResolver(
      std::unique_ptr<ProxyResolutionService> system_proxy_service)
      : service_(std::move(system_proxy_service)) {}

  int GetProxyForURL(const GURL& url,
                     const NetworkAnonymizationKey& network_anonymization_key,
                     ProxyInfo* results,
                     CompletionOnceCallback callback,
                     std::unique_ptr<Request>* request,
                     const NetLogWithSource& net_log) override {
    auto job = std::make_unique<SystemRequest>();
    const auto system_net_log = NetLogWithSource::Make(
        net_log.net_log(), NetLogSourceType::SYSTEM_PROXY_RESOLUTION);
    system_net_log.AddEventReferencingSource(
        NetLogEventType::SYSTEM_PROXY_RESOLUTION, net_log.source());
    net_log.AddEventReferencingSource(NetLogEventType::SYSTEM_PROXY_RESOLUTION,
                                      system_net_log.source());
    // Native resolution does not use the HTTP method, target network, or
    // priority. Delegate notifications stay in the configured service.
    int rv = service_->ResolveProxy(
        url, std::string(), network_anonymization_key,
        handles::kInvalidNetworkHandle, results, std::move(callback),
        &job->request, system_net_log, DEFAULT_PRIORITY);
    if (rv == ERR_IO_PENDING) {
      *request = std::move(job);
    }
    return rv;
  }

  void OnShutdown() { service_->OnShutdown(); }

 private:
  class SystemRequest : public ProxyResolver::Request {
   public:
    LoadState GetLoadState() override { return request->GetLoadState(); }

    std::unique_ptr<ProxyResolutionRequest> request;
  };

  const std::unique_ptr<ProxyResolutionService> service_;
};

// ConfiguredProxyResolutionService
// -----------------------------------------------------

ConfiguredProxyResolutionService::ConfiguredProxyResolutionService(
    std::unique_ptr<ProxyConfigService> config_service,
    std::unique_ptr<ProxyResolverFactory> resolver_factory,
    HostResolver* host_resolver_for_override_rules,
    NetLog* net_log,
    bool quick_check_enabled,
    bool enable_pac_runtime_backoff,
    std::unique_ptr<ProxyResolutionService> system_proxy_service)
    : config_service_(std::move(config_service)),
      system_proxy_resolver_(system_proxy_service
                                 ? std::make_unique<SystemProxyResolver>(
                                       std::move(system_proxy_service))
                                 : nullptr),
      resolver_factory_(std::move(resolver_factory)),
      host_resolver_for_override_rules_(host_resolver_for_override_rules),
      net_log_(net_log),
      stall_proxy_auto_config_delay_(
          base::Milliseconds(kDelayAfterNetworkChangesMs)),
      quick_check_enabled_(quick_check_enabled),
      enable_pac_runtime_backoff_(enable_pac_runtime_backoff) {
  NetworkChangeNotifier::AddIPAddressObserver(this);
  NetworkChangeNotifier::AddDNSObserver(this);
  config_service_->AddObserver(this);
}

ConfiguredProxyResolutionService::~ConfiguredProxyResolutionService() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  in_destruction_ = true;
  MaybeEndDynamicRoutingPause();
  NetworkChangeNotifier::RemoveIPAddressObserver(this);
  NetworkChangeNotifier::RemoveDNSObserver(this);
  config_service_->RemoveObserver(this);

  // Cancel any inprogress requests.
  // This cancels the internal requests, but leaves the responsibility of
  // canceling the high-level Request (by deleting it) to the client.
  // Since |pending_requests_| might be modified in one of the requests'
  // callbacks (if it deletes another request), iterating through the set in a
  // for-loop will not work.
  while (!pending_requests_.empty()) {
    ConfiguredProxyResolutionRequest* req = *pending_requests_.begin();
    req->OnAsyncResolutionComplete(ERR_ABORTED);
  }
}

int ConfiguredProxyResolutionService::ResolveProxy(
    const GURL& raw_url,
    const std::string& method,
    const NetworkAnonymizationKey& network_anonymization_key,
    handles::NetworkHandle target_network,
    ProxyInfo* result,
    CompletionOnceCallback callback,
    std::unique_ptr<ProxyResolutionRequest>* out_request,
    const NetLogWithSource& net_log,
    RequestPriority priority) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  DCHECK(!callback.is_null());
  DCHECK(out_request);

  net_log.BeginEvent(NetLogEventType::PROXY_RESOLUTION_SERVICE);

  // Notify our polling-based dependencies that a resolve is taking place.
  // This way they can schedule their polls in response to network activity.
  config_service_->OnLazyPoll();
  if (script_poller_.get()) {
    script_poller_->OnLazyPoll();
  }

  if (pac_resolver_state_ == PacResolverState::kNone) {
    ApplyProxyConfigIfAvailable();
  }

  // Sanitize the URL before passing it on to the proxy resolver (i.e. PAC
  // script). The goal is to remove sensitive data (like embedded user names
  // and password), and local data (i.e. reference fragment) which does not need
  // to be disclosed to the resolver.
  GURL url = SanitizeUrlForProxyResolution(raw_url);

  if (fetched_config_ && !host_resolver_for_override_rules_) {
    // A host resolver should always be configured in services which may receive
    // configurations with override rules.
    CHECK(fetched_config_->value().proxy_override_rules().empty());
  }

  // Check if the request can be completed right away. (This is the case when
  // using a direct connection for example).
  int rv = TryResolveSynchronously(url, net_log, result);
  if (rv != ERR_IO_PENDING) {
    rv = ProcessResolutionResult(url, network_anonymization_key, method, result,
                                 rv, net_log);
    return rv;
  }

  auto req = std::make_unique<ConfiguredProxyResolutionRequest>(
      this, url, method, network_anonymization_key, target_network, result,
      std::move(callback), net_log, priority);

  if (IsReady()) {
    // Start the resolve request.
    rv = req->Start();
    if (rv != ERR_IO_PENDING) {
      return req->FinalizeRequestResult(rv);
    }
  } else if (IsPacReady()) {
    req->PauseForDynamicRouting();
  } else {
    req->PauseForPacInit();
  }

  DCHECK_EQ(ERR_IO_PENDING, rv);
  DCHECK(!ContainsPendingRequest(req.get()));
  pending_requests_.insert(req.get());

  // Completion will be notified through |callback|, unless the caller cancels
  // the request using |out_request|.
  *out_request = std::move(req);
  return rv;  // ERR_IO_PENDING
}

void ConfiguredProxyResolutionService::ReportSuccess(const ProxyInfo& result) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);

  const ProxyRetryInfoMap& new_retry_info = result.proxy_retry_info();
  ProxyResolutionService::ProcessProxyRetryInfo(
      new_retry_info, proxy_retry_info_, proxy_delegate_);
  if (!new_retry_info.empty() && net_log_) {
    net_log_->AddGlobalEntry(NetLogEventType::BAD_PROXY_LIST_REPORTED, [&] {
      return NetLogBadProxyListParams(&new_retry_info);
    });
  }
}

void ConfiguredProxyResolutionService::SetPacFileFetchers(
    std::unique_ptr<PacFileFetcher> pac_file_fetcher,
    std::unique_ptr<DhcpPacFileFetcher> dhcp_pac_file_fetcher) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  PacResolverState previous_state =
      ResetProxyConfig(false, ShouldResetPacRetryStateForNextReset());
  pac_file_fetcher_ = std::move(pac_file_fetcher);
  dhcp_pac_file_fetcher_ = std::move(dhcp_pac_file_fetcher);
  if (previous_state != PacResolverState::kNone) {
    ApplyProxyConfigIfAvailable();
  }
}

PacFileFetcher* ConfiguredProxyResolutionService::GetPacFileFetcher() const {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return pac_file_fetcher_.get();
}

void ConfiguredProxyResolutionService::SetProxyDelegate(
    ProxyDelegate* delegate) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  DCHECK(!proxy_delegate_ || !delegate);
  proxy_delegate_ = delegate;
}

void ConfiguredProxyResolutionService::OnShutdown() {
  // Order here does not matter for correctness. |init_proxy_resolver_| is first
  // because shutting it down also cancels its requests using the fetcher.
  if (init_proxy_resolver_) {
    init_proxy_resolver_->OnShutdown();
  }
  if (pac_file_fetcher_) {
    pac_file_fetcher_->OnShutdown();
  }
  if (dhcp_pac_file_fetcher_) {
    dhcp_pac_file_fetcher_->OnShutdown();
  }
  if (system_proxy_resolver_) {
    system_proxy_resolver_->OnShutdown();
  }
}

const ProxyRetryInfoMap& ConfiguredProxyResolutionService::proxy_retry_info()
    const {
  return proxy_retry_info_;
}

void ConfiguredProxyResolutionService::ClearBadProxiesCache() {
  proxy_retry_info_.clear();
}

void ConfiguredProxyResolutionService::ForceReloadProxyConfig() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  preserve_pac_retry_state_for_next_reset_ = true;
  ResetProxyConfig(false, /*reset_pac_retry_state=*/false);
  ApplyProxyConfigIfAvailable();
}

bool ConfiguredProxyResolutionService::IsReady() const {
  return IsPacReady() && IsDynamicRoutesReady();
}

base::DictValue ConfiguredProxyResolutionService::GetProxyNetLogValues() {
  base::DictValue net_info_dict;
  if (system_proxy_resolver_) {
    net_info_dict.Set("baseline_proxy_resolver",
                      config_ && ShouldUseSystemProxyResolver(config_->value())
                          ? "system"
                          : "configured");
  }

  // Log Proxy Settings.
  {
    base::DictValue dict;
    if (fetched_config_) {
      dict.Set("original", fetched_config_->value().ToValue());
    }
    if (config_) {
      dict.Set("effective", config_->value().ToValue());
    }

    net_info_dict.Set(kNetInfoProxySettings, std::move(dict));
  }

  // Log Bad Proxies.
  net_info_dict.Set(kNetInfoBadProxies, BuildBadProxiesList(proxy_retry_info_));

  return net_info_dict;
}

bool ConfiguredProxyResolutionService::CastToConfiguredProxyResolutionService(
    ConfiguredProxyResolutionService** configured_proxy_resolution_service) {
  *configured_proxy_resolution_service = this;
  return true;
}

// static
std::unique_ptr<ConfiguredProxyResolutionService>
ConfiguredProxyResolutionService::CreateUsingSystemProxyResolver(
    std::unique_ptr<ProxyConfigService> proxy_config_service,
    HostResolver* host_resolver_for_override_rules,
    NetLog* net_log,
    bool quick_check_enabled,
    std::unique_ptr<ProxyResolutionService> system_proxy_service) {
  DCHECK(proxy_config_service);

  if (!ProxyResolverFactoryForSystem::IsSupported()) {
    VLOG(1) << "PAC support disabled because there is no system implementation";
    return CreateWithoutProxyResolver(std::move(proxy_config_service),
                                      host_resolver_for_override_rules, net_log,
                                      std::move(system_proxy_service));
  }

  return std::make_unique<ConfiguredProxyResolutionService>(
      std::move(proxy_config_service), CreateSystemProxyResolverFactory(),
      host_resolver_for_override_rules, net_log, quick_check_enabled,
      /*enable_pac_runtime_backoff=*/true, std::move(system_proxy_service));
}

// static
std::unique_ptr<ConfiguredProxyResolutionService>
ConfiguredProxyResolutionService::CreateWithoutProxyResolver(
    std::unique_ptr<ProxyConfigService> proxy_config_service,
    HostResolver* host_resolver_for_override_rules,
    NetLog* net_log,
    std::unique_ptr<ProxyResolutionService> system_proxy_service) {
  return std::make_unique<ConfiguredProxyResolutionService>(
      std::move(proxy_config_service),
      std::make_unique<ProxyResolverFactoryForNullResolver>(),
      host_resolver_for_override_rules, net_log,
      /*quick_check_enabled=*/false, /*enable_pac_runtime_backoff=*/false,
      std::move(system_proxy_service));
}

// static
std::unique_ptr<ConfiguredProxyResolutionService>
ConfiguredProxyResolutionService::CreateFixedForTest(
    const ProxyConfigWithAnnotation& pc) {
  // TODO(eroman): This isn't quite right, won't work if |pc| specifies
  //               a PAC script.
  return CreateUsingSystemProxyResolver(
      std::make_unique<ProxyConfigServiceFixed>(pc),
      /*host_resolver_for_override_rules=*/nullptr,
      /*net_log=*/nullptr, /*quick_check_enabled=*/true);
}

// static
std::unique_ptr<ConfiguredProxyResolutionService>
ConfiguredProxyResolutionService::CreateFixedForTest(
    const std::string& proxy,
    const NetworkTrafficAnnotationTag& traffic_annotation) {
  ProxyConfig proxy_config;
  proxy_config.proxy_rules().ParseFromString(proxy);
  ProxyConfigWithAnnotation annotated_config(proxy_config, traffic_annotation);
  return ConfiguredProxyResolutionService::CreateFixedForTest(annotated_config);
}

// static
std::unique_ptr<ConfiguredProxyResolutionService>
ConfiguredProxyResolutionService::CreateDirect() {
  // Use direct connections.
  return std::make_unique<ConfiguredProxyResolutionService>(
      std::make_unique<ProxyConfigServiceDirect>(),
      std::make_unique<ProxyResolverFactoryForNullResolver>(),
      /*host_resolver_for_override_rules=*/nullptr, /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);
}

// static
std::unique_ptr<ConfiguredProxyResolutionService>
ConfiguredProxyResolutionService::CreateFixedFromPacResultForTest(
    const std::string& pac_string,
    const NetworkTrafficAnnotationTag& traffic_annotation) {
  // We need the settings to contain an "automatic" setting, otherwise the
  // ProxyResolver dependency we give it will never be used.
  auto proxy_config_service = std::make_unique<ProxyConfigServiceFixed>(
      ProxyConfigWithAnnotation(ProxyConfig::CreateFromCustomPacURL(GURL(
                                    "https://my-pac-script.invalid/wpad.dat")),
                                traffic_annotation));

  return std::make_unique<ConfiguredProxyResolutionService>(
      std::move(proxy_config_service),
      std::make_unique<ProxyResolverFactoryForPacResult>(pac_string),
      /*host_resolver_for_override_rules=*/nullptr, /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);
}

// static
std::unique_ptr<ConfiguredProxyResolutionService>
ConfiguredProxyResolutionService::CreateFixedFromAutoDetectedPacResultForTest(
    const std::string& pac_string,
    const NetworkTrafficAnnotationTag& traffic_annotation) {
  auto proxy_config_service =
      std::make_unique<ProxyConfigServiceFixed>(ProxyConfigWithAnnotation(
          ProxyConfig::CreateAutoDetect(), traffic_annotation));

  return std::make_unique<ConfiguredProxyResolutionService>(
      std::move(proxy_config_service),
      std::make_unique<ProxyResolverFactoryForPacResult>(pac_string),
      /*host_resolver_for_override_rules=*/nullptr, /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);
}

// static
std::unique_ptr<ConfiguredProxyResolutionService>
ConfiguredProxyResolutionService::CreateFixedFromProxyChainsForTest(
    const std::vector<ProxyChain>& proxy_chains,
    const NetworkTrafficAnnotationTag& traffic_annotation) {
  // We need the settings to contain an "automatic" setting, otherwise the
  // ProxyResolver dependency we give it will never be used.
  auto proxy_config_service = std::make_unique<ProxyConfigServiceFixed>(
      ProxyConfigWithAnnotation(ProxyConfig::CreateFromCustomPacURL(GURL(
                                    "https://my-pac-script.invalid/wpad.dat")),
                                traffic_annotation));

  return std::make_unique<ConfiguredProxyResolutionService>(
      std::move(proxy_config_service),
      std::make_unique<ProxyResolverFactoryForProxyChains>(proxy_chains),
      /*host_resolver_for_override_rules=*/nullptr, /*net_log=*/nullptr,
      /*quick_check_enabled=*/true);
}

// static
const ConfiguredProxyResolutionService::PacPollPolicy*
ConfiguredProxyResolutionService::SetPacScriptPollPolicyForTesting(
    const PacPollPolicy* policy) {
  return PacFileDeciderPoller::SetPolicyForTesting(policy);  // IN-TEST
}

// static
std::unique_ptr<ConfiguredProxyResolutionService::PacPollPolicy>
ConfiguredProxyResolutionService::CreateDefaultPacPollPolicy() {
  return std::make_unique<DefaultPacPollPolicy>();
}

bool ConfiguredProxyResolutionService::IsPacReady() const {
  return pac_resolver_state_ == PacResolverState::kReady;
}

bool ConfiguredProxyResolutionService::IsDynamicRoutesReady() const {
  return !fetched_config_ || !fetched_config_->value()
                                  .dynamic_routing_config()
                                  .is_update_in_progress;
}

void ConfiguredProxyResolutionService::MaybeBeginDynamicRoutingPause() {
  CHECK(IsPacReady());
  CHECK(!IsDynamicRoutesReady());
  if (dynamic_routing_pause_start_time_.has_value()) {
    return;
  }
  ++dynamic_routing_pause_episode_id_;
  dynamic_routing_pause_start_time_ = TimeTicks::Now();
  paused_requests_in_episode_ = 0;
}

void ConfiguredProxyResolutionService::MaybeEndDynamicRoutingPause() {
  if (!dynamic_routing_pause_start_time_.has_value()) {
    return;
  }
  const base::TimeDelta duration =
      TimeTicks::Now() - *dynamic_routing_pause_start_time_;
  dynamic_routing_pause_start_time_.reset();
  const size_t paused_requests = std::exchange(paused_requests_in_episode_, 0);
  base::UmaHistogramMediumTimes(
      "Net.ProxyResolution.DynamicRoutingPause.Duration", duration);
  base::UmaHistogramCounts1000(
      "Net.ProxyResolution.DynamicRoutingPause.PausedRequestCount",
      paused_requests);
}

void ConfiguredProxyResolutionService::OnRequestPausedForDynamicRouting(
    ConfiguredProxyResolutionRequest* req) {
  CHECK(dynamic_routing_pause_start_time_.has_value());
  if (req->last_counted_dynamic_pause_episode_id() ==
      dynamic_routing_pause_episode_id_) {
    return;
  }
  req->set_last_counted_dynamic_pause_episode_id(
      dynamic_routing_pause_episode_id_);
  ++paused_requests_in_episode_;
}

bool ConfiguredProxyResolutionService::GetLoadStateIfAvailable(
    LoadState* load_state) const {
  if (pac_resolver_state_ == PacResolverState::kWaitingForInitProxyResolver) {
    *load_state = init_proxy_resolver_->GetLoadState();
    return true;
  }

  return false;
}

ProxyResolver* ConfiguredProxyResolutionService::GetProxyResolver() const {
  if (ShouldUseSystemProxyResolver(config_->value())) {
    return system_proxy_resolver_.get();
  }
  return resolver_.get();
}

HostResolver*
ConfiguredProxyResolutionService::GetHostResolverForOverrideRules() const {
  return host_resolver_for_override_rules_.get();
}

ConfiguredProxyResolutionService::PacResolverState
ConfiguredProxyResolutionService::ResetProxyConfig(bool reset_fetched_config,
                                                   bool reset_pac_retry_state) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  PacResolverState previous_state = pac_resolver_state_;

  permanent_error_ = OK;
  proxy_retry_info_.clear();
  script_poller_.reset();
  init_proxy_resolver_.reset();
  SuspendAllPendingRequests();
  resolver_.reset();
  config_ = std::nullopt;
  if (reset_pac_retry_state) {
    // Reset throttler on config reset (e.g., effective PAC URL/content changed
    // or network environment changed). This avoids carrying backoff across
    // different PAC scripts or configurations.
    pac_retry_throttler_.ResetRetryState();
  }
  if (reset_fetched_config) {
    fetched_config_ = std::nullopt;
  }
  pac_resolver_state_ = PacResolverState::kNone;

  return previous_state;
}

void ConfiguredProxyResolutionService::ApplyProxyConfigIfAvailable() {
  DCHECK_EQ(PacResolverState::kNone, pac_resolver_state_);

  config_service_->OnLazyPoll();

  // If we have already fetched the configuration, start applying it.
  if (fetched_config_) {
    InitializeUsingLastFetchedConfig();
    return;
  }

  // Otherwise we need to first fetch the configuration.
  MaybeEndDynamicRoutingPause();
  pac_resolver_state_ = PacResolverState::kWaitingForProxyConfig;

  // Retrieve the current proxy configuration from the ProxyConfigService.
  // If a configuration is not available yet, we will get called back later
  // by our ProxyConfigService::Observer once it changes.
  ProxyConfigWithAnnotation config;
  ProxyConfigService::ConfigAvailability availability =
      config_service_->GetLatestProxyConfig(&config);
  if (availability != ProxyConfigService::CONFIG_PENDING) {
    OnProxyConfigChanged(config, availability);
  }
}

void ConfiguredProxyResolutionService::OnInitProxyResolverComplete(int result) {
  DCHECK_EQ(PacResolverState::kWaitingForInitProxyResolver,
            pac_resolver_state_);
  DCHECK(init_proxy_resolver_.get());
  DCHECK(fetched_config_);
  DCHECK(fetched_config_->value().HasAutomaticSettings());
  ProxyConfig resolved_base_config;
  if (result == OK) {
    resolved_base_config = init_proxy_resolver_->GetEffectiveConfig().value();
  }

  // At this point we have decided which proxy settings to use (i.e. which PAC
  // script if any). We start up a background poller to periodically revisit
  // this decision. If the contents of the PAC script change, or if the
  // result of proxy auto-discovery changes, this poller will notice it and
  // will trigger a re-initialization using the newly discovered PAC.
  script_poller_ = std::make_unique<PacFileDeciderPoller>(
      base::BindRepeating(
          &ConfiguredProxyResolutionService::InitializeUsingDecidedConfig,
          base::Unretained(this)),
      fetched_config_.value(), resolver_factory_->expects_pac_bytes(),
      pac_file_fetcher_.get(), dhcp_pac_file_fetcher_.get(), result,
      init_proxy_resolver_->GetScriptData(), net_log_);
  script_poller_->set_quick_check_enabled(quick_check_enabled_);

  init_proxy_resolver_.reset();

  if (result == OK) {
    UpdateEffectiveConfig(std::move(resolved_base_config));
  } else if (fetched_config_->value().pac_mandatory()) {
    VLOG(1) << "Failed configuring with mandatory PAC script, blocking all "
               "traffic.";
    UpdateEffectiveConfig(fetched_config_->value());
    result = ERR_MANDATORY_PROXY_CONFIGURATION_FAILED;
  } else {
    VLOG(1) << "Failed configuring with PAC script, falling-back to manual "
               "proxy servers.";
    ProxyConfig fallback_config = fetched_config_->value();
    fallback_config.ClearAutomaticSettings();
    UpdateEffectiveConfig(std::move(fallback_config));
    result = OK;
  }
  permanent_error_ = result;

  // Resume any requests which we had to defer until the PAC script was
  // downloaded.
  SetPacReadyAndResumePendingRequests();
}

int ConfiguredProxyResolutionService::TryResolveSynchronously(
    const GURL& url,
    const NetLogWithSource& net_log,
    ProxyInfo* result) {
  DCHECK_NE(PacResolverState::kNone, pac_resolver_state_);

  if (!IsReady()) {
    // Still initializing (PAC fetch or PvD fetch in progress).
    return ERR_IO_PENDING;
  }

  if (std::optional<int> override_rv =
          TryResolveProxyOverrideRulesSynchronously(url, net_log, result)) {
    return *override_rv;
  }

  if (TryResolveDynamicRoutingRules(url, net_log, result)) {
    return OK;
  }

  return TryResolveBaseProxySynchronously(url, result);
}

std::optional<int>
ConfiguredProxyResolutionService::TryResolveProxyOverrideRulesSynchronously(
    const GURL& url,
    const NetLogWithSource& net_log,
    ProxyInfo* result) const {
  CHECK(IsReady());
  CHECK(fetched_config_);

  // Override rules are prioritized in the order that they are defined.
  for (const auto& rule : fetched_config_->value().proxy_override_rules()) {
    if (rule.MatchesDestination(url)) {
      if (rule.dns_conditions.empty()) {
        net_log.AddEvent(
            NetLogEventType::PROXY_RESOLUTION_OVERRIDE_RULE_APPLIED,
            [&] { return rule.ToDict(); });

        result->UseProxyList(rule.proxy_list);
        result->set_traffic_annotation(MutableNetworkTrafficAnnotationTag(
            fetched_config_->traffic_annotation()));
        return OK;
      }

      // If the first matching rule requires any DNS resolution, go to the
      // asynchronous path.
      return ERR_IO_PENDING;
    }
  }

  return std::nullopt;
}

bool ConfiguredProxyResolutionService::TryResolveDynamicRoutingRules(
    const GURL& url,
    const NetLogWithSource& net_log,
    ProxyInfo* result) const {
  CHECK(IsReady());
  CHECK(fetched_config_);

  for (const auto& rule :
       fetched_config_->value().dynamic_routing_config().routing_rules) {
    if (rule.MatchesDestination(url)) {
      net_log.AddEvent(NetLogEventType::PROXY_RESOLUTION_DYNAMIC_RULE_APPLIED,
                       [&] { return rule.ToDict(); });

      result->UseProxyList(rule.proxy_list);
      result->set_traffic_annotation(MutableNetworkTrafficAnnotationTag(
          fetched_config_->traffic_annotation()));
      return true;
    }
  }

  return false;
}

int ConfiguredProxyResolutionService::TryResolveBaseProxySynchronously(
    const GURL& url,
    ProxyInfo* result) {
  CHECK(IsReady());
  CHECK(config_);

  if (ShouldUseSystemProxyResolver(config_->value())) {
    if (ApplySystemImplicitBypassRules(url, result)) {
      return OK;
    }
    return ERR_IO_PENDING;
  }

  // If it was impossible to fetch or parse the PAC script, we cannot complete
  // the request here and bail out.
  if (permanent_error_ != OK) {
    // Before returning the permanent error check if the URL would have been
    // implicitly bypassed.
    if (ApplyPacBypassRules(url, result)) {
      return OK;
    }
    return permanent_error_;
  }

  // If using automatic settings and we are in a PAC runtime error backoff
  // window, avoid invoking the resolver. This prevents repeated PAC
  // evaluations (and re-fetches on some platforms) during the backoff period.
  if (config_->value().HasAutomaticSettings()) {
    if (enable_pac_runtime_backoff_ &&
        (pac_retry_throttler_.IsInBackoffWindow() ||
         pac_retry_throttler_.has_failed_during_current_load())) {
      if (config_->value().pac_mandatory()) {
        return ERR_MANDATORY_PROXY_CONFIGURATION_FAILED;
      }
      result->UseDirect();
      result->set_traffic_annotation(
          MutableNetworkTrafficAnnotationTag(config_->traffic_annotation()));
      return OK;
    }
    return ERR_IO_PENDING;  // Must submit the request to the proxy resolver.
  }

  // Use the manual proxy settings.
  config_->value().proxy_rules().Apply(url, result);
  result->set_traffic_annotation(
      MutableNetworkTrafficAnnotationTag(config_->traffic_annotation()));

  return OK;
}

int ConfiguredProxyResolutionService::ResolveBaseProxy(
    const GURL& url,
    const NetworkAnonymizationKey& network_anonymization_key,
    ProxyInfo* results,
    CompletionOnceCallback callback,
    std::unique_ptr<ProxyResolver::Request>* resolve_job,
    const NetLogWithSource& net_log) {
  int rv = TryResolveBaseProxySynchronously(url, results);
  if (rv != ERR_IO_PENDING) {
    return rv;
  }

  if (!ShouldUseSystemProxyResolver(config_->value()) &&
      ApplyPacBypassRules(url, results)) {
    return OK;
  }

  return GetProxyResolver()->GetProxyForURL(url, network_anonymization_key,
                                            results, std::move(callback),
                                            resolve_job, net_log);
}

void ConfiguredProxyResolutionService::SuspendAllPendingRequests() {
  if (!IsPacReady()) {
    return;
  }

  for (ConfiguredProxyResolutionRequest* req : pending_requests_) {
    req->PauseForPacInit();
  }

  // Also cancel any pending DNS resolution requests.
  host_resolution_requests_.clear();
}

void ConfiguredProxyResolutionService::SetPacReadyAndResumePendingRequests() {
  DCHECK(!init_proxy_resolver_.get());
  pac_resolver_state_ = PacResolverState::kReady;

  // Keep requests paused if a dynamic routing update is still in progress.
  if (!IsReady()) {
    MaybeBeginDynamicRoutingPause();
    for (ConfiguredProxyResolutionRequest* req : pending_requests_) {
      req->PauseForDynamicRouting();
    }
    return;
  }

  ResumeReadyPendingRequests();
}

void ConfiguredProxyResolutionService::ResumeReadyPendingRequests() {
  CHECK(IsReady());
  MaybeEndDynamicRoutingPause();

  // TODO(lilyhoughton): This is necessary because a callback invoked by
  // |ResumeOrCompleteSynchronously()| might delete |this|.  A better
  // solution would be to disallow synchronous callbacks altogether.
  base::WeakPtr<ConfiguredProxyResolutionService> weak_this =
      weak_ptr_factory_.GetWeakPtr();

  auto pending_requests_copy = pending_requests_;
  for (ConfiguredProxyResolutionRequest* req : pending_requests_copy) {
    if (!ContainsPendingRequest(req) || req->is_started()) {
      continue;
    }

    // Note that we re-check for synchronous completion, in case we are
    // no longer using a ProxyResolver (can happen if we fell-back to manual.)
    req->ResumeOrCompleteSynchronously();
    if (!weak_this || !IsReady()) {
      return;  // Synchronous callback deleted `this` or reset readiness.
    }
  }
}

bool ConfiguredProxyResolutionService::ContainsPendingRequest(
    ConfiguredProxyResolutionRequest* req) {
  return pending_requests_.count(req) == 1;
}

void ConfiguredProxyResolutionService::RemovePendingRequest(
    ConfiguredProxyResolutionRequest* req) {
  DCHECK(ContainsPendingRequest(req));
  pending_requests_.erase(req);
}

int ConfiguredProxyResolutionService::ProcessResolutionResult(
    const GURL& url,
    const NetworkAnonymizationKey& network_anonymization_key,
    const std::string& method,
    ProxyInfo* result,
    int result_code,
    const NetLogWithSource& net_log) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  const bool using_system_proxy_resolver =
      config_ && ShouldUseSystemProxyResolver(config_->value());

  // Log the result of the proxy resolution.
  if (result_code == OK) {
    // Allow the proxy delegate to interpose on the resolution decision,
    // possibly modifying the ProxyInfo.
    if (proxy_delegate_) {
      proxy_delegate_->OnResolveProxy(url, network_anonymization_key, method,
                                      proxy_retry_info_, result);
    }

    net_log.AddEvent(
        NetLogEventType::PROXY_RESOLUTION_SERVICE_RESOLVED_PROXY_LIST, [&] {
          base::DictValue dict;
          dict.Set("proxy_info", result->ToDebugString());
          return dict;
        });

    DeprioritizeBadProxyChains(proxy_retry_info_, result, net_log);
    // If we previously had PAC failures and now we have a successful
    // resolution while using a PAC resolver, reset the throttler.
    if (!using_system_proxy_resolver && enable_pac_runtime_backoff_ &&
        !pac_retry_throttler_.has_failed_during_current_load()) {
      ResetPacRetryThrottler();
    }
    net_log.EndEvent(NetLogEventType::PROXY_RESOLUTION_SERVICE);
  } else {
    net_log.AddEventWithNetErrorCode(
        NetLogEventType::PROXY_RESOLUTION_SERVICE_RESOLVED_PROXY_LIST,
        result_code);

    // Platform services already fall back to DIRECT on OS errors; preserve
    // non-OK completion codes, such as ERR_ABORTED during teardown.
    if (using_system_proxy_resolver) {
      net_log.EndEvent(NetLogEventType::PROXY_RESOLUTION_SERVICE);
      return result_code;
    }

    // Preserve the original resolver error for backoff/throttle decisions.
    const int resolver_error = result_code;
    bool reset_config = resolver_error == ERR_PAC_SCRIPT_TERMINATED;

    // During destruction, treat aborted outstanding requests under automatic
    // proxy configurations as mandatory failures so callers don't confuse
    // teardown with a successful DIRECT fallback.
    //
    // This can be observed because the service destructor sets
    // `in_destruction_ = true` and synchronously calls
    // OnAsyncResolutionComplete(ERR_ABORTED) on each pending request.
    // OnAsyncResolutionComplete removes the request from `pending_requests_`
    // and synchronously calls FinalizeRequestResult, which in turn calls
    // ProcessResolutionResult on this service, and then runs the user callback.
    if (resolver_error == ERR_ABORTED && in_destruction_ && !config_) {
      result_code = ERR_MANDATORY_PROXY_CONFIGURATION_FAILED;
      net_log.EndEvent(NetLogEventType::PROXY_RESOLUTION_SERVICE);
      return result_code;
    }

    if (config_) {
      if (!config_->value().pac_mandatory()) {
        // Fall-back to direct for non-mandatory PAC runtime errors or other
        // resolver failures.
        result->UseDirect();
        result_code = OK;
        if (proxy_delegate_) {
          proxy_delegate_->OnResolveProxy(url, network_anonymization_key,
                                          method, proxy_retry_info_, result);
        }
      } else {
        // Mandatory PAC: surface mandatory failure (unless original was a
        // crash that triggers reset; mapping still needed for callers).
        result_code = ERR_MANDATORY_PROXY_CONFIGURATION_FAILED;
      }
    }

    // End the NetLog event before resetting the config, as synchronous
    // re-initialization can destroy the completing request (and `net_log`).
    net_log.EndEvent(NetLogEventType::PROXY_RESOLUTION_SERVICE);

    if (reset_config) {
      ResetProxyConfig(false);
      if (!pending_requests_.empty()) {
        ApplyProxyConfigIfAvailable();
      } else {
        MaybeEndDynamicRoutingPause();
      }
    } else if (enable_pac_runtime_backoff_ &&
               resolver_error == ERR_PAC_SCRIPT_FAILED) {
      HandlePacScriptLoadError();
    }
  }

  return result_code;
}

void ConfiguredProxyResolutionService::UpdateEffectiveConfig(
    ProxyConfig base_config) {
  CHECK(fetched_config_);
  base_config.set_proxy_override_rules(
      fetched_config_->value().proxy_override_rules());
  base_config.set_dynamic_routing_config(
      fetched_config_->value().dynamic_routing_config());
  config_ = ProxyConfigWithAnnotation(std::move(base_config),
                                      fetched_config_->traffic_annotation());
}

void ConfiguredProxyResolutionService::InitializeUsingLastFetchedConfig() {
  ResetProxyConfig(false, ShouldResetPacRetryStateForNextReset());

  DCHECK(fetched_config_);
  if (ShouldUseSystemProxyResolver(fetched_config_->value()) ||
      !fetched_config_->value().HasAutomaticSettings()) {
    UpdateEffectiveConfig(fetched_config_->value());
    SetPacReadyAndResumePendingRequests();
    return;
  }

  // Start downloading + testing the PAC scripts for this new configuration.
  pac_resolver_state_ = PacResolverState::kWaitingForInitProxyResolver;

  // If we changed networks recently, we should delay running proxy auto-config.
  base::TimeDelta wait_delay = stall_proxy_autoconfig_until_ - TimeTicks::Now();

  init_proxy_resolver_ = std::make_unique<InitProxyResolver>();
  init_proxy_resolver_->set_quick_check_enabled(quick_check_enabled_);
  int rv = init_proxy_resolver_->Start(
      &resolver_, resolver_factory_.get(), pac_file_fetcher_.get(),
      dhcp_pac_file_fetcher_.get(), net_log_, fetched_config_.value(),
      wait_delay,
      base::BindOnce(
          &ConfiguredProxyResolutionService::OnInitProxyResolverComplete,
          base::Unretained(this)));

  if (rv != ERR_IO_PENDING) {
    OnInitProxyResolverComplete(rv);
  } else {
    MaybeEndDynamicRoutingPause();
  }
}

bool ConfiguredProxyResolutionService::ShouldUseSystemProxyResolver(
    const ProxyConfig& config) const {
  return system_proxy_resolver_ && config.from_system();
}

void ConfiguredProxyResolutionService::InitializeUsingDecidedConfig(
    int decider_result,
    const PacFileDataWithSource& script_data,
    const ProxyConfigWithAnnotation& effective_config) {
  DCHECK(fetched_config_);
  DCHECK(fetched_config_->value().HasAutomaticSettings());

  ResetProxyConfig(false, ShouldResetPacRetryStateForNextReset());

  pac_resolver_state_ = PacResolverState::kWaitingForInitProxyResolver;

  init_proxy_resolver_ = std::make_unique<InitProxyResolver>();
  int rv = init_proxy_resolver_->StartSkipDecider(
      &resolver_, resolver_factory_.get(), effective_config, decider_result,
      script_data,
      base::BindOnce(
          &ConfiguredProxyResolutionService::OnInitProxyResolverComplete,
          base::Unretained(this)));

  if (rv != ERR_IO_PENDING) {
    OnInitProxyResolverComplete(rv);
  } else {
    MaybeEndDynamicRoutingPause();
  }
}

std::optional<ResolveHostResult>
ConfiguredProxyResolutionService::RequestHostResolution(
    const ProxyConfig::ProxyOverrideRule::DnsProbeCondition& dns_condition,
    base::WeakPtr<ConfiguredProxyResolutionRequest> listener,
    const NetworkAnonymizationKey& network_anonymization_key,
    handles::NetworkHandle target_network,
    const NetLogWithSource& net_log,
    RequestPriority priority) {
  CHECK(host_resolver_for_override_rules_);

  HostResolver::ResolveHostParameters parameters;
  parameters.initial_priority = priority;

  auto sub_net_log = NetLogWithSource::Make(
      net_log.net_log(), NetLogSourceType::PROXY_OVERRIDE_HOST_RESOLUTION);

  std::unique_ptr<HostResolver::ResolveHostRequest> request;
  if (GURL::SchemeIsCryptographic(dns_condition.host.scheme())) {
    request = host_resolver_for_override_rules_->CreateRequest(
        dns_condition.host, network_anonymization_key, target_network,
        sub_net_log, parameters);
  } else {
    // If HTTPS DNS is not specified by the rule, remove the scheme as it may
    // fail if HTTPS DNS turns out to be supported for that domain
    // (crbug.com/469064221).
    request = host_resolver_for_override_rules_->CreateRequest(
        HostPortPair::FromSchemeHostPort(dns_condition.host),
        network_anonymization_key, target_network, sub_net_log, parameters);
  }

  // Link the two net log sources together.
  sub_net_log.AddEventReferencingSource(
      NetLogEventType::PROXY_OVERRIDE_HOST_RESOLUTION, net_log.source());
  net_log.AddEvent(NetLogEventType::PROXY_OVERRIDE_BEGIN_HOST_RESOLUTION, [&] {
    base::DictValue dict = CreateDnsConditionNetLogParam(dns_condition);
    sub_net_log.source().AddToEventParameters(dict);
    return dict;
  });

  // `request` is owned by `this`, this makes it safe to use `base::Unretained`
  // and pass a raw C++ pointer to `OnHostResolved`.
  int rv = request->Start(base::BindOnce(
      &ConfiguredProxyResolutionService::OnHostResolved, base::Unretained(this),
      request.get(), std::move(listener), dns_condition.host));
  if (rv != ERR_IO_PENDING) {
    return ResolveHostResult(rv, *request);
  }

  host_resolution_requests_.insert(std::move(request));
  return std::nullopt;
}

void ConfiguredProxyResolutionService::OnHostResolved(
    HostResolver::ResolveHostRequest* request,
    base::WeakPtr<ConfiguredProxyResolutionRequest> listener,
    const url::SchemeHostPort& scheme_host_port,
    int net_error) {
  auto request_it = host_resolution_requests_.find(request);
  CHECK(request_it != host_resolution_requests_.end());

  auto node = host_resolution_requests_.extract(request_it);
  std::unique_ptr<HostResolver::ResolveHostRequest> owned_request =
      std::move(node.value());

  ResolveHostResult result(net_error, *owned_request);
  if (listener) {
    listener->OnDnsHostResolved(scheme_host_port, result);
  }
}

void ConfiguredProxyResolutionService::OnIPAddressChanged(
    NetworkChangeNotifier::IPAddressChangeType change_type) {
  // See the comment block by |kDelayAfterNetworkChangesMs| for info.
  stall_proxy_autoconfig_until_ =
      TimeTicks::Now() + stall_proxy_auto_config_delay_;

  // With a new network connection, using the proper proxy configuration for the
  // new connection may be essential for URL requests to work properly. Reset
  // the config to ensure new URL requests are blocked until the potential new
  // proxy configuration is loaded.
  PacResolverState previous_state =
      ResetProxyConfig(false, ShouldResetPacRetryStateForNextReset());
  if (previous_state != PacResolverState::kNone) {
    ApplyProxyConfigIfAvailable();
  }
}

void ConfiguredProxyResolutionService::OnDNSChanged() {
  // Do not fully reset proxy config on DNS change notifications. Instead,
  // inform the poller that it would be a good time to check for changes.
  //
  // While a change to DNS servers in use could lead to different WPAD results,
  // and thus a different proxy configuration, it is extremely unlikely to ever
  // be essential for that changed proxy configuration to be picked up
  // immediately. Either URL requests on the connection are generally working
  // fine without the proxy, or requests are already broken, leaving little harm
  // in letting a couple more requests fail until Chrome picks up the new proxy.
  if (script_poller_.get()) {
    script_poller_->OnLazyPoll();
  }
}

void ConfiguredProxyResolutionService::OnProxyConfigChanged(
    const ProxyConfigWithAnnotation& config,
    ProxyConfigService::ConfigAvailability availability) {
  // Retrieve the current proxy configuration from the ProxyConfigService.
  // If a configuration is not available yet, we will get called back later
  // by our ProxyConfigService::Observer once it changes.
  ProxyConfigWithAnnotation effective_config;
  switch (availability) {
    case ProxyConfigService::CONFIG_PENDING:
      // ProxyConfigService implementors should never pass CONFIG_PENDING.
      NOTREACHED() << "Proxy config change with CONFIG_PENDING availability!";
    case ProxyConfigService::CONFIG_VALID:
      effective_config = config;
      break;
    case ProxyConfigService::CONFIG_UNSET:
      effective_config = ProxyConfigWithAnnotation::CreateDirect();
      break;
  }

  // Emit the proxy settings change to the NetLog stream.
  if (net_log_) {
    net_log_->AddGlobalEntry(NetLogEventType::PROXY_CONFIG_CHANGED, [&] {
      return NetLogProxyConfigChangedParams(&fetched_config_,
                                            &effective_config);
    });
  }

  // Check if this update is PvD-only, we need to evaluate this against
  // `fetched_config_` before overwriting it with `effective_config` because
  // `config_` may have had its automatic settings stripped following a failed
  // initial PAC resolution.
  const bool is_dynamic_routing_only_update =
      fetched_config_.has_value() &&
      effective_config.value().EqualsIgnoringDynamicRouting(
          fetched_config_->value());

  // Set the new configuration as the most recently fetched one.
  fetched_config_ = effective_config;

  if (!is_dynamic_routing_only_update) {
    InitializeUsingLastFetchedConfig();
    return;
  }

  // For PvD-only updates, update in-place without resetting PAC deciders or
  // restarting service-level PAC script fetching (`init_proxy_resolver_`). If
  // PAC initialization is still in flight, `OnInitProxyResolverComplete()` will
  // apply `fetched_config_->dynamic_routing_config()` once PAC is ready.
  if (!IsPacReady()) {
    return;
  }

  CHECK(config_);
  UpdateEffectiveConfig(config_->value());

  const bool is_dynamic_routing_ready = IsReady();
  if (!is_dynamic_routing_ready) {
    MaybeBeginDynamicRoutingPause();
  }

  // Cancel any in-flight per-request PAC or system proxy resolutions so they
  // re-evaluate the updated higher-priority dynamic routing rules once ready,
  // while leaving any in-flight `ProxyOverrideRules` (POR) DNS probes running.
  for (ConfiguredProxyResolutionRequest* req : pending_requests_) {
    req->OnDynamicRoutingUpdated(is_dynamic_routing_ready);
  }

  if (!is_dynamic_routing_ready) {
    return;
  }

  ResumeReadyPendingRequests();
}

bool ConfiguredProxyResolutionService::ApplyPacBypassRules(const GURL& url,
                                                           ProxyInfo* results) {
  DCHECK(config_);

  if (ProxyHostMatchingRules::MatchesImplicitRules(url)) {
    results->UseDirectWithBypassedProxy();
    return true;
  }

  return false;
}

bool ConfiguredProxyResolutionService::ApplySystemImplicitBypassRules(
    const GURL& url,
    ProxyInfo* results) const {
  CHECK(config_);
  if (!ProxyHostMatchingRules::MatchesImplicitRules(url)) {
    return false;
  }

  const ProxyConfig& config = config_->value();
  // Always enforce implicit bypass for PAC/WPAD (even if manual bypass_rules
  // contains "<-loopback>"). For static manual proxies, honor explicit
  // "<-loopback>" exclusions.
  if (!config.HasAutomaticSettings() && !config.proxy_rules().empty() &&
      !config.proxy_rules().bypass_rules.Matches(
          url, config.proxy_rules().reverse_bypass)) {
    return false;
  }

  if (config.HasAutomaticSettings() || !config.proxy_rules().empty()) {
    results->UseDirectWithBypassedProxy();
  } else {
    results->UseDirect();
  }
  results->set_traffic_annotation(
      MutableNetworkTrafficAnnotationTag(config_->traffic_annotation()));
  return true;
}

void ConfiguredProxyResolutionService::HandlePacScriptLoadError() {
  // Delegate scheduling to the throttler (clears per-load flag on timer fire
  // and triggers ForceReloadProxyConfig via WeakPtr).
  pac_retry_throttler_.OnRuntimeFailure(
      base::BindOnce(&ConfiguredProxyResolutionService::ForceReloadProxyConfig,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ConfiguredProxyResolutionService::ResetPacRetryThrottler() {
  pac_retry_throttler_.ResetRetryState();
}

bool ConfiguredProxyResolutionService::ShouldResetPacRetryStateForNextReset() {
  if (!preserve_pac_retry_state_for_next_reset_) {
    return true;
  }
  preserve_pac_retry_state_for_next_reset_ = false;
  return false;
}

}  // namespace net
