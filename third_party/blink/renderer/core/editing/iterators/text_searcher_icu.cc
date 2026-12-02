/*
 * Copyright (C) 2004, 2005, 2006, 2007, 2008, 2009, 2010, 2012 Apple Inc. All
 * rights reserved.
 * Copyright (C) 2005 Alexey Proskuryakov.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE COMPUTER, INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE COMPUTER, INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/editing/iterators/text_searcher_icu.h"

#include <unicode/usearch.h>

#include "base/numerics/safe_conversions.h"
#include "build/build_config.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/text/character.h"
#include "third_party/blink/renderer/platform/text/text_boundaries.h"
#include "third_party/blink/renderer/platform/text/text_break_iterator_internal_icu.h"
#include "third_party/blink/renderer/platform/text/unicode_utilities.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/text/character_names.h"
#include "third_party/blink/renderer/platform/wtf/text/utf16.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

namespace {

UStringSearch* CreateSearcher() {
  // Provide a non-empty pattern and non-empty text so usearch_open will not
  // fail, but it doesn't matter exactly what it is, since we don't perform any
  // searches without setting both the pattern and the text.
  UErrorCode status = U_ZERO_ERROR;
  String search_collator_name =
      StrCat({CurrentSearchLocaleID(), "@collation=search"});
  UStringSearch* searcher =
      usearch_open(&uchar::kLineFeed, 1, &uchar::kLineFeed, 1,
                   search_collator_name.Utf8().c_str(), nullptr, &status);
  DCHECK(U_SUCCESS(status)) << status;
  return searcher;
}

class SearcherFactory {
  STACK_ALLOCATED();

 public:
  SearcherFactory(const SearcherFactory&) = delete;
  SearcherFactory& operator=(const SearcherFactory&) = delete;

  // Returns the global instance. If this is called again before calling
  // ReleaseSearcher(), this function crashes.
  static UStringSearch* AcquireSearcher() {
    Instance().Lock();
    return Instance().searcher_;
  }
  // Creates a normal instance. We may create instances multiple times with
  // this function.  A returned pointer should be destructed by
  // ReleaseSearcher().
  static UStringSearch* CreateLocal() { return CreateSearcher(); }

  static void ReleaseSearcher(UStringSearch* searcher) {
    if (searcher == Instance().searcher_) {
      // Leave the static object pointing to valid strings (pattern=target,
      // text=buffer). Otherwise, usearch_reset() will results in
      // 'use-after-free' error.
      UErrorCode status = U_ZERO_ERROR;
      usearch_setPattern(searcher, &uchar::kLineFeed, 1, &status);
      DCHECK(U_SUCCESS(status));
      usearch_setText(searcher, &uchar::kLineFeed, 1, &status);
      DCHECK(U_SUCCESS(status));
      Instance().Unlock();
    } else {
      usearch_close(searcher);
    }
  }

 private:
  static SearcherFactory& Instance() {
    static SearcherFactory factory(CreateSearcher());
    return factory;
  }

  explicit SearcherFactory(UStringSearch* searcher) : searcher_(searcher) {}

  void Lock() {
#if DCHECK_IS_ON()
    DCHECK(!locked_);
    locked_ = true;
#endif
  }

  void Unlock() {
#if DCHECK_IS_ON()
    DCHECK(locked_);
    locked_ = false;
#endif
  }

  UStringSearch* const searcher_ = nullptr;

#if DCHECK_IS_ON()
  bool locked_ = false;
#endif
};

}  // namespace

static bool IsWholeWordMatch(base::span<const UChar> text,
                             const MatchResultIcu& result) {
  const wtf_size_t result_end = result.start + result.length;
  DCHECK_LE(result_end, text.size());
  UChar32 first_character = CodePointAt(text, result.start);

  // Chinese and Japanese lack word boundary marks, and there is no clear
  // agreement on what constitutes a word, so treat the position before any CJK
  // character as a word start.
  if (unicode::IsCjkIdeographOrSymbol(first_character)) {
    return true;
  }

  wtf_size_t word_break_search_start = result_end;
  while (word_break_search_start > result.start) {
    word_break_search_start =
        FindNextWordBackward(text, word_break_search_start);
  }
  if (word_break_search_start != result.start) {
    return false;
  }
  return result_end == FindWordEndBoundary(text, word_break_search_start);
}

// Grab the single global searcher.
TextSearcherIcu::TextSearcherIcu()
    : searcher_(SearcherFactory::AcquireSearcher()) {}

TextSearcherIcu::TextSearcherIcu(ConstructLocalTag)
    : searcher_(SearcherFactory::CreateLocal()) {}

TextSearcherIcu::~TextSearcherIcu() {
  SearcherFactory::ReleaseSearcher(searcher_);
}

void TextSearcherIcu::SetPattern(const StringView& pattern,
                                 FindOptions options) {
  DCHECK_GT(pattern.length(), 0u);
  options_ = options;
#if defined(ARCH_CPU_32_BITS)
  // On 32-bit builds, ICU's CEIBuffer in usearch.cpp computes
  // `bufSize * sizeof(CEI)` (16 bytes) in 32-bit `size_t`, which wraps when
  // `bufSize >= 2^28` (crbug.com/580881866). Each pattern UTF-16 code unit
  // adds at most 21 to `bufSize` (up to 18 PCEs + 8 for Jamo L or 3 for
  // others), so a 64K limit caps `bufSize` at ~1.4M, well below 2^28.
  constexpr wtf_size_t kMaxPatternLength = 64 * 1024;
  if (RuntimeEnabledFeatures::IcuSearchLengthLimitEnabled()) {
    is_pattern_too_long_ = pattern.length() > kMaxPatternLength;
    if (is_pattern_too_long_) {
      return;
    }
  }
#endif
  const bool case_sensitive = !options.IsCaseInsensitive();
  const bool use_asymmetric_diacritics =
      !case_sensitive &&
      RuntimeEnabledFeatures::FindInPageAsymmetricDiacriticSearchEnabled() &&
      !options.IsSymmetricDiacriticMatch();
  SetCollationOptions(case_sensitive, use_asymmetric_diacritics);
  SetPattern(pattern.Span16());
  SetAllowOverlapMatches(options.AllowOverlapMatches());
  if (ContainsKanaLetters(pattern)) {
    normalized_search_text_ = NormalizeCharactersIntoNfc(pattern.Span16());
  }
}

void TextSearcherIcu::SetText(base::span<const UChar> text) {
  UErrorCode status = U_ZERO_ERROR;
  usearch_setText(searcher_, text.data(),
                  base::checked_cast<int32_t>(text.size()), &status);
  DCHECK_EQ(status, U_ZERO_ERROR);
  text_length_ = base::checked_cast<wtf_size_t>(text.size());
}

void TextSearcherIcu::SetOffset(wtf_size_t offset) {
  UErrorCode status = U_ZERO_ERROR;
  usearch_setOffset(searcher_, offset, &status);
  DCHECK_EQ(status, U_ZERO_ERROR);
}

std::optional<MatchResultIcu> TextSearcherIcu::NextMatchResult() {
  while (std::optional<MatchResultIcu> result = NextMatchResultInternal()) {
    if (!ShouldSkipCurrentMatch(*result)) {
      return result;
    }
  }
  return std::nullopt;
}

std::optional<MatchResultIcu> TextSearcherIcu::NextMatchResultInternal() {
#if defined(ARCH_CPU_32_BITS)
  if (is_pattern_too_long_) {
    return std::nullopt;
  }
#endif
  UErrorCode status = U_ZERO_ERROR;
  const int match_start = usearch_next(searcher_, &status);
  DCHECK(U_SUCCESS(status));

  // TODO(iceman): It is possible to use |usearch_getText| function
  // to retrieve text length and not store it explicitly.
  if (!(match_start >= 0 &&
        static_cast<wtf_size_t>(match_start) < text_length_)) {
    DCHECK_EQ(match_start, USEARCH_DONE);
    return std::nullopt;
  }

  MatchResultIcu result = {
      static_cast<wtf_size_t>(match_start),
      base::checked_cast<wtf_size_t>(usearch_getMatchedLength(searcher_))};
  // Might be possible to get zero-length result with some Unicode characters
  // that shouldn't actually match but is matched by ICU such as \u0080.
  if (result.length == 0u) {
    return std::nullopt;
  }
  return result;
}

bool TextSearcherIcu::ShouldSkipCurrentMatch(
    const MatchResultIcu& result) const {
  int32_t text_length_i32;
  const UChar* text = usearch_getText(searcher_, &text_length_i32);
  wtf_size_t text_length = text_length_i32;
  DCHECK_LE(result.start + result.length, text_length);
  DCHECK_GT(result.length, 0u);
  // SAFETY: Making a span same as the SetText() argument.
  auto text_span = UNSAFE_BUFFERS(
      base::span<const UChar>(base::unchecked, text, text_length));

  if (!normalized_search_text_.empty() &&
      !IsCorrectKanaMatch(text_span, result)) {
    return true;
  }

  if (options_.RequireWordBoundedStart() &&
      FindWordStartBoundary(text_span, result.start) != result.start) {
    return true;
  }

  if (options_.RequireWordBoundedEnd()) {
    const wtf_size_t last_char_pos = result.start + result.length - 1;
    if (FindWordEndBoundary(text_span, last_char_pos) != last_char_pos + 1) {
      return true;
    }
  }

  return options_.IsWholeWord() && !IsWholeWordMatch(text_span, result);
}

bool TextSearcherIcu::IsCorrectKanaMatch(base::span<const UChar> text,
                                         const MatchResultIcu& result) const {
  Vector<UChar> normalized_match =
      NormalizeCharactersIntoNfc(text.subspan(result.start, result.length));
  return CheckOnlyKanaLettersInStrings(base::span(normalized_search_text_),
                                       base::span(normalized_match));
}

void TextSearcherIcu::SetPattern(base::span<const UChar> pattern) {
  UErrorCode status = U_ZERO_ERROR;
  usearch_setPattern(searcher_, pattern.data(),
                     base::checked_cast<int32_t>(pattern.size()), &status);
  DCHECK(U_SUCCESS(status));
}

void TextSearcherIcu::SetCollationOptions(bool case_sensitive,
                                          bool use_asymmetric_diacritics) {
  const UCollationStrength strength =
      case_sensitive
          ? UCOL_TERTIARY
          : (use_asymmetric_diacritics ? UCOL_SECONDARY : UCOL_PRIMARY);
  const USearchAttributeValue comparator =
      (!case_sensitive && use_asymmetric_diacritics)
          ? USEARCH_PATTERN_BASE_WEIGHT_IS_WILDCARD
          : USEARCH_STANDARD_ELEMENT_COMPARISON;

  UCollator* const collator = usearch_getCollator(searcher_);
  if (ucol_getStrength(collator) != strength) {
    ucol_setStrength(collator, strength);
    usearch_reset(searcher_);
  }

  // Must be called after usearch_reset(), which resets
  // USEARCH_ELEMENT_COMPARISON to USEARCH_STANDARD_ELEMENT_COMPARISON, and
  // unconditionally so reusing the global searcher never leaves stale state.
  UErrorCode status = U_ZERO_ERROR;
  usearch_setAttribute(searcher_, USEARCH_ELEMENT_COMPARISON, comparator,
                       &status);
  DCHECK(U_SUCCESS(status));
}

void TextSearcherIcu::SetAllowOverlapMatches(bool overlap) {
  UErrorCode status = U_ZERO_ERROR;
  usearch_setAttribute(searcher_, USEARCH_OVERLAP,
                       overlap ? USEARCH_ON : USEARCH_OFF, &status);
  DCHECK_EQ(status, U_ZERO_ERROR);
}

}  // namespace blink
