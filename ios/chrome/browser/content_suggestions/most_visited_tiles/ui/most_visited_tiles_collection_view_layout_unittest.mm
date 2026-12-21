// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_tiles_collection_view_layout.h"

#import <UIKit/UIKit.h>

#import "base/strings/string_number_conversions.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/public/most_visited_tiles_constants.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_item.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_tiles_collection_view.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_tiles_config.h"
#import "ios/chrome/browser/ntp/public/new_tab_page_feature.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {

// Number of Most Visited tile items (exceeds max visible items so peeking is
// active, plus one trailing "+" button item).
constexpr int kTileCount = 6;
constexpr NSInteger kExpectedItemCount = kTileCount + 1;

// Test window dimensions.
constexpr CGFloat kWindowWidth = 1024.0;
constexpr CGFloat kWindowHeight = 768.0;

// Default iPad module dimensions for the collection view under test.
constexpr CGFloat kDefaultWidth = 430.0;
constexpr CGFloat kDefaultHeight = 120.0;

// Module dimensions when AI Mode is shown as a standalone module alongside the
// Most Visited Tiles.
constexpr CGFloat kAimAsModuleWidth = 320.0;
constexpr CGFloat kAimAsModuleHeight = 100.0;

// Bounds-change test dimensions for height-only and width-change transitions.
constexpr CGFloat kHeightChangeDelta = 40.0;
constexpr CGFloat kUpdatedWidth = 320.0;

// Creates a `MostVisitedTilesCollectionView` populated with `kTileCount` most
// visited items (plus the trailing "+" tile) embedded inside `window`.
MostVisitedTilesCollectionView* CreateCollectionViewInWindow(UIWindow* window) {
  NSMutableArray<MostVisitedItem*>* items =
      [NSMutableArray arrayWithCapacity:kTileCount];
  for (int i = 0; i < kTileCount; ++i) {
    MostVisitedItem* item = [[MostVisitedItem alloc] init];
    item.title = [NSString stringWithFormat:@"Site %d", i];
    item.URL = GURL("https://example.com/");
    item.index = i;
    [items addObject:item];
  }
  MostVisitedTilesConfig* config =
      [[MostVisitedTilesConfig alloc] initWithLayoutGuideCenter:nil];
  config.mostVisitedItems = items;

  MostVisitedTilesCollectionView* collection_view =
      [[MostVisitedTilesCollectionView alloc] initWithConfig:config];
  collection_view.translatesAutoresizingMaskIntoConstraints = YES;
  [window addSubview:collection_view];
  return collection_view;
}

// Verifies that `collection_view` has positive content height and every item
// has valid layout attributes with positive width and height.
void ExpectValidLayoutAttributes(
    MostVisitedTilesCollectionView* collection_view) {
  EXPECT_GT(collection_view.contentSize.height, 0.0);
  NSInteger item_count = [collection_view numberOfItemsInSection:0];
  ASSERT_EQ(item_count, kExpectedItemCount);
  UICollectionViewLayout* layout = collection_view.collectionViewLayout;
  for (NSInteger i = 0; i < item_count; ++i) {
    NSIndexPath* index_path = [NSIndexPath indexPathForItem:i inSection:0];
    UICollectionViewLayoutAttributes* attributes =
        [layout layoutAttributesForItemAtIndexPath:index_path];
    ASSERT_NE(attributes, nil) << "Missing attributes for item " << i;
    EXPECT_GT(attributes.frame.size.width, 0.0)
        << "Non-positive width for item " << i;
    EXPECT_GT(attributes.frame.size.height, 0.0)
        << "Non-positive height for item " << i;
  }
}

// Returns the layout width of the first item in `collection_view`.
CGFloat FirstItemWidth(MostVisitedTilesCollectionView* collection_view) {
  NSIndexPath* index_path = [NSIndexPath indexPathForItem:0 inSection:0];
  UICollectionViewLayoutAttributes* attributes =
      [collection_view.collectionViewLayout
          layoutAttributesForItemAtIndexPath:index_path];
  EXPECT_NE(attributes, nil);
  return attributes.frame.size.width;
}

}  // namespace

class MostVisitedTilesCollectionViewLayoutTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    feature_list_.InitAndDisableFeature(kAimButtonRefactor);
    window_ = [[UIWindow alloc]
        initWithFrame:CGRectMake(0, 0, kWindowWidth, kWindowHeight)];
    id<UITraitOverrides> trait_overrides = window_.traitOverrides;
    trait_overrides.horizontalSizeClass = UIUserInterfaceSizeClassRegular;
    trait_overrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;
    window_.hidden = NO;
  }

  void TearDown() override {
    window_.hidden = YES;
    window_ = nil;
    PlatformTest::TearDown();
  }

  base::test::ScopedFeatureList feature_list_;
  UIWindow* window_;
};

// Tests that shrinking a laid-out collection view with peeking tiles to narrow
// positive widths does not crash with `NSInternalInconsistencyException`, keeps
// layout attributes valid, and recovers its original item width when expanded.
TEST_F(MostVisitedTilesCollectionViewLayoutTest,
       LayoutSurvivesNarrowWidthBoundsChange) {
  MostVisitedTilesCollectionView* collection_view =
      CreateCollectionViewInWindow(window_);
  collection_view.frame = CGRectMake(0, 0, kDefaultWidth, kDefaultHeight);
  [collection_view layoutIfNeeded];
  ExpectValidLayoutAttributes(collection_view);
  ASSERT_GT(collection_view.visibleCells.count, 0U);
  const CGFloat initial_item_width = FirstItemWidth(collection_view);

  // Includes `120.0` (positive raw `group_width` smaller than inter-item
  // spacing) and narrower widths producing negative raw `group_width`.
  for (CGFloat width : {120.0, 75.0, 46.0, 1.5}) {
    collection_view.frame = CGRectMake(0, 0, width, kDefaultHeight);
    [collection_view layoutIfNeeded];
    ExpectValidLayoutAttributes(collection_view);
  }

  // Verify the layout recovers its original item width after expanding back.
  collection_view.frame = CGRectMake(0, 0, kDefaultWidth, kDefaultHeight);
  [collection_view layoutIfNeeded];
  ExpectValidLayoutAttributes(collection_view);
  EXPECT_FLOAT_EQ(FirstItemWidth(collection_view), initial_item_width);
}

// Tests that explicitly invalidating the layout while the collection view has
// zero width still produces valid layout attributes without crashing and
// recovers when expanded back to full width.
TEST_F(MostVisitedTilesCollectionViewLayoutTest,
       LayoutSurvivesZeroWidthAfterExplicitInvalidation) {
  MostVisitedTilesCollectionView* collection_view =
      CreateCollectionViewInWindow(window_);
  collection_view.frame = CGRectMake(0, 0, kDefaultWidth, kDefaultHeight);
  [collection_view layoutIfNeeded];
  ExpectValidLayoutAttributes(collection_view);
  ASSERT_GT(collection_view.visibleCells.count, 0U);
  const CGFloat initial_item_width = FirstItemWidth(collection_view);

  collection_view.frame = CGRectMake(0, 0, 0, kDefaultHeight);
  [collection_view.collectionViewLayout invalidateLayout];
  [collection_view layoutIfNeeded];
  ExpectValidLayoutAttributes(collection_view);

  collection_view.frame = CGRectMake(0, 0, kDefaultWidth, kDefaultHeight);
  [collection_view layoutIfNeeded];
  ExpectValidLayoutAttributes(collection_view);
  EXPECT_FLOAT_EQ(FirstItemWidth(collection_view), initial_item_width);
}

// Tests that narrow layouts remain valid and recover their original item width
// when the AI Mode button is displayed as a standalone module alongside the
// Most Visited Tiles.
TEST_F(MostVisitedTilesCollectionViewLayoutTest,
       LayoutSurvivesNarrowWidthInAimAsModule) {
  feature_list_.Reset();
  feature_list_.InitAndEnableFeatureWithParameters(
      kAimButtonRefactor,
      {{kAimButtonRefactorArmParam, base::NumberToString(static_cast<int>(
                                        AimButtonRefactorArm::kAimAsModule))}});

  MostVisitedTilesCollectionView* collection_view =
      CreateCollectionViewInWindow(window_);
  collection_view.maxVisibleItems =
      MostVisitedMaximumVisibleItemsOnScreen(/*aim_available=*/YES);
  collection_view.frame =
      CGRectMake(0, 0, kAimAsModuleWidth, kAimAsModuleHeight);
  [collection_view layoutIfNeeded];
  ExpectValidLayoutAttributes(collection_view);
  ASSERT_GT(collection_view.visibleCells.count, 0U);
  const CGFloat initial_item_width = FirstItemWidth(collection_view);

  for (CGFloat width : {90.0, 46.0, 1.5}) {
    collection_view.frame = CGRectMake(0, 0, width, kAimAsModuleHeight);
    [collection_view layoutIfNeeded];
    ExpectValidLayoutAttributes(collection_view);
  }

  collection_view.frame =
      CGRectMake(0, 0, kAimAsModuleWidth, kAimAsModuleHeight);
  [collection_view layoutIfNeeded];
  ExpectValidLayoutAttributes(collection_view);
  EXPECT_FLOAT_EQ(FirstItemWidth(collection_view), initial_item_width);
}

// Tests that `-shouldInvalidateLayoutForBoundsChange:` only invalidates when
// transitioning to a different positive width.
TEST_F(MostVisitedTilesCollectionViewLayoutTest,
       InvalidatesLayoutOnlyForPositiveWidthChange) {
  MostVisitedTilesCollectionView* collection_view =
      CreateCollectionViewInWindow(window_);
  collection_view.frame = CGRectMake(0, 0, kDefaultWidth, kDefaultHeight);
  [collection_view layoutIfNeeded];

  UICollectionViewLayout* layout = collection_view.collectionViewLayout;
  EXPECT_FALSE([layout
      shouldInvalidateLayoutForBoundsChange:CGRectMake(0, 0, 0,
                                                       kDefaultHeight)]);
  EXPECT_FALSE([layout
      shouldInvalidateLayoutForBoundsChange:CGRectMake(
                                                0, 0, kDefaultWidth,
                                                kDefaultHeight +
                                                    kHeightChangeDelta)]);
  EXPECT_TRUE([layout
      shouldInvalidateLayoutForBoundsChange:CGRectMake(0, 0, kUpdatedWidth,
                                                       kDefaultHeight)]);
}
