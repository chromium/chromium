// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_EXECUTE_JS_TOOL_HOST_H_
#define CHROME_BROWSER_ACTOR_TOOLS_EXECUTE_JS_TOOL_HOST_H_

#include <cstdint>
#include <memory>
#include <string>

#include "base/timer/timer.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/chrome_render_frame.mojom.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom-forward.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/remote.h"

namespace actor {

// Manages execution of dynamic JavaScript code strings in the renderer.
class ExecuteJsToolHost : public Tool, content::WebContentsObserver {
 public:
  ExecuteJsToolHost(TaskId task_id,
                    ToolDelegate& tool_delegate,
                    ActorSurfaceHandle target_actor_surface_handle,
                    const base::UnguessableToken& target_document_id,
                    std::string script_code,
                    uint32_t timeout_ms);
  ~ExecuteJsToolHost() override;

  // actor::Tool implementation.
  void Validate(DeprecatedToolCallback callback) override;
  mojom::ActionResultPtr TimeOfUseValidation(
      const optimization_guide::proto::AnnotatedPageContent* last_observation)
      override;
  std::unique_ptr<ObservationDelayController> GetObservationDelayer(
      ObservationDelayController::PageStabilityConfig page_stability_config)
      override;
  void Invoke(DeprecatedToolCallback callback) override;
  void Cancel() override;
  std::string DebugString() const override;
  GURL JournalURL() const override;
  std::string JournalEvent() const override;
  void UpdateTaskBeforeInvoke(ActorTask& task,
                              DeprecatedToolCallback callback) const override;
  ActorSurfaceHandle GetTargetActorSurface() const override;

  // Enforces UTF-8 validity and size/line caps on a renderer-supplied response
  // before forwarding it to callers or protos.
  static void SanitizeResponse(mojom::ExecuteJsResponse& response);

 private:
  enum class Lifecycle { kInitial, kInvokeSent, kDone };

  // WebContentsObserver implementation.
  void RenderFrameDeleted(content::RenderFrameHost* rfh) override;
  void OnTabWillBeRemoved(tabs::TabInterface* tab,
                          tabs::TabInterface::DetachReason reason);
  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override;

  // Dismisses any pre-existing active or pending tab-modal JavaScript dialog
  // on `initial_frame`'s WebContents, then re-validates that `this`, the
  // target surface/WebContents, and the target primary main frame remain alive
  // and untainted (closing a dialog runs callbacks synchronously). Returns the
  // re-validated frame with `callback` untouched on success. Returns nullptr if
  // `this` was synchronously destroyed (leaving `callback` untouched) or
  // re-validation failed (consuming `callback` via `PostErrorResult()`, which
  // may destroy `this`); callers must return immediately without touching
  // `this`.
  content::RenderFrameHost* DismissExistingDialogAndRevalidate(
      content::RenderFrameHost& initial_frame,
      DeprecatedToolCallback& callback);
  void OnToolInvoked(mojom::ActionResultPtr result);
  void OnDocumentTainted(content::RenderFrameHost& tainted_rfh);
  void PostErrorResult(DeprecatedToolCallback tool_callback,
                       mojom::ActionResultCode code,
                       const std::string& message = "");
  void OnToolTimeout();
  // Cancels the tool in the renderer, terminating its script if it is running.
  void CancelInRenderer();
  // Stops waiting for the tool, and cancels it in the renderer unless it
  // finished there.
  void TearDown();

  Lifecycle lifecycle_{Lifecycle::kInitial};
  ActorSurfaceHandle actor_surface_handle_;
  const base::UnguessableToken target_document_id_;
  const std::string script_code_;
  // See `mojom::ExecuteJsAction::timeout_ms`.
  const uint32_t timeout_ms_;
  DeprecatedToolCallback tool_done_callback_;

  mojo::AssociatedRemote<chrome::mojom::ChromeRenderFrame>
      target_document_render_frame_;
  // Cancels the tool off the renderer's main thread, which its script can
  // block.
  mojo::Remote<mojom::ExecuteJsCanceller> canceller_;
  content::WeakDocumentPtr target_document_;
  content::FrameTreeNodeId target_frame_tree_node_id_;

  base::OneShotTimer timeout_timer_;
  base::CallbackListSubscription tab_will_detach_subscription_;
  base::CallbackListSubscription document_tainted_subscription_;
  base::WeakPtrFactory<ExecuteJsToolHost> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_EXECUTE_JS_TOOL_HOST_H_
