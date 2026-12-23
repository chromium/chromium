// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/accessibility/web_contents_accessibility_android.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "content/browser/accessibility/browser_accessibility_android.h"
#include "content/browser/accessibility/browser_accessibility_manager_android.h"
#include "content/browser/accessibility/browser_accessibility_state_impl.h"
#include "content/browser/android/render_widget_host_connector.h"
#include "content/browser/renderer_host/frame_tree.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_android.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/scoped_accessibility_mode.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_tree_data.h"
#include "ui/accessibility/ax_tree_manager.h"
#include "ui/accessibility/platform/ax_platform.h"
#include "url/gurl.h"

namespace content {

class WebContentsAccessibilityAndroid::Connector
    : public RenderWidgetHostConnector {
 public:
  Connector(WebContents* web_contents,
            WebContentsAccessibilityAndroid* accessibility);
  ~Connector() override = default;

  void DeleteEarly();

  // RenderWidgetHostConnector:
  void UpdateRenderProcessConnection(
      RenderWidgetHostViewAndroid* old_rwhva,
      RenderWidgetHostViewAndroid* new_rhwva) override;

 private:
  std::unique_ptr<WebContentsAccessibilityAndroid> accessibility_;
};

WebContentsAccessibilityAndroid::Connector::Connector(
    WebContents* web_contents,
    WebContentsAccessibilityAndroid* accessibility)
    : RenderWidgetHostConnector(web_contents), accessibility_(accessibility) {
  Initialize();
}

void WebContentsAccessibilityAndroid::Connector::DeleteEarly() {
  RenderWidgetHostConnector::DestroyEarly();
}

void WebContentsAccessibilityAndroid::Connector::UpdateRenderProcessConnection(
    RenderWidgetHostViewAndroid* old_rwhva,
    RenderWidgetHostViewAndroid* new_rwhva) {
  if (old_rwhva) {
    old_rwhva->SetWebContentsAccessibility(nullptr);
  }
  if (new_rwhva) {
    new_rwhva->SetWebContentsAccessibility(&accessibility_->helper());
  }
  accessibility_->helper().UpdateBrowserAccessibilityManager();
}

WebContentsAccessibilityAndroid::WebContentsAccessibilityAndroid(
    WebContents* web_contents)
    : WebContentsObserver(web_contents),
      web_contents_(static_cast<WebContentsImpl*>(web_contents)) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Create `connector_` last: it can call `UpdateBrowserAccessibilityManager()`
  // right away, which needs `web_contents_` and `helper_`'s weak pointers.
  connector_ = new Connector(web_contents, this);
}

WebContentsAccessibilityAndroid::~WebContentsAccessibilityAndroid() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void WebContentsAccessibilityAndroid::InnerWebContentsAttached(
    WebContents* inner_web_contents,
    RenderFrameHost* render_frame_host) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!scoped_accessibility_mode_) {
    return;
  }
  BrowserAccessibilityStateImpl* accessibility_state =
      BrowserAccessibilityStateImpl::GetInstance();
  for (WebContentsImpl* wc : static_cast<WebContentsImpl*>(inner_web_contents)
                                 ->GetWebContentsAndAllInner()) {
    if (!wc->IsBeingDestroyed() && !wc->IsNeverComposited()) {
      inner_scoped_accessibility_modes_.push_back(
          accessibility_state->CreateScopedModeForWebContents(
              wc, scoped_accessibility_mode_->mode()));
    }
  }
}

BrowserAccessibilityManagerAndroid*
WebContentsAccessibilityAndroid::GetRootBrowserAccessibilityManager() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return static_cast<BrowserAccessibilityManagerAndroid*>(
      web_contents_->GetRootBrowserAccessibilityManager());
}

ui::AXMode WebContentsAccessibilityAndroid::GetAccessibilityModeForMetrics()
    const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return web_contents_->GetAccessibilityMode();
}

void WebContentsAccessibilityAndroid::SetScopedAXMode(
    std::optional<ui::AXMode> mode) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!mode) {
    scoped_accessibility_mode_.reset();
  } else {
    scoped_accessibility_mode_ =
        BrowserAccessibilityStateImpl::GetInstance()
            ->CreateScopedModeForWebContents(web_contents_, *mode);
  }
  UpdateInnerScopedAccessibilityModes();
}

void WebContentsAccessibilityAndroid::ReEnableRendererAccessibility(
    WebContents* web_contents) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(web_contents, base::NotFatalUntil::M159);

  // The web contents may have changed, so update the reference just in case.
  web_contents_ = static_cast<WebContentsImpl*>(web_contents);
  Observe(web_contents_);

  // A request to re-enable renderer accessibility implies AT use on the
  // Java-side, so we need to set the root manager's reference to `helper_` to
  // rebuild the C++ -> Java bridge.
  //
  // If we are re-enabling, the root manager may already be connected, in which
  // case we can set its weak pointer to `helper_`. However, if a user has
  // rapidly turned accessibility on/off, the manager may not be ready. If the
  // manager is not ready, the framework will continue polling until it is
  // connected.
  if (BrowserAccessibilityManagerAndroid* manager =
          GetRootBrowserAccessibilityManager()) {
    manager->set_web_contents_accessibility(helper_.GetWeakPtr());
  }
}

bool WebContentsAccessibilityAndroid::PerformEditAction(
    BrowserAccessibilityAndroid& node,
    ax::mojom::Action action) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!web_contents_) {
    return false;
  }
  RenderFrameHostImpl* target_rfh = nullptr;
  if (BrowserAccessibilityManagerAndroid* root_manager =
          GetRootBrowserAccessibilityManager();
      root_manager && &node == root_manager->GetBrowserAccessibilityRoot()) {
    target_rfh = web_contents_->GetFocusedFrame();
  }
  if (!target_rfh) {
    target_rfh = RenderFrameHostImpl::FromAXTreeID(node.manager()->GetTreeID());
  }
  ui::BrowserAccessibilityManager* target_manager =
      target_rfh ? target_rfh->browser_accessibility_manager() : nullptr;
  ui::BrowserAccessibility* target_root =
      target_manager ? target_manager->GetBrowserAccessibilityRoot() : nullptr;
  if (!target_root) {
    return false;
  }
  WebContentsImpl* target_web_contents =
      WebContentsImpl::FromRenderFrameHostImpl(target_rfh);
  const bool should_notify_edit_action =
      target_web_contents && target_rfh->IsActive() &&
      !target_web_contents->ShouldIgnoreInputEvents() &&
      target_web_contents->GetFocusedWebContents() == target_web_contents;

  ui::AXActionData action_data;
  action_data.action = action;
  action_data.target_node_id = target_root->GetId();
  target_rfh->AccessibilityPerformAction(action_data);
  if (should_notify_edit_action) {
    // Update recent interaction time (so IsClipboardPasteAllowed() permits
    // ACTION_PASTE in Chrome and WebView) and notify
    // WebContentsObserver::OnPaste on the owning focused WebContentsImpl after
    // dispatching the async action IPC so `target_rfh` is not used after
    // synchronous observers.
    target_web_contents->NotifyEditAction(action == ax::mojom::Action::kPaste);
  }
  ui::AXPlatform::GetInstance().OnActionFromAssistiveTech();
  return true;
}

void WebContentsAccessibilityAndroid::OnJavaObjectDeleteEarly() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  connector_->DeleteEarly();
}

bool WebContentsAccessibilityAndroid::HasScopedAXModeForTesting() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return scoped_accessibility_mode_ != nullptr;
}

bool WebContentsAccessibilityAndroid::IsLoadingForTesting() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return web_contents_->IsLoading();
}

bool WebContentsAccessibilityAndroid::IsChildTreeLoadedForTesting(
    const ui::AXTreeManager& child_manager) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!child_manager.GetTreeData().loaded) {
    return false;
  }
  // Reject stale trees from pending-delete `RenderFrameHost`s and verify
  // attached child trees against their committed URLs (mirroring
  // `DumpAccessibilityTestBase::WaitForAllFramesLoaded()`). That prevents
  // same-process frames reusing a `RenderFrameHost` from matching an initial
  // `about:blank` tree with `loaded == true`, without requiring unattached or
  // render-throttled frames to have loaded accessibility managers.
  for (FrameTreeNode* frame_node :
       web_contents_->GetPrimaryFrameTree().Nodes()) {
    if (frame_node->current_frame_host()->browser_accessibility_manager() ==
        &child_manager) {
      const GURL& expected_url = frame_node->current_url();
      return expected_url.is_empty() || expected_url.IsAboutBlank() ||
             expected_url.IsAboutSrcdoc() ||
             frame_node->current_frame_host()->IsErrorDocument() ||
             child_manager.GetTreeData().url == expected_url.spec();
    }
  }
  return false;
}

void WebContentsAccessibilityAndroid::UpdateInnerScopedAccessibilityModes() {
  // Scope the page's mode to any attached inner WebContents too (such as
  // GuestView / SlimWebViewGuest, which do not have their own Java
  // WebContentsAccessibilityImpl and delegate to the outer instance).
  if (!scoped_accessibility_mode_) {
    inner_scoped_accessibility_modes_.clear();
    return;
  }
  BrowserAccessibilityStateImpl* accessibility_state =
      BrowserAccessibilityStateImpl::GetInstance();
  std::vector<std::unique_ptr<ScopedAccessibilityMode>> new_inner_modes;
  for (WebContentsImpl* wc : web_contents_->GetWebContentsAndAllInner()) {
    if (wc != web_contents_ && !wc->IsBeingDestroyed() &&
        !wc->IsNeverComposited()) {
      new_inner_modes.push_back(
          accessibility_state->CreateScopedModeForWebContents(
              wc, scoped_accessibility_mode_->mode()));
    }
  }
  inner_scoped_accessibility_modes_ = std::move(new_inner_modes);
}

}  // namespace content
