// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/link_capturing_features.h"

#include "base/feature_list.h"
#include "build/build_config.h"

namespace apps::features {

BASE_FEATURE(kUpdateAppStringsOnSettings, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPwaNavigationCapturingRespectSandboxFlags,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_CHROMEOS)
BASE_FEATURE(kRespectUserLinkCapturingChoiceOnChromeOS,
             base::FEATURE_ENABLED_BY_DEFAULT);

bool ShouldRespectRecordedLinkCapturingChoice() {
  return base::FeatureList::IsEnabled(
      kRespectUserLinkCapturingChoiceOnChromeOS);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace apps::features
