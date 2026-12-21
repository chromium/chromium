// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_mediator.h"

#import <memory>
#import <optional>
#import <string_view>

#import "base/strings/sys_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/single_thread_task_runner.h"
#import "base/test/simple_test_clock.h"
#import "components/favicon_base/favicon_types.h"
#import "components/reading_list/core/fake_reading_list_model_storage.h"
#import "components/reading_list/core/reading_list_model_impl.h"
#import "components/sync/base/storage_type.h"
#import "components/sync/model/wipe_model_upon_sync_disabled_behavior.h"
#import "components/sync/test/test_sync_service.h"
#import "components/url_formatter/url_formatter.h"
#import "ios/chrome/browser/favicon/model/test_favicon_loader.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_data_sink.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_list_item_accessibility_delegate.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_list_item_custom_action_factory.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_list_item_factory.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_mutator.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_table_view_item.h"
#import "ios/chrome/browser/shared/model/pasteboard/fake_pasteboard.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

using testing::_;

namespace reading_list {

namespace {
constexpr char kTestCopyURL[] = "https://example.test/";
}  // namespace

// ReadingListMediatorTest is parameterized on this enum to test both
// FaviconAttributesProvider and FaviconLoader.
enum class FaviconServiceType {
  FAVICON_LOADER,
  ATTRIBUTES_PROVIDER,
};

class ReadingListMediatorTest
    : public PlatformTest,
      public ::testing::WithParamInterface<FaviconServiceType> {
 public:
  ReadingListMediatorTest() {
    auto storage = std::make_unique<FakeReadingListModelStorage>();
    base::WeakPtr<FakeReadingListModelStorage> storage_ptr =
        storage->AsWeakPtr();
    model_ = std::make_unique<ReadingListModelImpl>(
        std::move(storage), syncer::StorageType::kUnspecified,
        syncer::WipeModelUponSyncDisabledBehavior::kNever, &clock_);
    // Complete the initial model load from storage.
    storage_ptr->TriggerLoadCompletion();
    sync_service_ = std::make_unique<syncer::TestSyncService>();

    no_title_entry_url_ = GURL("http://chromium.org/unread3");
    // The first 3 have the same update time on purpose.
    model_->AddOrReplaceEntry(GURL("http://chromium.org/unread1"), "unread1",
                              reading_list::ADDED_VIA_CURRENT_APP,
                              /*estimated_read_time=*/std::nullopt,
                              /*creation_time=*/std::nullopt);
    model_->AddOrReplaceEntry(GURL("http://chromium.org/read1"), "read1",
                              reading_list::ADDED_VIA_CURRENT_APP,
                              /*estimated_read_time=*/std::nullopt,
                              /*creation_time=*/std::nullopt);
    model_->SetReadStatusIfExists(GURL("http://chromium.org/read1"), true);
    model_->AddOrReplaceEntry(GURL("http://chromium.org/unread2"), "unread2",
                              reading_list::ADDED_VIA_CURRENT_APP,
                              /*estimated_read_time=*/std::nullopt,
                              /*creation_time=*/std::nullopt);
    clock_.Advance(base::Milliseconds(10));
    model_->AddOrReplaceEntry(no_title_entry_url_, "",
                              reading_list::ADDED_VIA_CURRENT_APP,
                              /*estimated_read_time=*/std::nullopt,
                              /*creation_time=*/std::nullopt);
    clock_.Advance(base::Milliseconds(10));
    model_->AddOrReplaceEntry(GURL("http://chromium.org/read2"), "read2",
                              reading_list::ADDED_VIA_CURRENT_APP,
                              /*estimated_read_time=*/std::nullopt,
                              /*creation_time=*/std::nullopt);
    model_->SetReadStatusIfExists(GURL("http://chromium.org/read2"), true);

    pasteboard_service_.emplace(/*is_off_the_record=*/false,
                                fake_pasteboard_.Callback());
    mediator_ = [[ReadingListMediator alloc]
            initWithModel:model_.get()
              syncService:sync_service_.get()
            faviconLoader:&favicon_loader_
          listItemFactory:[[ReadingListListItemFactory alloc] init]
        pasteboardService:&*pasteboard_service_];
  }

  ~ReadingListMediatorTest() { [mediator_ disconnect]; }

  ReadingListMediatorTest(const ReadingListMediatorTest&) = delete;
  ReadingListMediatorTest& operator=(const ReadingListMediatorTest&) = delete;

 protected:
  // Creates a `ReadingListTableViewItem` configured with `url`.
  ReadingListTableViewItem* CreateItem(std::string_view url) {
    ReadingListTableViewItem* item =
        [[ReadingListTableViewItem alloc] initWithType:0];
    item.entryURL = GURL(url);
    return item;
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<ReadingListModelImpl> model_;
  std::unique_ptr<syncer::TestSyncService> sync_service_;
  FakePasteboard fake_pasteboard_;
  std::optional<PasteboardService> pasteboard_service_;
  ReadingListMediator* mediator_;
  base::SimpleTestClock clock_;
  GURL no_title_entry_url_;
  TestFaviconLoader favicon_loader_;
};

TEST_P(ReadingListMediatorTest, fillItems) {
  // Setup.
  NSMutableArray<id<ReadingListListItem>>* readArray = [NSMutableArray array];
  NSMutableArray<id<ReadingListListItem>>* unreadArray = [NSMutableArray array];

  // Action.
  [mediator_ fillReadItems:readArray unreadItems:unreadArray];

  // Tests.
  EXPECT_EQ(3U, [unreadArray count]);
  EXPECT_EQ(2U, [readArray count]);
  NSArray<ReadingListTableViewItem*>* rlReadArray = [readArray copy];
  NSArray<ReadingListTableViewItem*>* rlUneadArray = [unreadArray copy];
  EXPECT_NSEQ(rlUneadArray[0].title, @"");
  EXPECT_NSEQ(rlReadArray[0].title, @"read2");
  EXPECT_NSEQ(rlReadArray[1].title, @"read1");
}

// Tests that `copyItemURL:` writes `item.entryURL` to the pasteboard service.
TEST_P(ReadingListMediatorTest, CopyItemURLWritesToPasteboard) {
  ReadingListTableViewItem* item = CreateItem(kTestCopyURL);

  id<ReadingListMutator> mutator = mediator_;
  [mutator copyItemURL:item];

  EXPECT_EQ(GURL(kTestCopyURL), fake_pasteboard_.StoredURL());
}

// Tests that `ReadingListMutator` methods update the model and suppress
// `dataSourceChanged` notifications during batch updates.
TEST_P(ReadingListMediatorTest, MutatorUpdatesModelAndBatchesNotifications) {
  OCMockObject<ReadingListDataSink>* mock_data_sink =
      OCMProtocolMock(@protocol(ReadingListDataSink));
  OCMStub([mock_data_sink dataSourceReady:mediator_]);
  OCMReject([mock_data_sink dataSourceChanged]);
  mediator_.dataSink = mock_data_sink;

  ReadingListTableViewItem* unread_item =
      CreateItem("http://chromium.org/unread1");
  ReadingListTableViewItem* read_item = CreateItem("http://chromium.org/read1");

  id<ReadingListMutator> mutator = mediator_;
  [mutator beginBatchUpdates];
  EXPECT_TRUE(model_->IsPerformingBatchUpdates());
  [mutator setReadStatus:YES forItem:unread_item];
  [mutator removeEntryFromItem:read_item];
  [mutator endBatchUpdates];
  EXPECT_FALSE(model_->IsPerformingBatchUpdates());

  scoped_refptr<const ReadingListEntry> updated_entry =
      model_->GetEntryByURL(GURL("http://chromium.org/unread1"));
  ASSERT_TRUE(updated_entry);
  EXPECT_TRUE(updated_entry->IsRead());
  EXPECT_FALSE(model_->GetEntryByURL(GURL("http://chromium.org/read1")));
  EXPECT_OCMOCK_VERIFY(mock_data_sink);

  // Post-batch mutations should resume notifying the data sink.
  OCMockObject<ReadingListDataSink>* post_batch_sink =
      OCMProtocolMock(@protocol(ReadingListDataSink));
  OCMStub([post_batch_sink dataSourceReady:mediator_]);
  OCMExpect([post_batch_sink dataSourceChanged]);
  mediator_.dataSink = post_batch_sink;

  ReadingListTableViewItem* read2_item =
      CreateItem("http://chromium.org/read2");
  [mutator setReadStatus:NO forItem:read2_item];
  EXPECT_OCMOCK_VERIFY(post_batch_sink);
}

// Tests that `ReadingListMutator` and `ReadingListDataSource` calls are safe
// after `-disconnect`, including during an active batch update.
TEST_P(ReadingListMediatorTest, MutatorAndDataSourceCallsSafeAfterDisconnect) {
  ReadingListTableViewItem* item = CreateItem(kTestCopyURL);
  ReadingListTableViewItem* existing_item =
      CreateItem("http://chromium.org/unread1");

  id<ReadingListMutator> mutator = mediator_;
  constexpr size_t kExpectedUnseenSize = 3u;
  ASSERT_EQ(kExpectedUnseenSize, model_->unseen_size());

  [mutator beginBatchUpdates];
  ASSERT_TRUE(model_->IsPerformingBatchUpdates());
  [mediator_ disconnect];
  EXPECT_FALSE(model_->IsPerformingBatchUpdates());
  pasteboard_service_.reset();

  OCMockObject<ReadingListDataSink>* mock_data_sink =
      OCMProtocolMock(@protocol(ReadingListDataSink));
  OCMReject([mock_data_sink dataSourceReady:mediator_]);
  mediator_.dataSink = mock_data_sink;
  mediator_.dataSink = nil;
  [mediator_ dataSinkWillBeDismissed];

  EXPECT_FALSE(mediator_.ready);
  EXPECT_FALSE(mediator_.hasElements);
  EXPECT_FALSE(mediator_.hasReadElements);
  EXPECT_EQ(0u, mediator_.numberOfElements);
  EXPECT_FALSE([mediator_ isItemRead:existing_item]);
  NSMutableArray<id<ReadingListListItem>>* read_items = [NSMutableArray array];
  NSMutableArray<id<ReadingListListItem>>* unread_items =
      [NSMutableArray array];
  [mediator_ fillReadItems:read_items unreadItems:unread_items];
  EXPECT_EQ(0u, read_items.count);
  EXPECT_EQ(0u, unread_items.count);
  [mediator_ fetchFaviconForItem:existing_item];

  [mutator beginBatchUpdates];
  [mutator setReadStatus:YES forItem:existing_item];
  [mutator removeEntryFromItem:existing_item];
  [mutator copyItemURL:item];
  [mutator endBatchUpdates];

  EXPECT_EQ(0u, fake_pasteboard_.write_count());
  EXPECT_EQ(kExpectedUnseenSize, model_->unseen_size());
  ASSERT_TRUE(model_->GetEntryByURL(GURL("http://chromium.org/unread1")));
  EXPECT_FALSE(
      model_->GetEntryByURL(GURL("http://chromium.org/unread1"))->IsRead());
  EXPECT_OCMOCK_VERIFY(mock_data_sink);

  // Destroying the model while `mediator_` is still alive must not dangle.
  model_.reset();
}

INSTANTIATE_TEST_SUITE_P(
    ,  // Empty instatiation name.
    ReadingListMediatorTest,
    ::testing::Values(FaviconServiceType::FAVICON_LOADER,
                      FaviconServiceType::ATTRIBUTES_PROVIDER));

}  // namespace reading_list
