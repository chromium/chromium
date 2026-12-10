// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/supervised_user/model/supervised_user_error_container.h"

#import <deque>
#import <memory>
#import <string>
#import <utility>
#import <vector>

#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/scoped_feature_list.h"
#import "components/security_interstitials/core/controller_client.h"
#import "components/supervised_user/core/browser/permission_request_creator.h"
#import "components/supervised_user/core/browser/remote_web_approvals_manager.h"
#import "components/supervised_user/core/browser/supervised_user_interstitial.h"
#import "components/supervised_user/core/browser/supervised_user_service.h"
#import "components/supervised_user/core/browser/supervised_user_url_filtering_service.h"
#import "components/supervised_user/core/browser/supervised_user_utils.h"
#import "components/supervised_user/core/common/features.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/parent_access_commands.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_service_factory.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"
#import "url/origin.h"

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

namespace {

constexpr char kBlockedUrl[] = "https://blocked.example/";
constexpr char kOtherUrl[] = "https://other.example/";
constexpr char kErrorPageUrl[] = "file:///error_page.html";
constexpr char kNewMainFrameId[] = "2effd8f52a067c8d3a01762d3c41dfd2";

// FakeWebState that records calls to ExecuteUserJavaScript.
class RecordingFakeWebState : public web::FakeWebState {
 public:
  void ExecuteUserJavaScript(NSString* java_script) override {
    executed_user_scripts_.push_back(base::SysNSStringToUTF8(java_script));
  }

  const std::vector<std::string>& executed_user_scripts() const {
    return executed_user_scripts_;
  }

 private:
  std::vector<std::string> executed_user_scripts_;
};

// PermissionRequestCreator that holds the requests until the test completes
// them.
class DeferredPermissionRequestCreator
    : public supervised_user::PermissionRequestCreator {
 public:
  bool IsEnabled() const override { return true; }

  void CreateURLAccessRequest(const GURL& url_requested,
                              SuccessCallback callback) override {
    pending_callbacks_.push_back(std::move(callback));
  }

  bool HasPendingRequest() const { return !pending_callbacks_.empty(); }

  void CompleteNextRequest(bool success) {
    ASSERT_TRUE(HasPendingRequest());
    SuccessCallback callback = std::move(pending_callbacks_.front());
    pending_callbacks_.pop_front();
    std::move(callback).Run(success);
  }

 private:
  std::deque<SuccessCallback> pending_callbacks_;
};

}  // namespace

// Test fixture for the remote approval request status updates sent to the
// supervised user interstitial.
class SupervisedUserErrorContainerRemoteApprovalTest : public PlatformTest {
 protected:
  SupervisedUserErrorContainerRemoteApprovalTest() {
    profile_ = TestProfileIOS::Builder().Build();
    web_state_.SetBrowserState(profile_.get());

    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    frames_manager_ = frames_manager.get();
    web_state_.SetWebFramesManager(std::move(frames_manager));

    SupervisedUserErrorContainer::CreateForWebState(&web_state_);

    auto creator = std::make_unique<DeferredPermissionRequestCreator>();
    permission_creator_ = creator.get();
    supervised_user::SupervisedUserService* service =
        supervised_user::SupervisedUserServiceFactory::GetForProfile(
            profile_.get());
    service->remote_web_approvals_manager().ClearApprovalRequestsCreators();
    service->remote_web_approvals_manager().AddApprovalRequestCreator(
        std::move(creator));

    supervised_user::WebFilteringResult filtering_result{
        .url = GURL(kBlockedUrl),
        .behavior = supervised_user::FilteringBehavior::kBlock,
        .reason = supervised_user::FilteringBehaviorReason::DEFAULT,
    };
    SupervisedUserErrorContainer::SupervisedUserErrorInfo error_info(
        filtering_result, /*is_main_frame=*/true);
    interstitial_ =
        error_container()->CreateSupervisedUserInterstitial(error_info);
  }

  SupervisedUserErrorContainer* error_container() {
    return SupervisedUserErrorContainer::FromWebState(&web_state_);
  }

  // Adds a main frame with `frame_id` displaying `url`.
  web::FakeWebFrame* AddMainFrame(const std::string& frame_id,
                                  const GURL& url) {
    auto frame = web::FakeWebFrame::Create(frame_id, /*is_main_frame=*/true,
                                           url::Origin::Create(url));
    frame->set_url(url);
    web::FakeWebFrame* frame_ptr = frame.get();
    frames_manager_->AddWebFrame(std::move(frame));
    return frame_ptr;
  }

  // Sends a remote approval request from the interstitial.
  void SendRemoteApprovalRequest() {
    error_container()->HandleCommand(
        *interstitial_, security_interstitials::SecurityInterstitialCommand::
                            CMD_REQUEST_SITE_ACCESS_PERMISSION);
    ASSERT_TRUE(permission_creator_->HasPendingRequest());
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  RecordingFakeWebState web_state_;
  raw_ptr<web::FakeWebFramesManager> frames_manager_ = nullptr;
  raw_ptr<DeferredPermissionRequestCreator> permission_creator_ = nullptr;
  std::unique_ptr<supervised_user::SupervisedUserInterstitial> interstitial_;
};

// Tests that the status of a remote approval request is delivered to the
// interstitial frame which sent the request, without registering a user
// interaction.
TEST_F(SupervisedUserErrorContainerRemoteApprovalTest,
       StatusDeliveredToInterstitialFrame) {
  web::FakeWebFrame* interstitial_frame =
      AddMainFrame(web::kMainFakeFrameId, GURL(kErrorPageUrl));

  SendRemoteApprovalRequest();
  permission_creator_->CompleteNextRequest(/*success=*/true);

  EXPECT_EQ(u"setRequestStatus(true, true)",
            interstitial_frame->GetLastJavaScriptCall());
  EXPECT_TRUE(web_state_.executed_user_scripts().empty());
  EXPECT_TRUE(
      error_container()->IsRemoteApprovalPendingForUrl(GURL(kBlockedUrl)));
}

// Tests that the status of a remote approval request is not delivered if the
// interstitial frame which sent the request is gone when the request
// completes.
TEST_F(SupervisedUserErrorContainerRemoteApprovalTest,
       StatusDroppedWhenInterstitialFrameIsGone) {
  AddMainFrame(web::kMainFakeFrameId, GURL(kErrorPageUrl));

  SendRemoteApprovalRequest();

  // Replace the interstitial frame with the frame of another document.
  frames_manager_->RemoveWebFrame(web::kMainFakeFrameId);
  web::FakeWebFrame* new_frame = AddMainFrame(kNewMainFrameId, GURL(kOtherUrl));

  permission_creator_->CompleteNextRequest(/*success=*/true);

  EXPECT_TRUE(new_frame->GetJavaScriptCallHistory().empty());
  EXPECT_TRUE(web_state_.executed_user_scripts().empty());
  // The request itself was still created.
  EXPECT_TRUE(
      error_container()->IsRemoteApprovalPendingForUrl(GURL(kBlockedUrl)));
}
