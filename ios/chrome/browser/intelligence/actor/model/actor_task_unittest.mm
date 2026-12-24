// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_task.h"

#import <algorithm>
#import <optional>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/raw_ref.h"
#import "base/memory/weak_ptr.h"
#import "base/scoped_observation.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/to_string.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "base/time/time.h"
#import "components/actor/core/aggregated_journal.h"
#import "components/actor/core/safety_list_manager.h"
#import "components/actor/core/task_source_info.h"
#import "components/optimization_guide/proto/features/common_quality_data.pb.h"
#import "components/origin_gating/core/origin_gating_checker.h"
#import "components/origin_gating/core/origin_gating_configuration.h"
#import "components/origin_gating/core/origin_gating_registration.h"
#import "ios/chrome/app/background_task/background_continued_processing_task_configuration.h"
#import "ios/chrome/app/background_task/background_continued_processing_task_context.h"
#import "ios/chrome/app/background_task/features.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_browser_agent.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_web_state_policy_decider.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_updates_observer.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/actor/test/controllable_actor_tool.h"
#import "ios/chrome/browser/intelligence/actor/test/fake_actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_factory.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_request.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/metrics.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/profile_context_resolver.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_test_utils.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/tab_insertion/model/tab_insertion_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/common/features.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/sustained_page_mode.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"

@interface FakeActorTaskUpdatesObserver : NSObject <ActorTaskUpdatesObserver>

@property(nonatomic, assign) BOOL didRegisterCalled;
@property(nonatomic, assign) actor::ActorTaskId registeredTaskId;
@property(nonatomic, copy) NSString* registeredTaskTitle;
@property(nonatomic, copy) NSString* registeredTaskUpdate;
@property(nonatomic, assign) actor::ActorTaskState registeredState;
@property(nonatomic, readonly)
    const std::vector<base::WeakPtr<web::WebState>>& registeredWebStates;
@property(nonatomic, readonly)
    const std::vector<bool>& registeredWebStatesWereValid;
// Whether `didChangeState` was received before `didRegister`.
@property(nonatomic, assign) BOOL didChangeStateBeforeRegister;

@property(nonatomic, assign) BOOL didAddWebStateCalled;
@property(nonatomic, readonly) base::WeakPtr<web::WebState> addedWebState;
@property(nonatomic, assign) BOOL addedWebStateWasValid;

@property(nonatomic, assign) BOOL didChangeStateCalled;
@property(nonatomic, assign) actor::ActorTaskState newState;
@property(nonatomic, assign) actor::ActorTaskState oldState;

@property(nonatomic, assign) BOOL willExecuteToolCalled;
@property(nonatomic, assign) actor::ToolType toolType;
@property(nonatomic, readonly) base::WeakPtr<web::WebState> toolWebState;
@property(nonatomic, assign) BOOL toolWebStateWasValid;

@property(nonatomic, readonly) int didNavigateWebStateCount;
@property(nonatomic, assign) actor::ActorTaskId navigatedTaskID;
@property(nonatomic, readonly)
    const std::vector<base::WeakPtr<web::WebState>>& navigatedWebStates;
@property(nonatomic, readonly)
    const std::vector<bool>& navigatedWebStatesWereValid;

@end

@implementation FakeActorTaskUpdatesObserver {
  // Weak pointers received by `webStates:`.
  std::vector<base::WeakPtr<web::WebState>> _registeredWebStates;
  // Whether each registered `WeakPtr` was valid at delivery time.
  std::vector<bool> _registeredWebStatesWereValid;
  // Weak pointer received by `didAddWebState:`.
  base::WeakPtr<web::WebState> _addedWebState;
  // Weak pointer received by `onWebState:`.
  base::WeakPtr<web::WebState> _toolWebState;
  // Weak pointers received by `actorTaskWithID:didNavigateWebState:`.
  std::vector<base::WeakPtr<web::WebState>> _navigatedWebStates;
  // Whether each received `WeakPtr` was valid at delivery time.
  std::vector<bool> _navigatedWebStatesWereValid;
}

- (void)
    didRegisterAsObserverForTaskID:(actor::ActorTaskId)taskID
                         taskTitle:(NSString*)taskTitle
                        taskUpdate:(NSString*)taskUpdate
                      currentState:(actor::ActorTaskState)state
                         webStates:
                             (const std::vector<base::WeakPtr<web::WebState>>&)
                                 webStates {
  _didRegisterCalled = YES;
  _didChangeStateBeforeRegister = _didChangeStateCalled;
  _registeredTaskId = taskID;
  _registeredTaskTitle = taskTitle;
  _registeredTaskUpdate = taskUpdate;
  _registeredState = state;
  _registeredWebStates = webStates;
  _registeredWebStatesWereValid.clear();
  for (const auto& webState : webStates) {
    _registeredWebStatesWereValid.push_back(static_cast<bool>(webState));
  }
}

- (void)actorTaskWithID:(actor::ActorTaskId)taskID
         didAddWebState:(const base::WeakPtr<web::WebState>&)webState {
  _didAddWebStateCalled = YES;
  _addedWebState = webState;
  _addedWebStateWasValid = static_cast<bool>(webState);
}

- (void)actorTaskWithID:(actor::ActorTaskId)taskID
         didChangeState:(actor::ActorTaskState)newState
              fromState:(actor::ActorTaskState)oldState {
  _didChangeStateCalled = YES;
  _newState = newState;
  _oldState = oldState;
}

- (void)actorTaskWithID:(actor::ActorTaskId)taskID
        willExecuteTool:(actor::ToolType)toolType
             taskUpdate:(NSString*)taskUpdate
             onWebState:(const base::WeakPtr<web::WebState>&)webState {
  _willExecuteToolCalled = YES;
  _toolType = toolType;
  _toolWebState = webState;
  _toolWebStateWasValid = static_cast<bool>(webState);
}

- (void)actorTaskWithID:(actor::ActorTaskId)taskID
    didNavigateWebState:(const base::WeakPtr<web::WebState>&)webState {
  ++_didNavigateWebStateCount;
  _navigatedTaskID = taskID;
  _navigatedWebStates.push_back(webState);
  _navigatedWebStatesWereValid.push_back(static_cast<bool>(webState));
}

- (const std::vector<base::WeakPtr<web::WebState>>&)registeredWebStates {
  return _registeredWebStates;
}

- (const std::vector<bool>&)registeredWebStatesWereValid {
  return _registeredWebStatesWereValid;
}

- (base::WeakPtr<web::WebState>)addedWebState {
  return _addedWebState;
}

- (base::WeakPtr<web::WebState>)toolWebState {
  return _toolWebState;
}

- (const std::vector<base::WeakPtr<web::WebState>>&)navigatedWebStates {
  return _navigatedWebStates;
}

- (const std::vector<bool>&)navigatedWebStatesWereValid {
  return _navigatedWebStatesWereValid;
}

@end

@interface BarebonesActorTaskUpdatesObserver
    : NSObject <ActorTaskUpdatesObserver>
@end

@implementation BarebonesActorTaskUpdatesObserver
@end

@interface SelfRemovingActorTaskUpdatesObserver
    : NSObject <ActorTaskUpdatesObserver> {
  raw_ptr<actor::ActorTask> _task;
}
@property(nonatomic, assign) BOOL didChangeStateCalled;
- (instancetype)initWithTask:(actor::ActorTask*)task;
@end

@implementation SelfRemovingActorTaskUpdatesObserver

- (instancetype)initWithTask:(actor::ActorTask*)task {
  self = [super init];
  if (self) {
    _task = task;
  }
  return self;
}

- (void)actorTaskWithID:(actor::ActorTaskId)taskID
         didChangeState:(actor::ActorTaskState)newState
              fromState:(actor::ActorTaskState)oldState {
  _didChangeStateCalled = YES;
  if (_task) {
    _task->RemoveObserver(self);
  }
}

@end

// Observer removing itself from its task in `dealloc`.
@interface DeallocRemovingActorTaskUpdatesObserver
    : NSObject <ActorTaskUpdatesObserver> {
  raw_ptr<actor::ActorTask> _task;
}
- (instancetype)initWithTask:(actor::ActorTask*)task;
@end

@implementation DeallocRemovingActorTaskUpdatesObserver

- (instancetype)initWithTask:(actor::ActorTask*)task {
  self = [super init];
  if (self) {
    _task = task;
  }
  return self;
}

- (void)dealloc {
  _task->RemoveObserver(self);
}

@end

// Observer running `onStateChange` on every state change notification.
@interface StateChangeBlockObserver : NSObject <ActorTaskUpdatesObserver>
@property(nonatomic, copy) void (^onStateChange)(void);
@end

@implementation StateChangeBlockObserver

- (void)actorTaskWithID:(actor::ActorTaskId)taskID
         didChangeState:(actor::ActorTaskState)newState
              fromState:(actor::ActorTaskState)oldState {
  if (_onStateChange) {
    _onStateChange();
  }
}

@end

// Observer that stops the task from inside `willExecuteTool`.
@interface StoppingOnWillExecuteToolObserver
    : NSObject <ActorTaskUpdatesObserver>
@property(nonatomic, assign) NSInteger willExecuteToolCount;
- (instancetype)initWithTask:(actor::ActorTask*)task;
@end

@implementation StoppingOnWillExecuteToolObserver {
  raw_ptr<actor::ActorTask> _task;
}

- (instancetype)initWithTask:(actor::ActorTask*)task {
  self = [super init];
  if (self) {
    _task = task;
  }
  return self;
}

- (void)actorTaskWithID:(actor::ActorTaskId)taskID
        willExecuteTool:(actor::ToolType)toolType
             taskUpdate:(NSString*)taskUpdate
             onWebState:(const base::WeakPtr<web::WebState>&)webState {
  _willExecuteToolCount++;
  _task->Stop(actor::ActorTaskStoppedReason::kStoppedByUser);
}

@end

@interface TestBackgroundContinuedProcessingTaskContext
    : BackgroundContinuedProcessingTaskContext
@property(nonatomic, assign) NSInteger subtitleUpdateCount;
@end

@implementation TestBackgroundContinuedProcessingTaskContext

- (void)setSubtitle:(NSString*)subtitle {
  _subtitleUpdateCount++;
  [super setSubtitle:subtitle];
}

@end

namespace actor {

namespace {

// Delay longer than the task's page load timeout.
constexpr base::TimeDelta kPastPageLoadTimeout = base::Seconds(10);

// Returns the provenance attributed to tasks created by these tests.
TaskSourceInfo TestSource() {
  return TaskSourceInfo(TaskSourceInfo::Client::kTest);
}

// Receives the task state when an interrupt response runs, and the response.
using ResponseFuture =
    base::test::TestFuture<ActorTaskState,
                           InterventionResult<InterruptTaskResult>>;

// Receives the terminal result of an interrupt.
using InterruptFuture =
    base::test::TestFuture<InterventionResult<InterruptTaskResult>>;

// Returns all raw log entries in the journal for testing.
std::vector<mojom::JournalEntryPtr> GetLogsForTesting(
    AggregatedJournal* journal) {
  std::vector<mojom::JournalEntryPtr> result;
  for (AggregatedJournal::EntryBuffer::Iterator it = journal->Items(); it;
       ++it) {
    const std::unique_ptr<AggregatedJournal::Entry>* entry_ptr = *it;
    if (entry_ptr && *entry_ptr && (*entry_ptr)->data) {
      result.push_back((*entry_ptr)->data->Clone());
    }
  }
  return result;
}

// A FakeWebState subclass that records whether SetKeepRenderProcessAlive was
// called.
class TestKeepAliveWebState : public web::FakeWebState {
 public:
  void SetKeepRenderProcessAlive(bool keep_alive) override {
    keep_render_process_alive_ = keep_alive;
  }
  bool keep_render_process_alive() const { return keep_render_process_alive_; }

 private:
  bool keep_render_process_alive_ = false;
};

// Returns a test background task context with a no-op expiration handler.
TestBackgroundContinuedProcessingTaskContext* CreateBackgroundTaskContext() {
  BackgroundContinuedProcessingTaskConfiguration* config =
      [[BackgroundContinuedProcessingTaskConfiguration alloc]
              initWithTitle:@"Test Task"
                   subtitle:@""
          expirationHandler:^{
          }];
  return [[TestBackgroundContinuedProcessingTaskContext alloc]
      initWithTaskIdentifier:@"org.chromium.test.task"
               configuration:config
               finishHandler:nil];
}

// Records when post-action or post-interrupt tab observation starts.
class ObservationStartObserver : public AggregatedJournal::Observer {
 public:
  ObservationStartObserver(AggregatedJournal& journal,
                           std::vector<std::string>& events)
      : events_(events) {
    observation_.Observe(&journal);
  }

  void WillAddJournalEntry(const AggregatedJournal::Entry& entry) override {
    if (entry.data->event == "RequestTabObservation" &&
        entry.data->type == mojom::JournalEntryType::kBegin) {
      events_->push_back("tab_observation_started");
      observed_urls_.push_back(entry.url);
    }
  }

  const std::vector<std::string>& observed_urls() const {
    return observed_urls_;
  }

 private:
  raw_ref<std::vector<std::string>> events_;
  std::vector<std::string> observed_urls_;
  base::ScopedObservation<AggregatedJournal, AggregatedJournal::Observer>
      observation_{this};
};

// Returns `base_features` with `extra_features` appended.
std::vector<base::test::FeatureRef> MergeFeatures(
    std::vector<base::test::FeatureRef> base_features,
    const std::vector<base::test::FeatureRef>& extra_features) {
  base_features.insert(base_features.end(), extra_features.begin(),
                       extra_features.end());

  return base_features;
}

}  // namespace

class ActorTaskTest : public PlatformTest {
 protected:
  // Backgrounding is disabled by default so that general tests do not start
  // the repeating heartbeat timer. `ActorTaskBackgroundingTest` enables it.
  explicit ActorTaskTest(
      const std::vector<base::test::FeatureRef>& extra_enabled_features = {},
      const std::vector<base::test::FeatureRef>& extra_disabled_features = {})
      : scoped_feature_list_(
            MergeFeatures({kPageActionMenu, kActorTools, kGeminiActor},
                          extra_enabled_features),
            MergeFeatures({kEnableBackgroundContinuedProcessing},
                          extra_disabled_features)) {}

  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
    journal_ = std::make_unique<AggregatedJournal>();
    tool_factory_ = CreateToolFactory();
    profile_context_resolver_ =
        std::make_unique<ProfileContextResolver>(profile_.get());

    task_ = CreateTask(ActorTaskId(1), "Test Task", TestSource(),
                       base::BindOnce(&ActorTaskTest::OnStopRequested,
                                      base::Unretained(this)));
  }

  // Creates an `ActorTask` wired with this fixture's dependencies.
  std::unique_ptr<ActorTask> CreateTask(
      ActorTaskId task_id,
      const std::string& title = "Test Task",
      const TaskSourceInfo& source_info = TestSource(),
      ActorTask::StopRequestCallback on_stop_requested = base::DoNothing(),
      std::vector<HostSuffix> preapproved_sensitive_sites = {}) {
    return std::make_unique<ActorTask>(
        task_id, title, source_info,
        /*allow_incognito_web_states=*/false, journal_.get(),
        tool_factory_.get(), profile_context_resolver_.get(),
        BrowserListFactory::GetForProfile(profile_.get()),
        policy_checker_.GetWeakPtr(), base::DoNothing(),
        std::move(on_stop_requested), std::move(preapproved_sensitive_sites));
  }

  void OnStopRequested(ActorTaskStoppedReason reason) {
    ++stop_request_count_;
    requested_stop_reason_ = reason;
  }

  void TearDown() override {
    task_.reset();
    profile_context_resolver_.reset();
    tool_factory_.reset();
    journal_.reset();
    profile_.reset();
    PlatformTest::TearDown();
  }

  // Returns the factory used by the task to create tools. Overridden by
  // fixtures that drive tool execution by hand.
  virtual std::unique_ptr<ActorToolFactory> CreateToolFactory() {
    return std::make_unique<ActorToolFactory>(profile_.get());
  }

  void AddControlledWebState(base::WeakPtr<web::WebState> web_state) {
    task_->AddControlledWebState(web_state.get());
  }

  void RemoveControlledWebState(web::WebState* web_state) {
    task_->RemoveControlledWebState(web_state);
  }

  // Simulates a reload notification from the task's background worker.
  void NotifyControlledWebStateReloaded(web::WebState* web_state) {
    task_->OnControlledWebStateReloaded(web_state);
  }

  const std::vector<base::WeakPtr<web::WebState>>& GetControlledWebStates()
      const {
    return task_->controlled_web_states_;
  }

  // Returns the request before `WebState` applies its own support check.
  web::SustainedPageMode RequestedTabMode() const {
    TestBrowser browser(profile_.get());
    TabInsertion::Params params;
    ActorTask::ConfigureTabInsertion(*browser.GetWebStateList(),
                                     /*anchor_web_state=*/nullptr, params);
    return params.sustained_page_mode;
  }

  void SetTaskState(ActorTaskState state) { task_->SetState(state); }

  void ResetTaskWithPreapprovedSensitiveSites(
      std::vector<HostSuffix> preapproved_sensitive_sites) {
    task_ =
        CreateTask(ActorTaskId(1), "Test Task", TestSource(), base::DoNothing(),
                   std::move(preapproved_sensitive_sites));
  }

  // Returns a request prompting the user to confirm `message`.
  static InterruptRequest MakeConfirmation(std::string_view message) {
    return ConfirmationInterrupt{.message = std::string(message)};
  }

  // Returns a request asking the user `message`.
  static InterruptRequest MakeClarification(std::string_view message) {
    return ClarificationInterrupt{.message = std::string(message)};
  }

  // Returns a request yielding control to the user with `message`.
  static InterruptRequest MakeTakeover(std::string_view message) {
    return TakeoverInterrupt{.message = std::string(message)};
  }

  // Returns an `on_response` that records the task state and response.
  InterventionResultCallback<InterruptTaskResult> RecordStateOnResponse(
      ResponseFuture& future) {
    return base::BindLambdaForTesting(
        [&future,
         task = task_.get()](InterventionResult<InterruptTaskResult> result) {
          future.SetValue(task->GetState(), std::move(result));
        });
  }

  void TriggerOnWillExecuteTool(ToolType tool_type,
                                web::WebStateID web_state_id) {
    task_->OnWillExecuteTool(tool_type, web_state_id);
  }

  // Fires the page load timeout, cancelling the timer as production does.
  void TriggerOnPageLoadedTimeout() { task_->load_timeout_timer_.FireNow(); }

  // Returns whether `task_` has a tab observation in progress.
  bool HasPendingObservation() const { return task_->HasPendingObservation(); }

  // Reports a blocked navigation to `task_`, as its policy deciders do.
  void BlockNavigation() {
    task_->OnNavigationBlocked(
        mojom::ActionResultCode::kTriggeredNavigationBlocked);
  }

  // Creates a WebState whose PageContext extraction hangs until timed out and
  // registers it as a controlled WebState on `task_`.
  std::unique_ptr<web::FakeWebState> AttachHangingWebState() {
    std::unique_ptr<web::FakeWebState> web_state =
        CreateWebStateWithHangingExtraction(profile_.get());
    task_->AddControlledWebState(web_state.get());
    return web_state;
  }

  // Registers and returns a fake intervention delegate on `task_`.
  [[nodiscard]] FakeActorTaskInterventionDelegate*
  SetFakeInterventionDelegate() {
    FakeActorTaskInterventionDelegate* delegate =
        [[FakeActorTaskInterventionDelegate alloc] init];
    task_->SetInterventionDelegate(delegate);
    return delegate;
  }

  // Attaches `ActorTabHelper` to `web_state`, marks it controlled by `task_`,
  // and returns the helper.
  ActorTabHelper* AttachControlledWebStateWithHelper(
      web::FakeWebState& web_state) {
    ActorTabHelper::CreateForWebState(&web_state);
    AddControlledWebState(web_state.GetWeakPtr());
    return ActorTabHelper::FromWebState(&web_state);
  }

  // Starts `Act()` on `task_` and drains non-delayed tasks until its
  // post-action observation is pending.
  void StartActPendingObservation(
      base::test::TestFuture<PerformActionsResult>& future,
      std::vector<std::unique_ptr<ActorToolRequest>> actions = {}) {
    task_->Act(std::move(actions), "Update", future.GetCallback());
    FlushCurrentSequence();
    ASSERT_TRUE(HasPendingObservation());
    ASSERT_FALSE(future.IsReady());
  }

  // Starts a confirmation `Interrupt()` on `task_`, completes the prompt, and
  // drains non-delayed tasks until its post-interrupt observation is pending.
  void StartConfirmedInterruptPendingObservation(
      FakeActorTaskInterventionDelegate* delegate,
      InterruptFuture& future) {
    task_->Interrupt(MakeConfirmation("Confirm"), future.GetCallback());
    FlushCurrentSequence();
    ASSERT_TRUE(delegate.hasPendingUserIntervention);
    [delegate runConfirmationCompletionWithAnswer:@"Yes"];
    FlushCurrentSequence();
    ASSERT_TRUE(HasPendingObservation());
    ASSERT_FALSE(future.IsReady());
  }

  web::FakeWebFrame* AttachMainWebFrame(web::FakeWebState* web_state) {
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    auto main_frame = web::FakeWebFrame::CreateMainWebFrame();
    web::FakeWebFrame* main_frame_ptr = main_frame.get();
    frames_manager->AddWebFrame(std::move(main_frame));
    web_state->SetWebFramesManager(web::ContentWorld::kIsolatedWorld,
                                   std::move(frames_manager));
    return main_frame_ptr;
  }

  // Declared and initialized before `task_environment_` so feature overrides
  // are active before thread-pool startup and outlive its shutdown.
  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  NullEnterprisePolicyChecker policy_checker_;
  web::ScopedTestingWebClient web_client_{
      std::make_unique<web::FakeWebClient>()};
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<AggregatedJournal> journal_;
  std::unique_ptr<ActorToolFactory> tool_factory_;
  std::unique_ptr<ProfileContextResolver> profile_context_resolver_;
  int stop_request_count_ = 0;
  std::optional<ActorTaskStoppedReason> requested_stop_reason_;
  std::unique_ptr<ActorTask> task_;
};

// Tests that the task correctly identifies if it is controlling a given
// WebState. It also verifies that it handles destroyed WebStates and null
// pointers gracefully.
TEST_F(ActorTaskTest, IsControllingWebState) {
  std::unique_ptr<web::FakeWebState> web_state1 =
      std::make_unique<web::FakeWebState>();

  std::unique_ptr<web::FakeWebState> web_state2 =
      std::make_unique<web::FakeWebState>();

  // web_state1 is added, simulate it being controlled.
  AddControlledWebState(web_state1->GetWeakPtr());

  EXPECT_TRUE(task_->IsControllingWebState(web_state1.get()));
  EXPECT_FALSE(task_->IsControllingWebState(web_state2.get()));

  // Test that when the web state is destroyed, it returns false instead of
  // crashing.
  web_state1.reset();

  // Create a third fake webstate to pass as parameter, just to ensure it safely
  // walks past the now-destroyed weak pointer.
  std::unique_ptr<web::FakeWebState> web_state3 =
      std::make_unique<web::FakeWebState>();

  EXPECT_FALSE(task_->IsControllingWebState(web_state3.get()));

  // Test that passing nullptr returns false gracefully.
  EXPECT_FALSE(task_->IsControllingWebState(nullptr));
}

// Tests that the getter for controlled WebStates returns the correct list of
// WebStates.
TEST_F(ActorTaskTest, ControlledWebStatesGetter) {
  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();
  AddControlledWebState(web_state->GetWeakPtr());

  const auto& controlled_states = GetControlledWebStates();
  EXPECT_EQ(1u, controlled_states.size());
  EXPECT_EQ(web_state.get(), controlled_states[0].get());
}

// Tests that SetState updates the state and logs to the journal.
TEST_F(ActorTaskTest, SetState) {
  SetTaskState(ActorTaskState::kActing);

  EXPECT_EQ(ActorTaskState::kActing, task_->GetState());

  std::vector<mojom::JournalEntryPtr> logs = GetLogsForTesting(journal_.get());
  ASSERT_EQ(1u, logs.size());
  EXPECT_EQ("ActorTask::SetState", logs[0]->event);

  ASSERT_EQ(2u, logs[0]->details.size());
  EXPECT_EQ("current_state", logs[0]->details[0]->key);
  EXPECT_EQ("Init", logs[0]->details[0]->value);
  EXPECT_EQ("new_state", logs[0]->details[1]->key);
  EXPECT_EQ("Acting", logs[0]->details[1]->value);
}

// Tests that adding a new controlled web state notifies observers.
TEST_F(ActorTaskTest, AddControlledWebStateNotifiesObserver) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);

  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();

  observer.didAddWebStateCalled = NO;
  AddControlledWebState(web_state->GetWeakPtr());
  EXPECT_FALSE(observer.didAddWebStateCalled);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.didAddWebStateCalled; }));

  EXPECT_TRUE(observer.didAddWebStateCalled);
  EXPECT_EQ(web_state.get(), observer.addedWebState.get());
}

// Tests that AddControlledWebState correctly adds a WebState to the controlled
// list and notifies observers.
TEST_F(ActorTaskTest, AddControlledWebState) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);

  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();

  observer.didAddWebStateCalled = NO;
  task_->AddControlledWebState(web_state.get());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.didAddWebStateCalled; }));

  EXPECT_TRUE(observer.didAddWebStateCalled);
  EXPECT_EQ(web_state.get(), observer.addedWebState.get());

  const auto& controlled_states = GetControlledWebStates();
  EXPECT_EQ(1u, controlled_states.size());
  EXPECT_EQ(web_state.get(), controlled_states[0].get());

  std::vector<mojom::JournalEntryPtr> logs = GetLogsForTesting(journal_.get());
  ASSERT_EQ(1u, logs.size());
  EXPECT_EQ("ActorTask::AddControlledWebState", logs[0]->event);
  ASSERT_EQ(1u, logs[0]->details.size());
  EXPECT_EQ("web_state_id", logs[0]->details[0]->key);
  EXPECT_EQ(base::NumberToString(web_state->GetUniqueIdentifier().identifier()),
            logs[0]->details[0]->value);

  // Test adding nullptr or duplicate.
  observer.didAddWebStateCalled = NO;
  task_->AddControlledWebState(nullptr);
  task_->AddControlledWebState(web_state.get());
  FlushCurrentSequence();
  EXPECT_FALSE(observer.didAddWebStateCalled);
  EXPECT_EQ(1u, GetControlledWebStates().size());
  EXPECT_EQ(1u, GetLogsForTesting(journal_.get()).size());
}

// Tests that AddObserver registers the observer and sends it a snapshot of the
// current state and controlled web states taken at registration time.
TEST_F(ActorTaskTest, AddObserverPostsRegistrationSnapshot) {
  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();
  AddControlledWebState(web_state->GetWeakPtr());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(
      MakeSuccessfulActorToolRequest(web_state->GetUniqueIdentifier()));

  task_->Act(std::move(actions), "Performing some actions", base::DoNothing());

  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  EXPECT_FALSE(observer.didRegisterCalled);

  task_->AddObserver(observer);
  const ActorTaskState state_at_registration = task_->GetState();
  EXPECT_FALSE(observer.didRegisterCalled);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.didRegisterCalled; }));

  EXPECT_TRUE(observer.didRegisterCalled);
  EXPECT_EQ(state_at_registration, observer.registeredState);
  EXPECT_EQ(ActorTaskId(1), observer.registeredTaskId);
  EXPECT_NSEQ(@"Test Task", observer.registeredTaskTitle);
  EXPECT_NSEQ(@"Performing some actions", observer.registeredTaskUpdate);
  ASSERT_EQ(1u, observer.registeredWebStates.size());
  EXPECT_EQ(web_state.get(), observer.registeredWebStates[0].get());
}

// Tests that registering an observer before `Act` is ever called (no task
// update cached) works successfully and provides an empty update string.
TEST_F(ActorTaskTest, AddObserverBeforeActHasEmptyUpdate) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  EXPECT_FALSE(observer.didRegisterCalled);

  task_->AddObserver(observer);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.didRegisterCalled; }));

  EXPECT_TRUE(observer.didRegisterCalled);
  EXPECT_NSEQ(@"", observer.registeredTaskUpdate);
}

// Tests that SetState notifies the observer.
TEST_F(ActorTaskTest, SetStateNotifiesObserver) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);

  observer.didChangeStateCalled = NO;
  SetTaskState(ActorTaskState::kActing);
  EXPECT_FALSE(observer.didChangeStateCalled);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.didChangeStateCalled; }));

  EXPECT_TRUE(observer.didChangeStateCalled);
  EXPECT_EQ(ActorTaskState::kActing, observer.newState);
  EXPECT_EQ(ActorTaskState::kInit, observer.oldState);
}

// Tests that RemoveObserver stops updates.
TEST_F(ActorTaskTest, RemoveObserverStopsUpdates) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);

  task_->RemoveObserver(observer);

  observer.didChangeStateCalled = NO;
  SetTaskState(ActorTaskState::kActing);
  FlushCurrentSequence();

  EXPECT_FALSE(observer.didRegisterCalled);
  EXPECT_FALSE(observer.didChangeStateCalled);
}

// Tests that OnWillExecuteTool propagates execution updates to registered
// observers, covering both mapped tools and fallback unmapped tools.
TEST_F(ActorTaskTest, OnWillExecuteToolNotifiesObserver) {
  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();
  AddControlledWebState(web_state->GetWeakPtr());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(
      MakeSuccessfulActorToolRequest(web_state->GetUniqueIdentifier()));

  task_->Act(std::move(actions), "Acting update", base::DoNothing());

  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.didRegisterCalled; }));

  // 1. Test a successfully mapped tool execution.
  observer.willExecuteToolCalled = NO;
  TriggerOnWillExecuteTool(ToolType::kNavigate,
                           web_state->GetUniqueIdentifier());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.willExecuteToolCalled; }));

  EXPECT_TRUE(observer.willExecuteToolCalled);
  EXPECT_EQ(ToolType::kNavigate, observer.toolType);
  EXPECT_EQ(web_state.get(), observer.toolWebState.get());

  // 2. Test an unmapped/fallback tool execution.
  observer.willExecuteToolCalled = NO;
  TriggerOnWillExecuteTool(ToolType::kUnknown,
                           web_state->GetUniqueIdentifier());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.willExecuteToolCalled; }));

  EXPECT_TRUE(observer.willExecuteToolCalled);
  EXPECT_EQ(ToolType::kUnknown, observer.toolType);
  EXPECT_EQ(web_state.get(), observer.toolWebState.get());
}

// Tests that `onWebState:` delivers a null weak pointer for invalid
// or uncontrolled WebState IDs.
TEST_F(ActorTaskTest,
       OnWillExecuteToolPassesNullWebStateForInvalidOrUncontrolledID) {
  web::FakeWebState controlled_web_state;
  web::FakeWebState uncontrolled_web_state;
  task_->AddControlledWebState(&controlled_web_state);

  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);
  FlushCurrentSequence();

  observer.willExecuteToolCalled = NO;
  TriggerOnWillExecuteTool(ToolType::kWait, web::WebStateID());
  FlushCurrentSequence();
  EXPECT_TRUE(observer.willExecuteToolCalled);
  EXPECT_FALSE(observer.toolWebStateWasValid);
  EXPECT_EQ(nullptr, observer.toolWebState.get());

  observer.willExecuteToolCalled = NO;
  TriggerOnWillExecuteTool(ToolType::kClick,
                           uncontrolled_web_state.GetUniqueIdentifier());
  FlushCurrentSequence();
  EXPECT_TRUE(observer.willExecuteToolCalled);
  EXPECT_FALSE(observer.toolWebStateWasValid);
  EXPECT_EQ(nullptr, observer.toolWebState.get());
}

// Tests that `webStates:`, `didAddWebState:`, and `onWebState:` deliver
// invalidated weak pointers if the WebState is destroyed before delivery.
TEST_F(ActorTaskTest,
       ObserverWebStateCallbacksDeliverInvalidatedWeakPtrWhenDestroyed) {
  std::optional<web::FakeWebState> web_state(std::in_place);
  FakeActorTaskUpdatesObserver* existing_observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(existing_observer);
  FlushCurrentSequence();

  task_->AddControlledWebState(&*web_state);
  TriggerOnWillExecuteTool(ToolType::kClick, web_state->GetUniqueIdentifier());

  FakeActorTaskUpdatesObserver* new_observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(new_observer);

  web_state.reset();
  FlushCurrentSequence();

  EXPECT_TRUE(existing_observer.didAddWebStateCalled);
  EXPECT_FALSE(existing_observer.addedWebStateWasValid);
  EXPECT_TRUE(existing_observer.willExecuteToolCalled);
  EXPECT_FALSE(existing_observer.toolWebStateWasValid);

  EXPECT_TRUE(new_observer.didRegisterCalled);
  ASSERT_EQ(1u, new_observer.registeredWebStatesWereValid.size());
  EXPECT_FALSE(new_observer.registeredWebStatesWereValid[0]);
}

// Tests that multiple observers are notified successfully.
TEST_F(ActorTaskTest, MultipleObserversNotified) {
  FakeActorTaskUpdatesObserver* observer1 =
      [[FakeActorTaskUpdatesObserver alloc] init];
  FakeActorTaskUpdatesObserver* observer2 =
      [[FakeActorTaskUpdatesObserver alloc] init];

  task_->AddObserver(observer1);
  task_->AddObserver(observer2);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return observer1.didRegisterCalled && observer2.didRegisterCalled;
  }));

  observer1.didChangeStateCalled = NO;
  observer2.didChangeStateCalled = NO;

  SetTaskState(ActorTaskState::kActing);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return observer1.didChangeStateCalled && observer2.didChangeStateCalled;
  }));

  EXPECT_TRUE(observer1.didChangeStateCalled);
  EXPECT_TRUE(observer2.didChangeStateCalled);
}

// Tests that registering a new observer only fires didRegister on that new
// observer, and does not re-notify already registered observers.
TEST_F(ActorTaskTest, NewObserverRegistrationIsIsolated) {
  FakeActorTaskUpdatesObserver* observer1 =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer1);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer1.didRegisterCalled; }));
  EXPECT_TRUE(observer1.didRegisterCalled);

  observer1.didRegisterCalled = NO;

  FakeActorTaskUpdatesObserver* observer2 =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer2);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer2.didRegisterCalled; }));

  EXPECT_TRUE(observer2.didRegisterCalled);
  EXPECT_FALSE(observer1.didRegisterCalled);
}

// Tests that calling Act multiple times updates the cached task update blurb
// when non-empty, preserves the cached blurb when given an empty string, and
// provides the latest cached update to subsequent observer registrations.
TEST_F(ActorTaskTest, CachesLatestTaskUpdateAcrossActs) {
  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();
  AddControlledWebState(web_state->GetWeakPtr());

  std::vector<std::unique_ptr<ActorToolRequest>> actions_1;
  actions_1.push_back(
      MakeSuccessfulActorToolRequest(web_state->GetUniqueIdentifier()));
  task_->Act(std::move(actions_1), "First Update", base::DoNothing());

  FakeActorTaskUpdatesObserver* observer1 =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer1);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer1.didRegisterCalled; }));
  EXPECT_NSEQ(@"First Update", observer1.registeredTaskUpdate);

  // An empty task update should not overwrite the previously cached update.
  std::vector<std::unique_ptr<ActorToolRequest>> actions_empty;
  actions_empty.push_back(
      MakeSuccessfulActorToolRequest(web_state->GetUniqueIdentifier()));
  task_->Act(std::move(actions_empty), "", base::DoNothing());

  FakeActorTaskUpdatesObserver* observer_empty =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer_empty);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer_empty.didRegisterCalled; }));
  EXPECT_NSEQ(@"First Update", observer_empty.registeredTaskUpdate);

  std::vector<std::unique_ptr<ActorToolRequest>> actions_2;
  actions_2.push_back(
      MakeSuccessfulActorToolRequest(web_state->GetUniqueIdentifier()));
  task_->Act(std::move(actions_2), "Second Update", base::DoNothing());

  FakeActorTaskUpdatesObserver* observer2 =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer2);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer2.didRegisterCalled; }));
  EXPECT_NSEQ(@"Second Update", observer2.registeredTaskUpdate);
}

// Tests that optional protocol methods are safely ignored for observers that
// do not implement them.
TEST_F(ActorTaskTest, OptionalMethodsGracefullyIgnored) {
  BarebonesActorTaskUpdatesObserver* observer =
      [[BarebonesActorTaskUpdatesObserver alloc] init];

  task_->AddObserver(observer);

  EXPECT_NO_FATAL_FAILURE({ SetTaskState(ActorTaskState::kActing); });

  EXPECT_NO_FATAL_FAILURE({
    TriggerOnWillExecuteTool(ToolType::kNavigate,
                             web::WebStateID::FromSerializedValue(123));
  });
  EXPECT_NO_FATAL_FAILURE({ FlushCurrentSequence(); });

  task_->RemoveObserver(observer);
}

// Tests that an observer can safely unregister itself from within an active
// notification callback without causing reentrancy crashes or undefined
// behavior.
TEST_F(ActorTaskTest, SafeSelfRemovalDuringNotification) {
  // Autorelease pool forces the observer (and its raw_ptr member) to deallocate
  // before `TearDown` destroys `task_`, preventing dangling raw_ptr errors.
  @autoreleasepool {
    SelfRemovingActorTaskUpdatesObserver* observer =
        [[SelfRemovingActorTaskUpdatesObserver alloc] initWithTask:task_.get()];

    task_->AddObserver(observer);
    EXPECT_FALSE(observer.didChangeStateCalled);

    EXPECT_NO_FATAL_FAILURE({
      SetTaskState(ActorTaskState::kActing);
      ASSERT_TRUE(base::test::RunUntil(
          [&]() { return observer.didChangeStateCalled; }));
    });

    EXPECT_TRUE(observer.didChangeStateCalled);

    observer.didChangeStateCalled = NO;
    SetTaskState(ActorTaskState::kFinished);
    FlushCurrentSequence();
    EXPECT_FALSE(observer.didChangeStateCalled);
  }
}

// Test that successful execution of Act transitions the state to reflecting
// before the Act completion callback is executed.
TEST_F(ActorTaskTest, StateTransitionsToReflectingBeforeCallback) {
  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();
  AddControlledWebState(web_state->GetWeakPtr());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(
      MakeSuccessfulActorToolRequest(web_state->GetUniqueIdentifier()));

  bool callback_executed = false;
  ActorTaskState state_in_callback = ActorTaskState::kInit;

  task_->Act(
      std::move(actions), "Performing actions",
      base::BindOnce(
          [](bool* executed, ActorTaskState* state, const ActorTask* task,
             PerformActionsResult result) {
            *executed = true;
            *state = task->GetState();
          },
          base::Unretained(&callback_executed),
          base::Unretained(&state_in_callback), base::Unretained(task_.get())));

  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_TRUE(callback_executed);
  EXPECT_EQ(ActorTaskState::kReflecting, state_in_callback);
}

// Test that deferred execution of Act transitions the state to reflecting
// before the Act completion callback is executed when page loading completes.
TEST_F(ActorTaskTest, StateTransitionsToReflectingBeforeDeferredCallback) {
  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();
  web_state->SetLoading(true);
  AddControlledWebState(web_state->GetWeakPtr());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(
      MakeSuccessfulActorToolRequest(web_state->GetUniqueIdentifier()));

  bool callback_executed = false;
  ActorTaskState state_in_callback = ActorTaskState::kInit;

  task_->Act(
      std::move(actions), "Performing actions on loading state",
      base::BindOnce(
          [](bool* executed, ActorTaskState* state, const ActorTask* task,
             PerformActionsResult result) {
            *executed = true;
            *state = task->GetState();
          },
          base::Unretained(&callback_executed),
          base::Unretained(&state_in_callback), base::Unretained(task_.get())));

  EXPECT_FALSE(callback_executed);

  // Let the engine complete; the reply is deferred until the page loads.
  FlushCurrentSequence();
  EXPECT_FALSE(callback_executed);

  // Stop loading to trigger the deferred callback.
  web_state->SetLoading(false);
  EXPECT_FALSE(callback_executed);
  ASSERT_TRUE(base::test::RunUntil([&]() { return callback_executed; }));

  EXPECT_TRUE(callback_executed);
  EXPECT_EQ(ActorTaskState::kReflecting, state_in_callback);
}

// Test that deferred execution of Act transitions the state to reflecting
// before the Act completion callback is executed when page loading times out.
TEST_F(ActorTaskTest, StateTransitionsToReflectingBeforeTimeoutCallback) {
  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();
  web_state->SetLoading(true);
  AddControlledWebState(web_state->GetWeakPtr());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(
      MakeSuccessfulActorToolRequest(web_state->GetUniqueIdentifier()));

  bool callback_executed = false;
  ActorTaskState state_in_callback = ActorTaskState::kInit;

  task_->Act(
      std::move(actions), "Performing actions on loading state",
      base::BindOnce(
          [](bool* executed, ActorTaskState* state, const ActorTask* task,
             PerformActionsResult result) {
            *executed = true;
            *state = task->GetState();
          },
          base::Unretained(&callback_executed),
          base::Unretained(&state_in_callback), base::Unretained(task_.get())));

  EXPECT_FALSE(callback_executed);

  // Let the engine complete; the reply is deferred until the page loads.
  FlushCurrentSequence();
  EXPECT_FALSE(callback_executed);

  // Directly trigger the page load timeout callback.
  TriggerOnPageLoadedTimeout();
  EXPECT_FALSE(callback_executed);
  ASSERT_TRUE(base::test::RunUntil([&]() { return callback_executed; }));

  EXPECT_TRUE(callback_executed);
  EXPECT_EQ(ActorTaskState::kReflecting, state_in_callback);
}

// Tests that a completed `Act` reply posted by the task is delivered even if
// the task is destroyed before the reply runs.
TEST_F(ActorTaskTest, ActReplyDeliveredAfterTaskDestroyed) {
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act({}, "Performing actions", future.GetCallback());
  ASSERT_FALSE(future.IsReady());
  task_.reset();

  const PerformActionsResult& result = future.Get();
  EXPECT_TRUE(result.action_results.empty());
  EXPECT_TRUE(result.page_contexts.empty());
}

// Tests that a rejected `Act` reply posted by the task is delivered even if the
// task is destroyed before the reply runs.
TEST_F(ActorTaskTest, RejectedActReplyDeliveredAfterTaskDestroyed) {
  std::vector<std::unique_ptr<ActorToolRequest>> first_actions;
  first_actions.push_back(MakeSuccessfulActorToolRequest());
  task_->Act(std::move(first_actions), "Performing actions", base::DoNothing());

  std::vector<std::unique_ptr<ActorToolRequest>> second_actions;
  second_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(second_actions), "Performing actions",
             future.GetCallback());
  task_.reset();

  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kExecutionEngineExistingAction,
            result.action_results[0].tool_result.code());
}

// Tests that stopping a task sets the terminal state matching the stop reason:
// completions finish the task, errors fail it, and other stops cancel it.
TEST_F(ActorTaskTest, StopSetsTerminalStateForReason) {
  const std::pair<ActorTaskStoppedReason, ActorTaskState> kCases[] = {
      {ActorTaskStoppedReason::kTaskComplete, ActorTaskState::kFinished},
      {ActorTaskStoppedReason::kModelError, ActorTaskState::kFailed},
      {ActorTaskStoppedReason::kBrowserFailure, ActorTaskState::kFailed},
      {ActorTaskStoppedReason::kStoppedByUser, ActorTaskState::kCancelled},
      {ActorTaskStoppedReason::kTabDetached, ActorTaskState::kCancelled},
      {ActorTaskStoppedReason::kShutdown, ActorTaskState::kCancelled},
      {ActorTaskStoppedReason::kUserStartedNewChat, ActorTaskState::kCancelled},
  };
  for (const auto& [reason, expected_state] : kCases) {
    SCOPED_TRACE(static_cast<int>(reason));
    std::unique_ptr<ActorTask> task =
        CreateTask(ActorTaskId(2), "Stopped Task");
    task->Stop(reason);
    EXPECT_EQ(expected_state, task->GetState());
  }
}

// Test that `Act` on a stopped task posts `kTaskWentAway` to its callback and
// does not revive the task.
TEST_F(ActorTaskTest, ActOnStoppedTaskRepliesTaskWentAway) {
  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  ASSERT_EQ(ActorTaskState::kCancelled, task_->GetState());

  base::test::TestFuture<PerformActionsResult> future;
  task_->Act({}, "Ignored update", future.GetCallback());

  EXPECT_FALSE(future.IsReady());
  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            results[0].tool_result.code());
  EXPECT_EQ(ActorTaskState::kCancelled, task_->GetState());
}

// Test that stopping a task while a tool is in flight replies `kTaskWentAway`
// exactly once, logs it as the `PerformActionsFinished` result, and does not
// transition to `kReflecting`.
TEST_F(ActorTaskTest, StopWhileToolInFlightRepliesTaskWentAway) {
  RecordingJournalObserver journal_observer(*journal_);
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());

  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Performing actions", future.GetCallback());
  ASSERT_FALSE(future.IsReady());

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            results[0].tool_result.code());
  std::vector<const mojom::JournalEntry*> finished_entries =
      journal_observer.EntriesNamed("PerformActionsFinished");
  ASSERT_EQ(1u, finished_entries.size());
  EXPECT_EQ(base::ToString(mojom::ActionResultCode::kTaskWentAway),
            FindJournalDetail(*finished_entries[0], "result_code"));
  FlushCurrentSequence();
  EXPECT_EQ(ActorTaskState::kCancelled, task_->GetState());
}

// Test that stopping a task while `Act` is deferred on a loading page replies
// `kTaskWentAway` once.
TEST_F(ActorTaskTest, StopDuringDeferredActCompletionRepliesTaskWentAway) {
  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();
  web_state->SetLoading(true);
  AddControlledWebState(web_state->GetWeakPtr());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());

  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Performing actions on loading state",
             future.GetCallback());

  // Let the engine complete so the task defers the completion on the load.
  FlushCurrentSequence();
  ASSERT_FALSE(future.IsReady());

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);

  // Finishing load and advancing past the load timeout must not reply again.
  web_state->SetLoading(false);
  task_environment_.FastForwardUntilNoTasksRemain();

  ASSERT_TRUE(future.IsReady());
  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            results[0].tool_result.code());
  EXPECT_EQ(ActorTaskState::kCancelled, task_->GetState());
}

// Tests that destroying the only loading WebState while `Act` is deferred on
// its load requests a stop without observing and replies `kTaskWentAway` once
// stopped.
TEST_F(ActorTaskTest,
       WebStateDestroyedDuringDeferredActRequestsStopWithoutObserving) {
  std::optional<web::FakeWebState> web_state(std::in_place);
  web_state->SetLoading(true);
  AddControlledWebState(web_state->GetWeakPtr());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Performing actions on loading state",
             future.GetCallback());
  // Let the engine complete so the task defers the completion on the load.
  FlushCurrentSequence();
  ASSERT_FALSE(future.IsReady());

  web_state.reset();

  EXPECT_EQ(1, stop_request_count_);
  EXPECT_EQ(ActorTaskStoppedReason::kTabDetached, requested_stop_reason_);
  EXPECT_FALSE(HasPendingObservation());
  // Advance past the page load timeout to verify no reply runs before `Stop()`.
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_FALSE(future.IsReady());

  task_->Stop(ActorTaskStoppedReason::kTabDetached);
  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            result.action_results[0].tool_result.code());
  EXPECT_TRUE(result.page_contexts.empty());
  EXPECT_EQ(ActorTaskState::kCancelled, task_->GetState());
}

// Tests that destroying one of two loading WebStates during a deferred `Act`
// keeps the task active and completes once the remaining WebState stops
// loading.
TEST_F(ActorTaskTest,
       DestroyingOneOfTwoLoadingWebStatesSkipsDestroyedObservation) {
  std::optional<web::FakeWebState> destroyed_web_state(std::in_place);
  web::FakeWebState kept_web_state;
  destroyed_web_state->SetLoading(true);
  kept_web_state.SetLoading(true);
  AddControlledWebState(destroyed_web_state->GetWeakPtr());
  AddControlledWebState(kept_web_state.GetWeakPtr());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Performing actions on loading states",
             future.GetCallback());
  // Let the engine complete so the task defers the completion on the loads.
  FlushCurrentSequence();
  ASSERT_FALSE(future.IsReady());

  destroyed_web_state.reset();
  // Drain to verify completion stays deferred while `kept_web_state` loads.
  FlushCurrentSequence();
  EXPECT_EQ(0, stop_request_count_);
  EXPECT_FALSE(future.IsReady());

  kept_web_state.SetLoading(false);
  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_TRUE(result.action_results[0].tool_result.IsOk());
  ASSERT_EQ(1u, result.page_contexts.size());
  ASSERT_NE(nullptr, result.page_contexts[0]);
  EXPECT_EQ(kept_web_state.GetUniqueIdentifier(),
            result.page_contexts[0]->tab_id);
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
}

// Test that stopping the task from a `willExecuteTool` observer notification
// cancels the engine without running the tool or the remaining actions.
TEST_F(ActorTaskTest, StopFromWillExecuteToolObserverCancelsEngine) {
  StoppingOnWillExecuteToolObserver* observer =
      [[StoppingOnWillExecuteToolObserver alloc] initWithTask:task_.get()];
  task_->AddObserver(observer);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  actions.push_back(MakeSuccessfulActorToolRequest());

  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Performing actions", future.GetCallback());

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            results[0].tool_result.code());
  EXPECT_EQ(ActorTaskState::kCancelled, task_->GetState());
  FlushCurrentSequence();
  EXPECT_EQ(1, observer.willExecuteToolCount);

  task_->RemoveObserver(observer);
}

// Test that an `Act` issued while a previous one has not replied is rejected
// with `kExecutionEngineExistingAction`, without affecting the first one.
TEST_F(ActorTaskTest, ConcurrentActIsRejected) {
  // Untargeted requests, so tool creation does not fail synchronously on tab
  // resolution.
  std::vector<std::unique_ptr<ActorToolRequest>> first_actions;
  first_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> first_future;
  task_->Act(std::move(first_actions), "First", first_future.GetCallback());
  ASSERT_FALSE(first_future.IsReady());

  std::vector<std::unique_ptr<ActorToolRequest>> second_actions;
  second_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> second_future;
  task_->Act(std::move(second_actions), "Second", second_future.GetCallback());

  EXPECT_FALSE(second_future.IsReady());
  const std::vector<ActionResult>& second_results =
      second_future.Get().action_results;
  ASSERT_EQ(1u, second_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kExecutionEngineExistingAction,
            second_results[0].tool_result.code());

  ASSERT_TRUE(first_future.Wait());
  for (const ActionResult& result : first_future.Get().action_results) {
    EXPECT_TRUE(result.tool_result.IsOk());
  }
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
}

// Test that an `Act` issued while a previous one is waiting for page loading to
// complete is rejected with `kExecutionEngineExistingAction`.
TEST_F(ActorTaskTest, ConcurrentActWhileDeferredPageLoadingIsRejected) {
  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();
  web_state->SetLoading(true);
  AddControlledWebState(web_state->GetWeakPtr());

  // Untargeted, so the tool runs instead of failing on tab resolution.
  std::vector<std::unique_ptr<ActorToolRequest>> first_actions;
  first_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> first_future;
  task_->Act(std::move(first_actions), "First", first_future.GetCallback());

  // Let the tool complete on the engine. The request is now waiting for the
  // page to finish loading.
  FlushCurrentSequence();
  ASSERT_FALSE(first_future.IsReady());

  std::vector<std::unique_ptr<ActorToolRequest>> second_actions;
  second_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> second_future;
  task_->Act(std::move(second_actions), "Second", second_future.GetCallback());

  EXPECT_FALSE(second_future.IsReady());
  const std::vector<ActionResult>& second_results =
      second_future.Get().action_results;
  ASSERT_EQ(1u, second_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kExecutionEngineExistingAction,
            second_results[0].tool_result.code());

  // Finish loading to allow the first request to complete.
  web_state->SetLoading(false);
  ASSERT_TRUE(first_future.Wait());
  for (const ActionResult& result : first_future.Get().action_results) {
    EXPECT_TRUE(result.tool_result.IsOk());
  }
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
}

// Tests that a confirmation during a pending `Act` is rejected without
// prompting, and that the `Act` still completes.
TEST_F(ActorTaskTest, InterruptWhileActPendingIsRejected) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();
  web_state->SetLoading(true);
  AddControlledWebState(web_state->GetWeakPtr());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Act", act_future.GetCallback());
  // Let the tool complete on the engine. The request is now waiting for the
  // page to finish loading.
  FlushCurrentSequence();
  ASSERT_FALSE(act_future.IsReady());
  ASSERT_EQ(ActorTaskState::kActing, task_->GetState());

  InterruptFuture result;
  task_->Interrupt(MakeConfirmation("Please confirm"), result.GetCallback());
  ASSERT_FALSE(result.Get().has_value());
  EXPECT_EQ(InterventionError::kTaskRejected, result.Get().error());
  FlushCurrentSequence();
  EXPECT_FALSE(delegate.requestConfirmationCalled);
  EXPECT_EQ(ActorTaskState::kActing, task_->GetState());

  web_state->SetLoading(false);
  ASSERT_TRUE(act_future.Wait());
  for (const ActionResult& action_result : act_future.Get().action_results) {
    EXPECT_TRUE(action_result.tool_result.IsOk());
  }
}

// Tests that an `Act` during a pending confirmation is rejected, and accepted
// once the confirmation is answered.
TEST_F(ActorTaskTest, ActWhileInterruptPendingIsRejected) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);

  InterruptFuture interrupt_result;
  task_->Interrupt(MakeConfirmation("Please confirm"),
                   interrupt_result.GetCallback());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.hasPendingUserIntervention; }));

  base::test::TestFuture<PerformActionsResult> rejected_future;
  task_->Act({}, "Rejected", rejected_future.GetCallback());
  const std::vector<ActionResult>& rejected_results =
      rejected_future.Get().action_results;
  ASSERT_EQ(1u, rejected_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kExecutionEngineExistingAction,
            rejected_results[0].tool_result.code());
  EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
  ASSERT_TRUE(interrupt_result.Get().has_value());
  EXPECT_EQ(InterruptResponse::kAnswered,
            interrupt_result.Get().value().reply.response());
  EXPECT_EQ("Yes", interrupt_result.Get().value().reply.answer());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> accepted_future;
  task_->Act(std::move(actions), "Accepted", accepted_future.GetCallback());
  ASSERT_TRUE(accepted_future.Wait());
  for (const ActionResult& action_result :
       accepted_future.Get().action_results) {
    EXPECT_TRUE(action_result.tool_result.IsOk());
  }
}

// Test that the next `Act` can be issued from within the previous `Act`
// callback.
TEST_F(ActorTaskTest, ActFromActCallbackIsAccepted) {
  base::test::TestFuture<PerformActionsResult> second_future;
  std::vector<std::unique_ptr<ActorToolRequest>> first_actions;
  first_actions.push_back(MakeSuccessfulActorToolRequest());
  task_->Act(std::move(first_actions), "First",
             base::BindLambdaForTesting([&](PerformActionsResult) {
               std::vector<std::unique_ptr<ActorToolRequest>> second_actions;
               second_actions.push_back(MakeSuccessfulActorToolRequest());
               task_->Act(std::move(second_actions), "Second",
                          second_future.GetCallback());
             }));

  ASSERT_TRUE(second_future.Wait());
  for (const ActionResult& result : second_future.Get().action_results) {
    EXPECT_TRUE(result.tool_result.IsOk());
  }
}

// Test that stopping a task resets the tab helper's control state to
// kInactive.
TEST_F(ActorTaskTest, StopSetsControlStateToInactive) {
  auto web_state = std::make_unique<web::FakeWebState>();
  ActorTabHelper::CreateForWebState(web_state.get());
  ActorTabHelper* helper = ActorTabHelper::FromWebState(web_state.get());
  ASSERT_NE(helper, nullptr);
  EXPECT_EQ(helper->GetControlState(), actor::ActorControlState::kInactive);

  SetTaskState(ActorTaskState::kActing);
  AddControlledWebState(web_state->GetWeakPtr());
  EXPECT_EQ(helper->GetControlState(),
            actor::ActorControlState::kActorControlled);

  task_->Stop(ActorTaskStoppedReason::kTaskComplete);
  EXPECT_EQ(helper->GetControlState(), actor::ActorControlState::kInactive);
  EXPECT_TRUE(GetControlledWebStates().empty());

  // Destroying the stopped task must not reset a tab later reclaimed by
  // another task.
  helper->SetControlState(actor::ActorControlState::kActorControlled);
  task_.reset();
  EXPECT_EQ(helper->GetControlState(),
            actor::ActorControlState::kActorControlled);
}

// Test that adding a controlled `WebState` with `ActorTabHelper` sets control
// state to `kActorControlled` (including while in `kInit`), and destroying the
// task resets the state without removing the helper.
TEST_F(ActorTaskTest, ActorTabHelperControlState) {
  auto web_state = std::make_unique<web::FakeWebState>();
  ActorTabHelper::CreateForWebState(web_state.get());
  ActorTabHelper* helper = ActorTabHelper::FromWebState(web_state.get());
  ASSERT_NE(helper, nullptr);
  EXPECT_EQ(helper->GetControlState(), actor::ActorControlState::kInactive);

  ASSERT_EQ(task_->GetState(), ActorTaskState::kInit);
  AddControlledWebState(web_state->GetWeakPtr());
  EXPECT_EQ(helper->GetControlState(),
            actor::ActorControlState::kActorControlled);

  SetTaskState(ActorTaskState::kActing);
  EXPECT_EQ(helper->GetControlState(),
            actor::ActorControlState::kActorControlled);

  task_.reset();
  EXPECT_NE(ActorTabHelper::FromWebState(web_state.get()), nullptr);
  EXPECT_EQ(helper->GetControlState(), actor::ActorControlState::kInactive);
}

// Test that destroying a controlled `WebState` resets the control state on its
// `ActorTabHelper` before removal.
TEST_F(ActorTaskTest, WebStateDestroyedResetsActorTabHelperControlState) {
  auto web_state = std::make_unique<web::FakeWebState>();
  ActorTabHelper::CreateForWebState(web_state.get());
  ActorTabHelper* helper = ActorTabHelper::FromWebState(web_state.get());
  ASSERT_NE(helper, nullptr);

  SetTaskState(ActorTaskState::kActing);
  AddControlledWebState(web_state->GetWeakPtr());
  EXPECT_EQ(helper->GetControlState(),
            actor::ActorControlState::kActorControlled);

  task_->WebStateDestroyed(web_state.get());
  EXPECT_EQ(helper->GetControlState(), actor::ActorControlState::kInactive);
}

// Tests that removing a controlled `WebState` resets the control state on its
// `ActorTabHelper` and stops the task from controlling it, without affecting
// the other controlled `WebState`s nor the task state.
TEST_F(ActorTaskTest, RemoveControlledWebState) {
  auto removed_web_state = std::make_unique<web::FakeWebState>();
  ActorTabHelper::CreateForWebState(removed_web_state.get());
  ActorTabHelper* removed_helper =
      ActorTabHelper::FromWebState(removed_web_state.get());
  auto kept_web_state = std::make_unique<web::FakeWebState>();
  ActorTabHelper::CreateForWebState(kept_web_state.get());
  ActorTabHelper* kept_helper =
      ActorTabHelper::FromWebState(kept_web_state.get());

  SetTaskState(ActorTaskState::kActing);
  AddControlledWebState(removed_web_state->GetWeakPtr());
  AddControlledWebState(kept_web_state->GetWeakPtr());
  ASSERT_TRUE(task_->IsControllingWebState(removed_web_state.get()));

  RemoveControlledWebState(removed_web_state.get());

  EXPECT_FALSE(task_->IsControllingWebState(removed_web_state.get()));
  EXPECT_EQ(removed_helper->GetControlState(),
            actor::ActorControlState::kInactive);
  EXPECT_TRUE(task_->IsControllingWebState(kept_web_state.get()));
  EXPECT_EQ(kept_helper->GetControlState(),
            actor::ActorControlState::kActorControlled);
  EXPECT_EQ(task_->GetState(), ActorTaskState::kActing);
}

// Tests that the task asks to be stopped, with `kTabDetached`, only once its
// last controlled `WebState` is removed.
TEST_F(ActorTaskTest, RequestsStopWithoutControlledWebState) {
  auto first_web_state = std::make_unique<web::FakeWebState>();
  auto second_web_state = std::make_unique<web::FakeWebState>();
  AddControlledWebState(first_web_state->GetWeakPtr());
  AddControlledWebState(second_web_state->GetWeakPtr());

  RemoveControlledWebState(first_web_state.get());
  EXPECT_EQ(0, stop_request_count_);

  RemoveControlledWebState(second_web_state.get());
  EXPECT_EQ(1, stop_request_count_);
  EXPECT_EQ(ActorTaskStoppedReason::kTabDetached, requested_stop_reason_);

  web::FakeWebState third_web_state;
  AddControlledWebState(third_web_state.GetWeakPtr());
  RemoveControlledWebState(&third_web_state);
  EXPECT_EQ(1, stop_request_count_);
}

// Tests that a stopped task no longer controls its `WebState`s.
TEST_F(ActorTaskTest, StopReleasesControlledWebStates) {
  auto web_state = std::make_unique<web::FakeWebState>();
  AddControlledWebState(web_state->GetWeakPtr());
  ASSERT_TRUE(task_->IsControllingWebState(web_state.get()));

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);

  EXPECT_FALSE(task_->IsControllingWebState(web_state.get()));
  RemoveControlledWebState(web_state.get());
}

// Tests that removing a `WebState` the task does not control leaves the
// `WebState` and the controlled ones untouched.
TEST_F(ActorTaskTest, RemoveControlledWebState_NotControlled) {
  auto controlled_web_state = std::make_unique<web::FakeWebState>();
  auto other_web_state = std::make_unique<web::FakeWebState>();
  ActorTabHelper::CreateForWebState(other_web_state.get());
  ActorTabHelper* other_helper =
      ActorTabHelper::FromWebState(other_web_state.get());
  // Another task controls `other_web_state`.
  other_helper->SetControlState(actor::ActorControlState::kActorControlled);
  AddControlledWebState(controlled_web_state->GetWeakPtr());

  RemoveControlledWebState(other_web_state.get());
  RemoveControlledWebState(nullptr);

  EXPECT_EQ(other_helper->GetControlState(),
            actor::ActorControlState::kActorControlled);
  EXPECT_TRUE(task_->IsControllingWebState(controlled_web_state.get()));
}

TEST_F(ActorTaskTest, WindowIdAndInsertWebState) {
  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());

  // Create a regular browser and register it.
  auto browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(browser.get());
  ActorBrowserAgent::CreateForBrowser(browser.get());
  TabInsertionBrowserAgent::CreateForBrowser(browser.get());
  ActorBrowserAgent* agent = ActorBrowserAgent::FromBrowser(browser.get());
  int32_t window_id = agent->browser_id().id();

  // Test that we can validate the window ID.
  ToolDelegate* tool_delegate = &task_->engine();
  EXPECT_TRUE(tool_delegate->IsWindowIdValid(window_id));
  EXPECT_FALSE(tool_delegate->IsWindowIdValid(999));

  // Test that we can insert a WebState.
  EXPECT_EQ(0, browser->GetWebStateList()->count());
  web::NavigationManager::WebLoadParams load_params(GURL("chrome://newtab"));

  web::WebState* web_state = tool_delegate->InsertWebState(
      window_id, load_params, false /* in_background */);
  ASSERT_NE(nullptr, web_state);
  EXPECT_EQ(1, browser->GetWebStateList()->count());
  EXPECT_EQ(web_state, browser->GetWebStateList()->GetWebStateAt(0));

  // Test that inserting WebState with invalid window ID returns nullptr.
  EXPECT_EQ(nullptr, tool_delegate->InsertWebState(999, load_params,
                                                   false /* in_background */));

  // Test that inserting WebState when TabInsertionBrowserAgent is missing
  // returns nullptr.
  auto browser_no_agent = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(browser_no_agent.get());
  ActorBrowserAgent::CreateForBrowser(browser_no_agent.get());
  int32_t window_id_no_agent =
      ActorBrowserAgent::FromBrowser(browser_no_agent.get())->browser_id().id();
  EXPECT_EQ(nullptr,
            tool_delegate->InsertWebState(window_id_no_agent, load_params,
                                          false /* in_background */));
}

// Tests that InsertWebState places the new tab immediately next to the
// prompting tab (which is the first controlled WebState of the task).
TEST_F(ActorTaskTest, InsertWebState_AdjacentPlacement) {
  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(browser.get());
  ActorBrowserAgent::CreateForBrowser(browser.get());
  TabInsertionBrowserAgent::CreateForBrowser(browser.get());
  int32_t window_id =
      ActorBrowserAgent::FromBrowser(browser.get())->browser_id().id();

  ToolDelegate* tool_delegate = &task_->engine();

  // 1. Insert WebState A (controlled) at index 0.
  auto web_state_a = std::make_unique<web::FakeWebState>();
  web::WebState* a_ptr = web_state_a.get();
  browser->GetWebStateList()->InsertWebState(std::move(web_state_a));
  AddControlledWebState(a_ptr->GetWeakPtr());

  // 2. Insert WebState B (uncontrolled) at index 1.
  auto web_state_b = std::make_unique<web::FakeWebState>();
  web::WebState* b_ptr = web_state_b.get();
  browser->GetWebStateList()->InsertWebState(std::move(web_state_b));

  EXPECT_EQ(2, browser->GetWebStateList()->count());
  EXPECT_EQ(a_ptr, browser->GetWebStateList()->GetWebStateAt(0));
  EXPECT_EQ(b_ptr, browser->GetWebStateList()->GetWebStateAt(1));

  // 3. Insert WebState C via InsertWebState.
  web::NavigationManager::WebLoadParams load_params(GURL("chrome://newtab"));
  web::WebState* web_state_c = tool_delegate->InsertWebState(
      window_id, load_params, false /* in_background */);
  ASSERT_NE(nullptr, web_state_c);

  // The new tab C should be placed next to A (the prompting tab) at index 1.
  EXPECT_EQ(3, browser->GetWebStateList()->count());
  EXPECT_EQ(a_ptr, browser->GetWebStateList()->GetWebStateAt(0));
  EXPECT_EQ(web_state_c, browser->GetWebStateList()->GetWebStateAt(1));
  EXPECT_EQ(b_ptr, browser->GetWebStateList()->GetWebStateAt(2));
}

// Test that keep-alive on controlled `WebState`s follows the control state
// pushed to their `ActorTabHelper`: on while the task is in a controlling
// state, off otherwise, and cleared when the task stops or is destroyed.
TEST_F(ActorTaskTest, KeepRenderProcessAliveFollowsControlState) {
  auto web_state1 = std::make_unique<TestKeepAliveWebState>();
  auto web_state2 = std::make_unique<TestKeepAliveWebState>();
  ActorTabHelper::CreateForWebState(web_state1.get());
  ActorTabHelper::CreateForWebState(web_state2.get());

  EXPECT_FALSE(web_state1->keep_render_process_alive());
  EXPECT_FALSE(web_state2->keep_render_process_alive());

  // Add `web_state1` while the task is in `kInit`. `kInit` is a controlling
  // state, so keep-alive is immediately applied.
  AddControlledWebState(web_state1->GetWeakPtr());
  EXPECT_TRUE(web_state1->keep_render_process_alive());

  // Transition to `kActing`: keep-alive remains applied.
  SetTaskState(ActorTaskState::kActing);
  EXPECT_TRUE(web_state1->keep_render_process_alive());

  // Add `web_state2` while in `kActing`. It should immediately be keep-alive.
  AddControlledWebState(web_state2->GetWeakPtr());
  EXPECT_TRUE(web_state2->keep_render_process_alive());

  // `kReflecting` and `kWaitingOnUser` are controlling states, so keep-alive
  // persists across them.
  SetTaskState(ActorTaskState::kReflecting);
  EXPECT_TRUE(web_state1->keep_render_process_alive());
  EXPECT_TRUE(web_state2->keep_render_process_alive());

  SetTaskState(ActorTaskState::kWaitingOnUser);
  EXPECT_TRUE(web_state1->keep_render_process_alive());
  EXPECT_TRUE(web_state2->keep_render_process_alive());

  // Stopping the task resets the control state to `kInactive`, which clears
  // keep-alive.
  task_->Stop(ActorTaskStoppedReason::kTaskComplete);
  EXPECT_FALSE(web_state1->keep_render_process_alive());
  EXPECT_FALSE(web_state2->keep_render_process_alive());

  // Verify that destroying an active task also clears keep-alive.
  auto web_state3 = std::make_unique<TestKeepAliveWebState>();
  ActorTabHelper::CreateForWebState(web_state3.get());
  std::unique_ptr<ActorTask> scoped_task =
      CreateTask(ActorTaskId(42), "Scoped Task");
  scoped_task->Act({}, "update", base::DoNothing());
  scoped_task->AddControlledWebState(web_state3.get());
  EXPECT_TRUE(web_state3->keep_render_process_alive());

  scoped_task.reset();
  EXPECT_FALSE(web_state3->keep_render_process_alive());
}

// Fixture for tests exercising the backgrounding code paths. Enables
// `kEnableBackgroundContinuedProcessing`, which `ActorTaskTest` disables. Tests
// are skipped when backgrounding is unavailable in the current configuration
// (e.g. the `ios_enable_background_continued_processing` GN arg is false, or
// the OS is older than iOS 27), since `IsGeminiActorBackgroundingEnabled()` is
// then always false regardless of the runtime feature state.
class ActorTaskBackgroundingTest : public ActorTaskTest {
 protected:
  void SetUp() override {
    ActorTaskTest::SetUp();
    backgrounding_feature_list_.InitAndEnableFeature(
        kEnableBackgroundContinuedProcessing);
    if (!IsGeminiActorBackgroundingEnabled()) {
      GTEST_SKIP() << "Requires Gemini Actor backgrounding (iOS 27+ on "
                      "supported form factors); disabled behavior is covered "
                      "by ActorTaskTest.";
    }
  }

  base::test::ScopedFeatureList backgrounding_feature_list_;
};

// Tests that executing a tool increments background task progress and stopping
// completes it when backgrounding is available, and leaves the context
// untouched when unavailable.
TEST_F(ActorTaskTest, BackgroundTaskProgressIncrementsOnToolExecution) {
  base::test::ScopedFeatureList backgrounding_feature_list;
  backgrounding_feature_list.InitAndEnableFeature(
      kEnableBackgroundContinuedProcessing);

  TestBackgroundContinuedProcessingTaskContext* context =
      CreateBackgroundTaskContext();

  task_->background_worker()->SetContext(context);

  EXPECT_DOUBLE_EQ(context.fractionCompleted, 0.0);

  TriggerOnWillExecuteTool(ToolType::kClick,
                           web::WebStateID::FromSerializedValue(1));
  const bool backgrounding_enabled = IsGeminiActorBackgroundingEnabled();
  if (backgrounding_enabled) {
    EXPECT_GT(context.completedUnits, 0);
  } else {
    EXPECT_EQ(context.completedUnits, 0);
  }

  // Completing the task hits 100% and completes the context when enabled.
  task_->Stop(ActorTaskStoppedReason::kTaskComplete);
  if (backgrounding_enabled) {
    EXPECT_DOUBLE_EQ(context.fractionCompleted, 1.0);
    EXPECT_TRUE(context.completed);
  } else {
    EXPECT_DOUBLE_EQ(context.fractionCompleted, 0.0);
    EXPECT_FALSE(context.completed);
  }
}

// Test that stopping an ActorTask with `kStoppedByUser` finalizes the
// background task with success (100% progress).
TEST_F(ActorTaskBackgroundingTest, BackgroundTaskStoppedByUser) {
  TestBackgroundContinuedProcessingTaskContext* context =
      CreateBackgroundTaskContext();

  task_->background_worker()->SetContext(context);
  TriggerOnWillExecuteTool(ToolType::kClick,
                           web::WebStateID::FromSerializedValue(1));
  EXPECT_LT(context.fractionCompleted, 1.0);

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);

  EXPECT_DOUBLE_EQ(context.fractionCompleted, 1.0);
  EXPECT_TRUE(context.completed);
}

// Test that `Act()` updates the background task context subtitle and ignores
// empty or duplicate task updates.
TEST_F(ActorTaskBackgroundingTest, BackgroundTaskSubtitleUpdate) {
  TestBackgroundContinuedProcessingTaskContext* context =
      CreateBackgroundTaskContext();

  task_->background_worker()->SetContext(context);
  EXPECT_EQ(context.subtitleUpdateCount, 0);

  // Empty update should not send a subtitle update.
  task_->Act({}, "", base::DoNothing());
  EXPECT_EQ(context.subtitleUpdateCount, 0);

  // First non-empty update should update the subtitle.
  task_->Act({}, "Foo", base::DoNothing());
  EXPECT_NSEQ(context.subtitle, @"Foo");
  EXPECT_EQ(context.subtitleUpdateCount, 1);

  // Identical update should not send a duplicate subtitle update.
  task_->Act({}, "Foo", base::DoNothing());
  EXPECT_NSEQ(context.subtitle, @"Foo");
  EXPECT_EQ(context.subtitleUpdateCount, 1);

  // Empty update after a valid update should not clear the subtitle or send an
  // update.
  task_->Act({}, "", base::DoNothing());
  EXPECT_NSEQ(context.subtitle, @"Foo");
  EXPECT_EQ(context.subtitleUpdateCount, 1);

  // Identical update after an empty update should still be deduplicated.
  task_->Act({}, "Foo", base::DoNothing());
  EXPECT_NSEQ(context.subtitle, @"Foo");
  EXPECT_EQ(context.subtitleUpdateCount, 1);

  // Distinct non-empty update should update the subtitle.
  task_->Act({}, "Bar", base::DoNothing());
  EXPECT_NSEQ(context.subtitle, @"Bar");
  EXPECT_EQ(context.subtitleUpdateCount, 2);
}

// Tests that setting a background task context on the task's worker applies
// the latest cached non-empty task update when backgrounding is available, and
// leaves the context untouched when unavailable.
TEST_F(ActorTaskTest, BackgroundTaskContextUsesCachedTaskUpdateOnRegistration) {
  base::test::ScopedFeatureList backgrounding_feature_list;
  backgrounding_feature_list.InitAndEnableFeature(
      kEnableBackgroundContinuedProcessing);

  // Execute an action with a non-empty update, followed by one with an empty
  // update before the background task context is attached.
  task_->Act({}, "Foo", base::DoNothing());
  task_->Act({}, "", base::DoNothing());

  TestBackgroundContinuedProcessingTaskContext* context =
      CreateBackgroundTaskContext();

  task_->background_worker()->SetContext(context);
  if (IsGeminiActorBackgroundingEnabled()) {
    EXPECT_NSEQ(context.subtitle, @"Foo");
    EXPECT_EQ(context.subtitleUpdateCount, 1);
  } else {
    EXPECT_NSEQ(context.subtitle, @"");
    EXPECT_EQ(context.subtitleUpdateCount, 0);
  }
}

// Test that `background_worker()` is non-null and reflects the task's ID
// and title.
TEST_F(ActorTaskTest, BackgroundWorkerReflectsTask) {
  ActorTaskBackgroundWorker* worker = task_->background_worker();
  ASSERT_NE(nullptr, worker);
  EXPECT_EQ(task_->task_id(), worker->task_id());
  EXPECT_EQ(task_->title(), worker->title());
}

// Tests that when backgrounding is disabled (via
// `kEnableBackgroundContinuedProcessing`, which `ActorTaskTest` disables, or
// because it is unavailable in the current configuration), the task ignores
// background contexts and never sends heartbeat pings.
TEST_F(ActorTaskTest, BackgroundingInertWhenDisabled) {
  ASSERT_FALSE(IsGeminiActorBackgroundingEnabled());

  TestBackgroundContinuedProcessingTaskContext* context =
      CreateBackgroundTaskContext();
  task_->background_worker()->SetContext(context);

  auto web_state = std::make_unique<web::FakeWebState>();
  web::FakeWebFrame* main_frame = AttachMainWebFrame(web_state.get());
  ASSERT_TRUE(main_frame);
  AddControlledWebState(web_state->GetWeakPtr());

  task_->Act({}, "Should not update subtitle", base::DoNothing());
  TriggerOnWillExecuteTool(ToolType::kClick,
                           web::WebStateID::FromSerializedValue(1));

  task_environment_.FastForwardBy(base::Milliseconds(800));
  EXPECT_EQ(main_frame->GetJavaScriptCallHistory().size(), 0u);
  EXPECT_EQ(context.subtitleUpdateCount, 0);
  EXPECT_DOUBLE_EQ(context.fractionCompleted, 0.0);

  // The context was never attached, so stopping the task must not finalize it.
  task_->Stop(ActorTaskStoppedReason::kTaskComplete);
  EXPECT_FALSE(context.completed);
}

// Tests that, with all backgrounding flags enabled, subtitle updates and
// waiting-on-user completion update and finalize the background task when
// backgrounding is available, and subtitle updates, waiting on the user, and
// user-initiated stop leave the context untouched when unavailable.
TEST_F(ActorTaskTest, BackgroundTaskLifecycleFollowsAvailability) {
  base::test::ScopedFeatureList backgrounding_feature_list;
  backgrounding_feature_list.InitAndEnableFeature(
      kEnableBackgroundContinuedProcessing);

  TestBackgroundContinuedProcessingTaskContext* context =
      CreateBackgroundTaskContext();
  task_->background_worker()->SetContext(context);
  task_->Act({}, "Foo", base::DoNothing());

  const bool backgrounding_enabled = IsGeminiActorBackgroundingEnabled();
  if (backgrounding_enabled) {
    EXPECT_NSEQ(context.subtitle, @"Foo");
    EXPECT_EQ(context.subtitleUpdateCount, 1);
  } else {
    EXPECT_NSEQ(context.subtitle, @"");
    EXPECT_EQ(context.subtitleUpdateCount, 0);
  }

  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  task_->Interrupt(MakeConfirmation("Please confirm"), base::DoNothing());
  ASSERT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);

  if (backgrounding_enabled) {
    EXPECT_TRUE(context.completed);
    EXPECT_NSEQ(context.title, l10n_util::GetNSString(
                                   IDS_IOS_ACTOR_BACKGROUND_TASK_INPUT_NEEDED));
    EXPECT_NSEQ(context.subtitle, @"Test Task");
  } else {
    EXPECT_FALSE(context.completed);
    EXPECT_NSEQ(context.title, @"Test Task");
    EXPECT_NSEQ(context.subtitle, @"");
    task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
    EXPECT_FALSE(context.completed);
    EXPECT_DOUBLE_EQ(context.fractionCompleted, 0.0);
  }
}

// Test that stopping an ActorTask with `kShutdown` finalizes the background
// task with failure (does not reach 100%).
TEST_F(ActorTaskBackgroundingTest, BackgroundTaskStoppedWithShutdown) {
  TestBackgroundContinuedProcessingTaskContext* context =
      CreateBackgroundTaskContext();

  task_->background_worker()->SetContext(context);

  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);

  task_->Stop(ActorTaskStoppedReason::kShutdown);

  // The cancellation state change is posted.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.didChangeStateCalled; }));
  EXPECT_EQ(observer.newState, ActorTaskState::kCancelled);
  EXPECT_TRUE(context.completed);
  EXPECT_DOUBLE_EQ(context.fractionCompleted, 0.0);
}

// Tests that destroying `ActorTask` finalizes the background task when
// backgrounding is available and leaves the context untouched when unavailable.
TEST_F(ActorTaskTest, DestructorFinalizesBackgroundTask) {
  base::test::ScopedFeatureList backgrounding_feature_list;
  backgrounding_feature_list.InitAndEnableFeature(
      kEnableBackgroundContinuedProcessing);

  TestBackgroundContinuedProcessingTaskContext* context =
      CreateBackgroundTaskContext();

  std::unique_ptr<ActorTask> task = CreateTask(ActorTaskId(1));
  task->background_worker()->SetContext(context);
  EXPECT_FALSE(context.completed);

  task.reset();

  if (IsGeminiActorBackgroundingEnabled()) {
    EXPECT_TRUE(context.completed);
  } else {
    EXPECT_FALSE(context.completed);
  }
}

// Tests that awaiting user confirmation completes the background task
// successfully: updates the task state, displays the wait message as the title
// with the task name as subtitle, and leaves the progress bar unfilled.
TEST_F(ActorTaskBackgroundingTest, WaitingOnUserCompletesBackgroundTask) {
  task_->Act({}, "Act", base::DoNothing());
  TestBackgroundContinuedProcessingTaskContext* context =
      CreateBackgroundTaskContext();
  task_->background_worker()->SetContext(context);
  const double progress = context.fractionCompleted;
  ASSERT_NSEQ(context.subtitle, @"Act");

  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  task_->Interrupt(MakeConfirmation("Please confirm"), base::DoNothing());
  ASSERT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);

  EXPECT_TRUE(context.completed);
  EXPECT_DOUBLE_EQ(context.fractionCompleted, progress);
  EXPECT_NSEQ(context.title, l10n_util::GetNSString(
                                 IDS_IOS_ACTOR_BACKGROUND_TASK_INPUT_NEEDED));
  EXPECT_NSEQ(context.subtitle, @"Test Task");
}

// Tests that the task forwards actuation to the background worker, which sends
// a JavaScript heartbeat ping to the controlled WebState every 400ms when
// backgrounding is available and sends no pings when unavailable.
TEST_F(ActorTaskTest, HeartbeatPingsStartOnActAndRepeat) {
  base::test::ScopedFeatureList backgrounding_feature_list;
  backgrounding_feature_list.InitAndEnableFeature(
      kEnableBackgroundContinuedProcessing);

  auto web_state = std::make_unique<web::FakeWebState>();
  web::FakeWebFrame* main_frame = AttachMainWebFrame(web_state.get());
  ASSERT_TRUE(main_frame);

  // No pings before the WebState is controlled and the task starts acting.
  task_environment_.FastForwardBy(base::Milliseconds(800));
  EXPECT_EQ(main_frame->GetJavaScriptCallHistory().size(), 0u);

  AddControlledWebState(web_state->GetWeakPtr());
  task_->Act({}, "Starting actuation", base::DoNothing());
  EXPECT_EQ(main_frame->GetJavaScriptCallHistory().size(), 0u);

  // Fast forward 399ms; no ping yet.
  task_environment_.FastForwardBy(base::Milliseconds(399));
  EXPECT_EQ(main_frame->GetJavaScriptCallHistory().size(), 0u);

  const bool backgrounding_enabled = IsGeminiActorBackgroundingEnabled();

  // Fast forward 1ms (total 400ms); first ping executes when enabled.
  task_environment_.FastForwardBy(base::Milliseconds(1));
  if (backgrounding_enabled) {
    EXPECT_EQ(main_frame->GetJavaScriptCallHistory().size(), 1u);
    EXPECT_EQ(main_frame->GetLastJavaScriptCall(), u";");
  } else {
    EXPECT_EQ(main_frame->GetJavaScriptCallHistory().size(), 0u);
  }

  // Fast forward another 800ms (total 1200ms); two more pings execute when
  // enabled.
  task_environment_.FastForwardBy(base::Milliseconds(800));
  EXPECT_EQ(main_frame->GetJavaScriptCallHistory().size(),
            backgrounding_enabled ? 3u : 0u);
}

// Test that stopping the task forwards to the background worker, which
// stops sending heartbeat pings.
TEST_F(ActorTaskBackgroundingTest, HeartbeatPingsStopOnStop) {
  auto web_state = std::make_unique<web::FakeWebState>();
  web::FakeWebFrame* main_frame = AttachMainWebFrame(web_state.get());
  ASSERT_TRUE(main_frame);

  AddControlledWebState(web_state->GetWeakPtr());
  task_->Act({}, "Act", base::DoNothing());

  task_environment_.FastForwardBy(base::Milliseconds(400));
  EXPECT_EQ(main_frame->GetJavaScriptCallHistory().size(), 1u);

  task_->Stop(ActorTaskStoppedReason::kTaskComplete);

  // No further pings occur after stopping.
  task_environment_.FastForwardBy(base::Milliseconds(1200));
  EXPECT_EQ(main_frame->GetJavaScriptCallHistory().size(), 1u);
}

// Test that heartbeat pings reach every WebState controlled by the task.
TEST_F(ActorTaskBackgroundingTest, HeartbeatPingsReachAllControlledWebStates) {
  auto web_state1 = std::make_unique<web::FakeWebState>();
  web::FakeWebFrame* main_frame1 = AttachMainWebFrame(web_state1.get());
  ASSERT_TRUE(main_frame1);

  auto web_state2 = std::make_unique<web::FakeWebState>();
  web::FakeWebFrame* main_frame2 = AttachMainWebFrame(web_state2.get());
  ASSERT_TRUE(main_frame2);

  AddControlledWebState(web_state1->GetWeakPtr());
  AddControlledWebState(web_state2->GetWeakPtr());
  task_->Act({}, "Act across multiple WebStates", base::DoNothing());

  // Each interval, both frames receive a ping.
  task_environment_.FastForwardBy(base::Milliseconds(400));
  EXPECT_EQ(main_frame1->GetJavaScriptCallHistory().size(), 1u);
  EXPECT_EQ(main_frame2->GetJavaScriptCallHistory().size(), 1u);

  task_environment_.FastForwardBy(base::Milliseconds(400));
  EXPECT_EQ(main_frame1->GetJavaScriptCallHistory().size(), 2u);
  EXPECT_EQ(main_frame2->GetJavaScriptCallHistory().size(), 2u);
}

// Tests that no heartbeat pings are sent when the backgrounding feature
// parameter is disabled, even though `kEnableBackgroundContinuedProcessing` is
// enabled.
TEST_F(ActorTaskTest, HeartbeatPingsDisabledWhenFeatureParamDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kEnableBackgroundContinuedProcessing, {}},
       {kGeminiActor, {{kGeminiActorBackgroundingParam, "false"}}}},
      {});

  auto web_state = std::make_unique<web::FakeWebState>();
  web::FakeWebFrame* main_frame = AttachMainWebFrame(web_state.get());
  ASSERT_TRUE(main_frame);

  AddControlledWebState(web_state->GetWeakPtr());
  task_->Act({}, "Act with backgrounding disabled", base::DoNothing());

  task_environment_.FastForwardBy(base::Milliseconds(1200));
  EXPECT_EQ(main_frame->GetJavaScriptCallHistory().size(), 0u);
}

// Tests that AddControlledWebState attaches the policy decider to the WebState
// and cancels navigation requests when the policy decider blocks the request.
TEST_F(ActorTaskTest,
       AddControlledWebState_Attaches_PolicyDecider_And_Cancels) {
  const std::string mock_rules_json = R"json({
    "navigation_blocked": [
      {"from": "https://malicious.com", "to": "https://malicious.com"}
    ]
  })json";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  std::unique_ptr<ActorTask> task = CreateTask(ActorTaskId(1));

  auto web_state = std::make_unique<web::FakeWebState>();
  task->AddControlledWebState(web_state.get());

  // 1. Verify request phase allows the navigation.
  NSURLRequest* request = [NSURLRequest
      requestWithURL:[NSURL URLWithString:@"https://malicious.com"]];
  const web::WebStatePolicyDecider::RequestInfo request_info(
      ui::PageTransition::PAGE_TRANSITION_LINK,
      /*target_frame_is_main=*/true,
      /*target_frame_is_cross_origin=*/false,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/false,
      /*user_tapped_recently=*/false,
      /*source_frame_origin=*/std::nullopt);

  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;
  web_state->ShouldAllowRequest(request, request_info,
                                decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldAllowNavigation());
  EXPECT_EQ(task->GetState(), ActorTaskState::kInit);

  // 2. Verify response phase cancellation through the decider.
  NSURLResponse* response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://malicious.com"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  const web::WebStatePolicyDecider::ResponseInfo response_info(
      /*for_main_frame=*/true);

  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      response_future;
  web_state->ShouldAllowResponse(response, response_info,
                                 response_future.GetCallback());

  EXPECT_TRUE(response_future.Get().ShouldCancelNavigation());

  // 3. Stopping the task detaches the decider before the task is destroyed.
  task->Stop(ActorTaskStoppedReason::kStoppedByUser);
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      stopped_response_future;
  web_state->ShouldAllowResponse(response, response_info,
                                 stopped_response_future.GetCallback());
  EXPECT_TRUE(stopped_response_future.Get().ShouldAllowNavigation());

  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  "{}");
}

// Test that interrupting an acting task for user confirmation transitions
// state to kWaitingOnUser, invokes the intervention delegate, and preserves
// kActorControlled control state on controlled WebStates.
TEST_F(ActorTaskTest, InterruptWaitingUserConfirmationFromActing) {
  auto web_state = std::make_unique<web::FakeWebState>();
  ActorTabHelper::CreateForWebState(web_state.get());
  ActorTabHelper* helper = ActorTabHelper::FromWebState(web_state.get());
  ASSERT_NE(helper, nullptr);

  AddControlledWebState(web_state->GetWeakPtr());
  SetTaskState(ActorTaskState::kActing);
  EXPECT_EQ(helper->GetControlState(),
            actor::ActorControlState::kActorControlled);

  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);

  task_->Interrupt(MakeConfirmation("Please confirm purchase"),
                   base::DoNothing());

  EXPECT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);
  EXPECT_EQ(helper->GetControlState(),
            actor::ActorControlState::kActorControlled);
  EXPECT_TRUE(delegate.requestConfirmationCalled);
  EXPECT_NSEQ(delegate.confirmationMessage, @"Please confirm purchase");
  EXPECT_EQ(delegate.confirmationSuggestedResponse, nil);
}

// Test that interrupting a reflecting task for user confirmation transitions
// state to kWaitingOnUser and invokes the intervention delegate.
TEST_F(ActorTaskTest, InterruptWaitingUserConfirmationFromReflecting) {
  SetTaskState(ActorTaskState::kReflecting);

  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);

  task_->Interrupt(MakeConfirmation("Please review details"),
                   base::DoNothing());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));

  EXPECT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);
  EXPECT_TRUE(delegate.requestConfirmationCalled);
  EXPECT_NSEQ(delegate.confirmationMessage, @"Please review details");
  EXPECT_EQ(delegate.confirmationSuggestedResponse, nil);
}

// Tests that interrupting a task in non-executing states is rejected.
TEST_F(ActorTaskTest, InterruptRejectedWhenNotExecuting) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);

  SetTaskState(ActorTaskState::kPausedByActor);
  InterruptFuture paused_result;
  task_->Interrupt(MakeConfirmation("Ignored message"),
                   paused_result.GetCallback());
  ASSERT_FALSE(paused_result.Get().has_value());
  EXPECT_EQ(paused_result.Get().error(), InterventionError::kTaskRejected);
  FlushCurrentSequence();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kPausedByActor);
  EXPECT_FALSE(delegate.requestConfirmationCalled);

  SetTaskState(ActorTaskState::kCancelled);
  InterruptFuture cancelled_result;
  task_->Interrupt(MakeConfirmation("Ignored message"),
                   cancelled_result.GetCallback());
  ASSERT_FALSE(cancelled_result.Get().has_value());
  EXPECT_EQ(cancelled_result.Get().error(), InterventionError::kTaskRejected);
  FlushCurrentSequence();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kCancelled);
  EXPECT_FALSE(delegate.requestConfirmationCalled);
}

// Tests that answering a user confirmation interrupt transitions the task back
// to `kReflecting` and replies `kAnswered` with the answer.
TEST_F(ActorTaskTest, ResolveConfirmationResumesToReflecting) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);

  SetTaskState(ActorTaskState::kActing);
  ResponseFuture response;
  task_->Interrupt(MakeConfirmation("Please confirm"),
                   RecordStateOnResponse(response));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.hasPendingUserIntervention; }));
  EXPECT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);

  [delegate runConfirmationCompletionWithAnswer:@"Yes, confirm"];
  EXPECT_FALSE(response.IsReady());

  EXPECT_EQ(response.Get<0>(), ActorTaskState::kReflecting);
  ASSERT_TRUE(response.Get<1>().has_value());
  EXPECT_EQ(response.Get<1>().value().reply.response(),
            InterruptResponse::kAnswered);
  EXPECT_EQ(response.Get<1>().value().reply.answer(), "Yes, confirm");
}

// Tests that resolving an interrupt on a controlled tab transitions to
// `kReflecting` before starting the post-interrupt tab observation.
TEST_F(ActorTaskTest, ResolveInterruptTransitionsToReflectingBeforeObserving) {
  RecordingJournalObserver journal_observer(*journal_);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);

  web::FakeWebState web_state;
  AddControlledWebState(web_state.GetWeakPtr());

  SetTaskState(ActorTaskState::kActing);
  InterruptFuture response;
  task_->Interrupt(MakeConfirmation("Please confirm"), response.GetCallback());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.hasPendingUserIntervention; }));

  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
  ASSERT_TRUE(response.Get().has_value());
  ASSERT_NE(nullptr, response.Get().value().observation);

  std::optional<size_t> reflecting_index;
  std::optional<size_t> observation_begin_index;
  const auto& entries = journal_observer.entries();
  for (size_t i = 0; i < entries.size(); ++i) {
    if (entries[i]->event == "ActorTask::SetState" &&
        FindJournalDetail(*entries[i], "new_state") == "Reflecting") {
      reflecting_index = i;
    } else if (entries[i]->event == "RequestTabObservation" &&
               entries[i]->type == mojom::JournalEntryType::kBegin) {
      observation_begin_index = i;
    }
  }
  ASSERT_TRUE(reflecting_index.has_value());
  ASSERT_TRUE(observation_begin_index.has_value());
  EXPECT_LT(*reflecting_index, *observation_begin_index);
}

// Tests that stopping an interrupted task transitions it to `kCancelled`,
// replies `kTaskWentAway` to `on_response`, and ignores a later completion.
TEST_F(ActorTaskTest, StopWhileInterruptedIgnoresSubsequentCompletion) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);

  SetTaskState(ActorTaskState::kActing);
  InterruptFuture response;
  task_->Interrupt(MakeConfirmation("Please confirm"), response.GetCallback());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.hasPendingUserIntervention; }));
  EXPECT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  EXPECT_EQ(task_->GetState(), ActorTaskState::kCancelled);
  ASSERT_FALSE(response.Get().has_value());
  EXPECT_EQ(response.Get().error(), InterventionError::kTaskWentAway);

  // Invoke completion block after task was stopped.
  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
  FlushCurrentSequence();

  EXPECT_EQ(task_->GetState(), ActorTaskState::kCancelled);
}

// Tests that pausing an acting task cancels its actions, keeps the WebStates
// controlled and holds the reply until the user resumes, which replies
// `kTaskPaused` and transitions to `kReflecting`, and that the next `Act` runs.
TEST_F(ActorTaskTest, PauseWhileActingHoldsReplyUntilResume) {
  auto web_state = std::make_unique<web::FakeWebState>();
  ActorTabHelper::CreateForWebState(web_state.get());
  ActorTabHelper* helper = ActorTabHelper::FromWebState(web_state.get());
  AddControlledWebState(web_state->GetWeakPtr());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Act", future.GetCallback());
  ASSERT_EQ(ActorTaskState::kActing, task_->GetState());

  task_->Pause();
  EXPECT_EQ(ActorTaskState::kPausedByUser, task_->GetState());
  EXPECT_EQ(ActorControlState::kUserControlled, helper->GetControlState());

  // Drain the cancelled engine work: it must not reply.
  FlushCurrentSequence();
  EXPECT_FALSE(future.IsReady());

  task_->Resume();
  ASSERT_EQ(1u, future.Get().action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskPaused,
            future.Get().action_results[0].tool_result.code());
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
  EXPECT_EQ(ActorControlState::kActorControlled, helper->GetControlState());

  // The held reply carried the pause notice, so the next `Act` executes.
  std::vector<std::unique_ptr<ActorToolRequest>> next_actions;
  next_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> next_future;
  task_->Act(std::move(next_actions), "Next", next_future.GetCallback());
  EXPECT_EQ(ActorTaskState::kActing, task_->GetState());
  ASSERT_TRUE(next_future.Wait());
  for (const ActionResult& result : next_future.Get().action_results) {
    EXPECT_TRUE(result.tool_result.IsOk());
  }
}

// Tests that an `Act` received while paused is held without executing, and
// replied `kTaskPaused` once the user resumes.
TEST_F(ActorTaskTest, ActWhilePausedIsHeldUntilResume) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);
  task_->Pause();
  ASSERT_EQ(ActorTaskState::kPausedByUser, task_->GetState());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Held", future.GetCallback());
  FlushCurrentSequence();
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(observer.willExecuteToolCalled);
  EXPECT_EQ(ActorTaskState::kPausedByUser, task_->GetState());

  task_->Resume();
  ASSERT_EQ(1u, future.Get().action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskPaused,
            future.Get().action_results[0].tool_result.code());
  FlushCurrentSequence();
  EXPECT_FALSE(observer.willExecuteToolCalled);
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());

  task_->RemoveObserver(observer);
}

// Tests that after a pause and resume without a pending request, the next
// `Act` is replied `kTaskPaused` without executing, and the following one runs.
TEST_F(ActorTaskTest, ActAfterPauseAndResumeRepliesPausedOnce) {
  task_->Pause();
  task_->Resume();
  ASSERT_EQ(ActorTaskState::kReflecting, task_->GetState());

  std::vector<std::unique_ptr<ActorToolRequest>> first_actions;
  first_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> first_future;
  task_->Act(std::move(first_actions), "First", first_future.GetCallback());
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
  ASSERT_EQ(1u, first_future.Get().action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskPaused,
            first_future.Get().action_results[0].tool_result.code());

  std::vector<std::unique_ptr<ActorToolRequest>> second_actions;
  second_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> second_future;
  task_->Act(std::move(second_actions), "Second", second_future.GetCallback());
  EXPECT_EQ(ActorTaskState::kActing, task_->GetState());
  ASSERT_TRUE(second_future.Wait());
  for (const ActionResult& result : second_future.Get().action_results) {
    EXPECT_TRUE(result.tool_result.IsOk());
  }
}

// Tests that pausing while a confirmation is shown holds its reply, ignores a
// late confirmation, and replies `kPausedAndResumed` once the user resumes.
TEST_F(ActorTaskTest, PauseWhileConfirmingRepliesPausedAndResumedOnResume) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  SetTaskState(ActorTaskState::kActing);
  ResponseFuture response;
  task_->Interrupt(MakeConfirmation("Please confirm"),
                   RecordStateOnResponse(response));
  ASSERT_TRUE(delegate.hasPendingUserIntervention);

  task_->Pause();
  EXPECT_EQ(ActorTaskState::kPausedByUser, task_->GetState());

  // A confirmation answered after the pause is ignored.
  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
  FlushCurrentSequence();
  EXPECT_FALSE(response.IsReady());
  EXPECT_EQ(ActorTaskState::kPausedByUser, task_->GetState());

  task_->Resume();
  EXPECT_EQ(ActorTaskState::kReflecting, response.Get<0>());
  ASSERT_TRUE(response.Get<1>().has_value());
  EXPECT_EQ(InterruptResponse::kPausedAndResumed,
            response.Get<1>().value().reply.response());
}

// Tests that an `Interrupt` received while paused is held without prompting,
// and replied `kPausedAndResumed` once the user resumes, and that the next one
// prompts.
TEST_F(ActorTaskTest, InterruptWhilePausedIsHeldUntilResume) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  task_->Pause();

  InterruptFuture result;
  task_->Interrupt(MakeConfirmation("Please confirm"), result.GetCallback());
  FlushCurrentSequence();
  EXPECT_FALSE(result.IsReady());
  EXPECT_FALSE(delegate.requestConfirmationCalled);

  task_->Resume();
  ASSERT_TRUE(result.Get().has_value());
  EXPECT_EQ(InterruptResponse::kPausedAndResumed,
            result.Get().value().reply.response());
  EXPECT_FALSE(delegate.requestConfirmationCalled);

  // The held reply carried the pause notice, so the next `Interrupt` prompts.
  InterruptFuture next_result;
  task_->Interrupt(MakeConfirmation("Please confirm"),
                   next_result.GetCallback());
  EXPECT_TRUE(delegate.requestConfirmationCalled);
  EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());
}

// Tests that stopping a paused task replies `kTaskWentAway` to the held `Act`
// and ignores a later resume.
TEST_F(ActorTaskTest, StopWhilePausedRepliesTaskWentAway) {
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Act", future.GetCallback());
  task_->Pause();

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  ASSERT_EQ(1u, future.Get().action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            future.Get().action_results[0].tool_result.code());

  task_->Resume();
  FlushCurrentSequence();
  EXPECT_EQ(ActorTaskState::kCancelled, task_->GetState());
}

// Tests that pausing a task paused by the actor or stopped is a no-op.
TEST_F(ActorTaskTest, PauseIgnoredWhenNotPausable) {
  SetTaskState(ActorTaskState::kPausedByActor);
  task_->Pause();
  EXPECT_EQ(ActorTaskState::kPausedByActor, task_->GetState());

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  task_->Pause();
  EXPECT_EQ(ActorTaskState::kCancelled, task_->GetState());
}

// Tests that pausing a task paused by the user does not transition again.
TEST_F(ActorTaskTest, PauseWhilePausedByUserIsIgnored) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);
  task_->Pause();
  FlushCurrentSequence();
  ASSERT_TRUE(observer.didChangeStateCalled);
  observer.didChangeStateCalled = NO;

  task_->Pause();
  FlushCurrentSequence();
  EXPECT_FALSE(observer.didChangeStateCalled);
  EXPECT_EQ(ActorTaskState::kPausedByUser, task_->GetState());

  task_->RemoveObserver(observer);
}

// Tests that resuming a task that is not paused by the user is a no-op.
TEST_F(ActorTaskTest, ResumeIgnoredWhenNotPaused) {
  SetTaskState(ActorTaskState::kActing);
  task_->Resume();
  EXPECT_EQ(ActorTaskState::kActing, task_->GetState());
}

// Tests that pausing while the reply waits for a page to load cancels the
// wait, and that resuming replies `kTaskPaused` instead of the results of the
// completed actions.
TEST_F(ActorTaskTest, PauseDuringDeferredActCompletionHoldsReply) {
  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();
  web_state->SetLoading(true);
  AddControlledWebState(web_state->GetWeakPtr());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Act", future.GetCallback());
  // Let the engine complete, so that the reply waits for the page load.
  FlushCurrentSequence();
  ASSERT_FALSE(future.IsReady());

  task_->Pause();
  // Neither the page load nor the load timeout must reply.
  web_state->SetLoading(false);
  task_environment_.FastForwardBy(kPastPageLoadTimeout);
  EXPECT_FALSE(future.IsReady());

  task_->Resume();
  ASSERT_EQ(1u, future.Get().action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskPaused,
            future.Get().action_results[0].tool_result.code());
}

// Tests that after a pause and resume without a pending request, the next
// `Interrupt` is replied `kPausedAndResumed` without prompting, and the
// following one prompts.
TEST_F(ActorTaskTest, InterruptAfterPauseAndResumeRepliesPausedAndResumedOnce) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  task_->Pause();
  task_->Resume();
  ASSERT_EQ(ActorTaskState::kReflecting, task_->GetState());

  InterruptFuture first_result;
  task_->Interrupt(MakeConfirmation("Please confirm"),
                   first_result.GetCallback());
  ASSERT_TRUE(first_result.Get().has_value());
  EXPECT_EQ(InterruptResponse::kPausedAndResumed,
            first_result.Get().value().reply.response());
  EXPECT_FALSE(delegate.requestConfirmationCalled);

  task_->Interrupt(MakeConfirmation("Please confirm"), base::DoNothing());
  EXPECT_TRUE(delegate.requestConfirmationCalled);
  EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());
}

// Tests that stopping a paused task replies `kTaskWentAway` to the held
// `Interrupt`.
TEST_F(ActorTaskTest, StopWhilePausedRepliesTaskWentAwayToHeldInterrupt) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  task_->Pause();
  InterruptFuture result;
  task_->Interrupt(MakeConfirmation("Please confirm"), result.GetCallback());

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  ASSERT_FALSE(result.Get().has_value());
  EXPECT_EQ(InterventionError::kTaskWentAway, result.Get().error());
}

// Tests that interrupting for user confirmation without an intervention
// delegate is rejected and leaves the task running.
TEST_F(ActorTaskTest, InterruptWithoutDelegateIsRejected) {
  SetTaskState(ActorTaskState::kActing);

  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);

  InterruptFuture result;
  task_->Interrupt(MakeConfirmation("No delegate prompt"),
                   result.GetCallback());
  // The rejection is posted, never run from within `Interrupt()`.
  EXPECT_FALSE(result.IsReady());
  ASSERT_FALSE(result.Get().has_value());
  EXPECT_EQ(result.Get().error(), InterventionError::kTaskRejected);
  FlushCurrentSequence();

  EXPECT_EQ(task_->GetState(), ActorTaskState::kActing);
  EXPECT_FALSE(observer.didChangeStateCalled);
}

// Tests that interrupting for user confirmation with an empty message is
// rejected and leaves the task running.
TEST_F(ActorTaskTest, InterruptWithEmptyConfirmationMessageIsRejected) {
  SetTaskState(ActorTaskState::kActing);

  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);

  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);

  InterruptFuture result;
  task_->Interrupt(MakeConfirmation(""), result.GetCallback());
  ASSERT_FALSE(result.Get().has_value());
  EXPECT_EQ(result.Get().error(), InterventionError::kTaskRejected);
  FlushCurrentSequence();

  EXPECT_EQ(task_->GetState(), ActorTaskState::kActing);
  EXPECT_FALSE(observer.didChangeStateCalled);
  EXPECT_FALSE(delegate.requestConfirmationCalled);
}

// Tests that the confirmation suggested response is passed to the intervention
// delegate when set.
TEST_F(ActorTaskTest, InterruptPassesConfirmationSuggestedResponse) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  SetTaskState(ActorTaskState::kActing);

  task_->Interrupt(ConfirmationInterrupt{.message = "Confirm booking?",
                                         .suggested_response = "Yes, book it"},
                   base::DoNothing());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));

  EXPECT_NSEQ(delegate.confirmationMessage, @"Confirm booking?");
  EXPECT_NSEQ(delegate.confirmationSuggestedResponse, @"Yes, book it");
}

// Tests that interrupting an acting task for clarification transitions it to
// `kWaitingOnUser` and asks the question via the intervention delegate.
TEST_F(ActorTaskTest, InterruptWaitingUserClarificationFromActing) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  SetTaskState(ActorTaskState::kActing);

  task_->Interrupt(MakeClarification("Which size?"), base::DoNothing());

  EXPECT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);
  EXPECT_TRUE(delegate.hasPendingClarification);
  EXPECT_NSEQ(delegate.clarificationMessage, @"Which size?");
  EXPECT_FALSE(delegate.requestConfirmationCalled);
}

// Tests that answering a clarification transitions the task back to
// `kReflecting` and replies `kAnswered` with the answer.
TEST_F(ActorTaskTest, AnswerClarificationRepliesAnswerAndResumesToReflecting) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  SetTaskState(ActorTaskState::kActing);
  ResponseFuture response;
  task_->Interrupt(MakeClarification("Which size?"),
                   RecordStateOnResponse(response));
  ASSERT_TRUE(delegate.hasPendingClarification);

  [delegate runClarificationCompletionWithAnswer:@"Medium"];
  // The answer is posted, never handled from within the delegate's call.
  EXPECT_FALSE(response.IsReady());
  EXPECT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);

  EXPECT_EQ(response.Get<0>(), ActorTaskState::kReflecting);
  ASSERT_TRUE(response.Get<1>().has_value());
  EXPECT_EQ(response.Get<1>().value().reply.response(),
            InterruptResponse::kAnswered);
  EXPECT_EQ(response.Get<1>().value().reply.answer(), "Medium");
}

// Tests that a clarification with an empty message, or without an intervention
// delegate, is rejected and leaves the task running.
TEST_F(ActorTaskTest, InvalidClarificationIsRejected) {
  SetTaskState(ActorTaskState::kActing);
  InterruptFuture without_delegate;
  task_->Interrupt(MakeClarification("Which size?"),
                   without_delegate.GetCallback());
  ASSERT_FALSE(without_delegate.Get().has_value());
  EXPECT_EQ(without_delegate.Get().error(), InterventionError::kTaskRejected);

  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  InterruptFuture empty_message;
  task_->Interrupt(MakeClarification(""), empty_message.GetCallback());
  ASSERT_FALSE(empty_message.Get().has_value());
  EXPECT_EQ(empty_message.Get().error(), InterventionError::kTaskRejected);
  FlushCurrentSequence();

  EXPECT_EQ(task_->GetState(), ActorTaskState::kActing);
  EXPECT_FALSE(delegate.hasPendingClarification);
}

// Tests that a clarification failed by the intervention delegate replies its
// error once the task resumes to `kReflecting`.
TEST_F(ActorTaskTest, ClarificationDelegateErrorRepliesErrorAndResumes) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  SetTaskState(ActorTaskState::kActing);
  ResponseFuture response;
  task_->Interrupt(MakeClarification("Which size?"),
                   RecordStateOnResponse(response));
  ASSERT_TRUE(delegate.hasPendingClarification);

  [delegate failClarificationWithError:InterventionDelegateError::kUnsupported];
  // The error is posted, never handled from within the delegate's call.
  EXPECT_FALSE(response.IsReady());

  EXPECT_EQ(response.Get<0>(), ActorTaskState::kReflecting);
  ASSERT_FALSE(response.Get<1>().has_value());
  EXPECT_EQ(response.Get<1>().error(), InterventionError::kDelegateUnsupported);
}

// Tests that a confirmation failed by the intervention delegate replies its
// error once the task resumes to `kReflecting`.
TEST_F(ActorTaskTest, ConfirmationDelegateErrorRepliesErrorAndResumes) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  SetTaskState(ActorTaskState::kActing);
  ResponseFuture response;
  task_->Interrupt(MakeConfirmation("Please confirm"),
                   RecordStateOnResponse(response));
  ASSERT_TRUE(delegate.hasPendingUserIntervention);

  [delegate
      failUserInterventionWithError:InterventionDelegateError::kUnsupported];
  // The error is posted, never handled from within the delegate's call.
  EXPECT_FALSE(response.IsReady());

  EXPECT_EQ(response.Get<0>(), ActorTaskState::kReflecting);
  ASSERT_FALSE(response.Get<1>().has_value());
  EXPECT_EQ(response.Get<1>().error(), InterventionError::kDelegateUnsupported);
}

// Tests that pausing while a clarification is asked holds its reply, ignores a
// late answer, and replies `kPausedAndResumed` once the user resumes.
TEST_F(ActorTaskTest, PauseWhileClarifyingRepliesPausedAndResumedOnResume) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  SetTaskState(ActorTaskState::kActing);
  ResponseFuture response;
  task_->Interrupt(MakeClarification("Which size?"),
                   RecordStateOnResponse(response));
  ASSERT_TRUE(delegate.hasPendingClarification);

  task_->Pause();
  EXPECT_EQ(ActorTaskState::kPausedByUser, task_->GetState());

  // An answer given after the pause is ignored.
  [delegate runClarificationCompletionWithAnswer:@"Medium"];
  FlushCurrentSequence();
  EXPECT_FALSE(response.IsReady());
  EXPECT_EQ(ActorTaskState::kPausedByUser, task_->GetState());

  task_->Resume();
  EXPECT_EQ(ActorTaskState::kReflecting, response.Get<0>());
  ASSERT_TRUE(response.Get<1>().has_value());
  EXPECT_EQ(InterruptResponse::kPausedAndResumed,
            response.Get<1>().value().reply.response());
  EXPECT_TRUE(response.Get<1>().value().reply.answer().empty());
}

// Tests that stopping a task waiting on a clarification replies
// `kTaskWentAway` and ignores a later answer.
TEST_F(ActorTaskTest, StopWhileClarifyingIgnoresSubsequentAnswer) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  SetTaskState(ActorTaskState::kActing);
  InterruptFuture result;
  task_->Interrupt(MakeClarification("Which size?"), result.GetCallback());
  ASSERT_TRUE(delegate.hasPendingClarification);

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  ASSERT_FALSE(result.Get().has_value());
  EXPECT_EQ(InterventionError::kTaskWentAway, result.Get().error());

  [delegate runClarificationCompletionWithAnswer:@"Medium"];
  FlushCurrentSequence();
  EXPECT_EQ(ActorTaskState::kCancelled, task_->GetState());
}

// Tests that a clarification answered synchronously does not re-enter the
// task, and later resumes it and replies.
TEST_F(ActorTaskTest, InterruptWaitingUserClarificationSyncResolution) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  delegate.autoClarificationAnswer = @"Medium";
  ActorTask* task = task_.get();
  __block std::optional<ActorTaskState> state_after_completion;
  delegate.onClarificationCompleted = ^{
    state_after_completion = task->GetState();
  };
  task_->SetInterventionDelegate(delegate);

  SetTaskState(ActorTaskState::kActing);
  ResponseFuture response;
  task_->Interrupt(MakeClarification("Which size?"),
                   RecordStateOnResponse(response));

  EXPECT_EQ(response.Get<0>(), ActorTaskState::kReflecting);
  ASSERT_TRUE(response.Get<1>().has_value());
  EXPECT_EQ(response.Get<1>().value().reply.response(),
            InterruptResponse::kAnswered);
  EXPECT_EQ(response.Get<1>().value().reply.answer(), "Medium");
  EXPECT_EQ(state_after_completion, ActorTaskState::kWaitingOnUser);
}

// Tests that a confirmation answered synchronously does not re-enter the task,
// and later resumes it and replies.
TEST_F(ActorTaskTest, InterruptWaitingUserConfirmationSyncResolution) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  delegate.autoConfirmationAnswer = @"Yes";
  ActorTask* task = task_.get();
  __block std::optional<ActorTaskState> state_after_completion;
  delegate.onUserInterventionCompleted = ^{
    state_after_completion = task->GetState();
  };
  task_->SetInterventionDelegate(delegate);

  SetTaskState(ActorTaskState::kActing);
  ResponseFuture response;
  task_->Interrupt(MakeConfirmation("Please confirm"),
                   RecordStateOnResponse(response));

  EXPECT_EQ(response.Get<0>(), ActorTaskState::kReflecting);
  ASSERT_TRUE(response.Get<1>().has_value());
  EXPECT_EQ(response.Get<1>().value().reply.response(),
            InterruptResponse::kAnswered);
  EXPECT_EQ(response.Get<1>().value().reply.answer(), "Yes");
  EXPECT_EQ(state_after_completion, ActorTaskState::kWaitingOnUser);
}

// Tests that a takeover started and completed synchronously does not re-enter
// the task, and later transitions through `kPausedByActor` to `kReflecting`.
TEST_F(ActorTaskTest, TakeoverSyncResolution) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  delegate.autoCompleteTakeover = YES;
  ActorTask* task = task_.get();
  __block std::optional<ActorTaskState> state_after_start;
  delegate.onUserTakeoverStarted = ^{
    state_after_start = task->GetState();
  };
  __block std::optional<ActorTaskState> state_after_completion;
  delegate.onUserTakeoverCompleted = ^{
    state_after_completion = task->GetState();
  };

  SetTaskState(ActorTaskState::kActing);
  ResponseFuture response;
  task_->Interrupt(MakeTakeover("Enter payment details"),
                   RecordStateOnResponse(response));

  EXPECT_EQ(response.Get<0>(), ActorTaskState::kReflecting);
  ASSERT_TRUE(response.Get<1>().has_value());
  EXPECT_EQ(response.Get<1>().value().reply.response(),
            InterruptResponse::kTakeoverCompleted);
  EXPECT_EQ(state_after_start, ActorTaskState::kWaitingOnUser);
  EXPECT_EQ(state_after_completion, ActorTaskState::kWaitingOnUser);
  EXPECT_EQ(observer.oldState, ActorTaskState::kPausedByActor);
  EXPECT_EQ(observer.newState, ActorTaskState::kReflecting);
}

// Tests that a takeover interrupt waits in `kWaitingOnUser` with
// `kActorControlled`, transitions to `kPausedByActor` with `kUserControlled`
// (clearing cached page content and ignoring `Pause()`/`Resume()`) when
// started, and replies `kTakeoverCompleted` in `kReflecting` when completed.
TEST_F(ActorTaskTest, TakeoverPausesForUserAndResumesToReflecting) {
  web::FakeWebState web_state;
  ActorTabHelper* helper = AttachControlledWebStateWithHelper(web_state);
  helper->DidObserveContent(BuildAnnotatedPageContent(
      "doc-1", optimization_guide::proto::
                   ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS));
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  SetTaskState(ActorTaskState::kActing);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kActorControlled);

  ResponseFuture response;
  task_->Interrupt(MakeTakeover("Enter payment details"),
                   RecordStateOnResponse(response));
  EXPECT_TRUE(delegate.requestUserTakeoverCalled);
  EXPECT_NSEQ(delegate.userTakeoverMessage, @"Enter payment details");
  EXPECT_TRUE(delegate.hasPendingUserTakeoverStart);
  EXPECT_TRUE(delegate.hasPendingUserTakeover);
  EXPECT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kActorControlled);
  EXPECT_NE(nullptr, helper->GetLastObservedPageContent());
  // Drain to confirm no premature state change or reply before user action.
  FlushCurrentSequence();
  EXPECT_FALSE(response.IsReady());

  // Concurrent requests are rejected while waiting to start takeover.
  InterruptFuture waiting_interrupt;
  task_->Interrupt(MakeConfirmation("Ignored"),
                   waiting_interrupt.GetCallback());
  ASSERT_FALSE(waiting_interrupt.Get().has_value());
  EXPECT_EQ(waiting_interrupt.Get().error(), InterventionError::kTaskRejected);

  [delegate runUserTakeoverStarted];
  // Start is posted, never handled from within the delegate's call.
  EXPECT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return task_->GetState() == ActorTaskState::kPausedByActor; }));
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kUserControlled);
  EXPECT_EQ(nullptr, helper->GetLastObservedPageContent());
  EXPECT_FALSE(response.IsReady());

  // `Pause()`, `Resume()`, and concurrent requests are ignored/rejected during
  // active takeover.
  task_->Pause();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kPausedByActor);
  task_->Resume();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kPausedByActor);

  InterruptFuture concurrent_interrupt;
  task_->Interrupt(MakeConfirmation("Ignored"),
                   concurrent_interrupt.GetCallback());
  ASSERT_FALSE(concurrent_interrupt.Get().has_value());
  EXPECT_EQ(concurrent_interrupt.Get().error(),
            InterventionError::kTaskRejected);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Ignored", act_future.GetCallback());
  ASSERT_EQ(act_future.Get().action_results.size(), 1u);
  EXPECT_EQ(act_future.Get().action_results[0].tool_result.code(),
            mojom::ActionResultCode::kExecutionEngineExistingAction);

  ASSERT_TRUE(delegate.hasPendingUserTakeover);
  [delegate runUserTakeoverCompletion];
  // Completion is posted, never handled from within the delegate's call.
  EXPECT_FALSE(response.IsReady());
  EXPECT_EQ(response.Get<0>(), ActorTaskState::kReflecting);
  ASSERT_TRUE(response.Get<1>().has_value());
  EXPECT_EQ(response.Get<1>().value().reply.response(),
            InterruptResponse::kTakeoverCompleted);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kActorControlled);

  // Follow-up actions run normally after takeover completes.
  std::vector<std::unique_ptr<ActorToolRequest>> next_actions;
  next_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> next_future;
  task_->Act(std::move(next_actions), "Continue", next_future.GetCallback());
  ASSERT_EQ(1u, next_future.Get().action_results.size());
  EXPECT_TRUE(next_future.Get().action_results[0].tool_result.IsOk());
}

// Tests that completing a takeover directly from `kWaitingOnUser` without
// calling the start callback still resolves with `kTakeoverCompleted`, and a
// late start callback afterward is a no-op.
TEST_F(ActorTaskTest, TakeoverCompletedDirectlyFromWaitingOnUser) {
  web::FakeWebState web_state;
  ActorTabHelper* helper = AttachControlledWebStateWithHelper(web_state);
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  SetTaskState(ActorTaskState::kActing);

  ResponseFuture response;
  task_->Interrupt(MakeTakeover("Enter payment details"),
                   RecordStateOnResponse(response));
  ASSERT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);
  ASSERT_EQ(helper->GetControlState(), ActorControlState::kActorControlled);

  [delegate runUserTakeoverCompletion];
  EXPECT_EQ(response.Get<0>(), ActorTaskState::kReflecting);
  ASSERT_TRUE(response.Get<1>().has_value());
  EXPECT_EQ(response.Get<1>().value().reply.response(),
            InterruptResponse::kTakeoverCompleted);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kActorControlled);

  [delegate runUserTakeoverStarted];
  // Drain the dropped late start callback to confirm state stays `kReflecting`.
  FlushCurrentSequence();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kReflecting);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kActorControlled);
}

// Tests that a late start callback from a directly completed takeover is
// ignored if a subsequent wait is already in `kWaitingOnUser`.
TEST_F(ActorTaskTest, TakeoverStaleStartIgnoredDuringSubsequentWait) {
  web::FakeWebState web_state;
  ActorTabHelper* helper = AttachControlledWebStateWithHelper(web_state);
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  SetTaskState(ActorTaskState::kActing);

  ResponseFuture takeover_response;
  task_->Interrupt(MakeTakeover("Enter payment details"),
                   RecordStateOnResponse(takeover_response));
  [delegate runUserTakeoverCompletion];
  ASSERT_EQ(takeover_response.Get<0>(), ActorTaskState::kReflecting);

  ResponseFuture confirmation_response;
  task_->Interrupt(MakeConfirmation("Please confirm"),
                   RecordStateOnResponse(confirmation_response));
  ASSERT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);

  [delegate runUserTakeoverStarted];
  // Drain the dropped stale start callback to confirm the new wait stays
  // locked.
  FlushCurrentSequence();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kActorControlled);
}

// Tests that pausing a takeover while still in `kWaitingOnUser` transitions to
// `kPausedByUser`, drops late takeover callbacks, and replies
// `kPausedAndResumed` once resumed.
TEST_F(ActorTaskTest, PauseDuringTakeoverPromptResumesWithPausedAndResumed) {
  web::FakeWebState web_state;
  ActorTabHelper* helper = AttachControlledWebStateWithHelper(web_state);
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  SetTaskState(ActorTaskState::kActing);

  ResponseFuture response;
  task_->Interrupt(MakeTakeover("Enter payment details"),
                   RecordStateOnResponse(response));
  ASSERT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);
  ASSERT_EQ(helper->GetControlState(), ActorControlState::kActorControlled);

  task_->Pause();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kPausedByUser);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kUserControlled);

  [delegate runUserTakeoverStarted];
  [delegate runUserTakeoverCompletion];
  // Drain to confirm late callbacks from the aborted wait are dropped.
  FlushCurrentSequence();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kPausedByUser);
  EXPECT_FALSE(response.IsReady());

  task_->Resume();
  EXPECT_EQ(response.Get<0>(), ActorTaskState::kReflecting);
  ASSERT_TRUE(response.Get<1>().has_value());
  EXPECT_EQ(response.Get<1>().value().reply.response(),
            InterruptResponse::kPausedAndResumed);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kActorControlled);
}

// Tests that a takeover failed by the intervention delegate while still in
// `kWaitingOnUser` replies its error and returns to `kReflecting` without
// dropping `kActorControlled`.
TEST_F(ActorTaskTest, TakeoverDelegateErrorRepliesErrorAndResumes) {
  web::FakeWebState web_state;
  ActorTabHelper* helper = AttachControlledWebStateWithHelper(web_state);
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  SetTaskState(ActorTaskState::kActing);

  ResponseFuture response;
  task_->Interrupt(MakeTakeover("Enter payment details"),
                   RecordStateOnResponse(response));
  ASSERT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);
  ASSERT_EQ(helper->GetControlState(), ActorControlState::kActorControlled);
  ASSERT_TRUE(delegate.hasPendingUserTakeover);

  [delegate failUserTakeoverWithError:InterventionDelegateError::kUnsupported];
  EXPECT_FALSE(response.IsReady());
  EXPECT_EQ(response.Get<0>(), ActorTaskState::kReflecting);
  ASSERT_FALSE(response.Get<1>().has_value());
  EXPECT_EQ(response.Get<1>().error(), InterventionError::kDelegateUnsupported);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kActorControlled);

  // Follow-up actions run normally after delegate error recovery.
  std::vector<std::unique_ptr<ActorToolRequest>> next_actions;
  next_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> next_future;
  task_->Act(std::move(next_actions), "Continue", next_future.GetCallback());
  ASSERT_EQ(1u, next_future.Get().action_results.size());
  EXPECT_TRUE(next_future.Get().action_results[0].tool_result.IsOk());
}

// Tests that a takeover failed by the intervention delegate after entering
// `kPausedByActor` still replies its error and restores `kActorControlled`.
TEST_F(ActorTaskTest, TakeoverDelegateErrorAfterStartRestoresActorControl) {
  web::FakeWebState web_state;
  ActorTabHelper* helper = AttachControlledWebStateWithHelper(web_state);
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  SetTaskState(ActorTaskState::kActing);

  ResponseFuture response;
  task_->Interrupt(MakeTakeover("Enter payment details"),
                   RecordStateOnResponse(response));
  [delegate runUserTakeoverStarted];
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return task_->GetState() == ActorTaskState::kPausedByActor; }));
  ASSERT_EQ(helper->GetControlState(), ActorControlState::kUserControlled);

  [delegate failUserTakeoverWithError:InterventionDelegateError::kUnsupported];
  EXPECT_EQ(response.Get<0>(), ActorTaskState::kReflecting);
  ASSERT_FALSE(response.Get<1>().has_value());
  EXPECT_EQ(response.Get<1>().error(), InterventionError::kDelegateUnsupported);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kActorControlled);
}

// Tests that a takeover with an empty message, or without an intervention
// delegate, is rejected and leaves the task running.
TEST_F(ActorTaskTest, InvalidTakeoverIsRejected) {
  SetTaskState(ActorTaskState::kActing);
  InterruptFuture without_delegate;
  task_->Interrupt(MakeTakeover("Enter payment details"),
                   without_delegate.GetCallback());
  ASSERT_FALSE(without_delegate.Get().has_value());
  EXPECT_EQ(without_delegate.Get().error(), InterventionError::kTaskRejected);

  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  InterruptFuture empty_message;
  task_->Interrupt(MakeTakeover(""), empty_message.GetCallback());
  ASSERT_FALSE(empty_message.Get().has_value());
  EXPECT_EQ(empty_message.Get().error(), InterventionError::kTaskRejected);
  FlushCurrentSequence();

  EXPECT_EQ(task_->GetState(), ActorTaskState::kActing);
  EXPECT_FALSE(delegate.requestUserTakeoverCalled);
}

// Tests that stopping a task waiting on a takeover prompt replies
// `kTaskWentAway`, resets the control state to `kInactive`, and drops late
// takeover callbacks.
TEST_F(ActorTaskTest, StopDuringTakeoverPromptRepliesTaskWentAway) {
  web::FakeWebState web_state;
  ActorTabHelper* helper = AttachControlledWebStateWithHelper(web_state);
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  SetTaskState(ActorTaskState::kActing);

  InterruptFuture result;
  task_->Interrupt(MakeTakeover("Enter payment details"), result.GetCallback());
  ASSERT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  ASSERT_FALSE(result.Get().has_value());
  EXPECT_EQ(result.Get().error(), InterventionError::kTaskWentAway);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kInactive);

  [delegate runUserTakeoverStarted];
  [delegate runUserTakeoverCompletion];
  // Drain dropped late callbacks to verify the stopped task stays cancelled.
  FlushCurrentSequence();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kCancelled);
}

// Tests that stopping a task paused for user takeover replies `kTaskWentAway`,
// resets the control state to `kInactive`, and ignores a subsequent resume or
// late takeover completion.
TEST_F(ActorTaskTest, StopDuringTakeoverRepliesTaskWentAway) {
  web::FakeWebState web_state;
  ActorTabHelper* helper = AttachControlledWebStateWithHelper(web_state);
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  SetTaskState(ActorTaskState::kActing);

  InterruptFuture result;
  task_->Interrupt(MakeTakeover("Enter payment details"), result.GetCallback());
  [delegate runUserTakeoverStarted];
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return task_->GetState() == ActorTaskState::kPausedByActor; }));

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  ASSERT_FALSE(result.Get().has_value());
  EXPECT_EQ(result.Get().error(), InterventionError::kTaskWentAway);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kInactive);

  task_->Resume();
  [delegate runUserTakeoverCompletion];
  // Drain dropped late completion to verify the stopped task stays cancelled.
  FlushCurrentSequence();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kCancelled);
}

// Tests that after a user pause and resume without a pending request, a
// `TakeoverInterrupt` replies `kPausedAndResumed` once without prompting, and
// the next one prompts in `kWaitingOnUser`.
TEST_F(ActorTaskTest, TakeoverAfterPauseAndResumeRepliesPausedAndResumedOnce) {
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  task_->Pause();
  task_->Resume();
  ASSERT_EQ(task_->GetState(), ActorTaskState::kReflecting);

  InterruptFuture first_result;
  task_->Interrupt(MakeTakeover("Enter payment details"),
                   first_result.GetCallback());
  ASSERT_TRUE(first_result.Get().has_value());
  EXPECT_EQ(first_result.Get().value().reply.response(),
            InterruptResponse::kPausedAndResumed);
  EXPECT_FALSE(delegate.requestUserTakeoverCalled);

  InterruptFuture second_result;
  task_->Interrupt(MakeTakeover("Enter payment details"),
                   second_result.GetCallback());
  EXPECT_TRUE(delegate.requestUserTakeoverCalled);
  EXPECT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);
}

// Tests that a `TakeoverInterrupt` sent while `kPausedByUser` is held without
// prompting and replies `kPausedAndResumed` once `Resume()` runs.
TEST_F(ActorTaskTest, TakeoverWhilePausedIsHeldUntilResume) {
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  task_->Pause();
  ASSERT_EQ(task_->GetState(), ActorTaskState::kPausedByUser);

  InterruptFuture result;
  task_->Interrupt(MakeTakeover("Enter payment details"), result.GetCallback());
  FlushCurrentSequence();
  EXPECT_FALSE(delegate.requestUserTakeoverCalled);
  EXPECT_FALSE(result.IsReady());

  task_->Resume();
  ASSERT_TRUE(result.Get().has_value());
  EXPECT_EQ(result.Get().value().reply.response(),
            InterruptResponse::kPausedAndResumed);
  EXPECT_EQ(task_->GetState(), ActorTaskState::kReflecting);
  EXPECT_FALSE(delegate.requestUserTakeoverCalled);
}

// Test fixture for tool interrupts, driving a tool whose validation and
// execution are completed by hand.
class ActorTaskToolInterruptTest : public ActorTaskTest {
 protected:
  std::unique_ptr<ActorToolFactory> CreateToolFactory() override {
    return std::make_unique<ControllableActorToolFactory>(profile_.get(),
                                                          hooks_);
  }

  // Starts a single-action sequence replying to `callback`. Returns once the
  // tool is executing.
  void StartActionAndWaitForExecuting(
      PerformActionsCallback callback = base::DoNothing()) {
    std::vector<std::unique_ptr<ActorToolRequest>> actions;
    actions.push_back(MakeSuccessfulActorToolRequest());
    task_->Act(std::move(actions), "test update", std::move(callback));
    ASSERT_TRUE(base::test::RunUntil(
        [this]() { return !hooks_.validate_callback.is_null(); }));
    std::move(hooks_.validate_callback).Run(ToolExecutionResult::Ok());
    ASSERT_TRUE(base::test::RunUntil(
        [this]() { return !hooks_.execute_callback.is_null(); }));
    ASSERT_EQ(task_->GetState(), ActorTaskState::kActing);
  }

  // Starts an action, triggers a tool-owned user wait, and waits until the task
  // enters `kWaitingOnUser`.
  void StartActionAndWaitForToolInterrupt(
      PerformActionsCallback callback = base::DoNothing()) {
    ASSERT_NO_FATAL_FAILURE(
        StartActionAndWaitForExecuting(std::move(callback)));
    task_->engine().InterruptFromTool();
    ASSERT_TRUE(base::test::RunUntil([this]() {
      return task_->GetState() == ActorTaskState::kWaitingOnUser;
    }));
  }

  // Holds scoped browser and safety-list state for a two-action batch that
  // completes with a gating rejection while waiting on navigation confirmation.
  struct DeferredBlockedBatchContext {
    // `cleanup` must unregister `browser` before it is destroyed.
    std::optional<TestBrowser> browser;
    base::ScopedClosureRunner cleanup;
    FakeActorTaskInterventionDelegate* delegate = nil;
    base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  };

  // Starts a two-action batch whose first action succeeds and whose second is
  // blocked by navigation gating while the task is waiting on confirmation,
  // leaving the engine's completion deferred until the confirmation resolves.
  void SetUpDeferredBlockedBatchWaitingOnUser(
      web::WebState* controlled_web_state,
      base::test::TestFuture<PerformActionsResult>& act_future,
      DeferredBlockedBatchContext& context) {
    BrowserList* browser_list =
        BrowserListFactory::GetForProfile(profile_.get());
    TestBrowser& browser = context.browser.emplace(profile_.get());
    browser_list->AddBrowser(&browser);
    actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                    R"json({
      "navigation_blocked": [
        {"from": "https://malicious.com", "to": "https://malicious.com"}
      ]
    })json");
    context.cleanup.ReplaceClosure(base::BindOnce(
        [](BrowserList* list, TestBrowser* browser) {
          list->RemoveBrowser(browser);
          actor::SetSafetyListsForTesting(
              actor::SafetyListManager::GetInstance(), "{}");
        },
        base::Unretained(browser_list), base::Unretained(&browser)));

    context.delegate = [[FakeActorTaskInterventionDelegate alloc] init];
    task_->SetInterventionDelegate(context.delegate);

    auto blocked_web_state = std::make_unique<web::FakeWebState>();
    blocked_web_state->SetBrowserState(profile_.get());
    blocked_web_state->SetCurrentURL(GURL("https://malicious.com"));
    const int blocked_tab_id =
        blocked_web_state->GetUniqueIdentifier().identifier();
    browser.GetWebStateList()->InsertWebState(
        std::move(blocked_web_state),
        WebStateList::InsertionParams::AtIndex(0).Activate());
    task_->AddControlledWebState(controlled_web_state);

    optimization_guide::proto::Action blocked_action;
    blocked_action.mutable_activate_tab()->set_tab_id(blocked_tab_id);
    std::vector<std::unique_ptr<ActorToolRequest>> actions;
    actions.push_back(MakeSuccessfulActorToolRequest());
    actions.push_back(std::make_unique<ActorToolRequest>(blocked_action));
    task_->Act(std::move(actions), "Foo", act_future.GetCallback());
    ASSERT_TRUE(base::test::RunUntil(
        [this]() { return !hooks_.validate_callback.is_null(); }));
    std::move(hooks_.validate_callback).Run(ToolExecutionResult::Ok());
    ASSERT_TRUE(base::test::RunUntil(
        [this]() { return !hooks_.execute_callback.is_null(); }));

    // Delivers action #1's result to the tool controller, then to the engine,
    // which starts gating action #2 and posts the gating decision.
    std::move(hooks_.execute_callback).Run(ToolExecutionResult::Ok());
    RunAlreadyPostedTasks();
    RunAlreadyPostedTasks();
    ASSERT_TRUE(HasJournalEntryWithDetail(*journal_,
                                          "ExecutionEngine::StateChange",
                                          "current_state", "UiPostInvoke"));
    ASSERT_FALSE(act_future.IsReady());

    task_->RequestUserConfirmationForNavigation(
        url::Origin::Create(GURL("https://www.airline.com")),
        /*for_blocklisted_origin=*/true, context.decision_future.GetCallback());
    ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());
    ASSERT_TRUE(base::test::RunUntil([this]() {
      return HasJournalEntryWithDetail(
          *journal_, "ExecutionEngine::StateChange", "new_state", "Failed");
    }));
    ASSERT_FALSE(act_future.IsReady());
    ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());
  }

  ControllableToolHooks hooks_;
};

// Tests that a tool interrupt transitions the task to `kWaitingOnUser` without
// prompting.
TEST_F(ActorTaskToolInterruptTest,
       InterruptForToolWaitsOnUserWithoutPrompting) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  ASSERT_NO_FATAL_FAILURE(StartActionAndWaitForExecuting());

  task_->engine().InterruptFromTool();
  FlushCurrentSequence();

  EXPECT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);
  EXPECT_FALSE(delegate.requestConfirmationCalled);
}

// Tests that a tool interrupt leaves a task outside executing states unchanged.
TEST_F(ActorTaskToolInterruptTest, InterruptForToolIgnoredWhenNotExecuting) {
  ASSERT_NO_FATAL_FAILURE(StartActionAndWaitForExecuting());
  SetTaskState(ActorTaskState::kPausedByUser);

  task_->engine().InterruptFromTool();
  // Drain the sequence, since an ignored interrupt has no observable signal.
  FlushCurrentSequence();

  EXPECT_EQ(task_->GetState(), ActorTaskState::kPausedByUser);
}

// Tests that when a tool completes while waiting on navigation user
// confirmation in a multi-action batch, the posted navigation policy decision
// runs before the next action starts validating.
TEST_F(ActorTaskToolInterruptTest,
       NavigationConfirmationDeliversDecisionBeforeStartingNextAction) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Multi-action batch",
             act_future.GetCallback());

  // Drive action #1 into `Execute()`.
  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !hooks_.validate_callback.is_null(); }));
  std::move(hooks_.validate_callback).Run(ToolExecutionResult::Ok());
  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !hooks_.execute_callback.is_null(); }));

  // Enter `kWaitingOnUser` via navigation confirmation, mirroring
  // `OriginGatingChecker::OnNoVerdictAnswer()` posting the policy decision.
  std::vector<std::string> events;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://new-origin.com")),
      /*for_blocklisted_origin=*/true,
      base::BindLambdaForTesting([&](UserConfirmationDialogDecision decision) {
        EXPECT_EQ(UserConfirmationDialogDecision::kApprovedByUser, decision);
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindLambdaForTesting([&]() {
              EXPECT_TRUE(hooks_.validate_callback.is_null());
              EXPECT_EQ(ActorTaskState::kActing, task_->GetState());
              events.push_back("policy_decision_delivered");
            }));
      }));
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  // Complete action #1 while waiting on the user; completion is deferred.
  std::move(hooks_.execute_callback).Run(ToolExecutionResult::Ok());
  FlushCurrentSequence();
  EXPECT_TRUE(hooks_.validate_callback.is_null());

  // User approves: the posted policy decision runs before action #2 starts.
  [intervention_delegate runNavigationConfirmationCompletion:YES];
  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !hooks_.validate_callback.is_null(); }));
  events.push_back("action_2_started");

  EXPECT_EQ(events, (std::vector<std::string>{"policy_decision_delivered",
                                              "action_2_started"}));

  // Finish action #2 and verify both actions succeed.
  std::move(hooks_.validate_callback).Run(ToolExecutionResult::Ok());
  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return !hooks_.execute_callback.is_null(); }));
  std::move(hooks_.execute_callback).Run(ToolExecutionResult::Ok());

  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(2u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_TRUE(results[1].tool_result.IsOk());
}

// Tests that when navigation user confirmation is declined while a tool is
// invoking, the posted navigation policy decision runs before post-action tab
// observation begins.
TEST_F(ActorTaskToolInterruptTest,
       NavigationConfirmationDeclinedDeliversDecisionBeforeObserving) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);

  web::FakeWebState web_state;
  AddControlledWebState(web_state.GetWeakPtr());

  std::vector<std::string> events;
  ObservationStartObserver journal_observer(*journal_, events);

  base::test::TestFuture<PerformActionsResult> act_future;
  ASSERT_NO_FATAL_FAILURE(
      StartActionAndWaitForExecuting(act_future.GetCallback()));

  // Mirror `OriginGatingChecker::OnNoVerdictAnswer()` posting the policy
  // decision to WebKit.
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://new-origin.com")),
      /*for_blocklisted_origin=*/true,
      base::BindLambdaForTesting([&](UserConfirmationDialogDecision decision) {
        EXPECT_EQ(UserConfirmationDialogDecision::kDenied, decision);
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindLambdaForTesting([&]() {
              events.push_back("policy_decision_delivered");
            }));
      }));
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  [intervention_delegate runNavigationConfirmationCompletion:NO];

  const PerformActionsResult& result = act_future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTriggeredNavigationBlocked,
            result.action_results[0].tool_result.code());
  EXPECT_EQ(1u, result.page_contexts.size());
  EXPECT_EQ(events, (std::vector<std::string>{"policy_decision_delivered",
                                              "tab_observation_started"}));
}

// Tests that a blocked navigation while a tool waits on the user cancels the
// tool, exits `kWaitingOnUser`, and fails the act.
TEST_F(ActorTaskToolInterruptTest,
       NavigationBlockedWhileToolWaitsOnUserCancelsToolAndExitsWait) {
  base::test::TestFuture<PerformActionsResult> future;
  ASSERT_NO_FATAL_FAILURE(
      StartActionAndWaitForToolInterrupt(future.GetCallback()));

  BlockNavigation();

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTriggeredNavigationBlocked,
            results[0].tool_result.code());
  EXPECT_TRUE(hooks_.tool_destroyed);
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
}

// Tests that a tool finishing without releasing its user wait still exits
// `kWaitingOnUser` and completes the act.
TEST_F(ActorTaskToolInterruptTest,
       ToolCompletingWhileWaitingOnUserExitsWaitAndCompletesAct) {
  base::test::TestFuture<PerformActionsResult> future;
  ASSERT_NO_FATAL_FAILURE(
      StartActionAndWaitForToolInterrupt(future.GetCallback()));

  std::move(hooks_.execute_callback)
      .Run(ToolExecutionResult(mojom::ActionResultCode::kTabWentAway));

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTabWentAway,
            results[0].tool_result.code());
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
}

// Tests that pausing while a tool waits on the user cancels the tool, ignores a
// late uninterrupt from it, and holds the act's reply until the user resumes,
// which replies `kTaskPaused`.
TEST_F(ActorTaskToolInterruptTest,
       PauseWhileToolWaitsOnUserHoldsReplyUntilResume) {
  base::test::TestFuture<PerformActionsResult> future;
  ASSERT_NO_FATAL_FAILURE(
      StartActionAndWaitForToolInterrupt(future.GetCallback()));

  task_->Pause();
  EXPECT_EQ(ActorTaskState::kPausedByUser, task_->GetState());

  // The cancelled engine drops a late uninterrupt from the tool.
  task_->engine().UninterruptFromTool();
  FlushCurrentSequence();
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(ActorTaskState::kPausedByUser, task_->GetState());

  task_->Resume();
  ASSERT_EQ(1u, future.Get().action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskPaused,
            future.Get().action_results[0].tool_result.code());
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
}

// Tests that stopping while a tool waits on the user cancels the tool, replies
// `kTaskWentAway`, and ignores a late uninterrupt.
TEST_F(ActorTaskToolInterruptTest,
       StopWhileToolWaitsOnUserRepliesTaskWentAway) {
  base::test::TestFuture<PerformActionsResult> future;
  ASSERT_NO_FATAL_FAILURE(
      StartActionAndWaitForToolInterrupt(future.GetCallback()));

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  EXPECT_EQ(ActorTaskState::kCancelled, task_->GetState());

  // The cancelled engine drops a late uninterrupt from the tool.
  task_->engine().UninterruptFromTool();
  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            results[0].tool_result.code());
  // Drain the sequence: dropped late uninterrupt has no observable signal.
  FlushCurrentSequence();
  EXPECT_EQ(ActorTaskState::kCancelled, task_->GetState());
}

// Tests that a stray `UninterruptFromTool()` cannot exit a `kWaitingOnUser`
// wait owned by navigation confirmation.
TEST_F(ActorTaskToolInterruptTest,
       UninterruptFromToolDoesNotExitNavigationConfirmationWait) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);

  base::test::TestFuture<PerformActionsResult> act_future;
  ASSERT_NO_FATAL_FAILURE(
      StartActionAndWaitForExecuting(act_future.GetCallback()));

  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com")),
      /*for_blocklisted_origin=*/true, decision_future.GetCallback());
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  // Stray tool uninterrupt must leave the navigation confirmation wait intact.
  task_->engine().UninterruptFromTool();
  // Drain the sequence: dropped uninterrupt has no observable signal.
  FlushCurrentSequence();
  EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());
  EXPECT_FALSE(decision_future.IsReady());

  [delegate runNavigationConfirmationCompletion:YES];
  EXPECT_EQ(UserConfirmationDialogDecision::kApprovedByUser,
            decision_future.Get());
  EXPECT_EQ(ActorTaskState::kActing, task_->GetState());

  std::move(hooks_.execute_callback).Run(ToolExecutionResult::Ok());
  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
}

// Tests that stopping the task from the navigation confirmation decision
// callback drops the pending engine resume cleanly without crashing.
TEST_F(ActorTaskToolInterruptTest,
       NavigationConfirmationStopDuringResolutionDoesNotCrash) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);

  base::test::TestFuture<PerformActionsResult> act_future;
  ASSERT_NO_FATAL_FAILURE(
      StartActionAndWaitForExecuting(act_future.GetCallback()));

  bool decision_received = false;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com")),
      /*for_blocklisted_origin=*/true,
      base::BindLambdaForTesting([&](UserConfirmationDialogDecision decision) {
        EXPECT_EQ(UserConfirmationDialogDecision::kApprovedByUser, decision);
        decision_received = true;
        task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
      }));
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  [delegate runNavigationConfirmationCompletion:YES];
  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            results[0].tool_result.code());
  EXPECT_TRUE(decision_received);
  EXPECT_EQ(ActorTaskState::kCancelled, task_->GetState());
}

// Tests that resolving a navigation confirmation transitions out of
// `kWaitingOnUser` in the same posted turn that delivers the decision callback,
// leaving no gap where the task is `kActing` with an undelivered decision.
TEST_F(ActorTaskToolInterruptTest,
       NavigationConfirmationExitsWaitWhenDeliveringDecision) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);

  base::test::TestFuture<PerformActionsResult> act_future;
  ASSERT_NO_FATAL_FAILURE(
      StartActionAndWaitForExecuting(act_future.GetCallback()));

  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com")),
      /*for_blocklisted_origin=*/true, decision_future.GetCallback());
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  [delegate runNavigationConfirmationCompletion:YES];
  EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());
  EXPECT_FALSE(decision_future.IsReady());

  RunAlreadyPostedTasks();
  EXPECT_TRUE(decision_future.IsReady());
  EXPECT_EQ(UserConfirmationDialogDecision::kApprovedByUser,
            decision_future.Take());
  EXPECT_EQ(ActorTaskState::kActing, task_->GetState());

  std::move(hooks_.execute_callback).Run(ToolExecutionResult::Ok());
  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
}

// Tests that pausing after the delegate reports a navigation confirmation, but
// before the posted resolution runs, fails the decision closed.
TEST_F(ActorTaskToolInterruptTest,
       NavigationConfirmationPauseBeforePostedResolutionFailsClosed) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);

  base::test::TestFuture<PerformActionsResult> act_future;
  ASSERT_NO_FATAL_FAILURE(
      StartActionAndWaitForExecuting(act_future.GetCallback()));

  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com")),
      /*for_blocklisted_origin=*/true, decision_future.GetCallback());
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  [delegate runNavigationConfirmationCompletion:YES];
  task_->Pause();

  EXPECT_EQ(UserConfirmationDialogDecision::kDenied, decision_future.Get());
  EXPECT_EQ(ActorTaskState::kPausedByUser, task_->GetState());
}

// Test that interrupting a task which has not started acting yet (kInit)
// transitions it to kWaitingOnUser and invokes the intervention delegate.
TEST_F(ActorTaskTest, InterruptWaitingUserConfirmationFromInit) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);

  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);

  // The task yields on start: it is interrupted before any call to `Act()`.
  ASSERT_EQ(task_->GetState(), ActorTaskState::kInit);

  ResponseFuture response;
  task_->Interrupt(MakeConfirmation("Please confirm before starting"),
                   RecordStateOnResponse(response));
  EXPECT_TRUE(delegate.requestConfirmationCalled);
  // Deliver the posted state notification.
  FlushCurrentSequence();

  EXPECT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);
  EXPECT_EQ(observer.oldState, ActorTaskState::kInit);
  EXPECT_EQ(observer.newState, ActorTaskState::kWaitingOnUser);
  EXPECT_NSEQ(delegate.confirmationMessage, @"Please confirm before starting");
  EXPECT_EQ(delegate.confirmationSuggestedResponse, nil);
  ASSERT_TRUE(delegate.hasPendingUserIntervention);

  // Resolving resumes into kReflecting rather than back into kInit: a task
  // which yielded before acting still has to reflect before issuing its first
  // actions.
  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
  EXPECT_EQ(response.Get<0>(), ActorTaskState::kReflecting);

  // The task remains actionable after the yield.
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act({}, "First actions", future.GetCallback());
  EXPECT_TRUE(future.Wait());
  EXPECT_EQ(task_->GetState(), ActorTaskState::kReflecting);
}

// Tests that interrupting a task which is already waiting on the user is
// rejected and does not re-prompt the intervention delegate.
TEST_F(ActorTaskTest, InterruptRejectedWhenAlreadyWaitingOnUser) {
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);

  // Start from an executing state so this test isolates the "already waiting
  // on the user" guard.
  SetTaskState(ActorTaskState::kActing);
  InterruptFuture first;
  task_->Interrupt(MakeConfirmation("Please confirm the purchase"),
                   first.GetCallback());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));
  ASSERT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);

  [delegate resetRequestConfirmationCalled];
  InterruptFuture second;
  task_->Interrupt(MakeConfirmation("Second prompt"), second.GetCallback());
  ASSERT_FALSE(second.Get().has_value());
  EXPECT_EQ(second.Get().error(), InterventionError::kTaskRejected);
  FlushCurrentSequence();

  EXPECT_EQ(task_->GetState(), ActorTaskState::kWaitingOnUser);
  EXPECT_FALSE(delegate.requestConfirmationCalled);
  EXPECT_NSEQ(delegate.confirmationMessage, @"Please confirm the purchase");
  EXPECT_FALSE(first.IsReady());
}

// Test that notifications still pending when the task is destroyed are
// dropped.
TEST_F(ActorTaskTest, NotificationsDroppedWhenTaskDestroyed) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.didRegisterCalled; }));

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  task_.reset();
  FlushCurrentSequence();

  EXPECT_FALSE(observer.didChangeStateCalled);
}

// Test that an observer added after a notification is posted, but before it is
// delivered, does not receive it: its registration snapshot already reflects
// it.
TEST_F(ActorTaskTest, ObserverAddedAfterPostSkipsEarlierNotifications) {
  FakeActorTaskUpdatesObserver* early_observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(early_observer);
  FlushCurrentSequence();
  ASSERT_TRUE(early_observer.didRegisterCalled);

  SetTaskState(ActorTaskState::kActing);
  FakeActorTaskUpdatesObserver* late_observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(late_observer);
  FlushCurrentSequence();

  EXPECT_TRUE(early_observer.didChangeStateCalled);
  EXPECT_EQ(ActorTaskState::kActing, early_observer.newState);
  EXPECT_TRUE(late_observer.didRegisterCalled);
  EXPECT_EQ(ActorTaskState::kActing, late_observer.registeredState);
  EXPECT_FALSE(late_observer.didChangeStateCalled);
}

// Test that `didRegister` is delivered ahead of the notifications posted after
// `AddObserver`.
TEST_F(ActorTaskTest, DidRegisterPrecedesLaterNotifications) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);
  SetTaskState(ActorTaskState::kActing);
  FlushCurrentSequence();

  EXPECT_TRUE(observer.didRegisterCalled);
  EXPECT_FALSE(observer.didChangeStateBeforeRegister);
  EXPECT_TRUE(observer.didChangeStateCalled);
  EXPECT_EQ(ActorTaskState::kActing, observer.newState);
}

// Test that an observer removed before its posted registration runs is never
// registered nor notified.
TEST_F(ActorTaskTest, ObserverRemovedBeforeRegistrationIsNeverNotified) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);
  task_->RemoveObserver(observer);
  FlushCurrentSequence();
  EXPECT_FALSE(observer.didRegisterCalled);

  SetTaskState(ActorTaskState::kActing);
  FlushCurrentSequence();
  EXPECT_FALSE(observer.didChangeStateCalled);
}

// Test that a registration still pending when the task is destroyed is
// dropped, along with the notifications posted after `AddObserver`.
TEST_F(ActorTaskTest, PendingRegistrationDroppedWhenTaskDestroyed) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);
  SetTaskState(ActorTaskState::kActing);
  task_.reset();
  FlushCurrentSequence();

  EXPECT_FALSE(observer.didRegisterCalled);
  EXPECT_FALSE(observer.didChangeStateCalled);
}

// Test that an observer removing itself from `dealloc` while its registration
// is pending is deallocated right away, and its registration dropped.
TEST_F(ActorTaskTest, ObserverRemovedFromDeallocWhileRegistrationPending) {
  __weak DeallocRemovingActorTaskUpdatesObserver* weak_observer = nil;
  @autoreleasepool {
    DeallocRemovingActorTaskUpdatesObserver* observer =
        [[DeallocRemovingActorTaskUpdatesObserver alloc]
            initWithTask:task_.get()];
    weak_observer = observer;
    task_->AddObserver(observer);
  }
  EXPECT_EQ(nil, weak_observer);

  FlushCurrentSequence();
}

// Test that an observer removed after a notification is posted, but before it
// is delivered, does not receive it.
TEST_F(ActorTaskTest, ObserverRemovedBeforeDeliverySkipsNotification) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.didRegisterCalled; }));

  SetTaskState(ActorTaskState::kActing);
  task_->RemoveObserver(observer);
  FlushCurrentSequence();

  EXPECT_FALSE(observer.didChangeStateCalled);
}

// Test that an observer stopping the task from a notification does not
// re-enter the task method that posted the notification.
TEST_F(ActorTaskTest, StopFromObserverIsNotReentrant) {
  StateChangeBlockObserver* observer = [[StateChangeBlockObserver alloc] init];
  ActorTask* task = task_.get();
  observer.onStateChange = ^{
    task->Stop(ActorTaskStoppedReason::kStoppedByUser);
  };
  task_->AddObserver(observer);

  SetTaskState(ActorTaskState::kActing);
  EXPECT_EQ(ActorTaskState::kActing, task_->GetState());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return task_->GetState() == ActorTaskState::kCancelled; }));

  EXPECT_EQ(ActorTaskState::kCancelled, task_->GetState());
  task_->RemoveObserver(observer);
}

// Test that blocking a navigation at ShouldAllowResponse while a tool is still
// actively executing in ActorEngine fails the tool with
// kTriggeredNavigationBlocked.
TEST_F(ActorTaskTest,
       ShouldAllowResponse_BlocksActiveTool_WithTriggeredNavigationBlocked) {
  const std::string mock_rules_json = R"json({
    "navigation_blocked": [
      {"from": "https://safe.com", "to": "https://malicious.com"}
    ]
  })json";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());
  UrlLoadingNotifierBrowserAgent::CreateForBrowser(test_browser.get());
  UrlLoadingBrowserAgent::CreateForBrowser(test_browser.get());

  auto web_state = std::make_unique<web::FakeWebState>();
  web::FakeWebState* web_state_ptr = web_state.get();
  web_state->SetBrowserState(profile_.get());
  auto navigation_manager =
      std::make_unique<ResponseSimulatingNavigationManager>(web_state_ptr);
  ResponseSimulatingNavigationManager* navigation_manager_ptr =
      navigation_manager.get();
  web_state->SetNavigationManager(std::move(navigation_manager));
  web_state->SetCurrentURL(GURL("https://safe.com"));
  int tab_id = web_state->GetUniqueIdentifier().identifier();
  test_browser->GetWebStateList()->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  task_->AddControlledWebState(web_state_ptr);

  optimization_guide::proto::Action navigate_action;
  navigate_action.mutable_navigate()->set_url("https://malicious.com");
  navigate_action.mutable_navigate()->set_tab_id(tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(std::make_unique<ActorToolRequest>(navigate_action));

  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Executing tool when response is blocked",
             act_future.GetCallback());

  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTriggeredNavigationBlocked,
            results[0].tool_result.code());
  ASSERT_TRUE(navigation_manager_ptr->last_response_decision().has_value());
  EXPECT_TRUE(navigation_manager_ptr->last_response_decision()
                  ->ShouldCancelNavigation());
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  "{}");
}

// Test that blocking a navigation at ShouldAllowResponse while Act completion
// is deferred waiting for page load overwrites the action result with
// kTriggeredNavigationBlocked.
TEST_F(ActorTaskTest,
       ShouldAllowResponse_BlocksDeferredAct_WithTriggeredNavigationBlocked) {
  const std::string mock_rules_json = R"json({
    "navigation_blocked": [
      {"from": "https://malicious.com", "to": "https://malicious.com"}
    ]
  })json";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetLoading(true);
  task_->AddControlledWebState(web_state.get());

  // Untargeted request so the tool succeeds with kOk without requiring a
  // BrowserList lookup; completion is still deferred because the controlled
  // `web_state` is loading.
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());

  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Clicking link that triggers navigation",
             act_future.GetCallback());

  // Run pending tasks so the tool finishes with kOk and the reply waits for
  // `web_state`, which is still loading.
  FlushCurrentSequence();
  EXPECT_FALSE(act_future.IsReady());

  // Simulate the navigation being blocked at the ShouldAllowResponse stage.
  NSURLResponse* response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://malicious.com"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  const web::WebStatePolicyDecider::ResponseInfo response_info(
      /*for_main_frame=*/true);

  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      response_future;
  web_state->ShouldAllowResponse(response, response_info,
                                 response_future.GetCallback());
  EXPECT_TRUE(response_future.Get().ShouldCancelNavigation());

  // Simulate WKWebView stopping the load after the navigation is cancelled.
  web_state->SetLoading(false);

  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTriggeredNavigationBlocked,
            results[0].tool_result.code());
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  "{}");
}

// Tests that navigation gating registered before a pause still fails the act
// after the user resumes the task.
TEST_F(ActorTaskTest,
       ShouldAllowResponse_BlocksDeferredAct_AfterPauseAndResume) {
  const std::string mock_rules_json = R"json({
    "navigation_blocked": [
      {"from": "https://malicious.com", "to": "https://malicious.com"}
    ]
  })json";
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  mock_rules_json);

  auto web_state = std::make_unique<web::FakeWebState>();
  task_->AddControlledWebState(web_state.get());

  task_->Pause();
  task_->Resume();
  ASSERT_EQ(ActorTaskState::kReflecting, task_->GetState());

  // Consume the pause notice.
  std::vector<std::unique_ptr<ActorToolRequest>> paused_actions;
  paused_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> paused_future;
  task_->Act(std::move(paused_actions), "Paused", paused_future.GetCallback());
  ASSERT_EQ(1u, paused_future.Get().action_results.size());
  ASSERT_EQ(mojom::ActionResultCode::kTaskPaused,
            paused_future.Get().action_results[0].tool_result.code());

  web_state->SetLoading(true);
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Clicking link that triggers navigation",
             act_future.GetCallback());
  // Let the engine complete, so that the reply waits for the page load.
  FlushCurrentSequence();
  ASSERT_FALSE(act_future.IsReady());

  NSURLResponse* response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://malicious.com"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  const web::WebStatePolicyDecider::ResponseInfo response_info(
      /*for_main_frame=*/true);
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      response_future;
  web_state->ShouldAllowResponse(response, response_info,
                                 response_future.GetCallback());
  EXPECT_TRUE(response_future.Get().ShouldCancelNavigation());
  web_state->SetLoading(false);

  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTriggeredNavigationBlocked,
            results[0].tool_result.code());
  actor::SetSafetyListsForTesting(actor::SafetyListManager::GetInstance(),
                                  "{}");
}

// Tests that an `ActorTask` with `TaskSourceInfo::Client::kTtc` keeps the
// controlled `ActorTabHelper` in `ActorControlState::kInactive` during `Act()`.
TEST_F(ActorTaskTest, TtcTaskSourceKeepsTabHelperInactive) {
  std::unique_ptr<ActorTask> task =
      CreateTask(ActorTaskId(42), "TTC Task",
                 TaskSourceInfo(TaskSourceInfo::Client::kTtc));

  auto web_state = std::make_unique<web::FakeWebState>();
  ActorTabHelper::CreateForWebState(web_state.get());
  ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(web_state.get());
  ASSERT_TRUE(tab_helper);

  task->AddControlledWebState(web_state.get());
  EXPECT_EQ(ActorControlState::kInactive, tab_helper->GetControlState());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> act_future;
  task->Act(std::move(actions), "Acting for TTC", act_future.GetCallback());
  EXPECT_EQ(ActorControlState::kInactive, tab_helper->GetControlState());
  EXPECT_EQ(1u, act_future.Get().action_results.size());

  task->Stop(ActorTaskStoppedReason::kTaskComplete);
  EXPECT_EQ(ActorControlState::kInactive, tab_helper->GetControlState());
}

// Tests that `ConfirmNavigationToOrigin` invokes the registered callback
// synchronously and posts the decision reply asynchronously.
TEST_F(ActorTaskTest, ConfirmNavigationToOrigin_ForwardsRequestAndDecision) {
  bool callback_invoked = false;
  std::optional<url::Origin> received_origin;

  task_->SetNavigationConfirmationCallback(base::BindLambdaForTesting(
      [&](const url::Origin& origin,
          NavigationConfirmationDecisionCallback decision_callback) {
        callback_invoked = true;
        received_origin = origin;
        std::move(decision_callback).Run(true);
      }));

  const url::Origin target_origin =
      url::Origin::Create(GURL("https://www.airline.com"));
  base::test::TestFuture<bool> decision_future;
  task_->ConfirmNavigationToOrigin(target_origin,
                                   decision_future.GetCallback());

  // The outbound request runs synchronously, while the decision reply is posted
  // so it never re-enters the caller on the same stack frame
  EXPECT_TRUE(callback_invoked);
  EXPECT_FALSE(decision_future.IsReady());

  EXPECT_TRUE(decision_future.Get());
  ASSERT_TRUE(received_origin.has_value());
  EXPECT_EQ(target_origin, *received_origin);
}

// Tests that `ConfirmNavigationToOrigin` fails closed synchronously when
// `SetNavigationConfirmationCallback` is not called.
TEST_F(ActorTaskTest, ConfirmNavigationToOrigin_WithoutCallback_FailsClosed) {
  const url::Origin target_origin =
      url::Origin::Create(GURL("https://www.airline.com"));

  base::test::TestFuture<bool> no_callback_future;
  task_->ConfirmNavigationToOrigin(target_origin,
                                   no_callback_future.GetCallback());
  EXPECT_TRUE(no_callback_future.IsReady());
  EXPECT_FALSE(no_callback_future.Get());
}

// Tests that `ConfirmNavigationToOrigin` fails closed synchronously without
// invoking the callback when the task is stopped.
TEST_F(ActorTaskTest, ConfirmNavigationToOrigin_AfterStop_FailsClosed) {
  const url::Origin target_origin =
      url::Origin::Create(GURL("https://www.airline.com"));

  bool callback_invoked = false;
  task_->SetNavigationConfirmationCallback(base::BindLambdaForTesting(
      [&](const url::Origin& origin,
          NavigationConfirmationDecisionCallback decision_callback) {
        callback_invoked = true;
        std::move(decision_callback).Run(true);
      }));

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  base::test::TestFuture<bool> stopped_future;
  task_->ConfirmNavigationToOrigin(target_origin, stopped_future.GetCallback());

  EXPECT_TRUE(stopped_future.IsReady());
  EXPECT_FALSE(stopped_future.Get());
  EXPECT_FALSE(callback_invoked);
}

// Tests that `ConfirmNavigationToOrigin` fails closed when the task is stopped
// while the confirmation request is in flight, even if the external callback
// later resolves with `true`.
TEST_F(ActorTaskTest, ConfirmNavigationToOrigin_StopWhileInFlight_FailsClosed) {
  const url::Origin target_origin =
      url::Origin::Create(GURL("https://www.airline.com"));

  base::test::TestFuture<NavigationConfirmationDecisionCallback>
      in_flight_future;
  task_->SetNavigationConfirmationCallback(base::BindLambdaForTesting(
      [&](const url::Origin& origin,
          NavigationConfirmationDecisionCallback decision_callback) {
        in_flight_future.SetValue(std::move(decision_callback));
      }));

  base::test::TestFuture<bool> decision_future;
  task_->ConfirmNavigationToOrigin(target_origin,
                                   decision_future.GetCallback());

  // Wait until the outbound request has been delivered and is in flight.
  NavigationConfirmationDecisionCallback in_flight_callback =
      in_flight_future.Take();
  EXPECT_FALSE(decision_future.IsReady());

  // Stop the task while the confirmation request is still in flight, then
  // resolve the in-flight callback with `true`.
  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  std::move(in_flight_callback).Run(/*permission_granted=*/true);

  EXPECT_FALSE(decision_future.Get());
}

// Tests that `ConfirmNavigationToOrigin` fails closed when the callback is
// cleared via `SetNavigationConfirmationCallback({})` while a request is in
// flight, even if the previous callback later resolves with `true`.
TEST_F(ActorTaskTest,
       ConfirmNavigationToOrigin_ClearCallbackWhileInFlight_FailsClosed) {
  const url::Origin target_origin =
      url::Origin::Create(GURL("https://www.airline.com"));
  base::test::TestFuture<NavigationConfirmationDecisionCallback>
      in_flight_future;
  task_->SetNavigationConfirmationCallback(base::BindLambdaForTesting(
      [&](const url::Origin& origin,
          NavigationConfirmationDecisionCallback decision_callback) {
        in_flight_future.SetValue(std::move(decision_callback));
      }));

  base::test::TestFuture<bool> decision_future;
  task_->ConfirmNavigationToOrigin(target_origin,
                                   decision_future.GetCallback());

  NavigationConfirmationDecisionCallback in_flight_callback =
      in_flight_future.Take();
  EXPECT_FALSE(decision_future.IsReady());

  // Clear the callback while the confirmation request is in flight, then
  // resolve the in-flight callback with `true`.
  task_->SetNavigationConfirmationCallback({});
  std::move(in_flight_callback).Run(/*permission_granted=*/true);

  EXPECT_FALSE(decision_future.Get());
}

// Tests that `RequestUserConfirmationForNavigation` transitions the task from
// `kActing` to `kWaitingOnUser`, formats the origin for display, and resumes
// `kActing` with `true` when the user confirms.
TEST_F(ActorTaskTest,
       RequestUserConfirmationForNavigation_PromptsDelegateAndResumesActing) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);
  SetTaskState(ActorTaskState::kActing);

  const url::Origin target_origin =
      url::Origin::Create(GURL("https://www.airline.com:8443/path"));
  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(target_origin,
                                              /*for_blocklisted_origin=*/true,
                                              decision_future.GetCallback());

  EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  EXPECT_TRUE(intervention_delegate.requestNavigationConfirmationCalled);
  EXPECT_NSEQ(@"www.airline.com:8443",
              intervention_delegate.promptedNavigationDomain);

  EXPECT_TRUE(intervention_delegate.hasPendingNavigationConfirmation);
  EXPECT_FALSE(decision_future.IsReady());

  // Simulate the user tapping "Continue".
  [intervention_delegate runNavigationConfirmationCompletion:YES];

  EXPECT_EQ(UserConfirmationDialogDecision::kApprovedByUser,
            decision_future.Get());
  EXPECT_EQ(ActorTaskState::kActing, task_->GetState());
}

// Tests that `RequestUserConfirmationForNavigation` resolves the decision
// callback with `false` and fails the ongoing action with
// `kTriggeredNavigationBlocked` when the user declines ("Don't use this site").
TEST_F(ActorTaskTest,
       RequestUserConfirmationForNavigation_Declined_BlocksNavigation) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetLoading(true);
  task_->AddControlledWebState(web_state.get());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Clicking cross-origin link",
             act_future.GetCallback());

  // Let the tool finish into the page load wait while `web_state` is loading.
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_FALSE(act_future.IsReady());
  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com:8443/path")),
      /*for_blocklisted_origin=*/true, decision_future.GetCallback());

  EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());
  EXPECT_TRUE(intervention_delegate.requestNavigationConfirmationCalled);
  EXPECT_NSEQ(@"www.airline.com:8443",
              intervention_delegate.promptedNavigationDomain);

  // Simulate the user tapping "Don't use this site."
  [intervention_delegate runNavigationConfirmationCompletion:NO];
  EXPECT_EQ(UserConfirmationDialogDecision::kDenied, decision_future.Get());
  EXPECT_EQ(ActorTaskState::kActing, task_->GetState());
  // Simulate the cancelled navigation finishing loading.
  web_state->SetLoading(false);
  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTriggeredNavigationBlocked,
            results[0].tool_result.code());
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
}

// Tests that `RequestUserConfirmationForNavigation` fails closed immediately
// when no `intervention_delegate_` is set.
TEST_F(ActorTaskTest,
       RequestUserConfirmationForNavigation_WithoutDelegate_FailsClosed) {
  SetTaskState(ActorTaskState::kActing);

  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com")),
      /*for_blocklisted_origin=*/true, decision_future.GetCallback());

  EXPECT_TRUE(decision_future.IsReady());
  EXPECT_EQ(UserConfirmationDialogDecision::kDenied, decision_future.Get());
  EXPECT_EQ(ActorTaskState::kActing, task_->GetState());
}

// Tests that stopping the task while waiting on navigation user confirmation
// resolves the pending decision callback with `false`.
TEST_F(ActorTaskTest,
       RequestUserConfirmationForNavigation_StopWhileWaiting_FailsClosed) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);
  SetTaskState(ActorTaskState::kActing);

  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com")),
      /*for_blocklisted_origin=*/true, decision_future.GetCallback());
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());
  EXPECT_FALSE(decision_future.IsReady());

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);

  EXPECT_FALSE(decision_future.IsReady());
  EXPECT_EQ(UserConfirmationDialogDecision::kDenied, decision_future.Get());
}

// Tests that entering `kWaitingOnUser` during a deferred `Act()` pauses the
// page-load timeout timer, and that exiting back to `kActing` restarts it
// while a page is still loading.
TEST_F(ActorTaskTest,
       RequestUserConfirmationForNavigation_PausesAndRestartsPageLoadTimeout) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetLoading(true);
  task_->AddControlledWebState(web_state.get());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Clicking cross-origin link",
             act_future.GetCallback());

  // Let the engine complete into the page load wait while `web_state` is
  // loading.
  FlushCurrentSequence();
  ASSERT_FALSE(act_future.IsReady());
  ASSERT_EQ(ActorTaskState::kActing, task_->GetState());

  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com")),
      /*for_blocklisted_origin=*/true, decision_future.GetCallback());
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  // Advancing past the page-load timeout while waiting on the user must not
  // complete `Act()` or leave `kWaitingOnUser`.
  task_environment_.FastForwardBy(kPastPageLoadTimeout);
  EXPECT_FALSE(act_future.IsReady());
  EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  // User confirms: task returns to `kActing` and restarts the timeout timer.
  [intervention_delegate runNavigationConfirmationCompletion:YES];
  EXPECT_EQ(UserConfirmationDialogDecision::kApprovedByUser,
            decision_future.Get());
  EXPECT_EQ(ActorTaskState::kActing, task_->GetState());
  EXPECT_FALSE(act_future.IsReady());

  // Advancing past the timeout again now completes the deferred `Act()`.
  task_environment_.FastForwardBy(kPastPageLoadTimeout);
  ASSERT_EQ(1u, act_future.Get().action_results.size());
  EXPECT_TRUE(act_future.Get().action_results[0].tool_result.IsOk());
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
}

// Tests that if all observed pages finish loading while waiting on user
// confirmation, the deferred `Act()` stays pending until the user responds
// and finishes when exiting `kWaitingOnUser`.
TEST_F(
    ActorTaskTest,
    RequestUserConfirmationForNavigation_PageFinishesWhileWaiting_CompletesOnExit) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetLoading(true);
  task_->AddControlledWebState(web_state.get());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Clicking cross-origin link",
             act_future.GetCallback());

  FlushCurrentSequence();
  ASSERT_FALSE(act_future.IsReady());

  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com")),
      /*for_blocklisted_origin=*/true, decision_future.GetCallback());
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  // Page finishes loading while the user prompt is open; `Act()` must stay
  // deferred and the task must remain in `kWaitingOnUser`.
  web_state->SetLoading(false);
  FlushCurrentSequence();
  EXPECT_FALSE(act_future.IsReady());
  EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  // Once the user declines, exiting `kWaitingOnUser` finishes the deferred
  // `Act()` with `kTriggeredNavigationBlocked`.
  [intervention_delegate runNavigationConfirmationCompletion:NO];
  EXPECT_EQ(UserConfirmationDialogDecision::kDenied, decision_future.Get());
  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTriggeredNavigationBlocked,
            results[0].tool_result.code());
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
}

// Tests that when all observed pages finish loading while waiting on
// navigation user confirmation, the posted policy decision still runs before
// post-action tab observation begins.
TEST_F(
    ActorTaskTest,
    RequestUserConfirmationForNavigation_PageFinishesWhileWaiting_DeliversDecisionBeforeObserving) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);

  web::FakeWebState web_state;
  web_state.SetLoading(true);
  task_->AddControlledWebState(&web_state);

  std::vector<std::string> events;
  ObservationStartObserver journal_observer(*journal_, events);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Clicking cross-origin link",
             act_future.GetCallback());

  FlushCurrentSequence();
  ASSERT_FALSE(act_future.IsReady());

  // Mirror `OriginGatingChecker::OnNoVerdictAnswer()` posting the policy
  // decision to WebKit.
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com")),
      /*for_blocklisted_origin=*/true,
      base::BindLambdaForTesting([&](UserConfirmationDialogDecision decision) {
        EXPECT_EQ(UserConfirmationDialogDecision::kDenied, decision);
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindLambdaForTesting([&]() {
              events.push_back("policy_decision_delivered");
            }));
      }));
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  // Page finishes loading while waiting; `Act()` now has deferred results with
  // no remaining loads when the prompt resolves.
  web_state.SetLoading(false);
  FlushCurrentSequence();
  ASSERT_FALSE(act_future.IsReady());

  [intervention_delegate runNavigationConfirmationCompletion:NO];

  const PerformActionsResult& result = act_future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTriggeredNavigationBlocked,
            result.action_results[0].tool_result.code());
  EXPECT_EQ(1u, result.page_contexts.size());
  EXPECT_EQ(events, (std::vector<std::string>{"policy_decision_delivered",
                                              "tab_observation_started"}));
}

// Tests that when an observed page finishes loading after navigation user
// confirmation resolves, but before the posted policy decision runs, tab
// observation still waits until the policy decision has been delivered.
TEST_F(
    ActorTaskTest,
    RequestUserConfirmationForNavigation_PageFinishesDuringResume_DeliversDecisionBeforeObserving) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);

  web::FakeWebState web_state;
  web_state.SetLoading(true);
  task_->AddControlledWebState(&web_state);

  std::vector<std::string> events;
  ObservationStartObserver journal_observer(*journal_, events);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Clicking cross-origin link",
             act_future.GetCallback());

  FlushCurrentSequence();
  ASSERT_FALSE(act_future.IsReady());

  // Mirror `OriginGatingChecker::OnNoVerdictAnswer()` posting the policy
  // decision to WebKit, and simulate the page finishing loading before that
  // posted decision runs.
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com")),
      /*for_blocklisted_origin=*/true,
      base::BindLambdaForTesting([&](UserConfirmationDialogDecision decision) {
        EXPECT_EQ(UserConfirmationDialogDecision::kDenied, decision);
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindLambdaForTesting([&]() {
              events.push_back("policy_decision_delivered");
            }));
        web_state.SetLoading(false);
      }));
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  [intervention_delegate runNavigationConfirmationCompletion:NO];

  const PerformActionsResult& result = act_future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTriggeredNavigationBlocked,
            result.action_results[0].tool_result.code());
  EXPECT_EQ(1u, result.page_contexts.size());
  EXPECT_EQ(events, (std::vector<std::string>{"policy_decision_delivered",
                                              "tab_observation_started"}));
}

// Tests that pausing the task while waiting on navigation user confirmation
// fails the pending decision closed, ignores any late completion from the
// discarded prompt, and allows a subsequent `Act()` after resuming to request
// navigation confirmation again cleanly.
TEST_F(ActorTaskTest,
       RequestUserConfirmationForNavigation_PauseWhileWaiting_FailsClosed) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetLoading(true);
  task_->AddControlledWebState(web_state.get());

  std::vector<std::unique_ptr<ActorToolRequest>> first_actions;
  first_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> first_act_future;
  task_->Act(std::move(first_actions), "First navigation",
             first_act_future.GetCallback());
  FlushCurrentSequence();
  ASSERT_FALSE(first_act_future.IsReady());
  ASSERT_EQ(ActorTaskState::kActing, task_->GetState());

  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com")),
      /*for_blocklisted_origin=*/true, decision_future.GetCallback());
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());
  EXPECT_FALSE(decision_future.IsReady());

  task_->Pause();
  EXPECT_EQ(ActorTaskState::kPausedByUser, task_->GetState());
  EXPECT_FALSE(decision_future.IsReady());
  EXPECT_EQ(UserConfirmationDialogDecision::kDenied, decision_future.Get());
  EXPECT_FALSE(first_act_future.IsReady());

  // A late completion from the discarded prompt must be ignored rather than
  // crashing.
  [intervention_delegate runNavigationConfirmationCompletion:YES];
  FlushCurrentSequence();
  EXPECT_EQ(ActorTaskState::kPausedByUser, task_->GetState());

  // Resuming leaves `kPausedByUser` immediately, waits for the pending load to
  // finish, answers the paused `Act()` with `kTaskPaused`, and allows a
  // subsequent `Act()` to request navigation confirmation cleanly.
  task_->Resume();
  ASSERT_EQ(ActorTaskState::kReflecting, task_->GetState());
  web_state->SetLoading(false);
  ASSERT_EQ(1u, first_act_future.Get().action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskPaused,
            first_act_future.Get().action_results[0].tool_result.code());
  ASSERT_EQ(ActorTaskState::kReflecting, task_->GetState());

  web_state->SetLoading(true);
  std::vector<std::unique_ptr<ActorToolRequest>> second_actions;
  second_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> second_act_future;
  task_->Act(std::move(second_actions), "Second navigation",
             second_act_future.GetCallback());
  FlushCurrentSequence();
  ASSERT_FALSE(second_act_future.IsReady());
  ASSERT_EQ(ActorTaskState::kActing, task_->GetState());

  base::test::TestFuture<UserConfirmationDialogDecision> second_decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.hotel.com")),
      /*for_blocklisted_origin=*/true, second_decision_future.GetCallback());
  EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  [intervention_delegate runNavigationConfirmationCompletion:YES];
  EXPECT_EQ(UserConfirmationDialogDecision::kApprovedByUser,
            second_decision_future.Get());
  EXPECT_EQ(ActorTaskState::kActing, task_->GetState());

  web_state->SetLoading(false);
  ASSERT_EQ(1u, second_act_future.Get().action_results.size());
  EXPECT_TRUE(second_act_future.Get().action_results[0].tool_result.IsOk());
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
}

// Tests that a delegate error for navigation confirmation fails closed,
// resumes `kActing`, and marks the navigation blocked.
TEST_F(ActorTaskTest,
       RequestUserConfirmationForNavigation_DelegateError_FailsClosed) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetLoading(true);
  task_->AddControlledWebState(web_state.get());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Clicking cross-origin link",
             act_future.GetCallback());
  FlushCurrentSequence();
  ASSERT_FALSE(act_future.IsReady());

  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com")),
      /*for_blocklisted_origin=*/true, decision_future.GetCallback());
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  [intervention_delegate failNavigationConfirmationWithError:
                             InterventionDelegateError::kUnsupported];
  EXPECT_EQ(UserConfirmationDialogDecision::kDenied, decision_future.Get());
  EXPECT_EQ(ActorTaskState::kActing, task_->GetState());

  web_state->SetLoading(false);
  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTriggeredNavigationBlocked,
            results[0].tool_result.code());
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
}

// Tests that stopping the task while waiting on navigation user confirmation
// fails the pending decision closed, replies `kTaskWentAway` to the active
// `Act()`, and ignores any late delegate completion.
TEST_F(
    ActorTaskTest,
    RequestUserConfirmationForNavigation_StopWhileWaiting_FailsClosedAndRepliesTaskWentAway) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetLoading(true);
  task_->AddControlledWebState(web_state.get());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Navigating", act_future.GetCallback());
  // Let the engine complete into the deferred page-load wait.
  FlushCurrentSequence();
  ASSERT_FALSE(act_future.IsReady());

  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com")),
      /*for_blocklisted_origin=*/true, decision_future.GetCallback());
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  EXPECT_EQ(ActorTaskState::kCancelled, task_->GetState());
  EXPECT_FALSE(decision_future.IsReady());
  EXPECT_EQ(UserConfirmationDialogDecision::kDenied, decision_future.Get());

  // Late completion from the discarded prompt must be ignored.
  [intervention_delegate runNavigationConfirmationCompletion:YES];
  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(1u, results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            results[0].tool_result.code());
  // Drain the sequence: dropped late completion has no observable signal.
  FlushCurrentSequence();
  EXPECT_EQ(ActorTaskState::kCancelled, task_->GetState());
}

// Tests that an engine completion landing while the task waits on the user,
// here a pre-execution gating rejection of the next action during a navigation
// confirmation, is held until the wait ends and then waits for page loads that
// started during the wait.
TEST_F(ActorTaskToolInterruptTest,
       EngineCompletionWhileWaitingOnUserRepliesAfterWaitAndPageLoads) {
  auto navigating_web_state = std::make_unique<web::FakeWebState>();
  base::test::TestFuture<PerformActionsResult> act_future;
  DeferredBlockedBatchContext context;
  ASSERT_NO_FATAL_FAILURE(SetUpDeferredBlockedBatchWaitingOnUser(
      navigating_web_state.get(), act_future, context));

  // The approved navigation loads after the engine completed.
  navigating_web_state->SetLoading(true);
  [context.delegate runNavigationConfirmationCompletion:YES];
  EXPECT_EQ(UserConfirmationDialogDecision::kApprovedByUser,
            context.decision_future.Get());
  // Drain the sequence, since a premature reply would be posted.
  FlushCurrentSequence();
  EXPECT_FALSE(act_future.IsReady());

  navigating_web_state->SetLoading(false);
  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(2u, results.size());
  EXPECT_TRUE(results[0].tool_result.IsOk());
  EXPECT_EQ(mojom::ActionResultCode::kUrlBlocked,
            results[1].tool_result.code());
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
}

// Tests that destroying the task while waiting on navigation user confirmation
// drops the pending decision callback without running it (ios/web then cancels
// the navigation) and ignores a late completion.
TEST_F(
    ActorTaskTest,
    RequestUserConfirmationForNavigation_DestroyedWhileWaiting_DoesNotRunDecisionCallback) {
  FakeActorTaskInterventionDelegate* intervention_delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(intervention_delegate);
  SetTaskState(ActorTaskState::kActing);

  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com")),
      /*for_blocklisted_origin=*/true, decision_future.GetCallback());
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  task_.reset();
  EXPECT_FALSE(decision_future.IsReady());

  [intervention_delegate runNavigationConfirmationCompletion:YES];
  // Drain the sequence: dropped completion after destruction has no observable
  // signal.
  FlushCurrentSequence();
  EXPECT_FALSE(decision_future.IsReady());
}

// Tests that pausing during an act's tab observation cancels the observation
// and holds the reply until `Resume()`, which replies `kTaskPaused` instead of
// the results of the completed actions, with a fresh observation.
TEST_F(ActorTaskTest, PauseDuringActObservationHoldsReplyUntilResume) {
  std::unique_ptr<web::FakeWebState> fake_web_state = AttachHangingWebState();

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeFailingActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  ASSERT_NO_FATAL_FAILURE(
      StartActPendingObservation(future, std::move(actions)));

  task_->Pause();
  ASSERT_EQ(ActorTaskState::kPausedByUser, task_->GetState());
  EXPECT_FALSE(HasPendingObservation());
  EXPECT_FALSE(future.IsReady());

  // Advancing past the extraction timeout must not resolve the paused act.
  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  EXPECT_FALSE(future.IsReady());

  task_->Resume();
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
  EXPECT_TRUE(HasPendingObservation());
  EXPECT_FALSE(future.IsReady());

  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskPaused,
            result.action_results[0].tool_result.code());
  ASSERT_EQ(1u, result.page_contexts.size());
  ASSERT_NE(nullptr, result.page_contexts[0]);
  EXPECT_EQ(fake_web_state->GetUniqueIdentifier(),
            result.page_contexts[0]->tab_id);
}

// Tests that a navigation confirmation request arriving during a post-action
// tab observation fails closed instead of entering `kWaitingOnUser`.
TEST_F(ActorTaskTest,
       NavigationConfirmationDuringPostActionObservationFailsClosed) {
  std::unique_ptr<web::FakeWebState> fake_web_state = AttachHangingWebState();
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();

  base::test::TestFuture<PerformActionsResult> act_future;
  ASSERT_NO_FATAL_FAILURE(StartActPendingObservation(act_future));
  ASSERT_EQ(ActorTaskState::kReflecting, task_->GetState());

  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com")),
      /*for_blocklisted_origin=*/true, decision_future.GetCallback());
  EXPECT_TRUE(decision_future.IsReady());
  EXPECT_EQ(UserConfirmationDialogDecision::kDenied, decision_future.Get());
  EXPECT_FALSE(delegate.requestNavigationConfirmationCalled);
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());

  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  const PerformActionsResult& result = act_future.Get();
  EXPECT_TRUE(result.action_results.empty());
  EXPECT_EQ(1u, result.page_contexts.size());
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
}

// Tests that stopping during a post-action tab observation logs
// `PerformActionsFinished` once with `kTaskWentAway`.
TEST_F(ActorTaskTest,
       StopDuringPostActionObservationLogsPerformActionsFinishedOnce) {
  std::unique_ptr<web::FakeWebState> fake_web_state = AttachHangingWebState();
  RecordingJournalObserver observer(*journal_);

  base::test::TestFuture<PerformActionsResult> future;
  ASSERT_NO_FATAL_FAILURE(StartActPendingObservation(future));

  const base::TimeTicks stop_time = base::TimeTicks::Now();
  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  const PerformActionsResult& result = future.Get();
  EXPECT_EQ(stop_time, base::TimeTicks::Now());
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            result.action_results[0].tool_result.code());
  std::vector<const mojom::JournalEntry*> finished_entries =
      observer.EntriesNamed("PerformActionsFinished");
  ASSERT_EQ(1u, finished_entries.size());
  EXPECT_EQ(base::ToString(mojom::ActionResultCode::kTaskWentAway),
            FindJournalDetail(*finished_entries[0], "result_code"));
}

// Tests that pausing and resuming during a post-action tab observation logs
// `PerformActionsFinished` once with `kTaskPaused`.
TEST_F(
    ActorTaskTest,
    PauseAndResumeDuringPostActionObservationLogsPerformActionsFinishedOnce) {
  std::unique_ptr<web::FakeWebState> fake_web_state = AttachHangingWebState();
  RecordingJournalObserver observer(*journal_);

  base::test::TestFuture<PerformActionsResult> future;
  ASSERT_NO_FATAL_FAILURE(StartActPendingObservation(future));

  task_->Pause();
  ASSERT_EQ(ActorTaskState::kPausedByUser, task_->GetState());
  task_->Resume();
  ASSERT_EQ(ActorTaskState::kReflecting, task_->GetState());
  ASSERT_FALSE(future.IsReady());
  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());

  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskPaused,
            result.action_results[0].tool_result.code());
  std::vector<const mojom::JournalEntry*> finished_entries =
      observer.EntriesNamed("PerformActionsFinished");
  ASSERT_EQ(1u, finished_entries.size());
  EXPECT_EQ(base::ToString(mojom::ActionResultCode::kTaskPaused),
            FindJournalDetail(*finished_entries[0], "result_code"));
}

// Tests that pausing during an interrupt's tab observation cancels the
// observation and holds the reply until `Resume()`, which replies
// `kPausedAndResumed` with a fresh observation.
TEST_F(ActorTaskTest, PauseDuringInterruptObservationHoldsReplyUntilResume) {
  std::unique_ptr<web::FakeWebState> fake_web_state = AttachHangingWebState();
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();

  InterruptFuture future;
  ASSERT_NO_FATAL_FAILURE(
      StartConfirmedInterruptPendingObservation(delegate, future));
  ASSERT_EQ(ActorTaskState::kReflecting, task_->GetState());

  task_->Pause();
  ASSERT_EQ(ActorTaskState::kPausedByUser, task_->GetState());
  EXPECT_FALSE(HasPendingObservation());
  EXPECT_FALSE(future.IsReady());

  // Advancing past the extraction timeout must not resolve the paused
  // interrupt.
  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  EXPECT_FALSE(future.IsReady());

  task_->Resume();
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
  EXPECT_TRUE(HasPendingObservation());
  EXPECT_FALSE(future.IsReady());

  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  const InterventionResult<InterruptTaskResult>& result = future.Get();
  ASSERT_TRUE(result.has_value());
  const InterruptTaskResult& task_result = result.value();
  EXPECT_EQ(InterruptResponse::kPausedAndResumed, task_result.reply.response());
  ASSERT_NE(nullptr, task_result.observation);
  EXPECT_EQ(fake_web_state->GetUniqueIdentifier(),
            task_result.observation->tab_id);
}

// Tests that concurrent `Act()` and `Interrupt()` calls are rejected while a
// post-action tab observation is in flight.
TEST_F(ActorTaskTest, ConcurrentOperationsRejectedDuringObservation) {
  std::unique_ptr<web::FakeWebState> fake_web_state = AttachHangingWebState();
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();

  base::test::TestFuture<PerformActionsResult> first_future;
  ASSERT_NO_FATAL_FAILURE(StartActPendingObservation(first_future));

  base::test::TestFuture<PerformActionsResult> second_act_future;
  task_->Act({}, "Second", second_act_future.GetCallback());
  const PerformActionsResult& rejected_act = second_act_future.Get();
  ASSERT_EQ(1u, rejected_act.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kExecutionEngineExistingAction,
            rejected_act.action_results[0].tool_result.code());
  EXPECT_TRUE(rejected_act.page_contexts.empty());

  InterruptFuture interrupt_future;
  task_->Interrupt(MakeConfirmation("Confirm"), interrupt_future.GetCallback());
  ASSERT_FALSE(interrupt_future.Get().has_value());
  EXPECT_EQ(InterventionError::kTaskRejected, interrupt_future.Get().error());
  EXPECT_FALSE(delegate.requestConfirmationCalled);

  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  const PerformActionsResult& first_result = first_future.Get();
  EXPECT_TRUE(first_result.action_results.empty());
  EXPECT_EQ(1u, first_result.page_contexts.size());
}

// Tests that concurrent `Act()` and `Interrupt()` calls are rejected while a
// post-interrupt tab observation is in flight.
TEST_F(ActorTaskTest, ConcurrentOperationsRejectedDuringInterruptObservation) {
  std::unique_ptr<web::FakeWebState> fake_web_state = AttachHangingWebState();
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();

  InterruptFuture first_future;
  ASSERT_NO_FATAL_FAILURE(
      StartConfirmedInterruptPendingObservation(delegate, first_future));

  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act({}, "Act", act_future.GetCallback());
  const PerformActionsResult& rejected_act = act_future.Get();
  ASSERT_EQ(1u, rejected_act.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kExecutionEngineExistingAction,
            rejected_act.action_results[0].tool_result.code());
  EXPECT_TRUE(rejected_act.page_contexts.empty());

  InterruptFuture second_interrupt_future;
  task_->Interrupt(MakeConfirmation("Second"),
                   second_interrupt_future.GetCallback());
  ASSERT_FALSE(second_interrupt_future.Get().has_value());
  EXPECT_EQ(InterventionError::kTaskRejected,
            second_interrupt_future.Get().error());
  EXPECT_FALSE(first_future.IsReady());

  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  const InterventionResult<InterruptTaskResult>& first_result =
      first_future.Get();
  ASSERT_TRUE(first_result.has_value());
  EXPECT_EQ(InterruptResponse::kAnswered,
            first_result.value().reply.response());
  EXPECT_EQ("Yes", first_result.value().reply.answer());
  ASSERT_NE(nullptr, first_result.value().observation);
  EXPECT_EQ(fake_web_state->GetUniqueIdentifier(),
            first_result.value().observation->tab_id);
}

// Tests that a navigation blocked during an act's tab observation leaves the
// already reported action results unchanged.
TEST_F(ActorTaskTest, NavigationBlockedDuringActObservationKeepsResults) {
  std::unique_ptr<web::FakeWebState> fake_web_state = AttachHangingWebState();

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  ASSERT_NO_FATAL_FAILURE(
      StartActPendingObservation(future, std::move(actions)));

  BlockNavigation();

  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_TRUE(result.action_results[0].tool_result.IsOk());
  EXPECT_EQ(1u, result.page_contexts.size());
}

// Tests that the pause notice owed after a pause and resume replies the next
// `Act()` with `kTaskPaused` and an observation of the controlled tab, and that
// a navigation blocked during that observation keeps the notice.
TEST_F(ActorTaskTest, ActAfterPauseAndResumeRepliesPauseNoticeWithObservation) {
  std::unique_ptr<web::FakeWebState> fake_web_state = AttachHangingWebState();
  task_->Pause();
  task_->Resume();
  ASSERT_EQ(ActorTaskState::kReflecting, task_->GetState());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  ASSERT_NO_FATAL_FAILURE(
      StartActPendingObservation(future, std::move(actions)));

  BlockNavigation();

  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskPaused,
            result.action_results[0].tool_result.code());
  ASSERT_EQ(1u, result.page_contexts.size());
  ASSERT_NE(nullptr, result.page_contexts[0]);
  EXPECT_EQ(fake_web_state->GetUniqueIdentifier(),
            result.page_contexts[0]->tab_id);
}

// Tests that the pause notice owed after a pause and resume replies the next
// `Interrupt()` with `kPausedAndResumed` and an observation of the controlled
// tab, without prompting.
TEST_F(ActorTaskTest,
       InterruptAfterPauseAndResumeRepliesPauseNoticeWithObservation) {
  std::unique_ptr<web::FakeWebState> fake_web_state = AttachHangingWebState();
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  task_->Pause();
  task_->Resume();
  ASSERT_EQ(ActorTaskState::kReflecting, task_->GetState());

  InterruptFuture future;
  task_->Interrupt(MakeConfirmation("Confirm"), future.GetCallback());
  ASSERT_TRUE(HasPendingObservation());
  EXPECT_FALSE(delegate.requestConfirmationCalled);

  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  const InterventionResult<InterruptTaskResult>& result = future.Get();
  ASSERT_TRUE(result.has_value());
  const InterruptTaskResult& task_result = result.value();
  EXPECT_EQ(InterruptResponse::kPausedAndResumed, task_result.reply.response());
  ASSERT_NE(nullptr, task_result.observation);
  EXPECT_EQ(fake_web_state->GetUniqueIdentifier(),
            task_result.observation->tab_id);
}

// Tests that an `Act()` pause notice owed after `Pause()` and `Resume()` waits
// for a loading controlled WebState before observing and keeps `kTaskPaused` if
// a navigation is blocked during the load wait.
TEST_F(ActorTaskTest, ActPauseNoticeWhileLoadingDefersObservation) {
  web::FakeWebState web_state;
  AttachControlledWebStateWithHelper(web_state);
  task_->Pause();
  task_->Resume();
  ASSERT_EQ(ActorTaskState::kReflecting, task_->GetState());

  web_state.SetLoading(true);
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "After resume", act_future.GetCallback());
  EXPECT_FALSE(HasPendingObservation());
  // Drain immediate tasks without advancing `MOCK_TIME` past the load timeout.
  FlushCurrentSequence();
  ASSERT_FALSE(act_future.IsReady());

  BlockNavigation();
  web_state.SetLoading(false);

  PerformActionsResult result = act_future.Take();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskPaused,
            result.action_results[0].tool_result.code());
  EXPECT_EQ(1u, result.page_contexts.size());
}

// Tests that an `Interrupt()` pause notice owed after `Pause()` and `Resume()`
// waits for a loading controlled WebState before observing without prompting.
TEST_F(ActorTaskTest, InterruptPauseNoticeWhileLoadingDefersObservation) {
  web::FakeWebState web_state;
  AttachControlledWebStateWithHelper(web_state);
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  task_->Pause();
  task_->Resume();
  ASSERT_EQ(ActorTaskState::kReflecting, task_->GetState());

  web_state.SetLoading(true);
  InterruptFuture interrupt_future;
  task_->Interrupt(MakeConfirmation("Confirm"), interrupt_future.GetCallback());
  EXPECT_FALSE(delegate.requestConfirmationCalled);
  EXPECT_FALSE(HasPendingObservation());
  // Drain immediate tasks without advancing `MOCK_TIME` past the load timeout.
  FlushCurrentSequence();
  ASSERT_FALSE(interrupt_future.IsReady());

  web_state.SetLoading(false);

  const InterventionResult<InterruptTaskResult>& result =
      interrupt_future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(InterruptResponse::kPausedAndResumed,
            result.value().reply.response());
  ASSERT_NE(nullptr, result.value().observation);
  EXPECT_EQ(web_state.GetUniqueIdentifier(),
            result.value().observation->tab_id);
}

// Tests that `Resume()` transitions immediately to `kReflecting`, waits for a
// loading controlled WebState to finish before observing, and then replies
// `kTaskPaused` with the post-load observation.
TEST_F(ActorTaskTest,
       ResumeWhileLoadingTransitionsToReflectingAndDefersObservation) {
  web::FakeWebState web_state;
  web_state.SetCurrentURL(GURL("https://example.com/login"));
  ActorTabHelper* helper = AttachControlledWebStateWithHelper(web_state);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Pause();
  task_->Act(std::move(actions), "Held while paused", act_future.GetCallback());
  ASSERT_EQ(ActorTaskState::kPausedByUser, task_->GetState());

  // User starts a navigation while paused, then resumes before it completes.
  web_state.SetLoading(true);
  web_state.SetCurrentURL(GURL("https://example.com/redirect"));

  std::vector<std::string> observation_events;
  ObservationStartObserver observer(*journal_, observation_events);

  task_->Resume();
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());
  EXPECT_EQ(ActorControlState::kActorControlled, helper->GetControlState());
  EXPECT_FALSE(HasPendingObservation());
  // Drain to verify observation does not start while loading.
  FlushCurrentSequence();
  EXPECT_FALSE(act_future.IsReady());
  EXPECT_TRUE(observation_events.empty());

  const GURL final_url("https://example.com/dashboard");
  web_state.SetCurrentURL(final_url);
  web_state.SetLoading(false);

  PerformActionsResult result = act_future.Take();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskPaused,
            result.action_results[0].tool_result.code());
  EXPECT_EQ(1u, result.page_contexts.size());
  EXPECT_EQ(observation_events,
            std::vector<std::string>{"tab_observation_started"});
  EXPECT_EQ(observer.observed_urls(),
            std::vector<std::string>{final_url.spec()});
}

// Tests that completing a `TakeoverInterrupt` while a controlled WebState is
// still loading transitions to `kReflecting` and defers observation until the
// load finishes.
TEST_F(ActorTaskTest, TakeoverInterruptGiveBackWhileLoadingDefersObservation) {
  web::FakeWebState web_state;
  web_state.SetCurrentURL(GURL("https://example.com/login"));
  ActorTabHelper* helper = AttachControlledWebStateWithHelper(web_state);
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  SetTaskState(ActorTaskState::kActing);

  ResponseFuture response;
  task_->Interrupt(MakeTakeover("Sign in"), RecordStateOnResponse(response));
  [delegate runUserTakeoverStarted];
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return task_->GetState() == ActorTaskState::kPausedByActor; }));

  web_state.SetLoading(true);
  std::vector<std::string> observation_events;
  ObservationStartObserver observer(*journal_, observation_events);

  [delegate runUserTakeoverCompletion];
  // Drain immediate tasks without advancing `MOCK_TIME` past the load timeout.
  FlushCurrentSequence();
  ASSERT_EQ(task_->GetState(), ActorTaskState::kReflecting);
  EXPECT_EQ(ActorControlState::kActorControlled, helper->GetControlState());
  EXPECT_FALSE(HasPendingObservation());
  EXPECT_FALSE(response.IsReady());
  EXPECT_TRUE(observation_events.empty());

  const GURL final_url("https://example.com/account");
  web_state.SetCurrentURL(final_url);
  web_state.SetLoading(false);

  EXPECT_EQ(response.Get<0>(), ActorTaskState::kReflecting);
  ASSERT_TRUE(response.Get<1>().has_value());
  EXPECT_EQ(response.Get<1>().value().reply.response(),
            InterruptResponse::kTakeoverCompleted);
  ASSERT_NE(nullptr, response.Get<1>().value().observation);
  EXPECT_EQ(observer.observed_urls(),
            std::vector<std::string>{final_url.spec()});
}

// Tests that `ActorTask::Stop()` clears cached `AnnotatedPageContent` on all
// live controlled tabs without affecting uncontrolled tabs.
TEST_F(ActorTaskTest, StopClearsObservedPageContentOnControlledWebStates) {
  web::FakeWebState first_web_state;
  web::FakeWebState second_web_state;
  web::FakeWebState uncontrolled_web_state;
  ActorTabHelper::CreateForWebState(&first_web_state);
  ActorTabHelper::CreateForWebState(&second_web_state);
  ActorTabHelper::CreateForWebState(&uncontrolled_web_state);

  ActorTabHelper* first_helper = ActorTabHelper::FromWebState(&first_web_state);
  ActorTabHelper* second_helper =
      ActorTabHelper::FromWebState(&second_web_state);
  ActorTabHelper* uncontrolled_helper =
      ActorTabHelper::FromWebState(&uncontrolled_web_state);
  first_helper->DidObserveContent(BuildAnnotatedPageContent(
      "doc-1", optimization_guide::proto::
                   ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS));
  second_helper->DidObserveContent(BuildAnnotatedPageContent(
      "doc-2", optimization_guide::proto::
                   ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS));
  uncontrolled_helper->DidObserveContent(BuildAnnotatedPageContent(
      "doc-uncontrolled", optimization_guide::proto::
                              ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS));

  task_->AddControlledWebState(&first_web_state);
  task_->AddControlledWebState(&second_web_state);
  ASSERT_NE(nullptr, first_helper->GetLastObservedPageContent());
  ASSERT_NE(nullptr, second_helper->GetLastObservedPageContent());

  task_->Stop(ActorTaskStoppedReason::kTaskComplete);

  EXPECT_EQ(nullptr, first_helper->GetLastObservedPageContent());
  EXPECT_EQ(nullptr, second_helper->GetLastObservedPageContent());
  ASSERT_NE(nullptr, uncontrolled_helper->GetLastObservedPageContent());
  EXPECT_EQ("doc-uncontrolled",
            uncontrolled_helper->GetLastObservedPageContent()
                ->main_frame_data()
                .document_identifier()
                .serialized_token());
}

// Tests that destroying an `ActorTask` without calling `Stop()` (such as during
// `ActorService::Shutdown()`) clears cached `AnnotatedPageContent` on all
// controlled tabs.
TEST_F(ActorTaskTest,
       DestructionClearsObservedPageContentOnControlledWebStates) {
  web::FakeWebState web_state;
  ActorTabHelper::CreateForWebState(&web_state);
  ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(&web_state);
  tab_helper->DidObserveContent(BuildAnnotatedPageContent(
      "doc-1", optimization_guide::proto::
                   ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS));

  task_->AddControlledWebState(&web_state);
  ASSERT_NE(nullptr, tab_helper->GetLastObservedPageContent());

  task_.reset();

  EXPECT_EQ(nullptr, tab_helper->GetLastObservedPageContent());
}

// Tests that `ActorTask::Pause()` clears cached `AnnotatedPageContent` on all
// controlled tabs so pre-pause snapshots are not retained while the user
// interacts with the page.
TEST_F(ActorTaskTest, PauseClearsObservedPageContentOnControlledWebStates) {
  web::FakeWebState web_state;
  ActorTabHelper::CreateForWebState(&web_state);
  ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(&web_state);
  tab_helper->DidObserveContent(BuildAnnotatedPageContent(
      "doc-1", optimization_guide::proto::
                   ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS));

  task_->AddControlledWebState(&web_state);
  ASSERT_NE(nullptr, tab_helper->GetLastObservedPageContent());

  task_->Pause();

  EXPECT_EQ(nullptr, tab_helper->GetLastObservedPageContent());
}

// Tests that stopping a `kTtc` task clears cached `AnnotatedPageContent` even
// though `ActorTabHelper` keeps `ActorControlState::kInactive` for `kTtc`.
TEST_F(ActorTaskTest, StopClearsObservedPageContentForTtcTask) {
  std::unique_ptr<ActorTask> ttc_task = CreateTask(
      ActorTaskId(2), "TTC Task", TaskSourceInfo(TaskSourceInfo::Client::kTtc));

  web::FakeWebState web_state;
  ActorTabHelper::CreateForWebState(&web_state);
  ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(&web_state);
  ttc_task->AddControlledWebState(&web_state);
  ASSERT_EQ(ActorControlState::kInactive, tab_helper->GetControlState());

  tab_helper->DidObserveContent(BuildAnnotatedPageContent(
      "doc-ttc", optimization_guide::proto::
                     ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS));
  ASSERT_NE(nullptr, tab_helper->GetLastObservedPageContent());

  ttc_task->Stop(ActorTaskStoppedReason::kTaskComplete);

  EXPECT_EQ(nullptr, tab_helper->GetLastObservedPageContent());
}

// Test fixture for tool-initiated takeover, using hand-driven tools via
// `ControllableActorToolFactory`.
class ActorTaskToolTakeoverTest : public ActorTaskToolInterruptTest {
 protected:
  // Drives the next tool in an active batch through validation and execution,
  // returning `result` from `Execute()`.
  void CompleteNextTool(ToolExecutionResult result) {
    ASSERT_TRUE(base::test::RunUntil(
        [this]() { return !hooks_.validate_callback.is_null(); }));
    std::move(hooks_.validate_callback).Run(ToolExecutionResult::Ok());
    ASSERT_TRUE(base::test::RunUntil(
        [this]() { return !hooks_.execute_callback.is_null(); }));
    std::move(hooks_.execute_callback).Run(std::move(result));
  }

  // Starts a single-action batch whose tool returns `Takeover(fallback_code)`
  // and waits until the task enters `kPausedByActor` via `delegate`.
  void StartToolTakeoverAndWaitForPaused(
      FakeActorTaskInterventionDelegate* delegate,
      PerformActionsCallback callback,
      mojom::ActionResultCode fallback_code =
          mojom::ActionResultCode::kLoginNoCredentialsAvailable) {
    ASSERT_NO_FATAL_FAILURE(
        StartActionAndWaitForExecuting(std::move(callback)));
    std::move(hooks_.execute_callback)
        .Run(ToolExecutionResult::Takeover(fallback_code));
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return delegate.requestUserTakeoverCalled; }));
    ASSERT_EQ(delegate.userTakeoverMessage, nil);
    ASSERT_FALSE(delegate.hasPendingUserTakeoverStart);
    ASSERT_EQ(task_->GetState(), ActorTaskState::kPausedByActor);
  }

  // Attaches `web_state`, completes a tool takeover while `web_state` is
  // loading, and verifies the task enters `kReflecting` while waiting on the
  // page load.
  void StartPostTakeoverLoadWait(
      web::FakeWebState& web_state,
      base::test::TestFuture<PerformActionsResult>& act_future) {
    AttachControlledWebStateWithHelper(web_state);
    FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
    ASSERT_NO_FATAL_FAILURE(
        StartToolTakeoverAndWaitForPaused(delegate, act_future.GetCallback()));
    web_state.SetLoading(true);
    [delegate runUserTakeoverCompletion];
    // Drain immediate tasks without advancing `MOCK_TIME` past the load
    // timeout.
    FlushCurrentSequence();
    ASSERT_EQ(task_->GetState(), ActorTaskState::kReflecting);
    ASSERT_FALSE(act_future.IsReady());
  }
};

// Tests that a tool returning `ToolExecutionResult::Takeover` cancels remaining
// batch actions, enters `kPausedByActor` directly, unlocks controlled tabs,
// clears cached `AnnotatedPageContent`, logs to journal/UMA, replies
// `kTaskPaused` with a fresh observation on give-back, and allows subsequent
// actions to run normally.
TEST_F(ActorTaskToolTakeoverTest,
       ToolTakeoverCancelsBatchPausesForUserAndRepliesTaskPaused) {
  base::HistogramTester histogram_tester;
  web::FakeWebState web_state;
  ActorTabHelper* helper = AttachControlledWebStateWithHelper(web_state);
  helper->DidObserveContent(BuildAnnotatedPageContent(
      "doc-1", optimization_guide::proto::
                   ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS));
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();

  const web::WebStateID action_0 = web::WebStateID::NewUnique();
  const web::WebStateID action_1 = web::WebStateID::NewUnique();
  const web::WebStateID action_2 = web::WebStateID::NewUnique();
  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest(action_0));
  actions.push_back(MakeSuccessfulActorToolRequest(action_1));
  actions.push_back(MakeSuccessfulActorToolRequest(action_2));

  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Signing in", act_future.GetCallback());

  ASSERT_NO_FATAL_FAILURE(CompleteNextTool(ToolExecutionResult::Ok()));
  ASSERT_NO_FATAL_FAILURE(CompleteNextTool(ToolExecutionResult::Takeover(
      mojom::ActionResultCode::kLoginNoCredentialsAvailable)));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestUserTakeoverCalled; }));
  EXPECT_EQ(hooks_.executed_action_ids,
            (std::vector<web::WebStateID>{action_0, action_1}));
  EXPECT_EQ(delegate.userTakeoverMessage, nil);
  EXPECT_FALSE(delegate.hasPendingUserTakeoverStart);
  EXPECT_EQ(task_->GetState(), ActorTaskState::kPausedByActor);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kUserControlled);
  EXPECT_EQ(nullptr, helper->GetLastObservedPageContent());
  EXPECT_FALSE(act_future.IsReady());
  histogram_tester.ExpectBucketCount(
      kIOSActorExecutionEngineActionResultCodeMetricName,
      mojom::ActionResultCode::kTaskPaused, 1);

  std::vector<mojom::JournalEntryPtr> logs = GetLogsForTesting(journal_.get());
  EXPECT_TRUE(std::ranges::any_of(logs, [](const auto& entry) {
    return entry->event == "ActorTask::ToolTakeover";
  }));

  [delegate runUserTakeoverCompletion];
  PerformActionsResult result = act_future.Take();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kReflecting);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kActorControlled);
  ASSERT_EQ(result.action_results.size(), 1u);
  EXPECT_EQ(result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kTaskPaused);
  EXPECT_FALSE(result.action_results[0].tool_result.requests_takeover());
  ASSERT_EQ(result.page_contexts.size(), 1u);
  ASSERT_NE(result.page_contexts[0], nullptr);
  EXPECT_EQ(result.page_contexts[0]->tab_id, web_state.GetUniqueIdentifier());

  // Follow-up actions run normally after tool takeover completes.
  std::vector<std::unique_ptr<ActorToolRequest>> next_actions;
  next_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> next_future;
  task_->Act(std::move(next_actions), "Continue", next_future.GetCallback());
  ASSERT_NO_FATAL_FAILURE(CompleteNextTool(ToolExecutionResult::Ok()));
  PerformActionsResult next_result = next_future.Take();
  ASSERT_EQ(next_result.action_results.size(), 1u);
  EXPECT_TRUE(next_result.action_results[0].tool_result.IsOk());
}

// Tests that tool takeover reports the tool's fallback error and preserves
// prior `kOk` actions when no intervention delegate is registered.
TEST_F(ActorTaskToolTakeoverTest,
       ToolTakeoverWithoutDelegateRepliesWithFallbackResults) {
  web::FakeWebState web_state;
  ActorTabHelper* helper = AttachControlledWebStateWithHelper(web_state);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  actions.push_back(MakeSuccessfulActorToolRequest());

  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Signing in", act_future.GetCallback());

  ASSERT_NO_FATAL_FAILURE(CompleteNextTool(ToolExecutionResult::Ok()));
  ASSERT_NO_FATAL_FAILURE(CompleteNextTool(ToolExecutionResult::Takeover(
      mojom::ActionResultCode::kLoginNoCredentialsAvailable)));

  PerformActionsResult result = act_future.Take();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kReflecting);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kActorControlled);
  ASSERT_EQ(result.action_results.size(), 2u);
  EXPECT_TRUE(result.action_results[0].tool_result.IsOk());
  EXPECT_EQ(result.action_results[1].tool_result.code(),
            mojom::ActionResultCode::kLoginNoCredentialsAvailable);
  EXPECT_FALSE(result.action_results[1].tool_result.requests_takeover());
}

// Tests that when the delegate fails with `kUnsupported`, the task restores
// actor control and reports fallback results while preserving prior `kOk`
// actions.
TEST_F(ActorTaskToolTakeoverTest,
       ToolTakeoverDelegateUnsupportedRepliesWithFallbackAndRestoresControl) {
  web::FakeWebState web_state;
  ActorTabHelper* helper = AttachControlledWebStateWithHelper(web_state);
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  actions.push_back(MakeSuccessfulActorToolRequest());

  base::test::TestFuture<PerformActionsResult> act_future;
  task_->Act(std::move(actions), "Form fill", act_future.GetCallback());

  ASSERT_NO_FATAL_FAILURE(CompleteNextTool(ToolExecutionResult::Ok()));
  ASSERT_NO_FATAL_FAILURE(CompleteNextTool(ToolExecutionResult::Takeover(
      mojom::ActionResultCode::kFormFillingDialogError)));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestUserTakeoverCalled; }));
  EXPECT_EQ(delegate.userTakeoverMessage, nil);
  EXPECT_FALSE(delegate.hasPendingUserTakeoverStart);
  EXPECT_EQ(task_->GetState(), ActorTaskState::kPausedByActor);

  [delegate failUserTakeoverWithError:InterventionDelegateError::kUnsupported];

  PerformActionsResult result = act_future.Take();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kReflecting);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kActorControlled);
  ASSERT_EQ(result.action_results.size(), 2u);
  EXPECT_TRUE(result.action_results[0].tool_result.IsOk());
  EXPECT_EQ(result.action_results[1].tool_result.code(),
            mojom::ActionResultCode::kFormFillingDialogError);
  EXPECT_FALSE(result.action_results[1].tool_result.requests_takeover());
}

// Tests that while in `kPausedByActor` from a tool takeover, `Pause()` and
// `Resume()` are no-ops and concurrent `Act()` / `Interrupt()` are rejected.
TEST_F(
    ActorTaskToolTakeoverTest,
    ToolTakeoverIgnoresPauseAndRejectsConcurrentActOrInterruptInPausedByActor) {
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  base::test::TestFuture<PerformActionsResult> act_future;
  ASSERT_NO_FATAL_FAILURE(
      StartToolTakeoverAndWaitForPaused(delegate, act_future.GetCallback()));

  task_->Pause();
  task_->Resume();
  // Drain the sequence to verify ignored Pause/Resume produce no transition.
  FlushCurrentSequence();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kPausedByActor);
  EXPECT_FALSE(act_future.IsReady());

  std::vector<std::unique_ptr<ActorToolRequest>> concurrent_actions;
  concurrent_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> concurrent_act;
  task_->Act(std::move(concurrent_actions), "Concurrent",
             concurrent_act.GetCallback());
  ASSERT_EQ(concurrent_act.Get().action_results.size(), 1u);
  EXPECT_EQ(concurrent_act.Get().action_results[0].tool_result.code(),
            mojom::ActionResultCode::kExecutionEngineExistingAction);

  InterruptFuture concurrent_interrupt;
  task_->Interrupt(MakeConfirmation("Ignored"),
                   concurrent_interrupt.GetCallback());
  ASSERT_FALSE(concurrent_interrupt.Get().has_value());
  EXPECT_EQ(concurrent_interrupt.Get().error(),
            InterventionError::kTaskRejected);

  [delegate runUserTakeoverCompletion];
  PerformActionsResult result = act_future.Take();
  ASSERT_EQ(result.action_results.size(), 1u);
  EXPECT_EQ(result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kTaskPaused);
}

// Tests that `Stop()` during a tool takeover replies `kTaskWentAway` and drops
// late callbacks.
TEST_F(ActorTaskToolTakeoverTest, StopDuringToolTakeoverRepliesTaskWentAway) {
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  base::test::TestFuture<PerformActionsResult> act_future;
  ASSERT_NO_FATAL_FAILURE(
      StartToolTakeoverAndWaitForPaused(delegate, act_future.GetCallback()));

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  PerformActionsResult result = act_future.Take();
  ASSERT_EQ(result.action_results.size(), 1u);
  EXPECT_EQ(result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kTaskWentAway);

  [delegate runUserTakeoverCompletion];
  // Drain to verify dropped late callback does not crash or change state.
  FlushCurrentSequence();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kCancelled);
}

// Tests that `OnNavigationBlocked` firing while a tool takeover is active in
// `kPausedByActor` is a safe no-op and does not corrupt the give-back reply.
TEST_F(ActorTaskToolTakeoverTest,
       NavigationBlockedDuringToolTakeoverIsSafeNoOp) {
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  base::test::TestFuture<PerformActionsResult> act_future;
  ASSERT_NO_FATAL_FAILURE(
      StartToolTakeoverAndWaitForPaused(delegate, act_future.GetCallback()));

  BlockNavigation();
  // Drain to confirm the blocked navigation leaves takeover intact.
  FlushCurrentSequence();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kPausedByActor);
  EXPECT_FALSE(act_future.IsReady());

  [delegate runUserTakeoverCompletion];
  PerformActionsResult result = act_future.Take();
  ASSERT_EQ(result.action_results.size(), 1u);
  EXPECT_EQ(result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kTaskPaused);
}

// Tests that giving back a tool takeover while the controlled WebState is
// loading and redirecting transitions to `kReflecting`, defers observation
// until loading finishes, and observes the final destination URL.
TEST_F(ActorTaskToolTakeoverTest,
       ToolTakeoverGiveBackWhileLoadingWaitsForRedirectAndLoad) {
  web::FakeWebState web_state;
  web_state.SetCurrentURL(GURL("https://example.com/login"));
  ActorTabHelper* helper = AttachControlledWebStateWithHelper(web_state);

  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  base::test::TestFuture<PerformActionsResult> act_future;
  ASSERT_NO_FATAL_FAILURE(
      StartToolTakeoverAndWaitForPaused(delegate, act_future.GetCallback()));

  // Simulate manual login submission starting a load and redirect before the
  // user taps "Give back task".
  web_state.SetLoading(true);
  web_state.SetCurrentURL(GURL("https://example.com/auth-redirect"));

  std::vector<std::string> observation_events;
  ObservationStartObserver observer(*journal_, observation_events);

  [delegate runUserTakeoverCompletion];
  // Drain immediate tasks without advancing `MOCK_TIME` past the load timeout.
  FlushCurrentSequence();
  ASSERT_EQ(task_->GetState(), ActorTaskState::kReflecting);
  EXPECT_EQ(helper->GetControlState(), ActorControlState::kActorControlled);
  EXPECT_FALSE(HasPendingObservation());
  EXPECT_FALSE(act_future.IsReady());
  EXPECT_TRUE(observation_events.empty());

  const GURL final_url("https://example.com/dashboard");
  web_state.SetCurrentURL(final_url);
  web_state.SetLoading(false);

  PerformActionsResult result = act_future.Take();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kReflecting);
  ASSERT_EQ(result.action_results.size(), 1u);
  EXPECT_EQ(result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kTaskPaused);
  ASSERT_EQ(result.page_contexts.size(), 1u);
  ASSERT_NE(result.page_contexts[0], nullptr);
  EXPECT_EQ(result.page_contexts[0]->tab_id, web_state.GetUniqueIdentifier());
  EXPECT_EQ(observation_events,
            std::vector<std::string>{"tab_observation_started"});
  EXPECT_EQ(observer.observed_urls(),
            std::vector<std::string>{final_url.spec()});
}

// Tests that giving back a tool takeover while a controlled WebState stays
// loading eventually observes and replies once the page load timeout expires.
TEST_F(ActorTaskToolTakeoverTest,
       ToolTakeoverGiveBackWhileLoadingTimesOutAndObserves) {
  web::FakeWebState web_state;
  base::test::TestFuture<PerformActionsResult> act_future;
  ASSERT_NO_FATAL_FAILURE(StartPostTakeoverLoadWait(web_state, act_future));

  task_environment_.FastForwardBy(kPastPageLoadTimeout);

  PerformActionsResult result = act_future.Take();
  ASSERT_EQ(result.action_results.size(), 1u);
  EXPECT_EQ(result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kTaskPaused);
  EXPECT_EQ(result.page_contexts.size(), 1u);
}

// Tests that `Pause()` during the post-takeover page load wait cancels the
// load wait, and a subsequent `Resume()` completes cleanly.
TEST_F(ActorTaskToolTakeoverTest,
       PauseDuringPostTakeoverLoadWaitCancelsLoadWait) {
  web::FakeWebState web_state;
  base::test::TestFuture<PerformActionsResult> act_future;
  ASSERT_NO_FATAL_FAILURE(StartPostTakeoverLoadWait(web_state, act_future));

  task_->Pause();
  EXPECT_EQ(task_->GetState(), ActorTaskState::kPausedByUser);
  // Neither load completion nor the cancelled timeout may reply while paused.
  web_state.SetLoading(false);
  task_environment_.FastForwardBy(kPastPageLoadTimeout);
  EXPECT_FALSE(act_future.IsReady());

  task_->Resume();
  PerformActionsResult result = act_future.Take();
  ASSERT_EQ(result.action_results.size(), 1u);
  EXPECT_EQ(result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kTaskPaused);
}

// Tests that `Stop()` during the post-takeover page load wait cancels the load
// wait and replies `kTaskWentAway`.
TEST_F(ActorTaskToolTakeoverTest,
       StopDuringPostTakeoverLoadWaitRepliesTaskWentAway) {
  web::FakeWebState web_state;
  base::test::TestFuture<PerformActionsResult> act_future;
  ASSERT_NO_FATAL_FAILURE(StartPostTakeoverLoadWait(web_state, act_future));

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  web_state.SetLoading(false);
  task_environment_.FastForwardBy(kPastPageLoadTimeout);

  PerformActionsResult result = act_future.Take();
  ASSERT_EQ(result.action_results.size(), 1u);
  EXPECT_EQ(result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kTaskWentAway);
  EXPECT_EQ(task_->GetState(), ActorTaskState::kCancelled);
}

// Tests that a blocked navigation during the post-takeover page load wait in
// `kReflecting` does not overwrite the `kTaskPaused` reply.
TEST_F(ActorTaskToolTakeoverTest,
       NavigationBlockedDuringPostTakeoverLoadWaitPreservesTaskPaused) {
  web::FakeWebState web_state;
  base::test::TestFuture<PerformActionsResult> act_future;
  ASSERT_NO_FATAL_FAILURE(StartPostTakeoverLoadWait(web_state, act_future));

  BlockNavigation();
  web_state.SetLoading(false);

  PerformActionsResult result = act_future.Take();
  ASSERT_EQ(result.action_results.size(), 1u);
  EXPECT_EQ(result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kTaskPaused);
  EXPECT_EQ(result.page_contexts.size(), 1u);
}

// Tests that committed cross-document and same-document navigations post
// `actorTaskWithID:didNavigateWebState:` to all observers, while uncommitted
// navigations do not.
TEST_F(ActorTaskTest, CommittedNavigationNotifiesObserversAsynchronously) {
  FakeActorTaskUpdatesObserver* first_observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  FakeActorTaskUpdatesObserver* second_observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(first_observer);
  task_->AddObserver(second_observer);

  auto web_state = std::make_unique<web::FakeWebState>();
  task_->AddControlledWebState(web_state.get());
  FlushCurrentSequence();

  web::FakeNavigationContext uncommitted_context;
  uncommitted_context.SetHasCommitted(false);
  web_state->OnNavigationFinished(&uncommitted_context);
  FlushCurrentSequence();
  EXPECT_EQ(0, first_observer.didNavigateWebStateCount);
  EXPECT_EQ(0, second_observer.didNavigateWebStateCount);

  web::FakeNavigationContext committed_context;
  committed_context.SetHasCommitted(true);
  web_state->OnNavigationFinished(&committed_context);
  EXPECT_EQ(0, first_observer.didNavigateWebStateCount);

  FlushCurrentSequence();
  ASSERT_EQ(1, first_observer.didNavigateWebStateCount);
  ASSERT_EQ(1, second_observer.didNavigateWebStateCount);
  EXPECT_EQ(task_->task_id(), first_observer.navigatedTaskID);
  EXPECT_EQ(web_state.get(), first_observer.navigatedWebStates[0].get());
  EXPECT_EQ(web_state.get(), second_observer.navigatedWebStates[0].get());

  web::FakeNavigationContext same_document_context;
  same_document_context.SetHasCommitted(true);
  same_document_context.SetIsSameDocument(true);
  web_state->OnNavigationFinished(&same_document_context);
  FlushCurrentSequence();
  EXPECT_EQ(2, first_observer.didNavigateWebStateCount);
  EXPECT_EQ(2, second_observer.didNavigateWebStateCount);
}

// Tests that committed navigations still notify observers when the task is
// paused or waiting on the user.
TEST_F(ActorTaskTest, CommittedNavigationNotifiesWhilePausedAndWaitingOnUser) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);

  auto web_state = std::make_unique<web::FakeWebState>();
  task_->AddControlledWebState(web_state.get());
  FlushCurrentSequence();

  web::FakeNavigationContext context;
  context.SetHasCommitted(true);

  task_->Pause();
  web_state->OnNavigationFinished(&context);
  FlushCurrentSequence();
  EXPECT_EQ(1, observer.didNavigateWebStateCount);

  task_->Resume();
  SetTaskState(ActorTaskState::kActing);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  task_->SetInterventionDelegate(delegate);
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://example.com")),
      /*for_blocklisted_origin=*/true, base::DoNothing());
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  web_state->OnNavigationFinished(&context);
  FlushCurrentSequence();
  EXPECT_EQ(2, observer.didNavigateWebStateCount);
}

// Tests that `actorTaskWithID:didNavigateWebState:` still delivers an
// invalidated weak pointer if the WebState is destroyed before delivery.
TEST_F(ActorTaskTest,
       CommittedNavigationDeliversInvalidatedWeakPtrWhenDestroyed) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);

  auto web_state = std::make_unique<web::FakeWebState>();
  task_->AddControlledWebState(web_state.get());
  FlushCurrentSequence();

  web::FakeNavigationContext context;
  context.SetHasCommitted(true);
  web_state->OnNavigationFinished(&context);
  web_state.reset();
  FlushCurrentSequence();

  ASSERT_EQ(1, observer.didNavigateWebStateCount);
  EXPECT_FALSE(observer.navigatedWebStatesWereValid[0]);
  EXPECT_EQ(nullptr, observer.navigatedWebStates[0].get());
}

// Tests that navigations after removing a WebState or stopping the task no
// longer notify observers.
TEST_F(ActorTaskTest, NavigationDoesNotNotifyAfterRemoveOrStop) {
  FakeActorTaskUpdatesObserver* observer =
      [[FakeActorTaskUpdatesObserver alloc] init];
  task_->AddObserver(observer);

  auto removed_web_state = std::make_unique<web::FakeWebState>();
  auto stopped_web_state = std::make_unique<web::FakeWebState>();
  task_->AddControlledWebState(removed_web_state.get());
  task_->AddControlledWebState(stopped_web_state.get());
  FlushCurrentSequence();

  web::FakeNavigationContext context;
  context.SetHasCommitted(true);

  RemoveControlledWebState(removed_web_state.get());
  removed_web_state->OnNavigationFinished(&context);

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);
  stopped_web_state->OnNavigationFinished(&context);

  FlushCurrentSequence();
  EXPECT_EQ(0, observer.didNavigateWebStateCount);
}

// Tests that destroying the only non-loading controlled WebState requests a
// stop with `kTabDetached`, including while paused, while destroying one of two
// does not.
TEST_F(ActorTaskTest, DestroyingOnlyNonLoadingControlledWebStateRequestsStop) {
  auto first_web_state = std::make_unique<web::FakeWebState>();
  auto second_web_state = std::make_unique<web::FakeWebState>();
  task_->AddControlledWebState(first_web_state.get());
  task_->AddControlledWebState(second_web_state.get());
  task_->Pause();

  first_web_state.reset();
  EXPECT_EQ(0, stop_request_count_);
  EXPECT_TRUE(task_->IsControllingWebState(second_web_state.get()));

  second_web_state.reset();
  EXPECT_EQ(1, stop_request_count_);
  EXPECT_EQ(ActorTaskStoppedReason::kTabDetached, requested_stop_reason_);
}

// Tests that stopping loading or destroying an untracked non-loading WebState
// does not prematurely complete a deferred `Act()` waiting on another WebState.
TEST_F(ActorTaskTest,
       NonLoadingWebStateEventsDoNotFinishDeferredActPrematurely) {
  auto loading_web_state = std::make_unique<web::FakeWebState>();
  auto idle_web_state = std::make_unique<web::FakeWebState>();
  loading_web_state->SetLoading(true);
  task_->AddControlledWebState(loading_web_state.get());
  task_->AddControlledWebState(idle_web_state.get());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Foo", future.GetCallback());
  FlushCurrentSequence();
  ASSERT_FALSE(future.IsReady());

  idle_web_state->SetLoading(false);
  idle_web_state.reset();
  FlushCurrentSequence();
  EXPECT_FALSE(future.IsReady());

  loading_web_state->SetLoading(false);
  EXPECT_TRUE(future.Wait());
}

// Tests that destroying the only controlled WebState while an observation is in
// flight cancels the observation and keeps the pending callback unanswered
// until the owner calls `Stop()`.
TEST_F(ActorTaskTest, DestroyingOnlyWebStateWhileObservingCancelsObservation) {
  std::unique_ptr<web::FakeWebState> fake_web_state = AttachHangingWebState();
  base::test::TestFuture<PerformActionsResult> future;
  ASSERT_NO_FATAL_FAILURE(StartActPendingObservation(future));

  fake_web_state.reset();

  EXPECT_FALSE(HasPendingObservation());
  EXPECT_EQ(1, stop_request_count_);
  EXPECT_EQ(ActorTaskStoppedReason::kTabDetached, requested_stop_reason_);
  EXPECT_FALSE(future.IsReady());

  // Advance past the observation timeout to verify the cancelled observation
  // does not reply before `Stop()`.
  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  EXPECT_FALSE(future.IsReady());

  task_->Stop(ActorTaskStoppedReason::kTabDetached);
  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            result.action_results[0].tool_result.code());
  EXPECT_TRUE(result.page_contexts.empty());
}

// Tests that destroying the only controlled WebState while an interrupt waits
// on the user drops a late delegate answer until `Stop()` runs.
TEST_F(ActorTaskTest,
       DestroyingOnlyWebStateDuringInterruptDropsAnswerBeforeStop) {
  std::optional<web::FakeWebState> web_state(std::in_place);
  AddControlledWebState(web_state->GetWeakPtr());
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();

  InterruptFuture future;
  task_->Interrupt(MakeConfirmation("Confirm"), future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.hasPendingUserIntervention; }));
  ASSERT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  web_state.reset();
  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
  // Drain the sequence to verify the invalidated answer does not resolve.
  FlushCurrentSequence();

  EXPECT_EQ(1, stop_request_count_);
  EXPECT_EQ(ActorTaskStoppedReason::kTabDetached, requested_stop_reason_);
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());

  task_->Stop(ActorTaskStoppedReason::kTabDetached);
  const InterventionResult<InterruptTaskResult>& result = future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(InterventionError::kTaskWentAway, result.error());
}

// Tests that destroying the only loading WebState while another controlled
// WebState remains completes a deferred `Act()` without stopping the task.
TEST_F(ActorTaskTest, DestroyingOnlyLoadingWebStateCompletesDeferredAct) {
  auto loading_web_state = std::make_unique<web::FakeWebState>();
  auto kept_web_state = std::make_unique<web::FakeWebState>();
  loading_web_state->SetLoading(true);
  AddControlledWebState(loading_web_state->GetWeakPtr());
  AddControlledWebState(kept_web_state->GetWeakPtr());

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Update", future.GetCallback());
  // Let the engine complete so the task defers completion on the load.
  FlushCurrentSequence();
  ASSERT_FALSE(future.IsReady());
  ASSERT_EQ(ActorTaskState::kActing, task_->GetState());

  loading_web_state.reset();
  // Verify completion started synchronously rather than via `MOCK_TIME`
  // advancing to the page-load timeout inside `future.Get()`.
  EXPECT_EQ(ActorTaskState::kReflecting, task_->GetState());

  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_TRUE(result.action_results[0].tool_result.IsOk());
  EXPECT_EQ(0, stop_request_count_);
}

// Tests that `RequestUserConfirmationForNavigation()` still prompts the user
// for a pre-approved sensitive site when
// `kActorSkipPreapprovedSensitiveSiteConfirmation` is disabled.
TEST_F(
    ActorTaskTest,
    RequestUserConfirmationForNavigation_PreapprovedSite_PromptsWhenFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      kActorSkipPreapprovedSensitiveSiteConfirmation);

  ResetTaskWithPreapprovedSensitiveSites({*HostSuffix::Parse("chase.com")});
  FakeActorTaskInterventionDelegate* intervention_delegate =
      SetFakeInterventionDelegate();
  SetTaskState(ActorTaskState::kActing);

  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.chase.com/login")),
      /*for_blocklisted_origin=*/true, decision_future.GetCallback());

  EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());
  EXPECT_TRUE(intervention_delegate.requestNavigationConfirmationCalled);
  EXPECT_FALSE(decision_future.IsReady());
}

// Tests that `RequestUserConfirmationForNavigation()` auto-approves matching
// HTTPS pre-approved sensitive sites (exact, `www.`, and subdomains) without
// invoking `intervention_delegate_` or entering `kWaitingOnUser` when the
// feature flag is enabled.
TEST_F(
    ActorTaskTest,
    RequestUserConfirmationForNavigation_PreapprovedSite_AutoApprovesWhenFlagEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      kActorSkipPreapprovedSensitiveSiteConfirmation);

  ResetTaskWithPreapprovedSensitiveSites(
      {*HostSuffix::Parse("chase.com"),
       *HostSuffix::Parse("myaccount.google.com")});
  FakeActorTaskInterventionDelegate* intervention_delegate =
      SetFakeInterventionDelegate();
  SetTaskState(ActorTaskState::kActing);

  constexpr const char* kMatchingUrls[] = {
      "https://chase.com/login",
      "https://www.chase.com/login",
      "https://secure.chase.com/login",
      "https://myaccount.google.com/security",
      "https://sub.myaccount.google.com/security",
  };
  for (const char* url_str : kMatchingUrls) {
    base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
    task_->RequestUserConfirmationForNavigation(
        url::Origin::Create(GURL(url_str)), /*for_blocklisted_origin=*/true,
        decision_future.GetCallback());

    ASSERT_TRUE(decision_future.IsReady()) << "URL: " << url_str;
    EXPECT_EQ(UserConfirmationDialogDecision::kAutoApproved,
              decision_future.Get())
        << "URL: " << url_str;
    EXPECT_FALSE(intervention_delegate.requestNavigationConfirmationCalled)
        << "URL: " << url_str;
    EXPECT_EQ(ActorTaskState::kActing, task_->GetState()) << "URL: " << url_str;
  }
}

// Tests that `RequestUserConfirmationForNavigation()` auto-approves a
// pre-approved sensitive site even when no intervention delegate is set.
TEST_F(
    ActorTaskTest,
    RequestUserConfirmationForNavigation_PreapprovedSite_AutoApprovesWithoutDelegate) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      kActorSkipPreapprovedSensitiveSiteConfirmation);

  ResetTaskWithPreapprovedSensitiveSites({*HostSuffix::Parse("chase.com")});
  SetTaskState(ActorTaskState::kActing);

  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.chase.com/login")),
      /*for_blocklisted_origin=*/true, decision_future.GetCallback());

  ASSERT_TRUE(decision_future.IsReady());
  EXPECT_EQ(UserConfirmationDialogDecision::kAutoApproved,
            decision_future.Get());
  EXPECT_EQ(ActorTaskState::kActing, task_->GetState());
}

// Tests that `RequestUserConfirmationForNavigation()` still prompts for
// non-matching origins and plaintext `http://` origins even when the feature
// flag is enabled.
TEST_F(
    ActorTaskTest,
    RequestUserConfirmationForNavigation_PreapprovedSite_PromptsOnNonMatchOrHttp) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      kActorSkipPreapprovedSensitiveSiteConfirmation);

  constexpr const char* kNonMatchingUrls[] = {
      "http://chase.com/login",
      "https://notchase.com/login",
      "https://google.com/account",
      "https://other.com/login",
  };
  for (const char* url_str : kNonMatchingUrls) {
    ResetTaskWithPreapprovedSensitiveSites(
        {*HostSuffix::Parse("chase.com"),
         *HostSuffix::Parse("myaccount.google.com")});
    FakeActorTaskInterventionDelegate* intervention_delegate =
        SetFakeInterventionDelegate();
    SetTaskState(ActorTaskState::kActing);

    base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
    task_->RequestUserConfirmationForNavigation(
        url::Origin::Create(GURL(url_str)), /*for_blocklisted_origin=*/true,
        decision_future.GetCallback());

    EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState())
        << "URL: " << url_str;
    EXPECT_TRUE(intervention_delegate.requestNavigationConfirmationCalled)
        << "URL: " << url_str;
    EXPECT_FALSE(decision_future.IsReady()) << "URL: " << url_str;
  }
}

// Tests that `RequestUserConfirmationForNavigation()` does not auto-approve
// non-blocklisted new-origin prompts (`for_blocklisted_origin == false`) even
// if the host is in `preapproved_sensitive_sites_`.
TEST_F(
    ActorTaskTest,
    RequestUserConfirmationForNavigation_PreapprovedSite_PromptsWhenNotBlocklistedOrigin) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      kActorSkipPreapprovedSensitiveSiteConfirmation);

  ResetTaskWithPreapprovedSensitiveSites({*HostSuffix::Parse("chase.com")});
  FakeActorTaskInterventionDelegate* intervention_delegate =
      SetFakeInterventionDelegate();
  SetTaskState(ActorTaskState::kActing);

  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://chase.com/login")),
      /*for_blocklisted_origin=*/false, decision_future.GetCallback());

  EXPECT_EQ(ActorTaskState::kWaitingOnUser, task_->GetState());
  EXPECT_TRUE(intervention_delegate.requestNavigationConfirmationCalled);
  EXPECT_FALSE(decision_future.IsReady());
}

// Tests that `RequestUserConfirmationForNavigation()` fails closed when the
// task is not in `kActing`, even for a pre-approved sensitive site.
TEST_F(
    ActorTaskTest,
    RequestUserConfirmationForNavigation_PreapprovedSite_FailsClosedWhenNotActing) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      kActorSkipPreapprovedSensitiveSiteConfirmation);

  ResetTaskWithPreapprovedSensitiveSites({*HostSuffix::Parse("chase.com")});
  FakeActorTaskInterventionDelegate* intervention_delegate =
      SetFakeInterventionDelegate();
  SetTaskState(ActorTaskState::kReflecting);

  base::test::TestFuture<UserConfirmationDialogDecision> decision_future;
  task_->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://chase.com/login")),
      /*for_blocklisted_origin=*/true, decision_future.GetCallback());

  ASSERT_TRUE(decision_future.IsReady());
  EXPECT_EQ(UserConfirmationDialogDecision::kDenied, decision_future.Get());
  EXPECT_FALSE(intervention_delegate.requestNavigationConfirmationCalled);
}

// Tests that stopping the task clears `preapproved_sensitive_sites_`.
TEST_F(ActorTaskTest, Stop_ClearsPreapprovedSensitiveSites) {
  ResetTaskWithPreapprovedSensitiveSites({*HostSuffix::Parse("chase.com")});
  ASSERT_EQ(1u, task_->preapproved_sensitive_sites().size());

  task_->Stop(ActorTaskStoppedReason::kStoppedByUser);

  EXPECT_TRUE(task_->preapproved_sensitive_sites().empty());
}

class ActorTaskInsertWebStateTest : public ActorTaskTest {
 protected:
  ActorTaskInsertWebStateTest()
      : ActorTaskTest(
            {web::features::kSustainedPageMode, kActorSustainedPageMode}) {}
};

// Tests that a task requests sustained page mode at insertion, even if the
// web provider on the device cannot honor the request.
TEST_F(ActorTaskInsertWebStateTest, RequestsActiveModeAtInsertion) {
  EXPECT_EQ(RequestedTabMode(), web::SustainedPageMode::kActive);
}

class ActorTaskInsertWebStateFeatureDisabledTest : public ActorTaskTest {
 protected:
  ActorTaskInsertWebStateFeatureDisabledTest()
      : ActorTaskTest({web::features::kSustainedPageMode},
                      {kActorSustainedPageMode}) {}
};

// Tests that the web feature alone does not opt a task-created tab in.
TEST_F(ActorTaskInsertWebStateFeatureDisabledTest,
       RequestsDefaultModeAtInsertion) {
  EXPECT_EQ(RequestedTabMode(), web::SustainedPageMode::kDefault);
}

// Tests that a reload notification while a tool is actively executing fails
// the action with `kFrameWentAway` and waits for the reload to finish loading
// before replying.
TEST_F(ActorTaskToolInterruptTest,
       ControlledWebStateReloadMidActionFailsWithFrameWentAwayAndWaitsForLoad) {
  web::FakeWebState web_state;
  task_->AddControlledWebState(&web_state);

  base::test::TestFuture<PerformActionsResult> future;
  ASSERT_NO_FATAL_FAILURE(StartActionAndWaitForExecuting(future.GetCallback()));

  web_state.SetLoading(true);
  NotifyControlledWebStateReloaded(&web_state);
  FlushCurrentSequence();

  EXPECT_FALSE(future.IsReady());

  web_state.SetLoading(false);
  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kFrameWentAway);
  EXPECT_EQ(task_->GetState(), ActorTaskState::kReflecting);
}

// Tests that a missing tab cannot invalidate the next action batch.
TEST_F(ActorTaskTest, ReloadForNullWebStateIsIgnored) {
  NotifyControlledWebStateReloaded(nullptr);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Foo", future.GetCallback());
  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(results.size(), 1u);
  EXPECT_TRUE(results[0].tool_result.IsOk());
}

// Tests that a reload notification while `kReflecting` records a pending reload
// notice so the next `Act()` skips stale-DOM tool execution, waits if still
// loading, and replies with `kFrameWentAway` once.
TEST_F(ActorTaskTest, ControlledWebStateReloadWhileReflectingFailsNextActOnce) {
  web::FakeWebState web_state;
  task_->AddControlledWebState(&web_state);
  SetTaskState(ActorTaskState::kReflecting);

  web_state.SetLoading(true);
  NotifyControlledWebStateReloaded(&web_state);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> first_future;
  task_->Act(std::move(actions), "Foo", first_future.GetCallback());
  FlushCurrentSequence();
  EXPECT_FALSE(first_future.IsReady());

  web_state.SetLoading(false);
  const std::vector<ActionResult>& first_results =
      first_future.Get().action_results;
  ASSERT_EQ(first_results.size(), 1u);
  EXPECT_EQ(first_results[0].tool_result.code(),
            mojom::ActionResultCode::kFrameWentAway);
  EXPECT_EQ(first_results[0].tool_result.message(),
            "The page reloaded; retry with the updated observation.");
  EXPECT_EQ(task_->GetState(), ActorTaskState::kReflecting);

  // Subsequent `Act()` runs normally once the reload notice has been delivered.
  std::vector<std::unique_ptr<ActorToolRequest>> follow_up_actions;
  follow_up_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> second_future;
  task_->Act(std::move(follow_up_actions), "Bar", second_future.GetCallback());
  const std::vector<ActionResult>& second_results =
      second_future.Get().action_results;
  ASSERT_EQ(second_results.size(), 1u);
  EXPECT_EQ(second_results[0].tool_result.code(), mojom::ActionResultCode::kOk);
}

// Tests that a reload notification while the task is in `kInit` fails the
// task's first `Act()` once with `kFrameWentAway` (because the caller's initial
// observation predates the reload), and the following `Act()` runs normally.
TEST_F(ActorTaskTest, ControlledWebStateReloadWhileInitFailsFirstActOnce) {
  web::FakeWebState web_state;
  task_->AddControlledWebState(&web_state);
  ASSERT_EQ(task_->GetState(), ActorTaskState::kInit);

  NotifyControlledWebStateReloaded(&web_state);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Foo", future.GetCallback());

  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kFrameWentAway);

  std::vector<std::unique_ptr<ActorToolRequest>> second_actions;
  second_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> second_future;
  task_->Act(std::move(second_actions), "Bar", second_future.GetCallback());

  const std::vector<ActionResult>& second_results =
      second_future.Get().action_results;
  ASSERT_EQ(second_results.size(), 1u);
  EXPECT_EQ(second_results[0].tool_result.code(), mojom::ActionResultCode::kOk);
}

// Tests that a reload notification arriving while `ToolController` is still
// validating an action fails the active batch with `kFrameWentAway` and waits
// for the reload to finish loading before replying.
TEST_F(ActorTaskTest,
       ControlledWebStateReloadDuringToolValidationFailsActWithFrameWentAway) {
  web::FakeWebState web_state;
  task_->AddControlledWebState(&web_state);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Foo", future.GetCallback());

  web_state.SetLoading(true);
  NotifyControlledWebStateReloaded(&web_state);
  FlushCurrentSequence();
  EXPECT_FALSE(future.IsReady());

  web_state.SetLoading(false);
  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kFrameWentAway);
  EXPECT_EQ(task_->GetState(), ActorTaskState::kReflecting);
}

// Tests that a reload notification arriving while a finished action batch is
// waiting on a loading tab observes the reloading tab too and preserves the
// batch's `kOk` result once both loads finish.
TEST_F(ActorTaskTest, DeferredActWaitsForReloadAndKeepsResults) {
  web::FakeWebState loading_tab;
  loading_tab.SetLoading(true);
  web::FakeWebState idle_tab;
  task_->AddControlledWebState(&loading_tab);
  task_->AddControlledWebState(&idle_tab);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Foo", future.GetCallback());
  FlushCurrentSequence();
  ASSERT_FALSE(future.IsReady());

  idle_tab.SetLoading(true);
  NotifyControlledWebStateReloaded(&idle_tab);

  loading_tab.SetLoading(false);
  FlushCurrentSequence();
  EXPECT_FALSE(future.IsReady());

  idle_tab.SetLoading(false);
  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results[0].tool_result.code(), mojom::ActionResultCode::kOk);
  EXPECT_EQ(task_->GetState(), ActorTaskState::kReflecting);
}

// Tests that a second tab joining a load wait does not extend the original
// seven-second deadline for the operation.
TEST_F(ActorTaskTest, ReloadKeepsOriginalPageLoadDeadline) {
  constexpr base::TimeDelta kLoadTimeout = base::Seconds(7);
  constexpr base::TimeDelta kTimeRemaining = base::Seconds(1);
  web::FakeWebState loading_tab;
  web::FakeWebState reloading_tab;
  loading_tab.SetLoading(true);
  task_->AddControlledWebState(&loading_tab);
  task_->AddControlledWebState(&reloading_tab);
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(/*actions=*/{}, "Foo", future.GetCallback());
  task_environment_.FastForwardBy(kLoadTimeout - kTimeRemaining);
  ASSERT_FALSE(future.IsReady());

  reloading_tab.SetLoading(true);
  NotifyControlledWebStateReloaded(&reloading_tab);
  EXPECT_FALSE(future.IsReady());
  task_environment_.FastForwardBy(kTimeRemaining);
  EXPECT_TRUE(future.IsReady());
}

// Tests that a reload notification arriving after a wait on the user ends, but
// before the finished action batch resumes, makes the batch wait for the reload
// and preserves its results.
TEST_F(ActorTaskToolInterruptTest,
       ControlledWebStateReloadAfterUserWaitEndsWaitsForReload) {
  web::FakeWebState web_state;
  base::test::TestFuture<PerformActionsResult> act_future;
  DeferredBlockedBatchContext context;
  ASSERT_NO_FATAL_FAILURE(
      SetUpDeferredBlockedBatchWaitingOnUser(&web_state, act_future, context));

  // Ending the wait posts the batch's resumption, which is still queued when
  // the reload notification arrives.
  [context.delegate runNavigationConfirmationCompletion:YES];
  ASSERT_EQ(UserConfirmationDialogDecision::kApprovedByUser,
            context.decision_future.Get());
  ASSERT_EQ(task_->GetState(), ActorTaskState::kActing);
  web_state.SetLoading(true);
  NotifyControlledWebStateReloaded(&web_state);
  FlushCurrentSequence();
  EXPECT_FALSE(act_future.IsReady());

  web_state.SetLoading(false);
  const std::vector<ActionResult>& results = act_future.Get().action_results;
  ASSERT_EQ(results.size(), 2u);
  EXPECT_EQ(results[0].tool_result.code(), mojom::ActionResultCode::kOk);
  EXPECT_EQ(results[1].tool_result.code(),
            mojom::ActionResultCode::kUrlBlocked);
  EXPECT_EQ(task_->GetState(), ActorTaskState::kReflecting);
}

// Tests that the pause notice covers a reload notification received after the
// task resumed: the next `Act()` waits for the reload and replies
// `kTaskPaused`, and the following `Act()` runs normally.
TEST_F(ActorTaskTest,
       ControlledWebStateReloadAfterResumeIsCoveredByPauseNotice) {
  web::FakeWebState web_state;
  task_->AddControlledWebState(&web_state);
  task_->Pause();
  task_->Resume();
  ASSERT_EQ(task_->GetState(), ActorTaskState::kReflecting);

  web_state.SetLoading(true);
  NotifyControlledWebStateReloaded(&web_state);

  std::vector<std::unique_ptr<ActorToolRequest>> first_actions;
  first_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> first_future;
  task_->Act(std::move(first_actions), "Foo", first_future.GetCallback());
  FlushCurrentSequence();
  EXPECT_FALSE(first_future.IsReady());

  web_state.SetLoading(false);
  const std::vector<ActionResult>& first_results =
      first_future.Get().action_results;
  ASSERT_EQ(first_results.size(), 1u);
  EXPECT_EQ(first_results[0].tool_result.code(),
            mojom::ActionResultCode::kTaskPaused);

  std::vector<std::unique_ptr<ActorToolRequest>> second_actions;
  second_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> second_future;
  task_->Act(std::move(second_actions), "Bar", second_future.GetCallback());
  const std::vector<ActionResult>& second_results =
      second_future.Get().action_results;
  ASSERT_EQ(second_results.size(), 1u);
  EXPECT_EQ(second_results[0].tool_result.code(), mojom::ActionResultCode::kOk);
}

// Tests that restarting observation after a reload preserves the pause notice
// without failing the next batch.
TEST_F(ActorTaskTest, ReloadDuringObservationPreservesPauseNotice) {
  std::unique_ptr<web::FakeWebState> web_state = AttachHangingWebState();
  task_->Pause();
  task_->Resume();
  base::test::TestFuture<PerformActionsResult> first_future;
  ASSERT_NO_FATAL_FAILURE(StartActPendingObservation(first_future));

  web_state->SetLoading(true);
  NotifyControlledWebStateReloaded(web_state.get());
  EXPECT_FALSE(HasPendingObservation());
  web_state->SetLoading(false);
  EXPECT_TRUE(HasPendingObservation());
  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  const std::vector<ActionResult>& first_results =
      first_future.Get().action_results;
  ASSERT_EQ(first_results.size(), 1u);
  EXPECT_EQ(first_results[0].tool_result.code(),
            mojom::ActionResultCode::kTaskPaused);

  std::vector<std::unique_ptr<ActorToolRequest>> second_actions;
  second_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> second_future;
  task_->Act(std::move(second_actions), "Foo", second_future.GetCallback());
  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  const std::vector<ActionResult>& second_results =
      second_future.Get().action_results;
  ASSERT_EQ(second_results.size(), 1u);
  EXPECT_EQ(second_results[0].tool_result.code(), mojom::ActionResultCode::kOk);
}

// Tests that a reload notification followed by an empty `Act()` consumes the
// notice without manufacturing a failed action result, waits for the reload,
// returns an observation, and lets the next non-empty `Act()` succeed.
TEST_F(ActorTaskTest, ControlledWebStateReloadEmptyActObservesWithoutFailure) {
  web::FakeWebState web_state;
  web_state.SetNavigationItemCount(1);
  task_->AddControlledWebState(&web_state);
  SetTaskState(ActorTaskState::kReflecting);

  web_state.SetLoading(true);
  NotifyControlledWebStateReloaded(&web_state);

  base::test::TestFuture<PerformActionsResult> first_future;
  task_->Act(/*actions=*/{}, "Foo", first_future.GetCallback());
  FlushCurrentSequence();
  EXPECT_FALSE(first_future.IsReady());

  web_state.SetLoading(false);
  const PerformActionsResult& first_result = first_future.Get();
  EXPECT_TRUE(first_result.action_results.empty());
  EXPECT_EQ(first_result.page_contexts.size(), 1u);
  EXPECT_EQ(task_->GetState(), ActorTaskState::kReflecting);

  std::vector<std::unique_ptr<ActorToolRequest>> second_actions;
  second_actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> second_future;
  task_->Act(std::move(second_actions), "Bar", second_future.GetCallback());
  const std::vector<ActionResult>& second_results =
      second_future.Get().action_results;
  ASSERT_EQ(second_results.size(), 1u);
  EXPECT_EQ(second_results[0].tool_result.code(), mojom::ActionResultCode::kOk);
}

// Tests that the queued observation for an empty batch cannot reply after a
// reload. The replacement observation supersedes both reload notices.
TEST_F(ActorTaskTest, ReloadRestartsObservationForEmptyAct) {
  web::FakeWebState web_state;
  web_state.SetNavigationItemCount(1);
  task_->AddControlledWebState(&web_state);
  NotifyControlledWebStateReloaded(&web_state);
  web_state.SetLoading(true);
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(/*actions=*/{}, "Foo", future.GetCallback());
  FlushCurrentSequence();
  web_state.SetLoading(false);
  ASSERT_TRUE(HasPendingObservation());

  web_state.SetLoading(true);
  NotifyControlledWebStateReloaded(&web_state);
  FlushCurrentSequence();
  EXPECT_FALSE(future.IsReady());
  web_state.SetLoading(false);
  const PerformActionsResult& result = future.Get();
  EXPECT_TRUE(result.action_results.empty());
  EXPECT_EQ(result.page_contexts.size(), 1u);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> next;
  task_->Act(std::move(actions), "Bar", next.GetCallback());
  const std::vector<ActionResult>& results = next.Get().action_results;
  ASSERT_EQ(results.size(), 1u);
  EXPECT_TRUE(results[0].tool_result.IsOk());
}

// Tests that an interrupt error does not consume a reload notice, since the
// client received no new observation to plan against.
TEST_F(ActorTaskTest, ReloadDuringFailedInterruptSkipsNextBatch) {
  web::FakeWebState web_state;
  task_->AddControlledWebState(&web_state);
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  InterruptFuture interrupt;
  task_->Interrupt(MakeConfirmation("Foo"), interrupt.GetCallback());
  ASSERT_TRUE(delegate.hasPendingUserIntervention);

  NotifyControlledWebStateReloaded(&web_state);
  [delegate
      failUserInterventionWithError:InterventionDelegateError::kUnsupported];
  ASSERT_FALSE(interrupt.Get().has_value());
  EXPECT_EQ(interrupt.Get().error(), InterventionError::kDelegateUnsupported);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> future;
  task_->Act(std::move(actions), "Bar", future.GetCallback());
  const std::vector<ActionResult>& results = future.Get().action_results;
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results[0].tool_result.code(),
            mojom::ActionResultCode::kFrameWentAway);
}

// Tests that an interrupt re-observes after a reload without losing the
// user's answer or rejecting actions planned from the new observation.
TEST_F(ActorTaskTest, ReloadRestartsInterruptObservation) {
  std::unique_ptr<web::FakeWebState> web_state = AttachHangingWebState();
  FakeActorTaskInterventionDelegate* delegate = SetFakeInterventionDelegate();
  SetTaskState(ActorTaskState::kReflecting);
  NotifyControlledWebStateReloaded(web_state.get());
  InterruptFuture future;
  ASSERT_NO_FATAL_FAILURE(
      StartConfirmedInterruptPendingObservation(delegate, future));

  web_state->SetLoading(true);
  NotifyControlledWebStateReloaded(web_state.get());
  EXPECT_FALSE(HasPendingObservation());
  web_state->SetLoading(false);
  EXPECT_TRUE(HasPendingObservation());
  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  const InterventionResult<InterruptTaskResult>& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(InterruptResponse::kAnswered, result->reply.response());
  ASSERT_TRUE(result->observation);
  EXPECT_EQ(web_state->GetUniqueIdentifier(), result->observation->tab_id);

  std::vector<std::unique_ptr<ActorToolRequest>> actions;
  actions.push_back(MakeSuccessfulActorToolRequest());
  base::test::TestFuture<PerformActionsResult> next;
  task_->Act(std::move(actions), "Foo", next.GetCallback());
  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  const std::vector<ActionResult>& results = next.Get().action_results;
  ASSERT_EQ(results.size(), 1u);
  EXPECT_TRUE(results[0].tool_result.IsOk());
}

}  // namespace actor
