// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/script_tools/script_tool_document_user_data.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>

#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "content/browser/bad_message.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_frame_host_delegate.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_frame_host_manager.h"
#include "content/browser/renderer_host/script_tools/script_tool_change_service.h"
#include "content/browser/renderer_host/script_tools/script_tool_continuation_manager.h"
#include "content/browser/renderer_host/script_tools/script_tool_page_user_data.h"
#include "content/browser/renderer_host/script_tools/tool_observation_manager.h"
#include "content/browser/renderer_host/script_tools/utils.h"
#include "content/browser/site_instance_impl.h"
#include "content/public/browser/weak_document_ptr.h"
#include "mojo/public/cpp/bindings/message.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/script_tools/script_tool_utils.h"
#include "url/origin.h"

namespace content {

namespace {

bool IsScriptToolOwnerRequestedByOrigin(
    const url::Origin& tool_owner_origin,
    const url::Origin& caller_origin,
    const std::vector<url::Origin>& from_origins) {
  if (caller_origin.IsSameOriginWith(tool_owner_origin)) {
    return true;
  }
  return std::ranges::contains(from_origins, tool_owner_origin);
}

// Tools with natural language properties take JSON input, and other tools take
// structured input; see `blink.mojom.ScriptToolData`. A tool's kind is fixed
// for its `tool_id`, and the renderer learns it from `GetScriptTools()` and
// picks the encoding from it (`Tool#execute()` clones the input of tools
// without natural language properties; `executeTool()`, which only sends JSON,
// rejects those tools up front), so a mismatch can only come from a
// misbehaving renderer.
bool ToolTakesStructuredInput(const blink::mojom::ScriptTool& tool) {
  return !tool.natural_language_properties;
}

// `has_structured_input` is whether the tool got structured input rather than
// JSON (see `blink.mojom.ScriptToolData`), which it rejects with
// `kInvalidInputArguments` when it can't be deserialized in the tool's realm.
blink::mojom::ExecuteRemoteScriptToolError ToExecuteRemoteScriptToolError(
    blink::mojom::ScriptToolErrorCode code,
    bool has_structured_input) {
  switch (code) {
    case blink::mojom::ScriptToolErrorCode::kInvalidToolName:
      return blink::mojom::ExecuteRemoteScriptToolError::kNotFoundError;
    case blink::mojom::ScriptToolErrorCode::kInvalidInputArguments:
      return has_structured_input
                 ? blink::mojom::ExecuteRemoteScriptToolError::kDataCloneError
                 : blink::mojom::ExecuteRemoteScriptToolError::kDataError;
    case blink::mojom::ScriptToolErrorCode::kMissingRequiredSubmitButton:
    case blink::mojom::ScriptToolErrorCode::kToolInvocationFailed:
      return blink::mojom::ExecuteRemoteScriptToolError::kOperationError;
    case blink::mojom::ScriptToolErrorCode::kToolCancelled:
      return blink::mojom::ExecuteRemoteScriptToolError::kAbortError;
  }
}

// Returns whether every ancestor of `rfh` is same-origin with it, or allowed by
// `composition_under_ancestors`. Like permissions policy inheritance, this
// stops at the root of `rfh`'s frame tree, which is a GuestView's main frame
// for frames in a GuestView: the GuestView's embedder isn't an ancestor.
bool AllowsCompositionWithAncestors(
    const RenderFrameHost& rfh,
    const blink::mojom::CompositionUnderAncestors&
        composition_under_ancestors) {
  base::span<const url::Origin> allowed_origins;
  switch (composition_under_ancestors.which()) {
    case blink::mojom::CompositionUnderAncestors::Tag::kScope:
      switch (composition_under_ancestors.get_scope()) {
        case blink::mojom::ScriptToolsAllowedOrigins::kAll:
          return true;
        case blink::mojom::ScriptToolsAllowedOrigins::kSameOrigin:
          break;
      }
      break;
    case blink::mojom::CompositionUnderAncestors::Tag::kOrigins:
      allowed_origins = composition_under_ancestors.get_origins();
      break;
  }
  const url::Origin& origin = rfh.GetLastCommittedOrigin();
  for (const RenderFrameHost* ancestor = rfh.GetParentOrOuterDocument();
       ancestor; ancestor = ancestor->GetParentOrOuterDocument()) {
    const url::Origin& ancestor_origin = ancestor->GetLastCommittedOrigin();
    if (!ancestor_origin.IsSameOriginWith(origin) &&
        !std::ranges::contains(allowed_origins, ancestor_origin)) {
      return false;
    }
  }
  return true;
}

}  // namespace

DOCUMENT_USER_DATA_KEY_IMPL(ScriptToolDocumentUserData);

ScriptToolDocumentUserData::ScriptToolDocumentUserData(RenderFrameHost* rfh)
    : DocumentUserData<ScriptToolDocumentUserData>(rfh) {}

// TODO(https://crbug.com/508285989): In the destructor, implement the implicit
// unregistering of all `script_tools_` and invoking
// `LegacyNotifyToolChangeToFrameTree()` on any relevant documents. Right now,
// the destructor only supports the cancelling of pending tool execution in the
// calling renderer process, when the tool host's document is destroyed.
ScriptToolDocumentUserData::~ScriptToolDocumentUserData() {
  auto& rfh_impl = static_cast<RenderFrameHostImpl&>(render_frame_host());
  if (auto* continuation_manager =
          ScriptToolContinuationManager::GetForRenderFrameHost(
              render_frame_host())) {
    continuation_manager->OnDocumentDestroyed(rfh_impl.GetDocumentToken());
  }
  auto& page = render_frame_host().GetPage();
  auto* page_data = ScriptToolPageUserData::GetForPage(page);
  if (page_data) {
    page_data->CancelPendingScriptToolExecutionsForDocument(
        rfh_impl.GetDocumentToken());
  }
  // Delete before dispatching a notification to the service below, so this
  // document isn't notified about itself. The notification doesn't call back
  // into this document: observers only post IPCs, and `GetForCurrentDocument()`
  // already returns null for this document, so its tools are sent as empty.
  //
  // This only reaches observers when the document is replaced in the same
  // RenderFrameHost (e.g. the initial empty document by the first navigation):
  // the observer's token still resolves to the frame, whose current document
  // is now the new one. When the RenderFrameHost itself is replaced, this
  // document is no longer current by the time this runs: observers holding a
  // proxy's token are notified by `RenderFrameHostManager::CommitPending()`,
  // and observers holding this RenderFrameHost's token learn about the change
  // from the renderer (frame swap or detach).
  tool_observation_manager_.reset();
  if (auto* service = ScriptToolChangeService::ForIfExists(rfh_impl)) {
    service->NotifyToolsChanged(rfh_impl);
  }
}

// static
void ScriptToolDocumentUserData::Bind(
    RenderFrameHost* rfh,
    mojo::PendingAssociatedReceiver<blink::mojom::ModelContextHost> receiver) {
  auto* user_data = ScriptToolDocumentUserData::GetForCurrentDocument(rfh);
  if (user_data) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(rfh->GetProcess(),
                                    bad_message::RFHI_WEBMCP_DUPLICATE_BIND);
    return;
  }
  user_data = ScriptToolDocumentUserData::GetOrCreateForCurrentDocument(rfh);
  user_data->receiver_.Bind(std::move(receiver));
}

void ScriptToolDocumentUserData::BindModelContext(
    mojo::PendingAssociatedRemote<blink::mojom::ModelContext> model_context) {
  if (model_context_remote_.is_bound()) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(
        render_frame_host().GetProcess(),
        bad_message::RFHI_WEBMCP_DUPLICATE_SET_RECEIVER);
    return;
  }
  model_context_remote_.Bind(std::move(model_context));
}

ScriptToolDocumentUserData::RegisteredScriptTool::RegisteredScriptTool(
    blink::mojom::ScriptToolPtr tool,
    std::vector<url::Origin> exposed_origins,
    bool allows_composition_with_ancestors)
    : tool(std::move(tool)),
      exposed_origins(std::move(exposed_origins)),
      allows_composition_with_ancestors(allows_composition_with_ancestors) {}
ScriptToolDocumentUserData::RegisteredScriptTool::RegisteredScriptTool(
    RegisteredScriptTool&&) = default;
ScriptToolDocumentUserData::RegisteredScriptTool&
ScriptToolDocumentUserData::RegisteredScriptTool::operator=(
    RegisteredScriptTool&&) = default;
ScriptToolDocumentUserData::RegisteredScriptTool::~RegisteredScriptTool() =
    default;

std::vector<blink::mojom::ScriptToolPtr>
ScriptToolDocumentUserData::GetScriptToolsForHostedAgents() {
  std::vector<blink::mojom::ScriptToolPtr> tools;
  if (!render_frame_host().IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kToolComposition)) {
    return tools;
  }
  for (const RegisteredScriptTool& registered_tool : script_tools_) {
    if (registered_tool.tool->natural_language_properties &&
        registered_tool.allows_composition_with_ancestors) {
      tools.push_back(registered_tool.tool.Clone());
    }
  }
  return tools;
}

// static
std::vector<blink::mojom::ExposedScriptToolPtr>
ScriptToolDocumentUserData::GetToolsAccessibleTo(
    RenderFrameHost& tool_owner_document,
    RenderFrameHost& observer_document) {
  std::vector<blink::mojom::ExposedScriptToolPtr> all_tools;
  const url::Origin& caller_origin = observer_document.GetLastCommittedOrigin();
  SiteInstanceGroup* site_instance_group =
      static_cast<SiteInstanceImpl*>(observer_document.GetSiteInstance())
          ->group();
  const url::Origin& tool_owner_origin =
      tool_owner_document.GetLastCommittedOrigin();

  auto* data =
      ScriptToolDocumentUserData::GetForCurrentDocument(&tool_owner_document);
  if (!data || data->script_tools_.empty()) {
    return all_tools;
  }

  // Find the frame (it could be local or remote) that the caller can use
  // to reference the `Window` hosting the tools. Even between active frames, a
  // cross-site frame may lack a proxy in `site_instance_group` (e.g. if
  // `RenderFrameHostManager::UnloadOldFrame` returned early without creating
  // a replacement proxy when the old frame wasn't live and that group later
  // recovered).
  std::optional<blink::FrameToken> token =
      static_cast<RenderFrameHostImpl&>(tool_owner_document)
          .frame_tree_node()
          ->render_manager()
          ->GetFrameTokenForSiteInstanceGroup(site_instance_group);
  if (!token) {
    return all_tools;
  }

  const auto& local_tools = data->script_tools_;
  for (const auto& t : local_tools) {
    if (!script_tools_utils::IsScriptToolExposedToOrigin(
            tool_owner_origin, t.exposed_origins,
            /*accessing_origin=*/caller_origin)) {
      continue;
    }

    blink::mojom::ScriptToolPtr exposed_tool = t.tool.Clone();

    all_tools.push_back(blink::mojom::ExposedScriptTool::New(
        std::move(exposed_tool), *token, tool_owner_origin));
  }
  return all_tools;
}

void ScriptToolDocumentUserData::RegisterScriptTool(
    blink::mojom::ScriptToolPtr tool,
    const std::vector<url::Origin>& exposed_origins,
    blink::mojom::CompositionUnderAncestorsPtr composition_under_ancestors,
    RegisterScriptToolCallback callback) {
  if (!blink::features::IsAnyWebMCPEnabled()) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(render_frame_host().GetProcess(),
                                    bad_message::RFHI_WEBMCP_NOT_ENABLED);
    std::move(callback).Run();
    return;
  }

  // Kill the renderer if it tries to register a tool with an invalid name,
  // because the renderer should prevent this.
  if (!blink::IsValidScriptToolName(tool->name)) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(render_frame_host().GetProcess(),
                                    bad_message::RFHI_WEBMCP_INVALID_TOOL_NAME);
    std::move(callback).Run();
    return;
  }

  // Kill the renderer if it tries to register a tool without a `tool_id`, or
  // with a `tool_id` that is invalid or already registered in `this`. The
  // renderer mints this ID, but the browser verifies that it is valid and
  // unique.
  if (!tool->tool_id || !blink::IsValidScriptToolToken(*tool->tool_id) ||
      std::ranges::any_of(script_tools_, [&](const RegisteredScriptTool& t) {
        return t.tool->tool_id == tool->tool_id;
      })) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(
        render_frame_host().GetProcess(),
        bad_message::RFHI_WEBMCP_REGISTER_INVALID_TOOL_ID);
    std::move(callback).Run();
    return;
  }

  // Kill the renderer if it tries to register a duplicate tool name (*even* if
  // `tool_id` is unique), because the renderer should prevent this. Tools must
  // be unique in both ID and name within `this`.
  if (std::ranges::any_of(script_tools_, [&](const RegisteredScriptTool& t) {
        return t.tool->name == tool->name;
      })) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(
        render_frame_host().GetProcess(),
        bad_message::RFHI_WEBMCP_REGISTER_DUPLICATE_TOOL_NAME);
    std::move(callback).Run();
    return;
  }

  for (const auto& origin : exposed_origins) {
    if (!network::IsOriginPotentiallyTrustworthy(origin)) {
      // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
      bad_message::ReceivedBadMessage(
          render_frame_host().GetProcess(),
          bad_message::RFHI_WEBMCP_EXPOSED_UNTRUSTWORTHY_ORIGIN);
      std::move(callback).Run();
      return;
    }
  }

  if (composition_under_ancestors->is_origins() &&
      composition_under_ancestors->get_origins().empty()) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(
        render_frame_host().GetProcess(),
        bad_message::RFHI_WEBMCP_EMPTY_COMPOSITION_ORIGINS);
    std::move(callback).Run();
    return;
  }

  script_tools_.emplace_back(
      std::move(tool), exposed_origins,
      AllowsCompositionWithAncestors(render_frame_host(),
                                     *composition_under_ancestors));
  OnToolsChanged(exposed_origins);
  std::move(callback).Run();
}

void ScriptToolDocumentUserData::UnregisterScriptTool(
    const blink::ScriptToolToken& tool_id) {
  if (!blink::features::IsAnyWebMCPEnabled()) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(render_frame_host().GetProcess(),
                                    bad_message::RFHI_WEBMCP_NOT_ENABLED);
    return;
  }

  auto it = std::find_if(script_tools_.begin(), script_tools_.end(),
                         [&](const RegisteredScriptTool& t) {
                           return t.tool->tool_id == tool_id;
                         });
  if (it == script_tools_.end()) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(
        render_frame_host().GetProcess(),
        bad_message::RFHI_WEBMCP_UNREGISTER_INVALID_TOOL_ID);
    return;
  }

  std::vector<url::Origin> exposed_origins = std::move(it->exposed_origins);

  script_tools_.erase(it);

  OnToolsChanged(exposed_origins);
}

void ScriptToolDocumentUserData::GetScriptTools(
    const std::vector<url::Origin>& from_origins,
    GetScriptToolsCallback callback) {
  // Legacy `ModelContext.getTools()` IPC, gated strictly on legacy `kWebMCP`.
  if (!base::FeatureList::IsEnabled(blink::features::kWebMCP)) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(render_frame_host().GetProcess(),
                                    bad_message::RFHI_WEBMCP_NOT_ENABLED);
    std::move(callback).Run({});
    return;
  }

  // Only active and prerendering documents are current in their FrameTreeNode.
  // Back-forward cached or pending-deletion callers (e.g. `getTools()` invoked
  // during `pagehide` or an in-flight IPC racing with navigation commit) cannot
  // query `FrameTreeNode::render_manager()`, which now points to the new
  // document.
  if (!script_tools_utils::IsActiveOrPrerendering(render_frame_host())) {
    std::move(callback).Run({});
    return;
  }

  const url::Origin& caller_origin =
      render_frame_host().GetLastCommittedOrigin();

  std::vector<blink::mojom::ExposedScriptToolPtr> all_tools;
  RenderFrameHost* main_frame = render_frame_host().GetMainFrame();
  main_frame->ForEachRenderFrameHostWithAction([&](RenderFrameHost* rfh) {
    if (rfh->GetMainFrame() != main_frame ||
        !script_tools_utils::IsActiveOrPrerendering(*rfh)) {
      return RenderFrameHost::FrameIterationAction::kSkipChildren;
    }

    const url::Origin& tool_owner_origin = rfh->GetLastCommittedOrigin();
    if (!IsScriptToolOwnerRequestedByOrigin(tool_owner_origin, caller_origin,
                                            from_origins)) {
      return RenderFrameHost::FrameIterationAction::kContinue;
    }

    std::ranges::move(GetToolsAccessibleTo(*rfh, render_frame_host()),
                      std::back_inserter(all_tools));
    return RenderFrameHost::FrameIterationAction::kContinue;
  });

  std::ranges::sort(all_tools, [](const blink::mojom::ExposedScriptToolPtr& a,
                                  const blink::mojom::ExposedScriptToolPtr& b) {
    return a->tool->name < b->tool->name;
  });

  std::move(callback).Run(std::move(all_tools));
}

void ScriptToolDocumentUserData::ExecuteRemoteScriptTool(
    const blink::ToolInvocationToken& invocation_id,
    const blink::ScriptToolToken& tool_id,
    const blink::FrameToken& tool_owner_frame_token,
    const url::Origin& expected_target_origin,
    blink::mojom::ScriptToolDataPtr input,
    ExecuteRemoteScriptToolCallback callback) {
  if (!blink::features::IsAnyWebMCPEnabled()) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(render_frame_host().GetProcess(),
                                    bad_message::RFHI_WEBMCP_NOT_ENABLED);
    std::move(callback).Run(
        nullptr, blink::mojom::ExecuteRemoteScriptToolError::kInvalidStateError,
        nullptr);
    return;
  }

  auto* existing_page_data =
      ScriptToolPageUserData::GetForPage(render_frame_host().GetPage());
  if (!blink::IsValidScriptToolToken(invocation_id) ||
      (existing_page_data &&
       existing_page_data->HasPendingScriptToolExecution(invocation_id))) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(
        render_frame_host().GetProcess(),
        bad_message::RFHI_WEBMCP_INVALID_INVOCATION_ID);
    std::move(callback).Run(
        nullptr, blink::mojom::ExecuteRemoteScriptToolError::kInvalidStateError,
        nullptr);
    return;
  }

  // Renderers mint a new `invocation_id` for each tool execution, so reusing
  // one is a bad message. Check for an existing continuation explicitly: a
  // continuation can outlive its tool execution (e.g. an unredeemed token stays
  // redeemable after the caller cancels). Otherwise, the target's
  // `RequestContinuationToken()` would find that continuation and kill the
  // target's renderer instead of the caller's. Also check for a registered
  // browser-initiated execution, which `RequestContinuationToken()` would
  // otherwise ignore in favor of this execution.
  if (auto* continuation_manager =
          ScriptToolContinuationManager::GetForRenderFrameHost(
              render_frame_host());
      continuation_manager &&
      continuation_manager->IsInvocationIdInUse(invocation_id)) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(
        render_frame_host().GetProcess(),
        bad_message::RFHI_WEBMCP_INVALID_TOOL_CONTINUATION);
    std::move(callback).Run(
        nullptr, blink::mojom::ExecuteRemoteScriptToolError::kInvalidStateError,
        nullptr);
    return;
  }

  RenderFrameHostImpl* target_rfh = nullptr;

  if (tool_owner_frame_token.Is<blink::LocalFrameToken>()) {
    target_rfh = static_cast<RenderFrameHostImpl*>(
        RenderFrameHost::FromFrameToken(GlobalRenderFrameHostToken(
            render_frame_host().GetProcess()->GetID(),
            tool_owner_frame_token.GetAs<blink::LocalFrameToken>())));
  } else {
    target_rfh =
        static_cast<RenderFrameHostImpl*>(RenderFrameHost::FromPlaceholderToken(
            render_frame_host().GetProcess()->GetDeprecatedID(),
            tool_owner_frame_token.GetAs<blink::RemoteFrameToken>()));
  }

  // Don't kill the renderer, since legitimate script can target a document that
  // no longer exists, or simply target the *wrong* document. It can also target
  // a document in another frame tree, but at the moment we do not support
  // cross-frame-tree, same-browsing-context-group tool execution, hence the
  // main-frame check below.
  RenderFrameHost* main_frame = render_frame_host().GetMainFrame();
  if (!target_rfh || main_frame != target_rfh->GetMainFrame()) {
    std::move(callback).Run(
        nullptr, blink::mojom::ExecuteRemoteScriptToolError::kInvalidStateError,
        nullptr);
    return;
  }

  // Verify that `target_rfh`'s origin matches the origin that the tool invoker
  // expects the tool to run in. This is necessary because it is possible that
  // the `tool_owner_frame_token` points to a `RenderFrameProxyHost` whose frame
  // tree node's `current_frame_host()` has changed since tool registration.
  if (!target_rfh->GetLastCommittedOrigin().IsSameOriginWith(
          expected_target_origin)) {
    std::move(callback).Run(
        nullptr, blink::mojom::ExecuteRemoteScriptToolError::kNotFoundError,
        nullptr);
    return;
  }

  auto* target_data =
      ScriptToolDocumentUserData::GetForCurrentDocument(target_rfh);
  // Don't kill the renderer, since legitimate script can target the wrong
  // document, including one that has never touched its `modelContext` accessor,
  // and therefore does not have `target_data`. However, if our API ever moves
  // to opaque "Tool" interface that internally encapsulates a tool host's frame
  // token instead of making JavaScript pass it in via a `Window` argument, then
  // we'd be able to terminate the renderer here, since it would not be possible
  // for a legitimate renderer to supply a frame token targeting a frame host
  // that exists, but does not have `target_data`.
  if (!target_data) {
    std::move(callback).Run(
        nullptr, blink::mojom::ExecuteRemoteScriptToolError::kNotFoundError,
        nullptr);
    return;
  }

  auto& tools = target_data->script_tools_;
  auto it = std::find_if(tools.begin(), tools.end(),
                         [&](const RegisteredScriptTool& t) {
                           return t.tool->tool_id == tool_id;
                         });

  // Don't kill the renderer, since legitimate script can provide the id of a
  // tool that doesn't exist (including one that did exist, but got unregistered
  // by the time the call to invoke it here).
  if (it == tools.end()) {
    std::move(callback).Run(
        nullptr, blink::mojom::ExecuteRemoteScriptToolError::kNotFoundError,
        nullptr);
    return;
  }

  // Don't kill the renderer here, since legitimate script can target a tool in
  // another document that it might have been told about, but technically cannot
  // access.
  if (!script_tools_utils::IsScriptToolExposedToOrigin(
          /*tool_owner_origin=*/target_rfh->GetLastCommittedOrigin(),
          it->exposed_origins,
          /*accessing_origin=*/render_frame_host().GetLastCommittedOrigin())) {
    std::move(callback).Run(
        nullptr, blink::mojom::ExecuteRemoteScriptToolError::kNotFoundError,
        nullptr);
    return;
  }

  // See `ToolTakesStructuredInput()`: only a misbehaving renderer sends a tool
  // the encoding it doesn't take.
  const bool has_structured_input = input->is_structured();
  if (has_structured_input != ToolTakesStructuredInput(*it->tool)) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(
        render_frame_host().GetProcess(),
        bad_message::RFHI_WEBMCP_INVALID_TOOL_INPUT);
    std::move(callback).Run(
        nullptr, blink::mojom::ExecuteRemoteScriptToolError::kInvalidStateError,
        nullptr);
    return;
  }

  // At this point, it is safe to invoke the tool in the target renderer pointed
  // to by `target_data`.
  ScriptToolPageUserData* page_data =
      ScriptToolPageUserData::GetOrCreateForPage(target_rfh->GetPage());
  ScriptToolPageUserData::PendingScriptToolExecution execution;
  execution.caller_token =
      static_cast<RenderFrameHostImpl&>(render_frame_host()).GetDocumentToken();
  execution.target_token = target_rfh->GetDocumentToken();
  execution.target_document = target_rfh->GetWeakDocumentPtr();
  execution.tool_name = it->tool->name;
  if (!has_structured_input) {
    execution.json_input_arguments = input->get_json();
  }
  execution.callback = std::move(callback);
  page_data->AddPendingScriptToolExecution(invocation_id, std::move(execution));

  target_data->model_context_remote_->ExecuteScriptTool(
      invocation_id, tool_id, std::move(input),
      base::BindOnce(
          [](base::WeakPtr<ScriptToolPageUserData> page_data,
             WeakDocumentPtr target_document,
             blink::ToolInvocationToken invocation_id,
             bool has_structured_input, blink::mojom::ScriptToolDataPtr result,
             std::optional<blink::mojom::ScriptToolErrorCode> error_code,
             blink::mojom::ScriptToolRejectionPtr rejection) {
            // The target renderer only sends a rejection when the tool's
            // `execute()` callback rejected, which it reports as
            // `kToolInvocationFailed`, so anything else is a bad message.
            if (rejection &&
                (result || error_code != blink::mojom::ScriptToolErrorCode::
                                             kToolInvocationFailed)) {
              if (RenderFrameHost* target_rfh =
                      target_document.AsRenderFrameHostIfValid()) {
                // TODO(crbug.com/573662751): Migrate to
                // mojo::ReportBadMessage.
                bad_message::ReceivedBadMessage(
                    target_rfh->GetProcess(),
                    bad_message::RFHI_WEBMCP_INVALID_TOOL_REJECTION);
              }
              // Terminating the target's renderer destroys its document,
              // which settles this call with an "AbortError" (see
              // `CancelPendingScriptToolExecutionsForDocument()`).
              return;
            }
            // The target renderer sends a result in the same encoding as the
            // input it got (see `blink.mojom.ScriptToolData`), so a result in
            // the other encoding is a bad message too. So is a null result
            // without an error for structured input: that only means that a
            // declarative tool's form submission navigated, and declarative
            // tools take JSON.
            if ((result && result->is_structured() != has_structured_input) ||
                (has_structured_input && !result && !error_code)) {
              if (RenderFrameHost* target_rfh =
                      target_document.AsRenderFrameHostIfValid()) {
                // TODO(crbug.com/573662751): Migrate to
                // mojo::ReportBadMessage.
                bad_message::ReceivedBadMessage(
                    target_rfh->GetProcess(),
                    bad_message::RFHI_WEBMCP_INVALID_TOOL_RESULT);
              }
              // As above, terminating the target's renderer settles this call
              // with an "AbortError".
              return;
            }
            if (!page_data) {
              return;
            }
            std::optional<blink::mojom::ExecuteRemoteScriptToolError> error;
            if (rejection) {
              error = blink::mojom::ExecuteRemoteScriptToolError::
                  kToolExecutionError;
            } else if (error_code) {
              error = ToExecuteRemoteScriptToolError(*error_code,
                                                     has_structured_input);
            }
            page_data->CompletePendingScriptToolExecution(
                invocation_id, std::move(result), error, std::move(rejection));
          },
          page_data->GetWeakPtr(), target_rfh->GetWeakDocumentPtr(),
          invocation_id, has_structured_input));
}

void ScriptToolDocumentUserData::CancelRemoteScriptTool(
    const blink::ToolInvocationToken& invocation_id) {
  if (!blink::features::IsAnyWebMCPEnabled()) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(render_frame_host().GetProcess(),
                                    bad_message::RFHI_WEBMCP_NOT_ENABLED);
    return;
  }
  if (!blink::IsValidScriptToolToken(invocation_id)) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(
        render_frame_host().GetProcess(),
        bad_message::RFHI_WEBMCP_INVALID_INVOCATION_ID);
    return;
  }
  if (ScriptToolPageUserData* page_data =
          ScriptToolPageUserData::GetForPage(render_frame_host().GetPage())) {
    page_data->CancelPendingScriptToolExecution(invocation_id);
  }
}

void ScriptToolDocumentUserData::SetScriptToolsReady(bool ready) {
  if (!blink::features::IsAnyWebMCPEnabled()) {
    mojo::ReportBadMessage("WebMCP is not enabled.");
    return;
  }
  auto& rfh = static_cast<RenderFrameHostImpl&>(render_frame_host());
  const auto previous_state = rfh.GetScriptToolsReadyState();
  script_tools_waiting_ = !ready;
  if (previous_state != rfh.GetScriptToolsReadyState()) {
    rfh.delegate()->ScriptToolsReadyStateChanged(&rfh);
  }
}

void ScriptToolDocumentUserData::RequestContinuationToken(
    const blink::ToolInvocationToken& invocation_id,
    RequestContinuationTokenCallback callback) {
  auto* continuation_manager =
      ScriptToolContinuationManager::GetOrCreateForRenderFrameHost(
          render_frame_host());
  if (!continuation_manager) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  std::move(callback).Run(continuation_manager->RequestContinuationToken(
      render_frame_host(), invocation_id));
}

void ScriptToolDocumentUserData::RedeemContinuationToken(
    const blink::ContinuationToken& token,
    RedeemContinuationTokenCallback callback) {
  // Check this before looking up `continuation_manager`, which doesn't exist
  // until a document requests a continuation token.
  if (!ScriptToolContinuationManager::IsWebMCPContinuationsEnabled()) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(
        render_frame_host().GetProcess(),
        bad_message::RFHI_WEBMCP_INVALID_TOOL_CONTINUATION);
    std::move(callback).Run(false);
    return;
  }
  auto* continuation_manager =
      ScriptToolContinuationManager::GetForRenderFrameHost(render_frame_host());
  if (!continuation_manager) {
    std::move(callback).Run(false);
    return;
  }
  continuation_manager->RedeemContinuationToken(render_frame_host(), token,
                                                std::move(callback));
}

void ScriptToolDocumentUserData::OnToolsChanged(
    const std::vector<url::Origin>& exposed_origins) {
  auto& rfh_impl = static_cast<RenderFrameHostImpl&>(render_frame_host());
  if (auto* service = ScriptToolChangeService::ForIfExists(rfh_impl)) {
    service->NotifyToolsChanged(rfh_impl);
  }
  LegacyNotifyToolChangeToFrameTree(exposed_origins);
}

void ScriptToolDocumentUserData::LegacyNotifyToolChangeToFrameTree(
    const std::vector<url::Origin>& exposed_origins) {
  RenderFrameHost& rfh = render_frame_host();
  url::Origin tool_owner_origin = rfh.GetLastCommittedOrigin();

  RenderFrameHost* main_frame = rfh.GetMainFrame();
  main_frame->ForEachRenderFrameHostWithAction([&](RenderFrameHost* frame) {
    if (frame->GetMainFrame() != main_frame) {
      return RenderFrameHost::FrameIterationAction::kSkipChildren;
    }

    if (script_tools_utils::IsScriptToolExposedToOrigin(
            tool_owner_origin, exposed_origins,
            /*accessing_origin=*/frame->GetLastCommittedOrigin())) {
      auto* data = ScriptToolDocumentUserData::GetForCurrentDocument(frame);
      if (!data) {
        return RenderFrameHost::FrameIterationAction::kContinue;
      }

      if (data->model_context_remote_.is_bound()) {
        data->model_context_remote_->NotifyToolChange();
      }
    }
    return RenderFrameHost::FrameIterationAction::kContinue;
  });
}

void ScriptToolDocumentUserData::SetObservedFrameTokens(
    const std::vector<blink::FrameToken>& observed_frame_tokens) {
  // `ToolSource` observation IPC, gated strictly on `kWebMCPv2`.
  if (!base::FeatureList::IsEnabled(blink::features::kWebMCPv2)) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(render_frame_host().GetProcess(),
                                    bad_message::RFHI_WEBMCP_NOT_ENABLED);
    return;
  }
  // The renderer should bind this before sending any messages.
  if (!model_context_remote_.is_bound()) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(
        render_frame_host().GetProcess(),
        bad_message::RFHI_WEBMCP_OBSERVE_WITHOUT_MODEL_CONTEXT);
    return;
  }
  if (!tool_observation_manager_) {
    // Unretained is safe since `this` owns `tool_observation_manager_`.
    tool_observation_manager_ = std::make_unique<ToolObservationManager>(
        static_cast<RenderFrameHostImpl&>(render_frame_host()),
        base::BindRepeating(
            &ScriptToolDocumentUserData::NotifyObservedScriptToolsChanged,
            base::Unretained(this)));
  }
  if (!tool_observation_manager_->SetObservedFrameTokens(
          observed_frame_tokens)) {
    // TODO(crbug.com/573662751): Migrate to mojo::ReportBadMessage.
    bad_message::ReceivedBadMessage(
        render_frame_host().GetProcess(),
        bad_message::RFHI_WEBMCP_OBSERVED_FRAME_TOKEN_IN_OTHER_GROUP);
  }
}

void ScriptToolDocumentUserData::NotifyObservedScriptToolsChanged(
    const blink::FrameToken& observed_frame_token,
    std::vector<blink::mojom::ExposedScriptToolPtr> tools) {
  // `SetObservedFrameTokens()` rejects documents whose `ModelContext` isn't
  // bound, and the remote is never unbound passively.
  CHECK(model_context_remote_.is_bound());
  model_context_remote_->NotifyObservedScriptToolsChanged(observed_frame_token,
                                                          std::move(tools));
}

}  // namespace content
