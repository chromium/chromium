// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/coordinator/vcard_coordinator.h"

#import <Contacts/Contacts.h>

#import <string>

#import "base/location.h"
#import "base/memory/weak_ptr.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/thread_pool/thread_pool_instance.h"
#import "base/test/ios/wait_util.h"
#import "base/test/test_future.h"
#import "ios/chrome/browser/download/model/download_test_util.h"
#import "ios/chrome/browser/download/model/vcard_tab_helper.h"
#import "ios/chrome/browser/download/model/vcard_tab_helper_delegate.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/utils/mime_type_util.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/download/download_task.h"
#import "ios/web/public/test/fakes/fake_download_task.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"

using base::test::ios::kWaitForUIElementTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

// `UIViewController` subclass that counts modal presentation attempts.
@interface PresentationCountingViewController : UIViewController
// Number of times `presentViewController:animated:completion:` was called.
@property(nonatomic, assign) NSInteger presentCallCount;
@end

@implementation PresentationCountingViewController

- (void)presentViewController:(UIViewController*)viewControllerToPresent
                     animated:(BOOL)flag
                   completion:(void (^)(void))completion {
  self.presentCallCount++;
  [super presentViewController:viewControllerToPresent
                      animated:flag
                    completion:completion];
}

@end

// Test fixture for VcardCoordinatorTest class.
class VcardCoordinatorTest : public PlatformTest {
 protected:
  VcardCoordinatorTest() {
    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    base_view_controller_ = [[PresentationCountingViewController alloc] init];
    coordinator_ = [[VcardCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()];
    [scoped_key_window_.Get() setRootViewController:base_view_controller_];

    [coordinator_ start];
  }

  ~VcardCoordinatorTest() override { [coordinator_ stop]; }

  // Flushes thread-pool tasks and pumps the current sequence until previously
  // posted callbacks have run.
  void FlushPendingTasks() {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::test::TestFuture<void> future;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  // Creates a `FakeWebState` with `VcardTabHelper` attached, sets its
  // visibility, inserts it into `browser_`'s `WebStateList` (optionally
  // activating it), and returns the non-owning pointer.
  web::FakeWebState* InsertWebState(bool activate, bool visible) {
    auto web_state = std::make_unique<web::FakeWebState>();
    if (visible) {
      web_state->WasShown();
    } else {
      web_state->WasHidden();
    }
    web::FakeWebState* web_state_ptr = web_state.get();
    VcardTabHelper::CreateForWebState(web_state_ptr);
    WebStateList::InsertionParams params =
        WebStateList::InsertionParams::Automatic();
    if (activate) {
      params.Activate();
    }
    browser_->GetWebStateList()->InsertWebState(std::move(web_state), params);
    return web_state_ptr;
  }

  // Completes a valid vCard download for `web_state` and flushes background
  // parsing callbacks.
  void CompleteVcardDownload(web::FakeWebState* web_state) {
    std::string vcard = testing::GetTestFileContents(testing::kVcardFilePath);
    NSData* data = [NSData dataWithBytes:vcard.data() length:vcard.size()];
    auto task = std::make_unique<web::FakeDownloadTask>(
        GURL("https://example.test/vcard.vcf"), kVcardMimeType);
    web::FakeDownloadTask* task_ptr = task.get();
    VcardTabHelper::FromWebState(web_state)->Download(std::move(task));
    task_ptr->SetResponseData(data);
    task_ptr->SetDone(true);
    FlushPendingTasks();
  }

  // Invokes `openVcardContact:forWebState:` directly on `coordinator_` with a
  // minimal contact for `web_state`.
  void PresentContactSynchronously(web::FakeWebState* web_state) {
    CNMutableContact* contact = [[CNMutableContact alloc] init];
    contact.givenName = @"Alice";
    [static_cast<id<VcardTabHelperDelegate>>(coordinator_)
        openVcardContact:contact
             forWebState:web_state];
  }

  // Simulates starting a cross-document navigation in `web_state`.
  void StartCrossDocumentNavigation(web::FakeWebState* web_state) {
    web::FakeNavigationContext context;
    context.SetIsSameDocument(false);
    web_state->OnNavigationStarted(&context);
  }

  // Waits until `base_view_controller_` finishes presenting a
  // `UINavigationController` (`!beingPresented`), returning whether the
  // condition was met within `kWaitForUIElementTimeout`.
  bool WaitForNavigationControllerPresented() {
    return WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^{
      UIViewController* presented =
          base_view_controller_.presentedViewController;
      return [presented isKindOfClass:[UINavigationController class]] &&
             !presented.beingPresented;
    });
  }

  // Waits until `base_view_controller_.presentedViewController` becomes nil,
  // returning whether dismissal completed within `kWaitForUIElementTimeout`.
  bool WaitForDismissed() {
    return WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^{
      return base_view_controller_.presentedViewController == nil;
    });
  }
  // Needed for test profile created by TestBrowser().
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  PresentationCountingViewController* base_view_controller_;
  VcardCoordinator* coordinator_;
  ScopedKeyWindow scoped_key_window_;
};

// Tests that the coordinator installs itself as a VcardTabHelper delegate when
// VcardTabHelper instances become available.
TEST_F(VcardCoordinatorTest, InstallDelegates) {
  // Coordinator should install itself as delegate for a new web state.
  auto web_state2 = std::make_unique<web::FakeWebState>();
  auto* web_state_ptr2 = web_state2.get();
  VcardTabHelper::CreateForWebState(web_state_ptr2);
  EXPECT_FALSE(VcardTabHelper::FromWebState(web_state_ptr2)->delegate());
  browser_->GetWebStateList()->InsertWebState(std::move(web_state2));
  EXPECT_TRUE(VcardTabHelper::FromWebState(web_state_ptr2)->delegate());

  // Coordinator should install itself as delegate for a web state replacing an
  // existing one.
  auto web_state3 = std::make_unique<web::FakeWebState>();
  auto* web_state_ptr3 = web_state3.get();
  VcardTabHelper::CreateForWebState(web_state_ptr3);
  EXPECT_FALSE(VcardTabHelper::FromWebState(web_state_ptr3)->delegate());
  browser_->GetWebStateList()->ReplaceWebStateAt(0, std::move(web_state3));
  EXPECT_TRUE(VcardTabHelper::FromWebState(web_state_ptr3)->delegate());
}

// Tests that a vCard download triggered while a WebState is hidden is dropped
// and not presented when that WebState is later shown.
TEST_F(VcardCoordinatorTest, DropVcardPresentationWhenHidden) {
  web::FakeWebState* web_state_ptr =
      InsertWebState(/*activate=*/false, /*visible=*/false);

  // Trigger vCard download in background web state.
  auto task = std::make_unique<web::FakeDownloadTask>(
      GURL("https://example.test/vcard.vcf"), kVcardMimeType);
  base::WeakPtr<web::DownloadTask> weak_task = task->GetWeakPtr();
  VcardTabHelper::FromWebState(web_state_ptr)->Download(std::move(task));

  // Download should be dropped immediately and UI should not be presented.
  EXPECT_FALSE(weak_task);
  EXPECT_FALSE(base_view_controller_.presentedViewController);

  // Show the web state. UI should still not be presented.
  web_state_ptr->WasShown();
  FlushPendingTasks();
  EXPECT_FALSE(base_view_controller_.presentedViewController);
}

// Tests that `openVcardContact:forWebState:` presents only when the originating
// `WebState` is both active and visible.
TEST_F(VcardCoordinatorTest, OpenVcardContactRespectsVisibilityAndActiveState) {
  web::FakeWebState* active_web_state =
      InsertWebState(/*activate=*/true, /*visible=*/true);
  web::FakeWebState* inactive_web_state =
      InsertWebState(/*activate=*/false, /*visible=*/true);

  // Visible inactive WebState is ignored.
  PresentContactSynchronously(inactive_web_state);
  EXPECT_FALSE(base_view_controller_.presentedViewController);

  // Hidden active WebState is ignored.
  active_web_state->WasHidden();
  PresentContactSynchronously(active_web_state);
  EXPECT_FALSE(base_view_controller_.presentedViewController);

  // Visible active WebState presents the contact sheet.
  active_web_state->WasShown();
  PresentContactSynchronously(active_web_state);
  EXPECT_TRUE(WaitForNavigationControllerPresented());
}

// Tests that an overlapping vCard presentation is ignored while a vCard sheet
// is open, without orphaning the existing sheet from navigation dismissal.
TEST_F(VcardCoordinatorTest, IgnoresOverlappingVcardPresentation) {
  web::FakeWebState* web_state =
      InsertWebState(/*activate=*/true, /*visible=*/true);

  CompleteVcardDownload(web_state);
  ASSERT_TRUE(WaitForNavigationControllerPresented());
  UIViewController* first_presented =
      base_view_controller_.presentedViewController;

  CompleteVcardDownload(web_state);
  EXPECT_EQ(first_presented, base_view_controller_.presentedViewController);

  // Navigation still dismisses `first_presented`, proving it was not orphaned.
  StartCrossDocumentNavigation(web_state);
  EXPECT_TRUE(WaitForDismissed());
}

// Tests that `presentationControllerDidDismiss:` clears coordinator tracking
// independently of the stale-controller fallback so future vCards can present.
TEST_F(VcardCoordinatorTest, SwipeToDismissClearsPresentationState) {
  web::FakeWebState* web_state =
      InsertWebState(/*activate=*/true, /*visible=*/true);

  PresentContactSynchronously(web_state);
  ASSERT_TRUE(WaitForNavigationControllerPresented());
  UIViewController* first_presented =
      base_view_controller_.presentedViewController;
  UIPresentationController* presentation_controller =
      first_presented.presentationController;
  ASSERT_EQ(static_cast<id>(coordinator_), presentation_controller.delegate);

  // Notify swipe-to-dismiss while `first_presented` is still presented, then
  // verify navigation no longer dismisses it because tracking was cleared.
  [presentation_controller.delegate
      presentationControllerDidDismiss:presentation_controller];
  StartCrossDocumentNavigation(web_state);
  EXPECT_FALSE(first_presented.beingDismissed);
  EXPECT_EQ(first_presented, base_view_controller_.presentedViewController);

  [base_view_controller_ dismissViewControllerAnimated:NO completion:nil];
  ASSERT_TRUE(WaitForDismissed());

  PresentContactSynchronously(web_state);
  EXPECT_TRUE(WaitForNavigationControllerPresented());
}

// Tests that the stale-controller fallback in `openVcardContact:forWebState:`
// clears tracking after programmatic dismissal without
// `presentationControllerDidDismiss:` so a new vCard sheet can present.
TEST_F(VcardCoordinatorTest, PresentsNewVcardAfterProgrammaticDismissal) {
  web::FakeWebState* web_state =
      InsertWebState(/*activate=*/true, /*visible=*/true);

  PresentContactSynchronously(web_state);
  ASSERT_TRUE(WaitForNavigationControllerPresented());
  ASSERT_EQ(1, base_view_controller_.presentCallCount);

  [base_view_controller_ dismissViewControllerAnimated:NO completion:nil];
  ASSERT_TRUE(WaitForDismissed());

  PresentContactSynchronously(web_state);
  EXPECT_EQ(2, base_view_controller_.presentCallCount);
  EXPECT_TRUE(WaitForNavigationControllerPresented());
}

// Tests that a vCard presentation is ignored while another unrelated modal is
// already presented on `base_view_controller_`.
TEST_F(VcardCoordinatorTest, IgnoresVcardWhenAnotherModalIsPresented) {
  web::FakeWebState* web_state =
      InsertWebState(/*activate=*/true, /*visible=*/true);
  UIViewController* other_modal = [[UIViewController alloc] init];
  [base_view_controller_ presentViewController:other_modal
                                      animated:NO
                                    completion:nil];
  ASSERT_EQ(other_modal, base_view_controller_.presentedViewController);
  ASSERT_EQ(1, base_view_controller_.presentCallCount);

  PresentContactSynchronously(web_state);
  EXPECT_EQ(1, base_view_controller_.presentCallCount);
  EXPECT_EQ(other_modal, base_view_controller_.presentedViewController);
}

// Tests that a cross-document navigation occurring mid-presentation defers
// dismissal until presentation completes.
TEST_F(VcardCoordinatorTest, DismissesVcardOnNavigationMidPresentation) {
  web::FakeWebState* web_state =
      InsertWebState(/*activate=*/true, /*visible=*/true);

  PresentContactSynchronously(web_state);
  UIViewController* presented = base_view_controller_.presentedViewController;
  ASSERT_TRUE([presented isKindOfClass:[UINavigationController class]]);
  ASSERT_TRUE(presented.beingPresented);

  StartCrossDocumentNavigation(web_state);
  EXPECT_TRUE(WaitForDismissed());
}

// Tests that the vCard sheet is dismissed even if the coordinator is stopped
// and deallocated mid-presentation.
TEST_F(VcardCoordinatorTest, DismissesVcardWhenDeallocatedMidPresentation) {
  web::FakeWebState* web_state =
      InsertWebState(/*activate=*/true, /*visible=*/true);
  __weak VcardCoordinator* weak_coordinator = coordinator_;
  @autoreleasepool {
    PresentContactSynchronously(web_state);
    UIViewController* presented = base_view_controller_.presentedViewController;
    ASSERT_TRUE([presented isKindOfClass:[UINavigationController class]]);
    ASSERT_TRUE(presented.beingPresented);

    [coordinator_ stop];
    coordinator_ = nil;
  }
  ASSERT_EQ(nil, weak_coordinator);

  EXPECT_TRUE(WaitForDismissed());
}

// Tests that closing the presenting `WebState` dismisses the vCard sheet both
// after presentation completes and mid-presentation.
TEST_F(VcardCoordinatorTest, DismissesVcardWhenWebStateClosed) {
  web::FakeWebState* first_web_state =
      InsertWebState(/*activate=*/true, /*visible=*/true);
  PresentContactSynchronously(first_web_state);
  ASSERT_TRUE(WaitForNavigationControllerPresented());

  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kDefault);
  ASSERT_TRUE(WaitForDismissed());

  web::FakeWebState* second_web_state =
      InsertWebState(/*activate=*/true, /*visible=*/true);
  PresentContactSynchronously(second_web_state);
  ASSERT_TRUE(base_view_controller_.presentedViewController.beingPresented);

  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kDefault);
  EXPECT_TRUE(WaitForDismissed());
}
