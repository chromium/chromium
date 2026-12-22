// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/autofill_ai/coordinator/ambient_autofill_notice_mediator.h"

#import <string_view>

#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "components/autofill/ios/browser/test_autofill_client_ios.h"
#import "components/personal_context/core/personal_context_prefs.h"
#import "components/pref_registry/pref_registry_syncable.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/autofill_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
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
    mock_autofill_handler_ = OCMStrictProtocolMock(@protocol(AutofillCommands));
    mock_settings_handler_ = OCMStrictProtocolMock(@protocol(SettingsCommands));

    autofill_client_ = std::make_unique<autofill::TestAutofillClientIOS>(
        web_state_.get(), nil);
    autofill_client_->GetPrefs()->registry()->RegisterBooleanPref(
        prefs::kAmbientAutofillNoticeExplicitlyAcknowledged, false);

    ActorTabHelper::CreateForWebState(web_state_.get());
    AutofillBottomSheetTabHelper::CreateForWebState(web_state_.get());
    tab_helper_ = AutofillBottomSheetTabHelper::FromWebState(web_state_.get());

    ASSERT_TRUE(NoticeShouldBeShown());
    ASSERT_EQ(NoticeImpressionCount(), 0);
  }

  AmbientAutofillNoticeMediator* CreateMediator(
      const autofill::FormActivityParams& params = {}) {
    return [[AmbientAutofillNoticeMediator alloc]
        initWithWebState:web_state_->GetWeakPtr()
                  params:params
         autofillHandler:mock_autofill_handler_
         settingsHandler:mock_settings_handler_];
  }

  bool NoticeShouldBeShown() const {
    return autofill_client_->GetPrefs()->GetBoolean(
        personal_context::prefs::
            kPersonalContextAmbientAutofillNoticeShouldBeShown);
  }

  int NoticeImpressionCount() const {
    return autofill_client_->GetPrefs()->GetInteger(
        personal_context::prefs::
            kPersonalContextAmbientAutofillNoticeImpressionCount);
  }

  bool NoticeExplicitlyAcknowledged() const {
    return autofill_client_->GetPrefs()->GetBoolean(
        prefs::kAmbientAutofillNoticeExplicitlyAcknowledged);
  }

  web::WebTaskEnvironment task_environment_;
  web::ScopedTestingWebClient web_client_;
  std::unique_ptr<TestProfileIOS> profile_;
  id mock_autofill_handler_;
  id mock_settings_handler_;
  std::unique_ptr<autofill::TestAutofillClientIOS> autofill_client_;
  std::unique_ptr<web::WebState> web_state_;
  raw_ptr<AutofillBottomSheetTabHelper> tab_helper_;
};

// Tests that initializing the mediator has no side effects and
// `recordNoticeShown` logs `kShown` and increments the impression count.
TEST_F(AmbientAutofillNoticeMediatorTest, RecordNoticeShownIncrementsCount) {
  base::HistogramTester histogram_tester;

  AmbientAutofillNoticeMediator* mediator = CreateMediator();
  EXPECT_EQ(NoticeImpressionCount(), 0);
  histogram_tester.ExpectTotalCount(kNoticeInteractionsHistogram, 0);

  [mediator recordNoticeShown];
  EXPECT_EQ(NoticeImpressionCount(), 1);
  histogram_tester.ExpectUniqueSample(kNoticeInteractionsHistogram, 0, 1);

  [mediator recordNoticeShown];
  EXPECT_EQ(NoticeImpressionCount(), 2);
  histogram_tester.ExpectUniqueSample(kNoticeInteractionsHistogram, 0, 2);
}

// Tests that acknowledging the notice marks it acknowledged, triggers element
// refocus, and dismisses the bottom sheet.
TEST_F(AmbientAutofillNoticeMediatorTest,
       AcknowledgeNoticeRefocusesAndDismisses) {
  base::HistogramTester histogram_tester;
  autofill::FormActivityParams params;
  params.frame_id = "frame123";

  AmbientAutofillNoticeMediator* mediator = CreateMediator(params);
  [mediator recordNoticeShown];
  EXPECT_EQ(NoticeImpressionCount(), 1);

  OCMExpect([mock_autofill_handler_ dismissAmbientAutofillNotice]);

  [mediator didAcknowledgeNotice];

  EXPECT_OCMOCK_VERIFY(mock_autofill_handler_);
  EXPECT_FALSE(NoticeShouldBeShown());
  EXPECT_EQ(NoticeImpressionCount(), 0);
  EXPECT_TRUE(NoticeExplicitlyAcknowledged());
  histogram_tester.ExpectTotalCount(kNoticeInteractionsHistogram, 2);
  histogram_tester.ExpectBucketCount(kNoticeInteractionsHistogram, 0, 1);
  histogram_tester.ExpectBucketCount(kNoticeInteractionsHistogram, 1, 1);
}

// Tests that tapping the settings option marks the notice acknowledged and
// opens the Suggestions from Gemini settings page.
TEST_F(AmbientAutofillNoticeMediatorTest, TapSettingsOpensSettings) {
  base::HistogramTester histogram_tester;

  AmbientAutofillNoticeMediator* mediator = CreateMediator();
  [mediator recordNoticeShown];
  EXPECT_EQ(NoticeImpressionCount(), 1);

  OCMExpect([mock_settings_handler_ showSuggestionsFromGemini]);

  [mediator didTapSettings];

  EXPECT_OCMOCK_VERIFY(mock_settings_handler_);
  EXPECT_FALSE(NoticeShouldBeShown());
  EXPECT_EQ(NoticeImpressionCount(), 0);
  EXPECT_TRUE(NoticeExplicitlyAcknowledged());
  histogram_tester.ExpectTotalCount(kNoticeInteractionsHistogram, 2);
  histogram_tester.ExpectBucketCount(kNoticeInteractionsHistogram, 0, 1);
  histogram_tester.ExpectBucketCount(kNoticeInteractionsHistogram, 3, 1);
}

// Tests that swiping down to dismiss the notice sheet dismisses it without
// marking the notice as acknowledged.
TEST_F(AmbientAutofillNoticeMediatorTest,
       SwipeDownDismissesWithoutAcknowledging) {
  base::HistogramTester histogram_tester;

  AmbientAutofillNoticeMediator* mediator = CreateMediator();
  [mediator recordNoticeShown];
  EXPECT_EQ(NoticeImpressionCount(), 1);

  OCMExpect([mock_autofill_handler_ dismissAmbientAutofillNotice]);

  [mediator didDismissNotice];

  EXPECT_OCMOCK_VERIFY(mock_autofill_handler_);
  EXPECT_TRUE(NoticeShouldBeShown());
  EXPECT_EQ(NoticeImpressionCount(), 1);
  EXPECT_FALSE(NoticeExplicitlyAcknowledged());
  histogram_tester.ExpectTotalCount(kNoticeInteractionsHistogram, 2);
  histogram_tester.ExpectBucketCount(kNoticeInteractionsHistogram, 0, 1);
  histogram_tester.ExpectBucketCount(kNoticeInteractionsHistogram, 2, 1);
}

// Tests that `kAmbientAutofillNoticeExplicitlyAcknowledged` is registered in
// profile prefs with default false and `CLEAR_ON_SIGNOUT`.
TEST_F(AmbientAutofillNoticeMediatorTest,
       ExplicitAckPrefRegisteredWithClearOnSignout) {
  PrefService* profile_prefs = profile_->GetPrefs();
  EXPECT_FALSE(profile_prefs->GetBoolean(
      prefs::kAmbientAutofillNoticeExplicitlyAcknowledged));

  profile_prefs->SetBoolean(prefs::kAmbientAutofillNoticeExplicitlyAcknowledged,
                            true);
  profile_prefs->ClearPrefsWithRegistrationFlag(
      user_prefs::PrefRegistrySyncable::CLEAR_ON_SIGNOUT);

  EXPECT_FALSE(profile_prefs->HasPrefPath(
      prefs::kAmbientAutofillNoticeExplicitlyAcknowledged));
}
