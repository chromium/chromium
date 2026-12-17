// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/fake_base_tab_strip_controller.h"

#include <algorithm>
#include <utility>

#include "base/check_op.h"
#include "base/no_destructor.h"
#include "chrome/browser/ui/tabs/tab_data.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_desktop.h"
#include "chrome/browser/ui/views/tabs/tab_strip.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group_tab_collection.h"
#include "ui/base/mojom/menu_source_type.mojom-forward.h"
#include "ui/gfx/range/range.h"

FakeBaseTabStripController::FakeBaseTabStripController()
    : factory_(std::make_unique<TabGroupDesktop::Factory>(nullptr)) {
  dummy_group_collection_ = std::make_unique<tabs::TabGroupTabCollection>(
      *factory_, tab_groups::TabGroupId::GenerateNew(),
      tab_groups::TabGroupVisualData());
}

FakeBaseTabStripController::~FakeBaseTabStripController() = default;

void FakeBaseTabStripController::AddTab(int index,
                                        TabActive is_active,
                                        TabPinned is_pinned) {
  num_tabs_++;
  tab_groups_.insert(tab_groups_.begin() + index, std::nullopt);

  std::vector<TabStrip::AddTabData> data_list;
  if (is_pinned == TabPinned::kPinned) {
    num_pinned_tabs_++;
  }
  data_list.push_back({.index = index,
                       .handle = tabs::TabHandle(index),
                       .is_pinned = (is_pinned == TabPinned::kPinned)});
  if (tab_strip_) {
    tab_strip_->AddTabsAt(std::move(data_list));
  }
  if (is_active == TabActive::kActive) {
    SetActiveIndex(index);
  } else if (active_index_.has_value() && index <= active_index_) {
    SetActiveIndex(active_index_.value() + 1);
  }
}

void FakeBaseTabStripController::RemoveTab(int index) {
  CHECK(IsValidIndex(index), base::NotFatalUntil::M162);
  num_tabs_--;
  if (index < num_pinned_tabs_) {
    num_pinned_tabs_--;
  }
  tab_groups_.erase(tab_groups_.begin() + index);

  const bool was_active = index == active_index_;

  // RemoveTabAt() expects the controller state to have been updated already.
  if (active_index_.has_value()) {
    if (was_active) {
      if (num_tabs_ > 0) {
        active_index_ = std::min(active_index_.value(), num_tabs_ - 1);
      } else {
        active_index_ = std::nullopt;
      }
    } else if (active_index_ > index) {
      active_index_ = active_index_.value() - 1;
    }
    selection_model_.SetSelectedIndex(active_index_);
  }

  if (tab_strip_) {
    tab_strip_->RemoveTabAt(nullptr, index, was_active);
    if (active_index_.has_value() && IsValidIndex(active_index_.value())) {
      tab_strip_->SetSelection(selection_model_);
    }
  }
}

void FakeBaseTabStripController::MoveTabIntoGroup(
    int index,
    std::optional<tab_groups::TabGroupId> new_group) {
  bool group_exists = std::ranges::contains(tab_groups_, new_group);
  std::optional<tab_groups::TabGroupId> old_group = tab_groups_[index];

  tab_groups_[index] = new_group;

  if (old_group.has_value()) {
    const bool old_group_empty = !std::ranges::contains(tab_groups_, old_group);
    if (old_group_empty) {
      group_data_.erase(old_group.value());
    }
    if (tab_strip_) {
      tab_strip_->AddTabToGroup(std::nullopt, index);
      if (old_group_empty) {
        tab_strip_->OnGroupClosed(old_group.value());
      } else {
        tab_strip_->OnGroupContentsChanged(old_group.value());
      }
    }
  }
  if (tab_strip_ && new_group.has_value()) {
    if (!group_exists) {
      tab_strip_->OnGroupCreated(new_group.value());
    }
    tab_strip_->AddTabToGroup(new_group.value(), index);
    tab_strip_->OnGroupContentsChanged(new_group.value());
  }
}

ui::ListSelectionModel FakeBaseTabStripController::GetSelectionModel() const {
  return selection_model_;
}

int FakeBaseTabStripController::GetCount() const {
  return num_tabs_;
}

bool FakeBaseTabStripController::IsValidIndex(int index) const {
  return index >= 0 && index < num_tabs_;
}

bool FakeBaseTabStripController::IsActiveTab(int index) const {
  if (!IsValidIndex(index)) {
    return false;
  }
  return active_index_ == index;
}

std::optional<int> FakeBaseTabStripController::GetActiveIndex() const {
  return active_index_;
}

bool FakeBaseTabStripController::IsTabSelected(int index) const {
  return GetSelectionModel().IsSelected(index);
}

bool FakeBaseTabStripController::IsTabPinned(int index) const {
  return index < num_pinned_tabs_;
}

bool FakeBaseTabStripController::IsBrowserClosing() const {
  return false;
}

void FakeBaseTabStripController::SelectTab(int index, const ui::Event& event) {
  if (!IsValidIndex(index) || active_index_ == index) {
    return;
  }

  SetActiveIndex(index);
}

void FakeBaseTabStripController::RecordMetricsOnTabSelectionChange(
    std::optional<tab_groups::TabGroupId> group) {}

void FakeBaseTabStripController::ExtendSelectionTo(int index) {}

void FakeBaseTabStripController::ToggleSelected(int index) {}

void FakeBaseTabStripController::AddSelectionFromAnchorTo(int index) {}

void FakeBaseTabStripController::OnCloseTab(
    int index,
    CloseTabSource source,
    base::OnceCallback<void(CloseTabSource)> callback) {
  std::move(callback).Run(source);
  RemoveTab(index);
}

void FakeBaseTabStripController::ToggleTabAudioMute(int index) {}

void FakeBaseTabStripController::MoveTab(int from_index, int to_index) {
  std::optional<tab_groups::TabGroupId> prev_group = tab_groups_[from_index];
  tab_groups_.erase(tab_groups_.begin() + from_index);
  tab_groups_.insert(tab_groups_.begin() + to_index, prev_group);
  if (tab_strip_) {
    tab_strip_->MoveTab(from_index, to_index);
  }
}

void FakeBaseTabStripController::MoveGroup(const tab_groups::TabGroupId& group,
                                           int to_index) {
  const gfx::Range tabs_in_group = ListTabsInGroup(group);
  CHECK(!tabs_in_group.is_empty());
  const int start = tabs_in_group.start();
  const int length = tabs_in_group.length();
  if (to_index == start) {
    return;
  }
  CHECK_GE(to_index, 0);
  CHECK_LE(to_index + length, num_tabs_);

  std::vector<std::optional<tab_groups::TabGroupId>> moved(
      tab_groups_.begin() + start, tab_groups_.begin() + start + length);
  tab_groups_.erase(tab_groups_.begin() + start,
                    tab_groups_.begin() + start + length);
  tab_groups_.insert(tab_groups_.begin() + to_index, moved.begin(),
                     moved.end());

  if (tab_strip_) {
    if (to_index < start) {
      for (int i = 0; i < length; ++i) {
        tab_strip_->MoveTab(start + i, to_index + i);
      }
    } else {
      for (int i = length - 1; i >= 0; --i) {
        tab_strip_->MoveTab(start + i, to_index + i);
      }
    }
    tab_strip_->OnGroupMoved(group);
  }
}

void FakeBaseTabStripController::ToggleTabGroupCollapsedState(
    const tab_groups::TabGroupId group,
    ToggleTabGroupCollapsedStateOrigin origin) {
  const tab_groups::TabGroupVisualData old_data = GetGroupVisualData(group);
  group_data_[group] = tab_groups::TabGroupVisualData(
      old_data.title(), old_data.color(), !old_data.is_collapsed());
}

void FakeBaseTabStripController::ShowContextMenuForTab(
    Tab* tab,
    const gfx::Point& p,
    ui::mojom::MenuSourceType source_type) {}

int FakeBaseTabStripController::HasAvailableDragActions() const {
  return 0;
}

void FakeBaseTabStripController::OnDropIndexUpdate(std::optional<int> index,
                                                   bool drop_before) {}

void FakeBaseTabStripController::CreateNewTab(NewTabTypes context) {
  AddTab(num_tabs_, TabActive::kActive);
}

void FakeBaseTabStripController::OnStartedDragging() {}

void FakeBaseTabStripController::OnStoppedDragging() {}

void FakeBaseTabStripController::TabKeyboardFocusChangedTo(
    const tabs::TabInterface* tab) {}

std::u16string FakeBaseTabStripController::GetGroupTitle(
    const tab_groups::TabGroupId& group_id) const {
  return GetGroupVisualData(group_id).title();
}

std::u16string FakeBaseTabStripController::GetGroupContentString(
    const tab_groups::TabGroupId& group_id) const {
  return std::u16string();
}

tab_groups::TabGroupColorId FakeBaseTabStripController::GetGroupColorId(
    const tab_groups::TabGroupId& group_id) const {
  return GetGroupVisualData(group_id).color();
}

bool FakeBaseTabStripController::IsGroupCollapsed(
    const tab_groups::TabGroupId& group) const {
  return GetGroupVisualData(group).is_collapsed();
}

void FakeBaseTabStripController::SetVisualDataForGroup(
    const tab_groups::TabGroupId& group,
    const tab_groups::TabGroupVisualData& visual_data) {
  group_data_[group] = visual_data;
}

std::optional<int> FakeBaseTabStripController::GetFirstTabInGroup(
    const tab_groups::TabGroupId& group) const {
  for (size_t i = 0; i < tab_groups_.size(); ++i) {
    if (tab_groups_[i] == group) {
      return i;
    }
  }

  return std::nullopt;
}

gfx::Range FakeBaseTabStripController::ListTabsInGroup(
    const tab_groups::TabGroupId& group) const {
  int first_tab = -1;
  int last_tab = -1;
  for (size_t i = 0; i < tab_groups_.size(); i++) {
    if (tab_groups_[i] != group) {
      continue;
    }

    if (first_tab == -1) {
      first_tab = i;
      last_tab = i + 1;
      continue;
    }

    DCHECK_EQ(static_cast<int>(i), last_tab) << "group is not contiguous";
    last_tab = i + 1;
  }

  return first_tab > -1 ? gfx::Range(first_tab, last_tab) : gfx::Range();
}

void FakeBaseTabStripController::AddTabToGroup(
    int model_index,
    const tab_groups::TabGroupId& group) {
  MoveTabIntoGroup(model_index, group);
}

void FakeBaseTabStripController::RemoveTabFromGroup(int model_index) {
  MoveTabIntoGroup(model_index, std::nullopt);
}

std::u16string FakeBaseTabStripController::GetAccessibleTabName(
    const Tab* tab) const {
  return std::u16string();
}

// Returns a dummy TabGroup for the given ID. Note that in this fake
// controller, It is only used to satisfy interfaces and avoid crashes
// that query the group.
TabGroup* FakeBaseTabStripController::GetTabGroup(
    const tab_groups::TabGroupId& group_id) const {
  return dummy_group_collection_->GetTabGroup();
}

BrowserWindowInterface*
FakeBaseTabStripController::GetBrowserWindowInterface() {
  return nullptr;
}

std::optional<tab_groups::TabGroupId>
FakeBaseTabStripController::GetFocusedGroup() const {
  return focused_group_;
}

void FakeBaseTabStripController::SetFocusedGroupForTesting(
    const tab_groups::TabGroupId& group) {
  focused_group_ = group;
}

void FakeBaseTabStripController::ExitFocusMode(
    std::optional<TabGroupFocusExitReason> reason) {
  focused_group_ = std::nullopt;
}

void FakeBaseTabStripController::SetActiveIndex(int new_index) {
  CHECK(IsValidIndex(new_index), base::NotFatalUntil::M162);
  active_index_ = new_index;
  selection_model_.SetSelectedIndex(active_index_);
  if (tab_strip_) {
    tab_strip_->SetSelection(selection_model_);
  }
}

const tab_groups::TabGroupVisualData&
FakeBaseTabStripController::GetGroupVisualData(
    const tab_groups::TabGroupId& group_id) const {
  static const base::NoDestructor<tab_groups::TabGroupVisualData>
      kDefaultVisualData;
  auto it = group_data_.find(group_id);
  return it != group_data_.end() ? it->second : *kDefaultVisualData;
}
