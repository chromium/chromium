// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/authentication/ui_bundled/signin/consistency_promo_signin/consistency_default_account/consistency_default_account_view_controller.h"

#import "base/check.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/authentication/consistency_promo_signin/ui/consistency_layout_delegate.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/authentication/ui_bundled/views/identity_button_control.h"
#import "ios/chrome/browser/authentication/ui_bundled/views/identity_view.h"
#import "ios/chrome/browser/keyboard/ui_bundled/UIKeyCommand+Chrome.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/brick_configurations/title_brick_configuration.h"
#import "ios/chrome/browser/shared/ui/bricks/title_brick.h"
#import "ios/chrome/browser/shared/ui/buildflags.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/chrome_button.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Margins for `self.contentView` (top, bottom, leading and trailing).
constexpr CGFloat kContentMargin = 16.;
// Top margin for `self.contentView` when `kConsistencySigninFormSheet` is
// enabled (between the navigation bar logo and `TitleBrick`).
constexpr CGFloat kFormSheetTopContentMargin = 8.;
// Additional horizontal inset on each side of `TitleBrick` relative to
// `self.contentView` (16pt + 8pt = 24pt total inset from sheet edges).
constexpr CGFloat kTitleBrickHorizontalInset = 8.;
// Space between elements in `self.contentView`.
constexpr CGFloat kContentSpacing = 16.;
// Corner radius for the identity button.
constexpr CGFloat kIdentityButtonControlCornerRadius = 24.;
// Corner radius for the identity button when `kConsistencySigninFormSheet` is
// enabled.
constexpr CGFloat kFormSheetIdentityButtonCornerRadius = 26.;
// Point size for the Chrome logo centered in the navigation bar.
constexpr CGFloat kChromeLogoSize = 37.;

// Returns font to use for the navigation bar title.
UIFont* GetNavigationBarTitleFont() {
  UITraitCollection* large_trait_collection =
      [UITraitCollection traitCollectionWithPreferredContentSizeCategory:
                             UIContentSizeCategoryLarge];
  UIFontDescriptor* font_descriptor = [UIFontDescriptor
      preferredFontDescriptorWithTextStyle:UIFontTextStyleBody
             compatibleWithTraitCollection:large_trait_collection];
  UIFont* font = [UIFont systemFontOfSize:font_descriptor.pointSize
                                   weight:UIFontWeightBold];
  return [[UIFontMetrics defaultMetrics] scaledFontForFont:font];
}

}  // namespace

@interface ConsistencyDefaultAccountViewController ()

// View that contains all UI elements for the view controller. This view is
// the only subview of -[ConsistencyDefaultAccountViewController view].
@property(nonatomic, strong) UIStackView* contentView;
// Button to present the default identity.
@property(nonatomic, strong) IdentityButtonControl* identityButtonControl;
// Button to
// 1. confirm the default identity and sign-in when an account is available, or
// 2. add an account when no account is available on the device.
@property(nonatomic, strong) ChromeButton* primaryButton;
// Title for `self.primaryButton` when it needs to show the text "Continue as…".
// This property is needed to hide the title the activity indicator is shown.
@property(nonatomic, copy) NSString* continueAsTitle;
// Activity indicator on top of `self.primaryButton`.
@property(nonatomic, strong) UIActivityIndicatorView* activityIndicatorView;
// Label text, or nil if there's supposed to be none.
@property(nonatomic, copy, readwrite) NSString* labelText;
// Text in the button that aborts the flow. Must be set before displaying.
@property(nonatomic, copy, readwrite) NSString* skipButtonText;

@end

@implementation ConsistencyDefaultAccountViewController

- (void)startSpinner {
  // Add spinner.
  DCHECK(!self.activityIndicatorView);
  self.activityIndicatorView = [[UIActivityIndicatorView alloc] init];
  self.activityIndicatorView.translatesAutoresizingMaskIntoConstraints = NO;
  self.activityIndicatorView.color = [UIColor colorNamed:kSolidButtonTextColor];
  [self.primaryButton addSubview:self.activityIndicatorView];
  AddSameCenterConstraints(self.activityIndicatorView, self.primaryButton);
  [self.activityIndicatorView startAnimating];
  // Disable buttons.
  self.identityButtonControl.enabled = NO;
  self.primaryButton.enabled = NO;
  // Text should not be empty, otherwise the top and bottom can’t apply to the
  // text buttom and top line anymore.
  self.primaryButton.title = @" ";
  // Set accessibility label so that VoiceOver won't use the empty string.
  self.primaryButton.accessibilityLabel = l10n_util::GetNSString(
      IDS_IOS_SIGNIN_PROMO_CONTINUE_AS_TAPPED_ACCESSIBILITY_TITLE);
}

- (void)stopSpinner {
  // Remove spinner.
  DCHECK(self.activityIndicatorView);
  [self.activityIndicatorView removeFromSuperview];
  self.activityIndicatorView = nil;
  // Show the IdentityButtonControl, since it may be hidden.
  IdentityButtonControl* identityButtonControl = self.identityButtonControl;
  BOOL wasHidden = identityButtonControl.hidden;
  identityButtonControl.hidden = NO;
  // Enable buttons.
  identityButtonControl.enabled = YES;
  self.primaryButton.enabled = YES;
  DCHECK(self.continueAsTitle);
  self.primaryButton.title = self.continueAsTitle;
  self.primaryButton.accessibilityLabel = nil;
  if (wasHidden) {
    [self invalidateSheetDetentsIfNeeded];
  }
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  const BOOL isFormSheetEnabled = IsConsistencySigninFormSheetEnabled();
  if (isFormSheetEnabled) {
    self.view.backgroundColor =
        [UIColor colorNamed:kGroupedSecondaryBackgroundColor];
    [self configureNavigationBarLogo];
  } else if (@available(iOS 26, *)) {
    self.navigationItem.title =
        l10n_util::GetNSString(IDS_IOS_CONSISTENCY_PROMO_DEFAULT_ACCOUNT_TITLE);
  } else {
    // Set the navigation title in the left bar button item to have left
    // alignment.
    UILabel* titleLabel = [[UILabel alloc] init];
    titleLabel.adjustsFontForContentSizeCategory = YES;
    titleLabel.font = GetNavigationBarTitleFont();
    titleLabel.text =
        l10n_util::GetNSString(IDS_IOS_CONSISTENCY_PROMO_DEFAULT_ACCOUNT_TITLE);
    titleLabel.textAlignment = NSTextAlignmentLeft;
    titleLabel.adjustsFontSizeToFitWidth = YES;
    titleLabel.minimumScaleFactor = 0.1;
    titleLabel.translatesAutoresizingMaskIntoConstraints = NO;

    // Add the title label to the navigation bar.
    UIBarButtonItem* leftItem =
        [[UIBarButtonItem alloc] initWithCustomView:titleLabel];
    self.navigationItem.leftBarButtonItem = leftItem;
  }
  self.navigationController.navigationBar.minimumContentSizeCategory =
      UIContentSizeCategoryLarge;
  self.navigationController.navigationBar.maximumContentSizeCategory =
      UIContentSizeCategoryExtraExtraLarge;
  // Create the skip button.
  CHECK(self.skipButtonText);
  UIBarButtonItem* rightItem;
  if (@available(iOS 26, *)) {
    rightItem =
        [[UIBarButtonItem alloc] initWithImage:DefaultCloseButtonForToolbar()
                                         style:UIBarButtonItemStylePlain
                                        target:self
                                        action:@selector(skipButtonAction:)];
  } else {
    rightItem =
        [[UIBarButtonItem alloc] initWithTitle:self.skipButtonText
                                         style:UIBarButtonItemStylePlain
                                        target:self
                                        action:@selector(skipButtonAction:)];
  }
  rightItem.accessibilityIdentifier =
      kConsistencySigninSkipButtonAccessibilityIdentifier;
  self.navigationItem.rightBarButtonItem = rightItem;

  // Replace the controller view by the scroll view.
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  scrollView.translatesAutoresizingMaskIntoConstraints = NO;
  [self.view addSubview:scrollView];
  [NSLayoutConstraint activateConstraints:@[
    [scrollView.topAnchor
        constraintEqualToAnchor:self.view.safeAreaLayoutGuide.topAnchor],
    [scrollView.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor],
    [scrollView.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
    [scrollView.trailingAnchor
        constraintEqualToAnchor:self.view.trailingAnchor],
  ]];

  // Create content view.
  UIStackView* contentView = [[UIStackView alloc] init];
  self.contentView = contentView;
  contentView.axis = UILayoutConstraintAxisVertical;
  contentView.distribution = UIStackViewDistributionEqualSpacing;
  contentView.alignment = UIStackViewAlignmentCenter;
  contentView.spacing = kContentSpacing;
  contentView.translatesAutoresizingMaskIntoConstraints = NO;
  [scrollView addSubview:contentView];
  UILayoutGuide* contentLayoutGuide = scrollView.contentLayoutGuide;
  UILayoutGuide* frameLayoutGuide = scrollView.safeAreaLayoutGuide;
  const CGFloat topContentMargin =
      isFormSheetEnabled ? kFormSheetTopContentMargin : kContentMargin;
  AddSameConstraintsToSidesWithInsets(
      contentView, contentLayoutGuide, LayoutSides::kVertical,
      NSDirectionalEdgeInsets{topContentMargin, 0, kContentMargin, 0});
  AddSameConstraintsToSidesWithInsets(
      contentView, frameLayoutGuide, LayoutSides::kHorizontal,
      NSDirectionalEdgeInsets{0, kContentMargin, 0, kContentMargin});

  // Add the title/subtitle brick or legacy subtitle label.
  if (isFormSheetEnabled) {
    TitleBrickConfiguration* titleBrickConfiguration =
        [[TitleBrickConfiguration alloc] init];
    titleBrickConfiguration.title =
        l10n_util::GetNSString(IDS_IOS_CONSISTENCY_PROMO_DEFAULT_ACCOUNT_TITLE);
    titleBrickConfiguration.subtitle = self.labelText;
    titleBrickConfiguration.titleStyle = UIFontTextStyleTitle2;
    titleBrickConfiguration.subtitleStyle = UIFontTextStyleSubheadline;
    TitleBrick* titleBrick =
        [[TitleBrick alloc] initWithConfiguration:titleBrickConfiguration];
    titleBrick.translatesAutoresizingMaskIntoConstraints = NO;
    [contentView addArrangedSubview:titleBrick];
    [titleBrick.widthAnchor
        constraintEqualToAnchor:contentView.widthAnchor
                       constant:-kTitleBrickHorizontalInset * 2]
        .active = YES;
  } else if (self.labelText) {
    UILabel* label = [[UILabel alloc] init];
    label.adjustsFontForContentSizeCategory = YES;
    label.text = self.labelText;
    label.textColor = [UIColor colorNamed:kGrey700Color];
    label.font = [UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline];
    label.numberOfLines = 0;
    [contentView addArrangedSubview:label];
    [label.widthAnchor constraintEqualToAnchor:contentView.widthAnchor].active =
        YES;
  }

  // Add IdentityButtonControl for the default identity.
  self.identityButtonControl =
      [[IdentityButtonControl alloc] initWithFrame:CGRectZero];
  self.identityButtonControl.arrowDirection = IdentityButtonControlArrowRight;
  self.identityButtonControl.identityViewStyle =
      IdentityViewStyleConsistencyDefaultIdentity;
  [self.identityButtonControl addTarget:self
                                 action:@selector(identityButtonControlAction:
                                                                     forEvent:)
                       forControlEvents:UIControlEventTouchUpInside];
  [contentView addArrangedSubview:self.identityButtonControl];
  [NSLayoutConstraint activateConstraints:@[
    [self.identityButtonControl.widthAnchor
        constraintEqualToAnchor:contentView.widthAnchor]
  ]];
  // Add the primary button (the "Continue as"/"Sign in" button).
  self.primaryButton =
      [[ChromeButton alloc] initWithStyle:ChromeButtonStylePrimary];

  self.primaryButton.accessibilityIdentifier =
      kConsistencySigninPrimaryButtonAccessibilityIdentifier;
  self.primaryButton.translatesAutoresizingMaskIntoConstraints = NO;
  [self.primaryButton addTarget:self
                         action:@selector(primaryButtonAction:)
               forControlEvents:UIControlEventTouchUpInside];

  [contentView addArrangedSubview:self.primaryButton];

  [NSLayoutConstraint activateConstraints:@[
    [self.primaryButton.widthAnchor
        constraintEqualToAnchor:contentView.widthAnchor]
  ]];

  // Adjust the identity button control rounded corners to match the design.
  if (@available(iOS 26, *)) {
    self.identityButtonControl.layer.cornerRadius =
        isFormSheetEnabled ? kFormSheetIdentityButtonCornerRadius
                           : kIdentityButtonControlCornerRadius;
  } else {
    self.identityButtonControl.layer.cornerRadius =
        self.primaryButton.configuration.background.cornerRadius;
  }

  // Ensure that keyboard is hidden.
  UIResponder* firstResponder = GetFirstResponderView();
  [firstResponder resignFirstResponder];
}

#pragma mark - UI actions

- (void)skipButtonAction:(id)sender {
  base::RecordAction(
      base::UserMetricsAction("Signin_BottomSheet_DefaultAccount_Skip"));
  [self.actionDelegate consistencyDefaultAccountViewControllerSkip:self];
}

- (void)identityButtonControlAction:(id)sender forEvent:(UIEvent*)event {
  base::RecordAction(base::UserMetricsAction(
      "Signin_BottomSheet_DefaultAccount_IdentityButtonTapped"));
  [self.actionDelegate
      consistencyDefaultAccountViewControllerOpenIdentityChooser:self];
}

- (void)primaryButtonAction:
    (ConsistencyDefaultAccountViewController*)viewController {
  if (!self.identityButtonControl.hidden) {
    base::RecordAction(
        base::UserMetricsAction("Signin_BottomSheet_DefaultAccount_Signin"));
    [self.actionDelegate
        consistencyDefaultAccountViewControllerContinueWithSelectedIdentity:
            self];
  } else {
    // If the IdentityButtonControl is hidden, there is no account available on
    // the device.
    base::RecordAction(base::UserMetricsAction(
        "Signin_BottomSheet_DefaultAccount_AddAccount"));
    [self.actionDelegate
        consistencyDefaultAccountViewControllerAddAccountAndSignin:self];
  }
}

#pragma mark - ChildConsistencySheetViewController

- (CGFloat)layoutFittingHeightForWidth:(CGFloat)width {
  CGFloat contentViewWidth = width - self.view.safeAreaInsets.left -
                             self.view.safeAreaInsets.right -
                             kContentMargin * 2;
  CGSize size = CGSizeMake(contentViewWidth, 0);
  size = [self.contentView
        systemLayoutSizeFittingSize:size
      withHorizontalFittingPriority:UILayoutPriorityRequired
            verticalFittingPriority:UILayoutPriorityFittingSizeLevel];
  if (IsConsistencySigninFormSheetEnabled()) {
    return kFormSheetTopContentMargin + size.height + kContentMargin;
  }
  CGFloat safeAreaInsetsHeight = 0;
  switch (self.layoutDelegate.displayStyle) {
    case ConsistencySheetDisplayStyleBottom:
      safeAreaInsetsHeight =
          self.navigationController.view.window.safeAreaInsets.bottom;
      break;
    case ConsistencySheetDisplayStyleCentered:
      break;
  }
  // Safe area insets needs to be based on the window since the `self.view`
  // might not be part of the window hierarchy when the animation is configured.
  return self.navigationController.navigationBar.frame.size.height +
         kContentMargin + size.height + kContentMargin + safeAreaInsetsHeight;
}

#pragma mark - ConsistencyDefaultAccountConsumer

- (void)showDefaultAccountWithFullName:(NSString*)fullName
                             givenName:(NSString*)givenName
                                 email:(NSString*)email
                                avatar:(UIImage*)avatar
                               managed:(BOOL)managed {
  if (!self.viewLoaded) {
    // Load the view.
    [self view];
  }
  NSString* nameOrEmail = givenName;
  if (!nameOrEmail) {
    nameOrEmail = fullName;
  }
  if (!nameOrEmail) {
    nameOrEmail = email;
  }
  self.continueAsTitle = l10n_util::GetNSStringF(
      IDS_IOS_SIGNIN_PROMO_CONTINUE_AS, base::SysNSStringToUTF16(nameOrEmail));

  [self.identityButtonControl setIdentityName:fullName
                                        email:email
                                      managed:managed];
  [self.identityButtonControl setIdentityAvatar:avatar];

  // If spinner is active, delay UI updates until stopSpinner() is called.
  if (!self.activityIndicatorView) {
    self.primaryButton.title = self.continueAsTitle;
    self.identityButtonControl.hidden = NO;
    [self invalidateSheetDetentsIfNeeded];
  }
}

- (void)hideDefaultAccount {
  if (!self.viewLoaded) {
    [self view];
  }

  // Hide the IdentityButtonControl, and update the primary button to serve as
  // a "Sign in…" button.
  IdentityButtonControl* identityButtonControl = self.identityButtonControl;
  BOOL wasHidden = identityButtonControl.hidden;
  identityButtonControl.hidden = YES;
  self.primaryButton.title =
      l10n_util::GetNSString(IDS_IOS_CONSISTENCY_PROMO_SIGN_IN);
  if (!wasHidden) {
    [self invalidateSheetDetentsIfNeeded];
  }
}

#pragma mark - UIAccessibilityAction

- (BOOL)accessibilityPerformEscape {
  [self.actionDelegate consistencyDefaultAccountViewControllerSkip:self];
  return YES;
}

#pragma mark - UIResponder

// To always be able to register key commands via -keyCommands, the VC must be
// able to become first responder.
- (BOOL)canBecomeFirstResponder {
  return YES;
}

- (NSArray*)keyCommands {
  return @[ UIKeyCommand.cr_close ];
}

- (void)keyCommand_close {
  base::RecordAction(base::UserMetricsAction(kMobileKeyCommandClose));
  [self.actionDelegate consistencyDefaultAccountViewControllerSkip:self];
}

#pragma mark - Private

// Configures the centered Chrome logo in the navigation bar.
- (void)configureNavigationBarLogo {
#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
  UIImage* logo = MakeSymbolMulticolor(
      SymbolWithPointSize(SymbolMulticolorChromeball, kChromeLogoSize));
#else
  UIImage* logo = SymbolWithPointSize(SymbolChromeProduct, kChromeLogoSize);
#endif  // BUILDFLAG(IOS_USE_BRANDED_ASSETS)
  UIImageView* logoImageView = [[UIImageView alloc] initWithImage:logo];
  logoImageView.contentMode = UIViewContentModeCenter;
  logoImageView.isAccessibilityElement = NO;
  self.navigationItem.titleView = logoImageView;
}

// Invalidates the form sheet's detents when content visibility changes while
// presented.
- (void)invalidateSheetDetentsIfNeeded {
  if (!IsConsistencySigninFormSheetEnabled()) {
    return;
  }
  UINavigationController* navigationController = self.navigationController;
  if (navigationController.topViewController != self) {
    return;
  }
  [navigationController
      preferredContentSizeDidChangeForChildContentContainer:self];
}

@end
