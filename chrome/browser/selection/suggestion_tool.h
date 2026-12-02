// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SELECTION_SUGGESTION_TOOL_H_
#define CHROME_BROWSER_SELECTION_SUGGESTION_TOOL_H_

#include <memory>
#include <string>
#include <vector>

#include "chrome/browser/selection/mojom/action.mojom-shared.h"
#include "chrome/browser/selection/suggestion.h"

namespace optimization_guide::proto {
class SmartSelectionSuggestion;
enum SmartSelectionToolId : int;
}  // namespace optimization_guide::proto

namespace selection {

struct PageContextWithSelection;

// Interface for Chrome features to register as suggestion tools.
class SuggestionTool {
 public:
  using ToolId = optimization_guide::proto::SmartSelectionToolId;

  virtual ~SuggestionTool() = default;

  virtual ToolId GetToolId() const = 0;

  // Returns the capabilities that this tool supports (e.g., tools that Glic
  // can invoke).
  virtual std::vector<std::string> GetCapabilities() const;

  // Returns whether this tool may be advertised and executed when
  // `endpoint_id` is the active prompt endpoint.
  virtual bool IsAllowedForEndpoint(
      mojom::PromptEndpointId endpoint_id) const = 0;

  // Turns the `server_suggestion` into a `Suggestion`. That is, it acts as a
  // factory function for suggestions that used this tool.
  virtual std::unique_ptr<Suggestion> CreateSuggestion(
      const PageContextWithSelection& context,
      const optimization_guide::proto::SmartSelectionSuggestion&
          server_suggestion) = 0;
};

}  // namespace selection

#endif  // CHROME_BROWSER_SELECTION_SUGGESTION_TOOL_H_
