// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/preloading/prerender/prerender_no_vary_search_commit_deferring_condition.h"

#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "base/trace_event/typed_macros.h"
#include "content/browser/preloading/prerender/prerender_host.h"
#include "content/browser/renderer_host/frame_tree.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/navigation_request.h"
#include "content/public/browser/preloading_trigger_type.h"
#include "content/public/browser/render_frame_host.h"

namespace content {

namespace {

// Returns the root prerender frame tree node associated with navigation_request
// of ongoing prerender activation.
FrameTreeNode* GetRootPrerenderFrameTreeNode(
    FrameTreeNodeId prerender_frame_tree_node_id) {
  FrameTreeNode* root =
      FrameTreeNode::GloballyFindByID(prerender_frame_tree_node_id);
  if (root) {
    CHECK(root->IsOutermostMainFrame());
  }
  return root;
}

enum class WillCommitDecision {
  kProceedNoPrerenderFrameTreeNode,
  kProceedNoUrlMatch,
  kProceedAlreadyNavigated,
  kProceedUrlIdentical,
  kDeferToUpdatePrerenderURL,
};

const char* DecisionToReasonString(WillCommitDecision decision) {
  switch (decision) {
    case WillCommitDecision::kProceedNoPrerenderFrameTreeNode:
      return "no_prerender_frame_tree_node";
    case WillCommitDecision::kProceedNoUrlMatch:
      return "no_url_match";
    case WillCommitDecision::kProceedAlreadyNavigated:
      return "already_navigated";
    case WillCommitDecision::kProceedUrlIdentical:
      return "url_identical";
    case WillCommitDecision::kDeferToUpdatePrerenderURL:
      return "defer_to_update_prerender_url";
  }
}

WillCommitDecision GetWillCommitDecision(
    FrameTreeNodeId candidate_prerender_frame_tree_node_id,
    const GURL& navigation_url) {
  FrameTreeNode* prerender_frame_tree_node =
      GetRootPrerenderFrameTreeNode(candidate_prerender_frame_tree_node_id);
  // If the prerender FrameTreeNode is gone, the prerender activation is allowed
  // to continue here but will fail soon.
  if (!prerender_frame_tree_node) {
    return WillCommitDecision::kProceedNoPrerenderFrameTreeNode;
  }
  // If there is no need to change the URL of the prerender before using it
  // continue. Otherwise inform the prerender renderer to update its URL
  // and wait for it to finish before proceeding. This is needed because
  // the omnibox should reflect the navigation URL which is an inexact match
  // via No Vary Search to the prerender URL.
  PrerenderHost& prerender_host =
      PrerenderHost::GetFromFrameTreeNode(*prerender_frame_tree_node);
  // If we cannot match the navigation URL the prerender activation is allowed
  // to continue here but will fail soon. This can happen when matching
  // by No-Vary-Search hint and the No-Vary-Search header doesn't agree.
  if (!prerender_host.IsUrlMatch(navigation_url)) {
    return WillCommitDecision::kProceedNoUrlMatch;
  }
  // If the prerender has been redirected or navigated to a URL that no longer
  // matches the prerender's URL (including No-Vary-Search equivalence), we do
  // not change URL. A prerendered page can navigate to another same-site URL
  // during prerendering. E.g. a prerendered page navigates from
  // URL-A-with-NoVarySearch to URL-B. The omnibox should reflect URL-B instead
  // of URL-A-with-NoVarySearch. However, for embedder-initiated prerenders, if
  // the prerendered page stayed on its initial unredirected document and only
  // performed a same-document URL update (e.g. via history.replaceState)
  // changing No-Vary-Search ignored parameters without changing the fragment,
  // it should still update to the activating navigation URL.
  const GURL& initial_url = prerender_host.GetInitialUrl();
  const GURL& last_committed_url =
      prerender_host.GetPrerenderedMainFrameHost()->GetLastCommittedURL();
  const bool has_same_fragment =
      last_committed_url.has_ref() == initial_url.has_ref() &&
      last_committed_url.ref() == initial_url.ref();
  const bool is_equivalent_to_initial_url =
      last_committed_url == initial_url ||
      (prerender_host.trigger_type() == PreloadingTriggerType::kEmbedder &&
       prerender_host.is_on_initial_unredirected_document() &&
       last_committed_url.is_valid() && initial_url.is_valid() &&
       has_same_fragment && prerender_host.no_vary_search().has_value() &&
       prerender_host.no_vary_search()->AreEquivalent(last_committed_url,
                                                      initial_url));
  if (!is_equivalent_to_initial_url) {
    TRACE_EVENT_INSTANT("navigation",
                        "PrerenderNoVarySearchCommitDeferringCondition::"
                        "AlreadyNavigated",
                        "initial_url", initial_url.spec(), "last_committed_url",
                        last_committed_url.spec());
    return WillCommitDecision::kProceedAlreadyNavigated;
  }
  // If the prerender's initial URL or last committed URL is already the same as
  // the navigation URL there is no need to change URL. Checking `initial_url ==
  // navigation_url` also preserves exact-match activations where the
  // prerendered page intentionally modified ignored query parameters via
  // history.replaceState.
  if (initial_url == navigation_url || last_committed_url == navigation_url) {
    return WillCommitDecision::kProceedUrlIdentical;
  }
  return WillCommitDecision::kDeferToUpdatePrerenderURL;
}

}  // namespace

// static
std::unique_ptr<CommitDeferringCondition>
PrerenderNoVarySearchCommitDeferringCondition::MaybeCreate(
    NavigationRequest& navigation_request,
    NavigationType navigation_type,
    std::optional<FrameTreeNodeId> candidate_prerender_frame_tree_node_id) {
  // Don't create if this navigation is not for prerender page activation.
  if (navigation_type != NavigationType::kPrerenderedPageActivation) {
    return nullptr;
  }
  TRACE_EVENT("navigation",
              "PrerenderNoVarySearchCommitDeferringCondition::MaybeCreate");

  return base::WrapUnique(new PrerenderNoVarySearchCommitDeferringCondition(
      navigation_request, candidate_prerender_frame_tree_node_id.value()));
}

// static
void PrerenderNoVarySearchCommitDeferringCondition::OnUrlUpdated(
    base::TimeTicks defer_start_time,
    std::string histogram_suffix,
    base::OnceClosure resume) {
  // Resume the prerender activation.
  base::TimeDelta time_delta = base::TimeTicks::Now() - defer_start_time;
  base::UmaHistogramTimes(
      "Navigation.Prerender.NoVarySearchCommitDeferTime" + histogram_suffix,
      time_delta);
  std::move(resume).Run();
}

PrerenderNoVarySearchCommitDeferringCondition::
    ~PrerenderNoVarySearchCommitDeferringCondition() = default;

PrerenderNoVarySearchCommitDeferringCondition::
    PrerenderNoVarySearchCommitDeferringCondition(
        NavigationRequest& navigation_request,
        FrameTreeNodeId candidate_prerender_frame_tree_node_id)
    : CommitDeferringCondition(navigation_request),
      candidate_prerender_frame_tree_node_id_(
          candidate_prerender_frame_tree_node_id) {
  CHECK(candidate_prerender_frame_tree_node_id_);
}

CommitDeferringCondition::Result
PrerenderNoVarySearchCommitDeferringCondition::WillCommitNavigation(
    base::OnceClosure resume) {
  TRACE_EVENT("navigation",
              "PrerenderNoVarySearchCommitDeferringCondition::"
              "WillCommitNavigation");

  WillCommitDecision decision = GetWillCommitDecision(
      candidate_prerender_frame_tree_node_id_, GetNavigationHandle().GetURL());
  TRACE_EVENT_INSTANT(
      "navigation",
      "PrerenderNoVarySearchCommitDeferringCondition::WillCommitNavigation::"
      "Decision",
      "reason", DecisionToReasonString(decision));

  if (decision != WillCommitDecision::kDeferToUpdatePrerenderURL) {
    return Result::kProceed;
  }

  FrameTreeNode* prerender_frame_tree_node =
      GetRootPrerenderFrameTreeNode(candidate_prerender_frame_tree_node_id_);
  CHECK(prerender_frame_tree_node);
  PrerenderHost& prerender_host =
      PrerenderHost::GetFromFrameTreeNode(*prerender_frame_tree_node);

  // Inform prerender renderer to change its URL. Make sure the two URLs are
  // same origin.
  CHECK(prerender_host.GetPrerenderedMainFrameHost()
            ->GetLastCommittedOrigin()
            .IsSameOriginWith(GetNavigationHandle().GetURL()));
  prerender_host.GetPrerenderedMainFrameHost()
      ->GetAssociatedLocalFrame()
      ->UpdatePrerenderURL(
          GetNavigationHandle().GetURL(),
          base::BindOnce(
              PrerenderNoVarySearchCommitDeferringCondition::OnUrlUpdated,
              base::TimeTicks::Now(), prerender_host.GetHistogramSuffix(),
              std::move(resume)));
  // Defer the prerender activation until the ongoing prerender main frame
  // changes the URL.
  return Result::kDefer;
}

const char* PrerenderNoVarySearchCommitDeferringCondition::TraceEventName()
    const {
  return "PrerenderNoVarySearchCommitDeferringCondition";
}

}  // namespace content
