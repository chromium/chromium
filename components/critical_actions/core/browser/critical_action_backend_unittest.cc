// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/critical_actions/core/browser/critical_action_backend.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/function_ref.h"
#include "base/rand_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "components/critical_actions/core/browser/critical_action_database.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "sql/database.h"
#include "sql/sqlite_result_code.h"
#include "sql/sqlite_result_code_values.h"
#include "sql/test/scoped_error_expecter.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/sqlite/sqlite3.h"

namespace critical_actions {

class CriticalActionBackendTest : public testing::Test {
 public:
  CriticalActionBackendTest() = default;

 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    db_path_ = temp_dir_.GetPath().AppendASCII("TestCriticalActions.db");
    backend_ = std::make_unique<CriticalActionBackend>(db_path_);
  }

  void TearDown() override { backend_.reset(); }

  void PrecreateDatabase() {
    CriticalActionDatabase setup_db(db_path_);
    ASSERT_EQ(setup_db.Init(), CriticalActionDatabase::InitStatus::kOk);
    setup_db.Close();
  }

  CriticalActionEntry CreateEntry(std::string id = "") {
    CriticalActionEntry entry;
    entry.critical_action_id =
        id.empty() ? base::Uuid::GenerateRandomV4().AsLowercaseString()
                   : std::move(id);
    entry.timestamp = base::Time::Now();
    entry.action_type = ActionType::kFormFill;
    return entry;
  }

  CriticalActionEntry CreateEntryWithVisitId(std::string id, int64_t visit_id) {
    CriticalActionEntry entry = CreateEntry(std::move(id));
    entry.visit_id = visit_id;
    return entry;
  }

  // Persists `entries` through a backend of an earlier session, which closes
  // the database again when it goes away.
  void PersistInPreviousSession(
      const std::vector<CriticalActionEntry>& entries) {
    CriticalActionBackend previous_session_backend(db_path_);
    for (const CriticalActionEntry& entry : entries) {
      previous_session_backend.AddCriticalAction(entry);
    }
  }

  // Recreates `backend_` with the given bounds on pending deletions.
  void RecreateBackendWithPendingLimits(size_t max_pending_deletions,
                                        size_t max_pending_visit_ids) {
    backend_.reset();
    backend_ = std::make_unique<CriticalActionBackend>(
        db_path_, max_pending_deletions, max_pending_visit_ids);
  }

  // Holds a lock on the database until `UnlockDatabase()`, and makes `backend_`
  // stop waiting for the lock immediately, so that opening the database fails
  // with SQLITE_BUSY right away.
  void LockDatabase() {
    backend_->SetBusyTimeoutForTesting(base::TimeDelta());
    ASSERT_TRUE(lock_holder_.Open(db_path_));
  }
  void UnlockDatabase() { lock_holder_.Close(); }

  // Runs `operation`, which must fail to open the database with SQLITE_BUSY.
  void RunExpectingBusy(base::FunctionRef<void()> operation) {
    sql::test::ScopedErrorExpecter expecter;
    expecter.ExpectError(SQLITE_BUSY);
    operation();
    EXPECT_TRUE(expecter.SawExpectedErrors());
  }

  bool HasAction(std::string_view critical_action_id) {
    return backend_->GetCriticalAction(critical_action_id).has_value();
  }

  size_t PendingDeletionCount() {
    return backend_->GetPendingDeletionCountForTesting();
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::ScopedTempDir temp_dir_;
  base::FilePath db_path_;
  std::unique_ptr<CriticalActionBackend> backend_;
  sql::Database lock_holder_{sql::Database::Tag("CriticalActions")};
};

TEST_F(CriticalActionBackendTest, AddCreatesDatabase) {
  CriticalActionEntry entry = CreateEntry("first_write");
  backend_->AddCriticalAction(entry);
  EXPECT_TRUE(base::PathExists(db_path_));

  auto retrieved = backend_->GetCriticalAction(entry.critical_action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(*retrieved, entry);
}

// Reads and deletions have nothing to operate on until something was added, so
// they must return gracefully without creating an empty database.
TEST_F(CriticalActionBackendTest, ReadsAndDeletionsDoNotCreateDatabase) {
  const std::string action_id =
      base::Uuid::GenerateRandomV4().AsLowercaseString();

  backend_->SetCriticalActionsConversationId({action_id}, "conv_id");
  EXPECT_FALSE(backend_->GetCriticalAction(action_id).has_value());
  EXPECT_TRUE(
      backend_->GetCriticalActions(CriticalActionQueryOptions()).empty());
  backend_->DeleteCriticalAction(action_id);
  backend_->DeleteCriticalActionsInTimeRange(base::Time(), base::Time::Max());
  backend_->DeleteCriticalActionsByVisitIds({123, 456});
  backend_->DeleteAllCriticalActions();

  EXPECT_FALSE(base::PathExists(db_path_));
  // Nothing to delete without a database file, so nothing is queued either.
  EXPECT_EQ(PendingDeletionCount(), 0u);

  // A later write still opens (and creates) the database.
  CriticalActionEntry entry = CreateEntry(action_id);
  backend_->AddCriticalAction(entry);
  EXPECT_TRUE(base::PathExists(db_path_));
  EXPECT_TRUE(backend_->GetCriticalAction(action_id).has_value());
}

// Reads open a database persisted by an earlier session.
TEST_F(CriticalActionBackendTest, ReadOpensExistingDatabase) {
  CriticalActionEntry entry = CreateEntry("persisted");
  {
    CriticalActionBackend previous_session_backend(db_path_);
    previous_session_backend.AddCriticalAction(entry);
  }

  auto retrieved = backend_->GetCriticalAction(entry.critical_action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(*retrieved, entry);
}

// Once a read or deletion finds no database file, later reads and deletions
// don't check the filesystem again until a write opens the database. Only the
// backend creates the file, so a file created by anything else in the meantime
// is only picked up by the next write.
TEST_F(CriticalActionBackendTest, MissingDatabaseFileIsCachedUntilWrite) {
  CriticalActionEntry persisted = CreateEntry("persisted");
  EXPECT_FALSE(
      backend_->GetCriticalAction(persisted.critical_action_id).has_value());

  {
    CriticalActionBackend other_backend(db_path_);
    other_backend.AddCriticalAction(persisted);
  }
  ASSERT_TRUE(base::PathExists(db_path_));
  EXPECT_FALSE(
      backend_->GetCriticalAction(persisted.critical_action_id).has_value());

  CriticalActionEntry entry = CreateEntry("first_write");
  backend_->AddCriticalAction(entry);
  EXPECT_TRUE(
      backend_->GetCriticalAction(entry.critical_action_id).has_value());
  EXPECT_TRUE(
      backend_->GetCriticalAction(persisted.critical_action_id).has_value());
}

TEST_F(CriticalActionBackendTest, DeletionOpensExistingDatabase) {
  CriticalActionEntry entry = CreateEntry("persisted");
  {
    CriticalActionBackend previous_session_backend(db_path_);
    previous_session_backend.AddCriticalAction(entry);
  }

  // The first operation of this session is a deletion.
  backend_->DeleteCriticalActionsInTimeRange(base::Time(), base::Time::Max());
  EXPECT_FALSE(
      backend_->GetCriticalAction(entry.critical_action_id).has_value());
}

TEST_F(CriticalActionBackendTest, DeleteAllOpensExistingDatabase) {
  PersistInPreviousSession(
      {CreateEntry("persisted_1"), CreateEntry("persisted_2")});

  backend_->DeleteAllCriticalActions();
  EXPECT_FALSE(HasAction("persisted_1"));
  EXPECT_FALSE(HasAction("persisted_2"));
}

TEST_F(CriticalActionBackendTest, ForwardCallsToDatabase) {
  const std::string action_id =
      base::Uuid::GenerateRandomV4().AsLowercaseString();
  CriticalActionEntry entry;
  entry.critical_action_id = action_id;
  entry.timestamp = base::Time::Now();
  entry.visit_id = base::RandIntInclusive(1, 1000000);
  entry.conversation_id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  entry.actor_task_id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  entry.action_type = ActionType::kFormFill;
  entry.metadata = "{}";

  // Verify basic crud operations are successfully forwarded.
  backend_->AddCriticalAction(entry);

  auto retrieved = backend_->GetCriticalAction(action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(*retrieved, entry);

  backend_->DeleteCriticalAction(action_id);
  EXPECT_FALSE(backend_->GetCriticalAction(action_id).has_value());
}

TEST_F(CriticalActionBackendTest, SetCriticalActionsConversationId) {
  const std::string action_id = "backend_action_1";
  const std::string task_id = "backend_task_1";
  const std::string conv_id = "backend_conv_1";

  CriticalActionEntry entry;
  entry.critical_action_id = action_id;
  entry.timestamp = base::Time::Now();
  entry.actor_task_id = task_id;
  entry.action_type = ActionType::kCredentialAccess;

  backend_->AddCriticalAction(entry);

  auto retrieved = backend_->GetCriticalAction(action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_TRUE(retrieved->conversation_id.empty());

  backend_->SetCriticalActionsConversationId({action_id}, conv_id);

  retrieved = backend_->GetCriticalAction(action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(retrieved->conversation_id, conv_id);
}

TEST_F(CriticalActionBackendTest, BusyTimeoutRetriesAndRecoversOnTimer) {
  PrecreateDatabase();
  backend_->SetBusyTimeoutForTesting(base::TimeDelta());

  base::HistogramTester histogram_tester;
  sql::Database holder_db(sql::Database::Tag("CriticalActions"));
  ASSERT_TRUE(holder_db.Open(db_path_));

  {
    sql::test::ScopedErrorExpecter expecter;
    expecter.ExpectError(SQLITE_BUSY);
    backend_->AddCriticalAction(CreateEntry());
    EXPECT_TRUE(expecter.SawExpectedErrors());
  }
  histogram_tester.ExpectUniqueSample("CriticalActions.Database.SqliteError",
                                      sql::SqliteLoggedResultCode::kBusy, 1);

  // First retry at +1s fails while `holder_db` still holds its SHARED lock.
  {
    sql::test::ScopedErrorExpecter expecter;
    expecter.ExpectError(SQLITE_BUSY);
    task_environment_.FastForwardBy(base::Seconds(1));
    EXPECT_TRUE(expecter.SawExpectedErrors());
  }
  histogram_tester.ExpectUniqueSample("CriticalActions.Database.SqliteError",
                                      sql::SqliteLoggedResultCode::kBusy, 2);

  // Release the SHARED lock before the second retry (+2s) fires.
  holder_db.Close();
  task_environment_.FastForwardBy(base::Seconds(2));

  CriticalActionEntry entry = CreateEntry("recovered_after_timer");
  backend_->AddCriticalAction(entry);
  auto retrieved = backend_->GetCriticalAction(entry.critical_action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(*retrieved, entry);

  histogram_tester.ExpectUniqueSample("CriticalActions.Database.SqliteError",
                                      sql::SqliteLoggedResultCode::kBusy, 2);
}

TEST_F(CriticalActionBackendTest,
       OperationTriggersImmediateRetryOnceLockReleasedBeforeTimerFires) {
  PrecreateDatabase();
  backend_->SetBusyTimeoutForTesting(base::TimeDelta());

  sql::Database holder_db(sql::Database::Tag("CriticalActions"));
  ASSERT_TRUE(holder_db.Open(db_path_));

  // Initial attempt + 2 timer retries (1s, 2s) fail; next timer is at +4s.
  {
    sql::test::ScopedErrorExpecter expecter;
    expecter.ExpectError(SQLITE_BUSY);
    backend_->AddCriticalAction(CreateEntry());
    task_environment_.FastForwardBy(base::Seconds(3));
    EXPECT_TRUE(expecter.SawExpectedErrors());
  }

  // Advance 1.5s into the 4s backoff window (past the 1s minimum interval) and
  // release `holder_db`. An incoming write must immediately recover and persist
  // without waiting for the remaining 2.5s of the timer.
  task_environment_.FastForwardBy(base::Milliseconds(1500));
  holder_db.Close();

  CriticalActionEntry entry = CreateEntry("recovered_on_demand");
  backend_->AddCriticalAction(entry);

  auto retrieved = backend_->GetCriticalAction(entry.critical_action_id);
  ASSERT_TRUE(retrieved.has_value());
  EXPECT_EQ(*retrieved, entry);
}

TEST_F(CriticalActionBackendTest,
       BurstDuringBackoffWindowDoesNotExhaustRetriesEarly) {
  PrecreateDatabase();
  backend_->SetBusyTimeoutForTesting(base::TimeDelta());

  base::HistogramTester histogram_tester;
  sql::Database holder_db(sql::Database::Tag("CriticalActions"));
  ASSERT_TRUE(holder_db.Open(db_path_));

  {
    sql::test::ScopedErrorExpecter expecter;
    expecter.ExpectError(SQLITE_BUSY);
    backend_->AddCriticalAction(CreateEntry());

    // A burst of calls within <1s of the failed attempt must not trigger extra
    // open attempts.
    for (int i = 0; i < 5; ++i) {
      backend_->AddCriticalAction(CreateEntry());
    }
    EXPECT_TRUE(expecter.SawExpectedErrors());
  }
  histogram_tester.ExpectUniqueSample("CriticalActions.Database.SqliteError",
                                      sql::SqliteLoggedResultCode::kBusy, 1);

  holder_db.Close();
  task_environment_.FastForwardBy(base::Seconds(1));

  CriticalActionEntry entry = CreateEntry("after_burst");
  backend_->AddCriticalAction(entry);
  EXPECT_TRUE(
      backend_->GetCriticalAction(entry.critical_action_id).has_value());
}

TEST_F(CriticalActionBackendTest, ExhaustedBusyRetriesStopsRetrying) {
  PrecreateDatabase();
  backend_->SetBusyTimeoutForTesting(base::TimeDelta());

  base::HistogramTester histogram_tester;
  sql::Database holder_db(sql::Database::Tag("CriticalActions"));
  ASSERT_TRUE(holder_db.Open(db_path_));

  // Initial attempt + 5 exponential backoff retries (1 + 2 + 4 + 8 + 16 = 31s).
  {
    sql::test::ScopedErrorExpecter expecter;
    expecter.ExpectError(SQLITE_BUSY);
    backend_->AddCriticalAction(CreateEntry());
    task_environment_.FastForwardBy(base::Seconds(31));
    EXPECT_TRUE(expecter.SawExpectedErrors());
  }
  histogram_tester.ExpectUniqueSample("CriticalActions.Database.SqliteError",
                                      sql::SqliteLoggedResultCode::kBusy, 6);

  // Once retries are exhausted, no further retries run even after lock release.
  holder_db.Close();
  task_environment_.FastForwardBy(base::Seconds(60));
  CriticalActionEntry entry = CreateEntry("after_exhausted");
  backend_->AddCriticalAction(entry);
  EXPECT_FALSE(
      backend_->GetCriticalAction(entry.critical_action_id).has_value());
  histogram_tester.ExpectUniqueSample("CriticalActions.Database.SqliteError",
                                      sql::SqliteLoggedResultCode::kBusy, 6);
}

TEST_F(CriticalActionBackendTest, NonBusyInitErrorDoesNotScheduleRetries) {
  base::HistogramTester histogram_tester;
  CriticalActionBackend dir_backend(temp_dir_.GetPath());
  dir_backend.AddCriticalAction(CreateEntry("first_attempt"));

  histogram_tester.ExpectTotalCount(
      "Sql.Database.Open.FirstAttempt.Error.CriticalActions", 1);

  task_environment_.FastForwardBy(base::Seconds(60));
  dir_backend.AddCriticalAction(CreateEntry("unopenable"));

  histogram_tester.ExpectTotalCount(
      "Sql.Database.Open.FirstAttempt.Error.CriticalActions", 1);
}

TEST_F(CriticalActionBackendTest, DestroyWhileRetryPendingCancelsTimerCleanly) {
  PrecreateDatabase();
  backend_->SetBusyTimeoutForTesting(base::TimeDelta());

  base::HistogramTester histogram_tester;
  sql::Database holder_db(sql::Database::Tag("CriticalActions"));
  ASSERT_TRUE(holder_db.Open(db_path_));

  {
    sql::test::ScopedErrorExpecter expecter;
    expecter.ExpectError(SQLITE_BUSY);
    backend_->AddCriticalAction(CreateEntry());
    EXPECT_TRUE(expecter.SawExpectedErrors());
  }
  histogram_tester.ExpectUniqueSample("CriticalActions.Database.SqliteError",
                                      sql::SqliteLoggedResultCode::kBusy, 1);

  backend_.reset();
  holder_db.Close();
  task_environment_.FastForwardBy(base::Seconds(60));

  histogram_tester.ExpectUniqueSample("CriticalActions.Database.SqliteError",
                                      sql::SqliteLoggedResultCode::kBusy, 1);
}

// Regression test for b/592163912: deletions that arrive while the database is
// locked, or within the early-retry guard right after, are queued and replayed
// once the database opens, without deleting anything else.
TEST_F(CriticalActionBackendTest, DeletionsDuringBusyBackoffAreReplayedOnOpen) {
  PersistInPreviousSession({CreateEntry("deleted_by_id"),
                            CreateEntryWithVisitId("deleted_by_visit", 42),
                            CreateEntryWithVisitId("kept", 43)});
  LockDatabase();
  RunExpectingBusy([&] { backend_->DeleteCriticalAction("deleted_by_id"); });
  EXPECT_EQ(PendingDeletionCount(), 1u);

  // The lock is released, but the next deletion arrives within the 1s guard
  // after the failed attempt, so it does not retry opening either.
  UnlockDatabase();
  backend_->DeleteCriticalActionsByVisitIds({42});
  EXPECT_EQ(PendingDeletionCount(), 2u);

  // The retry timer opens the database and replays both deletions.
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(PendingDeletionCount(), 0u);
  EXPECT_FALSE(HasAction("deleted_by_id"));
  EXPECT_FALSE(HasAction("deleted_by_visit"));
  EXPECT_TRUE(HasAction("kept"));
}

// Queued deletions run before the operation that opens the database, so a
// queued deletion does not delete a record added after it was requested.
TEST_F(CriticalActionBackendTest, QueuedDeletionsRunBeforeOpeningOperation) {
  PersistInPreviousSession({CreateEntry("persisted")});
  LockDatabase();
  // Initial attempt and the first timer retry (+1s) fail; the next timer retry
  // is at +3s.
  RunExpectingBusy([&] {
    backend_->DeleteCriticalActionsInTimeRange(base::Time(), base::Time::Max());
    task_environment_.FastForwardBy(base::Seconds(1));
  });
  EXPECT_EQ(PendingDeletionCount(), 1u);

  // Past the 1s guard but before the next timer retry, release the lock. The
  // write retries opening immediately, which replays the queued deletion
  // before the write runs.
  task_environment_.FastForwardBy(base::Milliseconds(1500));
  UnlockDatabase();
  backend_->AddCriticalAction(CreateEntry("added_after"));

  EXPECT_EQ(PendingDeletionCount(), 0u);
  EXPECT_FALSE(HasAction("persisted"));
  EXPECT_TRUE(HasAction("added_after"));
}

// Consecutive visit ID deletions, e.g. from removing several chrome://history
// entries at once, are merged into one queued request, which does not count
// against `max_pending_deletions` per deletion. Other deletions keep
// their place in the queue.
TEST_F(CriticalActionBackendTest, ConsecutiveVisitIdDeletionsAreMerged) {
  constexpr int kMergedVisitCount = 10;
  std::vector<CriticalActionEntry> entries = {
      CreateEntry("by_id"), CreateEntryWithVisitId("after_by_id", 11),
      CreateEntryWithVisitId("kept", 12)};
  for (int i = 1; i <= kMergedVisitCount; ++i) {
    entries.push_back(
        CreateEntryWithVisitId("visit_" + base::NumberToString(i), i));
  }
  PersistInPreviousSession(entries);
  RecreateBackendWithPendingLimits(/*max_pending_deletions=*/3,
                                   /*max_pending_visit_ids=*/100);
  LockDatabase();

  RunExpectingBusy([&] { backend_->DeleteCriticalActionsByVisitIds({1}); });
  for (int i = 2; i <= kMergedVisitCount; ++i) {
    backend_->DeleteCriticalActionsByVisitIds({i});
  }
  EXPECT_EQ(PendingDeletionCount(), 1u);

  // A visit ID deletion after a deletion by ID is queued separately.
  backend_->DeleteCriticalAction("by_id");
  backend_->DeleteCriticalActionsByVisitIds({11});
  EXPECT_EQ(PendingDeletionCount(), 3u);

  UnlockDatabase();
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(PendingDeletionCount(), 0u);
  for (int i = 1; i <= kMergedVisitCount; ++i) {
    EXPECT_FALSE(HasAction("visit_" + base::NumberToString(i)));
  }
  EXPECT_FALSE(HasAction("by_id"));
  EXPECT_FALSE(HasAction("after_by_id"));
  EXPECT_TRUE(HasAction("kept"));
}

// Deletions over `max_pending_deletions` queued requests are dropped
// rather than widened into a broader deletion.
TEST_F(CriticalActionBackendTest, PendingDeletionRequestsAreBounded) {
  constexpr size_t kMaxDeletions = 3;
  PrecreateDatabase();
  RecreateBackendWithPendingLimits(kMaxDeletions, /*max_pending_visit_ids=*/10);
  LockDatabase();

  RunExpectingBusy([&] { backend_->DeleteCriticalAction("id_0"); });
  for (size_t i = 1; i <= kMaxDeletions; ++i) {
    backend_->DeleteCriticalAction("id_" + base::NumberToString(i));
  }
  EXPECT_EQ(PendingDeletionCount(), kMaxDeletions);

  // A visit ID deletion cannot be merged into a deletion by ID, so it is
  // dropped too.
  backend_->DeleteCriticalActionsByVisitIds({1});
  EXPECT_EQ(PendingDeletionCount(), kMaxDeletions);
}

// A visit ID deletion that would exceed `max_pending_visit_ids` queued
// visit IDs is dropped as a whole, while deletions that fit are still queued.
TEST_F(CriticalActionBackendTest, PendingVisitIdsAreBounded) {
  PersistInPreviousSession({CreateEntryWithVisitId("in_bound", 1),
                            CreateEntryWithVisitId("in_dropped_request", 9),
                            CreateEntryWithVisitId("in_bound_last", 10),
                            CreateEntry("by_id")});
  RecreateBackendWithPendingLimits(/*max_pending_deletions=*/100,
                                   /*max_pending_visit_ids=*/10);
  LockDatabase();

  // Queue 8 of the 10 allowed visit IDs.
  RunExpectingBusy([&] {
    backend_->DeleteCriticalActionsByVisitIds({1, 2, 3, 4, 5, 6, 7, 8});
  });
  // 3 more visit IDs exceed the remaining capacity of 2, so the whole request
  // is dropped.
  backend_->DeleteCriticalActionsByVisitIds({9, 10, 11});
  EXPECT_EQ(PendingDeletionCount(), 1u);

  // Deletions that fit are still queued.
  backend_->DeleteCriticalAction("by_id");
  backend_->DeleteCriticalActionsByVisitIds({10});
  EXPECT_EQ(PendingDeletionCount(), 3u);

  UnlockDatabase();
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(HasAction("in_bound"));
  EXPECT_FALSE(HasAction("in_bound_last"));
  EXPECT_FALSE(HasAction("by_id"));
  EXPECT_TRUE(HasAction("in_dropped_request"));
}

// A visit ID deletion without visit IDs has nothing to delete, so it neither
// tries to open the database nor queues a request.
TEST_F(CriticalActionBackendTest, EmptyVisitIdDeletionIsIgnored) {
  PrecreateDatabase();
  LockDatabase();
  backend_->DeleteCriticalActionsByVisitIds({});
  EXPECT_EQ(PendingDeletionCount(), 0u);

  // The next deletion is the first to try opening the database.
  RunExpectingBusy([&] { backend_->DeleteCriticalAction("action"); });
  EXPECT_EQ(PendingDeletionCount(), 1u);
}

// A `max_pending_deletions` of 0 disables queueing, which
// restores the behavior from before deletions were queued.
TEST_F(CriticalActionBackendTest, ZeroMaxPendingDeletionsDisablesQueueing) {
  PersistInPreviousSession({CreateEntry("persisted")});
  RecreateBackendWithPendingLimits(/*max_pending_deletions=*/0,
                                   /*max_pending_visit_ids=*/10);
  LockDatabase();

  RunExpectingBusy([&] { backend_->DeleteCriticalAction("persisted"); });
  backend_->DeleteCriticalActionsByVisitIds({1});
  backend_->DeleteAllCriticalActions();
  EXPECT_EQ(PendingDeletionCount(), 0u);

  UnlockDatabase();
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(HasAction("persisted"));
}

// A full wipe queued during busy backoff supersedes earlier queued deletions,
// so it is never dropped when the queue is full.
TEST_F(CriticalActionBackendTest,
       DeleteAllDuringBusyBackoffSupersedesQueuedDeletions) {
  PersistInPreviousSession({CreateEntry("first"),
                            CreateEntryWithVisitId("second", 42),
                            CreateEntry("third")});
  RecreateBackendWithPendingLimits(/*max_pending_deletions=*/2,
                                   /*max_pending_visit_ids=*/1);
  LockDatabase();

  // Fill both pending deletion slots and the visit ID budget.
  RunExpectingBusy([&] { backend_->DeleteCriticalAction("first"); });
  backend_->DeleteCriticalActionsByVisitIds({42});
  EXPECT_EQ(PendingDeletionCount(), 2u);

  // DeleteAllCriticalActions() supersedes the earlier deletions instead of
  // being dropped.
  backend_->DeleteAllCriticalActions();
  EXPECT_EQ(PendingDeletionCount(), 1u);

  UnlockDatabase();
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(PendingDeletionCount(), 0u);
  EXPECT_FALSE(HasAction("first"));
  EXPECT_FALSE(HasAction("second"));
  EXPECT_FALSE(HasAction("third"));
}

// Once busy retries are exhausted, queued deletions are dropped and later
// deletions are not queued, since the database cannot open this session.
TEST_F(CriticalActionBackendTest, ExhaustedBusyRetriesDropPendingDeletions) {
  PrecreateDatabase();
  LockDatabase();

  // Initial attempt + 5 exponential backoff retries (1 + 2 + 4 + 8 + 16 = 31s).
  RunExpectingBusy([&] {
    backend_->DeleteCriticalAction("action");
    EXPECT_EQ(PendingDeletionCount(), 1u);
    task_environment_.FastForwardBy(base::Seconds(31));
  });
  EXPECT_EQ(PendingDeletionCount(), 0u);

  UnlockDatabase();
  backend_->DeleteCriticalAction("action");
  EXPECT_EQ(PendingDeletionCount(), 0u);
}

// A non-busy error while retrying drops queued deletions, and later deletions
// are not queued, since the database cannot open this session.
TEST_F(CriticalActionBackendTest, InitErrorDropsPendingDeletions) {
  PrecreateDatabase();
  LockDatabase();
  RunExpectingBusy([&] { backend_->DeleteCriticalAction("action"); });
  EXPECT_EQ(PendingDeletionCount(), 1u);

  // Replace the database file with a directory, so that the retry at +1s fails
  // with a non-busy error (`InitStatus::kError`).
  UnlockDatabase();
  ASSERT_TRUE(sql::Database::Delete(db_path_));
  ASSERT_TRUE(base::CreateDirectory(db_path_));
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(PendingDeletionCount(), 0u);

  backend_->DeleteCriticalAction("action");
  EXPECT_EQ(PendingDeletionCount(), 0u);
}

}  // namespace critical_actions
