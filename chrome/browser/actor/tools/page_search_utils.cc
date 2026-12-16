// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/page_search_utils.h"

#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/i18n/string_search.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/time/time.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/browser/bookmark_utils.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

namespace actor {

namespace {

// Max candidates to fetch from bookmarks/history so we can skip disallowed
// URLs and still find valid matches without scanning everything.
constexpr size_t kMaxSearchMatches = 10;

using TokenMatcher = base::i18n::FixedPatternStringSearch;

// Leading/trailing delimiter punctuation trimmed from whitespace-separated
// tokens so queries like "Amazon.com: (sony), headphones!" or
// "Amazon - sony headphones" match titles with different punctuation, while
// preserving interior and significant symbols such as "C++", "C#", "H&M",
// "S&P", "T-Mobile", and ".NET".
constexpr std::u16string_view kLeadingDelimiterChars = u",:;()[]{}\"'?!-|";
constexpr std::u16string_view kTrailingDelimiterChars = u".,:;()[]{}\"'?!-|";

// Splits `query` into whitespace-separated tokens so queries like "Amazon sony
// headphones" match titles containing punctuation or different word order (e.g.
// "Amazon.com : sony headphones") and can span both title and URL.
// Uses a deque because `TokenMatcher` is non-movable.
std::deque<TokenMatcher> BuildQueryMatchers(std::u16string_view query) {
  std::u16string_view trimmed = base::TrimWhitespace(query, base::TRIM_ALL);
  if (trimmed.empty()) {
    return {};
  }

  std::deque<TokenMatcher> matchers;
  for (std::u16string_view raw_token : base::SplitStringPiece(
           trimmed, base::kWhitespaceUTF16, base::TRIM_WHITESPACE,
           base::SPLIT_WANT_NONEMPTY)) {
    std::u16string_view token =
        base::TrimString(raw_token, kLeadingDelimiterChars, base::TRIM_LEADING);
    token =
        base::TrimString(token, kTrailingDelimiterChars, base::TRIM_TRAILING);
    if (!token.empty()) {
      matchers.emplace_back(std::u16string(token),
                            base::i18n::StringSearchSensitivity::
                                kCaseInsensitiveAsymmetricAccents);
    }
  }

  // If the query contains only delimiter punctuation (e.g. "---" or "???"),
  // fall back to matching the trimmed query verbatim.
  if (matchers.empty()) {
    matchers.emplace_back(
        std::u16string(trimmed),
        base::i18n::StringSearchSensitivity::kCaseInsensitiveAsymmetricAccents);
  }
  return matchers;
}

// Returns true if every token in `matchers` appears in either `title` or `url`.
// Uses ICU-backed matching so non-ASCII titles match reliably (e.g., "ÄPFEL"
// matches "äpfel").
bool TabMatchesAllTokens(std::u16string_view title,
                         const GURL& url,
                         std::deque<TokenMatcher>& matchers) {
  std::optional<std::u16string> url16;
  for (TokenMatcher& matcher : matchers) {
    if (matcher.Search(title).has_value()) {
      continue;
    }
    if (!url16.has_value()) {
      url16 = base::UTF8ToUTF16(url.spec());
    }
    if (!matcher.Search(*url16).has_value()) {
      return false;
    }
  }
  return true;
}

void OnHistoryQueryFinished(PageMatchesCallback callback,
                            UrlMatchFilter filter,
                            history::QueryResults results) {
  std::vector<PageMatch> matches;
  for (const history::URLResult& result : results) {
    if (IsAllowedMatchUrl(result.url(), filter)) {
      matches.emplace_back(result.url(), result.title());
    }
  }
  std::move(callback).Run(std::move(matches));
}

}  // namespace

bool IsAllowedMatchUrl(const GURL& url, UrlMatchFilter filter) {
  if (!url.is_valid()) {
    return false;
  }
  if (url.SchemeIsHTTPOrHTTPS()) {
    return filter.Has(UrlMatchCategory::kHttpOrHttps);
  }
  if (!filter.Has(UrlMatchCategory::kNewTabPage)) {
    return false;
  }
  // The NTP is reachable under several origins depending on which
  // implementation is active.
  return search::IsWebUINewTabPageOrigin(url);
}

bool AreUrlsEquivalentForDeduplication(const GURL& a, const GURL& b) {
  if (!a.is_valid() || !b.is_valid()) {
    return false;
  }
  return a.EqualsIgnoringRef(b);
}

TabSearchResult FindMatchingTab(BrowserWindowInterface* browser,
                                std::string_view query,
                                UrlMatchFilter filter) {
  if (query.empty() || !browser) {
    return {};
  }

  TabListInterface* tab_list = TabListInterface::From(browser);
  if (!tab_list) {
    return {};
  }

  std::deque<TokenMatcher> matchers =
      BuildQueryMatchers(base::UTF8ToUTF16(query));
  if (matchers.empty()) {
    return {};
  }

  bool active_tab_matched = false;
  std::optional<TabMatch> best_background_match;
  base::TimeTicks best_background_ticks;

  for (tabs::TabInterface* tab : tab_list->GetAllTabs()) {
    if (!tab) {
      continue;
    }
    content::WebContents* contents = tab->GetContents();
    if (!contents) {
      continue;
    }

    const GURL& committed_url = contents->GetLastCommittedURL();
    if (!IsAllowedMatchUrl(committed_url, filter)) {
      continue;
    }

    const std::u16string title = contents->GetTitle();
    if (!TabMatchesAllTokens(title, committed_url, matchers)) {
      continue;
    }

    if (tab->IsActivated()) {
      active_tab_matched = true;
      continue;
    }

    const base::TimeTicks last_active_ticks =
        contents->GetLastActiveTimeTicks();
    if (!best_background_match.has_value() ||
        last_active_ticks > best_background_ticks) {
      best_background_match = TabMatch{tab->GetHandle(), committed_url, title};
      best_background_ticks = last_active_ticks;
    }
  }

  if (best_background_match.has_value()) {
    return TabSearchResult{
        .status = TabSearchResult::Status::kMatchedBackgroundTab,
        .match = std::move(best_background_match),
    };
  }
  if (active_tab_matched) {
    return TabSearchResult{
        .status = TabSearchResult::Status::kAlreadyOnActiveTab,
    };
  }
  return {};
}

tabs::TabInterface* ResolveTabInWindow(const TabMatch& match,
                                       BrowserWindowInterface* browser) {
  if (!browser) {
    return nullptr;
  }
  tabs::TabInterface* tab = match.handle.Get();
  if (!tab) {
    // The tab was closed after the search ran.
    return nullptr;
  }
  if (tab->GetBrowserWindowInterface() != browser) {
    // The tab was moved to another window after the search ran. Acting on it
    // would pull focus to a window the caller never searched.
    return nullptr;
  }
  return tab;
}

std::vector<PageMatch> FindMatchingBookmarks(Profile* profile,
                                             std::string_view query,
                                             UrlMatchFilter filter) {
  if (query.empty() || !profile) {
    return {};
  }

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile);
  if (!bookmark_model || !bookmark_model->loaded()) {
    return {};
  }

  bookmarks::QueryFields query_fields;
  query_fields.word_phrase_query =
      std::make_unique<std::u16string>(base::UTF8ToUTF16(query));
  // The returned nodes are owned by `bookmark_model`; they are only used
  // synchronously below to copy out the fields we need.
  std::vector<const bookmarks::BookmarkNode*> candidates =
      bookmarks::GetBookmarksMatchingProperties(bookmark_model, query_fields,
                                                kMaxSearchMatches);

  std::vector<PageMatch> matches;
  for (const bookmarks::BookmarkNode* node : candidates) {
    if (node->is_url() && IsAllowedMatchUrl(node->url(), filter)) {
      matches.emplace_back(node->url(), node->GetTitle());
    }
  }

  return matches;
}

void FindMatchingHistory(Profile* profile,
                         std::string_view query,
                         base::CancelableTaskTracker* tracker,
                         UrlMatchFilter filter,
                         PageMatchesCallback callback) {
  if (query.empty() || !profile || !tracker) {
    std::move(callback).Run({});
    return;
  }

  history::HistoryService* history_service =
      HistoryServiceFactory::GetForProfile(profile,
                                           ServiceAccessType::EXPLICIT_ACCESS);
  if (!history_service) {
    std::move(callback).Run({});
    return;
  }

  history::QueryOptions options;
  options.max_count = static_cast<int>(kMaxSearchMatches);
  options.duplicate_policy = history::QueryOptions::REMOVE_ALL_DUPLICATES;

  history_service->QueryHistory(
      base::UTF8ToUTF16(query), options,
      base::BindOnce(&OnHistoryQueryFinished, std::move(callback), filter),
      tracker);
}

void FindMatchingHistory(Profile* profile,
                         std::string_view query,
                         base::CancelableTaskTracker* tracker,
                         PageMatchesCallback callback) {
  FindMatchingHistory(profile, query, tracker, UrlMatchFilter::All(),
                      std::move(callback));
}

}  // namespace actor
