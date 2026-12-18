// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SERVICES_STORAGE_DOM_STORAGE_LEVELDB_DOM_STORAGE_DATABASE_LEVELDB_H_
#define COMPONENTS_SERVICES_STORAGE_DOM_STORAGE_LEVELDB_DOM_STORAGE_DATABASE_LEVELDB_H_

#include <stdint.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/trace_event/memory_allocator_dump_guid.h"
#include "base/trace_event/memory_dump_provider.h"
#include "base/types/pass_key.h"
#include "components/services/storage/dom_storage/db_status.h"
#include "components/services/storage/dom_storage/dom_storage_database.h"
#include "third_party/leveldatabase/env_chromium.h"

namespace leveldb {
class DB;
class Env;
}  // namespace leveldb

namespace storage {

class DomStorageBatchOperationLevelDB;

// Wraps `leveldb::DB`, adding convenience functions that support both session
// storage and local storage. Utilities include:
// - Supporting prefix queries using an iterator to return a vector of results.
// - Converting all `leveldb::Status` to `DbStatus`.
// - Adding test hooks to simulate error conditions.
// - Providing memory dump support.
class DomStorageDatabaseLevelDB
    : private base::trace_event::MemoryDumpProvider {
 public:
  using Key = DomStorageDatabase::Key;
  using KeyView = DomStorageDatabase::KeyView;
  using Value = DomStorageDatabase::Value;
  using ValueView = DomStorageDatabase::ValueView;
  using KeyValuePair = DomStorageDatabase::KeyValuePair;

  DomStorageDatabaseLevelDB(const DomStorageDatabaseLevelDB&) = delete;
  DomStorageDatabaseLevelDB& operator=(const DomStorageDatabaseLevelDB&) =
      delete;
  ~DomStorageDatabaseLevelDB() override;

  StatusOr<Value> Get(KeyView key) const;
  DbStatus Put(KeyView key, ValueView value);
  StatusOr<std::vector<KeyValuePair>> GetPrefixed(KeyView prefix) const;
  std::unique_ptr<DomStorageBatchOperationLevelDB> CreateBatchOperation();

  // Like `GetPrefixed()` above, but returns a map of entries with `prefix`
  // removed from each key.
  StatusOr<std::map<Key, Value>> GetMapKeyValues(KeyView prefix);

  DbStatus RewriteDB();

  bool ShouldFailAllCommitsForTesting();
  void SetDestructionCallbackForTesting(base::OnceClosure callback);
  void MakeAllCommitsFailForTesting();

  // This can only be called from `DomStorageBatchOperationLevelDB`.
  leveldb::DB* GetLevelDBDatabase(
      base::PassKey<DomStorageBatchOperationLevelDB> key) const;

  // Opens the database and verifies the schema version. Writes
  // `max_supported_version` when no version exists in the database. `Open()`
  // fails when the version in the database is not supported.
  //
  // To create an in-memory database, provide an empty `directory`.
  //
  // When `write_tag_file` is true, writes the experimental tag file inside the
  // (on-disk) database directory after a successful open. `Open()` fails if the
  // tag cannot be written.
  static StatusOr<std::unique_ptr<DomStorageDatabaseLevelDB>> Open(
      StorageType storage_type,
      const base::FilePath& directory,
      const std::optional<base::trace_event::MemoryAllocatorDumpGuid>&
          memory_dump_id,
      KeyView version_key,
      int64_t min_supported_version,
      int64_t max_supported_version,
      bool write_tag_file);

  static DbStatus Destroy(const base::FilePath& directory);

 private:
  DomStorageDatabaseLevelDB(
      StorageType storage_type,
      const base::FilePath& directory,
      const std::optional<base::trace_event::MemoryAllocatorDumpGuid>&
          memory_dump_id);

  // The name of the LevelDB, which is `directory_path_`.
  std::string GetName() const;

  // Returns true when `directory_path_` is empty.
  bool IsDatabaseInMemory() const;

  // Opens `db_` using `options_` and `directory_path_` then returns the result.
  DbStatus InitializeLevelDB();

  // For the SQLite new database experiment.  The tag file indicates that this
  // LevelDB participates in the control group.
  DbStatus WriteExperimentalTagFile();
  bool ExperimentalTagFileExists();

  // Verify that the value in the database for `version_key` is between
  // `min_supported_version` and `max_supported_version`. Both session storage
  // and local storage write the version integer value as a text string like
  // "1". Writes `max_supported_version` as the initial version when the
  // database does not contain `version_key`. Fails when the version is out of
  // range, not a number or not readable.
  DbStatus EnsureVersion(KeyView version_key,
                         int64_t min_supported_version,
                         int64_t max_supported_version);

  // base::trace_event::MemoryDumpProvider implementation:
  bool OnMemoryDump(const base::trace_event::MemoryDumpArgs& args,
                    base::trace_event::ProcessMemoryDump* pmd) override;

  // Used for the LevelDB's name.  Empty for in-memory databases.
  base::FilePath directory_path_;

  std::unique_ptr<leveldb::Env> env_;
  leveldb_env::Options options_;
  const std::optional<base::trace_event::MemoryAllocatorDumpGuid>
      memory_dump_id_;
  std::unique_ptr<leveldb::DB> db_;

  // If true, all calls to `DomStorageBatchOperationLevelDB::Commit()` fail with
  // an IOError. This should only be set in tests to simulate disk failures.
  bool fail_all_commits_for_testing_ = false;

  // Callback to run on destruction in tests.
  base::OnceClosure destruction_callback_;

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<DomStorageDatabaseLevelDB> weak_factory_{this};
};

}  // namespace storage

#endif  // COMPONENTS_SERVICES_STORAGE_DOM_STORAGE_LEVELDB_DOM_STORAGE_DATABASE_LEVELDB_H_
