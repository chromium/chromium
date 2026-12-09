// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_PICK_UP_CUJ_CONTROLLER_H_
#define CHROME_BROWSER_UI_TABS_PICK_UP_CUJ_CONTROLLER_H_

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/timer/timer.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;
class TabStripModel;

namespace content {
class NavigationHandle;
class WebContents;
}  // namespace content

// Tracks "Pick up where I left off" revisits for a normal browser window,
// emitting entry, sustained-dwell completion, and quick-bounce exit custom
// element events.
class PickUpCujController : public TabStripModelObserver,
                            public content::WebContentsObserver {
 public:
  DECLARE_USER_DATA(PickUpCujController);

  enum class EntryPoint {
    kBookmark,
    kHistory,
    kNtpShortcut,
    kOmniboxHistory,
    kRecentTabs,
    kReopenClosedTab,
    kSavedTabGroup,
    kTabSearch,
  };

  // `browser_window_interface` must outlive this controller.
  explicit PickUpCujController(
      BrowserWindowInterface& browser_window_interface);
  ~PickUpCujController() override;

  PickUpCujController(const PickUpCujController&) = delete;
  PickUpCujController& operator=(const PickUpCujController&) = delete;

  // Returns the controller for `browser_window`, or nullptr if `browser_window`
  // is null or does not own one.
  static PickUpCujController* From(BrowserWindowInterface* browser_window);

  // Resolves `web_contents` to its owning tab and window controller and starts
  // tracking if it is a foreground tab in an eligible window. No-op if
  // `web_contents` is null.
  static void NotifyRevisit(EntryPoint entry_point,
                            content::WebContents* web_contents);

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;
  void WillCloseAllTabs(TabStripModel* tab_strip_model) override;
  void CloseAllTabsStopped(TabStripModel* tab_strip_model,
                           CloseAllStoppedReason reason) override;

  // content::WebContentsObserver:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;

 private:
  void OnRevisitStarted(EntryPoint entry_point, tabs::TabInterface* target_tab);
  void OnTabWillDetach(tabs::TabInterface* tab,
                       tabs::TabInterface::DetachReason reason);
  void FinishDwell(ui::CustomElementEventType event);
  void ResetDwell();
  bool IsBrowserClosing() const;

  const raw_ref<BrowserWindowInterface> browser_window_interface_;
  raw_ptr<tabs::TabInterface> target_tab_ = nullptr;
  base::CallbackListSubscription will_detach_subscription_;
  base::OneShotTimer dwell_timer_;
  bool is_closing_all_tabs_ = false;
  ui::ScopedUnownedUserData<PickUpCujController> scoped_unowned_user_data_;
};

#endif  // CHROME_BROWSER_UI_TABS_PICK_UP_CUJ_CONTROLLER_H_
