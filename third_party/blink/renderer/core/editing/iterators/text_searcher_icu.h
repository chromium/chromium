// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_EDITING_ITERATORS_TEXT_SEARCHER_ICU_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_EDITING_ITERATORS_TEXT_SEARCHER_ICU_H_

#include <optional>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/editing/finder/find_options.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_uchar.h"

struct UStringSearch;

namespace blink {

struct CORE_EXPORT MatchResultIcu {
  wtf_size_t start;
  wtf_size_t length;

  bool operator==(const MatchResultIcu& other) const {
    return start == other.start && length == other.length;
  }
};

class CORE_EXPORT TextSearcherIcu {
 public:
  enum ConstructLocalTag { kConstructLocal };

  // Instantiate with the global UStringSearch instance.
  // We can't have multiple instances constructed by this.
  TextSearcherIcu();
  // Instantiate with a local UStringSearch instance.
  explicit TextSearcherIcu(ConstructLocalTag);
  TextSearcherIcu(const TextSearcherIcu&) = delete;
  TextSearcherIcu& operator=(const TextSearcherIcu&) = delete;
  ~TextSearcherIcu();

  void SetPattern(const StringView& pattern, FindOptions options);
  void SetText(base::span<const UChar> text);
  void SetOffset(wtf_size_t);
  std::optional<MatchResultIcu> NextMatchResult();

 private:
  void SetPattern(base::span<const UChar> pattern);
  void SetCollationOptions(bool case_sensitive, bool use_asymmetric_diacritics);
  void SetAllowOverlapMatches(bool overlap);
  bool ShouldSkipCurrentMatch(const MatchResultIcu&) const;
  std::optional<MatchResultIcu> NextMatchResultInternal();
  bool IsCorrectKanaMatch(base::span<const UChar> text,
                          const MatchResultIcu&) const;

  raw_ptr<UStringSearch, UnprotectedInRelease | DanglingUntriaged> searcher_ =
      nullptr;
  wtf_size_t text_length_ = 0;
  Vector<UChar> normalized_search_text_;
  FindOptions options_;
#if defined(ARCH_CPU_32_BITS)
  bool is_pattern_too_long_ = false;
#endif
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_EDITING_ITERATORS_TEXT_SEARCHER_ICU_H_
