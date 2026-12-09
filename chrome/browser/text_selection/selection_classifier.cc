// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/selection_classifier.h"

#include <string>
#include <type_traits>
#include <utility>
#include <variant>

#include "ui/gfx/range/range.h"

namespace text_selection {

SelectionCategory CategoryForPayload(const SelectionPayload& payload) {
  return std::visit(
      [](const auto& data) {
        using T = std::decay_t<decltype(data)>;
        if constexpr (std::is_same_v<T, ForeignTimezoneData>) {
          return SelectionCategory::kForeignTimezone;
        } else if constexpr (std::is_same_v<T, MeasurementUnitData>) {
          return SelectionCategory::kMeasurementUnit;
        } else if constexpr (std::is_same_v<T, StreetAddressData>) {
          return SelectionCategory::kStreetAddress;
        } else {
          static_assert(!std::is_same_v<T, T>,
                        "Unhandled SelectionPayload alternative");
        }
      },
      payload);
}

ClassifiedSelection::ClassifiedSelection(std::u16string matched_text,
                                         SelectionPayload payload)
    : matched_text(std::move(matched_text)), payload(std::move(payload)) {}

ClassifiedSelection::ClassifiedSelection(const ClassifiedSelection&) = default;

ClassifiedSelection& ClassifiedSelection::operator=(
    const ClassifiedSelection&) = default;

ClassifiedSelection::ClassifiedSelection(ClassifiedSelection&&) noexcept =
    default;

ClassifiedSelection& ClassifiedSelection::operator=(
    ClassifiedSelection&&) noexcept = default;

ClassifiedSelection::~ClassifiedSelection() = default;

DetectedSpan::DetectedSpan(gfx::Range utf16_range, SelectionPayload payload)
    : utf16_range(utf16_range), payload(std::move(payload)) {}

DetectedSpan::DetectedSpan(const DetectedSpan&) = default;

DetectedSpan& DetectedSpan::operator=(const DetectedSpan&) = default;

DetectedSpan::DetectedSpan(DetectedSpan&&) noexcept = default;

DetectedSpan& DetectedSpan::operator=(DetectedSpan&&) noexcept = default;

DetectedSpan::~DetectedSpan() = default;

}  // namespace text_selection
