// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/selection_classifier.h"

#include <string>
#include <utility>

#include "ui/gfx/range/range.h"

namespace text_selection {

ClassifiedSelection::ClassifiedSelection(SelectionCategory category,
                                         std::u16string matched_text,
                                         std::string normalized_value)
    : category(category),
      matched_text(std::move(matched_text)),
      normalized_value(std::move(normalized_value)) {}

ClassifiedSelection::ClassifiedSelection(const ClassifiedSelection&) = default;

ClassifiedSelection& ClassifiedSelection::operator=(
    const ClassifiedSelection&) = default;

ClassifiedSelection::ClassifiedSelection(ClassifiedSelection&&) noexcept =
    default;

ClassifiedSelection& ClassifiedSelection::operator=(
    ClassifiedSelection&&) noexcept = default;

ClassifiedSelection::~ClassifiedSelection() = default;

DetectedSpan::DetectedSpan(gfx::Range utf16_range,
                           SelectionCategory category,
                           std::string normalized_value)
    : utf16_range(utf16_range),
      category(category),
      normalized_value(std::move(normalized_value)) {}

DetectedSpan::DetectedSpan(const DetectedSpan&) = default;

DetectedSpan& DetectedSpan::operator=(const DetectedSpan&) = default;

DetectedSpan::DetectedSpan(DetectedSpan&&) noexcept = default;

DetectedSpan& DetectedSpan::operator=(DetectedSpan&&) noexcept = default;

DetectedSpan::~DetectedSpan() = default;

}  // namespace text_selection
