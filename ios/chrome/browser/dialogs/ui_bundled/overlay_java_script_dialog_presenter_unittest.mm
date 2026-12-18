// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/dialogs/ui_bundled/overlay_java_script_dialog_presenter.h"

#import <string>

#import "base/functional/callback_helpers.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_dialog_utils.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/overlays/model/public/overlay_response.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/java_script_alert_dialog_overlay.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/java_script_confirm_dialog_overlay.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/java_script_prompt_dialog_overlay.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

// Test fixture for OverlayJavaScriptDialogPresenter.
class OverlayJavaScriptDialogPresenterTest : public PlatformTest {
 protected:
  OverlayJavaScriptDialogPresenterTest()
      : origin_(url::Origin::Create(GURL("http://chromium.test"))) {
    OverlayRequestQueue::CreateForWebState(&web_state_);
  }

  // Attaches `ActorTabHelper` to `web_state_` if needed and sets its control
  // state to `state`.
  void SetActorControlState(actor::ActorControlState state) {
    ActorTabHelper::CreateForWebState(&web_state_);
    ActorTabHelper::FromWebState(&web_state_)->SetControlState(state);
  }

  const url::Origin origin_;
  web::FakeWebState web_state_;
  OverlayJavaScriptDialogPresenter presenter_;
};

// Tests that the presenter adds an OverlayRequest configured with a
// JavaScriptAlertRequest.
TEST_F(OverlayJavaScriptDialogPresenterTest, RunJavaScriptAlertDialog) {
  presenter_.RunJavaScriptAlertDialog(&web_state_, origin_, @"",
                                      base::DoNothing());

  // Verify that an alert OverlayRequest is added to the queue.
  OverlayRequest* request = OverlayRequestQueue::FromWebState(
                                &web_state_, OverlayModality::kWebContentArea)
                                ->front_request();
  ASSERT_TRUE(request);
  ASSERT_TRUE(request->GetConfig<JavaScriptAlertDialogRequest>());
}

// Tests that the presenter adds an OverlayRequest configured with a
// JavaScriptConfirmationOverlayRequestConfig.
TEST_F(OverlayJavaScriptDialogPresenterTest, RunJavaScriptConfirmDialog) {
  presenter_.RunJavaScriptConfirmDialog(&web_state_, origin_, @"",
                                        base::DoNothing());

  // Verify that an alert OverlayRequest is added to the queue.
  OverlayRequest* request = OverlayRequestQueue::FromWebState(
                                &web_state_, OverlayModality::kWebContentArea)
                                ->front_request();
  ASSERT_TRUE(request);
  ASSERT_TRUE(request->GetConfig<JavaScriptConfirmDialogRequest>());
}

// Tests that the presenter adds an OverlayRequest configured with a
// JavaScriptPromptOverlayRequestConfig.
TEST_F(OverlayJavaScriptDialogPresenterTest, RunJavaScriptPromptDialog) {
  presenter_.RunJavaScriptPromptDialog(&web_state_, origin_, @"", @"",
                                       base::DoNothing());

  // Verify that an alert OverlayRequest is added to the queue.
  OverlayRequest* request = OverlayRequestQueue::FromWebState(
                                &web_state_, OverlayModality::kWebContentArea)
                                ->front_request();
  ASSERT_TRUE(request);
  ASSERT_TRUE(request->GetConfig<JavaScriptPromptDialogRequest>());
}

// Tests that the presenter removes all requests from the queue when
// CancelDialogs() is called.
TEST_F(OverlayJavaScriptDialogPresenterTest, RunJavaScriptDialogCancelDialogs) {
  presenter_.RunJavaScriptAlertDialog(&web_state_, origin_, @"",
                                      base::DoNothing());
  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      &web_state_, OverlayModality::kWebContentArea);
  ASSERT_TRUE(queue->front_request());

  // Cancel the requests and verify that the queue is emptied.
  presenter_.CancelDialogs(&web_state_);
  ASSERT_FALSE(queue->front_request());
}

// Tests that the presenter adds an OverlayRequest configured with a
// JavaScriptAlertRequest.
TEST_F(OverlayJavaScriptDialogPresenterTest, RunAlert) {
  presenter_.RunJavaScriptAlertDialog(&web_state_, origin_, @"",
                                      base::DoNothing());

  // Verify that an alert OverlayRequest is added to the queue.
  OverlayRequest* request = OverlayRequestQueue::FromWebState(
                                &web_state_, OverlayModality::kWebContentArea)
                                ->front_request();
  ASSERT_TRUE(request);
  JavaScriptAlertDialogRequest* dialog_request =
      request->GetConfig<JavaScriptAlertDialogRequest>();
  ASSERT_TRUE(dialog_request);
}

// Tests that the presenter adds an OverlayRequest configured with a
// JavaScriptConfirmationOverlayRequestConfig.
TEST_F(OverlayJavaScriptDialogPresenterTest, RunConfirmation) {
  presenter_.RunJavaScriptConfirmDialog(&web_state_, origin_, @"",
                                        base::DoNothing());

  // Verify that an alert OverlayRequest is added to the queue.
  OverlayRequest* request = OverlayRequestQueue::FromWebState(
                                &web_state_, OverlayModality::kWebContentArea)
                                ->front_request();
  ASSERT_TRUE(request);
  JavaScriptConfirmDialogRequest* dialog_request =
      request->GetConfig<JavaScriptConfirmDialogRequest>();
  ASSERT_TRUE(dialog_request);
}

// Tests that the presenter adds an OverlayRequest configured with a
// JavaScriptPromptOverlayRequestConfig.
TEST_F(OverlayJavaScriptDialogPresenterTest, RunPrompt) {
  presenter_.RunJavaScriptPromptDialog(&web_state_, origin_, @"", @"",
                                       base::DoNothing());

  // Verify that an alert OverlayRequest is added to the queue.
  OverlayRequest* request = OverlayRequestQueue::FromWebState(
                                &web_state_, OverlayModality::kWebContentArea)
                                ->front_request();
  ASSERT_TRUE(request);
  JavaScriptPromptDialogRequest* dialog_request =
      request->GetConfig<JavaScriptPromptDialogRequest>();
  ASSERT_TRUE(dialog_request);
}

// Tests that the presenter removes all requests from the queue when
// CancelDialogs() is called.
TEST_F(OverlayJavaScriptDialogPresenterTest, CancelDialogs) {
  presenter_.RunJavaScriptAlertDialog(&web_state_, origin_, @"",
                                      base::DoNothing());
  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      &web_state_, OverlayModality::kWebContentArea);
  ASSERT_TRUE(queue->front_request());

  // Cancel the requests and verify that the queue is emptied.
  presenter_.CancelDialogs(&web_state_);
  ASSERT_FALSE(queue->front_request());
}

namespace {

enum class JavaScriptDialogType {
  kAlert,
  kConfirm,
  kPrompt,
};

std::string JavaScriptDialogTypeToString(
    testing::TestParamInfo<JavaScriptDialogType> info) {
  switch (info.param) {
    case JavaScriptDialogType::kAlert:
      return "Alert";
    case JavaScriptDialogType::kConfirm:
      return "Confirm";
    case JavaScriptDialogType::kPrompt:
      return "Prompt";
  }
}

class OverlayJavaScriptDialogPresenterActuationTest
    : public OverlayJavaScriptDialogPresenterTest,
      public testing::WithParamInterface<JavaScriptDialogType> {
 protected:
  // Invokes the presenter method for `GetParam()`, verifies that the callback
  // fires immediately with the expected canceled result, and returns the
  // expected `IOS.Actor.Dialog.Suppressed` histogram bucket.
  IOSDialogDuringActuation RunSuppressedDialog() {
    switch (GetParam()) {
      case JavaScriptDialogType::kAlert: {
        base::test::TestFuture<void> callback_future;
        presenter_.RunJavaScriptAlertDialog(&web_state_, origin_, @"alert",
                                            callback_future.GetCallback());
        EXPECT_TRUE(callback_future.Wait());
        return IOSDialogDuringActuation::kJavaScriptAlert;
      }
      case JavaScriptDialogType::kConfirm: {
        base::test::TestFuture<bool> callback_future;
        presenter_.RunJavaScriptConfirmDialog(&web_state_, origin_, @"confirm",
                                              callback_future.GetCallback());
        EXPECT_FALSE(callback_future.Get());
        return IOSDialogDuringActuation::kJavaScriptConfirm;
      }
      case JavaScriptDialogType::kPrompt: {
        base::test::TestFuture<NSString*> callback_future;
        presenter_.RunJavaScriptPromptDialog(&web_state_, origin_, @"prompt",
                                             @"default",
                                             callback_future.GetCallback());
        EXPECT_EQ(nil, callback_future.Get());
        return IOSDialogDuringActuation::kJavaScriptPrompt;
      }
    }
  }

  // Invokes the presenter method for `GetParam()` and verifies that the
  // matching OverlayRequest is added to the web content area queue.
  void RunUnsuppressedDialogAndExpectQueued() {
    OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
        &web_state_, OverlayModality::kWebContentArea);
    switch (GetParam()) {
      case JavaScriptDialogType::kAlert:
        presenter_.RunJavaScriptAlertDialog(&web_state_, origin_, @"alert",
                                            base::DoNothing());
        ASSERT_TRUE(queue->front_request());
        EXPECT_TRUE(
            queue->front_request()->GetConfig<JavaScriptAlertDialogRequest>());
        break;
      case JavaScriptDialogType::kConfirm:
        presenter_.RunJavaScriptConfirmDialog(&web_state_, origin_, @"confirm",
                                              base::DoNothing());
        ASSERT_TRUE(queue->front_request());
        EXPECT_TRUE(queue->front_request()
                        ->GetConfig<JavaScriptConfirmDialogRequest>());
        break;
      case JavaScriptDialogType::kPrompt:
        presenter_.RunJavaScriptPromptDialog(&web_state_, origin_, @"prompt",
                                             @"default", base::DoNothing());
        ASSERT_TRUE(queue->front_request());
        EXPECT_TRUE(
            queue->front_request()->GetConfig<JavaScriptPromptDialogRequest>());
        break;
    }
  }
};

// Tests that JavaScript dialogs are immediately canceled without showing an
// overlay and record suppressed UMA when the tab is being actuated by an actor
// task.
TEST_P(OverlayJavaScriptDialogPresenterActuationTest,
       SuppressedDuringActuation) {
  base::HistogramTester histogram_tester;
  SetActorControlState(actor::ActorControlState::kActorControlled);

  IOSDialogDuringActuation expected_bucket = RunSuppressedDialog();

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      &web_state_, OverlayModality::kWebContentArea);
  EXPECT_FALSE(queue->front_request());
  histogram_tester.ExpectUniqueSample(kActorDialogSuppressedHistogram,
                                      expected_bucket, 1);
}

// Tests that dialogs are not suppressed when
// `kActorSuppressDialogsJsDialogsParam` is set to "false".
TEST_P(OverlayJavaScriptDialogPresenterActuationTest,
       NotSuppressedWhenParamDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kActorSuppressDialogs, {{kActorSuppressDialogsJsDialogsParam, "false"}});
  base::HistogramTester histogram_tester;
  SetActorControlState(actor::ActorControlState::kActorControlled);

  RunUnsuppressedDialogAndExpectQueued();

  histogram_tester.ExpectTotalCount(kActorDialogSuppressedHistogram, 0);
}

// Tests that dialogs are not suppressed and do not record actor dialog UMA when
// the tab is not being actuated.
TEST_P(OverlayJavaScriptDialogPresenterActuationTest,
       NotSuppressedWhenNotActuating) {
  base::HistogramTester histogram_tester;
  ActorTabHelper::CreateForWebState(&web_state_);

  RunUnsuppressedDialogAndExpectQueued();

  histogram_tester.ExpectTotalCount(kActorDialogSuppressedHistogram, 0);
}

INSTANTIATE_TEST_SUITE_P(,
                         OverlayJavaScriptDialogPresenterActuationTest,
                         testing::Values(JavaScriptDialogType::kAlert,
                                         JavaScriptDialogType::kConfirm,
                                         JavaScriptDialogType::kPrompt),
                         &JavaScriptDialogTypeToString);

}  // namespace
