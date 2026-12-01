// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/notify_auto_signin_view_controller.h"

#import "base/strings/sys_string_conversions.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/rtl_geometry.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

constexpr int kBackgroundColor = 0x4285F4;

constexpr CGFloat kAvatarSymbolSize = 24.0;

}  // namespace

@interface NotifyUserAutoSigninViewController ()

// Username, corresponding to Credential.id field in JS.
@property(copy, nonatomic) NSString* username;

@end

@implementation NotifyUserAutoSigninViewController

@synthesize username = _username;

- (instancetype)initWithUsername:(NSString*)username {
  self = [super initWithNibName:nil bundle:nil];
  if (self) {
    _username = username;
  }
  return self;
}

- (void)viewDidLoad {
  [super viewDidLoad];

  self.view.backgroundColor = UIColorFromRGB(kBackgroundColor);
  self.view.translatesAutoresizingMaskIntoConstraints = NO;

  // Blue background view for notification.
  UIView* contentView = [[UIView alloc] init];
  contentView.translatesAutoresizingMaskIntoConstraints = NO;
  contentView.userInteractionEnabled = NO;

  // View containing "Signing in as ..." text.
  UILabel* textView = [[UILabel alloc] init];
  textView.translatesAutoresizingMaskIntoConstraints = NO;
  const CGFloat kBody1FontSize = 14.0;
  const UIFontWeight kBody1FontWeight = UIFontWeightRegular;
  UIFont* font = [UIFont systemFontOfSize:kBody1FontSize
                                   weight:kBody1FontWeight];
  textView.text =
      l10n_util::GetNSStringF(IDS_MANAGE_PASSWORDS_AUTO_SIGNIN_TITLE,
                              base::SysNSStringToUTF16(_username));
  textView.font = font;
  textView.textColor = [UIColor whiteColor];
  textView.userInteractionEnabled = NO;

  // Load the placeholder user's avatar.
  UIImage* placeholderAvatar =
      SymbolWithPointSize(SymbolPersonCropCircle, kAvatarSymbolSize);
  // View containing user's avatar.
  UIImageView* avatarView =
      [[UIImageView alloc] initWithImage:placeholderAvatar];
  avatarView.translatesAutoresizingMaskIntoConstraints = NO;
  avatarView.userInteractionEnabled = NO;

  // Add subviews.
  [contentView addSubview:textView];
  [contentView addSubview:avatarView];
  [self.view addSubview:contentView];

  // Text view must leave 48pt on the left for user's avatar. Set the
  // constraints.
  NSDictionary* childrenViewsDictionary = @{
    @"text" : textView,
    @"avatar" : avatarView,
  };
  NSDictionary* metrics = @{@"avatarSize" : @(kAvatarSymbolSize)};
  NSArray* childrenConstraints = @[
    @"V:|[text]|",
    @"V:|-12-[avatar(==avatarSize)]-12-|",
    @"H:|-12-[avatar(==avatarSize)]-12-[text]-12-|",
  ];
  ApplyVisualConstraintsWithMetrics(childrenConstraints,
                                    childrenViewsDictionary, metrics);

  PinToSafeArea(contentView, self.view);
}

- (void)didMoveToParentViewController:(UIViewController*)parent {
  [super didMoveToParentViewController:parent];
  if (parent == nil) {
    return;
  }

  // Set constraints for blue background.
  [NSLayoutConstraint activateConstraints:@[
    [self.view.bottomAnchor
        constraintEqualToAnchor:self.view.superview.bottomAnchor],
    [self.view.leadingAnchor
        constraintEqualToAnchor:self.view.superview.leadingAnchor],
    [self.view.trailingAnchor
        constraintEqualToAnchor:self.view.superview.trailingAnchor],
  ]];
}

@end
