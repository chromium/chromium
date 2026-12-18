// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// TODO(crbug.com/526677926): Clean up or delete file.

#import "ios/chrome/browser/ntp/ui/new_tab_page_redesign_view_controller.h"

#import <algorithm>

#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/content_suggestions/magic_stack/public/magic_stack_constants.h"
#import "ios/chrome/browser/content_suggestions/magic_stack/ui/magic_stack_collection_view.h"
#import "ios/chrome/browser/content_suggestions/model/content_suggestions_metrics_recorder.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_item.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_tiles_collection_view.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_tiles_config.h"
#import "ios/chrome/browser/content_suggestions/public/ntp_home_constants.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_collection_utils.h"
#import "ios/chrome/browser/home_customization/ui/home_customization_framing_coordinates.h"
#import "ios/chrome/browser/home_customization/ui/home_customization_image_view.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_availability.h"
#import "ios/chrome/browser/ntp/public/new_tab_page_constants.h"
#import "ios/chrome/browser/ntp/public/new_tab_page_feature.h"
#import "ios/chrome/browser/ntp/search_engine_logo/ui/search_engine_logo_state.h"
#import "ios/chrome/browser/ntp/ui/fake_location_bar_view.h"
#import "ios/chrome/browser/ntp/ui/new_tab_page_bottom_sheet_view_controller.h"
#import "ios/chrome/browser/ntp/ui/new_tab_page_content_delegate.h"
#import "ios/chrome/browser/ntp/ui/new_tab_page_header_commands.h"
#import "ios/chrome/browser/ntp/ui/new_tab_page_mutator.h"
#import "ios/chrome/browser/ntp/ui/new_tab_page_shortcuts_handler.h"
#import "ios/chrome/browser/ntp/ui/new_tab_page_utils.h"
#import "ios/chrome/browser/ntp/ui/ntp_identity_disc_button.h"
#import "ios/chrome/browser/ntp/ui/ntp_quick_actions_view_controller.h"
#import "ios/chrome/browser/ntp/ui/theme/new_tab_page_color_palette.h"
#import "ios/chrome/browser/ntp/ui/theme/new_tab_page_image_background_trait.h"
#import "ios/chrome/browser/ntp/ui/theme/new_tab_page_trait.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/elements/extended_touch_target_button.h"
#import "ios/chrome/browser/shared/ui/elements/new_feature_badge_view.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_constants.h"
#import "ios/chrome/common/NSString+Chromium.h"
#import "ios/chrome/common/material_timing.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {
// Animation duration for wallpaper transition.
constexpr CGFloat kBackgroundImageAnimationDuration = 0.25;

// Offset for positioning the 'New' badge on the customization button.
constexpr CGFloat kCustomizationNewBadgeOffset = 14.0;

// Top margin for header buttons (customization menu and identity disc).
constexpr CGFloat kHeaderButtonTopMargin = 12.0;

// New feature badge layout constants for customization menu button.
constexpr CGFloat kCustomizationNewBadgeSize = 20.0;
constexpr CGFloat kCustomizationNewBadgeFontSize = 10.0;

// Spacing from the top of the bottom sheet to the MVTs container when
// resting/collapsed.
constexpr CGFloat kRestingSheetMVTTopMargin = 12.0;

constexpr CGFloat kLandscapeLogoTopMargin = 8.0;

// Width dimensions for Doodle and Google logo layouts.
constexpr CGFloat kDoodleLogoWidth = 320.0;
constexpr CGFloat kGoogleLogoWidth = 170.0;

// Fakebox layout constants.
constexpr CGFloat kFakeboxImageSize = 20.0;
constexpr CGFloat kIconDividerHeight = 13.0;
constexpr CGFloat kButtonSpacing = 9.0;
constexpr CGFloat kHintLabelFakeboxTrailingSpace = 12.0f;
constexpr CGFloat kEndButtonFakeboxTrailingSpace = 13.0f;
constexpr CGFloat kEndButtonNormalSizeFakeboxWithBadgeTrailingSpace = 7.0f;

constexpr CGFloat kHintLabelFakeboxLeadingSpaceWithIcon = 42.0;
constexpr CGFloat kHintLabelFakeboxLeadingSpaceWithPlus = 46.0;
constexpr CGFloat kFakeboxImageLeadingSpace = 13.0;
constexpr CGFloat kFakeboxPlusLeadingSpace = 18.0;

// Vertical visual alignment nudges for fakebox elements.
constexpr CGFloat kLogoViewYOffset = 1.0;
constexpr CGFloat kHintLabelYOffset = -1.0;

constexpr CGFloat kMinDragHandleHeight = 24.0;

// iPad Form Sheet sizing constants.
constexpr CGFloat kPadFormSheetMaxHeight = 900.0;
constexpr CGFloat kPadFormSheetVerticalMargin = 120.0;
constexpr CGFloat kPadFormSheetMinHeight = 300.0;
}  // namespace

@interface NTPRedesignTouchAreaOverflowStackView : UIStackView
@end

@implementation NTPRedesignTouchAreaOverflowStackView

- (BOOL)pointInside:(CGPoint)point withEvent:(UIEvent*)event {
  for (UIView* subview in self.arrangedSubviews) {
    CGPoint convertedPoint = [self convertPoint:point toView:subview];
    if ([subview pointInside:convertedPoint withEvent:event]) {
      return YES;
    }
  }
  return NO;
}

@end

@interface NewTabPageRedesignViewController () <
    NewTabPageBottomSheetViewControllerDelegate>
@end

@implementation NewTabPageRedesignViewController {
  HomeCustomizationImageView* _backgroundImageView;
  UIImage* _backgroundImage;
  HomeCustomizationFramingCoordinates* _framingCoordinates;
  NSString* _animatedBackgroundPath;
  NSDictionary<NSString*, UIColor*>* _animatedBackgroundLightModeColorProvider;
  NSDictionary<NSString*, UIColor*>* _animatedBackgroundDarkModeColorProvider;
  NewTabPageBottomSheetViewController* _bottomSheetViewController;
  UIViewController* _feedViewController;
  UIViewController* _feedTopSectionViewController;
  BOOL _feedTopSectionVisible;
  NSArray<NSLayoutConstraint*>* _logoConstraints;
  SearchEngineLogoState _logoState;

  UIView* _centerContentContainerView;
  FakeLocationBarView* _fakeLocationBar;
  UIView* _mostVisitedContainerView;
  UIView* _mostVisitedView;
  MostVisitedTilesCollectionView* _mostVisitedCollectionView;
  UIView* _magicStackContainerView;
  NSArray<NSLayoutConstraint*>* _magicStackConstraints;
  UIVisualEffectView* _backdropBlurView;
  UITapGestureRecognizer* _backdropTapRecognizer;
  NSLayoutConstraint* _fakeLocationBarTopConstraint;
  NTPIdentityDiscButton* _identityDiscButton;

  UIImage* _avatarImage;
  BOOL _hasAITier;
  NSString* _avatarName;
  NSString* _avatarEmail;
  BOOL _avatarImageLoaded;
  BOOL _hasAccountError;
  NSString* _accountErrorName;
  NSString* _accountErrorEmail;
  BOOL _accountErrorBadgeUpdated;

  // Layout constraints for top content.
  NSLayoutConstraint* _mvtTopConstraint;
  NSLayoutConstraint* _qaTopConstraint;
  NTPQuickActionsViewController* _quickActionsViewController;

  // Fake omnibox subviews and state
  NTPRedesignTouchAreaOverflowStackView* _buttonStack;
  ExtendedTouchTargetButton* _plusButton;
  // The contextual menu displayed by the plus button.
  UIMenu* _plusButtonMenu;
  UIImageView* _logoView;
  ExtendedTouchTargetButton* _voiceSearchButton;
  UIView* _voiceAndLensDivider;
  NSLayoutConstraint* _dividerWidthConstraint;
  ExtendedTouchTargetButton* _lensButton;
  UILabel* _hintLabel;
  UIImage* _dseLogo;
  BOOL _voiceSearchIsEnabled;
  NSString* _defaultSearchEngineName;
  BOOL _isGoogleDefaultSearchEngine;
  BOOL _isAIMAllowed;
  BOOL _aimImageGenerationAllowed;
  BOOL _aimAttachImagesAllowed;
  BOOL _incognitoAllowed;
  BOOL _fuseboxEligible;
  BOOL _didNotifyLensBadgeDisplay;
  BOOL _lensButtonWithNewBadgeTapped;
  NSLayoutConstraint* _fakeLocationBarWidthConstraint;
  NSLayoutConstraint* _fakeLocationBarHeightConstraint;
  NSLayoutConstraint* _hintLabelLeadingConstraint;
  BOOL _isBottomOmnibox;

  // Customization menu button and badge
  __weak LayoutGuideCenter* _layoutGuideCenter;
  ExtendedTouchTargetButton* _customizationMenuButton;
  NewFeatureBadgeView* _customizationNewFeatureBadge;
  BOOL _didNotifyCustomizationBadgeDisplay;
  BOOL _useNewBadgeForCustomizationMenu;

  // The title, icon, and accessibility label for the AI Mode button.
  NSString* _aimTitle;
  UIImage* _aimIcon;
  NSString* _aimAccessibilityLabel;
}

- (instancetype)init {
  self = [super initWithNibName:nil bundle:nil];
  if (self) {
    _incognitoAllowed = YES;
  }
  return self;
}

- (void)viewDidLoad {
  [super viewDidLoad];
  self.view.backgroundColor = [UIColor colorNamed:kNTPRedesignBackgroundColor];

  _backgroundImageView = [[HomeCustomizationImageView alloc] init];
  _backgroundImageView.translatesAutoresizingMaskIntoConstraints = NO;
  if (_animatedBackgroundPath.length > 0) {
    [_backgroundImageView
        setAnimatedBackgroundPath:_animatedBackgroundPath
           lightModeColorProvider:_animatedBackgroundLightModeColorProvider
            darkModeColorProvider:_animatedBackgroundDarkModeColorProvider];
  } else if (_backgroundImage) {
    [_backgroundImageView setImage:_backgroundImage
                framingCoordinates:_framingCoordinates];
  }
  [self.view addSubview:_backgroundImageView];
  AddSameConstraints(_backgroundImageView, self.view);

  // Add container for center content (Logo, Fakebox, Quick Actions, MVT),
  // in the safe area horizontally (e.g. beside the vertical bar column on
  // iPhone Duo folded).
  _centerContentContainerView = [[UIView alloc] init];
  _centerContentContainerView.translatesAutoresizingMaskIntoConstraints = NO;
  UIView* view = self.view;
  [view addSubview:_centerContentContainerView];
  AddSameConstraintsToSides(_centerContentContainerView, view,
                            LayoutSides::kVertical);
  AddSameConstraintsToSides(_centerContentContainerView,
                            view.safeAreaLayoutGuide, LayoutSides::kHorizontal);

  _defaultSearchEngineName = @"Google";
  _isGoogleDefaultSearchEngine = YES;

  // Add fake location bar.
  _fakeLocationBar = [[FakeLocationBarView alloc] init];
  _fakeLocationBar.translatesAutoresizingMaskIntoConstraints = NO;
  [_fakeLocationBar addTarget:self
                       action:@selector(fakeLocationBarTapped)
             forControlEvents:UIControlEventTouchUpInside];
  _fakeLocationBar.isAccessibilityElement = YES;
  _fakeLocationBar.accessibilityIdentifier =
      kNTPFakeOmniboxAccessibilityIdentifier;
  [_centerContentContainerView addSubview:_fakeLocationBar];

  _plusButton = [ExtendedTouchTargetButton buttonWithType:UIButtonTypeSystem];
  _plusButton.translatesAutoresizingMaskIntoConstraints = NO;
  _plusButton.accessibilityIdentifier = kNTPPlusButtonAccessibilityIdentifier;
  _plusButton.accessibilityLabel = l10n_util::GetNSString(
      IDS_IOS_COMPOSEBOX_ADD_ATTACHMENT_BUTTON_ACCESSIBILITY_LABEL);
  [_plusButton setImage:SymbolWithPointSize(SymbolPlus, kSymbolActionPointSize)
               forState:UIControlStateNormal];
  [_plusButton addTarget:self
                  action:@selector(didOpenContextualMultimodalActionsMenu)
        forControlEvents:UIControlEventMenuActionTriggered];
  [self applyPlusButtonMenu];
  [_fakeLocationBar addSubview:_plusButton];
  AddSquareConstraints(_plusButton, kFakeboxImageSize);

  _logoView = [[UIImageView alloc] init];
  _logoView.translatesAutoresizingMaskIntoConstraints = NO;
  _logoView.contentMode = UIViewContentModeScaleAspectFit;
  [_fakeLocationBar addSubview:_logoView];
  AddSquareConstraints(_logoView, kFakeboxImageSize);

  _hintLabel = [[UILabel alloc] init];
  _hintLabel.translatesAutoresizingMaskIntoConstraints = NO;
  _hintLabel.textColor = [UIColor colorNamed:kTextfieldPlaceholderColor];
  _hintLabel.font = [UIFont preferredFontForTextStyle:UIFontTextStyleBody];
  _hintLabel.adjustsFontSizeToFitWidth = YES;
  _hintLabel.minimumScaleFactor = 0.57;
  _hintLabel.isAccessibilityElement = NO;
  [_hintLabel
      setContentCompressionResistancePriority:UILayoutPriorityDefaultLow
                                      forAxis:UILayoutConstraintAxisHorizontal];
  [_fakeLocationBar addSubview:_hintLabel];

  _buttonStack = [[NTPRedesignTouchAreaOverflowStackView alloc] init];
  _buttonStack.translatesAutoresizingMaskIntoConstraints = NO;
  _buttonStack.alignment = UIStackViewAlignmentCenter;
  _buttonStack.spacing = kButtonSpacing;
  _buttonStack.layoutMarginsRelativeArrangement = YES;
  [_fakeLocationBar addSubview:_buttonStack];

  _voiceSearchButton =
      [ExtendedTouchTargetButton buttonWithType:UIButtonTypeSystem];
  _voiceSearchButton.translatesAutoresizingMaskIntoConstraints = NO;
  _voiceSearchButton.accessibilityIdentifier =
      kNTPVoiceSearchButtonAccessibilityIdentifier;
  [_voiceSearchButton addTarget:self
                         action:@selector(loadVoiceSearch:)
               forControlEvents:UIControlEventTouchUpInside];
  [_voiceSearchButton addTarget:self
                         action:@selector(preloadVoiceSearch:)
               forControlEvents:UIControlEventTouchDown];
  [_buttonStack addArrangedSubview:_voiceSearchButton];

  _voiceAndLensDivider = [self createDivider];
  [_buttonStack addArrangedSubview:_voiceAndLensDivider];

  _lensButton = [ExtendedTouchTargetButton buttonWithType:UIButtonTypeSystem];
  _lensButton.translatesAutoresizingMaskIntoConstraints = NO;
  _lensButton.accessibilityIdentifier = kNTPLensButtonAccessibilityIdentifier;
  [_lensButton addTarget:self
                  action:@selector(openLensViewFinder)
        forControlEvents:UIControlEventTouchUpInside];
  [_lensButton addTarget:self
                  action:@selector(lensButtonWithNewBadgeTapped:)
        forControlEvents:UIControlEventTouchUpInside];
  [_buttonStack addArrangedSubview:_lensButton];

  [_fakeLocationBar applyBackgroundTheme];
  [_fakeLocationBar updateColorsWithProgress:0.0 colorPalette:nil];

  if (AreNTPQuickActionsEnabled()) {
    _quickActionsViewController = [[NTPQuickActionsViewController alloc] init];
    _quickActionsViewController.layoutGuideCenter = self.layoutGuideCenter;
    _quickActionsViewController.NTPShortcutsHandler = self.NTPShortcutsHandler;
    [_quickActionsViewController setIncognitoAllowed:_incognitoAllowed];

    if (AreAimMerchandisingQuickActionsEnabled()) {
      [_quickActionsViewController
          setAIMImageGenerationAllowed:_aimImageGenerationAllowed
                   attachImagesAllowed:_aimAttachImagesAllowed];
    }
    [_quickActionsViewController setAIMTitle:_aimTitle
                                        icon:_aimIcon
                          accessibilityLabel:_aimAccessibilityLabel];
    [self addChildViewController:_quickActionsViewController];

    _quickActionsViewController.view.translatesAutoresizingMaskIntoConstraints =
        NO;
    [_centerContentContainerView addSubview:_quickActionsViewController.view];
    [_quickActionsViewController didMoveToParentViewController:self];
    _quickActionsViewController.view.hidden = !self.quickActionsVisible;
  }

  // Add Most Visited Tiles (MVTs) container.
  _mostVisitedContainerView = [[UIView alloc] init];
  _mostVisitedContainerView.translatesAutoresizingMaskIntoConstraints = NO;
  [_centerContentContainerView addSubview:_mostVisitedContainerView];

  _magicStackContainerView = [[UIView alloc] init];
  _magicStackContainerView.translatesAutoresizingMaskIntoConstraints = NO;
  [_centerContentContainerView addSubview:_magicStackContainerView];

  // Configure layout constraints
  _fakeLocationBarTopConstraint = [_fakeLocationBar.topAnchor
      constraintEqualToAnchor:_centerContentContainerView.topAnchor
                     constant:[self centeredFakeOmniboxTop]];
  _fakeLocationBarWidthConstraint = [_fakeLocationBar.widthAnchor
      constraintEqualToConstant:[self fakeLocationBarWidth]];
  _fakeLocationBarHeightConstraint = [_fakeLocationBar.heightAnchor
      constraintEqualToConstant:content_suggestions::FakeOmniboxHeight()];

  _hintLabelLeadingConstraint = [_hintLabel.leadingAnchor
      constraintEqualToAnchor:_fakeLocationBar.leadingAnchor
                     constant:[self hintLabelFakeboxLeadingSpace]];

  NSLayoutConstraint* hintLabelTrailingConstraint = [_hintLabel.trailingAnchor
      constraintLessThanOrEqualToAnchor:_buttonStack.leadingAnchor
                               constant:-kHintLabelFakeboxTrailingSpace];
  hintLabelTrailingConstraint.priority = UILayoutPriorityDefaultHigh;

  [NSLayoutConstraint activateConstraints:@[
    _fakeLocationBarTopConstraint,
    [_fakeLocationBar.centerXAnchor
        constraintEqualToAnchor:_centerContentContainerView.centerXAnchor],
    _fakeLocationBarWidthConstraint,
    _fakeLocationBarHeightConstraint,
    [_plusButton.leadingAnchor
        constraintEqualToAnchor:_fakeLocationBar.leadingAnchor
                       constant:kFakeboxPlusLeadingSpace],
    [_plusButton.centerYAnchor
        constraintEqualToAnchor:_fakeLocationBar.centerYAnchor],
    [_logoView.leadingAnchor
        constraintEqualToAnchor:_fakeLocationBar.leadingAnchor
                       constant:kFakeboxImageLeadingSpace],
    [_logoView.centerYAnchor
        constraintEqualToAnchor:_fakeLocationBar.centerYAnchor
                       constant:kLogoViewYOffset],
    _hintLabelLeadingConstraint,
    [_hintLabel.centerYAnchor
        constraintEqualToAnchor:_fakeLocationBar.centerYAnchor
                       constant:kHintLabelYOffset],
    hintLabelTrailingConstraint,
    [_buttonStack.trailingAnchor
        constraintEqualToAnchor:_fakeLocationBar.trailingAnchor],
    [_buttonStack.centerYAnchor
        constraintEqualToAnchor:_fakeLocationBar.centerYAnchor],
  ]];

  if (AreNTPQuickActionsEnabled()) {
    _qaTopConstraint = [_quickActionsViewController.view.topAnchor
        constraintEqualToAnchor:_fakeLocationBar.bottomAnchor
                       constant:content_suggestions::QuickActionsTopPadding(
                                    self.traitCollection)];

    [NSLayoutConstraint activateConstraints:@[
      _qaTopConstraint,
      [_quickActionsViewController.view.widthAnchor
          constraintEqualToAnchor:_fakeLocationBar.widthAnchor],
      [_quickActionsViewController.view.centerXAnchor
          constraintEqualToAnchor:_fakeLocationBar.centerXAnchor],
    ]];
  }

  [NSLayoutConstraint activateConstraints:@[
    [_mostVisitedContainerView.widthAnchor
        constraintEqualToAnchor:_fakeLocationBar.widthAnchor],
    [_mostVisitedContainerView.centerXAnchor
        constraintEqualToAnchor:_fakeLocationBar.centerXAnchor],
  ]];

  UIView* anchorView = self.quickActionsVisible
                           ? _quickActionsViewController.view
                           : _fakeLocationBar;
  CGFloat constant =
      content_suggestions::MostVisitedTopPadding(self.traitCollection);

  _mvtTopConstraint = [_mostVisitedContainerView.topAnchor
      constraintEqualToAnchor:anchorView.bottomAnchor
                     constant:constant];
  _mvtTopConstraint.active = YES;

  _fakeLocationBar.layer.cornerRadius =
      _fakeLocationBarHeightConstraint.constant / 2.0;

  [self updateLeadingView];
  [self updateActionButtons];
  [self updateHintLabel];

  // Add identity disc button.
  _identityDiscButton = [[NTPIdentityDiscButton alloc] init];
  _identityDiscButton.translatesAutoresizingMaskIntoConstraints = NO;
  [_identityDiscButton addTarget:self
                          action:@selector(identityDiscButtonTapped:)
                forControlEvents:UIControlEventTouchUpInside];
  [self.view addSubview:_identityDiscButton];

  [NSLayoutConstraint activateConstraints:@[
    [_identityDiscButton.topAnchor
        constraintEqualToAnchor:self.view.safeAreaLayoutGuide.topAnchor
                       constant:kHeaderButtonTopMargin],
  ]];
  [_identityDiscButton
      setupConstraintsWithTrailingAnchor:self.view.safeAreaLayoutGuide
                                             .trailingAnchor];

  if (_avatarImageLoaded) {
    if (_avatarImage) {
      [_identityDiscButton updateAccountWithName:_avatarName
                                           email:_avatarEmail
                                     avatarImage:_avatarImage
                                       hasAITier:_hasAITier];
    } else {
      [_identityDiscButton setSignedOutAccountImage];
    }
  }

  if (_accountErrorBadgeUpdated) {
    [_identityDiscButton updateADPBadgeWithErrorFound:_hasAccountError
                                                 name:_accountErrorName
                                                email:_accountErrorEmail];
  }

  // Add customization menu button.
  ExtendedTouchTargetButton* customizationButton = self.customizationMenuButton;

  _customizationNewFeatureBadge = [[NewFeatureBadgeView alloc]
      initWithBadgeSize:kCustomizationNewBadgeSize
               fontSize:kCustomizationNewBadgeFontSize];
  _customizationNewFeatureBadge.translatesAutoresizingMaskIntoConstraints = NO;
  _customizationNewFeatureBadge.userInteractionEnabled = NO;
  _customizationNewFeatureBadge.alpha =
      self.useNewBadgeForCustomizationMenu ? 1.0 : 0.0;

  [self.view addSubview:customizationButton];
  [self.view addSubview:_customizationNewFeatureBadge];

  [NSLayoutConstraint activateConstraints:@[
    [customizationButton.centerYAnchor
        constraintEqualToAnchor:_identityDiscButton.centerYAnchor],
    [customizationButton.leadingAnchor
        constraintEqualToAnchor:self.view.safeAreaLayoutGuide.leadingAnchor
                       constant:(ntp_home::kIdentityAvatarPadding +
                                 ntp_home::kHeaderIconMargin)],
    [customizationButton.widthAnchor
        constraintEqualToConstant:ntp_home::kNTPMenuButtonDimension],
    [customizationButton.heightAnchor
        constraintEqualToConstant:ntp_home::kNTPMenuButtonDimension],
    [_customizationNewFeatureBadge.centerXAnchor
        constraintEqualToAnchor:customizationButton.centerXAnchor
                       constant:kCustomizationNewBadgeOffset],
    [_customizationNewFeatureBadge.centerYAnchor
        constraintEqualToAnchor:customizationButton.centerYAnchor
                       constant:-kCustomizationNewBadgeOffset],
  ]];

  [self.layoutGuideCenter referenceView:customizationButton
                              underName:kFeedIPHNamedGuide];

  UIBlurEffect* blurEffect =
      [UIBlurEffect effectWithStyle:UIBlurEffectStyleSystemUltraThinMaterial];
  _backdropBlurView = [[UIVisualEffectView alloc] initWithEffect:blurEffect];
  _backdropBlurView.translatesAutoresizingMaskIntoConstraints = NO;
  _backdropBlurView.accessibilityIdentifier = kNTPBackdropBlurIdentifier;
  _backdropBlurView.alpha = 0.0;
  _backdropBlurView.userInteractionEnabled = NO;
  _backdropTapRecognizer = [[UITapGestureRecognizer alloc]
      initWithTarget:self
              action:@selector(backdropTapped:)];
  [_backdropBlurView addGestureRecognizer:_backdropTapRecognizer];
  [self.view addSubview:_backdropBlurView];
  AddSameConstraints(_backdropBlurView, self.view);

  _bottomSheetViewController =
      [[NewTabPageBottomSheetViewController alloc] init];
  _bottomSheetViewController.traitOverrides.horizontalSizeClass =
      self.traitCollection.horizontalSizeClass;
  _bottomSheetViewController.delegate = self;
  _bottomSheetViewController.feedViewController = _feedViewController;
  _bottomSheetViewController.feedTopSectionViewController =
      _feedTopSectionViewController;
  _bottomSheetViewController.feedTopSectionVisible = _feedTopSectionVisible;
  [self addChildViewController:_bottomSheetViewController];
  [self.view addSubview:_bottomSheetViewController.view];
  [_bottomSheetViewController didMoveToParentViewController:self];

  [self updateMostVisitedHierarchy];

  if (_searchEngineLogoView) {
    [self addSearchEngineLogoView];
  }

  [self updateMagicStackHierarchy];
  [self registerForTraitChanges:@[
    UITraitHorizontalSizeClass.class, UITraitVerticalSizeClass.class,
    UITraitPreferredContentSizeCategory.class, UITraitUserInterfaceStyle.class
  ]
                     withAction:@selector(handleTraitChanges)];
}

- (void)viewDidLayoutSubviews {
  [super viewDidLayoutSubviews];
  _fakeLocationBarWidthConstraint.constant = [self fakeLocationBarWidth];
  _fakeLocationBarHeightConstraint.constant =
      content_suggestions::FakeOmniboxHeight();
  _fakeLocationBar.layer.cornerRadius =
      _fakeLocationBarHeightConstraint.constant / 2.0;
}

#pragma mark - UIViewController Overrides

- (void)viewDidAppear:(BOOL)animated {
  [super viewDidAppear:animated];
  self.viewDidAppear = YES;

  if (self.focusAccessibilityOmniboxWhenViewAppears) {
    UIAccessibilityPostNotification(UIAccessibilityLayoutChangedNotification,
                                    _fakeLocationBar);
    self.focusAccessibilityOmniboxWhenViewAppears = NO;
  }

  [self maybeNotifyLensBadgeDisplayed];
  [self maybeNotifyCustomizationBadgeDisplayed];
}

- (void)maybeNotifyLensBadgeDisplayed {
  if (self.viewDidAppear && _lensButton && !_lensButton.hidden &&
      self.useNewBadgeForLensButton && !_didNotifyLensBadgeDisplay) {
    [self.mutator notifyLensBadgeDisplayed];
    _didNotifyLensBadgeDisplay = YES;
  }
}

- (void)maybeNotifyCustomizationBadgeDisplayed {
  if (self.viewDidAppear && _customizationMenuButton &&
      !_customizationMenuButton.hidden &&
      self.useNewBadgeForCustomizationMenu &&
      !_didNotifyCustomizationBadgeDisplay) {
    [self.mutator notifyCustomizationBadgeDisplayed];
    _didNotifyCustomizationBadgeDisplay = YES;
  }
}

- (void)handleTraitChanges {
  if (_bottomSheetViewController) {
    _bottomSheetViewController.traitOverrides.horizontalSizeClass =
        self.traitCollection.horizontalSizeClass;
    [_bottomSheetViewController updateLayoutModeForCurrentTraitCollection];
  }
  [self updateMostVisitedHierarchy];
  [self updateMagicStackHierarchy];
  _centerContentContainerView.transform = CGAffineTransformIdentity;
  [self updateLogoConstraints];
  _fakeLocationBarTopConstraint.constant = [self centeredFakeOmniboxTop];
  _fakeLocationBarWidthConstraint.constant = [self fakeLocationBarWidth];
  if (_qaTopConstraint) {
    _qaTopConstraint.constant =
        content_suggestions::QuickActionsTopPadding(self.traitCollection);
  }
  if (_mvtTopConstraint) {
    _mvtTopConstraint.constant =
        content_suggestions::MostVisitedTopPadding(self.traitCollection);
  }
  if (_dividerWidthConstraint) {
    _dividerWidthConstraint.constant = 1.0 / self.traitCollection.displayScale;
  }
  [self updateButtonsForCurrentTraitCollection];
  [self updateLeadingView];
  if (_bottomSheetViewController) {
    [_bottomSheetViewController updateBottomSheetPositionAnimated:NO];
  }
}

- (void)detachChildViewController:(UIViewController*)child {
  if (!child || child.parentViewController != self) {
    return;
  }
  [child willMoveToParentViewController:nil];
  [child.view removeFromSuperview];
  [child removeFromParentViewController];
}

- (void)containChildViewController:(UIViewController*)child
                      insideParent:(UIViewController*)parent
                     containerView:(UIView*)containerView {
  if (!child || !parent || !containerView) {
    return;
  }
  if (child.parentViewController == parent &&
      child.view.superview == containerView) {
    return;
  }
  if (child.parentViewController) {
    [child willMoveToParentViewController:nil];
    [child.view removeFromSuperview];
    [child removeFromParentViewController];
  }
  [parent addChildViewController:child];
  child.view.translatesAutoresizingMaskIntoConstraints = NO;
  [containerView addSubview:child.view];
  AddSameConstraints(child.view, containerView);
  [child didMoveToParentViewController:parent];
}

- (void)setUseNewBadgeForLensButton:(BOOL)useNewBadgeForLensButton {
  if (_useNewBadgeForLensButton == useNewBadgeForLensButton) {
    return;
  }
  _useNewBadgeForLensButton = useNewBadgeForLensButton;
  if (self.isViewLoaded) {
    [self updateActionButtons];
  }
}

- (void)invalidate {
  [self.layoutGuideCenter referenceView:nil underName:kFeedIPHNamedGuide];
  self.mutator = nil;
  self.searchEngineLogoView = nil;
  self.NTPContentDelegate = nil;
  self.NTPShortcutsHandler = nil;
  self.headerCommandsHandler = nil;
  _mostVisitedView = nil;
  self.magicStackViewController = nil;
  [self setFeedViewController:nil];
  self.feedTopSectionViewController = nil;
  if (_quickActionsViewController) {
    [self detachChildViewController:_quickActionsViewController];
    _quickActionsViewController = nil;
  }
  if (_bottomSheetViewController) {
    [_bottomSheetViewController invalidate];
    [self detachChildViewController:_bottomSheetViewController];
    _bottomSheetViewController = nil;
  }
  _customizationMenuButton = nil;
  _customizationNewFeatureBadge = nil;
  if (_backdropTapRecognizer) {
    [_backdropBlurView removeGestureRecognizer:_backdropTapRecognizer];
    _backdropTapRecognizer = nil;
  }
  [_backdropBlurView removeFromSuperview];
  _backdropBlurView = nil;
  if (_magicStackConstraints) {
    [NSLayoutConstraint deactivateConstraints:_magicStackConstraints];
    _magicStackConstraints = nil;
  }
  [_magicStackContainerView removeFromSuperview];
  _magicStackContainerView = nil;
  [_centerContentContainerView removeFromSuperview];
  _centerContentContainerView = nil;
  _identityDiscButton = nil;
  _avatarImage = nil;
  _avatarName = nil;
  _avatarEmail = nil;
  _plusButton.menu = nil;
  _plusButton = nil;
  _plusButtonMenu = nil;
  _logoView = nil;
  _voiceSearchButton = nil;
  _lensButton = nil;
  _voiceAndLensDivider = nil;
  _hintLabel = nil;
  _buttonStack = nil;
  _fakeLocationBar = nil;
}

#pragma mark - Public

- (void)setPlusButtonMenu:(UIMenu*)menu {
  if (_plusButtonMenu == menu) {
    return;
  }
  _plusButtonMenu = menu;
  [self applyPlusButtonMenu];
}

- (ExtendedTouchTargetButton*)customizationMenuButton {
  if (!_customizationMenuButton) {
    _customizationMenuButton =
        [ExtendedTouchTargetButton buttonWithType:UIButtonTypeSystem];
    _customizationMenuButton.translatesAutoresizingMaskIntoConstraints = NO;
    _customizationMenuButton.accessibilityIdentifier =
        kNTPCustomizationMenuButtonIdentifier;
    _customizationMenuButton.accessibilityLabel =
        l10n_util::GetNSString(IDS_IOS_HOME_CUSTOMIZATION_ACCESSIBILITY_LABEL);
    [_customizationMenuButton
               addTarget:self
                  action:@selector(customizationMenuButtonTapped:)
        forControlEvents:UIControlEventTouchUpInside];

    UIButtonConfiguration* configuration =
        [UIButtonConfiguration plainButtonConfiguration];
    configuration.image = SymbolTemplateWithPointSize(
        SymbolPencil, ntp_home::kNTPMenuButtonIconSize);
    configuration.background.cornerRadius =
        ntp_home::kNTPMenuButtonCornerRadius;
    _customizationMenuButton.configuration = configuration;

    UIColor* unthemedTintColor =
        [UIColor colorNamed:kNTPRedesignCustomizationMenuButtonIconColor];
    _customizationMenuButton.configurationUpdateHandler =
        CreateThemedButtonConfigurationUpdateHandler(
            unthemedTintColor, ^UIColor*(NewTabPageColorPalette* palette) {
              if (palette) {
                return palette.headerButtonColor;
              }

              return [UIColor colorWithDynamicProvider:^UIColor*(
                                  UITraitCollection* traits) {
                if (traits.userInterfaceStyle == UIUserInterfaceStyleDark) {
                  return [UIColor colorNamed:kNTPModuleBackgroundColor];
                }
                return [[UIColor colorNamed:kSolidWhiteColor]
                    colorWithAlphaComponent:
                        ntp_home::kNTPMenuButtonLightUnthemedAlpha];
              }];
            });
  }
  return _customizationMenuButton;
}

- (void)scrollToTopAnimated:(BOOL)animated {
  [_bottomSheetViewController scrollToTopAnimated:animated];
}

- (BOOL)isScrolledToTop {
  if (!_bottomSheetViewController) {
    return YES;
  }
  return [_bottomSheetViewController isScrolledToTop];
}

#pragma mark - Action Targets

- (void)fakeLocationBarTapped {
  [self.NTPContentDelegate focusOmnibox];
}

#pragma mark - NewTabPageBottomSheetViewControllerDelegate

- (CGFloat)restingOffsetForBottomSheetViewController:
    (NewTabPageBottomSheetViewController*)viewController {
  CGFloat offset = [self centeredFakeOmniboxTop] + [self topContentHeight];
  if (![self shouldPlaceMVTInBottomSheet]) {
    offset += kRestingSheetMVTTopMargin;
  }

  // Safety guard: guarantee the drag handle is always visible and reachable
  CGFloat screenHeight = self.view.bounds.size.height;
  CGFloat safeAreaBottom = self.view.safeAreaInsets.bottom;
  CGFloat maxAllowedOffset =
      screenHeight - safeAreaBottom - kMinDragHandleHeight;

  return MIN(offset, maxAllowedOffset);
}

- (CGFloat)collapsedOffsetForBottomSheetViewController:
    (NewTabPageBottomSheetViewController*)viewController {
  if ([self isIPadRegularLayout]) {
    // Collapsed state is disabled on iPad Regular; return resting offset.
    return [self restingOffsetForBottomSheetViewController:viewController];
  }
  UIView* superview = self.view;
  CGFloat safeAreaBottom = superview.safeAreaInsets.bottom;
  if ([self isCompactHeight]) {
    return superview.bounds.size.height - safeAreaBottom - kMinDragHandleHeight;
  }
  CGFloat collapsedHeight = safeAreaBottom + 80.0;
  return superview.bounds.size.height - collapsedHeight;
}

- (CGFloat)expandedOffsetForBottomSheetViewController:
    (NewTabPageBottomSheetViewController*)viewController {
  if ([self isIPadRegularLayout]) {
    CGFloat availableHeight =
        self.view.bounds.size.height - kPadFormSheetVerticalMargin;
    CGFloat modalHeight =
        std::max(kPadFormSheetMinHeight,
                 std::min(kPadFormSheetMaxHeight, availableHeight));
    return (self.view.bounds.size.height - modalHeight) / 2.0;
  }
  CGFloat safeAreaTop = self.view.safeAreaInsets.top;
  if (_isBottomOmnibox && !CanShowTabStrip(self)) {
    return safeAreaTop;
  }
  return safeAreaTop + kToolbarHeight;
}

- (void)bottomSheetViewController:
            (NewTabPageBottomSheetViewController*)bottomSheetViewController
               didUpdateTopOffset:(CGFloat)topOffset {
  CGFloat expandedOffset = [_bottomSheetViewController expandedOffset];
  CGFloat restingOffset = [_bottomSheetViewController restingOffset];

  CGFloat progress = 1.0;
  if (restingOffset > expandedOffset) {
    progress = (topOffset - expandedOffset) / (restingOffset - expandedOffset);
    progress = MIN(1.0, MAX(0.0, progress));
  }

  if ([self isIPadRegularLayout]) {
    CGFloat expansionProgress = 1.0 - progress;
    _backdropBlurView.alpha = expansionProgress;
    _backdropBlurView.userInteractionEnabled = (expansionProgress > 0.0);

    // Synchronize tablet omnibox scroll progress with feed expansion.
    [self.NTPContentDelegate
        didUpdateNTPTabOmniboxScrollProgress:expansionProgress];

    const BOOL isExpanded = (progress == 0.0);
    [self setTopContentAccessibilityElementsHidden:isExpanded];
    _centerContentContainerView.transform = CGAffineTransformIdentity;
    return;
  }

  _backdropBlurView.alpha = 0.0;
  _backdropBlurView.userInteractionEnabled = NO;
  [self setTopContentAccessibilityElementsHidden:NO];

  if (topOffset > restingOffset) {
    // Collapsed range: Move center content down with sheet
    CGFloat downwardDelta = topOffset - restingOffset;
    _centerContentContainerView.transform =
        CGAffineTransformMakeTranslation(0, downwardDelta);
    _centerContentContainerView.alpha = 1.0;
    _identityDiscButton.alpha = 1.0;
    _customizationMenuButton.alpha = 1.0;
    if (_customizationNewFeatureBadge && self.useNewBadgeForCustomizationMenu) {
      _customizationNewFeatureBadge.alpha = 1.0;
    }
    [self.NTPContentDelegate didUpdateNTPTabOmniboxScrollProgress:0.0];
  } else {
    // Expanded range: Center content stays static at resting position & fades
    // out
    _centerContentContainerView.transform = CGAffineTransformIdentity;
    _centerContentContainerView.alpha = progress;
    _identityDiscButton.alpha = progress;
    _customizationMenuButton.alpha = progress;
    if (_customizationNewFeatureBadge && self.useNewBadgeForCustomizationMenu) {
      _customizationNewFeatureBadge.alpha = progress;
    }
    CGFloat expansionProgress = 1.0 - progress;
    [self.NTPContentDelegate
        didUpdateNTPTabOmniboxScrollProgress:expansionProgress];
  }
}

- (void)bottomSheetViewControllerDidEscape:
    (NewTabPageBottomSheetViewController*)bottomSheetViewController {
  if ([self isIPadRegularLayout]) {
    [self setTopContentAccessibilityElementsHidden:NO];
  }
  if (_fakeLocationBar) {
    UIAccessibilityPostNotification(UIAccessibilityScreenChangedNotification,
                                    _fakeLocationBar);
  }
}

- (void)bottomSheetViewController:
            (NewTabPageBottomSheetViewController*)bottomSheetViewController
    didChangeSigninPromoVisibility:(BOOL)visible {
  [self.NTPContentDelegate signinPromoHasChangedVisibility:visible];
}

#pragma mark - ContentSuggestionsConsumer

- (void)setMostVisitedTilesConfig:(MostVisitedTilesConfig*)config {
  if (_mostVisitedView) {
    [_mostVisitedView removeFromSuperview];
  }
  if (!config) {
    _mostVisitedView = nil;
    _mostVisitedCollectionView = nil;
    [self updateMostVisitedHierarchy];
    return;
  }

  _mostVisitedCollectionView =
      [[MostVisitedTilesCollectionView alloc] initWithConfig:config];

  __weak __typeof(self) weakSelf = self;
  _mostVisitedCollectionView.onContentSizeChanged = ^(CGSize) {
    [weakSelf handleMostVisitedTilesContentSizeChanged];
  };

  _mostVisitedView =
      CreateMostVisitedContainerView(_mostVisitedCollectionView, YES);

  [self updateMostVisitedHierarchy];

  for (MostVisitedItem* item in config.mostVisitedItems) {
    [ContentSuggestionsMetricsRecorder recordMostVisitedTileShown:item
                                                          atIndex:item.index];
  }
  [ContentSuggestionsMetricsRecorder recordMostVisitedTilesShown];
}

#pragma mark - NewTabPageConsumer

- (void)setBackgroundImage:(UIImage*)backgroundImage
        framingCoordinates:
            (HomeCustomizationFramingCoordinates*)framingCoordinates {
  _animatedBackgroundPath = nil;
  _animatedBackgroundLightModeColorProvider = nil;
  _animatedBackgroundDarkModeColorProvider = nil;
  _backgroundImage = backgroundImage;
  _framingCoordinates = framingCoordinates;

  __weak HomeCustomizationImageView* view = _backgroundImageView;
  __weak UIImage* image = _backgroundImage;
  __weak HomeCustomizationFramingCoordinates* weakFramingCoordinates =
      _framingCoordinates;
  [UIView transitionWithView:view
                    duration:kBackgroundImageAnimationDuration
                     options:UIViewAnimationOptionTransitionCrossDissolve
                  animations:^{
                    [view setImage:image
                        framingCoordinates:weakFramingCoordinates];
                  }
                  completion:nil];
}

- (void)setAnimatedBackgroundPath:(NSString*)animatedBackgroundPath
           lightModeColorProvider:
               (NSDictionary<NSString*, UIColor*>*)lightModeColorProvider
            darkModeColorProvider:
                (NSDictionary<NSString*, UIColor*>*)darkModeColorProvider {
  _animatedBackgroundPath = animatedBackgroundPath;
  _animatedBackgroundLightModeColorProvider = [lightModeColorProvider copy];
  _animatedBackgroundDarkModeColorProvider = [darkModeColorProvider copy];
  _backgroundImage = nil;
  _framingCoordinates = nil;
  [_backgroundImageView
      setAnimatedBackgroundPath:_animatedBackgroundPath
         lightModeColorProvider:_animatedBackgroundLightModeColorProvider
          darkModeColorProvider:_animatedBackgroundDarkModeColorProvider];
}

- (void)setIncognitoAllowed:(BOOL)allowed {
  if (_incognitoAllowed == allowed) {
    return;
  }
  _incognitoAllowed = allowed;
  [_quickActionsViewController setIncognitoAllowed:allowed];
}

#pragma mark - Setters

- (void)setLayoutGuideCenter:(LayoutGuideCenter*)layoutGuideCenter {
  _layoutGuideCenter = layoutGuideCenter;
  if (_customizationMenuButton && _layoutGuideCenter) {
    [_layoutGuideCenter referenceView:_customizationMenuButton
                            underName:kFeedIPHNamedGuide];
  }
}

- (void)setUseNewBadgeForCustomizationMenu:(BOOL)useNewBadge {
  if (_useNewBadgeForCustomizationMenu == useNewBadge) {
    return;
  }
  _useNewBadgeForCustomizationMenu = useNewBadge;
  _customizationNewFeatureBadge.alpha = useNewBadge ? 1.0 : 0.0;
  [self maybeNotifyCustomizationBadgeDisplayed];
}

- (void)setSearchEngineLogoView:(UIView*)searchEngineLogoView {
  if (_searchEngineLogoView == searchEngineLogoView) {
    return;
  }
  if (_searchEngineLogoView && _searchEngineLogoView.superview) {
    [_searchEngineLogoView removeFromSuperview];
  }
  _searchEngineLogoView = searchEngineLogoView;
  if (_searchEngineLogoView && _centerContentContainerView) {
    [self addSearchEngineLogoView];
  }
}

- (void)setFeedViewController:(UIViewController*)feedViewController {
  if (_feedViewController == feedViewController) {
    return;
  }
  _feedViewController = feedViewController;
  if (_bottomSheetViewController) {
    _bottomSheetViewController.feedViewController = feedViewController;
  }
}

- (UIViewController*)feedTopSectionViewController {
  return _feedTopSectionViewController;
}

- (void)setFeedTopSectionViewController:
    (UIViewController*)feedTopSectionViewController {
  if (_feedTopSectionViewController == feedTopSectionViewController) {
    return;
  }
  _feedTopSectionViewController = feedTopSectionViewController;
  if (_bottomSheetViewController) {
    _bottomSheetViewController.feedTopSectionViewController =
        feedTopSectionViewController;
  }
}

- (BOOL)feedTopSectionVisible {
  return _feedTopSectionVisible;
}

- (void)setFeedTopSectionVisible:(BOOL)feedTopSectionVisible {
  if (_feedTopSectionVisible == feedTopSectionVisible) {
    return;
  }
  _feedTopSectionVisible = feedTopSectionVisible;
  if (_bottomSheetViewController) {
    _bottomSheetViewController.feedTopSectionVisible = feedTopSectionVisible;
  }
}

- (void)handleFeedTopSectionClosed {
  _feedTopSectionVisible = NO;
  [_bottomSheetViewController handleFeedTopSectionClosed];
}

- (void)updateFeedLayout {
  [_bottomSheetViewController updateFeedLayout];
}

- (void)setMagicStackViewController:
    (MagicStackCollectionViewController*)magicStackViewController {
  if (_magicStackViewController == magicStackViewController) {
    return;
  }
  if (_magicStackViewController &&
      _magicStackViewController.parentViewController == self) {
    [self detachChildViewController:_magicStackViewController];
  }
  _magicStackViewController = magicStackViewController;
  [self updateMagicStackHierarchy];
  if (_bottomSheetViewController) {
    [_bottomSheetViewController updateBottomSheetPositionAnimated:NO];
  }
}

#pragma mark - Private

- (BOOL)isIPadRegularLayout {
  return self.traitCollection.horizontalSizeClass ==
         UIUserInterfaceSizeClassRegular;
}

- (BOOL)shouldPlaceMVTInBottomSheet {
  return ![self isIPadRegularLayout] && IsMVTInBottomSheetEnabled();
}

- (void)backdropTapped:(UITapGestureRecognizer*)recognizer {
  if (recognizer.state == UIGestureRecognizerStateEnded) {
    [_bottomSheetViewController collapseToRestingAnimated:YES];
  }
}

- (void)setTopContentAccessibilityElementsHidden:(BOOL)hidden {
  _centerContentContainerView.accessibilityElementsHidden = hidden;
  _identityDiscButton.accessibilityElementsHidden = hidden;
  _customizationMenuButton.accessibilityElementsHidden = hidden;
}

// Returns the view directly above the Magic Stack in regular iPad layout.
- (UIView*)topContentAnchorViewForMagicStack {
  if (_mostVisitedContainerView && _mostVisitedView &&
      _mostVisitedView.superview == _mostVisitedContainerView) {
    return _mostVisitedContainerView;
  }
  if (self.quickActionsVisible && _quickActionsViewController) {
    return _quickActionsViewController.view;
  }
  return _fakeLocationBar;
}

// Updates autolayout constraints for the Magic Stack container view when
// displayed in regular iPad layout.
- (void)updateMagicStackConstraints {
  if (_magicStackConstraints) {
    [NSLayoutConstraint deactivateConstraints:_magicStackConstraints];
    _magicStackConstraints = nil;
  }
  if (!_magicStackContainerView || _magicStackContainerView.hidden ||
      ![self isIPadRegularLayout] || !_magicStackViewController) {
    return;
  }
  UIView* topAnchorView = [self topContentAnchorViewForMagicStack];
  CGFloat spacing = content_suggestions::ReducedModuleSpacing();
  _magicStackConstraints = @[
    [_magicStackContainerView.topAnchor
        constraintEqualToAnchor:topAnchorView.bottomAnchor
                       constant:spacing],
    [_magicStackContainerView.centerXAnchor
        constraintEqualToAnchor:_centerContentContainerView.centerXAnchor],
    [_magicStackContainerView.widthAnchor
        constraintEqualToAnchor:_fakeLocationBar.widthAnchor],
    [_magicStackContainerView.heightAnchor
        constraintEqualToConstant:kMagicStackHeight],
  ];
  [NSLayoutConstraint activateConstraints:_magicStackConstraints];
}

// Embeds or detaches the Magic Stack child view controller depending on the
// horizontal size class (regular iPad vs compact/bottom sheet).
- (void)updateMagicStackHierarchy {
  if (!self.isViewLoaded) {
    return;
  }
  if (!_magicStackViewController) {
    _magicStackContainerView.hidden = YES;
    if (_magicStackConstraints) {
      [NSLayoutConstraint deactivateConstraints:_magicStackConstraints];
      _magicStackConstraints = nil;
    }
    _bottomSheetViewController.magicStackViewController = nil;
    return;
  }
  if ([self isIPadRegularLayout]) {
    if (_bottomSheetViewController.magicStackViewController ==
        _magicStackViewController) {
      _bottomSheetViewController.magicStackViewController = nil;
    }
    [self containChildViewController:_magicStackViewController
                        insideParent:self
                       containerView:_magicStackContainerView];
    _magicStackContainerView.hidden = NO;
    [self updateMagicStackConstraints];
  } else {
    if (_magicStackViewController.parentViewController == self) {
      [self detachChildViewController:_magicStackViewController];
    }
    _magicStackContainerView.hidden = YES;
    if (_magicStackConstraints) {
      [NSLayoutConstraint deactivateConstraints:_magicStackConstraints];
      _magicStackConstraints = nil;
    }
    _bottomSheetViewController.magicStackViewController =
        _magicStackViewController;
  }
}

// Handles content size updates from Most Visited Tiles to reposition the bottom
// sheet.
- (void)handleMostVisitedTilesContentSizeChanged {
  if (IsMVTInBottomSheetEnabled() && ![self isIPadRegularLayout]) {
    [_bottomSheetViewController.view setNeedsLayout];
    [_bottomSheetViewController.view layoutIfNeeded];
    [_bottomSheetViewController updateFeedInsets];
  }
  [_bottomSheetViewController updateBottomSheetPositionAnimated:YES];
}

// Updates the view hierarchy of Most Visited Tiles depending on whether they
// should be embedded within the bottom sheet or displayed in the top content
// area.
- (void)updateMostVisitedHierarchy {
  if (!self.isViewLoaded) {
    return;
  }
  if ([self shouldPlaceMVTInBottomSheet]) {
    if (_mostVisitedContainerView) {
      _mostVisitedContainerView.hidden = YES;
    }
    if (_mostVisitedView &&
        _mostVisitedView.superview == _mostVisitedContainerView) {
      [_mostVisitedView removeFromSuperview];
    }
    if (_bottomSheetViewController) {
      [_bottomSheetViewController
          embedMostVisitedView:_mostVisitedView
                collectionView:_mostVisitedCollectionView];
    }
  } else {
    if (_bottomSheetViewController) {
      [_bottomSheetViewController embedMostVisitedView:nil collectionView:nil];
    }
    if (_mostVisitedContainerView) {
      _mostVisitedContainerView.hidden = NO;
    }
    [self embedMostVisitedView];
  }
}

// Embeds `_mostVisitedView` into `_mostVisitedContainerView` when not placed in
// the bottom sheet.
- (void)embedMostVisitedView {
  if ([self shouldPlaceMVTInBottomSheet]) {
    return;
  }
  if (!_mostVisitedView || !_mostVisitedContainerView) {
    return;
  }
  if (_mostVisitedView.superview == _mostVisitedContainerView) {
    return;
  }
  _mostVisitedView.translatesAutoresizingMaskIntoConstraints = NO;
  [_mostVisitedContainerView addSubview:_mostVisitedView];
  AddSameConstraints(_mostVisitedView, _mostVisitedContainerView);
  if ([self isIPadRegularLayout]) {
    [self updateMagicStackConstraints];
  }
  [self.view setNeedsLayout];
  [self.view layoutIfNeeded];
  if (_bottomSheetViewController) {
    [_bottomSheetViewController updateBottomSheetPositionAnimated:NO];
  }
}

- (void)addSearchEngineLogoView {
  if (!_searchEngineLogoView || !_centerContentContainerView) {
    return;
  }
  [_centerContentContainerView addSubview:_searchEngineLogoView];
  _searchEngineLogoView.translatesAutoresizingMaskIntoConstraints = NO;
  [self updateLogoConstraints];
}

- (void)updateLogoConstraints {
  if (!_searchEngineLogoView || !_fakeLocationBar ||
      !_centerContentContainerView) {
    return;
  }
  if (_logoConstraints) {
    [NSLayoutConstraint deactivateConstraints:_logoConstraints];
  }

  CGFloat height =
      content_suggestions::DoodleHeight(_logoState, self.traitCollection);
  CGFloat width = (_logoState == SearchEngineLogoState::kDoodle)
                      ? kDoodleLogoWidth
                      : kGoogleLogoWidth;

  _logoConstraints = @[
    [_searchEngineLogoView.centerXAnchor
        constraintEqualToAnchor:_centerContentContainerView.centerXAnchor],
    [_searchEngineLogoView.bottomAnchor
        constraintEqualToAnchor:_fakeLocationBar.topAnchor
                       constant:-content_suggestions::LogoToFakeboxPadding(
                                    _logoState, self.traitCollection)],
    [_searchEngineLogoView.widthAnchor constraintEqualToConstant:width],
    [_searchEngineLogoView.heightAnchor constraintEqualToConstant:height]
  ];
  [NSLayoutConstraint activateConstraints:_logoConstraints];
}

- (CGFloat)topContentHeight {
  CGFloat height = content_suggestions::FakeOmniboxHeight();

  if (self.quickActionsVisible && _quickActionsViewController) {
    height += content_suggestions::QuickActionsTopPadding(self.traitCollection);
    height += _quickActionsViewController.preferredContentSize.height;
    height += content_suggestions::MostVisitedTopPadding(self.traitCollection);
  } else {
    height += content_suggestions::MostVisitedTopPadding(self.traitCollection);
  }

  if (![self shouldPlaceMVTInBottomSheet]) {
    height += MostVisitedContainerHeight(_mostVisitedCollectionView,
                                         _mostVisitedView);
  }

  if ([self isIPadRegularLayout] && _magicStackViewController) {
    height += content_suggestions::ReducedModuleSpacing();
    height += kMagicStackHeight;
  }

  return height;
}
- (BOOL)isCompactHeight {
  return self.traitCollection.verticalSizeClass ==
         UIUserInterfaceSizeClassCompact;
}

- (CGFloat)logoTopPaddingForCurrentOrientation {
  if ([self isCompactHeight]) {
    return kLandscapeLogoTopMargin;
  }
  return content_suggestions::LogoTopPadding(_logoState, self.traitCollection);
}

- (CGFloat)centeredFakeOmniboxTop {
  CGFloat safeAreaTop = self.view.safeAreaInsets.top;
  CGFloat logoHeight =
      content_suggestions::DoodleHeight(_logoState, self.traitCollection);
  CGFloat logoTopMargin = [self logoTopPaddingForCurrentOrientation];
  return safeAreaTop + logoTopMargin + logoHeight +
         content_suggestions::LogoToFakeboxPadding(_logoState,
                                                   self.traitCollection);
}

#pragma mark - SearchEngineLogoConsumer

- (void)searchEngineLogoStateDidChange:(SearchEngineLogoState)logoState {
  _logoState = logoState;
  [self updateLogoConstraints];
  _fakeLocationBarTopConstraint.constant = [self centeredFakeOmniboxTop];
  if (_bottomSheetViewController) {
    [_bottomSheetViewController
        updateBottomSheetPositionAnimated:self.viewDidAppear];
  }
}

#pragma mark - UserAccountImageUpdateDelegate

- (void)setSignedOutAccountImage {
  _avatarImage = nil;
  _avatarName = nil;
  _avatarEmail = nil;
  _avatarImageLoaded = YES;
  _accountErrorBadgeUpdated = NO;
  _hasAccountError = NO;
  _accountErrorName = nil;
  _accountErrorEmail = nil;
  if (_identityDiscButton) {
    [_identityDiscButton setSignedOutAccountImage];
  }
}

- (void)updateAccountWithName:(NSString*)name
                        email:(NSString*)email
                  avatarImage:(UIImage*)avatarImage
                    hasAITier:(BOOL)hasAITier {
  _avatarImage = avatarImage;
  _hasAITier = hasAITier;
  _avatarName = name;
  _avatarEmail = email;
  _avatarImageLoaded = YES;
  if (_identityDiscButton) {
    [_identityDiscButton updateAccountWithName:name
                                         email:email
                                   avatarImage:avatarImage
                                     hasAITier:hasAITier];
  }
}

#pragma mark - Actions

- (void)customizationMenuButtonTapped:(UIButton*)sender {
  if (self.useNewBadgeForCustomizationMenu && _customizationNewFeatureBadge) {
    _useNewBadgeForCustomizationMenu = NO;
    NewFeatureBadgeView* badge = _customizationNewFeatureBadge;
    [UIView animateWithDuration:kMaterialDuration1
                     animations:^{
                       badge.alpha = 0;
                     }];
  }
  [self.headerCommandsHandler customizationMenuWasTapped:sender];
}

- (void)identityDiscButtonTapped:(UIButton*)sender {
  [self.headerCommandsHandler identityDiscWasTapped:sender];
}

#pragma mark - NewTabPageHeaderConsumer

- (void)setVoiceSearchIsEnabled:(BOOL)voiceSearchIsEnabled {
  if (_voiceSearchIsEnabled == voiceSearchIsEnabled) {
    return;
  }
  _voiceSearchIsEnabled = voiceSearchIsEnabled;
  [self updateActionButtons];
}

- (void)setDefaultSearchEngineName:(NSString*)dseName {
  if ([_defaultSearchEngineName isEqualToString:dseName]) {
    return;
  }
  _defaultSearchEngineName = [dseName copy];
  _isGoogleDefaultSearchEngine =
      [_defaultSearchEngineName isEqualToString:@"Google"];
  [self updateHintLabel];
  [self updateActionButtons];
}

- (void)setDefaultSearchEngineImage:(UIImage*)image {
  _dseLogo = image;
  [self updateLeadingView];
}

// Whether the quick actions button row is visible.
- (BOOL)quickActionsVisible {
  return _isAIMAllowed && AreNTPQuickActionsEnabled();
}

- (void)setAIMAllowed:(BOOL)allowed {
  if (_isAIMAllowed == allowed) {
    return;
  }
  _isAIMAllowed = allowed;
  if (_quickActionsViewController) {
    BOOL isVisible = self.quickActionsVisible;
    _quickActionsViewController.view.hidden = !isVisible;

    if (_mvtTopConstraint) {
      _mvtTopConstraint.active = NO;

      UIView* anchorView =
          isVisible ? _quickActionsViewController.view : _fakeLocationBar;
      CGFloat constant =
          content_suggestions::MostVisitedTopPadding(self.traitCollection);

      _mvtTopConstraint = [_mostVisitedContainerView.topAnchor
          constraintEqualToAnchor:anchorView.bottomAnchor
                         constant:constant];
      _mvtTopConstraint.active = YES;
    }

    if ([self isIPadRegularLayout]) {
      [self updateMagicStackConstraints];
    }

    [self.view layoutIfNeeded];
  }
  [self updateLeadingView];
  [self updateActionButtons];
}

- (void)setAIMImageGenerationAllowed:(BOOL)imageGenerationAllowed
                 attachImagesAllowed:(BOOL)attachmentsAllowed {
  CHECK(AreAimMerchandisingQuickActionsEnabled());
  if (imageGenerationAllowed == _aimImageGenerationAllowed &&
      attachmentsAllowed == _aimAttachImagesAllowed) {
    return;
  }
  _aimImageGenerationAllowed = imageGenerationAllowed;
  _aimAttachImagesAllowed = attachmentsAllowed;
  [_quickActionsViewController
      setAIMImageGenerationAllowed:imageGenerationAllowed
               attachImagesAllowed:attachmentsAllowed];
}

- (void)setAIMTitle:(NSString*)title
                  icon:(UIImage*)icon
    accessibilityLabel:(NSString*)accessibilityLabel {
  _aimTitle = [title copy];
  _aimIcon = icon;
  _aimAccessibilityLabel = [accessibilityLabel copy];
  [_quickActionsViewController setAIMTitle:_aimTitle
                                      icon:_aimIcon
                        accessibilityLabel:_aimAccessibilityLabel];
}

- (void)setFuseboxEligible:(BOOL)eligible {
  if (_fuseboxEligible == eligible) {
    return;
  }
  _fuseboxEligible = eligible;
  [self updateLeadingView];
  [self updateActionButtons];
}

- (void)setOmniboxInBottomPosition:(BOOL)isBottomOmnibox {
  if (_isBottomOmnibox == isBottomOmnibox) {
    return;
  }
  _isBottomOmnibox = isBottomOmnibox;
  [_bottomSheetViewController setOmniboxInBottomPosition:isBottomOmnibox];
  if (self.isViewLoaded) {
    [_bottomSheetViewController updateBottomSheetPositionAnimated:YES];
    [self.view setNeedsLayout];
  }
}

- (void)updateADPBadgeWithErrorFound:(BOOL)hasAccountError
                                name:(NSString*)name
                               email:(NSString*)email {
  _hasAccountError = hasAccountError;
  _accountErrorName = name;
  _accountErrorEmail = email;
  _accountErrorBadgeUpdated = YES;
  if (_identityDiscButton) {
    [_identityDiscButton updateADPBadgeWithErrorFound:hasAccountError
                                                 name:name
                                                email:email];
  }
}

#pragma mark - Private Fakebox Helpers

- (BOOL)shouldShowPlusButton {
  return IsPlusButtonInFakeboxEnabled() && _isAIMAllowed && _fuseboxEligible;
}

- (CGFloat)fakeLocationBarWidth {
  return content_suggestions::SearchFieldWidth(
      CGRectGetWidth(_centerContentContainerView.bounds), self.traitCollection);
}

- (CGFloat)hintLabelFakeboxLeadingSpace {
  if ([self shouldShowPlusButton]) {
    return kHintLabelFakeboxLeadingSpaceWithPlus;
  }
  return kHintLabelFakeboxLeadingSpaceWithIcon;
}

- (CGFloat)endButtonFakeboxTrailingSpace {
  if (self.useNewBadgeForLensButton && !IsAimEnabledInNtp()) {
    return kEndButtonNormalSizeFakeboxWithBadgeTrailingSpace;
  }
  return kEndButtonFakeboxTrailingSpace;
}

- (NSString*)placeholderText {
  NSString* dseName = _defaultSearchEngineName ?: @"Google";
  if (IsAIOmniboxAskPlaceholderEnabled() && _isGoogleDefaultSearchEngine) {
    return l10n_util::GetNSStringF(IDS_OMNIBOX_EMPTY_ASK_HINT_WITH_DSE_NAME,
                                   dseName.cr_UTF16String);
  } else {
    return l10n_util::GetNSStringF(IDS_OMNIBOX_EMPTY_HINT_WITH_DSE_NAME,
                                   dseName.cr_UTF16String);
  }
}

- (UIView*)createDivider {
  UIView* divider = [[UIView alloc] init];
  divider.translatesAutoresizingMaskIntoConstraints = NO;
  divider.backgroundColor = [UIColor colorNamed:kToolbarButtonColor];
  CGFloat dividerWidth = 1.0 / self.traitCollection.displayScale;
  _dividerWidthConstraint =
      [divider.widthAnchor constraintEqualToConstant:dividerWidth];

  [NSLayoutConstraint activateConstraints:@[
    [divider.heightAnchor constraintEqualToConstant:kIconDividerHeight],
    _dividerWidthConstraint,
  ]];

  return divider;
}

- (void)updateLeadingView {
  if (!self.isViewLoaded) {
    return;
  }
  const BOOL shouldShowPlus = [self shouldShowPlusButton];
  _plusButton.hidden = !shouldShowPlus;
  _logoView.hidden = shouldShowPlus;
  _logoView.image = _dseLogo;
  _hintLabelLeadingConstraint.constant = [self hintLabelFakeboxLeadingSpace];
}

- (void)updateActionButtons {
  if (!self.isViewLoaded) {
    return;
  }
  _voiceSearchButton.enabled = _voiceSearchIsEnabled;
  _voiceSearchButton.isAccessibilityElement = _voiceSearchIsEnabled;

  const BOOL useLens =
      lens_availability::CheckAndLogAvailabilityForLensEntryPoint(
          LensEntrypoint::NewTabPage, _isGoogleDefaultSearchEngine);
  _lensButton.hidden = !useLens;
  _voiceAndLensDivider.hidden = !useLens;

  _buttonStack.directionalLayoutMargins = NSDirectionalEdgeInsetsMake(
      0, 0, 0, [self endButtonFakeboxTrailingSpace]);

  [self updateButtonsForCurrentTraitCollection];
  [self maybeNotifyLensBadgeDisplayed];
}

- (void)updateHintLabel {
  if (!self.isViewLoaded) {
    return;
  }
  NSString* placeholder = [self placeholderText];
  _hintLabel.text = placeholder;
  _fakeLocationBar.accessibilityLabel = placeholder;
}

- (void)updateButtonsForCurrentTraitCollection {
  const BOOL forceDisableColors = IsAimEnabledInNtp();
  const BOOL darkUIStyle =
      self.traitCollection.userInterfaceStyle == UIUserInterfaceStyleDark;
  const BOOL ntpHasCustomBackground =
      [self.traitCollection boolForNewTabPageImageBackgroundTrait] ||
      [self.traitCollection objectForNewTabPageTrait];
  const BOOL useColorIcon =
      !darkUIStyle && !forceDisableColors && !ntpHasCustomBackground;

  content_suggestions::ConfigureVoiceSearchButton(_voiceSearchButton,
                                                  useColorIcon);
  _voiceSearchButton.accessibilityIdentifier =
      kNTPVoiceSearchButtonAccessibilityIdentifier;
  if (_lensButton) {
    UIColor* newBadgeColor =
        [self.traitCollection boolForNewTabPageImageBackgroundTrait]
            ? nil
            : [self.traitCollection objectForNewTabPageTrait].tintColor;
    content_suggestions::ConfigureLensButtonAppearance(
        _lensButton, self.useNewBadgeForLensButton, useColorIcon,
        newBadgeColor);
    _lensButton.accessibilityIdentifier = kNTPLensButtonAccessibilityIdentifier;
    if (self.useNewBadgeForLensButton) {
      content_suggestions::ConfigureLensButtonWithNewBadgeAlpha(
          _lensButton, _lensButtonWithNewBadgeTapped ? 0 : 1);
    }
  }
}

// Applies `_plusButtonMenu` to `_plusButton` when loaded and non-empty, and
// toggles its `UIControlEventTouchUpInside` fallback target accordingly.
- (void)applyPlusButtonMenu {
  if (!_plusButton) {
    return;
  }
  UIMenu* activeMenu =
      _plusButtonMenu.children.count > 0 ? _plusButtonMenu : nil;
  _plusButton.menu = activeMenu;
  _plusButton.showsMenuAsPrimaryAction = (activeMenu != nil);
  if (activeMenu) {
    _plusButton.preferredMenuElementOrder =
        UIContextMenuConfigurationElementOrderFixed;
    [_plusButton removeTarget:self
                       action:@selector(openMultimodalActionsMenu:)
             forControlEvents:UIControlEventTouchUpInside];
  } else {
    [_plusButton addTarget:self
                    action:@selector(openMultimodalActionsMenu:)
          forControlEvents:UIControlEventTouchUpInside];
  }
}

- (void)openMultimodalActionsMenu:(id)sender {
  [self.NTPShortcutsHandler openMultimodalActionsMenu];
}

- (void)didOpenContextualMultimodalActionsMenu {
  [self.NTPShortcutsHandler didOpenContextualMultimodalActionsMenu];
}

- (void)loadVoiceSearch:(id)sender {
  [self.NTPShortcutsHandler preloadVoiceSearch];
  [self.NTPShortcutsHandler loadVoiceSearchFromView:_voiceSearchButton];
}

- (void)preloadVoiceSearch:(id)sender {
  [self.NTPShortcutsHandler preloadVoiceSearch];
}

- (void)openLensViewFinder {
  [self.NTPShortcutsHandler openLensViewFinder];
}

- (void)lensButtonWithNewBadgeTapped:(id)sender {
  if (self.useNewBadgeForLensButton && !_lensButtonWithNewBadgeTapped) {
    _lensButtonWithNewBadgeTapped = YES;
    ExtendedTouchTargetButton* lensButton = _lensButton;
    [UIView
        animateWithDuration:kMaterialDuration1
                 animations:^{
                   content_suggestions::ConfigureLensButtonWithNewBadgeAlpha(
                       lensButton, 0);
                 }];
  }
}

@end
