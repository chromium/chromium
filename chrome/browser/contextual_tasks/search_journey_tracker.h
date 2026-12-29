// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_TASKS_SEARCH_JOURNEY_TRACKER_H_
#define CHROME_BROWSER_CONTEXTUAL_TASKS_SEARCH_JOURNEY_TRACKER_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "base/callback_list.h"
#include "base/containers/enum_set.h"
#include "base/functional/callback_forward.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_service_observer.h"
#include "components/sessions/core/session_id.h"

class GURL;

namespace contextual_tasks {

// Ephemeral in-memory record of a text copy (or context-menu selection) on a
// tab. Plaintext is never retained.
struct CopyRecord {
  base::TimeTicks timestamp;
  uint64_t normalized_query_hash = 0;
  size_t normalized_length = 0;
  SessionID source_tab_id = SessionID::InvalidValue();
  int source_nav_entry_id = 0;
  // Whether the text was selected for a context-menu search rather than
  // copied.
  bool is_context_menu_search = false;
};

// How an ABA search journey's query matched text copied on the source tab
// (context-menu searches are tracked separately). These values are persisted to
// logs. Entries should not be renumbered and numeric values should never be
// reused. Recorded in
// `ContextualTasks.SearchJourney.Cue.{Interaction}.CopyMatchType`.
// LINT.IfChange(SearchJourneyCopyMatchType)
enum class SearchJourneyCopyMatchType {
  kNone = 0,
  kExact = 1,
  kPartial = 2,
  kMaxValue = kPartial,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/contextual_tasks/enums.xml:SearchJourneyCopyMatchType)

// Coarse labels that Search can send about the query. Used to slice metrics and
// allow short queries when `kABASearchJourneysMinWordsWithoutHint` is set.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused. Recorded in
// `ContextualTasks.SearchJourney.Cue.{Interaction}.QueryHint`.
// LINT.IfChange(AimPromoQueryHint)
enum class AimPromoQueryHint {
  kNone = 0,
  kEduHomework = 1,
  kEduConceptual = 2,
  kHowToWebApp = 3,
  kMaxValue = kHowToWebApp,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/contextual_tasks/enums.xml:AimPromoQueryHint)

using AimPromoQueryHints = base::EnumSet<AimPromoQueryHint,
                                         AimPromoQueryHint::kEduHomework,
                                         AimPromoQueryHint::kMaxValue>;

// Why an armed ABA journey ended. These values are persisted to logs. Entries
// should not be renumbered and numeric values should never be reused. Recorded
// in `ContextualTasks.SearchJourney.EndReason` and
// `ContextualTasks.SearchJourney.EndReason.{JourneyType}`.
// LINT.IfChange(SearchJourneyEndReason)
enum class SearchJourneyEndReason {
  // The journey's AI Overview was restored in the side panel.
  kRestored = 0,
  // The journey's TTL elapsed.
  kExpired = 1,
  // The user returned to Tab A, but it was on a different page.
  kSourceTabNavigated = 2,
  // Tab A was closed or discarded, including when its window closed.
  kSourceTabClosed = 3,
  // Tab B committed a different search, or a new journey started for Tab A.
  kReplacedByNewSearch = 4,
  // The user activated a tab other than Tab A or Tab B.
  kIntermediateTab = 5,
  // All journeys were cleared, usually because the default search provider
  // changed. Rarely, the profile shut down before its tabs closed.
  kStateCleared = 6,
  // The user explicitly dismissed the contextual cue.
  kCueDismissed = 7,
  // The user opened suggestions settings from the contextual cue menu.
  kCueSettingsOpened = 8,
  kMaxValue = kCueSettingsOpened,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/contextual_tasks/enums.xml:SearchJourneyEndReason)

// What happened to an eligible ABA journey's contextual cue by the time the
// journey ended. These values are persisted to logs. Entries should not be
// renumbered and numeric values should never be reused. Recorded in
// `ContextualTasks.SearchJourney.CueOutcome` and
// `ContextualTasks.SearchJourney.CueOutcome.{JourneyType}`.
// LINT.IfChange(SearchJourneyCueOutcome)
enum class SearchJourneyCueOutcome {
  // The cue never showed.
  kNoCue = 0,
  // The cue showed as the expanded anchored message, and the user clicked it.
  kAnchoredMessageClicked = 1,
  // The cue showed as the expanded anchored message and collapsed, and the
  // user later clicked the chip and then the re-shown anchored message.
  kAnchoredMessageCollapsedThenClicked = 2,
  // The cue showed as the expanded anchored message, but the journey ended
  // without a click, dismissal, or settings open.
  kAnchoredMessageIgnored = 3,
  // The cue showed as the collapsed chip, and the user clicked it.
  kChipClicked = 4,
  // The cue showed as the collapsed chip, but the journey ended without a
  // click, dismissal, or settings open.
  kChipIgnored = 5,
  // The cue showed as the expanded anchored message, and the user dismissed it.
  kAnchoredMessageDismissed = 6,
  // The cue showed as the collapsed chip, and the user dismissed it.
  kChipDismissed = 7,
  // The cue showed as the expanded anchored message, and the user opened
  // suggestions settings from its menu.
  kAnchoredMessageSettingsOpened = 8,
  // The cue showed as the collapsed chip, and the user opened suggestions
  // settings from its menu.
  kChipSettingsOpened = 9,
  kMaxValue = kChipSettingsOpened,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/contextual_tasks/enums.xml:SearchJourneyCueOutcome)

// Parameters that a Google search results page registers so Chrome can later
// restore its AI Overview as the first turn of an AI Mode thread. Empty
// strings are omitted from the restore URL.
struct AimPromoParams {
  AimPromoParams();
  AimPromoParams(const AimPromoParams&);
  AimPromoParams& operator=(const AimPromoParams&);
  AimPromoParams(AimPromoParams&&);
  AimPromoParams& operator=(AimPromoParams&&);
  ~AimPromoParams();

  // Magi State Token. Required.
  std::string mstk;
  // How to handle the AIM handover.
  std::string aioh;
  // Where to restore the AIM thread from.
  std::string csuir;
  // XSRF token for the restore navigation.
  std::string sxsrf;
};

// An armed ABA journey: the user left an eligible source tab (Tab A) and a
// Google search committed in the tab they moved to (Tab B). Keyed by Tab A's
// `SessionID`.
struct JourneyState {
  JourneyState();
  JourneyState(const JourneyState&);
  JourneyState& operator=(const JourneyState&);
  JourneyState(JourneyState&&);
  JourneyState& operator=(JourneyState&&);
  ~JourneyState();

  // Tab A's `NavigationEntry` unique ID when the user left it.
  int source_nav_entry_id = 0;
  SessionID search_tab_id = SessionID::InvalidValue();
  // The search terms of Tab B's committed results page.
  std::u16string search_terms;
  base::TimeTicks search_committed_time;
  // Accumulated time spent with Tab B (`search_tab_id`) as the active tab since
  // `search_committed_time`, excluding any currently active interval tracked by
  // `search_tab_active_since`.
  base::TimeDelta search_dwell_time;
  // When Tab B most recently became active (initialized to
  // `search_committed_time`), or `std::nullopt` while Tab B is inactive or
  // closed.
  std::optional<base::TimeTicks> search_tab_active_since;
  // How the query matched text copied on Tab A (context-menu searches are
  // tracked separately via `is_context_menu_search`). This only labels the
  // journey; it never gates it.
  SearchJourneyCopyMatchType copy_match_type =
      SearchJourneyCopyMatchType::kNone;
  // Whether the query exactly matches text selected for a context-menu ("Search
  // Google for...") search on Tab A. Mutually exclusive with `copy_match_type`.
  bool is_context_menu_search = false;
  // Whether Tab B has closed. Closing Tab B usually re-activates Tab A, which
  // counts as a return, so the journey is kept.
  bool search_tab_closed = false;
  // Restore parameters registered by Tab B's results page for this query.
  std::optional<AimPromoParams> promo_params;
  // Labels registered along with `promo_params`.
  AimPromoQueryHints query_hints;
  // Whether eligibility metrics have been recorded for this journey. Recorded
  // at most once, on the first qualifying return to Tab A.
  bool eligible_recorded = false;
  // Whether the journey's contextual cue has shown. It only shows once.
  bool cue_shown = false;
  // Whether the cue first showed as the expanded anchored message, rather than
  // the collapsed chip.
  bool cue_shown_as_anchored_message = false;
  // Whether the user has clicked the cue's collapsed chip.
  bool cue_chip_clicked = false;
};

// Profile-keyed service that tracks ABA search journeys: the user leaves an
// eligible tab (Tab A), a Google default-search-provider search commits in the
// tab they switch to (Tab B), and the user then returns to Tab A. It also keeps
// a bounded volatile ring buffer of hashes of text recently copied, or selected
// for a context-menu search. It's used only to label journeys whose query
// matches such text from Tab A, and searches whose query matches a recent copy.
class SearchJourneyTracker : public KeyedService,
                             public TemplateURLServiceObserver {
 public:
  // Byte length of the per-session 256-bit HMAC-SHA256 key.
  static constexpr size_t kHashSaltSize = 32;

  explicit SearchJourneyTracker(TemplateURLService* template_url_service);
  SearchJourneyTracker(const SearchJourneyTracker&) = delete;
  SearchJourneyTracker& operator=(const SearchJourneyTracker&) = delete;
  ~SearchJourneyTracker() override;

  // KeyedService:
  void Shutdown() override;

  // TemplateURLServiceObserver:
  void OnTemplateURLServiceChanged() override;
  void OnTemplateURLServiceShuttingDown() override;

  // Sanitizes `text` the same way the omnibox sanitizes pasted text
  // (`omnibox::SanitizeTextForPaste`), collapses remaining whitespace runs,
  // lower-cases the result, and returns its salted 64-bit hash using this
  // tracker's per-session salt. Returns `std::nullopt` if the feature is
  // disabled or the normalized string is shorter than
  // `GetABASearchJourneysMinQueryMatchLength()`.
  std::optional<uint64_t> NormalizeForJourneyMatchForTesting(
      std::u16string_view text) const;

  // Records a copy of `copied_text` on `source_tab_id` at
  // `source_nav_entry_id`. No-op if the default search provider is not Google,
  // `source_tab_id` is invalid, the feature is disabled, `copied_text` exceeds
  // the maximum tracked length (4096 UTF-16 code units), or it is shorter than
  // `GetABASearchJourneysMinQueryMatchLength()` after normalization.
  void OnCopyRecorded(SessionID source_tab_id,
                      int source_nav_entry_id,
                      std::u16string_view copied_text);

  // Like `OnCopyRecorded()`, for `selected_text` selected for a context-menu
  // search. It labels journeys on the same `source_nav_entry_id` via
  // `JourneyState::is_context_menu_search` rather than `copy_match_type`, and
  // `MaybeAppendCopyMatchParam()` ignores it, since the context-menu search
  // already tells Search where its query came from. The record is consumed once
  // it labels a committed journey, or dropped when `source_tab_id` navigates to
  // a different entry (unless it is still the inactive candidate Tab A), so a
  // later search for the same query isn't mislabeled as a context-menu search.
  // Records from navigations that never arm a journey, such as background or
  // aborted tabs, otherwise expire at TTL.
  void OnContextMenuSearchRecorded(SessionID source_tab_id,
                                   int source_nav_entry_id,
                                   std::u16string_view selected_text);

  // Called when `tab_id` stops being the tab the user is looking at. If `url`
  // is an HTTPS page that isn't a Google search results page, `tab_id` becomes
  // the candidate Tab A for the next search, at `nav_entry_id`.
  // `opener_tab_id` is the tab that opened `tab_id`, if any.
  void OnTabDeactivated(SessionID tab_id,
                        int nav_entry_id,
                        const GURL& url,
                        SessionID opener_tab_id);

  // Called when `tab_id` becomes the tab the user is looking at. Returns true
  // if `tab_id` is Tab A of an armed journey whose cue hasn't shown yet and is
  // still on `nav_entry_id`, i.e. the user has returned. A journey whose Tab A
  // is now on another entry is dropped. Unless intermediate tabs are allowed or
  // the journey's cue has already shown, activating a tab other than Tab A or
  // Tab B also drops the journey, so only A -> B -> A counts.
  bool OnTabActivated(SessionID tab_id, int nav_entry_id);

  // Returns the search terms of `url` if it's a Google results page of the
  // default search provider, or an empty string otherwise. These are the
  // search terms to pass to `OnSearchNavigationCommitted()` and
  // `OnAimPromoParamsReceived()`.
  std::u16string GetSearchTerms(const GURL& url) const;

  // Returns `url` with `ictfc=1` (exact match) or `ictfc=2` (partial substring
  // match, when `kABASearchJourneysPartialCopyMatch` is true) added if it's a
  // Google results page URL whose search terms match text copied on any tab
  // within the TTL. The parameter lets Search slice metrics by searches for
  // copied text; it never carries the text itself. Otherwise, returns `url`
  // unchanged.
  GURL MaybeAppendCopyMatchParam(const GURL& url);

  // Called when a Google default-search-provider results page commits in
  // `search_tab_id` with `search_terms`. A commit for the same query as the
  // tab's journey, such as a same-document navigation, keeps the journey and
  // its restore parameters. Otherwise, drops any journey tied to an earlier
  // search in `search_tab_id`, and if `search_tab_id` is the tab the user is
  // looking at and they left a candidate Tab A to get there, arms a journey for
  // Tab A. A tab opened from `search_tab_id` is never Tab A. No-op if the
  // default search provider is not Google.
  void OnSearchNavigationCommitted(SessionID search_tab_id,
                                   std::u16string_view search_terms);

  // Called when the results page in `search_tab_id`, showing `search_terms`,
  // registers restore parameters for its AI Overview. Stores them on the
  // journey whose Tab B is `search_tab_id`, replacing any earlier ones, but
  // only if that journey is for the same query, so parameters from one search
  // are never paired with another search's query. Returns whether they were
  // stored.
  bool OnAimPromoParamsReceived(SessionID search_tab_id,
                                std::u16string_view search_terms,
                                AimPromoParams params,
                                AimPromoQueryHints query_hints);

  // Returns the journey whose Tab A is `source_tab_id` if its AI Overview can
  // be restored: the journey hasn't expired, Tab A is still on `nav_entry_id`,
  // Tab B's results page registered restore parameters, active dwell time on
  // Tab B since the search committed meets
  // `GetABASearchJourneysMinSearchDwellTime()`, the query meets
  // `GetABASearchJourneysMinWordsWithoutHint()` (or has a query hint), and
  // (when `ShouldSuppressABASearchJourneysWhenSearchTabClosed()` is true) Tab B
  // wasn't closed before the cue showed. Otherwise, returns nullptr.
  const JourneyState* GetRestorableJourney(SessionID source_tab_id,
                                           int nav_entry_id) const;

  // Drops the journey whose Tab A is `source_tab_id` once its AI Overview has
  // been restored, so it can't be restored again.
  void OnJourneyRestored(SessionID source_tab_id);

  // Records once per journey that the contextual cue for the journey whose
  // Tab A is `source_tab_id` is eligible to be shown on return to Tab A.
  void OnJourneyCueEligible(SessionID source_tab_id);

  // Records that the contextual cue for the journey whose Tab A is
  // `source_tab_id` has shown, so that it doesn't show again.
  // `is_anchored_message` is true if the cue was shown as the expanded
  // anchored message, or false if it was shown as the collapsed chip.
  void OnJourneyCueShown(SessionID source_tab_id, bool is_anchored_message);

  // Records that the user clicked the collapsed chip of the contextual cue for
  // the journey whose Tab A is `source_tab_id`. Clicking the chip re-shows the
  // anchored message; the journey is restored only if the user then clicks it.
  void OnJourneyCueChipClicked(SessionID source_tab_id);

  // Records that the user dismissed the contextual cue for the journey whose
  // Tab A is `source_tab_id`, and removes that journey from active tracking.
  void OnJourneyCueDismissed(SessionID source_tab_id);

  // Records that the user opened the suggestions settings from the contextual
  // cue for the journey whose Tab A is `source_tab_id`, and removes that
  // journey from active tracking.
  void OnJourneyCueSuggestionsSettingsOpened(SessionID source_tab_id);

  // Ends any active journey whose Tab A is `source_tab_id` if its recorded
  // `NavigationEntry` no longer matches `nav_entry_id`, and drops context-menu
  // search records for other entries on `source_tab_id` (unless `source_tab_id`
  // is still the inactive candidate Tab A for that entry).
  void OnSourceTabNavigated(SessionID source_tab_id, int nav_entry_id);

  // Clears copy records for `tab_id` and any journey whose Tab A is `tab_id`.
  // Journeys whose Tab B is `tab_id` are kept and marked as closed.
  void OnTabDestroyed(SessionID tab_id);

  // Registers a callback notified with Tab A's `SessionID` whenever an active
  // journey for that tab ends (after removal from tracking).
  base::CallbackListSubscription RegisterJourneyEndedCallback(
      base::RepeatingCallback<void(SessionID)> callback);

  size_t GetRingBufferSizeForTesting() const { return ring_buffer_.size(); }
  const std::map<SessionID, JourneyState>& GetActiveJourneysForTesting() const {
    return active_journeys_;
  }
  void SetSearchCommittedTimeForTesting(SessionID source_tab_id,
                                        base::TimeTicks time);

 private:
  // The tab the user most recently left that can be Tab A.
  struct SourceTab {
    SessionID tab_id = SessionID::InvalidValue();
    int nav_entry_id = 0;
    SessionID opener_tab_id = SessionID::InvalidValue();
    base::TimeTicks left_time;
  };

  void ClearState();
  void EvictExpiredRecords();
  void EraseJourney(SessionID source_tab_id, SearchJourneyEndReason reason);
  void EraseJourneysIf(base::FunctionRef<std::optional<SearchJourneyEndReason>(
                           SessionID,
                           const JourneyState&)> predicate);

  // Records `text` on `source_tab_id` at `source_nav_entry_id`, as a copy or as
  // a context-menu search selection. See `OnCopyRecorded()`.
  void RecordCopy(SessionID source_tab_id,
                  int source_nav_entry_id,
                  std::u16string_view text,
                  bool is_context_menu_search);

  raw_ptr<TemplateURLService> template_url_service_ = nullptr;
  base::ScopedObservation<TemplateURLService, TemplateURLServiceObserver>
      template_url_service_observation_{this};

  // Per-session 256-bit key used to HMAC-SHA256 hash normalized copy and query
  // text. Rotated whenever tracked state is cleared.
  std::array<uint8_t, kHashSaltSize> hash_salt_{};
  std::deque<CopyRecord> ring_buffer_;

  // The tab the user is looking at, if any.
  SessionID active_tab_id_ = SessionID::InvalidValue();

  std::optional<SourceTab> source_tab_;

  // Armed journeys keyed by Tab A's `SessionID`.
  std::map<SessionID, JourneyState> active_journeys_;

  base::RepeatingCallbackList<void(SessionID)> journey_ended_callbacks_;
};

}  // namespace contextual_tasks

#endif  // CHROME_BROWSER_CONTEXTUAL_TASKS_SEARCH_JOURNEY_TRACKER_H_
