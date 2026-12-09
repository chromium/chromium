// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_SIDE_PANEL_SIDE_PANEL_ZOOM_HELPER_H_
#define CHROME_BROWSER_UI_VIEWS_SIDE_PANEL_SIDE_PANEL_ZOOM_HELPER_H_

#include "base/callback_list.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "components/zoom/zoom_controller.h"
#include "components/zoom/zoom_observer.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/base/class_property.h"
#include "ui/views/view_observer.h"

class BrowserWindowInterface;

namespace content {
class RenderWidgetHost;
class WebContents;
}  // namespace content

namespace views {
class View;
class WebView;
}  // namespace views

// Set to true on the `views::WebView` in a side panel entry's content view to
// make the browser's zoom commands act on its `WebContents` while they have
// focus. The `views::WebView` must be tagged and in the entry's content view by
// the time the entry is shown, and the `WebContents` set on it must already
// have a `zoom::ZoomController`. Entries are not zoomable by default.
extern const ui::ClassProperty<bool>* const kSidePanelZoomableWebViewKey;

// Makes the browser's zoom commands follow the `WebContents` of the zoomable
// `views::WebView` showing in the side panel, if there is one. It observes
// which `WebContents` that `views::WebView` hosts, and their focus and zoom,
// and refreshes the zoom commands when any of them change.
class SidePanelZoomHelper : public views::ViewObserver,
                            public content::WebContentsObserver,
                            public zoom::ZoomObserver {
 public:
  explicit SidePanelZoomHelper(BrowserWindowInterface& browser);
  SidePanelZoomHelper(const SidePanelZoomHelper&) = delete;
  SidePanelZoomHelper& operator=(const SidePanelZoomHelper&) = delete;
  ~SidePanelZoomHelper() override;

  // Sets the content view of the entry showing in the side panel, or `nullptr`
  // if there is none.
  void SetShowingContent(views::View* content);

  // Returns the `WebContents` of the zoomable `views::WebView` while they have
  // focus, or `nullptr`.
  content::WebContents* GetFocusedZoomableContents();

  // Tells the browser to refresh the enabled state of its zoom commands.
  void UpdateZoomCommands();

  // views::ViewObserver:
  void OnViewIsDeleting(views::View* observed_view) override;

  // content::WebContentsObserver:
  void OnWebContentsFocused(
      content::RenderWidgetHost* render_widget_host) override;
  void OnWebContentsLostFocus(
      content::RenderWidgetHost* render_widget_host) override;

  // zoom::ZoomObserver:
  void OnZoomControllerDestroyed(
      zoom::ZoomController* zoom_controller) override;
  void OnZoomChanged(
      const zoom::ZoomController::ZoomChangedEventData& data) override;

 private:
  // Starts following the `WebContents` hosted by `web_view`, which may be
  // `nullptr`.
  void SetZoomableWebView(views::WebView* web_view);

  // Called when the zoomable `views::WebView` starts or stops hosting
  // `WebContents`. It also stops hosting `WebContents` that are destroyed.
  void OnWebContentsAttached(views::WebView* web_view);
  void OnWebContentsDetached(views::WebView* web_view);

  // Starts observing `contents`, which may be `nullptr`, instead of the
  // `WebContents` observed so far.
  void ObserveZoomableContents(content::WebContents* contents);

  const raw_ref<BrowserWindowInterface> browser_;

  // Observes the zoomable `views::WebView`, which can be deleted while its
  // entry is showing.
  base::ScopedObservation<views::View, views::ViewObserver>
      web_view_observation_{this};
  base::CallbackListSubscription web_contents_attached_subscription_;
  base::CallbackListSubscription web_contents_detached_subscription_;

  base::ScopedObservation<zoom::ZoomController, zoom::ZoomObserver>
      zoom_observation_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_SIDE_PANEL_SIDE_PANEL_ZOOM_HELPER_H_
