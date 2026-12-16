// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_FEATURES_H_
#define CHROME_BROWSER_TEXT_SELECTION_FEATURES_H_

#include <string>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"

namespace text_selection::features {

// Enables on-device classification of highlighted webpage text to surface
// contextual actions (such as timezone/unit conversion and maps lookup) on
// Desktop Chrome.
BASE_DECLARE_FEATURE(kTextSelectionActions);

// Maximum number of non-whitespace, non-punctuation UTF-16 code units allowed
// inside a user's highlight outside the matched entity (after stripping an
// immediately preceding whole-word label prefix).
BASE_DECLARE_FEATURE_PARAM(int, kMaxExtraSelectionChars);

// Enables foreign timezone detection and conversion actions in
// `ConvertForMeActionProvider`.
BASE_DECLARE_FEATURE_PARAM(bool, kEnableForeignTimezone);

// Minimum trimmed UTF-16 selection length before classification runs.
BASE_DECLARE_FEATURE_PARAM(int, kMinSelectionChars);

// Maximum trimmed UTF-16 selection length eligible for classification.
BASE_DECLARE_FEATURE_PARAM(int, kMaxSelectionChars);

// Maximum number of lines allowed in a trimmed selection before skipping
// classification.
BASE_DECLARE_FEATURE_PARAM(int, kMaxSelectionLines);

// Number of surrounding UTF-16 characters requested on each side of the
// selection from Blink (`2 * kSurroundingContextChars` passed to
// `RequestTextSurroundingSelection`).
BASE_DECLARE_FEATURE_PARAM(int, kSurroundingContextChars);

// Comma-separated list of hostnames (matched via `GURL::DomainIs`) where
// automatic selection classification is suppressed (e.g., canvas editors).
BASE_DECLARE_FEATURE_PARAM(std::string, kBlockedCanvasHosts);

}  // namespace text_selection::features

#endif  // CHROME_BROWSER_TEXT_SELECTION_FEATURES_H_
