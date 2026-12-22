// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OMNIBOX_COMMON_OMNIBOX_METRICS_UTILS_H_
#define COMPONENTS_OMNIBOX_COMMON_OMNIBOX_METRICS_UTILS_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/time/time.h"
#include "components/omnibox/common/input_state.h"

namespace omnibox {

// Tracks the context type.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ContextType)
enum class ContextType {
  kTab = 0,
  kFile = 1,
  kImage = 2,
  kImageGen = 3,
  kDeepResearch = 4,
  kCanvas = 5,
  kAutoModel = 6,
  kThinkingModel = 7,
  kRegularModel = 8,
  kProNoGenUiModel = 9,
  kUnknown = 10,
  kDrive = 11,
  kMaxValue = kDrive,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/contextual_search/enums.xml:ContextType,
// //ui/webui/resources/cr_components/composebox/common.ts:ContextType,
// //tools/metrics/actions/actions.xml:ContextType)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(SingleTabMenuItemAction)
enum class SingleTabMenuItemAction {
  kRecentTabSelected = 0,
  kRecentTabDeselected = 1,
  kRecentTabSubmitted = 2,
  kCurrentTabSelected = 3,
  kCurrentTabDeselected = 4,
  kCurrentTabSubmitted = 5,
  kMaxValue = kCurrentTabSubmitted,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/contextual_search/enums.xml:ContextualSearchSingleTabMenuItemAction,
// //ui/webui/resources/cr_components/composebox/common.ts:SingleTabMenuItemAction)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ResultToContentReadyEarlyExitReason)
enum class ResultToContentReadyEarlyExitReason {
  kUnspecified = 0,
  kNoResultReadyTime = 1,
  kVisualStateNotReady = 2,
  kMaxValue = kVisualStateNotReady,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:OmniboxPopupResultToContentReadyEarlyExitReason)

std::string GetToolModeString(ToolKey mode);

std::string GetModelModeString(ModelKey mode);

std::string GetContextTypeString(ContextType type);

void LogResultToContentReadyEarlyExitReason(
    ResultToContentReadyEarlyExitReason reason,
    std::string_view prefix);

// Records `ShowToPaint.Duration` for a WebUI omnibox popup. When
// `is_first_show` is true, also records `ShowToPaint.Duration.FirstShow`, and
// if `taken_from_other_window` is set (popup sharing enabled), splits that
// first show into `Taken` vs `Created`.
void RecordPopupShowToPaintDuration(
    std::string_view prefix,
    base::TimeDelta delta,
    bool is_first_show,
    std::optional<bool> taken_from_other_window);

}  // namespace omnibox

#endif  // COMPONENTS_OMNIBOX_COMMON_OMNIBOX_METRICS_UTILS_H_
