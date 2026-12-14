// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/popup_menu_helper_mac.h"

#include "base/numerics/safe_conversions.h"
#import "content/app_shim_remote_cocoa/render_widget_host_view_cocoa.h"
#include "content/browser/permissions/permission_controller_impl.h"
#include "content/browser/renderer_host/frame_tree.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_view_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_view_mac.h"
#include "content/common/content_export.h"
#include "content/public/browser/web_contents.h"
#import "ui/base/cocoa/base_view.h"

namespace content {

namespace {

bool g_allow_showing_popup_menus = true;

// Interval at which to check whether a permission prompt has appeared after
// the menu was opened.
constexpr base::TimeDelta kOcclusionCheckInterval = base::Milliseconds(100);

}  // namespace

PopupMenuHelper::PopupMenuHelper(
    Delegate* delegate,
    RenderFrameHost* render_frame_host,
    mojo::PendingRemote<blink::mojom::PopupMenuClient> popup_client)
    : delegate_(delegate),
      render_frame_host_(
          static_cast<RenderFrameHostImpl*>(render_frame_host)->GetWeakPtr()),
      popup_client_(std::move(popup_client)) {
  RenderWidgetHost* widget_host =
      render_frame_host->GetRenderViewHost()->GetWidget();
  observation_.Observe(widget_host);

  popup_client_.set_disconnect_handler(
      base::BindOnce(&PopupMenuHelper::Hide, weak_ptr_factory_.GetWeakPtr()));
}

PopupMenuHelper::~PopupMenuHelper() {
  Hide();
}

void PopupMenuHelper::ShowPopupMenu(
    const gfx::Rect& bounds,
    double item_font_size,
    int selected_item,
    std::vector<blink::mojom::MenuItemPtr> items,
    bool right_aligned,
    bool allow_multiple_selection) {
  // Only single selection list boxes show a popup on Mac.
  CHECK(!allow_multiple_selection, base::NotFatalUntil::M152);
  if (!g_allow_showing_popup_menus) {
    return;
  }

  // AppKit sizes and repositions native NSMenu windows opaquely based on item
  // count, font size, selected item, and screen/Dock edges, so the menu can
  // overlap a permission prompt even when its anchor rect does not. Suppress
  // the popup whenever a permission prompt is active (or the view cannot be
  // resolved).
  RenderWidgetHostViewMac* rwhvm = GetRootRenderWidgetHostView();
  if (!rwhvm || IsPermissionPromptShowing(rwhvm)) {
    popup_client_->DidCancel();
    delegate_->OnMenuClosed();  // May delete |this|.
    return;
  }

  // The native menu runs a nested run loop in which application tasks are
  // pumped, so a permission prompt may appear after the menu has opened.
  // Re-evaluate periodically and dismiss the menu if one appears. The timer
  // must be started before DisplayPopupMenu(), which may run the nested loop
  // synchronously. See https://crbug.com/514069975
  occlusion_check_timer_.Start(
      FROM_HERE, kOcclusionCheckInterval, this,
      &PopupMenuHelper::CheckPermissionPromptOcclusion);

  remote_runner_.reset();
  rwhvm->GetNSView()->DisplayPopupMenu(
      remote_cocoa::mojom::PopupMenu::New(
          std::move(items), bounds, item_font_size, right_aligned,
          selected_item, remote_runner_.BindNewPipeAndPassReceiver()),
      base::BindOnce(&PopupMenuHelper::PopupMenuClosed,
                     weak_ptr_factory_.GetWeakPtr()));
}

void PopupMenuHelper::Hide() {
  occlusion_check_timer_.Stop();
  if (remote_runner_) {
    remote_runner_->Hide();
  }
  popup_was_hidden_ = true;
  popup_client_.reset();
}

bool PopupMenuHelper::IsPermissionPromptShowing(
    RenderWidgetHostViewMac* rwhvm) const {
  // This function is used for a security feature, and therefore, if there is
  // any early-exit, it must fail-safe. Therefore, if the frame or web contents
  // cannot be accessed, then no verification can be done as to whether the
  // permission prompt is showing and it must be assumed that it is and that the
  // popup menu cannot be shown. On the positive side of things, if these early
  // exits are taken, it's likely because things are actively being torn down
  // and the user won't mind that their popup menu isn't shown.
  if (!render_frame_host_ || !rwhvm) {
    return true;
  }
  WebContents* root_web_contents = rwhvm->GetWebContents();
  if (!root_web_contents) {
    return true;
  }

  auto has_permission_prompt = [](WebContents* target) {
    if (!target) {
      return false;
    }
    auto* permission_controller = PermissionControllerImpl::FromBrowserContext(
        target->GetBrowserContext());
    return permission_controller &&
           permission_controller->GetExclusionAreaBoundsInScreen(target)
               .has_value();
  };

  if (has_permission_prompt(root_web_contents)) {
    return true;
  }

  WebContents* outermost_web_contents =
      root_web_contents->GetOutermostWebContents();
  const bool outermost_is_distinct =
      outermost_web_contents != root_web_contents;
  if (outermost_is_distinct && has_permission_prompt(outermost_web_contents)) {
    return true;
  }

  WebContents* frame_web_contents =
      WebContents::FromRenderFrameHost(render_frame_host_.get());
  const bool frame_is_distinct = frame_web_contents != root_web_contents &&
                                 frame_web_contents != outermost_web_contents;
  return frame_is_distinct && has_permission_prompt(frame_web_contents);
}

void PopupMenuHelper::CheckPermissionPromptOcclusion() {
  if (popup_was_hidden_ ||
      !IsPermissionPromptShowing(GetRootRenderWidgetHostView())) {
    return;
  }
  if (popup_client_) {
    popup_client_->DidCancel();
  }
  Hide();
}

RenderWidgetHostViewMac* PopupMenuHelper::GetRootRenderWidgetHostView() const {
  if (!render_frame_host_) {
    return nullptr;
  }
  RenderWidgetHostViewBase* view = render_frame_host_->GetView();
  if (!view) {
    return nullptr;
  }
  RenderWidgetHostViewBase* root_view = view->GetRootView();
  if (!root_view) {
    return nullptr;
  }
  CHECK(!root_view->IsRenderWidgetHostViewChildFrame());
  return static_cast<RenderWidgetHostViewMac*>(root_view);
}

void PopupMenuHelper::RenderWidgetHostVisibilityChanged(
    RenderWidgetHost* widget_host,
    bool became_visible) {
  if (!became_visible)
    Hide();
}

void PopupMenuHelper::RenderWidgetHostDestroyed(RenderWidgetHost* widget_host) {
  CHECK(observation_.IsObservingSource(widget_host), base::NotFatalUntil::M152);
  observation_.Reset();
}

void PopupMenuHelper::PopupMenuClosed(std::optional<uint32_t> selected_item) {
  occlusion_check_timer_.Stop();

  // The RenderFrameHost may be deleted while running the menu, or it may have
  // requested the close. Don't notify in these cases.
  if (popup_client_ && !popup_was_hidden_) {
    if (selected_item.has_value()) {
      popup_client_->DidAcceptIndices(
          {base::saturated_cast<int32_t>(*selected_item)});
    } else {
      popup_client_->DidCancel();
    }
  }

  delegate_->OnMenuClosed();  // May delete |this|.
}

// As declared in //content/public/browser/popup_menu.h.
CONTENT_EXPORT void DontShowPopupMenus() {
  g_allow_showing_popup_menus = false;
}

}  // namespace content
