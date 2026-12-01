// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_critical_action_logger.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/json/json_writer.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/tools/autofill/attempt_form_filling/attempt_form_filling_tool_request.h"
#include "chrome/browser/actor/tools/one_time_token/attempt_otp_filling_tool_request.h"
#include "chrome/browser/actor/tools/password_manager/attempt_login/attempt_login_tool_request.h"
#include "chrome/browser/actor/tools/script_tool_request.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/critical_actions/critical_action_factory.h"
#include "chrome/browser/feature_engagement/tracker_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/autofill/core/browser/actor/actor_critical_action_util.h"
#include "components/critical_actions/core/browser/critical_action_service.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "components/critical_actions/core/browser/features.h"
#include "components/feature_engagement/public/tracker.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom.h"

namespace actor {

namespace {

// Returns the unique form fill action groups requested by `form_req`.
// Specific filled attributes are intentionally not derived from
// `requested_data`: the actor never fills forms itself (it only requests
// filling), while Autofill always performs the fill and logs the actually
// filled attributes.
base::flat_set<critical_actions::ActionType> GetRequestedFormFillActionGroups(
    const AttemptFormFillingToolRequest& form_req) {
  base::flat_set<critical_actions::ActionType> form_fill_action_groups;
  for (const auto& req : form_req.requests()) {
    if (std::optional<critical_actions::ActionType> group =
            autofill::ToFormFillActionGroup(req.requested_data)) {
      form_fill_action_groups.insert(*group);
    }
  }
  return form_fill_action_groups;
}

std::string GetWebMcpToolMetadata(const mojom::ActionResult& result) {
  if (!result.script_tool_response || !result.script_tool_response->tool) {
    return "";
  }

  const blink::mojom::ScriptTool& tool = *result.script_tool_response->tool;
  base::DictValue dict;
  dict.Set("tool_name", tool.name);
  if (const auto& natural_language_properties =
          tool.natural_language_properties) {
    if (natural_language_properties->title.has_value() &&
        !natural_language_properties->title->empty()) {
      dict.Set("tool_title", *natural_language_properties->title);
    }
    dict.Set("tool_description", natural_language_properties->description);

    if (const auto& annotations = natural_language_properties->annotations) {
      dict.Set("annotations",
               base::DictValue()
                   .Set("consequential", annotations->consequential)
                   .Set("read_only", annotations->read_only)
                   .Set("untrusted_content", annotations->untrusted_content)
                   .Set("debugging", annotations->debugging));
    }
  }

  std::string json_metadata;
  if (base::JSONWriter::Write(dict, &json_metadata)) {
    return json_metadata;
  }
  return "";
}

critical_actions::ActionType EvaluateLoginRequest(
    const mojom::ActionResult& result) {
  if (!result.attempt_login_status.has_value()) {
    return critical_actions::ActionType::kUnknown;
  }

  switch (*result.attempt_login_status) {
    case mojom::AttemptLoginStatus::kFederated:
      return critical_actions::ActionType::kFederatedLogin;
    case mojom::AttemptLoginStatus::kPasswordManager:
      return critical_actions::ActionType::kGooglePasswordManager;
  }
  return critical_actions::ActionType::kUnknown;
}

critical_actions::ActionType EvaluateToolRequest(
    const ToolRequest& action,
    const mojom::ActionResult& result) {
  const std::string_view name = action.Name();

  if (name == AttemptLoginToolRequest::kName) {
    return EvaluateLoginRequest(result);
  }
  if (name == AttemptOtpFillingToolRequest::kName) {
    return critical_actions::ActionType::kCredentialsOtp;
  }
  if (name == ScriptToolRequest::kName) {
    return critical_actions::ActionType::kWebMcpTool;
  }

  return critical_actions::ActionType::kUnknown;
}

// Returns the service to log critical actions of `task` to, or nullptr if they
// shouldn't be logged.
critical_actions::CriticalActionService* GetCriticalActionServiceForTask(
    Profile* profile,
    const ActorTask& task) {
  if (!base::FeatureList::IsEnabled(
          critical_actions::features::kCriticalActionHistory)) {
    return nullptr;
  }

  if (!profile) {
    return nullptr;
  }

  if (!ActorCriticalActionLogger::ShouldLogForTask(task)) {
    return nullptr;
  }

  return critical_actions::CriticalActionFactory::GetForProfile(profile);
}

// Notifies feature engagement that critical actions were logged.
void NotifyActionLogged(Profile& profile) {
  if (feature_engagement::Tracker* tracker =
          feature_engagement::TrackerFactory::GetForBrowserContext(&profile)) {
    tracker->NotifyEvent("actor_action_logged");
  }
}

}  // namespace

// static
bool ActorCriticalActionLogger::IsTaskSourceSupported(
    TaskSourceInfo::Client source) {
  switch (source) {
    // Only Glic critical action logging is supported for now.
    case TaskSourceInfo::Client::kGlic:
      return true;
    case TaskSourceInfo::Client::kUnknown:
    case TaskSourceInfo::Client::kTest:
    case TaskSourceInfo::Client::kExperimentalActor:
    case TaskSourceInfo::Client::kContextualTasks:
    case TaskSourceInfo::Client::kTtc:
    case TaskSourceInfo::Client::kBrowserActuator:
      return false;
  }
  NOTREACHED();
}

// static
bool ActorCriticalActionLogger::ShouldLogForTask(const ActorTask& task) {
  return IsTaskSourceSupported(task.source_info().type) &&
         !task.skip_history_recording();
}

void ActorCriticalActionLogger::MaybeLogAction(
    ActorTask& task,
    Profile* profile,
    const ToolRequest& action,
    const mojom::ActionResult& result,
    int64_t navigation_id) {
  // Do not log the action if the tool execution failed.
  if (result.code != mojom::ActionResultCode::kOk) {
    return;
  }

  if (action.Name() == AttemptFormFillingToolRequest::kName) {
    const auto& request =
        static_cast<const AttemptFormFillingToolRequest&>(action);
    if (base::FeatureList::IsEnabled(features::kGlicActorAutofillPreClick) &&
        !request.enqueued_click()) {
      // TimeOfUseValidation (always run by the framework before `Invoke()`)
      // rejects empty trigger fields. Thus, under PreClick, we always enqueue
      // a click and re-run with enqueued_click = true. We only log this final
      // run.
      return;
    }
    LogFormFillActions(profile, task, GetRequestedFormFillActionGroups(request),
                       navigation_id);
    return;
  }

  critical_actions::ActionType action_type =
      EvaluateToolRequest(action, result);
  if (action_type == critical_actions::ActionType::kUnknown) {
    return;
  }

  // Only WebMCP tools attach metadata here, form fills are handled above with
  // their own metadata.
  std::string metadata =
      action_type == critical_actions::ActionType::kWebMcpTool
          ? GetWebMcpToolMetadata(result)
          : "";
  LogAgentSelfReportedAction(profile, task, action_type, navigation_id,
                             std::move(metadata));
}

void ActorCriticalActionLogger::LogAgentSelfReportedAction(
    Profile* profile,
    const ActorTask& task,
    critical_actions::ActionType action_type,
    int64_t navigation_id,
    std::string metadata) {
  critical_actions::CriticalActionService* service =
      GetCriticalActionServiceForTask(profile, task);
  if (!service) {
    return;
  }

  LogEntry(*service, action_type, task.source_info().id.value_or(""), task.id(),
           std::move(metadata), navigation_id);
  NotifyActionLogged(*profile);
}

void ActorCriticalActionLogger::LogFormFillActions(
    Profile* profile,
    const ActorTask& task,
    const base::flat_set<critical_actions::ActionType>& form_fill_action_groups,
    int64_t navigation_id) {
  if (form_fill_action_groups.empty()) {
    return;
  }

  critical_actions::CriticalActionService* service =
      GetCriticalActionServiceForTask(profile, task);
  if (!service) {
    return;
  }

  for (critical_actions::ActionType form_fill_action_group :
       form_fill_action_groups) {
    // Critical actions are logged on both sides for auditing (actor
    // self-reported here and Autofill on the Chrome side) and merged in History
    // on display. Leave metadata empty here as Autofill records the actually
    // filled attributes.
    LogEntry(*service, form_fill_action_group,
             task.source_info().id.value_or(""), task.id(), /*metadata=*/"",
             navigation_id);
  }
  NotifyActionLogged(*profile);
}

void ActorCriticalActionLogger::LogEntry(
    critical_actions::CriticalActionService& service,
    critical_actions::ActionType action_type,
    std::string conversation_id,
    TaskId actor_task_id,
    std::string metadata,
    int64_t navigation_id) {
  service.AddCriticalActionWithNavigationId(
      critical_actions::CriticalActionEntry::Builder()
          .SetActionType(action_type)
          .SetActionSource(critical_actions::ActionSource::kActor)
          .SetConversationId(std::move(conversation_id))
          .SetActorTaskId(actor_task_id.is_null()
                              ? ""
                              : base::NumberToString(actor_task_id.value()))
          .SetMetadata(std::move(metadata))
          .Build(),
      navigation_id);
}

}  // namespace actor
