// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_SELECTION_SPAN_SELECTOR_H_
#define CHROME_BROWSER_TEXT_SELECTION_SELECTION_SPAN_SELECTOR_H_

#include <stddef.h>

#include <optional>
#include <string_view>

#include "base/containers/span.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "ui/gfx/range/range.h"

namespace text_selection {

// Returns true when `range` is valid, forward (non-reversed), non-empty, and
// within `[0, text_length]`.
inline bool IsValidNonEmptyRange(gfx::Range range, size_t text_length) {
  return range.IsValid() && !range.is_reversed() && !range.is_empty() &&
         range.end() <= text_length;
}

// Selects the single winning candidate from `candidates` matching
// `selection_range` inside `surrounding_text`.
//
// `selection_range` must be valid, non-empty, forward (non-reversed), and
// within `surrounding_text` bounds; otherwise returns `std::nullopt`. Malformed
// candidate ranges are ignored.
//
// Passing candidates must:
// 1. Overlap `selection_range`.
// 2. Extend at most 2 UTF-16 code units beyond each edge of `selection_range`
//    (forgiving minor drag slips while rejecting partial-fragment highlights).
// 3. Leave at most `max_extra_selection_chars` non-whitespace, non-punctuation
//    UTF-16 code units inside `selection_range` outside the entity after
//    stripping an immediately preceding whole-word label prefix (bounded by
//    filler characters or text start in `surrounding_text`).
//
// Tie-breaking is deterministic and order-independent:
// 1. Larger overlap length with `selection_range`.
// 2. Lower `SelectionCategory` enum value.
// 3. Fewer clipped UTF-16 code units
//    (`candidate.utf16_range.length() - overlap`).
// 4. Fewer extra non-filler UTF-16 code units.
// 5. Lexicographically smaller `(start, normalized_value)`.
//
// `ClassifiedSelection::matched_text` is sliced from `surrounding_text` at the
// winning candidate's `utf16_range`.
std::optional<ClassifiedSelection> SelectBestSpan(
    std::u16string_view surrounding_text,
    gfx::Range selection_range,
    base::span<const DetectedSpan> candidates,
    size_t max_extra_selection_chars);

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_SELECTION_SPAN_SELECTOR_H_
