// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_PIN_CANDIDATE_SEARCH_H_
#define CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_PIN_CANDIDATE_SEARCH_H_

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/types/optional_ref.h"

class GURL;

namespace base::i18n {
class FixedPatternStringSearchIgnoringCaseAndAccents;
}  // namespace base::i18n

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace glic {

// Pin candidate search
// ====================
//
// `RankPinCandidates()` orders the tabs offered for pinning (sharing) with a
// Glic conversation, given the text the user typed in the tab picker. It never
// filters: every candidate is returned (up to `max_candidates`), and the query
// only decides the order.
//
// 1. Normalize the query. Surrounding whitespace is trimmed and the query is
//    capped at `kMaxQueryLength` UTF-16 code units, dropping a surrogate pair
//    rather than splitting it. If nothing is left, candidates are ordered by
//    recency alone.
//
// 2. Compile the query once. ICU searchers that ignore case and accents (so
//    "cafe" matches "Café") are built for the full query and, if it contains
//    whitespace, for each of its first `kMaxQueryTokens` tokens. These are
//    reused for every candidate.
//
// 3. Score each candidate once. The title is the primary field. The domain
//    (the host, converted from punycode) and the title of the tab group
//    containing the tab, if any, are secondary fields. The best matching tier
//    wins:
//
//      kTitlePrefix      "gold"          -> "Goldfish Training"
//      kTitleWordPrefix  "train"         -> "Goldfish Training"
//                        (only for queries without whitespace)
//      kTitleSubstring   "fish"          -> "Goldfish Training"
//      kAllTokens        "training gold" -> "Goldfish Training"
//                        "gold example"  -> "Goldfish" on example.com
//                        "gold pets"     -> "Goldfish" in group "Pets"
//                        (every token appears in the title or a secondary
//                        field, in any order)
//      kSecondaryField   "example"       -> "Goldfish" on www.example.com
//                        "pets"          -> "Goldfish" in group "Pets"
//      kNoMatch          everything else
//
//    For a single-token query, or a query found contiguously in the title, a
//    match in a secondary field never outranks the title match. When a
//    multi-token query is only matched token by token, the title and the
//    secondary fields count equally (`kAllTokens`), so recency decides: e.g.
//    "research sleep" matches both the title "Sleep and Research" and the group
//    title "Sleep research".
//
//    Two rules keep degenerate queries from matching everything:
//    - A match must cover at least one character. ICU treats some code points
//      (e.g. U+200B, U+00AD, U+FEFF, combining U+0301) as ignorable, so a query
//      made only of them would otherwise "match" at every position.
//    - Only a query or token containing an alphanumeric character can match a
//      secondary field, so "." or "-" don't match every host. Such queries can
//      still match titles.
//
//    For a multi-word query, `kSecondaryField` is effectively unreachable: if
//    the whole query appears in a secondary field, so does every token, which
//    is `kAllTokens`.
//
// 4. Sort by tier (best first), then by last active time (most recent first).
//    The sort is stable, so candidates that tie on both keep their incoming
//    order (window activation order, then tab strip order). Candidates that
//    don't match a non-empty query are kept, after all matches, so the user
//    can still pick any tab.

// When enabled, pin candidates are ordered by `RankPinCandidates()`. When
// disabled, the legacy title-only `GlicPinCandidateComparator` is used.
BASE_DECLARE_FEATURE(kGlicPinCandidateRankedSearch);

// How well a pin candidate matches a search query. Higher values rank first.
// See the overview above for examples.
enum class PinCandidateMatchTier {
  kNoMatch = 0,
  // The query (which has at least one alphanumeric character) is contained in
  // the domain or the tab group title.
  kSecondaryField = 1,
  // Every whitespace-separated query token is contained in the title, the
  // domain or the tab group title.
  kAllTokens = 2,
  // The query is contained in the title.
  kTitleSubstring = 3,
  // The query (which contains no whitespace) is a prefix of a word in the
  // title.
  kTitleWordPrefix = 4,
  // The query is a prefix of the title.
  kTitlePrefix = 5,
};

// The text of a pin candidate that is searched. Any field may be empty.
struct PinCandidateSearchFields {
  std::u16string_view title;
  // See `GlicPinCandidateQueryMatcher::GetSearchableDomain()`.
  std::u16string_view domain;
  // The title of the tab group containing the tab.
  std::u16string_view group_title;
};

// Matches pin candidate text against a search query, ignoring case and
// accents. The ICU searchers are compiled once at construction, so a single
// instance should be reused for all candidates of a query.
class GlicPinCandidateQueryMatcher {
 public:
  // The maximum query length, in UTF-16 code units. Longer queries are
  // truncated without splitting surrogate pairs.
  static constexpr size_t kMaxQueryLength = 256;
  // The maximum number of whitespace-separated tokens used for multi-token
  // matching. Additional tokens are ignored.
  static constexpr size_t kMaxQueryTokens = 16;

  // Returns `query` with surrounding whitespace trimmed and its length capped
  // to `kMaxQueryLength`.
  static std::u16string NormalizeQuery(std::u16string_view query);

  // Returns the domain used for matching `url`: its host, converted from
  // punycode to Unicode. A leading "www." is kept so that pasted hosts such as
  // "www.example.com" still match.
  static std::u16string GetSearchableDomain(const GURL& url);

  explicit GlicPinCandidateQueryMatcher(std::u16string_view query);
  ~GlicPinCandidateQueryMatcher();

  GlicPinCandidateQueryMatcher(const GlicPinCandidateQueryMatcher&) = delete;
  GlicPinCandidateQueryMatcher& operator=(const GlicPinCandidateQueryMatcher&) =
      delete;

  // Returns false if the normalized query is empty, in which case `Match()`
  // always returns `kNoMatch`.
  bool has_query() const { return !!query_matcher_; }

  // Returns the best tier for which `fields` match the query.
  PinCandidateMatchTier Match(const PinCandidateSearchFields& fields);

 private:
  using Matcher = base::i18n::FixedPatternStringSearchIgnoringCaseAndAccents;

  struct TokenMatcher {
    TokenMatcher();
    TokenMatcher(TokenMatcher&&);
    TokenMatcher& operator=(TokenMatcher&&);
    ~TokenMatcher();

    std::unique_ptr<Matcher> matcher;
    // Whether this token may match secondary fields.
    bool can_match_secondary_fields = false;
  };

  bool IsTitleWordPrefix(std::u16string_view title);
  bool AllTokensMatch(const PinCandidateSearchFields& fields);

  // Whether the query contains whitespace. If so, word prefix matching is
  // skipped.
  bool query_has_whitespace_ = false;
  // Whether the full query may match secondary fields.
  bool query_can_match_secondary_fields_ = false;
  // Null if the normalized query is empty.
  std::unique_ptr<Matcher> query_matcher_;
  // Populated only if the query has more than one token.
  std::vector<TokenMatcher> token_matchers_;
};

// Orders `candidates` best first for `query` and truncates them to at most
// `max_candidates`. Candidates are ordered by `PinCandidateMatchTier` against
// their title, domain and tab group title, then by last active time (most
// recent first). Candidates that don't match a non-empty query are kept, after
// all matches. Candidates that rank equally keep their incoming order.
void RankPinCandidates(std::vector<raw_ptr<tabs::TabInterface>>& candidates,
                       base::optional_ref<const std::string> query,
                       size_t max_candidates);

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_PIN_CANDIDATE_SEARCH_H_
