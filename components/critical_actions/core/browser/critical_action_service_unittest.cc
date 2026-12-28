// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/critical_actions/core/browser/critical_action_service.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/field_trial_params.h"
#include "base/rand_util.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "components/critical_actions/core/browser/critical_action_service_observer.h"
#include "components/critical_actions/core/browser/critical_action_test_utils.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "components/critical_actions/core/browser/features.h"
#include "components/history/core/browser/history_types.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace critical_actions {

namespace {

constexpr int kNewChain = ui::PAGE_TRANSITION_LINK |
                          ui::PAGE_TRANSITION_CHAIN_START |
                          ui::PAGE_TRANSITION_CHAIN_END;
constexpr int kServerRedirectChainEnd = ui::PAGE_TRANSITION_LINK |
                                        ui::PAGE_TRANSITION_SERVER_REDIRECT |
                                        ui::PAGE_TRANSITION_CHAIN_END;
constexpr int kClientRedirectChainEnd = ui::PAGE_TRANSITION_LINK |
                                        ui::PAGE_TRANSITION_CLIENT_REDIRECT |
                                        ui::PAGE_TRANSITION_CHAIN_END;

constexpr char kServerInRedirectActor[] =
    "CriticalActions.EventLoggedInRedirect.ServerRedirect.Actor";
constexpr char kClientInRedirectActor[] =
    "CriticalActions.EventLoggedInRedirect.ClientRedirect.Actor";

// Optionally enables `kCriticalActionHistory` with the given params for as long
// as it is alive.
class ScopedCriticalActionHistoryFeature {
 public:
  ScopedCriticalActionHistoryFeature() = default;
  explicit ScopedCriticalActionHistoryFeature(base::FieldTrialParams params) {
    feature_list_.InitAndEnableFeatureWithParameters(
        features::kCriticalActionHistory, params);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Records the notifications it gets from `CriticalActionService`.
class RecordingObserver : public CriticalActionServiceObserver {
 public:
  struct Notification {
    CriticalActionEntry entry;
    std::optional<int64_t> navigation_id;
  };

  const std::vector<Notification>& notifications() const {
    return notifications_;
  }

  // CriticalActionServiceObserver:
  void OnCriticalActionSubmitted(
      const CriticalActionEntry& entry,
      std::optional<int64_t> navigation_id) override {
    notifications_.push_back({entry, navigation_id});
  }

 private:
  std::vector<Notification> notifications_;
};

}  // namespace

class CriticalActionServiceTest : public testing::Test {
 public:
  CriticalActionServiceTest() = default;

 protected:
  // Enables `kCriticalActionHistory` with `critical_action_history_params`.
  // The feature list is set up before `task_environment_` exists and is
  // restored only after it is destroyed, so no thread pool thread can read
  // base::FeatureList while it is being changed.
  explicit CriticalActionServiceTest(
      base::FieldTrialParams critical_action_history_params)
      : feature_list_(std::move(critical_action_history_params)) {}

 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    db_path_ = temp_dir_.GetPath().AppendASCII("TestCriticalActions.db");
    backend_task_runner_ = base::ThreadPool::CreateSequencedTaskRunner(
        {base::MayBlock(), base::TaskPriority::USER_BLOCKING,
         base::TaskShutdownBehavior::BLOCK_SHUTDOWN});
    service_ =
        std::make_unique<CriticalActionService>(db_path_, backend_task_runner_);
  }

  void TearDown() override {
    if (service_) {
      service_->Shutdown();
      service_.reset();
    }
    task_environment_.RunUntilIdle();
  }

  CriticalActionEntry CreateDefaultEntry(
      ActionType action_type = ActionType::kFormFill,
      ActionSource source = ActionSource::kActor) {
    CriticalActionEntry entry;
    entry.critical_action_id =
        base::Uuid::GenerateRandomV4().AsLowercaseString();
    entry.timestamp = base::Time::Now();
    entry.action_type = action_type;
    entry.action_source = source;
    return entry;
  }

  // Simulates History notifying a visit. `nav_id` is std::nullopt for visits
  // that History reports without a navigation ID. The service only reads the
  // visit row and navigation ID, so the URL is a placeholder.
  void NotifyVisit(std::optional<int64_t> nav_id,
                   int64_t visit_id,
                   int transition,
                   int64_t referring_visit = history::kInvalidVisitID) {
    history::VisitRow row;
    row.visit_id = visit_id;
    row.referring_visit = referring_visit;
    row.transition = ui::PageTransitionFromInt(transition);
    service_->OnURLVisitedWithNavigationId(
        nullptr, history::VisitedURLInfo(
                     history::URLRow(GURL("https://example.com")), row,
                     history::VisitResponseCodeCategory::kNot404, nav_id));
  }

  std::optional<CriticalActionEntry> GetCriticalActionSync(
      std::string_view critical_action_id) {
    base::test::TestFuture<std::optional<CriticalActionEntry>> get_future;
    service_->GetCriticalAction(critical_action_id, get_future.GetCallback());
    return get_future.Get();
  }

  // Returns a view of pending actions currently queued for `navigation_id` in
  // `navigation_cache_` without copying them, so callers can inspect both the
  // sanitized `metadata` value and its allocated `capacity()`.
  base::span<const CriticalActionEntry> GetPendingActionsForNavigation(
      int64_t navigation_id) const {
    auto it = service_->navigation_cache_.Peek(navigation_id);
    if (it == service_->navigation_cache_.end()) {
      return {};
    }
    return it->second.pending_actions;
  }

  void FlushBackend() {
    base::test::TestFuture<void> flush_future;
    backend_task_runner_->PostTaskAndReply(FROM_HERE, base::DoNothing(),
                                           flush_future.GetCallback());
    ASSERT_TRUE(flush_future.Wait());
  }

  // Must be declared before `task_environment_`; see the constructor above.
  ScopedCriticalActionHistoryFeature feature_list_;
  base::test::TaskEnvironment task_environment_;
  base::ScopedTempDir temp_dir_;
  base::FilePath db_path_;
  scoped_refptr<base::SequencedTaskRunner> backend_task_runner_;
  std::unique_ptr<CriticalActionService> service_;
};

// Verifies end-to-end integration and that callbacks run on the main thread.
TEST_F(CriticalActionServiceTest, AddAndGetActionRunsOnMainThread) {
  CriticalActionEntry entry =
      CreateDefaultEntry(ActionType::kCredentialAccess, ActionSource::kUnknown);
  entry.visit_id = base::RandIntInclusive(1, 1000000);
  entry.conversation_id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  entry.actor_task_id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  entry.metadata = "{\"scopes\": [\"profile\"]}";

  // AddCriticalAction does not have a callback (it is asynchronous
  // fire-and-forget). Because backend operations run on a sequenced task
  // runner, the subsequent GetCriticalAction is guaranteed to run after
  // AddCriticalAction completes.
  service_->AddCriticalAction(entry);

  base::test::TestFuture<std::optional<CriticalActionEntry>> get_future;
  scoped_refptr<base::SequencedTaskRunner> original_runner =
      base::SequencedTaskRunner::GetCurrentDefault();

  service_->GetCriticalAction(
      entry.critical_action_id,
      base::BindOnce(
          [](scoped_refptr<base::SequencedTaskRunner> original_runner,
             base::OnceCallback<void(std::optional<CriticalActionEntry>)>
                 callback,
             std::optional<CriticalActionEntry> retrieved) {
            EXPECT_TRUE(original_runner->RunsTasksInCurrentSequence());
            std::move(callback).Run(retrieved);
          },
          original_runner, get_future.GetCallback()));
  auto retrieved = get_future.Get();
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(*retrieved, entry);
}

// Verifies that service APIs behave gracefully after Service Shutdown.
TEST_F(CriticalActionServiceTest, CallsAfterShutdownGracefullyFail) {
  service_->Shutdown();

  const std::string action_id =
      base::Uuid::GenerateRandomV4().AsLowercaseString();
  CriticalActionEntry entry = CreateDefaultEntry();
  entry.critical_action_id = action_id;

  // The following calls should be safe no-ops and not crash.
  service_->AddCriticalAction(entry);
  service_->DeleteCriticalAction(action_id);
  service_->DeleteCriticalActionsInTimeRange(base::Time(), base::Time());
  service_->DeleteCriticalActionsByVisitIds({123, 456});
  service_->DeleteAllCriticalActions();

  base::test::TestFuture<std::optional<CriticalActionEntry>> get_future;
  service_->GetCriticalAction(action_id, get_future.GetCallback());
  EXPECT_FALSE(get_future.Get().has_value());

  task_environment_.RunUntilIdle();
}

// Verifies that the database is opened lazily: creating the service, reading,
// and History deletions (including expiry) do not create the database file, but
// the first persisted critical action does.
TEST_F(CriticalActionServiceTest, DatabaseCreatedOnFirstWrite) {
  FlushBackend();
  EXPECT_FALSE(base::PathExists(db_path_));

  CriticalActionEntry entry = CreateDefaultEntry();
  EXPECT_FALSE(GetCriticalActionSync(entry.critical_action_id).has_value());
  base::test::TestFuture<std::vector<CriticalActionEntry>> get_all_future;
  service_->GetCriticalActions(CriticalActionQueryOptions(),
                               get_all_future.GetCallback());
  EXPECT_TRUE(get_all_future.Get().empty());
  service_->OnHistoryDeletions(nullptr, history::DeletionInfo::ForAllHistory());
  // History's routine expiry of old visits, the most frequent deletion.
  service_->OnHistoryDeletions(
      nullptr, history::DeletionInfo(history::DeletionTimeRange::Invalid(),
                                     /*is_from_expiration=*/true,
                                     history::DeletionInfo::Reason::kOther,
                                     /*deleted_rows=*/{},
                                     /*deleted_visit_ids=*/{123, 456},
                                     /*favicon_urls=*/{},
                                     /*restrict_urls=*/std::nullopt));
  FlushBackend();
  EXPECT_FALSE(base::PathExists(db_path_));

  service_->AddCriticalAction(entry);
  EXPECT_TRUE(GetCriticalActionSync(entry.critical_action_id).has_value());
  EXPECT_TRUE(base::PathExists(db_path_));
}

TEST_F(CriticalActionServiceTest, DeleteAllHistoryDeletesEverything) {
  CriticalActionEntry entry = CreateDefaultEntry(ActionType::kCredentialAccess);
  service_->AddCriticalAction(entry);

  service_->OnHistoryDeletions(nullptr, history::DeletionInfo::ForAllHistory());

  base::test::TestFuture<std::optional<CriticalActionEntry>> get_future;
  service_->GetCriticalAction(entry.critical_action_id,
                              get_future.GetCallback());
  EXPECT_FALSE(get_future.Get().has_value());
}

TEST_F(CriticalActionServiceTest, DeleteAllHistoryDropsPendingActions) {
  base::HistogramTester histogram_tester;
  constexpr int64_t kNavId = 42;
  CriticalActionEntry entry = CreateDefaultEntry(ActionType::kFormFill);

  service_->AddCriticalActionWithNavigationId(entry, kNavId);
  service_->OnHistoryDeletions(nullptr, history::DeletionInfo::ForAllHistory());
  NotifyVisit(kNavId, /*visit_id=*/100, kNewChain);

  base::test::TestFuture<std::vector<CriticalActionEntry>> get_all_future;
  service_->GetCriticalActions({}, get_all_future.GetCallback());
  EXPECT_TRUE(get_all_future.Get().empty());
  histogram_tester.ExpectTotalCount(
      "CriticalActions.VisitIdResolutionOutcome.Actor", 0);
}

TEST_F(CriticalActionServiceTest,
       DeleteAllHistoryClearsResolvedVisitIdsAndRedirectMetrics) {
  base::HistogramTester histogram_tester;
  constexpr int64_t kOldNavId = 42;
  constexpr int64_t kNewNavId = 99;
  constexpr int64_t kRedirectNavId = 100;
  constexpr int64_t kReusedVisitId = 1;

  NotifyVisit(kOldNavId, kReusedVisitId, kNewChain);
  CriticalActionEntry before_wipe = CreateDefaultEntry(ActionType::kFormFill);
  service_->AddCriticalActionWithNavigationId(before_wipe, kOldNavId);
  ASSERT_TRUE(
      GetCriticalActionSync(before_wipe.critical_action_id).has_value());

  service_->OnHistoryDeletions(nullptr, history::DeletionInfo::ForAllHistory());

  // Simulate History dropping/recreating the visits table and reusing visit ID
  // 1 for an unrelated new navigation that later client-redirects.
  NotifyVisit(kNewNavId, kReusedVisitId, kNewChain);
  NotifyVisit(kRedirectNavId, /*visit_id=*/2, kClientRedirectChainEnd,
              /*referring_visit=*/kReusedVisitId);
  histogram_tester.ExpectTotalCount(kClientInRedirectActor, 0);

  // A new action on the tab left open across the wipe must not attach to the
  // reused visit ID of the unrelated navigation.
  CriticalActionEntry after_wipe = CreateDefaultEntry(ActionType::kDownload);
  service_->AddCriticalActionWithNavigationId(after_wipe, kOldNavId);
  EXPECT_FALSE(
      GetCriticalActionSync(after_wipe.critical_action_id).has_value());
}

TEST_F(CriticalActionServiceTest,
       DeleteAllCriticalActionsClearsConversationAndDeferredCaches) {
  base::HistogramTester histogram_tester;
  service_->SetCriticalActionsConversationId({"task_cached"}, "conv_old");

  CriticalActionEntry deferred = CreateDefaultEntry();
  deferred.actor_task_id = "task_deferred";
  service_->AddCriticalAction(deferred);

  service_->DeleteAllCriticalActions();

  // Deferred entry was dropped from memory so it is not backfilled.
  service_->SetCriticalActionsConversationId({"task_deferred"}, "conv_late");
  histogram_tester.ExpectTotalCount(
      "CriticalActions.ConversationIdDeferredResolutionOutcome.Actor", 0);

  // Cached task -> conversation mapping was also cleared.
  CriticalActionEntry after_wipe = CreateDefaultEntry();
  after_wipe.actor_task_id = "task_cached";
  service_->AddCriticalAction(after_wipe);

  std::optional<CriticalActionEntry> retrieved =
      GetCriticalActionSync(after_wipe.critical_action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_TRUE(retrieved->conversation_id.empty());
  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationIdResolutionOutcome.Actor",
      ConversationIdResolutionOutcome::kResolvedFromCache, 0);
}

TEST_F(CriticalActionServiceTest, DeleteCriticalActionPrunesPendingCaches) {
  base::HistogramTester histogram_tester;
  constexpr int64_t kNavId = 42;
  constexpr int64_t kVisitId = 100;
  constexpr int64_t kSoleNavId = 43;
  constexpr int64_t kSoleVisitId = 101;
  constexpr int64_t kResolvedNavId = 44;
  constexpr int64_t kResolvedVisitId = 200;

  CriticalActionEntry nav_deleted = CreateDefaultEntry();
  CriticalActionEntry nav_kept = CreateDefaultEntry();
  CriticalActionEntry nav_sole_deleted = CreateDefaultEntry();
  service_->AddCriticalActionWithNavigationId(nav_deleted, kNavId);
  service_->AddCriticalActionWithNavigationId(nav_kept, kNavId);
  service_->AddCriticalActionWithNavigationId(nav_sole_deleted, kSoleNavId);

  // Pre-resolve a navigation and persist an action on it so the cache entry
  // has `visit_id` set and empty `pending_actions`.
  NotifyVisit(kResolvedNavId, kResolvedVisitId, kNewChain);
  CriticalActionEntry resolved_deleted = CreateDefaultEntry();
  service_->AddCriticalActionWithNavigationId(resolved_deleted, kResolvedNavId);

  service_->DeleteCriticalAction(nav_deleted.critical_action_id);
  service_->DeleteCriticalAction(nav_sole_deleted.critical_action_id);
  service_->DeleteCriticalAction(resolved_deleted.critical_action_id);
  NotifyVisit(kNavId, kVisitId, kNewChain);
  NotifyVisit(kSoleNavId, kSoleVisitId, kNewChain);

  EXPECT_FALSE(
      GetCriticalActionSync(nav_deleted.critical_action_id).has_value());
  EXPECT_FALSE(
      GetCriticalActionSync(nav_sole_deleted.critical_action_id).has_value());
  EXPECT_FALSE(
      GetCriticalActionSync(resolved_deleted.critical_action_id).has_value());
  std::optional<CriticalActionEntry> retrieved_nav_kept =
      GetCriticalActionSync(nav_kept.critical_action_id);
  ASSERT_TRUE(retrieved_nav_kept.has_value());
  EXPECT_EQ(retrieved_nav_kept->visit_id, kVisitId);

  // Already-resolved navigation remains cached after single-action delete.
  CriticalActionEntry after_delete_on_resolved = CreateDefaultEntry();
  service_->AddCriticalActionWithNavigationId(after_delete_on_resolved,
                                              kResolvedNavId);
  std::optional<CriticalActionEntry> retrieved_after_delete =
      GetCriticalActionSync(after_delete_on_resolved.critical_action_id);
  ASSERT_TRUE(retrieved_after_delete.has_value());
  EXPECT_EQ(retrieved_after_delete->visit_id, kResolvedVisitId);

  CriticalActionEntry conv_deleted = CreateDefaultEntry();
  conv_deleted.actor_task_id = "task_1";
  CriticalActionEntry conv_kept = CreateDefaultEntry();
  conv_kept.actor_task_id = "task_1";
  CriticalActionEntry conv_sole_deleted = CreateDefaultEntry();
  conv_sole_deleted.actor_task_id = "task_sole";
  service_->AddCriticalAction(conv_deleted);
  service_->AddCriticalAction(conv_kept);
  service_->AddCriticalAction(conv_sole_deleted);
  service_->DeleteCriticalAction(conv_deleted.critical_action_id);
  service_->DeleteCriticalAction(conv_sole_deleted.critical_action_id);
  service_->SetCriticalActionsConversationId({"task_sole", "task_1"}, "conv_1");

  EXPECT_FALSE(
      GetCriticalActionSync(conv_deleted.critical_action_id).has_value());
  EXPECT_FALSE(
      GetCriticalActionSync(conv_sole_deleted.critical_action_id).has_value());
  std::optional<CriticalActionEntry> retrieved_conv_kept =
      GetCriticalActionSync(conv_kept.critical_action_id);
  ASSERT_TRUE(retrieved_conv_kept.has_value());
  EXPECT_EQ(retrieved_conv_kept->conversation_id, "conv_1");
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.ConversationIdDeferredResolutionOutcome.Actor",
      ConversationIdDeferredResolutionOutcome::kBackfilled, 1);
}

TEST_F(CriticalActionServiceTest,
       DeleteCriticalActionsInTimeRangePrunesPendingCaches) {
  base::HistogramTester histogram_tester;
  const base::Time start = base::Time::Now();
  const base::Time end = start + base::Minutes(10);
  constexpr int64_t kNavId = 42;
  constexpr int64_t kVisitId = 100;
  constexpr int64_t kSoleNavId = 43;
  constexpr int64_t kSoleVisitId = 101;
  constexpr int64_t kResolvedNavId = 44;
  constexpr int64_t kResolvedVisitId = 200;

  // Test half-open `[start, end)` boundaries: `start - 1us` is kept, `start`
  // is pruned, and `end` is kept.
  CriticalActionEntry nav_before_start = CreateDefaultEntry();
  nav_before_start.timestamp = start - base::Microseconds(1);
  CriticalActionEntry nav_at_start = CreateDefaultEntry();
  nav_at_start.timestamp = start;
  CriticalActionEntry nav_at_end = CreateDefaultEntry();
  nav_at_end.timestamp = end;
  CriticalActionEntry nav_sole_at_start = CreateDefaultEntry();
  nav_sole_at_start.timestamp = start;
  service_->AddCriticalActionWithNavigationId(nav_before_start, kNavId);
  service_->AddCriticalActionWithNavigationId(nav_at_start, kNavId);
  service_->AddCriticalActionWithNavigationId(nav_at_end, kNavId);
  service_->AddCriticalActionWithNavigationId(nav_sole_at_start, kSoleNavId);

  NotifyVisit(kResolvedNavId, kResolvedVisitId, kNewChain);
  CriticalActionEntry resolved_at_start = CreateDefaultEntry();
  resolved_at_start.timestamp = start;
  service_->AddCriticalActionWithNavigationId(resolved_at_start,
                                              kResolvedNavId);

  CriticalActionEntry conv_before_start = CreateDefaultEntry();
  conv_before_start.actor_task_id = "task_1";
  conv_before_start.timestamp = start - base::Microseconds(1);
  CriticalActionEntry conv_at_start = CreateDefaultEntry();
  conv_at_start.actor_task_id = "task_1";
  conv_at_start.timestamp = start;
  CriticalActionEntry conv_at_end = CreateDefaultEntry();
  conv_at_end.actor_task_id = "task_1";
  conv_at_end.timestamp = end;
  CriticalActionEntry conv_sole_at_start = CreateDefaultEntry();
  conv_sole_at_start.actor_task_id = "task_sole";
  conv_sole_at_start.timestamp = start;
  service_->AddCriticalAction(conv_before_start);
  service_->AddCriticalAction(conv_at_start);
  service_->AddCriticalAction(conv_at_end);
  service_->AddCriticalAction(conv_sole_at_start);

  service_->DeleteCriticalActionsInTimeRange(start, end);
  NotifyVisit(kNavId, kVisitId, kNewChain);
  NotifyVisit(kSoleNavId, kSoleVisitId, kNewChain);
  service_->SetCriticalActionsConversationId({"task_sole", "task_1"}, "conv_1");

  std::optional<CriticalActionEntry> retrieved_nav_before =
      GetCriticalActionSync(nav_before_start.critical_action_id);
  ASSERT_TRUE(retrieved_nav_before.has_value());
  EXPECT_EQ(retrieved_nav_before->visit_id, kVisitId);
  EXPECT_FALSE(
      GetCriticalActionSync(nav_at_start.critical_action_id).has_value());
  std::optional<CriticalActionEntry> retrieved_nav_end =
      GetCriticalActionSync(nav_at_end.critical_action_id);
  ASSERT_TRUE(retrieved_nav_end.has_value());
  EXPECT_EQ(retrieved_nav_end->visit_id, kVisitId);
  EXPECT_FALSE(
      GetCriticalActionSync(nav_sole_at_start.critical_action_id).has_value());
  EXPECT_FALSE(
      GetCriticalActionSync(resolved_at_start.critical_action_id).has_value());

  // Already-resolved navigation remains cached after partial time-range delete.
  CriticalActionEntry after_delete_on_resolved = CreateDefaultEntry();
  service_->AddCriticalActionWithNavigationId(after_delete_on_resolved,
                                              kResolvedNavId);
  std::optional<CriticalActionEntry> retrieved_after_delete =
      GetCriticalActionSync(after_delete_on_resolved.critical_action_id);
  ASSERT_TRUE(retrieved_after_delete.has_value());
  EXPECT_EQ(retrieved_after_delete->visit_id, kResolvedVisitId);

  std::optional<CriticalActionEntry> retrieved_conv_before =
      GetCriticalActionSync(conv_before_start.critical_action_id);
  ASSERT_TRUE(retrieved_conv_before.has_value());
  EXPECT_EQ(retrieved_conv_before->conversation_id, "conv_1");
  EXPECT_FALSE(
      GetCriticalActionSync(conv_at_start.critical_action_id).has_value());
  std::optional<CriticalActionEntry> retrieved_conv_end =
      GetCriticalActionSync(conv_at_end.critical_action_id);
  ASSERT_TRUE(retrieved_conv_end.has_value());
  EXPECT_EQ(retrieved_conv_end->conversation_id, "conv_1");
  EXPECT_FALSE(
      GetCriticalActionSync(conv_sole_at_start.critical_action_id).has_value());
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.ConversationIdDeferredResolutionOutcome.Actor",
      ConversationIdDeferredResolutionOutcome::kBackfilled, 2);
}

TEST_F(CriticalActionServiceTest,
       DeleteCriticalActionsByVisitIdsPrunesCachedVisitsAndDeferredIds) {
  base::HistogramTester histogram_tester;
  constexpr int64_t kDeletedNavId = 42;
  constexpr int64_t kKeptNavId = 43;
  constexpr int64_t kDeletedVisitId = 10;
  constexpr int64_t kKeptVisitId = 20;

  NotifyVisit(kDeletedNavId, kDeletedVisitId, kNewChain);
  NotifyVisit(kKeptNavId, kKeptVisitId, kNewChain);

  CriticalActionEntry deleted_entry = CreateDefaultEntry(ActionType::kFormFill);
  deleted_entry.actor_task_id = "task_1";
  service_->AddCriticalActionWithNavigationId(deleted_entry, kDeletedNavId);

  CriticalActionEntry kept_entry = CreateDefaultEntry(ActionType::kDownload);
  kept_entry.actor_task_id = "task_1";
  service_->AddCriticalActionWithNavigationId(kept_entry, kKeptNavId);

  service_->DeleteCriticalActionsByVisitIds({kDeletedVisitId});

  // Redirect metrics for the deleted visit were dropped; the kept visit
  // remains.
  NotifyVisit(/*nav_id=*/std::nullopt, /*visit_id=*/11, kClientRedirectChainEnd,
              /*referring_visit=*/kDeletedVisitId);
  NotifyVisit(/*nav_id=*/std::nullopt, /*visit_id=*/21, kClientRedirectChainEnd,
              /*referring_visit=*/kKeptVisitId);
  histogram_tester.ExpectUniqueSample(kClientInRedirectActor,
                                      ActionType::kDownload, 1);

  // Only the kept visit's deferred action is backfilled.
  service_->SetCriticalActionsConversationId({"task_1"}, "conv_1");
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.ConversationIdDeferredResolutionOutcome.Actor",
      ConversationIdDeferredResolutionOutcome::kBackfilled, 1);
  EXPECT_FALSE(
      GetCriticalActionSync(deleted_entry.critical_action_id).has_value());
  std::optional<CriticalActionEntry> retrieved_kept =
      GetCriticalActionSync(kept_entry.critical_action_id);
  ASSERT_TRUE(retrieved_kept.has_value());
  EXPECT_EQ(retrieved_kept->conversation_id, "conv_1");

  // A new action on the deleted visit's navigation does not resolve to the
  // deleted visit ID, while the kept navigation continues to resolve.
  CriticalActionEntry new_on_deleted = CreateDefaultEntry();
  service_->AddCriticalActionWithNavigationId(new_on_deleted, kDeletedNavId);
  EXPECT_FALSE(
      GetCriticalActionSync(new_on_deleted.critical_action_id).has_value());

  CriticalActionEntry new_on_kept = CreateDefaultEntry();
  service_->AddCriticalActionWithNavigationId(new_on_kept, kKeptNavId);
  std::optional<CriticalActionEntry> retrieved_new_on_kept =
      GetCriticalActionSync(new_on_kept.critical_action_id);
  ASSERT_TRUE(retrieved_new_on_kept.has_value());
  EXPECT_EQ(retrieved_new_on_kept->visit_id, kKeptVisitId);
}

TEST_F(CriticalActionServiceTest, DeleteHistoryByRange) {
  base::Time start_time = base::Time::Now();
  base::Time action_time = start_time + base::Minutes(5);
  base::Time end_time = start_time + base::Minutes(10);

  CriticalActionEntry entry1 =
      CreateDefaultEntry(ActionType::kCredentialAccess);
  entry1.timestamp = action_time;
  service_->AddCriticalAction(entry1);

  CriticalActionEntry entry2 =
      CreateDefaultEntry(ActionType::kCredentialAccess);
  entry2.timestamp = end_time + base::Minutes(5);
  service_->AddCriticalAction(entry2);

  history::DeletionTimeRange time_range(start_time, end_time);
  history::DeletionInfo deletion_info(time_range, /*is_from_expiration=*/false,
                                      history::DeletionInfo::Reason::kOther,
                                      /*deleted_rows=*/{},
                                      /*deleted_visit_ids=*/{},
                                      /*favicon_urls=*/{},
                                      /*restrict_urls=*/std::nullopt);
  service_->OnHistoryDeletions(nullptr, deletion_info);

  base::test::TestFuture<std::optional<CriticalActionEntry>> get_future1;
  service_->GetCriticalAction(entry1.critical_action_id,
                              get_future1.GetCallback());
  EXPECT_FALSE(get_future1.Get().has_value());

  base::test::TestFuture<std::optional<CriticalActionEntry>> get_future2;
  service_->GetCriticalAction(entry2.critical_action_id,
                              get_future2.GetCallback());
  EXPECT_TRUE(get_future2.Get().has_value());
}

// Test that a time-range deletion also deletes actions via `deleted_visit_ids`
// when a deleted visit's action occurred after `time_range` ended.
TEST_F(CriticalActionServiceTest, DeleteHistoryByRangeAndVisitIds) {
  static constexpr int64_t kDeletedVisitId = 100;
  static constexpr int64_t kKeptVisitId = 200;
  base::Time start_time = base::Time::Now();
  base::Time end_time = start_time + base::Minutes(10);

  // Inside `time_range`: deleted by `DeleteCriticalActionsInTimeRange`.
  CriticalActionEntry entry_in_range =
      CreateDefaultEntry(ActionType::kCredentialAccess);
  entry_in_range.timestamp = start_time + base::Minutes(5);
  service_->AddCriticalAction(entry_in_range);

  // Outside `time_range`, but its visit is in `deleted_visit_ids`: deleted by
  // `DeleteCriticalActionsByVisitIds`.
  CriticalActionEntry entry_deleted_visit =
      CreateDefaultEntry(ActionType::kCredentialAccess);
  entry_deleted_visit.visit_id = kDeletedVisitId;
  entry_deleted_visit.timestamp = end_time + base::Minutes(1);
  service_->AddCriticalAction(entry_deleted_visit);

  // Outside `time_range` and not in `deleted_visit_ids`: kept.
  CriticalActionEntry entry_kept =
      CreateDefaultEntry(ActionType::kCredentialAccess);
  entry_kept.visit_id = kKeptVisitId;
  entry_kept.timestamp = end_time + base::Minutes(5);
  service_->AddCriticalAction(entry_kept);

  history::DeletionInfo deletion_info(
      history::DeletionTimeRange(start_time, end_time),
      /*is_from_expiration=*/false, history::DeletionInfo::Reason::kOther,
      /*deleted_rows=*/{},
      /*deleted_visit_ids=*/{kDeletedVisitId},
      /*favicon_urls=*/{},
      /*restrict_urls=*/std::nullopt);
  service_->OnHistoryDeletions(nullptr, deletion_info);

  base::test::TestFuture<std::optional<CriticalActionEntry>> get_in_range;
  service_->GetCriticalAction(entry_in_range.critical_action_id,
                              get_in_range.GetCallback());
  EXPECT_FALSE(get_in_range.Get().has_value());

  base::test::TestFuture<std::optional<CriticalActionEntry>> get_deleted_visit;
  service_->GetCriticalAction(entry_deleted_visit.critical_action_id,
                              get_deleted_visit.GetCallback());
  EXPECT_FALSE(get_deleted_visit.Get().has_value());

  base::test::TestFuture<std::optional<CriticalActionEntry>> get_kept;
  service_->GetCriticalAction(entry_kept.critical_action_id,
                              get_kept.GetCallback());
  EXPECT_TRUE(get_kept.Get().has_value());
}

TEST_F(CriticalActionServiceTest, DeleteHistoryByVisitId) {
  int64_t visit_id_to_delete = base::RandIntInclusive(1, 1000000);
  int64_t visit_id_to_keep = visit_id_to_delete + 1;

  CriticalActionEntry entry1 =
      CreateDefaultEntry(ActionType::kCredentialAccess);
  entry1.visit_id = visit_id_to_delete;
  service_->AddCriticalAction(entry1);

  CriticalActionEntry entry2 =
      CreateDefaultEntry(ActionType::kCredentialAccess);
  entry2.visit_id = visit_id_to_keep;
  service_->AddCriticalAction(entry2);

  history::DeletionInfo deletion_info(
      history::DeletionTimeRange::Invalid(),
      /*is_from_expiration=*/false, history::DeletionInfo::Reason::kOther,
      /*deleted_rows=*/{},
      /*deleted_visit_ids=*/{visit_id_to_delete},
      /*favicon_urls=*/{},
      /*restrict_urls=*/std::nullopt);
  service_->OnHistoryDeletions(nullptr, deletion_info);

  base::test::TestFuture<std::optional<CriticalActionEntry>> get_future1;
  service_->GetCriticalAction(entry1.critical_action_id,
                              get_future1.GetCallback());
  EXPECT_FALSE(get_future1.Get().has_value());

  base::test::TestFuture<std::optional<CriticalActionEntry>> get_future2;
  service_->GetCriticalAction(entry2.critical_action_id,
                              get_future2.GetCallback());
  EXPECT_TRUE(get_future2.Get().has_value());
}

// Test that URL-restricted time-range deletions (such as deleting a single
// visit in `chrome://history`) only delete actions matching `deleted_visit_ids`
// and do not wipe other actions in the same `time_range`.
TEST_F(CriticalActionServiceTest, DeleteHistoryByUrlRestrictedRange) {
  static constexpr std::string_view kRestrictedUrl = "https://example.com";
  static constexpr int64_t kVisitIdToDelete = 100;
  static constexpr int64_t kVisitIdToKeep = 200;
  base::Time start_time = base::Time::Now();
  base::Time end_time = start_time + base::Hours(24);

  CriticalActionEntry entry_to_delete =
      CreateDefaultEntry(ActionType::kCredentialAccess);
  entry_to_delete.visit_id = kVisitIdToDelete;
  entry_to_delete.timestamp = start_time + base::Minutes(5);
  service_->AddCriticalAction(entry_to_delete);

  CriticalActionEntry entry_to_keep =
      CreateDefaultEntry(ActionType::kCredentialAccess);
  entry_to_keep.visit_id = kVisitIdToKeep;
  entry_to_keep.timestamp = start_time + base::Minutes(10);
  service_->AddCriticalAction(entry_to_keep);

  history::DeletionInfo deletion_info(
      history::DeletionTimeRange(start_time, end_time),
      /*is_from_expiration=*/false, history::DeletionInfo::Reason::kOther,
      /*deleted_rows=*/{},
      /*deleted_visit_ids=*/{kVisitIdToDelete},
      /*favicon_urls=*/{},
      /*restrict_urls=*/std::set<GURL>{GURL(kRestrictedUrl)});
  service_->OnHistoryDeletions(nullptr, deletion_info);

  base::test::TestFuture<std::optional<CriticalActionEntry>> get_deleted;
  service_->GetCriticalAction(entry_to_delete.critical_action_id,
                              get_deleted.GetCallback());
  EXPECT_FALSE(get_deleted.Get().has_value());

  base::test::TestFuture<std::optional<CriticalActionEntry>> get_kept;
  service_->GetCriticalAction(entry_to_keep.critical_action_id,
                              get_kept.GetCallback());
  EXPECT_TRUE(get_kept.Get().has_value());
}

TEST_F(CriticalActionServiceTest, GetCriticalActionsWithOptions) {
  CriticalActionEntry entry1 = CreateDefaultEntry();
  entry1.visit_id = 1;
  service_->AddCriticalAction(entry1);

  CriticalActionEntry entry2 = CreateDefaultEntry(ActionType::kDownload);
  entry2.visit_id = 2;
  service_->AddCriticalAction(entry2);

  // Get both entries.
  base::test::TestFuture<std::vector<CriticalActionEntry>> get_future1;
  CriticalActionQueryOptions options;
  service_->GetCriticalActions(options, get_future1.GetCallback());
  auto results1 = get_future1.Get();
  ASSERT_EQ(results1.size(), 2u);

  // Filter by action_type kDownload.
  base::test::TestFuture<std::vector<CriticalActionEntry>> get_future2;
  CriticalActionQueryOptions options2;
  options2.action_types = {ActionType::kDownload};
  service_->GetCriticalActions(options2, get_future2.GetCallback());
  auto results2 = get_future2.Get();
  ASSERT_EQ(results2.size(), 1u);
  EXPECT_EQ(results2[0].critical_action_id, entry2.critical_action_id);
}

TEST_F(CriticalActionServiceTest, AddCriticalActionWithNavigationIdInOrder) {
  int64_t nav_id = 1001;
  int64_t visit_id = 54321;
  CriticalActionEntry entry = CreateDefaultEntry();

  // Action added before visit_id resolution.
  service_->AddCriticalActionWithNavigationId(entry, nav_id);

  // History callback arrives.
  history::URLRow url_row(GURL("https://example.com/login"));
  history::VisitRow visit_row;
  visit_row.visit_id = visit_id;
  history::VisitedURLInfo visited_info(
      url_row, visit_row, history::VisitResponseCodeCategory::kNot404, nav_id);
  service_->OnURLVisitedWithNavigationId(nullptr, visited_info);

  base::test::TestFuture<std::optional<CriticalActionEntry>> get_future;
  service_->GetCriticalAction(entry.critical_action_id,
                              get_future.GetCallback());
  auto retrieved = get_future.Get();
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(retrieved->visit_id, visit_id);
}

TEST_F(CriticalActionServiceTest,
       AddCriticalActionWithNavigationIdPreResolved) {
  int64_t nav_id = 1002;
  int64_t visit_id = 98765;

  // History callback arrives first.
  history::URLRow url_row(GURL("https://example.com/register"));
  history::VisitRow visit_row;
  visit_row.visit_id = visit_id;
  history::VisitedURLInfo visited_info(
      url_row, visit_row, history::VisitResponseCodeCategory::kNot404, nav_id);
  service_->OnURLVisitedWithNavigationId(nullptr, visited_info);

  // Action added after visit_id resolution.
  CriticalActionEntry entry = CreateDefaultEntry();
  service_->AddCriticalActionWithNavigationId(entry, nav_id);

  base::test::TestFuture<std::optional<CriticalActionEntry>> get_future;
  service_->GetCriticalAction(entry.critical_action_id,
                              get_future.GetCallback());
  auto retrieved = get_future.Get();
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(retrieved->visit_id, visit_id);
}

struct VisitIdResolutionTestCase {
  std::string test_name;
  VisitIdResolutionOutcome expected_outcome;
  void (*trigger)(CriticalActionService* service,
                  const CriticalActionEntry& entry,
                  int64_t nav_id);
};

class VisitIdResolutionOutcomeTest
    : public CriticalActionServiceTest,
      public testing::WithParamInterface<VisitIdResolutionTestCase> {};

TEST_P(VisitIdResolutionOutcomeTest, EmitsExpectedOutcome) {
  const VisitIdResolutionTestCase& test_case = GetParam();
  base::HistogramTester histogram_tester;
  int64_t nav_id = 1000;
  CriticalActionEntry entry =
      CreateDefaultEntry(ActionType::kFormFill, ActionSource::kPasswordManager);

  test_case.trigger(service_.get(), entry, nav_id);

  histogram_tester.ExpectUniqueSample(
      "CriticalActions.VisitIdResolutionOutcome.PasswordManager",
      test_case.expected_outcome, 1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    VisitIdResolutionOutcomeTest,
    testing::Values(
        VisitIdResolutionTestCase{
            .test_name = "Success",
            .expected_outcome = VisitIdResolutionOutcome::kSuccess,
            .trigger = [](CriticalActionService* service,
                          const CriticalActionEntry& entry, int64_t nav_id) {
              int64_t visit_id = 12345;
              service->AddCriticalActionWithNavigationId(entry, nav_id);
              history::URLRow url_row(GURL("https://example.com/login"));
              history::VisitRow visit_row;
              visit_row.visit_id = visit_id;
              history::VisitedURLInfo visited_info(
                  url_row, visit_row,
                  history::VisitResponseCodeCategory::kNot404, nav_id);
              service->OnURLVisitedWithNavigationId(nullptr, visited_info);
            }},
        VisitIdResolutionTestCase{
            .test_name = "EvictedNavigatedAway",
            .expected_outcome = VisitIdResolutionOutcome::kEvictedNavigatedAway,
            .trigger = [](CriticalActionService* service,
                          const CriticalActionEntry& entry, int64_t nav_id) {
              service->AddCriticalActionWithNavigationId(entry, nav_id);
              service->OnNavigationDiscarded(nav_id);
            }},
        VisitIdResolutionTestCase{
            .test_name = "DroppedNoNavigationId",
            .expected_outcome =
                VisitIdResolutionOutcome::kDroppedNoNavigationId,
            .trigger = [](CriticalActionService* service,
                          const CriticalActionEntry& entry, int64_t nav_id) {
              service->AddCriticalActionWithNavigationId(entry,
                                                         /*navigation_id=*/0);
            }},
        VisitIdResolutionTestCase{
            .test_name = "EvictedServiceShutdown",
            .expected_outcome =
                VisitIdResolutionOutcome::kEvictedServiceShutdown,
            .trigger = [](CriticalActionService* service,
                          const CriticalActionEntry& entry, int64_t nav_id) {
              service->AddCriticalActionWithNavigationId(entry, nav_id);
              service->Shutdown();
            }}),
    [](const testing::TestParamInfo<VisitIdResolutionTestCase>& info) {
      return info.param.test_name;
    });

TEST_F(CriticalActionServiceTest,
       VisitIdResolutionOutcomeEvictedCapacityExceeded) {
  base::HistogramTester histogram_tester;
  int64_t nav_id = 1000;
  CriticalActionEntry lru_entry =
      CreateDefaultEntry(ActionType::kFormFill, ActionSource::kPasswordManager);
  service_->AddCriticalActionWithNavigationId(lru_entry, nav_id);

  CriticalActionEntry other_entry =
      CreateDefaultEntry(ActionType::kFormFill, ActionSource::kAutofill);

  const int64_t max_capacity =
      static_cast<int64_t>(features::kMaxNavigationCacheCapacity.Get());
  for (int64_t next_id = nav_id + 1; next_id <= nav_id + max_capacity;
       ++next_id) {
    service_->AddCriticalActionWithNavigationId(other_entry, next_id);
  }

  histogram_tester.ExpectBucketCount(
      "CriticalActions.VisitIdResolutionOutcome.PasswordManager",
      VisitIdResolutionOutcome::kEvictedCapacityExceeded, 1);
  histogram_tester.ExpectBucketCount(
      "CriticalActions.VisitIdResolutionOutcome.Autofill",
      VisitIdResolutionOutcome::kEvictedCapacityExceeded, 0);
}

TEST_F(CriticalActionServiceTest,
       VisitIdResolutionOutcomeEvictedCapacityExceededLruOrder) {
  base::HistogramTester histogram_tester;
  int64_t nav_id_1 = 1000;
  int64_t nav_id_2 = 1001;
  int64_t lru_nav_id = 1002;

  CriticalActionEntry other_entry =
      CreateDefaultEntry(ActionType::kFormFill, ActionSource::kAutofill);
  CriticalActionEntry lru_entry =
      CreateDefaultEntry(ActionType::kFormFill, ActionSource::kPasswordManager);

  // Add initial entries for nav_id_1 and nav_id_2.
  service_->AddCriticalActionWithNavigationId(other_entry, nav_id_1);
  service_->AddCriticalActionWithNavigationId(other_entry, nav_id_2);

  // Add the entry that should eventually become the least recently used.
  service_->AddCriticalActionWithNavigationId(lru_entry, lru_nav_id);

  // Re-access nav_id_1 and nav_id_2 so they become more recently used than
  // lru_entry, testing true LRU behavior (recency) over insertion order.
  service_->AddCriticalActionWithNavigationId(other_entry, nav_id_1);
  service_->AddCriticalActionWithNavigationId(other_entry, nav_id_2);

  // Add more entries until capacity is exceeded by 1.
  const int64_t max_capacity =
      static_cast<int64_t>(features::kMaxNavigationCacheCapacity.Get());
  for (int64_t next_id = lru_nav_id + 1;
       next_id < lru_nav_id + 1 + (max_capacity - 2); ++next_id) {
    service_->AddCriticalActionWithNavigationId(other_entry, next_id);
  }

  histogram_tester.ExpectBucketCount(
      "CriticalActions.VisitIdResolutionOutcome.PasswordManager",
      VisitIdResolutionOutcome::kEvictedCapacityExceeded, 1);
  histogram_tester.ExpectBucketCount(
      "CriticalActions.VisitIdResolutionOutcome.Autofill",
      VisitIdResolutionOutcome::kEvictedCapacityExceeded, 0);
}

// Sets every cache capacity to 0, which must fall back to each parameter's
// default capacity. Negative values are covered by
// `CriticalActionsFeaturesTest.NegativeCacheCapacitiesFallBackToDefault`, as
// `base::FeatureParam<size_t>` already resolves them to the default. Enables
// action-level chat linkouts so that the anchor cache is exercised.
class CriticalActionServiceZeroCacheCapacityTest
    : public CriticalActionServiceTest {
 public:
  CriticalActionServiceZeroCacheCapacityTest()
      : CriticalActionServiceTest(base::FieldTrialParams{
            {"max_navigation_cache_capacity", "0"},
            {"max_visit_to_actions_cache_capacity", "0"},
            {"max_task_to_conversation_cache_capacity", "0"},
            {"max_task_to_critical_action_ids_cache_capacity", "0"},
            {"max_task_to_anchor_cache_capacity", "0"},
            {"enable_turn_id_based_chat_linkouts", "true"},
        }) {}
};

// Covers Put() in AddCriticalActionWithNavigationId().
TEST_F(CriticalActionServiceZeroCacheCapacityTest,
       ActionLoggedBeforeVisitIsResolved) {
  base::HistogramTester histogram_tester;
  constexpr int64_t kNavId = 1;
  constexpr int64_t kVisitId = 10;
  CriticalActionEntry entry = CreateDefaultEntry();

  service_->AddCriticalActionWithNavigationId(entry, kNavId);
  NotifyVisit(kNavId, kVisitId, kNewChain);

  std::optional<CriticalActionEntry> retrieved =
      GetCriticalActionSync(entry.critical_action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(retrieved->visit_id, kVisitId);
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.VisitIdResolutionOutcome.Actor",
      VisitIdResolutionOutcome::kSuccess, 1);
}

// Covers Put() in OnURLVisitedWithNavigationId().
TEST_F(CriticalActionServiceZeroCacheCapacityTest,
       ActionLoggedAfterVisitIsResolved) {
  base::HistogramTester histogram_tester;
  constexpr int64_t kNavId = 1;
  constexpr int64_t kVisitId = 10;
  CriticalActionEntry entry = CreateDefaultEntry();

  NotifyVisit(kNavId, kVisitId, kNewChain);
  service_->AddCriticalActionWithNavigationId(entry, kNavId);

  std::optional<CriticalActionEntry> retrieved =
      GetCriticalActionSync(entry.critical_action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(retrieved->visit_id, kVisitId);
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.VisitIdResolutionOutcome.Actor",
      VisitIdResolutionOutcome::kSuccess, 1);
}

// Verifies `navigation_cache_` falls back to its default capacity: filling it
// to `default_value` does not evict, and adding one more evicts the oldest.
TEST_F(CriticalActionServiceZeroCacheCapacityTest,
       NavigationCacheFallsBackToDefaultCapacity) {
  base::HistogramTester histogram_tester;
  const int64_t default_capacity =
      static_cast<int64_t>(features::kMaxNavigationCacheCapacity.default_value);

  service_->AddCriticalActionWithNavigationId(
      CreateDefaultEntry(ActionType::kFormFill, ActionSource::kPasswordManager),
      /*navigation_id=*/1);
  for (int64_t nav_id = 2; nav_id <= default_capacity; ++nav_id) {
    service_->AddCriticalActionWithNavigationId(
        CreateDefaultEntry(ActionType::kFormFill, ActionSource::kAutofill),
        nav_id);
  }
  histogram_tester.ExpectTotalCount(
      "CriticalActions.VisitIdResolutionOutcome.PasswordManager", 0);

  service_->AddCriticalActionWithNavigationId(
      CreateDefaultEntry(ActionType::kFormFill, ActionSource::kAutofill),
      default_capacity + 1);
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.VisitIdResolutionOutcome.PasswordManager",
      VisitIdResolutionOutcome::kEvictedCapacityExceeded, 1);
  histogram_tester.ExpectTotalCount(
      "CriticalActions.VisitIdResolutionOutcome.Autofill", 0);
}

// Verifies `redirect_metrics_recorder_` falls back to its default capacity.
TEST_F(CriticalActionServiceZeroCacheCapacityTest,
       RedirectMetricsRecorderFallsBackToDefaultCapacity) {
  base::HistogramTester histogram_tester;
  constexpr int64_t kNavId = 1;
  constexpr int64_t kFirstVisitId = 10;
  const int64_t default_capacity = static_cast<int64_t>(
      features::kMaxVisitToActionsCacheCapacity.default_value);

  // Fill the recorder cache to capacity + 1, evicting `kFirstVisitId` while
  // keeping `kFirstVisitId + 1` as the oldest surviving entry.
  for (int64_t i = 0; i <= default_capacity; ++i) {
    NotifyVisit(kNavId, kFirstVisitId + i, kNewChain);
    service_->AddCriticalActionWithNavigationId(CreateDefaultEntry(), kNavId);
  }

  NotifyVisit(kNavId, kFirstVisitId + default_capacity + 1,
              kServerRedirectChainEnd, /*referring_visit=*/kFirstVisitId);
  histogram_tester.ExpectTotalCount(kServerInRedirectActor, 0);

  NotifyVisit(kNavId, kFirstVisitId + default_capacity + 2,
              kServerRedirectChainEnd, /*referring_visit=*/kFirstVisitId + 1);
  histogram_tester.ExpectUniqueSample(kServerInRedirectActor,
                                      ActionType::kFormFill, 1);
}

// Verifies `task_to_conversation_cache_` falls back to its default capacity.
TEST_F(CriticalActionServiceZeroCacheCapacityTest,
       TaskToConversationCacheFallsBackToDefaultCapacity) {
  const size_t default_capacity =
      features::kMaxTaskToConversationCacheCapacity.default_value;
  for (size_t i = 0; i <= default_capacity; ++i) {
    service_->SetCriticalActionsConversationId(
        {base::StrCat({"conv_task_", base::NumberToString(i)})},
        base::StrCat({"conv_", base::NumberToString(i)}));
  }

  CriticalActionEntry evicted = CreateDefaultEntry();
  evicted.actor_task_id = "conv_task_0";
  service_->AddCriticalAction(evicted);

  CriticalActionEntry retained = CreateDefaultEntry();
  retained.actor_task_id = "conv_task_1";
  service_->AddCriticalAction(retained);

  std::optional<CriticalActionEntry> retrieved_evicted =
      GetCriticalActionSync(evicted.critical_action_id);
  ASSERT_TRUE(retrieved_evicted.has_value());
  EXPECT_EQ(retrieved_evicted->conversation_id, "");

  std::optional<CriticalActionEntry> retrieved_retained =
      GetCriticalActionSync(retained.critical_action_id);
  ASSERT_TRUE(retrieved_retained.has_value());
  EXPECT_EQ(retrieved_retained->conversation_id, "conv_1");
}

// Verifies `task_to_anchor_cache_` falls back to its default capacity.
TEST_F(CriticalActionServiceZeroCacheCapacityTest,
       TaskToAnchorCacheFallsBackToDefaultCapacity) {
  const size_t default_capacity =
      features::kMaxTaskToAnchorCacheCapacity.default_value;
  for (size_t i = 0; i <= default_capacity; ++i) {
    service_->SetActorTaskConversationAnchorId(
        base::StrCat({"anchor_task_", base::NumberToString(i)}),
        base::StrCat({"anchor_", base::NumberToString(i)}));
  }

  CriticalActionEntry evicted = CreateDefaultEntry();
  evicted.actor_task_id = "anchor_task_0";
  service_->AddCriticalAction(evicted);

  CriticalActionEntry retained = CreateDefaultEntry();
  retained.actor_task_id = "anchor_task_1";
  service_->AddCriticalAction(retained);

  std::optional<CriticalActionEntry> retrieved_evicted =
      GetCriticalActionSync(evicted.critical_action_id);
  ASSERT_TRUE(retrieved_evicted.has_value());
  EXPECT_EQ(retrieved_evicted->conversation_anchor_id, "");

  std::optional<CriticalActionEntry> retrieved_retained =
      GetCriticalActionSync(retained.critical_action_id);
  ASSERT_TRUE(retrieved_retained.has_value());
  EXPECT_EQ(retrieved_retained->conversation_anchor_id, "anchor_1");
}

// Verifies `task_to_critical_action_ids_cache_` falls back to its default
// capacity.
TEST_F(CriticalActionServiceZeroCacheCapacityTest,
       TaskToCriticalActionIdsCacheFallsBackToDefaultCapacity) {
  base::HistogramTester histogram_tester;
  const size_t default_capacity =
      features::kMaxTaskToCriticalActionIdsCacheCapacity.default_value;

  for (size_t i = 0; i < default_capacity; ++i) {
    CriticalActionEntry entry = CreateDefaultEntry();
    entry.actor_task_id =
        base::StrCat({"deferred_task_", base::NumberToString(i)});
    service_->AddCriticalAction(entry);
  }
  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationIdDeferredResolutionOutcome.Actor",
      ConversationIdDeferredResolutionOutcome::kEvictedCapacityExceeded, 0);

  CriticalActionEntry overflow_entry = CreateDefaultEntry();
  overflow_entry.actor_task_id =
      base::StrCat({"deferred_task_", base::NumberToString(default_capacity)});
  service_->AddCriticalAction(overflow_entry);
  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationIdDeferredResolutionOutcome.Actor",
      ConversationIdDeferredResolutionOutcome::kEvictedCapacityExceeded, 1);

  // Only `deferred_task_1` is still cached: `deferred_task_0` was evicted.
  // Checks the histogram rather than reading the entry back, which would wait
  // for all of the above writes to the database.
  service_->SetCriticalActionsConversationId(
      {"deferred_task_0", "deferred_task_1"}, "backfilled_conv");
  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationIdDeferredResolutionOutcome.Actor",
      ConversationIdDeferredResolutionOutcome::kBackfilled, 1);
}

TEST_F(CriticalActionServiceTest, EventLoggedHistogramEmitted) {
  base::HistogramTester histogram_tester;

  CriticalActionEntry actor_entry = CreateDefaultEntry();
  actor_entry.visit_id = 1001;
  actor_entry.action_type = ActionType::kGooglePasswordManager;
  service_->AddCriticalAction(actor_entry);

  CriticalActionEntry pwm_entry =
      CreateDefaultEntry(ActionType::kFormFill, ActionSource::kPasswordManager);
  pwm_entry.visit_id = 1002;
  service_->AddCriticalAction(pwm_entry);

  CriticalActionEntry autofill_entry =
      CreateDefaultEntry(ActionType::kFormFill, ActionSource::kAutofill);
  autofill_entry.visit_id = 1003;
  service_->AddCriticalAction(autofill_entry);

  histogram_tester.ExpectUniqueSample("CriticalActions.EventLogged.Actor",
                                      ActionType::kGooglePasswordManager, 1);
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.EventLogged.PasswordManager", ActionType::kFormFill, 1);
  histogram_tester.ExpectUniqueSample("CriticalActions.EventLogged.Autofill",
                                      ActionType::kFormFill, 1);
}

struct CriticalActionServiceConversationIdTestCase {
  std::string test_name;
  std::optional<int64_t> expected_visit_id;
  void (*execute_flow)(CriticalActionService* service,
                       const CriticalActionEntry& entry,
                       const std::string& task_id,
                       const std::string& conv_id);
};

class CriticalActionServiceConversationIdTest
    : public CriticalActionServiceTest,
      public testing::WithParamInterface<
          CriticalActionServiceConversationIdTestCase> {};

TEST_P(CriticalActionServiceConversationIdTest,
       AssociatesConversationIdCorrectly) {
  const CriticalActionServiceConversationIdTestCase& test_case = GetParam();
  const std::string task_id = "test_task";
  const std::string conv_id = "test_conv";
  CriticalActionEntry entry = CreateDefaultEntry();
  entry.actor_task_id = task_id;

  test_case.execute_flow(service_.get(), entry, task_id, conv_id);

  base::test::TestFuture<std::optional<CriticalActionEntry>> get_future;
  service_->GetCriticalAction(entry.critical_action_id,
                              get_future.GetCallback());
  auto retrieved = get_future.Get();
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(retrieved->conversation_id, conv_id);
  if (test_case.expected_visit_id.has_value()) {
    EXPECT_EQ(retrieved->visit_id, test_case.expected_visit_id);
  }
}

INSTANTIATE_TEST_SUITE_P(
    All,
    CriticalActionServiceConversationIdTest,
    testing::Values(
        CriticalActionServiceConversationIdTestCase{
            .test_name = "BeforeAction",
            .execute_flow =
                [](CriticalActionService* service,
                   const CriticalActionEntry& entry,
                   const std::string& task_id,
                   const std::string& conv_id) {
                  service->SetCriticalActionsConversationId({task_id}, conv_id);
                  service->AddCriticalAction(entry);
                }},
        CriticalActionServiceConversationIdTestCase{
            .test_name = "BeforeNavigationResolution",
            .expected_visit_id = 999,
            .execute_flow =
                [](CriticalActionService* service,
                   const CriticalActionEntry& entry,
                   const std::string& task_id,
                   const std::string& conv_id) {
                  int64_t nav_id = 555;
                  int64_t visit_id = 999;
                  service->AddCriticalActionWithNavigationId(entry, nav_id);
                  service->SetCriticalActionsConversationId({task_id}, conv_id);
                  history::URLRow url_row(GURL("https://example.com/step"));
                  history::VisitRow visit_row;
                  visit_row.visit_id = visit_id;
                  history::VisitedURLInfo visited_info(
                      url_row, visit_row,
                      history::VisitResponseCodeCategory::kNot404, nav_id);
                  service->OnURLVisitedWithNavigationId(nullptr, visited_info);
                }},
        CriticalActionServiceConversationIdTestCase{
            .test_name = "AfterAction",
            .execute_flow =
                [](CriticalActionService* service,
                   const CriticalActionEntry& entry,
                   const std::string& task_id,
                   const std::string& conv_id) {
                  service->AddCriticalAction(entry);
                  service->SetCriticalActionsConversationId({task_id}, conv_id);
                }}),
    [](const testing::TestParamInfo<
        CriticalActionServiceConversationIdTestCase>& info) {
      return info.param.test_name;
    });

TEST_F(CriticalActionServiceTest,
       SubsequentActionAfterConversationRegistered) {
  const std::string task_id = "task_multi_action";
  const std::string conv_id = "conv_multi_action";

  // First action occurs before conversation is registered.
  CriticalActionEntry entry1 = CreateDefaultEntry();
  entry1.actor_task_id = task_id;
  service_->AddCriticalAction(entry1);

  // Conversation is registered.
  service_->SetCriticalActionsConversationId({task_id}, conv_id);

  // Second action occurs after conversation is registered.
  CriticalActionEntry entry2 = CreateDefaultEntry();
  entry2.actor_task_id = task_id;
  service_->AddCriticalAction(entry2);

  // Verify both entries received the conversation_id.
  base::test::TestFuture<std::optional<CriticalActionEntry>> get_future1;
  service_->GetCriticalAction(entry1.critical_action_id,
                              get_future1.GetCallback());
  auto retrieved1 = get_future1.Get();
  ASSERT_TRUE(retrieved1.has_value());
  EXPECT_EQ(retrieved1->conversation_id, conv_id);

  base::test::TestFuture<std::optional<CriticalActionEntry>> get_future2;
  service_->GetCriticalAction(entry2.critical_action_id,
                              get_future2.GetCallback());
  auto retrieved2 = get_future2.Get();
  ASSERT_TRUE(retrieved2.has_value());
  EXPECT_EQ(retrieved2->conversation_id, conv_id);
}

namespace {

struct SetCriticalActionsConversationIdServiceTestCase {
  std::string test_name;
  std::vector<std::string> actor_task_ids_to_resolve;
  std::vector<std::string> entry_task_ids;
  base::flat_map<std::string, std::string> expected_conversation_ids;
};

}  // namespace

class SetCriticalActionsConversationIdServiceTest
    : public CriticalActionServiceTest,
      public ::testing::WithParamInterface<
          SetCriticalActionsConversationIdServiceTestCase> {};

TEST_P(SetCriticalActionsConversationIdServiceTest,
       SetCriticalActionsConversationId) {
  const SetCriticalActionsConversationIdServiceTestCase& test_case = GetParam();
  const std::string kConvId = "conv_resolved1";

  std::vector<CriticalActionEntry> entries;
  for (const auto& task_id : test_case.entry_task_ids) {
    CriticalActionEntry entry = CreateDefaultEntry();
    entry.actor_task_id = task_id;
    service_->AddCriticalAction(entry);
    entries.push_back(entry);
  }

  // Before resolution, none of the entries should have a conversation ID.
  for (const auto& entry : entries) {
    SCOPED_TRACE(entry.actor_task_id);
    base::test::TestFuture<std::optional<CriticalActionEntry>> get_future;
    service_->GetCriticalAction(entry.critical_action_id,
                                get_future.GetCallback());
    auto retrieved = get_future.Get();
    ASSERT_TRUE(retrieved.has_value());
    EXPECT_TRUE(retrieved->conversation_id.empty());
  }

  service_->SetCriticalActionsConversationId(
      test_case.actor_task_ids_to_resolve, kConvId);

  for (const auto& entry : entries) {
    SCOPED_TRACE(entry.actor_task_id);
    base::test::TestFuture<std::optional<CriticalActionEntry>> get_future;
    service_->GetCriticalAction(entry.critical_action_id,
                                get_future.GetCallback());
    auto retrieved = get_future.Get();
    ASSERT_TRUE(retrieved.has_value());
    EXPECT_EQ(retrieved->conversation_id,
              test_case.expected_conversation_ids.at(entry.actor_task_id));
  }
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SetCriticalActionsConversationIdServiceTest,
    testing::Values(
        SetCriticalActionsConversationIdServiceTestCase{
            .test_name = "SubsetResolves",
            .actor_task_ids_to_resolve = {"task_1", "task_2"},
            .entry_task_ids = {"task_1", "task_2", "task_other"},
            .expected_conversation_ids = {{"task_1", "conv_resolved1"},
                                          {"task_2", "conv_resolved1"},
                                          {"task_other", ""}},
        },
        SetCriticalActionsConversationIdServiceTestCase{
            .test_name = "AllResolve",
            .actor_task_ids_to_resolve = {"task_1", "task_2", "task_other"},
            .entry_task_ids = {"task_1", "task_2", "task_other"},
            .expected_conversation_ids = {{"task_1", "conv_resolved1"},
                                          {"task_2", "conv_resolved1"},
                                          {"task_other", "conv_resolved1"}},
        },
        SetCriticalActionsConversationIdServiceTestCase{
            .test_name = "NoneResolve",
            .actor_task_ids_to_resolve = {"task_unknown"},
            .entry_task_ids = {"task_1", "task_2", "task_other"},
            .expected_conversation_ids = {{"task_1", ""},
                                          {"task_2", ""},
                                          {"task_other", ""}},
        },
        SetCriticalActionsConversationIdServiceTestCase{
            .test_name = "MultipleActionsSameTask",
            .actor_task_ids_to_resolve = {"task_1"},
            .entry_task_ids = {"task_1", "task_1", "task_other"},
            .expected_conversation_ids = {{"task_1", "conv_resolved1"},
                                          {"task_other", ""}},
        }),
    [](const testing::TestParamInfo<
        SetCriticalActionsConversationIdServiceTestCase>& info) {
      return info.param.test_name;
    });

struct ConversationIdResolutionOutcomeTestCase {
  std::string test_name;
  std::string entry_conversation_id;
  std::string entry_actor_task_id;
  bool populate_cache = false;
  ConversationIdResolutionOutcome expected_outcome;
};

class ConversationIdResolutionOutcomeTest
    : public CriticalActionServiceTest,
      public testing::WithParamInterface<
          ConversationIdResolutionOutcomeTestCase> {};

TEST_P(ConversationIdResolutionOutcomeTest, EmitsExpectedHistogram) {
  const ConversationIdResolutionOutcomeTestCase& test_case = GetParam();
  base::HistogramTester histogram_tester;

  if (test_case.populate_cache) {
    service_->SetCriticalActionsConversationId({test_case.entry_actor_task_id},
                                               "cached_conv_id");
  }

  CriticalActionEntry entry = CreateDefaultEntry();
  entry.conversation_id = test_case.entry_conversation_id;
  entry.actor_task_id = test_case.entry_actor_task_id;

  service_->AddCriticalAction(entry);

  histogram_tester.ExpectUniqueSample(
      "CriticalActions.ConversationIdResolutionOutcome.Actor",
      test_case.expected_outcome, 1);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ConversationIdResolutionOutcomeTest,
    testing::Values(
        ConversationIdResolutionOutcomeTestCase{
            .test_name = "AlreadyPresent",
            .entry_conversation_id = "existing_conv_id",
            .entry_actor_task_id = "task_1",
            .populate_cache = false,
            .expected_outcome =
                ConversationIdResolutionOutcome::kAlreadyPresent,
        },
        ConversationIdResolutionOutcomeTestCase{
            .test_name = "ResolvedFromCache",
            .entry_conversation_id = "",
            .entry_actor_task_id = "task_2",
            .populate_cache = true,
            .expected_outcome =
                ConversationIdResolutionOutcome::kResolvedFromCache,
        },
        ConversationIdResolutionOutcomeTestCase{
            .test_name = "DeferredCacheMiss",
            .entry_conversation_id = "",
            .entry_actor_task_id = "task_3",
            .populate_cache = false,
            .expected_outcome =
                ConversationIdResolutionOutcome::kDeferredCacheMiss,
        },
        ConversationIdResolutionOutcomeTestCase{
            .test_name = "MissingTaskId",
            .entry_conversation_id = "",
            .entry_actor_task_id = "",
            .populate_cache = false,
            .expected_outcome = ConversationIdResolutionOutcome::kMissingTaskId,
        }),
    [](const testing::TestParamInfo<ConversationIdResolutionOutcomeTestCase>&
           info) { return info.param.test_name; });

TEST_F(CriticalActionServiceTest, ConversationIdResolutionOutcomeBackfilled) {
  base::HistogramTester histogram_tester;
  const std::string task_id = "test_task";

  CriticalActionEntry entry1 = CreateDefaultEntry();
  entry1.actor_task_id = task_id;
  service_->AddCriticalAction(entry1);

  CriticalActionEntry entry2 = CreateDefaultEntry();
  entry2.actor_task_id = task_id;
  service_->AddCriticalAction(entry2);

  service_->SetCriticalActionsConversationId({task_id}, "resolved_conv_id");

  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationIdResolutionOutcome.Actor",
      ConversationIdResolutionOutcome::kDeferredCacheMiss, 2);
  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationIdDeferredResolutionOutcome.Actor",
      ConversationIdDeferredResolutionOutcome::kBackfilled, 2);
}

TEST_F(CriticalActionServiceTest,
       ConversationIdResolutionOutcomeEvictedServiceShutdown) {
  base::HistogramTester histogram_tester;
  const std::string task_id = "test_task";

  CriticalActionEntry entry = CreateDefaultEntry();
  entry.actor_task_id = task_id;
  service_->AddCriticalAction(entry);

  service_->Shutdown();

  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationIdResolutionOutcome.Actor",
      ConversationIdResolutionOutcome::kDeferredCacheMiss, 1);
  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationIdDeferredResolutionOutcome.Actor",
      ConversationIdDeferredResolutionOutcome::kEvictedServiceShutdown, 1);
}

TEST_F(CriticalActionServiceTest,
       ConversationIdResolutionOutcomeEvictedCapacityExceeded) {
  base::HistogramTester histogram_tester;

  const size_t max_capacity =
      features::kMaxTaskToCriticalActionIdsCacheCapacity.Get();
  for (size_t i = 0; i <= max_capacity; ++i) {
    CriticalActionEntry entry = CreateDefaultEntry();
    entry.actor_task_id = base::StrCat({"task_", base::NumberToString(i)});
    service_->AddCriticalAction(entry);
  }

  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationIdDeferredResolutionOutcome.Actor",
      ConversationIdDeferredResolutionOutcome::kEvictedCapacityExceeded, 1);
}

// History notifies each hop of a server-redirect chain separately, with the
// same navigation ID. Actions resolved onto an intermediate hop (pending before
// the first notification, or logged between hop notifications) are recorded
// as server-redirected once the next hop referring to it is seen.
TEST_F(CriticalActionServiceTest,
       EventLoggedInRedirectServerChainRecordsActionsOnIntermediateHop) {
  base::HistogramTester histogram_tester;
  constexpr int64_t kNavId = 1;

  // Logged before History notifies: stays pending, then is flushed onto hop 1.
  service_->AddCriticalActionWithNavigationId(
      CreateDefaultEntry(ActionType::kFormFill), kNavId);
  NotifyVisit(kNavId, /*visit_id=*/10,
              ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_CHAIN_START);

  // Logged between the hop notifications: resolves to hop 1 as well.
  service_->AddCriticalActionWithNavigationId(
      CreateDefaultEntry(ActionType::kFederatedLogin), kNavId);
  histogram_tester.ExpectTotalCount(kServerInRedirectActor, 0);

  NotifyVisit(kNavId, /*visit_id=*/11, kServerRedirectChainEnd,
              /*referring_visit=*/10);

  // Logged after hop 2: resolves to the chain end and is not recorded.
  service_->AddCriticalActionWithNavigationId(
      CreateDefaultEntry(ActionType::kSettingChange), kNavId);

  histogram_tester.ExpectTotalCount(kServerInRedirectActor, 2);
  histogram_tester.ExpectBucketCount(kServerInRedirectActor,
                                     ActionType::kFormFill, 1);
  histogram_tester.ExpectBucketCount(kServerInRedirectActor,
                                     ActionType::kFederatedLogin, 1);
  histogram_tester.ExpectTotalCount(kClientInRedirectActor, 0);
}

// Visits without a navigation ID still feed the redirect metric. A redirect
// hop that History reports without one must record actions on its referrer.
TEST_F(CriticalActionServiceTest,
       EventLoggedInRedirectRecordedForVisitWithoutNavigationId) {
  base::HistogramTester histogram_tester;
  NotifyVisit(/*nav_id=*/1, /*visit_id=*/10, kNewChain);
  service_->AddCriticalActionWithNavigationId(CreateDefaultEntry(),
                                              /*navigation_id=*/1);

  NotifyVisit(/*nav_id=*/std::nullopt, /*visit_id=*/11, kClientRedirectChainEnd,
              /*referring_visit=*/10);

  histogram_tester.ExpectUniqueSample(kClientInRedirectActor,
                                      ActionType::kFormFill, 1);
}

// Enables `kCriticalActionHistory` with `enable_turn_id_based_chat_linkouts`
// set to `turn_id_based_enabled`, plus `extra_params`.
class CriticalActionServiceAnchorTest : public CriticalActionServiceTest {
 public:
  CriticalActionServiceAnchorTest()
      : CriticalActionServiceAnchorTest(/*turn_id_based_enabled=*/true) {}

 protected:
  explicit CriticalActionServiceAnchorTest(
      bool turn_id_based_enabled,
      base::FieldTrialParams extra_params = {})
      : CriticalActionServiceTest(
            WithTurnIdBasedParam(turn_id_based_enabled,
                                 std::move(extra_params))) {}

 private:
  static base::FieldTrialParams WithTurnIdBasedParam(
      bool turn_id_based_enabled,
      base::FieldTrialParams params) {
    params["enable_turn_id_based_chat_linkouts"] =
        turn_id_based_enabled ? "true" : "false";
    return params;
  }
};

TEST_F(CriticalActionServiceAnchorTest,
       StaleTurnRacePreservesEnqueueTimeAnchor) {
  base::HistogramTester histogram_tester;
  constexpr std::string_view kTaskId = "task_1";
  constexpr int64_t kNavId1 = 101;
  constexpr int64_t kVisitId1 = 5001;

  service_->SetActorTaskConversationAnchorId(kTaskId, "turn_a");

  // Enqueue action 1 before `kNavId1` commits to History.
  CriticalActionEntry entry1 = CreateDefaultEntry();
  entry1.actor_task_id = std::string(kTaskId);
  service_->AddCriticalActionWithNavigationId(entry1, kNavId1);

  // Advance the active turn before History resolves `kNavId1`.
  service_->SetActorTaskConversationAnchorId(kTaskId, "turn_b");
  NotifyVisit(kNavId1, kVisitId1, kNewChain);

  auto retrieved1 = GetCriticalActionSync(entry1.critical_action_id);
  ASSERT_TRUE(retrieved1.has_value());
  EXPECT_EQ(retrieved1->visit_id, kVisitId1);
  EXPECT_EQ(retrieved1->conversation_anchor_id, "turn_a");
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kResolvedFromCache, 1);

  // Log action 2 on already-resolved `kNavId1` after `"turn_b"` was set.
  CriticalActionEntry entry2 = CreateDefaultEntry();
  entry2.actor_task_id = std::string(kTaskId);
  service_->AddCriticalActionWithNavigationId(entry2, kNavId1);

  auto retrieved2 = GetCriticalActionSync(entry2.critical_action_id);
  ASSERT_TRUE(retrieved2.has_value());
  EXPECT_EQ(retrieved2->visit_id, kVisitId1);
  EXPECT_EQ(retrieved2->conversation_anchor_id, "turn_b");
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kResolvedFromCache, 2);
}

TEST_F(CriticalActionServiceAnchorTest,
       PrePopulatedConversationAnchorPreserved) {
  base::HistogramTester histogram_tester;
  constexpr std::string_view kTaskId = "task_1";
  constexpr int64_t kNavId = 102;
  constexpr int64_t kVisitId = 5002;

  service_->SetActorTaskConversationAnchorId(kTaskId, "cached_anchor");

  CriticalActionEntry nav_entry = CreateDefaultEntry();
  nav_entry.actor_task_id = std::string(kTaskId);
  nav_entry.conversation_anchor_id = "explicit_anchor";
  service_->AddCriticalActionWithNavigationId(nav_entry, kNavId);
  NotifyVisit(kNavId, kVisitId, kNewChain);

  CriticalActionEntry direct_entry = CreateDefaultEntry();
  direct_entry.actor_task_id = std::string(kTaskId);
  direct_entry.conversation_anchor_id = "explicit_anchor";
  service_->AddCriticalAction(direct_entry);

  auto retrieved_nav = GetCriticalActionSync(nav_entry.critical_action_id);
  ASSERT_TRUE(retrieved_nav.has_value());
  EXPECT_EQ(retrieved_nav->conversation_anchor_id, "explicit_anchor");

  auto retrieved_direct =
      GetCriticalActionSync(direct_entry.critical_action_id);
  ASSERT_TRUE(retrieved_direct.has_value());
  EXPECT_EQ(retrieved_direct->conversation_anchor_id, "explicit_anchor");

  histogram_tester.ExpectUniqueSample(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kAlreadyPresent, 2);
}

TEST_F(CriticalActionServiceAnchorTest, ConversationAnchorMissingTaskId) {
  base::HistogramTester histogram_tester;

  CriticalActionEntry entry = CreateDefaultEntry();
  entry.actor_task_id = "";
  entry.conversation_anchor_id = "";
  service_->AddCriticalAction(entry);

  auto retrieved = GetCriticalActionSync(entry.critical_action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(retrieved->conversation_anchor_id, "");
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kMissingTaskId, 1);
}

TEST_F(CriticalActionServiceAnchorTest,
       ConversationAnchorCacheMissNotBackfilledDuringVisitWait) {
  base::HistogramTester histogram_tester;
  constexpr std::string_view kTaskId = "task_miss";
  constexpr int64_t kNavId = 103;
  constexpr int64_t kVisitId = 5003;

  CriticalActionEntry entry = CreateDefaultEntry();
  entry.actor_task_id = std::string(kTaskId);
  service_->AddCriticalActionWithNavigationId(entry, kNavId);

  // Setting an anchor while waiting for History visit commit must not
  // retroactively stamp the already-enqueued action.
  service_->SetActorTaskConversationAnchorId(kTaskId, "late_anchor");
  NotifyVisit(kNavId, kVisitId, kNewChain);

  auto retrieved = GetCriticalActionSync(entry.critical_action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(retrieved->visit_id, kVisitId);
  EXPECT_EQ(retrieved->conversation_anchor_id, "");
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kCacheMiss, 1);
}

TEST_F(CriticalActionServiceAnchorTest,
       ConversationAnchorExactMaxLengthAccepted) {
  base::HistogramTester histogram_tester;
  const std::string max_anchor(kMaxConversationAnchorIdLength, 'a');
  constexpr std::string_view kTaskId = "task_max_len";
  constexpr int64_t kNavId = 104;
  constexpr int64_t kVisitId = 5004;

  CriticalActionEntry direct_entry = CreateDefaultEntry();
  direct_entry.conversation_anchor_id = max_anchor;
  service_->AddCriticalAction(direct_entry);

  service_->SetActorTaskConversationAnchorId(kTaskId, max_anchor);
  CriticalActionEntry cached_entry = CreateDefaultEntry();
  cached_entry.actor_task_id = std::string(kTaskId);
  service_->AddCriticalActionWithNavigationId(cached_entry, kNavId);
  NotifyVisit(kNavId, kVisitId, kNewChain);

  auto retrieved_direct =
      GetCriticalActionSync(direct_entry.critical_action_id);
  ASSERT_TRUE(retrieved_direct.has_value());
  EXPECT_EQ(retrieved_direct->conversation_anchor_id, max_anchor);

  auto retrieved_cached =
      GetCriticalActionSync(cached_entry.critical_action_id);
  ASSERT_TRUE(retrieved_cached.has_value());
  EXPECT_EQ(retrieved_cached->conversation_anchor_id, max_anchor);

  histogram_tester.ExpectTotalCount(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor", 2);
  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kAlreadyPresent, 1);
  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kResolvedFromCache, 1);
}

TEST_F(CriticalActionServiceAnchorTest,
       OversizedConversationAnchorOnEntryDropped) {
  base::HistogramTester histogram_tester;
  constexpr std::string_view kTaskId = "task_oversized_entry";
  const std::string oversized_anchor(kMaxConversationAnchorIdLength + 1, 'x');
  constexpr int64_t kNavId = 105;
  constexpr int64_t kVisitId = 5005;

  service_->SetActorTaskConversationAnchorId(kTaskId, "valid_anchor");

  CriticalActionEntry nav_entry = CreateDefaultEntry();
  nav_entry.actor_task_id = std::string(kTaskId);
  nav_entry.conversation_anchor_id = oversized_anchor;
  service_->AddCriticalActionWithNavigationId(nav_entry, kNavId);
  NotifyVisit(kNavId, kVisitId, kNewChain);

  CriticalActionEntry direct_entry = CreateDefaultEntry();
  direct_entry.actor_task_id = std::string(kTaskId);
  direct_entry.conversation_anchor_id = oversized_anchor;
  service_->AddCriticalAction(direct_entry);

  auto retrieved_nav = GetCriticalActionSync(nav_entry.critical_action_id);
  ASSERT_TRUE(retrieved_nav.has_value());
  EXPECT_EQ(retrieved_nav->conversation_anchor_id, "");

  auto retrieved_direct =
      GetCriticalActionSync(direct_entry.critical_action_id);
  ASSERT_TRUE(retrieved_direct.has_value());
  EXPECT_EQ(retrieved_direct->conversation_anchor_id, "");

  histogram_tester.ExpectUniqueSample(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kDroppedTooLong, 2);
}

TEST_F(CriticalActionServiceAnchorTest,
       OversizedConversationAnchorInCacheInvalidatesPreviousAnchor) {
  base::HistogramTester histogram_tester;
  constexpr std::string_view kTaskId = "task_oversized_cache";

  service_->SetActorTaskConversationAnchorId(kTaskId, "turn_1");
  CriticalActionEntry entry1 = CreateDefaultEntry();
  entry1.actor_task_id = std::string(kTaskId);
  service_->AddCriticalAction(entry1);

  auto retrieved1 = GetCriticalActionSync(entry1.critical_action_id);
  ASSERT_TRUE(retrieved1.has_value());
  EXPECT_EQ(retrieved1->conversation_anchor_id, "turn_1");

  // Setting an oversized anchor must invalidate `"turn_1"` and record
  // `kDroppedTooLong` rather than `kCacheMiss`.
  service_->SetActorTaskConversationAnchorId(
      kTaskId, std::string(kMaxConversationAnchorIdLength + 1, 'z'));
  CriticalActionEntry entry2 = CreateDefaultEntry();
  entry2.actor_task_id = std::string(kTaskId);
  service_->AddCriticalAction(entry2);

  auto retrieved2 = GetCriticalActionSync(entry2.critical_action_id);
  ASSERT_TRUE(retrieved2.has_value());
  EXPECT_EQ(retrieved2->conversation_anchor_id, "");

  // Setting a valid anchor afterwards recovers normal resolution.
  service_->SetActorTaskConversationAnchorId(kTaskId, "turn_3");
  CriticalActionEntry entry3 = CreateDefaultEntry();
  entry3.actor_task_id = std::string(kTaskId);
  service_->AddCriticalAction(entry3);

  auto retrieved3 = GetCriticalActionSync(entry3.critical_action_id);
  ASSERT_TRUE(retrieved3.has_value());
  EXPECT_EQ(retrieved3->conversation_anchor_id, "turn_3");

  histogram_tester.ExpectTotalCount(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor", 3);
  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kResolvedFromCache, 2);
  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kDroppedTooLong, 1);
  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kCacheMiss, 0);
}

TEST_F(CriticalActionServiceAnchorTest,
       EmptyConversationAnchorClearsDroppedTooLongState) {
  base::HistogramTester histogram_tester;
  constexpr std::string_view kTaskId = "task_oversized_then_cleared";

  service_->SetActorTaskConversationAnchorId(
      kTaskId, std::string(kMaxConversationAnchorIdLength + 1, 'z'));
  // Clearing the anchor also clears the dropped state, so the next action
  // records `kCacheMiss` rather than `kDroppedTooLong`.
  service_->SetActorTaskConversationAnchorId(kTaskId, "");
  CriticalActionEntry entry = CreateDefaultEntry();
  entry.actor_task_id = std::string(kTaskId);
  service_->AddCriticalAction(entry);

  auto retrieved = GetCriticalActionSync(entry.critical_action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(retrieved->conversation_anchor_id, "");

  histogram_tester.ExpectUniqueSample(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kCacheMiss, 1);
}

TEST_F(CriticalActionServiceAnchorTest,
       SetActorTaskConversationAnchorIdEmptyInputsClearOrIgnore) {
  base::HistogramTester histogram_tester;
  constexpr std::string_view kTaskId = "task_clear";

  // Empty task ID is a safe no-op, and clearing an absent task ID is a no-op.
  service_->SetActorTaskConversationAnchorId("", "turn_1");
  service_->SetActorTaskConversationAnchorId(kTaskId, "");

  service_->SetActorTaskConversationAnchorId(kTaskId, "turn_1");
  CriticalActionEntry entry1 = CreateDefaultEntry();
  entry1.actor_task_id = std::string(kTaskId);
  service_->AddCriticalAction(entry1);

  auto retrieved1 = GetCriticalActionSync(entry1.critical_action_id);
  ASSERT_TRUE(retrieved1.has_value());
  EXPECT_EQ(retrieved1->conversation_anchor_id, "turn_1");

  // Passing an empty anchor clears the cached value for `kTaskId`.
  service_->SetActorTaskConversationAnchorId(kTaskId, "");
  CriticalActionEntry entry2 = CreateDefaultEntry();
  entry2.actor_task_id = std::string(kTaskId);
  service_->AddCriticalAction(entry2);

  auto retrieved2 = GetCriticalActionSync(entry2.critical_action_id);
  ASSERT_TRUE(retrieved2.has_value());
  EXPECT_EQ(retrieved2->conversation_anchor_id, "");

  histogram_tester.ExpectTotalCount(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor", 2);
  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kResolvedFromCache, 1);
  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kCacheMiss, 1);
}

// Configures an anchor cache capacity of 1 to check that
// `max_task_to_anchor_cache_capacity` is plumbed through.
class CriticalActionServiceSmallAnchorCacheTest
    : public CriticalActionServiceAnchorTest {
 public:
  CriticalActionServiceSmallAnchorCacheTest()
      : CriticalActionServiceAnchorTest(
            /*action_level_enabled=*/true,
            {{"max_task_to_anchor_cache_capacity", "1"}}) {}
};

TEST_F(CriticalActionServiceSmallAnchorCacheTest,
       TaskToAnchorCacheRespectsCapacity) {
  base::HistogramTester histogram_tester;

  service_->SetActorTaskConversationAnchorId("task_1", "anchor_1");
  // With capacity 1, caching `"task_2"` evicts `"task_1"`.
  service_->SetActorTaskConversationAnchorId("task_2", "anchor_2");

  CriticalActionEntry check_task_1 = CreateDefaultEntry();
  check_task_1.actor_task_id = "task_1";
  service_->AddCriticalAction(check_task_1);

  CriticalActionEntry check_task_2 = CreateDefaultEntry();
  check_task_2.actor_task_id = "task_2";
  service_->AddCriticalAction(check_task_2);

  auto retrieved_task_1 =
      GetCriticalActionSync(check_task_1.critical_action_id);
  ASSERT_TRUE(retrieved_task_1.has_value());
  EXPECT_EQ(retrieved_task_1->conversation_anchor_id, "");

  auto retrieved_task_2 =
      GetCriticalActionSync(check_task_2.critical_action_id);
  ASSERT_TRUE(retrieved_task_2.has_value());
  EXPECT_EQ(retrieved_task_2->conversation_anchor_id, "anchor_2");

  histogram_tester.ExpectTotalCount(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor", 2);
  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kCacheMiss, 1);
  histogram_tester.ExpectBucketCount(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kResolvedFromCache, 1);
}

// `Shutdown()` also clears `task_to_anchor_cache_`, but that is not observable
// through the public API because every entry point returns early once the
// backend is gone. This test only verifies that the anchor APIs are safe no-ops
// after shutdown.
TEST_F(CriticalActionServiceAnchorTest,
       ConversationAnchorApisNoOpAfterShutdown) {
  base::HistogramTester histogram_tester;
  constexpr std::string_view kTaskId = "task_shutdown";

  service_->SetActorTaskConversationAnchorId(kTaskId, "turn_1");
  CriticalActionEntry before_shutdown = CreateDefaultEntry();
  before_shutdown.actor_task_id = std::string(kTaskId);
  service_->AddCriticalAction(before_shutdown);

  auto retrieved = GetCriticalActionSync(before_shutdown.critical_action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(retrieved->conversation_anchor_id, "turn_1");

  service_->Shutdown();

  // Post-shutdown calls to anchor cache and action logging APIs must be safe
  // no-ops without emitting additional anchor resolution histograms.
  service_->SetActorTaskConversationAnchorId(kTaskId, "turn_2");
  service_->SetActorTaskConversationAnchorId(kTaskId, "");

  CriticalActionEntry after_shutdown = CreateDefaultEntry();
  after_shutdown.actor_task_id = std::string(kTaskId);
  service_->AddCriticalActionWithNavigationId(after_shutdown,
                                              /*navigation_id=*/42);
  service_->AddCriticalAction(after_shutdown);

  histogram_tester.ExpectUniqueSample(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kResolvedFromCache, 1);
  FlushBackend();
}

TEST_F(CriticalActionServiceAnchorTest, DeleteAllHistoryClearsAnchorCache) {
  base::HistogramTester histogram_tester;
  constexpr std::string_view kTaskId = "task_wipe";

  service_->SetActorTaskConversationAnchorId(kTaskId, "turn_before_wipe");
  service_->OnHistoryDeletions(nullptr, history::DeletionInfo::ForAllHistory());

  CriticalActionEntry entry = CreateDefaultEntry();
  entry.actor_task_id = std::string(kTaskId);
  service_->AddCriticalAction(entry);

  std::optional<CriticalActionEntry> retrieved =
      GetCriticalActionSync(entry.critical_action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_TRUE(retrieved->conversation_anchor_id.empty());
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor",
      ConversationAnchorResolutionOutcome::kCacheMiss, 1);
}

TEST_F(CriticalActionServiceAnchorTest,
       ZeroNavigationIdRecordsNoConversationAnchorOutcome) {
  base::HistogramTester histogram_tester;
  constexpr std::string_view kTaskId = "task_zero_nav";
  service_->SetActorTaskConversationAnchorId(kTaskId, "turn_1");

  CriticalActionEntry entry = CreateDefaultEntry();
  entry.actor_task_id = std::string(kTaskId);
  service_->AddCriticalActionWithNavigationId(entry, /*navigation_id=*/0);

  histogram_tester.ExpectUniqueSample(
      "CriticalActions.VisitIdResolutionOutcome.Actor",
      VisitIdResolutionOutcome::kDroppedNoNavigationId, 1);
  histogram_tester.ExpectTotalCount(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor", 0);
}

TEST_F(CriticalActionServiceTest,
       ZeroNavigationIdAfterShutdownRecordsNoVisitIdOutcome) {
  base::HistogramTester histogram_tester;
  service_->Shutdown();

  service_->AddCriticalActionWithNavigationId(CreateDefaultEntry(),
                                              /*navigation_id=*/0);

  histogram_tester.ExpectTotalCount(
      "CriticalActions.VisitIdResolutionOutcome.Actor", 0);
}

// With `enable_turn_id_based_chat_linkouts` off, anchors are neither cached nor
// resolved, and no ConversationAnchorResolutionOutcome is recorded. A
// caller-provided anchor is still stored as before, unless it is oversized.
class CriticalActionServiceTurnIdBasedDisabledTest
    : public CriticalActionServiceAnchorTest {
 public:
  CriticalActionServiceTurnIdBasedDisabledTest()
      : CriticalActionServiceAnchorTest(/*turn_id_based_enabled=*/false) {}
};

TEST_F(CriticalActionServiceTurnIdBasedDisabledTest,
       ConversationAnchorsNotCachedOrResolved) {
  base::HistogramTester histogram_tester;
  constexpr std::string_view kTaskId = "task_disabled";
  constexpr int64_t kNavId = 106;
  constexpr int64_t kVisitId = 5006;

  service_->SetActorTaskConversationAnchorId(kTaskId, "turn_1");
  CriticalActionEntry direct_entry = CreateDefaultEntry();
  direct_entry.actor_task_id = std::string(kTaskId);
  service_->AddCriticalAction(direct_entry);

  CriticalActionEntry nav_entry = CreateDefaultEntry();
  nav_entry.actor_task_id = std::string(kTaskId);
  service_->AddCriticalActionWithNavigationId(nav_entry, kNavId);
  NotifyVisit(kNavId, kVisitId, kNewChain);

  CriticalActionEntry explicit_entry = CreateDefaultEntry();
  explicit_entry.actor_task_id = std::string(kTaskId);
  explicit_entry.conversation_anchor_id = "explicit_anchor";
  service_->AddCriticalAction(explicit_entry);

  CriticalActionEntry oversized_entry = CreateDefaultEntry();
  oversized_entry.actor_task_id = std::string(kTaskId);
  oversized_entry.conversation_anchor_id =
      std::string(kMaxConversationAnchorIdLength + 1, 'x');
  service_->AddCriticalAction(oversized_entry);

  auto retrieved_direct =
      GetCriticalActionSync(direct_entry.critical_action_id);
  ASSERT_TRUE(retrieved_direct.has_value());
  EXPECT_EQ(retrieved_direct->conversation_anchor_id, "");

  auto retrieved_nav = GetCriticalActionSync(nav_entry.critical_action_id);
  ASSERT_TRUE(retrieved_nav.has_value());
  EXPECT_EQ(retrieved_nav->visit_id, kVisitId);
  EXPECT_EQ(retrieved_nav->conversation_anchor_id, "");

  auto retrieved_explicit =
      GetCriticalActionSync(explicit_entry.critical_action_id);
  ASSERT_TRUE(retrieved_explicit.has_value());
  EXPECT_EQ(retrieved_explicit->conversation_anchor_id, "explicit_anchor");

  auto retrieved_oversized =
      GetCriticalActionSync(oversized_entry.critical_action_id);
  ASSERT_TRUE(retrieved_oversized.has_value());
  EXPECT_EQ(retrieved_oversized->conversation_anchor_id, "");

  histogram_tester.ExpectTotalCount(
      "CriticalActions.ConversationAnchorResolutionOutcome.Actor", 0);
}

// Observes `service_` with `observer_` for the duration of each test.
class CriticalActionServiceObserverTest : public CriticalActionServiceTest {
 protected:
  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(CriticalActionServiceTest::SetUp());
    service_->AddObserver(&observer_);
  }

  void TearDown() override {
    // Observers must be removed before the service is destroyed.
    if (service_) {
      service_->RemoveObserver(&observer_);
    }
    CriticalActionServiceTest::TearDown();
  }

  RecordingObserver observer_;
};

TEST_F(CriticalActionServiceObserverTest, NotifiesOnAddCriticalAction) {
  CriticalActionEntry entry = CreateDefaultEntry(ActionType::kCredentialAccess);
  entry.actor_task_id = "task_1";
  entry.metadata = "{\"scopes\": [\"profile\"]}";

  service_->AddCriticalAction(entry);

  ASSERT_EQ(observer_.notifications().size(), 1u);
  EXPECT_EQ(observer_.notifications()[0].entry, entry);
  EXPECT_EQ(observer_.notifications()[0].navigation_id, std::nullopt);
}

// The observer is notified while the entry is still waiting for its visit,
// i.e. before it is persisted.
TEST_F(CriticalActionServiceObserverTest,
       NotifiesOnAddWithNavigationIdBeforeVisitResolution) {
  constexpr int64_t kNavId = 201;
  CriticalActionEntry entry = CreateDefaultEntry();

  service_->AddCriticalActionWithNavigationId(entry, kNavId);

  ASSERT_EQ(observer_.notifications().size(), 1u);
  EXPECT_EQ(observer_.notifications()[0].entry, entry);
  EXPECT_EQ(observer_.notifications()[0].navigation_id, kNavId);
  EXPECT_FALSE(GetCriticalActionSync(entry.critical_action_id).has_value());
}

// The service drops entries without a navigation ID, but observers still get
// them.
TEST_F(CriticalActionServiceObserverTest, NotifiesOnZeroNavigationId) {
  base::HistogramTester histogram_tester;
  constexpr int64_t kNoNavigationId = 0;
  CriticalActionEntry entry = CreateDefaultEntry();

  service_->AddCriticalActionWithNavigationId(entry, kNoNavigationId);

  ASSERT_EQ(observer_.notifications().size(), 1u);
  EXPECT_EQ(observer_.notifications()[0].entry, entry);
  EXPECT_EQ(observer_.notifications()[0].navigation_id, kNoNavigationId);
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.VisitIdResolutionOutcome.Actor",
      VisitIdResolutionOutcome::kDroppedNoNavigationId, 1);
  EXPECT_FALSE(GetCriticalActionSync(entry.critical_action_id).has_value());
}

// An entry that is dropped because its navigation is discarded was notified
// once, when it was added.
TEST_F(CriticalActionServiceObserverTest,
       DoesNotNotifyAgainWhenNavigationDiscarded) {
  base::HistogramTester histogram_tester;
  constexpr int64_t kNavId = 202;
  service_->AddCriticalActionWithNavigationId(CreateDefaultEntry(), kNavId);
  ASSERT_EQ(observer_.notifications().size(), 1u);

  service_->OnNavigationDiscarded(kNavId);

  histogram_tester.ExpectUniqueSample(
      "CriticalActions.VisitIdResolutionOutcome.Actor",
      VisitIdResolutionOutcome::kEvictedNavigatedAway, 1);
  EXPECT_EQ(observer_.notifications().size(), 1u);
}

// An entry that is evicted from the navigation cache was notified once, when
// it was added.
TEST_F(CriticalActionServiceObserverTest, DoesNotNotifyAgainWhenEntryEvicted) {
  base::HistogramTester histogram_tester;
  constexpr int64_t kNavId = 1000;
  const CriticalActionEntry evicted_entry =
      CreateDefaultEntry(ActionType::kFormFill, ActionSource::kPasswordManager);
  service_->AddCriticalActionWithNavigationId(evicted_entry, kNavId);
  ASSERT_EQ(observer_.notifications().size(), 1u);

  // Add entries for other navigations until `kNavId` is evicted.
  const CriticalActionEntry other_entry =
      CreateDefaultEntry(ActionType::kFormFill, ActionSource::kAutofill);
  const int64_t max_capacity =
      static_cast<int64_t>(features::kMaxNavigationCacheCapacity.Get());
  for (int64_t next_id = kNavId + 1; next_id <= kNavId + max_capacity;
       ++next_id) {
    service_->AddCriticalActionWithNavigationId(other_entry, next_id);
  }

  histogram_tester.ExpectUniqueSample(
      "CriticalActions.VisitIdResolutionOutcome.PasswordManager",
      VisitIdResolutionOutcome::kEvictedCapacityExceeded, 1);
  EXPECT_EQ(std::ranges::count_if(
                observer_.notifications(),
                [&](const RecordingObserver::Notification& notification) {
                  return notification.entry.critical_action_id ==
                         evicted_entry.critical_action_id;
                }),
            1);
}

// An entry that is dropped because the service shuts down while it waits for
// its visit was notified once, when it was added.
TEST_F(CriticalActionServiceObserverTest,
       DoesNotNotifyAgainWhenPendingActionDroppedOnShutdown) {
  base::HistogramTester histogram_tester;
  // No visit is reported for this navigation, so the entry stays pending.
  constexpr int64_t kNavId = 204;
  service_->AddCriticalActionWithNavigationId(CreateDefaultEntry(), kNavId);
  ASSERT_EQ(observer_.notifications().size(), 1u);

  service_->Shutdown();

  histogram_tester.ExpectUniqueSample(
      "CriticalActions.VisitIdResolutionOutcome.Actor",
      VisitIdResolutionOutcome::kEvictedServiceShutdown, 1);
  EXPECT_EQ(observer_.notifications().size(), 1u);
}

// Resolving the visit of a pending entry persists it without notifying again.
TEST_F(CriticalActionServiceObserverTest, DoesNotNotifyAgainOnVisitResolution) {
  constexpr int64_t kNavId = 203;
  constexpr int64_t kVisitId = 6001;
  CriticalActionEntry entry = CreateDefaultEntry();
  service_->AddCriticalActionWithNavigationId(entry, kNavId);
  ASSERT_EQ(observer_.notifications().size(), 1u);

  NotifyVisit(kNavId, kVisitId, kNewChain);

  std::optional<CriticalActionEntry> retrieved =
      GetCriticalActionSync(entry.critical_action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(retrieved->visit_id, kVisitId);
  EXPECT_EQ(observer_.notifications().size(), 1u);
}

TEST_F(CriticalActionServiceObserverTest, DoesNotNotifyAfterShutdown) {
  service_->Shutdown();

  service_->AddCriticalAction(CreateDefaultEntry());
  service_->AddCriticalActionWithNavigationId(CreateDefaultEntry(),
                                              /*navigation_id=*/42);
  service_->AddCriticalActionWithNavigationId(CreateDefaultEntry(),
                                              /*navigation_id=*/0);

  EXPECT_TRUE(observer_.notifications().empty());
}

// Every registered observer is notified, and an observer stops being notified
// once it is removed.
TEST_F(CriticalActionServiceObserverTest, NotifiesAllObserversUntilRemoved) {
  RecordingObserver other_observer;
  service_->AddObserver(&other_observer);

  service_->AddCriticalAction(CreateDefaultEntry());
  EXPECT_EQ(observer_.notifications().size(), 1u);
  EXPECT_EQ(other_observer.notifications().size(), 1u);

  service_->RemoveObserver(&other_observer);
  service_->AddCriticalAction(CreateDefaultEntry());
  EXPECT_EQ(observer_.notifications().size(), 2u);
  EXPECT_EQ(other_observer.notifications().size(), 1u);
}

// The observer gets the entry as it was submitted: the visit, conversation, and
// conversation anchor that the service resolves for the persisted entry are not
// applied to it, and invalid or oversized metadata is passed as is before the
// service drops it for persistence.
TEST_F(CriticalActionServiceAnchorTest, ObserverGetsEntryAsSubmitted) {
  constexpr char kTaskId[] = "task_observer";
  constexpr int64_t kNavId = 107;
  constexpr int64_t kVisitId = 5007;
  // Make all three resolvable by the time the entries are added.
  NotifyVisit(kNavId, kVisitId, kNewChain);
  service_->SetCriticalActionsConversationId({std::string(kTaskId)}, "conv_1");
  service_->SetActorTaskConversationAnchorId(kTaskId, "turn_1");

  CriticalActionEntry entry = CreateDefaultEntry();
  entry.actor_task_id = std::string(kTaskId);
  entry.metadata = std::string(kMaxMetadataLength + 1, 'x');
  // An entry for `AddCriticalAction()`, which resolves no visit.
  CriticalActionEntry entry_without_navigation = CreateDefaultEntry();
  entry_without_navigation.actor_task_id = std::string(kTaskId);
  entry_without_navigation.metadata = "not json";
  RecordingObserver observer;
  service_->AddObserver(&observer);
  service_->AddCriticalActionWithNavigationId(entry, kNavId);
  service_->AddCriticalAction(entry_without_navigation);
  service_->RemoveObserver(&observer);

  ASSERT_EQ(observer.notifications().size(), 2u);
  EXPECT_EQ(observer.notifications()[0].entry, entry);
  EXPECT_EQ(observer.notifications()[0].navigation_id, kNavId);
  EXPECT_EQ(observer.notifications()[1].entry, entry_without_navigation);
  EXPECT_EQ(observer.notifications()[1].navigation_id, std::nullopt);

  std::optional<CriticalActionEntry> retrieved =
      GetCriticalActionSync(entry.critical_action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(retrieved->visit_id, kVisitId);
  EXPECT_EQ(retrieved->conversation_id, "conv_1");
  EXPECT_EQ(retrieved->conversation_anchor_id, "turn_1");
  EXPECT_TRUE(retrieved->metadata.empty());

  retrieved =
      GetCriticalActionSync(entry_without_navigation.critical_action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(retrieved->conversation_id, "conv_1");
  EXPECT_EQ(retrieved->conversation_anchor_id, "turn_1");
  EXPECT_TRUE(retrieved->metadata.empty());
}

TEST_F(CriticalActionServiceTest, MetadataValidationOnDirectAndQueuedAdd) {
  const std::string exact_max = MakeJsonObjectOfSize(kMaxMetadataLength);
  ASSERT_EQ(exact_max.size(), kMaxMetadataLength);

  struct MetadataCase {
    std::string_view name;
    std::string input;
    std::string expected;
    std::optional<MetadataDropReason> expected_drop_reason;
  };
  const std::vector<MetadataCase> cases = {
      {"exact_max_length", exact_max, exact_max, std::nullopt},
      {"empty", "", "", std::nullopt},
      {"empty_object", "{}", "{}", std::nullopt},
      {"oversized_by_one", MakeJsonObjectOfSize(kMaxMetadataLength + 1), "",
       MetadataDropReason::kServiceTooLong},
      {"oversized_5mib", std::string(5 * 1024 * 1024, 'x'), "",
       MetadataDropReason::kServiceTooLong},
      {"malformed_json", "not json", "",
       MetadataDropReason::kServiceInvalidJson},
      {"non_dict_json", "[1,2,3]", "", MetadataDropReason::kServiceInvalidJson},
  };

  int64_t next_nav_id = 7000;
  int64_t next_visit_id = 8000;
  for (const MetadataCase& test_case : cases) {
    SCOPED_TRACE(test_case.name);
    base::HistogramTester histogram_tester;

    CriticalActionEntry direct_entry =
        CreateDefaultEntry(ActionType::kWebMcpTool);
    direct_entry.visit_id = next_visit_id++;
    direct_entry.metadata = test_case.input;
    service_->AddCriticalAction(direct_entry);

    const int64_t nav_id = next_nav_id++;
    const int64_t visit_id = next_visit_id++;
    CriticalActionEntry queued_entry =
        CreateDefaultEntry(ActionType::kWebMcpTool);
    queued_entry.metadata = test_case.input;
    service_->AddCriticalActionWithNavigationId(queued_entry, nav_id);

    // Verify the service sanitized `metadata` (and released any oversized
    // buffer) before queuing in `navigation_cache_`, independent of the
    // database's own guard.
    base::span<const CriticalActionEntry> pending =
        GetPendingActionsForNavigation(nav_id);
    ASSERT_EQ(pending.size(), 1u);
    EXPECT_EQ(pending[0].metadata, test_case.expected);
    if (test_case.input.size() > kMaxMetadataLength) {
      EXPECT_LE(pending[0].metadata.capacity(), kMaxMetadataLength);
    }

    NotifyVisit(nav_id, visit_id, kNewChain);

    std::optional<CriticalActionEntry> retrieved_direct =
        GetCriticalActionSync(direct_entry.critical_action_id);
    ASSERT_TRUE(retrieved_direct.has_value());
    EXPECT_EQ(retrieved_direct->metadata, test_case.expected);
    EXPECT_EQ(retrieved_direct->visit_id, direct_entry.visit_id);
    EXPECT_EQ(retrieved_direct->action_type, ActionType::kWebMcpTool);

    std::optional<CriticalActionEntry> retrieved_queued =
        GetCriticalActionSync(queued_entry.critical_action_id);
    ASSERT_TRUE(retrieved_queued.has_value());
    EXPECT_EQ(retrieved_queued->metadata, test_case.expected);
    EXPECT_EQ(retrieved_queued->visit_id, visit_id);
    EXPECT_EQ(retrieved_queued->action_type, ActionType::kWebMcpTool);

    if (test_case.expected_drop_reason.has_value()) {
      // Exactly 2 service-level drops (direct + queued) and 0 database-write
      // drops because the service clears invalid metadata before persisting.
      histogram_tester.ExpectUniqueSample("CriticalActions.MetadataDropped",
                                          *test_case.expected_drop_reason, 2);
    } else {
      histogram_tester.ExpectTotalCount("CriticalActions.MetadataDropped", 0);
    }
  }
}

}  // namespace critical_actions
