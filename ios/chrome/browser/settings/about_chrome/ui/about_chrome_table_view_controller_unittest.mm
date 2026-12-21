// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/about_chrome/ui/about_chrome_table_view_controller.h"

#import <string>

#import "base/apple/foundation_util.h"
#import "base/strings/sys_string_conversions.h"
#import "components/version_info/version_info.h"
#import "ios/chrome/browser/settings/about_chrome/ui/about_chrome_mutator.h"
#import "ios/chrome/browser/settings/ui_bundled/cells/version_item.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller_test.h"
#import "ios/chrome/common/channel_info.h"
#import "ios/chrome/grit/ios_strings.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"

// Fake mutator recording text copy requests from
// `AboutChromeTableViewController`.
@interface FakeAboutChromeMutator : NSObject <AboutChromeMutator>
// Most recently requested text to copy.
@property(nonatomic, copy) NSString* copiedText;
@end

@implementation FakeAboutChromeMutator

#pragma mark - AboutChromeMutator

- (void)copyText:(NSString*)text {
  self.copiedText = text;
}

@end

namespace {

// Returns the expected Chrome version string copied by About Chrome.
NSString* ExpectedAboutChromeVersionString() {
  std::string version(version_info::GetVersionNumber());
  std::string modifier = GetChannelString();
  if (!modifier.empty()) {
    version = version + " " + modifier;
  }
  return base::SysUTF8ToNSString(version);
}

// Triggers a tap on `view_controller`'s version footer; uses `ASSERT_TRUE`, so
// invoke inside `ASSERT_NO_FATAL_FAILURE`.
void TapAboutChromeVersionFooter(
    AboutChromeTableViewController* view_controller) {
  VersionFooter* version_footer = base::apple::ObjCCastStrict<VersionFooter>(
      [view_controller tableView:view_controller.tableView
          viewForFooterInSection:0]);
  id<VersionFooterDelegate> footer_delegate = version_footer.delegate;
  ASSERT_TRUE(footer_delegate);
  [footer_delegate didTapVersionFooter:version_footer];
}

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

// Tests that tapping the version footer forwards the copy request to `mutator`
// and displays a confirmation snackbar.
TEST_F(AboutChromeTableViewControllerTest,
       VersionFooterTapCallsMutatorAndShowsSnackbar) {
  CreateController();
  AboutChromeTableViewController* about_controller = AboutController();
  FakeAboutChromeMutator* mutator = [[FakeAboutChromeMutator alloc] init];
  about_controller.mutator = mutator;

  NSString* expected_message = l10n_util::GetNSString(IDS_IOS_VERSION_COPIED);
  OCMExpect([mock_snackbar_handler_
      showSnackbarMessage:[OCMArg checkWithBlock:^BOOL(
                                      SnackbarMessage* message) {
        return [message.title isEqualToString:expected_message];
      }]
             bottomOffset:0]);

  ASSERT_NO_FATAL_FAILURE(TapAboutChromeVersionFooter(about_controller));

  EXPECT_NSEQ(ExpectedAboutChromeVersionString(), mutator.copiedText);
  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);
}

// Tests that tapping the version footer is ignored when `mutator` is nil.
TEST_F(AboutChromeTableViewControllerTest,
       VersionFooterTapWithoutMutatorDoesNotShowSnackbar) {
  CreateController();

  ASSERT_NO_FATAL_FAILURE(TapAboutChromeVersionFooter(AboutController()));

  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);
}

}  // namespace
