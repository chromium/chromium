// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/script_tools/utils.h"

#include <algorithm>

#include "content/public/browser/render_frame_host.h"

namespace content::script_tools_utils {

bool IsActiveOrPrerendering(RenderFrameHost& rfh) {
  return rfh.IsActive() ||
         rfh.IsInLifecycleState(RenderFrameHost::LifecycleState::kPrerendering);
}

bool IsScriptToolExposedToOrigin(
    const url::Origin& tool_owner_origin,
    const std::vector<url::Origin>& exposed_origins,
    const url::Origin& accessing_origin) {
  if (accessing_origin.IsSameOriginWith(tool_owner_origin)) {
    return true;
  }
  return std::ranges::contains(exposed_origins, accessing_origin);
}

}  // namespace content::script_tools_utils
