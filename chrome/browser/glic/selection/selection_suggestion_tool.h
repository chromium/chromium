// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_SELECTION_SELECTION_SUGGESTION_TOOL_H_
#define CHROME_BROWSER_GLIC_SELECTION_SELECTION_SUGGESTION_TOOL_H_

#include <memory>
#include <string>
#include <vector>

#include "base/memory/raw_ref.h"
#include "chrome/browser/selection/suggestion_tool.h"

namespace tabs {
class TabInterface;
}

namespace glic {

class SelectionSuggestionTool : public ::selection::SuggestionTool {
 public:
  explicit SelectionSuggestionTool(tabs::TabInterface& tab);
  ~SelectionSuggestionTool() override;

  // ::selection::SuggestionTool:
  ToolId GetToolId() const override;
  std::vector<std::string> GetCapabilities() const override;
  bool IsAllowedForEndpoint(
      ::selection::mojom::PromptEndpointId endpoint_id) const override;
  std::unique_ptr<::selection::Suggestion> CreateSuggestion(
      const ::selection::PageContextWithSelection& context,
      const optimization_guide::proto::SmartSelectionSuggestion&
          server_suggestion) override;

 private:
  const raw_ref<tabs::TabInterface> tab_;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_SELECTION_SELECTION_SUGGESTION_TOOL_H_
