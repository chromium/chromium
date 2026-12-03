// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_UNDO_CLOSE_TAB_TOOL_REQUEST_H_
#define CHROME_BROWSER_ACTOR_TOOLS_UNDO_CLOSE_TAB_TOOL_REQUEST_H_

#include <optional>
#include <string_view>

#include "chrome/browser/actor/tools/tool_request.h"

namespace actor {

class ToolRequestVisitorFunctor;

// Request to reopen the most recently closed tab.
class UndoCloseTabToolRequest : public ToolRequest {
 public:
  static constexpr char kName[] = "UndoCloseTab";
  static constexpr std::string_view kModelFacingName = "undo_close_tab";

  UndoCloseTabToolRequest();
  ~UndoCloseTabToolRequest() override;

  // Returns the `ToolId::kUndoCloseTab` tool schema definition.
  static std::optional<ToolDefinition> GetToolDefinition();

  // ToolRequest:
  CreateToolResult CreateTool(TaskId task_id,
                              ToolDelegate& tool_delegate) const override;
  void Apply(ToolRequestVisitorFunctor& f) const override;
  std::string_view Name() const override;
  bool ActsOnWebContents() const override;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_UNDO_CLOSE_TAB_TOOL_REQUEST_H_
