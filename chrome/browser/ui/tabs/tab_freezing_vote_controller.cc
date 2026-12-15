// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_freezing_vote_controller.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/notreached.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "components/performance_manager/public/freezing/freezing.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"

namespace tabs {

namespace {

base::ScopedClosureRunner CreateDefaultFreezingVote(
    content::WebContents* web_contents) {
  if (!web_contents ||
      !performance_manager::PerformanceManager::IsAvailable() ||
      !performance_manager::PerformanceManager::
          GetPrimaryPageNodeForWebContents(web_contents)) {
    return base::ScopedClosureRunner();
  }
  auto vote = std::make_unique<performance_manager::freezing::FreezingVote>(
      web_contents);
  return base::ScopedClosureRunner(
      base::DoNothingWithBoundArgs(std::move(vote)));
}

}  // namespace

DEFINE_USER_DATA(TabFreezingVoteController);

TabFreezingVoteController::TabFreezingVoteController(
    TabInterface& tab,
    CreateVoteCallback create_vote_callback)
    : tab_(tab),
      create_vote_callback_(
          create_vote_callback
              ? std::move(create_vote_callback)
              : base::BindRepeating(&CreateDefaultFreezingVote)),
      scoped_unowned_user_data_(tab.GetUnownedUserDataHost(), *this) {
  tab_subscriptions_.push_back(tab_->RegisterWillDetach(base::BindRepeating(
      &TabFreezingVoteController::OnWillDetach, base::Unretained(this))));
  tab_subscriptions_.push_back(tab_->RegisterDidInsert(base::BindRepeating(
      &TabFreezingVoteController::OnDidInsert, base::Unretained(this))));
  tab_subscriptions_.push_back(tab_->RegisterWillDiscardContents(
      base::BindRepeating(&TabFreezingVoteController::OnWillDiscardContents,
                          base::Unretained(this))));
}

TabFreezingVoteController::~TabFreezingVoteController() = default;

// static
TabFreezingVoteController* TabFreezingVoteController::From(TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

// static
const TabFreezingVoteController* TabFreezingVoteController::From(
    const TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

bool TabFreezingVoteController::HasFreezingVote(
    FreezingVoteReason reason) const {
  switch (reason) {
    case FreezingVoteReason::kCollapsedGroup:
      return static_cast<bool>(collapsed_freezing_vote_);
    case FreezingVoteReason::kFocusedGroup:
      return static_cast<bool>(focus_mode_freezing_vote_);
  }
  NOTREACHED();
}

bool TabFreezingVoteController::HasFreezingVote() const {
  return static_cast<bool>(collapsed_freezing_vote_) ||
         static_cast<bool>(focus_mode_freezing_vote_);
}

void TabFreezingVoteController::UpdateCollapsedGroupFreezing(
    const TabStripModel& model) {
  if (is_detaching_ || !model.ContainsTab(&tab_.get())) {
    ReleaseFreezingVote(FreezingVoteReason::kCollapsedGroup);
    return;
  }

  const std::optional<tab_groups::TabGroupId> group_id = tab_->GetGroup();
  const TabGroupModel* const group_model = model.group_model();
  const TabGroup* const group =
      (group_id.has_value() && group_model &&
       group_model->ContainsTabGroup(group_id.value()))
          ? group_model->GetTabGroup(group_id.value())
          : nullptr;

  if (group && group->visual_data() && group->visual_data()->is_collapsed()) {
    CreateFreezingVote(FreezingVoteReason::kCollapsedGroup,
                       tab_->GetContents());
  } else {
    ReleaseFreezingVote(FreezingVoteReason::kCollapsedGroup);
  }
}

void TabFreezingVoteController::UpdateFocusModeFreezing(
    const TabStripModel& model) {
  if (!features::IsTabGroupsFocusFreezingEnabled() || is_detaching_ ||
      !model.ContainsTab(&tab_.get())) {
    ReleaseFreezingVote(FreezingVoteReason::kFocusedGroup);
    return;
  }

  const std::optional<tab_groups::TabGroupId> focused_group =
      model.GetFocusedGroup();
  if (focused_group.has_value() && !tab_->IsPinned() &&
      tab_->GetGroup() != focused_group.value()) {
    CreateFreezingVote(FreezingVoteReason::kFocusedGroup, tab_->GetContents());
  } else {
    ReleaseFreezingVote(FreezingVoteReason::kFocusedGroup);
  }
}

void TabFreezingVoteController::UpdateFreezingVotes(
    const TabStripModel& model) {
  UpdateCollapsedGroupFreezing(model);
  UpdateFocusModeFreezing(model);
}

void TabFreezingVoteController::ClearFreezingVotes() {
  ReleaseFreezingVote(FreezingVoteReason::kCollapsedGroup);
  ReleaseFreezingVote(FreezingVoteReason::kFocusedGroup);
}

void TabFreezingVoteController::CreateFreezingVote(
    FreezingVoteReason reason,
    content::WebContents* contents) {
  base::ScopedClosureRunner& vote = GetFreezingVote(reason);
  if (!vote && contents) {
    vote = create_vote_callback_.Run(contents);
  }
}

void TabFreezingVoteController::ReleaseFreezingVote(FreezingVoteReason reason) {
  GetFreezingVote(reason).RunAndReset();
}

base::ScopedClosureRunner& TabFreezingVoteController::GetFreezingVote(
    FreezingVoteReason reason) {
  switch (reason) {
    case FreezingVoteReason::kCollapsedGroup:
      return collapsed_freezing_vote_;
    case FreezingVoteReason::kFocusedGroup:
      return focus_mode_freezing_vote_;
  }
  NOTREACHED();
}

void TabFreezingVoteController::OnWillDetach(
    TabInterface* tab,
    TabInterface::DetachReason reason) {
  is_detaching_ = true;
  ClearFreezingVotes();
}

void TabFreezingVoteController::OnDidInsert(TabInterface* tab) {
  is_detaching_ = false;
}

void TabFreezingVoteController::OnWillDiscardContents(
    TabInterface* tab,
    content::WebContents* old_contents,
    content::WebContents* new_contents) {
  const bool had_collapsed_vote = static_cast<bool>(collapsed_freezing_vote_);
  const bool had_focus_vote = static_cast<bool>(focus_mode_freezing_vote_);
  ClearFreezingVotes();
  if (had_collapsed_vote) {
    CreateFreezingVote(FreezingVoteReason::kCollapsedGroup, new_contents);
  }
  if (had_focus_vote) {
    CreateFreezingVote(FreezingVoteReason::kFocusedGroup, new_contents);
  }
}

}  // namespace tabs
