// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_STRIP_MODEL_SELECTION_STATE_H_
#define CHROME_BROWSER_UI_TABS_TAB_STRIP_MODEL_SELECTION_STATE_H_

#include <optional>
#include <unordered_set>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "base/types/pass_key.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/models/list_selection_model.h"

class TabStripModel;

namespace tabs {

// Stores the selection state for a TabStripModel or a TabStripSelectionChange
// notification using TabHandles so selection snapshots remain safe even if a
// previously selected tab is subsequently destroyed.
class TabStripModelSelectionState final {
 public:
  explicit TabStripModelSelectionState(TabStripModel* model = nullptr);
  TabStripModelSelectionState(
      base::flat_set<TabHandle> selected_tabs,
      TabHandle active_tab,
      TabHandle anchor_tab,
      std::optional<tab_groups::TabGroupId> focused_group = std::nullopt);
  TabStripModelSelectionState(
      const std::unordered_set<raw_ptr<TabInterface>>& selected_tabs,
      TabInterface* active_tab,
      TabInterface* anchor_tab,
      std::optional<tab_groups::TabGroupId> focused_group = std::nullopt);
  TabStripModelSelectionState(const TabStripModelSelectionState&);
  TabStripModelSelectionState& operator=(const TabStripModelSelectionState&);
  ~TabStripModelSelectionState();

  // Returns a copy of this selection state detached from any `TabStripModel`
  // back-pointer so it can safely outlive the model in notifications.
  TabStripModelSelectionState AsDetached() const;

  // Returns true if the given tab is in the given focused group or if the
  // tab is pinned.
  static bool IsTabValidInFocusedGroup(
      const TabInterface* tab,
      std::optional<tab_groups::TabGroupId> focused_group);

  bool operator==(const TabStripModelSelectionState& other) const;

  TabInterface* active_tab() const { return active_tab_.Get(); }
  TabInterface* anchor_tab() const { return anchor_tab_.Get(); }
  TabHandle active_tab_handle() const { return active_tab_; }
  TabHandle anchor_tab_handle() const { return anchor_tab_; }
  // Returns the set of selected tabs. Note that iteration order is by
  // `TabHandle` ID (creation order), not tabstrip index order; callers that
  // require tabstrip order should iterate `TabStripModel` or use
  // `TabStripModel::GetTabsForCommand()`.
  const base::flat_set<TabHandle>& selected_tabs() const {
    return selected_tabs_;
  }
  std::optional<tab_groups::TabGroupId> focused_group() const {
    return focused_group_;
  }
  void set_focused_group(std::optional<tab_groups::TabGroupId> focused_group) {
    focused_group_ = focused_group;
  }

  void Clear();
  bool empty() const { return selected_tabs_.empty(); }
  size_t size() const { return selected_tabs_.size(); }

  // Returns whether the tab is in `selected_tabs_`.
  bool IsSelected(TabHandle tab) const;
  bool IsSelected(const TabInterface* tab) const;

  // Adds the tab to `selected_tabs_` if non-null.
  void AddTabToSelection(TabHandle tab);
  void AddTabToSelection(const TabInterface* tab);

  // Removes the tab from `selected_tabs_` if non-null.
  void RemoveTabFromSelection(TabHandle tab);
  void RemoveTabFromSelection(const TabInterface* tab);

  // Sets the active tab. If non-null and not part of the selection model, it is
  // added to the selected tabs.
  void SetActiveTab(TabHandle tab);
  void SetActiveTab(const TabInterface* tab);

  // Sets the anchor tab. If non-null and not part of the selection model, it is
  // added to the selected tabs.
  void SetAnchorTab(TabHandle tab);
  void SetAnchorTab(const TabInterface* tab);

  // Adds tabs to the selection model, does not update the active tab, or the
  // anchor tab.
  bool AppendTabsToSelection(const std::unordered_set<TabInterface*>& tabs);

  // Updates the set of selected tabs with the new TabInterface ptrs. If the
  // active/anchor tabs are provided, then they will be CHECKed to make sure
  // they're part of the new list of tabs. If not provided, then the active tab
  // and anchor tab will be set to the "first" tab in the set.
  void SetSelectedTabs(std::unordered_set<TabInterface*> tabs,
                       TabInterface* active_tab = nullptr,
                       TabInterface* anchor_tab = nullptr);

  // Returns true if the selection model has at least 1 selected tab, an anchor
  // and an active tab, and if focused_group is set, all selected tabs belong
  // to that group. Otherwise returns false.
  bool Valid() const;

  // Access the current object as a ListSelectionModel. Requires the
  // `model_` member to be non null.
  const ui::ListSelectionModel& GetListSelectionModel() const;

  // Sets the owning `TabStripModel` back-pointer (which may be null before or
  // after this call) and clears the cached `list_selection_model_` when the
  // pointer changes.
  void SetModel(base::PassKey<TabStripModel>, TabStripModel* model);

  // Helper functions to update the `list_selection_model_` member,
  // which is a ListSelectionModel representation of the current
  // selection model. Requires `model_` to be non null.
  void InvalidateListSelectionModel(base::PassKey<TabStripModel>) const;
  void UpdateListSelectionModel(base::PassKey<TabStripModel>) const;

  // Key used to store and restore the focused tab group ID in
  // SessionWindow::extra_data.
  static constexpr char kFocusedTabGroupIdKey[] = "focused_tab_group_id";

 private:
  void UpdateListSelectionModel() const;
  ui::ListSelectionModel::SelectedIndices ComputeSelectedIndices() const;
  void InvalidateListSelectionModel() const;

  // The selected tabs in the tabstrip.
  base::flat_set<TabHandle> selected_tabs_;

  // The active tab.
  TabHandle active_tab_;

  // The anchor tab for selection.
  TabHandle anchor_tab_;

  // The focused tab group, if any.
  std::optional<tab_groups::TabGroupId> focused_group_ = std::nullopt;

  // If `model_` is non-null, this member represents a ListSelectionModel that
  // represents the current selection model. Otherwise it is a nullopt. The
  // value of this member is cached and generated only on access, if
  // necessary.
  mutable std::optional<ui::ListSelectionModel> list_selection_model_;

  raw_ptr<TabStripModel> model_ = nullptr;
};

}  // namespace tabs

#endif  // CHROME_BROWSER_UI_TABS_TAB_STRIP_MODEL_SELECTION_STATE_H_
