// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/split_view_iph_controller.h"

#include <algorithm>
#include <string>

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/common/pref_names.h"
#include "components/browser_apis/tab_strip/types/node_id.h"
#include "components/feature_engagement/public/event_constants.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/prefs/pref_service.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/views/interaction/element_tracker_views.h"

namespace {
// This represents how many times the user switches tabs before the IPH is
// shown.
constexpr int kIphTabSwitchCount = 3;
}  // namespace

DEFINE_USER_DATA(SplitViewIphController);
SplitViewIphController::SplitViewIphController(
    BrowserWindowInterface* interface)
    : browser_window_interface_(interface),
      scoped_data_(interface->GetUnownedUserDataHost(), *this) {
  browser_window_interface_->GetTabStripModel()->AddObserver(this);
}

SplitViewIphController::~SplitViewIphController() = default;

SplitViewIphController* SplitViewIphController::From(
    BrowserWindowInterface* interface) {
  return ui::ScopedUnownedUserData<SplitViewIphController>::Get(
      interface->GetUnownedUserDataHost());
}

void SplitViewIphController::OnSplitTabChanged(const SplitTabChange& change) {
  if (change.type == SplitTabChange::Type::kAdded &&
      change.GetAddedChange()->reason() !=
          SplitTabChange::SplitTabAddReason::kSplitTabUpdated) {
    BrowserUserEducationInterface::From(browser_window_interface_)
        ->NotifyAdditionalConditionEvent(
            feature_engagement::events::kSplitViewCreated);

    const bool is_split_view_pinned =
        browser_window_interface_->GetProfile()->GetPrefs()->GetBoolean(
            prefs::kPinSplitTabButton);
    if (!is_split_view_pinned) {
      MaybeShowPromo(feature_engagement::kIPHSideBySidePinnableFeature);
    }
  }
}

void SplitViewIphController::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  if (change.type() == TabStripModelChange::kRemoved) {
    RemoveTabFromTracker(change.GetRemove());
  }

  if (selection.active_tab_changed()) {
    tabs::TabInterface* const active_tab = selection.new_state.active_tab();
    if (!active_tab) {
      return;
    }

    if (!std::ranges::contains(recent_tabs_, active_tab)) {
      AddNewTabToTracker(active_tab);
    } else if (recent_tabs_.size() == kNumTabsTracked) {
      if (recent_tabs_.front() != active_tab) {
        std::swap(recent_tabs_[kMostRecentTabTrackerIndex],
                  recent_tabs_[kLeastRecentTabTrackerIndex]);
      }
      if (++tab_switch_count_ >= kIphTabSwitchCount) {
        const bool is_split_view_pinned =
            browser_window_interface_->GetProfile()->GetPrefs()->GetBoolean(
                prefs::kPinSplitTabButton);
        const bool has_split_tab = std::ranges::any_of(
            recent_tabs_,
            [](const tabs::TabInterface* tab) { return tab->IsSplit(); });

        // Only attempt to show the promo when neither tracked tab is already in
        // a split view and the split tabs toolbar button is not pinned.
        if (!is_split_view_pinned && !has_split_tab) {
          MaybeShowPromo(feature_engagement::kIPHSideBySideTabSwitchFeature);
        }
      }
    }
  }
}

void SplitViewIphController::AddNewTabToTracker(tabs::TabInterface* new_tab) {
  // Replace the oldest recent tab with the new tab.
  if (recent_tabs_.size() >= kNumTabsTracked) {
    recent_tabs_.pop_back();
  }
  recent_tabs_.push_front(new_tab);

  // Reset tab_switch_count since we're entering a new tab
  tab_switch_count_ = 0;
}

void SplitViewIphController::RemoveTabFromTracker(
    const TabStripModelChange::Remove* remove_contents) {
  for (const auto& contents : remove_contents->contents) {
    base::Erase(recent_tabs_, contents.tab);
  }
}

ui::TrackedElement* SplitViewIphController::GetTabSwitchIPHAnchor() {
  if (recent_tabs_.size() < kNumTabsTracked) {
    return nullptr;
  }

  const int inactive_tab_index =
      browser_window_interface_->GetActiveTabInterface() ==
              recent_tabs_[kMostRecentTabTrackerIndex]
          ? kLeastRecentTabTrackerIndex
          : kMostRecentTabTrackerIndex;

  tabs::TabInterface* inactive_tab = recent_tabs_[inactive_tab_index];
  if (!inactive_tab) {
    return nullptr;
  }

  if (BrowserView* const browser_view =
          BrowserView::GetBrowserViewForBrowser(browser_window_interface_);
      browser_view && browser_view->tab_strip_view()) {
    views::View* tab_view = browser_view->tab_strip_view()->GetTabAnchorView(
        inactive_tab->GetHandle());
    return tab_view
               ? views::ElementTrackerViews::GetInstance()->GetElementForView(
                     tab_view)
               : nullptr;
  }

  if (auto* const browser_elements =
          BrowserElements::From(browser_window_interface_)) {
    const std::string expected_id(
        tabs_api::NodeId::FromTabHandle(inactive_tab->GetHandle()).Id());
    for (ui::TrackedElement* const element :
         browser_elements->GetAllElements(kTabElementId)) {
      if (element->GetSecondaryIdentifier() == expected_id) {
        return element;
      }
    }
  }
  return nullptr;
}

void SplitViewIphController::MaybeShowPromo(const base::Feature& feature) {
  BrowserUserEducationInterface::From(browser_window_interface_)
      ->MaybeShowFeaturePromo(feature);
}
