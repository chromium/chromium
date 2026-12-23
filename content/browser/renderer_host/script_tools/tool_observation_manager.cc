// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/script_tools/tool_observation_manager.h"

#include <utility>
#include <variant>

#include "base/check_op.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_frame_proxy_host.h"
#include "content/browser/renderer_host/script_tools/script_tool_change_service.h"
#include "content/browser/renderer_host/script_tools/script_tool_document_user_data.h"
#include "content/browser/renderer_host/script_tools/utils.h"
#include "content/browser/site_instance_group.h"
#include "content/browser/site_instance_impl.h"
#include "content/public/browser/render_process_host.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

namespace content {

ToolObservationManager::ToolObservationManager(
    RenderFrameHostImpl& observer_document,
    ToolsChangedCallback on_tools_changed)
    : observer_document_(observer_document),
      on_tools_changed_(std::move(on_tools_changed)) {}

ToolObservationManager::~ToolObservationManager() {
  StopObserving();
}

bool ToolObservationManager::SetObservedFrameTokens(
    const std::vector<blink::FrameToken>& observed_frame_tokens) {
  SiteInstanceGroup* observer_group =
      observer_document_->GetSiteInstance()->group();
  base::flat_set<blink::FrameToken> new_tokens;
  for (const blink::FrameToken& token : observed_frame_tokens) {
    // Tokens that don't resolve are ignored since the frame can be navigated,
    // detached, or removed.
    SiteInstanceGroup* group = GetSiteInstanceGroup(token);
    if (!group) {
      continue;
    }
    // A document must only reference frames in its own browsing context group.
    if (group != observer_group) {
      return false;
    }
    new_tokens.insert(token);
  }

  const base::flat_set<blink::FrameToken> old_tokens =
      std::exchange(observed_frame_tokens_, std::move(new_tokens));

  if (observed_frame_tokens_.empty()) {
    StopObserving();
    return true;
  }
  if (!is_observing_) {
    ScriptToolChangeService::For(*observer_document_).AddObserver(this);
    is_observing_ = true;
  }
  // Newly observed tokens get their tools right away, even if there are none.
  for (const blink::FrameToken& token : observed_frame_tokens_) {
    if (old_tokens.contains(token)) {
      continue;
    }
    if (RenderFrameHostImpl* document = GetObservedDocumentIfCurrent(token)) {
      SendTools(token, *document);
    }
  }
  return true;
}

void ToolObservationManager::OnToolsChanged(RenderFrameHostImpl& rfh) {
  for (const blink::FrameToken& token : observed_frame_tokens_) {
    if (GetObservedDocumentIfCurrent(token) == &rfh) {
      SendTools(token, rfh);
    }
  }
}

void ToolObservationManager::StopObserving() {
  if (!is_observing_) {
    return;
  }
  is_observing_ = false;
  if (auto* service =
          ScriptToolChangeService::ForIfExists(*observer_document_)) {
    service->RemoveObserver(this);
  }
}

ToolObservationManager::ResolvedFrame ToolObservationManager::ResolveFrameToken(
    const blink::FrameToken& token) const {
  RenderProcessHost* process = observer_document_->GetProcess();
  if (token.Is<blink::LocalFrameToken>()) {
    return RenderFrameHostImpl::FromFrameToken(
        process->GetID(), token.GetAs<blink::LocalFrameToken>());
  }
  // TODO(crbug.com/379869738): Use `GetID()` once
  // `RenderFrameProxyHost::FromFrameToken()` takes a `ChildProcessId`.
  return RenderFrameProxyHost::FromFrameToken(
      process->GetDeprecatedID(), token.GetAs<blink::RemoteFrameToken>());
}

SiteInstanceGroup* ToolObservationManager::GetSiteInstanceGroup(
    const blink::FrameToken& token) const {
  return std::visit(
      absl::Overload{[](RenderFrameHostImpl* rfh) -> SiteInstanceGroup* {
                       return rfh ? rfh->GetSiteInstance()->group() : nullptr;
                     },
                     [](RenderFrameProxyHost* proxy) -> SiteInstanceGroup* {
                       return proxy ? proxy->site_instance_group() : nullptr;
                     }},
      ResolveFrameToken(token));
}

RenderFrameHostImpl* ToolObservationManager::GetObservedDocumentIfCurrent(
    const blink::FrameToken& observed_frame_token) const {
  // `observed_frame_tokens_` only has tokens of a frame or proxy in the
  // observer's SiteInstanceGroup, which doesn't change.
  SiteInstanceGroup* observer_group =
      observer_document_->GetSiteInstance()->group();
  ResolvedFrame resolved = ResolveFrameToken(observed_frame_token);
  if (auto* rfh_ptr = std::get_if<RenderFrameHostImpl*>(&resolved)) {
    RenderFrameHostImpl* rfh = *rfh_ptr;
    if (!rfh) {
      return nullptr;
    }
    CHECK_EQ(rfh->GetSiteInstance()->group(), observer_group);
    // Frames in a prerendering page can observe other frames in that page.
    return script_tools_utils::IsActiveOrPrerendering(*rfh) ? rfh : nullptr;
  }

  RenderFrameProxyHost* proxy = std::get<RenderFrameProxyHost*>(resolved);
  if (!proxy) {
    return nullptr;
  }
  CHECK_EQ(proxy->site_instance_group(), observer_group);
  // The current document of the frame that `proxy` stands for, unless it's in
  // another browsing context group. That can happen until `proxy` is deleted
  // after a browsing context group swap of its frame (e.g. a popup navigating
  // to a document with COOP), or when `proxy` is an outer delegate proxy for a
  // fenced frame or guest view (the proxy is created in the embedder's
  // SiteInstanceGroup while the inner frame tree has its own BrowsingInstance).
  // See RenderFrameHostManager::CommitPending().
  RenderFrameHostImpl* document =
      proxy->frame_tree_node()->current_frame_host();
  // A frame's proxies can outlive its current document, e.g. a removed frame
  // whose document is running unload handlers stays in the frame tree, and a
  // SiteInstanceGroup created in the meantime gets a proxy for it.
  if (!script_tools_utils::IsActiveOrPrerendering(*document)) {
    return nullptr;
  }
  if (!observer_group->IsRelatedSiteInstanceGroup(
          document->GetSiteInstance()->group())) {
    return nullptr;
  }
  return document;
}

void ToolObservationManager::SendTools(
    const blink::FrameToken& observed_frame_token,
    RenderFrameHostImpl& document) {
  // Only the current document of a frame can run script.
  // TODO(crbug.com/581478899): Resync when the observer is restored from the
  // back/forward cache, and when an observed document is: its tools aren't
  // sent while it isn't active, and nothing sends them once it is again.
  if (!script_tools_utils::IsActiveOrPrerendering(*observer_document_)) {
    return;
  }
  on_tools_changed_.Run(observed_frame_token,
                        ScriptToolDocumentUserData::GetToolsAccessibleTo(
                            document, *observer_document_));
}

}  // namespace content
