// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_PRELOADING_PRERENDER_PRERENDER_HOST_H_
#define CONTENT_BROWSER_PRELOADING_PRERENDER_PRERENDER_HOST_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/types/pass_key.h"
#include "content/browser/preloading/preload_serving_metrics_holder.h"
#include "content/browser/preloading/prerender/prerender_attributes.h"
#include "content/browser/preloading/prerender/prerender_final_status.h"
#include "content/browser/preloading/speculation_rules/speculation_rules_tags.h"
#include "content/browser/renderer_host/frame_tree.h"
#include "content/browser/renderer_host/navigation_controller_delegate.h"
#include "content/common/content_export.h"
#include "content/public/browser/prerender_host_id.h"
#include "content/public/browser/render_frame_host.h"
#include "net/cookies/cookie_util.h"
#include "net/http/http_no_vary_search_data.h"
#include "third_party/blink/public/mojom/navigation/navigation_params.mojom-forward.h"
#include "url/gurl.h"

namespace base {
class TimeDelta;
}  // namespace base

namespace blink {
class EnabledClientHints;
}  // namespace blink

namespace network::mojom {
enum class WebClientHintsType;
}  // namespace network::mojom

namespace content {

class BackForwardCacheImpl;
class DevToolsPrerenderAttempt;
class FrameTreeNode;
class NavigationHandle;
class PrerenderCancellationReason;
class PrerenderHostRegistry;
class RenderFrameHostImpl;
class WebContentsImpl;

// Prerender2:
// PrerenderHost creates a new FrameTree in WebContents associated with the page
// that triggered prerendering and starts prerendering. Then NavigationRequest
// is expected to find this host from PrerenderHostRegistry and activate the
// prerendered page upon navigation. This is created per request from a renderer
// process via SpeculationHostImpl or will directly be created for
// browser-initiated prerendering (this code path is not implemented yet). This
// is owned by PrerenderHostRegistry.
class CONTENT_EXPORT PrerenderHost {
 public:
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // LINT.IfChange(ActivationNavigationParamsMatch)
  enum class ActivationNavigationParamsMatch {
    kOk = 0,
    kInitiatorFrameToken = 1,
    kHttpRequestHeader = 2,
    kCacheLoadFlags = 3,
    kLoadFlags = 4,
    kSkipServiceWorker = 5,
    kMixedContentContextType = 6,
    kIsFormSubmission = 7,
    kSearchableFormUrl = 8,
    kSearchableFormEncoding = 9,
    kTrustTokenParams = 10,
    kWebBundleToken = 11,
    kRequestContextType = 12,
    // kImpressionHasValue = 13, Obsolete
    kInitiatorOrigin = 14,
    kTransition = 15,
    kNavigationType = 16,
    kBaseUrlForDataUrl = 17,
    kPostData = 18,
    kStartedFromContextMenu = 19,
    kInitiatorOriginTrialFeature = 20,
    kHrefTranslate = 21,
    kIsHistoryNavigationInNewChildFrame = 22,
    // kReferrerPolicy = 23,  Obsolete
    kRequestDestination = 24,
    kIsOverridingUserAgent = 25,
    kMaxValue = kIsOverridingUserAgent,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/navigation/enums.xml:PrerenderActivationNavigationParamsMatch)

  // Reasons blocking navigation while waiting for headers started.
  enum class WaitingForHeadersStartedReason { kWithoutTimeout, kWithTimeout };

  // Reasons blocking navigation while waiting for headers finished.
  //
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // LINT.IfChange(WaitingForHeadersFinishedReason)
  enum class WaitingForHeadersFinishedReason {
    // This is split into kNoVarySearchHeaderReceivedAndMatched,
    // kNoVarySearchHeaderReceivedButNotMatched, and
    // kNoVarySearchHeaderReceivedButDefaultValue.
    // kNoVarySearchHeaderReceived = 0,

    kNoVarySearchHeaderNotReceived = 1,
    kNoVarySearchHeaderParseFailed = 2,
    kHostDestroyed = 3,
    kTimeoutElapsed = 4,
    kMaybeNavigationCancelled = 5,

    // Success case. The No-Vary-Search header is received and matches
    // navigation.
    kNoVarySearchHeaderReceivedAndMatched = 6,

    kNoVarySearchHeaderReceivedButNotMatched = 7,
    kNoVarySearchHeaderReceivedButDefaultValue = 8,

    kUnknownFailure = 9,
    kPrerenderNavigationFailed = 10,

    kMaxValue = kPrerenderNavigationFailed,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/navigation/enums.xml:PrerenderWaitingForHeadersFinishedReason)

  // Observes a triggered prerender. Note that the observer should overlive the
  // prerender host instance, or be removed properly upon destruction.
  class Observer : public base::CheckedObserver {
   public:
    // Called on the page activation.
    virtual void OnActivated() {}

    // Called from PrerenderHost::ReadyToCommitNavigation when headers are
    // received for the initial navigation.
    virtual void OnHeadersReceived(NavigationHandle& navigation_handle) {}

    // Called from PrerenderHost::OnWaitingForHeadersStarted when we start
    // blocking navigation waiting for headers.
    virtual void OnWaitingForHeadersStarted(
        NavigationHandle& navigation_handle,
        WaitingForHeadersStartedReason reason) {}

    // Called from PrerenderHost::OnWaitingForHeadersFinished when we are
    // done blocking navigation waiting for headers.
    virtual void OnWaitingForHeadersFinished(
        WaitingForHeadersFinishedReason reason) {}

    // Called from PrerenderHost's constructor when this host's FrameTree is
    // being reused by `new_host`, immediately before `OnFailed()` is called
    // with `kPrerenderHostReused`. Observers that want to follow the reused
    // prerender can switch their observation to `new_host`. Note that
    // `new_host`'s `FrameTree` has not been transferred yet when this runs;
    // only attributes (such as `GetInitialUrl()`), `prerender_host_id()`, and
    // observer registration are valid on `new_host`.
    virtual void OnHostReused(PrerenderHost& new_host) {}

    // Called from PrerenderHost::RecordFailedFinalStatusImpl when prerendering
    // fails. This is called even when prerendering is intentionally cancelled
    // by triggers (e.g., removing the speculation rules), but not called when
    // the prerendered page is activated (i.e., `status` is never kActivated).
    virtual void OnFailed(PrerenderFinalStatus status) {}

    // Called from the PrerenderHost's destructor. The observer should drop any
    // reference to the host.
    virtual void OnHostDestroyed(PrerenderFinalStatus status) {}
  };

  // Returns the PrerenderHost that the given `frame_tree_node` is in, if it is
  // being prerendered.
  static PrerenderHost* GetFromFrameTreeNodeIfPrerendering(
      FrameTreeNode& frame_tree_node);
  // Similar to GetPrerenderHostFromFrameTreeNode() but `frame_tree_node` must
  // be in prerendering.
  static PrerenderHost& GetFromFrameTreeNode(FrameTreeNode& frame_tree_node);
  static PrerenderHost& GetFromFrameTree(FrameTree* frame_tree);

  // Returns the root FrameTreeNodeId of the prerendered page corresponding to
  // `id`. Returns an invalid FrameTreeNodeId if it is not found.
  static FrameTreeNodeId GetFrameTreeNodeIdForId(PrerenderHostId id);

  static bool AreHttpRequestHeadersCompatible(
      const std::string& potential_activation_headers_str,
#if BUILDFLAG(IS_ANDROID)
      const std::string& potential_activation_additional_headers_str,
#endif  // BUILDFLAG(IS_ANDROID)
      const std::string& prerender_headers_str,
      PreloadingTriggerType trigger_type,
      const std::string& histogram_suffix,
      bool allow_x_header_mismatch,
      PrerenderCancellationReason& reason);

  // Sets a callback to be called on PrerenderHost creation.
  static void SetHostCreationCallbackForTesting(
      base::OnceCallback<void(PrerenderHostId host_id)> callback);

  PrerenderHost(std::unique_ptr<PrerenderHost> reuse_host,
                const PrerenderAttributes& attributes,
                WebContentsImpl& web_contents,
                base::WeakPtr<PreloadingAttempt> attempt,
                std::unique_ptr<DevToolsPrerenderAttempt> devtools_attempt);
  ~PrerenderHost();

  PrerenderHost(const PrerenderHost&) = delete;
  PrerenderHost& operator=(const PrerenderHost&) = delete;
  PrerenderHost(PrerenderHost&&) = delete;
  PrerenderHost& operator=(PrerenderHost&&) = delete;

  NavigationControllerImpl& GetNavigationController() {
    return GetFrameTree()->controller();
  }

  // Returns false if prerendering hasn't been started.
  bool StartPrerendering();

  // Called from PrerenderHostRegistry::DidStartNavigation(). Tracks the
  // expected cross-document main-frame navigation and resets
  // `main_frame_document_state_` to `kNone` (marking the host not ready for
  // activation), or cancels prerendering if main-frame navigations overlap.
  void DidStartNavigation(NavigationHandle* navigation_handle);

  // Called from PrerenderHostRegistry::DidFinishNavigation(). If the navigation
  // request matches the expected main-frame navigation and commits without
  // error, then the host will be ready for activation; otherwise unexpected
  // main-frame navigations cancel prerendering.
  void DidFinishNavigation(NavigationHandle* navigation_handle);

  // Called from PrerenderHostRegistry::ReadyToCommitNavigation().
  // Check to see if this is the initial navigation, then if there is a
  // No-Vary-Search header store it.
  void ReadyToCommitNavigation(NavigationHandle* navigation_handle);

  // Activates the prerendered page and returns StoredPage containing the page.
  // This must be called after this host gets ready for activation.
  //
  // After this method runs, the outermost RenderFrameHost of the prerendered
  // page will be moved to the root FrameTreeNode of the primary FrameTree. More
  // precisely,
  //
  // - Let `rfh_a` (respectively `rfh_b`) be the primary (resp. prerendered)
  //   RenderFrameHost just before this method is called.
  // - Let `ftn_root_a` (resp. `ftn_root_b`) be the root FrameTreeNode which
  //   `rfh_a` (resp. `rfh_b`) is attached to.
  // - Let `stored_page` be the return value.
  //
  // After this method is called, the following holds true:
  //
  // - `stored_page` holds `rfh_b`.
  // - `rfh_b` and `ftn_root_a` are associated with each other.
  // - Subframe nodes of `ftn_root_b` now also belong to the primary FrameTree,
  //   since the root `rfh_b` is part of the primary FrameTree.
  // - `ftn_root_b` shutdown.
  std::unique_ptr<StoredPage> Activate(NavigationRequest& navigation_request);

  // Returns true if the navigation params that were used in the initial
  // prerender navigation (i.e., in StartPrerendering()) match the navigation
  // params in `navigation_request`. This function can be used to determine
  // whether `navigation_request` may be eligible to activate this
  // PrerenderHost.
  // If the header mismatch occurred, the mismatched headers would be added
  // into explanation_ in reason.
  bool AreInitialPrerenderNavigationParamsCompatibleWithNavigation(
      NavigationRequest& navigation_request,
      PrerenderCancellationReason& reason);

  bool IsFramePolicyCompatibleWithPrimaryFrameTree();

  // Returns the main RenderFrameHost of the prerendered page.
  // This must be called after StartPrerendering() and before Activate().
  RenderFrameHostImpl* GetPrerenderedMainFrameHost();

  // Returns the frame tree for the prerendered page `this` is hosting.
  FrameTree& GetPrerenderFrameTree();

  // Tells the reason of the destruction of this host. PrerenderHostRegistry
  // uses this before abandoning the host. Exposed to PrerenderHostRegistry
  // only.
  void RecordFailedFinalStatus(base::PassKey<PrerenderHostRegistry>,
                               const PrerenderCancellationReason& reason);

  // Called by PrerenderHostRegistry to report that this prerender host is
  // successfully activated.
  void RecordActivation(NavigationRequest& navigation_request);

  enum class LoadingOutcome {
    kLoadingCompleted,
    kPrerenderingCancelled,
  };

  // Waits until the page load finishes. Returns the loading status indicating
  // how the operation was finished.
  LoadingOutcome WaitForLoadStopForTesting();

  const GURL& GetInitialUrl() const;

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // The initial navigation is set by the PrerenderNavigationThrottle
  // when the PrerenderHost is first navigated.
  void SetInitialNavigation(NavigationRequest* navigation);
  std::optional<int64_t> GetInitialNavigationId() const;

  // Returns true if the prerendered main frame is still on the document
  // committed by the initial unredirected main-frame navigation (including
  // after same-document navigations such as `history.replaceState`).
  bool is_on_initial_unredirected_document() const {
    return main_frame_document_state_ ==
           MainFrameDocumentState::kInitialUnredirected;
  }

  // Returns true if the given `url` indicates the same destination to the
  // initial_url.
  std::optional<UrlMatchType> IsUrlMatch(const GURL& url) const;

  // Returns true if the given `url` might indicate the same destination to the
  // initial_url based on `no_vary_search_hint`. Note that this returns
  // false if the given `url` exactly matches the initial_url, or matches it
  // with `attributes_.url_match_predicate` or the No-Vary-Search header that is
  // already received. These cases should be checked by `IsUrlMatch()`.
  bool IsNoVarySearchHintUrlMatch(const GURL& url) const;

  // Returns true if the given `url` is the same origin as the initial_url.
  bool IsUrlSameOrigin(const GURL& url) const;

  // Returns true if the given `url` is the same site as the initial_url.
  bool IsUrlSameSite(const GURL& url) const;

  // Returns true if the prerender is allowed to reuse the initiator's process.
  bool ShouldAllowProcessReuse() const;

  bool IsReusable() const { return attributes_.allow_reuse; }

  // Called when the prerender pages asks the client to change the Accept Client
  // Hints. The instruction applies to the prerendering page before activation,
  // and will be persisted to the global setting upon activation.
  void OnAcceptClientHintChanged(
      const url::Origin& origin,
      const std::vector<network::mojom::WebClientHintsType>& client_hints_type);

  // Updates the given `client_hints`.
  void GetAllowedClientHintsOnPage(
      const url::Origin& origin,
      blink::EnabledClientHints* client_hints) const;

  std::string GetHistogramSuffix() const;

  // Returns std::nullopt iff prerendering is initiated by the browser (not by
  // a renderer using Speculation Rules API).
  std::optional<url::Origin> initiator_origin() const {
    return attributes_.initiator_origin;
  }

  std::optional<base::UnguessableToken> initiator_devtools_navigation_token()
      const {
    return attributes_.initiator_devtools_navigation_token;
  }

  bool IsBrowserInitiated() { return attributes_.IsBrowserInitiated(); }

  PrerenderHostId prerender_host_id() const { return prerender_host_id_; }
  FrameTreeNodeId frame_tree_node_id() const { return frame_tree_node_id_; }

  base::WeakPtr<WebContents> initiator_web_contents() {
    return attributes_.initiator_web_contents;
  }

  FrameTreeNodeId initiator_frame_tree_node_id() const {
    return attributes_.initiator_frame_tree_node_id;
  }

  int initiator_ukm_id() const { return attributes_.initiator_ukm_id; }

  bool is_ready_for_activation() const {
    return main_frame_document_state_ != MainFrameDocumentState::kNone;
  }

  // Returns true if prerendering has failed or been cancelled and is awaiting
  // asynchronous destruction.
  bool IsFailed() const {
    return final_status_.has_value() &&
           *final_status_ != PrerenderFinalStatus::kActivated;
  }

  PreloadingTriggerType trigger_type() const {
    return attributes_.trigger_type;
  }
  const std::string& histogram_suffix() const {
    return attributes_.histogram_suffix;
  }

  std::optional<blink::mojom::SpeculationEagerness> eagerness() const {
    return attributes_.GetEagerness();
  }

  base::WeakPtr<PreloadingAttempt> preloading_attempt() { return attempt_; }

  const std::optional<net::HttpNoVarySearchData>& no_vary_search() const {
    return no_vary_search_;
  }
  const std::optional<network::mojom::NoVarySearchParseError>&
  no_vary_search_parse_error() const {
    return no_vary_search_parse_error_;
  }

  const std::optional<net::HttpNoVarySearchData>& no_vary_search_hint() const {
    return attributes_.no_vary_search_hint;
  }

  bool should_warm_up_compositor() const {
    return attributes_.should_warm_up_compositor;
  }
  bool should_prepare_paint_tree() const {
    return attributes_.should_prepare_paint_tree;
  }

  bool should_pause_javascript_execution() const {
    return attributes_.prerender_action_type ==
               blink::mojom::SpeculationAction::kPrerenderUntilScript &&
           !upgraded_to_full_prerender_;
  }
  blink::mojom::SpeculationAction speculation_action() const {
    if (upgraded_to_full_prerender_) {
      return blink::mojom::SpeculationAction::kPrerender;
    }
    return attributes_.prerender_action_type;
  }

  bool form_submission() const { return attributes_.form_submission; }

  // Upgrades a prerender-until-script host to a full prerender, resuming
  // JavaScript execution while keeping the page in prerendering state.
  void UpgradeToFullPrerender();

  bool IsInitialNavigation(const NavigationRequest& navigation_request) const;

  bool were_headers_received() const { return were_headers_received_; }

  const net::cookie_util::ParsedRequestCookies& request_cookies_for_testing()
      const {
    return request_cookies_;
  }

  bool host_reused() const { return host_reused_; }

  // Gets the timeout configured for waiting on head.
  base::TimeDelta WaitUntilHeadTimeout();

  // Called when we start blocking navigation while waiting for headers.
  void OnWaitingForHeadersStarted(NavigationHandle& navigation_handle,
                                  WaitingForHeadersStartedReason reason);
  // Called when we stop blocking navigation while waiting for headers.
  void OnWaitingForHeadersFinished(WaitingForHeadersFinishedReason reason);

  // Whether to allow cross-origin subframes to be prerendered.
  bool AllowCrossOriginSubframeNavigation() const {
    return allow_cross_origin_subframe_navigation_;
  }

  // Returns true iff prefetch ahead of prerender is not available for this
  // prerender and this prerender should be aborted.
  //
  // If `kPrerender2FallbackPrefetchSpecRules` is enabled, `PrerendererImpl`
  // triggers a prefetch ahead of prerender to reduce fetch in the case of that
  // the prerender failed. If the prefetch failed, prerender initial navigation
  // tries to fall back to normal request, i.e. without prefetch, which can be a
  // second fetch if the prefetch reached to fetch phase. To avoid the second
  // fetch, we need to abort the prerender. This method judges a condition.
  bool ShouldAbortNavigationBecausePrefetchUnavailable() const;

  void AddAdditionalRequestHeaders(net::HttpRequestHeaders& headers,
                                   FrameTreeNode& navigating_frame_tree_node);

  // Called just before cancellation
  void OnWillBeCancelled(const PrerenderCancellationReason& reason);

  void SetFailureReason(const PrerenderCancellationReason& reason,
                        std::optional<GURL> subframe_url = std::nullopt,
                        FrameTreeNodeId subframe_ftn_id = FrameTreeNodeId());

  const PreloadPipelineInfo& preload_pipeline_info() const {
    return *attributes_.preload_pipeline_info.get();
  }
  scoped_refptr<PreloadPipelineInfoImpl> preload_pipeline_info_scoped_refptr() {
    return attributes_.preload_pipeline_info;
  }

  // Returns whether the initiator page is overriding user agents. The initiator
  // page may be retrieved differently between renderer-initiated and
  // browser-initiated prerender.
  bool IsInitiatorOverridingUserAgent();

  base::WeakPtr<PrerenderHost> GetWeakPtr();

 private:
  // The helper class to make the frame tree movable among different
  // PrerenderHosts. When moving the prerender host to the new owner, we need to
  // redirect the function calls to the delegates.
  class PrerenderFrameTreeDelegate : public FrameTree::Delegate,
                                     public NavigationControllerDelegate {
   public:
    // TODO(crbug.com/40177943): Correctly handle load events. Ignored for
    // now as it confuses WebContentsObserver instances because they can not
    // distinguish between the different FrameTrees.
    PrerenderFrameTreeDelegate(BrowserContext* browser_context,
                               WebContentsImpl& web_contents,
                               PrerenderHost& prerender_host);

    // FrameTree::Delegate
    void LoadingStateChanged(LoadingState new_state) override {}
    void DidStartLoading(FrameTreeNode* frame_tree_node) override {}
    void DidStopLoading() override;
    bool IsHidden() override;
    FrameTree* LoadingTree() override;
    FrameTreeNodeId GetOuterDelegateFrameTreeNodeId() override;
    RenderFrameHostImpl* GetProspectiveOuterDocument() override;
    void SetFocusedFrame(FrameTreeNode* node,
                         SiteInstanceGroup* source) override;
    FrameTree* GetOwnedDocumentPictureInPictureFrameTree() override;
    FrameTree* GetDocumentPictureInPictureOpenerFrameTree() override;
    bool OnRenderFrameProxyVisibilityChanged(
        RenderFrameProxyHost* render_frame_proxy_host,
        blink::mojom::FrameVisibility visibility) override;
    PrerenderHostId GetPrerenderHostId() override;

    // NavigationControllerDelegate
    BackForwardCacheImpl& GetBackForwardCache() override;
    void NotifyNavigationStateChangedFromController(
        InvalidateTypes changed_flags) override {}
    void NotifyBeforeFormRepostWarningShow() override {}
    void NotifyNavigationEntryCommitted(
        const LoadCommittedDetails& load_details) override {}
    void NotifyNavigationEntryChanged(
        const EntryChangedDetails& change_details) override {}
    void NotifyNavigationListPruned(
        const PrunedDetails& pruned_details) override {}
    void NotifyNavigationEntriesDeleted() override {}
    bool ActivateAndShowRepostFormWarningDialog() override;
    bool ShouldPreserveAbortedURLs() override;
    void UpdateOverridingUserAgent() override {}
#if BUILDFLAG(IS_ANDROID)
    scoped_refptr<viz::RasterContextProvider> GetRasterContextProvider()
        override;
    gfx::ColorSpace GetOutputColorSpace(gfx::ContentColorUsage color_usage,
                                        bool needs_alpha) override;
#endif  // BUILDFLAG(IS_ANDROID)

    LoadingOutcome WaitForLoadStopForTesting();

    ~PrerenderFrameTreeDelegate() override;

   private:
    friend class PrerenderHost;

    // The PrerenderHost owns a 1:1 relationship to the
    // PrerenderFrameTreeDelegate so it is safe to store a raw_ptr.
    raw_ref<PrerenderHost> prerender_host_;
    std::unique_ptr<FrameTree> frame_tree_;

    // Used for testing, this closure is only set when waiting a page to be
    // either loaded for prerendering. |frame_tree_| provides us with a trigger
    // for when the page is loaded.
    base::OnceCallback<void(PrerenderHost::LoadingOutcome)>
        on_wait_loading_finished_;
  };

  // Tracks whether the prerendered main frame is ready for activation and on
  // its initial document (unredirected or server-redirected) or has moved to a
  // subsequent cross-document navigation. Reset to kNone while a main-frame
  // cross-document navigation is in flight or after activation.
  enum class MainFrameDocumentState {
    kNone,
    kInitialUnredirected,
    kInitialServerRedirected,
    kSubsequentCrossDocument,
  };

  FrameTree* GetFrameTree() { return frame_tree_delegate_->frame_tree_.get(); }

  void RecordFailedFinalStatusImpl(const PrerenderCancellationReason& reason);

  // Asks the registry to cancel prerendering.
  void Cancel(PrerenderFinalStatus status);

  // Sets the PreloadingTriggeringOutcome, PreloadingEligibility,
  // PreloadingFailureReason for PreloadingAttempt associated with this
  // PrerenderHost.
  void SetTriggeringOutcome(PreloadingTriggeringOutcome outcome);
  void UpdateDevtoolsAttemptForSubFrame(FrameTreeNodeId ftn_id,
                                        const GURL& url,
                                        PreloadingTriggeringOutcome outcome);

  ActivationNavigationParamsMatch
  AreBeginNavigationParamsCompatibleWithNavigation(
      const GURL& potential_activation_url,
      const blink::mojom::BeginNavigationParams& potential_activation,
      bool allow_partial_mismatch,
      PrerenderCancellationReason& reason);
  ActivationNavigationParamsMatch
  AreCommonNavigationParamsCompatibleWithNavigation(
      const blink::mojom::CommonNavigationParams& potential_activation,
      bool allow_partial_mismatch);
  // This function only checks partial parameters since `CommitNavigationParams`
  // is not fully prepared at the point of the prerender activation check.
  ActivationNavigationParamsMatch
  AreCommitNavigationParamsCompatibleWithNavigation(
      const blink::mojom::CommitNavigationParams& potential_activation);

  void MaybeSetNoVarySearch(network::mojom::NoVarySearchWithParseError&
                                no_vary_search_with_parse_error);

  const PrerenderAttributes attributes_;

  // Set to true when this prerender-until-script host has been upgraded to a
  // full prerender. This changes the behavior of
  // `should_pause_javascript_execution()` and `speculation_action()` without
  // modifying the const `attributes_`.
  bool upgraded_to_full_prerender_ = false;

  // The unique id of this PrerenderHost.
  const PrerenderHostId prerender_host_id_;

  // The ID of the root node of the frame tree for the prerendered page `this`
  // is hosting. Since PrerenderHost has 1:1 correspondence with FrameTree,
  // this is also used for the ID of this PrerenderHost.
  FrameTreeNodeId frame_tree_node_id_;

  std::optional<PrerenderFinalStatus> final_status_;

  // Cache the suffix of metrics based on trigger type and embedder suffix.
  // TODO(https://crbug.com/40243375): Remove the use pattern of
  // `Report*(base_name, trigger_type(), embedder_suffix())`
  const std::string metric_suffix_;

  // TODO(crbug.com/484371187): Investigate if reentrancy can be removed.
  base::ObserverList<
      Observer,
      /*check_empty=*/false,
      /*reentrancy=*/
      base::ObserverListReentrancyPolicy::kAllowReentrancyUntriaged>
      observers_;

  // Stores the attempt corresponding to this prerender to log various metrics.
  // We use a WeakPtr here to avoid inadvertent UAF. `attempt_` can get deleted
  // before `PrerenderHostRegistry::DeleteAbandonedHosts` is scheduled.
  base::WeakPtr<PreloadingAttempt> attempt_;
  std::unique_ptr<DevToolsPrerenderAttempt> devtools_attempt_;
  // Navigation parameters for the navigation which loaded the main document of
  // the prerendered page, copied immediately after BeginNavigation when
  // throttles are created. They will be compared with the navigation parameters
  // of the potential activation when attempting to reserve the prerender host
  // for a navigation.
  blink::mojom::BeginNavigationParamsPtr begin_params_;
  blink::mojom::CommonNavigationParamsPtr common_params_;
  // To check values of `is_overriding_user_agent` of `CommitNavigationParams`
  // as a workaround for crbug.com/40252581. This field must be set at the same
  // time with `begin_params_` and `common_params_`.
  // TODO(crbug.com/474391717): Save whole `CommitNavigationParams` once further
  // checking is needed.
  bool commit_params_is_overriding_user_agent_ = false;

  // Stores the client hints type that applies to this page.
  base::flat_map<url::Origin, std::vector<network::mojom::WebClientHintsType>>
      client_hints_type_;

  // Holds the navigation ID for the main frame initial navigation.
  std::optional<int64_t> initial_navigation_id_;

  // Holds the navigation ID for the currently expected in-flight
  // cross-document main-frame navigation, or std::nullopt when no
  // cross-document main-frame navigation is in progress.
  std::optional<int64_t> expected_main_frame_navigation_id_;

  // True once `StartPrerendering()` has been invoked on this host. Any
  // main-frame navigation starting before `StartPrerendering()` (e.g., from the
  // prior document on a reused host while queued in `pending_prerenders_`) is
  // unexpected and cancels the host.
  bool has_started_prerendering_ = false;

  // Tracks activation readiness and whether the prerendered main frame is
  // still on its initial document.
  MainFrameDocumentState main_frame_document_state_ =
      MainFrameDocumentState::kNone;

  // WebContents where this prerenderer is embedded. Keeping a reference is safe
  // as WebContentsImpl owns PrerenderHostRegistry, which in turn owns
  // PrerenderHost.
  const raw_ref<WebContentsImpl> web_contents_;

  // Frame tree created for the prerenderer to load the page and prepare it for
  // a future activation. During activation, the prerendered page will be taken
  // out from |frame_tree_delegate_.frame_tree_| and moved over to
  // |web_contents_|'s primary frame tree, while |frame_tree_delegate_| will be
  // deleted.
  std::unique_ptr<PrerenderFrameTreeDelegate> frame_tree_delegate_;

  // No-Vary-Search header information for the main frame of the prerendered
  // page.
  std::optional<net::HttpNoVarySearchData> no_vary_search_;
  std::optional<network::mojom::NoVarySearchParseError>
      no_vary_search_parse_error_;

  // True if headers were received.
  bool were_headers_received_ = false;

  // The final response URL of the initial prerender navigation, recorded in
  // `ReadyToCommitNavigation()`.
  GURL initial_final_response_url_;

  // The beacon URL to report when the prerendered page is activated.
  GURL activation_beacon_url_;

  // The cookies sent in the request for the initial prerender navigation.
  // Populated only when a valid same-origin activation beacon header is present
  // and `ResolvePrerenderActivationBeacon().feature_state == kEnabled` (empty
  // otherwise).
  net::cookie_util::ParsedRequestCookies request_cookies_;

  const bool host_reused_ = false;

  std::unique_ptr<PreloadServingMetrics>
      prerender_initial_preload_serving_metrics_;
  // True if cross-origin subframe navigations are allowed.
  bool allow_cross_origin_subframe_navigation_ = false;

  base::ScopedClosureRunner process_reuse_closure_runner_;

  base::WeakPtrFactory<PrerenderHost> weak_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_PRELOADING_PRERENDER_PRERENDER_HOST_H_
