// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_freezing_vote_coordinator.h"

#include "base/check.h"
#include "chrome/browser/ui/tabs/tab_freezing_vote_controller.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group.h"
#include "ui/gfx/range/range.h"

namespace tabs {

TabFreezingVoteCoordinator::TabFreezingVoteCoordinator(
    TabStripModel* tab_strip_model)
    : tab_strip_model_(tab_strip_model) {
  CHECK(tab_strip_model_);
  tab_strip_model_->AddObserver(this);
  for (tabs::TabInterface* tab : *tab_strip_model_) {
    UpdateTab(tab);
  }
}

TabFreezingVoteCoordinator::~TabFreezingVoteCoordinator() {
  if (tab_strip_model_) {
    tab_strip_model_->RemoveObserver(this);
  }
}

void TabFreezingVoteCoordinator::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  if (!tab_strip_model_) {
    return;
  }

  switch (change.type()) {
    case TabStripModelChange::kInserted:
      for (const auto& contents : change.GetInsert()->contents) {
        UpdateTab(contents.tab);
      }
      break;
    case TabStripModelChange::kRemoved:
      for (const auto& contents : change.GetRemove()->contents) {
        if (auto* controller = TabFreezingVoteController::From(contents.tab)) {
          controller->ClearFreezingVotes();
        }
      }
      break;
    case TabStripModelChange::kMoved:
    case TabStripModelChange::kReplaced:
    case TabStripModelChange::kSelectionOnly:
      break;
  }
}

void TabFreezingVoteCoordinator::OnTabPinnedStateChanged(tabs::TabHandle tab) {
  UpdateTab(tab.Get());
}

void TabFreezingVoteCoordinator::TabGroupedStateChanged(
    TabStripModel* tab_strip_model,
    std::optional<tab_groups::TabGroupId> old_group,
    std::optional<tab_groups::TabGroupId> new_group,
    tabs::TabHandle tab) {
  UpdateTab(tab.Get());
}

void TabFreezingVoteCoordinator::OnTabGroupChanged(
    const TabGroupChange& change) {
  if (change.type != TabGroupChange::kVisualsChanged || !tab_strip_model_) {
    return;
  }

  const TabGroupChange::VisualsChange* const visuals_delta =
      change.GetVisualsChange();
  if (visuals_delta && visuals_delta->old_visuals &&
      visuals_delta->new_visuals &&
      visuals_delta->old_visuals->is_collapsed() ==
          visuals_delta->new_visuals->is_collapsed()) {
    return;
  }

  const TabGroupModel* const group_model = tab_strip_model_->group_model();
  if (!group_model || !group_model->ContainsTabGroup(change.group)) {
    return;
  }

  const gfx::Range tabs_in_group =
      group_model->GetTabGroup(change.group)->ListTabs();
  for (size_t i = tabs_in_group.start(); i < tabs_in_group.end(); ++i) {
    if (auto* controller = TabFreezingVoteController::From(
            tab_strip_model_->GetTabAtIndex(static_cast<int>(i)))) {
      controller->UpdateCollapsedGroupFreezing(*tab_strip_model_);
    }
  }
}

void TabFreezingVoteCoordinator::OnTabGroupFocusChanged(
    std::optional<tab_groups::TabGroupId> new_focused_group_id,
    std::optional<tab_groups::TabGroupId> old_focused_group_id) {
  if (!tab_strip_model_ || !features::IsTabGroupsFocusFreezingEnabled()) {
    return;
  }

  for (tabs::TabInterface* tab : *tab_strip_model_) {
    if (auto* controller = TabFreezingVoteController::From(tab)) {
      controller->UpdateFocusModeFreezing(*tab_strip_model_);
    }
  }
}

void TabFreezingVoteCoordinator::OnTabStripModelDestroyed(
    TabStripModel* tab_strip_model) {
  if (tab_strip_model_ == tab_strip_model) {
    tab_strip_model_ = nullptr;
  }
}

void TabFreezingVoteCoordinator::UpdateTab(tabs::TabInterface* tab) {
  if (!tab_strip_model_) {
    return;
  }
  if (auto* controller = TabFreezingVoteController::From(tab)) {
    controller->UpdateFreezingVotes(*tab_strip_model_);
  }
}

}  // namespace tabs
