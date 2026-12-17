// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_HISTORY_CORE_BROWSER_FEATURES_H_
#define COMPONENTS_HISTORY_CORE_BROWSER_FEATURES_H_

#include <limits.h>

#include <string>

#include "base/component_export.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "build/build_config.h"

namespace history {

// Organic Repeatable Queries
COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kOrganicRepeatableQueries);
COMPONENT_EXPORT(HISTORY_FEATURES)
extern const base::FeatureParam<int> kMaxNumRepeatableQueries;
COMPONENT_EXPORT(HISTORY_FEATURES)
extern const base::FeatureParam<bool> kScaleRepeatableQueriesScores;
COMPONENT_EXPORT(HISTORY_FEATURES)
extern const base::FeatureParam<bool> kPrivilegeRepeatableQueries;
COMPONENT_EXPORT(HISTORY_FEATURES)
extern const base::FeatureParam<bool> kRepeatableQueriesIgnoreDuplicateVisits;
COMPONENT_EXPORT(HISTORY_FEATURES)
extern const base::FeatureParam<int> kRepeatableQueriesMaxAgeDays;
COMPONENT_EXPORT(HISTORY_FEATURES)
extern const base::FeatureParam<int> kRepeatableQueriesMinVisitCount;

// When enabled, this feature flag begins populating the VisitedLinkDatabase
// with data.
COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kPopulateVisitedLinkDatabase);

// Most Visited Tiles scoring function changes.
COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kMostVisitedTilesNewScoring);

// List of values for |kMvtScoringParamRecencyFactor|
COMPONENT_EXPORT(HISTORY_FEATURES)
extern const char kMvtScoringParamRecencyFactor_Classic[];
COMPONENT_EXPORT(HISTORY_FEATURES)
extern const char kMvtScoringParamRecencyFactor_Decay[];
COMPONENT_EXPORT(HISTORY_FEATURES)
extern const char kMvtScoringParamRecencyFactor_DecayStaircase[];

COMPONENT_EXPORT(HISTORY_FEATURES)
extern const base::FeatureParam<std::string> kMvtScoringParamRecencyFactor;

COMPONENT_EXPORT(HISTORY_FEATURES)
extern const base::FeatureParam<double> kMvtScoringParamDecayPerDay;

COMPONENT_EXPORT(HISTORY_FEATURES)
extern const base::FeatureParam<int> kMvtScoringParamDailyVisitCountCap;

COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kRazeOldHistoryDatabase);

COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kBrowsingHistoryCollapsibleDayCards);

COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kBrowsingHistorySimilarVisitsGrouping);

// Do not check this feature directly; use
// `IsBrowsingHistoryFilterByDeviceEnabled()` instead.
COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kBrowsingHistoryFilterByDevice);

COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kBrowsingHistoryFilterByDomain);

COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kBrowsingHistoryFilterByDomainV2);

COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kBrowsingHistoryFilterByTime);

COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kBrowsingHistoryFilterSelectChip);

COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kBrowsingHistoryFilterByActor);

// Returns true if browsing history filtering by device is enabled.
COMPONENT_EXPORT(HISTORY_FEATURES)
bool IsBrowsingHistoryFilterByDeviceEnabled();

COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kHistoryDatabaseWriteAheadLogging);

// Defers HistoryBackend initialization to after startup or until it is needed.
COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kDeferHistoryBackendInit);

// If enabled, reports database metrics related to history clusters. Disabled
// by default so that not all clients pay the cost of computing the metrics.
COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kHistoryReportClusterDatabaseMetrics);

// When enabled, replaces the 1 + 2N SQLite query loop in
// HistoryBackend::QueryHistoryBasic with a two-phase batched fetch strategy.
COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kHistoryQueryBatchedLookups);

// Enabled by default; this is a kill switch. When enabled,
// `BrowsingHistoryService` retries a Web History request that failed or timed
// out, with exponential backoff, instead of returning a page that made no
// progress (a continuation that moved no end time, or an empty first page) to
// the driver. The delays are set by the FeatureParams below.
COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kBrowsingHistoryRetryWebHistory);

// Delay before the first Web History retry. Doubles after each failed retry.
COMPONENT_EXPORT(HISTORY_FEATURES)
extern const base::FeatureParam<base::TimeDelta>
    kBrowsingHistoryRetryWebHistoryInitialDelay;

// Upper bound for the Web History retry delay.
COMPONENT_EXPORT(HISTORY_FEATURES)
extern const base::FeatureParam<base::TimeDelta>
    kBrowsingHistoryRetryWebHistoryMaxDelay;

// When true (and `kBrowsingHistoryRetryWebHistory` is enabled), empty first
// pages whose Web History request failed or timed out are also held back and
// retried instead of being returned immediately.
COMPONENT_EXPORT(HISTORY_FEATURES)
extern const base::FeatureParam<bool>
    kBrowsingHistoryRetryWebHistoryEmptyFirstPage;

// If enabled, `TopSitesBackend` runs initial database setup and the initial
// MostVisited read at `USER_BLOCKING` priority, then lowers its task runner to
// `USER_VISIBLE` priority for subsequent background updates.
COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kTopSitesUserBlockingInit);

// When enabled, `HistoryBackend::QueryHistoryText()` reads matching URLs newest
// first and stops once it holds `max_count` visits that no unread URL can beat.
COMPONENT_EXPORT(HISTORY_FEATURES)
BASE_DECLARE_FEATURE(kHistoryQueryTextEarlyTermination);

}  // namespace history

#endif  // COMPONENTS_HISTORY_CORE_BROWSER_FEATURES_H_
