// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_tiles_collection_view_layout.h"

#import <algorithm>

#import "ios/chrome/browser/content_suggestions/magic_stack/public/magic_stack_constants.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/public/most_visited_tiles_constants.h"
#import "ios/chrome/browser/content_suggestions/ui/cells/content_suggestions_tile_layout_util.h"
#import "ios/chrome/browser/ntp/public/new_tab_page_feature.h"

namespace {

// Multiplier for peeking the first off-screen element.
constexpr CGFloat kPeekInsetMultiplierCompactWidth = 0.6;
constexpr CGFloat kPeekInsetMultiplierRegularWidth = 0.85;

// Minimum width per item so `UICollectionViewCompositionalLayout` never
// produces empty layout attributes during transient narrow or zero-width
// layout passes.
constexpr CGFloat kMinimumItemWidth = 1.0;

// Returns the peeking inset for the first off-screen element.
CGFloat PeekInsetForCollectionView(UITraitCollection* trait_collection) {
  CGFloat peek_inset_multiplier =
      trait_collection.horizontalSizeClass == UIUserInterfaceSizeClassCompact
          ? kPeekInsetMultiplierCompactWidth
          : kPeekInsetMultiplierRegularWidth;
  return MostVisitedIconContainerSize() * peek_inset_multiplier;
}

// Creates a section in the collection view layout.
NSCollectionLayoutSection* GetSectionForMostVisitedTilesCollectionView(
    NSUInteger item_count,
    NSUInteger max_visible_items,
    CGFloat container_width,
    UITraitCollection* trait_collection) {
  CGFloat items_per_group = MIN(item_count, max_visible_items);
  NSCollectionLayoutDimension* estimated_height_dimension =
      [NSCollectionLayoutDimension
          estimatedDimension:GetAimButtonRefactorArm() ==
                                     AimButtonRefactorArm::kAimAsModule
                                 ? MostVisitedIconContainerSize()
                                 : kMostVisitedTileIconSize];

  NSCollectionLayoutDimension* item_width_dimension =
      [NSCollectionLayoutDimension
          fractionalWidthDimension:1.0 / items_per_group];
  NSCollectionLayoutItem* item = [NSCollectionLayoutItem
      itemWithLayoutSize:
          [NSCollectionLayoutSize
              sizeWithWidthDimension:item_width_dimension
                     heightDimension:estimated_height_dimension]];
  NSDirectionalEdgeInsets content_insets =
      GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsModule
          ? kMostVisitedContainerInsets
          : kMagicStackContainerInsets;
  CGFloat spacing = ContentSuggestionsTilesHorizontalSpacing(trait_collection);
  // Group configuration.
  CGFloat group_width =
      container_width - content_insets.leading - content_insets.trailing;
  if (item_count > max_visible_items) {
    // Allow peeking the first off-screen element.
    group_width -= PeekInsetForCollectionView(trait_collection);
  }
  // Ensure `group_width` remains strictly larger than the combined inter-item
  // spacing so every subitem receives a positive width and the compositional
  // layout always emits layout attributes for visible cells.
  CGFloat minimum_group_width =
      items_per_group * kMinimumItemWidth + (items_per_group - 1) * spacing;
  group_width = std::max(minimum_group_width, group_width);
  NSCollectionLayoutDimension* group_width_dimension =
      [NSCollectionLayoutDimension absoluteDimension:group_width];
  NSCollectionLayoutGroup* group = [NSCollectionLayoutGroup
      horizontalGroupWithLayoutSize:
          [NSCollectionLayoutSize
              sizeWithWidthDimension:group_width_dimension
                     heightDimension:estimated_height_dimension]
                   repeatingSubitem:item
                              count:items_per_group];
  group.interItemSpacing = [NSCollectionLayoutSpacing fixedSpacing:spacing];
  // Section configuration.
  NSCollectionLayoutSection* section =
      [NSCollectionLayoutSection sectionWithGroup:group];
  section.orthogonalScrollingBehavior =
      UICollectionLayoutSectionOrthogonalScrollingBehaviorContinuous;
  section.interGroupSpacing = spacing;
  section.contentInsets = content_insets;
  return section;
}

}  // namespace

@implementation MostVisitedTilesCollectionViewLayout

- (instancetype)initWithItemCount:(NSUInteger)count {
  UICollectionViewCompositionalLayoutConfiguration* config =
      [[UICollectionViewCompositionalLayoutConfiguration alloc] init];
  __weak __typeof(self) weakSelf = self;
  UICollectionViewCompositionalLayoutSectionProvider sectionProvider =
      ^NSCollectionLayoutSection*(
          NSInteger sectionIndex,
          id<NSCollectionLayoutEnvironment> layoutEnvironment) {
        return [weakSelf sectionForLayoutEnvironment:layoutEnvironment
                                           itemCount:count];
      };

  self = [super initWithSectionProvider:sectionProvider configuration:config];
  if (self) {
    _maxVisibleItems = MostVisitedMaximumVisibleItemsOnScreen();
  }
  return self;
}

#pragma mark - Properties

- (void)setMaxVisibleItems:(NSUInteger)maxVisibleItems {
  if (_maxVisibleItems == maxVisibleItems) {
    return;
  }
  _maxVisibleItems = maxVisibleItems;
  [self invalidateLayout];
}

#pragma mark - UICollectionViewLayout

- (BOOL)shouldInvalidateLayoutForBoundsChange:(CGRect)newBounds {
  // Skip `[super shouldInvalidateLayoutForBoundsChange:]`: the section layout
  // only depends on container width and vertical scrolling is disabled, so
  // height-only and origin-only bounds changes do not need invalidation.
  // Returning NO for non-positive widths intentionally retains the previous
  // valid layout attributes until the collection view returns to a positive
  // width.
  return newBounds.size.width > 0 &&
         newBounds.size.width != self.collectionView.bounds.size.width;
}

#pragma mark - Private

// Returns the compositional layout section for `layoutEnvironment` and
// `itemCount`.
- (NSCollectionLayoutSection*)
    sectionForLayoutEnvironment:
        (id<NSCollectionLayoutEnvironment>)layoutEnvironment
                      itemCount:(NSUInteger)itemCount {
  return GetSectionForMostVisitedTilesCollectionView(
      itemCount, self.maxVisibleItems,
      layoutEnvironment.container.contentSize.width,
      layoutEnvironment.traitCollection);
}

@end
