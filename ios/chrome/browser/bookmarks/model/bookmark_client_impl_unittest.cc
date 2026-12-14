// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ios/chrome/browser/bookmarks/model/bookmark_client_impl.h"

#include <memory>

#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/bookmarks/browser/bookmark_client.h"
#include "components/favicon/core/test/mock_favicon_service.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/history/core/browser/url_database.h"
#include "components/history/core/test/history_service_test_util.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "ios/chrome/browser/bookmarks/model/bookmark_storage_type.h"
#include "ios/chrome/browser/bookmarks/model/bookmarks_utils.h"
#include "ios/chrome/browser/shared/model/prefs/pref_names.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/platform_test.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace {

using testing::_;
using testing::Return;

class BookmarkClientImplTest : public PlatformTest {
 protected:
  BookmarkClientImplTest()
      : favicon_service_(std::make_unique<favicon::MockFaviconService>()) {
    prefs_.registry()->RegisterInt64Pref(
        prefs::kIosBookmarkLastUsedFolderReceivingBookmarks,
        kLastUsedBookmarkFolderNone);
    prefs_.registry()->RegisterIntegerPref(
        prefs::kIosBookmarkLastUsedStorageReceivingBookmarks,
        static_cast<int>(BookmarkStorageType::kLocalOrSyncable));
  }

  void TearDown() override {
    if (history_service_) {
      history_service_->Shutdown();
      history_service_.reset();
    }
    PlatformTest::TearDown();
  }

  BookmarkClientImpl MakeClient() {
    return BookmarkClientImpl(
        &prefs_, /*managed_bookmark_service=*/nullptr,
        /*local_or_syncable_bookmark_sync_service=*/nullptr,
        /*account_bookmark_sync_service=*/nullptr,
        /*bookmark_undo_service=*/nullptr,
        base::BindRepeating(&BookmarkClientImplTest::GetFaviconService,
                            base::Unretained(this)),
        base::BindRepeating(&BookmarkClientImplTest::GetHistoryService,
                            base::Unretained(this)));
  }

  favicon::FaviconService* GetFaviconService() {
    return favicon_service_.get();
  }

  history::HistoryService* GetHistoryService() {
    return history_service_.get();
  }

  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple prefs_;
  base::ScopedTempDir history_dir_;
  std::unique_ptr<favicon::MockFaviconService> favicon_service_;
  // Left null by default because `HistoryService` creates a SQLite database on
  // disk; tests that exercise typed counts populate it explicitly.
  std::unique_ptr<history::HistoryService> history_service_;
};

// Tests that `RequiredRecoveryToLoad()` migrates the last-used local bookmark
// folder ID in the injected `PrefService`.
TEST_F(BookmarkClientImplTest,
       RequiredRecoveryToLoadMigratesLastUsedLocalBookmarkFolder) {
  prefs_.SetInt64(prefs::kIosBookmarkLastUsedFolderReceivingBookmarks, 42);
  prefs_.SetInteger(prefs::kIosBookmarkLastUsedStorageReceivingBookmarks,
                    static_cast<int>(BookmarkStorageType::kLocalOrSyncable));
  BookmarkClientImpl client = MakeClient();

  client.RequiredRecoveryToLoad({{42, 99}});

  EXPECT_EQ(
      prefs_.GetInt64(prefs::kIosBookmarkLastUsedFolderReceivingBookmarks), 99);
}

// Tests that `GetFaviconImageForPageURL()` forwards requests to the injected
// `FaviconService` getter.
TEST_F(BookmarkClientImplTest,
       GetFaviconImageForPageURLQueriesInjectedFaviconService) {
  const GURL page_url("https://example.com/");
  base::CancelableTaskTracker tracker;
  constexpr base::CancelableTaskTracker::TaskId kExpectedTaskId = 7;
  EXPECT_CALL(*favicon_service_,
              GetFaviconImageForPageURL(page_url, _, &tracker))
      .WillOnce(Return(kExpectedTaskId));
  BookmarkClientImpl client = MakeClient();

  base::CancelableTaskTracker::TaskId task_id =
      client.GetFaviconImageForPageURL(page_url, base::DoNothing(), &tracker);

  EXPECT_EQ(task_id, kExpectedTaskId);
}

// Tests that `GetFaviconImageForPageURL()` returns `kBadTaskId` when the
// `FaviconService` getter returns null.
TEST_F(BookmarkClientImplTest,
       GetFaviconImageForPageURLReturnsBadTaskIdWhenServiceUnavailable) {
  favicon_service_.reset();
  BookmarkClientImpl client = MakeClient();
  base::CancelableTaskTracker tracker;

  base::CancelableTaskTracker::TaskId task_id =
      client.GetFaviconImageForPageURL(GURL("https://example.com/"),
                                       base::DoNothing(), &tracker);

  EXPECT_EQ(task_id, base::CancelableTaskTracker::kBadTaskId);
}

// Tests that `GetTypedCountForUrls()` populates typed counts from the injected
// `HistoryService`'s in-memory database.
TEST_F(BookmarkClientImplTest,
       GetTypedCountForUrlsPopulatesTypedCountsFromHistoryService) {
  ASSERT_TRUE(history_dir_.CreateUniqueTempDir());
  history_service_ = history::CreateHistoryService(history_dir_.GetPath(),
                                                   /*create_db=*/true);
  ASSERT_TRUE(history_service_);

  const GURL typed_url("https://typed.example.com/");
  const GURL untyped_url("https://untyped.example.com/");
  const base::Time now = base::Time::Now();
  history_service_->AddPage(typed_url, now, /*context_id=*/0,
                            /*nav_entry_id=*/0, GURL(), history::RedirectList(),
                            ui::PAGE_TRANSITION_TYPED, history::SOURCE_BROWSED,
                            history::VisitResponseCodeCategory::kNot404,
                            /*did_replace_entry=*/false);
  history_service_->AddPage(typed_url, now + base::Seconds(1), /*context_id=*/0,
                            /*nav_entry_id=*/0, GURL(), history::RedirectList(),
                            ui::PAGE_TRANSITION_TYPED, history::SOURCE_BROWSED,
                            history::VisitResponseCodeCategory::kNot404,
                            /*did_replace_entry=*/false);
  history::BlockUntilHistoryProcessesPendingRequests(history_service_.get());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    history::URLDatabase* url_db = history_service_->InMemoryDatabase();
    history::URLRow row;
    return url_db && url_db->GetRowForURL(typed_url, &row) &&
           row.typed_count() == 2;
  }));

  BookmarkClientImpl client = MakeClient();
  bookmarks::BookmarkClient::UrlTypedCountMap typed_counts = {
      {&typed_url, 0},
      {&untyped_url, 5},
  };

  client.GetTypedCountForUrls(&typed_counts);

  EXPECT_EQ(typed_counts[&typed_url], 2);
  EXPECT_EQ(typed_counts[&untyped_url], 0);
}

// Tests that `GetTypedCountForUrls()` resets counts to zero when the
// `HistoryService` getter returns null.
TEST_F(BookmarkClientImplTest,
       GetTypedCountForUrlsSetsZeroWhenHistoryServiceUnavailable) {
  ASSERT_FALSE(history_service_);
  BookmarkClientImpl client = MakeClient();
  const GURL page_url("https://example.com/");
  bookmarks::BookmarkClient::UrlTypedCountMap typed_counts = {
      {&page_url, 5},
  };

  client.GetTypedCountForUrls(&typed_counts);

  EXPECT_EQ(typed_counts[&page_url], 0);
}

}  // namespace
