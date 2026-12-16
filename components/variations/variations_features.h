// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_VARIATIONS_VARIATIONS_FEATURES_H_
#define COMPONENTS_VARIATIONS_VARIATIONS_FEATURES_H_

#include "base/component_export.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial.h"

namespace variations {

// Skips invalidating cached variation headers when a finalized field trial has
// no associated `VariationID`, and skips notifying observers when regenerated
// headers are unchanged.
COMPONENT_EXPORT(VARIATIONS)
BASE_DECLARE_FEATURE(kOptimizeVariationsIpc);

// Controls user opt-in for experiment overlays.
COMPONENT_EXPORT(VARIATIONS_FEATURES)
BASE_DECLARE_FEATURE(kEnableExperimentOverlay);

// Remote kill switch for experiment overlays.
COMPONENT_EXPORT(VARIATIONS_FEATURES)
BASE_DECLARE_FEATURE(kExperimentOverlayKillSwitch);

// Moves safe-seed validation and next-session seed simulation off the UI thread
// after storing a newly fetched variations seed.
COMPONENT_EXPORT(VARIATIONS_FEATURES)
BASE_DECLARE_FEATURE(kOffThreadVariationsSeedPostProcessing);

namespace internal {

// Add Variations Features here...

}  // namespace internal
}  // namespace variations

#endif  // COMPONENTS_VARIATIONS_VARIATIONS_FEATURES_H_
