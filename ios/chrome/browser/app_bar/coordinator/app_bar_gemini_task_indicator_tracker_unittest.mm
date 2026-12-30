// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/app_bar/coordinator/app_bar_gemini_task_indicator_tracker.h"

#import <memory>
#import <utility>
#import <vector>

#import "base/memory/raw_ptr.h"
#import "base/test/scoped_feature_list.h"
#import "components/actor/core/task_source_info.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_constants.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service_factory.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_options.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_updates_observer.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_test_utils.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

@interface AppBarGeminiTaskIndicatorTracker (Testing) <ActorTaskUpdatesObserver>
@end

// Records every state emitted through
// `AppBarGeminiTaskIndicatorTrackerDelegate`.
@interface FakeAppBarGeminiTaskIndicatorTrackerDelegate
    : NSObject <AppBarGeminiTaskIndicatorTrackerDelegate>
@property(nonatomic, readonly)
    const std::vector<AppBarGeminiTaskIndicatorState>& recordedStates;
- (void)clearRecordedStates;
@end

@implementation FakeAppBarGeminiTaskIndicatorTrackerDelegate {
  std::vector<AppBarGeminiTaskIndicatorState> _recordedStates;
}

#pragma mark - Public Properties

- (const std::vector<AppBarGeminiTaskIndicatorState>&)recordedStates {
  return _recordedStates;
}

#pragma mark - Public

- (void)clearRecordedStates {
  _recordedStates.clear();
}

#pragma mark - AppBarGeminiTaskIndicatorTrackerDelegate

- (void)appBarGeminiTaskIndicatorTrackerDidChangeState:
    (AppBarGeminiTaskIndicatorTracker*)tracker {
  _recordedStates.push_back(tracker.state);
}

@end

namespace {

using State = AppBarGeminiTaskIndicatorState;
using actor::ActorTaskId;
using actor::ActorTaskState;
using actor::ActorTaskStoppedReason;
using Client = actor::TaskSourceInfo::Client;

// Tests the tracker with a real `ActorService` and its posted notifications.
class AppBarGeminiTaskIndicatorTrackerTest : public PlatformTest {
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
    tracker_ = [[AppBarGeminiTaskIndicatorTracker alloc]
        initWithActorService:actor_service_];
    delegate_ = [[FakeAppBarGeminiTaskIndicatorTrackerDelegate alloc] init];
    tracker_.delegate = delegate_;
    actor::FlushCurrentSequence();
  }

  void TearDown() override {
    [tracker_ disconnect];
    tracker_ = nil;
    actor_service_ = nullptr;
    PlatformTest::TearDown();
  }

  // Enqueues creation without delivering the start notification.
  ActorTaskId CreateTask(Client client = Client::kGlic) {
    return actor_service_->CreateTask(
        actor::ActorTaskOptions("Test task", actor::TaskSourceInfo(client),
                                policy_checker_.GetWeakPtr()));
  }

  // Starts a task and delivers its initial state.
  ActorTaskId StartTask(Client client = Client::kGlic) {
    const ActorTaskId task_id = CreateTask(client);
    actor::FlushCurrentSequence();
    return task_id;
  }

  // Stops a task and delivers its final state and stop notification.
  void StopTask(ActorTaskId task_id, ActorTaskStoppedReason reason) {
    actor_service_->StopTask(task_id, reason);
    actor::FlushCurrentSequence();
  }

  // Simulates a state change without executing a tool or prompting the user.
  void ChangeTaskState(ActorTaskId task_id, ActorTaskState state) {
    [tracker_ actorTaskWithID:task_id
               didChangeState:state
                    fromState:ActorTaskState::kActing];
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_;
  actor::NullEnterprisePolicyChecker policy_checker_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<actor::ActorService> actor_service_ = nullptr;
  AppBarGeminiTaskIndicatorTracker* tracker_;
  FakeAppBarGeminiTaskIndicatorTrackerDelegate* delegate_;
};

// Tests that the tracker receives both lifecycle and per-task updates.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest, TestTaskLifecycle) {
  const ActorTaskId task_id = StartTask();
  ASSERT_EQ(tracker_.state, State::kRunning);
  actor_service_->PauseTask(task_id);
  actor::FlushCurrentSequence();
  EXPECT_EQ(tracker_.state, State::kNone);
  actor_service_->ResumeTask(task_id);
  actor::FlushCurrentSequence();
  EXPECT_EQ(tracker_.state, State::kRunning);
  StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  EXPECT_EQ(tracker_.state, State::kNone);
}

// Tests that a task already stopping when its start event arrives never spins.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest, TestStopBeforeStartNotification) {
  const ActorTaskId task_id = CreateTask();
  // Runs creation but leaves the start notification queued.
  actor::RunAlreadyPostedTasks();
  ASSERT_TRUE(actor_service_->GetActiveTaskState().has_value());
  StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  EXPECT_TRUE(delegate_.recordedStates.empty());
  EXPECT_EQ(tracker_.state, State::kNone);
}

// Tests that disconnecting stops notifications for current and future tasks.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest, TestDisconnectStopsObserving) {
  const ActorTaskId task_id = StartTask();
  ASSERT_EQ(tracker_.state, State::kRunning);
  [tracker_ disconnect];
  [delegate_ clearRecordedStates];
  actor_service_->PauseTask(task_id);
  actor::FlushCurrentSequence();
  StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  StartTask();
  EXPECT_TRUE(delegate_.recordedStates.empty());
}

// Tests that a running Gemini task shows as running, then as needing input
// while it waits on the user or is paused by the actor, without duplicate
// delegate notifications on no-op transitions.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest, TestRunningAndInputNeeded) {
  EXPECT_EQ(tracker_.state, State::kNone);

  const ActorTaskId task_id = StartTask();
  ChangeTaskState(task_id, ActorTaskState::kActing);
  ChangeTaskState(task_id, ActorTaskState::kReflecting);
  EXPECT_EQ(tracker_.state, State::kRunning);

  ChangeTaskState(task_id, ActorTaskState::kWaitingOnUser);
  EXPECT_EQ(tracker_.state, State::kInputNeeded);

  ChangeTaskState(task_id, ActorTaskState::kReflecting);
  EXPECT_EQ(tracker_.state, State::kRunning);

  ChangeTaskState(task_id, ActorTaskState::kPausedByActor);
  EXPECT_EQ(tracker_.state, State::kInputNeeded);

  ChangeTaskState(task_id, ActorTaskState::kPausedByUser);
  EXPECT_EQ(tracker_.state, State::kNone);

  std::vector<State> expected = {
      State::kRunning,     State::kInputNeeded, State::kRunning,
      State::kInputNeeded, State::kNone,
  };
  EXPECT_EQ(delegate_.recordedStates, expected);
}

// Tests that tasks not started by Gemini are ignored and do not notify the
// delegate.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest, TestIgnoresNonGeminiTasks) {
  const ActorTaskId task_id = StartTask(Client::kTtc);
  EXPECT_EQ(tracker_.state, State::kNone);
  ChangeTaskState(task_id, ActorTaskState::kWaitingOnUser);
  EXPECT_EQ(tracker_.state, State::kNone);
  StopTask(task_id, ActorTaskStoppedReason::kTaskComplete);
  EXPECT_EQ(tracker_.state, State::kNone);
  EXPECT_TRUE(delegate_.recordedStates.empty());
}

// Tests that only the latest Gemini task controls the indicator.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest, TestTracksLatestGeminiTask) {
  const ActorTaskId task_id = StartTask();
  ChangeTaskState(task_id, ActorTaskState::kWaitingOnUser);
  EXPECT_EQ(tracker_.state, State::kInputNeeded);

  StartTask();
  EXPECT_EQ(tracker_.state, State::kRunning);
  ChangeTaskState(task_id, ActorTaskState::kPausedByUser);
  StopTask(task_id, ActorTaskStoppedReason::kModelError);
  EXPECT_EQ(tracker_.state, State::kRunning);
}

// Tests that a terminal `didChangeState:` arriving one turn before
// `actorServiceDidStopTaskWithID:` does not emit a spurious intermediate state.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest,
       TestNoFlickerOnTerminalStateBeforeStop) {
  const ActorTaskId task_id = StartTask();
  [delegate_ clearRecordedStates];

  ChangeTaskState(task_id, ActorTaskState::kCancelled);
  EXPECT_EQ(tracker_.state, State::kRunning);
  EXPECT_TRUE(delegate_.recordedStates.empty());

  StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  std::vector<State> expected = {
      State::kNone,
  };
  EXPECT_EQ(delegate_.recordedStates, expected);
}

// Tests that the state of a task when the tracker registers to its updates is
// used.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest, TestInitialTaskState) {
  const ActorTaskId task_id = StartTask();
  [tracker_ didRegisterAsObserverForTaskID:task_id
                                 taskTitle:@"title"
                                taskUpdate:@"update"
                              currentState:ActorTaskState::kWaitingOnUser
                                 webStates:{}];
  EXPECT_EQ(tracker_.state, State::kInputNeeded);
}

// Tests that state updates posted after a task stopped are ignored.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest, TestIgnoresUpdatesAfterStop) {
  const ActorTaskId task_id = StartTask();
  StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  ChangeTaskState(task_id, ActorTaskState::kActing);
  EXPECT_EQ(tracker_.state, State::kNone);
}

// Tests that hiding Gemini between a rejected registration and the stop
// notification doesn't bring back the previous task's spinner.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest,
       TestNoStaleSpinnerWhenTaskFinishesBeforeRegistration) {
  StartTask();
  ASSERT_EQ(tracker_.state, State::kRunning);
  tracker_.geminiVisible = YES;
  [delegate_ clearRecordedStates];

  const ActorTaskId task_id = CreateTask();
  actor::RunAlreadyPostedTasks();
  actor_service_->StopTask(task_id, ActorTaskStoppedReason::kTaskComplete);
  // Delivers the start notification but leaves the stop notification queued.
  actor::RunAlreadyPostedTasks();
  tracker_.geminiVisible = NO;
  EXPECT_EQ(tracker_.state, State::kNone);

  actor::FlushCurrentSequence();
  EXPECT_EQ(delegate_.recordedStates, std::vector<State>{State::kDone});
}

// Tests that finishing never clears the indicator before showing the result.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest, TestNoFlickerOnCompletion) {
  const ActorTaskId task_id = StartTask();
  ChangeTaskState(task_id, ActorTaskState::kFinished);
  EXPECT_EQ(tracker_.state, State::kRunning);
  StopTask(task_id, ActorTaskStoppedReason::kTaskComplete);
  const std::vector<State> expected = {State::kRunning, State::kDone};
  EXPECT_EQ(delegate_.recordedStates, expected);
}

// Tests that a failure while waiting for input leaves the indicator unchanged.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest, TestNoFlickerOnFailure) {
  const ActorTaskId task_id = StartTask();
  ChangeTaskState(task_id, ActorTaskState::kWaitingOnUser);
  [delegate_ clearRecordedStates];
  StopTask(task_id, ActorTaskStoppedReason::kModelError);
  EXPECT_EQ(tracker_.state, State::kInputNeeded);
  EXPECT_TRUE(delegate_.recordedStates.empty());
}

// Tests that a new task replaces an unseen completion even if cancelled.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest, TestNewTaskClearsCompletion) {
  const ActorTaskId first_task = StartTask();
  StopTask(first_task, ActorTaskStoppedReason::kTaskComplete);
  EXPECT_EQ(tracker_.state, State::kDone);
  const ActorTaskId second_task = StartTask();
  EXPECT_EQ(tracker_.state, State::kRunning);
  StopTask(second_task, ActorTaskStoppedReason::kStoppedByUser);
  EXPECT_EQ(tracker_.state, State::kNone);
}

// Tests that a new task replaces an unseen failure with its own result.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest, TestNewTaskClearsFailure) {
  const ActorTaskId first_task = StartTask();
  StopTask(first_task, ActorTaskStoppedReason::kModelError);
  EXPECT_EQ(tracker_.state, State::kInputNeeded);
  const ActorTaskId second_task = StartTask();
  EXPECT_EQ(tracker_.state, State::kRunning);
  StopTask(second_task, ActorTaskStoppedReason::kTaskComplete);
  EXPECT_EQ(tracker_.state, State::kDone);
}

// Tests that showing Gemini clears unseen results but not active tasks.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest, TestResultsClearWhenVisible) {
  const ActorTaskId first_task = StartTask();
  tracker_.geminiVisible = YES;
  tracker_.geminiVisible = NO;
  EXPECT_EQ(tracker_.state, State::kRunning);
  StopTask(first_task, ActorTaskStoppedReason::kTaskComplete);
  EXPECT_EQ(tracker_.state, State::kDone);
  tracker_.geminiVisible = YES;
  EXPECT_EQ(tracker_.state, State::kNone);
  tracker_.geminiVisible = NO;
  EXPECT_EQ(tracker_.state, State::kNone);

  const ActorTaskId second_task = StartTask();
  StopTask(second_task, ActorTaskStoppedReason::kModelError);
  EXPECT_EQ(tracker_.state, State::kInputNeeded);
  tracker_.geminiVisible = YES;
  tracker_.geminiVisible = NO;
  EXPECT_EQ(tracker_.state, State::kNone);
}

// Tests that Gemini hides active tasks and acknowledges both completions and
// failures while visible.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest, TestHiddenWhileVisible) {
  const ActorTaskId first_task = StartTask();
  tracker_.geminiVisible = YES;
  EXPECT_EQ(tracker_.state, State::kNone);
  ChangeTaskState(first_task, ActorTaskState::kWaitingOnUser);
  EXPECT_EQ(tracker_.state, State::kNone);
  tracker_.geminiVisible = NO;
  EXPECT_EQ(tracker_.state, State::kInputNeeded);
  tracker_.geminiVisible = YES;
  StopTask(first_task, ActorTaskStoppedReason::kTaskComplete);
  tracker_.geminiVisible = NO;
  EXPECT_EQ(tracker_.state, State::kNone);

  const ActorTaskId second_task = StartTask();
  tracker_.geminiVisible = YES;
  StopTask(second_task, ActorTaskStoppedReason::kModelError);
  tracker_.geminiVisible = NO;
  EXPECT_EQ(tracker_.state, State::kNone);
}

// Tests that unseen results and late failures don't cross accounts, and a
// redundant reset emits no delegate notification.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest,
       TestAccountChangeClearsResultsAndIgnoresLateFailures) {
  const ActorTaskId first_task = StartTask();
  StopTask(first_task, ActorTaskStoppedReason::kTaskComplete);
  [tracker_ resetForAccountChange];
  EXPECT_EQ(tracker_.state, State::kNone);
  [delegate_ clearRecordedStates];
  [tracker_ resetForAccountChange];
  EXPECT_TRUE(delegate_.recordedStates.empty());

  const ActorTaskId second_task = StartTask();
  [tracker_ resetForAccountChange];
  EXPECT_EQ(tracker_.state, State::kNone);
  StopTask(second_task, ActorTaskStoppedReason::kModelError);
  EXPECT_EQ(tracker_.state, State::kNone);
  StartTask();
  EXPECT_EQ(tracker_.state, State::kRunning);
}

// Tests that resetting discards queued starts from the previous account.
TEST_F(AppBarGeminiTaskIndicatorTrackerTest,
       TestAccountChangeSkipsQueuedStart) {
  CreateTask();
  actor::RunAlreadyPostedTasks();
  [tracker_ resetForAccountChange];
  actor::FlushCurrentSequence();
  EXPECT_EQ(tracker_.state, State::kNone);
  EXPECT_TRUE(delegate_.recordedStates.empty());

  StartTask();
  EXPECT_EQ(tracker_.state, State::kRunning);
}

}  // namespace
