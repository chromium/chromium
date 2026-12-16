// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/image_fetcher/core/cache/image_metadata_store_leveldb.h"

#include <map>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/simple_test_clock.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/image_fetcher/core/cache/image_store_types.h"
#include "components/image_fetcher/core/cache/proto/cached_image_metadata.pb.h"
#include "components/image_fetcher/core/image_fetcher_metrics_reporter.h"
#include "components/leveldb_proto/testing/fake_db.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using leveldb_proto::test::FakeDB;
using testing::_;
using testing::Mock;

namespace image_fetcher {

namespace {

constexpr char kImageKey[] = "http://cat.org/cat.jpg";
constexpr char kOtherImageKey[] = "http://cat.org/dog.jpg";
constexpr int kImageDataLength = 5;
constexpr char kCacheResultHistogram[] = "ImageFetcher.CacheResult";

}  // namespace

class CachedImageFetcherImageMetadataStoreLevelDBTest : public testing::Test {
 public:
  CachedImageFetcherImageMetadataStoreLevelDBTest() : db_(nullptr) {}

  CachedImageFetcherImageMetadataStoreLevelDBTest(
      const CachedImageFetcherImageMetadataStoreLevelDBTest&) = delete;
  CachedImageFetcherImageMetadataStoreLevelDBTest& operator=(
      const CachedImageFetcherImageMetadataStoreLevelDBTest&) = delete;

  void CreateDatabase() {
    // Reset everything.
    db_ = nullptr;
    clock_ = nullptr;
    metadata_store_.reset();

    // Setup the clock.
    clock_ = std::make_unique<base::SimpleTestClock>();
    clock_->SetNow(base::Time());

    // Setup the fake db and the class under test.
    auto db = std::make_unique<FakeDB<CachedImageMetadataProto>>(&db_store_);
    db_ = db.get();
    metadata_store_ = std::make_unique<ImageMetadataStoreLevelDB>(std::move(db),
                                                                  clock_.get());
  }

  void InitializeDatabase() {
    EXPECT_CALL(*this, OnInitialized());
    metadata_store()->Initialize(base::BindOnce(
        &CachedImageFetcherImageMetadataStoreLevelDBTest::OnInitialized,
        base::Unretained(this)));
    db()->InitStatusCallback(leveldb_proto::Enums::InitStatus::kOK);

    RunUntilIdle();
  }

  void PrepareDatabase(bool initialize) {
    CreateDatabase();
    InitializeDatabase();
    metadata_store()->SaveImageMetadata(kImageKey, kImageDataLength,
                                        /* needs_transcoding */ false,
                                        /* expiration_interval */ std::nullopt);
    ASSERT_TRUE(IsDataPresent(kImageKey));

    if (!initialize) {
      CreateDatabase();
    }
  }

  void RunGarbageCollection(base::TimeDelta move_clock_forward,
                            base::TimeDelta time_alive,
                            KeysCallback callback) {
    RunGarbageCollection(move_clock_forward, time_alive, std::move(callback),
                         false, 0);
  }

  void RunGarbageCollection(base::TimeDelta move_clock_forward_time,
                            base::TimeDelta look_back_time,
                            KeysCallback callback,
                            bool specify_bytes,
                            size_t bytes_left) {
    clock()->SetNow(clock()->Now() + move_clock_forward_time);

    if (specify_bytes) {
      metadata_store()->EvictImageMetadata(clock()->Now() - look_back_time,
                                           bytes_left, std::move(callback));
    } else {
      metadata_store()->EvictImageMetadata(clock()->Now() - look_back_time,
                                           std::move(callback));
    }
  }

  // Returns true if the data is present for the given key.
  bool IsDataPresent(const std::string& key) {
    return db_store_.find(key) != db_store_.end();
  }

  void AssertDataPresent(
      const std::string& key,
      int64_t data_size,
      base::Time creation_time,
      base::Time last_used_time,
      bool needs_transcoding,
      ExpirationInterval expiration_interval = std::nullopt) {
    if (!IsDataPresent(key)) {
      ASSERT_TRUE(false);
    }

    auto entry = db_store_[key];
    ASSERT_EQ(entry.data_size(), data_size);
    ASSERT_EQ(entry.creation_time(),
              creation_time.since_origin().InMicroseconds());
    ASSERT_EQ(entry.last_used_time(),
              last_used_time.since_origin().InMicroseconds());
    ASSERT_EQ(entry.needs_transcoding(), needs_transcoding);
    if (expiration_interval) {
      ASSERT_EQ(entry.expiration_interval(),
                expiration_interval->InMicroseconds());
      ASSERT_EQ(entry.cache_strategy(), CacheStrategy::HOLD_UNTIL_EXPIRED);
    } else {
      ASSERT_EQ(entry.cache_strategy(), CacheStrategy::BEST_EFFORT);
      ASSERT_FALSE(entry.has_expiration_interval());
    }
  }

  void RunUntilIdle() { task_environment_.RunUntilIdle(); }
  base::SimpleTestClock* clock() { return clock_.get(); }
  ImageMetadataStore* metadata_store() { return metadata_store_.get(); }
  FakeDB<CachedImageMetadataProto>* db() { return db_; }
  base::HistogramTester& histogram_tester() { return histogram_tester_; }

  MOCK_METHOD(void, OnInitialized, (), ());
  MOCK_METHOD(void, OnKeysReturned, (std::vector<std::string>), ());
  MOCK_METHOD(void,
              OnStoreKeysReturned,
              (std::optional<std::vector<std::string>>),
              ());
  MOCK_METHOD(void, OnStoreOperationComplete, (bool), ());
  MOCK_METHOD(void,
              OnImageMetadataLoaded,
              (std::optional<CachedImageMetadataProto>),
              ());

 private:
  std::unique_ptr<base::SimpleTestClock> clock_;
  raw_ptr<FakeDB<CachedImageMetadataProto>, DanglingUntriaged> db_;
  std::map<std::string, CachedImageMetadataProto> db_store_;
  std::unique_ptr<ImageMetadataStoreLevelDB> metadata_store_;

  base::HistogramTester histogram_tester_;
  base::test::TaskEnvironment task_environment_;
};

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, Initialize) {
  CreateDatabase();

  EXPECT_FALSE(metadata_store()->IsInitialized());
  InitializeDatabase();
  EXPECT_TRUE(metadata_store()->IsInitialized());
  histogram_tester().ExpectBucketCount(
      kCacheResultHistogram,
      ImageFetcherCacheResult::kMetadataStoreInitializationSucceeded, 1);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest,
       ReportsInitializationFailure) {
  CreateDatabase();
  EXPECT_CALL(*this, OnInitialized());
  metadata_store()->Initialize(base::BindOnce(
      &CachedImageFetcherImageMetadataStoreLevelDBTest::OnInitialized,
      base::Unretained(this)));

  db()->InitStatusCallback(leveldb_proto::Enums::InitStatus::kError);

  histogram_tester().ExpectBucketCount(
      kCacheResultHistogram,
      ImageFetcherCacheResult::kMetadataStoreInitializationFailed, 1);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, ReportsLoadFailure) {
  CreateDatabase();
  InitializeDatabase();
  EXPECT_CALL(*this, OnImageMetadataLoaded(testing::Eq(std::nullopt)));
  metadata_store()->LoadImageMetadata(
      kImageKey,
      base::BindOnce(&CachedImageFetcherImageMetadataStoreLevelDBTest::
                         OnImageMetadataLoaded,
                     base::Unretained(this)));

  db()->GetCallback(false);

  histogram_tester().ExpectBucketCount(
      kCacheResultHistogram, ImageFetcherCacheResult::kMetadataStoreReadFailed,
      1);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, ReportsSaveFailure) {
  CreateDatabase();
  InitializeDatabase();
  metadata_store()->SaveImageMetadata(kImageKey, kImageDataLength,
                                      /*needs_transcoding=*/false,
                                      /*expiration_interval=*/std::nullopt);

  db()->UpdateCallback(false);

  histogram_tester().ExpectBucketCount(
      kCacheResultHistogram,
      ImageFetcherCacheResult::kMetadataStoreUpdateFailed, 1);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, ReportsDeleteFailure) {
  PrepareDatabase(true);
  metadata_store()->DeleteImageMetadata(kImageKey);

  db()->UpdateCallback(false);

  histogram_tester().ExpectBucketCount(
      kCacheResultHistogram,
      ImageFetcherCacheResult::kMetadataStoreUpdateFailed, 1);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest,
       ReportsLastUsedTimeReadFailure) {
  PrepareDatabase(true);
  metadata_store()->UpdateImageMetadata(kImageKey);

  db()->GetCallback(false);

  histogram_tester().ExpectBucketCount(
      kCacheResultHistogram, ImageFetcherCacheResult::kMetadataStoreReadFailed,
      1);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest,
       ReportsLastUsedTimeWriteFailure) {
  PrepareDatabase(true);
  clock()->SetNow(clock()->Now() + base::Hours(1));
  metadata_store()->UpdateImageMetadata(kImageKey);
  db()->GetCallback(true);

  db()->UpdateCallback(false);

  histogram_tester().ExpectBucketCount(
      kCacheResultHistogram,
      ImageFetcherCacheResult::kMetadataStoreUpdateFailed, 1);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest,
       ReportsLoadKeysFailure) {
  CreateDatabase();
  InitializeDatabase();
  EXPECT_CALL(*this, OnStoreKeysReturned(testing::Eq(std::nullopt)));
  metadata_store()->GetAllKeys(base::BindOnce(
      &CachedImageFetcherImageMetadataStoreLevelDBTest::OnStoreKeysReturned,
      base::Unretained(this)));

  db()->LoadKeysCallback(false);

  histogram_tester().ExpectBucketCount(
      kCacheResultHistogram, ImageFetcherCacheResult::kMetadataStoreReadFailed,
      1);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest,
       ReportsMissingMetadataAsCacheMiss) {
  CreateDatabase();
  InitializeDatabase();
  EXPECT_CALL(*this, OnImageMetadataLoaded(testing::Eq(std::nullopt)));
  metadata_store()->LoadImageMetadata(
      kImageKey,
      base::BindOnce(&CachedImageFetcherImageMetadataStoreLevelDBTest::
                         OnImageMetadataLoaded,
                     base::Unretained(this)));
  db()->GetCallback(true);
  metadata_store()->UpdateImageMetadata(kImageKey);
  db()->GetCallback(true);

  histogram_tester().ExpectBucketCount(
      kCacheResultHistogram, ImageFetcherCacheResult::kMetadataStoreReadMiss,
      2);
  histogram_tester().ExpectBucketCount(
      kCacheResultHistogram, ImageFetcherCacheResult::kMetadataStoreReadFailed,
      0);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, SaveBeforeInit) {
  CreateDatabase();
  EXPECT_FALSE(metadata_store()->IsInitialized());
  // Start an image load before the database is initialized.
  metadata_store()->SaveImageMetadata(kImageKey, kImageDataLength,
                                      /* needs_transcoding */ false,
                                      /* expiration_interval */ std::nullopt);

  InitializeDatabase();
  EXPECT_TRUE(metadata_store()->IsInitialized());

  ASSERT_FALSE(IsDataPresent(kImageKey));
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest,
       FailedInitializationIsNotInitialized) {
  CreateDatabase();
  base::test::TestFuture<void> initialized;
  metadata_store()->Initialize(initialized.GetCallback());
  db()->InitStatusCallback(leveldb_proto::Enums::InitStatus::kError);

  ASSERT_TRUE(initialized.IsReady());
  EXPECT_FALSE(metadata_store()->IsInitialized());
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, Save) {
  CreateDatabase();
  InitializeDatabase();

  metadata_store()->SaveImageMetadata(kImageKey, kImageDataLength,
                                      /* needs_transcoding */ false,
                                      /* expiration_interval */ std::nullopt);
  AssertDataPresent(kImageKey, kImageDataLength, clock()->Now(), clock()->Now(),
                    /* needs_transcoding */ false);

  ExpirationInterval expiration_interval = base::Hours(1);
  metadata_store()->SaveImageMetadata(kImageKey, kImageDataLength,
                                      /* needs_transcoding */ true,
                                      expiration_interval);
  AssertDataPresent(kImageKey, kImageDataLength, clock()->Now(), clock()->Now(),
                    /* needs_transcoding */ true, expiration_interval);
  db()->UpdateCallback(true);
  histogram_tester().ExpectBucketCount(
      kCacheResultHistogram,
      ImageFetcherCacheResult::kMetadataStoreUpdateSucceeded, 1);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, DeleteBeforeInit) {
  PrepareDatabase(false);
  metadata_store()->DeleteImageMetadata(kImageKey);

  InitializeDatabase();
  ASSERT_TRUE(IsDataPresent(kImageKey));
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, Delete) {
  // Put some data in the database to start.
  CreateDatabase();
  InitializeDatabase();
  metadata_store()->SaveImageMetadata(kImageKey, kImageDataLength,
                                      /* needs_transcoding */ false,
                                      /* expiration_interval */ std::nullopt);
  ASSERT_TRUE(IsDataPresent(kImageKey));

  // Delete the data.
  metadata_store()->DeleteImageMetadata(kImageKey);
  RunUntilIdle();

  ASSERT_FALSE(IsDataPresent(kImageKey));
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, DeleteDifferentKey) {
  // Put some data in the database to start.
  CreateDatabase();
  InitializeDatabase();
  metadata_store()->SaveImageMetadata(kImageKey, kImageDataLength,
                                      /* needs_transcoding */ false,
                                      /* expiration_interval */ std::nullopt);
  ASSERT_TRUE(IsDataPresent(kImageKey));

  // Delete the data.
  metadata_store()->DeleteImageMetadata(kOtherImageKey);
  RunUntilIdle();

  ASSERT_TRUE(IsDataPresent(kImageKey));
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest,
       UpdateImageMetadataBeforeInit) {
  PrepareDatabase(false);

  // Call should be ignored because the store isn't initialized.
  metadata_store()->UpdateImageMetadata(kImageKey);
  RunUntilIdle();

  InitializeDatabase();
  AssertDataPresent(kImageKey, kImageDataLength, clock()->Now(), clock()->Now(),
                    /* needs_transcoding */ false);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, UpdateImageMetadata) {
  PrepareDatabase(true);

  clock()->SetNow(base::Time() + base::Hours(1));
  metadata_store()->UpdateImageMetadata(kImageKey);
  db()->GetCallback(true);
  db()->UpdateCallback(true);
  RunUntilIdle();

  AssertDataPresent(kImageKey, kImageDataLength,
                    clock()->Now() - base::Hours(1), clock()->Now(),
                    /* needs_transcoding */ false);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest,
       UpdateImageMetadataSkipsWriteWithinFreshnessWindow) {
  PrepareDatabase(true);
  const base::Time initial_time = clock()->Now();

  // Within the 15-minute freshness window, UpdateImageMetadata should skip the
  // LevelDB write.
  clock()->SetNow(initial_time + base::Minutes(10));
  metadata_store()->UpdateImageMetadata(kImageKey);
  db()->GetCallback(true);
  RunUntilIdle();

  AssertDataPresent(kImageKey, kImageDataLength, initial_time, initial_time,
                    /* needs_transcoding */ false);
  histogram_tester().ExpectBucketCount(
      kCacheResultHistogram,
      ImageFetcherCacheResult::kMetadataStoreUpdateSucceeded, 0);

  // Once the freshness window has elapsed, UpdateImageMetadata persists the
  // updated timestamp.
  clock()->SetNow(initial_time + base::Minutes(15));
  metadata_store()->UpdateImageMetadata(kImageKey);
  db()->GetCallback(true);
  db()->UpdateCallback(true);
  RunUntilIdle();

  AssertDataPresent(kImageKey, kImageDataLength, initial_time, clock()->Now(),
                    /* needs_transcoding */ false);
  histogram_tester().ExpectBucketCount(
      kCacheResultHistogram,
      ImageFetcherCacheResult::kMetadataStoreUpdateSucceeded, 1);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest,
       UpdateImageMetadataNoHits) {
  PrepareDatabase(true);

  metadata_store()->UpdateImageMetadata(kOtherImageKey);
  db()->GetCallback(true);
  RunUntilIdle();

  AssertDataPresent(kImageKey, kImageDataLength, clock()->Now(), clock()->Now(),
                    /* needs_transcoding */ false);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest,
       UpdateImageMetadataLoadFailed) {
  PrepareDatabase(true);

  metadata_store()->UpdateImageMetadata(kOtherImageKey);
  db()->GetCallback(false);
  RunUntilIdle();

  AssertDataPresent(kImageKey, kImageDataLength, clock()->Now(), clock()->Now(),
                    /* needs_transcoding */ false);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, GetAllKeysBeforeInit) {
  PrepareDatabase(false);

  EXPECT_CALL(*this, OnStoreKeysReturned(testing::Eq(std::nullopt)));
  metadata_store()->GetAllKeys(base::BindOnce(
      &CachedImageFetcherImageMetadataStoreLevelDBTest::OnStoreKeysReturned,
      base::Unretained(this)));
  RunUntilIdle();
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, GetAllKeys) {
  PrepareDatabase(true);
  metadata_store()->SaveImageMetadata(kOtherImageKey, kImageDataLength,
                                      /* needs_transcoding */ false,
                                      /* expiration_interval */ std::nullopt);

  const auto expected_keys =
      std::make_optional(std::vector<std::string>{kImageKey, kOtherImageKey});
  EXPECT_CALL(*this, OnStoreKeysReturned(expected_keys));
  metadata_store()->GetAllKeys(base::BindOnce(
      &CachedImageFetcherImageMetadataStoreLevelDBTest::OnStoreKeysReturned,
      base::Unretained(this)));
  db()->LoadKeysCallback(true);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, GetAllKeysLoadFailed) {
  PrepareDatabase(true);
  metadata_store()->SaveImageMetadata(kOtherImageKey, kImageDataLength,
                                      /* needs_transcoding */ false,
                                      /* expiration_interval */ std::nullopt);

  EXPECT_CALL(*this, OnStoreKeysReturned(testing::Eq(std::nullopt)));
  metadata_store()->GetAllKeys(base::BindOnce(
      &CachedImageFetcherImageMetadataStoreLevelDBTest::OnStoreKeysReturned,
      base::Unretained(this)));
  db()->LoadKeysCallback(false);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, GetEstimatedSize) {
  PrepareDatabase(true);
  EXPECT_EQ(5, metadata_store()->GetEstimatedSize(CacheOption::kBestEffort));

  metadata_store()->SaveImageMetadata(kOtherImageKey, 15,
                                      /* needs_transcoding */ false,
                                      base::Days(7));
  EXPECT_EQ(5, metadata_store()->GetEstimatedSize(CacheOption::kBestEffort));
  EXPECT_EQ(15,
            metadata_store()->GetEstimatedSize(CacheOption::kHoldUntilExpired));
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest,
       GarbageCollectBeforeInit) {
  PrepareDatabase(false);

  // A GC call before the db is initialized should be ignore.
  EXPECT_CALL(*this, OnKeysReturned(std::vector<std::string>()));
  RunGarbageCollection(
      base::Hours(1), base::Hours(1),
      base::BindOnce(
          &CachedImageFetcherImageMetadataStoreLevelDBTest::OnKeysReturned,
          base::Unretained(this)),
      true, 0);
  RunUntilIdle();
  ASSERT_TRUE(IsDataPresent(kImageKey));
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, GarbageCollect) {
  PrepareDatabase(true);

  metadata_store()->SaveImageMetadata(kOtherImageKey, 100,
                                      /* needs_transcoding */ false,
                                      base::Seconds(1));
  db()->UpdateCallback(true);
  EXPECT_EQ(metadata_store()->GetEstimatedSize(CacheOption::kBestEffort),
            kImageDataLength);
  EXPECT_EQ(metadata_store()->GetEstimatedSize(CacheOption::kHoldUntilExpired),
            100);

  // Calling GC with something to be collected.
  EXPECT_CALL(
      *this,
      OnKeysReturned(std::vector<std::string>({kImageKey, kOtherImageKey})));
  RunGarbageCollection(
      base::Hours(1), base::Hours(1),
      base::BindOnce(
          &CachedImageFetcherImageMetadataStoreLevelDBTest::OnKeysReturned,
          base::Unretained(this)));
  db()->LoadCallback(true);
  db()->UpdateCallback(true);

  ASSERT_FALSE(IsDataPresent(kImageKey));
  ASSERT_FALSE(IsDataPresent(kOtherImageKey));
  EXPECT_EQ(metadata_store()->GetEstimatedSize(CacheOption::kBestEffort), 0);
  EXPECT_EQ(metadata_store()->GetEstimatedSize(CacheOption::kHoldUntilExpired),
            0);
  histogram_tester().ExpectBucketCount("ImageFetcher.CacheSize.BestEffort", 0,
                                       1);
  histogram_tester().ExpectBucketCount(
      "ImageFetcher.CacheMetadataCount.BestEffort", 0, 1);
  histogram_tester().ExpectBucketCount(
      "ImageFetcher.CacheSize.HoldUntilExpired", 0, 1);
  histogram_tester().ExpectBucketCount(
      "ImageFetcher.CacheMetadataCount.HoldUntilExpired", 0, 1);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, GarbageCollectNoHits) {
  PrepareDatabase(true);
  EXPECT_CALL(*this, OnKeysReturned(std::vector<std::string>()));

  // Run GC without moving the clock forward, should result in no hits.
  RunGarbageCollection(
      base::Hours(0), base::Hours(1),
      base::BindOnce(
          &CachedImageFetcherImageMetadataStoreLevelDBTest::OnKeysReturned,
          base::Unretained(this)));
  db()->LoadCallback(true);
  db()->UpdateCallback(true);

  ASSERT_TRUE(IsDataPresent(kImageKey));

  histogram_tester().ExpectBucketCount("ImageFetcher.CacheSize.BestEffort",
                                       0 /*kb*/, 1);
  histogram_tester().ExpectBucketCount(
      "ImageFetcher.CacheMetadataCount.BestEffort", 1, 1);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest,
       GarbageCollectWithBytesProvided) {
  PrepareDatabase(true);

  // Insert an item one our later.
  clock()->SetNow(clock()->Now() + base::Hours(1));
  metadata_store()->SaveImageMetadata(kOtherImageKey, kImageDataLength,
                                      /* needs_transcoding */ false,
                                      /* expiration_interval*/ std::nullopt);
  clock()->SetNow(clock()->Now() - base::Hours(1));
  ASSERT_TRUE(IsDataPresent(kOtherImageKey));

  EXPECT_CALL(*this, OnKeysReturned(std::vector<std::string>({kImageKey})));

  // Run GC without moving the clock forward, should result in no hits.
  // Byte limit set so the one garbage collected should be enough. The older
  // entry should be gc'd kImageKey, the other should stay kOtherImageKey.
  RunGarbageCollection(
      base::Hours(1), base::Hours(1),
      base::BindOnce(
          &CachedImageFetcherImageMetadataStoreLevelDBTest::OnKeysReturned,
          base::Unretained(this)),
      true, 5);
  db()->LoadCallback(true);
  db()->UpdateCallback(true);

  ASSERT_FALSE(IsDataPresent(kImageKey));
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest,
       GarbageCollectNoHitsButBytesProvided) {
  PrepareDatabase(true);
  EXPECT_CALL(*this, OnKeysReturned(std::vector<std::string>({kImageKey})));

  // Run GC without moving the clock forward, should result in no hits.
  // Run GC with a byte limit of 0, everything should go.
  RunGarbageCollection(
      base::Hours(0), base::Hours(1),
      base::BindOnce(
          &CachedImageFetcherImageMetadataStoreLevelDBTest::OnKeysReturned,
          base::Unretained(this)),
      true, 0);
  db()->LoadCallback(true);
  db()->UpdateCallback(true);

  ASSERT_FALSE(IsDataPresent(kImageKey));
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest,
       GarbageCollectLoadFailed) {
  PrepareDatabase(true);
  EXPECT_CALL(*this, OnKeysReturned(std::vector<std::string>()));

  // Run GC but loading the entries failed, should return an empty list.
  RunGarbageCollection(
      base::Hours(1), base::Hours(1),
      base::BindOnce(
          &CachedImageFetcherImageMetadataStoreLevelDBTest::OnKeysReturned,
          base::Unretained(this)));
  db()->LoadCallback(false);
  ASSERT_TRUE(IsDataPresent(kImageKey));
  histogram_tester().ExpectBucketCount(
      kCacheResultHistogram, ImageFetcherCacheResult::kMetadataStoreReadFailed,
      1);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest,
       GarbageCollectUpdateFailed) {
  PrepareDatabase(true);
  EXPECT_CALL(*this, OnKeysReturned(std::vector<std::string>()));
  RunGarbageCollection(
      base::Hours(1), base::Hours(1),
      base::BindOnce(
          &CachedImageFetcherImageMetadataStoreLevelDBTest::OnKeysReturned,
          base::Unretained(this)));
  db()->LoadCallback(true);
  db()->UpdateCallback(false);
  // Update failed only simulates the callback, not the actual data behavior.
  histogram_tester().ExpectBucketCount(
      kCacheResultHistogram,
      ImageFetcherCacheResult::kMetadataStoreUpdateFailed, 1);
}

TEST_F(CachedImageFetcherImageMetadataStoreLevelDBTest, LoadImageMetadata) {
  PrepareDatabase(true);
  metadata_store()->SaveImageMetadata(kOtherImageKey, kImageDataLength,
                                      /* needs_transcoding */ true,
                                      /* expiration_interval*/ std::nullopt);

  EXPECT_CALL(*this, OnImageMetadataLoaded(testing::Optional(testing::Property(
                         &CachedImageMetadataProto::key, kOtherImageKey))));
  metadata_store()->LoadImageMetadata(
      kOtherImageKey,
      base::BindOnce(&CachedImageFetcherImageMetadataStoreLevelDBTest::
                         OnImageMetadataLoaded,
                     base::Unretained(this)));
  db()->GetCallback(true);
  histogram_tester().ExpectBucketCount(
      kCacheResultHistogram,
      ImageFetcherCacheResult::kMetadataStoreReadSucceeded, 1);
}

}  // namespace image_fetcher
