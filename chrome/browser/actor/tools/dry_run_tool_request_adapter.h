// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_DRY_RUN_TOOL_REQUEST_ADAPTER_H_
#define CHROME_BROWSER_ACTOR_TOOLS_DRY_RUN_TOOL_REQUEST_ADAPTER_H_

#include <memory>
#include <string>
#include <string_view>

#include "chrome/browser/actor/tools/tool_request.h"

class GURL;

namespace actor {

class ActorSurfaceHandle;
class ToolDelegate;
class ToolRequestVisitorFunctor;

// Adapts another ToolRequest to perform only its pre-flight checks (tool
// creation, target validation, Validate, and TimeOfUseValidation) which can be
// used in a composite tool to check if a future ToolRequest will be blocked.
// The dry run should have no side effects: Invoke is a no-op, UI events are not
// dispatched, observation policies are not voted on, and histograms are not
// recorded.
class DryRunToolRequestAdapter : public ToolRequest {
 public:
  // Pass in the `request` to dry-run. `name` can be used to provide a more
  // user friendly name in journal logging (for example, using the name of the
  // composite tool itself).
  DryRunToolRequestAdapter(std::unique_ptr<ToolRequest> request,
                           std::string name);
  DryRunToolRequestAdapter(const DryRunToolRequestAdapter&) = delete;
  DryRunToolRequestAdapter& operator=(const DryRunToolRequestAdapter&) = delete;
  ~DryRunToolRequestAdapter() override;

  // ToolRequest:
  GURL GetURLForJournal() const override;
  ActorSurfaceHandle GetActorSurfaceHandle() const override;
  bool ActsOnWebContents() const override;
  bool RequiresUrlCheckInCurrentTab() const override;
  ActorSurfaceHandle GetActorSurfaceForValidation() const override;
  std::string_view Name() const override;
  bool SkipsSideEffects() const override;
  void Apply(ToolRequestVisitorFunctor& f) const override;
  CreateToolResult CreateTool(TaskId task_id,
                              ToolDelegate& tool_delegate) const override;

 private:
  std::unique_ptr<ToolRequest> request_;
  std::string name_;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_DRY_RUN_TOOL_REQUEST_ADAPTER_H_
