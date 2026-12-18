// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_RENDERER_HOST_SCRIPT_TOOLS_UTILS_H_
#define CONTENT_BROWSER_RENDERER_HOST_SCRIPT_TOOLS_UTILS_H_

#include <vector>

#include "content/common/content_export.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom.h"
#include "url/origin.h"

namespace content {
class RenderFrameHost;
}  // namespace content

namespace content::script_tools_utils {

// Returns whether `rfh` is the current document of its frame, i.e. it's active
// or in a prerendering page. This is false for a document that has been
// replaced as its frame's current document, even before its lifecycle state is
// updated.
CONTENT_EXPORT bool IsActiveOrPrerendering(RenderFrameHost& rfh);

// Returns whether a tool registered by a document with `tool_owner_origin` and
// exposed to `exposed_origins` is accessible to `accessing_origin`.
CONTENT_EXPORT bool IsScriptToolExposedToOrigin(
    const url::Origin& tool_owner_origin,
    const std::vector<url::Origin>& exposed_origins,
    const url::Origin& accessing_origin);

// Returns the tools registered by `tool_owner_document` that are accessible to
// `observer_document`.
CONTENT_EXPORT std::vector<blink::mojom::ExposedScriptToolPtr>
GetToolsAccessibleTo(RenderFrameHost& tool_owner_document,
                     RenderFrameHost& observer_document);

}  // namespace content::script_tools_utils

#endif  // CONTENT_BROWSER_RENDERER_HOST_SCRIPT_TOOLS_UTILS_H_
