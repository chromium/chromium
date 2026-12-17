// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/history/core/browser/features.h"

#include "base/time/time.h"
#include "build/build_config.h"
#include "components/history/core/browser/top_sites_constants.h"

namespace history {
namespace {
constexpr auto is_android = !!BUILDFLAG(IS_ANDROID);
constexpr auto kOrganicRepeatableQueriesDefaultValue =
    base::FEATURE_DISABLED_BY_DEFAULT;

// Specifies the scaling behavior, i.e. whether the relevance scales of the
// top sites and repeatable queries should be first aligned.
// The default behavior is to mix the two lists as is.
constexpr bool kScaleRepeatableQueriesScoresDefaultValue = is_android;

// Defines the maximum number of repeatable queries that can be shown.
// The default behavior is having no limit, i.e., the number of the tiles.
constexpr int kMaxNumRepeatableQueriesDefaultValue =
    BUILDFLAG(IS_ANDROID) ? 4 : kTopSitesNumber;
}  // namespace

// If enabled, the most repeated queries from the user browsing history are
// shown in the Most Visited tiles.
BASE_FEATURE(kOrganicRepeatableQueries, kOrganicRepeatableQueriesDefaultValue);

// The maximum number of repeatable queries to show in the Most Visited tiles.
const base::FeatureParam<int> kMaxNumRepeatableQueries(
    &kOrganicRepeatableQueries,
    "MaxNumRepeatableQueries",
    kMaxNumRepeatableQueriesDefaultValue);

// Whether the scores for the repeatable queries and the most visited sites
// should first be scaled to an equivalent range before mixing.
const base::FeatureParam<bool> kScaleRepeatableQueriesScores(
    &kOrganicRepeatableQueries,
    "ScaleRepeatableQueriesScores",
    kScaleRepeatableQueriesScoresDefaultValue);

// Whether a repeatable query should precede a most visited site with equal
// score. The default behavior is for the sites to precede the queries.
// Used for tie-breaking, especially when kScaleRepeatableQueriesScores is true.
const base::FeatureParam<bool> kPrivilegeRepeatableQueries(
    &kOrganicRepeatableQueries,
    "PrivilegeRepeatableQueries",
    false);

// Whether duplicative visits should be ignored for the repeatable queries. A
// duplicative visit is a visit to the same search term in an interval smaller
// than kAutocompleteDuplicateVisitIntervalThreshold.
const base::FeatureParam<bool> kRepeatableQueriesIgnoreDuplicateVisits(
    &kOrganicRepeatableQueries,
    "RepeatableQueriesIgnoreDuplicateVisits",
    is_android);

// The maximum number of days since the last visit (in days) in order for a
// search query to considered as a repeatable query.
const base::FeatureParam<int> kRepeatableQueriesMaxAgeDays(
    &kOrganicRepeatableQueries,
    "RepeatableQueriesMaxAgeDays",
    90);

// The minimum number of visits for a search query to considered as a
// repeatable query.
const base::FeatureParam<int> kRepeatableQueriesMinVisitCount(
    &kOrganicRepeatableQueries,
    "RepeatableQueriesMinVisitCount",
    is_android ? 6 : 1);

BASE_FEATURE(kPopulateVisitedLinkDatabase, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, uses new scoring function for Most Visited Tiles computation.
BASE_FEATURE(kMostVisitedTilesNewScoring,
             is_android ? base::FEATURE_ENABLED_BY_DEFAULT
                        : base::FEATURE_DISABLED_BY_DEFAULT);

constexpr char kMvtScoringParamRecencyFactor_Classic[] = "default";
constexpr char kMvtScoringParamRecencyFactor_Decay[] = "decay";
constexpr char kMvtScoringParamRecencyFactor_DecayStaircase[] =
    "decay_staircase";

// The name of the recency factor strategy to use for MVT computation.
constexpr base::FeatureParam<std::string> kMvtScoringParamRecencyFactor{
    &kMostVisitedTilesNewScoring, "recency_factor",
#if BUILDFLAG(IS_ANDROID)
    kMvtScoringParamRecencyFactor_DecayStaircase};
#else
    kMvtScoringParamRecencyFactor_Classic};
#endif  // BUILDFLAG(IS_ANDROID)

// The per-day decay factor for each visit, used by "decay" only.
constexpr base::FeatureParam<double> kMvtScoringParamDecayPerDay{
    &kMostVisitedTilesNewScoring, "decay_per_day", 1.0};

// The cap to daily visit count for each segment, used by {"decay",
// "decay_staircase"}.
constexpr base::FeatureParam<int> kMvtScoringParamDailyVisitCountCap{
    &kMostVisitedTilesNewScoring, "daily_visit_count_cap",
#if BUILDFLAG(IS_ANDROID)
    10};
#else
    INT_MAX};
#endif  // BUILDFLAG(IS_ANDROID)

// If enabled, very old history databases that cannot be migrated are deleted.
BASE_FEATURE(kRazeOldHistoryDatabase,
             base::FeatureState::FEATURE_ENABLED_BY_DEFAULT);

// Enables collapsing and expanding day cards in chrome://history.
BASE_FEATURE(kBrowsingHistoryCollapsibleDayCards,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables improved chrome://history de-duplication logic, this includes
// grouping entries by hostname and title per day.
BASE_FEATURE(kBrowsingHistorySimilarVisitsGrouping,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables browser history filtering by device. Do not check this feature
// directly; use `IsBrowsingHistoryFilterByDeviceEnabled()` instead.
BASE_FEATURE(kBrowsingHistoryFilterByDevice,
#if BUILDFLAG(IS_IOS)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

// Enables browser history filtering by domain on desktop.
BASE_FEATURE(kBrowsingHistoryFilterByDomain, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables V2 of browser history filtering by domain.
BASE_FEATURE(kBrowsingHistoryFilterByDomainV2,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables browser history filtering by time.
BASE_FEATURE(kBrowsingHistoryFilterByTime, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables a custom dropdown filter chip instead of native select dropdowns for
// desktop browsing history filters.
BASE_FEATURE(kBrowsingHistoryFilterSelectChip,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables browser history filtering by actor on Android and iOS. On desktop
// this changes the existing actor filter UI to dropdown menu.
BASE_FEATURE(kBrowsingHistoryFilterByActor,
#if BUILDFLAG(IS_IOS)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

bool IsBrowsingHistoryFilterByDeviceEnabled() {
  return base::FeatureList::IsEnabled(kBrowsingHistoryFilterByDevice);
}

// Enables WAL (Write-Ahead Logging) mode on the main history database
// and opens the InMemoryHistoryDB with PRAGMA locking_mode=NORMAL (a
// prerequisite for WAL mode on the main database).
// On Fuchsia, only enables the in-memory DB locking_mode change.
BASE_FEATURE(kHistoryDatabaseWriteAheadLogging,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Defers HistoryBackend initialization to after startup or until it is needed.
BASE_FEATURE(kDeferHistoryBackendInit, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, reports database metrics related to history clusters. Disabled
// by default so that not all clients pay the cost of computing the metrics.
BASE_FEATURE(kHistoryReportClusterDatabaseMetrics,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kHistoryQueryBatchedLookups, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kBrowsingHistoryRetryWebHistory, base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<base::TimeDelta>
    kBrowsingHistoryRetryWebHistoryInitialDelay{
        &kBrowsingHistoryRetryWebHistory, "initial_delay", base::Seconds(2)};

const base::FeatureParam<base::TimeDelta>
    kBrowsingHistoryRetryWebHistoryMaxDelay{&kBrowsingHistoryRetryWebHistory,
                                            "max_delay", base::Hours(4)};

const base::FeatureParam<bool> kBrowsingHistoryRetryWebHistoryEmptyFirstPage{
    &kBrowsingHistoryRetryWebHistory, "retry_empty_first_page", true};

BASE_FEATURE(kTopSitesUserBlockingInit, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kHistoryQueryTextEarlyTermination,
             base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace history
