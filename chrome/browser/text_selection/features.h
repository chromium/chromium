// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_FEATURES_H_
#define CHROME_BROWSER_TEXT_SELECTION_FEATURES_H_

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

}  // namespace text_selection::features

#endif  // CHROME_BROWSER_TEXT_SELECTION_FEATURES_H_
