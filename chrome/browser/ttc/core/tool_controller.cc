// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/tool_controller.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_writer.h"
#include "base/location.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_tab_data.h"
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
#include "chrome/browser/actor/tools/perform_search_tool_request.h"
#include "chrome/browser/actor/tools/registry/tool_definition.h"
#include "chrome/browser/actor/tools/registry/tool_registry.h"
#include "chrome/browser/actor/tools/scroll_tool_request.h"
#include "chrome/browser/actor/tools/select_tool_request.h"
#include "chrome/browser/actor/tools/site_based_search_tool_request.h"
#include "chrome/browser/actor/tools/switch_tab_tool_request.h"
#include "chrome/browser/actor/tools/tab_management_tool_request.h"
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
#include "chrome/browser/ttc/core/buildflags.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/get_pointer_tool.h"
#include "chrome/browser/ttc/core/open_url_policy.h"
#include "chrome/browser/ttc/core/page_context_util.h"
#include "chrome/browser/ttc/core/pointer_snapshot_cache.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/session_journal_impl.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/webui_url_constants.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/core/shared_types.h"
#include "components/actor/core/tool_declaration.h"
#include "components/lookalikes/core/lookalike_url_util.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/search_engines/template_url_service.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/media_session.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#endif

#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
#include "chrome/browser/ttc/debug/ttc_tool_call_tracer.h"
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)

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
  ToolDefinition tool;
  tool.name = actor_tool.declaration.name;
  tool.description = actor_tool.declaration.description;
  tool.parameters_json_schema =
      actor_tool.declaration.parameters_json_schema.Clone();
  tool.behavior = ToolDefinition::Behavior::kBlocking;
  // The model speaks about what these tools return.
  tool.verbalization = (actor_tool.id == actor::ToolId::kFindAndHighlight ||
                        actor_tool.id == actor::ToolId::kGetScreenshot ||
                        actor_tool.id == actor::ToolId::kGetPointer)
                           ? ToolDefinition::Verbalization::kStandard
                           : ToolDefinition::Verbalization::kSilentAction;
  return tool;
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

// Parses the `node_id` argument sent by the server. The model sees `node_id`
// as an integer, but the server post-processes it into a dictionary of the
// form {"document_id": <serialized_token>, "dom_node_id": <int>}.
base::expected<actor::PageTarget, std::string> ParseNodeIdArgument(
    const base::DictValue& arguments) {
  const base::DictValue* node_id = arguments.FindDict("node_id");
  if (!node_id) {
    return base::unexpected("Missing node_id argument");
  }

  std::optional<int> dom_node_id = node_id->FindInt("dom_node_id");
  const std::string* document_id = node_id->FindString("document_id");
  if (!dom_node_id || !document_id) {
    return base::unexpected("node_id must contain dom_node_id and document_id");
  }

  return actor::PageTarget(actor::DomNode{.node_id = *dom_node_id,
                                          .document_identifier = *document_id});
}

std::optional<actor::ScrollPageToolRequest::Granularity> ParseScrollGranularity(
    std::string_view granularity) {
  using Granularity = actor::ScrollPageToolRequest::Granularity;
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

// The actor only runs one action at a time per task, so the calls in a batch
// are queued and run one at a time, in order.
void ToolController::ProcessToolCallBatch(
    std::vector<PendingToolCall> tool_calls) {
  CHECK(!tool_calls.empty());
  if (!IsIdle()) {
    session_controller_->GetJournal().Log(
        "TtcToolCallBatchRejected",
        actor::JournalDetailsBuilder().Add("size", tool_calls.size()).Build());
    for (PendingToolCall& tool_call : tool_calls) {
      std::move(tool_call.callback)
          .Run(ToolResponse::Error(
              actor::mojom::ActionResultCode::kExecutorBusy));
    }
    return;
  }

  for (PendingToolCall& tool_call : tool_calls) {
    session_controller_->GetJournal().Log(
        "TtcToolCallQueued",
        actor::JournalDetailsBuilder()
            .Add("name", tool_call.request.name)
            .Add("arguments",
                 base::WriteJson(tool_call.request.arguments).value_or(""))
            .Build());
    pending_tool_calls_.push_back(std::move(tool_call));
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&ToolController::RunNextToolCall,
                                weak_factory_.GetWeakPtr()));
}

void ToolController::RunNextToolCall() {
  CHECK(!in_flight_tool_call_);
  CHECK(!pending_tool_calls_.empty());
  in_flight_tool_call_.emplace(std::move(pending_tool_calls_.front()));
  pending_tool_calls_.pop_front();
  RunToolCall(in_flight_tool_call_->request,
              base::BindOnce(&ToolController::OnToolCallDone,
                             weak_factory_.GetWeakPtr()));
}

void ToolController::OnToolCallDone(ToolResponse response) {
  CHECK(in_flight_tool_call_);
#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  if (TtcToolCallTracer* tracer = session_controller_->tool_call_tracer()) {
    tracer->OnToolFinished(in_flight_tool_call_->request.call_id, response);
  }
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  PendingToolCall tool_call = std::move(*in_flight_tool_call_);
  in_flight_tool_call_.reset();

  // Queued calls may depend on a failed call, or follow a call that ended the
  // session, so they're dropped rather than run.
  std::vector<PendingToolCall> aborted_tool_calls;
  if (!response.Ok() || session_controller_->GetSessionLifecycle() ==
                            SessionLifecycle::kFinished) {
    for (PendingToolCall& aborted_tool_call : pending_tool_calls_) {
      session_controller_->GetJournal().Log(
          "TtcToolCallAborted", actor::JournalDetailsBuilder()
                                    .Add("name", aborted_tool_call.request.name)
                                    .Build());
      aborted_tool_calls.push_back(std::move(aborted_tool_call));
    }
    pending_tool_calls_.clear();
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

  std::move(tool_call.callback).Run(std::move(response));
  for (PendingToolCall& aborted_tool_call : aborted_tool_calls) {
    std::move(aborted_tool_call.callback)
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
      case actor::ToolId::kPerformSearch:
        PerformSearch(tool_request.arguments, std::move(callback));
        return;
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
        GetScreenshot(std::move(callback));
        return;
      case actor::ToolId::kGetPointer:
        if (base::FeatureList::IsEnabled(actor::kActorGetPointerTool)) {
          GetPointer(std::move(callback));
          return;
        }
        break;
      case actor::ToolId::kUndoCloseTab:
        UndoCloseTab(std::move(callback));
        return;
      default:
        break;
    }
  }

  // TODO(b/573150754): Migrate click_element, set_text, select_option, and
  // scroll_page to kClick, kType, kSelectOption, and kScrollPage once MES
  // supports rewriting dom_node_id for TOCTOU checks.
  if (tool_request.name == "click_element") {
    ClickElement(tool_request.arguments, std::move(callback));
    return;
  }

  if (tool_request.name == "set_text") {
    SetText(tool_request.arguments, std::move(callback));
    return;
  }

  if (tool_request.name == "select_option") {
    SelectOption(tool_request.arguments, std::move(callback));
    return;
  }

  if (tool_request.name == "scroll_page") {
    ScrollPage(tool_request.arguments, std::move(callback));
    return;
  }

  if (tool_request.name == "close_voice_interface") {
    CloseVoiceInterface(std::move(callback));
    return;
  }

  std::move(callback).Run(ToolResponse::Error(
      actor::mojom::ActionResultCode::kToolUnknown, "Unsupported tool"));
}

std::vector<ToolDefinition> ToolController::GetToolDefinitions() {
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(GetProfile());
  CHECK(actor_service);

  // TODO(b/573150754): Add kClick, kType, and kSelectOption once MES supports
  // rewriting dom_node_id for TOCTOU checks and RunToolCall() dispatches
  // their registry names.
  static constexpr actor::ToolIdSet kSupportedToolIds = {
      actor::ToolId::kPerformSearch,    actor::ToolId::kGoBack,
      actor::ToolId::kGoForward,        actor::ToolId::kReloadPage,
      actor::ToolId::kFindAndHighlight, actor::ToolId::kPlayVideo,
      actor::ToolId::kPauseVideo,       actor::ToolId::kSeekToTimestamp,
      actor::ToolId::kTranslatePage,    actor::ToolId::kPromptGeminiPanel,
      actor::ToolId::kCloseGeminiPanel, actor::ToolId::kCloseTab,
      actor::ToolId::kCreateTab,        actor::ToolId::kSwitchTab,
      actor::ToolId::kOpenUrl,          actor::ToolId::kEnterFullscreen,
      actor::ToolId::kExitFullscreen,   actor::ToolId::kOpenKnownPage,
      actor::ToolId::kSiteBasedSearch,  actor::ToolId::kGetScreenshot,
      actor::ToolId::kUndoCloseTab,
  };

  actor::ToolIdSet supported_tool_ids = kSupportedToolIds;
  if (SupportsWindowManagementTools()) {
    supported_tool_ids.Put(actor::ToolId::kCreateWindow);
  }
  if (base::FeatureList::IsEnabled(actor::kActorGetPointerTool)) {
    supported_tool_ids.Put(actor::ToolId::kGetPointer);
  }
  std::vector<const actor::ToolDefinition*> actor_tools =
      actor_service->tool_registry().GetToolsByIds(supported_tool_ids);

  // Tools defined below rather than taken from the registry: the legacy
  // click_element, set_text, select_option, scroll_page, and
  // close_voice_interface; close_window where window tools are supported.
  constexpr size_t kNumLocalTools = 6;
  std::vector<ToolDefinition> tools;
  tools.reserve(actor_tools.size() + kNumLocalTools);
  for (const actor::ToolDefinition* actor_tool : actor_tools) {
    tools.push_back(FromActorToolDefinition(*actor_tool));
  }

  // TODO(b/573150754): Remove legacy click_element, set_text, select_option,
  // and scroll_page definitions once MES supports rewriting dom_node_id for
  // TOCTOU checks and RunToolCall() dispatches kClick, kType,
  // kSelectOption, and kScrollPage.
  ToolDefinition click_element;
  click_element.name = "click_element";
  click_element.description =
      "Click or toggle an interactive element (such as a button, radio "
      "button, or checkbox) on the active webpage.";
  click_element.parameters_json_schema =
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue().Set("node_id",
                                     base::DictValue()
                                         .Set("type", "integer")
                                         .Set("description",
                                              "The numeric node ID of the "
                                              "target element (e.g. 101).")))
          .Set("required", base::ListValue().Append("node_id"));
  click_element.behavior = ToolDefinition::Behavior::kBlocking;
  click_element.verbalization = ToolDefinition::Verbalization::kSilentAction;
  tools.push_back(std::move(click_element));

  ToolDefinition set_text;
  set_text.name = "set_text";
  set_text.description =
      "Replace the contents of a text input field (such as a text box or text "
      "area) on the active webpage with the given text.";
  set_text.parameters_json_schema =
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue()
                   .Set("node_id",
                        base::DictValue()
                            .Set("type", "integer")
                            .Set("description",
                                 "The numeric node ID of the target input "
                                 "field (e.g. 101)."))
                   .Set("text",
                        base::DictValue()
                            .Set("type", "string")
                            .Set("description",
                                 "The text to enter into the input field.")))
          .Set("required", base::ListValue().Append("node_id").Append("text"));
  set_text.behavior = ToolDefinition::Behavior::kBlocking;
  set_text.verbalization = ToolDefinition::Verbalization::kSilentAction;
  tools.push_back(std::move(set_text));

  ToolDefinition select_option;
  select_option.name = "select_option";
  select_option.description =
      "Select an option from a dropdown (<select>) element on the active "
      "webpage.";
  select_option.parameters_json_schema =
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue()
                   .Set("node_id",
                        base::DictValue()
                            .Set("type", "integer")
                            .Set("description",
                                 "The numeric node ID of the target dropdown "
                                 "element (e.g. 101)."))
                   .Set("text", base::DictValue()
                                    .Set("type", "string")
                                    .Set("description",
                                         "The text of the <option> element to "
                                         "select.")))
          .Set("required", base::ListValue().Append("node_id").Append("text"));
  select_option.behavior = ToolDefinition::Behavior::kBlocking;
  select_option.verbalization = ToolDefinition::Verbalization::kSilentAction;
  tools.push_back(std::move(select_option));

  ToolDefinition scroll_page;
  scroll_page.name = "scroll_page";
  scroll_page.description =
      "Scrolls the page or a specific scrollable element in the given "
      "direction by one page, or all the way to its start or end.";
  scroll_page.parameters_json_schema =
      base::DictValue()
          .Set("type", "object")
          .Set(
              "properties",
              base::DictValue()
                  .Set("granularity",
                       base::DictValue()
                           .Set("type", "string")
                           .Set("description",
                                "The units to scroll by. \"page\" scrolls by "
                                "one page of the scroller. \"document\" "
                                "scrolls to the start or end of the "
                                "scroller.")
                           .Set("enum", base::ListValue().Append("page").Append(
                                            "document")))
                  .Set("direction",
                       base::DictValue()
                           .Set("type", "string")
                           .Set("description", "The direction to scroll.")
                           .Set("enum", base::ListValue()
                                            .Append("up")
                                            .Append("down")
                                            .Append("left")
                                            .Append("right")))
                  .Set("node_id",
                       base::DictValue()
                           .Set("type", "integer")
                           .Set("description",
                                "The DOM node ID of the scrollable element, "
                                "or 0 to scroll the main viewport.")))
          .Set("required", base::ListValue()
                               .Append("granularity")
                               .Append("direction")
                               .Append("node_id"));
  scroll_page.behavior = ToolDefinition::Behavior::kBlocking;
  scroll_page.verbalization = ToolDefinition::Verbalization::kSilentAction;
  tools.push_back(std::move(scroll_page));

  ToolDefinition close_voice_interface;
  close_voice_interface.name = "close_voice_interface";
  close_voice_interface.description =
      "Stop the current voice session and close the voice assistant. Use this "
      "when the user asks to stop listening or says goodbye.";
  // The tool takes no arguments, so its schema is left empty.
  close_voice_interface.behavior = ToolDefinition::Behavior::kBlocking;
  close_voice_interface.verbalization =
      ToolDefinition::Verbalization::kSilentAction;
  tools.push_back(std::move(close_voice_interface));

  if (SupportsWindowManagementTools()) {
    // Defined here rather than taken from the registry: the registry's
    // close_window takes a window_id, but the model has no window IDs. TTC
    // closes the window containing the tracked tab, as enter_fullscreen does.
    ToolDefinition close_window;
    close_window.name =
        std::string(actor::CloseWindowToolRequest::kModelFacingName);
    close_window.description = "Close the active browser window.";
    // The tool takes no arguments, so its schema is left empty.
    close_window.behavior = ToolDefinition::Behavior::kBlocking;
    close_window.verbalization = ToolDefinition::Verbalization::kSilentAction;
    tools.push_back(std::move(close_window));
  }

  return tools;
}

Profile* ToolController::GetProfile() {
  return session_controller_->GetProfile();
}

void ToolController::ClickElement(const base::DictValue& arguments,
                                  ToolResponseCallback callback) {
  base::expected<actor::PageTarget, std::string> page_target =
      ParseNodeIdArgument(arguments);
  if (!page_target.has_value()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            page_target.error()));
    return;
  }

#if !BUILDFLAG(IS_ANDROID)
  if (base::FeatureList::IsEnabled(kTtcHotlClickConfirmation)) {
    content::WebContents* contents =
        session_controller_->GetVoiceFocusedWebContents();
    tabs::TabInterface* active_tab =
        contents ? tabs::TabInterface::MaybeGetFromContents(contents) : nullptr;
    actor::ActorSurfaceHandle surface_handle =
        active_tab ? actor::ActorSurfaceHandle::From(active_tab->GetHandle())
                   : actor::ActorSurfaceHandle();
    if (surface_handle.is_null()) {
      std::move(callback).Run(ToolResponse::Error(
          actor::mojom::ActionResultCode::kTabWentAway, "No active tab"));
      return;
    }
    optimization_guide::GetAIPageContent(
        contents, CreateActionablePageContentOptions(),
        base::BindOnce(&ToolController::OnClickPageContentFetched,
                       weak_factory_.GetWeakPtr(), surface_handle,
                       std::move(*page_target), std::move(callback)));
    return;
  }
#endif

  PerformActionOnTrackedContents(
      [&page_target](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::ClickToolRequest>(
            actor_surface_handle, *page_target, actor::mojom::ClickType::kLeft,
            actor::mojom::ClickCount::kSingle);
      },
      std::move(callback));
}

#if !BUILDFLAG(IS_ANDROID)
void ToolController::OnClickPageContentFetched(
    actor::ActorSurfaceHandle surface_handle,
    actor::PageTarget page_target,
    ToolResponseCallback callback,
    optimization_guide::AIPageContentResultOrError result) {
  session_controller_->EnsureActorTaskCreated();
  tabs::TabInterface* tab = surface_handle.GetTabHandle().Get();
  if (!tab ||
      tab->GetContents() != session_controller_->GetVoiceFocusedWebContents()) {
    std::move(callback).Run(ToolResponse::Error(
        actor::mojom::ActionResultCode::kTabWentAway, "Active tab changed"));
    return;
  }
  auto* tab_data = actor::ActorTabData::From(surface_handle);
  if (!result.has_value() || !tab_data) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kActionsCancelled,
                            "No target to confirm."));
    return;
  }
  tab_data->DidObserveContent(*result, actor::ApcSource::kActor);
  PerformActionOnTrackedContents(
      [&page_target](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::ClickToolRequest>(
            actor_surface_handle, page_target, actor::mojom::ClickType::kLeft,
            actor::mojom::ClickCount::kSingle);
      },
      std::move(callback));
}
#endif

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
        actor::PerformSearchToolRequest::ResolveDefaultSearchUrl(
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
  const std::string* query =
      arguments.FindString(actor::PerformSearchToolRequest::kQueryParam);
  if (!query) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing query argument"));
    return;
  }

  PerformActionOnTrackedContents(
      [&query](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::PerformSearchToolRequest>(
            actor_surface_handle, *query);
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
      ParseNodeIdArgument(arguments);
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
      ParseNodeIdArgument(arguments);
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

void ToolController::SetText(const base::DictValue& arguments,
                             ToolResponseCallback callback) {
  base::expected<actor::PageTarget, std::string> page_target =
      ParseNodeIdArgument(arguments);
  if (!page_target.has_value()) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            page_target.error()));
    return;
  }

  const std::string* text =
      arguments.FindString(actor::TypeToolRequest::kTextParam);
  if (!text) {
    std::move(callback).Run(
        ToolResponse::Error(actor::mojom::ActionResultCode::kArgumentsInvalid,
                            "Missing text argument"));
    return;
  }

  PerformActionOnTrackedContents(
      [&page_target, &text](actor::ActorSurfaceHandle actor_surface_handle)
          -> std::unique_ptr<actor::ToolRequest> {
        return std::make_unique<actor::TypeToolRequest>(
            actor_surface_handle, *page_target, *text,
            /*follow_by_enter=*/false, actor::TypeToolRequest::Mode::kReplace);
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
    tracer->OnToolTarget(in_flight_tool_call_->request.call_id, *contents);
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
