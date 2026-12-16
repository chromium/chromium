// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/image_fetcher/core/image_fetcher_service.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted_memory.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/simple_test_clock.h"
#include "base/test/task_environment.h"
#include "components/image_fetcher/core/cache/image_cache.h"
#include "components/image_fetcher/core/cache/image_data_store_disk.h"
#include "components/image_fetcher/core/cache/image_metadata_store_leveldb.h"
#include "components/image_fetcher/core/cache/proto/cached_image_metadata.pb.h"
#include "components/image_fetcher/core/fake_image_decoder.h"
#include "components/leveldb_proto/testing/fake_db.h"
#include "components/prefs/testing_pref_service.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace image_fetcher {
namespace {

constexpr char kImageUrl[] = "https://example.com/thumb.png";
constexpr char kImageData[] = "png-bytes";

class CountingFakeDB
    : public leveldb_proto::test::FakeDB<CachedImageMetadataProto> {
 public:
  using leveldb_proto::test::FakeDB<CachedImageMetadataProto>::FakeDB;

  void Init(const leveldb_env::Options& unique_db_options,
            leveldb_proto::Callbacks::InitStatusCallback callback) override {
    ++init_calls_;
    leveldb_proto::test::FakeDB<CachedImageMetadataProto>::Init(
        unique_db_options, std::move(callback));
  }

  void GetEntry(
      const std::string& key,
      leveldb_proto::Callbacks::Internal<CachedImageMetadataProto>::GetCallback
          callback) override {
    ++get_calls_;
    leveldb_proto::test::FakeDB<CachedImageMetadataProto>::GetEntry(
        key, std::move(callback));
  }

  void UpdateEntries(
      std::unique_ptr<leveldb_proto::ProtoDatabase<
          CachedImageMetadataProto>::KeyEntryVector> entries_to_save,
      std::unique_ptr<std::vector<std::string>> keys_to_remove,
      leveldb_proto::Callbacks::UpdateCallback callback) override {
    ++update_calls_;
    leveldb_proto::test::FakeDB<CachedImageMetadataProto>::UpdateEntries(
        std::move(entries_to_save), std::move(keys_to_remove),
        std::move(callback));
  }

  int init_calls() const { return init_calls_; }
  int get_calls() const { return get_calls_; }
  int update_calls() const { return update_calls_; }

 private:
  int init_calls_ = 0;
  int get_calls_ = 0;
  int update_calls_ = 0;
};

class ImageFetcherServiceTest : public testing::Test {
 public:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    ImageCache::RegisterProfilePrefs(prefs_.registry());
    clock_.SetNow(base::Time::FromSecondsSinceUnixEpoch(1000));
  }

  void CreateService(bool read_only) {
    db_ = nullptr;
    service_.reset();
    auto db = std::make_unique<CountingFakeDB>(&db_store_);
    db_ = db.get();
    auto metadata_store =
        std::make_unique<ImageMetadataStoreLevelDB>(std::move(db), &clock_);
    auto data_store = std::make_unique<ImageDataStoreDisk>(
        temp_dir_.GetPath(), base::SequencedTaskRunner::GetCurrentDefault());
    auto cache = base::MakeRefCounted<ImageCache>(
        std::move(data_store), std::move(metadata_store), &prefs_, &clock_,
        base::SequencedTaskRunner::GetCurrentDefault());
    auto url_loader_factory =
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_);
    service_ = std::make_unique<ImageFetcherService>(
        std::make_unique<FakeImageDecoder>(), std::move(url_loader_factory),
        std::move(cache), read_only);
  }

  void TearDown() override {
    db_ = nullptr;
    service_.reset();
    task_environment_.RunUntilIdle();
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  base::ScopedTempDir temp_dir_;
  TestingPrefServiceSimple prefs_;
  base::SimpleTestClock clock_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::map<std::string, CachedImageMetadataProto> db_store_;
  std::unique_ptr<ImageFetcherService> service_;
  raw_ptr<CountingFakeDB> db_ = nullptr;
};

TEST_F(ImageFetcherServiceTest, UpdateImageMetadataUpdatesLastUsedTime) {
  CreateService(/*read_only=*/false);
  service_->ImageCacheForTesting()->SaveImage(
      kImageUrl, base::MakeRefCounted<base::RefCountedString>(kImageData),
      /*needs_transcoding=*/false, std::nullopt);
  db_->InitStatusCallback(leveldb_proto::Enums::InitStatus::kOK);
  task_environment_.RunUntilIdle();
  db_->UpdateCallback(true);

  const std::string key = ImageCache::HashUrlToKey(kImageUrl);
  ASSERT_TRUE(db_store_.contains(key));
  const int64_t initial_last_used = db_store_[key].last_used_time();

  clock_.SetNow(clock_.Now() + base::Hours(2));
  service_->UpdateImageMetadata(kImageUrl);
  db_->GetCallback(true);
  db_->UpdateCallback(true);
  task_environment_.RunUntilIdle();

  EXPECT_GT(db_store_[key].last_used_time(), initial_last_used);
}

TEST_F(ImageFetcherServiceTest, UpdateImageMetadataIsNoOpWhenReadOnly) {
  CreateService(/*read_only=*/true);
  const std::string key = ImageCache::HashUrlToKey(kImageUrl);
  CachedImageMetadataProto proto;
  proto.set_key(key);
  proto.set_creation_time(100);
  proto.set_last_used_time(100);
  db_store_[key] = proto;

  clock_.SetNow(clock_.Now() + base::Hours(2));
  service_->UpdateImageMetadata(kImageUrl);
  task_environment_.RunUntilIdle();

  // Uninitialized read-only service must not start DB initialization or touch
  // metadata.
  EXPECT_EQ(db_->init_calls(), 0);
  EXPECT_EQ(db_->get_calls(), 0);
  EXPECT_EQ(db_->update_calls(), 0);
  EXPECT_EQ(db_store_[key].last_used_time(), 100);

  // Initialize the read-only cache via a read-only load, then verify
  // UpdateImageMetadata() still does not issue GetEntry or UpdateEntries.
  service_->ImageCacheForTesting()->LoadImage(/*read_only=*/true, kImageUrl,
                                              base::DoNothing());
  db_->InitStatusCallback(leveldb_proto::Enums::InitStatus::kOK);
  task_environment_.RunUntilIdle();
  db_->GetCallback(true);
  task_environment_.RunUntilIdle();
  ASSERT_EQ(db_->init_calls(), 1);
  const int get_calls_after_load = db_->get_calls();

  db_->QueueGetResult(true);
  db_->QueueUpdateResult(true);
  service_->UpdateImageMetadata(kImageUrl);
  task_environment_.RunUntilIdle();

  EXPECT_EQ(db_->get_calls(), get_calls_after_load);
  EXPECT_EQ(db_->update_calls(), 0);
  EXPECT_EQ(db_store_[key].last_used_time(), 100);
}

}  // namespace
}  // namespace image_fetcher
