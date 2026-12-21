// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_list_item_factory.h"

#import "base/memory/scoped_refptr.h"
#import "base/time/time.h"
#import "components/reading_list/core/reading_list_entry.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_list_item.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_list_item_accessibility_delegate.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_list_item_custom_action_factory.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_table_view_item.h"
#import "ios/chrome/grit/ios_strings.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace {

// Returns the copy URL custom accessibility action for `item`, or nil if
// absent.
UIAccessibilityCustomAction* FindCopyAccessibilityAction(
    id<ReadingListListItem> item) {
  NSString* copy_title = l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_COPY);
  for (UIAccessibilityCustomAction* action in
       [item.customActionFactory customActionsForItem:item]) {
    if ([action.name isEqualToString:copy_title]) {
      return action;
    }
  }
  return nil;
}

}  // namespace

class ReadingListListItemFactoryTest : public PlatformTest {
 public:
  ReadingListListItemFactoryTest()
      : PlatformTest(),
        entry_(base::MakeRefCounted<const ReadingListEntry>(
            GURL("https://www.google.com"),
            "Google",
            base::Time::Now())) {}

  ReadingListListItemFactoryTest(const ReadingListListItemFactoryTest&) =
      delete;
  ReadingListListItemFactoryTest& operator=(
      const ReadingListListItemFactoryTest&) = delete;

 protected:
  scoped_refptr<const ReadingListEntry> entry_;
};

// Tests that the accessibility delegate is properly passed to the generated
// ListItems.
TEST_F(ReadingListListItemFactoryTest, SetA11yDelegate) {
  id<ReadingListListItemAccessibilityDelegate> mockDelegate =
      OCMProtocolMock(@protocol(ReadingListListItemAccessibilityDelegate));
  ReadingListListItemFactory* factory =
      [[ReadingListListItemFactory alloc] init];
  factory.accessibilityDelegate = mockDelegate;
  id<ReadingListListItem> item =
      [factory cellItemForReadingListEntry:entry_.get() needsExplicitUpload:NO];
  EXPECT_EQ(item.customActionFactory.accessibilityDelegate, mockDelegate);
}

// Tests that the Copy URL accessibility action returns NO without an
// `accessibilityDelegate`.
TEST_F(ReadingListListItemFactoryTest,
       CopyURLAccessibilityActionReturnsNoWithoutDelegate) {
  ReadingListListItemFactory* factory =
      [[ReadingListListItemFactory alloc] init];
  id<ReadingListListItem> item =
      [factory cellItemForReadingListEntry:entry_.get() needsExplicitUpload:NO];
  UIAccessibilityCustomAction* copy_action = FindCopyAccessibilityAction(item);
  ASSERT_TRUE(copy_action);
  ASSERT_TRUE(copy_action.actionHandler);

  EXPECT_FALSE(copy_action.actionHandler(copy_action));
}

// Tests that the Copy URL accessibility action delegates to `copyItemURL:` when
// `accessibilityDelegate` is set.
TEST_F(ReadingListListItemFactoryTest,
       CopyURLAccessibilityActionDelegatesToAccessibilityDelegate) {
  ReadingListListItemFactory* factory =
      [[ReadingListListItemFactory alloc] init];
  OCMockObject<ReadingListListItemAccessibilityDelegate>* mock_delegate =
      OCMProtocolMock(@protocol(ReadingListListItemAccessibilityDelegate));
  factory.accessibilityDelegate = mock_delegate;
  id<ReadingListListItem> item =
      [factory cellItemForReadingListEntry:entry_.get() needsExplicitUpload:NO];
  UIAccessibilityCustomAction* copy_action = FindCopyAccessibilityAction(item);
  ASSERT_TRUE(copy_action);
  ASSERT_TRUE(copy_action.actionHandler);

  OCMExpect([mock_delegate copyItemURL:item]);
  EXPECT_TRUE(copy_action.actionHandler(copy_action));
  EXPECT_OCMOCK_VERIFY(mock_delegate);
}
