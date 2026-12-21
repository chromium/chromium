// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/tab_grid/base_grid/ui/base_grid_view_controller.h"

#import <optional>

#import "base/apple/foundation_util.h"
#import "base/check_op.h"
#import "base/debug/dump_without_crashing.h"
#import "base/ios/block_types.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/notreached.h"
#import "base/numerics/safe_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/commerce/ui_bundled/price_card/price_card_data_source.h"
#import "ios/chrome/browser/commerce/ui_bundled/price_card/price_card_item.h"
#import "ios/chrome/browser/drag_and_drop/model/drag_item_util.h"
#import "ios/chrome/browser/intelligence/actor/ui/actor_close_tab_confirmation_alert.h"
#import "ios/chrome/browser/menu/public/menu_histograms.h"
#import "ios/chrome/browser/shared/model/url/url_util.h"
#import "ios/chrome/browser/shared/public/commands/tab_grid_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_group_confirmation_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/rtl_geometry.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/tab_switcher/tab_grid/base_grid/suggested_actions/suggested_actions_delegate.h"
#import "ios/chrome/browser/tab_switcher/tab_grid/base_grid/suggested_actions/suggested_actions_grid_cell.h"
#import "ios/chrome/browser/tab_switcher/tab_grid/base_grid/suggested_actions/suggested_actions_view_controller.h"
#import "ios/chrome/browser/tab_switcher/tab_grid/base_grid/ui/base_grid_mediator_items_provider.h"
#import "ios/chrome/browser/tab_switcher/tab_grid/base_grid/ui/base_grid_view_controller+Testing.h"
#import "ios/chrome/browser/tab_switcher/tab_grid/base_grid/ui/base_grid_view_controller+subclassing.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_collection_drag_drop_handler.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_collection_drag_drop_metrics.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_cell.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_empty_view.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_header.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_item_identifier.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_layout.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_view_controller_mutator.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/group_grid_cell.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_context_menu/tab_context_menu_provider.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/transitions/tab_grid_transition_item.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/transitions/tab_grid_transition_layout.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_group_item.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_snapshot_and_favicon.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_switcher_item.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_switcher_item_snapshot_and_favicon_data_source.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_utils.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/common/ui/util/ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/public/provider/chrome/browser/raccoon/raccoon_api.h"
#import "ios/web/public/web_state_id.h"
#import "ui/base/l10n/l10n_util.h"

using base::apple::ObjCCast;
using base::apple::ObjCCastStrict;

class ScopedScrollingTimeLogger {
 public:
  ScopedScrollingTimeLogger() : start_(base::TimeTicks::Now()) {}
  ~ScopedScrollingTimeLogger() {
    base::TimeDelta duration = base::TimeTicks::Now() - start_;
    base::UmaHistogramTimes("IOS.TabSwitcher.TimeSpentScrolling", duration);
  }

 private:
  base::TimeTicks start_;
};

namespace {
NSString* const kCellIdentifier = @"GridCellIdentifier";
NSString* const kGroupCellIdentifier = @"GroupGridCellIdentifier";

CGFloat const kCellMaxHeightForEmptyThumbnailCenteredPortraitLayout = 275;

// Threshold when dragging a cell through the far side of another cell in which
// it should be considered a reorder instead of a highlight preview to
// create/add to a group.
// TODO(crbug.com/450613202): Define a fixed point margin for different device
// size support.
constexpr CGFloat kDragReorderMargin = 0.2;

// Returns the accessibility identifier to set on a GroupGridCell when
// positioned at the given index.
NSString* GroupGridCellAccessibilityIdentifier(NSUInteger index) {
  return [NSString
      stringWithFormat:@"%@%ld", kGroupGridCellIdentifierPrefix, index];
}

// The entry direction of a cell drag into a neighboring cell.
typedef NS_ENUM(NSInteger, DragEntrySide) {
  DragEntrySideNone,
  DragEntrySideRight,
  DragEntrySideLeft,
  DragEntrySideDown,
  DragEntrySideUp
};

}  // namespace

@interface BaseGridViewController () <GridCellDelegate,
                                      GroupGridCellDelegate,
                                      SuggestedActionsViewControllerDelegate,
                                      UICollectionViewDropDelegate,
                                      UIPointerInteractionDelegate>
// A collection view of items in a grid format.
@property(nonatomic, weak) UICollectionView* collectionView;
// The collection view's data source.
@property(nonatomic, strong) GridDiffableDataSource* diffableDataSource;
// Identifier of the selected item. This should only be used for lookup or
// equality checks, in that it is usually not possible to fetch its images
// (favicon, snapshot). Use the GridItemIdentifier from the data source that
// matches instead.
@property(nonatomic, strong) GridItemIdentifier* selectedItemIdentifier;
// Index of the selected item.
@property(nonatomic, readonly) NSUInteger selectedIndex;
// Animator to show or hide the empty state.
@property(nonatomic, strong) UIViewPropertyAnimator* emptyStateAnimator;
// The layout for the tab grid.
@property(nonatomic, strong) GridLayout* gridLayout;
// The view controller that holds the view of the suggested search actions.
@property(nonatomic, strong)
    SuggestedActionsViewController* suggestedActionsViewController;
// Grid cells for which pointer interactions have been added. Pointer
// interactions should only be added to displayed cells (not transition cells).
// This is only expected to get as large as the number of reusable grid cells in
// memory.
@property(nonatomic, strong) NSHashTable<GridCell*>* pointerInteractionCells;
// YES while batch updates and the batch update completion are being performed.
@property(nonatomic) BOOL updating;
// YES while the grid has the suggested actions section.
@property(nonatomic) BOOL showingSuggestedActions;
// YES if the dragged tab moved to a new index.
@property(nonatomic, assign) BOOL dragEndAtNewIndex;
// Tracks if a drop action initiated in this grid is in progress.
@property(nonatomic) BOOL localDragActionInProgress;
// Caches the initial entry direction for a cell drag into other cells.
@property(nonatomic, strong)
    NSMutableDictionary<NSIndexPath*, NSNumber*>* entryDirectionCache;
@end

@implementation BaseGridViewController {
  // Tracks when the grid view is scrolling. Create a new instance to start
  // timing and reset to stop and log the associated time histogram.
  std::optional<ScopedScrollingTimeLogger> _scopedScrollingTimeLogger;

  // The cell registration for grid cells.
  UICollectionViewCellRegistration* _gridCellRegistration;
  // The cell registration for grid group cells.
  UICollectionViewCellRegistration* _groupGridCellRegistration;
  // The cell registration for the Suggested Actions cell.
  UICollectionViewCellRegistration* _suggestedActionsCellRegistration;

  // The supplementary view registration for the grid header.
  UICollectionViewSupplementaryRegistration* _gridHeaderRegistration;

  // Latest dragged item identifier. This property is set when the item is
  // long pressed which does not always result in a drag action.
  GridItemIdentifier* _draggedItemIdentifier;

  // Current mode of the Tab Grid. Should be set through consumer protocol.
  TabGridMode _mode;

  // Whether multiple scenes are available for multi-window interactions.
  // Should be set through consumer protocol.
  BOOL _multipleScenesAvailable;

  // The index path of the cell currently highlighted.
  NSIndexPath* _highlightedGroupIndexPath;
  // YES if the new group being created from drag and drop will be shifting to a
  // different final index path from the destination item.
  BOOL _isNewGroupShiftingToDifferentFinalIndexPath;
  // YES if a group is being created by drag and drop.
  BOOL _isGroupBeingCreatedFromDragAndDrop;

  // The alert asking the user to confirm closing a tab, if presented. Kept to
  // dismiss it with the other modals of the grid.
  __weak UIAlertController* _closeTabConfirmationAlert;

  // The insets set through `safeAreaHorizontalInsets`, if any. Until they're
  // set, the empty state follows the background view's safe area.
  std::optional<UIEdgeInsets> _safeAreaHorizontalInsets;
}

- (instancetype)init {
  if ((self = [super init])) {
    _dropAnimationInProgress = NO;
    _localDragActionInProgress = NO;
    _notSelectedTabCellOpacity = 1.0;
    _mode = TabGridMode::kNormal;

    // Register for VoiceOver notifications.
    [[NSNotificationCenter defaultCenter]
        addObserver:self
           selector:@selector(voiceOverStatusDidChange)
               name:UIAccessibilityVoiceOverStatusDidChangeNotification
             object:nil];

    // Register for Dynamic Type notifications.
    [[NSNotificationCenter defaultCenter]
        addObserver:self
           selector:@selector(preferredContentSizeCategoryDidChange)
               name:UIContentSizeCategoryDidChangeNotification
             object:nil];
  }

  return self;
}

#pragma mark - UIViewController

- (void)loadView {
  GridLayout* gridLayout = [[GridLayout alloc] init];
  self.gridLayout = gridLayout;

  UICollectionView* collectionView =
      [[UICollectionView alloc] initWithFrame:CGRectZero
                         collectionViewLayout:gridLayout];
  // If this stays as the default `YES`, then cells aren't highlighted
  // immediately on touch, but after a short delay.
  collectionView.delaysContentTouches = NO;
  collectionView.alwaysBounceVertical = YES;

  [self createRegistrations];

  __weak __typeof(self) weakSelf = self;
  GridDiffableDataSource* diffableDataSource =
      [[UICollectionViewDiffableDataSource alloc]
          initWithCollectionView:collectionView
                    cellProvider:^UICollectionViewCell*(
                        UICollectionView* innerCollectionView,
                        NSIndexPath* indexPath,
                        GridItemIdentifier* itemIdentifier) {
                      return [weakSelf cellForItemAtIndexPath:indexPath
                                               itemIdentifier:itemIdentifier];
                    }];
  self.diffableDataSource = diffableDataSource;

  gridLayout.diffableDataSource = diffableDataSource;

  diffableDataSource.supplementaryViewProvider = ^UICollectionReusableView*(
      UICollectionView* innerCollectionView, NSString* elementKind,
      NSIndexPath* indexPath) {
    return [weakSelf headerForSectionAtIndexPath:indexPath];
  };
  collectionView.dataSource = diffableDataSource;

  GridSnapshot* snapshot = [[GridSnapshot alloc] init];
  [snapshot appendSectionsWithIdentifiers:@[ kGridOpenTabsSectionIdentifier ]];
  [diffableDataSource applySnapshotUsingReloadData:snapshot];

  // UICollectionViewDropPlaceholder uses a GridCell and needs the class to be
  // registered.
  [collectionView registerClass:[GridCell class]
      forCellWithReuseIdentifier:kCellIdentifier];
  [collectionView registerClass:[GroupGridCell class]
      forCellWithReuseIdentifier:kGroupCellIdentifier];

  collectionView.delegate = self;
  UIView* backgroundView = [[UIView alloc] init];
  backgroundView.accessibilityIdentifier = kGridBackgroundIdentifier;
  // The empty state is laid out horizontally within the background view's
  // margins, which match its safe area until `safeAreaHorizontalInsets` is set.
  backgroundView.layoutMargins = UIEdgeInsetsZero;
  [self applySafeAreaHorizontalInsetsToBackgroundView:backgroundView];
  collectionView.backgroundView = backgroundView;
  collectionView.backgroundColor = [UIColor clearColor];

  // CollectionView, in contrast to TableView, doesn’t inset the
  // cell content to the safe area guide by default. We will just manage the
  // collectionView contentInset manually to fit in the safe area instead.
  collectionView.contentInsetAdjustmentBehavior =
      UIScrollViewContentInsetAdjustmentNever;
  collectionView.keyboardDismissMode = UIScrollViewKeyboardDismissModeOnDrag;
  self.collectionView = collectionView;
  self.view = collectionView;

  // A single selection collection view's default behavior is to momentarily
  // deselect the selected cell on touch down then select the new cell on touch
  // up. In this tab grid, the selection ring should stay visible on the
  // selected cell on touch down. Multiple selection disables the deselection
  // behavior. Multiple selection will not actually be possible since
  // `-collectionView:shouldSelectItemAtIndexPath:` returns NO.
  collectionView.allowsMultipleSelection = YES;
  collectionView.dragDelegate = self;
  collectionView.dropDelegate = self;
  self.collectionView.dragInteractionEnabled =
      [self shouldEnableDrapAndDropInteraction];

  self.pointerInteractionCells = [NSHashTable<GridCell*> weakObjectsHashTable];

  [self updateTabsSectionHeaderType];

  self.entryDirectionCache = [NSMutableDictionary dictionary];
}

- (void)viewWillAppear:(BOOL)animated {
  [super viewWillAppear:animated];
  [self contentWillAppearAnimated:animated];
}

- (void)viewWillDisappear:(BOOL)animated {
  [super viewWillDisappear:animated];
}

- (void)viewWillTransitionToSize:(CGSize)size
       withTransitionCoordinator:
           (id<UIViewControllerTransitionCoordinator>)coordinator {
  // Dismisses the confirmation dialog for tab group if it's displayed.
  [self.tabGroupConfirmationHandler dismissTabGroupConfirmation];

  [super viewWillTransitionToSize:size withTransitionCoordinator:coordinator];
  [coordinator
      animateAlongsideTransition:^(
          id<UIViewControllerTransitionCoordinatorContext> context) {
        for (UICollectionViewCell* cell in self.collectionView.visibleCells) {
          if ([cell isKindOfClass:[GridCell class]]) {
            GridCell* gridCell = ObjCCastStrict<GridCell>(cell);
            gridCell.layoutType = [self layoutTypeForContainerSize:size
                                                        isGridCell:YES];
          } else if ([cell isKindOfClass:[GroupGridCell class]]) {
            GroupGridCell* gridCell = ObjCCastStrict<GroupGridCell>(cell);
            gridCell.layoutType = [self layoutTypeForContainerSize:size
                                                        isGridCell:NO];
          }
        }
        [self.collectionView.collectionViewLayout invalidateLayout];
      }
      completion:^(id<UIViewControllerTransitionCoordinatorContext> context) {
        if (ios::provider::IsRaccoonEnabled()) {
          for (UICollectionViewCell* cell in self.collectionView.visibleCells) {
            [self setHoverEffectToCell:cell];
          }
        }
        [self.collectionView setNeedsLayout];
        [self.collectionView layoutIfNeeded];
      }];
}

#pragma mark - Public

- (CGFloat)remainingScrollDistanceTop {
  return RemainingScrollDistanceToTop(self.collectionView);
}

- (CGFloat)remainingScrollDistanceBottom {
  return RemainingScrollDistanceToBottom(self.collectionView);
}

- (BOOL)isGridScrollsToTopEnabled {
  return self.collectionView.scrollsToTop;
}

- (void)setGridScrollsToTopEnabled:(BOOL)gridScrollsToTopEnabled {
  self.collectionView.scrollsToTop = gridScrollsToTopEnabled;
}

- (void)setEmptyStateView:(UIView<GridEmptyView>*)emptyStateView {
  if (_emptyStateView) {
    [_emptyStateView removeFromSuperview];
  }
  _emptyStateView = emptyStateView;
  emptyStateView.scrollViewContentInsets =
      self.collectionView.adjustedContentInset;
  emptyStateView.translatesAutoresizingMaskIntoConstraints = NO;
  UIView* backgroundView = self.collectionView.backgroundView;
  [backgroundView addSubview:emptyStateView];
  id<LayoutGuideProvider> safeAreaGuide = backgroundView.safeAreaLayoutGuide;
  AddSameConstraintsToSides(backgroundView.layoutMarginsGuide, emptyStateView,
                            LayoutSides::kLeading | LayoutSides::kTrailing);
  [NSLayoutConstraint activateConstraints:@[
    [backgroundView.centerYAnchor
        constraintEqualToAnchor:emptyStateView.centerYAnchor],
    [emptyStateView.topAnchor
        constraintGreaterThanOrEqualToAnchor:safeAreaGuide.topAnchor],
    [emptyStateView.bottomAnchor
        constraintLessThanOrEqualToAnchor:safeAreaGuide.bottomAnchor],
  ]];
}

- (BOOL)isGridEmpty {
  return [self numberOfTabs] == 0;
}

- (BOOL)isContainedGridEmpty {
  return YES;
}

- (void)setTabGridMode:(TabGridMode)mode {
  if (_mode == mode) {
    return;
  }

  TabGridMode previousMode = _mode;
  _mode = mode;

  self.collectionView.dragInteractionEnabled =
      [self shouldEnableDrapAndDropInteraction];
  self.emptyStateView.tabGridMode = _mode;

  if (mode == TabGridMode::kSearch && self.suggestedActionsDelegate) {
    if (!self.suggestedActionsViewController) {
      self.suggestedActionsViewController =
          [[SuggestedActionsViewController alloc] initWithDelegate:self];
    }
  }
  [self updateTabsSectionHeaderType];
  [self updateSuggestedActionsSection];

  // Reconfigure all tabs.
  GridSnapshot* snapshot = self.diffableDataSource.snapshot;
  [self updateSnapshotForModeUpdate:snapshot];
  [snapshot reconfigureItemsWithIdentifiers:snapshot.itemIdentifiers];
  [self.diffableDataSource applySnapshot:snapshot animatingDifferences:YES];
  [self.gridLayout invalidateLayout];

  NSUInteger selectedIndex = self.selectedIndex;
  if (previousMode != TabGridMode::kSelection && mode == TabGridMode::kNormal &&
      selectedIndex != NSNotFound &&
      static_cast<NSInteger>(selectedIndex) < [self numberOfTabs]) {
    // Scroll to the selected item here, so the action of reloading and
    // scrolling happens at once.
    [self.collectionView
        scrollToItemAtIndexPath:[self indexPathForTabIndex:selectedIndex]
               atScrollPosition:UICollectionViewScrollPositionCenteredVertically
                       animated:NO];
  }

  if (mode == TabGridMode::kNormal) {
    // After transition from other modes to the normal mode, the selection
    // border doesn't show around the selected item, because reloading
    // operations lose the selected items. The collection view needs to be
    // updated with the selected item again for it to appear correctly.
    [self updateSelectedCollectionViewItemRingAndBringIntoView:NO];

    self.searchText = nil;
  } else if (mode == TabGridMode::kSelection) {
    // The selected state is not visible in TabGridMode::kSelection mode, but
    // VoiceOver surfaces it. Deselects all the collection view items.
    // The selection will be reinstated when moving off of
    // TabGridMode::kSelection.
    NSArray<NSIndexPath*>* indexPathsForSelectedItems =
        [self.collectionView indexPathsForSelectedItems];
    for (NSIndexPath* itemIndexPath in indexPathsForSelectedItems) {
      [self.collectionView deselectItemAtIndexPath:itemIndexPath animated:NO];
    }
  }
}

- (void)setMultipleScenesAvailable:(BOOL)multipleScenesAvailable {
  if (_multipleScenesAvailable == multipleScenesAvailable) {
    return;
  }
  _multipleScenesAvailable = multipleScenesAvailable;
  self.collectionView.dragInteractionEnabled =
      [self shouldEnableDrapAndDropInteraction];
}

- (void)setSearchText:(NSString*)searchText {
  _searchText = searchText;
  _suggestedActionsViewController.searchText = searchText;
  [self updateTabsSectionHeaderType];
  [self updateSuggestedActionsSection];
}

- (void)setContentInsets:(UIEdgeInsets)contentInsets {
  // Set the vertical insets on the collection view…
  self.collectionView.contentInset =
      UIEdgeInsetsMake(contentInsets.top, 0, contentInsets.bottom, 0);
  // … and the horizontal insets on the layout sections.
  // This is a workaround, as setting the horizontal insets on the collection
  // view isn't honored by the layout when computing the item sizes (items are
  // too big in landscape iPhones with a notch or Dynamic Island).
  CGFloat leading = UseRTLLayout() ? contentInsets.right : contentInsets.left;
  CGFloat trailing = UseRTLLayout() ? contentInsets.left : contentInsets.right;
  self.gridLayout.sectionInsets =
      NSDirectionalEdgeInsetsMake(0, leading, 0, trailing);
  _contentInsets = contentInsets;
}

- (UIEdgeInsets)safeAreaHorizontalInsets {
  return _safeAreaHorizontalInsets.value_or(UIEdgeInsetsZero);
}

- (void)setSafeAreaHorizontalInsets:(UIEdgeInsets)safeAreaHorizontalInsets {
  UIEdgeInsets horizontalInsets = UIEdgeInsetsMake(
      0, safeAreaHorizontalInsets.left, 0, safeAreaHorizontalInsets.right);
  if (_safeAreaHorizontalInsets.has_value() &&
      UIEdgeInsetsEqualToEdgeInsets(horizontalInsets,
                                    *_safeAreaHorizontalInsets)) {
    return;
  }
  _safeAreaHorizontalInsets = horizontalInsets;
  [self applySafeAreaHorizontalInsetsToBackgroundView:self.collectionView
                                                          .backgroundView];
}

- (TabGridTransitionLayout*)transitionLayout {
  return [TabGridTransitionLayout
      layoutWithActiveCell:self.transitionItemForActiveCell
                activeGrid:self];
}

- (TabGridTransitionItem*)transitionItemForActiveCell {
  [self.collectionView layoutIfNeeded];

  const NSUInteger selectedIndex = self.selectedIndex;
  if (selectedIndex == NSNotFound) {
    return nil;
  }

  NSIndexPath* selectedItemIndexPath =
      [self indexPathForTabIndex:selectedIndex];
  if (![self.collectionView.indexPathsForVisibleItems
          containsObject:selectedItemIndexPath]) {
    return nil;
  }

  UICollectionViewCell* collectionViewCell =
      [self.collectionView cellForItemAtIndexPath:selectedItemIndexPath];
  if ([collectionViewCell isKindOfClass:[GroupGridCell class]]) {
    // TODO(crbug.com/40942154): Handle once the animations are available for
    // group cells.
    return nil;
  }

  // `indexPathsForVisibleItems` can include an item near the viewport edge
  // while `cellForItemAtIndexPath:` still returns nil.
  GridCell* cell = ObjCCastStrict<GridCell>(collectionViewCell);
  if (!cell) {
    return nil;
  }

  // `snapshotFrame` can be empty if the grid has zero bounds or the cell's
  // subviews have not laid out at a non-zero size yet; passing an empty frame
  // to `GridToTabAnimation` divides by zero (`CALayerInvalidGeometry`).
  const CGRect snapshotFrame = [cell snapshotFrame];
  if (CGRectIsEmpty(snapshotFrame)) {
    return nil;
  }

  return [TabGridTransitionItem itemWithSnapshot:cell.snapshot
                                   originalFrame:snapshotFrame];
}

- (void)contentWillAppearAnimated:(BOOL)animated {
  self.gridLayout.animatesItemUpdates = YES;
  // Selection is invalid if there are no items.
  if ([self shouldShowEmptyState]) {
    [self animateEmptyStateIn];
    return;
  }

  [self updateSelectedCollectionViewItemRingAndBringIntoView:YES];

  [self removeEmptyStateAnimated:NO];
}

- (void)prepareForDismissal {
  // Stop animating the collection view to prevent the insertion animation from
  // interfering with the tab presentation animation.
  self.gridLayout.animatesItemUpdates = NO;
}

- (void)centerVisibleCellsToPoint:(CGPoint)center
            translationCompletion:(CGFloat)translationCompletion
                        withScale:(CGFloat)scale {
  // Make sure to layout the collection view to ensure that the correct cells
  // are displayed.
  [self.collectionView layoutIfNeeded];

  for (UIView* cell in self.collectionView.visibleCells) {
    CGPoint transformedOrigin = [self.collectionView convertPoint:center
                                                         fromView:self.view];
    CGFloat dX =
        (transformedOrigin.x - cell.center.x) * (1 - translationCompletion);
    CGFloat dY =
        (transformedOrigin.y - cell.center.y) * (1 - translationCompletion);
    CGAffineTransform transform = CGAffineTransformMakeTranslation(dX, dY);
    transform = CGAffineTransformScale(transform, scale, scale);
    cell.transform = transform;
  }
}

- (void)resetVisibleCellsCenterAndScale {
  for (UIView* cell in self.collectionView.visibleCells) {
    cell.transform = CGAffineTransformIdentity;
  }
}

#pragma mark - UICollectionView Diffable Data Source Helpers

// Configures the grid header for the given section.
- (void)configureGridHeader:(GridHeader*)gridHeader
       forSectionIdentifier:(NSString*)sectionIdentifier {
  if ([sectionIdentifier isEqualToString:kGridOpenTabsSectionIdentifier]) {
    gridHeader.title = l10n_util::GetNSString(
        IDS_IOS_TABS_SEARCH_OPEN_TABS_SECTION_HEADER_TITLE);
    NSString* resultsCount = [@([self numberOfTabs]) stringValue];
    gridHeader.value =
        l10n_util::GetNSStringF(IDS_IOS_TABS_SEARCH_OPEN_TABS_COUNT,
                                base::SysNSStringToUTF16(resultsCount));
  } else if ([sectionIdentifier
                 isEqualToString:kSuggestedActionsSectionIdentifier]) {
    gridHeader.title =
        l10n_util::GetNSString(IDS_IOS_TABS_SEARCH_SUGGESTED_ACTIONS);
  }
}

#pragma mark - UICollectionViewDelegate

// Selection events will be signaled through the model layer and handled in
// the TabCollectionConsumer -selectItemWithID: method.
- (BOOL)collectionView:(UICollectionView*)collectionView
    shouldSelectItemAtIndexPath:(NSIndexPath*)indexPath {
  return NO;
}

// Selection events will be signaled through the model layer and handled in
// the TabCollectionConsumer -selectItemWithID: method.
- (BOOL)collectionView:(UICollectionView*)collectionView
    shouldDeselectItemAtIndexPath:(NSIndexPath*)indexPath {
  return NO;
}

- (void)collectionView:(UICollectionView*)collectionView
    performPrimaryActionForItemAtIndexPath:(NSIndexPath*)indexPath {
  [self tappedItemAtIndexPath:indexPath];
}

- (UIContextMenuConfiguration*)collectionView:(UICollectionView*)collectionView
    contextMenuConfigurationForItemsAtIndexPaths:
        (NSArray<NSIndexPath*>*)indexPaths
                                           point:(CGPoint)point {
  if (indexPaths.count != 1) {
    return nil;
  }

  NSIndexPath* indexPath = indexPaths[0];

  // Context menu shouldn't appear in the selection mode.
  if (_mode == TabGridMode::kSelection) {
    return nil;
  }

  NSString* sectionIdentifier =
      [self.diffableDataSource sectionIdentifierForIndex:indexPath.section];
  // No context menu on suggested actions, inactive tabs section or tab group
  // header section.
  if ([sectionIdentifier isEqualToString:kSuggestedActionsSectionIdentifier] ||
      [sectionIdentifier isEqualToString:kInactiveTabButtonSectionIdentifier] ||
      [sectionIdentifier isEqualToString:kTabGroupHeaderSectionIdentifier]) {
    return nil;
  }

  [self.delegate gridViewControllerDidRequestContextMenu:self];

  UICollectionViewCell* collectionViewCell =
      [self.collectionView cellForItemAtIndexPath:indexPath];

  // GroupGridCell case.
  if ([collectionViewCell isKindOfClass:[GroupGridCell class]]) {
    return [self.menuProvider
        contextMenuConfigurationForTabGroupCell:ObjCCastStrict<GroupGridCell>(
                                                    collectionViewCell)
                                   menuScenario:
                                       kMenuScenarioHistogramTabGroupGridEntry];
  }

  // GridCell case.
  GridCell* cell = ObjCCastStrict<GridCell>(collectionViewCell);

  MenuScenarioHistogram scenario = [self scenarioForContextMenu];

  return [self.menuProvider contextMenuConfigurationForTabCell:cell
                                                  menuScenario:scenario];
}

- (void)collectionView:(UICollectionView*)collectionView
    willEndContextMenuInteractionWithConfiguration:
        (UIContextMenuConfiguration*)configuration
                                          animator:
                                              (id<UIContextMenuInteractionAnimating>)
                                                  animator {
  self.activeContextMenuAnimator = animator;
  __weak __typeof(self) weakSelf = self;
  [animator addCompletion:^{
    weakSelf.activeContextMenuAnimator = nil;
  }];
}

- (void)collectionView:(UICollectionView*)collectionView
    didEndDisplayingCell:(UICollectionViewCell*)cell
      forItemAtIndexPath:(NSIndexPath*)indexPath {
  if ([cell isKindOfClass:[GridCell class]]) {
    // Stop animation of GridCells when removing them from the collection view.
    // This is important to prevent cells from animating indefinitely. This is
    // safe because the animation state of GridCells is set in
    // `configureCell:withItem:atIndex:` whenever a cell is used.
    [ObjCCastStrict<GridCell>(cell) hideFaviconActivityIndicator];
    [ObjCCastStrict<GridCell>(cell) hideSnapshotActivityIndicator];
  }
}

#pragma mark - UIPointerInteractionDelegate

- (UIPointerRegion*)pointerInteraction:(UIPointerInteraction*)interaction
                      regionForRequest:(UIPointerRegionRequest*)request
                         defaultRegion:(UIPointerRegion*)defaultRegion {
  return defaultRegion;
}

- (UIPointerStyle*)pointerInteraction:(UIPointerInteraction*)interaction
                       styleForRegion:(UIPointerRegion*)region {
  UIPointerLiftEffect* effect = [UIPointerLiftEffect
      effectWithPreview:[[UITargetedPreview alloc]
                            initWithView:interaction.view]];
  return [UIPointerStyle styleWithEffect:effect shape:nil];
}

#pragma mark - UICollectionViewDragDelegate

- (void)collectionView:(UICollectionView*)collectionView
    dragSessionWillBegin:(id<UIDragSession>)session {
  [self.entryDirectionCache removeAllObjects];
  self.dragEndAtNewIndex = NO;
  self.localDragActionInProgress = YES;

  if (!_draggedItemIdentifier) {
    CHECK_EQ(_mode, TabGridMode::kSelection);
    base::UmaHistogramEnumeration(kUmaGridViewDragDropMultiSelectEvent,
                                  DragDropItem::kDragBegin);
    [self.delegate gridViewControllerDragSessionWillBeginForTab:self];
    return;
  }
  switch (_draggedItemIdentifier.type) {
    case GridItemType::kInactiveTabsButton:
      NOTREACHED();
    case GridItemType::kTab: {
      base::UmaHistogramEnumeration(kUmaGridViewDragDropTabsEvent,
                                    DragDropItem::kDragBegin);
      [self.delegate gridViewControllerDragSessionWillBeginForTab:self];
      break;
    }
    case GridItemType::kGroup: {
      base::UmaHistogramEnumeration(kUmaGridViewDragDropGroupsEvent,
                                    DragDropItem::kDragBegin);
      [self.delegate gridViewControllerDragSessionWillBeginForTabGroup:self];
      break;
    }
    case GridItemType::kSuggestedActions:
      NOTREACHED();
    case GridItemType::kActivitySummary:
      NOTREACHED();
  }
}

- (void)collectionView:(UICollectionView*)collectionView
     dragSessionDidEnd:(id<UIDragSession>)session {
  [self clearCurrentlyHighlightedCell];
  [self.entryDirectionCache removeAllObjects];
  self.localDragActionInProgress = NO;

  DragDropItem dragEvent = self.dragEndAtNewIndex
                               ? DragDropItem::kDragEndAtNewIndex
                               : DragDropItem::kDragEndAtSameIndex;
  // If a drop animation is in progress and the drag didn't end at a new index,
  // that means the item has been dropped outside of its collection view.
  if (_dropAnimationInProgress && !_dragEndAtNewIndex) {
    dragEvent = DragDropItem::kDragEndInOtherCollection;
  }

  if (_draggedItemIdentifier) {
    switch (_draggedItemIdentifier.type) {
      case GridItemType::kInactiveTabsButton:
        NOTREACHED();
      case GridItemType::kTab:
        base::UmaHistogramEnumeration(kUmaGridViewDragDropTabsEvent, dragEvent);
        break;
      case GridItemType::kGroup:
        base::UmaHistogramEnumeration(kUmaGridViewDragDropGroupsEvent,
                                      dragEvent);
        break;
      case GridItemType::kSuggestedActions:
        NOTREACHED();
      case GridItemType::kActivitySummary:
        NOTREACHED();
    }
  } else {
    base::UmaHistogramEnumeration(kUmaGridViewDragDropMultiSelectEvent,
                                  dragEvent);
  }

  // Used to let the Taptic Engine return to its idle state.
  // To preserve power, the Taptic Engine remains in a prepared state for only a
  // short period of time (on the order of seconds). If for some reason the
  // interactive move / reordering session is not completely finished, the
  // unfinished `UIFeedbackGenerator` may result in a crash.
  [self.collectionView endInteractiveMovement];

  [self.delegate gridViewControllerDragSessionDidEnd:self];
  [self.dragDropHandler dragSessionDidEnd];
}

- (NSArray<UIDragItem*>*)collectionView:(UICollectionView*)collectionView
           itemsForBeginningDragSession:(id<UIDragSession>)session
                            atIndexPath:(NSIndexPath*)indexPath {
  if (self.dragDropHandler == nil) {
    // Don't support dragging items if the drag&drop handler is not set.
    return @[];
  }
  if (_mode == TabGridMode::kSearch) {
    // TODO(crbug.com/40824160): Enable dragging items from search results.
    return @[];
  }
  NSString* sectionIdentifier =
      [self.diffableDataSource sectionIdentifierForIndex:indexPath.section];
  if ([sectionIdentifier isEqualToString:kSuggestedActionsSectionIdentifier] ||
      [sectionIdentifier isEqualToString:kInactiveTabButtonSectionIdentifier] ||
      [sectionIdentifier isEqualToString:kTabGroupHeaderSectionIdentifier]) {
    // Return an empty array because the suggested actions cell, the inactive
    // tabs button, the activity summary cell should not be dragged.
    return @[];
  }
  GridItemIdentifier* draggedItem =
      [self.diffableDataSource itemIdentifierForIndexPath:indexPath];
  if (_mode != TabGridMode::kSelection) {
    UIDragItem* dragItem;
    _draggedItemIdentifier = draggedItem;
    switch (_draggedItemIdentifier.type) {
      case GridItemType::kInactiveTabsButton:
        NOTREACHED();
      case GridItemType::kTab:
        dragItem = [self.dragDropHandler
            dragItemForItem:_draggedItemIdentifier.tabSwitcherItem];
        break;

      case GridItemType::kGroup:
        dragItem = [self.dragDropHandler
            dragItemForTabGroupItem:_draggedItemIdentifier.tabGroupItem];
        break;
      case GridItemType::kSuggestedActions:
        NOTREACHED();
      case GridItemType::kActivitySummary:
        NOTREACHED();
    }
    if (!dragItem) {
      return @[];
    }
    return @[ dragItem ];
  }

  // Make sure that the long pressed cell is selected before initiating a drag
  // from it.
  [self.mutator addToSelectionItemID:draggedItem];
  [self reconfigureItem:draggedItem];
  return [self.dragDropHandler allSelectedDragItems];
}

- (NSArray<UIDragItem*>*)collectionView:(UICollectionView*)collectionView
            itemsForAddingToDragSession:(id<UIDragSession>)session
                            atIndexPath:(NSIndexPath*)indexPath
                                  point:(CGPoint)point {
  // TODO(crbug.com/40695113): Allow multi-select.
  // Prevent more items from getting added to the drag session.
  return @[];
}

- (UIDragPreviewParameters*)collectionView:(UICollectionView*)collectionView
    dragPreviewParametersForItemAtIndexPath:(NSIndexPath*)indexPath {
  if (indexPath.section ==
      [self.diffableDataSource
          indexForSectionIdentifier:kSuggestedActionsSectionIdentifier]) {
    // Return nil so that the suggested actions cell doesn't superpose the
    // dragged cell.
    return nil;
  }

  UICollectionViewCell* collectionViewCell =
      [self.collectionView cellForItemAtIndexPath:indexPath];
  if ([collectionViewCell isKindOfClass:[GroupGridCell class]]) {
    return nil;
  }
  GridCell* gridCell = ObjCCastStrict<GridCell>(collectionViewCell);
  return gridCell.dragPreviewParameters;
}

#pragma mark - UICollectionViewDropDelegate

- (BOOL)collectionView:(UICollectionView*)collectionView
    canHandleDropSession:(id<UIDropSession>)session {
  if (self.dragDropHandler == nil) {
    // Don't support dropping items if the drag&drop handler is not set.
    return NO;
  }
  // Prevent dropping tabs into grid while displaying search results.
  return (_mode != TabGridMode::kSearch);
}

- (UICollectionViewDropProposal*)
              collectionView:(UICollectionView*)collectionView
        dropSessionDidUpdate:(id<UIDropSession>)session
    withDestinationIndexPath:(NSIndexPath*)destinationIndexPath {
  if ([[self.diffableDataSource
          sectionIdentifierForIndex:destinationIndexPath.section]
          isEqualToString:kInactiveTabButtonSectionIdentifier]) {
    // Disallow dropping in the inactive tab section.
    return [[UICollectionViewDropProposal alloc]
        initWithDropOperation:UIDropOperationForbidden
                       intent:UICollectionViewDropIntentUnspecified];
  }
  UIDragItem* dragItem = session.localDragSession.items.firstObject;
  CGPoint locationInCollectionView = [session locationInView:collectionView];
  NSIndexPath* destinationItemIndexPath =
      [collectionView indexPathForItemAtPoint:locationInCollectionView];
  NSIndexPath* draggedItemIndexPath = [self.diffableDataSource
      indexPathForItemIdentifier:_draggedItemIdentifier];
  BOOL isGroup = [dragItem.localObject isKindOfClass:[TabGroupInfo class]];
  // This is how the explicit forbidden icon or (+) copy icon is shown. Move
  // has no explicit icon.
  UIDropOperation dropOperation = [self.dragDropHandler
      dropOperationForDropSession:session
                          toIndex:destinationIndexPath.item];
  if (!isGroup && destinationItemIndexPath &&
      draggedItemIndexPath != destinationItemIndexPath &&
      dropOperation != UIDropOperationForbidden) {
    // If the drag goes into a different cell's frame, either highlight or allow
    // for reorder depending on location.
    DragEntrySide entryDirection = DragEntrySideNone;
    NSNumber* cachedDirectionNum =
        self.entryDirectionCache[destinationItemIndexPath];
    if (cachedDirectionNum) {
      entryDirection =
          static_cast<DragEntrySide>([cachedDirectionNum integerValue]);
    } else {
      entryDirection =
          [self calculateEntryDirectionFromSource:draggedItemIndexPath
                                         toTarget:destinationItemIndexPath
                                     dragLocation:locationInCollectionView];
      self.entryDirectionCache[destinationItemIndexPath] = @(entryDirection);
    }

    BOOL shouldGroup =
        [self shouldGroupForDragAtLocation:locationInCollectionView
                         inCellAtIndexPath:destinationItemIndexPath
                        withEntryDirection:entryDirection];
    if (shouldGroup) {
      [self highlightCellAtIndexPath:destinationItemIndexPath];
      return [[UICollectionViewDropProposal alloc]
          initWithDropOperation:UIDropOperationMove
                         intent:
                             UICollectionViewDropIntentInsertIntoDestinationIndexPath];
    }
  }
  [self clearCurrentlyHighlightedCell];

  return [[UICollectionViewDropProposal alloc]
      initWithDropOperation:dropOperation
                     intent:
                         UICollectionViewDropIntentInsertAtDestinationIndexPath];
}

- (void)collectionView:(UICollectionView*)collectionView
    performDropWithCoordinator:
        (id<UICollectionViewDropCoordinator>)coordinator {
  id<UICollectionViewDropItem> dropItem = coordinator.items.firstObject;
  NSIndexPath* sourceIndexPath = dropItem.sourceIndexPath;
  // Check for a valid sourceIndexPath so that a URL that has not yet been
  // created as a tab isn't dropped into another tab/group.
  // [self.dragDropHandler dropItemFromProvider:toIndex:placeholderContext:]
  // will handle this case further down in the method and load the URL.
  if (coordinator.proposal.intent ==
          UICollectionViewDropIntentInsertIntoDestinationIndexPath &&
      coordinator.items.count == 1 && sourceIndexPath) {
    NSIndexPath* destinationIndexPath = coordinator.destinationIndexPath;

    self.dragEndAtNewIndex = YES;
    _dropAnimationInProgress = YES;
    [self.delegate gridViewControllerDropAnimationWillBegin:self];

    GridItemIdentifier* sourceItem =
        [self.diffableDataSource itemIdentifierForIndexPath:sourceIndexPath];
    if (!sourceItem) {
      return;
    }
    GridItemIdentifier* destinationItem = [self.diffableDataSource
        itemIdentifierForIndexPath:destinationIndexPath];

    UICollectionViewCell* destinationCell =
        [self.collectionView cellForItemAtIndexPath:destinationIndexPath];
    self.gridLayout.dragAndDropGroupIndexPath = _highlightedGroupIndexPath;
    if ([sourceIndexPath compare:destinationIndexPath] == NSOrderedAscending) {
      _isNewGroupShiftingToDifferentFinalIndexPath = YES;
    }
    _isGroupBeingCreatedFromDragAndDrop = YES;
    if ([destinationCell isKindOfClass:[GroupGridCell class]]) {
      CHECK(
          ![dropItem.dragItem.localObject isKindOfClass:[TabGroupInfo class]]);
      TabInfo* tabInfo = static_cast<TabInfo*>(dropItem.dragItem.localObject);
      [self.mutator addDroppedTab:tabInfo
                       sourceItem:sourceItem
                          toGroup:destinationItem.tabGroupItem.tabGroup];
    } else {
      TabInfo* tabInfo = static_cast<TabInfo*>(dropItem.dragItem.localObject);
      // If the index path of `sourceItem` < `destinationItem`, then the logic
      // will ensure that there is no animation for the replacement of
      // `destinationItem` into the new group. There is also logic ensure that
      // the group cell is immeidately highlighted when configured so it can
      // begin from the highlghted state of `destinationItem` and transition
      // to a reset state. Thus DO NOT call -clearCurrentlyHighlightedCell
      // before making this mutator call.
      [self.mutator
          createTabGroupWithTitle:destinationItem.tabSwitcherItem.title
                       sourceItem:sourceItem
                       droppedTab:tabInfo
                  destinationItem:destinationItem];
    }
    [self.delegate gridViewControllerDragSessionDidEnd:self];
    return;
  }

  NSArray<id<UICollectionViewDropItem>>* items = coordinator.items;
  for (id<UICollectionViewDropItem> item in items) {
    // Append to the end of the collection, unless drop index is specified.
    // The sourceIndexPath is nil if the drop item is not from the same
    // collection view. Set the destinationIndex to reflect the addition of an
    // item.
    NSInteger numberOfTabs = [self numberOfTabs];
    NSUInteger destinationIndex =
        item.sourceIndexPath ? numberOfTabs - 1 : numberOfTabs;
    if (coordinator.destinationIndexPath) {
      destinationIndex =
          base::checked_cast<NSUInteger>(coordinator.destinationIndexPath.item);
    }
    self.dragEndAtNewIndex = YES;

    NSIndexPath* dropIndexPath = [self indexPathForTabIndex:destinationIndex];
    // Drop synchronously if local object is available.
    if (item.dragItem.localObject) {
      _dropAnimationInProgress = YES;
      [self.delegate gridViewControllerDropAnimationWillBegin:self];
      __weak __typeof(self) weakSelf = self;
      [[coordinator dropItem:item.dragItem toItemAtIndexPath:dropIndexPath]
          addCompletion:^(UIViewAnimatingPosition finalPosition) {
            [weakSelf.delegate gridViewControllerDropAnimationDidEnd:weakSelf];
            weakSelf.dropAnimationInProgress = NO;
          }];
      // The sourceIndexPath is non-nil if the drop item is from this same
      // collection view.
      [self.dragDropHandler dropItem:item.dragItem
                             toIndex:destinationIndex
                  fromSameCollection:(item.sourceIndexPath != nil)];
    } else {
      // Drop asynchronously if local object is not available.
      UICollectionViewDropPlaceholder* placeholder =
          [[UICollectionViewDropPlaceholder alloc]
              initWithInsertionIndexPath:dropIndexPath
                         reuseIdentifier:kCellIdentifier];
      placeholder.cellUpdateHandler = ^(UICollectionViewCell* placeholderCell) {
        GridCell* gridCell = ObjCCastStrict<GridCell>(placeholderCell);
        gridCell.theme = self.theme;
      };
      placeholder.previewParametersProvider =
          ^UIDragPreviewParameters*(UICollectionViewCell* placeholderCell) {
            GridCell* gridCell = ObjCCastStrict<GridCell>(placeholderCell);
            return gridCell.dragPreviewParameters;
          };

      id<UICollectionViewDropPlaceholderContext> context =
          [coordinator dropItem:item.dragItem toPlaceholder:placeholder];
      [self.dragDropHandler dropItemFromProvider:item.dragItem.itemProvider
                                         toIndex:destinationIndex
                              placeholderContext:context];
    }
  }
  [self.delegate gridViewControllerDragSessionDidEnd:self];
}

- (void)collectionView:(UICollectionView*)collectionView
    dropSessionDidEnter:(id<UIDropSession>)session {
  if (IsPinnedTabsEnabled()) {
    if (_draggedItemIdentifier &&
        _draggedItemIdentifier.type == GridItemType::kGroup) {
      // Don't notify the delegate if the dragged item is a local tab group.
      return;
    }
    // Notify the delegate that a drag cames from another app.
    [self.delegate gridViewControllerDragSessionWillBeginForTab:self];
  }
  if (!_localDragActionInProgress) {
    // Disable buttons toolbar if no items are dragged in the current collection
    // view.
    [self.delegate gridViewControllerDropSessionDidEnter:self];
  }
}

- (void)collectionView:(UICollectionView*)collectionView
    dropSessionDidExit:(id<UIDropSession>)session {
  [self clearCurrentlyHighlightedCell];
  if (!_localDragActionInProgress) {
    // Enable back toolbar buttons if no items are dragged in the current
    // collection view.
    [self.delegate gridViewControllerDropSessionDidExit:self];
  }
}

- (void)collectionView:(UICollectionView*)collectionView
     dropSessionDidEnd:(id<UIDropSession>)session {
  [self clearCurrentlyHighlightedCell];
  if (IsPinnedTabsEnabled()) {
    // Notify the delegate that a drag ends from another app.
    [self.delegate gridViewControllerDropAnimationDidEnd:self];
  }
}

#pragma mark - UIScrollViewDelegate

- (void)scrollViewDidScroll:(UIScrollView*)scrollView {
  [self.delegate gridViewControllerScrollViewDidScroll:self];
}

- (void)scrollViewWillBeginDragging:(UIScrollView*)scrollView {
  base::RecordAction(base::UserMetricsAction("MobileTabGridUserScrolled"));
  _scopedScrollingTimeLogger = ScopedScrollingTimeLogger();
}

- (void)scrollViewDidEndDragging:(UIScrollView*)scrollView
                  willDecelerate:(BOOL)decelerate {
  if (!decelerate) {
    _scopedScrollingTimeLogger.reset();
  }
}

- (void)scrollViewDidEndDecelerating:(UIScrollView*)scrollView {
  _scopedScrollingTimeLogger.reset();
}

- (void)scrollViewDidScrollToTop:(UIScrollView*)scrollView {
  base::RecordAction(base::UserMetricsAction("MobileTabGridUserScrolledToTop"));
}

- (void)scrollViewDidChangeAdjustedContentInset:(UIScrollView*)scrollView {
  self.emptyStateView.scrollViewContentInsets = scrollView.contentInset;
}

#pragma mark - GridCellDelegate

- (void)closeButtonTappedForCell:(GridCell*)cell {
  // Record when a tab is closed via the X.
  base::RecordAction(
      base::UserMetricsAction("MobileTabGridCloseControlTapped"));
  if (_mode == TabGridMode::kSearch) {
    base::RecordAction(
        base::UserMetricsAction("MobileTabGridCloseControlTappedDuringSearch"));
  }
  GridItemIdentifier* itemIdentifier = cell.itemIdentifier;
  if (![self.gridProvider isItemActuated:itemIdentifier]) {
    [self.mutator closeItemWithIdentifier:itemIdentifier];
    return;
  }
  // Closing the tab ends the actor task actuating it, so the user confirms
  // first.
  __weak id<GridViewControllerMutator> mutator = self.mutator;
  UIAlertController* alert = CreateActorCloseTabConfirmationAlert(^{
    [mutator closeItemWithIdentifier:itemIdentifier];
  });
  _closeTabConfirmationAlert = alert;
  [self presentViewController:alert animated:YES completion:nil];
}

#pragma mark - GroupGridCellDelegate

- (void)closeButtonTappedForGroupCell:(GroupGridCell*)cell {
  base::RecordAction(
      base::UserMetricsAction("MobileTabGridCloseTabGroupControlTapped"));
  [self.mutator closeItemWithIdentifier:cell.itemIdentifier];
}

#pragma mark - SuggestedActionsViewControllerDelegate

- (void)suggestedActionsViewController:
            (SuggestedActionsViewController*)viewController
    fetchHistoryResultsCountWithCompletion:(void (^)(size_t))completion {
  [self.suggestedActionsDelegate
      fetchSearchHistoryResultsCountForText:self.searchText
                                 completion:completion];
}

- (void)didSelectSearchHistoryInSuggestedActionsViewController:
    (SuggestedActionsViewController*)viewController {
  base::RecordAction(
      base::UserMetricsAction("TabsSearch.SuggestedActions.SearchHistory"));
  [self.tabGridHandler showHistoryForText:self.searchText];
}

- (void)didSelectSearchWebInSuggestedActionsViewController:
    (SuggestedActionsViewController*)viewController {
  base::RecordAction(
      base::UserMetricsAction("TabsSearch.SuggestedActions.SearchOnWeb"));
  [self.tabGridHandler showWebSearchForText:self.searchText];
}

#pragma mark - TabCollectionConsumer

- (void)populateItems:(NSArray<GridItemIdentifier*>*)items
    selectedItemIdentifier:(GridItemIdentifier*)selectedItemIdentifier {
  [self populateItems:items
      selectedItemIdentifier:selectedItemIdentifier
                  completion:nil];
}

- (void)populateItems:(NSArray<GridItemIdentifier*>*)items
    selectedItemIdentifier:(GridItemIdentifier*)selectedItemIdentifier
                completion:(void (^)(void))completion {
  CHECK(!HasDuplicateGroupsAndTabsIdentifiers(items));
  // Call self.view to ensure that the collection view is created.
  [self view];
  CHECK(self.diffableDataSource);

  self.selectedItemIdentifier = selectedItemIdentifier;

  GridSnapshot* snapshot = [[GridSnapshot alloc] init];

  // Open Tabs section.
  [snapshot appendSectionsWithIdentifiers:@[ kGridOpenTabsSectionIdentifier ]];
  [snapshot appendItemsWithIdentifiers:items];

  // Give subclasses the opportunity to contribute to the snapshot.
  [self addAdditionalItemsToSnapshot:snapshot];

  // Optional Suggested Actions section.
  if (self.showingSuggestedActions) {
    [snapshot
        appendSectionsWithIdentifiers:@[ kSuggestedActionsSectionIdentifier ]];
    GridItemIdentifier* itemIdentifier =
        [GridItemIdentifier suggestedActionsIdentifier];
    [snapshot appendItemsWithIdentifiers:@[ itemIdentifier ]];
  }

  [snapshot reconfigureItemsWithIdentifiers:items];
  [self.diffableDataSource applySnapshot:snapshot
                    animatingDifferences:YES
                              completion:completion];

  [self updateSelectedCollectionViewItemRingAndBringIntoView:NO];
  [self updateVisibleCellIdentifiers];

  if ([self shouldShowEmptyState]) {
    [self animateEmptyStateIn];
  } else {
    [self removeEmptyStateAnimated:YES];
  }

  if (_mode == TabGridMode::kSearch) {
    if (_searchText.length) {
      [self updateSearchResultsHeader];
    }
    [self.collectionView
        setContentOffset:CGPointMake(
                             -self.collectionView.adjustedContentInset.left,
                             -self.collectionView.adjustedContentInset.top)
                animated:NO];
  }
}

- (void)insertItem:(GridItemIdentifier*)item
              beforeItemID:(GridItemIdentifier*)nextItemIdentifier
    selectedItemIdentifier:(GridItemIdentifier*)selectedItemIdentifier {
  if (_mode == TabGridMode::kSearch) {
    // Prevent inserting items while viewing search results.
    return;
  }

  __weak __typeof(self) weakSelf = self;
  [self
      performModelAndViewUpdates:^(GridSnapshot* snapshot) {
        [weakSelf
            applyModelAndViewUpdatesForInsertionOfItem:item
                                          beforeItemID:nextItemIdentifier
                                selectedItemIdentifier:selectedItemIdentifier
                                              snapshot:snapshot];
      }
      completion:^{
        [weakSelf
            modelAndViewUpdatesForInsertionDidCompleteForItemIdentifier:item];
      }];
}

- (void)removeItemWithIdentifier:(GridItemIdentifier*)removedItem
          selectedItemIdentifier:(GridItemIdentifier*)selectedItemIdentifier {
  NSIndexPath* removedItemIndexPath =
      [self.diffableDataSource indexPathForItemIdentifier:removedItem];

  // Do not remove if not showing the item (i.e. showing search results).
  if (!removedItemIndexPath) {
    [self selectItemWithIdentifier:selectedItemIdentifier];
    return;
  }

  __weak __typeof(self) weakSelf = self;
  [self
      performModelAndViewUpdates:^(GridSnapshot* snapshot) {
        [weakSelf applyModelAndViewUpdatesForRemovalOfItemWithID:removedItem
                                          selectedItemIdentifier:
                                              selectedItemIdentifier
                                                        snapshot:snapshot];
      }
      completion:^{
        [weakSelf modelAndViewUpdatesForRemovalDidCompleteForItemWithID:
                      removedItem.tabSwitcherItem.identifier];
      }];

  if (_mode == TabGridMode::kSearch && _searchText.length) {
    [self updateSearchResultsHeader];
  }
}

- (void)selectItemWithIdentifier:(GridItemIdentifier*)selectedItemIdentifier {
  if ([self.selectedItemIdentifier isEqual:selectedItemIdentifier]) {
    return;
  }

  self.selectedItemIdentifier = selectedItemIdentifier;
  [self updateSelectedCollectionViewItemRingAndBringIntoView:NO];
}

- (void)replaceItem:(GridItemIdentifier*)item
    withReplacementItem:(GridItemIdentifier*)replacementItem {
  CHECK((item.type != GridItemType::kSuggestedActions) &&
        (replacementItem.type != GridItemType::kSuggestedActions));

  NSIndexPath* existingItemIndexPath =
      [self.diffableDataSource indexPathForItemIdentifier:item];

  if (!existingItemIndexPath) {
    return;
  }

  BOOL replacementItemIsEqualToItem = [replacementItem isEqual:item];

  // Consistency check: `replacementItem` is either equal to item or not in the
  // collection view.
  CHECK(replacementItemIsEqualToItem ||
        ![self.diffableDataSource indexPathForItemIdentifier:replacementItem]);

  GridSnapshot* snapshot = self.diffableDataSource.snapshot;
  if (replacementItemIsEqualToItem) {
    [snapshot reconfigureItemsWithIdentifiers:@[ item ]];
  } else {
    // Add the new item before the existing item.
    [snapshot insertItemsWithIdentifiers:@[ replacementItem ]
                beforeItemWithIdentifier:item];
    [snapshot deleteItemsWithIdentifiers:@[ item ]];
  }
  [self.diffableDataSource applySnapshot:snapshot animatingDifferences:NO];
}

- (void)moveItem:(GridItemIdentifier*)item
      beforeItem:(GridItemIdentifier*)nextItemIdentifier {
  if (_mode == TabGridMode::kSearch) {
    // Prevent moving items while viewing search results.
    return;
  }

  if (!item) {
    return;
  }

  __weak __typeof(self) weakSelf = self;
  [self
      performModelAndViewUpdates:^(GridSnapshot* snapshot) {
        [weakSelf applyModelAndViewUpdatesForMoveOfItem:item
                                             beforeItem:nextItemIdentifier
                                               snapshot:snapshot];
      }
      completion:^{
        [weakSelf modelAndViewUpdatesForMoveDidComplete];
      }];
}

- (void)bringItemIntoView:(GridItemIdentifier*)item animated:(BOOL)animated {
  // Scrolling in UICollectionView can be flaky in tests due to layout race
  // conditions. We attempt to scroll synchronously for immediate visual
  // feedback. We also scroll asynchronously as a fallback to ensure scrolling
  // happens after pending layout updates are processed.
  [self scrollToItem:item animated:animated];

  __weak __typeof(self) weakSelf = self;
  dispatch_async(dispatch_get_main_queue(), ^{
    if (!weakSelf || weakSelf.collectionView.isTracking) {
      return;
    }
    [weakSelf scrollToItem:item animated:animated];
  });
}

// Helper to scroll to `item` if it is not already visible.
- (void)scrollToItem:(GridItemIdentifier*)item animated:(BOOL)animated {
  NSIndexPath* indexPath =
      [self.diffableDataSource indexPathForItemIdentifier:item];
  if (!indexPath) {
    return;
  }
  if ([self.collectionView.indexPathsForVisibleItems
          containsObject:indexPath]) {
    return;
  }
  [self.collectionView
      scrollToItemAtIndexPath:indexPath
             atScrollPosition:UICollectionViewScrollPositionCenteredVertically
                     animated:animated];
}

- (void)dismissModals {
  [self.collectionView.contextMenuInteraction dismissMenu];
  [_closeTabConfirmationAlert.presentingViewController
      dismissViewControllerAnimated:NO
                         completion:nil];
  _closeTabConfirmationAlert = nil;
}

- (void)reload {
  [self.collectionView reloadData];
}

#pragma mark - Suggested Actions Section

- (void)updateSuggestedActionsSection {
  if (!self.suggestedActionsDelegate) {
    return;
  }

  // In search mode if there is already a search query, and the suggested
  // actions section is not yet added, add it. Otherwise remove the section if
  // it exists and the search mode is not active.
  GridSnapshot* snapshot = self.diffableDataSource.snapshot;
  if (self.mode == TabGridMode::kSearch && self.searchText.length) {
    if (!self.showingSuggestedActions) {
      [snapshot appendSectionsWithIdentifiers:@[
        kSuggestedActionsSectionIdentifier
      ]];
      GridItemIdentifier* itemIdentifier =
          [GridItemIdentifier suggestedActionsIdentifier];
      [snapshot appendItemsWithIdentifiers:@[ itemIdentifier ]];

      self.showingSuggestedActions = YES;
    }
  } else {
    if (self.showingSuggestedActions) {
      [snapshot deleteSectionsWithIdentifiers:@[
        kSuggestedActionsSectionIdentifier
      ]];
      self.showingSuggestedActions = NO;
    }
  }
  [self.diffableDataSource applySnapshot:snapshot animatingDifferences:NO];
}

#pragma mark - Private helpers for joint model and view updates

// Performs model and view updates together.
- (void)performModelAndViewUpdates:
            (void (^)(GridSnapshot* snapshot))modelAndViewUpdates
                        completion:(ProceduralBlock)completion {
  self.updating = YES;
  // Synchronize model and diffable snapshot updates.
  GridSnapshot* snapshot = self.diffableDataSource.snapshot;
  modelAndViewUpdates(snapshot);
  __weak __typeof(self) weakSelf = self;
  [self.diffableDataSource applySnapshot:snapshot
                    animatingDifferences:YES
                              completion:^{
                                if (weakSelf) {
                                  completion();
                                  weakSelf.updating = NO;
                                }
                              }];

  if ([self shouldShowEmptyState]) {
    [self animateEmptyStateIn];
  } else {
    [self removeEmptyStateAnimated:YES];
  }

  [self updateVisibleCellIdentifiers];
}

// Makes the required changes to the data source when a new item is inserted
// before the given `nextItemIdentifier`. If `nextItemIdentifier` is nil,
// `item` is append at the end of the section.
- (void)applyModelAndViewUpdatesForInsertionOfItem:(GridItemIdentifier*)item
                                      beforeItemID:(GridItemIdentifier*)
                                                       nextItemIdentifier
                            selectedItemIdentifier:
                                (GridItemIdentifier*)selectedItemIdentifier
                                          snapshot:(GridSnapshot*)snapshot {
  CHECK(item.type == GridItemType::kTab || item.type == GridItemType::kGroup);
  // There are crash reports that showed there were cases where the open tabs
  // section is not present in the snapshot. If so, don't perform the update.
  // See crbug.com/40069795 for more details.
  NSInteger section =
      [snapshot indexOfSectionIdentifier:kGridOpenTabsSectionIdentifier];
  DUMP_WILL_BE_CHECK(section != NSNotFound)
      << base::SysNSStringToUTF8([snapshot description]);
  if (section == NSNotFound) {
    return;
  }

  // Consistency check: `item`'s ID is not in the collection view.
  CHECK(![self.diffableDataSource indexPathForItemIdentifier:item]);

  self.selectedItemIdentifier = selectedItemIdentifier;

  if (nextItemIdentifier) {
    [snapshot insertItemsWithIdentifiers:@[ item ]
                beforeItemWithIdentifier:nextItemIdentifier];
  } else {
    [snapshot appendItemsWithIdentifiers:@[ item ]
               intoSectionWithIdentifier:kGridOpenTabsSectionIdentifier];
  }
}

// Makes the required changes when a new item has been inserted.
- (void)modelAndViewUpdatesForInsertionDidCompleteForItemIdentifier:
    (GridItemIdentifier*)item {
  [self updateSelectedCollectionViewItemRingAndBringIntoView:NO];
}

// Makes the required changes to the data source when an existing item is
// removed.
- (void)applyModelAndViewUpdatesForRemovalOfItemWithID:
            (GridItemIdentifier*)removedItemIdentifier
                                selectedItemIdentifier:
                                    (GridItemIdentifier*)selectedItemIdentifier
                                              snapshot:(GridSnapshot*)snapshot {
  self.selectedItemIdentifier = selectedItemIdentifier;
  [self.mutator removeFromSelectionItemID:removedItemIdentifier];

  [snapshot deleteItemsWithIdentifiers:@[ removedItemIdentifier ]];
}

// Makes the required changes when a new item has been removed.
- (void)modelAndViewUpdatesForRemovalDidCompleteForItemWithID:
    (web::WebStateID)removedItemID {
  NSInteger numberOfTabs = [self numberOfTabs];
  if (numberOfTabs > 0) {
    [self updateSelectedCollectionViewItemRingAndBringIntoView:NO];
  }
  [self.delegate gridViewController:self didRemoveItemWithID:removedItemID];
}

// Makes the required changes to the data source when an existing item is moved.
- (void)applyModelAndViewUpdatesForMoveOfItem:(GridItemIdentifier*)item
                                   beforeItem:
                                       (GridItemIdentifier*)nextItemIdentifier
                                     snapshot:(GridSnapshot*)snapshot {
  if (nextItemIdentifier) {
    [snapshot moveItemWithIdentifier:item
            beforeItemWithIdentifier:nextItemIdentifier];
  } else {
    NSArray<GridItemIdentifier*>* items = [snapshot
        itemIdentifiersInSectionWithIdentifier:kGridOpenTabsSectionIdentifier];
    GridItemIdentifier* lastItem = items.lastObject;
    if ([lastItem isEqual:item]) {
      return;
    }

    // If there is no last item (empty section), append the item.
    if (!lastItem) {
      [snapshot appendItemsWithIdentifiers:@[ item ]
                 intoSectionWithIdentifier:kGridOpenTabsSectionIdentifier];
      return;
    }

    // If the moved item was pinned, it does not belong to the collection view
    // yet.
    if ([snapshot indexOfItemIdentifier:item] == NSNotFound) {
      [snapshot insertItemsWithIdentifiers:@[ item ]
                   afterItemWithIdentifier:lastItem];
    } else {
      [snapshot moveItemWithIdentifier:item afterItemWithIdentifier:lastItem];
    }
  }
}

// Makes the required changes when an item has been moved.
- (void)modelAndViewUpdatesForMoveDidComplete {
  [self.delegate gridViewControllerDidMoveItem:self];
}

#pragma mark - Private properties

- (NSUInteger)selectedIndex {
  if (!self.selectedItemIdentifier) {
    return NSNotFound;
  }
  NSIndexPath* selectedIndexPath = [self.diffableDataSource
      indexPathForItemIdentifier:self.selectedItemIdentifier];
  if (selectedIndexPath) {
    return selectedIndexPath.item;
  }
  return NSNotFound;
}

#pragma mark - Protected

- (TabGridMode)mode {
  return _mode;
}

- (void)createRegistrations {
  __weak __typeof(self) weakSelf = self;

  // Register GridCell.
  auto configureGridCell =
      ^(GridCell* cell, NSIndexPath* indexPath, TabSwitcherItem* item) {
        [weakSelf configureCell:cell withItem:item atIndex:indexPath.item];
      };
  _gridCellRegistration = [UICollectionViewCellRegistration
      registrationWithCellClass:GridCell.class
           configurationHandler:configureGridCell];

  // Register GroupGridCell.
  auto configureGroupGridCell =
      ^(GroupGridCell* cell, NSIndexPath* indexPath, TabGroupItem* item) {
        [weakSelf configureGroupCell:cell withItem:item atIndex:indexPath.item];
      };
  _groupGridCellRegistration = [UICollectionViewCellRegistration
      registrationWithCellClass:GroupGridCell.class
           configurationHandler:configureGroupGridCell];

  // Register SuggestedActionsGridCell.
  auto configureSuggestedActionsCell =
      ^(SuggestedActionsGridCell* suggestedActionsCell, NSIndexPath* indexPath,
        id item) {
        CHECK(weakSelf.suggestedActionsViewController);
        suggestedActionsCell.suggestedActionsView =
            weakSelf.suggestedActionsViewController.view;
      };
  _suggestedActionsCellRegistration = [UICollectionViewCellRegistration
      registrationWithCellClass:SuggestedActionsGridCell.class
           configurationHandler:configureSuggestedActionsCell];

  // Register GridHeader.
  auto configureGridHeader =
      ^(GridHeader* gridHeader, NSString* elementKind, NSIndexPath* indexPath) {
        NSString* sectionIdentifier = [weakSelf.diffableDataSource
            sectionIdentifierForIndex:indexPath.section];
        [weakSelf configureGridHeader:gridHeader
                 forSectionIdentifier:sectionIdentifier];
      };
  _gridHeaderRegistration = [UICollectionViewSupplementaryRegistration
      registrationWithSupplementaryClass:[GridHeader class]
                             elementKind:UICollectionElementKindSectionHeader
                    configurationHandler:configureGridHeader];
}

- (UICollectionReusableView*)headerForSectionAtIndexPath:
    (NSIndexPath*)indexPath {
  UICollectionViewSupplementaryRegistration* registration;
  switch (_mode) {
    case TabGridMode::kNormal:
      return nil;
    case TabGridMode::kSelection:
      NOTREACHED() << "Should not happen.";
    case TabGridMode::kSearch:
      registration = _gridHeaderRegistration;
      break;
  }
  return [self.collectionView
      dequeueConfiguredReusableSupplementaryViewWithRegistration:registration
                                                    forIndexPath:indexPath];
}

- (UICollectionViewCell*)cellForItemAtIndexPath:(NSIndexPath*)indexPath
                                 itemIdentifier:
                                     (GridItemIdentifier*)itemIdentifier {
  switch (itemIdentifier.type) {
    case GridItemType::kInactiveTabsButton:
      // Must be handled in the subclasses.
      NOTREACHED();
    case GridItemType::kTab: {
      UICollectionViewCellRegistration* registration = _gridCellRegistration;
      return [self.collectionView
          dequeueConfiguredReusableCellWithRegistration:registration
                                           forIndexPath:indexPath
                                                   item:itemIdentifier
                                                            .tabSwitcherItem];
    }
    case GridItemType::kGroup: {
      UICollectionViewCellRegistration* registration =
          _groupGridCellRegistration;
      return [self.collectionView
          dequeueConfiguredReusableCellWithRegistration:registration
                                           forIndexPath:indexPath
                                                   item:itemIdentifier
                                                            .tabGroupItem];
    }
    case GridItemType::kSuggestedActions: {
      UICollectionViewCellRegistration* registration =
          _suggestedActionsCellRegistration;
      return [self.collectionView
          dequeueConfiguredReusableCellWithRegistration:registration
                                           forIndexPath:indexPath
                                                   item:itemIdentifier];
    }
    case GridItemType::kActivitySummary:
      // Must be handled in the subclasses.
      NOTREACHED();
  }
}

- (void)updateSelectedCollectionViewItemRingAndBringIntoView:
    (BOOL)shouldBringItemIntoView {
  if (_mode == TabGridMode::kSelection) {
    return;
  }

  // Deselects all the collection view items.
  NSArray<NSIndexPath*>* indexPathsForSelectedItems =
      [self.collectionView indexPathsForSelectedItems];
  for (NSIndexPath* itemIndexPath in indexPathsForSelectedItems) {
    [self.collectionView deselectItemAtIndexPath:itemIndexPath animated:NO];
  }

  // Select the collection view item for the selected index.
  NSInteger selectedIndex = self.selectedIndex;
  CHECK(selectedIndex >= 0);
  // Check `selectedIndex` boundaries in order to filter out possible race
  // conditions while mutating the collection.
  if (selectedIndex == NSNotFound || selectedIndex >= [self numberOfTabs]) {
    return;
  }
  NSIndexPath* selectedIndexPath = [self indexPathForTabIndex:selectedIndex];
  UICollectionViewScrollPosition scrollPosition =
      shouldBringItemIntoView ? UICollectionViewScrollPositionCenteredVertically
                              : UICollectionViewScrollPositionNone;
  [self.collectionView selectItemAtIndexPath:selectedIndexPath
                                    animated:NO
                              scrollPosition:scrollPosition];

  GridCell* selectedCell = ObjCCast<GridCell>(
      [self.collectionView cellForItemAtIndexPath:selectedIndexPath]);
  selectedCell.layoutGuideCenter = self.layoutGuideCenter;
  [selectedCell registerAsSelectedCellGuide];
}

- (void)updateTabsSectionHeaderType {
  self.gridLayout.tabsSectionHeaderType =
      [self tabsSectionHeaderTypeForMode:_mode];
  [self.gridLayout invalidateLayout];
}

- (TabsSectionHeaderType)tabsSectionHeaderTypeForMode:(TabGridMode)mode {
  switch (mode) {
    case TabGridMode::kNormal:
    case TabGridMode::kSelection:
      return TabsSectionHeaderType::kNone;
    case TabGridMode::kSearch:
      if (_searchText.length == 0) {
        return TabsSectionHeaderType::kNone;
      }
      return TabsSectionHeaderType::kSearch;
  }
}

- (void)addAdditionalItemsToSnapshot:(GridSnapshot*)snapshot {
  // Base class implementation is doing nothing.
}

- (void)updateSnapshotForModeUpdate:(GridSnapshot*)snapshot {
  // Base class implementation is doing nothing.
}

- (MenuScenarioHistogram)scenarioForContextMenu {
  switch (_mode) {
    case TabGridMode::kSearch:
      return kMenuScenarioHistogramTabGridSearchResult;
    case TabGridMode::kNormal:
    case TabGridMode::kSelection:
      return kMenuScenarioHistogramTabGridEntry;
  }
}

#pragma mark - Private

// Lays the empty state out between the `safeAreaHorizontalInsets`, if set, by
// making them `backgroundView`'s margins. The background view's own safe area
// can't be used, for the same reason as `contentInsets`.
- (void)applySafeAreaHorizontalInsetsToBackgroundView:(UIView*)backgroundView {
  if (!_safeAreaHorizontalInsets.has_value()) {
    return;
  }
  backgroundView.insetsLayoutMarginsFromSafeArea = NO;
  backgroundView.layoutMargins = *_safeAreaHorizontalInsets;
}

- (void)voiceOverStatusDidChange {
  self.collectionView.dragInteractionEnabled =
      [self shouldEnableDrapAndDropInteraction];
}

- (void)preferredContentSizeCategoryDidChange {
  [self.collectionView.collectionViewLayout invalidateLayout];
}

// Returns YES if drag and drop is enabled.
// TODO(crbug.com/40824160): Enable dragging items from search results.
- (BOOL)shouldEnableDrapAndDropInteraction {
  // Dragging multiple tabs to reorder them is not supported. So there is no
  // need to enable dragging when multiple items are selected in devices that
  // don't support multiple windows.
  BOOL modeSupportsDragAndDrop =
      (self.mode == TabGridMode::kSelection && _multipleScenesAvailable) ||
      self.mode == TabGridMode::kNormal;
  // Don't enable drag and drop when voice over is enabled.
  return !UIAccessibilityIsVoiceOverRunning() && modeSupportsDragAndDrop;
}

// Configures `groupCell`'s identifier and title synchronously, and pass the
// list of `TabSnapshotAndFavicon` asynchronously with information from `item`.
// Updates the `cell`'s theme to this view controller's theme. This view
// controller becomes the delegate for the cell.
- (void)configureGroupCell:(GroupGridCell*)cell
                  withItem:(TabGroupItem*)item
                   atIndex:(NSUInteger)index {
  CHECK(cell);
  CHECK(item);
  GridItemIdentifier* groupItemIdentifier =
      [[GridItemIdentifier alloc] initWithGroupItem:item];
  cell.delegate = self;
  cell.theme = self.theme;
  cell.itemIdentifier = groupItemIdentifier;
  cell.tabGroupColorPalette = item.tabGroupColorPalette;
  cell.tabsCount = item.numberOfTabsInGroup;
  cell.title = item.title;
  cell.accessibilityIdentifier = GroupGridCellAccessibilityIdentifier(index);
  cell.layoutType =
      [self layoutTypeForContainerSize:self.collectionView.bounds.size
                            isGridCell:NO];
  id<BaseGridMediatorItemProvider> gridProvider = self.gridProvider;
  cell.facePileProvider =
      [gridProvider facePileProviderForItem:groupItemIdentifier];

  if (self.mode == TabGridMode::kSelection) {
    if ([gridProvider isItemSelected:groupItemIdentifier]) {
      cell.state = GridCellStateEditingSelected;
    } else {
      cell.state = GridCellStateEditingUnselected;
    }
  } else {
    cell.state = GridCellStateNotEditing;
  }

  cell.activityLabelData =
      [gridProvider activityLabelDataForItem:groupItemIdentifier];
  cell.underActorControl = [gridProvider isItemActuated:groupItemIdentifier];

  if (_highlightedGroupIndexPath) {
    NSUInteger newGroupIndexPath = _highlightedGroupIndexPath.item;
    if (_isNewGroupShiftingToDifferentFinalIndexPath &&
        _isGroupBeingCreatedFromDragAndDrop) {
      // If the new group cell being created will have a different final index
      // path, then `index` path will be mismatched with
      // `_highlightedGroupIndexPath`.
      newGroupIndexPath--;
    }
    if (newGroupIndexPath == index) {
      [cell setHighlightForGrouping:YES];
      _isGroupBeingCreatedFromDragAndDrop = NO;
      _isNewGroupShiftingToDifferentFinalIndexPath = NO;
      // Delay highlight reset animation.
      dispatch_after(
          dispatch_time(
              DISPATCH_TIME_NOW,
              static_cast<int64_t>(kGridCellHighlightDuration * NSEC_PER_SEC)),
          dispatch_get_main_queue(), ^{
            [cell setHighlightForGrouping:NO];
          });
    }
  }

  auto completionBlock = ^(TabGroupItem* innerItem, NSInteger tabIndex,
                           TabSnapshotAndFavicon* tabSnapshotAndFavicon) {
    if ([cell.itemIdentifier.tabGroupItem isEqual:innerItem]) {
      [cell configureTabSnapshotAndFavicon:tabSnapshotAndFavicon
                                  tabIndex:tabIndex];
    }
  };
  [gridProvider fetchTabGroupItemSnapshotsAndFavicons:item
                                           completion:completionBlock];
}

// Configures `cell`'s identifier and title synchronously, and favicon and
// snapshot asynchronously with information from `item`. Updates the `cell`'s
// theme to this view controller's theme. This view controller becomes the
// delegate for the cell.
- (void)configureCell:(GridCell*)cell
             withItem:(TabSwitcherItem*)item
              atIndex:(NSUInteger)index {
  CHECK(cell);
  CHECK(item);
  GridItemIdentifier* itemIdentifier =
      [[GridItemIdentifier alloc] initWithTabItem:item];
  cell.delegate = self;
  cell.theme = self.theme;
  cell.itemIdentifier = itemIdentifier;
  cell.title = item.title;
  [cell setAccessibilityIdentifiersWithIndex:index];
  cell.layoutType =
      [self layoutTypeForContainerSize:self.collectionView.bounds.size
                            isGridCell:YES];
  id<BaseGridMediatorItemProvider> gridProvider = self.gridProvider;
  if (self.mode == TabGridMode::kSelection) {
    if ([gridProvider isItemSelected:itemIdentifier]) {
      cell.state = GridCellStateEditingSelected;
    } else {
      cell.state = GridCellStateEditingUnselected;
    }
  } else {
    cell.state = GridCellStateNotEditing;
  }
  if ([cell.itemIdentifier isEqual:self.selectedItemIdentifier]) {
    cell.layoutGuideCenter = self.layoutGuideCenter;
    [cell registerAsSelectedCellGuide];
  }

  auto completion = ^(TabSwitcherItem* innerItem,
                      TabSnapshotAndFavicon* tabSnapshotAndFavicon) {
    // Only apply changes if the cell is not already reused for another
    // item.
    if ([cell.itemIdentifier.tabSwitcherItem isEqual:innerItem]) {
      cell.icon = tabSnapshotAndFavicon.favicon;
      cell.snapshot = tabSnapshotAndFavicon.snapshot;
    }
  };
  [self.snapshotAndfaviconDataSource fetchTabSnapshotAndFavicon:item
                                                     completion:completion];

  web::WebStateID itemID = item.identifier;
  [self.priceCardDataSource
      priceCardForIdentifier:itemID
                  completion:^(PriceCardItem* priceCardItem) {
                    if (priceCardItem &&
                        cell.itemIdentifier.tabSwitcherItem.identifier ==
                            itemID) {
                      [cell setPriceDrop:priceCardItem.price
                           previousPrice:priceCardItem.previousPrice];
                    } else {
                      [cell hidePriceDrop];
                    }
                  }];
  cell.opacity = 1.0f;
  if (item.showsActivity) {
    cell.snapshot = nil;
    [cell showSnapshotActivityIndicator];
    [cell showFaviconActivityIndicator];
  } else {
    [cell hideSnapshotActivityIndicator];
    [cell hideFaviconActivityIndicator];
  }

  cell.activityLabelData =
      [gridProvider activityLabelDataForItem:itemIdentifier];
  cell.underActorControl = [gridProvider isItemActuated:itemIdentifier];

  if (![self.pointerInteractionCells containsObject:cell]) {
    [cell addInteraction:[[UIPointerInteraction alloc] initWithDelegate:self]];
    // `self.pointerInteractionCells` is only expected to get as large as the
    // number of reusable grid cells in memory.
    [self.pointerInteractionCells addObject:cell];
  }
  if (ios::provider::IsRaccoonEnabled()) {
    [self setHoverEffectToCell:cell];
  }
}

// Tells the delegate that the user tapped the item with identifier
// corresponding to `indexPath`.
- (void)tappedItemAtIndexPath:(NSIndexPath*)indexPath {
  // Speculative fix for crbug.com/1134663, where this method is called while
  // updates from a tab insertion are processing.
  // *** Do not add any code before this check. ***
  if (self.updating) {
    return;
  }

  NSString* sectionIdentifier =
      [self.diffableDataSource sectionIdentifierForIndex:indexPath.section];
  CHECK(
      [sectionIdentifier isEqualToString:kInactiveTabButtonSectionIdentifier] ||
      [sectionIdentifier isEqualToString:kGridOpenTabsSectionIdentifier] ||
      [sectionIdentifier isEqualToString:kTabGroupHeaderSectionIdentifier]);

  GridItemIdentifier* itemIdentifier =
      [self.diffableDataSource itemIdentifierForIndexPath:indexPath];

  CHECK(itemIdentifier.type == GridItemType::kInactiveTabsButton ||
        itemIdentifier.type == GridItemType::kGroup ||
        itemIdentifier.type == GridItemType::kTab ||
        itemIdentifier.type == GridItemType::kActivitySummary);

  [self.mutator userTappedOnItemID:itemIdentifier];
  if (_mode == TabGridMode::kSelection) {
    // Reconfigure the item.
    [self reconfigureItem:itemIdentifier];
  }

  switch (itemIdentifier.type) {
    case GridItemType::kInactiveTabsButton: {
      [self.delegate didTapInactiveTabsButtonInGridViewController:self];
      break;
    }
    case GridItemType::kTab: {
      web::WebStateID itemID = itemIdentifier.tabSwitcherItem.identifier;
      [self.delegate gridViewController:self didSelectItemWithID:itemID];
      break;
    }
    case GridItemType::kGroup: {
      base::RecordAction(
          base::UserMetricsAction("MobileTabGridTabGroupCellTapped"));
      const TabGroup* group = itemIdentifier.tabGroupItem.tabGroup;
      if (group) {
        [self.delegate gridViewController:self didSelectGroup:group];
      }
      break;
    }
    case GridItemType::kSuggestedActions:
      NOTREACHED();
    case GridItemType::kActivitySummary:
      // No-op.
      break;
  }
}

// Animates the empty state into view.
- (void)animateEmptyStateIn {
  [self.emptyStateAnimator stopAnimation:YES];
  self.emptyStateAnimator = [[UIViewPropertyAnimator alloc]
      initWithDuration:1.0 - self.emptyStateView.alpha
          dampingRatio:1.0
            animations:^{
              self.emptyStateView.alpha = 1.0;
              self.emptyStateView.transform = CGAffineTransformIdentity;
            }];
  [self.emptyStateAnimator startAnimation];
}

// Removes the empty state out of view, with animation if `animated` is YES.
- (void)removeEmptyStateAnimated:(BOOL)animated {
  [self.emptyStateAnimator stopAnimation:YES];
  auto removeEmptyState = ^{
    self.emptyStateView.alpha = 0.0;
    self.emptyStateView.transform = CGAffineTransformScale(
        CGAffineTransformIdentity, /*sx=*/0.9, /*sy=*/0.9);
  };
  if (animated) {
    self.emptyStateAnimator = [[UIViewPropertyAnimator alloc]
        initWithDuration:self.emptyStateView.alpha
            dampingRatio:1.0
              animations:removeEmptyState];
    [self.emptyStateAnimator startAnimation];
  } else {
    removeEmptyState();
  }
}

// Update visible cells identifier, following a reorg of cells.
- (void)updateVisibleCellIdentifiers {
  for (NSIndexPath* indexPath in self.collectionView
           .indexPathsForVisibleItems) {
    UICollectionViewCell* cell =
        [self.collectionView cellForItemAtIndexPath:indexPath];
    if (![cell isKindOfClass:[GridCell class]]) {
      continue;
    }
    NSUInteger itemIndex = base::checked_cast<NSUInteger>(indexPath.item);
    GridCell* gridCell = base::apple::ObjCCast<GridCell>(cell);
    [gridCell setAccessibilityIdentifiersWithIndex:itemIndex];
  }
}

- (BOOL)shouldShowEmptyState {
  if (self.showingSuggestedActions) {
    return NO;
  }
  return self.gridEmpty;
}

// Updates the number of results found on the search open tabs section header.
- (void)updateSearchResultsHeader {
  CHECK_EQ(_mode, TabGridMode::kSearch);
  CHECK_GT(_searchText.length, 0ul);
  NSInteger tabSectionIndex = [self.diffableDataSource
      indexForSectionIdentifier:kGridOpenTabsSectionIdentifier];
  GridHeader* headerView = base::apple::ObjCCast<
      GridHeader>([self.collectionView
      supplementaryViewForElementKind:UICollectionElementKindSectionHeader
                          atIndexPath:[NSIndexPath
                                          indexPathForRow:0
                                                inSection:tabSectionIndex]]);
  if (!headerView) {
    return;
  }
  NSString* resultsCount = [@([self numberOfTabs]) stringValue];
  headerView.value =
      l10n_util::GetNSStringF(IDS_IOS_TABS_SEARCH_OPEN_TABS_COUNT,
                              base::SysNSStringToUTF16(resultsCount));
}

// Returns the number of tabs in the collection view.
- (NSInteger)numberOfTabs {
  NSInteger sectionIndex = [self.diffableDataSource
      indexForSectionIdentifier:kGridOpenTabsSectionIdentifier];
  return [self.collectionView numberOfItemsInSection:sectionIndex];
}

// Returns the IndexPath of the item having the `ID`.
- (NSIndexPath*)indexPathForID:(web::WebStateID)ID {
  TabSwitcherItem* tabItem = [[TabSwitcherItem alloc] initWithIdentifier:ID];
  GridItemIdentifier* lookupItemIdentifier =
      [[GridItemIdentifier alloc] initWithTabItem:tabItem];
  return
      [self.diffableDataSource indexPathForItemIdentifier:lookupItemIdentifier];
}

// Returns the indexPath for the tab at `index`.
- (NSIndexPath*)indexPathForTabIndex:(NSInteger)index {
  NSInteger sectionIndex = [_diffableDataSource
      indexForSectionIdentifier:kGridOpenTabsSectionIdentifier];
  return [NSIndexPath indexPathForItem:index inSection:sectionIndex];
}

// Sets the hover effect to a cell. The shape of the hover effect is exactly the
// same as the border of a selected tab.
- (void)setHoverEffectToCell:(UICollectionViewCell*)cell {
  DCHECK(ios::provider::IsRaccoonEnabled());
  CGFloat margin =
      kGridCellSelectionRingTintWidth + kGridCellSelectionRingGapWidth;
  cell.hoverStyle = [UIHoverStyle
      styleWithShape:[UIShape
                         fixedRectShapeWithRect:CGRectMake(
                                                    -margin, -margin,
                                                    cell.bounds.size.width +
                                                        margin * 2,
                                                    cell.bounds.size.height +
                                                        margin * 2)
                                   cornerRadius:kGridCellCornerRadius +
                                                margin]];
}

// Reconfigures `itemIdentifier`.
- (void)reconfigureItem:(GridItemIdentifier*)itemIdentifier {
  GridSnapshot* snapshot = self.diffableDataSource.snapshot;
  [snapshot reconfigureItemsWithIdentifiers:@[ itemIdentifier ]];
  [self.diffableDataSource applySnapshot:snapshot animatingDifferences:NO];
}

// Return the layout type based on the aspect ratio of `containerSize`, whether
// the cell is currently a grid cell (as opposed to a cell showing a preview of
// a tab group), and whether the current cell height is below a threshold in
// scenarios where it would be better to use EmptyThumbnailLayoutTypePortrait
// instead of EmptyThumbnailLayoutTypeCenteredPortrait.
- (EmptyThumbnailLayoutType)layoutTypeForContainerSize:(CGSize)containerSize
                                            isGridCell:(BOOL)isGridCell {
  const CGFloat aspectRatio =
      TabGridItemAspectRatio(containerSize, self.view.window.windowScene);
  CGFloat cellHeight =
      aspectRatio * containerSize.width /
      TabGridColumnsCount(containerSize,
                          self.traitCollection.preferredContentSizeCategory);
  if (aspectRatio < 1) {
    return EmptyThumbnailLayoutTypeLandscape;
  } else if (isGridCell) {
    return EmptyThumbnailLayoutTypeCenteredPortrait;
  } else if (IsRegularXRegularSizeClass(self)) {
    if (cellHeight < kCellMaxHeightForEmptyThumbnailCenteredPortraitLayout) {
      return EmptyThumbnailLayoutTypePortrait;
    } else {
      return EmptyThumbnailLayoutTypeCenteredPortrait;
    }
  }
  return EmptyThumbnailLayoutTypePortrait;
}

// Calculates the entry drag direction based on the relative position between
// `sourceIndexPath` (`dragLocation` if `sourceIndexPath` is not available) and
// `targetIndexPath`.
- (DragEntrySide)calculateEntryDirectionFromSource:(NSIndexPath*)sourceIndexPath
                                          toTarget:(NSIndexPath*)targetIndexPath
                                      dragLocation:(CGPoint)dragLocation {
  if (!targetIndexPath || [sourceIndexPath isEqual:targetIndexPath]) {
    return DragEntrySideNone;
  }

  // Get the frame of the source and target items
  UICollectionViewLayoutAttributes* sourceAttrs =
      [self.collectionView layoutAttributesForItemAtIndexPath:sourceIndexPath];
  UICollectionViewLayoutAttributes* targetAttrs =
      [self.collectionView layoutAttributesForItemAtIndexPath:targetIndexPath];
  if (!targetAttrs) {
    return DragEntrySideNone;
  }

  // Use the centers of the cells for a stable vector calculation. If center is
  // not available because a cell from another window is being dragged over,
  // then use the drag location.
  CGPoint sourceCenter = sourceAttrs ? sourceAttrs.center : dragLocation;
  CGPoint targetCenter = targetAttrs.center;
  CGFloat deltaX = targetCenter.x - sourceCenter.x;
  CGFloat deltaY = targetCenter.y - sourceCenter.y;
  if (fabs(deltaX) > fabs(deltaY)) {
    // Horizontal direction.
    if (deltaX > 0) {
      return DragEntrySideLeft;  // Moving from Left to Right
    } else {
      return DragEntrySideRight;  // Moving from Right to Left
    }
  } else {
    // Vertical direction.
    if (deltaY > 0) {
      return DragEntrySideUp;  // Moving from Top to Bottom
    } else {
      return DragEntrySideDown;  // Moving from Bottom to Top
    }
  }
}

// Returns NO if the drag has gone through to the far side of a cell at
// `destinationItemIndexPath`.
- (BOOL)shouldGroupForDragAtLocation:(CGPoint)locationInCollectionView
                   inCellAtIndexPath:(NSIndexPath*)destinationItemIndexPath
                  withEntryDirection:(DragEntrySide)entryDirection {
  UICollectionViewLayoutAttributes* attributes = [self.collectionView
      layoutAttributesForItemAtIndexPath:destinationItemIndexPath];
  CGRect cellFrame = attributes.frame;
  switch (entryDirection) {
    case DragEntrySideLeft:  // Entered from Left, Reorder zone is the
      // rightmost 20%.
      if (locationInCollectionView.x >
          (cellFrame.origin.x +
           cellFrame.size.width * (1.0 - kDragReorderMargin))) {
        return NO;
      }
      break;
    case DragEntrySideRight:  // Entered from Right, Reorder zone is the
      // leftmost 20%.
      if (locationInCollectionView.x <
          (cellFrame.origin.x + cellFrame.size.width * kDragReorderMargin)) {
        return NO;
      }
      break;
    case DragEntrySideUp:  // Entered from Top, Reorder zone is the
      // bottommost 20%.
      if (locationInCollectionView.y >
          (cellFrame.origin.y +
           cellFrame.size.height * (1.0 - kDragReorderMargin))) {
        return NO;
      }
      break;
    case DragEntrySideDown:  // Entered from Bottom, Reorder zone is the
      // topmost 20%.
      if (locationInCollectionView.y <
          (cellFrame.origin.y + cellFrame.size.height * kDragReorderMargin)) {
        return NO;
      }
      break;
    case DragEntrySideNone:
      return NO;
  }
  return YES;
}

// Highlights the cell at `indexPath`.
- (void)highlightCellAtIndexPath:(NSIndexPath*)indexPath {
  if (_highlightedGroupIndexPath == indexPath) {
    return;
  }
  [self clearCurrentlyHighlightedCell];
  UICollectionViewCell* cell =
      [self.collectionView cellForItemAtIndexPath:indexPath];
  if ([cell isKindOfClass:[GridCell class]]) {
    GridCell* gridCell = ObjCCastStrict<GridCell>(cell);
    [gridCell setHighlightForGrouping:YES];
  } else if ([cell isKindOfClass:[GroupGridCell class]]) {
    GroupGridCell* groupGridCell = ObjCCastStrict<GroupGridCell>(cell);
    [groupGridCell setHighlightForGrouping:YES];
  }
  _highlightedGroupIndexPath = indexPath;
}

// Resets the currently highlighted cell.
- (void)clearCurrentlyHighlightedCell {
  if (_isGroupBeingCreatedFromDragAndDrop) {
    // If a group is being created, then separate logic will handle the
    // highlight reset.
    return;
  }
  if (_highlightedGroupIndexPath) {
    UICollectionViewCell* cell =
        [self.collectionView cellForItemAtIndexPath:_highlightedGroupIndexPath];
    if ([cell isKindOfClass:[GridCell class]]) {
      GridCell* gridCell = ObjCCastStrict<GridCell>(cell);
      [gridCell setHighlightForGrouping:NO];
    } else if ([cell isKindOfClass:[GroupGridCell class]]) {
      GroupGridCell* groupGridCell = ObjCCastStrict<GroupGridCell>(cell);
      [groupGridCell setHighlightForGrouping:NO];
    }
    [self.entryDirectionCache removeObjectForKey:_highlightedGroupIndexPath];
    _highlightedGroupIndexPath = nil;
  }
}

@end
