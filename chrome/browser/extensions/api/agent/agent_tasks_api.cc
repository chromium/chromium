// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent/agent_tasks_api.h"

#include "chrome/common/extensions/api/agent_tasks.h"

namespace extensions {

namespace {

constexpr char kNotImplementedError[] = "Not implemented.";

}  // namespace

AgentTasksStartTaskFunction::AgentTasksStartTaskFunction() = default;
AgentTasksStartTaskFunction::~AgentTasksStartTaskFunction() = default;

ExtensionFunction::ResponseAction AgentTasksStartTaskFunction::Run() {
  std::optional<api::agent_tasks::StartTask::Params> params =
      api::agent_tasks::StartTask::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentTasksSetTaskPermissionsFunction::AgentTasksSetTaskPermissionsFunction() =
    default;
AgentTasksSetTaskPermissionsFunction::~AgentTasksSetTaskPermissionsFunction() =
    default;

ExtensionFunction::ResponseAction AgentTasksSetTaskPermissionsFunction::Run() {
  std::optional<api::agent_tasks::SetTaskPermissions::Params> params =
      api::agent_tasks::SetTaskPermissions::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentTasksQueryTaskPermissionsFunction::
    AgentTasksQueryTaskPermissionsFunction() = default;
AgentTasksQueryTaskPermissionsFunction::
    ~AgentTasksQueryTaskPermissionsFunction() = default;

ExtensionFunction::ResponseAction
AgentTasksQueryTaskPermissionsFunction::Run() {
  std::optional<api::agent_tasks::QueryTaskPermissions::Params> params =
      api::agent_tasks::QueryTaskPermissions::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentTasksGetTaskPermissionsFunction::AgentTasksGetTaskPermissionsFunction() =
    default;
AgentTasksGetTaskPermissionsFunction::~AgentTasksGetTaskPermissionsFunction() =
    default;

ExtensionFunction::ResponseAction AgentTasksGetTaskPermissionsFunction::Run() {
  std::optional<api::agent_tasks::GetTaskPermissions::Params> params =
      api::agent_tasks::GetTaskPermissions::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentTasksGetTasksFunction::AgentTasksGetTasksFunction() = default;
AgentTasksGetTasksFunction::~AgentTasksGetTasksFunction() = default;

ExtensionFunction::ResponseAction AgentTasksGetTasksFunction::Run() {
  return RespondNow(Error(kNotImplementedError));
}

AgentTasksStopTaskFunction::AgentTasksStopTaskFunction() = default;
AgentTasksStopTaskFunction::~AgentTasksStopTaskFunction() = default;

ExtensionFunction::ResponseAction AgentTasksStopTaskFunction::Run() {
  std::optional<api::agent_tasks::StopTask::Params> params =
      api::agent_tasks::StopTask::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentTasksAttachSessionFunction::AgentTasksAttachSessionFunction() = default;
AgentTasksAttachSessionFunction::~AgentTasksAttachSessionFunction() = default;

ExtensionFunction::ResponseAction AgentTasksAttachSessionFunction::Run() {
  std::optional<api::agent_tasks::AttachSession::Params> params =
      api::agent_tasks::AttachSession::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentTasksSetTabStatesFunction::AgentTasksSetTabStatesFunction() = default;
AgentTasksSetTabStatesFunction::~AgentTasksSetTabStatesFunction() = default;

ExtensionFunction::ResponseAction AgentTasksSetTabStatesFunction::Run() {
  std::optional<api::agent_tasks::SetTabStates::Params> params =
      api::agent_tasks::SetTabStates::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentTasksSetTabInputLockedFunction::AgentTasksSetTabInputLockedFunction() =
    default;
AgentTasksSetTabInputLockedFunction::~AgentTasksSetTabInputLockedFunction() =
    default;

ExtensionFunction::ResponseAction AgentTasksSetTabInputLockedFunction::Run() {
  std::optional<api::agent_tasks::SetTabInputLocked::Params> params =
      api::agent_tasks::SetTabInputLocked::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

AgentTasksRespondToNavigationReviewFunction::
    AgentTasksRespondToNavigationReviewFunction() = default;
AgentTasksRespondToNavigationReviewFunction::
    ~AgentTasksRespondToNavigationReviewFunction() = default;

ExtensionFunction::ResponseAction
AgentTasksRespondToNavigationReviewFunction::Run() {
  std::optional<api::agent_tasks::RespondToNavigationReview::Params> params =
      api::agent_tasks::RespondToNavigationReview::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
  return RespondNow(Error(kNotImplementedError));
}

}  // namespace extensions
