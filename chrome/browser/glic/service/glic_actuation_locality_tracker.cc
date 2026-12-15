// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/glic_actuation_locality_tracker.h"

#include <cstdint>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/glic/host/context/glic_focused_browser_manager.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/glic_ui_types.h"
#include "chrome/browser/profiles/profile.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/tabs/public/tab_interface.h"

namespace glic {

namespace {

using ActiveTaskMap = std::map<actor::TaskId, const actor::ActorTask*>;

tabs::TabInterface* ResolveLiveTabForTask(
    const actor::ActorTask& task,
    const base::flat_set<tabs::TabHandle>* excluded_tabs = nullptr) {
  const auto is_live_controlled_tab = [&](tabs::TabHandle handle) {
    if (handle == tabs::TabHandle::Null() ||
        !task.HasActorSurface(actor::ActorSurfaceHandle::From(handle))) {
      return false;
    }
    if (excluded_tabs && excluded_tabs->contains(handle)) {
      return false;
    }
    return handle.Get() != nullptr;
  };

  const tabs::TabHandle last_handle =
      task.GetLastActuatedActorSurface().GetTabHandle();
  if (is_live_controlled_tab(last_handle)) {
    return last_handle.Get();
  }

  tabs::TabHandle fallback_handle = tabs::TabHandle::Null();
  for (const actor::ActorSurfaceHandle actor_surface_handle :
       task.GetActorSurfaces()) {
    const tabs::TabHandle handle = actor_surface_handle.GetTabHandle();
    if (is_live_controlled_tab(handle) &&
        (fallback_handle == tabs::TabHandle::Null() ||
         handle.raw_value() > fallback_handle.raw_value())) {
      fallback_handle = handle;
    }
  }
  return fallback_handle != tabs::TabHandle::Null() ? fallback_handle.Get()
                                                    : nullptr;
}

tabs::TabInterface* FindActiveGeminiActuationTabInTasks(
    const ActiveTaskMap& active_tasks,
    std::string_view conversation_id,
    const base::flat_set<tabs::TabHandle>* excluded_tabs = nullptr) {
  if (conversation_id.empty()) {
    return nullptr;
  }

  // Multiple sequential turns in the same conversation share a root
  // `conversation_id`. Iterate in reverse `TaskId` order so the most recently
  // started non-completed Gemini `ActorTask` with a live tab wins if an earlier
  // turn's teardown is still in flight.
  for (const auto& [task_id, task] : std::views::reverse(active_tasks)) {
    const std::optional<std::string> task_conversation_id =
        GetGeminiConversationId(task->source_info());
    if (task_conversation_id != conversation_id) {
      continue;
    }
    if (tabs::TabInterface* tab = ResolveLiveTabForTask(*task, excluded_tabs)) {
      return tab;
    }
  }
  return nullptr;
}

ActiveTaskMap GetActiveTasksForProfile(Profile* profile) {
  if (!profile || profile->ShutdownStarted()) {
    return {};
  }
  if (auto* actor_service = actor::ActorKeyedService::Get(profile)) {
    return actor_service->GetActiveTasks();
  }
  return {};
}

}  // namespace

std::optional<std::string> GetGeminiConversationId(
    const actor::TaskSourceInfo& source_info) {
  if (source_info.conversation) {
    switch (source_info.conversation->provider) {
      case actor::TaskSourceInfo::Conversation::Provider::kGemini:
        if (!source_info.conversation->id.empty()) {
          return source_info.conversation->id;
        }
        return std::nullopt;
    }
    NOTREACHED();
  }
  // TODO(crbug.com/589839707): Remove once tasks are created via the
  // actuation transport and set `conversation` instead.
  if (source_info.type == actor::TaskSourceInfo::Client::kGlic &&
      source_info.id.has_value() && !source_info.id->empty()) {
    return *source_info.id;
  }
  return std::nullopt;
}

tabs::TabInterface* FindActiveGeminiActuationTab(
    Profile* profile,
    std::string_view conversation_id) {
  if (!profile || conversation_id.empty()) {
    return nullptr;
  }
  return FindActiveGeminiActuationTabInTasks(GetActiveTasksForProfile(profile),
                                             conversation_id);
}

GlicActuationLocalityTracker::GlicActuationLocalityTracker(
    Profile* profile,
    GlicInstanceImpl* instance,
    GlicFocusedBrowserManager* focused_browser_manager)
    : profile_(profile),
      instance_(instance),
      focused_browser_manager_(focused_browser_manager) {
  CHECK(instance_);
  conversation_id_ = instance_->conversation_id().value_or(std::string());
  instance_observation_.Observe(instance_);
  callbacks_.set_removal_callback(
      base::BindRepeating(&GlicActuationLocalityTracker::OnCallbackRemoved,
                          base::Unretained(this)));
}

GlicActuationLocalityTracker::~GlicActuationLocalityTracker() = default;

mojom::ActuationLocalityStatePtr GlicActuationLocalityTracker::GetCurrentState()
    const {
  if (last_emitted_state_) {
    return last_emitted_state_->Clone();
  }
  return ComputeLocalityState(ResolveActiveTab());
}

base::CallbackListSubscription
GlicActuationLocalityTracker::AddLocalityChangedCallback(
    LocalityChangedCallback callback) {
  if (!instance_) {
    return {};
  }
  const bool was_empty = callbacks_.empty();
  auto subscription = callbacks_.Add(std::move(callback));
  if (was_empty) {
    if (!conversation_id_.empty()) {
      EnsureActorSubscriptions();
    }
    UpdateFocusedBrowserSubscription();
    tabs::TabInterface* actuation_tab = ResolveActiveTab();
    UpdateTabSubscriptions(actuation_tab);
    last_emitted_state_ = ComputeLocalityState(actuation_tab);
  }
  return subscription;
}

void GlicActuationLocalityTracker::OnInstanceVisibilityChanged(
    const GlicInstance& instance) {
  if (!instance_) {
    return;
  }
  // Coalesce visibility transitions within the same task (e.g. `Detach()` and
  // `Attach()` clear `active_embedder_key_` before activating the target
  // embedder) so transient non-adjacent updates are not emitted.
  ScheduleRefresh();
}

void GlicActuationLocalityTracker::OnInstanceConversationRegistered(
    const GlicInstance& instance) {
  if (!instance_) {
    return;
  }
  conversation_id_ = instance_->conversation_id().value_or(std::string());
  if (callbacks_.empty()) {
    return;
  }
  if (!conversation_id_.empty()) {
    EnsureActorSubscriptions();
  }
  Refresh();
}

void GlicActuationLocalityTracker::OnInstanceDestroyed(
    GlicInstanceImpl* instance) {
  StopTracking();
  instance_observation_.Reset();
  focused_browser_manager_ = nullptr;
  instance_ = nullptr;
  profile_ = nullptr;
}

tabs::TabInterface* GlicActuationLocalityTracker::ResolveActiveTab() const {
  if (!instance_ || conversation_id_.empty()) {
    return nullptr;
  }
  return FindActiveGeminiActuationTabInTasks(GetActiveTasksForProfile(profile_),
                                             conversation_id_,
                                             &detaching_tab_handles_);
}

bool GlicActuationLocalityTracker::IsActiveInFloatyFocusedBrowser(
    const tabs::TabInterface& tab) const {
  if (!instance_ || !focused_browser_manager_ ||
      !instance_->IsActiveEmbedder(FloatingEmbedderKey{}) ||
      !tab.IsActivated()) {
    return false;
  }
  const BrowserWindowInterface* const tab_browser =
      tab.GetBrowserWindowInterface();
  return tab_browser &&
         tab_browser == focused_browser_manager_->GetFocusedBrowser();
}

mojom::ActuationLocalityStatePtr
GlicActuationLocalityTracker::ComputeLocalityState(
    tabs::TabInterface* actuation_tab) const {
  if (!actuation_tab || !instance_) {
    return mojom::ActuationLocalityState::NewNotLocal(std::monostate{});
  }

  const int32_t tab_id = actuation_tab->GetHandle().raw_value();
  // Adjacency holds iff either:
  // - the live WebUI embedder is currently active in the side panel on
  //   `actuation_tab` (true whether pinned or unpinned, and unaffected by OS
  //   window focus), or
  // - the live WebUI embedder is currently active in floating mode and
  //   `actuation_tab` is the active tab in the currently focused (visible,
  //   non-minimized) browser window.
  // Checking `IsActiveEmbedder()` directly avoids false adjacency when only an
  // inactive placeholder (`GlicInactiveSidePanelUi`, e.g. during `Hibernate()`,
  // deactivation, or `kPeek`) is showing on `actuation_tab` or while the live
  // panel is in another tab/window.
  const bool is_adjacent =
      instance_->IsActiveEmbedder(SidePanelEmbedderKey(*actuation_tab)) ||
      IsActiveInFloatyFocusedBrowser(*actuation_tab);

  return mojom::ActuationLocalityState::NewLocalTab(
      mojom::LocalActuationTab::New(is_adjacent, tab_id));
}

void GlicActuationLocalityTracker::EnsureActorSubscriptions() {
  if (!profile_ || profile_->ShutdownStarted() ||
      task_state_changed_subscription_) {
    return;
  }
  auto* actor_service = actor::ActorKeyedService::Get(profile_);
  if (!actor_service) {
    return;
  }
  task_state_changed_subscription_ = actor_service->AddTaskStateChangedCallback(
      base::BindRepeating(&GlicActuationLocalityTracker::OnActorTaskChanged,
                          base::Unretained(this)));
  task_surfaces_changed_subscription_ =
      actor_service->AddTaskSurfacesChangedCallback(
          base::BindRepeating(&GlicActuationLocalityTracker::OnActorTaskChanged,
                              base::Unretained(this)));
}

void GlicActuationLocalityTracker::UpdateFocusedBrowserSubscription() {
  const bool should_observe =
      focused_browser_manager_ && instance_ && !callbacks_.empty() &&
      task_state_changed_subscription_ &&
      instance_->IsActiveEmbedder(FloatingEmbedderKey{});
  if (!should_observe) {
    focused_browser_changed_subscription_ = {};
    return;
  }
  if (focused_browser_changed_subscription_) {
    return;
  }
  focused_browser_changed_subscription_ =
      focused_browser_manager_->AddFocusedBrowserChangedCallback(
          base::IgnoreArgs<BrowserWindowInterface*, BrowserWindowInterface*>(
              base::BindRepeating(
                  &GlicActuationLocalityTracker::ScheduleRefreshIfFloating,
                  base::Unretained(this))));
}

void GlicActuationLocalityTracker::StopTracking() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  refresh_scheduled_ = false;
  focused_browser_changed_subscription_ = {};
  task_state_changed_subscription_ = {};
  task_surfaces_changed_subscription_ = {};
  tab_will_detach_subscription_ = {};
  tab_did_insert_subscription_ = {};
  tab_did_activate_subscription_ = {};
  tab_will_deactivate_subscription_ = {};
  observed_tab_handle_ = tabs::TabHandle::Null();
  detaching_tab_handles_.clear();
  last_emitted_state_.reset();
}

void GlicActuationLocalityTracker::OnCallbackRemoved() {
  if (!callbacks_.empty()) {
    return;
  }
  StopTracking();
}

void GlicActuationLocalityTracker::OnActorTaskChanged(actor::ActorTask& task) {
  if (callbacks_.empty() || conversation_id_.empty()) {
    return;
  }
  const std::optional<std::string> task_conv =
      GetGeminiConversationId(task.source_info());
  if (task_conv != conversation_id_) {
    return;
  }
  Refresh();
}

void GlicActuationLocalityTracker::OnObservedTabWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  if (!tab || reason != tabs::TabInterface::DetachReason::kDelete) {
    return;
  }
  const tabs::TabHandle handle = tab->GetHandle();
  detaching_tab_handles_.insert(handle);
  // Defer `Refresh()` via `ScheduleRefresh()` so a closing active tab in Floaty
  // coalesces with `TabStripModel` activating the fallback tab in the same
  // task; FIFO task ordering keeps `handle` excluded until
  // `ClearDetachingTabAndRefresh()` runs afterward.
  ScheduleRefresh();
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&GlicActuationLocalityTracker::ClearDetachingTabAndRefresh,
                     weak_ptr_factory_.GetWeakPtr(), handle));
}

void GlicActuationLocalityTracker::OnObservedTabDidInsert(
    tabs::TabInterface* tab) {
  // Coalesce with same-task focus updates (e.g. `MoveTabsToWindowImpl()` fires
  // `DidInsert` and `DidActivate` before `Show()` focuses the target window).
  ScheduleRefresh();
}

void GlicActuationLocalityTracker::ClearDetachingTabAndRefresh(
    tabs::TabHandle tab_handle) {
  detaching_tab_handles_.erase(tab_handle);
  Refresh();
}

void GlicActuationLocalityTracker::ScheduleRefreshIfFloating() {
  if (!instance_ || !instance_->IsActiveEmbedder(FloatingEmbedderKey{})) {
    return;
  }
  // Defer `Refresh()` so `WillDeactivate` (which fires before `TabStripModel`
  // updates `IsActivated()`), `DidActivate`, and focused-browser updates
  // coalesce within the same task without emitting transient `OTHER_LOCAL_TAB`
  // updates on tab switches, closes, or cross-window moves.
  ScheduleRefresh();
}

void GlicActuationLocalityTracker::ScheduleRefresh() {
  if (callbacks_.empty() || refresh_scheduled_) {
    return;
  }
  refresh_scheduled_ = true;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&GlicActuationLocalityTracker::RunScheduledRefresh,
                     weak_ptr_factory_.GetWeakPtr()));
}

void GlicActuationLocalityTracker::RunScheduledRefresh() {
  refresh_scheduled_ = false;
  Refresh();
}

void GlicActuationLocalityTracker::Refresh() {
  if (callbacks_.empty() || !instance_) {
    return;
  }
  UpdateFocusedBrowserSubscription();
  tabs::TabInterface* actuation_tab = ResolveActiveTab();
  UpdateTabSubscriptions(actuation_tab);
  mojom::ActuationLocalityStatePtr next_state =
      ComputeLocalityState(actuation_tab);
  if (last_emitted_state_ && last_emitted_state_->Equals(*next_state)) {
    return;
  }
  last_emitted_state_ = next_state->Clone();
  callbacks_.Notify(*next_state);
}

void GlicActuationLocalityTracker::UpdateTabSubscriptions(
    tabs::TabInterface* tab) {
  const tabs::TabHandle next_handle =
      tab ? tab->GetHandle() : tabs::TabHandle::Null();
  if (observed_tab_handle_ == next_handle) {
    return;
  }
  observed_tab_handle_ = next_handle;
  tab_will_detach_subscription_ = {};
  tab_did_insert_subscription_ = {};
  tab_did_activate_subscription_ = {};
  tab_will_deactivate_subscription_ = {};
  if (!tab) {
    return;
  }
  tab_will_detach_subscription_ = tab->RegisterWillDetach(base::BindRepeating(
      &GlicActuationLocalityTracker::OnObservedTabWillDetach,
      base::Unretained(this)));
  tab_did_insert_subscription_ = tab->RegisterDidInsert(
      base::BindRepeating(&GlicActuationLocalityTracker::OnObservedTabDidInsert,
                          base::Unretained(this)));
  tab_did_activate_subscription_ = tab->RegisterDidActivate(
      base::IgnoreArgs<tabs::TabInterface*>(base::BindRepeating(
          &GlicActuationLocalityTracker::ScheduleRefreshIfFloating,
          base::Unretained(this))));
  tab_will_deactivate_subscription_ = tab->RegisterWillDeactivate(
      base::IgnoreArgs<tabs::TabInterface*>(base::BindRepeating(
          &GlicActuationLocalityTracker::ScheduleRefreshIfFloating,
          base::Unretained(this))));
}

}  // namespace glic
