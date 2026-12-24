// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_critical_action_logger.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/json/json_writer.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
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

// Truncates `value` to at most `max_bytes` on a UTF-8 character boundary.
// Returns an empty view if the truncated prefix is not valid UTF-8 (e.g., from
// a compromised renderer), avoiding `base::Value` UTF-8 DCHECKs and invalid
// JSON.
std::string_view TruncateWebMcpField(std::string_view value, size_t max_bytes) {
  std::string_view truncated = base::TruncateUTF8ToByteSize(value, max_bytes);
  if (!base::IsStringUTF8AllowingNoncharacters(truncated)) {
    return std::string_view();
  }
  return truncated;
}

std::string GetWebMcpToolMetadata(const mojom::ActionResult& result) {
  if (!result.script_tool_response || !result.script_tool_response->tool) {
    return "";
  }

  // Per-field byte caps for WebMCP tool metadata strings, which originate from
  // untrusted webpage DOM/JS. Normal text fits comfortably within
  // `critical_actions::kMaxMetadataLength` (4 KiB), and the caps for
  // `tool_name` + `tool_title` (+ `annotations`) stay below
  // `kMaxMetadataLength` even under worst-case 6x JSON escaping of control
  // characters, which is why the fallback below drops `tool_description`.
  static constexpr size_t kMaxWebMcpToolNameLength = 128;
  static constexpr size_t kMaxWebMcpToolTitleLength = 256;
  static constexpr size_t kMaxWebMcpToolDescriptionLength = 1024;

  const blink::mojom::ScriptTool& tool = *result.script_tool_response->tool;
  base::DictValue dict;
  dict.Set("tool_name",
           TruncateWebMcpField(tool.name, kMaxWebMcpToolNameLength));
  if (const auto& natural_language_properties =
          tool.natural_language_properties) {
    if (natural_language_properties->title.has_value()) {
      std::string_view truncated_title = TruncateWebMcpField(
          *natural_language_properties->title, kMaxWebMcpToolTitleLength);
      if (!truncated_title.empty()) {
        dict.Set("tool_title", truncated_title);
      }
    }
    dict.Set("tool_description",
             TruncateWebMcpField(natural_language_properties->description,
                                 kMaxWebMcpToolDescriptionLength));

    if (const auto& annotations = natural_language_properties->annotations) {
      // TODO(crbug.com/600177617): Log the annotation enums instead of
      // converting them to booleans. Until then, an "unknown" value leaves the
      // corresponding booleans unset.
      base::DictValue annotations_dict;
      if (annotations->effect != blink::mojom::ToolEffect::kUnknown) {
        annotations_dict.Set(
            "consequential",
            annotations->effect == blink::mojom::ToolEffect::kConsequential);
        annotations_dict.Set("read_only", annotations->effect ==
                                              blink::mojom::ToolEffect::kNone);
      }
      if (annotations->output_trust !=
          blink::mojom::ToolOutputTrust::kUnknown) {
        annotations_dict.Set("untrusted_content",
                             annotations->output_trust ==
                                 blink::mojom::ToolOutputTrust::kUntrusted);
      }
      if (annotations->audience != blink::mojom::ToolAudience::kUnknown) {
        annotations_dict.Set(
            "debugging",
            annotations->audience == blink::mojom::ToolAudience::kDeveloper);
      }
      dict.Set("annotations", std::move(annotations_dict));
    }
  }

  std::string json_metadata;
  if (!base::JSONWriter::Write(dict, &json_metadata)) {
    return "";
  }
  if (json_metadata.size() <= critical_actions::kMaxMetadataLength) {
    return json_metadata;
  }

  // Pathological JSON escaping (e.g., control characters expanding 6x to
  // \u00XX) can push the serialized object past `kMaxMetadataLength`. Drop the
  // largest optional field (`tool_description`) and re-serialize so tool
  // identity and annotations are preserved.
  dict.Remove("tool_description");
  json_metadata.clear();
  if (base::JSONWriter::Write(dict, &json_metadata) &&
      json_metadata.size() <= critical_actions::kMaxMetadataLength) {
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

bool IsTaskSourceSupported(const TaskSourceInfo& source_info) {
  switch (source_info.type) {
    case TaskSourceInfo::Client::kGlic:
      return true;
    case TaskSourceInfo::Client::kBrowserActuator:
      // TODO(crbug.com/596928738): Fail closed for non-Gemini transport tasks
      // until skip_history_recording is wired through StartTaskRequest.
      return source_info.conversation.has_value() &&
             source_info.conversation->provider ==
                 TaskSourceInfo::Conversation::Provider::kGemini;
    case TaskSourceInfo::Client::kUnknown:
    case TaskSourceInfo::Client::kTest:
    case TaskSourceInfo::Client::kExperimentalActor:
    case TaskSourceInfo::Client::kContextualTasks:
    case TaskSourceInfo::Client::kTtc:
      return false;
  }
  NOTREACHED();
}

}  // namespace

// static
bool ActorCriticalActionLogger::ShouldLogForTask(const ActorTask& task) {
  return IsTaskSourceSupported(task.source_info()) &&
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

  LogEntry(*service, action_type,
           std::string(GetConversationId(task.source_info()).value_or("")),
           task.id(), std::move(metadata), navigation_id);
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
             std::string(GetConversationId(task.source_info()).value_or("")),
             task.id(), /*metadata=*/"", navigation_id);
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
