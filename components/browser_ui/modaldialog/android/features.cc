// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_ui/modaldialog/android/features.h"

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"

namespace browser_ui {

BASE_FEATURE(kDialogsOnLargeFormFactors, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kModalDialogLayoutWithSystemInsets,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables updated modal dialog spacing, title icon sizing, close button
// positioning, and desktop-specific padding.
// TODO(crbug.com/552592781): Remove once the updated spacing has launched.
BASE_FEATURE(kModalDialogUiPolish, base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace browser_ui
