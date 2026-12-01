// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/toasts/toast_features.h"

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"

namespace toast_features {

// Migrates the lens overlay toast to the toast framework.
BASE_FEATURE(kLensOverlayToast, base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace toast_features
