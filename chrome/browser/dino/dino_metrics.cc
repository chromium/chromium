// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dino/dino_metrics.h"

#include "base/metrics/histogram_functions.h"

namespace dino {

namespace {

// 0-90 whole days plus the 91+ overflow bucket.
constexpr int kDaysSinceSaveExclusiveMax = 91;

}  // namespace

void RecordDinoBookmarkPromptEligible() {
  base::UmaHistogramBoolean(kDinoBookmarkPromptEligibleHistogram, true);
}

void RecordDinoHasBookmark(bool has_bookmark) {
  base::UmaHistogramBoolean(kDinoHasBookmarkHistogram, has_bookmark);
}

void RecordDinoImpressionSource(DinoImpressionSource source) {
  base::UmaHistogramEnumeration(kDinoImpressionSourceHistogram, source);
}

void RecordDinoGameStartEntryPoint(DinoImpressionSource source) {
  base::UmaHistogramEnumeration(kDinoGameStartEntryPointHistogram, source);
}

void RecordDinoVisitIphState(DinoVisitIphState state) {
  base::UmaHistogramEnumeration(kDinoVisitIphStateHistogram, state);
}

void RecordDinoSaverDaysSinceSave(base::TimeDelta since_save,
                                  DinoImpressionSource source) {
  const int days = since_save.InDays();
  base::UmaHistogramExactLinear(kDinoSaverDaysSinceSaveAnyRouteHistogram, days,
                                kDaysSinceSaveExclusiveMax);
  if (source == DinoImpressionSource::kBookmarkSavedViaPromo) {
    base::UmaHistogramExactLinear(kDinoSaverDaysSinceSaveBookmarkHistogram,
                                  days, kDaysSinceSaveExclusiveMax);
  }
}

void RecordDinoSaverBookmarkRetained28d(bool retained) {
  base::UmaHistogramBoolean(kDinoSaverBookmarkRetained28dHistogram, retained);
}

DinoImpressionSource GetDinoImpressionSourceFromTransition(
    ui::PageTransition transition,
    bool is_iph_saver) {
  if (ui::PageTransitionCoreTypeIs(transition,
                                   ui::PAGE_TRANSITION_AUTO_BOOKMARK)) {
    return is_iph_saver ? DinoImpressionSource::kBookmarkSavedViaPromo
                        : DinoImpressionSource::kBookmark;
  }
  if (ui::PageTransitionCoreTypeIs(transition, ui::PAGE_TRANSITION_TYPED)) {
    return DinoImpressionSource::kTyped;
  }
  if (ui::PageTransitionCoreTypeIs(transition, ui::PAGE_TRANSITION_GENERATED)) {
    return DinoImpressionSource::kOmniboxGenerated;
  }
  if (ui::PageTransitionCoreTypeIs(transition, ui::PAGE_TRANSITION_LINK)) {
    return DinoImpressionSource::kLink;
  }
  return DinoImpressionSource::kOther;
}

}  // namespace dino
