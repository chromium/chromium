// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/context/glic_pin_candidate_comparator.h"

#include <tuple>

#include "base/i18n/char_iterator.h"
#include "base/i18n/string_search.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "components/tabs/public/tab_interface.h"

namespace glic {

namespace {

bool ContainsWhitespace(std::u16string_view text) {
  for (base::i18n::UTF16CharIterator iter(text); !iter.end(); iter.Advance()) {
    if (base::IsUnicodeWhitespace(iter.get())) {
      return true;
    }
  }
  return false;
}

SearchResult Search(std::u16string_view title, const std::u16string& query) {
  SearchResult result;
  if (auto match =
          base::i18n::StringSearch(query, title,
                                   base::i18n::StringSearchSensitivity::
                                       kCaseInsensitiveAsymmetricAccents)) {
    result.matches_prefix = match->match_index == 0u;
    result.contained = true;
    if (ContainsWhitespace(query)) {
      // Cannot match a word prefix if `query` contains whitespace.
      return result;
    }
    std::vector<std::u16string_view> words =
        base::SplitStringPiece(title, base::kWhitespaceUTF16,
                               base::WhitespaceHandling::TRIM_WHITESPACE,
                               base::SplitResult::SPLIT_WANT_NONEMPTY);
    for (auto& word : words) {
      if (auto word_match =
              base::i18n::StringSearch(query, word,
                                       base::i18n::StringSearchSensitivity::
                                           kCaseInsensitiveAsymmetricAccents)) {
        if (word_match->match_index == 0u) {
          result.matches_word_prefix = true;
          break;
        }
      }
    }
  }
  return result;
}

}  // namespace

GlicPinCandidateComparator::GlicPinCandidateComparator(
    const base::optional_ref<const std::string> query) {
  if (query) {
    query_ = base::UTF8ToUTF16(*query);
  }
}

GlicPinCandidateComparator::~GlicPinCandidateComparator() = default;

bool GlicPinCandidateComparator::operator()(tabs::TabInterface* a,
                                            tabs::TabInterface* b) {
  if (query_.empty()) {
    return a->GetLastActiveTime() > b->GetLastActiveTime();
  }

  const SearchResult a_results = GetSearchResults(a->GetTitle());
  const SearchResult b_results = GetSearchResults(b->GetTitle());

  // Use last active time (via GetLastActiveTime) as a tie-breaker when other
  // search result criteria are equal.
  auto a_tie_breaker = a->GetLastActiveTime();
  auto b_tie_breaker = b->GetLastActiveTime();
  // Compare WebContents based on a tuple of search result criteria and
  // last active time. The comparison order prioritizes:
  // 1. `matches_prefix`: Whether the query matches the beginning of the title.
  // 2. `matches_word_prefix`: Whether the query matches the beginning of a word
  //    in the title.
  // 3. `contained`: Whether the query is contained anywhere in the title.
  // 4. `last_active_time`: Used as a tie-breaker, more recent first.
  return std::tie(a_results.matches_prefix, a_results.matches_word_prefix,
                  a_results.contained, a_tie_breaker) >
         std::tie(b_results.matches_prefix, b_results.matches_word_prefix,
                  b_results.contained, b_tie_breaker);
}

const SearchResult GlicPinCandidateComparator::GetSearchResults(
    const std::u16string& title) {
  auto it = search_results_cache_.find(title);
  if (it == search_results_cache_.end()) {
    it = search_results_cache_.insert({title, Search(title, query_)}).first;
  }
  return it->second;
}

}  // namespace glic
