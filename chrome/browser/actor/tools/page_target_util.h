// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_PAGE_TARGET_UTIL_H_
#define CHROME_BROWSER_ACTOR_TOOLS_PAGE_TARGET_UTIL_H_

#include <optional>
#include <string_view>

#include "base/types/optional_ref.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/shared_types.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/optimization_guide/content/browser/page_content_proto_util.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"

namespace content {
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace optimization_guide::proto {
class AnnotatedPageContent;
}  // namespace optimization_guide::proto

namespace actor {

// Returns the `RenderFrameHost` for a `PageTarget` associated with
// `actor_surface_handle`.
content::RenderFrameHost* FindTargetLocalRootFrame(
    ActorSurfaceHandle actor_surface_handle,
    PageTarget target);

// Return `TargetNodeInfo` from hit test against the last observed APC. Returns
// std::nullopt if Target does not hit any node.
//
// IMPORTANT: `target` must be provided in view-relative DIPs. This function
// will handle scaling to the appropriate coordinate space for APC lookup.
std::optional<optimization_guide::TargetNodeInfo>
FindLastObservedNodeForActionTarget(
    const optimization_guide::proto::AnnotatedPageContent* apc,
    const PageTarget& target,
    ActorSurfaceHandle actor_surface_handle);

// Validates that `candidate_frame` resolved for coordinate-based `target`
// matches the frame hit in the last observed APC (`target_node_info`).
bool ValidateTargetFrameCandidate(
    const PageTarget& target,
    content::RenderFrameHost* candidate_frame,
    content::WebContents& web_contents,
    base::optional_ref<const optimization_guide::TargetNodeInfo>
        target_node_info);

// Returns the most specific frame targeted by `target`, which may be a
// descendant of `local_root` rendered in the same process. Falls back to
// `local_root`.
content::RenderFrameHost& GetMostSpecificTargetFrame(
    const PageTarget& target,
    content::RenderFrameHost& local_root,
    content::WebContents& web_contents,
    base::optional_ref<const optimization_guide::TargetNodeInfo>
        observed_target_node_info);

// Returns the `autofill::FieldGlobalId` for a `PageTarget` given the last
// observed APC and `actor_surface_handle`.
//
// IMPORTANT: `target` must be provided in view-relative DIPs.
autofill::FieldGlobalId GetFieldIdFromPageTarget(
    const optimization_guide::proto::AnnotatedPageContent* last_observation,
    ActorSurfaceHandle actor_surface_handle,
    const PageTarget& target);

// Resolves the `RenderFrameHost` for `target` against `last_observation`,
// validating that coordinate targets hit the resolved frame's widget. Returns
// `nullptr` if the surface, observation match, frame, or widget check fails, or
// if last_observation is nullptr.
//
// IMPORTANT: `target` must be provided in view-relative DIPs.
content::RenderFrameHost* GetRenderFrameHostFromPageTarget(
    const optimization_guide::proto::AnnotatedPageContent* last_observation,
    ActorSurfaceHandle actor_surface_handle,
    const PageTarget& target);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_PAGE_TARGET_UTIL_H_
