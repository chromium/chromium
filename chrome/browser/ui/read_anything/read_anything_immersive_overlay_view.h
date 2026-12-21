// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_READ_ANYTHING_READ_ANYTHING_IMMERSIVE_OVERLAY_VIEW_H_
#define CHROME_BROWSER_UI_READ_ANYTHING_READ_ANYTHING_IMMERSIVE_OVERLAY_VIEW_H_

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/read_anything/read_anything_contents_wrapper.h"
#include "chrome/browser/ui/read_anything/read_anything_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_enums.h"
#include "chrome/browser/ui/read_anything/read_anything_immersive_activation_observer.h"
#include "chrome/browser/ui/read_anything/read_anything_lifecycle_observer.h"
#include "printing/buildflags/buildflags.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view.h"

using read_anything::mojom::ReadAnythingOpenTrigger;

class ContentsWebView;
class ReadAnythingImmersiveWebView;

namespace printing {
class ScopedTabPrintTargetOverride;
}

// This view is an overlay that sits on top of the main web contents. It's
// used to house the UI for the Immersive Reading Mode feature, which provides
// a distraction-free reading mode.
class ReadAnythingImmersiveOverlayView
    : public views::View,
      public ReadAnythingImmersiveActivationObserver,
      public ReadAnythingLifecycleObserver {
  METADATA_HEADER(ReadAnythingImmersiveOverlayView, views::View)

 public:
  explicit ReadAnythingImmersiveOverlayView(ContentsWebView* contents_web_view);
  ~ReadAnythingImmersiveOverlayView() override;

  ReadAnythingImmersiveOverlayView(const ReadAnythingImmersiveOverlayView&) =
      delete;
  ReadAnythingImmersiveOverlayView& operator=(
      const ReadAnythingImmersiveOverlayView&) = delete;

  void ShowUI(ReadAnythingContentsWrapper contents_wrapper,
              ReadAnythingOpenTrigger trigger);

  // Closes the overlay and returns ownership of the WebUIContentsWrapper to the
  // caller.
  ReadAnythingContentsWrapper CloseUI();

  // ReadAnythingImmersiveActivationObserver:
  void OnShowImmersive(ReadAnythingOpenTrigger trigger) override;
  void OnCloseImmersive() override;

  // ReadAnythingLifecycleObserver:
  void OnDestroyed() override;

  // Adds a callback to be notified when the ReadAnythingImmersiveWebView
  // receives focus. This is used by the MultiContentsView to switch focus in
  // split views when a user clicks on IRM in the inactive pane.
  base::CallbackListSubscription AddWebViewFocusedCallback(
      base::RepeatingCallback<void(views::WebView*)> callback);

 private:
  // Called when a new WebContents is attached to the ContentsWebView.
  void OnWebContentsAttached(views::WebView* web_view);

  // Called when the WebContents is detached from the ContentsWebView.
  void OnWebContentsDetached(views::WebView* web_view);

  // Unsubscribes from the current controller, if any.
  void UnsubscribeFromController();

  // Subscribes to the controller for the given web contents.
  void SubscribeToController(views::WebView* web_view);

  // Callback for when the immersive web view is ready to be shown.
  void OnShowUI(ReadAnythingOpenTrigger trigger);

  // Forward the focus event to the focus_callback_list_ observers.
  void OnImmersiveWebViewFocused(views::WebView* web_view);

  // Schedules `RefocusImmersiveWebView()` when the covered tab contents
  // receives focus while the overlay is shown.
  void OnCoveredWebContentsFocused(views::WebView*);

  // Moves focus back to IRM (or its active modal dialog) if the browser window
  // and tab are active and the covered tab still holds native focus.
  void RefocusImmersiveWebView();

  // Helper method to retrieve the TabInterface from the contents_web_view_.
  tabs::TabInterface* GetTabInterface(views::WebView* web_view = nullptr);

  raw_ptr<ContentsWebView> contents_web_view_ = nullptr;
  // Subscriptions to the ContentsWebView callbacks, which notify us if a new
  // WebContents was added or removed from the main WebContentsView.
  base::CallbackListSubscription webcontents_attached_subscription_;
  base::CallbackListSubscription webcontents_detached_subscription_;

  // The controller that we are currently observing. This is the controller
  // associated with the WebContents currently displayed in contents_web_view_.
  raw_ptr<ReadAnythingController> controller_ = nullptr;

  raw_ptr<ReadAnythingImmersiveWebView> immersive_web_view_ = nullptr;

  base::RepeatingCallbackList<void(views::WebView*)> focus_callback_list_;
  base::CallbackListSubscription immersive_view_focus_subscription_;
  base::CallbackListSubscription contents_view_focus_subscription_;

  // Used to disconnect the main WebContents accessibility tree while IRM is
  // open.
  std::unique_ptr<views::WebView::ScopedAxDisconnectLock>
      scoped_accessibility_disconnecter_;

  // Used to hide tab modal UIs (like the FedCM identity popup) while IRM is
  // open.
  std::unique_ptr<tabs::ScopedTabModalUI> scoped_tab_modal_ui_;

#if BUILDFLAG(ENABLE_PRINTING)
  // Used to route print commands for the tab to the IRM WebContents while IRM
  // is open.
  std::unique_ptr<printing::ScopedTabPrintTargetOverride>
      scoped_print_target_override_;
#endif

  base::WeakPtrFactory<ReadAnythingImmersiveOverlayView> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_READ_ANYTHING_READ_ANYTHING_IMMERSIVE_OVERLAY_VIEW_H_
