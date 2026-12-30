// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_keyed_service.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/to_string.h"
#include "base/test/bind.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_enterprise_policy_checker.h"
#include "chrome/browser/actor/actor_flow_delegate.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_metadata.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/actor_util.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/tools/fake_tool_request.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/ui/event_dispatcher.h"
#include "chrome/browser/actor/ui/test_support/mock_actor_ui_state_manager.h"
#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/actor_switches.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/origin_gating/core/origin_gating_checker.h"
#include "components/origin_gating/core/task_policy_config_slot.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "url/gurl.h"

namespace actor {

namespace {

using ::testing::_;

std::unique_ptr<ui::ActorUiStateManagerInterface> BuildUiStateManagerMock() {
  std::unique_ptr<ui::MockActorUiStateManager> ui_state_manager =
      std::make_unique<ui::MockActorUiStateManager>();
  ON_CALL(*ui_state_manager, OnUiEvent(_, _))
      .WillByDefault([](ui::AsyncUiEvent, ui::UiCompleteCallback callback) {
        std::move(callback).Run(MakeOkResult());
      });
  return ui_state_manager;
}

class ActorKeyedServiceTest : public testing::Test {
 public:
  ActorKeyedServiceTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        testing_profile_manager_(TestingBrowserProcess::GetGlobal()) {
    scoped_feature_list_.InitAndEnableFeature(features::kGlicActor);
  }
  ~ActorKeyedServiceTest() override = default;

  // testing::Test:
  void SetUp() override {
    ASSERT_TRUE(testing_profile_manager_.SetUp());
    profile_ = testing_profile_manager()->CreateTestingProfile("profile");
    auto* actor_service = ActorKeyedService::Get(profile());
    ASSERT_TRUE(actor_service);
    ui_state_manager_ = BuildUiStateManagerMock();
  }

  TestingProfileManager* testing_profile_manager() {
    return &testing_profile_manager_;
  }

  TestingProfile* profile() { return profile_.get(); }

  ui::ActorUiStateManagerInterface* ui_state_manager() {
    return ui_state_manager_.get();
  }

  std::unique_ptr<tabs::MockTabInterface> CreateMockTab(
      content::WebContents* contents = nullptr) {
    auto mock_tab = std::make_unique<tabs::MockTabInterface>();
    ON_CALL(*mock_tab, GetProfile).WillByDefault(testing::Return(profile()));
    if (contents) {
      ON_CALL(*mock_tab, GetContents).WillByDefault(testing::Return(contents));
    }
    ActorKeyedService::Get(profile())->GetSurfaceRegistry().OnTabCreated(
        *mock_tab);
    return mock_tab;
  }

  void RunTasksUntilIdle() { task_environment_.RunUntilIdle(); }
  void FastForwardBy(base::TimeDelta delta) {
    task_environment_.FastForwardBy(delta);
  }

 protected:
  base::CallbackListSubscription user_confirmation_dialog_subscription_;
  base::CallbackListSubscription confirm_navigation_subscription_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  // Lets ActorKeyedService::CreateHeadlessActorSurface() create a WebContents
  // in this unit test.
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<ui::ActorUiStateManagerInterface> ui_state_manager_;
  TestingProfileManager testing_profile_manager_;
  raw_ptr<TestingProfile> profile_;
};

// Adds a task to ActorKeyedService
TEST_F(ActorKeyedServiceTest, AddActiveTask) {
  auto* actor_service = ActorKeyedService::Get(profile());
  actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager());
  ASSERT_EQ(actor_service->GetActiveTasks().size(), 1u);
  EXPECT_EQ(actor_service->GetActiveTasks().begin()->second->GetState(),
            ActorTask::State::kCreated);
}

// Stops a task.
TEST_F(ActorKeyedServiceTest, StopActiveTask) {
  auto* actor_service = ActorKeyedService::Get(profile());
  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager());

  // Add a tab to the task
  auto mock_tab = CreateMockTab();
  const tabs::TabHandle tab_handle = mock_tab->GetHandle();
  base::WeakPtr<ActorTask> task = actor_service->GetTask(id)->GetWeakPtr();
  base::RunLoop loop;
  task->AddActorSurface(
      ActorSurfaceHandle::From(tab_handle),
      /*stop_task_on_detach=*/true,
      base::BindLambdaForTesting([&](mojom::ActionResultPtr result) {
        EXPECT_TRUE(IsOk(*result));
        loop.Quit();
      }));
  loop.Run();

  EXPECT_TRUE(
      task->IsActingOnActorSurface(ActorSurfaceHandle::From(tab_handle)));
  EXPECT_TRUE(task->HasActorSurface(ActorSurfaceHandle::From(tab_handle)));
  actor_service->StopTask(id, ActorTask::StoppedReason::kTaskComplete);

  // Tasks are deleted asynchronously.
  EXPECT_TRUE(task);
  EXPECT_EQ(task->GetState(), ActorTask::State::kFinished);

  // Ensure the task is eventually deleted.
  WaitForPostedTask();
  ASSERT_EQ(actor_service->GetActiveTasks().size(), 0u);
  ASSERT_FALSE(task);
}

TEST_F(ActorKeyedServiceTest, FindTaskIdsInActive_ReturnsSuccessfully) {
  auto* actor_service = ActorKeyedService::Get(profile());
  actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager());
  const TaskId id2 = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager());
  actor_service->GetTask(id2)->Pause(/*from_actor=*/true);

  // Find a single active task.
  std::vector<TaskId> single_found =
      actor_service->FindTaskIdsInActive([](const ActorTask& task) {
        return task.GetState() == ActorTask::State::kPausedByActor;
      });
  ASSERT_EQ(single_found.size(), 1u);
  EXPECT_EQ(single_found[0], id2);
}

// Test that adding a tab to a paused or stopped task has no effect.
TEST_F(ActorKeyedServiceTest, AddTabToPausedOrStoppedTask) {
  auto* actor_service = ActorKeyedService::Get(profile());
  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager());

  base::WeakPtr<ActorTask> task = actor_service->GetTask(id)->GetWeakPtr();
  ASSERT_TRUE(task);
  auto mock_tab = CreateMockTab();
  const tabs::TabHandle tab_handle = mock_tab->GetHandle();

  // Pause the task and try to add a tab.
  task->Pause(/*from_actor=*/true);
  EXPECT_TRUE(task->IsUnderUserControl());

  {
    base::RunLoop loop;
    task->AddActorSurface(
        ActorSurfaceHandle::From(tab_handle),
        /*stop_task_on_detach=*/true,
        base::BindLambdaForTesting([&](mojom::ActionResultPtr result) {
          EXPECT_EQ(result->code, mojom::ActionResultCode::kTaskPaused);
          loop.Quit();
        }));
    loop.Run();
  }
  EXPECT_FALSE(
      task->IsActingOnActorSurface(ActorSurfaceHandle::From(tab_handle)));
  EXPECT_FALSE(task->HasActorSurface(ActorSurfaceHandle::From(tab_handle)));

  // Stop the task and ensure it is gone.
  actor_service->StopTask(id, ActorTask::StoppedReason::kTaskComplete);
  WaitForPostedTask();
  EXPECT_FALSE(task);
}

// Test tab association to a paused task.
TEST_F(ActorKeyedServiceTest, PausedTaskTabs) {
  auto* actor_service = ActorKeyedService::Get(profile());
  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager());

  base::WeakPtr<ActorTask> task = actor_service->GetTask(id)->GetWeakPtr();
  ASSERT_TRUE(task);
  auto mock_tab = CreateMockTab();
  const tabs::TabHandle tab_handle = mock_tab->GetHandle();

  {
    base::test::TestFuture<mojom::ActionResultPtr> future;
    task->AddActorSurface(ActorSurfaceHandle::From(tab_handle),
                          /*stop_task_on_detach=*/true, future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  // The tab should be both part of the task and actively acting on it when in a
  // created or acting state.

  EXPECT_TRUE(
      task->IsActingOnActorSurface(ActorSurfaceHandle::From(tab_handle)));
  EXPECT_TRUE(task->HasActorSurface(ActorSurfaceHandle::From(tab_handle)));

  task->SetState(ActorTask::State::kActing);

  EXPECT_TRUE(
      task->IsActingOnActorSurface(ActorSurfaceHandle::From(tab_handle)));
  EXPECT_TRUE(task->HasActorSurface(ActorSurfaceHandle::From(tab_handle)));

  task->SetState(ActorTask::State::kReflecting);

  EXPECT_TRUE(
      task->IsActingOnActorSurface(ActorSurfaceHandle::From(tab_handle)));
  EXPECT_TRUE(task->HasActorSurface(ActorSurfaceHandle::From(tab_handle)));

  // Pausing the task should keep the tab in the task but it should no longer be
  // considered acting.

  task->Pause(true);

  EXPECT_FALSE(
      task->IsActingOnActorSurface(ActorSurfaceHandle::From(tab_handle)));
  EXPECT_TRUE(task->HasActorSurface(ActorSurfaceHandle::From(tab_handle)));

  task->Resume();

  EXPECT_TRUE(
      task->IsActingOnActorSurface(ActorSurfaceHandle::From(tab_handle)));
  EXPECT_TRUE(task->HasActorSurface(ActorSurfaceHandle::From(tab_handle)));

  task->Pause(false);

  EXPECT_FALSE(
      task->IsActingOnActorSurface(ActorSurfaceHandle::From(tab_handle)));
  EXPECT_TRUE(task->HasActorSurface(ActorSurfaceHandle::From(tab_handle)));

  task->Resume();

  EXPECT_TRUE(
      task->IsActingOnActorSurface(ActorSurfaceHandle::From(tab_handle)));
  EXPECT_TRUE(task->HasActorSurface(ActorSurfaceHandle::From(tab_handle)));

  // Stop the task. This should (asynchronously) remove the tab from the task.
  actor_service->StopTask(id, ActorTask::StoppedReason::kTaskComplete);
  WaitForPostedTask();
  EXPECT_FALSE(task);
}

TEST_F(ActorKeyedServiceTest, SetsTaskSourceInfo) {
  auto* actor_service = ActorKeyedService::Get(profile());
  const TaskSourceInfo::Conversation kConversation1{
      TaskSourceInfo::Conversation::Provider::kGemini, "conv1"};
  const TaskSourceInfo::Conversation kConversation2{
      TaskSourceInfo::Conversation::Provider::kGemini, "conv2"};

  TaskId task1 = actor_service->CreateTaskWithOptions(
      TaskSourceInfo(TaskSourceInfo::Client::kTest, kConversation1),
      NoEnterprisePolicyChecker(), ui_state_manager());
  TaskId task2 = actor_service->CreateTaskWithOptions(
      TaskSourceInfo(TaskSourceInfo::Client::kTest, kConversation2),
      NoEnterprisePolicyChecker(), ui_state_manager());

  EXPECT_EQ(actor_service->GetTask(task1)->source_info().conversation,
            kConversation1);
  EXPECT_EQ(actor_service->GetTask(task2)->source_info().conversation,
            kConversation2);
}

// Tests that GetActiveTasks() can be called from a TaskStateChangedCallback
// without crashing, even when a task is completing.
TEST_F(ActorKeyedServiceTest, GetActiveTasksDuringStateChangeCallback) {
  auto* actor_service = ActorKeyedService::Get(profile());
  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager());

  bool callback_called = false;
  auto subscription = actor_service->AddTaskStateChangedCallback(
      base::BindLambdaForTesting([&](ActorTask& task) {
        if (ActorTask::IsCompletedState(task.GetState())) {
          // This should not crash. Repro for crash in http://b/493610427.
          actor_service->GetActiveTasks();
          callback_called = true;
        }
      }));

  actor_service->StopTask(id, ActorTask::StoppedReason::kTaskComplete);
  EXPECT_TRUE(callback_called);
}

TEST_F(ActorKeyedServiceTest, InitialTabAssociationOnCreate) {
  auto* actor_service = ActorKeyedService::Get(profile());
  auto mock_tab = CreateMockTab();
  const tabs::TabHandle tab_handle = mock_tab->GetHandle();
  ActorTaskOptions options;
  options.webui_task_options = webui::mojom::TaskOptions::New();
  options.webui_task_options->actuation_tab_id =
      ActorSurfaceHandle::From(tab_handle).raw_value();

  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));

  ActorTask* task = actor_service->GetTask(id);
  ASSERT_TRUE(task);
  EXPECT_TRUE(task->HasActorSurface(ActorSurfaceHandle::From(tab_handle)));
  EXPECT_TRUE(
      task->IsActingOnActorSurface(ActorSurfaceHandle::From(tab_handle)));
  EXPECT_EQ(task->GetActorSurfaces().size(), 1u);
  EXPECT_TRUE(
      task->GetActorSurfaces().contains(ActorSurfaceHandle::From(tab_handle)));
}

TEST_F(ActorKeyedServiceTest, InitialHeadlessSurfaceAssociationOnCreate) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ScopedHeadlessActorSurface headless =
      actor_service->CreateHeadlessActorSurface();
  const ActorSurfaceHandle handle = headless.actor_surface_handle();
  ActorTaskOptions options;
  options.webui_task_options = webui::mojom::TaskOptions::New();
  options.webui_task_options->actuation_tab_id = handle.raw_value();

  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));

  ActorTask* task = actor_service->GetTask(id);
  ASSERT_TRUE(task);
  EXPECT_TRUE(task->HasActorSurface(handle));
  EXPECT_TRUE(task->IsActingOnActorSurface(handle));
}

// A task binds `initial_actor_surfaces` along with `actuation_tab_id`, and a
// HEADLESS task that has them gets no new headless surface.
TEST_F(ActorKeyedServiceTest, InitialActorSurfacesAssociationOnCreate) {
  auto allow_headless = SetSupportsHeadlessSurfaceCreationForTesting(true);
  auto* actor_service = ActorKeyedService::Get(profile());
  std::unique_ptr<tabs::MockTabInterface> mock_tab = CreateMockTab();
  const ActorSurfaceHandle tab_handle =
      ActorSurfaceHandle::From(mock_tab->GetHandle());
  ScopedHeadlessActorSurface headless =
      actor_service->CreateHeadlessActorSurface();
  const ActorSurfaceHandle headless_handle = headless.actor_surface_handle();
  ActorTaskOptions options;
  options.webui_task_options = webui::mojom::TaskOptions::New();
  options.webui_task_options->actuation_tab_id = tab_handle.raw_value();
  options.initial_actor_surfaces = {headless_handle};
  options.execution_mode = proto::TargetSurface::HEADLESS;

  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));

  ActorTask* task = actor_service->GetTask(id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->GetActorSurfaces().size(), 2u);
  EXPECT_TRUE(task->IsActingOnActorSurface(tab_handle));
  EXPECT_TRUE(task->IsActingOnActorSurface(headless_handle));
}

// Passing `initial_actor_surfaces` without `actuation_tab_id` skips creating a
// new headless surface even in HEADLESS mode, skips null handles, and leaves
// caller-owned surfaces alive when the task stops.
TEST_F(ActorKeyedServiceTest,
       InitialActorSurfacesWithoutWebuiTabSkipsHeadlessCreation) {
  auto allow_headless = SetSupportsHeadlessSurfaceCreationForTesting(true);
  auto* actor_service = ActorKeyedService::Get(profile());
  std::unique_ptr<tabs::MockTabInterface> mock_tab = CreateMockTab();
  const ActorSurfaceHandle tab_handle =
      ActorSurfaceHandle::From(mock_tab->GetHandle());
  ScopedHeadlessActorSurface headless =
      actor_service->CreateHeadlessActorSurface();
  const ActorSurfaceHandle headless_handle = headless.actor_surface_handle();

  ActorTaskOptions options;
  options.initial_actor_surfaces = {tab_handle, ActorSurfaceHandle::Null(),
                                    headless_handle};
  options.execution_mode = proto::TargetSurface::HEADLESS;

  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));

  ActorTask* task = actor_service->GetTask(id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->GetActorSurfaces().size(), 2u);
  EXPECT_TRUE(task->IsActingOnActorSurface(tab_handle));
  EXPECT_TRUE(task->IsActingOnActorSurface(headless_handle));

  actor_service->StopTask(id, ActorTask::StoppedReason::kTaskComplete);
  EXPECT_NE(actor_service->GetSurfaceRegistry().Get(headless_handle), nullptr);
}

// Passing only null handles in `initial_actor_surfaces` still creates a new
// headless surface in HEADLESS mode, matching the null `actuation_tab_id` path.
TEST_F(ActorKeyedServiceTest,
       InitialActorSurfacesWithOnlyNullHandlesCreatesHeadlessSurface) {
  auto allow_headless = SetSupportsHeadlessSurfaceCreationForTesting(true);
  auto* actor_service = ActorKeyedService::Get(profile());

  ActorTaskOptions options;
  options.initial_actor_surfaces = {ActorSurfaceHandle::Null()};
  options.execution_mode = proto::TargetSurface::HEADLESS;

  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));

  ActorTask* task = actor_service->GetTask(id);
  ASSERT_TRUE(task);
  ASSERT_EQ(task->GetActorSurfaces().size(), 1u);
  const ActorSurfaceHandle handle = *task->GetActorSurfaces().begin();
  const ActorSurface* surface = actor_service->GetSurfaceRegistry().Get(handle);
  ASSERT_TRUE(surface);
  EXPECT_FALSE(surface->IsTab());
  EXPECT_TRUE(task->IsActingOnActorSurface(handle));
}

// The journal identifies a tab by its tab ID and a headless surface, which has
// no tab, by its surface ID.
TEST_F(ActorKeyedServiceTest, JournalDetailsAddActorSurface) {
  auto mock_tab = CreateMockTab();
  const ActorSurfaceHandle tab_surface =
      ActorSurfaceHandle::From(mock_tab->GetHandle());
  std::vector<mojom::JournalDetailsPtr> tab_details =
      JournalDetailsBuilder()
          .AddActorSurface(tab_surface.raw_value(),
                           tab_surface.GetTabHandle().raw_value())
          .Build();
  ASSERT_EQ(tab_details.size(), 1u);
  EXPECT_EQ(tab_details[0]->key, "tab_id");
  EXPECT_EQ(tab_details[0]->value,
            base::ToString(mock_tab->GetHandle().raw_value()));

  ScopedHeadlessActorSurface headless =
      ActorKeyedService::Get(profile())->CreateHeadlessActorSurface();
  const ActorSurfaceHandle handle = headless.actor_surface_handle();
  std::vector<mojom::JournalDetailsPtr> headless_details =
      JournalDetailsBuilder()
          .AddActorSurface(handle.raw_value(),
                           handle.GetTabHandle().raw_value())
          .Build();
  ASSERT_EQ(headless_details.size(), 1u);
  EXPECT_EQ(headless_details[0]->key, "actor_surface_id");
  EXPECT_EQ(headless_details[0]->value, base::ToString(handle.raw_value()));
}

// `actuation_tab_id` can come from the web client, so a surface ID that another
// profile owns must not be attached to the task.
TEST_F(ActorKeyedServiceTest, InitialSurfaceFromOtherProfileNotAssociated) {
  TestingProfile* other_profile =
      testing_profile_manager()->CreateTestingProfile("other_profile");
  ScopedHeadlessActorSurface other_headless =
      ActorKeyedService::Get(other_profile)->CreateHeadlessActorSurface();
  ActorTaskOptions options;
  options.webui_task_options = webui::mojom::TaskOptions::New();
  options.webui_task_options->actuation_tab_id =
      other_headless.actor_surface_handle().raw_value();

  auto* actor_service = ActorKeyedService::Get(profile());
  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));

  ActorTask* task = actor_service->GetTask(id);
  ASSERT_TRUE(task);
  EXPECT_TRUE(task->GetActorSurfaces().empty());
}

// ActorTask::AddActorSurface() does not attach a surface ID that resolves to no
// surface, but CreateTaskImpl() still creates the task.
TEST_F(ActorKeyedServiceTest, InitialUnknownSurfaceNotAssociated) {
  ActorTaskOptions options;
  options.webui_task_options = webui::mojom::TaskOptions::New();
  options.webui_task_options->actuation_tab_id =
      ActorSurfaceHandle::CreateForTesting().raw_value();

  auto* actor_service = ActorKeyedService::Get(profile());
  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));

  ActorTask* task = actor_service->GetTask(id);
  ASSERT_TRUE(task);
  EXPECT_TRUE(task->GetActorSurfaces().empty());
}

// A HEADLESS task that has no initial surface gets a new headless surface.
TEST_F(ActorKeyedServiceTest, HeadlessModeCreatesHeadlessSurface) {
  auto allow_headless = SetSupportsHeadlessSurfaceCreationForTesting(true);
  auto* actor_service = ActorKeyedService::Get(profile());
  ActorTaskOptions options;
  options.execution_mode = proto::TargetSurface::HEADLESS;
  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));

  ActorTask* task = actor_service->GetTask(id);
  ASSERT_TRUE(task);
  const ActorSurfaceHandle handle = task->GetLastActuatedActorSurface();
  ActorSurface* surface = actor_service->GetSurfaceRegistry().Get(handle);
  ASSERT_TRUE(surface);
  EXPECT_FALSE(surface->IsTab());
  EXPECT_TRUE(task->IsActingOnActorSurface(handle));
}

TEST_F(ActorKeyedServiceTest,
       HeadlessModeSkipsSurfaceCreationWhenBackgroundActuationDisabled) {
  auto disallow_headless = SetSupportsHeadlessSurfaceCreationForTesting(false);
  auto* actor_service = ActorKeyedService::Get(profile());
  ActorTaskOptions options;
  options.execution_mode = proto::TargetSurface::HEADLESS;
  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));

  ActorTask* task = actor_service->GetTask(id);
  ASSERT_TRUE(task);
  EXPECT_TRUE(task->GetActorSurfaces().empty());
  EXPECT_TRUE(task->GetLastActuatedActorSurface().is_null());
}

// The service destroys the headless surface that it created for a task as
// soon as the task completes.
TEST_F(ActorKeyedServiceTest, StoppingTaskDestroysItsHeadlessSurface) {
  auto allow_headless = SetSupportsHeadlessSurfaceCreationForTesting(true);
  auto* actor_service = ActorKeyedService::Get(profile());
  ActorTaskOptions options;
  options.execution_mode = proto::TargetSurface::HEADLESS;
  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));
  ActorTask* task = actor_service->GetTask(id);
  ASSERT_TRUE(task);
  const ActorSurfaceHandle handle = task->GetLastActuatedActorSurface();
  ASSERT_TRUE(actor_service->GetSurfaceRegistry().Get(handle));

  actor_service->StopTask(id, ActorTask::StoppedReason::kTaskComplete);

  EXPECT_FALSE(actor_service->GetSurfaceRegistry().Get(handle));
}

// A HEADLESS task that already has an initial surface uses that surface, and
// the service does not destroy it.
TEST_F(ActorKeyedServiceTest, HeadlessModeKeepsCallerOwnedSurface) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ScopedHeadlessActorSurface headless =
      actor_service->CreateHeadlessActorSurface();
  const ActorSurfaceHandle handle = headless.actor_surface_handle();
  ActorTaskOptions options;
  options.webui_task_options = webui::mojom::TaskOptions::New();
  options.webui_task_options->actuation_tab_id = handle.raw_value();
  options.execution_mode = proto::TargetSurface::HEADLESS;
  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));
  ActorTask* task = actor_service->GetTask(id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->GetActorSurfaces().size(), 1u);
  EXPECT_TRUE(task->HasActorSurface(handle));

  actor_service->StopTask(id, ActorTask::StoppedReason::kTaskComplete);

  EXPECT_TRUE(actor_service->GetSurfaceRegistry().Get(handle));
}

// GetActingActorTaskForWebContents() returns a task only while one is acting on
// the surface that the WebContents backs.
TEST_F(ActorKeyedServiceTest, GetActingActorTaskForWebContents) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ScopedHeadlessActorSurface headless =
      actor_service->CreateHeadlessActorSurface();
  ScopedHeadlessActorSurface other_headless =
      actor_service->CreateHeadlessActorSurface();
  const ActorSurfaceHandle handle = headless.actor_surface_handle();
  ActorSurface* surface = actor_service->GetSurfaceRegistry().Get(handle);
  ASSERT_TRUE(surface);
  ActorSurface* other_surface = actor_service->GetSurfaceRegistry().Get(
      other_headless.actor_surface_handle());
  ASSERT_TRUE(other_surface);
  content::WebContents* web_contents = surface->GetWebContents();
  content::WebContents* other_web_contents = other_surface->GetWebContents();

  // The surfaces exist, but no task does.
  EXPECT_FALSE(actor_service->GetActingActorTaskForWebContents(web_contents));

  ActorTaskOptions options;
  options.webui_task_options = webui::mojom::TaskOptions::New();
  options.webui_task_options->actuation_tab_id = handle.raw_value();
  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));
  ActorTask* task = actor_service->GetTask(id);
  ASSERT_TRUE(task);
  EXPECT_EQ(actor_service->GetActingActorTaskForWebContents(web_contents),
            task);
  // The task is not acting on the other surface.
  EXPECT_FALSE(
      actor_service->GetActingActorTaskForWebContents(other_web_contents));

  actor_service->StopTask(id, ActorTask::StoppedReason::kTaskComplete);

  // The surface outlives the task, so the WebContents still backs it.
  ASSERT_TRUE(actor_service->GetSurfaceRegistry().Get(handle));
  EXPECT_FALSE(actor_service->GetActingActorTaskForWebContents(web_contents));
}

TEST_F(ActorKeyedServiceTest, TraceRecordingToFile) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath trace_file = temp_dir.GetPath().AppendASCII("test_trace.pb");

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchPath(
      switches::kActorTracePath, trace_file);

  TestingProfile* test_profile =
      testing_profile_manager()->CreateTestingProfile("trace_profile");
  auto* actor_service = ActorKeyedService::Get(test_profile);
  ASSERT_TRUE(actor_service);

  RunTasksUntilIdle();

  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager());
  actor_service->StopTask(id, ActorTask::StoppedReason::kTaskComplete);
  testing_profile_manager()->DeleteTestingProfile("trace_profile");

  RunTasksUntilIdle();

  std::optional<int64_t> file_size = base::GetFileSize(trace_file);
  ASSERT_TRUE(file_size.has_value());
  EXPECT_GT(*file_size, 0);
}

TEST_F(ActorKeyedServiceTest, TraceRecordingToDirectory) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchPath(
      switches::kActorTracePath, temp_dir.GetPath());

  TestingProfile* test_profile =
      testing_profile_manager()->CreateTestingProfile("trace_profile_dir");
  auto* actor_service = ActorKeyedService::Get(test_profile);
  ASSERT_TRUE(actor_service);

  RunTasksUntilIdle();

  base::FilePath expected_trace_file =
      temp_dir.GetPath().AppendASCII("actor_trace.pb");

  TaskId id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager());
  actor_service->StopTask(id, ActorTask::StoppedReason::kTaskComplete);
  testing_profile_manager()->DeleteTestingProfile("trace_profile_dir");

  RunTasksUntilIdle();

  std::optional<int64_t> file_size = base::GetFileSize(expected_trace_file);
  ASSERT_TRUE(file_size.has_value());
  EXPECT_GT(*file_size, 0);
}

TEST_F(ActorKeyedServiceTest, PendingTasksLifecycle) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  EXPECT_EQ(0u, actor_service->GetPendingTasksCount());
  EXPECT_FALSE(actor_service->HasPendingTask("msg-1"));

  int notification_call_count = 0;
  size_t last_notified_count = 999;
  base::CallbackListSubscription subscription =
      actor_service->AddPendingTaskCountChangedCallback(
          base::BindLambdaForTesting([&](size_t count) {
            notification_call_count++;
            last_notified_count = count;
          }));

  std::vector<std::string> added_tasks;
  base::CallbackListSubscription added_subscription =
      actor_service->AddPendingTaskAddedCallback(
          base::BindLambdaForTesting([&](const std::string& context_id) {
            added_tasks.push_back(context_id);
          }));

  // Adding a pending task fires notification.
  actor_service->AddPendingTask("msg-1");
  EXPECT_EQ(1, notification_call_count);
  EXPECT_EQ(1u, actor_service->GetPendingTasksCount());
  EXPECT_TRUE(actor_service->HasPendingTask("msg-1"));
  EXPECT_EQ(1u, last_notified_count);
  EXPECT_THAT(added_tasks, testing::ElementsAre("msg-1"));

  // Duplicate addition is ignored and does NOT fire notification.
  actor_service->AddPendingTask("msg-1");
  EXPECT_EQ(1, notification_call_count);
  EXPECT_EQ(1u, actor_service->GetPendingTasksCount());
  EXPECT_THAT(added_tasks, testing::ElementsAre("msg-1"));

  // Second pending task.
  actor_service->AddPendingTask("msg-2");
  EXPECT_EQ(2, notification_call_count);
  EXPECT_EQ(2u, actor_service->GetPendingTasksCount());
  EXPECT_EQ(2u, last_notified_count);
  EXPECT_THAT(added_tasks, testing::ElementsAre("msg-1", "msg-2"));

  // Remove first pending task.
  actor_service->RemovePendingTask("msg-1");
  EXPECT_EQ(3, notification_call_count);
  EXPECT_EQ(1u, actor_service->GetPendingTasksCount());
  EXPECT_FALSE(actor_service->HasPendingTask("msg-1"));
  EXPECT_TRUE(actor_service->HasPendingTask("msg-2"));
  EXPECT_EQ(1u, last_notified_count);

  // Remove second pending task.
  actor_service->RemovePendingTask("msg-2");
  EXPECT_EQ(4, notification_call_count);
  EXPECT_EQ(0u, actor_service->GetPendingTasksCount());
  EXPECT_EQ(0u, last_notified_count);

  // Adding without background setup updates the count but skips the added
  // callback.
  actor_service->AddPendingTaskWithoutBackgroundSetup("msg-no-notify");
  EXPECT_EQ(5, notification_call_count);
  EXPECT_EQ(1u, actor_service->GetPendingTasksCount());
  EXPECT_TRUE(actor_service->HasPendingTask("msg-no-notify"));
  EXPECT_EQ(1u, last_notified_count);
  EXPECT_THAT(added_tasks, testing::ElementsAre("msg-1", "msg-2"));

  actor_service->RemovePendingTask("msg-no-notify");
  EXPECT_EQ(6, notification_call_count);
  EXPECT_EQ(0u, actor_service->GetPendingTasksCount());
}

TEST_F(ActorKeyedServiceTest, PendingTaskRemovedOnFailureAndCancellation) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  // 1. Verify NotifyBackgroundSetupFailed removes the pending task.
  actor_service->AddPendingTask("fail-msg");
  EXPECT_EQ(1u, actor_service->GetPendingTasksCount());
  EXPECT_TRUE(actor_service->HasPendingTask("fail-msg"));

  actor_service->NotifyBackgroundSetupFailed("fail-msg");
  EXPECT_EQ(0u, actor_service->GetPendingTasksCount());
  EXPECT_FALSE(actor_service->HasPendingTask("fail-msg"));

  // 2. Verify OnMessageTriggerTaskStopped removes the pending task.
  actor_service->AddPendingTask("cancel-msg");
  EXPECT_EQ(1u, actor_service->GetPendingTasksCount());
  EXPECT_TRUE(actor_service->HasPendingTask("cancel-msg"));

  actor_service->OnMessageTriggerTaskStopped("cancel-msg");
  EXPECT_EQ(0u, actor_service->GetPendingTasksCount());
  EXPECT_FALSE(actor_service->HasPendingTask("cancel-msg"));
}

TEST_F(ActorKeyedServiceTest, ExternalTriggerTimesOutWhenNoTaskArrives) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  size_t last_notified_count = 99;
  int added_callback_count = 0;
  base::CallbackListSubscription count_subscription =
      actor_service->AddPendingTaskCountChangedCallback(
          base::BindLambdaForTesting(
              [&](size_t count) { last_notified_count = count; }));
  base::CallbackListSubscription added_subscription =
      actor_service->AddPendingTaskAddedCallback(base::BindLambdaForTesting(
          [&](const std::string&) { ++added_callback_count; }));

  actor_service->AddExternalTriggerPendingTask(base::Minutes(2));
  EXPECT_TRUE(actor_service->HasExternalTriggerPendingTaskForTesting());
  EXPECT_EQ(1u, actor_service->GetPendingTasksCount());
  EXPECT_EQ(1u, last_notified_count);
  EXPECT_EQ(0, added_callback_count);

  // Advance by 1 minute: external trigger is still within its 2-minute window.
  FastForwardBy(base::Minutes(1));
  EXPECT_TRUE(actor_service->HasExternalTriggerPendingTaskForTesting());
  EXPECT_EQ(1u, actor_service->GetPendingTasksCount());

  // Advance to 2 minutes: external trigger expires and drops pending count to
  // 0 so the foreground service stops cleanly.
  FastForwardBy(base::Minutes(1));
  EXPECT_FALSE(actor_service->HasExternalTriggerPendingTaskForTesting());
  EXPECT_EQ(0u, actor_service->GetPendingTasksCount());
  EXPECT_EQ(0u, last_notified_count);
  EXPECT_EQ(0, added_callback_count);
}

TEST_F(ActorKeyedServiceTest,
       ExternalTriggerHandsOffAtomicallyToFcmPendingTaskWithoutTimeout) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  std::vector<size_t> observed_counts;
  std::vector<std::string> provisioned_contexts;
  base::CallbackListSubscription count_subscription =
      actor_service->AddPendingTaskCountChangedCallback(
          base::BindLambdaForTesting(
              [&](size_t count) { observed_counts.push_back(count); }));
  base::CallbackListSubscription added_subscription =
      actor_service->AddPendingTaskAddedCallback(base::BindLambdaForTesting(
          [&](const std::string& id) { provisioned_contexts.push_back(id); }));

  // External Gemini intent arrives at t = 0s.
  actor_service->AddExternalTriggerPendingTask(base::Minutes(2));
  EXPECT_EQ(1u, actor_service->GetPendingTasksCount());
  EXPECT_THAT(observed_counts, testing::ElementsAre(1u));
  EXPECT_TRUE(provisioned_contexts.empty());
  EXPECT_FALSE(actor_service->HasPendingTask("fcm-context-1"));

  // FCM TriggerActuationRequest arrives at t = 5s: pending count stays at 1
  // without dropping to 0, and the external trigger timeout is cancelled.
  FastForwardBy(base::Seconds(5));
  actor_service->AddPendingTask("fcm-context-1");
  EXPECT_FALSE(actor_service->HasExternalTriggerPendingTaskForTesting());
  EXPECT_TRUE(actor_service->HasPendingTask("fcm-context-1"));
  EXPECT_EQ(1u, actor_service->GetPendingTasksCount());
  EXPECT_THAT(observed_counts, testing::ElementsAre(1u));
  EXPECT_THAT(provisioned_contexts, testing::ElementsAre("fcm-context-1"));

  // Even if WebUI loading + server planning exceeds 2 minutes, the FCM pending
  // task remains alive until explicitly resolved by Glic/server.
  FastForwardBy(base::Minutes(3));
  EXPECT_TRUE(actor_service->HasPendingTask("fcm-context-1"));
  EXPECT_EQ(1u, actor_service->GetPendingTasksCount());

  actor_service->RemovePendingTask("fcm-context-1");
  EXPECT_EQ(0u, actor_service->GetPendingTasksCount());
  EXPECT_THAT(observed_counts, testing::ElementsAre(1u, 0u));
}

TEST_F(ActorKeyedServiceTest,
       RepeatedExternalTriggerRefreshesTimeoutWithoutDoubleCounting) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  actor_service->AddExternalTriggerPendingTask(base::Minutes(2));
  EXPECT_EQ(1u, actor_service->GetPendingTasksCount());

  // Re-trigger at t = 45s resets the 2-minute window without double counting.
  FastForwardBy(base::Seconds(45));
  actor_service->AddExternalTriggerPendingTask(base::Minutes(2));
  EXPECT_EQ(1u, actor_service->GetPendingTasksCount());

  // Still pending at t = 120s (75s into second trigger).
  FastForwardBy(base::Seconds(75));
  EXPECT_TRUE(actor_service->HasExternalTriggerPendingTaskForTesting());
  EXPECT_EQ(1u, actor_service->GetPendingTasksCount());

  // Expires cleanly at t = 165s (120s after second trigger).
  FastForwardBy(base::Seconds(45));
  EXPECT_FALSE(actor_service->HasExternalTriggerPendingTaskForTesting());
  EXPECT_EQ(0u, actor_service->GetPendingTasksCount());
}

TEST_F(ActorKeyedServiceTest,
       DirectCreateTaskClearsExternalTriggerPendingTask) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  actor_service->AddExternalTriggerPendingTask(base::Minutes(2));
  EXPECT_TRUE(actor_service->HasExternalTriggerPendingTaskForTesting());
  EXPECT_EQ(1u, actor_service->GetPendingTasksCount());

  TaskId task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager());
  EXPECT_FALSE(actor_service->HasExternalTriggerPendingTaskForTesting());
  EXPECT_EQ(0u, actor_service->GetPendingTasksCount());
  EXPECT_EQ(1u, actor_service->GetActiveTasksCount());

  actor_service->StopTask(task_id, ActorTask::StoppedReason::kTaskComplete);
  EXPECT_EQ(0u, actor_service->GetPendingTasksCount());
}

// `PerformActions()` rejects calls for an unknown task or without actions
// without running their `on_actions_accepted`. Their results are delivered
// asynchronously, which doesn't affect a later call that is accepted in the
// meantime.
TEST_F(ActorKeyedServiceTest,
       PerformActionsOnActionsAcceptedNotRunForRejectedCalls) {
  using PerformActionsFuture =
      base::test::TestFuture<std::vector<ToolResultWithLatencyInfo>,
                             TabObservationStrategy>;
  auto* actor_service = ActorKeyedService::Get(profile());
  TaskId task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager());

  PerformActionsFuture empty_actions_result;
  actor_service->PerformActions(
      task_id, std::vector<std::unique_ptr<ToolRequest>>(), ActorTaskMetadata(),
      base::MakeExpectedNotRunClosure(FROM_HERE),
      empty_actions_result.GetCallback());

  PerformActionsFuture unknown_task_result;
  std::vector<std::unique_ptr<ToolRequest>> unknown_task_actions;
  unknown_task_actions.push_back(std::make_unique<FakeToolRequest>(
      base::BindOnce(
          [](DeprecatedToolCallback) { ADD_FAILURE() << "Tool invoked"; }),
      /*on_destroy=*/base::DoNothing()));
  actor_service->PerformActions(
      TaskId(task_id.value() + 1), std::move(unknown_task_actions),
      ActorTaskMetadata(), base::MakeExpectedNotRunClosure(FROM_HERE),
      unknown_task_result.GetCallback());

  // These actions don't run on a tab, so they are accepted right away, before
  // the rejected calls' results are delivered.
  std::vector<std::unique_ptr<ToolRequest>> actions;
  base::test::TestFuture<DeprecatedToolCallback> on_invoke_future;
  actions.push_back(
      std::make_unique<FakeToolRequest>(on_invoke_future.GetCallback(),
                                        /*on_destroy=*/base::DoNothing()));
  base::test::TestFuture<void> accepted;
  PerformActionsFuture result;
  actor_service->PerformActions(task_id, std::move(actions),
                                ActorTaskMetadata(), accepted.GetCallback(),
                                result.GetCallback());
  EXPECT_TRUE(accepted.IsReady());
  EXPECT_FALSE(empty_actions_result.IsReady());
  EXPECT_FALSE(unknown_task_result.IsReady());

  ASSERT_TRUE(on_invoke_future.Wait());
  std::move(on_invoke_future.Take()).Run(MakeOkResult());
  ASSERT_TRUE(result.Wait());
  EXPECT_EQ(result.Get<0>()[0].tool_result.deprecated_action_result()->code,
            mojom::ActionResultCode::kOk);
  EXPECT_EQ(empty_actions_result.Get<0>()[0]
                .tool_result.deprecated_action_result()
                ->code,
            mojom::ActionResultCode::kEmptyActionSequence);
  EXPECT_EQ(unknown_task_result.Get<0>()[0]
                .tool_result.deprecated_action_result()
                ->code,
            mojom::ActionResultCode::kTaskWentAway);
}

TEST_F(ActorKeyedServiceTest, CreateTaskWithOptions_PopulatesActorTaskOptions) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  auto webui_task_options = webui::mojom::TaskOptions::New();
  webui_task_options->title = "Configured Task";
  webui_task_options->duration = webui::mojom::TaskDuration::kTransient;
  webui_task_options->feature_mode =
      glic::mojom::FeatureMode::kExperimentalTriggering;

  optimization_guide::proto::AgentContainerConfig agent_container_config;
  optimization_guide::proto::Site* site =
      agent_container_config.add_location_rules()
          ->mutable_location()
          ->mutable_site();
  site->set_protocol(optimization_guide::proto::Protocol::PROTOCOL_HTTPS);
  site->set_domain("example.com");

  MockActorTaskDelegate mock_delegate;
  ActorTaskOptions options;
  options.webui_task_options = std::move(webui_task_options);
  options.delegate = mock_delegate.GetWeakPtr();
  options.glic_initial_invocation_source =
      glic::mojom::InvocationSource::kUniversalCart;
  options.agent_container_config = agent_container_config;

  TaskId task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));
  ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->title(), "Configured Task");
  EXPECT_EQ(task->delegate().get(), &mock_delegate);
  EXPECT_EQ(task->get_task_duration(), ActorTask::TaskDuration::kTransient);
  EXPECT_EQ(task->feature_mode(),
            glic::mojom::FeatureMode::kExperimentalTriggering);
  EXPECT_EQ(task->glic_initial_invocation_source(),
            glic::mojom::InvocationSource::kUniversalCart);

  const auto& slot = task->GetExecutionEngine()
                         .GetOriginGatingChecker()
                         .task_policy_config_slot();
  ASSERT_TRUE(slot.has_value());
  EXPECT_EQ(slot.value(), ConvertAgentContainerConfig(agent_container_config));
}

TEST_F(ActorKeyedServiceTest, CreateTaskWithOptions_SkipHistoryRecording) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  TaskId default_options_task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager());
  const ActorTask* default_options_task =
      actor_service->GetTask(default_options_task_id);
  ASSERT_TRUE(default_options_task);
  EXPECT_FALSE(default_options_task->skip_history_recording());

  ActorTaskOptions skip_options;
  skip_options.skip_history_recording = true;
  TaskId skip_task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(skip_options));
  const ActorTask* skip_task = actor_service->GetTask(skip_task_id);
  ASSERT_TRUE(skip_task);
  EXPECT_TRUE(skip_task->skip_history_recording());
}

TEST_F(ActorKeyedServiceTest, CreateTaskWithOptions_FlowDelegate) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  TaskId default_task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager());
  EXPECT_TRUE(
      actor_service->GetTask(default_task_id)->ui_options().show_browser_ui);

  DisabledUiActorFlowDelegate disabled_ui_delegate;
  ActorTaskOptions disabled_ui_options;
  disabled_ui_options.flow_delegate = disabled_ui_delegate.GetWeakPtr();
  TaskId disabled_ui_task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(disabled_ui_options));
  EXPECT_FALSE(actor_service->GetTask(disabled_ui_task_id)
                   ->ui_options()
                   .show_browser_ui);
}

TEST_F(ActorKeyedServiceTest, TaskKeepsFlowDelegateAnswerAfterDelegateIsGone) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  auto flow_delegate = std::make_unique<DisabledUiActorFlowDelegate>();
  ActorTaskOptions options;
  options.flow_delegate = flow_delegate->GetWeakPtr();
  TaskId task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));
  flow_delegate.reset();

  EXPECT_FALSE(actor_service->GetTask(task_id)->ui_options().show_browser_ui);
}

TEST_F(ActorKeyedServiceTest, CreateTaskShowsBrowserUi) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  TaskId task_id = actor_service->CreateTask(TestTaskSourceInfo(),
                                             NoEnterprisePolicyChecker());

  EXPECT_TRUE(actor_service->GetTask(task_id)->ui_options().show_browser_ui);
}

class RecordingActorFlowDelegate final : public ActorFlowDelegate {
 public:
  explicit RecordingActorFlowDelegate(
      base::RepeatingCallback<void(TaskId, tabs::TabHandle)> on_tab_added = {})
      : on_tab_added_(std::move(on_tab_added)) {}

  void OnTabAddedToTask(TaskId task_id, tabs::TabHandle tab_handle) override {
    added_tabs_.emplace_back(task_id, tab_handle);
    if (on_tab_added_) {
      on_tab_added_.Run(task_id, tab_handle);
    }
  }

  base::WeakPtr<ActorFlowDelegate> GetWeakPtr() override {
    return weak_ptr_factory_.GetWeakPtr();
  }

  const std::vector<std::pair<TaskId, tabs::TabHandle>>& added_tabs() const {
    return added_tabs_;
  }

 private:
  base::RepeatingCallback<void(TaskId, tabs::TabHandle)> on_tab_added_;
  std::vector<std::pair<TaskId, tabs::TabHandle>> added_tabs_;
  base::WeakPtrFactory<RecordingActorFlowDelegate> weak_ptr_factory_{this};
};

TEST_F(ActorKeyedServiceTest, FlowDelegateNotifiedWhenTabAddedOnce) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  RecordingActorFlowDelegate flow_delegate;
  ActorTaskOptions options;
  options.flow_delegate = flow_delegate.GetWeakPtr();
  TaskId task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));
  ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);

  std::unique_ptr<tabs::MockTabInterface> mock_tab = CreateMockTab();
  const tabs::TabHandle tab_handle = mock_tab->GetHandle();

  base::test::TestFuture<mojom::ActionResultPtr> first_add;
  task->AddActorSurface(ActorSurfaceHandle::From(tab_handle),
                        /*stop_task_on_detach=*/true, first_add.GetCallback());
  EXPECT_TRUE(IsOk(*first_add.Get()));
  RunTasksUntilIdle();

  EXPECT_THAT(flow_delegate.added_tabs(),
              testing::ElementsAre(std::pair(task_id, tab_handle)));

  base::test::TestFuture<mojom::ActionResultPtr> duplicate_add;
  task->AddActorSurface(ActorSurfaceHandle::From(tab_handle),
                        /*stop_task_on_detach=*/true,
                        duplicate_add.GetCallback());
  EXPECT_TRUE(IsOk(*duplicate_add.Get()));
  RunTasksUntilIdle();

  EXPECT_THAT(flow_delegate.added_tabs(),
              testing::ElementsAre(std::pair(task_id, tab_handle)));
}

TEST_F(ActorKeyedServiceTest, FlowDelegateNotNotifiedForHeadlessSurface) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  RecordingActorFlowDelegate flow_delegate;
  ActorTaskOptions options;
  options.flow_delegate = flow_delegate.GetWeakPtr();
  TaskId task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));
  ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);

  ScopedHeadlessActorSurface headless =
      actor_service->CreateHeadlessActorSurface();
  base::test::TestFuture<mojom::ActionResultPtr> added;
  task->AddActorSurface(headless.actor_surface_handle(),
                        /*stop_task_on_detach=*/true, added.GetCallback());
  EXPECT_TRUE(IsOk(*added.Get()));
  RunTasksUntilIdle();

  EXPECT_TRUE(flow_delegate.added_tabs().empty());
}

TEST_F(ActorKeyedServiceTest,
       DestroyedFlowDelegateBeforePostedCallbackIsIgnored) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  auto flow_delegate = std::make_unique<RecordingActorFlowDelegate>();
  ActorTaskOptions options;
  options.flow_delegate = flow_delegate->GetWeakPtr();
  TaskId task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));
  ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);

  std::unique_ptr<tabs::MockTabInterface> mock_tab = CreateMockTab();
  base::test::TestFuture<mojom::ActionResultPtr> added;
  task->AddActorSurface(ActorSurfaceHandle::From(mock_tab->GetHandle()),
                        /*stop_task_on_detach=*/true, added.GetCallback());
  flow_delegate.reset();

  EXPECT_TRUE(IsOk(*added.Get()));
  RunTasksUntilIdle();
}

TEST_F(ActorKeyedServiceTest,
       FlowDelegateNotifiedAsynchronouslyAfterInitialTabTaskRegistered) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  bool saw_registered_task = false;
  RecordingActorFlowDelegate flow_delegate(
      base::BindLambdaForTesting([&](TaskId notified_task_id, tabs::TabHandle) {
        saw_registered_task =
            actor_service->GetTask(notified_task_id) != nullptr;
      }));
  std::unique_ptr<tabs::MockTabInterface> mock_tab = CreateMockTab();
  const tabs::TabHandle tab_handle = mock_tab->GetHandle();
  ActorTaskOptions options;
  options.webui_task_options = webui::mojom::TaskOptions::New();
  options.webui_task_options->actuation_tab_id =
      ActorSurfaceHandle::From(tab_handle).raw_value();
  options.flow_delegate = flow_delegate.GetWeakPtr();

  TaskId task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));
  EXPECT_TRUE(flow_delegate.added_tabs().empty());

  RunTasksUntilIdle();
  EXPECT_TRUE(saw_registered_task);
  EXPECT_THAT(flow_delegate.added_tabs(),
              testing::ElementsAre(std::pair(task_id, tab_handle)));
}

TEST_F(ActorKeyedServiceTest,
       FlowDelegateNotNotifiedWhenTaskStoppedBeforeCallbackRuns) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  RecordingActorFlowDelegate flow_delegate;
  ActorTaskOptions options;
  options.flow_delegate = flow_delegate.GetWeakPtr();
  TaskId task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));
  ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);

  std::unique_ptr<tabs::MockTabInterface> mock_tab = CreateMockTab();
  task->AddActorSurface(ActorSurfaceHandle::From(mock_tab->GetHandle()),
                        /*stop_task_on_detach=*/true, base::DoNothing());
  actor_service->StopTask(task_id, ActorTask::StoppedReason::kStoppedByUser);

  RunTasksUntilIdle();
  EXPECT_TRUE(flow_delegate.added_tabs().empty());
}

TEST_F(ActorKeyedServiceTest,
       FlowDelegateNotNotifiedWhenTabRemovedBeforeCallbackRuns) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  RecordingActorFlowDelegate flow_delegate;
  ActorTaskOptions options;
  options.flow_delegate = flow_delegate.GetWeakPtr();
  TaskId task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));
  ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);

  std::unique_ptr<tabs::MockTabInterface> mock_tab = CreateMockTab();
  const tabs::TabHandle tab_handle = mock_tab->GetHandle();
  task->AddActorSurface(ActorSurfaceHandle::From(tab_handle),
                        /*stop_task_on_detach=*/true, base::DoNothing());
  task->RemoveActorSurface(ActorSurfaceHandle::From(tab_handle));

  RunTasksUntilIdle();
  EXPECT_TRUE(flow_delegate.added_tabs().empty());
}

TEST_F(ActorKeyedServiceTest,
       FlowDelegateNotNotifiedWhenTabClosedBeforeCallbackRuns) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  RecordingActorFlowDelegate flow_delegate;
  ActorTaskOptions options;
  options.flow_delegate = flow_delegate.GetWeakPtr();
  TaskId task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));
  ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);

  std::unique_ptr<tabs::MockTabInterface> mock_tab = CreateMockTab();
  task->AddActorSurface(ActorSurfaceHandle::From(mock_tab->GetHandle()),
                        /*stop_task_on_detach=*/false, base::DoNothing());
  mock_tab.reset();

  RunTasksUntilIdle();
  EXPECT_TRUE(flow_delegate.added_tabs().empty());
}

TEST_F(ActorKeyedServiceTest,
       FlowDelegateNotNotifiedWhenSurfaceDemotedBeforeCallbackRuns) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  RecordingActorFlowDelegate flow_delegate;
  ActorTaskOptions options;
  options.flow_delegate = flow_delegate.GetWeakPtr();
  TaskId task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager(),
      std::move(options));
  ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);

  ScopedHeadlessActorSurface headless =
      actor_service->CreateHeadlessActorSurface();
  ActorSurface* surface =
      actor_service->GetSurfaceRegistry().Get(headless.actor_surface_handle());
  ASSERT_TRUE(surface);
  std::unique_ptr<tabs::MockTabInterface> mock_tab =
      CreateMockTab(surface->GetWebContents());
  task->AddActorSurface(ActorSurfaceHandle::From(mock_tab->GetHandle()),
                        /*stop_task_on_detach=*/false, base::DoNothing());
  actor_service->GetSurfaceRegistry().OnSurfaceWillBeDemoted(
      headless.actor_surface_handle());

  RunTasksUntilIdle();
  EXPECT_TRUE(flow_delegate.added_tabs().empty());
}

TEST_F(ActorKeyedServiceTest,
       RequestActorSurfaceObservationFailsWhenTabDestroyedBeforeSurface) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);
  TaskId task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager());

  std::unique_ptr<tabs::MockTabInterface> mock_tab = CreateMockTab();
  const tabs::TabHandle tab_handle = mock_tab->GetHandle();
  const ActorSurfaceHandle surface_handle =
      ActorSurfaceHandle::From(tab_handle);
  ASSERT_FALSE(surface_handle.is_null());

  // Destroy the `MockTabInterface` before the `ActorSurfaceRegistry` entry is
  // removed, simulating a teardown race.
  mock_tab.reset();

  base::test::TestFuture<ActorKeyedService::TabObservationResult> obs_future;
  actor_service->RequestActorSurfaceObservation(
      surface_handle, task_id, std::nullopt, obs_future.GetCallback());
  const auto& result = obs_future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(
      result.error().error_code,
      page_content_annotations::FetchPageContextError::kWebContentsWentAway);
  EXPECT_EQ(result.error().message, "Tab went away");

  actor_service->GetSurfaceRegistry().OnTabWillBeDestroyed(tab_handle);
}

TEST_F(ActorKeyedServiceTest,
       RequestActorSurfaceObservationFailsWhenWebContentsIsBeingDestroyed) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);
  TaskId task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager());

  std::unique_ptr<content::WebContents> wc =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc.get(), GURL("https://example.com/"));
  std::unique_ptr<tabs::MockTabInterface> mock_tab = CreateMockTab();
  ON_CALL(*mock_tab, GetContents()).WillByDefault(testing::Return(wc.get()));
  const tabs::TabHandle tab_handle = mock_tab->GetHandle();
  const ActorSurfaceHandle surface_handle =
      ActorSurfaceHandle::From(tab_handle);

  class DestroyingObserver : public content::WebContentsObserver {
   public:
    DestroyingObserver(
        content::WebContents* wc,
        ActorKeyedService& service,
        ActorSurfaceHandle surface_handle,
        TaskId task_id,
        base::test::TestFuture<ActorKeyedService::TabObservationResult>& future)
        : content::WebContentsObserver(wc),
          service_(service),
          surface_handle_(surface_handle),
          task_id_(task_id),
          future_(future) {}

    void RenderFrameDeleted(
        content::RenderFrameHost* render_frame_host) override {
      if (called_ || !web_contents()->IsBeingDestroyed()) {
        return;
      }
      called_ = true;
      service_->RequestActorSurfaceObservation(
          surface_handle_, task_id_, std::nullopt, future_->GetCallback());
      // Must fail asynchronously without entering `FetchPageContext()`.
      EXPECT_FALSE(future_->IsReady());
    }

   private:
    bool called_ = false;
    const raw_ref<ActorKeyedService> service_;
    ActorSurfaceHandle surface_handle_;
    TaskId task_id_;
    const raw_ref<
        base::test::TestFuture<ActorKeyedService::TabObservationResult>>
        future_;
  };

  base::test::TestFuture<ActorKeyedService::TabObservationResult> obs_future;
  DestroyingObserver observer(wc.get(), *actor_service, surface_handle, task_id,
                              obs_future);
  wc.reset();

  const auto& result = obs_future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(
      result.error().error_code,
      page_content_annotations::FetchPageContextError::kWebContentsWentAway);
  EXPECT_EQ(result.error().message, "Tab went away");

  actor_service->GetSurfaceRegistry().OnTabWillBeDestroyed(tab_handle);
}

TEST_F(ActorKeyedServiceTest,
       RequestTabObservationWithNullTaskIdUsesFallbackPolicyChecker) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  base::ListValue blocklist;
  blocklist.Append("blocked.example.com");
  profile()->GetPrefs()->SetList(glic::prefs::kGlicActuationOnWebBlockedForURLs,
                                 std::move(blocklist));

  std::unique_ptr<content::WebContents> wc =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc.get(), GURL("https://blocked.example.com/secret"));
  std::unique_ptr<tabs::MockTabInterface> mock_tab = CreateMockTab();
  ON_CALL(*mock_tab, GetContents()).WillByDefault(testing::Return(wc.get()));

  base::test::TestFuture<ActorKeyedService::TabObservationResult> obs_future;
  actor_service->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(mock_tab->GetHandle()), TaskId(), std::nullopt,
      obs_future.GetCallback());
  EXPECT_FALSE(obs_future.IsReady());
  const auto& result = obs_future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(
      result.error().error_code,
      page_content_annotations::FetchPageContextError::kPageContextNotEligible);
  EXPECT_EQ(result.error().message,
            "Tab observation blocked by enterprise policy");

  // Allowed URL with null `TaskId` passes policy pre-check and proceeds to
  // fetch.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc.get(), GURL("https://allowed.example.com/page"));
  base::test::TestFuture<ActorKeyedService::TabObservationResult>
      allowed_future;
  actor_service->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(mock_tab->GetHandle()), TaskId(), std::nullopt,
      allowed_future.GetCallback());
  const auto& allowed_result = allowed_future.Get();
  // `TestWebContents` completes `FetchPageContext()` rather than failing policy
  // check.
  EXPECT_TRUE(allowed_result.has_value());
}

TEST_F(ActorKeyedServiceTest,
       RequestTabObservationFallsBackToProfileCheckerAfterTaskStopped) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  TaskId stopped_task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), ui_state_manager());
  actor_service->StopTask(stopped_task_id,
                          ActorTask::StoppedReason::kTaskComplete);
  WaitForPostedTask();
  ASSERT_EQ(actor_service->GetTask(stopped_task_id), nullptr);

  base::ListValue blocklist;
  blocklist.Append("blocked.example.com");
  profile()->GetPrefs()->SetList(glic::prefs::kGlicActuationOnWebBlockedForURLs,
                                 std::move(blocklist));

  std::unique_ptr<content::WebContents> wc =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  std::unique_ptr<tabs::MockTabInterface> mock_tab = CreateMockTab();
  ON_CALL(*mock_tab, GetContents()).WillByDefault(testing::Return(wc.get()));

  // Allowed URL with a stopped/deleted `TaskId` falls back to the profile-level
  // checker and keeps journal attribution on `stopped_task_id`.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc.get(), GURL("https://allowed.example.com/page"));
  ActorJournalRecorder journal_recorder(actor_service->GetJournal());
  base::test::TestFuture<ActorKeyedService::TabObservationResult>
      allowed_future;
  actor_service->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(mock_tab->GetHandle()), stopped_task_id,
      std::nullopt, allowed_future.GetCallback());
  const auto& allowed_result = allowed_future.Get();
  EXPECT_TRUE(allowed_result.has_value());
  std::vector<ActorJournalRecorder::Entry> entries =
      journal_recorder.GetEntries("RequestTabObservation");
  ASSERT_FALSE(entries.empty());
  EXPECT_EQ(entries.back().task_id, stopped_task_id);
  const size_t entry_count = entries.size();

  // Blocked URL with a stopped/deleted `TaskId` is still withheld by policy.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc.get(), GURL("https://blocked.example.com/secret"));
  base::test::TestFuture<ActorKeyedService::TabObservationResult>
      blocked_future;
  actor_service->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(mock_tab->GetHandle()), stopped_task_id,
      std::nullopt, blocked_future.GetCallback());
  const auto& blocked_result = blocked_future.Get();
  ASSERT_FALSE(blocked_result.has_value());
  EXPECT_EQ(
      blocked_result.error().error_code,
      page_content_annotations::FetchPageContextError::kPageContextNotEligible);
  EXPECT_EQ(blocked_result.error().message,
            "Tab observation blocked by enterprise policy");
  entries = journal_recorder.GetEntries("RequestTabObservation");
  ASSERT_GT(entries.size(), entry_count);
  EXPECT_EQ(entries.back().task_id, stopped_task_id);
}

class FakeAIPageContentAgent : public blink::mojom::AIPageContentAgent {
 public:
  explicit FakeAIPageContentAgent(content::RenderFrameHost* render_frame_host)
      : frame_token_(render_frame_host->GetGlobalFrameToken()) {
    service_manager::InterfaceProvider::TestApi(
        render_frame_host->GetRemoteInterfaces())
        .SetBinderForName(blink::mojom::AIPageContentAgent::Name_,
                          base::BindRepeating(&FakeAIPageContentAgent::Bind,
                                              base::Unretained(this)));
  }

  ~FakeAIPageContentAgent() override {
    receivers_.Clear();
    if (content::RenderFrameHost* rfh =
            content::RenderFrameHost::FromFrameToken(frame_token_)) {
      service_manager::InterfaceProvider::TestApi test_api(
          rfh->GetRemoteInterfaces());
      if (test_api.HasBinderForName(blink::mojom::AIPageContentAgent::Name_)) {
        test_api.ClearBinderForName(blink::mojom::AIPageContentAgent::Name_);
      }
    }
  }

  void GetAIPageContent(blink::mojom::AIPageContentOptionsPtr options,
                        GetAIPageContentCallback callback) override {
    saved_callbacks_.push_back(std::move(callback));
    if (on_request_) {
      std::move(on_request_).Run();
    }
  }

  void GetImageBytes(int32_t dom_node_id,
                     const blink::DocumentToken& document_token,
                     GetImageBytesCallback callback) override {
    std::move(callback).Run(nullptr);
  }

  void WaitForRequest() {
    if (!saved_callbacks_.empty()) {
      return;
    }
    base::RunLoop run_loop;
    on_request_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void RespondWithValidContent() {
    for (GetAIPageContentCallback& callback :
         std::exchange(saved_callbacks_, {})) {
      auto page_content = blink::mojom::AIPageContent::New();
      page_content->root_node = blink::mojom::AIPageContentNode::New();
      page_content->root_node->content_attributes =
          blink::mojom::AIPageContentAttributes::New();
      page_content->root_node->content_attributes->attribute_type =
          blink::mojom::AIPageContentAttributeType::kRoot;
      page_content->frame_data = blink::mojom::AIPageContentFrameData::New();
      page_content->frame_data->frame_interaction_info =
          blink::mojom::AIPageContentFrameInteractionInfo::New();
      page_content->frame_data->default_line_height_px = 16;
      std::move(callback).Run(std::move(page_content));
    }
  }

 private:
  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(this,
                   mojo::PendingReceiver<blink::mojom::AIPageContentAgent>(
                       std::move(handle)));
  }

  content::GlobalRenderFrameHostToken frame_token_;
  std::vector<GetAIPageContentCallback> saved_callbacks_;
  base::OnceClosure on_request_;
  mojo::ReceiverSet<blink::mojom::AIPageContentAgent> receivers_;
};

TEST_F(ActorKeyedServiceTest, RequestTabObservationCrossProfileDenied) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  TestingProfile* other_profile =
      testing_profile_manager()->CreateTestingProfile("other_profile");
  ASSERT_TRUE(other_profile);
  auto* other_service = ActorKeyedService::Get(other_profile);
  ASSERT_TRUE(other_service);

  auto other_tab = std::make_unique<tabs::MockTabInterface>();
  ON_CALL(*other_tab, GetProfile).WillByDefault(testing::Return(other_profile));
  other_service->GetSurfaceRegistry().OnTabCreated(*other_tab);

  base::test::TestFuture<ActorKeyedService::TabObservationResult> obs_future;
  actor_service->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(other_tab->GetHandle()), TaskId(), std::nullopt,
      obs_future.GetCallback());
  EXPECT_FALSE(obs_future.IsReady());
  const auto& result = obs_future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(
      result.error().error_code,
      page_content_annotations::FetchPageContextError::kPageContextNotEligible);
  EXPECT_EQ(result.error().message, "Cross-profile tab observation denied");

  other_service->GetSurfaceRegistry().OnTabWillBeDestroyed(
      other_tab->GetHandle());
}

TEST_F(ActorKeyedServiceTest,
       RequestTabObservationMidFetchBlockedByEnterprisePolicy) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  ActorEnterprisePolicyChecker policy_checker(profile());
  TaskId task_id = actor_service->CreateTaskWithOptions(
      TestTaskSourceInfo(), &policy_checker, ui_state_manager());
  base::ScopedClosureRunner stop_task_cleanup(base::BindLambdaForTesting([&]() {
    if (actor_service->GetTask(task_id)) {
      actor_service->StopTask(task_id, ActorTask::StoppedReason::kTaskComplete);
    }
    WaitForPostedTask();
  }));

  std::unique_ptr<content::WebContents> wc =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc.get(), GURL("https://allowed.example.com/page"));
  std::unique_ptr<tabs::MockTabInterface> mock_tab = CreateMockTab(wc.get());

  FakeAIPageContentAgent agent(wc->GetPrimaryMainFrame());

  base::test::TestFuture<ActorKeyedService::TabObservationResult> obs_future;
  actor_service->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(mock_tab->GetHandle()), task_id, std::nullopt,
      obs_future.GetCallback());
  agent.WaitForRequest();
  EXPECT_FALSE(obs_future.IsReady());

  base::test::TestFuture<void> on_url_lists_updated;
  base::CallbackListSubscription subscription =
      policy_checker.AddUrlListsUpdateObserver(
          on_url_lists_updated.GetRepeatingCallback());
  base::ListValue blocklist;
  blocklist.Append("allowed.example.com");
  profile()->GetPrefs()->SetList(glic::prefs::kGlicActuationOnWebBlockedForURLs,
                                 std::move(blocklist));
  ASSERT_TRUE(on_url_lists_updated.Wait());
  agent.RespondWithValidContent();

  const auto& result = obs_future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(
      result.error().error_code,
      page_content_annotations::FetchPageContextError::kPageContextNotEligible);
  EXPECT_EQ(result.error().message,
            "Tab observation blocked by enterprise policy");

  stop_task_cleanup.RunAndReset();
}

TEST_F(ActorKeyedServiceTest,
       RequestTabObservationMidFetchSurfaceDestroyedWithSuccess) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  std::unique_ptr<content::WebContents> wc =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc.get(), GURL("https://allowed.example.com/page"));
  std::unique_ptr<tabs::MockTabInterface> mock_tab = CreateMockTab(wc.get());
  const tabs::TabHandle tab_handle = mock_tab->GetHandle();

  FakeAIPageContentAgent agent(wc->GetPrimaryMainFrame());

  base::test::TestFuture<ActorKeyedService::TabObservationResult> obs_future;
  actor_service->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(mock_tab->GetHandle()), TaskId(), std::nullopt,
      obs_future.GetCallback());
  agent.WaitForRequest();
  EXPECT_FALSE(obs_future.IsReady());

  // Unregister the surface while keeping `wc` alive so `FetchPageContext()`
  // succeeds while `ValidateFetchedTabObservation()` finds the surface gone.
  actor_service->GetSurfaceRegistry().OnTabWillBeDestroyed(tab_handle);
  agent.RespondWithValidContent();

  const auto& result = obs_future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(
      result.error().error_code,
      page_content_annotations::FetchPageContextError::kWebContentsWentAway);
  EXPECT_EQ(result.error().message, "Tab went away");
}

TEST_F(ActorKeyedServiceTest,
       RequestTabObservationMidFetchSameDocumentUrlChangeFails) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  base::ListValue blocklist;
  blocklist.Append("blocked.example.com");
  profile()->GetPrefs()->SetList(glic::prefs::kGlicActuationOnWebBlockedForURLs,
                                 std::move(blocklist));

  std::unique_ptr<content::WebContents> wc =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc.get(), GURL("https://allowed.example.com/page1"));
  std::unique_ptr<tabs::MockTabInterface> mock_tab = CreateMockTab(wc.get());

  FakeAIPageContentAgent agent(wc->GetPrimaryMainFrame());

  base::test::TestFuture<ActorKeyedService::TabObservationResult> obs_future;
  actor_service->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(mock_tab->GetHandle()), TaskId(), std::nullopt,
      obs_future.GetCallback());
  agent.WaitForRequest();
  EXPECT_FALSE(obs_future.IsReady());

  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://allowed.example.com/page2"), wc->GetPrimaryMainFrame())
      ->CommitSameDocument();

  const auto& result = obs_future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(
      result.error().error_code,
      page_content_annotations::FetchPageContextError::kWebContentsChanged);
  EXPECT_EQ(result.error().message, "same-document URL changed");
}

}  // namespace

class ActorKeyedServiceWithGlicTest : public testing::Test {
 public:
  ActorKeyedServiceWithGlicTest() {
    scoped_feature_list_.InitWithFeatures(
        {
            features::kGlicActor,
            features::kGlic,
        },
        {
#if !BUILDFLAG(IS_ANDROID)
            // Disable SmartRestart to avoid async D-Bus screensaver queries
            // flaking BrowserTaskEnvironment teardown.
            features::kSmartRestart,
            features::kSmartRestartMetrics,
#endif
        });
  }
  ~ActorKeyedServiceWithGlicTest() override = default;

  void SetUp() override {
    TestingProfileManager* testing_profile_manager =
        TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
            /*profile_manager=*/true);
    profile_ = testing_profile_manager->CreateTestingProfile("profile");
  }

  void TearDown() override {
    profile_ = nullptr;
    WaitForPostedTask();
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
    WaitForPostedTask();
  }

 protected:
  TestingProfile* profile() { return profile_.get(); }

  const EnterprisePolicyChecker* GetPolicyCheckerForObservation(
      ActorKeyedService* actor_service,
      TaskId task_id = TaskId()) {
    return actor_service->GetPolicyCheckerForObservation(task_id);
  }

 private:
  // Bypass Glic global/OS-version eligibility checks (such as Android S+)
  // so `GlicKeyedServiceFactory` builds `GlicKeyedService` for `profile_`.
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting
      bypass_glic_enablement_;
  base::test::ScopedFeatureList scoped_feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  raw_ptr<TestingProfile> profile_ = nullptr;
};

namespace {

TEST_F(ActorKeyedServiceWithGlicTest,
       RequestTabObservationUsesGlicEnterprisePolicyChecker) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);
  glic::GlicKeyedService* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile());
  ASSERT_NE(glic_service, nullptr);
  ASSERT_NE(glic_service->GetEnterprisePolicyChecker(), nullptr);
  EXPECT_EQ(GetPolicyCheckerForObservation(actor_service),
            glic_service->GetEnterprisePolicyChecker());

  base::test::TestFuture<void> on_url_lists_updated;
  base::CallbackListSubscription subscription =
      glic_service->actor_policy_checker().AddUrlListsUpdateObserver(
          on_url_lists_updated.GetRepeatingCallback());
  base::ListValue blocklist;
  blocklist.Append("blocked.example.com");
  profile()->GetPrefs()->SetList(glic::prefs::kGlicActuationOnWebBlockedForURLs,
                                 std::move(blocklist));
  ASSERT_TRUE(on_url_lists_updated.Wait());

  std::unique_ptr<content::WebContents> wc =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc.get(), GURL("https://blocked.example.com/secret"));
  auto mock_tab = std::make_unique<tabs::MockTabInterface>();
  ON_CALL(*mock_tab, GetProfile).WillByDefault(testing::Return(profile()));
  ON_CALL(*mock_tab, GetContents).WillByDefault(testing::Return(wc.get()));
  actor_service->GetSurfaceRegistry().OnTabCreated(*mock_tab);

  base::test::TestFuture<ActorKeyedService::TabObservationResult> obs_future;
  actor_service->RequestActorSurfaceObservation(
      ActorSurfaceHandle::From(mock_tab->GetHandle()), TaskId(), std::nullopt,
      obs_future.GetCallback());
  const auto& result = obs_future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(
      result.error().error_code,
      page_content_annotations::FetchPageContextError::kPageContextNotEligible);
  EXPECT_EQ(result.error().message,
            "Tab observation blocked by enterprise policy");

  actor_service->GetSurfaceRegistry().OnTabWillBeDestroyed(
      mock_tab->GetHandle());
}

TEST_F(ActorKeyedServiceWithGlicTest,
       GetPolicyCheckerForObservationReturnsNullAfterShutdown) {
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);
  EXPECT_NE(GetPolicyCheckerForObservation(actor_service), nullptr);

  actor_service->Shutdown();
  EXPECT_EQ(GetPolicyCheckerForObservation(actor_service), nullptr);
}

}  // namespace

}  // namespace actor
