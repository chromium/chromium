// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_CONTROLS_WEBVIEW_WEBVIEW_H_
#define UI_VIEWS_CONTROLS_WEBVIEW_WEBVIEW_H_

#include <stdint.h>

#include <memory>
#include <string>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/accessibility/platform/ax_mode_observer.h"
#include "ui/accessibility/platform/ax_platform.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/accessibility/tree/widget_ax_manager_observer.h"
#include "ui/views/controls/native/native_view_host.h"
#include "ui/views/controls/webview/web_contents_delegate_views.h"
#include "ui/views/controls/webview/webview_export.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"
#include "ui/views/view_tracker.h"
#include "ui/views/view_utils.h"

class GURL;

namespace content {
class BrowserContext;
class WebContents;
}  // namespace content

namespace ui {
class ColorProviderSource;
}  // namespace ui

namespace views {

class WidgetAXManager;

// Provides a view of a WebContents instance.  WebView can be used standalone,
// creating and displaying an internally-owned WebContents; or within a full
// browser where the browser swaps its own WebContents instances in/out (e.g.,
// for browser tabs).
//
// WebView creates and owns a single child view, a NativeViewHost, which will
// hold and display the native view provided by a WebContents.
//
// EmbedFullscreenWidgetMode: When enabled, WebView will observe for WebContents
// fullscreen changes and automatically swap the normal native view with the
// fullscreen native view (if different).  In addition, if the WebContents is
// being screen-captured, the view will be centered within WebView, sized to
// the aspect ratio of the capture video resolution, and scaling will be avoided
// whenever possible.
class WEBVIEW_EXPORT WebView : public View,
                               public WebContentsDelegateViews<WebView>,
                               public content::WebContentsObserver,
                               public ui::AXModeObserver,
                               public WidgetAXManagerObserver {
  METADATA_HEADER(WebView, View)

 public:
  // Whether the navigation should be allowed to be automatically upgraded to
  // HTTPS. Only applies to initial loads.
  enum class HttpsUpgradePolicy {
    // Allows the navigation to be upgraded to HTTPS when possible.
    kAllowUpgrade,
    // Exempts the navigation from being upgraded to HTTPS (e.g. when loading
    // a captive portal login page).
    kNoUpgrade,
  };

  using ReturnCrashOverlayToOwnerCallback =
      base::OnceCallback<void(std::unique_ptr<View>)>;
  using WebContentsAttachedCallback = base::RepeatingCallback<void(WebView*)>;
  using WebContentsDetachedCallback = base::RepeatingCallback<void(WebView*)>;
  using WebContentsFocusedCallback = base::RepeatingCallback<void(WebView*)>;

  explicit WebView(content::BrowserContext* browser_context = nullptr);

  WebView(const WebView&) = delete;
  WebView& operator=(const WebView&) = delete;

  ~WebView() override;

  static bool IsWebViewContents(const content::WebContents* web_contents);

  // This creates a WebContents if |browser_context_| has been set and there is
  // not yet a WebContents associated with this WebView, otherwise it will
  // return the existing web contents. `url` is used to create a `SiteInstance`
  // for the `WebContents`. If `url` is empty, a default `SiteInstance` will be
  // used.
  content::WebContents* GetWebContents(
      const GURL& url = GURL(),
      base::Location creator_location = base::Location::Current());

  // WebView does not assume ownership of WebContents set via this method, only
  // those it implicitly creates via GetWebContents() above.
  virtual void SetWebContents(content::WebContents* web_contents);

  // Similar to `SetWebContents()` but this method takes the ownership of the
  // `web_contents`.
  void SetOwnedWebContents(std::unique_ptr<content::WebContents> web_contents);

  content::BrowserContext* GetBrowserContext();
  void SetBrowserContext(content::BrowserContext* browser_context);

  // Loads the initial URL to display in the attached WebContents. Creates the
  // WebContents if none is attached yet. Note that this is intended as a
  // convenience for loading the initial URL, and so URLs are navigated with
  // PAGE_TRANSITION_AUTO_TOPLEVEL, so this is not intended as a general purpose
  // navigation method - use WebContents' API directly.
  void LoadInitialURL(
      const GURL& url,
      HttpsUpgradePolicy https_upgrade_policy =
          HttpsUpgradePolicy::kAllowUpgrade,
      base::Location invoke_location = base::Location::Current());

  // Controls how the attached WebContents is resized.
  // false = WebContents' views' bounds are updated continuously as the
  //         WebView's bounds change (default).
  // true  = WebContents' views' position is updated continuously but its size
  //         is not (which may result in some clipping or under-painting) until
  //         a continuous size operation completes. This allows for smoother
  //         resizing performance during interactive resizes and animations.
  void SetFastResize(bool fast_resize);
  bool GetFastResize() const;

  // If enabled, this will make the WebView's preferred size dependent on the
  // WebContents' size.
  void EnableSizingFromWebContents(const gfx::Size& min_size,
                                   const gfx::Size& max_size);
  const gfx::Size& AutoResizeMinSize() const;
  const gfx::Size& AutoResizeMaxSize() const;

  // A scoped object that disconnects the webview from the accessibility tree.
  // When destroyed, it restores the previous accessibility state.
  class WEBVIEW_EXPORT ScopedAxDisconnectLock {
   public:
    ScopedAxDisconnectLock(const ScopedAxDisconnectLock&) = delete;
    ScopedAxDisconnectLock& operator=(const ScopedAxDisconnectLock&) = delete;
    ~ScopedAxDisconnectLock();

   private:
    friend class WebView;
    explicit ScopedAxDisconnectLock(base::WeakPtr<WebView> web_view);

    base::WeakPtr<WebView> web_view_;
  };

  // Temporarily prevents the webview from generating its own AX tree or being
  // exposed to screen readers, in favor of another WebContents, e.g. in the
  // Immersive Reading Mode view.  Returns a scoped object that will restore the
  // previous state when destroyed.
  [[nodiscard]] std::unique_ptr<ScopedAxDisconnectLock>
  DisconnectWebContentsAccessibility();

  // Takes ownership of `crashed_overlay_view` and shows it when the web
  // contents is in a crashed state. If the web_contents is cleared, the view
  // is returned to the caller via `return_to_owner`. By default, ownership is
  // not returned in any the view is destroyed. Returns the raw pointer for
  // callers that may want to hold a pointer to the view.
  template <typename T>
  T* TakeCrashedOverlayView(
      std::unique_ptr<T> crashed_overlay_view,
      ReturnCrashOverlayToOwnerCallback return_to_owner = base::DoNothing()) {
    T* view_ptr = crashed_overlay_view.get();
    TakeCrashedOverlayViewImpl(std::move(crashed_overlay_view),
                               std::move(return_to_owner));
    return view_ptr;
  }

  std::nullptr_t TakeCrashedOverlayView(std::nullptr_t);

  // Detaches and returns the current crash overlay view. null if unavailable.
  // Because this is directly detaching the crash overlay view, ownership will
  // NOT be returned to the caller of TakeCrashedOverlayView.
  template <typename T = View>
  std::unique_ptr<T> DetachCrashedOverlayView() {
    std::unique_ptr<View> old_view = DetachCrashedOverlayViewImpl();
    if (old_view) {
      std::unique_ptr<T> typed_old_view =
          views::AsViewClass<T>(std::move(old_view));
      CHECK(typed_old_view);
      return typed_old_view;
    }
    return nullptr;
  }

  // Adds a callback for when a WebContents is attached to this WebView.
  base::CallbackListSubscription AddWebContentsAttachedCallback(
      WebContentsAttachedCallback callback);

  // Adds a callback for when a WebContents is detached from this WebView.
  base::CallbackListSubscription AddWebContentsDetachedCallback(
      WebContentsDetachedCallback callback);

  // Adds a callback for when the attached WebContents is focused.
  base::CallbackListSubscription AddWebContentsFocusedCallback(
      WebContentsFocusedCallback callback);

  // Sets whether this is the primary web contents for the window.
  void set_is_primary_web_contents_for_window(bool is_primary) {
    is_primary_web_contents_for_window_ = is_primary;
  }

  // When used to host UI, we need to explicitly allow accelerators to be
  // processed. Default is false.
  //
  // TODO(https://crbug.com/576327952): This should be migrated to/merged with
  // `SetAcceleratorHandling()`.
  void set_allow_accelerators_deprecated(bool allow_accelerators) {
    allow_accelerators_deprecated_ = allow_accelerators;
  }

  // When `lock = true` changes in web contents will not reset the override.
  // Default is false.
  void set_lock_child_ax_tree_id_override(bool lock) {
    lock_child_ax_tree_id_override_ = lock;
  }

  // Overridden from content::WebContentsDelegate:
  void ResizeDueToAutoResize(content::WebContents* source,
                             const gfx::Size& new_size) override;

  NativeViewHost* holder() { return holder_; }
  using WebContentsCreator =
      base::RepeatingCallback<std::unique_ptr<content::WebContents>(
          content::BrowserContext*)>;

  // An instance of this class registers a WebContentsCreator on construction
  // and deregisters the WebContentsCreator on destruction.
  class WEBVIEW_EXPORT ScopedWebContentsCreatorForTesting {
   public:
    explicit ScopedWebContentsCreatorForTesting(WebContentsCreator creator);

    ScopedWebContentsCreatorForTesting(
        const ScopedWebContentsCreatorForTesting&) = delete;
    ScopedWebContentsCreatorForTesting& operator=(
        const ScopedWebContentsCreatorForTesting&) = delete;

    ~ScopedWebContentsCreatorForTesting();
  };

  // View:
  FocusBehavior GetFocusBehavior() const override;

 protected:
  // Called when letterboxing (scaling the native view to preserve aspect
  // ratio) is enabled or disabled.
  virtual void OnLetterboxingChanged() {}
  bool is_letterboxing() const { return is_letterboxing_; }

  // Returns the ColorProviderSource to bind to the hosted WebContents.
  // Defaults to the hosting Widget.
  virtual ui::ColorProviderSource* GetColorProviderSourceForWebContents();

  // View:
  void OnBoundsChanged(const gfx::Rect& previous_bounds) override;
  void ViewHierarchyChanged(
      const ViewHierarchyChangedDetails& details) override;
  bool SkipDefaultKeyEventProcessing(const ui::KeyEvent& event) override;
  bool OnMousePressed(const ui::MouseEvent& event) override;
  void OnFocus() override;
  void AboutToRequestFocusFromTabTraversal(bool reverse) override;
  gfx::NativeViewAccessible GetNativeViewAccessible() override;
  void AddedToWidget() override;
  void RemovedFromWidget() override;

  // Overridden from content::WebContentsObserver:
  void RenderFrameCreated(content::RenderFrameHost* render_frame_host) override;
  void RenderFrameDeleted(content::RenderFrameHost* render_frame_host) override;
  void RenderFrameHostChanged(content::RenderFrameHost* old_host,
                              content::RenderFrameHost* new_host) override;
  void PrimaryPageWillBeDeactivated(content::Page& page) override;
  void PrimaryPageChanged(content::Page& page) override;
  void DidToggleFullscreenModeForTab(bool entered_fullscreen,
                                     bool will_cause_resize) override;
  void OnWebContentsFocused(
      content::RenderWidgetHost* render_widget_host) override;
  void AXTreeIDForMainFrameHasChanged() override;
  void WebContentsDestroyed() override;

  // Override from ui::AXModeObserver
  void OnAXModeAdded(ui::AXMode mode) override;

  // WidgetAXManagerObserver:
  void OnWidgetAXManagerEnabled() override;
  void OnWidgetAXManagerDisabled() override;

  bool IsWebContentsAlive() const;

 private:
  friend class WebViewUnitTest;

  void TakeCrashedOverlayViewImpl(
      std::unique_ptr<View> crashed_overlay_view,
      ReturnCrashOverlayToOwnerCallback return_to_owner);
  std::unique_ptr<View> DetachCrashedOverlayViewImpl();

  bool IsObservingAXModeForTesting();
  bool IsObservingWidgetAXManagerForTesting();

  void AttachWebContentsNativeView();
  void DetachWebContentsNativeView();
  void UpdateCrashedOverlayView();
  void SetNativeViewHostAccessibleParent(View* parent);
  void NotifyAccessibilityWebContentsChanged();
  void UpdateAccessibilityDisconnectState(bool disconnect);
  void UpdateWidgetAXManagerObservation();

  // Called when the main frame in the renderer becomes present.
  void SetUpNewMainFrame(content::RenderFrameHost* frame_host);
  // Called when the main frame in the renderer is no longer present.
  void LostMainFrame();

  // Registers for ResizeDueToAutoResize() notifications from `frame_host`'s
  // RenderWidgetHostView whenever it is created or changes, if
  // EnableSizingFromWebContents() has been called. This should only be called
  // for main frames; other frames can not have auto resize set.
  void MaybeEnableAutoResize(content::RenderFrameHost* frame_host);
  void EnsureHostNodeReplacementRegistration();
  void ClearHostNodeReplacementRegistration();

  // Create a regular or test web contents (based on whether we're running
  // in a unit test or not).
  std::unique_ptr<content::WebContents> CreateWebContents(
      content::BrowserContext* browser_context,
      const GURL& url,
      base::Location creator_location);

  // Number of active ScopedAxDisconnectLocks. This must be declared before
  // |holder_| as |holder_|'s initialization calls |GetFocusBehavior()|, which
  // reads this value.
  int ax_disconnect_count_ = 0;

  const raw_ptr<NativeViewHost> holder_ =
      AddChildView(std::make_unique<NativeViewHost>());
  base::ScopedObservation<ui::AXPlatform, ui::AXModeObserver>
      ax_mode_observation_{this};
  base::ScopedObservation<WidgetAXManager, WidgetAXManagerObserver>
      widget_ax_manager_observation_{this};
  // Non-NULL if |web_contents()| was created and is owned by this WebView.
  std::unique_ptr<content::WebContents> wc_owner_;
  // Returns ownership of a crashed overlay view.
  ReturnCrashOverlayToOwnerCallback return_crashed_overlay_to_owner_;
  // Set to true when |holder_| is letterboxed (scaled to be smaller than this
  // view, to preserve its aspect ratio).
  bool is_letterboxing_ = false;
  raw_ptr<content::BrowserContext> browser_context_;
  bool allow_accelerators_deprecated_ = false;
  ViewTracker crashed_overlay_view_;
  bool is_primary_web_contents_for_window_ = false;

  bool lock_child_ax_tree_id_override_ = false;
  std::string host_node_replacement_id_;

  // Minimum and maximum sizes to determine WebView bounds for auto-resizing.
  // Empty if auto resize is not enabled.
  gfx::Size min_size_;
  gfx::Size max_size_;

  // List of subscriptions listening for new WebContents being attached to this
  // WebView.
  base::RepeatingCallbackList<void(WebView*)> web_contents_attached_callbacks_;

  // List of subscriptions listening for the WebContents being detached from
  // this WebView.
  base::RepeatingCallbackList<void(WebView*)> web_contents_detached_callbacks_;

  // List of subscriptions listening for attached WebContents being focused.
  base::RepeatingCallbackList<void(WebView*)> web_contents_focused_callbacks_;

  base::WeakPtrFactory<WebView> weak_ptr_factory_{this};
};

BEGIN_VIEW_BUILDER(WEBVIEW_EXPORT, WebView, View)
VIEW_BUILDER_PROPERTY(content::BrowserContext*, BrowserContext)
VIEW_BUILDER_PROPERTY(content::WebContents*, WebContents)
VIEW_BUILDER_PROPERTY(bool, FastResize)
VIEW_BUILDER_METHOD(EnableSizingFromWebContents,
                    const gfx::Size&,
                    const gfx::Size&)
VIEW_BUILDER_METHOD(set_is_primary_web_contents_for_window, bool)
VIEW_BUILDER_METHOD(SetAcceleratorHandling, WebContentsAcceleratorHandling)
END_VIEW_BUILDER

}  // namespace views

DEFINE_VIEW_BUILDER(WEBVIEW_EXPORT, WebView)

#endif  // UI_VIEWS_CONTROLS_WEBVIEW_WEBVIEW_H_
