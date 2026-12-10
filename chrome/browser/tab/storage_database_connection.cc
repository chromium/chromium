// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab/storage_database_connection.h"

#include <cstdint>
#include <optional>
#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "sql/recovery.h"
#include "sql/sqlite_result_code_values.h"

namespace tabs {

StorageDatabaseConnection::StorageDatabaseConnection(
    base::FilePath db_path,
    sql::DatabaseOptions options,
    sql::Database::Tag tag,
    OnRecoveryCallback on_recovery)
    : db_path_(std::move(db_path)),
      on_recovery_(std::move(on_recovery)),
      db_(std::move(options), tag) {
  CHECK(!db_path_.empty());
}

StorageDatabaseConnection::~StorageDatabaseConnection() {
  db_.reset_error_callback();
}

bool StorageDatabaseConnection::Initialize(InitSchemaCallback init_schema) {
  CHECK(init_schema);
  init_schema_ = std::move(init_schema);
  return Open() != nullptr;
}

sql::Database* StorageDatabaseConnection::Open() {
  if (!OpenInternal()) {
    return nullptr;
  }
  if (pending_notification_.has_value()) {
    NotifyIfRecovered();
  }
  return db();
}

sql::Database* StorageDatabaseConnection::db() {
  return db_.is_open() ? &db_ : nullptr;
}

bool StorageDatabaseConnection::RunWithRetry(
    base::FunctionRef<bool(sql::Database*)> op,
    bool notify_on_recovery) {
  base::AutoReset<bool> suppress(&suppress_notifications_, !notify_on_recovery);
  if (!OpenInternal()) {
    return false;
  }

  bool succeeded = op(&db_) && db_.is_open();
  if (!db_.is_open()) {
    const bool was_salvaged = (recovery_state_ == RecoveryState::kSalvaged);
    const uint64_t raze_count_before_reopen = raze_count_;
    if (OpenInternal() && was_salvaged &&
        raze_count_ == raze_count_before_reopen) {
      succeeded = op(&db_) && db_.is_open();
      if (!db_.is_open()) {
        OpenInternal();
      }
    }
  }

  if (notify_on_recovery && db_.is_open() &&
      pending_notification_.has_value()) {
    NotifyIfRecovered();
  }
  return succeeded;
}

void StorageDatabaseConnection::CloseDatabase() {
  db_.reset_error_callback();
  db_.Close();
}

void StorageDatabaseConnection::RecordPendingNotification(bool razed) {
  if (suppress_notifications_ && !pending_notification_.has_value()) {
    return;
  }
  pending_notification_ = pending_notification_.value_or(false) || razed;
}

void StorageDatabaseConnection::NotifyIfRecovered() {
  CHECK(db_.is_open());
  CHECK(pending_notification_.has_value());
  const bool razed = *pending_notification_;
  pending_notification_.reset();
  if (on_recovery_) {
    on_recovery_.Run(razed);
  }
}

void StorageDatabaseConnection::OnDatabaseError(int extended_error,
                                                sql::Statement* statement) {
  if (sql::Recovery::ShouldAttemptRecovery(&db_, extended_error)) {
    db_.reset_error_callback();
    const sql::SqliteResultCode result = sql::Recovery::RecoverDatabase(
        &db_, sql::Recovery::Strategy::kRecoverWithMetaVersionOrRaze);
    if (result == sql::SqliteResultCode::kOk) {
      recovery_state_ = RecoveryState::kSalvaged;
      RecordPendingNotification(/*razed=*/false);
    } else {
      recovery_state_ = RecoveryState::kNeedsDelete;
      ++raze_count_;
      RecordPendingNotification(/*razed=*/true);
    }
    return;
  }

  if (!sql::Database::IsExpectedSqliteError(extended_error)) {
    DLOG(ERROR) << "SQLite error " << extended_error << ": "
                << db_.GetErrorMessage();
  }
}

bool StorageDatabaseConnection::TryOpenOnce() {
  CloseDatabase();
  recovery_state_ = RecoveryState::kHealthy;
  if (!base::CreateDirectory(db_path_.DirName())) {
    LOG(ERROR) << "Failed to create directory for database: "
               << db_path_.DirName();
    return false;
  }
  db_.set_error_callback(base::BindRepeating(
      &StorageDatabaseConnection::OnDatabaseError, base::Unretained(this)));
  if (!db_.Open(db_path_)) {
    CloseDatabase();
    return false;
  }
  recovery_state_ = RecoveryState::kHealthy;
  // Re-register in case Database::Open() recovered and retried internally.
  if (!db_.has_error_callback()) {
    db_.set_error_callback(base::BindRepeating(
        &StorageDatabaseConnection::OnDatabaseError, base::Unretained(this)));
  }
  if (!init_schema_.Run(&db_) || !db_.is_open()) {
    CloseDatabase();
    return false;
  }
  return true;
}

bool StorageDatabaseConnection::DeleteAndReopen() {
  CloseDatabase();
  if (!sql::Database::Delete(db_path_)) {
    LOG(ERROR) << "Failed to delete database: " << db_path_;
    return false;
  }
  recovery_state_ = RecoveryState::kHealthy;
  ++raze_count_;
  RecordPendingNotification(/*razed=*/true);
  return TryOpenOnce();
}

bool StorageDatabaseConnection::OpenInternal() {
  if (!init_schema_) {
    return false;
  }
  if (db_.is_open()) {
    return true;
  }
  if (recovery_state_ == RecoveryState::kNeedsDelete) {
    return DeleteAndReopen();
  }
  if (TryOpenOnce()) {
    return true;
  }
  if (recovery_state_ == RecoveryState::kSalvaged) {
    if (TryOpenOnce()) {
      return true;
    }
    if (recovery_state_ == RecoveryState::kSalvaged) {
      recovery_state_ = RecoveryState::kNeedsDelete;
    }
  }
  if (recovery_state_ == RecoveryState::kNeedsDelete) {
    return DeleteAndReopen();
  }
  return false;
}

}  // namespace tabs
