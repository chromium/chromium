// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/side_panel/side_panel_registry.h"

#include <algorithm>
#include <variant>

#include "base/containers/unique_ptr_adapters.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

DEFINE_USER_DATA(SidePanelRegistry);

SidePanelRegistry::SidePanelRegistry(tabs::TabInterface* tab_interface)
    : SidePanelEntryScope(SidePanelEntryScope::ScopeType::kTab),
      owner_(tab_interface),
      scoped_unowned_user_data_(tab_interface->GetUnownedUserDataHost(),
                                *this) {
  CHECK(tab_interface);
}

SidePanelRegistry::SidePanelRegistry(
    BrowserWindowInterface* browser_window_interface)
    : SidePanelEntryScope(SidePanelEntryScope::ScopeType::kBrowser),
      owner_(browser_window_interface),
      scoped_unowned_user_data_(
          browser_window_interface->GetUnownedUserDataHost(),
          *this) {
  CHECK(browser_window_interface);
}

SidePanelRegistry::~SidePanelRegistry() = default;

// static
SidePanelRegistry* SidePanelRegistry::GetDeprecated(
    content::WebContents* web_contents) {
  tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(web_contents);
  return Get(tab->GetUnownedUserDataHost());
}

// static
SidePanelRegistry* SidePanelRegistry::From(
    BrowserWindowInterface* browser_window_interface) {
  return Get(browser_window_interface->GetUnownedUserDataHost());
}

// static
SidePanelRegistry* SidePanelRegistry::From(tabs::TabInterface* tab_interface) {
  return Get(tab_interface->GetUnownedUserDataHost());
}

SidePanelEntry* SidePanelRegistry::GetEntryForKey(
    const SidePanelEntry::Key& entry_key) {
  auto it = std::ranges::find(entries_, entry_key, &SidePanelEntry::key);
  return it == entries_.end() ? nullptr : it->get();
}

void SidePanelRegistry::ResetActiveEntry() {
  active_entry_ = nullptr;
}

void SidePanelRegistry::ClearCachedEntryViews(bool include_active_entry) {
  // Extract views before destroying them so re-entrant calls during teardown
  // cannot invalidate iteration over `entries_`.
  std::vector<SidePanelNativeView> views_to_destroy;
  views_to_destroy.reserve(entries_.size());
  for (const auto& entry : entries_) {
    if (include_active_entry || entry.get() != active_entry_.get()) {
      views_to_destroy.push_back(std::move(entry->CachedView()));
    }
  }
}

bool SidePanelRegistry::Register(std::unique_ptr<SidePanelEntry> entry) {
  if (GetEntryForKey(entry->key())) {
    return false;
  }
  // It's important to add `this` as an observer to `entry` before notifying
  // SidePanelRegistryObservers of the entry's registration because some
  // registry observers can call SidePanelEntryObserver methods for `entry`.
  entry->set_scope(this);
  entry->AddObserver(this);
  entries_.push_back(std::move(entry));
  return true;
}

bool SidePanelRegistry::Deregister(SidePanelEntry::Key key) {
  auto* entry = GetEntryForKey(key);

  // An observer can trigger this to be called while a deregister for the key
  // is ongoing. An example is an observer listening to `OnSidePanelDidClose()`
  // since a sidepanel can be closed during the deregistering process.
  if (!entry || std::ranges::contains(deregistering_entry_keys_, key)) {
    return false;
  }

  deregistering_entry_keys_.push_back(key);

  entry->RemoveObserver(this);
  entry->set_scope(nullptr);
  if (active_entry_ == entry) {
    active_entry_ = nullptr;
  }

  const bool for_tab = get_scope_type() == SidePanelEntryScope::ScopeType::kTab;
  // A tab-scoped registry's tab may be detached from any window (e.g. while
  // being dragged between windows), in which case there is no side panel UI to
  // close.
  BrowserWindowInterface* const browser_window_interface =
      for_tab ? std::get<raw_ptr<tabs::TabInterface>>(owner_)
                    ->GetBrowserWindowInterface()
              : std::get<raw_ptr<BrowserWindowInterface>>(owner_).get();
  // TODO(https://crbug.com/360163254): side_panel_ui() is nullptr in
  // BrowserWithTestWindowTest. When the test suite goes away the nullptr check
  // can be removed.
  if (browser_window_interface) {
    if (auto* const side_panel_ui =
            SidePanelUI::From(browser_window_interface)) {
      // If the entry with the same key and scope is showing, synchronously
      // close. A tab-scoped entry only shows for the active tab.
      if (side_panel_ui->IsSidePanelEntryShowing(key, for_tab) &&
          (!for_tab || GetTabInterface().IsActivated())) {
        side_panel_ui->Close(SidePanelEntryHideReason::kSidePanelClosed,
                             /*suppress_animations=*/true);
      }
    }
  }

  // Extract before destroying so the entry is detached from `entries_` before
  // its destructor runs and `active_entry_` cannot dangle during teardown.
  std::unique_ptr<SidePanelEntry> removed_entry;
  auto it = std::find_if(entries_.begin(), entries_.end(),
                         base::MatchesUniquePtr(entry));
  if (it != entries_.end()) {
    removed_entry = std::move(*it);
    entries_.erase(it);
  }
  if (removed_entry && active_entry_ == removed_entry.get()) {
    active_entry_ = nullptr;
  }
  std::erase(deregistering_entry_keys_, key);
  return true;
}

void SidePanelRegistry::SetActiveEntry(SidePanelEntry* entry) {
  active_entry_ = entry;
}

std::optional<SidePanelEntry*> SidePanelRegistry::GetActiveEntry() {
  return active_entry_ ? std::optional<SidePanelEntry*>(active_entry_.get())
                       : std::nullopt;
}

void SidePanelRegistry::OnEntryShown(SidePanelEntry* entry) {
  active_entry_ = entry;
}

const tabs::TabInterface& SidePanelRegistry::GetTabInterface() const {
  CHECK_EQ(SidePanelEntryScope::ScopeType::kTab, get_scope_type());
  return *std::get<raw_ptr<tabs::TabInterface>>(owner_);
}

const BrowserWindowInterface& SidePanelRegistry::GetBrowserWindowInterface()
    const {
  return get_scope_type() == SidePanelEntryScope::ScopeType::kTab
             ? *std::get<raw_ptr<tabs::TabInterface>>(owner_)
                    ->GetBrowserWindowInterface()
             : *std::get<raw_ptr<BrowserWindowInterface>>(owner_);
}
