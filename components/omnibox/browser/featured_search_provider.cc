// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/featured_search_provider.h"

#include <stddef.h>

#include <algorithm>
#include <climits>
#include <functional>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/i18n/case_conversion.h"
#include "base/i18n/rtl.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_match_classification.h"
#include "components/omnibox/browser/autocomplete_match_type.h"
#include "components/omnibox/browser/autocomplete_provider_client.h"
#include "components/omnibox/browser/autocomplete_result.h"
#include "components/omnibox/browser/featured_agent_frecency.h"
#include "components/omnibox/browser/in_memory_url_index_types.h"
#include "components/omnibox/browser/keyword_provider.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/omnibox/browser/suggestion_group_util.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_starter_pack_data.h"
#include "components/search_engines/util.h"
#include "components/strings/grit/components_strings.h"
#include "components/url_formatter/url_formatter.h"
#include "third_party/metrics_proto/omnibox_focus_type.pb.h"
#include "third_party/metrics_proto/omnibox_input_type.pb.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace {

// Max number of featured enterprise suggestions to show when the user types '@'
// or '@...'. 4 is a good limit because:
// - When the user types '@', the existing 4 starter packs, 1 trivial search,
//   and 4 enterprise suggestions will all fit in the total limit of 9
//   suggestions. This may change if more starter packs are launched.
// - When the user types '@...', the at-most-1 matching starter pack (no
//   starter packs share the same 1st character), 1 trivial search, at least 2
//   non-trivial searches, and 4 enterprise suggestions will fit in the total
//   limit of 8 suggestions.
// This constant can be replaced with a function if we want to show a different
// # of enterprise suggestions in these 2 cases.
constexpr int kMaxEnterpriseSuggestions = 4;

// Max number of featured agent suggestions (built-in agent starter packs and
// enabled agent extensions combined) to show when the user types '@' or '@...'.
// Tracked independently from `kMaxEnterpriseSuggestions`.
constexpr size_t kMaxAgentSuggestions = 6;

// Scored higher than history URL provider suggestions since inputs like '@b'
// would default 'bing.com' instead (history URL provider seems to ignore '@'
// prefix in the input). Featured Enterprise search ranks higher than "ask
// google" suggestions, which ranks higher than the other starter pack
// suggestions.
constexpr int kFeaturedEnterpriseSearchRelevance = 1470;

// Base relevance scored below `kFeaturedEnterpriseSearchRelevance` (1470) so
// policy-configured enterprise search engines rank first, and above
// `StarterPackRelevance()` (max 1460) and non-default URL/search suggestions
// (including `HistoryURLProvider`). Decremented by 1 per slot (1466..1461 for
// `kMaxAgentSuggestions == 6`) to preserve the order from
// `AddFeaturedAgentMatches()` across `AutocompleteResult::Sort()`.
constexpr int kFeaturedAgentSearchRelevance = 1466;

// Returns relevance for starter pack suggestions.
int StarterPackRelevance(
    template_url_starter_pack_data::StarterPackId starter_pack_id) {
  switch (starter_pack_id) {
    case template_url_starter_pack_data::StarterPackId::kNone:
      break;
    case template_url_starter_pack_data::StarterPackId::kAiMode:
      return 1460;
    case template_url_starter_pack_data::StarterPackId::kGemini:
      return 1459;
    case template_url_starter_pack_data::StarterPackId::kHistory:
      return 1458;
    case template_url_starter_pack_data::StarterPackId::kBookmarks:
      return 1457;
    case template_url_starter_pack_data::StarterPackId::kPage:
      return 1456;
    case template_url_starter_pack_data::StarterPackId::kTabs:
      return 1455;
    case template_url_starter_pack_data::StarterPackId::kMaxStarterPackId:
      break;
  }
  // Can occur when syncing between different chrome versions.
  return 0;
}

// Formats `match.description` from `message_id` (`$1` = `keyword`,
// `$2` = `short_name`) and classifies it using the substituted `$1` offset so
// leading bidi marks (e.g., in RTL locales) or reordered placeholders keep
// `keyword` undimmed and the surrounding text dimmed.
void SetKeywordDescription(int message_id,
                           const std::u16string& keyword,
                           const std::u16string& short_name,
                           AutocompleteMatch& match) {
  std::vector<size_t> offsets;
  match.description =
      l10n_util::GetStringFUTF16(message_id, keyword, short_name, &offsets);
  TermMatches keyword_matches;
  // Skip empty keywords because a zero-length TermMatch makes
  // ClassifyTermMatches() emit duplicate or out-of-bounds offsets (failing
  // ValidateClassifications()). Require two offsets because
  // l10n_util::FormatString() only DCHECKs placeholder presence and allows
  // duplicates: a missing placeholder yields fewer offsets (which can leave
  // `offsets` empty or put `$2` at `offsets[0]`), and an extra placeholder
  // yields more. Fall back to dimming the full description instead of indexing
  // out of bounds or misclassifying a span.
  if (!keyword.empty() && offsets.size() == 2u) {
    keyword_matches.emplace_back(0, offsets[0], keyword.size());
  }
  match.description_class = ClassifyTermMatches(
      keyword_matches, match.description.size(), ACMatchClassification::NONE,
      ACMatchClassification::DIM);
}

// Sets description and classification for starter pack suggestions.
void SetStarterPackDescription(const TemplateURL& template_url,
                               AutocompleteMatch& match) {
  if (template_url.is_ask_type()) {
    SetKeywordDescription(IDS_OMNIBOX_INSTANT_KEYWORD_ASK_TEXT,
                          template_url.keyword(), template_url.short_name(),
                          match);
  } else if (template_url.short_name() == u"Tabs") {
    // Very special request from UX to sentence-case "Tabs" -> "tabs" only in
    // this context. It needs to stay capitalized elsewhere since it's treated
    // like a proper engine name.
    SetKeywordDescription(IDS_OMNIBOX_INSTANT_KEYWORD_SEARCH_TEXT,
                          template_url.keyword(), u"tabs", match);
  } else {
    SetKeywordDescription(IDS_OMNIBOX_INSTANT_KEYWORD_SEARCH_TEXT,
                          template_url.keyword(), template_url.short_name(),
                          match);
  }
}

std::string GetIphDismissedPrefNameFor(IphType iph_type) {
  switch (iph_type) {
    case IphType::kNone:
      NOTREACHED();
    case IphType::kGemini:
      return omnibox::kDismissedGeminiIph;
    case IphType::kFeaturedEnterpriseSiteSearch:
      return omnibox::kDismissedFeaturedEnterpriseSiteSearchIphPrefName;
    case IphType::kHistoryScopePromo:
      return omnibox::kDismissedHistoryScopePromo;
    case IphType::kEnterpriseSearchAggregator:
      return omnibox::kDismissedEnterpriseSearchAggregatorIphPrefName;
  }
}

std::string GetIphShownCountPrefNameFor(IphType iph_type) {
  switch (iph_type) {
    case IphType::kNone:
      NOTREACHED();
    case IphType::kGemini:
      return omnibox::kShownCountGeminiIph;
    case IphType::kFeaturedEnterpriseSiteSearch:
      return omnibox::kShownCountFeaturedEnterpriseSiteSearchIph;
    case IphType::kHistoryScopePromo:
      return omnibox::kShownCountHistoryScopePromo;
    case IphType::kEnterpriseSearchAggregator:
      return omnibox::kShownCountEnterpriseSearchAggregatorIph;
  }
}

std::string IphTypeDebugString(IphType iph_type) {
  switch (iph_type) {
    case IphType::kNone:
      NOTREACHED();
    case IphType::kGemini:
      return "gemini";
    case IphType::kEnterpriseSearchAggregator:
      return "enterprise search aggregator";
    case IphType::kFeaturedEnterpriseSiteSearch:
      return "featured enterprise site search";
    case IphType::kHistoryScopePromo:
      return "history scope promo";
  }
}

bool IsEnterpriseSearchAggregatorTemplateURLEnabled(const TemplateURL& turl,
                                                    bool is_incognito) {
  return !(is_incognito && turl.CreatedByEnterpriseSearchAggregatorPolicy());
}

}  // namespace

FeaturedSearchProvider::FeaturedSearchProvider(
    AutocompleteProviderClient* client,
    bool show_iph_matches)
    : AutocompleteProvider(AutocompleteProvider::Type::kFeaturedSearch),
      client_(client),
      template_url_service_(client->GetTemplateURLService()),
      show_iph_matches_(show_iph_matches) {}

void FeaturedSearchProvider::Start(const AutocompleteInput& input,
                                   bool minimal_changes) {
  matches_.clear();
  if (input.IsZeroSuggest()) {
    iph_shown_in_omnibox_session_ = false;
  }

  if (show_iph_matches_ && input.IsZeroSuggest()) {
    if (ShouldShowEnterpriseSearchAggregatorIPHMatch()) {
      AddEnterpriseSearchAggregatorIPHMatch();
    } else if (ShouldShowFeaturedEnterpriseSiteSearchIPHMatch()) {
      AddFeaturedEnterpriseSiteSearchIPHMatch();
    } else if (ShouldShowGeminiIPHMatch()) {
      AddGeminiIPHMatch();
    } else if (ShouldShowHistoryScopePromoIphMatch()) {
      AddHistoryScopePromoIphMatch();
    }
  }

  AddFeaturedKeywordMatches(input);
}

void FeaturedSearchProvider::DeleteMatch(const AutocompleteMatch& match) {
  // Only `NULL_RESULT_MESSAGE` types from this provider are deletable.
  CHECK(match.deletable);
  CHECK_EQ(match.type, omnibox::AutocompleteMatchType::kNullResultMessage);

  // Set the pref so this provider doesn't continue to offer the suggestion.
  PrefService* prefs = client_->GetPrefs();
  CHECK_NE(match.iph_type, IphType::kNone);
  prefs->SetBoolean(GetIphDismissedPrefNameFor(match.iph_type), true);

  // Delete `match` from `matches_`.
  std::erase_if(matches_, [&match](const auto& i) {
    return i.contents == match.contents;
  });
}

void FeaturedSearchProvider::RegisterDisplayedMatches(
    const AutocompleteResult& result) {
  auto iph_match = std::ranges::find_if(result, [](const auto& match) {
    return match.iph_type != IphType::kNone;
  });
  IphType iph_type =
      iph_match == result.end() ? IphType::kNone : iph_match->iph_type;

  if (!iph_shown_in_omnibox_session_ && iph_type != IphType::kNone) {
    PrefService* prefs = client_->GetPrefs();
    // `ShouldShowIPH()` shouldn't allow adding IPH matches if there is no
    // `prefs`.
    CHECK(prefs);
    prefs->SetInteger(
        GetIphShownCountPrefNameFor(iph_type),
        prefs->GetInteger(GetIphShownCountPrefNameFor(iph_type)) + 1);
    iph_shown_in_browser_session_count_++;
    iph_shown_in_omnibox_session_ = true;
  }
}

FeaturedSearchProvider::~FeaturedSearchProvider() = default;

// static
const TemplateURL* FeaturedSearchProvider::GetFeaturedAgentExtensionTemplateURL(
    const AutocompleteMatch& match,
    const TemplateURLService* template_url_service,
    const AutocompleteProviderClient* client) {
  if (match.type !=
          omnibox::AutocompleteMatchType::kFeaturedAgentExtensionSearch ||
      !match.provider ||
      match.provider->type() != AutocompleteProvider::Type::kFeaturedSearch ||
      match.keyword.empty() || !match.keyword.starts_with(u'@') ||
      !template_url_service || !client ||
      !base::FeatureList::IsEnabled(omnibox::kFeaturedAgentExtensionSearch)) {
    return nullptr;
  }
  const TemplateURL* ext_turl =
      template_url_service->GetTemplateURLForKeyword(match.keyword);
  return (client->IsEnabledAgentExtension(ext_turl) &&
          ext_turl->is_agent_extension() && match.destination_url.is_valid() &&
          match.destination_url == GURL(ext_turl->url()))
             ? ext_turl
             : nullptr;
}

void FeaturedSearchProvider::AddFeaturedKeywordMatches(
    const AutocompleteInput& input) {
  // Don't add featured keywords if input doesn't start with '@'.
  if (input.GetFeaturedKeywordMode() ==
      AutocompleteInput::FeaturedKeywordMode::kFalse) {
    return;
  }
  // Don't add featured keywords in realbox.
  if (input.current_page_classification() ==
      metrics::OmniboxEventProto::NTP_REALBOX) {
    return;
  }

  size_t enterprise_count = 0;
  std::vector<std::pair<size_t, const TemplateURL*>> pooled_starter_packs;
  TemplateURLService::TemplateURLVector turls;
  template_url_service_->AddMatchingKeywords(input.text(), false, &turls);
  for (TemplateURL* turl : turls) {
    if (turl->starter_pack_id() !=
            template_url_starter_pack_data::StarterPackId::kNone &&
        turl->is_active() == TemplateURLData::ActiveStatus::kTrue) {
      // Skip @gemini if feature disabled.
      if (turl->starter_pack_id() ==
              template_url_starter_pack_data::StarterPackId::kGemini &&
          !client_->IsGeminiStarterPackEnabled()) {
        continue;
      }
      // Skip @page if feature disabled.
      if (turl->starter_pack_id() ==
              template_url_starter_pack_data::StarterPackId::kPage &&
          !omnibox_feature_configs::ContextualSearch::Get().starter_pack_page) {
        continue;
      }
      // Skip @aimode if feature disabled.
      if (turl->starter_pack_id() ==
              template_url_starter_pack_data::StarterPackId::kAiMode &&
          !OmniboxFieldTrial::IsAimStarterPackEnabled(
              client_->GetAimEligibilityService())) {
        continue;
      }
      // The history starter pack engine is disabled in incognito mode.
      if (turl->starter_pack_id() ==
              template_url_starter_pack_data::StarterPackId::kHistory &&
          client_->IsOffTheRecord()) {
        continue;
      }
      AddStarterPackMatch(*turl, input);
      if (turl->starter_pack_id() ==
          template_url_starter_pack_data::StarterPackId::kGemini) {
        pooled_starter_packs.emplace_back(matches_.size() - 1, turl);
      }
    } else if (turl->featured_by_policy() &&
               IsEnterpriseSearchAggregatorTemplateURLEnabled(
                   *turl, client_->IsOffTheRecord()) &&
               turl->is_active() == TemplateURLData::ActiveStatus::kTrue &&
               enterprise_count < kMaxEnterpriseSuggestions) {
      // Don't add enterprise search aggregator engines in incognito mode.
      AddFeaturedEnterpriseSearchMatch(*turl, input);
      enterprise_count++;
    }
  }

  AddFeaturedAgentMatches(input, pooled_starter_packs);
}

void FeaturedSearchProvider::AddFeaturedAgentMatches(
    const AutocompleteInput& input,
    base::span<const std::pair<size_t, const TemplateURL*>>
        pooled_starter_packs) {
  if (!client_->IsFeaturedAgentSearchEnabled()) {
    return;
  }

  // Skip collecting agent extensions in keyword mode, on exact-keyword
  // transitions, or on space-containing inputs, while still pooling and scoring
  // any matching built-in agent starter packs.
  const bool can_add_extensions =
      !input.in_keyword_mode() && !input.allow_exact_keyword_match() &&
      input.text().find(u' ') == std::u16string::npos;
  if (!can_add_extensions && pooled_starter_packs.empty()) {
    return;
  }

  const std::u16string lower_input = base::i18n::ToLower(input.text());
  TemplateURLService::TemplateURLVector candidate_turls;
  if (can_add_extensions) {
    template_url_service_->AddMatchingKeywords(
        lower_input, /*supports_replacement_only=*/false, &candidate_turls);
  }

  std::vector<const TemplateURL*> matching_extensions;
  for (const TemplateURL* turl : candidate_turls) {
    if (!turl->is_agent_extension() ||
        !client_->IsEnabledAgentExtension(turl)) {
      continue;
    }
    const std::u16string& keyword = turl->keyword();
    if (!IsValidAgentExtensionKeyword(keyword) ||
        turl != template_url_service_->GetTemplateURLForKeyword(keyword)) {
      continue;
    }
    // Never duplicate a featured starter pack or policy enterprise match
    // already emitted above.
    if (std::ranges::contains(matches_, keyword, &AutocompleteMatch::keyword)) {
      continue;
    }
    matching_extensions.push_back(turl);
  }

  if (pooled_starter_packs.empty() && matching_extensions.empty()) {
    return;
  }

  // Capture `now` once so all candidates decay to the same instant and equal
  // entries tie deterministically.
  const PrefService* prefs =
      base::FeatureList::IsEnabled(omnibox::kFeaturedAgentFrecencyRanking)
          ? client_->GetPrefs()
          : nullptr;
  const base::Time now = prefs ? base::Time::Now() : base::Time();
  auto get_score = [&](const TemplateURL& turl) {
    return prefs ? omnibox::GetFeaturedAgentFrecencyScore(*prefs, turl, now)
                 : 0.0;
  };

  struct AgentCandidate {
    std::u16string scoped_keyword;
    std::optional<size_t> starter_pack_index;
    raw_ptr<const TemplateURL> extension_turl = nullptr;
    bool is_exact = false;
    double score = 0.0;
  };
  std::vector<AgentCandidate> candidates;
  candidates.reserve(pooled_starter_packs.size() + matching_extensions.size());
  // Deduplicate pooled starter packs by destination URL (e.g., duplicate
  // @gemini entries from Sync) so they consume one slot before
  // AutocompleteResult merges them; AddMatchingKeywords() sorts by keyword.
  std::vector<size_t> dropped_indices;
  for (const auto& [index, turl] : pooled_starter_packs) {
    if (std::ranges::any_of(candidates, [&](const AgentCandidate& c) {
          return matches_[*c.starter_pack_index].destination_url ==
                 matches_[index].destination_url;
        })) {
      dropped_indices.push_back(index);
      continue;
    }
    const std::u16string& keyword = matches_[index].keyword;
    candidates.push_back(
        {keyword, index, nullptr, keyword == lower_input, get_score(*turl)});
  }
  for (const TemplateURL* turl : matching_extensions) {
    const std::u16string& keyword = turl->keyword();
    candidates.push_back({keyword, std::nullopt, turl, keyword == lower_input,
                          get_score(*turl)});
  }

  // Keep exact keyword matches ahead of longer prefixes, then rank by decayed
  // frecency score (all 0.0 when disabled or without prefs), breaking ties
  // alphabetically by `scoped_keyword` to match existing '@' menu behavior.
  std::ranges::sort(candidates,
                    [](const AgentCandidate& a, const AgentCandidate& b) {
                      if (a.is_exact != b.is_exact) {
                        return a.is_exact;
                      }
                      if (a.score != b.score) {
                        return a.score > b.score;
                      }
                      return a.scoped_keyword < b.scoped_keyword;
                    });
  const size_t count = std::min(candidates.size(), kMaxAgentSuggestions);
  for (size_t i = 0; i < count; ++i) {
    if (candidates[i].starter_pack_index.has_value()) {
      matches_[*candidates[i].starter_pack_index].relevance =
          kFeaturedAgentSearchRelevance - static_cast<int>(i);
    }
  }
  // Erase dropped starter pack matches in descending index order before
  // appending extension matches so recorded indices remain valid.
  for (size_t i = count; i < candidates.size(); ++i) {
    if (candidates[i].starter_pack_index.has_value()) {
      dropped_indices.push_back(*candidates[i].starter_pack_index);
    }
  }
  std::ranges::sort(dropped_indices, std::greater<>{});
  for (size_t index : dropped_indices) {
    matches_.erase(matches_.begin() + index);
  }
  for (size_t i = 0; i < count; ++i) {
    if (candidates[i].extension_turl) {
      AddFeaturedKeywordMatch(
          *candidates[i].extension_turl,
          omnibox::AutocompleteMatchType::kFeaturedAgentExtensionSearch,
          kFeaturedAgentSearchRelevance - static_cast<int>(i), lower_input);
    }
  }
}

void FeaturedSearchProvider::AddStarterPackMatch(
    const TemplateURL& template_url,
    const AutocompleteInput& input) {
  // The starter pack relevance score is currently ranked above
  // search-what-you-typed suggestion to avoid the keyword mode chip attaching
  // to the search suggestion instead of Builtin suggestions.
  // TODO(yoangela): This should be updated so the keyword chip only attaches to
  //  STARTER_PACK type suggestions rather than rely on out-scoring all other
  //  suggestions.
  AutocompleteMatch match(
      this,
      StarterPackRelevance(
          static_cast<template_url_starter_pack_data::StarterPackId>(
              template_url.starter_pack_id())),
      false, omnibox::AutocompleteMatchType::kStarterPack);

  const std::u16string destination_url =
      template_url_starter_pack_data::GetDestinationUrlForStarterPackId(
          static_cast<template_url_starter_pack_data::StarterPackId>(
              template_url.starter_pack_id()));
  match.fill_into_edit = template_url.keyword();
  if (match.fill_into_edit.starts_with(input.text())) {
    match.inline_autocompletion =
        match.fill_into_edit.substr(input.text().length());
  }
  match.destination_url = GURL(destination_url);
  match.transition = ui::PAGE_TRANSITION_GENERATED;
  SetStarterPackDescription(template_url, match);
  match.contents.clear();
  match.contents_class = {};
  match.allowed_to_be_default_match = false;
  match.keyword = template_url.keyword();
  matches_.push_back(match);
}

void FeaturedSearchProvider::AddIPHMatch(IphType iph_type,
                                         const std::u16string& iph_contents,
                                         const std::u16string& matched_term,
                                         const std::u16string& iph_link_text,
                                         const GURL& iph_link_url,
                                         int relevance,
                                         bool deletable) {
  CHECK(show_iph_matches_);
  AutocompleteMatch match(this, relevance, deletable,
                          omnibox::AutocompleteMatchType::kNullResultMessage);

  // Use this suggestion's contents field to display a message to the user that
  // cannot be acted upon.
  match.contents = iph_contents;
  CHECK_NE(iph_type, IphType::kNone);
  match.iph_type = iph_type;
  match.iph_link_text = iph_link_text;
  match.iph_link_url = iph_link_url;
  match.suggestion_group_id = omnibox::GROUP_ZERO_SUGGEST_IN_PRODUCT_HELP;
  match.RecordAdditionalInfo("iph type", IphTypeDebugString(iph_type));
  match.RecordAdditionalInfo("trailing iph link text", iph_link_text);
  match.RecordAdditionalInfo("trailing iph link url", iph_link_url.spec());

  // Bolds just the portion of the IPH string corresponding to `matched_terms`.
  // The rest of the string is dimmed.
  TermMatches term_matches =
      matched_term.empty() ? TermMatches()
                           : MatchTermInString(matched_term, match.contents, 0);
  match.contents_class = ClassifyTermMatches(
      term_matches, match.contents.size(), ACMatchClassification::MATCH,
      ACMatchClassification::DIM);

  matches_.push_back(match);
}

void FeaturedSearchProvider::AddFeaturedEnterpriseSearchMatch(
    const TemplateURL& template_url,
    const AutocompleteInput& input) {
  AddFeaturedKeywordMatch(
      template_url, omnibox::AutocompleteMatchType::kFeaturedEnterpriseSearch,
      kFeaturedEnterpriseSearchRelevance, base::i18n::ToLower(input.text()));
}

void FeaturedSearchProvider::AddFeaturedKeywordMatch(
    const TemplateURL& template_url,
    omnibox::AutocompleteMatchType type,
    int relevance,
    std::u16string_view lower_input) {
  AutocompleteMatch match(this, relevance, false, type);

  match.fill_into_edit = template_url.keyword();
  if (match.fill_into_edit.starts_with(lower_input)) {
    match.inline_autocompletion =
        match.fill_into_edit.substr(lower_input.length());
  }
  match.destination_url = GURL(template_url.url());
  match.transition = ui::PAGE_TRANSITION_GENERATED;
  std::u16string sanitized_display_keyword = template_url.keyword();
  base::i18n::SanitizeUserSuppliedString(&sanitized_display_keyword);
  SetKeywordDescription(IDS_OMNIBOX_INSTANT_KEYWORD_ASK_TEXT,
                        sanitized_display_keyword, template_url.short_name(),
                        match);
  match.contents.clear();
  match.contents_class = {};
  match.allowed_to_be_default_match = false;
  match.keyword = template_url.keyword();
  if (template_url.CreatedByEnterpriseSearchAggregatorPolicy()) {
    match.icon_url = template_url.favicon_url();
  }

  matches_.push_back(std::move(match));
}

bool FeaturedSearchProvider::ShouldShowIPH(IphType iph_type) const {
  PrefService* prefs = client_->GetPrefs();
  // Check the IPH hasn't been dismissed.
  if (!prefs || prefs->GetBoolean(GetIphDismissedPrefNameFor(iph_type))) {
    return false;
  }

  // The limit only applies once per session.
  if (iph_shown_in_omnibox_session_) {
    return true;
  }

  // Check the IPH hasn't reached its show limit. Check too many IPHs haven't
  // been shown this session; don't want to show 3 of type 1, then 3 of type 2
  // immediately after.
  size_t iph_shown_count =
      prefs->GetInteger(GetIphShownCountPrefNameFor(iph_type));
  return iph_shown_count < 3 && iph_shown_in_browser_session_count_ < 3;
}

bool FeaturedSearchProvider::ShouldShowGeminiIPHMatch() const {
  if (!client_->IsGeminiStarterPackEnabled() ||
      !OmniboxFieldTrial::IsStarterPackIPHEnabled() ||
      !ShouldShowIPH(IphType::kGemini)) {
    return false;
  }

  // The @gemini IPH should no longer be shown once a user has successfully
  // used @gemini.
  TemplateURL* gemini_turl = template_url_service_->FindStarterPackTemplateURL(
      template_url_starter_pack_data::StarterPackId::kGemini);
  if (gemini_turl && gemini_turl->usage_count() > 0) {
    return false;
  }

  return true;
}

void FeaturedSearchProvider::AddGeminiIPHMatch() {
  AddIPHMatch(
      IphType::kGemini,
      /*iph_contents=*/l10n_util::GetStringUTF16(IDS_OMNIBOX_GEMINI_IPH),
      /*matched_term=*/u"@gemini",
      /*iph_link_text=*/u"",
      /*iph_link_url=*/{},
      /*relevance=*/omnibox::kIPHZeroSuggestRelevance,
      /*deletable=*/true);
}

bool FeaturedSearchProvider::ShouldShowEnterpriseSearchAggregatorIPHMatch()
    const {
  // Conditions to show the IPH for Enterprise Search Aggregator:
  // - A featured search engine is created by enterprise search aggregator
  // policy.
  // - The user is not in incognito mode.
  // - The user has not deleted the IPH suggestion and we have not shown it more
  //   than the accepted limit during this session.
  // - The user has not successfully used the featured engine.
  TemplateURL* turl =
      template_url_service_->GetEnterpriseSearchAggregatorEngine();
  if (!turl || !IsEnterpriseSearchAggregatorTemplateURLEnabled(
                   *turl, client_->IsOffTheRecord())) {
    return false;
  }
  return ShouldShowIPH(IphType::kEnterpriseSearchAggregator) &&
         turl->usage_count() == 0;
}

void FeaturedSearchProvider::AddEnterpriseSearchAggregatorIPHMatch() {
  TemplateURL* turl =
      template_url_service_->GetEnterpriseSearchAggregatorEngine();
  AddIPHMatch(IphType::kEnterpriseSearchAggregator,
              /*iph_contents=*/
              l10n_util::GetStringFUTF16(
                  IDS_OMNIBOX_FEATURED_ENTERPRISE_SEARCH_AGGREGATOR_IPH,
                  turl->keyword(), turl->short_name()),
              /*matched_term=*/turl->keyword(),
              /*iph_link_text=*/u"",
              /*iph_link_url=*/{},
              /*relevance=*/omnibox::kIPHZeroSuggestRelevance,
              /*deletable=*/true);
}

bool FeaturedSearchProvider::ShouldShowFeaturedEnterpriseSiteSearchIPHMatch()
    const {
  // Conditions to show the IPH for featured Enterprise search:
  // - There is at least one active featured site search engine set by policy.
  // - The user has not deleted the IPH suggestion and we have not shown it more
  //   than the accepted limit during this session.
  // - The user has not successfully used at least one featured engine.
  TemplateURLService::TemplateURLVector featured_engines;
  for (TemplateURL* turl :
       template_url_service_->GetFeaturedEnterpriseSiteSearchEngines()) {
    if (turl->is_active() == TemplateURLData::ActiveStatus::kTrue) {
      featured_engines.push_back(turl);
    }
  }
  return !featured_engines.empty() &&
         ShouldShowIPH(IphType::kFeaturedEnterpriseSiteSearch) &&
         std::ranges::all_of(featured_engines, [](auto turl) {
           return turl->usage_count() == 0;
         });
}

void FeaturedSearchProvider::AddFeaturedEnterpriseSiteSearchIPHMatch() {
  std::vector<std::string> sites;
  for (const TemplateURL* turl :
       template_url_service_->GetFeaturedEnterpriseSiteSearchEngines()) {
    if (turl->is_active() == TemplateURLData::ActiveStatus::kTrue) {
      sites.push_back(url_formatter::StripWWW(GURL(turl->url()).GetHost()));
    }
  }
  std::ranges::sort(sites);
  AddIPHMatch(IphType::kFeaturedEnterpriseSiteSearch,
              /*iph_contents=*/
              l10n_util::GetStringFUTF16(
                  IDS_OMNIBOX_FEATURED_ENTERPRISE_SITE_SEARCH_IPH,
                  base::UTF8ToUTF16(base::JoinString(sites, ", "))),
              /*matched_term=*/u"",
              /*iph_link_text=*/u"",
              /*iph_link_url=*/{},
              /*relevance=*/omnibox::kIPHZeroSuggestRelevance,
              /*deletable=*/true);
}

bool FeaturedSearchProvider::ShouldShowHistoryScopePromoIphMatch() const {
  return !client_->IsOffTheRecord() &&
         ShouldShowIPH(IphType::kHistoryScopePromo);
}

void FeaturedSearchProvider::AddHistoryScopePromoIphMatch() {
  AddIPHMatch(IphType::kHistoryScopePromo,
              /*iph_contents=*/
              l10n_util::GetStringUTF16(IDS_OMNIBOX_HISTORY_SCOPE_PROMO_IPH),
              /*matched_term=*/u"@history",
              /*iph_link_text=*/u"",
              /*iph_link_url=*/{},
              /*relevance=*/omnibox::kIPHZeroSuggestRelevance,
              /*deletable=*/true);
}
