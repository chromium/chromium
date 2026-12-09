// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/dcheck_is_on.h"
#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "components/services/storage/indexed_db/scopes/varint_coding.h"
#include "components/services/storage/indexed_db/transactional_leveldb/leveldb_write_batch.h"
#include "components/services/storage/indexed_db/transactional_leveldb/transactional_leveldb_database.h"
#include "components/services/storage/indexed_db/transactional_leveldb/transactional_leveldb_transaction.h"
#include "components/services/storage/public/cpp/buckets/bucket_locator.h"
#include "components/services/storage/public/cpp/buckets/constants.h"
#include "content/browser/indexed_db/indexed_db_external_object.h"
#include "content/browser/indexed_db/indexed_db_leveldb_coding.h"
#include "content/browser/indexed_db/indexed_db_value.h"
#include "content/browser/indexed_db/instance/backing_store_test_base.h"
#include "content/browser/indexed_db/instance/leveldb/backing_store.h"
#include "content/browser/indexed_db/instance/leveldb/indexed_db_leveldb_operations.h"
#include "content/browser/indexed_db/status.h"
#include "net/base/features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/indexeddb/indexeddb.mojom.h"
#include "third_party/leveldatabase/env_chromium.h"
#include "third_party/leveldatabase/src/include/leveldb/db.h"
#include "third_party/leveldatabase/src/include/leveldb/filter_policy.h"
#include "url/gurl.h"

using blink::IndexedDBKey;
using blink::IndexedDBKeyPath;
using blink::IndexedDBKeyRange;
using blink::IndexedDBObjectStoreMetadata;
using blink::StorageKey;

namespace content::indexed_db::level_db {

namespace {

using DatabaseMetadata = BackingStore::DatabaseMetadata;

int64_t GetId(indexed_db::BackingStore::Database& db) {
  return *reinterpret_cast<const DatabaseMetadata&>(db.GetMetadata()).id;
}

}  // namespace

class LevelDbBackingStoreTest : public BackingStoreTestBase {
 public:
  LevelDbBackingStoreTest() : BackingStoreTestBase(/*use_sqlite=*/false) {}

  LevelDbBackingStoreTest(const LevelDbBackingStoreTest&) = delete;
  LevelDbBackingStoreTest& operator=(const LevelDbBackingStoreTest&) = delete;

  level_db::BackingStore* backing_store() {
    return static_cast<level_db::BackingStore*>(
        BackingStoreTestBase::backing_store());
  }
};

class LevelDbBackingStoreTestForThirdPartyStoragePartitioning
    : public testing::WithParamInterface<bool>,
      public LevelDbBackingStoreTest {
 public:
  LevelDbBackingStoreTestForThirdPartyStoragePartitioning() {
    scoped_feature_list_.InitWithFeatureState(
        net::features::kThirdPartyStoragePartitioning,
        IsThirdPartyStoragePartitioningEnabled());
  }

  bool IsThirdPartyStoragePartitioningEnabled() { return GetParam(); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    LevelDbBackingStoreTestForThirdPartyStoragePartitioning,
    testing::Bool());

enum class ExternalObjectTestType {
  kOnlyBlobs,
  kOnlyFileSystemAccessHandles,
  kBlobsAndFileSystemAccessHandles
};

class LevelDbBackingStoreWithExternalObjectsTestBase
    : public BackingStoreWithExternalObjectsTestBase {
 public:
  LevelDbBackingStoreWithExternalObjectsTestBase()
      : BackingStoreWithExternalObjectsTestBase(/*use_sqlite=*/false) {}

  LevelDbBackingStoreWithExternalObjectsTestBase(
      const LevelDbBackingStoreWithExternalObjectsTestBase&) = delete;
  LevelDbBackingStoreWithExternalObjectsTestBase& operator=(
      const LevelDbBackingStoreWithExternalObjectsTestBase&) = delete;

  bool CheckBlobReadsMatchWrites(
      const std::vector<IndexedDBExternalObject>& reads) const {
    if (blob_context_->writes().size() +
            file_system_access_context_->writes().size() !=
        reads.size()) {
      return false;
    }
    std::set<int64_t> ids;
    for (const auto& write : blob_context_->writes()) {
      ids.insert(write.GetBlobNumber());
    }
    if (ids.size() != blob_context_->writes().size()) {
      return false;
    }
    for (const auto& read : reads) {
      switch (read.object_type()) {
        case IndexedDBExternalObject::ObjectType::kBlob:
        case IndexedDBExternalObject::ObjectType::kFile:
          if (ids.count(read.blob_number()) != 1 ||
              !base::PathExists(read.indexed_db_file_path())) {
            return false;
          }
          break;
        case IndexedDBExternalObject::ObjectType::kFileSystemAccessHandle:
          if (read.serialized_file_system_access_handle().size() != 1 ||
              read.serialized_file_system_access_handle()[0] >
                  file_system_access_context_->writes().size()) {
            return false;
          }
          break;
      }
    }
    return true;
  }

  bool CheckBlobWrites() {
    size_t num_empty_blobs = 0;
    for (const auto& info : external_objects_) {
      if (info.object_type() == IndexedDBExternalObject::ObjectType::kFile &&
          !info.size()) {
        num_empty_blobs++;
      }
    }

    size_t num_written = blob_context_->writes().size() +
                         file_system_access_context_->writes().size();
    if (num_written != external_objects_.size() - num_empty_blobs) {
      return false;
    }
    for (size_t i = 0; i < blob_context_->writes().size(); ++i) {
      const MockBlobStorageContext::BlobWrite& desc =
          blob_context_->writes()[i];
      const IndexedDBExternalObject& info = external_objects_[i];
      if (!info.size()) {
        continue;
      }

      DCHECK(desc.blob.is_bound());
      DCHECK(desc.blob.is_connected());
    }
    for (size_t i = 0; i < file_system_access_context_->writes().size(); ++i) {
      const IndexedDBExternalObject& info =
          external_objects_[blob_context_->writes().size() + i];
      base::UnguessableToken info_token;
      {
        base::RunLoop loop;
        info.file_system_access_token_remote()->GetInternalID(
            base::BindLambdaForTesting(
                [&](const base::UnguessableToken& token) {
                  info_token = token;
                  loop.Quit();
                }));
        loop.Run();
      }
      base::UnguessableToken written_token;
      {
        base::RunLoop loop;
        file_system_access_context_->writes()[i]->GetInternalID(
            base::BindLambdaForTesting(
                [&](const base::UnguessableToken& token) {
                  written_token = token;
                  loop.Quit();
                }));
        loop.Run();
      }
      if (info_token != written_token) {
        EXPECT_EQ(info_token, written_token);
        return false;
      }
    }
    return true;
  }

  void VerifyNumBlobsRemoved(int deleted_count) {
#if DCHECK_IS_ON()
    EXPECT_EQ(deleted_count + removed_blobs_count_,
              backing_store()->NumBlobFilesDeletedForTesting());
    removed_blobs_count_ += deleted_count;
#endif
  }

  void CheckFirstNBlobsRemoved(int64_t database_id, size_t deleted_count) {
    VerifyNumBlobsRemoved(deleted_count);

    for (size_t i = 0; i < deleted_count; ++i) {
      EXPECT_FALSE(base::PathExists(backing_store()->GetBlobFileName(
          database_id, blob_context_->writes()[i].GetBlobNumber())));
    }
  }

  level_db::BackingStore* backing_store() {
    return static_cast<level_db::BackingStore*>(
        BackingStoreTestBase::backing_store());
  }

#if DCHECK_IS_ON()
 private:
  // Number of blob deletions previously counted by a call to
  // `VerifyNumBlobsRemoved()`.
  int removed_blobs_count_ = 0;
#endif
};

class LevelDbBackingStoreTestWithExternalObjects
    : public testing::WithParamInterface<ExternalObjectTestType>,
      public LevelDbBackingStoreWithExternalObjectsTestBase {
 public:
  LevelDbBackingStoreTestWithExternalObjects() = default;

  LevelDbBackingStoreTestWithExternalObjects(
      const LevelDbBackingStoreTestWithExternalObjects&) = delete;
  LevelDbBackingStoreTestWithExternalObjects& operator=(
      const LevelDbBackingStoreTestWithExternalObjects&) = delete;

  virtual ExternalObjectTestType TestType() { return GetParam(); }

  bool IncludesBlobs() override {
    return TestType() != ExternalObjectTestType::kOnlyFileSystemAccessHandles;
  }

  bool IncludesFileSystemAccessHandles() override {
    return TestType() != ExternalObjectTestType::kOnlyBlobs;
  }
};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    LevelDbBackingStoreTestWithExternalObjects,
    ::testing::Values(
        ExternalObjectTestType::kOnlyBlobs,
        ExternalObjectTestType::kOnlyFileSystemAccessHandles,
        ExternalObjectTestType::kBlobsAndFileSystemAccessHandles));

class LevelDbBackingStoreTestWithBlobs
    : public LevelDbBackingStoreTestWithExternalObjects {
 public:
  bool IncludesBlobs() override { return true; }

  bool IncludesFileSystemAccessHandles() override { return false; }
};

// Verifies that overwriting key +0.0 with -0.0 across transactions (with
// SSTable flushes separating the value write from commit's BlobEntryKey write)
// consistently returns Transaction 2's value and blob and removes Transaction
// 1's superseded blob. Regression test for crbug.com/590240332.
TEST_F(LevelDbBackingStoreTestWithBlobs,
       ExternalObjectsWithEquivalentKeysAcrossTransactions) {
  const IndexedDBKey pos_zero(0.0, blink::mojom::IDBKeyType::Number);
  const IndexedDBKey neg_zero(-0.0, blink::mojom::IDBKeyType::Number);
  const IndexedDBValue first("first", {CreateBlobInfo(u"first", "first")});
  const IndexedDBValue second("second", {CreateBlobInfo(u"second", "second")});

  BackingStore::Database db(*backing_store(),
                            BackingStore::DatabaseMetadata{u"name"});
  db.metadata().id = 1;

  // Transaction 1: store under +0.0 and flush into an on-disk SSTable.
  {
    std::unique_ptr<indexed_db::BackingStore::Transaction> txn =
        CreateAndBeginTransaction(db,
                                  blink::mojom::IDBTransactionMode::ReadWrite);
    ASSERT_TRUE(txn->PutRecord(1, pos_zero, first.Clone()).has_value());
    CommitTransactionAndVerify(std::move(txn));
  }
  backing_store()->db()->CompactAll();

  // Transaction 2: overwrite under -0.0, flush the value write to an SSTable
  // before commit writes the BlobEntryKey to the active memtable.
  {
    std::unique_ptr<indexed_db::BackingStore::Transaction> txn =
        CreateAndBeginTransaction(db,
                                  blink::mojom::IDBTransactionMode::ReadWrite);
    ASSERT_TRUE(txn->PutRecord(1, neg_zero, second.Clone()).has_value());
    auto* leveldb_txn = static_cast<BackingStore::Transaction*>(txn.get());
    ASSERT_TRUE(leveldb_txn->transaction()->ForceWriteChangesAndUndoLog().ok());
    backing_store()->db()->CompactAll();
    CommitTransactionAndVerify(std::move(txn));
  }
  CheckFirstNBlobsRemoved(/*database_id=*/1, 1);

  // Transaction 3: both +0.0 and -0.0 must read Transaction 2's value and blob.
  {
    std::unique_ptr<indexed_db::BackingStore::Transaction> txn =
        CreateAndBeginTransaction(db,
                                  blink::mojom::IDBTransactionMode::ReadOnly);
    for (const IndexedDBKey& key : {pos_zero.Clone(), neg_zero.Clone()}) {
      StatusOr<IndexedDBValue> result = txn->GetRecord(1, key);
      ASSERT_TRUE(result.has_value());
      EXPECT_EQ(base::span(result->bits), base::span(second.bits));
      ASSERT_EQ(result->external_objects.size(), 1u);
      EXPECT_EQ(result->external_objects[0].type(),
                second.external_objects[0].type());
    }
    txn->Rollback();
  }
}

// Verifies that `GetDefaultLevelDBFilterPolicy()` remains compatible with
// pre-existing SSTables containing raw -0.0 keys (written under LevelDB's
// built-in Bloom filter), both before and after compaction rewrites those
// legacy keys into new SSTables. Regression test for crbug.com/590240332.
TEST_F(LevelDbBackingStoreTest,
       LegacyNegativeZeroSSTableReadableAfterUpgradeAndCompaction) {
  const std::string canonical_pos_zero_key = ObjectStoreDataKey::Encode(
      1, 1, IndexedDBKey(0.0, blink::mojom::IDBKeyType::Number));
  std::string legacy_neg_zero_key = canonical_pos_zero_key;
  constexpr double kNegZero = -0.0;
  base::as_writable_byte_span(legacy_neg_zero_key)
      .last<sizeof(double)>()
      .copy_from_nonoverlapping(
          base::byte_span_from_ref(base::allow_nonunique_obj, kNegZero));
  ASSERT_NE(legacy_neg_zero_key, canonical_pos_zero_key);
  ASSERT_EQ(CompareKeys(legacy_neg_zero_key, canonical_pos_zero_key), 0);

  base::ScopedTempDir db_dir;
  ASSERT_TRUE(db_dir.CreateUniqueTempDir());
  const std::string db_path = db_dir.GetPath().AsUTF8Unsafe();
  auto open_db = [&](const leveldb::FilterPolicy* filter_policy,
                     bool create_if_missing) {
    leveldb_env::Options options;
    options.create_if_missing = create_if_missing;
    options.comparator = GetDefaultLevelDBComparator();
    options.filter_policy = filter_policy;
    std::unique_ptr<leveldb::DB> db;
    EXPECT_TRUE(leveldb_env::OpenDB(options, db_path, &db).ok());
    return db;
  };

  // Step 1: Create a legacy SSTable under LevelDB's built-in Bloom filter with
  // a raw -0.0 key and confirm canonical +0.0 lookups miss it.
  {
    std::unique_ptr<const leveldb::FilterPolicy> legacy_filter(
        leveldb::NewBloomFilterPolicy(10));
    std::unique_ptr<leveldb::DB> db =
        open_db(legacy_filter.get(), /*create_if_missing=*/true);
    ASSERT_TRUE(db);
    ASSERT_TRUE(
        db->Put(leveldb::WriteOptions(), legacy_neg_zero_key, "legacy_value")
            .ok());
    db->CompactRange(nullptr, nullptr);

    std::string value;
    ASSERT_TRUE(db->Get(leveldb::ReadOptions(), canonical_pos_zero_key, &value)
                    .IsNotFound());
  }

  // Step 2: Reopen with the canonicalizing filter policy.
  {
    std::unique_ptr<leveldb::DB> db =
        open_db(GetDefaultLevelDBFilterPolicy(), /*create_if_missing=*/false);
    ASSERT_TRUE(db);

    // Immediately after reopen, the stale BuiltinBloomFilter2 block must be
    // ignored so canonical +0.0 reads find the legacy -0.0 entry.
    std::string value;
    ASSERT_TRUE(
        db->Get(leveldb::ReadOptions(), canonical_pos_zero_key, &value).ok());
    EXPECT_EQ(value, "legacy_value");

    std::string sstables_before;
    ASSERT_TRUE(db->GetProperty("leveldb.sstables", &sstables_before));

    // Write keys straddling 0.0 (-1.0 and 1.0) so compaction overlaps the
    // legacy Level-2 SSTable and rewrites the raw -0.0 key into a new
    // "idb_bloom1" SSTable.
    const std::string key_below = ObjectStoreDataKey::Encode(
        1, 1, IndexedDBKey(-1.0, blink::mojom::IDBKeyType::Number));
    const std::string key_above = ObjectStoreDataKey::Encode(
        1, 1, IndexedDBKey(1.0, blink::mojom::IDBKeyType::Number));
    ASSERT_TRUE(db->Put(leveldb::WriteOptions(), key_below, "below").ok());
    ASSERT_TRUE(db->Put(leveldb::WriteOptions(), key_above, "above").ok());
    db->CompactRange(nullptr, nullptr);

    std::string sstables_after;
    ASSERT_TRUE(db->GetProperty("leveldb.sstables", &sstables_after));
    EXPECT_NE(sstables_after, sstables_before);
    std::string num_level0, num_level1, num_level2;
    ASSERT_TRUE(db->GetProperty("leveldb.num-files-at-level0", &num_level0));
    ASSERT_TRUE(db->GetProperty("leveldb.num-files-at-level1", &num_level1));
    ASSERT_TRUE(db->GetProperty("leveldb.num-files-at-level2", &num_level2));
    EXPECT_EQ(num_level0, "0");
    EXPECT_EQ(num_level1, "0");
    EXPECT_EQ(num_level2, "1");

    // Both canonical +0.0 and raw -0.0 lookups must match the compacted filter.
    for (const std::string& lookup_key :
         {canonical_pos_zero_key, legacy_neg_zero_key}) {
      value.clear();
      ASSERT_TRUE(db->Get(leveldb::ReadOptions(), lookup_key, &value).ok());
      EXPECT_EQ(value, "legacy_value");
    }
  }
}

// http://crbug.com/1131151
// Validate that recovery journal cleanup during a transaction does
// not delete blobs that were just written.
TEST_P(LevelDbBackingStoreTestWithExternalObjects, BlobWriteCleanup) {
  BackingStore::Database db(*backing_store(),
                            BackingStore::DatabaseMetadata{u"name"});
  db.metadata().id = 1;
  const auto keys =
      std::to_array({IndexedDBKey(u"key0"), IndexedDBKey(u"key1"),
                     IndexedDBKey(u"key2"), IndexedDBKey(u"key3")});

  const int64_t object_store_id = 1;

  external_objects().clear();
  for (size_t j = 0; j < 4; ++j) {
    std::string type = "type " + base::NumberToString(j);
    external_objects().push_back(
        CreateBlobInfo(base::UTF8ToUTF16(type), "payload"));
  }

  auto values = std::to_array({
      IndexedDBValue("value0", {external_objects()[0]}),
      IndexedDBValue("value1", {external_objects()[1]}),
      IndexedDBValue("value2", {external_objects()[2]}),
      IndexedDBValue("value3", {external_objects()[3]}),
  });
  ASSERT_GE(keys.size(), values.size());

  // Validate that cleaning up after writing blobs does not delete those
  // blobs.
  backing_store()->SetExecuteJournalCleaningOnNoTransactionsForTesting();

  auto transaction1 =
      db.CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                           blink::mojom::IDBTransactionMode::ReadWrite);
  transaction1->Begin(CreateDummyLock());
  for (size_t i = 0; i < values.size(); ++i) {
    EXPECT_TRUE(
        transaction1->PutRecord(object_store_id, keys[i], std::move(values[i]))
            .has_value());
  }

  // Start committing transaction1.
  CommitTransactionPhaseOneAndVerify(*transaction1);
  EXPECT_TRUE(CheckBlobWrites());

  // Finish committing transaction1.
  EXPECT_TRUE(transaction1->CommitPhaseTwo().ok());

  // Verify lack of blob removals.
  VerifyNumBlobsRemoved(0);
}

TEST_P(LevelDbBackingStoreTestWithExternalObjects,
       BlobJournalInterleavedTransactions) {
  BackingStore::Database db(*backing_store(),
                            BackingStore::DatabaseMetadata{u"name"});
  db.metadata().id = 1;
  // Initiate transaction1.
  auto transaction1 =
      db.CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                           blink::mojom::IDBTransactionMode::ReadWrite);
  transaction1->Begin(CreateDummyLock());
  EXPECT_TRUE(transaction1->PutRecord(1, key3_, value3_.Clone()).has_value());
  CommitTransactionPhaseOneAndVerify(*transaction1);

  // Verify transaction1 phase one completed as expected.
  EXPECT_TRUE(CheckBlobWrites());
  VerifyNumBlobsRemoved(0);

  // Initiate transaction2.
  auto transaction2 =
      db.CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                           blink::mojom::IDBTransactionMode::ReadWrite);
  transaction2->Begin(CreateDummyLock());
  EXPECT_TRUE(transaction2->PutRecord(1, key1_, value1_.Clone()).has_value());
  CommitTransactionPhaseOneAndVerify(*transaction2);

  // Verify transaction2 phase one completed.
  EXPECT_TRUE(CheckBlobWrites());
  VerifyNumBlobsRemoved(0);

  // Finalize both transactions.
  EXPECT_TRUE(transaction1->CommitPhaseTwo().ok());
  VerifyNumBlobsRemoved(0);

  EXPECT_TRUE(transaction2->CommitPhaseTwo().ok());
  VerifyNumBlobsRemoved(0);
}

TEST_P(LevelDbBackingStoreTestWithExternalObjects, ActiveBlobJournal) {
  BackingStore::Database db(*backing_store(),
                            BackingStore::DatabaseMetadata{u"name"});
  db.metadata().id = 1;
  auto transaction1 =
      db.CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                           blink::mojom::IDBTransactionMode::ReadWrite);
  transaction1->Begin(CreateDummyLock());
  EXPECT_TRUE(transaction1->PutRecord(1, key3_, value3_.Clone()).has_value());
  CommitTransactionPhaseOneAndVerify(*transaction1);

  EXPECT_TRUE(CheckBlobWrites());
  EXPECT_TRUE(transaction1->CommitPhaseTwo().ok());

  auto transaction2 =
      db.CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                           blink::mojom::IDBTransactionMode::ReadWrite);
  transaction2->Begin(CreateDummyLock());

  auto result = transaction2->GetRecord(1, key3_);
  EXPECT_TRUE(result.has_value());
  IndexedDBValue read_result_value = std::move(result.value());

  CommitTransactionAndVerify(std::move(transaction2));
  EXPECT_EQ(base::span(value3_.bits), base::span(read_result_value.bits));
  EXPECT_TRUE(CheckBlobInfoMatches(read_result_value.external_objects));
  EXPECT_TRUE(CheckBlobReadsMatchWrites(read_result_value.external_objects));
  for (const IndexedDBExternalObject& external_object :
       read_result_value.external_objects) {
    if (external_object.mark_used_callback()) {
      external_object.mark_used_callback().Run();
    }
  }

  auto transaction3 =
      db.CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                           blink::mojom::IDBTransactionMode::ReadWrite);
  transaction3->Begin(CreateDummyLock());
  EXPECT_TRUE(
      transaction3
          ->DeleteRange(1, IndexedDBKeyRange(key3_.Clone(), {}, false, false))
          .ok());
  CommitTransactionAndVerify(std::move(transaction3));
  VerifyNumBlobsRemoved(0);
  for (const IndexedDBExternalObject& external_object :
       read_result_value.external_objects) {
    if (external_object.release_callback()) {
      external_object.release_callback().Run();
    }
  }
  task_environment_.RunUntilIdle();

  if (TestType() != ExternalObjectTestType::kOnlyFileSystemAccessHandles) {
    EXPECT_TRUE(backing_store()->IsBlobCleanupPending());
    EXPECT_EQ(
        3, backing_store()->NumAggregatedJournalCleaningRequestsForTesting());
    backing_store()->SetNumAggregatedJournalCleaningRequestsForTesting(
        BackingStore::kMaxJournalCleanRequests - 1);
    backing_store()->StartJournalCleaningTimer();
    CheckFirstNBlobsRemoved(/*database_id=*/1, 3);
#if DCHECK_IS_ON()
    EXPECT_EQ(3, backing_store()->NumBlobFilesDeletedForTesting());
#endif
  }

  EXPECT_FALSE(backing_store()->IsBlobCleanupPending());
}

TEST_F(LevelDbBackingStoreTest, DatabaseIdsAreNonzeroAndIncreaseMonotonically) {
  auto db1 = backing_store()->CreateOrOpenDatabase(u"db1");
  ASSERT_TRUE(db1.has_value());
  EXPECT_GT(GetId(**db1), 0);

  auto db2 = backing_store()->CreateOrOpenDatabase(u"db2");
  ASSERT_TRUE(db2.has_value());
  EXPECT_GT(GetId(**db2), GetId(**db1));
}

// Make sure that using very high ( more than 32 bit ) values for
// database_id and object_store_id still work.
TEST_F(LevelDbBackingStoreTest, HighIds) {
  IndexedDBKey& key1 = key1_;
  IndexedDBKey& key2 = key2_;
  IndexedDBValue& value1 = value1_;

  const int64_t high_database_id = 1ULL << 35;
  const int64_t high_object_store_id = 1ULL << 39;
  // index_ids are capped at 32 bits for storage purposes.
  const int64_t high_index_id = 1ULL << 29;

  const int64_t invalid_high_index_id = 1ULL << 37;

  BackingStore::Database db(*backing_store(),
                            BackingStore::DatabaseMetadata{u"name"});
  db.metadata().id = high_database_id;

  const IndexedDBKey& index_key = key2;
  std::string index_key_raw;
  EncodeIDBKey(index_key, &index_key_raw);
  {
    auto txn1 =
        db.CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                             blink::mojom::IDBTransactionMode::ReadWrite);
    auto& transaction1 = *txn1;
    transaction1.Begin(CreateDummyLock());
    auto record =
        transaction1.PutRecord(high_object_store_id, key1, value1.Clone());
    EXPECT_TRUE(record.has_value());

    Status s = transaction1.PutIndexDataForRecord(
        high_object_store_id, invalid_high_index_id, index_key, *record);
    EXPECT_FALSE(s.ok());

    s = transaction1.PutIndexDataForRecord(high_object_store_id, high_index_id,
                                           index_key, *record);
    EXPECT_TRUE(s.ok());

    CommitTransactionAndVerify(std::move(txn1));
  }

  {
    auto txn2 =
        db.CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                             blink::mojom::IDBTransactionMode::ReadWrite);
    auto& transaction2 = *txn2;
    transaction2.Begin(CreateDummyLock());
    auto result = transaction2.GetRecord(high_object_store_id, key1);
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(base::span(value1.bits), base::span(result->bits));

    EXPECT_FALSE(transaction2
                     .GetFirstPrimaryKeyForIndexKey(
                         high_object_store_id, invalid_high_index_id, index_key)
                     .has_value());

    auto new_primary_key = transaction2.GetFirstPrimaryKeyForIndexKey(
        high_object_store_id, high_index_id, index_key);
    ASSERT_TRUE(new_primary_key.has_value());
    EXPECT_TRUE(new_primary_key->Equals(key1));

    CommitTransactionAndVerify(std::move(txn2));
  }
}

// Make sure that other invalid ids do not crash.
TEST_F(LevelDbBackingStoreTest, InvalidIds) {
  const IndexedDBKey& key = key1_;
  IndexedDBValue& value = value1_;

  // valid ids for use when testing invalid ids
  const int64_t database_id = 1;
  const int64_t object_store_id = 1;
  const int64_t index_id = kMinimumIndexId;
  // index_ids must be > kMinimumIndexId
  const int64_t invalid_low_index_id = 19;
  IndexedDBValue result_value;

  BackingStore::Database db(*backing_store(),
                            BackingStore::DatabaseMetadata{u"name"});
  db.metadata().id = database_id;
  auto txn =
      db.CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                           blink::mojom::IDBTransactionMode::ReadWrite);

  BackingStore::Transaction& transaction1 =
      *reinterpret_cast<BackingStore::Transaction*>(txn.get());
  transaction1.Begin(CreateDummyLock());

  db.metadata().id = database_id;
  EXPECT_FALSE(transaction1.PutRecord(KeyPrefix::kInvalidId, key, value.Clone())
                   .has_value());
  db.metadata().id = database_id;
  EXPECT_FALSE(transaction1.PutRecord(0, key, value.Clone()).has_value());
  db.metadata().id = KeyPrefix::kInvalidId;
  EXPECT_FALSE(
      transaction1.PutRecord(object_store_id, key, value.Clone()).has_value());
  db.metadata().id = 0;
  EXPECT_FALSE(
      transaction1.PutRecord(object_store_id, key, value.Clone()).has_value());

  db.metadata().id = database_id;
  auto result = transaction1.GetRecord(KeyPrefix::kInvalidId, key);
  EXPECT_FALSE(result.has_value());
  db.metadata().id = database_id;
  result = transaction1.GetRecord(0, key);
  EXPECT_FALSE(result.has_value());
  db.metadata().id = KeyPrefix::kInvalidId;
  result = transaction1.GetRecord(object_store_id, key);
  EXPECT_FALSE(result.has_value());
  db.metadata().id = 0;
  result = transaction1.GetRecord(object_store_id, key);
  EXPECT_FALSE(result.has_value());

  db.metadata().id = database_id;
  EXPECT_FALSE(transaction1
                   .GetFirstPrimaryKeyForIndexKey(object_store_id,
                                                  KeyPrefix::kInvalidId, key)
                   .has_value());
  EXPECT_FALSE(transaction1
                   .GetFirstPrimaryKeyForIndexKey(object_store_id,
                                                  invalid_low_index_id, key)
                   .has_value());
  EXPECT_FALSE(
      transaction1.GetFirstPrimaryKeyForIndexKey(object_store_id, 0, key)
          .has_value());

  db.metadata().id = KeyPrefix::kInvalidId;
  EXPECT_FALSE(
      transaction1.GetFirstPrimaryKeyForIndexKey(object_store_id, index_id, key)
          .has_value());
  db.metadata().id = database_id;
  EXPECT_FALSE(
      transaction1
          .GetFirstPrimaryKeyForIndexKey(KeyPrefix::kInvalidId, index_id, key)
          .has_value());
}

TEST_P(LevelDbBackingStoreTestForThirdPartyStoragePartitioning,
       ReadCorruptionInfoForOpaqueStorageKey) {
  storage::BucketLocator bucket_locator;
  bucket_locator.storage_key =
      blink::StorageKey::CreateFirstParty(url::Origin());
  bucket_locator.is_default = true;

  // No `path_base`.
  EXPECT_TRUE(
      indexed_db::ReadCorruptionInfo(base::FilePath(), bucket_locator).empty());
}

TEST_P(LevelDbBackingStoreTestForThirdPartyStoragePartitioning,
       ReadCorruptionInfoForFirstPartyStorageKey) {
  storage::BucketLocator bucket_locator;
  const base::FilePath path_base = temp_dir_.GetPath();
  bucket_locator.storage_key =
      blink::StorageKey::CreateFromStringForTesting("http://www.google.com/");
  bucket_locator.id = storage::BucketId::FromUnsafeValue(1);
  bucket_locator.is_default = true;
  ASSERT_FALSE(path_base.empty());

  // File not found.
  EXPECT_TRUE(
      indexed_db::ReadCorruptionInfo(path_base, bucket_locator).empty());

  const base::FilePath info_path =
      path_base.AppendASCII("http_www.google.com_0.indexeddb.leveldb")
          .AppendASCII("corruption_info.json");
  ASSERT_TRUE(CreateDirectory(info_path.DirName()));

  // Empty file.
  std::string dummy_data;
  ASSERT_TRUE(base::WriteFile(info_path, dummy_data));
  EXPECT_TRUE(
      indexed_db::ReadCorruptionInfo(path_base, bucket_locator).empty());
  EXPECT_FALSE(PathExists(info_path));

  // File size > 4 KB.
  dummy_data.resize(5000, 'c');
  ASSERT_TRUE(base::WriteFile(info_path, dummy_data));
  EXPECT_TRUE(
      indexed_db::ReadCorruptionInfo(path_base, bucket_locator).empty());
  EXPECT_FALSE(PathExists(info_path));

  // Random string.
  ASSERT_TRUE(base::WriteFile(info_path, "foo bar"));
  EXPECT_TRUE(
      indexed_db::ReadCorruptionInfo(path_base, bucket_locator).empty());
  EXPECT_FALSE(PathExists(info_path));

  // Not a dictionary.
  ASSERT_TRUE(base::WriteFile(info_path, "[]"));
  EXPECT_TRUE(
      indexed_db::ReadCorruptionInfo(path_base, bucket_locator).empty());
  EXPECT_FALSE(PathExists(info_path));

  // Empty dictionary.
  ASSERT_TRUE(base::WriteFile(info_path, "{}"));
  EXPECT_TRUE(
      indexed_db::ReadCorruptionInfo(path_base, bucket_locator).empty());
  EXPECT_FALSE(PathExists(info_path));

  // Dictionary, no message key.
  ASSERT_TRUE(base::WriteFile(info_path, "{\"foo\":\"bar\"}"));
  EXPECT_TRUE(
      indexed_db::ReadCorruptionInfo(path_base, bucket_locator).empty());
  EXPECT_FALSE(PathExists(info_path));

  // Dictionary, message key.
  ASSERT_TRUE(base::WriteFile(info_path, "{\"message\":\"bar\"}"));
  std::string message =
      indexed_db::ReadCorruptionInfo(path_base, bucket_locator);
  EXPECT_FALSE(message.empty());
  EXPECT_FALSE(PathExists(info_path));
  EXPECT_EQ("bar", message);

  // Dictionary, message key and more.
  ASSERT_TRUE(base::WriteFile(info_path, "{\"message\":\"foo\",\"bar\":5}"));
  message = indexed_db::ReadCorruptionInfo(path_base, bucket_locator);
  EXPECT_FALSE(message.empty());
  EXPECT_FALSE(PathExists(info_path));
  EXPECT_EQ("foo", message);
}

TEST_P(LevelDbBackingStoreTestForThirdPartyStoragePartitioning,
       ReadCorruptionInfoForThirdPartyStorageKey) {
  storage::BucketLocator bucket_locator;
  bucket_locator.storage_key = blink::StorageKey::Create(
      url::Origin::Create(GURL("http://www.google.com/")),
      net::SchemefulSite(GURL("http://www.youtube.com/")),
      blink::mojom::AncestorChainBit::kCrossSite);
  bucket_locator.id = storage::BucketId::FromUnsafeValue(1);
  bucket_locator.is_default = true;
  const base::FilePath path_base = temp_dir_.GetPath();
  ASSERT_FALSE(path_base.empty());

  // File not found.
  EXPECT_TRUE(
      indexed_db::ReadCorruptionInfo(path_base, bucket_locator).empty());

  base::FilePath info_path =
      path_base.AppendASCII("http_www.google.com_0.indexeddb.leveldb")
          .AppendASCII("corruption_info.json");
  if (IsThirdPartyStoragePartitioningEnabled()) {
    info_path = path_base.AppendASCII("indexeddb.leveldb")
                    .AppendASCII("corruption_info.json");
  }
  ASSERT_TRUE(CreateDirectory(info_path.DirName()));

  // Empty file.
  std::string dummy_data;
  ASSERT_TRUE(base::WriteFile(info_path, dummy_data));
  EXPECT_TRUE(
      indexed_db::ReadCorruptionInfo(path_base, bucket_locator).empty());
  EXPECT_FALSE(PathExists(info_path));

  // File size > 4 KB.
  dummy_data.resize(5000, 'c');
  ASSERT_TRUE(base::WriteFile(info_path, dummy_data));
  EXPECT_TRUE(
      indexed_db::ReadCorruptionInfo(path_base, bucket_locator).empty());
  EXPECT_FALSE(PathExists(info_path));

  // Random string.
  ASSERT_TRUE(base::WriteFile(info_path, "foo bar"));
  EXPECT_TRUE(
      indexed_db::ReadCorruptionInfo(path_base, bucket_locator).empty());
  EXPECT_FALSE(PathExists(info_path));

  // Not a dictionary.
  ASSERT_TRUE(base::WriteFile(info_path, "[]"));
  EXPECT_TRUE(
      indexed_db::ReadCorruptionInfo(path_base, bucket_locator).empty());
  EXPECT_FALSE(PathExists(info_path));

  // Empty dictionary.
  ASSERT_TRUE(base::WriteFile(info_path, "{}"));
  EXPECT_TRUE(
      indexed_db::ReadCorruptionInfo(path_base, bucket_locator).empty());
  EXPECT_FALSE(PathExists(info_path));

  // Dictionary, no message key.
  ASSERT_TRUE(base::WriteFile(info_path, "{\"foo\":\"bar\"}"));
  EXPECT_TRUE(
      indexed_db::ReadCorruptionInfo(path_base, bucket_locator).empty());
  EXPECT_FALSE(PathExists(info_path));

  // Dictionary, message key.
  ASSERT_TRUE(base::WriteFile(info_path, "{\"message\":\"bar\"}"));
  std::string message =
      indexed_db::ReadCorruptionInfo(path_base, bucket_locator);
  EXPECT_FALSE(message.empty());
  EXPECT_FALSE(PathExists(info_path));
  EXPECT_EQ("bar", message);

  // Dictionary, message key and more.
  ASSERT_TRUE(base::WriteFile(info_path, "{\"message\":\"foo\",\"bar\":5}"));
  message = indexed_db::ReadCorruptionInfo(path_base, bucket_locator);
  EXPECT_FALSE(message.empty());
  EXPECT_FALSE(PathExists(info_path));
  EXPECT_EQ("foo", message);
}
namespace {

// v3 Blob Data is encoded as a series of:
//   { is_file [bool], blob_number [int64_t as varInt],
//     type [string-with-length, may be empty],
//     (for Blobs only) size [int64_t as varInt]
//     (for Files only) fileName [string-with-length]
//   }
// There is no length field; just read until you run out of data.
std::string EncodeV3BlobInfos(
    const std::vector<IndexedDBExternalObject>& blob_info) {
  std::string ret;
  for (const auto& info : blob_info) {
    DCHECK(info.object_type() == IndexedDBExternalObject::ObjectType::kFile ||
           info.object_type() == IndexedDBExternalObject::ObjectType::kBlob);
    bool is_file =
        info.object_type() == IndexedDBExternalObject::ObjectType::kFile;
    EncodeBool(is_file, &ret);
    EncodeVarInt(info.blob_number(), &ret);
    EncodeStringWithLength(info.type(), &ret);
    if (is_file) {
      EncodeStringWithLength(info.file_name(), &ret);
    } else {
      EncodeVarInt(info.size(), &ret);
    }
  }
  return ret;
}

int64_t GetTotalBlobSize(BackingStore* backing_store,
                         int64_t database_id,
                         MockBlobStorageContext* blob_context) {
  int64_t space_used = 0;
  for (const MockBlobStorageContext::BlobWrite& write :
       blob_context->writes()) {
    space_used += base::GetFileSize(backing_store->GetBlobFileName(
                                        database_id, write.GetBlobNumber()))
                      .value_or(0);
  }
  return space_used;
}

}  // namespace

// This test ensures that the rollback process correctly handles blob cleanup
// in abort scenarios, specifically verifying that blob writes are rolled back
// and no orphaned blobs are left on disk after an abort.
// For more details, refer to https://crbug.com/41460842
TEST_P(LevelDbBackingStoreTestWithExternalObjects, RollbackClearsDiskSpace) {
  // Enable writing files to disk for the blob context.
  blob_context_->SetWriteFilesToDisk(true);

  constexpr int64_t kDatabaseId = 1;
  // Ensure no disk space is used initially.
  int64_t initial_disk_space =
      GetTotalBlobSize(backing_store(), kDatabaseId, blob_context_.get());
  ASSERT_EQ(initial_disk_space, 0);

  // The initial transaction is necessary to establish a baseline blob on disk.
  // This ensures that the rollback process only affects the blobs inserted in
  // the second transaction, allowing us to verify that the rollback correctly
  // handles blob cleanup without impacting pre-existing blobs.
  BackingStore::Database db(*backing_store(),
                            BackingStore::DatabaseMetadata{u"name"});
  db.metadata().id = kDatabaseId;
  auto it =
      db.CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                           blink::mojom::IDBTransactionMode::ReadWrite);
  auto& initial_transaction = *it;
  initial_transaction.Begin(CreateDummyLock());

  // Insert an initial blob.
  std::string initial_blob_name = "initial_blob";
  IndexedDBExternalObject initial_blob = CreateBlobInfo(
      base::UTF8ToUTF16(initial_blob_name), std::string('a', 100));
  IndexedDBValue initial_value("initial_value", {initial_blob});
  IndexedDBKey initial_key(u"initial_key");
  EXPECT_TRUE(initial_transaction
                  .PutRecord(/*object_store_id=*/1, initial_key,
                             std::move(initial_value))
                  .has_value());

  // Commit the initial transaction (Phase 1 and Phase 2).
  CommitTransactionAndVerify(std::move(it));

  // Track the path of the initially written blob.
  ASSERT_GT(blob_context_->writes().size(), 0u);
  base::FilePath initial_blob_path = backing_store()->GetBlobFileName(
      kDatabaseId, blob_context_->writes()[0].GetBlobNumber());

  // Ensure disk space is used after committing the initial transaction.
  int64_t disk_space_after_committed_transaction =
      GetTotalBlobSize(backing_store(), kDatabaseId, blob_context_.get());
  ASSERT_GT(disk_space_after_committed_transaction, 0);

  // Start a new transaction for the test scenario (rollback).
  auto txn =
      db.CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                           blink::mojom::IDBTransactionMode::ReadWrite);
  auto& transaction = *txn;
  transaction.Begin(CreateDummyLock());

  // Prepare test data for second transaction.
  IndexedDBKey key(u"key0");
  std::string name = "name0";
  IndexedDBExternalObject test_blob =
      CreateBlobInfo(base::UTF8ToUTF16(name), std::string('a', 100));
  IndexedDBValue value = IndexedDBValue("value0", {test_blob});

  // Insert additional blob that will be rolled back.
  EXPECT_TRUE(
      transaction.PutRecord(/*object_store_id=*/1, key, std::move(value))
          .has_value());

  // Simulate commit phase 1 to ensure that the blob is written to disk.
  CommitTransactionPhaseOneAndVerify(transaction);

  // Verify that disk space has increased after commit phase 1.
  int64_t disk_space_after_commit_phase_one =
      GetTotalBlobSize(backing_store(), kDatabaseId, blob_context_.get());
  ASSERT_GT(disk_space_after_commit_phase_one,
            disk_space_after_committed_transaction);

  // Set the condition to trigger immediate journal cleaning.
  backing_store()->SetNumAggregatedJournalCleaningRequestsForTesting(
      BackingStore::kMaxJournalCleanRequests - 1);

  // Introduce the rollback: Simulate a failure or abort in the transaction.
  transaction.Rollback();

  // Wait for the cleanup process to complete.
  base::RunLoop cleanup_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, cleanup_loop.QuitClosure());
  cleanup_loop.Run();

  // Verify that the number of writes is as expected.
  EXPECT_EQ(blob_context_->writes().size(), 2u);
  // After the rollback, verify that the blobs inserted in the transaction are
  // cleaned up.
  for (const MockBlobStorageContext::BlobWrite& write :
       blob_context_->writes()) {
    base::FilePath blob_path =
        backing_store()->GetBlobFileName(kDatabaseId, write.GetBlobNumber());
    if (blob_path == initial_blob_path) {
      // Ensure initial blob still exists.
      EXPECT_TRUE(base::PathExists(blob_path));
    } else {
      // Ensure rolled-back blobs are deleted.
      EXPECT_FALSE(base::PathExists(blob_path));
    }
  }

  // Finally, verify that the disk space is back to its original state after the
  // rollback.
  int64_t disk_space_after_rollback =
      GetTotalBlobSize(backing_store(), kDatabaseId, blob_context_.get());
  ASSERT_EQ(disk_space_after_committed_transaction, disk_space_after_rollback);
}

TEST_F(LevelDbBackingStoreTestWithBlobs, SchemaUpgradeV3ToV4) {
  const int64_t object_store_id = 99;

  const std::u16string database_name(u"db1");
  const int64_t version = 9;

  const std::u16string object_store_name(u"object_store1");
  const bool auto_increment = true;
  const IndexedDBKeyPath object_store_key_path(u"object_store_key");

  auto db = backing_store()->CreateOrOpenDatabase(database_name);
  ASSERT_TRUE(db.has_value());
  const int64_t database_id = GetId(**db);
  EXPECT_GT(database_id, 0);
  UpdateDatabaseVersion(**db, version);
  {
    auto txn = (*db)->CreateTransaction(
        blink::mojom::IDBTransactionDurability::Relaxed,
        blink::mojom::IDBTransactionMode::VersionChange);
    auto& transaction = *txn;
    transaction.Begin(CreateDummyLock());

    Status s =
        transaction.CreateObjectStore(object_store_id, object_store_name,
                                      object_store_key_path, auto_increment);
    EXPECT_TRUE(s.ok());

    const IndexedDBObjectStoreMetadata& object_store =
        (*db)->GetMetadata().object_stores.find(object_store_id)->second;
    EXPECT_EQ(object_store.id, object_store_id);

    CommitTransactionAndVerify(std::move(txn));
  }
  task_environment_.RunUntilIdle();

  // Initiate transaction1 - writing blobs.
  auto transaction1 =
      (*db)->CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                               blink::mojom::IDBTransactionMode::ReadWrite);
  transaction1->Begin(CreateDummyLock());
  EXPECT_TRUE(transaction1->PutRecord(object_store_id, key3_, value3_.Clone())
                  .has_value());
  CommitTransactionPhaseOneAndVerify(*transaction1);

  // Finish up transaction1, verifying blob writes.
  EXPECT_TRUE(CheckBlobWrites());
  ASSERT_TRUE(transaction1->CommitPhaseTwo().ok());
  transaction1.reset();

  task_environment_.RunUntilIdle();

  // Change entries to be v3, and change the schema to be v3.
  std::unique_ptr<LevelDBWriteBatch> write_batch = LevelDBWriteBatch::Create();
  const std::string schema_version_key = SchemaVersionKey::Encode();
  ASSERT_TRUE(
      indexed_db::PutInt(write_batch.get(), schema_version_key, 3).ok());
  const std::string object_store_data_key =
      ObjectStoreDataKey::Encode(database_id, object_store_id, key3_);
  std::string_view leveldb_key_piece(object_store_data_key);
  BlobEntryKey blob_entry_key;
  ASSERT_TRUE(BlobEntryKey::FromObjectStoreDataKey(&leveldb_key_piece,
                                                   &blob_entry_key));
  ASSERT_EQ(blob_context_->writes().size(), 3u);
  auto& writes = blob_context_->writes();
  external_objects()[0].set_blob_number(writes[0].GetBlobNumber());
  external_objects()[1].set_blob_number(writes[1].GetBlobNumber());
  external_objects()[2].set_blob_number(writes[2].GetBlobNumber());
  std::string v3_blob_data = EncodeV3BlobInfos(external_objects());
  write_batch->Put(std::string_view(blob_entry_key.Encode()),
                   std::string_view(v3_blob_data));
  ASSERT_TRUE(backing_store()->db()->Write(write_batch.get()).ok());

  // The migration code uses the physical files on disk, so those need to be
  // written with the correct size & timestamp.
  base::FilePath file1_path =
      backing_store()->GetBlobFileName(database_id, writes[1].GetBlobNumber());
  base::FilePath file2_path =
      backing_store()->GetBlobFileName(database_id, writes[2].GetBlobNumber());
  ASSERT_TRUE(CreateDirectory(file1_path.DirName()));
  ASSERT_TRUE(CreateDirectory(file2_path.DirName()));
  base::File file1(file1_path,
                   base::File::FLAG_WRITE | base::File::FLAG_CREATE_ALWAYS);
  ASSERT_TRUE(file1.IsValid());
  ASSERT_TRUE(
      file1.WriteAtCurrentPosAndCheck(base::as_byte_span(kBlobFileData1)));
  ASSERT_TRUE(file1.SetTimes(external_objects()[1].last_modified(),
                             external_objects()[1].last_modified()));
  file1.Close();

  base::File file2(file2_path,
                   base::File::FLAG_WRITE | base::File::FLAG_CREATE_ALWAYS);
  ASSERT_TRUE(file2.IsValid());
  ASSERT_TRUE(
      file2.WriteAtCurrentPosAndCheck(base::as_byte_span(kBlobFileData2)));
  ASSERT_TRUE(file2.SetTimes(external_objects()[2].last_modified(),
                             external_objects()[2].last_modified()));
  file2.Close();

  db->reset();
  DestroyFactoryAndBackingStore();
  CreateFactoryAndBackingStore();

  // There should be no corruption.
  ASSERT_TRUE(data_loss_info_.status == blink::mojom::IDBDataLoss::None);

  // Re-open the database.
  db = backing_store()->CreateOrOpenDatabase(database_name);
  ASSERT_TRUE(db.has_value());
  EXPECT_EQ(GetId(**db), database_id);
  EXPECT_EQ((*db)->GetMetadata().version, version);

  // Initiate transaction2, reading blobs.
  auto txn2 =
      (*db)->CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                               blink::mojom::IDBTransactionMode::ReadWrite);
  auto& transaction2 = *txn2;
  transaction2.Begin(CreateDummyLock());
  auto result = transaction2.GetRecord(object_store_id, key3_);
  ASSERT_TRUE(result.has_value());
  IndexedDBValue result_value = std::move(result.value());

  // Finish up transaction2, verifying blob reads.
  CommitTransactionAndVerify(std::move(txn2));
  EXPECT_EQ(base::span(value3_.bits), base::span(result_value.bits));
  EXPECT_TRUE(CheckBlobInfoMatches(result_value.external_objects));
}

TEST_F(LevelDbBackingStoreTestWithBlobs, SchemaUpgradeV4ToV5) {
  const int64_t object_store_id = 99;

  const std::u16string database_name(u"db1");
  const int64_t version = 9;

  const std::u16string object_store_name(u"object_store1");
  const bool auto_increment = true;
  const IndexedDBKeyPath object_store_key_path(u"object_store_key");

  // Add an empty blob here to test with.  Empty blobs are not written
  // to disk, so it's important to verify that a database with empty blobs
  // should be considered still valid.
  external_objects().push_back(
      CreateFileInfo(u"empty blob", u"file type", base::Time::Now(), ""));
  // The V5 migration checks files on disk, so make sure our fake blob
  // context writes something there to check.
  blob_context_->SetWriteFilesToDisk(true);

  auto db = backing_store()->CreateOrOpenDatabase(database_name);
  EXPECT_TRUE(db.has_value());
  const int64_t database_id = GetId(**db);
  EXPECT_GT(database_id, 0);
  UpdateDatabaseVersion(**db, version);
  {
    auto txn = (*db)->CreateTransaction(
        blink::mojom::IDBTransactionDurability::Relaxed,
        blink::mojom::IDBTransactionMode::VersionChange);
    auto& transaction = *txn;
    transaction.Begin(CreateDummyLock());

    Status s =
        transaction.CreateObjectStore(object_store_id, object_store_name,
                                      object_store_key_path, auto_increment);
    EXPECT_TRUE(s.ok());

    const IndexedDBObjectStoreMetadata& object_store =
        (*db)->GetMetadata().object_stores.find(object_store_id)->second;
    EXPECT_EQ(object_store.id, object_store_id);

    CommitTransactionAndVerify(std::move(txn));
  }
  task_environment_.RunUntilIdle();

  // Initiate transaction - writing blobs.
  auto transaction =
      (*db)->CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                               blink::mojom::IDBTransactionMode::ReadWrite);
  transaction->Begin(CreateDummyLock());

  IndexedDBKey key(u"key");
  IndexedDBValue value = IndexedDBValue("value3", external_objects());

  EXPECT_TRUE(transaction->PutRecord(object_store_id, key, std::move(value))
                  .has_value());
  CommitTransactionPhaseOneAndVerify(*transaction);

  // Finish up transaction, verifying blob writes.
  EXPECT_TRUE(CheckBlobWrites());
  ASSERT_TRUE(transaction->CommitPhaseTwo().ok());
  transaction.reset();

  task_environment_.RunUntilIdle();
  ASSERT_EQ(blob_context_->writes().size(), 3u);

  // Verify V4 to V5 conversion with all blobs intact has no data loss.
  {
    // Change the schema to be v4.
    const int64_t old_version = 4;
    std::unique_ptr<LevelDBWriteBatch> write_batch =
        LevelDBWriteBatch::Create();
    const std::string schema_version_key = SchemaVersionKey::Encode();
    ASSERT_TRUE(
        indexed_db::PutInt(write_batch.get(), schema_version_key, old_version)
            .ok());
    ASSERT_TRUE(backing_store()->db()->Write(write_batch.get()).ok());

    DestroyFactoryAndBackingStore();
    CreateFactoryAndBackingStore();

    // There should be no corruption here.
    ASSERT_EQ(data_loss_info_.status, blink::mojom::IDBDataLoss::None);
  }

  // Verify V4 to V5 conversion with missing blobs has data loss.
  {
    // Change the schema to be v4.
    const int64_t old_version = 4;
    std::unique_ptr<LevelDBWriteBatch> write_batch =
        LevelDBWriteBatch::Create();
    const std::string schema_version_key = SchemaVersionKey::Encode();
    ASSERT_TRUE(
        indexed_db::PutInt(write_batch.get(), schema_version_key, old_version)
            .ok());
    ASSERT_TRUE(backing_store()->db()->Write(write_batch.get()).ok());

    // Pick a blob we wrote arbitrarily and delete it.
    auto path = backing_store()->GetBlobFileName(
        database_id, blob_context_->writes()[1].GetBlobNumber());
    base::DeleteFile(path);

    DestroyFactoryAndBackingStore();
    CreateFactoryAndBackingStore();

    // This should be corrupted.
    ASSERT_NE(data_loss_info_.status, blink::mojom::IDBDataLoss::None);
    DestroyFactoryAndBackingStore();
  }
}

// Regression test for crbug.com/590240333: verifies that a delayed
// WriteBlobToFile() from a rolled-back and force-closed store cannot overwrite
// a fresh blob committed at the same deterministic path in a recreated store.
TEST_F(LevelDbBackingStoreTestWithBlobs,
       LateStaleBlobWriteCannotOverwriteRecreatedStore) {
  constexpr std::string_view kStalePayload = "stale_delayed_payload";
  constexpr std::string_view kFreshPayload = "fresh_recreated_value";

  auto db1 = backing_store()->CreateOrOpenDatabase(u"db");
  ASSERT_TRUE(db1.has_value());
  const int64_t db1_id = GetId(**db1);
  const base::FilePath target_blob_path = backing_store()->GetBlobFileName(
      db1_id, DatabaseMetaDataKey::kBlobNumberGeneratorInitialNumber);

  blob_context_->SetDelayWrites(true);
  auto txn1 =
      (*db1)->CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                                blink::mojom::IDBTransactionMode::ReadWrite);
  txn1->Begin(CreateDummyLock());
  ASSERT_TRUE(
      txn1->PutRecord(1, key1_,
                      IndexedDBValue(
                          "v1", {CreateBlobInfo(u"text/plain", kStalePayload)}))
          .has_value());
  bool stale_callback_called = false;
  auto phase1 = txn1->CommitPhaseOne(
      base::BindLambdaForTesting([&](Status) { stale_callback_called = true; }),
      base::DoNothing());
  ASSERT_TRUE(phase1.has_value() && *phase1);
  FlushBlobStorageContextForTesting();
  ASSERT_EQ(blob_context_->writes().size(), 1u);

  // Roll back and force-close/delete the first store while the write is still
  // paused in BlobStorageContext.
  txn1->Rollback();
  txn1.reset();
  db1->reset();
  backing_store_ = nullptr;
  bucket_context_->ForceClose(/*doom=*/true);
  DestroyFactoryAndBackingStore();
  EXPECT_FALSE(stale_callback_called);

  // Recreate the store in the same directory and commit a fresh blob, reusing
  // the same on-disk blob path.
  blob_context_->SetDelayWrites(false);
  CreateFactoryAndBackingStore();
  auto db2 = backing_store()->CreateOrOpenDatabase(u"db");
  ASSERT_TRUE(db2.has_value());
  ASSERT_EQ(GetId(**db2), db1_id);
  {
    auto txn2 = (*db2)->CreateTransaction(
        blink::mojom::IDBTransactionDurability::Relaxed,
        blink::mojom::IDBTransactionMode::ReadWrite);
    txn2->Begin(CreateDummyLock());
    ASSERT_TRUE(
        txn2->PutRecord(1, key1_,
                        IndexedDBValue("v2", {CreateBlobInfo(u"text/plain",
                                                             kFreshPayload)}))
            .has_value());
    CommitTransactionAndVerify(std::move(txn2));
  }
  ASSERT_TRUE(base::PathExists(target_blob_path));

  // Complete the stale delayed write and verify the recreated store's blob
  // file retains its fresh contents.
  blob_context_->RunDelayedWrites();

  std::string actual_contents;
  ASSERT_TRUE(base::ReadFileToString(target_blob_path, &actual_contents));
  EXPECT_EQ(actual_contents, kFreshPayload);
}

TEST_F(LevelDbBackingStoreTestWithBlobs,
       LateBlobWriteCallbackAfterRollbackCleansUpStagingFile) {
  auto db = backing_store()->CreateOrOpenDatabase(u"db");
  ASSERT_TRUE(db.has_value());
  const int64_t db_id = GetId(**db);
  const base::FilePath final_path = backing_store()->GetBlobFileName(
      db_id, DatabaseMetaDataKey::kBlobNumberGeneratorInitialNumber);

  blob_context_->SetDelayWrites(true);
  auto txn =
      (*db)->CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                               blink::mojom::IDBTransactionMode::ReadWrite);
  txn->Begin(CreateDummyLock());
  ASSERT_TRUE(
      txn->PutRecord(1, key1_,
                     IndexedDBValue(
                         "v", {CreateBlobInfo(u"text/plain", "rolled_back")}))
          .has_value());
  bool callback_called = false;
  auto phase1 = txn->CommitPhaseOne(
      base::BindLambdaForTesting([&](Status) { callback_called = true; }),
      base::DoNothing());
  ASSERT_TRUE(phase1.has_value() && *phase1);
  FlushBlobStorageContextForTesting();
  ASSERT_EQ(blob_context_->writes().size(), 1u);

  const base::FilePath staging_path = blob_context_->writes()[0].path;
  EXPECT_NE(staging_path, final_path);

  txn->Rollback();
  EXPECT_FALSE(base::PathExists(staging_path.DirName()));

  // Simulate the staging directory surviving rollback (e.g., open handle on
  // Windows) so the delayed WriteBlobToFile completes with kSuccess on the
  // still-live BucketContext. The late callback must not move the file to
  // `final_path` and must clean up the staged file and empty directory.
  ASSERT_TRUE(base::CreateDirectory(staging_path.DirName()));
  blob_context_->RunDelayedWrites();
  FlushBlobStorageContextForTesting();

  EXPECT_FALSE(callback_called);
  EXPECT_FALSE(base::PathExists(final_path));
  EXPECT_FALSE(base::PathExists(staging_path));
  EXPECT_FALSE(base::PathExists(staging_path.DirName()));
}

TEST_F(LevelDbBackingStoreTestWithBlobs,
       InitializeSweepsLeftoverStagingDirectory) {
  auto db = backing_store()->CreateOrOpenDatabase(u"db");
  ASSERT_TRUE(db.has_value());
  const int64_t db_id = GetId(**db);
  {
    auto txn = (*db)->CreateTransaction(
        blink::mojom::IDBTransactionDurability::Relaxed,
        blink::mojom::IDBTransactionMode::ReadWrite);
    txn->Begin(CreateDummyLock());
    ASSERT_TRUE(txn->PutRecord(1, key1_, value1_.Clone()).has_value());
    CommitTransactionAndVerify(std::move(txn));
  }
  const base::FilePath blob_root =
      backing_store()
          ->GetBlobFileName(
              db_id, DatabaseMetaDataKey::kBlobNumberGeneratorInitialNumber)
          .DirName()
          .DirName()
          .DirName();
  const base::FilePath stale_staging_dir =
      blob_root.Append(FILE_PATH_LITERAL("t"))
          .Append(FILE_PATH_LITERAL("0123456789abcdef"));
  const base::FilePath stale_file =
      stale_staging_dir.Append(FILE_PATH_LITERAL("1"));
  ASSERT_TRUE(base::CreateDirectory(stale_staging_dir));
  ASSERT_TRUE(base::WriteFile(stale_file, "leftover"));

  db->reset();
  DestroyFactoryAndBackingStore();
  CreateFactoryAndBackingStore();

  EXPECT_FALSE(base::PathExists(stale_file));
  EXPECT_FALSE(base::PathExists(stale_staging_dir.DirName()));
}

TEST_F(LevelDbBackingStoreTestWithBlobs,
       BlobWriteSkipsNonContiguousAndRefusesToOverwriteExistingFiles) {
  auto db = backing_store()->CreateOrOpenDatabase(u"db");
  ASSERT_TRUE(db.has_value());
  const int64_t db_id = GetId(**db);
  const int64_t initial_blob_number =
      DatabaseMetaDataKey::kBlobNumberGeneratorInitialNumber;

  // Part 1: Pre-populate a non-contiguous blob number (`initial + 1`) and
  // verify HandleBlobPreTransaction skips it when writing multiple blobs.
  constexpr std::string_view kOrphanContents = "preexisting_orphan_blob";
  constexpr std::string_view kBlob1Contents = "first_new_blob_data";
  constexpr std::string_view kBlob2Contents = "second_new_blob_data";
  const base::FilePath orphan_path =
      backing_store()->GetBlobFileName(db_id, initial_blob_number + 1);
  ASSERT_TRUE(base::CreateDirectory(orphan_path.DirName()));
  ASSERT_TRUE(base::WriteFile(orphan_path, kOrphanContents));

  {
    auto txn = (*db)->CreateTransaction(
        blink::mojom::IDBTransactionDurability::Relaxed,
        blink::mojom::IDBTransactionMode::ReadWrite);
    txn->Begin(CreateDummyLock());
    IndexedDBValue value("multi_blob",
                         {CreateBlobInfo(u"text/plain", kBlob1Contents),
                          CreateBlobInfo(u"text/plain", kBlob2Contents)});
    ASSERT_TRUE(txn->PutRecord(1, key1_, std::move(value)).has_value());
    CommitTransactionAndVerify(std::move(txn));
  }

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(orphan_path, &contents));
  EXPECT_EQ(contents, kOrphanContents);
  ASSERT_TRUE(base::ReadFileToString(
      backing_store()->GetBlobFileName(db_id, initial_blob_number), &contents));
  EXPECT_EQ(contents, kBlob1Contents);
  ASSERT_TRUE(base::ReadFileToString(
      backing_store()->GetBlobFileName(db_id, initial_blob_number + 2),
      &contents));
  EXPECT_EQ(contents, kBlob2Contents);

  // Part 2: If a file appears at the target blob path while WriteBlobToFile()
  // is in flight, moving the staged file must fail without overwriting the
  // existing file, and Rollback() cleans up the staging directory.
  constexpr std::string_view kExistingContents = "existing_target_data";
  const base::FilePath colliding_path =
      backing_store()->GetBlobFileName(db_id, initial_blob_number + 3);
  auto txn =
      (*db)->CreateTransaction(blink::mojom::IDBTransactionDurability::Relaxed,
                               blink::mojom::IDBTransactionMode::ReadWrite);
  txn->Begin(CreateDummyLock());
  ASSERT_TRUE(
      txn->PutRecord(1, key2_,
                     IndexedDBValue(
                         "v", {CreateBlobInfo(u"text/plain", "incoming_data")}))
          .has_value());

  base::RunLoop complete_loop;
  Status write_status = Status::OK();
  auto phase1 = txn->CommitPhaseOne(base::BindLambdaForTesting([&](Status s) {
                                      write_status = s;
                                      complete_loop.Quit();
                                    }),
                                    base::DoNothing());
  ASSERT_TRUE(phase1.has_value() && *phase1);

  ASSERT_TRUE(base::CreateDirectory(colliding_path.DirName()));
  ASSERT_TRUE(base::WriteFile(colliding_path, kExistingContents));
  complete_loop.Run();

  EXPECT_FALSE(write_status.ok());
  ASSERT_TRUE(base::ReadFileToString(colliding_path, &contents));
  EXPECT_EQ(contents, kExistingContents);
  const base::FilePath staging_dir =
      blob_context_->writes().back().path.DirName();
  txn->Rollback();
  EXPECT_FALSE(base::PathExists(staging_dir));
}

TEST_F(LevelDbBackingStoreTest, TombstoneSweeperTiming) {
  // Open a connection.
  EXPECT_FALSE(backing_store()->ShouldRunTombstoneSweeper());

  // Move the clock to run the tasks in the next close sequence.
  task_environment_.FastForwardBy(kMaxGlobalSweepDelay);

  EXPECT_TRUE(backing_store()->ShouldRunTombstoneSweeper());

  // Move clock forward to trigger next sweep, but storage key has longer
  // sweep minimum, so no tasks should execute.
  task_environment_.FastForwardBy(kMaxGlobalSweepDelay);

  EXPECT_FALSE(backing_store()->ShouldRunTombstoneSweeper());

  //  Finally, move the clock forward so the storage key should allow a sweep.
  task_environment_.FastForwardBy(kMaxBucketSweepDelay);

  EXPECT_TRUE(backing_store()->ShouldRunTombstoneSweeper());
}

TEST_F(LevelDbBackingStoreTest, CompactionTaskTiming) {
  EXPECT_FALSE(backing_store()->ShouldRunCompaction());

  // Move the clock to run the tasks in the next close sequence.
  task_environment_.FastForwardBy(kMaxGlobalCompactionDelay);

  EXPECT_TRUE(backing_store()->ShouldRunCompaction());

  // Move clock forward to trigger next compaction, but storage key has longer
  // compaction minimum, so no tasks should execute.
  task_environment_.FastForwardBy(kMaxGlobalCompactionDelay);

  EXPECT_FALSE(backing_store()->ShouldRunCompaction());

  // Finally, move the clock forward so the storage key should allow a
  // compaction.
  task_environment_.FastForwardBy(kMaxBucketCompactionDelay);

  EXPECT_TRUE(backing_store()->ShouldRunCompaction());
}

}  // namespace content::indexed_db::level_db
