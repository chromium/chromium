// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <UIKit/UIKit.h>

#import <memory>
#import <string>
#import <utility>

#import "base/apple/foundation_util.h"
#import "base/memory/raw_ptr.h"
#import "base/test/task_environment.h"
#import "components/tab_groups/tab_group_color.h"
#import "components/tab_groups/tab_group_id.h"
#import "components/tab_groups/tab_group_visual_data.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/tab_switcher/tab_strip/ui/swift.h"
#import "ios/chrome/browser/tab_switcher/tab_strip/ui/swift_constants_for_objective_c.h"
#import "ios/chrome/browser/tab_switcher/tab_strip/ui/tab_strip_tab_cell.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_group_item.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_switcher_item.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/web_state_id.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

namespace {

constexpr CGFloat kCompactWidth = 360.0;
constexpr CGFloat kNarrowRegularWidth = 500.0;
constexpr CGFloat kRegularWidth = 700.0;
constexpr CGFloat kWideRegularWidth = 1100.0;
constexpr CGFloat kHeightTransitionDelta = 10.0;
constexpr CGFloat kBoundsChangeDelta = 10.0;
constexpr NSUInteger kDynamicTabCount = 5;
constexpr NSUInteger kOverflowTabCount = 30;
constexpr NSUInteger kLastOverflowTabIndex = kOverflowTabCount - 1;
constexpr NSUInteger kNarrowViewportTargetTabIndex = 5;
constexpr CGFloat kRubberBandOverscroll = 40.0;
constexpr CGFloat kScrollOffsetTolerance = 1.0;
// Tolerance for edges that Auto Layout derives from the same anchor, whose
// frames can still differ in their last bits.
constexpr CGFloat kLayoutTolerance = 0.001;

using TransitionCompletion =
    void (^)(id<UIViewControllerTransitionCoordinatorContext> context);

// Calls `-stopMocking` on `mock` when destroyed so partial mocks are always
// torn down, even on early assertion failures.
class ScopedStopMock {
 public:
  explicit ScopedStopMock(OCMockObject* mock) : mock_(mock) {}
  ScopedStopMock(const ScopedStopMock&) = delete;
  ScopedStopMock& operator=(const ScopedStopMock&) = delete;
  ~ScopedStopMock() { [mock_ stopMocking]; }

 private:
  __strong OCMockObject* mock_;
};

// Returns the index of the interior tab whose unclamped frame straddles
// `edge_x`, or `NSNotFound` if none does.
NSInteger FindEdgeIndex(CGFloat edge_x,
                        CGFloat section_inset_left,
                        CGFloat full_tab_width,
                        CGFloat item_step) {
  for (NSInteger i = 1; i < static_cast<NSInteger>(kOverflowTabCount) - 1;
       ++i) {
    const CGFloat raw_min_x = section_inset_left + i * item_step;
    const CGFloat raw_max_x = raw_min_x + full_tab_width;
    if (raw_min_x < edge_x && raw_max_x > edge_x) {
      return i;
    }
  }
  return NSNotFound;
}

// Creates a mock transition coordinator whose
// `animateAlongsideTransition:completion:` captures the latest completion block
// into `captured_completion` (when non-null) and, when `register_count` is
// non-null, increments it on each registration.
id<UIViewControllerTransitionCoordinator> CreateMockTransitionCoordinator(
    TransitionCompletion __strong* captured_completion,
    int* register_count = nullptr) {
  id<UIViewControllerTransitionCoordinator> mock_coordinator =
      OCMProtocolMock(@protocol(UIViewControllerTransitionCoordinator));
  OCMStub(
      [mock_coordinator
          animateAlongsideTransition:[OCMArg any]
                          completion:[OCMArg
                                         checkWithBlock:^BOOL(
                                             TransitionCompletion completion) {
                                           if (captured_completion) {
                                             *captured_completion =
                                                 [completion copy];
                                           }
                                           return YES;
                                         }]])
      .andDo(^(NSInvocation* invocation) {
        if (register_count) {
          ++(*register_count);
        }
      })
      .andReturn(YES);
  return mock_coordinator;
}

}  // namespace

class TabStripViewControllerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    animations_were_enabled_ = UIView.areAnimationsEnabled;
    [UIView setAnimationsEnabled:NO];
    view_controller_ = [[TabStripViewController alloc] init];
    view_controller_.traitOverrides.verticalSizeClass =
        UIUserInterfaceSizeClassRegular;
  }

  void TearDown() override {
    if (view_controller_.viewLoaded) {
      [view_controller_.view removeFromSuperview];
    }
    view_controller_ = nil;
    items_ = nil;
    [UIView setAnimationsEnabled:animations_were_enabled_];
    PlatformTest::TearDown();
  }

  // Returns the collection view owned by `view_controller_`.
  UICollectionView* CollectionView() {
    return chrome_test_util::FindViewByClass<UICollectionView>(
        view_controller_.view);
  }

  // Returns the new tab button owned by `view_controller_`.
  UIView* NewTabButton() {
    return chrome_test_util::FindViewWithPredicate(
        view_controller_.view, ^BOOL(UIView* subview) {
          return [NSStringFromClass([subview class])
              containsString:@"TabStripNewTabButton"];
        });
  }

  // Returns the placeholder subview of `view_controller_.view` at its leading
  // edge, painted like the strip, or `nil` if there is none.
  UIView* LeadingPlaceholder() {
    UIView* root_view = view_controller_.view;
    UICollectionView* collection_view = CollectionView();
    return chrome_test_util::FindViewWithPredicate(
        root_view, ^BOOL(UIView* subview) {
          return subview.superview == root_view && subview != collection_view &&
                 CGRectGetMinX(subview.frame) == 0 &&
                 [subview.backgroundColor isEqual:root_view.backgroundColor];
        });
  }

  // Returns the realized cell at `item_index` in section 0, or `nil` if
  // unrealized.
  UICollectionViewCell* CellAtIndex(NSInteger item_index) {
    return [CollectionView()
        cellForItemAtIndexPath:[NSIndexPath indexPathForItem:item_index
                                                   inSection:0]];
  }

  // Returns the realized `TabStripTabCell` at `item_index` in section 0.
  TabStripTabCell* TabCellAtIndex(NSInteger item_index) {
    return base::apple::ObjCCastStrict<TabStripTabCell>(
        CellAtIndex(item_index));
  }

  // Returns the maximum horizontal content offset for the collection view.
  CGFloat MaxScrollOffsetX() {
    UICollectionView* collection_view = CollectionView();
    return collection_view.contentSize.width -
           CGRectGetWidth(collection_view.bounds);
  }

  // Attaches and lays out the strip visible in Regular x Regular at `width`.
  void LayoutStrip(CGFloat width = kRegularWidth) {
    UIView* view = view_controller_.view;
    view.hidden = NO;
    view_controller_.traitOverrides.horizontalSizeClass =
        UIUserInterfaceSizeClassRegular;
    view.frame =
        CGRectMake(0, 0, width, TabStripCollectionViewConstants.height);
    AttachAndLayoutStrip();
  }

  // Attaches and lays out the strip hidden in Compact x Regular (folded).
  void LayoutFoldedStrip() {
    UIView* view = view_controller_.view;
    view.hidden = YES;
    view_controller_.traitOverrides.horizontalSizeClass =
        UIUserInterfaceSizeClassCompact;
    view.frame =
        CGRectMake(0, 0, kCompactWidth, TabStripCollectionViewConstants.height);
    AttachAndLayoutStrip();
  }

  // Creates `count` ungrouped tab items, stores them in `items_`, and returns
  // their corresponding strip identifiers.
  NSMutableArray<TabStripItemIdentifier*>* CreateTabs(NSUInteger count) {
    NSMutableArray<TabSwitcherItem*>* items = [NSMutableArray array];
    NSMutableArray<TabStripItemIdentifier*>* identifiers =
        [NSMutableArray array];
    for (NSUInteger i = 0; i < count; ++i) {
      TabSwitcherItem* item = [[TabSwitcherItem alloc]
          initWithIdentifier:web::WebStateID::NewUnique()];
      [items addObject:item];
      [identifiers addObject:[TabStripItemIdentifier tabIdentifier:item]];
    }
    items_ = items;
    return identifiers;
  }

  // Creates `kOverflowTabCount` ungrouped tab items, stores them in `items_`,
  // and returns their corresponding strip identifiers.
  NSMutableArray<TabStripItemIdentifier*>* CreateOverflowTabs() {
    return CreateTabs(kOverflowTabCount);
  }

  // Populates the strip with `count` ungrouped tabs, stored in `items_`,
  // selecting `items_[selected_index]`.
  void PopulateTabsWithCount(NSUInteger count, NSUInteger selected_index) {
    NSMutableArray<TabStripItemIdentifier*>* identifiers = CreateTabs(count);
    [view_controller_ populateWithItems:identifiers
                           selectedItem:items_[selected_index]
                               itemData:@{}
                            itemParents:@{}];
    if (view_controller_.viewLoaded) {
      [CollectionView() layoutIfNeeded];
    }
  }

  // Populates the strip with `kOverflowTabCount` ungrouped tabs, stored in
  // `items_`, selecting `items_[selected_index]`.
  void PopulateTabs(NSUInteger selected_index) {
    PopulateTabsWithCount(kOverflowTabCount, selected_index);
  }

  // Holds handles for a populated tab group and its single grouped tab.
  struct TabGroupSetup {
    raw_ptr<const TabGroup> tab_group = nullptr;
    TabGroupItem* group_item = nil;
    TabSwitcherItem* grouped_tab = nil;
  };

  // Creates a single-tab group in `web_state_list_` with `title` and
  // `is_collapsed`.
  TabGroupSetup CreateTabGroup(std::u16string title, bool is_collapsed) {
    const int inserted_index =
        web_state_list_.InsertWebState(std::make_unique<web::FakeWebState>());
    tab_groups::TabGroupVisualData visual_data(
        std::move(title), tab_groups::TabGroupColorId::kBlue, is_collapsed);
    const TabGroup* tab_group = web_state_list_.CreateGroup(
        {inserted_index}, visual_data, tab_groups::TabGroupId::GenerateNew());
    TabGroupItem* group_item =
        [[TabGroupItem alloc] initWithTabGroup:tab_group];
    TabSwitcherItem* grouped_tab = [[TabSwitcherItem alloc]
        initWithIdentifier:web::WebStateID::NewUnique()];
    return {tab_group, group_item, grouped_tab};
  }

  // Populates `kOverflowTabCount` ungrouped tabs followed by a collapsed group
  // containing one tab, selecting `items_[0]`.
  TabGroupSetup PopulateTabsWithCollapsedGroup() {
    TabGroupSetup setup = CreateTabGroup(u"Group", /*is_collapsed=*/true);
    NSMutableArray<TabStripItemIdentifier*>* identifiers = CreateOverflowTabs();
    TabStripItemIdentifier* grouped_tab_id =
        [TabStripItemIdentifier tabIdentifier:setup.grouped_tab];
    [identifiers
        addObject:[TabStripItemIdentifier groupIdentifier:setup.group_item]];
    [identifiers addObject:grouped_tab_id];

    [view_controller_ populateWithItems:identifiers
                           selectedItem:items_[0]
                               itemData:@{}
                            itemParents:@{grouped_tab_id : setup.group_item}];
    if (view_controller_.viewLoaded) {
      [CollectionView() layoutIfNeeded];
    }
    return setup;
  }

  // Expands the collapsed group returned by `PopulateTabsWithCollapsedGroup()`
  // and lays out the collection view.
  void ExpandCollapsedGroup(const TabGroupSetup& setup) {
    const tab_groups::TabGroupVisualData expanded_visual_data(
        u"Group", tab_groups::TabGroupColorId::kBlue, /*is_collapsed=*/false);
    web_state_list_.UpdateGroupVisualData(setup.tab_group,
                                          expanded_visual_data);
    [view_controller_ expandGroup:setup.group_item];
    [CollectionView() layoutIfNeeded];
  }

  // Records `-setContentOffset:animated:` calls intercepted on the collection
  // view while UIKit animations are temporarily enabled.
  struct InterceptedScrollCalls {
    int animated_count = 0;
    CGPoint last_animated_target = CGPointZero;
    int non_animated_count = 0;
    CGPoint last_non_animated_target = CGPointMake(-1.0, -1.0);
  };

  // Temporarily enables UIKit animations, stubs `-setContentOffset:animated:`
  // on the collection view to record calls into an `InterceptedScrollCalls`
  // struct passed to `action`, and restores animations to disabled on exit.
  void RunWithInterceptedAnimatedScrolls(
      void (^action)(const InterceptedScrollCalls& calls)) {
    InterceptedScrollCalls calls;
    InterceptedScrollCalls* calls_ptr = &calls;
    [UIView setAnimationsEnabled:YES];
    {
      id mock_collection_view = OCMPartialMock(CollectionView());
      ScopedStopMock stop_mock(mock_collection_view);
      OCMStub([mock_collection_view setContentOffset:CGPointZero animated:NO])
          .ignoringNonObjectArgs()
          .andDo(^(NSInvocation* invocation) {
            CGPoint offset = CGPointZero;
            BOOL animated = NO;
            [invocation getArgument:&offset atIndex:2];
            [invocation getArgument:&animated atIndex:3];
            if (animated) {
              ++calls_ptr->animated_count;
              calls_ptr->last_animated_target = offset;
            } else {
              ++calls_ptr->non_animated_count;
              calls_ptr->last_non_animated_target = offset;
            }
          });
      action(calls);
    }
    [UIView setAnimationsEnabled:NO];
  }

  // Calls `-viewWillAppear:` and returns how many times `-setNeedsLayout` was
  // invoked on the strip view during the call.
  int CountSetNeedsLayoutDuringViewWillAppear() {
    id mock_view = OCMPartialMock(view_controller_.view);
    ScopedStopMock stop_mock(mock_view);
    __block int set_needs_layout_calls = 0;
    OCMStub([mock_view setNeedsLayout])
        .andForwardToRealObject()
        .andDo(^(NSInvocation* invocation) {
          ++set_needs_layout_calls;
        });
    [view_controller_ viewWillAppear:NO];
    return set_needs_layout_calls;
  }

  // Returns whether the cell at `item_index` is realized with a non-empty frame
  // intersecting the visible bounds.
  bool IsItemVisible(NSInteger item_index) {
    UICollectionViewCell* cell = CellAtIndex(item_index);
    if (!cell) {
      return false;
    }
    const CGRect cell_frame = cell.frame;
    return !CGRectIsEmpty(cell_frame) && cell.alpha > 0.0 &&
           CGRectIntersectsRect(CollectionView().bounds, cell_frame);
  }

  // Simulates a manual user scroll to `offset_x` and flushes layout.
  void ManuallyScrollTo(CGFloat offset_x) {
    UICollectionView* collection_view = CollectionView();
    [collection_view.delegate scrollViewWillBeginDragging:collection_view];
    collection_view.contentOffset = CGPointMake(offset_x, 0.0);
    [collection_view layoutIfNeeded];
  }

  // Asserts that the strip is scrolled to the trailing end of the overflow
  // tabs (checking both the last tab and its neighbor ensures scrolling
  // happened rather than only pinning the selected cell).
  void ExpectTrailingEndVisible() {
    EXPECT_TRUE(IsItemVisible(kLastOverflowTabIndex));
    EXPECT_TRUE(IsItemVisible(kLastOverflowTabIndex - 1));
    EXPECT_FALSE(IsItemVisible(0));
  }

  // Required because `TabStripGroupCell` posts tasks via
  // `base::SequencedTaskRunner`.
  base::test::TaskEnvironment task_environment_;
  FakeWebStateListDelegate web_state_list_delegate_;
  // Must outlive `view_controller_` because `TabGroupItem` holds a
  // `raw_ptr<const TabGroup>` into `web_state_list_`.
  WebStateList web_state_list_{&web_state_list_delegate_};
  ScopedKeyWindow scoped_key_window_;
  TabStripViewController* view_controller_;
  NSArray<TabSwitcherItem*>* items_;
  bool animations_were_enabled_ = true;

 private:
  // Ensures the strip view is attached to the key window and flushes traits and
  // layout.
  void AttachAndLayoutStrip() {
    UIView* view = view_controller_.view;
    if (!view.superview) {
      [scoped_key_window_.Get() addSubview:view];
    }
    [view_controller_ updateTraitsIfNeeded];
    [view updateTraitsIfNeeded];
    [view setNeedsLayout];
    [view layoutIfNeeded];
    [CollectionView() layoutIfNeeded];
  }
};

// Verifies that populating before layout (cold start or initial unfold) scrolls
// to the selected tab at the trailing end once layout occurs.
TEST_F(TabStripViewControllerTest, PopulateBeforeLayoutScrollsToLastTab) {
  PopulateTabs(kLastOverflowTabIndex);
  LayoutStrip();

  const CGFloat max_offset_x = MaxScrollOffsetX();
  ASSERT_GT(max_offset_x, 0.0);
  EXPECT_NEAR(CollectionView().contentOffset.x, max_offset_x,
              kScrollOffsetTolerance);
  ExpectTrailingEndVisible();
}

// Verifies that populating before layout centers a selected tab in the middle
// of the strip once layout occurs.
TEST_F(TabStripViewControllerTest, PopulateBeforeLayoutCentersMiddleTab) {
  const NSUInteger middle_index = kOverflowTabCount / 2;
  PopulateTabs(middle_index);
  LayoutStrip();

  EXPECT_GT(CollectionView().contentOffset.x, 0.0);
  EXPECT_TRUE(IsItemVisible(middle_index - 1));
  EXPECT_TRUE(IsItemVisible(middle_index));
  EXPECT_TRUE(IsItemVisible(middle_index + 1));
  EXPECT_FALSE(IsItemVisible(0));
  EXPECT_FALSE(IsItemVisible(kLastOverflowTabIndex));
}

// Verifies that selecting an already-visible tab keeps scroll offset steady,
// selecting a partially clipped edge tab nudges it back into view, and
// selecting an offscreen tab scrolls it and its neighbors into view.
TEST_F(TabStripViewControllerTest, SelectItemScrollsOnlyWhenOffscreen) {
  LayoutStrip();
  PopulateTabs(0);
  UICollectionView* collection_view = CollectionView();
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);
  ASSERT_TRUE(IsItemVisible(1));

  [view_controller_ selectItem:items_[1]];
  [collection_view layoutIfNeeded];
  EXPECT_EQ(collection_view.contentOffset.x, 0.0);

  // Partially clip tab 0 at the leading edge; selecting it should minimally
  // scroll back to 0 rather than staying clipped.
  const CGRect first_frame = CellAtIndex(0).frame;
  ASSERT_GT(CGRectGetWidth(first_frame), 0.0);
  collection_view.contentOffset = CGPointMake(CGRectGetMidX(first_frame), 0.0);
  [collection_view layoutIfNeeded];
  [view_controller_ selectItem:items_[0]];
  [collection_view layoutIfNeeded];
  EXPECT_NEAR(collection_view.contentOffset.x, 0.0, kScrollOffsetTolerance);

  const NSUInteger target_index = kOverflowTabCount - 4;
  [view_controller_ selectItem:items_[target_index]];
  [collection_view layoutIfNeeded];
  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  EXPECT_TRUE(IsItemVisible(target_index - 1));
  EXPECT_TRUE(IsItemVisible(target_index));
  EXPECT_TRUE(IsItemVisible(target_index + 1));
  EXPECT_FALSE(IsItemVisible(0));
}

// Verifies Duo fold/unfold transitions: selecting a tab while folded reveals it
// on unfold, and folding/unfolding without a tab switch keeps it visible after
// `contentSize` grows back from compact to regular cell widths.
TEST_F(TabStripViewControllerTest, FoldAndUnfoldKeepsSelectedTabVisible) {
  LayoutStrip();
  PopulateTabs(0);
  UICollectionView* collection_view = CollectionView();
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);

  LayoutFoldedStrip();
  [view_controller_ selectItem:items_[kLastOverflowTabIndex]];
  LayoutStrip();
  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  ExpectTrailingEndVisible();

  LayoutFoldedStrip();
  const CGFloat compact_content_width = collection_view.contentSize.width;
  LayoutStrip();
  ASSERT_GT(collection_view.contentSize.width, compact_content_width);
  ExpectTrailingEndVisible();
}

// Verifies that `TabStripLayout` still returns clamped visible attributes for
// an offscreen selected tab whose cell has never been realized.
TEST_F(TabStripViewControllerTest,
       UnrealizedOffscreenSelectedTabIsPinnedInLayoutAttributes) {
  LayoutStrip();
  PopulateTabs(0);
  UICollectionView* collection_view = CollectionView();
  NSIndexPath* last_index_path =
      [NSIndexPath indexPathForItem:kLastOverflowTabIndex inSection:0];

  view_controller_.view.hidden = YES;
  [view_controller_ selectItem:items_[kLastOverflowTabIndex]];
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);
  ASSERT_FALSE([collection_view.indexPathsForVisibleItems
      containsObject:last_index_path]);

  UICollectionViewLayout* layout = collection_view.collectionViewLayout;
  [layout prepareLayout];
  const CGRect bounds = collection_view.bounds;
  bool is_pinned_in_viewport = false;
  for (UICollectionViewLayoutAttributes* attributes in
       [layout layoutAttributesForElementsInRect:bounds]) {
    if ([attributes.indexPath isEqual:last_index_path]) {
      is_pinned_in_viewport = CGRectIntersectsRect(bounds, attributes.frame);
      break;
    }
  }
  EXPECT_TRUE(is_pinned_in_viewport);
}

// Verifies that selecting a tab hidden inside a collapsed group defers the
// scroll until the group is expanded, then scrolls the revealed tab into view.
TEST_F(TabStripViewControllerTest,
       ExpandGroupScrollsPendingSelectedTabIntoView) {
  LayoutStrip();
  TabGroupSetup setup = PopulateTabsWithCollapsedGroup();
  UICollectionView* collection_view = CollectionView();
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);
  ASSERT_EQ([collection_view numberOfItemsInSection:0],
            static_cast<NSInteger>(kOverflowTabCount + 1));

  // Selecting the hidden grouped tab cannot scroll yet because the group is
  // collapsed; expanding the group should flush the pending scroll.
  [view_controller_ selectItem:setup.grouped_tab];
  [collection_view layoutIfNeeded];
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);

  ExpandCollapsedGroup(setup);
  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  EXPECT_TRUE(IsItemVisible(kOverflowTabCount));
  EXPECT_TRUE(IsItemVisible(kOverflowTabCount + 1));
  EXPECT_FALSE(IsItemVisible(0));
}

// Verifies that moving the active tab offscreen scrolls it into view, and
// calling `-selectItem:` with the same item after scrolling away also scrolls
// it back into view (as `TabStripMediator` does on
// `activeWebStateDidChangeStatus`).
TEST_F(TabStripViewControllerTest,
       SelectSameItemAfterMovingOffscreenScrollsIntoView) {
  LayoutStrip();
  PopulateTabs(0);
  UICollectionView* collection_view = CollectionView();
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);

  [view_controller_ moveItem:[TabStripItemIdentifier tabIdentifier:items_[0]]
                   afterItem:[TabStripItemIdentifier
                                 tabIdentifier:items_[kLastOverflowTabIndex]]];
  [collection_view layoutIfNeeded];
  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  ExpectTrailingEndVisible();

  // Scroll away and re-select the same already-selected item to confirm
  // `-selectItem:` still scrolls it back into view.
  ManuallyScrollTo(0.0);
  ASSERT_FALSE(IsItemVisible(kLastOverflowTabIndex - 1));
  ASSERT_TRUE(IsItemVisible(0));

  [view_controller_ selectItem:items_[0]];
  [collection_view layoutIfNeeded];
  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  ExpectTrailingEndVisible();
}

// Verifies that narrowing the strip within Regular x Regular (for example,
// iPad Landscape -> Portrait or Split View resizing) scrolls the active tab
// back into view once the transition completes, while a height-only transition
// at the same width preserves the user's manual scroll offset.
TEST_F(TabStripViewControllerTest,
       ViewWillTransitionNarrowingWidthKeepsSelectedTabVisible) {
  LayoutStrip(kWideRegularWidth);
  PopulateTabs(0);
  UIView* view = view_controller_.view;
  UICollectionView* collection_view = CollectionView();
  [view_controller_ selectItem:items_[kNarrowViewportTargetTabIndex]];
  [collection_view layoutIfNeeded];
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);
  ASSERT_TRUE(IsItemVisible(kNarrowViewportTargetTabIndex));

  TransitionCompletion transition_completion = nil;
  id<UIViewControllerTransitionCoordinator> mock_coordinator =
      CreateMockTransitionCoordinator(&transition_completion);

  const CGFloat strip_height = TabStripCollectionViewConstants.height;
  const CGSize narrow_size = CGSizeMake(kNarrowRegularWidth, strip_height);
  [view_controller_ viewWillTransitionToSize:narrow_size
                   withTransitionCoordinator:mock_coordinator];
  view.frame = CGRectMake(0, 0, narrow_size.width, narrow_size.height);
  [view layoutIfNeeded];
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);
  ASSERT_TRUE(transition_completion);
  transition_completion(nil);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];

  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  EXPECT_TRUE(IsItemVisible(kNarrowViewportTargetTabIndex));
  EXPECT_TRUE(IsItemVisible(kNarrowViewportTargetTabIndex - 1));
  EXPECT_FALSE(IsItemVisible(0));

  // Manually scroll away from the active tab, then run a height-only
  // transition (e.g., Stage Manager vertical resize or 180-degree rotation)
  // where the strip keeps its pinned width and height; manual scroll offset
  // must be preserved.
  const CGFloat max_offset_x = MaxScrollOffsetX();
  ASSERT_GT(max_offset_x, 0.0);
  ManuallyScrollTo(max_offset_x);
  ASSERT_FALSE(IsItemVisible(kNarrowViewportTargetTabIndex - 1));
  ASSERT_TRUE(IsItemVisible(kLastOverflowTabIndex));

  const CGFloat collection_width_before =
      CGRectGetWidth(collection_view.bounds);
  TransitionCompletion height_completion = nil;
  id<UIViewControllerTransitionCoordinator> height_coordinator =
      CreateMockTransitionCoordinator(&height_completion);
  const CGSize taller_size =
      CGSizeMake(kNarrowRegularWidth, strip_height + kHeightTransitionDelta);
  [view_controller_ viewWillTransitionToSize:taller_size
                   withTransitionCoordinator:height_coordinator];
  [view setNeedsLayout];
  [view layoutIfNeeded];
  ASSERT_TRUE(height_completion);
  height_completion(nil);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];
  ASSERT_EQ(CGRectGetWidth(collection_view.bounds), collection_width_before);

  EXPECT_NEAR(collection_view.contentOffset.x, max_offset_x,
              kScrollOffsetTolerance);
  EXPECT_FALSE(IsItemVisible(kNarrowViewportTargetTabIndex - 1));
  EXPECT_TRUE(IsItemVisible(kLastOverflowTabIndex));
}

// Verifies that repopulating from a few wide tabs to an overflowing tab list
// recomputes cell widths and scrolls accurately to the selected tab.
TEST_F(TabStripViewControllerTest,
       RepopulateFromFewToOverflowTabsRecalculatesSizesAndScrolls) {
  LayoutStrip();
  TabSwitcherItem* initial_tab =
      [[TabSwitcherItem alloc] initWithIdentifier:web::WebStateID::NewUnique()];
  [view_controller_
      populateWithItems:@[ [TabStripItemIdentifier tabIdentifier:initial_tab] ]
           selectedItem:initial_tab
               itemData:@{}
            itemParents:@{}];
  UICollectionView* collection_view = CollectionView();
  [collection_view layoutIfNeeded];
  const CGFloat single_tab_width = CGRectGetWidth(CellAtIndex(0).frame);
  ASSERT_GT(single_tab_width, 0.0);

  PopulateTabs(kLastOverflowTabIndex);
  const CGFloat overflow_tab_width =
      CGRectGetWidth(CellAtIndex(kLastOverflowTabIndex).frame);
  ASSERT_GT(overflow_tab_width, 0.0);
  EXPECT_LT(overflow_tab_width, single_tab_width);
  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  ExpectTrailingEndVisible();
}

// Verifies that jumping directly to offscreen tabs collapses the edge cells and
// configures animated edge separators (both the clipped edge tab and the
// adjacent collapsed separator cell) on both leading and trailing edges, while
// keeping recycled non-selected cells free of edge gradients and selected
// border backgrounds.
TEST_F(TabStripViewControllerTest,
       SelectOffscreenTabsConfiguresAnimatedEdgeSeparators) {
  LayoutStrip();
  PopulateTabs(0);
  UICollectionView* collection_view = CollectionView();
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);

  // Jump to the trailing end and verify leading animated edge separators.
  [view_controller_ selectItem:items_[kLastOverflowTabIndex]];
  [collection_view layoutIfNeeded];

  UICollectionViewFlowLayout* flow_layout =
      base::apple::ObjCCastStrict<UICollectionViewFlowLayout>(
          collection_view.collectionViewLayout);
  const UIEdgeInsets section_inset = flow_layout.sectionInset;
  const CGFloat full_tab_width =
      CGRectGetWidth(CellAtIndex(kLastOverflowTabIndex).frame);
  ASSERT_GT(full_tab_width, 0.0);
  const CGFloat item_step =
      full_tab_width + TabStripTabItemConstants.horizontalSpacing;

  const CGFloat left_bounds =
      collection_view.contentOffset.x + section_inset.left;
  const NSInteger leading_edge_index =
      FindEdgeIndex(left_bounds, section_inset.left, full_tab_width, item_step);
  ASSERT_NE(leading_edge_index, NSNotFound);
  ASSERT_GE(leading_edge_index, 2);

  TabStripTabCell* leading_edge_cell = TabCellAtIndex(leading_edge_index);
  ASSERT_TRUE(leading_edge_cell);
  const CGRect leading_edge_frame = leading_edge_cell.frame;
  EXPECT_NEAR(CGRectGetMinX(leading_edge_frame), left_bounds,
              kScrollOffsetTolerance);
  EXPECT_LT(CGRectGetWidth(leading_edge_frame), full_tab_width);
  EXPECT_TRUE(leading_edge_cell.intersectsLeftEdge);
  EXPECT_FALSE(leading_edge_cell.leadingSeparatorHidden);
  EXPECT_FALSE(leading_edge_cell.leadingSeparatorGradientViewHidden);

  TabStripTabCell* leading_collapsed_cell =
      TabCellAtIndex(leading_edge_index - 1);
  ASSERT_TRUE(leading_collapsed_cell);
  EXPECT_GT(leading_collapsed_cell.alpha, 0.0);
  EXPECT_TRUE(leading_collapsed_cell.intersectsLeftEdge);
  EXPECT_FALSE(leading_collapsed_cell.leadingSeparatorHidden);
  EXPECT_TRUE(leading_collapsed_cell.trailingSeparatorHidden);
  EXPECT_TRUE(leading_collapsed_cell.leadingSeparatorGradientViewHidden);
  EXPECT_TRUE(leading_collapsed_cell.trailingSeparatorGradientViewHidden);

  // Non-edge cells must keep both edge separator gradients and selected border
  // backgrounds hidden even when recycled from the reuse pool after jumps.
  TabStripTabCell* non_edge_cell = TabCellAtIndex(leading_edge_index + 1);
  ASSERT_TRUE(non_edge_cell);
  EXPECT_TRUE(non_edge_cell.leadingSeparatorGradientViewHidden);
  EXPECT_TRUE(non_edge_cell.trailingSeparatorGradientViewHidden);
  EXPECT_TRUE(non_edge_cell.leadingSelectedBorderBackgroundViewHidden);
  EXPECT_TRUE(non_edge_cell.trailingSelectedBorderBackgroundViewHidden);

  // Far-offscreen tabs that have faded to `alpha` 0 should stay unrealized.
  EXPECT_EQ(CellAtIndex(leading_edge_index - 2), nil);

  // Jump to a middle tab and verify trailing animated edge separators as well.
  [view_controller_ selectItem:items_[kOverflowTabCount / 2]];
  [collection_view layoutIfNeeded];

  const CGFloat right_bounds = collection_view.contentOffset.x +
                               CGRectGetWidth(collection_view.bounds) -
                               section_inset.right;
  const NSInteger trailing_edge_index = FindEdgeIndex(
      right_bounds, section_inset.left, full_tab_width, item_step);
  ASSERT_NE(trailing_edge_index, NSNotFound);
  ASSERT_LT(trailing_edge_index + 2, static_cast<NSInteger>(kOverflowTabCount));

  TabStripTabCell* trailing_edge_cell = TabCellAtIndex(trailing_edge_index);
  ASSERT_TRUE(trailing_edge_cell);
  const CGRect trailing_edge_frame = trailing_edge_cell.frame;
  EXPECT_NEAR(CGRectGetMaxX(trailing_edge_frame), right_bounds,
              kScrollOffsetTolerance);
  EXPECT_LT(CGRectGetWidth(trailing_edge_frame), full_tab_width);
  EXPECT_TRUE(trailing_edge_cell.intersectsRightEdge);
  EXPECT_FALSE(trailing_edge_cell.trailingSeparatorHidden);
  EXPECT_FALSE(trailing_edge_cell.trailingSeparatorGradientViewHidden);

  TabStripTabCell* trailing_collapsed_cell =
      TabCellAtIndex(trailing_edge_index + 1);
  ASSERT_TRUE(trailing_collapsed_cell);
  EXPECT_GT(trailing_collapsed_cell.alpha, 0.0);
  EXPECT_TRUE(trailing_collapsed_cell.intersectsRightEdge);
  EXPECT_FALSE(trailing_collapsed_cell.trailingSeparatorHidden);
  EXPECT_TRUE(trailing_collapsed_cell.leadingSeparatorHidden);
  EXPECT_TRUE(trailing_collapsed_cell.leadingSeparatorGradientViewHidden);
  EXPECT_TRUE(trailing_collapsed_cell.trailingSeparatorGradientViewHidden);

  TabStripTabCell* recycled_middle_cell =
      TabCellAtIndex(trailing_edge_index - 1);
  ASSERT_TRUE(recycled_middle_cell);
  EXPECT_TRUE(recycled_middle_cell.leadingSeparatorGradientViewHidden);
  EXPECT_TRUE(recycled_middle_cell.trailingSeparatorGradientViewHidden);
  EXPECT_TRUE(recycled_middle_cell.leadingSelectedBorderBackgroundViewHidden);
  EXPECT_TRUE(recycled_middle_cell.trailingSelectedBorderBackgroundViewHidden);

  EXPECT_EQ(CellAtIndex(trailing_edge_index + 2), nil);
}

// Verifies that selecting tabs while the strip is decelerating cleanly
// overrides deceleration instead of dropping the scroll, and stops deceleration
// even when the active tab is already within the visible bounds.
TEST_F(TabStripViewControllerTest,
       DeceleratingStripScrollsToActiveTabInsteadOfDropping) {
  LayoutStrip();
  PopulateTabs(0);
  UICollectionView* collection_view = CollectionView();
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);

  id mock_collection_view = OCMPartialMock(collection_view);
  ScopedStopMock stop_mock(mock_collection_view);
  // On iOS 26+, UIKit can keep `isDragging` true alongside `isDecelerating`
  // after the finger lifts (`isTracking == NO`).
  OCMStub([mock_collection_view isTracking]).andReturn(NO);
  OCMStub([mock_collection_view isDragging]).andReturn(YES);
  OCMStub([mock_collection_view isDecelerating]).andReturn(YES);

  // Selecting an offscreen tab while decelerating must still scroll to it.
  [view_controller_ selectItem:items_[kLastOverflowTabIndex]];
  [collection_view layoutIfNeeded];
  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  ExpectTrailingEndVisible();

  // Selecting an already-visible tab while decelerating must stop deceleration
  // cleanly so inertia does not carry the active tab back offscreen.
  const CGPoint settled_offset = collection_view.contentOffset;
  __block int stop_deceleration_calls = 0;
  OCMStub([mock_collection_view setContentOffset:settled_offset animated:NO])
      .andForwardToRealObject()
      .andDo(^(NSInvocation* invocation) {
        ++stop_deceleration_calls;
      });
  [view_controller_ selectItem:items_[kLastOverflowTabIndex - 1]];
  [collection_view layoutIfNeeded];
  EXPECT_EQ(stop_deceleration_calls, 1);
  EXPECT_NEAR(collection_view.contentOffset.x, settled_offset.x,
              kScrollOffsetTolerance);

  // Selecting an already-visible non-trailing tab while rubber-banding past
  // `maxOffsetX` must settle cleanly back to `maxOffsetX` rather than jumping
  // backward.
  const CGFloat max_offset_x = MaxScrollOffsetX();
  ASSERT_GT(max_offset_x, 0.0);
  collection_view.contentOffset =
      CGPointMake(max_offset_x + kRubberBandOverscroll, 0.0);
  [view_controller_ selectItem:items_[kLastOverflowTabIndex - 2]];
  [collection_view layoutIfNeeded];
  EXPECT_NEAR(collection_view.contentOffset.x, max_offset_x,
              kScrollOffsetTolerance);
}

// Verifies that an active finger drag drops any programmatic scroll, and that
// starting a manual drag clears a previously deferred scroll.
TEST_F(TabStripViewControllerTest, DraggingStripDropsPendingScroll) {
  LayoutStrip();
  PopulateTabs(0);
  UIView* view = view_controller_.view;
  UICollectionView* collection_view = CollectionView();
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);

  {
    id mock_collection_view = OCMPartialMock(collection_view);
    ScopedStopMock stop_mock(mock_collection_view);
    OCMStub([mock_collection_view isDragging]).andReturn(YES);
    OCMStub([mock_collection_view isDecelerating]).andReturn(NO);

    [view_controller_ selectItem:items_[kLastOverflowTabIndex]];
    [collection_view layoutIfNeeded];
    EXPECT_EQ(collection_view.contentOffset.x, 0.0);
  }

  // Touching/holding the strip (`isTracking == YES`) also drops the scroll even
  // if `isDecelerating` is still true (e.g., catching a coasting strip).
  {
    id mock_collection_view = OCMPartialMock(collection_view);
    ScopedStopMock stop_mock(mock_collection_view);
    OCMStub([mock_collection_view isTracking]).andReturn(YES);
    OCMStub([mock_collection_view isDecelerating]).andReturn(YES);

    [view_controller_ selectItem:items_[kLastOverflowTabIndex]];
    [collection_view layoutIfNeeded];
    EXPECT_EQ(collection_view.contentOffset.x, 0.0);
  }

  // After the drag ends, the dropped scroll must not fire retroactively.
  [view setNeedsLayout];
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];
  EXPECT_EQ(collection_view.contentOffset.x, 0.0);

  // Starting a manual drag while a scroll is deferred behind a collapsed group
  // cancels the deferred scroll so expanding the group later stays put.
  TabGroupSetup setup = PopulateTabsWithCollapsedGroup();
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);

  [view_controller_ selectItem:setup.grouped_tab];
  [collection_view.delegate scrollViewWillBeginDragging:collection_view];

  ExpandCollapsedGroup(setup);
  EXPECT_EQ(collection_view.contentOffset.x, 0.0);
}

// Verifies that repeated layout passes while `transitionCoordinator` is active
// register only a single completion callback per coordinator, and that a
// superseding coordinator registers its own completion cleanly.
TEST_F(TabStripViewControllerTest,
       ActiveTransitionCoordinatorRegistersSingleCompletion) {
  LayoutStrip();
  PopulateTabs(0);
  UIView* view = view_controller_.view;
  UICollectionView* collection_view = CollectionView();
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);

  TransitionCompletion first_completion = nil;
  int first_register_count = 0;
  id<UIViewControllerTransitionCoordinator> first_coordinator =
      CreateMockTransitionCoordinator(&first_completion, &first_register_count);

  TransitionCompletion second_completion = nil;
  int second_register_count = 0;
  id<UIViewControllerTransitionCoordinator> second_coordinator =
      CreateMockTransitionCoordinator(&second_completion,
                                      &second_register_count);

  {
    id mock_view_controller = OCMPartialMock(view_controller_);
    ScopedStopMock stop_mock(mock_view_controller);
    OCMStub([mock_view_controller transitionCoordinator])
        .andReturn(first_coordinator);

    [view_controller_ selectItem:items_[kLastOverflowTabIndex]];
    [view_controller_ viewDidLayoutSubviews];
    [view_controller_ viewDidLayoutSubviews];
    EXPECT_EQ(first_register_count, 1);
    EXPECT_EQ(collection_view.contentOffset.x, 0.0);
  }

  // A superseding coordinator before the first completes must still register,
  // and a late callback from the superseded coordinator must not re-register or
  // flush early.
  {
    id mock_view_controller = OCMPartialMock(view_controller_);
    ScopedStopMock stop_mock(mock_view_controller);
    OCMStub([mock_view_controller transitionCoordinator])
        .andReturn(second_coordinator);

    [view_controller_ viewDidLayoutSubviews];
    [view_controller_ viewDidLayoutSubviews];
    EXPECT_EQ(second_register_count, 1);
    EXPECT_EQ(collection_view.contentOffset.x, 0.0);

    ASSERT_TRUE(first_completion);
    first_completion(nil);
    [view layoutIfNeeded];
    EXPECT_EQ(second_register_count, 1);
    EXPECT_EQ(collection_view.contentOffset.x, 0.0);
  }

  ASSERT_TRUE(second_completion);
  second_completion(nil);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];

  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  ExpectTrailingEndVisible();
}

// Verifies that selecting a tab while the strip view is detached from the
// window (for example, while the Tab Grid is presented or across Regular /
// Incognito switches) defers scrolling until reattached and laid out, both
// when the frame narrowed while detached and when reattached at the same frame.
TEST_F(TabStripViewControllerTest,
       SelectItemWhileDetachedDefersUntilReattachedAndLaidOut) {
  LayoutStrip(kWideRegularWidth);
  PopulateTabs(0);
  UIView* view = view_controller_.view;
  UIWindow* key_window = scoped_key_window_.Get();
  UICollectionView* collection_view = CollectionView();
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);
  ASSERT_TRUE(IsItemVisible(kNarrowViewportTargetTabIndex));

  // Detach before selecting a tab that only fits at the stale wide width, then
  // narrow and reattach as when returning from the Tab Grid after rotation.
  [view removeFromSuperview];
  ASSERT_EQ(view.window, nil);

  [view_controller_ selectItem:items_[kNarrowViewportTargetTabIndex]];
  view.frame = CGRectMake(0, 0, kNarrowRegularWidth,
                          TabStripCollectionViewConstants.height);
  [key_window addSubview:view];
  [view_controller_ viewWillAppear:NO];
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];

  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  EXPECT_TRUE(IsItemVisible(kNarrowViewportTargetTabIndex));
  EXPECT_TRUE(IsItemVisible(kNarrowViewportTargetTabIndex - 1));
  EXPECT_FALSE(IsItemVisible(0));

  // Return to tab 0, detach, select an offscreen tab, and reattach at the exact
  // same frame so `-viewWillAppear:` must schedule layout to flush the scroll.
  [view_controller_ selectItem:items_[0]];
  [collection_view layoutIfNeeded];
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);

  [view removeFromSuperview];
  ASSERT_EQ(view.window, nil);

  [view_controller_ selectItem:items_[kLastOverflowTabIndex]];
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);

  [key_window addSubview:view];
  EXPECT_EQ(CountSetNeedsLayoutDuringViewWillAppear(), 1);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];

  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  ExpectTrailingEndVisible();

  // Once no scroll is pending, `-viewWillAppear:` should not schedule layout.
  EXPECT_EQ(CountSetNeedsLayoutDuringViewWillAppear(), 0);
}

// Verifies that narrowing the strip while detached without selecting a new tab
// scrolls the active tab back into view on reattach (both when layout runs
// after reattach and when layout already ran while detached), whereas
// detaching and reattaching at the same width preserves manual scroll offset.
TEST_F(TabStripViewControllerTest,
       DetachAndNarrowWidthWithoutSelectingNewTabScrollsOnReattach) {
  LayoutStrip(kWideRegularWidth);
  PopulateTabs(0);
  UIView* view = view_controller_.view;
  UIWindow* key_window = scoped_key_window_.Get();
  UICollectionView* collection_view = CollectionView();
  [view_controller_ selectItem:items_[kNarrowViewportTargetTabIndex]];
  [collection_view layoutIfNeeded];
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);
  ASSERT_TRUE(IsItemVisible(kNarrowViewportTargetTabIndex));

  const CGFloat strip_height = TabStripCollectionViewConstants.height;

  // (a) Detach, narrow without calling `-selectItem:`, then reattach and lay
  // out.
  [view removeFromSuperview];
  ASSERT_EQ(view.window, nil);

  view.frame = CGRectMake(0, 0, kNarrowRegularWidth, strip_height);
  [key_window addSubview:view];
  [view_controller_ viewWillAppear:NO];
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];

  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  EXPECT_TRUE(IsItemVisible(kNarrowViewportTargetTabIndex));
  EXPECT_TRUE(IsItemVisible(kNarrowViewportTargetTabIndex - 1));
  EXPECT_FALSE(IsItemVisible(0));

  // (b) Reset to wide at offset 0, detach, narrow AND lay out while detached,
  // then reattach at the already-narrowed frame; `-viewWillAppear:` must
  // schedule a layout pass so the strip scrolls on reattach.
  view.frame = CGRectMake(0, 0, kWideRegularWidth, strip_height);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];
  collection_view.contentOffset = CGPointZero;
  [collection_view layoutIfNeeded];
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);
  ASSERT_TRUE(IsItemVisible(kNarrowViewportTargetTabIndex));

  [view removeFromSuperview];
  ASSERT_EQ(view.window, nil);

  view.frame = CGRectMake(0, 0, kNarrowRegularWidth, strip_height);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);

  [key_window addSubview:view];
  EXPECT_EQ(CountSetNeedsLayoutDuringViewWillAppear(), 1);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];

  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  EXPECT_TRUE(IsItemVisible(kNarrowViewportTargetTabIndex));
  EXPECT_TRUE(IsItemVisible(kNarrowViewportTargetTabIndex - 1));
  EXPECT_FALSE(IsItemVisible(0));

  // (c) Manually scroll away, then detach and reattach at the same width;
  // `-viewWillAppear:` must not schedule layout and manual offset must persist.
  const CGFloat max_offset_x = MaxScrollOffsetX();
  ASSERT_GT(max_offset_x, 0.0);
  ManuallyScrollTo(max_offset_x);
  ASSERT_FALSE(IsItemVisible(kNarrowViewportTargetTabIndex - 1));
  ASSERT_TRUE(IsItemVisible(kLastOverflowTabIndex));

  [view removeFromSuperview];
  ASSERT_EQ(view.window, nil);

  [key_window addSubview:view];
  EXPECT_EQ(CountSetNeedsLayoutDuringViewWillAppear(), 0);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];

  EXPECT_NEAR(collection_view.contentOffset.x, max_offset_x,
              kScrollOffsetTolerance);
  EXPECT_FALSE(IsItemVisible(kNarrowViewportTargetTabIndex - 1));
  EXPECT_TRUE(IsItemVisible(kLastOverflowTabIndex));
}

// Verifies that narrowing the strip directly via frame/bounds changes without
// `-viewWillTransitionToSize:withTransitionCoordinator:` or `-viewWillAppear:`
// invalidates `UICollectionViewFlowLayout` delegate metrics, recalculates
// dynamic tab widths, and scrolls the active tab into view.
TEST_F(TabStripViewControllerTest,
       NonTransitionWidthChangeRecalculatesDynamicTabSizesAndScrolls) {
  LayoutStrip(kWideRegularWidth);
  const NSUInteger target_index = kDynamicTabCount - 1;
  PopulateTabsWithCount(kDynamicTabCount, target_index);
  UIView* view = view_controller_.view;
  UICollectionView* collection_view = CollectionView();
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);
  ASSERT_TRUE(IsItemVisible(target_index));
  ASSERT_TRUE(IsItemVisible(0));

  const CGFloat wide_tab_width =
      CGRectGetWidth(CellAtIndex(target_index).frame);
  const CGFloat wide_content_width = collection_view.contentSize.width;
  ASSERT_GT(wide_tab_width, 0.0);

  UICollectionViewLayout* layout = collection_view.collectionViewLayout;
  CGRect narrowed_bounds = collection_view.bounds;
  narrowed_bounds.size.width -= kBoundsChangeDelta;
  UICollectionViewFlowLayoutInvalidationContext* resize_context =
      base::apple::ObjCCastStrict<
          UICollectionViewFlowLayoutInvalidationContext>(
          [layout invalidationContextForBoundsChange:narrowed_bounds]);
  EXPECT_TRUE(resize_context.invalidateFlowLayoutDelegateMetrics);
  EXPECT_TRUE(resize_context.invalidateFlowLayoutAttributes);

  // Narrow directly without a transition coordinator or manual layout
  // invalidation (as with live Split View drags, Side Panel, or safe-area
  // inset changes).
  view.frame = CGRectMake(0, 0, kNarrowRegularWidth,
                          TabStripCollectionViewConstants.height);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];

  const CGFloat narrow_tab_width =
      CGRectGetWidth(CellAtIndex(target_index).frame);
  ASSERT_GT(narrow_tab_width, 0.0);
  EXPECT_LT(narrow_tab_width, wide_tab_width);
  EXPECT_LT(collection_view.contentSize.width, wide_content_width);
  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  EXPECT_TRUE(IsItemVisible(target_index));
  EXPECT_TRUE(IsItemVisible(target_index - 1));
  EXPECT_FALSE(IsItemVisible(0));

  // Pure horizontal scrolling (shifted `origin.x`, unchanged width) must keep
  // `invalidateFlowLayoutDelegateMetrics` disabled to avoid re-querying item
  // sizes on every scroll frame.
  CGRect scrolled_bounds = collection_view.bounds;
  scrolled_bounds.origin.x += kBoundsChangeDelta;
  UICollectionViewFlowLayoutInvalidationContext* scroll_context =
      base::apple::ObjCCastStrict<
          UICollectionViewFlowLayoutInvalidationContext>(
          [layout invalidationContextForBoundsChange:scrolled_bounds]);
  EXPECT_FALSE(scroll_context.invalidateFlowLayoutDelegateMetrics);
}

// Verifies that a cancelled transition that narrows the strip transiently and
// restores the original width before completion preserves the user's manual
// scroll offset.
TEST_F(TabStripViewControllerTest,
       CancelledTransitionRestoringOriginalWidthPreservesManualScroll) {
  LayoutStrip(kWideRegularWidth);
  PopulateTabs(0);
  UIView* view = view_controller_.view;
  UICollectionView* collection_view = CollectionView();

  const CGFloat max_offset_x = MaxScrollOffsetX();
  ASSERT_GT(max_offset_x, 0.0);
  ManuallyScrollTo(max_offset_x);
  ASSERT_FALSE(IsItemVisible(1));
  ASSERT_TRUE(IsItemVisible(kLastOverflowTabIndex));

  TransitionCompletion transition_completion = nil;
  id<UIViewControllerTransitionCoordinator> mock_coordinator =
      CreateMockTransitionCoordinator(&transition_completion);

  const CGFloat strip_height = TabStripCollectionViewConstants.height;
  {
    id mock_view_controller = OCMPartialMock(view_controller_);
    ScopedStopMock stop_mock(mock_view_controller);
    OCMStub([mock_view_controller transitionCoordinator])
        .andReturn(mock_coordinator);

    view.frame = CGRectMake(0, 0, kNarrowRegularWidth, strip_height);
    [view layoutIfNeeded];
    [collection_view layoutIfNeeded];
    EXPECT_NEAR(collection_view.contentOffset.x, max_offset_x,
                kScrollOffsetTolerance);
    EXPECT_FALSE(IsItemVisible(1));

    // Cancel back to the original width before the transition completes.
    view.frame = CGRectMake(0, 0, kWideRegularWidth, strip_height);
    [view layoutIfNeeded];
    [collection_view layoutIfNeeded];
  }

  ASSERT_TRUE(transition_completion);
  transition_completion(nil);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];

  EXPECT_NEAR(collection_view.contentOffset.x, max_offset_x,
              kScrollOffsetTolerance);
  EXPECT_FALSE(IsItemVisible(1));
  EXPECT_TRUE(IsItemVisible(kLastOverflowTabIndex));
}

// Verifies that interrupting an in-flight programmatic animated scroll with a
// selection near the current transient offset cancels the animation, and that
// disappearing mid-animation re-arms a snap on reappearance whereas a completed
// animation does not.
TEST_F(
    TabStripViewControllerTest,
    InterruptingProgrammaticAnimatedScrollCancelsAnimationAndDisappearResumes) {
  LayoutStrip();
  PopulateTabs(0);
  UIView* view = view_controller_.view;
  UICollectionView* collection_view = CollectionView();
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);
  const CGFloat max_offset_x = MaxScrollOffsetX();
  ASSERT_GT(max_offset_x, 0.0);

  ASSERT_NO_FATAL_FAILURE(
      RunWithInterceptedAnimatedScrolls(^(const InterceptedScrollCalls& calls) {
        // Start an animated programmatic scroll to the trailing end while
        // `contentOffset.x` remains at 0.
        [view_controller_ selectItem:items_[kLastOverflowTabIndex]];
        ASSERT_EQ(calls.animated_count, 1);
        ASSERT_NEAR(calls.last_animated_target.x, max_offset_x,
                    kScrollOffsetTolerance);
        ASSERT_EQ(calls.non_animated_count, 0);
        ASSERT_EQ(collection_view.contentOffset.x, 0.0);

        // Immediately selecting tab 0 (target within 0.5pt of current offset 0)
        // must explicitly cancel the in-flight programmatic animation.
        [view_controller_ selectItem:items_[0]];
        EXPECT_EQ(calls.non_animated_count, 1);
        EXPECT_EQ(calls.last_non_animated_target.x, 0.0);

        // Once cancelled, re-selecting tab 0 does not cancel again.
        [view_controller_ selectItem:items_[0]];
        EXPECT_EQ(calls.non_animated_count, 1);

        // Start another animated scroll that will be aborted by disappearing.
        [view_controller_ selectItem:items_[kLastOverflowTabIndex]];
        ASSERT_EQ(calls.animated_count, 2);
        ASSERT_EQ(collection_view.contentOffset.x, 0.0);
      }));

  // Disappearing before `-scrollViewDidEndScrollingAnimation:` must re-arm a
  // non-animated snap for the next appearance.
  [view_controller_ viewDidDisappear:NO];
  EXPECT_EQ(CountSetNeedsLayoutDuringViewWillAppear(), 1);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];
  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  ExpectTrailingEndVisible();

  // Reset to tab 0, start an animated scroll, let it complete via
  // `-scrollViewDidEndScrollingAnimation:`, and verify `-viewDidDisappear:`
  // does not spuriously re-arm a scroll.
  [view_controller_ selectItem:items_[0]];
  [collection_view layoutIfNeeded];
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);

  ASSERT_NO_FATAL_FAILURE(
      RunWithInterceptedAnimatedScrolls(^(const InterceptedScrollCalls& calls) {
        [view_controller_ selectItem:items_[kLastOverflowTabIndex]];
        ASSERT_EQ(calls.animated_count, 1);
        [collection_view.delegate
            scrollViewDidEndScrollingAnimation:collection_view];
      }));

  [view_controller_ viewDidDisappear:NO];
  EXPECT_EQ(CountSetNeedsLayoutDuringViewWillAppear(), 0);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];
  EXPECT_EQ(collection_view.contentOffset.x, 0.0);

  // Starting a drag session while a programmatic scroll is in flight clears
  // programmatic scroll tracking so `-viewDidDisappear:` does not re-arm.
  [view_controller_ selectItem:items_[0]];
  [collection_view layoutIfNeeded];
  ASSERT_NO_FATAL_FAILURE(
      RunWithInterceptedAnimatedScrolls(^(const InterceptedScrollCalls& calls) {
        [view_controller_ selectItem:items_[kLastOverflowTabIndex]];
        ASSERT_EQ(calls.animated_count, 1);
        id<UIDragSession> drag_session =
            OCMProtocolMock(@protocol(UIDragSession));
        [collection_view.dragDelegate collectionView:collection_view
                                dragSessionWillBegin:drag_session];
      }));

  [view_controller_ viewDidDisappear:NO];
  EXPECT_EQ(CountSetNeedsLayoutDuringViewWillAppear(), 0);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];
  EXPECT_EQ(collection_view.contentOffset.x, 0.0);
}

// Verifies that moving an expanded group containing `selectedItem` scrolls it
// into view both while attached and (deferred) while detached, without calling
// `-selectItem:`, while moving an unrelated group preserves manual scroll.
TEST_F(TabStripViewControllerTest,
       MoveGroupContainingSelectedTabScrollsIntoView) {
  LayoutStrip();
  UIView* view = view_controller_.view;
  UICollectionView* collection_view = CollectionView();

  TabGroupSetup other_group = CreateTabGroup(u"Other", /*is_collapsed=*/false);
  TabGroupSetup active_group =
      CreateTabGroup(u"Active", /*is_collapsed=*/false);
  TabStripItemIdentifier* other_group_id =
      [TabStripItemIdentifier groupIdentifier:other_group.group_item];
  TabStripItemIdentifier* other_tab_id =
      [TabStripItemIdentifier tabIdentifier:other_group.grouped_tab];
  TabStripItemIdentifier* active_group_id =
      [TabStripItemIdentifier groupIdentifier:active_group.group_item];
  TabStripItemIdentifier* active_tab_id =
      [TabStripItemIdentifier tabIdentifier:active_group.grouped_tab];

  NSMutableArray<TabStripItemIdentifier*>* identifiers = [NSMutableArray array];
  [identifiers addObject:other_group_id];
  [identifiers addObject:other_tab_id];
  [identifiers addObject:active_group_id];
  [identifiers addObject:active_tab_id];
  [identifiers addObjectsFromArray:CreateOverflowTabs()];

  [view_controller_ populateWithItems:identifiers
                         selectedItem:active_group.grouped_tab
                             itemData:@{}
                          itemParents:@{
                            other_tab_id : other_group.group_item,
                            active_tab_id : active_group.group_item,
                          }];
  [collection_view layoutIfNeeded];
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);
  ASSERT_TRUE(IsItemVisible(3));

  const NSInteger last_item_index =
      static_cast<NSInteger>(kOverflowTabCount) + 3;
  TabStripItemIdentifier* last_overflow_tab_id =
      [TabStripItemIdentifier tabIdentifier:items_[kLastOverflowTabIndex]];

  // Move the active group to the trailing end while attached (no
  // `-selectItem:`).
  [view_controller_ moveItem:active_group_id afterItem:last_overflow_tab_id];
  [collection_view layoutIfNeeded];
  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  EXPECT_TRUE(IsItemVisible(last_item_index - 1));
  EXPECT_TRUE(IsItemVisible(last_item_index));
  EXPECT_FALSE(IsItemVisible(0));

  // Detach, move the active group back to the leading end (no `-selectItem:`),
  // and verify scrolling defers until reattach and layout.
  const CGFloat trailing_offset_x = collection_view.contentOffset.x;
  [view removeFromSuperview];
  ASSERT_EQ(view.window, nil);

  [view_controller_ moveItem:active_group_id beforeItem:other_group_id];
  ASSERT_EQ(collection_view.contentOffset.x, trailing_offset_x);

  [scoped_key_window_.Get() addSubview:view];
  EXPECT_EQ(CountSetNeedsLayoutDuringViewWillAppear(), 1);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];
  EXPECT_NEAR(collection_view.contentOffset.x, 0.0, kScrollOffsetTolerance);
  EXPECT_TRUE(IsItemVisible(0));
  EXPECT_TRUE(IsItemVisible(1));
  EXPECT_FALSE(IsItemVisible(last_item_index));

  // Manually scroll away from the active group, then move the unrelated group;
  // manual scroll offset must be preserved.
  const CGFloat max_offset_x = MaxScrollOffsetX();
  ASSERT_GT(max_offset_x, 0.0);
  ManuallyScrollTo(max_offset_x);
  ASSERT_FALSE(IsItemVisible(0));
  ASSERT_TRUE(IsItemVisible(last_item_index));

  [view_controller_ moveItem:other_group_id afterItem:last_overflow_tab_id];
  [collection_view layoutIfNeeded];
  EXPECT_NEAR(collection_view.contentOffset.x, max_offset_x,
              kScrollOffsetTolerance);
  EXPECT_FALSE(IsItemVisible(0));
  EXPECT_TRUE(IsItemVisible(last_item_index));
}

// Verifies that repopulating with the same `selectedItem` at a different index
// path scrolls it into view, while repopulating trailing edits that leave
// `selectedItem`'s index path unchanged preserves manual scroll offset.
TEST_F(TabStripViewControllerTest,
       RepopulateMovingSelectedTabScrollsWithoutHijackingTrailingEdits) {
  LayoutStrip();
  const NSUInteger initial_active_index = 25;
  PopulateTabs(initial_active_index);
  UICollectionView* collection_view = CollectionView();
  ASSERT_GT(collection_view.contentOffset.x, 0.0);
  ASSERT_TRUE(IsItemVisible(initial_active_index));
  ASSERT_FALSE(IsItemVisible(0));

  // Repopulate moving the same active item to index 0.
  TabSwitcherItem* active_item = items_[initial_active_index];
  NSMutableArray<TabStripItemIdentifier*>* reordered_identifiers =
      [NSMutableArray array];
  [reordered_identifiers
      addObject:[TabStripItemIdentifier tabIdentifier:active_item]];
  for (NSUInteger i = 0; i < kOverflowTabCount; ++i) {
    if (i == initial_active_index) {
      continue;
    }
    [reordered_identifiers
        addObject:[TabStripItemIdentifier tabIdentifier:items_[i]]];
  }

  [view_controller_ populateWithItems:reordered_identifiers
                         selectedItem:active_item
                             itemData:@{}
                          itemParents:@{}];
  [collection_view layoutIfNeeded];
  EXPECT_NEAR(collection_view.contentOffset.x, 0.0, kScrollOffsetTolerance);
  EXPECT_TRUE(IsItemVisible(0));
  EXPECT_TRUE(IsItemVisible(1));
  EXPECT_FALSE(IsItemVisible(kLastOverflowTabIndex));

  // Manually scroll active tab 0 offscreen, then append a tab at the trailing
  // end so active tab 0's index path stays unchanged; offset must persist.
  const CGFloat max_offset_x = MaxScrollOffsetX();
  ASSERT_GT(max_offset_x, 0.0);
  ManuallyScrollTo(max_offset_x);
  ASSERT_FALSE(IsItemVisible(1));
  ASSERT_TRUE(IsItemVisible(kLastOverflowTabIndex));

  TabSwitcherItem* appended_tab =
      [[TabSwitcherItem alloc] initWithIdentifier:web::WebStateID::NewUnique()];
  [reordered_identifiers
      addObject:[TabStripItemIdentifier tabIdentifier:appended_tab]];
  [view_controller_ populateWithItems:reordered_identifiers
                         selectedItem:active_item
                             itemData:@{}
                          itemParents:@{}];
  [collection_view layoutIfNeeded];
  EXPECT_NEAR(collection_view.contentOffset.x, max_offset_x,
              kScrollOffsetTolerance);
  EXPECT_FALSE(IsItemVisible(1));
  EXPECT_TRUE(IsItemVisible(kLastOverflowTabIndex));
}

// Verifies that an active drag or drop session defers pending scrolls until
// the session ends rather than dropping them, and starting a drag session
// clears any stale pre-drag pending scroll.
TEST_F(TabStripViewControllerTest,
       ActiveDragOrDropDefersScrollUntilSessionEnds) {
  LayoutStrip();
  PopulateTabs(0);
  UIView* view = view_controller_.view;
  UICollectionView* collection_view = CollectionView();
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);

  id<UICollectionViewDragDelegate> drag_delegate = collection_view.dragDelegate;
  id<UIDragSession> drag_session = OCMProtocolMock(@protocol(UIDragSession));
  id<UIDropSession> drop_session = OCMProtocolMock(@protocol(UIDropSession));

  // Defer during an active drag session, then flush on
  // `-collectionView:dragSessionDidEnd:`.
  {
    id mock_collection_view = OCMPartialMock(collection_view);
    ScopedStopMock stop_mock(mock_collection_view);
    OCMStub([mock_collection_view hasActiveDrag]).andReturn(YES);

    [view_controller_ selectItem:items_[kLastOverflowTabIndex]];
    [collection_view layoutIfNeeded];
    EXPECT_EQ(collection_view.contentOffset.x, 0.0);
  }
  [drag_delegate collectionView:collection_view dragSessionDidEnd:drag_session];
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];
  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  ExpectTrailingEndVisible();

  // Defer during an active drop session, then flush on
  // `-collectionView:dropSessionDidEnd:`.
  const CGFloat trailing_offset_x = collection_view.contentOffset.x;
  {
    id mock_collection_view = OCMPartialMock(collection_view);
    ScopedStopMock stop_mock(mock_collection_view);
    OCMStub([mock_collection_view hasActiveDrop]).andReturn(YES);

    [view_controller_ selectItem:items_[0]];
    [collection_view layoutIfNeeded];
    EXPECT_NEAR(collection_view.contentOffset.x, trailing_offset_x,
                kScrollOffsetTolerance);
    EXPECT_TRUE(IsItemVisible(kLastOverflowTabIndex));
    EXPECT_TRUE(IsItemVisible(kLastOverflowTabIndex - 1));
    EXPECT_FALSE(IsItemVisible(1));
  }
  [collection_view.dropDelegate collectionView:collection_view
                             dropSessionDidEnd:drop_session];
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];
  EXPECT_NEAR(collection_view.contentOffset.x, 0.0, kScrollOffsetTolerance);
  EXPECT_TRUE(IsItemVisible(0));
  EXPECT_TRUE(IsItemVisible(1));
  EXPECT_FALSE(IsItemVisible(kLastOverflowTabIndex));

  // Starting a drag session clears any previously pending scroll so it does
  // not fire when the drag ends.
  {
    id mock_collection_view = OCMPartialMock(collection_view);
    ScopedStopMock stop_mock(mock_collection_view);
    OCMStub([mock_collection_view hasActiveDrag]).andReturn(YES);

    [view_controller_ selectItem:items_[kLastOverflowTabIndex]];
    [drag_delegate collectionView:collection_view
             dragSessionWillBegin:drag_session];
  }
  [drag_delegate collectionView:collection_view dragSessionDidEnd:drag_session];
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];
  EXPECT_EQ(collection_view.contentOffset.x, 0.0);
}

// Verifies that populating and selecting tabs scrolls accurately in RTL layout
// direction (`flipsHorizontallyInOppositeLayoutDirection`).
TEST_F(TabStripViewControllerTest, PopulateAndSelectScrollsCorrectlyInRTL) {
  UIView* view = view_controller_.view;
  UICollectionView* collection_view = CollectionView();
  view.semanticContentAttribute = UISemanticContentAttributeForceRightToLeft;
  collection_view.semanticContentAttribute =
      UISemanticContentAttributeForceRightToLeft;

  LayoutStrip();
  ASSERT_EQ(collection_view.effectiveUserInterfaceLayoutDirection,
            UIUserInterfaceLayoutDirectionRightToLeft);

  PopulateTabs(kLastOverflowTabIndex);
  const CGFloat max_offset_x = MaxScrollOffsetX();
  ASSERT_GT(max_offset_x, 0.0);
  EXPECT_NEAR(collection_view.contentOffset.x, max_offset_x,
              kScrollOffsetTolerance);
  ExpectTrailingEndVisible();

  [view_controller_ selectItem:items_[0]];
  [collection_view layoutIfNeeded];
  EXPECT_NEAR(collection_view.contentOffset.x, 0.0, kScrollOffsetTolerance);
  EXPECT_TRUE(IsItemVisible(0));
  EXPECT_TRUE(IsItemVisible(1));
  EXPECT_FALSE(IsItemVisible(kLastOverflowTabIndex));
}

// Verifies that when initial layout runs during an active transition with no
// selected item, narrowing the strip after tabs are populated still scrolls the
// active tab into view.
TEST_F(TabStripViewControllerTest,
       NarrowingScrollsActiveTabAfterInitialEmptyTransition) {
  UIView* view = view_controller_.view;
  UICollectionView* collection_view = CollectionView();
  const CGFloat strip_height = TabStripCollectionViewConstants.height;

  TransitionCompletion transition_completion = nil;
  id<UIViewControllerTransitionCoordinator> mock_coordinator =
      CreateMockTransitionCoordinator(&transition_completion);
  {
    id mock_view_controller = OCMPartialMock(view_controller_);
    ScopedStopMock stop_mock(mock_view_controller);
    OCMStub([mock_view_controller transitionCoordinator])
        .andReturn(mock_coordinator);

    LayoutStrip(kWideRegularWidth);
  }
  ASSERT_TRUE(transition_completion);
  transition_completion(nil);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];

  PopulateTabs(0);
  [view_controller_ selectItem:items_[kNarrowViewportTargetTabIndex]];
  [collection_view layoutIfNeeded];
  ASSERT_EQ(collection_view.contentOffset.x, 0.0);
  ASSERT_TRUE(IsItemVisible(kNarrowViewportTargetTabIndex));

  view.frame = CGRectMake(0, 0, kNarrowRegularWidth, strip_height);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];
  EXPECT_GT(collection_view.contentOffset.x, 0.0);
  EXPECT_TRUE(IsItemVisible(kNarrowViewportTargetTabIndex));
  EXPECT_TRUE(IsItemVisible(kNarrowViewportTargetTabIndex - 1));
  EXPECT_FALSE(IsItemVisible(0));
}

// Verifies that narrowing the strip while detached with no selected item
// settles cleanly on reattach so later unrelated layout passes preserve manual
// scroll offset.
TEST_F(TabStripViewControllerTest,
       DetachedResizeWithNoSelectionPreservesManualScrollAfterReattach) {
  LayoutStrip(kWideRegularWidth);
  PopulateTabs(0);
  UIView* view = view_controller_.view;
  UIWindow* key_window = scoped_key_window_.Get();
  UICollectionView* collection_view = CollectionView();
  const CGFloat strip_height = TabStripCollectionViewConstants.height;

  [view_controller_ selectItem:nil];
  [view removeFromSuperview];
  ASSERT_EQ(view.window, nil);

  view.frame = CGRectMake(0, 0, kNarrowRegularWidth, strip_height);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];

  // Reattaching after narrowing while detached must schedule a layout pass so
  // the strip settles at the new width.
  [key_window addSubview:view];
  EXPECT_EQ(CountSetNeedsLayoutDuringViewWillAppear(), 1);
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];

  [view_controller_ selectItem:items_[0]];
  [collection_view layoutIfNeeded];
  const CGFloat max_offset_x = MaxScrollOffsetX();
  ASSERT_GT(max_offset_x, 0.0);
  ManuallyScrollTo(max_offset_x);
  ASSERT_FALSE(IsItemVisible(1));
  ASSERT_TRUE(IsItemVisible(kLastOverflowTabIndex));

  // An unrelated layout pass at the unchanged narrow width must preserve
  // manual scroll.
  [view setNeedsLayout];
  [view layoutIfNeeded];
  [collection_view layoutIfNeeded];
  EXPECT_NEAR(collection_view.contentOffset.x, max_offset_x,
              kScrollOffsetTolerance);
  EXPECT_FALSE(IsItemVisible(1));
  EXPECT_TRUE(IsItemVisible(kLastOverflowTabIndex));
}

// Verifies that a horizontal safe area (e.g. the status bar on iPhone Duo
// unfolded) keeps the collection view and the new tab button clear of both
// edges, and that a placeholder covers the leading safe area up to the
// collection view, above the cells, so that they can't paint into it.
TEST_F(TabStripViewControllerTest, SafeAreaKeepsContentClearOfEdges) {
  constexpr CGFloat kLeadingSafeAreaInset = 30;
  constexpr CGFloat kTrailingSafeAreaInset = 144;
  LayoutStrip();
  PopulateTabsWithCount(kDynamicTabCount, 0);
  UIView* view = view_controller_.view;
  UICollectionView* collection_view = CollectionView();

  view_controller_.additionalSafeAreaInsets =
      UIEdgeInsetsMake(0, kLeadingSafeAreaInset, 0, kTrailingSafeAreaInset);
  [view layoutIfNeeded];
  // Also includes the safe area inherited from the window, e.g. where the strip
  // is wider than a simulator's window.
  const UIEdgeInsets safe_area = view.safeAreaInsets;
  ASSERT_GE(safe_area.left, kLeadingSafeAreaInset);
  ASSERT_GE(safe_area.right, kTrailingSafeAreaInset);

  EXPECT_EQ(CGRectGetMinX(collection_view.frame), safe_area.left);
  UIView* new_tab_button = NewTabButton();
  ASSERT_TRUE(new_tab_button);
  // The new tab button's width stays clear at the trailing edge, for it to
  // move there when the tabs overflow.
  EXPECT_EQ(
      CGRectGetMaxX(collection_view.frame),
      kRegularWidth - safe_area.right - CGRectGetWidth(new_tab_button.frame));
  EXPECT_LE(CGRectGetMaxX(new_tab_button.frame),
            kRegularWidth - safe_area.right);
  UIView* leading_placeholder = LeadingPlaceholder();
  ASSERT_TRUE(leading_placeholder);
  EXPECT_NEAR(CGRectGetMaxX(leading_placeholder.frame),
              CGRectGetMinX(collection_view.frame), kLayoutTolerance);
  EXPECT_EQ(CGRectGetHeight(leading_placeholder.frame),
            TabStripCollectionViewConstants.height);
  EXPECT_GT([view.subviews indexOfObject:leading_placeholder],
            [view.subviews indexOfObject:collection_view]);
}

// Verifies that without additional safe area, the trailing edge only keeps
// clear of the inherited safe area (none when the window is wider than the
// strip): the collection view ends where the new tab button starts, and the
// leading placeholder ends where the collection view starts.
TEST_F(TabStripViewControllerTest, NoAdditionalSafeAreaKeepsTrailingLayout) {
  LayoutStrip();
  PopulateTabsWithCount(kDynamicTabCount, 0);
  const UIEdgeInsets safe_area = view_controller_.view.safeAreaInsets;
  UICollectionView* collection_view = CollectionView();

  UIView* new_tab_button = NewTabButton();
  ASSERT_TRUE(new_tab_button);
  EXPECT_EQ(
      CGRectGetMaxX(collection_view.frame),
      kRegularWidth - safe_area.right - CGRectGetWidth(new_tab_button.frame));
  EXPECT_LE(CGRectGetMaxX(new_tab_button.frame),
            kRegularWidth - safe_area.right);
  UIView* leading_placeholder = LeadingPlaceholder();
  ASSERT_TRUE(leading_placeholder);
  EXPECT_NEAR(CGRectGetMaxX(leading_placeholder.frame),
              CGRectGetMinX(collection_view.frame), kLayoutTolerance);
  EXPECT_EQ(CGRectGetHeight(leading_placeholder.frame),
            TabStripCollectionViewConstants.height);
}

// Verifies that the collection view opts out of UIKit's content inset
// adjustment, as the strip keeps clear of the horizontal safe area itself.
TEST_F(TabStripViewControllerTest,
       CollectionViewOptsOutOfAutomaticContentInsets) {
  EXPECT_EQ(CollectionView().contentInsetAdjustmentBehavior,
            UIScrollViewContentInsetAdjustmentNever);
}
