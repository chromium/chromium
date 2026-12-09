// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_SELECTION_CLASSIFIER_H_
#define CHROME_BROWSER_TEXT_SELECTION_SELECTION_CLASSIFIER_H_

#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/callback_forward.h"
#include "base/time/time.h"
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

// Typed payload for a detected foreign time-with-timezone expression.
struct ForeignTimezoneData {
  // Resolved UTC instant anchored on today's local calendar date at detection
  // time.
  base::Time utc_time;
  // Signed calendar-day delta between `utc_time` in the device's local
  // timezone and today's local calendar date at detection time (e.g., -1 for
  // previous local day, 0 for same day, +1 for next day, ±2 across the
  // International Date Line).
  int local_day_offset = 0;

  friend bool operator==(const ForeignTimezoneData&,
                         const ForeignTimezoneData&) = default;
};

// Typed payload for a detected measurement unit conversion.
struct MeasurementUnitData {
  // Formatted converted value ready for UI display and clipboard copy (e.g.,
  // u"356°F").
  std::u16string converted_display_text;

  friend bool operator==(const MeasurementUnitData&,
                         const MeasurementUnitData&) = default;
};

// Typed payload for a detected physical street address.
struct StreetAddressData {
  // Normalized address query string suitable for map lookup.
  std::string normalized_address;

  friend bool operator==(const StreetAddressData&,
                         const StreetAddressData&) = default;
};

// Variant holding the typed payload for a detected selection entity. Callers
// may rely on `SelectionPayload` remaining a `std::variant` for `std::visit`,
// `std::get_if`, and `std::holds_alternative`, with each alternative mapping
// 1-to-1 to `SelectionCategory` via `CategoryForPayload()`. Additional
// alternatives may be added as new categories are introduced, so callers
// handling only a subset should inspect `category()` or use `std::get_if`.
using SelectionPayload =
    std::variant<ForeignTimezoneData, MeasurementUnitData, StreetAddressData>;

// Returns the `SelectionCategory` corresponding to the active alternative in
// `payload`.
SelectionCategory CategoryForPayload(const SelectionPayload& payload);

struct ClassifiedSelection {
  ClassifiedSelection(std::u16string matched_text, SelectionPayload payload);
  ClassifiedSelection(const ClassifiedSelection&);
  ClassifiedSelection& operator=(const ClassifiedSelection&);
  ClassifiedSelection(ClassifiedSelection&&) noexcept;
  ClassifiedSelection& operator=(ClassifiedSelection&&) noexcept;
  ~ClassifiedSelection();

  friend bool operator==(const ClassifiedSelection&,
                         const ClassifiedSelection&) = default;

  SelectionCategory category() const { return CategoryForPayload(payload); }

  // Extracted entity text matched on the webpage (e.g., u"3:00 PM CET" or
  // u"180°C").
  std::u16string matched_text;
  // Typed machine-usable entity payload.
  SelectionPayload payload;
};

// Candidate returned by an individual detector before selection-span filtering.
// `utf16_range` indexes directly into the `surrounding_text` passed to
// `SelectionDetector::Detect()`; `SelectBestSpan()` derives
// `ClassifiedSelection::matched_text` from `surrounding_text` for the winning
// span so `utf16_range` remains the single source of truth.
struct DetectedSpan {
  DetectedSpan(gfx::Range utf16_range, SelectionPayload payload);
  DetectedSpan(const DetectedSpan&);
  DetectedSpan& operator=(const DetectedSpan&);
  DetectedSpan(DetectedSpan&&) noexcept;
  DetectedSpan& operator=(DetectedSpan&&) noexcept;
  ~DetectedSpan();

  friend bool operator==(const DetectedSpan&, const DetectedSpan&) = default;

  SelectionCategory category() const { return CategoryForPayload(payload); }

  gfx::Range utf16_range;
  SelectionPayload payload;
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
