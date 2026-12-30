// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_TASKS_SIDE_PANEL_NAVIGATION_OBSERVER_H_
#define CHROME_BROWSER_CONTEXTUAL_TASKS_SIDE_PANEL_NAVIGATION_OBSERVER_H_

#include "base/memory/raw_ref.h"
#include "content/public/browser/web_contents_observer.h"

class BrowserWindowInterface;
class GURL;

namespace content {
class NavigationHandle;
class WebContents;
}  // namespace content

namespace contextual_tasks {

class ContextualTasksUIBase;

// Shared `WebContentsObserver` for Contextual Tasks side panel hosts (desktop
// and Android). Keeps the toolbar state and ghost loader visibility in sync
// across navigations, redirects, paints, and load completions.
class SidePanelNavigationObserver : public content::WebContentsObserver {
 public:
  class Delegate {
   public:
    virtual ~Delegate();

    virtual BrowserWindowInterface* GetBrowserWindow() = 0;
    virtual ContextualTasksUIBase* GetToolbarUI() = 0;
    virtual void SetGhostLoaderVisible(bool visible) = 0;

    // Called after a non-error primary main-frame navigation commits and
    // updates the toolbar state.
    virtual void OnCommittedNavigation(
        content::NavigationHandle* navigation_handle);

    // Called when the observed `WebContents` is destroyed.
    virtual void OnObservedWebContentsDestroyed();
  };

  // `delegate` must be non-null and outlive this observer.
  explicit SidePanelNavigationObserver(Delegate* delegate);
  SidePanelNavigationObserver(const SidePanelNavigationObserver&) = delete;
  SidePanelNavigationObserver& operator=(const SidePanelNavigationObserver&) =
      delete;
  ~SidePanelNavigationObserver() override;

  // Starts observing `web_contents` (or stops observing when null) and resets
  // per-navigation state.
  void SetWebContents(content::WebContents* web_contents);

  // content::WebContentsObserver:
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
  void UpdateGhostLoaderForPendingNavigation(const GURL& url);

  const raw_ref<Delegate> delegate_;
  bool ignore_next_stop_loading_for_about_blank_ = false;
};

}  // namespace contextual_tasks

#endif  // CHROME_BROWSER_CONTEXTUAL_TASKS_SIDE_PANEL_NAVIGATION_OBSERVER_H_
