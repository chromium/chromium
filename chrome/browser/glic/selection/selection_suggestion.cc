// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/selection/selection_suggestion.h"

#include <utility>

#include "base/feature_list.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/selection/selection_overlay_controller.h"
#include "chrome/browser/selection/mojom/action.mojom.h"
#include "components/optimization_guide/proto/features/smart_selection_suggestions.pb.h"
#include "components/tabs/public/tab_interface.h"

namespace glic {

SelectionSuggestion::SelectionSuggestion(tabs::TabInterface& tab,
                                         std::u16string label,
                                         std::string prompt)
    : tab_(tab), label_(std::move(label)), prompt_(std::move(prompt)) {}

SelectionSuggestion::~SelectionSuggestion() = default;

SelectionSuggestion::ToolId SelectionSuggestion::GetToolId() const {
  return optimization_guide::proto::SMART_SELECTION_TOOL_GEMINI_IN_CHROME;
}

const std::u16string& SelectionSuggestion::GetLabel() const {
  return label_;
}

void SelectionSuggestion::OnSuggestionPresented() {
  if (!base::FeatureList::IsEnabled(features::kGlicSelectionOverlayPromptBox) &&
      prompt_.empty()) {
    base::RecordAction(base::UserMetricsAction(
        "SmartSelection.QuickAnswers.AskGeminiChipShown"));
  }
}

void SelectionSuggestion::OnSuggestionExecuted() {
  if (!base::FeatureList::IsEnabled(features::kGlicSelectionOverlayPromptBox) &&
      prompt_.empty()) {
    base::RecordAction(base::UserMetricsAction(
        "SmartSelection.QuickAnswers.AskGeminiChipClicked"));
  }
  if (auto* controller =
          SelectionOverlayController::FromTabWebContents(tab_->GetContents())) {
    // Invoking the endpoint may synchronously close the overlay and destroy
    // `this`.
    controller->InvokeFromSuggestion(
        prompt_, ::selection::mojom::PromptEndpointId::kGemini);
  }
}

::selection::mojom::ActionPtr SelectionSuggestion::GetAction() const {
  return ::selection::mojom::Action::NewHandoff(
      ::selection::mojom::Handoff::New());
}

}  // namespace glic
