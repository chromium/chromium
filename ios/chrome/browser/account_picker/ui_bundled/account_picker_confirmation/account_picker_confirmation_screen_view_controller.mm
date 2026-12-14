// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_confirmation/account_picker_confirmation_screen_view_controller.h"

#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_configuration.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_confirmation/account_picker_confirmation_screen_constants.h"
#import "ios/chrome/browser/account_picker/ui_bundled/account_picker_layout_delegate.h"
#import "ios/chrome/browser/authentication/ui_bundled/views/identity_button_control.h"
#import "ios/chrome/browser/authentication/ui_bundled/views/identity_view.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/common/string_util.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/elements/branded_navigation_item_title_view.h"
#import "ios/chrome/common/ui/util/button_util.h"
#import "ios/chrome/common/ui/util/chrome_button.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/common/ui/util/pointer_interaction_util.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/public/provider/chrome/browser/font/font_api.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Duration of showing/hiding the identity button.
constexpr NSTimeInterval kIdentityButtonAnimationDuration = 0.1;
// Margins for `_contentView` (top, bottom, leading and trailing).
constexpr CGFloat kContentMargin = 16.;
// Space between elements in `_contentView`.
constexpr CGFloat kContentSpacing = 16.;
// Corner radius for the identity button.
constexpr CGFloat kIdentityButtonControlCornerRadius = 24.;
// Corner radius for the identity button when `kConsistencySigninFormSheet` is
// enabled.
constexpr CGFloat kFormSheetIdentityButtonCornerRadius = 26.;

// The coefficient to multiply the title view font with to get the logo size.
constexpr CGFloat kLogoTitleFontMultiplier = 1.75;
// The spacing between the logo and the title label in the title view.
constexpr CGFloat kTitleLogoSpacing = 3.0;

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

// Returns the width and height of a single pixel in point.
CGFloat GetPixelLength(UITraitCollection* traitCollection) {
  CGFloat scale = traitCollection.displayScale;
  if (scale == 0) {
    scale = 2.0;
  }
  return 1.0 / scale;
}

// Creates the google photos branded title view for the navigation.
BrandedNavigationItemTitleView* CreateGooglePhotosImageView(
    NSString* title,
    Symbol brandedSymbol) {
  BrandedNavigationItemTitleView* title_view =
      [[BrandedNavigationItemTitleView alloc]
          initWithFont:ios::provider::GetBrandedProductRegularFont(
                           UIFont.labelFontSize)];
  title_view.title = title;
  title_view.imageLogo = MakeSymbolMulticolor(SymbolWithPointSize(
      brandedSymbol, UIFont.labelFontSize * kLogoTitleFontMultiplier));
  title_view.titleLogoSpacing = kTitleLogoSpacing;
  return title_view;
}

// Creates the google photos title label for the navigation.
UILabel* CreateGooglePhotosTitleLabel(NSString* title) {
  UILabel* titleLabel = [[UILabel alloc] init];
  titleLabel.adjustsFontForContentSizeCategory = YES;
  titleLabel.font = GetNavigationBarTitleFont();
  titleLabel.text = title;
  titleLabel.textAlignment = NSTextAlignmentLeft;
  titleLabel.adjustsFontSizeToFitWidth = YES;
  titleLabel.minimumScaleFactor = 0.1;
  return titleLabel;
}

}  // namespace

@implementation AccountPickerConfirmationScreenViewController {
  // View that contains all UI elements for the view controller. This view is
  // the only subview of -[AccountPickerConfirmationScreenViewController view].
  __strong UIStackView* _contentView;
  // Button to present the default identity.
  __strong IdentityButtonControl* _identityButtonControl;
  BOOL _identityButtonControlShouldBeHidden;
  // "Grouped" section containing the identity button and the switch.
  // If there is no switch, then this is equal to `identityButtonControl`.
  __strong UIView* _groupedIdentityButtonSection;
  // Button to
  // 1. confirm the default identity and sign-in when an account is available,
  // or
  // 2. add an account when no account is available on the device.
  __strong ChromeButton* _primaryButton;
  // Title for `_primaryButton` when it needs to show the text "Continue
  // as…". This property is needed to hide the title the activity indicator is
  // shown.
  __strong NSString* _submitString;
  // Activity indicator on top of `_primaryButton`.
  __strong UIActivityIndicatorView* _activityIndicatorView;
  // Switch to let the user decide whether they want to choose an account every
  // time. Only shown if `_showAskEveryTimeSwitch` is YES.
  __strong UISwitch* _askEveryTimeSwitch;
  // The account picker configuration.
  __strong AccountPickerConfiguration* _configuration;
  // Last `_contentView` height reported to the form sheet navigation
  // controller.
  CGFloat _lastContentHeight;
}

- (instancetype)initWithConfiguration:
    (AccountPickerConfiguration*)configuration {
  self = [super init];
  if (self) {
    _configuration = configuration;
  }
  return self;
}

- (void)startSpinner {
  // Add spinner.
  DCHECK(!_activityIndicatorView);
  _activityIndicatorView = [[UIActivityIndicatorView alloc] init];
  _activityIndicatorView.translatesAutoresizingMaskIntoConstraints = NO;
  _activityIndicatorView.color = [UIColor colorNamed:kSolidButtonTextColor];
  [_primaryButton addSubview:_activityIndicatorView];
  AddSameCenterConstraints(_activityIndicatorView, _primaryButton);
  [_activityIndicatorView startAnimating];
  // Disable buttons.
  _identityButtonControl.enabled = NO;
  _askEveryTimeSwitch.enabled = NO;
  _primaryButton.enabled = NO;
  // Text should not be empty, otherwise the top and bottom can’t apply to the
  // text buttom and top line anymore.
  _primaryButton.title = @" ";
  // Set accessibility label so that VoiceOver won't use the empty string.
  _primaryButton.accessibilityLabel =
      _configuration.submitButtonTappedAccessibilityLabel
          ? _configuration.submitButtonTappedAccessibilityLabel
          : l10n_util::GetNSString(
                IDS_IOS_ACCOUNT_PICKER_SUBMIT_TAPPED_ACCESSIBILITY_LABEL);
}

- (void)stopSpinner {
  // Remove spinner.
  if (!_activityIndicatorView) {
    return;
  }
  [_activityIndicatorView removeFromSuperview];
  _activityIndicatorView = nil;
  BOOL wasHidden = _identityButtonControl.hidden;
  if (!_identityButtonControlShouldBeHidden) {
    // Show the IdentityButtonControl, since it may be hidden.
    _identityButtonControl.hidden = NO;
  }
  // Enable buttons.
  _identityButtonControl.enabled = YES;
  _askEveryTimeSwitch.enabled = YES;
  _primaryButton.enabled = YES;
  DCHECK(_submitString);
  _primaryButton.title = _submitString;
  _primaryButton.accessibilityLabel = nil;
  if (wasHidden && !_identityButtonControl.hidden) {
    [self invalidateSheetDetentsIfNeeded];
  }
}

- (void)setIdentityButtonHidden:(BOOL)hidden animated:(BOOL)animated {
  _identityButtonControlShouldBeHidden = hidden;
  if (!animated) {
    const BOOL visibilityChanged = _identityButtonControl.hidden != hidden;
    _identityButtonControl.hidden = hidden;
    if (visibilityChanged) {
      [self invalidateSheetDetentsIfNeeded];
    }
    return;
  }
  __weak __typeof(self) weakSelf = self;
  [UIView animateWithDuration:kIdentityButtonAnimationDuration
      animations:^{
        [weakSelf updateIdentityButtonHidden:hidden];
      }
      completion:^(BOOL finished) {
        [weakSelf didFinishAnimatingIdentityButtonHidden:hidden];
      }];
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  const BOOL isFormSheetEnabled = IsConsistencySigninFormSheetEnabled();
  if (isFormSheetEnabled) {
    self.view.backgroundColor =
        [UIColor colorNamed:kGroupedSecondaryBackgroundColor];
  }
  // Set the navigation title in the left bar button item to have left
  // alignment.
  if (_configuration.useBrandedTitle) {
    if (_configuration.brandedSymbol.has_value()) {
      self.navigationItem.titleView = CreateGooglePhotosImageView(
          _configuration.titleText, _configuration.brandedSymbol.value());
    } else {
      self.navigationItem.titleView =
          CreateGooglePhotosTitleLabel(_configuration.titleText);
    }
  } else if (@available(iOS 26, *)) {
    self.navigationItem.title = _configuration.titleText;
  } else {
    // Set the navigation title in the left bar button item to have left
    // alignment.
    UILabel* titleLabel = [[UILabel alloc] init];
    titleLabel.adjustsFontForContentSizeCategory = YES;
    titleLabel.font = GetNavigationBarTitleFont();
    titleLabel.text = _configuration.titleText;
    titleLabel.textAlignment = NSTextAlignmentLeft;
    titleLabel.adjustsFontSizeToFitWidth = YES;
    titleLabel.minimumScaleFactor = 0.1;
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
  UIBarButtonItem* cancelButtonItem = [[UIBarButtonItem alloc]
      initWithBarButtonSystemItem:UIBarButtonSystemItemCancel
                           target:self
                           action:@selector(cancelButtonAction:)];
  cancelButtonItem.accessibilityIdentifier =
      kAccountPickerCancelButtonAccessibilityIdentifier;
  self.navigationItem.rightBarButtonItem = cancelButtonItem;

  // Replace the controller view by the scroll view.
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  scrollView.translatesAutoresizingMaskIntoConstraints = NO;
  scrollView.alwaysBounceVertical = _configuration.alwaysBounceVertical;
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
  _contentView = [[UIStackView alloc] init];
  _contentView.axis = UILayoutConstraintAxisVertical;
  _contentView.distribution = UIStackViewDistributionEqualSpacing;
  _contentView.alignment = UIStackViewAlignmentCenter;
  _contentView.spacing = kContentSpacing;
  _contentView.translatesAutoresizingMaskIntoConstraints = NO;
  [scrollView addSubview:_contentView];
  UILayoutGuide* contentLayoutGuide = scrollView.contentLayoutGuide;
  UILayoutGuide* frameLayoutGuide = scrollView.safeAreaLayoutGuide;
  [NSLayoutConstraint activateConstraints:@[
    [contentLayoutGuide.topAnchor constraintEqualToAnchor:_contentView.topAnchor
                                                 constant:-kContentMargin],
    [contentLayoutGuide.bottomAnchor
        constraintEqualToAnchor:_contentView.bottomAnchor
                       constant:kContentMargin],
    [frameLayoutGuide.leadingAnchor
        constraintEqualToAnchor:_contentView.leadingAnchor
                       constant:-kContentMargin],
    [frameLayoutGuide.trailingAnchor
        constraintEqualToAnchor:_contentView.trailingAnchor
                       constant:kContentMargin],
  ]];

  // Add the label.
  NSString* bodyText = _configuration.bodyText;
  if (bodyText) {
    UILabel* label = [[UILabel alloc] init];
    label.adjustsFontForContentSizeCategory = YES;
    label.attributedText =
        PutBoldPartInString(bodyText, UIFontTextStyleSubheadline);
    label.textColor = [UIColor colorNamed:kGrey700Color];
    label.numberOfLines = 0;
    [_contentView addArrangedSubview:label];
    [label.widthAnchor constraintEqualToAnchor:_contentView.widthAnchor]
        .active = YES;
  }

  // Add `childViewController` as a child view controller above the list of
  // accounts to choose from.
  UIViewController* childViewController =
      self.accountConfirmationChildViewController;
  if (childViewController) {
    [_contentView addArrangedSubview:childViewController.view];
    childViewController.view.translatesAutoresizingMaskIntoConstraints = NO;
    [self addChildViewController:childViewController];
    [childViewController didMoveToParentViewController:self];
    [childViewController.view.widthAnchor
        constraintEqualToAnchor:_contentView.widthAnchor]
        .active = YES;
  }

  // Add IdentityButtonControl for the default identity.
  _identityButtonControl =
      [[IdentityButtonControl alloc] initWithFrame:CGRectZero];
  _identityButtonControl.arrowDirection = IdentityButtonControlArrowRight;
  _identityButtonControl.identityViewStyle =
      IdentityViewStyleConsistencyDefaultIdentity;
  [_identityButtonControl addTarget:self
                             action:@selector(identityButtonControlAction:
                                                                 forEvent:)
                   forControlEvents:UIControlEventTouchUpInside];

  UIView* groupedIdentityButtonSection = _identityButtonControl;
  if (_configuration.askEveryTimeSwitchLabelText != nil) {
    _identityButtonControl.layer.cornerRadius = 0;
    UIStackView* identityStackView = [[UIStackView alloc] init];
    identityStackView.axis = UILayoutConstraintAxisVertical;
    identityStackView.translatesAutoresizingMaskIntoConstraints = NO;
    identityStackView.backgroundColor = _identityButtonControl.backgroundColor;
    identityStackView.clipsToBounds = YES;

    UIView* separator = [[UIView alloc] init];
    separator.backgroundColor = [UIColor colorNamed:kSeparatorColor];
    separator.translatesAutoresizingMaskIntoConstraints = NO;

    UIStackView* switchWithLabel = [[UIStackView alloc] init];
    switchWithLabel.axis = UILayoutConstraintAxisHorizontal;
    switchWithLabel.translatesAutoresizingMaskIntoConstraints = NO;
    switchWithLabel.alignment = UIStackViewAlignmentCenter;

    UILabel* askEveryTimeLabel = [[UILabel alloc] init];
    askEveryTimeLabel.text = _configuration.askEveryTimeSwitchLabelText;
    askEveryTimeLabel.textColor = [UIColor colorNamed:kTextSecondaryColor];
    askEveryTimeLabel.font =
        [UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline];
    askEveryTimeLabel.numberOfLines = 0;
    askEveryTimeLabel.lineBreakMode = NSLineBreakByWordWrapping;
    _askEveryTimeSwitch = [[UISwitch alloc] init];
    [_askEveryTimeSwitch addTarget:self
                            action:@selector(askEveryTimeSwitchAction:)
                  forControlEvents:UIControlEventValueChanged];
    _askEveryTimeSwitch.on = NO;

    [_askEveryTimeSwitch
        setContentCompressionResistancePriority:UILayoutPriorityRequired
                                        forAxis:
                                            UILayoutConstraintAxisHorizontal];
    [switchWithLabel addArrangedSubview:askEveryTimeLabel];
    [switchWithLabel addArrangedSubview:_askEveryTimeSwitch];

    UIView* switchWithLabelContainer = [[UIView alloc] init];
    switchWithLabelContainer.translatesAutoresizingMaskIntoConstraints = NO;
    [switchWithLabelContainer addSubview:switchWithLabel];
    AddSameConstraintsWithInsets(switchWithLabel, switchWithLabelContainer,
                                 NSDirectionalEdgeInsetsMake(5., 16., 5., 16.));

    [identityStackView addArrangedSubview:_identityButtonControl];
    [identityStackView addArrangedSubview:separator];
    [identityStackView addArrangedSubview:switchWithLabelContainer];

    [NSLayoutConstraint activateConstraints:@[
      // Identity button constraints
      [_identityButtonControl.widthAnchor
          constraintEqualToAnchor:identityStackView.widthAnchor],
      // Separator constraints
      [separator.leadingAnchor
          constraintEqualToAnchor:identityStackView.leadingAnchor
                         constant:16.],
      [separator.trailingAnchor
          constraintEqualToAnchor:identityStackView.trailingAnchor],
      [separator.heightAnchor
          constraintEqualToConstant:GetPixelLength(self.traitCollection)],
      // Switch with label constraints
      [switchWithLabelContainer.widthAnchor
          constraintEqualToAnchor:identityStackView.widthAnchor],
      [switchWithLabelContainer.heightAnchor
          constraintGreaterThanOrEqualToConstant:58.]
    ]];

    groupedIdentityButtonSection = identityStackView;
  }

  _groupedIdentityButtonSection = groupedIdentityButtonSection;
  [_contentView addArrangedSubview:_groupedIdentityButtonSection];
  [NSLayoutConstraint activateConstraints:@[
    [_groupedIdentityButtonSection.widthAnchor
        constraintEqualToAnchor:_contentView.widthAnchor],
  ]];

  // Add the primary button (the "Continue as"/"Sign in" button).
  _primaryButton =
      [[ChromeButton alloc] initWithStyle:ChromeButtonStylePrimary];
  _primaryButton.accessibilityIdentifier =
      kAccountPickerPrimaryButtonAccessibilityIdentifier;
  _primaryButton.translatesAutoresizingMaskIntoConstraints = NO;
  [_primaryButton addTarget:self
                     action:@selector(primaryButtonAction:)
           forControlEvents:UIControlEventTouchUpInside];

  [_contentView addArrangedSubview:_primaryButton];

  [NSLayoutConstraint activateConstraints:@[
    [_primaryButton.widthAnchor
        constraintEqualToAnchor:_contentView.widthAnchor]
  ]];

  // Adjust the identity button control rounded corners to the same value than
  // the "continue as" button.
  if (@available(iOS 26, *)) {
    _groupedIdentityButtonSection.layer.cornerRadius =
        isFormSheetEnabled ? kFormSheetIdentityButtonCornerRadius
                           : kIdentityButtonControlCornerRadius;
  } else {
    _groupedIdentityButtonSection.layer.cornerRadius =
        _primaryButton.configuration.background.cornerRadius;
  }

  // Ensure that keyboard is hidden.
  UIResponder* firstResponder = GetFirstResponderView();
  [firstResponder resignFirstResponder];
}

- (void)viewDidLayoutSubviews {
  [super viewDidLayoutSubviews];
  if (IsConsistencySigninFormSheetEnabled()) {
    CGFloat contentHeight = _contentView.bounds.size.height;
    if (contentHeight > 0 && contentHeight != _lastContentHeight) {
      _lastContentHeight = contentHeight;
      [self invalidateSheetDetentsIfNeeded];
    }
    return;
  }
  CGFloat width = self.view.intrinsicContentSize.width;
  self.preferredContentSize =
      CGSizeMake(width, [self layoutFittingHeightForWidth:width]);
}

#pragma mark - Private

// Updates `_identityButtonControl.hidden` during the visibility animation.
- (void)updateIdentityButtonHidden:(BOOL)hidden {
  _identityButtonControl.hidden = hidden;
}

// Re-applies `_identityButtonControl.hidden` after animation completion to
// avoid a layout race (crbug.com/329387878) and invalidates form sheet detents.
- (void)didFinishAnimatingIdentityButtonHidden:(BOOL)hidden {
  _identityButtonControl.hidden = hidden;
  [self invalidateSheetDetentsIfNeeded];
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

#pragma mark - UI actions

- (void)cancelButtonAction:(id)sender {
  [_actionDelegate accountPickerConfirmationScreenViewControllerCancel:self];
}

- (void)identityButtonControlAction:(id)sender forEvent:(UIEvent*)event {
  [_actionDelegate
      accountPickerConfirmationScreenViewControllerOpenAccountList:self];
}

- (void)askEveryTimeSwitchAction:(id)sender {
  BOOL shouldAskEveryTime = !_askEveryTimeSwitch.on;
  [_actionDelegate
      accountPickerConfirmationScreenViewController:self
                                    setAskEveryTime:shouldAskEveryTime];
}

- (void)primaryButtonAction:
    (AccountPickerConfirmationScreenViewController*)viewController {
  [_actionDelegate
      accountPickerConfirmationScreenViewControllerContinueWithSelectedIdentity:
          self];
}

#pragma mark - AccountPickerScreenViewController

- (CGFloat)layoutFittingHeightForWidth:(CGFloat)width {
  CGFloat contentViewWidth = width - self.view.safeAreaInsets.left -
                             self.view.safeAreaInsets.right -
                             kContentMargin * 2;
  CGSize size = CGSizeMake(contentViewWidth, 0);
  size = [_contentView
        systemLayoutSizeFittingSize:size
      withHorizontalFittingPriority:UILayoutPriorityRequired
            verticalFittingPriority:UILayoutPriorityFittingSizeLevel];
  if (IsConsistencySigninFormSheetEnabled()) {
    return kContentMargin + size.height + kContentMargin;
  }
  CGFloat safeAreaInsetsHeight = 0;
  switch (_layoutDelegate.displayStyle) {
    case AccountPickerSheetDisplayStyle::kBottom:
      safeAreaInsetsHeight =
          self.navigationController.view.window.safeAreaInsets.bottom;
      break;
    case AccountPickerSheetDisplayStyle::kCentered:
      break;
  }
  // Safe area insets needs to be based on the window since the `self.view`
  // might not be part of the window hierarchy when the animation is configured.
  return self.navigationController.navigationBar.frame.size.height +
         kContentMargin + size.height + kContentMargin + safeAreaInsetsHeight;
}

#pragma mark - AccountPickerConfirmationScreenConsumer

- (void)showDefaultAccountWithFullName:(NSString*)fullName
                                 email:(NSString*)email
                                avatar:(UIImage*)avatar
                               managed:(BOOL)managed {
  if (!self.viewLoaded) {
    // Load the view.
    [self view];
  }
  _submitString = _configuration.submitButtonTitle;

  [_identityButtonControl setIdentityName:fullName email:email managed:managed];
  [_identityButtonControl setIdentityAvatar:avatar];

  // If spinner is active, delay UI updates until stopSpinner() is called.
  if (!_activityIndicatorView) {
    _primaryButton.title = _submitString;
    if (!_identityButtonControlShouldBeHidden) {
      _identityButtonControl.hidden = NO;
    }
    [self invalidateSheetDetentsIfNeeded];
  }
}

- (void)hideDefaultAccount {
  if (!self.viewLoaded) {
    [self view];
  }

  // Hide the IdentityButtonControl, and update the primary button to serve as
  // a "Sign in…" button.
  const BOOL wasHidden = _groupedIdentityButtonSection.hidden;
  _groupedIdentityButtonSection.hidden = YES;
  _primaryButton.title = _configuration.submitButtonTitle;
  if (!wasHidden) {
    [self invalidateSheetDetentsIfNeeded];
  }
}

@end
