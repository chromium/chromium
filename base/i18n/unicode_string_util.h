// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_I18N_UNICODE_STRING_UTIL_H_
#define BASE_I18N_UNICODE_STRING_UTIL_H_

#include <stddef.h>
#include <stdint.h>

#include <concepts>
#include <optional>
#include <string>
#include <string_view>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/i18n/base_i18n_export.h"

namespace base::i18n_internal {

// Implementation of base::i18n::IsUnicodeDefaultIgnorableCodePoint() below.
BASE_I18N_EXPORT bool IsUnicodeDefaultIgnorableCodePointImpl(char32_t c);

// Implementation of base::i18n::IsUnicodeWidthVariant() below.
BASE_I18N_EXPORT bool IsUnicodeWidthVariantImpl(char32_t c);

}  // namespace base::i18n_internal

namespace base::i18n {

// Returns true if the UTF-8 or UTF-16 string contains any Unicode Control
// (category Cc) or Format (category Cf, such as bidirectional controls or
// zero-width joiners) characters. Ill-formed byte sequences or unpaired
// surrogates are ignored.
BASE_I18N_EXPORT bool ContainsUnicodeControlOrFormat(std::string_view str);
BASE_I18N_EXPORT bool ContainsUnicodeControlOrFormat(std::u16string_view str);

// Returns true if the Latin-1 (ISO-8859-1) byte span contains any Unicode
// Control (Cc) or Format (Cf) characters. Takes `span<const uint8_t>` rather
// than `std::string_view` so UTF-8 strings cannot be passed accidentally.
BASE_I18N_EXPORT bool ContainsUnicodeControlOrFormatLatin1(
    base::span<const uint8_t> str);

// Removes all Unicode Control (Cc) and Format (Cf) characters from `str`.
// Returns true if any Control or Format characters were removed; when
// sanitizing, any unpaired UTF-16 surrogates are also replaced with U+FFFD so
// removing an intervening character cannot coalesce split surrogates into a
// new character. If `str` contains no Control or Format characters, returns
// false without modifying `str`.
BASE_I18N_EXPORT bool RemoveUnicodeControlAndFormat(std::u16string& str);

// Width folding: maps every code point whose compatibility decomposition in
// UnicodeData.txt is tagged <wide> or <narrow> to that decomposition, its
// ordinary-width form. This maps full-width Latin, digits and punctuation to
// ASCII, U+3000 IDEOGRAPHIC SPACE to U+0020 SPACE, and half-width katakana,
// Hangul and CJK punctuation to their ordinary forms.
//
// Unlike NFKC or NFKD, this applies only <wide> and <narrow> mappings, and only
// one step of them: e.g. U+FFA1 HALFWIDTH HANGUL LETTER KIYEOK maps to U+3131
// HANGUL LETTER KIYEOK rather than on to U+1100, and U+FFE3 FULLWIDTH MACRON
// to U+00AF MACRON rather than on to U+0020 U+0304.
//
// The half-width voiced and semi-voiced sound marks, U+FF9E and U+FF9F, fold to
// the combining marks U+3099 and U+309A, so folding a half-width kana followed
// by one gives a decomposed sequence, e.g. U+FF76 U+FF9E to U+30AB U+3099.
// Callers that need to compare the result with precomposed text, such as
// U+30AC KATAKANA LETTER GA, should normalize it to NFC after folding.
//
// Backed by the `und-t-und-x0-wfold` transliterator. Returns `str` with every
// <wide>/<narrow> code point folded, or std::nullopt if folding leaves `str`
// unchanged. Unpaired UTF-16 surrogates may be replaced with U+FFFD (in which
// case a modified string is returned even if no width folding occurred).
BASE_I18N_EXPORT std::optional<std::u16string> FoldToOrdinaryWidth(
    std::u16string_view str);

// Truncates `str` to at most `max_code_units` UTF-16 code units without
// splitting a valid surrogate pair (stopping before the lead surrogate if a
// pair would be split). Operates on code-point boundaries only, not grapheme
// clusters; pre-existing unpaired surrogates are left untouched.
[[nodiscard]] BASE_I18N_EXPORT std::u16string_view TruncateUTF16ToCodeUnitSize(
    std::u16string_view str LIFETIME_BOUND,
    size_t max_code_units);

// Returns true if `c` has the Unicode Default_Ignorable_Code_Point property:
// code points such as U+00AD SOFT HYPHEN, U+200B ZERO WIDTH SPACE, the
// bidirectional formatting characters and the variation selectors, which a
// renderer that does not support them should display as nothing. Returns false
// for surrogates and for values above U+10FFFF. `c` may be any type wider than
// eight bits that converts to char32_t, such as char16_t or base_icu::UChar32.
// Eight-bit characters are rejected because a UTF-8 code unit may be only part
// of a code point.
template <typename Char>
  requires(sizeof(Char) > 1 && std::convertible_to<Char, char32_t>)
bool IsUnicodeDefaultIgnorableCodePoint(Char c) {
  return i18n_internal::IsUnicodeDefaultIgnorableCodePointImpl(
      static_cast<char32_t>(c));
}

// Returns true if `c` is a width variant: a code point whose compatibility
// decomposition is tagged <wide> or <narrow>, such as U+3000 IDEOGRAPHIC SPACE,
// the full-width forms of ASCII and the half-width katakana and Hangul. These
// are the code points that FoldToOrdinaryWidth() changes. This is unrelated to
// the East_Asian_Width property: U+20A9 WON SIGN is Halfwidth there but is not
// a width variant. Returns false for surrogates and for values above U+10FFFF.
// `c` may be any type wider than eight bits that converts to char32_t, such as
// char16_t or base_icu::UChar32. Eight-bit characters are rejected because a
// UTF-8 code unit may be only part of a code point.
template <typename Char>
  requires(sizeof(Char) > 1 && std::convertible_to<Char, char32_t>)
bool IsUnicodeWidthVariant(Char c) {
  return i18n_internal::IsUnicodeWidthVariantImpl(static_cast<char32_t>(c));
}

}  // namespace base::i18n

#endif  // BASE_I18N_UNICODE_STRING_UTIL_H_
