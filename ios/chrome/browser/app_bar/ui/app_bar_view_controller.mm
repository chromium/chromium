// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/app_bar/ui/app_bar_view_controller.h"

#import <CoreGraphics/CoreGraphics.h>
#import <QuartzCore/QuartzCore.h>

#import <algorithm>
#import <optional>

#import "base/ios/block_types.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/notreached.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_assistant_button_symbol.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_background_view.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_constants.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_iph_background_view.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_mutator.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_view.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_animator.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intents/model/intents_donation_helper.h"
#import "ios/chrome/browser/ntp/shared/metrics/home_metrics.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/public/commands/actor_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_grid_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/disabled_buttons_tap_gesture_recognizer.h"
#import "ios/chrome/browser/shared/ui/util/layout_constants.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/common/ui/util/dynamic_type_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

// The font size for the tab count label.
constexpr CGFloat kTabGridFontSize = 11;
// The size of the button images.
constexpr CGFloat kButtonImageSize = 23;
constexpr CGFloat kFiveButtonAppBarButtonImageSize = 24;
// The padding between the image and the text in the buttons.
constexpr CGFloat kButtonImagePadding = 3;
// The shadow radius for the buttons.
constexpr CGFloat kButtonShadowRadius = 3;
// The shadow opacity for the buttons.
constexpr CGFloat kButtonShadowOpacity = 0.2;
// The shadow offset for the buttons.
constexpr CGFloat kButtonShadowOffset = 1;
// The duration of animations in the App Bar.
constexpr CGFloat kAppBarAnimationDuration = 0.25;
// The progress value at which the buttons should be completely faded out
// during the fullscreen transition with Glass Toolbar.
constexpr CGFloat kButtonsFadeEndProgress = 0.5;
// The distance the buttons should appear to move down during the fullscreen
// transition with Glass Toolbar.
constexpr CGFloat kButtonsFullscreenMoveDistance = 8;
// Offset of the tab count label in the tab grid button tab group state.
constexpr CGFloat kTabGroupLabelOffset = 3;

// The size of the assistant button highlight.
constexpr CGFloat kAssistantHighlightWidth = 44;
constexpr CGFloat kAssistantHighlightHeight = 30;
// The animation configuration for the assistant button highlight.
constexpr CGFloat kAssistantHighlightDuration = 0.2;

// The spacing inside the stack view.
constexpr CGFloat kStackViewSpacing = 4;
// The horizontal margins of the stack view.
constexpr CGFloat kStackViewHorizontalMargin = 8;
constexpr CGFloat kFiveButtonStackViewLandscapeHorizontalMargin = 4;
// The vertical offset of the stack view in portrait.
constexpr CGFloat kStackViewPortraitVerticalOffset = 2;
// Bottom inset reserved for the iOS Home Indicator (5 pt height + 8 pt bottom
// margin) in the five-button portrait layout so icons sit equidistant from the
// top of the App Bar and the Home Indicator.
constexpr CGFloat kFiveButtonHomeIndicatorBottomInset = 13;

// The inner padding of the buttons.
constexpr CGFloat kButtonHorizontalPadding = 4;
constexpr CGFloat kButtonVerticalPadding = 12;

// Duration of the IPH show/hide animation.
constexpr CGFloat kIPHAnimationDuration = 0.3;

// Background opacity for the open new tab button circle in light and dark
// modes.
constexpr CGFloat kOpenNewTabButtonBackgroundLightAlpha = 0.07;
constexpr CGFloat kOpenNewTabButtonBackgroundDarkAlpha = 0.25;

// Size, Tab Groups corner radius, and page-transition animation duration for
// the five-button New Tab button background.
constexpr CGFloat kOpenNewTabBackgroundSize = 36;
constexpr CGFloat kOpenNewTabTabGroupsCornerRadius = 10;
constexpr NSTimeInterval kOpenNewTabBackgroundAnimationDuration = 0.15;

// Visual appearance states for the New Tab button.
enum class OpenNewTabButtonAppearance {
  // Browsing state: translucent dark circle behind the standard `+` symbol.
  kBrowsing,
  // Regular Tab Grid state: blue circle with a black `+` symbol.
  kTabGridRegular,
  // Incognito Tab Grid state: white circle with a black `+` symbol.
  kTabGridIncognito,
  // Tab Groups page state: blue rounded square with a black `+` symbol.
  kTabGridTabGroups,
};

// Returns the background color for the New Tab button in `appearance`.
UIColor* OpenNewTabBackgroundColor(OpenNewTabButtonAppearance appearance) {
  switch (appearance) {
    case OpenNewTabButtonAppearance::kBrowsing:
      return [UIColor
          colorWithDynamicProvider:^UIColor*(UITraitCollection* traits) {
            CGFloat alpha =
                traits.userInterfaceStyle == UIUserInterfaceStyleDark
                    ? kOpenNewTabButtonBackgroundDarkAlpha
                    : kOpenNewTabButtonBackgroundLightAlpha;
            return [UIColor.blackColor colorWithAlphaComponent:alpha];
          }];
    case OpenNewTabButtonAppearance::kTabGridRegular:
    case OpenNewTabButtonAppearance::kTabGridTabGroups:
      return [UIColor colorNamed:kStaticBlue400Color];
    case OpenNewTabButtonAppearance::kTabGridIncognito:
      return UIColor.whiteColor;
  }
  NOTREACHED();
}

// Returns true if `appearance` represents an opaque Tab Grid state.
bool IsTabGridAppearance(std::optional<OpenNewTabButtonAppearance> appearance) {
  if (!appearance.has_value()) {
    return false;
  }
  switch (appearance.value()) {
    case OpenNewTabButtonAppearance::kBrowsing:
      return false;
    case OpenNewTabButtonAppearance::kTabGridRegular:
    case OpenNewTabButtonAppearance::kTabGridIncognito:
    case OpenNewTabButtonAppearance::kTabGridTabGroups:
      return true;
  }
  NOTREACHED();
}

// Returns the color to be used as foreground color for the buttons.
UIColor* ButtonsForegroundColor() {
  return IsLightAppBarEnabled() ? [UIColor colorNamed:kGrey900Color]
                                : UIColor.whiteColor;
}

// Returns the inverted foreground color for the buttons.
UIColor* InvertedButtonsForegroundColor() {
  return IsLightAppBarEnabled() ? [UIColor colorNamed:kGrey50Color]
                                : UIColor.blackColor;
}

// Returns the configuration for all the symbols.
UIImageSymbolConfiguration* AppBarSymbolConfiguration() {
  if (IsFiveButtonAppBarLayoutEnabled()) {
    return [UIImageSymbolConfiguration
        configurationWithPointSize:kFiveButtonAppBarButtonImageSize
                            weight:UIImageSymbolWeightMedium
                             scale:UIImageSymbolScaleMedium];
  }
  return [UIImageSymbolConfiguration
      configurationWithPointSize:kButtonImageSize
                          weight:UIImageSymbolWeightSemibold
                           scale:UIImageSymbolScaleMedium];
}

// Returns a symbol with the common configuration.
UIImage* AppBarSymbol(Symbol symbol) {
  return SymbolWithConfiguration(symbol, AppBarSymbolConfiguration());
}

// Returns the font size for the buttons.
UIFont* ButtonFontSize(UITraitCollection* traitCollection) {
  UIContentSizeCategory category = ContentSizeCategoryWithMaxCategory(
      traitCollection.preferredContentSizeCategory,
      UIContentSizeCategoryExtraExtraLarge);
  UITraitCollection* cappedTraits = [UITraitCollection
      traitCollectionWithPreferredContentSizeCategory:category];
  UIFontDescriptor* descriptor = [UIFontDescriptor
      preferredFontDescriptorWithTextStyle:UIFontTextStyleCaption2
             compatibleWithTraitCollection:cappedTraits];
  return [UIFont systemFontOfSize:descriptor.pointSize
                           weight:UIFontWeightMedium];
}

// Returns the alpha for the button based on its enabled and highlighted state.
CGFloat ButtonHighlightAlpha(UIButton* button) {
  BOOL useEnabledColor = button.enabled && !button.isHighlighted;
  return useEnabledColor ? 1.0 : 0.5;
}

// Returns the background color of the assistant button highlight.
UIColor* AssistantHighlightBackgroundColor() {
  UIColor* color = IsLightAppBarEnabled()
                       ? [UIColor colorNamed:kSolidBlackColor]
                       : UIColor.whiteColor;
  return [color colorWithAlphaComponent:0.15];
}

// Returns `avatar` cropped into a circle of `kButtonImageSize` and centered on
// a transparent canvas matching `reference_size` so its label aligns with SF
// Symbol buttons.
UIImage* CircularAvatarImageMatchingSize(UIImage* avatar,
                                         CGSize reference_size) {
  UIImage* circular_avatar = CircularImageFromImage(avatar, kButtonImageSize);
  CGFloat circular_avatar_height = circular_avatar.size.height;
  CGFloat circular_avatar_width = circular_avatar.size.width;

  CGSize canvas_size =
      CGSizeMake(std::max(reference_size.width, circular_avatar_height),
                 std::max(reference_size.height, circular_avatar_height));
  UIGraphicsImageRendererFormat* format =
      [UIGraphicsImageRendererFormat preferredFormat];
  format.opaque = NO;
  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:canvas_size format:format];
  UIImage* image =
      [renderer imageWithActions:^(UIGraphicsImageRendererContext* context) {
        CGFloat origin_x = (canvas_size.width - circular_avatar_width) / 2.0;
        CGFloat origin_y = (canvas_size.height - circular_avatar_height) / 2.0;
        [circular_avatar
            drawInRect:CGRectMake(origin_x, origin_y, circular_avatar_width,
                                  circular_avatar_height)];
      }];
  return [image imageWithRenderingMode:UIImageRenderingModeAlwaysOriginal];
}

}  // namespace

@interface AppBarViewController () <AppBarViewDelegate,
                                    SceneLayoutStateObserver,
                                    UIContextMenuInteractionDelegate>
@end

@implementation AppBarViewController {
  UIButton* _assistantButton;
  UIButton* _openNewTabButton;
  UIButton* _tabGridButton;
  UIButton* _backButton;
  UIButton* _forwardButton;
  UIImageView* _tabGridSymbolView;
  UILabel* _tabCountLabel;
  NSUInteger _tabCount;
  // Whether the Tab Grid is currently visible.
  BOOL _isTabGridVisible;
  // Whether the NTP is currently visible.
  BOOL _isNtpVisible;
  // Whether the NTP is showing the Start Surface.
  BOOL _isStartSurface;
  // Whether the tab groups page in the tab grid is currently visible.
  BOOL _isTabGroupsPageVisible;
  // Whether a tab group is currently being shown in the tab grid.
  BOOL _isTabGroupVisible;
  // Whether the current tab is in a tab group.
  BOOL _inTabGroup;
  // Whether forward/backward navigations are currently allowed.
  BOOL _canNavigateBack;
  BOOL _canNavigateForward;
  // Whether the active tab is currently controlled by the actor.
  BOOL _actorControlled;
  // Tap recognizer for disabled back/forward buttons while actor-controlled.
  DisabledButtonsTapGestureRecognizer* _disabledNavigationTapRecognizer;
  // Context menus for the App Bar buttons.
  UIMenu* _backButtonMenu;
  UIMenu* _forwardButtonMenu;
  UIMenu* _assistantButtonMenu;
  UIMenu* _openNewTabButtonMenu;
  UIMenu* _tabGridButtonMenu;
  // The positioning constraints for the tab count label in the normal tab grid
  // button state.
  NSArray<NSLayoutConstraint*>* _tabGridButtonNormalStateConstraints;
  // The positioning constraints for the tab count label in the tab group tab
  // grid button state.
  NSArray<NSLayoutConstraint*>* _tabGridButtonTabGroupStateConstraints;
  // Cached state for the assistant button.
  AppBarAssistantButtonState _assistantButtonState;
  // Whether the assistant button is highlighted.
  BOOL _assistantButtonHighlighted;
  // Cached avatar for the assistant button.
  UIImage* _assistantButtonAvatar;
  // The highlight view for the assistant button.
  UIView* _assistantHighlightView;
  // Constraints for the assistant highlight view.
  NSArray<NSLayoutConstraint*>* _assistantHighlightConstraints;
  // Container holding `_openNewTabBackgroundView` behind `_openNewTabButton`.
  UIView* _openNewTabButtonContainer;
  // Background circle or rounded square behind the New Tab symbol.
  UIView* _openNewTabBackgroundView;
  // Last applied visual appearance for the New Tab button.
  std::optional<OpenNewTabButtonAppearance> _openNewTabButtonAppearance;
  // The background view.
  AppBarBackgroundView* _backgroundView;
  // Whether the app bar is in incognito mode.
  BOOL _incognito;
  // Whether the buttons are enabled.
  BOOL _buttonsEnabled;
  // Whether the assistant button is enabled.
  BOOL _assistantButtonEnabled;
  // Whether the user is signed in.
  BOOL _signedIn;
  // Container view for the Tab Grid button's custom preview.
  UIView* _tabGridContentView;
  // The fullscreen progress.
  CGFloat _fullscreenProgress;
  // Background view for the IPH.
  AppBarIPHBackgroundView* _IPHBackgroundView;
  // Whether the App Bar content is rotated.
  BOOL _isRotated;
  // The current rotation angle.
  CGFloat _angle;
  // Constraints to make buttons square in landscape so that long press
  // animation does not leak beyond bounds of app bar.
  NSArray<NSLayoutConstraint*>* _buttonWidthConstraints;
  // Container view for buttons that clips contents to the top of the app bar.
  UIView* _buttonsContainerView;
  // Stack view for buttons.
  UIStackView* _stackView;
  // Constraint for height of the app bar view.
  NSLayoutConstraint* _heightConstraint;
  // Constraints for vertical positioning of the stack view.
  NSLayoutConstraint* _stackViewBottomConstraint;
  NSLayoutConstraint* _stackViewLeadingConstraint;
  NSLayoutConstraint* _stackViewTrailingConstraint;
  // Spacers to for button layout in landscape.
  UIView* _leadingSpacer;
  UIView* _trailingSpacer;
  // The bounds size during the last layout pass.
  CGSize _lastLayoutBoundsSize;
  // The preferred content size category during the last layout pass.
  UIContentSizeCategory _lastContentSizeCategory;
  // Whether the Gemini floaty is currently active/invoked.
  BOOL _geminiFloatyInvoked;
}

- (void)setLayoutState:(SceneLayoutState*)layoutState {
  if (_layoutState == layoutState) {
    return;
  }
  [_layoutState removeObserver:self];
  _layoutState = layoutState;
  [_layoutState addObserver:self];
  _geminiFloatyInvoked = layoutState ? layoutState.geminiFloatyInvoked : NO;
}

#pragma mark - SceneLayoutStateObserver

- (void)layoutState:(SceneLayoutState*)layoutState
    didChangeAppBarPosition:(AppBarPosition)appBarPosition {
  if (IsGlassToolbarEnabled()) {
    [self
        updateButtonsVerticalPositionForFullscreenProgress:_fullscreenProgress];
  }
  [self updateTabSwitcherGuide];
  [self updateAssistantButtonGuide];
  if (appBarPosition != AppBarPosition::kBottom) {
    _backgroundView.cornerRadius = kAppBarCornerRadius;
  }
}

- (void)layoutState:(SceneLayoutState*)layoutState
    didChangeAssistantContainerInvoked:(BOOL)assistantContainerInvoked {
  // Synchronize titles (which may set them to nil when labels are hidden).
  // This replicates the behavior previously handled by
  // didChangeGeminiFloatyInvoked:.
  [self updateAssistantButtonTitleIfNeeded];
  [self updateOpenNewTabButtonTitleIfNeeded];
  [self updateTabGridButtonTitleIfNeeded];

  // Trigger configurations update for all buttons so that vertical insets
  // recalculate.
  [_assistantButton setNeedsUpdateConfiguration];
  [_openNewTabButton setNeedsUpdateConfiguration];
  [_tabGridButton setNeedsUpdateConfiguration];

  __weak __typeof(self) weakSelf = self;
  [UIView animateWithDuration:kAppBarAnimationDuration
                   animations:^{
                     [weakSelf updateHeightConstraintForCurrentOrientation];
                   }];
}

- (void)layoutState:(SceneLayoutState*)layoutState
    didChangeGeminiFloatyInvoked:(BOOL)geminiFloatyInvoked {
  if (_geminiFloatyInvoked == geminiFloatyInvoked) {
    return;
  }
  _geminiFloatyInvoked = geminiFloatyInvoked;

  // Trigger configurations update for all buttons.
  [_assistantButton setNeedsUpdateConfiguration];
  [_openNewTabButton setNeedsUpdateConfiguration];
  [_tabGridButton setNeedsUpdateConfiguration];

  // Update button titles if they need to be restored.
  [self updateAssistantButtonTitleIfNeeded];
  [self updateTabGridButtonTitleIfNeeded];
  [self updateOpenNewTabButtonTitleIfNeeded];

  // Update height constraint smoothly.
  __weak __typeof(self) weakSelf = self;
  [UIView animateWithDuration:kAppBarAnimationDuration
                   animations:^{
                     [weakSelf updateHeightConstraintForCurrentOrientation];
                   }];
}

#pragma mark - Public

- (void)updateForAngle:(CGFloat)angle {
  [self loadViewIfNeeded];

  if (_angle == angle) {
    return;
  }
  BOOL isInitialAngle = (_angle == CGFLOAT_MAX);
  _angle = angle;

  _isRotated = (angle != 0);

  CGAffineTransform transform = CGAffineTransformMakeRotation(angle);
  _assistantButton.transform = transform;
  if (_openNewTabButtonContainer) {
    _openNewTabButtonContainer.transform = transform;
  } else {
    _openNewTabButton.transform = transform;
  }
  _tabGridButton.transform = transform;
  if (IsFiveButtonAppBarLayoutEnabled()) {
    _backButton.transform = transform;
    _forwardButton.transform = transform;
  }

  if (_isRotated) {
    _stackView.transform = CGAffineTransformIdentity;
    _stackView.alpha = 1.0;
    _stackView.distribution = UIStackViewDistributionEqualSpacing;
    if (IsFiveButtonAppBarLayoutEnabled()) {
      _stackView.alignment = UIStackViewAlignmentCenter;
    }
    [NSLayoutConstraint activateConstraints:_buttonWidthConstraints];
    _leadingSpacer.hidden = NO;
    _trailingSpacer.hidden = NO;
    _heightConstraint.constant = AppBarHeightLandscape();
    _stackViewBottomConstraint.constant = 0;
    if (IsFiveButtonAppBarLayoutEnabled()) {
      _stackViewLeadingConstraint.constant =
          kFiveButtonStackViewLandscapeHorizontalMargin;
      _stackViewTrailingConstraint.constant =
          -kFiveButtonStackViewLandscapeHorizontalMargin;
    } else {
      _stackViewLeadingConstraint.constant = 0;
      _stackViewTrailingConstraint.constant = 0;
    }
  } else {
    _stackView.distribution = UIStackViewDistributionFillEqually;
    if (IsFiveButtonAppBarLayoutEnabled()) {
      _stackView.alignment = UIStackViewAlignmentFill;
    }
    [NSLayoutConstraint deactivateConstraints:_buttonWidthConstraints];
    _leadingSpacer.hidden = YES;
    _trailingSpacer.hidden = YES;
    _heightConstraint.constant = [self currentAppBarHeightPortrait];
    _stackViewBottomConstraint.constant =
        IsFiveButtonAppBarLayoutEnabled() ? -kFiveButtonHomeIndicatorBottomInset
                                          : 0;
    _stackViewLeadingConstraint.constant = kStackViewHorizontalMargin;
    _stackViewTrailingConstraint.constant = -kStackViewHorizontalMargin;
    if (IsGlassToolbarEnabled()) {
      [self updateButtonsVerticalPositionForFullscreenProgress:
                _fullscreenProgress];
    }
  }

  [self updateAssistantButtonTitleIfNeeded];
  [self updateTabGridButtonTitleIfNeeded];
  [self updateOpenNewTabButtonTitleIfNeeded];

  [self setNeedsUpdateConfiguration:_assistantButton animationDuration:0];
  [self setNeedsUpdateConfiguration:_openNewTabButton animationDuration:0];
  [self setNeedsUpdateConfiguration:_tabGridButton animationDuration:0];
  if (IsFiveButtonAppBarLayoutEnabled()) {
    [self setNeedsUpdateConfiguration:_backButton animationDuration:0];
    [self setNeedsUpdateConfiguration:_forwardButton animationDuration:0];
  }

  [self.view setNeedsLayout];
  // The initial angle is applied when the App Bar is first attached to the
  // window during cold start, where a synchronous (potentially window-wide)
  // layout is costly and has nothing to animate, so it is deferred to the next
  // layout pass. Later angle changes (e.g. rotation) lay out immediately so the
  // constraint changes animate with the transition.
  if (!isInitialAngle) {
    [self.view layoutIfNeeded];
  }
}

- (void)updateCornerRadius:(CGFloat)cornerRadius {
  if (self.layoutState.appBarPosition != AppBarPosition::kBottom) {
    _backgroundView.cornerRadius = kAppBarCornerRadius;
    return;
  }
  _backgroundView.cornerRadius = cornerRadius;
}

- (void)showIPHBackgroundWithCentering:(BOOL)centered {
  if (!_IPHBackgroundView) {
    _IPHBackgroundView = [[AppBarIPHBackgroundView alloc] init];
    _IPHBackgroundView.translatesAutoresizingMaskIntoConstraints = NO;
    _IPHBackgroundView.alpha = 0;
    [_backgroundView insertSubview:_IPHBackgroundView atIndex:0];

    AddSameConstraints(_backgroundView, _IPHBackgroundView);
  }

  _IPHBackgroundView.centered = centered;

  UIView* background = _IPHBackgroundView;

  [UIView animateWithDuration:kIPHAnimationDuration
                   animations:^{
                     background.alpha = 1.0;
                   }];
}

- (void)hideIPHBackground {
  UIView* background = _IPHBackgroundView;
  [UIView animateWithDuration:kIPHAnimationDuration
                   animations:^{
                     background.alpha = 0.0;
                   }];
}

#pragma mark - UIViewController

- (void)loadView {
  AppBarView* view = [[AppBarView alloc] init];
  view.delegate = self;
  self.view = view;
}

- (void)viewDidLoad {
  [super viewDidLoad];

  _angle = CGFLOAT_MAX;
  _backgroundView = [[AppBarBackgroundView alloc] init];
  _backgroundView.translatesAutoresizingMaskIntoConstraints = NO;
  _backgroundView.incognito = _incognito;
  [self.view insertSubview:_backgroundView atIndex:0];

  _buttonsEnabled = YES;
  _assistantButtonEnabled = YES;
  _fullscreenProgress = 1;

  _assistantButton = [self createAssistantButton];
  _openNewTabButton = [self createOpenNewTabButton];
  _tabGridButton = [self createTabGridButton];
  if (IsFiveButtonAppBarLayoutEnabled()) {
    [self setUpOpenNewTabButtonContainer];
    _backButton = [self createBackButton];
    _forwardButton = [self createForwardButton];
    [self updateNavigationButtons];
    [self updateNavigationButtonsAccessibilityHints];
  }
  [self updateTabGridButtonForTabGridVisibility];
  [self updateNewTabButtonAccessibilityLabel];
  [self updateNewTabButtonAccessibilityHint];
  [self updateTabSwitcherGuide];

  // When rotated in landscape, add spacers at the beginning and end of the
  // stack view so that the buttons width match the "height" of the stack view,
  // thus not leaking outside of the stack view's frame during the long press
  // animation. Locking spacer widths to zero prevents their default hugging
  // priority from colliding with equal-spacing constraints when in RTL.
  _leadingSpacer = [[UIView alloc] init];
  _trailingSpacer = [[UIView alloc] init];
  _leadingSpacer.translatesAutoresizingMaskIntoConstraints = NO;
  _trailingSpacer.translatesAutoresizingMaskIntoConstraints = NO;
  [NSLayoutConstraint activateConstraints:@[
    [_leadingSpacer.widthAnchor constraintEqualToConstant:0],
    [_trailingSpacer.widthAnchor constraintEqualToConstant:0],
  ]];
  _leadingSpacer.hidden = YES;
  _trailingSpacer.hidden = YES;

  if (IsFiveButtonAppBarLayoutEnabled()) {
    _stackView = [[UIStackView alloc] initWithArrangedSubviews:@[
      _leadingSpacer, _backButton, _forwardButton, _openNewTabButtonContainer,
      _tabGridButton, _assistantButton, _trailingSpacer
    ]];
  } else {
    _stackView = [[UIStackView alloc] initWithArrangedSubviews:@[
      _leadingSpacer, _assistantButton, _openNewTabButton, _tabGridButton,
      _trailingSpacer
    ]];
  }
  if (IsActorEnabled() && _backButton && _forwardButton) {
    _disabledNavigationTapRecognizer =
        [[DisabledButtonsTapGestureRecognizer alloc]
            initWithTarget:self
                    action:@selector(didTapDisabledNavigationButton)
                   buttons:@[ _backButton, _forwardButton ]];
    _disabledNavigationTapRecognizer.enabled = _actorControlled;
    [_stackView addGestureRecognizer:_disabledNavigationTapRecognizer];
  }
  _stackView.translatesAutoresizingMaskIntoConstraints = NO;
  _stackView.distribution = UIStackViewDistributionFillEqually;
  _stackView.spacing = kStackViewSpacing;
  _stackView.tintAdjustmentMode = UIViewTintAdjustmentModeNormal;

  if (IsFiveButtonAppBarLayoutEnabled()) {
    // Allow all buttons to shrink equally in landscape if five full-size
    // buttons do not fit on screen (e.g. when Display Zoom is enabled).
    NSLayoutConstraint* assistantButtonWidthConstraint =
        [_assistantButton.widthAnchor
            constraintEqualToAnchor:_stackView.heightAnchor];
    assistantButtonWidthConstraint.priority = UILayoutPriorityDefaultHigh;
    _buttonWidthConstraints = @[
      assistantButtonWidthConstraint,
      [_openNewTabButtonContainer.widthAnchor
          constraintEqualToAnchor:_assistantButton.widthAnchor],
      [_tabGridButton.widthAnchor
          constraintEqualToAnchor:_assistantButton.widthAnchor],
      [_backButton.widthAnchor
          constraintEqualToAnchor:_assistantButton.widthAnchor],
      [_forwardButton.widthAnchor
          constraintEqualToAnchor:_assistantButton.widthAnchor],
    ];
  } else {
    _buttonWidthConstraints = @[
      [_assistantButton.widthAnchor
          constraintEqualToAnchor:_stackView.heightAnchor],
      [_openNewTabButton.widthAnchor
          constraintEqualToAnchor:_stackView.heightAnchor],
      [_tabGridButton.widthAnchor
          constraintEqualToAnchor:_stackView.heightAnchor],
    ];
  }

  UIView* view = self.view;

  _buttonsContainerView = [[UIView alloc] init];
  _buttonsContainerView.translatesAutoresizingMaskIntoConstraints = NO;
  _buttonsContainerView.clipsToBounds = YES;
  [view addSubview:_buttonsContainerView];
  AddSameConstraints(_buttonsContainerView, view);

  [_buttonsContainerView addSubview:_stackView];

  _stackViewBottomConstraint = [_stackView.bottomAnchor
      constraintEqualToAnchor:_buttonsContainerView.bottomAnchor
                     constant:IsFiveButtonAppBarLayoutEnabled()
                                  ? -kFiveButtonHomeIndicatorBottomInset
                                  : 0];
  _stackViewLeadingConstraint = [_stackView.leadingAnchor
      constraintEqualToAnchor:_buttonsContainerView.leadingAnchor
                     constant:kStackViewHorizontalMargin];
  _stackViewTrailingConstraint = [_stackView.trailingAnchor
      constraintEqualToAnchor:_buttonsContainerView.trailingAnchor
                     constant:-kStackViewHorizontalMargin];

  _heightConstraint = [view.heightAnchor
      constraintEqualToConstant:[self currentAppBarHeightPortrait]];
  [NSLayoutConstraint activateConstraints:@[
    [_backgroundView.leadingAnchor constraintEqualToAnchor:view.leadingAnchor],
    [_backgroundView.trailingAnchor
        constraintEqualToAnchor:view.trailingAnchor],
    [_backgroundView.bottomAnchor constraintEqualToAnchor:view.bottomAnchor],
    // Ensures the background view has enough height to animate the corner
    // radius changes.
    [_backgroundView.topAnchor constraintEqualToAnchor:view.topAnchor
                                              constant:-kAppBarCornerRadiusMax],
    _stackViewLeadingConstraint,
    [_stackView.topAnchor
        constraintEqualToAnchor:_buttonsContainerView.topAnchor],
    _stackViewTrailingConstraint,
    _stackViewBottomConstraint,
    _heightConstraint,
  ]];

  [self registerForTraitChanges:@[ UITraitUserInterfaceStyle.class ]
                     withAction:@selector(updateForUserInterfaceStyle)];

  [self.layoutGuideCenter referenceView:view underName:kAppBarGuide];
  [self updateAssistantButtonGuide];
}

- (void)viewWillLayoutSubviews {
  [super viewWillLayoutSubviews];
  CGSize boundsSize = self.view.bounds.size;
  UIContentSizeCategory contentSizeCategory =
      self.traitCollection.preferredContentSizeCategory;
  if (!CGSizeEqualToSize(boundsSize, _lastLayoutBoundsSize) ||
      ![contentSizeCategory isEqualToString:_lastContentSizeCategory]) {
    _lastLayoutBoundsSize = boundsSize;
    _lastContentSizeCategory = contentSizeCategory;
    [self updateAssistantButtonTitleIfNeeded];
    [self updateTabGridButtonTitleIfNeeded];
    [self updateOpenNewTabButtonTitleIfNeeded];
  }
}

#pragma mark - AppBarConsumer

- (void)updateTabCount:(NSUInteger)count {
  _tabCount = count;
  _tabCountLabel.attributedText = TextForTabCount(count, kTabGridFontSize);
  _tabGridButton.accessibilityValue = [NSString stringWithFormat:@"%lu", count];
}

- (void)setTabGridVisible:(BOOL)tabGridVisible {
  if (_isTabGridVisible == tabGridVisible) {
    return;
  }
  _isTabGridVisible = tabGridVisible;
  [self updateInterfaceStyle];
  _backgroundView.hideColorBackground = tabGridVisible;
  if (IsFiveButtonAppBarLayoutEnabled()) {
    [self updateNavigationButtons];
    [_openNewTabButton setNeedsUpdateConfiguration];
  }
  [self updateTabGridButtonForTabGridVisibility];
  [self updateNewTabButtonForTabGroupsVisibility];
  [self updateNewTabButtonAccessibilityLabel];
  [self updateNewTabButtonAccessibilityHint];
}

- (void)setIncognito:(BOOL)incognito {
  if (_incognito == incognito) {
    return;
  }
  _incognito = incognito;
  [self updateInterfaceStyle];
  _backgroundView.incognito = incognito;
  if (IsFiveButtonAppBarLayoutEnabled()) {
    [_openNewTabButton setNeedsUpdateConfiguration];
  }
  [self updateNewTabButtonAccessibilityLabel];
  [self updateAssistantButton];
}

- (void)setNTPVisible:(BOOL)ntpVisible isStartSurface:(BOOL)isStartSurface {
  _isStartSurface = isStartSurface;
  if (ntpVisible == _isNtpVisible) {
    return;
  }
  _isNtpVisible = ntpVisible;
}

- (void)setInTabGroup:(BOOL)inTabGroup {
  if (_inTabGroup == inTabGroup) {
    return;
  }
  _inTabGroup = inTabGroup;
  [self updateTabGridButtonForTabGridVisibility];
}

- (void)setMenu:(UIMenu*)menu forButtonType:(AppBarButtonType)buttonType {
  switch (buttonType) {
    case AppBarButtonTypeAssistant:
      _assistantButtonMenu = menu;
      return;
    case AppBarButtonTypeNewTab:
      _openNewTabButtonMenu = menu;
      [self updateNewTabButtonForTabGroupsVisibility];
      return;
    case AppBarButtonTypeTabGrid:
      _tabGridButtonMenu = menu;
      return;
    case AppBarButtonTypeBack:
      CHECK(IsFiveButtonAppBarLayoutEnabled(), base::NotFatalUntil::M163);
      _backButtonMenu = menu;
      return;
    case AppBarButtonTypeForward:
      CHECK(IsFiveButtonAppBarLayoutEnabled(), base::NotFatalUntil::M163);
      _forwardButtonMenu = menu;
      return;
  }
  NOTREACHED();
}

- (void)setCanNavigateBack:(BOOL)canNavigateBack
                   forward:(BOOL)canNavigateForward {
  CHECK(IsFiveButtonAppBarLayoutEnabled(), base::NotFatalUntil::M163);
  if (canNavigateBack == _canNavigateBack &&
      canNavigateForward == _canNavigateForward) {
    return;
  }
  _canNavigateBack = canNavigateBack;
  _canNavigateForward = canNavigateForward;
  [self updateNavigationButtons];
}

- (void)setActorControlled:(BOOL)actorControlled {
  if (_actorControlled == actorControlled) {
    return;
  }
  _actorControlled = actorControlled;
  _disabledNavigationTapRecognizer.enabled = _actorControlled;
  [self updateNavigationButtonsAccessibilityHints];
}

- (void)setAssistantButtonState:(AppBarAssistantButtonState)state
                    highlighted:(BOOL)highlighted
                        enabled:(BOOL)enabled
                         avatar:(UIImage*)avatar
                       signedIn:(BOOL)signedIn {
  BOOL imageChanged =
      (_assistantButtonState != state || _assistantButtonAvatar != avatar);

  _assistantButtonState = state;
  _assistantButtonHighlighted = highlighted;
  _assistantButtonEnabled = enabled;
  _assistantButtonAvatar = avatar;
  _signedIn = signedIn;

  if (imageChanged && self.view.window) {
    [UIView transitionWithView:_assistantButton
                      duration:kAppBarAnimationDuration
                       options:UIViewAnimationOptionTransitionCrossDissolve
                    animations:^{
                      [self updateAssistantButton];
                    }
                    completion:nil];
  } else {
    [self updateAssistantButton];
  }
}

- (void)setTabGroupsPageVisible:(BOOL)tabGroupsPageVisible {
  if (tabGroupsPageVisible == _isTabGroupsPageVisible) {
    return;
  }
  _isTabGroupsPageVisible = tabGroupsPageVisible;
  if (IsFiveButtonAppBarLayoutEnabled()) {
    [_openNewTabButton setNeedsUpdateConfiguration];
  }
  [self updateNewTabButtonForTabGroupsVisibility];
  [self updateNewTabButtonAccessibilityLabel];
}

- (void)setTabGroupVisible:(BOOL)tabGroupVisible {
  if (tabGroupVisible == _isTabGroupVisible) {
    return;
  }
  _isTabGroupVisible = tabGroupVisible;
  [self updateNewTabButtonForTabGroupsVisibility];
  [self updateTabGridButtonForTabGridVisibility];
  [self updateNewTabButtonAccessibilityLabel];
}

- (void)setButtonsEnabled:(BOOL)enabled {
  _buttonsEnabled = enabled;
  _openNewTabButton.enabled = enabled;
  _tabGridButton.enabled = enabled;
  [self updateAssistantButton];
  if (IsFiveButtonAppBarLayoutEnabled()) {
    [self updateNavigationButtons];
  }
}

#pragma mark - AppBarViewDelegate

- (void)appBarViewDidMoveToWindow:(AppBarView*)view {
  [self updateTabSwitcherGuide];
  [self updateAssistantButtonGuide];
}

#pragma mark - FullscreenUIElement

- (void)updateForFullscreenProgress:(CGFloat)progress {
  _fullscreenProgress = progress;
}

- (void)animateFullscreenWithAnimator:(FullscreenAnimator*)animator {
}

#pragma mark - FullscreenBrowserAgentObserving

- (void)fullscreenWillUpdateState:(FullscreenBrowserAgent*)agent {
  _fullscreenProgress = agent->bottom_progress();
  if (IsGlassToolbarEnabled()) {
    [self
        updateButtonsVerticalPositionForFullscreenProgress:_fullscreenProgress];
    if (!agent->animation_duration().is_zero()) {
      [self.view layoutIfNeeded];
    }
  }
}

#pragma mark - Private

// Updates the enabled state of the forward and back navigation buttons in the
// toolbar.
- (void)updateNavigationButtons {
  CHECK(IsFiveButtonAppBarLayoutEnabled(), base::NotFatalUntil::M163);
  _backButton.enabled =
      _buttonsEnabled && !_isTabGridVisible && _canNavigateBack;
  _forwardButton.enabled =
      _buttonsEnabled && !_isTabGridVisible && _canNavigateForward;
}

// Updates the vertical position of the buttons according to the fullscreen
// `progress`.
- (void)updateButtonsVerticalPositionForFullscreenProgress:(CGFloat)progress {
  CHECK(IsGlassToolbarEnabled());
  if (self.layoutState.appBarPosition != AppBarPosition::kBottom) {
    _stackView.transform = CGAffineTransformIdentity;
    _stackView.alpha = 1.0;
    return;
  }

  CGFloat totalMove = [self currentAppBarHeightPortrait];
  if (totalMove <= 0) {
    _stackView.transform = CGAffineTransformIdentity;
    _stackView.alpha = 1.0;
    return;
  }

  CGFloat moveProgress = 1.0 - progress;
  CGFloat translationY =
      -moveProgress * (totalMove - kButtonsFullscreenMoveDistance);
  _stackView.transform = CGAffineTransformMakeTranslation(0, translationY);
  _stackView.alpha = std::clamp(
      (progress - kButtonsFadeEndProgress) / (1.0 - kButtonsFadeEndProgress),
      0.0, 1.0);
}

// Updates the height constraint based on the orientation and triggers layout.
- (void)updateHeightConstraintForCurrentOrientation {
  CGFloat targetHeight =
      _isRotated ? AppBarHeightLandscape() : [self currentAppBarHeightPortrait];
  if (_heightConstraint.constant == targetHeight) {
    return;
  }
  _heightConstraint.constant = targetHeight;
  [self.view.superview layoutIfNeeded];
}

// Conditionally registers the Tab Switcher layout guide.
// It should only be registered to the App Bar if the App Bar is visible.
- (void)updateTabSwitcherGuide {
  if (!self.view.window) {
    return;
  }
  if (self.layoutState.appBarPosition == AppBarPosition::kNone) {
    if ([self.layoutGuideCenter referencedViewUnderName:kTabSwitcherGuide] ==
        _tabGridButton) {
      [self.layoutGuideCenter referenceView:nil underName:kTabSwitcherGuide];
    }
  } else {
    [self.layoutGuideCenter referenceView:_tabGridButton
                                underName:kTabSwitcherGuide];
  }
}

// Conditionally registers the Assistant Button layout guide.
// It should only be registered to the App Bar if the App Bar is visible.
- (void)updateAssistantButtonGuide {
  if (!self.view.window) {
    return;
  }
  if (self.layoutState.appBarPosition == AppBarPosition::kNone) {
    if ([self.layoutGuideCenter
            referencedViewUnderName:kAppBarAssistantButtonGuide] ==
        _assistantButton) {
      [self.layoutGuideCenter referenceView:nil
                                  underName:kAppBarAssistantButtonGuide];
    }
  } else {
    [self.layoutGuideCenter referenceView:_assistantButton
                                underName:kAppBarAssistantButtonGuide];
  }
}

// Returns `fullTitle` if it fits within the available width for the
// buttons, or `truncatedTitle` otherwise.
- (NSString*)buttonTitleWithFullTitle:(NSString*)fullTitle
                       truncatedTitle:(NSString*)truncatedTitle {
  if (self.view.bounds.size.width == 0) {
    return fullTitle;
  }
  CGSize size = [fullTitle sizeWithAttributes:@{
    NSFontAttributeName : ButtonFontSize(self.traitCollection)
  }];

  CGFloat availableWidthForButton;
  if (_isRotated) {
    availableWidthForButton = self.view.bounds.size.height;
  } else {
    availableWidthForButton =
        (self.view.bounds.size.width - 2 * kStackViewHorizontalMargin -
         2 * kStackViewSpacing) /
        3.0;
  }

  CGFloat availableWidthForTitle =
      availableWidthForButton - 2 * kButtonHorizontalPadding;

  return (size.width > availableWidthForTitle) ? truncatedTitle : fullTitle;
}

// Returns the title for the assistant button based on current state and size.
- (NSString*)assistantButtonTitleForCurrentState {
  if (_isRotated || [self shouldHideButtonLabels]) {
    return nil;
  }
  switch (_assistantButtonState) {
    case AppBarAssistantButtonState::kAsk:
      return [self
          buttonTitleWithFullTitle:l10n_util::GetNSString(
                                       IDS_IOS_APP_BAR_ASK_GEMINI)
                    truncatedTitle:l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK)];
    case AppBarAssistantButtonState::kAIM:
      return [self
          buttonTitleWithFullTitle:l10n_util::GetNSString(
                                       IDS_IOS_APP_BAR_ASK_GOOGLE)
                    truncatedTitle:l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK)];
    case AppBarAssistantButtonState::kLens:
      return [self
          buttonTitleWithFullTitle:l10n_util::GetNSString(
                                       IDS_IOS_LENS_PRODUCT_NAME)
                    truncatedTitle:l10n_util::GetNSString(
                                       IDS_IOS_LENS_PRODUCT_NAME_TRUNCATED)];
    case AppBarAssistantButtonState::kAccount:
      return (_signedIn || _incognito)
                 ? l10n_util::GetNSString(IDS_IOS_APP_BAR_ACCOUNT)
                 : l10n_util::GetNSString(IDS_IOS_APP_BAR_SIGN_IN);
  }
}

// Updates the assistant button title if it has changed.
- (void)updateAssistantButtonTitleIfNeeded {
  if (!_assistantButton) {
    return;
  }
  NSString* title = [self assistantButtonTitleForCurrentState];
  if (_assistantButton.configuration.title != title &&
      ![_assistantButton.configuration.title isEqualToString:title]) {
    UIButtonConfiguration* configuration = _assistantButton.configuration;
    configuration.title = title;
    _assistantButton.configuration = configuration;
    [_assistantButton sizeToFit];
  }
}

// Returns the title for the Tab Grid button based on size.
- (NSString*)tabGridButtonTitleForCurrentState {
  if (_isRotated || [self shouldHideButtonLabels]) {
    return nil;
  }
  return [self
      buttonTitleWithFullTitle:l10n_util::GetNSString(IDS_IOS_APP_BAR_ALL_TABS)
                truncatedTitle:l10n_util::GetNSString(IDS_IOS_APP_BAR_TABS)];
}

// Updates the Tab Grid button title if it has changed.
- (void)updateTabGridButtonTitleIfNeeded {
  if (!_tabGridButton) {
    return;
  }
  NSString* title = [self tabGridButtonTitleForCurrentState];
  if (_tabGridButton.configuration.title != title &&
      ![_tabGridButton.configuration.title isEqualToString:title]) {
    UIButtonConfiguration* configuration = _tabGridButton.configuration;
    configuration.title = title;
    _tabGridButton.configuration = configuration;
    [_tabGridButton sizeToFit];
  }
}

// Returns the title for the Open New Tab button based on size.
- (NSString*)openNewTabButtonTitleForCurrentState {
  if (_isRotated || [self shouldHideButtonLabels]) {
    return nil;
  }
  return [self
      buttonTitleWithFullTitle:l10n_util::GetNSString(
                                   IDS_IOS_TOOLS_MENU_NEW_TAB)
                truncatedTitle:l10n_util::GetNSString(IDS_IOS_APP_BAR_NEW)];
}

// Updates the Open New Tab button title if it has changed.
- (void)updateOpenNewTabButtonTitleIfNeeded {
  if (!_openNewTabButton) {
    return;
  }
  NSString* title = [self openNewTabButtonTitleForCurrentState];
  if (_openNewTabButton.configuration.title != title &&
      ![_openNewTabButton.configuration.title isEqualToString:title]) {
    UIButtonConfiguration* configuration = _openNewTabButton.configuration;
    configuration.title = title;
    _openNewTabButton.configuration = configuration;
    [_openNewTabButton sizeToFit];
  }
}

// Updates the assistant button configuration based on the current state.
- (void)updateAssistantButton {
  if (!_assistantButton) {
    return;
  }

  UIImage* image =
      AppBarSymbol(AppBarAssistantButtonSymbol(_assistantButtonState));
  // The avatar of the signed-in identity replaces the generic Account symbol.
  if (_assistantButtonState == AppBarAssistantButtonState::kAccount &&
      _assistantButtonAvatar) {
    image = CircularAvatarImageMatchingSize(_assistantButtonAvatar, image.size);
  }

  UIButtonConfiguration* configuration = _assistantButton.configuration;
  configuration.title = [self assistantButtonTitleForCurrentState];
  configuration.image = image ? image : AppBarSymbol(SymbolCameraLens);

  [self animateAssistantButtonHighlight:_assistantButtonHighlighted];

  _assistantButton.configuration = configuration;

  // Update constraints to point to the current imageView if needed.
  if (_assistantHighlightConstraints &&
      _assistantHighlightConstraints.firstObject.secondItem !=
          _assistantButton.imageView) {
    [NSLayoutConstraint deactivateConstraints:_assistantHighlightConstraints];
    _assistantHighlightConstraints = nil;
  }

  if (!_assistantHighlightConstraints && _assistantHighlightView &&
      _assistantButton.imageView) {
    _assistantHighlightConstraints = @[
      [_assistantHighlightView.centerXAnchor
          constraintEqualToAnchor:_assistantButton.imageView.centerXAnchor],
      [_assistantHighlightView.centerYAnchor
          constraintEqualToAnchor:_assistantButton.imageView.centerYAnchor],
      [_assistantHighlightView.widthAnchor
          constraintEqualToConstant:kAssistantHighlightWidth],
      [_assistantHighlightView.heightAnchor
          constraintEqualToConstant:kAssistantHighlightHeight],
    ];
    [NSLayoutConstraint activateConstraints:_assistantHighlightConstraints];
  }

  _assistantButton.enabled = _buttonsEnabled && _assistantButtonEnabled;
  [self updateAssistantButtonAccessibilityLabel];
  // Force a configuration update to refresh accessibility traits.
  [_assistantButton updateConfiguration];
}

// Returns a new "Assistant" button.
- (UIButton*)createAssistantButton {
  UIButton* button = [self buttonWithTitle:nil image:nil];

  [button addTarget:self
                action:@selector(didTapAssistantButton)
      forControlEvents:UIControlEventTouchUpInside];
  button.accessibilityIdentifier = kAppBarAssistantButtonId;

  _assistantButton = button;

  [self updateAssistantButton];

  if (!IsAppBarDisableLongPressEnabled()) {
    [button addInteraction:[[UIContextMenuInteraction alloc]
                               initWithDelegate:self]];
  }

  return button;
}

// Returns a new "New Tab" button.
- (UIButton*)createOpenNewTabButton {
  NSString* title = [self openNewTabButtonTitleForCurrentState];
  UIImage* image = AppBarSymbol(
      IsFiveButtonAppBarLayoutEnabled() ? SymbolPlus : SymbolPlusInCircle);
  UIButton* button = [self buttonWithTitle:title image:image];
  button.accessibilityIdentifier = kAppBarNewTabButtonIdentifier;

  [button addTarget:self
                action:@selector(didTapOpenNewTabButton:)
      forControlEvents:UIControlEventTouchUpInside];

  if (!IsAppBarDisableLongPressEnabled()) {
    [button addInteraction:[[UIContextMenuInteraction alloc]
                               initWithDelegate:self]];
  }

  return button;
}

// Wraps `_openNewTabButton` in a container with `_openNewTabBackgroundView`
// behind it so drop shadows apply to the `+` symbol only.
- (void)setUpOpenNewTabButtonContainer {
  _openNewTabButtonContainer = [[UIView alloc] init];
  _openNewTabButtonContainer.translatesAutoresizingMaskIntoConstraints = NO;

  _openNewTabBackgroundView = [[UIView alloc] init];
  _openNewTabBackgroundView.translatesAutoresizingMaskIntoConstraints = NO;
  _openNewTabBackgroundView.userInteractionEnabled = NO;
  _openNewTabBackgroundView.layer.masksToBounds = YES;
  // Match the continuous corner curve used by `TabGridNewTabButton`'s
  // `UIButtonConfiguration`.
  _openNewTabBackgroundView.layer.cornerCurve = kCACornerCurveContinuous;
  [_openNewTabButtonContainer addSubview:_openNewTabBackgroundView];
  [_openNewTabButtonContainer addSubview:_openNewTabButton];

  AddSameConstraints(_openNewTabButtonContainer, _openNewTabButton);
  AddSameCenterConstraints(_openNewTabBackgroundView,
                           _openNewTabButtonContainer);
  [NSLayoutConstraint activateConstraints:@[
    [_openNewTabBackgroundView.widthAnchor
        constraintEqualToConstant:kOpenNewTabBackgroundSize],
    [_openNewTabBackgroundView.heightAnchor
        constraintEqualToConstant:kOpenNewTabBackgroundSize],
  ]];

  // Apply initial background, tint, and shadow state.
  [_openNewTabButton updateConfiguration];
}

// Returns YES if `button` is `_openNewTabButton` with a custom background.
- (BOOL)hasOpenNewTabBackgroundForButton:(UIButton*)button {
  return _openNewTabBackgroundView && button && button == _openNewTabButton;
}

// Returns the target visual appearance for the five-button New Tab button.
- (OpenNewTabButtonAppearance)currentOpenNewTabButtonAppearance {
  if (!_isTabGridVisible) {
    return OpenNewTabButtonAppearance::kBrowsing;
  }
  if (_isTabGroupsPageVisible) {
    return OpenNewTabButtonAppearance::kTabGridTabGroups;
  }
  return _incognito ? OpenNewTabButtonAppearance::kTabGridIncognito
                    : OpenNewTabButtonAppearance::kTabGridRegular;
}

// Updates the five-button New Tab button background color and corner radius to
// match the current state, animating only transitions between Tab Grid pages.
- (void)updateOpenNewTabButtonAppearance {
  OpenNewTabButtonAppearance targetAppearance =
      [self currentOpenNewTabButtonAppearance];
  if (targetAppearance == _openNewTabButtonAppearance) {
    return;
  }

  BOOL animated = [self isAppBarVisible] &&
                  IsTabGridAppearance(_openNewTabButtonAppearance) &&
                  IsTabGridAppearance(targetAppearance);
  _openNewTabButtonAppearance = targetAppearance;

  UIView* backgroundView = _openNewTabBackgroundView;
  ProceduralBlock applyChanges = ^{
    backgroundView.backgroundColor =
        OpenNewTabBackgroundColor(targetAppearance);
    backgroundView.layer.cornerRadius =
        targetAppearance == OpenNewTabButtonAppearance::kTabGridTabGroups
            ? kOpenNewTabTabGroupsCornerRadius
            : kOpenNewTabBackgroundSize / 2.0;
  };

  if (!animated) {
    [backgroundView.layer removeAllAnimations];
    [UIView performWithoutAnimation:applyChanges];
    return;
  }

  [UIView animateWithDuration:kOpenNewTabBackgroundAnimationDuration
                        delay:0
                      options:UIViewAnimationOptionBeginFromCurrentState |
                              UIViewAnimationOptionAllowUserInteraction
                   animations:applyChanges
                   completion:nil];
}

// Updates `config`, dimming alpha, background, and shadow for the New Tab
// button.
- (void)updateOpenNewTabConfiguration:(UIButtonConfiguration*)config
                          activeAlpha:(CGFloat)activeAlpha {
  [self updateOpenNewTabButtonAppearance];
  // Dim the container so the `+` symbol and background fade uniformly instead
  // of falling back to `tertiaryLabelColor` when disabled.
  _openNewTabButtonContainer.alpha = activeAlpha;
  UIColor* plusColor =
      _isTabGridVisible ? UIColor.blackColor : ButtonsForegroundColor();
  config.imageColorTransformer = ^UIColor*(UIColor*) {
    return plusColor;
  };
  [self updateVerticalInsetsForButtonConfiguration:config];
  // Apply the symbol color update without animation so entering the Tab Grid in
  // Light Mode does not briefly flash the symbol white before fading to black.
  UIButton* button = _openNewTabButton;
  [UIView performWithoutAnimation:^{
    button.configuration = config;
  }];
  [self updateShadowForButton:_openNewTabButton];
}

// Updates the vertical content insets of a button configuration based on the
// current orientation.
- (void)updateVerticalInsetsForButtonConfiguration:
    (UIButtonConfiguration*)config {
  BOOL portrait = !_isRotated;
  CGFloat topInset = kButtonVerticalPadding;
  CGFloat bottomInset = kButtonVerticalPadding;
  if (portrait) {
    if (IsFiveButtonAppBarLayoutEnabled()) {
      // Keep vertical insets symmetric at zero because bottom clearance is
      // reserved on `_stackViewBottomConstraint`, keeping all five icons
      // vertically centered in the stack view.
      topInset = 0;
      bottomInset = 0;
    } else if ([self shouldHideButtonLabels]) {
      topInset = (kAppBarHeightFullscreen - kButtonImageSize) / 2.0;
      bottomInset = topInset;
    } else {
      topInset = kButtonVerticalPadding - kStackViewPortraitVerticalOffset;
      bottomInset = kButtonVerticalPadding + kStackViewPortraitVerticalOffset;
    }
  }
  config.contentInsets =
      NSDirectionalEdgeInsetsMake(topInset, kButtonHorizontalPadding,
                                  bottomInset, kButtonHorizontalPadding);
}

// Updates the accessibility traits for the button based on its state.
- (void)updateAccessibilityTraitsForButton:(UIButton*)button {
  UIAccessibilityTraits accessibilityTraits = UIAccessibilityTraitButton;
  if (!button.enabled) {
    accessibilityTraits |= UIAccessibilityTraitNotEnabled;
  }

  BOOL selected = NO;
  if (button == _assistantButton) {
    selected = _assistantButtonHighlighted;
  } else if (button == _tabGridButton) {
    selected = _isTabGridVisible;
  }

  if (selected) {
    accessibilityTraits |= UIAccessibilityTraitSelected;
  }

  button.accessibilityTraits = accessibilityTraits;
}

// Animates the visibility of the assistant button highlight.
- (void)animateAssistantButtonHighlight:(BOOL)shouldShow {
  if (shouldShow && !_assistantHighlightView) {
    _assistantHighlightView = [[UIView alloc] init];
    _assistantHighlightView.translatesAutoresizingMaskIntoConstraints = NO;
    _assistantHighlightView.userInteractionEnabled = NO;
    _assistantHighlightView.backgroundColor =
        AssistantHighlightBackgroundColor();
    _assistantHighlightView.layer.cornerRadius =
        kAssistantHighlightHeight / 2.0;
    _assistantHighlightView.layer.masksToBounds = YES;
    _assistantHighlightView.alpha = 0.0;
    [_assistantButton insertSubview:_assistantHighlightView atIndex:0];
  }

  CGFloat targetAlpha = shouldShow ? 1.0 : 0.0;
  if (_assistantHighlightView.alpha == targetAlpha) {
    return;
  }
  UIView* highlightView = _assistantHighlightView;
  [UIView animateWithDuration:kAssistantHighlightDuration
                   animations:^{
                     highlightView.alpha = targetAlpha;
                   }];
}

// Updates the configuration for standard buttons.
- (void)updateStandardButtonConfiguration:(UIButton*)button {
  UIButtonConfiguration* config = button.configuration;
  CGFloat highlightAlpha = ButtonHighlightAlpha(button);

  [self updateAccessibilityTraitsForButton:button];

  BOOL isAssistantButtonHighlighted =
      (button == _assistantButton && _assistantButtonHighlighted);
  CGFloat activeAlpha = isAssistantButtonHighlighted ? 1.0 : highlightAlpha;
  if (button == _tabGridButton) {
    _tabGridContentView.alpha = activeAlpha;
  }

  if ([self hasOpenNewTabBackgroundForButton:button]) {
    [self updateOpenNewTabConfiguration:config activeAlpha:activeAlpha];
    return;
  }

  UIColor* foregroundColor =
      [ButtonsForegroundColor() colorWithAlphaComponent:activeAlpha];
  config.baseForegroundColor = foregroundColor;
  if (IsFiveButtonAppBarLayoutEnabled() && !IsLightAppBarEnabled() &&
      (button == _backButton || button == _forwardButton)) {
    // `plainButtonConfiguration` ignores `baseForegroundColor` when disabled
    // and substitutes `tertiaryLabelColor` for the button's trait collection,
    // which renders dark-on-dark when the device is in Light Mode and
    // `kLightAppBar` is off. Applying `foregroundColor` via
    // `imageColorTransformer` preserves the intended 50% dimmed symbol color.
    config.imageColorTransformer = ^UIColor*(UIColor*) {
      return foregroundColor;
    };
  }

  [self updateVerticalInsetsForButtonConfiguration:config];

  button.configuration = config;
}

// Returns a new "TabGrid" button.
- (UIButton*)createTabGridButton {
  // Use a custom Symbol and Label instead of the ones from the button to be
  // able to modify them as necessary.
  UIImageView* tabGridSymbolView = [[UIImageView alloc] init];
  tabGridSymbolView.translatesAutoresizingMaskIntoConstraints = NO;
  tabGridSymbolView.image = AppBarSymbol(SymbolApp);
  tabGridSymbolView.tintColor = ButtonsForegroundColor();
  _tabGridSymbolView = tabGridSymbolView;

  // Set up button.
  NSString* title = [self tabGridButtonTitleForCurrentState];
  UIImage* image = AppBarSymbol(SymbolApp);
  UIButton* button = [self buttonWithTitle:title image:image];
  button.accessibilityIdentifier = kAppBarTabGridButtonIdentifier;
  _tabGridButton = button;

  UIButtonConfiguration* configuration = button.configuration;
  // Make the base image clear so we can overlay our own with the label while
  // keeping the right size.
  configuration.imageColorTransformer = ^UIColor*(UIColor* color) {
    return UIColor.clearColor;
  };
  button.configuration = configuration;

  [button addTarget:self
                action:@selector(tabGridButtonTouchDown)
      forControlEvents:UIControlEventTouchDown];
  [button addTarget:self
                action:@selector(didTapTabGridButton)
      forControlEvents:UIControlEventTouchUpInside];
  _tabGridContentView = [[UIView alloc] init];
  _tabGridContentView.translatesAutoresizingMaskIntoConstraints = NO;
  _tabGridContentView.userInteractionEnabled = NO;
  [button addSubview:_tabGridContentView];

  [NSLayoutConstraint activateConstraints:@[
    [_tabGridContentView.centerXAnchor
        constraintEqualToAnchor:button.imageView.centerXAnchor],
    [_tabGridContentView.centerYAnchor
        constraintEqualToAnchor:button.imageView.centerYAnchor],
    [_tabGridContentView.widthAnchor
        constraintEqualToAnchor:button.imageView.widthAnchor],
    [_tabGridContentView.heightAnchor
        constraintEqualToAnchor:button.imageView.heightAnchor],
  ]];

  [_tabGridContentView addSubview:tabGridSymbolView];
  AddSameCenterConstraints(tabGridSymbolView, _tabGridContentView);

  _tabCountLabel = [[UILabel alloc] init];
  _tabCountLabel.translatesAutoresizingMaskIntoConstraints = NO;
  _tabCountLabel.textColor = ButtonsForegroundColor();
  [self updateTabCount:_tabCount];
  [_tabGridContentView addSubview:_tabCountLabel];

  _tabGridButtonNormalStateConstraints = @[
    [_tabCountLabel.centerXAnchor
        constraintEqualToAnchor:_tabGridContentView.centerXAnchor],
    [_tabCountLabel.centerYAnchor
        constraintEqualToAnchor:_tabGridContentView.centerYAnchor],
  ];
  _tabGridButtonTabGroupStateConstraints = @[
    [_tabCountLabel.centerXAnchor
        constraintEqualToAnchor:_tabGridContentView.centerXAnchor
                       constant:kTabGroupLabelOffset],
    [_tabCountLabel.centerYAnchor
        constraintEqualToAnchor:_tabGridContentView.centerYAnchor
                       constant:kTabGroupLabelOffset],
  ];

  [_tabGridContentView bringSubviewToFront:_tabCountLabel];

  if (!IsAppBarDisableLongPressEnabled()) {
    [button addInteraction:[[UIContextMenuInteraction alloc]
                               initWithDelegate:self]];
  }

  return button;
}

// Returns a back button for web navigation.
- (UIButton*)createBackButton {
  CHECK(IsFiveButtonAppBarLayoutEnabled(), base::NotFatalUntil::M163);
  UIButton* button = [self buttonWithTitle:nil image:AppBarSymbol(SymbolBack)];
  button.accessibilityIdentifier = kAppBarBackButtonIdentifier;
  button.accessibilityLabel = l10n_util::GetNSString(IDS_ACCNAME_BACK);
  [button addTarget:self
                action:@selector(didTapBackButton)
      forControlEvents:UIControlEventTouchUpInside];
  if (!IsAppBarDisableLongPressEnabled()) {
    [button addInteraction:[[UIContextMenuInteraction alloc]
                               initWithDelegate:self]];
  }
  return button;
}

// Returns a forward button for web navigation.
- (UIButton*)createForwardButton {
  CHECK(IsFiveButtonAppBarLayoutEnabled(), base::NotFatalUntil::M163);
  UIButton* button = [self buttonWithTitle:nil
                                     image:AppBarSymbol(SymbolForward)];
  button.accessibilityIdentifier = kAppBarForwardButtonIdentifier;
  button.accessibilityLabel = l10n_util::GetNSString(IDS_ACCNAME_FORWARD);
  [button addTarget:self
                action:@selector(didTapForwardButton)
      forControlEvents:UIControlEventTouchUpInside];
  if (!IsAppBarDisableLongPressEnabled()) {
    [button addInteraction:[[UIContextMenuInteraction alloc]
                               initWithDelegate:self]];
  }
  return button;
}

// Creates a new button with `title` and `image`.
- (UIButton*)buttonWithTitle:(NSString*)title image:(UIImage*)image {
  UIButtonConfiguration* configuration =
      [UIButtonConfiguration plainButtonConfiguration];
  UIButton* button = [UIButton buttonWithConfiguration:configuration
                                         primaryAction:nil];
  configuration = button.configuration;
  configuration.imagePlacement = NSDirectionalRectEdgeTop;
  configuration.imagePadding = kButtonImagePadding;
  configuration.image = image;

  configuration.baseForegroundColor = ButtonsForegroundColor();
  __weak __typeof(self) weakSelf = self;
  configuration.titleTextAttributesTransformer =
      ^NSDictionary<NSAttributedStringKey, id>*(
          NSDictionary<NSAttributedStringKey, id>* textAttributes) {
    NSMutableDictionary* mutableAttributes = [textAttributes mutableCopy];
    mutableAttributes[NSFontAttributeName] =
        ButtonFontSize(weakSelf.traitCollection);
    return mutableAttributes;
  };

  configuration.contentInsets = NSDirectionalEdgeInsetsMake(
      kButtonVerticalPadding, kButtonHorizontalPadding, kButtonVerticalPadding,
      kButtonHorizontalPadding);

  configuration.title = title;
  configuration.titleLineBreakMode = NSLineBreakByTruncatingTail;

  button.configurationUpdateHandler = ^(UIButton* incomingButton) {
    [weakSelf updateStandardButtonConfiguration:incomingButton];
  };

  button.configuration = configuration;

  button.titleLabel.adjustsFontSizeToFitWidth = YES;

  button.translatesAutoresizingMaskIntoConstraints = NO;
  if (IsFiveButtonAppBarLayoutEnabled()) {
    // Keep buttons square when `_stackView` is center-aligned in landscape and
    // their widths shrink below `_stackView.heightAnchor`.
    NSLayoutConstraint* buttonHeightConstraint =
        [button.heightAnchor constraintEqualToAnchor:button.widthAnchor];
    buttonHeightConstraint.priority = UILayoutPriorityDefaultHigh;
    buttonHeightConstraint.active = YES;
  }

  button.layer.shadowColor = [UIColor blackColor].CGColor;
  button.layer.shadowOffset = CGSizeMake(0, kButtonShadowOffset);
  button.layer.shadowRadius = kButtonShadowRadius;
  [self updateShadowForButton:button];
  button.layer.masksToBounds = NO;

  return button;
}

// Updates the new tab button for whether the tab groups page in the tab grid or
// a tab group is visible.
- (void)updateNewTabButtonForTabGroupsVisibility {
  if (_isTabGroupsPageVisible || (_isTabGridVisible && _isTabGroupVisible)) {
    _openNewTabButton.menu = _openNewTabButtonMenu;
    _openNewTabButton.showsMenuAsPrimaryAction = YES;
    return;
  }

  // The context menu for the New Tab button should appear on a long press when
  // the tab groups page is not visible.
  _openNewTabButton.menu = nil;
  _openNewTabButton.showsMenuAsPrimaryAction = NO;
}

// Updates the accessibility label for the assistant button based on the current
// state.
- (void)updateAssistantButtonAccessibilityLabel {
  if (!_assistantButton) {
    return;
  }
  NSString* label;
  switch (_assistantButtonState) {
    case AppBarAssistantButtonState::kAsk:
      label = l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK_GEMINI);
      break;
    case AppBarAssistantButtonState::kAIM:
      label = l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK_GOOGLE);
      break;
    case AppBarAssistantButtonState::kLens:
      label = l10n_util::GetNSString(IDS_IOS_LENS_PRODUCT_NAME);
      break;
    case AppBarAssistantButtonState::kAccount:
      label = (_signedIn || _incognito)
                  ? l10n_util::GetNSString(IDS_IOS_APP_BAR_ACCOUNT)
                  : l10n_util::GetNSString(IDS_IOS_APP_BAR_SIGN_IN);
      break;
  }
  _assistantButton.accessibilityLabel = label;
}

// Updates the accessibility label for the new tab button based on the current
// state.
- (void)updateNewTabButtonAccessibilityLabel {
  if (_isTabGridVisible) {
    if (_isTabGroupsPageVisible) {
      _openNewTabButton.accessibilityLabel =
          l10n_util::GetNSString(IDS_IOS_TAB_GRID_CREATE_NEW_TAB_GROUP);
    } else if (_incognito) {
      _openNewTabButton.accessibilityLabel =
          l10n_util::GetNSString(IDS_IOS_TAB_GRID_CREATE_NEW_INCOGNITO_TAB);
    } else {
      _openNewTabButton.accessibilityLabel =
          l10n_util::GetNSString(IDS_IOS_TAB_GRID_CREATE_NEW_TAB);
    }
  } else {
    _openNewTabButton.accessibilityLabel =
        _incognito
            ? l10n_util::GetNSString(IDS_IOS_TOOLBAR_OPEN_NEW_TAB_INCOGNITO)
            : l10n_util::GetNSString(IDS_IOS_TOOLBAR_OPEN_NEW_TAB);
  }
}

// Updates the accessibility hint for the new tab button based on the current
// state.
- (void)updateNewTabButtonAccessibilityHint {
  _openNewTabButton.accessibilityHint =
      (_isTabGridVisible || IsAppBarDisableLongPressEnabled())
          ? nil
          : l10n_util::GetNSString(IDS_IOS_TOOLBAR_ACCESSIBILITY_HINT_NEW_TAB);
}

// Updates the VoiceOver accessibility hints for the back and forward buttons
// based on `_actorControlled`.
- (void)updateNavigationButtonsAccessibilityHints {
  // Navigation buttons are only created in `-viewDidLoad` when the five-button
  // App Bar layout is enabled.
  if (!_backButton && !_forwardButton) {
    return;
  }
  if (_actorControlled) {
    NSString* actorHint = l10n_util::GetNSString(
        IDS_IOS_ACTOR_OVERLAY_INTERACTION_LIMITED_SNACKBAR);
    _backButton.accessibilityHint = actorHint;
    _forwardButton.accessibilityHint = actorHint;
    return;
  }
  _backButton.accessibilityHint =
      IsAppBarDisableLongPressEnabled()
          ? nil
          : l10n_util::GetNSString(IDS_IOS_TOOLBAR_ACCESSIBILITY_HINT_BACK);
  _forwardButton.accessibilityHint =
      IsAppBarDisableLongPressEnabled()
          ? nil
          : l10n_util::GetNSString(IDS_IOS_TOOLBAR_ACCESSIBILITY_HINT_FORWARD);
}

// Returns whether the App Bar can currently be seen by the user, i.e. it has a
// position in the scene layout and is attached to a window.
- (BOOL)isAppBarVisible {
  return _layoutState.appBarPosition != AppBarPosition::kNone &&
         self.viewIfLoaded.window != nil;
}

// Sets `symbol` on the tab grid button image view. The animated symbol content
// transition is only used when it can be seen: on iOS 26 it backs the image
// view with a RenderBox layer that is rendered synchronously on the main thread
// during the next `CATransactionCommit`, which is wasted work (and a potential
// hang) when the App Bar is hidden.
- (void)setTabGridSymbol:(Symbol)symbol {
  UIImage* image = AppBarSymbol(symbol);
  if (IsAppBarStaticSymbolWhenHiddenEnabled() && ![self isAppBarVisible]) {
    [_tabGridSymbolView setImage:image];
    return;
  }
  [_tabGridSymbolView setSymbolImage:image
               withContentTransition:[NSSymbolReplaceContentTransition
                                         replaceOffUpTransition]];
}

// Updates the Tab Grid button for the given Tab Grid showing state.
- (void)updateTabGridButtonForTabGridVisibility {
  Symbol symbol;
  BOOL shouldShowTabGroupSymbol = _isTabGroupVisible || _inTabGroup;
  if (shouldShowTabGroupSymbol) {
    symbol = _isTabGridVisible ? SymbolSquareFilledOnSquare : SymbolTabs;
  } else {
    symbol = _isTabGridVisible ? SymbolAppFill : SymbolApp;
  }
  [self setTabGridSymbol:symbol];
  _tabGridButton.accessibilityLabel = l10n_util::GetNSString(
      shouldShowTabGroupSymbol ? IDS_IOS_TOOLBAR_SHOW_TAB_GROUP
                               : IDS_IOS_APP_BAR_ALL_TABS);
  [self setNeedsUpdateConfiguration:_tabGridButton animationDuration:0];
  if (shouldShowTabGroupSymbol) {
    [NSLayoutConstraint
        deactivateConstraints:_tabGridButtonNormalStateConstraints];
    [NSLayoutConstraint
        activateConstraints:_tabGridButtonTabGroupStateConstraints];
  } else {
    [NSLayoutConstraint
        deactivateConstraints:_tabGridButtonTabGroupStateConstraints];
    [NSLayoutConstraint
        activateConstraints:_tabGridButtonNormalStateConstraints];
  }
  UILabel* label = _tabCountLabel;
  UIColor* labelColor = _isTabGridVisible ? InvertedButtonsForegroundColor()
                                          : ButtonsForegroundColor();
  [UIView transitionWithView:label
                    duration:kAppBarAnimationDuration
                     options:UIViewAnimationOptionTransitionCrossDissolve
                  animations:^{
                    label.textColor = labelColor;
                  }
                  completion:nil];
  _tabGridButton.accessibilityHint =
      (_isTabGridVisible || IsAppBarDisableLongPressEnabled())
          ? nil
          : l10n_util::GetNSString(IDS_IOS_TOOLBAR_ACCESSIBILITY_HINT_TAB_GRID);
}

// Calls the button's setNeedsUpdateConfiguration, either immediately or in an
// animation block.
- (void)setNeedsUpdateConfiguration:(UIButton*)button
                  animationDuration:(NSTimeInterval)duration {
  if (!button) {
    // Do nothing if -viewDidLoad has not been called yet.
    return;
  }
  if (duration > 0) {
    // Cross-fade to the new color along with the current animation.
    [UIView transitionWithView:button
                      duration:duration
                       options:UIViewAnimationOptionTransitionCrossDissolve
                    animations:^{
                      [button setNeedsUpdateConfiguration];
                      [button layoutIfNeeded];
                    }
                    completion:nil];
  } else {
    [button setNeedsUpdateConfiguration];
  }
}

// Records the given `action`. If the app bar is at the bottom in portrait, and
// Fullscreen is active, also records `fullscreenAction`.
- (void)recordAction:(const char*)action
    withFullscreenAction:(const char*)fullscreenAction {
  base::RecordAction(base::UserMetricsAction(action));

  if (self.layoutState.appBarPosition == AppBarPosition::kBottom &&
      !_isRotated && _fullscreenProgress < 1.0) {
    base::RecordAction(base::UserMetricsAction(fullscreenAction));
  }
}

- (CGFloat)currentAppBarHeightPortrait {
  return CurrentAppBarHeightPortrait(
      _geminiFloatyInvoked, self.layoutState.assistantContainerInvoked);
}

- (BOOL)shouldHideButtonLabels {
  if (IsFiveButtonAppBarLayoutEnabled()) {
    return YES;
  }
  return _geminiFloatyInvoked || self.layoutState.assistantContainerInvoked ||
         self.layoutState.appBarPosition != AppBarPosition::kBottom;
}

// Updates the buttons for user interface style changes.
- (void)updateForUserInterfaceStyle {
  [self updateShadowForButton:_assistantButton];
  [self updateShadowForButton:_openNewTabButton];
  [self updateShadowForButton:_tabGridButton];
  if (IsFiveButtonAppBarLayoutEnabled()) {
    [self updateShadowForButton:_backButton];
    [self updateShadowForButton:_forwardButton];
  }
}

// Updates the shadow opacity for `button` based on the user interface style and
// Tab Grid visibility.
- (void)updateShadowForButton:(UIButton*)button {
  BOOL hideShadow =
      (self.traitCollection.userInterfaceStyle == UIUserInterfaceStyleLight &&
       IsLightAppBarEnabled()) ||
      (_isTabGridVisible && [self hasOpenNewTabBackgroundForButton:button]);
  button.layer.shadowOpacity = hideShadow ? 0 : kButtonShadowOpacity;
}

// Updates the interface style of the app bar.
- (void)updateInterfaceStyle {
  if (!IsLightAppBarEnabled()) {
    return;
  }
  if (_isTabGridVisible || _incognito) {
    self.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
  } else {
    self.overrideUserInterfaceStyle = UIUserInterfaceStyleUnspecified;
  }
}

// Returns the view to use for context menu previews of `interaction`.
- (UIView*)contextMenuPreviewViewForInteraction:
    (UIContextMenuInteraction*)interaction {
  UIView* view = interaction.view;
  return (view == _openNewTabButton && _openNewTabButtonContainer)
             ? _openNewTabButtonContainer
             : view;
}

// Returns preview parameters for `previewView`.
- (UIPreviewParameters*)contextMenuPreviewParametersForView:
    (UIView*)previewView {
  UIPreviewParameters* parameters = [[UIPreviewParameters alloc] init];
  if (previewView == _openNewTabButtonContainer) {
    // Plain `UIView`s get rectangular lift previews, unlike `UIButton`s.
    parameters.visiblePath = [UIBezierPath
        bezierPathWithRoundedRect:previewView.bounds
                     cornerRadius:kOpenNewTabBackgroundSize / 2.0];
  }
  return parameters;
}

#pragma mark - Actions

// Called when the back button for web navigation is tapped.
- (void)didTapBackButton {
  CHECK(IsFiveButtonAppBarLayoutEnabled(), base::NotFatalUntil::M163);
  if (_isNtpVisible) {
    base::RecordAction(base::UserMetricsAction("MobileToolbarBackOnNTP"));
  }
  base::RecordAction(base::UserMetricsAction("MobileToolbarBack"));
  [self.mutator navigateBack];
}

// Called when the forward button for web navigation is tapped.
- (void)didTapForwardButton {
  CHECK(IsFiveButtonAppBarLayoutEnabled(), base::NotFatalUntil::M163);
  if (_isNtpVisible) {
    base::RecordAction(base::UserMetricsAction("MobileToolbarForwardOnNTP"));
  }
  base::RecordAction(base::UserMetricsAction("MobileToolbarForward"));
  [self.mutator navigateForward];
}

// Called when a disabled back or forward navigation button is tapped.
- (void)didTapDisabledNavigationButton {
  if (!_actorControlled) {
    return;
  }
  [self.actorOverlayHandler showActorInteractionLimitedSnackbar];
}

// Called when the Assistant button is tapped.
- (void)didTapAssistantButton {
  [self recordAction:"MobileToolbarAssistant"
      withFullscreenAction:"MobileToolbarAssistantFullscreen"];
  [self.mutator assistantButtonTappedWithState:_assistantButtonState
                                      fromView:_assistantButton];
}

// Called when the New Tab button is tapped.
- (void)didTapOpenNewTabButton:(UIView*)sender {
  if (!_isTabGridVisible) {
    if (_isNtpVisible) {
      base::RecordAction(
          base::UserMetricsAction("MobileToolbarNewTabShortcutOnNTP"));
    }
    const char* action = _incognito ? "MobileToolbarNewIncognitoTabShortcut"
                                    : "MobileToolbarNewTabShortcut";
    const char* fullscreenAction =
        _incognito ? "MobileToolbarNewIncognitoTabShortcutFullscreen"
                   : "MobileToolbarNewTabShortcutFullscreen";
    [self recordAction:action withFullscreenAction:fullscreenAction];
    base::RecordAction(base::UserMetricsAction("MobileTabNewTab"));
  }
  [self.mutator createNewTabFromView:sender];
}

// Called when the Tab Grid button has a touch down.
- (void)tabGridButtonTouchDown {
  if (_isTabGridVisible) {
    return;
  }
  [IntentDonationHelper donateIntent:IntentType::kOpenTabGrid];
  [self.sceneHandler prepareTabSwitcher];
}

// Called when the Tab Grid button is tapped.
- (void)didTapTabGridButton {
  if (_isTabGridVisible) {
    base::RecordAction(base::UserMetricsAction("MobileTabGridDone"));
    [self.tabGridHandler exitTabGrid];
  } else {
    if (_isNtpVisible) {
      base::RecordAction(
          base::UserMetricsAction("MobileToolbarShowStackViewOnNTP"));
      RecordHomeAction(IOSHomeActionType::kTabSwitcher, _isStartSurface);
    }
    [self recordAction:"MobileToolbarShowStackView"
        withFullscreenAction:"MobileToolbarShowStackViewFullscreen"];
    [self.sceneHandler displayTabGridInMode:TabGridOpeningMode::kDefault];
  }
}

#pragma mark - UIContextMenuInteractionDelegate

- (UIContextMenuConfiguration*)contextMenuInteraction:
                                   (UIContextMenuInteraction*)interaction
                       configurationForMenuAtLocation:(CGPoint)location {
  if (IsAppBarDisableLongPressEnabled()) {
    return nil;
  }
  UIView* view = interaction.view;
  UIMenu* menu = nil;
  if (view == _assistantButton) {
    // The menu isn't offered while the button is disabled, e.g. on the tab grid
    // for entry points that can't be used there, whichever surface disables it.
    menu = _assistantButton.enabled ? _assistantButtonMenu : nil;
  } else if (view == _openNewTabButton) {
    menu = _openNewTabButtonMenu;
  } else if (view == _tabGridButton) {
    menu = _tabGridButtonMenu;
  } else if (view == _backButton) {
    CHECK(IsFiveButtonAppBarLayoutEnabled(), base::NotFatalUntil::M163);
    menu = _backButton.isEnabled ? _backButtonMenu : nil;
  } else if (view == _forwardButton) {
    CHECK(IsFiveButtonAppBarLayoutEnabled(), base::NotFatalUntil::M163);
    menu = _forwardButton.isEnabled ? _forwardButtonMenu : nil;
  }

  if (!menu) {
    return nil;
  }

  UIContextMenuConfiguration* configuration = [UIContextMenuConfiguration
      configurationWithIdentifier:nil
                  previewProvider:nil
                   actionProvider:^UIMenu*(
                       NSArray<UIMenuElement*>* suggestedActions) {
                     base::RecordAction(base::UserMetricsAction(
                         "MobileMenuToolbarMenuTriggered"));
                     return menu;
                   }];

  if (IsFiveButtonAppBarLayoutEnabled()) {
    // Preserve priority order (top-to-bottom) for navigation history menus,
    // matching the Toolbar's presentation.
    if (view == _backButton || view == _forwardButton) {
      configuration.preferredMenuElementOrder =
          UIContextMenuConfigurationElementOrderPriority;
    }
  }

  return configuration;
}

- (UITargetedPreview*)contextMenuInteraction:
                          (UIContextMenuInteraction*)interaction
                               configuration:
                                   (UIContextMenuConfiguration*)configuration
       highlightPreviewForItemWithIdentifier:(id<NSCopying>)identifier {
  UIView* previewView = [self contextMenuPreviewViewForInteraction:interaction];
  if (!previewView) {
    return nil;
  }
  UIPreviewParameters* parameters =
      [self contextMenuPreviewParametersForView:previewView];
  if (IsLightAppBarEnabled()) {
    parameters.backgroundColor = [UIColor
        colorWithDynamicProvider:^UIColor*(UITraitCollection* traitCollection) {
          if (traitCollection.userInterfaceStyle == UIUserInterfaceStyleDark) {
            return [UIColor colorNamed:kAppBarIncognitoColor];
          }
          return [UIColor colorNamed:kGrey200Color];
        }];
  } else {
    parameters.backgroundColor =
        _incognito ? [UIColor colorNamed:kAppBarIncognitoColor]
                   : [UIColor colorNamed:kAppBarColor];
  }
  return [[UITargetedPreview alloc] initWithView:previewView
                                      parameters:parameters];
}

- (UITargetedPreview*)contextMenuInteraction:
                          (UIContextMenuInteraction*)interaction
                               configuration:
                                   (UIContextMenuConfiguration*)configuration
       dismissalPreviewForItemWithIdentifier:(id<NSCopying>)identifier {
  UIView* previewView = [self contextMenuPreviewViewForInteraction:interaction];
  if (!previewView) {
    return nil;
  }
  UIPreviewParameters* parameters =
      [self contextMenuPreviewParametersForView:previewView];
  parameters.shadowPath = [UIBezierPath bezierPath];
  parameters.backgroundColor = [UIColor clearColor];
  return [[UITargetedPreview alloc] initWithView:previewView
                                      parameters:parameters];
}

- (void)contextMenuInteraction:(UIContextMenuInteraction*)interaction
    willDisplayMenuForConfiguration:(UIContextMenuConfiguration*)configuration
                           animator:
                               (id<UIContextMenuInteractionAnimating>)animator {
  if (IsPageActionMenuEnabled()) {
    [self.geminiHandler
        hideFloatyIfInvokedAnimated:YES
                         fromSource:gemini::FloatyUpdateSource::ContextMenu];
  }
}

- (void)contextMenuInteraction:(UIContextMenuInteraction*)interaction
       willEndForConfiguration:(UIContextMenuConfiguration*)configuration
                      animator:(id<UIContextMenuInteractionAnimating>)animator {
  if (IsPageActionMenuEnabled()) {
    __weak __typeof(self) weakSelf = self;
    [animator addAnimations:^{
      [weakSelf.geminiHandler
          updateFloatyVisibilityIfEligibleAnimated:NO
                                        fromSource:gemini::FloatyUpdateSource::
                                                       ContextMenu];
    }];
  }
}

@end
