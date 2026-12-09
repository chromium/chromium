// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/coordinator/vcard_coordinator.h"

#import <Contacts/Contacts.h>

#import "base/location.h"
#import "base/memory/weak_ptr.h"
#import "base/run_loop.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/ios/wait_util.h"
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
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"

// Test fixture for VcardCoordinatorTest class.
class VcardCoordinatorTest : public PlatformTest {
 protected:
  VcardCoordinatorTest() {
    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    base_view_controller_ = [[UIViewController alloc] init];
    coordinator_ = [[VcardCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()];
    [scoped_key_window_.Get() setRootViewController:base_view_controller_];

    [coordinator_ start];
  }

  ~VcardCoordinatorTest() override { [coordinator_ stop]; }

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

  // Needed for test profile created by TestBrowser().
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  UIViewController* base_view_controller_;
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
  // Add background web state.
  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->WasHidden();
  web::FakeWebState* web_state_ptr = web_state.get();
  VcardTabHelper::CreateForWebState(web_state_ptr);
  browser_->GetWebStateList()->InsertWebState(std::move(web_state));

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
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(base_view_controller_.presentedViewController);
}

// Tests that `openVcardContact:forWebState:` presents only when the originating
// `WebState` is both active and visible.
TEST_F(VcardCoordinatorTest, OpenVcardContactRespectsVisibilityAndActiveState) {
  web::FakeWebState* active_web_state =
      InsertWebState(/*activate=*/true, /*visible=*/true);
  web::FakeWebState* inactive_web_state =
      InsertWebState(/*activate=*/false, /*visible=*/true);
  id<VcardTabHelperDelegate> delegate =
      static_cast<id<VcardTabHelperDelegate>>(coordinator_);
  CNMutableContact* contact = [[CNMutableContact alloc] init];
  contact.givenName = @"Alice";

  // Visible inactive WebState is ignored.
  [delegate openVcardContact:contact forWebState:inactive_web_state];
  EXPECT_FALSE(base_view_controller_.presentedViewController);

  // Hidden active WebState is ignored.
  active_web_state->WasHidden();
  [delegate openVcardContact:contact forWebState:active_web_state];
  EXPECT_FALSE(base_view_controller_.presentedViewController);

  // Visible active WebState presents the contact sheet.
  active_web_state->WasShown();
  [delegate openVcardContact:contact forWebState:active_web_state];
  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForUIElementTimeout, ^{
        return [base_view_controller_.presentedViewController
            isKindOfClass:[UINavigationController class]];
      }));
}
