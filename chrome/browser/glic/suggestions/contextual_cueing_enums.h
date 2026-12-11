// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_SUGGESTIONS_CONTEXTUAL_CUEING_ENUMS_H_
#define CHROME_BROWSER_GLIC_SUGGESTIONS_CONTEXTUAL_CUEING_ENUMS_H_

namespace glic {

// LINT.IfChange(NudgeDecision)
enum class NudgeDecision {
  kUnknown = 0,
  // A nudge was available for the page.
  kSuccess = 1,
  // The server had no data for the page.
  kServerDataUnavailable = 2,
  // The server had data for the page, but it was malformed.
  kServerDataMalformed = 3,
  // The server had data for the page, but the client conditions did not
  // evaluate to true.
  kClientConditionsUnmet = 4,
  // The page was eligible for the nudge, but not enough page loads have been
  // navigated to since the last nudge shown to the user.
  kNotEnoughPageLoadsSinceLastNudge = 5,
  // The page was eligible for the nudge, but not enough time has elapsed since
  // the last nudge was dismissed. This is only relevant when a nudge has been
  // dismissed in the past.
  kNotEnoughTimeSinceLastNudgeDismissed = 6,
  // The page was eligible for the nudge, but too many nudges have been shown to
  // the user recently.
  kTooManyNudgesShownToTheUser = 7,
  // The page was eligible for the nudge, but too many nudges have been shown to
  // the user recently for the domain.
  kTooManyNudgesShownToTheUserForDomain = 8,
  // The page was eligible for the nudge, but the user was currently being
  // presented the IPH.
  kNudgeNotShownIPH = 9,
  // The page was eligible for the nudge, but the user already has the feature
  // window open.
  kNudgeNotShownWindowShowing = 10,
  // User closes the tab/window as a nudge decision is being computed.
  kNudgeDecisionInterrupted = 11,
  // The page was eligible for the nudge, but not enough time has elapsed since
  // the last nudge was shown to the user.
  kNotEnoughTimeSinceLastNudgeShown = 12,
  // User closes the tab/window as a nudge decision is being computed.
  kNudgeNotShownWindowCallToActionUI = 13,
  // The page was eligible for the nudge, but the user already has the feature
  // side panel open in the tab.
  kNudgeNotShownSidePanelForTabShowing = 14,
  // The page was eligible for the nudge, but the browser actor is active on the
  // tab.
  kNudgeNotShownActorActiveOnTab = 15,
  // The page was eligible for the nudge, but the contextual tasks side panel is
  // open for the tab.
  kNudgeNotShownContextualTasksSidePanelForTabShowing = 16,
  // The page was eligible for the nudge, but the contextual cueing v2 is
  // enabled.
  kNudgeNotShownContextualCueingV2 = 17,
  // New values above this line.
  kMaxValue = kNudgeNotShownContextualCueingV2,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/contextual_cueing/enums.xml:NudgeDecision)

// LINT.IfChange(GlicAutoOpenResult)
enum class GlicAutoOpenResult {
  kSuccess = 0,
  kPreventedFromSplitView = 1,
  kPreventedFromVerticalTabs = 2,
  kPreventedFromExistingSidePanelOpen = 3,
  kFailedUnknown = 4,
  kObsoletePreventedFromWindowTooNarrow = 5,
  kPreventedFromButtonNotVisible = 6,
  kObsoletePreventedFromPdfPageCountBelowThreshold = 7,
  kPreventedFromCooldown = 8,
  kMaxValue = kPreventedFromCooldown,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/contextual_cueing/enums.xml:GlicAutoOpenResult)

// The outcome of a zero state suggestions request based on recent pages.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(RecentPagesSuggestionsResult)
enum class RecentPagesSuggestionsResult {
  kNoRecentPages = 0,
  kModelError = 1,
  kNoSuggestion = 2,
  kSuggestionReturned = 3,
  kCancelled = 4,
  kFiltered = 5,
  kMaxValue = kFiltered,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/contextual_cueing/enums.xml:RecentPagesSuggestionsResult)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ZeroStateSuggestionsInteraction)
enum class ZeroStateSuggestionsInteraction {
  kShown = 0,
  kSuggestionClicked = 1,
  kTypedPrompt = 2,
  kOtherPrompt = 3,
  kClosedWithoutInteraction = 4,
  kClosedBeforeSuggestionsLoaded = 5,
  kMaxValue = kClosedBeforeSuggestionsLoaded,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/contextual_cueing/enums.xml:ZeroStateSuggestionsInteraction)

// LINT.IfChange(NudgeInteraction)
enum class NudgeInteraction {
  kUnknown = 0,
  // The server sent data and we successfully showed the nudge.
  kShown = 1,
  // The server sent data, but for a different web context so we did not nudge.
  kNudgeNotShownWebContents = 2,
  // The user clicked on a shown nudge.
  kClicked = 3,
  // The user dismissed the nudge with the close button.
  kDismissed = 4,
  // The nudge was dismissed by the tab changing.
  kIgnoredTabChange = 5,
  //  The nudge was dismissed by the navigation changing.
  kIgnoredNavigation = 6,
  // The server sent data, but another call to action was present in the
  // browser.
  kNudgeNotShownWindowCallToActionUI = 7,
  // The nudge was dismissed by the contextual tasks side panel being opened.
  kIgnoredOpenedContextualTasksSidePanel = 8,
  // The nudge was dismissed by an interaction with the context menu in the
  // omnibox.
  kIgnoredOmniboxContextMenuInteraction = 9,
  // New values above this line.
  kMaxValue = kIgnoredOmniboxContextMenuInteraction,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/contextual_cueing/enums.xml:NudgeInteraction)

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_SUGGESTIONS_CONTEXTUAL_CUEING_ENUMS_H_
