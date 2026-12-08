// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/script_tools/utils.h"

#include <algorithm>
#include <utility>

#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_frame_host_manager.h"
#include "content/browser/renderer_host/script_tools/script_tool_document_user_data.h"
#include "content/browser/site_instance_impl.h"

namespace content::script_tools_utils {

bool IsScriptToolExposedToOrigin(
    const url::Origin& tool_owner_origin,
    const std::vector<url::Origin>& exposed_origins,
    const url::Origin& accessing_origin) {
  if (accessing_origin.IsSameOriginWith(tool_owner_origin)) {
    return true;
  }
  return std::ranges::contains(exposed_origins, accessing_origin);
}

std::vector<blink::mojom::ExposedScriptToolPtr> GetToolsAccessibleTo(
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
  if (!data) {
    return all_tools;
  }

  const auto& local_tools = data->script_tools();
  for (const auto& t : local_tools) {
    if (!IsScriptToolExposedToOrigin(tool_owner_origin, t->exposed_origins,
                                     /*accessing_origin=*/caller_origin)) {
      continue;
    }

    blink::mojom::ScriptToolPtr exposed_tool = t.Clone();
    // Find the frame (it could be local or remote) that the caller can use
    // to reference the `Window` hosting the tool.
    //
    // `token` will never be `nullopt`.
    blink::FrameToken token =
        *static_cast<RenderFrameHostImpl&>(tool_owner_document)
             .frame_tree_node()
             ->render_manager()
             ->GetFrameTokenForSiteInstanceGroup(site_instance_group);

    // Clear `exposed_origins` to prevent leaking the full list of
    // authorized origins to the calling renderer process.
    exposed_tool->exposed_origins.clear();

    all_tools.push_back(blink::mojom::ExposedScriptTool::New(
        std::move(exposed_tool), token, tool_owner_origin));
  }
  return all_tools;
}

}  // namespace content::script_tools_utils
