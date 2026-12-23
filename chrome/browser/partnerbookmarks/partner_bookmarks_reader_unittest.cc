// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/partnerbookmarks/partner_bookmarks_reader.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/android/jni_array.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/favicon/large_icon_service_factory.h"
#include "chrome/browser/partnerbookmarks/partner_bookmarks_shim.h"
#include "chrome/test/base/testing_profile.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/favicon/core/test/mock_favicon_service.h"
#include "components/favicon/core/test/mock_large_icon_service.h"
#include "components/favicon_base/favicon_callback.h"
#include "components/favicon_base/favicon_types.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/keyed_service/core/service_access_type.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/favicon_size.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"

namespace {

using ::testing::_;
using ::testing::NotNull;
using ::testing::StrictMock;

std::vector<uint8_t> EncodeTestPng(SkColor color) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(gfx::kFaviconSize, gfx::kFaviconSize);
  bitmap.eraseColor(color);
  std::optional<std::vector<uint8_t>> encoded =
      gfx::PNGCodec::EncodeBGRASkBitmap(bitmap, /*discard_transparency=*/false);
  CHECK(encoded.has_value());
  return std::move(*encoded);
}

favicon_base::FaviconRawBitmapResult MakeValidBitmapResult() {
  favicon_base::FaviconRawBitmapResult bitmap;
  bitmap.bitmap_data = base::MakeRefCounted<base::RefCountedBytes>(
      std::vector<uint8_t>{1, 2, 3});
  return bitmap;
}

}  // namespace

class PartnerBookmarksReaderTest : public testing::Test {
 protected:
  using FaviconFetchResult = PartnerBookmarksReader::FaviconFetchResult;
  using FaviconFetchedCallback = PartnerBookmarksReader::FaviconFetchedCallback;

  void SetUp() override {
    TestingProfile::Builder profile_builder;
    profile_builder.AddTestingFactory(
        FaviconServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext*)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<StrictMock<favicon::MockFaviconService>>();
        }));
    profile_builder.AddTestingFactory(
        LargeIconServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext*)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<StrictMock<favicon::MockLargeIconService>>();
        }));
    profile_ = profile_builder.Build();
    mock_favicon_service_ =
        static_cast<StrictMock<favicon::MockFaviconService>*>(
            FaviconServiceFactory::GetForProfile(
                profile_.get(), ServiceAccessType::EXPLICIT_ACCESS));
    mock_large_icon_service_ =
        static_cast<StrictMock<favicon::MockLargeIconService>*>(
            LargeIconServiceFactory::GetForBrowserContext(profile_.get()));
  }

  void TearDown() override {
    mock_favicon_service_ = nullptr;
    mock_large_icon_service_ = nullptr;
    PartnerBookmarksShim::ClearInBrowserContextForTesting(profile_.get());
    PartnerBookmarksShim::ResetForTesting();
    profile_.reset();
  }

  PartnerBookmarksShim* GetShim() {
    return PartnerBookmarksShim::BuildForBrowserContext(profile_.get());
  }

  PartnerBookmarksReader* CreateProfilelessReader() {
    return new PartnerBookmarksReader(GetShim(), /*profile=*/nullptr);
  }

  PartnerBookmarksReader* CreateReader(Profile* profile = nullptr) {
    Profile* target_profile = profile ? profile : profile_.get();
    PartnerBookmarksShim* shim =
        PartnerBookmarksShim::BuildForBrowserContext(target_profile);
    return new PartnerBookmarksReader(shim, target_profile);
  }

  int64_t AddNode(PartnerBookmarksReader* reader,
                  const std::u16string& url,
                  const std::u16string& title,
                  bool is_folder,
                  int64_t parent_id) {
    return reader->AddPartnerBookmark(
        /*env=*/nullptr, url, title, is_folder, parent_id, nullptr, nullptr,
        /*fetch_uncached_favicons_from_server=*/false,
        /*desired_favicon_size_px=*/0, /*j_callback=*/nullptr);
  }

  // Runs AddPartnerBookmark on a background thread so PrepareAndSetFavicon can
  // safely post to the UI thread and block until SetFaviconCallback completes.
  int64_t AddBookmarkOnBackgroundThread(
      PartnerBookmarksReader* reader,
      const std::u16string& url,
      const std::u16string& title,
      int64_t parent_id,
      const std::vector<uint8_t>& favicon_bytes,
      const std::vector<uint8_t>& touchicon_bytes) {
    int64_t node_id = -1;
    base::RunLoop run_loop;
    base::ThreadPool::PostTask(
        FROM_HERE, {base::MayBlock()}, base::BindLambdaForTesting([&]() {
          JNIEnv* env = jni_zero::AttachCurrentThread();
          jni_zero::ScopedJavaLocalRef<JArray<int8_t>> j_favicon =
              favicon_bytes.empty()
                  ? jni_zero::ScopedJavaLocalRef<JArray<int8_t>>()
                  : base::android::ToJavaByteArray(env, favicon_bytes);
          jni_zero::ScopedJavaLocalRef<JArray<int8_t>> j_touchicon =
              touchicon_bytes.empty()
                  ? jni_zero::ScopedJavaLocalRef<JArray<int8_t>>()
                  : base::android::ToJavaByteArray(env, touchicon_bytes);
          node_id = reader->AddPartnerBookmark(
              env, url, title, /*is_folder=*/false, parent_id, j_favicon,
              j_touchicon, /*fetch_uncached_favicons_from_server=*/false,
              /*desired_favicon_size_px=*/32, /*j_callback=*/nullptr);
          run_loop.Quit();
        }));
    run_loop.Run();
    return node_id;
  }

  void CallGetFavicon(PartnerBookmarksReader* reader,
                      const GURL& page_url,
                      bool fallback_to_server,
                      FaviconFetchedCallback callback) {
    constexpr int kDesiredFaviconSizePx = 32;
    reader->GetFavicon(page_url, reader->profile_, fallback_to_server,
                       kDesiredFaviconSizePx, std::move(callback));
  }

  FaviconFetchResult RunGetFavicon(PartnerBookmarksReader* reader,
                                   const GURL& page_url,
                                   bool fallback_to_server) {
    std::optional<FaviconFetchResult> fetch_result;
    base::RunLoop run_loop;
    CallGetFavicon(reader, page_url, fallback_to_server,
                   base::BindLambdaForTesting([&](FaviconFetchResult result) {
                     fetch_result = result;
                     run_loop.Quit();
                   }));
    run_loop.Run();
    CHECK(fetch_result.has_value());
    return *fetch_result;
  }

  void ExpectCacheLookup(bool hit) {
    EXPECT_CALL(*mock_large_icon_service_,
                GetLargeIconRawBitmapOrFallbackStyleForPageUrl(_, _, _, _, _))
        .WillOnce([hit](const GURL&, int, int,
                        favicon_base::LargeIconCallback callback,
                        base::CancelableTaskTracker*) {
          std::move(callback).Run(favicon_base::LargeIconResult(
              hit ? MakeValidBitmapResult()
                  : favicon_base::FaviconRawBitmapResult()));
          return base::CancelableTaskTracker::kBadTaskId;
        });
  }

  void ExpectServerFetch(
      favicon_base::GoogleFaviconServerRequestStatus status) {
    EXPECT_CALL(*mock_large_icon_service_,
                GetLargeIconOrFallbackStyleFromGoogleServerSkippingLocalCache(
                    _, _, _, _))
        .WillOnce([status](const GURL&, bool,
                           const net::NetworkTrafficAnnotationTag&,
                           favicon_base::GoogleFaviconServerCallback callback) {
          std::move(callback).Run(status);
        });
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<StrictMock<favicon::MockFaviconService>> mock_favicon_service_;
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

TEST_F(PartnerBookmarksReaderTest,
       AddPartnerBookmarkBuildsTreeAndHandsOffToShim) {
  PartnerBookmarksShim* shim = GetShim();
  PartnerBookmarksReader* reader = CreateProfilelessReader();

  const int64_t root_id = AddNode(reader, u"", u"Partner Root", true, 0);
  const int64_t top_url_id =
      AddNode(reader, u"https://top.example.com/", u"Top Site", false, root_id);
  const int64_t folder_id =
      AddNode(reader, u"", u"Nested Folder", true, root_id);
  const int64_t nested_url_id = AddNode(reader, u"https://nested.example.com/",
                                        u"Nested Site", false, folder_id);

  EXPECT_EQ(0, root_id);
  EXPECT_EQ(1, top_url_id);
  EXPECT_EQ(2, folder_id);
  EXPECT_EQ(3, nested_url_id);
  EXPECT_FALSE(shim->IsLoaded());

  reader->PartnerBookmarksCreationComplete();

  EXPECT_TRUE(shim->IsLoaded());
  EXPECT_TRUE(shim->HasPartnerBookmarks());
  const bookmarks::BookmarkNode* root = shim->GetPartnerBookmarksRoot();
  ASSERT_NE(nullptr, root);
  EXPECT_EQ(u"Partner Root", root->GetTitle());
  ASSERT_EQ(2u, root->children().size());

  const bookmarks::BookmarkNode* top_url = root->children()[0];
  EXPECT_EQ(top_url_id, top_url->id());
  EXPECT_EQ(u"Top Site", top_url->GetTitle());
  EXPECT_EQ(GURL("https://top.example.com/"), top_url->url());

  const bookmarks::BookmarkNode* folder = root->children()[1];
  EXPECT_EQ(folder_id, folder->id());
  EXPECT_TRUE(folder->is_folder());
  EXPECT_EQ(u"Nested Folder", folder->GetTitle());
  ASSERT_EQ(1u, folder->children().size());

  const bookmarks::BookmarkNode* nested_url = folder->children()[0];
  EXPECT_EQ(nested_url_id, nested_url->id());
  EXPECT_EQ(u"Nested Site", nested_url->GetTitle());
  EXPECT_EQ(GURL("https://nested.example.com/"), nested_url->url());

  reader->Destroy();
}

TEST_F(PartnerBookmarksReaderTest,
       AddPartnerBookmarkUnknownParentFallsBackToRoot) {
  PartnerBookmarksReader* reader = CreateProfilelessReader();

  AddNode(reader, u"", u"Root", true, 0);
  const int64_t orphan_id =
      AddNode(reader, u"https://orphan.example.com/", u"Orphan", false, 999);
  reader->PartnerBookmarksCreationComplete();

  const bookmarks::BookmarkNode* root = GetShim()->GetPartnerBookmarksRoot();
  ASSERT_NE(nullptr, root);
  ASSERT_EQ(1u, root->children().size());
  EXPECT_EQ(orphan_id, root->children()[0]->id());
  EXPECT_EQ(u"Orphan", root->children()[0]->GetTitle());
  EXPECT_EQ(GURL("https://orphan.example.com/"), root->children()[0]->url());
  reader->Destroy();
}

TEST_F(PartnerBookmarksReaderTest, ResetClearsUncommittedTreeAndResetsIds) {
  PartnerBookmarksReader* reader = CreateProfilelessReader();

  EXPECT_EQ(0, AddNode(reader, u"", u"Old Root", true, 0));
  EXPECT_EQ(
      1, AddNode(reader, u"https://old.example.com/", u"Old Child", false, 0));

  reader->Reset();

  const int64_t new_root_id = AddNode(reader, u"", u"New Root", true, 0);
  const int64_t new_child_id = AddNode(reader, u"https://new.example.com/",
                                       u"New Child", false, new_root_id);
  EXPECT_EQ(0, new_root_id);
  EXPECT_EQ(1, new_child_id);

  reader->PartnerBookmarksCreationComplete();

  const bookmarks::BookmarkNode* root = GetShim()->GetPartnerBookmarksRoot();
  ASSERT_NE(nullptr, root);
  EXPECT_EQ(u"New Root", root->GetTitle());
  ASSERT_EQ(1u, root->children().size());
  EXPECT_EQ(u"New Child", root->children()[0]->GetTitle());
  EXPECT_EQ(GURL("https://new.example.com/"), root->children()[0]->url());
  reader->Destroy();
}

TEST_F(PartnerBookmarksReaderTest, AddPartnerBookmarkInlineFaviconMergesIcon) {
  PartnerBookmarksReader* reader = CreateReader();
  const int64_t root_id = AddNode(reader, u"", u"Root", true, 0);

  const GURL page_url("https://favicon.example.com/");
  EXPECT_CALL(
      *mock_favicon_service_,
      MergeFavicon(page_url, page_url, favicon_base::IconType::kFavicon,
                   NotNull(), gfx::Size(gfx::kFaviconSize, gfx::kFaviconSize)));

  EXPECT_EQ(1, AddBookmarkOnBackgroundThread(
                   reader, u"https://favicon.example.com/", u"Favicon Site",
                   root_id, EncodeTestPng(SK_ColorBLUE), {}));
  reader->Destroy();
}

TEST_F(PartnerBookmarksReaderTest,
       AddPartnerBookmarkTouchiconTakesPrecedenceOverFavicon) {
  PartnerBookmarksReader* reader = CreateReader();
  const int64_t root_id = AddNode(reader, u"", u"Root", true, 0);

  const GURL page_url("https://touchicon.example.com/");
  EXPECT_CALL(
      *mock_favicon_service_,
      MergeFavicon(page_url, page_url, favicon_base::IconType::kTouchIcon,
                   NotNull(), gfx::Size(gfx::kFaviconSize, gfx::kFaviconSize)));

  EXPECT_EQ(
      1, AddBookmarkOnBackgroundThread(
             reader, u"https://touchicon.example.com/", u"Touchicon Site",
             root_id, EncodeTestPng(SK_ColorBLUE), EncodeTestPng(SK_ColorRED)));
  reader->Destroy();
}

TEST_F(PartnerBookmarksReaderTest, AddPartnerBookmarkInvalidPngIgnoredSafely) {
  PartnerBookmarksReader* reader = CreateReader();
  const int64_t root_id = AddNode(reader, u"", u"Root", true, 0);

  // StrictMock<MockFaviconService> verifies MergeFavicon is not called.
  EXPECT_EQ(
      1, AddBookmarkOnBackgroundThread(reader, u"https://corrupt.example.com/",
                                       u"Corrupt Icon Site", root_id,
                                       {0x00, 0x01, 0x02, 0x03}, {}));

  reader->PartnerBookmarksCreationComplete();
  const bookmarks::BookmarkNode* root = GetShim()->GetPartnerBookmarksRoot();
  ASSERT_NE(nullptr, root);
  ASSERT_EQ(1u, root->children().size());
  EXPECT_EQ(GURL("https://corrupt.example.com/"), root->children()[0]->url());
  reader->Destroy();
}

TEST_F(PartnerBookmarksReaderTest, GetFaviconUnavailableLargeIconService) {
  TestingProfile::Builder builder;
  builder.AddTestingFactory(
      LargeIconServiceFactory::GetInstance(),
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return nullptr;
          }));
  std::unique_ptr<TestingProfile> no_service_profile = builder.Build();

  PartnerBookmarksReader* reader = CreateReader(no_service_profile.get());
  EXPECT_EQ(FaviconFetchResult::FAILURE_ICON_SERVICE_UNAVAILABLE,
            RunGetFavicon(reader, GURL("https://example.com/"),
                          /*fallback_to_server=*/true));

  reader->Destroy();
  PartnerBookmarksShim::ClearInBrowserContextForTesting(
      no_service_profile.get());
}

TEST_F(PartnerBookmarksReaderTest, GetFaviconCacheMissWithoutServerFallback) {
  PartnerBookmarksReader* reader = CreateReader();
  ExpectCacheLookup(/*hit=*/false);

  EXPECT_EQ(FaviconFetchResult::FAILURE_NOT_IN_CACHE,
            RunGetFavicon(reader, GURL("https://example.com/"),
                          /*fallback_to_server=*/false));
  reader->Destroy();
}

TEST_F(PartnerBookmarksReaderTest, GetFaviconCacheMissThenServerFetchSuccess) {
  PartnerBookmarksReader* reader = CreateReader();
  testing::InSequence seq;
  ExpectCacheLookup(/*hit=*/false);
  ExpectServerFetch(favicon_base::GoogleFaviconServerRequestStatus::SUCCESS);
  ExpectCacheLookup(/*hit=*/true);

  EXPECT_EQ(FaviconFetchResult::SUCCESS_FROM_SERVER,
            RunGetFavicon(reader, GURL("https://example.com/"),
                          /*fallback_to_server=*/true));
  reader->Destroy();
}

TEST_F(PartnerBookmarksReaderTest, GetFaviconServerFailureStatuses) {
  using ServerStatus = favicon_base::GoogleFaviconServerRequestStatus;
  const struct {
    ServerStatus server_status;
    FaviconFetchResult expected_result;
  } kCases[] = {
      {ServerStatus::FAILURE_CONNECTION_ERROR,
       FaviconFetchResult::FAILURE_CONNECTION_ERROR},
      {ServerStatus::FAILURE_ON_WRITE,
       FaviconFetchResult::FAILURE_WRITING_FAVICON_CACHE},
      {ServerStatus::FAILURE_HTTP_ERROR,
       FaviconFetchResult::FAILURE_SERVER_ERROR},
  };

  PartnerBookmarksReader* reader = CreateReader();
  for (const auto& tc : kCases) {
    ExpectCacheLookup(/*hit=*/false);
    ExpectServerFetch(tc.server_status);
    EXPECT_EQ(tc.expected_result,
              RunGetFavicon(reader, GURL("https://example.com/"),
                            /*fallback_to_server=*/true));
  }
  reader->Destroy();
}
