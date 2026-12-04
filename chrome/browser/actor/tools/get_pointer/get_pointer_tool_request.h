// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_GET_POINTER_GET_POINTER_TOOL_REQUEST_H_
#define CHROME_BROWSER_ACTOR_TOOLS_GET_POINTER_GET_POINTER_TOOL_REQUEST_H_

#include <optional>
#include <string_view>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_snapshot.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "components/actor/core/actor_surface_handle.h"
#include "ui/gfx/geometry/point_f.h"

namespace content {
class Page;
}  // namespace content

namespace actor {

class ToolRequestVisitorFunctor;

// A place the user pointed at.
struct PointerLocation {
  // Where it is, in the DIP space of the viewport.
  gfx::PointF point;
  // Whether the user pressed there.
  bool is_press = false;
  // Whether the pointer rested there. If not, it was only passing.
  bool is_dwell = false;
};

// What the tool reports.
struct GetPointerResultOptions {
  // Whether the user's selection is reported if they are not pointing.
  bool use_selection = false;
};

// Asks what the user pointed at in a tab. See `BuildGetPointerResult()` for
// the answer.
class GetPointerToolRequest : public TabToolRequest {
 public:
  static constexpr char kName[] = "GetPointer";
  static constexpr char kModelFacingName[] = "get_pointer";

  // `locations` are the places the user pointed at, most recent first, in the
  // DIP space of the tab's viewport. They come from the caller, which tracks
  // the pointer, and not from the model: the tool takes no arguments. The
  // tool fails if capturing the page takes longer than `capture_timeout`.
  // If `snapshots` is non-empty, the tool answers directly from those
  // pre-captured word snapshots instead of capturing the page.
  GetPointerToolRequest(ActorSurfaceHandle actor_surface_handle,
                        std::vector<PointerLocation> locations,
                        GetPointerResultOptions options,
                        base::TimeDelta capture_timeout,
                        std::vector<PointerSnapshot> snapshots = {});
  GetPointerToolRequest(const GetPointerToolRequest&);
  GetPointerToolRequest& operator=(const GetPointerToolRequest&);
  ~GetPointerToolRequest() override;

  // Returns the `ToolId::kGetPointer` tool schema definition. Its description
  // tells the model what a result holds, going by the params of
  // `kActorGetPointerTool`. Callers take a request's options from the same
  // params.
  static std::optional<ToolDefinition> GetToolDefinition();

  // ToolRequest:
  CreateToolResult CreateTool(TaskId task_id,
                              ToolDelegate& tool_delegate) const override;
  void Apply(ToolRequestVisitorFunctor& f) const override;
  std::string_view Name() const override;

 private:
  // The page that the tab showed when the request was made, which is the one
  // that the user pointed at.
  base::WeakPtr<content::Page> target_page_;
  std::vector<PointerLocation> locations_;
  GetPointerResultOptions options_;
  base::TimeDelta capture_timeout_;
  std::vector<PointerSnapshot> snapshots_;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_GET_POINTER_GET_POINTER_TOOL_REQUEST_H_
