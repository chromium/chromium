// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_actuation_handler.h"

#import <algorithm>
#import <optional>
#import <set>
#import <string>
#import <vector>

#import "base/debug/dump_without_crashing.h"
#import "base/functional/callback_helpers.h"
#import "base/ios/block_types.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/actor/core/task_source_info.h"
#import "components/actor/public/mojom/actor_types.mojom.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_browser_agent.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service_factory.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_lifecycle_observer.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_options.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/actor/public/host_suffix.h"
#import "ios/chrome/browser/intelligence/actor/test/fake_actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/test/fake_enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_test_utils.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_actuation_data_types.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_chat_message_data_types.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/actor_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/tab_insertion/model/tab_insertion_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/providers/intelligence/proto_wrappers/test_page_context_wrapper_api.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"
#import "url/origin.h"
#import "url/url_constants.h"

// Test observer forwarding `ActorService` task lifecycle notifications.
@interface TestActorTaskLifecycleObserver
    : NSObject <ActorTaskLifecycleObserver>

// Invoked when a task starts.
@property(nonatomic, copy) void (^onStart)
    (actor::ActorTaskId taskID, const actor::TaskSourceInfo& sourceInfo);

// Invoked when a task stops.
@property(nonatomic, copy) void (^onStop)(actor::ActorTaskId taskID);

// Final state of the last stopped task.
@property(nonatomic, readonly) std::optional<actor::ActorTaskState> finalState;

// IDs of tasks that started and have not yet stopped.
@property(nonatomic, readonly) const std::set<actor::ActorTaskId>& liveTaskIDs;

@end

@implementation TestActorTaskLifecycleObserver {
  // IDs of currently live tasks.
  std::set<actor::ActorTaskId> _liveTaskIDs;
}

- (const std::set<actor::ActorTaskId>&)liveTaskIDs {
  return _liveTaskIDs;
}

- (void)actorServiceDidStartTaskWithID:(actor::ActorTaskId)taskID
                            sourceInfo:
                                (const actor::TaskSourceInfo&)sourceInfo {
  _liveTaskIDs.insert(taskID);
  if (_onStart) {
    _onStart(taskID, sourceInfo);
  }
}

- (void)actorServiceDidStopTaskWithID:(actor::ActorTaskId)taskID
                           sourceInfo:(const actor::TaskSourceInfo&)sourceInfo
                           finalState:(actor::ActorTaskState)finalState {
  _liveTaskIDs.erase(taskID);
  _finalState = finalState;
  if (_onStop) {
    _onStop(taskID);
  }
}

@end

namespace ios::provider {
void SetNavigationConfirmationCallback(
    void (^callback)(AuthenticationService* authentication_service,
                     NSString* conversation_id,
                     const url::Origin& destination_origin,
                     GeminiNavigationConfirmationCallback completion));
void SetStopGeminiResponseCallback(void (^callback)(NSString* conversation_id));
std::optional<gemini::InputType> GetLastUpdatePromptActionInputType();
NSString* GetLastUpdatePromptActionPrompt();
BOOL GetLastUpdatePromptActionShouldAutoSubmit();
}  // namespace ios::provider

namespace {

// Completion blocks for Gemini actuation delegate requests.
using CreateTaskCompletionBlock = void (^)(GeminiCreateTaskResponse* response);
using ActuationCompletionBlock = void (^)(GeminiActuationResponse* response);

// The serialized identifier of the fixture's fake WebState.
constexpr int32_t kFakeWebStateID = 123;

// The serialized identifier of a secondary fake WebState.
constexpr int32_t kOtherFakeWebStateID = 456;

// Message carried by the confirmation yield actions under test.
NSString* const kConfirmationMessage = @"Please confirm this purchase.";

// Message carried by the clarification yield actions under test.
NSString* const kClarificationMessage = @"Which Mercury do you mean?";

// Message carried by the user takeover yield actions under test.
NSString* const kTakeoverMessage = @"Enter your payment details.";

// Test task title and chat message constants.
NSString* const kTestTaskTitle = @"Test Task";
NSString* const kTestChatMessage = @"Start task";
NSString* const kTestCancelMessage = @"Cancel";
NSString* const kTestSessionID = @"session_id";
NSString* const kTestConversationID = @"conversation_id";
NSString* const kOtherConversationID = @"other_conversation";

class GeminiActuationHandlerTest : public PlatformTest {
 public:
  GeminiActuationHandlerTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(actor::ActorServiceFactory::GetInstance(),
                              actor::ActorServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = std::move(builder).Build();
    profile_->GetPrefs()->SetBoolean(prefs::kIOSGeminiActorConsent, true);
    actor_service_ = actor::ActorServiceFactory::GetForProfile(profile_.get());
    authentication_service_ =
        AuthenticationServiceFactory::GetForProfile(profile_.get());

    browser_ = std::make_unique<TestBrowser>(profile_.get());
    mock_actor_overlay_handler_ =
        OCMProtocolMock(@protocol(ActorOverlayCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_actor_overlay_handler_
                     forProtocol:@protocol(ActorOverlayCommands)];
    BrowserList* browser_list =
        BrowserListFactory::GetForProfile(profile_.get());
    browser_list->AddBrowser(browser_.get());
    ActorBrowserAgent::CreateForBrowser(browser_.get());

    auto fake_web_state = std::make_unique<web::FakeWebState>(
        web::WebStateID::FromSerializedValue(kFakeWebStateID));
    fake_web_state->SetWebFramesManager(
        web::ContentWorld::kPageContentWorld,
        std::make_unique<web::FakeWebFramesManager>());
    fake_web_state->SetWebFramesManager(
        web::ContentWorld::kIsolatedWorld,
        std::make_unique<web::FakeWebFramesManager>());
    // A tab showing no page: a task stays on it whatever its first action.
    fake_web_state->SetCurrentURL(GURL(url::kAboutBlankURL));
    fake_web_state_ = fake_web_state.get();

    browser_->GetWebStateList()->InsertWebState(
        std::move(fake_web_state),
        WebStateList::InsertionParams::AtIndex(0).Activate());
    created_handlers_ = [NSPointerArray weakObjectsPointerArray];
  }

  ~GeminiActuationHandlerTest() override {
    // Disconnect handlers that may still be retained by `PlatformTest`'s
    // autorelease pool before `profile_` destroys `actor_service_`.
    for (GeminiActuationHandler* handler in created_handlers_.allObjects) {
      [handler disconnect];
    }
    created_handlers_ = nil;
    ios::provider::ResetGemini();
    authentication_service_ = nullptr;
    actor_service_ = nullptr;
  }

 protected:
  GeminiActuationHandler* CreateHandler() {
    return CreateHandlerWithPolicyChecker(&policy_checker_);
  }

  GeminiActuationHandler* CreateHandler(
      AuthenticationService* authentication_service) {
    return CreateHandler(&policy_checker_, authentication_service);
  }

  GeminiActuationHandler* CreateHandlerWithPolicyChecker(
      actor::EnterprisePolicyChecker* policy_checker) {
    return CreateHandler(policy_checker, authentication_service_);
  }

  GeminiActuationHandler* CreateHandler(
      actor::EnterprisePolicyChecker* policy_checker,
      AuthenticationService* authentication_service) {
    GeminiActuationHandler* handler = [[GeminiActuationHandler alloc]
         initWithActorService:actor_service_
                policyChecker:policy_checker
                  prefService:profile_->GetPrefs()
                 webStateList:browser_->GetWebStateList()
        authenticationService:authentication_service
                    browserId:ActorBrowserAgent::FromBrowser(browser_.get())
                                  ->browser_id()];
    [created_handlers_ addPointer:(__bridge void*)handler];
    return handler;
  }

  // Returns an action that does not call for a new tab.
  optimization_guide::proto::Action MakeWaitAction() {
    optimization_guide::proto::Action action;
    action.mutable_wait()->set_wait_time_ms(0);
    return action;
  }

  // Returns a `Navigate` action.
  optimization_guide::proto::Action MakeNavigateAction() {
    optimization_guide::proto::Action action;
    action.mutable_navigate()->set_url("https://example.com");
    return action;
  }

  // Dispatches `action` to the task of `kTestConversationID` on `handler`, and
  // returns the response.
  GeminiActuationResponse* DispatchActionAndWait(
      GeminiActuationHandler* handler,
      const optimization_guide::proto::Action& action) {
    GeminiActuationRequest* request = [[GeminiActuationRequest alloc]
        initWithActionProtos:@[ SerializeProtoToNSData(action) ]
                  taskUpdate:@"Update"
                 yieldAction:nil
              conversationID:kTestConversationID];
    base::test::TestFuture<GeminiActuationResponse*> future;
    [handler dispatchActuationRequest:request
                      completionBlock:GetCompletionBlock(future)];
    return future.Get();
  }

  // Dispatches `action_protos` to the task of `kTestConversationID` on
  // `handler`, and returns the response.
  GeminiActuationResponse* DispatchActionProtosAndWait(
      GeminiActuationHandler* handler,
      NSArray<NSData*>* action_protos) {
    GeminiActuationRequest* request = [[GeminiActuationRequest alloc]
        initWithActionProtos:action_protos
                  taskUpdate:@"Update"
                 yieldAction:nil
              conversationID:kTestConversationID];
    base::test::TestFuture<GeminiActuationResponse*> future;
    [handler dispatchActuationRequest:request
                      completionBlock:GetCompletionBlock(future)];
    return future.Get();
  }

  // Simulates intercepting an outgoing user chat message on `handler`.
  GeminiChatMessageResponse* SendChatMessage(
      GeminiActuationHandler* handler,
      NSString* text = kTestChatMessage,
      NSString* conversation_id = kTestConversationID) {
    GeminiChatMessageRequest* request =
        [[GeminiChatMessageRequest alloc] initWithText:text
                                             sessionID:kTestSessionID
                                        conversationID:conversation_id];
    __block GeminiChatMessageResponse* response = nil;
    [handler handleChatMessageRequest:request
                           completion:^(GeminiChatMessageResponse* result) {
                             response = result;
                           }];
    EXPECT_NE(nil, response);
    return response;
  }

  // Inserts a second `FakeWebState` with `kOtherFakeWebStateID` at index 1.
  void InsertOtherWebState(bool activate) {
    browser_->GetWebStateList()->InsertWebState(
        std::make_unique<web::FakeWebState>(
            web::WebStateID::FromSerializedValue(kOtherFakeWebStateID)),
        WebStateList::InsertionParams::AtIndex(1).Activate(activate));
  }

  // Registers `observer` with `actor_service_` and removes it on destruction.
  [[nodiscard]] base::ScopedClosureRunner AddTaskLifecycleObserver(
      TestActorTaskLifecycleObserver* observer) {
    actor_service_->AddTaskLifecycleObserver(observer);
    return base::ScopedClosureRunner(base::BindOnce(
        [](actor::ActorService* service,
           TestActorTaskLifecycleObserver* task_observer) {
          service->RemoveTaskLifecycleObserver(task_observer);
        },
        actor_service_, observer));
  }

  // Simulates confirming the Start Task card and creating a task on `handler`.
  actor::ActorTaskId CreateTask(
      GeminiActuationHandler* handler,
      NSString* conversation_id = kTestConversationID) {
    TestActorTaskLifecycleObserver* observer =
        [[TestActorTaskLifecycleObserver alloc] init];
    base::test::TestFuture<actor::ActorTaskId, actor::TaskSourceInfo>
        start_future;
    observer.onStart = base::CallbackToBlock(
        start_future
            .GetCallback<actor::ActorTaskId, const actor::TaskSourceInfo&>());
    base::ScopedClosureRunner remove_observer =
        AddTaskLifecycleObserver(observer);

    SendChatMessage(handler);
    GeminiCreateTaskRequest* request =
        [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                        conversationID:conversation_id];
    if (!DispatchCreateTaskRequest(handler, request)) {
      ADD_FAILURE() << "DispatchCreateTaskRequest failed.";
      return actor::ActorTaskId();
    }
    if (!start_future.Wait()) {
      ADD_FAILURE() << "Timed out waiting for task start.";
      return actor::ActorTaskId();
    }
    return start_future.Get<0>();
  }

  // Dispatches `CreateTask` on `handler` for `conversation_id` without
  // notifying `didSendChatMessageWithInputType:`, returning the created task's
  // pre-approved sensitive sites (or `std::nullopt` on failure).
  std::optional<std::vector<actor::HostSuffix>>
  DispatchCreateTaskAndGetSensitiveSites(GeminiActuationHandler* handler,
                                         NSString* conversation_id) {
    TestActorTaskLifecycleObserver* observer =
        [[TestActorTaskLifecycleObserver alloc] init];
    base::test::TestFuture<actor::ActorTaskId, actor::TaskSourceInfo>
        start_future;
    observer.onStart = base::CallbackToBlock(
        start_future
            .GetCallback<actor::ActorTaskId, const actor::TaskSourceInfo&>());
    base::ScopedClosureRunner remove_observer =
        AddTaskLifecycleObserver(observer);

    GeminiCreateTaskRequest* request =
        [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                        conversationID:conversation_id];
    if (!DispatchCreateTaskRequest(handler, request) || !start_future.Wait()) {
      return std::nullopt;
    }

    return actor_service_->GetTaskPreapprovedSensitiveSitesForTesting(
        start_future.Get<0>());
  }

  // Calls `dispatchCreateTaskRequest:completionBlock:` and returns whether
  // creation succeeded.
  bool DispatchCreateTaskRequest(GeminiActuationHandler* handler,
                                 GeminiCreateTaskRequest* request) {
    base::test::TestFuture<GeminiCreateTaskResponse*> future;
    [handler dispatchCreateTaskRequest:request
                       completionBlock:GetCreateTaskCompletionBlock(future)];
    GeminiCreateTaskResponse* response = future.Get();
    EXPECT_NE(nil, response);
    return response.success;
  }

  // Returns a block that populates `future` with the create-task response.
  CreateTaskCompletionBlock GetCreateTaskCompletionBlock(
      base::test::TestFuture<GeminiCreateTaskResponse*>& future) {
    return base::CallbackToBlock(future.GetCallback());
  }

  // Returns a block that populates `future` with the actuation response.
  ActuationCompletionBlock GetCompletionBlock(
      base::test::TestFuture<GeminiActuationResponse*>& future) {
    return base::CallbackToBlock(future.GetCallback());
  }

  // Dispatches a yield with `reason` and expects it to be rejected, leaving the
  // task untouched.
  void TestYieldReasonRejected(GeminiYieldReason reason) {
    GeminiActuationHandler* handler = CreateHandler();
    CreateTask(handler);

    GeminiYieldAction* yield_action =
        [[GeminiYieldAction alloc] initWithReason:reason];
    GeminiActuationRequest* request = [[GeminiActuationRequest alloc]
        initWithActionProtos:nil
                  taskUpdate:nil
                 yieldAction:yield_action
              conversationID:kTestConversationID];

    base::test::TestFuture<GeminiActuationResponse*> future;
    [handler dispatchActuationRequest:request
                      completionBlock:GetCompletionBlock(future)];

    GeminiActuationResponse* response = future.Get();
    ASSERT_NE(nil, response);
    EXPECT_EQ(actor::mojom::ActionResultCode::kNotImplemented,
              response.resultCode);
    // Drain any posted `ActorService` command, as none is observable when the
    // task is left untouched.
    actor::FlushCurrentSequence();
    EXPECT_EQ(actor::ActorTaskState::kInit,
              actor_service_->GetActiveTaskState());
  }

  // Returns a yield request for `reason` carrying `message`.
  GeminiActuationRequest* CreateYieldRequest(GeminiYieldReason reason,
                                             NSString* message) {
    GeminiYieldAction* yield_action =
        [[GeminiYieldAction alloc] initWithReason:reason];
    yield_action.messageToUser = message;
    return [[GeminiActuationRequest alloc]
        initWithActionProtos:nil
                  taskUpdate:nil
                 yieldAction:yield_action
              conversationID:kTestConversationID];
  }

  // Returns a `kClarification` yield request carrying `message`.
  GeminiActuationRequest* CreateClarificationRequest(NSString* message) {
    return CreateYieldRequest(GeminiYieldReason::kClarification, message);
  }

  // Returns a `kConfirmation` yield request carrying `message` and optional
  // `suggested_responses`.
  GeminiActuationRequest* CreateConfirmationRequest(
      NSString* message,
      NSArray<NSString*>* suggested_responses = nil) {
    GeminiActuationRequest* request =
        CreateYieldRequest(GeminiYieldReason::kConfirmation, message);
    request.yieldAction.suggestedResponses = suggested_responses;
    return request;
  }

  // Registers a fake intervention delegate for `task_id` and dispatches a
  // `kConfirmation` yield request carrying `message` and optional
  // `suggested_responses`. The request stays pending until the returned
  // delegate's completion handler runs.
  FakeActorTaskInterventionDelegate* DispatchConfirmationRequest(
      GeminiActuationHandler* handler,
      actor::ActorTaskId task_id,
      NSString* message,
      base::test::TestFuture<GeminiActuationResponse*>& future,
      NSArray<NSString*>* suggested_responses = nil) {
    FakeActorTaskInterventionDelegate* delegate =
        [[FakeActorTaskInterventionDelegate alloc] init];
    actor_service_->SetTaskInterventionDelegate(task_id, delegate);
    [handler dispatchActuationRequest:CreateConfirmationRequest(
                                          message, suggested_responses)
                      completionBlock:GetCompletionBlock(future)];
    // Wait until the prompt is shown or the request is answered.
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return delegate.hasPendingUserIntervention || future.IsReady();
    }));
    return delegate;
  }

  // Registers a fake intervention delegate for `task_id`, writes it to
  // `*out_delegate`, dispatches a `kUserTakeover` yield request carrying
  // `message` (may be nil), and returns whether the delegate was notified or
  // `future` settled before timing out.
  [[nodiscard]] bool DispatchUserTakeoverRequest(
      GeminiActuationHandler* handler,
      actor::ActorTaskId task_id,
      NSString* message,
      base::test::TestFuture<GeminiActuationResponse*>& future,
      FakeActorTaskInterventionDelegate* __strong* out_delegate) {
    FakeActorTaskInterventionDelegate* delegate =
        [[FakeActorTaskInterventionDelegate alloc] init];
    actor_service_->SetTaskInterventionDelegate(task_id, delegate);
    [handler
        dispatchActuationRequest:CreateYieldRequest(
                                     GeminiYieldReason::kUserTakeover, message)
                 completionBlock:GetCompletionBlock(future)];
    *out_delegate = delegate;
    return base::test::RunUntil([&]() {
      return delegate.requestUserTakeoverCalled || future.IsReady();
    });
  }

  // Verifies that `response` reports an answered interrupt with
  // `expected_user_response` along with an observation of the fixture's
  // WebState.
  void ExpectAnsweredResponse(GeminiActuationResponse* response,
                              NSString* expected_user_response) {
    ASSERT_NE(nil, response);
    EXPECT_EQ(actor::mojom::ActionResultCode::kOk, response.resultCode);
    EXPECT_NSEQ(expected_user_response, response.userResponse);
    ASSERT_NE(nil, response.serializedActionsResult);
    optimization_guide::proto::ActionsResult actions_result;
    ASSERT_TRUE(actions_result.ParseFromArray(
        [response.serializedActionsResult bytes],
        [response.serializedActionsResult length]));
    EXPECT_EQ(static_cast<int32_t>(actor::mojom::ActionResultCode::kOk),
              actions_result.action_result());
    ASSERT_EQ(1, actions_result.tabs_size());
    EXPECT_EQ(kFakeWebStateID, actions_result.tabs(0).id());
  }

  // Records every `conversation_id` passed to `StopGeminiResponse()`, and
  // appends `"stop_response"` to `events` when provided.
  NSMutableArray<NSString*>* RecordStopGeminiResponseCalls(
      NSMutableArray<NSString*>* events = nil) {
    NSMutableArray<NSString*>* stopped_conversations = [NSMutableArray array];
    ios::provider::SetStopGeminiResponseCallback(^(NSString* conversation_id) {
      [events addObject:@"stop_response"];
      [stopped_conversations addObject:[conversation_id copy] ?: @""];
    });
    return stopped_conversations;
  }

  // Runs `trigger` while observing `actor_service_`, waits until `task_id`
  // stops, and flushes pending tasks on the current sequence.
  void ExpectTaskStopsAfter(actor::ActorTaskId task_id,
                            ProceduralBlock trigger) {
    TestActorTaskLifecycleObserver* observer =
        [[TestActorTaskLifecycleObserver alloc] init];
    base::test::TestFuture<actor::ActorTaskId> stop_future;
    observer.onStop = base::CallbackToBlock(stop_future.GetCallback());
    base::ScopedClosureRunner remove_observer =
        AddTaskLifecycleObserver(observer);
    trigger();
    EXPECT_EQ(task_id, stop_future.Get());
    actor::FlushCurrentSequence();
  }

  // Stops `task_id` with `reason`, waits for the stop notification, and flushes
  // pending tasks on the current sequence.
  void StopTaskAndWait(actor::ActorTaskId task_id,
                       actor::ActorTaskStoppedReason reason) {
    actor::ActorService* service = actor_service_.get();
    ExpectTaskStopsAfter(task_id, ^{
      service->StopTask(task_id, reason);
    });
  }

  base::test::ScopedFeatureList scoped_feature_list_{kActorTools};
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  actor::NullEnterprisePolicyChecker policy_checker_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<actor::ActorService> actor_service_;
  raw_ptr<AuthenticationService> authentication_service_;
  id<ActorOverlayCommands> mock_actor_overlay_handler_;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<web::FakeWebState> fake_web_state_;
  NSPointerArray* created_handlers_;
};

// Tests that a GeminiActuationHandler can be initialized.
TEST_F(GeminiActuationHandlerTest, Initialization) {
  ASSERT_NE(nullptr, actor_service_);
  GeminiActuationHandler* handler = CreateHandler();
  EXPECT_NE(nil, handler);
}

// Tests that `dispatchCreateTaskRequest:completionBlock:` creates a valid task.
TEST_F(GeminiActuationHandlerTest, CreateTask) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  EXPECT_FALSE(task_id.is_null());
}

// Tests that `dispatchCreateTaskRequest:completionBlock:` attaches the task to
// the tab that was active when `handleChatMessageRequest:completion:` was
// called, even if the user switches tabs before the task is created.
TEST_F(GeminiActuationHandlerTest,
       CreateTask_AttachesToRememberedTabAfterTabSwitch) {
  ActorTabHelper::CreateForWebState(fake_web_state_);
  GeminiActuationHandler* handler = CreateHandler();

  // Send a chat message while `fake_web_state_` (`kFakeWebStateID`) is active.
  SendChatMessage(handler);

  // Insert and activate a second tab before the server creates the task.
  auto other_web_state = std::make_unique<web::FakeWebState>(
      web::WebStateID::FromSerializedValue(kOtherFakeWebStateID));
  web::FakeWebState* other_web_state_ptr = other_web_state.get();
  ActorTabHelper::CreateForWebState(other_web_state_ptr);
  browser_->GetWebStateList()->InsertWebState(
      std::move(other_web_state),
      WebStateList::InsertionParams::AtIndex(1).Activate());
  ASSERT_EQ(other_web_state_ptr,
            browser_->GetWebStateList()->GetActiveWebState());

  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  ASSERT_TRUE(DispatchCreateTaskRequest(handler, create_request));

  EXPECT_EQ(actor::ActorControlState::kActorControlled,
            ActorTabHelper::FromWebState(fake_web_state_)->GetControlState());
  EXPECT_EQ(
      actor::ActorControlState::kInactive,
      ActorTabHelper::FromWebState(other_web_state_ptr)->GetControlState());
  [handler disconnect];
}

// Tests that `dispatchCreateTaskRequest:completionBlock:` fails when no prior
// chat message was intercepted.
TEST_F(GeminiActuationHandlerTest, CreateTask_FailsWithoutPriorChatMessage) {
  GeminiActuationHandler* handler = CreateHandler();
  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  EXPECT_FALSE(DispatchCreateTaskRequest(handler, create_request));
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
}

// Tests that `dispatchCreateTaskRequest:completionBlock:` fails and does not
// fall back to the currently active tab when the remembered tab has been
// closed.
TEST_F(GeminiActuationHandlerTest, CreateTask_FailsWhenRememberedTabClosed) {
  GeminiActuationHandler* handler = CreateHandler();

  // Send a chat message while `fake_web_state_` (`kFakeWebStateID`) is active.
  SendChatMessage(handler);

  // Insert a second tab and close the remembered tab before task creation.
  auto other_web_state = std::make_unique<web::FakeWebState>(
      web::WebStateID::FromSerializedValue(kOtherFakeWebStateID));
  web::WebState* other_web_state_ptr = other_web_state.get();
  browser_->GetWebStateList()->InsertWebState(
      std::move(other_web_state),
      WebStateList::InsertionParams::AtIndex(1).Activate());
  fake_web_state_ = nullptr;
  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kUserAction);
  ASSERT_EQ(other_web_state_ptr,
            browser_->GetWebStateList()->GetActiveWebState());

  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  EXPECT_FALSE(DispatchCreateTaskRequest(handler, create_request));
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());

  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Update"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];
  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
}

// Tests that chat messages are not consumed when there is no task.
TEST_F(GeminiActuationHandlerTest, HandleChatMessageRequest_NoTask) {
  GeminiActuationHandler* handler = CreateHandler();
  GeminiChatMessageResponse* response = SendChatMessage(handler);
  ASSERT_NE(nil, response);
  EXPECT_FALSE(response.shouldConsume);
}

// Tests that chat messages are not consumed while a task is active but has no
// pending clarification request.
TEST_F(GeminiActuationHandlerTest, HandleChatMessageRequest_ActiveTask) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  ASSERT_FALSE(task_id.is_null());
  GeminiChatMessageResponse* response = SendChatMessage(handler);
  ASSERT_NE(nil, response);
  EXPECT_FALSE(response.shouldConsume);
}

// Tests that `dispatchActuationRequest` correctly injects the active tab ID
// into an action proto lacking `tab_id`.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_InjectsTabId) {
  GeminiActuationHandler* handler = CreateHandler();

  // Activate the fake web state (index 0).
  browser_->GetWebStateList()->ActivateWebStateAt(0);

  CreateTask(handler);

  // Create a ClickAction proto without a tab_id.
  optimization_guide::proto::Action action;
  auto* click = action.mutable_click();
  click->mutable_target()->mutable_coordinate()->set_x(50);
  click->mutable_target()->mutable_coordinate()->set_y(50);
  click->set_click_type(optimization_guide::proto::ClickAction::LEFT);
  click->set_click_count(optimization_guide::proto::ClickAction::SINGLE);

  NSData* data = SerializeProtoToNSData(action);

  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[ data ]
                                                taskUpdate:@"Update"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  ASSERT_NE(nil, response.serializedActionsResult);
  optimization_guide::proto::ActionsResult actions_result;
  EXPECT_TRUE(
      actions_result.ParseFromArray([response.serializedActionsResult bytes],
                                    [response.serializedActionsResult length]));

  // If the tab ID injection succeeded, the Actor Tool Factory will
  // successfully resolve the tab (finding our active fake WebState with ID
  // 123), and not failing with an invalid arguments error due to a missing
  // tab ID.
  std::string invalid_args_error =
      actor::GetToolExecutionResultMessage(actor::ToolExecutionResult(
          actor::mojom::ActionResultCode::kArgumentsInvalid));
  EXPECT_NE(actions_result.error_message(), invalid_args_error);
}

// Tests that `dispatchActuationRequest` correctly sets the error code returned
// by the tool execution.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_FailureCodePropagated) {
  UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser_.get());
  UrlLoadingBrowserAgent::CreateForBrowser(browser_.get());

  GeminiActuationHandler* handler = CreateHandler();

  CreateTask(handler);
  // Settle the task on the tab before marking it unrealized so the subsequent
  // navigation runs on this tab instead of opening a new one.
  EXPECT_NE(nil, DispatchActionAndWait(handler, MakeWaitAction()));
  fake_web_state_->SetIsRealized(false);

  optimization_guide::proto::Action action;
  auto* navigate = action.mutable_navigate();
  navigate->set_tab_id(123);
  navigate->set_url("https://example.com");

  NSData* data = SerializeProtoToNSData(action);

  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[ data ]
                                                taskUpdate:@"Update"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kNavigateFailedToStart,
            response.resultCode);

  ASSERT_NE(nil, response.serializedActionsResult);
  optimization_guide::proto::ActionsResult actions_result;
  EXPECT_TRUE(
      actions_result.ParseFromArray([response.serializedActionsResult bytes],
                                    [response.serializedActionsResult length]));
  EXPECT_EQ(actions_result.action_result(),
            static_cast<int32_t>(
                actor::mojom::ActionResultCode::kNavigateFailedToStart));
  EXPECT_EQ(actions_result.index_of_failed_action(), 0);
}

// Tests that `dispatchActuationRequest` correctly injects the browser's window
// ID into a `CreateTab` action.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_InjectsWindowId) {
  GeminiActuationHandler* handler = CreateHandler();

  CreateTask(handler);
  // A `CreateTab` leading the first actions of a task is not executed.
  DispatchActionAndWait(handler, MakeWaitAction());
  // Create a CreateTab proto without a window_id.
  optimization_guide::proto::Action action;
  action.mutable_create_tab();

  NSData* data = SerializeProtoToNSData(action);

  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[ data ]
                                                taskUpdate:@"Update"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kNewTabCreationFailed,
            response.resultCode);

  ASSERT_NE(nil, response.serializedActionsResult);
  optimization_guide::proto::ActionsResult actions_result;
  EXPECT_TRUE(
      actions_result.ParseFromArray([response.serializedActionsResult bytes],
                                    [response.serializedActionsResult length]));

  // If window_id was injected, it should pass validation and attempt creation,
  // failing with kNewTabCreationFailed because TabInsertionBrowserAgent is
  // not present on our TestBrowser. If window_id is not injected, it will
  // fail validation with kWindowWentAway.
  std::string creation_failed_error =
      actor::GetToolExecutionResultMessage(actor::ToolExecutionResult(
          actor::mojom::ActionResultCode::kNewTabCreationFailed));
  EXPECT_EQ(actions_result.error_message(), creation_failed_error);
}

// Tests that a task whose first action navigates moves to a new tab opened
// next to the prompted tab, which it stops controlling.
TEST_F(GeminiActuationHandlerTest, FirstActions_NavigateMovesTaskToNewTab) {
  TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
  fake_web_state_->SetCurrentURL(GURL("https://prompted.test/"));
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);
  WebStateList* web_state_list = browser_->GetWebStateList();
  ASSERT_EQ(1, web_state_list->count());

  EXPECT_NE(nil, DispatchActionAndWait(handler, MakeNavigateAction()));

  ASSERT_EQ(2, web_state_list->count());
  EXPECT_EQ(fake_web_state_, web_state_list->GetWebStateAt(0));
  web::WebState* new_web_state = web_state_list->GetWebStateAt(1);
  EXPECT_EQ(new_web_state, web_state_list->GetActiveWebState());

  // The following requests act on the new tab: one acting on the prompted tab
  // would have the task control it again.
  EXPECT_NE(nil, DispatchActionAndWait(handler, MakeWaitAction()));

  // The task no longer controls the prompted tab, only the new one.
  fake_web_state_ = nullptr;
  web_state_list->CloseWebStateAt(0, WebStateList::ClosingReason::kUserAction);
  // Drain to verify closing the released prompted tab does not stop the task.
  actor::FlushCurrentSequence();
  EXPECT_NE(std::nullopt, actor_service_->GetActiveTaskState());
  web_state_list->CloseWebStateAt(0, WebStateList::ClosingReason::kUserAction);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !actor_service_->GetActiveTaskState().has_value(); }));
}

// Tests that the new tab of a task is opened in the background when the user
// left the prompted tab.
TEST_F(GeminiActuationHandlerTest, FirstActions_NewTabInBackgroundAfterSwitch) {
  TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
  fake_web_state_->SetCurrentURL(GURL("https://prompted.test/"));
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);
  WebStateList* web_state_list = browser_->GetWebStateList();
  auto other_web_state = std::make_unique<web::FakeWebState>();
  web::WebState* other_web_state_ptr = other_web_state.get();
  web_state_list->InsertWebState(
      std::move(other_web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  EXPECT_NE(nil, DispatchActionAndWait(handler, MakeNavigateAction()));

  EXPECT_EQ(3, web_state_list->count());
  EXPECT_EQ(other_web_state_ptr, web_state_list->GetActiveWebState());
}

// Tests that a request received while the task moves to a new tab is rejected,
// instead of acting on the prompted tab.
TEST_F(GeminiActuationHandlerTest, FirstActions_RequestDuringMoveRejected) {
  TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
  fake_web_state_->SetCurrentURL(GURL("https://prompted.test/"));
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  GeminiActuationRequest* request = [[GeminiActuationRequest alloc]
      initWithActionProtos:@[ SerializeProtoToNSData(MakeNavigateAction()) ]
                taskUpdate:@"Update"
               yieldAction:nil
            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> move_future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(move_future)];
  GeminiActuationResponse* response =
      DispatchActionAndWait(handler, MakeWaitAction());

  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kExecutionEngineExistingAction,
            response.resultCode);
  EXPECT_NE(nil, move_future.Get());
  EXPECT_EQ(2, browser_->GetWebStateList()->count());
}

// Tests that a `kTaskComplete` yield received while the task moves to a new
// tab still stops the task.
TEST_F(GeminiActuationHandlerTest, FirstActions_TaskCompleteDuringMove) {
  TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
  fake_web_state_->SetCurrentURL(GURL("https://prompted.test/"));
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  GeminiActuationRequest* move_request = [[GeminiActuationRequest alloc]
      initWithActionProtos:@[ SerializeProtoToNSData(MakeNavigateAction()) ]
                taskUpdate:@"Update"
               yieldAction:nil
            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> move_future;
  [handler dispatchActuationRequest:move_request
                    completionBlock:GetCompletionBlock(move_future)];
  GeminiActuationRequest* complete_request = [[GeminiActuationRequest alloc]
      initWithActionProtos:nil
                taskUpdate:nil
               yieldAction:[[GeminiYieldAction alloc]
                               initWithReason:GeminiYieldReason::kTaskComplete]
            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> complete_future;
  [handler dispatchActuationRequest:complete_request
                    completionBlock:GetCompletionBlock(complete_future)];

  GeminiActuationResponse* complete_response = complete_future.Get();
  ASSERT_NE(nil, complete_response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, complete_response.resultCode);
  GeminiActuationResponse* move_response = move_future.Get();
  ASSERT_NE(nil, move_response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            move_response.resultCode);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !actor_service_->GetActiveTaskState().has_value(); }));
}

// Tests that a `CreateTab` leading the first actions of a task on a tab that
// shows no page is not executed: the task acts on the tab it has.
TEST_F(GeminiActuationHandlerTest, FirstActions_CreateTabStaysOnEmptyTab) {
  TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  optimization_guide::proto::Action action;
  action.mutable_create_tab();
  GeminiActuationResponse* response = DispatchActionAndWait(handler, action);

  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, response.resultCode);
  EXPECT_EQ(1, browser_->GetWebStateList()->count());
}

// Tests that the request moving a task to a new tab is answered with
// `kTaskWentAway` when the task is stopped during the move.
TEST_F(GeminiActuationHandlerTest, FirstActions_StopDuringMove) {
  TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
  fake_web_state_->SetCurrentURL(GURL("https://prompted.test/"));
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  GeminiActuationRequest* request = [[GeminiActuationRequest alloc]
      initWithActionProtos:@[ SerializeProtoToNSData(MakeNavigateAction()) ]
                taskUpdate:@"Update"
               yieldAction:nil
            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];
  actor_service_->StopTask(task_id,
                           actor::ActorTaskStoppedReason::kStoppedByUser);

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
  EXPECT_EQ(1, browser_->GetWebStateList()->count());
}

// Tests that a request with an invalid action is rejected without moving the
// task to a new tab.
TEST_F(GeminiActuationHandlerTest, FirstActions_InvalidRequestOpensNoTab) {
  TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
  fake_web_state_->SetCurrentURL(GURL("https://prompted.test/"));
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  GeminiActuationResponse* response = DispatchActionProtosAndWait(handler, @[
    SerializeProtoToNSData(MakeNavigateAction()),
    [@"invalid_action_proto" dataUsingEncoding:NSUTF8StringEncoding]
  ]);

  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kArgumentsInvalid,
            response.resultCode);
  EXPECT_EQ(1, browser_->GetWebStateList()->count());
}

// Tests that a paused task is not moved to a new tab, as its actions are
// skipped, and that it is moved by the first actions it performs once resumed.
TEST_F(GeminiActuationHandlerTest, FirstActions_PausedTaskMovesOnceResumed) {
  TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
  fake_web_state_->SetCurrentURL(GURL("https://prompted.test/"));
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  WebStateList* web_state_list = browser_->GetWebStateList();

  actor_service_->PauseTask(task_id);
  GeminiActuationRequest* request = [[GeminiActuationRequest alloc]
      initWithActionProtos:@[ SerializeProtoToNSData(MakeNavigateAction()) ]
                taskUpdate:@"Update"
               yieldAction:nil
            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];
  actor::FlushCurrentSequence();
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(1, web_state_list->count());

  actor_service_->ResumeTask(task_id);
  EXPECT_NE(nil, future.Get());
  EXPECT_EQ(1, web_state_list->count());

  EXPECT_NE(nil, DispatchActionAndWait(handler, MakeNavigateAction()));
  EXPECT_EQ(2, web_state_list->count());
}

// Tests that the index of the failed action matches the request when the
// leading `CreateTab` of the first actions is not executed.
TEST_F(GeminiActuationHandlerTest, FirstActions_FailedIndexCountsCreateTab) {
  TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
  fake_web_state_->SetCurrentURL(GURL("https://prompted.test/"));
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  optimization_guide::proto::Action create_tab_action;
  create_tab_action.mutable_create_tab();
  optimization_guide::proto::Action failing_action;
  failing_action.mutable_navigate()->set_url("invalid_url");
  GeminiActuationResponse* response = DispatchActionProtosAndWait(handler, @[
    SerializeProtoToNSData(create_tab_action),
    SerializeProtoToNSData(failing_action)
  ]);

  ASSERT_NE(nil, response);
  EXPECT_NE(actor::mojom::ActionResultCode::kOk, response.resultCode);
  ASSERT_NE(nil, response.serializedActionsResult);
  optimization_guide::proto::ActionsResult actions_result;
  ASSERT_TRUE(
      actions_result.ParseFromArray([response.serializedActionsResult bytes],
                                    [response.serializedActionsResult length]));
  EXPECT_EQ(1, actions_result.index_of_failed_action());
  EXPECT_EQ(2, browser_->GetWebStateList()->count());
}

// Tests that a `CreateTab` leading the first actions of a task moves the task
// to a new tab, and is not executed: a single tab is opened.
TEST_F(GeminiActuationHandlerTest, FirstActions_CreateTabOpensSingleTab) {
  TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
  fake_web_state_->SetCurrentURL(GURL("https://prompted.test/"));
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  optimization_guide::proto::Action action;
  action.mutable_create_tab();
  GeminiActuationResponse* response = DispatchActionAndWait(handler, action);

  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, response.resultCode);
  EXPECT_EQ(2, browser_->GetWebStateList()->count());
}

// Tests that a task whose first action navigates stays on the prompted tab
// when it shows the NTP.
TEST_F(GeminiActuationHandlerTest, FirstActions_NavigateStaysOnNtp) {
  TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
  fake_web_state_->SetCurrentURL(GURL("chrome://newtab"));
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  EXPECT_NE(nil, DispatchActionAndWait(handler, MakeNavigateAction()));

  EXPECT_EQ(1, browser_->GetWebStateList()->count());
}

// Tests that a task whose first action navigates opens a new tab when the
// prompted empty tab is unrealized.
TEST_F(GeminiActuationHandlerTest,
       FirstActions_NavigateOpensNewTabForUnrealizedEmptyTab) {
  TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
  fake_web_state_->SetCurrentURL(GURL("chrome://newtab"));
  fake_web_state_->SetIsRealized(false);
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);
  WebStateList* web_state_list = browser_->GetWebStateList();
  ASSERT_EQ(1, web_state_list->count());

  EXPECT_NE(nil, DispatchActionAndWait(handler, MakeNavigateAction()));

  ASSERT_EQ(2, web_state_list->count());
  EXPECT_EQ(web_state_list->GetWebStateAt(1),
            web_state_list->GetActiveWebState());
}

// Tests that only the first actions of a task can move it to a new tab.
TEST_F(GeminiActuationHandlerTest, FirstActions_LaterNavigateStaysOnTab) {
  TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
  fake_web_state_->SetCurrentURL(GURL("https://prompted.test/"));
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  EXPECT_NE(nil, DispatchActionAndWait(handler, MakeWaitAction()));
  EXPECT_NE(nil, DispatchActionAndWait(handler, MakeNavigateAction()));

  EXPECT_EQ(1, browser_->GetWebStateList()->count());
}

// Tests that the first actions of a task fail with `kNewTabCreationFailed`
// when the new tab cannot be opened, instead of acting on the prompted tab,
// and that the task moves once a tab can be opened.
TEST_F(GeminiActuationHandlerTest, FirstActions_FailWithoutNewTab) {
  // Without a `TabInsertionBrowserAgent`, no tab can be opened.
  fake_web_state_->SetCurrentURL(GURL("https://prompted.test/"));
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  GeminiActuationResponse* response =
      DispatchActionAndWait(handler, MakeNavigateAction());

  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kNewTabCreationFailed,
            response.resultCode);
  EXPECT_EQ(1, browser_->GetWebStateList()->count());

  TabInsertionBrowserAgent::CreateForBrowser(browser_.get());
  EXPECT_NE(nil, DispatchActionAndWait(handler, MakeNavigateAction()));
  EXPECT_EQ(2, browser_->GetWebStateList()->count());
}

// Tests that `GeminiYieldAction` stores initialized properties correctly.
TEST_F(GeminiActuationHandlerTest, GeminiYieldAction_Initialization) {
  NSArray<NSString*>* suggestions = @[ @"Yes", @"No" ];
  GeminiYieldAction* action = [[GeminiYieldAction alloc]
      initWithReason:GeminiYieldReason::kConfirmation];
  action.messageToUser = @"Please confirm";
  action.suggestedResponses = suggestions;
  EXPECT_EQ(GeminiYieldReason::kConfirmation, action.reason);
  EXPECT_NSEQ(@"Please confirm", action.messageToUser);
  EXPECT_NSEQ(suggestions, action.suggestedResponses);
}

// Tests that `GeminiActuationRequest` stores initialized properties correctly.
TEST_F(GeminiActuationHandlerTest, GeminiActuationRequest_Initialization) {
  NSData* proto = [@"proto" dataUsingEncoding:NSUTF8StringEncoding];
  GeminiActuationRequest* action_request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[ proto ]
                                                taskUpdate:@"Task Update"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];
  EXPECT_EQ(1u, action_request.actionProtos.count);
  EXPECT_NSEQ(@"Task Update", action_request.taskUpdate);
  EXPECT_EQ(nil, action_request.yieldAction);
  EXPECT_NSEQ(kTestConversationID, action_request.conversationID);

  GeminiYieldAction* yield_action = [[GeminiYieldAction alloc]
      initWithReason:GeminiYieldReason::kUserTakeover];
  yield_action.messageToUser = @"Please confirm";
  GeminiActuationRequest* yield_request =
      [[GeminiActuationRequest alloc] initWithActionProtos:nil
                                                taskUpdate:@"Yield Update"
                                               yieldAction:yield_action
                                            conversationID:kTestConversationID];
  EXPECT_EQ(nil, yield_request.actionProtos);
  EXPECT_NSEQ(@"Yield Update", yield_request.taskUpdate);
  EXPECT_EQ(yield_action, yield_request.yieldAction);
  EXPECT_NSEQ(kTestConversationID, yield_request.conversationID);
}

// Tests that `GeminiActuationResponse` stores initialized properties correctly.
TEST_F(GeminiActuationHandlerTest, GeminiActuationResponse_Initialization) {
  NSData* result_data = [@"result" dataUsingEncoding:NSUTF8StringEncoding];
  GeminiActuationResponse* response = [[GeminiActuationResponse alloc]
           initWithResultCode:actor::mojom::ActionResultCode::kOk
                 userResponse:@"User confirmed"
      serializedActionsResult:result_data];
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, response.resultCode);
  EXPECT_NSEQ(@"User confirmed", response.userResponse);
  EXPECT_NSEQ(result_data, response.serializedActionsResult);

  GeminiActuationResponse* failure_response = [[GeminiActuationResponse alloc]
      initWithResultCode:actor::mojom::ActionResultCode::kArgumentsInvalid
            errorMessage:"Test error"];
  EXPECT_EQ(actor::mojom::ActionResultCode::kArgumentsInvalid,
            failure_response.resultCode);
  EXPECT_EQ(nil, failure_response.userResponse);
  ASSERT_NE(nil, failure_response.serializedActionsResult);
  optimization_guide::proto::ActionsResult failure_actions_result;
  EXPECT_TRUE(failure_actions_result.ParseFromArray(
      [failure_response.serializedActionsResult bytes],
      [failure_response.serializedActionsResult length]));
  EXPECT_EQ(
      failure_actions_result.action_result(),
      static_cast<int32_t>(actor::mojom::ActionResultCode::kArgumentsInvalid));
  EXPECT_EQ(failure_actions_result.error_message(), "Test error");
}

// Tests that `dispatchActuationRequest` returns `kTaskWentAway` when the
// task does not exist.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_TaskNotFound) {
  GeminiActuationHandler* handler = CreateHandler();
  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:nil
                                               yieldAction:nil
                                            conversationID:@"unknown_conv"];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
}

// Tests that `dispatchActuationRequest` returns `kTaskWentAway` when the
// actuated tab has been closed, as closing the tab ends the task.
TEST_F(GeminiActuationHandlerTest, DispatchGeminiActuationRequest_TabWentAway) {
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  // Close the controlled tab.
  fake_web_state_ = nullptr;
  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kUserAction);

  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Update"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
}

// Tests that `dispatchActuationRequest` with a tab-targeted action returns
// `kTaskWentAway` when the actuated tab has been closed, as closing the tab
// ends the task.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_TabWentAway_WithAction) {
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  // Close the controlled tab.
  fake_web_state_ = nullptr;
  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kUserAction);

  optimization_guide::proto::Action action;
  action.mutable_navigate()->set_url("https://example.com");
  GeminiActuationRequest* request = [[GeminiActuationRequest alloc]
      initWithActionProtos:@[ SerializeProtoToNSData(action) ]
                taskUpdate:@"Update"
               yieldAction:nil
            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);

  ASSERT_NE(nil, response.serializedActionsResult);
  optimization_guide::proto::ActionsResult actions_result;
  ASSERT_TRUE(
      actions_result.ParseFromArray([response.serializedActionsResult bytes],
                                    [response.serializedActionsResult length]));
  EXPECT_EQ(
      actions_result.action_result(),
      static_cast<int32_t>(actor::mojom::ActionResultCode::kTaskWentAway));
  EXPECT_EQ(actions_result.index_of_failed_action(), 0);
}

// Tests that `dispatchActuationRequest` stops the task and returns
// `kTaskWentAway` with a serialized `ActionsResult` when a `close_tab` action
// closes the task's only controlled tab.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_CloseControlledTab_ReturnsTaskWentAway) {
  fake_web_state_->SetCurrentURL(GURL("https://example.com"));
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  // Clear the test's raw pointer before `close_tab` destroys the WebState.
  fake_web_state_ = nullptr;

  optimization_guide::proto::Action action;
  action.mutable_close_tab();
  GeminiActuationRequest* request = [[GeminiActuationRequest alloc]
      initWithActionProtos:@[ SerializeProtoToNSData(action) ]
                taskUpdate:@"Update"
               yieldAction:nil
            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_TRUE(browser_->GetWebStateList()->empty());
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);

  ASSERT_NE(nil, response.serializedActionsResult);
  optimization_guide::proto::ActionsResult actions_result;
  ASSERT_TRUE(
      actions_result.ParseFromArray([response.serializedActionsResult bytes],
                                    [response.serializedActionsResult length]));
  EXPECT_EQ(
      actions_result.action_result(),
      static_cast<int32_t>(actor::mojom::ActionResultCode::kTaskWentAway));
  EXPECT_FALSE(actions_result.has_index_of_failed_action());
}

// Tests that `dispatchActuationRequest` fails with `kArgumentsInvalid`
// when an action proto cannot be parsed.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_InvalidProto) {
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  NSData* invalid_data = [@"invalid" dataUsingEncoding:NSUTF8StringEncoding];
  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[ invalid_data ]
                                                taskUpdate:@"Update"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kArgumentsInvalid,
            response.resultCode);

  ASSERT_NE(nil, response.serializedActionsResult);
  optimization_guide::proto::ActionsResult actions_result;
  EXPECT_TRUE(
      actions_result.ParseFromArray([response.serializedActionsResult bytes],
                                    [response.serializedActionsResult length]));
  EXPECT_EQ(
      actions_result.action_result(),
      static_cast<int32_t>(actor::mojom::ActionResultCode::kArgumentsInvalid));
  EXPECT_EQ(actions_result.error_message(), "Failed to parse action proto");
}

// Tests that `dispatchActuationRequest` fails with `kArgumentsInvalid`
// when both actionProtos and yieldAction are provided.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_BothProtosAndYield_Fails) {
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  GeminiYieldAction* yield_action = [[GeminiYieldAction alloc]
      initWithReason:GeminiYieldReason::kConfirmation];
  yield_action.messageToUser = @"Confirm";

  GeminiActuationRequest* both_request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Update"
                                               yieldAction:yield_action
                                            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> both_future;
  [handler dispatchActuationRequest:both_request
                    completionBlock:GetCompletionBlock(both_future)];

  GeminiActuationResponse* both_response = both_future.Get();
  ASSERT_NE(nil, both_response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kArgumentsInvalid,
            both_response.resultCode);
}

// Tests that `dispatchActuationRequest` fails with `kArgumentsInvalid`
// when neither actionProtos nor yieldAction are provided.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_NeitherProtosNorYield_Fails) {
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  GeminiActuationRequest* neither_request =
      [[GeminiActuationRequest alloc] initWithActionProtos:nil
                                                taskUpdate:nil
                                               yieldAction:nil
                                            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> neither_future;
  [handler dispatchActuationRequest:neither_request
                    completionBlock:GetCompletionBlock(neither_future)];

  GeminiActuationResponse* neither_response = neither_future.Get();
  ASSERT_NE(nil, neither_response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kArgumentsInvalid,
            neither_response.resultCode);
}

// Tests that `dispatchActuationRequest` succeeds and captures tab
// observations when given empty protos.
TEST_F(GeminiActuationHandlerTest, DispatchGeminiActuationRequest_EmptyProtos) {
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Update"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, response.resultCode);

  ASSERT_NE(nil, response.serializedActionsResult);
  optimization_guide::proto::ActionsResult actions_result;
  EXPECT_TRUE(
      actions_result.ParseFromArray([response.serializedActionsResult bytes],
                                    [response.serializedActionsResult length]));
  EXPECT_EQ(actions_result.action_result(),
            static_cast<int32_t>(actor::mojom::ActionResultCode::kOk));
  EXPECT_EQ(actions_result.tabs_size(), 1);
  EXPECT_EQ(actions_result.tabs(0).id(), 123);
}

// Tests that `kForceDetachError` during tab observation maps to
// `TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE` with APC and screenshot omitted.
TEST_F(
    GeminiActuationHandlerTest,
    DispatchGeminiActuationRequest_Wait_ForceDetachSetsPageContextNotEligible) {
  base::ScopedClosureRunner reset_protected(base::BindOnce(
      []() { ios::provider::test::ResetPageContextWrapperApiForTesting(); }));
  ios::provider::test::SetProtectedUrlForTesting(true);

  fake_web_state_->SetCurrentURL(GURL("https://example.com"));
  fake_web_state_->SetContentsMimeType("text/html");
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  GeminiActuationResponse* response =
      DispatchActionAndWait(handler, MakeWaitAction());
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, response.resultCode);

  ASSERT_NE(nil, response.serializedActionsResult);
  optimization_guide::proto::ActionsResult actions_result;
  EXPECT_TRUE(
      actions_result.ParseFromArray([response.serializedActionsResult bytes],
                                    [response.serializedActionsResult length]));
  EXPECT_EQ(actions_result.action_result(),
            static_cast<int32_t>(actor::mojom::ActionResultCode::kOk));
  ASSERT_EQ(actions_result.tabs_size(), 1);
  EXPECT_EQ(actions_result.tabs(0).result(),
            optimization_guide::proto::TabObservation::
                TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE);
  EXPECT_FALSE(actions_result.tabs(0).has_annotated_page_content());
  EXPECT_FALSE(actions_result.tabs(0).has_screenshot());
}

// Tests that `dispatchActuationRequest` parses multiple action protos and
// propagates the tool factory failure for unset actions.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_MultipleProtos) {
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  optimization_guide::proto::Action action;
  NSData* data = SerializeProtoToNSData(action);

  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[ data, data ]
                                                taskUpdate:@"Update"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kToolUnknown, response.resultCode);

  ASSERT_NE(nil, response.serializedActionsResult);
  optimization_guide::proto::ActionsResult actions_result;
  EXPECT_TRUE(
      actions_result.ParseFromArray([response.serializedActionsResult bytes],
                                    [response.serializedActionsResult length]));
  EXPECT_EQ(actions_result.action_result(),
            static_cast<int32_t>(actor::mojom::ActionResultCode::kToolUnknown));
  EXPECT_EQ(actions_result.index_of_failed_action(), 0);
}

// Tests that a `kConfirmation` yield asks the user through the confirmation
// delegate flow without a suggested response when none are sent, and resolves
// with the user's typed answer and a tab observation.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_Confirmation) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  base::test::TestFuture<GeminiActuationResponse*> future;
  FakeActorTaskInterventionDelegate* delegate = DispatchConfirmationRequest(
      handler, task_id, kConfirmationMessage, future);

  EXPECT_TRUE(delegate.requestConfirmationCalled);
  EXPECT_NSEQ(kConfirmationMessage, delegate.confirmationMessage);
  EXPECT_EQ(nil, delegate.confirmationSuggestedResponse);
  EXPECT_FALSE(delegate.hasPendingClarification);
  // The request stays pending until the user answers.
  EXPECT_FALSE(future.IsReady());
  ASSERT_TRUE(delegate.hasPendingUserIntervention);

  [delegate runConfirmationCompletionWithAnswer:@"Yes, buy it"];

  ExpectAnsweredResponse(future.Get(), @"Yes, buy it");
}

// Tests that a `kConfirmation` yield with a single non-empty suggested response
// forwards the trimmed suggestion.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_Confirmation_SuggestedResponse) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  base::test::TestFuture<GeminiActuationResponse*> future;
  FakeActorTaskInterventionDelegate* delegate =
      DispatchConfirmationRequest(handler, task_id, kConfirmationMessage,
                                  future, @[ @"  Yes, buy tickets\n" ]);

  EXPECT_NSEQ(kConfirmationMessage, delegate.confirmationMessage);
  EXPECT_NSEQ(@"Yes, buy tickets", delegate.confirmationSuggestedResponse);
  ASSERT_TRUE(delegate.hasPendingUserIntervention);

  [delegate runConfirmationCompletionWithAnswer:@"Go ahead"];

  ExpectAnsweredResponse(future.Get(), @"Go ahead");
}

// Tests that a `kConfirmation` yield drops `suggestedResponses` (`nil`) when it
// is empty, blank, or has multiple entries.
TEST_F(
    GeminiActuationHandlerTest,
    DispatchGeminiActuationRequest_Yield_Confirmation_InvalidSuggestedResponses) {
  NSArray<NSArray<NSString*>*>* invalid_cases = @[
    @[],
    @[ @"" ],
    @[ @" \t\n " ],
    @[ @"Yes, confirm", @"No, cancel" ],
  ];
  for (NSUInteger i = 0; i < invalid_cases.count; ++i) {
    SCOPED_TRACE(i);
    NSArray<NSString*>* suggested_responses = invalid_cases[i];
    GeminiActuationHandler* handler = CreateHandler();
    actor::ActorTaskId task_id = CreateTask(handler);

    base::test::TestFuture<GeminiActuationResponse*> future;
    FakeActorTaskInterventionDelegate* delegate = DispatchConfirmationRequest(
        handler, task_id, kConfirmationMessage, future, suggested_responses);

    EXPECT_NSEQ(kConfirmationMessage, delegate.confirmationMessage);
    EXPECT_EQ(nil, delegate.confirmationSuggestedResponse);
    ASSERT_TRUE(delegate.hasPendingUserIntervention);

    [delegate runConfirmationCompletionWithAnswer:@"Yes"];
    ExpectAnsweredResponse(future.Get(), @"Yes");
    [handler disconnect];
  }
}

// Tests that a `kConfirmation` yield with no message is rejected with
// `kArgumentsInvalid` without prompting, leaving the task live.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_Confirmation_NoMessage) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  base::test::TestFuture<GeminiActuationResponse*> future;
  FakeActorTaskInterventionDelegate* delegate =
      DispatchConfirmationRequest(handler, task_id, /*message=*/nil, future);

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kArgumentsInvalid,
            response.resultCode);
  EXPECT_FALSE(delegate.requestConfirmationCalled);
  EXPECT_FALSE(delegate.hasPendingUserIntervention);
  EXPECT_NE(std::nullopt, actor_service_->GetActiveTaskState());
}

// Tests that a `kConfirmation` yield without an intervention delegate is
// rejected with `kInvalidTaskStateForAct`, leaving the task live.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_Confirmation_NoDelegate) {
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler
      dispatchActuationRequest:CreateConfirmationRequest(kConfirmationMessage)
               completionBlock:GetCompletionBlock(future)];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kInvalidTaskStateForAct,
            response.resultCode);
  EXPECT_NE(std::nullopt, actor_service_->GetActiveTaskState());
}

// Tests that resolving a confirmation after the actuated tab closed fails the
// request with `kTaskWentAway`, as closing the tab ends the task.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_Confirmation_TabClosed) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  base::test::TestFuture<GeminiActuationResponse*> future;
  FakeActorTaskInterventionDelegate* delegate = DispatchConfirmationRequest(
      handler, task_id, kConfirmationMessage, future);
  ASSERT_TRUE(delegate.hasPendingUserIntervention);

  // Close the actuated tab while the confirmation is pending.
  fake_web_state_ = nullptr;
  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kUserAction);

  [delegate runConfirmationCompletionWithAnswer:@"Yes"];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
}

// Tests that stopping a task while a confirmation is pending aborts it with
// `kTaskWentAway`.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_Confirmation_Stopped_Cancels) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  base::test::TestFuture<GeminiActuationResponse*> future;
  DispatchConfirmationRequest(handler, task_id, kConfirmationMessage, future);

  actor_service_->StopTask(task_id,
                           actor::ActorTaskStoppedReason::kStoppedByUser);

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
}

// Tests that a request sent from the completion of a confirmation aborted by a
// stop gets `kTaskWentAway`.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_Confirmation_Stopped_FollowUp) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  actor_service_->SetTaskInterventionDelegate(task_id, delegate);

  base::test::TestFuture<GeminiActuationResponse*> future;
  base::test::TestFuture<GeminiActuationResponse*> follow_up_future;
  void (^completion)(GeminiActuationResponse*) = GetCompletionBlock(future);
  void (^follow_up_completion)(GeminiActuationResponse*) =
      GetCompletionBlock(follow_up_future);
  GeminiActuationRequest* follow_up_request =
      CreateConfirmationRequest(kConfirmationMessage);
  __weak GeminiActuationHandler* weak_handler = handler;
  [handler
      dispatchActuationRequest:CreateConfirmationRequest(kConfirmationMessage)
               completionBlock:^(GeminiActuationResponse* response) {
                 completion(response);
                 [weak_handler dispatchActuationRequest:follow_up_request
                                        completionBlock:follow_up_completion];
               }];
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.hasPendingUserIntervention; }));

  actor_service_->StopTask(task_id,
                           actor::ActorTaskStoppedReason::kStoppedByUser);

  ASSERT_NE(nil, future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            future.Get().resultCode);
  ASSERT_NE(nil, follow_up_future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            follow_up_future.Get().resultCode);
}

// Tests that a confirmation is answered even after the handler is deallocated.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_Confirmation_HandlerDeallocated) {
  base::test::TestFuture<GeminiActuationResponse*> future;
  FakeActorTaskInterventionDelegate* delegate = nil;
  __weak GeminiActuationHandler* weak_handler = nil;
  @autoreleasepool {
    GeminiActuationHandler* handler = CreateHandler();
    weak_handler = handler;
    actor::ActorTaskId task_id = CreateTask(handler);
    delegate = DispatchConfirmationRequest(handler, task_id,
                                           kConfirmationMessage, future);
  }
  ASSERT_EQ(nil, weak_handler);
  ASSERT_TRUE(delegate.hasPendingUserIntervention);

  [delegate runConfirmationCompletionWithAnswer:@"Yes"];

  ExpectAnsweredResponse(future.Get(), @"Yes");
}

// Tests that a confirmation held through a user pause is answered `kOk` with
// no user response and a fresh observation once the user resumes.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_Confirmation_PausedAndResumed) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  base::test::TestFuture<GeminiActuationResponse*> future;
  FakeActorTaskInterventionDelegate* delegate = DispatchConfirmationRequest(
      handler, task_id, kConfirmationMessage, future);
  ASSERT_TRUE(delegate.hasPendingUserIntervention);

  actor_service_->PauseTask(task_id);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return actor_service_->GetActiveTaskState() ==
           actor::ActorTaskState::kPausedByUser;
  }));
  EXPECT_FALSE(future.IsReady());
  actor_service_->ResumeTask(task_id);

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, response.resultCode);
  EXPECT_EQ(nil, response.userResponse);
  ASSERT_NE(nil, response.serializedActionsResult);
  optimization_guide::proto::ActionsResult actions_result;
  ASSERT_TRUE(
      actions_result.ParseFromArray([response.serializedActionsResult bytes],
                                    [response.serializedActionsResult length]));
  EXPECT_EQ(static_cast<int32_t>(actor::mojom::ActionResultCode::kOk),
            actions_result.action_result());
  EXPECT_FALSE(actions_result.has_index_of_failed_action());
  EXPECT_FALSE(actions_result.has_error_message());
  ASSERT_EQ(1, actions_result.tabs_size());
  EXPECT_EQ(kFakeWebStateID, actions_result.tabs(0).id());
}

// Tests that actions held through a user pause are skipped and answered `kOk`
// with a fresh observation and without error details once the task resumes.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_PerformActions_PausedAndResumed) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  actor_service_->PauseTask(task_id);

  // Use an unset action that fails with `kToolUnknown` if executed, proving
  // the action is skipped while paused and `kTaskPaused` maps to `kOk`.
  optimization_guide::proto::Action action;
  GeminiActuationRequest* request = [[GeminiActuationRequest alloc]
      initWithActionProtos:@[ SerializeProtoToNSData(action) ]
                taskUpdate:@"Update"
               yieldAction:nil
            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return actor_service_->GetActiveTaskState() ==
           actor::ActorTaskState::kPausedByUser;
  }));
  actor::FlushCurrentSequence();
  EXPECT_FALSE(future.IsReady());

  actor_service_->ResumeTask(task_id);
  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, response.resultCode);
  EXPECT_EQ(nil, response.userResponse);
  ASSERT_NE(nil, response.serializedActionsResult);
  optimization_guide::proto::ActionsResult actions_result;
  ASSERT_TRUE(
      actions_result.ParseFromArray([response.serializedActionsResult bytes],
                                    [response.serializedActionsResult length]));
  EXPECT_EQ(static_cast<int32_t>(actor::mojom::ActionResultCode::kOk),
            actions_result.action_result());
  EXPECT_FALSE(actions_result.has_index_of_failed_action());
  EXPECT_FALSE(actions_result.has_error_message());
  ASSERT_EQ(1, actions_result.tabs_size());
  EXPECT_EQ(kFakeWebStateID, actions_result.tabs(0).id());
}

// Tests that a paused `PerformActions` request whose actuated tab is closed
// before resuming fails with `kTaskWentAway`, as closing the tab ends the
// task.
TEST_F(
    GeminiActuationHandlerTest,
    DispatchGeminiActuationRequest_PerformActions_PausedAndResumed_TabClosed) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  actor_service_->PauseTask(task_id);

  optimization_guide::proto::Action action;
  GeminiActuationRequest* request = [[GeminiActuationRequest alloc]
      initWithActionProtos:@[ SerializeProtoToNSData(action) ]
                taskUpdate:@"Update"
               yieldAction:nil
            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return actor_service_->GetActiveTaskState() ==
           actor::ActorTaskState::kPausedByUser;
  }));
  actor::FlushCurrentSequence();
  EXPECT_FALSE(future.IsReady());

  // Close the actuated tab while the task is paused.
  fake_web_state_ = nullptr;
  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kUserAction);

  actor_service_->ResumeTask(task_id);
  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
}

// Tests that disconnecting ends a pending confirmation with `kTaskWentAway`.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_Confirmation_Disconnect_Cancels) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  base::test::TestFuture<GeminiActuationResponse*> future;
  DispatchConfirmationRequest(handler, task_id, kConfirmationMessage, future);

  [handler disconnect];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
}

// Tests that a second request dispatched while a confirmation is pending is
// rejected, and that the pending confirmation still resolves normally.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_Confirmation_ConcurrentRequest) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  base::test::TestFuture<GeminiActuationResponse*> future1;
  FakeActorTaskInterventionDelegate* delegate = DispatchConfirmationRequest(
      handler, task_id, kConfirmationMessage, future1);

  GeminiActuationRequest* request2 =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Second Request"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> future2;
  [handler dispatchActuationRequest:request2
                    completionBlock:GetCompletionBlock(future2)];

  GeminiActuationResponse* response2 = future2.Get();
  ASSERT_NE(nil, response2);
  EXPECT_EQ(actor::mojom::ActionResultCode::kExecutionEngineExistingAction,
            response2.resultCode);

  EXPECT_FALSE(future1.IsReady());
  ASSERT_TRUE(delegate.hasPendingUserIntervention);
  [delegate runConfirmationCompletionWithAnswer:@"Yes"];

  ExpectAnsweredResponse(future1.Get(), @"Yes");
}

// Tests that a second confirmation dispatched while one is pending is rejected
// without dropping the pending one.
TEST_F(
    GeminiActuationHandlerTest,
    DispatchGeminiActuationRequest_Yield_Confirmation_ConcurrentConfirmation) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  base::test::TestFuture<GeminiActuationResponse*> future1;
  FakeActorTaskInterventionDelegate* delegate = DispatchConfirmationRequest(
      handler, task_id, kConfirmationMessage, future1);

  base::test::TestFuture<GeminiActuationResponse*> future2;
  [handler
      dispatchActuationRequest:CreateConfirmationRequest(kConfirmationMessage)
               completionBlock:GetCompletionBlock(future2)];

  GeminiActuationResponse* response2 = future2.Get();
  ASSERT_NE(nil, response2);
  EXPECT_EQ(actor::mojom::ActionResultCode::kInvalidTaskStateForAct,
            response2.resultCode);

  EXPECT_FALSE(future1.IsReady());
  ASSERT_TRUE(delegate.hasPendingUserIntervention);
  [delegate runConfirmationCompletionWithAnswer:@"Yes"];

  ExpectAnsweredResponse(future1.Get(), @"Yes");
}

// Tests that a `kClarification` yield asks the user through the intervention
// delegate without routing through confirmation, and resolves with the user's
// answer and a tab observation.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_Clarification) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  actor_service_->SetTaskInterventionDelegate(task_id, delegate);

  GeminiActuationRequest* request =
      CreateClarificationRequest(kClarificationMessage);
  request.yieldAction.suggestedResponses = @[ @"Ignored suggestion" ];
  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.hasPendingClarification || future.IsReady(); }));

  EXPECT_NSEQ(kClarificationMessage, delegate.clarificationMessage);
  EXPECT_FALSE(delegate.requestConfirmationCalled);
  // The request stays pending until the user answers.
  EXPECT_FALSE(future.IsReady());
  ASSERT_TRUE(delegate.hasPendingClarification);

  [delegate runClarificationCompletionWithAnswer:@"typed_answer"];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, response.resultCode);
  EXPECT_NSEQ(@"typed_answer", response.userResponse);
  ASSERT_NE(nil, response.serializedActionsResult);
  optimization_guide::proto::ActionsResult actions_result;
  ASSERT_TRUE(
      actions_result.ParseFromArray([response.serializedActionsResult bytes],
                                    [response.serializedActionsResult length]));
  ASSERT_EQ(1, actions_result.tabs_size());
  EXPECT_EQ(kFakeWebStateID, actions_result.tabs(0).id());
}

// Tests that a `kClarification` yield with no message is rejected with
// `kArgumentsInvalid` without asking, leaving the task live.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_Clarification_NoMessage) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  actor_service_->SetTaskInterventionDelegate(task_id, delegate);

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:CreateClarificationRequest(/*message=*/nil)
                    completionBlock:GetCompletionBlock(future)];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kArgumentsInvalid,
            response.resultCode);
  actor::FlushCurrentSequence();
  EXPECT_FALSE(delegate.hasPendingClarification);
  EXPECT_NE(std::nullopt, actor_service_->GetActiveTaskState());
}

// Tests that a `kUserTakeover` yield notifies the intervention delegate, waits
// in `kWaitingOnUser` until takeover starts (`kPausedByActor`), and resolves
// with `kOk`, a takeover user response, and a tab observation once the
// delegate completes takeover.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_UserTakeover) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  base::test::TestFuture<GeminiActuationResponse*> future;
  FakeActorTaskInterventionDelegate* delegate = nil;
  ASSERT_TRUE(DispatchUserTakeoverRequest(handler, task_id, kTakeoverMessage,
                                          future, &delegate));
  ASSERT_TRUE(delegate.requestUserTakeoverCalled);
  EXPECT_NSEQ(kTakeoverMessage, delegate.userTakeoverMessage);
  EXPECT_EQ(actor::ActorTaskState::kWaitingOnUser,
            actor_service_->GetActiveTaskState());
  EXPECT_FALSE(future.IsReady());

  [delegate runUserTakeoverStarted];
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return actor_service_->GetActiveTaskState() ==
           actor::ActorTaskState::kPausedByActor;
  }));
  EXPECT_FALSE(future.IsReady());

  [delegate runUserTakeoverCompletion];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, response.resultCode);
  EXPECT_NSEQ(
      l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_GIVE_BACK_TASK_BUTTON),
      response.userResponse);
  ASSERT_NE(nil, response.serializedActionsResult);
  optimization_guide::proto::ActionsResult actions_result;
  ASSERT_TRUE(
      actions_result.ParseFromArray([response.serializedActionsResult bytes],
                                    [response.serializedActionsResult length]));
  EXPECT_EQ(static_cast<int32_t>(actor::mojom::ActionResultCode::kOk),
            actions_result.action_result());
  ASSERT_EQ(1, actions_result.tabs_size());
  EXPECT_EQ(kFakeWebStateID, actions_result.tabs(0).id());
}

// Tests that a `kUserTakeover` yield with no message is rejected with
// `kArgumentsInvalid` without notifying the delegate, leaving the task live.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_UserTakeover_NoMessage) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  base::test::TestFuture<GeminiActuationResponse*> future;
  FakeActorTaskInterventionDelegate* delegate = nil;
  ASSERT_TRUE(DispatchUserTakeoverRequest(handler, task_id, /*message=*/nil,
                                          future, &delegate));

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kArgumentsInvalid,
            response.resultCode);
  actor::FlushCurrentSequence();
  EXPECT_FALSE(delegate.requestUserTakeoverCalled);
  EXPECT_EQ(actor::ActorTaskState::kInit, actor_service_->GetActiveTaskState());
}

// Tests that intervention yields with a whitespace-only message are rejected
// with `kArgumentsInvalid` without notifying the delegate.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_WhitespaceOnlyMessage) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  actor_service_->SetTaskInterventionDelegate(task_id, delegate);

  for (GeminiYieldReason reason :
       {GeminiYieldReason::kConfirmation, GeminiYieldReason::kClarification,
        GeminiYieldReason::kUserTakeover}) {
    SCOPED_TRACE(static_cast<int>(reason));
    base::test::TestFuture<GeminiActuationResponse*> future;
    [handler dispatchActuationRequest:CreateYieldRequest(reason, @" \t\n ")
                      completionBlock:GetCompletionBlock(future)];

    GeminiActuationResponse* response = future.Get();
    ASSERT_NE(nil, response);
    EXPECT_EQ(actor::mojom::ActionResultCode::kArgumentsInvalid,
              response.resultCode);
  }
  actor::FlushCurrentSequence();
  EXPECT_FALSE(delegate.requestConfirmationCalled);
  EXPECT_FALSE(delegate.hasPendingClarification);
  EXPECT_FALSE(delegate.requestUserTakeoverCalled);
  EXPECT_EQ(actor::ActorTaskState::kInit, actor_service_->GetActiveTaskState());
}

// Tests that a `kUserTakeover` yield trims surrounding whitespace before
// forwarding the message to the intervention delegate.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_UserTakeover_TrimsMessage) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  base::test::TestFuture<GeminiActuationResponse*> future;
  FakeActorTaskInterventionDelegate* delegate = nil;
  NSString* padded_message =
      [NSString stringWithFormat:@"  %@\n", kTakeoverMessage];
  ASSERT_TRUE(DispatchUserTakeoverRequest(handler, task_id, padded_message,
                                          future, &delegate));
  ASSERT_TRUE(delegate.requestUserTakeoverCalled);
  EXPECT_NSEQ(kTakeoverMessage, delegate.userTakeoverMessage);
}

// Tests that completing a user takeover after the actuated tab closed fails
// the request with `kTaskWentAway`, as closing the tab ends the task.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_UserTakeover_TabClosed) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  base::test::TestFuture<GeminiActuationResponse*> future;
  FakeActorTaskInterventionDelegate* delegate = nil;
  ASSERT_TRUE(DispatchUserTakeoverRequest(handler, task_id, kTakeoverMessage,
                                          future, &delegate));
  ASSERT_TRUE(delegate.requestUserTakeoverCalled);

  fake_web_state_ = nullptr;
  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kUserAction);
  [delegate runUserTakeoverCompletion];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
}

// Tests that a `kConfirmation` yield is answered with `kInvalidTaskStateForAct`
// when the task rejects the interrupt because it is already waiting on the
// user.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_InterruptRejected) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  // `ActorTask` holds the delegate weakly, so the test keeps it alive.
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  actor_service_->SetTaskInterventionDelegate(task_id, delegate);

  // Park the task in `kWaitingOnUser` through the service directly, without a
  // request from the handler.
  actor::ConfirmationInterrupt confirmation{.message = "Please confirm."};
  actor_service_->InterruptTask(task_id, std::move(confirmation),
                                base::DoNothing());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:CreateConfirmationRequest(
                                        @"Please confirm again.")
                    completionBlock:GetCompletionBlock(future)];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kInvalidTaskStateForAct,
            response.resultCode);
}

// Tests that a `kConfirmation` yield is answered with `kNotImplemented` when
// the intervention delegate does not support the confirmation.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_Confirmation_DelegateUnsupported) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  base::test::TestFuture<GeminiActuationResponse*> future;
  FakeActorTaskInterventionDelegate* delegate = DispatchConfirmationRequest(
      handler, task_id, kConfirmationMessage, future);
  [delegate failUserInterventionWithError:actor::InterventionDelegateError::
                                              kUnsupported];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kNotImplemented,
            response.resultCode);
}

// Tests that `dispatchActuationRequest` with `kTaskComplete` stops the
// task and returns `kOk`.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Stop_TaskComplete) {
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  GeminiYieldAction* yield_action = [[GeminiYieldAction alloc]
      initWithReason:GeminiYieldReason::kTaskComplete];
  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:nil
                                                taskUpdate:nil
                                               yieldAction:yield_action
                                            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, response.resultCode);

  // Subsequent request should fail because task was stopped.
  base::test::TestFuture<GeminiActuationResponse*> subsequent_future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(subsequent_future)];
  GeminiActuationResponse* subsequent_response = subsequent_future.Get();
  ASSERT_NE(nil, subsequent_response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            subsequent_response.resultCode);
}

// Tests that `dispatchActuationRequest` with `kIrrelevantUserInput` stops the
// task as cancelled and responds with `kOk`.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Stop_IrrelevantUserInput) {
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);

  TestActorTaskLifecycleObserver* observer =
      [[TestActorTaskLifecycleObserver alloc] init];
  base::test::TestFuture<actor::ActorTaskId> stop_future;
  observer.onStop = base::CallbackToBlock(stop_future.GetCallback());
  base::ScopedClosureRunner remove_observer =
      AddTaskLifecycleObserver(observer);

  GeminiYieldAction* yield_action = [[GeminiYieldAction alloc]
      initWithReason:GeminiYieldReason::kIrrelevantUserInput];
  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:nil
                                                taskUpdate:nil
                                               yieldAction:yield_action
                                            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, response.resultCode);
  ASSERT_TRUE(stop_future.Wait());
  EXPECT_EQ(std::make_optional(actor::ActorTaskState::kCancelled),
            observer.finalState);

  // Subsequent request should fail because task was stopped.
  base::test::TestFuture<GeminiActuationResponse*> subsequent_future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(subsequent_future)];
  GeminiActuationResponse* subsequent_response = subsequent_future.Get();
  ASSERT_NE(nil, subsequent_response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            subsequent_response.resultCode);
}

// Tests that `dispatchActuationRequest` responds with `kNotImplemented` to the
// unsupported `kUnknownReason` (pause) reason.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_Yield_UnknownReason) {
  TestYieldReasonRejected(GeminiYieldReason::kUnknownReason);
}

// Tests that `disconnect` ends in-flight requests with `kTaskWentAway`.
TEST_F(GeminiActuationHandlerTest, Disconnect_CancelsInFlightRequest) {
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);
  optimization_guide::proto::Action action;
  action.mutable_create_tab();
  NSData* data = SerializeProtoToNSData(action);

  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[ data ]
                                                taskUpdate:@"Action"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  EXPECT_TRUE(actor_service_->GetActiveTaskState().has_value());

  [handler disconnect];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !actor_service_->GetActiveTaskState().has_value(); }));
}

// Tests that an external task stop cancels in-flight requests with
// `kTaskWentAway`.
TEST_F(GeminiActuationHandlerTest, ExternalStop_CancelsInFlightRequest) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  optimization_guide::proto::Action action;
  action.mutable_create_tab();
  NSData* data = SerializeProtoToNSData(action);

  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[ data ]
                                                taskUpdate:@"Action"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  actor_service_->StopTask(task_id,
                           actor::ActorTaskStoppedReason::kStoppedByUser);

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
}

// Tests that a request sent from the completion of a request aborted by an
// external stop gets `kTaskWentAway`.
TEST_F(GeminiActuationHandlerTest, ExternalStop_FollowUp) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  optimization_guide::proto::Action action;
  action.mutable_create_tab();
  NSData* data = SerializeProtoToNSData(action);
  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[ data ]
                                                taskUpdate:@"Action"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> future;
  base::test::TestFuture<GeminiActuationResponse*> follow_up_future;
  void (^completion)(GeminiActuationResponse*) = GetCompletionBlock(future);
  void (^follow_up_completion)(GeminiActuationResponse*) =
      GetCompletionBlock(follow_up_future);
  __weak GeminiActuationHandler* weak_handler = handler;
  [handler dispatchActuationRequest:request
                    completionBlock:^(GeminiActuationResponse* response) {
                      completion(response);
                      [weak_handler
                          dispatchActuationRequest:request
                                   completionBlock:follow_up_completion];
                    }];

  actor_service_->StopTask(task_id,
                           actor::ActorTaskStoppedReason::kStoppedByUser);

  ASSERT_NE(nil, future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            future.Get().resultCode);
  ASSERT_NE(nil, follow_up_future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            follow_up_future.Get().resultCode);
}

// Tests that a request sent after an external stop of an idle task gets
// `kTaskWentAway`.
TEST_F(GeminiActuationHandlerTest, ExternalStop_Idle_FollowUp) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  actor_service_->StopTask(task_id,
                           actor::ActorTaskStoppedReason::kStoppedByUser);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !actor_service_->GetActiveTaskState().has_value(); }));
  // Deliver the posted lifecycle stop notification.
  actor::FlushCurrentSequence();

  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Action"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  ASSERT_NE(nil, future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            future.Get().resultCode);
}

// Tests that an actuation request and confirmation yield arriving after
// `StopTask()` ran, before the lifecycle stop notification is delivered, both
// report `kTaskWentAway` rather than `kTabWentAway`.
TEST_F(GeminiActuationHandlerTest,
       ExternalStop_Idle_FollowUpBeforeStopNotification_ReturnsTaskWentAway) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  TestActorTaskLifecycleObserver* observer =
      [[TestActorTaskLifecycleObserver alloc] init];
  base::test::TestFuture<actor::ActorTaskId> stop_future;
  observer.onStop = base::CallbackToBlock(stop_future.GetCallback());
  base::ScopedClosureRunner remove_observer =
      AddTaskLifecycleObserver(observer);

  actor_service_->StopTask(task_id,
                           actor::ActorTaskStoppedReason::kStoppedByUser);
  // Run the posted stop while leaving the posted lifecycle notification queued.
  actor::RunAlreadyPostedTasks();
  ASSERT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
  ASSERT_FALSE(stop_future.IsReady());

  GeminiActuationRequest* actions_request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Action"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> actions_future;
  [handler dispatchActuationRequest:actions_request
                    completionBlock:GetCompletionBlock(actions_future)];

  GeminiActuationRequest* confirm_request =
      CreateConfirmationRequest(kConfirmationMessage);
  base::test::TestFuture<GeminiActuationResponse*> confirm_future;
  [handler dispatchActuationRequest:confirm_request
                    completionBlock:GetCompletionBlock(confirm_future)];

  ASSERT_NE(nil, actions_future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            actions_future.Get().resultCode);
  ASSERT_NE(nil, confirm_future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            confirm_future.Get().resultCode);
  EXPECT_EQ(task_id, stop_future.Get());
  [handler disconnect];
}

// Tests that a request dispatched immediately after an external stop (before
// the posted stop runs) gets `kTaskWentAway`.
TEST_F(GeminiActuationHandlerTest,
       ExternalStop_Idle_ImmediateFollowUp_ReturnsTaskWentAway) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);

  actor_service_->StopTask(task_id,
                           actor::ActorTaskStoppedReason::kStoppedByUser);

  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Action"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  ASSERT_NE(nil, future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            future.Get().resultCode);
}

// Tests that starting a new chat stops the task of the previous conversation
// and rejects its follow-up requests with `kTaskWentAway`.
TEST_F(GeminiActuationHandlerTest, NewChat_StopsTask) {
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);
  ASSERT_TRUE(actor_service_->GetActiveTaskState().has_value());

  [handler didStartNewChat];

  // The task is forgotten right away, so the follow-up is rejected without
  // waiting for the posted stop. The answer itself is always posted.
  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Action"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];
  ASSERT_NE(nil, future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            future.Get().resultCode);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !actor_service_->GetActiveTaskState().has_value(); }));
}

// Tests that starting a new chat ends in-flight requests of the previous
// conversation with `kTaskWentAway`.
TEST_F(GeminiActuationHandlerTest, NewChat_CancelsInFlightRequest) {
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);
  optimization_guide::proto::Action action;
  action.mutable_create_tab();
  NSData* data = SerializeProtoToNSData(action);
  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[ data ]
                                                taskUpdate:@"Action"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];

  [handler didStartNewChat];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !actor_service_->GetActiveTaskState().has_value(); }));
}

// Tests that starting a new chat stops a task paused by the user, answering
// its held request with `kTaskWentAway`.
TEST_F(GeminiActuationHandlerTest, NewChat_StopsPausedTask) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  base::test::TestFuture<GeminiActuationResponse*> future;
  FakeActorTaskInterventionDelegate* delegate = DispatchConfirmationRequest(
      handler, task_id, kConfirmationMessage, future);
  ASSERT_TRUE(delegate.hasPendingUserIntervention);
  actor_service_->PauseTask(task_id);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return actor_service_->GetActiveTaskState() ==
           actor::ActorTaskState::kPausedByUser;
  }));
  ASSERT_FALSE(future.IsReady());

  [handler didStartNewChat];

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !actor_service_->GetActiveTaskState().has_value(); }));
}

// Tests that the tab remembered for the previous conversation is forgotten on
// new chat: no task is created until a chat message is sent in the new chat.
TEST_F(GeminiActuationHandlerTest, NewChat_ForgetsRememberedTab) {
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);

  [handler didStartNewChat];

  GeminiCreateTaskRequest* stale_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  EXPECT_FALSE(DispatchCreateTaskRequest(handler, stale_request));
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());

  actor::ActorTaskId task_id = CreateTask(handler);
  EXPECT_FALSE(task_id.is_null());
}

// Tests that starting a new chat stops every task of the previous
// conversation.
TEST_F(GeminiActuationHandlerTest, NewChat_StopsAllTasks) {
  GeminiActuationHandler* handler = CreateHandler();
  NSString* second_conversation_id = @"second_conversation_id";
  actor::ActorTaskId first_task_id = CreateTask(handler, kTestConversationID);
  InsertOtherWebState(/*activate=*/true);
  actor::ActorTaskId second_task_id =
      CreateTask(handler, second_conversation_id);
  ASSERT_FALSE(first_task_id.is_null());
  ASSERT_FALSE(second_task_id.is_null());
  ASSERT_NE(first_task_id, second_task_id);

  [handler didStartNewChat];

  for (NSString* conversation_id in
       @[ kTestConversationID, second_conversation_id ]) {
    GeminiActuationRequest* request =
        [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                  taskUpdate:@"Action"
                                                 yieldAction:nil
                                              conversationID:conversation_id];
    base::test::TestFuture<GeminiActuationResponse*> future;
    [handler dispatchActuationRequest:request
                      completionBlock:GetCompletionBlock(future)];
    ASSERT_NE(nil, future.Get());
    EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
              future.Get().resultCode);
  }
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !actor_service_->GetActiveTaskState().has_value(); }));
}

// Tests that a task created in the new chat is not affected by the stop of the
// previous conversation's task.
TEST_F(GeminiActuationHandlerTest, NewChat_KeepsTaskOfNewChat) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId old_task_id = CreateTask(handler);
  ASSERT_FALSE(old_task_id.is_null());

  // Keep a request in flight on the old task: its `kTaskWentAway` reply tells
  // when the stop enqueued by the new chat ran.
  optimization_guide::proto::Action action;
  action.mutable_create_tab();
  GeminiActuationRequest* old_request = [[GeminiActuationRequest alloc]
      initWithActionProtos:@[ SerializeProtoToNSData(action) ]
                taskUpdate:@"Action"
               yieldAction:nil
            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> old_future;
  [handler dispatchActuationRequest:old_request
                    completionBlock:GetCompletionBlock(old_future)];

  [handler didStartNewChat];
  actor::ActorTaskId new_task_id = CreateTask(handler);
  ASSERT_FALSE(new_task_id.is_null());

  ASSERT_NE(nil, old_future.Get());
  ASSERT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            old_future.Get().resultCode);

  EXPECT_TRUE(actor_service_->GetActiveTaskState().has_value());
  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Action"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];
  ASSERT_NE(nil, future.Get());
  EXPECT_NE(actor::mojom::ActionResultCode::kTaskWentAway,
            future.Get().resultCode);
}

// Tests that `didReceiveErrorForConversationID:` stops an active reflecting
// task with terminal state `kFailed` and rejects follow-up actuation requests
// with `kTaskWentAway`.
TEST_F(GeminiActuationHandlerTest,
       ReceiveError_StopsMatchingReflectingTaskAsFailed) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler, kTestConversationID);

  // Run an empty action batch so the task transitions to `kReflecting`.
  GeminiActuationRequest* initial_request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Reflecting"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> initial_future;
  [handler dispatchActuationRequest:initial_request
                    completionBlock:GetCompletionBlock(initial_future)];
  ASSERT_NE(nil, initial_future.Get());
  ASSERT_EQ(actor::mojom::ActionResultCode::kOk,
            initial_future.Get().resultCode);
  ASSERT_EQ(actor::ActorTaskState::kReflecting,
            actor_service_->GetActiveTaskState());

  TestActorTaskLifecycleObserver* observer =
      [[TestActorTaskLifecycleObserver alloc] init];
  base::test::TestFuture<actor::ActorTaskId> stop_future;
  observer.onStop = base::CallbackToBlock(stop_future.GetCallback());
  base::ScopedClosureRunner remove_observer =
      AddTaskLifecycleObserver(observer);

  [handler didReceiveErrorForConversationID:kTestConversationID];

  // The task is forgotten immediately, so follow-up requests are rejected.
  GeminiActuationRequest* followup_request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Followup"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> followup_future;
  [handler dispatchActuationRequest:followup_request
                    completionBlock:GetCompletionBlock(followup_future)];
  ASSERT_NE(nil, followup_future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            followup_future.Get().resultCode);

  EXPECT_EQ(task_id, stop_future.Get());
  EXPECT_EQ(actor::ActorTaskState::kFailed, observer.finalState);
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
}

// Tests that `didReceiveErrorForConversationID:` stops a task paused by the
// user with terminal state `kFailed` and aborts its held request with
// `kTaskWentAway`.
TEST_F(GeminiActuationHandlerTest,
       ReceiveError_StopsPausedTaskAsFailedAndCancelsHeldRequest) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler, kTestConversationID);

  base::test::TestFuture<GeminiActuationResponse*> held_future;
  FakeActorTaskInterventionDelegate* delegate = DispatchConfirmationRequest(
      handler, task_id, kConfirmationMessage, held_future);
  ASSERT_TRUE(delegate.hasPendingUserIntervention);
  actor_service_->PauseTask(task_id);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return actor_service_->GetActiveTaskState() ==
           actor::ActorTaskState::kPausedByUser;
  }));
  ASSERT_FALSE(held_future.IsReady());

  TestActorTaskLifecycleObserver* observer =
      [[TestActorTaskLifecycleObserver alloc] init];
  base::test::TestFuture<actor::ActorTaskId> stop_future;
  observer.onStop = base::CallbackToBlock(stop_future.GetCallback());
  base::ScopedClosureRunner remove_observer =
      AddTaskLifecycleObserver(observer);

  [handler didReceiveErrorForConversationID:kTestConversationID];

  GeminiActuationResponse* response = held_future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
  EXPECT_EQ(task_id, stop_future.Get());
  EXPECT_EQ(actor::ActorTaskState::kFailed, observer.finalState);
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
}

// Tests that `didReceiveErrorForConversationID:` stops only the matching
// conversation's task and leaves another conversation's task running.
TEST_F(GeminiActuationHandlerTest,
       ReceiveError_LeavesOtherConversationTaskRunning) {
  GeminiActuationHandler* handler = CreateHandler();
  NSString* first_conversation = @"conv_a";
  NSString* second_conversation = @"conv_b";
  actor::ActorTaskId first_task_id = CreateTask(handler, first_conversation);
  InsertOtherWebState(/*activate=*/true);
  actor::ActorTaskId second_task_id = CreateTask(handler, second_conversation);
  ASSERT_NE(first_task_id, second_task_id);

  TestActorTaskLifecycleObserver* observer =
      [[TestActorTaskLifecycleObserver alloc] init];
  base::test::TestFuture<actor::ActorTaskId> stop_future;
  observer.onStop = base::CallbackToBlock(stop_future.GetCallback());
  base::ScopedClosureRunner remove_observer =
      AddTaskLifecycleObserver(observer);

  [handler didReceiveErrorForConversationID:first_conversation];

  EXPECT_EQ(first_task_id, stop_future.Get());
  EXPECT_EQ(actor::ActorTaskState::kFailed, observer.finalState);

  // Conversation A is stopped; conversation B still accepts requests.
  GeminiActuationRequest* request_a =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Action A"
                                               yieldAction:nil
                                            conversationID:first_conversation];
  base::test::TestFuture<GeminiActuationResponse*> future_a;
  [handler dispatchActuationRequest:request_a
                    completionBlock:GetCompletionBlock(future_a)];
  ASSERT_NE(nil, future_a.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            future_a.Get().resultCode);

  GeminiActuationRequest* request_b =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Action B"
                                               yieldAction:nil
                                            conversationID:second_conversation];
  base::test::TestFuture<GeminiActuationResponse*> future_b;
  [handler dispatchActuationRequest:request_b
                    completionBlock:GetCompletionBlock(future_b)];
  ASSERT_NE(nil, future_b.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, future_b.Get().resultCode);
}

// Tests that `didReceiveErrorForConversationID:` ignores an unrecognized
// non-empty conversation ID and leaves active tasks running.
TEST_F(GeminiActuationHandlerTest,
       ReceiveError_UnknownConversationIDLeavesActiveTaskRunning) {
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler, kTestConversationID);

  [handler didReceiveErrorForConversationID:@"unknown_conversation_id"];
  actor::FlushCurrentSequence();

  EXPECT_EQ(actor::ActorTaskState::kInit, actor_service_->GetActiveTaskState());
  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Still active"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];
  ASSERT_NE(nil, future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, future.Get().resultCode);
}

// Tests that `didReceiveErrorForConversationID:` stops all active tasks created
// by this handler with terminal `kFailed` when `conversationID` is nil or
// empty.
TEST_F(GeminiActuationHandlerTest,
       ReceiveError_NilOrEmptyConversationIDStopsAllHandlerTasksAsFailed) {
  GeminiActuationHandler* handler = CreateHandler();
  InsertOtherWebState(/*activate=*/false);
  for (NSString* conversation_id : {static_cast<NSString*>(nil), @""}) {
    SCOPED_TRACE(conversation_id ? "empty" : "nil");
    browser_->GetWebStateList()->ActivateWebStateAt(0);
    actor::ActorTaskId first_task_id = CreateTask(handler, @"conv_1");
    browser_->GetWebStateList()->ActivateWebStateAt(1);
    actor::ActorTaskId second_task_id = CreateTask(handler, @"conv_2");

    TestActorTaskLifecycleObserver* observer =
        [[TestActorTaskLifecycleObserver alloc] init];
    std::vector<actor::ActorTaskId> stopped_ids;
    std::vector<actor::ActorTaskState> final_states;
    auto* stopped_ids_ptr = &stopped_ids;
    auto* final_states_ptr = &final_states;
    __weak TestActorTaskLifecycleObserver* weak_observer = observer;
    observer.onStop = ^(actor::ActorTaskId task_id) {
      stopped_ids_ptr->push_back(task_id);
      std::optional<actor::ActorTaskState> final_state =
          weak_observer.finalState;
      ASSERT_TRUE(final_state.has_value());
      final_states_ptr->push_back(*final_state);
    };
    base::ScopedClosureRunner remove_observer =
        AddTaskLifecycleObserver(observer);

    [handler didReceiveErrorForConversationID:conversation_id];

    ASSERT_TRUE(
        base::test::RunUntil([&]() { return stopped_ids.size() == 2u; }));
    EXPECT_TRUE(std::ranges::contains(stopped_ids, first_task_id));
    EXPECT_TRUE(std::ranges::contains(stopped_ids, second_task_id));
    EXPECT_EQ(
        (std::vector<actor::ActorTaskState>{actor::ActorTaskState::kFailed,
                                            actor::ActorTaskState::kFailed}),
        final_states);
    EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
  }
}

// Tests that `didReceiveErrorForConversationID:` cancels an in-flight task
// replacement so the replacement task is not created after the prior task
// finishes stopping.
TEST_F(GeminiActuationHandlerTest,
       ReceiveError_CancelsInFlightTaskReplacement) {
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);
  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  ASSERT_TRUE(DispatchCreateTaskRequest(handler, create_request));

  base::test::TestFuture<GeminiCreateTaskResponse*> replacement_future;
  [handler dispatchCreateTaskRequest:create_request
                     completionBlock:GetCreateTaskCompletionBlock(
                                         replacement_future)];
  ASSERT_FALSE(replacement_future.IsReady());

  [handler didReceiveErrorForConversationID:kTestConversationID];

  ASSERT_NE(nil, replacement_future.Get());
  EXPECT_FALSE(replacement_future.Get().success);
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
}

// Tests that calling `didReceiveErrorForConversationID:` twice for the same
// conversation is idempotent.
TEST_F(GeminiActuationHandlerTest, ReceiveError_DuplicateCallIsIdempotent) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler, kTestConversationID);

  TestActorTaskLifecycleObserver* observer =
      [[TestActorTaskLifecycleObserver alloc] init];
  int stop_count = 0;
  int* stop_count_ptr = &stop_count;
  observer.onStop = ^(actor::ActorTaskId stopped_task_id) {
    EXPECT_EQ(task_id, stopped_task_id);
    (*stop_count_ptr)++;
  };
  base::ScopedClosureRunner remove_observer =
      AddTaskLifecycleObserver(observer);

  [handler didReceiveErrorForConversationID:kTestConversationID];
  [handler didReceiveErrorForConversationID:kTestConversationID];

  ASSERT_TRUE(base::test::RunUntil([&]() { return stop_count == 1; }));
  actor::FlushCurrentSequence();
  EXPECT_EQ(1, stop_count);
  EXPECT_EQ(actor::ActorTaskState::kFailed, observer.finalState);
}

// Tests that an act sent while another one runs is rejected, without dropping
// the first one.
TEST_F(GeminiActuationHandlerTest, ConcurrentActions_Rejected) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  // A `CreateTab` leading the first actions of a task is not executed.
  DispatchActionAndWait(handler, MakeWaitAction());
  optimization_guide::proto::Action action;
  action.mutable_create_tab();
  NSData* data = SerializeProtoToNSData(action);
  GeminiActuationRequest* actions_request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[ data ]
                                                taskUpdate:@"Action"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> actions_future;
  [handler dispatchActuationRequest:actions_request
                    completionBlock:GetCompletionBlock(actions_future)];

  GeminiActuationRequest* concurrent_request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Concurrent"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> concurrent_future;
  [handler dispatchActuationRequest:concurrent_request
                    completionBlock:GetCompletionBlock(concurrent_future)];

  GeminiActuationResponse* concurrent_response = concurrent_future.Get();
  ASSERT_NE(nil, concurrent_response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kExecutionEngineExistingAction,
            concurrent_response.resultCode);
  EXPECT_FALSE(actions_future.IsReady());

  // Stop the task after the concurrent request is rejected so the first act
  // finishes cleanly.
  actor_service_->StopTask(task_id,
                           actor::ActorTaskStoppedReason::kStoppedByUser);

  GeminiActuationResponse* actions_response = actions_future.Get();
  ASSERT_NE(nil, actions_response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            actions_response.resultCode);
}

// Tests that an act is answered even after the handler is deallocated.
TEST_F(GeminiActuationHandlerTest, Actions_HandlerDeallocated) {
  base::test::TestFuture<GeminiActuationResponse*> future;
  __weak GeminiActuationHandler* weak_handler = nil;
  @autoreleasepool {
    GeminiActuationHandler* handler = CreateHandler();
    weak_handler = handler;
    CreateTask(handler);
    GeminiActuationRequest* request = [[GeminiActuationRequest alloc]
        initWithActionProtos:@[]
                  taskUpdate:@"Action"
                 yieldAction:nil
              conversationID:kTestConversationID];
    [handler dispatchActuationRequest:request
                      completionBlock:GetCompletionBlock(future)];
  }
  ASSERT_EQ(nil, weak_handler);
  EXPECT_FALSE(future.IsReady());

  GeminiActuationResponse* response = future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, response.resultCode);
}

// Tests that a request sent after a completed act is accepted.
TEST_F(GeminiActuationHandlerTest, FollowUpAfterCompletedAct_Accepted) {
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);
  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:@"Update"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];
  ASSERT_NE(nil, future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, future.Get().resultCode);

  base::test::TestFuture<GeminiActuationResponse*> follow_up_future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(follow_up_future)];
  ASSERT_NE(nil, follow_up_future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk,
            follow_up_future.Get().resultCode);
}

// Tests that `dispatchActuationRequest` parses valid non-opaque
// `addedWritableMainframeOrigins` and grants them on the task's controlled tab.
TEST_F(GeminiActuationHandlerTest,
       DispatchGeminiActuationRequest_GrantsWritableMainframeOrigins) {
  fake_web_state_->SetBrowserState(profile_.get());
  fake_web_state_->SetCurrentURL(GURL("https://safe.com"));

  GeminiActuationHandler* handler = CreateHandler();
  ASSERT_FALSE(CreateTask(handler).is_null());

  optimization_guide::proto::Action action;
  action.mutable_wait()->set_wait_time_ms(0);
  NSData* data = SerializeProtoToNSData(action);
  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[ data ]
                                                taskUpdate:@"Update"
                                               yieldAction:nil
                                            conversationID:kTestConversationID];
  request.addedWritableMainframeOrigins =
      @[ @"https://granted.com/path", @"not a url", @"about:blank" ];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];
  ASSERT_NE(nil, future.Get());

  const web::WebStatePolicyDecider::ResponseInfo response_info(
      /*for_main_frame=*/true);

  NSURLResponse* granted_response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://granted.com/next"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      granted_future;
  fake_web_state_->ShouldAllowResponse(granted_response, response_info,
                                       granted_future.GetCallback());
  EXPECT_TRUE(granted_future.Get().ShouldAllowNavigation());

  NSURLResponse* ungranted_response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://ungranted.com/next"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      ungranted_future;
  fake_web_state_->ShouldAllowResponse(ungranted_response, response_info,
                                       ungranted_future.GetCallback());
  EXPECT_TRUE(ungranted_future.Get().ShouldCancelNavigation());

  [handler disconnect];
}

// Tests that `GeminiActuationHandler` queries the Gemini provider for
// out-of-turn cross-origin navigation responses with the task's
// `AuthenticationService` and conversation ID, and caches approved origins.
TEST_F(GeminiActuationHandlerTest,
       NavigationConfirmation_EvaluatesAndCachesCrossOriginNavigations) {
  fake_web_state_->SetCurrentURL(GURL("https://www.google.com"));

  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);
  ASSERT_TRUE(DispatchCreateTaskRequest(
      handler,
      [[GeminiCreateTaskRequest alloc] initWithTitle:@"Book a flight"
                                      conversationID:kTestConversationID]));

  __block bool next_decision = false;
  __block int confirmation_call_count = 0;
  __block AuthenticationService* last_authentication_service = nullptr;
  __block NSString* last_conversation_id = nil;
  __block url::Origin last_confirmed_origin;
  ios::provider::SetNavigationConfirmationCallback(
      ^(AuthenticationService* authentication_service,
        NSString* conversation_id, const url::Origin& destination_origin,
        GeminiNavigationConfirmationCallback completion) {
        ++confirmation_call_count;
        last_authentication_service = authentication_service;
        last_conversation_id = [conversation_id copy];
        last_confirmed_origin = destination_origin;
        completion(next_decision);
      });

  web::WebStatePolicyDecider::ResponseInfo response_info(
      /*for_main_frame=*/true);

  // Case 1: Origin critic approves the cross-origin navigation.
  next_decision = true;
  NSURLResponse* approved_response = [[NSURLResponse
      alloc] initWithURL:[NSURL
                             URLWithString:@"https://www.airline.com/flights"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      approved_future;
  fake_web_state_->ShouldAllowResponse(approved_response, response_info,
                                       approved_future.GetCallback());
  EXPECT_TRUE(approved_future.Get().ShouldAllowNavigation());
  EXPECT_EQ(1, confirmation_call_count);
  EXPECT_EQ(authentication_service_.get(), last_authentication_service);
  EXPECT_NSEQ(kTestConversationID, last_conversation_id);
  EXPECT_EQ(url::Origin::Create(GURL("https://www.airline.com")),
            last_confirmed_origin);

  // Case 2: A subsequent navigation to the same approved origin hits
  // `OriginGatingCache` without querying the provider again.
  next_decision = false;
  last_confirmed_origin = url::Origin();
  NSURLResponse* cached_response = [[NSURLResponse
      alloc] initWithURL:[NSURL
                             URLWithString:@"https://www.airline.com/checkout"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      cached_future;
  fake_web_state_->ShouldAllowResponse(cached_response, response_info,
                                       cached_future.GetCallback());
  EXPECT_TRUE(cached_future.Get().ShouldAllowNavigation());
  EXPECT_EQ(1, confirmation_call_count);
  EXPECT_TRUE(last_confirmed_origin.opaque());

  // Case 3: Origin critic rejects a subsequent cross-origin navigation to a
  // different uncached origin.
  next_decision = false;
  NSURLResponse* rejected_response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://www.hotel.com/rooms"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      rejected_future;
  fake_web_state_->ShouldAllowResponse(rejected_response, response_info,
                                       rejected_future.GetCallback());
  EXPECT_TRUE(rejected_future.Get().ShouldCancelNavigation());
  EXPECT_EQ(2, confirmation_call_count);
  EXPECT_EQ(url::Origin::Create(GURL("https://www.hotel.com")),
            last_confirmed_origin);

  [handler disconnect];
}

// Tests that replacement tasks for the same conversation continue querying the
// Gemini provider with the conversation ID.
TEST_F(GeminiActuationHandlerTest,
       NavigationConfirmation_AppliesToReplacementTasks) {
  fake_web_state_->SetCurrentURL(GURL("https://www.google.com"));

  GeminiActuationHandler* handler = CreateHandler();
  __block int call_count = 0;
  __block AuthenticationService* last_authentication_service = nullptr;
  __block NSString* last_conversation_id = nil;
  ios::provider::SetNavigationConfirmationCallback(
      ^(AuthenticationService* authentication_service,
        NSString* conversation_id, const url::Origin& destination_origin,
        GeminiNavigationConfirmationCallback completion) {
        ++call_count;
        last_authentication_service = authentication_service;
        last_conversation_id = [conversation_id copy];
        completion(YES);
      });

  SendChatMessage(handler);
  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:@"Book a flight"
                                      conversationID:kTestConversationID];
  ASSERT_TRUE(DispatchCreateTaskRequest(handler, create_request));

  web::WebStatePolicyDecider::ResponseInfo response_info(
      /*for_main_frame=*/true);
  NSURLResponse* first_response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://www.airline.com/a"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      first_future;
  fake_web_state_->ShouldAllowResponse(first_response, response_info,
                                       first_future.GetCallback());
  EXPECT_TRUE(first_future.Get().ShouldAllowNavigation());
  EXPECT_EQ(1, call_count);
  EXPECT_EQ(authentication_service_.get(), last_authentication_service);
  EXPECT_NSEQ(kTestConversationID, last_conversation_id);

  // The replacement task for the same conversation keeps navigation
  // confirmation wired.
  ASSERT_TRUE(DispatchCreateTaskRequest(handler, create_request));
  last_authentication_service = nullptr;
  last_conversation_id = nil;
  NSURLResponse* replacement_response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://www.hotel.com/b"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      replacement_future;
  fake_web_state_->ShouldAllowResponse(replacement_response, response_info,
                                       replacement_future.GetCallback());
  EXPECT_TRUE(replacement_future.Get().ShouldAllowNavigation());
  EXPECT_EQ(2, call_count);
  EXPECT_EQ(authentication_service_.get(), last_authentication_service);
  EXPECT_NSEQ(kTestConversationID, last_conversation_id);

  [handler disconnect];
}

// Tests that uncached cross-origin navigations fail closed when the provider
// uses its default behavior or when `AuthenticationService` is null.
TEST_F(GeminiActuationHandlerTest,
       NavigationConfirmation_DefaultAndNullAuthenticationServiceFailClosed) {
  fake_web_state_->SetCurrentURL(GURL("https://www.google.com"));

  web::WebStatePolicyDecider::ResponseInfo response_info(
      /*for_main_frame=*/true);
  NSURLResponse* response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://www.hotel.com/b"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];

  // Default test provider (no callback registered) fails closed.
  {
    GeminiActuationHandler* handler = CreateHandler();
    SendChatMessage(handler);
    ASSERT_TRUE(DispatchCreateTaskRequest(
        handler,
        [[GeminiCreateTaskRequest alloc] initWithTitle:@"Book a flight"
                                        conversationID:kTestConversationID]));

    base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> future;
    fake_web_state_->ShouldAllowResponse(response, response_info,
                                         future.GetCallback());
    EXPECT_TRUE(future.Get().ShouldCancelNavigation());
    [handler disconnect];
    // Drain the task stop before creating the next task.
    actor::FlushCurrentSequence();
  }

  // Null `AuthenticationService` fails closed without querying the provider.
  {
    __block int call_count = 0;
    ios::provider::SetNavigationConfirmationCallback(
        ^(AuthenticationService* authentication_service,
          NSString* conversation_id, const url::Origin& destination_origin,
          GeminiNavigationConfirmationCallback completion) {
          ++call_count;
          completion(YES);
        });

    GeminiActuationHandler* handler =
        CreateHandler(/*authentication_service=*/nullptr);
    SendChatMessage(handler);
    ASSERT_TRUE(DispatchCreateTaskRequest(
        handler,
        [[GeminiCreateTaskRequest alloc] initWithTitle:@"Book a flight"
                                        conversationID:kTestConversationID]));

    base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> future;
    fake_web_state_->ShouldAllowResponse(response, response_info,
                                         future.GetCallback());
    EXPECT_TRUE(future.Get().ShouldCancelNavigation());
    EXPECT_EQ(0, call_count);
    [handler disconnect];
  }
}

// Tests that navigation confirmation fails closed when the provider drops its
// completion block without invoking it.
TEST_F(GeminiActuationHandlerTest,
       NavigationConfirmation_DroppedCompletionFailsClosed) {
  fake_web_state_->SetCurrentURL(GURL("https://www.google.com"));

  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);
  ASSERT_TRUE(DispatchCreateTaskRequest(
      handler,
      [[GeminiCreateTaskRequest alloc] initWithTitle:@"Book a flight"
                                      conversationID:kTestConversationID]));

  __block int call_count = 0;
  ios::provider::SetNavigationConfirmationCallback(
      ^(AuthenticationService* authentication_service,
        NSString* conversation_id, const url::Origin& destination_origin,
        GeminiNavigationConfirmationCallback completion) {
        ++call_count;
      });

  web::WebStatePolicyDecider::ResponseInfo response_info(
      /*for_main_frame=*/true);
  NSURLResponse* dropped_response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://www.airline.com/a"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      dropped_future;
  fake_web_state_->ShouldAllowResponse(dropped_response, response_info,
                                       dropped_future.GetCallback());
  EXPECT_TRUE(dropped_future.Get().ShouldCancelNavigation());
  EXPECT_EQ(1, call_count);

  [handler disconnect];
}

// Tests that `GeminiCreateTaskRequest` and `GeminiActuationRequest` normalize
// empty conversation IDs to nil.
TEST_F(GeminiActuationHandlerTest,
       ConversationIDNormalization_EmptyStringBecomesNil) {
  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:@""];
  EXPECT_NSEQ(kTestTaskTitle, create_request.title);
  EXPECT_EQ(nil, create_request.conversationID);

  GeminiActuationRequest* actuation_request =
      [[GeminiActuationRequest alloc] initWithActionProtos:nil
                                                taskUpdate:nil
                                               yieldAction:nil
                                            conversationID:@""];
  EXPECT_EQ(nil, actuation_request.conversationID);
}

// Tests that `dispatchCreateTaskRequest:completionBlock:` rejects nil requests
// and missing or empty conversation IDs.
TEST_F(GeminiActuationHandlerTest,
       DispatchCreateTaskRequest_RejectsInvalidArguments) {
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);

  EXPECT_FALSE(DispatchCreateTaskRequest(handler, nil));

  GeminiCreateTaskRequest* nil_conv =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:nil];
  EXPECT_FALSE(DispatchCreateTaskRequest(handler, nil_conv));

  GeminiCreateTaskRequest* empty_conv =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:@""];
  EXPECT_FALSE(DispatchCreateTaskRequest(handler, empty_conv));

  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
  [handler disconnect];
}

// Tests that `dispatchCreateTaskRequest:completionBlock:` returns NO after
// `-disconnect`.
TEST_F(GeminiActuationHandlerTest,
       DispatchCreateTaskRequest_ReturnsFalseWhenDisconnected) {
  GeminiActuationHandler* handler = CreateHandler();
  [handler disconnect];

  GeminiCreateTaskRequest* valid_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  EXPECT_FALSE(DispatchCreateTaskRequest(handler, valid_request));
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
}

// Tests that `dispatchCreateTaskRequest:completionBlock:` answers an immediate
// failure asynchronously.
TEST_F(GeminiActuationHandlerTest,
       DispatchCreateTaskRequest_ImmediateFailureCompletesAsynchronously) {
  GeminiActuationHandler* handler = CreateHandler();

  base::test::TestFuture<GeminiCreateTaskResponse*> future;
  [handler dispatchCreateTaskRequest:nil
                     completionBlock:GetCreateTaskCompletionBlock(future)];
  EXPECT_FALSE(future.IsReady());

  ASSERT_NE(nil, future.Get());
  EXPECT_FALSE(future.Get().success);
}

// Tests that `dispatchCreateTaskRequest:completionBlock:` answers an immediate
// success asynchronously.
TEST_F(GeminiActuationHandlerTest,
       DispatchCreateTaskRequest_ImmediateSuccessCompletesAsynchronously) {
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);
  GeminiCreateTaskRequest* request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];

  base::test::TestFuture<GeminiCreateTaskResponse*> future;
  [handler dispatchCreateTaskRequest:request
                     completionBlock:GetCreateTaskCompletionBlock(future)];
  EXPECT_FALSE(future.IsReady());

  ASSERT_NE(nil, future.Get());
  EXPECT_TRUE(future.Get().success);
  [handler disconnect];
}

// Tests that `dispatchActuationRequest:completionBlock:` answers an immediate
// rejection asynchronously.
TEST_F(GeminiActuationHandlerTest,
       DispatchActuationRequest_ImmediateRejectionCompletesAsynchronously) {
  GeminiActuationHandler* handler = CreateHandler();
  GeminiActuationRequest* request =
      [[GeminiActuationRequest alloc] initWithActionProtos:@[]
                                                taskUpdate:nil
                                               yieldAction:nil
                                            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(future)];
  EXPECT_FALSE(future.IsReady());

  ASSERT_NE(nil, future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            future.Get().resultCode);
}

// Tests that `dispatchCreateTaskRequest:completionBlock:` creates a task and
// routes `dispatchActuationRequest:completionBlock:` by `conversationID`, while
// rejecting unknown or missing conversation IDs and clearing state on stop.
TEST_F(GeminiActuationHandlerTest,
       DispatchCreateTaskRequest_RoutesByConversationIDAndCleansUpOnStop) {
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);

  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  ASSERT_TRUE(DispatchCreateTaskRequest(handler, create_request));
  EXPECT_EQ(actor::ActorTaskState::kInit, actor_service_->GetActiveTaskState());

  // Unknown conversation ID is rejected with `kTaskWentAway`.
  GeminiYieldAction* complete_yield = [[GeminiYieldAction alloc]
      initWithReason:GeminiYieldReason::kTaskComplete];
  GeminiActuationRequest* wrong_conv_request = [[GeminiActuationRequest alloc]
      initWithActionProtos:nil
                taskUpdate:nil
               yieldAction:complete_yield
            conversationID:kOtherConversationID];

  base::test::TestFuture<GeminiActuationResponse*> wrong_conv_future;
  [handler dispatchActuationRequest:wrong_conv_request
                    completionBlock:GetCompletionBlock(wrong_conv_future)];
  ASSERT_NE(nil, wrong_conv_future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            wrong_conv_future.Get().resultCode);

  // Missing conversation ID is rejected with `kTaskWentAway`.
  GeminiActuationRequest* nil_conv_request =
      [[GeminiActuationRequest alloc] initWithActionProtos:nil
                                                taskUpdate:nil
                                               yieldAction:complete_yield
                                            conversationID:nil];
  base::test::TestFuture<GeminiActuationResponse*> nil_conv_future;
  [handler dispatchActuationRequest:nil_conv_request
                    completionBlock:GetCompletionBlock(nil_conv_future)];
  ASSERT_NE(nil, nil_conv_future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            nil_conv_future.Get().resultCode);

  // Matching conversation ID stops the task cleanly.
  GeminiActuationRequest* matching_request =
      [[GeminiActuationRequest alloc] initWithActionProtos:nil
                                                taskUpdate:nil
                                               yieldAction:complete_yield
                                            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> complete_future;
  [handler dispatchActuationRequest:matching_request
                    completionBlock:GetCompletionBlock(complete_future)];
  ASSERT_NE(nil, complete_future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk,
            complete_future.Get().resultCode);

  // Follow-up request for the stopped conversation ID is rejected.
  base::test::TestFuture<GeminiActuationResponse*> followup_future;
  [handler dispatchActuationRequest:matching_request
                    completionBlock:GetCompletionBlock(followup_future)];
  ASSERT_NE(nil, followup_future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            followup_future.Get().resultCode);

  [handler disconnect];
}

// Tests that `dispatchCreateTaskRequest:` records the conversation ID in the
// task's `TaskSourceInfo`.
TEST_F(GeminiActuationHandlerTest, DispatchCreateTaskRequest_SetsConversation) {
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);
  TestActorTaskLifecycleObserver* observer =
      [[TestActorTaskLifecycleObserver alloc] init];
  base::test::TestFuture<actor::ActorTaskId, actor::TaskSourceInfo>
      start_future;
  auto* start_future_ptr = &start_future;
  observer.onStart =
      ^(actor::ActorTaskId task_id, const actor::TaskSourceInfo& source_info) {
        start_future_ptr->SetValue(task_id, source_info);
      };
  actor_service_->AddTaskLifecycleObserver(observer);
  base::ScopedClosureRunner remove_observer(base::BindOnce(
      [](actor::ActorService* service,
         TestActorTaskLifecycleObserver* task_observer) {
        service->RemoveTaskLifecycleObserver(task_observer);
      },
      actor_service_, observer));

  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  ASSERT_TRUE(DispatchCreateTaskRequest(handler, create_request));

  ASSERT_TRUE(start_future.Wait());
  const actor::TaskSourceInfo& source_info = start_future.Get<1>();
  EXPECT_EQ(actor::TaskSourceInfo::Client::kGlic, source_info.type);
  EXPECT_EQ((actor::TaskSourceInfo::Conversation{
                actor::TaskSourceInfo::Conversation::Provider::kGemini,
                "conversation_id"}),
            source_info.conversation);

  [handler disconnect];
}

// Tests that stopping a task externally clears its conversation ID mapping so
// follow-up requests are rejected with `kTaskWentAway`.
TEST_F(GeminiActuationHandlerTest,
       DispatchCreateTaskRequest_ExternalStopClearsConversationMapping) {
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);
  TestActorTaskLifecycleObserver* observer =
      [[TestActorTaskLifecycleObserver alloc] init];
  base::test::TestFuture<actor::ActorTaskId, actor::TaskSourceInfo>
      start_future;
  auto* start_future_ptr = &start_future;
  observer.onStart =
      ^(actor::ActorTaskId task_id, const actor::TaskSourceInfo& source_info) {
        start_future_ptr->SetValue(task_id, source_info);
      };
  base::test::TestFuture<actor::ActorTaskId> stop_future;
  auto* stop_future_ptr = &stop_future;
  observer.onStop = ^(actor::ActorTaskId task_id) {
    stop_future_ptr->SetValue(task_id);
  };
  // Register after `CreateHandler()` so `handler` receives the stop
  // notification before `observer`.
  actor_service_->AddTaskLifecycleObserver(observer);
  base::ScopedClosureRunner remove_observer(base::BindOnce(
      [](actor::ActorService* service,
         TestActorTaskLifecycleObserver* task_observer) {
        service->RemoveTaskLifecycleObserver(task_observer);
      },
      actor_service_, observer));

  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  ASSERT_TRUE(DispatchCreateTaskRequest(handler, create_request));
  ASSERT_TRUE(start_future.Wait());
  actor::ActorTaskId task_id = start_future.Get<0>();

  actor_service_->StopTask(task_id,
                           actor::ActorTaskStoppedReason::kStoppedByUser);
  ASSERT_TRUE(stop_future.Wait());

  GeminiYieldAction* complete_yield = [[GeminiYieldAction alloc]
      initWithReason:GeminiYieldReason::kTaskComplete];
  GeminiActuationRequest* followup_request =
      [[GeminiActuationRequest alloc] initWithActionProtos:nil
                                                taskUpdate:nil
                                               yieldAction:complete_yield
                                            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> followup_future;
  [handler dispatchActuationRequest:followup_request
                    completionBlock:GetCompletionBlock(followup_future)];
  ASSERT_NE(nil, followup_future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            followup_future.Get().resultCode);

  [handler disconnect];
}

// Tests that calling `dispatchCreateTaskRequest:completionBlock:` for an
// already-active conversation ID stops the prior task completely before
// creating the replacement task and routing subsequent requests to it.
TEST_F(GeminiActuationHandlerTest,
       DispatchCreateTaskRequest_ReplacesExistingTaskForSameConversationID) {
  ActorTabHelper::CreateForWebState(fake_web_state_);
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);
  TestActorTaskLifecycleObserver* observer =
      [[TestActorTaskLifecycleObserver alloc] init];
  std::vector<std::string> lifecycle_events;
  auto* events_ptr = &lifecycle_events;
  std::vector<actor::ActorTaskId> started_task_ids;
  auto* started_ids_ptr = &started_task_ids;
  base::test::TestFuture<actor::ActorTaskId> second_start_future;
  auto* second_start_ptr = &second_start_future;
  base::test::TestFuture<actor::ActorTaskId> stop_future;
  auto* stop_future_ptr = &stop_future;
  observer.onStart =
      ^(actor::ActorTaskId task_id, const actor::TaskSourceInfo& source_info) {
        events_ptr->push_back("start");
        started_ids_ptr->push_back(task_id);
        if (started_ids_ptr->size() == 2u) {
          second_start_ptr->SetValue(task_id);
        }
      };
  observer.onStop = ^(actor::ActorTaskId task_id) {
    events_ptr->push_back("stop");
    if (!stop_future_ptr->IsReady()) {
      stop_future_ptr->SetValue(task_id);
    }
  };
  // Register after `CreateHandler()` so `handler` receives the stop
  // notification before `observer`.
  actor_service_->AddTaskLifecycleObserver(observer);
  base::ScopedClosureRunner remove_observer(base::BindOnce(
      [](actor::ActorService* service,
         TestActorTaskLifecycleObserver* task_observer) {
        service->RemoveTaskLifecycleObserver(task_observer);
      },
      actor_service_, observer));

  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  ASSERT_TRUE(DispatchCreateTaskRequest(handler, create_request));
  ASSERT_TRUE(DispatchCreateTaskRequest(handler, create_request));

  ASSERT_TRUE(stop_future.Wait());
  ASSERT_TRUE(second_start_future.Wait());
  ASSERT_EQ(2u, started_task_ids.size());
  EXPECT_NE(started_task_ids[0], started_task_ids[1]);
  EXPECT_EQ(started_task_ids[0], stop_future.Get());
  // Confirm the prior task stopped before the replacement task started and
  // its destruction did not clobber the replacement's tab control state.
  EXPECT_EQ((std::vector<std::string>{"start", "stop", "start"}),
            lifecycle_events);
  actor::FlushCurrentSequence();
  EXPECT_EQ(actor::ActorControlState::kActorControlled,
            ActorTabHelper::FromWebState(fake_web_state_)->GetControlState());

  GeminiYieldAction* complete_yield = [[GeminiYieldAction alloc]
      initWithReason:GeminiYieldReason::kTaskComplete];
  GeminiActuationRequest* complete_request =
      [[GeminiActuationRequest alloc] initWithActionProtos:nil
                                                taskUpdate:nil
                                               yieldAction:complete_yield
                                            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> complete_future;
  [handler dispatchActuationRequest:complete_request
                    completionBlock:GetCompletionBlock(complete_future)];
  ASSERT_NE(nil, complete_future.Get());
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk,
            complete_future.Get().resultCode);

  [handler disconnect];
}

// Tests that `dispatchCreateTaskRequest:completionBlock:` fails, leaving the
// existing task untouched, when another conversation's task controls the
// prompted tab.
TEST_F(GeminiActuationHandlerTest,
       DispatchCreateTaskRequest_FailsOnTabOfAnotherConversation) {
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);
  ASSERT_TRUE(DispatchCreateTaskRequest(
      handler,
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID]));
  const actor::ActorTaskId task_id =
      actor_service_->GetTaskControllingWebStateForTesting(fake_web_state_);
  ASSERT_FALSE(task_id.is_null());

  EXPECT_FALSE(DispatchCreateTaskRequest(
      handler,
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kOtherConversationID]));

  EXPECT_EQ(task_id, actor_service_->GetTaskControllingWebStateForTesting(
                         fake_web_state_));
  GeminiActuationRequest* other_request = [[GeminiActuationRequest alloc]
      initWithActionProtos:@[]
                taskUpdate:@"Update"
               yieldAction:nil
            conversationID:kOtherConversationID];
  base::test::TestFuture<GeminiActuationResponse*> other_future;
  [handler dispatchActuationRequest:other_request
                    completionBlock:GetCompletionBlock(other_future)];
  GeminiActuationResponse* other_response = other_future.Get();
  ASSERT_NE(nil, other_response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway,
            other_response.resultCode);

  GeminiActuationRequest* complete_request =
      CreateYieldRequest(GeminiYieldReason::kTaskComplete, /*message=*/nil);
  base::test::TestFuture<GeminiActuationResponse*> complete_future;
  [handler dispatchActuationRequest:complete_request
                    completionBlock:GetCompletionBlock(complete_future)];
  GeminiActuationResponse* complete_response = complete_future.Get();
  ASSERT_NE(nil, complete_response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, complete_response.resultCode);

  [handler disconnect];
}

// Tests that back-to-back replacement creates for a conversation cancel the
// first pending create with NO and leave a single live task on the tab.
TEST_F(
    GeminiActuationHandlerTest,
    DispatchCreateTaskRequest_BackToBackForSameConversationKeepsLastRequest) {
  ActorTabHelper::CreateForWebState(fake_web_state_);
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);
  TestActorTaskLifecycleObserver* observer =
      [[TestActorTaskLifecycleObserver alloc] init];
  base::ScopedClosureRunner remove_observer =
      AddTaskLifecycleObserver(observer);
  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  ASSERT_TRUE(DispatchCreateTaskRequest(handler, create_request));

  base::test::TestFuture<GeminiCreateTaskResponse*> first_future;
  [handler
      dispatchCreateTaskRequest:create_request
                completionBlock:GetCreateTaskCompletionBlock(first_future)];
  EXPECT_FALSE(first_future.IsReady());
  base::test::TestFuture<GeminiCreateTaskResponse*> second_future;
  [handler
      dispatchCreateTaskRequest:create_request
                completionBlock:GetCreateTaskCompletionBlock(second_future)];
  EXPECT_FALSE(first_future.IsReady());

  GeminiCreateTaskResponse* first_response = first_future.Get();
  ASSERT_NE(nil, first_response);
  EXPECT_FALSE(first_response.success);
  GeminiCreateTaskResponse* second_response = second_future.Get();
  ASSERT_NE(nil, second_response);
  EXPECT_TRUE(second_response.success);
  const actor::ActorTaskId task_id =
      actor_service_->GetTaskControllingWebStateForTesting(fake_web_state_);
  EXPECT_FALSE(task_id.is_null());
  EXPECT_EQ(std::set<actor::ActorTaskId>{task_id}, observer.liveTaskIDs);
  EXPECT_EQ(actor::ActorControlState::kActorControlled,
            ActorTabHelper::FromWebState(fake_web_state_)->GetControlState());

  [handler disconnect];
}

// Tests that a create immediately after a task-complete yield succeeds once the
// queued stop releases the tab.
TEST_F(GeminiActuationHandlerTest,
       DispatchCreateTaskRequest_SucceedsRightAfterStopYield) {
  ActorTabHelper::CreateForWebState(fake_web_state_);
  ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(fake_web_state_);
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);
  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  ASSERT_TRUE(DispatchCreateTaskRequest(handler, create_request));
  const actor::ActorTaskId first_task_id =
      actor_service_->GetTaskControllingWebStateForTesting(fake_web_state_);
  ASSERT_FALSE(first_task_id.is_null());

  GeminiActuationRequest* complete_request =
      CreateYieldRequest(GeminiYieldReason::kTaskComplete, /*message=*/nil);
  base::test::TestFuture<GeminiActuationResponse*> complete_future;
  [handler dispatchActuationRequest:complete_request
                    completionBlock:GetCompletionBlock(complete_future)];

  EXPECT_TRUE(DispatchCreateTaskRequest(handler, create_request));
  GeminiActuationResponse* complete_response = complete_future.Get();
  ASSERT_NE(nil, complete_response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kOk, complete_response.resultCode);
  const actor::ActorTaskId second_task_id =
      actor_service_->GetTaskControllingWebStateForTesting(fake_web_state_);
  EXPECT_FALSE(second_task_id.is_null());
  EXPECT_NE(first_task_id, second_task_id);
  EXPECT_EQ(actor::ActorControlState::kActorControlled,
            tab_helper->GetControlState());

  [handler disconnect];
}

// Tests that disconnecting while a replacement task creation is queued invokes
// the pending completion block with NO.
TEST_F(
    GeminiActuationHandlerTest,
    DispatchCreateTaskRequest_DisconnectDuringReplacementInvokesCompletionWithNo) {
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);
  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  ASSERT_TRUE(DispatchCreateTaskRequest(handler, create_request));

  base::test::TestFuture<GeminiCreateTaskResponse*> replacement_future;
  auto* replacement_ptr = &replacement_future;
  [handler dispatchCreateTaskRequest:create_request
                     completionBlock:^(GeminiCreateTaskResponse* response) {
                       replacement_ptr->SetValue(response);
                     }];
  EXPECT_FALSE(replacement_future.IsReady());

  [handler disconnect];
  EXPECT_FALSE(replacement_future.IsReady());
  ASSERT_NE(nil, replacement_future.Get());
  EXPECT_FALSE(replacement_future.Get().success);
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
}

// Tests that deallocating the handler while a task replacement is queued stops
// the orphaned task and invokes the pending completion block with NO.
TEST_F(
    GeminiActuationHandlerTest,
    DispatchCreateTaskRequest_HandlerDeallocatedDuringReplacementInvokesCompletionWithNo) {
  base::test::TestFuture<GeminiCreateTaskResponse*> replacement_future;
  auto* replacement_ptr = &replacement_future;
  __weak GeminiActuationHandler* weak_handler = nil;
  @autoreleasepool {
    GeminiActuationHandler* handler = CreateHandler();
    weak_handler = handler;
    SendChatMessage(handler);
    GeminiCreateTaskRequest* create_request =
        [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                        conversationID:kTestConversationID];
    ASSERT_TRUE(DispatchCreateTaskRequest(handler, create_request));
    [handler dispatchCreateTaskRequest:create_request
                       completionBlock:^(GeminiCreateTaskResponse* response) {
                         replacement_ptr->SetValue(response);
                       }];
  }
  ASSERT_EQ(nil, weak_handler);
  EXPECT_FALSE(replacement_future.IsReady());

  ASSERT_NE(nil, replacement_future.Get());
  EXPECT_FALSE(replacement_future.Get().success);
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
}

// Tests that closing the prompted tab while task creation is queued cancels
// creation without starting the task and answers the create request with NO.
TEST_F(GeminiActuationHandlerTest,
       DispatchCreateTaskRequest_TabClosedBeforeCreationStopsTaskAndAnswersNo) {
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);

  TestActorTaskLifecycleObserver* observer =
      [[TestActorTaskLifecycleObserver alloc] init];
  NSMutableArray<NSString*>* lifecycle_events = [NSMutableArray array];
  observer.onStart = ^(actor::ActorTaskId, const actor::TaskSourceInfo&) {
    [lifecycle_events addObject:@"start"];
  };
  observer.onStop = ^(actor::ActorTaskId) {
    [lifecycle_events addObject:@"stop"];
  };
  base::ScopedClosureRunner remove_observer =
      AddTaskLifecycleObserver(observer);

  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  base::test::TestFuture<GeminiCreateTaskResponse*> create_future;
  [handler
      dispatchCreateTaskRequest:create_request
                completionBlock:GetCreateTaskCompletionBlock(create_future)];

  fake_web_state_ = nullptr;
  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kUserAction);

  GeminiCreateTaskResponse* response = create_future.Get();
  ASSERT_NE(nil, response);
  EXPECT_FALSE(response.success);
  // Drain to verify no stray lifecycle notifications arrive.
  actor::FlushCurrentSequence();
  EXPECT_EQ(0u, lifecycle_events.count);
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());

  [handler disconnect];
}

// Tests that closing the prompted tab after the task activates but before the
// creation reply runs stops the task and answers the create request with NO.
TEST_F(GeminiActuationHandlerTest,
       DispatchCreateTaskRequest_TabClosedAfterActivationBeforeReplyAnswersNo) {
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);

  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  base::test::TestFuture<GeminiCreateTaskResponse*> create_future;
  [handler
      dispatchCreateTaskRequest:create_request
                completionBlock:GetCreateTaskCompletionBlock(create_future)];

  // Run `DoCreateTask()`, leaving the creation reply queued.
  actor::RunAlreadyPostedTasks();
  ASSERT_FALSE(create_future.IsReady());

  fake_web_state_ = nullptr;
  browser_->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kUserAction);

  GeminiCreateTaskResponse* response = create_future.Get();
  ASSERT_NE(nil, response);
  EXPECT_FALSE(response.success);
  // Drain deferred teardown after the synchronous stop request.
  actor::FlushCurrentSequence();
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());

  [handler disconnect];
}

// Tests that replacing the prompted tab while creation is queued cancels
// creation without starting the task and answers the create request with NO.
TEST_F(
    GeminiActuationHandlerTest,
    DispatchCreateTaskRequest_TabReplacedBeforeCreationStopsTaskAndAnswersNo) {
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);

  TestActorTaskLifecycleObserver* observer =
      [[TestActorTaskLifecycleObserver alloc] init];
  NSMutableArray<NSString*>* lifecycle_events = [NSMutableArray array];
  observer.onStart = ^(actor::ActorTaskId, const actor::TaskSourceInfo&) {
    [lifecycle_events addObject:@"start"];
  };
  observer.onStop = ^(actor::ActorTaskId) {
    [lifecycle_events addObject:@"stop"];
  };
  base::ScopedClosureRunner remove_observer =
      AddTaskLifecycleObserver(observer);

  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  base::test::TestFuture<GeminiCreateTaskResponse*> create_future;
  [handler
      dispatchCreateTaskRequest:create_request
                completionBlock:GetCreateTaskCompletionBlock(create_future)];

  fake_web_state_ = nullptr;
  browser_->GetWebStateList()->ReplaceWebStateAt(
      0, std::make_unique<web::FakeWebState>());

  GeminiCreateTaskResponse* response = create_future.Get();
  ASSERT_NE(nil, response);
  EXPECT_FALSE(response.success);
  // Drain to verify no stray lifecycle notifications arrive.
  actor::FlushCurrentSequence();
  EXPECT_EQ(0u, lifecycle_events.count);
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());

  [handler disconnect];
}

// Tests that a second same-turn create for the same conversation cancels the
// first pending create with NO and creates only the replacement task.
TEST_F(GeminiActuationHandlerTest,
       DispatchCreateTaskRequest_SameTurnDoubleCreateSupersedesFirst) {
  ActorTabHelper::CreateForWebState(fake_web_state_);
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);

  GeminiCreateTaskRequest* first_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:@"First"
                                      conversationID:kTestConversationID];
  GeminiCreateTaskRequest* second_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:@"Second"
                                      conversationID:kTestConversationID];

  base::test::TestFuture<GeminiCreateTaskResponse*> first_future;
  base::test::TestFuture<GeminiCreateTaskResponse*> second_future;
  [handler
      dispatchCreateTaskRequest:first_request
                completionBlock:GetCreateTaskCompletionBlock(first_future)];
  [handler
      dispatchCreateTaskRequest:second_request
                completionBlock:GetCreateTaskCompletionBlock(second_future)];

  ASSERT_NE(nil, first_future.Get());
  EXPECT_FALSE(first_future.Get().success);
  ASSERT_NE(nil, second_future.Get());
  EXPECT_TRUE(second_future.Get().success);
  EXPECT_EQ(actor::ActorTaskState::kInit, actor_service_->GetActiveTaskState());
  EXPECT_EQ(actor::ActorControlState::kActorControlled,
            ActorTabHelper::FromWebState(fake_web_state_)->GetControlState());

  [handler disconnect];
}

// Tests that a second create arriving after the first task's creation ran but
// before its posted creation reply executes still answers the first request
// with NO and leaves only the replacement task active.
TEST_F(GeminiActuationHandlerTest,
       DispatchCreateTaskRequest_SupersededBeforeCreateReplyCancelsFirst) {
  ActorTabHelper::CreateForWebState(fake_web_state_);
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);

  GeminiCreateTaskRequest* first_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:@"First"
                                      conversationID:kTestConversationID];
  GeminiCreateTaskRequest* second_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:@"Second"
                                      conversationID:kTestConversationID];

  base::test::TestFuture<GeminiCreateTaskResponse*> first_future;
  [handler
      dispatchCreateTaskRequest:first_request
                completionBlock:GetCreateTaskCompletionBlock(first_future)];
  // Run `DoCreateTask()` while leaving the posted creation reply queued.
  actor::RunAlreadyPostedTasks();
  ASSERT_FALSE(first_future.IsReady());

  base::test::TestFuture<GeminiCreateTaskResponse*> second_future;
  [handler
      dispatchCreateTaskRequest:second_request
                completionBlock:GetCreateTaskCompletionBlock(second_future)];

  GeminiCreateTaskResponse* first_response = first_future.Get();
  ASSERT_NE(nil, first_response);
  EXPECT_FALSE(first_response.success);
  GeminiCreateTaskResponse* second_response = second_future.Get();
  ASSERT_NE(nil, second_response);
  EXPECT_TRUE(second_response.success);
  EXPECT_EQ(actor::ActorTaskState::kInit, actor_service_->GetActiveTaskState());
  EXPECT_EQ(actor::ActorControlState::kActorControlled,
            ActorTabHelper::FromWebState(fake_web_state_)->GetControlState());

  [handler disconnect];
}

// Tests that shutting down `ActorService` while a replacement task creation is
// queued drops the pending completion block, like other pending replies.
TEST_F(GeminiActuationHandlerTest,
       DispatchCreateTaskRequest_ShutdownDuringReplacementDropsCompletion) {
  GeminiActuationHandler* handler = CreateHandler();
  SendChatMessage(handler);
  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  ASSERT_TRUE(DispatchCreateTaskRequest(handler, create_request));

  base::test::TestFuture<GeminiCreateTaskResponse*> replacement_future;
  auto* replacement_ptr = &replacement_future;
  [handler dispatchCreateTaskRequest:create_request
                     completionBlock:^(GeminiCreateTaskResponse* response) {
                       replacement_ptr->SetValue(response);
                     }];
  EXPECT_FALSE(replacement_future.IsReady());

  actor_service_->Shutdown();
  // Drain the sequence to verify the dropped creation callback never runs.
  actor::FlushCurrentSequence();
  EXPECT_FALSE(replacement_future.IsReady());
  [handler disconnect];
}

// Tests that externally stopping an idle owned task (cancelled or failed) stops
// the active Gemini response once with its conversation ID.
TEST_F(GeminiActuationHandlerTest, StopGeminiResponse_ExternalStopWhileIdle) {
  for (actor::ActorTaskStoppedReason reason :
       {actor::ActorTaskStoppedReason::kStoppedByUser,
        actor::ActorTaskStoppedReason::kTabDetached,
        actor::ActorTaskStoppedReason::kBrowserFailure}) {
    SCOPED_TRACE(static_cast<int>(reason));
    GeminiActuationHandler* handler = CreateHandler();
    actor::ActorTaskId task_id = CreateTask(handler);
    NSMutableArray<NSString*>* stopped_conversations =
        RecordStopGeminiResponseCalls();

    StopTaskAndWait(task_id, reason);

    EXPECT_NSEQ(@[ kTestConversationID ], stopped_conversations);
    [handler disconnect];
  }
}

// Tests that externally stopping a task while an action is queued calls
// `StopGeminiResponse()` before the actuation completion receives
// `kTaskWentAway`, still invokes the completion, and does not fire twice when
// the lifecycle stop notification arrives.
TEST_F(GeminiActuationHandlerTest,
       StopGeminiResponse_ExternalUserStopWhileActionInFlight) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  NSMutableArray<NSString*>* events = [NSMutableArray array];
  NSMutableArray<NSString*>* stopped_conversations =
      RecordStopGeminiResponseCalls(events);

  optimization_guide::proto::Action action;
  action.mutable_create_tab();
  GeminiActuationRequest* request = [[GeminiActuationRequest alloc]
      initWithActionProtos:@[ SerializeProtoToNSData(action) ]
                taskUpdate:@"Action"
               yieldAction:nil
            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> response_future;
  ActuationCompletionBlock set_response = GetCompletionBlock(response_future);
  [handler dispatchActuationRequest:request
                    completionBlock:^(GeminiActuationResponse* response) {
                      [events addObject:@"completion"];
                      set_response(response);
                    }];

  StopTaskAndWait(task_id, actor::ActorTaskStoppedReason::kStoppedByUser);

  GeminiActuationResponse* response = response_future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
  NSArray<NSString*>* expected_events = @[ @"stop_response", @"completion" ];
  EXPECT_NSEQ(expected_events, events);
  EXPECT_NSEQ(@[ kTestConversationID ], stopped_conversations);
  [handler disconnect];
}

// Tests that externally stopping a task while a confirmation yield is active
// calls `StopGeminiResponse()` once before the completion receives
// `kTaskWentAway`.
TEST_F(GeminiActuationHandlerTest,
       StopGeminiResponse_ExternalUserStopWhileConfirmationInFlight) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  NSMutableArray<NSString*>* events = [NSMutableArray array];
  NSMutableArray<NSString*>* stopped_conversations =
      RecordStopGeminiResponseCalls(events);

  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  actor_service_->SetTaskInterventionDelegate(task_id, delegate);

  base::test::TestFuture<GeminiActuationResponse*> response_future;
  ActuationCompletionBlock set_response = GetCompletionBlock(response_future);
  [handler
      dispatchActuationRequest:CreateConfirmationRequest(kConfirmationMessage)
               completionBlock:^(GeminiActuationResponse* response) {
                 [events addObject:@"completion"];
                 set_response(response);
               }];
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.hasPendingUserIntervention; }));

  StopTaskAndWait(task_id, actor::ActorTaskStoppedReason::kStoppedByUser);

  GeminiActuationResponse* response = response_future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
  NSArray<NSString*>* expected_events = @[ @"stop_response", @"completion" ];
  EXPECT_NSEQ(expected_events, events);
  EXPECT_NSEQ(@[ kTestConversationID ], stopped_conversations);
  [handler disconnect];
}

// Tests that pausing an owned task does not call `StopGeminiResponse()`, and
// that externally stopping it while paused with a held action calls
// `StopGeminiResponse()` once before the completion receives `kTaskWentAway`.
TEST_F(GeminiActuationHandlerTest,
       StopGeminiResponse_PauseThenStopWhileActionHeld) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  NSMutableArray<NSString*>* events = [NSMutableArray array];
  NSMutableArray<NSString*>* stopped_conversations =
      RecordStopGeminiResponseCalls(events);

  actor_service_->PauseTask(task_id);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return actor_service_->GetActiveTaskState() ==
           actor::ActorTaskState::kPausedByUser;
  }));
  actor::FlushCurrentSequence();
  EXPECT_EQ(0u, stopped_conversations.count);

  // An unset action fails with `kToolUnknown` if executed, confirming the
  // request stays held as the active operation while paused.
  optimization_guide::proto::Action action;
  GeminiActuationRequest* request = [[GeminiActuationRequest alloc]
      initWithActionProtos:@[ SerializeProtoToNSData(action) ]
                taskUpdate:@"Action"
               yieldAction:nil
            conversationID:kTestConversationID];
  base::test::TestFuture<GeminiActuationResponse*> response_future;
  ActuationCompletionBlock set_response = GetCompletionBlock(response_future);
  [handler dispatchActuationRequest:request
                    completionBlock:^(GeminiActuationResponse* response) {
                      [events addObject:@"completion"];
                      set_response(response);
                    }];
  actor::FlushCurrentSequence();
  ASSERT_FALSE(response_future.IsReady());
  EXPECT_EQ(0u, stopped_conversations.count);

  StopTaskAndWait(task_id, actor::ActorTaskStoppedReason::kStoppedByUser);

  GeminiActuationResponse* response = response_future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
  NSArray<NSString*>* expected_events = @[ @"stop_response", @"completion" ];
  EXPECT_NSEQ(expected_events, events);
  EXPECT_NSEQ(@[ kTestConversationID ], stopped_conversations);
  [handler disconnect];
}

// Tests that stopping a task via a `kTaskComplete` or `kIrrelevantUserInput`
// yield does not call `StopGeminiResponse()`.
TEST_F(GeminiActuationHandlerTest,
       StopGeminiResponse_StopYieldDoesNotStopResponse) {
  for (GeminiYieldReason reason : {GeminiYieldReason::kTaskComplete,
                                   GeminiYieldReason::kIrrelevantUserInput}) {
    GeminiActuationHandler* handler = CreateHandler();
    actor::ActorTaskId task_id = CreateTask(handler);
    NSMutableArray<NSString*>* stopped_conversations =
        RecordStopGeminiResponseCalls();

    base::test::TestFuture<GeminiActuationResponse*> future;
    ActuationCompletionBlock set_response = GetCompletionBlock(future);
    GeminiActuationRequest* request =
        CreateYieldRequest(reason, /*message=*/nil);
    ExpectTaskStopsAfter(task_id, ^{
      [handler dispatchActuationRequest:request completionBlock:set_response];
    });

    ASSERT_NE(nil, future.Get());
    EXPECT_EQ(actor::mojom::ActionResultCode::kOk, future.Get().resultCode);
    EXPECT_EQ(0u, stopped_conversations.count);
  }
}

// Tests that replacing an existing task for the same conversation does not call
// `StopGeminiResponse()`.
TEST_F(GeminiActuationHandlerTest,
       StopGeminiResponse_ReplacingTaskDoesNotStopResponse) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId first_task_id = CreateTask(handler);
  NSMutableArray<NSString*>* stopped_conversations =
      RecordStopGeminiResponseCalls();

  __block bool replaced = false;
  GeminiCreateTaskRequest* replacement_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  ExpectTaskStopsAfter(first_task_id, ^{
    replaced = DispatchCreateTaskRequest(handler, replacement_request);
  });

  EXPECT_TRUE(replaced);
  EXPECT_EQ(0u, stopped_conversations.count);
}

// Tests that starting a new chat stops the previous task without calling
// `StopGeminiResponse()`.
TEST_F(GeminiActuationHandlerTest,
       StopGeminiResponse_NewChatDoesNotStopResponse) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  NSMutableArray<NSString*>* stopped_conversations =
      RecordStopGeminiResponseCalls();

  ExpectTaskStopsAfter(task_id, ^{
    [handler didStartNewChat];
  });

  EXPECT_EQ(0u, stopped_conversations.count);
}

// Tests that disconnecting the handler while an action is queued still delivers
// `kTaskWentAway` to the completion block without calling
// `StopGeminiResponse()`.
TEST_F(GeminiActuationHandlerTest,
       StopGeminiResponse_DisconnectWithInFlightActionDoesNotStopResponse) {
  GeminiActuationHandler* handler = CreateHandler();
  CreateTask(handler);
  NSMutableArray<NSString*>* stopped_conversations =
      RecordStopGeminiResponseCalls();

  optimization_guide::proto::Action action;
  action.mutable_create_tab();
  GeminiActuationRequest* request = [[GeminiActuationRequest alloc]
      initWithActionProtos:@[ SerializeProtoToNSData(action) ]
                taskUpdate:@"Action"
               yieldAction:nil
            conversationID:kTestConversationID];

  base::test::TestFuture<GeminiActuationResponse*> response_future;
  [handler dispatchActuationRequest:request
                    completionBlock:GetCompletionBlock(response_future)];

  [handler disconnect];

  GeminiActuationResponse* response = response_future.Get();
  ASSERT_NE(nil, response);
  EXPECT_EQ(actor::mojom::ActionResultCode::kTaskWentAway, response.resultCode);
  actor::FlushCurrentSequence();
  EXPECT_EQ(0u, stopped_conversations.count);
}

// Tests that stopping non-Glic tasks or `kGlic` tasks not created by a handler
// does not call `StopGeminiResponse()`, and that only the owning handler fires
// when multiple handlers observe the same `ActorService`.
TEST_F(GeminiActuationHandlerTest,
       StopGeminiResponse_UnownedAndNonGlicTasksDoNotStopResponse) {
  GeminiActuationHandler* handler = CreateHandler();
  // Kept alive until the end of the test to simulate a second window observing
  // the same `ActorService`.
  GeminiActuationHandler* other_handler = CreateHandler();
  NSMutableArray<NSString*>* stopped_conversations =
      RecordStopGeminiResponseCalls();

  // Stop a non-Glic task and an unowned `kGlic` task created directly on
  // `ActorService`.
  const actor::TaskSourceInfo unowned_sources[] = {
      actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kTest),
      actor::TaskSourceInfo(
          actor::TaskSourceInfo::Client::kGlic,
          actor::TaskSourceInfo::Conversation{
              actor::TaskSourceInfo::Conversation::Provider::kGemini,
              "unowned_conversation_id"}),
  };
  for (const actor::TaskSourceInfo& source_info : unowned_sources) {
    base::test::TestFuture<actor::ActorTaskId, bool> create_future;
    actor::ActorTaskId task_id = actor_service_->CreateTask(
        actor::ActorTaskOptions("Unowned task", source_info,
                                policy_checker_.GetWeakPtr()),
        create_future.GetCallback());
    ASSERT_TRUE(create_future.Get<1>());
    StopTaskAndWait(task_id, actor::ActorTaskStoppedReason::kStoppedByUser);
  }
  EXPECT_EQ(0u, stopped_conversations.count);

  // Stop a task owned by `handler` while `other_handler` is also observing.
  StopTaskAndWait(CreateTask(handler),
                  actor::ActorTaskStoppedReason::kStoppedByUser);
  EXPECT_NSEQ(@[ kTestConversationID ], stopped_conversations);
  [handler disconnect];
  [other_handler disconnect];
}

// Tests that externally completing an owned task (`kFinished`) does not call
// `StopGeminiResponse()`.
TEST_F(GeminiActuationHandlerTest,
       StopGeminiResponse_ExternalTaskCompleteDoesNotStopResponse) {
  GeminiActuationHandler* handler = CreateHandler();
  actor::ActorTaskId task_id = CreateTask(handler);
  NSMutableArray<NSString*>* stopped_conversations =
      RecordStopGeminiResponseCalls();

  StopTaskAndWait(task_id, actor::ActorTaskStoppedReason::kTaskComplete);

  EXPECT_EQ(0u, stopped_conversations.count);
  [handler disconnect];
}

// Tests that a failed task creation clears tracking and does not call
// `StopGeminiResponse()`.
TEST_F(GeminiActuationHandlerTest,
       StopGeminiResponse_FailedTaskCreationDoesNotStopResponse) {
  actor::FakeEnterprisePolicyChecker policy_checker(/*can_act_on_web=*/true);
  GeminiActuationHandler* handler =
      CreateHandlerWithPolicyChecker(&policy_checker);
  NSMutableArray<NSString*>* stopped_conversations =
      RecordStopGeminiResponseCalls();

  SendChatMessage(handler);
  GeminiCreateTaskRequest* create_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kTestConversationID];
  base::test::TestFuture<GeminiCreateTaskResponse*> create_future;
  [handler
      dispatchCreateTaskRequest:create_request
                completionBlock:GetCreateTaskCompletionBlock(create_future)];
  policy_checker.SetCanActOnWeb(false);

  GeminiCreateTaskResponse* response = create_future.Get();
  ASSERT_NE(nil, response);
  EXPECT_FALSE(response.success);
  actor::FlushCurrentSequence();
  EXPECT_EQ(0u, stopped_conversations.count);
}

// Fixture for testing how `GeminiActuationHandler` asks for the user's consent
// to let Gemini act on their behalf.
class GeminiActuationHandlerActorFRETest : public GeminiActuationHandlerTest {
 protected:
  void SetUp() override {
    GeminiActuationHandlerTest::SetUp();
    profile_->GetPrefs()->SetBoolean(prefs::kIOSGeminiActorConsent, false);
    mock_gemini_handler_ = OCMProtocolMock(@protocol(GeminiCommands));
    handler_ = CreateHandler();
    handler_.geminiHandler = mock_gemini_handler_;
    SendChatMessage(handler_);
  }

  void TearDown() override {
    [handler_ disconnect];
    handler_ = nil;
    GeminiActuationHandlerTest::TearDown();
  }

  // Returns a valid default create-task request for `kTestConversationID`.
  GeminiCreateTaskRequest* CreateDefaultTaskRequest() {
    return [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                           conversationID:kTestConversationID];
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
  // `captured_fre_completion_`.
  void ExpectFREAndCaptureCompletion() {
    void (^__strong* completion_ptr)(BOOL) = &captured_fre_completion_;
    OCMExpect([mock_gemini_handler_
                  startGeminiActorFirstRunWithCompletion:[OCMArg isNotNil]])
        .andDo(^(NSInvocation* invocation) {
          void (^__unsafe_unretained completion)(BOOL) = nil;
          [invocation getArgument:&completion atIndex:2];
          *completion_ptr = [completion copy];
        });
  }

  // Requests actor consent and verifies that the Actor FRE presentation is
  // pending without answering `future`.
  void DispatchPendingFRERequest(base::test::TestFuture<bool>& future) {
    ExpectFREAndCaptureCompletion();
    [handler_ geminiConfirmationCardViewProvider:nil
            didRequestActorConsentWithCompletion:base::CallbackToBlock(
                                                     future.GetCallback())];
    ASSERT_NE(nil, captured_fre_completion_);
    ASSERT_FALSE(future.IsReady());
  }

  // Expects `stopGeminiActorFirstRun` and invokes `captured_fre_completion_`
  // with NO, matching `SceneCoordinator` tearing down the FRE mediator.
  void ExpectStopFRE() {
    void (^__strong* completion_ptr)(BOOL) = &captured_fre_completion_;
    OCMExpect([mock_gemini_handler_ stopGeminiActorFirstRun])
        .andDo(^(NSInvocation* invocation) {
          void (^completion)(BOOL) = *completion_ptr;
          *completion_ptr = nil;
          if (completion) {
            completion(NO);
          }
        });
  }

  // Records that the user consented to Gemini acting on their behalf.
  void GrantActorConsent() {
    profile_->GetPrefs()->SetBoolean(prefs::kIOSGeminiActorConsent, true);
  }

  // Fails the test if the FRE command is invoked from now on.
  void RejectFRE() {
    OCMReject([mock_gemini_handler_
        startGeminiActorFirstRunWithCompletion:[OCMArg any]]);
  }

  // Tells `handler_` that a startable task plan is shown in `conversation_id`.
  void ShowTaskPlan(NSString* conversation_id = kTestConversationID) {
    [handler_ geminiConfirmationCardViewProvider:nil
                didShowTaskPlanForConversationID:conversation_id];
  }

  // Asks `handler_` for the user's consent and returns their answer, or
  // `std::nullopt` while they have not answered.
  std::optional<bool> RequestActorConsent() {
    __block std::optional<bool> answer;
    [handler_ geminiConfirmationCardViewProvider:nil
            didRequestActorConsentWithCompletion:^(BOOL granted) {
              answer = granted;
            }];
    return answer;
  }

  id mock_gemini_handler_ = nil;
  GeminiActuationHandler* handler_ = nil;
  void (^captured_fre_completion_)(BOOL) = nil;
};

// Fixture for testing `GeminiActuationHandler` with the Gemini Actor FRE forced
// for a user who already consented.
class GeminiActuationHandlerForcedActorFRETest
    : public GeminiActuationHandlerActorFRETest {
 protected:
  void SetUp() override {
    GeminiActuationHandlerActorFRETest::SetUp();
    GrantActorConsent();
  }

  base::test::ScopedFeatureList feature_list_{kForceGeminiActorFRE};
};

// Tests that `dispatchCreateTaskRequest:completionBlock:` refuses a task for a
// user who has not consented, without presenting the Gemini Actor FRE, and
// stops the response of the conversation.
TEST_F(GeminiActuationHandlerActorFRETest,
       WithoutConsentRefusesTaskAndStopsResponse) {
  NSMutableArray<NSString*>* stopped_conversations =
      RecordStopGeminiResponseCalls();
  RejectFRE();

  EXPECT_FALSE(DispatchCreateTaskRequest(handler_, CreateDefaultTaskRequest()));
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
  EXPECT_NSEQ(@[ kTestConversationID ], stopped_conversations);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a task requested without the user's consent is reported, and that
// one requested with it is not.
TEST_F(GeminiActuationHandlerActorFRETest, ReportsTaskRequestedWithoutConsent) {
  static int dump_count = 0;
  dump_count = 0;
  base::debug::ResetDumpWithoutCrashingThrottlingForTesting();
  base::debug::SetDumpWithoutCrashingFunction([] { ++dump_count; });
  base::ScopedClosureRunner reset_dump_function(base::BindOnce(
      [] { base::debug::SetDumpWithoutCrashingFunction(nullptr); }));

  EXPECT_FALSE(DispatchCreateTaskRequest(handler_, CreateDefaultTaskRequest()));
  EXPECT_EQ(1, dump_count);

  base::debug::ResetDumpWithoutCrashingThrottlingForTesting();
  GrantActorConsent();
  EXPECT_TRUE(DispatchCreateTaskRequest(handler_, CreateDefaultTaskRequest()));
  EXPECT_EQ(1, dump_count);
}

// Tests that answering a task plan in Gemini Live, which is not intercepted to
// ask for the user's consent first, does not let the task start without it.
TEST_F(GeminiActuationHandlerActorFRETest,
       LiveAnswerWithoutConsentRefusesTask) {
  NSMutableArray<NSString*>* stopped_conversations =
      RecordStopGeminiResponseCalls();
  RejectFRE();
  ShowTaskPlan();
  [handler_ didSendChatMessageWithInputType:gemini::InputType::kLivePrompt];

  EXPECT_FALSE(DispatchCreateTaskRequest(handler_, CreateDefaultTaskRequest()));
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
  EXPECT_NSEQ(@[ kTestConversationID ], stopped_conversations);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that `dispatchCreateTaskRequest:completionBlock:` creates a task
// without presenting the FRE when the user has already consented.
TEST_F(GeminiActuationHandlerActorFRETest, WithConsentCreatesTask) {
  GrantActorConsent();
  RejectFRE();

  EXPECT_TRUE(DispatchCreateTaskRequest(handler_, CreateDefaultTaskRequest()));
  EXPECT_NE(std::nullopt, actor_service_->GetActiveTaskState());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that forcing the Gemini Actor FRE does not present it when a task is
// requested for a user who already consented.
TEST_F(GeminiActuationHandlerForcedActorFRETest,
       ForcedFREIsNotPresentedWhenTaskIsRequested) {
  RejectFRE();

  EXPECT_TRUE(DispatchCreateTaskRequest(handler_, CreateDefaultTaskRequest()));
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that `dispatchCreateTaskRequest:completionBlock:` rejects task creation
// when `kIOSGeminiAutoBrowseSetting` is false.
TEST_F(GeminiActuationHandlerActorFRETest,
       AutoBrowseSettingDisabledRejectsCreateTask) {
  GrantActorConsent();
  profile_->GetPrefs()->SetBoolean(prefs::kIOSGeminiAutoBrowseSetting, false);

  EXPECT_FALSE(DispatchCreateTaskRequest(handler_, CreateDefaultTaskRequest()));
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
}

// Tests that disabling `kIOSGeminiAutoBrowseSetting` stops an active task.
TEST_F(GeminiActuationHandlerActorFRETest,
       DisablingAutoBrowseSettingStopsActiveTask) {
  GrantActorConsent();
  ASSERT_TRUE(DispatchCreateTaskRequest(handler_, CreateDefaultTaskRequest()));
  ASSERT_NE(std::nullopt, actor_service_->GetActiveTaskState());

  profile_->GetPrefs()->SetBoolean(prefs::kIOSGeminiAutoBrowseSetting, false);
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
}

// Tests that an SDK error with a nil conversation ID arriving while the Gemini
// Actor FRE is pending stops the FRE and answers with NO without creating a
// task.
TEST_F(GeminiActuationHandlerActorFRETest,
       ErrorWhileFREPendingStopsActorFirstRun) {
  base::test::TestFuture<bool> future;
  ASSERT_NO_FATAL_FAILURE(DispatchPendingFRERequest(future));

  ExpectStopFRE();
  [handler_ didReceiveErrorForConversationID:nil];

  EXPECT_FALSE(future.Get());
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that an SDK error with a non-empty conversation ID arriving while the
// Gemini Actor FRE is pending stops the FRE and answers with NO without
// creating a task.
TEST_F(GeminiActuationHandlerActorFRETest,
       ErrorWithConversationIDWhileFREPendingStopsActorFirstRun) {
  base::test::TestFuture<bool> future;
  ASSERT_NO_FATAL_FAILURE(DispatchPendingFRERequest(future));

  ExpectStopFRE();
  [handler_ didReceiveErrorForConversationID:kTestConversationID];

  EXPECT_FALSE(future.Get());
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that disconnecting while the Gemini Actor FRE is pending stops the FRE
// and answers with NO without creating a task or cancelling the plan.
TEST_F(GeminiActuationHandlerActorFRETest,
       DisconnectWhileFREPendingStopsActorFirstRun) {
  base::test::TestFuture<bool> future;
  ASSERT_NO_FATAL_FAILURE(DispatchPendingFRERequest(future));

  ExpectStopFRE();
  [handler_ disconnect];

  EXPECT_FALSE(future.Get());
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that starting a new chat while the Gemini Actor FRE is pending stops
// the FRE and answers with NO without creating a task.
TEST_F(GeminiActuationHandlerActorFRETest,
       NewChatWhileFREPendingStopsActorFirstRun) {
  base::test::TestFuture<bool> future;
  ASSERT_NO_FATAL_FAILURE(DispatchPendingFRERequest(future));

  ExpectStopFRE();
  [handler_ didStartNewChat];

  EXPECT_FALSE(future.Get());
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that asking for consent from the card grants consent right away,
// without presenting the Gemini Actor FRE, to a user who already consented.
TEST_F(GeminiActuationHandlerActorFRETest,
       RequestActorConsentSkipsFREWhenConsented) {
  GrantActorConsent();
  RejectFRE();

  EXPECT_EQ(std::make_optional(true), RequestActorConsent());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that asking for consent from the card presents the Gemini Actor FRE
// to a user who has not consented, and reports their answer.
TEST_F(GeminiActuationHandlerActorFRETest,
       RequestActorConsentPresentsFREAndReportsAnswer) {
  ExpectFREAndReply(/*accepted=*/true);
  EXPECT_EQ(std::make_optional(true), RequestActorConsent());

  ExpectFREAndReply(/*accepted=*/false);
  EXPECT_EQ(std::make_optional(false), RequestActorConsent());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that asking for consent from the card presents the forced Gemini
// Actor FRE to a user who already consented.
TEST_F(GeminiActuationHandlerForcedActorFRETest,
       RequestActorConsentPresentsForcedFRE) {
  ExpectFREAndReply(/*accepted=*/false);

  EXPECT_EQ(std::make_optional(false), RequestActorConsent());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that asking for consent from the card denies consent when the
// Gemini Actor FRE cannot be presented, for lack of a `geminiHandler`.
TEST_F(GeminiActuationHandlerActorFRETest,
       RequestActorConsentFailsWithoutGeminiHandler) {
  handler_.geminiHandler = nil;

  EXPECT_EQ(std::make_optional(false), RequestActorConsent());
}

// Tests that granting consent does not cancel the task plan, and that the user
// is not asked again before the message starting its task.
TEST_F(GeminiActuationHandlerActorFRETest, GrantingConsentKeepsTaskPlan) {
  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/true);

  EXPECT_EQ(std::make_optional(true), RequestActorConsent());
  actor::FlushCurrentSequence();

  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_FALSE(SendChatMessage(handler_).shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that declining consent cancels the task plan in the conversation, and
// that the user is not asked again before the cancellation is sent.
TEST_F(GeminiActuationHandlerActorFRETest, DecliningConsentCancelsTaskPlan) {
  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/false);

  EXPECT_EQ(std::make_optional(false), RequestActorConsent());
  actor::FlushCurrentSequence();

  EXPECT_NSEQ(kTestCancelMessage,
              ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_EQ(std::make_optional(gemini::InputType::kText),
            ios::provider::GetLastUpdatePromptActionInputType());
  EXPECT_TRUE(ios::provider::GetLastUpdatePromptActionShouldAutoSubmit());
  RejectFRE();
  EXPECT_FALSE(SendChatMessage(handler_, kTestCancelMessage).shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that the cancellation of a declined task plan is not sent once the user
// is being asked for their consent again.
TEST_F(GeminiActuationHandlerActorFRETest,
       DropsUnsentCancellationWhenAskingAgain) {
  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/false);
  ASSERT_EQ(std::make_optional(false), RequestActorConsent());

  ExpectFREAndCaptureCompletion();
  ASSERT_EQ(std::nullopt, RequestActorConsent());
  actor::FlushCurrentSequence();

  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that once the cancellation of a declined task plan is sent, messages
// are sent without asking for consent until another plan is shown.
TEST_F(GeminiActuationHandlerActorFRETest,
       AsksAgainForNextTaskPlanAfterDeclining) {
  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/false);
  ASSERT_TRUE(SendChatMessage(handler_).shouldConsume);
  ASSERT_FALSE(SendChatMessage(handler_, kTestCancelMessage).shouldConsume);
  EXPECT_FALSE(SendChatMessage(handler_).shouldConsume);

  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/false);
  EXPECT_TRUE(SendChatMessage(handler_).shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that the user can cancel a task plan by typing it, without being asked
// for their consent.
TEST_F(GeminiActuationHandlerActorFRETest,
       SendsTypedCancellationWithoutAskingForConsent) {
  ShowTaskPlan();
  RejectFRE();

  EXPECT_FALSE(SendChatMessage(handler_, @"cancel").shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that an SDK error dismissing the Gemini Actor FRE neither cancels the
// task plan nor sends the message it was presented for, and that the user is
// asked again before their next message.
TEST_F(GeminiActuationHandlerActorFRETest,
       AsksAgainAfterErrorDismissesFREPresentedBeforeMessage) {
  ShowTaskPlan();
  ExpectFREAndCaptureCompletion();
  ASSERT_TRUE(SendChatMessage(handler_).shouldConsume);

  ExpectStopFRE();
  [handler_ didReceiveErrorForConversationID:kTestConversationID];
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());

  ExpectFREAndReply(/*accepted=*/true);
  EXPECT_TRUE(SendChatMessage(handler_).shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that messages are sent without asking for consent as long as no task
// plan was shown.
TEST_F(GeminiActuationHandlerActorFRETest, SendsMessageBeforeAnyTaskPlan) {
  RejectFRE();

  EXPECT_FALSE(SendChatMessage(handler_).shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that once a task plan is shown to a user who has not consented, their
// next message is consumed while the Gemini Actor FRE is presented, then sent
// again once they answer, and that they are not asked for the next messages.
TEST_F(GeminiActuationHandlerActorFRETest,
       AsksForConsentBeforeMessageFollowingTaskPlan) {
  ShowTaskPlan();
  ExpectFREAndCaptureCompletion();

  EXPECT_TRUE(SendChatMessage(handler_).shouldConsume);
  ASSERT_NE(nil, captured_fre_completion_);
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());

  captured_fre_completion_(YES);
  actor::FlushCurrentSequence();

  EXPECT_NSEQ(kTestChatMessage,
              ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_EQ(std::make_optional(gemini::InputType::kText),
            ios::provider::GetLastUpdatePromptActionInputType());
  EXPECT_TRUE(ios::provider::GetLastUpdatePromptActionShouldAutoSubmit());
  RejectFRE();
  EXPECT_FALSE(SendChatMessage(handler_).shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that declining consent before a message cancels the task plan instead
// of sending that message.
TEST_F(GeminiActuationHandlerActorFRETest,
       DecliningBeforeMessageCancelsTaskPlanInstead) {
  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/false);

  EXPECT_TRUE(SendChatMessage(handler_).shouldConsume);
  actor::FlushCurrentSequence();

  EXPECT_NSEQ(kTestCancelMessage,
              ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a user who already consented is not asked before the message
// following a task plan.
TEST_F(GeminiActuationHandlerActorFRETest,
       DoesNotAskBeforeMessageWhenConsented) {
  GrantActorConsent();
  RejectFRE();

  ShowTaskPlan();

  EXPECT_FALSE(SendChatMessage(handler_).shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that starting a new chat drops the task plan of the previous
// conversation, so that the user is not asked before their next message.
TEST_F(GeminiActuationHandlerActorFRETest, NewChatForgetsShownTaskPlan) {
  ShowTaskPlan();
  RejectFRE();

  [handler_ didStartNewChat];

  EXPECT_FALSE(SendChatMessage(handler_).shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that forcing the Gemini Actor FRE still asks before the message
// following a task plan for a user who already consented, and does not loop on
// the resent message once they accept.
TEST_F(GeminiActuationHandlerForcedActorFRETest,
       AsksForConsentBeforeMessageFollowingTaskPlanWhenFREForced) {
  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/true);

  EXPECT_TRUE(SendChatMessage(handler_).shouldConsume);
  actor::FlushCurrentSequence();

  EXPECT_NSEQ(kTestChatMessage,
              ios::provider::GetLastUpdatePromptActionPrompt());
  RejectFRE();
  EXPECT_FALSE(SendChatMessage(handler_).shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a forced Gemini Actor FRE is presented once per task plan, whether
// the user declines or accepts, and that accepting it lets the task start.
TEST_F(GeminiActuationHandlerForcedActorFRETest,
       AsksOncePerTaskPlanWhenFREForced) {
  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/false);
  EXPECT_TRUE(SendChatMessage(handler_).shouldConsume);
  EXPECT_FALSE(SendChatMessage(handler_, kTestCancelMessage).shouldConsume);
  EXPECT_FALSE(SendChatMessage(handler_).shouldConsume);

  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/true);
  EXPECT_TRUE(SendChatMessage(handler_).shouldConsume);
  EXPECT_FALSE(SendChatMessage(handler_).shouldConsume);
  EXPECT_TRUE(DispatchCreateTaskRequest(handler_, CreateDefaultTaskRequest()));
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that declining a forced Gemini Actor FRE makes
// `dispatchCreateTaskRequest:completionBlock:` refuse the task and stop the
// response even when `kIOSGeminiActorConsent` is already true.
TEST_F(GeminiActuationHandlerForcedActorFRETest,
       RefusesTaskAndStopsResponseAfterDecliningForcedFRE) {
  NSMutableArray<NSString*>* stopped_conversations =
      RecordStopGeminiResponseCalls();

  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/false);
  ASSERT_EQ(std::make_optional(false), RequestActorConsent());

  EXPECT_FALSE(DispatchCreateTaskRequest(handler_, CreateDefaultTaskRequest()));
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
  EXPECT_NSEQ(@[ kTestConversationID ], stopped_conversations);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that messages pass through once consent is granted, even if the pending
// FRE request was abandoned before completing.
TEST_F(GeminiActuationHandlerActorFRETest,
       PassesMessageThroughWhenConsentGrantedBeforeNextMessage) {
  ShowTaskPlan();
  ExpectFREAndCaptureCompletion();
  ASSERT_TRUE(SendChatMessage(handler_).shouldConsume);

  GrantActorConsent();
  ExpectStopFRE();
  [handler_ didReceiveErrorForConversationID:kTestConversationID];
  RejectFRE();

  EXPECT_FALSE(SendChatMessage(handler_).shouldConsume);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a pending task plan only gates messages and forced-FRE tasks in
// the conversation that showed it.
TEST_F(GeminiActuationHandlerForcedActorFRETest,
       ScopesShownTaskPlanToConversation) {
  ShowTaskPlan(kTestConversationID);
  ExpectFREAndCaptureCompletion();

  EXPECT_FALSE(SendChatMessage(handler_, kTestChatMessage, kOtherConversationID)
                   .shouldConsume);
  EXPECT_FALSE(
      SendChatMessage(handler_, kTestCancelMessage, kOtherConversationID)
          .shouldConsume);
  GeminiCreateTaskRequest* other_request =
      [[GeminiCreateTaskRequest alloc] initWithTitle:kTestTaskTitle
                                      conversationID:kOtherConversationID];
  EXPECT_TRUE(DispatchCreateTaskRequest(handler_, other_request));
  EXPECT_EQ(nil, captured_fre_completion_);

  EXPECT_TRUE(SendChatMessage(handler_).shouldConsume);
  EXPECT_NE(nil, captured_fre_completion_);
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a stale FRE completion arriving after `didStartNewChat` sends
// nothing in the new chat.
TEST_F(GeminiActuationHandlerActorFRETest,
       IgnoresStaleFRECompletionAfterNewChat) {
  ShowTaskPlan();
  ExpectFREAndCaptureCompletion();
  ASSERT_TRUE(SendChatMessage(handler_).shouldConsume);
  ASSERT_NE(nil, captured_fre_completion_);

  [handler_ didStartNewChat];

  captured_fre_completion_(NO);
  actor::FlushCurrentSequence();

  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that no task is created for a user who has consented when the policy
// checker disallows actuation.
TEST_F(GeminiActuationHandlerActorFRETest,
       BlockedByPolicyCheckerRefusesTaskDespiteConsent) {
  GrantActorConsent();
  actor::FakeEnterprisePolicyChecker disabled_checker(/*can_act_on_web=*/false);
  GeminiActuationHandler* handler =
      CreateHandlerWithPolicyChecker(&disabled_checker);
  SendChatMessage(handler);

  EXPECT_FALSE(DispatchCreateTaskRequest(handler, CreateDefaultTaskRequest()));
  EXPECT_EQ(std::nullopt, actor_service_->GetActiveTaskState());
}

// Tests that a stale FRE completion arriving after `disconnect` reports `NO`.
TEST_F(GeminiActuationHandlerActorFRETest,
       IgnoresStaleFRECompletionAfterDisconnect) {
  base::test::TestFuture<bool> future;
  ASSERT_NO_FATAL_FAILURE(DispatchPendingFRERequest(future));

  [handler_ disconnect];
  captured_fre_completion_(YES);

  EXPECT_FALSE(future.Get());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a queued message resend is cancelled if `didStartNewChat` or
// `disconnect` runs before the posted task executes.
TEST_F(GeminiActuationHandlerActorFRETest,
       CancelsQueuedResendOnNewChatAndDisconnect) {
  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/true);
  ASSERT_TRUE(SendChatMessage(handler_).shouldConsume);
  [handler_ didStartNewChat];
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());

  ShowTaskPlan();
  ExpectFREAndReply(/*accepted=*/true);
  ASSERT_TRUE(SendChatMessage(handler_).shouldConsume);
  [handler_ disconnect];
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that a second message arriving while the FRE is presented takes over
// from the first one, which is not mistaken for the user declining.
TEST_F(GeminiActuationHandlerActorFRETest,
       SecondMessageWhileFREPendingReplacesFirst) {
  ShowTaskPlan();
  ExpectFREAndCaptureCompletion();
  ASSERT_TRUE(SendChatMessage(handler_, @"Foo").shouldConsume);
  void (^first_completion)(BOOL) = captured_fre_completion_;
  ASSERT_NE(nil, first_completion);

  ExpectFREAndCaptureCompletion();
  EXPECT_TRUE(SendChatMessage(handler_, @"Bar").shouldConsume);
  first_completion(NO);
  actor::FlushCurrentSequence();
  EXPECT_EQ(nil, ios::provider::GetLastUpdatePromptActionPrompt());

  captured_fre_completion_(YES);
  actor::FlushCurrentSequence();
  EXPECT_NSEQ(@"Bar", ios::provider::GetLastUpdatePromptActionPrompt());
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Tests that pending sensitive sites are consumed fail-closed when
// `dispatchCreateTaskRequest:completionBlock:` refuses a task for lack of
// consent, so a subsequent consented task receives empty sites.
TEST_F(GeminiActuationHandlerActorFRETest,
       SensitiveSitesConsumedWhenCreateTaskRefusedWithoutConsent) {
  [handler_ didConfirmTaskCardForConversationID:kTestConversationID
                                 sensitiveSites:@[ @"bofa.com" ]];
  [handler_ didSendChatMessageWithInputType:gemini::InputType::
                                                kActuationConfirmationCard];
  RejectFRE();
  EXPECT_FALSE(DispatchCreateTaskRequest(handler_, CreateDefaultTaskRequest()));

  GrantActorConsent();
  EXPECT_EQ(
      std::make_optional(std::vector<actor::HostSuffix>{}),
      DispatchCreateTaskAndGetSensitiveSites(handler_, kTestConversationID));
  EXPECT_OCMOCK_VERIFY(mock_gemini_handler_);
}

// Parses a valid host suffix for test expectations.
actor::HostSuffix MakeHostSuffix(std::string_view raw_host) {
  std::optional<actor::HostSuffix> suffix = actor::HostSuffix::Parse(raw_host);
  CHECK(suffix.has_value()) << raw_host;
  return std::move(*suffix);
}

// Fixture verifying pre-approved sensitive sites piped from confirmation card
// taps through `GeminiActuationHandler` to the created `ActorTask`.
class GeminiActuationHandlerSensitiveSitesTest
    : public GeminiActuationHandlerTest {
 protected:
  using SiteList = std::vector<actor::HostSuffix>;

  void SetUp() override {
    GeminiActuationHandlerTest::SetUp();
    handler_ = CreateHandler();
  }

  void TearDown() override {
    [handler_ disconnect];
    handler_ = nil;
    GeminiActuationHandlerTest::TearDown();
  }

  // Confirms a Start Task card with `sites` for `kTestConversationID`.
  void ConfirmCard(NSArray<NSString*>* sites) {
    [handler_ didConfirmTaskCardForConversationID:kTestConversationID
                                   sensitiveSites:sites];
  }

  // Sends a chat message with `input_type` and dispatches `CreateTask` for
  // `conversation_id`, returning the created task's
  // `preapproved_sensitive_sites` (or `std::nullopt` on failure).
  std::optional<SiteList> CreateTaskAndGetSensitiveSites(
      NSString* conversation_id,
      gemini::InputType input_type) {
    SendChatMessage(handler_);
    [handler_ didSendChatMessageWithInputType:input_type];
    return DispatchCreateTaskAndGetSensitiveSites(conversation_id);
  }

  // Dispatches `CreateTask` for `conversation_id` without notifying
  // `didSendChatMessageWithInputType:`, returning the created task's
  // `preapproved_sensitive_sites` (or `std::nullopt` on failure).
  std::optional<SiteList> DispatchCreateTaskAndGetSensitiveSites(
      NSString* conversation_id) {
    return GeminiActuationHandlerTest::DispatchCreateTaskAndGetSensitiveSites(
        handler_, conversation_id);
  }

  GeminiActuationHandler* handler_ = nil;
};

// Tests that confirming a Start Task card and sending its confirmation prompt
// (`kActuationConfirmationCard`) pipes non-empty pre-approved sensitive sites
// onto the created `ActorTask` once, including when replacing an active task
// for the same conversation.
TEST_F(GeminiActuationHandlerSensitiveSitesTest,
       ConfirmCardPipesSensitiveSitesToCreatedTaskOnce) {
  ConfirmCard(@[ @"chase.com", @"", @"co.uk", @"myaccount.google.com" ]);
  EXPECT_EQ(
      (SiteList{MakeHostSuffix("chase.com"),
                MakeHostSuffix("myaccount.google.com")}),
      CreateTaskAndGetSensitiveSites(
          kTestConversationID, gemini::InputType::kActuationConfirmationCard));
  EXPECT_EQ(SiteList{}, CreateTaskAndGetSensitiveSites(
                            kTestConversationID,
                            gemini::InputType::kActuationConfirmationCard));

  ConfirmCard(@[ @"bofa.com" ]);
  EXPECT_EQ(
      (SiteList{MakeHostSuffix("bofa.com")}),
      CreateTaskAndGetSensitiveSites(
          kTestConversationID, gemini::InputType::kActuationConfirmationCard));
}

// Tests that pre-approved sensitive sites require an explicit card tap, a
// single `kActuationConfirmationCard` send, and a matching conversation ID.
TEST_F(GeminiActuationHandlerSensitiveSitesTest,
       SensitiveSitesRequireConfirmationCardSendAndMatchingConversation) {
  // Sending without tapping a card fails closed.
  EXPECT_EQ(SiteList{}, CreateTaskAndGetSensitiveSites(
                            kTestConversationID,
                            gemini::InputType::kActuationConfirmationCard));

  // Empty-only site arrays fail closed.
  ConfirmCard(@[ @"" ]);
  EXPECT_EQ(SiteList{}, CreateTaskAndGetSensitiveSites(
                            kTestConversationID,
                            gemini::InputType::kActuationConfirmationCard));

  // Dropped auto-submit (no send notification after tap) fails closed.
  ConfirmCard(@[ @"chase.com" ]);
  SendChatMessage(handler_);
  EXPECT_EQ(SiteList{},
            DispatchCreateTaskAndGetSensitiveSites(kTestConversationID));

  // Typed or edited text (`kText`) after a card tap fails closed.
  ConfirmCard(@[ @"chase.com" ]);
  EXPECT_EQ(SiteList{}, CreateTaskAndGetSensitiveSites(
                            kTestConversationID, gemini::InputType::kText));

  // Non-confirmation `kSuggestedReply` send after a card tap fails closed.
  ConfirmCard(@[ @"chase.com" ]);
  EXPECT_EQ(SiteList{},
            CreateTaskAndGetSensitiveSites(kTestConversationID,
                                           gemini::InputType::kSuggestedReply));

  // A follow-up `kText` or `kActuationConfirmationCard` send after an
  // unconsumed confirmation clears pending sites.
  ConfirmCard(@[ @"chase.com" ]);
  [handler_ didSendChatMessageWithInputType:gemini::InputType::
                                                kActuationConfirmationCard];
  EXPECT_EQ(SiteList{}, CreateTaskAndGetSensitiveSites(
                            kTestConversationID, gemini::InputType::kText));

  ConfirmCard(@[ @"chase.com" ]);
  [handler_ didSendChatMessageWithInputType:gemini::InputType::
                                                kActuationConfirmationCard];
  EXPECT_EQ(SiteList{}, CreateTaskAndGetSensitiveSites(
                            kTestConversationID,
                            gemini::InputType::kActuationConfirmationCard));

  // Live voice prompt clears pending sites fail-closed.
  ConfirmCard(@[ @"chase.com" ]);
  [handler_ didSendChatMessageWithInputType:gemini::InputType::kLivePrompt];
  EXPECT_EQ(SiteList{}, CreateTaskAndGetSensitiveSites(
                            kTestConversationID,
                            gemini::InputType::kActuationConfirmationCard));

  // Mismatched conversation ID on `CreateTask` fails closed and consumes.
  // Use a second tab for `kOtherConversationID` so `CreateTask` succeeds rather
  // than being rejected for colliding on tab 0 with `kTestConversationID`'s
  // task.
  InsertOtherWebState(/*activate=*/true);
  ConfirmCard(@[ @"chase.com" ]);
  EXPECT_EQ(SiteList{}, CreateTaskAndGetSensitiveSites(
                            kOtherConversationID,
                            gemini::InputType::kActuationConfirmationCard));
  browser_->GetWebStateList()->ActivateWebStateAt(0);
  EXPECT_EQ(SiteList{}, CreateTaskAndGetSensitiveSites(
                            kTestConversationID,
                            gemini::InputType::kActuationConfirmationCard));
}

// Tests that confirming a card without sensitive sites, starting a new chat,
// failing `CreateTask`, or invalidating a turn clears unconsumed sensitive
// sites fail-closed.
TEST_F(GeminiActuationHandlerSensitiveSitesTest,
       LifecycleInvalidationClearsPendingSensitiveSites) {
  ConfirmCard(@[ @"chase.com" ]);
  ConfirmCard(@[]);
  EXPECT_EQ(SiteList{}, CreateTaskAndGetSensitiveSites(
                            kTestConversationID,
                            gemini::InputType::kActuationConfirmationCard));

  ConfirmCard(@[ @"chase.com" ]);
  [handler_ didSendChatMessageWithInputType:gemini::InputType::
                                                kActuationConfirmationCard];
  [handler_ didStartNewChat];
  EXPECT_EQ(SiteList{}, CreateTaskAndGetSensitiveSites(
                            kTestConversationID,
                            gemini::InputType::kActuationConfirmationCard));

  // Turn invalidation before send clears pending sites.
  ConfirmCard(@[ @"chase.com" ]);
  [handler_ didInvalidatePendingTurn];
  EXPECT_EQ(SiteList{}, CreateTaskAndGetSensitiveSites(
                            kTestConversationID,
                            gemini::InputType::kActuationConfirmationCard));

  // Turn invalidation after send (e.g. expired card conversational reply)
  // clears pending sites without stopping an active task.
  ASSERT_TRUE(actor_service_->GetActiveTaskState().has_value());
  ConfirmCard(@[ @"chase.com" ]);
  [handler_ didSendChatMessageWithInputType:gemini::InputType::
                                                kActuationConfirmationCard];
  [handler_ didInvalidatePendingTurn];
  EXPECT_TRUE(actor_service_->GetActiveTaskState().has_value());
  EXPECT_EQ(SiteList{}, CreateTaskAndGetSensitiveSites(
                            kTestConversationID,
                            gemini::InputType::kActuationConfirmationCard));

  // A failing `CreateTask` (invalid/empty conversation ID) consumes pending
  // sites so they cannot leak into a subsequent valid `CreateTask`.
  ConfirmCard(@[ @"chase.com" ]);
  SendChatMessage(handler_);
  [handler_ didSendChatMessageWithInputType:gemini::InputType::
                                                kActuationConfirmationCard];
  EXPECT_EQ(std::nullopt, DispatchCreateTaskAndGetSensitiveSites(@""));
  EXPECT_EQ(SiteList{},
            DispatchCreateTaskAndGetSensitiveSites(kTestConversationID));

  // SDK errors before or after send clear pending sites fail-closed.
  ConfirmCard(@[ @"chase.com" ]);
  [handler_ didReceiveErrorForConversationID:kTestConversationID];
  EXPECT_EQ(SiteList{}, CreateTaskAndGetSensitiveSites(
                            kTestConversationID,
                            gemini::InputType::kActuationConfirmationCard));

  ConfirmCard(@[ @"chase.com" ]);
  SendChatMessage(handler_);
  [handler_ didSendChatMessageWithInputType:gemini::InputType::
                                                kActuationConfirmationCard];
  [handler_ didReceiveErrorForConversationID:nil];
  EXPECT_EQ(SiteList{},
            DispatchCreateTaskAndGetSensitiveSites(kTestConversationID));
}

}  // namespace
