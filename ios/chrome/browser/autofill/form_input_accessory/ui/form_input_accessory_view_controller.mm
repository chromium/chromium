// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_input_accessory_view_controller.h"

#import <optional>

#import "base/apple/foundation_util.h"
#import "base/i18n/rtl.h"
#import "base/ios/block_types.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/histogram_macros.h"
#import "base/metrics/user_metrics.h"
#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"
#import "base/timer/elapsed_timer.h"
#import "components/autofill/core/browser/filling/filling_product.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/autofill/core/common/autofill_features.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/webauthn/ios/features.h"
#import "ios/chrome/browser/autofill/branding/ui/branding_view_controller.h"
#import "ios/chrome/browser/autofill/form_input_accessory/public/autofill_suggestion_context_menu_handler.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_input_accessory_mutator.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_input_accessory_view_controller_delegate.h"
#import "ios/chrome/browser/autofill/form_input_accessory/ui/form_suggestion_view.h"
#import "ios/chrome/browser/autofill/manual_fill/public/manual_fill_constants.h"
#import "ios/chrome/browser/autofill/model/features.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_client.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_utils.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_constants.h"
#import "ios/chrome/common/ui/elements/form_input_accessory_view.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util.h"

using autofill::FillingProduct;
using autofill::SuggestionType;
using base::ElapsedTimer;
using manual_fill::ManualFillDataType;

namespace {

// The form suggestion view's layer mask gradient's start point in compact mode.
constexpr CGFloat kFormSuggestionViewLayerMaskGradientStartPointCompact = 0.96;

// The form suggestion view's layer mask gradient's start point in non-compact
// mode.
constexpr CGFloat kFormSuggestionViewLayerMaskGradientStartPointNonCompact =
    0.98;

// The form suggestion view's layer mask gradient's end point.
constexpr CGFloat kFormSuggestionViewLayerMaskGradientEndPoint = 1.0;

// Manual fill icon point size (tablets only).
constexpr CGFloat kManualFillSymbolPointSize = 20;

// Logs the right metrics when the manual fallback menu is opened from the
// keyboard accessory's expand icon.
void LogManualFallbackEntryThroughExpandIcon(ManualFillDataType data_type,
                                             NSInteger suggestion_count) {
  switch (data_type) {
    case ManualFillDataType::kCredential:
      base::RecordAction(
          base::UserMetricsAction("ManualFallback_ExpandIcon_OpenPassword"));
      UMA_HISTOGRAM_COUNTS_100(
          "ManualFallback.VisibleSuggestions.ExpandIcon.OpenPasswords",
          suggestion_count);
      break;
    case ManualFillDataType::kPaymentMethod:
      base::RecordAction(base::UserMetricsAction(
          "ManualFallback_ExpandIcon_OpenPaymentMethod"));
      UMA_HISTOGRAM_COUNTS_100(
          "ManualFallback.VisibleSuggestions.ExpandIcon.OpenPaymentMethods",
          suggestion_count);
      break;
    case ManualFillDataType::kAddress:
      base::RecordAction(
          base::UserMetricsAction("ManualFallback_ExpandIcon_OpenAddress"));
      UMA_HISTOGRAM_COUNTS_100(
          "ManualFallback.VisibleSuggestions.ExpandIcon.OpenAddresses",
          suggestion_count);
      break;
    case ManualFillDataType::kIdentityDocs:
    case ManualFillDataType::kTravel:
    case ManualFillDataType::kShopping:
      // TODO(crbug.com/583942083): Support Autofill AI categories.
      NOTREACHED();
    case ManualFillDataType::kOther:
      // The expand icon should only be available if the mapped `data_type` is
      // either associated with passwords, payment methods or addresses.
      NOTREACHED();
  }
}

// Filters out suggestions that have neither text, nor display description, nor
// an icon to display.
NSArray<FormSuggestion*>* FilterValidSuggestions(
    NSArray<FormSuggestion*>* suggestions) {
  NSMutableArray<FormSuggestion*>* valid_suggestions =
      [[NSMutableArray alloc] init];
  for (FormSuggestion* suggestion in suggestions) {
    if (!suggestion.value.length && !suggestion.displayDescription.length &&
        !suggestion.icon &&
        suggestion.suggestionIconType == SuggestionIconType::kNone) {
      continue;
    }
    [valid_suggestions addObject:suggestion];
  }
  return valid_suggestions;
}

// Returns true if the suggestion is a special trailing suggestion (Ambient
// Autofill).
bool IsSpecialSuggestion(FormSuggestion* suggestion) {
  return suggestion.type == SuggestionType::kFetchingAmbientData;
}

// Truncates standard suggestions to `kKeyboardAccessorySuggestionsLimit` while
// preserving trailing special suggestions (Ambient Autofill).
NSArray<FormSuggestion*>* TruncateSuggestionsIfNeeded(
    NSArray<FormSuggestion*>* suggestions) {
  if (suggestions.count <= kKeyboardAccessorySuggestionsLimit) {
    return suggestions;
  }

  NSMutableArray<FormSuggestion*>* standard_suggestions =
      [[NSMutableArray alloc] init];
  NSMutableArray<FormSuggestion*>* special_suggestions =
      [[NSMutableArray alloc] init];

  for (FormSuggestion* suggestion in suggestions) {
    if (IsSpecialSuggestion(suggestion)) {
      [special_suggestions addObject:suggestion];
    } else if (standard_suggestions.count <
               kKeyboardAccessorySuggestionsLimit) {
      [standard_suggestions addObject:suggestion];
    }
  }

  [standard_suggestions addObjectsFromArray:special_suggestions];
  return standard_suggestions;
}

// Returns true if `suggestions` contains a suggestion of type
// `SuggestionType::kFetchingAmbientData`.
bool ContainsFetchingAmbientDataSuggestion(
    NSArray<FormSuggestion*>* suggestions) {
  for (FormSuggestion* suggestion in suggestions) {
    if (suggestion.type == SuggestionType::kFetchingAmbientData) {
      return true;
    }
  }
  return false;
}

// Returns the height of the transparent omnibox typing shield reserved at the
// top of `FormInputAccessoryView` so the keyboard frame (and WebKit's
// `visualViewport`) accounts for the collapsed bottom omnibox.
CGFloat OmniboxTypingShieldHeight(bool is_bottom_omnibox,
                                  UITraitCollection* trait_collection) {
  if (!is_bottom_omnibox) {
    return 0.0;
  }
  if (IsSplitToolbarMode(trait_collection)) {
    return ToolbarCollapsedHeight(
               trait_collection.preferredContentSizeCategory) +
           kKeyboardAttachedOmniboxBottomPadding;
  }
  if (IsIPhoneLandscape(trait_collection)) {
    // In landscape, split toolbar mode is off, so this constant already
    // accounts for the full collapsed bottom omnibox height above the keyboard.
    return kKeyboardAttachedOmniboxBottomPaddingLandscape;
  }
  return 0.0;
}

}  // namespace

// Keeps the form suggestion view's layer mask (the fade-out gradient) sized to
// its bounds on every layout pass. Layout changes caused by sibling views
// (e.g. the branding view collapsing or expanding next to it) would otherwise
// leave the mask with a stale frame, hiding the suggestions.
@interface FormSuggestionContainerView : UIStackView
@end

@implementation FormSuggestionContainerView

- (void)layoutSubviews {
  [super layoutSubviews];
  // Disables implicit Core Animation transactions so the layer mask frame
  // updates synchronously with the layout pass without visual lag or animation.
  [CATransaction begin];
  [CATransaction setDisableActions:YES];
  self.layer.mask.frame = self.bounds;
  [CATransaction commit];
}

@end

// `FormInputAccessoryView` subclass that notifies a callback whenever its
// window attachment or hidden state changes.
@interface ObservableFormInputAccessoryView : FormInputAccessoryView
@property(nonatomic, copy) ProceduralBlock visibilityChangedCallback;
@end

@implementation ObservableFormInputAccessoryView

#pragma mark - UIView

- (void)didMoveToWindow {
  [super didMoveToWindow];
  ProceduralBlock callback = self.visibilityChangedCallback;
  if (callback) {
    callback();
  }
}

- (void)setHidden:(BOOL)hidden {
  BOOL changed = (!self.hidden != !hidden);
  [super setHidden:hidden];
  ProceduralBlock callback = self.visibilityChangedCallback;
  if (changed && callback) {
    callback();
  }
}

@end

@interface FormInputAccessoryViewController () <FormSuggestionViewDelegate>

// The leading view that contains the branding and form suggestions.
@property(nonatomic, strong) UIStackView* leadingView;

// A BOOL value indicating whether any form accessory is visible. If YES, at
// lease one form accessory is visible.
@property(nonatomic, readonly, getter=isFormAccessoryVisible)
    BOOL formAccessoryVisible;

// The custom view that should be shown in the input accessory view.
@property(nonatomic, strong) FormInputAccessoryView* formInputAccessoryView;

// The gradient used to fade out suggestions at the end of the form suggestion
// view.
@property(nonatomic, strong) CAGradientLayer* formSuggestionViewMask;

// Delegate to handle interactions with the manual fill buttons.
@property(nonatomic, readonly, weak)
    id<FormInputAccessoryViewControllerDelegate>
        formInputAccessoryViewControllerDelegate;

// The ID of the field that was last announced by VoiceOver.
@property(nonatomic, assign) autofill::FieldRendererId lastAnnouncedFieldId;

// Whether to show the scroll hint.
@property(nonatomic, assign) BOOL showScrollHint;

// UI tap recognizer used to dismiss bubble presenter.
@property(nonatomic, strong)
    UITapGestureRecognizer* formInputAccessoryTapRecognizer;

@end

@implementation FormInputAccessoryViewController {
  // Is the preferred omnibox position at the bottom.
  BOOL _isBottomOmnibox;

  // Whether the keyboard was closed before the keyboard accessory appeared.
  BOOL _keyboardWasClosed;

  // Whether the manual fill menu most recently used popover presentation.
  std::optional<BOOL> _shouldUsePopover;

  // Timer tracking how long a `SuggestionType::kFetchingAmbientData` suggestion
  // was shown on the keyboard accessory bar. Reset once a batch of suggestions
  // without it is shown or the view disappears.
  std::optional<ElapsedTimer> _fetchingAmbientDataTimer;

  // The view with the suggestions in `FormInputAccessoryView`.
  FormSuggestionView* _formSuggestionView;

  // The view which contains `_formSuggestionView` and its mask.
  UIStackView* _formSuggestionContainerView;

  // True if non-empty suggestions are currently visible on screen.
  BOOL _suggestionsVisible;
}

@synthesize addressButtonHidden = _addressButtonHidden;
@synthesize creditCardButtonHidden = _creditCardButtonHidden;
@synthesize navigationDelegate = _navigationDelegate;
@synthesize passwordButtonHidden = _passwordButtonHidden;
@synthesize contentEditable = _contentEditable;
@synthesize mainFillingProduct = _mainFillingProduct;
@synthesize currentFieldId = _currentFieldId;

#pragma mark - Life Cycle

- (instancetype)initWithFormInputAccessoryViewControllerDelegate:
    (id<FormInputAccessoryViewControllerDelegate>)
        formInputAccessoryViewControllerDelegate {
  self = [super init];
  if (self) {
    _formInputAccessoryViewControllerDelegate =
        formInputAccessoryViewControllerDelegate;
    _keyboardWasClosed = YES;

    NSArray<UITrait>* traits = TraitCollectionSetForTraits(nil);
    [self registerForTraitChanges:traits
                       withAction:@selector(updateUIOnTraitChange)];
  }
  return self;
}

- (void)loadView {
  [self createFormInputAccessoryViewIfNeeded];

  self.view = self.formInputAccessoryView;

  if (IsBottomOmniboxAvailable()) {
    [self updateOmniboxTypingShieldVisibility];
  }
}

#pragma mark - UIViewController

- (void)viewWillAppear:(BOOL)animated {
  [super viewWillAppear:animated];

  [self.formInputAccessoryView layoutIfNeeded];

  [self.layoutGuideCenter referenceView:self.view
                              underName:kInputAccessoryViewLayoutGuide];
}

- (void)viewDidAppear:(BOOL)animated {
  [super viewDidAppear:animated];

  // `showScrollHint` will be set to YES only when `viewDidAppear` is called
  // from a state where the keyboard was previously closed, otherwise it will be
  // set to NO. `viewDidAppear` is called when they keyboard accessory remains
  // open after a user switches between fields on a form, but `viewDidDisappear`
  // is not, so `showScrollHint` will not be set to YES in that scenario.
  self.showScrollHint = _keyboardWasClosed;
  _keyboardWasClosed = NO;
}

- (void)viewDidDisappear:(BOOL)animated {
  [super viewDidDisappear:animated];

  [self recordFetchingAmbientDataDurationForSuggestions:@[]];

  // Exit the manual fill view, so that the next time the keyboard opens, it is
  // showing the keyboard and not the manual fill view.
  [self.formInputAccessoryViewControllerDelegate
      formInputAccessoryViewControllerReset:self];

  // Whether the keyboard was closed the next time the keyboard accessory opens.
  _keyboardWasClosed = YES;

  [self.layoutGuideCenter referenceView:nil
                              underName:kInputAccessoryViewLayoutGuide];
}

#pragma mark - Public

- (void)reset {
  [self resetAnimated:YES];
}

- (void)resetLoadingStates {
  [_formSuggestionView setActivityIndicatorEnabled:NO];
}

#pragma mark - FormInputAccessoryConsumer

- (void)showAccessorySuggestions:(NSArray<FormSuggestion*>*)suggestions {
  NSArray<FormSuggestion*>* validSuggestions =
      FilterValidSuggestions(suggestions);

  NSArray<FormSuggestion*>* truncatedSuggestions =
      TruncateSuggestionsIfNeeded(validSuggestions);

  BOOL hasSuggestions = truncatedSuggestions.count > 0;

  FormInputAccessoryViewSubitemGroup group;
  if (self.isContentEditable) {
    // When a `contenteditable` element is focused, manual fill buttons cannot
    // fill, so show navigation buttons as a fallback.
    group = FormInputAccessoryViewSubitemGroup::kNavigationButtons;
  } else if ([self hasSingleManualFillButton:hasSuggestions]) {
    group = FormInputAccessoryViewSubitemGroup::kExpandButton;
  } else {
    group = FormInputAccessoryViewSubitemGroup::kManualFillButtons;
  }
  [self.formInputAccessoryView showGroup:group];

  if ([ManualFillUtil
          manualFillDataTypeFromFillingProduct:_mainFillingProduct] ==
      manual_fill::ManualFillDataType::kOther) {
    self.formInputAccessoryView.manualFillButton.hidden = YES;
  }

  [self updateFormSuggestionView:truncatedSuggestions];
}

- (void)showNavigationButtons {
  [self.formInputAccessoryView
      showGroup:FormInputAccessoryViewSubitemGroup::kNavigationButtons];
  [self updateFormSuggestionView:@[]];
}

- (void)manualFillButtonPressed:(UIButton*)button {
  ManualFillDataType dataType =
      [ManualFillUtil manualFillDataTypeFromFillingProduct:_mainFillingProduct];
  LogManualFallbackEntryThroughExpandIcon(
      dataType, _formSuggestionView.suggestions.count);
  [self manualFillButtonPressed:button forDataType:dataType];
}

- (void)passwordManualFillButtonPressed:(UIButton*)button {
  base::RecordAction(base::UserMetricsAction("ManualFallback_OpenPassword"));
  [self manualFillButtonPressed:button
                    forDataType:ManualFillDataType::kCredential];
}

- (void)creditCardManualFillButtonPressed:(UIButton*)button {
  base::RecordAction(base::UserMetricsAction("ManualFallback_OpenCreditCard"));
  UMA_HISTOGRAM_COUNTS_100("ManualFallback.VisibleSuggestions.OpenCreditCards",
                           _formSuggestionView.suggestions.count);
  [self manualFillButtonPressed:button
                    forDataType:ManualFillDataType::kPaymentMethod];
}

- (void)addressManualFillButtonPressed:(UIButton*)button {
  base::RecordAction(base::UserMetricsAction("ManualFallback_OpenProfile"));
  [self manualFillButtonPressed:button
                    forDataType:ManualFillDataType::kAddress];
}

- (void)newOmniboxPositionIsBottom:(BOOL)isBottomOmnibox {
  _isBottomOmnibox = isBottomOmnibox;
  [self updateOmniboxTypingShieldVisibility];
}

- (void)keyboardHeightChanged:(CGFloat)newHeight oldHeight:(CGFloat)oldHeight {
  if (@available(iOS 26, *)) {
    // On iOS 26, this causes an issue when the keyboard accessory initially
    // appears, cause it to briefly go up and down by a pixel or 2 (like a
    // hiccup). This original issue (crbug.com/326590685) no longer seems to
    // happen on iOS 26, so we're not using this workaround on iOS 26.
    return;
  }

  if (newHeight < oldHeight) {
    // Add a quick animation to move the keyboard accessory view, which will
    // prevent it from moving if this is a quick flicker of the keyboard.
    [self verticalOffset:newHeight - oldHeight];
    [UIView animateWithDuration:0.1
                          delay:0.1
                        options:UIViewAnimationOptionCurveEaseInOut
                     animations:^{
                       [self verticalOffset:0];
                     }
                     completion:nil];
  } else if (newHeight > oldHeight) {
    // If the height is increasing, whether or not this was a flicker, we can
    // cancel the animations and offset to immediately return to the default
    // state.
    [self.formInputAccessoryView.layer removeAllAnimations];
    [self verticalOffset:0];
  }
}

#pragma mark - Getter

- (BOOL)isFormAccessoryVisible {
  if (self.isContentEditable) {
    return NO;
  }
  return !(self.addressButtonHidden && self.creditCardButtonHidden &&
           self.passwordButtonHidden &&
           _formSuggestionView.suggestions.count == 0);
}

#pragma mark - Setters

- (void)setPasswordButtonHidden:(BOOL)passwordButtonHidden {
  _passwordButtonHidden = passwordButtonHidden;
  self.brandingViewController.keyboardAccessoryVisible =
      self.formAccessoryVisible;
}

- (void)setAddressButtonHidden:(BOOL)addressButtonHidden {
  _addressButtonHidden = addressButtonHidden;
  self.brandingViewController.keyboardAccessoryVisible =
      self.formAccessoryVisible;
}

- (void)setCreditCardButtonHidden:(BOOL)creditCardButtonHidden {
  _creditCardButtonHidden = creditCardButtonHidden;
  self.brandingViewController.keyboardAccessoryVisible =
      self.formAccessoryVisible;
}

- (void)setIsContextMenuEnabled:(BOOL)isContextMenuEnabled {
  _isContextMenuEnabled = isContextMenuEnabled;
  _formSuggestionView.isContextMenuEnabled = isContextMenuEnabled;
}

- (void)setMutator:(id<FormInputAccessoryMutator>)mutator {
  if (_mutator == mutator) {
    return;
  }
  if (_suggestionsVisible) {
    [_mutator suggestionsVisibilityDidChange:NO];
  }
  _mutator = mutator;
  _formSuggestionView.mutator = mutator;
  if (_suggestionsVisible) {
    [_mutator suggestionsVisibilityDidChange:YES];
  }
}

#pragma mark - Actions

- (void)tapInsideRecognized:(id)sender {
  [self.formInputAccessoryViewControllerDelegate
      formInputAccessoryViewController:self
          didTapFormInputAccessoryView:self.formInputAccessoryView];
}

#pragma mark - Private

// Updates the gradient mask layout for the form suggestion view container.
- (void)updateFormSuggestionViewMaskLayout {
  CGFloat startPoint =
      [self isCompact]
          ? kFormSuggestionViewLayerMaskGradientStartPointCompact
          : kFormSuggestionViewLayerMaskGradientStartPointNonCompact;
  if (base::i18n::IsRTL()) {
    // Create a gradient in the reverse direction from the non RTL case below.
    self.formSuggestionViewMask.startPoint =
        CGPointMake(1.0 - kFormSuggestionViewLayerMaskGradientEndPoint, 0.0);
    self.formSuggestionViewMask.endPoint = CGPointMake(1.0 - startPoint, 0.0);
    self.formSuggestionViewMask.colors =
        @[ (id)[UIColor clearColor].CGColor, (id)[UIColor whiteColor].CGColor ];
  } else {
    self.formSuggestionViewMask.startPoint = CGPointMake(startPoint, 0.0);
    self.formSuggestionViewMask.endPoint =
        CGPointMake(kFormSuggestionViewLayerMaskGradientEndPoint, 0.0);
    self.formSuggestionViewMask.colors =
        @[ (id)[UIColor whiteColor].CGColor, (id)[UIColor clearColor].CGColor ];
  }
  _formSuggestionContainerView.layer.mask = self.formSuggestionViewMask;
}

// Returns whether to use the single manual fill button.
- (BOOL)hasSingleManualFillButton:(BOOL)hasSuggestions {
  ManualFillDataType dataType =
      [ManualFillUtil manualFillDataTypeFromFillingProduct:_mainFillingProduct];
  return hasSuggestions && (dataType != ManualFillDataType::kOther);
}

// Invoked after the user taps any of the `manual fill` buttons.
- (void)manualFillButtonPressed:(UIButton*)button
                    forDataType:(manual_fill::ManualFillDataType)dataType {
  // Hide the keyboard accessory while the expanded view is visible and not
  // presented in a popover.
  self.formInputAccessoryView.hidden = ![ManualFillUtil shouldUsePopover:self];

  [_formInputAccessoryViewControllerDelegate
      formInputAccessoryViewController:self
              didPressManualFillButton:button
                           forDataType:dataType];
}

// Resets this view to its original state. Can be animated.
- (void)resetAnimated:(BOOL)animated {
  self.formInputAccessoryView.hidden = NO;

  [_formSuggestionView resetContentInsetAndDelegateAnimated:animated];
  self.brandingViewController.keyboardAccessoryVisible =
      self.formAccessoryVisible;
}

// Returns the manual fill symbol used for the manual fill menu (input view VS
// popover).
UIImage* GetManualFillSymbol(id<UITraitEnvironment> trait_environment) {
  if ([ManualFillUtil shouldUsePopover:trait_environment]) {
    return SymbolWithPointSize(SymbolListBullet, kManualFillSymbolPointSize);
  }

  return SymbolWithPointSize(SymbolExpand, kSymbolActionPointSize);
}

// Creates formInputAccessoryView if not done yet.
- (void)createFormInputAccessoryViewIfNeeded {
  if (self.formInputAccessoryView) {
    return;
  }

  [self createFormSuggestionViewIfNeeded];

  ObservableFormInputAccessoryView* formInputAccessoryView =
      [[ObservableFormInputAccessoryView alloc] init];
  __weak __typeof(self) weakSelf = self;
  formInputAccessoryView.visibilityChangedCallback = ^{
    [weakSelf updateSuggestionsVisibility];
  };

  // Sets up leading view.
  self.leadingView = [[UIStackView alloc] init];
  self.leadingView.axis = UILayoutConstraintAxisHorizontal;

  [self addChildViewController:self.brandingViewController];
  [self.leadingView addArrangedSubview:self.brandingViewController.view];
  [self.brandingViewController didMoveToParentViewController:self];

  [self.leadingView addArrangedSubview:_formSuggestionContainerView];
  [_formSuggestionContainerView addArrangedSubview:_formSuggestionView];
  self.formSuggestionViewMask.frame = _formSuggestionContainerView.bounds;

  BOOL isTabletFormFactor =
      ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET;
  BOOL isCompact = [self isCompact];
  if (self.traitCollection.horizontalSizeClass !=
      UIUserInterfaceSizeClassUnspecified) {
    _shouldUsePopover = [ManualFillUtil shouldUsePopover:self];
  }

  UIImage* closeButtonSymbol =
      SymbolWithPointSize(SymbolKeyboardDown, kSymbolActionPointSize);

  [formInputAccessoryView
            setUpWithLeadingView:self.leadingView
              navigationDelegate:self.navigationDelegate
                manualFillSymbol:GetManualFillSymbol(self)
        passwordManualFillSymbol:SymbolWithPointSize(SymbolPassword,
                                                     kSymbolActionPointSize)
      creditCardManualFillSymbol:SymbolWithPointSize(SymbolCreditCard,
                                                     kSymbolActionPointSize)
         addressManualFillSymbol:SymbolWithPointSize(SymbolLocation,
                                                     kSymbolActionPointSize)
               closeButtonSymbol:closeButtonSymbol
              isTabletFormFactor:isTabletFormFactor
                       isCompact:isCompact];

  if (isCompact) {
    [formInputAccessoryView
        showGroup:FormInputAccessoryViewSubitemGroup::kNavigationButtons];
  }

  formInputAccessoryView.accessibilityViewIsModal = isCompact;

  self.brandingViewController.keyboardAccessoryVisible =
      self.formAccessoryVisible;

  // Adds tap recognizer.
  self.formInputAccessoryTapRecognizer = [[UITapGestureRecognizer alloc]
      initWithTarget:self
              action:@selector(tapInsideRecognized:)];
  self.formInputAccessoryTapRecognizer.cancelsTouchesInView = NO;
  [formInputAccessoryView
      addGestureRecognizer:self.formInputAccessoryTapRecognizer];

  formInputAccessoryView.passThroughTouchesEnabled =
      base::FeatureList::IsEnabled(kFormInputAccessoryPassThroughTouches);

  self.formInputAccessoryView = formInputAccessoryView;
}

// Populates `formSuggestionView` with the given suggestions.
- (void)updateFormSuggestionView:(NSArray<FormSuggestion*>*)suggestions {
  [self recordFetchingAmbientDataDurationForSuggestions:suggestions];
  [self createFormSuggestionViewIfNeeded];
  [self forceUserInterfaceStyle];

  __weak __typeof(self) weakSelf = self;
  auto completion = ^(BOOL finished) {
    // Disable the scroll hint once it's been shown once.
    if (finished) {
      weakSelf.showScrollHint = NO;
    }
  };
  [_formSuggestionView
          updateSuggestions:suggestions
             showScrollHint:self.showScrollHint
      accessoryTrailingView:self.formInputAccessoryView.trailingView
                 completion:completion];
  [self updateSuggestionsVisibility];
  // Check if the view is in the current hierarchy before performing the layout.
  if (self.formInputAccessoryView.window) {
    [self.formInputAccessoryView layoutIfNeeded];
    self.formSuggestionViewMask.frame = _formSuggestionContainerView.bounds;
  }
  self.brandingViewController.keyboardAccessoryVisible =
      self.formAccessoryVisible;
  [self announceVoiceOverMessageIfNeeded:[suggestions count]];
}

// Returns YES if non-empty suggestions are currently visible on screen.
- (BOOL)areSuggestionsVisibleOnScreen {
  FormInputAccessoryView* accessoryView = self.formInputAccessoryView;
  return accessoryView.window != nil && !accessoryView.hidden &&
         _formSuggestionView.window != nil && !_formSuggestionView.hidden &&
         !_formSuggestionContainerView.hidden &&
         _formSuggestionView.suggestions.count > 0;
}

// Re-evaluates whether suggestions are visible on screen and notifies the
// mutator on transitions.
- (void)updateSuggestionsVisibility {
  BOOL visible = [self areSuggestionsVisibleOnScreen];
  if (!_suggestionsVisible == !visible) {
    return;
  }
  _suggestionsVisible = visible;
  [self.mutator suggestionsVisibilityDidChange:visible];
}

// Tracks the duration `SuggestionType::kFetchingAmbientData` stays on the
// keyboard accessory bar.
- (void)recordFetchingAmbientDataDurationForSuggestions:
    (NSArray<FormSuggestion*>*)suggestions {
  if (ContainsFetchingAmbientDataSuggestion(suggestions)) {
    if (!_fetchingAmbientDataTimer.has_value()) {
      _fetchingAmbientDataTimer.emplace();
    }
    return;
  }

  if (_fetchingAmbientDataTimer.has_value()) {
    base::UmaHistogramMediumTimes(kFetchingAmbientDataShownToRemovedHistogram,
                                  _fetchingAmbientDataTimer->Elapsed());
    _fetchingAmbientDataTimer.reset();
  }
}

// Creates formSuggestionView if not done yet.
- (void)createFormSuggestionViewIfNeeded {
  if (!_formSuggestionView) {
    _formSuggestionView = [[FormSuggestionView alloc] init];
    _formSuggestionView.isContextMenuEnabled = _isContextMenuEnabled;
    _formSuggestionView.formSuggestionViewDelegate = self;
    _formSuggestionView.mutator = self.mutator;
    _formSuggestionView.layoutGuideCenter = self.layoutGuideCenter;
    _formSuggestionView.translatesAutoresizingMaskIntoConstraints = NO;
    [_formSuggestionView setIsCompact:[self isCompact]];

    _formSuggestionContainerView = [[FormSuggestionContainerView alloc] init];
    _formSuggestionContainerView.axis = UILayoutConstraintAxisHorizontal;

    // Put a mask on the formSuggestionView's container view so that the mask
    // doesn't move along with the scroll view.
    self.formSuggestionViewMask = [CAGradientLayer layer];
    [self updateFormSuggestionViewMaskLayout];
  }
}

// Sets up and posts the VoiceOver message that announces the presence of
// suggestions above the keyboard. The message should be announced when a new
// field enters edit mode and has suggestions available.
- (void)announceVoiceOverMessageIfNeeded:(int)suggestionCount {
  if (UIAccessibilityIsVoiceOverRunning() && suggestionCount > 0 &&
      self.lastAnnouncedFieldId != _currentFieldId) {
    std::u16string mainFillingProductString;
    switch (_mainFillingProduct) {
      case FillingProduct::kAddress:
        mainFillingProductString = l10n_util::GetPluralStringFUTF16(
            IDS_IOS_AUTOFILL_ADDRESS_OPTIONS_AVAILABLE_ACCESSIBILITY_ANNOUNCEMENT,
            suggestionCount);
        break;
      case FillingProduct::kPasskey:
        // Passkey suggestions are only fetched and displayed if conditional
        // passkey login is enabled. If conditional passkeys are disabled, we
        // should never receive passkey suggestions. If we do, trigger an
        // assertion. Otherwise, fall through to process the announcement.
        if (!IsConditionalPasskeyLoginEnabled()) {
          NOTREACHED();
        }
        [[fallthrough]];
      case FillingProduct::kPassword:
        mainFillingProductString = l10n_util::GetPluralStringFUTF16(
            IsConditionalPasskeyLoginEnabled()
                ? IDS_IOS_AUTOFILL_CREDENTIAL_OPTIONS_AVAILABLE_ACCESSIBILITY_ANNOUNCEMENT
                : IDS_IOS_AUTOFILL_PASSWORD_OPTIONS_AVAILABLE_ACCESSIBILITY_ANNOUNCEMENT,
            suggestionCount);
        break;
      case FillingProduct::kCreditCard:
      case FillingProduct::kIban:
        mainFillingProductString = l10n_util::GetPluralStringFUTF16(
            IDS_IOS_AUTOFILL_PAYMENT_METHOD_OPTIONS_AVAILABLE_ACCESSIBILITY_ANNOUNCEMENT,
            suggestionCount);
        break;
      case FillingProduct::kAutofillAi:
        if (!base::FeatureList::IsEnabled(
                autofill::features::kAutofillAiWithDataSchema)) {
          // Only allow kAutofillAi if the associated feature is enabled.
          NOTREACHED();
        }
        mainFillingProductString = l10n_util::GetPluralStringFUTF16(
            IDS_IOS_AUTOFILL_OPTIONS_AVAILABLE_ACCESSIBILITY_ANNOUNCEMENT,
            suggestionCount);
        break;
      case FillingProduct::kAutocomplete:
        mainFillingProductString = l10n_util::GetPluralStringFUTF16(
            IDS_IOS_AUTOFILL_AUTOCOMPLETE_OPTIONS_AVAILABLE_ACCESSIBILITY_ANNOUNCEMENT,
            suggestionCount);
        break;
      case FillingProduct::kMerchantPromoCode:
      case FillingProduct::kCompose:
      case FillingProduct::kLoyaltyCard:
      case FillingProduct::kIdentityCredential:
      case FillingProduct::kDataList:
      case FillingProduct::kOneTimePassword:
      case FillingProduct::kNone:
        // These FillingProduct types are currently not available
        // on iOS. Also, there shouldn't be suggestions of type `kNone`.
        NOTREACHED();
    }

    // VoiceOver message setup with
    // UIAccessibilitySpeechAttributeQueueAnnouncement attribute so it doesn't
    // interrupt another message.
    NSMutableDictionary* attributes = [NSMutableDictionary dictionary];
    [attributes setObject:@YES
                   forKey:UIAccessibilitySpeechAttributeQueueAnnouncement];
    NSMutableAttributedString* suggestionsVoiceOverMessage =
        [[NSMutableAttributedString alloc]
            initWithString:base::SysUTF16ToNSString(mainFillingProductString)
                attributes:attributes];

    UIAccessibilityPostNotification(UIAccessibilityAnnouncementNotification,
                                    suggestionsVoiceOverMessage);
  }
  self.lastAnnouncedFieldId = _currentFieldId;
}

- (void)updateOmniboxTypingShieldVisibility {
  if (!self.formInputAccessoryView) {
    return;
  }
  [self.formInputAccessoryView
      setOmniboxTypingShieldHeight:OmniboxTypingShieldHeight(
                                       _isBottomOmnibox, self.traitCollection)];
}

// Moves the main view down by a certain offset (negative offsets move the view
// up).
- (void)verticalOffset:(CGFloat)offset {
  self.formInputAccessoryView.transform =
      CGAffineTransformMakeTranslation(0, offset);
}

- (BOOL)isCompact {
  return IsCompactWidth(self.traitCollection);
}

// Updates the UI when any UITrait changes on the device.
- (void)updateUIOnTraitChange {
  if (IsBottomOmniboxAvailable()) {
    [self updateOmniboxTypingShieldVisibility];
  }

  if (self.traitCollection.horizontalSizeClass !=
      UIUserInterfaceSizeClassUnspecified) {
    BOOL isCompact = [self isCompact];
    [self.formInputAccessoryView setIsCompact:isCompact];
    self.formInputAccessoryView.accessibilityViewIsModal = isCompact;
    [_formSuggestionView setIsCompact:isCompact];
    [self updateFormSuggestionViewMaskLayout];

    BOOL shouldUsePopover = [ManualFillUtil shouldUsePopover:self];
    if (_shouldUsePopover != shouldUsePopover) {
      BOOL hadPreviousValue = _shouldUsePopover.has_value();
      _shouldUsePopover = shouldUsePopover;
      self.formInputAccessoryView.manualFillSymbol = GetManualFillSymbol(self);
      if (hadPreviousValue) {
        [self.formInputAccessoryViewControllerDelegate
            formInputAccessoryViewControllerReset:self];
      }
    }
  }

  [self forceUserInterfaceStyle];
}

- (void)forceUserInterfaceStyle {
  if (IsLiquidGlassEffectEnabled()) {
    // Normally, when using liquid glass, the user interface style is controlled
    // by the color of the background underneath the glass, to maximize
    // contrast. In this case, since a glass tint is used, the contrast is
    // maximized by forcing a user interface style which will contrast with the
    // tint color.
    _formSuggestionView.overrideUserInterfaceStyle =
        self.traitCollection.userInterfaceStyle;
    [self.formInputAccessoryView
        setSubviewsOverrideUserInterfaceStyle:self.traitCollection
                                                  .userInterfaceStyle];
  }
}

- (BOOL)isSuggestionAutofillAsync:(FormSuggestion*)formSuggestion {
  return [self.formInputAccessoryViewControllerDelegate
      formInputAccessoryViewController:self
             isSuggestionAutofillAsync:formSuggestion];
}

#pragma mark - FormSuggestionViewDelegate

- (void)formSuggestionView:(FormSuggestionView*)formSuggestionView
       didAcceptSuggestion:(FormSuggestion*)suggestion
                   atIndex:(NSInteger)index {
  if ([self isSuggestionAutofillAsync:suggestion]) {
    [formSuggestionView setActivityIndicatorEnabled:YES];
  }
  __weak FormSuggestionView* weakFormSuggestionView = formSuggestionView;
  [self.formSuggestionClient
      didSelectSuggestion:suggestion
                  atIndex:index
               completion:^{
                 [weakFormSuggestionView setActivityIndicatorEnabled:NO];
               }];
}

- (void)openSettingsForSuggestion:(FormSuggestion*)suggestion {
  [self.contextMenuHandler openSettingsForSuggestion:suggestion];
}

- (void)openEditForSuggestion:(FormSuggestion*)suggestion {
  [self.contextMenuHandler openEditForSuggestion:suggestion];
}

- (void)openSourcesForSuggestion:(FormSuggestion*)suggestion {
  [self.contextMenuHandler openSourcesForSuggestion:suggestion];
}

- (void)suppressPersonalContextSuggestion:(FormSuggestion*)suggestion {
  [self.contextMenuHandler suppressPersonalContextSuggestion:suggestion];
}

- (BOOL)hasSourcesForSuggestion:(FormSuggestion*)suggestion {
  return [self.contextMenuHandler hasSourcesForSuggestion:suggestion];
}

- (BOOL)canSuppressPersonalContextSuggestion:(FormSuggestion*)suggestion {
  return
      [self.contextMenuHandler canSuppressPersonalContextSuggestion:suggestion];
}

- (NSString*)formSuggestionView:(FormSuggestionView*)formSuggestionView
          usernameForSuggestion:(FormSuggestion*)suggestion {
  return [self.formInputAccessoryViewControllerDelegate
      formInputAccessoryViewController:self
                 usernameForSuggestion:suggestion];
}

- (BOOL)formSuggestionView:(FormSuggestionView*)formSuggestionView
            shouldShowRPId:(NSString*)rpId {
  return [self.formInputAccessoryViewControllerDelegate
      formInputAccessoryViewController:self
                        shouldShowRPId:rpId];
}

- (BOOL)isPersonalContextSuggestion:(FormSuggestion*)suggestion {
  return [self.contextMenuHandler isPersonalContextSuggestion:suggestion];
}

@end
