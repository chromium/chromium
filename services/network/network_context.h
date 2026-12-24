// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_NETWORK_NETWORK_CONTEXT_H_
#define SERVICES_NETWORK_NETWORK_CONTEXT_H_

#include <stdint.h>

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/byte_size.h"
#include "base/component_export.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/hashing_lru_cache.h"
#include "base/containers/unique_ptr_adapters.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/types/pass_key.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "components/variations/variations.mojom.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "mojo/public/cpp/bindings/direct_receiver.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/remote_set.h"
#include "mojo/public/cpp/bindings/unique_receiver_set.h"
#include "net/base/network_isolation_key.h"
#include "net/base/reconnect_notifier.h"
#include "net/cert/cert_verifier.h"
#include "net/cert/cert_verify_result.h"
#include "net/cookies/cookie_setting_override.h"
#include "net/disk_cache/buildflags.h"
#include "net/dns/host_resolver.h"
#include "net/dns/public/dns_config_overrides.h"
#include "net/http/http_auth_preferences.h"
#include "net/http/http_cache.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_server_properties.h"
#include "net/net_buildflags.h"
#include "net/reporting/reporting_target_type.h"
#include "net/storage_access_api/status.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/cors/preflight_controller.h"
#include "services/network/http_cache_data_counter.h"
#include "services/network/http_cache_data_remover.h"
#include "services/network/logical_invalidation_store.h"
#include "services/network/network_qualities_pref_delegate.h"
#include "services/network/oblivious_http_request_handler.h"
#include "services/network/public/cpp/cors/origin_access_list.h"
#include "services/network/public/cpp/network_service_buildflags.h"
#include "services/network/public/cpp/originating_process_id.h"
#include "services/network/public/cpp/transferable_directory.h"
#include "services/network/public/mojom/clear_data_filter.mojom-forward.h"
#include "services/network/public/mojom/connection_change_observer_client.mojom.h"
#include "services/network/public/mojom/cookie_access_observer.mojom.h"
#include "services/network/public/mojom/cookie_manager.mojom-shared.h"
#include "services/network/public/mojom/host_resolver.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/network_context_client.mojom.h"
#include "services/network/public/mojom/network_service.mojom-forward.h"
#include "services/network/public/mojom/proxy_lookup_client.mojom.h"
#include "services/network/public/mojom/proxy_resolving_socket.mojom.h"
#include "services/network/public/mojom/restricted_cookie_manager.mojom.h"
#include "services/network/public/mojom/restricted_udp_socket.mojom.h"
#include "services/network/public/mojom/tcp_socket.mojom.h"
#include "services/network/public/mojom/udp_socket.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/public/mojom/url_loader_network_service_observer.mojom.h"
#include "services/network/public/mojom/websocket.mojom.h"
#include "services/network/resource_scheduler/resource_scheduler.h"
#include "services/network/restricted_cookie_manager.h"
#include "services/network/socket_factory.h"
#include "services/network/url_request_context_owner.h"
#include "services/network/web_bundle/web_bundle_manager.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "url/gurl.h"
#include "url/scheme_host_port.h"

#if BUILDFLAG(ENABLE_REPORTING)
#include "net/reporting/reporting_cache_observer.h"
#include "net/reporting/reporting_report.h"
#endif  // BUILDFLAG(ENABLE_REPORTING)

#if BUILDFLAG(IS_CT_SUPPORTED)
#include "services/network/public/mojom/ct_log_info.mojom-forward.h"
#endif

namespace base {
class UnguessableToken;
}  // namespace base

namespace net {
class CertVerifier;
class DelayedClientSocketFactory;
class HttpCache;
class HttpNetworkSession;
class HttpTransactionFactoryHandle;
class HostPortPair;
class IsolationInfo;
class NetworkAnonymizationKey;
class SSLClientContext;
class StaticHttpUserAgentSettings;
class URLRequestContext;
class URLRequestContextBuilder;
}  // namespace net

namespace net::device_bound_sessions {
struct CookieAccessCheckParams;
}  // namespace net::device_bound_sessions

namespace certificate_transparency {
class ChromeRequireCTDelegate;
}  // namespace certificate_transparency

namespace domain_reliability {
class DomainReliabilityMonitor;
}  // namespace domain_reliability

namespace url_matcher {
class URLMatcher;
}

namespace url_pattern {
class SimpleUrlPatternMatcher;
}

namespace network {
class CookieManager;
class HostResolver;
class MdnsResponderManager;
class MojoBackendFileOperationsFactory;
class NetworkService;
class NetworkServiceNetworkDelegate;
class P2PSocketManager;

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
class DeviceBoundSessionServiceDelegate;
#endif
class PendingTrustTokenStore;
class PrefetchCache;
class PrefetchMatchingURLLoaderFactory;
class ProxyCheckingHostResolverRequest;
class ProxyLookupRequest;
class ResourceSchedulerClient;
class SCTAuditingHandler;
class SQLiteTrustTokenPersister;
class SessionCleanupCookieStore;
class SharedDictionaryManager;
class SharedResourceChecker;
class WebSocketFactory;
class WebTransport;
class DeviceBoundSessionManager;
class LogicalInvalidationStore;

struct ResourceRequest;

// A NetworkContext creates and manages access to a URLRequestContext.
//
// When the network service is enabled, NetworkContexts are created through
// NetworkService's mojo interface and are owned jointly by the NetworkService
// and the mojo::Remote<NetworkContext> used to talk to them, and the
// NetworkContext is destroyed when either one is torn down.
class COMPONENT_EXPORT(NETWORK_SERVICE) NetworkContext
    : public mojom::NetworkContext
#if BUILDFLAG(ENABLE_REPORTING)
    ,
      public net::ReportingCacheObserver
#endif
{

 public:
  using OnConnectionCloseCallback =
      base::OnceCallback<void(NetworkContext* network_context)>;
  using OnURLRequestContextBuilderConfiguredCallback =
      base::OnceCallback<void(net::URLRequestContextBuilder*)>;

  NetworkContext(NetworkService* network_service,
                 mojo::PendingReceiver<mojom::NetworkContext> receiver,
                 mojom::NetworkContextParamsPtr params,
                 OnConnectionCloseCallback on_connection_close_callback =
                     OnConnectionCloseCallback());

  // DEPRECATED: Creates a NetworkContext that simply wraps a consumer-provided
  // URLRequestContext that is not owned by the NetworkContext.
  // TODO(mmenke):  Remove this constructor when the network service ships.
  NetworkContext(NetworkService* network_service,
                 mojo::PendingReceiver<mojom::NetworkContext> receiver,
                 net::URLRequestContext* url_request_context,
                 const std::vector<std::string>& cors_exempt_header_list);

  NetworkContext(base::PassKey<NetworkContext> pass_key,
                 NetworkService* network_service,
                 mojo::PendingReceiver<mojom::NetworkContext> receiver,
                 mojom::NetworkContextParamsPtr params,
                 OnConnectionCloseCallback on_connection_close_callback,
                 OnURLRequestContextBuilderConfiguredCallback
                     on_url_request_context_builder_configured);

  NetworkContext(const NetworkContext&) = delete;
  NetworkContext& operator=(const NetworkContext&) = delete;

  ~NetworkContext() override;

  static std::unique_ptr<NetworkContext> CreateForTesting(
      NetworkService* network_service,
      mojo::PendingReceiver<mojom::NetworkContext> receiver,
      mojom::NetworkContextParamsPtr params,
      OnURLRequestContextBuilderConfiguredCallback
          on_url_request_context_builder_configured);
  // Sets a global CertVerifier to use when initializing all profiles.
  static void SetCertVerifierForTesting(net::CertVerifier* cert_verifier);

  net::URLRequestContext* url_request_context() { return url_request_context_; }

#if BUILDFLAG(ENABLE_WEBSOCKETS)
  // Creates synthetic WEBSOCKET_ALIVE NetLog entries for pre-existing
  // WebSocket connections. Delegates to WebSocketFactory.
  void CreateNetLogEntriesForActiveWebSockets(
      net::NetLog::ThreadSafeObserver* observer) const;
#endif  // BUILDFLAG(ENABLE_WEBSOCKETS)

  NetworkService* network_service() const { return network_service_; }

  mojom::NetworkContextClient* client() {
    return client_.is_bound() ? client_.get() : nullptr;
  }

  mojom::URLLoaderNetworkServiceObserver*
  default_url_loader_network_observer() {
    return default_url_loader_network_observer_.is_bound()
               ? default_url_loader_network_observer_.get()
               : nullptr;
  }

  ResourceScheduler* resource_scheduler() { return resource_scheduler_.get(); }

  CookieManager* cookie_manager() { return cookie_manager_.get(); }

  const base::flat_set<std::string>* cors_exempt_header_list() const {
    return &cors_exempt_header_list_;
  }

#if BUILDFLAG(IS_ANDROID)
  const std::vector<std::unique_ptr<base::android::ApplicationStatusListener>>&
  app_status_listeners() const {
    return app_status_listeners_;
  }
#endif

  // Creates a URLLoaderFactory with a ResourceSchedulerClient specified. This
  // is used to reuse the existing ResourceSchedulerClient for cloned
  // URLLoaderFactory.
  void CreateURLLoaderFactory(
      mojo::PendingReceiver<mojom::URLLoaderFactory> receiver,
      mojom::URLLoaderFactoryParamsPtr params,
      scoped_refptr<ResourceSchedulerClient> resource_scheduler_client);

  // Creates a URLLoaderFactory with params specific to the
  // CertVerifierService. A URLLoaderFactory created by this function will be
  // used by a CertNetFetcherURLLoader to perform AIA and OCSP fetching.
  // These URLLoaderFactories should only ever be used by the
  // CertVerifierService, and should never be passed to a renderer.
  void CreateURLLoaderFactoryForCertNetFetcher(
      mojo::PendingReceiver<mojom::URLLoaderFactory> factory_receiver);

  // Enables DoH probes to be sent using this context whenever the DNS
  // configuration contains DoH servers.
  void ActivateDohProbes();

  // mojom::NetworkContext implementation:
  void SetClient(
      mojo::PendingRemote<mojom::NetworkContextClient> client) override;
  void CreateSocketFactory(
      mojo::PendingReceiver<mojom::SocketFactory> receiver) override;
  void CreateURLLoaderFactory(
      mojo::PendingReceiver<mojom::URLLoaderFactory> receiver,
      mojom::URLLoaderFactoryParamsPtr params) override;
  void ResetURLLoaderFactories() override;
  void CancelKeepaliveRequests(
      const std::vector<base::UnguessableToken>& tokens,
      CancelKeepaliveRequestsCallback callback) override;
  void GetViaObliviousHttp(
      mojom::ObliviousHttpRequestPtr request,
      mojo::PendingRemote<mojom::ObliviousHttpClient> client) override;
  void GetCookieManager(
      mojo::PendingReceiver<mojom::CookieManager> receiver) override;
  void GetRestrictedCookieManager(
      mojo::PendingReceiver<mojom::RestrictedCookieManager> receiver,
      mojom::RestrictedCookieManagerRole role,
      const url::Origin& origin,
      const net::IsolationInfo& isolation_info,
      const net::CookieSettingOverrides& cookie_setting_overrides,
      const net::CookieSettingOverrides& devtools_cookie_setting_overrides,
      bool prefer_bound_cookie_context,
      bool is_storage_access_potentially_allowed,
      mojo::PendingRemote<mojom::CookieAccessObserver> observer) override;
  void GetRestrictedDeviceBoundSessionManager(
      mojo::PendingReceiver<mojom::RestrictedDeviceBoundSessionManager>
          receiver,
      const url::Origin& origin,
      const net::IsolationInfo& isolation_info) override;
  void GetTrustTokenQueryAnswerer(
      mojo::PendingReceiver<mojom::TrustTokenQueryAnswerer> receiver,
      const url::Origin& top_frame_origin) override;
  void ClearTrustTokenData(mojom::ClearDataFilterPtr filter,
                           base::OnceClosure done) override;
  void ClearTrustTokenSessionOnlyData(
      ClearTrustTokenSessionOnlyDataCallback callback) override;
  void GetStoredTrustTokenCounts(
      GetStoredTrustTokenCountsCallback callback) override;
  void GetPrivateStateTokenRedemptionRecords(
      GetPrivateStateTokenRedemptionRecordsCallback callback) override;
  void DeleteStoredTrustTokens(
      const url::Origin& issuer,
      DeleteStoredTrustTokensCallback callback) override;
  void SetBlockTrustTokens(bool block) override;
  void ClearNetworkingHistoryBetween(
      base::Time start_time,
      base::Time end_time,
      base::OnceClosure completion_callback) override;
  void ClearHttpCache(base::Time start_time,
                      base::Time end_time,
                      mojom::ClearDataFilterPtr filter,
                      ClearHttpCacheCallback callback) override;
  void ClearHttpCacheLogically(
      base::Time start_time,
      base::Time end_time,
      mojom::ClearDataFilterPtr filter,
      ClearHttpCacheLogicallyCallback callback) override;
  void ComputeHttpCacheSize(base::Time start_time,
                            base::Time end_time,
                            ComputeHttpCacheSizeCallback callback) override;
  void NotifyBrowserIdle() override;
  void NotifyExternalCacheHit(const GURL& url,
                              const std::string& http_method,
                              const net::NetworkIsolationKey& key,
                              bool include_credentials) override;
#if BUILDFLAG(IS_ANDROID)
  void SetHttpCacheMaxSize(base::ByteSize http_cache_max_size,
                           bool force_initialization) override;
#endif  // BUILDFLAG(IS_ANDROID)
  void ClearCorsPreflightCache(
      mojom::ClearDataFilterPtr filter,
      ClearCorsPreflightCacheCallback callback) override;
  void ClearHostCache(mojom::ClearDataFilterPtr filter,
                      ClearHostCacheCallback callback) override;
  void ClearHttpAuthCache(base::Time start_time,
                          base::Time end_time,
                          mojom::ClearDataFilterPtr filter,
                          ClearHttpAuthCacheCallback callback) override;
  void ClearReportingCacheReports(
      mojom::ClearDataFilterPtr filter,
      ClearReportingCacheReportsCallback callback) override;
  void ClearReportingCacheClients(
      mojom::ClearDataFilterPtr filter,
      ClearReportingCacheClientsCallback callback) override;
  void ClearNetworkErrorLogging(
      mojom::ClearDataFilterPtr filter,
      ClearNetworkErrorLoggingCallback callback) override;
  void ClearDomainReliability(mojom::ClearDataFilterPtr filter,
                              DomainReliabilityClearMode mode,
                              ClearDomainReliabilityCallback callback) override;
  void CloseAllConnections(CloseAllConnectionsCallback callback) override;
  void CloseIdleConnections(CloseIdleConnectionsCallback callback) override;
  void SetNetworkConditions(
      const base::UnguessableToken& throttling_profile_id,
      const base::UnguessableToken& throttling_client_id,
      std::vector<mojom::MatchedNetworkConditionsPtr> conditions,
      bool block_p2p) override;

  void SetSocketLayerNetworkConditions(
      const base::UnguessableToken& throttling_profile_id,
      const base::UnguessableToken& throttling_client_id,
      uint64_t client_order,
      base::TimeDelta latency,
      double download_throughput_bytes_per_second,
      double upload_throughput_bytes_per_second) override;
  void ClearSocketLayerNetworkConditions(
      const base::UnguessableToken& throttling_profile_id,
      const base::UnguessableToken& throttling_client_id) override;

  scoped_refptr<net::HttpTransactionFactoryHandle>
  GetIsolatedTransactionFactory(
      const base::UnguessableToken& throttling_profile_id,
      const GURL& url);
  void SetAcceptLanguage(const std::string& new_accept_language) override;
  void SetEnableReferrers(bool enable_referrers) override;
#if BUILDFLAG(IS_CT_SUPPORTED)
  void SetCTPolicy(mojom::CTPolicyPtr ct_policy) override;
  void MaybeEnqueueSCTReport(
      const net::HostPortPair& host_port_pair,
      const net::X509Certificate* validated_certificate_chain,
      const net::SignedCertificateTimestampAndStatusList&
          signed_certificate_timestamps);
  void SetSCTAuditingMode(mojom::SCTAuditingMode mode) override;
  SCTAuditingHandler* sct_auditing_handler() {
    return sct_auditing_handler_.get();
  }
  void CanSendSCTAuditingReport(base::OnceCallback<void(bool)> callback);
  void OnNewSCTAuditingReportSent();
#endif  // BUILDFLAG(IS_CT_SUPPORTED)
  LogicalInvalidationStore* logical_invalidation_store() {
    return logical_invalidation_store_.get();
  }

  void CreateUDPSocket(
      mojo::PendingReceiver<mojom::UDPSocket> receiver,
      mojo::PendingRemote<mojom::UDPSocketListener> listener) override;
  void CreateRestrictedUDPSocket(
      const net::IPEndPoint& addr,
      mojom::RestrictedUDPSocketMode mode,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
      mojom::RestrictedUDPSocketParamsPtr params,
      mojo::PendingReceiver<mojom::RestrictedUDPSocket> receiver,
      mojo::PendingRemote<mojom::UDPSocketListener> listener,
      bool allow_multicast,
      bool allow_source_specific_multicast,
      mojom::NetworkContext::CreateRestrictedUDPSocketCallback callback)
      override;
  void CreateTCPServerSocket(
      const net::IPEndPoint& local_addr,
      mojom::TCPServerSocketOptionsPtr options,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
      mojo::PendingReceiver<mojom::TCPServerSocket> receiver,
      CreateTCPServerSocketCallback callback) override;
  void CreateTCPConnectedSocket(
      const std::optional<net::IPEndPoint>& local_addr,
      const net::AddressList& remote_addr_list,
      mojom::TCPConnectedSocketOptionsPtr tcp_connected_socket_options,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
      mojo::PendingReceiver<mojom::TCPConnectedSocket> receiver,
      mojo::PendingRemote<mojom::SocketObserver> observer,
      CreateTCPConnectedSocketCallback callback) override;
  void CreateTCPBoundSocket(
      const net::IPEndPoint& local_addr,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
      mojo::PendingReceiver<mojom::TCPBoundSocket> receiver,
      CreateTCPBoundSocketCallback callback) override;
  void CreateProxyResolvingSocketFactory(
      mojo::PendingReceiver<mojom::ProxyResolvingSocketFactory> receiver)
      override;
  void LookUpProxyForURL(
      const GURL& url,
      const net::NetworkAnonymizationKey& network_anonymization_key,
      mojo::PendingRemote<mojom::ProxyLookupClient> proxy_lookup_client)
      override;
  void ForceReloadProxyConfig(ForceReloadProxyConfigCallback callback) override;
  void ClearBadProxiesCache(ClearBadProxiesCacheCallback callback) override;
  void GetProxySettings(GetProxySettingsCallback callback) override;
  void CreateWebSocket(
      const GURL& url,
      const std::vector<std::string>& requested_protocols,
      net::StorageAccessApiStatus storage_access_api_status,
      const net::IsolationInfo& isolation_info,
      std::vector<mojom::HttpHeaderPtr> additional_headers,
      const network::OriginatingProcessId& process_id,
      const url::Origin& origin,
      network::mojom::ClientSecurityStatePtr client_security_state,
      uint32_t options,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
      mojo::PendingRemote<mojom::WebSocketHandshakeClient> handshake_client,
      mojo::PendingRemote<mojom::URLLoaderNetworkServiceObserver>
          url_loader_network_observer,
      mojo::PendingRemote<mojom::WebSocketAuthenticationHandler> auth_handler,
      mojo::PendingRemote<mojom::TrustedHeaderClient> header_client,
      const std::optional<base::UnguessableToken>& throttling_profile_id,
      const base::UnguessableToken& network_restrictions_id,
      mojom::IPAddressSpace target_address_space,
      std::optional<int64_t> target_network) override;
  void CreateWebTransport(
      const GURL& url,
      const url::Origin& origin,
      const net::NetworkAnonymizationKey& network_anonymization_key,
      std::vector<mojom::WebTransportCertificateFingerprintPtr> fingerprints,
      const std::vector<std::string>& application_protocols,
      mojom::WebTransportCongestionControl congestion_control,
      std::optional<uint16_t>
          anticipated_concurrent_incoming_unidirectional_streams,
      std::optional<uint16_t>
          anticipated_concurrent_incoming_bidirectional_streams,
      std::vector<net::HttpRequestHeaders::HeaderKeyValuePair>
          additional_headers,
      const std::optional<base::UnguessableToken>& throttling_profile_id,
      mojo::PendingRemote<mojom::WebTransportHandshakeClient> handshake_client,
      mojo::PendingRemote<mojom::URLLoaderNetworkServiceObserver>
          url_loader_network_observer,
      mojom::ClientSecurityStatePtr client_security_state,
      const base::UnguessableToken& network_restrictions_id) override;
  void CreateNetLogExporter(
      mojo::PendingReceiver<mojom::NetLogExporter> receiver) override;
  void ResolveHost(
      mojom::HostResolverHostPtr host,
      const net::NetworkAnonymizationKey& network_anonymization_key,
      mojom::ResolveHostParametersPtr optional_parameters,
      mojo::PendingRemote<mojom::ResolveHostClient> response_client) override;
  void CreateHostResolver(
      const std::optional<net::DnsConfigOverrides>& config_overrides,
      mojo::PendingReceiver<mojom::HostResolver> receiver) override;
  void VerifyCert(const scoped_refptr<net::X509Certificate>& certificate,
                  const net::HostPortPair& host_port,
                  const std::string& ocsp_response,
                  const std::string& sct_list,
                  VerifyCertCallback callback) override;
  void VerifyCertForSignedExchange(
      const scoped_refptr<net::X509Certificate>& certificate,
      const net::HostPortPair& host_port,
      const std::string& ocsp_response,
      const std::string& sct_list,
      VerifyCertCallback callback) override;
  void Verify2QwacCertBinding(
      const std::string& binding,
      const std::string& hostname,
      const scoped_refptr<net::X509Certificate>& tls_certificate,
      Verify2QwacCertBindingCallback callback) override;
  void AddHSTS(const std::string& host,
               base::Time expiry,
               bool include_subdomains,
               AddHSTSCallback callback) override;
  void IsHSTSActiveForHost(const std::string& host,
                           bool is_top_level_nav,
                           IsHSTSActiveForHostCallback callback) override;
  void GetHSTSState(const std::string& domain,
                    GetHSTSStateCallback callback) override;
  void DeleteDynamicDataForHost(
      const std::string& host,
      DeleteDynamicDataForHostCallback callback) override;
  void SetCorsOriginAccessListsForOrigin(
      const url::Origin& source_origin,
      std::vector<mojom::CorsOriginPatternPtr> allow_patterns,
      std::vector<mojom::CorsOriginPatternPtr> block_patterns,
      SetCorsOriginAccessListsForOriginCallback callback) override;
  void ReinitializeKeyPinningForTesting(
      ReinitializeKeyPinningForTestingCallback callback) override;
  void VerifyCertificateForTesting(
      const scoped_refptr<net::X509Certificate>& certificate,
      const std::string& hostname,
      const std::string& ocsp_response,
      const std::string& sct_list,
      VerifyCertificateForTestingCallback callback) override;
  void GetTrustAnchorIDsForTesting(
      GetTrustAnchorIDsForTestingCallback callback) override;
  void PreconnectSockets(
      uint32_t num_streams,
      const GURL& url,
      mojom::CredentialsMode credentials_mode,
      const net::NetworkAnonymizationKey& network_anonymization_key,
      const base::UnguessableToken& network_restrictions_id,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
      const std::optional<net::ConnectionKeepAliveConfig>& keepalive_config,
      mojo::PendingRemote<mojom::ConnectionChangeObserverClient>
          connection_change_observer_client) override;
#if BUILDFLAG(IS_P2P_ENABLED)
  void CreateP2PSocketManager(
      const net::NetworkAnonymizationKey& network_anonymization_key,
      const std::optional<base::UnguessableToken>& devtools_token,
      mojo::PendingRemote<mojom::P2PTrustedSocketManagerClient> client,
      mojo::PendingReceiver<mojom::P2PTrustedSocketManager>
          trusted_socket_manager,
      mojo::PendingReceiver<mojom::P2PSocketManager> socket_manager_receiver)
      override;
#endif  // BUILDFLAG(IS_P2P_ENABLED)
  void CreateMdnsResponder(
      mojo::PendingReceiver<mojom::MdnsResponder> responder_receiver) override;
  void SetDocumentReportingEndpoints(
      const base::UnguessableToken& reporting_source,
      const url::Origin& origin,
      const net::IsolationInfo& isolation_info,
      const base::flat_map<std::string, std::string>& endpoints) override;
  void SendReportsAndRemoveSource(
      const base::UnguessableToken& reporting_source) override;
  void SendReportsForSource(
      const base::UnguessableToken& reporting_source) override;
  void QueueReport(
      const std::string& type,
      const std::string& group,
      const GURL& url,
      const std::optional<base::UnguessableToken>& reporting_source,
      const net::NetworkAnonymizationKey& network_anonymization_key,
      base::DictValue body) override;
  void QueueEnterpriseReport(const std::string& type,
                             const std::string& group,
                             const GURL& url,
                             base::DictValue body) override;
  void QueueSignedExchangeReport(
      mojom::SignedExchangeReportPtr report,
      const net::NetworkAnonymizationKey& network_anonymization_key) override;
  void AddDomainReliabilityContextForTesting(
      const url::Origin& origin,
      const GURL& upload_url,
      AddDomainReliabilityContextForTestingCallback callback) override;
  void ForceDomainReliabilityUploadsForTesting(
      ForceDomainReliabilityUploadsForTestingCallback callback) override;
  void SetSplitAuthCacheByNetworkAnonymizationKey(
      bool split_auth_cache_by_network_anonymization_key) override;
  void SaveHttpAuthCacheProxyEntries(
      SaveHttpAuthCacheProxyEntriesCallback callback) override;
  void LoadHttpAuthCacheProxyEntries(
      const base::UnguessableToken& cache_key,
      LoadHttpAuthCacheProxyEntriesCallback callback) override;
  void AddAuthCacheEntry(
      const net::AuthChallengeInfo& challenge,
      const net::NetworkAnonymizationKey& network_anonymization_key,
      const net::AuthCredentials& credentials,
      AddAuthCacheEntryCallback callback) override;
  void SetCorsNonWildcardRequestHeadersSupport(bool value) override;

#if BUILDFLAG(IS_CHROMEOS)
  void LookupProxyAuthCredentials(
      const net::ProxyServer& proxy_server,
      const std::string& auth_scheme,
      const std::string& realm,
      LookupProxyAuthCredentialsCallback callback) override;
#endif
  void SetSharedDictionaryCacheMaxSize(
      std::optional<base::ByteSize> cache_max_size) override;
  void ClearSharedDictionaryCache(
      base::Time start_time,
      base::Time end_time,
      mojom::ClearDataFilterPtr filter,
      ClearSharedDictionaryCacheCallback callback) override;
  void ClearSharedDictionaryCacheForIsolationKey(
      const net::SharedDictionaryIsolationKey& isolation_key,
      ClearSharedDictionaryCacheForIsolationKeyCallback callback) override;
  void ClearSharedDictionarySessionOnlyData(
      ClearSharedDictionarySessionOnlyDataCallback callback) override;
  void ClearDeviceBoundSessionsSessionOnlyData(
      ClearDeviceBoundSessionsSessionOnlyDataCallback callback) override;
#if BUILDFLAG(ENABLE_DISK_CACHE_SQL_BACKEND)
  void RegisterHttpCacheClient(
      const net::NetworkIsolationKey& key,
      mojo::PendingRemote<network::mojom::SharedHttpCacheClientFactory>
          shared_http_cache_client) override;
#endif  // BUILDFLAG(ENABLE_DISK_CACHE_SQL_BACKEND)
  void GetSharedDictionaryUsageInfo(
      GetSharedDictionaryUsageInfoCallback callback) override;
  void GetSharedDictionaryInfo(
      const net::SharedDictionaryIsolationKey& isolation_key,
      GetSharedDictionaryInfoCallback callback) override;
  void GetSharedDictionaryOriginsBetween(
      base::Time start_time,
      base::Time end_time,
      GetSharedDictionaryOriginsBetweenCallback callback) override;
  void PreloadSharedDictionaryInfoForDocument(
      const std::vector<GURL>& urls,
      mojo::PendingReceiver<mojom::PreloadedSharedDictionaryInfoHandle>
          preload_handle) override;
  void HasPreloadedSharedDictionaryInfoForTesting(
      HasPreloadedSharedDictionaryInfoForTestingCallback callback) override;
  void FlushCachedClientCertIfNeeded(
      const net::HostPortPair& host,
      const scoped_refptr<net::X509Certificate>& certificate) override;
  void FlushMatchingCachedClientCert(
      const scoped_refptr<net::X509Certificate>& certificate) override;
  void FlushClientCertCache() override;
  void ClearClientCertCache(base::Time start_time,
                            base::Time end_time,
                            mojom::ClearDataFilterPtr filter,
                            ClearClientCertCacheCallback callback) override;
  void RestrictNetworkForIds(
      std::vector<mojom::IdAndAllowlistedPatternsPtr> ids_to_patterns,
      RestrictNetworkForIdsCallback callback) override;
  void ClearNetworkRestrictions(const std::vector<base::UnguessableToken>&
                                    network_restrictions_ids) override;
  void Prefetch(
      int32_t request_id,
      uint32_t options,
      const ResourceRequest& request,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
      const base::UnguessableToken& network_restrictions_id) override;

  void AddQuicHints(
      const std::vector<url::SchemeHostPort>& origins,
      const net::NetworkAnonymizationKey& network_anonymization_key) override;
  void AddWildcardQuicHints(
      std::vector<mojom::WildcardQuicHintPtr> hints) override;
  void SetTryQuicByDefault(bool enable) override;

  void SetVariationsHeaders(
      variations::mojom::VariationsHeadersPtr variations_headers) override;

  void Clone(mojo::PendingReceiver<mojom::NetworkContext> receiver) override;

  void GetDeviceBoundSessionManager(
      mojo::PendingReceiver<network::mojom::DeviceBoundSessionManager>
          device_bound_session_manager) override;

  bool HasCookieAccessForDeviceBoundSession(
      const net::device_bound_sessions::CookieAccessCheckParams& params);

  // Number of retired isolated throttling sessions still alive (i.e. still
  // referenced by in-flight requests' factory handles).
  size_t GetRetiredIsolatedSessionCountForTesting() const {
    return retired_isolated_sessions_.size();
  }

  void OnLogicalFilterAdded(const net::HttpCache::InvalidationFilter& filter,
                            base::OnceClosure callback = base::OnceClosure());
  void OnLogicalFilterRemoved(const net::HttpCache::InvalidationFilter& filter);

  // Removes a logical invalidation filter from every isolated throttling
  // session's cache (active and retired). Removal of a filter a cache never
  // received (e.g. a session created after installation) is a no-op.
  void RemoveInvalidationFilterFromIsolatedCaches(
      const net::HttpCache::InvalidationFilter& filter);

  void SetTLS13EarlyDataEnabled(bool enabled);

  // Destroys |request| when a proxy lookup completes.
  void OnProxyLookupComplete(ProxyLookupRequest* proxy_lookup_request);

  // Disables use of QUIC by the NetworkContext.
  void DisableQuic();

  // Destroys the specified factory. Called by the factory itself when it has
  // no open pipes.
  void DestroyURLLoaderFactory(
      PrefetchMatchingURLLoaderFactory* url_loader_factory);

  // Tracks active CorsURLLoaderFactory instances associated with a given
  // `network_restrictions_id` so that `ClearNetworkRestrictions` defers
  // removing a restriction entry until all factories referencing that ID have
  // been destroyed.
  void OnURLLoaderFactoryCreatedWithNetworkRestrictionsId(
      const base::UnguessableToken& network_restrictions_id);
  void OnURLLoaderFactoryDestroyedWithNetworkRestrictionsId(
      const base::UnguessableToken& network_restrictions_id);

  // Removes |transport| and destroys it.
  void Remove(WebTransport* transport);

  // The following methods are used to track the number of requests per process
  // and ensure it doesn't go over a reasonable limit.
  void LoaderCreated(const OriginatingProcessId& process_id);
  void LoaderDestroyed(const OriginatingProcessId& process_id);
  bool CanCreateLoader(const OriginatingProcessId& process_id);

  void set_max_loaders_per_process_for_testing(uint32_t count) {
    max_loaders_per_process_ = count;
  }

  uint32_t GetLoaderCountForTesting(
      const OriginatingProcessId& process_id) const;

  size_t GetNumOutstandingResolveHostRequestsForTesting() const;

  size_t pending_proxy_lookup_requests_for_testing() const {
    return proxy_lookup_requests_.size();
  }

  // Forces processing of shared cache eligible entries and calls the callback
  // when done.
  void ProcessSharedCacheEligibleEntriesForTesting(base::OnceClosure callback);

  void OnProxyCheckingHostResolverRequestComplete(
      ProxyCheckingHostResolverRequest* request);

  void set_network_qualities_pref_delegate_for_testing(
      std::unique_ptr<NetworkQualitiesPrefDelegate>
          network_qualities_pref_delegate) {
    network_qualities_pref_delegate_ =
        std::move(network_qualities_pref_delegate);
  }

  cors::PreflightController* cors_preflight_controller() {
    return &cors_preflight_controller_;
  }

  // Returns true if reports should unconditionally be sent without first
  // consulting NetworkContextClient.OnCanSendReportingReports()
  bool SkipReportingPermissionCheck() const;

  // Creates a new url loader factory bound to this network context. For use
  // inside the network service.
  void CreateTrustedUrlLoaderFactoryForNetworkService(
      mojo::PendingReceiver<mojom::URLLoaderFactory>
          url_loader_factory_pending_receiver);

  domain_reliability::DomainReliabilityMonitor* domain_reliability_monitor() {
    return domain_reliability_monitor_.get();
  }

  // The http_auth_dynamic_params_ would be used to populate
  // the |http_auth_merged_preferences| of the given NetworkContext.
  void OnHttpAuthDynamicParamsChanged(
      const mojom::HttpAuthDynamicParams*
          http_auth_dynamic_network_service_params);

  const net::HttpAuthPreferences* GetHttpAuthPreferences() const;

  // Remove the `observer` from `connection_change_observers_`.
  void RemoveConnectionChangeObserver(
      const net::ConnectionChangeNotifier::Observer* observer);

  size_t NumOpenWebTransports() const;
  WebTransport* GetWebTransportForTesting();

  size_t num_url_loader_factories_for_testing() const {
    return url_loader_factories_.size();
  }

  GURL GetNetworkRestrictionResponseUrlForTesting(
      const base::UnguessableToken& network_restrictions_id) const;

  // Maintains Trust Tokens protocol state
  // (https://github.com/WICG/trust-token-api). Used by URLLoader to check
  // preconditions before annotating requests with protocol-related headers
  // and to store information conveyed in the corresponding responses.
  //
  // May return null if Trust Tokens support is disabled.
  PendingTrustTokenStore* trust_token_store() {
    return trust_token_store_.get();
  }
  const PendingTrustTokenStore* trust_token_store() const {
    return trust_token_store_.get();
  }
  bool are_trust_tokens_blocked() const { return block_trust_tokens_; }

  WebBundleManager& GetWebBundleManager() { return web_bundle_manager_; }

  SharedDictionaryManager* GetSharedDictionaryManager() {
    return shared_dictionary_manager_.get();
  }

  SharedResourceChecker* GetSharedResourceChecker() {
    return shared_resource_checker_.get();
  }

  net::HttpCache* GetHttpCache();

  // Returns the current same-origin-policy exceptions.  For more details see
  // network::mojom::NetworkContextParams::cors_origin_access_list and
  // network::mojom::NetworkContext::SetCorsOriginAccessListsForOrigin.
  const cors::OriginAccessList& cors_origin_access_list() {
    return cors_origin_access_list_;
  }

  bool require_network_anonymization_key() const {
    return require_network_anonymization_key_;
  }

  bool acam_preflight_spec_conformant() const {
    return acam_preflight_spec_conformant_;
  }

  cors::NonWildcardRequestHeadersSupport
  cors_non_wildcard_request_headers_support() const {
    return cors_non_wildcard_request_headers_support_;
  }

#if BUILDFLAG(ENABLE_REPORTING)
  void AddReportingApiObserver(
      mojo::PendingRemote<network::mojom::ReportingApiObserver> observer)
      override;
  void OnReportAdded(const net::ReportingReport* service_report) override;
  void OnEndpointsUpdatedForOrigin(
      const std::vector<net::ReportingEndpoint>& endpoints) override;
  void OnReportUpdated(const net::ReportingReport* service_report) override;
  void OnReportingObserverDisconnect(mojo::RemoteSetElementId mojo_id);
  void AddVariationsHeadersToReportingRequest(const GURL& target_url,
                                              net::URLRequest* request);
#endif  // BUILDFLAG(ENABLE_REPORTING)

  // Checks whether network access for the network restrictions ID
  // `network_restrictions_id` and url `url` is allowed. See
  // `network_restrictions_ids_`. If the check fails for either enforced or
  // report-only Connection Allowlists that specify a reporting endpoint, this
  // method will queue a violation report.
  bool IsNetworkForNetworkRestrictionsIdAndUrlAllowed(
      const base::UnguessableToken& network_restrictions_id,
      const GURL& url,
      const net::NetworkAnonymizationKey& network_anonymization_key,
      bool is_redirect = false);

  // Checks whether host resolution is allowed for `host` given the network
  // restrictions ID `network_restrictions_id`. If the check fails for either
  // enforced or report-only Connection Allowlists that specify a reporting
  // endpoint, this method will queue a violation report.
  bool IsHostResolutionForNetworkRestrictionsIdAndHostAllowed(
      const base::UnguessableToken& network_restrictions_id,
      const mojom::HostResolverHost& host,
      const net::NetworkAnonymizationKey& network_anonymization_key);

 private:
  class NetworkContextHttpAuthPreferences : public net::HttpAuthPreferences {
   public:
    explicit NetworkContextHttpAuthPreferences(NetworkService* network_service);
    ~NetworkContextHttpAuthPreferences() override;
#if BUILDFLAG(IS_LINUX)
    bool AllowGssapiLibraryLoad() const override;
#endif  // BUILDFLAG(IS_LINUX)
   private:
    const raw_ptr<NetworkService> network_service_;
  };

  enum class CTVerificationMode {
    // Use specific to signed exchange logic
    // that requires certificate transparency compliance.
    kSignedExchange,
    // Use default certificate transparency verification logic
    // like in TLS.
    kTlsCertificate
  };

  // An isolated socket-layer throttling session. Each session has its own
  // socket factory, HttpNetworkSession (with independent socket pools), and
  // an in-memory HttpCache wrapping an HttpNetworkLayer. The in-memory cache
  // ensures normal HTTP caching semantics within the session, but starts
  // cold — it does not share cached entries with the primary session or
  // other isolated sessions.
  //
  // Ref-counted so that in-flight requests keep the session alive even
  // after it's removed from `isolated_sessions_` (e.g., when throttling is
  // disabled while requests are pending). The HttpTransactionFactoryHandle
  // holds a ref, and each URLRequest's override holds a ref to the handle.
  struct IsolatedSession : public base::RefCounted<IsolatedSession> {
    IsolatedSession();

    // Declaration order matters: `session` holds raw pointers into
    // `socket_factory` and `http_server_properties`, and `cache` /
    // `transaction_factory` wrap `session`, so members must be destroyed
    // bottom-up (reverse declaration order).
    std::unique_ptr<net::DelayedClientSocketFactory> socket_factory;
    // Isolated sessions get their own HttpServerProperties so that
    // simulation-induced failures (e.g. QUIC timeouts under simulated
    // delay) cannot mark alternative services broken for the primary
    // session, and vice versa.
    std::unique_ptr<net::HttpServerProperties> http_server_properties;
    std::unique_ptr<net::HttpNetworkSession> session;
    // The transaction factory stack. When the context has HTTP caching
    // enabled, `cache` wraps the stack and `transaction_factory` is null;
    // otherwise `transaction_factory` is the top of the stack and `cache`
    // is null.
    std::unique_ptr<net::HttpTransactionFactory> transaction_factory;
    std::unique_ptr<net::HttpCache> cache;
    scoped_refptr<net::HttpTransactionFactoryHandle> factory_handle;

   private:
    friend class base::RefCounted<IsolatedSession>;
    ~IsolatedSession();
  };

  // The isolated session applying a throttling client's socket-layer
  // conditions, if they throttle.
  struct ClientIsolatedSession {
    base::UnguessableToken throttling_client_id;
    uint64_t client_order;
    // Null if the client's conditions don't throttle, so that its requests use
    // the primary session.
    scoped_refptr<IsolatedSession> session;
  };

  // To be called back from CookieManager on settings change.
  void OnCookieManagerSettingsChanged();

  URLRequestContextOwner MakeURLRequestContext(
      mojo::PendingRemote<mojom::URLLoaderFactory>
          url_loader_factory_for_cert_net_fetcher,
      scoped_refptr<SessionCleanupCookieStore>,
      OnURLRequestContextBuilderConfiguredCallback
          on_url_request_context_builder_configured);
  scoped_refptr<SessionCleanupCookieStore> MakeSessionCleanupCookieStore()
      const;

  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // LINT.IfChange(ClearHttpCacheMode)
  enum class ClearHttpCacheMode {
    kPhysical = 0,
    kLogical = 1,
    kMaxValue = kLogical,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/network/enums.xml:NetworkServiceClearHttpCacheMode)

  void ClearHttpCacheInternal(base::Time start_time,
                              base::Time end_time,
                              mojom::ClearDataFilterPtr filter,
                              ClearHttpCacheMode mode,
                              base::OnceClosure callback);

  // Invoked when the HTTP cache was cleared. Invokes |callback|.
  void OnHttpCacheCleared(base::OnceClosure callback,
                          HttpCacheDataRemover* remover);

  void OnInvalidationFiltersLoaded(
      LogicalInvalidationStore::LoadResult result,
      std::vector<net::HttpCache::InvalidationFilter> filters);
  void StartHttpCacheDataRemover(mojom::ClearDataFilterPtr filter,
                                 base::Time start_time,
                                 base::Time end_time,
                                 base::OnceClosure done_callback);
  void UpdatePersistenceQueueOrSave(
      const net::HttpCache::InvalidationFilter& filter,
      std::vector<net::HttpCache::InvalidationFilter>* pending_queue,
      base::OnceClosure callback = base::OnceClosure());

  void OnHostResolverShutdown(HostResolver* resolver);

  // Invoked when the computation for ComputeHttpCacheSize() has been completed,
  // to report result to user via |callback| and clean things up.
  void OnHttpCacheSizeComputed(ComputeHttpCacheSizeCallback callback,
                               HttpCacheDataCounter* counter,
                               bool is_upper_limit,
                               int64_t result_or_error);

  // On connection errors the NetworkContext destroys itself.
  void OnConnectionError();

  // On disconnect of owned RCMs references need to be cleaned up.
  void OnRCMDisconnect(const network::RestrictedCookieManager* rcm);

  GURL GetHSTSRedirectForPreconnect(const GURL& original_url);

#if BUILDFLAG(IS_P2P_ENABLED)
  void DestroySocketManager(P2PSocketManager* socket_manager);
#endif  // BUILDFLAG(IS_P2P_ENABLED)

  void CanUploadDomainReliability(const url::Origin& origin,
                                  base::OnceCallback<void(bool)> callback);

  void VerifyCertInternal(
      const scoped_refptr<net::X509Certificate>& certificate,
      const net::HostPortPair& host_port,
      const std::string& ocsp_response,
      const std::string& sct_list,
      CTVerificationMode ct_verification_mode,
      VerifyCertCallback callback);

  void OnVerifyCertComplete(uint64_t cert_verify_id, int result);

#if BUILDFLAG(IS_DIRECTORY_TRANSFER_REQUIRED)
  void EnsureMounted(network::TransferableDirectory* directory);
#endif  // BUILDFLAG(IS_DIRECTORY_TRANSFER_REQUIRED)

  void InitializeCorsParams();

  // If |trust_token_store_| is backed by an asynchronously-constructed (e.g.,
  // SQL-based) persistence layer, |FinishConstructingTrustTokenStore|
  // constructs and populates |trust_token_store_| once the persister's
  // asynchronous initialization has finished.
  void FinishConstructingTrustTokenStore(
      std::unique_ptr<SQLiteTrustTokenPersister> persister);

  // Returns whether `scheme_host_port` is allowed to use all HTTP auth
  // schemes regardless of the AuthSchemes policy.
  // `scheme_host_port` is the challenging server origin or proxy address.
  // `target` determines whether to match against destination server patterns
  // (AUTH_SERVER via `url_matcher_`) or proxy patterns (AUTH_PROXY via
  // `proxy_url_matcher_`).
  bool IsAllowedToUseAllHttpAuthSchemes(
      const url::SchemeHostPort& scheme_host_port,
      net::HttpAuth::Target target);

  void InitializePrefetchURLLoaderFactory();

  void QueueReportInternal(
      const std::string& type,
      const std::string& group,
      const GURL& url,
      const std::optional<base::UnguessableToken>& reporting_source,
      const net::NetworkAnonymizationKey& network_anonymization_key,
      base::DictValue body,
      net::ReportingTargetType target_type);

  void QueueConnectionAllowlistReport(
      const GURL& context,
      const GURL& resource,
      const net::NetworkAnonymizationKey& key,
      const std::optional<base::UnguessableToken>& reporting_source,
      const std::string& group,
      bool enforced);

  uint32_t GetLoaderCount(const OriginatingProcessId& process_id) const;

  // Returns every live isolated session: active (in `isolated_sessions_`)
  // and retired (kept alive by in-flight requests). Sessions are returned
  // as refptrs so that a fan-out operation which reentrantly drops a
  // session's last external handle reference - e.g. CloseAllConnections()
  // aborting a request, which tears down its URLLoader - cannot destroy a
  // session while the iteration is still using it.
  std::vector<scoped_refptr<IsolatedSession>> GetAllIsolatedSessions();

  // Runs `function` on the non-null SSLClientContext of the primary session
  // and of every isolated session returned by GetAllIsolatedSessions(). Each
  // of them caches its own client certificate decisions.
  void ForEachSSLClientContext(
      base::FunctionRef<void(net::SSLClientContext*)> function);

  // Moves `session`, which the caller removed from `isolated_sessions_`, into
  // `retired_isolated_sessions_`. The session's handle stays functional, so
  // in-flight requests continue under their captured conditions; the session
  // is freed as soon as its last handle reference drains (which may be within
  // this very call).
  void RetireIsolatedSession(scoped_refptr<IsolatedSession> session);

  // Runs when the last reference to an isolated session's factory handle is
  // released; drops the (retired) session's tracking entries, freeing it.
  void OnIsolatedSessionHandleDestroyed(scoped_refptr<IsolatedSession> session);

  const raw_ptr<NetworkService> network_service_;

  mojo::Remote<mojom::NetworkContextClient> client_;

  std::unique_ptr<ResourceScheduler> resource_scheduler_;

  // Used only when network::features::kCompressionDictionaryTransport is
  // enabled.
  // Note: `url_request_context_owner_` indirectly holds a pointer to
  // `shared_dictionary_manager_` via URLRequestContext and HttpCache and
  // SharedDictionaryNetworkTransactionFactory. So `url_request_context_owner_`
  // needs to be defined after `shared_dictionary_manager_`.
  std::unique_ptr<SharedDictionaryManager> shared_dictionary_manager_;

  std::unique_ptr<domain_reliability::DomainReliabilityMonitor>
      domain_reliability_monitor_;

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
  // This must be declared before `url_request_context_owner_` because the
  // context builder takes a repeating callback referencing it via Unretained.
  std::unique_ptr<DeviceBoundSessionServiceDelegate>
      device_bound_session_service_delegate_;
#endif

  // Used by `http_auth_merged_preferences_`'s scheme filter, via
  // IsAllowedToUseAllHttpAuthSchemes(), so these must outlive the
  // URLRequestContext, and be declared before it.
  std::unique_ptr<url_matcher::URLMatcher> url_matcher_;
  std::unique_ptr<url_matcher::URLMatcher> proxy_url_matcher_;

  // Each network context holds its own HttpAuthPreferences.
  // The dynamic preferences of `NetworkService` and the static
  // preferences from `NetworkContext` are merged into
  // `http_auth_merged_preferences_` which is then used to create
  // HttpAuthHandlers via `NetworkContext::CreateHttpAuthHandlerFactory`.
  //
  // The URLRequestContext's HttpAuthHandlerFactory holds a raw pointer to this,
  // so it must outlive the URLRequestContext, and be declared before it.
  NetworkContextHttpAuthPreferences http_auth_merged_preferences_;

  // Holds owning pointer to |url_request_context_|. Will contain a nullptr for
  // |url_request_context| when the NetworkContextImpl doesn't own its own
  // URLRequestContext.
  URLRequestContextOwner url_request_context_owner_;

  raw_ptr<net::URLRequestContext> url_request_context_;

#if BUILDFLAG(ENABLE_REPORTING)
  bool is_observing_reporting_service_;
  mojo::RemoteSet<network::mojom::ReportingApiObserver>
      reporting_api_observers_;
#endif  // BUILDFLAG(ENABLE_REPORTING)

  // Owned by URLRequestContext.
  raw_ptr<NetworkServiceNetworkDelegate> network_delegate_ = nullptr;

  mojom::NetworkContextParamsPtr params_;

  // These must be below the URLRequestContext, so they're destroyed before it
  // is.
  // These should also be above receiver_ so the bindings are destroyed prior to
  // the callbacks themselves.
  // Pending removers are explicitly cleared in ~NetworkContext() to cancel
  // in-flight tasks prior to context teardown.
  std::vector<std::unique_ptr<HttpCacheDataRemover>> http_cache_data_removers_;
  std::vector<std::unique_ptr<HttpCacheDataCounter>> http_cache_data_counters_;
  std::set<std::unique_ptr<ProxyLookupRequest>, base::UniquePtrComparator>
      proxy_lookup_requests_;
  std::set<std::unique_ptr<ProxyCheckingHostResolverRequest>,
           base::UniquePtrComparator>
      proxy_checking_host_resolver_requests_;

  // If non-null, called when the mojo pipe for the NetworkContext is closed.
  OnConnectionCloseCallback on_connection_close_callback_;

#if BUILDFLAG(IS_ANDROID)
  std::vector<std::unique_ptr<base::android::ApplicationStatusListener>>
      app_status_listeners_;
#endif

  using Receiver = mojo::Receiver<mojom::NetworkContext>;
  using DirectReceiver = mojo::DirectReceiver<mojom::NetworkContext>;
  std::variant<Receiver, DirectReceiver> receiver_;

  // Holds secondary receivers bound via Clone(). Unlike `receiver_`,
  // disconnects on these receivers do not trigger
  // `on_connection_close_callback_`.
  mojo::ReceiverSet<mojom::NetworkContext> cloned_receivers_;
  std::unique_ptr<CookieManager> cookie_manager_;

  std::unique_ptr<SocketFactory> socket_factory_;

  mojo::UniqueReceiverSet<mojom::ProxyResolvingSocketFactory>
      proxy_resolving_socket_factories_;

  // One SocketFactory per CreateSocketFactory() pipe.
  mojo::UniqueReceiverSet<mojom::SocketFactory> socket_factories_;

  // See the comment for |trust_token_store()|.
  std::unique_ptr<PendingTrustTokenStore> trust_token_store_;

  // Ordering: this must be after |trust_token_store_| since the
  // TrustTokenQueryAnswerers are provided non-owning pointers to
  // |trust_token_store_|.
  mojo::UniqueReceiverSet<mojom::TrustTokenQueryAnswerer>
      trust_token_query_answerers_;

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
  // One manager per Document pipe. Ordering: this must be after
  // `url_request_context_owner_`, which owns the SessionService, and after
  // `cookie_manager_`, which owns the CookieSettings. Each manager holds
  // non-owning pointers to both, so it must be destroyed first.
  mojo::UniqueReceiverSet<mojom::RestrictedDeviceBoundSessionManager>
      restricted_device_bound_session_managers_;
#endif

  // Whether the user is blocking Trust Tokens, value provided by the
  // PrivacySandboxSettings service.
  bool block_trust_tokens_ = false;

#if BUILDFLAG(ENABLE_WEBSOCKETS)
  std::unique_ptr<WebSocketFactory> websocket_factory_;
#endif  // BUILDFLAG(ENABLE_WEBSOCKETS)

  std::set<std::unique_ptr<WebTransport>, base::UniquePtrComparator>
      web_transports_;

  // A count of outstanding requests per initiating process.
  std::map<OriginatingProcessId, uint32_t> loader_count_per_process_;

  static constexpr uint32_t kMaxOutstandingRequestsPerProcess = 2700;
  uint32_t max_loaders_per_process_ = kMaxOutstandingRequestsPerProcess;

#if BUILDFLAG(IS_P2P_ENABLED)
  base::flat_map<P2PSocketManager*, std::unique_ptr<P2PSocketManager>>
      socket_managers_;
#endif  // BUILDFLAG(IS_P2P_ENABLED)

#if BUILDFLAG(ENABLE_MDNS)
  std::unique_ptr<MdnsResponderManager> mdns_responder_manager_;
#endif  // BUILDFLAG(ENABLE_MDNS)

  mojo::UniqueReceiverSet<mojom::NetLogExporter> net_log_exporter_receivers_;

  // Ordering: this must be after |cookie_manager_| since members point to its
  // CookieSettings object.
  std::set<std::unique_ptr<network::RestrictedCookieManager>,
           base::UniquePtrComparator>
      restricted_cookie_managers_;

  // Owned by the URLRequestContext
  raw_ptr<net::StaticHttpUserAgentSettings> user_agent_settings_ = nullptr;

#if BUILDFLAG(IS_CT_SUPPORTED)
  scoped_refptr<certificate_transparency::ChromeRequireCTDelegate>
      require_ct_delegate_;

  std::unique_ptr<SCTAuditingHandler> sct_auditing_handler_;
#endif  // BUILDFLAG(IS_CT_SUPPORTED)

#if BUILDFLAG(IS_DIRECTORY_TRANSFER_REQUIRED)
  // Contains a list of closures that, when run, will dismount the shared
  // directories used by this NetworkClosure.
  std::vector<base::OnceClosure> dismount_closures_;
#endif  // BUILDFLAG(IS_DIRECTORY_TRANSFER_REQUIRED)

  // Created on-demand. Null if unused.
  std::unique_ptr<HostResolver> internal_host_resolver_;
  std::set<std::unique_ptr<HostResolver>, base::UniquePtrComparator>
      host_resolvers_;
  std::unique_ptr<net::HostResolver::ProbeRequest> doh_probes_request_;

  // Used for certificate verification.
  uint64_t next_cert_verify_id_ = 0;
  struct PendingCertVerify {
    PendingCertVerify();
    ~PendingCertVerify();

    // CertVerifyResult must be freed after the Request has been destructed.
    // So |result| must be written before |request|.
    std::unique_ptr<net::CertVerifyResult> result;
    std::unique_ptr<net::CertVerifier::Request> request;
    VerifyCertCallback callback;
    scoped_refptr<net::X509Certificate> certificate;
    net::HostPortPair host_port;
  };
  std::map<uint64_t, std::unique_ptr<PendingCertVerify>>
      cert_verifier_requests_;

  // Manages allowed origin access lists.
  cors::OriginAccessList cors_origin_access_list_;

  // Manages header keys that are allowed to be used in
  // ResourceRequest::cors_exempt_headers.
  base::flat_set<std::string> cors_exempt_header_list_;

  // Manages CORS preflight requests and its cache.
  cors::PreflightController cors_preflight_controller_;

  std::unique_ptr<NetworkQualitiesPrefDelegate>
      network_qualities_pref_delegate_;

  // Each network context holds its own WebBundleManager, which
  // manages the lifetiem of a WebBundleURLLoaderFactory object.
  WebBundleManager web_bundle_manager_;

  // The ohttp_handler_ needs to be destroyed before cookie_manager_, since it
  // depends on it indirectly through this context.
  ObliviousHttpRequestHandler ohttp_handler_;

  // Whether all external consumers are expected to provide a non-empty
  // NetworkAnonymizationKey with all requests. When set, enabled a variety of
  // DCHECKs on APIs used by external callers.
  bool require_network_anonymization_key_ = false;

  // Whether Access-Control-Allow-Methods matching in CORS preflight is done
  // according to the spec.
  bool acam_preflight_spec_conformant_ = true;

  // True once the destructor has been called. Used to guard against re-entrant
  // calls to DestroyURLLoaderFactory().
  bool is_destructing_ = false;

  // True if the Prefetch() method is enabled.
  // TODO(ricea): Remove this when it is enabled by default.
  const bool prefetch_enabled_;

  // Indicating whether
  // https://fetch.spec.whatwg.org/#cors-non-wildcard-request-header-name is
  // supported.
  cors::NonWildcardRequestHeadersSupport
      cors_non_wildcard_request_headers_support_;

  mojo::Remote<mojom::URLLoaderNetworkServiceObserver>
      default_url_loader_network_observer_;

  // CorsURLLoaderFactory assumes that fields owned by the NetworkContext always
  // live longer than the factory.  Therefore we want the factories to be
  // destroyed before other fields above.  This is accomplished by explicitly
  // clearing `url_loader_factories_` in the destructor.
  std::set<std::unique_ptr<PrefetchMatchingURLLoaderFactory>,
           base::UniquePtrComparator>
      url_loader_factories_;

  // Keep track of the existing `ConnectionChangeNotifiers`. These will be later
  // passed on to the corresponding session pools so that we can notify the
  // observers about reconnect events.
  std::set<std::unique_ptr<net::ConnectionChangeNotifier::Observer>,
           base::UniquePtrComparator>
      connection_change_observers_;

  scoped_refptr<MojoBackendFileOperationsFactory>
      http_cache_file_operations_factory_;

  // `NetworkRestriction` objects hold a set of enforced and report-only
  // URLPatterns to which a given initiator is allowed to connect, along
  // with reporting metadata for each.
  //
  // Initiators are identified via a network restrictions ID, inserted via
  // `RestrictNetworkForIds`. The relevant allowlists for a given ID are
  // checked in `IsNetworkForNetworkRestrictionsIdAndUrlAllowed`.
  //
  // For details on use cases, please see RestrictNetworkForIds in
  // `interface NetworkContext` in network_context.mojom.
  struct NetworkRestriction {
    NetworkRestriction();
    NetworkRestriction(NetworkRestriction&&);
    NetworkRestriction& operator=(NetworkRestriction&&);
    ~NetworkRestriction();
    std::optional<
        std::set<std::unique_ptr<url_pattern::SimpleUrlPatternMatcher>>>
        enforced_allowlisted_patterns;
    std::optional<std::string> enforced_reporting_endpoint;
    ConnectionAllowlist::RedirectBehavior enforced_redirect_behavior =
        ConnectionAllowlist::RedirectBehavior::kBlock;
    std::optional<
        std::set<std::unique_ptr<url_pattern::SimpleUrlPatternMatcher>>>
        report_only_allowlisted_patterns;
    std::optional<std::string> report_only_reporting_endpoint;
    ConnectionAllowlist::RedirectBehavior report_only_redirect_behavior =
        ConnectionAllowlist::RedirectBehavior::kBlock;
    GURL response_url;
    std::optional<base::UnguessableToken> reporting_source;
    bool pending_clear = false;
  };
  std::map<base::UnguessableToken, NetworkRestriction>
      network_restrictions_ids_;
  absl::flat_hash_map<base::UnguessableToken, size_t>
      url_loader_factory_count_per_network_restrictions_id_;

  // An LRU cache for in-progress prefetches. Created on first use.
  std::unique_ptr<PrefetchCache> prefetch_cache_;

  // The URLLoaderFactory to use for prefetches. Created on first use.
  mojo::Remote<mojom::URLLoaderFactory> prefetch_url_loader_factory_remote_;

  // Manager for device bound sessions.
  std::unique_ptr<DeviceBoundSessionManager> device_bound_session_manager_;

  std::unique_ptr<LogicalInvalidationStore> logical_invalidation_store_;

  bool initial_filters_loaded_ = false;
  std::vector<net::HttpCache::InvalidationFilter> pending_additions_;
  std::vector<net::HttpCache::InvalidationFilter> pending_removals_;

  // Used only when network::features::kCacheSharingForPervasiveResources is
  // enabled to determine if a given request is for a well-known
  // pervasive resource.
  // See https://chromestatus.com/feature/5202380930678784
  // This needs to be ordered after cookie_manager_ as it maintains a reference
  // to the cookie settings object from cookie_manager_.
  std::unique_ptr<SharedResourceChecker> shared_resource_checker_;

  // The variations headers to be used for the network context. These can be
  // updated from those passed via the initial params.
  variations::mojom::VariationsHeadersPtr variations_headers_;

  // Isolated throttling sessions (see IsolatedSession) by throttling profile:
  // one per client of the profile, sorted by `client_order`. Requests use the
  // conditions of their profile's first client, as legacy conditions apply
  // those of the first client that matches.
  std::map<base::UnguessableToken, std::vector<ClientIsolatedSession>>
      isolated_sessions_;

  // Sessions retired by a conditions update or clear but kept alive because
  // in-flight requests still hold refs to their factory handle. Tracked so
  // context-wide maintenance (cache/auth/cert clearing, DisableQuic,
  // connection closing) and ~NetworkContext still reach them; each entry is
  // removed by OnIsolatedSessionHandleDestroyed() the moment its last
  // in-flight handle reference is released.
  std::vector<scoped_refptr<IsolatedSession>> retired_isolated_sessions_;

  // The still-live factory handles of retired sessions (raw pointers, keyed
  // by session; entries are erased by OnIsolatedSessionHandleDestroyed()
  // just before a handle dies). Lets ~NetworkContext Reset() handles that
  // in-flight requests still hold, since retired sessions no longer
  // reference their handle themselves.
  std::map<IsolatedSession*, net::HttpTransactionFactoryHandle*>
      retired_isolated_session_handles_;

  // QUIC hints applied via AddQuicHints(), replayed into isolated sessions
  // created afterwards (hints are typically pushed at startup, before
  // DevTools enables throttling). Cleared alongside the primary
  // HttpServerProperties in ClearNetworkingHistoryBetween(). It has the same
  // capacity as the primary HttpServerProperties' own LRU, so hints the
  // primary has already evicted are not replayed into new isolated sessions.
  base::HashingLRUCacheSet<
      std::pair<url::SchemeHostPort, net::NetworkAnonymizationKey>>
      quic_hints_{net::HttpServerProperties::kMaxServerInfoEntries};

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<NetworkContext> weak_factory_{this};
};

}  // namespace network

#endif  // SERVICES_NETWORK_NETWORK_CONTEXT_H_
