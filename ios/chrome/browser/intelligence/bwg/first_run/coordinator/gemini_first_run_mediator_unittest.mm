// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/first_run/coordinator/gemini_first_run_mediator.h"

#import <Foundation/Foundation.h>

#import <memory>

#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/intelligence/bwg/first_run/coordinator/gemini_first_run_mediator_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/first_run/ui/gemini_first_run_step.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/model/fake_gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_variations_service.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

class GeminiFirstRunMediatorTest : public PlatformTest {
 public:
  void SetUp() override {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<
                testing::NiceMock<feature_engagement::test::MockTracker>>));
    builder.AddTestingFactory(
        OptimizationGuideServiceFactory::GetInstance(),
        OptimizationGuideServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        GeminiServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<FakeGeminiService>));

    profile_ = std::move(builder).Build();

    mock_delegate_ = OCMProtocolMock(@protocol(GeminiFirstRunMediatorDelegate));
    mock_scene_handler_ = OCMProtocolMock(@protocol(SceneCommands));

    SetUpMediatorForFirstRunType(GeminiFirstRunType::kNewUser);
  }

  void TearDown() override {
    [mediator_ disconnect];
    mediator_ = nil;
    mock_delegate_ = nil;
    mock_scene_handler_ = nil;
    profile_.reset();
    PlatformTest::TearDown();
  }

  // Disconnects any existing `mediator_` and creates a new one for
  // `first_run_type` using the default entry point and completion block.
  void SetUpMediatorForFirstRunType(GeminiFirstRunType first_run_type) {
    [mediator_ disconnect];
    completion_called_ = NO;
    completion_success_ = NO;
    mediator_ = CreateMediator(
        gemini::EntryPoint::OverflowMenu,
        ^(BOOL success) {
          completion_called_ = YES;
          completion_success_ = success;
        },
        first_run_type);
  }

  // Expects `mock_delegate_` to receive
  // `geminiFirstRunMediator:dismissFirstRunUIWithConsent:completion:` with
  // `expected_consented` and immediately invokes the completion block with
  // `result`.
  void ExpectDismissConsentUI(bool expected_consented, bool result) {
    __block void (^captured_completion)(BOOL) = nil;
    OCMExpect(
        [mock_delegate_
                  geminiFirstRunMediator:mediator_
            dismissFirstRunUIWithConsent:expected_consented
                              completion:[OCMArg checkWithBlock:^BOOL(
                                                     void (^completion)(BOOL)) {
                                captured_completion = completion;
                                return YES;
                              }]])
        .andDo(^(NSInvocation* invocation) {
          if (captured_completion) {
            captured_completion(result);
          }
        });
  }

  GeminiFirstRunMediator* CreateMediator(
      gemini::EntryPoint entry_point,
      void (^completion)(BOOL success),
      GeminiFirstRunType first_run_type = GeminiFirstRunType::kNewUser) {
    PrefService* prefs = profile_->GetPrefs();
    feature_engagement::Tracker* tracker =
        feature_engagement::TrackerFactory::GetForProfile(profile_.get());

    GeminiFirstRunMediator* mediator = [[GeminiFirstRunMediator alloc]
          initWithPrefService:prefs
           baseViewController:nil
                geminiService:GeminiServiceFactory::GetForProfile(
                                  profile_.get())
        authenticationService:AuthenticationServiceFactory::GetForProfile(
                                  profile_.get())
                      tracker:tracker
            variationsService:scoped_variations_service_.Get()
                   entryPoint:entry_point
                 firstRunType:first_run_type
            completionHandler:completion];
    mediator.delegate = mock_delegate_;
    mediator.sceneHandler = mock_scene_handler_;
    return mediator;
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  IOSChromeScopedTestingVariationsService scoped_variations_service_;
  std::unique_ptr<TestProfileIOS> profile_;
  GeminiFirstRunMediator* mediator_ = nil;
  id mock_delegate_ = nil;
  id mock_scene_handler_ = nil;
  BOOL completion_called_ = NO;
  BOOL completion_success_ = NO;
};

// Tests steps and branding header for Live.
TEST_F(GeminiFirstRunMediatorTest, FirstRunConfiguration_Live) {
  EXPECT_THAT([mediator_ stepsForFirstRunType:GeminiFirstRunType::kLive],
              testing::ElementsAre(GeminiFirstRunStepIdentifier::kConsent));
  EXPECT_FALSE([mediator_
      shouldShowBrandingHeaderForFirstRunType:GeminiFirstRunType::kLive]);
}

// Tests steps and branding header for Actor.
TEST_F(GeminiFirstRunMediatorTest, FirstRunConfiguration_Actor) {
  EXPECT_THAT([mediator_ stepsForFirstRunType:GeminiFirstRunType::kActor],
              testing::ElementsAre(GeminiFirstRunStepIdentifier::kConsent));
  EXPECT_FALSE([mediator_
      shouldShowBrandingHeaderForFirstRunType:GeminiFirstRunType::kActor]);
}

// Tests steps and branding header for NewUser.
TEST_F(GeminiFirstRunMediatorTest, FirstRunConfiguration_Lightweight) {
  EXPECT_THAT([mediator_ stepsForFirstRunType:GeminiFirstRunType::kNewUser],
              testing::ElementsAre(GeminiFirstRunStepIdentifier::kLightweight));
  EXPECT_TRUE([mediator_
      shouldShowBrandingHeaderForFirstRunType:GeminiFirstRunType::kNewUser]);
}

// Tests that accepting consent for Live Gemini updates both the Live consent
// pref and the Chrome-level Live microphone setting, notifies the delegate,
// and calls the completion block with success.
TEST_F(GeminiFirstRunMediatorTest, TestDidAcceptConsent_Live) {
  SetUpMediatorForFirstRunType(GeminiFirstRunType::kLive);
  base::HistogramTester histogram_tester;
  PrefService* prefs = profile_->GetPrefs();
  EXPECT_FALSE(prefs->GetBoolean(prefs::kIOSGeminiLiveConsent));
  EXPECT_TRUE(prefs->GetBoolean(prefs::kIOSGeminiLiveMicrophoneSetting));

  ExpectDismissConsentUI(/*expected_consented=*/true, /*result=*/true);

  [mediator_ didAcceptConsent];

  EXPECT_TRUE(prefs->GetBoolean(prefs::kIOSGeminiLiveConsent));
  EXPECT_TRUE(prefs->GetBoolean(prefs::kIOSGeminiLiveMicrophoneSetting));
  EXPECT_TRUE(completion_called_);
  EXPECT_TRUE(completion_success_);
  histogram_tester.ExpectTotalCount(kFirstRunConsentActionHistogram, 0);
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that when the delegate overrides a consented Live FRE dismissal with
// NO (e.g., microphone permission denied), the completion block is called with
// NO.
TEST_F(GeminiFirstRunMediatorTest,
       TestDidAcceptConsent_Live_OverriddenToFailure) {
  SetUpMediatorForFirstRunType(GeminiFirstRunType::kLive);
  ExpectDismissConsentUI(/*expected_consented=*/true, /*result=*/false);

  [mediator_ didAcceptConsent];

  EXPECT_TRUE(completion_called_);
  EXPECT_FALSE(completion_success_);
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that accepting consent for a new user records metrics, sets the
// consent pref, and calls completion with YES.
TEST_F(GeminiFirstRunMediatorTest, TestDidAcceptConsent_NewUser) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  [mediator_ didAcceptConsent];

  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(prefs::kIOSBwgConsent));
  EXPECT_TRUE(completion_called_);
  EXPECT_TRUE(completion_success_);
  histogram_tester.ExpectUniqueSample(
      kFirstRunConsentActionHistogram,
      static_cast<int>(IOSGeminiFirstRunAction::kAccept), 1);
  histogram_tester.ExpectUniqueSample(kFirstRunConsentActionAcceptHistogram,
                                      gemini::EntryPoint::OverflowMenu, 1);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount("MobileGeminiFREConsentAccept"));
}

// Tests that declining consent for a new user records metrics, leaves the
// consent pref false, and calls completion with NO.
TEST_F(GeminiFirstRunMediatorTest, TestDidDeclineConsent_NewUser) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  [mediator_ didDeclineConsent];

  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(prefs::kIOSBwgConsent));
  EXPECT_TRUE(completion_called_);
  EXPECT_FALSE(completion_success_);
  histogram_tester.ExpectUniqueSample(
      kFirstRunConsentActionHistogram,
      static_cast<int>(IOSGeminiFirstRunAction::kDismiss), 1);
  histogram_tester.ExpectUniqueSample(kFirstRunConsentActionDismissHistogram,
                                      gemini::EntryPoint::OverflowMenu, 1);
  EXPECT_EQ(1,
            user_action_tester.GetActionCount("MobileGeminiFREConsentDismiss"));
}

// Tests that accepting consent for Actor Gemini updates the Actor consent
// pref, notifies the delegate, and calls the completion block with success.
TEST_F(GeminiFirstRunMediatorTest, TestDidAcceptConsent_Actor) {
  SetUpMediatorForFirstRunType(GeminiFirstRunType::kActor);
  base::HistogramTester histogram_tester;
  PrefService* prefs = profile_->GetPrefs();
  ASSERT_FALSE(prefs->GetBoolean(prefs::kIOSGeminiActorConsent));

  ExpectDismissConsentUI(/*expected_consented=*/true, /*result=*/true);

  [mediator_ didAcceptConsent];

  EXPECT_TRUE(prefs->GetBoolean(prefs::kIOSGeminiActorConsent));
  EXPECT_TRUE(completion_called_);
  EXPECT_TRUE(completion_success_);
  histogram_tester.ExpectUniqueSample(kActorFirstRunConsentActionHistogram,
                                      IOSGeminiFirstRunAction::kAccept, 1);
  histogram_tester.ExpectTotalCount(kFirstRunConsentActionHistogram, 0);
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that declining consent for Actor leaves the Actor consent pref false,
// dismisses consent UI, and calls completion with NO.
TEST_F(GeminiFirstRunMediatorTest, TestDidDeclineConsent_Actor) {
  SetUpMediatorForFirstRunType(GeminiFirstRunType::kActor);
  base::HistogramTester histogram_tester;
  PrefService* prefs = profile_->GetPrefs();
  ASSERT_FALSE(prefs->GetBoolean(prefs::kIOSGeminiActorConsent));

  ExpectDismissConsentUI(/*expected_consented=*/false, /*result=*/false);

  [mediator_ didDeclineConsent];

  EXPECT_FALSE(prefs->GetBoolean(prefs::kIOSGeminiActorConsent));
  EXPECT_TRUE(completion_called_);
  EXPECT_FALSE(completion_success_);
  histogram_tester.ExpectUniqueSample(kActorFirstRunConsentActionHistogram,
                                      IOSGeminiFirstRunAction::kDismiss, 1);
  histogram_tester.ExpectTotalCount(kFirstRunConsentActionHistogram, 0);
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that declining consent for Live dismisses consent UI and calls
// completion with NO.
TEST_F(GeminiFirstRunMediatorTest, TestDidDeclineConsent_Live) {
  SetUpMediatorForFirstRunType(GeminiFirstRunType::kLive);
  base::HistogramTester histogram_tester;

  ExpectDismissConsentUI(/*expected_consented=*/false, /*result=*/false);
  [mediator_ didDeclineConsent];
  EXPECT_TRUE(completion_called_);
  EXPECT_FALSE(completion_success_);
  histogram_tester.ExpectTotalCount(kFirstRunConsentActionHistogram, 0);
  histogram_tester.ExpectTotalCount(kActorFirstRunConsentActionHistogram, 0);
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that didTapConsentLinkWithAction: dismisses the flow and opens a URL
// for a valid action, and does nothing for an unknown action.
TEST_F(GeminiFirstRunMediatorTest, TestDidTapConsentLinkWithAction) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  OCMExpect([mock_delegate_ dismissGeminiFlowForLinkClick]);
  OCMExpect([mock_scene_handler_ openURLInNewTab:[OCMArg isNotNil]]);
  [mediator_ didTapConsentLinkWithAction:kGeminiFirstFootnoteLinkAction];
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
  histogram_tester.ExpectUniqueSample(kFirstRunConsentActionHistogram,
                                      IOSGeminiFirstRunAction::kLinkClick, 1);
  histogram_tester.ExpectUniqueSample(kFirstRunConsentActionLinkClickHistogram,
                                      gemini::EntryPoint::OverflowMenu, 1);
  EXPECT_EQ(
      1, user_action_tester.GetActionCount("MobileGeminiFREConsentLinkClick"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "MobileGeminiLiveFREConsentLinkClick"));

  // Verify unknown action does not dismiss the flow or open a new tab.
  OCMReject([mock_delegate_ dismissGeminiFlowForLinkClick]);
  OCMReject([mock_scene_handler_ openURLInNewTab:[OCMArg any]]);
  [mediator_ didTapConsentLinkWithAction:@"unknownAction"];
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
}

// Tests that didTapConsentLinkWithAction: for Live FRE links records the Live
// link click action and does not record the standard FRE consent action.
TEST_F(GeminiFirstRunMediatorTest, TestDidTapLiveConsentLinkWithAction) {
  SetUpMediatorForFirstRunType(GeminiFirstRunType::kLive);
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  OCMExpect([mock_delegate_ dismissGeminiFlowForLinkClick]);
  OCMExpect([mock_scene_handler_ openURLInNewTab:[OCMArg isNotNil]]);
  [mediator_ didTapConsentLinkWithAction:kGeminiLivePrivacyNoticeLinkAction];
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
  histogram_tester.ExpectTotalCount(kFirstRunConsentActionHistogram, 0);
  histogram_tester.ExpectTotalCount(kFirstRunConsentActionLinkClickHistogram,
                                    0);
  EXPECT_EQ(
      0, user_action_tester.GetActionCount("MobileGeminiFREConsentLinkClick"));
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "MobileGeminiLiveFREConsentLinkClick"));
}

// Tests that didTapConsentLinkWithAction: for Actor FRE links dismisses the
// flow, opens the expected URLs in a new tab, and does not record the standard
// or Live FRE link click metrics.
TEST_F(GeminiFirstRunMediatorTest, TestDidTapActorConsentLinkWithAction) {
  SetUpMediatorForFirstRunType(GeminiFirstRunType::kActor);
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  OCMExpect([mock_delegate_ dismissGeminiFlowForLinkClick]);
  OCMExpect([mock_scene_handler_
      openURLInNewTab:[OCMArg checkWithBlock:^BOOL(OpenNewTabCommand* command) {
        return command.URL == GURL(kActorSafelyLinkURL);
      }]]);
  [mediator_ didTapConsentLinkWithAction:kGeminiActorSafelyLinkAction];
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);

  OCMExpect([mock_delegate_ dismissGeminiFlowForLinkClick]);
  OCMExpect([mock_scene_handler_
      openURLInNewTab:[OCMArg checkWithBlock:^BOOL(OpenNewTabCommand* command) {
        return command.URL == GURL(kActorUnexpectedResultsLinkURL);
      }]]);
  [mediator_
      didTapConsentLinkWithAction:kGeminiActorUnexpectedResultsLinkAction];
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);

  histogram_tester.ExpectUniqueSample(kActorFirstRunConsentActionHistogram,
                                      IOSGeminiFirstRunAction::kLinkClick, 2);
  histogram_tester.ExpectTotalCount(kFirstRunConsentActionHistogram, 0);
  EXPECT_EQ(
      0, user_action_tester.GetActionCount("MobileGeminiFREConsentLinkClick"));
  EXPECT_EQ(0, user_action_tester.GetActionCount(
                   "MobileGeminiLiveFREConsentLinkClick"));
}

// Tests that consent actions record the contextual cue entry point in the
// per-action histograms.
TEST_F(GeminiFirstRunMediatorTest,
       TestConsentActionsRecordContextualCueEntryPointBreakdown) {
  base::HistogramTester histogram_tester;

  GeminiFirstRunMediator* infobar_mediator =
      CreateMediator(gemini::EntryPoint::ContextualCueInfobar, nil);
  [infobar_mediator didAcceptConsent];
  [infobar_mediator disconnect];

  GeminiFirstRunMediator* chip_mediator =
      CreateMediator(gemini::EntryPoint::ContextualCueChip, nil);
  [chip_mediator didDeclineConsent];
  [chip_mediator disconnect];

  GeminiFirstRunMediator* edit_prompt_mediator =
      CreateMediator(gemini::EntryPoint::ContextualCueEditPrompt, nil);
  OCMExpect([mock_delegate_ dismissGeminiFlowForLinkClick]);
  OCMExpect([mock_scene_handler_ openURLInNewTab:[OCMArg isNotNil]]);
  [edit_prompt_mediator
      didTapConsentLinkWithAction:kGeminiFirstFootnoteLinkAction];
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
  [edit_prompt_mediator disconnect];

  histogram_tester.ExpectUniqueSample(kFirstRunConsentActionAcceptHistogram,
                                      gemini::EntryPoint::ContextualCueInfobar,
                                      1);
  histogram_tester.ExpectUniqueSample(kFirstRunConsentActionDismissHistogram,
                                      gemini::EntryPoint::ContextualCueChip, 1);
  histogram_tester.ExpectUniqueSample(
      kFirstRunConsentActionLinkClickHistogram,
      gemini::EntryPoint::ContextualCueEditPrompt, 1);
  histogram_tester.ExpectBucketCount(kFirstRunConsentActionHistogram,
                                     IOSGeminiFirstRunAction::kAccept, 1);
  histogram_tester.ExpectBucketCount(kFirstRunConsentActionHistogram,
                                     IOSGeminiFirstRunAction::kDismiss, 1);
  histogram_tester.ExpectBucketCount(kFirstRunConsentActionHistogram,
                                     IOSGeminiFirstRunAction::kLinkClick, 1);
  histogram_tester.ExpectTotalCount(kFirstRunConsentActionHistogram, 3);
}
