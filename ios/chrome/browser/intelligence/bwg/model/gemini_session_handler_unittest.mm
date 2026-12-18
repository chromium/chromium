// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_session_handler.h"

#import <vector>

#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_chat_message_data_types.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_chat_message_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_snackbar_data_types.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_view_state_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message_action.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace ios::provider {
void SetMockFeatureModeDisabledByQuota(bool disabled);
void SetMockRefillDateForFeatureMode(NSDate* date);
}  // namespace ios::provider

namespace {
const base::TimeDelta kTestSessionDuration = base::Seconds(5);
const base::TimeDelta kTestResponseLatency = base::Milliseconds(500);
NSString* const kTestServerID = @"server_id";
}  // namespace

class GeminiSessionHandlerTest : public PlatformTest {
 protected:
  explicit GeminiSessionHandlerTest(
      const std::vector<base::test::FeatureRef>& enabled_features = {},
      const std::vector<base::test::FeatureRef>& disabled_features = {})
      : scoped_feature_list_(enabled_features, disabled_features) {}

  void SetUp() override {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        OptimizationGuideServiceFactory::GetInstance(),
        OptimizationGuideServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<feature_engagement::test::MockTracker>));
    profile_ = std::move(builder).Build();
    mock_tracker_ = static_cast<feature_engagement::test::MockTracker*>(
        feature_engagement::TrackerFactory::GetForProfile(profile_.get()));

    browser_ = std::make_unique<TestBrowser>(profile_.get());
    web_state_list_ = browser_->GetWebStateList();
    session_handler_ = [[GeminiSessionHandler alloc]
        initWithWebStateList:web_state_list_
                     tracker:mock_tracker_
                 prefService:profile_->GetPrefs()];
    optimization_guide_service_ =
        OptimizationGuideServiceFactory::GetForProfile(profile_.get());

    // Set up mock handlers.
    mock_gemini_handler_ = OCMProtocolMock(@protocol(GeminiCommands));
    mock_settings_handler_ = OCMProtocolMock(@protocol(SettingsCommands));
    mock_snackbar_handler_ = OCMProtocolMock(@protocol(SnackbarCommands));
    session_handler_.geminiHandler = mock_gemini_handler_;
    session_handler_.settingsHandler = mock_settings_handler_;
    session_handler_.snackbarHandler = mock_snackbar_handler_;

    AddWebState();
  }

  void TearDown() override {
    [mock_gemini_handler_ stopMocking];
    [mock_settings_handler_ stopMocking];
    [mock_snackbar_handler_ stopMocking];
    ios::provider::SetMockFeatureModeDisabledByQuota(false);
    ios::provider::SetMockRefillDateForFeatureMode(nil);
    PlatformTest::TearDown();
  }

  void AddWebState() {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(profile_.get());
    GeminiTabHelper::CreateForWebState(web_state.get());
    web_state_list_->InsertWebState(std::move(web_state),
                                    WebStateList::InsertionParams::Automatic());
  }

  NSString* GetClientID(int index = 0) {
    return
        [NSString stringWithFormat:@"%d", web_state_list_->GetWebStateAt(index)
                                              ->GetUniqueIdentifier()
                                              .identifier()];
  }

  // Declared before `task_environment_` so feature state stays fixed across
  // fixture setup and teardown.
  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<feature_engagement::test::MockTracker> mock_tracker_;
  std::unique_ptr<Browser> browser_;
  raw_ptr<WebStateList> web_state_list_;
  base::HistogramTester histogram_tester_;
  base::UserActionTester user_action_tester_;
  GeminiSessionHandler* session_handler_;
  raw_ptr<OptimizationGuideService> optimization_guide_service_;
  id mock_gemini_handler_;
  id mock_settings_handler_;
  id mock_snackbar_handler_;
};

// Tests that UIDidDisappearWithClientID records the session duration.
TEST_F(GeminiSessionHandlerTest, TestSessionDurationRecorded) {
  NSString* client_id = GetClientID();

  [session_handler_ UIDidAppearWithClientID:client_id serverID:kTestServerID];
  task_environment_.FastForwardBy(kTestSessionDuration);
  [session_handler_ UIDidDisappearWithClientID:client_id
                                      serverID:kTestServerID];

  histogram_tester_.ExpectTotalCount(kGeminiSessionTimeHistogram, 1);
  histogram_tester_.ExpectTimeBucketCount(kGeminiSessionTimeHistogram,
                                          kTestSessionDuration, 1);
  EXPECT_EQ(1, user_action_tester_.GetActionCount("MobileGeminiSessionOpened"));
}

// Tests that responseReceivedWithClientID records response latency.
TEST_F(GeminiSessionHandlerTest, TestResponseLatencyRecorded) {
  NSString* client_id = GetClientID();

  [session_handler_ UIDidAppearWithClientID:client_id serverID:kTestServerID];
  [session_handler_ didSendQueryWithInputType:gemini::InputType::kText
                     isNanoBananaToolSelected:NO
                          imagesAttachedCount:0
                               longPressImage:NO
                          pageContextAttached:NO];
  task_environment_.FastForwardBy(kTestResponseLatency);
  [session_handler_ responseReceivedWithClientID:client_id
                                        serverID:kTestServerID
                        isNanoBananaToolSelected:NO
                                isImageGenerated:NO];

  histogram_tester_.ExpectTotalCount(kResponseLatencyWithoutContextHistogram,
                                     1);
  histogram_tester_.ExpectTimeBucketCount(
      kResponseLatencyWithoutContextHistogram, kTestResponseLatency, 1);
}

// Tests that didSendQueryWithInputType records the correct metrics.
TEST_F(GeminiSessionHandlerTest, TestQueryMetricsRecorded) {
  [session_handler_ didSendQueryWithInputType:gemini::InputType::kText
                     isNanoBananaToolSelected:NO
                          imagesAttachedCount:0
                               longPressImage:NO
                          pageContextAttached:YES];

  histogram_tester_.ExpectUniqueSample(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kText, 1);
  histogram_tester_.ExpectUniqueSample(kPromptImageRemixEnabledHistogram, false,
                                       1);
  histogram_tester_.ExpectUniqueSample(kPromptImagesAttachedCountHistogram, 0,
                                       1);
  histogram_tester_.ExpectUniqueSample(kPromptLongPressImageIncludedHistogram,
                                       false, 1);
  histogram_tester_.ExpectUniqueSample(kPromptContextAttachmentHistogram, true,
                                       1);
  histogram_tester_.ExpectUniqueSample(kPromptChatContextAttachmentHistogram,
                                       true, 1);
  histogram_tester_.ExpectUniqueSample(kPromptTabsAttachedCountHistogram, 1, 1);
  EXPECT_EQ(1,
            user_action_tester_.GetActionCount("MobileGeminiChatPromptSent"));
}

// Tests that Nano Banana metrics are recorded correctly.
TEST_F(GeminiSessionHandlerTest, TestQueryMetricsRecorded_WithNanoBanana) {
  // Use a Nano Banana input type.
  [session_handler_
      didSendQueryWithInputType:gemini::InputType::
                                    kNanoBananaTurnThisPageIntoAComicStrip
       isNanoBananaToolSelected:YES
            imagesAttachedCount:1
                 longPressImage:YES
            pageContextAttached:NO];

  histogram_tester_.ExpectUniqueSample(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::
          kNanoBananaTurnThisPageIntoAComicStrip,
      1);

  // Check prompt metrics.
  histogram_tester_.ExpectUniqueSample(kPromptImageRemixEnabledHistogram, true,
                                       1);
  histogram_tester_.ExpectUniqueSample(kPromptImagesAttachedCountHistogram, 1,
                                       1);
  histogram_tester_.ExpectUniqueSample(kPromptLongPressImageIncludedHistogram,
                                       true, 1);
  histogram_tester_.ExpectUniqueSample(kPromptContextAttachmentHistogram, false,
                                       1);
  histogram_tester_.ExpectUniqueSample(kPromptChatContextAttachmentHistogram,
                                       false, 1);
  histogram_tester_.ExpectUniqueSample(kPromptTabsAttachedCountHistogram, 0, 1);
}

// Tests that generated image included in response is recorded.
TEST_F(GeminiSessionHandlerTest, TestResponseGeneratedImageRecorded) {
  NSString* client_id = GetClientID();
  [session_handler_ UIDidAppearWithClientID:client_id serverID:kTestServerID];
  [session_handler_ didSendQueryWithInputType:gemini::InputType::kText
                     isNanoBananaToolSelected:NO
                          imagesAttachedCount:0
                               longPressImage:NO
                          pageContextAttached:NO];

  [session_handler_ responseReceivedWithClientID:client_id
                                        serverID:kTestServerID
                        isNanoBananaToolSelected:NO
                                isImageGenerated:YES];

  histogram_tester_.ExpectUniqueSample(kResponseGeneratedImageIncluded, true,
                                       1);
}

// Tests that the first run flag is properly handled.
TEST_F(GeminiSessionHandlerTest, TestFirstRunFlag) {
  NSString* client_id = GetClientID();

  // Set first run flag.
  session_handler_.isFirstSession = YES;

  [session_handler_ UIDidAppearWithClientID:client_id serverID:kTestServerID];
  [session_handler_ didSendQueryWithInputType:gemini::InputType::kText
                     isNanoBananaToolSelected:NO
                          imagesAttachedCount:0
                               longPressImage:NO
                          pageContextAttached:NO];
  task_environment_.FastForwardBy(kTestSessionDuration);
  [session_handler_ UIDidDisappearWithClientID:client_id
                                      serverID:kTestServerID];

  // Session metrics should reflect first session.
  histogram_tester_.ExpectTotalCount(
      kGeminiSessionLengthFirstRunWithPromptHistogram, 1);
  histogram_tester_.ExpectTotalCount(kGeminiSessionTimeHistogram, 1);
}

// Tests handling unrealized web states.
TEST_F(GeminiSessionHandlerTest, TestUnrealizedWebStates) {
  // Add an unrealized web state.
  auto unrealized_web_state = std::make_unique<web::FakeWebState>();
  unrealized_web_state->SetBrowserState(profile_.get());
  unrealized_web_state->SetIsRealized(false);
  web_state_list_->InsertWebState(std::move(unrealized_web_state),
                                  WebStateList::InsertionParams::Automatic());

  // Add a realized web state.
  AddWebState();

  NSString* realized_client_id = GetClientID(2);

  [session_handler_ UIDidAppearWithClientID:realized_client_id
                                   serverID:kTestServerID];

  // The unrealized web state should not be affected.
  web::WebState* unrealized = web_state_list_->GetWebStateAt(1);
  EXPECT_FALSE(unrealized->IsRealized());
}

// Tests different input types for first prompt submission.
TEST_F(GeminiSessionHandlerTest, TestDifferentInputTypes) {
  // Test Summarize input type.
  GeminiSessionHandler* handler1 =
      [[GeminiSessionHandler alloc] initWithWebStateList:web_state_list_
                                                 tracker:mock_tracker_
                                             prefService:profile_->GetPrefs()];
  [handler1 didSendQueryWithInputType:gemini::InputType::kSummarize
             isNanoBananaToolSelected:NO
                  imagesAttachedCount:0
                       longPressImage:NO
                  pageContextAttached:NO];
  histogram_tester_.ExpectBucketCount(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kSummarize, 1);

  // Test CheckThisSite input type.
  GeminiSessionHandler* handler2 =
      [[GeminiSessionHandler alloc] initWithWebStateList:web_state_list_
                                                 tracker:mock_tracker_
                                             prefService:profile_->GetPrefs()];
  [handler2 didSendQueryWithInputType:gemini::InputType::kCheckThisSite
             isNanoBananaToolSelected:NO
                  imagesAttachedCount:0
                       longPressImage:NO
                  pageContextAttached:NO];
  histogram_tester_.ExpectBucketCount(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kCheckThisSite, 1);

  // Test FindRelatedSites input type.
  GeminiSessionHandler* handler3 =
      [[GeminiSessionHandler alloc] initWithWebStateList:web_state_list_
                                                 tracker:mock_tracker_
                                             prefService:profile_->GetPrefs()];
  [handler3 didSendQueryWithInputType:gemini::InputType::kFindRelatedSites
             isNanoBananaToolSelected:NO
                  imagesAttachedCount:0
                       longPressImage:NO
                  pageContextAttached:NO];
  histogram_tester_.ExpectBucketCount(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kFindRelatedSites, 1);

  // Test AskAboutPage input type.
  GeminiSessionHandler* handler4 =
      [[GeminiSessionHandler alloc] initWithWebStateList:web_state_list_
                                                 tracker:mock_tracker_
                                             prefService:profile_->GetPrefs()];
  [handler4 didSendQueryWithInputType:gemini::InputType::kAskAboutPage
             isNanoBananaToolSelected:NO
                  imagesAttachedCount:0
                       longPressImage:NO
                  pageContextAttached:NO];
  histogram_tester_.ExpectBucketCount(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kAskAboutPage, 1);

  // Test CreateFaq input type.
  GeminiSessionHandler* handler5 =
      [[GeminiSessionHandler alloc] initWithWebStateList:web_state_list_
                                                 tracker:mock_tracker_
                                             prefService:profile_->GetPrefs()];
  [handler5 didSendQueryWithInputType:gemini::InputType::kCreateFaq
             isNanoBananaToolSelected:NO
                  imagesAttachedCount:0
                       longPressImage:NO
                  pageContextAttached:NO];
  histogram_tester_.ExpectBucketCount(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kCreateFaq, 1);

  // Test Unknown input type.
  GeminiSessionHandler* handler6 =
      [[GeminiSessionHandler alloc] initWithWebStateList:web_state_list_
                                                 tracker:mock_tracker_
                                             prefService:profile_->GetPrefs()];
  [handler6 didSendQueryWithInputType:gemini::InputType::kUnknown
             isNanoBananaToolSelected:NO
                  imagesAttachedCount:0
                       longPressImage:NO
                  pageContextAttached:NO];
  histogram_tester_.ExpectBucketCount(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kUnknown, 1);
}

// Tests that a contextual cue prompt is recorded with its own submission
// method.
TEST_F(GeminiSessionHandlerTest, TestContextualCueInputTypeRecorded) {
  [session_handler_ didSendQueryWithInputType:gemini::InputType::kContextualCue
                     isNanoBananaToolSelected:NO
                          imagesAttachedCount:0
                               longPressImage:NO
                          pageContextAttached:YES];

  histogram_tester_.ExpectUniqueSample(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kContextualCue, 1);
  histogram_tester_.ExpectUniqueSample(
      kPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kContextualCue, 1);
}

// Tests that an actuation confirmation card prompt is recorded with its own
// submission method.
TEST_F(GeminiSessionHandlerTest,
       TestActuationConfirmationCardInputTypeRecorded) {
  [session_handler_
      didSendQueryWithInputType:gemini::InputType::kActuationConfirmationCard
       isNanoBananaToolSelected:NO
            imagesAttachedCount:0
                 longPressImage:NO
            pageContextAttached:YES];

  histogram_tester_.ExpectUniqueSample(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kActuationConfirmationCard, 1);
  histogram_tester_.ExpectUniqueSample(
      kPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kActuationConfirmationCard, 1);
}

// Tests that updateSessionWithClientID handles invalid client IDs gracefully.
TEST_F(GeminiSessionHandlerTest, TestUpdateSessionWithInvalidClientID) {
  NSString* invalid_client_id = @"invalid_id_999";
  NSString* server_id = @"test_server_123";

  // This should not crash even with invalid client ID.
  EXPECT_NO_FATAL_FAILURE([session_handler_
      newSessionCreatedWithClientID:invalid_client_id
                           serverID:server_id]);
}

// Tests that UIDidAppearWithClientID sets the session to active state.
TEST_F(GeminiSessionHandlerTest, TestSetSessionActiveTrue) {
  NSString* client_id = GetClientID();

  // Set session active.
  [session_handler_ UIDidAppearWithClientID:client_id serverID:kTestServerID];

  // Get the tab helper and verify it exists.
  web::WebState* web_state = web_state_list_->GetWebStateAt(0);
  GeminiTabHelper* tab_helper = GeminiTabHelper::FromWebState(web_state);
  ASSERT_TRUE(tab_helper);
}

// Tests that methods handle missing web states gracefully.
TEST_F(GeminiSessionHandlerTest, TestWebStateWithClientIDNotFound) {
  NSString* non_existent_id = @"999999999";

  // Test that methods handle missing web state gracefully.
  EXPECT_NO_FATAL_FAILURE([session_handler_
      UIDidAppearWithClientID:non_existent_id
                     serverID:kTestServerID]);
  EXPECT_NO_FATAL_FAILURE([session_handler_
      UIDidDisappearWithClientID:non_existent_id
                        serverID:kTestServerID]);
  EXPECT_NO_FATAL_FAILURE([session_handler_
      responseReceivedWithClientID:non_existent_id
                          serverID:kTestServerID
          isNanoBananaToolSelected:NO
                  isImageGenerated:NO]);
}

// Tests that updateSessionWithClientID creates/updates the session in storage.
TEST_F(GeminiSessionHandlerTest, TestUpdateSessionWithClientID) {
  NSString* client_id = GetClientID();
  NSString* server_id = @"test_server_id";

  web_state_list_->ActivateWebStateAt(0);

  // Check initial state - no server ID should exist.
  std::optional<std::string> initial_server_id =
      gemini::GetConversationId(profile_->GetPrefs());
  EXPECT_FALSE(initial_server_id.has_value());

  [session_handler_ UIDidAppearWithClientID:client_id serverID:server_id];

  // Verify server ID was stored correctly.
  std::optional<std::string> stored_server_id =
      gemini::GetConversationId(profile_->GetPrefs());
  EXPECT_TRUE(stored_server_id.has_value());
  EXPECT_EQ(stored_server_id.value(), "test_server_id");
}

// Tests that didTapNewChatButtonWithSessionID maintains client ID consistency.
TEST_F(GeminiSessionHandlerTest, TestNewChatButtonTapped) {
  NSString* client_id = GetClientID();
  NSString* conversation_id = @"conversation_123";
  NSString* server_id = @"test_server_123";

  web_state_list_->ActivateWebStateAt(0);

  // Create a session with stored server ID.
  [session_handler_ UIDidAppearWithClientID:client_id serverID:server_id];

  web::WebState* web_state = web_state_list_->GetWebStateAt(0);
  GeminiTabHelper* tab_helper = GeminiTabHelper::FromWebState(web_state);

  // Verify session exists with server ID.
  std::optional<std::string> initial_server_id =
      gemini::GetConversationId(profile_->GetPrefs());
  EXPECT_TRUE(initial_server_id.has_value());
  EXPECT_EQ(initial_server_id.value(), "test_server_123");

  // Verify client ID exists.
  std::string initial_client_id = tab_helper->GetClientId();
  EXPECT_FALSE(initial_client_id.empty());

  // Tap new chat button.
  [session_handler_ didTapNewChatButtonWithSessionID:client_id
                                      conversationID:conversation_id];

  // Verify client ID remains unchanged after new chat.
  std::string post_delete_client_id = tab_helper->GetClientId();
  EXPECT_EQ(initial_client_id, post_delete_client_id);
}

// Tests that didTapNewChatButtonWithSessionID resets prompt counters and flags.
TEST_F(GeminiSessionHandlerTest, TestNewChatButtonResetsFlags) {
  NSString* client_id = GetClientID();
  [session_handler_ UIDidAppearWithClientID:client_id serverID:kTestServerID];
  [session_handler_ didSendQueryWithInputType:gemini::InputType::kText
                     isNanoBananaToolSelected:NO
                          imagesAttachedCount:0
                               longPressImage:NO
                          pageContextAttached:NO];

  histogram_tester_.ExpectBucketCount(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kText, 1);
  histogram_tester_.ExpectBucketCount(
      kPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kText, 1);

  // Tap new chat button.
  [session_handler_ didTapNewChatButtonWithSessionID:client_id
                                      conversationID:@"conversation_123"];

  // Now send another query and check that it logs as the first prompt again.
  [session_handler_ didSendQueryWithInputType:gemini::InputType::kText
                     isNanoBananaToolSelected:NO
                          imagesAttachedCount:0
                               longPressImage:NO
                          pageContextAttached:NO];

  histogram_tester_.ExpectBucketCount(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kText, 2);
  histogram_tester_.ExpectBucketCount(
      kPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kText, 2);
}

// Tests that didTapNewChatButtonWithSessionID calls didTapNewChatButton on
// geminiViewStateDelegate.
TEST_F(GeminiSessionHandlerTest, TestNewChatButtonNotifiesViewStateDelegate) {
  id mock_delegate = OCMProtocolMock(@protocol(GeminiViewStateDelegate));
  session_handler_.geminiViewStateDelegate = mock_delegate;

  OCMExpect([mock_delegate didTapNewChatButton]);

  [session_handler_ didTapNewChatButtonWithSessionID:@"session_123"
                                      conversationID:@"conv_123"];

  EXPECT_OCMOCK_VERIFY(mock_delegate);
}

// Tests that `didTapNewChatButtonWithSessionID:conversationID:` notifies the
// chat message handler that a new chat started.
TEST_F(GeminiSessionHandlerTest, TestNewChatButtonNotifiesChatMessageHandler) {
  id mock_handler = OCMStrictProtocolMock(@protocol(GeminiChatMessageHandler));
  session_handler_.chatMessageHandler = mock_handler;

  OCMExpect([mock_handler didStartNewChat]);

  [session_handler_ didTapNewChatButtonWithSessionID:@"session_123"
                                      conversationID:@"conv_123"];

  EXPECT_OCMOCK_VERIFY(mock_handler);
}

// Tests that responseCancelledWithReason notifies geminiViewStateDelegate.
TEST_F(GeminiSessionHandlerTest,
       TestResponseCancelledNotifiesViewStateDelegate) {
  id mock_delegate = OCMProtocolMock(@protocol(GeminiViewStateDelegate));
  session_handler_.geminiViewStateDelegate = mock_delegate;

  OCMExpect([mock_delegate
      responseCancelledWithReason:GeminiCancelTypeStopButtonTapped]);

  [session_handler_ responseCancelledWithReason:GeminiCancelTypeStopButtonTapped
                                      sessionID:@"session_123"
                                 conversationID:@"conv_123"];

  EXPECT_OCMOCK_VERIFY(mock_delegate);
}

// Tests that didTapFeedbackButton records the correct metrics.
TEST_F(GeminiSessionHandlerTest, TestFeedbackMetricsRecorded) {
  // Test Thumbs Up.
  [session_handler_ didTapFeedbackButton:GeminiFeedbackType::kThumbsUp
                               sessionID:kTestServerID
                          conversationID:kTestServerID];
  histogram_tester_.ExpectBucketCount(kFeedbackHistogram,
                                      IOSGeminiFeedback::kThumbsUp, 1);
  EXPECT_EQ(1,
            user_action_tester_.GetActionCount("MobileGeminiFeedbackThumbsUp"));

  // Test Thumbs Down.
  [session_handler_ didTapFeedbackButton:GeminiFeedbackType::kThumbsDown
                               sessionID:kTestServerID
                          conversationID:kTestServerID];
  histogram_tester_.ExpectBucketCount(kFeedbackHistogram,
                                      IOSGeminiFeedback::kThumbsDown, 1);
  EXPECT_EQ(
      1, user_action_tester_.GetActionCount("MobileGeminiFeedbackThumbsDown"));
}

// Tests that didSendQueryWithInputType notifies the tracker when What Can
// Gemini Do is tapped.
TEST_F(GeminiSessionHandlerTest,
       OnSuggestionTappedWhatCanGeminiDoNotifiesTracker) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  EXPECT_CALL(
      *mock_tracker_,
      NotifyEvent(feature_engagement::events::kIOSGeminiWhatCanGeminiDoTapped))
      .Times(1);

  [session_handler_
      didSendQueryWithInputType:gemini::InputType::kWhatCanGeminiDo
       isNanoBananaToolSelected:NO
            imagesAttachedCount:0
                 longPressImage:NO
            pageContextAttached:NO];
}

// Tests that didSendQueryWithInputType does not notify the tracker for other
// suggestion types.
TEST_F(GeminiSessionHandlerTest,
       OnSuggestionTappedOtherTypesDoNotNotifyTracker) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  EXPECT_CALL(*mock_tracker_, NotifyEvent(testing::_)).Times(0);

  [session_handler_ didSendQueryWithInputType:gemini::InputType::kText
                     isNanoBananaToolSelected:NO
                          imagesAttachedCount:0
                               longPressImage:NO
                          pageContextAttached:NO];
}

// Tests that showConsentScreenWithCompletion switches view mode to kFloaty if
// rejected.
TEST_F(GeminiSessionHandlerTest,
       TestShowConsentScreenRejectionSwitchesToFloaty) {
  ios::provider::SwitchToMode(ios::provider::GeminiViewMode::kLive,
                              /*animated=*/false);
  EXPECT_EQ(ios::provider::GetCurrentMode(),
            ios::provider::GeminiViewMode::kLive);

  OCMExpect([mock_gemini_handler_
                startGeminiLiveFirstRunWithBaseViewController:[OCMArg any]
                                                   completion:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        void (^completion)(BOOL success);
        [invocation getArgument:&completion atIndex:3];
        if (completion) {
          completion(NO);
        }
      });

  __block BOOL callback_invoked = NO;
  [session_handler_ geminiLive:nil
      showConsentScreenWithCompletion:^(BOOL accepted) {
        EXPECT_FALSE(accepted);
        callback_invoked = YES;
      }];

  EXPECT_TRUE(callback_invoked);
  EXPECT_EQ(ios::provider::GetCurrentMode(),
            ios::provider::GeminiViewMode::kFloaty);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that receiving a response logs the quota reached metric when quota is
// exhausted, and deduplicates subsequent responses for the same refill date.
TEST_F(GeminiSessionHandlerTest, TestQuotaReachedMetricRecordedOnResponse) {
  base::UserActionTester user_action_tester;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kPageActionMenu, kGeminiAureus}, {});

  ios::provider::SetMockFeatureModeDisabledByQuota(true);
  NSDate* refill_date = [NSDate dateWithTimeIntervalSinceNow:3600];
  ios::provider::SetMockRefillDateForFeatureMode(refill_date);

  // First response logs the metric.
  [session_handler_ responseReceivedWithClientID:GetClientID()
                                        serverID:kTestServerID
                        isNanoBananaToolSelected:NO
                                isImageGenerated:NO];
  EXPECT_EQ(1, user_action_tester.GetActionCount("MobileGeminiQuotaReached"));

  // Subsequent response for the same refill date is deduplicated.
  [session_handler_ responseReceivedWithClientID:GetClientID()
                                        serverID:kTestServerID
                        isNanoBananaToolSelected:NO
                                isImageGenerated:NO];
  EXPECT_EQ(1, user_action_tester.GetActionCount("MobileGeminiQuotaReached"));
}

// Tests that transitioning to `kThinking` from `kTranscribing` or `kListening`
// in Live mode records first prompt and prompt submission method histograms,
// and increments session prompt count.
TEST_F(GeminiSessionHandlerTest, TestLiveSessionThinkingRecordsPrompt) {
  NSString* client_id = GetClientID();
  [session_handler_ UIDidAppearWithClientID:client_id serverID:kTestServerID];

  // Transition to transcribing then thinking.
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kTranscribing
                      sessionID:client_id
                 conversationID:kTestServerID];
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kThinking
                      sessionID:client_id
                 conversationID:kTestServerID];

  histogram_tester_.ExpectUniqueSample(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kLivePrompt, 1);
  histogram_tester_.ExpectUniqueSample(
      kPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kLivePrompt, 1);

  // Consecutive thinking status does not record another prompt.
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kThinking
                      sessionID:client_id
                 conversationID:kTestServerID];
  histogram_tester_.ExpectBucketCount(
      kPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kLivePrompt, 1);

  // Transition out and back into thinking via listening (a second prompt).
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kResponding
                      sessionID:client_id
                 conversationID:kTestServerID];
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kListening
                      sessionID:client_id
                 conversationID:kTestServerID];
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kThinking
                      sessionID:client_id
                 conversationID:kTestServerID];

  // First prompt submission should not be recorded again.
  histogram_tester_.ExpectBucketCount(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kLivePrompt, 1);
  // Prompt submission method should be recorded twice.
  histogram_tester_.ExpectBucketCount(
      kPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kLivePrompt, 2);

  // End the session and verify it is classified as with-prompt, not abandoned.
  task_environment_.FastForwardBy(kTestSessionDuration);
  [session_handler_ UIDidDisappearWithClientID:client_id
                                      serverID:kTestServerID];

  histogram_tester_.ExpectTotalCount(kGeminiSessionLengthWithPromptHistogram,
                                     1);
  histogram_tester_.ExpectTotalCount(kGeminiSessionLengthAbandonedHistogram, 0);
  histogram_tester_.ExpectUniqueSample(kSessionPromptCountHistogram, 2, 1);
  histogram_tester_.ExpectUniqueSample(kSessionFirstPromptHistogram, true, 1);
}

// Tests that
// `didUpdateProcessingStatus:dormantReason:sessionID:conversationID:` also
// updates processing status and records prompts on transition to thinking.
TEST_F(GeminiSessionHandlerTest, TestLiveSessionDormantReasonRecordsPrompt) {
  NSString* client_id = GetClientID();
  [session_handler_ UIDidAppearWithClientID:client_id serverID:kTestServerID];

  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kListening
                  dormantReason:ios::provider::GeminiDormantReason::kUnknown
                      sessionID:client_id
                 conversationID:kTestServerID];
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kThinking
                  dormantReason:ios::provider::GeminiDormantReason::kUnknown
                      sessionID:client_id
                 conversationID:kTestServerID];

  histogram_tester_.ExpectUniqueSample(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kLivePrompt, 1);
  histogram_tester_.ExpectUniqueSample(
      kPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kLivePrompt, 1);

  [session_handler_ UIDidDisappearWithClientID:client_id
                                      serverID:kTestServerID];

  histogram_tester_.ExpectTotalCount(kGeminiSessionLengthWithPromptHistogram,
                                     1);
  histogram_tester_.ExpectTotalCount(kGeminiSessionLengthAbandonedHistogram, 0);
  histogram_tester_.ExpectUniqueSample(kSessionPromptCountHistogram, 1, 1);
  histogram_tester_.ExpectUniqueSample(kSessionFirstPromptHistogram, true, 1);
}

// Tests that the error-forwarding `didUpdateProcessingStatus:...` overload
// forwards error details to `geminiViewStateDelegate` and records prompts on
// transition to thinking.
TEST_F(GeminiSessionHandlerTest, TestLiveSessionErrorOverloadRecordsPrompt) {
  NSString* client_id = GetClientID();
  id mock_delegate = OCMProtocolMock(@protocol(GeminiViewStateDelegate));
  session_handler_.geminiViewStateDelegate = mock_delegate;
  OCMExpect([mock_delegate geminiUIDidAppear]);
  [session_handler_ UIDidAppearWithClientID:client_id serverID:kTestServerID];

  static constexpr NSInteger kTestErrorCode = 1;
  NSString* const kTestErrorDomain = @"TestDomain";
  NSError* error = [NSError errorWithDomain:kTestErrorDomain
                                       code:kTestErrorCode
                                   userInfo:nil];
  OCMExpect([mock_delegate
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kTranscribing
                  dormantReason:ios::provider::GeminiDormantReason::kUnknown
                          error:nil
                      errorCode:ios::provider::GeminiErrorCode::kNone
                      sessionID:client_id
                 conversationID:kTestServerID]);
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kTranscribing
                  dormantReason:ios::provider::GeminiDormantReason::kUnknown
                          error:nil
                      errorCode:ios::provider::GeminiErrorCode::kNone
                      sessionID:client_id
                 conversationID:kTestServerID];

  OCMExpect([mock_delegate
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kThinking
                  dormantReason:ios::provider::GeminiDormantReason::kUnknown
                          error:error
                      errorCode:ios::provider::GeminiErrorCode::kGenericError
                      sessionID:client_id
                 conversationID:kTestServerID]);
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kThinking
                  dormantReason:ios::provider::GeminiDormantReason::kServerPause
                          error:error
                      errorCode:ios::provider::GeminiErrorCode::kGenericError
                      sessionID:client_id
                 conversationID:kTestServerID];
  EXPECT_OCMOCK_VERIFY(mock_delegate);

  histogram_tester_.ExpectUniqueSample(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kLivePrompt, 1);
  histogram_tester_.ExpectUniqueSample(
      kPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kLivePrompt, 1);

  [session_handler_ UIDidDisappearWithClientID:client_id
                                      serverID:kTestServerID];

  histogram_tester_.ExpectTotalCount(kGeminiSessionLengthWithPromptHistogram,
                                     1);
  histogram_tester_.ExpectTotalCount(kGeminiSessionLengthAbandonedHistogram, 0);
  histogram_tester_.ExpectUniqueSample(kSessionPromptCountHistogram, 1, 1);
  histogram_tester_.ExpectUniqueSample(kSessionFirstPromptHistogram, true, 1);
}

// Tests that a session without prompts is classified as abandoned.
TEST_F(GeminiSessionHandlerTest, TestAbandonedSessionWithoutPrompts) {
  NSString* client_id = GetClientID();
  [session_handler_ UIDidAppearWithClientID:client_id serverID:kTestServerID];

  // Client enters listening state without reaching thinking.
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kListening
                      sessionID:client_id
                 conversationID:kTestServerID];

  task_environment_.FastForwardBy(kTestSessionDuration);
  [session_handler_ UIDidDisappearWithClientID:client_id
                                      serverID:kTestServerID];

  histogram_tester_.ExpectTotalCount(kGeminiSessionLengthWithPromptHistogram,
                                     0);
  histogram_tester_.ExpectTotalCount(kGeminiSessionLengthAbandonedHistogram, 1);
  histogram_tester_.ExpectUniqueSample(kSessionPromptCountHistogram, 0, 1);
  histogram_tester_.ExpectUniqueSample(kSessionFirstPromptHistogram, false, 1);
}

// Tests that a session with both text and live prompts accumulates the prompt
// count correctly, attributes the first prompt method to the initial chat
// prompt, and does not record `kLivePrompt` when a chat prompt transitions to
// `kThinking`.
TEST_F(GeminiSessionHandlerTest, TestMixedChatAndLivePromptsInSession) {
  NSString* client_id = GetClientID();
  [session_handler_ UIDidAppearWithClientID:client_id serverID:kTestServerID];

  // Send a text prompt first, which transitions status from `kUnknown` to
  // `kThinking` and `kResponding` in Chat mode.
  [session_handler_ didSendQueryWithInputType:gemini::InputType::kText
                     isNanoBananaToolSelected:NO
                          imagesAttachedCount:0
                               longPressImage:NO
                          pageContextAttached:NO];
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kThinking
                      sessionID:client_id
                 conversationID:kTestServerID];
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kResponding
                      sessionID:client_id
                 conversationID:kTestServerID];
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kDormant
                      sessionID:client_id
                 conversationID:kTestServerID];

  histogram_tester_.ExpectUniqueSample(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kText, 1);
  histogram_tester_.ExpectUniqueSample(
      kPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kText, 1);

  // Live turn transitions through transcribing to thinking.
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kTranscribing
                      sessionID:client_id
                 conversationID:kTestServerID];
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kThinking
                      sessionID:client_id
                 conversationID:kTestServerID];

  // First prompt submission method remains kText.
  histogram_tester_.ExpectBucketCount(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kLivePrompt, 0);
  // Prompt submission method now has both kText and kLivePrompt.
  histogram_tester_.ExpectBucketCount(
      kPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kLivePrompt, 1);
  histogram_tester_.ExpectTotalCount(kPromptSubmissionMethodHistogram, 2);

  [session_handler_ UIDidDisappearWithClientID:client_id
                                      serverID:kTestServerID];

  histogram_tester_.ExpectTotalCount(kGeminiSessionLengthWithPromptHistogram,
                                     1);
  histogram_tester_.ExpectTotalCount(kGeminiSessionLengthAbandonedHistogram, 0);
  histogram_tester_.ExpectUniqueSample(kSessionPromptCountHistogram, 2, 1);
  histogram_tester_.ExpectUniqueSample(kSessionFirstPromptHistogram, true, 1);
}

// Tests that tapping new chat resets the live processing status so subsequent
// non-Live thinking transitions are not treated as Live prompts, while a new
// Live turn is treated as the new session's first prompt.
TEST_F(GeminiSessionHandlerTest, TestNewChatResetsLiveProcessingStatus) {
  NSString* client_id = GetClientID();
  [session_handler_ UIDidAppearWithClientID:client_id serverID:kTestServerID];

  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kListening
                      sessionID:client_id
                 conversationID:kTestServerID];
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kThinking
                      sessionID:client_id
                 conversationID:kTestServerID];

  histogram_tester_.ExpectBucketCount(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kLivePrompt, 1);

  // Enter listening state, then tap new chat button.
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kListening
                      sessionID:client_id
                 conversationID:kTestServerID];
  [session_handler_ didTapNewChatButtonWithSessionID:client_id
                                      conversationID:@"new_conv"];

  // Transition to thinking directly in the new chat (e.g., from Chat mode) does
  // not record a Live prompt because `_lastProcessingStatus` was reset.
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kThinking
                      sessionID:client_id
                 conversationID:@"new_conv"];
  histogram_tester_.ExpectBucketCount(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kLivePrompt, 1);

  // Transitioning from listening to thinking in the new chat records the new
  // session's first prompt.
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kListening
                      sessionID:client_id
                 conversationID:@"new_conv"];
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kThinking
                      sessionID:client_id
                 conversationID:@"new_conv"];

  histogram_tester_.ExpectBucketCount(
      kFirstPromptSubmissionMethodHistogram,
      IOSGeminiFirstPromptSubmissionMethod::kLivePrompt, 2);

  [session_handler_ UIDidDisappearWithClientID:client_id
                                      serverID:kTestServerID];

  histogram_tester_.ExpectUniqueSample(kSessionPromptCountHistogram, 1, 1);
  histogram_tester_.ExpectUniqueSample(kSessionFirstPromptHistogram, true, 1);
}

// Test that chat messages are sent when no chat message handler is set.
TEST_F(GeminiSessionHandlerTest, TestHandleChatMessageRequestWithoutHandler) {
  GeminiChatMessageRequest* request =
      [[GeminiChatMessageRequest alloc] initWithText:@"Hello"
                                           sessionID:GetClientID()
                                      conversationID:kTestServerID];
  __block int completion_count = 0;
  __block GeminiChatMessageResponse* received_response = nil;
  [session_handler_
      handleChatMessageRequest:request
                    completion:^(GeminiChatMessageResponse* response) {
                      ++completion_count;
                      received_response = response;
                    }];
  EXPECT_EQ(1, completion_count);
  ASSERT_TRUE(received_response);
  EXPECT_FALSE(received_response.shouldConsume);
}

// Test that the request is forwarded unchanged to the chat message handler and
// that a consuming response is passed back unchanged.
TEST_F(GeminiSessionHandlerTest, TestHandleChatMessageRequestForwardsConsumed) {
  GeminiChatMessageRequest* request =
      [[GeminiChatMessageRequest alloc] initWithText:@"Hello"
                                           sessionID:GetClientID()
                                      conversationID:nil];
  GeminiChatMessageResponse* handler_response =
      [[GeminiChatMessageResponse alloc] initWithShouldConsume:YES];
  id mock_handler = OCMProtocolMock(@protocol(GeminiChatMessageHandler));
  id invoke_completion = [OCMArg invokeBlockWithArgs:handler_response, nil];
  OCMExpect([mock_handler handleChatMessageRequest:request
                                        completion:invoke_completion]);
  session_handler_.chatMessageHandler = mock_handler;

  __block int completion_count = 0;
  __block GeminiChatMessageResponse* received_response = nil;
  [session_handler_
      handleChatMessageRequest:request
                    completion:^(GeminiChatMessageResponse* response) {
                      ++completion_count;
                      received_response = response;
                    }];
  EXPECT_EQ(1, completion_count);
  EXPECT_EQ(handler_response, received_response);
  EXPECT_TRUE(received_response.shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_handler);
}

// Test that a non-consuming response from the chat message handler is passed
// back unchanged, so a hard-coded consuming answer would be caught.
TEST_F(GeminiSessionHandlerTest,
       TestHandleChatMessageRequestForwardsNotConsumed) {
  GeminiChatMessageRequest* request =
      [[GeminiChatMessageRequest alloc] initWithText:@"Hello"
                                           sessionID:GetClientID()
                                      conversationID:kTestServerID];
  GeminiChatMessageResponse* handler_response =
      [[GeminiChatMessageResponse alloc] initWithShouldConsume:NO];
  id mock_handler = OCMProtocolMock(@protocol(GeminiChatMessageHandler));
  id invoke_completion = [OCMArg invokeBlockWithArgs:handler_response, nil];
  OCMExpect([mock_handler handleChatMessageRequest:request
                                        completion:invoke_completion]);
  session_handler_.chatMessageHandler = mock_handler;

  __block int completion_count = 0;
  __block GeminiChatMessageResponse* received_response = nil;
  [session_handler_
      handleChatMessageRequest:request
                    completion:^(GeminiChatMessageResponse* response) {
                      ++completion_count;
                      received_response = response;
                    }];
  EXPECT_EQ(1, completion_count);
  EXPECT_EQ(handler_response, received_response);
  EXPECT_FALSE(received_response.shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_handler);
}

// Tests that `didFinishLoadingConversationWithID:error:` forwards the call to
// `geminiViewStateDelegate`.
TEST_F(GeminiSessionHandlerTest,
       TestDidFinishLoadingConversationNotifiesViewStateDelegate) {
  id mock_delegate = OCMProtocolMock(@protocol(GeminiViewStateDelegate));
  session_handler_.geminiViewStateDelegate = mock_delegate;
  NSError* error = [NSError errorWithDomain:@"TestDomain" code:1 userInfo:nil];

  OCMExpect([mock_delegate didFinishLoadingConversationWithID:@"conv_123"
                                                        error:error]);

  [session_handler_ didFinishLoadingConversationWithID:@"conv_123" error:error];

  EXPECT_OCMOCK_VERIFY(mock_delegate);
}

// Tests that tab attachment and detachment events notify
// `geminiViewStateDelegate`.
TEST_F(GeminiSessionHandlerTest,
       TestTabAttachmentEventsNotifyViewStateDelegate) {
  id mock_delegate = OCMProtocolMock(@protocol(GeminiViewStateDelegate));
  session_handler_.geminiViewStateDelegate = mock_delegate;

  OCMExpect([mock_delegate didRequestToDetachTabWithID:@"tab_1"]);
  [session_handler_ didRequestToDetachTabWithID:@"tab_1"];

  OCMExpect([mock_delegate didAttachTabWithID:@"tab_2"]);
  [session_handler_ didAttachTabWithID:@"tab_2"];

  OCMExpect([mock_delegate didDetachTabWithID:@"tab_3"]);
  [session_handler_ didDetachTabWithID:@"tab_3"];

  EXPECT_OCMOCK_VERIFY(mock_delegate);
}

// Tests that input plate attachment events notify `geminiViewStateDelegate`.
TEST_F(GeminiSessionHandlerTest,
       TestInputPlateAttachmentEventsNotifyViewStateDelegate) {
  id mock_delegate = OCMProtocolMock(@protocol(GeminiViewStateDelegate));
  session_handler_.geminiViewStateDelegate = mock_delegate;

  OCMExpect([mock_delegate inputPlateDidChangePageContextAttachment:YES]);
  [session_handler_ inputPlateDidChangePageContextAttachment:YES];

  OCMExpect([mock_delegate inputPlateDidChangeNanoBananaAttachment:YES]);
  [session_handler_ inputPlateDidChangeNanoBananaAttachment:YES];

  EXPECT_OCMOCK_VERIFY(mock_delegate);
}

// Tests that `didSendQueryWithInputType:` queries `attachedTabsCount` and
// `isMultiTabUsed` from `geminiViewStateDelegate` when multi-tab context is
// enabled.
TEST_F(GeminiSessionHandlerTest, TestQueryMetricsRecorded_WithMultiTabContext) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kGeminiMultiTabContext, kPageActionMenu}, {});

  id mock_delegate = OCMProtocolMock(@protocol(GeminiViewStateDelegate));
  session_handler_.geminiViewStateDelegate = mock_delegate;

  OCMExpect([mock_delegate attachedTabsCount]).andReturn(3u);
  OCMExpect([mock_delegate isMultiTabUsed]).andReturn(YES);

  [session_handler_ didSendQueryWithInputType:gemini::InputType::kText
                     isNanoBananaToolSelected:NO
                          imagesAttachedCount:0
                               longPressImage:NO
                          pageContextAttached:YES];

  histogram_tester_.ExpectUniqueSample(kPromptTabsAttachedCountHistogram, 3, 1);
  EXPECT_OCMOCK_VERIFY(mock_delegate);
}

// Tests that `showSnackbar:` presents a `SnackbarMessage` via
// `snackbarHandler` when bottom sheet migration is enabled.
TEST_F(GeminiSessionHandlerTest, TestShowSnackbarPresentsMessage) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  GeminiSnackbar* snackbar =
      [[GeminiSnackbar alloc] initWithType:GeminiSnackbarType::kResponseCopied
                                   message:@"Response copied"];

  OCMExpect([mock_snackbar_handler_
      showSnackbarMessage:[OCMArg checkWithBlock:^BOOL(SnackbarMessage* msg) {
        return
            [msg.title isEqualToString:@"Response copied"] && msg.action == nil;
      }]]);

  [session_handler_ showSnackbar:snackbar];

  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);
}

// Tests that `showSnackbar:` configures `SnackbarMessageAction` when an action
// title and handler are provided.
TEST_F(GeminiSessionHandlerTest, TestShowSnackbarWithAction) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  __block BOOL action_invoked = NO;
  GeminiSnackbar* snackbar =
      [[GeminiSnackbar alloc] initWithType:GeminiSnackbarType::kServerDriven
                                   message:@"Event created"
                               actionTitle:@"Undo"
                             actionHandler:^{
                               action_invoked = YES;
                             }];

  __block SnackbarMessage* captured_message = nil;
  OCMExpect([mock_snackbar_handler_
      showSnackbarMessage:[OCMArg checkWithBlock:^BOOL(SnackbarMessage* msg) {
        captured_message = msg;
        return [msg.title isEqualToString:@"Event created"];
      }]]);

  [session_handler_ showSnackbar:snackbar];

  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);
  ASSERT_NE(captured_message.action, nil);
  EXPECT_TRUE([captured_message.action.title isEqualToString:@"Undo"]);
  ASSERT_NE(captured_message.action.handler, nil);
  captured_message.action.handler();
  EXPECT_TRUE(action_invoked);
}

// Tests that `showSnackbar:` is a no-op when bottom sheet migration is
// disabled or when the snackbar message is empty.
TEST_F(GeminiSessionHandlerTest,
       TestShowSnackbarIgnoredWhenDisabledOrMessageEmpty) {
  [[mock_snackbar_handler_ reject] showSnackbarMessage:[OCMArg any]];

  GeminiSnackbar* snackbar =
      [[GeminiSnackbar alloc] initWithType:GeminiSnackbarType::kGeneric
                                   message:@"Snackbar message"];
  [session_handler_ showSnackbar:snackbar];

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  GeminiSnackbar* empty_snackbar =
      [[GeminiSnackbar alloc] initWithType:GeminiSnackbarType::kGeneric
                                   message:@""];
  [session_handler_ showSnackbar:empty_snackbar];

  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);
}

// Tests that `dismissSnackbar` is a no-op before any snackbar has been shown.
TEST_F(GeminiSessionHandlerTest, TestDismissSnackbarNoOpBeforeShowing) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  [[mock_snackbar_handler_ reject] dismissSnackbarWithMessage:[OCMArg any]
                                                     animated:YES];
  [session_handler_ dismissSnackbar];
  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);
}

// Tests that `dismissSnackbar` dismisses the last presented Gemini snackbar
// with animation and clears the tracked message.
TEST_F(GeminiSessionHandlerTest, TestDismissSnackbarDismissesLastShownMessage) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration}, {});

  GeminiSnackbar* snackbar = [[GeminiSnackbar alloc]
      initWithType:GeminiSnackbarType::kPublicLinkSharing
           message:@"Creating public link"];
  OCMExpect([mock_snackbar_handler_ showSnackbarMessage:[OCMArg any]]);
  [session_handler_ showSnackbar:snackbar];
  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);

  OCMExpect([mock_snackbar_handler_
      dismissSnackbarWithMessage:@"Creating public link"
                        animated:YES]);
  [session_handler_ dismissSnackbar];
  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);

  // A second `dismissSnackbar` call does not dispatch again.
  [[mock_snackbar_handler_ reject] dismissSnackbarWithMessage:[OCMArg any]
                                                     animated:YES];
  [session_handler_ dismissSnackbar];
  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler_);
}

// Tests that `recordSessionDismissed` is a no-op before
// `UIDidAppearWithClientID:serverID:` and records end-of-session metrics at
// most once per appeared session.
TEST_F(GeminiSessionHandlerTest, TestRecordSessionDismissedRecordsMetricsOnce) {
  // Calling `recordSessionDismissed` before a session appears is a no-op.
  [session_handler_ recordSessionDismissed];
  histogram_tester_.ExpectTotalCount(kGeminiSessionLengthAbandonedHistogram, 0);
  histogram_tester_.ExpectTotalCount(kGeminiSessionTimeHistogram, 0);
  histogram_tester_.ExpectTotalCount(kSessionPromptCountHistogram, 0);
  histogram_tester_.ExpectTotalCount(kSessionFirstPromptHistogram, 0);

  NSString* client_id = GetClientID();
  [session_handler_ UIDidAppearWithClientID:client_id serverID:kTestServerID];
  task_environment_.FastForwardBy(kTestSessionDuration);

  [session_handler_ recordSessionDismissed];

  histogram_tester_.ExpectUniqueTimeSample(
      kGeminiSessionLengthAbandonedHistogram, kTestSessionDuration, 1);
  histogram_tester_.ExpectUniqueTimeSample(kGeminiSessionTimeHistogram,
                                           kTestSessionDuration, 1);
  histogram_tester_.ExpectUniqueSample(kSessionPromptCountHistogram, 0, 1);
  histogram_tester_.ExpectUniqueSample(kSessionFirstPromptHistogram, false, 1);

  // A subsequent `recordSessionDismissed` call does not record duplicate
  // metrics.
  [session_handler_ recordSessionDismissed];
  histogram_tester_.ExpectTotalCount(kGeminiSessionLengthAbandonedHistogram, 1);
  histogram_tester_.ExpectTotalCount(kGeminiSessionTimeHistogram, 1);
  histogram_tester_.ExpectTotalCount(kSessionPromptCountHistogram, 1);
  histogram_tester_.ExpectTotalCount(kSessionFirstPromptHistogram, 1);
}

// Tests that sent queries and Live prompt submissions notify
// `chatMessageHandler` with the reported `InputType`.
TEST_F(GeminiSessionHandlerTest,
       TestSentQueriesNotifyChatMessageHandlerWithInputType) {
  id mock_handler = OCMStrictProtocolMock(@protocol(GeminiChatMessageHandler));
  session_handler_.chatMessageHandler = mock_handler;

  OCMExpect([mock_handler
      didSendChatMessageWithInputType:gemini::InputType::kSuggestedReply]);
  [session_handler_ didSendQueryWithInputType:gemini::InputType::kSuggestedReply
                     isNanoBananaToolSelected:NO
                          imagesAttachedCount:0
                               longPressImage:NO
                          pageContextAttached:NO];

  OCMExpect(
      [mock_handler didSendChatMessageWithInputType:gemini::InputType::kText]);
  [session_handler_ didSendQueryWithInputType:gemini::InputType::kText
                     isNanoBananaToolSelected:NO
                          imagesAttachedCount:0
                               longPressImage:NO
                          pageContextAttached:NO];

  // Live voice prompt transition (`kListening` -> `kThinking`) notifies with
  // `kLivePrompt`.
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kListening
                      sessionID:GetClientID()
                 conversationID:kTestServerID];
  OCMExpect([mock_handler
      didSendChatMessageWithInputType:gemini::InputType::kLivePrompt]);
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kThinking
                      sessionID:GetClientID()
                 conversationID:kTestServerID];

  EXPECT_OCMOCK_VERIFY(mock_handler);
}

// Tests that turn completion, cancellation, regenerate, session/conversation
// transitions, dismissal, and dormant errors invalidate pending per-turn state
// on `chatMessageHandler`.
TEST_F(GeminiSessionHandlerTest,
       TestTurnEndAndSessionChangesInvalidatePendingTurn) {
  id mock_handler = OCMStrictProtocolMock(@protocol(GeminiChatMessageHandler));
  session_handler_.chatMessageHandler = mock_handler;

  OCMExpect([mock_handler didInvalidatePendingTurn]);
  [session_handler_ responseReceivedWithClientID:GetClientID()
                                        serverID:kTestServerID
                        isNanoBananaToolSelected:NO
                                isImageGenerated:NO];

  OCMExpect([mock_handler didInvalidatePendingTurn]);
  [session_handler_ responseCancelledWithReason:GeminiCancelTypeStopButtonTapped
                                      sessionID:GetClientID()
                                 conversationID:kTestServerID];

  OCMExpect([mock_handler didInvalidatePendingTurn]);
  [session_handler_ didRetryLastRequestWithRegenerateOptionType:
                        gemini::RegenerateOptionType::kNoChanges
                                                      sessionID:GetClientID()
                                                 conversationID:kTestServerID];

  OCMExpect([mock_handler didInvalidatePendingTurn]);
  [session_handler_ newSessionCreatedWithClientID:GetClientID()
                                         serverID:kTestServerID];

  OCMExpect([mock_handler didInvalidatePendingTurn]);
  [session_handler_ didFinishLoadingConversationWithID:kTestServerID error:nil];

  // Non-error dormant transitions should not invalidate pending turn state.
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kDormant
                  dormantReason:ios::provider::GeminiDormantReason::kUserPause
                          error:nil
                      errorCode:ios::provider::GeminiErrorCode::kNone
                      sessionID:GetClientID()
                 conversationID:kTestServerID];

  // Dormant transition with an `NSError` invalidates pending turn state.
  OCMExpect([mock_handler didInvalidatePendingTurn]);
  NSError* dormant_error = [NSError errorWithDomain:@"TestDomain"
                                               code:1
                                           userInfo:nil];
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kDormant
                  dormantReason:ios::provider::GeminiDormantReason::kUnknown
                          error:dormant_error
                      errorCode:ios::provider::GeminiErrorCode::kNone
                      sessionID:GetClientID()
                 conversationID:kTestServerID];

  // Dormant transition with a non-`kNone` `GeminiErrorCode` invalidates pending
  // turn state.
  OCMExpect([mock_handler didInvalidatePendingTurn]);
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kDormant
                  dormantReason:ios::provider::GeminiDormantReason::kUnknown
                          error:nil
                      errorCode:ios::provider::GeminiErrorCode::kNetworkError
                      sessionID:GetClientID()
                 conversationID:kTestServerID];

  // Dismissal invalidates pending turn state even before a session appears
  // (when `_sessionStartTime` is null) as well as during an active session.
  OCMExpect([mock_handler didInvalidatePendingTurn]);
  [session_handler_ recordSessionDismissed];

  [session_handler_ UIDidAppearWithClientID:GetClientID()
                                   serverID:kTestServerID];
  OCMExpect([mock_handler didInvalidatePendingTurn]);
  [session_handler_ recordSessionDismissed];

  EXPECT_OCMOCK_VERIFY(mock_handler);
}

// Fixture for testing `GeminiSessionHandler` with Gemini Actor disabled.
class GeminiSessionHandlerActorDisabledTest : public GeminiSessionHandlerTest {
 protected:
  GeminiSessionHandlerActorDisabledTest()
      : GeminiSessionHandlerTest({}, {kGeminiActor}) {}
};

// Tests that `didReceiveError:` does not notify `chatMessageHandler` when
// `kGeminiActor` is disabled.
TEST_F(GeminiSessionHandlerActorDisabledTest,
       TestDidReceiveErrorIgnoredWhenGeminiActorDisabled) {
  id mock_chat_handler =
      OCMStrictProtocolMock(@protocol(GeminiChatMessageHandler));
  session_handler_.chatMessageHandler = mock_chat_handler;

  NSError* error = [NSError errorWithDomain:@"GeminiErrorDomain"
                                       code:504
                                   userInfo:nil];
  [session_handler_
      didReceiveError:error
            errorCode:ios::provider::GeminiErrorCode::kServerTimeout
       grpcStatusCode:4
            sessionID:@"session_123"
       conversationID:@"conv_123"];

  EXPECT_OCMOCK_VERIFY(mock_chat_handler);
}

// Fixture for testing `GeminiSessionHandler` with Gemini Actor enabled.
class GeminiSessionHandlerActorTest : public GeminiSessionHandlerTest {
 protected:
  GeminiSessionHandlerActorTest()
      : GeminiSessionHandlerTest({kPageActionMenu, kActorTools, kGeminiActor},
                                 {}) {}

  void SetUp() override {
    GeminiSessionHandlerTest::SetUp();
    if (!IsGeminiActorEnabled()) {
      GTEST_SKIP() << "Gemini actor is not supported on this form factor.";
    }
  }
};

// Tests that `didReceiveError:` notifies `chatMessageHandler` for non-Live
// error codes (and `kNone` with a non-nil `NSError`) while ignoring `kNone`
// without an `NSError` and Live audio/camera/voice errors.
TEST_F(GeminiSessionHandlerActorTest, TestDidReceiveErrorCodesFiltering) {
  using ios::provider::GeminiErrorCode;
  struct ErrorCodeCase {
    GeminiErrorCode error_code;
    bool with_error;
    bool should_notify;
  };
  const ErrorCodeCase kCases[] = {
      {GeminiErrorCode::kNone, /*with_error=*/false, /*should_notify=*/false},
      {GeminiErrorCode::kNone, /*with_error=*/true, /*should_notify=*/true},
      {GeminiErrorCode::kTermsOfServiceNotAccepted, /*with_error=*/true,
       /*should_notify=*/true},
      {GeminiErrorCode::kServerTimeout, /*with_error=*/true,
       /*should_notify=*/true},
      {GeminiErrorCode::kServerTimeout, /*with_error=*/false,
       /*should_notify=*/true},
      {GeminiErrorCode::kUnspecified, /*with_error=*/true,
       /*should_notify=*/true},
      {GeminiErrorCode::kGenericServerError, /*with_error=*/true,
       /*should_notify=*/true},
      {GeminiErrorCode::kNotEligible, /*with_error=*/true,
       /*should_notify=*/true},
      {GeminiErrorCode::kQuotaExceeded, /*with_error=*/true,
       /*should_notify=*/true},
      {GeminiErrorCode::kNetworkError, /*with_error=*/true,
       /*should_notify=*/true},
      {GeminiErrorCode::kNoGeminiModeId, /*with_error=*/true,
       /*should_notify=*/true},
      {GeminiErrorCode::kGenericError, /*with_error=*/true,
       /*should_notify=*/true},
      {GeminiErrorCode::kVolumeIsTooLow, /*with_error=*/true,
       /*should_notify=*/false},
      {GeminiErrorCode::kNoMicPermission, /*with_error=*/true,
       /*should_notify=*/false},
      {GeminiErrorCode::kNoSpeechDetected, /*with_error=*/true,
       /*should_notify=*/false},
      {GeminiErrorCode::kLivePausedDueToExternalAudio, /*with_error=*/true,
       /*should_notify=*/false},
      {GeminiErrorCode::kNoCameraPermission, /*with_error=*/true,
       /*should_notify=*/false},
      {GeminiErrorCode::kAudioSessionError, /*with_error=*/true,
       /*should_notify=*/false},
      {GeminiErrorCode::kEncoderError, /*with_error=*/true,
       /*should_notify=*/false},
      {GeminiErrorCode::kAudioRechunkerError, /*with_error=*/true,
       /*should_notify=*/false},
  };

  NSError* error = [NSError errorWithDomain:@"GeminiErrorDomain"
                                       code:504
                                   userInfo:nil];
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(testing::Message()
                 << "error_code=" << static_cast<int>(test_case.error_code)
                 << ", with_error=" << test_case.with_error);
    id mock_chat_handler =
        OCMStrictProtocolMock(@protocol(GeminiChatMessageHandler));
    session_handler_.chatMessageHandler = mock_chat_handler;
    if (test_case.should_notify) {
      OCMExpect(
          [mock_chat_handler didReceiveErrorForConversationID:@"conv_123"]);
    }

    NSError* delivered_error = test_case.with_error ? error : nil;
    [session_handler_ didReceiveError:delivered_error
                            errorCode:test_case.error_code
                       grpcStatusCode:NSNotFound
                            sessionID:@"session_123"
                       conversationID:@"conv_123"];

    EXPECT_OCMOCK_VERIFY(mock_chat_handler);
  }
}

// Tests that a nil `conversationID` is forwarded to `chatMessageHandler` on
// `didReceiveError:`.
TEST_F(GeminiSessionHandlerActorTest,
       TestDidReceiveErrorWithNilConversationIDForwardsNil) {
  id mock_chat_handler =
      OCMStrictProtocolMock(@protocol(GeminiChatMessageHandler));
  session_handler_.chatMessageHandler = mock_chat_handler;

  NSError* error = [NSError errorWithDomain:@"GeminiErrorDomain"
                                       code:504
                                   userInfo:nil];
  OCMExpect([mock_chat_handler didReceiveErrorForConversationID:nil]);

  [session_handler_
      didReceiveError:error
            errorCode:ios::provider::GeminiErrorCode::kServerTimeout
       grpcStatusCode:NSNotFound
            sessionID:@"session_123"
       conversationID:nil];

  EXPECT_OCMOCK_VERIFY(mock_chat_handler);
}

// Tests that `didUpdateProcessingStatus:` with an error only invalidates the
// pending turn and does not call `didReceiveErrorForConversationID:`.
TEST_F(GeminiSessionHandlerActorTest,
       TestDormantStatusUpdateDoesNotNotifyActuationError) {
  id mock_chat_handler =
      OCMStrictProtocolMock(@protocol(GeminiChatMessageHandler));
  session_handler_.chatMessageHandler = mock_chat_handler;
  OCMExpect([mock_chat_handler didInvalidatePendingTurn]);

  NSError* error = [NSError errorWithDomain:@"GeminiErrorDomain"
                                       code:504
                                   userInfo:nil];
  [session_handler_
      didUpdateProcessingStatus:ios::provider::GeminiClientMode::kDormant
                  dormantReason:ios::provider::GeminiDormantReason::kUnknown
                          error:error
                      errorCode:ios::provider::GeminiErrorCode::kServerTimeout
                      sessionID:@"session_123"
                 conversationID:@"conv_123"];

  EXPECT_OCMOCK_VERIFY(mock_chat_handler);
}
