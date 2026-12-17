// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_dialog_dismissal_tab_helper.h"

#import <memory>

#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/overlays/model/public/overlay_callback_manager.h"
#import "ios/chrome/browser/overlays/model/public/overlay_modality.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/overlays/model/public/overlay_response.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/http_auth_overlay.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/java_script_confirm_dialog_overlay.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

constexpr char kTestUrl[] = "https://example.test/";

class ActorDialogDismissalTabHelperTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    web_state_.SetCurrentURL(GURL(kTestUrl));
    OverlayRequestQueue::CreateForWebState(&web_state_);
    ActorTabHelper::CreateForWebState(&web_state_);
  }

  ActorTabHelper* actor_tab_helper() {
    return ActorTabHelper::FromWebState(&web_state_);
  }

  OverlayRequestQueue* web_content_queue() {
    return OverlayRequestQueue::FromWebState(&web_state_,
                                             OverlayModality::kWebContentArea);
  }

  // Enqueues an HTTP auth overlay request on `web_state_` and registers
  // `callback` as its completion callback.
  void EnqueueHTTPAuthOverlay(OverlayCompletionCallback callback) {
    std::unique_ptr<OverlayRequest> request =
        OverlayRequest::CreateWithConfig<HTTPAuthOverlayRequestConfig>(
            GURL(kTestUrl), "Auth message", "user");
    request->GetCallbackManager()->AddCompletionCallback(std::move(callback));
    web_content_queue()->AddRequest(std::move(request));
  }

  // Enqueues a JavaScript confirm dialog overlay request on `web_state_` and
  // registers `callback` as its completion callback.
  void EnqueueJavaScriptConfirmOverlay(OverlayCompletionCallback callback) {
    const GURL url(kTestUrl);
    std::unique_ptr<OverlayRequest> request =
        OverlayRequest::CreateWithConfig<JavaScriptConfirmDialogRequest>(
            &web_state_, url, url::Origin::Create(url), @"Confirm?");
    request->GetCallbackManager()->AddCompletionCallback(std::move(callback));
    web_content_queue()->AddRequest(std::move(request));
  }

  web::FakeWebState web_state_;
};

// Tests that transitioning `ActorTabHelper` from `kInactive` to
// `kActorControlled` cancels open `OverlayModality::kWebContentArea` requests
// and runs their completion callbacks with a null response.
TEST_F(ActorDialogDismissalTabHelperTest,
       CancelsOpenWebContentAreaOverlaysWhenEnteringActuation) {
  ActorDialogDismissalTabHelper::CreateForWebState(&web_state_);

  base::test::TestFuture<OverlayResponse*> confirm_future;
  EnqueueJavaScriptConfirmOverlay(confirm_future.GetCallback());

  base::test::TestFuture<OverlayResponse*> auth_future;
  EnqueueHTTPAuthOverlay(auth_future.GetCallback());

  ASSERT_EQ(2U, web_content_queue()->size());
  ASSERT_FALSE(confirm_future.IsReady());
  ASSERT_FALSE(auth_future.IsReady());

  actor_tab_helper()->SetControlState(
      actor::ActorControlState::kActorControlled);

  EXPECT_EQ(0U, web_content_queue()->size());
  ASSERT_TRUE(confirm_future.IsReady());
  EXPECT_EQ(nullptr, confirm_future.Get());
  ASSERT_TRUE(auth_future.IsReady());
  EXPECT_EQ(nullptr, auth_future.Get());
}

// Tests that attaching `ActorDialogDismissalTabHelper` to a tab already in
// `kActorControlled` cancels any open `OverlayModality::kWebContentArea`
// requests.
TEST_F(ActorDialogDismissalTabHelperTest,
       CancelsOpenOverlaysWhenAttachedToAlreadyActuatingTab) {
  actor_tab_helper()->SetControlState(
      actor::ActorControlState::kActorControlled);

  base::test::TestFuture<OverlayResponse*> auth_future;
  EnqueueHTTPAuthOverlay(auth_future.GetCallback());
  ASSERT_EQ(1U, web_content_queue()->size());

  ActorDialogDismissalTabHelper::CreateForWebState(&web_state_);

  EXPECT_EQ(0U, web_content_queue()->size());
  ASSERT_TRUE(auth_future.IsReady());
  EXPECT_EQ(nullptr, auth_future.Get());
}

// Tests that a non-actuating control state transition (`kInactive` to
// `kUserControlled`) leaves open overlays queued.
TEST_F(ActorDialogDismissalTabHelperTest,
       NonActuatingTransitionLeavesOverlaysQueued) {
  ActorDialogDismissalTabHelper::CreateForWebState(&web_state_);

  base::test::TestFuture<OverlayResponse*> auth_future;
  EnqueueHTTPAuthOverlay(auth_future.GetCallback());
  ASSERT_EQ(1U, web_content_queue()->size());

  actor_tab_helper()->SetControlState(
      actor::ActorControlState::kUserControlled);

  EXPECT_EQ(1U, web_content_queue()->size());
  EXPECT_FALSE(auth_future.IsReady());
}

// Tests that open overlays remain queued when the pre-existing dialogs
// parameter is disabled.
TEST_F(ActorDialogDismissalTabHelperTest,
       DisabledPreExistingDialogsParamLeavesOverlaysQueued) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kActorSuppressDialogs,
      {{kActorSuppressDialogsPreExistingDialogsParam, "false"}});

  ActorDialogDismissalTabHelper::CreateForWebState(&web_state_);

  base::test::TestFuture<OverlayResponse*> auth_future;
  EnqueueHTTPAuthOverlay(auth_future.GetCallback());
  ASSERT_EQ(1U, web_content_queue()->size());

  actor_tab_helper()->SetControlState(
      actor::ActorControlState::kActorControlled);

  EXPECT_EQ(1U, web_content_queue()->size());
  EXPECT_FALSE(auth_future.IsReady());
}

}  // namespace
