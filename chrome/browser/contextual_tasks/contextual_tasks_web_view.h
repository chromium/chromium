// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_WEB_VIEW_H_
#define CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_WEB_VIEW_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "components/infobars/core/infobar_container.h"
#include "components/web_modal/web_contents_modal_dialog_manager_delegate.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom-forward.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "ui/views/controls/webview/web_contents_delegate_views.h"
#include "ui/views/view.h"

namespace blink::mojom {
class FileChooserParams;
}  // namespace blink::mojom

namespace content {
class FileSelectListener;
class NavigationHandle;
class RenderFrameHost;
class WebContents;
struct OpenURLParams;
}  // namespace content

namespace input {
struct NativeWebKeyboardEvent;
}  // namespace input

class BrowserWindowInterface;
class InfoBarContainerView;
class Profile;

namespace views {
class AccessiblePaneView;
class WebView;
}  // namespace views

namespace web_modal {
class WebContentsModalDialogHost;
}  // namespace web_modal

namespace contextual_tasks {

class ContextualTasksScrimView;
class ContextualTasksUIBase;

class ContextualTasksWebView
    : public views::View,
      public infobars::InfoBarContainer::Delegate,
      public web_modal::WebContentsModalDialogManagerDelegate,
      public views::WebContentsDelegateViews<ContextualTasksWebView>,
      public content::WebContentsObserver {
  METADATA_HEADER(ContextualTasksWebView, views::View)

 public:
  // Height of the top toolbar pane in DIPs.
  static constexpr int kToolbarHeight = 46;

  // Configures a transparent base background and the theme-appropriate
  // preferred color scheme on `wc` for hosting in the Contextual Tasks side
  // panel, allowing the side panel's solid background to show through before
  // page styles load without triggering Blink's #121212 dark color-adjust
  // fallback.
  static void ConfigureWebContentsBackground(content::WebContents* wc,
                                             Profile* profile);

  explicit ContextualTasksWebView(
      BrowserWindowInterface* browser_window,
      content::WebContents* toolbar_web_contents = nullptr,
      content::WebContents* scrim_web_contents = nullptr);
  ~ContextualTasksWebView() override;

  base::WeakPtr<ContextualTasksWebView> GetWeakPtr();

  // Sets the WebContents to be displayed in the content WebView.
  void SetWebContents(content::WebContents* wc);

  // Returns the WebContents currently displayed in the content WebView.
  content::WebContents* web_contents() const;

  // Focuses the main content WebView.
  void RequestContentViewFocus();

  // Toggles the visibility of the ghost loader overlay.
  void SetGhostLoaderVisible(bool visible);

  // Returns whether the ghost loader overlay is currently visible.
  bool IsGhostLoaderVisible() const;

  // Toggles the visibility of the protected page error scrim overlay.
  void SetErrorPageVisible(bool visible);

  // Returns whether the protected page error scrim overlay is currently
  // visible.
  bool IsErrorPageVisible() const;

  // Announces `text` as an accessibility alert on `toolbar_web_view_`, queuing
  // it until `AddedToWidget()` only if the view has not been attached to a
  // widget for the first time yet.
  void AnnounceAlert(const std::u16string& text);

  const std::optional<std::u16string>& pending_alert_for_testing() const {
    return pending_alert_;
  }

  // views::View:
  void AddedToWidget() override;
  void RemovedFromWidget() override;
  void OnThemeChanged() override;

  // content::WebContentsDelegate:
  void RequestMediaAccessPermission(
      content::WebContents* web_contents,
      const content::MediaStreamRequest& request,
      content::MediaResponseCallback callback) override;
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override;
  content::WebContents* AddNewContents(
      content::WebContents* source,
      std::unique_ptr<content::WebContents> new_contents,
      const GURL& target_url,
      ui::mojom::WindowOpenDisposition disposition,
      const blink::mojom::WindowFeatures& window_features,
      bool user_gesture,
      bool* was_blocked) override;
  void RunFileChooser(content::RenderFrameHost* render_frame_host,
                      scoped_refptr<content::FileSelectListener> listener,
                      const blink::mojom::FileChooserParams& params) override;
  std::optional<gfx::Rect> GetWindowBoundsInScreen() override;
  bool HandleKeyboardEvent(content::WebContents* source,
                           const input::NativeWebKeyboardEvent& event) override;
  void ContentsZoomChange(bool zoom_in) override;
  bool TakeFocus(content::WebContents* source, bool reverse) override;

  // content::WebContentsObserver:
  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidRedirectNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidFirstVisuallyNonEmptyPaint() override;
  void DidStopLoading() override;

  // web_modal::WebContentsModalDialogManagerDelegate:
  web_modal::WebContentsModalDialogHost* GetWebContentsModalDialogHost(
      content::WebContents* web_contents) override;

  // infobars::InfoBarContainer::Delegate:
  void InfoBarContainerStateChanged(bool is_animating) override;

  // Returns the accessible panes hosted by this view for `F6` pane rotation.
  // When a permission chip is visible in the side panel toolbar, the toolbar
  // pane is ordered immediately after the content pane so a single `F6` from
  // the side panel web contents reaches `<permission-chip>` and the next `F6`
  // rotates out to the main browser panes.
  std::vector<views::View*> GetAccessiblePanes();

  // Returns the accessible pane wrapping `toolbar_web_view_`.
  views::AccessiblePaneView* toolbar_pane();

  // Returns the toolbar WebView, which is used for the header UI in the
  // rearchitected side panel.
  views::WebView* toolbar_web_view();

  // Returns the infobar container view hosted below the toolbar.
  InfoBarContainerView* infobar_container() { return infobar_container_; }

  // Returns the main content WebView.
  views::WebView* content_web_view() { return content_web_view_; }

  // Returns the scrim view overlaying the main content.
  ContextualTasksScrimView* scrim_view() { return scrim_view_; }

 private:
  class ToolbarPaneView;
  class ToolbarWebView;

  // Attach a modal dialog manager to a WebContents so that dialogs can be
  // displayed correctly while in the side panel.
  void AttachWebContentsModalDialogManager(content::WebContents* web_contents);

  // Detach the modal dialog manager from the provided WebContents. This should
  // happen when the contents is detached from the side panel.
  void DetachWebContentsModalDialogManager(content::WebContents* web_contents);

  // Returns whether the task associated with the current WebContents is waiting
  // for its initial thread URL to be generated.
  bool IsTaskWaitingForUrl() const;

  // Returns the toolbar WebUI controller, or nullptr if unavailable.
  ContextualTasksUIBase* GetToolbarUI() const;

  // Synchronizes the toolbar WebUI's AI page status, thread title, and profile
  // indicator with `wc`.
  void UpdateToolbarStateFromWebContents(content::WebContents* wc,
                                         bool use_last_committed_url = false);

  // Updates the toolbar thread title when Search Web reports a title update or
  // page change on the active `WebContents`.
  void OnThreadTitleChanged();

  // Synchronizes `scrim_view_` mode and visibility with
  // `is_ghost_loader_visible_` and `is_error_page_visible_`.
  void UpdateScrimVisibility();

  // Consumes and returns whether `source_rfh` has a valid transient user
  // activation or a recent unconsumed browser-verified user interaction (when
  // Blink already consumed the transient activation before sending `OpenURL()`,
  // e.g. for Cmd+Click).
  bool ConsumeUserActivation(content::RenderFrameHost* source_rfh);

  // Returns whether a permission request chip or activity indicator chip is
  // currently visible in the side panel toolbar.
  bool IsPermissionChipVisible() const;

  // Returns whether `web_contents` is visible in a widget-attached, active
  // side panel and allowed to request media capture or Web Speech microphone
  // access. Returns false if unattached or `web_contents` is `nullptr`.
  bool IsMediaAccessAllowed(content::WebContents* web_contents) const;

  // The browser window interface associated with this view.
  raw_ptr<BrowserWindowInterface> browser_window_ = nullptr;

  // Accessible pane wrapping `toolbar_web_view_` (only active when the
  // rearchitecture feature is enabled).
  raw_ptr<ToolbarPaneView> toolbar_pane_ = nullptr;

  // The WebView used for the toolbar/header (only active when the
  // rearchitecture feature is enabled).
  raw_ptr<ToolbarWebView> toolbar_web_view_ = nullptr;

  // Container view for displaying infobars (such as the reload prompt after
  // modifying site data or permissions) below the toolbar.
  raw_ptr<InfoBarContainerView> infobar_container_ = nullptr;

  // Container view hosting `content_web_view_` and `scrim_view_` under
  // the side panel rearchitecture.
  raw_ptr<views::View> content_container_ = nullptr;

  // The WebView used for the main content.
  raw_ptr<views::WebView> content_web_view_ = nullptr;

  // The placeholder scrim view overlaying the content WebView.
  raw_ptr<ContextualTasksScrimView> scrim_view_ = nullptr;

  // Whether this view created and owns the toolbar / scrim `WebContents`.
  bool owns_toolbar_web_contents_ = false;
  bool owns_scrim_web_contents_ = false;

  // Whether the next DidStopLoading() corresponds to an initial or aborted
  // about:blank navigation that should not dismiss the ghost loader.
  bool ignore_next_stop_loading_for_about_blank_ = false;

  // Desired visibility states for the ghost loader and protected page error
  // scrims hosted in `scrim_view_`.
  bool is_ghost_loader_visible_ = false;
  bool is_error_page_visible_ = false;

  // Whether this view has been attached to a `views::Widget` at least once.
  // Once attached, subsequent off-widget caching (e.g. in `SidePanelEntry`
  // while another side panel is open) drops alerts instead of queuing stale
  // `pending_alert_` announcements for reopen.
  bool has_attached_to_widget_ = false;

  // Accessibility alert text queued before initial `views::Widget` attachment,
  // flushed in `AddedToWidget()`.
  std::optional<std::u16string> pending_alert_;

  // Timestamp of the last browser-verified user interaction consumed by
  // `ConsumeUserActivation()` to prevent replay.
  base::TimeTicks last_consumed_interaction_time_;

  // Subscription for synced thread title updates on the active `WebContents`.
  base::CallbackListSubscription thread_title_changed_subscription_;

  base::WeakPtrFactory<ContextualTasksWebView> weak_ptr_factory_{this};
};

}  // namespace contextual_tasks

#endif  // CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_WEB_VIEW_H_
