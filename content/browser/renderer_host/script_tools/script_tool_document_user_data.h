// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_RENDERER_HOST_SCRIPT_TOOLS_SCRIPT_TOOL_DOCUMENT_USER_DATA_H_
#define CONTENT_BROWSER_RENDERER_HOST_SCRIPT_TOOLS_SCRIPT_TOOL_DOCUMENT_USER_DATA_H_

#include <memory>
#include <string>
#include <vector>

#include "base/gtest_prod_util.h"
#include "base/memory/weak_ptr.h"
#include "content/common/content_export.h"
#include "content/public/browser/document_user_data.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_remote.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/content_extraction/model_context.mojom.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom.h"
#include "url/origin.h"

namespace content {

class RenderFrameHost;
class ToolObservationManager;

// `ScriptToolDocumentUserData` tracks registered tools and handles
// communication with `blink::ModelContext`. It is created on-demand when the
// renderer first accesses `document.modelContext`. If it does not exist for a
// frame, it means that frame has not used the API yet and does not need to
// receive broadcasts like `toolchange`.
class CONTENT_EXPORT ScriptToolDocumentUserData
    : public blink::mojom::ModelContextHost,
      public DocumentUserData<ScriptToolDocumentUserData> {
 public:
  explicit ScriptToolDocumentUserData(RenderFrameHost* rfh);
  ~ScriptToolDocumentUserData() override;

  static void Bind(
      RenderFrameHost* rfh,
      mojo::PendingAssociatedReceiver<blink::mojom::ModelContextHost> receiver);

  // blink::mojom::ModelContextHost implementation:
  void BindModelContext(
      mojo::PendingAssociatedRemote<blink::mojom::ModelContext> model_context)
      override;
  void RegisterScriptTool(
      blink::mojom::ScriptToolPtr tool,
      const std::vector<url::Origin>& exposed_origins,
      blink::mojom::CompositionUnderAncestorsPtr composition_under_ancestors,
      RegisterScriptToolCallback callback) override;
  void UnregisterScriptTool(const blink::ScriptToolToken& tool_id) override;
  void GetScriptTools(const std::vector<url::Origin>& from_origins,
                      GetScriptToolsCallback callback) override;
  void ExecuteRemoteScriptTool(
      const blink::ToolInvocationToken& invocation_id,
      const blink::ScriptToolToken& tool_id,
      const blink::FrameToken& tool_owner_frame_token,
      const url::Origin& expected_target_origin,
      blink::mojom::ScriptToolDataPtr input,
      ExecuteRemoteScriptToolCallback callback) override;
  void CancelRemoteScriptTool(
      const blink::ToolInvocationToken& invocation_id) override;
  void SetScriptToolsReady(bool ready) override;
  void RequestContinuationToken(
      const blink::ToolInvocationToken& invocation_id,
      RequestContinuationTokenCallback callback) override;
  void RedeemContinuationToken(
      const blink::ContinuationToken& token,
      RedeemContinuationTokenCallback callback) override;
  void SetObservedFrameTokens(
      const std::vector<blink::FrameToken>& observed_frame_tokens) override;

  // A tool registered by this document, with the origins (besides this
  // document's) that it's exposed to.
  struct RegisteredScriptTool {
    RegisteredScriptTool(blink::mojom::ScriptToolPtr tool,
                         std::vector<url::Origin> exposed_origins,
                         bool allows_composition_with_ancestors);
    RegisteredScriptTool(RegisteredScriptTool&&);
    RegisteredScriptTool& operator=(RegisteredScriptTool&&);
    ~RegisteredScriptTool();

    blink::mojom::ScriptToolPtr tool;
    std::vector<url::Origin> exposed_origins;
    // Whether every ancestor of this document is allowed by the tool's
    // `composedUnderAncestorOrigins`, so that the tool can be composed with the
    // tools and content of other frames. The ancestors of a document don't
    // change: a parent's navigation *must* destroy all child Documents. So this
    // state is computed at registration.
    bool allows_composition_with_ancestors;
  };

  // See `RenderFrameHost::GetScriptToolsForHostedAgents()`.
  std::vector<blink::mojom::ScriptToolPtr> GetScriptToolsForHostedAgents();

  // Returns the tools registered by `tool_owner_document` that are accessible
  // to `observer_document`.
  static std::vector<blink::mojom::ExposedScriptToolPtr> GetToolsAccessibleTo(
      RenderFrameHost& tool_owner_document,
      RenderFrameHost& observer_document);

  bool script_tools_waiting() const { return script_tools_waiting_; }

 private:
  friend class DocumentUserData<ScriptToolDocumentUserData>;
  friend class ScriptToolPageUserData;
  friend class ScriptToolContinuationManager;
  FRIEND_TEST_ALL_PREFIXES(ScriptToolUserDataBackForwardCacheBrowserTest,
                           GetScriptToolsInBackForwardCache);

  DOCUMENT_USER_DATA_KEY_DECL();

  // Iterates over all documents in the frame tree and notifies them that the
  // list of available tools has changed, provided their origin matches one in
  // `exposed_origins` for the tool.
  void LegacyNotifyToolChangeToFrameTree(
      const std::vector<url::Origin>& exposed_origins);

  // Called when a tool exposed to `exposed_origins` is registered or
  // unregistered by this document.
  void OnToolsChanged(const std::vector<url::Origin>& exposed_origins);

  // Sends this document the tools of the document it observes with
  // `observed_frame_token`.
  void NotifyObservedScriptToolsChanged(
      const blink::FrameToken& observed_frame_token,
      std::vector<blink::mojom::ExposedScriptToolPtr> tools);

  mojo::AssociatedReceiver<blink::mojom::ModelContextHost> receiver_{this};
  mojo::AssociatedRemote<blink::mojom::ModelContext> model_context_remote_;

  std::vector<RegisteredScriptTool> script_tools_;

  // Created when this document first observes frames.
  std::unique_ptr<ToolObservationManager> tool_observation_manager_;

  // Whether the document is waiting for script tools to be ready
  // via unsettled Promises passed to modelContext.waitForToolsUntil().
  bool script_tools_waiting_ = false;

  base::WeakPtrFactory<ScriptToolDocumentUserData> weak_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_RENDERER_HOST_SCRIPT_TOOLS_SCRIPT_TOOL_DOCUMENT_USER_DATA_H_
