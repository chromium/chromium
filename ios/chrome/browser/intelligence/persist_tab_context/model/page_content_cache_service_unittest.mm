// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/persist_tab_context/model/page_content_cache_service.h"

#import <cstdint>
#import <memory>
#import <optional>
#import <string>

#import "base/files/file_path.h"
#import "base/files/file_util.h"
#import "base/files/scoped_temp_dir.h"
#import "base/functional/bind.h"
#import "base/task/thread_pool/thread_pool_instance.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "base/time/time.h"
#import "components/optimization_guide/core/optimization_guide_proto_util.h"
#import "components/optimization_guide/proto/features/common_quality_data.pb.h"
#import "components/os_crypt/async/browser/os_crypt_async.h"
#import "components/os_crypt/async/browser/test_utils.h"
#import "components/page_content_annotations/core/page_content_annotations_features.h"
#import "components/page_content_annotations/core/page_content_cache.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {

constexpr base::TimeDelta kMaxContextAge = base::Days(7);

optimization_guide::proto::PageContext CreateTestPageContext(
    const std::string& title) {
  optimization_guide::proto::PageContext page_context;
  page_context.mutable_annotated_page_content()->set_version(
      optimization_guide::kAnnotatedPageContentVersion);
  page_context.mutable_annotated_page_content()
      ->mutable_main_frame_data()
      ->set_title(title);
  return page_context;
}

class PageContentCacheServiceTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    storage_path_ = temp_dir_.GetPath().Append("persisted_tab_contexts_db");
    os_crypt_async_ = os_crypt_async::GetTestOSCryptAsyncForTesting();
  }

  // Enables `kPersistTabContext` with SQLite storage and `kPageContentCache`.
  void EnableSQLitePageContentCache() {
    feature_list_.InitWithFeaturesAndParameters(
        {{kPersistTabContext, {{kPersistTabContextStorageParam, "1"}}},
         {page_content_annotations::features::kPageContentCache, {}}},
        {});
  }

  // Creates `service_` using `storage_path_`.
  void CreateService() {
    service_ = std::make_unique<PageContentCacheService>(
        os_crypt_async_.get(), storage_path_, kMaxContextAge);
  }

  // Seeds a persisted SQLite `PageContentCache` entry on disk at
  // `storage_path_` and closes the database before returning.
  void SeedPageContentCacheOnDisk(int64_t tab_id, const std::string& title) {
    ASSERT_TRUE(base::CreateDirectory(storage_path_));
    {
      page_content_annotations::PageContentCache seed_cache(
          os_crypt_async_.get(), storage_path_, kMaxContextAge);
      seed_cache.CachePageContent(tab_id, GURL("https://example.com/"),
                                  base::Time::Now(), base::Time::Now(),
                                  CreateTestPageContext(title));
      base::test::TestFuture<
          std::optional<optimization_guide::proto::PageContext>>
          seeded_future;
      seed_cache.GetPageContentForTab(tab_id, seeded_future.GetCallback());
      ASSERT_TRUE(seeded_future.Take().has_value());
    }
    base::ThreadPoolInstance::Get()->FlushForTesting();
  }

  // Queries `service_` for `tab_id`.
  std::optional<optimization_guide::proto::PageContext> GetPageContentForTab(
      int64_t tab_id) {
    base::test::TestFuture<
        std::optional<optimization_guide::proto::PageContext>>
        future;
    service_->GetPageContentForTab(tab_id, future.GetCallback());
    return future.Take();
  }

  // Declared before `task_environment_` so feature overrides, temp dir, and
  // OSCryptAsync outlive all background tasks.
  base::test::ScopedFeatureList feature_list_;
  base::ScopedTempDir temp_dir_;
  base::FilePath storage_path_;
  std::unique_ptr<os_crypt_async::OSCryptAsync> os_crypt_async_;
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<PageContentCacheService> service_;
};

// Tests that `DeleteAllEntries()` removes all cached entries and invokes its
// callback once the cache is initialized.
TEST_F(PageContentCacheServiceTest, DeleteAllEntriesWhenInitialized) {
  EnableSQLitePageContentCache();
  CreateService();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return service_->IsCacheInitialized(); }));

  const base::Time now = base::Time::Now();
  service_->CachePageContent(/*tab_id=*/1, GURL("https://example.com/1"), now,
                             now, CreateTestPageContext("first title"));
  service_->CachePageContent(/*tab_id=*/2, GURL("https://example.com/2"), now,
                             now, CreateTestPageContext("second title"));
  ASSERT_TRUE(GetPageContentForTab(/*tab_id=*/1).has_value());
  ASSERT_TRUE(GetPageContentForTab(/*tab_id=*/2).has_value());

  base::test::TestFuture<void> delete_future;
  service_->DeleteAllEntries(delete_future.GetCallback());
  EXPECT_TRUE(delete_future.Wait());

  EXPECT_FALSE(GetPageContentForTab(/*tab_id=*/1).has_value());
  EXPECT_FALSE(GetPageContentForTab(/*tab_id=*/2).has_value());
}

// Tests that `DeleteAllEntries()` calls made before cache initialization
// completes are queued, flushed once initialized, and delete pre-existing
// entries on disk.
TEST_F(PageContentCacheServiceTest, DeleteAllEntriesQueuedBeforeInit) {
  EnableSQLitePageContentCache();
  ASSERT_NO_FATAL_FAILURE(
      SeedPageContentCacheOnDisk(/*tab_id=*/1, "prior session title"));

  CreateService();
  EXPECT_FALSE(service_->IsCacheInitialized());

  base::test::TestFuture<void> first_delete_future;
  base::test::TestFuture<void> second_delete_future;
  service_->DeleteAllEntries(first_delete_future.GetCallback());
  service_->DeleteAllEntries(second_delete_future.GetCallback());

  EXPECT_TRUE(first_delete_future.Wait());
  EXPECT_TRUE(second_delete_future.Wait());
  EXPECT_TRUE(service_->IsCacheInitialized());
  EXPECT_FALSE(GetPageContentForTab(/*tab_id=*/1).has_value());
}

// Tests that `DeleteAllEntries()` invokes its callback immediately when
// `kPersistTabContext` is disabled.
TEST_F(PageContentCacheServiceTest, DeleteAllEntriesWhenFeatureDisabled) {
  feature_list_.InitWithFeatures({}, {kPersistTabContext, kSmartTabGrouping});
  CreateService();
  EXPECT_FALSE(service_->IsCacheInitialized());

  bool callback_called = false;
  service_->DeleteAllEntries(
      base::BindOnce([](bool* called) { *called = true; }, &callback_called));

  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(service_->IsCacheInitialized());
}

// Tests that `DeleteAllEntries()` invokes its callback immediately when
// filesystem storage is configured instead of SQLite.
TEST_F(PageContentCacheServiceTest,
       DeleteAllEntriesWhenUsingFilesystemStorage) {
  feature_list_.InitAndEnableFeatureWithParameters(
      kPersistTabContext, {{kPersistTabContextStorageParam, "0"}});
  CreateService();
  EXPECT_FALSE(service_->IsCacheInitialized());

  bool callback_called = false;
  service_->DeleteAllEntries(
      base::BindOnce([](bool* called) { *called = true; }, &callback_called));

  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(service_->IsCacheInitialized());
}

}  // namespace
