// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/launchpad/launchpad_service.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/containers/extend.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/wall_clock_timer.h"
#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_passkeys.h"
#include "chrome/browser/launchpad/features.h"
#include "chrome/browser/launchpad/launchpad_task.h"
#include "chrome/browser/launchpad/prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "components/personal_context/core/context_memory_error.h"
#include "components/personal_context/core/personal_context_service.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/personal_context/proto/context_memory_service.pb.h"
#include "components/personal_context/proto/features/auto_todos.pb.h"
#include "components/personal_context/proto/features/common_data.pb.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/persistent_repeating_timer.h"
#include "net/base/backoff_entry.h"
#include "url/gurl.h"

namespace launchpad {

namespace {

std::optional<GURL> ParseHttpOrHttpsUrl(std::string_view spec) {
  GURL url(spec);
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    return std::nullopt;
  }
  return url;
}

std::optional<GURL> ExtractGmailUrl(
    const personal_context::proto::GmailReference& gmail) {
  if (std::optional<GURL> url =
          ParseHttpOrHttpsUrl(gmail.message_urls().desktop_web_url())) {
    return url;
  }
  return ParseHttpOrHttpsUrl(gmail.message_url());
}

base::Time ProtoTimestampToTime(
    const personal_context::proto::Timestamp& timestamp) {
  // Bounds from `google.protobuf.Timestamp`:
  // 0001-01-01T00:00:00Z to 9999-12-31T23:59:59.999999999Z.
  static constexpr int64_t kMinTimestampSeconds = -62135596800;
  static constexpr int64_t kMaxTimestampSeconds = 253402300799;
  static constexpr int32_t kMaxTimestampNanos = 999'999'999;

  if (timestamp.seconds() < kMinTimestampSeconds ||
      timestamp.seconds() > kMaxTimestampSeconds || timestamp.nanos() < 0 ||
      timestamp.nanos() > kMaxTimestampNanos) {
    return base::Time();
  }
  if (timestamp.seconds() == 0 && timestamp.nanos() == 0) {
    return base::Time();
  }
  return base::Time::UnixEpoch() + base::Seconds(timestamp.seconds()) +
         base::Nanoseconds(timestamp.nanos());
}

std::optional<base::Time> ExtractLastGenerationTime(
    const personal_context::proto::AutoTodosResponse& response) {
  if (!response.has_last_generation_time()) {
    return std::nullopt;
  }
  const base::Time timestamp =
      ProtoTimestampToTime(response.last_generation_time());
  // Reject null, max, and pre-Windows-epoch timestamps, which
  // `TasksGenerationMetadata` Mojom traits reject and WebUI time conversion
  // treats as absent.
  if (!IsValidTimestamp(timestamp)) {
    return std::nullopt;
  }
  return timestamp;
}

LaunchpadTask::Status ToLaunchpadTaskStatus(
    personal_context::proto::AutoTodoItem::Status status) {
  switch (status) {
    case personal_context::proto::AutoTodoItem::STATUS_COMPLETED:
      return LaunchpadTask::Status::kCompleted;
    case personal_context::proto::AutoTodoItem::STATUS_DISMISSED:
      return LaunchpadTask::Status::kDismissed;
    case personal_context::proto::AutoTodoItem::STATUS_UNSPECIFIED:
    case personal_context::proto::AutoTodoItem::STATUS_ACTIVE:
    default:
      return LaunchpadTask::Status::kActive;
  }
}

personal_context::proto::AutoTodoItem::Status ToAutoTodoItemStatus(
    LaunchpadTask::Status status) {
  switch (status) {
    case LaunchpadTask::Status::kActive:
      return personal_context::proto::AutoTodoItem::STATUS_ACTIVE;
    case LaunchpadTask::Status::kCompleted:
      return personal_context::proto::AutoTodoItem::STATUS_COMPLETED;
    case LaunchpadTask::Status::kDismissed:
      return personal_context::proto::AutoTodoItem::STATUS_DISMISSED;
  }
  NOTREACHED();
}

std::optional<SourceReference> ParseSourceReference(
    const personal_context::proto::SourceReference& ref) {
  if (ref.has_gmail()) {
    if (std::optional<GURL> url = ExtractGmailUrl(ref.gmail())) {
      return GmailReference{
          .url = *std::move(url),
          .subject = std::string(ref.gmail().subject()),
      };
    }
    return std::nullopt;
  }
  if (ref.has_chrome_history_entry()) {
    const personal_context::proto::ChromeHistoryEntry& history_proto =
        ref.chrome_history_entry();
    if (std::optional<GURL> url = ParseHttpOrHttpsUrl(history_proto.url())) {
      ChromeHistoryEntry history_entry{
          .url = *std::move(url),
          .title = std::string(history_proto.title()),
      };
      if (history_proto.has_visit_timestamp()) {
        history_entry.visit_timestamp =
            ProtoTimestampToTime(history_proto.visit_timestamp());
      }
      return history_entry;
    }
  }
  return std::nullopt;
}

std::optional<LaunchpadAction> ParseLaunchpadAction(
    const personal_context::proto::AutoTodoItem::Action& action_proto) {
  std::string label(
      base::TrimWhitespaceASCII(action_proto.label(), base::TRIM_ALL));

  switch (action_proto.action_case()) {
    case personal_context::proto::AutoTodoItem::Action::kHumanAction: {
      std::optional<GURL> url =
          ParseHttpOrHttpsUrl(action_proto.human_action().target_url());
      if (!url.has_value()) {
        return std::nullopt;
      }
      return LaunchpadAction{
          .label = std::move(label),
          .payload = HumanAction{.target_url = *std::move(url)},
      };
    }
    case personal_context::proto::AutoTodoItem::Action::kViewReferencesAction: {
      std::vector<SourceReference> references;
      for (const personal_context::proto::SourceReference& ref :
           action_proto.view_references_action().references()) {
        if (std::optional<SourceReference> parsed = ParseSourceReference(ref)) {
          references.push_back(*std::move(parsed));
        }
      }
      if (references.empty()) {
        return std::nullopt;
      }
      return LaunchpadAction{
          .label = std::move(label),
          .payload = ViewReferencesAction{.references = std::move(references)},
      };
    }
    case personal_context::proto::AutoTodoItem::Action::kBrowserTaskAction: {
      std::optional<GURL> url =
          ParseHttpOrHttpsUrl(action_proto.browser_task_action().target_url());
      std::string_view prompt = base::TrimWhitespaceASCII(
          action_proto.browser_task_action().action_prompt(), base::TRIM_ALL);
      if (!url.has_value() || prompt.empty()) {
        return std::nullopt;
      }
      return LaunchpadAction{
          .label = std::move(label),
          .payload =
              BrowserTaskAction{
                  .target_url = *std::move(url),
                  .action_prompt = std::string(prompt),
              },
      };
    }
    case personal_context::proto::AutoTodoItem::Action::ACTION_NOT_SET:
      return std::nullopt;
  }
}

std::optional<TaskDeadline> ParseTaskDeadline(
    const personal_context::proto::AutoTodoItem::Deadline& deadline_proto) {
  switch (deadline_proto.deadline_case()) {
    case personal_context::proto::AutoTodoItem::Deadline::kDate: {
      DeadlineDate date{
          .year = deadline_proto.date().year(),
          .month = deadline_proto.date().month(),
          .day = deadline_proto.date().day(),
      };
      if (!IsValidDeadlineDate(date)) {
        return std::nullopt;
      }
      return date;
    }
    case personal_context::proto::AutoTodoItem::Deadline::kTime: {
      base::Time time = ProtoTimestampToTime(deadline_proto.time());
      if (!IsValidTimestamp(time)) {
        return std::nullopt;
      }
      return time;
    }
    case personal_context::proto::AutoTodoItem::Deadline::DEADLINE_NOT_SET:
      return std::nullopt;
  }
}

LaunchpadTask ToLaunchpadTask(
    const personal_context::proto::AutoTodoItem& todo) {
  if (todo.id().empty()) {
    return {};
  }

  LaunchpadTask task;
  task.id = todo.id();
  task.title = todo.title();
  task.description = todo.description();
  task.importance_score = todo.importance_score();
  task.status = ToLaunchpadTaskStatus(todo.status());

  for (const personal_context::proto::SourceReference& ref :
       todo.source_references()) {
    if (std::optional<SourceReference> parsed = ParseSourceReference(ref)) {
      task.source_references.push_back(*std::move(parsed));
    }
  }
  for (const personal_context::proto::AutoTodoItem::Action& action_proto :
       todo.actions()) {
    if (std::optional<LaunchpadAction> parsed =
            ParseLaunchpadAction(action_proto)) {
      task.actions.push_back(*std::move(parsed));
    }
  }
  if (todo.has_deadline()) {
    task.deadline = ParseTaskDeadline(todo.deadline());
  }
  for (int raw_surface : todo.target_surfaces()) {
    switch (raw_surface) {
      case personal_context::proto::AutoTodoItem::SURFACE_NTP:
        task.target_surfaces.push_back(TaskSurface::kNtp);
        break;
      case personal_context::proto::AutoTodoItem::SURFACE_CONTEXT_HUB:
        task.target_surfaces.push_back(TaskSurface::kContextHub);
        break;
      case personal_context::proto::AutoTodoItem::SURFACE_UNSPECIFIED:
        break;
      default:
        // Preserve unknown surface restrictions so `target_surfaces` remains
        // non-empty and `FilterTasksForSurface` fails closed on known surfaces.
        task.target_surfaces.push_back(TaskSurface::kUnknown);
        break;
    }
  }
  return task;
}

void FetchAutoTodos(
    personal_context::PersonalContextService& personal_context_service,
    personal_context::proto::AutoTodosRequest::FetchMode mode,
    personal_context::FetchContextCallback callback,
    std::optional<base::TimeDelta> request_timeout = std::nullopt) {
  personal_context::proto::AutoTodosRequest request_metadata;
  request_metadata.set_fetch_mode(mode);
  personal_context::ContextMemoryRequestOptions options;
  options.request_timeout = request_timeout;
  personal_context_service.FetchContext(
      personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
      request_metadata, options, std::move(callback));
}

void RunCallbacks(base::WeakPtr<LaunchpadService> weak_service,
                  std::vector<TasksStore::OperationCallback> callbacks,
                  bool success) {
  for (auto& callback : callbacks) {
    if (!weak_service) {
      return;
    }
    std::move(callback).Run(success);
  }
}
}  // namespace

void LaunchpadService::RunFilteredTaskCallback(
    TasksStore::GetAllTasksCallback callback,
    std::vector<LaunchpadTask> tasks) {
  FilterExpiredTasks(tasks, base::Time::Now());
  std::move(callback).Run(std::move(tasks));
}

void LaunchpadService::RunFetchCallbacks(
    std::vector<TasksStore::GetAllTasksCallback> callbacks,
    std::vector<LaunchpadTask> result) {
  base::WeakPtr<LaunchpadService> weak_this = weak_factory_.GetWeakPtr();
  FilterExpiredTasks(result, base::Time::Now());
  for (auto& callback : callbacks) {
    if (!weak_this) {
      return;
    }
    std::move(callback).Run(result);
  }
}

LaunchpadService::InFlightTaskMutation::InFlightTaskMutation(
    LaunchpadTask::Status confirmed_status,
    uint64_t task_set_epoch)
    : confirmed_status(confirmed_status),
      task_set_epoch(task_set_epoch),
      active_task_set_epoch(task_set_epoch) {}

LaunchpadService::InFlightTaskMutation::InFlightTaskMutation(
    InFlightTaskMutation&&) noexcept = default;

LaunchpadService::InFlightTaskMutation&
LaunchpadService::InFlightTaskMutation::operator=(
    InFlightTaskMutation&&) noexcept = default;

LaunchpadService::InFlightTaskMutation::~InFlightTaskMutation() = default;

LaunchpadService::LaunchpadService(
    Profile* profile,
    personal_context::PersonalContextService* personal_context_service,
    signin::IdentityManager* identity_manager)
    : profile_(CHECK_DEREF(profile)),
      personal_context_service_(CHECK_DEREF(personal_context_service)),
      identity_manager_(CHECK_DEREF(identity_manager)),
      task_feedback_cache_(features::kMaxTaskFeedbackCacheSize.Get()),
      background_generation_backoff_policy_{
          .num_errors_to_ignore = 0,
          // Clamp to >= 0: a negative `maximum_backoff_ms` disables the cap.
          .initial_delay_ms = base::saturated_cast<int>(std::max<int64_t>(
              0,
              features::kBackgroundTaskGenerationRetryDelay.Get()
                  .InMilliseconds())),
          .multiply_factor = 2.0,
          .jitter_factor = 0.2,
          .maximum_backoff_ms = base::saturated_cast<int>(std::max<int64_t>(
              0,
              features::kBackgroundTaskGenerationMaxRetryDelay.Get()
                  .InMilliseconds())),
          .entry_lifetime_ms = -1,
          .always_use_initial_delay = false,
      },
      active_primary_account_id_(identity_manager_->GetPrimaryAccountId(
          signin::ConsentLevel::kSignin)) {
  if (base::FeatureList::IsEnabled(features::kLaunchpad)) {
    identity_manager_observation_.Observe(&identity_manager_.get());
  }
  EnsureBackgroundGenerationTimerStarted();
}

LaunchpadService::~LaunchpadService() = default;

void LaunchpadService::Shutdown() {
  request_state_ = RequestState::kShutDown;
  generation_metadata_.is_generating = false;
  CancelInFlightRequestsAndTimers();
  identity_manager_observation_.Reset();
  weak_factory_.InvalidateWeakPtrs();
  std::vector<GenerateTasksCallback> generate_callbacks =
      std::exchange(pending_generate_callbacks_, {});
  std::vector<TasksStore::GetAllTasksCallback> fetch_callbacks =
      std::exchange(pending_fetch_callbacks_, {});
  base::flat_map<std::string, InFlightTaskMutation> status_mutations =
      std::exchange(in_flight_status_mutations_, {});
}

void LaunchpadService::CancelInFlightRequestsAndTimers() {
  ++generation_state_epoch_;
  ++tasks_epoch_;
  ++task_set_epoch_;
  ++feedbacks_epoch_;
  deadline_timer_.Stop();
  next_deadline_expiration_ = base::Time();
  background_generation_retry_timer_.Stop();
  background_generation_timer_.reset();
  pending_background_generation_ = false;
  last_background_generation_failed_due_to_auth_ = false;
  background_generation_weak_factory_.InvalidateWeakPtrs();
  generation_weak_factory_.InvalidateWeakPtrs();
  fetch_weak_factory_.InvalidateWeakPtrs();
  mutation_weak_factory_.InvalidateWeakPtrs();
  // Cleared without notifying so observers are not re-entered mid-teardown;
  // `ResetForAccountChange()` notifies once state is consistent.
  task_feedback_cache_.Clear();
}

void LaunchpadService::AddObserver(Observer* observer) {
  const bool had_observers = !observers_.empty();
  observers_.AddObserver(observer);
  if (!had_observers) {
    ScheduleDeadlineTimer();
  }
}

void LaunchpadService::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
  if (observers_.empty()) {
    deadline_timer_.Stop();
    next_deadline_expiration_ = base::Time();
  }
}

void LaunchpadService::GenerateTasks(GenerateTasksCallback callback) {
  if (request_state_ == RequestState::kShutDown) {
    return;
  }
  if (callback) {
    pending_generate_callbacks_.push_back(std::move(callback));
  }

  // While the UI normally disables generation buttons while generating, attach
  // to the in-flight manual request instead of starting a duplicate fetch to
  // handle edge cases (e.g. multiple open surfaces, IPC races, or non-UI
  // callers).
  if (request_state_ == RequestState::kGenerating) {
    return;
  }

  // Promote an in-flight background request to a manual one instead of issuing
  // a duplicate `FETCH_MODE_FORCE_REGENERATE`. Its completion then follows
  // manual semantics (resolving `pending_generate_callbacks_` and surfacing
  // errors). Observers already see `is_generating`.
  if (request_state_ == RequestState::kBackgroundGenerating) {
    request_state_ = RequestState::kGenerating;
    // If the background run is waiting on a backoff retry, there is no request
    // in flight to attach to, so issue the manual request immediately.
    const bool waiting_to_retry =
        background_generation_retry_timer_.IsRunning();
    background_generation_retry_timer_.Stop();
    if (std::exchange(generation_metadata_.has_error, false) &&
        (!NotifyGenerationStateChanged(++generation_state_epoch_) ||
         request_state_ != RequestState::kGenerating)) {
      return;
    }
    if (waiting_to_retry) {
      ExecuteGenerateTasksFetch();
    }
    return;
  }

  // Cancel any in-flight fetch so a stale read response cannot overwrite the
  // regeneration.
  fetch_weak_factory_.InvalidateWeakPtrs();

  request_state_ = RequestState::kGenerating;
  generation_metadata_.is_generating = true;
  generation_metadata_.has_error = false;
  const uint64_t state_epoch = ++generation_state_epoch_;
  if (!NotifyGenerationStateChanged(state_epoch) ||
      request_state_ != RequestState::kGenerating) {
    return;
  }

  ExecuteGenerateTasksFetch();
}

bool LaunchpadService::IsGeneratingTasks() const {
  return request_state_ == RequestState::kGenerating ||
         request_state_ == RequestState::kBackgroundGenerating;
}

bool LaunchpadService::IsBackgroundGenerationInFlightForTesting() const {
  return request_state_ == RequestState::kBackgroundGenerating;
}

const TasksGenerationMetadata& LaunchpadService::GetGenerationMetadata() const {
  return generation_metadata_;
}

void LaunchpadService::GetAllTasks(TasksStore::GetAllTasksCallback callback) {
  switch (request_state_) {
    case RequestState::kShutDown:
      return;
    case RequestState::kWaitingForRefreshTokens:
    case RequestState::kFetching:
      pending_fetch_callbacks_.push_back(std::move(callback));
      return;
    case RequestState::kGenerating:
    case RequestState::kBackgroundGenerating:
      // Serve cached tasks while generating; observers receive the generated
      // tasks via `OnTasksChanged()`. This also avoids exceeding
      // PersonalContextManager's 1-fetcher limit for AUTO_TODOS.
      tasks_store_.GetAllTasks(
          base::BindOnce(&LaunchpadService::RunFilteredTaskCallback,
                         weak_factory_.GetWeakPtr(), std::move(callback)));
      return;
    case RequestState::kIdle:
      break;
  }
  if (!ShouldFetchTasks()) {
    tasks_store_.GetAllTasks(
        base::BindOnce(&LaunchpadService::RunFilteredTaskCallback,
                       weak_factory_.GetWeakPtr(), std::move(callback)));
    return;
  }

  pending_fetch_callbacks_.push_back(std::move(callback));
  if (identity_manager_->HasPrimaryAccount(signin::ConsentLevel::kSignin) &&
      !identity_manager_->AreRefreshTokensLoaded()) {
    // Wait for `OnRefreshTokensLoaded()` before issuing `FetchAutoTodos()` so
    // startup reads don't fail with `kPermissionDenied`.
    request_state_ = RequestState::kWaitingForRefreshTokens;
    return;
  }

  request_state_ = RequestState::kFetching;
  ExecuteFetchTasks();
}

void LaunchpadService::ExecuteFetchTasks() {
  CHECK_EQ(request_state_, RequestState::kFetching);
  base::ScopedClosureRunner dropped_cleanup(
      base::BindOnce(&LaunchpadService::ResolvePendingFetchFromCache,
                     fetch_weak_factory_.GetWeakPtr(), /*mark_error=*/true));
  FetchAutoTodos(
      *personal_context_service_,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_CACHE_OR_GENERATE,
      base::BindOnce(&LaunchpadService::OnTasksFetched,
                     fetch_weak_factory_.GetWeakPtr(),
                     std::move(dropped_cleanup)));
}

void LaunchpadService::GetAllTasksWithMetadata(
    GetAllTasksWithMetadataCallback callback) {
  GetAllTasks(base::BindOnce(
      [](base::WeakPtr<LaunchpadService> weak_this,
         GetAllTasksWithMetadataCallback callback,
         std::vector<LaunchpadTask> tasks) {
        if (!weak_this) {
          return;
        }
        std::move(callback).Run(tasks, weak_this->GetGenerationMetadata());
      },
      weak_factory_.GetWeakPtr(), std::move(callback)));
}

void LaunchpadService::UpdateTaskStatus(
    std::string_view task_id,
    LaunchpadTask::Status status,
    TasksStore::OperationCallback callback) {
  if (task_id.empty() || request_state_ == RequestState::kShutDown ||
      is_notifying_tasks_) {
    std::move(callback).Run(false);
    return;
  }

  tasks_store_.UpdateTaskStatus(
      task_id, status,
      base::BindOnce(&LaunchpadService::OnTaskStatusUpdated,
                     mutation_weak_factory_.GetWeakPtr(), std::string(task_id),
                     status, std::move(callback)));
}

bool LaunchpadService::SetTaskFeedback(std::string_view task_id, bool liked) {
  if (request_state_ == RequestState::kShutDown || task_id.empty()) {
    return false;
  }
  task_feedback_cache_.Put(std::string(task_id), liked);
  const uint64_t feedbacks_epoch = ++feedbacks_epoch_;
  std::ignore = NotifyTaskFeedbacksChanged(feedbacks_epoch);
  return true;
}

bool LaunchpadService::DeleteTaskFeedback(std::string_view task_id) {
  if (request_state_ == RequestState::kShutDown || task_id.empty()) {
    return false;
  }
  auto it = task_feedback_cache_.Peek(task_id);
  if (it == task_feedback_cache_.end()) {
    return true;
  }
  task_feedback_cache_.Erase(it);
  const uint64_t feedbacks_epoch = ++feedbacks_epoch_;
  std::ignore = NotifyTaskFeedbacksChanged(feedbacks_epoch);
  return true;
}

void LaunchpadService::ClearTaskFeedbacks() {
  if (task_feedback_cache_.empty()) {
    return;
  }
  task_feedback_cache_.Clear();
  if (request_state_ == RequestState::kShutDown) {
    return;
  }
  const uint64_t feedbacks_epoch = ++feedbacks_epoch_;
  std::ignore = NotifyTaskFeedbacksChanged(feedbacks_epoch);
}

std::vector<TaskFeedback> LaunchpadService::GetTaskFeedbacks() const {
  std::vector<TaskFeedback> feedbacks;
  feedbacks.reserve(task_feedback_cache_.size());
  for (const auto& [task_id, liked] : task_feedback_cache_) {
    feedbacks.push_back(TaskFeedback{.task_id = task_id, .liked = liked});
  }
  return feedbacks;
}

bool LaunchpadService::RunTask(const std::string& prompt,
                               BrowserWindowInterface* browser_window) {
  if (request_state_ == RequestState::kShutDown || prompt.empty() ||
      !glic::GlicEnabling::IsEnabledForProfile(&profile_.get())) {
    return false;
  }

  glic::GlicKeyedService* glic_service =
      glic::GlicKeyedService::Get(&profile_.get());
  if (!glic_service) {
    return false;
  }

  glic::GlicInvokeOptions options(
      glic::mojom::InvocationSource::kContextHubAutoTodos);
  options.prompts.push_back(prompt);
  options.target.conversation = glic::NewConversation();
  options.feature_mode = glic::mojom::FeatureMode::kActuation;
  options.target.actuation_target = glic::mojom::ActuationTarget::kAgentDecides;
  options.target.surface = glic::DefaultSurface{browser_window};

  glic::GlicInvokeWithAutoSubmitOptions auto_submit_options;
  auto_submit_options.show_panel = true;

  return static_cast<bool>(glic_service->InvokeWithAutoSubmit(
      glic::InvokeWithAutoSubmitPasskeyProvider::GetPassKey(),
      std::move(options), std::move(auto_submit_options)));
}

// static
bool LaunchpadService::CanActOnWeb(Profile* profile) {
  if (!profile || !base::FeatureList::IsEnabled(::features::kGlicActor) ||
      !glic::GlicEnabling::IsEnabledForProfile(profile)) {
    return false;
  }

  glic::GlicKeyedService* glic_service = glic::GlicKeyedService::Get(profile);
  return glic_service && glic_service->HasActorPolicyChecker() &&
         glic_service->actor_policy_checker().CanActOnWeb();
}

bool LaunchpadService::ShouldFetchTasks() const {
  CHECK_EQ(request_state_, RequestState::kIdle);
  if (!base::FeatureList::IsEnabled(features::kLaunchpad) ||
      !features::kEnableFetchTasksCooldown.Get()) {
    return false;
  }
  if (last_fetch_time_.is_null()) {
    return true;
  }
  const base::TimeDelta elapsed = base::TimeTicks::Now() - last_fetch_time_;
  return elapsed >= features::kFetchTasksCooldown.Get();
}

void LaunchpadService::SyncWithPrimaryAccount() {
  const CoreAccountId current_account_id =
      identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  if (current_account_id != active_primary_account_id_) {
    active_primary_account_id_ = current_account_id;
    ResetForAccountChange();
  }
}

void LaunchpadService::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  if (request_state_ == RequestState::kShutDown ||
      !base::FeatureList::IsEnabled(features::kLaunchpad)) {
    return;
  }
  base::WeakPtr<LaunchpadService> weak_this = weak_factory_.GetWeakPtr();
  SyncWithPrimaryAccount();
  if (!weak_this || request_state_ == RequestState::kShutDown) {
    return;
  }
  if (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) ==
      signin::PrimaryAccountChangeEvent::Type::kSet) {
    EnsureBackgroundGenerationTimerStarted();
  }
}

void LaunchpadService::OnRefreshTokensLoaded() {
  if (request_state_ == RequestState::kShutDown ||
      !base::FeatureList::IsEnabled(features::kLaunchpad)) {
    return;
  }
  // Resume any cold `GetAllTasks()` read that was deferred at startup while
  // waiting for refresh tokens to load.
  if (request_state_ == RequestState::kWaitingForRefreshTokens) {
    base::WeakPtr<LaunchpadService> weak_this = weak_factory_.GetWeakPtr();
    if (HasPrimaryAccountWithRefreshTokens()) {
      request_state_ = RequestState::kFetching;
      ExecuteFetchTasks();
    } else {
      // Defensive fallback: if tokens loaded without an active primary account
      // (e.g. an unexpected sign-out race), resolve waiting callers silently
      // from cache rather than marking an error.
      ResolvePendingFetchFromCache(/*mark_error=*/false);
    }
    if (!weak_this || request_state_ == RequestState::kShutDown) {
      return;
    }
  }
  // Trigger generation once refresh tokens finish loading after startup to
  // ensure authenticated network requests can succeed.
  EnsureBackgroundGenerationTimerStarted();
}

void LaunchpadService::OnErrorStateOfRefreshTokenUpdatedForAccount(
    const CoreAccountInfo& account_info,
    const GoogleServiceAuthError& error,
    signin_metrics::SourceForRefreshTokenOperation token_operation_source) {
  if (request_state_ == RequestState::kShutDown ||
      !features::IsBackgroundTaskGenerationEnabled()) {
    return;
  }
  // Retry background generation only if an authentication error has been
  // resolved for the primary account (e.g. after the user re-authenticates)
  // after a prior permission failure. Other cases are covered by the timer
  // started on sign-in or `OnRefreshTokensLoaded()`.
  if (!last_background_generation_failed_due_to_auth_ ||
      account_info.account_id != identity_manager_->GetPrimaryAccountId(
                                     signin::ConsentLevel::kSignin) ||
      error.state() != GoogleServiceAuthError::NONE) {
    return;
  }
  last_background_generation_failed_due_to_auth_ = false;
  profile_->GetPrefs()->ClearPref(
      prefs::kLaunchpadLastBackgroundGenerationTime);
  background_generation_timer_.reset();
  EnsureBackgroundGenerationTimerStarted();
}

bool LaunchpadService::HasPrimaryAccountWithRefreshTokens() const {
  return identity_manager_->HasPrimaryAccount(signin::ConsentLevel::kSignin) &&
         identity_manager_->AreRefreshTokensLoaded();
}

void LaunchpadService::EnsureBackgroundGenerationTimerStarted() {
  if (request_state_ == RequestState::kShutDown ||
      !features::IsBackgroundTaskGenerationEnabled() ||
      !HasPrimaryAccountWithRefreshTokens()) {
    return;
  }
  const base::TimeDelta interval =
      features::kBackgroundTaskGenerationInterval.Get();
  if (!interval.is_positive()) {
    return;
  }
  if (background_generation_timer_) {
    background_generation_timer_->Start();
    return;
  }
  // Unretained is safe because `background_generation_timer_` is owned by
  // `this` and reset in `Shutdown()`.
  background_generation_timer_ =
      std::make_unique<signin::PersistentRepeatingTimer>(
          profile_->GetPrefs(), prefs::kLaunchpadLastBackgroundGenerationTime,
          interval,
          base::BindRepeating(
              &LaunchpadService::OnBackgroundGenerationTimerTriggered,
              base::Unretained(this)));
  background_generation_timer_->Start();
}

void LaunchpadService::ResetBackgroundGenerationTimerToNow() {
  if (!features::IsBackgroundTaskGenerationEnabled()) {
    return;
  }
  last_background_generation_failed_due_to_auth_ = false;
  pending_background_generation_ = false;
  background_generation_weak_factory_.InvalidateWeakPtrs();
  profile_->GetPrefs()->SetTime(prefs::kLaunchpadLastBackgroundGenerationTime,
                                base::Time::Now());
  background_generation_timer_.reset();
  EnsureBackgroundGenerationTimerStarted();
}

void LaunchpadService::OnBackgroundGenerationTimerTriggered() {
  // `background_generation_timer_` only exists while background generation is
  // enabled and is reset in `Shutdown()`.
  DCHECK_NE(request_state_, RequestState::kShutDown);
  if (request_state_ == RequestState::kBackgroundGenerating) {
    return;
  }
  // `PersistentRepeatingTimer` has already recorded this run in prefs, so keep
  // it pending until `StartBackgroundTaskGeneration()` actually starts it.
  pending_background_generation_ = true;
  MaybeRunPendingBackgroundGeneration();
}

void LaunchpadService::StartBackgroundTaskGeneration() {
  // Only posted via `background_generation_weak_factory_`, which `Shutdown()`
  // invalidates.
  DCHECK_NE(request_state_, RequestState::kShutDown);
  // A stale posted task is a no-op once the pending run has been consumed by an
  // earlier posted task. If not `kIdle`, the run stays pending and is posted
  // again once idle.
  if (!pending_background_generation_ ||
      request_state_ != RequestState::kIdle) {
    return;
  }
  pending_background_generation_ = false;
  last_background_generation_failed_due_to_auth_ = false;
  background_generation_backoff_.Reset();
  request_state_ = RequestState::kBackgroundGenerating;
  generation_metadata_.is_generating = true;
  // An observer may synchronously call `GenerateTasks()`, which promotes this
  // run to `kGenerating` without dispatching a fetch, so dispatch in that case
  // too.
  if (!NotifyGenerationStateChanged(++generation_state_epoch_) ||
      (request_state_ != RequestState::kBackgroundGenerating &&
       request_state_ != RequestState::kGenerating)) {
    return;
  }
  ExecuteGenerateTasksFetch();
}

void LaunchpadService::MaybeRunPendingBackgroundGeneration() {
  if (!pending_background_generation_ ||
      request_state_ != RequestState::kIdle) {
    return;
  }
  // Post asynchronously so `PersistentRepeatingTimer::OnTimerFired()` and
  // completion handlers unwind before observers or callbacks can reset
  // `background_generation_timer_`. `pending_background_generation_` is
  // cleared when the posted task starts the run.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&LaunchpadService::StartBackgroundTaskGeneration,
                     background_generation_weak_factory_.GetWeakPtr()));
}

void LaunchpadService::ExecuteGenerateTasksFetch() {
  if (request_state_ != RequestState::kGenerating &&
      request_state_ != RequestState::kBackgroundGenerating) {
    return;
  }
  base::WeakPtr<LaunchpadService> weak_this =
      generation_weak_factory_.GetWeakPtr();
  base::ScopedClosureRunner dropped_cleanup(
      base::BindOnce(&LaunchpadService::CompleteTaskGeneration, weak_this,
                     std::nullopt, std::nullopt));
  FetchAutoTodos(
      *personal_context_service_,
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE,
      base::BindOnce(&LaunchpadService::OnTasksGenerated, weak_this,
                     std::move(dropped_cleanup)),
      features::kTaskGenerationTimeout.Get());
}

void LaunchpadService::OnTasksGenerated(
    base::ScopedClosureRunner dropped_cleanup,
    personal_context::FetchContextResult result) {
  std::ignore = dropped_cleanup.Release();
  if (request_state_ == RequestState::kBackgroundGenerating &&
      !result.response.has_value()) {
    const auto error_code = result.response.error().error();
    // `ContextMemoryError::transient()` hits `NOTREACHED()` for `kUnknown`, so
    // exclude it before calling `transient()`.
    const bool should_retry =
        error_code !=
            personal_context::ContextMemoryError::ExecutionError::kUnknown &&
        error_code != personal_context::ContextMemoryError::ExecutionError::
                          kRequestThrottled &&
        result.response.error().transient();
    if (should_retry &&
        background_generation_backoff_.failure_count() <
            features::kBackgroundTaskGenerationMaxRetries.Get()) {
      // Stay in `kBackgroundGenerating` while waiting so surfaces keep task
      // controls disabled until the run completes.
      background_generation_backoff_.InformOfRequest(/*succeeded=*/false);
      background_generation_retry_timer_.Start(
          FROM_HERE, background_generation_backoff_.GetTimeUntilRelease(),
          base::BindOnce(&LaunchpadService::ExecuteGenerateTasksFetch,
                         generation_weak_factory_.GetWeakPtr()));
      return;
    }
    last_background_generation_failed_due_to_auth_ =
        error_code ==
        personal_context::ContextMemoryError::ExecutionError::kPermissionDenied;
  }
  std::optional<base::Time> last_generation_time;
  if (!UpdateTasksFromResult(result, &last_generation_time)) {
    CompleteTaskGeneration(std::nullopt, std::nullopt);
    return;
  }

  tasks_store_.GetAllTasks(base::BindOnce(
      &LaunchpadService::OnGeneratedTasksStored,
      generation_weak_factory_.GetWeakPtr(), last_generation_time));
}

void LaunchpadService::OnTasksFetched(
    base::ScopedClosureRunner dropped_cleanup,
    personal_context::FetchContextResult result) {
  std::ignore = dropped_cleanup.Release();
  std::optional<base::Time> last_generation_time;
  if (!UpdateTasksFromResult(result, &last_generation_time)) {
    ResolvePendingFetchFromCache(/*mark_error=*/true);
    return;
  }

  tasks_store_.GetAllTasks(
      base::BindOnce(&LaunchpadService::OnFetchedTasksStored,
                     fetch_weak_factory_.GetWeakPtr(), last_generation_time));
}

std::vector<TasksStore::GetAllTasksCallback>
LaunchpadService::TakePendingFetchCallbacks() {
  if (request_state_ == RequestState::kFetching ||
      request_state_ == RequestState::kWaitingForRefreshTokens) {
    request_state_ = RequestState::kIdle;
  }
  fetch_weak_factory_.InvalidateWeakPtrs();
  return std::exchange(pending_fetch_callbacks_, {});
}

void LaunchpadService::ResolvePendingFetchFromCache(bool mark_error) {
  base::WeakPtr<LaunchpadService> weak_this = weak_factory_.GetWeakPtr();
  std::vector<TasksStore::GetAllTasksCallback> fetch_callbacks =
      TakePendingFetchCallbacks();
  // Surface fetch failures so callers and observers can distinguish a failed
  // cold fetch from a genuinely empty task list.
  if (mark_error && !std::exchange(generation_metadata_.has_error, true) &&
      !NotifyGenerationStateChanged(++generation_state_epoch_)) {
    return;
  }
  tasks_store_.GetAllTasks(base::BindOnce(&LaunchpadService::RunFetchCallbacks,
                                          weak_this,
                                          std::move(fetch_callbacks)));
  // A fetch callback may destroy `this` synchronously.
  if (weak_this) {
    MaybeRunPendingBackgroundGeneration();
  }
}

bool LaunchpadService::UpdateTasksFromResult(
    const personal_context::FetchContextResult& result,
    std::optional<base::Time>* out_last_generation_time) {
  if (!result.response.has_value()) {
    return false;
  }
  personal_context::proto::AutoTodosResponse response;
  if (!response.ParseFromString(result.response->value())) {
    return false;
  }

  last_fetch_time_ = base::TimeTicks::Now();

  // Clear previously cached tasks as we perform a fresh replacement on each
  // fetch.
  tasks_store_.Clear(base::DoNothing());

  *out_last_generation_time = ExtractLastGenerationTime(response);
  std::vector<LaunchpadTask> tasks =
      base::ToVector(response.todos(), &ToLaunchpadTask);
  FilterExpiredTasks(tasks, base::Time::Now());

  tasks_store_.AddAllTasks(tasks, base::DoNothing());
  ++tasks_epoch_;
  ++task_set_epoch_;
  return true;
}

void LaunchpadService::OnGeneratedTasksStored(
    std::optional<base::Time> last_generation_time,
    std::vector<LaunchpadTask> stored_tasks) {
  FilterExpiredAndScheduleDeadlineTimer(stored_tasks);
  CompleteTaskGeneration(std::move(stored_tasks), last_generation_time);
}

void LaunchpadService::CompleteTaskGeneration(
    std::optional<std::vector<LaunchpadTask>> result,
    std::optional<base::Time> last_generation_time) {
  background_generation_retry_timer_.Stop();
  generation_weak_factory_.InvalidateWeakPtrs();
  // Dispatch on the state at completion time: a background request promoted by
  // `GenerateTasks()` completes as a manual one.
  const bool is_background =
      request_state_ == RequestState::kBackgroundGenerating;
  std::vector<GenerateTasksCallback> callbacks =
      std::exchange(pending_generate_callbacks_, {});
  std::vector<TasksStore::GetAllTasksCallback> fetch_callbacks =
      std::exchange(pending_fetch_callbacks_, {});
  base::WeakPtr<LaunchpadService> weak_this = weak_factory_.GetWeakPtr();
  if (is_background || request_state_ == RequestState::kGenerating) {
    request_state_ = RequestState::kIdle;
    generation_metadata_.is_generating = false;
    const uint64_t state_epoch = ++generation_state_epoch_;
    if (result.has_value()) {
      last_background_generation_failed_due_to_auth_ = false;
      generation_metadata_.last_generation_time = last_generation_time;
      if (is_background) {
        generation_metadata_.has_error = false;
      } else {
        ResetBackgroundGenerationTimerToNow();
      }
      if (!NotifyTasksChanged(*result)) {
        return;
      }
      // Clear cached task feedback atomically with `NotifyTasksChanged()` so
      // no old-task feedback IPC can arrive between clearing and updating UI
      // task IDs.
      ClearTaskFeedbacks();
      if (!weak_this || request_state_ == RequestState::kShutDown) {
        return;
      }
    } else {
      generation_metadata_.has_error = true;
    }
    if (!NotifyGenerationStateChanged(state_epoch)) {
      return;
    }
  }
  if (!weak_this) {
    return;
  }
  if (!fetch_callbacks.empty()) {
    if (result.has_value()) {
      RunFetchCallbacks(std::move(fetch_callbacks), *result);
    } else {
      tasks_store_.GetAllTasks(
          base::BindOnce(&LaunchpadService::RunFetchCallbacks, weak_this,
                         std::move(fetch_callbacks)));
    }
  }
  for (auto& callback : callbacks) {
    if (!weak_this) {
      break;
    }
    std::move(callback).Run(result);
  }
  if (weak_this && !is_background) {
    MaybeRunPendingBackgroundGeneration();
  }
}

void LaunchpadService::OnFetchedTasksStored(
    std::optional<base::Time> last_generation_time,
    std::vector<LaunchpadTask> stored_tasks) {
  std::vector<TasksStore::GetAllTasksCallback> fetch_callbacks =
      TakePendingFetchCallbacks();
  const bool metadata_changed =
      generation_metadata_.last_generation_time != last_generation_time ||
      generation_metadata_.has_error;
  generation_metadata_.last_generation_time = last_generation_time;
  generation_metadata_.has_error = false;
  const uint64_t state_epoch =
      metadata_changed ? ++generation_state_epoch_ : generation_state_epoch_;
  base::WeakPtr<LaunchpadService> weak_this = weak_factory_.GetWeakPtr();
  FilterExpiredAndScheduleDeadlineTimer(stored_tasks);
  if (!NotifyTasksChanged(stored_tasks)) {
    return;
  }
  if (metadata_changed && !NotifyGenerationStateChanged(state_epoch)) {
    return;
  }
  if (weak_this) {
    RunFetchCallbacks(std::move(fetch_callbacks), std::move(stored_tasks));
  }
  if (weak_this) {
    MaybeRunPendingBackgroundGeneration();
  }
}

void LaunchpadService::OnTaskStatusUpdated(
    std::string task_id,
    LaunchpadTask::Status status,
    TasksStore::OperationCallback callback,
    std::optional<LaunchpadTask::Status> previous_status) {
  if (!previous_status.has_value()) {
    std::move(callback).Run(false);
    return;
  }
  if (*previous_status == status) {
    if (auto it = in_flight_status_mutations_.find(task_id);
        it != in_flight_status_mutations_.end() &&
        it->second.task_set_epoch == task_set_epoch_) {
      if (it->second.pending_status.has_value()) {
        it->second.pending_callbacks.push_back(std::move(callback));
      } else {
        it->second.active_callbacks.push_back(std::move(callback));
      }
      return;
    }
    std::move(callback).Run(true);
    return;
  }

  auto [it, inserted] = in_flight_status_mutations_.try_emplace(
      task_id, *previous_status, task_set_epoch_);
  if (!inserted && it->second.task_set_epoch != task_set_epoch_) {
    it->second.confirmed_status = *previous_status;
    it->second.task_set_epoch = task_set_epoch_;
  }
  it->second.pending_status = status;
  it->second.pending_callbacks.push_back(std::move(callback));

  ++tasks_epoch_;
  base::OnceClosure on_notified =
      inserted ? base::BindOnce(
                     &LaunchpadService::SendPendingTaskStatusMutation,
                     mutation_weak_factory_.GetWeakPtr(), std::move(task_id))
               : base::DoNothing();
  tasks_store_.GetAllTasks(
      base::BindOnce(&LaunchpadService::OnTasksRetrievedAfterStatusUpdate,
                     weak_factory_.GetWeakPtr(), std::move(on_notified)));
}

void LaunchpadService::SendPendingTaskStatusMutation(std::string task_id) {
  auto it = in_flight_status_mutations_.find(task_id);
  if (it == in_flight_status_mutations_.end() ||
      !it->second.pending_status.has_value()) {
    return;
  }

  const LaunchpadTask::Status next_status = *it->second.pending_status;
  if (it->second.task_set_epoch == it->second.active_task_set_epoch &&
      next_status == it->second.confirmed_status) {
    std::vector<TasksStore::OperationCallback> next_callbacks =
        std::exchange(it->second.pending_callbacks, {});
    in_flight_status_mutations_.erase(it);
    RunCallbacks(weak_factory_.GetWeakPtr(), std::move(next_callbacks), true);
    return;
  }

  it->second.pending_status.reset();
  it->second.active_task_set_epoch = it->second.task_set_epoch;
  base::Extend(it->second.active_callbacks,
               std::move(it->second.pending_callbacks));
  personal_context::proto::MutateAutoTodosRequest request;
  personal_context::proto::TaskStatusMutation* status_mutation =
      request.add_status_mutations();
  status_mutation->set_task_id(task_id);
  status_mutation->set_status(ToAutoTodoItemStatus(next_status));

  base::ScopedClosureRunner dropped_cleanup(
      base::BindOnce(&LaunchpadService::OnTaskStatusMutationDropped,
                     mutation_weak_factory_.GetWeakPtr(), task_id));
  personal_context_service_->MutateContext(
      personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS, request,
      /*options=*/{},
      base::BindOnce(&LaunchpadService::OnTaskStatusMutated,
                     mutation_weak_factory_.GetWeakPtr(),
                     std::move(dropped_cleanup), std::move(task_id),
                     next_status));
}

void LaunchpadService::OnTaskStatusMutated(
    base::ScopedClosureRunner dropped_cleanup,
    std::string task_id,
    LaunchpadTask::Status attempted_status,
    personal_context::MutateContextResult result) {
  std::ignore = dropped_cleanup.Release();
  auto it = in_flight_status_mutations_.find(task_id);
  if (it == in_flight_status_mutations_.end()) {
    return;
  }

  const bool success = result.response.has_value();
  if (success &&
      it->second.task_set_epoch == it->second.active_task_set_epoch) {
    it->second.confirmed_status = attempted_status;
  }

  std::vector<TasksStore::OperationCallback> callbacks =
      std::exchange(it->second.active_callbacks, {});
  if (it->second.pending_status.has_value()) {
    base::WeakPtr<LaunchpadService> mutation_weak_this =
        mutation_weak_factory_.GetWeakPtr();
    RunCallbacks(weak_factory_.GetWeakPtr(), std::move(callbacks), success);
    if (mutation_weak_this) {
      SendPendingTaskStatusMutation(std::move(task_id));
    }
    return;
  }

  if (success) {
    // TODO(crbug.com/599836850): If the user tries to mutate a task during
    // fetching and the mutation isn't applied before the fetch completes,
    // the fetch may return a pre-mutation status. Reapply the mutation.
    base::Extend(callbacks, std::move(it->second.pending_callbacks));
    in_flight_status_mutations_.erase(it);
    RunCallbacks(weak_factory_.GetWeakPtr(), std::move(callbacks), true);
    return;
  }
  FailAndRollbackTaskMutation(it, task_id, std::move(callbacks));
}

void LaunchpadService::OnTaskStatusMutationDropped(std::string task_id) {
  auto it = in_flight_status_mutations_.find(task_id);
  if (it == in_flight_status_mutations_.end()) {
    return;
  }

  std::vector<TasksStore::OperationCallback> callbacks =
      std::exchange(it->second.active_callbacks, {});
  FailAndRollbackTaskMutation(it, task_id, std::move(callbacks));
}

void LaunchpadService::FailAndRollbackTaskMutation(
    base::flat_map<std::string, InFlightTaskMutation>::iterator it,
    std::string_view task_id,
    std::vector<TasksStore::OperationCallback> callbacks) {
  base::Extend(callbacks, std::move(it->second.pending_callbacks));
  const LaunchpadTask::Status confirmed_status = it->second.confirmed_status;
  const uint64_t mutation_task_set_epoch = it->second.task_set_epoch;
  in_flight_status_mutations_.erase(it);
  if (mutation_task_set_epoch != task_set_epoch_) {
    // A fresh server task set already replaced `tasks_store_`, so do not roll
    // back the newer task set.
    RunCallbacks(weak_factory_.GetWeakPtr(), std::move(callbacks), false);
    return;
  }
  tasks_store_.UpdateTaskStatus(
      task_id, confirmed_status,
      base::BindOnce(&LaunchpadService::OnTaskStatusRolledBack,
                     weak_factory_.GetWeakPtr(), confirmed_status,
                     std::move(callbacks)));
}

void LaunchpadService::OnTaskStatusRolledBack(
    LaunchpadTask::Status target_status,
    std::vector<TasksStore::OperationCallback> callbacks,
    std::optional<LaunchpadTask::Status> previous_status) {
  if (!previous_status.has_value() || *previous_status == target_status) {
    RunCallbacks(weak_factory_.GetWeakPtr(), std::move(callbacks), false);
    return;
  }
  ++tasks_epoch_;
  base::WeakPtr<LaunchpadService> weak_this = weak_factory_.GetWeakPtr();
  tasks_store_.GetAllTasks(base::BindOnce(
      &LaunchpadService::OnTasksRetrievedAfterStatusUpdate, weak_this,
      base::BindOnce(&RunCallbacks, weak_this, std::move(callbacks), false)));
}

void LaunchpadService::OnTasksRetrievedAfterStatusUpdate(
    base::OnceClosure on_notified,
    std::vector<LaunchpadTask> stored_tasks) {
  FilterExpiredAndScheduleDeadlineTimer(stored_tasks);
  if (!NotifyTasksChanged(stored_tasks)) {
    return;
  }
  std::move(on_notified).Run();
}

bool LaunchpadService::NotifyGenerationStateChanged(uint64_t expected_epoch) {
  if (generation_state_epoch_ != expected_epoch) {
    return true;
  }
  const TasksGenerationMetadata metadata_snapshot = generation_metadata_;
  base::WeakPtr<LaunchpadService> weak_this = weak_factory_.GetWeakPtr();
  for (Observer& observer : observers_) {
    observer.OnTasksGenerationStateChanged(metadata_snapshot);
    if (!weak_this) {
      return false;
    }
    if (generation_state_epoch_ != expected_epoch) {
      return true;
    }
  }
  return true;
}

bool LaunchpadService::NotifyTasksChanged(
    base::span<const LaunchpadTask> tasks) {
  base::WeakPtr<LaunchpadService> weak_this = weak_factory_.GetWeakPtr();
  const uint64_t initial_tasks_epoch = tasks_epoch_;
  const bool was_notifying_tasks = std::exchange(is_notifying_tasks_, true);
  for (Observer& observer : observers_) {
    observer.OnTasksChanged(tasks);
    if (!weak_this) {
      return false;
    }
    if (tasks_epoch_ != initial_tasks_epoch) {
      break;
    }
  }
  is_notifying_tasks_ = was_notifying_tasks;
  return true;
}

bool LaunchpadService::NotifyTaskFeedbacksChanged(uint64_t expected_epoch) {
  if (feedbacks_epoch_ != expected_epoch ||
      request_state_ == RequestState::kShutDown) {
    return request_state_ != RequestState::kShutDown;
  }
  const std::vector<TaskFeedback> feedbacks_snapshot = GetTaskFeedbacks();
  base::WeakPtr<LaunchpadService> weak_this = weak_factory_.GetWeakPtr();
  for (Observer& observer : observers_) {
    observer.OnTaskFeedbacksChanged(feedbacks_snapshot);
    if (!weak_this) {
      return false;
    }
    if (feedbacks_epoch_ != expected_epoch ||
        request_state_ == RequestState::kShutDown) {
      return request_state_ != RequestState::kShutDown;
    }
  }
  return true;
}

void LaunchpadService::FilterExpiredAndScheduleDeadlineTimer(
    std::vector<LaunchpadTask>& tasks) {
  const base::Time now = base::Time::Now();
  FilterExpiredTasks(tasks, now);
  ScheduleDeadlineTimerForTasks(tasks, now);
}

void LaunchpadService::ScheduleDeadlineTimer() {
  if (observers_.empty() || request_state_ == RequestState::kShutDown) {
    deadline_timer_.Stop();
    next_deadline_expiration_ = base::Time();
    return;
  }
  tasks_store_.GetAllTasks(base::BindOnce(
      [](base::WeakPtr<LaunchpadService> weak_this, uint64_t expected_epoch,
         std::vector<LaunchpadTask> stored_tasks) {
        if (!weak_this || weak_this->tasks_epoch_ != expected_epoch) {
          return;
        }
        weak_this->ScheduleDeadlineTimerForTasks(stored_tasks,
                                                 base::Time::Now());
      },
      weak_factory_.GetWeakPtr(), tasks_epoch_));
}

void LaunchpadService::ScheduleDeadlineTimerForTasks(
    base::span<const LaunchpadTask> tasks,
    base::Time now) {
  if (observers_.empty() || request_state_ == RequestState::kShutDown) {
    deadline_timer_.Stop();
    next_deadline_expiration_ = base::Time();
    return;
  }
  std::optional<base::Time> earliest_update =
      GetEarliestActiveDeadlineTime(tasks, &GetTaskExpirationTime, now);
  if (!earliest_update.has_value()) {
    deadline_timer_.Stop();
    next_deadline_expiration_ = base::Time();
    return;
  }
  next_deadline_expiration_ = *earliest_update;
  deadline_timer_.Start(FROM_HERE, *earliest_update,
                        base::BindOnce(&LaunchpadService::OnDeadlineTimerFired,
                                       weak_factory_.GetWeakPtr()));
}

void LaunchpadService::OnDeadlineTimerFired() {
  if (observers_.empty() || request_state_ == RequestState::kShutDown) {
    return;
  }
  tasks_store_.GetAllTasks(
      base::BindOnce(&LaunchpadService::OnTasksRetrievedForTimerFire,
                     weak_factory_.GetWeakPtr(), tasks_epoch_));
}

void LaunchpadService::OnTasksRetrievedForTimerFire(
    uint64_t expected_epoch,
    std::vector<LaunchpadTask> stored_tasks) {
  if (observers_.empty() || request_state_ == RequestState::kShutDown ||
      tasks_epoch_ != expected_epoch) {
    return;
  }
  const base::Time now = base::Time::Now();
  if (next_deadline_expiration_.is_null() || now < next_deadline_expiration_) {
    ScheduleDeadlineTimerForTasks(stored_tasks, now);
    return;
  }
  // TODO(crbug.com/591968638): Consider pruning expired active tasks from
  // `tasks_store_` here instead of relying on lazy filtering on read.
  const size_t initial_count = stored_tasks.size();
  FilterExpiredAndScheduleDeadlineTimer(stored_tasks);
  if (stored_tasks.size() != initial_count) {
    std::ignore = NotifyTasksChanged(stored_tasks);
  }
}

void LaunchpadService::ResetForAccountChange() {
  if (request_state_ == RequestState::kShutDown) {
    return;
  }
  const bool metadata_changed =
      generation_metadata_.is_generating ||
      generation_metadata_.last_generation_time.has_value() ||
      generation_metadata_.has_error;
  const bool feedbacks_changed = !task_feedback_cache_.empty();
  CancelInFlightRequestsAndTimers();
  profile_->GetPrefs()->ClearPref(
      prefs::kLaunchpadLastBackgroundGenerationTime);
  request_state_ = RequestState::kIdle;
  last_fetch_time_ = base::TimeTicks();
  tasks_store_.Clear(base::DoNothing());

  generation_metadata_ = TasksGenerationMetadata();
  const uint64_t state_epoch = generation_state_epoch_;
  const uint64_t feedbacks_epoch = feedbacks_epoch_;

  std::vector<GenerateTasksCallback> generate_callbacks =
      std::exchange(pending_generate_callbacks_, {});
  std::vector<TasksStore::GetAllTasksCallback> fetch_callbacks =
      std::exchange(pending_fetch_callbacks_, {});
  // Status mutations for the previous account fail once observers see the
  // cleared store.
  std::vector<TasksStore::OperationCallback> status_callbacks;
  for (auto& [task_id, mutation] :
       std::exchange(in_flight_status_mutations_, {})) {
    base::Extend(status_callbacks, std::move(mutation.active_callbacks));
    base::Extend(status_callbacks, std::move(mutation.pending_callbacks));
  }

  base::WeakPtr<LaunchpadService> weak_this = weak_factory_.GetWeakPtr();
  if (!NotifyTasksChanged({})) {
    return;
  }
  if (metadata_changed && !NotifyGenerationStateChanged(state_epoch)) {
    return;
  }
  if (feedbacks_changed && !NotifyTaskFeedbacksChanged(feedbacks_epoch)) {
    return;
  }
  if (request_state_ == RequestState::kShutDown) {
    return;
  }
  if (!fetch_callbacks.empty()) {
    RunFetchCallbacks(std::move(fetch_callbacks), {});
  }
  for (auto& callback : generate_callbacks) {
    if (!weak_this) {
      return;
    }
    std::move(callback).Run(std::nullopt);
  }
  RunCallbacks(std::move(weak_this), std::move(status_callbacks), false);
}
}  // namespace launchpad
