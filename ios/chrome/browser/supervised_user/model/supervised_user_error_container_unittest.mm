// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/supervised_user/model/supervised_user_error_container.h"

#import <memory>

#import "base/test/scoped_feature_list.h"
#import "components/supervised_user/core/common/features.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/parent_access_commands.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

class SupervisedUserErrorContainerTest : public PlatformTest {
 protected:
  SupervisedUserErrorContainerTest() {
    profile_ = TestProfileIOS::Builder().Build();
    web_state_.SetBrowserState(profile_.get());
    SupervisedUserErrorContainer::CreateForWebState(&web_state_);
  }

  SupervisedUserErrorContainer* error_container() {
    return SupervisedUserErrorContainer::FromWebState(&web_state_);
  }

 private:
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  web::FakeWebState web_state_;
};

// Tests that `IsLocalWebApprovalSupported()` reflects whether a
// `ParentAccessCommands` handler is attached to the container.
TEST_F(SupervisedUserErrorContainerTest, IsLocalWebApprovalSupported) {
  EXPECT_FALSE(error_container()->IsLocalWebApprovalSupported());

  id mock_handler = OCMStrictProtocolMock(@protocol(ParentAccessCommands));
  error_container()->SetParentAccessBottomSheetHandler(mock_handler);
  EXPECT_TRUE(error_container()->IsLocalWebApprovalSupported());

  OCMExpect([mock_handler hideParentAccessBottomSheet]);
  error_container()->SetParentAccessBottomSheetHandler(nil);
  EXPECT_FALSE(error_container()->IsLocalWebApprovalSupported());

  EXPECT_OCMOCK_VERIFY(mock_handler);
}

// Tests that `IsLocalWebApprovalSupported()` returns false once a weakly held
// `ParentAccessCommands` handler is deallocated.
TEST_F(SupervisedUserErrorContainerTest,
       IsLocalWebApprovalSupportedAfterHandlerDeallocation) {
  @autoreleasepool {
    id transient_handler =
        OCMStrictProtocolMock(@protocol(ParentAccessCommands));
    error_container()->SetParentAccessBottomSheetHandler(transient_handler);
    EXPECT_TRUE(error_container()->IsLocalWebApprovalSupported());
  }

  EXPECT_FALSE(error_container()->IsLocalWebApprovalSupported());
}

// Tests that `IsLocalWebApprovalSupported()` returns true even without an
// attached handler when the kill-switch feature is disabled.
TEST_F(SupervisedUserErrorContainerTest,
       IsLocalWebApprovalSupportedWhenKillSwitchDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      supervised_user::kHideLocalWebApprovalWithoutHandler);

  EXPECT_TRUE(error_container()->IsLocalWebApprovalSupported());
}
