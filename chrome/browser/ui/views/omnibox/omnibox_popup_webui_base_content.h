// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_WEBUI_BASE_CONTENT_H_
#define CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_WEBUI_BASE_CONTENT_H_

#include <memory>
#include <string_view>
#include <utility>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_content_config.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup.mojom.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "extensions/browser/view_type_utils.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/controls/webview/unhandled_keyboard_event_handler.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view_observer.h"

class OmniboxContextMenu;
class OmniboxContextMenuController;
class OmniboxController;
class OmniboxPopupContentDelegate;
class OmniboxPopupContentSizer;
class OmniboxPopupDeactivationBlocker;
class OmniboxPopupPresenterDelegate;
class OmniboxPopupTabSelectionListener;
class OmniboxPopupUI;

namespace content {
class WebContents;
}  // namespace content

namespace ui {
class MenuModel;
}  // namespace ui

namespace views {
class FocusTraversable;
}  // namespace views

// The content WebView for the popup of a WebUI Omnibox.
class OmniboxPopupWebUIBaseContent : public views::WebView,
                                     public LocationBar::Observer,
                                     public WebUIContentsWrapper::Host {
  METADATA_HEADER(OmniboxPopupWebUIBaseContent, views::WebView)

 public:
  using ContentsWrapper = WebUIContentsWrapperT<OmniboxPopupUI>;

  OmniboxPopupWebUIBaseContent() = delete;
  // Equivalent to a null sizer and a default config. Used by tests that have
  // no presenter.
  OmniboxPopupWebUIBaseContent(OmniboxPopupContentDelegate* content_delegate,
                               LocationBar* location_bar,
                               OmniboxController* controller,
                               bool top_rounded_corners);
  OmniboxPopupWebUIBaseContent(OmniboxPopupContentDelegate* content_delegate,
                               OmniboxPopupContentSizer* sizer,
                               OmniboxPopupContentConfig config,
                               LocationBar* location_bar,
                               OmniboxController* controller,
                               bool top_rounded_corners);
  // `contents` is a loaded popup WebContents that another window's content
  // released with `ReleaseContentsWrapper()`, or null. The content adopts it
  // instead of loading a new one.
  OmniboxPopupWebUIBaseContent(OmniboxPopupContentDelegate* content_delegate,
                               OmniboxPopupContentSizer* sizer,
                               OmniboxPopupContentConfig config,
                               LocationBar* location_bar,
                               OmniboxController* controller,
                               bool top_rounded_corners,
                               std::unique_ptr<ContentsWrapper> contents);
  OmniboxPopupWebUIBaseContent(const OmniboxPopupWebUIBaseContent&) = delete;
  OmniboxPopupWebUIBaseContent& operator=(const OmniboxPopupWebUIBaseContent&) =
      delete;
  ~OmniboxPopupWebUIBaseContent() override;

  WebUIContentsWrapperT<OmniboxPopupUI>* contents_wrapper() {
    return const_cast<WebUIContentsWrapperT<OmniboxPopupUI>*>(
        std::as_const(*this).contents_wrapper());
  }
  const WebUIContentsWrapperT<OmniboxPopupUI>* contents_wrapper() const {
    return contents_wrapper_.get();
  }

  // Detaches the popup's WebContents from this window and returns it, so that
  // a content in another browser window of the same profile can adopt it.
  // Leaves this content without a WebContents; the caller destroys it.
  std::unique_ptr<ContentsWrapper> ReleaseContentsWrapper();

  // Returns whether `ReleaseContentsWrapper()` may move the WebContents to
  // another browser window now. Errs toward false: the page must be loaded,
  // and no file dialog, context menu, permission request or other work for
  // this window may be pending.
  virtual bool CanReleaseContentsWrapper();

  // views::View:
  void AddedToWidget() override;
  views::FocusTraversable* GetPaneFocusTraversable() override;

  // LocationBar::Observer:
  void OnLocationBarBoundsChanged() override;

  // WebUIContentsWrapper::Host:
  void CloseUI() override;
  void ShowUI() override;
  void OnPreHandleEscapeKey() override;
  void ShowCustomContextMenu(
      gfx::Point point,
      std::unique_ptr<ui::MenuModel> menu_model) override;
  void ResizeDueToAutoResize(content::WebContents* source,
                             const gfx::Size& new_size) override;
  bool HandleKeyboardEvent(content::WebContents* source,
                           const input::NativeWebKeyboardEvent& event) override;
  void RequestMediaAccessPermission(
      content::WebContents* web_contents,
      const content::MediaStreamRequest& request,
      content::MediaResponseCallback callback) override;
  void RunFileChooser(content::RenderFrameHost* render_frame_host,
                      scoped_refptr<content::FileSelectListener> listener,
                      const blink::mojom::FileChooserParams& params) override;

  // Notifies the page the widget was hidden and performs cleanup.
  virtual void Clear() = 0;

  // The counterpart of `ShowUI()` for a host that hides this content: marks
  // the WebContents hidden so that the compositor can evict its frame, then
  // calls `Clear()`, which detaches the WebContents once the page has cleared.
  void HideUI();

  // Returns whether the page has completed its first visually non-empty paint.
  // The popup keeps its page across shows, so this stays true once the page
  // first paints.
  bool CompletedFirstVisuallyNonEmptyPaint();

  // Returns the WebContents from within the wrapper. Don't use
  // GetWebContents() since that may be nullptr if the popup isn't visible.
  content::WebContents* GetWrappedWebContents();

  // content::WebContentsObserver:
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;

  bool top_rounded_corners() const { return top_rounded_corners_; }

  // Returns the corner radii of this WebUI content view to match the popup
  // frame.
  gfx::RoundedCornersF GetRoundedCornerRadii() const;

  virtual bool EscClosesUI() const;

  bool ShouldApplyHeightWorkarounds() const;
  bool ShouldSizeWebViewToPreferredHeight() const;

  // True when the WebUI, rather than the Views frame, is responsible for
  // painting the popup's background, rounded corners and drop shadow.
  virtual bool ShouldDrawShadowInWebUI() const;

  bool is_full_webui_omnibox() const;

  bool IsShown() { return is_shown_; }
  void set_is_shown(bool is_shown) { is_shown_ = is_shown; }

  // Advances keyboard focus out of the WebUI popup into the browser window's
  // focus chain.
  void AdvanceFocus(bool reverse);

  // Runs the action for an item picked in the WebUI context menu
  // (`kWebUIOmniboxPopupWebUIContextMenu`) through the same controller the
  // native context menu uses.
  void ExecuteContextMenuAction(
      omnibox_popup::mojom::ContextMenuActionPtr action);

  virtual std::string_view GetMetricPrefix() const = 0;

 protected:
  // Callback for cleaning up the `context_menu_` field.
  void OnMenuClosed();

  // Returns the AI Mode popup's WebContents, which the context menu acts on,
  // creating it if needed. Null if the profile isn't eligible for AI Mode.
  content::WebContents* GetAimWebContentsForContextMenu();

  virtual void OnContextMenuClosed() = 0;

  // Set up the WebUI content page and hook up the Omnibox handlers. Adopts the
  // WebContents passed to the constructor, if any, instead of loading `url`.
  void SetContentURL(std::string_view url);

  OmniboxController* controller() {
    return const_cast<OmniboxController*>(std::as_const(*this).controller());
  }
  const OmniboxController* controller() const { return controller_.get(); }

  LocationBar* location_bar() {
    return const_cast<LocationBar*>(std::as_const(*this).location_bar());
  }
  const LocationBar* location_bar() const { return location_bar_.get(); }

  // Returns the delegate associated with this popup content.
  OmniboxPopupContentDelegate* content_delegate() { return content_delegate_; }
  const OmniboxPopupContentDelegate* content_delegate() const {
    return content_delegate_;
  }

  // Returns the location bar's presenter delegate. Null when the location bar
  // is null or doesn't provide one.
  OmniboxPopupPresenterDelegate* presenter_delegate() {
    return presenter_delegate_;
  }

  // Detaches the WebContents and cleans up.
  void Detach();

 private:
  // Loads the WebUI content using the cached `content_url`. Creates a new
  // content wrapper (also destroying previous one if it exists) and initializes
  // the renderer.
  void LoadContent();

  // Points the `WebContents` released by another window's content at this
  // window, and updates its WebUI window session for this window's omnibox.
  void AdoptContents();

  // Connects the WebContents in `contents_wrapper_` to this content and to this
  // browser window.
  void BindContentsToWindow();

  // Runs `action` against `aim_web_contents` through
  // `webui_context_menu_controller_`.
  void RunContextMenuAction(content::WebContents* aim_web_contents,
                            omnibox_popup::mojom::ContextMenuActionPtr action);
  // Runs `pending_context_menu_action_` once `aim_web_contents` binds its
  // composebox handler.
  void RunPendingContextMenuAction(
      base::WeakPtr<content::WebContents> aim_web_contents);

#if BUILDFLAG(IS_MAC)
  void UpdateAutoFill();
#endif

  // The content delegate and sizer own (directly or through their container
  // view) this content view, so they outlive it. The debounce timer that binds
  // `sizer_` with Unretained is a member of this view, so it is destroyed
  // first. The location bar host removes the content in its destructor.
  raw_ptr<OmniboxPopupContentDelegate> content_delegate_ = nullptr;
  raw_ptr<OmniboxPopupContentSizer> sizer_ = nullptr;
  const OmniboxPopupContentConfig config_;
  raw_ptr<LocationBar> location_bar_ = nullptr;
  // `location_bar_->GetPresenterDelegate()`, read once at construction. The
  // location bar owns the popup view, which owns the presenter, which owns
  // this content, so the delegate outlives this view.
  raw_ptr<OmniboxPopupPresenterDelegate> presenter_delegate_ = nullptr;
  // The controller for the Omnibox.
  raw_ptr<OmniboxController> controller_ = nullptr;

  // Whether or not the top of the view has rounded corners.
  bool top_rounded_corners_ = true;

  std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents_wrapper_;
  std::unique_ptr<OmniboxContextMenu> context_menu_;
  // Runs the actions picked in the WebUI context menu. Kept alive after the
  // action so that asynchronous flows, e.g. the file picker, can complete.
  std::unique_ptr<OmniboxContextMenuController> webui_context_menu_controller_;
  // WebUI context menu action waiting for an on-demand AI Mode popup to finish
  // loading and bind its composebox handler.
  omnibox_popup::mojom::ContextMenuActionPtr pending_context_menu_action_;
  base::CallbackListSubscription composebox_handler_ready_subscription_;

  std::unique_ptr<OmniboxPopupTabSelectionListener> tab_selection_listener_;

  // The URL used to load the WebUI. Cached here so the content can be reloaded
  // if the renderer crashes.
  GURL content_url_;

  // Tracks the visible state of the WebUI. This is distinct from the
  // View's visibility (GetVisible()) to handle lifecycle timing differences.
  bool is_shown_ = false;

  // A handler to handle unhandled keyboard messages coming back from the
  // renderer process.
  views::UnhandledKeyboardEventHandler unhandled_keyboard_event_handler_;

  // Debounces the resize events to avoid flickering.
  base::OneShotTimer debounce_resize_timer_;

  // True if a bounds synchronization task is already posted and pending.
  // Used to avoid overwriting a user resize task with the lower priority task
  // of updating popup bounds to match location bar bounds change.
  bool has_pending_synchronize_ = false;

  // The last known width of the location bar. Used to detect width changes,
  // and if there are width changes, it implies the browser window has resized.
  int last_location_bar_width_ = 0;

  // If the browser window is currently being resized. If so, ignore bouncer for
  // delay.
  bool is_window_resizing_ = false;

  friend class OmniboxAimPopupBrowserTest;

  void OnFileChooserClosed();

  std::unique_ptr<OmniboxPopupDeactivationBlocker>
      file_chooser_deactivation_blocker_;

  // Whether a file dialog opened by the page is open. Unlike
  // `file_chooser_deactivation_blocker_`, set even when
  // `omnibox::kOmniboxKeepOpenOnFileSelection` is disabled.
  bool file_chooser_open_ = false;

  // Non-null only while `AdvanceFocus()` delegates to `FocusManager`, so other
  // callers (e.g. `ToolbarView` pane focus, AI Mode `TakeFocus()`) use default
  // traversal.
  raw_ptr<views::FocusTraversable> exit_focus_traversable_ = nullptr;

  base::WeakPtrFactory<OmniboxPopupWebUIBaseContent> weak_factory_{this};
};

BEGIN_VIEW_BUILDER(/* no export */,
                   OmniboxPopupWebUIBaseContent,
                   views::WebView)
END_VIEW_BUILDER

DEFINE_VIEW_BUILDER(/* no export */, OmniboxPopupWebUIBaseContent)

#endif  // CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_WEBUI_BASE_CONTENT_H_
