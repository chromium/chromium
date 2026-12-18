// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/execute_js_tool_host.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_enterprise_policy_checker.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_util.h"
#include "chrome/browser/actor/aggregated_journal_render_frame_binder.h"
#include "chrome/browser/actor/javascript_dialog_interceptor.h"
#include "chrome/browser/actor/tools/sensitive_data_taint.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor/actor_constants.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_util.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/content/browser/page_content_proto_util.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"

namespace actor {

namespace {

// How much longer than the script's timeout the browser waits, so that the
// renderer can report its own, more specific, timeout first.
constexpr base::TimeDelta kRendererTimeoutSlack = base::Seconds(1);

constexpr char kDocumentTaintedMessage[] =
    "An actor tool filled sensitive data, such as credentials, payment "
    "details, or personal information, into this document or a document its "
    "script could access.";

constexpr char kEnterpriseBlockedMessage[] =
    "ExecuteJs is disabled on enterprise-managed browsers, devices, and "
    "accounts.";

}  // namespace

ExecuteJsToolHost::ExecuteJsToolHost(
    TaskId task_id,
    ToolDelegate& tool_delegate,
    ActorSurfaceHandle target_actor_surface_handle,
    const base::UnguessableToken& target_document_id,
    std::string script_code,
    uint32_t timeout_ms)
    : Tool(task_id, tool_delegate),
      actor_surface_handle_(target_actor_surface_handle),
      target_document_id_(target_document_id),
      script_code_(std::move(script_code)),
      timeout_ms_(timeout_ms) {}

ExecuteJsToolHost::~ExecuteJsToolHost() {
  TearDown();
}

void ExecuteJsToolHost::TearDown() {
  // Unless the renderer finished the tool, cancel it there, whatever ended it
  // early, e.g. its tab moving to another window or closing. Otherwise, its
  // script could keep blocking the renderer, which other pages can share,
  // until the script times out.
  if (lifecycle_ == Lifecycle::kInvokeSent) {
    CancelInRenderer();
  }
  lifecycle_ = Lifecycle::kDone;
  timeout_timer_.Stop();
  Observe(nullptr);
  tab_will_detach_subscription_ = {};
  document_tainted_subscription_ = {};
  target_document_render_frame_.reset();
  canceller_.reset();
  weak_ptr_factory_.InvalidateWeakPtrs();
}

void ExecuteJsToolHost::Validate(DeprecatedToolCallback callback) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(std::move(callback),
                     MakeOkResult(/*requires_page_stabilization=*/false)));
}

mojom::ActionResultPtr ExecuteJsToolHost::TimeOfUseValidation(
    const optimization_guide::proto::AnnotatedPageContent* last_observation) {
  ActorSurface* actor_surface = actor_surface_handle_.Get();
  if (!actor_surface) {
    return MakeResult(mojom::ActionResultCode::kTabWentAway);
  }
  if (!ActorEnterprisePolicyChecker::IsExecuteJsAllowed(
          &tool_delegate().GetProfile())) {
    return MakeResult(mojom::ActionResultCode::kToolUnknown,
                      /*requires_page_stabilization=*/false,
                      kEnterpriseBlockedMessage);
  }

  content::RenderFrameHost* target_frame =
      optimization_guide::GetRenderFrameForDocumentIdentifier(
          *actor_surface->GetWebContents(), target_document_id_.ToString());
  if (!target_frame) {
    return MakeResult(mojom::ActionResultCode::kFrameWentAway,
                      /*requires_page_stabilization=*/false,
                      "The target document is no longer in the tab.");
  }
  if (!target_frame->IsInPrimaryMainFrame()) {
    return MakeResult(mojom::ActionResultCode::kExecuteJsTargetNotMainFrame,
                      /*requires_page_stabilization=*/false,
                      "ExecuteJs only runs in the main frame's document.");
  }
  if (CanScriptReachTaintedDocument(*target_frame)) {
    return MakeResult(mojom::ActionResultCode::kExecuteJsDocumentTainted,
                      /*requires_page_stabilization=*/false,
                      kDocumentTaintedMessage);
  }

  target_frame_tree_node_id_ = target_frame->GetFrameTreeNodeId();
  target_document_ = target_frame->GetWeakDocumentPtr();
  return MakeOkResult(/*requires_page_stabilization=*/false);
}

std::unique_ptr<ObservationDelayController>
ExecuteJsToolHost::GetObservationDelayer(
    ObservationDelayController::PageStabilityConfig page_stability_config) {
  return nullptr;
}

void ExecuteJsToolHost::Invoke(DeprecatedToolCallback callback) {
  auto* frame = target_document_.AsRenderFrameHostIfValid();
  if (!frame) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback),
                       MakeResult(mojom::ActionResultCode::kFrameWentAway)));
    return;
  }
  // Check again right before running the script, rather than relying on
  // `TimeOfUseValidation()` alone, in case enterprise management or account
  // state changed or a document became tainted in the meantime.
  if (!ActorEnterprisePolicyChecker::IsExecuteJsAllowed(
          &tool_delegate().GetProfile())) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback),
                       MakeResult(mojom::ActionResultCode::kToolUnknown,
                                  /*requires_page_stabilization=*/false,
                                  kEnterpriseBlockedMessage)));
    return;
  }
  if (CanScriptReachTaintedDocument(*frame)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            std::move(callback),
            MakeResult(mojom::ActionResultCode::kExecuteJsDocumentTainted,
                       /*requires_page_stabilization=*/false,
                       kDocumentTaintedMessage)));
    return;
  }

  // Dismiss any pre-existing active or pending tab-modal JavaScript dialog only
  // after target, TOCTOU, and taint checks pass so a prior dialog cannot block
  // the renderer while this script runs, without disturbing dialogs for
  // rejected invocations.
  frame = DismissExistingDialogAndRevalidate(*frame, callback);
  if (!frame) {
    return;
  }

  AggregatedJournalRenderFrameBinder::EnsureBound(journal(), *frame);
  tool_done_callback_ = std::move(callback);

  auto invocation = actor::mojom::ToolInvocation::New();
  invocation->action =
      mojom::ToolAction::NewExecuteJs(mojom::ExecuteJsAction::New(
          script_code_, timeout_ms_, canceller_.BindNewPipeAndPassReceiver()));
  invocation->task_id = task_id();
  invocation->target =
      actor::mojom::ToolTarget::NewDomNodeId(kRootElementDomNodeId);

  frame->GetRemoteAssociatedInterfaces()->GetInterface(
      &target_document_render_frame_);

  lifecycle_ = Lifecycle::kInvokeSent;
  target_document_render_frame_->InvokeTool(
      std::move(invocation), base::BindOnce(&ExecuteJsToolHost::OnToolInvoked,
                                            weak_ptr_factory_.GetWeakPtr()));

  Observe(content::WebContents::FromRenderFrameHost(frame));
  if (tabs::TabInterface* tab = actor_surface_handle_.GetTabHandle().Get()) {
    tab_will_detach_subscription_ = tab->RegisterWillDetach(
        base::BindRepeating(&ExecuteJsToolHost::OnTabWillBeRemoved,
                            weak_ptr_factory_.GetWeakPtr()));
  }
  document_tainted_subscription_ = RegisterDocumentTaintedCallback(
      base::BindRepeating(&ExecuteJsToolHost::OnDocumentTainted,
                          weak_ptr_factory_.GetWeakPtr()));

  // Mirror the renderer's handling of the timeout.
  base::TimeDelta timeout =
      timeout_ms_ ? base::Milliseconds(timeout_ms_) : kExecuteJsDefaultTimeout;
  timeout = std::min(timeout, kExecuteJsMaxTimeout);
  timeout_timer_.Start(FROM_HERE, timeout + kRendererTimeoutSlack,
                       base::BindOnce(&ExecuteJsToolHost::OnToolTimeout,
                                      weak_ptr_factory_.GetWeakPtr()));
}

void ExecuteJsToolHost::Cancel() {
  if (lifecycle_ == Lifecycle::kInvokeSent) {
    PostErrorResult(std::move(tool_done_callback_),
                    mojom::ActionResultCode::kInvokeCanceled);
  }
}

std::string ExecuteJsToolHost::DebugString() const {
  return absl::StrFormat("ExecuteJsToolHost: script_code:%s",
                         base::TruncateUTF8ToByteSize(
                             script_code_, kExecuteJsMaxLoggedScriptBytes));
}

GURL ExecuteJsToolHost::JournalURL() const {
  auto* frame = target_document_.AsRenderFrameHostIfValid();
  return frame ? frame->GetLastCommittedURL() : GURL();
}

std::string ExecuteJsToolHost::JournalEvent() const {
  return DebugString();
}

void ExecuteJsToolHost::UpdateTaskBeforeInvoke(
    ActorTask& task,
    DeprecatedToolCallback callback) const {
  task.AddActorSurface(actor_surface_handle_, /*stop_task_on_detach=*/true,
                       std::move(callback));
}

ActorSurfaceHandle ExecuteJsToolHost::GetTargetActorSurface() const {
  return actor_surface_handle_;
}

// static
void ExecuteJsToolHost::SanitizeResponse(mojom::ExecuteJsResponse& response) {
  if (!base::IsStringUTF8AllowingNoncharacters(response.result)) {
    response.result.clear();
    response.truncated = false;
  } else if (response.result.size() > kExecuteJsMaxResultBytes) {
    TruncateValidUtf8ToByteSize(response.result, kExecuteJsMaxResultBytes);
    response.truncated = true;
  }
  if (response.js_error_message) {
    if (!base::IsStringUTF8AllowingNoncharacters(*response.js_error_message)) {
      response.js_error_message.reset();
    } else if (response.js_error_message->size() >
               kExecuteJsMaxErrorMessageBytes) {
      TruncateValidUtf8ToByteSize(*response.js_error_message,
                                  kExecuteJsMaxErrorMessageBytes);
    }
  }
  if (!response.console_logs.empty()) {
    if (!base::IsStringUTF8AllowingNoncharacters(response.console_logs)) {
      response.console_logs.clear();
    } else {
      if (response.console_logs.size() > kExecuteJsMaxConsoleBytes) {
        TruncateValidUtf8ToByteSize(response.console_logs,
                                    kExecuteJsMaxConsoleBytes);
      }
      size_t line_breaks = 0;
      for (size_t pos = 0;
           (pos = response.console_logs.find('\n', pos)) != std::string::npos;
           ++pos) {
        if (++line_breaks == kExecuteJsMaxConsoleLines) {
          response.console_logs.resize(pos);
          break;
        }
      }
    }
  }
}

content::RenderFrameHost* ExecuteJsToolHost::DismissExistingDialogAndRevalidate(
    content::RenderFrameHost& initial_frame,
    DeprecatedToolCallback& callback) {
  // Closing a dialog runs callbacks synchronously, which may cancel and destroy
  // `this`, replace or destroy the WebContents, swap out the primary main
  // frame, or taint the document. Do not touch `initial_frame` after dismissal.
  content::WebContents* target_web_contents =
      content::WebContents::FromRenderFrameHost(&initial_frame);
  CHECK(target_web_contents);
  base::WeakPtr<ExecuteJsToolHost> weak_this = weak_ptr_factory_.GetWeakPtr();
  base::WeakPtr<content::WebContents> weak_web_contents =
      target_web_contents->GetWeakPtr();
  JavaScriptDialogInterceptor::DismissExistingTabModalDialog(
      *target_web_contents);
  if (!weak_this) {
    // `CancelOngoingAct()` already cleared any buffered dialogs; do not clear
    // again in case a new `execute_js` invocation started on the same contents.
    return nullptr;
  }
  auto fail_after_dismiss = [&](mojom::ActionResultCode code,
                                const std::string& message = "") {
    if (weak_web_contents) {
      JavaScriptDialogInterceptor::ClearInterceptedDialogs(*weak_web_contents);
    }
    // `PostErrorResult()` synchronously invokes `callback`, transitioning
    // `ToolController` out of `kInvoking` and potentially destroying `this`.
    PostErrorResult(std::move(callback), code, message);
  };
  if (!weak_web_contents ||
      GetWebContentsIfSurfaceAlive(actor_surface_handle_.Get()) !=
          weak_web_contents.get()) {
    fail_after_dismiss(mojom::ActionResultCode::kTabWentAway);
    return nullptr;
  }
  content::RenderFrameHost* frame = target_document_.AsRenderFrameHostIfValid();
  if (!frame || !frame->IsInPrimaryMainFrame()) {
    fail_after_dismiss(mojom::ActionResultCode::kFrameWentAway);
    return nullptr;
  }
  if (CanScriptReachTaintedDocument(*frame)) {
    fail_after_dismiss(mojom::ActionResultCode::kExecuteJsDocumentTainted,
                       kDocumentTaintedMessage);
    return nullptr;
  }
  return frame;
}

void ExecuteJsToolHost::OnToolInvoked(mojom::ActionResultPtr result) {
  if (lifecycle_ == Lifecycle::kDone) {
    return;
  }

  auto* frame = target_document_.AsRenderFrameHostIfValid();
  if (!frame) {
    lifecycle_ = Lifecycle::kDone;
    PostErrorResult(std::move(tool_done_callback_),
                    mojom::ActionResultCode::kFrameWentAway,
                    "Target frame is no longer valid.");
    return;
  }
  const bool became_enterprise_blocked =
      !ActorEnterprisePolicyChecker::IsExecuteJsAllowed(
          &tool_delegate().GetProfile());
  const bool became_tainted = CanScriptReachTaintedDocument(*frame);

  lifecycle_ = Lifecycle::kDone;
  auto callback = std::move(tool_done_callback_);
  TearDown();

  if (became_enterprise_blocked) {
    // The script has already run in the renderer, so only its result is
    // withheld (page side effects are not undone). Also clear any dialogs
    // intercepted before management state changed so
    // `ExecutionEngine::FinishedToolInvoke()` does not drain and attach them
    // via `TakeInterceptedJavaScriptDialogs()`.
    JavaScriptDialogInterceptor::ClearInterceptedDialogs(
        CHECK_DEREF(content::WebContents::FromRenderFrameHost(frame)));
    if (callback) {
      std::move(callback).Run(MakeResult(mojom::ActionResultCode::kToolUnknown,
                                         /*requires_page_stabilization=*/false,
                                         kEnterpriseBlockedMessage));
    }
    return;
  }
  if (became_tainted) {
    if (callback) {
      std::move(callback).Run(MakeResult(
          mojom::ActionResultCode::kExecuteJsDocumentTainted,
          /*requires_page_stabilization=*/false, kDocumentTaintedMessage));
    }
    return;
  }

  // The renderer already truncates long results and console output, but don't
  // rely on it.
  if (mojom::ExecuteJsResponse* response = result->execute_js_response.get()) {
    SanitizeResponse(*response);
  }

  if (callback) {
    std::move(callback).Run(std::move(result));
  }
}

void ExecuteJsToolHost::OnDocumentTainted(
    content::RenderFrameHost& tainted_rfh) {
  if (lifecycle_ != Lifecycle::kInvokeSent) {
    return;
  }
  auto* frame = target_document_.AsRenderFrameHostIfValid();
  if (!frame) {
    PostErrorResult(std::move(tool_done_callback_),
                    mojom::ActionResultCode::kFrameWentAway,
                    "Target frame is no longer valid.");
    return;
  }
  if (CanScriptReachTaintedDocument(*frame)) {
    // Actively cancel the running script in the renderer via `TearDown()` so an
    // in-flight async script cannot read or exfiltrate sensitive data filled
    // concurrently.
    PostErrorResult(std::move(tool_done_callback_),
                    mojom::ActionResultCode::kExecuteJsDocumentTainted,
                    kDocumentTaintedMessage);
  }
}

void ExecuteJsToolHost::PostErrorResult(DeprecatedToolCallback tool_callback,
                                        mojom::ActionResultCode code,
                                        const std::string& message) {
  TearDown();
  if (tool_callback) {
    std::move(tool_callback)
        .Run(MakeResult(code, /*requires_page_stabilization=*/false, message));
  }
}

void ExecuteJsToolHost::OnToolTimeout() {
  PostErrorResult(std::move(tool_done_callback_),
                  mojom::ActionResultCode::kExecuteJsTimeout,
                  "The renderer did not finish the script in time.");
}

void ExecuteJsToolHost::CancelInRenderer() {
  // The renderer handles `CancelTool()` on its main thread, which the script
  // blocks while it runs, so also cancel through `canceller_`, which the
  // renderer handles off the main thread.
  if (canceller_) {
    canceller_->Cancel();
  }
  if (target_document_render_frame_) {
    target_document_render_frame_->CancelTool(task_id());
  }
}

void ExecuteJsToolHost::RenderFrameDeleted(content::RenderFrameHost* rfh) {
  if (lifecycle_ == Lifecycle::kInvokeSent &&
      rfh == target_document_.AsRenderFrameHostIfValid()) {
    PostErrorResult(std::move(tool_done_callback_),
                    mojom::ActionResultCode::kFrameWentAway,
                    "Target frame was deleted.");
  }
}

void ExecuteJsToolHost::OnTabWillBeRemoved(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  if (lifecycle_ == Lifecycle::kInvokeSent) {
    PostErrorResult(std::move(tool_done_callback_),
                    mojom::ActionResultCode::kTabWentAway,
                    "Tab was removed during script execution.");
  }
}

void ExecuteJsToolHost::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
  if (lifecycle_ != Lifecycle::kInvokeSent) {
    return;
  }

  if (navigation_handle->GetFrameTreeNodeId() == target_frame_tree_node_id_ &&
      !navigation_handle->IsSameDocument()) {
    // The RenderFrame, and the tool in it, can outlive the document, so stop
    // the tool rather than let it wait for a promise until its timeout.
    PostErrorResult(std::move(tool_done_callback_),
                    mojom::ActionResultCode::kExecuteJsNavigated,
                    "The target frame navigated while the script was running.");
  }
}

}  // namespace actor
