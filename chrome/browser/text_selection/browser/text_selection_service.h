// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_BROWSER_TEXT_SELECTION_SERVICE_H_
#define CHROME_BROWSER_TEXT_SELECTION_BROWSER_TEXT_SELECTION_SERVICE_H_

#include <memory>
#include <optional>
#include <vector>

#include "base/containers/flat_set.h"
#include "chrome/browser/text_selection/browser/selection_action_provider.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "components/keyed_service/core/keyed_service.h"

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace text_selection {

// Profile-scoped service that owns the on-device `SelectionClassifier` and the
// ordered set of registered `SelectionActionProvider` instances.
class TextSelectionService : public KeyedService {
 public:
  TextSelectionService(
      std::unique_ptr<SelectionClassifier> classifier,
      std::vector<std::unique_ptr<SelectionActionProvider>> providers);
  TextSelectionService(const TextSelectionService&) = delete;
  TextSelectionService& operator=(const TextSelectionService&) = delete;
  ~TextSelectionService() override;

  SelectionClassifier& classifier() { return *classifier_; }

  // Returns the union of categories supported by providers that are enabled on
  // `source_tab`. Callers pass this set into `SelectionClassifier` to skip
  // running ineligible detectors.
  base::flat_set<SelectionCategory> GetEligibleCategories(
      const tabs::TabInterface& source_tab) const;

  // Builds ordered actions from all enabled providers matching
  // `selection.category()`.
  std::vector<SelectionAction> BuildActions(
      const tabs::TabInterface& source_tab,
      const ClassifiedSelection& selection);

  // Builds the highest-priority enabled action matching `selection.category()`,
  // or returns `std::nullopt` if none apply.
  std::optional<SelectionAction> BuildPrimaryAction(
      const tabs::TabInterface& source_tab,
      const ClassifiedSelection& selection);

 private:
  std::unique_ptr<SelectionClassifier> classifier_;
  std::vector<std::unique_ptr<SelectionActionProvider>> providers_;
};

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_BROWSER_TEXT_SELECTION_SERVICE_H_
