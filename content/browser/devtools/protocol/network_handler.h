// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_DEVTOOLS_PROTOCOL_NETWORK_HANDLER_H_
#define CONTENT_BROWSER_DEVTOOLS_PROTOCOL_NETWORK_HANDLER_H_

#include <memory>
#include <optional>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/containers/unique_ptr_adapters.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/unguessable_token.h"
#include "content/browser/devtools/protocol/devtools_domain_handler.h"
#include "content/browser/devtools/protocol/network.h"
#include "content/browser/devtools/protocol/protocol.h"
#include "content/common/content_export.h"
#include "content/public/common/child_process_id.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "net/base/net_errors.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_setting_override.h"
#include "net/filter/source_stream_type.h"
#include "net/net_buildflags.h"
#include "services/network/public/mojom/devtools_observer.mojom-forward.h"
#include "services/network/public/mojom/http_raw_headers.mojom-forward.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/network_service.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/blink/public/mojom/devtools/devtools_network_event.mojom-forward.h"
#include "third_party/blink/public/mojom/loader/resource_load_info.mojom-shared.h"

#if BUILDFLAG(ENABLE_REPORTING)
#include "services/network/public/mojom/reporting_service.mojom.h"
#endif  // BUILDFLAG(ENABLE_REPORTING)

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
#include "services/network/public/mojom/device_bound_sessions.mojom.h"
#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)

namespace net {
class HttpRequestHeaders;
class SSLInfo;
class X509Certificate;
}  // namespace net

namespace network {
struct CorsErrorStatus;
struct ResourceRequest;
struct URLLoaderCompletionStatus;
namespace mojom {}
}  // namespace network

namespace content {
class BrowserContext;
class DevToolsAgentHostClient;
class DevToolsAgentHostImpl;
class DevToolsIOContext;
class DevToolsResponseStore;
class RenderFrameHostImpl;
class NavigationRequest;
class SignedExchangeEnvelope;
class StoragePartition;
class StoragePartitionImpl;
struct SignedExchangeError;

namespace protocol {
class BackgroundSyncRestorer;
class DevToolsNetworkResourceLoader;

class NetworkHandler : public DevToolsDomainHandler,
#if BUILDFLAG(ENABLE_REPORTING)
                       public network::mojom::ReportingApiObserver,
#endif  // BUILDFLAG(ENABLE_REPORTING)
#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
                       public network::mojom::DeviceBoundSessionEventObserver,
#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
                       public Network::Backend {
 public:
  NetworkHandler(const std::string& host_id,
                 const base::UnguessableToken& devtools_token,
                 DevToolsIOContext* io_context,
                 DevToolsSession* session,
                 DevToolsAgentHostClient* client,
                 base::OnceClosure cleanup_after_modifications_callback =
                     base::OnceClosure());

  NetworkHandler(const NetworkHandler&) = delete;
  NetworkHandler& operator=(const NetworkHandler&) = delete;

  ~NetworkHandler() override;

  CONTENT_EXPORT static std::vector<NetworkHandler*> ForAgentHost(
      DevToolsAgentHostImpl* host);

  static std::string NetErrorToString(int net_error);
  static const char* ResourceTypeToString(
      blink::mojom::ResourceType resource_type);
  static std::unique_ptr<Array<Network::Cookie>> BuildCookieArray(
      const std::vector<net::CanonicalCookie>& cookie_list);
  static void SetCookies(
      StoragePartition* storage_partition,
      std::unique_ptr<protocol::Array<Network::CookieParam>> cookies,
      DevToolsAgentHostClient& client,
      bool is_webui,
      base::OnceCallback<void(bool)> callback);

  static bool CanAccessCookie(DevToolsAgentHostClient& client,
                              bool is_webui,
                              const net::CanonicalCookie& cookie);

  bool CanAccessCookie(const net::CanonicalCookie& cookie) const;

  void Wire(UberDispatcher* dispatcher) override;
  void SetRenderer(int render_process_id,
                   RenderFrameHostImpl* frame_host) override;

  Response Enable(std::optional<int> max_total_size,
                  std::optional<int> max_resource_size,
                  std::optional<int> max_post_data_size,
                  std::optional<bool> report_direct_socket_traffic,
                  std::optional<bool> enable_durable_messages) override;
  Response Disable() override;

  // Used to set a storage partition for a service worker agent host
  // before the service worker agent host has a renderer. The storage
  // partition will be updated via SetRenderer once the renderer is available.
  CONTENT_EXPORT void SetStoragePartition(StoragePartition* storage_partition);

#if BUILDFLAG(ENABLE_REPORTING)
  void OnReportAdded(const net::ReportingReport& report) override;
  void OnReportUpdated(const net::ReportingReport& report) override;
  void OnEndpointsUpdatedForOrigin(
      const std::vector<net::ReportingEndpoint>& endpoints) override;
  std::unique_ptr<protocol::Network::ReportingApiReport> BuildProtocolReport(
      const net::ReportingReport& report);
  std::unique_ptr<protocol::Network::ReportingApiEndpoint>
  BuildProtocolEndpoint(const net::ReportingEndpoint& endpoint);
#endif  // BUILDFLAG(ENABLE_REPORTING)

  Response EnableReportingApi(bool enable) override;

#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
  void AddDeviceBoundSessionDisplays(
      const std::vector<::net::device_bound_sessions::SessionDisplay>&
          session_displays) override;
  void OnDeviceBoundSessionEventReceived(
      const ::net::device_bound_sessions::SessionEvent& event) override;
#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)

  Response EnableDeviceBoundSessions(bool enable) override;
  Response DeleteDeviceBoundSession(
      std::unique_ptr<protocol::Network::DeviceBoundSessionKey> key) override;

  Response FetchSchemefulSite(const std::string& origin,
                              std::string* schemeful_site) override;

  void ConfigureDurableMessages(
      std::optional<int> max_total_size,
      std::optional<int> max_resource_size,
      std::unique_ptr<ConfigureDurableMessagesCallback> callback) override;

  Response SetCacheDisabled(bool cache_disabled) override;

  void ClearBrowserCache(
      std::unique_ptr<ClearBrowserCacheCallback> callback) override;

  void ClearBrowserCookies(
      std::unique_ptr<ClearBrowserCookiesCallback> callback) override;

  void GetCookies(std::unique_ptr<protocol::Array<String>> urls,
                  std::unique_ptr<GetCookiesCallback> callback) override;
  void GetAllCookies(std::unique_ptr<GetAllCookiesCallback> callback) override;
  void DeleteCookies(const std::string& name,
                     std::optional<std::string> url,
                     std::optional<std::string> domain,
                     std::optional<std::string> path,
                     std::unique_ptr<Network::CookiePartitionKey> partition_key,
                     std::unique_ptr<DeleteCookiesCallback> callback) override;
  void SetCookie(const std::string& name,
                 const std::string& value,
                 std::optional<std::string> url,
                 std::optional<std::string> domain,
                 std::optional<std::string> path,
                 std::optional<bool> secure,
                 std::optional<bool> http_only,
                 std::optional<std::string> same_site,
                 std::optional<double> expires,
                 std::optional<std::string> priority,
                 std::optional<std::string> source_scheme,
                 std::optional<int> source_port,
                 std::unique_ptr<Network::CookiePartitionKey> partition_key,
                 std::unique_ptr<SetCookieCallback> callback) override;
  void SetCookies(
      std::unique_ptr<protocol::Array<Network::CookieParam>> cookies,
      std::unique_ptr<SetCookiesCallback> callback) override;

  Response SetExtraHTTPHeaders(
      std::unique_ptr<Network::Headers> headers) override;
  Response CanEmulateNetworkConditions(bool* result) override;
  Response EmulateNetworkConditions(
      bool offline,
      double latency,
      double download_throughput,
      double upload_throughput,
      std::optional<protocol::Network::ConnectionType> connection_type,
      std::optional<double> packet_loss,
      std::optional<int> packet_queue_length,
      std::optional<bool> packet_reordering) override;
  Response EmulateNetworkConditionsByRule(
      std::optional<bool> offline,
      std::optional<bool> emulate_offline_service_worker,
      std::unique_ptr<protocol::Array<protocol::Network::NetworkConditions>>
          matched_network_conditions,
      std::optional<bool> block_p2p,
      std::unique_ptr<protocol::Array<String>>* rule_ids_result) override;
  Response SetBypassServiceWorker(bool bypass) override;

  void GetResponseBody(
      const String& request_id,
      std::unique_ptr<GetResponseBodyCallback> callback) override;
  void SearchInResponseBody(
      const std::string& request_id,
      const std::string& query,
      std::optional<bool> case_sensitive,
      std::optional<bool> is_regex,
      std::unique_ptr<SearchInResponseBodyCallback> callback) override;

  void ApplyOverrides(net::HttpRequestHeaders* headers,
                      bool* skip_service_worker,
                      bool* disable_cache,
                      GURL* referrer_override);
  void ApplyCookieControlsOverrides(net::CookieSettingOverrides& overrides);
  void PrefetchRequestWillBeSent(
      const std::string& request_id,
      const network::ResourceRequest& request,
      const GURL& initiator_url,
      std::optional<std::string> frame_token,
      base::TimeTicks timestamp,
      std::optional<
          std::pair<const GURL&,
                    const network::mojom::URLResponseHeadDevToolsInfo&>>
          redirect_info);

  void NavigationRequestWillBeSent(const NavigationRequest& nav_request,
                                   base::TimeTicks timestamp);
  void FencedFrameReportRequestSent(const std::string& request_id,
                                    const network::ResourceRequest& request,
                                    const std::string& event_data,
                                    base::TimeTicks timestamp);
  void RequestSent(const std::string& request_id,
                   const std::string& loader_id,
                   const net::HttpRequestHeaders& request_headers,
                   const network::mojom::URLRequestDevToolsInfo& request_info,
                   const char* initiator_type,
                   const std::optional<GURL>& initiator_url,
                   const std::string& initiator_devtools_request_id,
                   std::optional<base::UnguessableToken> frame_token,
                   base::TimeTicks timestamp);
  void ResponseReceived(const std::string& request_id,
                        const std::string& loader_id,
                        const GURL& url,
                        const char* resource_type,
                        const network::mojom::URLResponseHeadDevToolsInfo& head,
                        std::optional<std::string> frame_id);
  void LoadingComplete(
      const std::string& request_id,
      const char* resource_type,
      const network::URLLoaderCompletionStatus& completion_status);

  // Handles a Network lifecycle event that the renderer reported. The
  // function builds the CDP event and sends it to the client. The renderer is
  // not trusted, and the report has no connection or security data. The
  // function takes that data from the record that the network service sent
  // for the response. The function does not wait for a record. When the
  // record is not here, the event goes out without that data.
  // `event` must not be null.
  CONTENT_EXPORT void RendererReportedNetworkEvent(
      blink::mojom::DevToolsNetworkEventPtr event);

  // Records trusted connection and security data from a browser-fetched worker
  // main script response head for `worker_token`. Used when the response was
  // fetched before the worker target enabled Network or through a
  // browser-process URLLoaderFactory (installing service workers).
  CONTENT_EXPORT static void RecordWorkerMainScriptResponse(
      const base::UnguessableToken& worker_token,
      const GURL& url,
      const network::mojom::URLResponseHead& response_head);

  // Records trusted connection and security data from a browser-fetched
  // response head into `process_id`'s per-process store under `request_id`.
  // Used when the browser serves a previously fetched response (for example an
  // updated service worker main script) to a renderer request that already
  // carries a renderer-assigned `devtools_request_id`.
  CONTENT_EXPORT static void RecordResponseHead(
      ChildProcessId process_id,
      const std::string& request_id,
      const GURL& url,
      const network::mojom::URLResponseHead& response_head);

  // Clears browser-recorded worker main script metadata. Called when the last
  // root DevToolsSession closes.
  CONTENT_EXPORT static void ClearWorkerMainScriptRecords();

  // Records that a browser-side Fetch.continueRequest command overrode the URL
  // of `request_id` in `process_id` from `original_url` to `overridden_url`.
  // Allows response record lookup to match the overridden load while the
  // renderer still reports `original_url`.
  CONTENT_EXPORT static void RecordUrlOverride(ChildProcessId process_id,
                                               const std::string& request_id,
                                               const GURL& original_url,
                                               const GURL& overridden_url);

  // Removes any stored response record for `(process_id, request_id, url)`.
  // Called when Fetch.fulfillRequest replaces a network response so the
  // synthetic response does not inherit the replaced load's metadata.
  CONTENT_EXPORT static void RemoveResponseRecord(ChildProcessId process_id,
                                                  const std::string& request_id,
                                                  const GURL& url);

  // Handles `record` as a record that the network service sent for the
  // response of `request_id` from `url` to the renderer process `process_id`.
  CONTENT_EXPORT static void OnResponseRecordForTesting(
      ChildProcessId process_id,
      const std::string& request_id,
      const GURL& url,
      network::mojom::DevToolsResponseRecordPtr record);

  // Simulates a network service crash/restart notification for tests.
  CONTENT_EXPORT static void OnNetworkServiceProcessGoneForTesting();

  void FetchKeepAliveRequestWillBeSent(
      const std::string& request_id,
      const network::ResourceRequest& request,
      const GURL& initiator_url,
      std::optional<std::string> frame_token,
      base::TimeTicks timestamp,
      std::optional<
          std::pair<const GURL&,
                    const network::mojom::URLResponseHeadDevToolsInfo&>>
          redirect_info);

  void PrefetchActivationBeaconWillBeSent(
      const std::string& request_id,
      const network::ResourceRequest& request,
      const GURL& initiator_url,
      std::optional<std::string> frame_token,
      base::TimeTicks timestamp,
      std::optional<
          std::pair<const GURL&,
                    const network::mojom::URLResponseHeadDevToolsInfo&>>
          redirect_info);

  void OnSignedExchangeReceived(
      std::optional<const base::UnguessableToken> devtools_navigation_token,
      const GURL& outer_request_url,
      const network::mojom::URLResponseHead& outer_response,
      const std::optional<SignedExchangeEnvelope>& header,
      const scoped_refptr<net::X509Certificate>& certificate,
      const std::optional<net::SSLInfo>& ssl_info,
      const std::vector<SignedExchangeError>& errors);

  DispatchResponse GetSecurityIsolationStatus(
      std::optional<String> in_frameId,
      std::unique_ptr<protocol::Network::SecurityIsolationStatus>* out_info)
      override;

  void OnRequestWillBeSentExtraInfo(
      const std::string& devtools_request_id,
      const net::CookieAccessResultList& request_cookie_list,
      const std::vector<network::mojom::HttpRawHeaderPairPtr>& request_headers,
      const base::TimeTicks timestamp,
      const std::vector<network::mojom::DeviceBoundSessionWithUsagePtr>&
          device_bound_session_usages,
      const network::mojom::ClientSecurityStatePtr& security_state,
      const network::mojom::OtherPartitionInfoPtr& other_partition_info,
      std::optional<base::UnguessableToken> applied_network_conditions_id);
  void OnResponseReceivedExtraInfo(
      const std::string& devtools_request_id,
      const net::CookieAndLineAccessResultList& response_cookie_list,
      const std::vector<network::mojom::HttpRawHeaderPairPtr>& response_headers,
      const std::optional<std::string>& response_headers_text,
      network::mojom::IPAddressSpace resource_address_space,
      int32_t http_status_code,
      const std::optional<net::CookiePartitionKey>& cookie_partition_key);
  void OnResponseReceivedEarlyHints(
      const std::string& devtools_request_id,
      const std::vector<network::mojom::HttpRawHeaderPairPtr>&
          response_headers);
  void OnTrustTokenOperationDone(
      const std::string& devtools_request_id,
      const network::mojom::TrustTokenOperationResult& result);

  void OnPolicyContainerHostUpdated();
  bool enabled() const { return enabled_; }
  // Gives up the network conditions that this session set, without clearing
  // them: Disable() then leaves them in place. Returns a closure that clears
  // them, or a null closure if the session set none. This lets the conditions
  // outlive a session that is detached before its target is destroyed.
  base::OnceClosure TakeNetworkConditionsCleanup();
  // The root session of the client that owns this handler's session.
  DevToolsSession& root_session() const { return *root_session_; }
  // Returns whether this session's client may influence a request to `url`
  // (extra headers, Referer override, cache / service worker bypass). Mirrors
  // the attach policy enforced by ForceDetachRestrictedSessions().
  bool MayApplyOverridesTo(const GURL& url) const;
  const std::vector<std::pair<std::string, std::string>>& extra_headers()
      const {
    return extra_headers_;
  }

  Network::Frontend* frontend() const { return frontend_.get(); }

  static std::string ExtractFragment(const GURL& url, std::string* fragment);
  static std::unique_ptr<Network::Request> CreateRequestFromResourceRequest(
      const network::ResourceRequest& request,
      const std::string& cookie_line,
      std::vector<base::expected<std::vector<uint8_t>, std::string>>
          request_bodies);

  void LoadNetworkResource(
      std::optional<content::protocol::String> frameId,
      const String& url,
      std::unique_ptr<protocol::Network::LoadNetworkResourceOptions> options,
      std::unique_ptr<LoadNetworkResourceCallback> callback) override;

  DispatchResponse SetCookieControls(
      bool enable_third_party_cookie_restriction) override;

  // Protocol builders.
  static String BuildLocalNetworkAccessRequestPolicy(
      network::mojom::LocalNetworkAccessRequestPolicy policy);
  static protocol::Network::IPAddressSpace BuildIpAddressSpace(
      network::mojom::IPAddressSpace space);
  static std::unique_ptr<protocol::Network::ClientSecurityState>
  MaybeBuildClientSecurityState(
      const network::mojom::ClientSecurityStatePtr& state);
  static std::unique_ptr<protocol::Network::CorsErrorStatus>
  BuildCorsErrorStatus(const network::CorsErrorStatus& status);

  void BodyDataReceived(const String& request_id,
                        const String& body,
                        bool is_base64_encoded);

  void WebIdRequestWillBeSent(
      const std::string& request_id,
      const std::string& loader_id,
      const network::ResourceRequest& request,
      const std::optional<std::string>& request_body,
      const GURL& initiator_url,
      const char* initiator_type,
      const char* resource_type,
      const std::optional<base::UnguessableToken>& frame_token,
      base::TimeTicks timestamp);

 private:
  // Conditions that the sockets of the session's requests apply, with
  // socket-layer network throttling. They don't throttle by default.
  struct SocketLayerNetworkConditions {
    friend bool operator==(const SocketLayerNetworkConditions&,
                           const SocketLayerNetworkConditions&) = default;

    base::TimeDelta latency;
    double download_throughput = 0;
    double upload_throughput = 0;
  };

  void RequestWillBeSent(
      const std::string& request_id,
      const std::string& loader_id,
      const network::ResourceRequest& request,
      const GURL& initiator_url,
      const std::string& initiator_type,
      const std::string& resource_type,
      std::optional<std::string> frame_token,
      base::TimeTicks timestamp,
      std::optional<
          std::pair<const GURL&,
                    const network::mojom::URLResponseHeadDevToolsInfo&>>
          redirect_info = std::nullopt,
      const std::string& initiator_devtools_request_id = "",
      std::vector<base::expected<std::vector<uint8_t>, std::string>>
          request_bodies = {},
      std::optional<std::string> mixed_content_type = std::nullopt);

  void OnLoadNetworkResourceFinished(DevToolsNetworkResourceLoader* loader,
                                     const net::HttpResponseHeaders* rh,
                                     bool success,
                                     int net_error,
                                     std::string content);
  void SetNetworkConditions(
      std::vector<network::mojom::MatchedNetworkConditionsPtr>
          matched_conditions,
      bool offline,
      bool block_p2p);
  // With socket-layer network throttling, applies the latency and throughputs
  // of `rules` to the sockets of this session's requests, whenever the session
  // has a storage partition.
  void SetSocketLayerNetworkConditions(
      const std::vector<network::mojom::MatchedNetworkConditionsPtr>& rules);
  // Clears the socket-layer network conditions of this session, if any.
  void ClearSocketLayerNetworkConditions();
  // Has the network service apply `socket_layer_conditions_`, if any, to the
  // current frame's requests in the current storage partition, after clearing
  // them from where they were applied before, if that changed.
  // `conditions_changed` re-applies them even if it didn't.
  void UpdateSocketLayerNetworkConditions(bool conditions_changed);
  void ProcessDurableMessageOrGetLocalData(
      const String& request_id,
      std::unique_ptr<GetResponseBodyCallback> callback,
      std::optional<mojo_base::BigBuffer> durable_message);

  void GotAllCookies(std::unique_ptr<GetAllCookiesCallback> callback,
                     const std::vector<net::CanonicalCookie>& cookies);
  void MaybeEnableDurableMessages(base::OnceClosure callback);
  // Tells the network service to send DevTools response records for the
  // renderer process of this handler while the handler is enabled.
  void UpdateResponseRecordGate();
  void DisableDurableMessages(base::OnceClosure callback = base::DoNothing());

  // TODO(dgozman): Remove this.
  const std::string host_id_;

  const base::UnguessableToken devtools_token_;
  const raw_ptr<DevToolsIOContext> io_context_;
  raw_ptr<DevToolsAgentHostClient> client_;

  std::unique_ptr<Network::Frontend> frontend_;
  raw_ptr<BrowserContext> browser_context_;
  // Weak, as the partition of an installing service worker (see
  // SetStoragePartition()) can be destroyed before the worker's DevTools
  // host, and so this handler.
  base::WeakPtr<StoragePartitionImpl> storage_partition_;
  raw_ptr<RenderFrameHostImpl> host_;
  // The renderer process of the target. It is null when the target has no
  // renderer process.
  ChildProcessId renderer_process_id_;
  // The process for which this handler holds the response record gate. It is
  // null when the handler does not hold the gate.
  ChildProcessId response_record_gate_process_id_;
  bool enabled_ = false;
  bool enable_third_party_cookie_restriction_ = false;
  bool enable_durable_messages_ = false;
  int durable_message_max_total_size_ = 0;

#if BUILDFLAG(ENABLE_REPORTING)
  mojo::Receiver<network::mojom::ReportingApiObserver> reporting_receiver_;
#endif  // BUILDFLAG(ENABLE_REPORTING)
#if BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
  mojo::Receiver<network::mojom::DeviceBoundSessionEventObserver>
      device_bound_session_receiver_;
#endif  // BUILDFLAG(ENABLE_DEVICE_BOUND_SESSIONS)
  std::vector<std::pair<std::string, std::string>> extra_headers_;
  bool bypass_service_worker_;
  bool cache_disabled_;
  std::unique_ptr<BackgroundSyncRestorer> background_sync_restorer_;
  std::map<std::unique_ptr<DevToolsNetworkResourceLoader>,
           std::unique_ptr<LoadNetworkResourceCallback>,
           base::UniquePtrComparator>
      loaders_;
  absl::flat_hash_map<String, std::pair<String, bool>> received_body_data_;
  bool did_modifications_ = false;
  base::OnceClosure cleanup_after_modifications_callback_;
  const raw_ref<DevToolsSession> root_session_;
  const base::UnguessableToken throttling_client_id_;
  bool network_conditions_configured_ = false;
  // With socket-layer network throttling, orders this session's network
  // conditions, if any, among other sessions' by when it set them.
  std::optional<uint64_t> network_conditions_order_;
  // The socket-layer network conditions of this session, if any.
  std::optional<SocketLayerNetworkConditions> socket_layer_conditions_;
  // Where `socket_layer_conditions_` are applied: the network context of this
  // storage partition, for requests with this throttling profile token. It's
  // weak like `storage_partition_`, which it can outlive when the handler
  // moves to another partition, and the conditions go with its network
  // context.
  base::WeakPtr<StoragePartitionImpl> socket_layer_storage_partition_;
  base::UnguessableToken socket_layer_throttling_token_;
  // The value of network::features::kDevToolsNetworkEventsInBrowser.
  const bool events_in_browser_;
  base::WeakPtrFactory<NetworkHandler> weak_factory_{this};
};

}  // namespace protocol
}  // namespace content

#endif  // CONTENT_BROWSER_DEVTOOLS_PROTOCOL_NETWORK_HANDLER_H_
