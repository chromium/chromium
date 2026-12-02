// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_LENS_GOOGLE_SEARCH_SUGGESTION_TOOL_H_
#define CHROME_BROWSER_LENS_GOOGLE_SEARCH_SUGGESTION_TOOL_H_

#include <memory>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/selection/mojom/action.mojom-shared.h"
#include "chrome/browser/selection/suggestion_tool.h"

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace lens {

// Suggestion tool for `SMART_SELECTION_TOOL_GOOGLE_SEARCH` that invokes the
// Google Search prompt endpoint.
class GoogleSearchSuggestionTool : public ::selection::SuggestionTool {
 public:
  using InvokeCallback =
      base::RepeatingCallback<void(std::string prompt,
                                   ::selection::mojom::PromptEndpointId)>;

  // Registers `this` with `tab`'s `SuggestionService`, if present. `tab` must
  // outlive `this`, and `invoke_callback` must be non-null.
  GoogleSearchSuggestionTool(tabs::TabInterface& tab,
                             InvokeCallback invoke_callback);
  GoogleSearchSuggestionTool(const GoogleSearchSuggestionTool&) = delete;
  GoogleSearchSuggestionTool& operator=(const GoogleSearchSuggestionTool&) =
      delete;
  ~GoogleSearchSuggestionTool() override;

  // ::selection::SuggestionTool:
  ToolId GetToolId() const override;
  bool IsAllowedForEndpoint(
      ::selection::mojom::PromptEndpointId endpoint_id) const override;
  std::unique_ptr<::selection::Suggestion> CreateSuggestion(
      const ::selection::PageContextWithSelection& context,
      const optimization_guide::proto::SmartSelectionSuggestion&
          server_suggestion) override;

 private:
  const raw_ref<tabs::TabInterface> tab_;
  const InvokeCallback invoke_callback_;
};

}  // namespace lens

#endif  // CHROME_BROWSER_LENS_GOOGLE_SEARCH_SUGGESTION_TOOL_H_
