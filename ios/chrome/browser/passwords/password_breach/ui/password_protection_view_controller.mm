// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/password_breach/ui/password_protection_view_controller.h"

#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/passwords/password_breach/public/password_breach_constants.h"
#import "ios/chrome/common/ui/button_stack/button_stack_configuration.h"
#import "ui/base/l10n/l10n_util.h"

@implementation PasswordProtectionViewController {
  // Whether the warning is for a reused enterprise password.
  BOOL _enterpriseWarning;
}

#pragma mark - Initialization

- (instancetype)initForSavedPasswordWarning {
  self = [super initWithConfiguration:[[ButtonStackConfiguration alloc] init]];
  if (self) {
    _enterpriseWarning = NO;
  }
  return self;
}

- (instancetype)initForEnterpriseWarning {
  self = [super initWithConfiguration:[[ButtonStackConfiguration alloc] init]];
  if (self) {
    _enterpriseWarning = YES;
  }
  return self;
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  self.image = [UIImage imageNamed:@"legacy_password_breach_illustration"];
  self.titleString = l10n_util::GetNSString(
      _enterpriseWarning
          ? IDS_PAGE_INFO_CHANGE_PASSWORD_SUMMARY
          : IDS_PAGE_INFO_CHANGE_PASSWORD_SAVED_PASSWORD_SUMMARY);
  self.configuration.primaryActionString = l10n_util::GetNSString(
      _enterpriseWarning ? IDS_PAGE_INFO_CHANGE_PASSWORD_BUTTON
                         : IDS_PAGE_INFO_CHECK_PASSWORDS_BUTTON);
  [super viewDidLoad];
  self.view.accessibilityIdentifier =
      kPasswordProtectionViewAccessibilityIdentifier;
}

@end
