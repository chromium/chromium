// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/glic_activity_manager_impl.h"

#include <algorithm>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/ui/actor_ui_state_manager.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/glic_conversation_util.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "components/actor/core/task_source_info.h"
#include "ui/base/l10n/l10n_util.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/notifications/glic_actor_task_notification_handler.h"
#endif

namespace glic {

using actor::ActorTask;
using TaskState = actor::ActorTask::State;
using TaskDuration = actor::ActorTask::TaskDuration;

namespace {

enum class ActivityPriority {
  kUnseenNeedsAttention,
  kSeenNeedsAttention,
  kInProgress,
  kUnseen,
  kDefault,
};

ActivityPriority GetActivityPriority(const GlicActivityItem& item) {
  if (!item.has_actor_task()) {
    if (!item.has_been_seen && item.state != GlicActivityState::kInProgress) {
      return ActivityPriority::kUnseenNeedsAttention;
    }
    if (item.state == GlicActivityState::kInProgress) {
      return ActivityPriority::kInProgress;
    }
    return ActivityPriority::kDefault;
  }

  if (item.state == GlicActivityState::kNeedsAttention) {
    return !item.has_been_seen ? ActivityPriority::kUnseenNeedsAttention
                               : ActivityPriority::kSeenNeedsAttention;
  }
  if (item.state == GlicActivityState::kInProgress) {
    return ActivityPriority::kInProgress;
  }
  return !item.has_been_seen ? ActivityPriority::kUnseen
                             : ActivityPriority::kDefault;
}

}  // namespace

// static
bool GlicActivityManager::IsEnabled(Profile* profile) {
  return GetGlicProviderSpec(profile).SupportsFeature(
      GlicFeature::kActivityHub);
}

// static
GlicActivityManager* GlicActivityManager::Get(Profile* profile) {
  if (!IsEnabled(profile)) {
    return nullptr;
  }
  auto* glic_service = GlicKeyedService::Get(profile);
  return glic_service ? &glic_service->activity_manager() : nullptr;
}

GlicActivityManagerImpl::GlicActivityManagerImpl(
    Profile* profile,
    GlicInstanceCoordinatorImpl& instance_coordinator)
    : profile_(profile),
      requires_explicit_conversation_status_(
          GetGlicProviderSpec(profile).RequiresExplicitConversationStatus()) {
  CHECK(IsEnabled(profile_));
  for (GlicInstanceImpl* instance : instance_coordinator.GetInstances()) {
    OnInstanceCreated(instance);
  }
  instance_created_subscription_ =
      instance_coordinator.AddInstanceCreatedCallback(base::BindRepeating(
          &GlicActivityManagerImpl::OnInstanceCreated, base::Unretained(this)));
  if (auto* ui_state_manager = actor::ui::ActorUiStateManager::Get(profile_)) {
    actor_subscriptions_.push_back(
        ui_state_manager->RegisterActorTaskStateChange(base::BindRepeating(
            &GlicActivityManagerImpl::OnActorTaskStateUpdate,
            base::Unretained(this))));
    actor_subscriptions_.push_back(ui_state_manager->RegisterActorTaskStopped(
        base::BindRepeating(&GlicActivityManagerImpl::OnActorTaskStateUpdate,
                            base::Unretained(this))));
    actor_subscriptions_.push_back(ui_state_manager->RegisterActorTaskRemoved(
        base::BindRepeating(&GlicActivityManagerImpl::OnActorTaskRemoved,
                            base::Unretained(this))));
  }
}

GlicActivityManagerImpl::~GlicActivityManagerImpl() = default;

const absl::flat_hash_map<GlicActivityKey, GlicActivityItem>&
GlicActivityManagerImpl::activities() const {
  return activities_;
}

const GlicActivityItem* GlicActivityManagerImpl::GetActivityForTask(
    actor::TaskId task_id) const {
  auto map_it = task_to_activity_key_.find(task_id);
  if (map_it == task_to_activity_key_.end()) {
    return nullptr;
  }
  auto act_it = activities_.find(map_it->second);
  return act_it != activities_.end() ? &act_it->second : nullptr;
}

void GlicActivityManagerImpl::OnInstanceActivityStateChanged(
    const GlicInstance& instance,
    GlicActivityState state,
    std::optional<std::string> preview_snippet) {
  auto& instance_state = instance_activity_states_[instance.id()];
  instance_state.state = state;
  instance_state.preview_snippet = std::move(preview_snippet);

  std::optional<std::string> conv_id = instance.conversation_id();
  if (!conv_id) {
    return;
  }
  OnConversationActivityStateChanged(
      *conv_id, {.state = state,
                 .title = instance.conversation_title(),
                 .preview_snippet = instance_state.preview_snippet,
                 .is_currently_visible = instance.IsShowing()});
  if (instance.IsShowing() && state != GlicActivityState::kInProgress) {
    instance_activity_states_.erase(instance.id());
  }
}

void GlicActivityManagerImpl::OnInstanceVisibilityChanged(
    const GlicInstance& instance) {
  std::optional<std::string> conv_id = instance.conversation_id();
  auto it = instance_activity_states_.find(instance.id());
  if (instance.IsShowing()) {
    if (it != instance_activity_states_.end() &&
        it->second.state != GlicActivityState::kInProgress) {
      instance_activity_states_.erase(it);
    }
    if (conv_id) {
      MarkActivitySeen(
          GlicActivityKey{GlicActivityType::kConversationResponse, *conv_id});
    }
    return;
  }

  if (conv_id && it != instance_activity_states_.end() &&
      it->second.state == GlicActivityState::kInProgress) {
    OnConversationActivityStateChanged(
        *conv_id, {.state = it->second.state,
                   .title = instance.conversation_title(),
                   .preview_snippet = it->second.preview_snippet});
  }
}

void GlicActivityManagerImpl::OnInstanceConversationRegistered(
    const GlicInstance& instance) {
  std::optional<std::string> conv_id = instance.conversation_id();
  if (!conv_id) {
    return;
  }
  const bool tasks_migrated = MigrateStandaloneTasksToConversations();
  std::string title = instance.conversation_title();
  GlicActivityKey key{GlicActivityType::kConversationResponse, *conv_id};
  if (activities_.contains(key)) {
    OnConversationTitleUpdated(*conv_id, title);
    if (tasks_migrated) {
      UpdateTaskNudge(/*show_bubble=*/false, /*force_notify=*/true);
    }
    return;
  }
  auto it = instance_activity_states_.find(instance.id());
  if (it != instance_activity_states_.end()) {
    OnConversationActivityStateChanged(
        *conv_id, {.state = it->second.state,
                   .title = title,
                   .preview_snippet = it->second.preview_snippet,
                   .is_currently_visible = instance.IsShowing()});
    if (instance.IsShowing() &&
        it->second.state != GlicActivityState::kInProgress) {
      instance_activity_states_.erase(it);
    }
    return;
  }
  if (!ShouldTrackInstance(instance)) {
    if (tasks_migrated) {
      UpdateTaskNudge(/*show_bubble=*/false, /*force_notify=*/true);
    }
    return;
  }
  OnConversationActivityStateChanged(*conv_id,
                                     {.state = GlicActivityState::kIdle,
                                      .title = title,
                                      .is_currently_visible = true});
}

void GlicActivityManagerImpl::DetachTerminalActorTaskForConversation(
    const GlicInstance& instance) {
  if (auto conv_id = instance.conversation_id(); conv_id && !conv_id->empty()) {
    GlicActivityKey key{GlicActivityType::kConversationResponse, *conv_id};
    if (auto it = activities_.find(key);
        it != activities_.end() && it->second.task_id.has_value() &&
        (it->second.state == GlicActivityState::kCompleted ||
         it->second.state == GlicActivityState::kFailed)) {
      const actor::TaskId stale_task_id = *it->second.task_id;
      task_to_activity_key_.erase(stale_task_id);
      CleanupActorTaskTracking(stale_task_id);
      detached_task_ids_.insert(stale_task_id);
      it->second.task_id.reset();
    }
  }
}

void GlicActivityManagerImpl::OnInstanceConversationStatusChanged(
    const GlicInstance& instance,
    const mojom::ConversationStatus& status) {
  instances_with_explicit_status_.insert(instance.id());
  switch (status.which()) {
    case mojom::ConversationStatus::Tag::kIdle:
      ResetInstanceActivityToIdle(instance);
      break;
    case mojom::ConversationStatus::Tag::kResponding:
      DetachTerminalActorTaskForConversation(instance);
      OnInstanceActivityStateChanged(instance, GlicActivityState::kInProgress,
                                     std::nullopt);
      break;
    case mojom::ConversationStatus::Tag::kNeedsAttention:
      SyncActiveActorTaskForConversation(instance);
      OnInstanceActivityStateChanged(
          instance, GlicActivityState::kNeedsAttention, std::nullopt);
      break;
    case mojom::ConversationStatus::Tag::kResponseReady:
      SyncActiveActorTaskForConversation(instance);
      OnInstanceActivityStateChanged(instance, GlicActivityState::kCompleted,
                                     std::nullopt);
      break;
    case mojom::ConversationStatus::Tag::kError:
      SyncActiveActorTaskForConversation(instance);
      OnInstanceActivityStateChanged(instance, GlicActivityState::kFailed,
                                     std::nullopt);
      break;
  }
}

bool GlicActivityManagerImpl::ShouldTrackInstance(
    const GlicInstance& instance) const {
  return !requires_explicit_conversation_status_ ||
         instances_with_explicit_status_.contains(instance.id());
}

bool GlicActivityManagerImpl::ShouldTrackLegacyResponseCallbacks(
    const GlicInstance& instance) const {
  return !requires_explicit_conversation_status_ &&
         !instances_with_explicit_status_.contains(instance.id());
}

void GlicActivityManagerImpl::OnInstanceResponseStarted(
    const GlicInstance& instance) {
  if (!ShouldTrackLegacyResponseCallbacks(instance)) {
    return;
  }
  DetachTerminalActorTaskForConversation(instance);
  OnInstanceActivityStateChanged(instance, GlicActivityState::kInProgress,
                                 std::nullopt);
}

void GlicActivityManagerImpl::OnInstanceResponseStopped(
    const GlicInstance& instance,
    mojom::ResponseStopCause cause) {
  if (!ShouldTrackLegacyResponseCallbacks(instance)) {
    return;
  }
  // Sync any active actor task for this conversation before recording the
  // response stop. ActorUiStateManager debounces state changes (e.g., an
  // elicitation moving a task into kWaitingOnUser) by 500ms, so without this
  // sync an immediate onResponseStopped() would transiently or permanently
  // show "Response ready" instead of "Needs attention".
  SyncActiveActorTaskForConversation(instance);
  switch (cause) {
    case mojom::ResponseStopCause::kUnknown:
      OnInstanceActivityStateChanged(instance, GlicActivityState::kCompleted,
                                     std::nullopt);
      break;
    case mojom::ResponseStopCause::kUser:
      ResetInstanceActivityToIdle(instance);
      break;
    case mojom::ResponseStopCause::kOther:
      OnInstanceActivityStateChanged(instance, GlicActivityState::kFailed,
                                     std::nullopt);
      break;
  }
}

void GlicActivityManagerImpl::OnInstanceWebClientCleared(
    const GlicInstance& instance) {
  instances_with_explicit_status_.erase(instance.id());
  instance_activity_states_.erase(instance.id());
  std::optional<std::string> conv_id = instance.conversation_id();
  if (!conv_id) {
    return;
  }
  const GlicActivityKey key{GlicActivityType::kConversationResponse, *conv_id};
  if (auto it = activities_.find(key);
      it != activities_.end() &&
      it->second.state == GlicActivityState::kInProgress) {
    ResetInstanceActivityToIdle(instance);
  }
}

void GlicActivityManagerImpl::OnInstanceTabAddedToTask(
    const GlicInstance& /*instance*/,
    actor::TaskId task_id) {
  OnTabAddedToTask(task_id);
}

void GlicActivityManagerImpl::ResetInstanceActivityToIdle(
    const GlicInstance& instance) {
  instance_activity_states_.erase(instance.id());
  std::optional<std::string> conv_id = instance.conversation_id();
  if (!conv_id) {
    return;
  }
  OnConversationActivityStateChanged(*conv_id,
                                     {.state = GlicActivityState::kIdle,
                                      .title = instance.conversation_title(),
                                      .is_currently_visible = true});
}

void GlicActivityManagerImpl::ClearInstanceActivity(
    const GlicInstance& instance) {
  instances_with_explicit_status_.erase(instance.id());
  instance_activity_states_.erase(instance.id());
  if (auto conv_id = instance.conversation_id()) {
    OnConversationDestroyed(*conv_id);
  }
}

void GlicActivityManagerImpl::OnInstanceDestroyed(GlicInstanceImpl* instance) {
  if (instance_observations_.IsObservingSource(instance)) {
    instance_observations_.RemoveObservation(instance);
  }
  ClearInstanceActivity(*instance);
}

void GlicActivityManagerImpl::OnInstanceCreated(GlicInstanceImpl* instance) {
  if (!instance_observations_.IsObservingSource(instance)) {
    instance_observations_.AddObservation(instance);
  }
  if (instance->conversation_id().has_value()) {
    OnInstanceConversationRegistered(*instance);
  }
}

void GlicActivityManagerImpl::OnConversationActivityStateChanged(
    const std::string& conversation_id,
    GlicConversationActivityUpdate update) {
  if (conversation_id.empty()) {
    return;
  }
  GlicActivityKey key{GlicActivityType::kConversationResponse, conversation_id};

  auto [it, inserted] = activities_.try_emplace(key, key, update.state);
  auto& item = it->second;
  item.conversation_id = conversation_id;
  if (update.title.has_value()) {
    conversation_titles_[conversation_id] = base::UTF8ToUTF16(*update.title);
  }

  // While an actor task is attached to this conversation, the task drives the
  // unified activity's state, subtitle, icon, and seen status. Only keep the
  // conversation title in sync as a fallback.
  if (item.has_actor_task()) {
    if (update.title.has_value()) {
      PopulateActivityItemDetails(item);
    }
    return;
  }

  const GlicActivityState prev_state = item.state;
  const bool prev_has_been_seen = item.has_been_seen;
  item.state = update.state;
  item.timestamp = base::Time::Now();
  if (update.title.has_value()) {
    item.title = conversation_titles_[conversation_id];
  } else if (item.title.empty()) {
    if (auto title_it = conversation_titles_.find(conversation_id);
        title_it != conversation_titles_.end()) {
      item.title = title_it->second;
    }
  }
  if (update.preview_snippet.has_value()) {
    item.subtitle = base::UTF8ToUTF16(*update.preview_snippet);
  } else if (update.state == GlicActivityState::kInProgress ||
             update.state == GlicActivityState::kCompleted ||
             update.state == GlicActivityState::kFailed ||
             update.state == GlicActivityState::kIdle) {
    item.subtitle.clear();
  }

  item.has_been_seen =
      update.is_currently_visible || update.state == GlicActivityState::kIdle;
  if (!item.has_been_seen &&
      (update.state == GlicActivityState::kNeedsAttention ||
       update.state == GlicActivityState::kCompleted ||
       update.state == GlicActivityState::kFailed)) {
    activity_alert_callback_list_.Notify(
        ActivityInterruptionLevel::kPassiveNudge);
  } else {
    activity_alert_callback_list_.Notify(ActivityInterruptionLevel::kSilent);
  }

  PopulateActivityItemDetails(item);

  const bool visibility_affecting_change =
      inserted || prev_state != item.state ||
      prev_has_been_seen != item.has_been_seen;
  UpdateTaskNudge(/*show_bubble=*/false,
                  /*force_notify=*/visibility_affecting_change);
}

void GlicActivityManagerImpl::OnConversationTitleUpdated(
    const std::string& conversation_id,
    std::string_view title) {
  GlicActivityKey key{GlicActivityType::kConversationResponse, conversation_id};
  auto it = activities_.find(key);
  if (it != activities_.end()) {
    std::u16string title_u16 = base::UTF8ToUTF16(title);
    conversation_titles_[conversation_id] = title_u16;
    if (it->second.has_actor_task()) {
      PopulateActivityItemDetails(it->second);
    } else {
      it->second.title = std::move(title_u16);
    }
    activity_alert_callback_list_.Notify(ActivityInterruptionLevel::kSilent);
  }
}

void GlicActivityManagerImpl::OnConversationDestroyed(
    const std::string& conversation_id) {
  conversation_titles_.erase(conversation_id);
  GlicActivityKey key{GlicActivityType::kConversationResponse, conversation_id};
  if (auto it = activities_.find(key); it != activities_.end()) {
    if (it->second.task_id.has_value()) {
      const actor::TaskId attached_task_id = *it->second.task_id;
      task_to_activity_key_.erase(attached_task_id);
      CleanupActorTaskTracking(attached_task_id);
    }
    activities_.erase(it);
    activity_alert_callback_list_.Notify(ActivityInterruptionLevel::kSilent);
  }
  UpdateTaskNudge(/*show_bubble=*/false, /*force_notify=*/false);
}

void GlicActivityManagerImpl::RefreshActivities() {
  MigrateStandaloneTasksToConversations();
  for (auto& [key, item] : activities_) {
    PopulateActivityItemDetails(item);
  }
}

std::vector<const GlicActivityItem*>
GlicActivityManagerImpl::GetSortedActivities() const {
  std::vector<const GlicActivityItem*> sorted_items;
  sorted_items.reserve(activities_.size());
  for (const auto& [key, item] : activities_) {
    sorted_items.push_back(&item);
  }

  std::sort(sorted_items.begin(), sorted_items.end(),
            [](const GlicActivityItem* a, const GlicActivityItem* b) {
              ActivityPriority prio_a = GetActivityPriority(*a);
              ActivityPriority prio_b = GetActivityPriority(*b);
              const bool a_is_plain_conv = !a->has_actor_task();
              const bool b_is_plain_conv = !b->has_actor_task();
              return std::tie(prio_a, a_is_plain_conv, a->task_id,
                              a->has_been_seen, b->timestamp, a->key.id) <
                     std::tie(prio_b, b_is_plain_conv, b->task_id,
                              b->has_been_seen, a->timestamp, b->key.id);
            });

  return sorted_items;
}

GlicActivityNudgeState GlicActivityManagerImpl::GetCurrentActivityNudgeState()
    const {
  GlicActivityNudgeState state;
  size_t needs_attention_count = 0;
  size_t complete_tasks_count = 0;
  size_t response_ready_count = 0;

  for (const auto& [key, item] : activities_) {
    if (!item.has_been_seen) {
      if (item.state == GlicActivityState::kNeedsAttention) {
        needs_attention_count++;
      } else if (item.state == GlicActivityState::kCompleted ||
                 item.state == GlicActivityState::kFailed) {
        if (item.has_actor_task()) {
          complete_tasks_count++;
        } else {
          response_ready_count++;
        }
      }
    }
  }

  state.has_attention_badge = needs_attention_count > 0;

  if (needs_attention_count > 0) {
    state.text = GlicActivityNudgeState::Text::kNeedsAttention;
    state.count = needs_attention_count;
  } else if (complete_tasks_count > 0) {
    state.text = GlicActivityNudgeState::Text::kCompleteTasks;
    state.count = complete_tasks_count;
  } else if (response_ready_count > 0) {
    state.text = GlicActivityNudgeState::Text::kResponseReady;
    state.count = response_ready_count;
  } else {
    state.text = GlicActivityNudgeState::Text::kDefault;
    state.count = 0;
  }

  return state;
}

size_t GlicActivityManagerImpl::GetNumUnseenActivities() const {
  size_t count = 0;
  for (const auto& [key, item] : activities_) {
    if (!item.has_been_seen &&
        (item.state == GlicActivityState::kCompleted ||
         item.state == GlicActivityState::kNeedsAttention ||
         item.state == GlicActivityState::kFailed)) {
      count++;
    }
  }
  return count;
}

bool GlicActivityManagerImpl::HasUnseenOrInProgressActivities() const {
  for (const auto& [key, item] : activities_) {
    if (!item.has_been_seen || item.state == GlicActivityState::kInProgress) {
      return true;
    }
  }
  return false;
}

base::CallbackListSubscription
GlicActivityManagerImpl::RegisterActivityNudgeStateChange(
    ActivityNudgeChangeCallback callback) {
  return activity_nudge_state_change_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription
GlicActivityManagerImpl::RegisterActivityAlertCallback(
    ActivityAlertCallback callback) {
  return activity_alert_callback_list_.Add(std::move(callback));
}

void GlicActivityManagerImpl::MarkActivitySeen(const GlicActivityKey& key) {
  auto it = activities_.find(key);
  if (it == activities_.end()) {
    return;
  }
  bool was_unseen = !std::exchange(it->second.has_been_seen, true);
  PopulateActivityItemDetails(it->second);
  if (was_unseen) {
    activity_alert_callback_list_.Notify(ActivityInterruptionLevel::kSilent);
  }
  UpdateTaskNudge(/*show_bubble=*/false, /*force_notify=*/was_unseen);
}

void GlicActivityManagerImpl::MarkActivitySeen(actor::TaskId task_id) {
  if (auto it = task_to_activity_key_.find(task_id);
      it != task_to_activity_key_.end()) {
    MarkActivitySeen(it->second);
  }
}

void GlicActivityManagerImpl::OnTabAddedToTask(actor::TaskId task_id) {
  OnActorTaskStateUpdate(task_id);
}

void GlicActivityManagerImpl::UpdateTaskNudge(bool show_bubble,
                                              bool force_notify) {
  GlicActivityNudgeState old_state = current_activity_nudge_state_;
  current_activity_nudge_state_ = GetCurrentActivityNudgeState();

  const size_t current_size = activities_.size();
  const bool state_changed = (old_state != current_activity_nudge_state_);
  const bool size_changed = (last_notified_activity_count_ != current_size);

  if (state_changed || show_bubble || size_changed || force_notify) {
    last_notified_activity_count_ = current_size;
    activity_nudge_state_change_callback_list_.Notify(
        show_bubble, current_activity_nudge_state_);
  }
}

std::optional<std::string> GlicActivityManagerImpl::GetTaskConversationId(
    actor::TaskId task_id) const {
  if (auto* ui_state_manager = actor::ui::ActorUiStateManager::Get(profile_)) {
    if (auto source_info = ui_state_manager->GetActorTaskSourceInfo(task_id)) {
      if (auto conv_id = GetGeminiConversationId(*source_info)) {
        return std::string(*conv_id);
      }
    }
  }
  if (auto* instance_coordinator = GlicInstanceCoordinator::Get(profile_)) {
    if (GlicInstance* instance =
            instance_coordinator->GetInstanceForTaskId(task_id.value())) {
      if (auto conv_id = instance->conversation_id();
          conv_id && !conv_id->empty()) {
        return conv_id;
      }
    }
  }
  return std::nullopt;
}

void GlicActivityManagerImpl::CleanupActorTaskTracking(actor::TaskId task_id) {
  tasks_notified_of_start_.erase(task_id);
  last_actor_task_states_.erase(task_id);
#if !BUILDFLAG(IS_ANDROID)
  GlicActorTaskNotificationHandler::Close(profile_, task_id);
#endif
}

bool GlicActivityManagerImpl::DetachOrEraseActorTask(actor::TaskId task_id) {
  CleanupActorTaskTracking(task_id);
  auto map_it = task_to_activity_key_.find(task_id);
  if (map_it == task_to_activity_key_.end()) {
    return false;
  }
  const GlicActivityKey key = map_it->second;
  task_to_activity_key_.erase(map_it);

  auto act_it = activities_.find(key);
  if (act_it == activities_.end()) {
    return false;
  }
  if (key.type == GlicActivityType::kActorTask) {
    activities_.erase(act_it);
    return true;
  }
  if (act_it->second.task_id != task_id) {
    return false;
  }
  // Detach the task while preserving the owning conversation activity.
  auto& item = act_it->second;
  item.task_id.reset();
  item.state = GlicActivityState::kIdle;
  item.has_been_seen = true;
  item.has_tab = true;
  item.is_enabled = true;
  item.subtitle.clear();
  if (auto title_it = conversation_titles_.find(key.id);
      title_it != conversation_titles_.end()) {
    item.title = title_it->second;
  } else {
    item.title.clear();
  }
  PopulateActivityItemDetails(item);
  return true;
}

bool GlicActivityManagerImpl::MigrateStandaloneTasksToConversations() {
  std::vector<std::pair<actor::TaskId, std::string>> to_migrate;
  for (const auto& [task_id, key] : task_to_activity_key_) {
    if (key.type != GlicActivityType::kActorTask) {
      continue;
    }
    if (auto conv_id = GetTaskConversationId(task_id)) {
      to_migrate.emplace_back(task_id, std::move(*conv_id));
    }
  }
  if (to_migrate.empty()) {
    return false;
  }

  for (const auto& [task_id, conv_id] : to_migrate) {
    const GlicActivityKey old_key{GlicActivityType::kActorTask,
                                  base::NumberToString(task_id.value())};
    auto old_it = activities_.find(old_key);
    if (old_it == activities_.end()) {
      task_to_activity_key_.erase(task_id);
      continue;
    }
    GlicActivityItem standalone_item = std::move(old_it->second);
    activities_.erase(old_it);

    const GlicActivityKey conv_key{GlicActivityType::kConversationResponse,
                                   conv_id};
    auto [conv_it, inserted] =
        activities_.try_emplace(conv_key, conv_key, standalone_item.state);
    auto& conv_item = conv_it->second;
    conv_item.conversation_id = conv_id;

    if (conv_item.task_id.has_value() && *conv_item.task_id > task_id) {
      // Conversation already owns a newer task; discard the stale standalone
      // entry.
      task_to_activity_key_.erase(task_id);
      CleanupActorTaskTracking(task_id);
      detached_task_ids_.insert(task_id);
      continue;
    }
    if (conv_item.task_id.has_value() && *conv_item.task_id < task_id) {
      const actor::TaskId older_task_id = *conv_item.task_id;
      task_to_activity_key_.erase(older_task_id);
      CleanupActorTaskTracking(older_task_id);
      detached_task_ids_.insert(older_task_id);
    }

    conv_item.task_id = task_id;
    conv_item.state = standalone_item.state;
    conv_item.has_been_seen = standalone_item.has_been_seen;
    conv_item.timestamp = standalone_item.timestamp;
    task_to_activity_key_.insert_or_assign(task_id, conv_key);
    PopulateActivityItemDetails(conv_item);
  }
  return true;
}

void GlicActivityManagerImpl::SyncActiveActorTaskForConversation(
    const GlicInstance& instance) {
  auto* ui_state_manager = actor::ui::ActorUiStateManager::Get(profile_);
  if (!ui_state_manager) {
    return;
  }

  auto conv_id = instance.conversation_id();
  if (!conv_id || conv_id->empty()) {
    return;
  }

  const std::vector<actor::TaskId> active_task_ids =
      ui_state_manager->GetActiveTaskIds();
  for (actor::TaskId task_id : std::views::reverse(active_task_ids)) {
    if (ui_state_manager->GetActorTaskState(task_id) ==
        actor::ActorTask::State::kCreated) {
      continue;
    }
    std::optional<actor::TaskSourceInfo> source_info =
        ui_state_manager->GetActorTaskSourceInfo(task_id);
    if (source_info && GetGeminiConversationId(*source_info) == *conv_id) {
      OnActorTaskStateUpdate(task_id);
      return;
    }
  }
}

void GlicActivityManagerImpl::Shutdown() {
  instance_created_subscription_ = {};
  instance_observations_.RemoveAllObservations();
  actor_subscriptions_.clear();
  instances_with_explicit_status_.clear();
  instance_activity_states_.clear();
  conversation_titles_.clear();
  tasks_notified_of_start_.clear();
  last_actor_task_states_.clear();
  detached_task_ids_.clear();
  task_to_activity_key_.clear();
  activities_.clear();
}

void GlicActivityManagerImpl::OnActorTaskStateUpdate(actor::TaskId task_id) {
  auto* ui_state_manager = actor::ui::ActorUiStateManager::Get(profile_);
  if (!ui_state_manager) {
    return;
  }

  const auto state = ui_state_manager->GetActorTaskState(task_id);
  if (!state.has_value() ||
      state.value() == actor::ActorTask::State::kCancelled) {
    detached_task_ids_.erase(task_id);
    const bool changed = DetachOrEraseActorTask(task_id);
    if (changed) {
      activity_alert_callback_list_.Notify(ActivityInterruptionLevel::kSilent);
    }
    UpdateTaskNudge(/*show_bubble=*/false, /*force_notify=*/changed);
    return;
  }

  if (detached_task_ids_.contains(task_id)) {
    return;
  }

  glic::mojom::FeatureMode feature_mode =
      ui_state_manager->GetFeatureMode(task_id);
  bool is_active_universal_cart_task =
      IsActiveUniversalCartTask(state.value(), feature_mode);
  bool is_active_task = IsActiveExperimentalTask(state.value(), feature_mode) ||
                        is_active_universal_cart_task ||
                        IsActivePasswordChangeTask(state.value(), feature_mode);

  if (is_active_universal_cart_task) {
    auto task_tab = ui_state_manager->GetLastActedOnTab(task_id);
    bool has_tab = task_tab && *task_tab;
    if (!has_tab) {
      return;
    }
  }

  const auto duration = ui_state_manager->GetDuration(task_id);
  bool requires_processing =
      RequiresTaskProcessing(state.value(), feature_mode);

  std::optional<std::string> conv_id = GetTaskConversationId(task_id);
  if (!conv_id.has_value()) {
    if (auto map_it = task_to_activity_key_.find(task_id);
        map_it != task_to_activity_key_.end() &&
        map_it->second.type == GlicActivityType::kConversationResponse) {
      conv_id = map_it->second.id;
    }
  }

  const GlicActivityKey key =
      conv_id.has_value()
          ? GlicActivityKey{GlicActivityType::kConversationResponse, *conv_id}
          : GlicActivityKey{GlicActivityType::kActorTask,
                            base::NumberToString(task_id.value())};

  // If this task was previously tracked as a standalone entry before its
  // conversation ID was known, migrate it cleanly into the conversation entry.
  bool migrated_from_standalone = false;
  if (auto old_map_it = task_to_activity_key_.find(task_id);
      old_map_it != task_to_activity_key_.end() && old_map_it->second != key) {
    activities_.erase(old_map_it->second);
    task_to_activity_key_.erase(old_map_it);
    migrated_from_standalone = true;
  }

  std::optional<GlicActivityState> activity_state;
  if (RequiresAttention(state.value())) {
    activity_state = GlicActivityState::kNeedsAttention;
  } else if (state.value() == actor::ActorTask::State::kFinished) {
    activity_state = GlicActivityState::kCompleted;
  } else if (state.value() == actor::ActorTask::State::kFailed) {
    activity_state = GlicActivityState::kFailed;
  } else if (state.value() == actor::ActorTask::State::kPausedByUser) {
    activity_state = GlicActivityState::kPaused;
  } else if (state.value() == actor::ActorTask::State::kCreated ||
             state.value() == actor::ActorTask::State::kActing ||
             state.value() == actor::ActorTask::State::kReflecting) {
    activity_state = GlicActivityState::kInProgress;
  }

  bool actor_state_changed = false;
  bool force_notify = migrated_from_standalone;
  if (activity_state.has_value()) {
    auto [it, inserted] = activities_.try_emplace(key, key, *activity_state);
    auto& item = it->second;
    if (item.task_id.has_value() && *item.task_id != task_id) {
      if (*item.task_id > task_id) {
        // Ignore stale updates for an older actuation in the same conversation.
        CleanupActorTaskTracking(task_id);
        detached_task_ids_.insert(task_id);
        if (migrated_from_standalone) {
          activity_alert_callback_list_.Notify(
              ActivityInterruptionLevel::kSilent);
          UpdateTaskNudge(/*show_bubble=*/false, /*force_notify=*/true);
        }
        return;
      }
      const actor::TaskId older_task_id = *item.task_id;
      task_to_activity_key_.erase(older_task_id);
      CleanupActorTaskTracking(older_task_id);
      detached_task_ids_.insert(older_task_id);
      force_notify = true;
    }

    const bool newly_attached = (item.task_id != task_id);
    auto prev_state_it = last_actor_task_states_.find(task_id);
    actor_state_changed = prev_state_it == last_actor_task_states_.end() ||
                          prev_state_it->second != state.value();
    last_actor_task_states_[task_id] = state.value();

    item.task_id = task_id;
    if (conv_id.has_value()) {
      item.conversation_id = conv_id;
    }
    task_to_activity_key_.insert_or_assign(task_id, key);
    item.state = *activity_state;
    item.timestamp = base::Time::Now();
    if (inserted || newly_attached || actor_state_changed ||
        !requires_processing) {
      item.has_been_seen = !requires_processing;
    }
    force_notify |= inserted || newly_attached;
    PopulateActivityItemDetails(item);
  } else {
    force_notify |= DetachOrEraseActorTask(task_id);
  }

  if (is_active_task) {
    if (tasks_notified_of_start_.insert(task_id).second) {
      activity_alert_callback_list_.Notify(
          ActivityInterruptionLevel::kDelayedTaskStart);
#if !BUILDFLAG(IS_ANDROID)
      if (IsActiveExperimentalTask(state.value(), feature_mode)) {
        GlicActorTaskNotificationHandler::MaybeShow(profile_, task_id);
      }
#endif
    }
  } else {
#if !BUILDFLAG(IS_ANDROID)
    if (feature_mode == glic::mojom::FeatureMode::kExperimentalTriggering) {
      GlicActorTaskNotificationHandler::Close(profile_, task_id);
    }
#endif
    if (RequiresAttention(state.value()) ||
        ShouldShowBubble(state.value(), duration, feature_mode)) {
      activity_alert_callback_list_.Notify(
          ActivityInterruptionLevel::kPassiveNudge);
    }
  }

  const bool show_bubble =
      actor_state_changed && requires_processing &&
      ShouldShowBubble(state.value(), duration, feature_mode);
  UpdateTaskNudge(show_bubble, force_notify);
}

void GlicActivityManagerImpl::PopulateActivityItemDetails(
    GlicActivityItem& item) {
  if (item.has_actor_task()) {
    PopulateActorTaskItemDetails(*item.task_id, item);
  } else {
    if (item.has_been_seen && item.state != GlicActivityState::kInProgress) {
      item.subtitle.clear();
    }
    item.icon =
        (!item.has_been_seen && item.state == GlicActivityState::kCompleted)
            ? GlicActivityIcon::kTaskSpark
            : GlicActivityIcon::kChatSpark;
  }
}

void GlicActivityManagerImpl::PopulateActorTaskItemDetails(
    actor::TaskId task_id,
    GlicActivityItem& item) {
  auto* ui_state_manager = actor::ui::ActorUiStateManager::Get(profile_);
  if (!ui_state_manager) {
    return;
  }
  auto task_state = ui_state_manager->GetActorTaskState(task_id);
  if (!task_state.has_value()) {
    return;
  }
  auto feature_mode = ui_state_manager->GetFeatureMode(task_id);
  auto task_title = ui_state_manager->GetActorTaskTitle(task_id);
  auto task_tab = ui_state_manager->GetLastActedOnTab(task_id);
  auto task_interrupt_reason =
      ui_state_manager->GetActorTaskInterruptReason(task_id);

  if (!item.conversation_id.has_value()) {
    item.conversation_id = GetTaskConversationId(task_id);
  }

  bool has_tab = task_tab.has_value() && task_tab.value() != nullptr;
  if (!has_tab && IsActiveExperimentalTask(*task_state, feature_mode)) {
    has_tab = true;
  }
  // A task interrupted for a first-turn elicitation (e.g., confirmation or
  // clarification before any tab has been actuated) is still actionable via
  // its live Glic conversation and must not be shown as "Tab closed".
  if (!has_tab && RequiresAttention(*task_state) &&
      item.conversation_id.has_value()) {
    if (auto* instance_coordinator = GlicInstanceCoordinator::Get(profile_);
        instance_coordinator &&
        instance_coordinator->IsConversationPresent(*item.conversation_id)) {
      has_tab = true;
    }
  }
  item.has_tab = has_tab;

  const bool is_acting_or_reflecting = (*task_state == TaskState::kActing ||
                                        *task_state == TaskState::kReflecting);
  const bool is_processed_tab_closed =
      !is_acting_or_reflecting && !has_tab && item.has_been_seen;
  item.is_enabled = !is_processed_tab_closed;

  const bool show_consent_override =
      (has_tab || is_acting_or_reflecting) && RequiresAttention(*task_state) &&
      task_interrupt_reason ==
          ActorTask::InterruptReason::kWaitingForExperimentalTriggeringConsent;

  if (show_consent_override) {
    item.title =
        l10n_util::GetStringUTF16(IDS_GLIC_TASK_WAITING_FOR_CONSENT_TITLE);
  } else if (task_title.has_value() && !task_title->empty()) {
    item.title = base::UTF8ToUTF16(*task_title);
  } else if (item.conversation_id.has_value()) {
    auto title_it = conversation_titles_.find(*item.conversation_id);
    if (title_it != conversation_titles_.end() && !title_it->second.empty()) {
      item.title = title_it->second;
    } else if (task_title.has_value()) {
      item.title = base::UTF8ToUTF16(*task_title);
    }
  } else if (task_title.has_value()) {
    item.title = base::UTF8ToUTF16(*task_title);
  }

  if (show_consent_override) {
    item.subtitle =
        l10n_util::GetStringUTF16(IDS_GLIC_TASK_WAITING_FOR_CONSENT_SUBTITLE);
  } else if (!has_tab && !is_acting_or_reflecting) {
    item.subtitle = l10n_util::GetStringUTF16(
        IDS_ACTOR_TASK_LIST_BUBBLE_ROW_TAB_CLOSED_SUBTITLE);
  } else if (RequiresAttention(*task_state)) {
    item.subtitle = l10n_util::GetStringUTF16(
        IDS_ACTOR_TASK_LIST_BUBBLE_ROW_CHECK_TASK_SUBTITLE);
  } else if (*task_state == TaskState::kFinished) {
    item.subtitle = l10n_util::GetStringUTF16(
        feature_mode == glic::mojom::FeatureMode::kExperimentalTriggering
            ? IDS_EXPERIMENTAL_TRIGGERING_TASK_LIST_BUBBLE_ROW_COMPLETED_TASK_SUBTITLE
            : IDS_ACTOR_TASK_LIST_BUBBLE_ROW_COMPLETED_TASK_SUBTITLE);
  } else if (*task_state == TaskState::kFailed) {
    item.subtitle = l10n_util::GetStringUTF16(
        IDS_ACTOR_TASK_LIST_BUBBLE_ROW_FAILED_TASK_SUBTITLE);
  } else if (*task_state == TaskState::kPausedByUser) {
    item.subtitle = l10n_util::GetStringUTF16(
        IDS_ACTOR_TASK_LIST_BUBBLE_ROW_PAUSED_TASK_SUBTITLE);
  } else {
    item.subtitle = l10n_util::GetStringUTF16(
        IDS_ACTOR_TASK_LIST_BUBBLE_ROW_ACTING_TASK_SUBTITLE);
  }

  if (RequiresAttention(*task_state)) {
    item.icon = GlicActivityIcon::kHourglass;
  } else if (*task_state == TaskState::kFinished) {
    item.icon = GlicActivityIcon::kTaskSpark;
  } else {
    item.icon = GlicActivityIcon::kAutoBrowse;
  }
}

void GlicActivityManagerImpl::OnActorTaskRemoved(actor::TaskId task_id) {
  detached_task_ids_.erase(task_id);
  const bool changed = DetachOrEraseActorTask(task_id);
  if (changed) {
    activity_alert_callback_list_.Notify(ActivityInterruptionLevel::kSilent);
  }
  UpdateTaskNudge(/*show_bubble=*/false, /*force_notify=*/changed);
}

// static
bool GlicActivityManagerImpl::RequiresAttention(TaskState state) {
  return state == TaskState::kPausedByActor ||
         state == TaskState::kWaitingOnUser;
}

// static
bool GlicActivityManagerImpl::RequiresTaskProcessing(
    TaskState state,
    glic::mojom::FeatureMode feature_mode) {
  if (ShouldSuppressNotification(feature_mode, state)) {
    return false;
  }
  return GlicActivityManagerImpl::RequiresAttention(state) ||
         state == TaskState::kFinished || state == TaskState::kFailed ||
         IsActiveExperimentalTask(state, feature_mode) ||
         IsActiveUniversalCartTask(state, feature_mode) ||
         IsActivePasswordChangeTask(state, feature_mode);
}

// static
bool GlicActivityManagerImpl::ShouldSuppressNotification(
    glic::mojom::FeatureMode feature_mode,
    TaskState state) {
  return base::FeatureList::IsEnabled(
             features::kGlicExperimentalTriggeringSuppressDoneNotification) &&
         feature_mode == glic::mojom::FeatureMode::kExperimentalTriggering &&
         (state == TaskState::kFinished || state == TaskState::kFailed);
}

// static
bool GlicActivityManagerImpl::IsActiveExperimentalTask(
    TaskState state,
    glic::mojom::FeatureMode feature_mode) {
  return feature_mode == glic::mojom::FeatureMode::kExperimentalTriggering &&
         (state == TaskState::kActing || state == TaskState::kReflecting);
}

// static
bool GlicActivityManagerImpl::IsActiveUniversalCartTask(
    TaskState state,
    glic::mojom::FeatureMode feature_mode) {
  return feature_mode == glic::mojom::FeatureMode::kUniversalCart &&
         (state == TaskState::kActing || state == TaskState::kReflecting);
}

// static
bool GlicActivityManagerImpl::IsActivePasswordChangeTask(
    TaskState state,
    glic::mojom::FeatureMode feature_mode) {
  return feature_mode == glic::mojom::FeatureMode::kPasswordChange &&
         (state == TaskState::kActing || state == TaskState::kReflecting);
}

// static
bool GlicActivityManagerImpl::ShouldShowBubble(
    TaskState state,
    TaskDuration duration,
    glic::mojom::FeatureMode feature_mode) {
  if (GlicActivityManagerImpl::RequiresAttention(state)) {
    return true;
  }
  if (ShouldSuppressNotification(feature_mode, state)) {
    return false;
  }
  return (state == TaskState::kFinished || state == TaskState::kFailed) &&
         duration != ActorTask::TaskDuration::kTransient;
}

}  // namespace glic
