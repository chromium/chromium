// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PDF_PDF_UTILS_TEXT_UTIL_H_
#define PDF_PDF_UTILS_TEXT_UTIL_H_

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

#include "base/containers/span.h"
#include "ui/gfx/range/range.h"

namespace chrome_pdf {

// Returns whether `ch` is a word boundary.
bool IsWordBoundary(uint32_t ch);

// A part of a sequence of characters.
struct TextSegment {
  bool operator==(const TextSegment&) const = default;

  // The indices of the characters.
  gfx::Range range;

  // Whether this is a word. What is between words, like spaces and
  // punctuation, is not.
  bool is_word = false;
};

// Returns the segment of `chars` that the character at `index` is in. The
// segments are the ones that ICU's word break iterator splits text into:
// words, and what is between them. Unlike IsWordBoundary(), this knows about
// punctuation and spaces that are not ASCII, about characters that are only
// sometimes part of a word (the apostrophe in "don't", the period in "3.14"),
// and it finds words in text that has no spaces between them, like Chinese,
// Japanese and Thai.
//
// `chars` has one element per character the way PDFium counts them, each a
// code point or a UTF-16 code unit. `index` must be less than its size.
TextSegment GetWordSegmentAt(base::span<const uint32_t> chars, size_t index);

// Returns the indices of the grapheme cluster that the character at `index` is
// in: what a reader takes for one character, such as a letter with its
// combining marks. The parameters are the same as for GetWordSegmentAt().
gfx::Range GetGraphemeClusterAt(base::span<const uint32_t> chars, size_t index);

// Convert a UTF-16 string to a blob for use in FPDFPageObjMark_SetBlobParam().
// That function takes unsigned char. Also for that purpose this function adds
// a BOM to the beginning.
std::vector<unsigned char> ToUTF16BEBlob(const std::u16string& str);

}  // namespace chrome_pdf

#endif  // PDF_PDF_UTILS_TEXT_UTIL_H_
