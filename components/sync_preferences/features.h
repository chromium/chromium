// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_PREFERENCES_FEATURES_H_
#define COMPONENTS_SYNC_PREFERENCES_FEATURES_H_

#include "base/feature_list.h"

namespace sync_preferences::features {

// Enables the CrossDevicePrefTracker, a KeyedService for tracking select
// non-syncing Prefs across a user's devices.
BASE_DECLARE_FEATURE(kEnableCrossDevicePrefTracker);

// Enables additional logging for the CrossDevicePrefTracker and related code.
//
// TODO(crbug.com/485956752): Remove this flag and all associated log statements
// once `CrossDevicePrefTracker` debugging is complete and the feature is
// stable.
BASE_DECLARE_FEATURE(kCrossDevicePrefTrackerExtraLogs);

// Propagates remote entry removals to the local store for mergeable prefs
// (crbug.com/571967962).
BASE_DECLARE_FEATURE(kSyncUnmergeRemotePrefRemovals);

// Kill switch for allowing first writes of always-syncing priority prefs to the
// account store when Settings is off.
// TODO(crbug.com/599693386): Remove after confirming no regressions.
BASE_DECLARE_FEATURE(kSyncWriteAlwaysSyncingPriorityPrefsWhenActive);

}  // namespace sync_preferences::features

#endif  // COMPONENTS_SYNC_PREFERENCES_FEATURES_H_
