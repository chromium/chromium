// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_SELECTION_CLASSIFIER_H_
#define CHROME_BROWSER_TEXT_SELECTION_SELECTION_CLASSIFIER_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/callback_forward.h"
#include "ui/gfx/range/range.h"

namespace text_selection {

// Categories of structured entities supported by the selection action platform.
// Enum order defines tie-breaking priority when two candidates have identical
// overlap with the user's selection (earlier values win).
enum class SelectionCategory {
  kForeignTimezone,
  kMeasurementUnit,
  kStreetAddress,
};

struct ClassifiedSelection {
  ClassifiedSelection(SelectionCategory category,
                      std::u16string matched_text,
                      std::string normalized_value);
  ClassifiedSelection(const ClassifiedSelection&);
  ClassifiedSelection& operator=(const ClassifiedSelection&);
  ClassifiedSelection(ClassifiedSelection&&) noexcept;
  ClassifiedSelection& operator=(ClassifiedSelection&&) noexcept;
  ~ClassifiedSelection();

  bool operator==(const ClassifiedSelection&) const = default;

  SelectionCategory category;
  // Extracted entity text matched on the webpage (e.g., u"3:00 PM CET" or
  // u"180°C").
  std::u16string matched_text;
  // Canonical machine-usable payload (e.g., UTC ISO-8601 "20261118T140000Z"
  // or converted measurement string).
  std::string normalized_value;
};

// Candidate returned by an individual detector before selection-span filtering.
// `utf16_range` indexes directly into the `surrounding_text` passed to
// `SelectionDetector::Detect()`; `SelectBestSpan()` derives
// `ClassifiedSelection::matched_text` from `surrounding_text` for the winning
// span so `utf16_range` remains the single source of truth.
struct DetectedSpan {
  DetectedSpan(gfx::Range utf16_range,
               SelectionCategory category,
               std::string normalized_value);
  DetectedSpan(const DetectedSpan&);
  DetectedSpan& operator=(const DetectedSpan&);
  DetectedSpan(DetectedSpan&&) noexcept;
  DetectedSpan& operator=(DetectedSpan&&) noexcept;
  ~DetectedSpan();

  bool operator==(const DetectedSpan&) const = default;

  gfx::Range utf16_range;
  SelectionCategory category;
  std::string normalized_value;
};

// Pluggable on-device entity detector coordinated by
// CompositeSelectionClassifier.
class SelectionDetector {
 public:
  using DetectCallback = base::OnceCallback<void(std::vector<DetectedSpan>)>;

  virtual ~SelectionDetector() = default;

  // Returns the entity categories this detector can emit.
  virtual base::flat_set<SelectionCategory> GetSupportedCategories() const = 0;

  // Scans `surrounding_text` for entities belonging to `eligible_categories`
  // and invokes `callback` exactly once on the calling sequence (either
  // synchronously or asynchronously). Async implementations must copy any
  // string views they retain past the synchronous call.
  virtual void Detect(
      std::u16string_view surrounding_text,
      const base::flat_set<SelectionCategory>& eligible_categories,
      std::string_view default_region_code,
      DetectCallback callback) = 0;
};

class SelectionClassifier {
 public:
  using ClassifyCallback =
      base::OnceCallback<void(std::optional<ClassifiedSelection>)>;

  virtual ~SelectionClassifier() = default;

  // Classifies a user highlight on device using surrounding page context and
  // invokes `callback` on the caller's sequence (either synchronously or
  // asynchronously). Input `string_view`s need only remain valid for the
  // duration of the synchronous call; pending callbacks are dropped if the
  // classifier is destroyed before classification completes.
  // `selection_range` marks the [start, end) UTF-16 code-unit offsets within
  // `surrounding_text`. `eligible_categories` limits execution to categories
  // with at least one eligible action provider on the tab.
  // `default_region_code` supplies the two-letter ISO country code if known,
  // or empty string if unavailable.
  virtual void ClassifySelection(
      std::u16string_view surrounding_text,
      gfx::Range selection_range,
      const base::flat_set<SelectionCategory>& eligible_categories,
      std::string_view default_region_code,
      ClassifyCallback callback) = 0;
};

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_SELECTION_CLASSIFIER_H_
