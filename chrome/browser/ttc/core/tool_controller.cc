// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/tool_controller.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_writer.h"
#include "base/location.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_metadata.h"
#include "chrome/browser/actor/tab_observation_strategy.h"
#include "chrome/browser/actor/tool_result_data.h"
#include "chrome/browser/actor/tools/click_tool_request.h"
#include "chrome/browser/actor/tools/find_and_highlight_tool_request.h"
#include "chrome/browser/actor/tools/gemini_panel_tool_request.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool_request.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_snapshot.h"
#include "chrome/browser/actor/tools/get_screenshot_tool_request.h"
#include "chrome/browser/actor/tools/history_tool_request.h"
#include "chrome/browser/actor/tools/media_control_tool_request.h"
#include "chrome/browser/actor/tools/open_known_page_tool_request.h"
#include "chrome/browser/actor/tools/open_url_tool_request.h"
#include "chrome/browser/actor/tools/registry/tool_definition.h"
#include "chrome/browser/actor/tools/registry/tool_registry.h"
#include "chrome/browser/actor/tools/scroll_tool_request.h"
#include "chrome/browser/actor/tools/select_tool_request.h"
#include "chrome/browser/actor/tools/site_based_search_tool_request.h"
#include "chrome/browser/actor/tools/switch_tab_tool_request.h"
#include "chrome/browser/actor/tools/tab_management_tool_request.h"
#include "chrome/browser/actor/tools/template_url_search_tool_request.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/translate_page_tool_request.h"
#include "chrome/browser/actor/tools/type_tool_request.h"
#include "chrome/browser/actor/tools/undo_close_tab_tool_request.h"
#include "chrome/browser/actor/tools/window_management_tool_request.h"
#include "chrome/browser/glic/public/glic_passkeys.h"
#include "chrome/browser/lookalikes/lookalike_url_service.h"
#include "chrome/browser/lookalikes/lookalike_url_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ttc/core/apc_node_resolver.h"
#include "chrome/browser/ttc/core/buildflags.h"
#include "chrome/browser/ttc/core/click_link_policy.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/get_pointer_tool.h"
#include "chrome/browser/ttc/core/open_url_policy.h"
#include "chrome/browser/ttc/core/page_context_util.h"
#include "chrome/browser/ttc/core/pointer_snapshot_cache.h"
#include "chrome/browser/ttc/core/search_input_policy.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/session_journal_impl.h"
#include "chrome/browser/ttc/core/states.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/webui_url_constants.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/core/shared_types.h"
#include "components/actor/core/tool_declaration.h"
#include "components/lookalikes/core/lookalike_url_util.h"
#include "components/optimization_guide/content/browser/page_content_proto_util.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/search_engines/template_url_service.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "components/ttc/app/public/page_context_types.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom-shared.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#endif

#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
#include "chrome/browser/ttc/debug/ttc_tool_call_tracer.h"
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/agent_provider/agent_provider_service.h"
#include "chrome/browser/agent_provider/agent_provider_service_factory.h"
#include "extensions/common/extension_features.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

namespace ttc {

namespace {

void OnToolCallFinished(
    std::unique_ptr<SessionJournalImpl::PendingAsyncEvent> journal_event,
    ToolResponseCallback callback,
    ToolResponse response) {
  actor::JournalDetailsBuilder details;
  if (response.Ok()) {
    details.Add("result", "ok");
  } else {
    const ToolError& error = response.error();
    if (error.code) {
      details.Add("code", *error.code);
    }
    details.AddError(error.message.value_or("Tool call failed"));
  }
  journal_event->EndEntry(std::move(details).Build());
  std::move(callback).Run(std::move(response));
}

// Returns the TTC definition of a tool that the actor defines.
ToolDefinition FromActorToolDefinition(
    const actor::ToolDefinition& actor_tool) {
  // The model speaks about what these tools return.
  const ToolDefinition::Verbalization verbalization =
      (actor_tool.id == actor::ToolId::kFindAndHighlight ||
       actor_tool.id == actor::ToolId::kGetScreenshot ||
       actor_tool.id == actor::ToolId::kGetPointer)
          ? ToolDefinition::Verbalization::kStandard
          : ToolDefinition::Verbalization::kSilentAction;
  return ToolDefinition(actor_tool.declaration.Clone(),
                        ToolDefinition::Behavior::kBlocking, verbalization);
}

// Whether window management tools are offered. They only make sense where
// Chrome runs in a desktop-style windowing environment with multiple
// user-visible windows: desktop platforms, and Android in desktop mode.
bool SupportsWindowManagementTools() {
#if BUILDFLAG(IS_ANDROID)
  return base::android::device_info::is_desktop();
#else
  return true;
#endif
}

#if BUILDFLAG(ENABLE_EXTENSIONS)
constexpr base::TimeDelta kDelegateTaskTimeout = base::Seconds(60);
constexpr size_t kMaxAgentNameBytes = 64;
constexpr size_t kMaxAgentDescriptionBytes = 160;
constexpr size_t kMaxDescribedAgents = 16;

std::string SanitizeAgentMetadata(std::string_view input, size_t max_bytes) {
  std::string replaced;
  replaced.reserve(input.size());
  for (char c : input) {
    const unsigned char uc = static_cast<unsigned char>(c);
    replaced.push_back((uc < 0x20 || uc == 0x7F) ? ' ' : c);
  }
  std::string collapsed = base::CollapseWhitespaceASCII(
      replaced, /*trim_sequences_with_line_breaks=*/true);
  std::string clipped;
  base::TruncateUTF8ToByteSize(collapsed, max_bytes, &clipped);
  if (clipped.size() < collapsed.size()) {
    clipped += "...";
  }
  return clipped;
}

void SyncDelegateTaskAgentIds(
    std::vector<agent_provider::AgentDescriptor>& agents,
    std::vector<std::string>& session_agent_ids) {
  std::ranges::sort(agents, {}, &agent_provider::AgentDescriptor::extension_id);
  for (const agent_provider::AgentDescriptor& agent : agents) {
    if (!std::ranges::contains(session_agent_ids, agent.extension_id)) {
      session_agent_ids.push_back(agent.extension_id);
    }
  }
}

std::optional<int> FindDelegateTaskHandle(
    const std::vector<std::string>& session_agent_ids,
    std::string_view extension_id) {
  for (size_t i = 0; i < session_agent_ids.size(); ++i) {
    if (session_agent_ids[i] == extension_id) {
      return static_cast<int>(i + 1);
    }
  }
  return std::nullopt;
}

std::optional<int> ParseDelegateTaskHandle(const base::Value& value) {
  if (std::optional<int> id = value.GetIfInt()) {
    return *id >= 1 ? id : std::nullopt;
  }
  if (std::optional<double> d = value.GetIfDouble()) {
    if (!std::isfinite(*d) || std::trunc(*d) != *d || *d < 1.0 ||
        *d > static_cast<double>(std::numeric_limits<int>::max())) {
      return std::nullopt;
    }
    return static_cast<int>(*d);
  }
  return std::nullopt;
}

ToolDefinition BuildDelegateTaskToolDefinition(
    const std::vector<agent_provider::AgentDescriptor>& agents,
    const std::vector<std::string>& session_agent_ids) {
  CHECK(base::FeatureList::IsEnabled(extensions_features::kApiAgentProvider));
  base::ListValue agent_enum;
  std::string agent_summary;
  const size_t described_count = std::min(agents.size(), kMaxDescribedAgents);
  for (size_t i = 0; i < agents.size(); ++i) {
    const agent_provider::AgentDescriptor& agent = agents[i];
    std::optional<int> handle =
        FindDelegateTaskHandle(session_agent_ids, agent.extension_id);
    if (!handle.has_value()) {
      continue;
    }
    agent_enum.Append(*handle);
    if (i >= described_count) {
      continue;
    }
    if (!agent_summary.empty()) {
      agent_summary += "; ";
    }
    const std::string sanitized_name =
        SanitizeAgentMetadata(agent.name, kMaxAgentNameBytes);
    base::StrAppend(
        &agent_summary,
        {base::NumberToString(*handle), " (",
         sanitized_name.empty() ? std::string("unnamed") : sanitized_name});
    const std::string sanitized_description =
        SanitizeAgentMetadata(agent.description, kMaxAgentDescriptionBytes);
    if (!sanitized_description.empty()) {
      base::StrAppend(&agent_summary, {": ", sanitized_description});
    }
    agent_summary += ")";
  }
  if (agents.size() > described_count) {
    base::StrAppend(
        &agent_summary,
        {"; (+", base::NumberToString(agents.size() - described_count),
         " more)"});
  }

  base::ListValue required;
  required.Append("prompt");
  if (agents.size() > 1) {
    required.Append("agent_id");
  }

  actor::ToolDeclaration delegate_task(
      "delegate_task",
      base::StrCat(
          {"Delegate a task or prompt to an installed browser agent extension "
           "and wait for its text response. Use this whenever the user asks to "
           "ask, talk to, or delegate a task to one of the installed agents "
           "below by name (even with minor speech transcription differences) "
           "or requests a capability listed for one of them. Available agents "
           "(extension-supplied names/descriptions): ",
           agent_summary,
           ". Do not use for general Chrome side-panel requests when no "
           "installed agent applies (use ",
           actor::PromptGeminiPanelToolRequest::kModelFacingName,
           " instead)."}),
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue()
                   .Set("prompt", base::DictValue()
                                      .Set("type", "string")
                                      .Set("description",
                                           "Self-contained prompt or task "
                                           "instruction to send to the agent "
                                           "extension."))
                   .Set("agent_id",
                        base::DictValue()
                            .Set("type", "integer")
                            .Set("description",
                                 base::StrCat(
                                     {"Target installed agent ID. Optional if "
                                      "only one agent is installed. "
                                      "Available: ",
                                      agent_summary}))
                            .Set("enum", std::move(agent_enum))))
          .Set("required", std::move(required)),
      {});
  return ToolDefinition(std::move(delegate_task),
                        ToolDefinition::Behavior::kBlocking,
                        ToolDefinition::Verbalization::kStandard);
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

// Parses a DOM node ID argument (`param_name`) sent by the server. The model
// sees the argument as an integer, but the server post-processes it into a
// dictionary of the form
// {"document_id": <serialized_token>, "dom_node_id": <int>}.
base::expected<actor::PageTarget, std::string> ParseNodeIdArgument(
    const base::DictValue& arguments,
    std::string_view param_name) {
  const base::DictValue* node_id = arguments.FindDict(param_name);
  if (!node_id) {
    return base::unexpected(
        base::StrCat({"Missing ", param_name, " argument"}));
  }

  std::optional<int> dom_node_id = node_id->FindInt("dom_node_id");
  const std::string* document_id = node_id->FindString("document_id");
  if (!dom_node_id || !document_id) {
    return base::unexpected(base::StrCat(
        {param_name, " must contain dom_node_id and document_id"}));
  }

  return actor::PageTarget(actor::DomNode{.node_id = *dom_node_id,
                                          .document_identifier = *document_id});
}

ToolResponse DestinationRestrictionToToolError(PageRestrictionReason reason) {
  switch (reason) {
    case PageRestrictionReason::kEnterprisePolicy:
      return ToolResponse::Error(
          actor::mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy,
          "Destination URL is blocked by enterprise policy.");
    case PageRestrictionReason::kSafetyPolicy:
      return ToolResponse::Error(
          actor::mojom::ActionResultCode::kActionsBlockedForSiteRisk,
          "Destination URL is blocked by safety policy.");
    case PageRestrictionReason::kUnsupportedScheme:
    case PageRestrictionReason::kRendererUnavailable:
    case PageRestrictionReason::kOther:
      NOTREACHED();
  }
}

ToolResponse DisqualificationReasonToToolError(
    LinkDisqualificationReason reason) {
  switch (reason) {
    case LinkDisqualificationReason::kInteractionDisabled:
      return ToolResponse::Error(
          actor::mojom::ActionResultCode::kElementDisabled,
          "Target element is disabled.");
    case LinkDisqualificationReason::kNotAnchor:
    case LinkDisqualificationReason::kInteractiveAriaRole:
    case LinkDisqualificationReason::kMissingOrInvalidUrl:
    case LinkDisqualificationReason::kDisallowedScheme:
      return ToolResponse::Error(
          actor::mojom::ActionResultCode::kArgumentsInvalid,
          "new_tab is only supported for enabled HTTP(S) links.");
  }
}

std::optional<actor::ScrollPageToolRequest::Granularity> ParseScrollGranularity(
    std::string_view granularity) {
  using Granularity = actor::ScrollPageToolRequest::Granularity;
  if (granularity == "line") {
    return Granularity::kLine;
  }
  if (granularity == "page") {
    return Granularity::kPage;
  }
  if (granularity == "document") {
    return Granularity::kDocument;
  }
  return std::nullopt;
}

std::optional<actor::ScrollPageToolRequest::Direction> ParseScrollDirection(
    std::string_view direction) {
  using Direction = actor::ScrollPageToolRequest::Direction;
  if (direction == "up") {
    return Direction::kUp;
  }
  if (direction == "down") {
    return Direction::kDown;
  }
  if (direction == "left") {
    return Direction::kLeft;
  }
  if (direction == "right") {
    return Direction::kRight;
  }
  return std::nullopt;
}

// Validates that `document_id` resolves to an active frame in `contents`'s
// primary page whose inclusive ancestor chain up to the primary main frame is
// same-origin with a non-opaque main frame and has no sandbox flags. Returns an
// empty string_view when valid, or a snake_case failure reason for journaling.
// TODO(b/560191399): Share frame validation logic between type and click tools.
std::string_view ValidateTypeTargetFrame(content::WebContents& contents,
                                         std::string_view document_id) {
  if (document_id.empty()) {
    return "frame_not_active";
  }
  content::RenderFrameHost* target_frame =
      optimization_guide::GetRenderFrameForDocumentIdentifier(contents,
                                                              document_id);
  if (!target_frame) {
    return "frame_not_active";
  }
  if (&target_frame->GetPage() != &contents.GetPrimaryPage()) {
    return "not_in_primary_page";
  }
  content::RenderFrameHost* main_frame = contents.GetPrimaryMainFrame();
  const url::Origin& main_origin = main_frame->GetLastCommittedOrigin();
  if (main_origin.opaque()) {
    return "opaque_main_origin";
  }
  for (content::RenderFrameHost* rfh = target_frame; rfh;
       rfh = rfh->GetParent()) {
    if (rfh != main_frame &&
        !rfh->GetLastCommittedOrigin().IsSameOriginWith(main_origin)) {
      return "cross_origin_frame";
    }
    if (rfh->IsSandboxed(network::mojom::WebSandboxFlags::kAll)) {
      return "sandboxed_frame";
    }
  }
  return {};
}

// Returns `base::ok()` if `target` in `contents` is a qualifying search input
// that may be submitted with Enter, or a snake_case rejection reason otherwise.
base::expected<void, std::string_view> CanSubmitTypeTarget(
    content::WebContents& contents,
    const SessionControllerImpl::CachedPageContext* cached_page_context,
    const actor::DomNode& target) {
  if (std::string_view frame_error =
          ValidateTypeTargetFrame(contents, target.document_identifier);
      !frame_error.empty()) {
    return base::unexpected(frame_error);
  }
  if (!cached_page_context) {
    return base::unexpected("no_cached_apc");
  }
  if (cached_page_context->page.get() != &contents.GetPrimaryPage()) {
    return base::unexpected("stale_cached_apc");
  }
  std::optional<ResolvedApcNode> resolved = FindTargetNodeInApc(
      cached_page_context->apc, target.document_identifier, target.node_id);
  if (!resolved) {
    return base::unexpected("node_not_found");
  }
  if (!IsQualifyingSearchInput(*resolved)) {
    return base::unexpected("not_search_input");
  }
  return base::ok();
}

}  // namespace

ToolController::ToolController(SessionControllerImpl& session_controller)
    : session_controller_(session_controller) {
  // `site_based_search` only uses a site's search engine once the
  // TemplateURLService has loaded, and fails otherwise (see
  // `actor::SiteBasedSearchToolRequest::CreateTool()`). Start loading it now so
  // it's ready by the time the model asks for a search. No-op if it's already
  // loaded or loading.
  if (TemplateURLService* template_url_service =
          TemplateURLServiceFactory::GetForProfile(GetProfile())) {
    template_url_service->Load();
  }

  // Prewarm the engaged-sites cache so `OpenUrl` lookalike checks can run
  // synchronously once the model issues an `open_url` call.
  if (base::FeatureList::IsEnabled(kTtcOpenUrlValidation)) {
    LookalikeUrlService& lookalike_service =
        CHECK_DEREF(LookalikeUrlServiceFactory::GetForProfile(GetProfile()));
    if (lookalike_service.EngagedSitesNeedUpdating()) {
      lookalike_service.ForceUpdateEngagedSites(base::DoNothing());
    }
  }
}

ToolController::~ToolController() = default;

bool ToolController::IsIdle() const {
  return !in_flight_tool_call_ && pending_tool_calls_.empty();
}

void ToolController::OnModelTurnStarted() {
  ++current_turn_;
  current_turn_failed_ = false;
}

// The actor only runs one action at a time per task, so incoming batches are
// appended to `pending_tool_calls_` and run one at a time, in order.
void ToolController::ProcessToolCallBatch(
    std::vector<PendingToolCall> tool_calls) {
  CHECK(!tool_calls.empty());
  if (current_turn_failed_) {
    for (const PendingToolCall& tool_call : tool_calls) {
      session_controller_->GetJournal().Log(
          "TtcToolCallAborted", actor::JournalDetailsBuilder()
                                    .Add("name", tool_call.request.name)
                                    .Build());
    }
    for (PendingToolCall& tool_call : tool_calls) {
      std::move(tool_call.callback)
          .Run(ToolResponse::Error(
              actor::mojom::ActionResultCode::kActionsCancelled));
    }
    return;
  }

  const bool was_idle = IsIdle();
  for (PendingToolCall& tool_call : tool_calls) {
    session_controller_->GetJournal().Log(
        "TtcToolCallQueued",
        actor::JournalDetailsBuilder()
            .Add("name", tool_call.request.name)
            .Add("arguments",
                 base::WriteJson(tool_call.request.arguments).value_or(""))
            .Build());
    pending_tool_calls_.push_back(
        QueuedToolCall{std::move(tool_call), current_turn_});
  }
  if (was_idle) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&ToolController::RunNextToolCall,
                                  weak_factory_.GetWeakPtr()));
  }
}

void ToolController::RunNextToolCall() {
  CHECK(!in_flight_tool_call_);
  CHECK(!pending_tool_calls_.empty());
  in_flight_tool_call_.emplace(std::move(pending_tool_calls_.front()));
  pending_tool_calls_.pop_front();
  RunToolCall(in_flight_tool_call_->call.request,
              base::BindOnce(&ToolController::OnToolCallDone,
                             weak_factory_.GetWeakPtr()));
}

void ToolController::OnToolCallDone(ToolResponse response) {
  CHECK(in_flight_tool_call_);
#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  if (TtcToolCallTracer* tracer = session_controller_->tool_call_tracer()) {
    tracer->OnToolFinished(in_flight_tool_call_->call.request.call_id,
                           response);
  }
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  QueuedToolCall tool_call = std::move(*in_flight_tool_call_);
  in_flight_tool_call_.reset();

  // Queued calls from the failed turn may depend on a failed call, or follow a
  // call that ended the session, so they're dropped rather than run.
  const bool session_finished =
      session_controller_->GetSessionLifecycle() == SessionLifecycle::kFinished;
  if (!response.Ok() && tool_call.turn == current_turn_) {
    current_turn_failed_ = true;
  }
  std::vector<QueuedToolCall> aborted_tool_calls;
  if (!response.Ok() || session_finished) {
    while (!pending_tool_calls_.empty() &&
           (session_finished ||
            pending_tool_calls_.front().turn == tool_call.turn)) {
      QueuedToolCall aborted_tool_call = std::move(pending_tool_calls_.front());
      pending_tool_calls_.pop_front();
      session_controller_->GetJournal().Log(
          "TtcToolCallAborted",
          actor::JournalDetailsBuilder()
              .Add("name", aborted_tool_call.call.request.name)
              .Build());
      aborted_tool_calls.push_back(std::move(aborted_tool_call));
    }
  }

  // Start the next tool call asynchronously rather than from within the
  // previous call's completion, which may run synchronously from inside
  // RunToolCall() (e.g. on invalid arguments). This avoids reentrancy and
  // unbounded recursion when many queued calls fail synchronously.
  if (!pending_tool_calls_.empty()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&ToolController::RunNextToolCall,
                                  weak_factory_.GetWeakPtr()));
  }

  std::move(tool_call.call.callback).Run(std::move(response));
  for (QueuedToolCall& aborted_tool_call : aborted_tool_calls) {
    std::move(aborted_tool_call.call.callback)
        .Run(ToolResponse::Error(
            actor::mojom::ActionResultCode::kActionsCancelled));
  }
}

void ToolController::RunToolCall(const ToolRequest& tool_request,
                                 ToolResponseCallback callback) {
  // The task may have been stopped while this call was queued. Replace it
  // before journaling so that the call is journaled under the task it runs in.
  session_controller_->EnsureActorTaskCreated();
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(GetProfile());
  CHECK(actor_service);
  CHECK(actor_service->GetTask(session_controller_->GetActorTaskId()));

  callback = base::BindOnce(
      &OnToolCallFinished,
      session_controller_->GetJournal().BeginAsyncEvent(
          "TtcToolCall",
          actor::JournalDetailsBuilder()
              .Add("name", tool_request.name)
              .Add("arguments",
                   base::WriteJson(tool_request.arguments).value_or(""))
              .Build()),
      std::move(callback));
#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  if (TtcToolCallTracer* tracer = session_controller_->tool_call_tracer()) {
    tracer->OnToolDispatched(tool_request.call_id, tool_request.name,
                             tool_request.arguments);
  }
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)

  if (std::optional<actor::ToolId> tool_id =
          actor::ToolRegistry::NameToToolId(tool_request.name)) {
    switch (*tool_id) {
      case actor::ToolId::kGoBack:
        GoBack(std::move(callback));
        return;
      case actor::ToolId::kGoForward:
        GoForward(std::move(callback));
        return;
      case actor::ToolId::kReloadPage:
        ReloadPage(std::move(callback));
        return;
      case actor::ToolId::kFindAndHighlight:
        FindAndHighlight(tool_request.arguments, std::move(callback));
        return;
      case actor::ToolId::kPlayVideo:
        PlayVideo(std::move(callback));
        return;
      case actor::ToolId::kPauseVideo:
        PauseVideo(std::move(callback));
        return;
      case actor::ToolId::kSeekToTimestamp:
        SeekToTimestamp(tool_request.arguments, std::move(callback));
        return;
      case actor::ToolId::kTranslatePage:
        TranslatePage(tool_request.arguments, std::move(callback));
        return;
      case actor::ToolId::kPromptGeminiPanel:
        PromptGeminiPanel(tool_request.arguments, std::move(callback));
        return;
      case actor::ToolId::kCloseGeminiPanel:
        CloseGeminiPanel(std::move(callback));
        return;
      case actor::ToolId::kCloseTab:
        CloseCurrentTab(std::move(callback));
        return;
      case actor::ToolId::kCreateTab:
        CreateNewTab(std::move(callback));
        return;
      case actor::ToolId::kCloseWindow:
        if (SupportsWindowManagementTools()) {
          CloseCurrentWindow(std::move(callback));
          return;
        }
        break;
      case actor::ToolId::kCreateWindow:
        if (SupportsWindowManagementTools()) {
          CreateNewWindow(std::move(callback));
          return;
        }
        break;
      case actor::ToolId::kSwitchTab:
        SwitchTab(tool_request.arguments, std::move(callback));
        return;
      case actor::ToolId::kOpenUrl:
        OpenUrl(tool_request.arguments, std::move(callback));
        return;
      case actor::ToolId::kEnterFullscreen:
        SetFullscreen(/*fullscreen=*/true, std::move(callback));
        return;
      case actor::ToolId::kExitFullscreen:
        SetFullscreen(/*fullscreen=*/false, std::move(callback));
        return;
      case actor::ToolId::kOpenKnownPage:
        OpenKnownPage(tool_request.arguments, std::move(callback));
        return;
      case actor::ToolId::kSiteBasedSearch:
        SiteBasedSearch(tool_request.arguments, std::move(callback));
        return;
      case actor::ToolId::kGetScreenshot:
        if (base::FeatureList::IsEnabled(kTtcGetScreenshot)) {
          GetScreenshot(std::move(callback));
          return;
        }
        break;
      case actor::ToolId::kGetPointer:
        if (base::FeatureList::IsEnabled(actor::kActorGetPointerTool)) {
          GetPointer(std::move(callback));
          return;
        }
        break;
      case actor::ToolId::kUndoCloseTab:
        UndoCloseTab(std::move(callback));
        return;
      case actor::ToolId::kClick:
        Click(tool_request.arguments, std::move(callback));
        return;
      case actor::ToolId::kScrollPage:
        ScrollPage(tool_request.arguments, std::move(callback));
        return;
      case actor::ToolId::kType:
        Type(tool_request.arguments, std::move(callback));
        return;
      default:
        break;
    }
  }

  if (tool_request.name == "perform_search") {
    PerformSearch(tool_request.arguments, std::move(callback));
    return;
  }

  if (tool_request.name == "select_option") {
    SelectOption(tool_request.arguments, std::move(callback));
    return;
  }

  if (tool_request.name == "close_voice_interface") {
    CloseVoiceInterface(std::move(callback));
    return;
  }

#if BUILDFLAG(ENABLE_EXTENSIONS)
  if (tool_request.name == "delegate_task" &&
      base::FeatureList::IsEnabled(extensions_features::kApiAgentProvider)) {
    DelegateTask(tool_request.arguments, std::move(callback));
    return;
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

  std::move(callback).Run(ToolResponse::Error(
      actor::mojom::ActionResultCode::kToolUnknown, "Unsupported tool"));
}

std::vector<ToolDefinition> ToolController::GetToolDefinitions() {
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(GetProfile());
  CHECK(actor_service);

  static constexpr actor::ToolIdSet kSupportedToolIds = {
      actor::ToolId::kGoBack,
      actor::ToolId::kGoForward,
      actor::ToolId::kReloadPage,
      actor::ToolId::kFindAndHighlight,
      actor::ToolId::kPlayVideo,
      actor::ToolId::kPauseVideo,
      actor::ToolId::kSeekToTimestamp,
      actor::ToolId::kTranslatePage,
      actor::ToolId::kPromptGeminiPanel,
      actor::ToolId::kCloseGeminiPanel,
      actor::ToolId::kCloseTab,
      actor::ToolId::kCreateTab,
      actor::ToolId::kSwitchTab,
      actor::ToolId::kOpenUrl,
      actor::ToolId::kEnterFullscreen,
      actor::ToolId::kExitFullscreen,
      actor::ToolId::kOpenKnownPage,
      actor::ToolId::kSiteBasedSearch,
      actor::ToolId::kUndoCloseTab,
      actor::ToolId::kScrollPage,
      actor::ToolId::kType,
  };

  actor::ToolIdSet supported_tool_ids = kSupportedToolIds;
  if (SupportsWindowManagementTools()) {
    supported_tool_ids.Put(actor::ToolId::kCreateWindow);
  }
  if (base::FeatureList::IsEnabled(kTtcGetScreenshot)) {
    supported_tool_ids.Put(actor::ToolId::kGetScreenshot);
  }
  if (base::FeatureList::IsEnabled(actor::kActorGetPointerTool)) {
    supported_tool_ids.Put(actor::ToolId::kGetPointer);
  }
  std::vector<const actor::ToolDefinition*> actor_tools =
      actor_service->tool_registry().GetToolsByIds(supported_tool_ids);

  // Tools defined below rather than taken from the registry: perform_search,
  // click (exposes required new_tab), select_option, and
  // close_voice_interface; close_window where window tools are supported;
  // delegate_task when enabled and an agent extension is installed.
  constexpr size_t kNumLocalTools = 6;
  std::vector<ToolDefinition> tools;
  tools.reserve(actor_tools.size() + kNumLocalTools);
  for (const actor::ToolDefinition* actor_tool : actor_tools) {
    tools.push_back(FromActorToolDefinition(*actor_tool));
  }

  // Defined here rather than taken from the registry: default-engine search is
  // implemented by TemplateUrlSearchToolRequest with a nullopt site_url, which
  // is internal and not exposed in the registry. Defining perform_search
  // locally exposes a fixed-argument default-search tool to the model without
  // optional parameters.
  actor::ToolDeclaration perform_search(
      "perform_search", "Search using the default search engine.",
      base::DictValue()
          .Set("type", "object")
          .Set("properties", base::DictValue().Set(
                                 "query", base::DictValue()
                                              .Set("type", "string")
                                              .Set("description",
                                                   "The terms to search for.")))
          .Set("required", base::ListValue().Append("query")),
      {});
  tools.emplace_back(std::move(perform_search),
                     ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  // Defined here rather than taken from the registry: TTC's click tool exposes
  // a required `new_tab` boolean parameter for opening links in a new
  // background tab.
  actor::ToolDeclaration click(
      std::string(actor::ClickToolRequest::kModelFacingName),
      "Click or toggle an interactive element (such as a link, button, radio "
      "button, or checkbox) on the active webpage. Set new_tab to true to open "
      "a link in a new background tab while keeping the current tab open.",
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue()
                   .Set(actor::ClickToolRequest::kDomNodeIdParam,
                        base::DictValue()
                            .Set("type", "integer")
                            .Set("description",
                                 "The numeric DOM node ID of the target "
                                 "element (e.g. 101)."))
                   .Set("new_tab",
                        base::DictValue()
                            .Set("type", "boolean")
                            .Set("description",
                                 "If true, open the target link in a new "
                                 "background tab while keeping the current tab "
                                 "open. Only valid for links.")))
          .Set("required", base::ListValue()
                               .Append(actor::ClickToolRequest::kDomNodeIdParam)
                               .Append("new_tab")),
      {{std::string(actor::ClickToolRequest::kDomNodeIdParam),
        actor::ArgumentResolution::kDomNode}});
  tools.emplace_back(std::move(click), ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);
  // Defined here rather than taken from the registry: the registry's
  // select_option asks for an option's HTML value attribute, which isn't in
  // TTC's page context; TTC matches by visible option text instead.
  actor::ToolDeclaration select_option(
      "select_option",
      "Select an option from a dropdown (<select>) element on the active "
      "webpage.",
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue()
                   .Set("node_id", base::DictValue()
                                       .Set("type", "integer")
                                       .Set("description",
                                            "The numeric node ID of the target "
                                            "dropdown element (e.g. 101)."))
                   .Set("text", base::DictValue()
                                    .Set("type", "string")
                                    .Set("description",
                                         "The text of the <option> element to "
                                         "select.")))
          .Set("required", base::ListValue().Append("node_id").Append("text")),
      {{"node_id", actor::ArgumentResolution::kDomNode}});
  tools.emplace_back(std::move(select_option),
                     ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  // The tool takes no arguments, so its schema is left empty.
  actor::ToolDeclaration close_voice_interface(
      "close_voice_interface",
      "Stop the current voice session and close the voice assistant. Use "
      "this when the user asks to stop listening or says goodbye.",
      base::DictValue(), {});
  tools.emplace_back(std::move(close_voice_interface),
                     ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  if (SupportsWindowManagementTools()) {
    // Defined here rather than taken from the registry: the registry's
    // close_window takes a window_id, but the model has no window IDs. TTC
    // closes the window containing the tracked tab, as enter_fullscreen does.
    // The tool takes no arguments, so its schema is left empty.
    actor::ToolDeclaration close_window(
        std::string(actor::CloseWindowToolRequest::kModelFacingName),
        "Close the active browser window.", base::DictValue(), {});
    tools.emplace_back(std::move(close_window),
                       ToolDefinition::Behavior::kBlocking,
                       ToolDefinition::Verbalization::kSilentAction);
  }

#if BUILDFLAG(ENABLE_EXTENSIONS)
  if (base::FeatureList::IsEnabled(extensions_features::kApiAgentProvider)) {
    if (agent_provider::AgentProviderService* service =
            agent_provider::AgentProviderServiceFactory::GetForProfile(
                GetProfile())) {
      std::vector<agent_provider::AgentDescriptor> agents =
          service->GetRegisteredAgents();
      if (!agents.empty()) {
        SyncDelegateTaskAgentIds(agents, delegate_task_agent_ids_);
        tools.push_back(
            BuildDelegateTaskToolDefinition(agents, delegate_task_agent_ids_));
      }
    }
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

  return tools;
}

Profile* ToolController::GetProfile() {
  return session_controller_->GetProfile();
}

void ToolController::Click(const base::DictValue& arguments,
                           ToolResponseCallback callback) {
  base::expected<actor::PageTarget, std::string> page_target =
      ParseNodeIdArgument(arguments, actor::ClickToolRequest::kDomNodeIdParam);
  if (!page_target.has_value()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            page_target.error()));
    return;
  }

  std::optional<bool> open_in_new_tab = arguments.FindBool("new_tab");
  if (!open_in_new_tab) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing or invalid new_tab argument"));
    return;
  }

  // Regular clicks can target any interactive element, and
  // `ActorNavigationThrottle` gates same-tab navigations without opening a
  // stray tab. Only `new_tab = true` needs link qualification and pre-flight
  // URL checks.
  if (!*open_in_new_tab) {
    PerformActionOnTrackedContents(
        [&page_target](actor::ActorSurfaceHandle actor_surface_handle)
            -> std::unique_ptr<actor::ToolRequest> {
          return std::make_unique<actor::ClickToolRequest>(
              actor_surface_handle, *page_target,
              actor::mojom::ClickType::kLeft,
              actor::mojom::ClickCount::kSingle);
        },
        std::move(callback));
    return;
  }

  content::WebContents* contents =
      session_controller_->GetVoiceFocusedWebContents();
  if (!contents || !tabs::TabInterface::MaybeGetFromContents(contents)) {
    std::move(callback).Run(ToolResponse::Error(
        actor::mojom::ActionResultCode::kTabWentAway, "No active tab"));
    return;
  }

  actor::DomNode dom_node = std::get<actor::DomNode>(std::move(*page_target));
  content::Page& page = contents->GetPrimaryPage();
  const SessionControllerImpl::CachedPageContext* cached_page_context =
      session_controller_->cached_page_context();
  const optimization_guide::proto::AnnotatedPageContent* apc =
      cached_page_context && cached_page_context->page.get() == &page
          ? &cached_page_context->apc
          : nullptr;
  std::optional<ResolvedApcNode> resolved_node =
      apc ? FindTargetNodeInApc(*apc, dom_node.document_identifier,
                                dom_node.node_id)
          : std::nullopt;
  if (!resolved_node.has_value()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kInvalidDomNodeId,
                            "Target element not found on current page."));
    return;
  }

  base::expected<GURL, LinkDisqualificationReason> qualified_url =
      QualifySafeLink(*resolved_node);
  // Release `raw_ref` into `cached_page_context_->apc` before invoking
  // `callback` synchronously below.
  resolved_node.reset();
  if (!qualified_url.has_value()) {
    const LinkDisqualificationReason reason = qualified_url.error();
    session_controller_->GetJournal().Log(
        "TtcClickElementNewTabDisqualified",
        actor::JournalDetailsBuilder()
            .Add("reason", ToStringView(reason))
            .Build());
    std::move(callback).Run(DisqualificationReasonToToolError(reason));
    return;
  }

  content::RenderFrameHost* target_frame =
      optimization_guide::GetRenderFrameForDocumentIdentifier(
          *contents, dom_node.document_identifier);
  if (!target_frame || !target_frame->IsRenderFrameLive() ||
      target_frame->IsErrorDocument()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kFrameWentAway,
                            "Target frame is no longer active."));
    return;
  }

  // Pre-flight check the initial href before middle-clicking so blocked
  // destinations do not open a stray background tab.
  const GURL source_url = target_frame->GetLastCommittedOrigin()
                              .GetTupleOrPrecursorTupleIfOpaque()
                              .GetURL();
  const GURL destination_url = std::move(*qualified_url);
  const TtcKeyedService& ttc_service =
      CHECK_DEREF(TtcKeyedService::Get(GetProfile()));
  CHECK(!pending_click_callback_);
  pending_click_callback_ = std::move(callback);
  GetPageRestrictionForNavigation(
      source_url, destination_url, ttc_service.enterprise_policy_checker(),
      base::BindOnce(&ToolController::OnClickDestinationUrlChecked,
                     weak_factory_.GetWeakPtr(), std::move(dom_node),
                     destination_url));
}

void ToolController::OnClickDestinationUrlChecked(
    actor::DomNode dom_node,
    GURL destination_url,
    std::optional<PageRestrictionReason> restriction) {
  ToolResponseCallback callback = std::move(pending_click_callback_);
  CHECK(callback);
  if (session_controller_->GetSessionLifecycle() ==
      SessionLifecycle::kFinished) {
    std::move(callback).Run(ToolResponse::Error(
        actor::mojom::ActionResultCode::kActionsCancelled, "Session ended."));
    return;
  }

  if (restriction.has_value()) {
    session_controller_->GetJournal().Log(
        "TtcClickElementNewTabBlocked",
        actor::JournalDetailsBuilder()
            .Add("origin", url::Origin::Create(destination_url).Serialize())
            .Add("reason", *restriction)
            .Build());
    std::move(callback).Run(DestinationRestrictionToToolError(*restriction));
    return;
  }

  session_controller_->EnsureActorTaskCreated();
  PerformActionOnTrackedContents(
      [&dom_node](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::ClickToolRequest>(
            actor_surface_handle, actor::PageTarget(std::move(dom_node)),
            actor::mojom::ClickType::kMiddle, actor::mojom::ClickCount::kSingle,
            /*requires_opening_web_contents=*/true);
      },
      std::move(callback));
}

void ToolController::CloseCurrentTab(ToolResponseCallback callback) {
  PerformActionOnTrackedContents(
      [](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::CloseTabToolRequest>(
            actor_surface_handle);
      },
      std::move(callback));
}

void ToolController::CloseCurrentWindow(ToolResponseCallback callback) {
  PerformActionOnTrackedContents(
      [](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        // The tracked tab is always in a window, so this can't be null.
        const BrowserWindowInterface& browser =
            CHECK_DEREF(actor_surface_handle.GetTabHandle()
                            .Get()
                            ->GetBrowserWindowInterface());
        return std::make_unique<actor::CloseWindowToolRequest>(
            browser.GetSessionID().id());
      },
      std::move(callback));
}

void ToolController::CloseGeminiPanel(ToolResponseCallback callback) {
  PerformActionOnTrackedContents(
      [](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::CloseGeminiPanelToolRequest>(
            actor_surface_handle);
      },
      std::move(callback));
}

void ToolController::CloseVoiceInterface(ToolResponseCallback callback) {
  session_controller_->EndSessionAsync();
  std::move(callback).Run(ToolResponse::Success());
}

void ToolController::CreateNewTab(ToolResponseCallback callback) {
  // `actor::CreateTabToolRequest` opens an about:blank tab, so open the New
  // Tab Page in a new tab via `actor::OpenUrlToolRequest` instead, matching
  // what Ctrl/Cmd+T does.
  PerformActionOnTrackedContents(
      [](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::OpenUrlToolRequest>(
            actor_surface_handle, GURL(chrome::kChromeUINewTabURL),
            actor::OpenUrlToolRequest::TargetTab::kNewForegroundTab);
      },
      std::move(callback));
}

void ToolController::CreateNewWindow(ToolResponseCallback callback) {
  // The new window becomes active, so the session's tracked tab follows it.
  PerformAction(std::make_unique<actor::CreateWindowToolRequest>(),
                std::move(callback));
}

#if BUILDFLAG(ENABLE_EXTENSIONS)
void ToolController::DelegateTask(const base::DictValue& arguments,
                                  ToolResponseCallback callback) {
  CHECK(base::FeatureList::IsEnabled(extensions_features::kApiAgentProvider));
  agent_provider::AgentProviderService* service =
      agent_provider::AgentProviderServiceFactory::GetForProfile(GetProfile());
  if (!service) {
    std::move(callback).Run(
        ToolResponse::Error("Agent provider is not available."));
    return;
  }

  std::optional<std::string_view> prompt = arguments.FindStr("prompt");
  std::string trimmed_prompt =
      prompt ? std::string(base::TrimWhitespaceASCII(*prompt, base::TRIM_ALL))
             : std::string();
  if (trimmed_prompt.empty()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing or empty prompt argument"));
    return;
  }

  std::vector<agent_provider::AgentDescriptor> agents =
      service->GetRegisteredAgents();
  SyncDelegateTaskAgentIds(agents, delegate_task_agent_ids_);

  std::string extension_id;
  if (const base::Value* agent_id_val = arguments.Find("agent_id");
      agent_id_val && !agent_id_val->is_none()) {
    std::optional<int> handle = ParseDelegateTaskHandle(*agent_id_val);
    if (!handle.has_value()) {
      std::move(callback).Run(
          ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                              "Invalid agent_id argument"));
      return;
    }
    const size_t index = static_cast<size_t>(*handle - 1);
    if (index >= delegate_task_agent_ids_.size()) {
      std::move(callback).Run(ToolResponse::Error("Unknown agent_id"));
      return;
    }
    extension_id = delegate_task_agent_ids_[index];
  } else {
    if (agents.empty()) {
      std::move(callback).Run(ToolResponse::Error(
          "No enabled agent provider extension is available."));
      return;
    }
    if (agents.size() > 1) {
      std::move(callback).Run(
          ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                              "Missing agent_id argument when multiple agent "
                              "providers are installed."));
      return;
    }
    extension_id = agents.front().extension_id;
  }

  agent_provider::SendMessageRequest req;
  req.extension_id = std::move(extension_id);
  req.prompt = std::move(trimmed_prompt);

  CHECK(!delegate_task_callback_);
  const uint64_t seq = ++delegate_task_seq_;
  delegate_task_callback_ = std::move(callback);
  delegate_task_timeout_.Start(
      FROM_HERE, kDelegateTaskTimeout,
      base::BindOnce(&ToolController::OnDelegateTaskTimeout,
                     weak_factory_.GetWeakPtr(), seq));

  auto send_result = service->SendMessage(
      std::move(req), base::BindOnce(&ToolController::OnDelegateTaskSettled,
                                     weak_factory_.GetWeakPtr(), seq));
  if (!send_result.has_value()) {
    delegate_task_timeout_.Stop();
    if (delegate_task_callback_) {
      ToolResponseCallback cb = std::move(delegate_task_callback_);
      std::move(cb).Run(ToolResponse::Error(send_result.error()));
    }
  }
}

void ToolController::OnDelegateTaskSettled(
    uint64_t seq,
    const agent_provider::TaskRecord& record) {
  if (seq != delegate_task_seq_ || !delegate_task_callback_) {
    return;
  }
  delegate_task_timeout_.Stop();
  ToolResponseCallback cb = std::move(delegate_task_callback_);
  if (record.status == agent_provider::TaskStatus::kCompleted) {
    base::DictValue result;
    result.Set("response", record.response_text);
    if (std::optional<int> handle = FindDelegateTaskHandle(
            delegate_task_agent_ids_, record.extension_id)) {
      result.Set("agent_id", *handle);
    }
    std::move(cb).Run(ToolResponse::Success(std::move(result)));
    return;
  }
  std::move(cb).Run(ToolResponse::Error(record.error_message.empty()
                                            ? std::string("Agent task failed.")
                                            : record.error_message));
}

void ToolController::OnDelegateTaskTimeout(uint64_t seq) {
  if (seq != delegate_task_seq_ || !delegate_task_callback_) {
    return;
  }
  ToolResponseCallback cb = std::move(delegate_task_callback_);
  std::move(cb).Run(
      ToolResponse::Error("Timed out waiting for agent provider response."));
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

void ToolController::FindAndHighlight(const base::DictValue& arguments,
                                      ToolResponseCallback callback) {
  const std::string* query =
      arguments.FindString(actor::FindAndHighlightToolRequest::kQueryParam);
  if (!query) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing query argument"));
    return;
  }

  PerformActionOnTrackedContents(
      [&query](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::FindAndHighlightToolRequest>(
            actor_surface_handle, *query);
      },
      std::move(callback));
}

void ToolController::GetPointer(ToolResponseCallback callback) {
  callback = base::BindOnce(&ToolController::OnGetPointerDone,
                            weak_factory_.GetWeakPtr(), base::ElapsedTimer(),
                            std::move(callback));
  // Nothing is captured for a session that has ended.
  if (session_controller_->GetSessionLifecycle() ==
      SessionLifecycle::kFinished) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kActionsCancelled));
    return;
  }
  std::vector<actor::PointerLocation> locations =
      ResolvePointerLocations(*session_controller_);
  // The tool runs even if the user did not point. It asks for the snapshots
  // made as the user spoke, and if there are none it captures the page and
  // answers from where the pointer is or from what the user has selected,
  // which is only known from the capture.
  actor::PointerSnapshotSource snapshot_source;
  if (session_controller_->pointer_snapshot_cache()) {
    snapshot_source = base::BindRepeating(&ToolController::TakePointerSnapshots,
                                          weak_factory_.GetWeakPtr());
  }
  PerformActionOnTrackedContents(
      [&locations,
       &snapshot_source](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::GetPointerToolRequest>(
            actor_surface_handle, std::move(locations),
            actor::kActorGetPointerToolCaptureTimeout.Get(),
            std::move(snapshot_source));
      },
      std::move(callback));
}

void ToolController::TakePointerSnapshots(
    actor::PointerSnapshotsCallback callback) {
  // The cache lives as long as the session, and so as long as this.
  PointerSnapshotCache* cache = session_controller_->pointer_snapshot_cache();
  CHECK(cache);
  // This waits for the captures of words just spoken, if any are under way.
  cache->TakeSnapshots(base::BindOnce(&ToolController::OnPointerSnapshotsTaken,
                                      weak_factory_.GetWeakPtr(),
                                      std::move(callback)));
}

void ToolController::OnPointerSnapshotsTaken(
    actor::PointerSnapshotsCallback callback,
    std::vector<actor::PointerSnapshot> snapshots) {
  // Ending the session clears the snapshot cache, which answers a call that
  // was waiting on it with no snapshots. Nothing is captured for a session
  // that has ended, so the tool is told to give up rather than capture the
  // page.
  if (session_controller_->GetSessionLifecycle() ==
      SessionLifecycle::kFinished) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  std::move(callback).Run(std::move(snapshots));
}

void ToolController::OnGetPointerDone(base::ElapsedTimer timer,
                                      ToolResponseCallback callback,
                                      ToolResponse response) {
  RecordGetPointerResponse(*session_controller_, timer.Elapsed(), response);
  std::move(callback).Run(std::move(response));
}

void ToolController::GetScreenshot(ToolResponseCallback callback) {
  CHECK(base::FeatureList::IsEnabled(kTtcGetScreenshot));
  PerformActionOnTrackedContents(
      [](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::GetScreenshotToolRequest>(
            actor_surface_handle);
      },
      std::move(callback));
}

void ToolController::GoBack(ToolResponseCallback callback) {
  PerformActionOnTrackedContents(
      [](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::HistoryBackToolRequest>(
            actor_surface_handle);
      },
      std::move(callback));
}

void ToolController::GoForward(ToolResponseCallback callback) {
  PerformActionOnTrackedContents(
      [](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::HistoryForwardToolRequest>(
            actor_surface_handle);
      },
      std::move(callback));
}

void ToolController::OpenKnownPage(const base::DictValue& arguments,
                                   ToolResponseCallback callback) {
  const std::string* query =
      arguments.FindString(actor::OpenKnownPageToolRequest::kQueryParam);
  if (!query || query->empty()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing or empty query argument"));
    return;
  }

  PerformAction(std::make_unique<actor::OpenKnownPageToolRequest>(*query),
                std::move(callback));
}

void ToolController::OpenUrl(const base::DictValue& arguments,
                             ToolResponseCallback callback) {
  const std::string* url =
      arguments.FindString(actor::OpenUrlToolRequest::kUrlParam);
  if (!url || url->empty()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing or empty url argument"));
    return;
  }

  GURL parsed_url(*url);
  if (!parsed_url.is_valid()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Invalid url argument"));
    return;
  }

  std::optional<bool> new_tab =
      arguments.FindBool(actor::OpenUrlToolRequest::kNewTabParam);
  if (!new_tab) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing new_tab argument"));
    return;
  }

  if (base::FeatureList::IsEnabled(kTtcOpenUrlValidation)) {
    OpenUrlPolicyDecision decision = EvaluateOpenUrlPolicy(parsed_url);
    switch (decision.action) {
      case OpenUrlPolicyAction::kRejectScheme:
        RejectOpenUrl(decision.reason,
                      actor::mojom::ActionResultCode::kActionsBlockedForScheme,
                      "Only http, https, and New Tab Page URLs are supported",
                      std::move(callback));
        return;
      case OpenUrlPolicyAction::kRejectInvalid:
        RejectOpenUrl(decision.reason,
                      actor::mojom::ActionResultCode::kArgumentsInvalid,
                      "URL is not allowed", std::move(callback));
        return;
      case OpenUrlPolicyAction::kRejectLookalike:
        RejectOpenUrl(
            decision.reason,
            actor::mojom::ActionResultCode::kActionsBlockedForSiteRisk,
            "URL blocked as potential lookalike domain", std::move(callback));
        return;
      case OpenUrlPolicyAction::kAllow:
      case OpenUrlPolicyAction::kFallbackToSearch:
        break;
    }

    LookalikeUrlService& lookalike_service =
        CHECK_DEREF(LookalikeUrlServiceFactory::GetForProfile(GetProfile()));
    if (lookalike_service.NeedsEngagedSitesForCheck(parsed_url) &&
        lookalike_service.EngagedSitesNeedUpdating()) {
      lookalike_service.ForceUpdateEngagedSites(
          base::BindOnce(&ToolController::ContinueOpenUrlAfterLookalikeCheck,
                         weak_factory_.GetWeakPtr(), std::move(parsed_url),
                         *new_tab, std::move(decision), std::move(callback)));
      return;
    }
    ContinueOpenUrlAfterLookalikeCheck(
        std::move(parsed_url), *new_tab, std::move(decision),
        std::move(callback), lookalike_service.GetLatestEngagedSites());
    return;
  }

  PerformActionOnTrackedContents(
      [&parsed_url, &new_tab](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::OpenUrlToolRequest>(
            actor_surface_handle, parsed_url,
            *new_tab ? actor::OpenUrlToolRequest::TargetTab::kNewForegroundTab
                     : actor::OpenUrlToolRequest::TargetTab::kExistingTab);
      },
      std::move(callback));
}

void ToolController::ContinueOpenUrlAfterLookalikeCheck(
    GURL parsed_url,
    bool new_tab,
    OpenUrlPolicyDecision decision,
    ToolResponseCallback callback,
    const std::vector<lookalikes::DomainInfo>& engaged_sites) {
  LookalikeUrlService& lookalike_service =
      CHECK_DEREF(LookalikeUrlServiceFactory::GetForProfile(GetProfile()));
  const LookalikeUrlService::LookalikeUrlCheckResult lookalike_result =
      lookalike_service.CheckUrlForLookalikes(
          parsed_url, engaged_sites,
          /*stop_checking_on_allowlist_or_ignore=*/true);
  if (lookalike_result.action_type != lookalikes::LookalikeActionType::kNone &&
      lookalike_result.action_type !=
          lookalikes::LookalikeActionType::kRecordMetrics) {
    RejectOpenUrl(OpenUrlPolicyReason::kLookalikeDomain,
                  actor::mojom::ActionResultCode::kActionsBlockedForSiteRisk,
                  "URL blocked as potential lookalike domain",
                  std::move(callback));
    return;
  }

  CHECK(decision.action == OpenUrlPolicyAction::kAllow ||
        decision.action == OpenUrlPolicyAction::kFallbackToSearch);

  GURL target_url = std::move(parsed_url);
  if (decision.action == OpenUrlPolicyAction::kFallbackToSearch) {
    base::expected<GURL, actor::mojom::ActionResultPtr> search_url =
        actor::TemplateUrlSearchToolRequest::ResolveDefaultSearchUrl(
            *GetProfile(), decision.fallback_search_query);
    if (!search_url.has_value()) {
      std::move(callback).Run(ToolResponse::Error(search_url.error()->code,
                                                  search_url.error()->message));
      return;
    }
    session_controller_->GetJournal().Log(
        "TtcOpenUrlFallbackToSearch",
        actor::JournalDetailsBuilder()
            .Add("reason", ToStringView(decision.reason))
            .Add("query", decision.fallback_search_query)
            .Build());
    target_url = std::move(*search_url);
  }

  PerformActionOnTrackedContents(
      [&target_url, new_tab](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::OpenUrlToolRequest>(
            actor_surface_handle, target_url,
            new_tab ? actor::OpenUrlToolRequest::TargetTab::kNewForegroundTab
                    : actor::OpenUrlToolRequest::TargetTab::kExistingTab);
      },
      std::move(callback));
}

void ToolController::RejectOpenUrl(OpenUrlPolicyReason reason,
                                   actor::mojom::ActionResultCode code,
                                   std::string message,
                                   ToolResponseCallback callback) {
  session_controller_->GetJournal().Log("TtcOpenUrlRejected",
                                        actor::JournalDetailsBuilder()
                                            .Add("reason", ToStringView(reason))
                                            .Build());
  std::move(callback).Run(ToolResponse::Error(code, std::move(message)));
}

void ToolController::PauseVideo(ToolResponseCallback callback) {
  PerformActionOnTrackedContents(
      [](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        // TTC acts on the user's behalf, so use kUI (same as global media
        // controls).
        return std::make_unique<actor::PauseMediaToolRequest>(
            actor_surface_handle, content::MediaSession::SuspendType::kUI);
      },
      std::move(callback));
}

void ToolController::PerformSearch(const base::DictValue& arguments,
                                   ToolResponseCallback callback) {
  const std::string* query = arguments.FindString("query");
  if (!query) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing query argument"));
    return;
  }

  PerformActionOnTrackedContents(
      [&query](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::TemplateUrlSearchToolRequest>(
            actor_surface_handle, /*site_url=*/std::nullopt, *query);
      },
      std::move(callback));
}

void ToolController::PlayVideo(ToolResponseCallback callback) {
  PerformActionOnTrackedContents(
      [](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        // TTC acts on the user's behalf, so use kUI (same as global media
        // controls). This lets play_video resume media the user paused
        // themselves.
        return std::make_unique<actor::PlayMediaToolRequest>(
            actor_surface_handle, content::MediaSession::SuspendType::kUI);
      },
      std::move(callback));
}

void ToolController::PromptGeminiPanel(const base::DictValue& arguments,
                                       ToolResponseCallback callback) {
  const std::string* prompt =
      arguments.FindString(actor::PromptGeminiPanelToolRequest::kPromptParam);
  if (!prompt || prompt->empty()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing or empty prompt argument"));
    return;
  }

  PerformActionOnTrackedContents(
      [&prompt](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::PromptGeminiPanelToolRequest>(
            glic::InvokeWithAutoSubmitPasskeyProvider::GetPassKey(),
            actor_surface_handle, *prompt);
      },
      std::move(callback));
}

void ToolController::ReloadPage(ToolResponseCallback callback) {
  PerformActionOnTrackedContents(
      [](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::ReloadPageToolRequest>(
            actor_surface_handle);
      },
      std::move(callback));
}

void ToolController::ScrollPage(const base::DictValue& arguments,
                                ToolResponseCallback callback) {
  const std::string* granularity_arg =
      arguments.FindString(actor::ScrollPageToolRequest::kGranularityParam);
  std::optional<actor::ScrollPageToolRequest::Granularity> granularity =
      granularity_arg ? ParseScrollGranularity(*granularity_arg) : std::nullopt;
  if (!granularity) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing or invalid granularity argument"));
    return;
  }

  const std::string* direction_arg =
      arguments.FindString(actor::ScrollPageToolRequest::kDirectionParam);
  std::optional<actor::ScrollPageToolRequest::Direction> direction =
      direction_arg ? ParseScrollDirection(*direction_arg) : std::nullopt;
  if (!direction) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing or invalid direction argument"));
    return;
  }

  base::expected<actor::PageTarget, std::string> page_target =
      ParseNodeIdArgument(arguments,
                          actor::ScrollPageToolRequest::kDomNodeIdParam);
  if (!page_target.has_value()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            page_target.error()));
    return;
  }

  PerformActionOnTrackedContents(
      [&page_target, &granularity,
       &direction](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::ScrollPageToolRequest>(
            actor_surface_handle, *page_target, *granularity, *direction);
      },
      std::move(callback));
}

void ToolController::SeekToTimestamp(const base::DictValue& arguments,
                                     ToolResponseCallback callback) {
  const std::string* timecode =
      arguments.FindString(actor::SeekMediaToolRequest::kTimecodeParam);
  if (!timecode) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing timecode argument"));
    return;
  }

  std::optional<base::TimeDelta> seek_time =
      actor::SeekMediaToolRequest::FromTimecode(*timecode);
  if (!seek_time) {
    std::move(callback).Run(ToolResponse::Error(
        actor::mojom::ActionResultCode::kArgumentsInvalid, "Invalid timecode"));
    return;
  }

  PerformActionOnTrackedContents(
      [&seek_time](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::SeekMediaToolRequest>(
            actor_surface_handle, *seek_time);
      },
      std::move(callback));
}

void ToolController::SelectOption(const base::DictValue& arguments,
                                  ToolResponseCallback callback) {
  base::expected<actor::PageTarget, std::string> page_target =
      ParseNodeIdArgument(arguments, "node_id");
  if (!page_target.has_value()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            page_target.error()));
    return;
  }

  const std::string* text = arguments.FindString("text");
  if (!text) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing text argument"));
    return;
  }

  // In Ttc options are selected based on visible text.
  PerformActionOnTrackedContents(
      [&page_target, &text](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::SelectToolRequest>(
            actor_surface_handle, *page_target, *text,
            actor::mojom::SelectAction::OptionMatchMode::kText);
      },
      std::move(callback));
}

void ToolController::SetFullscreen(bool fullscreen,
                                   ToolResponseCallback callback) {
  PerformActionOnTrackedContents(
      [fullscreen](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        // The tracked tab is always in a window, so this can't be null.
        const BrowserWindowInterface& browser =
            CHECK_DEREF(actor_surface_handle.GetTabHandle()
                            .Get()
                            ->GetBrowserWindowInterface());
        const int32_t window_id = browser.GetSessionID().id();
        if (fullscreen) {
          return std::make_unique<actor::EnterFullscreenToolRequest>(window_id);
        }
        return std::make_unique<actor::ExitFullscreenToolRequest>(window_id);
      },
      std::move(callback));
}

void ToolController::SiteBasedSearch(const base::DictValue& arguments,
                                     ToolResponseCallback callback) {
  const std::string* url =
      arguments.FindString(actor::SiteBasedSearchToolRequest::kUrlParam);
  if (!url || url->empty()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing or empty url argument"));
    return;
  }

  const std::string* query =
      arguments.FindString(actor::SiteBasedSearchToolRequest::kQueryParam);
  if (!query || query->empty()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing or empty query argument"));
    return;
  }

  // The model often names a site without a scheme (e.g. "amazon.com").
  GURL site_url(*url);
  if (!site_url.is_valid() || !site_url.has_host()) {
    site_url = GURL(base::StrCat({url::kHttpsScheme, "://", *url}));
  }

  PerformActionOnTrackedContents(
      [&site_url, &query](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::SiteBasedSearchToolRequest>(
            actor_surface_handle, site_url, *query);
      },
      std::move(callback));
}

void ToolController::SwitchTab(const base::DictValue& arguments,
                               ToolResponseCallback callback) {
  const std::string* query =
      arguments.FindString(actor::SwitchTabToolRequest::kQueryParam);
  if (!query || query->empty()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing or empty query argument"));
    return;
  }

  PerformAction(std::make_unique<actor::SwitchTabToolRequest>(*query),
                std::move(callback));
}

void ToolController::TranslatePage(const base::DictValue& arguments,
                                   ToolResponseCallback callback) {
  // If `target_language` is empty, the page is translated to the user's
  // preferred language.
  const std::string* target_language = arguments.FindString(
      actor::TranslatePageToolRequest::kTargetLanguageParam);
  if (!target_language) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing target_language argument"));
    return;
  }

  PerformActionOnTrackedContents(
      [&target_language](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::TranslatePageToolRequest>(
            actor_surface_handle, *target_language);
      },
      std::move(callback));
}

void ToolController::Type(const base::DictValue& arguments,
                          ToolResponseCallback callback) {
  base::expected<actor::PageTarget, std::string> page_target =
      ParseNodeIdArgument(arguments, actor::TypeToolRequest::kDomNodeIdParam);
  if (!page_target.has_value()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            page_target.error()));
    return;
  }

  std::optional<std::string_view> text =
      arguments.FindStr(actor::TypeToolRequest::kTextParam);
  if (!text) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing text argument"));
    return;
  }

  std::optional<bool> follow_by_enter =
      arguments.FindBool(actor::TypeToolRequest::kFollowByEnterParam);
  if (!follow_by_enter) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing follow_by_enter argument"));
    return;
  }

  bool effective_follow_by_enter = false;
  ToolResponseCallback response_callback = std::move(callback);
  if (*follow_by_enter) {
    content::WebContents* contents =
        session_controller_->GetVoiceFocusedWebContents();
    if (!contents) {
      std::move(response_callback)
          .Run(ToolResponse::Error(actor::mojom::ActionResultCode::kTabWentAway,
                                   "No active tab"));
      return;
    }

    const base::expected<void, std::string_view> submit_result =
        CanSubmitTypeTarget(*contents,
                            session_controller_->cached_page_context(),
                            std::get<actor::DomNode>(*page_target));
    effective_follow_by_enter = submit_result.has_value();
    const std::string_view submit_decision =
        effective_follow_by_enter ? "search_input" : submit_result.error();

    session_controller_->GetJournal().Log(
        "TtcTypeSubmitDecision",
        actor::JournalDetailsBuilder()
            .Add("follow_by_enter", effective_follow_by_enter)
            .Add("reason", submit_decision)
            .Build());

    if (!effective_follow_by_enter) {
      // Only report `submitted: false` when policy strips a requested
      // `follow_by_enter = true`. Omit `submitted` when
      // `effective_follow_by_enter` is true because `TypeTool`'s `PasteText`
      // fallback (for emojis, non-Latin scripts, or long text) succeeds without
      // pressing Enter and does not report that back in `ActionResult`.
      // TODO(b/586630950): Post-MVP, consider gating non-qualifying
      // `follow_by_enter` requests on HOTL confirmation instead of failing
      // closed with `submitted: false`.
      response_callback =
          base::BindOnce([](ToolResponse response) {
            if (!response.Ok()) {
              return response;
            }
            // The type tool never returns an image.
            CHECK(!response.visual_content());
            return ToolResponse::Success(
                std::move(response).TakeResult().Set("submitted", false));
          }).Then(std::move(response_callback));
    }
  }

  PerformActionOnTrackedContents(
      [&page_target, text = *text, effective_follow_by_enter](
          actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::TypeToolRequest>(
            actor_surface_handle, *page_target, text, effective_follow_by_enter,
            actor::TypeToolRequest::Mode::kReplace);
      },
      std::move(response_callback));
}

void ToolController::UndoCloseTab(ToolResponseCallback callback) {
  PerformAction(std::make_unique<actor::UndoCloseTabToolRequest>(),
                std::move(callback));
}

void ToolController::PerformActionOnTrackedContents(
    base::FunctionRef<std::unique_ptr<actor::ToolRequest>(
        actor::ActorSurfaceHandle)> create_action,
    ToolResponseCallback callback) {
  // Resolved via the session's VoiceFocusedContentsTracker rather than a
  // TabStripModel, which Android doesn't have.
  content::WebContents* contents =
      session_controller_->GetVoiceFocusedWebContents();
  tabs::TabInterface* active_tab =
      contents ? tabs::TabInterface::MaybeGetFromContents(contents) : nullptr;
  actor::ActorSurfaceHandle actor_surface_handle;
  if (active_tab) {
    actor_surface_handle =
        actor::ActorSurfaceHandle::From(active_tab->GetHandle());
  }
  if (actor_surface_handle.is_null()) {
    std::move(callback).Run(ToolResponse::Error(
        actor::mojom::ActionResultCode::kTabWentAway, "No active tab"));
    return;
  }
#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  // Every actor tool that acts on the tracked contents runs through here, so
  // no tool has to say which tab it acts on.
  if (TtcToolCallTracer* tracer = session_controller_->tool_call_tracer()) {
    tracer->OnToolTarget(in_flight_tool_call_->call.request.call_id, *contents);
  }
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)

  PerformAction(create_action(actor_surface_handle), std::move(callback));
}

void ToolController::PerformAction(std::unique_ptr<actor::ToolRequest> action,
                                   ToolResponseCallback callback) {
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(GetProfile());
  CHECK(actor_service);

  // TTC currently doesn't record and send an observation for the page after
  // acting, so there's no need to wait for the page to settle before responding
  // to the model.
  action->SetSkipObservationDelay(true);

  std::vector<std::unique_ptr<actor::ToolRequest>> actions;
  actions.push_back(std::move(action));

  actor_service->PerformActions(
      session_controller_->GetActorTaskId(), std::move(actions),
      actor::ActorTaskMetadata(),
      base::BindOnce(&ToolController::OnActionsFinished,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

void ToolController::OnActionsFinished(
    ToolResponseCallback callback,
    std::vector<actor::ToolResultWithLatencyInfo> results,
    actor::TabObservationStrategy strategy) {
  CHECK(!results.empty());

  const actor::ToolResult& tool_result = results[0].tool_result;
  if (!tool_result.Ok()) {
    const actor::ToolError& error = *tool_result.error();
    std::move(callback).Run(
        ToolResponse::Error(error.code, error.message.value_or(std::string())));
    return;
  }

  const actor::ToolResultData* data = tool_result.data();
  if (!data) {
    std::move(callback).Run(ToolResponse::Success());
    return;
  }

  std::optional<actor::ToolResultImage> image = data->GetImage();
  if (!image) {
    std::move(callback).Run(ToolResponse::Success(data->ToDict()));
    return;
  }

  // The image is sent to the model as visual content, i.e. as image bytes
  // next to the result, so the result only describes it.
  std::move(callback).Run(ToolResponse::Success(
      data->ToDict(),
      VisualContent{.image_data = base::ToVector(image->data),
                    .mime_type = std::string(image->mime_type)}));
}

}  // namespace ttc
