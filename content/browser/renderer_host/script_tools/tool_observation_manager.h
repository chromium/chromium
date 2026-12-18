// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_RENDERER_HOST_SCRIPT_TOOLS_TOOL_OBSERVATION_MANAGER_H_
#define CONTENT_BROWSER_RENDERER_HOST_SCRIPT_TOOLS_TOOL_OBSERVATION_MANAGER_H_

#include <variant>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/observer_list_types.h"
#include "content/common/content_export.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom.h"

namespace content {

class RenderFrameHostImpl;
class RenderFrameProxyHost;
class SiteInstanceGroup;

// Notifies a Document when the script tools that it has access to change. This
// is 1:1 with a Document.
class CONTENT_EXPORT ToolObservationManager final
    : public base::CheckedObserver {
 public:
  // Called with the tools of `observed_frame_token`'s document that the
  // observer document has access to.
  using ToolsChangedCallback = base::RepeatingCallback<void(
      const blink::FrameToken& observed_frame_token,
      std::vector<blink::mojom::ExposedScriptToolPtr> tools)>;

  // `observer_document` must outlive this.
  ToolObservationManager(RenderFrameHostImpl& observer_document,
                         ToolsChangedCallback on_tools_changed);
  ToolObservationManager(const ToolObservationManager&) = delete;
  ToolObservationManager& operator=(const ToolObservationManager&) = delete;
  ~ToolObservationManager() override;

  RenderFrameHostImpl& observer_document() { return *observer_document_; }

  // Replaces the observed frame tokens. Returns false if any token refers to a
  // frame or proxy in another SiteInstanceGroup.
  [[nodiscard]] bool SetObservedFrameTokens(
      const std::vector<blink::FrameToken>& observed_frame_tokens);

  // Called when the tools of `rfh` change, including when its document is
  // replaced by another in the same RenderFrameHost (see
  // `~ScriptToolDocumentUserData()`), and when `rfh` becomes the current
  // RenderFrameHost of its frame (see
  // `RenderFrameHostManager::CommitPending()`). Only provides notifications for
  // a RenderFrameHost in `observer_document_`'s BrowsingInstance. Runs while
  // `ScriptToolChangeService` iterates its observers, so it must only post
  // IPCs: it must not run script, or create or destroy documents.
  void OnToolsChanged(RenderFrameHostImpl& rfh);

 private:
  // The RenderFrameHost or RenderFrameProxyHost that a FrameToken refers to in
  // the observer's process. The pointer is null if there's none.
  using ResolvedFrame =
      std::variant<RenderFrameHostImpl*, RenderFrameProxyHost*>;
  ResolvedFrame ResolveFrameToken(const blink::FrameToken& token) const;
  // Returns the SiteInstanceGroup of the RenderFrameHost or
  // RenderFrameProxyHost that `token` refers to in the observer's process, or
  // null if there's none.
  SiteInstanceGroup* GetSiteInstanceGroup(const blink::FrameToken& token) const;
  // Returns the document whose tools are sent for `observed_frame_token`, or
  // null if there's no current Document associated with this token.
  // `observed_frame_token` must be in `observed_frame_tokens_`.
  RenderFrameHostImpl* GetObservedDocumentIfCurrent(
      const blink::FrameToken& observed_frame_token) const;
  // Sends the tools of `document` that the observer has access to for
  // `observed_frame_token`.
  void SendTools(const blink::FrameToken& observed_frame_token,
                 RenderFrameHostImpl& document);
  void StopObserving();

  const raw_ref<RenderFrameHostImpl> observer_document_;
  const ToolsChangedCallback on_tools_changed_;
  // Only tokens of a frame or proxy in the observer's SiteInstanceGroup.
  base::flat_set<blink::FrameToken> observed_frame_tokens_;
  bool is_observing_ = false;
};

}  // namespace content

#endif  // CONTENT_BROWSER_RENDERER_HOST_SCRIPT_TOOLS_TOOL_OBSERVATION_MANAGER_H_
