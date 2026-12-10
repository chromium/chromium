// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_COMPOSITE_SELECTION_CLASSIFIER_H_
#define CHROME_BROWSER_TEXT_SELECTION_COMPOSITE_SELECTION_CLASSIFIER_H_

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "ui/gfx/range/range.h"

namespace text_selection {

// Coordinates multiple pluggable `SelectionDetector` instances, fanning out
// only to detectors supporting at least one eligible category and combining
// their sync and async span results via `SelectBestSpan`.
//
// Safe for overlapping concurrent `ClassifySelection` calls on the same
// sequence; pending callbacks are dropped if the classifier is destroyed.
class CompositeSelectionClassifier : public SelectionClassifier {
 public:
  // Creates a classifier pre-populated with all default on-device detectors.
  static std::unique_ptr<CompositeSelectionClassifier> CreateDefault();

  explicit CompositeSelectionClassifier(
      std::vector<std::unique_ptr<SelectionDetector>> detectors);
  CompositeSelectionClassifier(const CompositeSelectionClassifier&) = delete;
  CompositeSelectionClassifier& operator=(const CompositeSelectionClassifier&) =
      delete;
  ~CompositeSelectionClassifier() override;

  // SelectionClassifier:
  void ClassifySelection(
      std::u16string_view surrounding_text,
      gfx::Range selection_range,
      const base::flat_set<SelectionCategory>& eligible_categories,
      std::string_view default_region_code,
      ClassifyCallback callback) override;

 private:
  void OnAllDetectorsComplete(
      std::u16string surrounding_text,
      gfx::Range selection_range,
      base::flat_set<SelectionCategory> eligible_categories,
      ClassifyCallback callback,
      std::vector<std::vector<DetectedSpan>> detector_results);

  std::vector<std::unique_ptr<SelectionDetector>> detectors_;
  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<CompositeSelectionClassifier> weak_factory_{this};
};

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_COMPOSITE_SELECTION_CLASSIFIER_H_
