// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/ui/gemini_container_view_controller.h"

#import <algorithm>
#import <optional>

#import "base/check_op.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_intervention_view_controller.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_constants.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_controller.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/bwg/ui/gemini_container_zero_state_background_view.h"
#import "ios/chrome/browser/intelligence/bwg/ui/gemini_header_configurations.h"
#import "ios/chrome/browser/intelligence/bwg/ui/gemini_ui_utils.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/ui/intelligence_header_configuration.h"
#import "ios/chrome/browser/intelligence/ui/intelligence_header_view.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"

namespace {
// Small padding applied to all sides inside the container.
constexpr CGFloat kContainerPadding = 14.0;

// Text used to measure the minimized header as if it displayed both a title and
// a subtitle so the minimized detent height stays stable before task text
// arrives.
NSString* const kHeaderSizingPlaceholderText = @"Placeholder";

// Standard insets applied around the worklog and the intervention inside the
// container.
constexpr NSDirectionalEdgeInsets kActuationContainerInsets =
    NSDirectionalEdgeInsets{intelligence::actor::kSpacingLarge, 0,
                            intelligence::actor::kSpacingLarge, 0};
}  // namespace

@interface GeminiContainerViewController () <
    ActuationInterventionViewControllerDelegate,
    ActuationWorklogViewControllerDelegate,
    IntelligenceHeaderViewDelegate>
@end

@implementation GeminiContainerViewController {
  // The child view controller wrapping the actual Gemini UI provided by the
  // provider.
  UIViewController* _geminiViewController;
  // The child view controller displaying compact actuation status.
  ActuationWorklogViewController* _worklogViewController;
  // The child view controller displaying the actuation intervention, below
  // `_worklogViewController`.
  ActuationInterventionViewController* _interventionViewController;
  // Persistent native header view pinned to the top slot of the container.
  IntelligenceHeaderView* _headerView;
  // Offscreen header used to measure detent heights without mutating
  // `_headerView`.
  IntelligenceHeaderView* _sizingHeaderView;
  // Per-detent configurations for `_headerView`, or `nil` when hidden.
  GeminiHeaderConfigurations* _headerConfigurations;
  // Current sheet detent used to pick the displayed header configuration, if
  // received yet.
  std::optional<AssistantContainerDetent> _detent;
  // Wrapper view holding the Gemini UI and zero-state suggestions. This allows
  // to hide all of gemini UI without forcing a collapse with the default
  // handling of `hidden` by the stack view.
  UIView* _geminiContentView;
  // Stack view containing the zero-state and Gemini child views.
  UIStackView* _containerStack;
  // Background halo gradient view displayed when in zero-state.
  GeminiContainerZeroStateBackgroundView* _zeroStateBackgroundView;

  // Layout constraints pinning `_geminiContentView` to `self.view`.
  NSLayoutConstraint* _contentViewTopConstraint;
  NSLayoutConstraint* _contentViewLeadingConstraint;
  NSLayoutConstraint* _contentViewTrailingConstraint;
  NSLayoutConstraint* _contentViewBottomConstraint;
  // Top constraints positioning the worklog either below `_headerView` or at
  // the top inset of `self.view` when no container header is shown.
  NSLayoutConstraint* _worklogTopToHeaderConstraint;
  NSLayoutConstraint* _worklogTopToContainerConstraint;
  // Measured heights of the worklog and the intervention.
  NSLayoutConstraint* _worklogHeightConstraint;
  NSLayoutConstraint* _interventionHeightConstraint;
  // Pins the intervention to the bottom of `self.view`, lifted above the
  // keyboard while it has focus.
  NSLayoutConstraint* _interventionBottomConstraint;
  // Last keyboard end frame, in screen coordinates.
  CGRect _keyboardFrame;
  // Width at which `_interventionHeightConstraint` was last measured.
  CGFloat _interventionMeasurementWidth;
  // Pins `_geminiContentView` between the worklog and the intervention, instead
  // of `_contentViewTopConstraint` and `_contentViewBottomConstraint`, in
  // `ActuationWorklogDisplayModeExpanded`.
  NSArray<NSLayoutConstraint*>* _expandedContentViewConstraints;

  // Whether the container content has padding applied.
  BOOL _hasPadding;
  // Whether actuation is in progress.
  BOOL _actuationActive;
}

- (instancetype)initWithWorklogViewController:
                    (ActuationWorklogViewController*)worklogViewController
                   interventionViewController:
                       (ActuationInterventionViewController*)
                           interventionViewController {
  CHECK_EQ(worklogViewController == nil, interventionViewController == nil);
  self = [super initWithNibName:nil bundle:nil];
  if (self) {
    _worklogViewController = worklogViewController;
    _interventionViewController = interventionViewController;
    _hasPadding = YES;
  }
  return self;
}

- (void)viewDidLoad {
  [super viewDidLoad];

  NSNotificationCenter* defaultCenter = [NSNotificationCenter defaultCenter];
  [defaultCenter addObserver:self
                    selector:@selector(keyboardWillShow:)
                        name:UIKeyboardWillShowNotification
                      object:nil];
  [defaultCenter addObserver:self
                    selector:@selector(keyboardDidHide:)
                        name:UIKeyboardDidHideNotification
                      object:nil];

  _geminiContentView = [[UIView alloc] init];
  _geminiContentView.translatesAutoresizingMaskIntoConstraints = NO;
  [self.view addSubview:_geminiContentView];

  CGFloat initialPadding = _hasPadding ? kContainerPadding : 0.0;
  _contentViewTopConstraint =
      [_geminiContentView.topAnchor constraintEqualToAnchor:self.view.topAnchor
                                                   constant:initialPadding];
  _contentViewLeadingConstraint = [_geminiContentView.leadingAnchor
      constraintEqualToAnchor:self.view.leadingAnchor
                     constant:initialPadding];
  _contentViewTrailingConstraint = [_geminiContentView.trailingAnchor
      constraintEqualToAnchor:self.view.trailingAnchor
                     constant:-initialPadding];
  _contentViewBottomConstraint = [_geminiContentView.bottomAnchor
      constraintEqualToAnchor:self.view.bottomAnchor
                     constant:-initialPadding];
  [NSLayoutConstraint activateConstraints:@[
    _contentViewTopConstraint,
    _contentViewLeadingConstraint,
    _contentViewTrailingConstraint,
    _contentViewBottomConstraint,
  ]];

  _containerStack = [[UIStackView alloc] init];
  _containerStack.translatesAutoresizingMaskIntoConstraints = NO;
  _containerStack.axis = UILayoutConstraintAxisVertical;
  _containerStack.alignment = UIStackViewAlignmentFill;
  [_geminiContentView addSubview:_containerStack];
  AddSameConstraints(_containerStack, _geminiContentView);

  if (self.zeroStateViewController) {
    [self addZeroStateToContainer:_containerStack];
  }

  if (_geminiViewController) {
    [self addGeminiToContainer:_containerStack];
  }

  if (_worklogViewController) {
    [self addActuationSubviews];
    [defaultCenter addObserver:self
                      selector:@selector(keyboardWillChangeFrame:)
                          name:UIKeyboardWillChangeFrameNotification
                        object:nil];
  }
  // Adding last keeps `_headerView` above the opaque `worklogView` so circular
  // button drop shadows are not clipped.
  [self addHeaderView];
  // Applies the header and actuation state set before the view loaded.
  [self updateHeader];
  [self updateActuationLayout];
  [self reportActuationMediumHeight];
}

- (void)viewWillLayoutSubviews {
  [super viewWillLayoutSubviews];
  // The sheet's width changes with its detent, which changes how the
  // intervention wraps. Measuring before the layout pass applies the new height
  // in the same pass, instead of one frame late.
  if (_worklogViewController &&
      [self interventionWidth] != _interventionMeasurementWidth) {
    [self updateInterventionHeight];
  }
  // The sheet expands as the keyboard shows, changing the keyboard overlap.
  [self updateInterventionKeyboardLift];
}

#pragma mark - ActuationWorklogViewControllerDelegate

- (void)worklogViewControllerDidChangeHeight:
    (ActuationWorklogViewController*)viewController {
  [self updateActuationLayout];
  [self reportActuationMediumHeight];
}

- (void)worklogViewControllerDidRequestIntervention:
    (ActuationWorklogViewController*)viewController {
  [self.mutator containerDidRequestActuationIntervention];
}

#pragma mark - ActuationInterventionViewControllerDelegate

- (void)interventionViewControllerDidChangeHeight:
    (ActuationInterventionViewController*)viewController {
  [self updateActuationLayout];
  [self reportActuationMediumHeight];
}

#pragma mark - IntelligenceHeaderViewDelegate

- (void)headerView:(IntelligenceHeaderView*)headerView
    didTriggerItemWithIdentifier:(NSString*)identifier {
  [self.mutator containerDidTriggerHeaderItemWithIdentifier:identifier];
}

#pragma mark - GeminiContainerConsumer

- (void)setGeminiViewController:(UIViewController*)geminiViewController {
  if (_geminiViewController == geminiViewController) {
    return;
  }
  if (_geminiViewController.parentViewController == self) {
    [_geminiViewController willMoveToParentViewController:nil];
    [_geminiViewController.view removeFromSuperview];
    [_geminiViewController removeFromParentViewController];
  }
  _geminiViewController = geminiViewController;
  if (_containerStack && _geminiViewController) {
    [self addGeminiToContainer:_containerStack];
  }
}

- (void)setHeaderConfigurations:(GeminiHeaderConfigurations*)configurations
                         detent:(AssistantContainerDetent)detent {
  BOOL configurationsChanged = (_headerConfigurations != configurations);
  BOOL detentChanged = (_detent != detent);
  if (!configurationsChanged && !detentChanged) {
    return;
  }
  _headerConfigurations = configurations;
  _detent = detent;
  [self updateHeaderAndActuationLayout];
  if (configurationsChanged) {
    [self reportActuationMediumHeight];
  }
}

- (void)updateZeroStateVisibility:(BOOL)visible {
  self.zeroStateViewController.view.hidden = !visible;
  _zeroStateBackgroundView.hidden = !visible;
}

- (void)setWorklogDisplayMode:(ActuationWorklogDisplayMode)displayMode {
  if (_worklogViewController.displayMode == displayMode) {
    return;
  }
  _worklogViewController.displayMode = displayMode;
  [self updateActuationLayout];
}

- (void)setActuationActive:(BOOL)active {
  if (_actuationActive == active) {
    return;
  }
  _actuationActive = active;
  [self updateActuationLayout];
  // The children may have reported their height before actuation became active
  // (`ActorService` observer order is not guaranteed), in which case that
  // report was skipped. Re-send it now that it will be applied.
  [self reportActuationMediumHeight];
}

- (void)setHasPadding:(BOOL)hasPadding {
  if (_hasPadding == hasPadding) {
    return;
  }
  _hasPadding = hasPadding;
  [self updateLayoutConstraintsForPadding];
}

- (CGFloat)contentHeight {
  [self.view layoutIfNeeded];
  CGFloat padding = _hasPadding ? kContainerPadding : 0.0;
  CGFloat containerWidth = self.view.bounds.size.width;
  CGFloat contentWidth =
      containerWidth > 0 ? std::max(0.0, containerWidth - 2 * padding) : 0.0;
  CGSize targetSize =
      CGSizeMake(contentWidth, UILayoutFittingCompressedSize.height);
  CGFloat contentViewHeight =
      [_geminiContentView
            systemLayoutSizeFittingSize:targetSize
          withHorizontalFittingPriority:UILayoutPriorityRequired
                verticalFittingPriority:UILayoutPriorityFittingSizeLevel]
          .height;
  return contentViewHeight == 0 ? 0 : contentViewHeight + 2 * padding;
}

// TODO(crbug.com/581337477): Push the minimized height alongside the compact
// height so the minimized detent stays in sync with header height changes.
- (CGFloat)actuationMinimizedDetentHeight {
  // TODO(crbug.com/583897274): Remove the worklog fallback once the header is
  // extracted from `ActuationWorklogViewController`.
  CGFloat headerHeight =
      _headerConfigurations
          ? [self headerHeightForConfiguration:
                      [_headerConfigurations
                          configurationForDetent:AssistantContainerDetent::
                                                     kMinimized]
                               reserveTwoLines:YES]
          : [_worklogViewController
                heightForDisplayMode:ActuationWorklogDisplayModeMinimized];
  return [self containerHeightForActuationHeight:headerHeight];
}

#pragma mark - Private

// Adds `_headerView` pinned to the top of `self.view`, hidden until a
// configuration is applied for the active detent.
- (void)addHeaderView {
  _headerView = [[IntelligenceHeaderView alloc] initWithFrame:CGRectZero];
  _headerView.accessibilityIdentifier =
      kGeminiContainerHeaderAccessibilityIdentifier;
  _headerView.delegate = self;
  _headerView.hidden = YES;
  _headerView.translatesAutoresizingMaskIntoConstraints = NO;
  [self.view addSubview:_headerView];
  AddSameConstraintsToSidesWithInsets(
      _headerView, self.view, LayoutSides::kTop | LayoutSides::kHorizontal,
      NSDirectionalEdgeInsetsMake(kActuationContainerInsets.top, 0, 0, 0));
  // Keeps `_headerView` tightly fitted to its content height instead of
  // stretching vertically when `_geminiContentView` prefers a shorter height
  // in expanded actuation mode.
  NSLayoutConstraint* headerHeightConstraint =
      [_headerView.heightAnchor constraintEqualToConstant:0];
  headerHeightConstraint.priority = UILayoutPriorityRequired - 3;
  headerHeightConstraint.active = YES;
  if (_worklogViewController) {
    _worklogTopToHeaderConstraint = [_worklogViewController.view.topAnchor
        constraintEqualToAnchor:_headerView.bottomAnchor];
  }
}

// Returns the header configuration for the active detent, or `nil` when no
// detent or configuration is active.
- (IntelligenceHeaderConfiguration*)activeHeaderConfiguration {
  if (!_detent) {
    return nil;
  }
  return [_headerConfigurations configurationForDetent:*_detent];
}

// Updates `_headerView` and refreshes the actuation layout if header visibility
// changed while actuation is active.
- (void)updateHeaderAndActuationLayout {
  if (!self.viewLoaded) {
    return;
  }
  BOOL wasHidden = _headerView.hidden;
  [self updateHeader];
  if (_actuationActive && wasHidden != _headerView.hidden) {
    [self updateActuationLayout];
  }
}

// Applies the active detent's header configuration to `_headerView` and updates
// its visibility.
- (void)updateHeader {
  if (!self.viewLoaded) {
    return;
  }
  IntelligenceHeaderConfiguration* config = [self activeHeaderConfiguration];
  if (!config) {
    _headerView.hidden = YES;
    [_headerView reset];
    if (!_headerConfigurations) {
      _sizingHeaderView = nil;
    }
    return;
  }
  [_headerView applyConfiguration:config];
  _headerView.hidden = NO;
}

// Measures the fitting height of `configuration` using an offscreen sizing view
// so `_headerView` is not mutated. When `reserveTwoLines` is `YES`, substitutes
// placeholder text for empty title/subtitle so the measured height reserves two
// lines before task text arrives without clipping taller scripts.
- (CGFloat)headerHeightForConfiguration:
               (IntelligenceHeaderConfiguration*)configuration
                        reserveTwoLines:(BOOL)reserveTwoLines {
  if (!configuration) {
    return 0.0;
  }
  if (!_sizingHeaderView) {
    _sizingHeaderView =
        [[IntelligenceHeaderView alloc] initWithFrame:CGRectZero];
  }
  [_sizingHeaderView applyConfiguration:configuration];
  if (reserveTwoLines) {
    if (configuration.title.length == 0) {
      _sizingHeaderView.title = kHeaderSizingPlaceholderText;
    }
    if (configuration.subtitle.length == 0) {
      _sizingHeaderView.subtitle = kHeaderSizingPlaceholderText;
    }
  }
  CGFloat width = self.viewLoaded ? CGRectGetWidth(self.view.bounds) : 0.0;
  return [GeminiUIUtils contentHeightForView:_sizingHeaderView
                          withContainerWidth:width];
}

// Lays out the Gemini content, the worklog and the intervention for the
// actuation state. At the expanded mode, the Gemini content is between the
// worklog header (or `_headerView` when configured) and the intervention.
// Otherwise, it stays pinned to the container, hidden during actuation, since
// collapsing it would make the SDK lose its scroll position.
- (void)updateActuationLayout {
  if (!self.isViewLoaded || !_worklogViewController) {
    return;
  }
  BOOL hasHeader = [self activeHeaderConfiguration] != nil;
  ActuationWorklogDisplayMode mode = _worklogViewController.displayMode;
  BOOL expanded =
      _actuationActive && mode == ActuationWorklogDisplayModeExpanded;
  _geminiContentView.hidden = _actuationActive && !expanded;
  // When the container header is active, the worklog only renders its compact
  // step body while `_headerView` replaces minimized and expanded headers.
  // Collapsing the hidden worklog to 0pt below `_headerView` keeps
  // `_expandedContentViewConstraints` and `interventionView`'s top constraint
  // anchored flush below `_headerView`.
  _worklogViewController.view.hidden =
      !_actuationActive ||
      (hasHeader && mode != ActuationWorklogDisplayModeCompact);
  _interventionViewController.view.hidden =
      !_actuationActive || mode == ActuationWorklogDisplayModeMinimized;
  _worklogHeightConstraint.constant =
      _worklogViewController.view.hidden
          ? 0.0
          : [_worklogViewController heightForDisplayMode:mode];
  [self updateInterventionHeight];

  _worklogTopToContainerConstraint.active = !hasHeader;
  _worklogTopToHeaderConstraint.active = hasHeader;

  // Deactivates first to avoid transiently conflicting constraints.
  NSArray<NSLayoutConstraint*>* edgeConstraints =
      @[ _contentViewTopConstraint, _contentViewBottomConstraint ];
  if (expanded) {
    [NSLayoutConstraint deactivateConstraints:edgeConstraints];
    [NSLayoutConstraint activateConstraints:_expandedContentViewConstraints];
  } else {
    [NSLayoutConstraint deactivateConstraints:_expandedContentViewConstraints];
    [NSLayoutConstraint activateConstraints:edgeConstraints];
  }
}

// Updates content view layout constraints based on whether padding is applied.
- (void)updateLayoutConstraintsForPadding {
  if (!self.isViewLoaded) {
    return;
  }
  CGFloat padding = _hasPadding ? kContainerPadding : 0.0;
  _contentViewTopConstraint.constant = padding;
  _contentViewLeadingConstraint.constant = padding;
  _contentViewTrailingConstraint.constant = -padding;
  _contentViewBottomConstraint.constant = -padding;
}

// Returns the container height needed to fit `actuationHeight`, accounting for
// the insets applied above the worklog and below the intervention in
// `addActuationSubviews`.
- (CGFloat)containerHeightForActuationHeight:(CGFloat)actuationHeight {
  return actuationHeight + kActuationContainerInsets.top +
         kActuationContainerInsets.bottom;
}

// Reports the container height fitting the medium header (when configured),
// compact worklog, and the intervention below it, used for the medium detent.
- (void)reportActuationMediumHeight {
  if (!_actuationActive || !self.viewLoaded || !_worklogViewController) {
    return;
  }
  CGFloat headerHeight =
      [self headerHeightForConfiguration:
                [_headerConfigurations
                    configurationForDetent:AssistantContainerDetent::kMedium]
                         reserveTwoLines:NO];
  // TODO(crbug.com/583897274): Once `ActuationWorklogViewController` drops its
  // own header, `heightForDisplayMode:ActuationWorklogDisplayModeCompact` will
  // return only the compact body height.
  CGFloat actuationHeight =
      headerHeight +
      [_worklogViewController
          heightForDisplayMode:ActuationWorklogDisplayModeCompact] +
      [_interventionViewController
          fittingHeightForWidth:[self interventionWidth]];
  [self.mutator containerDidChangeActuationHeight:
                    [self containerHeightForActuationHeight:actuationHeight]];
}

// Returns the width of the intervention, which spans `self.view` within
// `kActuationContainerInsets`.
- (CGFloat)interventionWidth {
  return CGRectGetWidth(self.view.bounds) - kActuationContainerInsets.leading -
         kActuationContainerInsets.trailing;
}

// Fits `_interventionHeightConstraint` to the intervention at its width.
- (void)updateInterventionHeight {
  _interventionMeasurementWidth = [self interventionWidth];
  _interventionHeightConstraint.constant = [_interventionViewController
      fittingHeightForWidth:_interventionMeasurementWidth];
}

// Lifts the focused intervention above the keyboard, capped at the worklog to
// keep `_interventionBottomConstraint` satisfiable without affecting the sheet.
- (void)updateInterventionKeyboardLift {
  if (!_worklogViewController) {
    return;
  }
  CGFloat lift = 0;
  // Converting `_keyboardFrame` from screen coordinates requires a window.
  if (_actuationActive && self.view.window && !CGRectIsEmpty(_keyboardFrame) &&
      GetFirstResponderSubview(_interventionViewController.view)) {
    CGRect keyboardFrame =
        [self.view convertRect:_keyboardFrame
            fromCoordinateSpace:self.view.window.screen.coordinateSpace];
    CGFloat overlap =
        CGRectGetMaxY(self.view.bounds) - CGRectGetMinY(keyboardFrame);
    CGFloat actuationHeight = _worklogHeightConstraint.constant +
                              _interventionHeightConstraint.constant;
    CGFloat room = CGRectGetHeight(self.view.bounds) -
                   [self containerHeightForActuationHeight:actuationHeight];
    lift = std::max<CGFloat>(0, std::min(overlap, room));
  }
  _interventionBottomConstraint.constant =
      kActuationContainerInsets.bottom + lift;
}

// Adds the zero-state view controller to `containerStack`.
- (void)addZeroStateToContainer:(UIStackView*)containerStack {
  _zeroStateBackgroundView =
      [[GeminiContainerZeroStateBackgroundView alloc] init];
  _zeroStateBackgroundView.translatesAutoresizingMaskIntoConstraints = NO;
  _zeroStateBackgroundView.hidden = self.zeroStateViewController.view.hidden;
  [self.view insertSubview:_zeroStateBackgroundView
              belowSubview:_geminiContentView];
  AddSameConstraints(_zeroStateBackgroundView, self.view);

  [self addChildViewController:self.zeroStateViewController];
  [containerStack addArrangedSubview:self.zeroStateViewController.view];

  [self.zeroStateViewController didMoveToParentViewController:self];
}

// Adds the Gemini view controller to `containerStack`.
- (void)addGeminiToContainer:(UIStackView*)containerStack {
  [self addChildViewController:_geminiViewController];
  [containerStack addArrangedSubview:_geminiViewController.view];

  [_geminiViewController didMoveToParentViewController:self];
}

// Adds the worklog at the top and the intervention at the bottom of
// `self.view`, with heights measured by the container.
- (void)addActuationSubviews {
  [self addChildViewController:_worklogViewController];
  UIView* worklogView = _worklogViewController.view;
  worklogView.translatesAutoresizingMaskIntoConstraints = NO;
  [self.view addSubview:worklogView];
  AddSameConstraintsToSidesWithInsets(worklogView, self.view,
                                      LayoutSides::kHorizontal,
                                      kActuationContainerInsets);
  _worklogTopToContainerConstraint = [worklogView.topAnchor
      constraintEqualToAnchor:self.view.topAnchor
                     constant:kActuationContainerInsets.top];
  _worklogTopToContainerConstraint.active = YES;
  _worklogHeightConstraint =
      [worklogView.heightAnchor constraintEqualToConstant:0];
  _worklogHeightConstraint.active = YES;
  [_worklogViewController didMoveToParentViewController:self];

  [self addChildViewController:_interventionViewController];
  UIView* interventionView = _interventionViewController.view;
  interventionView.translatesAutoresizingMaskIntoConstraints = NO;
  [self.view addSubview:interventionView];
  AddSameConstraintsToSidesWithInsets(interventionView, self.view,
                                      LayoutSides::kHorizontal,
                                      kActuationContainerInsets);
  _interventionHeightConstraint =
      [interventionView.heightAnchor constraintEqualToConstant:0];
  // Optional, so that the intervention slides below the worklog and is clipped
  // when the sheet is too short for both.
  _interventionBottomConstraint = [self.view.bottomAnchor
      constraintEqualToAnchor:interventionView.bottomAnchor
                     constant:kActuationContainerInsets.bottom];
  _interventionBottomConstraint.priority = UILayoutPriorityRequired - 1;
  [NSLayoutConstraint activateConstraints:@[
    _interventionHeightConstraint,
    _interventionBottomConstraint,
    // Never overlaps the worklog.
    [interventionView.topAnchor
        constraintGreaterThanOrEqualToAnchor:worklogView.bottomAnchor],
  ]];
  [_interventionViewController didMoveToParentViewController:self];

  _expandedContentViewConstraints = @[
    [_geminiContentView.topAnchor
        constraintEqualToAnchor:worklogView.bottomAnchor],
    [_geminiContentView.bottomAnchor
        constraintEqualToAnchor:interventionView.topAnchor],
  ];

  // Set last, as loading the children's views reports their heights.
  _worklogViewController.delegate = self;
  _interventionViewController.delegate = self;
}

// Called right before the keyboard is shown.
- (void)keyboardWillShow:(NSNotification*)notification {
  // Focus may move to or from the intervention without a keyboard frame change.
  [self updateInterventionKeyboardLiftAlongsideKeyboard:notification];

  // Only proceed if the keyboard appeared because the view inside this
  // container or its subviews are the first responder.
  if (!GetFirstResponderSubview(self.view)) {
    return;
  }

  NSDictionary* userInfo = notification.userInfo;
  NSTimeInterval duration =
      [userInfo[UIKeyboardAnimationDurationUserInfoKey] doubleValue];
  UIViewAnimationCurve curve = static_cast<UIViewAnimationCurve>(
      [userInfo[UIKeyboardAnimationCurveUserInfoKey] integerValue]);
  [self.mutator containerKeyboardDidShowWithDuration:duration curve:curve];
}

// Called after the keyboard is hidden.
- (void)keyboardDidHide:(NSNotification*)notification {
  [self.mutator keyboardDidHide];
}

// Called before the keyboard shows, hides or changes frame.
- (void)keyboardWillChangeFrame:(NSNotification*)notification {
  _keyboardFrame =
      [notification.userInfo[UIKeyboardFrameEndUserInfoKey] CGRectValue];
  [self updateInterventionKeyboardLiftAlongsideKeyboard:notification];
}

// Updates the intervention's keyboard lift, animated alongside the keyboard
// change described by `notification`.
- (void)updateInterventionKeyboardLiftAlongsideKeyboard:
    (NSNotification*)notification {
  if (!_worklogViewController) {
    return;
  }
  CGFloat previousConstant = _interventionBottomConstraint.constant;
  [self updateInterventionKeyboardLift];
  // Leaves the layout of the Gemini SDK view out of the keyboard animation.
  if (_interventionBottomConstraint.constant == previousConstant) {
    return;
  }
  NSDictionary* userInfo = notification.userInfo;
  NSTimeInterval duration =
      [userInfo[UIKeyboardAnimationDurationUserInfoKey] doubleValue];
  // Shifts the keyboard curve into the options' curve bits to match its motion.
  UIViewAnimationOptions options =
      [userInfo[UIKeyboardAnimationCurveUserInfoKey] integerValue] << 16 |
      UIViewAnimationOptionBeginFromCurrentState;
  [UIView animateWithDuration:duration
                        delay:0
                      options:options
                   animations:^{
                     [self.view layoutIfNeeded];
                   }
                   completion:nil];
}

@end
