// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "pdf/pdf_utils/text_util.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <string>
#include <vector>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/i18n/break_iterator.h"
#include "base/numerics/byte_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/third_party/icu/icu_utf.h"
#include "pdf/pdfium/pdfium_range.h"
#include "ui/gfx/range/range.h"

namespace chrome_pdf {

namespace {

// Returns the segment of `chars` that the character at `index` is in, if ICU
// splits them by `break_type`.
TextSegment GetSegmentAt(base::span<const uint32_t> chars,
                         size_t index,
                         base::i18n::BreakIterator::BreakType break_type) {
  CHECK_LT(index, chars.size());

  // `offsets[i]` is where `chars[i]` starts in `text`. A code point above
  // U+FFFF takes two UTF-16 code units.
  std::u16string text;
  std::vector<size_t> offsets;
  offsets.reserve(chars.size() + 1);
  for (const uint32_t ch : chars) {
    offsets.push_back(text.size());
    if (ch <= 0xFFFF) {
      // This keeps a surrogate that is a character of its own as it is.
      text.push_back(static_cast<char16_t>(ch));
    } else if (ch <= 0x10FFFF) {
      base::WriteUnicodeCharacter(static_cast<base_icu::UChar32>(ch), &text);
    } else {
      text.push_back(u'\uFFFD');
    }
  }
  offsets.push_back(text.size());

  base::i18n::BreakIterator iter(text, break_type);
  if (iter.Init()) {
    while (iter.Advance()) {
      if (iter.pos() <= offsets[index]) {
        continue;
      }
      // A segment never starts or ends inside a surrogate pair, so its ends are
      // starts of characters.
      const size_t start =
          std::ranges::lower_bound(offsets, iter.prev()) - offsets.begin();
      const size_t end =
          std::ranges::lower_bound(offsets, iter.pos()) - offsets.begin();
      return {.range = gfx::Range(start, end), .is_word = iter.IsWord()};
    }
  }

  // Without a segment from ICU, the character is a segment of its own.
  return {.range = gfx::Range(index, index + 1), .is_word = false};
}

}  // namespace

bool IsWordBoundary(uint32_t ch) {
  // Deal with ASCII characters.
  if (base::IsAsciiAlpha(ch) || base::IsAsciiDigit(ch) || ch == '_') {
    return false;
  }
  return ch < 128 || ch == kZeroWidthSpace;
}

TextSegment GetWordSegmentAt(base::span<const uint32_t> chars, size_t index) {
  return GetSegmentAt(chars, index, base::i18n::BreakIterator::BREAK_WORD);
}

gfx::Range GetGraphemeClusterAt(base::span<const uint32_t> chars,
                                size_t index) {
  return GetSegmentAt(chars, index, base::i18n::BreakIterator::BREAK_CHARACTER)
      .range;
}

std::vector<unsigned char> ToUTF16BEBlob(const std::u16string& u16str) {
  std::vector<unsigned char> out(2 + 2 * u16str.size());
  // Insert the BOM
  out[0] = 0xFE;
  out[1] = 0xFF;
  size_t i = 2;
  for (char16_t c : u16str) {
    auto [c1, c2] = base::U16ToBigEndian(c);
    out[i++] = c1;
    out[i++] = c2;
  }
  return out;
}

}  // namespace chrome_pdf
