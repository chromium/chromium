// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safari_data_import/model/ios_safari_data_import_client.h"

#import "components/password_manager/core/browser/import/import_results.h"
#import "ios/chrome/browser/data_import/public/import_data_item.h"
#import "ios/chrome/browser/data_import/public/import_data_item_consumer.h"
#import "ios/chrome/browser/data_import/public/password_import_item.h"
#import "ios/chrome/browser/shared/ui/util/url_with_title.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {
/// Test password information.
constexpr char kPrettyUrl[] = "chromium.org";
constexpr char kUsername[] = "tester";
constexpr char kPassword[] = "te$te^";
}  // namespace

/// A mock ImportDataItemConsumer for use in tests.
@interface MockImportDataItemConsumer : NSObject <ImportDataItemConsumer>
@property(nonatomic, strong) ImportDataItem* lastPopulatedItem;
@end

@implementation MockImportDataItemConsumer
- (void)populateItem:(ImportDataItem*)item {
  self.lastPopulatedItem = item;
}
@end

/// Test fixture for `IOSSafariDataImportClient`.
class IOSSafariDataImportClientTest : public PlatformTest {
 public:
  IOSSafariDataImportClientTest() {
    consumer_ = [[MockImportDataItemConsumer alloc] init];
    client_.SetImportDataItemConsumer(consumer_);
  }

  /// Returns the Safari data import client.
  IOSSafariDataImportClient* client() { return &client_; }

  /// Returns the last populated item
  ImportDataItem* last_populated_item() { return consumer_.lastPopulatedItem; }

  /// Returns the number of times the import failure callback was invoked.
  int failure_count() { return failure_count_; }

  /// Records an invocation of the import failure callback.
  void OnImportFailure() { ++failure_count_; }

 private:
  IOSSafariDataImportClient client_;
  MockImportDataItemConsumer* consumer_;
  int failure_count_ = 0;
};

/// Tests that OnBookmarksReady() and OnReadingListReady() populate the
/// consumer with a single item, which counts Reading List entries with the
/// bookmarks.
TEST_F(IOSSafariDataImportClientTest, OnBookmarksReady) {
  client()->OnBookmarksReady(10);
  // The item is populated once the Reading List entries are counted too.
  EXPECT_FALSE(last_populated_item());

  client()->OnReadingListReady(5);
  ImportDataItem* item = last_populated_item();
  ASSERT_TRUE(item);
  EXPECT_EQ(item.type, ImportDataItemType::kBookmarks);
  EXPECT_EQ(item.count, 15);
  EXPECT_EQ(item.status, ImportDataItemImportStatus::kReady);
}

/// Tests that the consumer is populated with a blocked item when the import
/// of bookmarks and of Reading List entries is blocked by policy.
TEST_F(IOSSafariDataImportClientTest, OnBookmarksReadyBlockedByPolicy) {
  client()->OnBookmarksReady(base::unexpected(
      user_data_importer::ImportPreparationError::kBlockedByPolicy));
  client()->OnReadingListReady(base::unexpected(
      user_data_importer::ImportPreparationError::kBlockedByPolicy));
  ImportDataItem* item = last_populated_item();
  ASSERT_TRUE(item);
  EXPECT_EQ(item.type, ImportDataItemType::kBookmarks);
  EXPECT_EQ(item.count, 0);
  EXPECT_EQ(item.status, ImportDataItemImportStatus::kBlockedByPolicy);
}

/// Tests that OnHistoryReady() populates the consumer.
TEST_F(IOSSafariDataImportClientTest, OnHistoryReady) {
  client()->OnHistoryReady(20);
  ImportDataItem* item = last_populated_item();
  ASSERT_TRUE(item);
  EXPECT_EQ(item.type, ImportDataItemType::kHistory);
  EXPECT_EQ(item.count, 20);
  EXPECT_EQ(item.status, ImportDataItemImportStatus::kReady);
}

/// Tests that OnPasswordsReady() populates the consumer.
TEST_F(IOSSafariDataImportClientTest, OnPasswordsReady) {
  password_manager::ImportResults results;
  results.number_to_import = 30;
  password_manager::ImportEntry entry;
  entry.url = kPrettyUrl;
  entry.username = kUsername;
  entry.password = kPassword;
  results.displayed_entries = {entry};
  EXPECT_EQ(client()->GetConflictingPasswords().count, 0u);
  client()->OnPasswordsReady(results);
  ASSERT_EQ(client()->GetConflictingPasswords().count, 1u);
  PasswordImportItem* password = client()->GetConflictingPasswords()[0];
  EXPECT_NSEQ(password.username, [NSString stringWithUTF8String:kUsername]);
  EXPECT_NSEQ(password.password, [NSString stringWithUTF8String:kPassword]);
  EXPECT_NSEQ(password.url.title, [NSString stringWithUTF8String:kPrettyUrl]);
  ImportDataItem* item = last_populated_item();
  ASSERT_TRUE(item);
  EXPECT_EQ(item.type, ImportDataItemType::kPasswords);
  EXPECT_EQ(item.count, 31);
  EXPECT_EQ(item.invalidCount, 0);
  EXPECT_EQ(item.status, ImportDataItemImportStatus::kReady);
}

/// Tests that OnPaymentCardsReady() populates the consumer.
TEST_F(IOSSafariDataImportClientTest, OnPaymentCardsReady) {
  client()->OnPaymentCardsReady(40);
  ImportDataItem* item = last_populated_item();
  ASSERT_TRUE(item);
  EXPECT_EQ(item.type, ImportDataItemType::kPayment);
  EXPECT_EQ(item.count, 40);
  EXPECT_EQ(item.status, ImportDataItemImportStatus::kReady);
}

/// Tests that OnBookmarksImported() and OnReadingListImported() populate the
/// consumer with a single item, which counts Reading List entries with the
/// bookmarks.
TEST_F(IOSSafariDataImportClientTest, OnBookmarksImported) {
  client()->OnBookmarksImported(10);
  // The item is populated once the Reading List entries are imported too.
  EXPECT_FALSE(last_populated_item());

  client()->OnReadingListImported(5);
  ImportDataItem* item = last_populated_item();
  ASSERT_TRUE(item);
  EXPECT_EQ(item.type, ImportDataItemType::kBookmarks);
  EXPECT_EQ(item.count, 15);
  EXPECT_EQ(item.invalidCount, 0);
  EXPECT_EQ(item.status, ImportDataItemImportStatus::kImported);
}

/// Tests that OnHistoryImported() populates the consumer.
TEST_F(IOSSafariDataImportClientTest, OnHistoryImported) {
  client()->OnHistoryImported(20);
  ImportDataItem* item = last_populated_item();
  ASSERT_TRUE(item);
  EXPECT_EQ(item.type, ImportDataItemType::kHistory);
  EXPECT_EQ(item.count, 20);
  EXPECT_EQ(item.invalidCount, 0);
  EXPECT_EQ(item.status, ImportDataItemImportStatus::kImported);
}

/// Tests that OnPasswordsImported() populates the consumer.
TEST_F(IOSSafariDataImportClientTest, OnPasswordsImported) {
  password_manager::ImportResults results;
  results.number_imported = 30;
  password_manager::ImportEntry entry;
  entry.url = kPrettyUrl;
  entry.username = kUsername;
  entry.password = kPassword;
  results.displayed_entries = {entry};
  EXPECT_EQ(client()->GetInvalidPasswords().count, 0u);
  client()->OnPasswordsImported(results);
  ASSERT_EQ(client()->GetInvalidPasswords().count, 1u);
  PasswordImportItem* password = client()->GetInvalidPasswords()[0];
  EXPECT_NSEQ(password.username, [NSString stringWithUTF8String:kUsername]);
  EXPECT_NSEQ(password.password, [NSString stringWithUTF8String:kPassword]);
  EXPECT_NSEQ(password.url.title, [NSString stringWithUTF8String:kPrettyUrl]);
  ImportDataItem* item = last_populated_item();
  ASSERT_TRUE(item);
  EXPECT_EQ(item.type, ImportDataItemType::kPasswords);
  EXPECT_EQ(item.count, 30);
  EXPECT_EQ(item.invalidCount, 1);
  EXPECT_EQ(item.status, ImportDataItemImportStatus::kImported);
}

/// Tests that OnPaymentCardsImported() populates the consumer.
TEST_F(IOSSafariDataImportClientTest, OnPaymentCardsImported) {
  client()->OnPaymentCardsImported(40);
  ImportDataItem* item = last_populated_item();
  ASSERT_TRUE(item);
  EXPECT_EQ(item.type, ImportDataItemType::kPayment);
  EXPECT_EQ(item.count, 40);
  EXPECT_EQ(item.invalidCount, 0);
  EXPECT_EQ(item.status, ImportDataItemImportStatus::kImported);
}

/// Tests that OnTotalFailure() triggers the failure callback.
TEST_F(IOSSafariDataImportClientTest, OnTotalFailure) {
  client()->RegisterCallbackOnImportFailure(base::BindRepeating(
      &IOSSafariDataImportClientTest::OnImportFailure, base::Unretained(this)));
  client()->OnTotalFailure();
  ASSERT_EQ(failure_count(), 1);
  ASSERT_TRUE(!last_populated_item());
}

/// Tests that the failure callback stays registered after being invoked, so
/// that every file that fails to load is reported.
TEST_F(IOSSafariDataImportClientTest, OnTotalFailureRepeated) {
  client()->RegisterCallbackOnImportFailure(base::BindRepeating(
      &IOSSafariDataImportClientTest::OnImportFailure, base::Unretained(this)));
  client()->OnTotalFailure();
  client()->OnTotalFailure();
  EXPECT_EQ(failure_count(), 2);
}
