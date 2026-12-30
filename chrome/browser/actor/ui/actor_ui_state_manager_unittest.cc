// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "chrome/browser/actor/ui/actor_ui_state_manager.h"

#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/ui/actor_ui_state_manager_interface.h"
#include "chrome/browser/actor/ui/test_support/mock_actor_ui_tab_controller.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/common/actor.mojom-forward.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

namespace actor::ui {
namespace {

using ::actor::mojom::ActionResultPtr;
using ::tabs::MockTabInterface;
using ::tabs::TabFeatures;
using ::tabs::TabInterface;
using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::ReturnRef;
using ::testing::SaveArg;
using ::testing::ValuesIn;

using enum ActorTask::StoppedReason;
using enum HandoffButtonState::ControlOwnership;

class ActorUiStateManagerTest : public testing::Test {
 public:
  ActorUiStateManagerTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
  ~ActorUiStateManagerTest() override = default;

  // testing::Test:
  void SetUp() override {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/{{features::kGlicActorUi, {}},
                              {features::kGlicActor, {}},
                              {features::kGlicActorPolicyControlExemption, {}}},
        /*disabled_features=*/{});
    profile_ = TestingProfile::Builder()
                   .AddTestingFactory(
                       ActorKeyedServiceFactory::GetInstance(),
                       base::BindRepeating(
                           &ActorUiStateManagerTest::BuildActorKeyedService,
                           base::Unretained(this)))
                   .Build();

    test_tab_strip_model_delegate_.SetBrowserWindowInterface(
        &mock_browser_window_interface_);
    tab_strip_model_ = std::make_unique<TabStripModel>(
        &test_tab_strip_model_delegate_, profile());
    ON_CALL(mock_browser_window_interface_, GetTabStripModel())
        .WillByDefault(Return(tab_strip_model_.get()));

    ON_CALL(mock_tab_, GetProfile).WillByDefault(testing::Return(profile()));
    ActorKeyedService::Get(profile())->GetSurfaceRegistry().OnTabCreated(
        mock_tab_);
    MockActorUiTabController::SetupDefaultBrowserWindow(
        mock_tab(), mock_browser_window_interface_, user_data_host_);
    mock_actor_ui_tab_controller_.emplace(mock_tab());
  }

  std::unique_ptr<KeyedService> BuildActorKeyedService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    auto actor_keyed_service = std::make_unique<ActorKeyedServiceFake>(profile);
    actor_keyed_service_fake_ = actor_keyed_service.get();

    return std::move(actor_keyed_service);
  }

  void OnUiEventComplete(AsyncUiEvent event) {
    base::RunLoop loop;
    actor_ui_state_manager()->OnUiEvent(
        event, base::BindLambdaForTesting([&](ActionResultPtr result) {
          EXPECT_TRUE(IsOk(*result));
          loop.Quit();
        }));
    loop.Run();
  }

  void ExpectUiTabStateChange(const UiTabState& expected_state) {
    ON_CALL(*mock_actor_ui_tab_controller(), OnUiTabStateChange)
        .WillByDefault(
            [&](UiTabState state, base::OnceCallback<void(bool)> callback) {
              EXPECT_EQ(state, expected_state);
              std::move(callback).Run(true);
            });
  }

  ActorUiStateManager* actor_ui_state_manager() {
    return ActorUiStateManager::Get(profile());
  }

  ActorKeyedServiceFake* actor_keyed_service() {
    return actor_keyed_service_fake_;
  }

  content::BrowserTaskEnvironment& task_environment() {
    return task_environment_;
  }

  TestingProfile* profile() { return profile_.get(); }

  MockTabInterface& mock_tab() { return mock_tab_; }

  MockActorUiTabController* mock_actor_ui_tab_controller() {
    return &mock_actor_ui_tab_controller_.value();
  }

  // TODO(crbug.com/424495020): Refactor the actor_keyed_service_fake to remove
  // manual setting of task states in the below tests.
  void PauseActorTask(TaskId task_id, bool from_actor) {
    actor_keyed_service()->GetTask(task_id)->Pause(from_actor);
    if (from_actor) {
      actor_ui_state_manager()->OnUiEvent(
          TaskStateChanged(task_id, ActorTask::State::kPausedByActor));
    } else {
      actor_ui_state_manager()->OnUiEvent(
          TaskStateChanged(task_id, ActorTask::State::kPausedByUser));
    }
  }

  void ResumeActorTask(TaskId task_id) {
    actor_keyed_service()->GetTask(task_id)->Resume();
    TaskStateChanged reflecting_task_event(task_id,
                                           ActorTask::State::kReflecting);
    actor_ui_state_manager()->OnUiEvent(reflecting_task_event);
  }

  void AddTabToTask(TaskId task_id) { AddTabToTask(task_id, mock_tab()); }

  void AddTabToTask(TaskId task_id, TabInterface& tab) {
    base::RunLoop loop;
    actor_keyed_service()->GetTask(task_id)->AddActorSurface(
        ActorSurfaceHandle::From(tab.GetHandle()),
        /*stop_task_on_detach=*/true,
        base::BindLambdaForTesting([&](ActionResultPtr result) {
          EXPECT_TRUE(IsOk(*result));
          loop.Quit();
        }));
    loop.Run();
  }

  void StopActorTask(
      TaskId task_id,
      ActorTask::TaskDuration duration = ActorTask::TaskDuration::kDefault) {
    actor_keyed_service()->StopTask(task_id,
                                    ActorTask::StoppedReason::kTaskComplete);
    StopTask stop_task_event(task_id, ActorTask::State::kFinished, "Test Task",
                             mock_tab_.GetHandle(), duration);
    actor_ui_state_manager()->OnUiEvent(stop_task_event);
  }

  // Creates a task that sends UI events to ActorUiStateManager, as in
  // production. Tasks from CreateTaskForTesting() send them to a mock.
  TaskId CreateTaskWithUiEvents(
      TaskSourceInfo source_info = TestTaskSourceInfo()) {
    return actor_keyed_service()->CreateTaskWithOptions(
        std::move(source_info), &policy_checker_, actor_ui_state_manager());
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  // Outlives `profile_`, whose shutdown stops the tasks that use it.
  MockPolicyChecker policy_checker_{
      EnterprisePolicyChecker::UrlBlockReason::kNotBlocked};
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<ActorKeyedServiceFake> actor_keyed_service_fake_;
  ::ui::UnownedUserDataHost user_data_host_;
  MockBrowserWindowInterface mock_browser_window_interface_;
  MockTabInterface mock_tab_;
  TestTabStripModelDelegate test_tab_strip_model_delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  std::optional<MockActorUiTabController> mock_actor_ui_tab_controller_;
};

TEST_F(ActorUiStateManagerTest, SingleTask_RapidTaskStateChanges_Debounced) {
  std::vector<base::CallbackListSubscription> subscriptions;
  int callback_count = 0;

  subscriptions.push_back(
      actor_ui_state_manager()->RegisterActorTaskStateChange(
          base::BindLambdaForTesting(
              [&callback_count](TaskId task_id) { callback_count++; })));

  // 1. Create a task.
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  StartTask start_task_event(task_id);
  actor_ui_state_manager()->OnUiEvent(start_task_event);

  // Immediately pause and resume without waiting for the debounce delay.
  PauseActorTask(task_id, /*from_actor=*/true);
  ResumeActorTask(task_id);

  EXPECT_EQ(callback_count, 0);

  task_environment().FastForwardBy(kProfileScopedUiUpdateDebounceDelay);
  EXPECT_EQ(callback_count, 1);
}

TEST_F(ActorUiStateManagerTest,
       GetActiveTaskIds_ReturnsOnlyActivityUiTasksInAscendingOrder) {
  FakeActorFlowDelegate visible_flow_delegate(
      {.show_in_task_activity_ui = true});
  auto create_visible_task = [&]() {
    ActorTaskOptions options;
    options.flow_delegate = visible_flow_delegate.GetWeakPtr();
    return actor_keyed_service()->CreateTaskWithOptionsForTesting(
        TestTaskSourceInfo(), NoEnterprisePolicyChecker(), std::move(options));
  };

  TaskId visible_1 = create_visible_task();
  actor_keyed_service()->CreateTaskWithOptionsForTesting(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), {});
  TaskId visible_2 = create_visible_task();

  EXPECT_EQ(actor_ui_state_manager()->GetActiveTaskIds(),
            (std::vector<TaskId>{visible_1, visible_2}));
}

TEST_F(ActorUiStateManagerTest, GetActiveTaskIds_ExcludesStoppedTask) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  ASSERT_EQ(actor_ui_state_manager()->GetActiveTaskIds(),
            std::vector<TaskId>{task_id});
  StopActorTask(task_id);
  ASSERT_TRUE(actor_ui_state_manager()->GetActorTaskState(task_id).has_value());

  EXPECT_TRUE(actor_ui_state_manager()->GetActiveTaskIds().empty());
}

TEST_F(ActorUiStateManagerTest, OnActorTaskState_kCreatedNewStateCrashes) {
  EXPECT_DEATH(actor_ui_state_manager()->OnUiEvent(
                   TaskStateChanged(TaskId(123), ActorTask::State::kCreated)),
               "");
}

// TODO(https://crbug.com/493373370): Fix the flakiness.
#if defined(UNDEFINED_SANITIZER)
#define MAYBE_OnActorTaskState_FinalStateCrashes \
  DISABLED_OnActorTaskState_FinalStateCrashes
#else
#define MAYBE_OnActorTaskState_FinalStateCrashes \
  OnActorTaskState_FinalStateCrashes
#endif
TEST_F(ActorUiStateManagerTest, MAYBE_OnActorTaskState_FinalStateCrashes) {
  EXPECT_DEATH(actor_ui_state_manager()->OnUiEvent(
                   TaskStateChanged(TaskId(123), ActorTask::State::kCancelled)),
               "");
  EXPECT_DEATH(actor_ui_state_manager()->OnUiEvent(
                   TaskStateChanged(TaskId(123), ActorTask::State::kFinished)),
               "");
  EXPECT_DEATH(actor_ui_state_manager()->OnUiEvent(
                   TaskStateChanged(TaskId(123), ActorTask::State::kFailed)),
               "");
}

class ActorUiStateManagerActorTaskUiTabScopedTest
    : public ActorUiStateManagerTest,
      public testing::WithParamInterface<
          std::tuple<ActorTask::State, UiTabState>> {
 public:
  void SetUp() override { ActorUiStateManagerTest::SetUp(); }
};

TEST_P(ActorUiStateManagerActorTaskUiTabScopedTest,
       OnActorTaskState_UpdateTabScopedUi) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();

  AddTabToTask(task_id);

  auto [task_state, expected_ui_tab_state] = GetParam();
  ExpectUiTabStateChange(expected_ui_tab_state);
  actor_ui_state_manager()->OnUiEvent(TaskStateChanged(task_id, task_state));
}

const auto kActorTaskTestValues =
    std::vector<std::tuple<ActorTask::State, UiTabState>>{
        {ActorTask::State::kActing,
         UiTabState{
             .actor_overlay = {.is_active = true, .border_glow_visible = true},
             .handoff_button = {.is_active = true, .controller = kActor},
             .tab_indicator = TabIndicatorStatus::kDynamic,
             .border_glow_visible = true,
         }},
        {ActorTask::State::kReflecting,
         UiTabState{
             .actor_overlay = {.is_active = true, .border_glow_visible = true},
             .handoff_button = {.is_active = true, .controller = kActor},
             .tab_indicator = TabIndicatorStatus::kDynamic,
             .border_glow_visible = true,
         }},
        {ActorTask::State::kWaitingOnUser,
         UiTabState{
             .actor_overlay = {.is_active = true, .border_glow_visible = true},
             .handoff_button = {.is_active = true, .controller = kActor},
             .tab_indicator = TabIndicatorStatus::kStatic,
             .border_glow_visible = true,
         }},
        {ActorTask::State::kPausedByActor,
         UiTabState{
             .actor_overlay = {.is_active = false,
                               .border_glow_visible = false},
             .handoff_button = {.is_active = false, .controller = kClient},
             .tab_indicator = TabIndicatorStatus::kNone,
             .border_glow_visible = false,
         }},
        {ActorTask::State::kPausedByUser,
         UiTabState{
             .actor_overlay = {.is_active = false,
                               .border_glow_visible = false},
             .handoff_button = {.is_active = false, .controller = kClient},
             .tab_indicator = TabIndicatorStatus::kNone,
             .border_glow_visible = false,
         }}};

INSTANTIATE_TEST_SUITE_P(ActorUiStateManagerActorTaskUiTabScopedTest,
                         ActorUiStateManagerActorTaskUiTabScopedTest,
                         ValuesIn(kActorTaskTestValues));

class ActorUiStateManagerUiEventUiTabScopedTest
    : public ActorUiStateManagerTest {
 public:
  void SetUp() override { ActorUiStateManagerTest::SetUp(); }

  void VerifyUiEvent(AsyncUiEvent event, UiTabState expected_state) {
    ExpectUiTabStateChange(expected_state);
    OnUiEventComplete(event);
  }

  void VerifyUiEvent(SyncUiEvent event, UiTabState expected_state) {
    ExpectUiTabStateChange(expected_state);
    actor_ui_state_manager()->OnUiEvent(event);
  }
};

TEST_F(ActorUiStateManagerUiEventUiTabScopedTest,
       OnStartingToActOnTab_UpdatesUiCorrectly) {
  UiTabState expected_ui_tab_state{
      .actor_overlay = {.is_active = true, .border_glow_visible = true},
      .handoff_button = {.is_active = true, .controller = kActor},
      .tab_indicator = TabIndicatorStatus::kDynamic,
      .border_glow_visible = true,
  };
  VerifyUiEvent(StartingToActOnTab{mock_tab().GetHandle(), TaskId(123)},
                expected_ui_tab_state);
}

TEST_F(ActorUiStateManagerUiEventUiTabScopedTest,
       OnStartingToActOnTransientTab_UpdatesUiCorrectly) {
  TaskId task_id = actor_keyed_service()->CreateTransientTaskForTesting();
  UiTabState expected_ui_tab_state{
      .actor_overlay = {.is_active = false, .border_glow_visible = false},
      .handoff_button = {.is_active = false, .controller = kActor},
      .tab_indicator = TabIndicatorStatus::kDynamic,
      .border_glow_visible = false,
  };
  VerifyUiEvent(StartingToActOnTab{mock_tab().GetHandle(), task_id},
                expected_ui_tab_state);
}

TEST_F(ActorUiStateManagerUiEventUiTabScopedTest,
       OnStoppedActingOnTab_UpdatesUiCorrectly) {
  UiTabState expected_ui_tab_state{
      .actor_overlay = {.is_active = false},
      .handoff_button = {.is_active = false},
      .tab_indicator = TabIndicatorStatus::kNone,
      .border_glow_visible = false,
  };
  VerifyUiEvent(StoppedActingOnTab{mock_tab().GetHandle()},
                expected_ui_tab_state);
}

TEST_F(ActorUiStateManagerUiEventUiTabScopedTest,
       OnMouseMove_UpdatesUiCorrectly) {
  UiTabState expected_ui_tab_state{
      .actor_overlay = {.is_active = true,
                        .border_glow_visible = true,
                        .mouse_down = false,
                        .mouse_target = gfx::Point(100, 200)},
      .handoff_button = {.is_active = true, .controller = kActor},
      .tab_indicator = TabIndicatorStatus::kDynamic,
      .border_glow_visible = true,
  };
  VerifyUiEvent(MouseMove{mock_tab().GetHandle(), gfx::Point(100, 200),
                          TargetSource::kToolRequest},
                expected_ui_tab_state);
}

TEST_F(ActorUiStateManagerUiEventUiTabScopedTest,
       OnMouseClick_UpdatesUiCorrectly) {
  UiTabState expected_ui_tab_state{
      .actor_overlay = {.is_active = true,
                        .border_glow_visible = true,
                        .mouse_down = true},
      .handoff_button = {.is_active = true, .controller = kActor},
      .tab_indicator = TabIndicatorStatus::kDynamic,
      .border_glow_visible = true,
  };
  VerifyUiEvent(MouseClick{mock_tab().GetHandle(), mojom::ClickType::kLeft,
                           mojom::ClickCount::kSingle},
                expected_ui_tab_state);
}

TEST_F(ActorUiStateManagerUiEventUiTabScopedTest,
       OnMouseMove_Transient_UpdatesUiCorrectly) {
  TaskId task_id = actor_keyed_service()->CreateTransientTaskForTesting();
  AddTabToTask(task_id);

  UiTabState expected_ui_tab_state{
      .actor_overlay = {.is_active = false,
                        .border_glow_visible = false,
                        .mouse_down = false,
                        .mouse_target = gfx::Point(100, 200)},
      .handoff_button = {.is_active = false, .controller = kActor},
      .tab_indicator = TabIndicatorStatus::kDynamic,
      .border_glow_visible = false,
  };
  VerifyUiEvent(MouseMove{mock_tab().GetHandle(), gfx::Point(100, 200),
                          TargetSource::kToolRequest},
                expected_ui_tab_state);
}

TEST_F(ActorUiStateManagerUiEventUiTabScopedTest,
       OnMouseClick_Transient_UpdatesUiCorrectly) {
  TaskId task_id = actor_keyed_service()->CreateTransientTaskForTesting();
  AddTabToTask(task_id);

  UiTabState expected_ui_tab_state{
      .actor_overlay = {.is_active = false,
                        .border_glow_visible = false,
                        .mouse_down = true},
      .handoff_button = {.is_active = false, .controller = kActor},
      .tab_indicator = TabIndicatorStatus::kDynamic,
      .border_glow_visible = false,
  };
  VerifyUiEvent(MouseClick{mock_tab().GetHandle(), mojom::ClickType::kLeft,
                           mojom::ClickCount::kSingle},
                expected_ui_tab_state);
}

TEST_F(ActorUiStateManagerUiEventUiTabScopedTest,
       GetsInactiveTaskInfoBeforeExpiry) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  StartTask start_task_event(task_id);
  actor_ui_state_manager()->OnUiEvent(start_task_event);
  StopActorTask(task_id);

  EXPECT_EQ(actor_ui_state_manager()->GetActorTaskState(task_id),
            ActorTask::State::kFinished);
  EXPECT_EQ(actor_ui_state_manager()->GetActorTaskTitle(task_id), "Test Task");
  EXPECT_EQ(actor_ui_state_manager()->GetLastActedOnTab(task_id), &mock_tab());
  EXPECT_EQ(actor_ui_state_manager()->GetInactiveTaskCount(), 1u);
}

TEST_F(ActorUiStateManagerUiEventUiTabScopedTest,
       DoesNotGetInactiveTaskInfoAfterExpiry) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  StartTask start_task_event(task_id);
  actor_ui_state_manager()->OnUiEvent(start_task_event);
  StopActorTask(task_id);
  task_environment().FastForwardBy(base::Seconds(
      features::kGlicActorUiCompletedTaskExpiryDelaySeconds.Get()));

  EXPECT_EQ(actor_ui_state_manager()->GetActorTaskState(task_id), std::nullopt);
  EXPECT_EQ(actor_ui_state_manager()->GetActorTaskTitle(task_id), std::nullopt);
  EXPECT_EQ(actor_ui_state_manager()->GetLastActedOnTab(task_id), std::nullopt);
  EXPECT_EQ(actor_ui_state_manager()->GetInactiveTaskCount(), 0u);
}

TEST_F(ActorUiStateManagerUiEventUiTabScopedTest, GetsActiveTaskInfo) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();

  AddTabToTask(task_id);

  StartTask start_task_event(task_id);
  actor_ui_state_manager()->OnUiEvent(start_task_event);
  PauseActorTask(task_id, /*from_actor=*/true);
  EXPECT_EQ(actor_ui_state_manager()->GetActorTaskState(task_id),
            ActorTask::State::kPausedByActor);
  EXPECT_EQ(actor_ui_state_manager()->GetActorTaskTitle(task_id), "Test Task");
  EXPECT_EQ(actor_ui_state_manager()->GetLastActedOnTab(task_id), &mock_tab());
  EXPECT_EQ(actor_ui_state_manager()->GetInactiveTaskCount(), 0u);
}

TEST_F(ActorUiStateManagerUiEventUiTabScopedTest,
       GetActorTaskSourceInfo_ActiveStoppedExpiredCancelledAndUnknown) {
  // Unknown task returns std::nullopt.
  EXPECT_FALSE(actor_ui_state_manager()
                   ->GetActorTaskSourceInfo(TaskId(999))
                   .has_value());

  // Active task returns its source info.
  const TaskSourceInfo::Conversation active_conversation{
      TaskSourceInfo::Conversation::Provider::kGemini, "conv_active"};
  TaskId task_id = CreateTaskWithUiEvents(
      TaskSourceInfo(TaskSourceInfo::Client::kGlic, active_conversation));
  std::optional<TaskSourceInfo> active_info =
      actor_ui_state_manager()->GetActorTaskSourceInfo(task_id);
  ASSERT_TRUE(active_info.has_value());
  EXPECT_EQ(active_info->type, TaskSourceInfo::Client::kGlic);
  EXPECT_EQ(active_info->conversation, active_conversation);

  // Stopped (finished) task preserves source info until expiry.
  actor_keyed_service()->StopTask(task_id,
                                  ActorTask::StoppedReason::kTaskComplete);
  std::optional<TaskSourceInfo> stopped_info =
      actor_ui_state_manager()->GetActorTaskSourceInfo(task_id);
  ASSERT_TRUE(stopped_info.has_value());
  EXPECT_EQ(stopped_info->type, TaskSourceInfo::Client::kGlic);
  EXPECT_EQ(stopped_info->conversation, active_conversation);

  task_environment().FastForwardBy(base::Seconds(
      features::kGlicActorUiCompletedTaskExpiryDelaySeconds.Get()));
  EXPECT_FALSE(
      actor_ui_state_manager()->GetActorTaskSourceInfo(task_id).has_value());

  // Cancelled task is not retained after stop and returns std::nullopt.
  TaskId cancelled_task_id = CreateTaskWithUiEvents(TaskSourceInfo(
      TaskSourceInfo::Client::kGlic,
      TaskSourceInfo::Conversation{
          TaskSourceInfo::Conversation::Provider::kGemini, "conv_cancelled"}));
  ASSERT_TRUE(actor_ui_state_manager()
                  ->GetActorTaskSourceInfo(cancelled_task_id)
                  .has_value());
  actor_keyed_service()->StopTask(cancelled_task_id,
                                  ActorTask::StoppedReason::kStoppedByUser);
  EXPECT_FALSE(actor_ui_state_manager()
                   ->GetActorTaskSourceInfo(cancelled_task_id)
                   .has_value());
}

TEST_F(ActorUiStateManagerUiEventUiTabScopedTest, TransientTaskDelayShowsUi) {
  TaskId task_id = actor_keyed_service()->CreateTransientTaskForTesting();

  AddTabToTask(task_id);

  UiTabState expected_transient_state{
      .actor_overlay = {.is_active = false, .border_glow_visible = false},
      .handoff_button = {.is_active = false, .controller = kActor},
      .tab_indicator = TabIndicatorStatus::kDynamic,
      .border_glow_visible = false,
  };
  ExpectUiTabStateChange(expected_transient_state);
  actor_ui_state_manager()->OnUiEvent(
      TaskStateChanged(task_id, ActorTask::State::kActing));

  task_environment().FastForwardBy(base::Seconds(1));

  UiTabState expected_default_state{
      .actor_overlay = {.is_active = true, .border_glow_visible = true},
      .handoff_button = {.is_active = true, .controller = kActor},
      .tab_indicator = TabIndicatorStatus::kDynamic,
      .border_glow_visible = true,
  };
  ExpectUiTabStateChange(expected_default_state);
  task_environment().FastForwardBy(base::Seconds(1));

  StopActorTask(task_id, ActorTask::TaskDuration::kTransient);
}

TEST_F(ActorUiStateManagerUiEventUiTabScopedTest,
       TransientTaskTimerOverrideOnPause) {
  TaskId task_id = actor_keyed_service()->CreateTransientTaskForTesting();

  AddTabToTask(task_id);

  UiTabState expected_transient_state{
      .actor_overlay = {.is_active = false, .border_glow_visible = false},
      .handoff_button = {.is_active = false, .controller = kActor},
      .tab_indicator = TabIndicatorStatus::kDynamic,
      .border_glow_visible = false,
  };
  ExpectUiTabStateChange(expected_transient_state);
  actor_ui_state_manager()->OnUiEvent(
      TaskStateChanged(task_id, ActorTask::State::kActing));

  UiTabState expected_paused_state{
      .actor_overlay = {.is_active = false, .border_glow_visible = false},
      .handoff_button = {.is_active = false, .controller = kClient},
      .tab_indicator = TabIndicatorStatus::kNone,
      .border_glow_visible = false,
  };
  ExpectUiTabStateChange(expected_paused_state);
  PauseActorTask(task_id, /*from_actor=*/true);

  UiTabState expected_default_state{
      .actor_overlay = {.is_active = true, .border_glow_visible = true},
      .handoff_button = {.is_active = true, .controller = kActor},
      .tab_indicator = TabIndicatorStatus::kDynamic,
      .border_glow_visible = true,
  };
  ExpectUiTabStateChange(expected_default_state);
  ResumeActorTask(task_id);
}

TEST_F(ActorUiStateManagerUiEventUiTabScopedTest,
       TransientTaskTransitionDoesNotRestartTimer) {
  TaskId task_id = actor_keyed_service()->CreateTransientTaskForTesting();

  AddTabToTask(task_id);

  UiTabState expected_transient_state{
      .actor_overlay = {.is_active = false, .border_glow_visible = false},
      .handoff_button = {.is_active = false, .controller = kActor},
      .tab_indicator = TabIndicatorStatus::kDynamic,
      .border_glow_visible = false,
  };
  ExpectUiTabStateChange(expected_transient_state);
  actor_ui_state_manager()->OnUiEvent(
      TaskStateChanged(task_id, ActorTask::State::kActing));

  task_environment().FastForwardBy(base::Seconds(1));

  ExpectUiTabStateChange(expected_transient_state);
  actor_ui_state_manager()->OnUiEvent(
      TaskStateChanged(task_id, ActorTask::State::kReflecting));

  UiTabState expected_default_state{
      .actor_overlay = {.is_active = true, .border_glow_visible = true},
      .handoff_button = {.is_active = true, .controller = kActor},
      .tab_indicator = TabIndicatorStatus::kDynamic,
      .border_glow_visible = true,
  };
  ExpectUiTabStateChange(expected_default_state);
  task_environment().FastForwardBy(base::Seconds(1));
}

TEST_F(ActorUiStateManagerUiEventUiTabScopedTest,
       TransientTaskStoppedBeforeTimerExpires) {
  TaskId task_id = actor_keyed_service()->CreateTransientTaskForTesting();

  AddTabToTask(task_id);

  UiTabState expected_transient_state{
      .actor_overlay = {.is_active = false, .border_glow_visible = false},
      .handoff_button = {.is_active = false, .controller = kActor},
      .tab_indicator = TabIndicatorStatus::kDynamic,
      .border_glow_visible = false,
  };
  ExpectUiTabStateChange(expected_transient_state);
  actor_ui_state_manager()->OnUiEvent(
      TaskStateChanged(task_id, ActorTask::State::kActing));

  // Stop the task before the 2-second timer expires.
  StopActorTask(task_id, ActorTask::TaskDuration::kTransient);

  // Fast forward time. Since the task is stopped, no further UI changes
  // (like showing the default UI) should be triggered.
  EXPECT_CALL(*mock_actor_ui_tab_controller(), OnUiTabStateChange(_, _))
      .Times(0);
  task_environment().FastForwardBy(base::Seconds(2));
}

TEST_F(ActorUiStateManagerUiEventUiTabScopedTest,
       SetAndClearTabPendingActuation) {
  UiTabState expected_pending_state{
      .actor_overlay = {.is_active = false, .border_glow_visible = false},
      .handoff_button = {.is_active = false, .controller = kClient},
      .tab_indicator = TabIndicatorStatus::kDynamic,
      .border_glow_visible = false,
  };
  ExpectUiTabStateChange(expected_pending_state);
  actor_ui_state_manager()->SetTabPendingActuation(mock_tab().GetHandle());

  UiTabState expected_completed_state{
      .actor_overlay = {.is_active = false, .border_glow_visible = false},
      .handoff_button = {.is_active = false, .controller = kClient},
      .tab_indicator = TabIndicatorStatus::kNone,
      .border_glow_visible = false,
  };
  ExpectUiTabStateChange(expected_completed_state);
  EXPECT_TRUE(actor_ui_state_manager()->ClearTabPendingActuation(
      mock_tab().GetHandle()));
  EXPECT_FALSE(actor_ui_state_manager()->ClearTabPendingActuation(
      mock_tab().GetHandle()));
}

#if !BUILDFLAG(IS_ANDROID)
class ActorUiStateManagerCursorChipTest : public ActorUiStateManagerTest {
 public:
  void SetUp() override {
    ActorUiStateManagerTest::SetUp();
    scoped_feature_list_.InitAndEnableFeature(
        features::kGlicActorUiMagicCursorChip);
    EXPECT_CALL(*mock_actor_ui_tab_controller(), SetCursorChipText)
        .WillRepeatedly(SaveArg<0>(&chip_text_));

    ON_CALL(other_tab_, GetProfile).WillByDefault(Return(profile()));
    ON_CALL(other_tab_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(other_tab_user_data_host_));
    actor_keyed_service()->GetSurfaceRegistry().OnTabCreated(other_tab_);
    other_tab_controller_.emplace(other_tab_);
    EXPECT_CALL(*other_tab_controller_, SetCursorChipText)
        .WillRepeatedly(SaveArg<0>(&other_chip_text_));
  }

  // Last text sent to the cursor chip of `mock_tab()`.
  const std::string& chip_text() const { return chip_text_; }

  // A second tab, and the last text sent to its cursor chip.
  MockTabInterface& other_tab() { return other_tab_; }
  const std::string& other_chip_text() const { return other_chip_text_; }

  // Sets the task state, then sends the UI event, in production order.
  void SetTaskState(TaskId task_id, ActorTask::State state) {
    actor_keyed_service()->GetTask(task_id)->SetState(state);
    actor_ui_state_manager()->OnUiEvent(TaskStateChanged(task_id, state));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::string chip_text_;
  ::ui::UnownedUserDataHost other_tab_user_data_host_;
  MockTabInterface other_tab_;
  std::optional<MockActorUiTabController> other_tab_controller_;
  std::string other_chip_text_;
};

TEST_F(ActorUiStateManagerCursorChipTest,
       StepProgressBeforeActing_ShowsOnActing) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  AddTabToTask(task_id);

  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Searching flights"));
  EXPECT_EQ(chip_text(), "");

  SetTaskState(task_id, ActorTask::State::kActing);
  EXPECT_EQ(chip_text(), "Searching flights");
}

TEST_F(ActorUiStateManagerCursorChipTest,
       StepProgressDuringActing_RefreshesImmediately) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  AddTabToTask(task_id);
  SetTaskState(task_id, ActorTask::State::kActing);

  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Adding to cart"));
  EXPECT_EQ(chip_text(), "Adding to cart");
}

TEST_F(ActorUiStateManagerCursorChipTest,
       Reflecting_KeepsChipUntilNextActReplacesOrClears) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  AddTabToTask(task_id);
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Typing query"));
  SetTaskState(task_id, ActorTask::State::kActing);
  ASSERT_EQ(chip_text(), "Typing query");

  // Reflecting keeps the previous step's text even across long delays.
  SetTaskState(task_id, ActorTask::State::kReflecting);
  task_environment().FastForwardBy(base::Seconds(10));
  EXPECT_EQ(chip_text(), "Typing query");

  // The next act replaces the chip text when it starts acting.
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Opening menu"));
  SetTaskState(task_id, ActorTask::State::kActing);
  EXPECT_EQ(chip_text(), "Opening menu");

  // Reflecting keeps the new text, and a later act without a label clears it.
  SetTaskState(task_id, ActorTask::State::kReflecting);
  EXPECT_EQ(chip_text(), "Opening menu");
  SetTaskState(task_id, ActorTask::State::kActing);
  EXPECT_EQ(chip_text(), "");
}

TEST_F(ActorUiStateManagerCursorChipTest, PauseDuringReflecting_ClearsChip) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  AddTabToTask(task_id);
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Selecting item"));
  SetTaskState(task_id, ActorTask::State::kActing);
  SetTaskState(task_id, ActorTask::State::kReflecting);
  ASSERT_EQ(chip_text(), "Selecting item");

  PauseActorTask(task_id, /*from_actor=*/false);
  EXPECT_EQ(chip_text(), "");

  ResumeActorTask(task_id);
  EXPECT_EQ(chip_text(), "");
}

TEST_F(ActorUiStateManagerCursorChipTest,
       WaitingOnUserDuringReflecting_ClearsChip) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  AddTabToTask(task_id);
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Selecting item"));
  SetTaskState(task_id, ActorTask::State::kActing);
  SetTaskState(task_id, ActorTask::State::kReflecting);
  ASSERT_EQ(chip_text(), "Selecting item");

  SetTaskState(task_id, ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(chip_text(), "");

  SetTaskState(task_id, ActorTask::State::kActing);
  EXPECT_EQ(chip_text(), "");
}

TEST_F(ActorUiStateManagerCursorChipTest,
       PauseAndResume_ClearsChipAndWaitsForNewLabel) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  AddTabToTask(task_id);
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Selecting item"));
  SetTaskState(task_id, ActorTask::State::kActing);
  ASSERT_EQ(chip_text(), "Selecting item");

  PauseActorTask(task_id, /*from_actor=*/true);
  EXPECT_EQ(chip_text(), "");

  ResumeActorTask(task_id);
  SetTaskState(task_id, ActorTask::State::kActing);
  EXPECT_EQ(chip_text(), "");
}

TEST_F(ActorUiStateManagerCursorChipTest,
       WaitingOnUser_HidesChipAndReShowsOnActing) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  AddTabToTask(task_id);
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Confirm payment"));
  SetTaskState(task_id, ActorTask::State::kActing);
  ASSERT_EQ(chip_text(), "Confirm payment");

  SetTaskState(task_id, ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(chip_text(), "");

  SetTaskState(task_id, ActorTask::State::kActing);
  EXPECT_EQ(chip_text(), "Confirm payment");
}

TEST_F(ActorUiStateManagerCursorChipTest, StoppedActingOnTab_ClearsChip) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  AddTabToTask(task_id);
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Navigating"));
  SetTaskState(task_id, ActorTask::State::kActing);
  ASSERT_EQ(chip_text(), "Navigating");

  actor_ui_state_manager()->OnUiEvent(
      StoppedActingOnTab(mock_tab().GetHandle()));
  EXPECT_EQ(chip_text(), "");
}

TEST_F(ActorUiStateManagerCursorChipTest,
       StepProgressOnNewTab_MovesChipAndClearsOldTab) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  AddTabToTask(task_id);
  SetTaskState(task_id, ActorTask::State::kActing);
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Searching flights"));
  ASSERT_EQ(chip_text(), "Searching flights");

  AddTabToTask(task_id, other_tab());
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Comparing prices"));
  EXPECT_EQ(other_chip_text(), "Comparing prices");
  EXPECT_EQ(chip_text(), "");
}

// Known limit: a tab change alone does not move the chip. It moves on the
// next step text (see above) or on a state change other than kReflecting.
TEST_F(ActorUiStateManagerCursorChipTest,
       TabChangeWhileActing_ChipMovesOnNextStateChange) {
  TaskId task_id = CreateTaskWithUiEvents();
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  AddTabToTask(task_id);
  task->SetStepProgress("Searching flights");
  task->SetState(ActorTask::State::kActing);
  ASSERT_EQ(chip_text(), "Searching flights");

  AddTabToTask(task_id, other_tab());
  EXPECT_EQ(chip_text(), "Searching flights");
  EXPECT_EQ(other_chip_text(), "");

  task->Interrupt(/*retain_user_control=*/false);
  task->Uninterrupt(ActorTask::State::kActing);
  EXPECT_EQ(chip_text(), "");
  EXPECT_EQ(other_chip_text(), "Searching flights");
}

TEST_F(ActorUiStateManagerCursorChipTest, StopTask_ClearsChipOnEveryTab) {
  TaskId task_id = CreateTaskWithUiEvents();
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  AddTabToTask(task_id, other_tab());
  AddTabToTask(task_id);
  task->SetStepProgress("Checking out");
  task->SetState(ActorTask::State::kActing);
  ASSERT_EQ(chip_text(), "Checking out");

  // ActorTask::Stop() removes every tab, which sends StoppedActingOnTab,
  // before it sends StopTask. A user stop ends in kCancelled.
  actor_keyed_service()->StopTask(task_id, kStoppedByUser);
  EXPECT_EQ(chip_text(), "");
  EXPECT_EQ(other_chip_text(), "");
}

TEST_F(ActorUiStateManagerCursorChipTest,
       StopDuringReflecting_ClearsChipAtOnce) {
  TaskId task_id = CreateTaskWithUiEvents();
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  AddTabToTask(task_id);
  task->SetStepProgress("Checking out");
  task->SetState(ActorTask::State::kActing);
  task->SetState(ActorTask::State::kReflecting);
  ASSERT_EQ(chip_text(), "Checking out");

  actor_keyed_service()->StopTask(task_id, kStoppedByUser);
  EXPECT_EQ(chip_text(), "");
}

// The UI sees an interrupt with user control as kPausedByActor, so the chip
// follows the pause rule. Compare WaitingOnUser_HidesChipAndReShowsOnActing.
TEST_F(ActorUiStateManagerCursorChipTest,
       InterruptWithUserControl_ClearsChipAndDropsText) {
  TaskId task_id = CreateTaskWithUiEvents();
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  AddTabToTask(task_id);
  task->SetStepProgress("Signing in");
  task->SetState(ActorTask::State::kActing);
  ASSERT_EQ(chip_text(), "Signing in");

  task->Interrupt(/*retain_user_control=*/true);
  EXPECT_EQ(chip_text(), "");

  task->Uninterrupt(ActorTask::State::kActing);
  EXPECT_EQ(chip_text(), "");
}

TEST_F(ActorUiStateManagerCursorChipTest,
       ActFailsBeforeActing_NextActWithoutLabelDoesNotShowStaleText) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  AddTabToTask(task_id);

  // Act 1 completes normally.
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Act 1 step"));
  actor_ui_state_manager()->OnUiEvent(TaskActRequested(task_id));
  SetTaskState(task_id, ActorTask::State::kActing);
  ASSERT_EQ(chip_text(), "Act 1 step");
  SetTaskState(task_id, ActorTask::State::kReflecting);
  // The chip keeps the act 1 text while the task reflects.
  ASSERT_EQ(chip_text(), "Act 1 step");

  // Act 2 sends step text, but its request fails before kActing.
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Act 2 failed step"));
  actor_ui_state_manager()->OnUiEvent(TaskActRequested(task_id));

  // Act 3 sends no step text and reaches kActing.
  actor_ui_state_manager()->OnUiEvent(TaskActRequested(task_id));
  SetTaskState(task_id, ActorTask::State::kActing);
  // The text of the failed act 2 must not show.
  EXPECT_EQ(chip_text(), "");
}

TEST_F(ActorUiStateManagerCursorChipTest,
       ActFailsBeforeActing_NextActWithNewLabelShowsNewText) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  AddTabToTask(task_id);

  // Act 1 sends step text, but its request fails before kActing.
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Act 1 failed step"));
  actor_ui_state_manager()->OnUiEvent(TaskActRequested(task_id));

  // Act 2 sends new step text and reaches kActing.
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Act 2 new step"));
  actor_ui_state_manager()->OnUiEvent(TaskActRequested(task_id));
  SetTaskState(task_id, ActorTask::State::kActing);
  EXPECT_EQ(chip_text(), "Act 2 new step");
}

TEST_F(ActorUiStateManagerCursorChipTest,
       ActFailsBeforeActing_RetryWithSameLabelShowsLabel) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  AddTabToTask(task_id);

  // Act 1 sends step text, but its request fails before kActing.
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Act 1 step"));
  actor_ui_state_manager()->OnUiEvent(TaskActRequested(task_id));

  // The client retries act 1 with the same step text. TaskStepProgressUpdated
  // marks the text as unused again, so the retry shows it.
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Act 1 step"));
  actor_ui_state_manager()->OnUiEvent(TaskActRequested(task_id));
  SetTaskState(task_id, ActorTask::State::kActing);
  EXPECT_EQ(chip_text(), "Act 1 step");
}

// ActorTask::Act() rejects an act request in kWaitingOnUser. The rejected
// request must not drop the text of the act that waits for the user.
TEST_F(ActorUiStateManagerCursorChipTest,
       WaitingOnUser_RejectedActRequestKeepsText) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  AddTabToTask(task_id);

  // Act 1 sends step text and starts acting.
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Act 1 step"));
  actor_ui_state_manager()->OnUiEvent(TaskActRequested(task_id));
  SetTaskState(task_id, ActorTask::State::kActing);
  ASSERT_EQ(chip_text(), "Act 1 step");

  // Act 1 waits for the user, and a request without step text arrives.
  SetTaskState(task_id, ActorTask::State::kWaitingOnUser);
  ASSERT_EQ(chip_text(), "");
  actor_ui_state_manager()->OnUiEvent(TaskActRequested(task_id));

  // Act 1 resumes and shows its text again.
  SetTaskState(task_id, ActorTask::State::kActing);
  EXPECT_EQ(chip_text(), "Act 1 step");
}

// A request that arrives while act 1 is acting must not drop the text of
// act 1. Act 1 shows the text again when it returns to kActing after it waits
// for the user.
TEST_F(ActorUiStateManagerCursorChipTest, Acting_ExtraActRequestKeepsText) {
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  AddTabToTask(task_id);

  // Act 1 sends step text and starts acting.
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Act 1 step"));
  actor_ui_state_manager()->OnUiEvent(TaskActRequested(task_id));
  SetTaskState(task_id, ActorTask::State::kActing);
  ASSERT_EQ(chip_text(), "Act 1 step");

  // A request without step text arrives while act 1 is acting.
  actor_ui_state_manager()->OnUiEvent(TaskActRequested(task_id));

  // Act 1 waits for the user, then resumes and shows its text again.
  SetTaskState(task_id, ActorTask::State::kWaitingOnUser);
  SetTaskState(task_id, ActorTask::State::kActing);
  EXPECT_EQ(chip_text(), "Act 1 step");
}

TEST_F(ActorUiStateManagerTest, CursorChip_FlagDisabled_DoesNotUpdateChip) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGlicActorUiMagicCursorChip);
  TaskId task_id = actor_keyed_service()->CreateTaskForTesting();
  AddTabToTask(task_id);

  EXPECT_CALL(*mock_actor_ui_tab_controller(), SetCursorChipText).Times(0);
  actor_ui_state_manager()->OnUiEvent(
      TaskStepProgressUpdated(task_id, "Searching"));
  actor_ui_state_manager()->OnUiEvent(
      TaskStateChanged(task_id, ActorTask::State::kActing));
  actor_ui_state_manager()->OnUiEvent(
      StoppedActingOnTab(mock_tab().GetHandle()));
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace actor::ui
