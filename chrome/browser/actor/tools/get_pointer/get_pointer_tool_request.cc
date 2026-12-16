// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool_request.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/time/time.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_tool.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_snapshot.h"
#include "chrome/browser/actor/tools/registry/tool_definition.h"
#include "chrome/browser/actor/tools/registry/tool_definition_builder.h"
#include "chrome/browser/actor/tools/tool_request_visitor_functor.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "content/public/browser/page.h"
#include "content/public/browser/web_contents.h"

namespace actor {

GetPointerToolRequest::GetPointerToolRequest(
    ActorSurfaceHandle actor_surface_handle,
    std::vector<PointerLocation> locations,
    base::TimeDelta capture_timeout,
    PointerSnapshotSource snapshot_source)
    : TabToolRequest(actor_surface_handle),
      locations_(std::move(locations)),
      capture_timeout_(capture_timeout),
      snapshot_source_(std::move(snapshot_source)) {
  if (ActorSurface* actor_surface = actor_surface_handle.Get();
      actor_surface && actor_surface->GetWebContents()) {
    target_page_ =
        actor_surface->GetWebContents()->GetPrimaryPage().GetWeakPtr();
  }
}

GetPointerToolRequest::GetPointerToolRequest(const GetPointerToolRequest&) =
    default;
GetPointerToolRequest& GetPointerToolRequest::operator=(
    const GetPointerToolRequest&) = default;
GetPointerToolRequest::~GetPointerToolRequest() = default;

// static
std::optional<ToolDefinition> GetPointerToolRequest::GetToolDefinition() {
  std::string description =
      "Returns a cropped image of the active webpage around where the user's "
      "pointer has been during their current request, with a crosshair "
      "marking the pointed-at spot, plus the page element under it. Always "
      "call this tool first (silently, before speaking, asking for "
      "clarification, guessing an element from page text, or calling "
      "get_screenshot) whenever the user uses deictic words like \"this\", "
      "\"that\", \"here\", \"there\", \"these\", or \"those\" (even on "
      "forms, buttons, dropdowns, popups, paragraphs, or images that seem "
      "guessable from page content). Call it again on every new turn with "
      "deictic words rather than reusing an earlier node_id. If it returns "
      "no_active_pointer, the user is not pointing at anything; answer from "
      "the page content or ask. If the user is not pointing but has selected "
      "text or an image on the page, it returns the selection instead, in an "
      "image without a crosshair.";
  if (kActorGetPointerToolSpeechCapture.Get()) {
    description +=
        " Each point may include the spoken word that triggered its capture, "
        "or report \"kind\": \"area\" with \"area_bounds\" highlighted by a "
        "box when the user circled or scrubbed over a region; when multiple "
        "spots are captured in one request, the image stacks them vertically "
        "with numbered word headers matching each point's index.";
  }
  // The tool takes no arguments: where the user pointed comes from the caller.
  return ToolDefinitionBuilder(ToolId::kGetPointer, kModelFacingName,
                               description)
      .Build();
}

ToolRequest::CreateToolResult GetPointerToolRequest::CreateTool(
    TaskId task_id,
    ToolDelegate& tool_delegate) const {
  ActorSurface* actor_surface = GetActorSurfaceHandle().Get();
  if (!actor_surface) {
    return {/*tool=*/nullptr,
            MakeResult(mojom::ActionResultCode::kTabWentAway)};
  }
  return {std::make_unique<GetPointerTool>(
              task_id, tool_delegate, *actor_surface, target_page_, locations_,
              capture_timeout_, snapshot_source_),
          MakeOkResult()};
}

void GetPointerToolRequest::Apply(ToolRequestVisitorFunctor& f) const {
  f.Apply(*this);
}

std::string_view GetPointerToolRequest::Name() const {
  return kName;
}

}  // namespace actor
