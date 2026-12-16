// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/ax_text_utils.h"

#include <algorithm>
#include <optional>
#include <string_view>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/i18n/break_iterator.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "third_party/icu/source/common/unicode/uchar.h"
#include "third_party/icu/source/common/unicode/utf16.h"
#include "ui/accessibility/ax_enums.mojom.h"

namespace ui {

namespace {

// Like Blink Editing, classify UTF-16 code units rather than code points.
// LINT.IfChange(EditingWordBreakPredicates)
bool IsEditingWordBreak(char16_t c) {
  const bool whitespace =
      c == u'\u00a0' || c == u' ' || c == u'\n' || c == u'\t';
  return (u_isprint(c) && !whitespace) || U16_IS_SURROGATE(c) || c == u'\n' ||
         c == u'\r' || c == u'_';
}

bool IsEditingWordBoundary(char16_t c) {
  return u_ispunct(c) || (U_GET_GC_MASK(c) & U_GC_S_MASK) ||
         U16_IS_SURROGATE(c);
}
// LINT.ThenChange(//third_party/blink/renderer/core/editing/position_units_word.cc:EditingWordBreakPredicates)

base::i18n::BreakIterator::BreakType ICUBreakTypeForBoundaryType(
    ax::mojom::TextBoundary boundary) {
  switch (boundary) {
    case ax::mojom::TextBoundary::kCharacter:
      return base::i18n::BreakIterator::BREAK_CHARACTER;
    case ax::mojom::TextBoundary::kSentenceStart:
      return base::i18n::BreakIterator::BREAK_SENTENCE;
    case ax::mojom::TextBoundary::kWordStart:
    case ax::mojom::TextBoundary::kWordStartOrEnd:
      return base::i18n::BreakIterator::BREAK_WORD;
    // These are currently unused since line breaking is done via an array of
    // line break offsets, and object boundary by finding no boundary within the
    // current node.
    case ax::mojom::TextBoundary::kObject:
    case ax::mojom::TextBoundary::kLineStart:
    case ax::mojom::TextBoundary::kParagraphStart:
      return base::i18n::BreakIterator::BREAK_NEWLINE;
    default:
      NOTREACHED() << boundary;
  }
}

}  // namespace

size_t FindAccessibleTextBoundary(std::u16string_view text,
                                  base::span<const int> line_start_offsets,
                                  ax::mojom::TextBoundary boundary,
                                  size_t start_offset,
                                  ax::mojom::MoveDirection direction,
                                  ax::mojom::TextAffinity affinity) {
  CHECK_NE(boundary, ax::mojom::TextBoundary::kNone, base::NotFatalUntil::M163);
  size_t text_size = text.size();
  CHECK_LE(start_offset, text_size, base::NotFatalUntil::M163);
  CHECK_NE(direction, ax::mojom::MoveDirection::kNone,
           base::NotFatalUntil::M163);

  base::i18n::BreakIterator::BreakType break_type =
      ICUBreakTypeForBoundaryType(boundary);
  base::i18n::BreakIterator break_iter(text, break_type);
  if (boundary == ax::mojom::TextBoundary::kCharacter ||
      boundary == ax::mojom::TextBoundary::kSentenceStart ||
      boundary == ax::mojom::TextBoundary::kWordStart ||
      boundary == ax::mojom::TextBoundary::kWordStartOrEnd) {
    if (!break_iter.Init())
      return start_offset;
  }

  if (boundary == ax::mojom::TextBoundary::kLineStart) {
    if (direction == ax::mojom::MoveDirection::kForward) {
      for (int line_start : line_start_offsets) {
        size_t clamped_line_start =
            static_cast<size_t>(std::max(0, line_start));
        if ((affinity == ax::mojom::TextAffinity::kDownstream &&
             clamped_line_start > start_offset) ||
            (affinity == ax::mojom::TextAffinity::kUpstream &&
             clamped_line_start >= start_offset)) {
          return clamped_line_start;
        }
      }
      return text_size;
    } else {
      for (size_t j = line_start_offsets.size(); j != 0; --j) {
        size_t line_start =
            line_start_offsets[j - 1] >= 0 ? line_start_offsets[j - 1] : 0;
        if ((affinity == ax::mojom::TextAffinity::kDownstream &&
             line_start <= start_offset) ||
            (affinity == ax::mojom::TextAffinity::kUpstream &&
             line_start < start_offset)) {
          return line_start;
        }
      }
      return 0;
    }
  }

  size_t result = start_offset;
  for (;;) {
    size_t pos;
    if (direction == ax::mojom::MoveDirection::kForward) {
      if (result >= text_size)
        return text_size;
      pos = result;
    } else {
      if (result == 0)
        return 0;
      pos = result - 1;
    }

    switch (boundary) {
      case ax::mojom::TextBoundary::kLineStart:
        NOTREACHED() << boundary;  // This is handled above.
      case ax::mojom::TextBoundary::kCharacter:
        if (break_iter.IsGraphemeBoundary(result)) {
          // If we are searching forward and we are still at the start offset,
          // we need to find the next character.
          if (direction == ax::mojom::MoveDirection::kBackward ||
              result != start_offset)
            return result;
        }
        break;
      case ax::mojom::TextBoundary::kWordStart:
        if (break_iter.IsStartOfWord(result)) {
          // If we are searching forward and we are still at the start offset,
          // we need to find the next word.
          CHECK_NE(direction, ax::mojom::MoveDirection::kNone,
                   base::NotFatalUntil::M163);
          if (direction == ax::mojom::MoveDirection::kBackward ||
              result != start_offset)
            return result;
        }
        break;
      case ax::mojom::TextBoundary::kWordStartOrEnd:
        if (break_iter.IsStartOfWord(result)) {
          // If we are searching forward and we are still at the start offset,
          // we need to find the next word.
          CHECK_NE(direction, ax::mojom::MoveDirection::kNone,
                   base::NotFatalUntil::M163);
          if (direction == ax::mojom::MoveDirection::kBackward ||
              result != start_offset)
            return result;
        } else if (break_iter.IsEndOfWord(result)) {
          // If we are searching backward and we are still at the end offset, we
          // need to find the previous word.
          CHECK_NE(direction, ax::mojom::MoveDirection::kNone,
                   base::NotFatalUntil::M163);
          if (direction == ax::mojom::MoveDirection::kForward ||
              result != start_offset)
            return result;
        }
        break;
      case ax::mojom::TextBoundary::kSentenceStart:
        if (break_iter.IsSentenceBoundary(result)) {
          // If we are searching forward and we are still at the start offset,
          // we need to find the next sentence.
          if (direction == ax::mojom::MoveDirection::kBackward ||
              result != start_offset) {
            // ICU sometimes returns sentence boundaries in the whitespace
            // between sentences. For the purposes of accessibility, we want to
            // include all whitespace at the end of a sentence. We move the
            // boundary past the last whitespace offset. This works the same for
            // backwards and forwards searches.
            while (result < text_size &&
                   base::IsUnicodeWhitespace(text[result]))
              result++;
            return result;
          }
        }
        break;
      case ax::mojom::TextBoundary::kParagraphStart:
        if (text[pos] == '\n')
          return result;
        break;
      default:
        break;
    }

    if (direction == ax::mojom::MoveDirection::kForward) {
      result++;
    } else {
      result--;
    }
  }
}

std::vector<int> GetWordStartOffsets(const std::u16string& text) {
  std::vector<int> word_starts;
  base::i18n::BreakIterator iter(text, base::i18n::BreakIterator::BREAK_WORD);
  if (!iter.Init())
    return word_starts;
  // iter.Advance() returns false if we've run past end of the text.
  while (iter.Advance()) {
    if (!iter.IsWord())
      continue;
    word_starts.push_back(
        base::checked_cast<int>(iter.prev()) /* start index */);
  }
  return word_starts;
}

std::vector<int> GetWordEndOffsets(const std::u16string& text) {
  std::vector<int> word_ends;
  base::i18n::BreakIterator iter(text, base::i18n::BreakIterator::BREAK_WORD);
  if (!iter.Init())
    return word_ends;
  // iter.Advance() returns false if we've run past end of the text.
  while (iter.Advance()) {
    if (!iter.IsWord())
      continue;
    word_ends.push_back(base::checked_cast<int>(iter.pos()) /* end index */);
  }
  return word_ends;
}

// LINT.IfChange(AXWordBoundaries)
void ComputeBlinkCompatibleWordBoundaries(std::u16string_view text,
                                          std::vector<int32_t>& starts,
                                          std::vector<int32_t>& ends) {
  // Blink omits both lists for empty and ASCII-whitespace-only inline text.
  if (text.find_first_not_of(u" \t\n\v\f\r") == std::u16string_view::npos) {
    return;
  }
  const int32_t length = base::checked_cast<int32_t>(text.size());
  base::i18n::BreakIterator iter(text, base::i18n::BreakIterator::BREAK_WORD);
  if (!iter.Init()) {
    return;
  }

  std::optional<int32_t> start;
  auto finish = [&](int32_t end) {
    if (start) {
      starts.push_back(*start);
      ends.push_back(end);
      start.reset();
    }
  };
  while (iter.Advance()) {
    const size_t i = iter.prev();
    const char16_t c = text[i];
    if (IsEditingWordBoundary(c)) {
      // Editing groups consecutive punctuation, symbols and surrogate pairs.
      if (i && !u_isalnum(text[i - 1]) && IsEditingWordBreak(text[i - 1])) {
        continue;
      }
    } else if (!IsEditingWordBreak(c)) {
      if (i && (IsEditingWordBreak(text[i - 1]) ||
                IsEditingWordBoundary(text[i - 1]))) {
        finish(base::checked_cast<int32_t>(i));
      }
      continue;
    }
    const int32_t offset = base::checked_cast<int32_t>(i);
    finish(offset);
    start = offset;
  }
  finish(length);
}
// LINT.ThenChange(//third_party/blink/renderer/modules/accessibility/ax_object.cc:AXWordBoundaries)

void ComputeIcuWordBoundaries(std::u16string_view text,
                              std::vector<int32_t>& starts,
                              std::vector<int32_t>& ends) {
  if (text.empty()) {
    return;
  }
  base::i18n::BreakIterator iter(text, base::i18n::BreakIterator::BREAK_WORD);
  if (!iter.Init()) {
    return;
  }
  while (iter.Advance()) {
    if (iter.IsWord()) {
      starts.push_back(base::checked_cast<int32_t>(iter.prev()));
      ends.push_back(base::checked_cast<int32_t>(iter.pos()));
    }
  }
}

std::vector<int> GetSentenceStartOffsets(const std::u16string& text) {
  std::vector<int> sentence_starts;
  base::i18n::BreakIterator iter(text,
                                 base::i18n::BreakIterator::BREAK_SENTENCE);
  if (!iter.Init())
    return sentence_starts;
  // iter.Advance() returns false if we've run past end of the text.
  while (iter.Advance()) {
    sentence_starts.push_back(
        base::checked_cast<int>(iter.prev()) /* start index */);
  }
  return sentence_starts;
}

std::vector<int> GetSentenceEndOffsets(const std::u16string& text) {
  std::vector<int> sentence_ends;
  base::i18n::BreakIterator iter(text,
                                 base::i18n::BreakIterator::BREAK_SENTENCE);
  if (!iter.Init())
    return sentence_ends;
  // iter.Advance() returns false if we've run past end of the text.
  while (iter.Advance()) {
    sentence_ends.push_back(
        base::checked_cast<int>(iter.pos()) /* end index */);
  }
  return sentence_ends;
}
}  // namespace ui
