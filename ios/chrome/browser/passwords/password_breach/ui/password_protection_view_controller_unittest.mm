// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/password_breach/ui/password_protection_view_controller.h"

#import "components/strings/grit/components_strings.h"
#import "ios/chrome/common/ui/button_stack/button_stack_configuration.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

using PasswordProtectionViewControllerTest = PlatformTest;

// Tests that saved-password warnings display the saved-password title and
// primary action button strings.
TEST_F(PasswordProtectionViewControllerTest, SavedPasswordStrings) {
  PasswordProtectionViewController* view_controller =
      [[PasswordProtectionViewController alloc] initForSavedPasswordWarning];
  [view_controller loadViewIfNeeded];

  EXPECT_NSEQ(view_controller.titleString,
              l10n_util::GetNSString(
                  IDS_PAGE_INFO_CHANGE_PASSWORD_SAVED_PASSWORD_SUMMARY));
  EXPECT_NSEQ(view_controller.configuration.primaryActionString,
              l10n_util::GetNSString(IDS_PAGE_INFO_CHECK_PASSWORDS_BUTTON));
}

// Tests that enterprise warnings display the enterprise title and change
// password primary action button strings.
TEST_F(PasswordProtectionViewControllerTest, EnterpriseWarningStrings) {
  PasswordProtectionViewController* view_controller =
      [[PasswordProtectionViewController alloc] initForEnterpriseWarning];
  [view_controller loadViewIfNeeded];

  EXPECT_NSEQ(view_controller.titleString,
              l10n_util::GetNSString(IDS_PAGE_INFO_CHANGE_PASSWORD_SUMMARY));
  EXPECT_NSEQ(view_controller.configuration.primaryActionString,
              l10n_util::GetNSString(IDS_PAGE_INFO_CHANGE_PASSWORD_BUTTON));
}

}  // namespace
