// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/side_panel/side_panel_zoom_helper.h"

#include "base/functional/bind.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"

DEFINE_UI_CLASS_PROPERTY_KEY(bool, kSidePanelZoomableWebViewKey, false)

namespace {

// Returns the first `views::WebView` tagged with
// `kSidePanelZoomableWebViewKey` in the hierarchy of `view`, or `nullptr`.
views::WebView* FindZoomableWebView(views::View* view) {
  if (view->GetProperty(kSidePanelZoomableWebViewKey)) {
    if (auto* const web_view = views::AsViewClass<views::WebView>(view)) {
      return web_view;
    }
  }
  for (views::View* const child : view->children()) {
    if (views::WebView* const web_view = FindZoomableWebView(child)) {
      return web_view;
    }
  }
  return nullptr;
}

}  // namespace

SidePanelZoomHelper::SidePanelZoomHelper(BrowserWindowInterface& browser)
    : browser_(browser) {}

SidePanelZoomHelper::~SidePanelZoomHelper() = default;

void SidePanelZoomHelper::SetShowingContent(views::View* content) {
  SetZoomableWebView(content ? FindZoomableWebView(content) : nullptr);
}

content::WebContents* SidePanelZoomHelper::GetFocusedZoomableContents() {
  content::WebContents* const contents = web_contents();
  if (!contents || !zoom::ZoomController::FromWebContents(contents)) {
    return nullptr;
  }
  content::RenderWidgetHostView* const view =
      contents->GetRenderWidgetHostView();
  return view && view->HasFocus() ? contents : nullptr;
}

void SidePanelZoomHelper::UpdateZoomCommands() {
  if (auto* const command_controller =
          chrome::BrowserCommandController::From(&*browser_)) {
    command_controller->ZoomStateChanged();
  }
}

void SidePanelZoomHelper::OnViewIsDeleting(views::View* observed_view) {
  SetZoomableWebView(nullptr);
}

void SidePanelZoomHelper::OnWebContentsFocused(
    content::RenderWidgetHost* render_widget_host) {
  UpdateZoomCommands();
}

void SidePanelZoomHelper::OnWebContentsLostFocus(
    content::RenderWidgetHost* render_widget_host) {
  UpdateZoomCommands();
}

void SidePanelZoomHelper::OnZoomControllerDestroyed(
    zoom::ZoomController* zoom_controller) {
  zoom_observation_.Reset();
}

void SidePanelZoomHelper::OnZoomChanged(
    const zoom::ZoomController::ZoomChangedEventData& data) {
  UpdateZoomCommands();
}

void SidePanelZoomHelper::SetZoomableWebView(views::WebView* web_view) {
  if (web_view == web_view_observation_.GetSource()) {
    return;
  }
  web_view_observation_.Reset();
  web_contents_attached_subscription_ = {};
  web_contents_detached_subscription_ = {};
  if (web_view) {
    web_view_observation_.Observe(web_view);
    // Unretained is safe because the subscriptions are owned by `this`.
    web_contents_attached_subscription_ =
        web_view->AddWebContentsAttachedCallback(
            base::BindRepeating(&SidePanelZoomHelper::OnWebContentsAttached,
                                base::Unretained(this)));
    web_contents_detached_subscription_ =
        web_view->AddWebContentsDetachedCallback(
            base::BindRepeating(&SidePanelZoomHelper::OnWebContentsDetached,
                                base::Unretained(this)));
  }
  ObserveZoomableContents(web_view ? web_view->web_contents() : nullptr);
}

void SidePanelZoomHelper::OnWebContentsAttached(views::WebView* web_view) {
  ObserveZoomableContents(web_view->web_contents());
}

void SidePanelZoomHelper::OnWebContentsDetached(views::WebView* web_view) {
  // `web_view` still returns the `WebContents` that it is about to stop
  // hosting, which may be because they are being destroyed.
  ObserveZoomableContents(nullptr);
}

void SidePanelZoomHelper::ObserveZoomableContents(
    content::WebContents* contents) {
  zoom_observation_.Reset();
  Observe(contents);
  if (auto* const zoom_controller =
          contents ? zoom::ZoomController::FromWebContents(contents)
                   : nullptr) {
    zoom_observation_.Observe(zoom_controller);
  }
  // The zoom commands may have been targeting the previous `WebContents`.
  UpdateZoomCommands();
}
