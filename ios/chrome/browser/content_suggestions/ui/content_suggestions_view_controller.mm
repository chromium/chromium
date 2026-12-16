// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_view_controller.h"

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/task/sequenced_task_runner.h"
#import "components/ntp_tiles/constants.h"
#import "ios/chrome/browser/content_suggestions/model/content_suggestions_metrics_recorder.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/public/most_visited_tiles_constants.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_item.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_tile_view.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_tiles_collection_view.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_tiles_config.h"
#import "ios/chrome/browser/content_suggestions/public/content_suggestions_constants.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_collection_utils.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_image_data_source.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_view_controller_audience.h"
#import "ios/chrome/browser/drag_and_drop/model/url_drag_drop_handler.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_constants.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_feature.h"
#import "ios/chrome/browser/ntp/ui_bundled/ntp_card_background_view.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"

namespace {

// Corner radius for the most visited tiles container.
constexpr CGFloat kModuleContainerCornerRadius = 24.0;

// Bottom padding for the most visited tiles container.
constexpr CGFloat kMVTContainerBottomPadding = 10.0;
// TODO(crbug.com/542594099): Remove "UICleanup" suffix when the NTP clean up is
// launched.
constexpr CGFloat kMVTContainerBottomPaddingUICleanup = 16.0;

// Spacing between content suggestions modules in the stack view.
constexpr CGFloat kStackViewSpacing = 12.0;

}  // namespace

@interface ContentSuggestionsViewController () <UIGestureRecognizerDelegate,
                                                URLDropDelegate>

@property(nonatomic, strong) URLDragDropHandler* dragDropHandler;

@end

@implementation ContentSuggestionsViewController {
  // AIM button displayed as a module in the
  // `_contentSuggestionsModuleStackView`.
  UIView* _aimModuleView;
  // Constraint setting `_aimModuleView`'s width equal to its height.
  NSLayoutConstraint* _aimModuleWidthConstraint;

  // Tile view inside `_aimModuleView`.
  MostVisitedTileView* _aimTileView;
  // Whether AI Mode is allowed.
  BOOL _isAIMAllowed;
  // The custom title for the AIM module.
  NSString* _aimTitle;
  // The custom icon for the AIM module.
  UIImage* _aimIcon;
  // The custom accessibility label for the AIM module.
  NSString* _aimAccessibilityLabel;

  // Most Visited tiles collection view.
  MostVisitedTilesCollectionView* _mostVisitedCollectionView;
  // Most Visited tiles collection displayed as a module in the
  // `_contentSuggestionsModuleStackView`.
  UIView* _mostVisitedView;
  // Horizontal stack view containing content suggestions modules.
  UIStackView* _contentSuggestionsModuleStackView;
  raw_ptr<UrlLoadingBrowserAgent> _urlLoadingBrowserAgent;
}

- (instancetype)init {
  return [super initWithNibName:nil bundle:nil];
}

#pragma mark - Public

- (UrlLoadingBrowserAgent*)urlLoadingBrowserAgent {
  return _urlLoadingBrowserAgent.get();
}

- (void)setUrlLoadingBrowserAgent:
    (UrlLoadingBrowserAgent*)urlLoadingBrowserAgent {
  _urlLoadingBrowserAgent = urlLoadingBrowserAgent;
}

- (void)setAIMAllowed:(BOOL)isAIMAllowed {
  CHECK_EQ(GetAimButtonRefactorArm(), AimButtonRefactorArm::kAimAsModule);
  if (isAIMAllowed == _isAIMAllowed) {
    return;
  }
  _isAIMAllowed = isAIMAllowed;
  _aimModuleView.hidden = !isAIMAllowed;
  _aimModuleWidthConstraint.active = isAIMAllowed;
  _mostVisitedCollectionView.maxVisibleItems =
      MostVisitedMaximumVisibleItemsOnScreen(/*aim_available=*/isAIMAllowed);
}

- (void)setAIMTitle:(NSString*)title
                  icon:(UIImage*)icon
    accessibilityLabel:(NSString*)accessibilityLabel {
  CHECK_EQ(GetAimButtonRefactorArm(), AimButtonRefactorArm::kAimAsModule);
  _aimTitle = [title copy];
  _aimIcon = icon;
  _aimAccessibilityLabel = [accessibilityLabel copy];
  [_aimTileView configureAsAIMTileWithTitle:_aimTitle
                                       icon:_aimIcon
                         accessibilityLabel:_aimAccessibilityLabel];
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];

  self.dragDropHandler = [[URLDragDropHandler alloc] init];
  self.dragDropHandler.dropDelegate = self;
  [self.view addInteraction:[[UIDropInteraction alloc]
                                initWithDelegate:self.dragDropHandler]];
  self.view.backgroundColor = [UIColor clearColor];
  self.view.accessibilityIdentifier = kContentSuggestionsCollectionIdentifier;

  if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsModule) {
    _aimModuleView = [self createAIMModule];
  }

  _contentSuggestionsModuleStackView = [self createModuleStackView];
  _contentSuggestionsModuleStackView.translatesAutoresizingMaskIntoConstraints =
      NO;
  [self.view addSubview:_contentSuggestionsModuleStackView];

  [NSLayoutConstraint activateConstraints:@[
    [_contentSuggestionsModuleStackView.leadingAnchor
        constraintEqualToAnchor:self.view.leadingAnchor],
    [_contentSuggestionsModuleStackView.trailingAnchor
        constraintEqualToAnchor:self.view.trailingAnchor],
    [_contentSuggestionsModuleStackView.topAnchor
        constraintEqualToAnchor:self.view.topAnchor
                       constant:content_suggestions::HeaderBottomPadding(
                                    self.traitCollection)],
    [_contentSuggestionsModuleStackView.bottomAnchor
        constraintEqualToAnchor:self.view.bottomAnchor],
  ]];

  if (_mostVisitedView) {
    [self embedViews];
  }
}

- (void)viewWillDisappear:(BOOL)animated {
  [super viewWillDisappear:animated];
  [self.audience viewWillDisappear];
}

#pragma mark - UIGestureRecognizerDelegate

- (BOOL)gestureRecognizer:(UIGestureRecognizer*)gestureRecognizer
       shouldReceiveTouch:(UITouch*)touch {
  return touch.view.accessibilityIdentifier !=
             ntp_home::FakeOmniboxAccessibilityID() &&
         touch.view.superview.accessibilityIdentifier !=
             ntp_home::FakeOmniboxAccessibilityID();
}

#pragma mark - URLDropDelegate

- (BOOL)canHandleURLDropInView:(UIView*)view {
  return YES;
}

- (void)view:(UIView*)view didDropURL:(const GURL&)URL atPoint:(CGPoint)point {
  self.urlLoadingBrowserAgent->Load(UrlLoadParams::InCurrentTab(URL));
}

#pragma mark - ContentSuggestionsConsumer

- (void)setMostVisitedTilesConfig:(MostVisitedTilesConfig*)config {
  if (_mostVisitedView) {
    [_mostVisitedView removeFromSuperview];
  }
  if (!config) {
    _mostVisitedCollectionView = nil;
    _mostVisitedView = nil;
    return;
  }

  MostVisitedTilesCollectionView* collectionView =
      [[MostVisitedTilesCollectionView alloc] initWithConfig:config];
  collectionView.maxVisibleItems =
      MostVisitedMaximumVisibleItemsOnScreen(/*aim_available=*/_isAIMAllowed);
  _mostVisitedCollectionView = collectionView;
  __weak __typeof(self) weakSelf = self;
  collectionView.onContentSizeChanged = ^(CGSize) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(^{
          [weakSelf.audience contentSuggestionsWasUpdated];
        }));
  };

  _mostVisitedView =
      [self createContainerForContentSuggestionsModule:collectionView];

  if (self.isViewLoaded) {
    [self embedViews];
  }

  for (MostVisitedItem* item in config.mostVisitedItems) {
    [ContentSuggestionsMetricsRecorder recordMostVisitedTileShown:item
                                                          atIndex:item.index];
  }

  [ContentSuggestionsMetricsRecorder recordMostVisitedTilesShown];
}

#pragma mark - Private

// Embeds views in the horizontal `_contentSuggestionsModuleStackView`.
- (void)embedViews {
  if (!_mostVisitedView || !_contentSuggestionsModuleStackView) {
    return;
  }

  if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsModule) {
    if (_aimModuleView) {
      [_contentSuggestionsModuleStackView addArrangedSubview:_aimModuleView];
    }
  }
  [_contentSuggestionsModuleStackView addArrangedSubview:_mostVisitedView];
}

// Creates a horizontal stack view for content suggestions modules.
- (UIStackView*)createModuleStackView {
  UIStackView* stackView = [[UIStackView alloc] init];
  stackView.translatesAutoresizingMaskIntoConstraints = NO;
  stackView.distribution = UIStackViewDistributionFill;
  stackView.alignment = UIStackViewAlignmentFill;
  stackView.axis = UILayoutConstraintAxisHorizontal;
  stackView.spacing = kStackViewSpacing;
  return stackView;
}

// Helper for `-createContainerForContentSuggestionsModule:withInsets:`
// without custom insets.
- (UIView*)createContainerForContentSuggestionsModule:(UIView*)moduleView {
  return [self createContainerForContentSuggestionsModule:moduleView
                                               withInsets:{0}];
}

// Returns a container with `insets` holding the given content suggestions
// `moduleView`.
- (UIView*)createContainerForContentSuggestionsModule:(UIView*)moduleView
                                           withInsets:
                                               (NSDirectionalEdgeInsets)insets {
  UIView* container = [[UIView alloc] init];
  container.translatesAutoresizingMaskIntoConstraints = NO;

  UIView* backgroundView = [[NTPCardBackgroundView alloc] init];
  backgroundView.translatesAutoresizingMaskIntoConstraints = NO;
  container.layer.cornerRadius = kModuleContainerCornerRadius;
  container.clipsToBounds = YES;

  [container addSubview:backgroundView];
  AddSameConstraints(container, backgroundView);

  [container addSubview:moduleView];
  CGFloat bottomPadding = IsNewTabPageUICleanupEnabled()
                              ? kMVTContainerBottomPaddingUICleanup
                              : kMVTContainerBottomPadding;
  [NSLayoutConstraint activateConstraints:@[
    [moduleView.topAnchor constraintEqualToAnchor:container.topAnchor
                                         constant:insets.top],
    [moduleView.leadingAnchor constraintEqualToAnchor:container.leadingAnchor
                                             constant:insets.leading],
    [moduleView.trailingAnchor constraintEqualToAnchor:container.trailingAnchor
                                              constant:insets.trailing],
    [moduleView.bottomAnchor
        constraintEqualToAnchor:container.bottomAnchor
                       constant:-(insets.bottom + bottomPadding)],
  ]];
  return container;
}

// Returns a module containing an AI Mode button.
- (UIView*)createAIMModule {
  CHECK_EQ(GetAimButtonRefactorArm(), AimButtonRefactorArm::kAimAsModule);

  MostVisitedTileView* aimTile =
      [[MostVisitedTileView alloc] initWithFrame:CGRectZero];
  [aimTile configureAsAIMTileWithTitle:_aimTitle
                                  icon:_aimIcon
                    accessibilityLabel:_aimAccessibilityLabel];

  aimTile.translatesAutoresizingMaskIntoConstraints = NO;
  aimTile.isAccessibilityElement = YES;
  aimTile.accessibilityTraits = UIAccessibilityTraitButton;
  aimTile.accessibilityIdentifier =
      kContentSuggestionsAIMModuleAccessibilityIdentifier;
  [aimTile addGestureRecognizer:[[UITapGestureRecognizer alloc]
                                    initWithTarget:self
                                            action:@selector(aimModuleTapped)]];
  _aimTileView = aimTile;
  NSDirectionalEdgeInsets insets = {kMostVisitedContainerInsets.top, 0.0,
                                    kMostVisitedContainerInsets.bottom, 0.0};

  UIView* aimModuleView =
      [self createContainerForContentSuggestionsModule:aimTile
                                            withInsets:insets];
  aimModuleView.hidden = !_isAIMAllowed;
  _aimModuleWidthConstraint = [aimModuleView.widthAnchor
      constraintEqualToAnchor:aimModuleView.heightAnchor];
  _aimModuleWidthConstraint.active = !aimModuleView.isHidden;
  return aimModuleView;
}

#pragma mark - Actions

- (void)aimModuleTapped {
  CHECK_EQ(GetAimButtonRefactorArm(), AimButtonRefactorArm::kAimAsModule);
  CHECK(_isAIMAllowed);
  [self.audience didTapAIMModule];
}

@end
