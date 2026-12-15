// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CRITICAL_ACTIONS_CORE_BROWSER_CRITICAL_ACTION_DATABASE_H_
#define COMPONENTS_CRITICAL_ACTIONS_CORE_BROWSER_CRITICAL_ACTION_DATABASE_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "sql/database.h"
#include "sql/meta_table.h"

namespace critical_actions {

// Encapsulates the SQL connection for the critical action history database.
// This class is not thread-safe and must be called exclusively on the sequenced
// backend thread.
class CriticalActionDatabase {
 public:
  enum class InitStatus {
    kOk,
    kBusyTimeout,
    kError,
  };

  static constexpr base::TimeDelta kDefaultBusyTimeout = base::Seconds(1);

  explicit CriticalActionDatabase(const base::FilePath& db_path);
  CriticalActionDatabase(const CriticalActionDatabase&) = delete;
  CriticalActionDatabase& operator=(const CriticalActionDatabase&) = delete;
  ~CriticalActionDatabase();

  // Opens/initializes the database. Main entry point on the backend thread.
  // Performs the table and index initialization inside a transaction.
  InitStatus Init(base::TimeDelta busy_timeout = kDefaultBusyTimeout);

  // Adds a new critical action record to the database.
  // Invalid or oversized `entry.metadata` (failing `IsValidMetadata()`) and
  // oversized `entry.conversation_anchor_id` (exceeding
  // `kMaxConversationAnchorIdLength`) are dropped without failing the
  // insertion.
  // Returns true if successfully added, or false if an entry with the same ID
  // already exists or a database error occurs.
  bool AddCriticalAction(const CriticalActionEntry& entry);

  // Associates `conversation_id` with all existing critical actions matching
  // `critical_action_ids`. IDs without a row in `CriticalActionEntries` (e.g.
  // already deleted) are skipped.
  // Returns true if successfully updated, or false on invalid input or database
  // error.
  bool SetCriticalActionsConversationId(
      const std::vector<std::string>& critical_action_ids,
      std::string_view conversation_id);

  // Retrieves a critical action record by its ID.
  // Returns the record if found, or std::nullopt if the action ID is not found.
  std::optional<CriticalActionEntry> GetCriticalAction(
      std::string_view critical_action_id);

  // Retrieves critical action records matching the given `options`.
  // Returns a list of matching critical action entries, sorted by timestamp
  // descending. `options.visit_ids` must not contain duplicates, as IDs split
  // across batched queries would return duplicate entries.
  std::vector<CriticalActionEntry> GetCriticalActions(
      const CriticalActionQueryOptions& options);

  // Deletes the critical action record matching `critical_action_id`.
  // Returns true if the query executed successfully (even if no matching record
  // was deleted), or false on database error.
  bool DeleteCriticalAction(std::string_view critical_action_id);

  // Deletes all critical action records within the given time range,
  // inclusive of `start_time` and exclusive of `end_time`.
  // Returns true if the query executed successfully (even if no matching record
  // was deleted), or false on database error.
  bool DeleteCriticalActionsInTimeRange(base::Time start_time,
                                        base::Time end_time);

  // Deletes all critical action records associated with the given visit IDs.
  // Returns true if the transaction executed successfully (even if no matching
  // record was deleted), or false on database error.
  bool DeleteCriticalActionsByVisitIds(const std::vector<int64_t>& visit_ids);

  // Deletes all critical action records across all tables, including any
  // orphaned rows in auxiliary tables.
  // Returns true if the transaction executed successfully, or false on database
  // error.
  bool DeleteAllCriticalActions();

  // Cleanly closes the database.
  void Close();

  // Exposes underlying database for testing or verification.
  sql::Database& GetDBForTesting() { return db_; }

  // Registers a callback invoked before each SQLITE_BUSY retry sleep in Init().
  void SetBusyRetryCallbackForTesting(base::RepeatingClosure callback) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    busy_retry_callback_for_testing_ = std::move(callback);
  }

  // Generates a comma-separated list of placeholder question marks for SQL
  // parameterized queries, e.g. "?, ?, ?". Returns an empty string if `count`
  // is 0.
  static std::string CreatePlaceholders(size_t count);

  // Builds an IN clause condition: "column_name IN (?, ?, ...)".
  // Returns an empty string if `count` is 0.
  static std::string BuildInCondition(std::string_view column_name,
                                      size_t count);

  // Appends timestamp range filter conditions (">= ?" and/or "< ?") to
  // `conditions`.
  static void AddTimeRangeConditions(
      std::vector<std::string>& conditions,
      std::string_view column_name,
      std::optional<base::Time> begin_time,
      std::optional<base::Time> end_time);

  // Builds the SQL query string for `GetCriticalActions` given `options` and
  // `batch_visit_ids_count` placeholders for the visit_id IN (...) clause.
  static std::string BuildGetCriticalActionsQuery(
      const CriticalActionQueryOptions& options,
      size_t batch_visit_ids_count);

 private:
  // Executes a single SELECT query using the filters in `options` and the
  // given batch_visit_ids (where batch_visit_ids.size() <= kMaxBatchSize).
  std::vector<CriticalActionEntry> GetCriticalActionsBatch(
      const CriticalActionQueryOptions& options,
      base::span<const int64_t> batch_visit_ids);

  // Binds the filter values from `options` into `statement`, using
  // batch_visit_ids so that batched queries only bind the current batch's slice
  // of visit IDs.
  static void BindQueryOptions(sql::Statement& statement,
                               const CriticalActionQueryOptions& options,
                               base::span<const int64_t> batch_visit_ids);

  // Constructs a CriticalActionEntry from the current row of `statement`.
  static CriticalActionEntry StatementToEntry(sql::Statement& statement);

  // Creates tables and indices if they do not yet exist.
  // Must be called within an active transaction.
  bool InitSchema();

  // Makes sure the database version is up to date, migrating sequentially if
  // necessary. Returns true on success.
  bool MigrateToCurrentVersion();

  // Dispatches migration to the specified target `version`.
  bool MigrateToVersion(int version);

  // Migrates schema from version 1 (monolithic CriticalActions table) to
  // version 2 (normalized 3-table schema).
  bool MigrateFromV1ToV2();

  // Migrates schema from version 2 to version 3 (drops `url` column and index).
  bool MigrateFromV2ToV3();

  // Migrates schema from version 3 to version 4 (adds `conversation_anchor_id`
  // column to CriticalActionEntries).
  bool MigrateFromV3ToV4();

  // SQLite error callback.
  void DatabaseErrorCallback(int extended_error, sql::Statement* statement);

  const base::FilePath db_path_;
  sql::Database db_ GUARDED_BY_CONTEXT(sequence_checker_);
  sql::MetaTable meta_table_ GUARDED_BY_CONTEXT(sequence_checker_);
  bool needs_vacuum_ GUARDED_BY_CONTEXT(sequence_checker_) = false;
  base::RepeatingClosure busy_retry_callback_for_testing_
      GUARDED_BY_CONTEXT(sequence_checker_);

  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace critical_actions

#endif  // COMPONENTS_CRITICAL_ACTIONS_CORE_BROWSER_CRITICAL_ACTION_DATABASE_H_
