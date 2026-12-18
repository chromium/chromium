// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_HUNG_RENDERER_HUNG_RENDERER_DIALOG_ANDROID_H_
#define CHROME_BROWSER_UI_ANDROID_HUNG_RENDERER_HUNG_RENDERER_DIALOG_ANDROID_H_

#include <memory>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ui/android/hung_renderer/hung_renderer_dialog_bridge.h"
#include "chrome/browser/ui/android/hung_renderer/hung_renderer_tab_tracker.h"
#include "content/public/browser/render_process_host_observer.h"
#include "content/public/browser/render_widget_host_observer.h"
#include "content/public/browser/web_contents_user_data.h"

namespace content {
struct ChildProcessTerminationInfo;
class RenderProcessHost;
class RenderWidgetHost;
class WebContents;
}  // namespace content

// Manages the "Page Unresponsive" tab-modal dialog on Desktop Android.
class HungRendererDialogAndroid
    : public content::WebContentsUserData<HungRendererDialogAndroid>,
      public content::RenderProcessHostObserver,
      public content::RenderWidgetHostObserver,
      public HungRendererDialogBridge::Delegate {
 public:
  // Shows the hung renderer dialog for `contents` on Desktop Android when the
  // feature is enabled. No-ops if `contents` or `render_widget_host` is null.
  // Retains `render_widget_host` while observed until dismissal or destruction.
  static void Show(content::WebContents* contents,
                   content::RenderWidgetHost* render_widget_host,
                   base::RepeatingClosure hang_monitor_restarter);

  // Dismisses the active dialog for `contents` if it matches
  // `render_widget_host`. Both pointers may be null.
  static void Hide(content::WebContents* contents,
                   const content::RenderWidgetHost* render_widget_host);

  // Returns whether a dialog is showing for `contents` (may be null).
  static bool IsShowingForWebContentsForTesting(
      const content::WebContents* contents);

  HungRendererDialogAndroid(const HungRendererDialogAndroid&) = delete;
  HungRendererDialogAndroid& operator=(const HungRendererDialogAndroid&) =
      delete;
  ~HungRendererDialogAndroid() override;

  // HungRendererDialogBridge::Delegate:
  void OnWait() override;
  void OnExitPages() override;
  void OnUserDismissed() override;
  void OnSystemDismissed() override;

  // Replaces the presentation bridge before a dialog is shown. `bridge` must
  // be non-null.
  void SetBridgeForTesting(std::unique_ptr<HungRendererDialogBridge> bridge);

 private:
  friend class content::WebContentsUserData<HungRendererDialogAndroid>;

  explicit HungRendererDialogAndroid(content::WebContents* web_contents);

  void OnRendererUnresponsive(content::RenderWidgetHost* render_widget_host,
                              base::RepeatingClosure hang_monitor_restarter);
  void CloseDialogWithNoAction();
  void RestartHangTimer(bool dismiss_dialog);
  void ResetState();

  // content::RenderProcessHostObserver:
  void RenderProcessExited(
      content::RenderProcessHost* host,
      const content::ChildProcessTerminationInfo& info) override;
  void RenderProcessHostDestroyed(content::RenderProcessHost* host) override;

  // content::RenderWidgetHostObserver:
  void RenderWidgetHostDestroyed(
      content::RenderWidgetHost* widget_host) override;

  bool is_showing_ = false;
  raw_ptr<content::RenderWidgetHost> render_widget_host_ = nullptr;
  base::RepeatingClosure hang_monitor_restarter_;
  HungRendererTabTracker tab_tracker_;
  std::unique_ptr<HungRendererDialogBridge> bridge_;
  base::ScopedObservation<content::RenderProcessHost,
                          content::RenderProcessHostObserver>
      process_observation_{this};
  base::ScopedObservation<content::RenderWidgetHost,
                          content::RenderWidgetHostObserver>
      widget_observation_{this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

#endif  // CHROME_BROWSER_UI_ANDROID_HUNG_RENDERER_HUNG_RENDERER_DIALOG_ANDROID_H_
