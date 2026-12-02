// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/lens/google_search_suggestion_tool.h"

#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/selection/mojom/action.mojom.h"
#include "chrome/browser/selection/suggestion.h"
#include "chrome/browser/selection/suggestion_service.h"
#include "components/optimization_guide/proto/features/smart_selection_suggestions.pb.h"
#include "components/tabs/public/tab_interface.h"

namespace lens {
namespace {

class GoogleSearchSuggestion : public ::selection::Suggestion {
 public:
  GoogleSearchSuggestion(
      std::u16string label,
      std::string prompt,
      GoogleSearchSuggestionTool::InvokeCallback invoke_callback)
      : label_(std::move(label)),
        prompt_(std::move(prompt)),
        invoke_callback_(std::move(invoke_callback)) {
    CHECK(invoke_callback_);
  }
  ~GoogleSearchSuggestion() override = default;

  // ::selection::Suggestion:
  const std::u16string& GetLabel() const override { return label_; }

  ToolId GetToolId() const override {
    return optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_SEARCH;
  }

  void OnSuggestionPresented() override {}

  void OnSuggestionExecuted() override {
    // Copy before invoking, as invoking the endpoint may synchronously close
    // the overlay and destroy `this`.
    const GoogleSearchSuggestionTool::InvokeCallback invoke_callback =
        invoke_callback_;
    std::string prompt = prompt_;
    invoke_callback.Run(std::move(prompt),
                        ::selection::mojom::PromptEndpointId::kGoogleSearch);
  }

  ::selection::mojom::ActionPtr GetAction() const override {
    return ::selection::mojom::Action::NewHandoff(
        ::selection::mojom::Handoff::New());
  }

 private:
  const std::u16string label_;
  const std::string prompt_;
  const GoogleSearchSuggestionTool::InvokeCallback invoke_callback_;
};

}  // namespace

GoogleSearchSuggestionTool::GoogleSearchSuggestionTool(
    tabs::TabInterface& tab,
    InvokeCallback invoke_callback)
    : tab_(tab), invoke_callback_(std::move(invoke_callback)) {
  CHECK(invoke_callback_);
  if (::selection::SuggestionService* const suggestion_service =
          ::selection::SuggestionService::From(&tab_.get())) {
    suggestion_service->RegisterTool(this);
  }
}

GoogleSearchSuggestionTool::~GoogleSearchSuggestionTool() {
  if (::selection::SuggestionService* const suggestion_service =
          ::selection::SuggestionService::From(&tab_.get())) {
    suggestion_service->UnregisterTool(this);
  }
}

GoogleSearchSuggestionTool::ToolId GoogleSearchSuggestionTool::GetToolId()
    const {
  return optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_SEARCH;
}

bool GoogleSearchSuggestionTool::IsAllowedForEndpoint(
    ::selection::mojom::PromptEndpointId endpoint_id) const {
  return endpoint_id == ::selection::mojom::PromptEndpointId::kGoogleSearch;
}

std::unique_ptr<::selection::Suggestion>
GoogleSearchSuggestionTool::CreateSuggestion(
    const ::selection::PageContextWithSelection& context,
    const optimization_guide::proto::SmartSelectionSuggestion&
        server_suggestion) {
  if (server_suggestion.label().empty()) {
    return nullptr;
  }
  return std::make_unique<GoogleSearchSuggestion>(
      base::UTF8ToUTF16(server_suggestion.label()), server_suggestion.label(),
      invoke_callback_);
}

}  // namespace lens
