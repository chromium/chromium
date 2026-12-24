// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"

#import <memory>
#import <optional>
#import <set>
#import <string>
#import <string_view>
#import <tuple>
#import <utility>
#import <vector>

#import "base/callback_list.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/functional/function_ref.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/scoped_observation.h"
#import "base/strings/stringprintf.h"
#import "base/strings/to_string.h"
#import "base/test/bind.h"
#import "base/test/gtest_util.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "base/test/values_test_util.h"
#import "base/time/time.h"
#import "base/types/expected.h"
#import "components/actor/core/journal_details_builder.h"
#import "components/actor/core/task_source_info.h"
#import "components/actor/public/mojom/actor_types.mojom.h"
#import "components/optimization_guide/core/hints/hints_manager.h"
#import "components/optimization_guide/core/optimization_guide_features.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "components/optimization_guide/proto/hints.pb.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/tab_groups/tab_group_color.h"
#import "components/tab_groups/tab_group_id.h"
#import "components/tab_groups/tab_group_visual_data.h"
#import "ios/chrome/app/background_task/features.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service_factory.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_task.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_task_background_worker.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_task_entry.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_lifecycle_observer.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_options.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_updates_observer.h"
#import "ios/chrome/browser/intelligence/actor/public/enterprise_policy_checker.h"
#import "ios/chrome/browser/intelligence/actor/public/host_suffix.h"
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
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/tab_insertion/model/tab_insertion_browser_agent.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/common/features.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#import "ios/web/public/sustained_page_mode.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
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
#import "url/url_constants.h"

using TaskStateObserverBlock = void (^)(actor::ActorTaskState);
using TaskLifecycleObserverBlock = void (^)(actor::ActorTaskId taskID);

// TODO(crbug.com/556276928): Centralize fake observer across unit tests.
@interface FakeActorServiceTaskUpdatesObserver
    : NSObject <ActorTaskUpdatesObserver>
@property(nonatomic, assign) NSInteger registeredCount;
@property(nonatomic, assign) NSInteger didAddWebStateCount;
@property(nonatomic, assign) NSInteger stateChangeCount;
@property(nonatomic, assign) NSInteger navigatedWebStateCount;
@property(nonatomic, assign) BOOL lastNavigatedWebStateWasValid;
@property(nonatomic, copy) NSString* taskTitle;
@property(nonatomic, copy) TaskStateObserverBlock onRegister;
@property(nonatomic, copy) TaskStateObserverBlock onStateChange;
// Returns the new states of the received transitions, in delivery order.
- (const std::vector<actor::ActorTaskState>&)states;
// Returns the WebStates carried by the last registration snapshot.
- (const std::vector<base::WeakPtr<web::WebState>>&)registeredWebStates;
@end

@implementation FakeActorServiceTaskUpdatesObserver {
  std::vector<actor::ActorTaskState> _states;
  std::vector<base::WeakPtr<web::WebState>> _registeredWebStates;
}

- (const std::vector<actor::ActorTaskState>&)states {
  return _states;
}

- (const std::vector<base::WeakPtr<web::WebState>>&)registeredWebStates {
  return _registeredWebStates;
}

- (void)
    didRegisterAsObserverForTaskID:(actor::ActorTaskId)taskID
                         taskTitle:(NSString*)taskTitle
                        taskUpdate:(NSString*)taskUpdate
                      currentState:(actor::ActorTaskState)state
                         webStates:
                             (const std::vector<base::WeakPtr<web::WebState>>&)
                                 webStates {
  self.registeredCount++;
  self.taskTitle = taskTitle;
  _registeredWebStates = webStates;
  TaskStateObserverBlock onRegister = self.onRegister;
  if (onRegister) {
    onRegister(state);
  }
}

- (void)actorTaskWithID:(actor::ActorTaskId)taskID
         didAddWebState:(const base::WeakPtr<web::WebState>&)webState {
  self.didAddWebStateCount++;
}

- (void)actorTaskWithID:(actor::ActorTaskId)taskID
         didChangeState:(actor::ActorTaskState)newState
              fromState:(actor::ActorTaskState)oldState {
  self.stateChangeCount++;
  _states.push_back(newState);
  TaskStateObserverBlock onStateChange = self.onStateChange;
  if (onStateChange) {
    onStateChange(newState);
  }
}

- (void)actorTaskWithID:(actor::ActorTaskId)taskID
    didNavigateWebState:(const base::WeakPtr<web::WebState>&)webState {
  self.navigatedWebStateCount++;
  self.lastNavigatedWebStateWasValid = static_cast<bool>(webState);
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
@property(nonatomic, copy) TaskLifecycleObserverBlock onStart;
// Called during each stop notification.
@property(nonatomic, copy) TaskLifecycleObserverBlock onStop;
@end

@implementation FakeActorTaskLifecycleObserver

- (void)actorServiceDidStartTaskWithID:(actor::ActorTaskId)taskID
                            sourceInfo:
                                (const actor::TaskSourceInfo&)sourceInfo {
  self.startedCount++;
  self.lastTaskID = taskID;
  self.lastSourceType = sourceInfo.type;
  TaskLifecycleObserverBlock onStart = self.onStart;
  if (onStart) {
    onStart(taskID);
  }
  self.stoppedCountAfterStart = self.stoppedCount;
}

- (void)actorServiceDidStopTaskWithID:(actor::ActorTaskId)taskID
                           sourceInfo:(const actor::TaskSourceInfo&)sourceInfo
                           finalState:(actor::ActorTaskState)finalState {
  self.stoppedCount++;
  self.startedCountAtStop = self.startedCount;
  self.lastTaskID = taskID;
  self.lastSourceType = sourceInfo.type;
  self.lastFinalState = finalState;
  TaskLifecycleObserverBlock onStop = self.onStop;
  if (onStop) {
    onStop(taskID);
  }
}

@end

namespace actor {

namespace {

// Id of a task that the tests never create.
constexpr ActorTaskId kUnknownTaskId(999);

// Primary account signed in by default, and the account switched to.
constexpr char kPrimaryAccountEmail[] = "primary@gmail.com";
constexpr char kOtherAccountEmail[] = "other@gmail.com";

// Receives the terminal result of an interrupt.
using InterruptFuture =
    base::test::TestFuture<InterventionResult<InterruptTaskResult>>;

// Returns the provenance attributed to tasks created by these tests.
TaskSourceInfo TestSource() {
  return TaskSourceInfo(TaskSourceInfo::Client::kTest);
}

// Collects labelled async replies until `expected_count` have arrived.
class ReplyOrderRecorder {
 public:
  explicit ReplyOrderRecorder(size_t expected_count)
      : expected_count_(expected_count) {}

  // Returns a callback that records a reply label.
  base::RepeatingCallback<void(std::string)> Callback() {
    return base::BindRepeating(&ReplyOrderRecorder::Record,
                               base::Unretained(this));
  }

  // Waits until `expected_count_` replies have been recorded.
  bool Wait() { return done_.Wait(); }

  // Returns the recorded labels in arrival order.
  const std::vector<std::string>& order() const { return order_; }

 private:
  void Record(std::string label) {
    order_.push_back(std::move(label));
    if (order_.size() == expected_count_) {
      done_.SetValue();
    }
  }

  size_t expected_count_;
  std::vector<std::string> order_;
  base::test::TestFuture<void> done_;
};

// Returns a `PerformActions` callback that records `label` before asserting
// that the request failed with `kTaskWentAway`.
PerformActionsCallback MakeTaskWentAwayActCallback(
    base::RepeatingCallback<void(std::string)> record,
    std::string label) {
  return base::BindOnce(
      [](base::RepeatingCallback<void(std::string)> record, std::string label,
         PerformActionsResult result) {
        record.Run(std::move(label));
        ASSERT_EQ(1u, result.action_results.size());
        EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
                  result.action_results[0].tool_result.code());
      },
      std::move(record), std::move(label));
}

// Returns an `InterruptTask` callback that records `label` before asserting
// that the request failed with `kTaskWentAway`.
InterventionResultCallback<InterruptTaskResult>
MakeTaskWentAwayInterruptCallback(
    base::RepeatingCallback<void(std::string)> record,
    std::string label) {
  return base::BindOnce(
      [](base::RepeatingCallback<void(std::string)> record, std::string label,
         InterventionResult<InterruptTaskResult> result) {
        record.Run(std::move(label));
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(InterventionError::kTaskWentAway, result.error());
      },
      std::move(record), std::move(label));
}

// Builds a minimal confirmation interrupt with `message`.
ConfirmationInterrupt MakeConfirmationInterrupt(std::string message) {
  return ConfirmationInterrupt{.message = std::move(message)};
}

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
                StopRequestCallback on_stop_requested,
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
                  std::move(on_stopped),
                  std::move(on_stop_requested),
                  /*preapproved_sensitive_sites=*/{}),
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

// Records observer registration into `events` after checking `kInit`.
void RecordRegistrationEvent(ActorTaskState state,
                             NSMutableArray<NSString*>* events) {
  EXPECT_EQ(ActorTaskState::kInit, state);
  [events addObject:@"register"];
}

// Records `kActing` state transitions into `events`.
void RecordActingStateEvent(ActorTaskState state,
                            NSMutableArray<NSString*>* events) {
  if (state == ActorTaskState::kActing) {
    [events addObject:@"acting"];
  }
}

// Records, each time a WebState becomes active, whether `is_controlled` held
// for it at that time.
// A `TestBrowser` of `profile` that can insert tabs, and is registered in the
// `BrowserList` of the profile for its lifetime.
class ScopedTestBrowser {
 public:
  explicit ScopedTestBrowser(ProfileIOS* profile)
      : browser_list_(
            BrowserListFactory::GetForProfile(profile->GetOriginalProfile())),
        browser_(profile) {
    browser_list_->AddBrowser(&browser_);
    TabInsertionBrowserAgent::CreateForBrowser(&browser_);
  }
  ~ScopedTestBrowser() { browser_list_->RemoveBrowser(&browser_); }

  WebStateList* web_state_list() { return browser_.GetWebStateList(); }

  // Appends a `FakeWebState` showing `url`, activating it if `activate`, and
  // returns it.
  web::FakeWebState* InsertFakeWebState(const GURL& url = GURL(),
                                        bool activate = false) {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetCurrentURL(url);
    web_state->SetBrowserState(browser_.GetProfile());
    web::FakeWebState* web_state_ptr = web_state.get();
    web_state_list()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate(activate));
    return web_state_ptr;
  }

 private:
  raw_ptr<BrowserList> browser_list_;
  TestBrowser browser_;
};

class ActivationRecorder : public WebStateListObserver {
 public:
  using IsControlledCallback = base::RepeatingCallback<bool(web::WebState*)>;

  ActivationRecorder(WebStateList* web_state_list,
                     IsControlledCallback is_controlled)
      : is_controlled_(std::move(is_controlled)) {
    observation_.Observe(web_state_list);
  }

  // Whether each activated WebState was controlled when it became active.
  const std::vector<bool>& activations() const { return activations_; }

  // WebStateListObserver:
  void WebStateListDidChange(WebStateList* web_state_list,
                             const WebStateListChange& change,
                             const WebStateListStatus& status) override {
    if (status.active_web_state_change() && status.new_active_web_state) {
      activations_.push_back(is_controlled_.Run(status.new_active_web_state));
    }
  }

 private:
  IsControlledCallback is_controlled_;
  std::vector<bool> activations_;
  base::ScopedObservation<WebStateList, WebStateListObserver> observation_{
      this};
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

class ActorServiceTest : public PlatformTest {
 public:
  // Backgrounding is disabled so that these tests do not exercise it; the
  // worker and profile agent tests cover it.
  explicit ActorServiceTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT,
      std::vector<base::test::FeatureRef> extra_enabled_features = {},
      std::vector<base::test::FeatureRef> extra_disabled_features = {})
      : scoped_feature_list_(
            MergeFeatures({kPageActionMenu, kActorTools, kGeminiActor},
                          extra_enabled_features),
            MergeFeatures({kEnableBackgroundContinuedProcessing},
                          extra_disabled_features)),
        task_environment_(time_source),
        web_client_(std::make_unique<web::FakeWebClient>()) {}

  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    builder.AddTestingFactory(ActorServiceFactory::GetInstance(),
                              ActorServiceFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();

    static_cast<web::FakeWebClient*>(web_client_.Get())
        ->SetJavaScriptFeatures({
            PageContextExtractorJavaScriptFeature::GetInstance(),
        });

    // Account change tests start signed in.
    signin::MakePrimaryAccountAvailable(GetIdentityManager(),
                                        kPrimaryAccountEmail,
                                        signin::ConsentLevel::kSignin);
  }

 protected:
  // Enqueues creating a non-incognito task attributed to `TestSource()` using
  // `policy_checker` without waiting for creation to complete.
  ActorTaskId EnqueueCreateTaskWithPolicyChecker(
      ActorService* service,
      base::WeakPtr<EnterprisePolicyChecker> policy_checker,
      std::string title = "Test Task",
      CreateTaskCallback callback = {},
      web::WebState* initial_web_state = nullptr) {
    ActorTaskOptions options(std::move(title), TestSource(),
                             std::move(policy_checker));
    options.initial_web_state = initial_web_state;
    return service->CreateTask(std::move(options), std::move(callback));
  }

  // Creates a non-incognito task attributed to `TestSource()` using
  // `policy_checker` and waits until it is active.
  ActorTaskId CreateTaskWithPolicyChecker(
      ActorService* service,
      base::WeakPtr<EnterprisePolicyChecker> policy_checker,
      std::string title = "Test Task",
      web::WebState* initial_web_state = nullptr) {
    base::test::TestFuture<ActorTaskId, bool> future;
    ActorTaskId task_id = EnqueueCreateTaskWithPolicyChecker(
        service, std::move(policy_checker), std::move(title),
        future.GetCallback(), initial_web_state);
    auto [created_id, success] = future.Take();
    EXPECT_EQ(task_id, created_id);
    EXPECT_TRUE(success);
    return task_id;
  }

  signin::IdentityManager* GetIdentityManager() {
    return IdentityManagerFactory::GetForProfile(profile_.get());
  }

  // Creates a task, runs `change_account`, then expects the task to stop
  // exactly once.
  void ExpectAccountChangeStopsTask(base::FunctionRef<void()> change_account) {
    ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
    ASSERT_NE(nullptr, service);
    FakeActorTaskLifecycleObserver* lifecycle_observer =
        [[FakeActorTaskLifecycleObserver alloc] init];
    service->AddTaskLifecycleObserver(lifecycle_observer);

    ActorTaskId task_id = CreateTask(service);
    ASSERT_FALSE(task_id.is_null());

    change_account();

    EXPECT_TRUE(
        base::test::RunUntil([&]() { return !HasTask(service, task_id); }));
    FlushCurrentSequence();
    EXPECT_EQ(1, lifecycle_observer.stoppedCount);

    service->RemoveTaskLifecycleObserver(lifecycle_observer);
  }

  // Creates `ActorTabHelper` on `web_state` and runs `on_controlled` the first
  // time `web_state` becomes actor-controlled, setting `*triggered` to true.
  base::CallbackListSubscription ObserveFirstActorControl(
      web::WebState* web_state,
      bool* triggered,
      base::RepeatingClosure on_controlled) {
    ActorTabHelper::CreateForWebState(web_state);
    return ActorTabHelper::ObserveControlState(
        web_state,
        base::BindLambdaForTesting(
            [web_state, triggered, on_controlled = std::move(on_controlled)]() {
              if (!*triggered && ActorTabHelper::IsActorControlled(web_state)) {
                *triggered = true;
                on_controlled.Run();
              }
            }));
  }

  // Enqueues creating a non-incognito task attributed to `TestSource()`
  // without waiting for creation to complete.
  ActorTaskId EnqueueCreateTask(ActorService* service,
                                std::string title = "Test Task",
                                CreateTaskCallback callback = {},
                                web::WebState* initial_web_state = nullptr) {
    return EnqueueCreateTaskWithPolicyChecker(
        service, null_policy_checker_.GetWeakPtr(), std::move(title),
        std::move(callback), initial_web_state);
  }

  // Creates a non-incognito task attributed to `TestSource()` and waits until
  // it is active.
  ActorTaskId CreateTask(ActorService* service,
                         std::string title = "Test Task",
                         web::WebState* initial_web_state = nullptr) {
    return CreateTaskWithPolicyChecker(service,
                                       null_policy_checker_.GetWeakPtr(),
                                       std::move(title), initial_web_state);
  }

  // Returns whether `task_id` is currently waiting on page loads before
  // observing.
  bool IsWaitingForPageLoads(ActorService* service, ActorTaskId task_id) {
    ActorTask* task = GetTask(service, task_id);

    return task && !task->pending_loading_web_states_.empty();
  }

  // Adds `web_state` synchronously to the active `ActorTask` for `task_id`.
  void AddControlledWebState(ActorService* service,
                             ActorTaskId task_id,
                             web::WebState* web_state) {
    ActorTask* task = GetTask(service, task_id);
    ASSERT_NE(nullptr, task);
    task->AddControlledWebState(web_state);
  }

  // Calls `CreateActorWebState` for the task `task_id` and returns its reply.
  CreateActorWebStateResult RequestActorWebState(
      ActorService* service,
      ActorTaskId task_id,
      web::WebState* initiator_web_state,
      CreateActorWebStateOptions options = {}) {
    base::test::TestFuture<CreateActorWebStateResult> future;
    service->CreateActorWebState(task_id, initiator_web_state, options,
                                 future.GetCallback());
    return future.Take();
  }

  // Gives the task `task_id` a WebState with `CreateActorWebState`, waits for
  // the reply, and returns the WebState, or nullptr if there is none.
  web::WebState* CreateActorWebState(ActorService* service,
                                     ActorTaskId task_id,
                                     web::WebState* initiator_web_state,
                                     CreateActorWebStateOptions options = {}) {
    const CreateActorWebStateResult result =
        RequestActorWebState(service, task_id, initiator_web_state, options);
    if (!result.has_value()) {
      return nullptr;
    }
    return service->profile_context_resolver_->GetWebState(
        result.value(), /*include_incognito=*/true);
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

  // Asks the user of `task_id` to confirm `message`; `future` gets the result.
  void RequestConfirmation(ActorService* service,
                           ActorTaskId task_id,
                           std::string_view message,
                           InterruptFuture& future) {
    service->InterruptTask(
        task_id, ConfirmationInterrupt{.message = std::string(message)},
        future.GetCallback());
  }

  // Replaces `task_id` in `service` with a `MockActorTask` wired with the
  // service's dependencies and stop hooks, returning the non-owning pointer.
  MockActorTask* SwapMockTask(ActorService* service,
                              ActorTaskId task_id,
                              const std::string& title = "Test Task",
                              bool* stop_called = nullptr) {
    auto task = std::make_unique<MockActorTask>(
        task_id, title, /*allow_incognito_web_states=*/false,
        service->journal_.get(), service->tool_factory_.get(),
        service->profile_context_resolver_.get(),
        BrowserListFactory::GetForProfile(profile_.get()),
        base::BindOnce(&ActorService::OnTaskStopped, service->GetWeakPtr(),
                       task_id),
        base::BindOnce(&ActorService::OnTaskRequestedStop,
                       service->GetWeakPtr(), task_id),
        stop_called);
    MockActorTask* task_ptr = task.get();
    service->tasks_.insert_or_assign(task_id, ActorTaskEntry(std::move(task)));
    return task_ptr;
  }

  // Returns whether the service still owns the task, whether active or
  // pending deletion.
  bool HasTask(ActorService* service, ActorTaskId task_id) {
    return service->tasks_.contains(task_id) ||
           service->pending_delete_tasks_.contains(task_id);
  }

  ActorTask* GetTask(ActorService* service, ActorTaskId task_id) {
    auto it = service->tasks_.find(task_id);
    return it != service->tasks_.end() ? it->second.task() : nullptr;
  }

  AggregatedJournal* GetJournal(ActorService* service) {
    return service->journal_.get();
  }

  // Delivers a successful completion of the actions of `task_id` to `service`,
  // as `ActorTask::Act()` would, carrying a tab observation.
  void CompleteAct(ActorService* service,
                   ActorTaskId task_id,
                   PerformActionsCallback callback) {
    PerformActionsResult result =
        MakePerformActionsResult(mojom::ActionResultCode::kOk);
    result.page_contexts.push_back(std::make_unique<TabObservationResponse>(
        web::WebStateID::NewUnique(), PageContextWrapperCallbackResponse(),
        /*web_state_exists=*/true));
    service->DeliverTaskReply<PerformActionsResult>(
        task_id, std::move(callback), std::move(result));
  }

  // Returns whether any active task has a tab observation in progress.
  bool HasPendingObservation(ActorService* service) {
    for (const auto& [task_id, entry] : service->tasks_) {
      if (entry.task() && entry.task()->HasPendingObservation()) {
        return true;
      }
    }
    return false;
  }

  // Declared and initialized before `task_environment_` so feature overrides
  // are active before thread-pool startup and outlive its shutdown.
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

// Tests that `ActorService` is eagerly created when the `kActorTools`
// feature is enabled.
TEST_F(ActorServiceTest, ServiceCreationWithFeatureEnabled) {
  EXPECT_NE(nullptr,
            ActorServiceFactory::GetForProfileIfExists(profile_.get()));
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  EXPECT_NE(nullptr, service);
}

using ActorServiceOptimizationGuideTest = PlatformTest;

// Tests that `ActorService` is eagerly created with the profile and registers
// `GLIC_ACTION_PAGE_BLOCK` with `OptimizationGuideService`.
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
  builder.AddTestingFactory(ActorServiceFactory::GetInstance(),
                            ActorServiceFactory::GetDefaultFactory());
  std::unique_ptr<TestProfileIOS> profile = std::move(builder).Build();

  EXPECT_NE(nullptr, ActorServiceFactory::GetForProfileIfExists(profile.get()));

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
  profile_.reset();
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitAndDisableFeature(kActorTools);

  TestProfileIOS::Builder builder;
  builder.AddTestingFactory(ActorServiceFactory::GetInstance(),
                            ActorServiceFactory::GetDefaultFactory());
  std::unique_ptr<TestProfileIOS> profile = std::move(builder).Build();

  EXPECT_EQ(nullptr, ActorServiceFactory::GetForProfileIfExists(profile.get()));
  EXPECT_EQ(nullptr, ActorServiceFactory::GetForProfile(profile.get()));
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
  AddControlledWebState(service, task_id, &web_state);

  const PerformActionsResult result = PerformActions(service, task_id);
  ASSERT_EQ(1u, result.page_contexts.size());
  ASSERT_NE(nullptr, result.page_contexts[0]);
  EXPECT_EQ(web_state.GetUniqueIdentifier(), result.page_contexts[0]->tab_id);
  EXPECT_EQ(base::unexpected(PageContextWrapperError::kPageNotExtractableError),
            result.page_contexts[0]->page_context_response);
}

// Tests that destroying the initial WebState before task creation runs fails
// creation closed and replies `kTaskWentAway` to a queued `PerformActions`.
TEST_F(ActorServiceTest,
       PerformActionsWithDestroyedInitialWebStateRepliesTaskWentAway) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  auto web_state = std::make_unique<web::FakeWebState>();
  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id = EnqueueCreateTask(
      service, "Foo", create_future.GetCallback(), web_state.get());
  base::test::TestFuture<PerformActionsResult> act_future;
  service->PerformActions(task_id, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          act_future.GetCallback());
  web_state.reset();

  auto [created_id, success] = create_future.Take();
  EXPECT_EQ(task_id, created_id);
  EXPECT_FALSE(success);
  const PerformActionsResult& result = act_future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            result.action_results[0].tool_result.code());
  EXPECT_TRUE(result.page_contexts.empty());
  // Drain the sequence to verify no pending task remains.
  FlushCurrentSequence();
  EXPECT_FALSE(HasTask(service, task_id));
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
      CreateWebStateWithHangingExtraction(profile_.get());
  AddControlledWebState(service, task_id, fake_web_state.get());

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
      CreateWebStateWithHangingExtraction(profile_.get());
  web::FakeWebState* fake_web_state_ptr = fake_web_state.get();
  test_browser->GetWebStateList()->InsertWebState(std::move(fake_web_state));
  AddControlledWebState(service, task_id, fake_web_state_ptr);

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  // Run the command, whose empty act starts the observation inline.
  RunAlreadyPostedTasks();
  ASSERT_TRUE(HasPendingObservation(service));
  ASSERT_FALSE(future.IsReady());

  service->Shutdown();
  // `Shutdown()` destroys the task and its `TabObservationController`, closing
  // the observation's journal spans before `journal_` is destroyed.
  EXPECT_FALSE(HasPendingObservation(service));
  // Go past the extraction timeout, which would otherwise have replied.
  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  EXPECT_FALSE(future.IsReady());

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that `PerformActions` registers its target tab as controlled by the
// task.
TEST_F(ActorServiceTest, PerformActionsAddsControlledWebState) {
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
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  ASSERT_FALSE(task->IsControllingWebState(fake_web_state_ptr));

  PerformActions(service, task_id, {MakeSuccessfulActorAction(web_state_id)});

  EXPECT_TRUE(task->IsControllingWebState(fake_web_state_ptr));

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that `CreateActorWebState` always inserts a new blank tab even when the
// initiator shows the NTP or about:blank.
TEST_F(ActorServiceTest,
       CreateActorWebStateAlwaysInsertsNewTabForEmptyInitiator) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ActorTaskId task_id = CreateTask(service);
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  ScopedTestBrowser test_browser(profile_.get());
  WebStateList* web_state_list = test_browser.web_state_list();

  web::WebState* ntp_web_state = test_browser.InsertFakeWebState(
      GURL(kChromeUINewTabURL), /*activate=*/true);
  web::WebState* ntp_actor_tab =
      CreateActorWebState(service, task_id, ntp_web_state);
  ASSERT_NE(nullptr, ntp_actor_tab);
  EXPECT_NE(ntp_web_state, ntp_actor_tab);
  EXPECT_EQ(ntp_actor_tab, web_state_list->GetActiveWebState());
  EXPECT_TRUE(task->IsControllingWebState(ntp_actor_tab));
  EXPECT_FALSE(task->IsControllingWebState(ntp_web_state));

  web::WebState* blank_web_state = test_browser.InsertFakeWebState(
      GURL(url::kAboutBlankURL), /*activate=*/true);
  web::WebState* blank_actor_tab = CreateActorWebState(
      service, task_id, blank_web_state, {.in_background = true});
  ASSERT_NE(nullptr, blank_actor_tab);
  EXPECT_NE(blank_web_state, blank_actor_tab);
  EXPECT_EQ(blank_web_state, web_state_list->GetActiveWebState());
  EXPECT_TRUE(task->IsControllingWebState(blank_actor_tab));
  EXPECT_FALSE(task->IsControllingWebState(blank_web_state));
  EXPECT_EQ(4, web_state_list->count());
}

// Tests that `CreateActorWebState` with `replace_initiator` atomically releases
// the initiator without stopping the task and resets its control state.
TEST_F(ActorServiceTest, CreateActorWebStateReplacesInitiatorWhenRequested) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* initiator = test_browser.InsertFakeWebState(
      GURL("https://initiator.test/"), /*activate=*/true);
  ActorTabHelper::CreateForWebState(initiator);
  ActorTabHelper* initiator_helper = ActorTabHelper::FromWebState(initiator);
  ActorTaskId task_id = CreateTask(service, "Task", initiator);
  ASSERT_EQ(ActorControlState::kActorControlled,
            initiator_helper->GetControlState());

  web::WebState* new_web_state = CreateActorWebState(
      service, task_id, initiator, {.replace_initiator = true});

  ASSERT_NE(nullptr, new_web_state);
  EXPECT_NE(initiator, new_web_state);
  // Drain to verify releasing the initiator did not request stopping the task.
  FlushCurrentSequence();
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  EXPECT_TRUE(task->IsControllingWebState(new_web_state));
  EXPECT_FALSE(task->IsControllingWebState(initiator));
  EXPECT_EQ(ActorControlState::kInactive, initiator_helper->GetControlState());
}

// Tests that `CreateActorWebState` keeps the initiator controlled by default.
TEST_F(ActorServiceTest, CreateActorWebStateKeepsInitiatorByDefault) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ScopedTestBrowser test_browser(profile_.get());
  web::WebState* initiator = test_browser.InsertFakeWebState(
      GURL("https://initiator.test/"), /*activate=*/true);
  ActorTaskId task_id = CreateTask(service, "Task", initiator);

  web::WebState* new_web_state =
      CreateActorWebState(service, task_id, initiator);

  ASSERT_NE(nullptr, new_web_state);
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  EXPECT_TRUE(task->IsControllingWebState(initiator));
  EXPECT_TRUE(task->IsControllingWebState(new_web_state));
}

// Tests that a failed `CreateActorWebState` with `replace_initiator` keeps the
// initiator controlled and does not stop the task.
TEST_F(ActorServiceTest, CreateActorWebStateReplaceFailureKeepsInitiator) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  // Omit `TabInsertionBrowserAgent` so insertion fails.
  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  TestBrowser test_browser(profile_.get());
  browser_list->AddBrowser(&test_browser);
  base::ScopedClosureRunner remove_browser(
      base::BindOnce(&BrowserList::RemoveBrowser,
                     base::Unretained(browser_list), &test_browser));
  auto initiator = std::make_unique<web::FakeWebState>();
  web::WebState* initiator_ptr = initiator.get();
  test_browser.GetWebStateList()->InsertWebState(std::move(initiator));
  ActorTaskId task_id = CreateTask(service, "Task", initiator_ptr);

  EXPECT_EQ(base::unexpected(mojom::ActionResultCode::kNewTabCreationFailed),
            RequestActorWebState(service, task_id, initiator_ptr,
                                 {.replace_initiator = true}));
  EXPECT_EQ(1, test_browser.GetWebStateList()->count());
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  EXPECT_TRUE(task->IsControllingWebState(initiator_ptr));
}

// Tests that `CreateActorWebState` with `replace_initiator` is a no-op for an
// initiator not controlled by the task.
TEST_F(ActorServiceTest,
       CreateActorWebStateReplaceUncontrolledInitiatorIsNoOp) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ScopedTestBrowser test_browser(profile_.get());
  web::WebState* owned = test_browser.InsertFakeWebState();
  web::WebState* uncontrolled =
      test_browser.InsertFakeWebState(GURL("https://other.test/"));
  ActorTaskId task_id = CreateTask(service, "Task", owned);

  web::WebState* new_web_state = CreateActorWebState(
      service, task_id, uncontrolled, {.replace_initiator = true});

  ASSERT_NE(nullptr, new_web_state);
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  EXPECT_TRUE(task->IsControllingWebState(owned));
  EXPECT_TRUE(task->IsControllingWebState(new_web_state));
  EXPECT_FALSE(task->IsControllingWebState(uncontrolled));
}

// Tests that `CreateActorWebState` rejects with
// `kExecutionEngineExistingAction` without opening a tab while an operation is
// pending.
TEST_F(ActorServiceTest, CreateActorWebStateRejectsWhenOperationPending) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ScopedTestBrowser test_browser(profile_.get());
  web::WebState* initiator = test_browser.InsertFakeWebState(
      GURL("https://initiator.test/"), /*activate=*/true);
  ActorTaskId task_id = CreateTask(service, "Task", initiator);

  base::test::TestFuture<PerformActionsResult> act_future;
  service->PerformActions(task_id, {MakeSuccessfulActorAction()}, "First",
                          /*added_writable_mainframe_origins=*/{},
                          act_future.GetCallback());
  base::test::TestFuture<CreateActorWebStateResult> create_future;
  service->CreateActorWebState(task_id, initiator, {.replace_initiator = true},
                               create_future.GetCallback());

  EXPECT_EQ(
      base::unexpected(mojom::ActionResultCode::kExecutionEngineExistingAction),
      create_future.Get());
  EXPECT_EQ(1, test_browser.web_state_list()->count());
  ASSERT_TRUE(act_future.Wait());
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  EXPECT_TRUE(task->IsControllingWebState(initiator));
}

// Tests that `CreateActorWebState` gives the task a new WebState, inserted next
// to the initiator WebState, when the initiator shows a page, and that it
// leaves the initiator out of the task.
TEST_F(ActorServiceTest, CreateActorWebStateInsertsNextToInitiatorWithPage) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ActorTaskId task_id = CreateTask(service);
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  ScopedTestBrowser test_browser(profile_.get());
  WebStateList* web_state_list = test_browser.web_state_list();

  web::WebState* initiator_web_state = test_browser.InsertFakeWebState(
      GURL("https://initiator.test/"), /*activate=*/true);
  test_browser.InsertFakeWebState();

  web::WebState* actor_web_state =
      CreateActorWebState(service, task_id, initiator_web_state);

  ASSERT_NE(nullptr, actor_web_state);
  EXPECT_NE(initiator_web_state, actor_web_state);
  ASSERT_EQ(3, web_state_list->count());
  EXPECT_EQ(initiator_web_state, web_state_list->GetWebStateAt(0));
  EXPECT_EQ(actor_web_state, web_state_list->GetWebStateAt(1));
  EXPECT_EQ(actor_web_state, web_state_list->GetActiveWebState());
  EXPECT_TRUE(task->IsControllingWebState(actor_web_state));
  EXPECT_FALSE(task->IsControllingWebState(initiator_web_state));
}

// Tests that `CreateActorWebState` inserts the new WebState in background right
// after the pinned WebStates when the initiator is pinned, and keeps the
// initiator active.
TEST_F(ActorServiceTest,
       CreateActorWebStateInsertsAfterPinnedWebStatesInBackground) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ActorTaskId task_id = CreateTask(service);
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  ScopedTestBrowser test_browser(profile_.get());
  WebStateList* web_state_list = test_browser.web_state_list();

  web_state_list->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::AtIndex(0).Pinned().Activate());
  web::WebState* initiator_web_state = web_state_list->GetWebStateAt(0);
  web_state_list->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::AtIndex(1).Pinned());
  test_browser.InsertFakeWebState();

  web::WebState* actor_web_state = CreateActorWebState(
      service, task_id, initiator_web_state, {.in_background = true});

  ASSERT_NE(nullptr, actor_web_state);
  ASSERT_EQ(4, web_state_list->count());
  EXPECT_EQ(actor_web_state, web_state_list->GetWebStateAt(2));
  EXPECT_EQ(initiator_web_state, web_state_list->GetActiveWebState());
  EXPECT_TRUE(task->IsControllingWebState(actor_web_state));
  // The tab loads although it is not displayed, so that the task can act on
  // it.
  EXPECT_TRUE(actor_web_state->IsLoading());
}

// Tests that `CreateActorWebState` only activates the new WebState once the
// task controls it, so that the actor overlay is not hidden then shown again.
TEST_F(ActorServiceTest, CreateActorWebStateActivatesControlledWebState) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ActorTaskId task_id = CreateTask(service);
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  ScopedTestBrowser test_browser(profile_.get());
  WebStateList* web_state_list = test_browser.web_state_list();

  web::WebState* initiator_web_state = test_browser.InsertFakeWebState(
      GURL("https://initiator.test/"), /*activate=*/true);

  ActivationRecorder recorder(
      web_state_list, base::BindLambdaForTesting([&](web::WebState* web_state) {
        return task->IsControllingWebState(web_state);
      }));
  web::WebState* actor_web_state =
      CreateActorWebState(service, task_id, initiator_web_state);

  EXPECT_NE(nullptr, actor_web_state);
  EXPECT_EQ(actor_web_state, web_state_list->GetActiveWebState());
  EXPECT_THAT(recorder.activations(), testing::ElementsAre(true));
}

// Tests that `CreateActorWebState` inserts the new WebState in the tab group
// of the initiator WebState, also when the initiator is the last tab of the
// group.
TEST_F(ActorServiceTest, CreateActorWebStateJoinsTabGroupOfInitiator) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ActorTaskId task_id = CreateTask(service);
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  ScopedTestBrowser test_browser(profile_.get());
  WebStateList* web_state_list = test_browser.web_state_list();

  test_browser.InsertFakeWebState();
  web::WebState* initiator_web_state = test_browser.InsertFakeWebState(
      GURL("https://initiator.test/"), /*activate=*/true);
  test_browser.InsertFakeWebState();
  const TabGroup* group = web_state_list->CreateGroup(
      {0, 1},
      tab_groups::TabGroupVisualData(u"group",
                                     tab_groups::TabGroupColorId::kGrey),
      tab_groups::TabGroupId::GenerateNew());
  ASSERT_EQ(group, web_state_list->GetGroupOfWebStateAt(1));
  ASSERT_EQ(nullptr, web_state_list->GetGroupOfWebStateAt(2));

  web::WebState* actor_web_state =
      CreateActorWebState(service, task_id, initiator_web_state);

  EXPECT_NE(nullptr, actor_web_state);
  ASSERT_EQ(4, web_state_list->count());
  EXPECT_EQ(actor_web_state, web_state_list->GetWebStateAt(2));
  EXPECT_EQ(group, web_state_list->GetGroupOfWebStateAt(2));
  EXPECT_EQ(nullptr, web_state_list->GetGroupOfWebStateAt(3));
}

// Tests that `CreateActorWebState` inserts a new tab without claiming or
// releasing a blank initiator controlled by another task or the same task.
TEST_F(ActorServiceTest, CreateActorWebStateDoesNotReuseControlledInitiator) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ActorTaskId task_id = CreateTask(service);
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  ScopedTestBrowser test_browser(profile_.get());
  WebStateList* web_state_list = test_browser.web_state_list();
  ActorTaskId other_task_id = CreateTask(service, "Other Task");
  ActorTask* other_task = GetTask(service, other_task_id);
  ASSERT_NE(nullptr, other_task);

  web::WebState* blank_web_state =
      test_browser.InsertFakeWebState(GURL(url::kAboutBlankURL));
  AddControlledWebState(service, other_task_id, blank_web_state);

  web::WebState* actor_web_state =
      CreateActorWebState(service, task_id, blank_web_state);

  EXPECT_NE(nullptr, actor_web_state);
  EXPECT_NE(blank_web_state, actor_web_state);
  EXPECT_EQ(2, web_state_list->count());
  EXPECT_FALSE(task->IsControllingWebState(blank_web_state));
  EXPECT_TRUE(other_task->IsControllingWebState(blank_web_state));

  // The task asks for another tab from the one it controls.
  web::WebState* second_actor_web_state =
      CreateActorWebState(service, other_task_id, blank_web_state);

  EXPECT_NE(nullptr, second_actor_web_state);
  EXPECT_NE(blank_web_state, second_actor_web_state);
  EXPECT_EQ(3, web_state_list->count());
  EXPECT_TRUE(other_task->IsControllingWebState(blank_web_state));
}

// Tests that `CreateActorWebState` fails without an active task, or without an
// initiator WebState in a window of the profile.
TEST_F(ActorServiceTest, CreateActorWebStateFailsWithoutTaskOrInitiator) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ActorTaskId task_id = CreateTask(service);
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  ScopedTestBrowser test_browser(profile_.get());
  WebStateList* web_state_list = test_browser.web_state_list();

  web::WebState* web_state = test_browser.InsertFakeWebState();
  web::FakeWebState detached_web_state;

  EXPECT_EQ(base::unexpected(mojom::ActionResultCode::kTaskWentAway),
            RequestActorWebState(service, kUnknownTaskId, web_state));
  EXPECT_EQ(base::unexpected(mojom::ActionResultCode::kNewTabCreationFailed),
            RequestActorWebState(service, task_id, nullptr));
  EXPECT_EQ(base::unexpected(mojom::ActionResultCode::kNewTabCreationFailed),
            RequestActorWebState(service, task_id, &detached_web_state));
  EXPECT_EQ(1, web_state_list->count());
  EXPECT_FALSE(task->IsControllingWebState(web_state));
}

// Tests that `CreateActorWebState` replies `kTaskWentAway`, without opening a
// tab, when the task is stopped before the command runs.
TEST_F(ActorServiceTest, CreateActorWebStateRepliesTaskWentAwayWhenStopped) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ActorTaskId task_id = CreateTask(service);
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  ScopedTestBrowser test_browser(profile_.get());
  WebStateList* web_state_list = test_browser.web_state_list();

  web::WebState* initiator_web_state =
      test_browser.InsertFakeWebState(GURL("https://initiator.test/"));

  base::test::TestFuture<CreateActorWebStateResult> future;
  service->CreateActorWebState(task_id, initiator_web_state, {},
                               future.GetCallback());
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);

  EXPECT_EQ(base::unexpected(mojom::ActionResultCode::kTaskWentAway),
            future.Get());
  EXPECT_EQ(1, web_state_list->count());
}

// Tests that `CreateActorWebState` replies `kTaskPaused`, without opening a
// tab, when the user paused the task: its next actions are skipped.
TEST_F(ActorServiceTest, CreateActorWebStateRepliesTaskPausedWhenPaused) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ActorTaskId task_id = CreateTask(service);
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  ScopedTestBrowser test_browser(profile_.get());
  WebStateList* web_state_list = test_browser.web_state_list();

  web::WebState* initiator_web_state = test_browser.InsertFakeWebState(
      GURL("https://initiator.test/"), /*activate=*/true);
  AddControlledWebState(service, task_id, initiator_web_state);

  service->PauseTask(task_id);

  EXPECT_EQ(base::unexpected(mojom::ActionResultCode::kTaskPaused),
            RequestActorWebState(service, task_id, initiator_web_state));
  EXPECT_EQ(1, web_state_list->count());
  EXPECT_EQ(std::optional(ActorTaskState::kPausedByUser),
            service->GetActiveTaskState());
}

// Tests that `CreateActorWebState` fails closed, without opening a tab, when
// the policy checker of the task was destroyed.
TEST_F(ActorServiceTest, CreateActorWebStateFailsClosedWithoutPolicyChecker) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  auto policy_checker =
      std::make_unique<FakeEnterprisePolicyChecker>(/*can_act_on_web=*/true);
  ActorTaskId task_id =
      CreateTaskWithPolicyChecker(service, policy_checker->GetWeakPtr());
  ScopedTestBrowser test_browser(profile_.get());
  web::WebState* initiator_web_state =
      test_browser.InsertFakeWebState(GURL("https://initiator.test/"));

  policy_checker.reset();

  EXPECT_EQ(base::unexpected(
                mojom::ActionResultCode::kActionsBlockedByEnterprisePolicy),
            RequestActorWebState(service, task_id, initiator_web_state));
  EXPECT_EQ(1, test_browser.web_state_list()->count());
}

// Tests that `CreateActorWebState` fails for an initiator WebState in an
// incognito window, as the task is not allowed to act there, also when the
// WebState shows no page.
TEST_F(ActorServiceTest, CreateActorWebStateFailsWithIncognitoInitiator) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ActorTaskId task_id = CreateTask(service);
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  ScopedTestBrowser incognito_browser(profile_->GetOffTheRecordProfile());
  WebStateList* web_state_list = incognito_browser.web_state_list();

  web::WebState* web_state =
      incognito_browser.InsertFakeWebState(GURL(url::kAboutBlankURL));

  EXPECT_EQ(base::unexpected(mojom::ActionResultCode::kNewTabCreationFailed),
            RequestActorWebState(service, task_id, web_state));
  EXPECT_EQ(1, web_state_list->count());
  EXPECT_FALSE(task->IsControllingWebState(web_state));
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
  web::WebState* fake_web_state_ptr = fake_web_state.get();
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
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  EXPECT_FALSE(task->IsControllingWebState(fake_web_state_ptr));

  const PerformActionsResult& second_result = second_future.Get();
  ASSERT_EQ(1u, second_result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kExecutionEngineExistingAction,
            second_result.action_results[0].tool_result.code());
  EXPECT_FALSE(task->IsControllingWebState(fake_web_state_ptr));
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
  web::WebState* fake_web_state_ptr = fake_web_state.get();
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
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  EXPECT_FALSE(task->IsControllingWebState(fake_web_state_ptr));
  EXPECT_FALSE(interrupt_future.IsReady());

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that `CreateTask` fails closed without lifecycle notifications when
// `initial_web_state` is already controlled by another active task.
TEST_F(ActorServiceTest,
       CreateTaskRefusesTabOfAnotherTaskWithoutLifecycleNotifications) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* web_state = test_browser.InsertFakeWebState();
  EXPECT_TRUE(service->GetTaskControllingWebStateForTesting(nullptr).is_null());
  EXPECT_TRUE(
      service->GetTaskControllingWebStateForTesting(web_state).is_null());

  const ActorTaskId first_task_id = CreateTask(service, "First", web_state);
  EXPECT_EQ(first_task_id,
            service->GetTaskControllingWebStateForTesting(web_state));

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(observer);

  base::test::TestFuture<ActorTaskId, bool> second_future;
  const ActorTaskId second_task_id = EnqueueCreateTask(
      service, "Second", second_future.GetCallback(), web_state);
  const auto [created_id, success] = second_future.Take();
  EXPECT_EQ(second_task_id, created_id);
  EXPECT_FALSE(success);
  // Drain to verify no stray lifecycle notifications arrive.
  FlushCurrentSequence();
  EXPECT_FALSE(HasTask(service, second_task_id));
  EXPECT_EQ(0, observer.startedCount);
  EXPECT_EQ(0, observer.stoppedCount);
  EXPECT_EQ(first_task_id,
            service->GetTaskControllingWebStateForTesting(web_state));
  EXPECT_TRUE(HasJournalEntryWithDetail(
      *GetJournal(service), "ActorService::CreateTask", "error",
      "Tab already controlled by another task"));
  EXPECT_TRUE(HasJournalEntryWithDetail(
      *GetJournal(service), "ActorService::CreateTask", "existing_task_id",
      base::ToString(first_task_id.value())));

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests that when two same-turn `CreateTask` calls target the same
// `initial_web_state`, the first wins and the second fails closed.
TEST_F(ActorServiceTest, SameTurnCreateTasks_FirstWins) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* web_state = test_browser.InsertFakeWebState();

  base::test::TestFuture<ActorTaskId, bool> first_future;
  const ActorTaskId first_task_id = EnqueueCreateTask(
      service, "First", first_future.GetCallback(), web_state);
  base::test::TestFuture<ActorTaskId, bool> second_future;
  const ActorTaskId second_task_id = EnqueueCreateTask(
      service, "Second", second_future.GetCallback(), web_state);

  const auto [first_id, first_created] = first_future.Take();
  const auto [second_id, second_created] = second_future.Take();
  EXPECT_EQ(first_task_id, first_id);
  EXPECT_TRUE(first_created);
  EXPECT_EQ(second_task_id, second_id);
  EXPECT_FALSE(second_created);
  EXPECT_EQ(first_task_id,
            service->GetTaskControllingWebStateForTesting(web_state));
  EXPECT_FALSE(HasTask(service, second_task_id));
  EXPECT_TRUE(HasJournalEntryWithDetail(
      *GetJournal(service), "ActorService::CreateTask", "error",
      "Tab already controlled by another task"));
}

// Tests that a task keeps its tab while its stop is queued, releases it once
// `ActorTask::Stop()` runs (before deferred destruction), and allows a later
// `CreateTask` to claim it.
TEST_F(ActorServiceTest, TabIsFreeOnceTaskStops) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* web_state = test_browser.InsertFakeWebState();
  ActorTabHelper::CreateForWebState(web_state);
  ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(web_state);
  const ActorTaskId first_task_id = CreateTask(service, "First", web_state);

  base::test::TestFuture<ActorTaskId, bool> before_stop_future;
  const ActorTaskId before_stop_task_id = EnqueueCreateTask(
      service, "BeforeStop", before_stop_future.GetCallback(), web_state);
  service->StopTask(first_task_id, ActorTaskStoppedReason::kStoppedByUser);
  EXPECT_EQ(first_task_id,
            service->GetTaskControllingWebStateForTesting(web_state));

  // `DoStopTask()` releases the tab and moves the entry to
  // `pending_delete_tasks_` synchronously while posting `FinishStoppedTask()`,
  // so the tab is already free while `HasTask()` is still true right after
  // `RunAlreadyPostedTasks()`. Check before spinning the loop via `Get()`.
  RunAlreadyPostedTasks();
  ASSERT_EQ(nullptr, GetTask(service, first_task_id));
  ASSERT_TRUE(HasTask(service, first_task_id));
  EXPECT_TRUE(
      service->GetTaskControllingWebStateForTesting(web_state).is_null());
  EXPECT_FALSE(before_stop_future.Get<1>());
  EXPECT_FALSE(HasTask(service, before_stop_task_id));

  // A `CreateTask` queued after runs after `FinishStoppedTask` in FIFO order.
  const ActorTaskId second_task_id = CreateTask(service, "Second", web_state);
  EXPECT_EQ(second_task_id,
            service->GetTaskControllingWebStateForTesting(web_state));
  EXPECT_EQ(ActorControlState::kActorControlled, tab_helper->GetControlState());
  EXPECT_FALSE(HasTask(service, first_task_id));
}

// Tests that lifecycle stop observers find the stopped task's tab free and can
// immediately enqueue a new task on it.
TEST_F(ActorServiceTest, TaskLifecycleStopFindsTabFree) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* web_state = test_browser.InsertFakeWebState();
  ActorTabHelper::CreateForWebState(web_state);
  ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(web_state);
  const ActorTaskId first_task_id = CreateTask(service, "First", web_state);

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  __block bool tab_free = false;
  base::test::TestFuture<ActorTaskId, bool> second_future;
  base::test::TestFuture<ActorTaskId, bool>* second_future_ptr = &second_future;
  observer.onStop = ^(ActorTaskId) {
    tab_free =
        service->GetTaskControllingWebStateForTesting(web_state).is_null();
    EnqueueCreateTask(service, "Second", second_future_ptr->GetCallback(),
                      web_state);
  };
  service->AddTaskLifecycleObserver(observer);

  service->StopTask(first_task_id, ActorTaskStoppedReason::kStoppedByUser);
  // `OnTaskStopped()` releases the tab synchronously before posting
  // `NotifyTaskStopped()` ahead of `FinishStoppedTask()`, so the tab is already
  // free in `onStop` and the queued `CreateTask` runs after
  // `FinishStoppedTask()`.
  EXPECT_TRUE(std::get<1>(second_future.Take()));
  EXPECT_TRUE(tab_free);
  EXPECT_FALSE(HasTask(service, first_task_id));
  EXPECT_EQ(ActorControlState::kActorControlled, tab_helper->GetControlState());

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests that `PerformActions` targeting a tab controlled by another task is
// rejected with `kTabOwnedByAnotherTask` without adding any of its targets or
// granting writable mainframe origins.
TEST_F(ActorServiceTest, PerformActionsOnTabOfAnotherTaskIsRejected) {
  base::test::ScopedFeatureList origin_gating_feature;
  origin_gating_feature.InitAndEnableFeature(kActorOriginGating);

  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* owned_web_state =
      test_browser.InsertFakeWebState(GURL("https://safe.com"));
  web::FakeWebState* free_web_state = test_browser.InsertFakeWebState();
  web::FakeWebState* contested_web_state = test_browser.InsertFakeWebState();
  const ActorTaskId first_task_id =
      CreateTask(service, "First", contested_web_state);
  const ActorTaskId second_task_id =
      CreateTask(service, "Second", owned_web_state);

  const PerformActionsResult result = PerformActions(
      service, second_task_id,
      {MakeSuccessfulActorAction(free_web_state->GetUniqueIdentifier()),
       MakeSuccessfulActorAction(contested_web_state->GetUniqueIdentifier())},
      "Update", {url::Origin::Create(GURL("https://granted.com"))});

  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTabOwnedByAnotherTask,
            result.action_results[0].tool_result.code());
  EXPECT_TRUE(result.page_contexts.empty());
  ActorTask* second_task = GetTask(service, second_task_id);
  ASSERT_NE(nullptr, second_task);
  EXPECT_FALSE(second_task->IsControllingWebState(free_web_state));
  EXPECT_FALSE(second_task->IsControllingWebState(contested_web_state));
  EXPECT_EQ(first_task_id,
            service->GetTaskControllingWebStateForTesting(contested_web_state));
  EXPECT_TRUE(HasJournalEntryWithDetail(
      *GetJournal(service), "ActorService::PerformActions", "error",
      base::StringPrintf(
          "Act rejected with mojom::ActionResultCode[%d]",
          std::to_underlying(
              mojom::ActionResultCode::kTabOwnedByAnotherTask))));

  // Verify writable mainframe origins were not granted on rejection.
  NSURLResponse* response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://granted.com/page"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;
  owned_web_state->ShouldAllowResponse(
      response,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      decision_future.GetCallback());
  EXPECT_TRUE(decision_future.Get().ShouldCancelNavigation());
}

// Tests same-turn FIFO handoff between `StopTask` and `PerformActions`: an act
// queued ahead of the stop is rejected with `kTabOwnedByAnotherTask`, while an
// act enqueued after `StopTask` runs after the tab is released and succeeds.
TEST_F(ActorServiceTest,
       StopTask_ThenSameTurnPerformActions_TransfersTabOwnership) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* web_state = test_browser.InsertFakeWebState();
  const web::WebStateID web_state_id = web_state->GetUniqueIdentifier();
  const ActorTaskId first_task_id = CreateTask(service, "First", web_state);
  const ActorTaskId second_task_id = CreateTask(service, "Second");

  base::test::TestFuture<PerformActionsResult> before_stop_future;
  service->PerformActions(second_task_id,
                          {MakeSuccessfulActorAction(web_state_id)}, "Before",
                          /*added_writable_mainframe_origins=*/{},
                          before_stop_future.GetCallback());
  service->StopTask(first_task_id, ActorTaskStoppedReason::kStoppedByUser);
  base::test::TestFuture<PerformActionsResult> after_stop_future;
  service->PerformActions(
      second_task_id, {MakeSuccessfulActorAction(web_state_id)}, "After",
      /*added_writable_mainframe_origins=*/{}, after_stop_future.GetCallback());

  const PerformActionsResult& before_result = before_stop_future.Get();
  ASSERT_EQ(1u, before_result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTabOwnedByAnotherTask,
            before_result.action_results[0].tool_result.code());

  const PerformActionsResult& after_result = after_stop_future.Get();
  ASSERT_EQ(1u, after_result.action_results.size());
  EXPECT_TRUE(after_result.action_results[0].tool_result.IsOk());
  EXPECT_EQ(second_task_id,
            service->GetTaskControllingWebStateForTesting(web_state));
}

// Tests that a paused task retains ownership of its tab for both `CreateTask`
// and `PerformActions`.
TEST_F(ActorServiceTest, PausedTaskRetainsTabOwnership) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* web_state = test_browser.InsertFakeWebState();
  ActorTabHelper::CreateForWebState(web_state);
  const ActorTaskId first_task_id = CreateTask(service, "First", web_state);
  service->PauseTask(first_task_id);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return service->GetActiveTaskState() == ActorTaskState::kPausedByUser;
  }));
  EXPECT_FALSE(ActorTabHelper::IsActorControlled(web_state));

  base::test::TestFuture<ActorTaskId, bool> create_future;
  EnqueueCreateTask(service, "Second", create_future.GetCallback(), web_state);
  EXPECT_FALSE(create_future.Get<1>());

  const ActorTaskId third_task_id = CreateTask(service, "Third");
  const PerformActionsResult result = PerformActions(
      service, third_task_id,
      {MakeSuccessfulActorAction(web_state->GetUniqueIdentifier())});
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTabOwnedByAnotherTask,
            result.action_results[0].tool_result.code());
  EXPECT_EQ(first_task_id,
            service->GetTaskControllingWebStateForTesting(web_state));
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
  RecordingJournalObserver journal_observer(*GetJournal(service));

  ActorTaskId task_id = CreateTask(service);

  optimization_guide::proto::Action action;
  action.mutable_wait()->set_wait_time_ms(0);
  std::vector<optimization_guide::proto::Action> actions = {action};

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, actions, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  PerformActionsResult result = future.Take();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kOk,
            result.action_results[0].tool_result.code());

  std::vector<const mojom::JournalEntry*> entries =
      journal_observer.EntriesNamed("PerformActions");
  ASSERT_EQ(1u, entries.size());
  EXPECT_EQ("chrome_intelligence_proto_features.Actions",
            FindJournalDetail(*entries[0], "proto_type"));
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

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  web::FakeWebState* fake_web_state_ptr = fake_web_state.get();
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

  // Wait until the task has deferred the completion callback on the page load.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsWaitingForPageLoads(service, task_id); }));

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

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  web::FakeWebState* fake_web_state_ptr = fake_web_state.get();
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
  SwapMockTask(service, task_id, "Test Task", &stop_called);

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

  ActorTaskId task_id = EnqueueCreateTask(service);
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

  ActorTaskId task_id = EnqueueCreateTask(service, "Active Task");
  // Run `DoCreateTask()` so the task is active and its start notification is
  // queued, not yet delivered.
  RunAlreadyPostedTasks();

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

  EnqueueCreateTask(service);
  // Run creation so the start notification is queued before removing the
  // observer.
  RunAlreadyPostedTasks();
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

  ActorTaskId task_id = EnqueueCreateTask(service);
  EXPECT_EQ(0, observer.startedCount);

  // Run `DoCreateTask()`, which posts the start notification.
  RunAlreadyPostedTasks();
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

// Tests that a task stopped after creation ran, but before its start
// notification is delivered, is reported as started before it is reported as
// stopped, and rejects adding task-scoped observers once stopping.
TEST_F(ActorServiceTest, TaskLifecycleStartDeliveredBeforeStop) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(observer);

  FakeActorServiceTaskUpdatesObserver* updates_observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  __block bool add_updates_observer_result = true;
  observer.onStart = ^(ActorTaskId started_task_id) {
    add_updates_observer_result =
        service->AddTaskUpdatesObserver(started_task_id, updates_observer);
  };

  ActorTaskId task_id = EnqueueCreateTask(service);
  // Run `DoCreateTask()` so the task is active and its start notification is
  // queued, not yet delivered.
  RunAlreadyPostedTasks();
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  FlushCurrentSequence();
  EXPECT_EQ(1, observer.stoppedCount);
  EXPECT_EQ(1, observer.startedCountAtStop);
  EXPECT_EQ(1, observer.startedCount);
  EXPECT_FALSE(add_updates_observer_result);

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests that a task-scoped observer cannot be added once a stop is enqueued.
TEST_F(ActorServiceTest, TaskScopedObserverRejectedAfterStop) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);

  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  EXPECT_FALSE(service->AddTaskUpdatesObserver(task_id, observer));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, task_id); }));
  EXPECT_EQ(0, observer.registeredCount);
  EXPECT_TRUE([observer states].empty());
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

// Tests that non-stop commands run in FIFO call order.
TEST_F(ActorServiceTest, CommandsRunInCallOrder) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  ASSERT_TRUE(service->AddTaskUpdatesObserver(task_id, observer));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.registeredCount == 1; }));
  const size_t base_count = [observer states].size();

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  service->PauseTask(task_id);
  service->ResumeTask(task_id);

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().action_results.empty());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return [observer states].size() >= base_count + 4; }));

  const std::vector<ActorTaskState> expected_states = {
      ActorTaskState::kActing, ActorTaskState::kReflecting,
      ActorTaskState::kPausedByUser, ActorTaskState::kReflecting};
  const std::vector<ActorTaskState>& states = [observer states];
  EXPECT_EQ(expected_states, std::vector<ActorTaskState>(
                                 states.begin() + base_count, states.end()));
}

// Tests that `StopTask` preemptively cancels a queued `PerformActions` so it
// replies `kTaskWentAway` without executing actions or logging
// `PerformActions`.
TEST_F(ActorServiceTest, StopTaskCancelsQueuedPerformActionsWithoutExecuting) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  RecordingJournalObserver journal_observer(*GetJournal(service));

  ActorTaskId task_id = CreateTask(service);
  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  ASSERT_TRUE(service->AddTaskUpdatesObserver(task_id, observer));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.registeredCount == 1; }));
  const size_t base_count = [observer states].size();

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {MakeSuccessfulActorAction()}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  EXPECT_EQ(std::nullopt, service->GetActiveTaskState());

  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            result.action_results[0].tool_result.code());
  EXPECT_TRUE(result.page_contexts.empty());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    const std::vector<ActorTaskState>& states = [observer states];
    return !states.empty() && states.back() == ActorTaskState::kCancelled &&
           !HasTask(service, task_id);
  }));

  const std::vector<ActorTaskState> expected_states = {
      ActorTaskState::kCancelled};
  const std::vector<ActorTaskState>& states = [observer states];
  EXPECT_EQ(expected_states, std::vector<ActorTaskState>(
                                 states.begin() + base_count, states.end()));
  EXPECT_TRUE(journal_observer.EntriesNamed("PerformActions").empty());
}

// Tests that `StopTask` preemptively cancels a queued `InterruptTask` so it
// replies `kTaskWentAway` without prompting the intervention delegate.
TEST_F(ActorServiceTest, StopTaskCancelsQueuedInterruptWithoutPrompting) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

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
      base::test::RunUntil([&]() { return !HasTask(service, task_id); }));
  EXPECT_FALSE(delegate.requestConfirmationCalled);
}

// Tests that `StopTask()` cancels queued `PauseTask()` and `ResumeTask()`
// commands so observers never see a `kPausedByUser` transition.
TEST_F(ActorServiceTest, StopTaskCancelsQueuedPauseAndResume) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  ASSERT_TRUE(service->AddTaskUpdatesObserver(task_id, observer));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.registeredCount == 1; }));

  service->PauseTask(task_id);
  service->ResumeTask(task_id);
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  // Pause/resume enqueued after `StopTask()` are also dropped.
  service->PauseTask(task_id);
  service->ResumeTask(task_id);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, task_id); }));
  EXPECT_THAT([observer states],
              testing::ElementsAre(ActorTaskState::kCancelled));
}

// Tests that `PerformActions` and `InterruptTask` calls issued before and
// after `StopTask()` receive their `kTaskWentAway` replies in FIFO call order.
TEST_F(ActorServiceTest, StopTaskPreservesReplyOrderAcrossBeforeAndAfterCalls) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  {
    ActorTaskId task_id = CreateTask(service);
    ReplyOrderRecorder recorder(/*expected_count=*/2);
    base::RepeatingCallback<void(std::string)> record = recorder.Callback();

    service->PerformActions(task_id, {}, "Before",
                            /*added_writable_mainframe_origins=*/{},
                            MakeTaskWentAwayActCallback(record, "before"));
    service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
    service->PerformActions(task_id, {}, "After",
                            /*added_writable_mainframe_origins=*/{},
                            MakeTaskWentAwayActCallback(record, "after"));

    ASSERT_TRUE(recorder.Wait());
    EXPECT_EQ(recorder.order(), (std::vector<std::string>{"before", "after"}));
  }

  {
    ActorTaskId task_id = CreateTask(service);
    ReplyOrderRecorder recorder(/*expected_count=*/2);
    base::RepeatingCallback<void(std::string)> record = recorder.Callback();

    service->InterruptTask(task_id, MakeConfirmationInterrupt("Before"),
                           MakeTaskWentAwayInterruptCallback(record, "before"));
    service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
    service->InterruptTask(task_id, MakeConfirmationInterrupt("After"),
                           MakeTaskWentAwayInterruptCallback(record, "after"));

    ASSERT_TRUE(recorder.Wait());
    EXPECT_EQ(recorder.order(), (std::vector<std::string>{"before", "after"}));
  }
}

// Tests that when `StopTask()` preempts an in-flight operation with queued
// requests ahead of it and follow-up requests after it, all `kTaskWentAway`
// replies are delivered in strict FIFO call order.
TEST_F(ActorServiceTest,
       StopTaskPreservesReplyOrderAcrossInFlightQueuedAndAfterCalls) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  web::FakeWebState web_state;
  web_state.SetLoading(true);
  AddControlledWebState(service, task_id, &web_state);

  ReplyOrderRecorder recorder(/*expected_count=*/5);
  base::RepeatingCallback<void(std::string)> record = recorder.Callback();

  // Start an in-flight `PerformActions` blocked on page load.
  service->PerformActions(task_id, {}, "InFlight",
                          /*added_writable_mainframe_origins=*/{},
                          MakeTaskWentAwayActCallback(record, "in_flight"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return service->GetActiveTaskState() == ActorTaskState::kActing;
  }));

  // Queue follow-up act and interrupt commands before stopping.
  service->PerformActions(task_id, {}, "QueuedAct",
                          /*added_writable_mainframe_origins=*/{},
                          MakeTaskWentAwayActCallback(record, "queued_act"));
  service->InterruptTask(
      task_id, MakeConfirmationInterrupt("QueuedInterrupt"),
      MakeTaskWentAwayInterruptCallback(record, "queued_interrupt"));

  // Stop the task, then issue post-stop act and interrupt calls before
  // `DoStopTask()` runs.
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);

  service->PerformActions(task_id, {}, "AfterAct",
                          /*added_writable_mainframe_origins=*/{},
                          MakeTaskWentAwayActCallback(record, "after_act"));
  service->InterruptTask(
      task_id, MakeConfirmationInterrupt("AfterInterrupt"),
      MakeTaskWentAwayInterruptCallback(record, "after_interrupt"));

  ASSERT_TRUE(recorder.Wait());
  EXPECT_EQ(recorder.order(), (std::vector<std::string>{
                                  "in_flight", "queued_act", "queued_interrupt",
                                  "after_act", "after_interrupt"}));
}

// Tests that `StopTask()` overrides an already-posted
// `kExecutionEngineExistingAction` rejection with `kTaskWentAway`.
TEST_F(ActorServiceTest, StopTaskOverridesPostedExistingActionRejection) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  web::FakeWebState web_state;
  web_state.SetLoading(true);
  AddControlledWebState(service, task_id, &web_state);

  base::test::TestFuture<PerformActionsResult> first_future;
  service->PerformActions(task_id, {}, "First",
                          /*added_writable_mainframe_origins=*/{},
                          first_future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return service->GetActiveTaskState() == ActorTaskState::kActing;
  }));

  base::test::TestFuture<PerformActionsResult> second_future;
  service->PerformActions(task_id, {}, "Second",
                          /*added_writable_mainframe_origins=*/{},
                          second_future.GetCallback());
  // Run `DoPerformActions` for the second request so its rejection is posted
  // to `DeliverTaskReply`, then stop before that reply runs.
  RunAlreadyPostedTasks();
  ASSERT_FALSE(second_future.IsReady());
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);

  ASSERT_EQ(1u, second_future.Get().action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            second_future.Get().action_results[0].tool_result.code());
  ASSERT_EQ(1u, first_future.Get().action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            first_future.Get().action_results[0].tool_result.code());
}

// Tests that `GetWeakTaskBackgroundWorkers()` excludes a stopping task
// synchronously as soon as `StopTask()` returns.
TEST_F(ActorServiceTest,
       GetWeakTaskBackgroundWorkersExcludesStoppingTaskImmediately) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId first_task_id = CreateTask(service, "First");
  ActorTaskId second_task_id = CreateTask(service, "Second");
  ASSERT_EQ(2u, service->GetWeakTaskBackgroundWorkers().size());

  service->StopTask(first_task_id, ActorTaskStoppedReason::kStoppedByUser);
  std::vector<base::WeakPtr<ActorTaskBackgroundWorker>> workers =
      service->GetWeakTaskBackgroundWorkers();
  ASSERT_EQ(1u, workers.size());
  ASSERT_TRUE(workers[0]);
  EXPECT_EQ(second_task_id, workers[0]->task_id());

  service->StopTask(second_task_id, ActorTaskStoppedReason::kStoppedByUser);
  EXPECT_TRUE(service->GetWeakTaskBackgroundWorkers().empty());
}

// Tests that `GetActiveTaskState()` immediately falls back to an older active
// task when the most recently created task is marked stopping.
TEST_F(ActorServiceTest, GetActiveTaskStateSkipsStoppingTask) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId first_task_id = CreateTask(service, "First");
  service->PauseTask(first_task_id);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return service->GetActiveTaskState() == ActorTaskState::kPausedByUser;
  }));

  ActorTaskId second_task_id = CreateTask(service, "Second");
  ASSERT_EQ(ActorTaskState::kInit, service->GetActiveTaskState());

  service->StopTask(second_task_id, ActorTaskStoppedReason::kStoppedByUser);
  EXPECT_EQ(ActorTaskState::kPausedByUser, service->GetActiveTaskState());
}

// Tests that clearing the intervention delegate or navigation confirmation
// callback still takes effect on a stopping task before `DoStopTask()` runs,
// while non-null registrations are ignored.
TEST_F(ActorServiceTest,
       ClearingDelegateAndNavigationCallbackAppliesWhileTaskIsStopping) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  web::FakeWebState web_state;
  web_state.SetLoading(true);
  AddControlledWebState(service, task_id, &web_state);

  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  bool origin_critic_called = false;
  NavigationConfirmationCallback nav_callback = base::BindLambdaForTesting(
      [&](const url::Origin& origin,
          NavigationConfirmationDecisionCallback decision_callback) {
        origin_critic_called = true;
        std::move(decision_callback).Run(true);
      });
  service->SetNavigationConfirmationCallback(task_id, nav_callback);

  // Drive the task into `kActing` so navigation confirmations would be
  // accepted if the delegate/callback remained attached.
  base::test::TestFuture<PerformActionsResult> act_future;
  service->PerformActions(task_id, {}, "Acting",
                          /*added_writable_mainframe_origins=*/{},
                          act_future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return service->GetActiveTaskState() == ActorTaskState::kActing;
  }));

  ActorTask* raw_task = GetTask(service, task_id);
  ASSERT_NE(nullptr, raw_task);

  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  ASSERT_EQ(std::nullopt, service->GetActiveTaskState());

  // Clearing delegate and callback must apply immediately even while stopping.
  service->SetTaskInterventionDelegate(task_id, nil);
  service->SetNavigationConfirmationCallback(task_id, {});

  // Non-null re-registrations while stopping must be ignored.
  service->SetTaskInterventionDelegate(task_id, delegate);
  service->SetNavigationConfirmationCallback(task_id, nav_callback);

  base::test::TestFuture<UserConfirmationDialogDecision> user_decision;
  raw_task->RequestUserConfirmationForNavigation(
      url::Origin::Create(GURL("https://www.airline.com")),
      /*for_blocklisted_origin=*/true, user_decision.GetCallback());
  ASSERT_TRUE(user_decision.IsReady());
  EXPECT_EQ(UserConfirmationDialogDecision::kDenied, user_decision.Get());
  EXPECT_FALSE(delegate.requestNavigationConfirmationCalled);

  base::test::TestFuture<bool> model_decision;
  raw_task->ConfirmNavigationToOrigin(
      url::Origin::Create(GURL("https://www.airline.com")),
      model_decision.GetCallback());
  ASSERT_TRUE(model_decision.IsReady());
  EXPECT_FALSE(model_decision.Get());
  EXPECT_FALSE(origin_critic_called);

  const PerformActionsResult& act_result = act_future.Get();
  ASSERT_EQ(1u, act_result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            act_result.action_results[0].tool_result.code());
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

// Tests that a command for an unknown task replies asynchronously with
// `kTaskWentAway`.
TEST_F(ActorServiceTest, CommandForUnknownTaskRepliesAsynchronously) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(kUnknownTaskId, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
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

  ActorTaskId task_id = CreateTask(service);
  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  service->Shutdown();
  // Drain the sequence: dropped work has no observable effect to wait on.
  FlushCurrentSequence();

  EXPECT_FALSE(future.IsReady());
}

// Tests that `Shutdown()` drops replies cancelled by `StopTask()` before the
// stop completes.
TEST_F(ActorServiceTest, ShutdownDropsCancelledRepliesAfterStop) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  service->Shutdown();
  // Drain the sequence to verify the cancelled reply never runs.
  FlushCurrentSequence();

  EXPECT_FALSE(future.IsReady());
}

// Tests that a stop still queued when the service shuts down never runs.
TEST_F(ActorServiceTest, ShutdownDropsQueuedStop) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  bool stop_called = false;
  SwapMockTask(service, task_id, "Test Task", &stop_called);

  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  service->Shutdown();
  // Drain the sequence: dropped work has no observable effect to wait on.
  FlushCurrentSequence();

  EXPECT_FALSE(stop_called);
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
  ASSERT_FALSE(future.IsReady());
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

// Tests that an act whose tab extraction completes synchronously still delivers
// its observation and reply asynchronously.
TEST_F(ActorServiceTest, ActObservationCompletingSynchronouslyRepliesAsync) {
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
  AddControlledWebState(service, task_id, fake_web_state_ptr);

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  // Run the command: the empty act starts its observation, whose synchronous
  // extraction result is posted rather than replied right away.
  RunAlreadyPostedTasks();
  EXPECT_TRUE(HasPendingObservation(service));
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(1u, future.Get().page_contexts.size());
  EXPECT_FALSE(HasPendingObservation(service));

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
  EXPECT_DEATH_IF_SUPPORTED(EnqueueCreateTask(service), "");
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

  ActorTaskId task_id = EnqueueCreateTask(service);
  // Run `DoCreateTask()` so the start notification is queued, not delivered.
  RunAlreadyPostedTasks();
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

// Tests that `GetForProfileIfExists()` returns null when no service exists,
// does not create a service in incognito, and returns the existing instance
// when present.
TEST_F(ActorServiceTest, GetForProfileIfExists) {
  std::unique_ptr<TestProfileIOS> profile_without_service =
      TestProfileIOS::Builder().Build();
  EXPECT_EQ(nullptr, ActorServiceFactory::GetForProfileIfExists(
                         profile_without_service.get()));
  EXPECT_EQ(nullptr,
            ActorServiceFactory::GetForProfile(profile_without_service.get()));

  EXPECT_EQ(nullptr, ActorServiceFactory::GetForProfileIfExists(
                         profile_->GetOffTheRecordProfile()));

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
  EXPECT_NSEQ(@"Please confirm", delegate.confirmationMessage);
  EXPECT_EQ(nil, delegate.confirmationSuggestedResponse);
  ASSERT_TRUE(delegate.hasPendingUserIntervention);
  EXPECT_FALSE(future.IsReady());

  // Confirm the prompt.
  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(InterruptResponse::kAnswered,
            future.Get().value().reply.response());
  EXPECT_EQ("Yes", future.Get().value().reply.answer());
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
  AddControlledWebState(service, task_id, fake_web_state_ptr);

  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);
  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));
  [delegate runConfirmationCompletionWithAnswer:@"Yes"];

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(InterruptResponse::kAnswered,
            future.Get().value().reply.response());
  EXPECT_EQ("Yes", future.Get().value().reply.answer());
  ASSERT_NE(nullptr, future.Get().value().observation);
  EXPECT_EQ(fake_web_state_ptr->GetUniqueIdentifier(),
            future.Get().value().observation->tab_id);
  EXPECT_FALSE(HasPendingObservation(service));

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
  AddControlledWebState(service, task_id, &web_state);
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

// Tests that a takeover interrupt waits in `kWaitingOnUser`, transitions to
// `kPausedByActor` when started, and replies `kTakeoverCompleted` with an
// observation of the task's tab when completed by the delegate.
TEST_F(ActorServiceTest, InterruptTaskTakeoverCompletesWithObservation) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  web::FakeWebState web_state;
  AddControlledWebState(service, task_id, &web_state);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture future;
  service->InterruptTask(task_id,
                         TakeoverInterrupt{.message = "Enter payment details"},
                         future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestUserTakeoverCalled; }));
  EXPECT_NSEQ(@"Enter payment details", delegate.userTakeoverMessage);
  EXPECT_EQ(ActorTaskState::kWaitingOnUser, service->GetActiveTaskState());
  EXPECT_FALSE(future.IsReady());

  [delegate runUserTakeoverStarted];
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return service->GetActiveTaskState() == ActorTaskState::kPausedByActor;
  }));
  EXPECT_FALSE(future.IsReady());

  [delegate runUserTakeoverCompletion];
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(InterruptResponse::kTakeoverCompleted,
            future.Get().value().reply.response());
  ASSERT_NE(nullptr, future.Get().value().observation);
  EXPECT_EQ(web_state.GetUniqueIdentifier(),
            future.Get().value().observation->tab_id);
  EXPECT_EQ(ActorTaskState::kReflecting, service->GetActiveTaskState());
}

// Tests that `PauseTask` queued after `PerformActions` pauses the acting task,
// even without an intervention delegate, holding the act's reply until
// `ResumeTask`, which replies `kTaskPaused` with an observation of the tab.
TEST_F(ActorServiceTest, PauseTaskAndResumeTask) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  web::FakeWebState web_state;
  AddControlledWebState(service, task_id, &web_state);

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
      CreateWebStateWithHangingExtraction(profile_.get());
  AddControlledWebState(service, task_id, fake_web_state.get());
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  FlushCurrentSequence();
  ASSERT_TRUE(delegate.hasPendingUserIntervention);
  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
  FlushCurrentSequence();
  ASSERT_TRUE(HasPendingObservation(service));

  const base::TimeTicks stop_time = base::TimeTicks::Now();
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(stop_time, base::TimeTicks::Now());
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
  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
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
      CreateWebStateWithHangingExtraction(profile_.get());
  AddControlledWebState(service, task_id, fake_web_state.get());
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  FlushCurrentSequence();
  ASSERT_TRUE(delegate.hasPendingUserIntervention);
  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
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
  EXPECT_NSEQ(@"Please confirm before starting", delegate.confirmationMessage);
  ASSERT_TRUE(delegate.hasPendingUserIntervention);

  // Resolving the confirmation resumes the task to kReflecting once the posted
  // completion runs, from which it can perform its first actions.
  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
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

  ActorTaskId task_id = EnqueueCreateTask(service);
  InterruptFuture future;
  RequestConfirmation(service, task_id, "Please confirm", future);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));

  EXPECT_TRUE(HasTask(service, task_id));
  EXPECT_EQ(0, observer.stoppedCount);

  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(InterruptResponse::kAnswered,
            future.Get().value().reply.response());
  EXPECT_EQ("Yes", future.Get().value().reply.answer());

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
// a message, leaving the task in its current state.
TEST_F(ActorServiceTest, InterruptTaskRejectedWithoutMessage) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture future;
  service->InterruptTask(task_id, ConfirmationInterrupt{},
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
  EXPECT_NSEQ(@"First", delegate.confirmationMessage);
  EXPECT_FALSE(first.IsReady());

  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
  ASSERT_TRUE(first.Get().has_value());
  EXPECT_EQ(InterruptResponse::kAnswered, first.Get().value().reply.response());
  EXPECT_EQ("Yes", first.Get().value().reply.answer());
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

  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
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

  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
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
      CreateWebStateWithHangingExtraction(profile_.get());
  AddControlledWebState(service, task_id, fake_web_state.get());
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
  // Runs `OnInterruptAnswered` (which posts `kDelegateUnsupported` to
  // `ActorService::DeliverTaskReply`), then `StopTask` runs before that posted
  // reply is delivered.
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

  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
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
  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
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
// extracted cancels the observation and replies immediately with a single
// `kTaskWentAway` result and no page contexts.
TEST_F(ActorServiceMockTimeTest, ActObservationsAfterStopReplyTaskWentAway) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  std::unique_ptr<web::FakeWebState> fake_web_state =
      CreateWebStateWithHangingExtraction(profile_.get());
  AddControlledWebState(service, task_id, fake_web_state.get());

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  RunAlreadyPostedTasks();
  ASSERT_TRUE(HasPendingObservation(service));
  ASSERT_FALSE(future.IsReady());

  const base::TimeTicks stop_time = base::TimeTicks::Now();
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);

  const PerformActionsResult& result = future.Get();
  EXPECT_EQ(stop_time, base::TimeTicks::Now());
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

// Tests that `CreateTask()` replies with failure, creates no task, and fails
// same-turn queued commands with `kTaskWentAway` when passed a null policy
// checker weak pointer.
TEST_F(ActorServiceTest, CreateTaskRejectedWhenPolicyCheckerIsNull) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id = EnqueueCreateTaskWithPolicyChecker(
      service, nullptr, "Test Task", create_future.GetCallback());
  EXPECT_FALSE(task_id.is_null());

  base::test::TestFuture<PerformActionsResult> act_future;
  service->PerformActions(task_id, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          act_future.GetCallback());

  auto [created_id, success] = create_future.Take();
  EXPECT_EQ(task_id, created_id);
  EXPECT_FALSE(success);
  EXPECT_FALSE(HasTask(service, task_id));
  EXPECT_EQ(std::nullopt, service->GetActiveTaskState());

  PerformActionsResult result = act_future.Take();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            result.action_results[0].tool_result.code());
}

// Tests that `CreateTask()` replies with failure, creates no task, and fails
// same-turn queued commands with `kTaskWentAway` when its policy checker
// reports that acting on the web is disallowed.
TEST_F(ActorServiceTest,
       CreateTaskRejectedWhenPolicyCheckerDisallowsActuation) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeEnterprisePolicyChecker policy_checker(/*can_act_on_web=*/false);
  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id = EnqueueCreateTaskWithPolicyChecker(
      service, policy_checker.GetWeakPtr(), "Test Task",
      create_future.GetCallback());
  EXPECT_FALSE(task_id.is_null());

  base::test::TestFuture<PerformActionsResult> act_future;
  service->PerformActions(task_id, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          act_future.GetCallback());

  auto [created_id, success] = create_future.Take();
  EXPECT_EQ(task_id, created_id);
  EXPECT_FALSE(success);
  EXPECT_FALSE(HasTask(service, task_id));
  EXPECT_EQ(std::nullopt, service->GetActiveTaskState());

  PerformActionsResult result = act_future.Take();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            result.action_results[0].tool_result.code());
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
  SwapMockTask(service, first_task_id, "First Task")
      ->RecordStopReason(&first_stop_reason);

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
  SwapMockTask(service, first_task_id, "First Task")
      ->RecordStopReason(&first_stop_reason);

  std::optional<ActorTaskStoppedReason> second_stop_reason;
  SwapMockTask(service, second_task_id, "Second Task")
      ->RecordStopReason(&second_stop_reason);

  shared_checker.SetCanActOnWeb(false);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !HasTask(service, first_task_id) &&
           !HasTask(service, second_task_id);
  }));
  EXPECT_EQ(ActorTaskStoppedReason::kBrowserFailure, first_stop_reason);
  EXPECT_EQ(ActorTaskStoppedReason::kBrowserFailure, second_stop_reason);
}

// Tests that `PerformActions()` is cancelled with `kTaskWentAway` when a live
// task's policy checker disallows actuation before the queued command runs.
TEST_F(ActorServiceTest,
       PerformActionsCancelledWhenPolicyCheckerDisallowsActuation) {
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
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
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

// Tests that signing out stops active tasks.
TEST_F(ActorServiceTest, StopsActiveTasksOnSignout) {
  ExpectAccountChangeStopsTask(
      [&]() { signin::ClearPrimaryAccount(GetIdentityManager()); });
}

// Tests that switching the primary account stops active tasks.
TEST_F(ActorServiceTest, StopsActiveTasksOnAccountSwitch) {
  // Signs out and in within one call stack, as `AuthenticationFlowInProfile`
  // does.
  ExpectAccountChangeStopsTask([&]() {
    signin::ClearPrimaryAccount(GetIdentityManager());
    signin::MakePrimaryAccountAvailable(GetIdentityManager(),
                                        kOtherAccountEmail,
                                        signin::ConsentLevel::kSignin);
  });
}

// Tests that an action batch enqueued before an account switch never executes
// for the new account, and is answered with `kTaskWentAway`.
TEST_F(ActorServiceTest, DropsQueuedActionsOnAccountSwitch) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);
  RecordingJournalObserver observer(*GetJournal(service));

  ActorTaskId task_id = CreateTask(service);
  ASSERT_FALSE(task_id.is_null());

  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {MakeSuccessfulActorAction()}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());
  signin::ClearPrimaryAccount(GetIdentityManager());
  signin::MakePrimaryAccountAvailable(GetIdentityManager(), kOtherAccountEmail,
                                      signin::ConsentLevel::kSignin);

  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            result.action_results[0].tool_result.code());
  EXPECT_TRUE(observer.EntriesNamed("PerformActionsFinished").empty());
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, task_id); }));
}

// Tests that a task created for the new account right after an account switch
// is not stopped by the stops enqueued for the previous account's tasks.
TEST_F(ActorServiceTest, KeepsTaskOfNewAccountAfterAccountSwitch) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId old_task_id = CreateTask(service);
  ASSERT_FALSE(old_task_id.is_null());

  signin::ClearPrimaryAccount(GetIdentityManager());
  signin::MakePrimaryAccountAvailable(GetIdentityManager(), kOtherAccountEmail,
                                      signin::ConsentLevel::kSignin);
  // Created before the enqueued stops run.
  ActorTaskId new_task_id = CreateTask(service);
  ASSERT_FALSE(new_task_id.is_null());

  FlushCurrentSequence();
  EXPECT_FALSE(HasTask(service, old_task_id));
  ASSERT_TRUE(HasTask(service, new_task_id));

  // An empty batch is accepted with no results, while a rejection replies a
  // single `kTaskWentAway` result.
  const PerformActionsResult result = PerformActions(service, new_task_id);
  EXPECT_TRUE(result.action_results.empty());
}

// Tests that a refresh token update for the signed-in primary account does not
// stop active tasks.
TEST_F(ActorServiceTest, KeepsActiveTasksOnRefreshTokenUpdate) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  ASSERT_FALSE(task_id.is_null());

  signin::SetRefreshTokenForPrimaryAccount(GetIdentityManager());
  FlushCurrentSequence();

  EXPECT_NE(nullptr, GetTask(service, task_id));
}

// Tests that `PerformActions` grants `added_writable_mainframe_origins` so
// cross-origin navigation responses to granted origins are allowed while
// ungranted origins remain blocked.
TEST_F(ActorServiceTest, PerformActions_GrantsWritableMainframeOrigins) {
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
  AddControlledWebState(service, task_id, web_state_ptr);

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

// Tests that `CreateTask()` enqueues creation, keeps getters unpopulated until
// creation runs, and invokes its callback asynchronously after lifecycle start.
TEST_F(ActorServiceTest, CreateTask_EnqueuedAndInvokesCallback) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  NSMutableArray<NSString*>* events = [NSMutableArray array];
  observer.onStart = ^(ActorTaskId) {
    [events addObject:@"start"];
  };
  service->AddTaskLifecycleObserver(observer);

  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id = EnqueueCreateTask(
      service, "Test Task",
      base::BindLambdaForTesting([&](ActorTaskId created_id, bool success) {
        [events addObject:@"callback"];
        create_future.SetValue(created_id, success);
      }));
  EXPECT_FALSE(task_id.is_null());
  EXPECT_FALSE(create_future.IsReady());
  EXPECT_EQ(std::nullopt, service->GetActiveTaskState());
  EXPECT_TRUE(service->GetWeakTaskBackgroundWorkers().empty());

  auto [created_id, success] = create_future.Take();
  EXPECT_EQ(task_id, created_id);
  EXPECT_TRUE(success);
  EXPECT_EQ(ActorTaskState::kInit, service->GetActiveTaskState());
  EXPECT_NSEQ((@[ @"start", @"callback" ]), events);

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests that `initial_web_state` passed to `CreateTask()` is attached before a
// same-turn `PerformActions()` runs.
TEST_F(ActorServiceTest,
       InitialWebState_WhileCreating_AppliesBeforeBufferedActions) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* web_state = test_browser.InsertFakeWebState();
  ActorTaskId task_id = EnqueueCreateTask(service, "Test Task", {}, web_state);

  base::test::TestFuture<PerformActionsResult> act_future;
  service->PerformActions(task_id, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          act_future.GetCallback());

  const PerformActionsResult& result = act_future.Get();
  ASSERT_EQ(1u, result.page_contexts.size());
  ASSERT_NE(nullptr, result.page_contexts[0]);
  EXPECT_EQ(web_state->GetUniqueIdentifier(), result.page_contexts[0]->tab_id);
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  EXPECT_TRUE(task->IsControllingWebState(web_state));
}

// Tests that `StopTask()` on a pending creation cancels it without taking
// control of `initial_web_state`.
TEST_F(ActorServiceTest,
       StopTask_CancelsPendingCreateWithoutControllingInitialWebState) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* web_state = test_browser.InsertFakeWebState();
  ActorTabHelper::CreateForWebState(web_state);
  ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(web_state);

  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id = EnqueueCreateTask(
      service, "Pending", create_future.GetCallback(), web_state);
  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);

  auto [created_id, success] = create_future.Take();
  EXPECT_EQ(task_id, created_id);
  EXPECT_FALSE(success);
  EXPECT_FALSE(HasTask(service, task_id));
  EXPECT_EQ(ActorControlState::kInactive, tab_helper->GetControlState());
}

// Tests that stopping a task and targeting the same tab from another active
// task's `PerformActions()` in the same turn releases the tab before the other
// task acquires it.
TEST_F(ActorServiceTest,
       StopTask_ThenSameTurnPerformActions_KeepsControlState) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ScopedTestBrowser test_browser(profile_.get());
  web::WebState* web_state_ptr = test_browser.InsertFakeWebState();
  const web::WebStateID web_state_id = web_state_ptr->GetUniqueIdentifier();
  ActorTabHelper::CreateForWebState(web_state_ptr);
  ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(web_state_ptr);

  ActorTaskId first_id = CreateTask(service, "First", web_state_ptr);
  ASSERT_EQ(ActorControlState::kActorControlled, tab_helper->GetControlState());

  ActorTaskId second_id = CreateTask(service, "Second");

  service->StopTask(first_id, ActorTaskStoppedReason::kModelError);
  base::test::TestFuture<PerformActionsResult> act_future;
  service->PerformActions(second_id, {MakeSuccessfulActorAction(web_state_id)},
                          "Update", /*added_writable_mainframe_origins=*/{},
                          act_future.GetCallback());

  ASSERT_TRUE(act_future.Wait());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, first_id); }));
  ActorTask* second_task = GetTask(service, second_id);
  ASSERT_NE(nullptr, second_task);
  EXPECT_TRUE(second_task->IsControllingWebState(web_state_ptr));
  EXPECT_EQ(ActorControlState::kActorControlled, tab_helper->GetControlState());
}

// Tests that `StopTask()` on a pending creation cancels it without starting or
// notifying lifecycle/task observers, replies false to the creation callback,
// and replies `kTaskWentAway` to queued commands in FIFO order.
TEST_F(ActorServiceTest, StopTask_CancelsPendingCreateWithoutLifecycleEvents) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeActorTaskLifecycleObserver* lifecycle_observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(lifecycle_observer);

  ReplyOrderRecorder recorder(/*expected_count=*/3);
  base::RepeatingCallback<void(std::string)> record = recorder.Callback();

  ActorTaskId task_id = EnqueueCreateTask(
      service, "Pending Task",
      base::BindLambdaForTesting([&](ActorTaskId created_id, bool success) {
        record.Run("create");
        EXPECT_EQ(task_id, created_id);
        EXPECT_FALSE(success);
      }));

  FakeActorServiceTaskUpdatesObserver* updates_observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  EXPECT_TRUE(service->AddTaskUpdatesObserver(task_id, updates_observer));

  service->PerformActions(task_id, {}, "BeforeStop",
                          /*added_writable_mainframe_origins=*/{},
                          MakeTaskWentAwayActCallback(record, "before_stop"));

  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
  EXPECT_FALSE(service->AddTaskUpdatesObserver(task_id, updates_observer));

  service->PerformActions(task_id, {}, "AfterStop",
                          /*added_writable_mainframe_origins=*/{},
                          MakeTaskWentAwayActCallback(record, "after_stop"));

  ASSERT_TRUE(recorder.Wait());
  // Drain to verify no stray lifecycle or update notifications arrive.
  FlushCurrentSequence();
  EXPECT_EQ((std::vector<std::string>{"create", "before_stop", "after_stop"}),
            recorder.order());
  EXPECT_FALSE(HasTask(service, task_id));
  EXPECT_EQ(0, lifecycle_observer.startedCount);
  EXPECT_EQ(0, lifecycle_observer.stoppedCount);
  EXPECT_EQ(0, updates_observer.registeredCount);
  EXPECT_TRUE(HasJournalEntryWithDetail(*GetJournal(service),
                                        "ActorService::StopTask", "reason",
                                        "StoppedByUser"));

  service->RemoveTaskLifecycleObserver(lifecycle_observer);
}

// Tests that `Shutdown()` drops a pending creation and its callback.
TEST_F(ActorServiceTest, ShutdownDropsPendingCreateTask) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  base::test::TestFuture<ActorTaskId, bool> create_future;
  EnqueueCreateTask(service, "Pending Task", create_future.GetCallback());

  service->Shutdown();
  // Drain the sequence to verify the dropped creation callback never runs.
  FlushCurrentSequence();
  EXPECT_FALSE(create_future.IsReady());
}

// Tests that stopping a task and creating a replacement on the same tab in the
// same turn stops the prior task first and leaves the tab controlled by the new
// task even after the prior task is destroyed.
TEST_F(ActorServiceTest,
       StopTask_ThenSameTurnCreateTask_ReusesTabWithoutClobberingControlState) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* web_state = test_browser.InsertFakeWebState();
  ActorTabHelper::CreateForWebState(web_state);
  ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(web_state);

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  NSMutableArray<NSString*>* events = [NSMutableArray array];
  observer.onStart = ^(ActorTaskId) {
    [events addObject:@"start"];
  };
  observer.onStop = ^(ActorTaskId) {
    [events addObject:@"stop"];
  };
  service->AddTaskLifecycleObserver(observer);

  ActorTaskId first_id = CreateTask(service, "First");
  AddControlledWebState(service, first_id, web_state);
  ASSERT_EQ(ActorControlState::kActorControlled, tab_helper->GetControlState());

  service->StopTask(first_id, ActorTaskStoppedReason::kModelError);
  base::test::TestFuture<ActorTaskId, bool> second_future;
  ActorTaskId second_id = EnqueueCreateTask(
      service, "Second", second_future.GetCallback(), web_state);

  ASSERT_TRUE(std::get<1>(second_future.Take()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    ActorTask* second_task = GetTask(service, second_id);
    return !HasTask(service, first_id) && second_task &&
           second_task->IsControllingWebState(web_state);
  }));
  EXPECT_NSEQ((@[ @"start", @"stop", @"start" ]), events);
  EXPECT_EQ(ActorControlState::kActorControlled, tab_helper->GetControlState());

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests that an observer added while creation is pending receives its
// registration snapshot after lifecycle start and before the creation callback
// and buffered commands run, and that removing it while pending prevents
// notification.
TEST_F(ActorServiceTest,
       PendingObserverAddedWhileCreatingReceivesRegistrationBeforeActions) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  NSMutableArray<NSString*>* events = [NSMutableArray array];
  FakeActorTaskLifecycleObserver* lifecycle_observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  lifecycle_observer.onStart = ^(ActorTaskId) {
    [events addObject:@"start"];
  };
  service->AddTaskLifecycleObserver(lifecycle_observer);

  ActorTaskId task_id = EnqueueCreateTask(
      service, "Test Task",
      base::BindLambdaForTesting([&](ActorTaskId, bool success) {
        EXPECT_TRUE(success);
        [events addObject:@"callback"];
      }));

  FakeActorServiceTaskUpdatesObserver* kept_observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  FakeActorServiceTaskUpdatesObserver* removed_observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  kept_observer.onRegister = ^(ActorTaskState state) {
    RecordRegistrationEvent(state, events);
  };
  kept_observer.onStateChange = ^(ActorTaskState state) {
    RecordActingStateEvent(state, events);
  };

  EXPECT_TRUE(service->AddTaskUpdatesObserver(task_id, kept_observer));
  EXPECT_TRUE(service->AddTaskUpdatesObserver(task_id, removed_observer));
  service->RemoveTaskUpdatesObserver(task_id, removed_observer);

  base::test::TestFuture<PerformActionsResult> act_future;
  service->PerformActions(task_id, {}, "Update",
                          /*added_writable_mainframe_origins=*/{},
                          act_future.GetCallback());

  ASSERT_TRUE(act_future.Wait());
  EXPECT_NSEQ((@[ @"start", @"register", @"callback", @"acting" ]), events);
  EXPECT_EQ(1, kept_observer.registeredCount);
  EXPECT_EQ(0, removed_observer.registeredCount);

  service->RemoveTaskUpdatesObserver(task_id, kept_observer);
  service->RemoveTaskLifecycleObserver(lifecycle_observer);
}

// Tests that setting the intervention delegate and navigation confirmation
// callback while creation is pending applies them once the task is created.
TEST_F(ActorServiceTest,
       SetDelegateAndNavigationCallbackWhileCreatingAppliesOnCreation) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = EnqueueCreateTask(service);

  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service->SetTaskInterventionDelegate(task_id, delegate);

  bool confirmation_called = false;
  service->SetNavigationConfirmationCallback(
      task_id,
      base::BindLambdaForTesting(
          [&](const url::Origin&,
              NavigationConfirmationDecisionCallback decision_callback) {
            confirmation_called = true;
            std::move(decision_callback).Run(true);
          }));

  InterruptFuture interrupt_future;
  RequestConfirmation(service, task_id, "Confirm", interrupt_future);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));
  [delegate runConfirmationCompletionWithAnswer:@"Yes"];
  ASSERT_TRUE(interrupt_future.Get().has_value());

  ActorTask* raw_task = GetTask(service, task_id);
  ASSERT_NE(nullptr, raw_task);
  base::test::TestFuture<bool> navigation_decision;
  raw_task->ConfirmNavigationToOrigin(
      url::Origin::Create(GURL("https://example.com")),
      navigation_decision.GetCallback());
  EXPECT_TRUE(navigation_decision.Get());
  EXPECT_TRUE(confirmation_called);
}

// Tests that stopping a task after creation runs but before the posted creation
// reply executes reports failure (`false`) to the creation callback.
TEST_F(ActorServiceTest, StopTask_AfterDoCreateTaskBeforeReply_ReportsFailure) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id =
      EnqueueCreateTask(service, "Test Task", create_future.GetCallback());
  // Run `DoCreateTask()`, leaving the posted creation reply queued.
  RunAlreadyPostedTasks();
  ASSERT_FALSE(create_future.IsReady());

  service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);

  auto [created_id, success] = create_future.Take();
  EXPECT_EQ(task_id, created_id);
  EXPECT_FALSE(success);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, task_id); }));
}

// Tests that stopping a task from `actorServiceDidStartTaskWithID:sourceInfo:`
// beats the creation reply posted right after it and reports failure (`false`).
TEST_F(ActorServiceTest,
       StopTask_FromLifecycleStartObserver_ReportsCreateFailure) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  observer.onStart = base::CallbackToBlock(base::BindOnce(
      [](base::WeakPtr<ActorService> weak_service, ActorTaskId started_id) {
        if (weak_service) {
          weak_service->StopTask(started_id,
                                 ActorTaskStoppedReason::kStoppedByUser);
        }
      },
      service->GetWeakPtr()));
  service->AddTaskLifecycleObserver(observer);

  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id =
      EnqueueCreateTask(service, "Test Task", create_future.GetCallback());

  auto [created_id, success] = create_future.Take();
  EXPECT_EQ(task_id, created_id);
  EXPECT_FALSE(success);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, task_id); }));
  EXPECT_EQ(1, observer.startedCount);
  EXPECT_EQ(1, observer.stoppedCount);

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests that stopping a task with an in-flight observation and queued follow-up
// request and creating a replacement task on the same tab in the same turn
// cancels the observation immediately, delivers `kTaskWentAway` replies in FIFO
// order, and keeps the tab controlled by the replacement task.
TEST_F(ActorServiceMockTimeTest,
       StopTask_ThenSameTurnCreateTask_DuringInFlightObservation) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ScopedTestBrowser test_browser(profile_.get());
  std::unique_ptr<web::FakeWebState> web_state =
      CreateWebStateWithHangingExtraction(profile_.get());
  web::FakeWebState* web_state_ptr = web_state.get();
  test_browser.web_state_list()->InsertWebState(std::move(web_state));
  ActorTabHelper::CreateForWebState(web_state_ptr);
  ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(web_state_ptr);

  ActorTaskId first_id = CreateTask(service, "First");
  AddControlledWebState(service, first_id, web_state_ptr);

  ReplyOrderRecorder recorder(/*expected_count=*/2);
  base::RepeatingCallback<void(std::string)> record = recorder.Callback();

  // Start an empty act so its hanging observation begins inline.
  service->PerformActions(first_id, {}, "InFlight",
                          /*added_writable_mainframe_origins=*/{},
                          MakeTaskWentAwayActCallback(record, "in_flight"));
  RunAlreadyPostedTasks();
  ASSERT_TRUE(HasPendingObservation(service));

  // Queue a follow-up act, then stop and replace on the same turn.
  const base::TimeTicks stop_time = task_environment_.NowTicks();
  service->PerformActions(first_id, {}, "Queued",
                          /*added_writable_mainframe_origins=*/{},
                          MakeTaskWentAwayActCallback(record, "queued"));
  service->StopTask(first_id, ActorTaskStoppedReason::kModelError);

  base::test::TestFuture<ActorTaskId, bool> second_create_future;
  ActorTaskId second_id = EnqueueCreateTask(
      service, "Second", second_create_future.GetCallback(), web_state_ptr);

  ASSERT_TRUE(recorder.Wait());
  EXPECT_EQ((std::vector<std::string>{"in_flight", "queued"}),
            recorder.order());
  ASSERT_TRUE(std::get<1>(second_create_future.Take()));
  // Drain deferred teardown without advancing `MOCK_TIME`.
  FlushCurrentSequence();
  EXPECT_EQ(stop_time, task_environment_.NowTicks());
  EXPECT_FALSE(HasPendingObservation(service));
  EXPECT_FALSE(HasTask(service, first_id));
  ASSERT_NE(nullptr, GetTask(service, second_id));
  EXPECT_TRUE(
      GetTask(service, second_id)->IsControllingWebState(web_state_ptr));
  EXPECT_EQ(ActorControlState::kActorControlled, tab_helper->GetControlState());
}

// Tests that `CreateTask()` stores `preapproved_sensitive_sites` from
// `ActorTaskOptions` on the created `ActorTask`.
TEST_F(ActorServiceTest, CreateTaskStoresPreapprovedSensitiveSites) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  std::optional<HostSuffix> chase = HostSuffix::Parse("chase.com");
  std::optional<HostSuffix> myaccount =
      HostSuffix::Parse("myaccount.google.com");
  ASSERT_TRUE(chase.has_value());
  ASSERT_TRUE(myaccount.has_value());

  ActorTaskOptions options("Test Task", TestSource(),
                           null_policy_checker_.GetWeakPtr());
  options.preapproved_sensitive_sites = {*chase, *myaccount};
  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id =
      service->CreateTask(std::move(options), create_future.GetCallback());
  ASSERT_TRUE(std::get<1>(create_future.Take()));
  const ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  EXPECT_THAT(task->preapproved_sensitive_sites(),
              testing::ElementsAre(*chase, *myaccount));
  EXPECT_THAT(service->GetTaskPreapprovedSensitiveSitesForTesting(task_id),
              testing::Optional(testing::ElementsAre(*chase, *myaccount)));
}

// Tests that destroying the only controlled WebState stops the task even when
// it is not loading and no browser agent is attached.
TEST_F(ActorServiceTest, DestroyingOnlyControlledWebStateStopsTask) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  auto web_state = std::make_unique<web::FakeWebState>();
  AddControlledWebState(service, task_id, web_state.get());

  web_state.reset();

  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, task_id); }));
}

// Tests that destroying one of two controlled WebStates leaves the task active.
TEST_F(ActorServiceTest, DestroyingOneOfTwoControlledWebStatesKeepsTaskActive) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  auto first_web_state = std::make_unique<web::FakeWebState>();
  auto second_web_state = std::make_unique<web::FakeWebState>();
  AddControlledWebState(service, task_id, first_web_state.get());
  AddControlledWebState(service, task_id, second_web_state.get());

  first_web_state.reset();
  FlushCurrentSequence();

  EXPECT_TRUE(HasTask(service, task_id));
  EXPECT_EQ(std::optional(ActorTaskState::kInit),
            service->GetActiveTaskState());
}

// Tests that destroying `initial_web_state` before task creation runs cancels
// creation without emitting lifecycle notifications.
TEST_F(ActorServiceTest,
       DestroyingInitialWebStateBeforeCreationCancelsWithoutStarting) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(observer);

  auto web_state = std::make_unique<web::FakeWebState>();
  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id = EnqueueCreateTask(
      service, "Foo", create_future.GetCallback(), web_state.get());

  web_state.reset();

  auto [created_id, success] = create_future.Take();
  EXPECT_EQ(task_id, created_id);
  EXPECT_FALSE(success);
  // Drain to verify no stray lifecycle notifications arrive.
  FlushCurrentSequence();
  EXPECT_FALSE(HasTask(service, task_id));
  EXPECT_EQ(0, observer.startedCount);
  EXPECT_EQ(0, observer.stoppedCount);
  EXPECT_TRUE(HasJournalEntryWithDetail(*GetJournal(service),
                                        "ActorService::CreateTask", "error",
                                        "Initial WebState was destroyed"));

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests that destroying `initial_web_state` after the task activates but before
// the creation reply runs reports failure and stops the task.
TEST_F(ActorServiceTest,
       DestroyingInitialWebStateAfterActivationBeforeReplyFailsAndStopsTask) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* web_state = test_browser.InsertFakeWebState();
  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id =
      EnqueueCreateTask(service, "Foo", create_future.GetCallback(), web_state);

  // Run `DoCreateTask()`, leaving the creation reply queued.
  RunAlreadyPostedTasks();
  ASSERT_FALSE(create_future.IsReady());

  test_browser.web_state_list()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kUserAction);

  auto [created_id, success] = create_future.Take();
  EXPECT_EQ(task_id, created_id);
  EXPECT_FALSE(success);
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, task_id); }));
}

// Tests that an observer buffered while creating receives `initial_web_state`
// in its registration snapshot without a duplicate `didAddWebState:`.
TEST_F(ActorServiceTest, InitialWebStateIncludedInBufferedObserverSnapshot) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* web_state = test_browser.InsertFakeWebState();
  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id =
      EnqueueCreateTask(service, "Foo", create_future.GetCallback(), web_state);
  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  ASSERT_TRUE(service->AddTaskUpdatesObserver(task_id, observer));

  ASSERT_TRUE(std::get<1>(create_future.Take()));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return observer.registeredCount == 1; }));
  ASSERT_EQ(1u, [observer registeredWebStates].size());
  EXPECT_EQ(web_state, [observer registeredWebStates][0].get());
  EXPECT_EQ(0, observer.didAddWebStateCount);

  service->RemoveTaskUpdatesObserver(task_id, observer);
}

// Tests that removing a buffered observer synchronously while attaching
// `initial_web_state` during activation prevents it from being registered.
TEST_F(ActorServiceTest,
       ObserverRemovedDuringInitialWebStateActivationIsNotResurrected) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* web_state = test_browser.InsertFakeWebState();
  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id =
      EnqueueCreateTask(service, "Foo", create_future.GetCallback(), web_state);
  ASSERT_TRUE(service->AddTaskUpdatesObserver(task_id, observer));

  bool removed = false;
  base::CallbackListSubscription subscription = ObserveFirstActorControl(
      web_state, &removed, base::BindLambdaForTesting([&]() {
        service->RemoveTaskUpdatesObserver(task_id, observer);
      }));

  ASSERT_TRUE(std::get<1>(create_future.Take()));
  ASSERT_TRUE(removed);
  service->PauseTask(task_id);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return service->GetActiveTaskState() == ActorTaskState::kPausedByUser;
  }));
  // Drain posted notifications to confirm the removed observer receives none.
  FlushCurrentSequence();
  EXPECT_EQ(0, observer.registeredCount);
  EXPECT_EQ(0, observer.stateChangeCount);
}

// Tests that stopping a task synchronously while attaching `initial_web_state`
// during activation skips registering buffered observers and fails creation.
TEST_F(
    ActorServiceTest,
    StopTaskDuringInitialWebStateActivationDoesNotRegisterBufferedObservers) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* web_state = test_browser.InsertFakeWebState();
  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id =
      EnqueueCreateTask(service, "Foo", create_future.GetCallback(), web_state);
  ASSERT_TRUE(service->AddTaskUpdatesObserver(task_id, observer));

  bool stopped = false;
  base::CallbackListSubscription subscription = ObserveFirstActorControl(
      web_state, &stopped, base::BindLambdaForTesting([&]() {
        service->StopTask(task_id, ActorTaskStoppedReason::kStoppedByUser);
      }));

  EXPECT_FALSE(std::get<1>(create_future.Take()));
  ASSERT_TRUE(stopped);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, task_id); }));
  // Drain posted notifications to confirm the buffered observer receives none.
  FlushCurrentSequence();
  EXPECT_EQ(0, observer.registeredCount);
  EXPECT_EQ(0, observer.stateChangeCount);
}

// Tests that revoking policy synchronously while attaching `initial_web_state`
// during activation skips registering buffered observers, fails creation, and
// stops the task.
TEST_F(ActorServiceTest,
       PolicyRevokedDuringInitialWebStateActivationFailsAndStopsTask) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  FakeEnterprisePolicyChecker policy_checker(/*can_act_on_web=*/true);
  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* web_state = test_browser.InsertFakeWebState();
  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id = EnqueueCreateTaskWithPolicyChecker(
      service, policy_checker.GetWeakPtr(), "Foo", create_future.GetCallback(),
      web_state);
  ASSERT_TRUE(service->AddTaskUpdatesObserver(task_id, observer));

  bool revoked = false;
  base::CallbackListSubscription subscription = ObserveFirstActorControl(
      web_state, &revoked, base::BindLambdaForTesting([&]() {
        policy_checker.SetCanActOnWeb(false);
      }));

  EXPECT_FALSE(std::get<1>(create_future.Take()));
  ASSERT_TRUE(revoked);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, task_id); }));
  // Drain posted notifications to confirm the buffered observer receives none.
  FlushCurrentSequence();
  EXPECT_EQ(0, observer.registeredCount);
  EXPECT_EQ(0, observer.stateChangeCount);
}

// Tests that active and reply commands enqueued synchronously while attaching
// `initial_web_state` during activation each run once in FIFO order after the
// creation callback without crashing.
TEST_F(ActorServiceTest,
       CommandsEnqueuedDuringInitialWebStateActivationRunOnceAfterActivation) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* web_state = test_browser.InsertFakeWebState();
  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  base::test::TestFuture<bool> create_future;
  std::optional<ActorTaskState> state_at_create;
  ActorTaskId task_id = EnqueueCreateTask(
      service, "Foo",
      base::BindLambdaForTesting([&](ActorTaskId, bool success) {
        state_at_create = service->GetActiveTaskState();
        create_future.SetValue(success);
      }),
      web_state);
  ASSERT_TRUE(service->AddTaskUpdatesObserver(task_id, observer));

  bool enqueued = false;
  base::test::TestFuture<CreateActorWebStateResult> create_tab_future;
  base::CallbackListSubscription subscription = ObserveFirstActorControl(
      web_state, &enqueued, base::BindLambdaForTesting([&]() {
        service->PauseTask(task_id);
        service->CreateActorWebState(task_id, /*initiator_web_state=*/nullptr,
                                     {.in_background = false},
                                     create_tab_future.GetCallback());
      }));

  ASSERT_TRUE(create_future.Take());
  ASSERT_TRUE(enqueued);
  EXPECT_EQ(std::optional(ActorTaskState::kInit), state_at_create);
  EXPECT_EQ(base::unexpected(mojom::ActionResultCode::kTaskPaused),
            create_tab_future.Take());
  EXPECT_EQ(std::optional(ActorTaskState::kPausedByUser),
            service->GetActiveTaskState());
  // Drain to verify no extra queued commands or state changes run.
  FlushCurrentSequence();
  EXPECT_EQ(1, observer.stateChangeCount);

  service->RemoveTaskUpdatesObserver(task_id, observer);
}

// Tests that an observer added synchronously while attaching
// `initial_web_state` during activation registers after already-buffered
// observers without receiving a duplicate `didAddWebState:`.
TEST_F(ActorServiceTest,
       ObserverAddedDuringInitialWebStateActivationRegistersAfterBuffered) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ScopedTestBrowser test_browser(profile_.get());
  web::FakeWebState* web_state = test_browser.InsertFakeWebState();
  NSMutableArray<NSString*>* registration_order = [NSMutableArray array];
  FakeActorServiceTaskUpdatesObserver* buffered_observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  buffered_observer.onRegister = ^(ActorTaskState) {
    [registration_order addObject:@"buffered"];
  };
  FakeActorServiceTaskUpdatesObserver* reentrant_observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  reentrant_observer.onRegister = ^(ActorTaskState) {
    [registration_order addObject:@"reentrant"];
  };

  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id =
      EnqueueCreateTask(service, "Foo", create_future.GetCallback(), web_state);
  ASSERT_TRUE(service->AddTaskUpdatesObserver(task_id, buffered_observer));

  bool added = false;
  bool add_result = false;
  base::CallbackListSubscription subscription = ObserveFirstActorControl(
      web_state, &added, base::BindLambdaForTesting([&]() {
        add_result =
            service->AddTaskUpdatesObserver(task_id, reentrant_observer);
      }));

  ASSERT_TRUE(std::get<1>(create_future.Take()));
  ASSERT_TRUE(added);
  EXPECT_TRUE(add_result);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return buffered_observer.registeredCount == 1 &&
           reentrant_observer.registeredCount == 1;
  }));
  EXPECT_NSEQ((@[ @"buffered", @"reentrant" ]), registration_order);
  ASSERT_EQ(1u, [reentrant_observer registeredWebStates].size());
  EXPECT_EQ(web_state, [reentrant_observer registeredWebStates][0].get());
  EXPECT_EQ(0, reentrant_observer.didAddWebStateCount);
  EXPECT_EQ(0, buffered_observer.didAddWebStateCount);

  service->RemoveTaskUpdatesObserver(task_id, buffered_observer);
  service->RemoveTaskUpdatesObserver(task_id, reentrant_observer);
}

// Tests that passing an off-the-record `initial_web_state` fails creation
// closed without emitting lifecycle notifications.
TEST_F(ActorServiceTest, InitialWebStateOffTheRecordFailsCreationClosed) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ScopedTestBrowser incognito_browser(profile_->GetOffTheRecordProfile());
  web::FakeWebState* web_state = incognito_browser.InsertFakeWebState();
  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(observer);

  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id =
      EnqueueCreateTask(service, "Foo", create_future.GetCallback(), web_state);

  auto [created_id, success] = create_future.Take();
  EXPECT_EQ(task_id, created_id);
  EXPECT_FALSE(success);
  // Drain to verify no stray lifecycle notifications arrive.
  FlushCurrentSequence();
  EXPECT_FALSE(HasTask(service, task_id));
  EXPECT_EQ(0, observer.startedCount);
  EXPECT_EQ(0, observer.stoppedCount);
  EXPECT_TRUE(HasJournalEntryWithDetail(
      *GetJournal(service), "ActorService::CreateTask", "error",
      "Initial WebState is not in an allowed browser for this profile"));

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests that passing an `initial_web_state` from another profile fails creation
// closed without emitting lifecycle notifications.
TEST_F(ActorServiceTest, InitialWebStateFromOtherProfileFailsCreationClosed) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  std::unique_ptr<TestProfileIOS> other_profile =
      TestProfileIOS::Builder().Build();
  ScopedTestBrowser other_browser(other_profile.get());
  web::FakeWebState* web_state = other_browser.InsertFakeWebState();
  FakeActorTaskLifecycleObserver* observer =
      [[FakeActorTaskLifecycleObserver alloc] init];
  service->AddTaskLifecycleObserver(observer);

  base::test::TestFuture<ActorTaskId, bool> create_future;
  ActorTaskId task_id =
      EnqueueCreateTask(service, "Foo", create_future.GetCallback(), web_state);

  auto [created_id, success] = create_future.Take();
  EXPECT_EQ(task_id, created_id);
  EXPECT_FALSE(success);
  // Drain to verify no stray lifecycle notifications arrive.
  FlushCurrentSequence();
  EXPECT_FALSE(HasTask(service, task_id));
  EXPECT_EQ(0, observer.startedCount);
  EXPECT_EQ(0, observer.stoppedCount);
  EXPECT_TRUE(HasJournalEntryWithDetail(
      *GetJournal(service), "ActorService::CreateTask", "error",
      "Initial WebState is not in an allowed browser for this profile"));

  service->RemoveTaskLifecycleObserver(observer);
}

// Tests that a committed navigation followed by destroying the only controlled
// WebState still delivers the invalidated weak pointer before stopping the task
// through `ActorService`.
TEST_F(ActorServiceTest,
       CommittedNavigationThenDestroyDeliversInvalidatedWeakPtrAndStops) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  ActorTaskId task_id = CreateTask(service);
  FakeActorServiceTaskUpdatesObserver* observer =
      [[FakeActorServiceTaskUpdatesObserver alloc] init];
  ASSERT_TRUE(service->AddTaskUpdatesObserver(task_id, observer));
  auto web_state = std::make_unique<web::FakeWebState>();
  AddControlledWebState(service, task_id, web_state.get());
  FlushCurrentSequence();

  __block bool navigated_before_cancel = false;
  __weak FakeActorServiceTaskUpdatesObserver* weak_observer = observer;
  observer.onStateChange = ^(ActorTaskState new_state) {
    if (new_state == ActorTaskState::kCancelled) {
      navigated_before_cancel = weak_observer.navigatedWebStateCount == 1;
    }
  };

  web::FakeNavigationContext context;
  context.SetHasCommitted(true);
  web_state->OnNavigationFinished(&context);
  web_state.reset();
  FlushCurrentSequence();

  EXPECT_EQ(1, observer.navigatedWebStateCount);
  EXPECT_FALSE(observer.lastNavigatedWebStateWasValid);
  EXPECT_TRUE(navigated_before_cancel);
  EXPECT_FALSE(HasTask(service, task_id));

  service->RemoveTaskUpdatesObserver(task_id, observer);
}

// Tests that closing one of two controlled WebStates via `CloseTab` succeeds
// and keeps the task active on the remaining WebState.
TEST_F(ActorServiceTest, CloseTabActionOnOneOfTwoControlledWebStatesKeepsTask) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto kept_web_state = std::make_unique<web::FakeWebState>();
  kept_web_state->SetBrowserState(profile_.get());
  kept_web_state->SetCurrentURL(GURL("https://example.com"));
  web::WebState* kept_web_state_ptr = kept_web_state.get();
  test_browser->GetWebStateList()->InsertWebState(std::move(kept_web_state));

  auto closed_web_state = std::make_unique<web::FakeWebState>();
  closed_web_state->SetBrowserState(profile_.get());
  closed_web_state->SetCurrentURL(GURL("https://example.com"));
  const web::WebStateID closed_web_state_id =
      closed_web_state->GetUniqueIdentifier();
  web::WebState* closed_web_state_ptr = closed_web_state.get();
  test_browser->GetWebStateList()->InsertWebState(std::move(closed_web_state));

  ActorTaskId task_id = CreateTask(service);
  AddControlledWebState(service, task_id, kept_web_state_ptr);
  AddControlledWebState(service, task_id, closed_web_state_ptr);

  optimization_guide::proto::Action action;
  action.mutable_close_tab()->set_tab_id(closed_web_state_id.identifier());
  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {action}, "Foo",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());

  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kOk,
            result.action_results[0].tool_result.code());
  EXPECT_EQ(1, test_browser->GetWebStateList()->count());
  FlushCurrentSequence();
  ActorTask* task = GetTask(service, task_id);
  ASSERT_NE(nullptr, task);
  EXPECT_TRUE(task->IsControllingWebState(kept_web_state_ptr));

  browser_list->RemoveBrowser(test_browser.get());
}

// Tests that closing the task's only controlled WebState via `CloseTab` closes
// the tab and stops the task, replying `kTaskWentAway`.
TEST_F(ActorServiceTest, CloseTabActionOnOnlyControlledWebStateStopsTask) {
  ActorService* service = ActorServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(nullptr, service);

  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_.get());
  auto test_browser = std::make_unique<TestBrowser>(profile_.get());
  browser_list->AddBrowser(test_browser.get());

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetBrowserState(profile_.get());
  web_state->SetCurrentURL(GURL("https://example.com"));
  const web::WebStateID web_state_id = web_state->GetUniqueIdentifier();
  test_browser->GetWebStateList()->InsertWebState(std::move(web_state));

  ActorTaskId task_id = CreateTask(service);
  AddControlledWebState(service, task_id,
                        test_browser->GetWebStateList()->GetWebStateAt(0));

  optimization_guide::proto::Action action;
  action.mutable_close_tab()->set_tab_id(web_state_id.identifier());
  base::test::TestFuture<PerformActionsResult> future;
  service->PerformActions(task_id, {action}, "Foo",
                          /*added_writable_mainframe_origins=*/{},
                          future.GetCallback());

  const PerformActionsResult& result = future.Get();
  ASSERT_EQ(1u, result.action_results.size());
  EXPECT_EQ(mojom::ActionResultCode::kTaskWentAway,
            result.action_results[0].tool_result.code());
  EXPECT_EQ(0, test_browser->GetWebStateList()->count());
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service, task_id); }));

  browser_list->RemoveBrowser(test_browser.get());
}

// Fixture for the sustained page mode of controlled tabs.
class ActorServiceSustainedPageModeTest : public ActorServiceTest {
 protected:
  explicit ActorServiceSustainedPageModeTest(
      std::vector<base::test::FeatureRef> extra_enabled_features =
          {web::features::kSustainedPageMode, kActorSustainedPageMode},
      std::vector<base::test::FeatureRef> extra_disabled_features = {})
      : ActorServiceTest(base::test::TaskEnvironment::TimeSource::DEFAULT,
                         std::move(extra_enabled_features),
                         std::move(extra_disabled_features)) {}

  void SetUp() override {
    ActorServiceTest::SetUp();
    service_ = ActorServiceFactory::GetForProfile(profile_.get());
    ASSERT_NE(service_, nullptr);
  }

  void TearDown() override {
    service_ = nullptr;
    ActorServiceTest::TearDown();
    web_states_.clear();
  }

  // Creates a fake tab with `ActorTabHelper` that reloads when its mode
  // changes, controlled by `task_id`. The fixture owns the tab.
  ActorFakeWebState* AddControlledTab(ActorTaskId task_id) {
    auto web_state = std::make_unique<ActorFakeWebState>();
    ActorTabHelper::CreateForWebState(web_state.get());
    web_state->SetSustainedPageModeChangeReloads(true);
    ActorFakeWebState* web_state_ptr = web_state.get();
    AddControlledWebState(service_, task_id, web_state_ptr);
    web_states_.push_back(std::move(web_state));

    return web_state_ptr;
  }

  // Tabs visited in order: two belonging to `task_id` and one to another task.
  struct BackgroundTabs {
    ActorTaskId task_id;
    raw_ptr<ActorFakeWebState> first;
    raw_ptr<ActorFakeWebState> second;
    raw_ptr<ActorFakeWebState> other;
  };

  // Creates two active tasks to exercise reentrancy within and across tasks.
  BackgroundTabs CreateBackgroundTabs() {
    const ActorTaskId task_id = CreateTask(service_);

    return {.task_id = task_id,
            .first = AddControlledTab(task_id),
            .second = AddControlledTab(task_id),
            .other = AddControlledTab(CreateTask(service_))};
  }

  raw_ptr<ActorService> service_ = nullptr;
  std::vector<std::unique_ptr<ActorFakeWebState>> web_states_;
};

// Fixture for controlled-tab sustained page mode with Chrome's feature
// disabled while the web feature is enabled.
class ActorServiceSustainedPageModeDisabledTest
    : public ActorServiceSustainedPageModeTest {
 protected:
  ActorServiceSustainedPageModeDisabledTest()
      : ActorServiceSustainedPageModeTest({web::features::kSustainedPageMode},
                                          {kActorSustainedPageMode}) {}
};

// Tests that stopping the task during its first reload spares its remaining
// tab without blocking a different active task.
TEST_F(ActorServiceSustainedPageModeTest, StopDuringReloadSkipsRestOfTask) {
  const BackgroundTabs tabs = CreateBackgroundTabs();
  tabs.first->SetOnSetSustainedPageMode(
      base::BindOnce(&ActorService::StopTask, service_->GetWeakPtr(),
                     tabs.task_id, ActorTaskStoppedReason::kStoppedByUser));

  service_->OnProfileEnteredBackground();

  EXPECT_TRUE(tabs.first->IsLoading());
  EXPECT_EQ(tabs.second->sustained_page_mode(),
            web::SustainedPageMode::kDefault);
  EXPECT_TRUE(tabs.other->IsLoading());
}

// Tests that foregrounding during a reload cancels further reloads, but the
// task still rejects actions based on the replaced page.
TEST_F(ActorServiceSustainedPageModeTest, ForegroundDuringReloadStopsEntry) {
  const BackgroundTabs tabs = CreateBackgroundTabs();
  tabs.first->SetNavigationItemCount(1);
  tabs.first->SetOnSetSustainedPageMode(base::BindOnce(
      &ActorService::OnProfileEnteredForeground, service_->GetWeakPtr()));

  service_->OnProfileEnteredBackground();

  EXPECT_TRUE(tabs.first->IsLoading());
  ASSERT_EQ(tabs.second->sustained_page_mode(),
            web::SustainedPageMode::kDefault);
  EXPECT_EQ(tabs.other->sustained_page_mode(),
            web::SustainedPageMode::kDefault);
  tabs.first->SetLoading(false);
  const PerformActionsResult result =
      PerformActions(service_, tabs.task_id, {MakeSuccessfulActorAction()});
  ASSERT_EQ(result.action_results.size(), 1u);
  EXPECT_EQ(result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kFrameWentAway);
}

// Tests that shutting down the service during a reload ends the pass, even
// when tabs outlive the workers that controlled them.
TEST_F(ActorServiceSustainedPageModeTest, ShutdownDuringReloadStopsEntry) {
  const BackgroundTabs tabs = CreateBackgroundTabs();
  tabs.first->SetOnSetSustainedPageMode(
      base::BindOnce(&ActorService::Shutdown, service_->GetWeakPtr()));

  service_->OnProfileEnteredBackground();

  EXPECT_TRUE(tabs.first->IsLoading());
  EXPECT_EQ(tabs.second->sustained_page_mode(),
            web::SustainedPageMode::kDefault);
  EXPECT_EQ(tabs.other->sustained_page_mode(),
            web::SustainedPageMode::kDefault);
}

// Tests that the transition is consumed even when a task controls no tabs.
// A tab acquired in the background must wait for the next transition.
TEST_F(ActorServiceSustainedPageModeTest, EmptyTaskWaitsForNextTransition) {
  const ActorTaskId task_id = CreateTask(service_);
  service_->OnProfileEnteredBackground();
  EXPECT_TRUE(service_->IsProfileInBackgroundForTesting());

  ActorFakeWebState* tab = AddControlledTab(task_id);
  EXPECT_FALSE(tab->IsLoading());
  service_->OnProfileEnteredBackground();
  EXPECT_EQ(tab->sustained_page_mode(), web::SustainedPageMode::kDefault);

  service_->OnProfileEnteredForeground();
  service_->OnProfileEnteredBackground();
  EXPECT_TRUE(tab->IsLoading());
}

// Tests that entering background while a task is stopping (before stop cleanup
// drains) ignores its tab without reloading or changing its mode.
TEST_F(ActorServiceSustainedPageModeTest, StoppedTaskTabIgnoredOnBackground) {
  const ActorTaskId task_id = CreateTask(service_);
  ActorFakeWebState* web_state = AddControlledTab(task_id);

  service_->StopTask(task_id, ActorTaskStoppedReason::kTaskComplete);
  ASSERT_TRUE(HasTask(service_, task_id));

  service_->OnProfileEnteredBackground();
  EXPECT_TRUE(service_->IsProfileInBackgroundForTesting());
  EXPECT_FALSE(web_state->IsLoading());
  EXPECT_EQ(web_state->sustained_page_mode(), web::SustainedPageMode::kDefault);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !HasTask(service_, task_id); }));
}

// Tests that entering background while a task is still being created (before
// activation drains) ignores its initial tab while still reloading an active
// task's tab.
TEST_F(ActorServiceSustainedPageModeTest, CreatingTaskTabIgnoredOnBackground) {
  ScopedTestBrowser test_browser(profile_.get());
  auto pending_web_state = std::make_unique<ActorFakeWebState>();
  ActorTabHelper::CreateForWebState(pending_web_state.get());
  pending_web_state->SetSustainedPageModeChangeReloads(true);
  ActorFakeWebState* pending_tab = pending_web_state.get();
  test_browser.web_state_list()->InsertWebState(std::move(pending_web_state));

  const ActorTaskId active_task = CreateTask(service_, "Foo");
  ActorFakeWebState* active_tab = AddControlledTab(active_task);

  const ActorTaskId creating_task =
      EnqueueCreateTask(service_, "Bar", /*callback=*/{}, pending_tab);
  ASSERT_TRUE(HasTask(service_, creating_task));

  service_->OnProfileEnteredBackground();
  EXPECT_FALSE(pending_tab->IsLoading());
  EXPECT_EQ(pending_tab->sustained_page_mode(),
            web::SustainedPageMode::kDefault);
  EXPECT_TRUE(active_tab->IsLoading());
  EXPECT_EQ(active_tab->sustained_page_mode(), web::SustainedPageMode::kActive);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetTask(service_, creating_task) != nullptr; }));
}

// Tests that entering background with Chrome's feature disabled (and the web
// flag enabled) does not change the tab's mode, reload it, or fail the
// task's next action batch.
TEST_F(ActorServiceSustainedPageModeDisabledTest,
       BackgroundWithFeatureDisabledDoesNotTouchTab) {
  const ActorTaskId task_id = CreateTask(service_);
  ActorFakeWebState* web_state = AddControlledTab(task_id);

  const PerformActionsResult initial_result =
      PerformActions(service_, task_id, {MakeSuccessfulActorAction()});
  ASSERT_EQ(initial_result.action_results.size(), 1u);
  ASSERT_EQ(initial_result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kOk);
  ASSERT_EQ(service_->GetActiveTaskState(), ActorTaskState::kReflecting);

  service_->OnProfileEnteredBackground();

  EXPECT_TRUE(service_->IsProfileInBackgroundForTesting());
  EXPECT_FALSE(web_state->IsLoading());
  EXPECT_EQ(web_state->sustained_page_mode(), web::SustainedPageMode::kDefault);

  const PerformActionsResult next_result =
      PerformActions(service_, task_id, {MakeSuccessfulActorAction()});
  ASSERT_EQ(next_result.action_results.size(), 1u);
  EXPECT_EQ(next_result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kOk);
}

// Tests that reloading a controlled tab on background entry while a task is
// `kReflecting` causes the next `PerformActions()` to wait for the reload
// and reply `kFrameWentAway` with a fresh tab observation.
TEST_F(
    ActorServiceSustainedPageModeTest,
    BackgroundReloadWhileReflectingRepliesFrameWentAwayWithFreshObservation) {
  const ActorTaskId task_id = CreateTask(service_);
  ActorFakeWebState* web_state = AddControlledTab(task_id);
  web_state->SetNavigationItemCount(1);

  // Move the task to `kReflecting` via an initial action batch.
  const PerformActionsResult initial_result = PerformActions(service_, task_id);
  ASSERT_EQ(initial_result.page_contexts.size(), 1u);
  ASSERT_EQ(service_->GetActiveTaskState(), ActorTaskState::kReflecting);

  service_->OnProfileEnteredBackground();
  ASSERT_EQ(web_state->sustained_page_mode(), web::SustainedPageMode::kActive);
  ASSERT_TRUE(web_state->IsLoading());

  base::test::TestFuture<PerformActionsResult> reload_future;
  service_->PerformActions(task_id, {MakeSuccessfulActorAction()}, "Stale act",
                           /*added_writable_mainframe_origins=*/{},
                           reload_future.GetCallback());
  FlushCurrentSequence();
  EXPECT_FALSE(reload_future.IsReady());

  web_state->SetLoading(false);
  const PerformActionsResult& reload_result = reload_future.Get();
  ASSERT_EQ(reload_result.action_results.size(), 1u);
  EXPECT_EQ(reload_result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kFrameWentAway);
  ASSERT_EQ(reload_result.page_contexts.size(), 1u);
  ASSERT_NE(reload_result.page_contexts[0], nullptr);
  EXPECT_EQ(reload_result.page_contexts[0]->tab_id,
            web_state->GetUniqueIdentifier());
}

// Tests that reloading a controlled tab on background entry mid-action fails
// the in-flight batch with `kFrameWentAway`, waits for the reload, and returns
// a fresh tab observation.
TEST_F(ActorServiceSustainedPageModeTest,
       BackgroundReloadMidActionRepliesFrameWentAwayWithFreshObservation) {
  const ActorTaskId task_id = CreateTask(service_);
  ActorFakeWebState* web_state = AddControlledTab(task_id);
  web_state->SetNavigationItemCount(1);

  optimization_guide::proto::Action long_wait_action;
  long_wait_action.mutable_wait()->set_wait_time_ms(5000);

  base::test::TestFuture<PerformActionsResult> act_future;
  service_->PerformActions(task_id, {long_wait_action}, "In-flight",
                           /*added_writable_mainframe_origins=*/{},
                           act_future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return service_->GetActiveTaskState() == ActorTaskState::kActing;
  }));

  service_->OnProfileEnteredBackground();
  ASSERT_EQ(web_state->sustained_page_mode(), web::SustainedPageMode::kActive);
  ASSERT_TRUE(web_state->IsLoading());
  FlushCurrentSequence();
  EXPECT_FALSE(act_future.IsReady());

  web_state->SetLoading(false);
  const PerformActionsResult& act_result = act_future.Get();
  ASSERT_EQ(act_result.action_results.size(), 1u);
  EXPECT_EQ(act_result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kFrameWentAway);
  ASSERT_EQ(act_result.page_contexts.size(), 1u);
  ASSERT_NE(act_result.page_contexts[0], nullptr);
  EXPECT_EQ(act_result.page_contexts[0]->tab_id,
            web_state->GetUniqueIdentifier());
}

// Tests that a tab controlled by a task waiting on the user is not reloaded on
// background entry.
TEST_F(ActorServiceSustainedPageModeTest,
       WaitingOnUserTaskBlocksBackgroundReload) {
  const ActorTaskId task_id = CreateTask(service_);
  ActorFakeWebState* web_state = AddControlledTab(task_id);

  // Move the task into `kReflecting`, then `kWaitingOnUser`.
  const PerformActionsResult initial_result =
      PerformActions(service_, task_id, {MakeSuccessfulActorAction()});
  ASSERT_EQ(initial_result.action_results.size(), 1u);
  ASSERT_EQ(initial_result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kOk);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service_->SetTaskInterventionDelegate(task_id, delegate);
  InterruptFuture interrupt_future;
  RequestConfirmation(service_, task_id, "Confirm", interrupt_future);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestConfirmationCalled; }));
  ASSERT_EQ(GetTask(service_, task_id)->GetState(),
            ActorTaskState::kWaitingOnUser);

  service_->OnProfileEnteredBackground();

  EXPECT_FALSE(web_state->IsLoading());
  EXPECT_EQ(web_state->sustained_page_mode(), web::SustainedPageMode::kDefault);
}

// Tests that the tab of a user-paused task is not reloaded on background entry,
// while the tab of another, unpaused task is.
TEST_F(ActorServiceSustainedPageModeTest,
       PausedTaskTabSkippedAndActiveTaskTabReloaded) {
  const ActorTaskId paused_task = CreateTask(service_);
  const ActorTaskId active_task = CreateTask(service_);
  ActorFakeWebState* paused_tab = AddControlledTab(paused_task);
  ActorFakeWebState* active_tab = AddControlledTab(active_task);

  const PerformActionsResult initial_result =
      PerformActions(service_, paused_task, {MakeSuccessfulActorAction()});
  ASSERT_EQ(initial_result.action_results.size(), 1u);
  ASSERT_EQ(initial_result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kOk);
  service_->PauseTask(paused_task);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetTask(service_, paused_task)->GetState() ==
           ActorTaskState::kPausedByUser;
  }));

  service_->OnProfileEnteredBackground();

  EXPECT_FALSE(paused_tab->IsLoading());
  EXPECT_EQ(paused_tab->sustained_page_mode(),
            web::SustainedPageMode::kDefault);
  EXPECT_TRUE(active_tab->IsLoading());
  EXPECT_EQ(active_tab->sustained_page_mode(), web::SustainedPageMode::kActive);
}

// Tests that when a tab already controlled by a `kInit` task reloads on
// background entry, the first `PerformActions()` fails once with
// `kFrameWentAway` (because the client's initial observation came from before
// the reload) and the following batch runs normally.
TEST_F(ActorServiceSustainedPageModeTest,
       BackgroundReloadInInitFailsFirstActWithFrameWentAwayOnce) {
  const ActorTaskId task_id = CreateTask(service_);
  ASSERT_EQ(service_->GetActiveTaskState(), ActorTaskState::kInit);
  ActorFakeWebState* web_state = AddControlledTab(task_id);
  web_state->SetNavigationItemCount(1);

  service_->OnProfileEnteredBackground();
  ASSERT_TRUE(web_state->IsLoading());
  web_state->SetLoading(false);

  const PerformActionsResult first_result =
      PerformActions(service_, task_id, {MakeSuccessfulActorAction()});
  ASSERT_EQ(first_result.action_results.size(), 1u);
  EXPECT_EQ(first_result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kFrameWentAway);

  const PerformActionsResult second_result =
      PerformActions(service_, task_id, {MakeSuccessfulActorAction()});
  ASSERT_EQ(second_result.action_results.size(), 1u);
  EXPECT_EQ(second_result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kOk);
}

// Tests that a tab controlled by a task in direct user takeover
// (`kPausedByActor`) is not reloaded on background entry.
TEST_F(ActorServiceSustainedPageModeTest, TakeoverTaskBlocksBackgroundReload) {
  const ActorTaskId task_id = CreateTask(service_);
  ActorFakeWebState* web_state = AddControlledTab(task_id);
  FakeActorTaskInterventionDelegate* delegate =
      [[FakeActorTaskInterventionDelegate alloc] init];
  service_->SetTaskInterventionDelegate(task_id, delegate);

  InterruptFuture interrupt_future;
  service_->InterruptTask(task_id, TakeoverInterrupt{.message = "Foo"},
                          interrupt_future.GetCallback());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return delegate.requestUserTakeoverCalled; }));
  [delegate runUserTakeoverStarted];
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetTask(service_, task_id)->GetState() ==
           ActorTaskState::kPausedByActor;
  }));

  service_->OnProfileEnteredBackground();
  EXPECT_FALSE(web_state->IsLoading());
  EXPECT_EQ(web_state->sustained_page_mode(), web::SustainedPageMode::kDefault);

  [delegate runUserTakeoverCompletion];
  ASSERT_TRUE(interrupt_future.Get().has_value());
}

// Tests that after a `kInit` reload of the initial tab, replacing the initiator
// and sending an empty `PerformActions()` batch (the single-CreateTab route)
// succeeds with an observation and no manufactured failed action result, and
// lets the following non-empty batch succeed.
TEST_F(ActorServiceSustainedPageModeTest,
       CreateTabMoveAfterInitReloadThenEmptyActionsSucceeds) {
  ScopedTestBrowser test_browser(profile_.get());
  auto initiator_owned = std::make_unique<ActorFakeWebState>();
  initiator_owned->SetBrowserState(profile_.get());
  ActorTabHelper::CreateForWebState(initiator_owned.get());
  initiator_owned->SetSustainedPageModeChangeReloads(true);
  initiator_owned->SetNavigationItemCount(1);
  ActorFakeWebState* initiator = initiator_owned.get();
  test_browser.web_state_list()->InsertWebState(
      std::move(initiator_owned),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  const ActorTaskId task_id = CreateTask(service_, "Foo", initiator);
  ASSERT_EQ(service_->GetActiveTaskState(), ActorTaskState::kInit);

  service_->OnProfileEnteredBackground();
  ASSERT_TRUE(initiator->IsLoading());
  initiator->SetLoading(false);

  web::WebState* new_web_state = CreateActorWebState(
      service_, task_id, initiator, {.replace_initiator = true});
  ASSERT_NE(new_web_state, nullptr);

  const PerformActionsResult empty_result = PerformActions(service_, task_id);
  EXPECT_TRUE(empty_result.action_results.empty());
  EXPECT_EQ(empty_result.page_contexts.size(), 1u);

  const PerformActionsResult next_result =
      PerformActions(service_, task_id, {MakeSuccessfulActorAction()});
  ASSERT_EQ(next_result.action_results.size(), 1u);
  EXPECT_EQ(next_result.action_results[0].tool_result.code(),
            mojom::ActionResultCode::kOk);
}

}  // namespace actor
