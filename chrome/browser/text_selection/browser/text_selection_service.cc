// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/browser/text_selection_service.h"

#include <optional>
#include <utility>

#include "base/check.h"

namespace text_selection {

TextSelectionService::TextSelectionService(
    std::unique_ptr<SelectionClassifier> classifier,
    std::vector<std::unique_ptr<SelectionActionProvider>> providers)
    : classifier_(std::move(classifier)), providers_(std::move(providers)) {
  CHECK(classifier_);
  for (const std::unique_ptr<SelectionActionProvider>& provider : providers_) {
    CHECK(provider);
  }
}

TextSelectionService::~TextSelectionService() = default;

base::flat_set<SelectionCategory> TextSelectionService::GetEligibleCategories(
    const tabs::TabInterface& source_tab) const {
  base::flat_set<SelectionCategory> eligible;
  for (const std::unique_ptr<SelectionActionProvider>& provider : providers_) {
    const base::flat_set<SelectionCategory> categories =
        provider->GetEligibleCategories(source_tab);
    eligible.insert(categories.begin(), categories.end());
  }
  return eligible;
}

std::vector<SelectionAction> TextSelectionService::BuildActions(
    const tabs::TabInterface& source_tab,
    const ClassifiedSelection& selection) {
  std::vector<SelectionAction> actions;
  for (const std::unique_ptr<SelectionActionProvider>& provider : providers_) {
    if (!provider->GetEligibleCategories(source_tab)
             .contains(selection.category())) {
      continue;
    }
    if (std::optional<SelectionAction> action =
            provider->BuildAction(source_tab, selection)) {
      actions.push_back(std::move(*action));
    }
  }
  return actions;
}

std::optional<SelectionAction> TextSelectionService::BuildPrimaryAction(
    const tabs::TabInterface& source_tab,
    const ClassifiedSelection& selection) {
  for (const std::unique_ptr<SelectionActionProvider>& provider : providers_) {
    if (!provider->GetEligibleCategories(source_tab)
             .contains(selection.category())) {
      continue;
    }
    if (std::optional<SelectionAction> action =
            provider->BuildAction(source_tab, selection)) {
      return action;
    }
  }
  return std::nullopt;
}

}  // namespace text_selection
