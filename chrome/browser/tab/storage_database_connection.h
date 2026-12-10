// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TAB_STORAGE_DATABASE_CONNECTION_H_
#define CHROME_BROWSER_TAB_STORAGE_DATABASE_CONNECTION_H_

#include <cstdint>
#include <optional>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "sql/database.h"

namespace sql {
class Statement;
}  // namespace sql

namespace tabs {

// Owns a sql::Database and manages opening, schema initialization, SQLite
// corruption recovery, catastrophic-only delete fallback, and bounded retries
// for salvaged operations.
class StorageDatabaseConnection {
 public:
  // `init_schema` must create a sql::MetaTable with a positive version number,
  // as required by sql::Recovery::Strategy::kRecoverWithMetaVersionOrRaze.
  using InitSchemaCallback = base::RepeatingCallback<bool(sql::Database*)>;
  using OnRecoveryCallback = base::RepeatingCallback<void(bool razed)>;

  StorageDatabaseConnection(
      base::FilePath db_path,
      sql::DatabaseOptions options,
      sql::Database::Tag tag,
      OnRecoveryCallback on_recovery = base::NullCallback());
  ~StorageDatabaseConnection();
  StorageDatabaseConnection(const StorageDatabaseConnection&) = delete;
  StorageDatabaseConnection& operator=(const StorageDatabaseConnection&) =
      delete;

  // Stores `init_schema` and opens the database, recovering or
  // deleting/reopening on catastrophic corruption. Pre-open errors (when the
  // database could not be opened, such as SQLITE_CANTOPEN or SQLITE_PERM) fail
  // open without deleting `db_path_`.
  bool Initialize(InitSchemaCallback init_schema);

  // Opens the database and initializes its schema if not already open and
  // healthy, recovering or deleting/reopening on catastrophic corruption.
  // Pre-open errors (such as SQLITE_CANTOPEN or SQLITE_PERM) fail open without
  // deleting `db_path_`. If recovery occurred, emits at most one notification
  // reflecting the final outcome. Returns the open database, or nullptr on
  // failure or if Initialize() has not yet been called.
  sql::Database* Open();

  // Returns the underlying database if it is currently open and healthy, or
  // nullptr otherwise. Does not reopen.
  sql::Database* db();

  // Ensures the database is open, runs `op`, reopens if recovery poisoned the
  // connection, retries `op` once if recovery salvaged rows without razing, and
  // emits at most one final recovery notification when `notify_on_recovery` is
  // true. Passing `notify_on_recovery = false` suppresses recording new
  // recovery notifications triggered during the call while preserving and
  // upgrading any already-pending notification.
  bool RunWithRetry(base::FunctionRef<bool(sql::Database*)> op,
                    bool notify_on_recovery = true);

 private:
  enum class RecoveryState {
    kHealthy,
    kSalvaged,
    kNeedsDelete,
  };

  void CloseDatabase();
  void RecordPendingNotification(bool razed);
  void NotifyIfRecovered();
  void OnDatabaseError(int extended_error, sql::Statement* statement);
  bool TryOpenOnce();
  bool DeleteAndReopen();
  bool OpenInternal();

  const base::FilePath db_path_;
  const OnRecoveryCallback on_recovery_;
  InitSchemaCallback init_schema_;
  sql::Database db_;
  RecoveryState recovery_state_ = RecoveryState::kHealthy;
  uint64_t raze_count_ = 0;
  std::optional<bool> pending_notification_;
  bool suppress_notifications_ = false;
};

}  // namespace tabs

#endif  // CHROME_BROWSER_TAB_STORAGE_DATABASE_CONNECTION_H_
