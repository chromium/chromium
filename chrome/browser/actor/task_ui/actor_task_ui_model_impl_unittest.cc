// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/actor_task_ui_model_impl.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_flow_delegate.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/actor_user_request.h"
#include "chrome/browser/actor/actor_util.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/task_ui/actor_task_client_ui_config.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_metrics.h"
#include "chrome/browser/actor/tools/fake_tool_request.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/constants.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

namespace actor {
namespace {

using ::testing::ElementsAre;
using ::testing::Field;
using Control = ActorTaskUiModel::Control;
using Controls = ActorTaskUiModel::Controls;
using Lifecycle = ActorTaskUiModel::Lifecycle;
using State = ActorTask::State;
using TaskUiId = ActorTaskUiModel::TaskUiId;
using TaskView = ActorTaskUiModel::TaskView;

class RecordingObserver : public ActorTaskUiModel::Observer {
 public:
  void OnTaskUpdated(const TaskView& task) override {
    updated.push_back(task);
    updated_surface_alive.push_back(task.actor_surface_handle.Get() != nullptr);
  }
  void OnTaskRemoved(TaskUiId id) override { removed.push_back(id); }

  std::vector<TaskView> updated;
  std::vector<bool> updated_surface_alive;
  std::vector<TaskUiId> removed;
};

class MockActorFlowDelegate : public ActorFlowDelegate {
 public:
  // ActorFlowDelegate:
  MOCK_METHOD(void,
              OnTaskTakenOver,
              (TaskId task_id, tabs::TabHandle tab_handle),
              (override));

  base::WeakPtr<ActorFlowDelegate> GetWeakPtr() override {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<MockActorFlowDelegate> weak_ptr_factory_{this};
};

// Wires a mock browser window, tab list, and base window to `tab`.
struct MockTabWindow {
  explicit MockTabWindow(tabs::MockTabInterface& tab)
      : tab_list_registration(window.GetUnownedUserDataHost(), tab_list) {
    ON_CALL(tab, GetBrowserWindowInterface())
        .WillByDefault(testing::Return(&window));
    ON_CALL(window, GetWindow()).WillByDefault(testing::Return(&base_window));
  }

  MockBrowserWindowInterface window;
  testing::NiceMock<MockTabListInterface> tab_list;
  ::ui::ScopedUnownedUserData<TabListInterface> tab_list_registration;
  testing::NiceMock<::ui::MockBaseWindow> base_window;
};

class ActorTaskUiModelImplTest : public testing::Test {
 public:
  void SetUp() override {
    profile_ =
        TestingProfile::Builder()
            .AddTestingFactory(
                ActorKeyedServiceFactory::GetInstance(),
                base::BindRepeating([](content::BrowserContext* context)
                                        -> std::unique_ptr<KeyedService> {
                  return std::make_unique<ActorKeyedServiceFake>(
                      Profile::FromBrowserContext(context));
                }))
            .Build();
    observation_.Observe(&model());
  }

  ActorKeyedServiceFake& service() {
    return static_cast<ActorKeyedServiceFake&>(
        *ActorKeyedService::Get(profile_.get()));
  }
  ActorTaskUiModel& model() { return *service().GetActorTaskUiModel(); }

  // The Gemini conversation that a test task starts from.
  static TaskSourceInfo::Conversation GeminiConversation() {
    return {.provider = TaskSourceInfo::Conversation::Provider::kGemini,
            .id = "conversation"};
  }

  // Creates a task from `client`. The model lists only browser actuation tasks.
  // By default the task starts from a Gemini conversation, so its client allows
  // every control.
  ActorTask& CreateTask(
      TaskSourceInfo::Client client = TaskSourceInfo::Client::kBrowserActuator,
      std::optional<ActorTaskOptions> options = std::nullopt,
      std::optional<TaskSourceInfo::Conversation> conversation =
          GeminiConversation()) {
    return *service().GetTask(service().CreateTaskForTesting(
        TaskSourceInfo(client, std::move(conversation)), std::move(options)));
  }

  // Creates a task that has started acting, so that it can be interrupted.
  ActorTask& CreateRunningTask() {
    ActorTask& task = CreateTask();
    task.SetState(State::kReflecting);
    return task;
  }

  // Creates a browser actuation task bound to `handle`.
  ActorTask& CreateTaskWithSurface(ActorSurfaceHandle handle) {
    ActorTaskOptions options;
    options.webui_task_options = webui::mojom::TaskOptions::New();
    options.webui_task_options->actuation_tab_id = handle.raw_value();
    return CreateTask(TaskSourceInfo::Client::kBrowserActuator,
                      std::move(options));
  }

  // Gives `task` a tab, so that it can be taken over.
  tabs::MockTabInterface& AddTab(ActorTask& task) {
    auto tab = std::make_unique<tabs::MockTabInterface>();
    ON_CALL(*tab, GetProfile).WillByDefault(testing::Return(profile_.get()));
    service().GetSurfaceRegistry().OnTabCreated(*tab);
    AddTabToTask(*tab, task);
    tabs_.push_back(std::move(tab));
    return *tabs_.back();
  }

  // Runs the tasks posted so far, such as controls and task deletions.
  void RunPostedTasks() { task_environment_.FastForwardBy(base::TimeDelta()); }

  TaskView TaskViewOf(TaskId actor_task_id) {
    for (const TaskView& task_view : model().GetTasks()) {
      if (task_view.actor_task_id == actor_task_id) {
        return task_view;
      }
    }
    ADD_FAILURE() << "No view for " << actor_task_id;
    return TaskView();
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_{features::kGlicActor};
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  std::vector<std::unique_ptr<tabs::MockTabInterface>> tabs_;
  RecordingObserver observer_;
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation_{&observer_};
};

TEST_F(ActorTaskUiModelImplTest, AddsTaskWhenCreated) {
  const TaskId id = CreateTask().id();

  ASSERT_EQ(observer_.updated.size(), 1u);
  EXPECT_EQ(observer_.updated[0].actor_task_id, id);
  EXPECT_EQ(observer_.updated[0].lifecycle, Lifecycle::kStarting);
  EXPECT_EQ(model().GetTask(observer_.updated[0].id)->actor_task_id, id);
}

TEST_F(ActorTaskUiModelImplTest, CopiesTaskTitle) {
  ActorTaskOptions options;
  options.webui_task_options = webui::mojom::TaskOptions::New();
  options.webui_task_options->title = "Book a flight";
  const TaskId id =
      CreateTask(TaskSourceInfo::Client::kBrowserActuator, std::move(options))
          .id();

  EXPECT_EQ(TaskViewOf(id).title, "Book a flight");
}

TEST_F(ActorTaskUiModelImplTest, IgnoresTasksFromOtherClients) {
  CreateTask(TaskSourceInfo::Client::kGlic).SetState(State::kReflecting);

  EXPECT_TRUE(model().GetTasks().empty());
  EXPECT_TRUE(observer_.updated.empty());
}

TEST_F(ActorTaskUiModelImplTest, TaskFromGeminiConversationHasGeminiClient) {
  const TaskId id = CreateTask().id();

  EXPECT_EQ(TaskViewOf(id).caller_id, kGeminiClientId);
}

TEST_F(ActorTaskUiModelImplTest, TaskWithoutConversationHasNoClient) {
  const TaskId id = CreateTask(TaskSourceInfo::Client::kBrowserActuator,
                               /*options=*/std::nullopt,
                               /*conversation=*/std::nullopt)
                        .id();

  EXPECT_EQ(TaskViewOf(id).caller_id, "");
}

// A task with no client gets the default client's controls: Stop only.
TEST_F(ActorTaskUiModelImplTest, TaskWithoutClientOffersOnlyStop) {
  ActorTask& task = CreateTask(TaskSourceInfo::Client::kBrowserActuator,
                               /*options=*/std::nullopt,
                               /*conversation=*/std::nullopt);
  AddTab(task);
  task.SetState(State::kReflecting);
  const TaskView task_view = TaskViewOf(task.id());
  ASSERT_EQ(task_view.lifecycle, Lifecycle::kRunning);
  EXPECT_EQ(task_view.allowed_controls, Controls({Control::kStop}));

  // Controls the client doesn't allow do nothing.
  model().Pause(task_view.id);
  RunPostedTasks();
  EXPECT_EQ(task.GetState(), State::kReflecting);
}

TEST_F(ActorTaskUiModelImplTest, GetTaskReturnsNulloptForUnknownId) {
  CreateTask();
  EXPECT_FALSE(model().GetTask(TaskUiId(1000)).has_value());
}

TEST_F(ActorTaskUiModelImplTest, ListsMostRecentlyStartedFirst) {
  const TaskId first = CreateTask().id();
  task_environment_.FastForwardBy(base::Seconds(1));
  const TaskId second = CreateTask().id();
  // Same start time as `second`.
  const TaskId third = CreateTask().id();

  EXPECT_THAT(model().GetTasks(),
              ElementsAre(Field(&TaskView::actor_task_id, third),
                          Field(&TaskView::actor_task_id, second),
                          Field(&TaskView::actor_task_id, first)));
}

TEST_F(ActorTaskUiModelImplTest, MapsStateToLifecycle) {
  ActorTask& task = CreateRunningTask();
  EXPECT_EQ(TaskViewOf(task.id()).lifecycle, Lifecycle::kRunning);

  task.Pause(/*from_actor=*/false);
  EXPECT_EQ(observer_.updated.back().lifecycle, Lifecycle::kPaused);

  task.Resume();
  EXPECT_EQ(observer_.updated.back().lifecycle, Lifecycle::kRunning);

  task.Pause(/*from_actor=*/true);
  EXPECT_EQ(observer_.updated.back().lifecycle, Lifecycle::kNeedsUser);

  ActorTask& waiting = CreateRunningTask();
  waiting.Interrupt(/*retain_user_control=*/false,
                    ActorTask::InterruptReason::kWaitingUserConfirmation);
  EXPECT_EQ(TaskViewOf(waiting.id()).lifecycle, Lifecycle::kNeedsUser);

  ActorTask& stopped = CreateRunningTask();
  service().StopTask(stopped.id(), ActorTask::StoppedReason::kStoppedByUser);
  EXPECT_EQ(observer_.updated.back().lifecycle, Lifecycle::kCancelled);
}

TEST_F(ActorTaskUiModelImplTest, DoesNotNotifyWhenTaskViewIsUnchanged) {
  ActorTask& task = CreateTask();
  task.SetState(State::kActing);
  ASSERT_EQ(observer_.updated.size(), 2u);

  // Both states map to `kRunning`, so the view doesn't change.
  task.SetState(State::kReflecting);
  EXPECT_EQ(observer_.updated.size(), 2u);
}

TEST_F(ActorTaskUiModelImplTest, InterruptReasonBecomesUserRequest) {
  using enum ActorTask::InterruptReason;
  static constexpr struct {
    ActorTask::InterruptReason reason;
    UserRequest::Kind kind;
  } kCases[] = {
      {kWaitingUserConfirmation, UserRequest::Kind::kConfirmation},
      {kWaitingUserNavigationConfirmation, UserRequest::Kind::kConfirmation},
      {kWaitingUserInput, UserRequest::Kind::kReply},
      {kWaitingUserClarification, UserRequest::Kind::kReply},
      {kWaitingUserTakeOver, UserRequest::Kind::kActOnPage},
      {kWaitingIrrelevantUserInput, UserRequest::Kind::kOther},
  };
  for (const auto& test_case : kCases) {
    ActorTask& task = CreateRunningTask();
    task.Interrupt(/*retain_user_control=*/false, test_case.reason);

    const TaskView task_view = TaskViewOf(task.id());
    EXPECT_EQ(task_view.lifecycle, Lifecycle::kNeedsUser);
    ASSERT_TRUE(task_view.user_request);
    EXPECT_EQ(task_view.user_request->kind, test_case.kind);
  }
}

TEST_F(ActorTaskUiModelImplTest, PausedByActorAsksUserToActOnPage) {
  ActorTask& task = CreateRunningTask();
  task.Pause(/*from_actor=*/true);

  const TaskView task_view = TaskViewOf(task.id());
  EXPECT_EQ(task_view.lifecycle, Lifecycle::kNeedsUser);
  ASSERT_TRUE(task_view.user_request);
  EXPECT_EQ(task_view.user_request->kind, UserRequest::Kind::kActOnPage);

  task.Resume();
  EXPECT_FALSE(TaskViewOf(task.id()).user_request);
}

TEST_F(ActorTaskUiModelImplTest, PausedByActorReplacesEarlierInterruptReason) {
  ActorTask& task = CreateRunningTask();
  task.Interrupt(/*retain_user_control=*/false,
                 ActorTask::InterruptReason::kWaitingUserConfirmation);
  task.Pause(/*from_actor=*/true);
  EXPECT_EQ(task.GetInterruptReason(), std::nullopt);

  const TaskView task_view = TaskViewOf(task.id());
  ASSERT_TRUE(task_view.user_request);
  EXPECT_EQ(task_view.user_request->kind, UserRequest::Kind::kActOnPage);
}

TEST_F(ActorTaskUiModelImplTest, StepProgressAddsWorklogEntries) {
  ActorTask& task = CreateRunningTask();
  task.SetStepProgress("Opening the page");
  task_environment_.FastForwardBy(base::Seconds(1));
  task.SetStepProgress("Filling in the form");
  task.SetStepProgress("");

  const TaskView task_view = TaskViewOf(task.id());
  ASSERT_EQ(task_view.worklog.size(), 2u);
  EXPECT_EQ(task_view.worklog[0].text, "Opening the page");
  EXPECT_EQ(task_view.worklog[1].text, "Filling in the form");
  EXPECT_EQ(task_view.worklog[1].time - task_view.worklog[0].time,
            base::Seconds(1));
  EXPECT_EQ(observer_.updated.back().worklog.size(), 2u);
}

// Surfaces decide how many entries to show, so the model drops none.
TEST_F(ActorTaskUiModelImplTest, KeepsWholeWorklog) {
  constexpr size_t kEntryCount = 51;
  ActorTask& task = CreateRunningTask();
  for (size_t i = 0; i < kEntryCount; ++i) {
    task.SetStepProgress("Step " + base::NumberToString(i));
  }

  const TaskView task_view = TaskViewOf(task.id());
  ASSERT_EQ(task_view.worklog.size(), kEntryCount);
  for (size_t i = 0; i < kEntryCount; ++i) {
    EXPECT_EQ(task_view.worklog[i].text, "Step " + base::NumberToString(i));
  }
}

// An observer that checks, on every update, that the service already lists
// the task.
class ServiceListsTaskObserver : public ActorTaskUiModel::Observer {
 public:
  explicit ServiceListsTaskObserver(ActorKeyedService& service)
      : service_(service) {}

  void OnTaskUpdated(const TaskView& task) override {
    ++update_count_;
    EXPECT_TRUE(service_->GetTask(*task.actor_task_id));
  }

  int update_count() const { return update_count_; }

 private:
  const raw_ref<ActorKeyedService> service_;
  int update_count_ = 0;
};

TEST_F(ActorTaskUiModelImplTest, ListsTaskWithInitialSurfaceOnceServiceDoes) {
  auto allow_headless = SetSupportsHeadlessSurfaceCreationForTesting(true);
  ServiceListsTaskObserver observer(service());
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&observer);
  observation.Observe(&model());

  // A headless task gets its actor surface before the service lists it.
  ActorTaskOptions options;
  options.execution_mode = proto::TargetSurface::HEADLESS;
  ActorTask& task =
      CreateTask(TaskSourceInfo::Client::kBrowserActuator, std::move(options));

  EXPECT_EQ(observer.update_count(), 1);
  ASSERT_FALSE(task.GetLastActuatedActorSurface().is_null());
  EXPECT_EQ(TaskViewOf(task.id()).actor_surface_handle,
            task.GetLastActuatedActorSurface());
}

TEST_F(ActorTaskUiModelImplTest, NotifiesWhenActorSurfacesChangeInPlace) {
  ActorTask& task = CreateRunningTask();
  const size_t update_count = observer_.updated.size();

  // For example, a headless actor surface moved into a tab: the handle stays
  // the same, but the tab behind it changes.
  service().NotifyTaskSurfacesChanged(task);

  EXPECT_EQ(observer_.updated.size(), update_count + 1);
}

TEST_F(ActorTaskUiModelImplTest, IgnoresStepProgressOfUnlistedOrEndedTasks) {
  ActorTask& other_client = CreateTask(TaskSourceInfo::Client::kGlic);
  service().NotifyTaskStepProgressChanged(other_client, "Opening the page");
  EXPECT_TRUE(model().GetTasks().empty());

  ActorTask& task = CreateRunningTask();
  service().StopTask(task.id(), ActorTask::StoppedReason::kTaskComplete);
  const size_t update_count = observer_.updated.size();
  // `task` stays alive until a posted task deletes it.
  service().NotifyTaskStepProgressChanged(task, "Too late");
  EXPECT_EQ(observer_.updated.size(), update_count);
  EXPECT_TRUE(TaskViewOf(task.id()).worklog.empty());
}

TEST_F(ActorTaskUiModelImplTest, IgnoresActorSurfaceChangesOfEndedTasks) {
  ActorTask& task = CreateRunningTask();
  service().StopTask(task.id(), ActorTask::StoppedReason::kTaskComplete);
  const size_t update_count = observer_.updated.size();
  // `task` stays alive until a posted task deletes it.
  service().NotifyTaskSurfacesChanged(task);
  EXPECT_EQ(observer_.updated.size(), update_count);
}

TEST_F(ActorTaskUiModelImplTest,
       DoesNotNotifyWhenRequestAndWorklogAreUnchanged) {
  ActorTask& task = CreateRunningTask();
  task.SetStepProgress("Opening the page");
  task.Interrupt(/*retain_user_control=*/true,
                 ActorTask::InterruptReason::kWaitingUserTakeOver);
  const TaskView before = TaskViewOf(task.id());
  ASSERT_TRUE(before.user_request);
  ASSERT_EQ(before.worklog.size(), 1u);
  const size_t update_count = observer_.updated.size();

  // A new state with the same lifecycle, user request, and worklog.
  task.Pause(/*from_actor=*/true);
  ASSERT_EQ(task.GetState(), State::kPausedByActor);
  EXPECT_EQ(observer_.updated.size(), update_count);
  EXPECT_EQ(TaskViewOf(task.id()), before);
}

TEST_F(ActorTaskUiModelImplTest, KeepsLastSurfaceAfterTaskEnds) {
  ActorTask& task = CreateTask();
  const TaskId id = task.id();
  tabs::MockTabInterface tab;
  ON_CALL(tab, GetProfile).WillByDefault(testing::Return(profile_.get()));
  service().GetSurfaceRegistry().OnTabCreated(tab);
  AddTabToTask(tab, task);

  const ActorSurfaceHandle handle = ActorSurfaceHandle::From(tab.GetHandle());
  EXPECT_EQ(TaskViewOf(id).actor_surface_handle, handle);

  service().StopTask(id, ActorTask::StoppedReason::kTaskComplete);
  EXPECT_EQ(TaskViewOf(id).actor_surface_handle, handle);
}

TEST_F(ActorTaskUiModelImplTest,
       NotifiesAfterServiceOwnedHeadlessSurfaceIsDestroyedOnStop) {
  auto allow_headless = SetSupportsHeadlessSurfaceCreationForTesting(true);

  ActorTaskOptions options;
  options.execution_mode = proto::TargetSurface::HEADLESS;
  const ActorTask& task =
      CreateTask(TaskSourceInfo::Client::kBrowserActuator, std::move(options));
  const TaskId id = task.id();
  const ActorSurfaceHandle handle = task.GetLastActuatedActorSurface();
  ASSERT_FALSE(handle.is_null());

  ASSERT_FALSE(observer_.updated.empty());
  EXPECT_TRUE(observer_.updated_surface_alive.back());

  const size_t count_before = observer_.updated.size();
  service().StopTask(id, ActorTask::StoppedReason::kTaskComplete);

  ASSERT_GT(observer_.updated.size(), count_before);
  EXPECT_EQ(observer_.updated.back().actor_task_id, id);
  EXPECT_EQ(observer_.updated.back().lifecycle, Lifecycle::kSucceeded);
  EXPECT_EQ(observer_.updated.back().actor_surface_handle, handle);
  EXPECT_FALSE(observer_.updated_surface_alive.back());
  EXPECT_EQ(TaskViewOf(id).actor_surface_handle, handle);
}

TEST_F(ActorTaskUiModelImplTest,
       NotifiesAfterCallerOwnedHeadlessSurfaceIsDestroyed) {
  std::optional<ScopedHeadlessActorSurface> surface =
      service().CreateHeadlessActorSurface();
  const ActorSurfaceHandle handle = surface->actor_surface_handle();
  const TaskId id = CreateTaskWithSurface(handle).id();

  ASSERT_EQ(TaskViewOf(id).actor_surface_handle, handle);
  ASSERT_NE(handle.Get(), nullptr);

  const size_t count_before = observer_.updated.size();
  surface.reset();

  ASSERT_GT(observer_.updated.size(), count_before);
  EXPECT_EQ(observer_.updated.back().actor_task_id, id);
  EXPECT_EQ(observer_.updated.back().lifecycle, Lifecycle::kCancelled);
  EXPECT_EQ(observer_.updated.back().actor_surface_handle, handle);
  EXPECT_FALSE(observer_.updated_surface_alive.back());
  EXPECT_EQ(TaskViewOf(id).actor_surface_handle, handle);
}

TEST_F(ActorTaskUiModelImplTest,
       NotifiesAfterCallerOwnedHeadlessSurfaceDestroyedPostCompletion) {
  std::optional<ScopedHeadlessActorSurface> surface =
      service().CreateHeadlessActorSurface();
  const ActorSurfaceHandle handle = surface->actor_surface_handle();
  const TaskId id = CreateTaskWithSurface(handle).id();

  service().StopTask(id, ActorTask::StoppedReason::kTaskComplete);
  RunPostedTasks();
  ASSERT_NE(handle.Get(), nullptr);
  const TaskView before = TaskViewOf(id);
  ASSERT_EQ(before.lifecycle, Lifecycle::kSucceeded);
  ASSERT_EQ(before.actor_surface_handle, handle);

  const size_t count_before = observer_.updated.size();
  surface.reset();

  // The view is unchanged; only the surface behind its handle is gone.
  ASSERT_EQ(observer_.updated.size(), count_before + 1);
  EXPECT_EQ(observer_.updated.back(), before);
  EXPECT_FALSE(observer_.updated_surface_alive.back());
  EXPECT_EQ(TaskViewOf(id), before);
}

TEST_F(ActorTaskUiModelImplTest,
       DoesNotNotifyUnrelatedOrNullHandleTasksOnHeadlessDestroy) {
  CreateTask();

  ActorTask& tab_task = CreateRunningTask();
  AddTab(tab_task);

  std::optional<ScopedHeadlessActorSurface> other_surface =
      service().CreateHeadlessActorSurface();
  const ActorSurfaceHandle other_handle = other_surface->actor_surface_handle();
  CreateTaskWithSurface(other_handle);

  std::optional<ScopedHeadlessActorSurface> surface =
      service().CreateHeadlessActorSurface();
  const ActorSurfaceHandle handle = surface->actor_surface_handle();
  const TaskId matching_id = CreateTaskWithSurface(handle).id();
  service().StopTask(matching_id, ActorTask::StoppedReason::kTaskComplete);
  RunPostedTasks();
  ASSERT_NE(handle.Get(), nullptr);
  ASSERT_NE(other_handle.Get(), nullptr);

  const size_t update_count_before = observer_.updated.size();
  surface.reset();

  EXPECT_NE(other_handle.Get(), nullptr);
  ASSERT_EQ(observer_.updated.size(), update_count_before + 1);
  EXPECT_EQ(observer_.updated.back().actor_task_id, matching_id);
  EXPECT_EQ(observer_.updated.back().actor_surface_handle, handle);
  EXPECT_FALSE(observer_.updated_surface_alive.back());
}

TEST_F(ActorTaskUiModelImplTest,
       NotifiesAllMatchingTasksWhenSharedHeadlessSurfaceIsDestroyed) {
  std::optional<ScopedHeadlessActorSurface> surface =
      service().CreateHeadlessActorSurface();
  const ActorSurfaceHandle handle = surface->actor_surface_handle();

  const TaskId first_id = CreateTaskWithSurface(handle).id();
  service().StopTask(first_id, ActorTask::StoppedReason::kTaskComplete);
  const TaskId second_id = CreateTaskWithSurface(handle).id();
  service().StopTask(second_id, ActorTask::StoppedReason::kTaskComplete);
  RunPostedTasks();
  ASSERT_NE(handle.Get(), nullptr);

  const size_t count_before = observer_.updated.size();
  surface.reset();

  ASSERT_EQ(observer_.updated.size(), count_before + 2);
  EXPECT_EQ(observer_.updated[count_before].actor_task_id, first_id);
  EXPECT_EQ(observer_.updated[count_before].lifecycle, Lifecycle::kSucceeded);
  EXPECT_EQ(observer_.updated[count_before].actor_surface_handle, handle);
  EXPECT_FALSE(observer_.updated_surface_alive[count_before]);
  EXPECT_EQ(observer_.updated[count_before + 1].actor_task_id, second_id);
  EXPECT_EQ(observer_.updated[count_before + 1].lifecycle,
            Lifecycle::kSucceeded);
  EXPECT_EQ(observer_.updated[count_before + 1].actor_surface_handle, handle);
  EXPECT_FALSE(observer_.updated_surface_alive[count_before + 1]);
}

TEST_F(ActorTaskUiModelImplTest, NotifiesWhenTabClosesAfterTaskEnds) {
  ActorTask& task = CreateTask();
  const TaskId id = task.id();
  tabs::MockTabInterface& tab = AddTab(task);
  service().StopTask(id, ActorTask::StoppedReason::kTaskComplete);
  RunPostedTasks();
  const TaskView before = TaskViewOf(id);
  ASSERT_EQ(before.actor_surface_handle,
            ActorSurfaceHandle::From(tab.GetHandle()));

  const size_t count_before = observer_.updated.size();
  // `ActorSurfaceTabHelper` calls this when the tab is destroyed.
  service().GetSurfaceRegistry().OnTabWillBeDestroyed(tab.GetHandle());

  // The view is unchanged; only the tab behind its handle is gone.
  ASSERT_EQ(observer_.updated.size(), count_before + 1);
  EXPECT_EQ(observer_.updated.back(), before);
  EXPECT_FALSE(observer_.updated_surface_alive.back());
}

TEST_F(ActorTaskUiModelImplTest, KeepsFinishedTaskAfterServiceDropsIt) {
  ActorTask& task = CreateRunningTask();
  const TaskId id = task.id();
  base::WeakPtr<ActorTask> weak_task = task.GetWeakPtr();
  task.SetStepProgress("Opening the page");
  service().StopTask(id, ActorTask::StoppedReason::kTaskComplete);
  // The service deletes the task in a posted task.
  task_environment_.FastForwardBy(base::TimeDelta());
  ASSERT_FALSE(weak_task);

  const TaskView task_view = TaskViewOf(id);
  EXPECT_EQ(task_view.lifecycle, Lifecycle::kSucceeded);
  EXPECT_EQ(task_view.worklog.size(), 1u);
  EXPECT_TRUE(observer_.removed.empty());
}

// Puts a task into the state a controls test needs. The task starts in
// `kCreated` and has a tab.
using TaskSetup = void (*)(ActorKeyedService& service, ActorTask& task);

struct AllowedControlsCase {
  const char* name;
  TaskSetup setup;
  Controls expected_controls;
};

class ActorTaskUiModelImplAllowedControlsTest
    : public ActorTaskUiModelImplTest,
      public testing::WithParamInterface<AllowedControlsCase> {};

TEST_P(ActorTaskUiModelImplAllowedControlsTest, OffersControlsForState) {
  ActorTask& task = CreateTask();
  AddTab(task);
  GetParam().setup(service(), task);

  EXPECT_EQ(TaskViewOf(task.id()).allowed_controls,
            GetParam().expected_controls);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ActorTaskUiModelImplAllowedControlsTest,
    testing::Values(
        AllowedControlsCase{"Starting", [](ActorKeyedService&, ActorTask&) {},
                            Controls({Control::kStop})},
        AllowedControlsCase{
            "Running",
            [](ActorKeyedService&, ActorTask& task) {
              task.SetState(State::kReflecting);
            },
            Controls({Control::kStop, Control::kPause, Control::kTakeOver})},
        AllowedControlsCase{
            "PausedByUser",
            [](ActorKeyedService&, ActorTask& task) {
              task.SetState(State::kReflecting);
              task.Pause(/*from_actor=*/false);
            },
            Controls({Control::kStop, Control::kTakeOver, Control::kResume})},
        // The actor handed the page to the user.
        AllowedControlsCase{
            "PausedByActor",
            [](ActorKeyedService&, ActorTask& task) {
              task.SetState(State::kReflecting);
              task.Pause(/*from_actor=*/true);
            },
            Controls({Control::kStop, Control::kTakeOver, Control::kResume})},
        AllowedControlsCase{"TakenOver",
                            [](ActorKeyedService&, ActorTask& task) {
                              task.SetState(State::kReflecting);
                              task.TakeOver(tabs::TabHandle());
                            },
                            Controls({Control::kStop, Control::kResume})},
        // Resuming or taking over would skip the answer the caller collects.
        AllowedControlsCase{
            "WaitingForCallerAnswer",
            [](ActorKeyedService&, ActorTask& task) {
              task.SetState(State::kReflecting);
              task.Interrupt(
                  /*retain_user_control=*/false,
                  ActorTask::InterruptReason::kWaitingUserConfirmation);
            },
            Controls({Control::kStop})},
        AllowedControlsCase{
            "InterruptedWithUserControl",
            [](ActorKeyedService&, ActorTask& task) {
              task.SetState(State::kReflecting);
              task.Interrupt(/*retain_user_control=*/true,
                             ActorTask::InterruptReason::kWaitingUserTakeOver);
            },
            Controls({Control::kStop, Control::kTakeOver, Control::kResume})},
        AllowedControlsCase{"Succeeded",
                            [](ActorKeyedService& service, ActorTask& task) {
                              task.SetState(State::kReflecting);
                              service.StopTask(
                                  task.id(),
                                  ActorTask::StoppedReason::kTaskComplete);
                            },
                            Controls()},
        AllowedControlsCase{"Failed",
                            [](ActorKeyedService& service, ActorTask& task) {
                              task.SetState(State::kReflecting);
                              service.StopTask(
                                  task.id(),
                                  ActorTask::StoppedReason::kModelError);
                            },
                            Controls()},
        AllowedControlsCase{"Cancelled",
                            [](ActorKeyedService& service, ActorTask& task) {
                              task.SetState(State::kReflecting);
                              service.StopTask(
                                  task.id(),
                                  ActorTask::StoppedReason::kStoppedByUser);
                            },
                            Controls()}),
    [](const testing::TestParamInfo<AllowedControlsCase>& info) {
      return std::string(info.param.name);
    });

TEST_F(ActorTaskUiModelImplTest, TakeOverNotOfferedAfterTabRemovedFromTask) {
  ActorTask& task = CreateRunningTask();
  tabs::MockTabInterface& tab = AddTab(task);
  const TaskUiId id = TaskViewOf(task.id()).id;
  ASSERT_TRUE(model().GetTask(id)->allowed_controls.Has(Control::kTakeOver));

  // The tab is still alive, as when a close tool detaches it before closing.
  task.RemoveActorSurface(ActorSurfaceHandle::From(tab.GetHandle()));
  EXPECT_FALSE(model().GetTask(id)->allowed_controls.Has(Control::kTakeOver));
  EXPECT_EQ(model().GetTask(id)->actor_surface_handle,
            ActorSurfaceHandle::From(tab.GetHandle()));

  model().TakeOver(id);
  RunPostedTasks();
  EXPECT_EQ(task.GetState(), State::kReflecting);
  EXPECT_FALSE(task.IsTakenOver());
}

TEST_F(ActorTaskUiModelImplTest, OffersTakeOverOnlyForTaskWithLiveSurface) {
  ActorTask& without_surface = CreateRunningTask();
  EXPECT_FALSE(TaskViewOf(without_surface.id())
                   .allowed_controls.Has(Control::kTakeOver));

  ActorTask& with_tab = CreateRunningTask();
  AddTab(with_tab);
  EXPECT_TRUE(
      TaskViewOf(with_tab.id()).allowed_controls.Has(Control::kTakeOver));

  auto allow_headless = SetSupportsHeadlessSurfaceCreationForTesting(true);
  ActorTaskOptions options;
  options.execution_mode = proto::TargetSurface::HEADLESS;
  ActorTask& with_headless =
      CreateTask(TaskSourceInfo::Client::kBrowserActuator, std::move(options));
  with_headless.SetState(State::kReflecting);
  const TaskUiId headless_id = TaskViewOf(with_headless.id()).id;
  EXPECT_TRUE(
      model().GetTask(headless_id)->allowed_controls.Has(Control::kTakeOver));

  // A caller-owned headless surface (not owned by the task) cannot be promoted
  // by `ActorKeyedService::PromoteHeadlessActorSurfaceForTask()`, so
  // `Control::kTakeOver` is not offered.
  std::optional<ScopedHeadlessActorSurface> caller_owned =
      service().CreateHeadlessActorSurface();
  ASSERT_TRUE(caller_owned.has_value());
  ActorTask& with_caller_headless = CreateRunningTask();
  base::test::TestFuture<mojom::ActionResultPtr> add_surface_future;
  with_caller_headless.AddActorSurface(caller_owned->actor_surface_handle(),
                                       /*stop_task_on_detach=*/false,
                                       add_surface_future.GetCallback());
  ASSERT_TRUE(IsOk(*add_surface_future.Take()));
  EXPECT_FALSE(TaskViewOf(with_caller_headless.id())
                   .allowed_controls.Has(Control::kTakeOver));

  // Without a normal browser window to promote into, TakeOver is a safe no-op
  // and does not record a control metric.
  base::HistogramTester histograms;
  model().TakeOver(headless_id);
  RunPostedTasks();
  EXPECT_EQ(with_headless.GetState(), State::kReflecting);
  EXPECT_FALSE(with_headless.IsTakenOver());
  histograms.ExpectTotalCount("Actor.TaskUi.Control", 0);
}

struct ControlCase {
  const char* name;
  // Runs on a task that is running and has a tab.
  TaskSetup setup;
  Control control;
  Lifecycle expected_lifecycle;
  // The task's state after the control, or nullopt if the control ends the
  // task, which the service then deletes.
  std::optional<State> expected_state;
};

class ActorTaskUiModelImplControlTest
    : public ActorTaskUiModelImplTest,
      public testing::WithParamInterface<ControlCase> {
 protected:
  void CallControl(TaskUiId id, Control control) {
    switch (control) {
      case Control::kStop:
        model().Stop(id);
        return;
      case Control::kPause:
        model().Pause(id);
        return;
      case Control::kTakeOver:
        model().TakeOver(id);
        return;
      case Control::kResume:
        model().Resume(id);
        return;
    }
  }
};

TEST_P(ActorTaskUiModelImplControlTest, ControlActsOnTask) {
  ActorTask& task = CreateRunningTask();
  AddTab(task);
  GetParam().setup(service(), task);
  const TaskUiId id = TaskViewOf(task.id()).id;
  ASSERT_TRUE(model().GetTask(id)->allowed_controls.Has(GetParam().control));
  base::WeakPtr<ActorTask> weak_task = task.GetWeakPtr();
  const size_t update_count = observer_.updated.size();

  CallControl(id, GetParam().control);
  // Controls run in a posted task.
  EXPECT_EQ(observer_.updated.size(), update_count);
  RunPostedTasks();

  EXPECT_EQ(model().GetTask(id)->lifecycle, GetParam().expected_lifecycle);
  if (!GetParam().expected_state) {
    EXPECT_FALSE(weak_task);
    return;
  }
  ASSERT_TRUE(weak_task);
  EXPECT_EQ(weak_task->GetState(), *GetParam().expected_state);
  if (GetParam().expected_lifecycle == Lifecycle::kRunning) {
    EXPECT_TRUE(weak_task->IsUnderActorControl());
    EXPECT_FALSE(weak_task->IsTakenOver());
  }
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ActorTaskUiModelImplControlTest,
    testing::Values(
        ControlCase{"PauseRunningTask", [](ActorKeyedService&, ActorTask&) {},
                    Control::kPause, Lifecycle::kPaused, State::kPausedByUser},
        ControlCase{"ResumePausedTask",
                    [](ActorKeyedService&, ActorTask& task) {
                      task.Pause(/*from_actor=*/false);
                    },
                    Control::kResume, Lifecycle::kRunning, State::kReflecting},
        ControlCase{"TakeOverRunningTask",
                    [](ActorKeyedService&, ActorTask&) {}, Control::kTakeOver,
                    Lifecycle::kUserInControl, State::kPausedByUser},
        // A pause and a takeover end in the same state; only the takeover is
        // reported as `kUserInControl`.
        ControlCase{"TakeOverTaskPausedByUser",
                    [](ActorKeyedService&, ActorTask& task) {
                      task.Pause(/*from_actor=*/false);
                    },
                    Control::kTakeOver, Lifecycle::kUserInControl,
                    State::kPausedByUser},
        ControlCase{"TakeOverTaskPausedByActorKeepsItsState",
                    [](ActorKeyedService&, ActorTask& task) {
                      task.Pause(/*from_actor=*/true);
                    },
                    Control::kTakeOver, Lifecycle::kUserInControl,
                    State::kPausedByActor},
        ControlCase{"ResumeTakenOverTask",
                    [](ActorKeyedService&, ActorTask& task) {
                      task.Pause(/*from_actor=*/true);
                      task.TakeOver(tabs::TabHandle());
                    },
                    Control::kResume, Lifecycle::kRunning, State::kReflecting},
        ControlCase{"ResumeInterruptedTaskThatGaveUserControl",
                    [](ActorKeyedService&, ActorTask& task) {
                      task.Interrupt(
                          /*retain_user_control=*/true,
                          ActorTask::InterruptReason::kWaitingUserTakeOver);
                    },
                    Control::kResume, Lifecycle::kRunning, State::kReflecting},
        ControlCase{"ResumeTakenOverInterruptedTask",
                    [](ActorKeyedService&, ActorTask& task) {
                      task.Interrupt(
                          /*retain_user_control=*/true,
                          ActorTask::InterruptReason::kWaitingUserTakeOver);
                      task.TakeOver(tabs::TabHandle());
                    },
                    Control::kResume, Lifecycle::kRunning, State::kReflecting},
        ControlCase{"StopRunningTask", [](ActorKeyedService&, ActorTask&) {},
                    Control::kStop, Lifecycle::kCancelled, std::nullopt}),
    [](const testing::TestParamInfo<ControlCase>& info) {
      return std::string(info.param.name);
    });

TEST_F(ActorTaskUiModelImplTest, ControlsNotAllowedDoNothing) {
  ActorTask& starting = CreateTask();
  model().Pause(TaskViewOf(starting.id()).id);

  ActorTask& waiting = CreateRunningTask();
  waiting.Interrupt(/*retain_user_control=*/false,
                    ActorTask::InterruptReason::kWaitingUserConfirmation);
  model().Resume(TaskViewOf(waiting.id()).id);

  ActorTask& without_tab = CreateRunningTask();
  model().TakeOver(TaskViewOf(without_tab.id()).id);

  const size_t update_count = observer_.updated.size();
  RunPostedTasks();
  EXPECT_EQ(starting.GetState(), State::kCreated);
  EXPECT_EQ(waiting.GetState(), State::kWaitingOnUser);
  EXPECT_EQ(without_tab.GetState(), State::kReflecting);
  EXPECT_EQ(observer_.updated.size(), update_count);
}

TEST_F(ActorTaskUiModelImplTest, ControlChecksTaskAgainWhenItRuns) {
  ActorTask& task = CreateRunningTask();
  model().Pause(TaskViewOf(task.id()).id);
  // The confirmation request arrives before the posted control runs, and
  // `kPause` isn't allowed anymore.
  task.Interrupt(/*retain_user_control=*/false,
                 ActorTask::InterruptReason::kWaitingUserConfirmation);

  RunPostedTasks();
  EXPECT_EQ(task.GetState(), State::kWaitingOnUser);
}

TEST_F(ActorTaskUiModelImplTest, TakeOverBringsTaskTabToFront) {
  ActorTask& task = CreateRunningTask();
  tabs::MockTabInterface& tab = AddTab(task);
  MockTabWindow mock_window(tab);

  EXPECT_CALL(mock_window.tab_list, ActivateTab(tab.GetHandle()));
  EXPECT_CALL(mock_window.base_window, Activate());
  model().TakeOver(TaskViewOf(task.id()).id);
  RunPostedTasks();
  ASSERT_EQ(task.GetState(), State::kPausedByUser);
}

TEST_F(ActorTaskUiModelImplTest,
       TakeOverActivatesTabBeforeNotifyingFlowDelegate) {
  MockActorFlowDelegate flow_delegate;
  ActorTaskOptions options;
  options.flow_delegate = flow_delegate.GetWeakPtr();
  ActorTask& task =
      CreateTask(TaskSourceInfo::Client::kBrowserActuator, std::move(options));
  task.SetState(State::kReflecting);
  tabs::MockTabInterface& tab = AddTab(task);
  MockTabWindow mock_window(tab);

  {
    testing::InSequence seq;
    EXPECT_CALL(mock_window.tab_list, ActivateTab(tab.GetHandle()));
    EXPECT_CALL(mock_window.base_window, Activate());
    EXPECT_CALL(flow_delegate, OnTaskTakenOver(task.id(), tab.GetHandle()));
  }

  model().TakeOver(TaskViewOf(task.id()).id);
  RunPostedTasks();
  EXPECT_TRUE(task.IsTakenOver());
}

TEST_F(ActorTaskUiModelImplTest, TakeOverSkipsTaskIfActivationStopsTask) {
  MockActorFlowDelegate flow_delegate;
  ActorTaskOptions options;
  options.flow_delegate = flow_delegate.GetWeakPtr();
  ActorTask& task =
      CreateTask(TaskSourceInfo::Client::kBrowserActuator, std::move(options));
  task.SetState(State::kReflecting);
  const TaskId task_id = task.id();
  const TaskUiId ui_id = TaskViewOf(task_id).id;
  base::WeakPtr<ActorTask> weak_task = task.GetWeakPtr();
  tabs::MockTabInterface& tab = AddTab(task);
  MockTabWindow mock_window(tab);

  EXPECT_CALL(mock_window.tab_list, ActivateTab(tab.GetHandle()))
      .WillOnce([&]() {
        service().StopTask(task_id, ActorTask::StoppedReason::kStoppedByUser);
      });
  EXPECT_CALL(flow_delegate, OnTaskTakenOver).Times(0);

  model().TakeOver(ui_id);
  RunPostedTasks();
  EXPECT_FALSE(weak_task);
  EXPECT_EQ(model().GetTask(ui_id)->lifecycle, Lifecycle::kCancelled);
}

TEST_F(ActorTaskUiModelImplTest,
       TakeOverSkipsIfActivationInterruptsTaskWithoutUserControl) {
  MockActorFlowDelegate flow_delegate;
  ActorTaskOptions options;
  options.flow_delegate = flow_delegate.GetWeakPtr();
  ActorTask& task =
      CreateTask(TaskSourceInfo::Client::kBrowserActuator, std::move(options));
  task.SetState(State::kReflecting);
  const TaskUiId ui_id = TaskViewOf(task.id()).id;
  tabs::MockTabInterface& tab = AddTab(task);
  MockTabWindow mock_window(tab);

  EXPECT_CALL(mock_window.tab_list, ActivateTab(tab.GetHandle()))
      .WillOnce([&]() {
        task.Interrupt(/*retain_user_control=*/false,
                       ActorTask::InterruptReason::kWaitingUserConfirmation);
      });
  EXPECT_CALL(flow_delegate, OnTaskTakenOver).Times(0);

  model().TakeOver(ui_id);
  RunPostedTasks();
  EXPECT_FALSE(task.IsTakenOver());
  EXPECT_FALSE(
      model().GetTask(ui_id)->allowed_controls.Has(Control::kTakeOver));
}

TEST_F(ActorTaskUiModelImplTest, TakeOverRefreshesViewIfActivationClosesTab) {
  MockActorFlowDelegate flow_delegate;
  ActorTaskOptions options;
  options.flow_delegate = flow_delegate.GetWeakPtr();
  ActorTask& task =
      CreateTask(TaskSourceInfo::Client::kBrowserActuator, std::move(options));
  task.SetState(State::kReflecting);
  const TaskUiId ui_id = TaskViewOf(task.id()).id;
  tabs::MockTabInterface& tab = AddTab(task);
  MockTabWindow mock_window(tab);

  const size_t update_count = observer_.updated.size();
  EXPECT_CALL(mock_window.tab_list, ActivateTab(tab.GetHandle()))
      .WillOnce([&]() { tabs_.clear(); });
  EXPECT_CALL(mock_window.base_window, Activate()).Times(0);
  EXPECT_CALL(flow_delegate, OnTaskTakenOver).Times(0);

  model().TakeOver(ui_id);
  RunPostedTasks();
  EXPECT_FALSE(task.IsTakenOver());
  EXPECT_EQ(observer_.updated.size(), update_count + 1);
  EXPECT_FALSE(
      model().GetTask(ui_id)->allowed_controls.Has(Control::kTakeOver));
}

// For example, the tab is moving to another window.
TEST_F(ActorTaskUiModelImplTest, TakeOverSkipsTabMissingFromTabList) {
  ActorTask& task = CreateRunningTask();
  tabs::MockTabInterface& tab = AddTab(task);
  MockTabWindow mock_window(tab);
  ON_CALL(mock_window.tab_list, GetIndexOfTab(tab.GetHandle()))
      .WillByDefault(testing::Return(tab_list::kNoTabIndex));

  EXPECT_CALL(mock_window.tab_list, ActivateTab).Times(0);
  EXPECT_CALL(mock_window.base_window, Activate()).Times(0);
  model().TakeOver(TaskViewOf(task.id()).id);
  RunPostedTasks();
  EXPECT_TRUE(task.IsTakenOver());
}

// Closes the task's tabs once the task is taken over, as a surface might from
// its observer method.
class CloseTabsOnTakeOverObserver : public ActorTaskUiModel::Observer {
 public:
  // `tabs` must be non-null and outlive this observer.
  explicit CloseTabsOnTakeOverObserver(
      std::vector<std::unique_ptr<tabs::MockTabInterface>>* tabs)
      : tabs_(tabs) {
    CHECK(tabs_);
  }

  void OnTaskUpdated(const TaskView& task) override {
    if (task.lifecycle == Lifecycle::kUserInControl) {
      tabs_->clear();
    }
  }

 private:
  const raw_ptr<std::vector<std::unique_ptr<tabs::MockTabInterface>>> tabs_;
};

TEST_F(ActorTaskUiModelImplTest, TakeOverStandsIfObserverClosesTab) {
  ActorTask& task = CreateRunningTask();
  AddTab(task);
  const TaskUiId id = TaskViewOf(task.id()).id;
  CloseTabsOnTakeOverObserver tab_closer(&tabs_);
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer>
      observation(&tab_closer);
  observation.Observe(&model());

  model().TakeOver(id);
  RunPostedTasks();

  ASSERT_TRUE(tabs_.empty());
  EXPECT_TRUE(task.IsTakenOver());
  EXPECT_EQ(model().GetTask(id)->lifecycle, Lifecycle::kUserInControl);
}

TEST_F(ActorTaskUiModelImplTest, TakeOverChecksTabAgainWhenItRuns) {
  ActorTask& task = CreateRunningTask();
  AddTab(task);
  const TaskUiId id = TaskViewOf(task.id()).id;
  ASSERT_TRUE(model().GetTask(id)->allowed_controls.Has(Control::kTakeOver));

  // The tab goes away without a task callback.
  tabs_.clear();
  model().TakeOver(id);

  RunPostedTasks();
  EXPECT_EQ(task.GetState(), State::kReflecting);
  EXPECT_FALSE(model().GetTask(id)->allowed_controls.Has(Control::kTakeOver));
}

TEST_F(ActorTaskUiModelImplTest, PauseAfterTabClosesNotifiesOnce) {
  ActorTask& task = CreateRunningTask();
  AddTab(task);
  const TaskUiId id = TaskViewOf(task.id()).id;
  ASSERT_TRUE(model().GetTask(id)->allowed_controls.Has(Control::kTakeOver));
  const size_t update_count = observer_.updated.size();

  // The tab closes without a task callback before the posted pause runs.
  model().Pause(id);
  tabs_.clear();
  RunPostedTasks();

  EXPECT_EQ(observer_.updated.size(), update_count + 1);
  EXPECT_EQ(model().GetTask(id)->lifecycle, Lifecycle::kPaused);
  EXPECT_FALSE(model().GetTask(id)->allowed_controls.Has(Control::kTakeOver));
}

TEST_F(ActorTaskUiModelImplTest,
       PostedControlDoesNothingIfTaskStopsBeforeItRuns) {
  ActorTask& task = CreateRunningTask();
  const TaskUiId id = TaskViewOf(task.id()).id;

  model().Pause(id);
  service().StopTask(task.id(), ActorTask::StoppedReason::kTaskComplete);
  const size_t update_count = observer_.updated.size();

  RunPostedTasks();
  EXPECT_EQ(model().GetTask(id)->lifecycle, Lifecycle::kSucceeded);
  EXPECT_EQ(observer_.updated.size(), update_count);
}

TEST_F(ActorTaskUiModelImplTest, ResumeInterruptedActingTaskReturnsToActing) {
  ActorTask& task = CreateTask();
  AddTab(task);
  const TaskUiId id = TaskViewOf(task.id()).id;

  std::vector<std::unique_ptr<ToolRequest>> actions;
  base::test::TestFuture<DeprecatedToolCallback> on_invoke_future;
  actions.push_back(std::make_unique<FakeToolRequest>(
      base::BindLambdaForTesting([&](DeprecatedToolCallback callback) {
        task.GetExecutionEngine().InterruptFromTool(
            /*retain_user_control=*/true);
        on_invoke_future.SetValue(std::move(callback));
      }),
      /*on_destroy=*/base::DoNothing()));

  ActResultFuture act_future;
  task.Act(std::move(actions), act_future.GetCallback());
  ASSERT_TRUE(on_invoke_future.Wait());
  ASSERT_EQ(task.GetState(), State::kWaitingOnUser);
  ASSERT_TRUE(task.GetExecutionEngine().IsExecutingActCall());

  model().Resume(id);
  RunPostedTasks();
  EXPECT_EQ(task.GetState(), State::kActing);
  EXPECT_EQ(model().GetTask(id)->lifecycle, Lifecycle::kRunning);

  std::move(on_invoke_future.Take()).Run(MakeOkResult());
  ASSERT_TRUE(act_future.Wait());
}

TEST_F(ActorTaskUiModelImplTest, RecordsTaskStartedByClient) {
  base::HistogramTester histograms;

  CreateTask(TaskSourceInfo::Client::kGlic);
  CreateTask(TaskSourceInfo::Client::kBrowserActuator,
             /*options=*/std::nullopt, /*conversation=*/std::nullopt);
  service().CreateTaskForTesting(TaskSourceInfo(
      TaskSourceInfo::Client::kBrowserActuator,
      TaskSourceInfo::Conversation{
          .provider = TaskSourceInfo::Conversation::Provider::kGemini,
          .id = "conv-1"}));

  histograms.ExpectBucketCount("Actor.TaskUi.TaskStarted",
                               ActorTaskClientUiConfig::MetricId::kUnknown, 1);
  histograms.ExpectBucketCount("Actor.TaskUi.TaskStarted",
                               ActorTaskClientUiConfig::MetricId::kGemini, 1);
  histograms.ExpectTotalCount("Actor.TaskUi.TaskStarted", 2);
}

TEST_F(ActorTaskUiModelImplTest, RecordsTimeToFirstStatusOnce) {
  base::HistogramTester histograms;
  ActorTask& task = CreateRunningTask();

  task_environment_.FastForwardBy(base::Milliseconds(250));
  // Empty progress is ignored and does not count as status.
  task.SetStepProgress("");
  histograms.ExpectTotalCount("Actor.TaskUi.TimeToFirstStatus", 0);
  EXPECT_TRUE(TaskViewOf(task.id()).worklog.empty());

  task_environment_.FastForwardBy(base::Milliseconds(500));
  task.SetStepProgress("Searching for flights");
  histograms.ExpectUniqueTimeSample("Actor.TaskUi.TimeToFirstStatus",
                                    base::Milliseconds(750), 1);

  task_environment_.FastForwardBy(base::Seconds(2));
  task.SetStepProgress("Comparing prices");
  histograms.ExpectTotalCount("Actor.TaskUi.TimeToFirstStatus", 1);
}

TEST_F(ActorTaskUiModelImplTest, RecordsUserRequestShownAndAnswered) {
  base::HistogramTester histograms;
  ActorTask& task = CreateRunningTask();
  AddTab(task);
  const TaskUiId id = TaskViewOf(task.id()).id;

  task.Interrupt(/*retain_user_control=*/false,
                 ActorTask::InterruptReason::kWaitingUserConfirmation);
  histograms.ExpectUniqueSample("Actor.TaskUi.UserRequest.Shown",
                                ActorTaskUiUserRequestKind::kConfirmation, 1);
  histograms.ExpectTotalCount("Actor.TaskUi.UserRequest.Answered", 0);

  // Surface updates while still waiting must not double-count Shown.
  AddTab(task);
  histograms.ExpectTotalCount("Actor.TaskUi.UserRequest.Shown", 1);

  task.Uninterrupt(State::kReflecting);
  histograms.ExpectUniqueSample("Actor.TaskUi.UserRequest.Answered",
                                ActorTaskUiUserRequestKind::kConfirmation, 1);

  // Pausing while waiting on the user does not count as answered.
  task.Interrupt(/*retain_user_control=*/false,
                 ActorTask::InterruptReason::kWaitingUserInput);
  histograms.ExpectBucketCount("Actor.TaskUi.UserRequest.Shown",
                               ActorTaskUiUserRequestKind::kReply, 1);
  task.Pause(/*from_actor=*/false);
  histograms.ExpectBucketCount("Actor.TaskUi.UserRequest.Answered",
                               ActorTaskUiUserRequestKind::kReply, 0);
  task.Resume();

  // Kind-to-kind transition while in kNeedsUser records Shown for the new kind
  // without counting the superseded request as answered.
  task.Interrupt(/*retain_user_control=*/false,
                 ActorTask::InterruptReason::kWaitingUserConfirmation);
  histograms.ExpectBucketCount("Actor.TaskUi.UserRequest.Shown",
                               ActorTaskUiUserRequestKind::kConfirmation, 2);
  task.Pause(/*from_actor=*/true);
  histograms.ExpectBucketCount("Actor.TaskUi.UserRequest.Shown",
                               ActorTaskUiUserRequestKind::kActOnPage, 1);
  histograms.ExpectBucketCount("Actor.TaskUi.UserRequest.Answered",
                               ActorTaskUiUserRequestKind::kConfirmation, 1);

  // Taking over from kNeedsUser counts as answered.
  model().TakeOver(id);
  RunPostedTasks();
  histograms.ExpectBucketCount("Actor.TaskUi.UserRequest.Answered",
                               ActorTaskUiUserRequestKind::kActOnPage, 1);
  model().Resume(id);
  RunPostedTasks();

  // Stopping while waiting on the user does not count as answered.
  task.Interrupt(/*retain_user_control=*/true,
                 ActorTask::InterruptReason::kWaitingUserTakeOver);
  histograms.ExpectBucketCount("Actor.TaskUi.UserRequest.Shown",
                               ActorTaskUiUserRequestKind::kActOnPage, 2);
  model().Stop(id);
  RunPostedTasks();
  histograms.ExpectBucketCount("Actor.TaskUi.UserRequest.Answered",
                               ActorTaskUiUserRequestKind::kActOnPage, 1);
  histograms.ExpectTotalCount("Actor.TaskUi.UserRequest.Answered", 2);

  // Completing directly from kNeedsUser counts as answered; failing does not.
  ActorTask& succeeded_task = CreateRunningTask();
  succeeded_task.Interrupt(/*retain_user_control=*/false,
                           ActorTask::InterruptReason::kWaitingUserInput);
  service().StopTask(succeeded_task.id(),
                     ActorTask::StoppedReason::kTaskComplete);
  histograms.ExpectBucketCount("Actor.TaskUi.UserRequest.Answered",
                               ActorTaskUiUserRequestKind::kReply, 1);

  ActorTask& failed_task = CreateRunningTask();
  failed_task.Interrupt(/*retain_user_control=*/false,
                        ActorTask::InterruptReason::kWaitingUserInput);
  service().StopTask(failed_task.id(), ActorTask::StoppedReason::kModelError);
  histograms.ExpectBucketCount("Actor.TaskUi.UserRequest.Answered",
                               ActorTaskUiUserRequestKind::kReply, 1);
}

TEST_F(ActorTaskUiModelImplTest, RecordsControlsAndTaskOutcomes) {
  base::HistogramTester histograms;
  ActorTask& task1 = CreateRunningTask();
  AddTab(task1);
  const TaskUiId id1 = TaskViewOf(task1.id()).id;

  // Disallowed control is not recorded.
  model().Resume(id1);
  RunPostedTasks();
  histograms.ExpectTotalCount("Actor.TaskUi.Control", 0);

  // A control that becomes disallowed before RunControl() executes is not
  // recorded and does not set had_take_over.
  ActorTask& stale_task = CreateRunningTask();
  AddTab(stale_task);
  const TaskUiId stale_id = TaskViewOf(stale_task.id()).id;
  model().TakeOver(stale_id);
  service().StopTask(stale_task.id(), ActorTask::StoppedReason::kTaskComplete);
  RunPostedTasks();
  histograms.ExpectTotalCount("Actor.TaskUi.Control", 0);
  histograms.ExpectBucketCount("Actor.TaskUi.TaskHadTakeOver", true, 0);
  histograms.ExpectBucketCount("Actor.TaskUi.TaskHadTakeOver", false, 1);

  model().Pause(id1);
  RunPostedTasks();
  model().Resume(id1);
  RunPostedTasks();
  model().TakeOver(id1);
  RunPostedTasks();
  // Repeat TakeOver on the same task records two Control events but only one
  // TaskHadTakeOver=true sample at completion.
  model().Resume(id1);
  RunPostedTasks();
  model().TakeOver(id1);
  RunPostedTasks();
  model().Stop(id1);
  RunPostedTasks();

  histograms.ExpectBucketCount("Actor.TaskUi.Control",
                               ActorTaskUiControl::kPause, 1);
  histograms.ExpectBucketCount("Actor.TaskUi.Control",
                               ActorTaskUiControl::kResume, 2);
  histograms.ExpectBucketCount("Actor.TaskUi.Control",
                               ActorTaskUiControl::kTakeOver, 2);
  histograms.ExpectBucketCount("Actor.TaskUi.Control",
                               ActorTaskUiControl::kStop, 1);
  histograms.ExpectTotalCount("Actor.TaskUi.Control", 6);
  histograms.ExpectBucketCount("Actor.TaskUi.TaskOutcome",
                               ActorTaskUiOutcome::kCancelled, 1);

  ActorTask& task2 = CreateRunningTask();
  service().StopTask(task2.id(), ActorTask::StoppedReason::kTaskComplete);
  histograms.ExpectBucketCount("Actor.TaskUi.TaskOutcome",
                               ActorTaskUiOutcome::kSucceeded, 2);

  ActorTask& task3 = CreateRunningTask();
  service().StopTask(task3.id(), ActorTask::StoppedReason::kModelError);
  histograms.ExpectBucketCount("Actor.TaskUi.TaskOutcome",
                               ActorTaskUiOutcome::kFailed, 1);

  // A task cancelled outside ActorTaskUiModel increments kCancelled but not
  // TaskWasStopped=true.
  ActorTask& task4 = CreateRunningTask();
  service().StopTask(task4.id(), ActorTask::StoppedReason::kTabDetached);
  histograms.ExpectBucketCount("Actor.TaskUi.TaskOutcome",
                               ActorTaskUiOutcome::kCancelled, 2);

  // A task taken over directly on ActorTask (e.g., via the in-tab handoff
  // button) counts toward TaskHadTakeOver=true without recording a model
  // Control::kTakeOver event.
  ActorTask& task5 = CreateRunningTask();
  tabs::MockTabInterface& task5_tab = AddTab(task5);
  task5.TakeOver(task5_tab.GetHandle());
  service().StopTask(task5.id(), ActorTask::StoppedReason::kTaskComplete);
  histograms.ExpectBucketCount("Actor.TaskUi.TaskOutcome",
                               ActorTaskUiOutcome::kSucceeded, 3);
  histograms.ExpectBucketCount("Actor.TaskUi.Control",
                               ActorTaskUiControl::kTakeOver, 2);
  histograms.ExpectTotalCount("Actor.TaskUi.TaskOutcome", 6);

  histograms.ExpectBucketCount("Actor.TaskUi.TaskHadTakeOver", true, 2);
  histograms.ExpectBucketCount("Actor.TaskUi.TaskHadTakeOver", false, 4);
  histograms.ExpectBucketCount("Actor.TaskUi.TaskWasStopped", true, 1);
  histograms.ExpectBucketCount("Actor.TaskUi.TaskWasStopped", false, 5);
}

TEST_F(ActorTaskUiModelImplTest, FocusTabActivatesTabAndRaisesWindow) {
  ActorTask& task = CreateRunningTask();
  tabs::MockTabInterface& tab = AddTab(task);
  MockTabWindow mock_window(tab);
  const TaskUiId id = TaskViewOf(task.id()).id;

  {
    testing::InSequence seq;
    EXPECT_CALL(mock_window.tab_list, ActivateTab(tab.GetHandle()));
    EXPECT_CALL(mock_window.base_window, Activate());
  }
  model().FocusTab(id);
  RunPostedTasks();
  EXPECT_EQ(task.GetState(), State::kReflecting);
  EXPECT_FALSE(task.IsTakenOver());

  // Still focuses the last-acted tab after the task finishes.
  service().StopTask(task.id(), ActorTask::StoppedReason::kTaskComplete);
  ASSERT_EQ(model().GetTask(id)->lifecycle, Lifecycle::kSucceeded);
  {
    testing::InSequence seq;
    EXPECT_CALL(mock_window.tab_list, ActivateTab(tab.GetHandle()));
    EXPECT_CALL(mock_window.base_window, Activate());
  }
  model().FocusTab(id);
  RunPostedTasks();
}

TEST_F(ActorTaskUiModelImplTest, FocusTabNoOpForHeadlessAndUnknownTask) {
  auto allow_headless = SetSupportsHeadlessSurfaceCreationForTesting(true);
  ActorTaskOptions options;
  options.execution_mode = proto::TargetSurface::HEADLESS;
  ActorTask& task =
      CreateTask(TaskSourceInfo::Client::kBrowserActuator, std::move(options));
  task.SetState(State::kReflecting);
  const TaskUiId id = TaskViewOf(task.id()).id;
  ASSERT_EQ(TaskViewOf(task.id()).actor_surface_handle.GetTabHandle().Get(),
            nullptr);

  model().FocusTab(id);
  model().FocusTab(TaskUiId(99999));
  RunPostedTasks();
  EXPECT_EQ(task.GetState(), State::kReflecting);
  EXPECT_FALSE(task.IsTakenOver());
}

TEST_F(ActorTaskUiModelImplTest,
       FocusTabRefreshesViewWhenTabClosesBeforeRunning) {
  ActorTask& task = CreateRunningTask();
  tabs::MockTabInterface& tab = AddTab(task);
  MockTabWindow mock_window(tab);
  const TaskUiId id = TaskViewOf(task.id()).id;

  EXPECT_CALL(mock_window.tab_list, ActivateTab).Times(0);
  EXPECT_CALL(mock_window.base_window, Activate()).Times(0);

  const size_t update_count = observer_.updated.size();
  model().FocusTab(id);
  tabs_.clear();
  RunPostedTasks();
  EXPECT_EQ(observer_.updated.size(), update_count + 1);
  EXPECT_FALSE(model().GetTask(id)->allowed_controls.Has(Control::kTakeOver));
}

TEST_F(ActorTaskUiModelImplTest, PassiveUserRequestsKeepNullRequestId) {
  ActorTask& task = CreateRunningTask();
  const TaskUiId id = TaskViewOf(task.id()).id;

  task.Interrupt(/*retain_user_control=*/false,
                 ActorTask::InterruptReason::kWaitingUserConfirmation);
  ASSERT_TRUE(model().GetTask(id)->user_request.has_value());
  EXPECT_TRUE(model().GetTask(id)->user_request->id.is_null());
  EXPECT_EQ(model().GetTask(id)->user_request->kind,
            UserRequest::Kind::kConfirmation);

  // Changing to another passive prompt while staying in `kNeedsUser` also
  // leaves `id` null so surfaces do not render inline answer controls.
  task.Pause(/*from_actor=*/true);
  ASSERT_TRUE(model().GetTask(id)->user_request.has_value());
  EXPECT_TRUE(model().GetTask(id)->user_request->id.is_null());
  EXPECT_EQ(model().GetTask(id)->user_request->kind,
            UserRequest::Kind::kActOnPage);
}

TEST_F(ActorTaskUiModelImplTest, AnswerUserRequestIgnoresPassivePrompt) {
  ActorTask& task = CreateRunningTask();
  const TaskUiId id = TaskViewOf(task.id()).id;
  task.Interrupt(/*retain_user_control=*/false,
                 ActorTask::InterruptReason::kWaitingUserConfirmation);
  ASSERT_TRUE(model().GetTask(id)->user_request.has_value());
  EXPECT_TRUE(model().GetTask(id)->user_request->id.is_null());

  // Passive `ActorTask` interrupts carry a null request ID, so
  // `AnswerUserRequest()` ignores answers and leaves the task unchanged.
  model().AnswerUserRequest(
      id, UserResponse{.request_id = UserRequestId::FromUnsafeValue(1),
                       .action = UserResponse::Action::kConfirm});
  RunPostedTasks();
  EXPECT_EQ(model().GetTask(id)->lifecycle, Lifecycle::kNeedsUser);
}

TEST_F(ActorTaskUiModelImplTest,
       ProjectsPendingUserRequestAndDeliversAnswerForChromeUiClient) {
  base::HistogramTester histograms;
  ActorTask& task = CreateTask(TaskSourceInfo::Client::kBrowserActuator,
                               /*options=*/std::nullopt,
                               /*conversation=*/std::nullopt);
  task.SetState(State::kReflecting);
  AddTab(task);
  const TaskUiId ui_id = TaskViewOf(task.id()).id;

  UserRequest prompt;
  prompt.kind = UserRequest::Kind::kConfirmation;
  prompt.title = "Confirm purchase";
  prompt.message = "Buy groceries for $42?";
  prompt.options = {"Standard shipping", "Express shipping"};

  base::test::TestFuture<std::optional<UserResponse>> response_future;
  std::optional<UserRequestId> request_id = task.InterruptWithUserRequest(
      ActorTask::InterruptReason::kWaitingUserConfirmation, prompt,
      response_future.GetCallback());
  ASSERT_TRUE(request_id.has_value());

  const TaskView view = *model().GetTask(ui_id);
  EXPECT_EQ(view.lifecycle, Lifecycle::kNeedsUser);
  EXPECT_EQ(view.allowed_controls, Controls({Control::kStop}));
  ASSERT_TRUE(view.user_request.has_value());
  EXPECT_EQ(view.user_request->id, *request_id);
  EXPECT_EQ(view.user_request->title, "Confirm purchase");
  EXPECT_EQ(view.user_request->message, "Buy groceries for $42?");
  EXPECT_THAT(view.user_request->options,
              ElementsAre("Standard shipping", "Express shipping"));
  histograms.ExpectUniqueSample("Actor.TaskUi.UserRequest.Shown",
                                ActorTaskUiUserRequestKind::kConfirmation, 1);

  model().AnswerUserRequest(
      ui_id, UserResponse{.request_id = *request_id,
                          .action = UserResponse::Action::kConfirm,
                          .selected_option_index = 0});
  // Posted asynchronously so observers cannot re-enter.
  EXPECT_FALSE(response_future.IsReady());
  RunPostedTasks();

  ASSERT_TRUE(response_future.IsReady());
  const std::optional<UserResponse> received = response_future.Take();
  ASSERT_TRUE(received.has_value());
  EXPECT_EQ(received->request_id, *request_id);
  EXPECT_EQ(received->action, UserResponse::Action::kConfirm);
  EXPECT_EQ(received->selected_option_index, 0u);

  // While still in `kWaitingOnUser` awaiting `Uninterrupt()`, the resolved
  // prompt stays cleared rather than flashing a passive fallback prompt.
  EXPECT_EQ(model().GetTask(ui_id)->lifecycle, Lifecycle::kNeedsUser);
  EXPECT_FALSE(model().GetTask(ui_id)->user_request.has_value());
  histograms.ExpectUniqueSample("Actor.TaskUi.UserRequest.Answered",
                                ActorTaskUiUserRequestKind::kConfirmation, 1);

  // Leaving `kWaitingOnUser` afterwards does not double-count `Answered`.
  task.Uninterrupt(State::kReflecting);
  EXPECT_EQ(model().GetTask(ui_id)->lifecycle, Lifecycle::kRunning);
  histograms.ExpectUniqueSample("Actor.TaskUi.UserRequest.Answered",
                                ActorTaskUiUserRequestKind::kConfirmation, 1);
}

TEST_F(ActorTaskUiModelImplTest,
       GeminiClientKeepsPassivePromptEvenWithPendingUserRequest) {
  ActorTask& task = CreateRunningTask();
  const TaskUiId ui_id = TaskViewOf(task.id()).id;
  ASSERT_EQ(model().GetTask(ui_id)->caller_id, kGeminiClientId);

  UserRequest prompt;
  prompt.kind = UserRequest::Kind::kConfirmation;
  prompt.message = "Confirm in Chrome?";
  base::test::TestFuture<std::optional<UserResponse>> response_future;
  std::optional<UserRequestId> request_id = task.InterruptWithUserRequest(
      ActorTask::InterruptReason::kWaitingUserConfirmation, prompt,
      response_future.GetCallback());
  ASSERT_TRUE(request_id.has_value());

  const TaskView view = *model().GetTask(ui_id);
  ASSERT_TRUE(view.user_request.has_value());
  EXPECT_TRUE(view.user_request->id.is_null());
  EXPECT_TRUE(view.user_request->message.empty());
  EXPECT_EQ(view.user_request->kind, UserRequest::Kind::kConfirmation);

  // Answers targeted at `request_id` are rejected because Chrome's surface
  // only presents a passive prompt for Gemini tasks.
  model().AnswerUserRequest(
      ui_id, UserResponse{.request_id = *request_id,
                          .action = UserResponse::Action::kConfirm});
  RunPostedTasks();
  EXPECT_FALSE(response_future.IsReady());
}

TEST_F(ActorTaskUiModelImplTest,
       SupersedingInlinePromptCancelsStaleQueuedAnswerAndRecordsShown) {
  base::HistogramTester histograms;
  ActorTask& task = CreateTask(TaskSourceInfo::Client::kBrowserActuator,
                               /*options=*/std::nullopt,
                               /*conversation=*/std::nullopt);
  task.SetState(State::kReflecting);
  const TaskUiId ui_id = TaskViewOf(task.id()).id;

  base::test::TestFuture<std::optional<UserResponse>> first_future;
  std::optional<UserRequestId> first_id = task.InterruptWithUserRequest(
      ActorTask::InterruptReason::kWaitingUserConfirmation,
      UserRequest{.kind = UserRequest::Kind::kConfirmation,
                  .message = "First confirmation"},
      first_future.GetCallback());
  ASSERT_TRUE(first_id.has_value());
  histograms.ExpectUniqueSample("Actor.TaskUi.UserRequest.Shown",
                                ActorTaskUiUserRequestKind::kConfirmation, 1);

  // Queue an answer for `first_id`, then supersede with another same-kind
  // prompt before the posted task runs.
  model().AnswerUserRequest(
      ui_id, UserResponse{.request_id = *first_id,
                          .action = UserResponse::Action::kConfirm});

  base::test::TestFuture<std::optional<UserResponse>> second_future;
  std::optional<UserRequestId> second_id = task.InterruptWithUserRequest(
      ActorTask::InterruptReason::kWaitingUserConfirmation,
      UserRequest{.kind = UserRequest::Kind::kConfirmation,
                  .message = "Second confirmation"},
      second_future.GetCallback());
  ASSERT_TRUE(second_id.has_value());
  EXPECT_NE(*second_id, *first_id);
  // Same-kind supersede records `Shown` again for the new request ID.
  histograms.ExpectUniqueSample("Actor.TaskUi.UserRequest.Shown",
                                ActorTaskUiUserRequestKind::kConfirmation, 2);

  RunPostedTasks();
  // First prompt was cancelled asynchronously; queued stale answer was ignored.
  ASSERT_TRUE(first_future.IsReady());
  EXPECT_FALSE(first_future.Take().has_value());
  EXPECT_FALSE(second_future.IsReady());
  histograms.ExpectTotalCount("Actor.TaskUi.UserRequest.Answered", 0);
}

TEST_F(ActorTaskUiModelImplTest,
       UpgradingPassiveInterruptToSameKindInlinePromptDoesNotDoubleCountShown) {
  base::HistogramTester histograms;
  ActorTask& task = CreateTask(TaskSourceInfo::Client::kBrowserActuator,
                               /*options=*/std::nullopt,
                               /*conversation=*/std::nullopt);
  task.SetState(State::kReflecting);

  task.Interrupt(/*retain_user_control=*/false,
                 ActorTask::InterruptReason::kWaitingUserConfirmation);
  histograms.ExpectUniqueSample("Actor.TaskUi.UserRequest.Shown",
                                ActorTaskUiUserRequestKind::kConfirmation, 1);

  base::test::TestFuture<std::optional<UserResponse>> response_future;
  ASSERT_TRUE(task.InterruptWithUserRequest(
                      ActorTask::InterruptReason::kWaitingUserConfirmation,
                      UserRequest{.kind = UserRequest::Kind::kConfirmation,
                                  .message = "Confirm inline"},
                      response_future.GetCallback())
                  .has_value());
  histograms.ExpectUniqueSample("Actor.TaskUi.UserRequest.Shown",
                                ActorTaskUiUserRequestKind::kConfirmation, 1);
}

TEST_F(ActorTaskUiModelImplTest, DismissingInlinePromptDoesNotRecordAnswered) {
  base::HistogramTester histograms;
  ActorTask& task = CreateTask(TaskSourceInfo::Client::kBrowserActuator,
                               /*options=*/std::nullopt,
                               /*conversation=*/std::nullopt);
  task.SetState(State::kReflecting);
  const TaskUiId ui_id = TaskViewOf(task.id()).id;

  base::test::TestFuture<std::optional<UserResponse>> response_future;
  const std::optional<UserRequestId> request_id = task.InterruptWithUserRequest(
      ActorTask::InterruptReason::kWaitingUserConfirmation,
      UserRequest{.kind = UserRequest::Kind::kConfirmation,
                  .message = "Confirm action"},
      response_future.GetCallback());
  ASSERT_TRUE(request_id.has_value());

  model().AnswerUserRequest(
      ui_id, UserResponse{.request_id = *request_id,
                          .action = UserResponse::Action::kDismiss});
  RunPostedTasks();

  ASSERT_TRUE(response_future.IsReady());
  const std::optional<UserResponse> dismissed = response_future.Take();
  ASSERT_TRUE(dismissed.has_value());
  EXPECT_EQ(dismissed->action, UserResponse::Action::kDismiss);
  task.Uninterrupt(State::kReflecting);
  histograms.ExpectTotalCount("Actor.TaskUi.UserRequest.Answered", 0);
}

TEST_F(ActorTaskUiModelImplTest,
       ClearingInlinePromptSuppressesPassiveFallbackUntilLeavingWaitingOnUser) {
  base::HistogramTester histograms;
  ActorTask& task = CreateTask(TaskSourceInfo::Client::kBrowserActuator,
                               /*options=*/std::nullopt,
                               /*conversation=*/std::nullopt);
  task.SetState(State::kReflecting);
  const TaskUiId ui_id = TaskViewOf(task.id()).id;

  base::test::TestFuture<std::optional<UserResponse>> response_future;
  const std::optional<UserRequestId> request_id = task.InterruptWithUserRequest(
      ActorTask::InterruptReason::kWaitingUserConfirmation,
      UserRequest{.kind = UserRequest::Kind::kConfirmation,
                  .message = "Confirm action"},
      response_future.GetCallback());
  ASSERT_TRUE(request_id.has_value());

  task.ClearPendingUserRequest(*request_id);
  EXPECT_FALSE(model().GetTask(ui_id)->user_request.has_value());
  EXPECT_FALSE(response_future.IsReady());

  task.Pause(/*from_actor=*/true);
  ASSERT_TRUE(model().GetTask(ui_id)->user_request.has_value());
  EXPECT_TRUE(model().GetTask(ui_id)->user_request->id.is_null());
  EXPECT_EQ(model().GetTask(ui_id)->user_request->kind,
            UserRequest::Kind::kActOnPage);
  histograms.ExpectTotalCount("Actor.TaskUi.UserRequest.Answered", 0);
}

TEST_F(ActorTaskUiModelImplTest,
       DuplicateQueuedAnswersInvokeCallbackAndRecordAnsweredOnce) {
  base::HistogramTester histograms;
  ActorTask& task = CreateTask(TaskSourceInfo::Client::kBrowserActuator,
                               /*options=*/std::nullopt,
                               /*conversation=*/std::nullopt);
  task.SetState(State::kReflecting);
  const TaskUiId ui_id = TaskViewOf(task.id()).id;

  int response_count = 0;
  const std::optional<UserRequestId> request_id = task.InterruptWithUserRequest(
      ActorTask::InterruptReason::kWaitingUserConfirmation,
      UserRequest{.kind = UserRequest::Kind::kConfirmation,
                  .message = "Confirm action"},
      base::BindLambdaForTesting([&](std::optional<UserResponse> response) {
        ASSERT_TRUE(response.has_value());
        ++response_count;
      }));
  ASSERT_TRUE(request_id.has_value());

  // Queue two answers before running posted tasks (e.g. a double-click).
  model().AnswerUserRequest(
      ui_id, UserResponse{.request_id = *request_id,
                          .action = UserResponse::Action::kConfirm});
  model().AnswerUserRequest(
      ui_id, UserResponse{.request_id = *request_id,
                          .action = UserResponse::Action::kConfirm});
  RunPostedTasks();

  EXPECT_EQ(response_count, 1);
  histograms.ExpectUniqueSample("Actor.TaskUi.UserRequest.Answered",
                                ActorTaskUiUserRequestKind::kConfirmation, 1);
}

TEST_F(ActorTaskUiModelImplTest,
       AnswerUserRequestWithSyncUninterruptEmitsSingleRunningTransition) {
  base::HistogramTester histograms;
  ActorTask& task = CreateTask(TaskSourceInfo::Client::kBrowserActuator,
                               /*options=*/std::nullopt,
                               /*conversation=*/std::nullopt);
  task.SetState(State::kReflecting);
  const TaskUiId ui_id = TaskViewOf(task.id()).id;

  const std::optional<UserRequestId> request_id = task.InterruptWithUserRequest(
      ActorTask::InterruptReason::kWaitingUserConfirmation,
      UserRequest{.kind = UserRequest::Kind::kConfirmation, .title = "Confirm"},
      base::BindLambdaForTesting([&](std::optional<UserResponse> response) {
        ASSERT_TRUE(response.has_value());
        task.Uninterrupt(State::kReflecting);
      }));
  ASSERT_TRUE(request_id.has_value());

  RecordingObserver observer;
  base::ScopedObservation<ActorTaskUiModel, ActorTaskUiModel::Observer> obs(
      &observer);
  obs.Observe(&model());

  model().AnswerUserRequest(
      ui_id, UserResponse{.request_id = *request_id,
                          .action = UserResponse::Action::kConfirm});
  RunPostedTasks();

  ASSERT_EQ(observer.updated.size(), 1u);
  EXPECT_EQ(observer.updated[0].lifecycle, Lifecycle::kRunning);
  EXPECT_FALSE(observer.updated[0].user_request.has_value());
  histograms.ExpectUniqueSample("Actor.TaskUi.UserRequest.Answered",
                                ActorTaskUiUserRequestKind::kConfirmation, 1);
}

TEST_F(ActorTaskUiModelImplTest,
       AnswerUserRequestIgnoredWhenTaskStopsBeforePostedRun) {
  base::HistogramTester histograms;
  ActorTask& task = CreateTask(TaskSourceInfo::Client::kBrowserActuator,
                               /*options=*/std::nullopt,
                               /*conversation=*/std::nullopt);
  task.SetState(State::kReflecting);
  const TaskId actor_task_id = task.id();
  const TaskUiId ui_id = TaskViewOf(actor_task_id).id;

  base::test::TestFuture<std::optional<UserResponse>> response_future;
  const std::optional<UserRequestId> request_id = task.InterruptWithUserRequest(
      ActorTask::InterruptReason::kWaitingUserConfirmation,
      UserRequest{.kind = UserRequest::Kind::kConfirmation, .title = "Confirm"},
      response_future.GetCallback());
  ASSERT_TRUE(request_id.has_value());

  model().AnswerUserRequest(
      ui_id, UserResponse{.request_id = *request_id,
                          .action = UserResponse::Action::kConfirm});
  service().StopTask(actor_task_id, ActorTask::StoppedReason::kStoppedByUser);
  RunPostedTasks();

  ASSERT_TRUE(response_future.IsReady());
  EXPECT_FALSE(response_future.Take().has_value());
  histograms.ExpectTotalCount("Actor.TaskUi.UserRequest.Answered", 0);
}

}  // namespace
}  // namespace actor
