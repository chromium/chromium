// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/autofill_ai/coordinator/ambient_autofill_notice_mediator.h"

#import <string_view>

#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "components/autofill/ios/browser/test_autofill_client_ios.h"
#import "components/personal_context/core/personal_context_prefs.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/autofill_commands.h"
#import "ios/chrome/browser/web/model/chrome_web_client.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

// The UMA histogram to log Ambient Autofill notice interactions.
constexpr std::string_view kNoticeInteractionsHistogram =
    "PersonalContext.AmbientAutofill.NoticeInteractions";

}  // namespace

class AmbientAutofillNoticeMediatorTest : public PlatformTest {
 protected:
  AmbientAutofillNoticeMediatorTest()
      : web_client_(std::make_unique<ChromeWebClient>()) {
    profile_ = TestProfileIOS::Builder().Build();
    web::WebState::CreateParams params(profile_.get());
    web_state_ = web::WebState::Create(params);
  }

  void SetUp() override {
    PlatformTest::SetUp();
    mock_autofill_commands_ = OCMProtocolMock(@protocol(AutofillCommands));

    autofill_client_ = std::make_unique<autofill::TestAutofillClientIOS>(
        web_state_.get(), nil);

    ActorTabHelper::CreateForWebState(web_state_.get());
    AutofillBottomSheetTabHelper::CreateForWebState(web_state_.get());
    tab_helper_ = AutofillBottomSheetTabHelper::FromWebState(web_state_.get());
  }

  web::WebTaskEnvironment task_environment_;
  web::ScopedTestingWebClient web_client_;
  std::unique_ptr<TestProfileIOS> profile_;
  id mock_autofill_commands_;
  std::unique_ptr<autofill::TestAutofillClientIOS> autofill_client_;
  std::unique_ptr<web::WebState> web_state_;
  raw_ptr<AutofillBottomSheetTabHelper> tab_helper_;
};

// Tests that acknowledging the notice triggers element refocus and dismisses
// the bottom sheet.
TEST_F(AmbientAutofillNoticeMediatorTest,
       AcknowledgeNoticeRefocusesAndDismisses) {
  base::HistogramTester histogram_tester;
  autofill::FormActivityParams params;
  params.frame_id = "frame123";

  AmbientAutofillNoticeMediator* mediator =
      [[AmbientAutofillNoticeMediator alloc]
          initWithWebState:web_state_->GetWeakPtr()
                    params:params
           autofillHandler:mock_autofill_commands_];

  OCMExpect([mock_autofill_commands_ dismissAmbientAutofillNotice]);

  [mediator didAcknowledgeNotice];

  EXPECT_OCMOCK_VERIFY(mock_autofill_commands_);
  histogram_tester.ExpectTotalCount(kNoticeInteractionsHistogram, 2);
  histogram_tester.ExpectBucketCount(kNoticeInteractionsHistogram, 0, 1);
  histogram_tester.ExpectBucketCount(kNoticeInteractionsHistogram, 1, 1);
}

// Tests that tapping the settings option dismisses the notice bottom sheet.
TEST_F(AmbientAutofillNoticeMediatorTest, TapSettingsDismisses) {
  base::HistogramTester histogram_tester;
  autofill::FormActivityParams params;

  AmbientAutofillNoticeMediator* mediator =
      [[AmbientAutofillNoticeMediator alloc]
          initWithWebState:web_state_->GetWeakPtr()
                    params:params
           autofillHandler:mock_autofill_commands_];

  OCMExpect([mock_autofill_commands_ dismissAmbientAutofillNotice]);

  [mediator didTapSettings];

  EXPECT_OCMOCK_VERIFY(mock_autofill_commands_);
  histogram_tester.ExpectTotalCount(kNoticeInteractionsHistogram, 2);
  histogram_tester.ExpectBucketCount(kNoticeInteractionsHistogram, 0, 1);
  histogram_tester.ExpectBucketCount(kNoticeInteractionsHistogram, 3, 1);
}

// Tests that swiping down to dismiss the notice sheet manual action dismisses
// it.
TEST_F(AmbientAutofillNoticeMediatorTest, SwipeDownDismisses) {
  base::HistogramTester histogram_tester;
  autofill::FormActivityParams params;

  AmbientAutofillNoticeMediator* mediator =
      [[AmbientAutofillNoticeMediator alloc]
          initWithWebState:web_state_->GetWeakPtr()
                    params:params
           autofillHandler:mock_autofill_commands_];

  OCMExpect([mock_autofill_commands_ dismissAmbientAutofillNotice]);

  [mediator didDismissNotice];

  EXPECT_OCMOCK_VERIFY(mock_autofill_commands_);
  histogram_tester.ExpectTotalCount(kNoticeInteractionsHistogram, 2);
  histogram_tester.ExpectBucketCount(kNoticeInteractionsHistogram, 0, 1);
  histogram_tester.ExpectBucketCount(kNoticeInteractionsHistogram, 2, 1);
}

// Tests that markNoticeShown marks the Personal Context notice in Ambient
// Autofill as acknowledged.
TEST_F(AmbientAutofillNoticeMediatorTest, MarkNoticeShownAcknowledgesNotice) {
  base::HistogramTester histogram_tester;
  autofill::FormActivityParams params;

  AmbientAutofillNoticeMediator* mediator =
      [[AmbientAutofillNoticeMediator alloc]
          initWithWebState:web_state_->GetWeakPtr()
                    params:params
           autofillHandler:mock_autofill_commands_];

  PrefService* prefs = autofill_client_->GetPrefs();
  EXPECT_TRUE(prefs->GetBoolean(
      personal_context::prefs::
          kPersonalContextAmbientAutofillNoticeShouldBeShown));

  [mediator markNoticeShown];

  EXPECT_FALSE(prefs->GetBoolean(
      personal_context::prefs::
          kPersonalContextAmbientAutofillNoticeShouldBeShown));
  histogram_tester.ExpectTotalCount(kNoticeInteractionsHistogram, 1);
  histogram_tester.ExpectBucketCount(kNoticeInteractionsHistogram, 0, 1);
}
