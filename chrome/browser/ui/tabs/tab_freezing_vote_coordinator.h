// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_FREEZING_VOTE_COORDINATOR_H_
#define CHROME_BROWSER_UI_TABS_TAB_FREEZING_VOTE_COORDINATOR_H_

#include <optional>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"

class TabStripModel;

namespace tabs {

// Window-scoped observer that keeps each tab's TabFreezingVoteController in
// sync with TabStripModel group collapse, group membership, pinning, focus
// mode, and insertion/removal changes.
class TabFreezingVoteCoordinator : public TabStripModelObserver {
 public:
  explicit TabFreezingVoteCoordinator(TabStripModel* tab_strip_model);
  TabFreezingVoteCoordinator(const TabFreezingVoteCoordinator&) = delete;
  TabFreezingVoteCoordinator& operator=(const TabFreezingVoteCoordinator&) =
      delete;
  ~TabFreezingVoteCoordinator() override;

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;
  void OnTabPinnedStateChanged(tabs::TabHandle tab) override;
  void TabGroupedStateChanged(TabStripModel* tab_strip_model,
                              std::optional<tab_groups::TabGroupId> old_group,
                              std::optional<tab_groups::TabGroupId> new_group,
                              tabs::TabHandle tab) override;
  void OnTabGroupChanged(const TabGroupChange& change) override;
  void OnTabGroupFocusChanged(
      std::optional<tab_groups::TabGroupId> new_focused_group_id,
      std::optional<tab_groups::TabGroupId> old_focused_group_id) override;
  void OnTabStripModelDestroyed(TabStripModel* tab_strip_model) override;

 private:
  void UpdateTab(tabs::TabInterface* tab);

  raw_ptr<TabStripModel> tab_strip_model_;
};

}  // namespace tabs

#endif  // CHROME_BROWSER_UI_TABS_TAB_FREEZING_VOTE_COORDINATOR_H_
