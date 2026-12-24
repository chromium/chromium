// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/script_tool_host.h"

#include <algorithm>
#include <set>

#include "base/feature_list.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_tab_data.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/aggregated_journal_render_frame_binder.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor/actor_constants.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/content/browser/page_content_proto_util.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/script_tool_continuation.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
#include "mojo/public/cpp/bindings/message.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-shared.h"

namespace actor {

namespace {

// The maximum amount of time a tool can take to execute, before it is assumed
// to have failed.
base::TimeDelta GetToolExecutionTimeout() {
  return kActorScriptToolExecutionTimeout.Get();
}

// The maximum amount of time to wait for a script tool to extract and return
// its result from a newly committed cross-document navigation. This timeout
// starts upon navigation commit, which happens when the first headers are
// received. This timeout covers downloading and parsing the main document HTML
// and firing DOMContentLoaded.
base::TimeDelta GetCrossDocumentResultTimeout() {
  return kActorScriptToolCrossDocumentTimeout.Get();
}

}  // namespace

void ScriptToolHost::OnToolTimeout() {
  PostErrorResult(std::move(tool_done_callback_),
                  mojom::ActionResultCode::kScriptToolNoResponse,
                  "Script tool execution timed out");
}

void ScriptToolHost::OnCrossDocumentResultTimeout() {
  PostErrorResult(std::move(tool_done_callback_),
                  mojom::ActionResultCode::kScriptToolNoResponse,
                  "Script tool cross-document result timed out");
}

ScriptToolHost::ScriptToolHost(TaskId task_id,
                               ToolDelegate& tool_delegate,
                               ActorSurfaceHandle target_actor_surface_handle,
                               const base::UnguessableToken& target_document_id,
                               mojom::ToolActionPtr action)
    : Tool(task_id, tool_delegate),
      actor_surface_handle_(target_actor_surface_handle),
      target_document_id_(target_document_id),
      action_(std::move(action)) {
  InitializePendingResult();
}

ScriptToolHost::~ScriptToolHost() {
  TearDown();
}

void ScriptToolHost::Validate(DeprecatedToolCallback callback) {
  // No browser-side validation yet.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), MakeOkResult()));
}

mojom::ActionResultPtr ScriptToolHost::TimeOfUseValidation(
    const optimization_guide::proto::AnnotatedPageContent* last_observation) {
  ActorSurface* actor_surface = actor_surface_handle_.Get();
  if (!actor_surface) {
    return MakeResult(mojom::ActionResultCode::kTabWentAway);
  }

  // Check that the target Document is associated with the target surface.
  content::RenderFrameHost* target_rfh =
      optimization_guide::GetRenderFrameForDocumentIdentifier(
          *actor_surface->GetWebContents(), target_document_id_.ToString());
  if (!target_rfh) {
    return MakeResult(mojom::ActionResultCode::kTabWentAway);
  }

  CHECK(blink::features::IsAnyWebMCPEnabled());

  if (base::FeatureList::IsEnabled(kActorScriptToolIdValidation)) {
    // Pin the action to the tool that the target document reported under this
    // name in the last observed page content, so that the lookup below fails
    // rather than running a different tool the page has since registered under
    // the same name. If the last observation has no such tool (e.g., no
    // observation was made), leave `tool_id` unset, and the tool is looked up
    // by name.
    if (ActorTabData* tab_data = ActorTabData::From(actor_surface_handle_)) {
      mojom::ScriptToolActionPtr& script_tool = action_->get_script_tool();
      script_tool->tool_id = tab_data->GetLastObservedScriptToolId(
          target_document_id_, script_tool->name);
    }
  }

  // Only run tools that the target document permits browser-hosted agents to
  // use. Other tools don't exist as far as the agent is concerned.
  const mojom::ScriptToolActionPtr& script_tool = action_->get_script_tool();
  if (std::ranges::none_of(target_rfh->GetScriptToolsForHostedAgents(),
                           [&](const blink::mojom::ScriptToolPtr& tool) {
                             return script_tool->tool_id
                                        ? tool->tool_id == script_tool->tool_id
                                        : tool->name == script_tool->name;
                           })) {
    // TODO(crbug.com/600127153): The renderer never sees this invocation, so
    // DevTools doesn't get the WebMCP `toolInvoked` and `toolResponded` events
    // that the renderer sends for tools it doesn't find. Send them from the
    // browser.
    return MakeResult(
        mojom::ActionResultCode::kScriptToolInvalidName,
        /*requires_page_stabilization=*/false,
        script_tool->tool_id
            ? std::string("The tool is no longer registered.")
            : base::StrCat({"Tool not found: ", script_tool->name}));
  }

  target_frame_tree_node_id_ = target_rfh->GetFrameTreeNodeId();
  target_document_ = target_rfh->GetWeakDocumentPtr();
  return MakeOkResult();
}

std::unique_ptr<ObservationDelayController>
ScriptToolHost::GetObservationDelayer(
    ObservationDelayController::PageStabilityConfig page_stability_config) {
  if (!pending_result_->requires_page_stabilization) {
    return nullptr;
  }

  content::RenderFrameHost* frame = new_document_.AsRenderFrameHostIfValid();
  if (!frame) {
    frame = target_document_.AsRenderFrameHostIfValid();
  }

  if (!frame) {
    return nullptr;
  }

  return std::make_unique<ObservationDelayController>(
      *frame, task_id(), journal(), page_stability_config);
}

void ScriptToolHost::Invoke(DeprecatedToolCallback callback) {
  auto* frame = target_document_.AsRenderFrameHostIfValid();
  CHECK(frame);
  CHECK(blink::features::IsAnyWebMCPEnabled());

  // Provide transient user activation to the frame for the tool invocation.
  if (base::FeatureList::IsEnabled(
          actor::kActorScriptToolTransientUserActivation)) {
    frame->NotifyUserActivation(
        blink::mojom::UserActivationNotificationType::kActorWebMCP);
  }

  AggregatedJournalRenderFrameBinder::EnsureBound(journal(), *frame);

  tool_done_callback_ = std::move(callback);

  const auto& script_tool = action_->get_script_tool();
  RecordScriptToolInputSizeBytes(script_tool->input_arguments.size());

  auto invocation = actor::mojom::ToolInvocation::New();
  invocation->action = mojom::ToolAction::NewScriptTool(script_tool.Clone());
  invocation->task_id = task_id();
  invocation->execution_id = execution_id_;
  invocation->target =
      actor::mojom::ToolTarget::NewDomNodeId(kRootElementDomNodeId);

  frame->GetRemoteAssociatedInterfaces()->GetInterface(
      &target_document_render_frame_);
  target_document_origin_ = frame->GetLastCommittedOrigin();

  if (base::FeatureList::IsEnabled(blink::features::kWebMCPContinuations)) {
    continuation_registration_ = content::RegisterExternalScriptToolExecution(
        *frame, execution_id_, script_tool->name, script_tool->input_arguments,
        base::BindOnce(&ScriptToolHost::OnContinuationTokenCreated,
                       weak_ptr_factory_.GetWeakPtr()));
  }

  lifecycle_ = Lifecycle::kInvokeSent;
  target_document_render_frame_->InvokeTool(
      std::move(invocation),
      base::BindOnce(&ScriptToolHost::OnToolInvokedInOldDocument,
                     weak_ptr_factory_.GetWeakPtr()));
  ActorSurface* actor_surface = actor_surface_handle_.Get();
  CHECK(actor_surface);
  Observe(actor_surface->GetWebContents());
  timeout_timer_.Start(FROM_HERE, GetToolExecutionTimeout(),
                       base::BindOnce(&ScriptToolHost::OnToolTimeout,
                                      weak_ptr_factory_.GetWeakPtr()));
}

void ScriptToolHost::NotifyPaused() {
  // If a declarative form tool needs user action to confirm submission, then
  // don't timeout the tool invocation.
  // TODO(crbug.com/508075344): Restart the timer after the user submits.
  if (timeout_timer_.IsRunning()) {
    timeout_timer_.Stop();
  }
  if (cross_document_timeout_timer_.IsRunning()) {
    cross_document_timeout_timer_.Stop();
  }
}

void ScriptToolHost::Cancel() {
  switch (lifecycle_) {
    case Lifecycle::kInitial:
    case Lifecycle::kDone:
      break;
    case Lifecycle::kInvokeSent:
    case Lifecycle::kWaitingForNavigation:
    case Lifecycle::kPendingResultFromNewDocument:
    case Lifecycle::kWaitingForContinuation:
      journal().Log(JournalURL(), task_id(), "ScriptToolHost::Cancel",
                    JournalDetailsBuilder()
                        .Add("actor_surface_handle", actor_surface_handle_)
                        .Build());

      if (target_document_render_frame_) {
        target_document_render_frame_->CancelTool(task_id());
      }

      // TODO(khushalsagar): Should we cancel the ongoing navigation here? See
      // crbug.com/478276089.
      // PostErrorResult() calls TearDown(), which destroys
      // `continuation_registration_` and so cancels the continuation, if any.
      PostErrorResult(std::move(tool_done_callback_),
                      mojom::ActionResultCode::kInvokeCanceled);
      break;
  }
}

std::string ScriptToolHost::DebugString() const {
  const auto& script_tool = action_->get_script_tool();
  return absl::StrFormat("ScriptToolHost: name:%s\n input:%s",
                         script_tool->name, script_tool->input_arguments);
}

GURL ScriptToolHost::JournalURL() const {
  // TODO(khushalsagar): Use the new document's URL for the navigation case?
  auto* frame = target_document_.AsRenderFrameHostIfValid();
  return frame ? frame->GetLastCommittedURL() : GURL();
}

std::string ScriptToolHost::JournalEvent() const {
  return DebugString();
}

ActorSurfaceHandle ScriptToolHost::GetTargetActorSurface() const {
  return actor_surface_handle_;
}

void ScriptToolHost::OnToolInvokedInOldDocument(mojom::ActionResultPtr result) {
  if (lifecycle_ == Lifecycle::kInitial) {
    mojo::ReportBadMessage(
        "ScriptToolHost: callback invoked in kInitial state");
    return;
  }

  // It's possible for this callback to arrive right as a navigation starts,
  // transitioning the lifecycle before this is processed.
  if (lifecycle_ == Lifecycle::kPendingResultFromNewDocument ||
      lifecycle_ == Lifecycle::kDone) {
    return;
  }

  CHECK(web_contents());

  // Only ExecuteJsToolHost accepts and sanitizes `execute_js_response`.
  // TODO(crbug.com/574534362): Enforce per-tool response fields in the type
  // system instead of stripping unrelated fields here.
  result->execute_js_response.reset();

  if (result->code == mojom::ActionResultCode::kOk) {
    result->requires_page_stabilization =
        pending_result_->requires_page_stabilization;
    result->screenshot_policy = pending_result_->screenshot_policy;
    result->page_content_policy = pending_result_->page_content_policy;
  }

  const bool has_tool_response = !result->script_tool_response.is_null();
  if (has_tool_response && result->script_tool_response->tool) {
    pending_result_->script_tool_response->tool =
        result->script_tool_response->tool.Clone();
  }
  // If the tool requested a continuation token, its result comes from the
  // resumed step, so ignore this one. This relies on the target document's
  // ModelContextHost::RequestContinuationToken() call being handled before
  // this reply: Blink sends it before the tool's `execute()` settles, and both
  // ModelContextHost and ChromeRenderFrame are channel-associated, so they
  // share one ordered channel. Otherwise, the initial step's result would be
  // reported as the final result.
  // Note: ChromeRenderFrame IPC will likely be removed in the future. Whatever
  // replaces InvokeTool() must preserve this ordering, or this code must stop
  // depending on it.
  if (lifecycle_ == Lifecycle::kWaitingForContinuation) {
    return;
  }
  if (has_tool_response && !result->script_tool_response->result) {
    lifecycle_ = Lifecycle::kWaitingForNavigation;
    return;
  }

  lifecycle_ = Lifecycle::kDone;
  TearDown();
  RecordMetrics(*result);
  std::move(tool_done_callback_).Run(std::move(result));
}

void ScriptToolHost::OnResultReceivedFromNewDocument(
    const std::string& result) {
  CHECK_EQ(lifecycle_, Lifecycle::kPendingResultFromNewDocument);
  FinishWithOutput(result);
}

void ScriptToolHost::OnContinuationTokenCreated() {
  // The target document can request a token before or after it starts a
  // navigation, but not once a new document commits, because the target
  // document is then inactive. TearDown() unregisters the execution whenever
  // `lifecycle_` becomes kDone, and Invoke() observes the WebContents before
  // registering it.
  CHECK(lifecycle_ == Lifecycle::kInvokeSent ||
        lifecycle_ == Lifecycle::kWaitingForNavigation);
  CHECK(web_contents());
  journal().Log(JournalURL(), task_id(),
                "ScriptToolHost::OnContinuationTokenCreated",
                JournalDetailsBuilder()
                    .Add("actor_surface_handle", actor_surface_handle_)
                    .Build());
  lifecycle_ = Lifecycle::kWaitingForContinuation;
  // `timeout_timer_` keeps running, and bounds the whole execution, including
  // the continuation.
  // NOTE: Continuation tokens are redeemable for 30 seconds, so the tool may
  // timeout while a token is active and redeemable.
  CHECK(continuation_registration_);
  continuation_registration_->WaitForContinuation(
      base::BindOnce(&ScriptToolHost::OnContinuationCompleted,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ScriptToolHost::OnContinuationCompleted(
    base::expected<std::string, std::string> result,
    content::WeakDocumentPtr resumed_document) {
  CHECK_EQ(lifecycle_, Lifecycle::kWaitingForContinuation);
  journal().Log(JournalURL(), task_id(),
                "ScriptToolHost::OnContinuationCompleted",
                result.has_value()
                    ? JournalDetailsBuilder()
                          .Add("actor_surface_handle", actor_surface_handle_)
                          .Build()
                    : JournalDetailsBuilder()
                          .Add("actor_surface_handle", actor_surface_handle_)
                          .AddError(result.error())
                          .Build());

  if (!result.has_value()) {
    PostErrorResult(std::move(tool_done_callback_),
                    mojom::ActionResultCode::kScriptToolInvocationFailed,
                    result.error());
    return;
  }

  // Wait for page stabilization in the document that ran the resumed step.
  new_document_ = std::move(resumed_document);
  FinishWithOutput(*result);
}

void ScriptToolHost::FinishWithOutput(const std::string& output) {
  lifecycle_ = Lifecycle::kDone;
  SetScriptToolOutput(output);
  TearDown();
  RecordMetrics(*pending_result_);
  std::move(tool_done_callback_).Run(std::move(pending_result_));
}

void ScriptToolHost::RecordMetrics(const mojom::ActionResult& result) {
  // TODO(crbug.com/555180336): Record whether the execution used a
  // continuation token, along with the WebMCP continuation UseCounters.
  RecordScriptToolActionResultCode(result.code);
  if (result.code == mojom::ActionResultCode::kOk) {
    RecordScriptToolOutputSizeBytes(
        result.script_tool_response->result->size());
  }
}

void ScriptToolHost::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
  // We early return in these cases:
  // - The tool is inactive (execution hasn't started or is already complete).
  // - The navigation is a same-document change (e.g., a URL fragment update).
  // - The navigation is occurring in a different frame than the target frame.
  if (lifecycle_ == Lifecycle::kInitial || lifecycle_ == Lifecycle::kDone ||
      navigation_handle->IsSameDocument() ||
      navigation_handle->GetFrameTreeNodeId() != target_frame_tree_node_id_) {
    return;
  }

  // While waiting for a continuation, the result comes from the resumed step
  // that redeems the token, so navigations don't affect the tool. content/
  // fails the continuation if the token expires, or if the document running
  // the resumed step is destroyed.
  if (lifecycle_ == Lifecycle::kWaitingForContinuation) {
    return;
  }

  if (navigation_handle->GetScriptToolInvocationId() == execution_id_) {
    active_navigation_id_ = navigation_handle->GetNavigationId();
    if (lifecycle_ == Lifecycle::kInvokeSent) {
      lifecycle_ = Lifecycle::kWaitingForNavigation;
    }
  } else {
    if (lifecycle_ == Lifecycle::kInvokeSent ||
        lifecycle_ == Lifecycle::kWaitingForNavigation ||
        lifecycle_ == Lifecycle::kPendingResultFromNewDocument) {
      PostErrorResult(std::move(tool_done_callback_),
                      mojom::ActionResultCode::kScriptToolCancelled,
                      "Tool navigation replaced by unrelated navigation");
    }
  }
}

void ScriptToolHost::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (lifecycle_ != Lifecycle::kWaitingForNavigation) {
    return;
  }

  // Irrelevant navigations are already handled in DidStartNavigation().
  if (navigation_handle->GetNavigationId() != active_navigation_id_) {
    return;
  }

  // If we have invoked a script tool on the target document but failed to
  // receive a result, we are expecting to receive it after a successful
  // navigation to a new document.  Return an error from the tool if that
  // navigation failed to commit.
  if (!navigation_handle->HasCommitted()) {
    PostErrorResult(std::move(tool_done_callback_),
                    mojom::ActionResultCode::kScriptToolNavigationDidNotCommit,
                    base::StrCat({"Navigation failed: ",
                                  navigation_handle->GetURL().spec()}));
    return;
  }

  if (navigation_handle->IsErrorPage()) {
    PostErrorResult(
        std::move(tool_done_callback_),
        mojom::ActionResultCode::kScriptToolNavigationCommittedErrorPage,
        base::StrCat({"Navigation committed error page: ",
                      navigation_handle->GetURL().spec()}));
    return;
  }

  CHECK_EQ(navigation_handle->GetFrameTreeNodeId(), target_frame_tree_node_id_);

  auto* new_host = navigation_handle->GetRenderFrameHost();
  if (!new_host->GetLastCommittedOrigin().IsSameOriginWith(
          target_document_origin_)) {
    PostErrorResult(std::move(tool_done_callback_),
                    mojom::ActionResultCode::kScriptToolCrossOriginNavigation,
                    base::StrCat({"Cross-origin navigation to: ",
                                  new_host->GetLastCommittedURL().spec()}));
    return;
  }

  lifecycle_ = Lifecycle::kPendingResultFromNewDocument;

  new_document_ = new_host->GetWeakDocumentPtr();
  new_host->GetRemoteAssociatedInterfaces()->GetInterface(
      &new_document_render_frame_);
  new_document_render_frame_->GetCrossDocumentScriptToolResult(
      execution_id_,
      base::BindOnce(&ScriptToolHost::OnResultReceivedFromNewDocument,
                     weak_ptr_factory_.GetWeakPtr()));

  cross_document_timeout_timer_.Start(
      FROM_HERE, GetCrossDocumentResultTimeout(),
      base::BindOnce(&ScriptToolHost::OnCrossDocumentResultTimeout,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ScriptToolHost::DidFailLoad(content::RenderFrameHost* render_frame_host,
                                 const GURL& validated_url,
                                 int error_code) {
  // We care about loading when we are expecting a script tool result after
  // navigation to a new document.
  if (lifecycle_ != Lifecycle::kPendingResultFromNewDocument) {
    return;
  }

  if (render_frame_host == new_document_.AsRenderFrameHostIfValid()) {
    PostErrorResult(
        std::move(tool_done_callback_),
        mojom::ActionResultCode::kScriptToolNavigationFailedLoad,
        base::StrCat({"Navigation failed load: ", validated_url.spec()}));
  }
}

void ScriptToolHost::RenderFrameDeleted(content::RenderFrameHost* rfh) {
  bool terminate_with_error = false;
  switch (lifecycle_) {
    case Lifecycle::kInitial:
    case Lifecycle::kDone:
      NOTREACHED();
    case Lifecycle::kInvokeSent:
      terminate_with_error =
          (rfh == target_document_.AsRenderFrameHostIfValid());
      break;
    case Lifecycle::kWaitingForNavigation:
    case Lifecycle::kPendingResultFromNewDocument:
      if (rfh == new_document_.AsRenderFrameHostIfValid()) {
        terminate_with_error = true;
      }
      break;
    case Lifecycle::kWaitingForContinuation:
      // Documents may be deleted by navigations while waiting for the
      // continuation. content/ fails the continuation if the token expires, or
      // if the document running the resumed step is destroyed. Tab closure is
      // handled below.
      break;
  }

  // The page is going away, so no result will arrive.
  if (web_contents()->IsBeingDestroyed()) {
    terminate_with_error = true;
  }

  if (terminate_with_error) {
    PostErrorResult(
        std::move(tool_done_callback_),
        MaybeGetErrorCodeForActorSurface(actor_surface_handle_.Get())
            .value_or(mojom::ActionResultCode::kFrameWentAway));
  }
}

void ScriptToolHost::PostErrorResult(DeprecatedToolCallback tool_callback,
                                     mojom::ActionResultCode code,
                                     const std::string& message) {
  lifecycle_ = Lifecycle::kDone;
  TearDown();
  auto result =
      MakeResult(code, /*requires_page_stabilization=*/false, message);
  RecordMetrics(*result);
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(tool_callback), std::move(result)));
}

void ScriptToolHost::TearDown() {
  // Notify the task in case it is waiting on the user to submit a declarative
  // tool form.  This is a no-op if the task is not in this state.
  // TODO(crbug.com/484367299): Implement a proper actor task state for
  // interrupt-with-user-control.
  tool_delegate().UninterruptFromTool();
  timeout_timer_.Stop();
  cross_document_timeout_timer_.Stop();
  Observe(nullptr);
  target_document_render_frame_.reset();
  new_document_render_frame_.reset();
  weak_ptr_factory_.InvalidateWeakPtrs();
  // Unregister after invalidating weak pointers, so that cancelling the
  // continuation can't call back into `this`.
  continuation_registration_.reset();
}

void ScriptToolHost::InitializePendingResult() {
  CHECK(!pending_result_);
  pending_result_ = mojom::ActionResult::New();
  pending_result_->code = mojom::ActionResultCode::kOk;
  pending_result_->script_tool_response = mojom::ScriptToolResponse::New();
  pending_result_->script_tool_response->input_arguments =
      action_->get_script_tool()->input_arguments;
  pending_result_->script_tool_response->tool = blink::mojom::ScriptTool::New();
  pending_result_->script_tool_response->tool->name =
      action_->get_script_tool()->name;

  pending_result_->screenshot_policy =
      base::FeatureList::IsEnabled(kActorScriptToolSkipScreenshot)
          ? mojom::ScreenshotPolicy::kSkipped
          : mojom::ScreenshotPolicy::kRequested;
  pending_result_->page_content_policy =
      base::FeatureList::IsEnabled(kActorScriptToolSkipPageContent)
          ? mojom::PageContentExtractionPolicy::kSkipped
          : mojom::PageContentExtractionPolicy::kRequired;
  // TODO(crbug.com/555173199): Currently tools are a part of APC. We need to
  // revisit with an option to only wait for stabilization of tools once tools
  // are decoupled from an APC update.
  pending_result_->requires_page_stabilization =
      pending_result_->page_content_policy !=
          mojom::PageContentExtractionPolicy::kSkipped ||
      pending_result_->screenshot_policy != mojom::ScreenshotPolicy::kSkipped;
}

void ScriptToolHost::SetScriptToolOutput(const std::string& output) {
  CHECK(pending_result_);
  CHECK(pending_result_->script_tool_response);
  CHECK(!pending_result_->script_tool_response->result.has_value());
  // TODO(crbug.com/501491692): We should figure out how to pass script tool
  // inputs/outputs as movable containers to avoid unnecessary in-process
  // copies.
  pending_result_->script_tool_response->result = output;
}

}  // namespace actor
