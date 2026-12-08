// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXT_HUB_FEATURES_H_
#define CHROME_BROWSER_CONTEXT_HUB_FEATURES_H_

#include <string>

#include "base/feature_list.h"
#include "base/time/time.h"

namespace context_hub::features {

// The main feature flag for the Context Hub service. When disabled,
// all Context Hub features and services are turned off.
BASE_DECLARE_FEATURE(kContextHub);

// Overrides the timeout of the Context Memory Service FetchContext call.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kAutoTodosTimeoutSeconds);

// Overrides the inactivity threshold for tab-based todos generation.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kTabBasedTodosInactivityThreshold);

// Overrides the timeout for waiting for a tab to finish loading before
// extracting page content for tab-based todos.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kTabLoadTimeout);

// The interval at which the first-party AutoTodos background job runs.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kFirstPartyAutoTodosInterval);

// The maximum number of retries for first-party AutoTodos generation on
// transient errors.
BASE_DECLARE_FEATURE_PARAM(int, kFirstPartyAutoTodosMaxRetries);

// The initial delay between retries for first-party AutoTodos generation.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kFirstPartyAutoTodosRetryDelay);

// The maximum number of items stored in the todo feedback cache.
BASE_DECLARE_FEATURE_PARAM(size_t, kMaxTodoFeedbackCacheSize);

// The time-to-live (TTL) for auto todos stored in the cache.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kAutoTodosCacheTTL);

// The feature flag for the Memory Banks feature in Context Hub.
BASE_DECLARE_FEATURE(kMemoryBanks);

// The maximum number of entries to keep in Memory Banks storage.
BASE_DECLARE_FEATURE_PARAM(size_t, kMaxMemoryBankEntries);

// The maximum number of turns stored in the memory bank chat history cache.
BASE_DECLARE_FEATURE_PARAM(size_t, kMaxMemoryBankChatHistoryTurns);

// The maximum number of image entries per memory bank chat request whose images
// are fetched and attached to the request. Any other image entries are sent
// without image bytes.
BASE_DECLARE_FEATURE_PARAM(size_t, kMaxMemoryBankChatImages);

// The maximum width and height, in pixels, of each image attached to a memory
// bank chat request. Larger images are downscaled to fit, preserving their
// aspect ratio, before they are PNG-encoded; non-positive values disable
// downscaling.
BASE_DECLARE_FEATURE_PARAM(int, kMaxMemoryBankChatImageDimension);

// The minimum similarity score a memory bank entry must reach to be returned by
// semantic search. Defaults to 0.7.
BASE_DECLARE_FEATURE_PARAM(double, kMemoryBankSearchScoreThreshold);

// The maximum number of entries returned by memory bank semantic search.
BASE_DECLARE_FEATURE_PARAM(size_t, kMaxMemoryBankSearchResults);

// Enables generating on-device visual captions and including them when
// computing passage embeddings for image memory bank entries.
BASE_DECLARE_FEATURE(kMemoryBankImageCaptions);

// The maximum number of tab groups stored in the in-memory tab group store.
BASE_DECLARE_FEATURE_PARAM(int, kMaxTabGroups);

// The maximum number of turns stored in the tab group chat history cache.
BASE_DECLARE_FEATURE_PARAM(size_t, kMaxTabGroupChatHistoryTurns);

// The feature flag for using SQLite database storage for Context Hub.
// When disabled, Memory Banks will use in-memory storage if MemoryBanks
// feature is enabled.
BASE_DECLARE_FEATURE(kContextHubDatabaseStorage);

// The feature flag for using TabContextSyncService storage for Memory Banks.
// When enabled alongside Memory Banks feature, Memory Banks will use
// TabContextSyncMemoryBank. If Memory Banks is enabled but this flag is false,
// the impl will proceed to check the kContextHubDatabaseStorage flag above.
BASE_DECLARE_FEATURE(kContextHubTabContextSyncStorage);

// Overrides the timeout of the Context Memory Service FetchContext call for
// smart search.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kSmartSearchTimeout);

// Overrides the timeout of the Context Memory Service `FetchContext()` call
// for Project Resume. Defaults to 10 minutes since server-side synthesis
// across Gmail, Calendar, and Drive can take several minutes.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kProjectResumeTimeout);

// The time-to-live (TTL) for Project Resume cards stored in the in-memory
// cache.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kProjectResumeCacheTtl);

// Whether the fishfood feedback UI and export flow are enabled for Topics.
BASE_DECLARE_FEATURE_PARAM(bool, kTopicsFishfoodFeedback);

// URL of the Google Form where raters upload exported Topics feedback JSON.
BASE_DECLARE_FEATURE_PARAM(std::string, kTopicsFeedbackFormUrl);

// Whether Record and Replay uses the dedicated `kRecordReplay` MES feature and
// `RecordReplayRequest`/`RecordReplayResponse` protos instead of the legacy
// `kContextHub` path.
BASE_DECLARE_FEATURE_PARAM(bool, kRecordReplayUseDedicatedMes);

}  // namespace context_hub::features

#endif  // CHROME_BROWSER_CONTEXT_HUB_FEATURES_H_
