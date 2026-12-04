// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_PAGE_TOOL_REQUEST_H_
#define CHROME_BROWSER_ACTOR_TOOLS_PAGE_TOOL_REQUEST_H_

#include <memory>
#include <optional>
#include <string>
#include <variant>

#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/common/actor.mojom-forward.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/shared_types.h"
#include "components/actor/core/task_id.h"
#include "ui/gfx/geometry/point.h"

namespace content {
class RenderFrameHost;
}  // namespace content

namespace actor {

// Converts `target` into a Mojo `ToolTarget` in `frame`'s view coordinate
// space. Returns `nullptr` if coordinate transformation into `frame`'s view
// coordinate space fails.
mojom::ToolTargetPtr ToMojo(const PageTarget& target,
                            content::RenderFrameHost& frame);
// Tool requests targeting a specific, existing document should inherit from
// this subclass. Being page-scoped implies also being tab-scoped since a page
// exists inside a tab.
//
// Note: A page tool is scoped to a specific (local root) document, however,
// until tool invocation time it isn't valid to dereference the RenderFrameHost
// from the request. This is because the final frame that will be used isn't
// known until the request goes through TimeOfUseValidation and the tool is
// ready to invoke.
class PageToolRequest : public TabToolRequest {
 public:
  PageToolRequest(ActorSurfaceHandle actor_surface_handle,
                  const PageTarget& target);
  ~PageToolRequest() override;
  PageToolRequest(const PageToolRequest& other);

  // Converts this request into the ToolAction mojo message which can be
  // executed in the renderer. Returns nullptr if the request parameters cannot
  // be converted for `frame` (e.g. when coordinate transformation into
  // `frame`'s view space fails).
  virtual mojom::ToolActionPtr ToMojoToolAction(
      content::RenderFrameHost& frame) const = 0;

  virtual std::unique_ptr<PageToolRequest> Clone() const = 0;

  // Returns the text content that will be sent to the renderer, if any.
  // Used for enterprise policy content scanning.
  virtual std::string GetTextContentSentToRenderer() const;

  // ToolRequest
  CreateToolResult CreateTool(TaskId task_id,
                              ToolDelegate& tool_delegate) const override;
  const PageToolRequest* AsPageToolRequest() const override;

  // Returns what in the page the tool should act upon.
  const PageTarget& GetTarget() const;

  // Returns whether a non-root DOM target must appear in the last APC.
  virtual bool RequiresTargetInLastApc() const;

  // Returns whether the action may target a node outside the main frame.
  virtual bool IsSubframeTargetingAllowed() const;

  // Called just before the tool action is sent to the renderer.
  // TODO(https://crbug.com/470325962): Implement this in all child classes and
  // make this pure virtual.
  virtual void WillSendToRenderer(
      content::RenderWidgetHost* render_widget_host) {}

 private:
  // Returns whether the target is a non-root DOM node rather than a coordinate
  // or the viewport.
  bool HasApcNodeTarget() const;

  PageTarget target_;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_PAGE_TOOL_REQUEST_H_
