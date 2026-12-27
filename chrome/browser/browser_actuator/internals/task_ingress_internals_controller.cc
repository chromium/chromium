// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/internals/task_ingress_internals_controller.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/check_op.h"
#include "base/notreached.h"
#include "base/sequence_checker.h"
#include "base/strings/string_util.h"
#include "base/types/expected.h"
#include "chrome/browser/browser_actuator/agent_browser_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "components/browser_actuator/internals/browser_actuator_internals.mojom.h"
#include "components/browser_actuator/public/agent_browser_service.h"
#include "components/browser_actuator/public/browser_actuator_task_client.h"
#include "components/browser_actuator/public/proto/auto_password_change.pb.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace browser_actuator {

namespace {

using browser_actuator_internals::mojom::TaskIngressExecutionMode;
using browser_actuator_internals::mojom::TaskIngressParams;
using browser_actuator_internals::mojom::TaskIngressRunState;
using browser_actuator_internals::mojom::TaskIngressRunStatePtr;
using browser_actuator_internals::mojom::TaskIngressStatusSnapshot;
using browser_actuator_internals::mojom::TaskIngressStatusSnapshotPtr;

constexpr size_t kMaxDomainBytes = 253;
constexpr size_t kMaxMessageBytes = 8 * 1024;

std::string TruncateDiagnosticText(std::string_view text) {
  return std::string(base::TruncateUTF8ToByteSize(text, kMaxMessageBytes));
}

BrowserActuatorTaskClient::ExecutionMode ToClientExecutionMode(
    TaskIngressExecutionMode mode) {
  switch (mode) {
    case TaskIngressExecutionMode::kUnspecified:
      return BrowserActuatorTaskClient::ExecutionMode::kUnspecified;
    case TaskIngressExecutionMode::kHeaded:
      return BrowserActuatorTaskClient::ExecutionMode::kHeaded;
    case TaskIngressExecutionMode::kHeadless:
      return BrowserActuatorTaskClient::ExecutionMode::kHeadless;
  }
  NOTREACHED();
}

}  // namespace

TaskIngressInternalsController::TaskIngressInternalsController(
    Profile* profile,
    StatusChangedCallback on_status_changed)
    : profile_(profile), on_status_changed_(std::move(on_status_changed)) {
  if (profile_) {
    profile_observation_.Observe(profile_);
  }
}

TaskIngressInternalsController::TaskIngressInternalsController(
    ClientFactory client_factory,
    StatusChangedCallback on_status_changed)
    : client_factory_(std::move(client_factory)),
      on_status_changed_(std::move(on_status_changed)) {}

TaskIngressInternalsController::~TaskIngressInternalsController() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  on_status_changed_.Reset();
  active_client_.reset();
}

bool TaskIngressInternalsController::IsAvailable() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (active_client_) {
    return true;
  }
  // TODO(crbug.com/592417125): Add a lightweight availability query on
  // `AgentBrowserService` if `GetTaskIngressState()` is ever polled or
  // reused.
  return CreateClient() != nullptr;
}

TaskIngressStatusSnapshotPtr TaskIngressInternalsController::GetSnapshot()
    const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto snapshot = TaskIngressStatusSnapshot::New();
  snapshot->state = BuildRunState();
  snapshot->worklog_steps.assign(worklog_steps_.begin(), worklog_steps_.end());
  return snapshot;
}

base::expected<void, std::string> TaskIngressInternalsController::StartTask(
    browser_actuator_internals::mojom::StartTaskIngressRequestPtr request) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!request || !request->params) {
    return base::unexpected("Invalid request.");
  }
  if (IsActiveState()) {
    return base::unexpected("A task is already in progress.");
  }

  BrowserActuatorTaskClient::UseCase use_case;
  AutoPasswordChangeTaskPayload payload;
  switch (request->params->which()) {
    case TaskIngressParams::Tag::kAutoPasswordChange: {
      const auto& apc = request->params->get_auto_password_change();
      if (!apc || !apc->change_password_url.is_valid() ||
          !apc->change_password_url.SchemeIs(url::kHttpsScheme)) {
        return base::unexpected(
            "Change password URL must be a valid HTTPS URL.");
      }
      if (apc->change_password_url.has_username() ||
          apc->change_password_url.has_password()) {
        return base::unexpected(
            "Change password URL must not contain embedded credentials.");
      }
      if (apc->change_password_url.has_port()) {
        return base::unexpected("Change password URL must not specify a port.");
      }
      std::string trimmed_domain;
      base::TrimWhitespaceASCII(apc->domain, base::TRIM_ALL, &trimmed_domain);
      if (trimmed_domain.empty()) {
        return base::unexpected("Domain must not be empty.");
      }
      if (trimmed_domain.size() > kMaxDomainBytes ||
          !base::IsStringUTF8(trimmed_domain) ||
          std::ranges::any_of(trimmed_domain, [](char c) {
            const unsigned char uc = static_cast<unsigned char>(c);
            return uc < 0x20 || uc == 0x7f;
          })) {
        return base::unexpected(
            "Domain must be valid UTF-8, at most 253 bytes, without control "
            "characters.");
      }
      use_case = BrowserActuatorTaskClient::UseCase::kAutoPasswordChange;
      payload.set_change_password_url(apc->change_password_url.spec());
      payload.set_domain(trimmed_domain);
      break;
    }
  }

  std::unique_ptr<BrowserActuatorTaskClient> client = CreateClient();
  if (!client) {
    return base::unexpected("Task ingress is not available.");
  }

  active_client_ = std::move(client);
  state_ = RunState::kStarting;
  worklog_steps_.clear();
  error_message_.clear();

  active_client_->StartTask(
      use_case, payload, this,
      BrowserActuatorTaskClient::StartTaskOptions{
          .execution_mode = ToClientExecutionMode(request->execution_mode)});
  NotifyStatusChanged();
  return base::ok();
}

void TaskIngressInternalsController::CancelTask() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (active_client_ && IsActiveState()) {
    active_client_->Cancel();
  }
}

void TaskIngressInternalsController::OnTaskStarted() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  state_ = RunState::kRunning;
  NotifyStatusChanged();
}

void TaskIngressInternalsController::OnWorklogUpdate(
    std::string_view step_description) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (worklog_steps_.size() >= kMaxWorklogSteps) {
    worklog_steps_.pop_front();
  }
  worklog_steps_.push_back(TruncateDiagnosticText(step_description));
  NotifyStatusChanged();
}

void TaskIngressInternalsController::OnTaskCompleted(
    const BrowserActuatorTaskClient::Result& result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  switch (result.status) {
    case BrowserActuatorTaskClient::CompletionStatus::kSucceeded:
      state_ = RunState::kSucceeded;
      error_message_.clear();
      break;
    case BrowserActuatorTaskClient::CompletionStatus::kFailed:
      state_ = RunState::kFailed;
      error_message_ = TruncateDiagnosticText(result.error_message);
      break;
    case BrowserActuatorTaskClient::CompletionStatus::kCancelled:
      state_ = RunState::kCancelled;
      error_message_.clear();
      break;
  }
  active_client_.reset();
  NotifyStatusChanged();
}

void TaskIngressInternalsController::OnProfileWillBeDestroyed(
    Profile* profile) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(profile, profile_);
  if (IsActiveState()) {
    state_ = RunState::kCancelled;
    error_message_.clear();
  }
  on_status_changed_.Reset();
  active_client_.reset();
  profile_observation_.Reset();
  profile_ = nullptr;
}

bool TaskIngressInternalsController::IsActiveState() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return state_ == RunState::kStarting || state_ == RunState::kRunning;
}

TaskIngressRunStatePtr TaskIngressInternalsController::BuildRunState() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  switch (state_) {
    case RunState::kIdle:
      return TaskIngressRunState::NewIdle(std::monostate());
    case RunState::kStarting:
      return TaskIngressRunState::NewStarting(std::monostate());
    case RunState::kRunning:
      return TaskIngressRunState::NewRunning(std::monostate());
    case RunState::kSucceeded:
      return TaskIngressRunState::NewSucceeded(std::monostate());
    case RunState::kFailed:
      return TaskIngressRunState::NewFailed(error_message_);
    case RunState::kCancelled:
      return TaskIngressRunState::NewCancelled(std::monostate());
  }
  NOTREACHED();
}

std::unique_ptr<BrowserActuatorTaskClient>
TaskIngressInternalsController::CreateClient() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (client_factory_) {
    return client_factory_.Run();
  }
  if (!profile_) {
    return nullptr;
  }
  AgentBrowserService* service =
      AgentBrowserServiceFactory::GetForProfile(profile_);
  return service ? service->CreateTaskClient() : nullptr;
}

void TaskIngressInternalsController::NotifyStatusChanged() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (on_status_changed_) {
    StatusChangedCallback callback = on_status_changed_;
    callback.Run(GetSnapshot());
  }
}

}  // namespace browser_actuator
