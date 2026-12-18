// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/about_chrome_table_view_controller.h"

#import "base/apple/foundation_util.h"
#import "ios/chrome/browser/settings/ui_bundled/about_chrome_table_view_controller_delegate.h"
#import "ios/chrome/browser/settings/ui_bundled/about_chrome_test_util.h"
#import "ios/chrome/browser/settings/ui_bundled/cells/version_item.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller_test.h"
#import "ios/chrome/grit/ios_strings.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"

// Fake delegate recording text copy requests from
// `AboutChromeTableViewController`.
@interface FakeAboutChromeDelegate
    : NSObject <AboutChromeTableViewControllerDelegate>
// Whether copy delegate calls should succeed. Defaults to YES.
@property(nonatomic, assign) BOOL allowCopy;
// Most recently requested text to copy.
@property(nonatomic, copy) NSString* copiedText;
// Controller that initiated the most recent copy request.
@property(nonatomic, weak) AboutChromeTableViewController* lastController;
@end

@implementation FakeAboutChromeDelegate

- (instancetype)init {
  if ((self = [super init])) {
    _allowCopy = YES;
  }
  return self;
}

#pragma mark - AboutChromeTableViewControllerDelegate

- (BOOL)aboutChromeTableViewController:
            (AboutChromeTableViewController*)controller
                    didRequestCopyText:(NSString*)text {
  self.lastController = controller;
  self.copiedText = text;
  return self.allowCopy;
}

@end

namespace {

class AboutChromeTableViewControllerTest
    : public LegacyChromeTableViewControllerTest {
 public:
  LegacyChromeTableViewController* InstantiateController() override {
    AboutChromeTableViewController* controller =
        [[AboutChromeTableViewController alloc] init];
    mock_snackbar_handler_ = OCMStrictProtocolMock(@protocol(SnackbarCommands));
    controller.snackbarHandler = mock_snackbar_handler_;
    return controller;
  }

 protected:
  // Returns the instantiated controller under test.
  AboutChromeTableViewController* AboutController() {
    return base::apple::ObjCCastStrict<AboutChromeTableViewController>(
        controller());
  }

  // Looks up the section-0 version footer and triggers a tap on its delegate.
  void TapVersionFooter() {
    AboutChromeTableViewController* about_controller = AboutController();
    VersionFooter* version_footer = base::apple::ObjCCastStrict<VersionFooter>(
        [about_controller tableView:about_controller.tableView
             viewForFooterInSection:0]);
    id<VersionFooterDelegate> footer_delegate = version_footer.delegate;
    ASSERT_TRUE(footer_delegate);
    [footer_delegate didTapVersionFooter:version_footer];
  }

  OCMockObject<SnackbarCommands>* mock_snackbar_handler_;
};

TEST_F(AboutChromeTableViewControllerTest, TestModel) {
  CreateController();
  CheckController();

  EXPECT_EQ(1, NumberOfSections());
  EXPECT_EQ(3, NumberOfItemsInSection(0));
  EXPECT_NE(nil, [controller().tableViewModel footerForSectionIndex:0]);
  CheckTextCellTextWithId(IDS_IOS_OPEN_SOURCE_LICENSES, 0, 0);
  CheckTextCellTextWithId(IDS_IOS_TERMS_OF_SERVICE, 0, 1);
  CheckTextCellTextWithId(IDS_IOS_PRIVACY_POLICY, 0, 2);
}

// Tests that tapping the version footer delegates the copy request and displays
// a confirmation snackbar when a delegate is set.
TEST_F(AboutChromeTableViewControllerTest,
       VersionFooterTapDelegatesCopyAndShowsSnackbar) {
  CreateController();
  AboutChromeTableViewController* about_controller = AboutController();
  FakeAboutChromeDelegate* delegate = [[FakeAboutChromeDelegate alloc] init];
  about_controller.delegate = delegate;

  NSString* expected_message = l10n_util::GetNSString(IDS_IOS_VERSION_COPIED);
  OCMExpect([mock_snackbar_handler_
      showSnackbarMessage:[OCMArg checkWithBlock:^BOOL(
                                      SnackbarMessage* message) {
        return [message.title isEqualToString:expected_message];
      }]
             bottomOffset:0]);

  ASSERT_NO_FATAL_FAILURE(TapVersionFooter());

  EXPECT_EQ(about_controller, delegate.lastController);
  EXPECT_NSEQ(ExpectedAboutChromeVersionString(), delegate.copiedText);
  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);
}

// Tests that tapping the version footer is ignored when `delegate` is nil.
TEST_F(AboutChromeTableViewControllerTest,
       VersionFooterTapWithoutDelegateDoesNotShowSnackbar) {
  CreateController();

  ASSERT_NO_FATAL_FAILURE(TapVersionFooter());

  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);
}

// Tests that `-settingsWillBeDismissed` clears `delegate` so subsequent
// version footer taps do not request copies or show a snackbar.
TEST_F(AboutChromeTableViewControllerTest,
       VersionFooterTapIgnoredAfterSettingsWillBeDismissed) {
  CreateController();
  AboutChromeTableViewController* about_controller = AboutController();
  FakeAboutChromeDelegate* delegate = [[FakeAboutChromeDelegate alloc] init];
  about_controller.delegate = delegate;

  [about_controller settingsWillBeDismissed];
  EXPECT_EQ(nil, about_controller.delegate);

  ASSERT_NO_FATAL_FAILURE(TapVersionFooter());

  EXPECT_NSEQ(nil, delegate.copiedText);
  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);
}

// Tests that tapping the version footer does not show a snackbar when
// `delegate` declines the copy request.
TEST_F(AboutChromeTableViewControllerTest,
       VersionFooterTapDoesNotShowSnackbarWhenDelegateDeclinesCopy) {
  CreateController();
  AboutChromeTableViewController* about_controller = AboutController();
  FakeAboutChromeDelegate* delegate = [[FakeAboutChromeDelegate alloc] init];
  delegate.allowCopy = NO;
  about_controller.delegate = delegate;

  ASSERT_NO_FATAL_FAILURE(TapVersionFooter());

  EXPECT_NSEQ(ExpectedAboutChromeVersionString(), delegate.copiedText);
  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);
}

}  // namespace
