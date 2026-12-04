// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/i18n/unicode_string_util.h"

#include <stddef.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/i18n/char_iterator.h"
#include "base/i18n/transliterator.h"
#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "third_party/icu/source/common/unicode/uchar.h"
#include "third_party/icu/source/common/unicode/utf16.h"

namespace base::i18n {

namespace {

// Every code point below U+0378 is assigned in Unicode and has no <wide> or
// <narrow> decomposition. Under Unicode's Decomposition Mapping Stability
// policy (https://www.unicode.org/policies/stability_policy.html), assigned
// characters never gain new decomposition mappings, so any UTF-16 string whose
// code units are all below U+0378 cannot need folding.
constexpr char16_t kFastPathLimit = 0x0378;

bool IsUnicodeFormat(UChar32 c) {
  return u_charType(c) == U_FORMAT_CHAR;
}

bool IsUnicodeControlOrFormat(UChar32 c) {
  return base::IsUnicodeControl(c) || IsUnicodeFormat(c);
}

const Transliterator& GetWidthFoldingTransliterator() {
  static const base::NoDestructor<std::unique_ptr<Transliterator>>
      transliterator([] {
        auto instance = CreateTransliterator("und-t-und-x0-wfold");
        CHECK(instance);
        return instance;
      }());
  return **transliterator;
}

}  // namespace

bool ContainsUnicodeControlOrFormat(std::string_view str) {
  for (UTF8CharIterator iter(str); !iter.end(); iter.Advance()) {
    if (IsUnicodeControlOrFormat(iter.get())) {
      return true;
    }
  }
  return false;
}

bool ContainsUnicodeControlOrFormat(std::u16string_view str) {
  for (size_t i = 0; i < str.length();) {
    UChar32 c;
    U16_NEXT(str, i, str.length(), c);
    if (IsUnicodeControlOrFormat(c)) {
      return true;
    }
  }
  return false;
}

bool ContainsUnicodeControlOrFormatLatin1(base::span<const uint8_t> str) {
  return std::ranges::any_of(str, IsUnicodeControlOrFormat);
}

bool RemoveUnicodeControlAndFormat(std::u16string& str) {
  if (!ContainsUnicodeControlOrFormat(str)) {
    return false;
  }

  std::u16string sanitized;
  sanitized.reserve(str.size());
  for (size_t i = 0; i < str.length();) {
    UChar32 c;
    U16_NEXT_OR_FFFD(str, i, str.length(), c);
    if (!IsUnicodeControlOrFormat(c)) {
      WriteUnicodeCharacter(c, &sanitized);
    }
  }
  str = std::move(sanitized);
  return true;
}

std::optional<std::u16string> FoldToOrdinaryWidth(std::u16string_view str) {
  if (!std::ranges::any_of(str,
                           [](char16_t c) { return c >= kFastPathLimit; })) {
    return std::nullopt;
  }

  std::u16string folded = GetWidthFoldingTransliterator().Transliterate(str);
  if (folded == str) {
    return std::nullopt;
  }
  return folded;
}

std::u16string_view TruncateUTF16ToCodeUnitSize(std::u16string_view str,
                                                size_t max_code_units) {
  if (str.size() <= max_code_units) {
    return str;
  }
  U16_SET_CP_START(str, size_t{0}, max_code_units);
  return str.substr(0, max_code_units);
}

}  // namespace base::i18n

namespace base::i18n_internal {

bool IsUnicodeDefaultIgnorableCodePointImpl(char32_t c) {
  return u_hasBinaryProperty(static_cast<UChar32>(c),
                             UCHAR_DEFAULT_IGNORABLE_CODE_POINT);
}

bool IsUnicodeWidthVariantImpl(char32_t c) {
  const int32_t decomposition_type =
      u_getIntPropertyValue(static_cast<UChar32>(c), UCHAR_DECOMPOSITION_TYPE);
  return decomposition_type == U_DT_WIDE || decomposition_type == U_DT_NARROW;
}

}  // namespace base::i18n_internal
