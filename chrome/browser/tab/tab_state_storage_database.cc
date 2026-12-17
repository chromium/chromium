// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab/tab_state_storage_database.h"

#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/types/pass_key.h"
#include "chrome/browser/tab/payload_util.h"
#include "chrome/browser/tab/protocol/children.pb.h"
#include "chrome/browser/tab/protocol/token.pb.h"
#include "chrome/browser/tab/storage_database_connection.h"
#include "chrome/browser/tab/storage_id.h"
#include "chrome/browser/tab/storage_loaded_data.h"
#include "sql/database.h"
#include "sql/meta_table.h"
#include "sql/statement.h"
#include "sql/transaction.h"
#include "third_party/abseil-cpp//absl/container/flat_hash_map.h"

namespace tabs {
namespace {

using OpenTransaction = TabStateStorageDatabase::OpenTransaction;

// Update log:
// ??-08-2025, Version 1: Initial version of the database schema.
// 11-11-2025, Version 2: Add window_tag and is_off_the_record columns.
// 19-11-2025, Version 3: Change storage id type from int to blob and use token.
// 27-03-2025, Version 4: Add divergent nodes table.
const int kCurrentVersionNumber = 4;

// The last version of the database schema that is compatible with the current
// version. Any changes made to the database schema that would break
// compatibility with the current version should increment this number to
// trigger a raze and rebuild of the database schema. NOTE: once this database
// become the primary database for restore this number should NEVER be
// incremented and we should use a graceful upgrade path. We can however,
// consider inlining the upgrade path and incrementing this number if a
// significant enough time (O(years)) have passed that there is no longer a
// reasonable expectation that out-of-date users would be able to restore their
// session.
const int kCompatibleVersionNumber = 3;

static_assert(
    kCurrentVersionNumber >= kCompatibleVersionNumber,
    "Current version must be greater than or equal to compatible version.");

constexpr char kTabsTableName[] = "nodes";
constexpr char kDivergentNodesTableName[] = "divergent_nodes";
constexpr char kClientVersionKey[] = "client_version";

static constexpr char kCreateTabSchemaSql[] =
    "CREATE TABLE IF NOT EXISTS nodes("
    "id BLOB PRIMARY KEY NOT NULL,"
    "window_tag TEXT NOT NULL,"
    "is_off_the_record INTEGER NOT NULL,"
    "type INTEGER NOT NULL,"
    "children BLOB,"
    "payload BLOB)";

static constexpr char kCreateDivergentNodesSchemaSql[] =
    "CREATE TABLE IF NOT EXISTS divergent_nodes("
    "id BLOB PRIMARY KEY NOT NULL,"
    "window_tag TEXT NOT NULL,"
    "is_off_the_record INTEGER NOT NULL,"
    "children BLOB)";

static constexpr char kCreateIndexSql[] =
    "CREATE INDEX IF NOT EXISTS nodes_window_index "
    "ON nodes(window_tag, is_off_the_record)";

static constexpr char kCreateDivergentNodesIndexSql[] =
    "CREATE INDEX IF NOT EXISTS divergent_nodes_window_index "
    "ON divergent_nodes(window_tag, is_off_the_record)";

bool ExecuteSql(sql::Database* db, base::cstring_view sql_command) {
  DCHECK(db->IsSQLValid(sql_command)) << sql_command << " is not valid SQL.";
  return db->Execute(sql_command);
}

bool CreateSchema(sql::Database* db) {
  CHECK(db->HasActiveTransactions(), base::NotFatalUntil::M163);

  if (!ExecuteSql(db, kCreateTabSchemaSql)) {
    DLOG(ERROR) << "Failed to create tab schema.";
    return false;
  }

  if (!ExecuteSql(db, kCreateDivergentNodesSchemaSql)) {
    DLOG(ERROR) << "Failed to create divergent nodes schema.";
    return false;
  }

  if (!ExecuteSql(db, kCreateIndexSql)) {
    DLOG(ERROR) << "Failed to create index.";
    return false;
  }

  if (!ExecuteSql(db, kCreateDivergentNodesIndexSql)) {
    DLOG(ERROR) << "Failed to create divergent nodes index.";
    return false;
  }
  return true;
}

// TODO(crbug.com/459435876): Add histograms and enums to track database
// initialization failures.
bool InitSchema(std::optional<int> expected_client_version, sql::Database* db) {
  bool has_metatable = sql::MetaTable::DoesTableExist(db);
  bool has_either_tables = db->DoesTableExist(kTabsTableName) ||
                           db->DoesTableExist(kDivergentNodesTableName);
  if (!has_metatable && has_either_tables) {
    db->Raze();
  }

  if (sql::MetaTable::RazeIfIncompatible(db, kCompatibleVersionNumber,
                                         kCurrentVersionNumber) ==
      sql::RazeIfIncompatibleResult::kFailed) {
    LOG(ERROR) << "TabStateStorageDatabase failed to raze when an incompatible "
                  "version was detected.";
    return false;
  }

  if (expected_client_version.has_value() &&
      sql::MetaTable::DoesTableExist(db)) {
    bool should_raze = false;
    {
      sql::Statement select(
          db->GetUniqueStatement("SELECT value FROM meta WHERE key = ?"));
      if (!select.is_valid()) {
        return false;
      }
      select.BindString(0, kClientVersionKey);
      const bool has_row = select.Step();
      if (!select.Succeeded()) {
        return false;
      }
      if (!has_row || select.ColumnInt(0) != *expected_client_version) {
        should_raze = true;
      }
    }
    if (should_raze && !db->Raze()) {
      LOG(ERROR) << "TabStateStorageDatabase failed to raze when a mismatched "
                    "client version was detected.";
      return false;
    }
  }

  sql::Transaction transaction(db);
  if (!transaction.Begin()) {
    DLOG(ERROR) << "Transaction could not be started.";
    return false;
  }

  sql::MetaTable meta_table;
  if (!meta_table.Init(db, kCurrentVersionNumber, kCompatibleVersionNumber)) {
    LOG(ERROR) << "TabStateStorageDatabase failed to initialize meta table.";
    return false;
  }

  // Do not cache if the schema exists, it may have been razed earlier and needs
  // to be recreated.
  if (!db->DoesTableExist(kTabsTableName)) {
    if (!db->is_open()) {
      return false;
    }
    if (!CreateSchema(db)) {
      LOG(ERROR) << "TabStateStorageDatabase failed to create schema.";
      return false;
    }
  }

  // Any graceful upgrade logic when changing versions should go here in version
  // upgrade order.

  // Version 3 -> Version 4: Add divergent nodes table.
  if (meta_table.GetVersionNumber() == 3) {
    if (!ExecuteSql(db, kCreateDivergentNodesSchemaSql) ||
        !ExecuteSql(db, kCreateDivergentNodesIndexSql)) {
      LOG(ERROR)
          << "TabStateStorageDatabase failed to upgrade from version 3 to "
             "version 4.";
      return false;
    }
  }

  if (!meta_table.SetVersionNumber(kCurrentVersionNumber) ||
      !meta_table.SetCompatibleVersionNumber(kCompatibleVersionNumber)) {
    return false;
  }
  if (expected_client_version.has_value() &&
      !meta_table.SetValue(kClientVersionKey, *expected_client_version)) {
    return false;
  }
  return transaction.Commit();
}

}  // namespace

OpenTransaction::OpenTransaction(sql::Database* db,
                                 base::PassKey<TabStateStorageDatabase>)
    : transaction_(db) {
  CHECK(db && db->is_open(), base::NotFatalUntil::M163);
}

OpenTransaction::~OpenTransaction() = default;

bool OpenTransaction::HasFailed() {
  return mark_failed_;
}

void OpenTransaction::MarkFailed() {
  mark_failed_ = true;
}

bool OpenTransaction::Begin(base::PassKey<TabStateStorageDatabase>) {
  return transaction_.Begin();
}

bool OpenTransaction::Finish(base::PassKey<TabStateStorageDatabase>) {
  if (mark_failed_) {
    transaction_.Rollback();
    DLOG(ERROR) << "Transaction rolled back.";
    return false;
  }
  const bool success = transaction_.Commit();
  if (!success) {
    DLOG(ERROR) << "Failed to commit transaction.";
    // TODO(crbug.com/454005648): If possible, record the reason for commit
    // failure here.
  }
  return success;
}

void OpenTransaction::AddCallback(base::OnceClosure callback) {
  callbacks_.push_back(std::move(callback));
}

std::vector<base::OnceClosure> OpenTransaction::TakeCallbacks() {
  return std::move(callbacks_);
}

// static
bool TabStateStorageDatabase::OpenTransaction::IsValid(
    OpenTransaction* transaction) {
  return transaction && !transaction->HasFailed();
}

TabStateStorageDatabase::TabStateStorageDatabase(
    std::unique_ptr<StorageDatabaseConnection> connection,
    bool support_off_the_record_data,
    std::optional<int> expected_client_version)
    : support_off_the_record_data_(support_off_the_record_data),
      expected_client_version_(expected_client_version),
      db_(std::move(connection)) {
  CHECK(db_);
}

TabStateStorageDatabase::~TabStateStorageDatabase() = default;

bool TabStateStorageDatabase::Initialize() {
  return db_->Initialize(
      base::BindRepeating(&InitSchema, expected_client_version_));
}

bool TabStateStorageDatabase::SaveNode(OpenTransaction* transaction,
                                       StorageId id,
                                       std::string_view window_tag,
                                       bool is_off_the_record,
                                       TabStorageType type,
                                       std::vector<uint8_t> payload,
                                       std::vector<uint8_t> children) {
  if (!support_off_the_record_data_ && is_off_the_record) {
    DLOG(ERROR) << "OTR saves are not supported by this database.";
    // Pretend we succeeded to avoid rollback.
    return true;
  }
  CHECK(OpenTransaction::IsValid(transaction), base::NotFatalUntil::M163);
  sql::Database* db = db_->db();
  if (!db) {
    return false;
  }

  if (is_off_the_record) {
    auto maybe_payload = Seal(id, window_tag, payload);
    if (!maybe_payload) {
      return false;
    }
    payload = std::move(*maybe_payload);
  }

  static constexpr char kInsertNodeSql[] =
      "INSERT OR REPLACE INTO nodes"
      "(id, window_tag, is_off_the_record, type, payload, children)"
      "VALUES (?,?,?,?,?,?)";

  sql::Statement write_statement(
      db->GetCachedStatement(SQL_FROM_HERE, kInsertNodeSql));
  if (!write_statement.is_valid()) {
    return false;
  }

  write_statement.BindBlob(0, StorageIdToBlob(id));
  write_statement.BindString(1, window_tag);
  write_statement.BindInt(2, static_cast<int>(is_off_the_record));
  write_statement.BindInt(3, static_cast<int>(type));
  write_statement.BindBlob(4, std::move(payload));
  write_statement.BindBlob(5, std::move(children));

  return write_statement.Run();
}

bool TabStateStorageDatabase::SaveNodePayload(OpenTransaction* transaction,
                                              StorageId id,
                                              std::string_view window_tag,
                                              bool is_off_the_record,
                                              std::vector<uint8_t> payload) {
  CHECK(OpenTransaction::IsValid(transaction), base::NotFatalUntil::M163);
  sql::Database* db = db_->db();
  if (!db) {
    return false;
  }

  if (is_off_the_record) {
    auto maybe_payload = Seal(id, window_tag, payload);
    if (!maybe_payload) {
      return false;
    }
    payload = std::move(*maybe_payload);
  }

  static constexpr char kUpdatePayloadSql[] =
      "UPDATE nodes "
      "SET payload = ? "
      "WHERE id = ?";

  sql::Statement write_statement(
      db->GetCachedStatement(SQL_FROM_HERE, kUpdatePayloadSql));
  if (!write_statement.is_valid()) {
    return false;
  }

  write_statement.BindBlob(0, std::move(payload));
  write_statement.BindBlob(1, StorageIdToBlob(id));

  return write_statement.Run();
}

bool TabStateStorageDatabase::SaveNodeChildren(OpenTransaction* transaction,
                                               StorageId id,
                                               std::vector<uint8_t> children) {
  CHECK(OpenTransaction::IsValid(transaction), base::NotFatalUntil::M163);
  sql::Database* db = db_->db();
  if (!db) {
    return false;
  }

  static constexpr char kUpdateChildrenSql[] =
      "UPDATE nodes "
      "SET children = ? "
      "WHERE id = ?";

  sql::Statement write_statement(
      db->GetCachedStatement(SQL_FROM_HERE, kUpdateChildrenSql));
  if (!write_statement.is_valid()) {
    return false;
  }

  write_statement.BindBlob(0, std::move(children));
  write_statement.BindBlob(1, StorageIdToBlob(id));

  return write_statement.Run();
}

bool TabStateStorageDatabase::SaveDivergentNode(OpenTransaction* transaction,
                                                StorageId id,
                                                std::string_view window_tag,
                                                bool is_off_the_record,
                                                std::vector<uint8_t> children) {
  CHECK(OpenTransaction::IsValid(transaction), base::NotFatalUntil::M163);
  sql::Database* db = db_->db();
  if (!db) {
    return false;
  }

  static constexpr char kInsertDivergentNodeSql[] =
      "INSERT OR REPLACE INTO divergent_nodes"
      "(id, window_tag, is_off_the_record, children)"
      "VALUES (?,?,?,?)";

  sql::Statement write_statement(
      db->GetCachedStatement(SQL_FROM_HERE, kInsertDivergentNodeSql));
  if (!write_statement.is_valid()) {
    return false;
  }

  write_statement.BindBlob(0, StorageIdToBlob(id));
  write_statement.BindString(1, window_tag);
  write_statement.BindInt(2, static_cast<int>(is_off_the_record));
  write_statement.BindBlob(3, std::move(children));

  return write_statement.Run();
}

bool TabStateStorageDatabase::RemoveNode(OpenTransaction* transaction,
                                         StorageId id) {
  CHECK(OpenTransaction::IsValid(transaction), base::NotFatalUntil::M163);
  sql::Database* db = db_->db();
  if (!db) {
    return false;
  }

  static constexpr char kDeleteNodeSql[] =
      "DELETE FROM nodes "
      "WHERE id = ?";

  sql::Statement write_statement(
      db->GetCachedStatement(SQL_FROM_HERE, kDeleteNodeSql));
  if (!write_statement.is_valid()) {
    return false;
  }

  write_statement.BindBlob(0, StorageIdToBlob(id));
  return write_statement.Run();
}

OpenTransaction* TabStateStorageDatabase::CreateTransaction() {
  if (open_transaction_) {
    if (!db_->db()) {
      open_transaction_->MarkFailed();
      return nullptr;
    }
    open_transaction_count_++;
    return &*open_transaction_;
  }
  CHECK_EQ(0, open_transaction_count_, base::NotFatalUntil::M163);
  sql::Database* db = db_->Open();
  if (!db) {
    return nullptr;
  }
  open_transaction_.emplace(db, base::PassKey<TabStateStorageDatabase>());
  if (!open_transaction_->Begin(base::PassKey<TabStateStorageDatabase>())) {
    DLOG(ERROR) << "Failed to begin transaction.";
    open_transaction_.reset();
    if (!db_->db()) {
      db_->Open();
    }
    return nullptr;
  }
  open_transaction_count_++;
  return &*open_transaction_;
}

bool TabStateStorageDatabase::CloseTransaction(
    OpenTransaction* open_transaction) {
  DCHECK(open_transaction_) << "There is no open transaction.";
  DCHECK_EQ(open_transaction, &*open_transaction_) << "Transaction mismatch.";
  CHECK_GT(open_transaction_count_, 0, base::NotFatalUntil::M163);

  open_transaction_count_--;
  if (open_transaction_count_ > 0) {
    return true;
  }

  bool success = false;
  if (db_->db()) {
    success =
        open_transaction->Finish(base::PassKey<TabStateStorageDatabase>());
  }

  std::vector<base::OnceClosure> callbacks_to_run;
  if (success) {
    callbacks_to_run = open_transaction->TakeCallbacks();
  }

  open_transaction_.reset();
  if (!db_->db()) {
    db_->Open();
  }

  for (auto& callback : callbacks_to_run) {
    if (!callback.is_null()) {
      std::move(callback).Run();
    }
  }

  return success;
}

std::unique_ptr<StorageLoadedData> TabStateStorageDatabase::LoadAllNodes(
    std::string_view window_tag,
    bool is_off_the_record,
    std::unique_ptr<StorageLoadedData::Builder> builder) {
  // UNION ALL is used since it is more performant than a JOIN and avoids
  // matching IDs between the two tables.
  static constexpr char kSelectAllNodesSql[] =
      "SELECT id, type, payload, children, 0 as is_divergent FROM nodes "
      "WHERE window_tag = ? AND is_off_the_record = ? "
      "UNION ALL "
      "SELECT id, 0 as type, NULL as payload, children, 1 as is_divergent FROM "
      "divergent_nodes "
      "WHERE window_tag = ? AND is_off_the_record = ?";
  const bool loaded = db_->RunWithRetry([&](sql::Database* db) {
    builder->Reset(base::PassKey<TabStateStorageDatabase>());
    sql::Statement select_statement(
        db->GetCachedStatement(SQL_FROM_HERE, kSelectAllNodesSql));
    if (!select_statement.is_valid()) {
      return false;
    }
    select_statement.BindString(0, window_tag);
    select_statement.BindInt(1, static_cast<int>(is_off_the_record));
    select_statement.BindString(2, window_tag);
    select_statement.BindInt(3, static_cast<int>(is_off_the_record));
    while (select_statement.Step()) {
      StorageId id = StorageIdFromBlob(select_statement.ColumnBlob(0));
      TabStorageType type =
          static_cast<TabStorageType>(select_statement.ColumnInt(1));

      std::optional<base::span<const uint8_t>> children;
      if (type != TabStorageType::kTab) {
        children = select_statement.ColumnBlob(3);
      }
      const bool is_divergent = select_statement.ColumnBool(4);

      if (is_divergent) {
        builder->AddDivergentNode(id, type, children,
                                  base::PassKey<TabStateStorageDatabase>());
        continue;
      }

      base::span<const uint8_t> payload = select_statement.ColumnBlob(2);

      if (is_off_the_record) {
        std::optional<std::vector<uint8_t>> open_payload =
            Open(id, window_tag, payload);
        if (!open_payload) {
          continue;
        }
        builder->AddNode(id, type, *open_payload, children,
                         base::PassKey<TabStateStorageDatabase>());
      } else {
        builder->AddNode(id, type, payload, children,
                         base::PassKey<TabStateStorageDatabase>());
      }
    }
    return select_statement.Succeeded();
  });

  if (!loaded) {
    builder->Reset(base::PassKey<TabStateStorageDatabase>());
    builder->AddWarning(StorageLoadWarningCode::kDatabaseError,
                        "Failed to load nodes from database.",
                        base::PassKey<TabStateStorageDatabase>());
    return builder->Build(base::PassKey<TabStateStorageDatabase>(),
                          /*database=*/nullptr);
  }

  return builder->Build(base::PassKey<TabStateStorageDatabase>(), this);
}

int TabStateStorageDatabase::CountTabsForWindow(std::string_view window_tag,
                                                bool is_off_the_record) {
  static constexpr char kCountTabsForWindowSql[] =
      "SELECT COUNT(*) FROM nodes WHERE window_tag = ? AND is_off_the_record = "
      "? AND type = ?";
  int tab_count = 0;
  db_->RunWithRetry([&](sql::Database* db) {
    tab_count = 0;
    sql::Statement count(
        db->GetCachedStatement(SQL_FROM_HERE, kCountTabsForWindowSql));
    if (!count.is_valid()) {
      return false;
    }
    count.BindString(0, window_tag);
    count.BindInt(1, static_cast<int>(is_off_the_record));
    count.BindInt(2, static_cast<int>(TabStorageType::kTab));
    if (!count.Step()) {
      return false;
    }
    tab_count = count.ColumnInt(0);
    return true;
  });
  return tab_count;
}

void TabStateStorageDatabase::ClearAllNodes() {
  CHECK(!open_transaction_, base::NotFatalUntil::M163);
  db_->RunWithRetry(
      [](sql::Database* db) {
        static constexpr char kDeleteAllNodesSql[] = "DELETE FROM nodes";
        sql::Statement delete_statement(
            db->GetCachedStatement(SQL_FROM_HERE, kDeleteAllNodesSql));
        if (!delete_statement.is_valid()) {
          return false;
        }
        return delete_statement.Run();
      },
      /*notify_on_recovery=*/false);
}

void TabStateStorageDatabase::ClearAllDivergentNodes() {
  CHECK(!open_transaction_, base::NotFatalUntil::M163);
  // Suppress recovery notifications because TabStateStorageServiceAndroid::
  // ClearState() invokes ClearAllNodes() first as part of a global wipe, so
  // `nodes` is already being cleared.
  db_->RunWithRetry(
      [](sql::Database* db) {
        static constexpr char kDeleteAllDivergentNodesSql[] =
            "DELETE FROM divergent_nodes";
        sql::Statement delete_divergent_statement(
            db->GetCachedStatement(SQL_FROM_HERE, kDeleteAllDivergentNodesSql));
        if (!delete_divergent_statement.is_valid()) {
          return false;
        }
        return delete_divergent_statement.Run();
      },
      /*notify_on_recovery=*/false);
}

void TabStateStorageDatabase::ClearWindow(std::string_view window_tag) {
  CHECK(!open_transaction_, base::NotFatalUntil::M163);
  db_->RunWithRetry([&](sql::Database* db) {
    static constexpr char kDeleteWindowSql[] =
        "DELETE FROM nodes WHERE window_tag = ?";
    sql::Statement delete_statement(
        db->GetCachedStatement(SQL_FROM_HERE, kDeleteWindowSql));
    if (!delete_statement.is_valid()) {
      return false;
    }
    delete_statement.BindString(0, window_tag);
    return delete_statement.Run();
  });
}

bool TabStateStorageDatabase::ClearDivergentNodesForWindow(
    OpenTransaction* transaction,
    std::string_view window_tag,
    bool is_off_the_record) {
  CHECK(OpenTransaction::IsValid(transaction), base::NotFatalUntil::M163);
  sql::Database* db = db_->db();
  if (!db) {
    return false;
  }

  static constexpr char kDeleteDivergentNodesForWindowSql[] =
      "DELETE FROM divergent_nodes WHERE window_tag = ? AND "
      "is_off_the_record = ?";
  sql::Statement delete_statement(
      db->GetCachedStatement(SQL_FROM_HERE, kDeleteDivergentNodesForWindowSql));
  if (!delete_statement.is_valid()) {
    return false;
  }
  delete_statement.BindString(0, window_tag);
  delete_statement.BindInt(1, static_cast<int>(is_off_the_record));
  return delete_statement.Run();
}

void TabStateStorageDatabase::ClearDivergenceWindow(
    std::string_view window_tag) {
  CHECK(!open_transaction_, base::NotFatalUntil::M163);
  db_->RunWithRetry([&](sql::Database* db) {
    static constexpr char kDeleteDivergenceWindowSql[] =
        "DELETE FROM divergent_nodes WHERE window_tag = ?";
    sql::Statement delete_statement(
        db->GetCachedStatement(SQL_FROM_HERE, kDeleteDivergenceWindowSql));
    if (!delete_statement.is_valid()) {
      return false;
    }
    delete_statement.BindString(0, window_tag);
    return delete_statement.Run();
  });
}

bool TabStateStorageDatabase::ClearAllWindowsExcept(
    const std::vector<std::string>& window_tags) {
  CHECK(!window_tags.empty(), base::NotFatalUntil::M163);
  CHECK(!open_transaction_, base::NotFatalUntil::M163);
  const std::string tag_placeholders = base::JoinString(
      std::vector<std::string_view>(window_tags.size(), "?"), ",");
  const std::string kDeleteSql = base::StrCat(
      {"DELETE FROM nodes WHERE window_tag NOT IN (", tag_placeholders, ")"});
  const std::string kDeleteDivergentSql =
      base::StrCat({"DELETE FROM divergent_nodes WHERE window_tag NOT IN (",
                    tag_placeholders, ")"});

  return db_->RunWithRetry([&](sql::Database* db) {
    sql::Transaction tx(db);
    if (!tx.Begin()) {
      return false;
    }
    sql::Statement delete_statement(db->GetUniqueStatement(kDeleteSql));
    if (!delete_statement.is_valid()) {
      return false;
    }
    for (size_t i = 0; i < window_tags.size(); i++) {
      delete_statement.BindString(i, window_tags[i]);
    }
    if (!delete_statement.Run()) {
      return false;
    }

    sql::Statement delete_divergent_statement(
        db->GetUniqueStatement(kDeleteDivergentSql));
    if (!delete_divergent_statement.is_valid()) {
      return false;
    }
    for (size_t i = 0; i < window_tags.size(); i++) {
      delete_divergent_statement.BindString(i, window_tags[i]);
    }
    return delete_divergent_statement.Run() && tx.Commit();
  });
}

bool TabStateStorageDatabase::ClearNodesForWindowExcept(
    OpenTransaction* transaction,
    std::string_view window_tag,
    bool is_off_the_record,
    const std::vector<StorageId>& ids) {
  CHECK(OpenTransaction::IsValid(transaction), base::NotFatalUntil::M163);
  sql::Database* db = db_->db();
  if (!db) {
    return false;
  }

  if (ids.empty()) {
    static constexpr char kDeleteNodesForWindowSql[] =
        "DELETE FROM nodes WHERE window_tag = ? AND is_off_the_record = ?";

    sql::Statement delete_statement(
        db->GetCachedStatement(SQL_FROM_HERE, kDeleteNodesForWindowSql));
    if (!delete_statement.is_valid()) {
      return false;
    }
    delete_statement.BindString(0, window_tag);
    delete_statement.BindBool(1, is_off_the_record);
    return delete_statement.Run();
  }

  const std::string id_placeholders =
      base::JoinString(std::vector<std::string_view>(ids.size(), "?"), ",");

  const std::string kDeleteNodesExceptSql =
      base::StrCat({"DELETE FROM nodes WHERE window_tag = ? AND "
                    "is_off_the_record = ? AND id NOT IN (",
                    id_placeholders, ")"});

  sql::Statement delete_statement(
      db->GetUniqueStatement(kDeleteNodesExceptSql));
  if (!delete_statement.is_valid()) {
    return false;
  }
  delete_statement.BindString(0, window_tag);
  delete_statement.BindBool(1, is_off_the_record);

  for (size_t i = 0; i < ids.size(); i++) {
    delete_statement.BindBlob(i + 2, StorageIdToBlob(ids[i]));
  }
  return delete_statement.Run();
}

void TabStateStorageDatabase::SetKey(std::string window_tag,
                                     std::vector<uint8_t> key) {
  // TODO(crbug.com/462769977): Duplicate insertions seem to happen in tests
  // likely due to restarts that somehow don't trigger RemoveKey. This should be
  // investigated and fixed so this can be changed to a CHECK that insertion
  // is successful.
  keys_.insert_or_assign(std::move(window_tag), std::move(key));
}

void TabStateStorageDatabase::RemoveKey(std::string_view window_tag) {
  keys_.erase(window_tag);
}

std::optional<std::vector<uint8_t>> TabStateStorageDatabase::Seal(
    StorageId storage_id,
    std::string_view window_tag,
    base::span<const uint8_t> payload) {
  auto it = keys_.find(window_tag);
  if (it == keys_.end()) {
    LOG(WARNING) << "Failed to seal payload, no key found for window tag: "
                 << window_tag << " skipping save.";
    return std::nullopt;
  }
  return SealPayload(it->second, payload, storage_id);
}

std::optional<std::vector<uint8_t>> TabStateStorageDatabase::Open(
    StorageId storage_id,
    std::string_view window_tag,
    base::span<const uint8_t> payload) {
  auto it = keys_.find(window_tag);
  if (it == keys_.end()) {
    LOG(WARNING)
        << "Failed to open sealed payload, no key found for window tag: "
        << window_tag << " skipping restore.";
    return std::nullopt;
  }
  return OpenPayload(it->second, payload, storage_id);
}

#if defined(NDEBUG)
void TabStateStorageDatabase::PrintAll() {
  db_->RunWithRetry([](sql::Database* db) {
    static constexpr char kSelectAllNodesSql[] =
        "SELECT id, window_tag, is_off_the_record, type, children FROM nodes";
    sql::Statement select_statement(
        db->GetCachedStatement(SQL_FROM_HERE, kSelectAllNodesSql));
    if (!select_statement.is_valid()) {
      return false;
    }

    int start_int = 0;
    absl::flat_hash_map<StorageId, int> storage_id_to_int;
    std::stringstream ss;

    ss << "Nodes Table Dump:\n";
    while (select_statement.Step()) {
      StorageId id = StorageIdFromBlob(select_statement.ColumnBlob(0));
      if (!storage_id_to_int.contains(id)) {
        start_int++;
        storage_id_to_int[id] = start_int;
      }

      std::string window_tag = select_statement.ColumnString(1);
      bool is_off_the_record = select_statement.ColumnInt(2);
      TabStorageType type =
          static_cast<TabStorageType>(select_statement.ColumnInt(3));

      base::span<const uint8_t> children_unparsed =
          select_statement.ColumnBlob(4);
      tabs_pb::Children children;
      children.ParseFromArray(children_unparsed.data(),
                              children_unparsed.size());
      std::string children_str;

      if (children.storage_id_size() != 0) {
        for (int i = 0; i < children.storage_id_size(); i++) {
          tabs_pb::Token child = children.storage_id().at(i);
          StorageId child_id = StorageIdFromTokenProto(child);

          if (!storage_id_to_int.contains(child_id)) {
            start_int++;
            storage_id_to_int[child_id] = start_int;
          }

          children_str += base::NumberToString(storage_id_to_int[child_id]);
          if (i + 1 != children.storage_id_size()) {
            children_str += ", ";
          }
        }
        children_str = ", children=" + children_str;
      }

      ss << "Node: id=" << storage_id_to_int[id]
         << ", window_tag=" << window_tag
         << ", is_off_the_record=" << is_off_the_record
         << ", type=" << static_cast<int>(type) << children_str << "\n";
    }
    if (!select_statement.Succeeded()) {
      return false;
    }

    ss << "\nInt to Storage Id Map:\n";
    for (const auto& [storage_id, temp_int] : storage_id_to_int) {
      ss << "Entry: storage_id=" << storage_id.ToString()
         << ", temp_int=" << temp_int << "\n";
    }
    VLOG(1) << ss.str();
    return true;
  });
}
#endif

}  // namespace tabs
