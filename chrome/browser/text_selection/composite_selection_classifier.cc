// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/composite_selection_classifier.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/barrier_callback.h"
#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/sequence_checker.h"
#include "base/stl_util.h"
#include "chrome/browser/text_selection/features.h"
#include "chrome/browser/text_selection/foreign_timezone_detector.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "chrome/browser/text_selection/selection_span_selector.h"
#include "ui/gfx/range/range.h"

namespace text_selection {

// static
std::unique_ptr<CompositeSelectionClassifier>
CompositeSelectionClassifier::CreateDefault() {
  std::vector<std::unique_ptr<SelectionDetector>> detectors;
  detectors.push_back(std::make_unique<ForeignTimezoneDetector>());
  return std::make_unique<CompositeSelectionClassifier>(std::move(detectors));
}

CompositeSelectionClassifier::CompositeSelectionClassifier(
    std::vector<std::unique_ptr<SelectionDetector>> detectors)
    : detectors_(std::move(detectors)) {
  for (const std::unique_ptr<SelectionDetector>& detector : detectors_) {
    CHECK(detector);
  }
}

CompositeSelectionClassifier::~CompositeSelectionClassifier() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void CompositeSelectionClassifier::ClassifySelection(
    std::u16string_view surrounding_text,
    gfx::Range selection_range,
    const base::flat_set<SelectionCategory>& eligible_categories,
    std::string_view default_region_code,
    ClassifyCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);

  if (!IsValidNonEmptyRange(selection_range, surrounding_text.size()) ||
      eligible_categories.empty()) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  struct PendingDetector {
    size_t index;
    base::flat_set<SelectionCategory> categories;
  };
  std::vector<PendingDetector> pending;
  pending.reserve(detectors_.size());
  // Only invoke detectors that support at least one currently eligible
  // category, passing each detector the narrowed subset it should scan for.
  for (size_t i = 0; i < detectors_.size(); ++i) {
    base::flat_set<SelectionCategory> matched =
        base::STLSetIntersection<base::flat_set<SelectionCategory>>(
            detectors_[i]->GetSupportedCategories(), eligible_categories);
    if (!matched.empty()) {
      pending.push_back({i, std::move(matched)});
    }
  }

  if (pending.empty()) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  // Own copies of the input string views on the stack across the fan-out loop
  // so a re-entrant `Detect()` call that resolves a prior request and mutates
  // caller-owned buffers cannot invalidate the views passed to later detectors.
  const std::u16string owned_surrounding_text(surrounding_text);
  const std::string owned_region_code(default_region_code);

  // Reserve one extra slot on the barrier (`pending.size() + 1`) and release it
  // after the fan-out loop finishes so `callback` cannot destroy `this` (and
  // its owned detectors) while a synchronous `Detect()` frame is still active.
  base::WeakPtr<CompositeSelectionClassifier> weak_this =
      weak_factory_.GetWeakPtr();
  auto barrier = base::BarrierCallback<std::vector<DetectedSpan>>(
      pending.size() + 1,
      base::BindOnce(&CompositeSelectionClassifier::OnAllDetectorsComplete,
                     weak_this, owned_surrounding_text, selection_range,
                     eligible_categories, std::move(callback)));

  for (const PendingDetector& entry : pending) {
    // Wrap each per-detector callback with a `ScopedClosureRunner` fallback so
    // dropping it without invoking it still advances `barrier` with an empty
    // result instead of stalling the request indefinitely.
    detectors_[entry.index]->Detect(
        owned_surrounding_text, entry.categories, owned_region_code,
        base::BindOnce(
            [](SelectionDetector::DetectCallback callback,
               base::ScopedClosureRunner fallback,
               std::vector<DetectedSpan> spans) {
              fallback.ReplaceClosure(base::NullCallback());
              std::move(callback).Run(std::move(spans));
            },
            barrier,
            base::ScopedClosureRunner(
                base::BindOnce(barrier, std::vector<DetectedSpan>{}))));
    if (!weak_this) {
      return;
    }
  }
  barrier.Run({});
}

// Flattens spans returned by all pending detectors, drops any span whose
// category is not in `eligible_categories`, and picks the single winning
// candidate for `selection_range`.
void CompositeSelectionClassifier::OnAllDetectorsComplete(
    std::u16string surrounding_text,
    gfx::Range selection_range,
    base::flat_set<SelectionCategory> eligible_categories,
    ClassifyCallback callback,
    std::vector<std::vector<DetectedSpan>> detector_results) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  size_t total_spans = 0;
  for (const std::vector<DetectedSpan>& spans : detector_results) {
    total_spans += spans.size();
  }

  std::vector<DetectedSpan> candidates;
  candidates.reserve(total_spans);
  for (std::vector<DetectedSpan>& spans : detector_results) {
    for (DetectedSpan& span : spans) {
      if (eligible_categories.contains(span.category())) {
        candidates.push_back(std::move(span));
      }
    }
  }

  const size_t max_extra_selection_chars =
      base::saturated_cast<size_t>(features::kMaxExtraSelectionChars.Get());
  std::move(callback).Run(SelectBestSpan(surrounding_text, selection_range,
                                         candidates,
                                         max_extra_selection_chars));
}

}  // namespace text_selection
