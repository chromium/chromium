// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_I18N_STRING_SEARCH_H_
#define BASE_I18N_STRING_SEARCH_H_

#include <stddef.h>

#include <optional>
#include <string>
#include <string_view>

#include "base/compiler_specific.h"
#include "base/feature_list.h"
#include "base/i18n/base_i18n_export.h"
#include "base/memory/raw_ptr.h"

struct UStringSearch;

namespace base {
namespace i18n {

// Enables UTS #10 §11.2 asymmetric diacritic matching when callers request
// `StringSearchSensitivity::kCaseInsensitiveAsymmetricAccents`. When disabled,
// `kCaseInsensitiveAsymmetricAccents` falls back to symmetric primary-strength
// matching (`kIgnoreCaseAndAccents`).
BASE_I18N_EXPORT BASE_DECLARE_FEATURE(kAsymmetricDiacriticStringSearch);

// Controls how StringSearch, FixedPatternStringSearch, and
// RepeatingStringSearch match case and diacritics.
enum class StringSearchSensitivity {
  // Case- and accent-insensitive symmetric search (UTS #10 primary strength,
  // UCOL_PRIMARY). Base letters and accented letters match each other in both
  // directions (e.g. "e" matches "é" and "é" matches "e").
  kIgnoreCaseAndAccents,
  // Case-insensitive asymmetric diacritic search (UTS #10 §11.2:
  // UCOL_SECONDARY + USEARCH_PATTERN_BASE_WEIGHT_IS_WILDCARD), gated by
  // `kAsymmetricDiacriticStringSearch` (falls back to `kIgnoreCaseAndAccents`
  // when disabled). Unmarked base letters in the pattern match accented
  // variants in the text (e.g. "e" matches "e", "é", "è"), while explicit
  // diacritics in the pattern only match that specific diacritic (e.g. "é"
  // matches "é" and "É", not "e" or "è"). Matches WebKit's ICUSearcher
  // behavior.
  // Note: Only supported for forward search (`forward_search = true`), as
  // ICU4C's backward search (`usearch_last`) has a known bug with trailing
  // secondary collation elements in asymmetric mode.
  kCaseInsensitiveAsymmetricAccents,
  // Case- and accent-sensitive search (UCOL_TERTIARY).
  kCaseAndAccentSensitive,
};

// Result of a string search match.
struct StringSearchResult {
  size_t match_index = 0;
  size_t match_length = 0;

  bool operator==(const StringSearchResult&) const = default;
};

// Returns true if |in_this| contains |find_this|. If |match_index| or
// |match_length| are non-NULL, they are assigned the start position and total
// length of the match.
//
// Only differences between base letters are taken into consideration. Case and
// accent differences are ignored. Please refer to 'primary level' in
// http://userguide.icu-project.org/collation/concepts for additional details.
BASE_I18N_EXPORT
bool StringSearchIgnoringCaseAndAccents(std::u16string find_this,
                                        std::u16string_view in_this,
                                        size_t* match_index,
                                        size_t* match_length);

// Returns true if |in_this| contains |find_this|. If |match_index| or
// |match_length| are non-NULL, they are assigned the start position and total
// length of the match.
//
// When |case_sensitive| is false, only differences between base letters are
// taken into consideration. Case and accent differences are ignored.
// Please refer to 'primary level' in
// http://userguide.icu-project.org/collation/concepts for additional details.
// When |forward_search| is true, finds the first instance of |find_this|,
// otherwise finds the last instance
BASE_I18N_EXPORT
bool StringSearch(std::u16string find_this,
                  std::u16string_view in_this,
                  size_t* match_index,
                  size_t* match_length,
                  bool case_sensitive,
                  bool forward_search);

// Overload of StringSearch allowing explicit control over case and diacritic
// matching via StringSearchSensitivity. Returns the start position and total
// length of the match, or std::nullopt if no match is found.
// When `forward_search` is true, finds the first instance of `find_this`,
// otherwise finds the last instance.
BASE_I18N_EXPORT
std::optional<StringSearchResult> StringSearch(
    std::u16string find_this,
    std::u16string_view in_this,
    StringSearchSensitivity sensitivity,
    bool forward_search = true);

// This class is for speeding up multiple StringSearch()
// with the same |find_this| argument. |find_this| is passed as the constructor
// argument, and precomputation for searching is done only at that time.
class BASE_I18N_EXPORT GSL_POINTER FixedPatternStringSearch {
 public:
  FixedPatternStringSearch(std::u16string find_this, bool case_sensitive);
  FixedPatternStringSearch(std::u16string find_this,
                           StringSearchSensitivity sensitivity);
  ~FixedPatternStringSearch();

  // Returns the start position and total length of the match if `in_this`
  // contains `find_this`, or std::nullopt otherwise.
  std::optional<StringSearchResult> Search(std::u16string_view in_this,
                                           bool forward_search = true);

  // Returns true if |in_this| contains |find_this|. If |match_index| or
  // |match_length| are non-NULL, they are assigned the start position and total
  // length of the match.
  bool Search(std::u16string_view in_this,
              size_t* match_index,
              size_t* match_length,
              bool forward_search = true);

 private:
  std::u16string find_this_;
  StringSearchSensitivity sensitivity_;
  raw_ptr<UStringSearch> search_;
};

// This class is for speeding up multiple StringSearchIgnoringCaseAndAccents()
// with the same |find_this| argument. |find_this| is passed as the constructor
// argument, and precomputation for searching is done only at that time.
class BASE_I18N_EXPORT GSL_POINTER
    FixedPatternStringSearchIgnoringCaseAndAccents {
 public:
  explicit FixedPatternStringSearchIgnoringCaseAndAccents(
      std::u16string find_this);

  // Returns true if |in_this| contains |find_this|. If |match_index| or
  // |match_length| are non-NULL, they are assigned the start position and total
  // length of the match.
  bool Search(std::u16string_view in_this,
              size_t* match_index,
              size_t* match_length);

 private:
  FixedPatternStringSearch base_search_;
};

// This class is for performing all matches of `find_this` in `in_this`.
// `find_this` and `in_this` are passed as arguments in constructor.
class BASE_I18N_EXPORT GSL_POINTER RepeatingStringSearch {
 public:
  RepeatingStringSearch(std::u16string find_this,
                        std::u16string in_this,
                        bool case_sensitive);
  RepeatingStringSearch(std::u16string find_this,
                        std::u16string in_this,
                        StringSearchSensitivity sensitivity);
  ~RepeatingStringSearch();

  // Returns true if the next match exists. `match_index` and `match_length` are
  // assigned the start position and total length of the match.
  bool NextMatchResult(int& match_index, int& match_length);

 private:
  std::u16string find_this_;
  std::u16string in_this_;
  raw_ptr<UStringSearch> search_;
};

}  // namespace i18n
}  // namespace base

#endif  // BASE_I18N_STRING_SEARCH_H_
