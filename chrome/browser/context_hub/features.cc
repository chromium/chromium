// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/features.h"

#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-features.h"

namespace context_hub::features {

BASE_FEATURE(kContextHub, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kAutoTodosTimeoutSeconds,
                   &browser::context_hub::mojom::kAutoTodos,
                   "auto_todos_timeout_seconds",
                   base::Seconds(30));

BASE_FEATURE_PARAM(base::TimeDelta,
                   kTabBasedTodosInactivityThreshold,
                   &browser::context_hub::mojom::kAutoTodos,
                   "tab_based_todos_inactivity_threshold",
                   base::Hours(1));

BASE_FEATURE_PARAM(base::TimeDelta,
                   kTabLoadTimeout,
                   &browser::context_hub::mojom::kAutoTodos,
                   "tab_load_timeout",
                   base::Seconds(7));

BASE_FEATURE_PARAM(base::TimeDelta,
                   kFirstPartyAutoTodosInterval,
                   &browser::context_hub::mojom::kAutoTodos,
                   "first_party_auto_todos_interval",
                   base::Days(1));

BASE_FEATURE_PARAM(int,
                   kFirstPartyAutoTodosMaxRetries,
                   &browser::context_hub::mojom::kAutoTodos,
                   "first_party_auto_todos_max_retries",
                   2);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kFirstPartyAutoTodosRetryDelay,
                   &browser::context_hub::mojom::kAutoTodos,
                   "first_party_auto_todos_retry_delay",
                   base::Seconds(5));

BASE_FEATURE_PARAM(size_t,
                   kMaxTodoFeedbackCacheSize,
                   &browser::context_hub::mojom::kAutoTodos,
                   "max_todo_feedback_cache_size",
                   50);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kAutoTodosCacheTTL,
                   &browser::context_hub::mojom::kAutoTodos,
                   "auto_todos_cache_ttl",
                   base::Days(30));

BASE_FEATURE(kMemoryBanks, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(size_t,
                   kMaxMemoryBankEntries,
                   &kMemoryBanks,
                   "max_memory_bank_entries",
                   100);

BASE_FEATURE_PARAM(size_t,
                   kMaxMemoryBankChatHistoryTurns,
                   &kMemoryBanks,
                   20);

BASE_FEATURE_PARAM(size_t, kMaxMemoryBankChatImages, &kMemoryBanks, 10);

BASE_FEATURE_PARAM(int, kMaxMemoryBankChatImageDimension, &kMemoryBanks, 1024);

BASE_FEATURE_PARAM(double, kMemoryBankSearchScoreThreshold, &kMemoryBanks, 0.7);

BASE_FEATURE_PARAM(size_t, kMaxMemoryBankSearchResults, &kMemoryBanks, 10);

BASE_FEATURE(kMemoryBankImageCaptions, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(int,
                   kMaxTabGroups,
                   &browser::context_hub::mojom::kAutoTabGroups,
                   "max_tab_groups",
                   50);

BASE_FEATURE_PARAM(size_t,
                   kMaxTabGroupChatHistoryTurns,
                   &browser::context_hub::mojom::kAutoTabGroups,
                   "max_tab_group_chat_history_turns",
                   20);

BASE_FEATURE(kContextHubDatabaseStorage, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kContextHubTabContextSyncStorage,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kSmartSearchTimeout,
                   &browser::context_hub::mojom::kSmartSearch,
                   "smart_search_timeout",
                   base::Seconds(15));

BASE_FEATURE_PARAM(base::TimeDelta,
                   kProjectResumeTimeout,
                   &browser::context_hub::mojom::kProjectResume,
                   base::Minutes(10));

BASE_FEATURE_PARAM(base::TimeDelta,
                   kProjectResumeCacheTtl,
                   &browser::context_hub::mojom::kProjectResume,
                   base::Hours(24));

BASE_FEATURE_PARAM(bool,
                   kTopicsFishfoodFeedback,
                   &browser::context_hub::mojom::kTopics,
                   "fishfood_feedback",
                   false);

BASE_FEATURE_PARAM(
    std::string,
    kTopicsFeedbackFormUrl,
    &browser::context_hub::mojom::kTopics,
    "feedback_form_url",
    "https://docs.google.com/forms/d/e/"
    "1FAIpQLScveRiPPpd8I1qCa042yaHr8dj7AphFLtMlzh_WYjkDB1vjMQ/viewform");

BASE_FEATURE_PARAM(bool,
                   kRecordReplayUseDedicatedMes,
                   &browser::context_hub::mojom::kRecordReplay,
                   "use_dedicated_mes",
                   false);

}  // namespace context_hub::features
