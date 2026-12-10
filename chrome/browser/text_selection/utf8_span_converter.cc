// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/utf8_span_converter.h"

#include <stddef.h>
#include <stdint.h>

#include <limits>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/third_party/icu/icu_utf.h"
#include "ui/gfx/range/range.h"

namespace text_selection {

std::vector<gfx::Range> ConvertUtf8SpansToUtf16Ranges(
    std::u16string_view utf16_text,
    std::string_view utf8_text,
    base::span<const Utf8ByteSpan> utf8_spans) {
  if (utf8_spans.empty()) {
    return {};
  }

  constexpr uint32_t kInvalidOffset = std::numeric_limits<uint32_t>::max();
  if (utf16_text.size() >= kInvalidOffset) {
    return std::vector<gfx::Range>(utf8_spans.size(),
                                   gfx::Range::InvalidRange());
  }

  // Build an O(1) lookup table from UTF-8 byte boundaries to UTF-16 code-unit
  // offsets while validating that `utf8_text` and `utf16_text` decode to the
  // exact same sequence of Unicode scalar values. Continuation bytes inside
  // multi-byte UTF-8 sequences stay `kInvalidOffset`.
  std::vector<uint32_t> utf8_to_utf16(utf8_text.size() + 1, kInvalidOffset);
  size_t utf8_index = 0;
  size_t utf16_index = 0;
  while (utf8_index < utf8_text.size() && utf16_index < utf16_text.size()) {
    utf8_to_utf16[utf8_index] = static_cast<uint32_t>(utf16_index);
    base_icu::UChar32 utf8_cp = 0;
    base_icu::UChar32 utf16_cp = 0;
    if (!base::ReadUnicodeCharacter(utf8_text, &utf8_index, &utf8_cp) ||
        !base::ReadUnicodeCharacter(utf16_text, &utf16_index, &utf16_cp) ||
        utf8_cp != utf16_cp) {
      return std::vector<gfx::Range>(utf8_spans.size(),
                                     gfx::Range::InvalidRange());
    }
    ++utf8_index;
    ++utf16_index;
  }
  if (utf8_index != utf8_text.size() || utf16_index != utf16_text.size()) {
    return std::vector<gfx::Range>(utf8_spans.size(),
                                   gfx::Range::InvalidRange());
  }
  utf8_to_utf16[utf8_text.size()] = static_cast<uint32_t>(utf16_text.size());

  std::vector<gfx::Range> ranges;
  ranges.reserve(utf8_spans.size());
  for (const Utf8ByteSpan& span : utf8_spans) {
    if (span.start >= span.end || span.end > utf8_text.size()) {
      ranges.push_back(gfx::Range::InvalidRange());
      continue;
    }
    const uint32_t start = utf8_to_utf16[span.start];
    const uint32_t end = utf8_to_utf16[span.end];
    if (start == kInvalidOffset || end == kInvalidOffset || start >= end) {
      ranges.push_back(gfx::Range::InvalidRange());
    } else {
      ranges.emplace_back(start, end);
    }
  }
  return ranges;
}

}  // namespace text_selection
