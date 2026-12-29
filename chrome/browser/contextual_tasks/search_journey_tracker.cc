// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/search_journey_tracker.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/functional/function_ref.h"
#include "base/i18n/case_conversion.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/notreached.h"
#include "base/numerics/byte_conversions.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "components/contextual_tasks/public/features.h"
#include "components/google/core/common/google_util.h"
#include "components/omnibox/browser/omnibox_text_util.h"
#include "components/search/search.h"
#include "components/search_engines/template_url.h"
#include "crypto/hash.h"
#include "crypto/hmac.h"
#include "crypto/random.h"
#include "net/base/url_util.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace contextual_tasks {

namespace {

// Added to Google searches whose query matches recently copied text. `1` means
// an exact match and `2` means a partial substring match.
constexpr char kCopyMatchParam[] = "ictfc";

// Upper bound on sliding-window HMAC-SHA256 hashes computed per partial-match
// lookup on the UI thread. Each window runs a one-shot HMAC-SHA256 (up to
// 1 KB of UTF-16 input at the hard cap), so 250 hashes keeps worst-case
// UI-thread work within a couple of milliseconds even on CPUs without SHA-NI,
// while still covering typical ASCII (word-boundary-filtered) and CJK queries
// (longest candidates first).
constexpr size_t kMaxPartialMatchWindowHashes = 250;

struct CopyMatchResult {
  // Mutually exclusive with `context_menu_record_index.has_value()`.
  SearchJourneyCopyMatchType type = SearchJourneyCopyMatchType::kNone;
  // Index in `ring_buffer` when the match is a context-menu search record.
  std::optional<size_t> context_menu_record_index;
  // `copy_length / query_length` as a percentage (`0..100`) when `type` is not
  // `kNone`.
  int ratio_percent = 0;
};

std::optional<std::u16string> NormalizeTextForJourneyMatch(
    std::u16string_view text) {
  // Upper bound on raw input length (in UTF-16 code units) normalized and
  // hashed on the UI thread for copy-match tracking. Oversized clipboard copies
  // (e.g., an entire page or log file) will not match a search query and are
  // skipped before `SanitizeTextForPaste()` or hashing.
  static constexpr size_t kMaxJourneyMatchTextLength = 4096;
  if (!IsABASearchJourneysEnabled() ||
      text.size() > kMaxJourneyMatchTextLength) {
    return std::nullopt;
  }
  std::u16string normalized = base::i18n::ToLower(base::CollapseWhitespace(
      omnibox::SanitizeTextForPaste(std::u16string(text)),
      /*trim_sequences_with_line_breaks=*/false));
  if (normalized.size() < GetABASearchJourneysMinQueryMatchLength()) {
    return std::nullopt;
  }
  return normalized;
}

uint64_t HashNormalizedText(
    base::span<const uint8_t, SearchJourneyTracker::kHashSaltSize> hash_salt,
    std::u16string_view normalized) {
  const std::array<uint8_t, crypto::hash::kSha256Size> digest =
      crypto::hmac::SignSha256(hash_salt, base::as_byte_span(normalized));
  return base::U64FromNativeEndian(base::span(digest).first<8>());
}

// Returns true if `[start, start + length)` does not split an ASCII
// alphanumeric token at either edge, leaving punctuation and non-ASCII scripts
// (such as CJK without spaces) unrestricted.
bool HasAsciiWordBoundary(std::u16string_view text,
                          size_t start,
                          size_t length) {
  CHECK_GT(length, 0u);
  CHECK_LE(start, text.size());
  CHECK_LE(length, text.size() - start);
  if (start > 0 && base::IsAsciiAlphaNumeric(text[start - 1]) &&
      base::IsAsciiAlphaNumeric(text[start])) {
    return false;
  }
  const size_t end = start + length;
  if (end < text.size() && base::IsAsciiAlphaNumeric(text[end - 1]) &&
      base::IsAsciiAlphaNumeric(text[end])) {
    return false;
  }
  return true;
}

struct CopyCandidate {
  size_t length = 0;
  uint64_t hash = 0;

  bool operator==(const CopyCandidate&) const = default;
};

// Returns deduplicated partial-match candidates from `ring_buffer` matching
// `is_eligible` whose ratio against `query_length` meets `min_ratio_percent`,
// sorted by length descending (then hash ascending).
std::vector<CopyCandidate> CollectPartialCopyCandidates(
    const std::deque<CopyRecord>& ring_buffer,
    size_t query_length,
    int min_ratio_percent,
    base::FunctionRef<bool(const CopyRecord&)> is_eligible) {
  CHECK_GT(min_ratio_percent, 0);
  std::vector<CopyCandidate> candidates;
  for (const CopyRecord& record : ring_buffer) {
    if (!is_eligible(record)) {
      continue;
    }
    const size_t copy_len = record.normalized_length;
    if (uint64_t{copy_len} * 100 <
        uint64_t{query_length} * static_cast<uint64_t>(min_ratio_percent)) {
      continue;
    }
    candidates.push_back(
        {.length = copy_len, .hash = record.normalized_query_hash});
  }
  std::ranges::sort(
      candidates, [](const CopyCandidate& a, const CopyCandidate& b) {
        return a.length != b.length ? a.length > b.length : a.hash < b.hash;
      });
  const auto duplicates = std::ranges::unique(candidates);
  candidates.erase(duplicates.begin(), duplicates.end());
  return candidates;
}

// Returns true if any `copy_len`-length window in `query_view` on non-splitting
// ASCII word boundaries matches a candidate hash in `group`. Decrements
// `*remaining_hashes` for each hashed window and stops early once it hits `0`.
bool MatchesAnyWindow(
    std::u16string_view query_view,
    size_t copy_len,
    base::span<const CopyCandidate> group,
    base::span<const uint8_t, SearchJourneyTracker::kHashSaltSize> hash_salt,
    size_t* remaining_hashes) {
  CHECK_GT(copy_len, 0u);
  CHECK_LE(copy_len, query_view.size());
  CHECK(remaining_hashes);
  const size_t max_start = query_view.size() - copy_len;
  for (size_t pos = 0; pos <= max_start && *remaining_hashes > 0; ++pos) {
    // `NormalizeTextForJourneyMatch()` trims leading and trailing whitespace
    // and collapses internal runs to `u' '`, so space-edged windows can never
    // match a stored `CopyRecord`.
    if (query_view[pos] == u' ' || query_view[pos + copy_len - 1] == u' ' ||
        !HasAsciiWordBoundary(query_view, pos, copy_len)) {
      continue;
    }
    --(*remaining_hashes);
    const uint64_t window_hash =
        HashNormalizedText(hash_salt, query_view.substr(pos, copy_len));
    if (std::ranges::any_of(group, [window_hash](const CopyCandidate& c) {
          return c.hash == window_hash;
        })) {
      return true;
    }
  }
  return false;
}

// Checks whether any clipboard-copy record in `ring_buffer` matching
// `predicate` appears verbatim as a substring of `query_view` (without
// splitting ASCII alphanumeric words) while meeting the configured minimum
// character ratio and query length cap. Returns the longest match (highest
// ratio) when multiple records match, stopping after at most
// `kMaxPartialMatchWindowHashes` window hashes. Context-menu search records are
// excluded.
CopyMatchResult FindPartialCopyMatch(
    const std::deque<CopyRecord>& ring_buffer,
    base::span<const uint8_t, SearchJourneyTracker::kHashSaltSize> hash_salt,
    std::u16string_view query_view,
    base::FunctionRef<bool(const CopyRecord&)> predicate) {
  const auto is_eligible = [&](const CopyRecord& record) {
    return !record.is_context_menu_search && predicate(record) &&
           record.normalized_length > 0 &&
           record.normalized_length < query_view.size();
  };
  // Skip feature-param lookups when no clipboard copy is strictly shorter than
  // `query_view`.
  if (std::ranges::none_of(ring_buffer, is_eligible)) {
    return {};
  }
  if (!IsABASearchJourneysPartialCopyMatchEnabled()) {
    return {};
  }
  const size_t max_query_length =
      GetABASearchJourneysPartialCopyMatchMaxQueryLength();
  if (max_query_length == 0 || query_view.size() > max_query_length) {
    return {};
  }
  const int min_ratio_percent =
      GetABASearchJourneysPartialCopyMatchMinRatioPercent();
  if (min_ratio_percent >= 100) {
    return {};
  }

  // Candidates are sorted by length descending (then hash ascending) and
  // deduplicated, so each `(pos, copy_len)` window is hashed at most once and
  // the first match returned is guaranteed to be the longest.
  const std::vector<CopyCandidate> candidates = CollectPartialCopyCandidates(
      ring_buffer, query_view.size(), min_ratio_percent, is_eligible);
  size_t remaining_hashes = kMaxPartialMatchWindowHashes;
  for (size_t i = 0; i < candidates.size() && remaining_hashes > 0;) {
    const size_t copy_len = candidates[i].length;
    size_t group_end = i + 1;
    while (group_end < candidates.size() &&
           candidates[group_end].length == copy_len) {
      ++group_end;
    }
    const base::span<const CopyCandidate> group =
        base::span(candidates).subspan(i, group_end - i);
    if (MatchesAnyWindow(query_view, copy_len, group, hash_salt,
                         &remaining_hashes)) {
      return {.type = SearchJourneyCopyMatchType::kPartial,
              .ratio_percent = base::checked_cast<int>(
                  (uint64_t{copy_len} * 100) / query_view.size())};
    }
    i = group_end;
  }
  return {};
}

// Matches `search_terms` against records in `ring_buffer` matching `predicate`.
// Exact matches are checked first (most recent first), falling back to
// `FindPartialCopyMatch()` (clipboard copies only) when enabled.
CopyMatchResult FindMatchingCopy(
    const std::deque<CopyRecord>& ring_buffer,
    base::span<const uint8_t, SearchJourneyTracker::kHashSaltSize> hash_salt,
    std::u16string_view search_terms,
    base::FunctionRef<bool(const CopyRecord&)> predicate) {
  if (std::ranges::none_of(ring_buffer, predicate)) {
    return {};
  }
  std::optional<std::u16string> normalized =
      NormalizeTextForJourneyMatch(search_terms);
  if (!normalized.has_value()) {
    return {};
  }
  const std::u16string_view query_view(*normalized);
  const uint64_t query_hash = HashNormalizedText(hash_salt, query_view);

  for (size_t i = ring_buffer.size(); i > 0; --i) {
    const CopyRecord& record = ring_buffer[i - 1];
    if (predicate(record) && record.normalized_length == query_view.size() &&
        record.normalized_query_hash == query_hash) {
      if (record.is_context_menu_search) {
        return {.context_menu_record_index = i - 1};
      }
      return {.type = SearchJourneyCopyMatchType::kExact, .ratio_percent = 100};
    }
  }

  return FindPartialCopyMatch(ring_buffer, hash_salt, query_view, predicate);
}

size_t CountWords(std::u16string_view text) {
  return base::SplitStringPiece(text, base::kWhitespaceUTF16,
                                base::TRIM_WHITESPACE,
                                base::SPLIT_WANT_NONEMPTY)
      .size();
}

void PauseSearchDwell(JourneyState& journey, base::TimeTicks now) {
  if (!journey.search_tab_active_since.has_value()) {
    return;
  }
  journey.search_dwell_time +=
      std::max(base::TimeDelta(), now - *journey.search_tab_active_since);
  journey.search_tab_active_since.reset();
}

base::TimeDelta GetSearchDwellTime(const JourneyState& journey,
                                   base::TimeTicks now) {
  if (!journey.search_tab_active_since.has_value()) {
    return journey.search_dwell_time;
  }
  return journey.search_dwell_time +
         std::max(base::TimeDelta(), now - *journey.search_tab_active_since);
}

void RecordCueSliceMetrics(std::string_view interaction,
                           const JourneyState& journey) {
  const std::string prefix =
      base::StrCat({"ContextualTasks.SearchJourney.Cue.", interaction, "."});
  base::UmaHistogramEnumeration(base::StrCat({prefix, "CopyMatchType"}),
                                journey.copy_match_type);
  base::UmaHistogramBoolean(base::StrCat({prefix, "ContextMenuSearch"}),
                            journey.is_context_menu_search);
  base::UmaHistogramBoolean(base::StrCat({prefix, "SearchTabClosed"}),
                            journey.search_tab_closed);
  base::UmaHistogramCounts100(
      base::StrCat({prefix, "WordCount"}),
      base::saturated_cast<int>(CountWords(journey.search_terms)));
  base::UmaHistogramLongTimes(
      base::StrCat({prefix, "SearchDwellTime"}),
      base::TimeTicks::Now() - journey.search_committed_time);
  if (journey.query_hints.empty()) {
    base::UmaHistogramEnumeration(base::StrCat({prefix, "QueryHint"}),
                                  AimPromoQueryHint::kNone);
  } else {
    for (AimPromoQueryHint hint : journey.query_hints) {
      base::UmaHistogramEnumeration(base::StrCat({prefix, "QueryHint"}), hint);
    }
  }
}

// Returns the `.{JourneyType}` suffix for `ContextualTasks.SearchJourney.*`
// histograms for journeys labeled with `hint`.
std::string_view GetQueryHintJourneyType(AimPromoQueryHint hint) {
  switch (hint) {
    case AimPromoQueryHint::kNone:
      return ".NoQueryHint";
    case AimPromoQueryHint::kEduHomework:
      return ".EduHomework";
    case AimPromoQueryHint::kEduConceptual:
      return ".EduConceptual";
    case AimPromoQueryHint::kHowToWebApp:
      return ".HowToWebApp";
  }
  NOTREACHED();
}

SearchJourneyCueOutcome GetCueOutcome(const JourneyState& journey,
                                      SearchJourneyEndReason reason) {
  if (!journey.cue_shown) {
    return SearchJourneyCueOutcome::kNoCue;
  }
  const bool anchored = journey.cue_shown_as_anchored_message;
  switch (reason) {
    case SearchJourneyEndReason::kRestored:
      if (!anchored) {
        return SearchJourneyCueOutcome::kChipClicked;
      }
      return journey.cue_chip_clicked
                 ? SearchJourneyCueOutcome::kAnchoredMessageCollapsedThenClicked
                 : SearchJourneyCueOutcome::kAnchoredMessageClicked;
    case SearchJourneyEndReason::kCueDismissed:
      return anchored ? SearchJourneyCueOutcome::kAnchoredMessageDismissed
                      : SearchJourneyCueOutcome::kChipDismissed;
    case SearchJourneyEndReason::kCueSettingsOpened:
      return anchored ? SearchJourneyCueOutcome::kAnchoredMessageSettingsOpened
                      : SearchJourneyCueOutcome::kChipSettingsOpened;
    case SearchJourneyEndReason::kExpired:
    case SearchJourneyEndReason::kSourceTabNavigated:
    case SearchJourneyEndReason::kSourceTabClosed:
    case SearchJourneyEndReason::kReplacedByNewSearch:
    case SearchJourneyEndReason::kIntermediateTab:
    case SearchJourneyEndReason::kStateCleared:
      return anchored ? SearchJourneyCueOutcome::kAnchoredMessageIgnored
                      : SearchJourneyCueOutcome::kChipIgnored;
  }
  NOTREACHED();
}

// Records per-slice actions for each journey type that applies to `journey`
// followed by `ContextualTasks.SearchJourney.Restored` (emitting slices first
// preserves `Restored`'s immediate successor in UMA user action sequences).
void RecordRestoredActions(const JourneyState& journey) {
  switch (journey.copy_match_type) {
    case SearchJourneyCopyMatchType::kNone:
      break;
    case SearchJourneyCopyMatchType::kExact:
      base::RecordAction(base::UserMetricsAction(
          "ContextualTasks.SearchJourney.Restored.CopyMatch2"));
      break;
    case SearchJourneyCopyMatchType::kPartial:
      base::RecordAction(base::UserMetricsAction(
          "ContextualTasks.SearchJourney.Restored.PartialCopyMatch"));
      break;
  }
  if (journey.is_context_menu_search) {
    base::RecordAction(base::UserMetricsAction(
        "ContextualTasks.SearchJourney.Restored.ContextMenuSearch"));
  }
  if (journey.query_hints.empty()) {
    base::RecordAction(base::UserMetricsAction(
        "ContextualTasks.SearchJourney.Restored.NoQueryHint"));
  } else {
    for (AimPromoQueryHint hint : journey.query_hints) {
      switch (hint) {
        case AimPromoQueryHint::kNone:
          NOTREACHED();
        case AimPromoQueryHint::kEduHomework:
          base::RecordAction(base::UserMetricsAction(
              "ContextualTasks.SearchJourney.Restored.EduHomework"));
          break;
        case AimPromoQueryHint::kEduConceptual:
          base::RecordAction(base::UserMetricsAction(
              "ContextualTasks.SearchJourney.Restored.EduConceptual"));
          break;
        case AimPromoQueryHint::kHowToWebApp:
          base::RecordAction(base::UserMetricsAction(
              "ContextualTasks.SearchJourney.Restored.HowToWebApp"));
          break;
      }
    }
  }
  base::RecordAction(
      base::UserMetricsAction("ContextualTasks.SearchJourney.Restored"));
}

// Records `value` to `base_name` and to `base_name.{JourneyType}` for each
// journey type that applies to `journey`. Query-hint slices (including
// `NoQueryHint`) are only recorded once `promo_params` have arrived from the
// search results page, since query hints are populated alongside them.
template <typename Enum>
void RecordByJourneyType(std::string_view base_name,
                         const JourneyState& journey,
                         Enum value) {
  base::UmaHistogramEnumeration(base_name, value);
  switch (journey.copy_match_type) {
    case SearchJourneyCopyMatchType::kNone:
      break;
    case SearchJourneyCopyMatchType::kExact:
      base::UmaHistogramEnumeration(base::StrCat({base_name, ".CopyMatch2"}),
                                    value);
      break;
    case SearchJourneyCopyMatchType::kPartial:
      base::UmaHistogramEnumeration(
          base::StrCat({base_name, ".PartialCopyMatch"}), value);
      break;
  }
  if (journey.is_context_menu_search) {
    base::UmaHistogramEnumeration(
        base::StrCat({base_name, ".ContextMenuSearch"}), value);
  }
  if (!journey.promo_params.has_value()) {
    return;
  }
  if (journey.query_hints.empty()) {
    base::UmaHistogramEnumeration(
        base::StrCat(
            {base_name, GetQueryHintJourneyType(AimPromoQueryHint::kNone)}),
        value);
  } else {
    for (AimPromoQueryHint hint : journey.query_hints) {
      base::UmaHistogramEnumeration(
          base::StrCat({base_name, GetQueryHintJourneyType(hint)}), value);
    }
  }
}

// Records why `journey` ended and, if its cue was eligible, what happened to
// the cue, sliced by each journey type that applies.
void RecordJourneyEnd(const JourneyState& journey,
                      SearchJourneyEndReason reason) {
  RecordByJourneyType("ContextualTasks.SearchJourney.EndReason", journey,
                      reason);
  if (!journey.eligible_recorded) {
    return;
  }
  RecordByJourneyType("ContextualTasks.SearchJourney.CueOutcome", journey,
                      GetCueOutcome(journey, reason));
}

}  // namespace

AimPromoParams::AimPromoParams() = default;
AimPromoParams::AimPromoParams(const AimPromoParams&) = default;
AimPromoParams& AimPromoParams::operator=(const AimPromoParams&) = default;
AimPromoParams::AimPromoParams(AimPromoParams&&) = default;
AimPromoParams& AimPromoParams::operator=(AimPromoParams&&) = default;
AimPromoParams::~AimPromoParams() = default;

JourneyState::JourneyState() = default;
JourneyState::JourneyState(const JourneyState&) = default;
JourneyState& JourneyState::operator=(const JourneyState&) = default;
JourneyState::JourneyState(JourneyState&&) = default;
JourneyState& JourneyState::operator=(JourneyState&&) = default;
JourneyState::~JourneyState() = default;

SearchJourneyTracker::SearchJourneyTracker(
    TemplateURLService* template_url_service)
    : template_url_service_(template_url_service),
      hash_salt_(crypto::RandBytesAsArray<kHashSaltSize>()) {
  if (template_url_service_) {
    template_url_service_observation_.Observe(template_url_service_);
  }
}

SearchJourneyTracker::~SearchJourneyTracker() = default;

void SearchJourneyTracker::Shutdown() {
  template_url_service_observation_.Reset();
  template_url_service_ = nullptr;
  ClearState();
}

void SearchJourneyTracker::OnTemplateURLServiceChanged() {
  if (!search::DefaultSearchProviderIsGoogle(template_url_service_)) {
    ClearState();
  }
}

void SearchJourneyTracker::OnTemplateURLServiceShuttingDown() {
  template_url_service_observation_.Reset();
  template_url_service_ = nullptr;
  ClearState();
}

std::optional<uint64_t>
SearchJourneyTracker::NormalizeForJourneyMatchForTesting(
    std::u16string_view text) const {
  std::optional<std::u16string> normalized = NormalizeTextForJourneyMatch(text);
  if (!normalized.has_value()) {
    return std::nullopt;
  }
  return HashNormalizedText(hash_salt_, *normalized);
}

void SearchJourneyTracker::OnCopyRecorded(SessionID source_tab_id,
                                          int source_nav_entry_id,
                                          std::u16string_view copied_text) {
  RecordCopy(source_tab_id, source_nav_entry_id, copied_text,
             /*is_context_menu_search=*/false);
}

void SearchJourneyTracker::OnContextMenuSearchRecorded(
    SessionID source_tab_id,
    int source_nav_entry_id,
    std::u16string_view selected_text) {
  RecordCopy(source_tab_id, source_nav_entry_id, selected_text,
             /*is_context_menu_search=*/true);
}

void SearchJourneyTracker::OnTabDeactivated(SessionID tab_id,
                                            int nav_entry_id,
                                            const GURL& url,
                                            SessionID opener_tab_id) {
  const base::TimeTicks now = base::TimeTicks::Now();
  if (active_tab_id_ == tab_id) {
    active_tab_id_ = SessionID::InvalidValue();
  }
  if (tab_id.is_valid()) {
    for (auto& [source_tab_id, journey] : active_journeys_) {
      if (journey.search_tab_id == tab_id) {
        PauseSearchDwell(journey, now);
      }
    }
  }
  if (!search::DefaultSearchProviderIsGoogle(template_url_service_) ||
      !tab_id.is_valid()) {
    return;
  }
  if (!url.SchemeIs(url::kHttpsScheme) || google_util::IsGoogleSearchUrl(url)) {
    // The user left `tab_id` from a page that can't be Tab A.
    if (source_tab_ && source_tab_->tab_id == tab_id) {
      source_tab_.reset();
    }
    return;
  }
  source_tab_ = SourceTab{.tab_id = tab_id,
                          .nav_entry_id = nav_entry_id,
                          .opener_tab_id = opener_tab_id,
                          .left_time = now};
}

bool SearchJourneyTracker::OnTabActivated(SessionID tab_id, int nav_entry_id) {
  if (!tab_id.is_valid()) {
    return false;
  }
  const base::TimeTicks now = base::TimeTicks::Now();
  active_tab_id_ = tab_id;

  EvictExpiredRecords();

  const bool allow_intermediate_tabs =
      ShouldAllowABASearchJourneysIntermediateTabs();
  bool returned = false;
  EraseJourneysIf([&](SessionID source_tab_id, const JourneyState& journey)
                      -> std::optional<SearchJourneyEndReason> {
    if (source_tab_id == tab_id) {
      // Only a return to the page the user left counts.
      if (journey.source_nav_entry_id != nav_entry_id) {
        return SearchJourneyEndReason::kSourceTabNavigated;
      }
      // Don't re-record a return once the cue has already shown.
      if (!journey.cue_shown) {
        returned = true;
      }
      return std::nullopt;
    }
    // Once the cue has shown on Tab A, the A -> B -> A return already happened,
    // so switching to another tab shouldn't drop the journey while the cue
    // stays visible.
    if (journey.search_tab_id == tab_id || journey.cue_shown ||
        allow_intermediate_tabs) {
      return std::nullopt;
    }
    // Any other tab is an intermediate tab, as in A -> B -> C -> A.
    return SearchJourneyEndReason::kIntermediateTab;
  });
  for (auto& [source_tab_id, journey] : active_journeys_) {
    if (journey.search_tab_id == tab_id && !journey.search_tab_closed) {
      if (!journey.search_tab_active_since.has_value()) {
        journey.search_tab_active_since = now;
      }
    } else {
      PauseSearchDwell(journey, now);
    }
  }
  if (returned) {
    base::RecordAction(base::UserMetricsAction(
        "ContextualTasks.SearchJourney.ReturnedToSourceTab"));
  }
  return returned;
}

std::u16string SearchJourneyTracker::GetSearchTerms(const GURL& url) const {
  if (!template_url_service_ || !google_util::IsGoogleSearchUrl(url)) {
    return std::u16string();
  }
  const TemplateURL* default_provider =
      template_url_service_->GetDefaultSearchProvider();
  std::u16string search_terms;
  if (!default_provider ||
      !default_provider->ExtractSearchTermsFromURL(
          url, template_url_service_->search_terms_data(), &search_terms)) {
    return std::u16string();
  }
  return search_terms;
}

GURL SearchJourneyTracker::MaybeAppendCopyMatchParam(const GURL& url) {
  if (!search::DefaultSearchProviderIsGoogle(template_url_service_)) {
    return url;
  }
  const std::u16string search_terms = GetSearchTerms(url);
  if (search_terms.empty()) {
    return url;
  }

  EvictExpiredRecords();
  const CopyMatchResult match = FindMatchingCopy(
      ring_buffer_, hash_salt_, search_terms,
      [](const CopyRecord& record) { return !record.is_context_menu_search; });
  switch (match.type) {
    case SearchJourneyCopyMatchType::kNone:
      return url;
    case SearchJourneyCopyMatchType::kExact:
      return net::AppendOrReplaceQueryParameter(url, kCopyMatchParam, "1");
    case SearchJourneyCopyMatchType::kPartial:
      return net::AppendOrReplaceQueryParameter(url, kCopyMatchParam, "2");
  }
  NOTREACHED();
}

void SearchJourneyTracker::OnSearchNavigationCommitted(
    SessionID search_tab_id,
    std::u16string_view search_terms) {
  if (!search::DefaultSearchProviderIsGoogle(template_url_service_) ||
      !search_tab_id.is_valid() || search_terms.empty()) {
    return;
  }

  EvictExpiredRecords();

  // A commit for the query the tab's journey is already for, such as a
  // same-document navigation or a reload, isn't a new search.
  if (std::ranges::any_of(active_journeys_, [&](const auto& pair) {
        return pair.second.search_tab_id == search_tab_id &&
               pair.second.search_terms == search_terms;
      })) {
    return;
  }

  // A new search in Tab B replaces the journey tied to its previous search.
  EraseJourneysIf([&](SessionID, const JourneyState& journey)
                      -> std::optional<SearchJourneyEndReason> {
    return journey.search_tab_id == search_tab_id
               ? std::make_optional(
                     SearchJourneyEndReason::kReplacedByNewSearch)
               : std::nullopt;
  });

  // Only a search in the tab the user is looking at, after they left a
  // candidate Tab A, starts a journey. A tab opened from Tab B is never Tab A,
  // so opening a search result never counts as a return.
  if (search_tab_id != active_tab_id_ || !source_tab_ ||
      source_tab_->tab_id == search_tab_id ||
      source_tab_->opener_tab_id == search_tab_id) {
    return;
  }

  JourneyState journey;
  journey.source_nav_entry_id = source_tab_->nav_entry_id;
  journey.search_tab_id = search_tab_id;
  journey.search_terms = std::u16string(search_terms);
  const base::TimeTicks now = base::TimeTicks::Now();
  journey.search_committed_time = now;
  journey.search_tab_active_since = now;
  const SessionID source_tab_id = source_tab_->tab_id;
  const int source_nav_entry_id = source_tab_->nav_entry_id;
  const CopyMatchResult match = FindMatchingCopy(
      ring_buffer_, hash_salt_, search_terms,
      [source_tab_id, source_nav_entry_id](const CopyRecord& record) {
        return record.source_tab_id == source_tab_id &&
               (!record.is_context_menu_search ||
                record.source_nav_entry_id == source_nav_entry_id);
      });
  journey.copy_match_type = match.type;
  journey.is_context_menu_search = match.context_menu_record_index.has_value();
  if (match.context_menu_record_index.has_value()) {
    // Consume the one-shot context-menu record so a later omnibox/realbox
    // search for the same query (which receives `ictfc` from an earlier
    // clipboard copy) isn't mislabeled as a context-menu search. Known
    // limitation: context-menu searches that never arm a journey (e.g., opened
    // in the background or aborted before commit) remain in `ring_buffer_`
    // until `source_tab_id` navigates away or TTL; a follow-up can key directly
    // off `chrome_navigation_initiator::kContextMenuSearch` instead.
    CHECK_LT(*match.context_menu_record_index, ring_buffer_.size());
    ring_buffer_.erase(
        ring_buffer_.begin() +
        base::checked_cast<std::ptrdiff_t>(*match.context_menu_record_index));
  } else if (match.type == SearchJourneyCopyMatchType::kPartial) {
    base::UmaHistogramPercentage(
        "ContextualTasks.SearchJourney.PartialCopyMatchRatio",
        match.ratio_percent);
  }
  // A new journey for Tab A replaces its earlier one, as in A -> B -> A -> C.
  EraseJourney(source_tab_->tab_id,
               SearchJourneyEndReason::kReplacedByNewSearch);
  active_journeys_.emplace(source_tab_->tab_id, std::move(journey));
  base::RecordAction(
      base::UserMetricsAction("ContextualTasks.SearchJourney.Armed"));
}

bool SearchJourneyTracker::OnAimPromoParamsReceived(
    SessionID search_tab_id,
    std::u16string_view search_terms,
    AimPromoParams params,
    AimPromoQueryHints query_hints) {
  if (!search_tab_id.is_valid() || params.mstk.empty()) {
    return false;
  }

  EvictExpiredRecords();

  for (auto& [source_tab_id, journey] : active_journeys_) {
    if (journey.search_tab_id == search_tab_id && !journey.search_tab_closed &&
        journey.search_terms == search_terms) {
      journey.promo_params = std::move(params);
      journey.query_hints = query_hints;
      base::RecordAction(base::UserMetricsAction(
          "ContextualTasks.SearchJourney.PromoParamsReceived"));
      return true;
    }
  }
  return false;
}

const JourneyState* SearchJourneyTracker::GetRestorableJourney(
    SessionID source_tab_id,
    int nav_entry_id) const {
  auto it = active_journeys_.find(source_tab_id);
  if (it == active_journeys_.end()) {
    return nullptr;
  }
  const JourneyState& journey = it->second;
  const base::TimeTicks now = base::TimeTicks::Now();
  if (now - journey.search_committed_time > GetABASearchJourneysTtl() ||
      journey.source_nav_entry_id != nav_entry_id ||
      !journey.promo_params.has_value()) {
    return nullptr;
  }
  if (journey.search_tab_closed && !journey.cue_shown &&
      ShouldSuppressABASearchJourneysWhenSearchTabClosed()) {
    return nullptr;
  }
  const base::TimeDelta min_search_dwell_time =
      GetABASearchJourneysMinSearchDwellTime();
  if (min_search_dwell_time.is_positive() &&
      GetSearchDwellTime(journey, now) < min_search_dwell_time) {
    return nullptr;
  }
  const size_t min_words_without_hint =
      GetABASearchJourneysMinWordsWithoutHint();
  if (min_words_without_hint > 0 && journey.query_hints.empty() &&
      CountWords(journey.search_terms) < min_words_without_hint) {
    return nullptr;
  }
  return &journey;
}

void SearchJourneyTracker::OnJourneyRestored(SessionID source_tab_id) {
  auto it = active_journeys_.find(source_tab_id);
  if (it == active_journeys_.end()) {
    return;
  }
  if (it->second.cue_shown) {
    base::RecordAction(
        base::UserMetricsAction("ContextualTasks.SearchJourney.Cue.Clicked"));
    RecordCueSliceMetrics("Clicked", it->second);
  }
  RecordRestoredActions(it->second);
  EraseJourney(source_tab_id, SearchJourneyEndReason::kRestored);
}

void SearchJourneyTracker::OnJourneyCueEligible(SessionID source_tab_id) {
  auto it = active_journeys_.find(source_tab_id);
  if (it != active_journeys_.end() && !it->second.eligible_recorded) {
    it->second.eligible_recorded = true;
    base::RecordAction(
        base::UserMetricsAction("ContextualTasks.SearchJourney.Eligible"));
    RecordCueSliceMetrics("Eligible", it->second);
  }
}

void SearchJourneyTracker::OnJourneyCueShown(SessionID source_tab_id,
                                             bool is_anchored_message) {
  auto it = active_journeys_.find(source_tab_id);
  if (it != active_journeys_.end() && !it->second.cue_shown) {
    it->second.cue_shown = true;
    it->second.cue_shown_as_anchored_message = is_anchored_message;
    base::RecordAction(
        base::UserMetricsAction("ContextualTasks.SearchJourney.Cue.Shown"));
    base::RecordAction(
        is_anchored_message
            ? base::UserMetricsAction(
                  "ContextualTasks.SearchJourney.Cue.Shown.AnchoredMessage")
            : base::UserMetricsAction(
                  "ContextualTasks.SearchJourney.Cue.Shown.Chip"));
    RecordCueSliceMetrics("Shown", it->second);
  }
}

void SearchJourneyTracker::OnJourneyCueChipClicked(SessionID source_tab_id) {
  auto it = active_journeys_.find(source_tab_id);
  if (it == active_journeys_.end() || !it->second.cue_shown) {
    return;
  }
  it->second.cue_chip_clicked = true;
  base::RecordAction(
      base::UserMetricsAction("ContextualTasks.SearchJourney.Cue.ChipClicked"));
}

void SearchJourneyTracker::OnJourneyCueDismissed(SessionID source_tab_id) {
  auto it = active_journeys_.find(source_tab_id);
  if (it == active_journeys_.end() || !it->second.cue_shown) {
    return;
  }
  RecordCueSliceMetrics("Dismissed", it->second);
  RecordJourneyEnd(it->second, SearchJourneyEndReason::kCueDismissed);
  active_journeys_.erase(it);
}

void SearchJourneyTracker::OnJourneyCueSuggestionsSettingsOpened(
    SessionID source_tab_id) {
  auto it = active_journeys_.find(source_tab_id);
  if (it == active_journeys_.end() || !it->second.cue_shown) {
    return;
  }
  RecordCueSliceMetrics("SettingsOpened", it->second);
  RecordJourneyEnd(it->second, SearchJourneyEndReason::kCueSettingsOpened);
  active_journeys_.erase(it);
}

void SearchJourneyTracker::OnSourceTabNavigated(SessionID source_tab_id,
                                                int nav_entry_id) {
  if (!source_tab_id.is_valid()) {
    return;
  }
  // Journeys past their TTL are recorded as expired rather than navigated.
  EvictExpiredRecords();
  // Drop stale context-menu records from other entries on `source_tab_id` so
  // they don't occupy `ring_buffer_` until TTL or re-match after navigating
  // back. Keep records matching `source_tab_` while `source_tab_id` is inactive
  // so a background navigation doesn't drop the label for an in-flight
  // context-menu search.
  const std::optional<int> pending_source_nav_entry_id =
      (source_tab_ && active_tab_id_ != source_tab_id &&
       source_tab_->tab_id == source_tab_id)
          ? std::make_optional(source_tab_->nav_entry_id)
          : std::nullopt;
  std::erase_if(
      ring_buffer_, [source_tab_id, nav_entry_id,
                     pending_source_nav_entry_id](const CopyRecord& record) {
        return record.is_context_menu_search &&
               record.source_tab_id == source_tab_id &&
               record.source_nav_entry_id != nav_entry_id &&
               record.source_nav_entry_id != pending_source_nav_entry_id;
      });
  if (auto it = active_journeys_.find(source_tab_id);
      it != active_journeys_.end() &&
      it->second.source_nav_entry_id != nav_entry_id) {
    EraseJourney(source_tab_id, SearchJourneyEndReason::kSourceTabNavigated);
  }
}

void SearchJourneyTracker::OnTabDestroyed(SessionID tab_id) {
  // Journeys past their TTL are recorded as expired rather than closed.
  EvictExpiredRecords();
  const base::TimeTicks now = base::TimeTicks::Now();
  std::erase_if(ring_buffer_, [tab_id](const CopyRecord& record) {
    return record.source_tab_id == tab_id;
  });
  EraseJourney(tab_id, SearchJourneyEndReason::kSourceTabClosed);
  for (auto& [source_tab_id, journey] : active_journeys_) {
    if (journey.search_tab_id == tab_id) {
      PauseSearchDwell(journey, now);
      journey.search_tab_closed = true;
    }
  }
  if (source_tab_ && source_tab_->tab_id == tab_id) {
    source_tab_.reset();
  }
  if (active_tab_id_ == tab_id) {
    active_tab_id_ = SessionID::InvalidValue();
  }
}

base::CallbackListSubscription
SearchJourneyTracker::RegisterJourneyEndedCallback(
    base::RepeatingCallback<void(SessionID)> callback) {
  return journey_ended_callbacks_.Add(std::move(callback));
}

void SearchJourneyTracker::SetSearchCommittedTimeForTesting(
    SessionID source_tab_id,
    base::TimeTicks time) {
  if (auto it = active_journeys_.find(source_tab_id);
      it != active_journeys_.end()) {
    if (it->second.search_tab_active_since ==
        it->second.search_committed_time) {
      it->second.search_tab_active_since = time;
    }
    it->second.search_committed_time = time;
  }
}

void SearchJourneyTracker::ClearState() {
  // Journeys past their TTL are recorded as expired rather than cleared.
  EvictExpiredRecords();
  EraseJourneysIf(
      [](SessionID,
         const JourneyState&) -> std::optional<SearchJourneyEndReason> {
        return SearchJourneyEndReason::kStateCleared;
      });
  ring_buffer_.clear();
  source_tab_.reset();
  crypto::RandBytes(hash_salt_);
}

void SearchJourneyTracker::EvictExpiredRecords() {
  const base::TimeTicks now = base::TimeTicks::Now();
  const base::TimeDelta ttl = GetABASearchJourneysTtl();
  while (!ring_buffer_.empty() && now - ring_buffer_.front().timestamp > ttl) {
    ring_buffer_.pop_front();
  }
  if (source_tab_ && now - source_tab_->left_time > ttl) {
    source_tab_.reset();
  }
  EraseJourneysIf([now, ttl](SessionID, const JourneyState& journey)
                      -> std::optional<SearchJourneyEndReason> {
    return now - journey.search_committed_time > ttl
               ? std::make_optional(SearchJourneyEndReason::kExpired)
               : std::nullopt;
  });
}

void SearchJourneyTracker::EraseJourney(SessionID source_tab_id,
                                        SearchJourneyEndReason reason) {
  auto it = active_journeys_.find(source_tab_id);
  if (it == active_journeys_.end()) {
    return;
  }
  RecordJourneyEnd(it->second, reason);
  active_journeys_.erase(it);
  journey_ended_callbacks_.Notify(source_tab_id);
}

void SearchJourneyTracker::EraseJourneysIf(
    base::FunctionRef<
        std::optional<SearchJourneyEndReason>(SessionID, const JourneyState&)>
        predicate) {
  std::vector<SessionID> ended_source_tabs;
  std::erase_if(active_journeys_, [&](const auto& pair) {
    std::optional<SearchJourneyEndReason> reason =
        predicate(pair.first, pair.second);
    if (!reason.has_value()) {
      return false;
    }
    RecordJourneyEnd(pair.second, *reason);
    ended_source_tabs.push_back(pair.first);
    return true;
  });
  for (SessionID source_tab_id : ended_source_tabs) {
    journey_ended_callbacks_.Notify(source_tab_id);
  }
}

void SearchJourneyTracker::RecordCopy(SessionID source_tab_id,
                                      int source_nav_entry_id,
                                      std::u16string_view text,
                                      bool is_context_menu_search) {
  if (!search::DefaultSearchProviderIsGoogle(template_url_service_) ||
      !source_tab_id.is_valid()) {
    return;
  }
  std::optional<std::u16string> normalized = NormalizeTextForJourneyMatch(text);
  if (!normalized.has_value()) {
    return;
  }

  EvictExpiredRecords();

  CopyRecord record;
  record.timestamp = base::TimeTicks::Now();
  record.normalized_query_hash = HashNormalizedText(hash_salt_, *normalized);
  record.normalized_length = normalized->size();
  record.source_tab_id = source_tab_id;
  record.source_nav_entry_id = source_nav_entry_id;
  record.is_context_menu_search = is_context_menu_search;

  ring_buffer_.push_back(std::move(record));
  const size_t max_ring_buffer_size = GetABASearchJourneysMaxRingBufferSize();
  while (ring_buffer_.size() > max_ring_buffer_size) {
    ring_buffer_.pop_front();
  }
}

}  // namespace contextual_tasks
