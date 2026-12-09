// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/selection_span_selector.h"

#include <stddef.h>

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <variant>

#include "base/containers/span.h"
#include "base/strings/string_util.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "ui/gfx/range/range.h"

namespace text_selection {
namespace {

constexpr size_t kMaxBoundarySnapCodeUnits = 2;

constexpr std::array<std::string_view, 7> kLabelPrefixes = {
    "temp", "temperature", "weight", "addr", "address", "location", "time",
};

constexpr size_t kMaxLabelPrefixLen = []() {
  size_t max_len = 0;
  for (std::string_view label : kLabelPrefixes) {
    max_len = std::max(max_len, label.size());
  }
  return max_len;
}();

bool IsIgnoredFillerChar(char16_t c) {
  if (base::IsUnicodeWhitespace(c) || base::IsAsciiPunctuation(c)) {
    return true;
  }
  switch (c) {
    case u'\u2013':  // En dash
    case u'\u2014':  // Em dash
    case u'\u2018':  // Left single quotation mark
    case u'\u2019':  // Right single quotation mark
    case u'\u201C':  // Left double quotation mark
    case u'\u201D':  // Right double quotation mark
      return true;
    default:
      return false;
  }
}

bool IsLabelPrefix(std::u16string_view word) {
  return std::ranges::any_of(kLabelPrefixes, [word](std::string_view label) {
    return base::EqualsCaseInsensitiveASCII(word, label);
  });
}

// Counts non-filler UTF-16 code units highlighted before the entity, excluding
// an immediately preceding whole-word label prefix (e.g., "Temperature: ").
// Stops early once the count exceeds `max_extra_chars + kMaxLabelPrefixLen`,
// since stripping at most one label word can never bring the count within
// `max_extra_chars`.
size_t CountExtraPrefixChars(std::u16string_view surrounding_text,
                             size_t sel_start,
                             size_t ent_start,
                             size_t max_extra_chars) {
  if (sel_start >= ent_start) {
    return 0;
  }
  const std::u16string_view prefix =
      surrounding_text.substr(sel_start, ent_start - sel_start);
  const size_t max_prefix_budget =
      max_extra_chars > std::numeric_limits<size_t>::max() - kMaxLabelPrefixLen
          ? std::numeric_limits<size_t>::max()
          : max_extra_chars + kMaxLabelPrefixLen;

  size_t total_chars = 0;
  size_t last_word_start = 0;
  size_t last_word_end = 0;
  size_t i = 0;
  while (i < prefix.size()) {
    while (i < prefix.size() && IsIgnoredFillerChar(prefix[i])) {
      ++i;
    }
    const size_t word_start = i;
    while (i < prefix.size() && !IsIgnoredFillerChar(prefix[i])) {
      ++i;
      ++total_chars;
      if (total_chars > max_prefix_budget) {
        return total_chars;
      }
    }
    if (i > word_start) {
      last_word_start = word_start;
      last_word_end = i;
    }
  }

  if (last_word_end > last_word_start) {
    const bool has_left_boundary =
        last_word_start > 0 || sel_start == 0 ||
        IsIgnoredFillerChar(surrounding_text[sel_start - 1]);
    const bool has_right_boundary =
        last_word_end < prefix.size() ||
        IsIgnoredFillerChar(surrounding_text[ent_start]);
    const std::u16string_view last_word =
        prefix.substr(last_word_start, last_word_end - last_word_start);
    if (has_left_boundary && has_right_boundary && IsLabelPrefix(last_word)) {
      total_chars -= last_word.size();
    }
  }
  return total_chars;
}

// Counts non-filler UTF-16 code units highlighted after the entity, stopping
// early as soon as the count exceeds `max_extra_chars`.
size_t CountExtraSuffixChars(std::u16string_view surrounding_text,
                             size_t ent_end,
                             size_t sel_end,
                             size_t max_extra_chars) {
  if (ent_end >= sel_end) {
    return 0;
  }
  const std::u16string_view suffix =
      surrounding_text.substr(ent_end, sel_end - ent_end);
  size_t count = 0;
  for (char16_t c : suffix) {
    if (!IsIgnoredFillerChar(c)) {
      ++count;
      if (count > max_extra_chars) {
        return count;
      }
    }
  }
  return count;
}

// Deterministic tie-breaker used only when two candidates share identical
// overlap, category, clipped code units, extra chars, and start offset.
bool IsPayloadLess(const SelectionPayload& lhs, const SelectionPayload& rhs) {
  if (lhs.index() != rhs.index()) {
    return lhs.index() < rhs.index();
  }
  return std::visit(
      [&rhs](const auto& a) {
        using T = std::decay_t<decltype(a)>;
        const T& b = std::get<T>(rhs);
        if constexpr (std::is_same_v<T, ForeignTimezoneData>) {
          return std::tie(a.utc_time, a.local_day_offset) <
                 std::tie(b.utc_time, b.local_day_offset);
        } else if constexpr (std::is_same_v<T, MeasurementUnitData>) {
          return a.converted_display_text < b.converted_display_text;
        } else if constexpr (std::is_same_v<T, StreetAddressData>) {
          return a.normalized_address < b.normalized_address;
        } else {
          static_assert(!std::is_same_v<T, T>,
                        "Unhandled SelectionPayload alternative");
        }
      },
      lhs);
}

}  // namespace

std::optional<ClassifiedSelection> SelectBestSpan(
    std::u16string_view surrounding_text,
    gfx::Range selection_range,
    base::span<const DetectedSpan> candidates,
    size_t max_extra_selection_chars) {
  if (candidates.empty() ||
      !IsValidNonEmptyRange(selection_range, surrounding_text.size())) {
    return std::nullopt;
  }

  const size_t sel_start = selection_range.start();
  const size_t sel_end = selection_range.end();

  struct BestMatch {
    size_t index = 0;
    size_t overlap = 0;
    size_t clipped_units = 0;
    size_t extra_chars = 0;
  };
  std::optional<BestMatch> best;

  for (size_t i = 0; i < candidates.size(); ++i) {
    const DetectedSpan& candidate = candidates[i];
    if (!IsValidNonEmptyRange(candidate.utf16_range, surrounding_text.size())) {
      continue;
    }

    const size_t ent_start = candidate.utf16_range.start();
    const size_t ent_end = candidate.utf16_range.end();
    if (ent_start >= sel_end || ent_end <= sel_start) {
      continue;
    }

    if (sel_start > ent_start + kMaxBoundarySnapCodeUnits ||
        ent_end > sel_end + kMaxBoundarySnapCodeUnits) {
      continue;
    }

    const size_t prefix_extra = CountExtraPrefixChars(
        surrounding_text, sel_start, ent_start, max_extra_selection_chars);
    if (prefix_extra > max_extra_selection_chars) {
      continue;
    }
    const size_t remaining_budget = max_extra_selection_chars - prefix_extra;
    const size_t suffix_extra = CountExtraSuffixChars(
        surrounding_text, ent_end, sel_end, remaining_budget);
    if (suffix_extra > remaining_budget) {
      continue;
    }
    const size_t extra_chars = prefix_extra + suffix_extra;

    const size_t overlap =
        std::min(sel_end, ent_end) - std::max(sel_start, ent_start);
    const size_t clipped_units = (ent_end - ent_start) - overlap;

    // Equal `overlap`, `clipped_units`, and `utf16_range.start()` imply equal
    // `utf16_range.end()` and identical `matched_text` slices, so they are
    // omitted from the tie-break tuple.
    auto base_rank = [](const DetectedSpan& span, size_t clipped,
                        size_t extra) {
      return std::tuple(span.category(), clipped, extra,
                        span.utf16_range.start());
    };

    bool is_better = !best.has_value() || overlap > best->overlap;
    if (!is_better && overlap == best->overlap) {
      const auto candidate_rank =
          base_rank(candidate, clipped_units, extra_chars);
      const auto best_rank = base_rank(candidates[best->index],
                                       best->clipped_units, best->extra_chars);
      is_better =
          candidate_rank < best_rank ||
          (candidate_rank == best_rank &&
           IsPayloadLess(candidate.payload, candidates[best->index].payload));
    }
    if (is_better) {
      best = BestMatch{i, overlap, clipped_units, extra_chars};
    }
  }

  if (!best.has_value()) {
    return std::nullopt;
  }

  const DetectedSpan& winner = candidates[best->index];
  return ClassifiedSelection(
      std::u16string(surrounding_text.substr(winner.utf16_range.start(),
                                             winner.utf16_range.length())),
      winner.payload);
}

}  // namespace text_selection
