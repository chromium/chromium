// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/persistent_widgets/persistent_widget_navigation_throttle.h"

#include "base/check.h"
#include "base/feature_list.h"
#include "content/browser/renderer_host/navigation_request.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/browser/frame_type.h"
#include "content/public/browser/navigation_handle.h"
#include "third_party/blink/public/common/features.h"

namespace content {

// static
void PersistentWidgetNavigationThrottle::MaybeCreateAndAdd(
    NavigationThrottleRegistry& registry) {
  NavigationHandle& handle = registry.GetNavigationHandle();
  if (handle.GetNavigatingFrameType() !=
      FrameType::kPersistentWidgetMainFrame) {
    return;
  }
  registry.AddThrottle(std::make_unique<PersistentWidgetNavigationThrottle>(
      base::PassKey<PersistentWidgetNavigationThrottle>(), registry));
}

PersistentWidgetNavigationThrottle::PersistentWidgetNavigationThrottle(
    base::PassKey<PersistentWidgetNavigationThrottle>,
    NavigationThrottleRegistry& registry)
    : NavigationThrottle(registry) {
  CHECK(base::FeatureList::IsEnabled(blink::features::kPersistentWidgetAPI));
}

PersistentWidgetNavigationThrottle::~PersistentWidgetNavigationThrottle() =
    default;

NavigationThrottle::ThrottleCheckResult
PersistentWidgetNavigationThrottle::WillStartRequest() {
  return CheckOrigin(NavigationRequest::From(navigation_handle())
                         ->GetTentativeOriginAtRequestTime());
}

NavigationThrottle::ThrottleCheckResult
PersistentWidgetNavigationThrottle::WillRedirectRequest() {
  return CheckOrigin(NavigationRequest::From(navigation_handle())
                         ->GetTentativeOriginAtRequestTime());
}

NavigationThrottle::ThrottleCheckResult
PersistentWidgetNavigationThrottle::WillProcessResponse() {
  std::optional<url::Origin> origin_to_commit =
      navigation_handle()->GetOriginToCommit();
  if (!origin_to_commit.has_value()) {
    // Responses that won't be rendered (e.g. downloads and 204s) have no
    // origin to commit. Fail closed, consistent with
    // WillCommitWithoutUrlLoader().
    return CANCEL_AND_IGNORE;
  }
  return CheckOrigin(*origin_to_commit);
}

NavigationThrottle::ThrottleCheckResult
PersistentWidgetNavigationThrottle::WillCommitWithoutUrlLoader() {
  if (navigation_handle()->IsSameDocument()) {
    return PROCEED;
  }
  std::optional<url::Origin> origin_to_commit =
      navigation_handle()->GetOriginToCommit();
  if (!origin_to_commit.has_value()) {
    return CANCEL_AND_IGNORE;
  }
  return CheckOrigin(*origin_to_commit);
}

const char* PersistentWidgetNavigationThrottle::GetNameForLogging() {
  return "PersistentWidgetNavigationThrottle";
}

NavigationThrottle::ThrottleCheckResult
PersistentWidgetNavigationThrottle::CheckOrigin(
    const url::Origin& target_origin) {
  // See the comment in PersistentWidgetManager::GetOrCreatePersistentWidget for
  // why the persistent widget's main frame must remain same-origin with both
  // its outer embedding document and the outermost main frame.
  RenderFrameHostImpl* outer_doc = NavigationRequest::From(navigation_handle())
                                       ->GetParentFrameOrOuterDocument();
  if (!outer_doc) {
    return CANCEL_AND_IGNORE;
  }
  const url::Origin& outer_origin = outer_doc->GetLastCommittedOrigin();
  const url::Origin& top_origin =
      outer_doc->GetOutermostMainFrame()->GetLastCommittedOrigin();
  if (target_origin.opaque() || outer_origin.opaque() || top_origin.opaque() ||
      !target_origin.IsSameOriginWith(outer_origin) ||
      !target_origin.IsSameOriginWith(top_origin)) {
    return CANCEL_AND_IGNORE;
  }
  return PROCEED;
}

}  // namespace content
