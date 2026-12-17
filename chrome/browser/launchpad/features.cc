// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/launchpad/features.h"

#include "base/feature_list.h"
#include "base/time/time.h"

namespace launchpad::features {

// The maximum number of tasks stored in the in-memory `TasksStore`.
BASE_FEATURE_PARAM(size_t, kMaxTasksCacheSize, &kLaunchpad, 150);

// Enables cooldown-based server fetches when reading tasks via `GetAllTasks()`.
BASE_FEATURE_PARAM(bool, kEnableFetchTasksCooldown, &kLaunchpad, false);

// Cooldown duration during which `LaunchpadService::GetAllTasks()` reads
// from the client in-memory cache. When no fetch has occurred yet or at least
// this duration has elapsed since the last successful fetch or generation,
// tasks are fetched from server-side storage.
BASE_FEATURE_PARAM(base::TimeDelta,
                   kFetchTasksCooldown,
                   &kLaunchpad,
                   base::Minutes(3));

// The maximum number of task feedback items stored in the in-memory cache.
BASE_FEATURE_PARAM(size_t, kMaxTaskFeedbackCacheSize, &kLaunchpad, 30);

// URL opened when the user clicks "Debugging doc" in the Launchpad empty
// state. Empty by default; configured via Finch.
BASE_FEATURE_PARAM(std::string, kDebuggingDocUrl, &kLaunchpad, "");

// URL opened when the user clicks "File a bug" on a Launchpad task.
// Empty by default; configured via Finch.
BASE_FEATURE_PARAM(std::string, kBugReportUrl, &kLaunchpad, "");

// URL opened when the user clicks "Give feedback" in the Launchpad header.
// TODO(crbug.com/597105882): Change default to "" once the Finch config rolls
// out.
BASE_FEATURE_PARAM(std::string,
                   kGeneralFeedbackFormUrl,
                   &kLaunchpad,
                   "https://forms.gle/sfEC2J7QBuz6zmbD7");

// URL opened when the user thumbs-up or thumbs-down a Launchpad task.
// TODO(crbug.com/597105882): Change default to "" once the Finch config rolls
// out.
BASE_FEATURE_PARAM(
    std::string,
    kTaskLevelFeedbackFormUrl,
    &kLaunchpad,
    "https://docs.google.com/forms/d/e/"
    "1FAIpQLSdKC1R7AWz6L0rRlCsCkF9cT7Q4KqGCU8mfT2qNFyWscUVo8g/viewform");

// Enables client-side background task generation in `LaunchpadService`
// (on startup, sign-in/account changes, power resume, and periodically).
BASE_FEATURE_PARAM(bool, kBackgroundTaskGeneration, &kLaunchpad, true);

// Interval at which the client-side background task generation job runs.
BASE_FEATURE_PARAM(base::TimeDelta,
                   kBackgroundTaskGenerationInterval,
                   &kLaunchpad,
                   base::Days(1));

// Timeout for a manual or background task generation request, after which the
// request fails so later runs are not blocked indefinitely.
BASE_FEATURE_PARAM(base::TimeDelta,
                   kTaskGenerationTimeout,
                   &kLaunchpad,
                   base::Minutes(10));

// Maximum number of retries for background task generation on transient
// errors.
BASE_FEATURE_PARAM(int, kBackgroundTaskGenerationMaxRetries, &kLaunchpad, 2);

// Initial delay between retries for background task generation on transient
// errors.
BASE_FEATURE_PARAM(base::TimeDelta,
                   kBackgroundTaskGenerationRetryDelay,
                   &kLaunchpad,
                   base::Seconds(5));

// Maximum backoff delay between retries for background task generation on
// transient errors.
BASE_FEATURE_PARAM(base::TimeDelta,
                   kBackgroundTaskGenerationMaxRetryDelay,
                   &kLaunchpad,
                   base::Minutes(10));

bool IsBackgroundTaskGenerationEnabled() {
  return base::FeatureList::IsEnabled(kLaunchpad) &&
         kBackgroundTaskGeneration.Get();
}

}  // namespace launchpad::features
