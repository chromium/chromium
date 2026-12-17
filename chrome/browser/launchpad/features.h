// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_LAUNCHPAD_FEATURES_H_
#define CHROME_BROWSER_LAUNCHPAD_FEATURES_H_

#include <cstddef>
#include <string>

#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "chrome/browser/launchpad/mojom/features.mojom-features.h"

namespace launchpad::features {

using launchpad::mojom::features::kLaunchpad;
BASE_DECLARE_FEATURE_PARAM(size_t, kMaxTasksCacheSize);
BASE_DECLARE_FEATURE_PARAM(bool, kEnableFetchTasksCooldown);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kFetchTasksCooldown);
BASE_DECLARE_FEATURE_PARAM(size_t, kMaxTaskFeedbackCacheSize);
BASE_DECLARE_FEATURE_PARAM(std::string, kDebuggingDocUrl);
BASE_DECLARE_FEATURE_PARAM(std::string, kBugReportUrl);
BASE_DECLARE_FEATURE_PARAM(std::string, kGeneralFeedbackFormUrl);
BASE_DECLARE_FEATURE_PARAM(std::string, kTaskLevelFeedbackFormUrl);
BASE_DECLARE_FEATURE_PARAM(bool, kBackgroundTaskGeneration);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kBackgroundTaskGenerationInterval);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kTaskGenerationTimeout);
BASE_DECLARE_FEATURE_PARAM(int, kBackgroundTaskGenerationMaxRetries);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta,
                           kBackgroundTaskGenerationRetryDelay);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta,
                           kBackgroundTaskGenerationMaxRetryDelay);

// Returns true if Launchpad and its client-side background task generation
// job are both enabled.
bool IsBackgroundTaskGenerationEnabled();

}  // namespace launchpad::features

#endif  // CHROME_BROWSER_LAUNCHPAD_FEATURES_H_
