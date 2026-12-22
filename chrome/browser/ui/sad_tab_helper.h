// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SAD_TAB_HELPER_H_
#define CHROME_BROWSER_UI_SAD_TAB_HELPER_H_

#include <memory>

#include "base/memory/weak_ptr.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class SadTab;

namespace content {
struct GlobalRenderFrameHostId;
}

namespace tabs {
class TabInterface;
}

// Per-tab class to manage sad tab views. The sad tab view appears when the main
// frame of a WebContents has crashed. The behaviour depends on whether
// content::ShouldSkipEarlyCommitPendingForCrashedFrame is true or not.
//
// TODO(crbug.com/40052076): The early commit path is being removed, tidy
// these docs when that happens.
//
// If we are doing the early commit then the sad tab is removed when
// WebContentsObserver::RenderViewReady is signalled and does not come back
// unless the new frame also crashes.
//
// If we are not doing the early commit then the sad tab is removed shortly
// after a new RenderFrame is created for the primary main frame. The new frame
// is left invisible, which leaves the empty WebContents displaying. If the new
// frame commits, it becomes visible. If the commit is aborted, we reinstate the
// sad tab. The sad tab is also removed when any navigation commits in the
// primary main frame, e.g., when a prerendered page is activated.
//
class SadTabHelper final : public content::WebContentsObserver {
 public:
  DECLARE_USER_DATA(SadTabHelper);

  // `web_contents` is passed explicitly because during a discard the helper
  // is recreated for the incoming WebContents before `tab` swaps its
  // contents.
  SadTabHelper(tabs::TabInterface& tab, content::WebContents* web_contents);

  SadTabHelper(const SadTabHelper&) = delete;
  SadTabHelper& operator=(const SadTabHelper&) = delete;

  ~SadTabHelper() override;

  SadTab* sad_tab() { return sad_tab_.get(); }

  // Called when the sad tab needs to be reinstalled in the WebView,
  // for example because a tab was activated, or because a tab was
  // dragged to a new browser window.
  void ReinstallInWebView();

  static SadTabHelper* From(tabs::TabInterface* tab);

 private:
  void InstallSadTab(base::TerminationStatus status);

  // Posts a task to remove the sad tab, if there is one and the RenderFrameHost
  // identified by `render_frame_host_id` is still around and live by then.
  void PostRemoveSadTab(content::GlobalRenderFrameHostId render_frame_host_id);
  void RemoveSadTabIfFrameIsLive(
      int sad_tab_id,
      content::GlobalRenderFrameHostId render_frame_host_id);

  // Overridden from content::WebContentsObserver:
  void RenderFrameCreated(content::RenderFrameHost* render_frame_host) override;
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;
  void RenderViewReady() override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;

  std::unique_ptr<SadTab> sad_tab_;

  // Incremented whenever a new sad tab is installed or the primary main
  // frame's renderer goes away. Used to ignore removals that were posted
  // before then.
  int sad_tab_id_ = 0;

  ui::ScopedUnownedUserData<SadTabHelper> scoped_unowned_user_data_;

  base::WeakPtrFactory<SadTabHelper> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_SAD_TAB_HELPER_H_
