// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab/storage_database_connection.h"

#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/test/bind.h"
#include "sql/database.h"
#include "sql/meta_table.h"
#include "sql/statement.h"
#include "sql/test/test_helpers.h"
#include "sql/transaction.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace tabs {
namespace {

constexpr int kTestVersion = 1;

bool InitTestSchema(sql::Database* db) {
  sql::Transaction transaction(db);
  if (!transaction.Begin()) {
    return false;
  }
  sql::MetaTable meta_table;
  if (!meta_table.Init(db, kTestVersion, kTestVersion)) {
    return false;
  }
  if (!db->Execute("CREATE TABLE IF NOT EXISTS items("
                   "k TEXT PRIMARY KEY NOT NULL, v INTEGER NOT NULL)")) {
    return false;
  }
  if (!db->Execute("CREATE INDEX IF NOT EXISTS items_v_index ON items(v)")) {
    return false;
  }
  return transaction.Commit();
}

void InsertTestRow(StorageDatabaseConnection& conn,
                   const std::string& key,
                   int value) {
  bool inserted = conn.RunWithRetry([&](sql::Database* sql_db) {
    sql::Statement stmt(
        sql_db->GetUniqueStatement("INSERT INTO items(k, v) VALUES(?, ?)"));
    stmt.BindString(0, key);
    stmt.BindInt(1, value);
    return stmt.Run();
  });
  EXPECT_TRUE(inserted);
}

std::string QueryKeyByValue(StorageDatabaseConnection& conn, int value) {
  std::string key;
  conn.RunWithRetry([&](sql::Database* sql_db) {
    key.clear();
    sql::Statement stmt(
        sql_db->GetUniqueStatement("SELECT k FROM items WHERE v = ?"));
    stmt.BindInt(0, value);
    if (!stmt.Step()) {
      return stmt.Succeeded();
    }
    key = stmt.ColumnString(0);
    return true;
  });
  return key;
}

TEST(StorageDatabaseConnectionTest,
     CorruptHeader_RazesDeletesReopensAndNotifiesOnce) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "old", 1);
  }

  ASSERT_TRUE(base::WriteFile(db_path, "not a valid sqlite database header"));

  std::vector<bool> recovery_events;
  StorageDatabaseConnection recovered(
      db_path, sql::DatabaseOptions(), sql::test::kTestTag,
      base::BindLambdaForTesting(
          [&](bool razed) { recovery_events.push_back(razed); }));
  ASSERT_TRUE(recovered.Initialize(base::BindRepeating(&InitTestSchema)));
  EXPECT_EQ(recovery_events, std::vector<bool>{true});
  EXPECT_NE(recovered.db(), nullptr);
  EXPECT_EQ(QueryKeyByValue(recovered, 1), "");

  InsertTestRow(recovered, "new", 2);
  EXPECT_EQ(QueryKeyByValue(recovered, 2), "new");
}

TEST(StorageDatabaseConnectionTest,
     CorruptSizeInHeader_RecoversReopensAndNotifiesOnce) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "row", 11);
  }

  ASSERT_TRUE(sql::test::CorruptSizeInHeader(db_path));

  std::vector<bool> recovery_events;
  StorageDatabaseConnection recovered(
      db_path, sql::DatabaseOptions(), sql::test::kTestTag,
      base::BindLambdaForTesting(
          [&](bool razed) { recovery_events.push_back(razed); }));
  ASSERT_TRUE(recovered.Initialize(base::BindRepeating(&InitTestSchema)));
  EXPECT_EQ(recovery_events.size(), 1u);
  EXPECT_NE(recovered.db(), nullptr);

  InsertTestRow(recovered, "after", 12);
  EXPECT_EQ(QueryKeyByValue(recovered, 12), "after");
}

TEST(StorageDatabaseConnectionTest,
     CorruptIndex_RunWithRetrySalvagesRetriesAndNotifiesOnce) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "keep", 10);
    InsertTestRow(conn, "other", 20);
  }

  ASSERT_TRUE(sql::test::CorruptIndexRootPage(db_path, "items_v_index"));

  std::vector<bool> recovery_events;
  StorageDatabaseConnection recovered(
      db_path, sql::DatabaseOptions(), sql::test::kTestTag,
      base::BindLambdaForTesting(
          [&](bool razed) { recovery_events.push_back(razed); }));
  ASSERT_TRUE(recovered.Initialize(base::BindRepeating(&InitTestSchema)));
  EXPECT_TRUE(recovery_events.empty());

  std::string found_key;
  bool ok = recovered.RunWithRetry([&](sql::Database* sql_db) {
    found_key.clear();
    sql::Statement stmt(
        sql_db->GetUniqueStatement("SELECT k FROM items WHERE v = ?"));
    stmt.BindInt(0, 10);
    if (!stmt.Step()) {
      return false;
    }
    found_key = stmt.ColumnString(0);
    return true;
  });

  EXPECT_TRUE(ok);
  EXPECT_EQ(found_key, "keep");
  EXPECT_EQ(recovery_events, std::vector<bool>{false});
  EXPECT_NE(recovered.db(), nullptr);
}

TEST(StorageDatabaseConnectionTest,
     CorruptIndex_RunWithRetrySalvagesAndRetriesDelete) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "target", 1);
    InsertTestRow(conn, "sibling", 2);
  }

  ASSERT_TRUE(sql::test::CorruptIndexRootPage(db_path, "items_v_index"));

  std::vector<bool> recovery_events;
  StorageDatabaseConnection recovered(
      db_path, sql::DatabaseOptions(), sql::test::kTestTag,
      base::BindLambdaForTesting(
          [&](bool razed) { recovery_events.push_back(razed); }));
  ASSERT_TRUE(recovered.Initialize(base::BindRepeating(&InitTestSchema)));

  bool deleted = recovered.RunWithRetry([&](sql::Database* sql_db) {
    sql::Statement stmt(
        sql_db->GetUniqueStatement("DELETE FROM items WHERE v = ?"));
    stmt.BindInt(0, 1);
    return stmt.Run();
  });

  EXPECT_TRUE(deleted);
  EXPECT_EQ(recovery_events, std::vector<bool>{false});
  EXPECT_EQ(QueryKeyByValue(recovered, 1), "");
  EXPECT_EQ(QueryKeyByValue(recovered, 2), "sibling");
}

TEST(StorageDatabaseConnectionTest,
     NonCatastrophicBusyError_DoesNotDeleteHealthyDatabase) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    EXPECT_EQ(conn.Open(), nullptr);
    EXPECT_EQ(conn.db(), nullptr);
    EXPECT_FALSE(conn.RunWithRetry([](sql::Database*) { return true; }));
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "healthy", 99);
  }

  sql::Database locking_db(sql::DatabaseOptions().set_exclusive_locking(false),
                           sql::test::kTestTag);
  ASSERT_TRUE(locking_db.Open(db_path));
  ASSERT_TRUE(locking_db.Execute("BEGIN EXCLUSIVE"));

  std::vector<bool> recovery_events;
  {
    StorageDatabaseConnection blocked(
        db_path, sql::DatabaseOptions(), sql::test::kTestTag,
        base::BindLambdaForTesting(
            [&](bool razed) { recovery_events.push_back(razed); }));
    EXPECT_FALSE(blocked.Initialize(base::BindRepeating(&InitTestSchema)));
    EXPECT_EQ(blocked.db(), nullptr);

    bool op_called = false;
    EXPECT_FALSE(blocked.RunWithRetry([&](sql::Database*) {
      op_called = true;
      return true;
    }));
    EXPECT_FALSE(op_called);
  }
  EXPECT_TRUE(recovery_events.empty());

  ASSERT_TRUE(locking_db.Execute("COMMIT"));
  locking_db.Close();

  StorageDatabaseConnection healthy(db_path, sql::DatabaseOptions(),
                                    sql::test::kTestTag);
  ASSERT_TRUE(healthy.Initialize(base::BindRepeating(&InitTestSchema)));
  EXPECT_EQ(QueryKeyByValue(healthy, 99), "healthy");
}

TEST(StorageDatabaseConnectionTest,
     RunWithRetryNotifyFalse_CorruptHeaderDeletesAndSuppressesCallback) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "old", 5);
  }

  sql::Database locking_db(sql::DatabaseOptions().set_exclusive_locking(false),
                           sql::test::kTestTag);
  ASSERT_TRUE(locking_db.Open(db_path));
  ASSERT_TRUE(locking_db.Execute("BEGIN EXCLUSIVE"));

  std::vector<bool> recovery_events;
  StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                 sql::test::kTestTag,
                                 base::BindLambdaForTesting([&](bool razed) {
                                   recovery_events.push_back(razed);
                                 }));
  EXPECT_FALSE(conn.Initialize(base::BindRepeating(&InitTestSchema)));

  ASSERT_TRUE(locking_db.Execute("COMMIT"));
  locking_db.Close();

  ASSERT_TRUE(base::WriteFile(db_path, "not a valid sqlite database header"));

  bool cleared = conn.RunWithRetry(
      [](sql::Database* sql_db) {
        return sql_db->Execute("DELETE FROM items");
      },
      /*notify_on_recovery=*/false);
  EXPECT_TRUE(cleared);
  EXPECT_TRUE(recovery_events.empty());
  EXPECT_NE(conn.db(), nullptr);
  EXPECT_EQ(QueryKeyByValue(conn, 5), "");

  InsertTestRow(conn, "fresh", 6);
  EXPECT_EQ(QueryKeyByValue(conn, 6), "fresh");
}

TEST(StorageDatabaseConnectionTest,
     RunWithRetryNotifyFalse_BeforeOpen_CreatesNestedDirectory) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath nested_dir = dir.GetPath().AppendASCII("nested");
  ASSERT_TRUE(base::WriteFile(nested_dir, "blocking file"));

  base::FilePath db_path =
      nested_dir.AppendASCII("subdir").AppendASCII("test.db");

  std::vector<bool> recovery_events;
  StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                 sql::test::kTestTag,
                                 base::BindLambdaForTesting([&](bool razed) {
                                   recovery_events.push_back(razed);
                                 }));
  EXPECT_FALSE(conn.Initialize(base::BindRepeating(&InitTestSchema)));

  ASSERT_TRUE(base::DeleteFile(nested_dir));

  bool cleared = conn.RunWithRetry(
      [](sql::Database* sql_db) {
        return sql_db->Execute("DELETE FROM items");
      },
      /*notify_on_recovery=*/false);
  EXPECT_TRUE(cleared);
  EXPECT_TRUE(recovery_events.empty());
  EXPECT_NE(conn.db(), nullptr);

  InsertTestRow(conn, "nested_key", 42);
  EXPECT_EQ(QueryKeyByValue(conn, 42), "nested_key");
}

TEST(StorageDatabaseConnectionTest,
     InitSchemaCatastrophicError_SalvagesAndRetriesOpen) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "kept", 7);
  }

  ASSERT_TRUE(sql::test::CorruptIndexRootPage(db_path, "items_v_index"));

  std::vector<bool> recovery_events;
  StorageDatabaseConnection recovered(
      db_path, sql::DatabaseOptions(), sql::test::kTestTag,
      base::BindLambdaForTesting(
          [&](bool razed) { recovery_events.push_back(razed); }));

  ASSERT_TRUE(
      recovered.Initialize(base::BindRepeating([](sql::Database* sql_db) {
        if (!InitTestSchema(sql_db)) {
          return false;
        }
        sql::Statement stmt(
            sql_db->GetUniqueStatement("SELECT k FROM items WHERE v = 7"));
        while (stmt.Step()) {
        }
        return stmt.Succeeded();
      })));
  EXPECT_EQ(recovery_events, std::vector<bool>{false});
  EXPECT_EQ(QueryKeyByValue(recovered, 7), "kept");
}

TEST(StorageDatabaseConnectionTest,
     InitSchemaReturnsTrueAfterPoisoning_ReopensAndRecovers) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "safe", 13);
  }

  ASSERT_TRUE(sql::test::CorruptIndexRootPage(db_path, "items_v_index"));

  std::vector<bool> recovery_events;
  StorageDatabaseConnection recovered(
      db_path, sql::DatabaseOptions(), sql::test::kTestTag,
      base::BindLambdaForTesting(
          [&](bool razed) { recovery_events.push_back(razed); }));

  ASSERT_TRUE(
      recovered.Initialize(base::BindRepeating([](sql::Database* sql_db) {
        if (!InitTestSchema(sql_db)) {
          return false;
        }
        sql::Statement stmt(
            sql_db->GetUniqueStatement("SELECT k FROM items WHERE v = 13"));
        while (stmt.Step()) {
        }
        return true;
      })));
  EXPECT_NE(recovered.db(), nullptr);
  EXPECT_EQ(recovery_events, std::vector<bool>{false});
  EXPECT_EQ(QueryKeyByValue(recovered, 13), "safe");
}

TEST(StorageDatabaseConnectionTest,
     UnrecoverableRazeDuringRunWithRetry_DoesNotRetryOp) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "row", 10);
  }

  std::vector<bool> recovery_events;
  StorageDatabaseConnection recovered(
      db_path, sql::DatabaseOptions(), sql::test::kTestTag,
      base::BindLambdaForTesting(
          [&](bool razed) { recovery_events.push_back(razed); }));
  ASSERT_TRUE(recovered.Initialize(base::BindRepeating(&InitTestSchema)));

  int op_calls = 0;
  bool ok = recovered.RunWithRetry([&](sql::Database* sql_db) {
    ++op_calls;
    EXPECT_TRUE(sql_db->Execute("DROP TABLE meta"));
    return sql_db->Execute("SELECT * FROM nonexistent_table");
  });

  EXPECT_FALSE(ok);
  EXPECT_EQ(op_calls, 1);
  EXPECT_EQ(recovery_events, std::vector<bool>{true});
  EXPECT_NE(recovered.db(), nullptr);
  EXPECT_EQ(QueryKeyByValue(recovered, 10), "");
}

TEST(StorageDatabaseConnectionTest,
     RunWithRetry_DefersOpenTimeRecoveryNotificationUntilExit) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "kept", 7);
  }

  sql::Database locking_db(sql::DatabaseOptions().set_exclusive_locking(false),
                           sql::test::kTestTag);
  ASSERT_TRUE(locking_db.Open(db_path));
  ASSERT_TRUE(locking_db.Execute("BEGIN EXCLUSIVE"));

  std::vector<bool> recovery_events;
  StorageDatabaseConnection recovered(
      db_path, sql::DatabaseOptions(), sql::test::kTestTag,
      base::BindLambdaForTesting(
          [&](bool razed) { recovery_events.push_back(razed); }));
  EXPECT_FALSE(
      recovered.Initialize(base::BindRepeating([](sql::Database* sql_db) {
        if (!InitTestSchema(sql_db)) {
          return false;
        }
        sql::Statement stmt(
            sql_db->GetUniqueStatement("SELECT k FROM items WHERE v = 7"));
        while (stmt.Step()) {
        }
        return stmt.Succeeded();
      })));

  ASSERT_TRUE(locking_db.Execute("COMMIT"));
  locking_db.Close();

  ASSERT_TRUE(sql::test::CorruptIndexRootPage(db_path, "items_v_index"));

  bool saw_deferred_inside_op = false;
  bool ok = recovered.RunWithRetry([&](sql::Database* sql_db) {
    saw_deferred_inside_op = recovery_events.empty();
    sql::Statement stmt(
        sql_db->GetUniqueStatement("SELECT k FROM items WHERE v = 7"));
    return stmt.Step() && stmt.ColumnString(0) == "kept";
  });

  EXPECT_TRUE(ok);
  EXPECT_TRUE(saw_deferred_inside_op);
  EXPECT_EQ(recovery_events, std::vector<bool>{false});
}

TEST(StorageDatabaseConnectionTest,
     Open_NoOpOnHealthyDb_AndReopensAfterRuntimeSalvage) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "kept", 10);
  }

  ASSERT_TRUE(sql::test::CorruptIndexRootPage(db_path, "items_v_index"));

  std::vector<bool> recovery_events;
  StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                 sql::test::kTestTag,
                                 base::BindLambdaForTesting([&](bool razed) {
                                   recovery_events.push_back(razed);
                                 }));
  ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));

  sql::Database* initial_db = conn.db();
  ASSERT_NE(initial_db, nullptr);
  EXPECT_EQ(conn.Open(), initial_db);
  EXPECT_TRUE(recovery_events.empty());

  {
    sql::Statement stmt(
        conn.db()->GetUniqueStatement("SELECT k FROM items WHERE v = 10"));
    EXPECT_FALSE(stmt.Step());
  }
  EXPECT_EQ(conn.db(), nullptr);
  EXPECT_TRUE(recovery_events.empty());

  EXPECT_NE(conn.Open(), nullptr);
  EXPECT_NE(conn.db(), nullptr);
  EXPECT_EQ(recovery_events, std::vector<bool>{false});
  EXPECT_EQ(QueryKeyByValue(conn, 10), "kept");
}

TEST(StorageDatabaseConnectionTest,
     Open_RuntimeUnrecoverableCorruption_DeletesAndNotifiesRazed) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "lost", 10);
  }

  std::vector<bool> recovery_events;
  StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                 sql::test::kTestTag,
                                 base::BindLambdaForTesting([&](bool razed) {
                                   recovery_events.push_back(razed);
                                 }));
  ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));

  ASSERT_TRUE(conn.db()->Execute("DROP TABLE meta"));
  EXPECT_FALSE(conn.db()->Execute("SELECT * FROM nonexistent_table"));
  EXPECT_EQ(conn.db(), nullptr);
  EXPECT_TRUE(recovery_events.empty());

  EXPECT_NE(conn.Open(), nullptr);
  EXPECT_NE(conn.db(), nullptr);
  EXPECT_EQ(recovery_events, std::vector<bool>{true});
  EXPECT_EQ(QueryKeyByValue(conn, 10), "");
}

TEST(StorageDatabaseConnectionTest,
     SalvageThenRazeWithFailedReopen_DefersUntilOpenAndReportsRazed) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "row", 7);
  }

  sql::Database locking_db(sql::DatabaseOptions().set_exclusive_locking(false),
                           sql::test::kTestTag);
  ASSERT_TRUE(locking_db.Open(db_path));
  ASSERT_TRUE(locking_db.Execute("BEGIN EXCLUSIVE"));

  bool fail_init = false;
  std::vector<bool> recovery_events;
  StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                 sql::test::kTestTag,
                                 base::BindLambdaForTesting([&](bool razed) {
                                   recovery_events.push_back(razed);
                                 }));
  EXPECT_FALSE(
      conn.Initialize(base::BindLambdaForTesting([&](sql::Database* sql_db) {
        if (fail_init || !InitTestSchema(sql_db)) {
          return false;
        }
        sql::Statement stmt(
            sql_db->GetUniqueStatement("SELECT k FROM items WHERE v = 7"));
        while (stmt.Step()) {
        }
        return stmt.Succeeded();
      })));

  ASSERT_TRUE(locking_db.Execute("COMMIT"));
  locking_db.Close();

  ASSERT_TRUE(sql::test::CorruptIndexRootPage(db_path, "items_v_index"));

  bool ok = conn.RunWithRetry([&](sql::Database* sql_db) {
    fail_init = true;
    EXPECT_TRUE(sql_db->Execute("DROP TABLE meta"));
    return sql_db->Execute("SELECT * FROM nonexistent_table");
  });
  EXPECT_FALSE(ok);
  EXPECT_EQ(conn.db(), nullptr);
  EXPECT_TRUE(recovery_events.empty());

  fail_init = false;
  ASSERT_NE(conn.Open(), nullptr);
  EXPECT_NE(conn.db(), nullptr);
  EXPECT_EQ(recovery_events, std::vector<bool>{true});
}

TEST(StorageDatabaseConnectionTest,
     NotifyFalseAfterFailedRazedReopen_PreservesPendingRazedNotification) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "lost", 5);
  }

  ASSERT_TRUE(base::WriteFile(db_path, "not a valid sqlite database header"));

  bool fail_init = true;
  std::vector<bool> recovery_events;
  StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                 sql::test::kTestTag,
                                 base::BindLambdaForTesting([&](bool razed) {
                                   recovery_events.push_back(razed);
                                 }));
  EXPECT_FALSE(
      conn.Initialize(base::BindLambdaForTesting([&](sql::Database* sql_db) {
        return !fail_init && InitTestSchema(sql_db);
      })));
  EXPECT_EQ(conn.db(), nullptr);
  EXPECT_TRUE(recovery_events.empty());

  fail_init = false;
  EXPECT_TRUE(conn.RunWithRetry(
      [](sql::Database* sql_db) {
        return sql_db->Execute("DELETE FROM items");
      },
      /*notify_on_recovery=*/false));
  EXPECT_TRUE(recovery_events.empty());

  ASSERT_NE(conn.Open(), nullptr);
  EXPECT_EQ(recovery_events, std::vector<bool>{true});
}

TEST(StorageDatabaseConnectionTest,
     DbPathIsDirectory_CantOpenReturnsFalseWithoutCrashOrNotification) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("db_dir");
  ASSERT_TRUE(base::CreateDirectory(db_path));

  std::vector<bool> recovery_events;
  StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                 sql::test::kTestTag,
                                 base::BindLambdaForTesting([&](bool razed) {
                                   recovery_events.push_back(razed);
                                 }));
  EXPECT_FALSE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
  EXPECT_EQ(conn.db(), nullptr);
  EXPECT_TRUE(base::DirectoryExists(db_path));
  EXPECT_TRUE(recovery_events.empty());
}

TEST(StorageDatabaseConnectionTest,
     OpenSucceedsThenInitSchemaFails_DoesNotDeleteDatabase) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "preserved", 21);
  }

  ASSERT_TRUE(sql::test::CorruptSizeInHeader(db_path));

  bool fail_init = true;
  int init_calls = 0;
  std::vector<bool> recovery_events;
  StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                 sql::test::kTestTag,
                                 base::BindLambdaForTesting([&](bool razed) {
                                   recovery_events.push_back(razed);
                                 }));
  EXPECT_FALSE(
      conn.Initialize(base::BindLambdaForTesting([&](sql::Database* sql_db) {
        ++init_calls;
        return !fail_init && InitTestSchema(sql_db);
      })));
  EXPECT_EQ(init_calls, 1);
  EXPECT_EQ(conn.db(), nullptr);

  fail_init = false;
  ASSERT_NE(conn.Open(), nullptr);
  ASSERT_EQ(recovery_events.size(), 1u);
  if (!recovery_events[0]) {
    EXPECT_EQ(QueryKeyByValue(conn, 21), "preserved");
  }
}

TEST(StorageDatabaseConnectionTest,
     SalvageDuringRunWithRetry_ReopenRazesInInitSchema_DoesNotRetryOp) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "row", 10);
  }

  ASSERT_TRUE(sql::test::CorruptIndexRootPage(db_path, "items_v_index"));

  int init_calls = 0;
  std::vector<bool> recovery_events;
  StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                 sql::test::kTestTag,
                                 base::BindLambdaForTesting([&](bool razed) {
                                   recovery_events.push_back(razed);
                                 }));
  ASSERT_TRUE(
      conn.Initialize(base::BindLambdaForTesting([&](sql::Database* sql_db) {
        ++init_calls;
        if (!InitTestSchema(sql_db)) {
          return false;
        }
        if (init_calls == 2) {
          // Drop meta and re-corrupt or trigger unrecoverable failure during
          // post-salvage reopen so recovery must fall back to razing.
          EXPECT_TRUE(sql_db->Execute("DROP TABLE meta"));
          return sql_db->Execute("SELECT * FROM nonexistent_table");
        }
        return true;
      })));

  int op_calls = 0;
  bool ok = conn.RunWithRetry([&](sql::Database* sql_db) {
    ++op_calls;
    sql::Statement stmt(
        sql_db->GetUniqueStatement("SELECT k FROM items WHERE v = 10"));
    return stmt.Step();
  });

  EXPECT_FALSE(ok);
  EXPECT_EQ(op_calls, 1);
  EXPECT_NE(conn.db(), nullptr);
  EXPECT_EQ(recovery_events, std::vector<bool>{true});
  EXPECT_EQ(QueryKeyByValue(conn, 10), "");
}

TEST(StorageDatabaseConnectionTest,
     OpReturnsTrueAfterSalvageableCorruption_ReopensAndRetriesOpOnce) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "kept", 33);
  }

  ASSERT_TRUE(sql::test::CorruptIndexRootPage(db_path, "items_v_index"));

  std::vector<bool> recovery_events;
  StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                 sql::test::kTestTag,
                                 base::BindLambdaForTesting([&](bool razed) {
                                   recovery_events.push_back(razed);
                                 }));
  ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));

  int op_calls = 0;
  std::string found_key;
  bool ok = conn.RunWithRetry([&](sql::Database* sql_db) {
    ++op_calls;
    sql::Statement stmt(
        sql_db->GetUniqueStatement("SELECT k FROM items WHERE v = 33"));
    if (stmt.Step()) {
      found_key = stmt.ColumnString(0);
    }
    // Intentionally return true even if stmt.Step() failed and poisoned db_.
    return true;
  });

  EXPECT_TRUE(ok);
  EXPECT_EQ(op_calls, 2);
  EXPECT_EQ(found_key, "kept");
  EXPECT_EQ(recovery_events, std::vector<bool>{false});
  EXPECT_NE(conn.db(), nullptr);
}

TEST(StorageDatabaseConnectionTest,
     PendingSalvageUpgradesToRazedDuringNotifyFalse_NotifiesRazedOnNextOpen) {
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  base::FilePath db_path = dir.GetPath().AppendASCII("test.db");

  {
    StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                   sql::test::kTestTag);
    ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));
    InsertTestRow(conn, "kept", 10);
  }

  ASSERT_TRUE(sql::test::CorruptIndexRootPage(db_path, "items_v_index"));

  std::vector<bool> recovery_events;
  StorageDatabaseConnection conn(db_path, sql::DatabaseOptions(),
                                 sql::test::kTestTag,
                                 base::BindLambdaForTesting([&](bool razed) {
                                   recovery_events.push_back(razed);
                                 }));
  ASSERT_TRUE(conn.Initialize(base::BindRepeating(&InitTestSchema)));

  {
    sql::Statement stmt(
        conn.db()->GetUniqueStatement("SELECT k FROM items WHERE v = 10"));
    EXPECT_FALSE(stmt.Step());
  }
  EXPECT_EQ(conn.db(), nullptr);
  EXPECT_TRUE(recovery_events.empty());

  EXPECT_FALSE(conn.RunWithRetry(
      [&](sql::Database* sql_db) {
        EXPECT_TRUE(sql_db->Execute("DROP TABLE meta"));
        return sql_db->Execute("SELECT * FROM nonexistent_table");
      },
      /*notify_on_recovery=*/false));
  EXPECT_TRUE(recovery_events.empty());

  ASSERT_NE(conn.Open(), nullptr);
  EXPECT_EQ(recovery_events, std::vector<bool>{true});
  EXPECT_EQ(QueryKeyByValue(conn, 10), "");
}

}  // namespace
}  // namespace tabs
