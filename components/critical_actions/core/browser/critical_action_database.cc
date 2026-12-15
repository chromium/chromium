// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/critical_actions/core/browser/critical_action_database.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/extend.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/cstring_view.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/time/time_override.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "sql/error_delegate_util.h"
#include "sql/sqlite_result_code.h"
#include "sql/sqlite_result_code_values.h"
#include "sql/statement.h"
#include "sql/table_management_helpers.h"
#include "sql/transaction.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"

namespace critical_actions {

namespace {

// Batch size of 500 amortizes query overhead while staying safely below
// SQLite's parameter limits (SQLITE_MAX_VARIABLE_NUMBER) and minimizing
// parser memory.
constexpr size_t kMaxBatchSize = 500;
// TODO(b/596860011): When bumping to version 5, fold pre-existing orphan
// cleanup for CriticalActionConversations and CriticalActionVisits into
// MigrateFromV4ToV5().
constexpr int kCurrentVersion = 4;
// Version 3 remains compatible because version 4 only adds the nullable
// `conversation_anchor_id` TEXT column, and v3 statements name columns
// explicitly and ignore unknown nullable columns on read and write.
constexpr int kCompatibleVersion = 3;

constexpr std::string_view kTableNames[] = {
    "CriticalActionConversations",
    "CriticalActionVisits",
    "CriticalActionEntries",
};

sql::DatabaseOptions GetDatabaseOptions() {
  sql::DatabaseOptions options;
  options.set_page_size(4096);
  options.set_cache_size(32);
  return options;
}

std::string BuildDeleteQuery(std::string_view table_name) {
  return base::StrCat(
      {"DELETE FROM ", table_name, " WHERE critical_action_id = ?"});
}

std::string BuildDeleteInTimeRangeQuery(std::string_view table_name) {
  if (table_name == "CriticalActionEntries") {
    return "DELETE FROM CriticalActionEntries WHERE timestamp >= ? AND "
           "timestamp < ?";
  }
  return base::StrCat({
      "DELETE FROM ",
      table_name,
      " WHERE critical_action_id IN ("
      "  SELECT critical_action_id FROM CriticalActionEntries WHERE timestamp "
      ">= ? AND timestamp < ?)",
  });
}

std::string BuildDeleteByVisitIdsQuery(std::string_view table_name,
                                       std::string_view placeholders) {
  if (table_name == "CriticalActionVisits") {
    return base::StrCat({"DELETE FROM CriticalActionVisits WHERE visit_id IN (",
                         placeholders, ")"});
  }
  return base::StrCat({
      "DELETE FROM ",
      table_name,
      " WHERE critical_action_id IN ("
      "  SELECT critical_action_id FROM CriticalActionVisits WHERE visit_id "
      "IN (",
      placeholders,
      "))",
  });
}

// Schema definition for version 2. Kept frozen to support sequential
// migration from version 1.
bool InitSchemaV2(sql::Database& db) {
  if (!db.Execute("CREATE TABLE IF NOT EXISTS CriticalActionEntries ("
                  "  critical_action_id TEXT PRIMARY KEY NOT NULL,"
                  "  timestamp INTEGER NOT NULL,"
                  "  actor_task_id TEXT,"
                  "  action_type INTEGER NOT NULL,"
                  "  url TEXT,"
                  "  metadata TEXT"
                  ")")) {
    return false;
  }

  if (!db.Execute("CREATE INDEX IF NOT EXISTS idx_entries_timestamp ON "
                  "CriticalActionEntries(timestamp)")) {
    return false;
  }

  if (!db.Execute("CREATE INDEX IF NOT EXISTS idx_entries_action_type ON "
                  "CriticalActionEntries(action_type)")) {
    return false;
  }

  if (!db.Execute("CREATE INDEX IF NOT EXISTS idx_entries_actor_task_id ON "
                  "CriticalActionEntries(actor_task_id)")) {
    return false;
  }

  if (!db.Execute("CREATE INDEX IF NOT EXISTS idx_entries_url ON "
                  "CriticalActionEntries(url)")) {
    return false;
  }

  if (!db.Execute("CREATE TABLE IF NOT EXISTS CriticalActionVisits ("
                  "  critical_action_id TEXT PRIMARY KEY NOT NULL,"
                  "  visit_id INTEGER NOT NULL"
                  ")")) {
    return false;
  }

  if (!db.Execute("CREATE INDEX IF NOT EXISTS idx_visits_visit_id ON "
                  "CriticalActionVisits(visit_id)")) {
    return false;
  }

  if (!db.Execute("CREATE TABLE IF NOT EXISTS CriticalActionConversations ("
                  "  critical_action_id TEXT PRIMARY KEY NOT NULL,"
                  "  conversation_id TEXT NOT NULL"
                  ")")) {
    return false;
  }

  if (!db.Execute(
          "CREATE INDEX IF NOT EXISTS idx_conversations_conversation_id ON "
          "CriticalActionConversations(conversation_id)")) {
    return false;
  }

  return true;
}

}  // namespace

CriticalActionDatabase::CriticalActionDatabase(const base::FilePath& db_path)
    : db_path_(db_path),
      db_(GetDatabaseOptions(), sql::Database::Tag("CriticalActions")) {}

CriticalActionDatabase::~CriticalActionDatabase() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

CriticalActionDatabase::InitStatus CriticalActionDatabase::Init(
    base::TimeDelta busy_timeout) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  absl::Cleanup close_on_error = [this] { Close(); };

  // `db_.Open()` only acquires a SHARED lock (`locking_mode=EXCLUSIVE` retains
  // locks until close). Upgrade to an EXCLUSIVE lock immediately (retrying on
  // transient `SQLITE_BUSY`) so concurrent connections cannot deadlock writes.
  {
    static constexpr base::TimeDelta kInitialRetryDelay = base::Milliseconds(5);
    static constexpr base::TimeDelta kMaxRetryDelay = base::Milliseconds(50);
    // Use real wall-clock ticks as PlatformThread::Sleep ignores mock time.
    const base::TimeTicks deadline =
        base::subtle::TimeTicksNowIgnoringOverride() + busy_timeout;
    base::TimeDelta retry_delay = kInitialRetryDelay;

    std::optional<int> last_busy_error;
    while (true) {
      last_busy_error.reset();
      db_.reset_error_callback();
      db_.set_error_callback(base::BindRepeating(
          [](CriticalActionDatabase* self, std::optional<int>* busy_error,
             int extended_error, sql::Statement* statement) {
            if (sql::ToSqliteLoggedResultCode(extended_error) ==
                sql::SqliteLoggedResultCode::kBusy) {
              // TODO(b/585093572): Record dedicated Init outcome and retry
              // histograms to confirm lock contention recovery in the field.
              *busy_error = extended_error;
              return;
            }
            self->DatabaseErrorCallback(extended_error, statement);
          },
          base::Unretained(this), base::Unretained(&last_busy_error)));

      if (db_.Open(db_path_) && db_.Execute("BEGIN EXCLUSIVE") &&
          db_.Execute("COMMIT")) {
        break;
      }
      Close();
      if (!last_busy_error.has_value()) {
        LOG(ERROR) << "Failed to open CriticalAction database: "
                   << db_path_.value();
        return InitStatus::kError;
      }
      const base::TimeDelta remaining =
          deadline - base::subtle::TimeTicksNowIgnoringOverride();
      if (!remaining.is_positive()) {
        DatabaseErrorCallback(*last_busy_error, /*statement=*/nullptr);
        LOG(ERROR) << "Timed out waiting for lock on CriticalAction database: "
                   << db_path_.value();
        return InitStatus::kBusyTimeout;
      }
      if (busy_retry_callback_for_testing_) {
        busy_retry_callback_for_testing_.Run();
      }
      base::PlatformThread::Sleep(std::min(retry_delay, remaining));
      retry_delay = std::min(retry_delay * 2, kMaxRetryDelay);
    }
    db_.reset_error_callback();
  }

  db_.set_error_callback(base::BindRepeating(
      &CriticalActionDatabase::DatabaseErrorCallback, base::Unretained(this)));

  sql::Transaction transaction(&db_);
  if (!transaction.Begin()) {
    return InitStatus::kError;
  }

  if (!meta_table_.Init(&db_, kCurrentVersion, kCompatibleVersion)) {
    return InitStatus::kError;
  }

  if (meta_table_.GetCompatibleVersionNumber() > kCurrentVersion) {
    LOG(ERROR) << "CriticalAction database is too new.";
    return InitStatus::kError;
  }

  if (!MigrateToCurrentVersion()) {
    return InitStatus::kError;
  }

  if (!InitSchema()) {
    return InitStatus::kError;
  }

  if (!transaction.Commit()) {
    return InitStatus::kError;
  }

  if (std::exchange(needs_vacuum_, false)) {
    DCHECK(!db_.HasActiveTransactions());
    base::UmaHistogramBoolean("CriticalActions.Database.MigrationVacuumResult",
                              db_.Vacuum());
  }

  std::move(close_on_error).Cancel();
  return InitStatus::kOk;
}

bool CriticalActionDatabase::InitSchema() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (!db_.Execute("CREATE TABLE IF NOT EXISTS CriticalActionEntries ("
                   "  critical_action_id TEXT PRIMARY KEY NOT NULL,"
                   "  timestamp INTEGER NOT NULL,"
                   "  actor_task_id TEXT,"
                   "  action_type INTEGER NOT NULL,"
                   "  metadata TEXT,"
                   "  conversation_anchor_id TEXT"
                   ")")) {
    return false;
  }

  if (!db_.Execute("CREATE INDEX IF NOT EXISTS idx_entries_timestamp ON "
                   "CriticalActionEntries(timestamp)")) {
    return false;
  }

  if (!db_.Execute("CREATE INDEX IF NOT EXISTS idx_entries_action_type ON "
                   "CriticalActionEntries(action_type)")) {
    return false;
  }

  if (!db_.Execute("CREATE INDEX IF NOT EXISTS idx_entries_actor_task_id ON "
                   "CriticalActionEntries(actor_task_id)")) {
    return false;
  }

  if (!db_.Execute("CREATE TABLE IF NOT EXISTS CriticalActionVisits ("
                   "  critical_action_id TEXT PRIMARY KEY NOT NULL,"
                   "  visit_id INTEGER NOT NULL"
                   ")")) {
    return false;
  }

  if (!db_.Execute("CREATE INDEX IF NOT EXISTS idx_visits_visit_id ON "
                   "CriticalActionVisits(visit_id)")) {
    return false;
  }

  if (!db_.Execute("CREATE TABLE IF NOT EXISTS CriticalActionConversations ("
                   "  critical_action_id TEXT PRIMARY KEY NOT NULL,"
                   "  conversation_id TEXT NOT NULL"
                   ")")) {
    return false;
  }

  if (!db_.Execute(
          "CREATE INDEX IF NOT EXISTS idx_conversations_conversation_id ON "
          "CriticalActionConversations(conversation_id)")) {
    return false;
  }

  return true;
}

bool CriticalActionDatabase::MigrateToCurrentVersion() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  for (int next_version = meta_table_.GetVersionNumber() + 1;
       next_version <= kCurrentVersion; ++next_version) {
    if (!MigrateToVersion(next_version)) {
      LOG(ERROR) << "Failed to migrate to version " << next_version;
      return false;
    }
    if (!meta_table_.SetVersionNumber(next_version)) {
      return false;
    }
  }

  return true;
}

bool CriticalActionDatabase::MigrateToVersion(int version) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  switch (version) {
    case 2:
      return MigrateFromV1ToV2();
    case 3:
      return MigrateFromV2ToV3();
    case 4:
      return MigrateFromV3ToV4();
    // TODO(b/596860011): Include pre-existing orphan cleanup for
    // CriticalActionConversations and CriticalActionVisits in
    // MigrateFromV4ToV5() when adding case 5.
    default:
      return true;
  }
}

bool CriticalActionDatabase::MigrateFromV1ToV2() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  sql::Transaction transaction(&db_);
  if (!transaction.Begin()) {
    return false;
  }

  if (!InitSchemaV2(db_)) {
    return false;
  }

  if (db_.DoesTableExist("CriticalActions")) {
    if (!db_.Execute(
            "INSERT INTO CriticalActionEntries "
            "(critical_action_id, timestamp, action_type, url, metadata, "
            "actor_task_id) "
            "SELECT critical_action_id, timestamp, action_type, url, metadata, "
            "actor_task_id FROM CriticalActions")) {
      return false;
    }

    if (!db_.Execute(
            "INSERT INTO CriticalActionVisits (critical_action_id, visit_id) "
            "SELECT critical_action_id, visit_id FROM CriticalActions "
            "WHERE visit_id IS NOT NULL AND visit_id > 0")) {
      return false;
    }

    if (!db_.Execute(
            "INSERT INTO CriticalActionConversations (critical_action_id, "
            "conversation_id) "
            "SELECT critical_action_id, conversation_id FROM CriticalActions "
            "WHERE conversation_id IS NOT NULL AND conversation_id != ''")) {
      return false;
    }

    if (!db_.Execute("DROP TABLE CriticalActions")) {
      return false;
    }
  }

  return transaction.Commit();
}

bool CriticalActionDatabase::MigrateFromV2ToV3() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  sql::Transaction transaction(&db_);
  if (!transaction.Begin()) {
    return false;
  }

  // SQLite cannot drop an indexed column, so remove the (never-queried) index
  // on `url` first.
  if (!db_.Execute("DROP INDEX IF EXISTS idx_entries_url")) {
    return false;
  }
  if (!sql::DropColumn(db_, "CriticalActionEntries", "url")) {
    return false;
  }

  // Older clients SELECT/INSERT `url`, so they can no longer read this file.
  // MetaTable::Init()'s compatible_version argument only applies to newly
  // created databases, so existing ones must be updated explicitly.
  // Intentionally hard-coded rather than `kCompatibleVersion`: this step must
  // leave the database exactly as a v3 client expects, even after later
  // schema versions change `kCompatibleVersion`. Later migrations that need a
  // higher compatible version set it themselves.
  if (!meta_table_.SetCompatibleVersionNumber(3)) {
    return false;
  }

  // Dropping a column rewrites every row, freeing pages that SQLite will not
  // return to the OS by itself. Init() vacuums once after committing, since
  // VACUUM cannot run inside a transaction.
  needs_vacuum_ = true;

  return transaction.Commit();
}

bool CriticalActionDatabase::MigrateFromV3ToV4() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  sql::Transaction transaction(&db_);
  if (!transaction.Begin()) {
    return false;
  }

  if (!db_.Execute("ALTER TABLE CriticalActionEntries "
                   "ADD COLUMN conversation_anchor_id TEXT")) {
    return false;
  }

  return transaction.Commit();
}

bool CriticalActionDatabase::AddCriticalAction(
    const CriticalActionEntry& entry) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  sql::Transaction transaction(&db_);
  if (!transaction.Begin()) {
    return false;
  }

  sql::Statement stmt_entry(db_.GetCachedStatement(
      SQL_FROM_HERE,
      "INSERT INTO CriticalActionEntries (critical_action_id, timestamp, "
      "action_type, metadata, actor_task_id, conversation_anchor_id) "
      "VALUES (?, ?, ?, ?, ?, ?)"));
  stmt_entry.BindString(0, entry.critical_action_id);
  stmt_entry.BindTime(1, entry.timestamp);
  stmt_entry.BindInt(2, static_cast<int>(entry.action_type));
  // Enforce IsValidMetadata() here so storage stays bounded and structurally
  // valid regardless of the caller. Invalid or oversized metadata is dropped
  // (stored as "") without failing the insertion, so the action itself is
  // still recorded. CriticalActionService already drops invalid metadata on
  // the UI thread, so this is the last line of defense for other callers.
  std::string_view metadata = entry.metadata;
  if (!IsValidMetadata(metadata)) {
    RecordMetadataDropped(metadata.size() > kMaxMetadataLength
                              ? MetadataDropReason::kDatabaseWriteTooLong
                              : MetadataDropReason::kDatabaseWriteInvalidJson);
    DLOG(WARNING) << "Dropping invalid or oversized metadata (length="
                  << metadata.size() << ")";
    metadata = std::string_view();
  }
  stmt_entry.BindString(3, metadata);
  stmt_entry.BindString(4, entry.actor_task_id);
  // Enforce kMaxConversationAnchorIdLength here so storage stays bounded
  // regardless of the caller. Oversized anchors are dropped (stored as NULL)
  // without failing the insertion, so the action itself is still recorded.
  // CriticalActionService already drops them on the UI thread, so this is the
  // last line of defense for other callers.
  std::string_view conversation_anchor_id = entry.conversation_anchor_id;
  if (conversation_anchor_id.size() > kMaxConversationAnchorIdLength) {
    DLOG(WARNING) << "Dropping oversized conversation_anchor_id (length="
                  << conversation_anchor_id.size() << ")";
    conversation_anchor_id = std::string_view();
  }
  // Store NULL rather than '' for a missing anchor so that new rows match rows
  // migrated from v3, which have a NULL column.
  if (conversation_anchor_id.empty()) {
    stmt_entry.BindNull(5);
  } else {
    stmt_entry.BindString(5, conversation_anchor_id);
  }
  if (!stmt_entry.Run()) {
    return false;
  }

  if (entry.visit_id > 0) {
    sql::Statement stmt_visit(db_.GetCachedStatement(
        SQL_FROM_HERE,
        "INSERT INTO CriticalActionVisits (critical_action_id, "
        "visit_id) VALUES (?, ?)"));
    stmt_visit.BindString(0, entry.critical_action_id);
    stmt_visit.BindInt64(1, entry.visit_id);
    if (!stmt_visit.Run()) {
      return false;
    }
  }

  if (!entry.conversation_id.empty()) {
    sql::Statement stmt_conv(db_.GetCachedStatement(
        SQL_FROM_HERE,
        "INSERT INTO CriticalActionConversations "
        "(critical_action_id, conversation_id) VALUES (?, ?)"));
    stmt_conv.BindString(0, entry.critical_action_id);
    stmt_conv.BindString(1, entry.conversation_id);
    if (!stmt_conv.Run()) {
      return false;
    }
  }

  return transaction.Commit();
}

bool CriticalActionDatabase::SetCriticalActionsConversationId(
    const std::vector<std::string>& critical_action_ids,
    std::string_view conversation_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (critical_action_ids.empty()) {
    // No-op succeeds since nothing needs updating.
    return true;
  }
  if (conversation_id.empty()) {
    return false;
  }

  sql::Transaction transaction(&db_);
  if (!transaction.Begin()) {
    return false;
  }

  // Unlike DeleteCriticalActionsByVisitIds which runs rarely and in bulk, this
  // is called often with only a few actor tasks per conversation, making
  // GetCachedStatement preferred over dynamic statement compilation.
  // Select from CriticalActionEntries so stale IDs for already-deleted actions
  // do not create orphaned rows in CriticalActionConversations.
  sql::Statement insert_stmt(db_.GetCachedStatement(
      SQL_FROM_HERE,
      "INSERT OR REPLACE INTO CriticalActionConversations "
      "(critical_action_id, conversation_id) "
      "SELECT critical_action_id, ? FROM CriticalActionEntries "
      "WHERE critical_action_id = ?"));

  for (const std::string& critical_action_id : critical_action_ids) {
    insert_stmt.Reset(true);
    insert_stmt.BindString(0, conversation_id);
    insert_stmt.BindString(1, critical_action_id);
    if (!insert_stmt.Run()) {
      return false;
    }
  }

  return transaction.Commit();
}

std::optional<CriticalActionEntry> CriticalActionDatabase::GetCriticalAction(
    std::string_view critical_action_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  sql::Statement statement(db_.GetCachedStatement(
      SQL_FROM_HERE,
      "SELECT e.critical_action_id, e.timestamp, v.visit_id, "
      "c.conversation_id, "
      "       e.actor_task_id, e.action_type, e.metadata, "
      "e.conversation_anchor_id "
      "FROM CriticalActionEntries e "
      "LEFT JOIN CriticalActionVisits v ON e.critical_action_id = "
      "v.critical_action_id "
      "LEFT JOIN CriticalActionConversations c ON e.critical_action_id = "
      "c.critical_action_id "
      "WHERE e.critical_action_id = ?"));

  statement.BindString(0, critical_action_id);

  if (!statement.Step()) {
    return std::nullopt;
  }

  return StatementToEntry(statement);
}

// static
std::string CriticalActionDatabase::CreatePlaceholders(size_t count) {
  if (count == 0) {
    return "";
  }
  std::string placeholders;
  placeholders.reserve(count * 2);
  for (size_t i = 0; i < count; ++i) {
    if (i > 0) {
      placeholders += ",";
    }
    placeholders += "?";
  }
  return placeholders;
}

// static
std::string CriticalActionDatabase::BuildInCondition(
    std::string_view column_name,
    size_t count) {
  if (count == 0) {
    return "";
  }
  return base::StrCat({column_name, " IN (", CreatePlaceholders(count), ")"});
}

// static
void CriticalActionDatabase::AddTimeRangeConditions(
    std::vector<std::string>& conditions,
    std::string_view column_name,
    std::optional<base::Time> begin_time,
    std::optional<base::Time> end_time) {
  if (begin_time.has_value()) {
    conditions.push_back(base::StrCat({column_name, " >= ?"}));
  }
  if (end_time.has_value()) {
    conditions.push_back(base::StrCat({column_name, " < ?"}));
  }
}

// static
std::string CriticalActionDatabase::BuildGetCriticalActionsQuery(
    const CriticalActionQueryOptions& options,
    size_t batch_visit_ids_count) {
  std::vector<std::string> conditions;
  std::string sql_query =
      "SELECT e.critical_action_id, e.timestamp, v.visit_id, "
      "c.conversation_id, "
      "       e.actor_task_id, e.action_type, e.metadata, "
      "e.conversation_anchor_id "
      "FROM CriticalActionEntries e "
      "LEFT JOIN CriticalActionVisits v ON e.critical_action_id = "
      "v.critical_action_id "
      "LEFT JOIN CriticalActionConversations c ON e.critical_action_id = "
      "c.critical_action_id";

  AddTimeRangeConditions(conditions, "e.timestamp", options.begin_time,
                         options.end_time);

  if (!options.action_types.empty()) {
    conditions.push_back(
        BuildInCondition("e.action_type", options.action_types.size()));
  }

  // TODO(b/543797083): Critical actions are currently stored locally and
  // not synced between devices. As a result, visits that occurred on
  // other devices will not have matching critical actions in the local
  // database.
  if (batch_visit_ids_count > 0) {
    conditions.push_back(BuildInCondition("v.visit_id", batch_visit_ids_count));
  }
  if (options.conversation_id.has_value()) {
    conditions.push_back("c.conversation_id = ?");
  }
  if (options.actor_task_id.has_value()) {
    conditions.push_back("e.actor_task_id = ?");
  }

  if (!conditions.empty()) {
    base::StrAppend(&sql_query,
                    {" WHERE ", base::JoinString(conditions, " AND ")});
  }

  base::StrAppend(&sql_query, {" ORDER BY e.timestamp DESC"});

  if (options.max_count.has_value()) {
    base::StrAppend(&sql_query, {" LIMIT ?"});
  }

  return sql_query;
}

// static
void CriticalActionDatabase::BindQueryOptions(
    sql::Statement& statement,
    const CriticalActionQueryOptions& options,
    base::span<const int64_t> batch_visit_ids) {
  int bind_index = 0;
  if (options.begin_time.has_value()) {
    statement.BindTime(bind_index++, *options.begin_time);
  }
  if (options.end_time.has_value()) {
    statement.BindTime(bind_index++, *options.end_time);
  }
  if (!options.action_types.empty()) {
    for (ActionType type : options.action_types) {
      statement.BindInt(bind_index++, static_cast<int>(type));
    }
  }
  for (int64_t visit_id : batch_visit_ids) {
    statement.BindInt64(bind_index++, visit_id);
  }
  if (options.conversation_id.has_value()) {
    statement.BindString(bind_index++, *options.conversation_id);
  }
  if (options.actor_task_id.has_value()) {
    statement.BindString(bind_index++, *options.actor_task_id);
  }
  if (options.max_count.has_value()) {
    statement.BindInt64(bind_index++, *options.max_count);
  }
}

// static
CriticalActionEntry CriticalActionDatabase::StatementToEntry(
    sql::Statement& statement) {
  CriticalActionEntry entry;
  entry.critical_action_id = statement.ColumnString(0);
  entry.timestamp = statement.ColumnTime(1);
  entry.visit_id = statement.ColumnInt64(2);
  entry.conversation_id = statement.ColumnString(3);
  entry.actor_task_id = statement.ColumnString(4);
  // The stored value comes from disk and may not be a valid `ActionType` value,
  // e.g. if the row was written by a newer Chrome release that knows more
  // types. Treat any out-of-range value as `kUnknown` so it never reaches code
  // that expects a known `ActionType`.
  const int raw_action_type = statement.ColumnInt(5);
  entry.action_type =
      (raw_action_type >= 0 &&
       raw_action_type <= static_cast<int>(ActionType::kMaxValue))
          ? static_cast<ActionType>(raw_action_type)
          : ActionType::kUnknown;
  // Bound metadata read from disk so legacy or corrupted oversized rows are
  // never copied into memory, forwarded over Mojo, or parsed on the UI thread.
  std::string_view metadata = statement.ColumnStringView(6);
  if (metadata.size() <= kMaxMetadataLength) {
    entry.metadata = std::string(metadata);
  } else {
    RecordMetadataDropped(MetadataDropReason::kDatabaseReadTooLong);
    DLOG(WARNING) << "Dropping oversized metadata on read (length="
                  << metadata.size() << ")";
  }
  entry.conversation_anchor_id = statement.ColumnString(7);
  return entry;
}

std::vector<CriticalActionEntry>
CriticalActionDatabase::GetCriticalActionsBatch(
    const CriticalActionQueryOptions& options,
    base::span<const int64_t> batch_visit_ids) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  std::string sql_query =
      BuildGetCriticalActionsQuery(options, batch_visit_ids.size());
  sql::Statement statement(db_.GetReadonlyStatement(sql_query));
  if (!statement.is_valid()) {
    return {};
  }
  BindQueryOptions(statement, options, batch_visit_ids);

  std::vector<CriticalActionEntry> entries;
  while (statement.Step()) {
    entries.push_back(StatementToEntry(statement));
  }

  return entries;
}

std::vector<CriticalActionEntry> CriticalActionDatabase::GetCriticalActions(
    const CriticalActionQueryOptions& options) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (options.visit_ids.size() <= kMaxBatchSize) {
    return GetCriticalActionsBatch(options, options.visit_ids);
  }

  base::span<const int64_t> visit_ids_span(options.visit_ids);
  std::vector<CriticalActionEntry> all_entries;

  for (size_t batch_start_index = 0; batch_start_index < visit_ids_span.size();
       batch_start_index += kMaxBatchSize) {
    const size_t batch_size =
        std::min(kMaxBatchSize, visit_ids_span.size() - batch_start_index);
    base::Extend(all_entries, GetCriticalActionsBatch(
                                  options, visit_ids_span.subspan(
                                               batch_start_index, batch_size)));
  }

  // Preserve the expected ORDER BY timestamp DESC across all batches.
  std::ranges::sort(all_entries, std::ranges::greater{},
                    &CriticalActionEntry::timestamp);

  if (options.max_count.has_value() &&
      all_entries.size() > *options.max_count) {
    all_entries.resize(*options.max_count);
  }

  return all_entries;
}

bool CriticalActionDatabase::DeleteCriticalAction(
    std::string_view critical_action_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  sql::Transaction transaction(&db_);
  if (!transaction.Begin()) {
    return false;
  }

  for (const auto& table_name : kTableNames) {
    sql::Statement stmt(db_.GetUniqueStatement(BuildDeleteQuery(table_name)));
    stmt.BindString(0, critical_action_id);
    if (!stmt.Run()) {
      return false;
    }
  }

  return transaction.Commit();
}

bool CriticalActionDatabase::DeleteCriticalActionsInTimeRange(
    base::Time start_time,
    base::Time end_time) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  sql::Transaction transaction(&db_);
  if (!transaction.Begin()) {
    return false;
  }

  for (const auto& table_name : kTableNames) {
    sql::Statement stmt(
        db_.GetUniqueStatement(BuildDeleteInTimeRangeQuery(table_name)));
    stmt.BindTime(0, start_time);
    stmt.BindTime(1, end_time);
    if (!stmt.Run()) {
      return false;
    }
  }

  return transaction.Commit();
}

bool CriticalActionDatabase::DeleteCriticalActionsByVisitIds(
    const std::vector<int64_t>& visit_ids) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (visit_ids.empty()) {
    return true;
  }

  sql::Transaction transaction(&db_);
  if (!transaction.Begin()) {
    return false;
  }

  // Table deletion order matters: CriticalActionVisits must be deleted last
  // because the preceding DELETE statements subquery it.
  static constexpr std::string_view kDeleteByVisitIdsTableNames[] = {
      "CriticalActionConversations",
      "CriticalActionEntries",
      "CriticalActionVisits",
  };

  for (size_t batch_start_index = 0; batch_start_index < visit_ids.size();
       batch_start_index += kMaxBatchSize) {
    const size_t batch_size =
        std::min(kMaxBatchSize, visit_ids.size() - batch_start_index);

    const std::string placeholders = CreatePlaceholders(batch_size);

    for (const auto& table_name : kDeleteByVisitIdsTableNames) {
      sql::Statement stmt(db_.GetUniqueStatement(
          BuildDeleteByVisitIdsQuery(table_name, placeholders)));
      for (size_t offset = 0; offset < batch_size; ++offset) {
        stmt.BindInt64(offset, visit_ids[batch_start_index + offset]);
      }
      if (!stmt.Run()) {
        return false;
      }
    }
  }

  return transaction.Commit();
}

bool CriticalActionDatabase::DeleteAllCriticalActions() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  sql::Transaction transaction(&db_);
  if (!transaction.Begin()) {
    return false;
  }

  for (std::string_view table_name : kTableNames) {
    sql::Statement stmt(
        db_.GetUniqueStatement(base::StrCat({"DELETE FROM ", table_name})));
    if (!stmt.Run()) {
      return false;
    }
  }

  return transaction.Commit();
}

void CriticalActionDatabase::Close() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  db_.reset_error_callback();
  db_.Close();
}

void CriticalActionDatabase::DatabaseErrorCallback(int extended_error,
                                                   sql::Statement* statement) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  sql::UmaHistogramSqliteResult("CriticalActions.Database.SqliteError",
                                extended_error);
  if (sql::IsErrorCatastrophic(extended_error)) {
    if (db_.is_open()) {
      db_.RazeAndPoison();
    }
  } else if (!sql::Database::IsExpectedSqliteError(extended_error)) {
    LOG(ERROR) << "CriticalAction Database error: " << extended_error;
  }
}

}  // namespace critical_actions
