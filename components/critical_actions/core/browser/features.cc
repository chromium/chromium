// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/critical_actions/core/browser/features.h"

#include <cstddef>

#include "base/feature_list.h"

namespace critical_actions::features {

BASE_FEATURE(kCriticalActionHistory, base::FEATURE_DISABLED_BY_DEFAULT);

// Default capacity of 200 provides room for active tab switching and
// concurrent subframe navigations while keeping memory footprint low.
// TODO(b/535078652): Register a histogram to see the usage of LRU cache to set
// up an optimum value for max capacity.
const base::FeatureParam<size_t> kMaxNavigationCacheCapacity{
    &kCriticalActionHistory, "max_navigation_cache_capacity", 200};

// TODO(b/535078652): Register a histogram to see the usage of LRU cache to set
// up an optimum value for max capacity.
const base::FeatureParam<size_t> kMaxVisitToActionsCacheCapacity{
    &kCriticalActionHistory, "max_visit_to_actions_cache_capacity", 200};

// TODO(b/535078652): Register a histogram to see the usage of LRU cache to set
// up an optimum value for max capacity.
const base::FeatureParam<size_t> kMaxTaskToConversationCacheCapacity{
    &kCriticalActionHistory, "max_task_to_conversation_cache_capacity", 200};

// TODO(b/535078652): Register a histogram to see the usage of LRU cache to set
// up an optimum value for max capacity.
const base::FeatureParam<size_t> kMaxTaskToCriticalActionIdsCacheCapacity{
    &kCriticalActionHistory, "max_task_to_critical_action_ids_cache_capacity",
    200};

// TODO(b/535078652): Register a histogram to see the usage of LRU cache to set
// up an optimum value for max capacity.
const base::FeatureParam<size_t> kMaxTaskToAnchorCacheCapacity{
    &kCriticalActionHistory, "max_task_to_anchor_cache_capacity", 200};

// Deletions are only queued during the busy lock retry window (at most ~40s),
// so these defaults only bound memory: 100'000 visit IDs take ~800 KB.
// TODO(crbug.com/585093572): Record how many deletions are queued and dropped
// to tune these values.
const base::FeatureParam<int> kMaxPendingDeletions{&kCriticalActionHistory,
                                                   "max_pending_deletions",
                                                   kDefaultMaxPendingDeletions};

const base::FeatureParam<int> kMaxPendingVisitIds{&kCriticalActionHistory,
                                                  "max_pending_visit_ids",
                                                  kDefaultMaxPendingVisitIds};

// LINT.IfChange(IsChatLinkoutsEnabled)
const base::FeatureParam<bool> kEnableChatLinkouts{
    &kCriticalActionHistory, "enable_chat_linkouts", true};

bool IsChatLinkoutsEnabled() {
  return base::FeatureList::IsEnabled(kCriticalActionHistory) &&
         kEnableChatLinkouts.Get();
}
// LINT.ThenChange(//chrome/browser/history/java/src/org/chromium/chrome/browser/history/HistoryFeatures.java:IsChatLinkoutsEnabled)

const base::FeatureParam<bool> kEnableTurnIdBasedChatLinkouts{
    &kCriticalActionHistory, "enable_turn_id_based_chat_linkouts", false};

bool IsTurnIdBasedChatLinkoutsEnabled() {
  return IsChatLinkoutsEnabled() && kEnableTurnIdBasedChatLinkouts.Get();
}

}  // namespace critical_actions::features
