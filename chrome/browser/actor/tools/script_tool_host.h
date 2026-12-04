// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_SCRIPT_TOOL_HOST_H_
#define CHROME_BROWSER_ACTOR_TOOLS_SCRIPT_TOOL_HOST_H_

#include <memory>
#include <optional>
#include <set>
#include <string>

#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/common/chrome_render_frame.mojom.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom-forward.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "third_party/blink/public/common/tokens/tokens.h"

namespace content {
class ScriptToolExecutionRegistration;
}  // namespace content

namespace actor {

// This class is used to manage execution of WebMCP/Script tools in the
// renderer.
class ScriptToolHost : public Tool, content::WebContentsObserver {
 public:
  ScriptToolHost(TaskId task_id,
                 ToolDelegate& tool_delegate,
                 ActorSurfaceHandle target_actor_surface_handle,
                 const base::UnguessableToken& target_document_id,
                 mojom::ToolActionPtr action);
  ~ScriptToolHost() override;

  // actor::Tool
  void Validate(DeprecatedToolCallback callback) override;
  mojom::ActionResultPtr TimeOfUseValidation(
      const optimization_guide::proto::AnnotatedPageContent* last_observation)
      override;
  std::unique_ptr<ObservationDelayController> GetObservationDelayer(
      ObservationDelayController::PageStabilityConfig page_stability_config)
      override;
  void Invoke(DeprecatedToolCallback callback) override;
  void Cancel() override;
  void NotifyPaused() override;
  std::string DebugString() const override;
  GURL JournalURL() const override;
  std::string JournalEvent() const override;
  ActorSurfaceHandle GetTargetActorSurface() const override;

 private:
  enum class Lifecycle {
    kInitial,
    kInvokeSent,
    kWaitingForNavigation,
    kPendingResultFromNewDocument,
    kWaitingForContinuation,
    kDone
  };

  // WebContentsObserver implementation.
  void RenderFrameDeleted(content::RenderFrameHost* rfh) override;
  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidFailLoad(content::RenderFrameHost* render_frame_host,
                   const GURL& validated_url,
                   int error_code) override;

  void TearDown();
  void OnToolInvokedInOldDocument(mojom::ActionResultPtr result);
  void OnResultReceivedFromNewDocument(const std::string& result);
  void OnContinuationTokenCreated();
  void OnContinuationCompleted(base::expected<std::string, std::string> result,
                               content::WeakDocumentPtr resumed_document);
  // Finishes the tool successfully with `output` as its result.
  void FinishWithOutput(const std::string& output);
  void PostErrorResult(DeprecatedToolCallback tool_callback,
                       mojom::ActionResultCode code,
                       const std::string& message = "");
  void RecordMetrics(const mojom::ActionResult& result);
  void OnToolTimeout();
  void OnCrossDocumentResultTimeout();
  void SetScriptToolOutput(const std::string& output);
  void InitializePendingResult();

  // Unique ID for this tool execution, used to track task attribution
  // across microtasks and navigations.
  blink::ToolInvocationToken execution_id_;
  // The ID of a navigation that was triggered by this script tool, if any.
  std::optional<int64_t> active_navigation_id_;
  Lifecycle lifecycle_{Lifecycle::kInitial};
  ActorSurfaceHandle actor_surface_handle_;
  const base::UnguessableToken target_document_id_;
  const mojom::ToolActionPtr action_;
  DeprecatedToolCallback tool_done_callback_;

  // A reference to the target Document for the tool execution.
  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame>
      target_document_render_frame_;
  content::WeakDocumentPtr target_document_;
  // Tracks the frame tree node ID of the target document to follow
  // navigations within the same frame.
  content::FrameTreeNodeId target_frame_tree_node_id_;
  url::Origin target_document_origin_;

  // The result provided by the old Document. This is set when we have received
  // the response from the old Document. It's populated with the result pulled
  // from the new Document before the tool invocation is finished.
  mojom::ActionResultPtr pending_result_;

  // A reference to the new Document if this tool resulted in a cross-document
  // navigation and the result will be provided on the new Document.
  // After we have received a response from the old Document, we wait for the
  // first cross-document navigation to commit in the browser. These fields are
  // set to that Document if it's same-origin with the old Document.
  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame>
      new_document_render_frame_;
  content::WeakDocumentPtr new_document_;

  // Timer to enforce a maximum duration for the script tool's execution
  // in the original document.
  base::OneShotTimer timeout_timer_;
  // Timer to enforce a timeout when waiting for a cross-document navigation
  // to commit and finish parsing.
  base::OneShotTimer cross_document_timeout_timer_;
  // Allows the target document to request a continuation token for this
  // execution. Null if the target document can't request one. Reset in
  // TearDown(), which unregisters the execution and cancels its continuation,
  // if any.
  std::unique_ptr<content::ScriptToolExecutionRegistration>
      continuation_registration_;
  base::WeakPtrFactory<ScriptToolHost> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_SCRIPT_TOOL_HOST_H_
