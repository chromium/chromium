// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/safari_import_model_waiter.h"

#include <memory>
#include <utility>

#include "base/memory/weak_ptr.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/default_clock.h"
#include "base/time/time.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/test/test_bookmark_client.h"
#include "components/reading_list/core/fake_reading_list_model_storage.h"
#include "components/reading_list/core/reading_list_model_impl.h"
#include "components/sync/base/storage_type.h"
#include "components/sync/model/wipe_model_upon_sync_disabled_behavior.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace settings {

namespace {

class SafariImportModelWaiterTest : public testing::Test {
 protected:
  SafariImportModelWaiterTest() {
    auto storage = std::make_unique<FakeReadingListModelStorage>();
    reading_list_storage_ = storage->AsWeakPtr();
    reading_list_model_ = std::make_unique<ReadingListModelImpl>(
        std::move(storage), syncer::StorageType::kUnspecified,
        syncer::WipeModelUponSyncDisabledBehavior::kNever,
        base::DefaultClock::GetInstance());
  }

  // Waits for both models.
  std::unique_ptr<SafariImportModelWaiter> WaitForModels() {
    return std::make_unique<SafariImportModelWaiter>(
        &bookmark_model_, reading_list_model_.get(), ready_.GetCallback());
  }

  void LoadBookmarks() { bookmark_model_.LoadEmptyForTest(); }
  void LoadReadingList() {
    ASSERT_TRUE(reading_list_storage_->TriggerLoadCompletion());
  }

  // Returns whether the callback was called, once the pending tasks have run.
  // Less time passes than the timeout of the Reading List.
  bool IsReadySoon() {
    task_environment_.FastForwardBy(
        SafariImportModelWaiter::kReadingListTimeout / 10);
    return ready_.IsReady();
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  // Neither model is loaded, until the test loads it.
  bookmarks::BookmarkModel bookmark_model_{
      std::make_unique<bookmarks::TestBookmarkClient>()};
  std::unique_ptr<ReadingListModelImpl> reading_list_model_;
  base::WeakPtr<FakeReadingListModelStorage> reading_list_storage_;
  base::test::TestFuture<bool> ready_;
};

TEST_F(SafariImportModelWaiterTest, ModelsAlreadyLoaded) {
  LoadBookmarks();
  LoadReadingList();

  auto waiter = WaitForModels();

  // The callback is not called synchronously.
  EXPECT_FALSE(ready_.IsReady());
  EXPECT_TRUE(IsReadySoon());
  EXPECT_TRUE(ready_.Get());
}

TEST_F(SafariImportModelWaiterTest, WaitsForBothModels) {
  auto waiter = WaitForModels();
  EXPECT_FALSE(IsReadySoon());

  LoadBookmarks();
  EXPECT_FALSE(IsReadySoon());

  LoadReadingList();
  EXPECT_TRUE(IsReadySoon());
  EXPECT_TRUE(ready_.Get());
}

TEST_F(SafariImportModelWaiterTest, WaitsForBookmarksAfterReadingList) {
  auto waiter = WaitForModels();
  LoadReadingList();
  // There is no limit to how long bookmarks are waited for.
  task_environment_.FastForwardBy(SafariImportModelWaiter::kReadingListTimeout *
                                  2);
  EXPECT_FALSE(ready_.IsReady());

  LoadBookmarks();
  EXPECT_TRUE(IsReadySoon());
  EXPECT_TRUE(ready_.Get());
}

// Tests that a Reading List which doesn't load doesn't prevent the rest from
// being imported.
TEST_F(SafariImportModelWaiterTest, GivesUpOnReadingList) {
  LoadBookmarks();
  auto waiter = WaitForModels();
  EXPECT_FALSE(IsReadySoon());

  task_environment_.FastForwardBy(SafariImportModelWaiter::kReadingListTimeout);
  EXPECT_TRUE(ready_.IsReady());
  EXPECT_FALSE(ready_.Get());
}

TEST_F(SafariImportModelWaiterTest, IgnoresModelsWhichAreNotNeeded) {
  SafariImportModelWaiter waiter(/*bookmark_model=*/nullptr,
                                 /*reading_list_model=*/nullptr,
                                 ready_.GetCallback());

  EXPECT_TRUE(IsReadySoon());
  EXPECT_TRUE(ready_.Get());
}

TEST_F(SafariImportModelWaiterTest, DestroyedWhileWaiting) {
  auto waiter = WaitForModels();
  waiter.reset();

  LoadBookmarks();
  LoadReadingList();
  EXPECT_FALSE(IsReadySoon());
}

}  // namespace

}  // namespace settings
