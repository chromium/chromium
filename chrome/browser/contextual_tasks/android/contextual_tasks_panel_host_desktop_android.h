// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_TASKS_ANDROID_CONTEXTUAL_TASKS_PANEL_HOST_DESKTOP_ANDROID_H_
#define CHROME_BROWSER_CONTEXTUAL_TASKS_ANDROID_CONTEXTUAL_TASKS_PANEL_HOST_DESKTOP_ANDROID_H_

#include <memory>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/scoped_observation.h"
#include "chrome/browser/context_sharing/tab_bottom_sheet/android/co_browse_views_bridge.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_host.h"
#include "chrome/browser/contextual_tasks/jni_headers/ContextualTasksSidePanelComponentProvider_shared_jni.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_observer.h"
#include "chrome/browser/ui/side_panel/side_panel_native_view.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom-forward.h"
#include "third_party/jni_zero/jni_zero.h"

class BrowserWindowInterface;
class GURL;
class SidePanelEntry;
class SidePanelEntryScope;
class SidePanelUI;

namespace blink::mojom {
class FileChooserParams;
}  // namespace blink::mojom

namespace content {
class FileSelectListener;
class NavigationHandle;
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace url {
class Origin;
}

namespace contextual_tasks {

class ContextualTasksToast;
class ContextualTasksUIBase;

// Host class for the Contextual Tasks side panel on Android Desktop.
// This class manages the lifecycle of the side panel entry, creates the
// CoBrowse view, and handles communication between the side panel and the
// browser window.
class ContextualTasksPanelHostDesktopAndroid
    : public ContextualTasksPanelHost,
      public SidePanelEntryObserver,
      public content::WebContentsDelegate,
      public content::WebContentsObserver {
 public:
  explicit ContextualTasksPanelHostDesktopAndroid(
      BrowserWindowInterface* browser_window);

  ~ContextualTasksPanelHostDesktopAndroid() override;

  // ContextualTasksPanelHost implementation:
  void AddObserver(ContextualTasksPanelHost::Observer* observer) override;
  void RemoveObserver(ContextualTasksPanelHost::Observer* observer) override;
  void Show(AnimationStyle animation) override;
  void Close(AnimationStyle animation) override;
  bool IsPanelInitialized() override;
  bool IsPanelOpenForContextualTask() const override;
  bool IsPanelSuppressed() const override;
  void SetPanelSuppressedForTesting(bool suppressed) override;
  content::WebContents* GetWebContents() override;
  content::WebContents* GetToolbarWebContents() override;
  void SetWebContents(content::WebContents* web_contents) override;
  void SetErrorPageVisible(bool visible) override;
  bool IsErrorPageVisible() const override;

  // Toggles the visibility of the ghost loader overlay scrim.
  void SetGhostLoaderVisible(bool visible);
  bool IsGhostLoaderVisible() const;

  // SidePanelEntryObserver implementation:
  void OnEntryHidden(SidePanelEntry* entry,
                     SidePanelEntryHideReason reason) override;
  void OnEntryShown(SidePanelEntry* entry) override;

  // content::WebContentsDelegate implementation:
  void RequestMediaAccessPermission(
      content::WebContents* web_contents,
      const content::MediaStreamRequest& request,
      content::MediaResponseCallback callback) override;
  bool CheckMediaAccessPermission(content::RenderFrameHost* render_frame_host,
                                  const url::Origin& security_origin,
                                  blink::mojom::MediaStreamType type) override;
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override;
  bool HandleKeyboardEvent(content::WebContents* source,
                           const input::NativeWebKeyboardEvent& event) override;
  void RunFileChooser(content::RenderFrameHost* render_frame_host,
                      scoped_refptr<content::FileSelectListener> listener,
                      const blink::mojom::FileChooserParams& params) override;

  // content::WebContentsObserver implementation:
  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidRedirectNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidFirstVisuallyNonEmptyPaint() override;
  void DidStopLoading() override;
  void WebContentsDestroyed() override;

 private:
  class ToolbarWebContentsObserver;

  void MaybeRegisterEntry();
  SidePanelUI* GetSidePanelUI() const;
  SidePanelNativeView CreateView(SidePanelEntryScope& scope);

  // Ensures that the CoBrowseViewsBridge is created lazily.
  //
  // It will attempt to get the active tab from the browser window to initialize
  // the bridge. Returns true if the bridge exists.
  bool MaybeCreateBridge();

  // Lazily creates the persistent toolbar WebContents when
  // `kContextualTasksSidePanelRearchitecture` is enabled.
  void EnsureToolbarWebContentsCreated();

  bool IsTaskWaitingForUrl() const;
  ContextualTasksUIBase* GetToolbarUI();
  void UpdatePendingNavigationState(const GURL& url);
  void UpdateToolbarStateFromWebContents(content::WebContents* wc,
                                         bool use_last_committed_url = false);
  void OnThreadTitleChanged();
  void UpdateScrimVisibility();

  void NotifySurfaceStateChanged(
      ContextualTasksPanelHost::SurfaceState state,
      ContextualTasksPanelHost::StateChangeReason reason);

  // Returns whether `web_contents` is visible in an open, active side panel
  // and allowed to request media capture or Web Speech microphone access.
  // Returns false if `web_contents` is `nullptr`.
  bool IsMediaAccessAllowed(content::WebContents* web_contents) const;

  const raw_ptr<BrowserWindowInterface> browser_window_;
  base::ObserverList<ContextualTasksPanelHost::Observer> observers_;

  // We use ScopedObservation to safely detach as an observer when the host
  // is torn down.
  base::ScopedObservation<SidePanelEntry, SidePanelEntryObserver>
      side_panel_entry_observation_{this};

  raw_ptr<content::WebContents> web_contents_ = nullptr;
  std::unique_ptr<content::WebContents> toolbar_web_contents_;
  std::unique_ptr<ToolbarWebContentsObserver> toolbar_web_contents_observer_;
  base::WeakPtr<tabs::TabInterface> tab_ref_;
  jni_zero::ScopedJavaGlobalRef<JContextualTasksSidePanelComponentProvider>
      component_provider_;
  std::unique_ptr<context_sharing::CoBrowseViewsBridge> co_browse_views_bridge_;
  base::CallbackListSubscription thread_title_changed_subscription_;

  bool suppressed_for_testing_ = false;
  bool is_open_ = false;
  bool ignore_next_stop_loading_for_about_blank_ = false;
  bool is_ghost_loader_visible_ = false;
  bool is_error_page_visible_ = false;
  std::unique_ptr<ContextualTasksToast> resize_toast_;

  base::WeakPtrFactory<ContextualTasksPanelHostDesktopAndroid> weak_factory_{
      this};
};

}  // namespace contextual_tasks

#endif  // CHROME_BROWSER_CONTEXTUAL_TASKS_ANDROID_CONTEXTUAL_TASKS_PANEL_HOST_DESKTOP_ANDROID_H_
