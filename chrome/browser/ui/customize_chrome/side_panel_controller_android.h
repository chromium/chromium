// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_CUSTOMIZE_CHROME_SIDE_PANEL_CONTROLLER_ANDROID_H_
#define CHROME_BROWSER_UI_CUSTOMIZE_CHROME_SIDE_PANEL_CONTROLLER_ANDROID_H_

#include <memory>

#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/process/kill.h"
#include "chrome/browser/ui/customize_chrome/side_panel_controller_base.h"
#include "chrome/browser/ui/side_panel/side_panel_native_view.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents_observer.h"

class SidePanelEntry;
enum class SidePanelEntryHideReason;

namespace content {
class NavigationHandle;
class WebContents;
}  // namespace content

namespace thin_webview::android {
class TabThinWebViewHost;
}

namespace customize_chrome {

// Android implementation of the Customize Chrome side panel controller.
// Closing the panel, or replacing it with another entry, destroys its
// WebContents. If the panel's renderer exits or its initial load fails while
// the panel is visible, the panel closes like a sad tab; if that happens while
// it is hidden, a fresh WebContents replaces the dead one in the same view once
// the panel is visible again, like tabs reload.
class SidePanelControllerAndroid : public SidePanelControllerBase {
 public:
  explicit SidePanelControllerAndroid(tabs::TabInterface& tab);
  SidePanelControllerAndroid(const SidePanelControllerAndroid&) = delete;
  SidePanelControllerAndroid& operator=(const SidePanelControllerAndroid&) =
      delete;
  ~SidePanelControllerAndroid() override;

  content::WebContents* GetWebContentsForTesting() const {
    return web_contents_.get();
  }
  thin_webview::android::TabThinWebViewHost* GetWebContentsHostForTesting()
      const {
    return web_contents_host_.get();
  }

 private:
  // Observes the panel's WebContents (the base class observes the host tab).
  class PanelWebContentsObserver : public content::WebContentsObserver {
   public:
    // `controller` must be non-null and outlive this observer.
    explicit PanelWebContentsObserver(SidePanelControllerAndroid* controller);
    ~PanelWebContentsObserver() override;

    using content::WebContentsObserver::Observe;

    // content::WebContentsObserver:
    void PrimaryMainFrameRenderProcessGone(
        base::TerminationStatus status) override;
    void DidFinishNavigation(
        content::NavigationHandle* navigation_handle) override;

   private:
    const raw_ref<SidePanelControllerAndroid> controller_;
  };

  // SidePanelControllerBase:
  SidePanelNativeView CreateCustomizeChromeView(
      SidePanelEntryScope& scope) override;

  // SidePanelEntryObserver:
  void OnEntryShown(SidePanelEntry* entry) override;
  void OnEntryWillHide(SidePanelEntry* entry,
                       SidePanelEntryHideReason reason) override;
  void OnEntryHidden(SidePanelEntry* entry,
                     SidePanelEntryHideReason reason) override;

  // content::WebContentsObserver (host tab's WebContents):
  void OnVisibilityChanged(content::Visibility visibility) override;

  // Closes the side panel when the WebUI asks for it, e.g. from the close
  // button that it draws in its header.
  void OnCloseRequestedByWebUI();

  // Creates `web_contents_` and starts loading it, without attaching it.
  void CreatePanelWebContents();
  // Stops observing `web_contents_`, drops its callbacks and any posted close,
  // and deletes it on a later task. Does not touch the view.
  void ReleasePanelWebContents();
  // Returns whether the panel is shown for this active, visible tab but its
  // renderer exited or its initial load failed.
  bool IsDeadPanelVisible() const;
  // Posted from observer callbacks so that the close, which destroys the view,
  // runs after they unwind.
  void PostClosePanelIfDead();
  // Closes a dead, visible panel without animations or the explicit-close pref.
  void ClosePanelIfDead();
  // Called when the panel may have just become visible. Swaps a fresh
  // WebContents into the existing view if the panel is dead.
  void RecreatePanelIfDead();

  // True only while `ClosePanelIfDead()` closes the panel, so
  // `OnEntryWillHide()` skips recording `kNtpCustomizeChromeExplicitlyClosed`.
  bool closing_for_renderer_exit_ = false;

  std::unique_ptr<content::WebContents> web_contents_;
  // `web_contents_host_` and `panel_observer_` hold raw pointers to
  // `web_contents_`, so they must be declared after it to be destroyed first.
  std::unique_ptr<thin_webview::android::TabThinWebViewHost> web_contents_host_;
  PanelWebContentsObserver panel_observer_{this};
  // For the posted `ClosePanelIfDead()` and the callbacks of `web_contents_`,
  // which is deleted asynchronously and so may outlive `this`. Invalidated only
  // when `web_contents_` is released, so the close button works across hides.
  base::WeakPtrFactory<SidePanelControllerAndroid> weak_factory_{this};
};

}  // namespace customize_chrome

#endif  // CHROME_BROWSER_UI_CUSTOMIZE_CHROME_SIDE_PANEL_CONTROLLER_ANDROID_H_
