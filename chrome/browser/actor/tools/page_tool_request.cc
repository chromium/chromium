// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/page_tool_request.h"

#include <optional>

#include "base/feature_list.h"
#include "base/notimplemented.h"
#include "chrome/browser/actor/tools/page_tool.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor/actor_constants.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "ui/gfx/geometry/point_conversions.h"

namespace actor {

using content::RenderFrameHost;
using content::WebContents;
using optimization_guide::DocumentIdentifierUserData;

mojom::ToolTargetPtr ToMojo(const PageTarget& target, RenderFrameHost& frame) {
  return std::visit(
      absl::Overload{
          [&frame](const gfx::Point& pt) -> mojom::ToolTargetPtr {
            content::RenderWidgetHostView* view = frame.GetView();
            if (!view) {
              return nullptr;
            }
            std::optional<gfx::PointF> transformed_pt =
                view->TryTransformRootPointToViewCoordSpace(gfx::PointF(pt));
            if (!transformed_pt.has_value()) {
              return nullptr;
            }
            return actor::mojom::ToolTarget::NewCoordinateDip(
                gfx::ToRoundedPoint(*transformed_pt));
          },
          [](const DomNode& node) -> mojom::ToolTargetPtr {
            return actor::mojom::ToolTarget::NewDomNodeId(node.node_id);
          },
      },
      target);
}

PageToolRequest::PageToolRequest(ActorSurfaceHandle actor_surface_handle,
                                 const PageTarget& target)
    : TabToolRequest(actor_surface_handle), target_(target) {}

PageToolRequest::~PageToolRequest() = default;

PageToolRequest::PageToolRequest(const PageToolRequest& other) = default;

ToolRequest::CreateToolResult PageToolRequest::CreateTool(
    TaskId task_id,
    ToolDelegate& tool_delegate) const {
  if (!GetActorSurfaceHandle().Get()) {
    return {/*tool=*/nullptr,
            MakeResult(mojom::ActionResultCode::kTabWentAway,
                       /*requires_page_stabilization=*/false,
                       "The target surface is no longer present.")};
  }

  return {std::make_unique<PageTool>(task_id, tool_delegate, *this),
          MakeOkResult()};
}

std::string PageToolRequest::GetTextContentSentToRenderer() const {
  return "";
}

const PageToolRequest* PageToolRequest::AsPageToolRequest() const {
  return this;
}

const PageTarget& PageToolRequest::GetTarget() const {
  return target_;
}

bool PageToolRequest::RequiresTargetInLastApc() const {
  return HasApcNodeTarget() &&
         base::FeatureList::IsEnabled(features::kGlicActorToctouValidation);
}

bool PageToolRequest::IsSubframeTargetingAllowed() const {
  return true;
}

bool PageToolRequest::HasApcNodeTarget() const {
  const DomNode* node = std::get_if<DomNode>(&target_);
  return node && node->node_id != kRootElementDomNodeId;
}

}  // namespace actor
