// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/launchpad/features.h"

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
}  // namespace launchpad::features
