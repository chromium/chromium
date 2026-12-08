// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/thumbnail/cc/thumbnail_cache.h"

#include "base/files/file_util.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "cc/resources/ui_resource_client.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/android/ui_android_export.h"
#include "ui/display/screen.h"
#include "ui/display/screen_base.h"

namespace thumbnail {
namespace {

constexpr int kKiB = 1024;
constexpr int kN32PixelSize = 4;
constexpr int kDefaultCacheSize = 3;
constexpr int kCompressionQueueMaxSize = 2;
constexpr int kWriteQueueMaxSize = 2;

class MockUIResourceProvider : public ui::UIResourceProvider {
 public:
  MOCK_METHOD(cc::UIResourceId,
              CreateUIResource,
              (cc::UIResourceClient*),
              (override));
  MOCK_METHOD(void, DeleteUIResource, (cc::UIResourceId), (override));
  MOCK_METHOD(bool, SupportsETC1NonPowerOfTwo, (), (const, override));

  base::WeakPtr<UIResourceProvider> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<MockUIResourceProvider> weak_factory_{this};
};

}  // namespace

class ThumbnailCacheTest : public ::testing::Test {
 protected:
  void SetUp() override {
    if (!display::Screen::Get()) {
      screen_.display_list().AddDisplay({1, gfx::Rect(16 * kKiB, 16 * kKiB)},
                                        display::DisplayList::Type::PRIMARY);
      display::Screen::SetScreenInstance(&screen_);
      installed_screen_ = true;
    }
    thumbnail_cache_ = std::make_unique<ThumbnailCache>(
        kDefaultCacheSize, kCompressionQueueMaxSize, kWriteQueueMaxSize,
        /*save_jpeg_thumbnails=*/true);
    thumbnail_cache_->SetUIResourceProvider(ui_resource_provider_.GetWeakPtr());

    EXPECT_CALL(ui_resource_provider_, CreateUIResource(::testing::_))
        .WillRepeatedly(::testing::Return(1));
  }

  void TearDown() override {
    if (installed_screen_) {
      display::Screen::SetScreenInstance(nullptr);
    }
  }

  ThumbnailCache& thumbnail_cache() { return *thumbnail_cache_; }
  void RecordCacheMetrics() { thumbnail_cache_->RecordCacheMetrics(); }

  content::BrowserTaskEnvironment task_environment_;

 private:
  display::ScreenBase screen_;
  bool installed_screen_ = false;
  MockUIResourceProvider ui_resource_provider_;
  std::unique_ptr<ThumbnailCache> thumbnail_cache_;
};

// TODO(crbug.com/40885026): Tests are being added in the process of refactoring
// and optimizing the ThumbnailCache for modern usage add more tests here.

TEST_F(ThumbnailCacheTest, PruneCache) {
  constexpr int kTabId1 = 1;
  constexpr int kTabId2 = 2;
  constexpr int kDimension = 16;
  SkBitmap bitmap;
  ASSERT_TRUE(bitmap.tryAllocN32Pixels(kDimension * kKiB, kDimension));
  bitmap.setImmutable();

  thumbnail_cache().UpdateVisibleIds(std::vector<TabId>({kTabId1, kTabId2}),
                                     -1);
  EXPECT_TRUE(thumbnail_cache().CheckAndUpdateThumbnailMetaData(
      kTabId1, GURL("https://www.foo.com/"), /*force_update=*/false));
  std::unique_ptr<ThumbnailCaptureTracker, base::OnTaskRunnerDeleter> tracker1(
      new ThumbnailCaptureTracker(base::DoNothing()),
      base::OnTaskRunnerDeleter(
          base::SequencedTaskRunner::GetCurrentDefault()));
  thumbnail_cache().Put(kTabId1, std::move(tracker1), bitmap,
                        /*thumbnail_scale=*/1.0f);

  EXPECT_TRUE(thumbnail_cache().CheckAndUpdateThumbnailMetaData(
      kTabId2, GURL("https://www.bar.com/"), /*force_update=*/false));
  std::unique_ptr<ThumbnailCaptureTracker, base::OnTaskRunnerDeleter> tracker2(
      new ThumbnailCaptureTracker(base::DoNothing()),
      base::OnTaskRunnerDeleter(
          base::SequencedTaskRunner::GetCurrentDefault()));
  thumbnail_cache().Put(kTabId2, std::move(tracker2), bitmap,
                        /*thumbnail_scale=*/1.0f);

  EXPECT_TRUE(thumbnail_cache().Get(kTabId1, false));
  EXPECT_TRUE(thumbnail_cache().Get(kTabId2, false));

  thumbnail_cache().UpdateVisibleIds({kTabId1, kTabId2}, kTabId1);
  EXPECT_TRUE(thumbnail_cache().Get(kTabId1, false));
  EXPECT_TRUE(thumbnail_cache().Get(kTabId2, false));

  thumbnail_cache().UpdateVisibleIds({kTabId1, kTabId2}, -1);
  EXPECT_TRUE(thumbnail_cache().Get(kTabId1, false));
  EXPECT_TRUE(thumbnail_cache().Get(kTabId2, false));

  thumbnail_cache().UpdateVisibleIds({kTabId2}, kTabId1);
  EXPECT_FALSE(thumbnail_cache().Get(kTabId1, false));
  EXPECT_TRUE(thumbnail_cache().Get(kTabId2, false));

  thumbnail_cache().UpdateVisibleIds({kTabId1}, kTabId1);
  // The thumbnail will not be paged in yet although will be scheduled.
  EXPECT_FALSE(thumbnail_cache().Get(kTabId1, false));
  EXPECT_FALSE(thumbnail_cache().Get(kTabId2, false));
}

TEST_F(ThumbnailCacheTest, MetricsEmission) {
  base::HistogramTester histograms;
  histograms.ExpectTotalCount("Android.ThumbnailCache.InMemoryCacheEntries", 0);
  histograms.ExpectTotalCount("Android.ThumbnailCache.InMemoryCacheSize", 0);

  SkBitmap bitmap;
  constexpr int kTabId = 4;
  constexpr int kDimension = 4;
  ASSERT_TRUE(bitmap.tryAllocN32Pixels(kDimension * kKiB, kDimension));
  bitmap.setImmutable();
  thumbnail_cache().UpdateVisibleIds(std::vector<TabId>({kTabId}), -1);
  EXPECT_TRUE(thumbnail_cache().CheckAndUpdateThumbnailMetaData(
      kTabId, GURL("https://www.foo.com/"), /*force_update=*/false));
  std::unique_ptr<ThumbnailCaptureTracker, base::OnTaskRunnerDeleter> tracker(
      new ThumbnailCaptureTracker(base::DoNothing()),
      base::OnTaskRunnerDeleter(
          base::SequencedTaskRunner::GetCurrentDefault()));
  thumbnail_cache().Put(kTabId, std::move(tracker), bitmap,
                        /*thumbnail_scale=*/1.0f);
  RecordCacheMetrics();

  histograms.ExpectTotalCount("Android.ThumbnailCache.InMemoryCacheEntries", 1);
  histograms.ExpectTotalCount("Android.ThumbnailCache.InMemoryCacheSize", 1);
  histograms.ExpectUniqueSample("Android.ThumbnailCache.InMemoryCacheEntries",
                                1, 1);
  histograms.ExpectUniqueSample("Android.ThumbnailCache.InMemoryCacheSize",
                                kDimension * kDimension * kN32PixelSize, 1);
}

TEST_F(ThumbnailCacheTest, PutWithoutUIResourceProvider) {
  constexpr int kTabId = 1;
  constexpr int kDimension = 16;
  SkBitmap bitmap;
  ASSERT_TRUE(bitmap.tryAllocN32Pixels(kDimension * kKiB, kDimension));
  bitmap.setImmutable();

  thumbnail_cache().SetUIResourceProvider(nullptr);
  thumbnail_cache().UpdateVisibleIds(std::vector<TabId>({kTabId}), -1);
  EXPECT_TRUE(thumbnail_cache().CheckAndUpdateThumbnailMetaData(
      kTabId, GURL("https://www.foo.com/"), /*force_update=*/false));

  bool jpeg_finished_called = false;
  bool jpeg_success = false;

  std::unique_ptr<ThumbnailCaptureTracker, base::OnTaskRunnerDeleter> tracker(
      new ThumbnailCaptureTracker(base::DoNothing()),
      base::OnTaskRunnerDeleter(
          base::SequencedTaskRunner::GetCurrentDefault()));

  base::RunLoop loop;
  tracker->AddOnJpegFinishedCallback(base::BindOnce(
      [](bool* called, bool* success_out, base::OnceClosure quit_loop,
         bool success) {
        *called = true;
        *success_out = success;
        std::move(quit_loop).Run();
      },
      &jpeg_finished_called, &jpeg_success, loop.QuitClosure()));

  thumbnail_cache().Put(kTabId, std::move(tracker), bitmap,
                        /*thumbnail_scale=*/1.0f);

  // Without a UI resource provider, the thumbnail is not added to the in-memory
  // cache.
  EXPECT_FALSE(thumbnail_cache().Get(kTabId, false));

  // Since it didn't fail synchronously, the JPEG completion callback should not
  // have been called yet.
  EXPECT_FALSE(jpeg_finished_called);

  loop.Run();

  // Eventually, the JPEG compression should finish successfully.
  EXPECT_TRUE(jpeg_finished_called);
  EXPECT_TRUE(jpeg_success);
}

TEST_F(ThumbnailCacheTest, InvalidateIfChanged) {
  constexpr int kTabId1 = 1;
  constexpr int kDimension = 16;
  SkBitmap bitmap;
  ASSERT_TRUE(bitmap.tryAllocN32Pixels(kDimension * kKiB, kDimension));
  bitmap.setImmutable();

  thumbnail_cache().UpdateVisibleIds(std::vector<TabId>({kTabId1}), -1);
  GURL url("https://www.foo.com/");
  EXPECT_TRUE(thumbnail_cache().CheckAndUpdateThumbnailMetaData(
      kTabId1, url, /*force_update=*/false));
  std::unique_ptr<ThumbnailCaptureTracker, base::OnTaskRunnerDeleter> tracker1(
      new ThumbnailCaptureTracker(base::DoNothing()),
      base::OnTaskRunnerDeleter(
          base::SequencedTaskRunner::GetCurrentDefault()));
  thumbnail_cache().Put(kTabId1, std::move(tracker1), bitmap,
                        /*thumbnail_scale=*/1.0f);

  EXPECT_TRUE(thumbnail_cache().Get(kTabId1, false));

  thumbnail_cache().InvalidateThumbnailIfChanged(kTabId1, url);
  EXPECT_TRUE(thumbnail_cache().Get(kTabId1, false));

  thumbnail_cache().InvalidateThumbnailIfChanged(kTabId1, GURL());
  EXPECT_TRUE(thumbnail_cache().Get(kTabId1, false));

  thumbnail_cache().InvalidateThumbnailIfChanged(kTabId1,
                                                 GURL("https://www.bar.com/"));
  EXPECT_FALSE(thumbnail_cache().Get(kTabId1, false));
}

TEST_F(ThumbnailCacheTest, DecompressEtc1ThumbnailFromFile) {
  static constexpr int kTabId = 42;
  static constexpr int kMissingTabId = 404;
  static constexpr int kDimension = 16;
  SkBitmap bitmap;
  ASSERT_TRUE(bitmap.tryAllocN32Pixels(kDimension, kDimension));
  bitmap.eraseColor(SK_ColorRED);
  bitmap.setImmutable();

  thumbnail_cache().UpdateVisibleIds(std::vector<TabId>({kTabId}), -1);
  EXPECT_TRUE(thumbnail_cache().CheckAndUpdateThumbnailMetaData(
      kTabId, GURL("https://www.foo.com/"), /*force_update=*/false));
  std::unique_ptr<ThumbnailCaptureTracker, base::OnTaskRunnerDeleter> tracker(
      new ThumbnailCaptureTracker(base::DoNothing()),
      base::OnTaskRunnerDeleter(
          base::SequencedTaskRunner::GetCurrentDefault()));
  thumbnail_cache().Put(kTabId, std::move(tracker), bitmap,
                        /*thumbnail_scale=*/1.0f);
  task_environment_.RunUntilIdle();

  {
    base::RunLoop loop;
    thumbnail_cache().DecompressEtc1ThumbnailFromFile(
        kTabId, base::BindOnce([](bool success, const SkBitmap& decompressed) {
                  EXPECT_TRUE(success);
                  EXPECT_FALSE(decompressed.empty());
                  EXPECT_EQ(decompressed.width(), kDimension);
                  EXPECT_EQ(decompressed.height(), kDimension);
                }).Then(loop.QuitClosure()));
    loop.Run();
  }

  {
    base::RunLoop loop;
    thumbnail_cache().DecompressEtc1ThumbnailFromFile(
        kMissingTabId,
        base::BindOnce([](bool success, const SkBitmap& decompressed) {
          EXPECT_FALSE(success);
          EXPECT_TRUE(decompressed.empty());
        }).Then(loop.QuitClosure()));
    loop.Run();
  }

  thumbnail_cache().Remove(kTabId);
  task_environment_.RunUntilIdle();
}

TEST_F(ThumbnailCacheTest, RemapMovesFilesEvictsCacheAndMovesMetaData) {
  constexpr TabId kOldTabId = 71;
  constexpr TabId kNewTabId = 72;
  constexpr int kDimension = 16;
  const GURL url("https://www.remap.test/");

  SkBitmap bitmap;
  ASSERT_TRUE(bitmap.tryAllocN32Pixels(kDimension, kDimension));
  bitmap.eraseColor(SK_ColorGREEN);
  bitmap.setImmutable();

  thumbnail_cache().SetCaptureMinRequestTimeForTesting(60000);
  thumbnail_cache().UpdateVisibleIds({kOldTabId}, -1);
  ASSERT_TRUE(thumbnail_cache().CheckAndUpdateThumbnailMetaData(
      kOldTabId, url, /*force_update=*/false));

  base::test::TestFuture<bool> put_jpeg_future;
  std::unique_ptr<ThumbnailCaptureTracker, base::OnTaskRunnerDeleter>
      put_tracker(new ThumbnailCaptureTracker(base::DoNothing()),
                  base::OnTaskRunnerDeleter(
                      base::SequencedTaskRunner::GetCurrentDefault()));
  put_tracker->AddOnJpegFinishedCallback(put_jpeg_future.GetCallback());
  thumbnail_cache().Put(kOldTabId, std::move(put_tracker), bitmap,
                        /*thumbnail_scale=*/1.0f);
  EXPECT_TRUE(put_jpeg_future.Get());
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(thumbnail_cache().Get(kOldTabId, /*force_disk_read=*/false));

  base::HistogramTester histograms;
  base::test::TestFuture<bool> remap_jpeg_future;
  std::unique_ptr<ThumbnailCaptureTracker, base::OnTaskRunnerDeleter>
      remap_tracker(new ThumbnailCaptureTracker(base::DoNothing()),
                    base::OnTaskRunnerDeleter(
                        base::SequencedTaskRunner::GetCurrentDefault()));
  remap_tracker->AddOnJpegFinishedCallback(remap_jpeg_future.GetCallback());

  thumbnail_cache().Remap(kOldTabId, kNewTabId, std::move(remap_tracker));

  // In-memory entry for old tab is evicted and metadata moved to new tab.
  EXPECT_FALSE(thumbnail_cache().Get(kOldTabId, /*force_disk_read=*/false));
  EXPECT_FALSE(thumbnail_cache().CheckAndUpdateThumbnailMetaData(
      kNewTabId, url, /*force_update=*/false));
  EXPECT_TRUE(thumbnail_cache().CheckAndUpdateThumbnailMetaData(
      kOldTabId, url, /*force_update=*/false));

  EXPECT_TRUE(remap_jpeg_future.Get());
  task_environment_.RunUntilIdle();
  histograms.ExpectUniqueSample("Android.ThumbnailCache.UndoRemapResult", true,
                                1);

  base::FilePath cache_dir = ThumbnailCache::GetCacheDirectory();
  EXPECT_FALSE(base::PathExists(
      cache_dir.Append(base::NumberToString(kOldTabId)).AddExtension(".jpeg")));
  EXPECT_TRUE(base::PathExists(
      cache_dir.Append(base::NumberToString(kNewTabId)).AddExtension(".jpeg")));

  {
    base::test::TestFuture<bool, const SkBitmap&> decompress_new_future;
    thumbnail_cache().DecompressEtc1ThumbnailFromFile(
        kNewTabId, decompress_new_future.GetCallback());
    EXPECT_TRUE(decompress_new_future.Get<0>());
    EXPECT_FALSE(decompress_new_future.Get<1>().empty());
  }
  {
    base::test::TestFuture<bool, const SkBitmap&> decompress_old_future;
    thumbnail_cache().DecompressEtc1ThumbnailFromFile(
        kOldTabId, decompress_old_future.GetCallback());
    EXPECT_FALSE(decompress_old_future.Get<0>());
  }

  thumbnail_cache().Remove(kOldTabId);
  thumbnail_cache().Remove(kNewTabId);
  task_environment_.RunUntilIdle();
}

TEST_F(ThumbnailCacheTest, RemapMissingFilesSignalsFailureAndRecordsMetric) {
  constexpr TabId kMissingOldTabId = 73;
  constexpr TabId kNewTabId = 74;
  thumbnail_cache().Remove(kMissingOldTabId);
  thumbnail_cache().Remove(kNewTabId);
  task_environment_.RunUntilIdle();

  const GURL stale_url("https://www.stale.test/");
  thumbnail_cache().SetCaptureMinRequestTimeForTesting(60000);
  ASSERT_TRUE(thumbnail_cache().CheckAndUpdateThumbnailMetaData(
      kNewTabId, stale_url, /*force_update=*/false));
  base::FilePath cache_dir = ThumbnailCache::GetCacheDirectory();
  ASSERT_TRUE(base::CreateDirectory(cache_dir));
  base::FilePath stale_etc1 = cache_dir.Append(base::NumberToString(kNewTabId));
  base::FilePath stale_jpeg = stale_etc1.AddExtension(".jpeg");
  ASSERT_TRUE(base::WriteFile(stale_etc1, "stale_etc1"));
  ASSERT_TRUE(base::WriteFile(stale_jpeg, "stale_jpeg"));

  base::HistogramTester histograms;
  base::test::TestFuture<bool> remap_jpeg_future;
  std::unique_ptr<ThumbnailCaptureTracker, base::OnTaskRunnerDeleter>
      remap_tracker(new ThumbnailCaptureTracker(base::DoNothing()),
                    base::OnTaskRunnerDeleter(
                        base::SequencedTaskRunner::GetCurrentDefault()));
  remap_tracker->AddOnJpegFinishedCallback(remap_jpeg_future.GetCallback());

  thumbnail_cache().Remap(kMissingOldTabId, kNewTabId,
                          std::move(remap_tracker));

  EXPECT_FALSE(remap_jpeg_future.Get());
  task_environment_.RunUntilIdle();
  histograms.ExpectUniqueSample("Android.ThumbnailCache.UndoRemapResult", false,
                                1);
  EXPECT_FALSE(base::PathExists(stale_etc1));
  EXPECT_FALSE(base::PathExists(stale_jpeg));
  EXPECT_TRUE(thumbnail_cache().CheckAndUpdateThumbnailMetaData(
      kNewTabId, stale_url, /*force_update=*/false));

  thumbnail_cache().Remove(kNewTabId);
  task_environment_.RunUntilIdle();
}

TEST_F(ThumbnailCacheTest, RemapWithoutSaveJpegThumbnailsSignalsFailure) {
  constexpr TabId kOldTabId = 75;
  constexpr TabId kNewTabId = 76;
  ThumbnailCache cache(kDefaultCacheSize, kCompressionQueueMaxSize,
                       kWriteQueueMaxSize, /*save_jpeg_thumbnails=*/false);

  base::HistogramTester histograms;
  base::test::TestFuture<bool> remap_jpeg_future;
  std::unique_ptr<ThumbnailCaptureTracker, base::OnTaskRunnerDeleter>
      remap_tracker(new ThumbnailCaptureTracker(base::DoNothing()),
                    base::OnTaskRunnerDeleter(
                        base::SequencedTaskRunner::GetCurrentDefault()));
  remap_tracker->AddOnJpegFinishedCallback(remap_jpeg_future.GetCallback());

  cache.Remap(kOldTabId, kNewTabId, std::move(remap_tracker));

  EXPECT_TRUE(remap_jpeg_future.IsReady());
  EXPECT_FALSE(remap_jpeg_future.Get());
  histograms.ExpectTotalCount("Android.ThumbnailCache.UndoRemapResult", 0);
}

}  // namespace thumbnail
