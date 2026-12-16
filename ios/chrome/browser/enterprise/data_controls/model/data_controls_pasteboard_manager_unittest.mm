// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_pasteboard_manager.h"

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import "base/memory/raw_ptr.h"
#import "base/run_loop.h"
#import "base/scoped_observation.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/thread_pool/thread_pool_instance.h"
#import "base/test/ios/wait_util.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "components/enterprise/connectors/core/cloud_content_scanning/binary_upload_service.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/pasteboard_content_handler_ios.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_pasteboard_manager_observer.h"
#import "ios/chrome/browser/enterprise/data_controls/model/data_controls_test_utils.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/test/ios/ui_image_test_utils.h"
#import "url/gurl.h"

using base::test::ios::kWaitForUIElementTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

namespace data_controls {

namespace {

const char kSourceURL[] = "https://chromium.org";
const char kPasteboardString[] = "test";
const char kNewPasteboardString[] = "new content";

class TestObserver : public DataControlsPasteboardManagerObserver {
 public:
  void OnPasteboardContentChanged() override { future_.SetValue(true); }
  bool Notified() { return future_.IsReady(); }

  bool Wait() { return future_.Take(); }

 private:
  base::test::TestFuture<bool> future_;
};

}  // namespace

class DataControlsPasteboardManagerTest : public PlatformTest {
 protected:
  DataControlsPasteboardManagerTest() {
    profile_ =
        profile_manager_.AddProfileWithBuilder(TestProfileIOS::Builder());
    manager_ = DataControlsPasteboardManager::GetInstance();
  }

  void TearDown() override {
    manager_->ResetForTesting();
    PlatformTest::TearDown();
  }

  bool IsObserving() const { return manager_->pasteboard_observer_ != nil; }

  void ResetManager() { manager_->ResetForTesting(); }

  void CallOnPasteboardChanged(UIPasteboard* pasteboard) {
    manager_->OnPasteboardChanged(pasteboard);
  }

  void RestoreItemsToGeneralPasteboard() {
    // Wait for the internal state to be updated. This is necessary as we access
    // the pasteboard async due to bugs in UIPasteboard that block the thread
    // accessing it.
    ASSERT_TRUE(WaitForKnownPasteboardSource());
    base::test::TestFuture<void> future;
    manager_->RestoreItemsToGeneralPasteboardIfNeeded(future.GetCallback());
    EXPECT_TRUE(future.Wait());
  }

  void RestorePlaceholderToGeneralPasteboard() {
    // Wait for the internal state to be updated. This is necessary as we access
    // the pasteboard async due to bugs in UIPasteboard that block the thread
    // accessing it.
    ASSERT_TRUE(WaitForKnownPasteboardSource());

    manager_->RestorePlaceholderToGeneralPasteboardIfNeeded();
  }

  // Flushes pending thread-pool tasks and runs the main sequence until
  // previously posted replies have executed.
  void FlushThreadPoolAndMainSequence() {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  base::test::TaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<ProfileIOS> profile_;

  raw_ptr<DataControlsPasteboardManager> manager_;
};

// Tests that DataControlsPasteboardManager returns an empty pasteboard source
// after initialization.
TEST_F(DataControlsPasteboardManagerTest, InitialState) {
  PasteboardSource pasteboard_source =
      manager_->GetCurrentPasteboardItemsSource();

  EXPECT_TRUE(pasteboard_source.source_url.is_empty());
  EXPECT_FALSE(pasteboard_source.source_profile);
}

// Tests that DataControlsPasteboardManager returns the pasteboard source only
// after setting the source and the pasteboard items change.
TEST_F(DataControlsPasteboardManagerTest, SetAndGetSource) {
  GURL source_url(kSourceURL);
  manager_->SetNextPasteboardItemsSource(source_url, profile_,
                                         /* os_clipboard_allowed= */ true);

  PasteboardSource pasteboard_source =
      manager_->GetCurrentPasteboardItemsSource();

  // Source should not be available yet, as the pasteboard hasn't changed.
  EXPECT_TRUE(pasteboard_source.source_url.is_empty());
  EXPECT_FALSE(pasteboard_source.source_profile);

  // Simulate a pasteboard change.
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);

  EXPECT_TRUE(WaitForKnownPasteboardSource());

  // Now the source should be available.
  pasteboard_source = manager_->GetCurrentPasteboardItemsSource();
  EXPECT_EQ(source_url, pasteboard_source.source_url);
  EXPECT_EQ(profile_, pasteboard_source.source_profile);
}

// Tests that DataControlsPasteboardManager discards the stored pasteboard
// source when the corresponding pasteboard items are replaced with new ones.
TEST_F(DataControlsPasteboardManagerTest,
       SourceIsInvalidatedAfterPasteboardChange) {
  // Set up pasteboard source and items.
  GURL source_url(kSourceURL);
  manager_->SetNextPasteboardItemsSource(source_url, profile_,
                                         /* os_clipboard_allowed= */ true);
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);

  EXPECT_TRUE(WaitForKnownPasteboardSource());
  // There should be a known pasteboard source.
  PasteboardSource pasteboard_source =
      manager_->GetCurrentPasteboardItemsSource();
  EXPECT_EQ(source_url, pasteboard_source.source_url);
  EXPECT_EQ(profile_, pasteboard_source.source_profile);

  // Updating the pasteboard should invalidate the known pasteboard source.
  UIPasteboard.generalPasteboard.string = @(kNewPasteboardString);

  EXPECT_TRUE(WaitForUnknownPasteboardSource());

  // Pasteboard source should be empty now.
  pasteboard_source = manager_->GetCurrentPasteboardItemsSource();
  EXPECT_TRUE(pasteboard_source.source_url.is_empty());
  EXPECT_FALSE(pasteboard_source.source_profile);
}

// Tests that DataControlsPasteboardManager discards the stored pasteboard
// source when the pasteboard content changes outside the app.
TEST_F(DataControlsPasteboardManagerTest,
       SourceIsInvalidatedAfterExternalPasteboardChange) {
  // Set up pasteboard source and items.
  GURL source_url(kSourceURL);
  manager_->SetNextPasteboardItemsSource(source_url, profile_,
                                         /* os_clipboard_allowed= */ true);
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);

  EXPECT_TRUE(WaitForKnownPasteboardSource());
  // There should be a known pasteboard source.
  PasteboardSource pasteboard_source =
      manager_->GetCurrentPasteboardItemsSource();
  EXPECT_EQ(source_url, pasteboard_source.source_url);
  EXPECT_EQ(profile_, pasteboard_source.source_profile);

  // Create a partial mock of the pasteboard to simulate the pasteboard contents
  // changing outside of the app.
  NSInteger original_change_count = UIPasteboard.generalPasteboard.changeCount;
  __block NSInteger change_count = original_change_count;
  id mock_pasteboard = OCMPartialMock(UIPasteboard.generalPasteboard);

  // Increase the changeCount value of the Pasteboard whenever it is queried to
  // simulate a Pasteboard change.
  OCMStub([mock_pasteboard changeCount]).andDo(^(NSInvocation* invocation) {
    NSInteger new_change_count = change_count++;
    [invocation setReturnValue:&new_change_count];
  });

  // Simulate the app going to the background.
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationWillResignActiveNotification
                    object:nil
                  userInfo:nil];

  // The pasteboard observer should query and cache the pasteboard count when
  // the app is going to the background. We compare the cached value with the
  // current one when the app is active again and use a change as a signal that
  // the pasteboard source should be invalidated.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(
      kWaitForUIElementTimeout, /* run_message_loop= */ true, ^bool {
        return change_count > original_change_count;
      }));

  // Simulate the app becoming active again.
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationDidBecomeActiveNotification
                    object:nil
                  userInfo:nil];

  // The pasteboard source should be invalidated because the pasteboard was
  // updated outside the app.
  EXPECT_TRUE(WaitForUnknownPasteboardSource());
  pasteboard_source = manager_->GetCurrentPasteboardItemsSource();
  EXPECT_TRUE(pasteboard_source.source_url.is_empty());
  EXPECT_FALSE(pasteboard_source.source_profile);
}

// Tests that protected items are replaced with a placeholder after being set.
TEST_F(DataControlsPasteboardManagerTest, ReplaceItems) {
  GURL source_url(kSourceURL);
  manager_->SetNextPasteboardItemsSource(source_url, profile_,
                                         /* os_clipboard_allowed= */ false);
  // Setting something in the pasteboard should trigger a replacement.
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);

  EXPECT_TRUE(WaitForStringInPasteboard(l10n_util::GetNSString(
      IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE)));
}

// Tests that protected items are still replaced with a placeholder and tracked
// as a known source when the app resigns active immediately after copying.
TEST_F(DataControlsPasteboardManagerTest,
       ReplaceItemsWhenWillResignActiveFollowsCopy) {
  GURL source_url(kSourceURL);
  manager_->SetNextPasteboardItemsSource(source_url, profile_,
                                         /*os_clipboard_allowed=*/false);
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationWillResignActiveNotification
                    object:nil
                  userInfo:nil];

  EXPECT_TRUE(WaitForStringInPasteboard(l10n_util::GetNSString(
      IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE)));
  ASSERT_TRUE(WaitForKnownPasteboardSource());

  // Flush the thread pool and main sequence so any trailing
  // `UIPasteboardChangedNotification` reply from writing the placeholder runs
  // and is verified to be deduplicated without invalidating the known source.
  FlushThreadPoolAndMainSequence();

  PasteboardSource pasteboard_source =
      manager_->GetCurrentPasteboardItemsSource();
  EXPECT_EQ(source_url, pasteboard_source.source_url);
  EXPECT_EQ(profile_, pasteboard_source.source_profile);
}

// Tests that protected items are restored to the pasteboard.
TEST_F(DataControlsPasteboardManagerTest,
       RestoreItemsToGeneralPasteboardIfNeededRestoresProtectedItems) {
  GURL source_url(kSourceURL);
  manager_->SetNextPasteboardItemsSource(source_url, profile_,
                                         /* os_clipboard_allowed= */ false);
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);

  EXPECT_TRUE(WaitForStringInPasteboard(l10n_util::GetNSString(
      IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE)));

  // Restore the original items.
  RestoreItemsToGeneralPasteboard();

  EXPECT_TRUE(WaitForStringInPasteboard(@(kPasteboardString)));
}

// Tests that nothing is restored to the pasteboard if the items are not
// protected.
TEST_F(DataControlsPasteboardManagerTest,
       RestoreItemsToGeneralPasteboardIfNeededDoesNothingForUnprotectedItems) {
  // Set up pasteboard source and items with os_clipboard_allowed=true.
  GURL source_url(kSourceURL);
  manager_->SetNextPasteboardItemsSource(source_url, profile_,
                                         /* os_clipboard_allowed= */ true);
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);

  RestoreItemsToGeneralPasteboard();

  EXPECT_TRUE(WaitForKnownPasteboardSource());

  // The pasteboard should still contain the original string.
  EXPECT_NSEQ(@(kPasteboardString), UIPasteboard.generalPasteboard.string);
}

// Tests that the placeholder is restored to the pasteboard.
TEST_F(DataControlsPasteboardManagerTest,
       RestorePlaceholderToGeneralPasteboardIfNeededRestoresPlaceholder) {
  GURL source_url(kSourceURL);
  manager_->SetNextPasteboardItemsSource(source_url, profile_,
                                         /* os_clipboard_allowed= */ false);
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);

  EXPECT_TRUE(WaitForKnownPasteboardSource());

  EXPECT_NSNE(@(kPasteboardString), UIPasteboard.generalPasteboard.string);

  // Restore the original items and then the placeholder.
  RestoreItemsToGeneralPasteboard();
  RestorePlaceholderToGeneralPasteboard();

  EXPECT_TRUE(WaitForStringInPasteboard(l10n_util::GetNSString(
      IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE)));
}

// Tests that nothing is restored to the pasteboard if the items are not
// protected.
TEST_F(
    DataControlsPasteboardManagerTest,
    RestorePlaceholderToGeneralPasteboardIfNeededDoesNothingForUnprotectedItems) {
  GURL source_url(kSourceURL);
  manager_->SetNextPasteboardItemsSource(source_url, profile_,
                                         /* os_clipboard_allowed= */ true);
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);

  // Try to restore the placeholder.
  RestorePlaceholderToGeneralPasteboard();

  // The original string should be in the pasteboard.
  EXPECT_TRUE(WaitForStringInPasteboard(@(kPasteboardString)));
}

// Tests that asynchronous pasteboard changes correctly handle concurrent external modifications.
TEST_F(DataControlsPasteboardManagerTest, RaceConditionExternalChangeDuringAsync) {
  GURL source_url(kSourceURL);
  manager_->SetNextPasteboardItemsSource(source_url, profile_,
                                         /* os_clipboard_allowed= */ false);
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);

  EXPECT_TRUE(WaitForKnownPasteboardSource());

  // Simulate an asynchronous call to modify the pasteboard (e.g. restoring items).
  // The actual writing happens on the ThreadPool, so it is queued in task_environment_.
  base::test::TestFuture<void> future;
  manager_->RestoreItemsToGeneralPasteboardIfNeeded(future.GetCallback());

  // While the async modification is queued (before it executes), simulate a user
  // copying new text in another app. This will trigger OnPasteboardChanged, which
  // should advance the state to kUnknownSource.
  UIPasteboard.generalPasteboard.string = @"User copied this from Notes app";
  CallOnPasteboardChanged(UIPasteboard.generalPasteboard);

  // Let the queued async modification complete.
  EXPECT_TRUE(future.Wait());

  // The async modification should have aborted because the state was no longer kKnownSource.
  // The pasteboard should still contain the user's text, not the restored DLP data.
  EXPECT_NSEQ(@"User copied this from Notes app", UIPasteboard.generalPasteboard.string);
}

// Tests that observers are notified when the pasteboard changes.
TEST_F(DataControlsPasteboardManagerTest, ObserverNotified) {
  TestObserver observer;
  manager_->AddObserver(&observer);

  // Test that it should not receive a notification if not pasteboard content
  // change.
  EXPECT_FALSE(observer.Notified());

  // Simulate a pasteboard change.
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);

  // Simulate observer will receive a notification.
  EXPECT_TRUE(observer.Wait());

  // Simulat when a tab is destory, it is no longer observing.
  manager_->RemoveObserver(&observer);

  // Simulate another pasteboard change.
  UIPasteboard.generalPasteboard.string = @(kNewPasteboardString);

  // The observer should not be notified since it was removed.
  EXPECT_FALSE(observer.Notified());
}

// Tests that multiple observers are all notified.
TEST_F(DataControlsPasteboardManagerTest, MultipleObserversNotified) {
  TestObserver observer1;
  TestObserver observer2;
  manager_->AddObserver(&observer1);
  manager_->AddObserver(&observer2);

  EXPECT_FALSE(observer1.Notified());
  EXPECT_FALSE(observer2.Notified());

  // Simulate a pasteboard change.
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);

  // Wait for both observers to be notified.
  EXPECT_TRUE(observer1.Wait());
  EXPECT_TRUE(observer2.Wait());

  manager_->RemoveObserver(&observer1);
  manager_->RemoveObserver(&observer2);
}

// Tests that GetPasteboardTextAndImage invokes the callback with two empty
// strings if the pasteboard is empty.
TEST_F(DataControlsPasteboardManagerTest, GetEmptyStringFromEmptyPasteboard) {
  // Clear the pasteboard.
  UIPasteboard.generalPasteboard.items = @[];
  base::test::TestFuture<std::optional<enterprise_connectors::PasteboardInfo>>
      future;

  manager_->GetPasteboardTextAndImage(future.GetCallback());
  std::optional<enterprise_connectors::PasteboardInfo> result = future.Take();

  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->text.empty());
  EXPECT_TRUE(result->image.empty());
}

// Tests that GetPasteboardTextAndImage invokes the callback with the correct
// text string and empty image string.
TEST_F(DataControlsPasteboardManagerTest, GetPasteboardText) {
  base::test::TestFuture<std::optional<enterprise_connectors::PasteboardInfo>>
      future;

  // Set the pasteboard string.
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);

  manager_->GetPasteboardTextAndImage(future.GetCallback());
  std::optional<enterprise_connectors::PasteboardInfo> result = future.Take();

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->text, kPasteboardString);
  EXPECT_TRUE(result->image.empty());
}

// Tests that GetPasteboardTextAndImage invokes the callback with the actual
// copied text string if the pasteboard is replaced with placeholder.
TEST_F(DataControlsPasteboardManagerTest,
       GetCorrectPasteboardTextWhenReplacedWithPlaceholder) {
  // Clear the pasteboard.
  UIPasteboard.generalPasteboard.items = @[];
  base::test::TestFuture<std::optional<enterprise_connectors::PasteboardInfo>>
      future;

  GURL source_url(kSourceURL);
  manager_->SetNextPasteboardItemsSource(source_url, profile_,
                                         /* os_clipboard_allowed= */ false);
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);

  // Wait until the internal state settles.
  EXPECT_TRUE(WaitForKnownPasteboardSource());

  manager_->GetPasteboardTextAndImage(future.GetCallback());
  std::optional<enterprise_connectors::PasteboardInfo> result = future.Take();

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->text, kPasteboardString);
  EXPECT_TRUE(result->image.empty());
}

// Tests that GetPasteboardTextAndImage invokes the callback with empty text
// string and correct the Base64 encoded image string if pasteboard only has one
// image.
TEST_F(DataControlsPasteboardManagerTest, GetPasteboardImage) {
  // Clear the pasteboard.
  UIPasteboard.generalPasteboard.items = @[];
  base::test::TestFuture<std::optional<enterprise_connectors::PasteboardInfo>>
      future;

  UIImage* test_image = ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
      CGSizeMake(10, 10), [UIColor greenColor]);
  UIPasteboard.generalPasteboard.image = test_image;

  NSData* image_data = UIImagePNGRepresentation(test_image);
  NSString* image_string =
      [image_data base64EncodedStringWithOptions:/*No Formatting*/ 0];
  std::string expected_image = base::SysNSStringToUTF8(image_string);

  manager_->GetPasteboardTextAndImage(future.GetCallback());
  std::optional<enterprise_connectors::PasteboardInfo> result = future.Take();

  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->text.empty());
  EXPECT_EQ(result->image, expected_image);
}

// Tests that GetPasteboardTextAndImage invokes the callback with the correct
// concatenated text string if multiple text items and an image item exist in
// the pasteboard at the same time.
TEST_F(DataControlsPasteboardManagerTest, GetPasteboardMultiTextAndImage) {
  // Clear the pasteboard.
  UIPasteboard.generalPasteboard.items = @[];
  base::test::TestFuture<std::optional<enterprise_connectors::PasteboardInfo>>
      future;

  UIImage* test_image = ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
      CGSizeMake(10, 10), [UIColor greenColor]);

  UIPasteboard.generalPasteboard.items = @[
    @{UTTypeUTF8PlainText.identifier : @(kPasteboardString)},
    @{UTTypeUTF8PlainText.identifier : @(kNewPasteboardString)},
    @{UTTypePNG.identifier : test_image}
  ];

  NSData* image_data = UIImagePNGRepresentation(test_image);
  NSString* image_string =
      [image_data base64EncodedStringWithOptions:/*No Formatting*/ 0];
  std::string expected_image = base::SysNSStringToUTF8(image_string);

  manager_->GetPasteboardTextAndImage(future.GetCallback());
  std::optional<enterprise_connectors::PasteboardInfo> result = future.Take();

  ASSERT_TRUE(result.has_value());
  std::string expected_text =
      std::string(kPasteboardString).append(kNewPasteboardString);
  EXPECT_EQ(result->text, expected_text);
  EXPECT_EQ(result->image, expected_image);
}

// Tests that GetPasteboardTextAndImage invokes the callback with only the first
// image string if there are multiple image items in the pasteboard.
TEST_F(DataControlsPasteboardManagerTest, GetCorrectPasteboardFirstImageOnly) {
  // Clear the pasteboard.
  UIPasteboard.generalPasteboard.items = @[];
  base::test::TestFuture<std::optional<enterprise_connectors::PasteboardInfo>>
      future;

  UIImage* test_image_green =
      ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
          CGSizeMake(10, 10), [UIColor greenColor]);
  UIImage* test_image_blue =
      ui::test::uiimage_utils::UIImageWithSizeAndSolidColor(
          CGSizeMake(10, 10), [UIColor blueColor]);

  UIPasteboard.generalPasteboard.items = @[
    @{UTTypePNG.identifier : test_image_green},
    @{UTTypePNG.identifier : test_image_blue}
  ];

  NSData* image_data_green = UIImagePNGRepresentation(test_image_green);
  NSString* image_string_green =
      [image_data_green base64EncodedStringWithOptions:/*No Formatting*/ 0];
  std::string expected_image_green =
      base::SysNSStringToUTF8(image_string_green);

  NSData* image_data_blue = UIImagePNGRepresentation(test_image_blue);
  NSString* image_string_blue =
      [image_data_blue base64EncodedStringWithOptions:/*No Formatting*/ 0];
  std::string expected_image_blue = base::SysNSStringToUTF8(image_string_blue);

  manager_->GetPasteboardTextAndImage(future.GetCallback());
  std::optional<enterprise_connectors::PasteboardInfo> result = future.Take();

  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->text.empty());
  EXPECT_EQ(result->image, expected_image_green);
  EXPECT_NE(result->image, expected_image_blue);
}

// Tests that `GetPasteboardTextAndImage` invokes the callback with an empty
// image string when the pasteboard image content reaches or exceeds
// `BinaryUploadService::kMaxUploadSizeBytes`.
TEST_F(DataControlsPasteboardManagerTest,
       GetPasteboardImageExceedsLimitReturnsEmptyImage) {
  // Clear the pasteboard.
  UIPasteboard.generalPasteboard.items = @[];
  base::test::TestFuture<std::optional<enterprise_connectors::PasteboardInfo>>
      future;

  NSData* large_image_data =
      [NSMutableData dataWithLength:enterprise_connectors::BinaryUploadService::
                                        kMaxUploadSizeBytes];

  UIPasteboard.generalPasteboard.items =
      @[ @{UTTypePNG.identifier : large_image_data} ];

  manager_->GetPasteboardTextAndImage(future.GetCallback());
  std::optional<enterprise_connectors::PasteboardInfo> result = future.Take();

  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->text.empty());
  EXPECT_TRUE(result->image.empty());
}

// Tests that GetPasteboardTextAndImage invokes the callback with std::nullopt
// when the pasteboard text content is larger than
// kMaxPasteboardContentSizeToProcess.
TEST_F(DataControlsPasteboardManagerTest,
       GetPasteboardTextExceedsLimitReturnsNullopt) {
  // Clear the pasteboard.
  UIPasteboard.generalPasteboard.items = @[];
  base::test::TestFuture<std::optional<enterprise_connectors::PasteboardInfo>>
      future;

  std::string large_string(kMaxPasteboardContentSizeToProcess + 1, 'a');
  NSString* large_nsstring = base::SysUTF8ToNSString(large_string);

  UIPasteboard.generalPasteboard.items =
      @[ @{UTTypeUTF8PlainText.identifier : large_nsstring} ];

  manager_->GetPasteboardTextAndImage(future.GetCallback());
  std::optional<enterprise_connectors::PasteboardInfo> result = future.Take();

  EXPECT_FALSE(result.has_value());
}

// Tests that `DataControlsPasteboardManager` observes notifications only while
// it has observers or a tracked pasteboard source, and stops automatically when
// idle.
TEST_F(DataControlsPasteboardManagerTest, StopsObservingWhenIdle) {
  EXPECT_FALSE(IsObserving());

  TestObserver observer;
  base::ScopedObservation<DataControlsPasteboardManager,
                          DataControlsPasteboardManagerObserver>
      observation(&observer);
  observation.Observe(manager_);
  EXPECT_TRUE(IsObserving());

  UIPasteboard.generalPasteboard.string = @(kPasteboardString);
  EXPECT_TRUE(observer.Wait());

  // Removing the last observer with no tracked source stops observation.
  observation.Reset();
  EXPECT_FALSE(IsObserving());

  // Setting a source starts observing even with no observers, and stays active
  // while the source is known.
  manager_->SetNextPasteboardItemsSource(GURL(kSourceURL), profile_,
                                         /*os_clipboard_allowed=*/true);
  EXPECT_TRUE(IsObserving());

  UIPasteboard.generalPasteboard.string = @(kNewPasteboardString);
  ASSERT_TRUE(WaitForKnownPasteboardSource());
  EXPECT_TRUE(IsObserving());

  // Invalidating the source with no observers stops observation automatically.
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);
  ASSERT_TRUE(WaitForUnknownPasteboardSource());
  EXPECT_FALSE(IsObserving());
}

// Tests that `ResetForTesting()` stops observing pasteboard and app lifecycle
// notifications until observation is started again.
TEST_F(DataControlsPasteboardManagerTest, ResetForTestingStopsObserving) {
  TestObserver observer;
  base::ScopedObservation<DataControlsPasteboardManager,
                          DataControlsPasteboardManagerObserver>
      observation(&observer);
  observation.Observe(manager_);
  EXPECT_TRUE(IsObserving());

  // Verify the observer receives notifications before reset.
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);
  EXPECT_TRUE(observer.Wait());

  ResetManager();
  EXPECT_FALSE(IsObserving());

  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationWillResignActiveNotification
                    object:nil
                  userInfo:nil];
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationDidBecomeActiveNotification
                    object:nil
                  userInfo:nil];
  UIPasteboard.generalPasteboard.string = @(kNewPasteboardString);

  // Flush the thread pool and main sequence to confirm no callback fires.
  FlushThreadPoolAndMainSequence();
  EXPECT_FALSE(observer.Notified());

  observation.Reset();
  observation.Observe(manager_);
  EXPECT_TRUE(IsObserving());
  UIPasteboard.generalPasteboard.string = @(kPasteboardString);
  EXPECT_TRUE(observer.Wait());
}

}  // namespace data_controls
