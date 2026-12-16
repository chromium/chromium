// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_view_controller.h"

#import "base/apple/foundation_util.h"
#import "base/format_macros.h"
#import "base/logging.h"
#import "base/memory/raw_ptr.h"
#import "components/favicon/core/large_icon_service.h"
#import "components/omnibox/common/omnibox_features.h"
#import "ios/chrome/browser/favicon/ui_bundled/favicon_attributes_provider.h"
#import "ios/chrome/browser/favicon/ui_bundled/favicon_attributes_with_payload.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/omnibox/model/suggestions/autocomplete_suggestion.h"
#import "ios/chrome/browser/omnibox/model/suggestions/suggest_action.h"
#import "ios/chrome/browser/omnibox/public/omnibox_constants.h"
#import "ios/chrome/browser/omnibox/public/omnibox_popup_accessibility_identifier_constants.h"
#import "ios/chrome/browser/omnibox/public/omnibox_ui_features.h"
#import "ios/chrome/browser/omnibox/ui/popup/carousel/carousel_item.h"
#import "ios/chrome/browser/omnibox/ui/popup/carousel/omnibox_popup_carousel_cell.h"
#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_mutator.h"
#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_touch_down_gesture_recognizer.h"
#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_util.h"
#import "ios/chrome/browser/omnibox/ui/popup/row/actions/omnibox_popup_actions_row_content_configuration.h"
#import "ios/chrome/browser/omnibox/ui/popup/row/actions/omnibox_popup_actions_row_delegate.h"
#import "ios/chrome/browser/omnibox/ui/popup/row/omnibox_popup_row_content_configuration.h"
#import "ios/chrome/browser/omnibox/ui/popup/row/omnibox_popup_row_delegate.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/shared/ui/elements/self_sizing_table_view.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/rtl_geometry.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/buttons/toolbar_configuration.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/common/ui/util/ui_util.h"

namespace {
const CGFloat kBottomPadding = 8.0;
const CGFloat kFooterHeight = 4.0;
/// Percentage of the suggestion height that needs to be visible in order to
/// consider the suggestion as visible.
const CGFloat kVisibleSuggestionThreshold = 0.6;
/// Minimum size of the fetched favicon for tiles.
const CGFloat kMinTileFaviconSize = 32.0f;
/// Maximum size of the fetched favicon for tiles.
const CGFloat kMaxTileFaviconSize = 48.0f;

/// Bottom padding for table view headers.
const CGFloat kHeaderPaddingBottom = 10.0f;
/// Leading and trailing padding for table view headers.
const CGFloat kHeaderPadding = 2.0f;
/// Top padding for table view headers.
const CGFloat kHeaderTopPadding = 16.0f;
/// The size for the close button.
const CGFloat kCloseButtonSize = 30.0f;
/// The alpha for the close button.
const CGFloat kCloseButtonAlpha = 0.6f;
/// The padding for the close button.
const CGFloat kCloseButtonPadding = 16.0f;
}  // namespace

@interface OmniboxPopupViewController () <
    OmniboxPopupActionsRowDelegate,
    OmniboxPopupCarouselCellDelegate,
    OmniboxPopupRowDelegate,
    OmniboxPopupTouchDownGestureRecognizerDelegate,
    SelfSizingTableViewDelegate,
    UITableViewDataSource,
    UITableViewDelegate>

/// Index path of currently highlighted row. The rows can be highlighted by
/// tapping and holding on them or by using arrow keys on a hardware keyboard.
@property(nonatomic, strong) NSIndexPath* highlightedIndexPath;

/// Flag that enables forwarding scroll events to the delegate. Disabled while
/// updating the cells to avoid defocusing the omnibox when the omnibox popup
/// changes size and table view issues a scroll event.
@property(nonatomic, assign) BOOL forwardsScrollEvents;

/// Keyboard frame used to compute the number of visible suggestions above the
/// keyboard in composebox.
@property(nonatomic, assign) CGRect keyboardFrame;

/// Alignment of omnibox text. Popup text should match this alignment.
@property(nonatomic, assign) NSTextAlignment alignment;

/// Semantic content attribute of omnibox text. Popup should match this
/// attribute. This is used by the new omnibox popup.
@property(nonatomic, assign)
    UISemanticContentAttribute semanticContentAttribute;

/// Estimated maximum number of visible suggestions.
/// Only updated in `newResultsAvailable` method, were the value is used.
@property(nonatomic, assign) NSUInteger visibleSuggestionCount;

/// Boolean to update visible suggestion count only once on event such as device
/// orientation change or multitasking window change, where multiple keyboard
/// and view updates are received.
@property(nonatomic, assign) BOOL shouldUpdateVisibleSuggestionCount;

/// Index of the suggestion group that contains the first suggestion to preview
/// and highlight.
@property(nonatomic, assign) NSUInteger preselectedMatchGroupIndex;

/// Provider used to fetch carousel favicons.
@property(nonatomic, strong)
    FaviconAttributesProvider* carouselAttributeProvider;

/// UITableViewCell displaying the most visited carousel in (Web and SRP) ZPS
/// state.
@property(nonatomic, strong) OmniboxPopupCarouselCell* carouselCell;

/// Flag that tracks if the carousel should be hidden. It is only true when we
/// show the carousel, then the user deletes every item in it before the UI has
/// updated.
@property(nonatomic, assign) BOOL shouldHideCarousel;

/// Cached `tableView.visibleContentSize.height` used in `viewDidLayoutSubviews`
/// to avoid infinite loop and redudant computation when updating table view's
/// content inset.
@property(nonatomic, assign) CGFloat cachedContentHeight;

/// Whether to show the omnibox in the bottom when the popup is open.
@property(nonatomic, assign) BOOL useBottomOmniboxInPopup;

@end

@implementation OmniboxPopupViewController {
  // The context in which the omnibox is presented.
  OmniboxPresentationContext _presentationContext;
  // Table view that displays the results.
  SelfSizingTableView* _tableView;
  // Close button.
  UIButton* _closeButton;
  // Top constraints for the table view.
  NSLayoutConstraint* _constraintTableToCloseButton;
  // The additional vertical insets for the content of the popup.
  UIEdgeInsets _additionalVerticalContentInset;
  raw_ptr<favicon::LargeIconService> _largeIconService;
  raw_ptr<LargeIconCache> _largeIconCache;
  // Passive gesture recognizer that triggers prerendering after a stationary
  // touch-down on a row. Only created when `kOmniboxPrerenderOnTouchDown` is
  // enabled.
  OmniboxPopupTouchDownGestureRecognizer* _touchDownPrerenderRecognizer;
}

- (instancetype)initWithPresentationContext:
    (OmniboxPresentationContext)presentationContext {
  if ((self = [super initWithNibName:nil bundle:nil])) {
    _presentationContext = presentationContext;
    _forwardsScrollEvents = YES;
    _preselectedMatchGroupIndex = 0;
    _visibleSuggestionCount = 0;
    _cachedContentHeight = 0;
    NSNotificationCenter* defaultCenter = [NSNotificationCenter defaultCenter];
    // Listen to keyboard frame change event to detect keyboard frame changes
    // (ex: when changing input method) to update the estimated number of
    // visible suggestions.
    [defaultCenter addObserver:self
                      selector:@selector(keyboardDidChangeFrame:)
                          name:UIKeyboardDidChangeFrameNotification
                        object:nil];

    // Listen to content size change to update the estimated number of visible
    // suggestions.
    [defaultCenter addObserver:self
                      selector:@selector(contentSizeDidChange:)
                          name:UIContentSizeCategoryDidChangeNotification
                        object:nil];
  }
  return self;
}

// Sets the additional vertical content inset for the suggestion list.
- (void)setAdditionalVerticalContentInset:
    (UIEdgeInsets)additionalVerticalContentInset {
  _additionalVerticalContentInset = additionalVerticalContentInset;
  [self updateTableViewForCurrentSizeClass];
}

- (void)toggleOmniboxDebuggerView {
  if (self.debugInfoViewController.viewIfLoaded.window) {
    [self dismissViewControllerAnimated:YES completion:nil];
  } else {
    [self showDebugUI];
  }
}

- (void)disconnect {
  if (_touchDownPrerenderRecognizer) {
    _touchDownPrerenderRecognizer.prerenderDelegate = nil;
    [_tableView removeGestureRecognizer:_touchDownPrerenderRecognizer];
    _touchDownPrerenderRecognizer = nil;
  }
  self.largeIconService = nullptr;
  self.largeIconCache = nullptr;
  _carouselAttributeProvider = nil;
}

#pragma mark - Getter/Setter

- (favicon::LargeIconService*)largeIconService {
  return _largeIconService.get();
}

- (void)setLargeIconService:(favicon::LargeIconService*)largeIconService {
  _largeIconService = largeIconService;
}

- (LargeIconCache*)largeIconCache {
  return _largeIconCache.get();
}

- (void)setLargeIconCache:(LargeIconCache*)largeIconCache {
  _largeIconCache = largeIconCache;
}

- (void)setHighlightedIndexPath:(NSIndexPath*)highlightedIndexPath {
  // Special case for highlight moving inside a carousel-style section.
  if (_highlightedIndexPath &&
      highlightedIndexPath.section == _highlightedIndexPath.section &&
      self.currentResult[highlightedIndexPath.section].displayStyle ==
          SuggestionGroupDisplayStyleCarousel) {
    // The highlight moved inside the section horizontally. No need to
    // unhighlight the previous row. Just notify the delegate.
    _highlightedIndexPath = highlightedIndexPath;
    [self didHighlightSelectedSuggestion];
    return;
  }

  // General case: highlighting moved between different rows.
  if (_highlightedIndexPath) {
    [self unhighlightRowAtIndexPath:_highlightedIndexPath];
  }
  _highlightedIndexPath = highlightedIndexPath;
  if (highlightedIndexPath) {
    [self highlightRowAtIndexPath:_highlightedIndexPath];
    [self didHighlightSelectedSuggestion];
  }
}

- (OmniboxPopupCarouselCell*)carouselCell {
  if (!_carouselCell) {
    _carouselCell = [[OmniboxPopupCarouselCell alloc] init];
    _carouselCell.delegate = self;
    _carouselCell.menuProvider = self.carouselMenuProvider;
  }
  return _carouselCell;
}

- (void)setUseBottomOmniboxInPopup:(BOOL)useBottomOmniboxInPopup {
  if (_useBottomOmniboxInPopup == useBottomOmniboxInPopup) {
    return;
  }

  _useBottomOmniboxInPopup = useBottomOmniboxInPopup;
  [self updateCloseButtonVisibility];
  [_tableView reloadData];
}

#pragma mark - View lifecycle

- (void)viewDidLoad {
  [super viewDidLoad];

  [self configureCarouselAttributeProvider];
  [self setupTableView];
  [self setupCloseButton];
  [self.view addSubview:_tableView];
  [self.view addSubview:_closeButton];

  AddSameConstraintsToSides(_tableView, self.view,
                            LayoutSides::kBottom | LayoutSides::kHorizontal);
  AddSameConstraintsToSidesWithInsets(
      _closeButton, self.view, LayoutSides::kTop | LayoutSides::kTrailing,
      NSDirectionalEdgeInsetsMake(kCloseButtonPadding, 0, 0,
                                  kCloseButtonPadding));
  AddSizeConstraints(_closeButton,
                     CGSizeMake(kCloseButtonSize, kCloseButtonSize));

  _constraintTableToCloseButton =
      [_tableView.topAnchor constraintEqualToAnchor:_closeButton.bottomAnchor];
  _constraintTableToCloseButton.priority = UILayoutPriorityRequired;

  [self updateCloseButtonVisibility];

  NSLayoutConstraint* constraintTableToContainerTop =
      [_tableView.topAnchor constraintEqualToAnchor:self.view.topAnchor];
  constraintTableToContainerTop.priority =
      _constraintTableToCloseButton.priority - 1;
  [NSLayoutConstraint activateConstraints:@[ constraintTableToContainerTop ]];

  // Initialize the same size as the parent view, autoresize will correct this.
  [self.view setFrame:CGRectZero];
  [self.view setAutoresizingMask:(UIViewAutoresizingFlexibleWidth |
                                  UIViewAutoresizingFlexibleHeight)];

  [self updateBackgroundColor];

  self.shouldUpdateVisibleSuggestionCount = YES;

  __weak __typeof__(self) weakSelf = self;
  [self
      registerForTraitChanges:
          @[ UITraitHorizontalSizeClass.class, UITraitVerticalSizeClass.class ]
                  withHandler:^(id<UITraitEnvironment> traitEnvironment,
                                UITraitCollection* previousCollection) {
                    [weakSelf updateUIOnTraitChangeWithPreviousCollection:
                                  previousCollection];
                  }];
}

- (void)viewDidAppear:(BOOL)animated {
  [super viewDidAppear:animated];
  [self adjustMarginsToMatchOmniboxWidth];
  [self updateCloseButtonVisibility];
}

- (void)viewWillTransitionToSize:(CGSize)size
       withTransitionCoordinator:
           (id<UIViewControllerTransitionCoordinator>)coordinator {
  [super viewWillTransitionToSize:size withTransitionCoordinator:coordinator];
  [_tableView setEditing:NO animated:NO];
  self.shouldUpdateVisibleSuggestionCount = YES;

  __weak __typeof__(self) weakSelf = self;

  [coordinator
      animateAlongsideTransition:^(
          id<UIViewControllerTransitionCoordinatorContext> context) {
        [weakSelf adjustMarginsToMatchOmniboxWidth];
      }
      completion:^(id<UIViewControllerTransitionCoordinatorContext>) {
        // Make sure the margins are correct after the animation.
        [weakSelf adjustMarginsToMatchOmniboxWidth];
      }];
}

- (void)adjustMarginsToMatchOmniboxWidth {
  // Prevent update when the frame is invalid, can happen during animation:
  // crbug.com/479184311.
  if (CGRectIsEmpty(_tableView.frame) || CGRectIsInfinite(_tableView.frame) ||
      isnan(_tableView.frame.size.width) ||
      isnan(_tableView.frame.size.height) || isnan(_tableView.frame.origin.x) ||
      isnan(_tableView.frame.origin.y)) {
    return;
  }

  // Adjust the carousel to be aligned with the omnibox textfield.
  UIEdgeInsets margins = self.carouselCell.layoutMargins;
  self.carouselCell.layoutMargins =
      UIEdgeInsetsMake(margins.top, 0, margins.bottom, 0);

  // Update the headers padding.
  for (NSInteger i = 0; i < _tableView.numberOfSections; ++i) {
    UITableViewHeaderFooterView* headerView =
        [_tableView headerViewForSection:i];
    [headerView setNeedsUpdateConfiguration];
  }

  // Update cells' configuration to realign the text to the omnibox.
  for (UITableViewCell* cell in _tableView.visibleCells) {
    if ([cell.contentConfiguration
            isKindOfClass:OmniboxPopupRowContentConfiguration.class]) {
      [cell setNeedsUpdateConfiguration];
    }
  }
}

#pragma mark - OmniboxPopupConsumer

- (void)updateMatches:(NSArray<id<AutocompleteSuggestionGroup>>*)result
    preselectedMatchGroupIndex:(NSInteger)groupIndex {
  DCHECK(groupIndex == 0 || groupIndex < (NSInteger)result.count);
  [_touchDownPrerenderRecognizer cancelPendingPrerender];
  self.shouldHideCarousel = NO;
  self.forwardsScrollEvents = NO;
  // Reset highlight state.
  self.highlightedIndexPath = nil;

  self.preselectedMatchGroupIndex = groupIndex;
  self.currentResult = result;

  [_tableView reloadData];

  self.forwardsScrollEvents = YES;
  id<AutocompleteSuggestion> firstSuggestionOfPreselectedGroup =
      [self suggestionAtIndexPath:[NSIndexPath indexPathForRow:0
                                                     inSection:groupIndex]];
  [self.mutator previewSuggestion:firstSuggestionOfPreselectedGroup
                    isFirstUpdate:YES];
}

/// Set text alignment for popup cells.
- (void)setTextAlignment:(NSTextAlignment)alignment {
  self.alignment = alignment;
}

- (void)setDebugInfoViewController:(UIViewController*)viewController {
  DCHECK(experimental_flags::IsOmniboxDebuggingEnabled());
  _debugInfoViewController = viewController;

  UITapGestureRecognizer* debugGestureRecognizer =
      [[UITapGestureRecognizer alloc] initWithTarget:self
                                              action:@selector(showDebugUI)];
#if TARGET_OS_SIMULATOR
  // One tap for easy trigger on simulator.
  debugGestureRecognizer.numberOfTapsRequired = 1;
#else
  debugGestureRecognizer.numberOfTapsRequired = 2;
#endif
  debugGestureRecognizer.numberOfTouchesRequired = 2;
  [self.view addGestureRecognizer:debugGestureRecognizer];
}

- (void)newResultsAvailable {
  if (self.shouldUpdateVisibleSuggestionCount) {
    [self updateVisibleSuggestionCount];
  }
  [self.mutator
      requestResultsWithVisibleSuggestionCount:self.visibleSuggestionCount];
}

#pragma mark - OmniboxKeyboardDelegate

- (BOOL)canPerformKeyboardAction:(OmniboxKeyboardAction)keyboardAction {
  id<UIContentConfiguration> configuration =
      [self contentConfigurationAtIndexPath:self.highlightedIndexPath];

  // Highlighted cell is an action row.
  if ([configuration
          isKindOfClass:OmniboxPopupActionsRowContentConfiguration.class]) {
    auto actionConfiguration =
        base::apple::ObjCCastStrict<OmniboxPopupActionsRowContentConfiguration>(
            configuration);
    if ([actionConfiguration canPerformKeyboardAction:keyboardAction]) {
      return YES;
    };
  }

  using enum OmniboxKeyboardAction;
  switch (keyboardAction) {
    case kUpArrow:
    case kDownArrow:
      return YES;
    case kLeftArrow:
    case kRightArrow:
      if (self.carouselCell.isHighlighted) {
        return [self.carouselCell canPerformKeyboardAction:keyboardAction];
      }
      return NO;
    case kReturnKey:
      return [self canPerformReturnKeyAction];
  }
}

- (void)performKeyboardAction:(OmniboxKeyboardAction)keyboardAction {
  DCHECK([self canPerformKeyboardAction:keyboardAction]);

  UITableViewCell* cell =
      [_tableView cellForRowAtIndexPath:self.highlightedIndexPath];

  BOOL isActionsRowCell = [cell.contentConfiguration
      isKindOfClass:OmniboxPopupActionsRowContentConfiguration.class];
  if (isActionsRowCell) {
    OmniboxPopupActionsRowContentConfiguration* configuration =
        base::apple::ObjCCastStrict<OmniboxPopupActionsRowContentConfiguration>(
            cell.contentConfiguration);
    if ([configuration canPerformKeyboardAction:keyboardAction]) {
      [configuration performKeyboardAction:keyboardAction];
      cell.contentConfiguration = configuration;
      return;
    }
  }

  using enum OmniboxKeyboardAction;
  switch (keyboardAction) {
    case kUpArrow:
      [self highlightPreviousSuggestion];
      break;
    case kDownArrow:
      [self highlightNextSuggestion];
      break;
    case kLeftArrow:
    case kRightArrow:
      if (self.carouselCell.isHighlighted) {
        DCHECK(self.highlightedIndexPath.section ==
               [_tableView indexPathForCell:self.carouselCell].section);

        [self.carouselCell performKeyboardAction:keyboardAction];
        NSInteger highlightedTileIndex = self.carouselCell.highlightedTileIndex;
        if (highlightedTileIndex == NSNotFound) {
          self.highlightedIndexPath = nil;
        } else {
          self.highlightedIndexPath =
              [NSIndexPath indexPathForRow:highlightedTileIndex
                                 inSection:self.highlightedIndexPath.section];
        }
      }
      break;
    case kReturnKey:
      [self performReturnKeyAction];
  }
}

#pragma mark OmniboxKeyboardDelegate Private

- (void)highlightPreviousSuggestion {
  NSIndexPath* path = self.highlightedIndexPath;
  if (path == nil) {
    // If there is a section above `preselectedMatchGroupIndex` select the last
    // suggestion of this section.
    if (self.preselectedMatchGroupIndex > 0 &&
        self.currentResult.count > self.preselectedMatchGroupIndex - 1) {
      NSInteger sectionAbovePreselectedGroup =
          self.preselectedMatchGroupIndex - 1;
      NSIndexPath* suggestionIndex = [NSIndexPath
          indexPathForRow:(NSInteger)self
                              .currentResult[sectionAbovePreselectedGroup]
                              .suggestions.count -
                          1
                inSection:sectionAbovePreselectedGroup];
      if ([self suggestionAtIndexPath:suggestionIndex]) {
        self.highlightedIndexPath = suggestionIndex;
      }
    }
    return;
  }

  id<AutocompleteSuggestionGroup> suggestionGroup =
      self.currentResult[self.highlightedIndexPath.section];
  BOOL isCurrentHighlightedRowFirstInSection =
      suggestionGroup.displayStyle == SuggestionGroupDisplayStyleCarousel ||
      (path.row == 0);

  if (isCurrentHighlightedRowFirstInSection) {
    NSInteger previousSection = path.section - 1;
    NSInteger previousSectionCount =
        (previousSection >= 0)
            ? [_tableView numberOfRowsInSection:previousSection]
            : 0;
    BOOL prevSectionHasItems = previousSectionCount > 0;
    if (prevSectionHasItems) {
      path = [NSIndexPath indexPathForRow:previousSectionCount - 1
                                inSection:previousSection];
    } else {
      // Can't move up from first row. Call the delegate again so that the
      // inline autocomplete text is set again (in case the user exited the
      // inline autocomplete).
      [self didHighlightSelectedSuggestion];
      return;
    }
  } else {
    path = [NSIndexPath indexPathForRow:path.row - 1 inSection:path.section];
  }

  [_tableView scrollToRowAtIndexPath:path
                    atScrollPosition:UITableViewScrollPositionNone
                            animated:NO];

  self.highlightedIndexPath = path;
}

- (void)highlightNextSuggestion {
  if (!self.highlightedIndexPath) {
    NSIndexPath* preselectedSuggestionIndex =
        [NSIndexPath indexPathForRow:0
                           inSection:self.preselectedMatchGroupIndex];
    if ([self suggestionAtIndexPath:preselectedSuggestionIndex]) {
      self.highlightedIndexPath = preselectedSuggestionIndex;
    }
    return;
  }

  NSIndexPath* path = self.highlightedIndexPath;
  id<AutocompleteSuggestionGroup> suggestionGroup =
      self.currentResult[self.highlightedIndexPath.section];
  BOOL isCurrentHighlightedRowLastInSection =
      suggestionGroup.displayStyle == SuggestionGroupDisplayStyleCarousel ||
      path.row == [_tableView numberOfRowsInSection:path.section] - 1;
  if (isCurrentHighlightedRowLastInSection) {
    NSInteger nextSection = path.section + 1;
    BOOL nextSectionHasItems =
        [_tableView numberOfSections] > nextSection &&
        [_tableView numberOfRowsInSection:nextSection] > 0;

    if (nextSectionHasItems) {
      path = [NSIndexPath indexPathForRow:0 inSection:nextSection];
    } else {
      // Can't go below last row. Call the delegate again so that the inline
      // autocomplete text is set again (in case the user exited the inline
      // autocomplete).
      [self didHighlightSelectedSuggestion];
      return;
    }
  } else {
    path = [NSIndexPath indexPathForRow:path.row + 1 inSection:path.section];
  }

  [_tableView scrollToRowAtIndexPath:path
                    atScrollPosition:UITableViewScrollPositionNone
                            animated:NO];

  // There is a row below, move highlight there.
  self.highlightedIndexPath = path;
}

- (void)highlightRowAtIndexPath:(NSIndexPath*)indexPath {
  if (self.currentResult[indexPath.section].displayStyle ==
      SuggestionGroupDisplayStyleCarousel) {
    indexPath = [NSIndexPath indexPathForRow:0 inSection:indexPath.section];
  }
  UITableViewCell* cell = [_tableView cellForRowAtIndexPath:indexPath];
  [cell setHighlighted:YES animated:NO];
}

- (void)unhighlightRowAtIndexPath:(NSIndexPath*)indexPath {
  if (self.currentResult[indexPath.section].displayStyle ==
      SuggestionGroupDisplayStyleCarousel) {
    indexPath = [NSIndexPath indexPathForRow:0 inSection:indexPath.section];
  }
  UITableViewCell* cell = [_tableView cellForRowAtIndexPath:indexPath];
  [cell setHighlighted:NO animated:NO];
}

- (void)didHighlightSelectedSuggestion {
  id<AutocompleteSuggestion> suggestion =
      [self suggestionAtIndexPath:self.highlightedIndexPath];
  DCHECK(suggestion);
  [self.mutator previewSuggestion:suggestion isFirstUpdate:NO];
}

/// Whether the Return/Enter action can be performed.
- (BOOL)canPerformReturnKeyAction {
  if (self.highlightedIndexPath) {
    id<AutocompleteSuggestion> suggestion =
        [self suggestionAtIndexPath:self.highlightedIndexPath];
    return suggestion != nil;
  }
  return NO;
}

/// Performs Return/Enter action.
- (void)performReturnKeyAction {
  CHECK([self canPerformReturnKeyAction], kOmniboxRefactoringNotFatalUntil);
  id<AutocompleteSuggestion> suggestion =
      [self suggestionAtIndexPath:self.highlightedIndexPath];
  NSInteger absoluteRow =
      [self absoluteRowIndexForIndexPath:self.highlightedIndexPath];
  [self.mutator selectSuggestion:suggestion inRow:absoluteRow];
}

#pragma mark - OmniboxPopupRowDelegate

- (void)omniboxPopupRowWithConfiguration:
            (OmniboxPopupRowContentConfiguration*)configuration
         didTapTrailingButtonAtIndexPath:(NSIndexPath*)indexPath {
  id<AutocompleteSuggestion> suggestion =
      [self suggestionAtIndexPath:indexPath];
  if (suggestion != configuration.suggestion || !suggestion) {
    return;
  }
  [self.mutator tapTrailingButtonOnSuggestion:suggestion inRow:indexPath.row];
}

- (void)omniboxPopupRowWithConfiguration:
            (OmniboxPopupRowContentConfiguration*)configuration
    didUpdateAccessibilityActionsAtIndexPath:(NSIndexPath*)indexPath {
  id<AutocompleteSuggestion> suggestion =
      [self suggestionAtIndexPath:indexPath];
  if (suggestion != configuration.suggestion) {
    return;
  }
  // Actions reference the configuration that created them. When applying a
  // new configuration to the content view, also update the actions to avoid
  // retaining the old configuration.
  UITableViewCell* cell = [_tableView cellForRowAtIndexPath:indexPath];
  cell.accessibilityCustomActions = configuration.accessibilityCustomActions;
}

#pragma mark - OmniboxPopupActionsRowDelegate

- (void)omniboxPopupRowActionSelectedWithConfiguration:
            (OmniboxPopupActionsRowContentConfiguration*)configuration
                                                action:(SuggestAction*)action {
  id<AutocompleteSuggestion> suggestion =
      [self suggestionAtIndexPath:configuration.indexPath];

  CHECK(suggestion == configuration.suggestion);

  [self.mutator selectSuggestionAction:action
                            suggestion:suggestion
                                 inRow:configuration.indexPath.row];
}

- (void)tableView:(UITableView*)tableView
      willDisplayCell:(UITableViewCell*)cell
    forRowAtIndexPath:(NSIndexPath*)indexPath {
  if ([cell.contentConfiguration
          isKindOfClass:OmniboxPopupRowContentConfiguration.class]) {
    cell.accessibilityIdentifier = [OmniboxPopupAccessibilityIdentifierHelper
        accessibilityIdentifierForRowAtIndexPath:indexPath];
  }
}

- (BOOL)tableView:(UITableView*)tableView
    shouldHighlightRowAtIndexPath:(NSIndexPath*)indexPath {
  return YES;
}

- (void)tableView:(UITableView*)tableView
    didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
  NSUInteger row = indexPath.row;
  NSUInteger section = indexPath.section;

  // In rare cases when the device is slow, user might be able to tap a
  // suggestion row twice before the event is being delivered. In this case, on
  // the second touch, the popup will already be cleared, but the table view
  // will still dispatch a didSelectRowAtIndexPath event for a non-existent
  // index path. Ignore these double touches.
  if (section >= self.currentResult.count ||
      row >= self.currentResult[indexPath.section].suggestions.count) {
    return;
  }
  NSInteger absoluteRow = [self absoluteRowIndexForIndexPath:indexPath];
  [self.mutator selectSuggestion:[self suggestionAtIndexPath:indexPath]
                           inRow:absoluteRow];
}

- (CGFloat)tableView:(UITableView*)tableView
    heightForHeaderInSection:(NSInteger)section {
  BOOL hasTitle = self.currentResult[section].title.length > 0;
  return hasTitle ? UITableViewAutomaticDimension : FLT_MIN;
}

- (CGFloat)tableView:(UITableView*)tableView
    heightForFooterInSection:(NSInteger)section {
  // Don't show the footer on the last section, to not increase the size of the
  // popup on iPad.
  if (section == (tableView.numberOfSections - 1)) {
    return FLT_MIN;
  }

  // When most visited tiles are enabled, only allow section separator under the
  // verbatim suggestion.
  if (section > 0) {
    return FLT_MIN;
  }

  return kFooterHeight;
}

- (UIView*)tableView:(UITableView*)tableView
    viewForFooterInSection:(NSInteger)section {
  // Do not show footer for the last section
  if (section == (tableView.numberOfSections - 1)) {
    return nil;
  }
  // Do not show footer when there is a header for the next section.
  if (self.currentResult[section + 1].title.length > 0) {
    return nil;
  }

  UIView* footer = [[UIView alloc] init];
  footer.backgroundColor = tableView.backgroundColor;
  UIView* hairline = [[UIView alloc]
      initWithFrame:CGRectMake(0, 0, tableView.bounds.size.width,
                               2 / tableView.window.screen.scale)];

  hairline.backgroundColor =
      [UIColor colorNamed:ShouldApplyOmniboxPopoutLayout(self)
                              ? kOmniboxPopoutSuggestionRowSeparatorColor
                              : kOmniboxSuggestionRowSeparatorColor];
  [footer addSubview:hairline];
  hairline.autoresizingMask = UIViewAutoresizingFlexibleWidth;

  return footer;
}

#pragma mark - UITableViewDataSource

- (NSInteger)numberOfSectionsInTableView:(UITableView*)tableView {
  return self.currentResult.count;
}

- (NSInteger)tableView:(UITableView*)tableView
    numberOfRowsInSection:(NSInteger)section {
  switch (self.currentResult[section].displayStyle) {
    case SuggestionGroupDisplayStyleDefault:
      return self.currentResult[section].suggestions.count;
    case SuggestionGroupDisplayStyleCarousel:
      if (self.shouldHideCarousel) {
        return 0;
      }

      // The carousel displays suggestions on one row.
      return 1;
  }
}

- (BOOL)tableView:(UITableView*)tableView
    canEditRowAtIndexPath:(NSIndexPath*)indexPath {
  // iOS doesn't check -numberOfRowsInSection before checking
  // -canEditRowAtIndexPath in a reload call. If `indexPath.row` is too large,
  // simple return `NO`.
  if ((NSUInteger)indexPath.row >=
      self.currentResult[indexPath.section].suggestions.count) {
    return NO;
  }

  if (self.currentResult[indexPath.section].displayStyle ==
      SuggestionGroupDisplayStyleCarousel) {
    return NO;
  }

  return [self.currentResult[indexPath.section].suggestions[indexPath.row]
      supportsDeletion];
}

- (void)tableView:(UITableView*)tableView
    commitEditingStyle:(UITableViewCellEditingStyle)editingStyle
     forRowAtIndexPath:(NSIndexPath*)indexPath {
  DCHECK_LT((NSUInteger)indexPath.row,
            self.currentResult[indexPath.section].suggestions.count);
  id<AutocompleteSuggestion> suggestion =
      [self suggestionAtIndexPath:indexPath];
  DCHECK(suggestion);
  if (editingStyle == UITableViewCellEditingStyleDelete) {
    [self.mutator selectSuggestionForDeletion:suggestion inRow:indexPath.row];
  }
}

- (CGFloat)tableView:(UITableView*)tableView
    heightForRowAtIndexPath:(NSIndexPath*)indexPath {
  return UITableViewAutomaticDimension;
}

- (UIView*)tableView:(UITableView*)tableView
    viewForHeaderInSection:(NSInteger)section {
  NSString* title = self.currentResult[section].title;
  if (!title) {
    return nil;
  }

  UITableViewHeaderFooterView* header =
      [tableView dequeueReusableHeaderFooterViewWithIdentifier:
                     NSStringFromClass([UITableViewHeaderFooterView class])];

  UIListContentConfiguration* contentConfiguration =
      header.defaultContentConfiguration;

  contentConfiguration.text = title;
  contentConfiguration.textProperties.font =
      [UIFont systemFontOfSize:14 weight:UIFontWeightSemibold];
  contentConfiguration.textProperties.color =
      [UIColor colorNamed:kTextSecondaryColor];
  contentConfiguration.textProperties.transform =
      UIListContentTextTransformUppercase;
  contentConfiguration.directionalLayoutMargins = NSDirectionalEdgeInsetsMake(
      kHeaderTopPadding, kHeaderPadding, kHeaderPaddingBottom, kHeaderPadding);

  __weak __typeof__(self) weakSelf = self;
  UITableViewHeaderFooterViewConfigurationUpdateHandler configurationUpdater =
      ^void(__kindof UITableViewHeaderFooterView* headerView,
            UIViewConfigurationState* state) {
        __typeof__(self) strongSelf = weakSelf;
        if (!strongSelf) {
          return;
        }
        // Inset the header to match the omnibox width, similar to
        // `adjustMarginsToMatchOmniboxWidth` method.
        CGFloat leadingPadding = kHeaderPadding;
        if (ShouldApplyOmniboxPopoutLayout(strongSelf)) {
          CGRect omniboxFrame = [strongSelf.layoutGuideCenter
              frameOfReferencedViewUnderName:kTopOmniboxGuide
                             convertedToView:strongSelf.view];
          leadingPadding += CGRectGetMinX(omniboxFrame);
        }

        UIListContentConfiguration* configurationCopy =
            (UIListContentConfiguration*)headerView.contentConfiguration;
        configurationCopy.directionalLayoutMargins =
            NSDirectionalEdgeInsetsMake(kHeaderTopPadding, leadingPadding,
                                        kHeaderPaddingBottom, kHeaderPadding);
        headerView.contentConfiguration = configurationCopy;
      };
  header.contentConfiguration = contentConfiguration;
  header.configurationUpdateHandler = configurationUpdater;
  return header;
}

- (void)tableView:(UITableView*)tableView
    didEndDisplayingCell:(UITableViewCell*)cell
       forRowAtIndexPath:(NSIndexPath*)indexPath {
  // Action in suggest buttons respond to touch-up events which could be
  // triggered after the cell was removed (see b/350911243).
  // Remove the delegate from a cell when it is no longer visible, ensuring that
  // actions are not dispatched for stale cells.
  BOOL isActionsRowCell = [cell.contentConfiguration
      isKindOfClass:OmniboxPopupActionsRowContentConfiguration.class];

  if (!isActionsRowCell) {
    return;
  }

  OmniboxPopupActionsRowContentConfiguration* configuration =
      base::apple::ObjCCastStrict<OmniboxPopupActionsRowContentConfiguration>(
          cell.contentConfiguration);

  configuration.delegate = nil;
}

/// Customize the appearance of table view cells.
- (UITableViewCell*)tableView:(UITableView*)tableView
        cellForRowAtIndexPath:(NSIndexPath*)indexPath {
  DCHECK_LT((NSUInteger)indexPath.row,
            self.currentResult[indexPath.section].suggestions.count);

  switch (self.currentResult[indexPath.section].displayStyle) {
    case SuggestionGroupDisplayStyleDefault: {
      id<AutocompleteSuggestion> suggestion =
          self.currentResult[indexPath.section].suggestions[indexPath.row];

      UITableViewCell* cell;
      OmniboxPopupRowContentConfiguration* configuration;

      if (suggestion.actionsInSuggest.count > 0) {
        cell = [_tableView dequeueReusableCellWithIdentifier:
                               OmniboxPopupActionsRowCellReuseIdentifier
                                                forIndexPath:indexPath];
        configuration =
            [OmniboxPopupActionsRowContentConfiguration cellConfiguration];
      } else {
        cell = [_tableView
            dequeueReusableCellWithIdentifier:OmniboxPopupRowCellReuseIdentifier
                                 forIndexPath:indexPath];
        configuration = [OmniboxPopupRowContentConfiguration cellConfiguration];
      }

      DCHECK(cell);
      DCHECK(configuration);
      configuration.refineQueryArrowDirectionDown =
          self.useBottomOmniboxInPopup;
      configuration.suggestion = suggestion;
      configuration.delegate = self;
      configuration.indexPath = indexPath;
      configuration.showSeparator =
          (NSUInteger)indexPath.row <
          self.currentResult[indexPath.section].suggestions.count - 1;
      configuration.semanticContentAttribute = self.semanticContentAttribute;
      configuration.faviconRetriever = self.faviconRetriever;
      configuration.imageRetriever = self.imageRetriever;
      configuration.presentationContext = _presentationContext;

      [cell setContentConfiguration:configuration];
      cell.backgroundConfiguration =
          [UIBackgroundConfiguration clearConfiguration];
      return cell;
    }
    case SuggestionGroupDisplayStyleCarousel: {
      NSArray<CarouselItem*>* carouselItems = [self
          carouselItemsFromSuggestionGroup:self.currentResult[indexPath.section]
                            groupIndexPath:indexPath];
      [self.carouselCell setupWithCarouselItems:carouselItems];
      for (CarouselItem* item in carouselItems) {
        [self fetchFaviconForCarouselItem:item];
      }
      return self.carouselCell;
    }
  }
}

#pragma mark - SelfSizingTableViewDelegate

- (void)tableViewContentSizeDidChange:(CGSize)contentSize {
  CGFloat height = _tableView.intrinsicContentSize.height;
  self.preferredContentSize = CGSizeMake(contentSize.width, height);
}

#pragma mark - OmniboxPopupCarouselCellDelegate

- (void)carouselCellDidChangeItemCount:(OmniboxPopupCarouselCell*)carouselCell {
  if (carouselCell.tileCount == 0) {
    // Hide the carousel row.
    self.shouldHideCarousel = YES;
    NSInteger carouselSection =
        [_tableView indexPathForCell:self.carouselCell].section;
    [_tableView deleteRowsAtIndexPaths:@[ [NSIndexPath
                                           indexPathForRow:0
                                                 inSection:carouselSection] ]
                      withRowAnimation:UITableViewRowAnimationAutomatic];
    [self resetHighlighting];
    return;
  }

  if (self.highlightedIndexPath.section !=
      [_tableView indexPathForCell:self.carouselCell].section) {
    return;
  }

  // Defensively update highlightedIndexPath, because the highlighted tile might
  // have been removed.
  NSInteger highlightedTileIndex = self.carouselCell.highlightedTileIndex;
  if (highlightedTileIndex == NSNotFound) {
    [self resetHighlighting];
  } else {
    self.highlightedIndexPath =
        [NSIndexPath indexPathForRow:highlightedTileIndex
                           inSection:self.highlightedIndexPath.section];
  }
}

- (void)carouselCell:(OmniboxPopupCarouselCell*)carouselCell
    didTapCarouselItem:(CarouselItem*)carouselItem {
  id<AutocompleteSuggestion> suggestion =
      [self suggestionAtIndexPath:carouselItem.indexPath];
  DCHECK(suggestion);

  NSInteger absoluteRow =
      [self absoluteRowIndexForIndexPath:carouselItem.indexPath];
  [self.mutator selectSuggestion:suggestion inRow:absoluteRow];
}

#pragma mark - Internal API methods

/// Reset the highlighting to the first suggestion when it's available. Reset
/// to nil otherwise.
- (void)resetHighlighting {
  if (self.currentResult.firstObject.suggestions.count > 0) {
    self.highlightedIndexPath = [NSIndexPath indexPathForRow:0 inSection:0];
  } else {
    self.highlightedIndexPath = nil;
  }
}

/// Updates the color of the background based on the incognito-ness and the size
/// class.
- (void)updateBackgroundColor {
  if (ShouldApplyOmniboxPopoutLayout(self)) {
    UIColor* primaryBackgroundColor =
        [UIColor colorNamed:kPrimaryBackgroundColor];
    self.view.backgroundColor = primaryBackgroundColor;
    _tableView.backgroundColor = primaryBackgroundColor;
    return;
  }

  self.view.backgroundColor = [UIColor clearColor];
  _tableView.backgroundColor = [UIColor clearColor];
}

#pragma mark - OmniboxPopupTouchDownGestureRecognizerDelegate

- (void)touchDownGestureRecognizer:
            (OmniboxPopupTouchDownGestureRecognizer*)recognizer
    detectedPrerenderGestureAtIndexPath:(NSIndexPath*)indexPath {
  if (!IsOmniboxPrerenderOnTouchDownEnabled()) {
    return;
  }
  NSUInteger section = indexPath.section;
  NSUInteger row = indexPath.row;
  NSArray<id<AutocompleteSuggestionGroup>>* currentResult = self.currentResult;
  if (section >= currentResult.count) {
    return;
  }
  id<AutocompleteSuggestionGroup> group = currentResult[section];
  if (group.displayStyle != SuggestionGroupDisplayStyleDefault ||
      row >= group.suggestions.count) {
    return;
  }
  NSInteger absoluteRow = [self absoluteRowIndexForIndexPath:indexPath];
  [self.mutator prerenderSuggestion:group.suggestions[row] inRow:absoluteRow];
}

#pragma mark - UIScrollViewDelegate

- (void)scrollViewWillBeginDragging:(UIScrollView*)scrollView {
  [_touchDownPrerenderRecognizer cancelPendingPrerender];
}

- (void)scrollViewDidScroll:(UIScrollView*)scrollView {
  if (!scrollView.dragging) {
    return;
  }

  [_touchDownPrerenderRecognizer cancelPendingPrerender];

  if (self.forwardsScrollEvents) {
    [self.mutator onScroll];
  }

  [_tableView deselectRowAtIndexPath:_tableView.indexPathForSelectedRow
                            animated:NO];
}

#pragma mark - Keyboard events

- (void)keyboardDidChangeFrame:(NSNotification*)notification {
  CGRect keyboardFrame =
      [notification.userInfo[UIKeyboardFrameEndUserInfoKey] CGRectValue];
    if (!CGRectEqualToRect(self.keyboardFrame, keyboardFrame)) {
      self.keyboardFrame = keyboardFrame;
      self.shouldUpdateVisibleSuggestionCount = YES;
    }
}

#pragma mark - Content size events

- (void)contentSizeDidChange:(NSNotification*)notification {
  self.shouldUpdateVisibleSuggestionCount = YES;
}

- (BOOL)hasContent {
  return _tableView.numberOfSections > 0 &&
         [_tableView numberOfRowsInSection:0] > 0;
}

#pragma mark - CarouselItemConsumer

- (void)deleteCarouselItem:(CarouselItem*)carouselItem {
  [self.carouselCell deleteCarouselItem:carouselItem];
}

#pragma mark - Private Methods

- (BOOL)showCloseButton {
  BOOL allowedInContext =
      _presentationContext != OmniboxPresentationContext::kComposebox &&
      _presentationContext != OmniboxPresentationContext::kLensOverlay;
  return _useBottomOmniboxInPopup && IsPortrait(self.view.window) &&
         allowedInContext;
}

- (void)updateCloseButtonVisibility {
  _constraintTableToCloseButton.active = [self showCloseButton];
  _closeButton.hidden = ![self showCloseButton];
}

- (void)configureCarouselAttributeProvider {
  if (self.largeIconService) {
    _carouselAttributeProvider = [[FaviconAttributesProvider alloc]
        initWithFaviconSize:kMaxTileFaviconSize
             minFaviconSize:kMinTileFaviconSize
           largeIconService:self.largeIconService];
    _carouselAttributeProvider.cache = self.largeIconCache;
  }
}

- (void)setupTableView {
  _tableView =
      [[SelfSizingTableView alloc] initWithFrame:CGRectZero
                                           style:UITableViewStyleGrouped];
  _tableView.translatesAutoresizingMaskIntoConstraints = NO;
  _tableView.delegate = self;
  _tableView.contentSizeDelegate = self;
  _tableView.dataSource = self;

  _tableView.accessibilityIdentifier =
      kOmniboxPopupTableViewAccessibilityIdentifier;
  _tableView.insetsContentViewsToSafeArea = YES;

  // Table configuration.
  _tableView.allowsMultipleSelectionDuringEditing = NO;
  _tableView.separatorStyle = UITableViewCellSeparatorStyleNone;
  _tableView.separatorInset = UIEdgeInsetsZero;
  if ([_tableView respondsToSelector:@selector(setLayoutMargins:)]) {
    [_tableView setLayoutMargins:UIEdgeInsetsZero];
  }
  _tableView.contentInsetAdjustmentBehavior =
      UIScrollViewContentInsetAdjustmentAutomatic;

  [self updateTableViewForCurrentSizeClass];

  _tableView.sectionHeaderHeight = 0.1;
  _tableView.estimatedRowHeight = 0;

  _tableView.rowHeight = UITableViewAutomaticDimension;
  _tableView.estimatedRowHeight = kOmniboxPopupCellMinimumHeight;

  [_tableView registerClass:[UITableViewCell class]
      forCellReuseIdentifier:OmniboxPopupRowCellReuseIdentifier];
  [_tableView registerClass:[UITableViewCell class]
      forCellReuseIdentifier:OmniboxPopupActionsRowCellReuseIdentifier];
  [_tableView registerClass:[UITableViewHeaderFooterView class]
      forHeaderFooterViewReuseIdentifier:NSStringFromClass(
                                             [UITableViewHeaderFooterView
                                                 class])];

  _tableView.sectionHeaderTopPadding = 0;

  if (IsOmniboxPrerenderOnTouchDownEnabled()) {
    _touchDownPrerenderRecognizer =
        [[OmniboxPopupTouchDownGestureRecognizer alloc] init];
    _touchDownPrerenderRecognizer.prerenderDelegate = self;
    [_tableView addGestureRecognizer:_touchDownPrerenderRecognizer];
  }
}

- (void)setupCloseButton {
  _closeButton = [UIButton buttonWithType:UIButtonTypeSystem];
  _closeButton.translatesAutoresizingMaskIntoConstraints = NO;
  UIImageSymbolConfiguration* symbolConfiguration = [UIImageSymbolConfiguration
      configurationWithPointSize:kCloseButtonSize
                          weight:UIImageSymbolWeightRegular
                           scale:UIImageSymbolScaleMedium];
  UIImage* buttonImage = SymbolWithPalette(
      SymbolWithConfiguration(SymbolXMarkCircleFill, symbolConfiguration), @[
        [[UIColor tertiaryLabelColor]
            colorWithAlphaComponent:kCloseButtonAlpha],
        [UIColor tertiarySystemFillColor]
      ]);
  [_closeButton setImage:buttonImage forState:UIControlStateNormal];

  [_closeButton addTarget:self
                   action:@selector(closeButtonTapped)
         forControlEvents:UIControlEventTouchUpInside];
  _closeButton.accessibilityIdentifier =
      kOmniboxPopupCloseButtonAccessibilityIdentifier;
}

- (void)closeButtonTapped {
  [self.mutator closeButtonTapped];
}

/// Returns suggestion at `indexPath` if available.
- (id<AutocompleteSuggestion>)suggestionAtIndexPath:(NSIndexPath*)indexPath {
  if (indexPath.section < 0 || indexPath.row < 0) {
    return nil;
  }
  if (!self.currentResult || self.currentResult.count == 0 ||
      self.currentResult.count <= (NSUInteger)indexPath.section ||
      self.currentResult[indexPath.section].suggestions.count <=
          (NSUInteger)indexPath.row) {
    return nil;
  }
  return self.currentResult[indexPath.section].suggestions[indexPath.row];
}

/// Returns the UIContentConfiguration at `indexPath` if available.
- (id<UIContentConfiguration>)contentConfigurationAtIndexPath:
    (NSIndexPath*)indexPath {
  UITableViewCell* cell = [_tableView cellForRowAtIndexPath:indexPath];
  return cell.contentConfiguration;
}

/// Returns the absolute row number for `indexPath`, counting every row in every
/// section above. Used for logging.
- (NSInteger)absoluteRowIndexForIndexPath:(NSIndexPath*)indexPath {
  if (![self suggestionAtIndexPath:indexPath]) {
    return NSNotFound;
  }
  NSInteger rowCount = 0;
  // For each section above `indexPath` add the number of row used by the
  // section.
  for (NSInteger i = 0; i < indexPath.section; ++i) {
    rowCount += [_tableView numberOfRowsInSection:i];
  }
  switch (self.currentResult[indexPath.section].displayStyle) {
    case SuggestionGroupDisplayStyleDefault:
      return rowCount + indexPath.row;
    case SuggestionGroupDisplayStyleCarousel:
      return rowCount;
  }
}

/// Updates `visibleSuggestionCount` which is an approximation of the number of
/// visible suggestions above the keyboard.
- (void)updateVisibleSuggestionCount {
  // Compute the keyboard overlap with the popup.
  CGRect tableViewFrameInWindow =
      [_tableView convertRect:_tableView.bounds
            toCoordinateSpace:_tableView.window.coordinateSpace];
  CGRect keyboardOverlapRect =
      CGRectIntersection(tableViewFrameInWindow, self.keyboardFrame);
  CGFloat keyboardOverlapHeight =
      CGRectIsEmpty(keyboardOverlapRect) ? 0 : keyboardOverlapRect.size.height;

  // When something covers the popup at the top, its height is added to
  // `tableView.contentInset.top` in `setAdditionalVerticalContentInset:`. This
  // is the case with top composebox where suggestions are flowing below the top
  // composebox.
  CGFloat topOccludedHeight = _tableView.contentInset.top;
  // When something covers the popup at the bottom, its height is added to
  // `tableView.contentInset.bottom` in `setAdditionalVerticalContentInset:`.
  // This is the case with bottom composebox. The height is added as inset so
  // the user can still scroll to suggestions covered by the composebox.
  CGFloat bottomOccludedHeight =
      keyboardOverlapHeight + _tableView.contentInset.bottom;

  // Visible height of the table view.
  CGFloat visibleTableViewHeight = CGRectGetHeight(_tableView.bounds) -
                                   topOccludedHeight - bottomOccludedHeight;

  // Use font size to estimate the size of a omnibox search suggestion.
  CGFloat fontSizeHeight = [@"T" sizeWithAttributes:@{
                             NSFontAttributeName : [UIFont
                                 preferredFontForTextStyle:UIFontTextStyleBody]
                           }]
                               .height;
  // Add padding to the estimated row height and set its minimum to be at
  // `kOmniboxPopupCellMinimumHeight`.
  CGFloat estimatedRowHeight =
      MAX(fontSizeHeight + 2 * kBottomPadding, kOmniboxPopupCellMinimumHeight);
  CGFloat visibleRows = visibleTableViewHeight / estimatedRowHeight;
  // A row is considered visible if `kVisibleSuggestionTreshold` percent of its
  // height is visible.
  self.visibleSuggestionCount =
      floor(visibleRows + (1.0 - kVisibleSuggestionThreshold));
  self.shouldUpdateVisibleSuggestionCount = NO;
}

- (NSArray<CarouselItem*>*)
    carouselItemsFromSuggestionGroup:(id<AutocompleteSuggestionGroup>)group
                      groupIndexPath:(NSIndexPath*)groupIndexPath {
  NSMutableArray* carouselItems =
      [[NSMutableArray alloc] initWithCapacity:group.suggestions.count];
  for (NSUInteger i = 0; i < group.suggestions.count; ++i) {
    id<AutocompleteSuggestion> suggestion = group.suggestions[i];
    NSIndexPath* itemIndexPath =
        [NSIndexPath indexPathForRow:i inSection:groupIndexPath.section];
    CarouselItem* item = [[CarouselItem alloc] init];
    item.title = suggestion.text.string;
    item.indexPath = itemIndexPath;
    item.URL = suggestion.destinationUrl;
    [carouselItems addObject:item];
  }
  return carouselItems;
}

- (void)fetchFaviconForCarouselItem:(CarouselItem*)carouselItem {
  __weak OmniboxPopupCarouselCell* weakCell = self.carouselCell;
  __weak CarouselItem* weakItem = carouselItem;

  void (^completion)(FaviconAttributes*) = ^(FaviconAttributes* attributes) {
    OmniboxPopupCarouselCell* strongCell = weakCell;
    CarouselItem* strongItem = weakItem;
    if (!strongCell || !strongItem) {
      return;
    }

    strongItem.faviconAttributes = attributes;
    [strongCell updateCarouselItem:strongItem];
  };

  [self.carouselAttributeProvider
      fetchFaviconAttributesForURL:carouselItem.URL.gurl
                        completion:completion];
}

- (void)showDebugUI {
  [self presentViewController:self.debugInfoViewController
                     animated:YES
                   completion:nil];
}

// Updates table view insets and margins based on the current size class.
- (void)updateTableViewForCurrentSizeClass {
  CGFloat bottomInset = _additionalVerticalContentInset.bottom;
  if (ShouldApplyOmniboxPopoutLayout(self)) {
    bottomInset += kBottomPadding;
    _tableView.tableFooterView =
        [[UIView alloc] initWithFrame:CGRectMake(0, 0, 0, FLT_MIN)];
    [_tableView setDirectionalLayoutMargins:NSDirectionalEdgeInsetsMake(
                                                kOmniboxPopupTopPadding, 0,
                                                kBottomPadding, 0)];
  } else {
    [_tableView setDirectionalLayoutMargins:NSDirectionalEdgeInsetsMake(
                                                0, 0, kBottomPadding, 0)];
  }
  _tableView.contentInset = UIEdgeInsetsMake(
      kOmniboxPopupTopPadding + _additionalVerticalContentInset.top, 0,
      bottomInset, 0);
  [_tableView setContentOffset:CGPointMake(0, -_tableView.contentInset.top)
                      animated:YES];
  self.shouldUpdateVisibleSuggestionCount = YES;
}

// Update the view controller's background color and notifies `delegate` when a
// UITrait has been changed.
- (void)updateUIOnTraitChangeWithPreviousCollection:
    (UITraitCollection*)previousCollection {
  BOOL layoutChange = ShouldApplyOmniboxPopoutLayout(previousCollection) !=
                      ShouldApplyOmniboxPopoutLayout(self.traitCollection);
  if (!layoutChange) {
    return;
  }
  [self updateBackgroundColor];
  [self updateTableViewForCurrentSizeClass];
  [self updateCloseButtonVisibility];
  [self adjustMarginsToMatchOmniboxWidth];
  [self.mutator onTraitCollectionChange];
}

@end
