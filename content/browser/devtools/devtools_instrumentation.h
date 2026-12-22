// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_DEVTOOLS_DEVTOOLS_INSTRUMENTATION_H_
#define CONTENT_BROWSER_DEVTOOLS_DEVTOOLS_INSTRUMENTATION_H_

// The functions in this file are for routing instrumentation signals to the
// relevant set of devtools protocol handlers.

#include <cstdint>
#include <optional>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/stack_allocated.h"
#include "base/types/optional_ref.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "content/browser/devtools/devtools_device_request_prompt_info.h"
#include "content/browser/devtools/devtools_throttle_handle.h"
#include "content/browser/devtools/protocol/emulation_handler.h"
#include "content/browser/preloading/prefetch/prefetch_status.h"
#include "content/browser/preloading/prerender/prerender_final_status.h"
#include "content/common/content_export.h"
#include "content/public/browser/certificate_request_result_type.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/javascript_dialog_manager.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/base/isolation_info.h"
#include "net/cookies/cookie_setting_override.h"
#include "net/filter/source_stream_type.h"
#include "net/http/http_request_headers.h"
#include "services/network/public/cpp/headers_matcher.h"
#include "services/network/public/cpp/http_request_headers_update_params.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/cookie_manager.mojom-forward.h"
#include "services/network/public/mojom/fetch_api.mojom-forward.h"
#include "services/network/public/mojom/network_context.mojom-forward.h"
#include "services/network/public/mojom/url_loader_factory.mojom-forward.h"
#include "services/network/public/mojom/url_response_head.mojom-forward.h"
#include "third_party/blink/public/common/page/drag_operation.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom-forward.h"
#include "third_party/blink/public/mojom/devtools/inspector_issue.mojom-forward.h"
#include "third_party/blink/public/mojom/drag/drag.mojom-forward.h"
#include "third_party/blink/public/mojom/navigation/navigation_params.mojom-forward.h"
#include "third_party/blink/public/mojom/speculation_rules/speculation_rules.mojom-forward.h"
#include "third_party/blink/public/mojom/worker/worker_main_script_load_params.mojom-forward.h"
#include "ui/shell_dialogs/select_file_dialog.h"

class GURL;

namespace base {
class FilePath;
}

namespace blink {
struct UserAgentMetadata;
}

namespace download {
class DownloadItem;
class DownloadUrlParameters;
struct DownloadCreateInfo;
}  // namespace download

namespace net {
class HttpResponseHeaders;
class SiteForCookies;
class SSLInfo;
class X509Certificate;
struct WebTransportError;
}  // namespace net

namespace network {
class URLLoaderFactoryBuilder;
struct ResourceRequest;

namespace mojom {
class NetworkContextParams;
class URLResponseHeadDevToolsInfo;
}  // namespace mojom
}  // namespace network

namespace content {
class BackForwardCacheCanStoreDocumentResult;
class BackForwardCacheCanStoreTreeResult;
class BrowserContext;
class DedicatedWorkerDevToolsAgentHost;
class DedicatedWorkerHost;
class DevToolsAgentHostImpl;
class FileSelectListener;
class FrameTree;
class FrameTreeNode;
class NavigationRequest;
class NavigationThrottleRegistry;
class RenderFrameHost;
class RenderFrameHostImpl;
class RenderProcessHost;
class SharedWorkerHost;
class ServiceWorkerContextWrapper;
class SignedExchangeEnvelope;
class StoragePartition;
class WebContents;
struct DropData;
struct SignedExchangeError;

// Factory settings used to reconstruct the Cookie header for Fetch.
struct DevToolsCookieContext {
  net::IsolationInfo isolation_info;
  bool is_trusted = false;
  bool force_disable_partitioned_cookies = false;
};

namespace protocol::Audits {
class InspectorIssue;
}  // namespace protocol::Audits

namespace devtools_instrumentation {

// Struct which holds output parameters for functions such as
// `ApplyEmulationOverrides`.
struct DevtoolsOverriddenOutputParams {
  bool user_agent_overridden = false;
  bool accept_language_overridden = false;
};

// If this function overrides the `User-Agent` header value, it sets
// `user_agent_overridden` in the returned struct to true; otherwise, false. If
// this function overrides the `Accept-Language` header, it sets
// `accept_language_overridden` in the returned struct to true; otherwise,
// false. If this function overrides the `Referrer` header, it sets
// `referrer_override` to the new Referrer header value. Network overrides are
// only applied by sessions whose client may attach to `url`.
DevtoolsOverriddenOutputParams ApplyNetworkRequestOverrides(
    FrameTreeNode* frame_tree_node,
    const GURL& url,
    blink::mojom::BeginNavigationParams* begin_params,
    bool* report_raw_headers,
    GURL* referrer_override);

// Called on a navigation redirect to `redirect_url`. In `headers`, reverts the
// extra headers set by sessions whose client may not attach to `redirect_url`
// to the value set by a session that may, or else to `original_headers`, and
// records the changes in `headers_update_params`. Likewise reverts emulation
// overrides, clearing `devtools_user_agent_override` and
// `devtools_accept_language_override` if no remaining session overrides them.
// Sets `headers_reverted` to whether `headers` changed. Returns false if the
// navigation must be blocked because such a session overrode the `Referer`,
// which can't be reverted on redirect.
bool RevertDisallowedNetworkOverridesOnRedirect(
    FrameTreeNode* frame_tree_node,
    const GURL& redirect_url,
    const net::HttpRequestHeaders& original_headers,
    net::HttpRequestHeaders* headers,
    network::HttpRequestHeadersUpdateParams* headers_update_params,
    bool* devtools_user_agent_override,
    bool* devtools_accept_language_override,
    bool* headers_reverted);

// If this function overrides the `User-Agent` header, it sets the returned
// `user_agent_overridden` to true; otherwise, false. If this function overrides
// the `Accept-Language` header, it sets the returned
// `accept_language_overridden` to true; otherwise, false.
DevtoolsOverriddenOutputParams ApplyEmulationOverrides(
    DevToolsAgentHostImpl* agent_host,
    net::HttpRequestHeaders* headers,
    const GURL& url);

// Applies extra headers set via Network.setExtraHTTPHeaders to a WebSocket
// handshake request. This is needed because WebSocket connections bypass the
// normal URLLoader path where ApplyNetworkRequestOverrides is called.
// Headers are only applied by sessions whose client may attach to `url`.
// The arguments are those of WebSocketConnectorImpl:
// - Frame: `frame_id` is the frame, and `devtools_worker_token` is nullopt.
// - Dedicated worker: `frame_id` is the ancestor frame.
// - Shared worker or service worker: the frame routing ID of `frame_id` is
//   IPC::mojom::kRoutingIdNone.
CONTENT_EXPORT void ApplyExtraHeadersForWebSocket(
    const GlobalRenderFrameHostId& frame_id,
    const std::optional<base::UnguessableToken>& devtools_worker_token,
    const GURL& url,
    net::HttpRequestHeaders* headers);

// Returns true if devtools want |*override_out| to be used.
// (A true return and |*override_out| being nullopt means no user agent client
//  hints should be sent; a false return means devtools doesn't want to affect
//  the behavior).
bool ApplyUserAgentMetadataOverrides(
    FrameTreeNode* frame_tree_node,
    std::optional<blink::UserAgentMetadata>* override_out,
    const GURL& url);

class WillCreateURLLoaderFactoryParams final {
  STACK_ALLOCATED();

 public:
  static WillCreateURLLoaderFactoryParams ForFrame(RenderFrameHostImpl* rfh);

  static WillCreateURLLoaderFactoryParams ForServiceWorker(
      RenderProcessHost& rph,
      int routing_id);

  static std::optional<WillCreateURLLoaderFactoryParams>
  ForServiceWorkerMainScript(const ServiceWorkerContextWrapper* context_wrapper,
                             std::optional<int64_t> version_id);

  static std::optional<WillCreateURLLoaderFactoryParams> ForSharedWorker(
      SharedWorkerHost* host);

  // `request_destination` is kWorker for a dedicated worker and kSharedWorker
  // for a shared worker. `creator_worker` is the parent dedicated worker of a
  // nested dedicated worker. It is null for all other workers.
  static WillCreateURLLoaderFactoryParams ForWorkerMainScript(
      network::mojom::RequestDestination request_destination,
      const DedicatedWorkerHost* creator_worker,
      const base::UnguessableToken& worker_token,
      RenderFrameHostImpl& ancestor_render_frame_host);

  // Calls devtools hooks so that they can add interceptors.
  bool Run(bool is_navigation,
           bool is_download,
           const DevToolsCookieContext& cookie_context,
           network::URLLoaderFactoryBuilder& factory_builder,
           network::mojom::URLLoaderFactoryOverridePtr* factory_override,
           mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>*
               header_client);

  DevToolsAgentHostImpl* agent_host() { return agent_host_; }

 private:
  WillCreateURLLoaderFactoryParams(DevToolsAgentHostImpl* agent_host,
                                   const base::UnguessableToken& devtools_token,
                                   int process_id,
                                   StoragePartition* storage_partition);

  const raw_ptr<DevToolsAgentHostImpl> agent_host_;
  const base::UnguessableToken devtools_token_;
  const int process_id_;
  const raw_ptr<StoragePartition> storage_partition_;
};

void OnResetNavigationRequest(NavigationRequest* navigation_request);
void MaybeAssignResourceRequestId(FrameTreeNode* ftn,
                                  const std::string& id,
                                  network::ResourceRequest& request);
void MaybeAssignResourceRequestId(FrameTreeNodeId frame_node_id,
                                  const std::string& id,
                                  network::ResourceRequest& request);
void OnNavigationRequestWillBeSent(const NavigationRequest& navigation_request);
void OnNavigationResponseReceived(
    const NavigationRequest& nav_request,
    const network::mojom::URLResponseHead& response);
void OnNavigationRequestFailed(
    const NavigationRequest& nav_request,
    const network::URLLoaderCompletionStatus& status);

// The ways in which the Connection-Allowlist embedded-enforcement handshake
// between an embedder and a framed document can go wrong. These mirror the
// enforcement-time members of `Audits.ConnectionAllowlistError`; the
// parse-time members are reported by the network service instead (see
// `network::mojom::ConnectionAllowlistIssue`).
enum class ConnectionAllowlistEmbeddedEnforcementIssue {
  // The frame's `connectionallowlist` attribute was discarded because it was
  // less strict than the allowlist an ancestor already requires.
  kIFrameAttributeLoosensEmbeddingRequirement,
  // The framed document's `Allow-Connection-Allowlist-From` response header
  // could not be parsed.
  kInvalidAllowConnectionAllowlistFrom,
  // The framed document neither accepted the requirement via
  // `Allow-Connection-Allowlist-From` nor delivered a `Connection-Allowlist`
  // that is at least as strict, so it was not displayed.
  kEmbeddingRequirementNotSatisfied,
};

// Reports a DevTools issue against the document being navigated to by
// `nav_request` describing why its embedder's Connection-Allowlist requirement
// could not be satisfied.
void OnConnectionAllowlistEmbeddedEnforcementIssue(
    const NavigationRequest& nav_request,
    ConnectionAllowlistEmbeddedEnforcementIssue issue);

// Entry function for creating, storing, and surfacing a
// NavigationEntryMarkedSkippable generic issue in the DevTools panel
//
// The URL expected here should come from the FrameNavigationEntry that will be
// skipped on back/forward navigation, due to the history manipulation
// intervention. This is the URL of the document that will be skipped.
//
// The RenderFrameHost expected here is the one in which the navigation that
// caused the skippable entry occurred. For example, if a navigation in an
// iframe's document causes a history entry to be marked as skippable,
// `rfh` would be the RenderFrameHost for that iframe's document.
void OnNavigationEntryMarkedSkippable(const GURL& url,
                                      RenderFrameHostImpl* rfh);

// Reports a DevTools issue when a back UI navigation would skip a history
// entry that is tagged as an ad. `rfh` is the main frame of the pre-skip page.
void OnBackUINavigationWouldSkipAd(RenderFrameHostImpl* rfh);

// Logs fetch keepalive requests proxied via browser to Network panel.
//
// As the implementation requires a RenderFrameHost to locate a
// RenderFrameDevToolsAgentHost to attach the logs to, `frame_free_node`
// must not be nullptr. This doesn't really fit the whole need as such
// requests may be sent after RenderFrameHost unload.
//
// Caller also needs to make sure to avoid duplicated logging that may
// already happens in the request initiator renderer.
void OnFetchKeepAliveRequestWillBeSent(
    FrameTreeNode* frame_tree_node,
    const std::string& request_id,
    const network::ResourceRequest& request,
    std::optional<std::pair<const GURL&,
                            const network::mojom::URLResponseHeadDevToolsInfo&>>
        redirect_info = std::nullopt);
void OnFetchKeepAliveResponseReceived(
    FrameTreeNode* frame_tree_node,
    const std::string& request_id,
    const GURL& url,
    const network::mojom::URLResponseHead& head);
void OnFetchKeepAliveRequestComplete(
    FrameTreeNode* frame_tree_node,
    const std::string& request_id,
    const network::URLLoaderCompletionStatus& status);

// Logs prefetch/prerender activation beacon requests to the DevTools Network
// panel as Ping resource types.
void OnPrefetchActivationBeaconWillBeSent(
    FrameTreeNodeId frame_tree_node_id,
    const std::string& request_id,
    const network::ResourceRequest& request,
    std::optional<std::pair<const GURL&,
                            const network::mojom::URLResponseHeadDevToolsInfo&>>
        redirect_info = std::nullopt);
void OnPrefetchActivationBeaconResponseReceived(
    FrameTreeNodeId frame_tree_node_id,
    const std::string& request_id,
    const GURL& url,
    const network::mojom::URLResponseHead& head);
void OnPrefetchActivationBeaconRequestComplete(
    FrameTreeNodeId frame_tree_node_id,
    const std::string& request_id,
    const network::URLLoaderCompletionStatus& status);

bool ShouldBypassCSP(const NavigationRequest& nav_request);
bool ShouldBypassCertificateErrors();

void ApplyNetworkOverridesForDownload(
    RenderFrameHostImpl* rfh,
    download::DownloadUrlParameters* parameters);
void WillBeginDownload(download::DownloadCreateInfo* info,
                       download::DownloadItem* item);

void BackForwardCacheNotUsed(
    const NavigationRequest* nav_request,
    const BackForwardCacheCanStoreDocumentResult* result,
    const BackForwardCacheCanStoreTreeResult* tree_result);

void WillSwapFrameTreeNode(FrameTreeNode& old_node, FrameTreeNode& new_node);
void OnFrameTreeNodeDestroyed(FrameTreeNode& frame_tree_node);

void DidUpdatePolicyContainerHost(FrameTreeNode* ftn);

// SpeculationRules
void DidUpdateSpeculationCandidates(
    RenderFrameHost& rfh,
    const std::vector<blink::mojom::SpeculationCandidatePtr>& candidates);

// Prefetch
void DidUpdatePrefetchStatus(
    FrameTreeNode* ftn,
    const base::UnguessableToken& initiator_devtools_navigation_token,
    const GURL& prefetch_url,
    const base::UnguessableToken& preload_pipeline_id,
    PreloadingTriggeringOutcome status,
    PrefetchStatus prefetch_status,
    const std::string& request_id);
// CDP events Network.* for prefetch
void OnPrefetchRequestWillBeSent(
    FrameTreeNode& ftn,
    const std::string& request_id,
    const GURL& initiator,
    const network::ResourceRequest& request,
    std::optional<std::pair<const GURL&,
                            const network::mojom::URLResponseHeadDevToolsInfo&>>
        redirect_info);
void OnPrefetchResponseReceived(FrameTreeNode* frame_tree_node,
                                const std::string& request_id,
                                const GURL& url,
                                const network::mojom::URLResponseHead& head);
void OnPrefetchRequestComplete(
    FrameTreeNode* frame_tree_node,
    const std::string& request_id,
    const network::URLLoaderCompletionStatus& status);
void OnPrefetchBodyDataReceived(FrameTreeNode* frame_tree_node,
                                const std::string& request_id,
                                const std::string& body,
                                bool is_base64_encoded);

// Prerender
bool IsPrerenderAllowed(FrameTree& frame_tree);
void WillInitiatePrerender(FrameTree& frame_tree);
void DidActivatePrerender(const NavigationRequest& nav_request,
                          WebContents* initiator_web_contents);
void DidUpdatePrerenderStatus(
    FrameTreeNodeId initiator_frame_tree_node_id,
    const base::UnguessableToken& initiator_devtools_navigation_token,
    blink::mojom::SpeculationAction action,
    std::optional<blink::mojom::SpeculationAction> effective_action,
    const GURL& prerender_url,
    bool form_submission,
    std::optional<blink::mojom::SpeculationTargetHint> target_hint,
    const base::UnguessableToken& preload_pipeline_id,
    PreloadingTriggeringOutcome status,
    std::optional<PrerenderFinalStatus> prerender_status,
    std::optional<std::string> disallowed_mojo_interface,
    const std::vector<network::MismatchedHttpRequestHeader>*
        mismatched_headers);

void OnSignedExchangeReceived(
    FrameTreeNode* frame_tree_node,
    std::optional<const base::UnguessableToken> devtools_navigation_token,
    const GURL& outer_request_url,
    const network::mojom::URLResponseHead& outer_response,
    const std::optional<SignedExchangeEnvelope>& header,
    const scoped_refptr<net::X509Certificate>& certificate,
    const std::optional<net::SSLInfo>& ssl_info,
    const std::vector<SignedExchangeError>& errors);
void OnSignedExchangeCertificateRequestSent(
    FrameTreeNode* frame_tree_node,
    const base::UnguessableToken& request_id,
    const base::UnguessableToken& loader_id,
    const network::ResourceRequest& request,
    const GURL& signed_exchange_url);
void OnSignedExchangeCertificateResponseReceived(
    FrameTreeNode* frame_tree_node,
    const base::UnguessableToken& request_id,
    const base::UnguessableToken& loader_id,
    const GURL& url,
    const network::mojom::URLResponseHead& head);
void OnSignedExchangeCertificateRequestCompleted(
    FrameTreeNode* frame_tree_node,
    const base::UnguessableToken& request_id,
    const network::URLLoaderCompletionStatus& status);

void CreateAndAddNavigationThrottles(NavigationThrottleRegistry& registry);

// When registering a new ServiceWorker with PlzServiceWorker, the main script
// fetch happens before starting the worker. This means that we need to give
// TargetHandlers the opportunity to attach to newly created ServiceWorker
// before the script fetch begins if they specified blocking auto-attach
// properties. The `throttle` controls when the script fetch resumes.
//
// Note on the input parameters:
// - `wrapper` and `version_id` are used to identify an existing newly
//   installing service worker agent. It is expected to exist.
// - `requesting_frame_id` is required, because the auto attacher is the one of
//   the frame registering the worker.
void ThrottleServiceWorkerMainScriptFetch(
    ServiceWorkerContextWrapper* wrapper,
    int64_t version_id,
    const GlobalRenderFrameHostId& requesting_frame_id,
    scoped_refptr<DevToolsThrottleHandle> throttle_handle);

// When creating a new DedicatedWorker, the worker script fetch happens before
// starting the worker. This function is called when DedicatedWorkerHost, which
// is the representation of a worker in the browser process, is created.
// `throttle_handle` controls when the script fetch resumes.
// `parent_worker_agent_host` is the agent host of the parent dedicated worker
// of a nested dedicated worker. It is null for all other workers.
void ThrottleWorkerMainScriptFetch(
    DedicatedWorkerDevToolsAgentHost* agent_host,
    DedicatedWorkerDevToolsAgentHost* parent_worker_agent_host,
    const GlobalRenderFrameHostId& ancestor_render_frame_host_id,
    scoped_refptr<DevToolsThrottleHandle> throttle_handle);

bool ShouldWaitForDebuggerInWindowOpen();

void WillStartDragging(FrameTreeNode* main_frame_tree_node,
                       const DropData& drop_data,
                       const blink::mojom::DragDataPtr drag_data,
                       blink::DragOperationsMask drag_operations_mask,
                       bool* intercepted);

void DragEnded(FrameTreeNode& node);

// Asks any interested agents to handle the given certificate error. Returns
// |true| if the error was handled, |false| otherwise.
using CertErrorCallback =
    base::RepeatingCallback<void(CertificateRequestResultType)>;
bool HandleCertificateError(WebContents* web_contents,
                            int cert_error,
                            const GURL& request_url,
                            CertErrorCallback callback);

void ReportCookieIssue(
    RenderFrameHostImpl* render_frame_host_impl,
    const network::mojom::CookieOrLineWithAccessResultPtr& excluded_cookie,
    const GURL& url,
    const net::SiteForCookies& site_for_cookies,
    blink::mojom::CookieOperation operation,
    const std::optional<std::string>& devtools_request_id,
    const std::optional<std::string>& devtools_issue_id);

// This function works similar to RenderFrameHostImpl::AddInspectorIssue, in
// that it reports an InspectorIssue to DevTools clients. The difference is that
// |ReportBrowserInitiatedIssue| sends issues directly to clients instead of
// going through the issue storage in the renderer process. Sending issues
// directly prevents them from being (potentially) lost during navigations.
//
// DevTools must be attached, otherwise issues reported through
// |ReportBrowserInitiatedIssue| are lost.
void CONTENT_EXPORT ReportBrowserInitiatedIssue(
    RenderFrameHostImpl* frame,
    std::unique_ptr<protocol::Audits::InspectorIssue> issue);

// Produces an inspector issue and sends it to the client with
// |ReportBrowserInitiatedIssue|.
void BuildAndReportBrowserInitiatedIssue(
    RenderFrameHostImpl* frame,
    blink::mojom::InspectorIssueInfoPtr info);

void OnWebTransportHandshakeFailed(
    RenderFrameHostImpl* frame_host,
    const GURL& url,
    const std::optional<net::WebTransportError>& error);

void OnServiceWorkerMainScriptFetchingFailed(
    const GlobalRenderFrameHostId& requesting_frame_id,
    const ServiceWorkerContextWrapper* context_wrapper,
    int64_t version_id,
    const std::string& error,
    const network::URLLoaderCompletionStatus& status,
    const network::mojom::URLResponseHead* response_head,
    const GURL& url);
void OnServiceWorkerMainScriptRequestWillBeSent(
    const GlobalRenderFrameHostId& requesting_frame_id,
    const ServiceWorkerContextWrapper* context_wrapper,
    int64_t version_id,
    network::ResourceRequest& request);

// Records trusted connection and security data for an installing service worker
// main script response fetched in the browser process.
void OnServiceWorkerMainScriptResponseReceived(
    const ServiceWorkerContextWrapper* context_wrapper,
    int64_t version_id,
    const GURL& url,
    const network::mojom::URLResponseHead& response_head);

// Records trusted connection and security data for an updated service worker
// script response (main or imported) under the renderer's
// `devtools_request_id`.
void OnServiceWorkerUpdatedScriptResponseReceived(
    ChildProcessId process_id,
    const std::string& devtools_request_id,
    const GURL& url,
    const network::mojom::URLResponseHead& response_head);

// Fires `Network.onRequestWillBeSent` event for a dedicated worker and shared
// worker main script. Used for DedicatedWorker and SharedWorker.
void OnWorkerMainScriptRequestWillBeSent(
    RenderFrameHostImpl& ancestor_frame_host,
    DedicatedWorkerHost* creator_worker,
    const base::UnguessableToken& worker_token,
    network::ResourceRequest& request);

// Records trusted connection and security data for a dedicated or shared worker
// main script response (and any redirect responses) fetched in the browser.
void OnWorkerMainScriptResponseReceived(
    const base::UnguessableToken& worker_token,
    const GURL& initial_request_url,
    const GURL& final_response_url,
    const blink::mojom::WorkerMainScriptLoadParams& load_params);

// Fires `Network.onLoadingFailed` event for a DedicatedWorker main script.
void OnWorkerMainScriptLoadingFailed(
    const GURL& url,
    const base::UnguessableToken& worker_token,
    FrameTreeNode* ftn,
    RenderFrameHostImpl* ancestor_rfh,
    const network::URLLoaderCompletionStatus& status);

void ApplyNetworkContextParamsOverrides(
    BrowserContext* browser_context,
    network::mojom::NetworkContextParams* network_context_params);

void DidRejectCrossOriginPortalMessage(
    RenderFrameHostImpl* render_frame_host_impl);

void UpdateDeviceRequestPrompt(RenderFrameHost* render_frame_host,
                               DevtoolsDeviceRequestPromptInfo* prompt_info);

void CleanUpDeviceRequestPrompt(RenderFrameHost* render_frame_host,
                                DevtoolsDeviceRequestPromptInfo* prompt_info);

// Gives active `PageHandler` sessions attached to `render_frame_host` a chance
// to intercept a file chooser dialog in the browser process. Returns
// `std::nullopt` if not intercepted. Otherwise returns a cancellation closure
// (which may be null) that the caller may optionally run if the chooser is torn
// down before DevTools handles it. `callback`/`listener` may be invoked
// synchronously before this returns, and running the returned closure after
// DevTools has already handled the chooser is a no-op.
std::optional<base::OnceClosure> MaybeInterceptFileChooser(
    RenderFrameHost& render_frame_host,
    ui::SelectFileDialog::Type type,
    base::OnceCallback<void(std::optional<std::vector<base::FilePath>>)>
        callback);
std::optional<base::OnceClosure> MaybeInterceptFileChooser(
    RenderFrameHost& render_frame_host,
    const blink::mojom::FileChooserParams& params,
    scoped_refptr<FileSelectListener> listener);

bool HasJavaScriptDialogHandlers(WebContents* web_contents);
void DidRunJavaScriptDialog(
    WebContents* web_contents,
    const GURL& url,
    const base::UnguessableToken& frame_id,
    const std::u16string& message,
    const std::u16string& default_prompt,
    JavaScriptDialogType dialog_type,
    bool has_non_devtools_handlers,
    JavaScriptDialogManager::DialogClosedCallback callback);
void DidRunBeforeUnloadConfirm(
    WebContents* web_contents,
    const GURL& url,
    const base::UnguessableToken& frame_id,
    bool has_non_devtools_handlers,
    JavaScriptDialogManager::DialogClosedCallback callback);
void CancelPendingJavaScriptDialog(WebContents* web_contents);
void DidCloseJavaScriptDialog(WebContents* web_contents,
                              const base::UnguessableToken& frame_id,
                              bool success,
                              const std::u16string& user_input);

// Notifies the active FedCmHandlers that a FedCM request is starting.
// `intercept` should be set to true if the handler is active.
// `disable_delay` should be set to true if the handler wants to disable
// the normal FedCM delay in notifying the renderer of success/failure.
void WillSendFedCmRequest(RenderFrameHost& render_frame_host,
                          bool* intercept,
                          bool* disable_delay);
void WillShowFedCmDialog(RenderFrameHost& render_frame_host, bool* intercept);
void DidShowFedCmDialog(RenderFrameHost& render_frame_host);
void DidCloseFedCmDialog(RenderFrameHost& render_frame_host);

// Fires Network Handler to capture WebID (FedCM and Email Verification)
// request and response events.
void WillSendWebIdNetworkRequest(
    FrameTreeNodeId frame_tree_node_id,
    const network::ResourceRequest& request,
    const std::optional<std::string>& request_body = std::nullopt);
void DidReceiveWebIdNetworkResponse(
    FrameTreeNodeId frame_tree_node_id,
    const std::string& devtools_request_id,
    network::mojom::RequestDestination destination,
    const GURL& url,
    const network::mojom::URLResponseHead* response_head,
    const std::string& response_body,
    const network::URLLoaderCompletionStatus& status);

// Handles dev tools integration for fenced frame reporting beacons. Used in
// `FencedFrameReporter`.
void OnFencedFrameReportRequestSent(
    FrameTreeNodeId initiator_frame_tree_node_id,
    const std::string& devtools_request_id,
    network::ResourceRequest& request,
    const std::string& event_data);
void OnFencedFrameReportResponseReceived(
    FrameTreeNodeId initiator_frame_tree_node_id,
    const std::string& devtools_request_id,
    const GURL& final_url,
    scoped_refptr<net::HttpResponseHeaders> headers);

void DidChangeFrameLoadingState(FrameTreeNode& ftn);
void DidStartNavigating(FrameTreeNode& ftn,
                        const GURL& url,
                        const base::UnguessableToken& loader_id,
                        const blink::mojom::NavigationType& navigation_type);

// Returns true if devtools wants to override the cookie settings.
bool ApplyNetworkCookieControlsOverrides(
    RenderFrameHostImpl& rfh,
    net::CookieSettingOverrides& overrides);

bool ApplyNetworkCookieControlsOverrides(
    DevToolsAgentHostImpl* params,
    net::CookieSettingOverrides& overrides);

// Returns the DevTools frame token of the nearest ancestor (including `rfh`)
// that would own a RenderFrameDevToolsAgentHost (i.e. a local root).
base::UnguessableToken GetDevToolsFrameToken(RenderFrameHostImpl& rfh);

}  // namespace devtools_instrumentation

}  // namespace content

#endif  // CONTENT_BROWSER_DEVTOOLS_DEVTOOLS_INSTRUMENTATION_H_
