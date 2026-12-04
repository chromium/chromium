// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/common/glic_tab_observer_impl.h"

#include "base/functional/bind.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/tab_attachment_tracker.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/page_transition_types.h"

GlicTabObserverImpl::GlicTabObserverImpl(Profile* profile,
                                         EventCallback callback)
    : profile_(profile), callback_(std::move(callback)) {
  browser_observation_.Observe(GlobalBrowserCollection::GetInstance());
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [this, profile](BrowserWindowInterface* browser) {
        if (browser->GetProfile() == profile) {
          StartObservingBrowser(browser);
        }
        return true;
      });
}

GlicTabObserverImpl::~GlicTabObserverImpl() {
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [this](BrowserWindowInterface* browser) {
        if (browser->GetProfile() == profile_) {
          browser->GetTabStripModel()->RemoveObserver(this);
        }
        return true;
      });
}

void GlicTabObserverImpl::OnBrowserCreated(BrowserWindowInterface* browser) {
  if (browser->GetProfile() == profile_) {
    StartObservingBrowser(browser);
  }
}

void GlicTabObserverImpl::OnBrowserClosed(BrowserWindowInterface* browser) {
  if (browser->GetProfile() == profile_) {
    TabStripModel* const tab_strip_model = browser->GetTabStripModel();
    for (tabs::TabInterface* tab : *tab_strip_model) {
      StopObservingTab(tab);
    }
    tab_strip_model->RemoveObserver(this);
  }
}

void GlicTabObserverImpl::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  if (change.type() == TabStripModelChange::kInserted) {
    const auto& insert = *change.GetInsert();
    for (const auto& content : insert.contents) {
      tabs::TabInterface* new_tab =
          tab_strip_model->GetTabAtIndex(content.index);
      // Glic is only active in normal browser windows, and Glic-specific tab
      // features are not initialized for non-normal windows (such as popups).
      // Ignore them to prevent errors or crashes (e.g., missing
      // GlicInstanceHelper).
      if (!new_tab->IsInNormalWindow()) {
        continue;
      }
      StartObservingTab(new_tab);
      TabCreationType type = DetermineTabCreationType(new_tab);
      tabs::TabInterface* opener =
          tab_strip_model->GetOpenerOfTabAt(content.index);
      callback_.Run(TabCreationEvent{new_tab, selection.old_state.active_tab(),
                                     opener, type});
    }
    return;
  }

  if (change.type() == TabStripModelChange::kRemoved) {
    for (const auto& removed_tab : change.GetRemove()->contents) {
      StopObservingTab(removed_tab.tab);
    }
  }

  if (selection.active_tab_changed()) {
    callback_.Run(TabActivationEvent{selection.new_state.active_tab(),
                                     selection.old_state.active_tab()});
  }

  if (change.type() == TabStripModelChange::kRemoved ||
      change.type() == TabStripModelChange::kMoved ||
      change.type() == TabStripModelChange::kReplaced) {
    callback_.Run(TabMutationEvent{});
  }
}

void GlicTabObserverImpl::StartObservingBrowser(
    BrowserWindowInterface* browser) {
  TabStripModel* const tab_strip_model = browser->GetTabStripModel();
  tab_strip_model->AddObserver(this);
  for (tabs::TabInterface* tab : *tab_strip_model) {
    StartObservingTab(tab);
  }
}

void GlicTabObserverImpl::StartObservingTab(tabs::TabInterface* tab) {
  if (!tab || !tab->IsInNormalWindow()) {
    return;
  }
  if (TabUIHelper* const tab_ui_helper = TabUIHelper::From(tab)) {
    tab_ui_subscriptions_[tab->GetHandle()] =
        tab_ui_helper->AddTabUIChangeCallback(base::BindRepeating(
            &GlicTabObserverImpl::OnTabUIChanged, base::Unretained(this)));
  }
}

void GlicTabObserverImpl::StopObservingTab(tabs::TabInterface* tab) {
  if (!tab) {
    return;
  }
  tab_ui_subscriptions_.erase(tab->GetHandle());
}

void GlicTabObserverImpl::OnTabUIChanged() {
  callback_.Run(TabMutationEvent{});
}

TabCreationType GlicTabObserverImpl::DetermineTabCreationType(
    tabs::TabInterface* new_tab) {
  auto* attachment_tracker = tabs::TabAttachmentTracker::From(new_tab);
  if (attachment_tracker && attachment_tracker->attachment_count() > 1) {
    return TabCreationType::kUnknown;
  }

  content::WebContents* new_contents = new_tab->GetContents();
  if (!new_contents) {
    return TabCreationType::kUnknown;
  }

  content::NavigationController& controller = new_contents->GetController();

  content::NavigationEntry* entry = controller.GetPendingEntry();
  if (!entry) {
    // For tabs opened without a browser-mediated transition (e.g.
    // `target="_blank"` links or `window.open()`), the navigation may
    // commit synchronously or skip the pending state. In these cases, the
    // visible entry retains the initial properties, like the
    // PAGE_TRANSITION_LINK.
    entry = controller.GetVisibleEntry();
  }

  if (!entry) {
    // If there's no entry at all, it's not a user-initiated new tab
    // in the way we're looking for.
    return TabCreationType::kUnknown;
  }

  // Only care about user-initiated new tab navigations via the plus
  // button or Ctrl+T.
  if (ui::PageTransitionCoreTypeIs(entry->GetTransitionType(),
                                   ui::PAGE_TRANSITION_TYPED)) {
    return TabCreationType::kUserInitiated;
  }

  if (ui::PageTransitionCoreTypeIs(entry->GetTransitionType(),
                                   ui::PAGE_TRANSITION_LINK)) {
    return TabCreationType::kFromLink;
  }

  if (ui::PageTransitionCoreTypeIs(entry->GetTransitionType(),
                                   ui::PAGE_TRANSITION_AUTO_BOOKMARK)) {
    return TabCreationType::kFromBookmark;
  }

  return TabCreationType::kUnknown;
}

void GlicTabObserverImpl::TabGroupedStateChanged(
    TabStripModel* tab_strip_model,
    std::optional<tab_groups::TabGroupId> old_group,
    std::optional<tab_groups::TabGroupId> new_group,
    tabs::TabHandle tab) {
  tabs::TabInterface* tab_interface = tab.Get();
  if (tab_interface && old_group != new_group) {
    if (new_group.has_value()) {
      callback_.Run(TabGroupingChangedEvent{tab_interface, /*is_added=*/true});
    } else {
      callback_.Run(TabGroupingChangedEvent{tab_interface, /*is_added=*/false});
    }
  }
}

void GlicTabObserverImpl::OnTabGroupChanged(const TabGroupChange& change) {
  if (change.type == TabGroupChange::kVisualsChanged) {
    callback_.Run(TabMutationEvent{});
  }
}
