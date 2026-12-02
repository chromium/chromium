// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_strip_model_selection_state.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/to_vector.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"

namespace tabs {

namespace {

base::flat_set<TabHandle> ToTabHandleSet(
    const std::unordered_set<raw_ptr<TabInterface>>& tabs) {
  std::vector<TabHandle> handles = base::ToVector(tabs, [](TabInterface* tab) {
    return tab ? tab->GetHandle() : TabHandle::Null();
  });
  std::erase(handles, TabHandle::Null());
  return base::flat_set<TabHandle>(std::move(handles));
}

}  // namespace

TabStripModelSelectionState::TabStripModelSelectionState(TabStripModel* model)
    : model_(model) {}

TabStripModelSelectionState::TabStripModelSelectionState(
    base::flat_set<TabHandle> selected_tabs,
    TabHandle active_tab,
    TabHandle anchor_tab,
    std::optional<tab_groups::TabGroupId> focused_group)
    : selected_tabs_(std::move(selected_tabs)),
      active_tab_(active_tab),
      anchor_tab_(anchor_tab),
      focused_group_(focused_group) {}

TabStripModelSelectionState::TabStripModelSelectionState(
    const std::unordered_set<raw_ptr<TabInterface>>& selected_tabs,
    TabInterface* active_tab,
    TabInterface* anchor_tab,
    std::optional<tab_groups::TabGroupId> focused_group)
    : selected_tabs_(ToTabHandleSet(selected_tabs)),
      active_tab_(active_tab ? active_tab->GetHandle() : TabHandle::Null()),
      anchor_tab_(anchor_tab ? anchor_tab->GetHandle() : TabHandle::Null()),
      focused_group_(focused_group) {}

TabStripModelSelectionState::~TabStripModelSelectionState() = default;
TabStripModelSelectionState::TabStripModelSelectionState(
    const TabStripModelSelectionState&) = default;
TabStripModelSelectionState& TabStripModelSelectionState::operator=(
    const TabStripModelSelectionState&) = default;

TabStripModelSelectionState TabStripModelSelectionState::AsDetached() const {
  return TabStripModelSelectionState(selected_tabs_, active_tab_, anchor_tab_,
                                     focused_group_);
}

bool TabStripModelSelectionState::operator==(
    const TabStripModelSelectionState& other) const {
  return selected_tabs_ == other.selected_tabs_ &&
         active_tab_ == other.active_tab_ && anchor_tab_ == other.anchor_tab_ &&
         focused_group_ == other.focused_group_;
}

void TabStripModelSelectionState::Clear() {
  InvalidateListSelectionModel();
  selected_tabs_.clear();
  active_tab_ = TabHandle::Null();
  anchor_tab_ = TabHandle::Null();
}

bool TabStripModelSelectionState::IsTabValidInFocusedGroup(
    const TabInterface* tab,
    std::optional<tab_groups::TabGroupId> focused_group) {
  if (!tab || !focused_group.has_value()) {
    return false;
  }

  return (tab->GetGroup() == focused_group.value()) || tab->IsPinned();
}

bool TabStripModelSelectionState::IsSelected(TabHandle tab) const {
  return tab != TabHandle::Null() && selected_tabs_.contains(tab);
}

bool TabStripModelSelectionState::IsSelected(const TabInterface* tab) const {
  return tab && IsSelected(tab->GetHandle());
}

void TabStripModelSelectionState::AddTabToSelection(TabHandle tab) {
  if (tab != TabHandle::Null()) {
    InvalidateListSelectionModel();
    selected_tabs_.insert(tab);
  }
}

void TabStripModelSelectionState::AddTabToSelection(const TabInterface* tab) {
  if (tab) {
    AddTabToSelection(tab->GetHandle());
  }
}

void TabStripModelSelectionState::RemoveTabFromSelection(TabHandle tab) {
  if (tab == TabHandle::Null()) {
    return;
  }
  InvalidateListSelectionModel();

  if (tab == active_tab_) {
    active_tab_ = TabHandle::Null();
  }

  if (tab == anchor_tab_) {
    anchor_tab_ = active_tab_;
  }

  selected_tabs_.erase(tab);
}

void TabStripModelSelectionState::RemoveTabFromSelection(
    const TabInterface* tab) {
  if (tab) {
    RemoveTabFromSelection(tab->GetHandle());
  }
}

void TabStripModelSelectionState::SetActiveTab(TabHandle tab) {
  InvalidateListSelectionModel();
  active_tab_ = tab;
  if (tab != TabHandle::Null() && !selected_tabs_.contains(tab)) {
    AddTabToSelection(tab);
  }
}

void TabStripModelSelectionState::SetActiveTab(const TabInterface* tab) {
  SetActiveTab(tab ? tab->GetHandle() : TabHandle::Null());
}

void TabStripModelSelectionState::SetAnchorTab(TabHandle tab) {
  InvalidateListSelectionModel();
  anchor_tab_ = tab;
  if (tab != TabHandle::Null() && !selected_tabs_.contains(tab)) {
    AddTabToSelection(tab);
  }
}

void TabStripModelSelectionState::SetAnchorTab(const TabInterface* tab) {
  SetAnchorTab(tab ? tab->GetHandle() : TabHandle::Null());
}

bool TabStripModelSelectionState::AppendTabsToSelection(
    const std::unordered_set<TabInterface*>& tabs) {
  InvalidateListSelectionModel();
  bool selection_changed = false;
  for (TabInterface* tab : tabs) {
    if (tab && !IsSelected(tab)) {
      selection_changed = true;
      AddTabToSelection(tab);
    }
  }
  return selection_changed;
}

void TabStripModelSelectionState::SetSelectedTabs(
    std::unordered_set<TabInterface*> tabs,
    TabInterface* active_tab,
    TabInterface* anchor_tab) {
  InvalidateListSelectionModel();
  std::vector<TabHandle> handles;
  handles.reserve(tabs.size());
  for (TabInterface* tab : tabs) {
    if (tab) {
      handles.push_back(tab->GetHandle());
    }
  }
  selected_tabs_ = base::flat_set<TabHandle>(std::move(handles));

  if (active_tab) {
    CHECK(IsSelected(active_tab));
    active_tab_ = active_tab->GetHandle();
  } else {
    active_tab_ =
        selected_tabs_.empty() ? TabHandle::Null() : *selected_tabs_.begin();
  }

  if (anchor_tab) {
    CHECK(IsSelected(anchor_tab));
    anchor_tab_ = anchor_tab->GetHandle();
  } else {
    anchor_tab_ =
        selected_tabs_.empty() ? TabHandle::Null() : *selected_tabs_.begin();
  }
}

bool TabStripModelSelectionState::Valid() const {
  if (selected_tabs_.empty()) {
    return active_tab_ == TabHandle::Null() &&
           anchor_tab_ == TabHandle::Null() && !focused_group_.has_value();
  }
  if (active_tab_ == TabHandle::Null() || anchor_tab_ == TabHandle::Null()) {
    return false;
  }
  if (focused_group_.has_value()) {
    if (!IsTabValidInFocusedGroup(active_tab(), focused_group_)) {
      return false;
    }
  }
  return true;
}

const ui::ListSelectionModel&
TabStripModelSelectionState::GetListSelectionModel() const {
  if (!list_selection_model_.has_value()) {
    UpdateListSelectionModel();
    CHECK(list_selection_model_.has_value());
  }

  return list_selection_model_.value();
}

void TabStripModelSelectionState::SetModel(base::PassKey<TabStripModel>,
                                           TabStripModel* model) {
  if (model_ != model) {
    model_ = model;
    InvalidateListSelectionModel();
  }
}

void TabStripModelSelectionState::InvalidateListSelectionModel(
    base::PassKey<TabStripModel>) const {
  InvalidateListSelectionModel();
}

void TabStripModelSelectionState::UpdateListSelectionModel(
    base::PassKey<TabStripModel>) const {
  UpdateListSelectionModel();
}

void TabStripModelSelectionState::InvalidateListSelectionModel() const {
  list_selection_model_ = std::nullopt;
}

ui::ListSelectionModel::SelectedIndices
TabStripModelSelectionState::ComputeSelectedIndices() const {
  ui::ListSelectionModel::SelectedIndices indices;
  if (empty()) {
    return indices;
  }

  CHECK(model_);

  const auto tab_it_end = model_->end();

  for (auto it = model_->begin(); it != tab_it_end; ++it) {
    tabs::TabInterface* tab = *it;
    if (IsSelected(tab)) {
      size_t index = std::distance(model_->begin(), it);
      indices.insert(index);
    }
  }

  // The selected indices are already sorted.
  return indices;
}

void TabStripModelSelectionState::UpdateListSelectionModel() const {
  list_selection_model_ = ui::ListSelectionModel();

  if (empty()) {
    return;
  }

  CHECK(model_);

  if (active_tab()) {
    int active_index = model_->GetIndexOfTab(active_tab());
    CHECK(active_index != TabStripModel::kNoTab);
    list_selection_model_.value().set_active(active_index);
  }

  if (anchor_tab()) {
    int anchor_index = model_->GetIndexOfTab(anchor_tab());
    CHECK(anchor_index != TabStripModel::kNoTab);
    list_selection_model_.value().set_anchor(anchor_index);
  }

  for (size_t i : ComputeSelectedIndices()) {
    list_selection_model_.value().AddIndexToSelection(i);
  }
}

}  // namespace tabs
