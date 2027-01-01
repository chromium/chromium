// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_OPEN_URL_TOOL_REQUEST_H_
#define CHROME_BROWSER_ACTOR_TOOLS_OPEN_URL_TOOL_REQUEST_H_

#include <memory>
#include <optional>
#include <string_view>

#include "chrome/browser/actor/tools/tool_request.h"
#include "components/actor/core/actor_surface_handle.h"
#include "url/gurl.h"

namespace actor {

class ToolRequestVisitorFunctor;

// Opens `url` relative to the given actor surface:
//   - `kExistingTab`: navigates `actor_surface_handle` itself to `url`.
//   - `kNewForegroundTab` / `kNewBackgroundTab`: creates a new tab (in the
//     surface's window, or in the profile's most recently active normal browser
//     window when `actor_surface_handle` is null) and navigates it to `url`.
class OpenUrlToolRequest : public ToolRequest {
 public:
  enum class TargetTab {
    kExistingTab,
    kNewForegroundTab,
    kNewBackgroundTab,
  };

  static constexpr char kName[] = "OpenUrl";
  // Canonical model-facing name exposed in LLM prompt schemas and indexed by
  // `ToolRegistry` for lookup and routing via `GetToolDefinition()`.
  static constexpr std::string_view kModelFacingName = "open_url";
  // JSON argument key for the destination URL parameter.
  static constexpr std::string_view kUrlParam = "url";
  // JSON argument key for whether to open the URL in a new tab.
  static constexpr std::string_view kNewTabParam = "new_tab";

  OpenUrlToolRequest(ActorSurfaceHandle actor_surface_handle,
                     GURL url,
                     TargetTab target_tab);
  ~OpenUrlToolRequest() override;
  OpenUrlToolRequest(const OpenUrlToolRequest&);
  OpenUrlToolRequest& operator=(const OpenUrlToolRequest&);

  // Returns the `ToolId::kOpenUrl` tool schema definition.
  static std::optional<ToolDefinition> GetToolDefinition();

  // Creates an `ExecutionEngineDispatcher` for opening `url` with `target_tab`
  // under the specified `tool_name` journal/result attribution.
  static std::unique_ptr<ExecutionEngineDispatcher> CreateDispatcher(
      ActorSurfaceHandle actor_surface_handle,
      GURL url,
      TargetTab target_tab,
      bool skip_observation_delay,
      std::string_view tool_name = kName);

  const GURL& url() const { return url_; }
  TargetTab target_tab() const { return target_tab_; }
  bool open_in_new_tab() const {
    return target_tab_ != TargetTab::kExistingTab;
  }

  // ToolRequest:
  bool RequiresUrlCheckInCurrentTab() const override;
  bool ActsOnWebContents() const override;
  CreateToolResult CreateTool(TaskId task_id,
                              ToolDelegate& tool_delegate) const override;
  std::unique_ptr<ExecutionEngineDispatcher> CreateDispatcher() const override;
  void Apply(ToolRequestVisitorFunctor& f) const override;
  std::string_view Name() const override;
  ActorSurfaceHandle GetActorSurfaceHandle() const override;
  GURL GetURLForJournal() const override;

 private:
  ActorSurfaceHandle actor_surface_handle_;
  GURL url_;
  TargetTab target_tab_;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_OPEN_URL_TOOL_REQUEST_H_
