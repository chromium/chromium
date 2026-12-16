// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_mediator.h"

#import <memory>

#import "base/test/metrics/histogram_tester.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_metrics.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_mode_holder.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_page_mutator.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

class TabGridMediatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
    tab_grid_state_ = [[TabGridState alloc] init];
    mode_holder_ =
        [[TabGridModeHolder alloc] initWithTabGridState:tab_grid_state_];
    mediator_ = [[TabGridMediator alloc]
         initWithIdentityManager:IdentityManagerFactory::GetForProfile(
                                     profile_.get())
                     prefService:profile_->GetPrefs()
        featureEngagementTracker:&tracker_
                      modeHolder:mode_holder_];
    mediator_.tabGridState = tab_grid_state_;

    regular_mutator_ = OCMStrictProtocolMock(@protocol(TabGridPageMutator));
    incognito_mutator_ = OCMStrictProtocolMock(@protocol(TabGridPageMutator));
    tab_groups_mutator_ = OCMStrictProtocolMock(@protocol(TabGridPageMutator));
    mediator_.regularPageMutator = regular_mutator_;
    mediator_.incognitoPageMutator = incognito_mutator_;
    mediator_.tabGroupsPageMutator = tab_groups_mutator_;
  }

  void TearDown() override {
    [mediator_ disconnect];
    mediator_ = nil;
    PlatformTest::TearDown();
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  feature_engagement::test::MockTracker tracker_;
  TabGridState* tab_grid_state_;
  TabGridModeHolder* mode_holder_;
  TabGridMediator* mediator_;
  id regular_mutator_;
  id incognito_mutator_;
  id tab_groups_mutator_;
};

// Tests that `pageChanged:interaction:` deduplicates repeated notifications for
// the already-active page (including `kNone`) while still notifying when
// reversing back from another page.
TEST_F(TabGridMediatorTest, PageChangedDeduplicatesSamePage) {
  base::HistogramTester histogram_tester;

  OCMExpect([regular_mutator_ currentlySelectedGrid:YES]);
  OCMExpect(
      [regular_mutator_ setPageAsActiveWithBehavior:TabGridScrollBehaviorNone]);
  [mediator_ setActivePage:TabGridPageRegularTabs
                  behavior:TabGridScrollBehaviorNone];
  EXPECT_OCMOCK_VERIFY(regular_mutator_);
  ASSERT_EQ(tab_grid_state_.currentPage, TabGridPageRegularTabs);

  // Repeated notifications for the already-active page (including `kNone`) are
  // ignored.
  [mediator_ pageChanged:TabGridPageRegularTabs
             interaction:TabSwitcherPageChangeInteraction::kScrollDrag];
  [mediator_ pageChanged:TabGridPageRegularTabs
             interaction:TabSwitcherPageChangeInteraction::kAccessibilitySwipe];
  [mediator_ pageChanged:TabGridPageRegularTabs
             interaction:TabSwitcherPageChangeInteraction::kNone];
  EXPECT_OCMOCK_VERIFY(regular_mutator_);
  histogram_tester.ExpectTotalCount(
      kUMATabSwitcherPageChangeInteractionHistogram, 0);

  // Switching to Incognito and immediately back to Regular notifies both
  // mutators and records both interactions.
  OCMExpect([regular_mutator_ currentlySelectedGrid:NO]);
  OCMExpect([incognito_mutator_ currentlySelectedGrid:YES]);
  [mediator_ pageChanged:TabGridPageIncognitoTabs
             interaction:TabSwitcherPageChangeInteraction::kControlTap];
  EXPECT_EQ(tab_grid_state_.currentPage, TabGridPageIncognitoTabs);
  EXPECT_OCMOCK_VERIFY(regular_mutator_);
  EXPECT_OCMOCK_VERIFY(incognito_mutator_);

  OCMExpect([incognito_mutator_ currentlySelectedGrid:NO]);
  OCMExpect([regular_mutator_ currentlySelectedGrid:YES]);
  [mediator_ pageChanged:TabGridPageRegularTabs
             interaction:TabSwitcherPageChangeInteraction::kControlTap];
  EXPECT_EQ(tab_grid_state_.currentPage, TabGridPageRegularTabs);
  EXPECT_OCMOCK_VERIFY(incognito_mutator_);
  EXPECT_OCMOCK_VERIFY(regular_mutator_);
  histogram_tester.ExpectBucketCount(
      kUMATabSwitcherPageChangeInteractionHistogram,
      TabSwitcherPageChangeInteraction::kControlTap, 2);

  // Returning to the starting page via `kNone` after switching to another page
  // is not deduplicated because `tabGridState.currentPage` has changed.
  OCMExpect([regular_mutator_ currentlySelectedGrid:NO]);
  OCMExpect([incognito_mutator_ currentlySelectedGrid:YES]);
  [mediator_ pageChanged:TabGridPageIncognitoTabs
             interaction:TabSwitcherPageChangeInteraction::kControlTap];
  EXPECT_OCMOCK_VERIFY(regular_mutator_);
  EXPECT_OCMOCK_VERIFY(incognito_mutator_);

  OCMExpect([incognito_mutator_ currentlySelectedGrid:NO]);
  OCMExpect([regular_mutator_ currentlySelectedGrid:YES]);
  [mediator_ pageChanged:TabGridPageRegularTabs
             interaction:TabSwitcherPageChangeInteraction::kNone];
  EXPECT_OCMOCK_VERIFY(incognito_mutator_);
  EXPECT_OCMOCK_VERIFY(regular_mutator_);
  histogram_tester.ExpectBucketCount(
      kUMATabSwitcherPageChangeInteractionHistogram,
      TabSwitcherPageChangeInteraction::kNone, 1);
}

}  // namespace
