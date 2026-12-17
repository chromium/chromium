// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/internal/common/download_db_cache.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "components/download/database/download_db.h"
#include "components/download/database/download_db_conversions.h"
#include "components/download/database/download_db_entry.h"
#include "components/download/database/download_db_impl.h"
#include "components/download/database/in_progress/download_entry.h"
#include "components/download/database/in_progress/in_progress_info.h"
#include "components/download/public/common/download_danger_type.h"
#include "components/download/public/common/download_interrupt_reasons.h"
#include "components/download/public/common/download_item_impl.h"
#include "components/download/public/common/download_target_info.h"
#include "components/download/public/common/download_utils.h"
#include "components/download/public/common/in_progress_download_manager.h"
#include "components/download/public/common/mock_download_item.h"
#include "components/leveldb_proto/public/proto_database.h"
#include "components/leveldb_proto/public/proto_database_provider.h"
#include "components/leveldb_proto/testing/fake_db.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

using testing::_;
using testing::Return;
using testing::ReturnRefOfCopy;

namespace download {

namespace {

DownloadDBEntry CreateDownloadDBEntry() {
  DownloadDBEntry entry;
  DownloadInfo download_info;
  download_info.in_progress_info = InProgressInfo();
  download_info.guid = base::Uuid::GenerateRandomV4().AsLowercaseString();
  static int id = 0;
  download_info.id = ++id;
  download_info.in_progress_info->hash = "abc";
  entry.download_info = download_info;
  return entry;
}

std::string GetKey(const std::string& guid) {
  return DownloadNamespaceToString(
             DownloadNamespace::NAMESPACE_BROWSER_DOWNLOAD) +
         "," + guid;
}

// Clean up an in-progress entry that's loaded from the download DB, since
// newly loaded entries should be in an interrupted state.
void CleanUpInProgressEntry(DownloadDBEntry* entry) {
  entry->download_info->in_progress_info->state = DownloadItem::INTERRUPTED;
  entry->download_info->in_progress_info->interrupt_reason =
      DOWNLOAD_INTERRUPT_REASON_CRASH;
  entry->download_info->in_progress_info->hash = std::string();
}

// Unlike FakeDB, a failed write does not change the stored entries. Operations
// are applied in submission order, including removals queued during a write.
class FailingDownloadDB : public DownloadDB {
 public:
  void Initialize(DownloadDBCallback callback) override {
    std::move(callback).Run(true);
  }
  void LoadEntries(LoadEntriesCallback callback) override {
    std::move(callback).Run(true,
                            std::make_unique<std::vector<DownloadDBEntry>>());
  }
  void AddOrReplaceEntries(const std::vector<DownloadDBEntry>& entries,
                           DownloadDBCallback callback) override {
    CHECK(!pending_callback);
    ++write_count;
    pending_entries = entries;
    pending_callback = std::move(callback);
  }
  void Remove(const std::string& guid) override {
    if (pending_callback) {
      pending_removals.push_back(guid);
    } else {
      stored_entries.erase(guid);
    }
  }
  void CompleteWrite(bool success) {
    CHECK(pending_callback);
    if (success) {
      for (const auto& entry : pending_entries) {
        stored_entries[entry.GetGuid()] = entry;
      }
    }
    for (const auto& guid : pending_removals) {
      stored_entries.erase(guid);
    }
    pending_entries.clear();
    pending_removals.clear();
    auto callback = std::move(pending_callback);
    std::move(callback).Run(success);
  }

  int write_count = 0;
  std::map<std::string, DownloadDBEntry> stored_entries;
  std::vector<DownloadDBEntry> pending_entries;
  std::vector<std::string> pending_removals;
  DownloadDBCallback pending_callback;
};

}  // namespace

class DownloadDBCacheTest : public testing::Test {
 public:
  DownloadDBCacheTest() = default;

  DownloadDBCacheTest(const DownloadDBCacheTest&) = delete;
  DownloadDBCacheTest& operator=(const DownloadDBCacheTest&) = delete;

  ~DownloadDBCacheTest() override = default;

  void CreateDBCache() {
    auto db = std::make_unique<
        leveldb_proto::test::FakeDB<download_pb::DownloadDBEntry>>(
        &db_entries_);
    db_ = db.get();
    auto download_db = std::make_unique<DownloadDBImpl>(
        DownloadNamespace::NAMESPACE_BROWSER_DOWNLOAD, std::move(db));
    db_cache_ = std::make_unique<DownloadDBCache>(std::move(download_db));
  }

  FailingDownloadDB* CreateFailingDBCache() {
    auto db = std::make_unique<FailingDownloadDB>();
    auto* db_ptr = db.get();
    db_cache_ = std::make_unique<DownloadDBCache>(std::move(db));
    db_cache_->Initialize(base::BindLambdaForTesting(
        [](bool success,
           std::unique_ptr<std::vector<DownloadDBEntry>> entries) {
          EXPECT_TRUE(success);
        }));
    return db_ptr;
  }

  void InitCallback(std::vector<DownloadDBEntry>* loaded_entries,
                    bool success,
                    std::unique_ptr<std::vector<DownloadDBEntry>> entries) {
    loaded_entries->swap(*entries);
  }

  void PrepopulateSampleEntries() {
    DownloadDBEntry first = CreateDownloadDBEntry();
    DownloadDBEntry second = CreateDownloadDBEntry();
    DownloadDBEntry third = CreateDownloadDBEntry();
    db_entries_.insert(
        std::make_pair("unknown," + first.GetGuid(),
                       DownloadDBConversions::DownloadDBEntryToProto(first)));
    db_entries_.insert(
        std::make_pair(GetKey(second.GetGuid()),
                       DownloadDBConversions::DownloadDBEntryToProto(second)));
    db_entries_.insert(
        std::make_pair(GetKey(third.GetGuid()),
                       DownloadDBConversions::DownloadDBEntryToProto(third)));
  }

  DownloadDB* GetDownloadDB() { return db_cache_->download_db_.get(); }

  void OnDownloadUpdated(DownloadItem* item) {
    db_cache_->OnDownloadUpdated(item);
  }

 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::map<std::string, download_pb::DownloadDBEntry> db_entries_;
  raw_ptr<leveldb_proto::test::FakeDB<download_pb::DownloadDBEntry>,
          DanglingUntriaged>
      db_;
  std::unique_ptr<DownloadDBCache> db_cache_;
};

TEST_F(DownloadDBCacheTest, InitializeAndRetrieve) {
  PrepopulateSampleEntries();
  CreateDBCache();
  std::vector<DownloadDBEntry> loaded_entries;
  db_cache_->Initialize(base::BindOnce(&DownloadDBCacheTest::InitCallback,
                                       base::Unretained(this),
                                       &loaded_entries));
  db_->InitStatusCallback(leveldb_proto::Enums::InitStatus::kOK);
  db_->LoadCallback(true);
  ASSERT_EQ(loaded_entries.size(), 2u);

  for (auto& db_entry : loaded_entries) {
    DownloadDBEntry entry = DownloadDBConversions::DownloadDBEntryFromProto(
        db_entries_.find(GetKey(db_entry.GetGuid()))->second);
    // Newly loaded entries should be in an interrupted state.
    CleanUpInProgressEntry(&entry);
    ASSERT_EQ(db_entry, entry);
    EXPECT_FALSE(db_cache_->RetrieveEntry(db_entry.GetGuid()));
  }
}

TEST_F(DownloadDBCacheTest, FlushesBufferedUpdateAfterLoad) {
  CreateDBCache();
  base::test::TestFuture<bool, std::unique_ptr<std::vector<DownloadDBEntry>>>
      initialized;
  db_cache_->Initialize(initialized.GetCallback());
  DownloadDBEntry entry = CreateDownloadDBEntry();
  db_cache_->AddOrReplaceEntry(entry);
  db_->InitStatusCallback(leveldb_proto::Enums::InitStatus::kOK);
  EXPECT_TRUE(db_entries_.empty());
  db_->LoadCallback(true);
  ASSERT_TRUE(initialized.Get<0>());
  db_->UpdateCallback(true);
  EXPECT_EQ(entry, DownloadDBConversions::DownloadDBEntryFromProto(
                       db_entries_.at(GetKey(entry.GetGuid()))));
}

TEST_F(DownloadDBCacheTest, DiscardsUpdatesWhenOpenOrLoadFails) {
  for (bool fail_open : {true, false}) {
    SCOPED_TRACE(fail_open ? "open failure" : "load failure");
    CreateDBCache();
    base::test::TestFuture<bool, std::unique_ptr<std::vector<DownloadDBEntry>>>
        initialized;
    db_cache_->Initialize(initialized.GetCallback());
    DownloadDBEntry entry = CreateDownloadDBEntry();
    db_cache_->AddOrReplaceEntry(entry);
    if (fail_open) {
      db_->InitStatusCallback(leveldb_proto::Enums::InitStatus::kError);
      db_->DestroyCallback(false);
    } else {
      db_->InitStatusCallback(leveldb_proto::Enums::InitStatus::kOK);
      db_->LoadCallback(false);
    }
    ASSERT_FALSE(initialized.Get<0>());
    EXPECT_TRUE(initialized.Get<1>()->empty());
    EXPECT_FALSE(db_cache_->RetrieveEntry(entry.GetGuid()));
    DownloadDBEntry later = CreateDownloadDBEntry();
    db_cache_->AddOrReplaceEntry(later);
    task_environment_.FastForwardBy(base::Minutes(1));
    EXPECT_FALSE(db_cache_->RetrieveEntry(later.GetGuid()));
    EXPECT_TRUE(db_entries_.empty());
  }
}

// Test that new entry is added immediately to the database
TEST_F(DownloadDBCacheTest, AddNewEntry) {
  PrepopulateSampleEntries();
  CreateDBCache();
  std::vector<DownloadDBEntry> loaded_entries;
  db_cache_->Initialize(base::BindOnce(&DownloadDBCacheTest::InitCallback,
                                       base::Unretained(this),
                                       &loaded_entries));
  db_->InitStatusCallback(leveldb_proto::Enums::InitStatus::kOK);
  db_->LoadCallback(true);
  ASSERT_EQ(loaded_entries.size(), 2u);

  DownloadDBEntry new_entry = CreateDownloadDBEntry();
  db_cache_->AddOrReplaceEntry(new_entry);
  ASSERT_EQ(new_entry, db_cache_->RetrieveEntry(new_entry.GetGuid()));
  db_->UpdateCallback(true);
  loaded_entries.clear();
  DownloadDB* download_db = GetDownloadDB();
  download_db->LoadEntries(base::BindOnce(&DownloadDBCacheTest::InitCallback,
                                          base::Unretained(this),
                                          &loaded_entries));
  db_->LoadCallback(true);
  ASSERT_EQ(loaded_entries.size(), 3u);
}

// Test that modifying an existing entry could take some time to update the DB.
TEST_F(DownloadDBCacheTest, ModifyExistingEntry) {
  PrepopulateSampleEntries();
  CreateDBCache();
  std::vector<DownloadDBEntry> loaded_entries;
  db_cache_->Initialize(base::BindOnce(&DownloadDBCacheTest::InitCallback,
                                       base::Unretained(this),
                                       &loaded_entries));
  db_->InitStatusCallback(leveldb_proto::Enums::InitStatus::kOK);
  db_->LoadCallback(true);
  ASSERT_EQ(loaded_entries.size(), 2u);

  // Cache the in-progress entry and write both entries to the database.
  loaded_entries[0].download_info->id = 99;
  loaded_entries[0].download_info->in_progress_info->state =
      DownloadItem::IN_PROGRESS;
  loaded_entries[1].download_info->id = 101;
  db_cache_->AddOrReplaceEntry(loaded_entries[0]);
  db_->UpdateCallback(true);
  db_cache_->AddOrReplaceEntry(loaded_entries[1]);
  db_->UpdateCallback(true);
  // Only the first entry is cached, as the second entry is still interrupted.
  EXPECT_TRUE(db_cache_->RetrieveEntry(loaded_entries[0].GetGuid()));
  EXPECT_FALSE(db_cache_->RetrieveEntry(loaded_entries[1].GetGuid()));

  loaded_entries[0].download_info->id = 100;
  db_cache_->AddOrReplaceEntry(loaded_entries[0]);

  task_environment_.FastForwardBy(base::Seconds(10) - base::Milliseconds(1));
  const DownloadDBEntry persisted =
      DownloadDBConversions::DownloadDBEntryFromProto(
          db_entries_.at(GetKey(loaded_entries[0].GetGuid())));
  ASSERT_TRUE(persisted.download_info);
  EXPECT_EQ(99, persisted.download_info->id);

  task_environment_.FastForwardBy(base::Milliseconds(1));
  db_->UpdateCallback(true);

  loaded_entries.clear();
  DownloadDB* download_db = GetDownloadDB();
  download_db->LoadEntries(base::BindOnce(&DownloadDBCacheTest::InitCallback,
                                          base::Unretained(this),
                                          &loaded_entries));
  db_->LoadCallback(true);
  ASSERT_EQ(loaded_entries.size(), 2u);
  ASSERT_EQ(loaded_entries[0].download_info->id, 100);
  ASSERT_EQ(loaded_entries[1].download_info->id, 101);
}

// Test that modifying current path will immediately update the DB.
TEST_F(DownloadDBCacheTest, FilePathChange) {
  DownloadDBEntry entry = CreateDownloadDBEntry();
  InProgressInfo info;
  base::FilePath test_path = base::FilePath(FILE_PATH_LITERAL("/tmp"));
  info.current_path = test_path;
  entry.download_info->in_progress_info = info;
  db_entries_.insert(
      std::make_pair(GetKey(entry.GetGuid()),
                     DownloadDBConversions::DownloadDBEntryToProto(entry)));
  CreateDBCache();
  std::vector<DownloadDBEntry> loaded_entries;
  db_cache_->Initialize(base::BindOnce(&DownloadDBCacheTest::InitCallback,
                                       base::Unretained(this),
                                       &loaded_entries));
  db_->InitStatusCallback(leveldb_proto::Enums::InitStatus::kOK);
  db_->LoadCallback(true);
  ASSERT_EQ(loaded_entries.size(), 1u);
  ASSERT_EQ(loaded_entries[0].download_info->in_progress_info->current_path,
            test_path);

  test_path = base::FilePath(FILE_PATH_LITERAL("/test"));
  loaded_entries[0].download_info->in_progress_info->current_path = test_path;
  db_cache_->AddOrReplaceEntry(loaded_entries[0]);
  db_->UpdateCallback(true);

  loaded_entries.clear();
  DownloadDB* download_db = GetDownloadDB();
  download_db->LoadEntries(base::BindOnce(&DownloadDBCacheTest::InitCallback,
                                          base::Unretained(this),
                                          &loaded_entries));
  db_->LoadCallback(true);
  ASSERT_EQ(loaded_entries.size(), 1u);
  ASSERT_EQ(loaded_entries[0].download_info->in_progress_info->current_path,
            test_path);
}

TEST_F(DownloadDBCacheTest, DangerTypeChangeUpdatesImmediately) {
  DownloadDBEntry entry = CreateDownloadDBEntry();
  InProgressInfo info;
  info.current_path = base::FilePath(FILE_PATH_LITERAL("/tmp/test.apk"));
  info.danger_type = DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT;
  entry.download_info->in_progress_info = info;
  db_entries_.insert(
      std::make_pair(GetKey(entry.GetGuid()),
                     DownloadDBConversions::DownloadDBEntryToProto(entry)));
  CreateDBCache();
  std::vector<DownloadDBEntry> loaded_entries;
  db_cache_->Initialize(base::BindOnce(&DownloadDBCacheTest::InitCallback,
                                       base::Unretained(this),
                                       &loaded_entries));
  db_->InitStatusCallback(leveldb_proto::Enums::InitStatus::kOK);
  db_->LoadCallback(true);
  ASSERT_EQ(loaded_entries.size(), 1u);
  ASSERT_EQ(loaded_entries[0].download_info->in_progress_info->danger_type,
            DOWNLOAD_DANGER_TYPE_MAYBE_DANGEROUS_CONTENT);

  loaded_entries[0].download_info->in_progress_info->danger_type =
      DOWNLOAD_DANGER_TYPE_DANGEROUS_CONTENT;
  db_cache_->AddOrReplaceEntry(loaded_entries[0]);
  db_->UpdateCallback(true);

  loaded_entries.clear();
  DownloadDB* download_db = GetDownloadDB();
  download_db->LoadEntries(base::BindOnce(&DownloadDBCacheTest::InitCallback,
                                          base::Unretained(this),
                                          &loaded_entries));
  db_->LoadCallback(true);
  ASSERT_EQ(loaded_entries.size(), 1u);
  EXPECT_EQ(loaded_entries[0].download_info->in_progress_info->danger_type,
            DOWNLOAD_DANGER_TYPE_DANGEROUS_CONTENT);
}

TEST_F(DownloadDBCacheTest, RemoveEntry) {
  PrepopulateSampleEntries();
  CreateDBCache();
  std::vector<DownloadDBEntry> loaded_entries;
  db_cache_->Initialize(base::BindOnce(&DownloadDBCacheTest::InitCallback,
                                       base::Unretained(this),
                                       &loaded_entries));
  db_->InitStatusCallback(leveldb_proto::Enums::InitStatus::kOK);
  db_->LoadCallback(true);
  ASSERT_EQ(loaded_entries.size(), 2u);

  std::string guid2 = loaded_entries[1].GetGuid();
  db_cache_->RemoveEntry(loaded_entries[0].GetGuid());
  db_->UpdateCallback(true);

  loaded_entries.clear();
  DownloadDB* download_db = GetDownloadDB();
  download_db->LoadEntries(base::BindOnce(&DownloadDBCacheTest::InitCallback,
                                          base::Unretained(this),
                                          &loaded_entries));
  db_->LoadCallback(true);
  ASSERT_EQ(loaded_entries.size(), 1u);
  ASSERT_EQ(guid2, loaded_entries[0].GetGuid());
}

// Test that removing an entry during the middle of modifying it should work.
TEST_F(DownloadDBCacheTest, RemoveWhileModifyExistingEntry) {
  PrepopulateSampleEntries();
  CreateDBCache();
  std::vector<DownloadDBEntry> loaded_entries;
  db_cache_->Initialize(base::BindOnce(&DownloadDBCacheTest::InitCallback,
                                       base::Unretained(this),
                                       &loaded_entries));
  db_->InitStatusCallback(leveldb_proto::Enums::InitStatus::kOK);
  db_->LoadCallback(true);
  ASSERT_EQ(loaded_entries.size(), 2u);
  // Write the in-progress entry before scheduling a second update.
  loaded_entries[0].download_info->id = 99;
  loaded_entries[0].download_info->in_progress_info->state =
      DownloadItem::IN_PROGRESS;
  db_cache_->AddOrReplaceEntry(loaded_entries[0]);
  db_->UpdateCallback(true);

  loaded_entries[0].download_info->id = 100;
  db_cache_->AddOrReplaceEntry(loaded_entries[0]);

  const DownloadDBEntry persisted =
      DownloadDBConversions::DownloadDBEntryFromProto(
          db_entries_.at(GetKey(loaded_entries[0].GetGuid())));
  ASSERT_TRUE(persisted.download_info);
  ASSERT_EQ(99, persisted.download_info->id);
  db_cache_->RemoveEntry(loaded_entries[0].GetGuid());
  db_->UpdateCallback(true);
  task_environment_.FastForwardBy(base::Seconds(10));

  DownloadDBEntry remaining = loaded_entries[1];
  loaded_entries.clear();
  DownloadDB* download_db = GetDownloadDB();
  download_db->LoadEntries(base::BindOnce(&DownloadDBCacheTest::InitCallback,
                                          base::Unretained(this),
                                          &loaded_entries));
  db_->LoadCallback(true);
  ASSERT_EQ(loaded_entries.size(), 1u);
  CleanUpInProgressEntry(&loaded_entries[0]);
  ASSERT_EQ(remaining, loaded_entries[0]);
}

TEST_F(DownloadDBCacheTest,
       InProgressDownloadManagerValidatesPersistedEntries) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath profile_dir = temp_dir.GetPath();

  leveldb_proto::ProtoDatabaseProvider db_provider(profile_dir,
                                                   /*is_in_memory=*/false);

  auto make_entry = [](uint32_t id, const base::FilePath& current_path,
                       const base::FilePath& target_path, bool transient,
                       DownloadDangerType danger_type =
                           DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS) {
    DownloadDBEntry entry;
    DownloadInfo download_info;
    download_info.guid = base::Uuid::GenerateRandomV4().AsLowercaseString();
    download_info.id = id;
    InProgressInfo info;
    info.url_chain = {GURL("https://example.com/file.bin")};
    info.current_path = current_path;
    info.target_path = target_path;
    info.etag = "\"etag\"";
    info.received_bytes = 25;
    info.total_bytes = 100;
    info.state = DownloadItem::INTERRUPTED;
    info.danger_type = danger_type;
    info.interrupt_reason = DOWNLOAD_INTERRUPT_REASON_NETWORK_FAILED;
    info.transient = transient;
    download_info.in_progress_info = std::move(info);
    download_info.ukm_info = UkmInfo(DownloadSource::NAVIGATION, 1);
    entry.download_info = std::move(download_info);
    return entry;
  };

  const base::FilePath external_path =
      profile_dir.DirName().AppendASCII("external_sample.txt");
  const base::FilePath relative_escape_path(
      FILE_PATH_LITERAL("../escape_transient.bin"));
  const base::FilePath valid_transient_path =
      profile_dir.AppendASCII("transient_item.bin");
  const base::FilePath valid_crdownload_target =
      profile_dir.DirName().AppendASCII("report.pdf");
  const base::FilePath valid_crdownload_intermediate =
      valid_crdownload_target.AddExtension(FILE_PATH_LITERAL("crdownload"));

  DownloadDBEntry invalid_transient = make_entry(
      1, relative_escape_path, relative_escape_path, /*transient=*/true);
  DownloadDBEntry empty_target_transient =
      make_entry(12, base::FilePath(), base::FilePath(), /*transient=*/true);
  DownloadDBEntry external_transient =
      make_entry(10, external_path, external_path, /*transient=*/true);
  DownloadDBEntry valid_transient = make_entry(
      2, valid_transient_path, valid_transient_path, /*transient=*/true);
  DownloadDBEntry non_crdownload_interrupted =
      make_entry(3, external_path, external_path, /*transient=*/false,
                 DOWNLOAD_DANGER_TYPE_USER_VALIDATED);
  // Valid `.crdownload` partial download outside the profile dir is preserved.
  DownloadDBEntry valid_crdownload_interrupted =
      make_entry(4, valid_crdownload_intermediate, valid_crdownload_target,
                 /*transient=*/false, DOWNLOAD_DANGER_TYPE_USER_VALIDATED);
  DownloadDBEntry forged_sparse_slices =
      make_entry(5, valid_crdownload_intermediate, valid_crdownload_target,
                 /*transient=*/false);
  forged_sparse_slices.download_info->in_progress_info->received_bytes = 0;
  forged_sparse_slices.download_info->in_progress_info->received_slices = {
      DownloadItem::ReceivedSlice(/*offset=*/0, /*received_bytes=*/1,
                                  /*finished=*/false)};
  DownloadDBEntry valid_slices_entry =
      make_entry(6, valid_crdownload_intermediate, valid_crdownload_target,
                 /*transient=*/false);
  valid_slices_entry.download_info->in_progress_info->received_bytes = 30;
  valid_slices_entry.download_info->in_progress_info->received_slices = {
      DownloadItem::ReceivedSlice(/*offset=*/0, /*received_bytes=*/10,
                                  /*finished=*/true),
      DownloadItem::ReceivedSlice(/*offset=*/20, /*received_bytes=*/20,
                                  /*finished=*/false)};
  DownloadDBEntry overlapping_slices_entry =
      make_entry(7, valid_crdownload_intermediate, valid_crdownload_target,
                 /*transient=*/false);
  overlapping_slices_entry.download_info->in_progress_info->received_bytes = 30;
  overlapping_slices_entry.download_info->in_progress_info->received_slices = {
      DownloadItem::ReceivedSlice(/*offset=*/0, /*received_bytes=*/20,
                                  /*finished=*/false),
      DownloadItem::ReceivedSlice(/*offset=*/10, /*received_bytes=*/10,
                                  /*finished=*/false)};
  DownloadDBEntry invalid_guid_entry =
      make_entry(8, valid_crdownload_intermediate, valid_crdownload_target,
                 /*transient=*/false);
  invalid_guid_entry.download_info->guid = "not-a-valid-uuid";
  DownloadDBEntry deprecated_danger_and_cancelled =
      make_entry(9, valid_crdownload_intermediate, valid_crdownload_target,
                 /*transient=*/false, static_cast<DownloadDangerType>(18));
  deprecated_danger_and_cancelled.download_info->in_progress_info->state =
      DownloadItem::CANCELLED;
  DownloadDBEntry zero_byte_trailing_slice =
      make_entry(11, valid_crdownload_intermediate, valid_crdownload_target,
                 /*transient=*/false);
  zero_byte_trailing_slice.download_info->in_progress_info->received_bytes = 25;
  zero_byte_trailing_slice.download_info->in_progress_info->received_slices = {
      DownloadItem::ReceivedSlice(/*offset=*/0, /*received_bytes=*/25,
                                  /*finished=*/false),
      DownloadItem::ReceivedSlice(/*offset=*/1000000, /*received_bytes=*/0,
                                  /*finished=*/true)};

  {
    DownloadDBImpl seed_db(DownloadNamespace::NAMESPACE_BROWSER_DOWNLOAD,
                           profile_dir, &db_provider);
    base::test::TestFuture<bool> init_future;
    seed_db.Initialize(init_future.GetCallback());
    ASSERT_TRUE(init_future.Get());

    base::test::TestFuture<bool> add_future;
    seed_db.AddOrReplaceEntries(
        {invalid_transient, empty_target_transient, external_transient,
         valid_transient, non_crdownload_interrupted,
         valid_crdownload_interrupted, forged_sparse_slices, valid_slices_entry,
         overlapping_slices_entry, zero_byte_trailing_slice, invalid_guid_entry,
         deprecated_danger_and_cancelled},
        add_future.GetCallback());
    ASSERT_TRUE(add_future.Get());
  }

  InProgressDownloadManager manager(
      nullptr, profile_dir, &db_provider,
      base::BindRepeating([](const GURL&) { return true; }),
      base::BindRepeating([](int, const GURL&) { return true; }),
      /*wake_lock_provider_binder=*/base::NullCallback());

  base::RunLoop load_loop;
  manager.WaitForActiveDownloadsInitialization(load_loop.QuitClosure());
  load_loop.Run();

  auto loaded_items = manager.TakeInProgressDownloads();
  auto find_item =
      [&loaded_items](const std::string& guid) -> DownloadItemImpl* {
    for (const auto& item : loaded_items) {
      if (item->GetGuid() == guid) {
        return item.get();
      }
    }
    return nullptr;
  };

  // Relative, empty-target, external transient, and invalid-GUID entries are
  // dropped.
  EXPECT_EQ(nullptr, find_item(invalid_transient.GetGuid()));
  EXPECT_EQ(nullptr, find_item(empty_target_transient.GetGuid()));
  EXPECT_EQ(nullptr, find_item(external_transient.GetGuid()));
  EXPECT_EQ(nullptr, find_item(invalid_guid_entry.GetGuid()));

  // Valid transient entry inside `profile_dir` is preserved.
  DownloadItemImpl* loaded_valid_transient =
      find_item(valid_transient.GetGuid());
  ASSERT_NE(nullptr, loaded_valid_transient);
  EXPECT_EQ(valid_transient_path, loaded_valid_transient->GetFullPath());
  EXPECT_EQ(valid_transient_path, loaded_valid_transient->GetTargetFilePath());

  // Non-.crdownload interrupted entry has partial-state paths/validators
  // cleared and pre-validated danger_type reset.
  DownloadItemImpl* loaded_sanitized =
      find_item(non_crdownload_interrupted.GetGuid());
  ASSERT_NE(nullptr, loaded_sanitized);
  EXPECT_TRUE(loaded_sanitized->GetFullPath().empty());
  EXPECT_TRUE(loaded_sanitized->GetTargetFilePath().empty());
  EXPECT_TRUE(loaded_sanitized->GetETag().empty());
  EXPECT_EQ(0, loaded_sanitized->GetReceivedBytes());
  EXPECT_EQ(DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS,
            loaded_sanitized->GetDangerType());

  // Legitimate `.crdownload` partial download retains its paths and resumption
  // state while still resetting pre-validated danger_type.
  DownloadItemImpl* loaded_valid_crdownload =
      find_item(valid_crdownload_interrupted.GetGuid());
  ASSERT_NE(nullptr, loaded_valid_crdownload);
  EXPECT_EQ(valid_crdownload_intermediate,
            loaded_valid_crdownload->GetFullPath());
  EXPECT_EQ(valid_crdownload_target,
            loaded_valid_crdownload->GetTargetFilePath());
  EXPECT_EQ(25, loaded_valid_crdownload->GetReceivedBytes());
  EXPECT_EQ(DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS,
            loaded_valid_crdownload->GetDangerType());

  // Inconsistent or overlapping sparse slices are cleared; valid slices are
  // preserved.
  DownloadItemImpl* loaded_forged_slices =
      find_item(forged_sparse_slices.GetGuid());
  ASSERT_NE(nullptr, loaded_forged_slices);
  EXPECT_TRUE(loaded_forged_slices->GetReceivedSlices().empty());

  DownloadItemImpl* loaded_valid_slices =
      find_item(valid_slices_entry.GetGuid());
  ASSERT_NE(nullptr, loaded_valid_slices);
  EXPECT_EQ(2u, loaded_valid_slices->GetReceivedSlices().size());

  DownloadItemImpl* loaded_overlapping_slices =
      find_item(overlapping_slices_entry.GetGuid());
  ASSERT_NE(nullptr, loaded_overlapping_slices);
  EXPECT_TRUE(loaded_overlapping_slices->GetReceivedSlices().empty());

  DownloadItemImpl* loaded_zero_byte_slice =
      find_item(zero_byte_trailing_slice.GetGuid());
  ASSERT_NE(nullptr, loaded_zero_byte_slice);
  EXPECT_TRUE(loaded_zero_byte_slice->GetReceivedSlices().empty());

  // Deprecated danger enum gap 18 is reset and terminal CANCELLED entry clears
  // `current_path`.
  DownloadItemImpl* loaded_cancelled =
      find_item(deprecated_danger_and_cancelled.GetGuid());
  ASSERT_NE(nullptr, loaded_cancelled);
  EXPECT_TRUE(loaded_cancelled->GetFullPath().empty());
  EXPECT_EQ(DOWNLOAD_DANGER_TYPE_NOT_DANGEROUS,
            loaded_cancelled->GetDangerType());

#if !BUILDFLAG(IS_ANDROID)
  // Non-transient persisted download without forced_file_path fails target
  // determination inside InProgressDownloadManager until DownloadManagerImpl
  // attaches as delegate.
  base::test::TestFuture<DownloadTargetInfo> target_future;
  manager.DetermineDownloadTarget(loaded_valid_crdownload,
                                  target_future.GetCallback());
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_FILE_FAILED,
            target_future.Get().interrupt_reason);
#endif
}

TEST_F(DownloadDBCacheTest, FailedProgressWriteWaitsForNextUpdate) {
  FailingDownloadDB* db = CreateFailingDBCache();
  DownloadDBEntry entry = CreateDownloadDBEntry();
  db_cache_->AddOrReplaceEntry(entry);
  db->CompleteWrite(true);

  entry.download_info->in_progress_info->received_bytes = 100;
  db_cache_->AddOrReplaceEntry(entry);
  task_environment_.FastForwardBy(base::Seconds(10));
  db->CompleteWrite(false);
  task_environment_.FastForwardBy(base::Hours(1));
  EXPECT_EQ(2, db->write_count);
  EXPECT_EQ(entry, db_cache_->RetrieveEntry(entry.GetGuid()));

  entry.download_info->in_progress_info->received_bytes = 200;
  db_cache_->AddOrReplaceEntry(entry);
  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_THAT(db->pending_entries, testing::ElementsAre(entry));
  db->CompleteWrite(true);
  EXPECT_EQ(entry, db->stored_entries.at(entry.GetGuid()));
}

TEST_F(DownloadDBCacheTest, OnlyTerminalInterruptionIsRetriedInFailedBatch) {
  FailingDownloadDB* db = CreateFailingDBCache();
  DownloadDBEntry resumable = CreateDownloadDBEntry();
  resumable.download_info->in_progress_info->url_chain.emplace_back(
      "https://example.test/file");
  db_cache_->AddOrReplaceEntry(resumable);
  db->CompleteWrite(true);

  resumable.download_info->in_progress_info->state = DownloadItem::INTERRUPTED;
  resumable.download_info->in_progress_info->interrupt_reason =
      DOWNLOAD_INTERRUPT_REASON_NETWORK_DISCONNECTED;
  db_cache_->AddOrReplaceEntry(resumable);

  DownloadDBEntry terminal = CreateDownloadDBEntry();
  terminal.download_info->in_progress_info->url_chain =
      resumable.download_info->in_progress_info->url_chain;
  terminal.download_info->in_progress_info->state = DownloadItem::INTERRUPTED;
  terminal.download_info->in_progress_info->interrupt_reason =
      DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED;
  db_cache_->AddOrReplaceEntry(terminal);
  ASSERT_THAT(db->pending_entries,
              testing::UnorderedElementsAre(resumable, terminal));
  db->CompleteWrite(false);
  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_THAT(db->pending_entries, testing::ElementsAre(terminal));
  db->CompleteWrite(true);
  EXPECT_EQ(terminal, db->stored_entries.at(terminal.GetGuid()));
}

TEST_F(DownloadDBCacheTest, PersistentFailuresReleaseFinishedEntry) {
  FailingDownloadDB* db = CreateFailingDBCache();
  DownloadDBEntry finished = CreateDownloadDBEntry();
  const DownloadDBEntry last_persisted = finished;
  db_cache_->AddOrReplaceEntry(finished);
  db->CompleteWrite(true);
  finished.download_info->in_progress_info->state = DownloadItem::COMPLETE;
  db_cache_->AddOrReplaceEntry(finished);
  db->CompleteWrite(false);

  // A different download can be written during the first download's backoff.
  DownloadDBEntry other = CreateDownloadDBEntry();
  db_cache_->AddOrReplaceEntry(other);
  EXPECT_THAT(db->pending_entries, testing::ElementsAre(other));
  db->CompleteWrite(true);

  task_environment_.FastForwardBy(base::Seconds(9));
  EXPECT_TRUE(db->pending_entries.empty());
  task_environment_.FastForwardBy(base::Seconds(1));
  ASSERT_THAT(db->pending_entries, testing::ElementsAre(finished));
  db->CompleteWrite(false);
  task_environment_.FastForwardBy(base::Seconds(19));
  EXPECT_TRUE(db->pending_entries.empty());
  task_environment_.FastForwardBy(base::Seconds(1));
  ASSERT_THAT(db->pending_entries, testing::ElementsAre(finished));
  db->CompleteWrite(false);
  EXPECT_FALSE(db_cache_->RetrieveEntry(finished.GetGuid()));
  task_environment_.FastForwardBy(base::Hours(1));
  EXPECT_EQ(5, db->write_count);
  EXPECT_EQ(last_persisted, db->stored_entries.at(finished.GetGuid()));
}

TEST_F(DownloadDBCacheTest, NewValueSurvivesLastFailedAttempt) {
  FailingDownloadDB* db = CreateFailingDBCache();
  DownloadDBEntry entry = CreateDownloadDBEntry();
  entry.download_info->in_progress_info->state = DownloadItem::COMPLETE;
  db_cache_->AddOrReplaceEntry(entry);
  db->CompleteWrite(false);
  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_THAT(db->pending_entries, testing::ElementsAre(entry));
  db->CompleteWrite(false);
  task_environment_.FastForwardBy(base::Seconds(20));
  ASSERT_THAT(db->pending_entries, testing::ElementsAre(entry));
  entry.download_info->in_progress_info->danger_type =
      DOWNLOAD_DANGER_TYPE_USER_VALIDATED;
  db_cache_->AddOrReplaceEntry(entry);
  db->CompleteWrite(false);
  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_THAT(db->pending_entries, testing::ElementsAre(entry));
  db->CompleteWrite(false);
  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_THAT(db->pending_entries, testing::ElementsAre(entry));
  db->CompleteWrite(true);
  EXPECT_EQ(entry, db->stored_entries.at(entry.GetGuid()));
  EXPECT_FALSE(db_cache_->RetrieveEntry(entry.GetGuid()));
}

TEST_F(DownloadDBCacheTest, RetainsFinishedEntryUntilWriteSucceeds) {
  auto* db = CreateFailingDBCache();
  auto entry = CreateDownloadDBEntry();
  entry.download_info->in_progress_info->state = DownloadItem::COMPLETE;
  db_cache_->AddOrReplaceEntry(entry);
  EXPECT_EQ(entry, db_cache_->RetrieveEntry(entry.GetGuid()));
  db->CompleteWrite(false);
  EXPECT_EQ(entry, db_cache_->RetrieveEntry(entry.GetGuid()));
  task_environment_.FastForwardBy(base::Seconds(10));
  db->CompleteWrite(true);
  EXPECT_EQ(entry, db->stored_entries.at(entry.GetGuid()));
  EXPECT_FALSE(db_cache_->RetrieveEntry(entry.GetGuid()));
}

TEST_F(DownloadDBCacheTest, WritesNewerProgressAfterInFlightFailure) {
  auto* db = CreateFailingDBCache();
  auto entry = CreateDownloadDBEntry();
  db_cache_->AddOrReplaceEntry(entry);
  entry.download_info->in_progress_info->paused = true;
  db_cache_->AddOrReplaceEntry(entry);
  EXPECT_EQ(1, db->write_count);
  db->CompleteWrite(false);
  EXPECT_EQ(1, db->write_count);
  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_EQ(1u, db->pending_entries.size());
  EXPECT_EQ(entry, db->pending_entries[0]);
  db->CompleteWrite(true);
  EXPECT_EQ(entry, db->stored_entries.at(entry.GetGuid()));
}

TEST_F(DownloadDBCacheTest, FlushesImmediateUpdateAfterInFlightWrite) {
  auto* db = CreateFailingDBCache();
  auto entry = CreateDownloadDBEntry();
  db_cache_->AddOrReplaceEntry(entry);
  entry.download_info->in_progress_info->state = DownloadItem::COMPLETE;
  db_cache_->AddOrReplaceEntry(entry);
  EXPECT_EQ(1, db->write_count);
  db->CompleteWrite(true);
  EXPECT_EQ(2, db->write_count);
  EXPECT_EQ(entry, db_cache_->RetrieveEntry(entry.GetGuid()));
  db->CompleteWrite(true);
  EXPECT_EQ(entry, db->stored_entries.at(entry.GetGuid()));
  EXPECT_FALSE(db_cache_->RetrieveEntry(entry.GetGuid()));
}

TEST_F(DownloadDBCacheTest, RemovalDuringFailedWriteIsNotRetried) {
  auto* db = CreateFailingDBCache();
  auto entry = CreateDownloadDBEntry();
  db_cache_->AddOrReplaceEntry(entry);
  db_cache_->RemoveEntry(entry.GetGuid());
  db->CompleteWrite(false);
  task_environment_.FastForwardBy(base::Seconds(20));
  EXPECT_EQ(1, db->write_count);
  EXPECT_TRUE(db->stored_entries.empty());
  EXPECT_FALSE(db_cache_->RetrieveEntry(entry.GetGuid()));
}

TEST_F(DownloadDBCacheTest, CompletionAfterDestructionIsSafe) {
  auto* db = CreateFailingDBCache();
  db_cache_->AddOrReplaceEntry(CreateDownloadDBEntry());
  auto callback = std::move(db->pending_callback);
  db_cache_.reset();
  std::move(callback).Run(false);
  task_environment_.FastForwardUntilNoTasksRemain();
}

}  // namespace download
