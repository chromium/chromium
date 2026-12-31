// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_task_approval_handler.h"

#import <memory>
#import <optional>
#import <vector>

#import "base/debug/dump_without_crashing.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/public/host_suffix.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_test_utils.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_chat_message_data_types.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace ios::provider {
std::optional<gemini::InputType> GetLastUpdatePromptActionInputType();
NSString* GetLastUpdatePromptActionPrompt();
BOOL GetLastUpdatePromptActionShouldAutoSubmit();
}  // namespace ios::provider

namespace {

NSString* const kTestChatMessage = @"Start task";
NSString* const kTestCancelMessage = @"Cancel";
NSString* const kTestConversationID = @"conversation_id";
NSString* const kOtherConversationID = @"other_conversation_id";
NSString* const kTestSensitiveSite = @"chase.com";

class GeminiTaskApprovalHandlerTest : public PlatformTest {
 protected:
  GeminiTaskApprovalHandlerTest() {
    ios::provider::ResetGemini();
    gemini::RegisterProfilePrefs(prefs_.registry());
    for (int i = 0; i < 2; ++i) {
      web_state_list_.InsertWebState(std::make_unique<web::FakeWebState>());
    }
    web_state_list_.ActivateWebStateAt(0);
    mock_gemini_handler_ = OCMProtocolMock(@protocol(GeminiCommands));
    mock_delegate_ =
        OCMProtocolMock(@protocol(GeminiTaskApprovalHandlerDelegate));
    handler_ = [[GeminiTaskApprovalHandler alloc]
        initWithPrefService:&prefs_
               webStateList:&web_state_list_];
    handler_.geminiHandler = mock_gemini_handler_;
    handler_.delegate = mock_delegate_;
  }

  ~GeminiTaskApprovalHandlerTest() override {
    [handler_ disconnect];
    ios::provider::ResetGemini();
  }

  // Records that the user consented to Gemini acting on their behalf.
  void GrantActorConsent() {
    prefs_.SetBoolean(prefs::kIOSGeminiActorConsent, true);
  }

  // Returns the identifier of the WebState at `index`.
  web::WebStateID WebStateIDAt(int index) const {
    return web_state_list_.GetWebStateAt(index)->GetUniqueIdentifier();
  }

  // Sends `text` with `input_type` in `conversation_id` to Gemini, unless
  // `handler_` consumes it, and returns the answer of `handler_`.
  GeminiChatMessageResponse* SendChatMessage(
      NSString* text = kTestChatMessage,
      gemini::InputType input_type = gemini::InputType::kText,
      NSString* conversation_id = kTestConversationID) {
    __block GeminiChatMessageResponse* response = nil;
    [handler_ handleChatMessageRequest:[[GeminiChatMessageRequest alloc]
                                             initWithText:text
                                                sessionID:nil
                                           conversationID:conversation_id]
                            completion:^(GeminiChatMessageResponse* result) {
                              response = result;
                            }];
    EXPECT_NE(nil, response);
    if (!response.shouldConsume) {
      [handler_ didSendChatMessageWithInputType:input_type];
    }

    return response;
  }

  // Tells `handler_` that a startable task plan is shown in
  // `kTestConversationID`.
  void ShowTaskPlan() {
    [handler_ geminiConfirmationCardViewProvider:nil
                didShowTaskPlanForConversationID:kTestConversationID];
  }

  // Starts a task from its card, which displays `sites`, and returns whether it
  // was approved, or `std::nullopt` while the user has not answered.
  std::optional<bool> ApproveTaskPlan(NSArray<NSString*>* sites = @[]) {
    __block std::optional<bool> answer;
    [handler_ geminiConfirmationCardViewProvider:nil
                  didTapApproveForConversationID:kTestConversationID
                                  sensitiveSites:sites
                                      completion:^(BOOL approved) {
                                        answer = approved;
                                      }];
    return answer;
  }

  // Expects the FRE command to be invoked and immediately answers with
  // `accepted`.
  void ExpectFREAndReply(bool accepted) {
    OCMExpect([mock_gemini_handler_
                  startGeminiActorFirstRunWithCompletion:[OCMArg isNotNil]])
        .andDo(^(NSInvocation* invocation) {
          void (^__unsafe_unretained completion)(BOOL) = nil;
          [invocation getArgument:&completion atIndex:2];
          completion(accepted);
        });
  }

  // Expects the FRE command to be invoked and stores its completion block in
  // `fre_completions_`.
  void ExpectFREAndCaptureCompletion() {
    NSMutableArray<void (^)(BOOL)>* completions = fre_completions_;
    OCMExpect([mock_gemini_handler_
                  startGeminiActorFirstRunWithCompletion:[OCMArg isNotNil]])
        .andDo(^(NSInvocation* invocation) {
          void (^__unsafe_unretained completion)(BOOL) = nil;
          [invocation getArgument:&completion atIndex:2];
          [completions addObject:[completion copy]];
        });
  }

  // Taps the card and verifies that the Actor FRE is presented without `future`
  // being answered.
  void DispatchPendingFRERequest(base::test::TestFuture<bool>& future) {
    ExpectFREAndCaptureCompletion();
    [handler_ geminiConfirmationCardViewProvider:nil
                  didTapApproveForConversationID:kTestConversationID
                                  sensitiveSites:@[]
                                      completion:base::CallbackToBlock(
                                                     future.GetCallback())];
    ASSERT_EQ(1u, fre_completions_.count);
    ASSERT_FALSE(future.IsReady());
  }

  // Expects `stopGeminiActorFirstRun` and invokes the last completion block of
  // `fre_completions_` with NO, if any, matching `SceneCoordinator` tearing
  // down the FRE mediator.
  void ExpectStopFRE() {
    NSMutableArray<void (^)(BOOL)>* completions = fre_completions_;
    OCMExpect([mock_gemini_handler_ stopGeminiActorFirstRun])
        .andDo(^(NSInvocation* invocation) {
          void (^completion)(BOOL) = completions.lastObject;
          [completions removeAllObjects];
          if (completion) {
            completion(NO);
          }
        });
  }

  // Fails the test if the FRE command is invoked from now on.
  void RejectFRE() {
    OCMReject([mock_gemini_handler_
        startGeminiActorFirstRunWithCompletion:[OCMArg any]]);
  }

  web::WebTaskEnvironment task_environment_;
  sync_preferences::TestingPrefServiceSyncable prefs_;
  FakeWebStateListDelegate web_state_list_delegate_;
  WebStateList web_state_list_{&web_state_list_delegate_};
  id mock_gemini_handler_ = nil;
  id mock_delegate_ = nil;
  GeminiTaskApprovalHandler* handler_ = nil;
  // Completion blocks of the FREs presented, in order.
  NSMutableArray<void (^)(BOOL)>* fre_completions_ =
      [[NSMutableArray alloc] init];
};

// Fixture for testing `GeminiTaskApprovalHandler` with the Gemini Actor FRE
// forced for a user who already consented.
class GeminiTaskApprovalHandlerForcedFRETest
    : public GeminiTaskApprovalHandlerTest {
 protected:
  GeminiTaskApprovalHandlerForcedFRETest() { GrantActorConsent(); }

  base::test::ScopedFeatureList feature_list_{kForceGeminiActorFRE};
};

// Tests that a task starts from the tab the user sent their last message from,
// without any approved sensitive site.
TEST_F(GeminiTaskApprovalHandlerTest, ApprovesFromTabOfLastMessage) {
  GrantActorConsent();
  SendChatMessage();
  web_state_list_.ActivateWebStateAt(1);

  std::optional<GeminiTaskApproval> approval =
      [handler_ takeApprovalForConversationID:kTestConversationID];
  ASSERT_TRUE(approval.has_value());
  EXPECT_EQ(WebStateIDAt(0), approval->web_state_id);
  EXPECT_TRUE(approval->sensitive_sites.empty());
}

// Tests that a task starts from the tab the user tapped its card on, even when
// another tab is active by the time they consent and the card's message is
// sent.
TEST_F(GeminiTaskApprovalHandlerTest, ApprovesFromTabOfTappedCard) {
  ShowTaskPlan();
  base::test::TestFuture<bool> future;
  ASSERT_NO_FATAL_FAILURE(DispatchPendingFRERequest(future));
  web_state_list_.ActivateWebStateAt(1);
  GrantActorConsent();
  fre_completions_.lastObject(YES);
  ASSERT_TRUE(future.Get());
  SendChatMessage(kTestChatMessage,
                  gemini::InputType::kActuationConfirmationCard);

  std::optional<GeminiTaskApproval> approval =
      [handler_ takeApprovalForConversationID:kTestConversationID];
  ASSERT_TRUE(approval.has_value());
  EXPECT_EQ(WebStateIDAt(0), approval->web_state_id);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a message sent without being intercepted first, such as a Gemini
// Live prompt, updates the tab a task starts from.
TEST_F(GeminiTaskApprovalHandlerTest, ApprovesFromTabOfLivePrompt) {
  GrantActorConsent();
  SendChatMessage();
  web_state_list_.ActivateWebStateAt(1);
  [handler_ didSendChatMessageWithInputType:gemini::InputType::kLivePrompt];

  std::optional<GeminiTaskApproval> approval =
      [handler_ takeApprovalForConversationID:kTestConversationID];
  ASSERT_TRUE(approval.has_value());
  EXPECT_EQ(WebStateIDAt(1), approval->web_state_id);
}

// Tests that asking for another response updates the tab a task starts from, as
// the last message is sent again.
TEST_F(GeminiTaskApprovalHandlerTest, ApprovesFromTabOfRetriedMessage) {
  GrantActorConsent();
  SendChatMessage();
  web_state_list_.ActivateWebStateAt(1);
  [handler_ didRetryLastRequest];
  [handler_ didSendChatMessageWithInputType:gemini::InputType::kText];

  std::optional<GeminiTaskApproval> approval =
      [handler_ takeApprovalForConversationID:kTestConversationID];
  ASSERT_TRUE(approval.has_value());
  EXPECT_EQ(WebStateIDAt(1), approval->web_state_id);
}

// Tests that a Gemini Live prompt sent while a task plan is waiting neither
// approves the task without the user's consent, nor prevents them from being
// asked before their next message.
TEST_F(GeminiTaskApprovalHandlerTest, LivePromptDoesNotReplaceConsent) {
  ShowTaskPlan();
  [handler_ didSendChatMessageWithInputType:gemini::InputType::kLivePrompt];
  EXPECT_FALSE(
      [handler_ takeApprovalForConversationID:kTestConversationID].has_value());

  ExpectFREAndReply(/*accepted=*/false);
  EXPECT_TRUE(SendChatMessage().shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a consumed message does not change the tab a task starts from.
TEST_F(GeminiTaskApprovalHandlerTest, ConsumedMessageKeepsTab) {
  SendChatMessage();
  ShowTaskPlan();
  web_state_list_.ActivateWebStateAt(1);
  ExpectFREAndReply(/*accepted=*/true);
  ASSERT_TRUE(SendChatMessage().shouldConsume);
  GrantActorConsent();

  std::optional<GeminiTaskApproval> approval =
      [handler_ takeApprovalForConversationID:kTestConversationID];
  ASSERT_TRUE(approval.has_value());
  EXPECT_EQ(WebStateIDAt(0), approval->web_state_id);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that the sensitive sites of a card are approved once its message is
// sent, for a single task of its conversation.
TEST_F(GeminiTaskApprovalHandlerTest, ApprovesSensitiveSitesOnce) {
  GrantActorConsent();
  ASSERT_EQ(std::make_optional(true), ApproveTaskPlan(@[ kTestSensitiveSite ]));
  SendChatMessage(kTestChatMessage,
                  gemini::InputType::kActuationConfirmationCard);

  std::optional<GeminiTaskApproval> first_approval =
      [handler_ takeApprovalForConversationID:kTestConversationID];
  ASSERT_TRUE(first_approval.has_value());
  EXPECT_EQ(
      std::vector<actor::HostSuffix>{*actor::HostSuffix::Parse("chase.com")},
      first_approval->sensitive_sites);

  // Another task requested by the same response still starts from that tab.
  std::optional<GeminiTaskApproval> second_approval =
      [handler_ takeApprovalForConversationID:kTestConversationID];
  ASSERT_TRUE(second_approval.has_value());
  EXPECT_EQ(WebStateIDAt(0), second_approval->web_state_id);
  EXPECT_TRUE(second_approval->sensitive_sites.empty());
}

// Tests that the sensitive sites of a card are not approved for a task of
// another conversation, nor for its own conversation afterwards.
TEST_F(GeminiTaskApprovalHandlerTest,
       DoesNotApproveSensitiveSitesForOtherConversation) {
  GrantActorConsent();
  ASSERT_EQ(std::make_optional(true), ApproveTaskPlan(@[ kTestSensitiveSite ]));
  SendChatMessage(kTestChatMessage,
                  gemini::InputType::kActuationConfirmationCard);

  std::optional<GeminiTaskApproval> approval =
      [handler_ takeApprovalForConversationID:kOtherConversationID];
  ASSERT_TRUE(approval.has_value());
  EXPECT_TRUE(approval->sensitive_sites.empty());

  approval = [handler_ takeApprovalForConversationID:kTestConversationID];
  ASSERT_TRUE(approval.has_value());
  EXPECT_TRUE(approval->sensitive_sites.empty());
}

// Tests that nothing is approved without the user's consent.
TEST_F(GeminiTaskApprovalHandlerTest, ApprovesNothingWithoutConsent) {
  SendChatMessage();

  EXPECT_FALSE(
      [handler_ takeApprovalForConversationID:kTestConversationID].has_value());
}

// Tests that taking an approval without the user's consent is reported, and
// that taking one with it is not.
TEST_F(GeminiTaskApprovalHandlerTest, ReportsApprovalTakenWithoutConsent) {
  static int dump_count = 0;
  dump_count = 0;
  base::debug::ResetDumpWithoutCrashingThrottlingForTesting();
  base::debug::SetDumpWithoutCrashingFunction([] { ++dump_count; });
  base::ScopedClosureRunner reset_dump_function(base::BindOnce(
      [] { base::debug::SetDumpWithoutCrashingFunction(nullptr); }));

  EXPECT_FALSE(
      [handler_ takeApprovalForConversationID:kTestConversationID].has_value());
  EXPECT_EQ(1, dump_count);

  base::debug::ResetDumpWithoutCrashingThrottlingForTesting();
  GrantActorConsent();
  EXPECT_TRUE(
      [handler_ takeApprovalForConversationID:kTestConversationID].has_value());
  EXPECT_EQ(1, dump_count);
}

// Tests that nothing is approved once disconnected.
TEST_F(GeminiTaskApprovalHandlerTest, ApprovesNothingOnceDisconnected) {
  GrantActorConsent();
  SendChatMessage();
  [handler_ disconnect];

  EXPECT_FALSE(
      [handler_ takeApprovalForConversationID:kTestConversationID].has_value());
}

// Tests that starting a new chat stops every task and forgets what the user
// approved.
TEST_F(GeminiTaskApprovalHandlerTest, NewChatStopsTasksAndForgetsApproval) {
  GrantActorConsent();
  ASSERT_EQ(std::make_optional(true), ApproveTaskPlan(@[ kTestSensitiveSite ]));
  SendChatMessage(kTestChatMessage,
                  gemini::InputType::kActuationConfirmationCard);
  OCMExpect([mock_delegate_
            geminiTaskApprovalHandler:handler_
      didRequestStopForConversationID:nil
                               reason:actor::ActorTaskStoppedReason::
                                          kUserStartedNewChat]);

  [handler_ didStartNewChat];

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
  std::optional<GeminiTaskApproval> approval =
      [handler_ takeApprovalForConversationID:kTestConversationID];
  ASSERT_TRUE(approval.has_value());
  EXPECT_FALSE(approval->web_state_id.valid());
  EXPECT_TRUE(approval->sensitive_sites.empty());
}

// Tests that an SDK error stops the task of its conversation.
TEST_F(GeminiTaskApprovalHandlerTest, ErrorStopsTaskOfConversation) {
  OCMExpect([mock_delegate_
            geminiTaskApprovalHandler:handler_
      didRequestStopForConversationID:kTestConversationID
                               reason:actor::ActorTaskStoppedReason::
                                          kModelError]);

  [handler_ didReceiveErrorForConversationID:kTestConversationID];

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that an SDK error arriving while the Gemini Actor FRE is presented
// dismisses it and does not approve the task or cancel the plan.
TEST_F(GeminiTaskApprovalHandlerTest, ErrorWhileFREPendingStopsActorFirstRun) {
  base::test::TestFuture<bool> future;
  ASSERT_NO_FATAL_FAILURE(DispatchPendingFRERequest(future));

  ExpectStopFRE();
  [handler_ didReceiveErrorForConversationID:nil];

  EXPECT_FALSE(future.Get());
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that disconnecting while the Gemini Actor FRE is presented dismisses it
// and does not approve the task or cancel the plan.
TEST_F(GeminiTaskApprovalHandlerTest,
       DisconnectWhileFREPendingStopsActorFirstRun) {
  base::test::TestFuture<bool> future;
  ASSERT_NO_FATAL_FAILURE(DispatchPendingFRERequest(future));

  ExpectStopFRE();
  [handler_ disconnect];

  EXPECT_FALSE(future.Get());
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that starting a new chat while the Gemini Actor FRE is presented
// dismisses it and does not approve the task or cancel the plan.
TEST_F(GeminiTaskApprovalHandlerTest,
       NewChatWhileFREPendingStopsActorFirstRun) {
  base::test::TestFuture<bool> future;
  ASSERT_NO_FATAL_FAILURE(DispatchPendingFRERequest(future));

  ExpectStopFRE();
  [handler_ didStartNewChat];

  EXPECT_FALSE(future.Get());
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that tapping the card approves the task right away, without presenting
// the Gemini Actor FRE, for a user who already consented.
TEST_F(GeminiTaskApprovalHandlerTest, TappingCardSkipsFREWhenConsented) {
  GrantActorConsent();
  RejectFRE();

  EXPECT_EQ(std::make_optional(true), ApproveTaskPlan());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that tapping the card presents the Gemini Actor FRE to a user who has
// not consented, and reports their answer.
TEST_F(GeminiTaskApprovalHandlerTest, TappingCardPresentsFREAndReportsAnswer) {
  ExpectFREAndReply(/*accepted=*/true);
  EXPECT_EQ(std::make_optional(true), ApproveTaskPlan());

  ExpectFREAndReply(/*accepted=*/false);
  EXPECT_EQ(std::make_optional(false), ApproveTaskPlan());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that tapping the card presents the forced Gemini Actor FRE to a user
// who already consented.
TEST_F(GeminiTaskApprovalHandlerForcedFRETest, TappingCardPresentsForcedFRE) {
  ExpectFREAndReply(/*accepted=*/false);

  EXPECT_EQ(std::make_optional(false), ApproveTaskPlan());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that tapping the card does not approve the task when the Gemini Actor
// FRE cannot be presented, for lack of a `geminiHandler`.
TEST_F(GeminiTaskApprovalHandlerTest, TappingCardFailsWithoutGeminiHandler) {
  handler_.geminiHandler = nil;

  EXPECT_EQ(std::make_optional(false), ApproveTaskPlan());
}

// Tests that granting consent does not cancel the task plan, and that the user
// is not asked again before the message starting its task.
TEST_F(GeminiTaskApprovalHandlerTest, GrantingConsentKeepsTaskPlan) {
  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/true);

  EXPECT_EQ(std::make_optional(true), ApproveTaskPlan());
  actor::FlushCurrentSequence();

  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_FALSE(SendChatMessage().shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that declining consent cancels the task plan in the conversation, and
// that the user is not asked again before the cancellation is sent.
TEST_F(GeminiTaskApprovalHandlerTest, DecliningConsentCancelsTaskPlan) {
  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/false);

  EXPECT_EQ(std::make_optional(false), ApproveTaskPlan());
  actor::FlushCurrentSequence();

  EXPECT_NSEQ(kTestCancelMessage,
              ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_EQ(std::make_optional(gemini::InputType::kText),
            ios::provider::GetLastUpdatePromptActionInputType());
  EXPECT_TRUE(ios::provider::GetLastUpdatePromptActionShouldAutoSubmit());
  RejectFRE();
  EXPECT_FALSE(SendChatMessage(kTestCancelMessage).shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that the cancellation of a declined task plan is not sent once the user
// is being asked for their consent again.
TEST_F(GeminiTaskApprovalHandlerTest, DropsUnsentCancellationWhenAskingAgain) {
  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/false);
  ASSERT_EQ(std::make_optional(false), ApproveTaskPlan());

  ExpectFREAndCaptureCompletion();
  ASSERT_EQ(std::nullopt, ApproveTaskPlan());
  actor::FlushCurrentSequence();

  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that once the cancellation of a declined task plan is sent, messages
// are sent without asking for consent until another plan is shown.
TEST_F(GeminiTaskApprovalHandlerTest, AsksAgainForNextTaskPlanAfterDeclining) {
  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/false);
  ASSERT_TRUE(SendChatMessage().shouldConsume);
  ASSERT_FALSE(SendChatMessage(kTestCancelMessage).shouldConsume);
  EXPECT_FALSE(SendChatMessage().shouldConsume);

  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/false);
  EXPECT_TRUE(SendChatMessage().shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that the user can cancel a task plan by typing it, without being asked
// for their consent.
TEST_F(GeminiTaskApprovalHandlerTest,
       SendsTypedCancellationWithoutAskingForConsent) {
  ShowTaskPlan();
  RejectFRE();

  EXPECT_FALSE(SendChatMessage(@"cancel").shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that an SDK error dismissing the Gemini Actor FRE neither cancels the
// task plan nor sends the message it was presented for, and that the user is
// asked again before their next message.
TEST_F(GeminiTaskApprovalHandlerTest,
       AsksAgainAfterErrorDismissesFREPresentedBeforeMessage) {
  ShowTaskPlan();
  ExpectFREAndCaptureCompletion();
  ASSERT_TRUE(SendChatMessage().shouldConsume);

  ExpectStopFRE();
  [handler_ didReceiveErrorForConversationID:kTestConversationID];
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());

  ExpectFREAndReply(/*accepted=*/true);
  EXPECT_TRUE(SendChatMessage().shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that messages are sent without asking for consent as long as no task
// plan was shown.
TEST_F(GeminiTaskApprovalHandlerTest, SendsMessageBeforeAnyTaskPlan) {
  RejectFRE();

  EXPECT_FALSE(SendChatMessage().shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that once a task plan is shown to a user who has not consented, their
// next message is consumed while the Gemini Actor FRE is presented, then sent
// again once they answer, and that they are not asked for the next messages.
TEST_F(GeminiTaskApprovalHandlerTest,
       AsksForConsentBeforeMessageFollowingTaskPlan) {
  ShowTaskPlan();
  ExpectFREAndCaptureCompletion();

  EXPECT_TRUE(SendChatMessage().shouldConsume);
  ASSERT_EQ(1u, fre_completions_.count);
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());

  fre_completions_.lastObject(YES);
  actor::FlushCurrentSequence();

  EXPECT_NSEQ(kTestChatMessage,
              ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_EQ(std::make_optional(gemini::InputType::kText),
            ios::provider::GetLastUpdatePromptActionInputType());
  EXPECT_TRUE(ios::provider::GetLastUpdatePromptActionShouldAutoSubmit());
  RejectFRE();
  EXPECT_FALSE(SendChatMessage().shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that declining consent before a message cancels the task plan instead
// of sending that message.
TEST_F(GeminiTaskApprovalHandlerTest,
       DecliningBeforeMessageCancelsTaskPlanInstead) {
  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/false);

  EXPECT_TRUE(SendChatMessage().shouldConsume);
  actor::FlushCurrentSequence();

  EXPECT_NSEQ(kTestCancelMessage,
              ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a user who already consented is not asked before the message
// following a task plan.
TEST_F(GeminiTaskApprovalHandlerTest, DoesNotAskBeforeMessageWhenConsented) {
  GrantActorConsent();
  RejectFRE();

  ShowTaskPlan();

  EXPECT_FALSE(SendChatMessage().shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that messages pass through once consent is granted, even if the pending
// FRE request was abandoned before completing.
TEST_F(GeminiTaskApprovalHandlerTest,
       PassesMessageThroughWhenConsentGrantedBeforeNextMessage) {
  ShowTaskPlan();
  ExpectFREAndCaptureCompletion();
  ASSERT_TRUE(SendChatMessage().shouldConsume);

  GrantActorConsent();
  ExpectStopFRE();
  [handler_ didReceiveErrorForConversationID:kTestConversationID];
  RejectFRE();

  EXPECT_FALSE(SendChatMessage().shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a pending task plan only gates messages and forced-FRE approvals
// in the conversation that showed it.
TEST_F(GeminiTaskApprovalHandlerForcedFRETest,
       ScopesShownTaskPlanToConversation) {
  ShowTaskPlan();
  ExpectFREAndCaptureCompletion();

  EXPECT_FALSE(SendChatMessage(kTestChatMessage, gemini::InputType::kText,
                               kOtherConversationID)
                   .shouldConsume);
  EXPECT_FALSE(SendChatMessage(kTestCancelMessage, gemini::InputType::kText,
                               kOtherConversationID)
                   .shouldConsume);
  EXPECT_TRUE([handler_ takeApprovalForConversationID:kOtherConversationID]
                  .has_value());
  EXPECT_EQ(0u, fre_completions_.count);

  EXPECT_TRUE(SendChatMessage().shouldConsume);
  EXPECT_EQ(1u, fre_completions_.count);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that starting a new chat drops the task plan of the previous
// conversation, so that the user is not asked before their next message.
TEST_F(GeminiTaskApprovalHandlerTest, NewChatForgetsShownTaskPlan) {
  ShowTaskPlan();
  RejectFRE();

  [handler_ didStartNewChat];

  EXPECT_FALSE(SendChatMessage().shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that forcing the Gemini Actor FRE still asks before the message
// following a task plan for a user who already consented, and does not loop on
// the resent message once they accept.
TEST_F(GeminiTaskApprovalHandlerForcedFRETest,
       AsksForConsentBeforeMessageFollowingTaskPlanWhenFREForced) {
  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/true);

  EXPECT_TRUE(SendChatMessage().shouldConsume);
  actor::FlushCurrentSequence();

  EXPECT_NSEQ(kTestChatMessage,
              ios::provider::GetLastUpdatePromptActionPrompt());
  RejectFRE();
  EXPECT_FALSE(SendChatMessage().shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that asking for another response drops the task plan of the replaced
// one, so that the user is not asked before their next message.
TEST_F(GeminiTaskApprovalHandlerTest, RetryForgetsShownTaskPlan) {
  ShowTaskPlan();
  RejectFRE();

  [handler_ didRetryLastRequest];

  EXPECT_FALSE(SendChatMessage().shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that asking for another response while the Gemini Actor FRE is
// presented dismisses it without cancelling, and drops any queued resend.
TEST_F(GeminiTaskApprovalHandlerTest, RetryAbandonsPendingFREAndQueuedMessage) {
  ShowTaskPlan();
  base::test::TestFuture<bool> future;
  ASSERT_NO_FATAL_FAILURE(DispatchPendingFRERequest(future));

  ExpectStopFRE();
  [handler_ didRetryLastRequest];
  EXPECT_FALSE(future.Get());
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());

  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/true);
  ASSERT_TRUE(SendChatMessage().shouldConsume);
  [handler_ didRetryLastRequest];
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a forced Gemini Actor FRE is presented once per task plan, whether
// the user declines or accepts, and that accepting it lets the task start.
TEST_F(GeminiTaskApprovalHandlerForcedFRETest,
       AsksOncePerTaskPlanWhenFREForced) {
  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/false);
  EXPECT_TRUE(SendChatMessage().shouldConsume);
  EXPECT_FALSE(SendChatMessage(kTestCancelMessage).shouldConsume);
  EXPECT_FALSE(SendChatMessage().shouldConsume);

  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/true);
  EXPECT_TRUE(SendChatMessage().shouldConsume);
  EXPECT_FALSE(SendChatMessage().shouldConsume);
  EXPECT_TRUE(
      [handler_ takeApprovalForConversationID:kTestConversationID].has_value());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a stale FRE completion arriving after `didStartNewChat` sends
// nothing in the new chat.
TEST_F(GeminiTaskApprovalHandlerTest, IgnoresStaleFRECompletionAfterNewChat) {
  ShowTaskPlan();
  ExpectFREAndCaptureCompletion();
  ASSERT_TRUE(SendChatMessage().shouldConsume);
  ASSERT_EQ(1u, fre_completions_.count);

  [handler_ didStartNewChat];

  fre_completions_.lastObject(NO);
  actor::FlushCurrentSequence();

  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a stale FRE completion arriving after `disconnect` reports `NO`.
TEST_F(GeminiTaskApprovalHandlerTest,
       IgnoresStaleFRECompletionAfterDisconnect) {
  base::test::TestFuture<bool> future;
  ASSERT_NO_FATAL_FAILURE(DispatchPendingFRERequest(future));

  [handler_ disconnect];
  fre_completions_.lastObject(YES);

  EXPECT_FALSE(future.Get());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a queued message resend is cancelled if `didStartNewChat` or
// `disconnect` runs before the posted task executes.
TEST_F(GeminiTaskApprovalHandlerTest,
       CancelsQueuedResendOnNewChatAndDisconnect) {
  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/true);
  ASSERT_TRUE(SendChatMessage().shouldConsume);
  [handler_ didStartNewChat];
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());

  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/true);
  ASSERT_TRUE(SendChatMessage().shouldConsume);
  [handler_ disconnect];
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a second message arriving while the FRE is presented takes over
// from the first one, which is not mistaken for the user declining.
TEST_F(GeminiTaskApprovalHandlerTest,
       SecondMessageWhileFREPendingReplacesFirst) {
  ShowTaskPlan();
  ExpectFREAndCaptureCompletion();
  ASSERT_TRUE(SendChatMessage(@"Foo").shouldConsume);
  ASSERT_EQ(1u, fre_completions_.count);

  ExpectFREAndCaptureCompletion();
  EXPECT_TRUE(SendChatMessage(@"Bar").shouldConsume);
  ASSERT_EQ(2u, fre_completions_.count);
  fre_completions_.firstObject(NO);
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());

  fre_completions_.lastObject(YES);
  actor::FlushCurrentSequence();
  EXPECT_NSEQ(@"Bar", ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

}  // namespace
