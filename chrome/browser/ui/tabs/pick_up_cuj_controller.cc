// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/pick_up_cuj_controller.h"

#include <algorithm>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/time/time.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_browser_utils.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/page_transition_types.h"

namespace {

ui::CustomElementEventType GetEntryEvent(
    PickUpCujController::EntryPoint entry_point) {
  using EntryPoint = PickUpCujController::EntryPoint;
  switch (entry_point) {
    case EntryPoint::kBookmark:
      return kPickUpEnteredViaBookmarkEventId;
    case EntryPoint::kHistory:
      return kPickUpEnteredViaHistoryEventId;
    case EntryPoint::kNtpShortcut:
      return kPickUpEnteredViaNtpShortcutEventId;
    case EntryPoint::kOmniboxHistory:
      return kPickUpEnteredViaOmniboxHistoryEventId;
    case EntryPoint::kRecentTabs:
      return kPickUpEnteredViaRecentTabsEventId;
    case EntryPoint::kReopenClosedTab:
      return kPickUpEnteredViaReopenClosedTabEventId;
    case EntryPoint::kSavedTabGroup:
      return kPickUpEnteredViaSavedTabGroupEventId;
    case EntryPoint::kTabSearch:
      return kPickUpEnteredViaTabSearchEventId;
  }
}

}  // namespace

DEFINE_USER_DATA(PickUpCujController);

PickUpCujController::PickUpCujController(
    BrowserWindowInterface& browser_window_interface)
    : browser_window_interface_(browser_window_interface),
      scoped_unowned_user_data_(
          browser_window_interface_->GetUnownedUserDataHost(),
          *this) {
  browser_window_interface_->GetTabStripModel()->AddObserver(this);
}

PickUpCujController::~PickUpCujController() {
  browser_window_interface_->GetTabStripModel()->RemoveObserver(this);
}

// static
PickUpCujController* PickUpCujController::From(
    BrowserWindowInterface* browser_window) {
  return browser_window ? Get(browser_window->GetUnownedUserDataHost())
                        : nullptr;
}

// static
void PickUpCujController::NotifyRevisit(EntryPoint entry_point,
                                        content::WebContents* web_contents) {
  tabs::TabInterface* const tab =
      web_contents ? tabs::TabInterface::MaybeGetFromContents(web_contents)
                   : nullptr;
  if (!tab) {
    return;
  }
  if (auto* const controller = From(tab->GetBrowserWindowInterface())) {
    controller->OnRevisitStarted(entry_point, tab);
  }
}

void PickUpCujController::OnRevisitStarted(EntryPoint entry_point,
                                           tabs::TabInterface* target_tab) {
  if (!target_tab || !target_tab->GetContents() || IsBrowserClosing()) {
    return;
  }
  if (browser_window_interface_->GetTabStripModel()->GetActiveTab() !=
      target_tab) {
    return;
  }

  ResetDwell();
  target_tab_ = target_tab;
  Observe(target_tab->GetContents());
  will_detach_subscription_ =
      target_tab->RegisterWillDetach(base::BindRepeating(
          &PickUpCujController::OnTabWillDetach, base::Unretained(this)));
  dwell_timer_.Start(
      FROM_HERE,
      std::max(base::TimeDelta(), metrics::kPickUpDwellThreshold.Get()),
      base::BindOnce(&PickUpCujController::FinishDwell, base::Unretained(this),
                     kPickUpCompletedEventId));
  metrics::EmitBrowserCujEvent(&browser_window_interface_.get(),
                               GetEntryEvent(entry_point));
}

void PickUpCujController::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  if (target_tab_ && selection.old_state.active_tab() == target_tab_ &&
      selection.new_state.active_tab() != target_tab_) {
    FinishDwell(kPickUpExitedQuickBounceEventId);
  }
}

void PickUpCujController::WillCloseAllTabs(TabStripModel* tab_strip_model) {
  is_closing_all_tabs_ = true;
}

void PickUpCujController::CloseAllTabsStopped(TabStripModel* tab_strip_model,
                                              CloseAllStoppedReason reason) {
  is_closing_all_tabs_ = false;
}

void PickUpCujController::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!target_tab_ || !navigation_handle->IsInPrimaryMainFrame() ||
      !navigation_handle->HasCommitted() ||
      navigation_handle->IsSameDocument()) {
    return;
  }
  if ((navigation_handle->GetPageTransition() &
       ui::PAGE_TRANSITION_FORWARD_BACK) &&
      navigation_handle->GetNavigationEntryOffset() < 0) {
    FinishDwell(kPickUpExitedQuickBounceEventId);
  }
}

void PickUpCujController::OnTabWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  if (target_tab_ != tab) {
    return;
  }
  if (reason == tabs::TabInterface::DetachReason::kDelete) {
    FinishDwell(kPickUpExitedQuickBounceEventId);
  } else {
    ResetDwell();
  }
}

void PickUpCujController::FinishDwell(ui::CustomElementEventType event) {
  if (!target_tab_) {
    return;
  }
  const bool closing = IsBrowserClosing();
  // Clear state before emitting so re-entrant listeners cannot double-emit.
  ResetDwell();
  if (!closing) {
    metrics::EmitBrowserCujEvent(&browser_window_interface_.get(), event);
  }
}

void PickUpCujController::ResetDwell() {
  dwell_timer_.Stop();
  will_detach_subscription_ = {};
  Observe(nullptr);
  target_tab_ = nullptr;
}

bool PickUpCujController::IsBrowserClosing() const {
  return is_closing_all_tabs_ ||
         metrics::IsBrowserClosing(&browser_window_interface_.get());
}
