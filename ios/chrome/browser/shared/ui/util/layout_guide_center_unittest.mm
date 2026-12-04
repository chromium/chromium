// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "base/test/ios/wait_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

using base::test::ios::kWaitForUIElementTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

namespace {

// Returns all internal `NotifyingView` mirror subviews inside `window`.
NSArray<UIView*>* FindNotifyingViews(UIWindow* window) {
  return chrome_test_util::FindViewsWithPredicate(window, ^BOOL(UIView* view) {
    return [NSStringFromClass([view class]) containsString:@"NotifyingView"];
  });
}

// Runs the main queue until previously enqueued blocks have executed.
void DrainMainQueue() {
  __block BOOL drained = NO;
  dispatch_async(dispatch_get_main_queue(), ^{
    drained = YES;
  });
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^{
    return drained;
  }));
}

}  // namespace

// Sets up layout guide center.
class LayoutGuideCenterTest : public PlatformTest {
 protected:
  LayoutGuideCenterTest() : center_([[LayoutGuideCenter alloc] init]) {}

  LayoutGuideCenter* center_;
};

// Checks that the correct view is referenced.
TEST_F(LayoutGuideCenterTest, TestReferenced) {
  UIView* reference_view = [[UIView alloc] init];

  [center_ referenceView:reference_view underName:@"view"];

  EXPECT_EQ([center_ referencedViewUnderName:@"view"], reference_view);
}

// Checks that the view is no longer referenced.
TEST_F(LayoutGuideCenterTest, TestDereferenced) {
  UIView* reference_view = [[UIView alloc] init];
  [center_ referenceView:reference_view underName:@"view"];

  [center_ referenceView:nil underName:@"view"];

  EXPECT_EQ([center_ referencedViewUnderName:@"view"], nil);
}

// Checks that a child center can retrieve a referenced view from its parent.
TEST_F(LayoutGuideCenterTest, TestFallback) {
  LayoutGuideCenter* parent_center = [[LayoutGuideCenter alloc] init];
  center_.parent = parent_center;

  UIView* reference_view = [[UIView alloc] init];
  [parent_center referenceView:reference_view underName:@"view"];

  EXPECT_EQ([center_ referencedViewUnderName:@"view"], reference_view);
}

// Checks that a tracking layout guide is correctly updated to match the
// reference view's frame.
TEST_F(LayoutGuideCenterTest, LayoutGuideMatchesReferenceView) {
  CGRect rect = CGRectMake(10, 20, 30, 40);
  UIView* reference_view = [[UIView alloc] initWithFrame:rect];
  [center_ referenceView:reference_view underName:@"view"];
  // Set up the tracking layout guide.
  UILayoutGuide* layout_guide = [center_ makeLayoutGuideNamed:@"view"];
  UIView* view = [[UIView alloc] init];
  [view addLayoutGuide:layout_guide];

  UIWindow* window = [[UIWindow alloc]
      initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
  [window addSubview:reference_view];
  [window addSubview:view];

  EXPECT_TRUE(CGRectEqualToRect(layout_guide.layoutFrame, rect));
  EXPECT_EQ([center_ referencedViewUnderName:@"view"], reference_view);
}

// Checks that a tracking layout guide is correctly updated to track the
// reference view's frame.
TEST_F(LayoutGuideCenterTest, LayoutGuideTracksReferenceView) {
  UIView* reference_view = [[UIView alloc] init];
  [center_ referenceView:reference_view underName:@"view"];
  // Set up the tracking layout guide.
  UILayoutGuide* layout_guide = [center_ makeLayoutGuideNamed:@"view"];
  UIView* view = [[UIView alloc] init];
  [view addLayoutGuide:layout_guide];
  UIWindow* window = [[UIWindow alloc]
      initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
  [window addSubview:reference_view];
  [window addSubview:view];
  EXPECT_TRUE(CGRectEqualToRect(layout_guide.layoutFrame, CGRectZero));

  for (NSValue* rectValue in @[
         @(CGRectMake(0, -10, 20, 30)), @(CGRectMake(3, 14, 15, 93)),
         @(CGRectZero)
       ]) {
    CGRect rect = rectValue.CGRectValue;
    reference_view.frame = rect;
    [window setNeedsLayout];
    [window layoutIfNeeded];

    // Wait until the frame is updated.
    EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^{
      return CGRectEqualToRect(layout_guide.layoutFrame, rect);
    }));
  }
}

// Checks that a tracking layout guide is correctly updated to match the
// reference view's frame in a different window.
TEST_F(LayoutGuideCenterTest,
       LayoutGuideMatchesReferenceViewInDifferentWindow) {
  CGRect rect = CGRectMake(10, 20, 30, 40);
  UIView* reference_view = [[UIView alloc] initWithFrame:rect];
  [center_ referenceView:reference_view underName:@"view"];
  // Set up the tracking layout guide.
  UILayoutGuide* layout_guide = [center_ makeLayoutGuideNamed:@"view"];
  UIView* view = [[UIView alloc] init];
  [view addLayoutGuide:layout_guide];
  // Set up windows in the same scene.
  UIWindowScene* scene = chrome_test_util::GetAnyWindowScene();
  UIWindow* reference_window = [[UIWindow alloc] initWithWindowScene:scene];
  UIWindow* window = [[UIWindow alloc] initWithWindowScene:scene];

  [reference_window addSubview:reference_view];
  [window addSubview:view];

  EXPECT_TRUE(CGRectEqualToRect(layout_guide.layoutFrame, rect));
}

// Checks that `frameOfReferencedViewUnderName:convertedToView:` returns the
// reference view's frame in the target view's coordinates, including across
// windows.
TEST_F(LayoutGuideCenterTest, FrameOfReferencedView) {
  UIWindowScene* scene = chrome_test_util::GetAnyWindowScene();
  UIWindow* reference_window = [[UIWindow alloc] initWithWindowScene:scene];
  reference_window.frame = CGRectMake(50, 60, 300, 300);
  UIWindow* window = [[UIWindow alloc] initWithWindowScene:scene];
  window.frame = CGRectMake(0, 0, 300, 300);
  UIView* reference_view =
      [[UIView alloc] initWithFrame:CGRectMake(10, 20, 30, 40)];
  [center_ referenceView:reference_view underName:@"view"];
  UIView* view = [[UIView alloc] initWithFrame:CGRectMake(5, 5, 100, 100)];
  [window addSubview:view];

  // Returns `CGRectZero` while the reference view has no window.
  EXPECT_TRUE(CGRectEqualToRect(CGRectZero,
                                [center_ frameOfReferencedViewUnderName:@"view"
                                                        convertedToView:view]));

  // Same window.
  [window addSubview:reference_view];
  EXPECT_TRUE(CGRectEqualToRect(CGRectMake(5, 15, 30, 40),
                                [center_ frameOfReferencedViewUnderName:@"view"
                                                        convertedToView:view]));

  // Different windows, offset from each other.
  [reference_window addSubview:reference_view];
  EXPECT_TRUE(CGRectEqualToRect(CGRectMake(55, 75, 30, 40),
                                [center_ frameOfReferencedViewUnderName:@"view"
                                                        convertedToView:view]));

  // Returns `CGRectZero` while the target view has no window.
  UIView* detached_view = [[UIView alloc] init];
  EXPECT_TRUE(CGRectEqualToRect(
      CGRectZero, [center_ frameOfReferencedViewUnderName:@"view"
                                          convertedToView:detached_view]));

  // Returns `CGRectZero` when nothing is referenced under the name.
  EXPECT_TRUE(CGRectEqualToRect(CGRectZero,
                                [center_ frameOfReferencedViewUnderName:@"other"
                                                        convertedToView:view]));
}

// Checks that LayoutGuideCenter only keeps weak references to referenced views.
TEST_F(LayoutGuideCenterTest, WeakReferenceView) {
  UIView* reference_view = [[UIView alloc] init];
  // Create a weak reference to the view, to check it gets nilled out.
  __weak UIView* weak_reference_view = reference_view;

  @autoreleasepool {
    [center_ referenceView:reference_view underName:@"view"];
    reference_view = nil;
  }

  // The center should not have kept the view around.
  EXPECT_EQ(weak_reference_view, nil);
}

// Checks that LayoutGuideCenter only keeps weak references to layout guides.
// Warning: this test may fail while debugging, because of intricacies of
// NSHashTable. See `HashTableWeakReference` below for more context.
TEST_F(LayoutGuideCenterTest, WeakLayoutGuide) {
  UILayoutGuide* layout_guide = [center_ makeLayoutGuideNamed:@"view"];
  EXPECT_NE(layout_guide, nil);
  // Create a weak reference to the layout guide, to check it gets nilled out.
  __weak UILayoutGuide* weak_layout_guide = layout_guide;

  @autoreleasepool {
    layout_guide = nil;
  }

  // This can fail if you are breaking in the debugger and inspecting the hash
  // table. This is due to NSHashTable not providing any guarantee as for when
  // the elements are released.
  EXPECT_EQ(weak_layout_guide, nil);
}

// Checks that NSHashTable references its content weakly.
// Warning: NSHashTable's behavior is not really deterministic (from a client
// perspective), in that it decides when it's removing the weak references. When
// breaking in the debugger in this test and poking around the hash table, the
// test fails, for example.
TEST_F(LayoutGuideCenterTest, HashTableWeakReference) {
  UILayoutGuide* layout_guide = [[UILayoutGuide alloc] init];
  __weak UILayoutGuide* weak_layout_guide = layout_guide;
  NSHashTable<UILayoutGuide*>* hash_table = [NSHashTable weakObjectsHashTable];
  [hash_table addObject:layout_guide];

  @autoreleasepool {
    layout_guide = nil;
  }

  // This can fail if you are breaking in the debugger and inspecting the hash
  // table. This is due to NSHashTable not providing any guarantee as for when
  // the elements are released.
  EXPECT_EQ(weak_layout_guide, nil);
}

// Checks that if `referenceView:underName:` is called twice with the same
// arguments, there are no changes
TEST_F(LayoutGuideCenterTest, TestReferenceViewNoChangesIfSameView) {
  CGRect rect = CGRectMake(10, 20, 30, 40);
  UIView* reference_view = [[UIView alloc] initWithFrame:rect];
  [center_ referenceView:reference_view underName:@"view"];

  // Override reference_view's cr_onWindowCoordinatesChanged to later verify
  // that it hasn't changed.
  __block BOOL windowCoordinatesChangedCalled = NO;
  reference_view.cr_onWindowCoordinatesChanged = ^(UIView* view) {
    windowCoordinatesChangedCalled = YES;
  };

  UIView* view = [[UIView alloc] init];
  reference_view.cr_onWindowCoordinatesChanged(view);
  EXPECT_TRUE(windowCoordinatesChangedCalled);
  windowCoordinatesChangedCalled = NO;

  // Re-reference reference_view. This should not change the view's
  // cr_onWindowCoordinatesChanged block.
  [center_ referenceView:reference_view underName:@"view"];
  reference_view.cr_onWindowCoordinatesChanged(view);
  EXPECT_TRUE(windowCoordinatesChangedCalled);
}

// Checks that alternately referencing two views under the same name with an
// active guide doesn't accumulate mirror views or constraints in their window.
TEST_F(LayoutGuideCenterTest, AlternatingReferencedViewsDoesNotLeak) {
  UIWindow* window = [[UIWindow alloc]
      initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
  UIView* first_view = [[UIView alloc] init];
  UIView* second_view = [[UIView alloc] init];
  UIView* owning_view = [[UIView alloc] init];
  [window addSubview:first_view];
  [window addSubview:second_view];
  [window addSubview:owning_view];
  UILayoutGuide* layout_guide = [center_ makeLayoutGuideNamed:@"view"];
  [owning_view addLayoutGuide:layout_guide];

  [center_ referenceView:first_view underName:@"view"];
  [center_ referenceView:second_view underName:@"view"];
  EXPECT_EQ(1u, FindNotifyingViews(window).count);
  const NSUInteger subviews_count = window.subviews.count;
  const NSUInteger constraints_count = window.constraints.count;

  for (int i = 0; i < 10; i++) {
    [center_ referenceView:first_view underName:@"view"];
    [center_ referenceView:second_view underName:@"view"];
  }

  EXPECT_EQ(1u, FindNotifyingViews(window).count);
  EXPECT_EQ(subviews_count, window.subviews.count);
  EXPECT_EQ(constraints_count, window.constraints.count);
  EXPECT_EQ([center_ referencedViewUnderName:@"view"], second_view);
}

// Checks that window mirror-view observation is attached lazily only while a
// layout guide for that name is in a window, and torn down when detached.
TEST_F(LayoutGuideCenterTest, LazyWindowObservationLifecycle) {
  UIWindow* window = [[UIWindow alloc]
      initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
  CGRect initial_rect = CGRectMake(10, 20, 30, 40);
  UIView* reference_view = [[UIView alloc] initWithFrame:initial_rect];
  [window addSubview:reference_view];

  // Referencing a view with no guides creates no mirror view.
  [center_ referenceView:reference_view underName:@"view"];
  EXPECT_EQ(nil, reference_view.cr_onWindowCoordinatesChanged);
  EXPECT_EQ(0u, FindNotifyingViews(window).count);

  // Creating a guide without adding it to a windowed view creates no mirror
  // view.
  UILayoutGuide* layout_guide = [center_ makeLayoutGuideNamed:@"view"];
  UIView* owning_view = [[UIView alloc] init];
  [owning_view addLayoutGuide:layout_guide];
  EXPECT_EQ(nil, reference_view.cr_onWindowCoordinatesChanged);
  EXPECT_EQ(0u, FindNotifyingViews(window).count);

  // Adding the owning view to a window attaches the mirror view and syncs.
  [window addSubview:owning_view];
  EXPECT_NE(nil, reference_view.cr_onWindowCoordinatesChanged);
  EXPECT_EQ(1u, FindNotifyingViews(window).count);
  EXPECT_TRUE(CGRectEqualToRect(layout_guide.layoutFrame, initial_rect));

  // Removing the guide from its owning view tears down the mirror view.
  [owning_view removeLayoutGuide:layout_guide];
  EXPECT_EQ(nil, reference_view.cr_onWindowCoordinatesChanged);
  EXPECT_EQ(0u, FindNotifyingViews(window).count);

  // Re-adding the retained guide re-attaches observation and tracks updates.
  CGRect updated_rect = CGRectMake(5, 15, 25, 35);
  reference_view.frame = updated_rect;
  [owning_view addLayoutGuide:layout_guide];
  EXPECT_NE(nil, reference_view.cr_onWindowCoordinatesChanged);
  EXPECT_EQ(1u, FindNotifyingViews(window).count);
  EXPECT_TRUE(CGRectEqualToRect(layout_guide.layoutFrame, updated_rect));

  CGRect moved_rect = CGRectMake(20, 30, 40, 50);
  reference_view.frame = moved_rect;
  [window setNeedsLayout];
  [window layoutIfNeeded];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^{
    [owning_view layoutIfNeeded];
    return CGRectEqualToRect(layout_guide.layoutFrame, moved_rect);
  }));

  // Removing the owning view from the window tears down the mirror view on the
  // next runloop turn.
  [owning_view removeFromSuperview];
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^{
    return reference_view.cr_onWindowCoordinatesChanged == nil &&
           FindNotifyingViews(window).count == 0u;
  }));
}

// Checks that multiple layout guides for the same name share a single mirror
// view and keep observation active until the last windowed guide detaches.
TEST_F(LayoutGuideCenterTest, TwoGuidesShareObservation) {
  UIWindow* window = [[UIWindow alloc]
      initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
  CGRect rect = CGRectMake(10, 20, 30, 40);
  UIView* reference_view = [[UIView alloc] initWithFrame:rect];
  UIView* owning_view_1 = [[UIView alloc] init];
  UIView* owning_view_2 = [[UIView alloc] init];
  [window addSubview:reference_view];
  [window addSubview:owning_view_1];
  [window addSubview:owning_view_2];

  [center_ referenceView:reference_view underName:@"view"];
  UILayoutGuide* guide_1 = [center_ makeLayoutGuideNamed:@"view"];
  UILayoutGuide* guide_2 = [center_ makeLayoutGuideNamed:@"view"];

  [owning_view_1 addLayoutGuide:guide_1];
  [owning_view_2 addLayoutGuide:guide_2];
  EXPECT_EQ(1u, FindNotifyingViews(window).count);
  EXPECT_TRUE(CGRectEqualToRect(guide_1.layoutFrame, rect));
  EXPECT_TRUE(CGRectEqualToRect(guide_2.layoutFrame, rect));

  // Detaching the first guide keeps observation alive for the second.
  [owning_view_1 removeLayoutGuide:guide_1];
  EXPECT_NE(nil, reference_view.cr_onWindowCoordinatesChanged);
  EXPECT_EQ(1u, FindNotifyingViews(window).count);

  // Detaching the last guide tears down observation.
  [owning_view_2 removeLayoutGuide:guide_2];
  EXPECT_EQ(nil, reference_view.cr_onWindowCoordinatesChanged);
  EXPECT_EQ(0u, FindNotifyingViews(window).count);
}

// Checks that a synchronous UIKit snapshot round-trip moving a shared container
// (`window -> temp_window -> nil -> window`, crbug.com/573438871) preserves the
// same `NotifyingView` mirror instance.
TEST_F(LayoutGuideCenterTest, SnapshotWindowRoundTripPreservesMirrorView) {
  UIWindowScene* scene = chrome_test_util::GetAnyWindowScene();
  UIWindow* window = [[UIWindow alloc] initWithWindowScene:scene];
  UIWindow* temp_window = [[UIWindow alloc] initWithWindowScene:scene];

  UIView* container = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 100, 100)];
  UIView* reference_view =
      [[UIView alloc] initWithFrame:CGRectMake(10, 20, 30, 40)];
  UIView* owning_view = [[UIView alloc] initWithFrame:container.bounds];
  [container addSubview:reference_view];
  [container addSubview:owning_view];
  [window addSubview:container];

  [center_ referenceView:reference_view underName:@"view"];
  UILayoutGuide* layout_guide = [center_ makeLayoutGuideNamed:@"view"];
  [owning_view addLayoutGuide:layout_guide];

  NSArray<UIView*>* initial_mirrors = FindNotifyingViews(window);
  ASSERT_EQ(1u, initial_mirrors.count);

  // Simulate UIKit background snapshotting moving `container` synchronously.
  // The intermediate `nil` window is the only step that schedules the deferred
  // teardown; without it, the mirror view is reused even with synchronous
  // teardown.
  [temp_window addSubview:container];
  [container removeFromSuperview];
  [window addSubview:container];

  // Drain the main queue so any deferred teardown runs, then verify the same
  // mirror view instance was preserved.
  DrainMainQueue();
  EXPECT_NSEQ(initial_mirrors, FindNotifyingViews(window));
}

// Checks that a deferred teardown is skipped when another guide for the same
// name enters a window in the same runloop turn.
TEST_F(LayoutGuideCenterTest, DeferredTeardownSkippedWhenAnotherGuideAttaches) {
  UIWindow* window = [[UIWindow alloc]
      initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
  UIView* reference_view =
      [[UIView alloc] initWithFrame:CGRectMake(10, 20, 30, 40)];
  UIView* owning_view_1 = [[UIView alloc] init];
  UIView* owning_view_2 = [[UIView alloc] init];
  [window addSubview:reference_view];
  [window addSubview:owning_view_1];
  [window addSubview:owning_view_2];

  [center_ referenceView:reference_view underName:@"view"];
  UILayoutGuide* guide_1 = [center_ makeLayoutGuideNamed:@"view"];
  [owning_view_1 addLayoutGuide:guide_1];
  NSArray<UIView*>* initial_mirrors = FindNotifyingViews(window);
  ASSERT_EQ(1u, initial_mirrors.count);

  // Removing the only windowed guide schedules a deferred teardown, which must
  // be skipped since a second guide joins a window in the same turn.
  [owning_view_1 removeFromSuperview];
  UILayoutGuide* guide_2 = [center_ makeLayoutGuideNamed:@"view"];
  [owning_view_2 addLayoutGuide:guide_2];

  DrainMainQueue();
  EXPECT_NE(nil, reference_view.cr_onWindowCoordinatesChanged);
  EXPECT_NSEQ(initial_mirrors, FindNotifyingViews(window));
}

// Checks that referencing or dereferencing a name on a child center does not
// clear window observation on the parent center's referenced view, and that
// clearing a child override falls back to the parent's frame.
TEST_F(LayoutGuideCenterTest, ChildCenterDoesNotClobberParentReferenceView) {
  LayoutGuideCenter* parent_center = [[LayoutGuideCenter alloc] init];
  center_.parent = parent_center;

  UIWindow* window = [[UIWindow alloc]
      initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
  CGRect parent_rect = CGRectMake(5, 10, 20, 25);
  UIView* parent_view = [[UIView alloc] initWithFrame:parent_rect];
  UIView* parent_owning_view = [[UIView alloc] init];
  [window addSubview:parent_view];
  [window addSubview:parent_owning_view];

  [parent_center referenceView:parent_view underName:@"view"];
  UILayoutGuide* parent_guide = [parent_center makeLayoutGuideNamed:@"view"];
  [parent_owning_view addLayoutGuide:parent_guide];
  ASSERT_NE(nil, parent_view.cr_onWindowCoordinatesChanged);

  // Dereferencing an un-overridden name or referencing the parent's same view
  // with no child guides must not clear the parent's observation.
  [center_ referenceView:nil underName:@"view"];
  EXPECT_NE(nil, parent_view.cr_onWindowCoordinatesChanged);
  [center_ referenceView:parent_view underName:@"view"];
  EXPECT_NE(nil, parent_view.cr_onWindowCoordinatesChanged);
  [center_ referenceView:nil underName:@"view"];
  EXPECT_NE(nil, parent_view.cr_onWindowCoordinatesChanged);

  // Overriding on the child must leave the parent intact, and clearing the
  // override must update an active child guide back to the parent's frame.
  CGRect child_rect = CGRectMake(1, 2, 10, 12);
  UIView* child_view = [[UIView alloc] initWithFrame:child_rect];
  UIView* child_owning_view = [[UIView alloc] init];
  [window addSubview:child_view];
  [window addSubview:child_owning_view];
  [center_ referenceView:child_view underName:@"view"];
  UILayoutGuide* child_guide = [center_ makeLayoutGuideNamed:@"view"];
  [child_owning_view addLayoutGuide:child_guide];
  EXPECT_NE(nil, parent_view.cr_onWindowCoordinatesChanged);
  EXPECT_TRUE(CGRectEqualToRect(child_guide.layoutFrame, child_rect));

  [center_ referenceView:nil underName:@"view"];
  EXPECT_NE(nil, parent_view.cr_onWindowCoordinatesChanged);
  EXPECT_TRUE(CGRectEqualToRect(child_guide.layoutFrame, parent_rect));
}

// Checks that dereferencing a deallocated child override updates active child
// guides back to the parent's referenced view.
TEST_F(LayoutGuideCenterTest, DereferencingDeallocatedChildViewFallsBack) {
  LayoutGuideCenter* parent_center = [[LayoutGuideCenter alloc] init];
  center_.parent = parent_center;

  UIWindow* window = [[UIWindow alloc]
      initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
  CGRect parent_rect = CGRectMake(5, 10, 20, 25);
  UIView* parent_view = [[UIView alloc] initWithFrame:parent_rect];
  UIView* child_owning_view = [[UIView alloc] init];
  [window addSubview:parent_view];
  [window addSubview:child_owning_view];
  [parent_center referenceView:parent_view underName:@"view"];

  UILayoutGuide* child_guide = [center_ makeLayoutGuideNamed:@"view"];
  [child_owning_view addLayoutGuide:child_guide];

  CGRect child_rect = CGRectMake(1, 2, 10, 12);
  __weak UIView* weak_child_view = nil;
  @autoreleasepool {
    UIView* child_view = [[UIView alloc] initWithFrame:child_rect];
    weak_child_view = child_view;
    [window addSubview:child_view];
    [center_ referenceView:child_view underName:@"view"];
    [child_owning_view layoutIfNeeded];
    ASSERT_TRUE(CGRectEqualToRect(child_guide.layoutFrame, child_rect));
    [child_view removeFromSuperview];
  }
  ASSERT_EQ(nil, weak_child_view);

  [center_ referenceView:nil underName:@"view"];
  [child_owning_view layoutIfNeeded];
  EXPECT_TRUE(CGRectEqualToRect(child_guide.layoutFrame, parent_rect));
}

// Checks that `forcesSynchronousLayoutUpdates` is preserved across lazy
// observation attachment and cleared when the view is unreferenced.
TEST_F(LayoutGuideCenterTest,
       ForcesSynchronousLayoutUpdatesPreservedAcrossLazyAttach) {
  UIWindow* window = [[UIWindow alloc]
      initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
  UIView* reference_view = [[UIView alloc] init];
  UIView* owning_view = [[UIView alloc] init];
  [window addSubview:reference_view];
  [window addSubview:owning_view];

  [center_ referenceView:reference_view
                           underName:@"view"
      forcesSynchronousLayoutUpdates:YES];
  EXPECT_TRUE(reference_view.cr_forcesSynchronousLayoutUpdates);
  EXPECT_EQ(nil, reference_view.cr_onWindowCoordinatesChanged);

  UILayoutGuide* layout_guide = [center_ makeLayoutGuideNamed:@"view"];
  [owning_view addLayoutGuide:layout_guide];
  EXPECT_TRUE(reference_view.cr_forcesSynchronousLayoutUpdates);
  EXPECT_NE(nil, reference_view.cr_onWindowCoordinatesChanged);

  [owning_view removeLayoutGuide:layout_guide];
  EXPECT_TRUE(reference_view.cr_forcesSynchronousLayoutUpdates);
  EXPECT_EQ(nil, reference_view.cr_onWindowCoordinatesChanged);

  // Setting and clearing a child override with its own view preserves the
  // parent's flag.
  LayoutGuideCenter* child_center = [[LayoutGuideCenter alloc] init];
  child_center.parent = center_;
  [child_center referenceView:[[UIView alloc] init] underName:@"view"];
  [child_center referenceView:nil underName:@"view"];
  EXPECT_TRUE(reference_view.cr_forcesSynchronousLayoutUpdates);

  [center_ referenceView:nil underName:@"view"];
  EXPECT_FALSE(reference_view.cr_forcesSynchronousLayoutUpdates);
}
