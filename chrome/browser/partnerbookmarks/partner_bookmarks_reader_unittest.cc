// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/partnerbookmarks/partner_bookmarks_reader.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/favicon/large_icon_service_factory.h"
#include "chrome/browser/partnerbookmarks/partner_bookmarks_shim.h"
#include "chrome/test/base/testing_profile.h"
#include "components/favicon/core/test/mock_large_icon_service.h"
#include "components/favicon_base/favicon_callback.h"
#include "components/favicon_base/favicon_types.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

using ::testing::_;
using ::testing::StrictMock;

}  // namespace

class PartnerBookmarksReaderTest : public testing::Test {
 protected:
  using FaviconFetchResult = PartnerBookmarksReader::FaviconFetchResult;
  using FaviconFetchedCallback = PartnerBookmarksReader::FaviconFetchedCallback;

  void SetUp() override {
    TestingProfile::Builder profile_builder;
    profile_builder.AddTestingFactory(
        LargeIconServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext*)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<StrictMock<favicon::MockLargeIconService>>();
        }));
    profile_ = profile_builder.Build();
    mock_large_icon_service_ =
        static_cast<StrictMock<favicon::MockLargeIconService>*>(
            LargeIconServiceFactory::GetForBrowserContext(profile_.get()));
  }

  void TearDown() override {
    mock_large_icon_service_ = nullptr;
    PartnerBookmarksShim::ClearInBrowserContextForTesting(profile_.get());
    PartnerBookmarksShim::ResetForTesting();
    profile_.reset();
  }

  PartnerBookmarksReader* CreateReader() {
    PartnerBookmarksShim* shim =
        PartnerBookmarksShim::BuildForBrowserContext(profile_.get());
    return new PartnerBookmarksReader(shim, profile_.get());
  }

  void CallGetFavicon(PartnerBookmarksReader* reader,
                      const GURL& page_url,
                      bool fallback_to_server,
                      FaviconFetchedCallback callback) {
    constexpr int kDesiredFaviconSizePx = 32;
    reader->GetFavicon(page_url, profile_.get(), fallback_to_server,
                       kDesiredFaviconSizePx, std::move(callback));
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<StrictMock<favicon::MockLargeIconService>> mock_large_icon_service_;
};

TEST_F(PartnerBookmarksReaderTest,
       DestroyWhileGetFaviconUiTaskPendingDropsCallback) {
  PartnerBookmarksReader* reader = CreateReader();
  bool callback_called = false;

  CallGetFavicon(reader, GURL("https://example.com/"),
                 /*fallback_to_server=*/false,
                 base::BindLambdaForTesting(
                     [&](FaviconFetchResult) { callback_called = true; }));

  // Destroy before the posted UI task (GetFaviconImpl) executes.
  reader->Destroy();
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(callback_called);
}

TEST_F(PartnerBookmarksReaderTest,
       DestroyWhileServerFaviconFetchInFlightDropsCallback) {
  PartnerBookmarksReader* reader = CreateReader();
  bool callback_called = false;
  favicon_base::GoogleFaviconServerCallback server_callback;

  EXPECT_CALL(*mock_large_icon_service_,
              GetLargeIconRawBitmapOrFallbackStyleForPageUrl(_, _, _, _, _))
      .WillOnce([](const GURL&, int, int,
                   favicon_base::LargeIconCallback callback,
                   base::CancelableTaskTracker*) {
        // Return an empty (invalid) bitmap to trigger server fallback.
        std::move(callback).Run(favicon_base::LargeIconResult(
            favicon_base::FaviconRawBitmapResult()));
        return base::CancelableTaskTracker::kBadTaskId;
      });

  EXPECT_CALL(
      *mock_large_icon_service_,
      GetLargeIconOrFallbackStyleFromGoogleServerSkippingLocalCache(_, _, _, _))
      .WillOnce([&](const GURL&, bool, const net::NetworkTrafficAnnotationTag&,
                    favicon_base::GoogleFaviconServerCallback callback) {
        server_callback = std::move(callback);
      });

  CallGetFavicon(reader, GURL("https://example.com/"),
                 /*fallback_to_server=*/true,
                 base::BindLambdaForTesting(
                     [&](FaviconFetchResult) { callback_called = true; }));

  task_environment_.RunUntilIdle();
  ASSERT_TRUE(server_callback);

  // Destroy the reader while the server fetch callback is still in flight.
  reader->Destroy();

  // Invoking the server callback after Destroy must be safely ignored.
  std::move(server_callback)
      .Run(favicon_base::GoogleFaviconServerRequestStatus::
               FAILURE_CONNECTION_ERROR);
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(callback_called);
}

TEST_F(PartnerBookmarksReaderTest,
       GetFaviconFromBackgroundThreadThenDestroyOnUiThreadDropsCallback) {
  PartnerBookmarksReader* reader = CreateReader();
  bool callback_called = false;

  base::WaitableEvent posted_event(
      base::WaitableEvent::ResetPolicy::MANUAL,
      base::WaitableEvent::InitialState::NOT_SIGNALED);

  base::ThreadPool::PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        CallGetFavicon(reader, GURL("https://example.com/"),
                       /*fallback_to_server=*/false,
                       base::BindLambdaForTesting([&](FaviconFetchResult) {
                         callback_called = true;
                       }));
        posted_event.Signal();
      }));

  // Block the UI thread until the background thread has posted GetFaviconImpl,
  // guaranteeing the UI task is queued and has not run yet.
  {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    posted_event.Wait();
  }

  reader->Destroy();
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(callback_called);
}

TEST_F(PartnerBookmarksReaderTest, GetFaviconInvokesCallbackWhenReaderAlive) {
  PartnerBookmarksReader* reader = CreateReader();
  std::optional<FaviconFetchResult> fetch_result;
  base::RunLoop run_loop;

  EXPECT_CALL(*mock_large_icon_service_,
              GetLargeIconRawBitmapOrFallbackStyleForPageUrl(_, _, _, _, _))
      .WillOnce([](const GURL&, int, int,
                   favicon_base::LargeIconCallback callback,
                   base::CancelableTaskTracker*) {
        favicon_base::FaviconRawBitmapResult bitmap;
        bitmap.bitmap_data = base::MakeRefCounted<base::RefCountedBytes>(
            std::vector<uint8_t>{1, 2, 3});
        std::move(callback).Run(favicon_base::LargeIconResult(bitmap));
        return base::CancelableTaskTracker::kBadTaskId;
      });

  CallGetFavicon(reader, GURL("https://example.com/"),
                 /*fallback_to_server=*/false,
                 base::BindLambdaForTesting([&](FaviconFetchResult result) {
                   fetch_result = result;
                   run_loop.Quit();
                 }));

  run_loop.Run();

  ASSERT_TRUE(fetch_result.has_value());
  EXPECT_EQ(FaviconFetchResult::SUCCESS_FROM_CACHE, *fetch_result);

  reader->Destroy();
}

TEST_F(PartnerBookmarksReaderTest, ReentrantDestroyInsideFaviconCallback) {
  PartnerBookmarksReader* reader = CreateReader();
  std::optional<FaviconFetchResult> fetch_result;
  base::RunLoop run_loop;

  EXPECT_CALL(*mock_large_icon_service_,
              GetLargeIconRawBitmapOrFallbackStyleForPageUrl(_, _, _, _, _))
      .WillOnce([](const GURL&, int, int,
                   favicon_base::LargeIconCallback callback,
                   base::CancelableTaskTracker*) {
        favicon_base::FaviconRawBitmapResult bitmap;
        bitmap.bitmap_data = base::MakeRefCounted<base::RefCountedBytes>(
            std::vector<uint8_t>{1, 2, 3});
        std::move(callback).Run(favicon_base::LargeIconResult(bitmap));
        return base::CancelableTaskTracker::kBadTaskId;
      });

  CallGetFavicon(reader, GURL("https://example.com/"),
                 /*fallback_to_server=*/false,
                 base::BindLambdaForTesting([&](FaviconFetchResult result) {
                   fetch_result = result;
                   // Mirrors production OnFaviconFetched -> shutDown -> destroy
                   // teardown running synchronously inside the callback frame.
                   reader->Destroy();
                   run_loop.Quit();
                 }));

  run_loop.Run();
  task_environment_.RunUntilIdle();

  ASSERT_TRUE(fetch_result.has_value());
  EXPECT_EQ(FaviconFetchResult::SUCCESS_FROM_CACHE, *fetch_result);
}
