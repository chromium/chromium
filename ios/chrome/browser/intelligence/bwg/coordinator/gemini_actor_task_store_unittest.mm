// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_actor_task_store.h"

#import <memory>
#import <optional>
#import <utility>
#import <vector>

#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "base/types/expected.h"
#import "components/actor/core/task_source_info.h"
#import "components/autofill/core/browser/integrators/actor/actor_form_filling_types.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/password_manager/core/browser/actor_login/actor_login_types.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service_factory.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_options.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_form_suggestion.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_form_suggestion_favicon_data_source.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_constants.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data_builders.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_test_utils.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_intervention.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/ui/intelligence_header_item.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

@interface GeminiActorTaskStore (Testing) <GeminiInterventionDelegate>
- (void)setPendingIntervention:(GeminiIntervention*)intervention;
@end

// Minimal intervention subclass for testing the store's delegate contract
// without appending an entry on start.
@interface TestGeminiIntervention : GeminiIntervention
@end

@implementation TestGeminiIntervention

- (ActuationInterventionData*)data {
  return [ActuationInterventionData inputItem];
}

@end

// Records the states published by an `ActorTaskDataSource`.
@interface FakeTaskDataSourceObserver : NSObject <ActorTaskDataSourceObserver>
// Latest published state.
@property(nonatomic, strong, readonly) ActuationWorklogState* state;
// Number of published states, including the one sent on attach.
@property(nonatomic, assign, readonly) NSUInteger updateCount;
// Items of the entries of `state`.
@property(nonatomic, readonly) NSArray<ActuationWorklogItem*>* items;
// Shortcuts to the intervention and suggestions of `state`.
@property(nonatomic, readonly) ActuationInterventionData* intervention;
@property(nonatomic, readonly) NSArray<ActorFormSuggestion*>* suggestions;
@property(nonatomic, readonly) NSInteger selectedSuggestionIndex;
@property(nonatomic, readonly) ActuationWorklogItem* suggestionsItem;
@end

@implementation FakeTaskDataSourceObserver

- (void)taskDataSource:(id<ActorTaskDataSource>)dataSource
        didUpdateState:(ActuationWorklogState*)state {
  _updateCount++;
  _state = state;
}

- (NSArray<ActuationWorklogItem*>*)items {
  return [_state.entries valueForKey:@"item"];
}

- (ActuationInterventionData*)intervention {
  return _state.intervention;
}

- (NSArray<ActorFormSuggestion*>*)suggestions {
  return _state.suggestions;
}

- (NSInteger)selectedSuggestionIndex {
  return _state.selectedSuggestionIndex;
}

- (ActuationWorklogItem*)suggestionsItem {
  return _state.suggestionsEntry.item;
}

@end

// Records the state of the task it observes, as reported by the posted task
// updates.
@interface FakeGeminiTaskStateObserver : NSObject <ActorTaskUpdatesObserver>
@property(nonatomic, assign) actor::ActorTaskState state;
@end

@implementation FakeGeminiTaskStateObserver

- (void)
    didRegisterAsObserverForTaskID:(actor::ActorTaskId)taskID
                         taskTitle:(NSString*)taskTitle
                        taskUpdate:(NSString*)taskUpdate
                      currentState:(actor::ActorTaskState)state
                         webStates:
                             (const std::vector<base::WeakPtr<web::WebState>>&)
                                 webStates {
  _state = state;
}

- (void)actorTaskWithID:(actor::ActorTaskId)taskID
         didChangeState:(actor::ActorTaskState)newState
              fromState:(actor::ActorTaskState)oldState {
  _state = newState;
}

@end

// Counts the user takeovers reported by the store.
@interface FakeGeminiActorTaskStoreDelegate
    : NSObject <GeminiActorTaskStoreDelegate>
@property(nonatomic, assign) NSInteger takeoverStartCount;
@end

@implementation FakeGeminiActorTaskStoreDelegate

- (void)actorTaskStoreDidStartUserTakeover:(GeminiActorTaskStore*)store {
  ++_takeoverStartCount;
}

@end

// Fake favicon data source for `ActorFormSuggestion` in store tests.
@interface FakeStoreFaviconDataSource
    : NSObject <ActorFormSuggestionFaviconDataSource>
@property(nonatomic, strong) UIImage* icon;
@property(nonatomic, assign, getter=isSynchronous) BOOL synchronous;

// Invokes the pending completion handler with `icon`.
- (void)completeLoad;
@end

@implementation FakeStoreFaviconDataSource {
  ActorFormSuggestionFaviconCompletion _completion;
}

- (void)completeLoad {
  if (_completion) {
    _completion(_icon);
  }
}

- (BOOL)actorFormSuggestion:(ActorFormSuggestion*)suggestion
    loadFaviconWithCompletion:(ActorFormSuggestionFaviconCompletion)completion {
  if (self.isSynchronous) {
    completion(_icon);
    return YES;
  }
  _completion = [completion copy];
  return YES;
}

@end

namespace {

using enum actor::ActorTaskState;
using enum actor::ToolType;

// Title of the tasks created by the tests.
constexpr char kTaskTitle[] = "Task Title";
constexpr char kConfirmationMessage[] = "Please confirm";
constexpr char kClarificationMessage[] = "Which size?";
constexpr char kTakeoverMessage[] = "Enter payment details";

// Returns the provenance attributed to tasks created by these tests.
actor::TaskSourceInfo TestSource() {
  return actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kTest);
}

// Creates an ActorFormSuggestion with password credentials for testing.
ActorFormSuggestion* CreateCredentialSuggestion(
    const std::u16string& username = u"user@example.com",
    const std::u16string& display_origin = u"example.com",
    actor_login::CredentialType type = actor_login::CredentialType::kPassword) {
  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(1);
  cred.type = type;
  cred.username = username;
  cred.display_origin = display_origin;
  return [[ActorFormSuggestion alloc] initWithCredential:cred];
}

// Creates an ActorFormSuggestion with autofill data for testing.
ActorFormSuggestion* CreateAutofillSuggestion(
    const std::string& title,
    const std::string& details,
    autofill::ActorFormFillingRequestedData data_type) {
  autofill::ActorSuggestion suggestion;
  suggestion.id = autofill::ActorSuggestionId(1);
  suggestion.title = title;
  suggestion.details = details;
  return [[ActorFormSuggestion alloc] initWithActorSuggestion:suggestion
                                                     dataType:data_type];
}

// Returns a no-op suggestion selection callback.
ActorSuggestionSelectionCallback DoNothingSuggestionCallback() {
  return ^(actor::InterventionDelegateResult<actor::SuggestionSelection>) {
  };
}

// Expects `item` to show that the user responded with `response`.
void ExpectUserResponseItem(ActuationWorklogItem* item, NSString* response) {
  EXPECT_EQ(item.style, ActuationWorklogItemStyle::kLabeled);
  EXPECT_NSEQ(item.title, l10n_util::GetNSString(
                              IDS_IOS_ACTOR_WORKLOG_USER_RESPONDED_TITLE));
  EXPECT_NSEQ(item.subtitle,
              l10n_util::GetNSStringF(IDS_IOS_ACTOR_WORKLOG_USER_RESPONSE,
                                      base::SysNSStringToUTF16(response)));
}

// Returns whether `intervention` is the row resuming or ending the task paused
// by the user.
bool IsTaskPausedIntervention(ActuationInterventionData* intervention) {
  return intervention.type == ActuationInterventionType::kRow &&
         intervention.actions.count == 2 &&
         intervention.actions[0].identifier ==
             InterventionActionIdentifier::kContinue &&
         intervention.actions[1].identifier ==
             InterventionActionIdentifier::kEndTask;
}

class GeminiActorTaskStoreTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    scoped_feature_list_.InitAndEnableFeature(kActorTools);
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(actor::ActorServiceFactory::GetInstance(),
                              actor::ActorServiceFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();
    actor_service_ = actor::ActorServiceFactory::GetForProfile(profile_.get());
    ASSERT_TRUE(actor_service_);
    task_id_ = CreateTask();
    store_ = [[GeminiActorTaskStore alloc] initWithTaskID:task_id_
                                             actorService:actor_service_];
    observer_ = [[FakeTaskDataSourceObserver alloc] init];
  }

  void TearDown() override {
    [store_ disconnect];
    store_ = nil;
    actor_service_ = nullptr;
    PlatformTest::TearDown();
  }

  actor::ActorTaskId CreateTask() {
    return actor_service_->CreateTask(actor::ActorTaskOptions(
        kTaskTitle, TestSource(), policy_checker_.GetWeakPtr()));
  }

  // Adds `observer_` and delivers the registration posted by the task.
  void AttachAndRegister() {
    [store_ addObserver:observer_];
    actor::FlushCurrentSequence();
  }

  void ExecuteTool(actor::ToolType tool_type, NSString* update) {
    [store_ actorTaskWithID:task_id_
            willExecuteTool:tool_type
                 taskUpdate:update
                 onWebState:base::WeakPtr<web::WebState>()];
  }

  // Returns an observer registered for the updates of `task_id`. Updates,
  // including the registration itself, are posted.
  FakeGeminiTaskStateObserver* ObserveTaskState(actor::ActorTaskId task_id) {
    FakeGeminiTaskStateObserver* observer =
        [[FakeGeminiTaskStateObserver alloc] init];
    actor_service_->AddTaskUpdatesObserver(task_id, observer);
    return observer;
  }

  // Interrupts `task_id` for user confirmation and returns its result, or
  // `std::nullopt` while it awaits the user's answer.
  std::optional<actor::InterventionResult<actor::InterruptTaskResult>>
  RequestConfirmation(actor::ActorTaskId task_id) {
    actor::ConfirmationInterrupt confirmation{.message = kConfirmationMessage};
    base::test::TestFuture<
        actor::InterventionResult<actor::InterruptTaskResult>>
        result;
    actor_service_->InterruptTask(task_id, std::move(confirmation),
                                  result.GetCallback());
    // Run the interrupt and deliver its updates.
    actor::FlushCurrentSequence();
    if (!result.IsReady()) {
      return std::nullopt;
    }
    return result.Take();
  }

  // Returns the header content of the latest published state for `mode`.
  ActuationHeaderContent* HeaderContent(ActuationWorklogDisplayMode mode) {
    return [observer_.state.headerContent contentForDisplayMode:mode];
  }

  // Returns the identifier of the header's primary item in the latest state.
  NSString* HeaderPrimaryItemIdentifier() {
    return HeaderContent(ActuationWorklogDisplayModeCompact)
        .primaryItem.identifier;
  }

  // Interrupts `task_id` for clarification, replying to `result`, and delivers
  // its updates.
  void InterruptForClarification(
      actor::ActorTaskId task_id,
      base::test::TestFuture<
          actor::InterventionResult<actor::InterruptTaskResult>>& result) {
    actor_service_->InterruptTask(
        task_id,
        actor::ClarificationInterrupt{.message = kClarificationMessage},
        result.GetCallback());
    actor::FlushCurrentSequence();
  }

  // Interrupts `task_id` for clarification like `InterruptForClarification`,
  // then taps "Answer" to reveal the input.
  void RequestClarification(
      actor::ActorTaskId task_id,
      base::test::TestFuture<
          actor::InterventionResult<actor::InterruptTaskResult>>& result) {
    InterruptForClarification(task_id, result);
    [store_ resolveInterventionWithAction:observer_.intervention.actions
                                              .firstObject];
  }

  // Interrupts `task_id` for user takeover, replying to `result`, and delivers
  // its updates (leaving the prompt at the "Take over task" step).
  void InterruptForTakeover(
      actor::ActorTaskId task_id,
      base::test::TestFuture<
          actor::InterventionResult<actor::InterruptTaskResult>>& result) {
    actor_service_->InterruptTask(
        task_id, actor::TakeoverInterrupt{.message = kTakeoverMessage},
        result.GetCallback());
    actor::FlushCurrentSequence();
  }

  // Interrupts `task_id` for user takeover like `InterruptForTakeover`, then
  // taps "Take over task" and delivers the transition to `kPausedByActor`.
  void RequestTakeover(
      actor::ActorTaskId task_id,
      base::test::TestFuture<
          actor::InterventionResult<actor::InterruptTaskResult>>& result) {
    InterruptForTakeover(task_id, result);
    [store_ resolveInterventionWithAction:observer_.intervention.actions
                                              .firstObject];
    actor::FlushCurrentSequence();
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_;
  actor::NullEnterprisePolicyChecker policy_checker_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<actor::ActorService> actor_service_ = nullptr;
  actor::ActorTaskId task_id_;
  GeminiActorTaskStore* store_;
  FakeTaskDataSourceObserver* observer_;
};

// Tests that an observer attached before the registration receives no state,
// then a single state with the task title and the Gemini first step.
TEST_F(GeminiActorTaskStoreTest, RegistrationPublishesTitleAndFirstStep) {
  [store_ addObserver:observer_];
  EXPECT_EQ(observer_.state, nil);
  EXPECT_EQ(observer_.updateCount, 1u);

  actor::FlushCurrentSequence();

  EXPECT_EQ(observer_.updateCount, 2u);
  EXPECT_EQ(store_.state, observer_.state);
  EXPECT_TRUE(observer_.state.actuationActive);
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeCompact).title,
              @(kTaskTitle));
  ASSERT_EQ(observer_.items.count, 1u);
  EXPECT_EQ(observer_.items[0].style, ActuationWorklogItemStyle::kLabeled);
  EXPECT_NSEQ(
      observer_.items[0].title,
      l10n_util::GetNSString(IDS_IOS_GEMINI_FIRST_ACTUATION_STEP_TITLE));
  EXPECT_EQ(observer_.state.entries[0].chip, nil);
}

// Tests that a non-empty initial task update is appended after the Gemini first
// step, in the same state.
TEST_F(GeminiActorTaskStoreTest, InitialTaskUpdateFollowsFirstStep) {
  [store_ addObserver:observer_];

  [store_ didRegisterAsObserverForTaskID:task_id_
                               taskTitle:@(kTaskTitle)
                              taskUpdate:@"Initial update"
                            currentState:kActing
                               webStates:{}];

  EXPECT_EQ(observer_.updateCount, 2u);
  ASSERT_EQ(observer_.items.count, 2u);
  EXPECT_EQ(observer_.items[0].style, ActuationWorklogItemStyle::kLabeled);
  EXPECT_NSEQ(observer_.items[1].title, @"Initial update");
}

// Tests that tool executions append entries with the chip of their tool.
TEST_F(GeminiActorTaskStoreTest, ToolExecutionAppendsItem) {
  AttachAndRegister();
  const NSUInteger initialCount = observer_.items.count;

  ExecuteTool(kClick, @"Clicking button");

  ASSERT_EQ(observer_.items.count, initialCount + 1);
  EXPECT_NSEQ(observer_.items.lastObject.title, @"Clicking button");
  EXPECT_EQ(observer_.items.lastObject.style,
            ActuationWorklogItemStyle::kSimple);
  EXPECT_NSEQ(observer_.state.entries.lastObject.chip.text,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_CHIP_CLICKING));
}

// Tests that empty and consecutive duplicate task updates are ignored, without
// publishing a state.
TEST_F(GeminiActorTaskStoreTest, IgnoresEmptyAndDuplicateUpdates) {
  AttachAndRegister();
  const NSUInteger initialCount = observer_.items.count;
  const NSUInteger initialUpdateCount = observer_.updateCount;

  ExecuteTool(kType, @"");
  EXPECT_EQ(observer_.items.count, initialCount);
  EXPECT_EQ(observer_.updateCount, initialUpdateCount);

  ExecuteTool(kClick, @"Step A");
  ExecuteTool(kClick, @"Step A");
  EXPECT_EQ(observer_.items.count, initialCount + 1);
  EXPECT_EQ(observer_.updateCount, initialUpdateCount + 1);

  ExecuteTool(kScroll, @"Step B");
  ExecuteTool(kClick, @"Step A");
  EXPECT_EQ(observer_.items.count, initialCount + 3);
}

// Tests that a task update repeating the previous step is still appended after
// an intervening non-simple entry such as an answered navigation confirmation.
TEST_F(GeminiActorTaskStoreTest,
       TaskUpdateRepeatedAfterNavigationConfirmationAppends) {
  AttachAndRegister();
  ExecuteTool(kClick, @"Proceeding to checkout");
  const NSUInteger count_before_confirmation = observer_.items.count;

  [store_ actorTask:task_id_
      requestNavigationConfirmationForDomain:@"healthequity.com"
                                    callback:^(
                                        actor::InterventionDelegateResult<bool>
                                            result){
                                    }];
  ASSERT_EQ(observer_.intervention.actions.count, 2u);
  [store_ resolveInterventionWithAction:observer_.intervention.actions[1]];
  // The answered prompt is followed by the user's response.
  ASSERT_EQ(observer_.items.count, count_before_confirmation + 2);

  ExecuteTool(kClick, @"Proceeding to checkout");
  EXPECT_EQ(observer_.items.count, count_before_confirmation + 3);
  EXPECT_EQ(observer_.items.lastObject.style,
            ActuationWorklogItemStyle::kSimple);
  EXPECT_NSEQ(observer_.items.lastObject.title, @"Proceeding to checkout");
}

// Tests that state changes are published.
TEST_F(GeminiActorTaskStoreTest, StateChangeIsPublished) {
  AttachAndRegister();
  EXPECT_NSEQ(HeaderPrimaryItemIdentifier(),
              kActuationHeaderPauseItemIdentifier);

  [store_ actorTaskWithID:task_id_ didChangeState:kFinished fromState:kActing];

  EXPECT_FALSE(observer_.state.actuationActive);
  EXPECT_NSEQ(HeaderPrimaryItemIdentifier(),
              kActuationHeaderCloseItemIdentifier);
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeMinimized).title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_HEADER_TASK_DONE));
}

// Tests that `actuationActive` is true only while the task is actively running
// (not waiting on the user, paused, or terminal), and `terminal` is true only
// for terminal states.
TEST_F(GeminiActorTaskStoreTest, ActuationActiveForTaskStates) {
  struct StateExpectation {
    actor::ActorTaskState state;
    bool expected_active;
    bool expected_terminal;
  };
  const StateExpectation kExpectations[] = {
      {kInit, /*expected_active=*/true, /*expected_terminal=*/false},
      {kActing, /*expected_active=*/true, /*expected_terminal=*/false},
      {kReflecting, /*expected_active=*/true, /*expected_terminal=*/false},
      {kWaitingOnUser, /*expected_active=*/false, /*expected_terminal=*/false},
      {kPausedByActor, /*expected_active=*/false, /*expected_terminal=*/false},
      {kPausedByUser, /*expected_active=*/false, /*expected_terminal=*/false},
      {kCancelled, /*expected_active=*/false, /*expected_terminal=*/true},
      {kFinished, /*expected_active=*/false, /*expected_terminal=*/true},
      {kFailed, /*expected_active=*/false, /*expected_terminal=*/true},
  };
  for (const auto& [state, expected_active, expected_terminal] :
       kExpectations) {
    SCOPED_TRACE(static_cast<int>(state));
    GeminiActorTaskStore* store =
        [[GeminiActorTaskStore alloc] initWithTaskID:task_id_
                                        actorService:nullptr];
    FakeTaskDataSourceObserver* observer =
        [[FakeTaskDataSourceObserver alloc] init];
    [store addObserver:observer];
    [store didRegisterAsObserverForTaskID:task_id_
                                taskTitle:@(kTaskTitle)
                               taskUpdate:nil
                             currentState:kActing
                                webStates:{}];
    [store actorTaskWithID:task_id_ didChangeState:state fromState:kActing];
    EXPECT_EQ(observer.state.actuationActive, expected_active);
    EXPECT_EQ(observer.state.terminal, expected_terminal);
    [store disconnect];
  }
}

// Tests that the worklog ends with a single task done item once the task
// finishes, even if it later changes to another terminal state.
TEST_F(GeminiActorTaskStoreTest, FinishedStateAppendsTaskDone) {
  AttachAndRegister();
  const NSUInteger item_count = observer_.items.count;

  [store_ actorTaskWithID:task_id_ didChangeState:kFinished fromState:kActing];
  [store_ actorTaskWithID:task_id_
           didChangeState:kCancelled
                fromState:kFinished];

  ASSERT_EQ(observer_.items.count, item_count + 1);
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_DONE));
}

// Tests that the worklog ends with the task failed item once the task fails.
TEST_F(GeminiActorTaskStoreTest, FailedStateAppendsTaskFailed) {
  AttachAndRegister();
  const NSUInteger item_count = observer_.items.count;

  [store_ actorTaskWithID:task_id_ didChangeState:kFailed fromState:kActing];

  ASSERT_EQ(observer_.items.count, item_count + 1);
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_FAILED_TITLE));
  EXPECT_NSEQ(
      observer_.items.lastObject.subtitle,
      l10n_util::GetNSString(IDS_IOS_GEMINI_ACTUATION_TASK_FAILED_SUBTITLE));
}

// Tests that the worklog ends with the task ended item once the task is
// cancelled.
TEST_F(GeminiActorTaskStoreTest, CancelledStateAppendsTaskEnded) {
  AttachAndRegister();
  const NSUInteger item_count = observer_.items.count;

  [store_ actorTaskWithID:task_id_ didChangeState:kCancelled fromState:kActing];

  ASSERT_EQ(observer_.items.count, item_count + 1);
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_ENDED));
}

// Tests that the minimized header shows the latest task update, and shows it
// again once the task runs after a status was displayed.
TEST_F(GeminiActorTaskStoreTest, HeaderTracksCurrentStep) {
  AttachAndRegister();

  ExecuteTool(kClick, @"Clicking button");
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeMinimized).subtitle,
              @"Clicking button");

  [store_ actorTaskWithID:task_id_
           didChangeState:kWaitingOnUser
                fromState:kActing];
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeMinimized).title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_HEADER_INPUT_NEEDED));

  [store_ actorTaskWithID:task_id_
           didChangeState:kActing
                fromState:kWaitingOnUser];
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeMinimized).subtitle,
              @"Clicking button");
}

// Tests that an observer added mid-task receives the latest state, only once if
// added again, and stops receiving updates once removed.
TEST_F(GeminiActorTaskStoreTest, ObserverRegistration) {
  AttachAndRegister();
  ExecuteTool(kClick, @"Step A");

  FakeTaskDataSourceObserver* lateObserver =
      [[FakeTaskDataSourceObserver alloc] init];
  [store_ addObserver:lateObserver];
  EXPECT_EQ(lateObserver.updateCount, 1u);
  EXPECT_EQ(lateObserver.state, observer_.state);

  [store_ addObserver:lateObserver];
  EXPECT_EQ(lateObserver.updateCount, 1u);

  [store_ removeObserver:lateObserver];
  ExecuteTool(kNavigate, @"Step B");
  EXPECT_EQ(lateObserver.updateCount, 1u);
}

// Tests that a confirmation request appends its message, reveals an input with
// the suggested response as placeholder, logs the reply as the user's response,
// and resolves with the user's reply.
TEST_F(GeminiActorTaskStoreTest, ConfirmationInterventionFlow) {
  AttachAndRegister();
  __block NSString* answered_reply = nil;
  [store_ actorTask:task_id_
      requestConfirmationWithMessage:@"Confirm purchase?"
                   suggestedResponse:@"Yes, buy it"
                            callback:^(
                                actor::InterventionDelegateResult<NSString*>
                                    result) {
                              ASSERT_TRUE(result.has_value());
                              answered_reply = result.value();
                            }];

  EXPECT_EQ(observer_.items.lastObject.style,
            ActuationWorklogItemStyle::kLabeledFreeform);
  EXPECT_NSEQ(observer_.items.lastObject.subtitle, @"Confirm purchase?");
  ASSERT_NE(observer_.intervention, nil);
  EXPECT_EQ(observer_.intervention.type, ActuationInterventionType::kRow);
  ASSERT_EQ(observer_.intervention.actions.count, 1u);
  ActuationInterventionAction* action =
      observer_.intervention.actions.firstObject;
  EXPECT_EQ(action.identifier, InterventionActionIdentifier::kAnswer);
  EXPECT_EQ(answered_reply, nil);

  [store_ resolveInterventionWithAction:action];
  ASSERT_NE(observer_.intervention, nil);
  EXPECT_EQ(observer_.intervention.type, ActuationInterventionType::kInput);
  EXPECT_NSEQ(observer_.intervention.placeholder, @"Yes, buy it");
  EXPECT_EQ(answered_reply, nil);

  [store_ resolveIntervention:observer_.intervention withReply:@"Yes"];
  EXPECT_NSEQ(answered_reply, @"Yes");
  EXPECT_EQ(observer_.intervention, nil);
  ExpectUserResponseItem(observer_.items.lastObject, @"Yes");
}

// Tests that replacing or disconnecting an intervention discards the pending
// completion and suggestions without invoking the completion.
TEST_F(GeminiActorTaskStoreTest, UserInterventionCancellation) {
  AttachAndRegister();
  __block BOOL suggestions_completion_called = NO;
  [store_ actorTask:task_id_
      selectFromSuggestions:@[ CreateCredentialSuggestion() ]
                   callback:^(actor::InterventionDelegateResult<
                              actor::SuggestionSelection> result) {
                     suggestions_completion_called = YES;
                   }];
  ASSERT_NE(observer_.suggestions, nil);

  __block BOOL intervention_completion_called = NO;
  [store_ actorTask:task_id_
      requestNavigationConfirmationForDomain:@"example.com"
                                    callback:^(
                                        actor::InterventionDelegateResult<bool>
                                            result) {
                                      intervention_completion_called = YES;
                                    }];
  EXPECT_FALSE(suggestions_completion_called);
  EXPECT_EQ(observer_.suggestions, nil);
  EXPECT_EQ(observer_.selectedSuggestionIndex, NSNotFound);
  EXPECT_EQ(observer_.suggestionsItem, nil);
  EXPECT_EQ(observer_.intervention.type, ActuationInterventionType::kRow);

  [store_ disconnect];
  EXPECT_FALSE(intervention_completion_called);
}

// Tests that the intervention and its suggestions are cleared in the published
// state before the completion runs, while the completion still receives the
// selected suggestion.
TEST_F(GeminiActorTaskStoreTest, ResolvingClearsInterventionBeforeCompletion) {
  AttachAndRegister();
  ActorFormSuggestion* suggestion = CreateCredentialSuggestion();
  GeminiActorTaskStore* store = store_;
  __block ActorFormSuggestion* resolved_suggestion = nil;
  __block BOOL cleared_in_completion = NO;
  [store_ actorTask:task_id_
      selectFromSuggestions:@[ suggestion ]
                   callback:^(actor::InterventionDelegateResult<
                              actor::SuggestionSelection> result) {
                     EXPECT_TRUE(result.has_value());
                     if (result.has_value()) {
                       resolved_suggestion = result->suggestion;
                     }
                     cleared_in_completion =
                         !store.state.intervention &&
                         !store.state.suggestions &&
                         store.state.selectedSuggestionIndex == NSNotFound;
                   }];

  [store_ resolveInterventionWithAction:observer_.intervention.actions[1]];

  EXPECT_EQ(resolved_suggestion, suggestion);
  EXPECT_TRUE(cleared_in_completion);
}

// Tests selecting from credentials and allowing autofill. Showing and resolving
// the intervention each publish a single state.
TEST_F(GeminiActorTaskStoreTest, SelectFromCredentialsAllow) {
  AttachAndRegister();
  EXPECT_EQ(observer_.selectedSuggestionIndex, NSNotFound);
  const NSUInteger initialUpdateCount = observer_.updateCount;

  ActorFormSuggestion* suggestion = CreateCredentialSuggestion();

  __block ActorFormSuggestion* selected = nil;
  __block BOOL stored = YES;
  [store_ actorTask:task_id_
      selectFromSuggestions:@[ suggestion ]
                   callback:^(actor::InterventionDelegateResult<
                              actor::SuggestionSelection> result) {
                     EXPECT_TRUE(result.has_value());
                     if (result.has_value()) {
                       selected = result->suggestion;
                       stored = result->should_store_permission;
                     }
                   }];

  EXPECT_EQ(observer_.updateCount, initialUpdateCount + 1);
  ActuationWorklogItem* item = observer_.items.lastObject;
  EXPECT_NSEQ(item.title,
              l10n_util::GetNSStringF(
                  IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_CREDENTIAL_TITLE_WITH_SITE,
                  u"example.com"));
  EXPECT_NSEQ(item.subtitle,
              l10n_util::GetNSString(
                  IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_CREDENTIAL_SUBTITLE));
  EXPECT_EQ(item.style, ActuationWorklogItemStyle::kCard);
  ASSERT_NE(item.accessoryItem, nil);
  EXPECT_NSEQ(item.accessoryItem.title, @"user@example.com");
  EXPECT_NSEQ(item.accessoryItem.detailText, @"••••••••");

  EXPECT_EQ(observer_.suggestions.count, 1u);
  EXPECT_EQ(observer_.suggestions.firstObject, suggestion);
  EXPECT_EQ(observer_.selectedSuggestionIndex, 0);
  EXPECT_EQ(observer_.suggestionsItem, item);

  ASSERT_NE(observer_.intervention, nil);
  EXPECT_EQ(observer_.intervention.type, ActuationInterventionType::kRow);
  ASSERT_EQ(observer_.intervention.actions.count, 2u);
  EXPECT_NSEQ(
      observer_.intervention.actions[0].title,
      l10n_util::GetNSString(
          IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_CREDENTIAL_MANUAL_FILL_BUTTON));
  EXPECT_NSEQ(
      observer_.intervention.actions[1].title,
      l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_ALLOW_BUTTON));

  const NSUInteger item_count = observer_.items.count;
  [store_ resolveInterventionWithAction:observer_.intervention.actions[1]];
  EXPECT_EQ(observer_.updateCount, initialUpdateCount + 2);
  EXPECT_EQ(selected, suggestion);
  EXPECT_FALSE(stored);
  EXPECT_EQ(observer_.intervention, nil);
  EXPECT_EQ(observer_.suggestions, nil);
  EXPECT_EQ(observer_.selectedSuggestionIndex, NSNotFound);
  EXPECT_EQ(observer_.suggestionsItem, nil);
  // The answered card stays, followed by the user's response.
  ASSERT_EQ(observer_.items.count, item_count + 1);
  EXPECT_EQ(observer_.items[item_count - 1], item);
  ExpectUserResponseItem(
      observer_.items.lastObject,
      l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_ALLOW_BUTTON));
}

// Tests selecting from credentials with the manual sign-in action.
TEST_F(GeminiActorTaskStoreTest, SelectFromCredentialsManualSignIn) {
  AttachAndRegister();

  ActorFormSuggestion* suggestion =
      CreateCredentialSuggestion(u"user@example.com", u"");

  __block ActorFormSuggestion* selected = nil;
  __block BOOL stored = YES;
  __block BOOL completion_called = NO;
  [store_ actorTask:task_id_
      selectFromSuggestions:@[ suggestion ]
                   callback:^(actor::InterventionDelegateResult<
                              actor::SuggestionSelection> result) {
                     completion_called = YES;
                     EXPECT_TRUE(result.has_value());
                     if (result.has_value()) {
                       selected = result->suggestion;
                       stored = result->should_store_permission;
                     }
                   }];

  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(
                  IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_CREDENTIAL_TITLE));
  ASSERT_NE(observer_.intervention, nil);
  ASSERT_EQ(observer_.intervention.actions.count, 2u);
  NSString* manual_title = observer_.intervention.actions[0].title;

  [store_ resolveInterventionWithAction:observer_.intervention.actions[0]];
  EXPECT_TRUE(completion_called);
  EXPECT_EQ(selected, nil);
  EXPECT_FALSE(stored);
  EXPECT_EQ(observer_.intervention, nil);
  ExpectUserResponseItem(observer_.items.lastObject, manual_title);
}

// Tests the card and intervention appended to select from addresses.
TEST_F(GeminiActorTaskStoreTest, SelectFromAddresses) {
  AttachAndRegister();

  ActorFormSuggestion* suggestion = CreateAutofillSuggestion(
      "123 Main St", "Springfield, IL",
      autofill::ActorFormFillingRequestedData::kAddress);

  [store_ actorTask:task_id_
      selectFromSuggestions:@[ suggestion ]
                   callback:DoNothingSuggestionCallback()];

  ActuationWorklogItem* item = observer_.items.lastObject;
  EXPECT_NSEQ(item.title, l10n_util::GetNSString(
                              IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_ADDRESS_TITLE));
  EXPECT_EQ(item.subtitle, nil);
  EXPECT_EQ(item.style, ActuationWorklogItemStyle::kCard);
  ASSERT_NE(item.accessoryItem, nil);
  EXPECT_NSEQ(item.accessoryItem.title, @"123 Main St");
  EXPECT_NSEQ(item.accessoryItem.detailText, @"Springfield, IL");

  ASSERT_NE(observer_.intervention, nil);
  ASSERT_EQ(observer_.intervention.actions.count, 2u);
  EXPECT_NSEQ(observer_.intervention.actions[0].title,
              l10n_util::GetNSString(
                  IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_MANUAL_FILL_BUTTON));
}

// Tests the card appended to select from contacts.
TEST_F(GeminiActorTaskStoreTest, SelectFromContacts) {
  AttachAndRegister();

  ActorFormSuggestion* suggestion = CreateAutofillSuggestion(
      "Jane Doe", "jane@example.com",
      autofill::ActorFormFillingRequestedData::kContactInformation);

  [store_ actorTask:task_id_
      selectFromSuggestions:@[ suggestion ]
                   callback:DoNothingSuggestionCallback()];

  ActuationWorklogItem* item = observer_.items.lastObject;
  EXPECT_NSEQ(item.title, l10n_util::GetNSString(
                              IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_CONTACT_TITLE));
  EXPECT_EQ(item.subtitle, nil);
  EXPECT_EQ(item.style, ActuationWorklogItemStyle::kCard);
  ASSERT_NE(item.accessoryItem, nil);
  EXPECT_NSEQ(item.accessoryItem.title, @"Jane Doe");
  EXPECT_NSEQ(item.accessoryItem.detailText, @"jane@example.com");
}

// Tests the card appended to select from payments.
TEST_F(GeminiActorTaskStoreTest, SelectFromPayments) {
  AttachAndRegister();

  ActorFormSuggestion* suggestion = CreateAutofillSuggestion(
      "Visa", "•••• 1234",
      autofill::ActorFormFillingRequestedData::kCreditCard);

  [store_ actorTask:task_id_
      selectFromSuggestions:@[ suggestion ]
                   callback:DoNothingSuggestionCallback()];

  ActuationWorklogItem* item = observer_.items.lastObject;
  EXPECT_NSEQ(item.title, l10n_util::GetNSString(
                              IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_PAYMENT_TITLE));
  EXPECT_NSEQ(item.subtitle,
              l10n_util::GetNSString(
                  IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_PAYMENT_SUBTITLE));
  EXPECT_EQ(item.style, ActuationWorklogItemStyle::kCard);
  ASSERT_NE(item.accessoryItem, nil);
  EXPECT_NSEQ(item.accessoryItem.title, @"Visa");
  EXPECT_NSEQ(item.accessoryItem.detailText, @"•••• 1234");
}

// Tests that selecting another suggestion replaces only the suggestions card in
// a single state, and that allowing autofill resolves the intervention with it.
TEST_F(GeminiActorTaskStoreTest, SelectSuggestionReplacesCard) {
  AttachAndRegister();

  ActorFormSuggestion* suggestion1 =
      CreateCredentialSuggestion(u"user1@example.com");
  ActorFormSuggestion* suggestion2 =
      CreateCredentialSuggestion(u"user2@example.com");
  __block ActorFormSuggestion* selected = nil;
  [store_ actorTask:task_id_
      selectFromSuggestions:@[ suggestion1, suggestion2 ]
                   callback:^(actor::InterventionDelegateResult<
                              actor::SuggestionSelection> result) {
                     EXPECT_TRUE(result.has_value());
                     if (result.has_value()) {
                       selected = result->suggestion;
                     }
                   }];
  ActuationWorklogEntry* first_entry = observer_.state.entries.firstObject;
  const NSUInteger item_count = observer_.items.count;
  const NSUInteger update_count = observer_.updateCount;
  NSArray<ActorFormSuggestion*>* suggestions = observer_.suggestions;
  EXPECT_NSEQ(observer_.items.lastObject.accessoryItem.title,
              @"user1@example.com");
  EXPECT_EQ(observer_.selectedSuggestionIndex, 0);

  [store_ selectSuggestionAtIndex:1];

  EXPECT_EQ(observer_.updateCount, update_count + 1);
  ASSERT_EQ(observer_.items.count, item_count);
  EXPECT_EQ(observer_.state.entries.firstObject, first_entry);
  EXPECT_NSEQ(observer_.items.lastObject.accessoryItem.title,
              @"user2@example.com");
  // The replaced card has no chip, and the suggestions now target it.
  EXPECT_EQ(observer_.state.entries.lastObject.chip, nil);
  EXPECT_EQ(observer_.suggestionsItem, observer_.items.lastObject);
  EXPECT_EQ(observer_.suggestions, suggestions);
  EXPECT_EQ(observer_.selectedSuggestionIndex, 1);

  [store_ resolveInterventionWithAction:observer_.intervention.actions[1]];
  EXPECT_EQ(selected, suggestion2);
  EXPECT_EQ(observer_.suggestions, nil);
  EXPECT_EQ(observer_.selectedSuggestionIndex, NSNotFound);
}

// Tests that selecting a suggestion while none are selectable is a no-op,
// without publishing a state.
TEST_F(GeminiActorTaskStoreTest, SelectSuggestionWithoutSuggestionsIsNoOp) {
  AttachAndRegister();
  NSArray<ActuationWorklogItem*>* items = observer_.items;
  const NSUInteger update_count = observer_.updateCount;

  [store_ selectSuggestionAtIndex:0];

  EXPECT_NSEQ(observer_.items, items);
  EXPECT_EQ(observer_.updateCount, update_count);
}

// Tests that cancelling a pending suggestion selection dismisses it and its
// card without invoking its completion, so that a new selection can be
// prompted without duplicating the card.
TEST_F(GeminiActorTaskStoreTest, CancelSuggestionSelection) {
  AttachAndRegister();
  const NSUInteger item_count = observer_.items.count;
  ActorFormSuggestion* suggestion = CreateCredentialSuggestion();
  __block BOOL completion_called = NO;
  [store_ actorTask:task_id_
      selectFromSuggestions:@[ suggestion ]
                   callback:^(actor::InterventionDelegateResult<
                              actor::SuggestionSelection> result) {
                     completion_called = YES;
                   }];
  ASSERT_NE(observer_.intervention, nil);
  ASSERT_EQ(observer_.items.count, item_count + 1);

  [store_ actorTaskDidCancelSuggestionSelection:task_id_];

  EXPECT_FALSE(completion_called);
  EXPECT_EQ(observer_.intervention, nil);
  EXPECT_EQ(observer_.suggestions, nil);
  EXPECT_EQ(observer_.suggestionsItem, nil);
  EXPECT_EQ(observer_.items.count, item_count);

  [store_ actorTask:task_id_
      selectFromSuggestions:@[ suggestion ]
                   callback:DoNothingSuggestionCallback()];
  EXPECT_NE(observer_.intervention, nil);
  ASSERT_EQ(observer_.suggestions.count, 1u);
  EXPECT_EQ(observer_.suggestions.firstObject, suggestion);
  EXPECT_EQ(observer_.items.count, item_count + 1);
}

// Tests that cancelling a suggestion selection leaves a pending confirmation
// intervention untouched.
TEST_F(GeminiActorTaskStoreTest,
       CancelSuggestionSelectionKeepsUserIntervention) {
  AttachAndRegister();
  __block NSString* answered_reply = nil;
  [store_ actorTask:task_id_
      requestConfirmationWithMessage:@"Confirm?"
                   suggestedResponse:nil
                            callback:^(
                                actor::InterventionDelegateResult<NSString*>
                                    result) {
                              ASSERT_TRUE(result.has_value());
                              answered_reply = result.value();
                            }];
  ActuationInterventionData* intervention = observer_.intervention;
  ASSERT_NE(intervention, nil);

  [store_ actorTaskDidCancelSuggestionSelection:task_id_];

  EXPECT_EQ(observer_.intervention, intervention);
  [store_
      resolveInterventionWithAction:observer_.intervention.actions.firstObject];
  [store_ resolveIntervention:observer_.intervention withReply:@"Yes"];
  EXPECT_NSEQ(answered_reply, @"Yes");
}

// Tests that a synchronously loaded credential favicon is displayed on the
// initial card without replacing it afterward.
TEST_F(GeminiActorTaskStoreTest,
       SelectFromCredentialsUsesSynchronouslyLoadedFavicon) {
  AttachAndRegister();
  const NSUInteger initial_item_count = observer_.items.count;
  const NSUInteger initial_update_count = observer_.updateCount;

  FakeStoreFaviconDataSource* favicon_source =
      [[FakeStoreFaviconDataSource alloc] init];
  UIImage* favicon = [[UIImage alloc] init];
  favicon_source.icon = favicon;
  favicon_source.synchronous = YES;

  ActorFormSuggestion* suggestion =
      CreateCredentialSuggestion(u"user@example.com", u"example.com");
  suggestion.faviconDataSource = favicon_source;

  [store_ actorTask:task_id_
      selectFromSuggestions:@[ suggestion ]
                   callback:DoNothingSuggestionCallback()];

  EXPECT_EQ(observer_.updateCount, initial_update_count + 1);
  ASSERT_EQ(observer_.items.count, initial_item_count + 1);
  EXPECT_EQ(observer_.items.lastObject.accessoryItem.icon, favicon);
}

// Tests that an asynchronously loaded credential favicon replaces the initial
// globe fallback icon on the active card and updates `suggestionsItem`.
TEST_F(GeminiActorTaskStoreTest,
       SelectFromCredentialsUpdatesFaviconAsynchronously) {
  AttachAndRegister();

  FakeStoreFaviconDataSource* favicon_source =
      [[FakeStoreFaviconDataSource alloc] init];
  UIImage* loaded_favicon = [[UIImage alloc] init];
  favicon_source.icon = loaded_favicon;

  ActorFormSuggestion* suggestion =
      CreateCredentialSuggestion(u"user@example.com", u"example.com");
  suggestion.faviconDataSource = favicon_source;

  [store_ actorTask:task_id_
      selectFromSuggestions:@[ suggestion ]
                   callback:DoNothingSuggestionCallback()];

  const NSUInteger item_count = observer_.items.count;
  const NSUInteger update_count = observer_.updateCount;
  ActuationWorklogItem* initial_item = observer_.items.lastObject;
  EXPECT_NSEQ(
      initial_item.accessoryItem.icon,
      SymbolWithConfiguration(SymbolGlobeAmericas,
                              initial_item.accessoryItem.icon.configuration));

  [favicon_source completeLoad];

  EXPECT_EQ(observer_.updateCount, update_count + 1);
  ASSERT_EQ(observer_.items.count, item_count);
  EXPECT_NE(observer_.items.lastObject, initial_item);
  EXPECT_EQ(observer_.items.lastObject.accessoryItem.icon, loaded_favicon);
  EXPECT_EQ(observer_.suggestionsItem, observer_.items.lastObject);

  FakeTaskDataSourceObserver* late_observer =
      [[FakeTaskDataSourceObserver alloc] init];
  [store_ addObserver:late_observer];
  EXPECT_EQ(late_observer.items.lastObject.accessoryItem.icon, loaded_favicon);
  EXPECT_EQ(late_observer.suggestionsItem, late_observer.items.lastObject);
}

// Tests that stale asynchronous favicon completions arriving after reselecting
// another suggestion or resolving the intervention are ignored.
TEST_F(GeminiActorTaskStoreTest,
       SelectFromCredentialsIgnoresStaleAsyncFaviconUpdates) {
  AttachAndRegister();

  FakeStoreFaviconDataSource* favicon_source1 =
      [[FakeStoreFaviconDataSource alloc] init];
  favicon_source1.icon = [[UIImage alloc] init];
  FakeStoreFaviconDataSource* favicon_source2 =
      [[FakeStoreFaviconDataSource alloc] init];
  favicon_source2.icon = [[UIImage alloc] init];
  ActorFormSuggestion* suggestion1 =
      CreateCredentialSuggestion(u"user1@example.com", u"example.com");
  suggestion1.faviconDataSource = favicon_source1;
  ActorFormSuggestion* suggestion2 =
      CreateCredentialSuggestion(u"user2@example.com", u"example.com");
  suggestion2.faviconDataSource = favicon_source2;

  [store_ actorTask:task_id_
      selectFromSuggestions:@[ suggestion1, suggestion2 ]
                   callback:DoNothingSuggestionCallback()];

  [store_ selectSuggestionAtIndex:1];
  const NSUInteger update_count_after_select = observer_.updateCount;
  ActuationWorklogItem* second_item = observer_.items.lastObject;
  EXPECT_NSEQ(second_item.accessoryItem.title, @"user2@example.com");

  // Stale completion for `suggestion1` does not overwrite `suggestion2`'s card.
  [favicon_source1 completeLoad];
  EXPECT_EQ(observer_.updateCount, update_count_after_select);
  EXPECT_EQ(observer_.items.lastObject, second_item);

  // Resolving the intervention ignores a subsequent completion for
  // `suggestion2`, whose card stays before the user's response.
  const NSUInteger item_count = observer_.items.count;
  [store_ resolveInterventionWithAction:observer_.intervention.actions[1]];
  const NSUInteger update_count_after_resolve = observer_.updateCount;
  [favicon_source2 completeLoad];
  EXPECT_EQ(observer_.updateCount, update_count_after_resolve);
  ASSERT_EQ(observer_.items.count, item_count + 1);
  EXPECT_EQ(observer_.items[item_count - 1], second_item);
}

// Tests that a confirmation interrupt appends its message to the worklog, shows
// an "Answer" button that reveals an input with the suggested response as
// placeholder, logs the reply as the user's response, and resumes the task with
// the typed reply.
TEST_F(GeminiActorTaskStoreTest,
       ConfirmationInterruptAppendsMessageAndShowsInput) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      result;
  actor_service_->InterruptTask(
      task_id_,
      actor::ConfirmationInterrupt{.message = kConfirmationMessage,
                                   .suggested_response = "Yes, confirm"},
      result.GetCallback());
  actor::FlushCurrentSequence();

  EXPECT_FALSE(result.IsReady());
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kWaitingOnUser);
  ActuationWorklogItem* message_item = observer_.items.lastObject;
  EXPECT_EQ(message_item.style, ActuationWorklogItemStyle::kLabeledFreeform);
  EXPECT_NSEQ(
      message_item.title,
      l10n_util::GetNSString(IDS_IOS_GEMINI_ACTUATION_CLARIFICATION_TITLE));
  EXPECT_NSEQ(message_item.subtitle, @(kConfirmationMessage));
  ActuationInterventionData* answer_row = observer_.intervention;
  ASSERT_NE(answer_row, nil);
  EXPECT_EQ(answer_row.type, ActuationInterventionType::kRow);
  ASSERT_EQ(answer_row.actions.count, 1u);
  EXPECT_EQ(answer_row.actions.firstObject.identifier,
            InterventionActionIdentifier::kAnswer);
  EXPECT_NSEQ(answer_row.actions.firstObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_ANSWER_BUTTON));

  [store_ resolveInterventionWithAction:answer_row.actions.firstObject];
  ASSERT_NE(observer_.intervention, nil);
  EXPECT_EQ(observer_.intervention.type, ActuationInterventionType::kInput);
  EXPECT_NSEQ(observer_.intervention.placeholder, @"Yes, confirm");

  [store_ resolveIntervention:observer_.intervention withReply:@"Go ahead"];
  EXPECT_EQ(observer_.intervention, nil);
  ExpectUserResponseItem(observer_.items.lastObject, @"Go ahead");
  // The intervention completion is posted back to the task.
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kWaitingOnUser);
  ASSERT_TRUE(result.Get().has_value());
  EXPECT_EQ(result.Get().value().reply.response(),
            actor::InterruptResponse::kAnswered);
  EXPECT_EQ(result.Get().value().reply.answer(), "Go ahead");
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kReflecting);
}

// Tests that a clarification interrupt appends its question to the worklog and
// shows an "Answer" button, which reveals an input intervention while keeping
// the task waiting on the user.
TEST_F(GeminiActorTaskStoreTest,
       ClarificationInterruptAppendsQuestionAndShowsInput) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      result;
  InterruptForClarification(task_id_, result);

  EXPECT_FALSE(result.IsReady());
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kWaitingOnUser);
  ActuationWorklogItem* question = observer_.items.lastObject;
  EXPECT_EQ(question.style, ActuationWorklogItemStyle::kLabeledFreeform);
  EXPECT_NSEQ(
      question.title,
      l10n_util::GetNSString(IDS_IOS_GEMINI_ACTUATION_CLARIFICATION_TITLE));
  EXPECT_NSEQ(question.subtitle, @(kClarificationMessage));
  ActuationInterventionData* answer_row = observer_.intervention;
  ASSERT_NE(answer_row, nil);
  EXPECT_EQ(answer_row.type, ActuationInterventionType::kRow);
  ASSERT_EQ(answer_row.actions.count, 1u);
  EXPECT_EQ(answer_row.actions.firstObject.identifier,
            InterventionActionIdentifier::kAnswer);
  EXPECT_NSEQ(answer_row.actions.firstObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_ANSWER_BUTTON));

  [store_ resolveInterventionWithAction:answer_row.actions.firstObject];

  ASSERT_NE(observer_.intervention, nil);
  EXPECT_EQ(observer_.intervention.type, ActuationInterventionType::kInput);
  EXPECT_EQ(observer_.intervention.placeholder, nil);
  EXPECT_EQ(observer_.items.lastObject, question);
  actor::FlushCurrentSequence();
  EXPECT_FALSE(result.IsReady());
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kWaitingOnUser);
}

// Tests that a confirmation interrupt's suggested response becomes the input
// placeholder and is not inherited by a subsequent clarification interrupt.
TEST_F(GeminiActorTaskStoreTest,
       ConfirmationSuggestedResponsePassedToInputAndReset) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      first_result;
  actor_service_->InterruptTask(
      task_id_,
      actor::ConfirmationInterrupt{.message = "Proceed with order?",
                                   .suggested_response = "Yes, place order"},
      first_result.GetCallback());
  actor::FlushCurrentSequence();
  ASSERT_NE(observer_.intervention, nil);

  [store_
      resolveInterventionWithAction:observer_.intervention.actions.firstObject];
  ASSERT_NE(observer_.intervention, nil);
  EXPECT_EQ(observer_.intervention.type, ActuationInterventionType::kInput);
  EXPECT_NSEQ(observer_.intervention.placeholder, @"Yes, place order");

  [store_ resolveIntervention:observer_.intervention withReply:@"Yes"];
  ASSERT_TRUE(first_result.Get().has_value());

  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      second_result;
  RequestClarification(task_id_, second_result);
  ASSERT_NE(observer_.intervention, nil);
  EXPECT_EQ(observer_.intervention.type, ActuationInterventionType::kInput);
  EXPECT_EQ(observer_.intervention.placeholder, nil);

  [store_ resolveIntervention:observer_.intervention withReply:@"Medium"];
  ASSERT_TRUE(second_result.Get().has_value());

  [store_ actorTask:task_id_
      requestConfirmationWithMessage:@"Confirm again?"
                   suggestedResponse:@""
                            callback:^(
                                actor::InterventionDelegateResult<NSString*>
                                    result){
                            }];
  [store_
      resolveInterventionWithAction:observer_.intervention.actions.firstObject];
  ASSERT_NE(observer_.intervention, nil);
  EXPECT_EQ(observer_.intervention.type, ActuationInterventionType::kInput);
  EXPECT_EQ(observer_.intervention.placeholder, nil);
}

// Tests that answering a clarification clears the input, keeps the question in
// the worklog followed by the answer, replies the answer and resumes the task.
TEST_F(GeminiActorTaskStoreTest, AnsweringClarificationResumesTask) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      result;
  RequestClarification(task_id_, result);
  ASSERT_NE(observer_.intervention, nil);
  ActuationInterventionData* input = observer_.intervention;
  ActuationWorklogItem* question = observer_.items.lastObject;
  const NSUInteger count_before_answer = observer_.items.count;

  [store_ resolveIntervention:input withReply:@"Medium"];
  EXPECT_EQ(observer_.intervention, nil);
  ASSERT_EQ(observer_.items.count, count_before_answer + 1);
  EXPECT_EQ(observer_.items[count_before_answer - 1], question);
  ActuationWorklogItem* answer = observer_.items.lastObject;
  EXPECT_EQ(answer.style, ActuationWorklogItemStyle::kLabeled);
  EXPECT_NSEQ(answer.title, l10n_util::GetNSString(
                                IDS_IOS_ACTOR_WORKLOG_USER_RESPONDED_TITLE));
  EXPECT_NSEQ(
      answer.subtitle,
      l10n_util::GetNSStringF(IDS_IOS_ACTOR_WORKLOG_USER_RESPONSE, u"Medium"));
  const NSUInteger item_count = observer_.items.count;
  const NSUInteger update_count = observer_.updateCount;

  // Repeated or nil submissions after answering are ignored.
  [store_ resolveIntervention:input withReply:@"Large"];
  [store_ resolveIntervention:nil withReply:@"Large"];
  EXPECT_EQ(observer_.intervention, nil);
  EXPECT_EQ(observer_.items.count, item_count);
  EXPECT_EQ(observer_.updateCount, update_count);

  ASSERT_TRUE(result.Get().has_value());
  EXPECT_EQ(result.Get().value().reply.response(),
            actor::InterruptResponse::kAnswered);
  EXPECT_EQ(result.Get().value().reply.answer(), "Medium");
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kReflecting);
}

// Tests that a task update repeating the step before a clarification is still
// appended after the question and its answer, as the latest item.
TEST_F(GeminiActorTaskStoreTest, TaskUpdateRepeatedAfterClarificationAppends) {
  AttachAndRegister();
  ExecuteTool(kClick, @"Selecting options");
  const NSUInteger count_before_question = observer_.items.count;

  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      result;
  RequestClarification(task_id_, result);
  [store_ resolveIntervention:observer_.intervention withReply:@"Medium"];
  ASSERT_TRUE(result.Get().has_value());

  ExecuteTool(kClick, @"Selecting options");
  EXPECT_EQ(observer_.items.count, count_before_question + 3);
  EXPECT_EQ(observer_.items.lastObject.style,
            ActuationWorklogItemStyle::kSimple);
  EXPECT_NSEQ(observer_.items.lastObject.title, @"Selecting options");
  EXPECT_NSEQ(observer_.state.entries.lastObject.chip.text,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_CHIP_CLICKING));
}

// Tests that pausing the task while a clarification is pending keeps the
// question in the worklog, followed by the task paused item, and replaces the
// input with the paused intervention, which a late answer to the input neither
// resolves nor clears.
TEST_F(GeminiActorTaskStoreTest, PauseTaskWhileClarifyingShowsResumeCard) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      result;
  RequestClarification(task_id_, result);
  ActuationWorklogItem* question = observer_.items.lastObject;
  const NSUInteger item_count = observer_.items.count;
  ActuationInterventionData* input = observer_.intervention;

  [store_ pauseTask];
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return [HeaderPrimaryItemIdentifier()
        isEqualToString:kActuationHeaderCloseItemIdentifier];
  }));

  ASSERT_EQ(observer_.items.count, item_count + 1);
  EXPECT_EQ(observer_.items[item_count - 1], question);
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_PAUSED));
  ActuationInterventionData* paused_intervention = observer_.intervention;
  EXPECT_TRUE(IsTaskPausedIntervention(paused_intervention));

  const NSUInteger update_count = observer_.updateCount;
  [store_ resolveIntervention:input withReply:@"Medium"];
  EXPECT_EQ(observer_.intervention, paused_intervention);
  EXPECT_EQ(observer_.updateCount, update_count);
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kPausedByUser);
}

// Tests that a question asked again after the task was resumed from outside the
// worklog is not duplicated, while a different question is appended.
TEST_F(GeminiActorTaskStoreTest, RepeatedQuestionIsNotDuplicated) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      paused_result;
  RequestClarification(task_id_, paused_result);
  const NSUInteger item_count = observer_.items.count;
  ActuationWorklogItem* question = observer_.items.lastObject;
  actor_service_->PauseTask(task_id_);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return actor_service_->GetActiveTaskState() == kPausedByUser; }));
  actor_service_->ResumeTask(task_id_);
  ASSERT_TRUE(paused_result.Get().has_value());
  ASSERT_EQ(paused_result.Get().value().reply.response(),
            actor::InterruptResponse::kPausedAndResumed);

  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      repeated_result;
  RequestClarification(task_id_, repeated_result);
  EXPECT_EQ(observer_.items.count, item_count);
  EXPECT_EQ(observer_.items.lastObject, question);
  EXPECT_EQ(observer_.intervention.type, ActuationInterventionType::kInput);

  [store_ resolveIntervention:observer_.intervention withReply:@"Medium"];
  ASSERT_TRUE(repeated_result.Get().has_value());
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      other_result;
  actor_service_->InterruptTask(
      task_id_, actor::ClarificationInterrupt{.message = "Which color?"},
      other_result.GetCallback());
  actor::FlushCurrentSequence();
  // The answer, then the new question.
  EXPECT_EQ(observer_.items.count, item_count + 2);
  EXPECT_NSEQ(observer_.items.lastObject.subtitle, @"Which color?");
}

// Tests that a question asked again after resuming from the paused intervention
// is appended after the pause and resume entries.
TEST_F(GeminiActorTaskStoreTest, QuestionRepeatedAfterResumeFromCardAppends) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      paused_result;
  RequestClarification(task_id_, paused_result);
  const NSUInteger item_count = observer_.items.count;
  ActuationWorklogItem* question = observer_.items.lastObject;
  [store_ pauseTask];
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsTaskPausedIntervention(observer_.intervention); }));
  [store_ resolveInterventionWithAction:observer_.intervention.actions[0]];
  ASSERT_TRUE(paused_result.Get().has_value());
  ASSERT_EQ(paused_result.Get().value().reply.response(),
            actor::InterruptResponse::kPausedAndResumed);

  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      repeated_result;
  RequestClarification(task_id_, repeated_result);
  ASSERT_EQ(observer_.items.count, item_count + 3);
  EXPECT_EQ(observer_.items[item_count - 1], question);
  EXPECT_NSEQ(observer_.items[item_count].title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_PAUSED));
  EXPECT_NSEQ(observer_.items[item_count + 1].title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_CONTINUES));
  EXPECT_NSEQ(observer_.items.lastObject.subtitle, @(kClarificationMessage));
}

// Tests that a reply for a pending non-input intervention is ignored and leaves
// it pending.
TEST_F(GeminiActorTaskStoreTest, AnswerForOtherInterventionIsIgnored) {
  AttachAndRegister();
  __block bool completion_called = false;
  [store_ actorTask:task_id_
      requestNavigationConfirmationForDomain:@"example.com"
                                    callback:^(
                                        actor::InterventionDelegateResult<bool>
                                            result) {
                                      completion_called = true;
                                    }];
  ActuationInterventionData* intervention = observer_.intervention;

  [store_ resolveIntervention:intervention withReply:@"Medium"];

  EXPECT_EQ(observer_.intervention, intervention);
  [store_ resolveInterventionWithAction:intervention.actions.firstObject];
  EXPECT_TRUE(completion_called);
}

// Tests that text typed for another input intervention while a clarification is
// pending is ignored and leaves the clarification pending.
TEST_F(GeminiActorTaskStoreTest, AnswerForForeignInputIsIgnored) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      result;
  RequestClarification(task_id_, result);
  ActuationInterventionData* input = observer_.intervention;
  ASSERT_NE(input, nil);

  [store_ resolveIntervention:[ActuationInterventionData inputItem]
                    withReply:@"Small"];

  EXPECT_EQ(observer_.intervention, input);
  // Drain the sequence to verify no posted reply resolves `result`.
  actor::FlushCurrentSequence();
  EXPECT_FALSE(result.IsReady());
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kWaitingOnUser);
}

// Tests that an action sent while a clarification is pending is ignored and
// leaves the input pending.
TEST_F(GeminiActorTaskStoreTest, ActionWhileClarifyingIsIgnored) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      result;
  RequestClarification(task_id_, result);
  ActuationInterventionData* input = observer_.intervention;
  ActuationInterventionAction* foreign_action =
      [[ActuationInterventionAction alloc]
          initWithIdentifier:InterventionActionIdentifier::kContinue
                       title:@"Continue"];

  [store_ resolveInterventionWithAction:foreign_action];

  EXPECT_EQ(observer_.intervention, input);
  // Drain the sequence to verify no posted reply resolves `result`.
  actor::FlushCurrentSequence();
  EXPECT_FALSE(result.IsReady());
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kWaitingOnUser);
}

// Tests that a reply passed with the "Answer" row, before the input is
// revealed, is ignored and leaves the clarification pending.
TEST_F(GeminiActorTaskStoreTest, ReplyForAnswerRowIsIgnored) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      result;
  InterruptForClarification(task_id_, result);
  ActuationInterventionData* answer_row = observer_.intervention;
  ASSERT_EQ(answer_row.type, ActuationInterventionType::kRow);

  [store_ resolveIntervention:answer_row withReply:@"Medium"];

  EXPECT_EQ(observer_.intervention, answer_row);
  actor::FlushCurrentSequence();
  EXPECT_FALSE(result.IsReady());
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kWaitingOnUser);
}

// Tests that replacing or disconnecting a pending clarification discards its
// completion without invoking it, keeps the question in the worklog, and
// ignores a late reply.
TEST_F(GeminiActorTaskStoreTest, ClarificationCancellation) {
  AttachAndRegister();
  __block bool first_completion_called = false;
  [store_ actorTask:task_id_
      requestClarificationWithMessage:@"Which size?"
                             callback:^(
                                 actor::InterventionDelegateResult<NSString*>
                                     result) {
                               first_completion_called = true;
                             }];
  ASSERT_GT(observer_.items.count, 0u);
  ActuationWorklogItem* first_question = observer_.items.lastObject;
  const NSUInteger first_question_index = observer_.items.count - 1;
  [store_
      resolveInterventionWithAction:observer_.intervention.actions.firstObject];
  ActuationInterventionData* first_input = observer_.intervention;
  ASSERT_EQ(first_input.type, ActuationInterventionType::kInput);

  // Another intervention replaces the pending clarification and drops its
  // completion without invoking it.
  [store_ actorTask:task_id_
      requestNavigationConfirmationForDomain:@"example.com"
                                    callback:^(
                                        actor::InterventionDelegateResult<bool>
                                            result){
                                    }];
  EXPECT_FALSE(first_completion_called);
  ASSERT_GT(observer_.items.count, first_question_index);
  EXPECT_EQ(observer_.items[first_question_index], first_question);
  EXPECT_EQ(observer_.intervention.type, ActuationInterventionType::kRow);
  [store_ resolveIntervention:first_input withReply:@"Medium"];
  EXPECT_FALSE(first_completion_called);

  // Resolving the replacement allows a new clarification, which `-disconnect`
  // drops without invoking its completion.
  [store_
      resolveInterventionWithAction:observer_.intervention.actions.firstObject];
  ASSERT_EQ(observer_.intervention, nil);

  __block bool second_completion_called = false;
  [store_ actorTask:task_id_
      requestClarificationWithMessage:@"Which color?"
                             callback:^(
                                 actor::InterventionDelegateResult<NSString*>
                                     result) {
                               second_completion_called = true;
                             }];
  [store_
      resolveInterventionWithAction:observer_.intervention.actions.firstObject];
  ActuationInterventionData* second_input = observer_.intervention;
  ASSERT_EQ(second_input.type, ActuationInterventionType::kInput);

  [store_ disconnect];
  EXPECT_FALSE(second_completion_called);
  EXPECT_EQ(store_.state, nil);
  [store_ resolveIntervention:second_input withReply:@"Blue"];
  EXPECT_FALSE(second_completion_called);
}

// Tests that resolving with nil or an action from a replaced card/row is
// ignored and leaves the active intervention pending.
TEST_F(GeminiActorTaskStoreTest, ActionForReplacedInterventionIsIgnored) {
  AttachAndRegister();
  ASSERT_EQ(RequestConfirmation(task_id_), std::nullopt);
  ActuationInterventionAction* stale_action =
      observer_.intervention.actions.firstObject;
  ASSERT_NE(stale_action, nil);

  [store_ pauseTask];
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return [HeaderPrimaryItemIdentifier()
        isEqualToString:kActuationHeaderCloseItemIdentifier];
  }));
  ActuationInterventionData* paused_intervention = observer_.intervention;

  [store_ resolveInterventionWithAction:nil];
  [store_ resolveInterventionWithAction:stale_action];
  EXPECT_EQ(observer_.intervention, paused_intervention);
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kPausedByUser);
}

// Tests that a takeover interrupt appends its message to the worklog, shows a
// "Take over task" button in `kWaitingOnUser`, swaps to "Give back task" in
// `kPausedByActor` when tapped, logs both taps as the user's responses, and
// resumes the task with `kTakeoverCompleted`. The delegate is told once, when
// the user takes over.
TEST_F(GeminiActorTaskStoreTest, TakeoverInterruptAppendsMessageAndResumes) {
  FakeGeminiActorTaskStoreDelegate* delegate =
      [[FakeGeminiActorTaskStoreDelegate alloc] init];
  store_.delegate = delegate;
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      result;
  InterruptForTakeover(task_id_, result);

  EXPECT_FALSE(result.IsReady());
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kWaitingOnUser);
  EXPECT_NSEQ(HeaderPrimaryItemIdentifier(),
              kActuationHeaderPauseItemIdentifier);
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeMinimized).title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_HEADER_INPUT_NEEDED));
  ActuationWorklogItem* message = observer_.items.lastObject;
  EXPECT_EQ(message.style, ActuationWorklogItemStyle::kLabeledFreeform);
  EXPECT_NSEQ(message.title, l10n_util::GetNSString(
                                 IDS_IOS_GEMINI_ACTUATION_CLARIFICATION_TITLE));
  EXPECT_NSEQ(message.subtitle, @(kTakeoverMessage));
  ASSERT_NE(observer_.intervention, nil);
  EXPECT_EQ(observer_.intervention.type, ActuationInterventionType::kRow);
  ASSERT_EQ(observer_.intervention.actions.count, 1u);
  ActuationInterventionAction* take_over_action =
      observer_.intervention.actions[0];
  EXPECT_EQ(take_over_action.identifier,
            InterventionActionIdentifier::kTakeOver);
  EXPECT_NSEQ(
      take_over_action.title,
      l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TAKE_OVER_TASK_BUTTON));
  const NSUInteger count_before_take_over = observer_.items.count;
  EXPECT_EQ(delegate.takeoverStartCount, 0);

  [store_ resolveInterventionWithAction:take_over_action];
  EXPECT_EQ(delegate.takeoverStartCount, 1);
  ASSERT_EQ(observer_.items.count, count_before_take_over + 1);
  EXPECT_EQ(observer_.items[count_before_take_over - 1], message);
  ExpectUserResponseItem(
      observer_.items.lastObject,
      l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TAKE_OVER_TASK_BUTTON));
  ASSERT_NE(observer_.intervention, nil);
  EXPECT_EQ(observer_.intervention.type, ActuationInterventionType::kRow);
  ASSERT_EQ(observer_.intervention.actions.count, 1u);
  ActuationInterventionAction* give_back_action =
      observer_.intervention.actions[0];
  EXPECT_EQ(give_back_action.identifier,
            InterventionActionIdentifier::kContinue);
  EXPECT_NSEQ(
      give_back_action.title,
      l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_GIVE_BACK_TASK_BUTTON));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return actor_service_->GetActiveTaskState() == kPausedByActor &&
           [HeaderPrimaryItemIdentifier()
               isEqualToString:kActuationHeaderCloseItemIdentifier];
  }));
  EXPECT_FALSE(result.IsReady());

  // Tapping the stale "Take over task" action is a no-op during takeover.
  [store_ resolveInterventionWithAction:take_over_action];
  EXPECT_FALSE(result.IsReady());
  EXPECT_EQ(observer_.items.count, count_before_take_over + 1);

  [store_ resolveInterventionWithAction:give_back_action];
  EXPECT_EQ(observer_.intervention, nil);
  ASSERT_EQ(observer_.items.count, count_before_take_over + 2);
  ExpectUserResponseItem(
      observer_.items.lastObject,
      l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_GIVE_BACK_TASK_BUTTON));
  EXPECT_EQ(delegate.takeoverStartCount, 1);

  ASSERT_TRUE(result.Get().has_value());
  EXPECT_EQ(result.Get().value().reply.response(),
            actor::InterruptResponse::kTakeoverCompleted);
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kReflecting);
}

// Tests that the minimized header offers "View" until the user takes over, then
// the give back action of the intervention under the taking over status, and
// that resolving the header's action logs its full title as the user's response
// and resumes the task.
TEST_F(GeminiActorTaskStoreTest, TakeoverShowsGiveBackInMinimizedHeader) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      result;
  InterruptForTakeover(task_id_, result);

  ActuationHeaderContent* minimized =
      HeaderContent(ActuationWorklogDisplayModeMinimized);
  EXPECT_FALSE(minimized.interventionAction);
  ASSERT_EQ(minimized.secondaryItems.count, 1u);
  EXPECT_NSEQ(minimized.secondaryItems[0].identifier,
              kActuationHeaderViewItemIdentifier);

  [store_
      resolveInterventionWithAction:observer_.intervention.actions.firstObject];
  // Offered as soon as the intervention offers it, even though the takeover
  // start is posted.
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kWaitingOnUser);
  minimized = HeaderContent(ActuationWorklogDisplayModeMinimized);
  ASSERT_EQ(minimized.interventionAction,
            observer_.intervention.actions.firstObject);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return actor_service_->GetActiveTaskState() == kPausedByActor;
  }));
  minimized = HeaderContent(ActuationWorklogDisplayModeMinimized);
  EXPECT_NSEQ(minimized.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_HEADER_TAKING_OVER));
  EXPECT_NSEQ(minimized.subtitle, @(kTaskTitle));
  // Asserted since resolving a wrong action would hang on `result` below.
  ASSERT_EQ(minimized.interventionAction,
            observer_.intervention.actions.firstObject);
  ASSERT_EQ(minimized.secondaryItems.count, 1u);
  EXPECT_NSEQ(minimized.secondaryItems[0].identifier,
              kActuationHeaderInterventionActionItemIdentifier);
  EXPECT_NSEQ(minimized.secondaryItems[0].title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_HEADER_GIVE_BACK_BUTTON));
  EXPECT_FALSE(result.IsReady());

  [store_ resolveInterventionWithAction:minimized.interventionAction];
  EXPECT_EQ(observer_.intervention, nil);
  EXPECT_FALSE(
      HeaderContent(ActuationWorklogDisplayModeMinimized).interventionAction);
  ExpectUserResponseItem(
      observer_.items.lastObject,
      l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_GIVE_BACK_TASK_BUTTON));
  ASSERT_TRUE(result.Get().has_value());
  EXPECT_EQ(result.Get().value().reply.response(),
            actor::InterruptResponse::kTakeoverCompleted);
}

// Tests that requesting an immediate user takeover (unset prompt) skips
// appending a help-needed entry, immediately presents the give-back action in
// the worklog and minimized header, and completes when the user gives back
// control.
TEST_F(GeminiActorTaskStoreTest,
       TakeoverWithoutPromptShowsGiveBackImmediately) {
  AttachAndRegister();
  const NSUInteger item_count = observer_.items.count;

  __block std::optional<actor::InterventionDelegateResult<void>>
      completion_result;
  ActorTakeoverCallback completion_callback =
      ^(actor::InterventionDelegateResult<void> result) {
        completion_result = std::move(result);
      };

  [store_ actorTask:task_id_
      requestUserTakeoverWithPrompt:std::nullopt
                 completionCallback:completion_callback];

  EXPECT_FALSE(completion_result.has_value());
  EXPECT_EQ(observer_.items.count, item_count);

  ASSERT_NE(observer_.intervention, nil);
  EXPECT_EQ(observer_.intervention.type, ActuationInterventionType::kRow);
  ASSERT_EQ(observer_.intervention.actions.count, 1u);
  ActuationInterventionAction* give_back_action =
      observer_.intervention.actions[0];
  EXPECT_EQ(give_back_action.identifier,
            InterventionActionIdentifier::kContinue);
  EXPECT_NSEQ(
      give_back_action.title,
      l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_GIVE_BACK_TASK_BUTTON));

  ActuationHeaderContent* minimized =
      HeaderContent(ActuationWorklogDisplayModeMinimized);
  EXPECT_EQ(minimized.interventionAction, give_back_action);
  ASSERT_EQ(minimized.secondaryItems.count, 1u);
  EXPECT_NSEQ(minimized.secondaryItems[0].identifier,
              kActuationHeaderInterventionActionItemIdentifier);
  EXPECT_NSEQ(minimized.secondaryItems[0].title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_HEADER_GIVE_BACK_BUTTON));

  [store_ resolveInterventionWithAction:give_back_action];
  EXPECT_EQ(observer_.intervention, nil);
  EXPECT_FALSE(
      HeaderContent(ActuationWorklogDisplayModeMinimized).interventionAction);
  ASSERT_EQ(observer_.items.count, item_count + 1);
  ExpectUserResponseItem(
      observer_.items.lastObject,
      l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_GIVE_BACK_TASK_BUTTON));
  ASSERT_TRUE(completion_result.has_value());
  EXPECT_TRUE(completion_result->has_value());
}

// Tests that pausing during the takeover prompt (`kWaitingOnUser`) replaces the
// "Take over task" button with the paused intervention and resuming replies
// `kPausedAndResumed`.
TEST_F(GeminiActorTaskStoreTest, PauseDuringTakeoverPromptShowsResumeCard) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      result;
  InterruptForTakeover(task_id_, result);
  ASSERT_EQ(actor_service_->GetActiveTaskState(), kWaitingOnUser);
  ASSERT_NE(observer_.intervention, nil);
  EXPECT_EQ(observer_.intervention.actions.firstObject.identifier,
            InterventionActionIdentifier::kTakeOver);

  [store_ pauseTask];
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return actor_service_->GetActiveTaskState() == kPausedByUser &&
           IsTaskPausedIntervention(observer_.intervention);
  }));
  EXPECT_FALSE(result.IsReady());

  [store_
      resolveInterventionWithAction:observer_.intervention.actions.firstObject];
  ASSERT_TRUE(result.Get().has_value());
  EXPECT_EQ(result.Get().value().reply.response(),
            actor::InterruptResponse::kPausedAndResumed);
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kReflecting);
}

// Tests that stopping the task during the takeover prompt drops the "Take over
// task" button while keeping its message in the worklog.
TEST_F(GeminiActorTaskStoreTest, StopDiscardsPendingTakeoverPrompt) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      result;
  InterruptForTakeover(task_id_, result);
  ASSERT_EQ(actor_service_->GetActiveTaskState(), kWaitingOnUser);
  ASSERT_NE(observer_.intervention, nil);
  const NSUInteger item_count = observer_.items.count;
  ActuationWorklogItem* message = observer_.items.lastObject;

  [store_ stopTask];
  ASSERT_FALSE(result.Get().has_value());
  EXPECT_EQ(result.Get().error(), actor::InterventionError::kTaskWentAway);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer_.intervention == nil; }));
  ASSERT_EQ(observer_.items.count, item_count + 1);
  EXPECT_EQ(observer_.items[item_count - 1], message);
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_ENDED));
}

// Tests that a task update repeating the step before a takeover is still
// appended after the takeover message and the user's responses.
TEST_F(GeminiActorTaskStoreTest, TaskUpdateRepeatedAfterTakeoverAppends) {
  AttachAndRegister();
  ExecuteTool(kClick, @"Clicking button");
  const NSUInteger count_before_takeover = observer_.items.count;

  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      result;
  RequestTakeover(task_id_, result);
  [store_
      resolveInterventionWithAction:observer_.intervention.actions.firstObject];
  ASSERT_TRUE(result.Get().has_value());

  ExecuteTool(kClick, @"Clicking button");
  // The message, the take over and give back responses, then the update.
  EXPECT_EQ(observer_.items.count, count_before_takeover + 4);
  EXPECT_EQ(observer_.items.lastObject.style,
            ActuationWorklogItemStyle::kSimple);
  EXPECT_NSEQ(observer_.items.lastObject.title, @"Clicking button");
}

// Tests that stopping the task drops a pending takeover button while keeping
// its message and the "Take over task" response in the worklog.
TEST_F(GeminiActorTaskStoreTest, StopDiscardsPendingTakeover) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      result;
  RequestTakeover(task_id_, result);
  ASSERT_NE(observer_.intervention, nil);
  const NSUInteger item_count = observer_.items.count;
  ActuationWorklogItem* take_over_response = observer_.items.lastObject;
  ExpectUserResponseItem(
      take_over_response,
      l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TAKE_OVER_TASK_BUTTON));

  [store_ stopTask];
  ASSERT_FALSE(result.Get().has_value());
  EXPECT_EQ(result.Get().error(), actor::InterventionError::kTaskWentAway);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer_.intervention == nil; }));
  ASSERT_EQ(observer_.items.count, item_count + 1);
  EXPECT_EQ(observer_.items[item_count - 1], take_over_response);
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_ENDED));
}

// Tests that resolving an intervention with `nil` or an action from a previous
// intervention is ignored without resolving the active intervention.
TEST_F(GeminiActorTaskStoreTest, ResolveWithNilOrStaleActionIsNoOp) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      first_result;
  RequestTakeover(task_id_, first_result);
  ASSERT_NE(observer_.intervention, nil);
  ActuationInterventionAction* stale_action =
      observer_.intervention.actions.firstObject;
  [store_ resolveInterventionWithAction:stale_action];
  ASSERT_TRUE(first_result.Get().has_value());

  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      second_result;
  RequestTakeover(task_id_, second_result);
  ActuationInterventionData* active_intervention = observer_.intervention;
  ASSERT_NE(active_intervention, nil);

  [store_ resolveInterventionWithAction:nil];
  [store_ resolveInterventionWithAction:stale_action];
  EXPECT_EQ(observer_.intervention, active_intervention);
  actor::FlushCurrentSequence();
  EXPECT_FALSE(second_result.IsReady());
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kPausedByActor);

  [store_
      resolveInterventionWithAction:observer_.intervention.actions.firstObject];
  ASSERT_TRUE(second_result.Get().has_value());
  EXPECT_EQ(second_result.Get().value().reply.response(),
            actor::InterruptResponse::kTakeoverCompleted);
}

// Tests that pausing the task shows buttons resuming or ending the task, with
// the task paused item, and that tapping the resume button resumes the task,
// showing that the task continues.
TEST_F(GeminiActorTaskStoreTest, PauseShowsResumeCard) {
  AttachAndRegister();
  const NSUInteger item_count = observer_.items.count;
  actor_service_->PauseTask(task_id_);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer_.intervention != nil; }));
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kPausedByUser);

  // Drain remaining notifications before checking the entries.
  actor::FlushCurrentSequence();
  EXPECT_FALSE(observer_.state.actuationActive);
  ASSERT_EQ(observer_.items.count, item_count + 1);
  ActuationWorklogItem* paused_item = observer_.items.lastObject;
  EXPECT_EQ(paused_item.style, ActuationWorklogItemStyle::kLabeled);
  EXPECT_NSEQ(paused_item.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_PAUSED));
  EXPECT_EQ(paused_item.subtitle, nil);
  EXPECT_NSEQ(HeaderPrimaryItemIdentifier(),
              kActuationHeaderCloseItemIdentifier);
  EXPECT_TRUE(IsTaskPausedIntervention(observer_.intervention));
  EXPECT_NSEQ(observer_.intervention.actions[0].title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_RESUME_TASK_BUTTON));
  EXPECT_NSEQ(observer_.intervention.actions[1].title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_END_TASK_BUTTON));

  [store_ resolveInterventionWithAction:observer_.intervention.actions[0]];
  EXPECT_EQ(observer_.intervention, nil);
  ASSERT_EQ(observer_.items.count, item_count + 2);
  EXPECT_EQ(observer_.items[item_count], paused_item);
  EXPECT_EQ(observer_.items.lastObject.style,
            ActuationWorklogItemStyle::kLabeled);
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_CONTINUES));
  EXPECT_EQ(observer_.items.lastObject.subtitle, nil);
  // The resume is enqueued as a command.
  actor::FlushCurrentSequence();
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kReflecting);
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return observer_.state.actuationActive; }));
}

// Tests that the minimized header offers resuming the task paused by the user
// next to the close button, and that resolving the header's action resumes the
// task like the resume button.
TEST_F(GeminiActorTaskStoreTest, PauseShowsResumeInMinimizedHeader) {
  AttachAndRegister();
  actor_service_->PauseTask(task_id_);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer_.intervention != nil; }));
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kPausedByUser);
  // Drain remaining notifications before checking the header.
  actor::FlushCurrentSequence();

  ActuationHeaderContent* minimized =
      HeaderContent(ActuationWorklogDisplayModeMinimized);
  // Asserted since resolving a wrong action would not resume the task.
  ASSERT_EQ(minimized.interventionAction,
            observer_.intervention.actions.firstObject);
  ASSERT_EQ(minimized.secondaryItems.count, 1u);
  EXPECT_NSEQ(minimized.secondaryItems[0].identifier,
              kActuationHeaderInterventionActionItemIdentifier);
  EXPECT_NSEQ(minimized.secondaryItems[0].title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_HEADER_RESUME_BUTTON));
  EXPECT_NSEQ(minimized.primaryItem.identifier,
              kActuationHeaderCloseItemIdentifier);

  [store_ resolveInterventionWithAction:minimized.interventionAction];
  EXPECT_EQ(observer_.intervention, nil);
  EXPECT_FALSE(
      HeaderContent(ActuationWorklogDisplayModeMinimized).interventionAction);
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_CONTINUES));
  // The resume is enqueued as a command.
  actor::FlushCurrentSequence();
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kReflecting);
}

// Tests that the paused intervention and its unanswered task paused item are
// discarded when the task is resumed from outside the worklog.
TEST_F(GeminiActorTaskStoreTest, ResumeFromServiceDiscardsResumeCard) {
  AttachAndRegister();
  const NSUInteger item_count = observer_.items.count;
  actor_service_->PauseTask(task_id_);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer_.intervention != nil; }));
  ASSERT_EQ(observer_.items.count, item_count + 1);

  actor_service_->ResumeTask(task_id_);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer_.intervention == nil; }));
  EXPECT_EQ(actor_service_->GetActiveTaskState(), kReflecting);
  EXPECT_EQ(observer_.items.count, item_count);
}

// Tests that the paused intervention is discarded when the paused task stops,
// and its unanswered task paused item is replaced by the task ended item.
TEST_F(GeminiActorTaskStoreTest, StopDiscardsResumeCard) {
  AttachAndRegister();
  const NSUInteger item_count = observer_.items.count;
  actor_service_->PauseTask(task_id_);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer_.intervention != nil; }));

  [store_ stopTask];
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer_.intervention == nil; }));
  EXPECT_FALSE(observer_.state.actuationActive);
  ASSERT_EQ(observer_.items.count, item_count + 1);
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_ENDED));
}

// Tests that tapping the end button of the paused task stops it like the close
// button: the unanswered task paused item is replaced by the task ended item,
// without logging a user response.
TEST_F(GeminiActorTaskStoreTest, EndButtonStopsPausedTask) {
  AttachAndRegister();
  const NSUInteger item_count = observer_.items.count;
  FakeGeminiTaskStateObserver* observer = ObserveTaskState(task_id_);
  actor_service_->PauseTask(task_id_);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsTaskPausedIntervention(observer_.intervention); }));

  [store_ resolveInterventionWithAction:observer_.intervention.actions[1]];
  // Like the close button, the row stays until the task stops.
  EXPECT_TRUE(IsTaskPausedIntervention(observer_.intervention));
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_PAUSED));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.state == kCancelled; }));
  actor::FlushCurrentSequence();
  EXPECT_EQ(observer_.intervention, nil);
  EXPECT_FALSE(observer_.state.actuationActive);
  EXPECT_TRUE(observer_.state.terminal);
  ASSERT_EQ(observer_.items.count, item_count + 1);
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_ENDED));
}

// Tests that stopping the task drops a pending suggestion selection and its
// unanswered card without invoking its completion.
TEST_F(GeminiActorTaskStoreTest, StopDiscardsPendingSuggestionCard) {
  AttachAndRegister();
  const NSUInteger item_count = observer_.items.count;
  __block BOOL completion_called = NO;
  [store_ actorTask:task_id_
      selectFromSuggestions:@[ CreateCredentialSuggestion() ]
                   callback:^(actor::InterventionDelegateResult<
                              actor::SuggestionSelection> result) {
                     completion_called = YES;
                   }];
  ASSERT_NE(observer_.intervention, nil);
  ASSERT_EQ(observer_.items.count, item_count + 1);

  [store_ stopTask];
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer_.intervention == nil; }));
  EXPECT_EQ(observer_.suggestions, nil);
  // The card is replaced by the task ended item.
  ASSERT_EQ(observer_.items.count, item_count + 1);
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_ENDED));
  EXPECT_FALSE(completion_called);
}

// Tests that stopping the task drops a pending clarification but keeps its
// question in the worklog, replies `kTaskWentAway`, and ignores a late answer.
TEST_F(GeminiActorTaskStoreTest, StopDiscardsPendingClarification) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      result;
  RequestClarification(task_id_, result);
  ActuationInterventionData* input = observer_.intervention;
  ASSERT_NE(input, nil);
  const NSUInteger item_count = observer_.items.count;
  ActuationWorklogItem* question = observer_.items.lastObject;

  [store_ stopTask];
  ASSERT_FALSE(result.Get().has_value());
  EXPECT_EQ(result.Get().error(), actor::InterventionError::kTaskWentAway);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer_.intervention == nil; }));
  ASSERT_EQ(observer_.items.count, item_count + 1);
  EXPECT_EQ(observer_.items[item_count - 1], question);
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_ENDED));

  const NSUInteger update_count = observer_.updateCount;
  [store_ resolveIntervention:input withReply:@"Medium"];
  EXPECT_EQ(observer_.intervention, nil);
  EXPECT_EQ(observer_.items.count, item_count + 1);
  EXPECT_EQ(observer_.updateCount, update_count);
}

// Tests that a store registering on a task already paused shows the paused
// intervention and the task paused item.
TEST_F(GeminiActorTaskStoreTest, RegisterOnPausedTaskShowsResumeCard) {
  [store_ disconnect];
  actor_service_->PauseTask(task_id_);
  actor::FlushCurrentSequence();
  ASSERT_EQ(actor_service_->GetActiveTaskState(), kPausedByUser);

  store_ = [[GeminiActorTaskStore alloc] initWithTaskID:task_id_
                                           actorService:actor_service_];
  AttachAndRegister();
  ASSERT_NE(observer_.intervention, nil);
  EXPECT_TRUE(IsTaskPausedIntervention(observer_.intervention));
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_PAUSED));
}

// Tests that disconnecting with a pending intervention leaves the task waiting
// on the user instead of stopping it.
TEST_F(GeminiActorTaskStoreTest, DisconnectKeepsTaskWaitingOnUser) {
  AttachAndRegister();
  ASSERT_EQ(RequestConfirmation(task_id_), std::nullopt);
  ASSERT_NE(observer_.intervention, nil);
  FakeGeminiTaskStateObserver* observer = ObserveTaskState(task_id_);

  [store_ disconnect];
  actor::FlushCurrentSequence();

  EXPECT_EQ(observer.state, kWaitingOnUser);
}

// Tests that disconnecting clears the state and releases the intervention
// delegate, so a later confirmation interrupt is rejected.
TEST_F(GeminiActorTaskStoreTest, DisconnectClearsInterventionDelegate) {
  AttachAndRegister();

  [store_ disconnect];
  EXPECT_EQ(store_.state, nil);
  EXPECT_EQ(RequestConfirmation(task_id_),
            base::unexpected(actor::InterventionError::kTaskRejected));
}

// Tests that stopping the task cancels it, and is a no-op once disconnected.
TEST_F(GeminiActorTaskStoreTest, StopTaskCancelsTask) {
  AttachAndRegister();
  FakeGeminiTaskStateObserver* observer = ObserveTaskState(task_id_);

  [store_ disconnect];
  [store_ stopTask];
  actor::FlushCurrentSequence();
  EXPECT_EQ(observer.state, kInit);

  store_ = [[GeminiActorTaskStore alloc] initWithTaskID:task_id_
                                           actorService:actor_service_];
  [store_ stopTask];
  actor::FlushCurrentSequence();
  EXPECT_EQ(observer.state, kCancelled);
}

// Tests that pausing the task while a confirmation is pending replaces its
// intervention with the paused intervention.
TEST_F(GeminiActorTaskStoreTest, PauseTaskWhileConfirmingShowsResumeCard) {
  AttachAndRegister();
  ASSERT_EQ(RequestConfirmation(task_id_), std::nullopt);
  ASSERT_EQ(observer_.intervention.type, ActuationInterventionType::kRow);
  ASSERT_NSEQ(HeaderPrimaryItemIdentifier(),
              kActuationHeaderPauseItemIdentifier);

  [store_ pauseTask];
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return [HeaderPrimaryItemIdentifier()
        isEqualToString:kActuationHeaderCloseItemIdentifier];
  }));

  EXPECT_EQ(actor_service_->GetActiveTaskState(), kPausedByUser);
  EXPECT_TRUE(IsTaskPausedIntervention(observer_.intervention));
}

// Tests that pausing the task after disconnecting is a no-op.
TEST_F(GeminiActorTaskStoreTest, PauseTaskAfterDisconnectIsNoOp) {
  AttachAndRegister();
  FakeGeminiTaskStateObserver* observer = ObserveTaskState(task_id_);

  [store_ disconnect];
  [store_ pauseTask];
  actor::FlushCurrentSequence();

  EXPECT_NE(observer.state, kPausedByUser);
  EXPECT_NE(actor_service_->GetActiveTaskState(), kPausedByUser);
}

// Tests the navigation confirmation flow when the user taps "Continue task".
TEST_F(GeminiActorTaskStoreTest, NavigationConfirmationContinue) {
  AttachAndRegister();
  const NSUInteger item_count = observer_.items.count;
  __block std::optional<actor::InterventionDelegateResult<bool>> result;
  [store_ actorTask:task_id_
      requestNavigationConfirmationForDomain:@"healthequity.com"
                                    callback:^(
                                        actor::InterventionDelegateResult<bool>
                                            callback_result) {
                                      result = callback_result;
                                    }];

  ASSERT_EQ(observer_.items.count, item_count + 1);
  ActuationWorklogItem* item = observer_.items.lastObject;
  ASSERT_NE(item, nil);
  EXPECT_EQ(item.style, ActuationWorklogItemStyle::kLabeled);
  EXPECT_NSEQ(item.title,
              l10n_util::GetNSStringF(
                  IDS_IOS_ACTOR_WORKLOG_NAVIGATION_CONFIRMATION_TITLE,
                  u"healthequity.com"));
  EXPECT_NSEQ(item.subtitle,
              l10n_util::GetNSString(
                  IDS_IOS_ACTOR_WORKLOG_NAVIGATION_CONFIRMATION_SUBTITLE));

  ASSERT_NE(observer_.intervention, nil);
  EXPECT_EQ(observer_.intervention.type, ActuationInterventionType::kRow);
  ASSERT_EQ(observer_.intervention.actions.count, 2u);
  EXPECT_EQ(observer_.intervention.actions[0].identifier,
            InterventionActionIdentifier::kDecline);
  EXPECT_EQ(observer_.intervention.actions[1].identifier,
            InterventionActionIdentifier::kContinue);

  // Tap "Continue task" (index 1). The answered entry stays in the worklog,
  // followed by the user's response.
  NSString* continue_title = observer_.intervention.actions[1].title;
  EXPECT_NSEQ(
      continue_title,
      l10n_util::GetNSString(
          IDS_IOS_ACTOR_WORKLOG_NAVIGATION_CONFIRMATION_CONTINUE_BUTTON));
  [store_ resolveInterventionWithAction:observer_.intervention.actions[1]];
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(*result, base::ok(true));
  EXPECT_EQ(observer_.intervention, nil);
  ASSERT_EQ(observer_.items.count, item_count + 2);
  EXPECT_EQ(observer_.items[item_count], item);
  ExpectUserResponseItem(observer_.items.lastObject, continue_title);
}

// Tests the navigation confirmation flow when the user taps "Don't use this
// site".
TEST_F(GeminiActorTaskStoreTest, NavigationConfirmationDecline) {
  AttachAndRegister();
  const NSUInteger item_count = observer_.items.count;
  __block std::optional<actor::InterventionDelegateResult<bool>> result;
  [store_ actorTask:task_id_
      requestNavigationConfirmationForDomain:@"healthequity.com"
                                    callback:^(
                                        actor::InterventionDelegateResult<bool>
                                            callback_result) {
                                      result = callback_result;
                                    }];

  ASSERT_EQ(observer_.items.count, item_count + 1);
  ASSERT_NE(observer_.intervention, nil);
  ASSERT_EQ(observer_.intervention.actions.count, 2u);

  // Tap "Don't use this site" (index 0). The answered entry stays in the
  // worklog, followed by the user's response.
  NSString* decline_title = observer_.intervention.actions[0].title;
  [store_ resolveInterventionWithAction:observer_.intervention.actions[0]];
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(*result, base::ok(false));
  EXPECT_EQ(observer_.intervention, nil);
  ASSERT_EQ(observer_.items.count, item_count + 2);
  ExpectUserResponseItem(observer_.items.lastObject, decline_title);
}

// Tests that stopping the task drops a pending navigation confirmation and
// removes its unanswered worklog entry without invoking its callback.
TEST_F(GeminiActorTaskStoreTest,
       StopDiscardsPendingNavigationConfirmationEntry) {
  AttachAndRegister();
  const NSUInteger item_count = observer_.items.count;
  __block BOOL callback_called = NO;
  [store_ actorTask:task_id_
      requestNavigationConfirmationForDomain:@"healthequity.com"
                                    callback:^(
                                        actor::InterventionDelegateResult<
                                            bool>) {
                                      callback_called = YES;
                                    }];
  ASSERT_NE(observer_.intervention, nil);
  ASSERT_EQ(observer_.items.count, item_count + 1);

  [store_ stopTask];
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer_.intervention == nil; }));
  // The unanswered confirmation entry is removed and replaced by the task ended
  // item.
  ASSERT_EQ(observer_.items.count, item_count + 1);
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_ENDED));
  EXPECT_FALSE(callback_called);
}

// Tests that pausing the task drops a pending navigation confirmation and
// removes its unanswered worklog entry without invoking its callback.
TEST_F(GeminiActorTaskStoreTest,
       PauseDiscardsPendingNavigationConfirmationEntry) {
  AttachAndRegister();
  const NSUInteger item_count = observer_.items.count;
  __block BOOL callback_called = NO;
  [store_ actorTask:task_id_
      requestNavigationConfirmationForDomain:@"healthequity.com"
                                    callback:^(
                                        actor::InterventionDelegateResult<
                                            bool>) {
                                      callback_called = YES;
                                    }];
  ASSERT_NE(observer_.intervention, nil);
  ASSERT_EQ(observer_.items.count, item_count + 1);

  [store_ pauseTask];
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return [HeaderPrimaryItemIdentifier()
        isEqualToString:kActuationHeaderCloseItemIdentifier];
  }));
  EXPECT_TRUE(IsTaskPausedIntervention(observer_.intervention));
  // The unanswered confirmation entry is replaced by the task paused item.
  ASSERT_EQ(observer_.items.count, item_count + 1);
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_PAUSED));
  EXPECT_FALSE(callback_called);
}

// Tests that a takeover prompt repeated after resuming from outside the worklog
// is not duplicated, while a consecutive takeover prompt with a different
// message is appended.
TEST_F(GeminiActorTaskStoreTest, RepeatedTakeoverMessageIsNotDuplicated) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      paused_result;
  InterruptForTakeover(task_id_, paused_result);
  const NSUInteger item_count = observer_.items.count;
  ActuationWorklogItem* message = observer_.items.lastObject;

  actor_service_->PauseTask(task_id_);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return actor_service_->GetActiveTaskState() == kPausedByUser; }));
  actor_service_->ResumeTask(task_id_);
  ASSERT_TRUE(paused_result.Get().has_value());
  ASSERT_EQ(paused_result.Get().value().reply.response(),
            actor::InterruptResponse::kPausedAndResumed);

  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      repeated_result;
  InterruptForTakeover(task_id_, repeated_result);
  EXPECT_EQ(observer_.items.count, item_count);
  EXPECT_EQ(observer_.items.lastObject, message);
  ASSERT_NE(observer_.intervention, nil);
  EXPECT_EQ(observer_.intervention.actions.firstObject.identifier,
            InterventionActionIdentifier::kTakeOver);

  // Pause and resume externally again so the prior message stays last with no
  // intervening user response.
  actor_service_->PauseTask(task_id_);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return actor_service_->GetActiveTaskState() == kPausedByUser; }));
  actor_service_->ResumeTask(task_id_);
  ASSERT_TRUE(repeated_result.Get().has_value());
  ASSERT_EQ(repeated_result.Get().value().reply.response(),
            actor::InterruptResponse::kPausedAndResumed);

  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      other_result;
  actor_service_->InterruptTask(
      task_id_, actor::TakeoverInterrupt{.message = "Solve the captcha"},
      other_result.GetCallback());
  // Deliver the interrupt and its posted `kWaitingOnUser` state update.
  actor::FlushCurrentSequence();
  EXPECT_EQ(observer_.items.count, item_count + 1);
  EXPECT_NSEQ(observer_.items.lastObject.subtitle, @"Solve the captcha");
}

// Tests that a confirmation prompt repeated after resuming from outside the
// worklog is not duplicated, and stopping the task keeps it before task ended.
TEST_F(GeminiActorTaskStoreTest,
       RepeatedConfirmationMessageIsNotDuplicatedAndKeptOnStop) {
  AttachAndRegister();
  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      paused_result;
  actor_service_->InterruptTask(
      task_id_, actor::ConfirmationInterrupt{.message = kConfirmationMessage},
      paused_result.GetCallback());
  // Deliver the interrupt and its posted `kWaitingOnUser` state update.
  actor::FlushCurrentSequence();
  const NSUInteger item_count = observer_.items.count;
  ActuationWorklogItem* message = observer_.items.lastObject;

  actor_service_->PauseTask(task_id_);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return actor_service_->GetActiveTaskState() == kPausedByUser; }));
  actor_service_->ResumeTask(task_id_);
  ASSERT_TRUE(paused_result.Get().has_value());
  ASSERT_EQ(paused_result.Get().value().reply.response(),
            actor::InterruptResponse::kPausedAndResumed);

  base::test::TestFuture<actor::InterventionResult<actor::InterruptTaskResult>>
      repeated_result;
  actor_service_->InterruptTask(
      task_id_, actor::ConfirmationInterrupt{.message = kConfirmationMessage},
      repeated_result.GetCallback());
  // Deliver the interrupt and its posted `kWaitingOnUser` state update.
  actor::FlushCurrentSequence();
  EXPECT_EQ(observer_.items.count, item_count);
  EXPECT_EQ(observer_.items.lastObject, message);
  ASSERT_NE(observer_.intervention, nil);

  [store_ stopTask];
  ASSERT_FALSE(repeated_result.Get().has_value());
  EXPECT_EQ(repeated_result.Get().error(),
            actor::InterventionError::kTaskWentAway);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer_.intervention == nil; }));
  ASSERT_EQ(observer_.items.count, item_count + 1);
  EXPECT_EQ(observer_.items[item_count - 1], message);
  EXPECT_NSEQ(observer_.items.lastObject.title,
              l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_TASK_ENDED));
}

// Tests that late async favicon completions arriving after cancelling a
// suggestion selection or disconnecting the store are ignored.
TEST_F(GeminiActorTaskStoreTest,
       SelectFromCredentialsIgnoresLateFaviconAfterCancelAndDisconnect) {
  AttachAndRegister();

  FakeStoreFaviconDataSource* favicon_source1 =
      [[FakeStoreFaviconDataSource alloc] init];
  favicon_source1.icon = [[UIImage alloc] init];
  ActorFormSuggestion* suggestion1 =
      CreateCredentialSuggestion(u"user1@example.com", u"example.com");
  suggestion1.faviconDataSource = favicon_source1;

  [store_ actorTask:task_id_
      selectFromSuggestions:@[ suggestion1 ]
                   callback:DoNothingSuggestionCallback()];
  [store_ actorTaskDidCancelSuggestionSelection:task_id_];
  const NSUInteger item_count_after_cancel = observer_.items.count;
  const NSUInteger update_count_after_cancel = observer_.updateCount;

  [favicon_source1 completeLoad];
  EXPECT_EQ(observer_.items.count, item_count_after_cancel);
  EXPECT_EQ(observer_.updateCount, update_count_after_cancel);

  FakeStoreFaviconDataSource* favicon_source2 =
      [[FakeStoreFaviconDataSource alloc] init];
  favicon_source2.icon = [[UIImage alloc] init];
  ActorFormSuggestion* suggestion2 =
      CreateCredentialSuggestion(u"user2@example.com", u"example.com");
  suggestion2.faviconDataSource = favicon_source2;

  [store_ actorTask:task_id_
      selectFromSuggestions:@[ suggestion2 ]
                   callback:DoNothingSuggestionCallback()];
  [store_ disconnect];
  const NSUInteger update_count_after_disconnect = observer_.updateCount;

  [favicon_source2 completeLoad];
  EXPECT_EQ(observer_.updateCount, update_count_after_disconnect);
  EXPECT_EQ(store_.state, nil);
}

// Tests that replacing a pending suggestion card is ignored when it is no
// longer the last entry, while cancelling still removes it by identity.
TEST_F(GeminiActorTaskStoreTest,
       SelectSuggestionIgnoredWhenCardIsNotLastEntry) {
  AttachAndRegister();

  // `favicon_source1` belongs to index 0 (the initially selected suggestion).
  FakeStoreFaviconDataSource* favicon_source1 =
      [[FakeStoreFaviconDataSource alloc] init];
  favicon_source1.icon = [[UIImage alloc] init];
  ActorFormSuggestion* suggestion1 =
      CreateCredentialSuggestion(u"user1@example.com", u"example.com");
  suggestion1.faviconDataSource = favicon_source1;
  ActorFormSuggestion* suggestion2 =
      CreateCredentialSuggestion(u"user2@example.com", u"example.com");

  [store_ actorTask:task_id_
      selectFromSuggestions:@[ suggestion1, suggestion2 ]
                   callback:DoNothingSuggestionCallback()];
  ActuationWorklogItem* initial_card = observer_.items.lastObject;
  ASSERT_NE(initial_card, nil);

  ExecuteTool(kClick, @"New step");
  const NSUInteger item_count = observer_.items.count;
  const NSUInteger update_count = observer_.updateCount;
  ActuationWorklogItem* trailing_step = observer_.items.lastObject;

  [store_ selectSuggestionAtIndex:1];
  EXPECT_EQ(observer_.updateCount, update_count);
  EXPECT_EQ(observer_.items.count, item_count);
  EXPECT_EQ(observer_.selectedSuggestionIndex, 0);
  EXPECT_EQ(observer_.suggestionsItem, initial_card);
  EXPECT_EQ(observer_.items.lastObject, trailing_step);

  [favicon_source1 completeLoad];
  EXPECT_EQ(observer_.updateCount, update_count);
  EXPECT_EQ(observer_.items.count, item_count);
  EXPECT_EQ(observer_.selectedSuggestionIndex, 0);
  EXPECT_EQ(observer_.suggestionsItem, initial_card);
  EXPECT_EQ(observer_.items.lastObject, trailing_step);

  [store_ actorTaskDidCancelSuggestionSelection:task_id_];
  EXPECT_EQ(observer_.intervention, nil);
  EXPECT_EQ(observer_.suggestions, nil);
  ASSERT_EQ(observer_.items.count, item_count - 1);
  EXPECT_EQ(observer_.items.lastObject, trailing_step);
}

// Tests that the store preserves consecutive identical user responses,
// deduplicates consecutive identical help-needed prompts, and appends a
// consecutive help-needed prompt with a different subtitle.
TEST_F(
    GeminiActorTaskStoreTest,
    DelegatePreservesConsecutiveIdenticalUserResponsesAndDeduplicatesHelpNeeded) {
  AttachAndRegister();
  const NSUInteger initial_count = observer_.state.entries.count;
  TestGeminiIntervention* intervention = [[TestGeminiIntervention alloc] init];
  [store_ setPendingIntervention:intervention];

  ActuationWorklogEntry* first_reply =
      [store_ intervention:intervention
          appendEntryWithItem:ActuationWorklogItemForUserResponse(@"Yes")];
  ActuationWorklogEntry* second_reply =
      [store_ intervention:intervention
          appendEntryWithItem:ActuationWorklogItemForUserResponse(@"Yes")];
  ASSERT_NE(first_reply, nil);
  ASSERT_NE(second_reply, nil);
  EXPECT_NE(first_reply, second_reply);

  NSString* title =
      l10n_util::GetNSString(IDS_IOS_GEMINI_ACTUATION_CLARIFICATION_TITLE);
  ActuationWorklogEntry* first_prompt =
      [store_ intervention:intervention
          appendEntryWithItem:ActuationWorklogItemForClarification(
                                  title, @"Which size?")];
  ActuationWorklogEntry* duplicate_prompt =
      [store_ intervention:intervention
          appendEntryWithItem:ActuationWorklogItemForClarification(
                                  title, @"Which size?")];
  ActuationWorklogEntry* other_prompt =
      [store_ intervention:intervention
          appendEntryWithItem:ActuationWorklogItemForClarification(
                                  title, @"Which color?")];
  ASSERT_NE(first_prompt, nil);
  EXPECT_EQ(duplicate_prompt, nil);
  ASSERT_NE(other_prompt, nil);
  EXPECT_NE(other_prompt, first_prompt);

  [store_ interventionDidChange:intervention];
  ASSERT_EQ(observer_.state.entries.count, initial_count + 4);
  EXPECT_EQ(observer_.state.entries[initial_count], first_reply);
  EXPECT_EQ(observer_.state.entries[initial_count + 1], second_reply);
  EXPECT_EQ(observer_.state.entries[initial_count + 2], first_prompt);
  EXPECT_EQ(observer_.state.entries[initial_count + 3], other_prompt);
}

// Tests that stopped and non-pending interventions cannot mutate the store or
// publish, and that empty-list replacements and unknown removals are no-ops.
TEST_F(GeminiActorTaskStoreTest,
       StoppedAndNonPendingInterventionCannotMutateStore) {
  TestGeminiIntervention* unstarted = [[TestGeminiIntervention alloc] init];
  [unstarted stop];
  [unstarted stop];

  TestGeminiIntervention* first = [[TestGeminiIntervention alloc] init];
  [store_ setPendingIntervention:first];
  ActuationWorklogEntry* unknown = [[ActuationWorklogEntry alloc]
      initWithItem:[ActuationWorklogItem simpleItemWithTitle:@"Unknown"]
              chip:nil];
  // `_entries` is empty before registration because `TestGeminiIntervention`
  // adds no entry on start.
  EXPECT_EQ([store_ intervention:first
                    replaceEntry:unknown
                        withItem:[ActuationWorklogItem
                                     simpleItemWithTitle:@"Replacement"]],
            nil);
  [store_ intervention:first removeEntry:unknown];

  AttachAndRegister();
  ActuationWorklogEntry* live_entry =
      [store_ intervention:first
          appendEntryWithItem:ActuationWorklogItemForUserResponse(@"Saved")];
  ASSERT_NE(live_entry, nil);
  [store_ intervention:first removeEntry:unknown];
  [store_ interventionDidChange:first];
  const NSUInteger item_count = observer_.state.entries.count;

  TestGeminiIntervention* second = [[TestGeminiIntervention alloc] init];
  [store_ setPendingIntervention:second];
  const NSUInteger update_count = observer_.updateCount;

  EXPECT_EQ(
      [store_ intervention:first
          appendEntryWithItem:ActuationWorklogItemForUserResponse(@"Late")],
      nil);
  [store_ intervention:first removeEntry:live_entry];
  EXPECT_EQ([store_ intervention:first
                    replaceEntry:live_entry
                        withItem:ActuationWorklogItemForUserResponse(@"Late")],
            nil);
  [store_ interventionDidChange:first];
  EXPECT_EQ(observer_.updateCount, update_count);

  [store_ interventionDidChange:second];
  ASSERT_EQ(observer_.state.entries.count, item_count);
  EXPECT_EQ(observer_.state.entries.lastObject, live_entry);
  [first stop];

  [store_ disconnect];
  const NSUInteger update_count_after_disconnect = observer_.updateCount;
  EXPECT_EQ(
      [store_ intervention:second
          appendEntryWithItem:ActuationWorklogItemForUserResponse(@"Late")],
      nil);
  [store_ intervention:second removeEntry:live_entry];
  EXPECT_EQ([store_ intervention:second
                    replaceEntry:live_entry
                        withItem:ActuationWorklogItemForUserResponse(@"Late")],
            nil);
  [store_ interventionDidChange:second];
  EXPECT_EQ(observer_.updateCount, update_count_after_disconnect);
  EXPECT_EQ(store_.state, nil);
}

// Fixture providing an unbound `store_` so tests can drive
// `ActorTaskUpdatesObserver` callbacks directly without competing snapshots
// from `actor_service_`.
class GeminiActorTaskStoreDomainTest : public GeminiActorTaskStoreTest {
 protected:
  void SetUp() override {
    GeminiActorTaskStoreTest::SetUp();
    [store_ disconnect];
    store_ = [[GeminiActorTaskStore alloc] initWithTaskID:task_id_
                                             actorService:nullptr];
    [store_ addObserver:observer_];
  }
};

// Tests that the compact and expanded headers show the formatted domain of the
// first live controlled WebState and update on navigation notifications, while
// the minimized header continues to show the latest task update.
TEST_F(GeminiActorTaskStoreDomainTest, TracksControlledWebState) {
  web::FakeWebState web_state;
  web_state.SetCurrentURL(GURL("https://www.example.com/movies/1"));
  [store_ didRegisterAsObserverForTaskID:task_id_
                               taskTitle:@(kTaskTitle)
                              taskUpdate:@"Finding theaters"
                            currentState:kActing
                               webStates:{nullptr, web_state.GetWeakPtr()}];

  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeMinimized).subtitle,
              @"Finding theaters");
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeCompact).subtitle,
              @"example.com");
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeExpanded).subtitle,
              @"example.com");

  // Same-domain navigations do not trigger redundant updates.
  const NSUInteger updates_before = observer_.updateCount;
  web_state.SetCurrentURL(GURL("https://www.example.com/checkout"));
  [store_ actorTaskWithID:task_id_ didNavigateWebState:web_state.GetWeakPtr()];
  EXPECT_EQ(observer_.updateCount, updates_before);

  // Cross-domain navigations update the subtitle and preserve non-trivial
  // subdomains.
  web_state.SetCurrentURL(GURL("https://checkout.example.com/pay"));
  [store_ actorTaskWithID:task_id_ didNavigateWebState:web_state.GetWeakPtr()];
  EXPECT_EQ(observer_.updateCount, updates_before + 1);
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeCompact).subtitle,
              @"checkout.example.com");

  // Non-HTTP(S) URLs clear the domain subtitle.
  web_state.SetCurrentURL(GURL("about:blank"));
  [store_ actorTaskWithID:task_id_ didNavigateWebState:web_state.GetWeakPtr()];
  EXPECT_EQ(HeaderContent(ActuationWorklogDisplayModeCompact).subtitle, nil);
}

// Tests that the store adopts the first live added WebState, switches to
// another controlled WebState only when a tool executes on it, handles null or
// invalidated weak pointers safely, and freezes the domain on terminal states.
TEST_F(GeminiActorTaskStoreDomainTest, SwitchesTabsAndHandlesLifecycle) {
  web::FakeWebState first_tab;
  first_tab.SetCurrentURL(GURL("https://first.example.com/"));
  std::optional<web::FakeWebState> second_tab(std::in_place);
  second_tab->SetCurrentURL(GURL("https://second.example.com/"));
  [store_ didRegisterAsObserverForTaskID:task_id_
                               taskTitle:@(kTaskTitle)
                              taskUpdate:nil
                            currentState:kActing
                               webStates:{}];
  EXPECT_EQ(HeaderContent(ActuationWorklogDisplayModeCompact).subtitle, nil);

  // Invalidated and subsequent added tabs are ignored once a tab is tracked.
  [store_ actorTaskWithID:task_id_ didAddWebState:nullptr];
  EXPECT_EQ(HeaderContent(ActuationWorklogDisplayModeCompact).subtitle, nil);
  [store_ actorTaskWithID:task_id_ didAddWebState:first_tab.GetWeakPtr()];
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeCompact).subtitle,
              @"first.example.com");
  [store_ actorTaskWithID:task_id_ didAddWebState:second_tab->GetWeakPtr()];
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeCompact).subtitle,
              @"first.example.com");

  // Navigations on an untracked tab, null WebStates (non-tab tools or another
  // destroyed tab), and repeat tool calls on the same tab keep the domain
  // without publishing redundant updates.
  const NSUInteger updates_before_same_tab = observer_.updateCount;
  second_tab->SetCurrentURL(GURL("https://updated-second.example.com/"));
  [store_ actorTaskWithID:task_id_
      didNavigateWebState:second_tab->GetWeakPtr()];
  [store_ actorTaskWithID:task_id_ didNavigateWebState:nullptr];
  [store_ actorTaskWithID:task_id_
          willExecuteTool:actor::ToolType::kWait
               taskUpdate:nil
               onWebState:nullptr];
  [store_ actorTaskWithID:task_id_
          willExecuteTool:actor::ToolType::kClick
               taskUpdate:nil
               onWebState:first_tab.GetWeakPtr()];
  EXPECT_EQ(observer_.updateCount, updates_before_same_tab);
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeCompact).subtitle,
              @"first.example.com");

  // Targeting the second tab switches the displayed domain to its current URL.
  [store_ actorTaskWithID:task_id_
          willExecuteTool:actor::ToolType::kClick
               taskUpdate:nil
               onWebState:second_tab->GetWeakPtr()];
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeCompact).subtitle,
              @"updated-second.example.com");

  // An invalidated navigation callback is ignored and keeps the last known
  // domain, while a subsequent live tab can be adopted once the tracked tab is
  // gone.
  base::WeakPtr<web::WebState> weak_second_tab = second_tab->GetWeakPtr();
  second_tab.reset();
  const NSUInteger updates_before_destroyed = observer_.updateCount;
  [store_ actorTaskWithID:task_id_ didNavigateWebState:weak_second_tab];
  EXPECT_EQ(observer_.updateCount, updates_before_destroyed);
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeCompact).subtitle,
              @"updated-second.example.com");

  [store_ actorTaskWithID:task_id_ didAddWebState:first_tab.GetWeakPtr()];
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeCompact).subtitle,
              @"first.example.com");

  // Entering a terminal state preserves the final domain.
  [store_ actorTaskWithID:task_id_ didChangeState:kFinished fromState:kActing];
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeCompact).subtitle,
              @"first.example.com");
}

// Tests that registering on an already-terminal task captures the initial
// domain in the compact and expanded headers.
TEST_F(GeminiActorTaskStoreDomainTest, CapturesDomainWhenRegisteredTerminal) {
  web::FakeWebState web_state;
  web_state.SetCurrentURL(GURL("https://final.example.com/"));
  [store_ didRegisterAsObserverForTaskID:task_id_
                               taskTitle:@(kTaskTitle)
                              taskUpdate:nil
                            currentState:kFinished
                               webStates:{web_state.GetWeakPtr()}];
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeCompact).subtitle,
              @"final.example.com");
  EXPECT_NSEQ(HeaderContent(ActuationWorklogDisplayModeExpanded).subtitle,
              @"final.example.com");
}

}  // namespace
