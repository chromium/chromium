// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"

#import <optional>
#import <set>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/functional/bind.h"
#import "base/memory/weak_ptr.h"
#import "base/strings/stringprintf.h"
#import "base/strings/to_string.h"
#import "base/test/bind.h"
#import "base/test/gtest_util.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "base/test/values_test_util.h"
#import "base/types/expected.h"
#import "base/values.h"
#import "components/actor/core/journal_details_builder.h"
#import "components/actor/core/task_source_info.h"
#import "components/actor/public/mojom/actor_types.mojom.h"
#import "components/optimization_guide/core/hints/hints_manager.h"
#import "components/optimization_guide/core/optimization_guide_features.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "components/optimization_guide/proto/hints.pb.h"
#import "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#import "components/prefs/pref_service.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/app/background_task/features.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service_factory.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_task.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_task_background_worker.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_lifecycle_observer.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_options.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_updates_observer.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/actor/test/fake_actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/test/fake_enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_factory.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_request.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/profile_context_resolver.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_test_utils.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_extractor_java_script_feature.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/policy/model/browser_management_service.h"
#import "ios/chrome/browser/policy/model/browser_management_service_factory.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#import "url/gurl.h"
#import "url/origin.h"

// TODO(crbug.com/556276928): Centralize fake observer across unit tests.
@interface FakeActorServiceTaskUpdatesObserver
    : NSObject <ActorTaskUpdatesObserver>
@property(nonatomic, assign) NSInteger registeredCount;
@property(nonatomic, assign) NSInteger stateChangeCount;
@property(nonatomic, copy) NSString* taskTitle;
@property(nonatomic, copy) void (^onStateChange)(actor::ActorTaskState);
// Returns the new states of the received transitions, in delivery order.
- (const std::vector<actor::ActorTaskState>&)states;
@end

@implementation FakeActorServiceTaskUpdatesObserver {
  std::vector<actor::ActorTaskState> _states;
}

- (const std::vector<actor::ActorTaskState>&)states {
  return _states;
}

- (void)didRegisterAsObserverForTaskID:(actor::ActorTaskId)taskID
                             taskTitle:(NSString*)taskTitle
                            taskUpdate:(NSString*)taskUpdate
                          currentState:(actor::ActorTaskState)state
                             webStates:(NSArray<NSNumber*>*)webStatesIDs {
  _registeredCount++;
  _taskTitle = [taskTitle copy];
}

- (void)actorTaskWithID:(actor::ActorTaskId)taskID
         didChangeState:(actor::ActorTaskState)newState
              fromState:(actor::ActorTaskState)oldState {
  _stateChangeCount++;
  _states.push_back(newState);
  if (_onStateChange) {
    _onStateChange(newState);
  }
}

@end

@interface FakeActorTaskLifecycleObserver
    : NSObject <ActorTaskLifecycleObserver>
@property(nonatomic, assign) NSInteger startedCount;
@property(nonatomic, assign) NSInteger stoppedCount;
// Value of `stoppedCount` at the end of the last start notification.
@property(nonatomic, assign) NSInteger stoppedCountAfterStart;
// Value of `startedCount` when the last stop was received.
@property(nonatomic, assign) NSInteger startedCountAtStop;
@property(nonatomic, assign) actor::ActorTaskId lastTaskID;
@property(nonatomic, assign) actor::TaskSourceInfo::Client lastSourceType;
// Final state carried by the last stop notification.
@property(nonatomic, assign) actor::ActorTaskState lastFinalState;
// Called during each start notification, immediately before sampling
// `stoppedCountAfterStart`.
@property(nonatomic, copy) void (^onStart)(actor::ActorTaskId taskID);
@end

@implementation FakeActorTaskLifecycleObserver

- (void)actorServiceDidStartTaskWithID:(actor::ActorTaskId)taskID
                            sourceInfo:
                                (const actor::TaskSourceInfo&)sourceInfo {
  _startedCount++;
  _lastTaskID = taskID;
  _lastSourceType = sourceInfo.type;
  if (_onStart) {
    _onStart(taskID);
  }
  _stoppedCountAfterStart = _stoppedCount;
}

- (void)actorServiceDidStopTaskWithID:(actor::ActorTaskId)taskID
                           sourceInfo:(const actor::TaskSourceInfo&)sourceInfo
                           finalState:(actor::ActorTaskState)finalState {
  _stoppedCount++;
  _startedCountAtStop = _startedCount;
  _lastTaskID = taskID;
  _lastSourceType = sourceInfo.type;
  _lastFinalState = finalState;
}

@end

namespace actor {

namespace {

constexpr int kPolicyEnabled = 0;
constexpr int kPolicyDisabled = 1;

// Id of a task that the tests never create.
constexpr ActorTaskId kUnknownTaskId(999);

// Confirm button label of the test confirmations.
constexpr char kTestButtonText[] = "Continue";

// Receives the terminal result of an interrupt.
using InterruptFuture =
    base::test::TestFuture<InterventionResult<InterruptTaskResult>>;

// Returns the provenance attributed to tasks created by these tests.
TaskSourceInfo TestSource() {
  return TaskSourceInfo(TaskSourceInfo::Client::kTest, /*id=*/std::nullopt);
}

class ObservingFakeWebState : public web::FakeWebState {
 public:
  void AddObserver(web::WebStateObserver* observer) override {
    web::FakeWebState::AddObserver(observer);
    has_observer_ = true;
  }
  void RemoveObserver(web::WebStateObserver* observer) override {
    web::FakeWebState::RemoveObserver(observer);
    has_observer_ = false;
  }
  bool has_observer() const { return has_observer_; }

 private:
  bool has_observer_ = false;
};

class MockActorTask : public ActorTask {
 public:
  MockActorTask(ActorTaskId task_id,
                const std::string& title,
                bool allow_incognito_web_states,
                AggregatedJournal* journal,
                ActorToolFactory* tool_factory,
                const ProfileContextResolver* profile_context_resolver,
                BrowserList* browser_list,
                base::OnceClosure on_stopped,
                bool* stop_called)
      : ActorTask(task_id,
                  title,
                  TestSource(),
                  allow_incognito_web_states,
                  journal,
                  tool_factory,
                  profile_context_resolver,
                  browser_list,
                  /*policy_checker=*/nullptr,
                  std::move(on_stopped)),
        stop_called_(stop_called) {}

  // Records the reason of the next `Stop()` in `stop_reason`.
  void RecordStopReason(std::optional<ActorTaskStoppedReason>* stop_reason) {
    stop_reason_ = stop_reason;
  }

  void Stop(ActorTaskStoppedReason stop_reason) override {
    if (stop_called_) {
      *stop_called_ = true;
    }
    if (stop_reason_) {
      *stop_reason_ = stop_reason;
    }
    ActorTask::Stop(stop_reason);
  }

 private:
  raw_ptr<bool> stop_called_;
  raw_ptr<std::optional<ActorTaskStoppedReason>> stop_reason_;
};

}  // namespace

class ActorServiceTest : public PlatformTest {
 public:
  explicit ActorServiceTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT)
      : task_environment_(time_source),
        web_client_(std::make_unique<web::FakeWebClient>()) {
    ActorServiceFactory::GetInstance();
    profile_ = TestProfileIOS::Builder().Build();
  }

  void SetUp() override {
    PlatformTest::SetUp();
    // Backgrounding is disabled so that these tests do not exercise it; the
    // worker and profile agent tests cover it.
    scoped_feature_list_.InitWithFeatures(
        {kPageActionMenu, kActorTools, kGeminiActor},
        {kEnableBackgroundContinuedProcessing});

    static_cast<web::FakeWebClient*>(web_client_.Get())
        ->SetJavaScriptFeatures({
            PageContextExtractorJavaScriptFeature::GetInstance(),
        });
  }

 protected:
  // Creates a non-incognito task attributed to `TestSource()` using
  // `policy_checker`.
  ActorTaskId CreateTaskWithPolicyChecker(
      ActorService* service,
      base::WeakPtr<EnterprisePolicyChecker> policy_checker,
      const std::string& title = "Test Task") {
    return service->CreateTask(
        ActorTaskOptions(title, TestSource(), std::move(policy_checker)));
  }

  // Creates a non-incognito task attributed to `TestSource()`.
  ActorTaskId CreateTask(ActorService* service,
                         const std::string& title = "Test Task") {
    return CreateTaskWithPolicyChecker(
        service, null_policy_checker_.GetWeakPtr(), title);
  }

  PerformActionsResult PerformActions(
      ActorService* service,
      ActorTaskId task_id,
      const std::vector<optimization_guide::proto::Action>& actions = {},
      const std::string& update = "Update",
      const absl::flat_hash_set<url::Origin>& added_writable_mainframe_origins =
          {}) {
    base::test::TestFuture<PerformActionsResult> future;
    service->PerformActions(task_id, actions, update,
                            added_writable_mainframe_origins,
                            future.GetCallback());
    return future.Take();
  }

  // Asks the user of `task_id` to confirm `title`; `future` gets the result.
  void RequestConfirmation(ActorService* service,
                           ActorTaskId task_id,
                           std::string_view title,
                           InterruptFuture& future) {
    ConfirmationInterrupt confirmation;
    confirmation.title = std::string(title);
    confirmation.button_text = kTestButtonText;
    service->InterruptTask(task_id, std::move(confirmation),
                           future.GetCallback());
  }

  void SwapTask(ActorService* service,
                ActorTaskId task_id,
                std::unique_ptr<ActorTask> task) {
    service->active_tasks_[task_id] = std::move(task);
  }

  // Returns the hook `ActorService::CreateTask` gives to the task `task_id`.
  base::OnceClosure MakeOnStoppedCallback(ActorService* service,
                                          ActorTaskId task_id) {
    return base::BindOnce(&ActorService::OnTaskStopped, service->GetWeakPtr(),
                          task_id);
  }

  // Returns whether the service still owns the task, whether active or
  // pending deletion.
  bool HasTask(ActorService* service, ActorTaskId task_id) {
    return service->active_tasks_.contains(task_id) ||
           service->pending_delete_tasks_.contains(task_id);
  }

  ActorTask* GetTask(ActorService* service, ActorTaskId task_id) {
    auto it = service->active_tasks_.find(task_id);
    return it != service->active_tasks_.end() ? it->second.get() : nullptr;
  }

  AggregatedJournal* GetJournal(ActorService* service) {
    return service->journal_.get();
  }

  // Completes the page context extraction that follows an act of `task_id`
  // with one page context and no action results.
  void CompleteActObservations(ActorService* service,
                               ActorTaskId task_id,
                               PerformActionsCallback callback) {
    std::vector<std::unique_ptr<TabObservationResponse>> contexts;
    contexts.push_back(std::make_unique<TabObservationResponse>(
        web::WebStateID::NewUnique(), PageContextWrapperCallbackResponse(),
        true));
    service->OnActObservationsComplete(
        task_id,
        GetJournal(service)->CreatePendingAsyncEntry(
            GURL(), task_id, MakeBrowserTrackUUID(task_id),
            "TabObservationController", /*details=*/{}),
        std::move(callback), PerformActionsResult(), std::move(contexts));
  }

  // Delivers a successful completion of the actions of `task_id` to `service`,
  // as `ActorTask::Act()` would.
  void CompleteAct(ActorService* service,
                   ActorTaskId task_id,
                   PerformActionsCallback callback) {
    service->OnActCompleted(task_id, std::move(callback),
                            MakeActionResults(mojom::ActionResultCode::kOk));
  }

  ActorToolFactory* GetToolFactory(ActorService* service) {
    return service->tool_factory_.get();
  }

  const ProfileContextResolver* GetProfileContextResolver(
      ActorService* service) {
    return service->profile_context_resolver_.get();
  }

  // Returns whether a PageContext extraction is in progress.
  bool HasPendingObservation(ActorService* service) {
    return !service->pending_observations_.empty();
  }

  // Returns an extractable WebState whose PageContext extraction never
  // completes, so that it only ends when the extraction times out.
  std::unique_ptr<web::FakeWebState> CreateWebStateWithHangingExtraction() {
    // URL of a page that a PageContext extraction accepts.
    static constexpr char kExtractableURL[] = "https://example.com";

    web::test::OverrideJavaScriptFeatures(
        profile_.get(), {PageContextExtractorJavaScriptFeature::GetInstance()});

    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(profile_.get());
    web_state->SetCurrentURL(GURL(kExtractableURL));
    web_state->SetContentsMimeType("text/html");

    auto main_frame =
        web::FakeWebFrame::CreateMainWebFrame(GURL(kExtractableURL));
    main_frame->set_browser_state(profile_.get());
    main_frame->set_force_timeout(true);
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    frames_manager->AddWebFrame(std::move(main_frame));
    web_state->SetWebFramesManager(
        PageContextExtractorJavaScriptFeature::GetInstance()
            ->GetSupportedContentWorld(),
        std::move(frames_manager));
    return web_state;
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_;
  NullEnterprisePolicyChecker null_policy_checker_;
  web::ScopedTestingWebClient web_client_;
  std::unique_ptr<TestProfileIOS> profile_;
};

class ActorServiceMockTimeTest : public ActorServiceTest {
 public:
  ActorServiceMockTimeTest()
      : ActorServiceTest(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

// Tests that `ActorService` is successfully created when the `kActorTools`
// feature is enabled.
TEST_F(ActorServiceTest, ServiceCreationWithFeatureEnabled) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  EXPECT_NE(nullptr, service);
}

using ActorServiceOptimizationGuideTest = PlatformTest;

// Tests that creating `ActorService` registers `GLIC_ACTION_PAGE_BLOCK` with
// `OptimizationGuideService`.
TEST_F(ActorServiceOptimizationGuideTest,
       RegistersSensitiveSiteOptimizationType) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kPageActionMenu, kActorTools, kGeminiActor,
       optimization_guide::features::kOptimizationHints},
      {kEnableBackgroundContinuedProcessing});
  IOSChromeScopedTestingLocalState scoped_testing_local_state;
  web::WebTaskEnvironment task_environment;

  TestProfileIOS::Builder builder;
  builder.AddTestingFactory(
      OptimizationGuideServiceFactory::GetInstance(),
      OptimizationGuideServiceFactory::GetDefaultFactory());
  std::unique_ptr<TestProfileIOS> profile = std::move(builder).Build();

  ActorService* service = ActorServiceFactory::GetForProfile(profile.get());
  ASSERT_NE(service, nullptr);

  OptimizationGuideService* optimization_guide_service =
      OptimizationGuideServiceFactory::GetForProfile(profile.get());
  ASSERT_NE(optimization_guide_service, nullptr);
  EXPECT_TRUE(optimization_guide_service->GetHintsManager()
                  ->registered_optimization_types()
                  .Has(optimization_guide::proto::GLIC_ACTION_PAGE_BLOCK));
}

// Tests that `ActorService` is not created when the `kActorTools` feature is
// disabled.
TEST_F(ActorServiceTest, ServiceCreationWithFeatureDisabled) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndDisableFeature(kActorTools);

  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  EXPECT_EQ(nullptr, service);
}

// Tests that `CreateTask` generates unique IDs for sequential tasks.
TEST_F(ActorServiceTest, CreateTaskGeneratesUniqueIds) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  std::set<ActorTaskId> task_ids;
  for (int i = 0; i < 100; ++i) {
    ActorTaskId task_id = CreateTask(service);
    EXPECT_FALSE(task_id.is_null());
    EXPECT_TRUE(task_ids.insert(task_id).second);
  }
}

// Tests that an act replies with the observation of its controlled WebState.
TEST_F(ActorServiceTest, PerformActionsObservesControlledWebState) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  // A `FakeWebState` has no HTTP(S) URL, so its extraction replies
  // `kPageNotExtractableError`.
  web::FakeWebState web_state;
  service->AddControlledWebState(task_id, &web_state);

  const PerformActionsResult result = PerformActions(service, task_id);
  ASSERT_EQ(1u, result.page_contexts.size());
  ASSERT_NE(nullptr, result.page_contexts[0]);
  EXPECT_EQ(web_state.GetUniqueIdentifier(), result.page_contexts[0]->tab_id);
  EXPECT_EQ(base::unexpected(PageContextWrapperError::kPageNotExtractableError),
            result.page_contexts[0]->page_context_response);
}

// Tests that an act whose controlled WebState was destroyed replies without an
// observation.
TEST_F(ActorServiceTest,
       PerformActionsWithDestroyedWebStateRepliesNoObservation) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  auto web_state = std::make_unique<web::FakeWebState>();
  service->AddControlledWebState(task_id, web_state.get());
  web_state.reset();

  const PerformActionsResult result = PerformActions(service, task_id);
  EXPECT_TRUE(result.action_results.empty());
  EXPECT_TRUE(result.page_contexts.empty());
}

// Tests that an act's tab observation times out after the configured
// `ActorTabObservationPageContextTimeout` duration.
TEST_F(ActorServiceMockTimeTest, PerformActionsObservationTimeout) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kGeminiActor, {{"ActorTabObservationPageContextTimeout", "500ms"}});

  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  std::unique_ptr<web::FakeWebState> fake_web_state =
      CreateWebStateWithHangingExtraction();
  service->AddControlledWebState(task_id, fake_web_state.get());

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {}, "Update", {}, future.GetCallback());

  task_environment_.FastForwardBy(base::Milliseconds(400));
  ASSERT_TRUE(HasPendingObservation(service));
  EXPECT_FALSE(future.IsReady());

  task_environment_.FastForwardBy(base::Milliseconds(100));
  ASSERT_TRUE(future.IsReady());
  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.page_contexts.size());
  ASSERT_NE(nullptr, result.page_contexts[0]);
  EXPECT_EQ(base::unexpected(PageContextWrapperError::kTimeout),
            result.page_contexts[0]->page_context_response);
}

// Tests that an act whose tab observation is still in progress when the service
// shuts down never replies, and that the observation's journal entries are
// destroyed with it rather than outliving the journal.
TEST_F(ActorServiceMockTimeTest, ShutdownDropsActWithInProgressObservation) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  std::unique_ptr<web::FakeWebState> fake_web_state =
      CreateWebStateWithHangingExtraction();
  web::FakeWebState* fake_web_state_ptr = fake_web_state.get();
  test_browser->GetWebStateList()->InsertWebState(std::move(fake_web_state));
  service->AddControlledWebState(task_id, fake_web_state_ptr);

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  // Run the command, whose empty act completes and posts its completion.
  RunAlreadyPostedTasks();
  // Run the act completion, which starts the observation.
  RunAlreadyPostedTasks();
  ASSERT_TRUE(HasPendingObservation(service));
  ASSERT_FALSE(future.IsReady());

  service->Shutdown();
  // `Shutdown()` released the extraction, and with it the barrier holding the
  // journal entry.
  EXPECT_FALSE(HasPendingObservation(service));
  // Go past the extraction timeout, which would otherwise have replied.
  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  EXPECT_FALSE(future.IsReady());

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that GetWebStateForID returns nullptr for a tab that is not controlled
// by the task.
TEST_F(ActorServiceTest, GetWebStateForID_NotControlled) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  web::WebStateID web_state_id = fake_web_state->GetUniqueIdentifier();

  test_browser->GetWebStateList()->InsertWebState(std::move(fake_web_state));

  web::WebState* resolved_web_state =
      service->GetWebStateForID(web_state_id, task_id);
  // Should be nullptr because the tab is not controlled by the task.
  EXPECT_EQ(nullptr, resolved_web_state);

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that GetWebStateForID finds a tab that is controlled by the task.
TEST_F(ActorServiceTest, GetWebStateForID_Controlled) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  web::WebStateID web_state_id = fake_web_state->GetUniqueIdentifier();
  web::WebState* fake_web_state_ptr = fake_web_state.get();

  test_browser->GetWebStateList()->InsertWebState(std::move(fake_web_state));

  // Make the tab controlled by the task by performing an action targeting it.
  std::vector<optimization_guide::proto::Action> actions;
  actions.push_back(MakeSuccessfulActorAction(web_state_id));
  PerformActions(service, task_id, actions);

  EXPECT_EQ(fake_web_state_ptr,
            service->GetWebStateForID(web_state_id, task_id));

  web::WebState* resolved_web_state =
      service->GetWebStateForID(web_state_id, task_id);
  EXPECT_NE(nullptr, resolved_web_state);
  EXPECT_EQ(web_state_id, resolved_web_state->GetUniqueIdentifier());
  EXPECT_EQ(fake_web_state_ptr, resolved_web_state);

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that AddControlledWebState correctly adds a WebState so that
// GetWebStateForID finds it immediately before any actions are performed.
TEST_F(ActorServiceTest, AddControlledWebState) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  web::WebStateID web_state_id = fake_web_state->GetUniqueIdentifier();
  web::WebState* fake_web_state_ptr = fake_web_state.get();

  test_browser->GetWebStateList()->InsertWebState(std::move(fake_web_state));

  EXPECT_EQ(nullptr, service->GetWebStateForID(web_state_id, task_id));

  service->AddControlledWebState(task_id, fake_web_state_ptr);

  EXPECT_EQ(fake_web_state_ptr,
            service->GetWebStateForID(web_state_id, task_id));

  browser_list->RemoveBrowser(test_browser.get());
}

// Test that `PerformActions` issued while a previous request is executing is
// rejected with `kExecutionEngineExistingAction` without adding its target
// WebState to the task.
TEST_F(ActorServiceTest, PerformActionsWhileActingDoesNotAddWebStates) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  web::WebStateID web_state_id = fake_web_state->GetUniqueIdentifier();
  test_browser->GetWebStateList()->InsertWebState(std::move(fake_web_state));

  // Untargeted, so the first request stays in flight until its tool completes.
  base::test::TestFuture<PerformActionsResult> first_future;
  service->PerformActions(task_id, {MakeSuccessfulActorAction()}, "First",
                          /*added_writable_mainframe_origins=*/{},
                          first_future.GetCallback());
  ASSERT_FALSE(first_future.IsReady());

  base::test::TestFuture<PerformActionsResult> second_future;
  service->PerformActions(
      task_id, {MakeSuccessfulActorAction(web_state_id)}, "Second",
      /*added_writable_mainframe_origins=*/{}, second_future.GetCallback());
  EXPECT_FALSE(second_future.IsReady());
  EXPECT_EQ(nullptr, service->GetWebStateForID(web_state_id, task_id));

  const PerformActionsResult& second_result = second_future.Get();
  ASSERT_EQ(1u, second_result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kExecutionEngineExistingAction,
            second_result.action_results[0].tool_result.code());
  EXPECT_EQ(nullptr, service->GetWebStateForID(web_state_id, task_id));
  EXPECT_TRUE(HasJournalEntryWithDetail(
      *GetJournal(service), "ActorService::PerformActions", "error",
      base::StringPrintf(
          "Act rejected with mojom::ActionResultCode[%d]",
          std::to_underlying(
              mojom::ActionResultCode::kExecutionEngineExistingAction))));

  ASSERT_TRUE(first_future.Wait());

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that `PerformActions` during a pending confirmation is rejected without
// adding its target WebState.
TEST_F(ActorServiceTest, PerformActionsWhileInterruptedDoesNotAddWebStates) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  web::WebStateID web_state_id = fake_web_state->GetUniqueIdentifier();
  test_browser->GetWebStateList()->InsertWebState(std::move(fake_web_state));

  InterruptFuture interrupt_future;
  RequestConfirmation(service, task_id, "Please confirm", interrupt_future);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));

  base::test::TestFuture<PerformActionsResult> act_future;
  service->PerformActions(task_id, {MakeSuccessfulActorAction(web_state_id)},
                          "Act", {}, act_future.GetCallback());
  const PerformActionsResult& result = act_future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kExecutionEngineExistingAction,
            result.action_results[0].tool_result.code());
  EXPECT_EQ(nullptr, service->GetWebStateForID(web_state_id, task_id));
  EXPECT_FALSE(interrupt_future.IsReady());

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that GetWebStateForID does not find a tab in an incognito browser if
// the task does not allow incognito.
TEST_F(ActorServiceTest, GetWebStateForID_Incognito_NotAllowed) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());

  ProfileIOS* incognito_profile = profile_->GetOffTheRecordProfile();
  auto incognito_browser = std::make_unique<TestBrowser>(incognito_profile);
  browser_list->AddBrowser(incognito_browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  web::WebStateID web_state_id = fake_web_state->GetUniqueIdentifier();

  incognito_browser->GetWebStateList()->InsertWebState(
      std::move(fake_web_state));

  web::WebState* resolved_web_state =
      service->GetWebStateForID(web_state_id, task_id);
  EXPECT_EQ(nullptr, resolved_web_state);

  browser_list->RemoveBrowser(incognito_browser.get());
}

// Tests that CreateTask crashes when trying to allow incognito web states,
// as it is not yet supported.
TEST_F(ActorServiceTest, CreateTask_Incognito_Crashes) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskOptions options("Test Task", TestSource(),
                           null_policy_checker_.GetWeakPtr());
  options.allow_incognito_web_states = true;
  EXPECT_DEATH_IF_SUPPORTED(service->CreateTask(std::move(options)), "");
}

// Tests that GetWebStateForID returns nullptr when the task is not found.
TEST_F(ActorServiceTest, GetWebStateForID_TaskNotFound) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  // Use a task ID that doesn't exist.
  ActorTaskId invalid_task_id = ActorTaskId(999);

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  web::WebStateID web_state_id = fake_web_state->GetUniqueIdentifier();

  web::WebState* resolved_web_state =
      service->GetWebStateForID(web_state_id, invalid_task_id);
  EXPECT_EQ(nullptr, resolved_web_state);
}

// Tests that GetActiveTaskState returns the state of the active task, or
// nullopt if there are no active tasks.
TEST_F(ActorServiceTest, GetActiveTaskState) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  // No active tasks returns nullopt.
  EXPECT_EQ(std::nullopt, service->GetActiveTaskState());

  CreateTask(service);
  EXPECT_EQ(ActorTaskState::kInit, service->GetActiveTaskState());
}

// Tests that PerformActions completes immediately when the WebState is not
// loading.
TEST_F(ActorServiceTest, PerformActions_NoLoading_InstantCompletion) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  auto* fake_web_state_ptr = fake_web_state.get();
  test_browser->GetWebStateList()->InsertWebState(std::move(fake_web_state));

  std::vector<optimization_guide::proto::Action> actions;
  actions.push_back(
      MakeSuccessfulActorAction(fake_web_state_ptr->GetUniqueIdentifier()));

  PerformActionsResult result = PerformActions(service, task_id, actions);
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_TRUE(result.action_results[0].tool_result.IsOk());

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that PerformActions logs the actions proto to AggregatedJournal.
TEST_F(ActorServiceTest, PerformActions_LogsActionsToJournal) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId invalid_task_id = ActorTaskId(999);

  optimization_guide::proto::Action action;
  action.mutable_wait()->set_wait_time_ms(0);
  std::vector<optimization_guide::proto::Action> actions = {action};

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(invalid_task_id, actions, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  PerformActionsResult result = future.Take();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            result.action_results[0].tool_result.code());

  EXPECT_TRUE(HasJournalEntry(*GetJournal(service), "PerformActions"));
  EXPECT_TRUE(HasJournalEntryWithDetail(
      *GetJournal(service), "PerformActions", "proto_type",
      "chrome_intelligence_proto_features.Actions"));
}

// Tests that `PerformActionsFinished` is logged with the code of the first
// failed action once a batch of actions finishes.
TEST_F(ActorServiceTest, PerformActions_LogsPerformActionsFinished) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  RecordingJournalObserver observer(*GetJournal(service));

  ActorTaskId task_id = CreateTask(service);
  PerformActionsResult result =
      PerformActions(service, task_id, {MakeFailingActorAction()});
  ASSERT_EQ(1u, result.action_results.size());
  const mojom::ActionResultCode failure_code =
      result.action_results[0].tool_result.code();
  ASSERT_NE(mojom::ActionResultCode::kOk, failure_code);

  std::vector<const mojom::JournalEntry*> entries =
      observer.EntriesNamed("PerformActionsFinished");
  ASSERT_EQ(1u, entries.size());
  EXPECT_EQ(mojom::JournalEntryType::kInstant, entries[0]->type);
  EXPECT_EQ(MakeBrowserTrackUUID(task_id), entries[0]->track_uuid);
  EXPECT_EQ(base::ToString(failure_code),
            FindJournalDetail(*entries[0], "result_code"));
}

// Tests that no `TabObservationController` slice is logged when a batch of
// actions leaves no WebState to observe.
TEST_F(ActorServiceTest,
       PerformActions_NoObservedWebState_SkipsTabObservationController) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  RecordingJournalObserver observer(*GetJournal(service));

  ActorTaskId task_id = CreateTask(service);
  PerformActions(service, task_id);

  std::vector<const mojom::JournalEntry*> finished_entries =
      observer.EntriesNamed("PerformActionsFinished");
  ASSERT_EQ(1u, finished_entries.size());
  EXPECT_EQ("kOk", FindJournalDetail(*finished_entries[0], "result_code"));
  EXPECT_TRUE(observer.EntriesNamed("TabObservationController").empty());
  EXPECT_TRUE(observer.EntriesNamed("RequestTabObservation").empty());
}

// Tests that the tab observation following a batch of actions is wrapped in a
// `TabObservationController` slice, with each `RequestTabObservation` slice
// nested under it on the task's Browser track.
TEST_F(ActorServiceTest,
       PerformActions_WrapsRequestTabObservationInTabObservationController) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  RecordingJournalObserver observer(*GetJournal(service));

  ActorTaskId task_id = CreateTask(service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  auto* fake_web_state_ptr = fake_web_state.get();
  test_browser->GetWebStateList()->InsertWebState(std::move(fake_web_state));

  PerformActionsResult result = PerformActions(
      service, task_id,
      {MakeSuccessfulActorAction(fake_web_state_ptr->GetUniqueIdentifier())});
  ASSERT_EQ(1u, result.action_results.size());
  ASSERT_TRUE(result.action_results[0].tool_result.IsOk());
  ASSERT_EQ(1u, result.page_contexts.size());

  std::vector<std::pair<mojom::JournalEntryType, std::string>>
      observation_entries;
  for (const mojom::JournalEntryPtr& entry : observer.entries()) {
    if (entry->event != "TabObservationController" &&
        entry->event != "RequestTabObservation") {
      continue;
    }
    EXPECT_EQ(MakeBrowserTrackUUID(task_id), entry->track_uuid);
    observation_entries.emplace_back(entry->type, entry->event);
  }
  EXPECT_THAT(
      observation_entries,
      testing::ElementsAre(
          testing::Pair(mojom::JournalEntryType::kBegin,
                        "TabObservationController"),
          testing::Pair(mojom::JournalEntryType::kBegin,
                        "RequestTabObservation"),
          testing::Pair(mojom::JournalEntryType::kEnd, "RequestTabObservation"),
          testing::Pair(mojom::JournalEntryType::kEnd,
                        "TabObservationController")));
  EXPECT_TRUE(IsStrictlyNestedPerTrack(observer.entries()));

  std::vector<const mojom::JournalEntry*> controller_entries =
      observer.EntriesNamed("TabObservationController");
  ASSERT_FALSE(controller_entries.empty());
  EXPECT_EQ("kOk", FindJournalDetail(*controller_entries[0], "result_code"));
  EXPECT_EQ("false", FindJournalDetail(*controller_entries[0],
                                       "skip_async_observation_information"));

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that PerformActions is deferred when the WebState is loading, and only
// resolves when loading completes.
TEST_F(ActorServiceTest, PerformActions_Loading_DeferredUntilStopLoading) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<ObservingFakeWebState>();
  auto* fake_web_state_ptr = fake_web_state.get();
  test_browser->GetWebStateList()->InsertWebState(std::move(fake_web_state));

  // Set the WebState to a loading state.
  fake_web_state_ptr->SetLoading(true);

  std::vector<optimization_guide::proto::Action> actions;
  actions.push_back(
      MakeSuccessfulActorAction(fake_web_state_ptr->GetUniqueIdentifier()));

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, actions, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());

  // Wait until the task has deferred the completion callback (i.e. started
  // observing the loading web state).
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return fake_web_state_ptr->has_observer(); }));

  // Gating: The callback should not be executed yet because the page is
  // loading.
  EXPECT_FALSE(future.IsReady());

  // Stop the load.
  fake_web_state_ptr->SetLoading(false);

  // Now the callback should execute successfully.
  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_TRUE(result.action_results[0].tool_result.IsOk());

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that a loading WebState times out after 5 seconds, forcing the
// deferred PerformActions callback to run to prevent hanging.
TEST_F(ActorServiceMockTimeTest,
       PerformActions_Loading_TimeoutResolvesCallback) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<ObservingFakeWebState>();
  auto* fake_web_state_ptr = fake_web_state.get();
  test_browser->GetWebStateList()->InsertWebState(std::move(fake_web_state));

  // Set the WebState to a loading state.
  fake_web_state_ptr->SetLoading(true);

  std::vector<optimization_guide::proto::Action> actions;
  actions.push_back(
      MakeSuccessfulActorAction(fake_web_state_ptr->GetUniqueIdentifier()));

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, actions, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());

  task_environment_.FastForwardBy(base::Seconds(0));

  // Callback should be deferred.
  EXPECT_FALSE(future.IsReady());

  // Fast forward the environment by 7 seconds to trigger the load timeout.
  task_environment_.FastForwardBy(base::Seconds(7));

  // The callback must be resolved now due to the timeout.
  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_TRUE(result.action_results[0].tool_result.IsOk());

  browser_list->RemoveBrowser(test_browser.get());
}

// Test that StopTask calls Stop() on the task, removes it from the active
// tasks, and destroys it asynchronously.
TEST_F(ActorServiceTest, StopTask) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);

  // Verify that the task exists in service's active tasks.
  ASSERT_TRUE(HasTask(service, task_id));

  // Swap the task with our MockActorTask.
  bool stop_called = false;
  SwapTask(service, task_id,
           std::make_unique<MockActorTask>(
               task_id, "Test Task",
               /*allow_incognito_web_states=*/false, GetJournal(service),
               GetToolFactory(service), GetProfileContextResolver(service),
               BrowserListFactory::GetForProfile(profile_.get()),
               MakeOnStoppedCallback(service, task_id), &stop_called));

  // Stop the task.
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  EXPECT_FALSE(stop_called);
  EXPECT_NE(nullptr, GetTask(service, task_id));

  // Run the enqueued stop only; the deletion it enqueues runs afterwards.
  RunAlreadyPostedTasks();

  // Verify that Stop() was called on our MockActorTask.
  EXPECT_TRUE(stop_called);

  // Verify the task is inactive once stopped but only destroyed once the
  // enqueued deletion runs.
  EXPECT_EQ(std::nullopt, service->GetActiveTaskState());
  EXPECT_EQ(nullptr, GetTask(service, task_id));
  EXPECT_TRUE(HasTask(service, task_id));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, task_id); }));
}

// Tests that `StopTaskControllingWebState` only stops the task controlling
// the WebState, and leaves other tasks active.
TEST_F(ActorServiceTest, StopTaskControllingWebState) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto controlled_web_state = std::make_unique<web::FakeWebState>();
  web::WebState* controlled_web_state_ptr = controlled_web_state.get();
  test_browser->GetWebStateList()->InsertWebState(
      std::move(controlled_web_state));
  auto other_web_state = std::make_unique<web::FakeWebState>();
  web::WebState* other_web_state_ptr = other_web_state.get();
  test_browser->GetWebStateList()->InsertWebState(std::move(other_web_state));

  ActorTaskId controlling_task_id = CreateTask(service);
  service->AddControlledWebState(controlling_task_id, controlled_web_state_ptr);
  ActorTaskId other_task_id = CreateTask(service);
  service->AddControlledWebState(other_task_id, other_web_state_ptr);

  service->StopTaskControllingWebState(controlled_web_state_ptr,
                                       ActorTaskStoppedReason::kStoppedByUser);
  // The stop is enqueued, so the task is still active until it runs.
  EXPECT_NE(nullptr, GetTask(service, controlling_task_id));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !HasTask(service, controlling_task_id); }));
  EXPECT_NE(nullptr, GetTask(service, other_task_id));

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that `StopTaskControllingWebState` stops with the given reason, and
// that it stops every task controlling the WebState as long as a WebState can
// still be controlled by several tasks.
// TODO(crbug.com/592706874): Use a single task once it is enforced.
TEST_F(ActorServiceTest, StopTaskControllingWebState_MultipleTasks) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  web::WebState* fake_web_state_ptr = fake_web_state.get();
  test_browser->GetWebStateList()->InsertWebState(std::move(fake_web_state));

  std::optional<ActorTaskStoppedReason> first_stop_reason;
  std::optional<ActorTaskStoppedReason> second_stop_reason;
  ActorTaskId first_task_id = CreateTask(service);
  ActorTaskId second_task_id = CreateTask(service);
  const auto swap_with_recording_task =
      [&](ActorTaskId task_id,
          std::optional<ActorTaskStoppedReason>* stop_reason) {
        auto task = std::make_unique<MockActorTask>(
            task_id, "Test Task", /*allow_incognito_web_states=*/false,
            GetJournal(service), GetToolFactory(service),
            GetProfileContextResolver(service), browser_list,
            MakeOnStoppedCallback(service, task_id), /*stop_called=*/nullptr);
        task->RecordStopReason(stop_reason);
        SwapTask(service, task_id, std::move(task));
      };
  swap_with_recording_task(first_task_id, &first_stop_reason);
  swap_with_recording_task(second_task_id, &second_stop_reason);
  service->AddControlledWebState(first_task_id, fake_web_state_ptr);
  service->AddControlledWebState(second_task_id, fake_web_state_ptr);

  service->StopTaskControllingWebState(fake_web_state_ptr,
                                       ActorTaskStoppedReason::kTabDetached);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !HasTask(service, first_task_id) &&
           !HasTask(service, second_task_id);
  }));
  EXPECT_EQ(ActorTaskStoppedReason::kTabDetached, first_stop_reason);
  EXPECT_EQ(ActorTaskStoppedReason::kTabDetached, second_stop_reason);

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that `StopTaskControllingWebState` stops the task even if the
// WebState is closed before the enqueued stop runs.
TEST_F(ActorServiceTest, StopTaskControllingWebState_WebStateClosedFirst) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  web::WebState* fake_web_state_ptr = fake_web_state.get();
  test_browser->GetWebStateList()->InsertWebState(std::move(fake_web_state));

  ActorTaskId task_id = CreateTask(service);
  service->AddControlledWebState(task_id, fake_web_state_ptr);

  service->StopTaskControllingWebState(fake_web_state_ptr,
                                       ActorTaskStoppedReason::kStoppedByUser);
  test_browser->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kUserAction);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, task_id); }));

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that `StopTaskControllingWebState` leaves tasks active when none
// controls the WebState.
TEST_F(ActorServiceTest, StopTaskControllingWebState_NotControlled) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  web::FakeWebState uncontrolled_web_state;

  service->StopTaskControllingWebState(&uncontrolled_web_state,
                                       ActorTaskStoppedReason::kStoppedByUser);
  FlushCurrentSequence();

  EXPECT_NE(nullptr, GetTask(service, task_id));
}

// Tests that `StopTaskControllingWebState` leaves tasks active when given no
// WebState.
TEST_F(ActorServiceTest, StopTaskControllingWebState_NullWebState) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);

  service->StopTaskControllingWebState(nullptr,
                                       ActorTaskStoppedReason::kStoppedByUser);
  FlushCurrentSequence();

  EXPECT_NE(nullptr, GetTask(service, task_id));
}

// Test that a task-scoped observer only receives updates for its task and
// stops receiving them once removed.
TEST_F(ActorServiceTest, TaskScopedUpdatesObserver) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId observed_task_id = CreateTask(service, "Observed Task");
  ActorTaskId other_task_id = CreateTask(service, "Other Task");

  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  EXPECT_TRUE(service->AddTaskUpdatesObserver(observed_task_id, observer));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.registeredCount == 1; }));
  EXPECT_NSEQ(@"Observed Task", observer.taskTitle);

  // Neither other tasks nor newly created tasks notify the observer.
  service->StopTask(other_task_id, ActorTaskStoppedReason::kStoppedByUser);
  CreateTask(service, "New Task");
  FlushCurrentSequence();
  EXPECT_EQ(1, observer.registeredCount);
  EXPECT_EQ(0, observer.stateChangeCount);

  service->RemoveTaskUpdatesObserver(observed_task_id, observer);
  service->StopTask(observed_task_id, ActorTaskStoppedReason::kStoppedByUser);
  FlushCurrentSequence();
  EXPECT_EQ(0, observer.stateChangeCount);
}

// Test that adding a task-scoped observer fails for an unknown task.
TEST_F(ActorServiceTest, AddTaskScopedUpdatesObserverFailures) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, task_id); }));

  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  EXPECT_FALSE(service->AddTaskUpdatesObserver(task_id, observer));
  EXPECT_EQ(0, observer.registeredCount);
}

// Tests that a task lifecycle observer is notified asynchronously, with the
// task source, when a task is started and stopped, and that the stop
// notification is delivered after the task has left the active tasks.
TEST_F(ActorServiceTest, TaskLifecycleObserverNotifiedOnStartAndStop) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(observer);
  // Complete the registration, so that the check below covers the start
  // notification itself.
  FlushCurrentSequence();

  ActorTaskId task_id = CreateTask(service);
  EXPECT_EQ(0, observer.startedCount);
  FlushCurrentSequence();
  EXPECT_EQ(1, observer.startedCount);
  EXPECT_EQ(task_id, observer.lastTaskID);
  EXPECT_EQ(TaskSourceInfo::Client::kTest, observer.lastSourceType);

  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  RunAlreadyPostedTasks();
  EXPECT_EQ(nullptr, GetTask(service, task_id));
  EXPECT_EQ(0, observer.stoppedCount);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return observer.stoppedCount == 1 && !HasTask(service, task_id);
  }));
  EXPECT_EQ(task_id, observer.lastTaskID);
  EXPECT_EQ(ActorTaskState::kCancelled, observer.lastFinalState);

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests that adding a task lifecycle observer when a task is already active
// does not replay its start, even if the start was not delivered yet, but still
// notifies when that task stops.
TEST_F(ActorServiceTest, LateAddedTaskLifecycleObserverNotReplayed) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service, "Active Task");

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(observer);
  FlushCurrentSequence();
  EXPECT_EQ(0, observer.startedCount);

  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  FlushCurrentSequence();
  EXPECT_EQ(1, observer.stoppedCount);
  EXPECT_EQ(task_id, observer.lastTaskID);
  EXPECT_EQ(0, observer.startedCount);

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests broadcasting to multiple task lifecycle observers and selective
// removal.
TEST_F(ActorServiceTest, MultipleTaskLifecycleObserversBroadcastAndRemoval) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeActorTaskLifecycleObserver* observer1 =
      [[FakeActorTaskLifecycleObserver alloc] init];
  FakeActorTaskLifecycleObserver* observer2 =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(observer1);
  service->AddTaskLifecycleObserver(observer2);

  ActorTaskId task_id = CreateTask(service, "Shared Task");
  FlushCurrentSequence();
  EXPECT_EQ(1, observer1.startedCount);
  EXPECT_EQ(1, observer2.startedCount);

  // Stopping the task should only notify the remaining observer.
  service->RemoveTaskLifecycleObserver(observer1);
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  FlushCurrentSequence();
  EXPECT_EQ(0, observer1.stoppedCount);
  EXPECT_EQ(1, observer2.stoppedCount);

  // Creating a new task should only notify the remaining observer.
  CreateTask(service, "Next Task");
  FlushCurrentSequence();
  EXPECT_EQ(1, observer1.startedCount);
  EXPECT_EQ(2, observer2.startedCount);

  service->RemoveTaskLifecycleObserver(observer2);
}

// Tests that adding a duplicate task lifecycle observer is ignored.
TEST_F(ActorServiceTest, DuplicateTaskLifecycleObserverIgnored) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(observer);
  service->AddTaskLifecycleObserver(observer);

  CreateTask(service);
  FlushCurrentSequence();
  EXPECT_EQ(1, observer.startedCount);

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests that a task lifecycle observer removed before a pending notification is
// delivered does not receive it.
TEST_F(ActorServiceTest,
       TaskLifecycleObserverRemovedBeforeDeliveryNotNotified) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(observer);
  // Complete the registration, so that the removal below cancels a pending
  // notification rather than a pending registration.
  FlushCurrentSequence();

  CreateTask(service);
  service->RemoveTaskLifecycleObserver(observer);
  FlushCurrentSequence();
  EXPECT_EQ(0, observer.startedCount);
}

// Tests that a task lifecycle observer stopping a task from its start
// notification runs outside `CreateTask()`, and receives the stop on a later
// turn.
TEST_F(ActorServiceTest, TaskLifecycleObserverStopsTaskFromStart) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  observer.onStart = ^(ActorTaskId task_id) {
    service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  };
  service->AddTaskLifecycleObserver(observer);
  // Complete the registration, so that the check below covers the start
  // notification itself.
  FlushCurrentSequence();

  ActorTaskId task_id = CreateTask(service);
  EXPECT_EQ(0, observer.startedCount);

  // Delivers the start, from which the observer stops the task, posting the
  // stop.
  RunAlreadyPostedTasks();
  EXPECT_EQ(1, observer.startedCount);
  EXPECT_EQ(0, observer.stoppedCount);

  // Delivers the stop.
  FlushCurrentSequence();
  EXPECT_EQ(1, observer.stoppedCount);
  EXPECT_EQ(0, observer.stoppedCountAfterStart);
  EXPECT_EQ(1, observer.startedCountAtStop);
  EXPECT_EQ(task_id, observer.lastTaskID);

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests that a task stopped right after its creation is reported as started
// before it is reported as stopped, and that its start notification runs ahead
// of the queued stop, so it can still add task-scoped update observers.
TEST_F(ActorServiceTest, TaskLifecycleStartDeliveredBeforeStop) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(observer);

  FakeActorServiceTaskUpdatesObserver* updates_observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  __block bool add_updates_observer_result = false;
  observer.onStart = ^(ActorTaskId started_task_id) {
    add_updates_observer_result =
        service->AddTaskUpdatesObserver(started_task_id, updates_observer);
  };

  ActorTaskId task_id = CreateTask(service);
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  FlushCurrentSequence();
  EXPECT_EQ(1, observer.stoppedCount);
  EXPECT_EQ(1, observer.startedCountAtStop);
  EXPECT_EQ(1, observer.startedCount);
  EXPECT_TRUE(add_updates_observer_result);

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests that a task-scoped observer added after a stop was enqueued, but before
// it ran, receives the registration snapshot and then the stop.
TEST_F(ActorServiceTest, TaskScopedObserverAddedAfterStopReceivesStop) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);

  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  EXPECT_TRUE(service->AddTaskUpdatesObserver(task_id, observer));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !observer.states.empty() &&
           observer.states.back() == ActorTaskState::kCancelled &&
           !HasTask(service, task_id);
  }));
  EXPECT_EQ(1, observer.registeredCount);
  EXPECT_FALSE(HasTask(service, task_id));
}

// Tests that actions enqueued after a stop are rejected with `kTaskWentAway`.
TEST_F(ActorServiceTest, PerformActionsAfterStopTaskRepliesTaskWentAway) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);

  PerformActionsResult result = PerformActions(service, task_id);
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            result.action_results[0].tool_result.code());
}

// Tests that commands run in call order: the act runs before the stop.
TEST_F(ActorServiceTest, CommandsRunInCallOrder) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  ASSERT_TRUE(service->AddTaskUpdatesObserver(task_id, observer));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.registeredCount == 1; }));
  const size_t base_count = observer.states.size();

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  ASSERT_TRUE(future.Wait());
  // The act's completion runs after the stop, so it replies `kTaskWentAway`.
  ASSERT_EQ(1u, future.Get().action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            future.Get().action_results[0].tool_result.code());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return observer.states.size() >= base_count + 3; }));

  // An empty act completes within its command, so it transitions to `kActing`
  // then `kReflecting` before the stop transitions to `kCancelled`. A stop
  // running first would transition to `kCancelled` only.
  const std::vector<ActorTaskState> expected_states = {
      ActorTaskState::kActing, ActorTaskState::kReflecting,
      ActorTaskState::kCancelled};
  EXPECT_EQ(expected_states,
            std::vector<ActorTaskState>(observer.states.begin() + base_count,
                                        observer.states.end()));
}

// Tests that a stop queued behind an interrupt ends the task, replies
// `kTaskWentAway` and reports a single stop.
TEST_F(ActorServiceTest, StopQueuedAfterInterruptStopsTask) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(observer);
  ActorTaskId task_id = CreateTask(service);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(InterventionError::kTaskWentAway, future.Get().error());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.stoppedCount == 1; }));
  EXPECT_FALSE(HasTask(service, task_id));
  EXPECT_EQ(ActorTaskState::kCancelled, observer.lastFinalState);
  EXPECT_EQ(1, observer.stoppedCount);

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests that commands issued from a reply run after the commands they follow.
TEST_F(ActorServiceTest, CommandsIssuedFromReplyRunInCallOrder) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(
      task_id, {}, "Update", /*added_writable_mainframe_origins=*/{},
      base::BindOnce(
          [](ActorService* service, ActorTaskId task_id,
             PerformActionsCallback callback, PerformActionsResult result) {
            service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
            service->PerformActions(task_id, {}, "Update",
                                    /*added_writable_mainframe_origins=*/{},
                                    std::move(callback));
          },
          base::Unretained(service), task_id, future.GetCallback()));

  ASSERT_TRUE(future.Wait());
  ASSERT_EQ(1u, future.Get().action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            future.Get().action_results[0].tool_result.code());
}

// Tests that a command for an unknown task replies after two hops: the queued
// command, then its posted reply. This is internal structure, not the public
// contract, that the `ShutdownDropsPosted*` tests rely on to call `Shutdown()`
// between the two.
TEST_F(ActorServiceTest, CommandForUnknownTaskRepliesAfterTwoHops) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(kUnknownTaskId, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  RunAlreadyPostedTasks();
  EXPECT_FALSE(future.IsReady());
  RunAlreadyPostedTasks();

  ASSERT_TRUE(future.IsReady());
  ASSERT_EQ(1u, future.Get().action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            future.Get().action_results[0].tool_result.code());
}

// Tests that a command still queued when the service shuts down never replies.
TEST_F(ActorServiceTest, ShutdownDropsQueuedCommands) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(kUnknownTaskId, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  service->Shutdown();
  // Drain the sequence: dropped work has no observable effect to wait on.
  FlushCurrentSequence();

  EXPECT_FALSE(future.IsReady());
}

// Tests that a stop still queued when the service shuts down never runs, nor
// its callback.
TEST_F(ActorServiceTest, ShutdownDropsQueuedStop) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  bool stop_called = false;
  SwapTask(service, task_id,
           std::make_unique<MockActorTask>(
               task_id, "Test Task",
               /*allow_incognito_web_states=*/false, GetJournal(service),
               GetToolFactory(service), GetProfileContextResolver(service),
               BrowserListFactory::GetForProfile(profile_.get()),
               MakeOnStoppedCallback(service, task_id), &stop_called));

  base::test::TestFuture<void> stop_future;
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser,
                    stop_future.GetCallback());
  service->Shutdown();
  // Drain the sequence: dropped work has no observable effect to wait on.
  FlushCurrentSequence();

  EXPECT_FALSE(stop_called);
  EXPECT_FALSE(stop_future.IsReady());
}

// Tests that an interrupt still queued when the service shuts down never asks
// the delegate for confirmation.
TEST_F(ActorServiceTest, ShutdownDropsQueuedInterrupt) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  service->Shutdown();
  // Drain the sequence: dropped work has no observable effect to wait on.
  FlushCurrentSequence();

  EXPECT_FALSE(delegate.requestConfirmationCalled);
  EXPECT_FALSE(future.IsReady());
}

// Tests that a reply already posted when the service shuts down is not run.
TEST_F(ActorServiceTest, ShutdownDropsPostedReplies) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(kUnknownTaskId, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  // Run the command, which posts its reply.
  RunAlreadyPostedTasks();
  service->Shutdown();
  // Drain the sequence: dropped work has no observable effect to wait on.
  FlushCurrentSequence();

  EXPECT_FALSE(future.IsReady());
}

// Tests that an act completion already posted when the service shuts down
// never replies.
TEST_F(ActorServiceTest, ShutdownDropsPostedActCompletion) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  // Run the command, whose empty act completes and posts its completion.
  RunAlreadyPostedTasks();
  ASSERT_FALSE(future.IsReady());

  service->Shutdown();
  // Drain the sequence: dropped work has no observable effect to wait on.
  FlushCurrentSequence();

  EXPECT_FALSE(future.IsReady());
}

// Tests that an act whose tab observation completes synchronously replies from
// the act completion. Internal: a separately posted reply would hold the
// journal entry and could run after the journal is destroyed.
TEST_F(ActorServiceTest, ActObservationCompletingSynchronouslyRepliesDirectly) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  // A `FakeWebState` cannot be extracted, so its extraction completes
  // synchronously.
  auto fake_web_state = std::make_unique<web::FakeWebState>();
  web::WebState* fake_web_state_ptr = fake_web_state.get();
  test_browser->GetWebStateList()->InsertWebState(std::move(fake_web_state));
  service->AddControlledWebState(task_id, fake_web_state_ptr);

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  // Run the command, whose empty act completes and posts its completion.
  RunAlreadyPostedTasks();
  EXPECT_FALSE(future.IsReady());
  // Run the act completion, whose observation completes and replies.
  RunAlreadyPostedTasks();
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(1u, future.Get().page_contexts.size());

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that a command issued after the service shut down never replies.
TEST_F(ActorServiceTest, ShutdownDropsCommandsIssuedAfterwards) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  service->Shutdown();
  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(kUnknownTaskId, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  // Drain the sequence: dropped work has no observable effect to wait on.
  FlushCurrentSequence();

  EXPECT_FALSE(future.IsReady());
}

// Tests that calling `CreateTask()` after `Shutdown()` crashes.
TEST_F(ActorServiceTest, CreateTaskAfterShutdownCrashes) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  service->Shutdown();
  EXPECT_DEATH_IF_SUPPORTED(CreateTask(service), "");
}

// Tests that `GetWeakPtr()` is null after `Shutdown()`, for both pointers
// obtained before and after it, so that no work bound to it runs afterwards.
TEST_F(ActorServiceTest, GetWeakPtrNullAfterShutdown) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  base::WeakPtr<ActorService> weak_service = service->GetWeakPtr();
  ASSERT_TRUE(weak_service);
  service->Shutdown();

  EXPECT_FALSE(weak_service);
  EXPECT_FALSE(service->GetWeakPtr());
}

// Tests that lifecycle notifications still pending when the service shuts down
// are not delivered.
TEST_F(ActorServiceTest, ShutdownDropsPendingLifecycleNotifications) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(observer);
  FlushCurrentSequence();

  ActorTaskId task_id = CreateTask(service);
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  service->Shutdown();
  FlushCurrentSequence();

  EXPECT_EQ(0, observer.startedCount);
  EXPECT_EQ(0, observer.stoppedCount);
}

// Test that `GetWeakTaskBackgroundWorkers()` returns one weak pointer per
// active task, in task ID order, that the list shrinks when a task is stopped,
// and that a stopped task's weak pointer is invalidated.
TEST_F(ActorServiceTest, GetWeakTaskBackgroundWorkers) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  EXPECT_TRUE(service->GetWeakTaskBackgroundWorkers().empty());

  ActorTaskId first_id = CreateTask(service);
  ActorTaskId second_id = CreateTask(service);

  std::vector<base::WeakPtr<ActorTaskBackgroundWorker>> workers =
      service->GetWeakTaskBackgroundWorkers();
  ASSERT_EQ(2u, workers.size());
  ASSERT_TRUE(workers[0]);
  ASSERT_TRUE(workers[1]);
  EXPECT_EQ(first_id, workers[0]->task_id());
  EXPECT_EQ(second_id, workers[1]->task_id());
  EXPECT_EQ(GetTask(service, first_id)->background_worker(), workers[0].get());
  base::WeakPtr<ActorTaskBackgroundWorker> first_worker = workers[0];

  service->StopTask(first_id, ActorTaskStoppedReason::kStoppedByUser);

  ASSERT_TRUE(base::test::RunUntil([&]() { return !first_worker; }));
  workers = service->GetWeakTaskBackgroundWorkers();
  ASSERT_EQ(1u, workers.size());
  ASSERT_TRUE(workers[0]);
  EXPECT_EQ(second_id, workers[0]->task_id());
}

// Test that `GetForProfileIfExists()` returns null until the service is
// created, and the same instance afterwards.
TEST_F(ActorServiceTest, GetForProfileIfExistsDoesNotCreateService) {
  EXPECT_EQ(nullptr,
            ActorServiceFactory::GetForProfileIfExists(profile_.get()));

  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  EXPECT_EQ(service,
            ActorServiceFactory::GetForProfileIfExists(profile_.get()));
}

// Tests that `InterruptTask` prompts the task's intervention delegate and
// replies with the user's confirmation.
TEST_F(ActorServiceTest, SetTaskInterventionDelegateAndInterruptTask) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  ASSERT_TRUE(HasTask(service, task_id));

  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  // Transition task to kReflecting by executing an empty action sequence.
  PerformActions(service, task_id);

  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  EXPECT_EQ(task->GetState(), ActorTaskState::kReflecting);

  // Interrupt the task for user confirmation.
  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));

  EXPECT_EQ(task->GetState(), ActorTaskState::kWaitingOnUser);
  EXPECT_NSEQ(@"Please confirm", delegate.confirmationTitle);
  EXPECT_EQ(nil, delegate.confirmationSubtitle);
  EXPECT_NSEQ(@"Continue", delegate.confirmationButtonText);
  ASSERT_TRUE(delegate.hasPendingUserIntervention);
  EXPECT_FALSE(future.IsReady());

  // Confirm the prompt.
  [delegate runUserInterventionCompletion];
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(InterruptResponse::kConfirmed,
            future.Get().value().reply.response());
  EXPECT_EQ(nullptr, future.Get().value().observation);
  EXPECT_EQ(task->GetState(), ActorTaskState::kReflecting);
}

// Tests that a confirmed interrupt replies with an observation of the task's
// tab.
TEST_F(ActorServiceTest, InterruptTaskRepliesObservationOfTab) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());
  auto fake_web_state = std::make_unique<web::FakeWebState>();
  web::WebState* fake_web_state_ptr = fake_web_state.get();
  test_browser->GetWebStateList()->InsertWebState(std::move(fake_web_state));
  service->AddControlledWebState(task_id, fake_web_state_ptr);

  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);
  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));
  [delegate runUserInterventionCompletion];

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(InterruptResponse::kConfirmed,
            future.Get().value().reply.response());
  ASSERT_NE(nullptr, future.Get().value().observation);
  EXPECT_EQ(fake_web_state_ptr->GetUniqueIdentifier(),
            future.Get().value().observation->tab_id);

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that an answered clarification replies the answer with an observation
// of the task's tab.
TEST_F(ActorServiceTest,
       InterruptTaskRepliesClarificationAnswerWithObservation) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  web::FakeWebState web_state;
  service->AddControlledWebState(task_id, &web_state);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture future;
  service->InterruptTask(task_id, ClarificationInterrupt{.message = "Size?"},
                         future.GetCallback());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return delegate.hasPendingClarification; }));
  EXPECT_NSEQ(@"Size?", delegate.clarificationMessage);
  EXPECT_EQ(ActorTaskState::kWaitingOnUser, service->GetActiveTaskState());

  [delegate runClarificationCompletionWithAnswer:@"Medium"];
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(InterruptResponse::kAnswered,
            future.Get().value().reply.response());
  EXPECT_EQ("Medium", future.Get().value().reply.answer());
  ASSERT_NE(nullptr, future.Get().value().observation);
  EXPECT_EQ(web_state.GetUniqueIdentifier(),
            future.Get().value().observation->tab_id);
}

// Tests that `PauseTask` queued after `PerformActions` pauses the acting task,
// even without an intervention delegate, holding the act's reply until
// `ResumeTask`, which replies `kTaskPaused` with an observation of the tab.
TEST_F(ActorServiceTest, PauseTaskAndResumeTask) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  web::FakeWebState web_state;
  service->AddControlledWebState(task_id, &web_state);

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {MakeSuccessfulActorAction()}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  service->PauseTask(task_id);
  FlushCurrentSequence();
  EXPECT_EQ(ActorTaskState::kPausedByUser, service->GetActiveTaskState());
  EXPECT_FALSE(future.IsReady());

  service->ResumeTask(task_id);
  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskPaused,
            result.action_results[0].tool_result.code());
  ASSERT_EQ(1u, result.page_contexts.size());
  ASSERT_NE(nullptr, result.page_contexts[0]);
  EXPECT_EQ(web_state.GetUniqueIdentifier(), result.page_contexts[0]->tab_id);
}

// Tests that a task stopped while the observation that follows a confirmed
// interrupt is in progress replies `kTaskWentAway`.
TEST_F(ActorServiceMockTimeTest, InterruptTaskStoppedDuringObservation) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  std::unique_ptr<web::FakeWebState> fake_web_state =
      CreateWebStateWithHangingExtraction();
  service->AddControlledWebState(task_id, fake_web_state.get());
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  FlushCurrentSequence();
  ASSERT_TRUE(delegate.hasPendingUserIntervention);
  [delegate runUserInterventionCompletion];
  FlushCurrentSequence();
  ASSERT_TRUE(HasPendingObservation(service));

  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);

  // End the observation through its timeout.
  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  ASSERT_TRUE(future.IsReady());
  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(InterventionError::kTaskWentAway, future.Get().error());
}

// Tests that a task stopped after the user answered, but before the answer is
// delivered, replies `kTaskWentAway`.
TEST_F(ActorServiceTest, InterruptTaskStoppedBeforeAnswerDelivered) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.hasPendingUserIntervention; }));
  // Queue the stop behind the posted answer.
  [delegate runUserInterventionCompletion];
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(InterventionError::kTaskWentAway, future.Get().error());
  EXPECT_EQ(std::nullopt, service->GetActiveTaskState());
}

// Tests that the observation that follows a confirmed interrupt never replies
// if the service shuts down while it is in progress.
TEST_F(ActorServiceMockTimeTest,
       ShutdownDropsInterruptWithInProgressObservation) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  std::unique_ptr<web::FakeWebState> fake_web_state =
      CreateWebStateWithHangingExtraction();
  service->AddControlledWebState(task_id, fake_web_state.get());
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  FlushCurrentSequence();
  ASSERT_TRUE(delegate.hasPendingUserIntervention);
  [delegate runUserInterventionCompletion];
  FlushCurrentSequence();
  ASSERT_TRUE(HasPendingObservation(service));

  service->Shutdown();
  EXPECT_FALSE(HasPendingObservation(service));
  // Go past the extraction timeout, which would otherwise have replied.
  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  EXPECT_FALSE(future.IsReady());
}

// Test that a task can be interrupted for user confirmation before it performs
// any action, i.e. that it yields on start, and that resolving the
// confirmation resumes it so it can act.
TEST_F(ActorServiceTest, InterruptTaskBeforeFirstAct) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  ASSERT_TRUE(HasTask(service, task_id));

  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  // No actions were performed, so the task is still in its initial state.
  ASSERT_EQ(task->GetState(), ActorTaskState::kInit);

  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm before starting",
                      future);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));

  EXPECT_EQ(task->GetState(), ActorTaskState::kWaitingOnUser);
  EXPECT_NSEQ(@"Please confirm before starting", delegate.confirmationTitle);
  EXPECT_NSEQ(@"Continue", delegate.confirmationButtonText);
  ASSERT_TRUE(delegate.hasPendingUserIntervention);

  // Resolving the confirmation resumes the task to kReflecting once the posted
  // completion runs, from which it can perform its first actions.
  [delegate runUserInterventionCompletion];
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(task->GetState(), ActorTaskState::kReflecting);

  PerformActions(service, task_id);
  EXPECT_EQ(task->GetState(), ActorTaskState::kReflecting);
}

// Tests that an intervention delegate set from the lifecycle start
// notification receives an interrupt issued in the same turn as `CreateTask()`.
TEST_F(ActorServiceTest,
       InterventionDelegateSetFromStartReachesSameTurnInterrupt) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(observer);
  FlushCurrentSequence();

  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  observer.onStart = ^(ActorTaskId started_task_id) {
    service->SetTaskInterventionDelegate(started_task_id, delegate);
  };

  ActorTaskId task_id = CreateTask(service);
  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));

  EXPECT_TRUE(HasTask(service, task_id));
  EXPECT_EQ(0, observer.stoppedCount);

  [delegate runUserInterventionCompletion];
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(InterruptResponse::kConfirmed,
            future.Get().value().reply.response());

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests that `SetTaskInterventionDelegate` and `InterruptTask` handle unknown
// task IDs, replying `kTaskWentAway` to the interrupt.
TEST_F(ActorServiceTest, InterventionAndInterruptSafelyHandleUnknownTaskId) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId unknown_task_id = ActorTaskId(9999);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];

  service->SetTaskInterventionDelegate(unknown_task_id, delegate);
  InterruptFuture future;
  RequestConfirmation(service, unknown_task_id, "Unknown", future);

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(InterventionError::kTaskWentAway, future.Get().error());
  FlushCurrentSequence();
  EXPECT_FALSE(delegate.requestConfirmationCalled);
}

// Tests that `InterruptTask` replies `kTaskRejected` without a registered
// intervention delegate, leaving the task registered and in its current state.
TEST_F(ActorServiceTest, InterruptTaskRejectedWithoutDelegate) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  const std::optional<ActorTaskState> initial_state =
      service->GetActiveTaskState();
  ASSERT_NE(std::nullopt, initial_state);

  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(InterventionError::kTaskRejected, future.Get().error());
  EXPECT_EQ(initial_state, service->GetActiveTaskState());
}

// Tests that `InterruptTask` replies `kTaskRejected` to a confirmation missing
// button text, leaving the task in its current state.
TEST_F(ActorServiceTest, InterruptTaskRejectedWithoutButtonText) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  ConfirmationInterrupt confirmation;
  confirmation.title = "Please confirm";
  InterruptFuture future;
  service->InterruptTask(task_id, std::move(confirmation),
                         future.GetCallback());

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(InterventionError::kTaskRejected, future.Get().error());
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  EXPECT_EQ(task->GetState(), ActorTaskState::kInit);
}

// Tests that an interrupt issued while another one awaits its answer is
// rejected, and that the pending one is still answered.
TEST_F(ActorServiceTest, InterruptTaskRejectedWhileAnotherIsPending) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture first;
  RequestConfirmation(service, task_id, "First", first);
  InterruptFuture second;
  RequestConfirmation(service, task_id, "Second", second);

  ASSERT_FALSE(second.Get().has_value());
  EXPECT_EQ(InterventionError::kTaskRejected, second.Get().error());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));
  EXPECT_NSEQ(@"First", delegate.confirmationTitle);
  EXPECT_FALSE(first.IsReady());

  [delegate runUserInterventionCompletion];
  ASSERT_TRUE(first.Get().has_value());
  EXPECT_EQ(InterruptResponse::kConfirmed,
            first.Get().value().reply.response());
}

// Tests that a stop issued from the intervention delegate callback stops the
// task and replies `kTaskWentAway` to the interrupt.
TEST_F(ActorServiceTest, InterruptTaskHandlesReentrantStopTask) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  ASSERT_TRUE(HasTask(service, task_id));

  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  delegate.onUserInterventionRequested = ^{
    service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  };
  service->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  EXPECT_FALSE(delegate.requestConfirmationCalled);

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(InterventionError::kTaskWentAway, future.Get().error());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, task_id); }));
  EXPECT_TRUE(delegate.requestConfirmationCalled);

  [delegate runUserInterventionCompletion];
  FlushCurrentSequence();
}

// Tests that stopping a task awaiting a confirmation replies `kTaskWentAway` to
// the interrupt and ignores a late answer.
TEST_F(ActorServiceTest, StopTaskWhileInterruptedRepliesTaskWentAway) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(observer);

  ActorTaskId task_id = CreateTask(service);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(InterventionError::kTaskWentAway, future.Get().error());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.stoppedCount == 1; }));

  [delegate runUserInterventionCompletion];
  FlushCurrentSequence();
  EXPECT_FALSE(HasTask(service, task_id));

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests that a delegate error is forwarded without observing tabs and resumes
// the task.
TEST_F(ActorServiceTest, InterruptTaskForwardsDelegateError) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  std::unique_ptr<web::FakeWebState> fake_web_state =
      CreateWebStateWithHangingExtraction();
  service->AddControlledWebState(task_id, fake_web_state.get());
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));

  [delegate
      failUserInterventionWithError:InterventionDelegateError::kUnsupported];
  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(InterventionError::kDelegateUnsupported, future.Get().error());
  EXPECT_FALSE(HasPendingObservation(service));
  EXPECT_EQ(ActorTaskState::kReflecting, service->GetActiveTaskState());
}

// Tests that stopping a task before a posted delegate error is delivered
// replies `kTaskWentAway`.
TEST_F(ActorServiceTest, StopTaskOverridesPostedDelegateError) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));

  [delegate
      failUserInterventionWithError:InterventionDelegateError::kUnsupported];
  // Runs `OnInterruptConfirmationResolved` (which posts `kDelegateUnsupported`
  // to `ActorService::OnInterruptCompleted`), then `StopTask` runs before that
  // posted reply is delivered.
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(InterventionError::kTaskWentAway, future.Get().error());
}

// Tests that the reply of an interrupt still awaiting its answer is dropped
// when the service shuts down.
TEST_F(ActorServiceTest, ShutdownDropsPendingInterruptReply) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));
  service->Shutdown();

  [delegate runUserInterventionCompletion];
  FlushCurrentSequence();
  EXPECT_FALSE(future.IsReady());
}

// Tests that an interrupt reply already posted by the task when the service
// shuts down is dropped.
TEST_F(ActorServiceTest, ShutdownDropsPostedInterruptReply) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  // Without an intervention delegate, the task posts a `kTaskRejected` reply.
  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  // Run the enqueued interrupt only, so that its reply is posted but not run.
  RunAlreadyPostedTasks();
  service->Shutdown();
  // Drain the sequence: dropped work has no observable effect to wait on.
  FlushCurrentSequence();

  EXPECT_FALSE(future.IsReady());
}

// Tests that an observer stopping the task after an accepted interrupt replies
// `kTaskWentAway`, and that a late answer is a no-op.
TEST_F(ActorServiceTest, InterruptTaskStoppedFromObserverRepliesTaskWentAway) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  observer.onStateChange = ^(ActorTaskState new_state) {
    if (new_state == ActorTaskState::kWaitingOnUser) {
      service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
    }
  };
  ASSERT_TRUE(service->AddTaskUpdatesObserver(task_id, observer));

  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(InterventionError::kTaskWentAway, future.Get().error());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !observer.states.empty() &&
           observer.states.back() == ActorTaskState::kCancelled &&
           !HasTask(service, task_id);
  }));

  EXPECT_TRUE(delegate.requestConfirmationCalled);
  EXPECT_EQ(ActorTaskState::kCancelled, observer.states.back());
  EXPECT_EQ(std::nullopt, service->GetActiveTaskState());

  ASSERT_TRUE(delegate.hasPendingUserIntervention);
  const size_t state_count = observer.states.size();
  [delegate runUserInterventionCompletion];
  FlushCurrentSequence();
  EXPECT_EQ(state_count, observer.states.size());
  EXPECT_FALSE(HasTask(service, task_id));

  service->RemoveTaskUpdatesObserver(task_id, observer);
}

// Test that calling StopTask from a state change observer notification while an
// action is in flight replies `kTaskWentAway` and destroys the task from a
// later posted task.
TEST_F(ActorServiceTest, StopTaskWhileActingRepliesTaskWentAway) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  observer.onStateChange = ^(ActorTaskState new_state) {
    service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  };
  ASSERT_TRUE(service->AddTaskUpdatesObserver(task_id, observer));

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {MakeSuccessfulActorAction()}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            result.action_results[0].tool_result.code());
  EXPECT_EQ(std::nullopt, service->GetActiveTaskState());
  EXPECT_TRUE(HasTask(service, task_id));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !observer.states.empty() &&
           observer.states.back() == ActorTaskState::kCancelled &&
           !HasTask(service, task_id);
  }));

  service->RemoveTaskUpdatesObserver(task_id, observer);
}

// Test that a stopped task that has not been destroyed yet rejects new actions
// with a single `kTaskWentAway` result.
TEST_F(ActorServiceTest, PerformActionsOnStoppedTaskReturnsTaskWentAway) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  RunAlreadyPostedTasks();
  ASSERT_EQ(nullptr, GetTask(service, task_id));
  ASSERT_TRUE(HasTask(service, task_id));

  PerformActionsResult result = PerformActions(service, task_id);
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            result.action_results[0].tool_result.code());
  EXPECT_TRUE(result.page_contexts.empty());
}

// Test that performing actions on an unknown task replies with a single
// `kTaskWentAway` result.
TEST_F(ActorServiceTest, PerformActionsOnUnknownTaskReturnsTaskWentAway) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  PerformActionsResult result = PerformActions(service, ActorTaskId(999));
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            result.action_results[0].tool_result.code());
  EXPECT_TRUE(result.page_contexts.empty());
}

// Test that StopTask on a task that is already stopped is a no-op.
TEST_F(ActorServiceTest, StopTaskOnStoppedTaskIsNoOp) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId first_task_id = CreateTask(service, "First Task");
  ActorTaskId second_task_id = CreateTask(service, "Second Task");
  FakeActorTaskLifecycleObserver* lifecycle_observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(lifecycle_observer);
  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  observer.onStateChange = ^(ActorTaskState new_state) {
    service->StopTask(second_task_id, ActorTaskStoppedReason::kStoppedByUser);
  };
  ASSERT_TRUE(service->AddTaskUpdatesObserver(first_task_id, observer));

  service->StopTask(first_task_id, ActorTaskStoppedReason::kStoppedByUser);
  service->StopTask(second_task_id, ActorTaskStoppedReason::kStoppedByUser);
  RunAlreadyPostedTasks();
  EXPECT_EQ(std::nullopt, service->GetActiveTaskState());

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return lifecycle_observer.stoppedCount == 2 &&
           !HasTask(service, first_task_id) &&
           !HasTask(service, second_task_id);
  }));
  // Run the redundant stop enqueued by `onStateChange`.
  FlushCurrentSequence();
  EXPECT_EQ(2, lifecycle_observer.stoppedCount);

  service->RemoveTaskUpdatesObserver(first_task_id, observer);
  service->RemoveTaskLifecycleObserver(lifecycle_observer);
}

// Test that shutting down the service while a stopped task awaits deletion is
// safe.
TEST_F(ActorServiceTest, ShutdownWithPendingDelete) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  RunAlreadyPostedTasks();
  ASSERT_TRUE(HasTask(service, task_id));

  service->Shutdown();
  EXPECT_FALSE(HasTask(service, task_id));

  FlushCurrentSequence();
  EXPECT_FALSE(HasTask(service, task_id));
}

// Test that a task stopped while the page contexts that follow its actions are
// extracted replies with a single `kTaskWentAway` result and no page contexts.
TEST_F(ActorServiceTest, ActObservationsAfterStopReplyTaskWentAway) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !GetTask(service, task_id); }));

  base::test::TestFuture<PerformActionsResult> future;
  CompleteActObservations(service, task_id, future.GetCallback());

  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            result.action_results[0].tool_result.code());
  EXPECT_TRUE(result.page_contexts.empty());
}

// Test that a task stopped after its actions completed, but before their
// completion is delivered, replies with a single `kTaskWentAway` result instead
// of the actions' results.
TEST_F(ActorServiceTest, ActCompletionAfterStopRepliesTaskWentAway) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  RecordingJournalObserver journal_observer(*GetJournal(service));

  ActorTaskId task_id = CreateTask(service);
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !GetTask(service, task_id); }));

  base::test::TestFuture<PerformActionsResult> future;
  CompleteAct(service, task_id, future.GetCallback());

  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            result.action_results[0].tool_result.code());
  EXPECT_TRUE(result.page_contexts.empty());

  std::vector<const mojom::JournalEntry*> finished_entries =
      journal_observer.EntriesNamed("PerformActionsFinished");
  ASSERT_EQ(1u, finished_entries.size());
  EXPECT_EQ(base::ToString(mojom::ActionResultCode::kTaskWentAway),
            FindJournalDetail(*finished_entries[0], "result_code"));
}

// Test that the task update notifications of a stop still pending when the
// service shuts down are not delivered.
TEST_F(ActorServiceTest, ShutdownDropsPendingTaskUpdateNotifications) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  ASSERT_TRUE(service->AddTaskUpdatesObserver(task_id, observer));
  FlushCurrentSequence();
  ASSERT_EQ(1, observer.registeredCount);

  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  RunAlreadyPostedTasks();
  service->Shutdown();
  FlushCurrentSequence();

  EXPECT_EQ(0, observer.stateChangeCount);
}

// Test that observers removed after a task stopped, but before its stop was
// delivered, are not notified of the stop.
TEST_F(ActorServiceTest, ObserversRemovedBeforeStopDeliveryAreNotNotified) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  FakeActorServiceTaskUpdatesObserver* scoped_observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  ASSERT_TRUE(service->AddTaskUpdatesObserver(task_id, scoped_observer));
  FlushCurrentSequence();

  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  RunAlreadyPostedTasks();
  ASSERT_EQ(nullptr, GetTask(service, task_id));
  ASSERT_TRUE(HasTask(service, task_id));

  service->RemoveTaskUpdatesObserver(task_id, scoped_observer);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, task_id); }));

  EXPECT_EQ(0, scoped_observer.stateChangeCount);
}

// Tests that `CreateTask()` returns a null ID and creates no task when passed a
// null policy checker weak pointer.
TEST_F(ActorServiceTest, CreateTaskRejectedWhenPolicyCheckerIsNull) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTaskWithPolicyChecker(service, nullptr);
  EXPECT_TRUE(task_id.is_null());
  EXPECT_EQ(std::nullopt, service->GetActiveTaskState());
}

// Tests that `CreateTask()` returns a null ID and creates no task when its
// policy checker reports that acting on the web is disallowed.
TEST_F(ActorServiceTest,
       CreateTaskRejectedWhenPolicyCheckerDisallowsActuation) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeEnterprisePolicyChecker policy_checker(/*can_act_on_web=*/false);
  ActorTaskId task_id =
      CreateTaskWithPolicyChecker(service, policy_checker.GetWeakPtr());
  EXPECT_TRUE(task_id.is_null());
  EXPECT_EQ(std::nullopt, service->GetActiveTaskState());
}

// Tests that `CanActOnWeb()` and `policy_checker()` follow the enterprise
// policy and reset after `Shutdown()`.
TEST_F(ActorServiceTest, CanActOnWebFollowsEnterprisePolicy) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  EXPECT_NE(nullptr, service->policy_checker());
  EXPECT_TRUE(service->CanActOnWeb());

  profile_->GetPrefs()->SetInteger(prefs::kGeminiActOnWebSettings,
                                   kPolicyDisabled);
  EXPECT_FALSE(service->CanActOnWeb());

  profile_->GetPrefs()->ClearPref(prefs::kGeminiActOnWebSettings);
  EXPECT_TRUE(service->CanActOnWeb());

  service->Shutdown();
  EXPECT_EQ(nullptr, service->policy_checker());
  EXPECT_FALSE(service->CanActOnWeb());
}

// Tests that a managed profile cannot create tasks with the service policy
// checker until an admin enables the enterprise policy.
TEST_F(ActorServiceTest, ManagedProfileRequiresPolicyEnabledByAdmin) {
  policy::ScopedManagementServiceOverrideForTesting management_override(
      policy::BrowserManagementServiceFactory::GetForProfile(profile_.get()),
      policy::EnterpriseManagementAuthority::CLOUD);
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ASSERT_NE(nullptr, service->policy_checker());

  EXPECT_FALSE(service->CanActOnWeb());
  EXPECT_TRUE(CreateTaskWithPolicyChecker(
                  service, service->policy_checker()->GetWeakPtr())
                  .is_null());

  profile_->GetTestingPrefService()->SetManagedPref(
      prefs::kGeminiActOnWebSettings, base::Value(kPolicyEnabled));

  EXPECT_TRUE(service->CanActOnWeb());
  EXPECT_FALSE(CreateTaskWithPolicyChecker(
                   service, service->policy_checker()->GetWeakPtr())
                   .is_null());
}

// Tests that a policy checker flipping to disabled stops only the task bound to
// that checker (with `kBrowserFailure`) and leaves sibling tasks active.
TEST_F(ActorServiceTest, PolicyCheckerDisablingStopsOnlyAssociatedTask) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeEnterprisePolicyChecker first_checker(/*can_act_on_web=*/true);
  FakeEnterprisePolicyChecker second_checker(/*can_act_on_web=*/true);
  ActorTaskId first_task_id = CreateTaskWithPolicyChecker(
      service, first_checker.GetWeakPtr(), "First Task");
  ActorTaskId second_task_id = CreateTaskWithPolicyChecker(
      service, second_checker.GetWeakPtr(), "Second Task");
  ASSERT_FALSE(first_task_id.is_null());
  ASSERT_FALSE(second_task_id.is_null());

  std::optional<ActorTaskStoppedReason> first_stop_reason;
  auto recording_task = std::make_unique<MockActorTask>(
      first_task_id, "First Task", /*allow_incognito_web_states=*/false,
      GetJournal(service), GetToolFactory(service),
      GetProfileContextResolver(service),
      BrowserListFactory::GetForProfile(profile_.get()),
      MakeOnStoppedCallback(service, first_task_id), /*stop_called=*/nullptr);
  recording_task->RecordStopReason(&first_stop_reason);
  SwapTask(service, first_task_id, std::move(recording_task));

  first_checker.SetCanActOnWeb(false);

  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, first_task_id); }));
  EXPECT_EQ(ActorTaskStoppedReason::kBrowserFailure, first_stop_reason);
  EXPECT_TRUE(HasTask(service, second_task_id));

  PerformActionsResult second_result = PerformActions(service, second_task_id);
  EXPECT_TRUE(second_result.action_results.empty());
}

// Tests that two active tasks sharing the same policy checker both stop with
// `kBrowserFailure` when that checker flips to disabled.
TEST_F(ActorServiceTest, SharedPolicyCheckerDisablingStopsAllAssociatedTasks) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeEnterprisePolicyChecker shared_checker(/*can_act_on_web=*/true);
  ActorTaskId first_task_id = CreateTaskWithPolicyChecker(
      service, shared_checker.GetWeakPtr(), "First Task");
  ActorTaskId second_task_id = CreateTaskWithPolicyChecker(
      service, shared_checker.GetWeakPtr(), "Second Task");
  ASSERT_FALSE(first_task_id.is_null());
  ASSERT_FALSE(second_task_id.is_null());

  std::optional<ActorTaskStoppedReason> first_stop_reason;
  auto first_recording_task = std::make_unique<MockActorTask>(
      first_task_id, "First Task", /*allow_incognito_web_states=*/false,
      GetJournal(service), GetToolFactory(service),
      GetProfileContextResolver(service),
      BrowserListFactory::GetForProfile(profile_.get()),
      MakeOnStoppedCallback(service, first_task_id), /*stop_called=*/nullptr);
  first_recording_task->RecordStopReason(&first_stop_reason);
  SwapTask(service, first_task_id, std::move(first_recording_task));

  std::optional<ActorTaskStoppedReason> second_stop_reason;
  auto second_recording_task = std::make_unique<MockActorTask>(
      second_task_id, "Second Task", /*allow_incognito_web_states=*/false,
      GetJournal(service), GetToolFactory(service),
      GetProfileContextResolver(service),
      BrowserListFactory::GetForProfile(profile_.get()),
      MakeOnStoppedCallback(service, second_task_id), /*stop_called=*/nullptr);
  second_recording_task->RecordStopReason(&second_stop_reason);
  SwapTask(service, second_task_id, std::move(second_recording_task));

  shared_checker.SetCanActOnWeb(false);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !HasTask(service, first_task_id) &&
           !HasTask(service, second_task_id);
  }));
  EXPECT_EQ(ActorTaskStoppedReason::kBrowserFailure, first_stop_reason);
  EXPECT_EQ(ActorTaskStoppedReason::kBrowserFailure, second_stop_reason);
}

// Tests that `PerformActions()` rejects with
// `kActionsBlockedByEnterprisePolicy` when a live task's policy checker
// disallows actuation before the queued command runs.
TEST_F(ActorServiceTest,
       PerformActionsRejectedWhenPolicyCheckerDisallowsActuation) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeEnterprisePolicyChecker policy_checker(/*can_act_on_web=*/true);
  ActorTaskId task_id =
      CreateTaskWithPolicyChecker(service, policy_checker.GetWeakPtr());
  ASSERT_FALSE(task_id.is_null());

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, /*actions=*/{}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  policy_checker.SetCanActOnWeb(false);

  PerformActionsResult result = future.Take();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy,
            result.action_results[0].tool_result.code());
}

// Tests that `PerformActions()` fails closed with
// `kActionsBlockedByEnterprisePolicy` after the task's policy checker is
// destroyed and its weak pointer is invalidated.
TEST_F(ActorServiceTest, PerformActionsFailsClosedWhenPolicyCheckerDestroyed) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  auto policy_checker =
      std::make_unique<FakeEnterprisePolicyChecker>(/*can_act_on_web=*/true);
  ActorTaskId task_id =
      CreateTaskWithPolicyChecker(service, policy_checker->GetWeakPtr());
  ASSERT_FALSE(task_id.is_null());

  policy_checker.reset();

  PerformActionsResult result = PerformActions(service, task_id);
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy,
            result.action_results[0].tool_result.code());
}

// Tests that `PerformActions` grants `added_writable_mainframe_origins` so
// cross-origin navigation responses to granted origins are allowed while
// ungranted origins remain blocked.
TEST_F(ActorServiceTest, PerformActions_GrantsWritableMainframeOrigins) {
  base::test::ScopedFeatureList origin_gating_feature;
  origin_gating_feature.InitAndEnableFeature(kActorOriginGating);

  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  fake_web_state->SetBrowserState(profile_.get());
  fake_web_state->SetCurrentURL(GURL("https://safe.com"));
  web::FakeWebState* web_state_ptr = fake_web_state.get();
  test_browser->GetWebStateList()->InsertWebState(
      std::move(fake_web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  ActorTaskId task_id = CreateTask(service);
  service->AddControlledWebState(task_id, web_state_ptr);

  PerformActions(service, task_id, /*actions=*/{}, "Update",
                 {url::Origin::Create(GURL("https://granted.com"))});

  const web::WebStatePolicyDecider::ResponseInfo response_info(
      /*for_main_frame=*/true);

  // Granted origin -> allowed.
  NSURLResponse* granted_response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://granted.com/page"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      granted_future;
  web_state_ptr->ShouldAllowResponse(granted_response, response_info,
                                     granted_future.GetCallback());
  EXPECT_TRUE(granted_future.Get().ShouldAllowNavigation());

  // Ungranted cross-origin -> blocked.
  NSURLResponse* blocked_response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://ungranted.com/page"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      blocked_future;
  web_state_ptr->ShouldAllowResponse(blocked_response, response_info,
                                     blocked_future.GetCallback());
  EXPECT_TRUE(blocked_future.Get().ShouldCancelNavigation());
}

// Tests that `StopTask()` invokes its completion callback after stopping and
// destroying an active task, including when a prior stop is already queued,
// and also invokes it when the task is already gone.
TEST_F(ActorServiceTest, StopTask_InvokesCallbackAfterStopping) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  ASSERT_NE(nullptr, GetTask(service, task_id));

  base::test::TestFuture<void> stop_future;
  bool task_destroyed_before_callback = false;
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser,
                    base::BindLambdaForTesting([&]() {
                      task_destroyed_before_callback =
                          !HasTask(service, task_id);
                      stop_future.SetValue();
                    }));
  ASSERT_TRUE(stop_future.Wait());
  EXPECT_TRUE(task_destroyed_before_callback);

  // A callback passed while a prior stop is queued runs once the task is
  // destroyed.
  ActorTaskId queued_task_id = CreateTask(service);
  service->StopTask(queued_task_id, ActorTaskStoppedReason::kStoppedByUser);
  base::test::TestFuture<void> queued_future;
  bool queued_task_destroyed_before_callback = false;
  service->StopTask(queued_task_id, ActorTaskStoppedReason::kStoppedByUser,
                    base::BindLambdaForTesting([&]() {
                      queued_task_destroyed_before_callback =
                          !HasTask(service, queued_task_id);
                      queued_future.SetValue();
                    }));
  ASSERT_TRUE(queued_future.Wait());
  EXPECT_TRUE(queued_task_destroyed_before_callback);

  // Stopping a task that is already gone still runs the callback.
  base::test::TestFuture<void> already_gone_future;
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser,
                    already_gone_future.GetCallback());
  EXPECT_TRUE(already_gone_future.Wait());
}

}  // namespace actor
