// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_FOREIGN_TIMEZONE_DETECTOR_H_
#define CHROME_BROWSER_TEXT_SELECTION_FOREIGN_TIMEZONE_DETECTOR_H_

#include <string_view>

#include "base/containers/flat_set.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/text_selection/selection_classifier.h"

namespace base {
class Clock;
}  // namespace base

namespace text_selection {

// Detects explicit time-with-timezone expressions (e.g., "3:00 PM CET",
// "3pm PT", "15:00 UTC+2") whose UTC offset differs from the device's current
// ICU default timezone, resolving each match to a `ForeignTimezoneData`
// payload anchored on today's local calendar date.
class ForeignTimezoneDetector : public SelectionDetector {
 public:
  ForeignTimezoneDetector();
  // `clock` must be non-null and outlive this detector.
  explicit ForeignTimezoneDetector(const base::Clock* clock);
  ForeignTimezoneDetector(const ForeignTimezoneDetector&) = delete;
  ForeignTimezoneDetector& operator=(const ForeignTimezoneDetector&) = delete;
  ~ForeignTimezoneDetector() override;

  // SelectionDetector:
  base::flat_set<SelectionCategory> GetSupportedCategories() const override;
  void Detect(std::u16string_view surrounding_text,
              const base::flat_set<SelectionCategory>& eligible_categories,
              std::string_view default_region_code,
              DetectCallback callback) override;

 private:
  const raw_ref<const base::Clock> clock_;
};

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_FOREIGN_TIMEZONE_DETECTOR_H_
