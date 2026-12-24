// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_sustained_page_mode_manager.h"

#import <algorithm>

#import "base/functional/function_ref.h"
#import "base/notreached.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/sustained_page_mode.h"
#import "ios/web/public/web_state.h"

namespace actor {

namespace {

// Returns whether the configured entry timing allows reloads on backgrounding.
bool ShouldEnterOnBackground() {
  switch (GetActorSustainedPageModeEntryTiming()) {
    case ActorSustainedPageModeEntryTiming::kOnSceneBackground:
      return true;
    case ActorSustainedPageModeEntryTiming::kNever:
      return false;
  }
  NOTREACHED();
}

// Returns whether the task may reload its tabs in `state`.
bool CanReloadInTaskState(ActorTaskState state) {
  switch (state) {
    case ActorTaskState::kInit:
    case ActorTaskState::kActing:
    case ActorTaskState::kReflecting:
      return true;
    case ActorTaskState::kPausedByActor:  // Direct handoff to the user.
    case ActorTaskState::kPausedByUser:
    case ActorTaskState::kWaitingOnUser:
    case ActorTaskState::kCancelled:
    case ActorTaskState::kFinished:
    case ActorTaskState::kFailed:
      return false;
  }
  NOTREACHED();
}

// Returns whether `web_state` is currently loading or has an uncommitted
// pending navigation item.
bool IsLoadingOrHasPendingItem(const web::WebState& web_state) {
  if (web_state.IsLoading()) {
    return true;
  }

  const web::NavigationManager* navigation_manager =
      web_state.GetNavigationManager();

  return navigation_manager && navigation_manager->GetPendingItem();
}

// Returns whether the last committed item of `web_state` reports POST data.
// TODO(crbug.com/587358758): Before enabling background entry, make
// `HasPostData()` reflect the committed HTTP method (crrev.com/c/8861313).
// Missing, streamed or large form bodies are not cached and can look like GETs.
bool IsCurrentItemPost(const web::WebState& web_state) {
  const web::NavigationManager* navigation_manager =
      web_state.GetNavigationManager();
  if (!navigation_manager) {
    return false;
  }

  const web::NavigationItem* item = navigation_manager->GetLastCommittedItem();

  return item && item->HasPostData();
}

// Requests `kActive` for a live controlled tab and returns whether it reloaded.
bool MaybeReloadOnBackground(web::WebState& web_state) {
  // Storing `kActive` on an unrealized tab could affect a later visit after
  // the task has released it.
  const bool can_replace_web_view =
      web_state.IsRealized() && !web_state.HasOpener() &&
      !IsLoadingOrHasPendingItem(web_state) && !IsCurrentItemPost(web_state);
  if (!can_replace_web_view) {
    return false;
  }

  // `WebState` checks device support at the point of use.
  return web_state.SetSustainedPageMode(web::SustainedPageMode::kActive);
}

}  // namespace

ActorSustainedPageModeManager::ActorSustainedPageModeManager(Delegate& delegate)
    : delegate_(delegate) {}

ActorSustainedPageModeManager::~ActorSustainedPageModeManager() = default;

void ActorSustainedPageModeManager::OnProfileEnteredBackground(
    const std::vector<base::WeakPtr<web::WebState>>& web_states,
    TaskBackgroundStatusQuery get_status) {
  // Avoid activating the field trial for tasks without live controlled tabs.
  const bool has_live_tab = std::ranges::any_of(
      web_states,
      [this](const auto& tab) { return IsLiveControlledTab(tab.get()); });
  const bool should_enter = has_live_tab && ShouldEnterOnBackground();
  if (!should_enter) {
    return;
  }

  // Both replacing a web view and handling a reload may tear down this task
  // or release another tab from the snapshot.
  const base::WeakPtr<ActorSustainedPageModeManager> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  for (const auto& tab : web_states) {
    const bool can_continue =
        weak_this && get_status() == TaskBackgroundStatus::kBackground &&
        CanReloadInTaskState(delegate_->GetTaskState());
    if (!can_continue) {
      return;
    }
    const bool did_reload =
        IsLiveControlledTab(tab.get()) && MaybeReloadOnBackground(*tab);
    // Foregrounding cannot undo a reload. A stopping task, however, must not
    // restart an observation while it waits for asynchronous teardown.
    const bool can_notify = did_reload && weak_this &&
                            get_status() != TaskBackgroundStatus::kInactive &&
                            IsLiveControlledTab(tab.get());
    if (can_notify) {
      delegate_->OnControlledWebStateReloaded(tab.get());
    }
  }
}

#pragma mark - Private

bool ActorSustainedPageModeManager::IsLiveControlledTab(
    web::WebState* web_state) const {
  return web_state && !web_state->IsBeingDestroyed() &&
         delegate_->IsControllingWebState(web_state);
}

}  // namespace actor
