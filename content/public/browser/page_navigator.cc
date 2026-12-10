// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/page_navigator.h"

#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/site_instance.h"
#include "services/network/public/cpp/resource_request_body.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/blink/public/mojom/frame/frame.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"

namespace content {

OpenURLParams::OpenURLParams(const GURL& url,
                             const Referrer& referrer,
                             ui::mojom::WindowOpenDisposition disposition,
                             ui::PageTransition transition,
                             bool is_renderer_initiated)
    : url(url),
      referrer(referrer),
      disposition(disposition),
      transition(transition),
      is_renderer_initiated(is_renderer_initiated),
      user_gesture(!is_renderer_initiated) {}

OpenURLParams::OpenURLParams(const GURL& url,
                             const Referrer& referrer,
                             ui::mojom::WindowOpenDisposition disposition,
                             ui::PageTransition transition,
                             bool is_renderer_initiated,
                             bool started_from_context_menu)
    : url(url),
      referrer(referrer),
      disposition(disposition),
      transition(transition),
      is_renderer_initiated(is_renderer_initiated),
      user_gesture(!is_renderer_initiated),
      started_from_context_menu(started_from_context_menu) {}

OpenURLParams::OpenURLParams(const GURL& url,
                             const Referrer& referrer,
                             FrameTreeNodeId frame_tree_node_id,
                             ui::mojom::WindowOpenDisposition disposition,
                             ui::PageTransition transition,
                             bool is_renderer_initiated)
    : url(url),
      referrer(referrer),
      frame_tree_node_id(frame_tree_node_id),
      disposition(disposition),
      transition(transition),
      is_renderer_initiated(is_renderer_initiated),
      user_gesture(!is_renderer_initiated) {}

OpenURLParams::~OpenURLParams() = default;

OpenURLParams::OpenURLParams(const OpenURLParams& other) = default;
OpenURLParams& OpenURLParams::operator=(const OpenURLParams& other) = default;
OpenURLParams::OpenURLParams(OpenURLParams&& other) noexcept = default;
OpenURLParams& OpenURLParams::operator=(OpenURLParams&& other) noexcept =
    default;

// static
OpenURLParams OpenURLParams::FromNavigationHandle(NavigationHandle* handle) {
  OpenURLParams params(handle->GetURL(), Referrer(handle->GetReferrer()),
                       handle->GetFrameTreeNodeId(),
                       ui::mojom::WindowOpenDisposition::kCurrentTab,
                       handle->GetPageTransition(),
                       handle->IsRendererInitiated());

  params.initiator_origin = handle->GetInitiatorOrigin();
  params.initiator_base_url = handle->GetInitiatorBaseUrl();
  params.initiator_navigation_state = handle->GetInitiatorNavigationState();
  params.source_site_instance = handle->GetSourceSiteInstance();
  params.user_gesture = handle->HasUserGesture();
  params.started_from_context_menu = handle->WasStartedFromContextMenu();
  params.href_translate = handle->GetHrefTranslate();
  params.reload_type = handle->GetReloadType();
  if (handle->IsInOutermostMainFrame() && handle->GetNavigationUIData()) {
    params.navigation_ui_data =
        handle->GetNavigationUIData()->MaybeCreateForRedispatchedNavigation();
  }

  // NavigationHandle will include all redirects that happened on the way to the
  // the current page in its redirect chain, including the current page itself
  // as the last entry. However OpenURLParams's redirect chain should only
  // include redirects that occurred before the current page. We need to remove
  // the last entry from `handle`'s redirect chain when initializing the
  // OpenURLParams.
  auto redirect_chain = handle->GetRedirectChain();
  DCHECK(redirect_chain.size());
  redirect_chain.pop_back();
  params.redirect_chain = std::move(redirect_chain);

  // TODO(lukasza): Consider also covering |post_data| (and |uses_post|) and
  // |extra_headers| (this is difficult, because we can't cast |handle| to
  // NavigationRequest*, because it may be MockNavigationHandle in unit tests).

#if DCHECK_IS_ON()
  DCHECK(params.Valid());
#endif
  return params;
}

// static
OpenURLParams OpenURLParams::CreateBrowserInitiated(
    const GURL& url,
    ui::mojom::WindowOpenDisposition disposition,
    ui::PageTransition transition,
    const Referrer& referrer,
    bool started_from_context_menu,
    FrameTreeNodeId frame_tree_node_id) {
  OpenURLParams params(url, referrer, frame_tree_node_id, disposition,
                       transition, /*is_renderer_initiated=*/false);
  params.started_from_context_menu = started_from_context_menu;
  return params;
}

// static
OpenURLParams OpenURLParams::CreateRendererInitiated(
    const GURL& url,
    ui::mojom::WindowOpenDisposition disposition,
    ui::PageTransition transition,
    const Referrer& referrer,
    scoped_refptr<InitiatorNavigationState> initiator_navigation_state,
    bool started_from_context_menu,
    FrameTreeNodeId frame_tree_node_id) {
  // TODO(crbug.com/510258191): Check that the `initiator_navigation_state` is
  // not null. This can only be done once we also enforce that all
  // NavigationHandles for a renderer-initiated navigation have a non-null
  // InitiatorNavigationState because some callers of
  // OpenURLParams::CreateRendererInitiated will pass an
  // InitiatorNavigationState retrieved from a NavigationHandle.
  OpenURLParams params(url, referrer, frame_tree_node_id, disposition,
                       transition, /*is_renderer_initiated=*/true);
  params.started_from_context_menu = started_from_context_menu;
  params.initiator_navigation_state = initiator_navigation_state;
  return params;
}

#if DCHECK_IS_ON()
bool OpenURLParams::Valid() const {
  // Make sure URLs that result in an opaque origin have their initiator
  // information set so it can be used by downstream components. If |url|
  // is about:blank or data: URL and |initiator_origin| is set, then we also
  // need |source_site_instance| set so that
  // RenderFrameHostManager::DetermineSiteInstanceForURL() can select the
  // correct SiteInstance for these URLs.
  const bool is_data_or_about =
      url.IsAboutBlank() || url.SchemeIs(url::kDataScheme);
  const bool has_valid_initiator =
      initiator_origin.has_value() &&
      initiator_origin->GetTupleOrPrecursorTupleIfOpaque().IsValid();
  if (is_data_or_about && has_valid_initiator && !source_site_instance)
    return false;

  return true;
}
#endif  // DCHECK_IS_ON()

}  // namespace content
