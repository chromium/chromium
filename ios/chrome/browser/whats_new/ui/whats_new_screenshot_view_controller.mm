// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/whats_new/ui/whats_new_screenshot_view_controller.h"

#import "ios/chrome/browser/shared/public/commands/whats_new_commands.h"
#import "ios/chrome/browser/shared/ui/animated_promo/animated_promo_configuration.h"
#import "ios/chrome/browser/shared/ui/brick_configurations/animation_brick_configuration.h"
#import "ios/chrome/browser/shared/ui/brick_configurations/title_brick_configuration.h"
#import "ios/chrome/common/ui/button_stack/button_stack_configuration.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util.h"

namespace {
// Bottom margin for the iPhone-only label on iPad.
constexpr CGFloat kLabelBottomMargin = -40;
// Font size for the iPhone-only label.
constexpr CGFloat kLabelFontSize = 15;
// Suffix appended to the animation name for dark mode.
NSString* const kDarkModeAnimationSuffix = @"_darkmode";
}  // namespace

@implementation WhatsNewScreenshotViewController {
  // What's New item.
  WhatsNewItem* _item;
  // What's New command handler.
  __weak id<WhatsNewCommands> _whatsNewHandler;
}

- (instancetype)initWithWhatsNewItem:(WhatsNewItem*)item
                     whatsNewHandler:(id<WhatsNewCommands>)whatsNewHandler {
  ButtonStackConfiguration* buttonStackConfiguration =
      [[ButtonStackConfiguration alloc] init];
  if (!item.isIphoneOnly ||
      ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE) {
    buttonStackConfiguration.primaryActionString =
        item.primaryActionTitle
            ?: l10n_util::GetNSString(
                   IDS_IOS_WHATS_NEW_SHOW_INSTRUCTIONS_TITLE);
    buttonStackConfiguration.secondaryActionString =
        item.primaryActionTitle
            ? l10n_util::GetNSString(IDS_IOS_WHATS_NEW_SHOW_INSTRUCTIONS_TITLE)
            : nil;
  }

  AnimationBrickConfiguration* animationConfiguration =
      [[AnimationBrickConfiguration alloc] init];
  animationConfiguration.animationName = item.screenshotName;
  animationConfiguration.darkAnimationName =
      [item.screenshotName stringByAppendingString:kDarkModeAnimationSuffix];
  animationConfiguration.animationBackgroundColor =
      [UIColor colorNamed:kGrey100Color];
  animationConfiguration.animationTextProvider = item.screenshotTextProvider;

  TitleBrickConfiguration* titleConfiguration =
      [[TitleBrickConfiguration alloc] init];
  titleConfiguration.title = item.title;
  titleConfiguration.subtitle = item.subtitle;
  titleConfiguration.titleStyle = UIFontTextStyleTitle2;

  AnimatedPromoConfiguration* config = [[AnimatedPromoConfiguration alloc]
      initWithAnimationBrickConfiguration:animationConfiguration
                 buttonStackConfiguration:buttonStackConfiguration
                  titleBrickConfiguration:titleConfiguration
                           underTitleView:nil];

  self = [super initWithConfiguration:config];
  if (self) {
    _item = item;
    _whatsNewHandler = whatsNewHandler;
  }
  return self;
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];

  self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc]
      initWithBarButtonSystemItem:UIBarButtonSystemItemClose
                           target:self
                           action:@selector(dismiss)];

  if (_item.isIphoneOnly &&
      ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET) {
    [self configureLabelView];
  }
}

#pragma mark - Private

// Dismisses the What's New view controller.
- (void)dismiss {
  [_whatsNewHandler dismissWhatsNew];
}

// Configures the `iPhoneOnlyLabel` view.
- (void)configureLabelView {
  UILabel* iPhoneOnlyLabel = [[UILabel alloc] init];
  iPhoneOnlyLabel.translatesAutoresizingMaskIntoConstraints = NO;
  iPhoneOnlyLabel.font = [UIFont systemFontOfSize:kLabelFontSize
                                           weight:UIFontWeightRegular];
  iPhoneOnlyLabel.text =
      l10n_util::GetNSString(IDS_IOS_WHATS_NEW_IPHONE_ONLY_TITLE);
  iPhoneOnlyLabel.textColor = [UIColor blackColor];
  iPhoneOnlyLabel.userInteractionEnabled = NO;
  [self.view addSubview:iPhoneOnlyLabel];

  [NSLayoutConstraint activateConstraints:@[
    [iPhoneOnlyLabel.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor
                                                 constant:kLabelBottomMargin],
    [iPhoneOnlyLabel.centerXAnchor
        constraintEqualToAnchor:self.view.centerXAnchor],
  ]];
}

@end
