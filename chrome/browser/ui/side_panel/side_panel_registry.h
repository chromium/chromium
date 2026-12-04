// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SIDE_PANEL_SIDE_PANEL_REGISTRY_H_
#define CHROME_BROWSER_UI_SIDE_PANEL_SIDE_PANEL_REGISTRY_H_

#include <memory>
#include <variant>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/supports_user_data.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_observer.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_scope.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

namespace content {
class WebContents;
}  // namespace content

// This class is used for storing SidePanelEntries specific to a context. This
// context can be one per tab or one per window. See also SidePanelCoordinator.
class SidePanelRegistry final : public SidePanelEntryObserver,
                                public SidePanelEntryScope {
 public:
  DECLARE_USER_DATA(SidePanelRegistry);
  using SidePanelEntryScope::GetBrowserWindowInterface;
  using SidePanelEntryScope::GetTabInterface;

  explicit SidePanelRegistry(tabs::TabInterface* tab_interface);
  explicit SidePanelRegistry(BrowserWindowInterface* browser_window_interface);
  SidePanelRegistry(const SidePanelRegistry&) = delete;
  SidePanelRegistry& operator=(const SidePanelRegistry&) = delete;
  ~SidePanelRegistry() override;

  // The tab-scoped registry should be obtained from the tab, e.g.
  // SidePanelRegistry::From(tab). This is the fallback for old code that is
  // conceptually tab-scoped but does not use TabInterface.
  //
  // Gets the contextual registry for the tab associated with |web_contents|.
  // Can return null for non-tab contents.
  static SidePanelRegistry* GetDeprecated(content::WebContents* web_contents);

  static SidePanelRegistry* From(
      BrowserWindowInterface* browser_window_interface);

  static SidePanelRegistry* From(tabs::TabInterface* tab_interface);

  SidePanelEntry* GetEntryForKey(const SidePanelEntry::Key& entry_key);
  void ResetActiveEntry();

  // Clear cached view for owned entries. If `include_active_entry` is false,
  // the active entry's cached view is preserved.
  void ClearCachedEntryViews(bool include_active_entry = false);

  // Registers a SidePanelEntry. Returns true if the entry is successfully
  // registered and false if a SidePanelEntry already exists in the registry for
  // the provided SidePanelEntry::Id.
  bool Register(std::unique_ptr<SidePanelEntry> entry);

  // Deregisters the entry for the given SidePanelEntry::Key. Returns true if
  // successful and false if there is no entry registered for the `key`.
  // Passed by value because callers may pass `entry->key()`, which is destroyed
  // when the entry is removed.
  bool Deregister(SidePanelEntry::Key key);

  // Set the active entry in the side panel to be |entry|.
  void SetActiveEntry(SidePanelEntry* entry);

  std::optional<SidePanelEntry*> GetActiveEntry();
  std::vector<std::unique_ptr<SidePanelEntry>>& entries() { return entries_; }

  // SidePanelEntryObserver:
  void OnEntryShown(SidePanelEntry* id) override;

  // SidePanelEntryScope:
  const tabs::TabInterface& GetTabInterface() const override;
  const BrowserWindowInterface& GetBrowserWindowInterface() const override;

 private:
  std::vector<std::unique_ptr<SidePanelEntry>> entries_;

  // The active entry hosted in the side panel used to determine what entry
  // should be visible. This is reset by the coordinator when the panel is
  // closed. When there are multiple registries, this may not be the entry
  // currently visible in the side panel.
  // Declared after `entries_` so it is destroyed before the owned entries.
  raw_ptr<SidePanelEntry> active_entry_ = nullptr;

  const std::variant<raw_ptr<tabs::TabInterface>,
                     raw_ptr<BrowserWindowInterface>>
      owner_;

  std::vector<SidePanelEntryKey> deregistering_entry_keys_;

  ui::ScopedUnownedUserData<SidePanelRegistry> scoped_unowned_user_data_;
};

#endif  // CHROME_BROWSER_UI_SIDE_PANEL_SIDE_PANEL_REGISTRY_H_
