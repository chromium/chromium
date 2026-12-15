// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DINO_DINO_METRICS_H_
#define CHROME_BROWSER_DINO_DINO_METRICS_H_

#include "base/time/time.h"
#include "ui/base/page_transition_types.h"

namespace dino {

inline constexpr char kDinoBookmarkPromptEligibleHistogram[] =
    "WebUI.Dino.BookmarkPrompt.Eligible";
inline constexpr char kDinoGameStartEntryPointHistogram[] =
    "WebUI.Dino.GameStart.EntryPoint";
inline constexpr char kDinoHasBookmarkHistogram[] = "WebUI.Dino.HasBookmark";
inline constexpr char kDinoImpressionSourceHistogram[] =
    "WebUI.Dino.ImpressionSource";
inline constexpr char kDinoSaverBookmarkRetained28dHistogram[] =
    "WebUI.Dino.Saver.BookmarkRetained28d";
inline constexpr char kDinoSaverDaysSinceSaveAnyRouteHistogram[] =
    "WebUI.Dino.Saver.DaysSinceSave.AnyRoute";
inline constexpr char kDinoSaverDaysSinceSaveBookmarkHistogram[] =
    "WebUI.Dino.Saver.DaysSinceSave.Bookmark";
inline constexpr char kDinoVisitIphStateHistogram[] =
    "WebUI.Dino.Visit.IphState";

// Impression sources (reasons the user saw the Chrome Dino game page).
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(DinoImpressionSource)
enum class DinoImpressionSource {
  kTyped = 0,
  kOmniboxGenerated = 1,
  kLink = 2,
  kOther = 3,
  kNetworkErrorPage = 4,
  kBookmark = 5,
  kBookmarkSavedViaPromo = 6,
  kMaxValue = kBookmarkSavedViaPromo,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ui/enums.xml:DinoImpressionSource)

// IPH exposure state on qualifying `chrome://dino` visits (precedence:
// `kSaved` > `kDismissed` > `kShownNoAction` > `kNotShown`).
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(DinoVisitIphState)
enum class DinoVisitIphState {
  kNotShown = 0,
  kShownNoAction = 1,
  kDismissed = 2,
  kSaved = 3,
  kMaxValue = kSaved,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ui/enums.xml:DinoVisitIphState)

// Records that an offline Dino game-over satisfied bookmark IPH eligibility.
void RecordDinoBookmarkPromptEligible();

// Records whether the profile currently has `chrome://dino` bookmarked.
void RecordDinoHasBookmark(bool has_bookmark);

// Records the impression source for a Dino game page load.
void RecordDinoImpressionSource(DinoImpressionSource source);

// Records the entry point for the first Dino game start on a page.
void RecordDinoGameStartEntryPoint(DinoImpressionSource source);

// Records the profile's bookmark IPH state on a qualifying `chrome://dino`
// visit.
void RecordDinoVisitIphState(DinoVisitIphState state);

// Records whole days since the first IPH save (0-90, 91+ overflow). Also logs
// the bookmark histogram when `source` is `kBookmarkSavedViaPromo`.
void RecordDinoSaverDaysSinceSave(base::TimeDelta since_save,
                                  DinoImpressionSource source);

// Records whether an IPH saver still has `chrome://dino` bookmarked 28+ days
// after saving.
void RecordDinoSaverBookmarkRetained28d(bool retained);

// Maps a `chrome://dino` navigation transition to `DinoImpressionSource`.
// Maps `AUTO_BOOKMARK` to `kBookmarkSavedViaPromo` when `is_iph_saver` is true.
DinoImpressionSource GetDinoImpressionSourceFromTransition(
    ui::PageTransition transition,
    bool is_iph_saver = false);

}  // namespace dino

#endif  // CHROME_BROWSER_DINO_DINO_METRICS_H_
