// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/launchpad/launchpad_service.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_passkeys.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "components/personal_context/core/personal_context_service.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/personal_context/proto/context_memory_service.pb.h"
#include "components/personal_context/proto/features/auto_todos.pb.h"
#include "components/personal_context/proto/features/common_data.pb.h"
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

void FilterExpiredTasks(std::vector<LaunchpadTask>& tasks) {
  std::erase_if(tasks, [](const LaunchpadTask& task) {
    return task.status == LaunchpadTask::Status::kActive &&
           task.deadline.has_value() && IsTaskDeadlineExpired(*task.deadline);
  });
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
  return task;
}

}  // namespace

LaunchpadService::LaunchpadService(
    Profile* profile,
    personal_context::PersonalContextService* personal_context_service)
    : profile_(CHECK_DEREF(profile)),
      personal_context_service_(CHECK_DEREF(personal_context_service)) {}

LaunchpadService::~LaunchpadService() = default;

void LaunchpadService::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void LaunchpadService::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void LaunchpadService::GenerateTasks(GenerateTasksCallback callback) {
  if (callback) {
    pending_generate_callbacks_.push_back(std::move(callback));
  }

  // While the UI normally disables generation buttons while generating, attach
  // to the in-flight request instead of starting a duplicate fetch to handle
  // edge cases (e.g. multiple open surfaces, IPC races, or non-UI callers).
  if (generation_metadata_.is_generating) {
    return;
  }

  generation_metadata_.is_generating = true;
  generation_metadata_.has_error = false;
  observers_.Notify(&Observer::OnTasksGenerationStateChanged,
                    generation_metadata_);

  personal_context::proto::AutoTodosRequest request_metadata;
  request_metadata.set_fetch_mode(
      personal_context::proto::AutoTodosRequest::FETCH_MODE_FORCE_REGENERATE);
  personal_context_service_->FetchContext(
      personal_context::proto::CONTEXT_MEMORY_FEATURE_AUTO_TODOS,
      request_metadata, /*options=*/{},
      base::BindOnce(&LaunchpadService::OnTasksFetched,
                     weak_factory_.GetWeakPtr()));
}

bool LaunchpadService::IsGeneratingTasks() const {
  return generation_metadata_.is_generating;
}

const TasksGenerationMetadata& LaunchpadService::GetGenerationMetadata() const {
  return generation_metadata_;
}

void LaunchpadService::GetAllTasks(
    TasksStore::GetAllTasksCallback callback) const {
  // TODO(b/586300169): Read from server cache when implemented.
  tasks_store_.GetAllTasks(base::BindOnce(
      [](TasksStore::GetAllTasksCallback callback,
         std::vector<LaunchpadTask> tasks) {
        FilterExpiredTasks(tasks);
        std::move(callback).Run(std::move(tasks));
      },
      std::move(callback)));
}

void LaunchpadService::UpdateTaskStatus(
    const std::string& task_id,
    LaunchpadTask::Status status,
    TasksStore::OperationCallback callback) {
  if (task_id.empty() || generation_metadata_.is_generating) {
    std::move(callback).Run(false);
    return;
  }

  // TODO(b/586299803): Apply optimistic local cache updates and write this
  // mutation asynchronously to Context Memory Service via
  // `MutateAutoTodosRequest` / `TaskStatusMutation` (rolling back/resyncing on
  // failure). Once mutations are async, also coordinate in-flight CMS
  // mutations with `GenerateTasks()` and cache fetches (e.g., via a generation
  // epoch or queuing/reconciling pending mutations) so stale responses cannot
  // overwrite newer state.
  tasks_store_.UpdateTaskStatus(
      task_id, status,
      base::BindOnce(&LaunchpadService::OnTaskStatusUpdated,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

bool LaunchpadService::RunTask(const std::string& prompt,
                               BrowserWindowInterface* browser_window) {
  if (prompt.empty() ||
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
  if (!profile || !base::FeatureList::IsEnabled(features::kGlicActor) ||
      !glic::GlicEnabling::IsEnabledForProfile(profile)) {
    return false;
  }

  glic::GlicKeyedService* glic_service = glic::GlicKeyedService::Get(profile);
  return glic_service && glic_service->HasActorPolicyChecker() &&
         glic_service->actor_policy_checker().CanActOnWeb();
}

void LaunchpadService::OnTasksFetched(
    personal_context::FetchContextResult result) {
  personal_context::proto::AutoTodosResponse response;
  if (!result.response.has_value() ||
      !response.ParseFromString(result.response->value())) {
    CompleteTaskGeneration(std::nullopt, std::nullopt);
    return;
  }

  // Clear previously cached tasks as we perform a fresh regeneration on each
  // trigger.
  tasks_store_.Clear(base::DoNothing());

  std::optional<base::Time> last_generation_time =
      ExtractLastGenerationTime(response);
  std::vector<LaunchpadTask> tasks =
      base::ToVector(response.todos(), &ToLaunchpadTask);
  FilterExpiredTasks(tasks);

  tasks_store_.AddAllTasks(tasks, base::DoNothing());
  tasks_store_.GetAllTasks(
      base::BindOnce(&LaunchpadService::OnGeneratedTasksStored,
                     weak_factory_.GetWeakPtr(), last_generation_time));
}

void LaunchpadService::OnGeneratedTasksStored(
    std::optional<base::Time> last_generation_time,
    std::vector<LaunchpadTask> stored_tasks) {
  CompleteTaskGeneration(std::move(stored_tasks), last_generation_time);
}

void LaunchpadService::CompleteTaskGeneration(
    std::optional<std::vector<LaunchpadTask>> result,
    std::optional<base::Time> last_generation_time) {
  std::vector<GenerateTasksCallback> callbacks =
      std::exchange(pending_generate_callbacks_, {});
  if (generation_metadata_.is_generating) {
    generation_metadata_.is_generating = false;
    if (result.has_value()) {
      generation_metadata_.last_generation_time = last_generation_time;
      observers_.Notify(&Observer::OnTasksChanged, *result);
    } else {
      generation_metadata_.has_error = true;
    }
    observers_.Notify(&Observer::OnTasksGenerationStateChanged,
                      generation_metadata_);
  }
  for (auto& callback : callbacks) {
    std::move(callback).Run(result);
  }
}

void LaunchpadService::OnTaskStatusUpdated(
    TasksStore::OperationCallback callback,
    TasksStore::UpdateStatusResult result) {
  switch (result) {
    case TasksStore::UpdateStatusResult::kNotFound:
      std::move(callback).Run(false);
      return;
    case TasksStore::UpdateStatusResult::kUnchanged:
      std::move(callback).Run(true);
      return;
    case TasksStore::UpdateStatusResult::kUpdated:
      tasks_store_.GetAllTasks(
          base::BindOnce(&LaunchpadService::OnTasksRetrievedAfterStatusUpdate,
                         weak_factory_.GetWeakPtr(), std::move(callback)));
      return;
  }
}

void LaunchpadService::OnTasksRetrievedAfterStatusUpdate(
    TasksStore::OperationCallback callback,
    std::vector<LaunchpadTask> stored_tasks) {
  FilterExpiredTasks(stored_tasks);
  observers_.Notify(&Observer::OnTasksChanged, stored_tasks);
  std::move(callback).Run(true);
}

}  // namespace launchpad
