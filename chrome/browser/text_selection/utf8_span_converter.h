// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_UTF8_SPAN_CONVERTER_H_
#define CHROME_BROWSER_TEXT_SELECTION_UTF8_SPAN_CONVERTER_H_

#include <stddef.h>

#include <string_view>
#include <vector>

#include "base/containers/span.h"

namespace gfx {
class Range;
}  // namespace gfx

namespace text_selection {

// A byte offset range [start, end) in a UTF-8 representation of text.
struct Utf8ByteSpan {
  size_t start = 0;
  size_t end = 0;
};

// Converts `utf8_spans` (byte ranges within `utf8_text`, which must be valid
// UTF-8 that decodes identically to `utf16_text`) into UTF-16 `gfx::Range`s in
// O(utf8_text.size() + utf8_spans.size()) time without allocating a round-trip
// UTF-16 string.
//
// Unconditionally returns a vector of size `utf8_spans.size()`. Any span that
// is invalid, empty, reversed, out-of-bounds, or lands mid-codepoint maps to
// `gfx::Range::InvalidRange()`. If `utf8_text` is invalid UTF-8, does not
// decode identically to `utf16_text` (e.g., unpaired UTF-16 surrogates), or
// `utf16_text.size()` exceeds `gfx::Range` bounds, every returned entry is
// `gfx::Range::InvalidRange()`.
std::vector<gfx::Range> ConvertUtf8SpansToUtf16Ranges(
    std::u16string_view utf16_text,
    std::string_view utf8_text,
    base::span<const Utf8ByteSpan> utf8_spans);

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_UTF8_SPAN_CONVERTER_H_
