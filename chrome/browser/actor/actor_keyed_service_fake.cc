// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_keyed_service_fake.h"

#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/ui/actor_ui_state_manager.h"
#include "chrome/browser/actor/ui/event_dispatcher.h"
#include "chrome/browser/actor/ui/test_support/mock_event_dispatcher.h"
#include "chrome/browser/actor/ui/ui_event.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor_webui.mojom.h"

namespace actor {
using ::testing::_;

ActorKeyedServiceFake::ActorKeyedServiceFake(Profile* profile)
    : ActorKeyedService(profile), profile_(profile) {}

ActorKeyedServiceFake::~ActorKeyedServiceFake() = default;

TaskId ActorKeyedServiceFake::CreateTransientTaskForTesting() {
  return CreateTaskWithDurationAndFeatureModeForTesting(  // IN-TEST
      actor::webui::mojom::TaskDuration::kTransient,
      glic::mojom::FeatureMode::kUnspecified);
}

TaskId ActorKeyedServiceFake::CreateExperimentalTriggeringTaskForTesting() {
  return CreateTaskWithDurationAndFeatureModeForTesting(  // IN-TEST
      actor::webui::mojom::TaskDuration::kDefault,
      glic::mojom::FeatureMode::kExperimentalTriggering);
}

TaskId
ActorKeyedServiceFake::CreateExperimentalTriggeringTaskWithTitleForTesting(
    const std::string& title) {
  return CreateTaskWithDurationAndFeatureModeForTesting(  // IN-TEST
      actor::webui::mojom::TaskDuration::kDefault,
      glic::mojom::FeatureMode::kExperimentalTriggering, title);
}

TaskId ActorKeyedServiceFake::CreateTaskWithDurationForTesting(  // IN-TEST
    actor::webui::mojom::TaskDuration duration) {
  return CreateTaskWithDurationAndFeatureModeForTesting(  // IN-TEST
      duration, glic::mojom::FeatureMode::kUnspecified);
}

TaskId ActorKeyedServiceFake::CreateTaskWithSourceInfoForTesting(
    const TaskSourceInfo& source_info) {
  return CreateTaskWithDurationAndFeatureModeForTesting(  // IN-TEST
      actor::webui::mojom::TaskDuration::kDefault,
      glic::mojom::FeatureMode::kUnspecified, "Test Task", source_info);
}

TaskId ActorKeyedServiceFake::
    CreateTaskWithDurationAndFeatureModeForTesting(  // IN-TEST
        actor::webui::mojom::TaskDuration duration,
        glic::mojom::FeatureMode feature_mode,
        const std::string& title,
        const TaskSourceInfo& source_info) {
  auto webui_task_options = webui::mojom::TaskOptions::New();
  webui_task_options->title = title;
  webui_task_options->duration = duration;
  webui_task_options->feature_mode = feature_mode;
  ActorTaskOptions options;
  options.webui_task_options = std::move(webui_task_options);
  return CreateTaskForTesting(source_info, std::move(options));  // IN-TEST
}

TaskId ActorKeyedServiceFake::CreateTaskForTesting(  // IN-TEST
    const TaskSourceInfo& source_info,
    std::optional<ActorTaskOptions> options) {
  if (!options) {
    return CreateTaskWithDurationAndFeatureModeForTesting(  // IN-TEST
        actor::webui::mojom::TaskDuration::kDefault,
        glic::mojom::FeatureMode::kUnspecified, "Test Task", source_info);
  }

  std::unique_ptr<ui::UiEventDispatcher> ui_event_dispatcher =
      ui::NewMockUiEventDispatcher();
  auto* mock_ui_dispatcher =
      static_cast<ui::MockUiEventDispatcher*>(ui_event_dispatcher.get());

  ON_CALL(*mock_ui_dispatcher, OnPreTool(_, _))
      .WillByDefault(UiEventDispatcherCallback<ToolRequest>(base::BindRepeating(
          MakeOkResult, /*requires_page_stabilization=*/true)));
  ON_CALL(*mock_ui_dispatcher, OnPostTool(_, _))
      .WillByDefault(UiEventDispatcherCallback<ToolRequest>(base::BindRepeating(
          MakeOkResult, /*requires_page_stabilization=*/true)));
  ON_CALL(*mock_ui_dispatcher, OnActorTaskAsyncChange(_, _))
      .WillByDefault(UiEventDispatcherCallback<
                     ui::UiEventDispatcher::ActorTaskAsyncChange>(
          base::BindRepeating(MakeOkResult,
                              /*requires_page_stabilization=*/true)));

  if (!options->flow_delegate) {
    options->flow_delegate = default_flow_delegate_.GetWeakPtr();
  }

  return ActorKeyedService::CreateTaskForTesting(  // IN-TEST
      std::move(ui_event_dispatcher), source_info,
      &no_enterprise_policy_checker_, std::move(*options));
}

void ActorKeyedServiceFake::PauseTaskForTesting(TaskId task_id,  // IN-TEST
                                                bool from_actor) {
  GetTask(task_id)->Pause(from_actor);
  // This fake mocks out the event dispatcher, so we need to manually notify the
  // ui state manager.
  if (auto* ui_state_manager = ui::ActorUiStateManager::Get(profile_)) {
    ui_state_manager->OnUiEvent(ui::TaskStateChanged(
        task_id, from_actor ? ActorTask::State::kPausedByActor
                            : ActorTask::State::kPausedByUser));
  }
}

void ActorKeyedServiceFake::StopTaskForTesting(  // IN-TEST
    TaskId task_id,
    ActorTask::StoppedReason stopped_reason) {
  const auto duration = GetTask(task_id)->get_task_duration();
  const auto feature_mode = GetTask(task_id)->feature_mode();
  const auto source_info = GetTask(task_id)->source_info();
  StopTask(task_id, stopped_reason);
  // This fake mocks out the event dispatcher, so we need to manually notify the
  // ui state manager.
  if (auto* ui_state_manager = ui::ActorUiStateManager::Get(profile_)) {
    ui_state_manager->OnUiEvent(ui::StopTask(
        task_id, ActorTask::GetTaskStateFromStoppedReason(stopped_reason),
        "Test Task",
        /*last_acted_on_tab_handle=*/tabs::TabHandle(), duration, feature_mode,
        source_info));
  }
}

}  // namespace actor
