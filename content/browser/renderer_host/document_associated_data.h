// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_RENDERER_HOST_DOCUMENT_ASSOCIATED_DATA_H_
#define CONTENT_BROWSER_RENDERER_HOST_DOCUMENT_ASSOCIATED_DATA_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "base/containers/queue.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/safe_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/types/pass_key.h"
#include "base/unguessable_token.h"
#include "content/browser/loader/keep_alive_url_loader_service.h"
#include "content/common/content_export.h"
#include "content/public/browser/execution_context_data.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "net/cookies/cookie_setting_override.h"
#include "services/network/public/cpp/content_security_policy/content_security_policy.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/confidence_level.mojom.h"
#include "third_party/blink/public/mojom/context_menu/context_menu.mojom.h"
#include "url/gurl.h"

namespace content {

namespace internal {
class DocumentServiceBase;
}

class NavigationOrDocumentHandle;
class PageImpl;
class RenderFrameHostImpl;
class ServiceWorkerClient;

// Container for arbitrary document-associated feature-specific data. Should
// be reset when committing a cross-document navigation in this
// RenderFrameHost. RenderFrameHostImpl stores internal members here
// directly while consumers of RenderFrameHostImpl should store data via
// GetDocumentUserData(). Please refer to the description at
// content/public/browser/document_user_data.h for more details.
class CONTENT_EXPORT DocumentAssociatedData : public ExecutionContextData {
 public:
  // Helper for looking up a RenderFrameHostImpl based on the DocumentToken.
  // Restricted to RenderFrameHostImpl, which performs additional security
  // checks.
  static RenderFrameHostImpl* GetDocumentFromToken(
      base::PassKey<RenderFrameHostImpl>,
      const blink::DocumentToken& token);

  DocumentAssociatedData(
      RenderFrameHostImpl& document,
      const blink::DocumentToken& token,
      const base::UnguessableToken& devtools_navigation_token);
  ~DocumentAssociatedData() override;
  DocumentAssociatedData(const DocumentAssociatedData&) = delete;
  DocumentAssociatedData& operator=(const DocumentAssociatedData&) = delete;

  // An opaque token that uniquely identifies the document currently
  // associated with this RenderFrameHost. Note that in the case of
  // speculative RenderFrameHost that has not yet committed, the renderer side
  // will not have a document with a matching token!
  const blink::DocumentToken& token() const { return token_; }

  // The Page object associated with the main document. It is nullptr for
  // subframes.
  PageImpl* owned_page() { return owned_page_.get(); }

  const PageImpl* owned_page() const { return owned_page_.get(); }

  // Indicates whether `blink::mojom::DidDispatchDOMContentLoadedEvent` was
  // called for this document or not.
  bool dom_content_loaded() const { return dom_content_loaded_; }
  void MarkDomContentLoaded() { dom_content_loaded_ = true; }

  // Temporary activation history for the SameDocIRP/SameDocINS crash keys.
  // TODO(crbug.com/40580002): Remove with the DumpWithoutCrashing diagnostics.
  bool was_bfcache_restored() const { return was_bfcache_restored_; }
  void set_was_restored_from_bfcache() { was_bfcache_restored_ = true; }

  bool was_prerender_activated() const { return was_prerender_activated_; }
  void set_was_prerender_activated() { was_prerender_activated_ = true; }

  // Indicates whether a discard request has been dispatched for the current
  // document. Note that marking a document as discarded must not clear
  // DocumentUserData or PageUserData, as the RenderFrameHostImpl and PageImpl
  // remain the active primary frame/page of the WebContents until a subsequent
  // navigation commits or the RenderFrameHostImpl is destroyed.
  bool is_discarded() const { return is_discarded_; }
  void MarkDiscarded() { is_discarded_ = true; }

  // Prerender2:
  //
  // The URL that `blink.mojom.LocalFrameHost::DidFinishLoad()` passed to
  // DidFinishLoad, nullopt if DidFinishLoad wasn't called for this document
  // or this document is not in prerendering. This is used to defer and
  // dispatch DidFinishLoad notification on prerender activation.
  const std::optional<GURL>& pending_did_finish_load_url_for_prerendering()
      const {
    return pending_did_finish_load_url_for_prerendering_;
  }
  void set_pending_did_finish_load_url_for_prerendering(const GURL& url) {
    pending_did_finish_load_url_for_prerendering_.emplace(url);
  }
  void reset_pending_did_finish_load_url_for_prerendering() {
    pending_did_finish_load_url_for_prerendering_.reset();
  }

  // Indicates whether `RenderFrameHostImpl::DidStopLoading` was called for this
  // document while it's prerendering. This is used to defer and dispatch
  // `WebContentsObserver::DidStopLoading` notification on prerender activation.
  bool pending_did_stop_loading_for_prerendering() const {
    return pending_did_stop_loading_for_prerendering_;
  }
  void set_pending_did_stop_loading_for_prerendering() {
    pending_did_stop_loading_for_prerendering_ = true;
  }

  // Stores the original URL of the navigation that committed this document.
  // When `kSanitizeOriginalUrlDuringNavigation` is enabled, the renderer
  // process only receives an origin-sanitized version of the original URL, but
  // they then provide that sanitized value to browser-side features (such as
  // observers) that still expect the full URL. Since `NavigationRequest` is
  // destroyed upon commit, we preserve the original URL for the document's
  // lifetime.
  const GURL& original_url() const { return original_url_; }
  void set_original_url(const GURL& original_url) {
    original_url_ = original_url;
  }

  // Reporting API:
  //
  // Contains the reporting source token for this document, which will be
  // associated with the reporting endpoint configuration in the network
  // service, as well as with any reports which are queued by this document.
  const base::UnguessableToken& reporting_source() const {
    return token_.value();
  }

  // "Owned" but not with std::unique_ptr, as a DocumentServiceBase is
  // allowed to delete itself directly.
  std::vector<raw_ptr<internal::DocumentServiceBase, DanglingUntriaged>>&
  services() {
    return services_;
  }

  // This handle supports a seamless transfer from a navigation to a committed
  // document.
  const scoped_refptr<NavigationOrDocumentHandle>&
  navigation_or_document_handle() const {
    return navigation_or_document_handle_;
  }
  void set_navigation_or_document_handle(
      scoped_refptr<NavigationOrDocumentHandle> handle);

  // See comments for |RenderFrameHostImpl::GetDevToolsNavigationToken()| for
  // more details.
  const base::UnguessableToken& devtools_navigation_token() const {
    return devtools_navigation_token_;
  }

  // Only for updating a reused speculative or early-swapped RenderFrameHost's
  // DocumentAssociatedData when a cross-document navigation commits.
  void set_devtools_navigation_token(
      base::PassKey<RenderFrameHostImpl>,
      const base::UnguessableToken& devtools_navigation_token) {
    CHECK(!devtools_navigation_token.is_empty());
    devtools_navigation_token_ = devtools_navigation_token;
  }

  // Sets the network restrictions id. Should only be called when the document
  // is being committed. For more details see
  // NavigationRequest::network_restrictions_id_
  void SetNetworkRestrictionsId(base::UnguessableToken network_restrictions_id);

  // Shares the network restrictions id from another document (e.g. the
  // creator's), incrementing the reference count. The nonce will only be
  // cleared from the network service when the last document holding a
  // reference is destroyed.
  void ShareNetworkRestrictionsId(
      scoped_refptr<base::RefCountedData<base::UnguessableToken>>
          network_restrictions_id);

  base::UnguessableToken NetworkRestrictionsId() const;

  // Returns the shared ref-counted handle for the network restrictions id.
  // Used internally for sharing the id between documents (e.g. initial empty
  // documents inheriting from their creator).
  const scoped_refptr<base::RefCountedData<base::UnguessableToken>>&
  NetworkRestrictionsIdHandle() const;

  blink::mojom::ConfidenceLevel navigation_confidence() const {
    return confidence_level_;
  }
  void set_navigation_confidence(
      blink::mojom::ConfidenceLevel confidence_level) {
    confidence_level_ = confidence_level;
  }

  // fetch keepalive handing:
  //
  // Contains the weak pointer to the FactoryContext of the in-browser
  // URLLoaderFactory implementation used by this document.
  base::WeakPtr<KeepAliveURLLoaderService::FactoryContext>
  keep_alive_url_loader_factory_context() const {
    return keep_alive_url_loader_factory_context_;
  }
  void set_keep_alive_url_loader_factory_context(
      base::WeakPtr<KeepAliveURLLoaderService::FactoryContext>
          factory_context) {
    CHECK(!keep_alive_url_loader_factory_context_, base::NotFatalUntil::M152);
    keep_alive_url_loader_factory_context_ = factory_context;
  }

  // Produces weak pointers to the hosting RenderFrameHostImpl. This is
  // invalidated whenever DocumentAssociatedData is destroyed, due to
  // RenderFrameHost deletion or cross-document navigation.
  base::SafeRef<RenderFrameHostImpl> GetSafeRef() {
    return weak_factory_.GetSafeRef();
  }

  base::WeakPtr<RenderFrameHostImpl> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

  void AddService(internal::DocumentServiceBase* service,
                  base::PassKey<internal::DocumentServiceBase>);
  void RemoveService(internal::DocumentServiceBase* service,
                     base::PassKey<internal::DocumentServiceBase>);

  // Add `callback` to the callback queue to be run after prerendered page
  // activation.
  void AddPostPrerenderingActivationStep(base::OnceClosure callback);

  // Run callback queue for post-prerendering activation.
  void RunPostPrerenderingActivationSteps();

  net::CookieSettingOverrides cookie_setting_overrides() const {
    return cookie_setting_overrides_;
  }
  void PutCookieSettingOverride(
      net::CookieSettingOverride cookie_setting_override);
  void RemoveCookieSettingOverride(
      net::CookieSettingOverride cookie_setting_override);

  void SetCrashReportContextRegion(base::UnsafeSharedMemoryRegion region);
  const base::UnsafeSharedMemoryRegion& crash_report_storage_region() const {
    return crash_report_storage_region_;
  }

  bool renderer_accessible_http_cache_write_enabled() const {
    return renderer_accessible_http_cache_write_enabled_;
  }
  void set_renderer_accessible_http_cache_write_enabled(bool enabled) {
    renderer_accessible_http_cache_write_enabled_ = enabled;
  }

  bool can_use_device_bound_session_js_api() const {
    return can_use_device_bound_session_js_api_;
  }
  void set_can_use_device_bound_session_js_api(bool value) {
    can_use_device_bound_session_js_api_ = value;
  }

  bool has_csp_trusted_types_origin_trial() const {
    return has_csp_trusted_types_origin_trial_;
  }
  void set_has_csp_trusted_types_origin_trial(bool enabled) {
    has_csp_trusted_types_origin_trial_ = enabled;
  }

  network::CSPTrustedTypesSubsumption required_csp_trusted_types_checks()
      const {
    return required_csp_trusted_types_checks_;
  }
  void set_required_csp_trusted_types_checks(
      network::CSPTrustedTypesSubsumption checks) {
    required_csp_trusted_types_checks_ = checks;
  }

  base::WeakPtr<ServiceWorkerClient> service_worker_client() const {
    return service_worker_client_;
  }
  void set_service_worker_client(
      base::WeakPtr<ServiceWorkerClient> service_worker_client) {
    service_worker_client_ = std::move(service_worker_client);
  }

  bool is_ad_excluded_from_origin_keyed_process() const {
    return is_ad_excluded_from_origin_keyed_process_;
  }
  void set_is_ad_excluded_from_origin_keyed_process(bool excluded) {
    is_ad_excluded_from_origin_keyed_process_ = excluded;
  }

  // Context menu client routing, scoped to this committed document and a
  // per-document monotonically increasing request ID.
  uint64_t BindContextMenuClient(
      mojo::PendingAssociatedRemote<blink::mojom::ContextMenuClient> client);
  void ResetContextMenuClient();
  void ExecuteCustomContextMenuCommand(uint64_t request_id, uint32_t action);
  void NotifyContextMenuClosed(uint64_t request_id, const GURL& link_followed);

 private:
  const blink::DocumentToken token_;
  std::unique_ptr<PageImpl> owned_page_;
  bool dom_content_loaded_ = false;
  // Activation history survives same-document navigations and page activations.
  bool was_bfcache_restored_ = false;
  bool was_prerender_activated_ = false;
  bool is_discarded_ = false;
  std::optional<GURL> pending_did_finish_load_url_for_prerendering_;
  bool pending_did_stop_loading_for_prerendering_ = false;
  GURL original_url_;
  std::vector<raw_ptr<internal::DocumentServiceBase, DanglingUntriaged>>
      services_;
  scoped_refptr<NavigationOrDocumentHandle> navigation_or_document_handle_;
  base::UnguessableToken devtools_navigation_token_;
  // Ref-counted to allow safe sharing between documents (e.g. initial empty
  // documents inherit the creator's id). The nonce is only cleared from the
  // network service when the last document holding a reference is destroyed.
  scoped_refptr<base::RefCountedData<base::UnguessableToken>>
      network_restrictions_id_;
  blink::mojom::ConfidenceLevel confidence_level_ =
      blink::mojom::ConfidenceLevel::kHigh;
  base::WeakPtr<KeepAliveURLLoaderService::FactoryContext>
      keep_alive_url_loader_factory_context_;
  // The callback queue for post-prerendering activation.
  base::queue<base::OnceClosure> post_prerendering_activation_callbacks_;
  // The base set of overrides used by this document. This may be
  // augmented/modified before being returned via
  // `RenderFrameHostImpl::GetCookieSettingOverrides`.
  net::CookieSettingOverrides cookie_setting_overrides_;
  // Shared memory region for crash report storage. The renderer is the sole
  // writer into the memory, and the browser reads from it in
  // `crash_report::ReadAPIBody()`, after the renderer process has crashed.
  base::UnsafeSharedMemoryRegion crash_report_storage_region_;

  // Whether writing to the Renderer-Accessible HTTP Cache is enabled for this
  // document. This is determined and set upon navigation commit, and preserved
  // here to re-enable cache writes when subresource loader factories are
  // recreated (e.g. following a Network Service crash).
  bool renderer_accessible_http_cache_write_enabled_ = false;

  // Whether this document may bind RestrictedDeviceBoundSessionManager. Set
  // upon navigation commit to the value sent to the renderer in
  // CommitNavigationParams, so later checks see what the renderer got.
  bool can_use_device_bound_session_js_api_ = false;

  // Set from the browser-validated Origin-Trial response header at commit.
  bool has_csp_trusted_types_origin_trial_ = false;

  // The authorized checks for the required CSP carried by this document,
  // independent of whether the document itself enrolled in the trial.
  network::CSPTrustedTypesSubsumption required_csp_trusted_types_checks_;

  // The ServiceWorkerClient associated with this committed document. Set upon
  // navigation commit in TakeNewDocumentPropertiesFromNavigation().
  base::WeakPtr<ServiceWorkerClient> service_worker_client_;

  // True when this document bypassed origin-keyed process isolation while
  // SiteIsolationPolicy::AreAdsExcludedFromOriginKeyedProcesses() was true,
  // because of an ad host filter match or a same-site ad ancestor.
  bool is_ad_excluded_from_origin_keyed_process_ = false;

  uint64_t next_context_menu_request_id_ = 0;
  uint64_t active_context_menu_request_id_ = 0;
  mojo::AssociatedRemote<blink::mojom::ContextMenuClient> context_menu_client_;

  base::WeakPtrFactory<RenderFrameHostImpl> weak_factory_;
};

}  // namespace content

#endif  // CONTENT_BROWSER_RENDERER_HOST_DOCUMENT_ASSOCIATED_DATA_H_
