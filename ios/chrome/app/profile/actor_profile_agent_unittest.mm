// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/app/profile/actor_profile_agent.h"

#import <memory>
#import <optional>
#import <string>

#import "base/functional/callback_helpers.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "base/time/time.h"
#import "components/actor/core/task_source_info.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/background_task/background_continued_processing_app_agent.h"
#import "ios/chrome/app/background_task/background_continued_processing_task_configuration.h"
#import "ios/chrome/app/background_task/background_continued_processing_task_context.h"
#import "ios/chrome/app/background_task/background_continued_processing_task_request.h"
#import "ios/chrome/app/background_task/features.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/intelligence/actor/metrics/actor_background_task_metrics.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service_factory.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_task_background_worker.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_options.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/actor/test/fake_actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/web/public/js_messaging/content_world.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

// Returns the request identifiers in `requests`.
NSArray<NSString*>* Identifiers(
    NSArray<BackgroundContinuedProcessingTaskRequest*>* requests) {
  NSMutableArray<NSString*>* identifiers = [NSMutableArray array];
  for (BackgroundContinuedProcessingTaskRequest* request in requests) {
    [identifiers addObject:request.identifier];
  }
  return identifiers;
}

// Returns the identifier the agent uses for `task_id`.
NSString* IdentifierForTaskId(actor::ActorTaskId task_id) {
  return base::SysUTF8ToNSString(base::NumberToString(task_id.value()));
}

// Returns a background task context with a no-op expiration handler.
BackgroundContinuedProcessingTaskContext* CreateContext() {
  BackgroundContinuedProcessingTaskConfiguration* config =
      [[BackgroundContinuedProcessingTaskConfiguration alloc]
              initWithTitle:@"Test Task"
                   subtitle:@""
          expirationHandler:^{
          }];
  return [[BackgroundContinuedProcessingTaskContext alloc]
      initWithTaskIdentifier:@"org.chromium.test.task"
               configuration:config
               finishHandler:nil];
}

}  // namespace

// Tests `ActorProfileAgent` against a real actor service and a mocked app
// agent.
class ActorProfileAgentTest : public PlatformTest {
 protected:
  ActorProfileAgentTest()
      : web_client_(std::make_unique<web::FakeWebClient>()) {
    scoped_feature_list_.InitWithFeatures(
        {kPageActionMenu, kActorTools, kGeminiActor,
         kEnableBackgroundContinuedProcessing},
        {});
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(actor::ActorServiceFactory::GetInstance(),
                              actor::ActorServiceFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    BrowserListFactory::GetForProfile(profile_.get())
        ->AddBrowser(browser_.get());

    mock_app_state_ = OCMClassMock([AppState class]);
    mock_app_agent_ =
        OCMClassMock([BackgroundContinuedProcessingAppAgent class]);
    OCMStub([mock_app_agent_ agentFromApp:mock_app_state_])
        .andReturn(mock_app_agent_);

    profile_state_ = [[ProfileState alloc] initWithAppState:mock_app_state_];
    profile_state_.profile = profile_.get();
    agent_ = [[ActorProfileAgent alloc] init];
  }

  ~ActorProfileAgentTest() override {
    BrowserListFactory::GetForProfile(profile_.get())
        ->RemoveBrowser(browser_.get());
    browser_.reset();
    [mock_app_agent_ stopMocking];
    [mock_app_state_ stopMocking];
  }

  // Returns the profile's actor service, creating it if needed.
  actor::ActorService* service() {
    return actor::ActorServiceFactory::GetForProfile(profile_.get());
  }

  // Creates a task titled `title` in the profile's actor service (optionally
  // controlling `initial_web_state` from activation) and waits until it is
  // active.
  actor::ActorTaskId CreateTask(const std::string& title,
                                web::WebState* initial_web_state = nullptr) {
    actor::ActorTaskOptions options(
        title, actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kTest),
        policy_checker_.GetWeakPtr());
    options.initial_web_state = initial_web_state;
    base::test::TestFuture<actor::ActorTaskId, bool> future;
    actor::ActorTaskId task_id =
        service()->CreateTask(std::move(options), future.GetCallback());
    auto [created_id, success] = future.Take();
    EXPECT_EQ(task_id, created_id);
    EXPECT_TRUE(success);
    return task_id;
  }

  // Interrupts the task identified by `task_id` so that it waits on the user,
  // and waits until the interrupt requested the user's confirmation.
  void InterruptTask(actor::ActorTaskId task_id) {
    service()->SetTaskInterventionDelegate(task_id, intervention_delegate_);
    actor::ConfirmationInterrupt confirmation{.message = "Please confirm"};
    service()->InterruptTask(task_id, std::move(confirmation),
                             base::DoNothing());
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return intervention_delegate_.requestConfirmationCalled; }));
  }

  // Returns the background worker of the task identified by `task_id`, or
  // null if the task is gone.
  actor::ActorTaskBackgroundWorker* WorkerForTask(actor::ActorTaskId task_id) {
    for (const base::WeakPtr<actor::ActorTaskBackgroundWorker>& worker :
         service()->GetWeakTaskBackgroundWorkers()) {
      if (worker && worker->task_id() == task_id) {
        return worker.get();
      }
    }
    return nullptr;
  }

  // Creates a visible fake WebState with a main frame and a task titled `title`
  // controlling it from activation, returning its main frame to observe
  // heartbeat pings. The fixture owns the WebState.
  web::FakeWebFrame* CreateTaskWithShownWebState(const std::string& title) {
    auto web_state = std::make_unique<web::FakeWebState>();
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    auto main_frame = web::FakeWebFrame::CreateMainWebFrame();
    web::FakeWebFrame* main_frame_ptr = main_frame.get();
    frames_manager->AddWebFrame(std::move(main_frame));
    web_state->SetWebFramesManager(web::ContentWorld::kIsolatedWorld,
                                   std::move(frames_manager));
    web::FakeWebState* web_state_ptr = web_state.get();
    browser_->GetWebStateList()->InsertWebState(std::move(web_state));
    web_state_ptr->WasShown();
    CreateTask(title, web_state_ptr);
    return main_frame_ptr;
  }

  // Connects a scene at `level` to the profile state and returns it.
  SceneState* ConnectScene(SceneActivationLevel level) {
    SceneState* scene_state = [[SceneState alloc] init];
    scene_state.activationLevel = level;
    [profile_state_ sceneStateConnected:scene_state];
    return scene_state;
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  actor::NullEnterprisePolicyChecker policy_checker_;
  web::ScopedTestingWebClient web_client_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  id mock_app_state_;
  id mock_app_agent_;
  ProfileState* profile_state_;
  ActorProfileAgent* agent_;
  // Leaves the confirmation unresolved, so an interrupted task stays waiting on
  // the user.
  FakeActorTaskInterventionDelegate* intervention_delegate_ =
      [[FakeActorTaskInterventionDelegate alloc] init];
};

// Fixture for tests that need Gemini Actor backgrounding to be available;
// they are skipped in configurations where it is not (e.g. before iOS 27).
class ActorProfileAgentBackgroundingTest : public ActorProfileAgentTest {
 protected:
  void SetUp() override {
    ActorProfileAgentTest::SetUp();
    if (!IsGeminiActorBackgroundingEnabled()) {
      GTEST_SKIP() << "Requires Gemini Actor backgrounding (iOS 27+ on "
                      "supported form factors); disabled behavior is covered "
                      "by ActorProfileAgentTest.";
    }
  }
};

// Tests that the agent registers as a task provider when added to a profile
// state and unregisters when removed.
TEST_F(ActorProfileAgentTest, RegistersAndUnregistersWithAppAgent) {
  OCMExpect([mock_app_agent_ addTaskProvider:agent_]);
  [profile_state_ addAgent:agent_];
  EXPECT_OCMOCK_VERIFY(mock_app_agent_);

  OCMExpect([mock_app_agent_ removeTaskProvider:agent_]);
  [profile_state_ removeAgent:agent_];
  EXPECT_OCMOCK_VERIFY(mock_app_agent_);
}

// Tests that no request is returned without a profile, even if the service
// has tasks.
TEST_F(ActorProfileAgentTest, NoRequestsWithoutProfile) {
  [profile_state_ addAgent:agent_];
  CreateTask("Task");
  profile_state_.profile = nullptr;

  EXPECT_NSEQ(@[], agent_.continuedProcessingTaskRequests);
}

// Tests that no request is returned without an actor service, and that asking
// does not create the service.
TEST_F(ActorProfileAgentTest, NoRequestsWithoutServiceAndNoServiceCreation) {
  std::unique_ptr<TestProfileIOS> profile_without_service =
      TestProfileIOS::Builder().Build();
  profile_state_.profile = profile_without_service.get();
  [profile_state_ addAgent:agent_];

  EXPECT_NSEQ(@[], agent_.continuedProcessingTaskRequests);
  EXPECT_EQ(nullptr, actor::ActorServiceFactory::GetForProfileIfExists(
                         profile_without_service.get()));
  profile_state_.profile = nullptr;
}

// Tests that tasks from a profile attached after an empty ask are picked up by
// later asks, i.e. the agent does not remember the service's absence,
// returning a request when backgrounding is available and recording
// `kBackgroundingDisabled` when it is not.
TEST_F(ActorProfileAgentTest, RequestsTasksOfServiceCreatedAfterFirstAsk) {
  base::HistogramTester histogram_tester;
  profile_state_.profile = nullptr;
  [profile_state_ addAgent:agent_];
  ASSERT_NSEQ(@[], agent_.continuedProcessingTaskRequests);
  histogram_tester.ExpectTotalCount(
      actor::kActorBackgroundTaskRequestEligibilityHistogram, 0);

  profile_state_.profile = profile_.get();
  actor::ActorTaskId task_id = CreateTask("Task");
  NSArray<BackgroundContinuedProcessingTaskRequest*>* requests =
      agent_.continuedProcessingTaskRequests;

  if (IsGeminiActorBackgroundingEnabled()) {
    EXPECT_NSEQ(@[ IdentifierForTaskId(task_id) ], Identifiers(requests));
    histogram_tester.ExpectUniqueSample(
        actor::kActorBackgroundTaskRequestEligibilityHistogram, true, 1);
    histogram_tester.ExpectTotalCount(
        actor::kActorBackgroundTaskIneligibilityReasonHistogram, 0);
  } else {
    EXPECT_NSEQ(@[], requests);
    histogram_tester.ExpectUniqueSample(
        actor::kActorBackgroundTaskRequestEligibilityHistogram, false, 1);
    histogram_tester.ExpectUniqueSample(
        actor::kActorBackgroundTaskIneligibilityReasonHistogram,
        actor::ActorBackgroundTaskIneligibilityReason::kBackgroundingDisabled,
        1);
  }
}

// Tests that the agent builds one request per eligible task, identified by the
// task ID and titled after the task, skipping tasks that wait on the user.
TEST_F(ActorProfileAgentBackgroundingTest, OneRequestPerEligibleTask) {
  [profile_state_ addAgent:agent_];
  actor::ActorTaskId first_id = CreateTask("First");
  actor::ActorTaskId waiting_id = CreateTask("Waiting");
  actor::ActorTaskId second_id = CreateTask("Second");
  ASSERT_NO_FATAL_FAILURE(InterruptTask(waiting_id));
  ASSERT_FALSE(WorkerForTask(waiting_id)->ShouldRequestBackgroundTask());

  NSArray<BackgroundContinuedProcessingTaskRequest*>* requests =
      agent_.continuedProcessingTaskRequests;

  EXPECT_NSEQ(
      (@[ IdentifierForTaskId(first_id), IdentifierForTaskId(second_id) ]),
      Identifiers(requests));
  ASSERT_EQ(2u, requests.count);
  EXPECT_NSEQ(@"First", requests[0].configuration.title);
  EXPECT_NSEQ(@"Second", requests[1].configuration.title);
}

// Tests that the request eligibility of each active task's background worker
// is recorded on background entry, returning requests for eligible tasks when
// backgrounding is available and recording `kBackgroundingDisabled` alongside
// state ineligibility when it is not.
TEST_F(ActorProfileAgentTest, RecordsRequestEligibilityPerWorker) {
  base::HistogramTester histogram_tester;
  [profile_state_ addAgent:agent_];
  CreateTask("First");
  actor::ActorTaskId holding_id = CreateTask("Holding");
  actor::ActorTaskId waiting_id = CreateTask("Waiting");
  CreateTask("Second");
  WorkerForTask(holding_id)->SetContext(CreateContext());
  ASSERT_NO_FATAL_FAILURE(InterruptTask(waiting_id));

  NSArray<BackgroundContinuedProcessingTaskRequest*>* requests =
      agent_.continuedProcessingTaskRequests;

  if (IsGeminiActorBackgroundingEnabled()) {
    ASSERT_EQ(2u, requests.count);
    histogram_tester.ExpectBucketCount(
        actor::kActorBackgroundTaskRequestEligibilityHistogram, true, 2);
    histogram_tester.ExpectBucketCount(
        actor::kActorBackgroundTaskRequestEligibilityHistogram, false, 2);
    histogram_tester.ExpectTotalCount(
        actor::kActorBackgroundTaskRequestEligibilityHistogram, 4);
    histogram_tester.ExpectBucketCount(
        actor::kActorBackgroundTaskIneligibilityReasonHistogram,
        actor::ActorBackgroundTaskIneligibilityReason::kAlreadyHasContext, 1);
    histogram_tester.ExpectBucketCount(
        actor::kActorBackgroundTaskIneligibilityReasonHistogram,
        actor::ActorBackgroundTaskIneligibilityReason::kStateDoesNotKeepAlive,
        1);
    histogram_tester.ExpectTotalCount(
        actor::kActorBackgroundTaskIneligibilityReasonHistogram, 2);
  } else {
    EXPECT_EQ(0u, requests.count);
    histogram_tester.ExpectUniqueSample(
        actor::kActorBackgroundTaskRequestEligibilityHistogram, false, 4);
    histogram_tester.ExpectBucketCount(
        actor::kActorBackgroundTaskIneligibilityReasonHistogram,
        actor::ActorBackgroundTaskIneligibilityReason::kBackgroundingDisabled,
        4);
    histogram_tester.ExpectBucketCount(
        actor::kActorBackgroundTaskIneligibilityReasonHistogram,
        actor::ActorBackgroundTaskIneligibilityReason::kStateDoesNotKeepAlive,
        1);
    histogram_tester.ExpectBucketCount(
        actor::kActorBackgroundTaskIneligibilityReasonHistogram,
        actor::ActorBackgroundTaskIneligibilityReason::kAlreadyHasContext, 0);
    histogram_tester.ExpectTotalCount(
        actor::kActorBackgroundTaskIneligibilityReasonHistogram, 5);
  }
}

// Tests that a task is recorded as ineligible with `kBackgroundingDisabled`
// when actor backgrounding is disabled.
TEST_F(ActorProfileAgentTest, RecordsBackgroundingDisabledEligibility) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(
      kEnableBackgroundContinuedProcessing);
  base::HistogramTester histogram_tester;
  [profile_state_ addAgent:agent_];
  CreateTask("Task");

  NSArray<BackgroundContinuedProcessingTaskRequest*>* requests =
      agent_.continuedProcessingTaskRequests;

  EXPECT_EQ(0u, requests.count);
  histogram_tester.ExpectUniqueSample(
      actor::kActorBackgroundTaskRequestEligibilityHistogram, false, 1);
  histogram_tester.ExpectUniqueSample(
      actor::kActorBackgroundTaskIneligibilityReasonHistogram,
      actor::ActorBackgroundTaskIneligibilityReason::kBackgroundingDisabled, 1);
}

// Tests that nothing is recorded when there are no active tasks, whether the
// actor service does not exist yet or exists without any live tasks.
TEST_F(ActorProfileAgentTest, RecordsNothingWithoutActiveTasks) {
  base::HistogramTester histogram_tester;
  [profile_state_ addAgent:agent_];

  EXPECT_NSEQ(@[], agent_.continuedProcessingTaskRequests);

  actor::ActorTaskId task_id = CreateTask("Task");
  service()->StopTask(task_id, actor::ActorTaskStoppedReason::kTaskComplete);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return service()->GetWeakTaskBackgroundWorkers().empty(); }));

  EXPECT_EQ(0u, agent_.continuedProcessingTaskRequests.count);

  histogram_tester.ExpectTotalCount(
      actor::kActorBackgroundTaskRequestEligibilityHistogram, 0);
  histogram_tester.ExpectTotalCount(
      actor::kActorBackgroundTaskIneligibilityReasonHistogram, 0);
}

// Tests that a request's configuration fails rather than queues the task, and
// that its expiration pauses the task, which ends the started background task.
TEST_F(ActorProfileAgentBackgroundingTest,
       ConfigurationStrategyAndExpirationPausesTask) {
  [profile_state_ addAgent:agent_];
  actor::ActorTaskId task_id = CreateTask("Task");

  NSArray<BackgroundContinuedProcessingTaskRequest*>* requests =
      agent_.continuedProcessingTaskRequests;
  ASSERT_EQ(1u, requests.count);
  BackgroundContinuedProcessingTaskConfiguration* config =
      requests[0].configuration;
  EXPECT_EQ(BackgroundContinuedProcessingSubmissionStrategy::kFail,
            config.submissionStrategy);
  BackgroundContinuedProcessingTaskContext* context = CreateContext();
  requests[0].startedHandler(context);

  config.expirationHandler();

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return service()->GetActiveTaskState() ==
           actor::ActorTaskState::kPausedByUser;
  }));
  EXPECT_TRUE(context.completed);
  EXPECT_NE(nullptr, WorkerForTask(task_id));
}

// Tests that a request's configuration opts into the progress heartbeat at the
// interval of the feature parameter.
TEST_F(ActorProfileAgentBackgroundingTest,
       ConfigurationProgressHeartbeatIntervalDefault) {
  [profile_state_ addAgent:agent_];
  CreateTask("Task");

  NSArray<BackgroundContinuedProcessingTaskRequest*>* requests =
      agent_.continuedProcessingTaskRequests;

  ASSERT_EQ(1u, requests.count);
  EXPECT_EQ(GetGeminiActorBackgroundProgressHeartbeatInterval(),
            requests[0].configuration.progressHeartbeatInterval);
}

// Tests that the configured progress heartbeat interval follows the feature
// parameter when it is overridden.
TEST_F(ActorProfileAgentBackgroundingTest,
       ConfigurationProgressHeartbeatIntervalFollowsParam) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kGeminiActor,
      {{kGeminiActorBackgroundProgressHeartbeatIntervalParam, "5s"}});
  [profile_state_ addAgent:agent_];
  CreateTask("Task");

  NSArray<BackgroundContinuedProcessingTaskRequest*>* requests =
      agent_.continuedProcessingTaskRequests;

  ASSERT_EQ(1u, requests.count);
  EXPECT_EQ(base::Seconds(5),
            requests[0].configuration.progressHeartbeatInterval);
}

// Tests that a request's started handler hands the context to its own task's
// worker: that task stops being eligible while the other stays eligible,
// and completing the task completes the context with success.
TEST_F(ActorProfileAgentBackgroundingTest,
       StartedHandlerDeliversContextToTaskWorker) {
  [profile_state_ addAgent:agent_];
  actor::ActorTaskId other_id = CreateTask("Other");
  actor::ActorTaskId task_id = CreateTask("Task");
  NSArray<BackgroundContinuedProcessingTaskRequest*>* requests =
      agent_.continuedProcessingTaskRequests;
  ASSERT_EQ(2u, requests.count);
  ASSERT_NSEQ(IdentifierForTaskId(task_id), requests[1].identifier);
  BackgroundContinuedProcessingTaskContext* context = CreateContext();

  requests[1].startedHandler(context);

  EXPECT_FALSE(context.completed);
  EXPECT_FALSE(WorkerForTask(task_id)->ShouldRequestBackgroundTask());
  EXPECT_TRUE(WorkerForTask(other_id)->ShouldRequestBackgroundTask());

  service()->StopTask(task_id, actor::ActorTaskStoppedReason::kTaskComplete);
  ASSERT_TRUE(base::test::RunUntil([&]() { return context.completed; }));
  EXPECT_DOUBLE_EQ(1.0, context.fractionCompleted);
}

// Tests that a started handler run after its task was stopped fails the
// context, so the system task does not linger until expiration.
TEST_F(ActorProfileAgentBackgroundingTest,
       StartedHandlerAfterTaskStoppedFailsContext) {
  [profile_state_ addAgent:agent_];
  actor::ActorTaskId task_id = CreateTask("Task");
  NSArray<BackgroundContinuedProcessingTaskRequest*>* requests =
      agent_.continuedProcessingTaskRequests;
  ASSERT_EQ(1u, requests.count);
  service()->StopTask(task_id, actor::ActorTaskStoppedReason::kStoppedByUser);
  ASSERT_TRUE(base::test::RunUntil([&]() { return !WorkerForTask(task_id); }));
  BackgroundContinuedProcessingTaskContext* context = CreateContext();

  requests[0].startedHandler(context);

  EXPECT_TRUE(context.completed);
  EXPECT_DOUBLE_EQ(0.0, context.fractionCompleted);
}

// Tests that the agent does not implement the optional foreground hook, so it
// can never end background tasks when the app returns to the foreground.
TEST_F(ActorProfileAgentTest, DoesNotObserveForeground) {
  EXPECT_FALSE([agent_
      respondsToSelector:@selector(backgroundProcessingBecameUnnecessary)]);
}

// Tests that scene activation level changes reach the task workers: when
// backgrounding is available, the heartbeat of a task controlling a shown tab
// starts as soon as the profile's only scene leaves the foreground active
// level, keeps running through further levels, and stops when the scene
// returns; when unavailable, no heartbeat pings are sent.
TEST_F(ActorProfileAgentTest, HeartbeatFollowsSceneActivationLevel) {
  [profile_state_ addAgent:agent_];
  SceneState* scene_state = ConnectScene(SceneActivationLevelForegroundActive);
  web::FakeWebFrame* main_frame = CreateTaskWithShownWebState("Task");

  // Everything is shown, so no heartbeat runs.
  task_environment_.FastForwardBy(base::Milliseconds(800));
  EXPECT_EQ(0u, main_frame->GetJavaScriptCallHistory().size());

  const bool backgrounding_enabled = IsGeminiActorBackgroundingEnabled();

  scene_state.activationLevel = SceneActivationLevelForegroundInactive;
  task_environment_.FastForwardBy(base::Milliseconds(400));
  EXPECT_EQ(backgrounding_enabled ? 1u : 0u,
            main_frame->GetJavaScriptCallHistory().size());

  scene_state.activationLevel = SceneActivationLevelBackground;
  task_environment_.FastForwardBy(base::Milliseconds(400));
  EXPECT_EQ(backgrounding_enabled ? 2u : 0u,
            main_frame->GetJavaScriptCallHistory().size());

  scene_state.activationLevel = SceneActivationLevelForegroundActive;
  task_environment_.FastForwardBy(base::Milliseconds(800));
  EXPECT_EQ(backgrounding_enabled ? 2u : 0u,
            main_frame->GetJavaScriptCallHistory().size());
}

// Tests that with several scenes, the heartbeat runs while any scene of the
// profile is not foreground active, whichever scene holds the controlled
// tab, and stops once the other scene is foreground active again or gone.
TEST_F(ActorProfileAgentBackgroundingTest,
       HeartbeatRunsWhileAnySceneIsNotForegroundActive) {
  [profile_state_ addAgent:agent_];
  ConnectScene(SceneActivationLevelForegroundActive);
  SceneState* other_scene_state =
      ConnectScene(SceneActivationLevelForegroundActive);
  web::FakeWebFrame* main_frame = CreateTaskWithShownWebState("Task");

  task_environment_.FastForwardBy(base::Milliseconds(800));
  EXPECT_EQ(0u, main_frame->GetJavaScriptCallHistory().size());

  other_scene_state.activationLevel = SceneActivationLevelBackground;
  task_environment_.FastForwardBy(base::Milliseconds(400));
  EXPECT_EQ(1u, main_frame->GetJavaScriptCallHistory().size());

  other_scene_state.activationLevel = SceneActivationLevelForegroundActive;
  task_environment_.FastForwardBy(base::Milliseconds(800));
  EXPECT_EQ(1u, main_frame->GetJavaScriptCallHistory().size());

  // A scene that goes away while in the background no longer counts.
  other_scene_state.activationLevel = SceneActivationLevelBackground;
  task_environment_.FastForwardBy(base::Milliseconds(400));
  EXPECT_EQ(2u, main_frame->GetJavaScriptCallHistory().size());
  other_scene_state.activationLevel = SceneActivationLevelDisconnected;
  task_environment_.FastForwardBy(base::Milliseconds(800));
  EXPECT_EQ(2u, main_frame->GetJavaScriptCallHistory().size());
}

// Tests that a scene transition without an actor service is a no-op that does
// not create the service.
TEST_F(ActorProfileAgentTest, SceneTransitionWithoutServiceDoesNotCreateIt) {
  std::unique_ptr<TestProfileIOS> profile_without_service =
      TestProfileIOS::Builder().Build();
  profile_state_.profile = profile_without_service.get();
  [profile_state_ addAgent:agent_];
  SceneState* scene_state = [[SceneState alloc] init];

  [agent_ sceneState:scene_state
      transitionedToActivationLevel:SceneActivationLevelBackground];

  EXPECT_EQ(nullptr, actor::ActorServiceFactory::GetForProfileIfExists(
                         profile_without_service.get()));
  profile_state_.profile = nullptr;
}

// Tests that entering `SceneActivationLevelBackground` with no remaining
// foreground scene marks the profile as backgrounded, and that returning to
// either foreground activation level marks it as foregrounded again.
TEST_F(ActorProfileAgentTest,
       BackgroundWithNoForegroundSceneUpdatesProfileState) {
  [profile_state_ addAgent:agent_];
  SceneState* scene_state = ConnectScene(SceneActivationLevelForegroundActive);
  EXPECT_FALSE(service()->IsProfileInBackgroundForTesting());

  scene_state.activationLevel = SceneActivationLevelBackground;
  EXPECT_TRUE(service()->IsProfileInBackgroundForTesting());

  scene_state.activationLevel = SceneActivationLevelForegroundInactive;
  EXPECT_FALSE(service()->IsProfileInBackgroundForTesting());

  scene_state.activationLevel = SceneActivationLevelBackground;
  EXPECT_TRUE(service()->IsProfileInBackgroundForTesting());

  scene_state.activationLevel = SceneActivationLevelForegroundActive;
  EXPECT_FALSE(service()->IsProfileInBackgroundForTesting());

  scene_state.activationLevel = SceneActivationLevelBackground;
  EXPECT_TRUE(service()->IsProfileInBackgroundForTesting());
}

// Tests that transitioning a scene to `SceneActivationLevelForegroundInactive`
// does not count as entering the background.
TEST_F(ActorProfileAgentTest, ForegroundInactiveDoesNotEnterBackground) {
  [profile_state_ addAgent:agent_];
  SceneState* scene_state = ConnectScene(SceneActivationLevelForegroundActive);

  scene_state.activationLevel = SceneActivationLevelForegroundInactive;

  EXPECT_FALSE(service()->IsProfileInBackgroundForTesting());
}

// Tests that the profile is in the background only while both scenes are.
TEST_F(ActorProfileAgentTest, BackgroundRequiresAllScenesInBackground) {
  [profile_state_ addAgent:agent_];
  actor::ActorService* actor_service = service();
  SceneState* first_scene = ConnectScene(SceneActivationLevelForegroundActive);
  SceneState* second_scene = ConnectScene(SceneActivationLevelForegroundActive);

  first_scene.activationLevel = SceneActivationLevelBackground;
  EXPECT_FALSE(actor_service->IsProfileInBackgroundForTesting());

  second_scene.activationLevel = SceneActivationLevelBackground;
  EXPECT_TRUE(actor_service->IsProfileInBackgroundForTesting());

  first_scene.activationLevel = SceneActivationLevelForegroundInactive;
  EXPECT_FALSE(actor_service->IsProfileInBackgroundForTesting());
}

// Tests that a scene can disconnect directly from the foreground while
// another window of the same profile remains in the background.
TEST_F(ActorProfileAgentTest, LastForegroundSceneDisconnects) {
  [profile_state_ addAgent:agent_];
  actor::ActorService* actor_service = service();
  SceneState* first_scene = ConnectScene(SceneActivationLevelForegroundActive);
  SceneState* second_scene = ConnectScene(SceneActivationLevelForegroundActive);
  ConnectScene(SceneActivationLevelBackground);

  first_scene.activationLevel = SceneActivationLevelDisconnected;
  EXPECT_FALSE(actor_service->IsProfileInBackgroundForTesting());

  second_scene.activationLevel = SceneActivationLevelDisconnected;
  EXPECT_TRUE(actor_service->IsProfileInBackgroundForTesting());
}
