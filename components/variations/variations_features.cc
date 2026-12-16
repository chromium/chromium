// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/variations/variations_features.h"

#include "base/feature_list.h"

namespace variations {

BASE_FEATURE(kEnableExperimentOverlay, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kExperimentOverlayKillSwitch, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kOffThreadVariationsSeedPostProcessing,
             base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace variations

namespace variations::internal {

}  // namespace variations::internal
