// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/webview/webview.h"

#include <string>
#include <utility>

#include "base/memory/ptr_util.h"
#include "base/no_destructor.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "content/public/browser/browser_accessibility_state.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/platform/ax_platform_node.h"
#include "ui/accessibility/platform/ax_platform_node_delegate.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/events/event.h"
#include "ui/views/accessibility/tree/widget_ax_manager.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/webview/web_contents_set_background_color.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view_hierarchy_changed_details.h"
#include "ui/views/views_delegate.h"
#include "ui/views/views_features.h"
#include "ui/views/widget/widget.h"

namespace views {

namespace {

// This key indicates that a WebContents is used by a WebView.
const void* const kIsWebViewContentsKey = &kIsWebViewContentsKey;

// A testing stub that creates web contents.
WebView::WebContentsCreator* GetCreatorForTesting() {
  static base::NoDestructor<WebView::WebContentsCreator> creator;
  return creator.get();
}

}  // namespace

WebView::ScopedWebContentsCreatorForTesting::ScopedWebContentsCreatorForTesting(
    WebContentsCreator creator) {
  DCHECK(!*GetCreatorForTesting());
  *GetCreatorForTesting() = creator;
}

WebView::ScopedWebContentsCreatorForTesting::
    ~ScopedWebContentsCreatorForTesting() {
  *GetCreatorForTesting() = WebView::WebContentsCreator();
}

WebView::ScopedAxDisconnectLock::ScopedAxDisconnectLock(
    base::WeakPtr<WebView> web_view)
    : web_view_(web_view) {
  CHECK(web_view_);
  web_view_->UpdateAccessibilityDisconnectState(/*disconnect=*/true);
}

WebView::ScopedAxDisconnectLock::~ScopedAxDisconnectLock() {
  if (web_view_) {
    web_view_->UpdateAccessibilityDisconnectState(/*disconnect=*/false);
  }
}

std::unique_ptr<WebView::ScopedAxDisconnectLock>
WebView::DisconnectWebContentsAccessibility() {
  return base::WrapUnique(
      new ScopedAxDisconnectLock(weak_ptr_factory_.GetWeakPtr()));
}

////////////////////////////////////////////////////////////////////////////////
// WebView, public:

WebView::WebView(content::BrowserContext* browser_context) {
  set_suppress_default_focus_handling();
  ax_mode_observation_.Observe(&ui::AXPlatform::GetInstance());
  SetBrowserContext(browser_context);
  GetViewAccessibility().SetRole(ax::mojom::Role::kWebView);
  // A webview does not need an accessible name as the document title is
  // provided via other means. Providing it here would be redundant.
  // Mark the name as explicitly empty so that accessibility_checks pass.
  GetViewAccessibility().SetName(
      std::string(), ax::mojom::NameFrom::kAttributeExplicitlyEmpty);
}

WebView::~WebView() {
  SetWebContents(nullptr);  // Make sure all necessary tear-down takes place.
  browser_context_ = nullptr;
}

// static
bool WebView::IsWebViewContents(const content::WebContents* web_contents) {
  return web_contents->GetUserData(kIsWebViewContentsKey);
}

content::WebContents* WebView::GetWebContents(const GURL& url,
                                              base::Location creator_location) {
  if (!web_contents()) {
    if (!browser_context_) {
      return nullptr;
    }
    wc_owner_ = CreateWebContents(browser_context_, url, creator_location);
    wc_owner_->SetDelegate(this);
    SetWebContents(wc_owner_.get());
  }
  return web_contents();
}

void WebView::SetWebContents(content::WebContents* replacement) {
  TRACE_EVENT0("views", "WebView::SetWebContents");
  if (replacement == web_contents()) {
    return;
  }

  GetViewAccessibility().RemoveChildTreeID();
  SetNativeViewHostAccessibleParent(nullptr);

  TakeCrashedOverlayView(nullptr);
  DetachWebContentsNativeView();
  WebContentsObserver::Observe(replacement);

  // Do not remove the observation of the previously hosted WebContents to allow
  // the WebContents to continue to use the source for colors and receive update
  // notifications when in the background and not directly part of a UI
  // hierarchy. This avoids color pop-in if the WebContents is re-inserted into
  // the same hierarchy at a later point in time.
  // Note that if the widget is not ready yet, we don't set the color provider
  // source to avoid clearing the existing one.
  if (replacement) {
    if (ui::ColorProviderSource* color_provider_source =
            GetColorProviderSourceForWebContents()) {
      replacement->SetColorProviderSource(color_provider_source);
    }
    replacement->SetUserData(kIsWebViewContentsKey,
                             std::make_unique<base::SupportsUserData::Data>());
  }

  // web_contents() now returns |replacement| from here onwards.
  if (wc_owner_.get() != replacement) {
    wc_owner_.reset();
  }
  AttachWebContentsNativeView();

  if (replacement && replacement->GetPrimaryMainFrame()->IsRenderFrameLive()) {
    SetUpNewMainFrame(replacement->GetPrimaryMainFrame());
  } else {
    LostMainFrame();
  }
}

void WebView::SetOwnedWebContents(
    std::unique_ptr<content::WebContents> replacement) {
  if (!replacement) {
    SetWebContents(nullptr);
    return;
  }

  wc_owner_ = std::move(replacement);
  wc_owner_->SetDelegate(this);
  SetWebContents(wc_owner_.get());
}

content::BrowserContext* WebView::GetBrowserContext() {
  return browser_context_;
}

void WebView::SetBrowserContext(content::BrowserContext* browser_context) {
  browser_context_ = browser_context;
}

void WebView::LoadInitialURL(const GURL& url,
                             HttpsUpgradePolicy https_upgrade_policy,
                             base::Location invoke_location) {
  content::NavigationController::LoadURLParams params(url);
  params.referrer = content::Referrer();
  params.transition_type = ui::PAGE_TRANSITION_AUTO_TOPLEVEL;
  params.force_no_https_upgrade =
      https_upgrade_policy == HttpsUpgradePolicy::kNoUpgrade;

  const GURL initial_url =
      base::FeatureList::IsEnabled(features::kApplyInitialUrlToWebContents)
          ? url
          : GURL();
  content::WebContents* web_contents =
      GetWebContents(initial_url, invoke_location);
  CHECK(web_contents, base::NotFatalUntil::M163);
  web_contents->GetController().LoadURLWithParams(params);
}

void WebView::SetFastResize(bool fast_resize) {
  holder_->set_fast_resize(fast_resize);
}

bool WebView::GetFastResize() const {
  return holder_->fast_resize();
}

void WebView::EnableSizingFromWebContents(const gfx::Size& min_size,
                                          const gfx::Size& max_size) {
  CHECK(!max_size.IsEmpty(), base::NotFatalUntil::M163);
  min_size_ = min_size;
  max_size_ = max_size;
  if (web_contents() &&
      web_contents()->GetPrimaryMainFrame()->IsRenderFrameLive()) {
    MaybeEnableAutoResize(web_contents()->GetPrimaryMainFrame());
  }
}

const gfx::Size& WebView::AutoResizeMinSize() const {
  return min_size_;
}

const gfx::Size& WebView::AutoResizeMaxSize() const {
  return max_size_;
}

void WebView::TakeCrashedOverlayViewImpl(
    std::unique_ptr<View> crashed_overlay_view,
    ReturnCrashOverlayToOwnerCallback return_to_owner) {
  if (crashed_overlay_view.get()) {
    CHECK(!crashed_overlay_view->owned_by_client());
  }

  if (crashed_overlay_view_.view()) {
    View* old_view = crashed_overlay_view_.view();
    std::move(return_crashed_overlay_to_owner_).Run(RemoveChildViewT(old_view));
    // Show the hosted web contents view iff the crashed
    // overlay is NOT showing, to ensure hit testing is
    // correct on Mac. See https://crbug.com/896508
    holder_->SetVisible(true);
  }

  if (crashed_overlay_view) {
    crashed_overlay_view_.SetView(
        AddChildView(std::move(crashed_overlay_view)));
    return_crashed_overlay_to_owner_ = std::move(return_to_owner);
    holder_->SetVisible(false);
    crashed_overlay_view_.view()->SetBoundsRect(GetLocalBounds());
  } else {
    crashed_overlay_view_.SetView(nullptr);
  }

  UpdateCrashedOverlayView();
}

std::nullptr_t WebView::TakeCrashedOverlayView(std::nullptr_t) {
  TakeCrashedOverlayView(std::unique_ptr<View>());
  return nullptr;
}

std::unique_ptr<View> WebView::DetachCrashedOverlayViewImpl() {
  if (!crashed_overlay_view_) {
    return nullptr;
  }
  std::unique_ptr<View> old_view =
      RemoveChildViewT(crashed_overlay_view_.view());
  crashed_overlay_view_.SetView(nullptr);
  return_crashed_overlay_to_owner_.Reset();
  // Show the hosted web contents view iff the crashed
  // overlay is NOT showing, to ensure hit testing is
  // correct on Mac. See https://crbug.com/896508
  holder_->SetVisible(true);
  UpdateCrashedOverlayView();
  return old_view;
}

base::CallbackListSubscription WebView::AddWebContentsAttachedCallback(
    WebContentsAttachedCallback callback) {
  return web_contents_attached_callbacks_.Add(callback);
}

base::CallbackListSubscription WebView::AddWebContentsDetachedCallback(
    WebContentsDetachedCallback callback) {
  return web_contents_detached_callbacks_.Add(callback);
}

base::CallbackListSubscription WebView::AddWebContentsFocusedCallback(
    WebContentsFocusedCallback callback) {
  return web_contents_focused_callbacks_.Add(callback);
}

////////////////////////////////////////////////////////////////////////////////
// WebView, View overrides:

void WebView::OnBoundsChanged(const gfx::Rect& previous_bounds) {
  View* overlay = crashed_overlay_view_.view();
  if (overlay) {
    overlay->SetBoundsRect(GetLocalBounds());
  }

  // In most cases, the holder is simply sized to fill this WebView's bounds.
  // Only WebContentses that are in fullscreen mode and being screen-captured
  // will engage the special layout/sizing behavior.
  gfx::Rect holder_bounds = GetContentsBounds();
  if (!web_contents() || !web_contents()->IsBeingCaptured() ||
      web_contents()->GetPreferredSize().IsEmpty() ||
      !(web_contents()->GetDelegate() &&
        web_contents()->GetDelegate()->IsFullscreenForTabOrPending(
            web_contents()))) {
    // Reset the native view size.
    holder_->SetNativeViewSize(gfx::Size());
    holder_->SetBoundsRect(holder_bounds);
    if (is_letterboxing_) {
      is_letterboxing_ = false;
      OnLetterboxingChanged();
    }
    return;
  }

  // For screen-captured fullscreened content, scale the |holder_| to fit within
  // this View and center it.
  const gfx::Size capture_size = web_contents()->GetPreferredSize();
  const int64_t x =
      static_cast<int64_t>(capture_size.width()) * holder_bounds.height();
  const int64_t y =
      static_cast<int64_t>(capture_size.height()) * holder_bounds.width();
  if (y < x) {
    holder_bounds.ClampToCenteredSize(gfx::Size(
        holder_bounds.width(), static_cast<int>(y / capture_size.width())));
  } else {
    holder_bounds.ClampToCenteredSize(gfx::Size(
        static_cast<int>(x / capture_size.height()), holder_bounds.height()));
  }

  if (!is_letterboxing_) {
    is_letterboxing_ = true;
    OnLetterboxingChanged();
  }
  holder_->SetNativeViewSize(capture_size);
  holder_->SetBoundsRect(holder_bounds);
}

void WebView::ViewHierarchyChanged(const ViewHierarchyChangedDetails& details) {
  if (details.is_add) {
    AttachWebContentsNativeView();
  }
}

bool WebView::SkipDefaultKeyEventProcessing(const ui::KeyEvent& event) {
  if (allow_accelerators_deprecated_ ||
      (web_contents() &&
       GetAcceleratorHandlingFor(*web_contents()) ==
           WebContentsAcceleratorHandling::kProcessBeforeRenderer)) {
    return FocusManager::IsTabTraversalKeyEvent(event);
  }

  // Don't look-up accelerators or tab-traversal if we are showing a non-crashed
  // TabContents.
  // We'll first give the page a chance to process the key events.  If it does
  // not process them, they'll be returned to us and we'll treat them as
  // accelerators then.
  return IsWebContentsAlive();
}

bool WebView::OnMousePressed(const ui::MouseEvent& event) {
  // A left-click within WebView is a request to focus.  The area within the
  // native view child is excluded since it will be handling mouse pressed
  // events itself (http://crbug.com/436192).
  if (event.IsOnlyLeftMouseButton() && HitTestPoint(event.location())) {
    gfx::Point location_in_holder = event.location();
    ConvertPointToTarget(this, holder_, &location_in_holder);
    if (!holder_->HitTestPoint(location_in_holder)) {
      RequestFocus();
      return true;
    }
  }
  return View::OnMousePressed(event);
}

void WebView::OnFocus() {
  // A WebView can be focused in a few ways:
  //
  // - Click inside the hosted NativeView:
  //   The native view (aura::Window or NSView) will be focused, which causes
  //   the WebContents to notify its observer via
  //   WebContentsObserver::OnWebContentsFocused(). WebView observes the
  //   WebContents' focus change, then updates views::FocusManager by calling
  //   View::RequestFocus(), which eventually calls WebView::OnFocus().
  //   This makes the HTML element :focused, but not :focus-visible (usually
  //   this means the element has no focus ring).
  //
  // - Click on the WebView (outside the NativeView):
  //   Handled by WebView::OnMousePressed(), which calls RequestFocus(), which
  //   eventually calls WebView::OnFocus().
  //   This restores the HTML document's last focused element and the previous
  //   :focus and :focus-visible state.
  //   For the HTML document's initial focus, :focus-visible will be added.
  //
  // - Programmatic focus:
  //   Some code calls FocusManager::SetFocusedView() directly, invoking
  //   WebView::OnFocus().
  //   This restores the HTML document's last focused element and the previous
  //   :focus and :focus-visible state.
  //   For the HTML document's initial focus, :focus-visible will be added.
  //
  // - Focus traversal (i.e., Tab and Shift+Tab):
  //   FocusManager::AdvanceFocus() calls
  //   View::AboutToRequestFocusFromTabTraversal(), where WebView invokes
  //   WebContents::FocusThroughTabTraversal(). This focuses the first
  //   focusable element (e.g., a <button>).
  //   FocusManager then calls SetFocusedView(), invoking WebView::OnFocus().
  //   The focused HTML element becomes :focused and :focus-visible (has focus
  //   ring).
  //
  if (IsWebContentsAlive()) {
    web_contents()->Focus();
  }
}

void WebView::AboutToRequestFocusFromTabTraversal(bool reverse) {
  if (IsWebContentsAlive()) {
    web_contents()->FocusThroughTabTraversal(reverse);
  }
}

void WebView::AddedToWidget() {
  // Track lifecycle even before WebContents is attached.
  UpdateWidgetAXManagerObservation();
  if (!web_contents()) {
    return;
  }

  if (ui::ColorProviderSource* color_provider_source =
          GetColorProviderSourceForWebContents()) {
    web_contents()->SetColorProviderSource(color_provider_source);
  }

  // If added to a widget hierarchy and |holder_| already has a NativeView
  // attached, update the accessible parent here to support reparenting the
  // WebView.
  if (holder_->native_view()) {
    SetNativeViewHostAccessibleParent(parent());
  }
}

ui::ColorProviderSource* WebView::GetColorProviderSourceForWebContents() {
  return GetWidget();
}

void WebView::RemovedFromWidget() {
  // Immediately clear the accessible parent upon being removed, as it's a
  // weak reference to an object that is about to be destroyed.
  if (holder_->native_view()) {
    SetNativeViewHostAccessibleParent(nullptr);
  }

  widget_ax_manager_observation_.Reset();
}

View::FocusBehavior WebView::GetFocusBehavior() const {
  if (ax_disconnect_count_ > 0) {
    return FocusBehavior::NEVER;
  }
  return View::GetFocusBehavior();
}

gfx::NativeViewAccessible WebView::GetNativeViewAccessible() {
  if (::features::IsAccessibilityTreeForViewsEnabled()) {
    // When ViewsAX is enabled, WebView must be exposed as a normal View node in
    // the Views accessibility tree. The legacy behavior below is a platform
    // hack: it replaces the WebView's native accessible with the WebContents'
    // native accessible (AXFragmentRootPlatformNodeWin /
    // RenderWidgetHostViewCocoa) so the web AXTree shows up in the platform
    // tree even though WebView itself is skipped. This was needed because Views
    // lacked support of the kChildTreeId behavior implemented in
    // BrowserAccessibilityManager. With ViewsAX, the Webview is now treated as
    // any other view and the web content is exposed as a child tree through the
    // kChildTreeId attribute.
    return View::GetNativeViewAccessible();
  }

  if (IsWebContentsAlive()) {
    content::RenderWidgetHostView* host_view =
        web_contents()->GetRenderWidgetHostView();
    if (host_view) {
      gfx::NativeViewAccessible accessible =
          host_view->GetNativeViewAccessible();
      if (accessible) {
        // |accessible| needs to know whether this is the primary WebContents.
        if (is_primary_web_contents_for_window_) {
          if (auto* ax_platform_node =
                  ui::AXPlatformNode::FromNativeViewAccessible(accessible)) {
            ax_platform_node->GetDelegate()->SetIsPrimaryWebContentsForWindow();
          }
        }
        return accessible;
      }
    }
  }
  return View::GetNativeViewAccessible();
}

void WebView::OnAXModeAdded(ui::AXMode mode) {
  if (!GetWidget() || !web_contents()) {
    return;
  }

  // AX platform may have been initialized after the holder_'s native view was
  // created but this may not happen on some platforms as the accessible object
  // may not have been present when this WebView was created. So, update it when
  // AX mode is added.
  //
  // TODO(crbug.com/40672441): Remove when we enable ViewsAX by default.
  // `OnWidgetAXManagerEnabled` will take care of this instead.
  if (!::features::IsAccessibilityTreeForViewsEnabled()) {
    SetNativeViewHostAccessibleParent(parent());
  }
}

////////////////////////////////////////////////////////////////////////////////
// WebView, content::WebContentsDelegate implementation:

////////////////////////////////////////////////////////////////////////////////
// WebView, content::WebContentsObserver implementation:

void WebView::RenderFrameCreated(content::RenderFrameHost* render_frame_host) {
  // Only handle the initial main frame, not speculative ones.
  if (render_frame_host != web_contents()->GetPrimaryMainFrame()) {
    return;
  }

  SetUpNewMainFrame(render_frame_host);
}

void WebView::RenderFrameDeleted(content::RenderFrameHost* render_frame_host) {
  // Only handle the active main frame, not speculative ones.
  if (render_frame_host != web_contents()->GetPrimaryMainFrame()) {
    return;
  }

  LostMainFrame();
}

void WebView::RenderFrameHostChanged(content::RenderFrameHost* old_host,
                                     content::RenderFrameHost* new_host) {
  // Since we skipped speculative main frames in RenderFrameCreated, we must
  // watch for them being swapped in by watching for RenderFrameHostChanged().
  if (new_host != web_contents()->GetPrimaryMainFrame()) {
    return;
  }

  // Ignore the initial main frame host, as there's no renderer frame for it
  // yet. If the DCHECK fires, then we would need to handle the initial main
  // frame when it its renderer frame is created.
  if (!old_host) {
    CHECK(!new_host->IsRenderFrameLive(), base::NotFatalUntil::M163);
    return;
  }

  SetUpNewMainFrame(new_host);
}

void WebView::PrimaryPageWillBeDeactivated(content::Page&) {
  if (ViewAccessibility::IsViewsAccessibilityTreeEnabled()) {
    SetNativeViewHostAccessibleParent(nullptr);
  }
}

void WebView::PrimaryPageChanged(content::Page&) {
  if (ViewAccessibility::IsViewsAccessibilityTreeEnabled()) {
    NotifyAccessibilityWebContentsChanged();
  }
}

void WebView::DidToggleFullscreenModeForTab(bool entered_fullscreen,
                                            bool will_cause_resize) {
  // Notify a bounds change on fullscreen change even though it actually
  // doesn't change. Cast needs this see https://crbug.com/1144255.
  OnBoundsChanged(bounds());
  NotifyAccessibilityWebContentsChanged();
}

void WebView::OnWebContentsFocused(
    content::RenderWidgetHost* render_widget_host) {
  RequestFocusWithReason(FocusManager::FocusChangeReason::kFocusNativeView);
  web_contents_focused_callbacks_.Notify(this);
}

void WebView::AXTreeIDForMainFrameHasChanged() {
  NotifyAccessibilityWebContentsChanged();
}

void WebView::WebContentsDestroyed() {
  SetWebContents(nullptr);
}

void WebView::ResizeDueToAutoResize(content::WebContents* source,
                                    const gfx::Size& new_size) {
  if (source != web_contents()) {
    return;
  }

  SetPreferredSize(new_size);
}

////////////////////////////////////////////////////////////////////////////////
// WebView, private:

void WebView::AttachWebContentsNativeView() {
  TRACE_EVENT0("views", "WebView::AttachWebContentsNativeView");
  // Prevents attachment if the WebView isn't already in a Widget, or it's
  // already attached.
  if (!GetWidget() || !web_contents()) {
    return;
  }

  gfx::NativeView view_to_attach = web_contents()->GetNativeView();
  OnBoundsChanged(bounds());
  if (holder_->native_view() == view_to_attach) {
    return;
  }

  const auto* bg_color =
      WebContentsSetBackgroundColor::FromWebContents(web_contents());
  if (bg_color) {
    holder_->SetBackgroundColorWhenClipped(bg_color->color());
  } else {
    holder_->SetBackgroundColorWhenClipped(std::nullopt);
  }

  holder_->Attach(view_to_attach);

  // We set the parent accessible of the native view to be our parent.
  SetNativeViewHostAccessibleParent(parent());

  UpdateWidgetAXManagerObservation();

  // The WebContents is not focused automatically when attached, so we need to
  // tell the WebContents it has focus if this has focus.
  if (HasFocus()) {
    OnFocus();
  }

  web_contents_attached_callbacks_.Notify(this);
}

void WebView::DetachWebContentsNativeView() {
  TRACE_EVENT0("views", "WebView::DetachWebContentsNativeView");
  if (web_contents()) {
    holder_->Detach();
    web_contents_detached_callbacks_.Notify(this);
  }
}

void WebView::UpdateCrashedOverlayView() {
  View* overlay = crashed_overlay_view_.view();
  if (web_contents() && web_contents()->IsCrashed() && overlay) {
    SetFocusBehavior(FocusBehavior::NEVER);
    overlay->SetVisible(true);
    return;
  }

  SetFocusBehavior(web_contents() ? FocusBehavior::ALWAYS
                                  : FocusBehavior::NEVER);

  if (overlay) {
    overlay->SetVisible(false);
  }
}

void WebView::SetNativeViewHostAccessibleParent(View* parent) {
  // The NativeView needs the accessible of an ancestor that platform APIs
  // expose. That is never the web view itself, because its own accessible
  // belongs to the web contents.
  gfx::NativeViewAccessible parent_accessible = gfx::NativeViewAccessible();
  if (parent) {
    bool expose_parent = !ViewAccessibility::IsViewsAccessibilityTreeEnabled();
    if (!expose_parent &&
        GetViewAccessibility().GetChildTreeID() != ui::AXTreeIDUnknown()) {
      Widget* widget = GetWidget();
      WidgetAXManager* manager = widget ? widget->ax_manager() : nullptr;
      expose_parent = manager && manager->is_enabled();
    }
    if (expose_parent) {
      parent_accessible = parent->GetNativeViewAccessible();
    }
  }

  if (holder_->native_view()) {
    holder_->SetParentAccessible(parent_accessible);
  }

  if (web_contents() && ::features::IsAccessibilityTreeForViewsEnabled()) {
    web_contents()->NotifyAccessibilityParentChanged();
  }
}

void WebView::NotifyAccessibilityWebContentsChanged() {
  if (!lock_child_ax_tree_id_override_) {
    content::RenderFrameHost* rfh =
        web_contents() ? web_contents()->GetPrimaryMainFrame() : nullptr;
    const ui::AXTreeID child_tree_id =
        rfh ? rfh->GetAXTreeID() : ui::AXTreeIDUnknown();
    if (child_tree_id != ui::AXTreeIDUnknown()) {
      GetViewAccessibility().SetChildTreeID(child_tree_id);
    } else {
      GetViewAccessibility().RemoveChildTreeID();
    }

    // The WebView is the ignored host of the web content accessibility tree.
    // It shouldn't be exposed to platform APIs.
    if (ViewAccessibility::IsViewsAccessibilityTreeEnabled()) {
      GetViewAccessibility().SetIsIgnored(
          GetViewAccessibility().GetChildTreeID() != ui::AXTreeIDUnknown());
      SetNativeViewHostAccessibleParent(parent());
    }
  }
  NotifyAccessibilityEventDeprecated(ax::mojom::Event::kChildrenChanged, false);
}

void WebView::UpdateAccessibilityDisconnectState(bool disconnect) {
  if (disconnect) {
    CHECK_GE(ax_disconnect_count_, 0);
    ax_disconnect_count_++;
    if (ax_disconnect_count_ > 1) {
      // Already disconnected.
      return;
    }

    // We set the WebView to be not accessible while disconnected, so that it
    // won't receive screen reader focus or be navigable by keyboard. We achieve
    // this by marking it as ignored, and also as a leaf, because the children
    // of an ignored view still may be accessible if the parent is not marked as
    // a leaf.
    GetViewAccessibility().SetIsIgnored(true);
    GetViewAccessibility().SetIsLeaf(true);

    // The accessibility architecture bridges the native views tree to the
    // WebContents tree using a ChildTreeID. Setting the WebView as ignored/leaf
    // is not enough to stop screen readers from accessing the WebContents tree
    // if the ChildTreeID bridge is still intact. We explicitly sever the
    // connection by removing the ChildTreeID.
    GetViewAccessibility().RemoveChildTreeID();
    SetNativeViewHostAccessibleParent(parent());

    // The WebView listens for WebContents updates and automatically
    // reattaches the ChildTreeID when properties change. We must lock it to
    // prevent it from restoring the bridge while disconnected.
    set_lock_child_ax_tree_id_override(true);
  } else {
    CHECK_GT(ax_disconnect_count_, 0);
    ax_disconnect_count_--;
    if (ax_disconnect_count_ > 0) {
      // Still disconnected.
      return;
    }

    set_lock_child_ax_tree_id_override(false);
    GetViewAccessibility().SetIsIgnored(false);
    GetViewAccessibility().SetIsLeaf(false);

    // Restore the ChildTreeID connection to the WebContents tree.
    NotifyAccessibilityWebContentsChanged();
  }
}

void WebView::OnWidgetAXManagerEnabled() {
  if (holder_->native_view()) {
    SetNativeViewHostAccessibleParent(parent());
  }
}

void WebView::OnWidgetAXManagerDisabled() {
  SetNativeViewHostAccessibleParent(nullptr);
}

bool WebView::IsWebContentsAlive() const {
  return web_contents() && !web_contents()->IsCrashed();
}

void WebView::UpdateWidgetAXManagerObservation() {
  if (!::features::IsAccessibilityTreeForViewsEnabled()) {
    return;
  }

  Widget* widget = GetWidget();
  if (!widget) {
    return;
  }

  WidgetAXManager* manager = widget->ax_manager();
  if (widget_ax_manager_observation_.GetSource() != manager) {
    widget_ax_manager_observation_.Reset();
    if (manager) {
      widget_ax_manager_observation_.Observe(manager);
    }
  }
  if (!manager) {
    return;
  }

  if (manager->is_enabled()) {
    if (holder_->native_view()) {
      SetNativeViewHostAccessibleParent(parent());
    }
  }
}

bool WebView::IsObservingAXModeForTesting() {
  return ax_mode_observation_.IsObserving();
}

bool WebView::IsObservingWidgetAXManagerForTesting() {
  return widget_ax_manager_observation_.IsObserving();
}

std::unique_ptr<content::WebContents> WebView::CreateWebContents(
    content::BrowserContext* browser_context,
    const GURL& url,
    base::Location creator_location) {
  std::unique_ptr<content::WebContents> contents;
  if (*GetCreatorForTesting()) {
    contents = GetCreatorForTesting()->Run(browser_context);
  }

  if (!contents) {
    content::WebContents::CreateParams create_params(browser_context,
                                                     creator_location);
    if (!url.is_empty()) {
      create_params.site_instance =
          content::SiteInstance::CreateForURL(browser_context, url);
    }
    return content::WebContents::Create(create_params);
  }

  return contents;
}

void WebView::SetUpNewMainFrame(content::RenderFrameHost* frame_host) {
  MaybeEnableAutoResize(frame_host);
  UpdateCrashedOverlayView();
  NotifyAccessibilityWebContentsChanged();
  if (HasFocus()) {
    OnFocus();
  }
}

void WebView::LostMainFrame() {
  UpdateCrashedOverlayView();
  NotifyAccessibilityWebContentsChanged();
}

void WebView::MaybeEnableAutoResize(content::RenderFrameHost* frame_host) {
  CHECK(frame_host->IsRenderFrameLive(), base::NotFatalUntil::M163);
  if (!max_size_.IsEmpty()) {
    frame_host->GetView()->EnableAutoResize(min_size_, max_size_);
  }
}

BEGIN_METADATA(WebView)
END_METADATA

}  // namespace views
