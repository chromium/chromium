// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/context/glic_pin_candidate_search.h"

#include <algorithm>
#include <optional>
#include <tuple>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/i18n/char_iterator.h"
#include "base/i18n/string_search.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_interface.h"
#include "components/url_formatter/url_formatter.h"
#include "content/public/browser/web_contents.h"
#include "third_party/icu/source/common/unicode/uchar.h"
#include "third_party/icu/source/common/unicode/utf16.h"
#include "url/gurl.h"

namespace glic {

// Default-enabled platforms: all (killswitch for the ranked pin candidate
// search; pin candidates are offered on desktop and Android).
BASE_FEATURE(kGlicPinCandidateRankedSearch, base::FEATURE_ENABLED_BY_DEFAULT);

namespace {

bool ContainsWhitespace(std::u16string_view text) {
  for (base::i18n::UTF16CharIterator iter(text); !iter.end(); iter.Advance()) {
    if (base::IsUnicodeWhitespace(iter.get())) {
      return true;
    }
  }
  return false;
}

bool ContainsAlphanumeric(std::u16string_view text) {
  for (base::i18n::UTF16CharIterator iter(text); !iter.end(); iter.Advance()) {
    if (u_isalnum(iter.get())) {
      return true;
    }
  }
  return false;
}

// Searches `text` with `matcher`. On a match, returns true and sets `index` (if
// non-null) to the start of the first match.
bool Find(base::i18n::FixedPatternStringSearchIgnoringCaseAndAccents& matcher,
          std::u16string_view text,
          size_t* index = nullptr) {
  if (text.empty()) {
    return false;
  }
  size_t match_index = 0;
  size_t match_length = 0;
  if (!matcher.Search(text, &match_index, &match_length)) {
    return false;
  }
  // A query made only of code points that ICU collation ignores (e.g. U+200B,
  // U+0301, U+00AD, U+FEFF) matches zero characters at any position. Never
  // treat such an empty match as a hit.
  if (match_length == 0) {
    return false;
  }
  if (index) {
    *index = match_index;
  }
  return true;
}

// Like `CreateTabData()`, prefer the WebContents' title and URL when loaded.
std::u16string GetCandidateTitle(tabs::TabInterface* tab) {
  content::WebContents* web_contents = tab->GetContents();
  return web_contents ? web_contents->GetTitle() : tab->GetTitle();
}

GURL GetCandidateUrl(tabs::TabInterface* tab) {
  content::WebContents* web_contents = tab->GetContents();
  return web_contents ? web_contents->GetLastCommittedURL() : tab->GetURL();
}

using GroupTitleCache = base::flat_map<tab_groups::TabGroupId, std::u16string>;

// Returns the title of the tab group containing `tab`, or an empty string.
// Titles are memoized in `cache`, since looking up a group's visual data can be
// expensive (e.g. several JNI calls on Android) and many candidates may share a
// group.
std::u16string GetTabGroupTitle(tabs::TabInterface* tab,
                                GroupTitleCache& cache) {
  const std::optional<tab_groups::TabGroupId> group = tab->GetGroup();
  if (!group) {
    return std::u16string();
  }
  if (auto it = cache.find(*group); it != cache.end()) {
    return it->second;
  }
  std::u16string title;
  BrowserWindowInterface* browser_window = tab->GetBrowserWindowInterface();
  TabListInterface* tab_list =
      browser_window ? TabListInterface::From(browser_window) : nullptr;
  if (tab_list) {
    if (const std::optional<tab_groups::TabGroupVisualData> visual_data =
            tab_list->GetTabGroupVisualData(*group)) {
      title = visual_data->title();
    }
  }
  cache.emplace(*group, title);
  return title;
}

}  // namespace

GlicPinCandidateQueryMatcher::TokenMatcher::TokenMatcher() = default;
GlicPinCandidateQueryMatcher::TokenMatcher::TokenMatcher(TokenMatcher&&) =
    default;
GlicPinCandidateQueryMatcher::TokenMatcher&
GlicPinCandidateQueryMatcher::TokenMatcher::operator=(TokenMatcher&&) = default;
GlicPinCandidateQueryMatcher::TokenMatcher::~TokenMatcher() = default;

// static
std::u16string GlicPinCandidateQueryMatcher::NormalizeQuery(
    std::u16string_view query) {
  std::u16string_view trimmed = base::TrimWhitespace(query, base::TRIM_ALL);
  if (trimmed.size() > kMaxQueryLength) {
    size_t length = kMaxQueryLength;
    // Don't split a surrogate pair.
    if (U16_IS_LEAD(trimmed[length - 1])) {
      --length;
    }
    trimmed =
        base::TrimWhitespace(trimmed.substr(0, length), base::TRIM_TRAILING);
  }
  return std::u16string(trimmed);
}

// static
std::u16string GlicPinCandidateQueryMatcher::GetSearchableDomain(
    const GURL& url) {
  if (!url.has_host()) {
    return std::u16string();
  }
  return url_formatter::IDNToUnicode(url.host());
}

GlicPinCandidateQueryMatcher::GlicPinCandidateQueryMatcher(
    std::u16string_view raw_query) {
  const std::u16string query = NormalizeQuery(raw_query);
  if (query.empty()) {
    return;
  }
  query_has_whitespace_ = ContainsWhitespace(query);
  query_can_match_secondary_fields_ = ContainsAlphanumeric(query);
  query_matcher_ = std::make_unique<Matcher>(query);

  if (!query_has_whitespace_) {
    return;
  }
  std::vector<std::u16string_view> tokens = base::SplitStringPiece(
      query, base::kWhitespaceUTF16, base::WhitespaceHandling::TRIM_WHITESPACE,
      base::SplitResult::SPLIT_WANT_NONEMPTY);
  if (tokens.size() < 2) {
    return;
  }
  if (tokens.size() > kMaxQueryTokens) {
    tokens.resize(kMaxQueryTokens);
  }
  token_matchers_.reserve(tokens.size());
  for (std::u16string_view token : tokens) {
    TokenMatcher token_matcher;
    token_matcher.matcher = std::make_unique<Matcher>(std::u16string(token));
    token_matcher.can_match_secondary_fields = ContainsAlphanumeric(token);
    token_matchers_.push_back(std::move(token_matcher));
  }
}

GlicPinCandidateQueryMatcher::~GlicPinCandidateQueryMatcher() = default;

PinCandidateMatchTier GlicPinCandidateQueryMatcher::Match(
    const PinCandidateSearchFields& fields) {
  if (!query_matcher_) {
    return PinCandidateMatchTier::kNoMatch;
  }

  size_t index = 0;
  if (Find(*query_matcher_, fields.title, &index)) {
    if (index == 0) {
      return PinCandidateMatchTier::kTitlePrefix;
    }
    if (!query_has_whitespace_ && IsTitleWordPrefix(fields.title)) {
      return PinCandidateMatchTier::kTitleWordPrefix;
    }
    return PinCandidateMatchTier::kTitleSubstring;
  }

  if (!token_matchers_.empty() && AllTokensMatch(fields)) {
    return PinCandidateMatchTier::kAllTokens;
  }

  // Require an alphanumeric character so that punctuation-only queries such as
  // "." or "-" don't match nearly every domain.
  if (query_can_match_secondary_fields_ &&
      (Find(*query_matcher_, fields.domain) ||
       Find(*query_matcher_, fields.group_title))) {
    return PinCandidateMatchTier::kSecondaryField;
  }

  return PinCandidateMatchTier::kNoMatch;
}

bool GlicPinCandidateQueryMatcher::IsTitleWordPrefix(
    std::u16string_view title) {
  for (std::u16string_view word :
       base::SplitStringPiece(title, base::kWhitespaceUTF16,
                              base::WhitespaceHandling::TRIM_WHITESPACE,
                              base::SplitResult::SPLIT_WANT_NONEMPTY)) {
    size_t index = 0;
    if (Find(*query_matcher_, word, &index) && index == 0) {
      return true;
    }
  }
  return false;
}

bool GlicPinCandidateQueryMatcher::AllTokensMatch(
    const PinCandidateSearchFields& fields) {
  for (TokenMatcher& token : token_matchers_) {
    if (Find(*token.matcher, fields.title)) {
      continue;
    }
    if (token.can_match_secondary_fields &&
        (Find(*token.matcher, fields.domain) ||
         Find(*token.matcher, fields.group_title))) {
      continue;
    }
    return false;
  }
  return true;
}

void RankPinCandidates(std::vector<raw_ptr<tabs::TabInterface>>& candidates,
                       const mojom::GetPinCandidatesOptions& options) {
  const size_t max_candidates = static_cast<size_t>(options.max_candidates);
  if (max_candidates == 0 || candidates.empty()) {
    candidates.clear();
    return;
  }

  GlicPinCandidateQueryMatcher matcher(
      options.query ? base::UTF8ToUTF16(*options.query) : std::u16string());

  struct RankedCandidate {
    PinCandidateMatchTier tier;
    base::Time last_active_time;
    raw_ptr<tabs::TabInterface> tab;
  };
  std::vector<RankedCandidate> ranked;
  ranked.reserve(candidates.size());
  GroupTitleCache group_titles;
  for (tabs::TabInterface* tab : candidates) {
    PinCandidateMatchTier tier = PinCandidateMatchTier::kNoMatch;
    if (matcher.has_query()) {
      const std::u16string title = GetCandidateTitle(tab);
      const std::u16string domain =
          GlicPinCandidateQueryMatcher::GetSearchableDomain(
              GetCandidateUrl(tab));
      const std::u16string group_title = GetTabGroupTitle(tab, group_titles);
      tier = matcher.Match(
          {.title = title, .domain = domain, .group_title = group_title});
      if (options.exclude_non_matches &&
          tier == PinCandidateMatchTier::kNoMatch) {
        continue;
      }
    }
    ranked.push_back({tier, tab->GetLastActiveTime(), tab});
  }

  // A stable sort keeps the incoming order (window activation order, then tab
  // strip order) for candidates that rank equally.
  std::ranges::stable_sort(
      ranked, [](const RankedCandidate& a, const RankedCandidate& b) {
        return std::tie(a.tier, a.last_active_time) >
               std::tie(b.tier, b.last_active_time);
      });

  const size_t limit = std::min(max_candidates, ranked.size());
  candidates.clear();
  candidates.reserve(limit);
  for (size_t i = 0; i < limit; ++i) {
    candidates.push_back(ranked[i].tab);
  }
}

}  // namespace glic
